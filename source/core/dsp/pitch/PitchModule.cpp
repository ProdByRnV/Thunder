#include "PitchModule.h"

#include "core/music/KeyParams.h"
#include "core/util/Crossfade.h"

#include <algorithm>
#include <cmath>

namespace thunder::dsp
{

using params::ParamId;

PitchModule::PitchModule()
    : followsQuality (true)
{
}

PitchModule::PitchModule (PitchEngineConfig engineConfig)
    : config (engineConfig)
{
}

void PitchModule::prepare (const PrepareSpec& spec)
{
    if (followsQuality)
        config = pitchConfigFor (spec.quality);

    numChannels = std::clamp (spec.numChannels, 1, kMaxChannels);

    voiceA.prepare (spec, numChannels, config);
    voiceB.prepare (spec, numChannels, config);
    latencySamples = voiceA.getLatencySamples();

    for (auto* buffers : {&input, &shiftedB})
        for (auto& channel : *buffers)
            channel.assign (static_cast<std::size_t> (spec.maxBlockSize), 0.0f);

    tracker.prepare (spec.sampleRate);
    unshiftedDelay.prepare (numChannels, latencySamples);

    mix.prepare (spec.sampleRate, util::kDefaultRampSeconds);
    levelB.prepare (spec.sampleRate, util::kBypassFadeSeconds);
    reset();
}

void PitchModule::reset() noexcept
{
    voiceA.reset();
    voiceB.reset();
    tracker.reset();
    unshiftedDelay.reset();
    trackerActive = false;
    firstChunk = true;
    bRunning = false;
    bPriming = 0;
}

void PitchModule::process (juce::dsp::AudioBlock<float>& block, const ProcessContext& context) noexcept
{
    const auto numSamples = static_cast<int> (block.getNumSamples());
    if (numSamples == 0)
        return;

    jassert (static_cast<std::size_t> (numSamples) <= input[0].size());
    jassert (static_cast<int> (block.getNumChannels()) >= numChannels);

    const auto& p = context.params;
    key = music::keyFromParams (p);

    // Signalsmith reads its input and writes its output separately.
    float* inputs[kMaxChannels] = {};
    float* outputs[kMaxChannels] = {};
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const auto index = static_cast<std::size_t> (ch);
        outputs[ch] = block.getChannelPointer (index);
        std::copy_n (outputs[ch], numSamples, input[index].data());
        inputs[ch] = input[index].data();
    }

    const auto mixTarget = std::clamp (p.get (ParamId::pitchMix) / 100.0f, 0.0f, 1.0f);
    if (firstChunk)
        mix.snapTo (mixTarget);
    else
        mix.setTarget (mixTarget);
    updateVoiceB (p, numSamples);
    firstChunk = false;

    // The tracker starts fresh each time a voice needs it again.
    if (voiceA.isInIntervalMode (p) || (bRunning && voiceB.isInIntervalMode (p)))
    {
        if (!trackerActive)
        {
            tracker.reset();
            trackerActive = true;
        }
        tracker.process (inputs, numChannels, numSamples);
    }
    else
    {
        trackerActive = false;
    }

    voiceA.process (inputs, outputs, numSamples, p, key, tracker.getEstimate());

    if (bRunning)
    {
        float* shifted[kMaxChannels] = {shiftedB[0].data(), shiftedB[1].data()};
        voiceB.process (inputs, shifted, numSamples, p, key, tracker.getEstimate());
        addVoiceB (block, numSamples);
    }

    mixWithUnshifted (block, numSamples);
}

// Switches B on and off without a click, and sets its level.
void PitchModule::updateVoiceB (const params::ParamSnapshot& p, int numSamples) noexcept
{
    const auto on = p.isOn (ParamId::pitchBOn);
    const auto level = juce::Decibels::decibelsToGain (p.get (ParamId::pitchBLevel), -200.0f);

    if (firstChunk)
    {
        // Both voices start together: whoever reset the module waits for its latency.
        bRunning = on;
        bPriming = 0;
        levelB.snapTo (on ? level : 0.0f);
        return;
    }

    if (on && !bRunning)
    {
        voiceB.reset();
        bRunning = true;
        bPriming = latencySamples;
    }
    else if (bPriming > 0)
    {
        bPriming -= numSamples;
    }

    levelB.setTarget (on && bPriming <= 0 ? level : 0.0f);

    // Off and faded out, or switched off before it was ever heard.
    if (!on && !levelB.isSmoothing() && levelB.current() <= 0.0f)
    {
        bRunning = false;
        bPriming = 0;
    }
}

void PitchModule::addVoiceB (juce::dsp::AudioBlock<float>& block, int numSamples) noexcept
{
    if (!levelB.isSmoothing() && levelB.current() <= 0.0f)
        return; // still getting ready

    for (int i = 0; i < numSamples; ++i)
    {
        // Two different notes add up in power: together they stay as loud as one.
        const auto b = levelB.next();
        const auto a = 1.0f / std::sqrt (1.0f + b * b);
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* out = block.getChannelPointer (static_cast<std::size_t> (ch));
            out[i] = a * (out[i] + b * shiftedB[static_cast<std::size_t> (ch)][static_cast<std::size_t> (i)]);
        }
    }
}

void PitchModule::mixWithUnshifted (juce::dsp::AudioBlock<float>& block, int numSamples) noexcept
{
    // The unshifted input, delayed by the shifter's latency. Always kept running
    // so that turning Pitch Mix down never plays stale audio.
    float* unshifted[kMaxChannels] = {};
    for (int ch = 0; ch < numChannels; ++ch)
        unshifted[ch] = input[static_cast<std::size_t> (ch)].data();
    unshiftedDelay.process (unshifted, numChannels, numSamples);

    // Fully shifted (the default): nothing to blend.
    if (!mix.isSmoothing() && mix.current() >= 1.0f)
        return;

    // Equal-power: the shifted and unshifted signals are different pitches, so
    // this keeps the level steady across the knob.
    constexpr auto halfPi = juce::MathConstants<float>::halfPi;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto amount = mix.next();
        const auto shiftedGain = std::sin (amount * halfPi);
        const auto unshiftedGain = std::cos (amount * halfPi);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* out = block.getChannelPointer (static_cast<std::size_t> (ch));
            out[i] = out[i] * shiftedGain + unshifted[ch][i] * unshiftedGain;
        }
    }
}

} // namespace thunder::dsp
