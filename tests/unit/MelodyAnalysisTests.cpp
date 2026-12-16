// Melody analysis (PRD FR-GEN-001; ROADMAP T-1.1-01/02): synthetic melodies
// with known note counts, registers, attacks, brightness and loudness are
// described correctly, whatever their level or sample rate; chords, noise and
// silence are told apart; and a saved analysis comes back the same or not at all.

#include "support/TestSignals.h"

#include "core/analysis/MelodyAnalyzer.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <functional>
#include <initializer_list>
#include <vector>

using namespace thunder;
using analysis::AnalysisResult;
using analysis::MelodyAnalyzer;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace
{
struct Voice
{
    double attackSeconds = 0.002;
    double decaySeconds = 0.0; // time constant; 0 = held at full level until the release
    double releaseSeconds = 0.02;
    int harmonics = 5;
    float level = 0.3f;
};

// Plays chords (or single notes) one after another, `spacing` seconds apart,
// each `length` seconds long.
juce::AudioBuffer<float> play (const std::vector<std::vector<double>>& chords, double spacing, double length,
                               const Voice& voice = {}, double sampleRate = 48000.0)
{
    juce::AudioBuffer<float> audio (
        2, static_cast<int> ((spacing * static_cast<double> (chords.size()) + std::max (0.0, length - spacing)) *
                             sampleRate));
    audio.clear();
    for (std::size_t c = 0; c < chords.size(); ++c)
    {
        const auto start = static_cast<int> (static_cast<double> (c) * spacing * sampleRate);
        for (const auto note : chords[c])
        {
            const auto tone = test::steadyTone (note, sampleRate, length, voice.harmonics, voice.level);
            for (int i = 0; i < static_cast<int> (tone.size()) && start + i < audio.getNumSamples(); ++i)
            {
                const auto t = i / sampleRate;
                auto envelope = std::min (1.0, t / voice.attackSeconds);
                envelope *= std::min (1.0, (length - t) / voice.releaseSeconds);
                if (voice.decaySeconds > 0.0)
                    envelope *= std::exp (-t / voice.decaySeconds);
                const auto v = tone[static_cast<std::size_t> (i)] * static_cast<float> (envelope);
                audio.addSample (0, start + i, v);
                audio.addSample (1, start + i, v);
            }
        }
    }
    return audio;
}

std::vector<std::vector<double>> line (std::initializer_list<double> notes, int times = 1)
{
    std::vector<std::vector<double>> chords;
    for (int i = 0; i < times; ++i)
        for (const auto note : notes)
            chords.push_back ({note});
    return chords;
}

juce::AudioBuffer<float> toBuffer (const std::vector<float>& samples)
{
    juce::AudioBuffer<float> audio (1, static_cast<int> (samples.size()));
    audio.copyFrom (0, 0, samples.data(), static_cast<int> (samples.size()));
    return audio;
}

constexpr Voice kPluck{0.002, 0.15, 0.02, 5, 0.3f};
constexpr Voice kPad{0.30, 0.0, 0.25, 5, 0.3f};
} // namespace

// ---------------------------------------------------------------------------
// Note density
// ---------------------------------------------------------------------------

TEST_CASE ("Notes are counted at any speed", "[unit][melody]")
{
    struct Case
    {
        double spacing;
        int notes;
    };
    for (const auto& c : {Case{1.0, 8}, Case{0.5, 16}, Case{0.25, 32}, Case{0.125, 64}})
    {
        INFO ("A note every " << c.spacing << " s");
        const auto r = MelodyAnalyzer::analyse (
            play (line ({62, 65, 69, 67, 65, 64, 62, 57}, c.notes / 8), c.spacing, 0.9 * c.spacing, kPluck), 48000.0);
        REQUIRE (r.valid);
        CHECK (std::abs (r.noteCount - c.notes) <= c.notes / 16);
        CHECK_THAT (r.notesPerSecond, WithinRel (static_cast<float> (1.0 / c.spacing), 0.12f));
    }
}

