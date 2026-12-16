// What MelodyAnalyzer says about sounds that are harder than the unit tests'
// (overlapping tails, detuned saws, a tune over chords, hiss, slow swells), and
// how long it takes. Hidden: run with ThunderTests "[melodymeasure]".

#include "support/TestSignals.h"

#include "core/analysis/MelodyAnalyzer.h"

#include <catch2/catch_test_macros.hpp>

#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

using namespace thunder;

namespace
{
constexpr double kRate = 48000.0;

struct Sound
{
    double attack = 0.002, decay = 0.0, release = 0.02; // seconds; decay 0 = held
    int harmonics = 6;
    int voices = 1; // detuned copies, spread across the stereo field
    float level = 0.2f;
};

void addNote (juce::AudioBuffer<float>& audio, double at, double note, double length, const Sound& s)
{
    const auto start = static_cast<int> (at * kRate);
    for (int v = 0; v < s.voices; ++v)
    {
        const auto spread = s.voices > 1 ? 2.0 * v / (s.voices - 1) - 1.0 : 0.0; // −1 … 1
        const auto tone = test::steadyTone (note + 0.12 * spread, kRate, length, s.harmonics, s.level);
        const auto shift = static_cast<std::size_t> (v * 37); // the copies don't start in phase
        for (std::size_t i = 0; i + shift < tone.size(); ++i)
        {
            const auto index = start + static_cast<int> (i);
            if (index >= audio.getNumSamples())
                break;
            const auto t = static_cast<double> (i) / kRate;
            auto e = std::min (1.0, t / s.attack) * std::min (1.0, (length - t) / s.release);
            if (s.decay > 0.0)
                e *= std::exp (-t / s.decay);
            const auto x = tone[i + shift] * static_cast<float> (e);
            audio.addSample (0, index, x * static_cast<float> (1.0 - 0.5 * spread));
            audio.addSample (1, index, x * static_cast<float> (1.0 + 0.5 * spread));
        }
    }
}

juce::AudioBuffer<float> silence (double seconds)
{
    juce::AudioBuffer<float> audio (2, static_cast<int> (seconds * kRate));
    audio.clear();
    return audio;
}

juce::AudioBuffer<float> tune (double spacing, double length, int notes, const Sound& s)
{
    constexpr double line[] = {62, 65, 69, 67, 65, 64, 62, 57, 62, 64, 65, 67, 69, 70, 69, 62};
    auto audio = silence (spacing * notes + 1.0);
    for (int n = 0; n < notes; ++n)
        addNote (audio, n * spacing, line[n % 16], length, s);
    return audio;
}

void show (const std::string& what, const juce::AudioBuffer<float>& audio, const std::string& expected)
{
    const auto r = analysis::MelodyAnalyzer::analyse (audio, kRate);
    std::cout << std::left << std::setw (34) << what << std::right << std::fixed << std::setprecision (2) << " notes "
              << std::setw (3) << r.noteCount << "  /s " << std::setw (5) << r.notesPerSecond << "  range "
              << (r.hasRegister ? std::to_string (r.lowNote) + "-" + std::to_string (r.highNote) : std::string ("none"))
              << "  single " << r.singleNoteShare << "  bright " << std::setw (7) << r.brightnessHz << "  attack "
              << r.attackSharpness << "  LUFS " << std::setw (6) << r.loudnessLufs << "   (expected " << expected
              << ")\n";
}
} // namespace

