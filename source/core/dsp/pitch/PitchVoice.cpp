#include "PitchVoice.h"

#include <cmath>

namespace thunder::dsp
{

using params::ParamId;
using params::PitchMode;

namespace
{
int octaveShift (params::PitchOctave octave) noexcept
{
    switch (octave)
    {
        case params::PitchOctave::Down2:
            return -24;
        case params::PitchOctave::Down1:
            return -12;
        case params::PitchOctave::Up1:
            return 12;
        case params::PitchOctave::Up2:
            return 24;
    }
    return 12;
}
} // namespace

void PitchVoice::prepare (const PrepareSpec& spec, int numChannels, const PitchEngineConfig& config)
{
    const auto blockSamples = static_cast<int> (std::lround (spec.sampleRate * config.blockSeconds));
    const auto intervalSamples = static_cast<int> (std::lround (spec.sampleRate * config.intervalSeconds));
    stretch.configure (numChannels, blockSamples, intervalSamples, config.splitComputation);

    follower.prepare (spec.sampleRate);
    shift.prepare (spec.sampleRate, kShiftGlideSeconds);
    formantState = -1;
    reset();
}

void PitchVoice::reset() noexcept
{
    stretch.reset();
    follower.reset();
    following = false;
    firstChunk = true;
}

float PitchVoice::targetShift (const params::ParamSnapshot& p) const noexcept
{
    switch (p.getChoice<PitchMode> (ids.mode))
    {
        case PitchMode::Octave:
            return static_cast<float> (octaveShift (p.getChoice<params::PitchOctave> (ids.octave)));

        case PitchMode::Semitone:
            return static_cast<float> (p.getInt (ids.semitones)) + p.get (ids.fine) / 100.0f;

        case PitchMode::Interval:
            return static_cast<float> (intervalShift);
    }

    return 0.0f;
}

void PitchVoice::applyFormants (bool preserve) noexcept
{
    const auto state = preserve ? 1 : 0;
    if (state == formantState)
        return;

    // A formant factor of 1 with pitch compensation keeps the spectral envelope
    // where it was while the harmonics move.
    stretch.setFormantFactor (1.0f, preserve);
    formantState = state;
}

void PitchVoice::process (const float* const* inputs, float* const* outputs, int numSamples,
                          const params::ParamSnapshot& p, const music::Key& key,
                          const music::PitchEstimate& note) noexcept
{
    // Interval mode follows the melody, starting fresh each time it is entered;
    // until there is a note, the fixed shift applies.
    if (isInIntervalMode (p))
    {
        if (!following)
        {
            follower.reset();
            following = true;
        }
        intervalShift = follower.update (note, key, p.getChoice<params::PitchInterval> (ids.interval),
                                         p.getChoice<params::PitchDirection> (ids.direction), numSamples);
    }
    else
    {
        following = false;
    }

    // The shift glides per chunk: Signalsmith applies it per analysis hop anyway.
    const auto target = targetShift (p);
    if (firstChunk)
    {
        shift.snapTo (target);
        firstChunk = false;
    }
    else
    {
        shift.setTarget (target);
    }

    const auto newShift = shift.skip (numSamples);
    if (!juce::exactlyEqual (newShift, appliedShift))
    {
        stretch.setTransposeSemitones (newShift);
        appliedShift = newShift;
    }

    // Formants are preserved on upward shifts only. Signalsmith's spectral
    // envelope is nearly empty below the input's fundamental, so preserving it on
    // a downward shift removes much of the new, lower fundamental (1–22 dB in
    // tests/measure/PitchModesMeasure.cpp): the low end a downward layer is for.
    // Upward is where shifting sounds "chipmunky" (PRD FR-PITCH-006). Switching
    // at 0 is seamless: there the compensation does nothing either way.
    applyFormants (p.isOn (ParamId::pitchFormant) && appliedShift > 0.0f);

    stretch.process (inputs, numSamples, outputs, numSamples);
}

} // namespace thunder::dsp