TEST_CASE ("Repeated notes, legato lines and chords are counted as played", "[unit][melody]")
{
    SECTION ("The same note again")
    {
        const auto r = MelodyAnalyzer::analyse (play (line ({64, 64, 64, 64}, 4), 0.4, 0.38, kPluck), 48000.0);
        CHECK (std::abs (r.noteCount - 16) <= 1);
    }
    SECTION ("Legato: the pitch changes, the level doesn't")
    {
        static constexpr double notes[] = {62, 65, 69, 67, 65, 64, 62, 57};
        const auto samples =
            test::tone ([] (double t) { return notes[static_cast<int> (t / 0.5) % 8]; }, 48000.0, 8.0, 5);
        const auto r = MelodyAnalyzer::analyse (toBuffer (samples), 48000.0);
        CHECK (std::abs (r.noteCount - 16) <= 1);
    }
    SECTION ("A chord is one start, not three")
    {
        const auto r = MelodyAnalyzer::analyse (
            play ({{60, 64, 67}, {57, 60, 64}, {53, 57, 60}, {55, 59, 62}}, 1.0, 0.95, kPluck), 48000.0);
        CHECK (r.noteCount == 4);
    }
    SECTION ("A loop cut off while its last note rings")
    {
        const auto whole = play (line ({60, 63, 67, 70}, 4), 0.5, 1.5, {0.002, 0.25, 0.05, 4, 0.3f});
        juce::AudioBuffer<float> loop (2, 8 * 48000);
        for (int ch = 0; ch < 2; ++ch)
            loop.copyFrom (ch, 0, whole, ch, 0, loop.getNumSamples());
        const auto r = MelodyAnalyzer::analyse (loop, 48000.0);
        CHECK (r.noteCount == 16);
        CHECK_THAT (r.notesPerSecond, WithinAbs (2.0f, 0.02f));
    }
    SECTION ("Legato on a soft sound with few overtones")
    {
        constexpr Voice flute{0.06, 0.0, 0.06, 2, 0.2f};
        const auto r =
            MelodyAnalyzer::analyse (play (line ({62, 65, 69, 67, 65, 64, 62, 57}, 2), 0.5, 0.52, flute), 48000.0);
        CHECK (std::abs (r.noteCount - 16) <= 1);
    }
    SECTION ("Vibrato isn't new notes")
    {
        const auto samples =
            test::tone ([] (double t) { return 69.0 + 0.3 * std::sin (test::kTwoPi * 5.5 * t); }, 48000.0, 6.0, 5);
        const auto r = MelodyAnalyzer::analyse (toBuffer (samples), 48000.0);
        CHECK (r.noteCount <= 2);
    }
}

TEST_CASE ("A slow detuned pad isn't busy and isn't sharp", "[unit][melody]")
{
    // Detuned voices drift in and out of phase all the time, which changes the
    // spectrum without starting a note.
    constexpr Voice slow{0.5, 0.0, 0.6, 12, 0.08f};
    juce::AudioBuffer<float> pad;
    for (const auto detune : {-0.12, -0.05, 0.0, 0.06, 0.12})
    {
        const auto voice = play (line ({62 + detune, 65 + detune, 69 + detune, 57 + detune}), 2.0, 2.4, slow);
        if (pad.getNumSamples() == 0)
            pad = voice;
        else
            for (int ch = 0; ch < 2; ++ch)
                pad.addFrom (ch, 0, voice, ch, 0, voice.getNumSamples());
    }
    const auto r = MelodyAnalyzer::analyse (pad, 48000.0);
    CHECK (r.noteCount >= 3);
    CHECK (r.noteCount <= 6);
    CHECK (r.attackSharpness < 0.35f);
    CHECK (r.lowNote == 57);
    CHECK (r.highNote == 69);
}

