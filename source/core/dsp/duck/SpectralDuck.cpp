#include "SpectralDuck.h"

#include "core/dsp/tone/ToneModule.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <utility>

namespace thunder::dsp
{

namespace
{
constexpr double kUpdateSeconds = 32.0 / 48000.0;
constexpr double kQuickestPowerSeconds = 0.005; // how fast a band's power is measured ...
constexpr double kPowerCycles = 1.5;            // ... or this many cycles of it, when that is longer
constexpr float kInaudibleDb = 0.001f;
constexpr double kCorrectionDepthDb = 12.0; // the depth at which the bells' overlap is measured

float coefficientFor (double seconds, double stepsPerSecond) noexcept
{
    return static_cast<float> (1.0 - std::exp (-1.0 / (std::max (seconds, 1.0e-4) * stepsPerSecond)));
}

// The response at `hz` of a bell at `centre` that cuts by `depthDb`, in dB, as
// the digital filter has it.
double bellDb (double hz, double centre, double sampleRate, double depthDb)
{
    const auto pi = juce::MathConstants<double>::pi;
    const auto x = std::tan (pi * hz / sampleRate) / std::tan (pi * centre / sampleRate);
    const auto detune = SpectralDuck::kQ * (x - 1.0 / x);
    const auto a = std::pow (10.0, -depthDb / 40.0);
    return 20.0 * std::log10 (std::abs (std::complex<double> (a, detune) / std::complex<double> (1.0 / a, detune)));
}
} // namespace

double SpectralDuck::centreHz (int band) noexcept
{
    return kLowestHz * std::exp2 (band / kBandsPerOctave);
}

float SpectralDuck::shareOf (float power, float strongest) noexcept
{
    if (!(power > 0.0f) || !(strongest > 0.0f))
        return 0.0f;
    const auto under = 10.0f * std::log10 (strongest / power);
    return std::clamp (1.0f - under / kRangeDb, 0.0f, 1.0f);
}

void SpectralDuck::prepare (double sampleRate, double attackSeconds) noexcept
{
    rate = sampleRate;
    interval = std::max (1, static_cast<int> (std::lround (kUpdateSeconds * rate)));
    attackCoeff = coefficientFor (attackSeconds, rate / interval);

    usedBands = 0;
    for (std::size_t b = 0; b < kBands; ++b)
    {
        const auto centre = centreHz (static_cast<int> (b));
        if (centre > ToneModule::kMaxNormalisedCutoff * rate)
            break;
        ++usedBands;

        const auto g = std::tan (juce::MathConstants<double>::pi * centre / rate);
        const auto a1 = 1.0 / (1.0 + g * (g + 1.0 / kQ));
        keyG[b] = static_cast<float> (g);
        keyA1[b] = static_cast<float> (a1);
        keyA2[b] = static_cast<float> (g * a1);
        powerCoeff[b] = coefficientFor (std::max (kQuickestPowerSeconds, kPowerCycles / centre), rate);
        bells[b].g = static_cast<float> (g);
    }
    prepareCorrection();
    reset();
}

// The bells' overlap as a table: what band `b`'s bell does at the centre of
// each band, for every dB of its depth. Its inverse gives the depths whose sum
// is what the bands should be reduced by.
void SpectralDuck::prepareCorrection()
{
    const auto n = static_cast<std::size_t> (usedBands);
    std::array<std::array<double, 2 * kBands>, kBands> m{};
    for (std::size_t row = 0; row < n; ++row)
    {
        for (std::size_t b = 0; b < n; ++b)
            m[row][b] =
                -bellDb (centreHz (static_cast<int> (row)), centreHz (static_cast<int> (b)), rate, kCorrectionDepthDb) /
                kCorrectionDepthDb;
        m[row][n + row] = 1.0;
    }

    // Gauss–Jordan. The diagonal (1) outweighs the overlap, so no pivoting.
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto scale = 1.0 / m[i][i];
        for (std::size_t c = 0; c < 2 * n; ++c)
            m[i][c] *= scale;
        for (std::size_t row = 0; row < n; ++row)
        {
            if (row == i)
                continue;
            const auto f = m[row][i];
            for (std::size_t c = 0; c < 2 * n; ++c)
                m[row][c] -= f * m[i][c];
        }
    }

    for (std::size_t row = 0; row < n; ++row)
        for (std::size_t b = 0; b < n; ++b)
            correction[row][b] = static_cast<float> (m[row][n + b]);
}

void SpectralDuck::reset() noexcept
{
    untilUpdate = interval;
    keyState = {};
    power = {};
    reductions = {};
    applied = {};
    for (auto& bell : bells)
    {
        const auto g = bell.g;
        bell = {};
        bell.g = g;
        aim (bell, 0.0f);
        bell.a1 = bell.a1End;
        bell.mix = bell.mixEnd;
    }
}

bool SpectralDuck::isSettledAtZero() const noexcept
{
    return std::none_of (bells.begin(), bells.end(), [] (const Bell& bell) { return bell.active; });
}

float SpectralDuck::getLargestReductionDb() const noexcept
{
    return *std::max_element (applied.begin(), applied.end());
}

