#include "MelodyAnalyzer.h"

#include "core/dsp/gain/LoudnessMeter.h"
#include "core/music/PitchTracker.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>

namespace thunder::analysis
{

namespace
{
// Below this a source counts as silent (−60 dBFS), and within a source
// anything 40 dB or more under its loudest moment does.
constexpr float kSilence = 1.0e-3f;
constexpr float kQuietShare = 0.01f;

// Files at lower rates than this hold too little to describe.
constexpr double kMinSampleRate = 8000.0;

// Less sound than this isn't a melody.
constexpr double kMinSoundSeconds = 0.25;

// The spectrogram.
constexpr double kWindowSeconds = 0.046; // 2048 samples at 44.1 kHz
constexpr double kHopSeconds = 0.01;
constexpr double kLowestHz = 40.0;
constexpr double kHighestHz = 16000.0;
constexpr int kBandsPerOctave = 24;
constexpr float kLogScale = 1000.0f;    // how far quiet partials are lifted before comparing frames
constexpr std::size_t kFluxLag = 2;     // frames
constexpr float kCentroidFloor = 1e-3f; // bins 60 dB under the frame's highest don't count

// Picking onsets, in frames of kHopSeconds.
constexpr int kPeakReach = 3;          // the highest flux within ±30 ms …
constexpr int kMeanReach = 10;         // … above the mean within ±100 ms …
constexpr float kTypicalShare = 0.20f; // … by this share of the source's strong peaks …
constexpr float kMinFlux = 0.045f;     // … and by at least this: detuned voices beating reach about 0.04
constexpr int kMinOnsetDistance = 5;   // 50 ms: faster than any playing

// Attacks.
constexpr double kAttackStep = 0.005;     // the steepest rise is measured over this
constexpr double kAttackLookBack = 0.05;  // the level before the note
constexpr double kAttackLookAhead = 0.15; // … and the peak after it starts
constexpr double kSharpAttack = 0.010;    // a rise this quick is as sharp as it gets
constexpr double kSoftAttack = 0.100;     // … and this slow is not sharp at all
constexpr double kLeastRiseDb = 1.0;      // a smaller step up in level is no attack
constexpr double kFullRiseDb = 6.0;       // … and from here it counts in full

// Register.
constexpr double kMinNoteShare = 0.02;      // of the voiced time
constexpr double kMinChordNoteShare = 0.05; // of the tonal frames
constexpr double kMelodicShare = 0.5;       // more than this much single notes: use the pitch tracker
constexpr double kMinTonalShare = 0.2;      // fewer tonal frames than this: no register at all
constexpr float kPartialFloor = 0.05f;      // −26 dB: above the window's own side lobes
constexpr std::size_t kMaxChordNotes = 10;  // more "notes" than this at once is noise
constexpr float kChordNoteFloor = 0.2f;     // −14 dB: a chord's notes are at least this strong
constexpr double kLowestNoteHz = 26.0;      // just under A0, the bottom of a piano
constexpr double kHighestNoteHz = 4200.0;   // just above C8, the top of one
constexpr float kFundamentalFloor = 0.08f;  // a tracked note must really sound at its own pitch
constexpr std::size_t kMinNoteFrames = 10;  // 100 ms: a shorter change of pitch is vibrato or a slide

// How often long loops ask whether to go on.
constexpr int kAskEvery = 64;

using NoteCounts = std::array<int, 128>;

// Reads the source as mono without copying all of it (5 minutes is a lot).
class Mono
{
public:
    explicit Mono (const juce::AudioBuffer<float>& a)
        : audio (a)
        , scale (1.0f / static_cast<float> (std::max (1, a.getNumChannels())))
    {
    }

    int size() const noexcept { return audio.getNumSamples(); }