TEST_CASE ("Silence around a melody doesn't change how busy it is", "[unit][melody]")
{
    const auto tune = play (line ({62, 65, 69, 67}, 4), 0.25, 0.23, kPluck);
    juce::AudioBuffer<float> padded (2, tune.getNumSamples() + 6 * 48000);
    padded.clear();
    for (int ch = 0; ch < 2; ++ch)
        padded.copyFrom (ch, 3 * 48000, tune, ch, 0, tune.getNumSamples());

    const auto bare = MelodyAnalyzer::analyse (tune, 48000.0);
    const auto r = MelodyAnalyzer::analyse (padded, 48000.0);
    CHECK (r.noteCount == bare.noteCount);
    CHECK_THAT (r.seconds, WithinAbs (bare.seconds, 0.1));
    CHECK_THAT (r.notesPerSecond, WithinAbs (bare.notesPerSecond, 0.2f));
    CHECK_THAT (r.loudnessLufs, WithinAbs (bare.loudnessLufs, 0.3f));
}

// ---------------------------------------------------------------------------
// Register
// ---------------------------------------------------------------------------

TEST_CASE ("A melody's register is its lowest to its highest note", "[unit][melody]")
{
    const auto middle =
        MelodyAnalyzer::analyse (play (line ({62, 65, 69, 67, 65, 64, 62, 57}, 2), 0.4, 0.38, kPluck), 48000.0);
    REQUIRE (middle.hasRegister);
    CHECK (middle.lowNote == 57);
    CHECK (middle.highNote == 69);
    CHECK (middle.middleNote >= 62);
    CHECK (middle.middleNote <= 65);
    CHECK (middle.singleNoteShare > 0.7f);

    const auto bass = MelodyAnalyzer::analyse (play (line ({36, 43, 39, 48}, 3), 0.5, 0.48, {}), 48000.0);
    REQUIRE (bass.hasRegister);
    CHECK (bass.lowNote == 36);
    CHECK (bass.highNote == 48);

    // Below what the pitch tracker follows: an 808 line.
    const auto sub =
        MelodyAnalyzer::analyse (play (line ({29, 29, 32, 24}, 2), 1.0, 0.95, {0.002, 0.6, 0.05, 3, 0.4f}), 48000.0);
    REQUIRE (sub.hasRegister);
    CHECK (sub.lowNote == 24);
    CHECK (sub.highNote == 32);
    CHECK (sub.noteCount == 8);
}

TEST_CASE ("Notes ringing into each other don't invent a lower one", "[unit][melody]")
{
    const auto r = MelodyAnalyzer::analyse (
        play (line ({62, 65, 69, 67, 65, 64, 62, 57}, 4), 0.25, 1.5, {0.002, 0.5, 0.05, 6, 0.2f}), 48000.0);
    CHECK (std::abs (r.noteCount - 32) <= 2);
    REQUIRE (r.hasRegister);
    CHECK (r.lowNote == 57);
    CHECK (r.attackSharpness > 0.7f);
}

TEST_CASE ("Chords have a register too", "[unit][melody]")
{
    Voice held;
    held.harmonics = 6;
    held.level = 0.15f;
    const auto r = MelodyAnalyzer::analyse (
        play ({{48, 55, 64, 67}, {45, 52, 60, 64}, {53, 57, 60, 69}, {55, 59, 62, 71}}, 1.5, 1.45, held), 48000.0);
    REQUIRE (r.valid);
    REQUIRE (r.hasRegister);
    CHECK (r.singleNoteShare < 0.5f);
    CHECK (r.lowNote == 45);
    CHECK (r.highNote == 71);
}

