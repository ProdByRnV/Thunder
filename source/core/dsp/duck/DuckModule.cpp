#include "DuckModule.h"

#include <algorithm>
#include <cmath>

namespace thunder::dsp
{

using params::ParamId;

namespace
{
constexpr float kInaudibleDb = 0.001f; // a reduction this small can stop without a step

float coefficientFor (double seconds, double sampleRate) noexcept
{
    return static_cast<float> (1.0 - std::exp (-1.0 / (std::max (seconds, 1.0e-4) * sampleRate)));
}
} // namespace

float DuckModule::reductionDb (float keyDb, float share) noexcept
{
    const auto loudness = std::clamp ((keyDb - kQuietKeyDb) / (kLoudKeyDb - kQuietKeyDb), 0.0f, 1.0f);
    return std::clamp (share, 0.0f, 1.0f) * kMaxReductionDb * loudness;
}

void DuckModule::prepare (const PrepareSpec& spec)
{
    sampleRate = spec.sampleRate;
    attackCoeff = coefficientFor (kAttackSeconds, sampleRate);
    peakReleaseCoeff = coefficientFor (kPeakReleaseSeconds, sampleRate);
    amount.prepare (sampleRate, util::kDefaultRampSeconds);
    releaseMs.prepare (sampleRate, util::kDefaultRampSeconds);
    envelopePresence.prepare (sampleRate, util::kDefaultRampSeconds);
    spectralPresence.prepare (sampleRate, util::kDefaultRampSeconds);
    spectral.prepare (sampleRate, kAttackSeconds);
    wantedDb.assign (static_cast<std::size_t> (spec.maxBlockSize), 0.0f);
    spectralShare.assign (static_cast<std::size_t> (spec.maxBlockSize), 0.0f);
    reset();
}

void DuckModule::reset() noexcept
{
    envelope = 0.0f;
    reduction = 0.0f;
    lastAppliedDb = 0.0f;
    spectral.reset();
    spectralRan = false;
    firstChunk = true;
}

void DuckModule::process (juce::dsp::AudioBlock<float>& block, const ProcessContext& context) noexcept
{
    const auto numSamples = static_cast<int> (block.getNumSamples());
    if (numSamples <= 0 || context.dryKey == nullptr)
        return;

    const auto& p = context.params;
    const auto amountTarget = std::clamp (p.get (ParamId::duckAmount) / 100.0f, 0.0f, 1.0f);
    const auto releaseTarget = p.get (ParamId::duckRelease);
    const auto mode = p.getChoice<params::DuckMode> (ParamId::duckMode);
    const auto isOn = p.isOn (ParamId::duckOn);
    const auto envelopeTarget = isOn && mode == params::DuckMode::Envelope ? 1.0f : 0.0f;
    const auto spectralTarget = isOn && mode == params::DuckMode::Spectral ? 1.0f : 0.0f;
    if (firstChunk)
    {
        amount.snapTo (amountTarget);
        releaseMs.snapTo (releaseTarget);
        envelopePresence.snapTo (envelopeTarget);
        spectralPresence.snapTo (spectralTarget);
        firstChunk = false;
    }
    else
    {
        amount.setTarget (amountTarget);
        releaseMs.setTarget (releaseTarget);
        envelopePresence.setTarget (envelopeTarget);
        spectralPresence.setTarget (spectralTarget);
    }

    // Nothing to do (the layer passes untouched) once it has faded out, or with
    // Amount at 0 once Release has let the layer back up: no reduction may be
    // left, or it would end in a jump. It starts from silence the next time.
    const auto hasEnded = [] (const util::LinearSmoother& s) { return !s.isSmoothing() && s.current() <= 0.0f; };
    const auto envelopeRuns = !hasEnded (envelopePresence);
    const auto spectralRuns = !hasEnded (spectralPresence) || !spectral.isSettledAtZero();
    const auto isIdle = hasEnded (amount) && reduction < kInaudibleDb && spectral.isSettledAtZero();
    if (spectralRan && (!spectralRuns || isIdle))
    {
        spectral.reset();
        spectralRan = false;
    }
    if ((!envelopeRuns && !spectralRuns) || isIdle)
    {
        amount.skip (numSamples);
        releaseMs.skip (numSamples);
        envelopePresence.skip (numSamples);
        spectralPresence.skip (numSamples);
        envelope = 0.0f;
        reduction = 0.0f;
        lastAppliedDb = 0.0f;
        return;
    }

    // Release changes slowly; its coefficient once per chunk is plenty.
    const auto releaseSeconds = static_cast<double> (releaseMs.skip (numSamples)) / 1000.0;
    const auto releaseCoeff = coefficientFor (releaseSeconds, sampleRate);

    const auto channels = static_cast<int> (block.getNumChannels());
    const auto* keyLeft = context.dryKey[0];
    const auto* keyRight = context.dryKey[1] != nullptr ? context.dryKey[1] : keyLeft;

    for (int i = 0; i < numSamples; ++i)
    {
        // A fast peak detector (fills the gaps between a note's peaks)...
        const auto key = std::max (std::abs (keyLeft[i]), std::abs (keyRight[i]));
        envelope += (key > envelope ? attackCoeff : peakReleaseCoeff) * (key - envelope);

        // ... sets the reduction it wants; the reduction itself rises in 5 ms
        // and recovers with Release.
        const auto keyDb = envelope > 1.0e-6f ? 20.0f * std::log10 (envelope) : -120.0f;
        const auto wanted = reductionDb (keyDb, amount.next());
        reduction += (wanted > reduction ? attackCoeff : releaseCoeff) * (wanted - reduction);
        lastAppliedDb = reduction * envelopePresence.next();
        wantedDb[static_cast<std::size_t> (i)] = wanted;
        spectralShare[static_cast<std::size_t> (i)] = spectralPresence.next();
        if (!envelopeRuns)
            continue;

        const auto gain = juce::Decibels::decibelsToGain (-lastAppliedDb);
        for (int ch = 0; ch < channels; ++ch)
            block.getChannelPointer (static_cast<std::size_t> (ch))[i] *= gain;
    }

    if (spectralRuns)
    {
        float* layer[SpectralDuck::kMaxChannels] = {block.getChannelPointer (0),
                                                    block.getChannelPointer (channels > 1 ? 1u : 0u)};
        const float* key[SpectralDuck::kMaxChannels] = {keyLeft, keyRight};
        spectral.process (layer, channels, key, numSamples, {wantedDb.data(), spectralShare.data(), releaseSeconds});
        spectralRan = true;
    }
}

} // namespace thunder::dsp