    // `n` samples from `start`, with silence outside the source.
    void read (juce::int64 start, int n, float* destination) const
    {
        std::fill (destination, destination + n, 0.0f);
        const auto from = std::max<juce::int64> (start, 0);
        const auto to = std::min<juce::int64> (start + n, size());
        if (from >= to)
            return;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            juce::FloatVectorOperations::addWithMultiply (destination + (from - start),
                                                          audio.getReadPointer (ch, static_cast<int> (from)), scale,
                                                          static_cast<int> (to - from));
    }

private:
    const juce::AudioBuffer<float>& audio;
    float scale;
};

// Hann-windowed magnitude spectra; a full-scale sine reads about 1.
class Spectrum
{
public:
    Spectrum (double sampleRate, double windowSeconds)
        : order (juce::jlimit (5, 16, juce::roundToInt (std::log2 (windowSeconds * sampleRate))))
        , size (1 << order)
        , binHz (sampleRate / size)
        , fft (order)
        , window (static_cast<std::size_t> (size))
        , data (static_cast<std::size_t> (2 * size))
    {
        juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), static_cast<std::size_t> (size),
                                                                  juce::dsp::WindowingFunction<float>::hann, false);
    }

    // The spectrum around sample `centre`: size / 2 + 1 magnitudes.
    const std::vector<float>& at (const Mono& mono, juce::int64 centre)
    {
        mono.read (centre - size / 2, size, data.data());
        std::fill (data.begin() + size, data.end(), 0.0f);
        juce::FloatVectorOperations::multiply (data.data(), window.data(), size);
        fft.performFrequencyOnlyForwardTransform (data.data(), true);
        juce::FloatVectorOperations::multiply (data.data(), 4.0f / static_cast<float> (size), size / 2 + 1);
        return data;
    }

    int getSize() const noexcept { return size; }
    double getBinHz() const noexcept { return binHz; }
    int binFor (double hz) const noexcept { return juce::jlimit (1, size / 2, juce::roundToInt (hz / binHz)); }

private:
    int order;
    int size;
    double binHz;
    juce::dsp::FFT fft;
    std::vector<float> window;
    std::vector<float> data;
};

// The level every millisecond: the highest sample of the last 12 ms. Holding
// the peak rides over a low note's own cycles without blurring how fast a note
// starts, which averaging would.
class Envelope
{
public:
    Envelope (const Mono& mono, double sampleRate)
    {
        const auto step = std::max (1, juce::roundToInt (sampleRate * 0.001));
        stepSeconds = step / sampleRate;

        std::vector<float> chunk (static_cast<std::size_t> (step));
        std::vector<float> peaks;
        peaks.reserve (static_cast<std::size_t> (mono.size() / step + 1));
        for (juce::int64 start = 0; start < mono.size(); start += step)
        {
            mono.read (start, step, chunk.data());
            const auto range = juce::FloatVectorOperations::findMinAndMax (chunk.data(), step);
            peaks.push_back (std::max (-range.getStart(), range.getEnd()));
        }

        constexpr std::size_t kHold = 12;
        level.resize (peaks.size());
        for (std::size_t i = 0; i < peaks.size(); ++i)
        {
            const auto from = i + 1 > kHold ? i + 1 - kHold : 0;
            for (auto j = from; j <= i; ++j)
                level[i] = std::max (level[i], peaks[j]);
            highest = std::max (highest, level[i]);
        }
    }

    std::size_t indexAt (double seconds) const noexcept
    {
        if (level.empty() || seconds <= 0.0)
            return 0;
        return std::min (level.size() - 1, static_cast<std::size_t> (seconds / stepSeconds));
    }

    float at (double seconds) const noexcept { return level.empty() ? 0.0f : level[indexAt (seconds)]; }

    std::vector<float> level;
    float highest = 0.0f;
    double stepSeconds = 0.001;
};