TEST_CASE ("Noise has no register and silence no analysis", "[unit][melody]")
{
    const auto noise = MelodyAnalyzer::analyse (toBuffer (test::whiteNoise (48000.0, 4.0)), 48000.0);
    CHECK (noise.valid);
    CHECK_FALSE (noise.hasRegister);
    CHECK (noise.singleNoteShare < 0.1f);

    juce::AudioBuffer<float> silence (2, 48000 * 4);
    silence.clear();
    CHECK_FALSE (MelodyAnalyzer::analyse (silence, 48000.0).valid);
    CHECK_FALSE (MelodyAnalyzer::analyse ({}, 48000.0).valid);
    CHECK_FALSE (MelodyAnalyzer::analyse (toBuffer (test::sine (440.0, 48000.0, 0.1)), 48000.0).valid);
    CHECK_FALSE (MelodyAnalyzer::analyse (toBuffer ({0.5f}), 48000.0).valid);
    CHECK_FALSE (MelodyAnalyzer::analyse (toBuffer (test::sine (100.0, 1000.0, 4.0)), 1000.0).valid);
}

// ---------------------------------------------------------------------------
// Brightness and attacks
// ---------------------------------------------------------------------------

TEST_CASE ("Brightness follows the overtones", "[unit][melody]")
{
    // A sine's centroid is its frequency.
    const auto sine = MelodyAnalyzer::analyse (toBuffer (test::sine (440.0, 48000.0, 3.0)), 48000.0);
    CHECK_THAT (sine.brightnessHz, WithinRel (440.0f, 0.03f));

    // With partials at 1/n the centroid is n·f0 / Σ(1/n).
    float previous = 0.0f;
    for (const auto harmonics : {2, 5, 12})
    {
        INFO (harmonics << " partials");
        double sum = 0.0;
        for (int h = 1; h <= harmonics; ++h)
            sum += 1.0 / h;
        const auto r = MelodyAnalyzer::analyse (toBuffer (test::steadyTone (57.0, 48000.0, 3.0, harmonics)), 48000.0);
        CHECK_THAT (r.brightnessHz, WithinRel (static_cast<float> (220.0 * harmonics / sum), 0.05f));
        CHECK (r.brightnessHz > previous);
        previous = r.brightnessHz;
    }
}

TEST_CASE ("Plucks are sharp, pads are soft", "[unit][melody]")
{
    const auto notes = line ({62, 65, 69, 67, 65, 64, 62, 57});
    const auto pluck = MelodyAnalyzer::analyse (play (notes, 0.5, 0.48, kPluck), 48000.0);
    auto medium = kPluck;
    medium.attackSeconds = 0.04;
    medium.decaySeconds = 0.0;
    const auto keys = MelodyAnalyzer::analyse (play (notes, 0.5, 0.48, medium), 48000.0);
    const auto pad = MelodyAnalyzer::analyse (play (notes, 1.0, 0.98, kPad), 48000.0);

    CHECK (pluck.attackSharpness > 0.85f);
    CHECK (keys.attackSharpness > 0.3f);
    CHECK (keys.attackSharpness < 0.75f);
    CHECK (pad.attackSharpness < 0.2f);

    // A legato line has no attacks of its own after the first note.
    const auto legato =
        test::tone ([] (double t) { return 60.0 + 2.0 * (static_cast<int> (t / 0.5) % 4); }, 48000.0, 8.0, 5);
    CHECK (MelodyAnalyzer::analyse (toBuffer (legato), 48000.0).attackSharpness < 0.3f);
}

// ---------------------------------------------------------------------------
// Loudness
// ---------------------------------------------------------------------------

