#pragma once

#include "IntervalFollower.h"

#include "core/engine/Module.h"
#include "core/music/PitchTracker.h"
#include "core/music/Scale.h"
#include "core/params/PitchVoices.h"
#include "core/util/Smoother.h"

#include <signalsmith-stretch/signalsmith-stretch.h>

namespace thunder::dsp
{

// Block and hop sizes for the pitch engine (Signalsmith Stretch). Longer blocks
// resolve low notes better but add latency: the engine's latency is about one
// block (PRD DEC-016, ROADMAP T-0.1-11).
struct PitchEngineConfig
{
    double blockSeconds = 0.08;
    double intervalSeconds = 0.01;
    bool splitComputation = false; // spreads the FFT work across calls; adds one interval of latency
};

// One shifted voice of the Pitch module: a pitch engine, the shift its
// parameters ask for (Octave, Semitone or Interval mode) and the glide between
// shifts. PitchModule explains the modes; it owns the pitch tracker, which the
// voices in Interval mode share.
class PitchVoice
{
public:
    // Shift changes (automation, new notes, mode changes) glide over this time
    // (PRD FR-PITCH-010: ~10–20 ms).
    static constexpr double kShiftGlideSeconds = 0.015;

    explicit PitchVoice (const params::PitchVoiceIds& parameterIds) noexcept
        : ids (parameterIds)
    {
    }

    // [NRT]
    void prepare (const PrepareSpec& spec, int numChannels, const PitchEngineConfig& config);

    // [RT] The next chunk starts at its shift, without a glide.
    void reset() noexcept;

    // Input latency + output latency of the engine: the delay of the shifted
    // signal relative to its input.
    int getLatencySamples() const noexcept { return stretch.inputLatency() + stretch.outputLatency(); }

    // Whether the voice follows the melody's notes with these settings.
    bool isInIntervalMode (const params::ParamSnapshot& p) const noexcept
    {
        return p.getChoice<params::PitchMode> (ids.mode) == params::PitchMode::Interval;
    }

    // [RT] Shifts `inputs` into `outputs` (other buffers). `note` is what the
    // tracker hears now; it only counts in Interval mode.
    void process (const float* const* inputs, float* const* outputs, int numSamples, const params::ParamSnapshot& p,
                  const music::Key& key, const music::PitchEstimate& note) noexcept;

    // The shift applied now and the one it glides towards, in semitones.
    float getCurrentShift() const noexcept { return appliedShift; }
    float getTargetShift() const noexcept { return shift.target(); }

    // Interval mode: whether a melody note is being followed (otherwise the
    // fixed fallback shift is in use).
    bool isTrackingNote() const noexcept { return following && follower.isTracking(); }

private:
    float targetShift (const params::ParamSnapshot& p) const noexcept;
    void applyFormants (bool preserve) noexcept;

    params::PitchVoiceIds ids;

    // Seeded so the engine never asks the OS for entropy. (Its randomness is only
    // used when time-stretching, which Thunder doesn't do; pitch output is
    // deterministic either way.)
    signalsmith::stretch::SignalsmithStretch<float> stretch{0L};

    util::LinearSmoother shift;
    float appliedShift = 0.0f;
    bool firstChunk = true;

    IntervalFollower follower;
    bool following = false; // in Interval mode since the last chunk
    int intervalShift = 0;  // the follower's latest decision

    int formantState = -1; // -1 = not set yet, 0 = off, 1 = on
};

} // namespace thunder::dsp