// 0–1 for the note starting at about `onset` seconds. `next` is where the note
// after it starts: its attack isn't this note's.
double sharpnessOf (const Envelope& envelope, double onset, double next)
{
    const auto& level = envelope.level;
    const auto from = envelope.indexAt (onset - kAttackLookBack);
    const auto middle = envelope.indexAt (onset + 0.5 * kAttackLookBack);
    const auto to = std::max (middle, envelope.indexAt (std::min (onset + kAttackLookAhead, next - 0.02)));
    const auto at = [&level] (std::size_t i) { return level.begin() + static_cast<std::ptrdiff_t> (i); };

    const auto lowest = std::min_element (at (from), at (middle) + 1);
    const auto peak = std::max_element (lowest, at (to) + 1);
    const auto floor = static_cast<double> (*lowest);
    const auto top = static_cast<double> (*peak);
    if (top <= floor || top <= 0.0)
        return 0.0;

    // How long the whole rise would take at its steepest. Detuned voices drift
    // on upwards after a sudden start, so the time to the peak says little.
    const auto step = std::max (1, juce::roundToInt (kAttackStep / envelope.stepSeconds));
    double steepest = 0.0;
    for (auto x = lowest; x != peak; ++x)
    {
        const auto ahead = std::distance (x, peak) > step ? x + step : peak;
        steepest = std::max (steepest, static_cast<double> (*ahead) - static_cast<double> (*x));
    }
    const auto seconds = kAttackStep * (top - floor) / std::max (steepest, 1.0e-9);
    const auto speed =
        juce::jlimit (0.0, 1.0, std::log (kSoftAttack / seconds) / std::log (kSoftAttack / kSharpAttack));
    const auto riseDb = 20.0 * std::log10 (top / std::max (floor, top * 1.0e-3));
    return speed * juce::jlimit (0.0, 1.0, (riseDb - kLeastRiseDb) / (kFullRiseDb - kLeastRiseDb));
}

// The tracked note at each frame (−1 = none) turned into the frames where a
// new note begins: a change of pitch that lasts.
std::vector<std::size_t> pitchChanges (const std::vector<int>& notes)
{
    std::vector<std::size_t> changes;
    auto previous = -1;
    for (std::size_t i = 0; i < notes.size();)
    {
        auto end = i + 1;
        while (end < notes.size() && notes[end] == notes[i])
            ++end;
        if (notes[i] >= 0 && end - i >= kMinNoteFrames)
        {
            if (previous >= 0 && notes[i] != previous)
                changes.push_back (i);
            previous = notes[i];
        }
        i = end;
    }
    return changes;
}

// How many of the pitch changes no onset was found for: legato playing can move
// to a new note without any change of level or much change of spectrum.
int countLegatoNotes (const std::vector<std::size_t>& onsets, const std::vector<std::size_t>& changes)
{
    // Frames. The tracker can take a while to settle on a note after its start.
    constexpr std::size_t kBefore = 16, kAfter = 6;
    return static_cast<int> (std::count_if (changes.begin(), changes.end(),
                                            [&onsets] (std::size_t change)
                                            {
                                                return std::none_of (
                                                    onsets.begin(), onsets.end(), [change] (std::size_t onset)
                                                    { return onset + kBefore >= change && onset <= change + kAfter; });
                                            }));
}

// The frames where the new spectrum is richer than the one before: note starts.
std::vector<std::size_t> pickOnsets (const std::vector<float>& flux, const std::vector<bool>& sounding)
{
    const auto size = static_cast<int> (flux.size());
    const auto value = [&flux] (int i) { return flux[static_cast<std::size_t> (i)]; };

    std::vector<int> peaks;
    std::vector<float> heights;
    for (int i = 0; i < size; ++i)
    {
        auto highest = value (i) > 0.0f;
        for (int j = std::max (0, i - kPeakReach); highest && j <= std::min (size - 1, i + kPeakReach); ++j)
            highest = j < i ? value (i) > value (j) : value (i) >= value (j);

        // The window reaches a little ahead of the sound, so look there too.
        auto heard = false;
        for (int j = i; !heard && j <= std::min (size - 1, i + kPeakReach); ++j)
            heard = sounding[static_cast<std::size_t> (j)];
        if (!highest || !heard)
            continue;

        float sum = 0.0f;
        const auto from = std::max (0, i - kMeanReach), to = std::min (size - 1, i + kMeanReach);
        for (int j = from; j <= to; ++j)
            sum += value (j);
        peaks.push_back (i);
        heights.push_back (value (i) - sum / static_cast<float> (to - from + 1));
    }
    if (peaks.empty())
        return {};

    // The source's strong peaks: nearly the highest, so one click can't set the bar.
    auto sorted = heights;
    const auto strong = sorted.begin() + static_cast<std::ptrdiff_t> (0.9 * static_cast<double> (sorted.size() - 1));
    std::nth_element (sorted.begin(), strong, sorted.end());
    const auto threshold = std::max (kMinFlux, kTypicalShare * *strong);

    std::vector<std::size_t> onsets;
    auto last = -kMinOnsetDistance;
    for (std::size_t i = 0; i < peaks.size(); ++i)
    {
        if (heights[i] < threshold || peaks[i] - last < kMinOnsetDistance)
            continue;
        last = peaks[i];
        onsets.push_back (static_cast<std::size_t> (peaks[i]));
    }
    return onsets;
}