TEST_CASE ("Loudness matches ITU-R BS.1770", "[unit][melody]")
{
    // A 997 Hz sine at full scale on one of two channels reads −3.01 LUFS.
    for (const auto rate : {44100.0, 48000.0, 96000.0})
    {
        INFO (rate);
        const auto sine = test::sine (997.0, rate, 5.0, 1.0f);
        juce::AudioBuffer<float> left (2, static_cast<int> (sine.size()));
        left.clear();
        left.copyFrom (0, 0, sine.data(), static_cast<int> (sine.size()));
        CHECK_THAT (MelodyAnalyzer::integratedLoudness (left, rate), WithinAbs (-3.01, 0.05));

        // On both, and as a mono file (which plays on both), twice the energy.
        auto both = left;
        both.copyFrom (1, 0, left, 0, 0, left.getNumSamples());
        CHECK_THAT (MelodyAnalyzer::integratedLoudness (both, rate), WithinAbs (0.0, 0.05));
        CHECK_THAT (MelodyAnalyzer::integratedLoudness (toBuffer (sine), rate), WithinAbs (0.0, 0.05));
    }

    // The gate: long silence after a sound doesn't make it quieter.
    const auto sine = test::sine (997.0, 48000.0, 5.0, 0.1f);
    auto padded = sine;
    padded.resize (sine.size() * 4, 0.0f);
    CHECK_THAT (MelodyAnalyzer::integratedLoudness (toBuffer (padded), 48000.0),
                WithinAbs (MelodyAnalyzer::integratedLoudness (toBuffer (sine), 48000.0), 0.3));

    juce::AudioBuffer<float> silence (2, 48000);
    silence.clear();
    CHECK_THAT (MelodyAnalyzer::integratedLoudness (silence, 48000.0), WithinAbs (-70.0, 1.0e-9));
}

// ---------------------------------------------------------------------------
// The same melody, however it was recorded
// ---------------------------------------------------------------------------

TEST_CASE ("Level and sample rate don't change the description", "[unit][melody]")
{
    const auto notes = line ({62, 65, 69, 67, 65, 64, 62, 57, 62, 64, 65, 67, 69, 70, 69, 62});
    const auto reference = MelodyAnalyzer::analyse (play (notes, 0.4, 0.38, kPluck), 48000.0);
    REQUIRE (reference.valid);
    REQUIRE (reference.key.valid);
    CHECK (reference.key.root == params::KeyRoot::D);

    const auto sameMelody = [&reference] (const AnalysisResult& r)
    {
        REQUIRE (r.valid);
        CHECK (r.key.sameKeyAs (reference.key));
        CHECK (std::abs (r.noteCount - reference.noteCount) <= 1);
        CHECK (r.lowNote == reference.lowNote);
        CHECK (r.highNote == reference.highNote);
        CHECK (std::abs (r.middleNote - reference.middleNote) <= 2);
        CHECK_THAT (r.brightnessHz, WithinRel (reference.brightnessHz, 0.08f));
        CHECK_THAT (r.attackSharpness, WithinAbs (reference.attackSharpness, 0.1f));
    };

    SECTION ("Quieter by 30 dB")
    {
        auto quiet = play (notes, 0.4, 0.38, kPluck);
        quiet.applyGain (juce::Decibels::decibelsToGain (-30.0f));
        const auto r = MelodyAnalyzer::analyse (quiet, 48000.0);
        sameMelody (r);
        CHECK_THAT (r.loudnessLufs, WithinAbs (reference.loudnessLufs - 30.0f, 0.2f));
    }
    for (const auto rate : {22050.0, 44100.0, 88200.0, 96000.0, 192000.0})
    {
        DYNAMIC_SECTION ("At " << rate << " Hz")
        {
            const auto r = MelodyAnalyzer::analyse (play (notes, 0.4, 0.38, kPluck, rate), rate);
            sameMelody (r);
            CHECK_THAT (r.loudnessLufs, WithinAbs (reference.loudnessLufs, 0.2f));
        }
    }
}

TEST_CASE ("Analysis repeats exactly and stops when asked", "[unit][melody]")
{
    const auto audio = play (line ({62, 65, 69, 67}, 4), 0.25, 0.23, kPluck);
    const auto a = MelodyAnalyzer::analyse (audio, 48000.0);
    const auto b = MelodyAnalyzer::analyse (audio, 48000.0);
    CHECK (a.toValueTree().isEquivalentTo (b.toValueTree()));

    auto asked = 0;
    const auto stopped = MelodyAnalyzer::analyse (audio, 48000.0, [&asked] { return ++asked < 4; });
    CHECK_FALSE (stopped.valid);
    CHECK (asked == 4); // it didn't carry on after being told to stop
}

