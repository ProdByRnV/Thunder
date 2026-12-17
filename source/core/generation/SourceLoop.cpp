#include "SourceLoop.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace thunder::generation
{

namespace
{
constexpr float kQuiet = 0.001f;            // −60 dBFS
constexpr double kWholeBars = 0.01;         // of a bar: the file is a whole number of bars long
constexpr double kOverhang = 1.0 / 16.0;    // of a bar: sound this little past a bar line isn't another bar
constexpr double kFadeInSeconds = 0.001;    // the loop's edges, so it repeats without a click
constexpr double kFadeOutSeconds = 0.005;   //
constexpr int kZeroCrossings = 24;          // the resampler's kernel, on each side
constexpr int kPhases = 512;                // its table, per zero crossing
constexpr int kFramesBetweenChecks = 16384; // of keepGoing

// One past the last sample that can be heard.
int endOfSound (const juce::AudioBuffer<float>& audio) noexcept
{
    auto end = 0;
    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
    {
        const auto* data = audio.getReadPointer (ch);
        for (int i = audio.getNumSamples(); i > end; --i)
            if (std::abs (data[i - 1]) > kQuiet)
            {
                end = i;
                break;
            }
    }
    return end;
}

// Half of a windowed sinc (Blackman), kPhases points per zero crossing.
std::vector<float> makeKernel()
{
    std::vector<float> kernel (static_cast<std::size_t> (kZeroCrossings * kPhases) + 2, 0.0f);
    for (int i = 0; i < kZeroCrossings * kPhases; ++i)
    {
        const auto x = static_cast<double> (i) / kPhases;
        const auto angle = juce::MathConstants<double>::pi * x;
        const auto sinc = i == 0 ? 1.0 : std::sin (angle) / angle;
        const auto window =
            0.42 + 0.5 * std::cos (angle / kZeroCrossings) + 0.08 * std::cos (2.0 * angle / kZeroCrossings);
        kernel[static_cast<std::size_t> (i)] = static_cast<float> (sinc * window);
    }
    return kernel;
}
} // namespace

TransportState SourceLoop::transportAt (int frame) const noexcept
{
    TransportState t;
    t.bpm = bpm;
    t.timeSigNumerator = timeSigNumerator;
    t.timeSigDenominator = timeSigDenominator;
    t.isPlaying = true;
    t.hasHostInfo = true;
    const auto position = frame / samplesPerQuarterNote();
    const auto bar = t.quarterNotesPerBar();
    t.ppqPosition = songStart + position;
    // The loop starts on a bar line; a hair of rounding must not put a bar's
    // first frame in the bar before.
    t.ppqLastBarStart = songStart + std::floor (position / bar + 1.0e-9) * bar;
    t.samplePosition = std::llround (t.ppqPosition * samplesPerQuarterNote());
    return t;
}

int countLoopBars (const source::SourceBuffer& source, double samplesPerBar)
{
    if (source.fromCapture && source.bpm > 0.0 && source.bars > 0)
        return source.bars;

    const auto offset = static_cast<double> (source.gridOffsetSamples);
    const auto whole = (source.audio.getNumSamples() - offset) / samplesPerBar;
    const auto nearest = std::round (whole);
    if (nearest >= 1.0 && std::abs (whole - nearest) <= kWholeBars)
        return static_cast<int> (nearest);

    const auto heard = (endOfSound (source.audio) - offset) / samplesPerBar;
    return std::max (1, static_cast<int> (std::ceil (heard - kOverhang)));
}

juce::AudioBuffer<float> resample (const juce::AudioBuffer<float>& input, double fromRate, double toRate, double start,
                                   int frames, const std::function<bool()>& keepGoing)
{
    juce::AudioBuffer<float> out (input.getNumChannels(), frames);
    out.clear();
    const auto available = input.getNumSamples();

    if (juce::approximatelyEqual (fromRate, toRate))
    {
        const auto first = static_cast<int> (std::llround (start));
        const auto from = std::max (0, first);
        const auto count = std::min (available - from, frames - (from - first));
        for (int ch = 0; ch < out.getNumChannels() && count > 0; ++ch)
            out.copyFrom (ch, from - first, input, ch, from, count);
        return out;
    }

    static const auto kernel = makeKernel();
    const auto step = fromRate / toRate;
    const auto cutoff = std::min (1.0, toRate / fromRate); // of the input's own bandwidth
    const auto reach = kZeroCrossings / cutoff;            // in input samples

    for (int i = 0; i < frames; ++i)
    {
        if (i % kFramesBetweenChecks == 0 && keepGoing && !keepGoing())
            return out;

        const auto centre = start + i * step;
        const auto from = std::max (0, static_cast<int> (std::ceil (centre - reach)));
        const auto to = std::min (available - 1, static_cast<int> (std::floor (centre + reach)));
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
        {
            const auto* data = input.getReadPointer (ch);
            auto sum = 0.0;
            for (int n = from; n <= to; ++n)
            {
                const auto at = std::abs (n - centre) * cutoff * kPhases;
                const auto index = static_cast<std::size_t> (at);
                const auto fraction = static_cast<float> (at - static_cast<double> (index));
                if (index + 1 < kernel.size())
                    sum += static_cast<double> (data[n] *
                                                (kernel[index] + (kernel[index + 1] - kernel[index]) * fraction));
            }
            out.setSample (ch, i, static_cast<float> (sum * cutoff));
        }
    }
    return out;
}

std::shared_ptr<const SourceLoop> makeSourceLoop (const source::SourceBuffer& source, const SongTempo& song,
                                                  double sampleRate, const std::function<bool()>& keepGoing)
{
    if (source.audio.getNumSamples() == 0 || source.sampleRate <= 0.0 || sampleRate <= 0.0)
        return nullptr;

    auto loop = std::make_shared<SourceLoop>();
    loop->sampleRate = sampleRate;
    loop->name = source.name;
    const auto knowsTempo = source.bpm > 0.0;
    loop->bpm = knowsTempo ? source.bpm : song.bpm;
    loop->timeSigNumerator = knowsTempo ? source.timeSigNumerator : song.timeSigNumerator;
    loop->timeSigDenominator = knowsTempo ? source.timeSigDenominator : song.timeSigDenominator;
    loop->songStart = source.songStart;

    const auto tempo = loop->transportAt (0);
    const auto secondsPerBar = tempo.samplesPerBar (1.0);
    const auto longest =
        std::clamp (static_cast<int> (SourceLoop::kMaxSeconds / secondsPerBar), 1, SourceLoop::kMaxBars);
    loop->bars = std::clamp (countLoopBars (source, tempo.samplesPerBar (source.sampleRate)), 1, longest);

    const auto frames = static_cast<int> (std::llround (loop->bars * tempo.samplesPerBar (sampleRate)));
    auto audio = resample (source.audio, source.sampleRate, sampleRate, static_cast<double> (source.gridOffsetSamples),
                           frames, keepGoing);
    if (keepGoing && !keepGoing())
        return nullptr;

    loop->audio.setSize (2, frames);
    for (int ch = 0; ch < 2; ++ch)
        loop->audio.copyFrom (ch, 0, audio, std::min (ch, audio.getNumChannels() - 1), 0, frames);

    const auto fadeIn = std::min (frames, static_cast<int> (kFadeInSeconds * sampleRate));
    const auto fadeOut = std::min (frames, static_cast<int> (kFadeOutSeconds * sampleRate));
    loop->audio.applyGainRamp (0, fadeIn, 0.0f, 1.0f);
    loop->audio.applyGainRamp (frames - fadeOut, fadeOut, 1.0f, 0.0f);

    if (loop->audio.getMagnitude (0, frames) <= kQuiet)
        return nullptr;
    return loop;
}

} // namespace thunder::generation
