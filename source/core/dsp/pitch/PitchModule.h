#pragma once

#include "PitchVoice.h"

#include "core/engine/Module.h"
#include "core/music/PitchTracker.h"
#include "core/music/Scale.h"
#include "core/util/LatencyDelay.h"
#include "core/util/Smoother.h"

#include <array>
#include <vector>

namespace thunder::dsp
{

// Standard quality, chosen by measurement (tests/measure/PitchConfigMeasure.cpp):
// an 80 ms block keeps the latency at 80 ms, under the 100 ms target (PRD
// NFR-PERF-004), where the library's default (120 ms block) does not. The hop is
// 10 ms (8× overlap) rather than the default quarter-block: with 4× overlap,
// shorter blocks shifted notes up to ~20 cents sharp; with 8× the error stays
// within ~5 cents above 150 Hz and attacks smear less. The cost is CPU (about
// twice the default's).
inline constexpr PitchEngineConfig kStandardPitchConfig{0.08, 0.01, false};

// Eco and High (FR-CORE-013; PRD DEC-051), measured the same way: Eco keeps the
// 80 ms block with a 16 ms hop (5× overlap): the same latency for 40% less CPU,
// pitch within ~25 cents below 150 Hz. High uses the library's 120 ms block with
// a 15 ms hop: 120 ms of latency, the steadiest low notes and the least energy
// at wrong pitches.
inline constexpr PitchEngineConfig kEcoPitchConfig{0.08, 0.016, false};
inline constexpr PitchEngineConfig kHighPitchConfig{0.12, 0.015, false};

constexpr PitchEngineConfig pitchConfigFor (params::Quality quality) noexcept
{
    switch (quality)
    {
        case params::Quality::Eco:
            return kEcoPitchConfig;
        case params::Quality::Standard:
            return kStandardPitchConfig;
        case params::Quality::High:
            return kHighPitchConfig;
    }
    return kStandardPitchConfig;
}

// Shifts the pitch of the layer (PRD §7.2) with Signalsmith Stretch.
//
// Modes (`pitchMode`):
// - Octave: −2, −1, +1 or +2 octaves.
// - Semitone: −24…+24 semitones plus `pitchFine` cents (Fine applies only here).
// - Interval: a diatonic interval up or down that stays in the key set by Key
//   Root and Scale. The pitch tracker follows the melody note by note, and each
//   note gets its own in-key shift; without a clear note (chords, noise) the best
//   single fixed shift is used (IntervalFollower).
//
// Every change of shift, whether from automation, a new melody note or a mode
// change, glides over kShiftGlideSeconds. One Signalsmith instance does all
// modes: its overlapping 80 ms analysis windows blend the old and new
// transposition, which is what makes a mode change click-free. Two instances
// crossfaded would not work: a fresh instance is silent for its first 80 ms.
//
// Preserve Formants keeps the voice's spectral envelope where it was, so large
// upward shifts don't sound "chipmunky" (Signalsmith's formant compensation).
// It applies to upward shifts only; see PitchVoice::process() for why.
//
// Pitch B (PRD FR-PITCH-009, DEC-077) adds a second voice with a mode and a
// shift of its own, for two-part harmonies. Both voices hear the same input
// and notes and have the same latency. Level sets B against the first voice;
// the two together stay as loud as one, so adding a voice doesn't change how
// hard the rest of the chain is driven. Off, B costs nothing. Switched on, it
// first runs unheard for its latency (a fresh engine is silent until its input
// comes through), then fades in.
//
// Pitch Mix blends the shifted signal (both voices) with the unshifted input
// (delayed by the same latency, so they line up), with an equal-power law.
class PitchModule final : public Module
{
public:
    // The configuration follows the Quality it is prepared with.
    PitchModule();

    // Always this configuration, whatever the Quality (for measurements).
    explicit PitchModule (PitchEngineConfig engineConfig);

    void prepare (const PrepareSpec& spec) override;
    void reset() noexcept override;
    void process (juce::dsp::AudioBlock<float>& block, const ProcessContext& context) noexcept override;

    // Input latency + output latency of the pitch engine: the delay of the
    // shifted signal relative to its input.
    int getLatencySamples() const noexcept override { return latencySamples; }

    const PitchEngineConfig& getConfig() const noexcept { return config; }

    // Shift changes (automation, new notes, mode changes) glide over this time
    // (PRD FR-PITCH-010: ~10–20 ms).
    static constexpr double kShiftGlideSeconds = PitchVoice::kShiftGlideSeconds;

    // The shift currently applied, in semitones (after gliding).
    float getCurrentShift() const noexcept { return voiceA.getCurrentShift(); }

    // The shift the module is gliding towards.
    float getTargetShift() const noexcept { return voiceA.getTargetShift(); }

    // Pitch B, and whether it runs now (heard, or getting ready to be).
    const PitchVoice& getVoiceB() const noexcept { return voiceB; }
    bool isVoiceBRunning() const noexcept { return bRunning; }

    // The key set by Key Root and Scale, read every chunk.
    const music::Key& getKey() const noexcept { return key; }

    // Interval mode: whether a melody note is being followed (otherwise the
    // fixed fallback shift is in use).
    bool isTrackingNote() const noexcept { return voiceA.isTrackingNote(); }

private:
    static constexpr int kMaxChannels = 2;

    void updateVoiceB (const params::ParamSnapshot& p, int numSamples) noexcept;
    void addVoiceB (juce::dsp::AudioBlock<float>& block, int numSamples) noexcept;
    void mixWithUnshifted (juce::dsp::AudioBlock<float>& block, int numSamples) noexcept;

    PitchEngineConfig config;
    bool followsQuality = false;

    PitchVoice voiceA{params::kPitchVoiceA};
    PitchVoice voiceB{params::kPitchVoiceB};

    std::array<std::vector<float>, kMaxChannels> input;
    std::array<std::vector<float>, kMaxChannels> shiftedB;
    int numChannels = kMaxChannels;
    int latencySamples = 0;

    music::Key key;
    bool firstChunk = true;

    // Only runs while a voice is in Interval mode.
    music::PitchTracker tracker;
    bool trackerActive = false;

    util::LinearSmoother levelB; // linear gain, 0 while B is off
    bool bRunning = false;
    int bPriming = 0; // samples B still runs unheard after it was switched on

    // Pitch Mix: the unshifted input, delayed to line up with the shifted signal.
    util::LatencyDelay unshiftedDelay;
    util::LinearSmoother mix; // 0–1
};

} // namespace thunder::dsp