void SpectralDuck::process (float* const* layer, int numChannels, const float* const* key, int numSamples,
                            const Control& control) noexcept
{
    releaseCoeff = coefficientFor (control.releaseSeconds, rate / interval);

    for (int done = 0; done < numSamples;)
    {
        const auto count = std::min (untilUpdate, numSamples - done);
        listen (key, done, count);
        reduce (layer, std::min (numChannels, kMaxChannels), done, count);
        done += count;
        untilUpdate -= count;
        if (untilUpdate == 0)
        {
            update (control.wantedDb[done - 1], control.presence[done - 1]);
            untilUpdate = interval;
        }
    }
}

void SpectralDuck::listen (const float* const* key, int from, int count) noexcept
{
    // On local copies, so the compiler can run several bands at once: they don't
    // depend on each other.
    const auto g = keyG, a1 = keyA1, a2 = keyA2, follow = powerCoeff;
    constexpr auto peak = static_cast<float> (1.0 / kQ); // brings the band-pass's peak to 0 dB
    auto state = keyState;
    auto heard = power;

    for (int i = from; i < from + count; ++i)
    {
        Bands sum{};
        for (std::size_t ch = 0; ch < kChannels; ++ch)
        {
            const auto x = key[ch][i];
            auto& s = state[ch];
            for (std::size_t b = 0; b < kBands; ++b)
            {
                const auto d1 = x - s.s2[0][b];
                const auto bp1 = a1[b] * s.s1[0][b] + a2[b] * d1;
                const auto lp1 = s.s2[0][b] + g[b] * bp1;
                s.s1[0][b] = 2.0f * bp1 - s.s1[0][b];
                s.s2[0][b] = 2.0f * lp1 - s.s2[0][b];

                const auto d2 = peak * bp1 - s.s2[1][b];
                const auto bp2 = a1[b] * s.s1[1][b] + a2[b] * d2;
                const auto lp2 = s.s2[1][b] + g[b] * bp2;
                s.s1[1][b] = 2.0f * bp2 - s.s1[1][b];
                s.s2[1][b] = 2.0f * lp2 - s.s2[1][b];

                sum[b] += bp2 * bp2;
            }
        }
        for (std::size_t b = 0; b < kBands; ++b)
            heard[b] += follow[b] * (sum[b] - heard[b]);
    }

    keyState = state;
    power = heard;
}

void SpectralDuck::aim (Bell& bell, float reductionDb) const noexcept
{
    // Simper's bell: the band-pass, with a damping that widens as it deepens,
    // added to the input so that its centre is cut by exactly `reductionDb`.
    const auto a = std::pow (10.0f, -reductionDb / 40.0f);
    const auto k = 1.0f / (static_cast<float> (kQ) * a);
    bell.a1End = 1.0f / (1.0f + bell.g * (bell.g + k));
    bell.mixEnd = k * (a * a - 1.0f);
}

void SpectralDuck::update (float wantedDb, float presence) noexcept
{
    const auto n = static_cast<std::size_t> (usedBands);
    const auto strongest = *std::max_element (power.begin(), power.end());
    for (std::size_t b = 0; b < n; ++b)
    {
        const auto wanted = wantedDb > 0.0f ? wantedDb * shareOf (power[b], strongest) : 0.0f;
        auto& r = reductions[b];
        r += (wanted > r ? attackCoeff : releaseCoeff) * (wanted - r);
        if (wanted <= 0.0f && r < kInaudibleDb)
            r = 0.0f;
        applied[b] = r * presence;
    }

    const auto step = 1.0f / static_cast<float> (interval);
    for (std::size_t b = 0; b < n; ++b)
    {
        auto depth = 0.0f;
        for (std::size_t from = 0; from < n; ++from)
            depth += correction[b][from] * applied[from];
        if (depth < kInaudibleDb) // a bell never boosts
            depth = 0.0f;

        auto& bell = bells[b];
        bell.a1 = bell.a1End; // no rounding left over from the steps
        bell.mix = bell.mixEnd;
        const auto wasCutting = bell.mixEnd < 0.0f;
        aim (bell, depth);
        bell.a1Step = (bell.a1End - bell.a1) * step;
        bell.mixStep = (bell.mixEnd - bell.mix) * step;
        if (!wasCutting && depth <= 0.0f)
        {
            bell.active = false;
            bell.s1 = {};
            bell.s2 = {};
        }
        else
        {
            bell.active = true;
        }
    }
}

void SpectralDuck::reduce (float* const* layer, int numChannels, int from, int count) noexcept
{
    // Both channels side by side; a mono layer goes through twice.
    auto* left = layer[0] + from;
    auto* right = layer[numChannels > 1 ? 1 : 0] + from;

    for (auto& bell : bells)
    {
        if (!bell.active)
            continue;

        auto b = bell;
        for (int i = 0; i < count; ++i)
        {
            b.a1 += b.a1Step;
            b.mix += b.mixStep;
            const auto a2 = b.g * b.a1;
            const auto a3 = b.g * a2;

            const float x[] = {left[i], right[i]};
            float out[2];
            for (std::size_t ch = 0; ch < kChannels; ++ch)
            {
                const auto d = x[ch] - b.s2[ch];
                const auto bp = b.a1 * b.s1[ch] + a2 * d;
                const auto lp = b.s2[ch] + a2 * b.s1[ch] + a3 * d;
                b.s1[ch] = 2.0f * bp - b.s1[ch];
                b.s2[ch] = 2.0f * lp - b.s2[ch];
                out[ch] = x[ch] + b.mix * bp;
            }
            right[i] = out[1];
            left[i] = out[0];
        }
        bell = b;
    }
}

} // namespace thunder::dsp
