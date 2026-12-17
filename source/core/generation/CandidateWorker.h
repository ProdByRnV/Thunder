#pragma once

#include "Candidate.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace thunder::generation
{

// Makes sets of candidates in the background (PRD FR-GEN-003/010): the seeds,
// the source's loop, then each candidate rendered, several at a time.
//
// - The threads start with the first set and sleep between sets. There are at
//   most four, and never more than half the computer's, so the DAW keeps room.
// - A new request replaces the one running. Cancelling, or failing, leaves the
//   last complete set as it was.
// - Finished candidates appear one by one while the rest render.
//
// Threads: every public call from the message thread; generate, renderAgainAt
// and the getters also from a host's state or prepare thread.
class CandidateWorker
{
public:
    static constexpr int kDefaultCount = 4; // PRD OQ-08
    static constexpr int kMaxCount = 8;

    enum class Phase
    {
        Idle,      // no candidates
        Rendering, // `progress` says how far
        Ready,     // every slot has its candidate
        Failed     // `failure` says why; the slots are the last complete set
    };

    enum class Failure
    {
        None,
        NoSource,
        SilentSource
    };

    struct Job
    {
        std::shared_ptr<const source::SourceBuffer> source;
        Request request; // its melody is taken from the source
        SongTempo song;
        double sampleRate = 48000.0;
        params::Quality quality = params::Quality::Standard;
        int count = kDefaultCount;
        std::uint32_t id = 0; // the caller's name for the set; Status gives it back
    };

    struct Slot
    {
        std::shared_ptr<const Candidate> candidate; // null while it renders
        float progress = 0.0f;
    };

    struct Status
    {
        Phase phase = Phase::Idle;
        Failure failure = Failure::None;
        float progress = 0.0f; // of the whole set
        std::vector<Slot> slots;
        std::uint32_t id = 0;      // of the job the slots belong to
        std::uint32_t version = 0; // changes whenever anything above does
    };

    enum class ExportPhase
    {
        None,
        Writing,
        Ready, // `file` is complete
        Failed
    };

    struct ExportStatus
    {
        ExportPhase phase = ExportPhase::None;
        juce::File file;
    };

    CandidateWorker();
    ~CandidateWorker();

    void generate (Job job);
    void cancel();

    // Makes a set rendered earlier the last complete one, with the job it was
    // made by; no candidates = none. Stops the one running.
    void show (Job job, const std::vector<std::shared_ptr<const Candidate>>& candidates);

    // The same set at another sample rate (the DAW changed its own).
    void renderAgainAt (double sampleRate);

    Status getStatus() const;

    // Writes a candidate's WAV, unless the same one is already there.
    void requestExport (std::shared_ptr<const Candidate> candidate, const ExportSettings& settings);
    ExportStatus getExport (const std::shared_ptr<const Candidate>& candidate) const;

    // "Load or capture a melody first."
    static juce::String describe (Failure failure);

private:
    // One set being made. Shared with the threads working on it, so it can be
    // dropped while they still finish their last block.
    struct Run
    {
        enum class Stage
        {
            waiting,   // nobody has started it
            preparing, // one thread makes the loop and the sounds
            rendering  // the threads take one candidate each
        };

        Job job;
        Stage stage = Stage::waiting;
        std::atomic<bool> cancelled{false};
        std::vector<GeneratedSound> sounds;
        std::shared_ptr<const SourceLoop> loop;
        std::size_t next = 0;
        std::size_t finished = 0;
    };

    struct Export
    {
        std::shared_ptr<const Candidate> candidate; // until it is written
        std::weak_ptr<const Candidate> of;
        ExportSettings settings;
        ExportStatus status;
        bool taken = false;
    };

    class Thread;

    void startThreads();
    void wakeThreads();
    void begin (Job job); // under the lock
    void stopRun();       // under the lock
    bool workOnce (const juce::Thread& thread);
    void prepareRun (const std::shared_ptr<Run>& run, const juce::Thread& thread);
    void renderOne (const std::shared_ptr<Run>& run, std::size_t index, const juce::Thread& thread);
    bool exportOne();
    void updateProgress(); // under the lock

    mutable juce::CriticalSection lock; // never taken on the audio thread
    std::vector<std::unique_ptr<Thread>> threads;
    std::shared_ptr<Run> current;
    Status status;
    Status complete; // the last complete set, for cancel
    std::optional<Job> completeJob;
    std::vector<Export> exports;

    JUCE_DECLARE_NON_COPYABLE (CandidateWorker)
};

} // namespace thunder::generation
