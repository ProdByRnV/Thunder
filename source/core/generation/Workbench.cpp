#include "Workbench.h"

#include "core/state/StateIds.h"

#include <algorithm>
#include <utility>

namespace thunder::generation
{

namespace ids = state::ids;

// ---- Settings
// --------------------------------------------------------------------------------------------------------

void Workbench::use()
{
    if (!std::exchange (used, true))
        settings.seed = static_cast<std::uint32_t> (juce::Random().nextInt (static_cast<int> (kNumSeeds)));
}

SetSettings Workbench::getSettings() const
{
    const juce::ScopedLock sl (lock);
    return settings;
}

void Workbench::begin()
{
    const juce::ScopedLock sl (lock);
    use();
}

void Workbench::setSeed (std::uint32_t seed)
{
    const juce::ScopedLock sl (lock);
    use();
    settings.seed = seed % kNumSeeds;
}

void Workbench::setIntensity (float intensity)
{
    const juce::ScopedLock sl (lock);
    use();
    settings.intensity = juce::jlimit (0.0f, 1.0f, intensity);
}

void Workbench::setLocked (params::Group module, bool locked)
{
    const juce::ScopedLock sl (lock);
    use();
    settings.locks.set (module, locked);
}

// ---- Making sets
// -----------------------------------------------------------------------------------------------------

CandidateWorker::Status Workbench::sync()
{
    auto status = worker.getStatus();

    std::vector<std::shared_ptr<const Candidate>> candidates;
    if (status.phase == Phase::Ready)
        for (const auto& slot : status.slots)
            candidates.push_back (slot.candidate);

    if (coming != nullptr)
    {
        if (status.phase == Phase::Ready && status.id == coming->id)
        {
            coming->candidates = std::move (candidates);
            history.add (std::exchange (coming, nullptr));
        }
        else if (status.phase != Phase::Rendering)
        {
            coming = nullptr; // it failed
            settings.seed = seedBefore;
        }
    }
    else if (const auto shown = history.getShown(); shown != nullptr && status.phase == Phase::Ready &&
                                                    status.id == shown->id && shown->candidates != candidates)
    {
        shown->candidates = std::move (candidates); // rendered again
        history.forgetOldAudio();
    }
    return status;
}

void Workbench::render (Job job, const LayerSet& set)
{
    job.id = set.id;
    job.request.seed = set.settings.seed;
    job.request.intensity = set.settings.intensity;
    job.request.locks = set.settings.locks;
    job.request.current = set.current;
    worker.generate (std::move (job));
}

void Workbench::start (Job job)
{
    coming = std::make_shared<LayerSet>();
    coming->settings = settings;
    coming->current = job.request.current;
    coming->source = job.source;
    render (std::move (job), *coming);
    sync(); // without a source it fails at once
}

void Workbench::generate (Job job)
{
    const juce::ScopedLock sl (lock);
    use();
    sync();
    if (coming == nullptr)
        seedBefore = settings.seed;
    start (std::move (job));
}

void Workbench::reroll (Job job)
{
    const juce::ScopedLock sl (lock);
    use();
    sync();

    // A set's seeds follow on from its first, so the new one starts after the last.
    auto seed = settings.seed;
    const auto shown = history.getShown();
    if (shown != nullptr && shown->isInMemory() && shown->settings.seed == seed)
        seed = nextSeed (shown->candidates.back()->sound.seed);
    else
        for (int i = 0; i < CandidateWorker::kMaxCount; ++i)
            seed = nextSeed (seed);

    if (coming == nullptr)
        seedBefore = settings.seed;
    settings.seed = seed;
    start (std::move (job));
}

void Workbench::cancel()
{
    const juce::ScopedLock sl (lock);
    sync();
    worker.cancel();
    if (coming != nullptr)
    {
        coming = nullptr;
        settings.seed = seedBefore;
    }
}

void Workbench::bringBack (Job job)
{
    const juce::ScopedLock sl (lock);
    const auto status = sync();
    const auto shown = history.getShown();
    if (status.phase == Phase::Rendering || shown == nullptr || job.source == nullptr)
        return;
    if (shown->isInMemory() && juce::exactlyEqual (shown->sampleRate(), job.sampleRate))
        return;
    if (lastAttempt.id == shown->id && lastAttempt.source.lock() == job.source &&
        juce::exactlyEqual (lastAttempt.sampleRate, job.sampleRate))
        return;

    lastAttempt = {shown->id, job.source, job.sampleRate};
    shown->source = job.source;
    render (std::move (job), *shown);
}

Workbench::Status Workbench::getStatus()
{
    const juce::ScopedLock sl (lock);
    auto working = sync();
    const auto shown = history.getShown();

    Status status;
    if (working.phase == Phase::Failed)
        status.failure = working.failure;
    if (shown != nullptr)
        status.shown = shown->settings;

    if (working.phase == Phase::Rendering)
    {
        status.phase = Phase::Rendering;
        status.progress = working.progress;
        status.slots = std::move (working.slots);
    }
    else if (shown != nullptr && shown->isInMemory())
    {
        status.phase = Phase::Ready;
        status.progress = 1.0f;
        for (const auto& c : shown->candidates)
            status.slots.push_back ({c, 1.0f});
    }

    if (coming == nullptr)
    {
        if (const auto* step = std::as_const (history).toUndo())
            status.undo = step->describe();
        if (const auto* step = std::as_const (history).toRedo())
            status.redo = step->describe();
    }
    return status;
}

bool Workbench::isUpToDate (const std::shared_ptr<const source::SourceBuffer>& source, const params::ParamSnapshot& now)
{
    const juce::ScopedLock sl (lock);
    sync();
    const auto shown = history.getShown();
    return shown != nullptr && shown->isInMemory() && shown->settings == settings && shown->source.lock() == source &&
           shown->fits (now);
}

// ---- History
// ---------------------------------------------------------------------------------------------------------

Locks Workbench::keptBy (const Candidate& candidate) const
{
    const juce::ScopedLock sl (lock);
    return candidate.locks.with (settings.locks);
}

void Workbench::applied (const Candidate& candidate, const params::ParamSnapshot& before)
{
    const juce::ScopedLock sl (lock);
    sync();
    use();
    history.add (AppliedSound{candidate.sound.character, keptBy (candidate), before, candidate.sound.sound});
}

void Workbench::showSet (Job job)
{
    const auto shown = history.getShown();
    if (shown == nullptr)
    {
        worker.show ({}, {});
        return;
    }

    // The controls go with the set.
    settings = shown->settings;

    lastAttempt = {};
    if (!shown->isInMemory() || !juce::exactlyEqual (shown->sampleRate(), job.sampleRate))
    {
        worker.show ({}, {});
        bringBack (std::move (job));
        return;
    }

    // The worker keeps it, to render it again if the sample rate changes.
    if (const auto source = shown->source.lock())
        job.source = source;
    job.id = shown->id;
    job.count = static_cast<int> (shown->candidates.size());
    job.request.seed = shown->settings.seed;
    job.request.intensity = shown->settings.intensity;
    job.request.locks = shown->settings.locks;
    job.request.current = shown->current;
    worker.show (std::move (job), shown->candidates);
}

std::optional<Workbench::Change> Workbench::undo (Job job)
{
    const juce::ScopedLock sl (lock);
    sync();
    auto* step = history.toUndo();
    if (step == nullptr || coming != nullptr)
        return std::nullopt;

    history.undo();
    if (step->set != nullptr)
    {
        showSet (std::move (job));
        return std::nullopt;
    }
    step->applied.after = job.request.current; // with anything changed since
    return Change{step->applied.locks, step->applied.before};
}

std::optional<Workbench::Change> Workbench::redo (Job job)
{
    const juce::ScopedLock sl (lock);
    sync();
    auto* step = history.toRedo();
    if (step == nullptr || coming != nullptr)
        return std::nullopt;

    history.redo();
    if (step->set != nullptr)
    {
        showSet (std::move (job));
        return std::nullopt;
    }
    step->applied.before = job.request.current;
    return Change{step->applied.locks, step->applied.after};
}

// ---- Saving with the project
// -----------------------------------------------------------------------------------------

juce::ValueTree Workbench::toValueTree()
{
    const juce::ScopedLock sl (lock);
    sync();
    if (!used)
        return {};

    juce::ValueTree tree{ids::generation};
    auto saved = settings;
    if (coming != nullptr)
        saved.seed = seedBefore; // a set that isn't finished isn't saved
    writeSettings (saved, tree);
    history.writeTo (tree);
    return tree;
}

void Workbench::restore (const juce::ValueTree& tree)
{
    const juce::ScopedLock sl (lock);
    worker.show ({}, {});
    coming = nullptr;
    lastAttempt = {};
    history = {};
    settings = {};
    used = false;

    if (!tree.hasType (ids::generation))
        return;
    if (const auto saved = readSettings (tree))
    {
        settings = *saved;
        used = true;
        history = History::readFrom (tree);
    }
}

} // namespace thunder::generation
