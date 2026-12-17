#pragma once

#include "CandidateWorker.h"
#include "History.h"

#include <juce_data_structures/juce_data_structures.h>

#include <memory>
#include <optional>

namespace thunder::generation
{

// Layer generation as the user works with it (PRD FR-GEN-003…010): the seed,
// Intensity and locks as they are set, the candidates they gave, and the
// history of both. It renders through a CandidateWorker and is saved with the
// project.
//
// A set that isn't in memory (the project was reopened, or it was made long
// ago) is rendered again when it is shown: the same settings and source give
// the same set.
//
// Threads: any but the audio thread; a host may save or restore the project
// from a thread of its own.
class Workbench
{
public:
    using Job = CandidateWorker::Job;
    using Phase = CandidateWorker::Phase;

    struct Status
    {
        // Idle: there is no set, or the one shown isn't in memory.
        // Rendering: `slots` fill up one by one. Ready: `slots` is the set shown.
        Phase phase = Phase::Idle;
        CandidateWorker::Failure failure = CandidateWorker::Failure::None; // why the last request gave nothing
        float progress = 0.0f;
        std::vector<CandidateWorker::Slot> slots;
        std::optional<SetSettings> shown; // what the set shown was made with
        juce::String undo, redo;          // what Undo and Redo would take back or do again; empty = nothing
    };

    Workbench() = default;

    // The settings for the next set. The first use picks a seed at random.
    SetSettings getSettings() const;
    void begin();
    void setSeed (std::uint32_t seed);
    void setIntensity (float intensity);
    void setLocked (params::Group module, bool locked);

    Status getStatus();

    // Whether asking for a set now would only give the one shown again: the
    // settings, the source, the key and the locked modules are still the same.
    bool isUpToDate (const std::shared_ptr<const source::SourceBuffer>& source, const params::ParamSnapshot& now);

    // ---- Making sets (`job` brings the source, the sound now, the song, the sample rate and Quality) ---------------

    // A new set with the settings as they are.
    void generate (Job job);

    // A new set with a new seed, past all of those in the set shown.
    void reroll (Job job);

    // Stops; the last set is shown again.
    void cancel();

    // Renders the set shown if it isn't in memory. Tries once for each source,
    // so it can be called all the time.
    void bringBack (Job job);

    // The DAW changed its sample rate.
    void setSampleRate (double sampleRate) { worker.renderAgainAt (sampleRate); }

    // ---- History (PRD FR-GEN-006)
    // -------------------------------------------------------------------------------------

    // Settings to give the modules that aren't locked.
    struct Change
    {
        Locks locks;
        params::ParamSnapshot values;
    };

    // The modules applying a candidate leaves alone: those locked when it was
    // made, and those locked since.
    Locks keptBy (const Candidate& candidate) const;

    // It was applied: `before` is the sound it replaced.
    void applied (const Candidate& candidate, const params::ParamSnapshot& before);

    // One step back or forward. If it was an applied candidate, the result is
    // the sound to go to; the sound now (the job's) is kept for the way back.
    // Nothing happens while a new set is being made.
    std::optional<Change> undo (Job job);
    std::optional<Change> redo (Job job);

    // ---- WAV files --------------------------------------------------------------------------------------------------

    void requestExport (std::shared_ptr<const Candidate> candidate, const ExportSettings& how)
    {
        worker.requestExport (std::move (candidate), how);
    }
    CandidateWorker::ExportStatus getExport (const std::shared_ptr<const Candidate>& candidate) const
    {
        return worker.getExport (candidate);
    }

    // ---- Saving with the project (PRD §9.12 genSeed, genIntensity, genLocks, genHistory)
    // -----------------------------

    // Invalid until it has been used.
    juce::ValueTree toValueTree();

    // Takes over what a project saved; an invalid tree clears everything.
    void restore (const juce::ValueTree& tree);

private:
    // All under the lock.
    void use();
    CandidateWorker::Status sync(); // takes in what the worker finished
    void start (Job job);
    void showSet (Job job);
    void render (Job job, const LayerSet& set);

    mutable juce::CriticalSection lock; // never taken on the audio thread
    CandidateWorker worker;
    SetSettings settings;
    bool used = false;
    History history;

    std::shared_ptr<LayerSet> coming; // the new set being made; in the history once it is complete
    std::uint32_t seedBefore = 0;     // the settings' seed before it, for Cancel

    struct Attempt // to bring back the set shown
    {
        std::uint32_t id = 0;
        std::weak_ptr<const source::SourceBuffer> source;
        double sampleRate = 0.0;
    };
    Attempt lastAttempt;

    JUCE_DECLARE_NON_COPYABLE (Workbench)
};

} // namespace thunder::generation