TEST_CASE ("Melody analysis on harder sounds", "[.][melodymeasure]")
{
    std::cout << "\n";
    show ("Plucks with long tails", tune (0.25, 1.5, 32, {0.002, 0.5, 0.05, 6, 1, 0.2f}), "32 notes, 57-70, sharp");
    show ("Arpeggio, 16ths at 140", tune (0.107, 0.4, 64, {0.002, 0.12, 0.05, 8, 1, 0.2f}), "64 notes, 57-70, sharp");
    show ("Supersaw lead", tune (0.4, 0.38, 24, {0.005, 0.0, 0.05, 20, 7, 0.06f}), "24 notes, 57-70, sharp");
    show ("Supersaw pad, slow", tune (2.0, 2.4, 8, {0.5, 0.0, 0.6, 12, 7, 0.06f}), "8 notes, 57-69, soft");
    show ("Flute-like", tune (0.5, 0.52, 16, {0.06, 0.0, 0.06, 2, 1, 0.2f}), "16 notes, 57-70, soft-firm");
    show ("Sine plucks", tune (0.3, 0.28, 24, {0.002, 0.2, 0.02, 1, 1, 0.3f}), "24 notes, 57-70, sharp, 220-470 Hz");

    auto hiss = tune (0.3, 0.28, 24, {0.002, 0.2, 0.02, 6, 1, 0.2f});
    juce::Random random (5);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < hiss.getNumSamples(); ++i)
            hiss.addSample (ch, i, 0.003f * (2.0f * random.nextFloat() - 1.0f));
    show ("Plucks with tape hiss (-50 dB)", hiss, "24 notes, 57-70, sharp");

    auto loud = silence (9.0);
    for (int n = 0; n < 16; ++n)
        addNote (loud, 0.5 * n, n % 2 == 0 ? 62 : 69, 0.45, {0.002, 0.2, 0.02, 6, 1, n % 4 == 0 ? 0.4f : 0.06f});
    show ("Accents 16 dB over the rest", loud, "16 notes, 62-69, sharp");

    auto chords = silence (9.0);
    constexpr double progression[4][3] = {{50, 57, 65}, {46, 53, 62}, {41, 53, 60}, {48, 55, 64}};
    for (int c = 0; c < 4; ++c)
        for (const auto note : progression[c])
            addNote (chords, 2.0 * c, note, 1.95, {0.02, 0.0, 0.1, 8, 1, 0.12f});
    show ("Held chords", chords, "4 starts, 41-65");
    auto both = chords;
    const auto top = tune (0.5, 0.45, 16, {0.002, 0.25, 0.02, 6, 1, 0.2f});
    for (int ch = 0; ch < 2; ++ch)
        both.addFrom (ch, 0, top, ch, 0, std::min (top.getNumSamples(), both.getNumSamples()));
    show ("Tune over the chords", both, "16 starts, 41-70, sharp");

    auto bass = silence (8.0);
    constexpr double low[] = {29, 29, 32, 24};
    for (int n = 0; n < 8; ++n)
        addNote (bass, 1.0 * n, low[n % 4], 0.95, {0.002, 0.6, 0.05, 3, 1, 0.4f});
    show ("808 bass (F1, G#1, C1)", bass, "8 notes, 24-32, sharp");

    const auto wobble = test::tone (
        [] (double t) { return 69.0 + 2.0 * std::floor (t / 1.5) + 0.5 * std::sin (test::kTwoPi * 6.0 * t); }, kRate,
        6.0, 8);
    juce::AudioBuffer<float> lead (1, static_cast<int> (wobble.size()));
    lead.copyFrom (0, 0, wobble.data(), lead.getNumSamples());
    show ("Wide vibrato, legato", lead, "4 notes, 69-75, soft");
}

TEST_CASE ("Melody analysis time", "[.][melodymeasure]")
{
    for (const auto seconds : {8.0, 60.0, 300.0})
    {
        const auto audio = tune (0.25, 0.4, static_cast<int> ((seconds - 1.0) / 0.25), {0.002, 0.2, 0.02, 6, 1, 0.2f});
        const auto before = juce::Time::getMillisecondCounterHiRes();
        const auto r = analysis::MelodyAnalyzer::analyse (audio, kRate);
        const auto all = juce::Time::getMillisecondCounterHiRes() - before;
        const auto key = analysis::KeyDetector::analyse (audio, kRate);
        std::cout << std::setprecision (0) << seconds << " s of audio: " << all << " ms (the key alone "
                  << juce::Time::getMillisecondCounterHiRes() - before - all << " ms), " << r.noteCount << " notes"
                  << (key.valid ? "" : " ") << "\n";
    }
}
