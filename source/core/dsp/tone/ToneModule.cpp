#include "ToneModule.h"

#include <algorithm>
#include <cmath>

namespace thunder::dsp
{

using params::FilterSlope;
using params::ParamId;

namespace
{
// Damping (1/Q) of the Butterworth sections.
constexpr double kDampingSingle = 1.4142135623730951; // Q 0.7071
constexpr double kDampingFirst = 1.8477590650225735;  // Q 0.5412
constexpr double kDampingSecond = 0.7653668647301796; // Q 1.3066

constexpr double kSlopeFadeSeconds = 0.030; // ARCHITECTURE §5.5: mode crossfades ~30 ms
} // namespace

// The bell's gain at its frequency is A² with A = 10^(dB/40); its damping is
// 1/(Q·A), so a cut is the exact mirror of the same boost.
double ToneModule::midDamping (double decibels) noexcept
{
    return 1.0 / (kMidQ * std::pow (10.0, decibels / 40.0));
}

double ToneModule::midBandGain (double decibels) noexcept
{
    return midDamping (decibels) * (std::pow (10.0, decibels / 20.0) - 1.0);
}

void ToneModule::Mid::update (double rate) noexcept
{
    const auto db = static_cast<double> (decibels.current());
    const auto normalised = std::clamp (static_cast<double> (frequency.current()) / rate, 1.0 / rate,
                                        kMaxNormalisedCutoff);
    coefficients = Svf::Coefficients::make (normalised, midDamping (db));
    bandGain = static_cast<float> (midBandGain (db));
}

void ToneModule::Filter::setCutoff (double hz, double rate) noexcept
{
    const auto normalised = std::clamp (hz / rate, 1.0 / rate, kMaxNormalisedCutoff);
    cSingle = Svf::Coefficients::make (normalised, kDampingSingle);
    cFirst = Svf::Coefficients::make (normalised, kDampingFirst);
    cSecond = Svf::Coefficients::make (normalised, kDampingSecond);
}

void ToneModule::Filter::reset() noexcept
{
    single.reset();
    first.reset();
    second.reset();
}

float ToneModule::Filter::process (int channel, float x, float steep) noexcept
{
    const auto twoPole = single.process (channel, x, cSingle, highPass);
    const auto fourPole = second.process (channel, first.process (channel, x, cFirst, highPass), cSecond, highPass);

    // The two outputs are nearly the same signal, so a linear blend keeps the
    // level steady.
    return twoPole + steep * (fourPole - twoPole);
}

void ToneModule::prepare (const PrepareSpec& spec)
{
    sampleRate = spec.sampleRate;
    numChannels = std::clamp (spec.numChannels, 1, Svf::kMaxChannels);

    highPass.highPass = true;
    lowPass.highPass = false;
    for (auto* filter : {&highPass, &lowPass})
    {
        filter->cutoff.prepare (sampleRate, util::kFrequencyRampSeconds);
        filter->steepness.prepare (sampleRate, kSlopeFadeSeconds);
    }
    mid.frequency.prepare (sampleRate, util::kFrequencyRampSeconds);
    mid.decibels.prepare (sampleRate, util::kFrequencyRampSeconds);

    reset();
}

void ToneModule::reset() noexcept
{
    highPass.reset();
    lowPass.reset();
    mid.filter.reset();
    mid.active = false;
    firstChunk = true;
}

void ToneModule::process (juce::dsp::AudioBlock<float>& block, const ProcessContext& context) noexcept
{
    const auto numSamples = static_cast<int> (block.getNumSamples());
    if (numSamples == 0)
        return;

    const auto& p = context.params;
    const auto hpTarget = p.get (ParamId::hpFreq);
    const auto lpTarget = p.get (ParamId::lpFreq);
    const auto hpSteep = p.getChoice<FilterSlope> (ParamId::hpSlope) == FilterSlope::Db24 ? 1.0f : 0.0f;
    const auto lpSteep = p.getChoice<FilterSlope> (ParamId::lpSlope) == FilterSlope::Db24 ? 1.0f : 0.0f;
    const auto midHz = p.get (ParamId::toneMidFreq);
    const auto midDb = p.get (ParamId::toneMidGain);

    if (firstChunk)
    {
        highPass.cutoff.snapTo (hpTarget);
        lowPass.cutoff.snapTo (lpTarget);
        highPass.steepness.snapTo (hpSteep);
        lowPass.steepness.snapTo (lpSteep);
        highPass.setCutoff (hpTarget, sampleRate);
        lowPass.setCutoff (lpTarget, sampleRate);
        mid.frequency.snapTo (midHz);
        mid.decibels.snapTo (midDb);
        firstChunk = false;
    }
    else
    {
        highPass.cutoff.setTarget (hpTarget);
        lowPass.cutoff.setTarget (lpTarget);
        highPass.steepness.setTarget (hpSteep);
        lowPass.steepness.setTarget (lpSteep);
        mid.frequency.setTarget (midHz);
        mid.decibels.setTarget (midDb);
    }

    // The mid band runs while its gain is (or is moving) away from 0 dB, and
    // starts from silence when it comes back.
    const auto midWanted = mid.decibels.isSmoothing() || !juce::exactlyEqual (mid.decibels.current(), 0.0f);
    if (midWanted && !mid.active)
    {
        mid.filter.reset();
        mid.update (sampleRate);
    }
    mid.active = midWanted;
    if (!mid.active)
        mid.frequency.skip (numSamples);

    const auto channels = std::min (numChannels, static_cast<int> (block.getNumChannels()));
    float* data[Svf::kMaxChannels] = {};
    for (int ch = 0; ch < channels; ++ch)
        data[ch] = block.getChannelPointer (static_cast<std::size_t> (ch));

    for (int i = 0; i < numSamples; ++i)
    {
        // Coefficients are recomputed only while a cutoff is moving.
        for (auto* filter : {&highPass, &lowPass})
            if (filter->cutoff.isSmoothing())
                filter->setCutoff (filter->cutoff.next(), sampleRate);

        const auto hpSlope = highPass.steepness.next();
        const auto lpSlope = lowPass.steepness.next();

        if (mid.active)
        {
            if (mid.frequency.isSmoothing() || mid.decibels.isSmoothing())
            {
                mid.frequency.next();
                mid.decibels.next();
                mid.update (sampleRate);
            }

            for (int ch = 0; ch < channels; ++ch)
            {
                const auto x = highPass.process (ch, data[ch][i], hpSlope);
                const auto y = x + mid.bandGain * mid.filter.band (ch, x, mid.coefficients);
                data[ch][i] = lowPass.process (ch, y, lpSlope);
            }
        }
        else
        {
            for (int ch = 0; ch < channels; ++ch)
                data[ch][i] = lowPass.process (ch, highPass.process (ch, data[ch][i], hpSlope), lpSlope);
        }
    }
}

} // namespace thunder::dsp