// Adds the notes sounding together in one spectrum to `notes`: every partial
// that isn't an overtone of a lower one. Returns false if the frame isn't made
// of notes.
bool addChordNotes (const std::vector<float>& magnitudes, const Spectrum& spectrum, NoteCounts& notes)
{
    const auto first = std::max (2, spectrum.binFor (kLowestNoteHz));
    const auto last = std::min (spectrum.getSize() / 2 - 2, spectrum.binFor (kHighestNoteHz));
    const auto m = [&magnitudes] (int k) { return magnitudes[static_cast<std::size_t> (k)]; };

    float highest = 0.0f;
    for (int k = first; k <= last; ++k)
        highest = std::max (highest, m (k));
    if (highest <= 0.0f)
        return false;

    std::vector<std::pair<double, float>> found; // frequency, magnitude; lowest first
    for (int k = first; k <= last; ++k)
    {
        if (m (k) < highest * kPartialFloor || m (k) <= m (k - 1) || m (k) < m (k + 1))
            continue;

        const auto a = std::log (static_cast<double> (m (k - 1)) + 1.0e-12);
        const auto b = std::log (static_cast<double> (m (k)) + 1.0e-12);
        const auto c = std::log (static_cast<double> (m (k + 1)) + 1.0e-12);
        const auto bend = a - 2.0 * b + c;
        const auto offset = std::abs (bend) > 1.0e-12 ? juce::jlimit (-0.5, 0.5, 0.5 * (a - c) / bend) : 0.0;
        const auto hz = (k + offset) * spectrum.getBinHz();

        const auto isOvertone = std::any_of (found.begin(), found.end(),
                                             [hz, level = m (k)] (const auto& lower)
                                             {
                                                 const auto ratio = hz / lower.first;
                                                 const auto nearest = std::round (ratio);
                                                 return nearest >= 2.0 && nearest <= 12.0 &&
                                                        std::abs (ratio / nearest - 1.0) < 0.015 && // a quarter tone
                                                        level <= 1.1f * lower.second;
                                             });
        if (isOvertone)
            continue;
        if (found.size() == kMaxChordNotes)
            return false;
        found.emplace_back (hz, m (k));
    }

    NoteCounts here{};
    for (const auto& [hz, level] : found)
    {
        if (level < highest * kChordNoteFloor)
            continue;
        here[static_cast<std::size_t> (
            juce::jlimit (0, 127, juce::roundToInt (69.0 + 12.0 * std::log2 (hz / 440.0))))] = 1;
    }
    for (std::size_t n = 0; n < notes.size(); ++n)
        notes[n] += here[n];
    return true;
}

// The lowest, highest and middle note of those counted at least `minimum` times.
void setRegister (AnalysisResult& result, const NoteCounts& notes, double minimum)
{
    auto total = 0;
    for (int n = 0; n < 128; ++n)
    {
        const auto count = notes[static_cast<std::size_t> (n)];
        if (count == 0 || count < minimum)
            continue;
        if (total == 0)
            result.lowNote = n;
        result.highNote = n;
        total += count;
    }
    if (total == 0)
        return;

    result.hasRegister = true;
    auto passed = 0;
    for (int n = result.lowNote; n <= result.highNote; ++n)
    {
        const auto count = notes[static_cast<std::size_t> (n)];
        if (count == 0 || count < minimum)
            continue;
        passed += count;
        if (2 * passed >= total)
        {
            result.middleNote = n;
            return;
        }
    }
}
} // namespace

