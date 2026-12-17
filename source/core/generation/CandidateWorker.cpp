#include "CandidateWorker.h"

#include <algorithm>
#include <utility>

namespace thunder::generation
{

class CandidateWorker::Thread final : public juce::Thread
{
public:
    explicit Thread (CandidateWorker& w)
        : juce::Thread ("Thunder layers")
        , worker (w)
    {
    }

    void run() override
    {
        while (!threadShouldExit())
            if (!worker.workOnce (*this))
                wait (-1);
    }

private:
    CandidateWorker& worker;
};

CandidateWorker::CandidateWorker() = default;

CandidateWorker::~CandidateWorker()
{
    {
        const juce::ScopedLock sl (lock);
        stopRun();
    }
    for (auto& thread : threads)
        thread->signalThreadShouldExit();
    for (auto& thread : threads)
        thread->stopThread (-1); // waits, never kills: that could freeze the host (see AnalysisWorker::start)
}

void CandidateWorker::startThreads()
{
    if (!threads.empty())
        return;

    const auto count = std::clamp (juce::SystemStats::getNumCpus() / 2, 1, kDefaultCount);
    for (int i = 0; i < count; ++i)
        threads.push_back (std::make_unique<Thread> (*this));
    for (auto& thread : threads)
        thread->startThread (juce::Thread::Priority::normal);
}

void CandidateWorker::wakeThreads()
{
    for (auto& thread : threads)
        thread->notify();
}

void CandidateWorker::stopRun()
{
    if (current != nullptr)
        current->cancelled.store (true);
    current = nullptr;
}

void CandidateWorker::begin (Job job)
{
    stopRun();
    job.count = std::clamp (job.count, 1, kMaxCount);

    const auto version = status.version;
    if (job.source == nullptr)
    {
        status = complete;
        status.phase = Phase::Failed;
        status.failure = Failure::NoSource;
        status.version = version + 1;
        return;
    }

    status = {};
    status.phase = Phase::Rendering;
    status.slots.resize (static_cast<std::size_t> (job.count));
    status.id = job.id;
    status.version = version + 1;

    current = std::make_shared<Run>();
    current->job = std::move (job);
    startThreads();
    wakeThreads();
}

void CandidateWorker::generate (Job job)
{
    const juce::ScopedLock sl (lock);
    begin (std::move (job));
}

void CandidateWorker::cancel()
{
    const juce::ScopedLock sl (lock);
    if (current == nullptr)
        return;

    stopRun();
    const auto version = status.version;
    status = complete;
    status.version = version + 1;
}

void CandidateWorker::show (Job job, const std::vector<std::shared_ptr<const Candidate>>& candidates)
{
    const juce::ScopedLock sl (lock);
    stopRun();

    const auto version = status.version;
    complete = {};
    completeJob.reset();
    if (!candidates.empty())
    {
        complete.phase = Phase::Ready;
        complete.progress = 1.0f;
        complete.id = job.id;
        for (const auto& c : candidates)
            complete.slots.push_back ({c, 1.0f});
        completeJob = std::move (job);
    }
    status = complete;
    status.version = version + 1;
}

void CandidateWorker::renderAgainAt (double sampleRate)
{
    const juce::ScopedLock sl (lock);

    // What is wanted: the set being made, or the last one.
    auto job = current != nullptr ? std::optional<Job> (current->job) : completeJob;
    if (!job || juce::exactlyEqual (job->sampleRate, sampleRate))
        return;

    // Back at the rate of the last complete set (an export at another rate is over).
    if (completeJob && juce::exactlyEqual (completeJob->sampleRate, sampleRate) && completeJob->source == job->source &&
        completeJob->request.seed == job->request.seed && completeJob->request.locks == job->request.locks &&
        juce::exactlyEqual (completeJob->request.intensity, job->request.intensity) &&
        completeJob->request.current.values == job->request.current.values)
    {
        cancel();
        return;
    }

    job->sampleRate = sampleRate;
    begin (std::move (*job));
}

CandidateWorker::Status CandidateWorker::getStatus() const
{
    const juce::ScopedLock sl (lock);
    return status;
}

bool CandidateWorker::workOnce (const juce::Thread& thread)
{
    if (exportOne())
        return true;

    std::shared_ptr<Run> run;
    auto preparing = false;
    std::size_t index = 0;
    {
        const juce::ScopedLock sl (lock);
        run = current;
        if (run == nullptr || run->stage == Run::Stage::preparing)
            return false;

        preparing = run->stage == Run::Stage::waiting;
        if (preparing)
        {
            run->stage = Run::Stage::preparing;
        }
        else
        {
            if (run->next >= run->sounds.size())
                return false;
            index = run->next++;
        }
    }

    if (preparing)
        prepareRun (run, thread);
    else
        renderOne (run, index, thread);
    return true;
}

void CandidateWorker::prepareRun (const std::shared_ptr<Run>& run, const juce::Thread& thread)
{
    const auto keepGoing = [&] { return !run->cancelled.load() && !thread.threadShouldExit(); };

    auto request = run->job.request;
    request.melody = run->job.source->melody;
    std::vector<GeneratedSound> sounds;
    for (const auto seed : candidateSeeds (request, run->job.count))
    {
        request.seed = seed;
        sounds.push_back (generation::generate (request));
    }

    auto loop = makeSourceLoop (*run->job.source, run->job.song, run->job.sampleRate, keepGoing);

    const juce::ScopedLock sl (lock);
    if (current != run || !keepGoing())
        return;

    if (loop == nullptr)
    {
        stopRun();
        const auto version = status.version;
        status = complete;
        status.phase = Phase::Failed;
        status.failure = Failure::SilentSource;
        status.version = version + 1;
        return;
    }

    run->sounds = std::move (sounds);
    run->loop = std::move (loop);
    run->stage = Run::Stage::rendering;
    wakeThreads();
}

void CandidateWorker::renderOne (const std::shared_ptr<Run>& run, std::size_t index, const juce::Thread& thread)
{
    auto shown = 0.0f;
    const auto progress = [&] (float done)
    {
        if (run->cancelled.load() || thread.threadShouldExit())
            return false;
        if (done - shown >= 0.02f)
        {
            shown = done;
            const juce::ScopedLock sl (lock);
            if (current == run)
            {
                status.slots[index].progress = done;
                updateProgress();
            }
        }
        return true;
    };

    auto candidate =
        renderCandidate (run->sounds[index], run->job.request.locks, run->loop, run->job.quality, progress);

    const juce::ScopedLock sl (lock);
    if (candidate == nullptr || current != run)
        return;

    status.slots[index] = {std::move (candidate), 1.0f};
    updateProgress();
    if (++run->finished < run->sounds.size())
        return;

    status.phase = Phase::Ready;
    status.progress = 1.0f;
    complete = status;
    completeJob = run->job;
    current = nullptr;
}

void CandidateWorker::updateProgress()
{
    auto sum = 0.0f;
    for (const auto& slot : status.slots)
        sum += slot.progress;
    status.progress = status.slots.empty() ? 0.0f : sum / static_cast<float> (status.slots.size());
    ++status.version;
}

void CandidateWorker::requestExport (std::shared_ptr<const Candidate> candidate, const ExportSettings& settings)
{
    if (candidate == nullptr)
        return;

    const juce::ScopedLock sl (lock);
    std::erase_if (exports, [] (const Export& e) { return e.candidate == nullptr && e.of.expired(); });

    const auto same = [&] (const Export& e) { return e.of.lock() == candidate; };
    if (const auto it = std::find_if (exports.begin(), exports.end(), same); it != exports.end())
    {
        const auto usable = it->status.phase == ExportPhase::Writing ||
                            (it->status.phase == ExportPhase::Ready && it->status.file.existsAsFile());
        if (usable && it->settings == settings)
            return;
        exports.erase (it);
    }

    Export e;
    e.of = candidate;
    e.candidate = std::move (candidate);
    e.settings = settings;
    e.status.phase = ExportPhase::Writing;
    exports.push_back (std::move (e));
    startThreads();
    wakeThreads();
}

bool CandidateWorker::exportOne()
{
    std::shared_ptr<const Candidate> candidate;
    ExportSettings settings;
    {
        const juce::ScopedLock sl (lock);
        const auto it = std::find_if (exports.begin(), exports.end(),
                                      [] (const Export& e) { return e.candidate != nullptr && !e.taken; });
        if (it == exports.end())
            return false;
        it->taken = true;
        candidate = it->candidate;
        settings = it->settings;
    }

    const auto file = exportCandidate (*candidate, settings);

    const juce::ScopedLock sl (lock);
    for (auto& e : exports)
        if (e.taken && e.candidate == candidate && e.settings == settings)
        {
            e.candidate = nullptr;
            e.status = {file == juce::File() ? ExportPhase::Failed : ExportPhase::Ready, file};
        }
    return true;
}

CandidateWorker::ExportStatus CandidateWorker::getExport (const std::shared_ptr<const Candidate>& candidate) const
{
    const juce::ScopedLock sl (lock);
    for (const auto& e : exports)
        if (candidate != nullptr && e.of.lock() == candidate)
            return e.status;
    return {};
}

juce::String CandidateWorker::describe (Failure failure)
{
    switch (failure)
    {
        case Failure::None:
            return {};
        case Failure::NoSource:
            return "Drop a melody on Thunder or capture its input first.";
        case Failure::SilentSource:
            return "The source is silent, so there is nothing to make a layer from.";
    }
    return {};
}

} // namespace thunder::generation