// ---------------------------------------------------------------------------
// Saving
// ---------------------------------------------------------------------------

TEST_CASE ("A saved analysis comes back the same, or not at all", "[unit][melody][state]")
{
    AnalysisResult r;
    r.valid = true;
    r.key = {true, params::KeyRoot::FSharp, params::Scale::NaturalMinor, 0.82f, 12.5};
    r.seconds = 7.25;
    r.noteCount = 19;
    r.notesPerSecond = 2.62f;
    r.hasRegister = true;
    r.lowNote = 54;
    r.highNote = 73;
    r.middleNote = 61;
    r.singleNoteShare = 0.93f;
    r.brightnessHz = 1234.5f;
    r.attackSharpness = 0.71f;
    r.loudnessLufs = -17.3f;

    const auto xml = r.toValueTree().createXml();
    REQUIRE (xml != nullptr);
    const auto tree = juce::ValueTree::fromXml (*xml);
    const auto back = AnalysisResult::fromValueTree (tree);
    REQUIRE (back.valid);
    CHECK (back.key.sameKeyAs (r.key));
    CHECK (juce::exactlyEqual (back.key.confidence, r.key.confidence));
    CHECK (juce::exactlyEqual (back.key.seconds, r.key.seconds));
    CHECK (juce::exactlyEqual (back.seconds, r.seconds));
    CHECK (back.noteCount == r.noteCount);
    CHECK (juce::exactlyEqual (back.notesPerSecond, r.notesPerSecond));
    CHECK (back.hasRegister);
    CHECK (back.lowNote == r.lowNote);
    CHECK (back.highNote == r.highNote);
    CHECK (back.middleNote == r.middleNote);
    CHECK (juce::exactlyEqual (back.singleNoteShare, r.singleNoteShare));
    CHECK (juce::exactlyEqual (back.brightnessHz, r.brightnessHz));
    CHECK (juce::exactlyEqual (back.attackSharpness, r.attackSharpness));
    CHECK (juce::exactlyEqual (back.loudnessLufs, r.loudnessLufs));

    // No key and no register are answers too.
    AnalysisResult noise = r;
    noise.key = {};
    noise.hasRegister = false;
    const auto noiseBack = AnalysisResult::fromValueTree (noise.toValueTree());
    CHECK (noiseBack.valid);
    CHECK_FALSE (noiseBack.key.valid);
    CHECK_FALSE (noiseBack.hasRegister);

    // Nothing to save, nothing saved.
    CHECK_FALSE (AnalysisResult{}.toValueTree().isValid());
    CHECK_FALSE (AnalysisResult::fromValueTree ({}).valid);

    // Any damage: as if there were none.
    const auto damaged = [&tree] (const char* property, const juce::var& value)
    {
        auto copy = tree.createCopy();
        if (value.isVoid())
            copy.removeProperty (property, nullptr);
        else
            copy.setProperty (property, value, nullptr);
        return AnalysisResult::fromValueTree (copy).valid;
    };
    CHECK (damaged ("unknownLater", 3)); // extra values don't hurt
    CHECK_FALSE (damaged ("version", 99));
    CHECK_FALSE (damaged ("brightnessHz", {}));
    CHECK_FALSE (damaged ("brightnessHz", "bright"));
    CHECK_FALSE (damaged ("notesPerSecond", -1.0));
    CHECK_FALSE (damaged ("attackSharpness", 1.5));
    CHECK_FALSE (damaged ("highNote", 20)); // below the lowest
    CHECK_FALSE (damaged ("middleNote", 120));
    CHECK_FALSE (damaged ("keyRoot", 12));
    CHECK_FALSE (damaged ("keyScale", -1));
    CHECK_FALSE (damaged ("loudnessLufs", std::nan ("")));
}