double MelodyAnalyzer::integratedLoudness (const juce::AudioBuffer<float>& audio, double sampleRate)
{
    constexpr double kSilent = -70.0;
    const auto channels = std::min (2, audio.getNumChannels());
    const auto length = audio.getNumSamples();
    if (channels == 0 || length == 0 || sampleRate <= 0.0)
        return kSilent;

    // Blocks of 400 ms every 100 ms, from the K-weighted energy of each 100 ms.
    const auto step = std::max (1, juce::roundToInt (0.1 * sampleRate));
    std::vector<double> steps (static_cast<std::size_t> ((length + step - 1) / step), 0.0);
    const auto weighting = dsp::LoudnessMeter::kWeighting (sampleRate);
    for (int ch = 0; ch < channels; ++ch)
    {
        const auto* samples = audio.getReadPointer (ch);
        std::array<std::array<double, 2>, 2> state{};
        for (int i = 0; i < length; ++i)
        {
            auto x = static_cast<double> (samples[i]);
            for (std::size_t s = 0; s < weighting.size(); ++s)
            {
                const auto& c = weighting[s];
                auto& z = state[s];
                const auto y = c.b0 * x + z[0];
                z[0] = c.b1 * x - c.a1 * y + z[1];
                z[1] = c.b2 * x - c.a2 * y;
                x = y;
            }
            steps[static_cast<std::size_t> (i / step)] += x * x;
        }
    }

    // One channel plays on both speakers: twice the energy.
    const auto scale = channels == 1 ? 2.0 : 1.0;
    const auto toLufs = [] (double power) { return -0.691 + 10.0 * std::log10 (power + 1.0e-20); };

    std::vector<double> blocks;
    for (std::size_t i = 0; i + 4 <= steps.size(); ++i)
        blocks.push_back (scale * (steps[i] + steps[i + 1] + steps[i + 2] + steps[i + 3]) / (4.0 * step));
    if (blocks.empty())
    {
        // Shorter than one block: all of it.
        double sum = 0.0;
        for (const auto e : steps)
            sum += e;
        blocks.push_back (scale * sum / length);
    }

    // Only blocks above −70 LUFS count, then only those within 10 LU of their mean.
    const auto meanAbove = [&blocks, &toLufs] (double gate)
    {
        double sum = 0.0;
        int count = 0;
        for (const auto power : blocks)
        {
            if (toLufs (power) <= gate)
                continue;
            sum += power;
            ++count;
        }
        return count > 0 ? sum / count : 0.0;
    };
    const auto ungated = meanAbove (kSilent);
    if (ungated <= 0.0)
        return kSilent;
    return std::max (kSilent, toLufs (meanAbove (std::max (kSilent, toLufs (ungated) - 10.0))));
}

