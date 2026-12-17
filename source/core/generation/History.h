#pragma once

#include "Candidate.h"

#include <juce_data_structures/juce_data_structures.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace thunder::generation
{

// What a set of candidates was asked for with. The same of these and the same
// source always give the same set (PRD FR-GEN-008).
struct SetSettings
{
    std::uint32_t seed = 0;
    float intensity = 0.5f; // 0 … 1
    Locks locks;

    bool operator== (const SetSettings& other) const noexcept
    {
        return seed == other.seed && juce::exactlyEqual (intensity, other.intensity) && locks == other.locks;
    }
};

std::uint32_t newSetId() noexcept; // never 0

// A set of candidates. Its audio may be gone (forgotten to save memory, or the
// project was reopened): it can always be rendered again from the rest.
struct LayerSet
{
    std::uint32_t id = newSetId(); // this run's number for it; not saved
    SetSettings settings;
    params::ParamSnapshot current = params::ParamSnapshot::defaults(); // the sound it was asked for in

    std::vector<std::shared_ptr<const Candidate>> candidates; // empty: not in memory
    std::weak_ptr<const source::SourceBuffer> source;         // what they were made from

    bool isInMemory() const noexcept { return !candidates.empty(); }

    // The sample rate it was rendered at (0 when it isn't in memory).
    double sampleRate() const noexcept;

    // Whether `now` would still give this set: the same key, and the same
    // settings in the modules that were locked.
    bool fits (const params::ParamSnapshot& now) const noexcept;
};

// A candidate that was applied, and the modules' settings on both sides of it.
struct AppliedSound
{
    juce::String name; // "Haze"
    Locks locks;       // modules it left alone
    params::ParamSnapshot before = params::ParamSnapshot::defaults();
    params::ParamSnapshot after = params::ParamSnapshot::defaults();
};

// Undo and Redo for layer generation (PRD FR-GEN-006): every new set and every
// applied candidate is a step. Saved with the project; the sets' audio is not.
//
// No thread safety of its own (Workbench has it). Not for the audio thread.
class History
{
public:
    static constexpr int kMaxSteps = 30; // the oldest go first

    // Older sets' audio is forgotten beyond this much (about six sets of four
    // bars). The set shown always stays.
    static constexpr std::size_t kMaxAudioBytes = 64 * 1024 * 1024;

    struct Step
    {
        std::shared_ptr<LayerSet> set; // a new set …
        AppliedSound applied;          // … or, when `set` is null, a candidate applied

        // "new layers (seed 48213)", "applying Haze"
        juce::String describe() const;
    };

    // New steps. What was undone before them can't be redone any more.
    void add (std::shared_ptr<LayerSet> set);
    void add (AppliedSound applied);

    // The step Undo takes back, and the one Redo does again; null when there is none.
    Step* toUndo() noexcept;
    Step* toRedo() noexcept;
    const Step* toUndo() const noexcept { return const_cast<History*> (this)->toUndo(); }
    const Step* toRedo() const noexcept { return const_cast<History*> (this)->toRedo(); }
    void undo() noexcept;
    void redo() noexcept;

    // The set shown: the latest one not undone. Null before the first.
    std::shared_ptr<LayerSet> getShown() const noexcept;

    // The set with this id, wherever it is in the history.
    std::shared_ptr<LayerSet> find (std::uint32_t id) const noexcept;

    // Drops the audio of the sets furthest from the one shown, down to the limit.
    void forgetOldAudio (std::size_t maxBytes = kMaxAudioBytes);

    int getNumSteps() const noexcept { return static_cast<int> (steps.size()); }
    bool isEmpty() const noexcept { return steps.empty() && first == nullptr; }

    // Saved as children of `parent` (the session's Generation). Reading skips
    // what it can't make sense of, so a damaged history never stops a project.
    void writeTo (juce::ValueTree& parent) const;
    static History readFrom (const juce::ValueTree& parent);

private:
    void push (Step step);

    std::shared_ptr<LayerSet> first; // the set from before the oldest step
    std::vector<Step> steps;
    std::size_t done = 0; // steps[0 … done) are done, the rest undone
};

// A set's settings as properties of `tree`, for saved state. Nothing to read
// without a seed; anything else missing or out of range falls back.
void writeSettings (const SetSettings& settings, juce::ValueTree& tree);
std::optional<SetSettings> readSettings (const juce::ValueTree& tree);

// Locks as text ("space tone"), for saved state. Unknown names are ignored.
juce::String locksToText (const Locks& locks);
Locks locksFromText (const juce::String& text);

} // namespace thunder::generation