AnalysisResult MelodyAnalyzer::analyse (const juce::AudioBuffer<float>& audio, double sampleRate,
                                        const KeepGoing& keepGoing)
{
    if (audio.getNumSamples() == 0 || audio.getNumChannels() == 0 || sampleRate <= 0.0)
        return {};

    const auto goOn = [&keepGoing] { return !keepGoing || keepGoing(); };
    const Mono mono (audio);
    AnalysisResult result;
    if (sampleRate < kMinSampleRate)
    {
        result.key = KeyDetector::analyse (audio, sampleRate);
        return result;
    }

    // ---- Key, and the notes of single lines --------------------------------
    KeyDetector detector;
    detector.prepare (sampleRate);
    detector.setMemorySeconds (0.0);
    music::PitchTracker tracker;
    tracker.prepare (sampleRate);

    std::vector<int> tracked; // the note after each hop, −1 = none
    const auto trackerHop = music::PitchTracker::kHopSize * tracker.getDecimation();
    {
        std::vector<float> block (static_cast<std::size_t> (trackerHop));
        auto asked = 0;
        for (juce::int64 start = 0; start < mono.size(); start += trackerHop)
        {
            if (++asked % kAskEvery == 0 && !goOn())
                return {};
            const auto n = static_cast<int> (std::min<juce::int64> (trackerHop, mono.size() - start));
            mono.read (start, n, block.data());
            detector.push (block.data(), n);

            const float* channel[] = {block.data()};
            tracker.process (channel, 1, n);
            const auto& estimate = tracker.getEstimate();
            tracked.push_back (estimate.voiced ? juce::jlimit (0, 127, estimate.note) : -1);
        }
    }
    result.key = detector.getEstimate();

    const Envelope envelope (mono, sampleRate);
    if (envelope.highest < kSilence || !goOn())
        return result;
    const auto quiet = std::max (kSilence, envelope.highest * kQuietShare);

    // ---- The spectrogram: flux and brightness -------------------------------
    Spectrum spectrum (sampleRate, kWindowSeconds);
    const auto hop = std::max (1, juce::roundToInt (sampleRate * kHopSeconds));
    const auto hopSeconds = hop / sampleRate;
    const auto numFrames = static_cast<std::size_t> (mono.size() / hop + 1);

    // Band edges, two per semitone; where bins are wider than that, one band per bin.
    std::vector<int> edges;
    const auto top = std::min (kHighestHz, 0.45 * sampleRate);
    for (int band = 0;; ++band)
    {
        const auto hz = kLowestHz * std::pow (2.0, static_cast<double> (band) / kBandsPerOctave);
        const auto bin = spectrum.binFor (hz);
        if (edges.empty() || bin > edges.back())
            edges.push_back (bin);
        if (hz >= top)
            break;
    }
    const auto numBands = edges.size() - 1;
    if (edges.size() < 2)
        return result;

    // Levels relative to the loudest moment, so a quiet recording reads the same.
    const auto gain = kLogScale / envelope.highest;

    std::array<std::vector<float>, kFluxLag + 1> history; // log band levels of the latest frames
    for (auto& h : history)
        h.assign (numBands, 0.0f);

    std::vector<float> flux (numFrames, 0.0f);
    std::vector<bool> sounding (numFrames, false);
    double centroidSum = 0.0, centroidWeight = 0.0;

    // The tracker reports what the last 40 ms held, so it trails by half of that.
    std::vector<int> notes (numFrames, -1);
    NoteCounts noteCounts{};
    auto noteFrames = 0;
    const auto trackedAt = [&tracked, trackerHop, sampleRate] (double seconds)
    {
        const auto hopIndex = (seconds + 0.5 * music::PitchTracker::kWindowSeconds) * sampleRate / trackerHop;
        const auto i = static_cast<std::size_t> (hopIndex);
        return i < tracked.size() ? tracked[i] : -1;
    };

    for (std::size_t frame = 0; frame < numFrames; ++frame)
    {
        if (frame % static_cast<std::size_t> (kAskEvery) == 0 && !goOn())
            return {};

        const auto& magnitudes = spectrum.at (mono, static_cast<juce::int64> (frame) * hop);
        const auto level = envelope.at (static_cast<double> (frame) * hopSeconds);
        sounding[frame] = level >= quiet;

        auto& now = history[frame % history.size()];
        const auto& before = history[(frame + history.size() - kFluxLag) % history.size()];
        for (std::size_t band = 0; band < numBands; ++band)
        {
            float sum = 0.0f;
            for (int k = edges[band]; k < edges[band + 1]; ++k)
                sum += magnitudes[static_cast<std::size_t> (k)];
            now[band] = std::log10 (1.0f + gain * sum);
        }

        float rise = 0.0f;
        for (std::size_t band = 0; band < numBands; ++band)
        {
            auto earlier = before[band];
            if (band > 0)
                earlier = std::max (earlier, before[band - 1]);
            if (band + 1 < numBands)
                earlier = std::max (earlier, before[band + 1]);
            rise += std::max (0.0f, now[band] - earlier);
        }
        // A loop cut off in the middle of a note ends in a click, which isn't a note.
        if (static_cast<juce::int64> (frame) * hop + spectrum.getSize() / 2 <= mono.size())
            flux[frame] = rise / static_cast<float> (numBands);

        if (sounding[frame])
        {
            const auto from = magnitudes.begin() + edges.front();
            const auto to = magnitudes.begin() + edges.back();
            const auto highestBin = *std::max_element (from, to);
            const auto floor = kCentroidFloor * highestBin;
            double weighted = 0.0, total = 0.0;
            for (int k = edges.front(); k < edges.back(); ++k)
            {
                const auto m = magnitudes[static_cast<std::size_t> (k)];
                if (m < floor)
                    continue;
                weighted += k * spectrum.getBinHz() * static_cast<double> (m);
                total += static_cast<double> (m);
            }
            if (total > 0.0)
            {
                centroidSum += static_cast<double> (level) * std::log (weighted / total);
                centroidWeight += static_cast<double> (level);
            }

            // Overlapping notes can look like one much lower note that nobody plays.
            if (const auto note = trackedAt (static_cast<double> (frame) * hopSeconds); note >= 0)
            {
                const auto bin = spectrum.binFor (440.0 * std::pow (2.0, (note - 69) / 12.0));
                const auto atNote = std::max ({magnitudes[static_cast<std::size_t> (bin - 1)],
                                               magnitudes[static_cast<std::size_t> (bin)],
                                               magnitudes[static_cast<std::size_t> (bin + 1)]});
                if (atNote >= kFundamentalFloor * highestBin)
                {
                    notes[frame] = note;
                    ++noteCounts[static_cast<std::size_t> (note)];
                    ++noteFrames;
                }
            }
        }
    }

    const auto firstSound = std::find (sounding.begin(), sounding.end(), true);
    const auto soundFrames = std::count (sounding.begin(), sounding.end(), true);
    if (static_cast<double> (soundFrames) * hopSeconds < kMinSoundSeconds || centroidWeight <= 0.0)
        return result;

    const auto lastSound = std::find (sounding.rbegin(), sounding.rend(), true).base();
    result.seconds = static_cast<double> (std::distance (firstSound, lastSound)) * hopSeconds;
    result.brightnessHz = static_cast<float> (std::exp (centroidSum / centroidWeight));

    // ---- Note density and attacks --------------------------------------------
    const auto onsets = pickOnsets (flux, sounding);
    const auto notesFound = static_cast<int> (onsets.size()) + countLegatoNotes (onsets, pitchChanges (notes));

    // A note that began without an onset has no attack to speak of: it counts as 0.
    double sharpness = 0.0;
    for (std::size_t i = 0; i < onsets.size(); ++i)
    {
        const auto next = i + 1 < onsets.size() ? static_cast<double> (onsets[i + 1]) * hopSeconds : 1.0e9;
        sharpness += sharpnessOf (envelope, static_cast<double> (onsets[i]) * hopSeconds, next);
    }

    // Something sounds, so at least one note does, however slowly it swelled in.
    result.noteCount = std::max (1, notesFound);
    result.notesPerSecond = static_cast<float> (result.noteCount / std::max (1.0, result.seconds));
    result.attackSharpness = static_cast<float> (sharpness / result.noteCount);

    // ---- Register ------------------------------------------------------------
    const auto singleShare = static_cast<double> (noteFrames) / static_cast<double> (soundFrames);
    result.singleNoteShare = static_cast<float> (singleShare);

    if (singleShare >= kMelodicShare)
    {
        setRegister (result, noteCounts, kMinNoteShare * noteFrames);
    }
    else
    {
        // Longer windows: the notes of a low chord are only a few Hz apart.
        Spectrum fine (sampleRate, 8.0 * kWindowSeconds);
        const auto fineHop = fine.getSize() / 2;
        NoteCounts chordNotes{};
        int tonal = 0, heard = 0, asked = 0;
        for (juce::int64 centre = fineHop / 2; centre < mono.size(); centre += fineHop)
        {
            if (++asked % kAskEvery == 0 && !goOn())
                return {};
            if (envelope.at (static_cast<double> (centre) / sampleRate) < quiet)
                continue;
            ++heard;
            if (addChordNotes (fine.at (mono, centre), fine, chordNotes))
                ++tonal;
        }
        if (heard > 0 && tonal >= kMinTonalShare * heard)
            setRegister (result, chordNotes, kMinChordNoteShare * tonal);
    }

    result.loudnessLufs = static_cast<float> (integratedLoudness (audio, sampleRate));
    result.valid = true;
    return result;
}

} // namespace thunder::analysis
