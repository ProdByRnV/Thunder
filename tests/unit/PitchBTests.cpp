// Pitch B, the second pitch voice (PRD FR-PITCH-009, DEC-077; UI.md §11.1;
// ROADMAP T-1.4-03): both voices sound, at their own shifts and at the right
// levels, in time with each other and in key; switching B never clicks and off
// costs nothing; Thunderclap moves both; and the panel's two sides.

#include "support/TestSettings.h"
#include "support/TestSignals.h"

#include "core/dsp/pitch/PitchModule.h"
#include "core/generation/Generator.h"
#include "core/music/Scale.h"
#include "core/perform/PerformControls.h"
#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/ui/ParamUi.h"
#include "plugin/ui/theme/ThunderTheme.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace thunder;
using namespace thunder::test;
using Catch::Matchers::WithinAbs;
using dsp::PitchModule;
using params::ParamId;
using params::ParamSnapshot;
using params::PitchDirection;
using params::PitchInterval;
using params::PitchMode;

namespace
{
constexpr double kRate = 48000.0;

// The first voice `a` semitones and Pitch B `b` semitones from the input. (No
// formant preservation: it makes upward shifts quieter, the more the higher.)
ParamSnapshot twoVoices (int a, int b, float levelB = 0.0f)
{
    auto s = ParamSnapshot::defaults();
    s.set (ParamId::pitchFormant, 0.0f);
    setSemitoneShift (s, static_cast<float> (a));
    s.set (ParamId::pitchBOn, 1.0f);
    setChoice (s, ParamId::pitchBMode, PitchMode::Semitone);
    s.set (ParamId::pitchBSemitones, static_cast<float> (b));
    s.set (ParamId::pitchBLevel, levelB);
    return s;
}

// Level of the `hz` component of s[from, to), in dB (Goertzel over 0.1 s at a
// time, wide enough for a shift a few cents off).
double levelAt (const std::vector<float>& s, std::size_t from, std::size_t to, double hz)
{
    constexpr std::size_t window = 4800;
    const auto coeff = 2.0 * std::cos (kTwoPi * hz / kRate);
    auto total = 0.0;
    auto windows = 0;
    for (auto start = from; start + window <= to; start += window, ++windows)
    {
        double s1 = 0.0, s2 = 0.0;
        for (auto i = start; i < start + window; ++i)
        {
            const auto s0 = static_cast<double> (s[i]) + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        total += std::max (0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2);
    }
    const auto amplitude = std::sqrt (std::max (1.0e-20, total / std::max (1, windows))) * 2.0 / window;
    return 20.0 * std::log10 (amplitude);
}

double rmsDb (const std::vector<float>& s, std::size_t from, std::size_t to)
{
    return 10.0 * std::log10 (energy (s, from, to) / static_cast<double> (to - from));
}

double shifted (double hz, int semitones)
{
    return hz * std::pow (2.0, semitones / 12.0);
}

// Runs `input` through `pitch` in chunks, with the settings for each.
template<typename SettingsFor>
std::vector<float> run (PitchModule& pitch, const std::vector<float>& input, SettingsFor&& settingsFor)
{
    const TransportState transport;
    auto left = input, right = input;
    for (std::size_t start = 0, chunk = 0; start < input.size(); start += 256, ++chunk)
    {
        const auto n = std::min<std::size_t> (256, input.size() - start);
        float* channels[] = {left.data() + start, right.data() + start};
        juce::dsp::AudioBlock<float> block (channels, 2, n);
        const ParamSnapshot settings = settingsFor (chunk);
        pitch.process (block, ProcessContext{transport, settings});
    }
    return left;
}

float largestStep (const std::vector<float>& s, std::size_t from, std::size_t to)
{
    auto largest = 0.0f;
    for (auto i = std::max<std::size_t> (from, 1); i < to; ++i)
        largest = std::max (largest, std::abs (s[i] - s[i - 1]));
    return largest;
}

bool identical (const std::vector<float>& a, const std::vector<float>& b)
{
    return std::equal (a.begin(), a.end(), b.begin(), b.end(),
                       [] (float x, float y) { return juce::exactlyEqual (x, y); });
}
} // namespace

TEST_CASE ("Pitch B adds its own note, at its level, without making the layer louder", "[unit][pitch][pitchb]")
{
    const auto input = sine (440.0, kRate, 2.0, 0.25f);
    constexpr std::size_t from = 48000, to = 96000;

    PitchModule alone;
    alone.prepare ({kRate, 256, 2});
    auto onlyA = twoVoices (12, 0);
    onlyA.set (ParamId::pitchBOn, 0.0f);
    const auto one = run (alone, input, [&] (std::size_t) { return onlyA; });

    for (const auto levelB : {0.0f, -12.0f, 6.0f})
    {
        INFO ("level " << levelB);
        PitchModule pitch;
        pitch.prepare ({kRate, 256, 2});
        const auto both = run (pitch, input, [&] (std::size_t) { return twoVoices (12, 7, levelB); });
        CHECK_THAT (pitch.getCurrentShift(), WithinAbs (12.0, 1e-4));
        CHECK_THAT (pitch.getVoiceB().getCurrentShift(), WithinAbs (7.0, 1e-4));

        const auto a = levelAt (both, from, to, shifted (440.0, 12));
        const auto b = levelAt (both, from, to, shifted (440.0, 7));
        CHECK_THAT (b - a, WithinAbs (levelB, 1.0));
        CHECK_THAT (rmsDb (both, from, to), WithinAbs (rmsDb (one, from, to), 0.75));
    }
}

TEST_CASE ("Both voices come out together, at the reported latency", "[unit][pitch][pitchb]")
{
    for (const auto quality : {params::Quality::Eco, params::Quality::Standard, params::Quality::High})
    {
        PitchModule pitch;
        pitch.prepare ({kRate, 256, 2, quality});
        const auto out = run (pitch, impulse (static_cast<std::size_t> (kRate * 0.5), 1000),
                              [] (std::size_t) { return twoVoices (0, 0); });
        CHECK (peakIndex (out) == 1000u + static_cast<std::size_t> (pitch.getLatencySamples()));

        // Both at no shift are twice the same sound: √2 of it, with the pair's level.
        CHECK_THAT (out[peakIndex (out)], WithinAbs (std::sqrt (2.0), 0.02));
    }
}

TEST_CASE ("Pitch B off changes nothing and doesn't run", "[unit][pitch][pitchb]")
{
    const auto input = tone ([] (double t) { return 57.0 + 2.0 * std::floor (t * 4.0); }, kRate, 1.0, 6);
    auto plain = ParamSnapshot::defaults();
    auto prepared = plain; // every one of B's controls moved, but off
    setChoice (prepared, ParamId::pitchBMode, PitchMode::Semitone);
    prepared.set (ParamId::pitchBSemitones, -9.0f);
    prepared.set (ParamId::pitchBFine, 40.0f);
    prepared.set (ParamId::pitchBLevel, 12.0f);

    PitchModule first, second;
    first.prepare ({kRate, 256, 2});
    second.prepare ({kRate, 256, 2});
    CHECK (identical (run (first, input, [&] (std::size_t) { return plain; }),
                      run (second, input, [&] (std::size_t) { return prepared; })));
    CHECK_FALSE (second.isVoiceBRunning());
}

TEST_CASE ("Switching Pitch B and moving its level never clicks", "[unit][pitch][pitchb]")
{
    const auto input = sine (220.0, kRate, 4.0, 0.25f);
    PitchModule pitch;
    pitch.prepare ({kRate, 256, 2});

    // On at 1 s, off at 2 s, then short presses: shorter than the latency, and
    // back on in the middle of a fade out.
    auto ranAtTheEnd = true;
    const auto out = run (pitch, input,
                          [&] (std::size_t chunk)
                          {
                              const auto t = static_cast<double> (chunk) * 256.0 / kRate;
                              auto s = twoVoices (12, 7, t < 1.5 ? 0.0f : 9.0f);
                              const auto on = (t >= 1.0 && t < 2.0) || (t >= 2.4 && t < 2.43) ||
                                              (t >= 2.6 && t < 3.0) || (t >= 3.01 && t < 3.3);
                              s.set (ParamId::pitchBOn, on ? 1.0f : 0.0f);
                              if (chunk > 0 && t >= 3.4)
                                  ranAtTheEnd = pitch.isVoiceBRunning() && ranAtTheEnd;
                              return s;
                          });
    CHECK (allFinite (out));
    CHECK_FALSE (ranAtTheEnd); // off means off

    // The steepest two tones this loud can be, and a little for the glide.
    const auto steepest = kTwoPi * (shifted (220.0, 12) + shifted (220.0, 7)) / kRate * 0.25 / std::sqrt (2.0);
    CHECK (largestStep (out, 24000, out.size()) < 1.25 * steepest);

    // Heard once its first input has come through, and gone after the fade.
    const auto b = shifted (220.0, 7);
    CHECK (levelAt (out, 62400, 72000, b) > -20.0); // a 0.25 sine at 1/√2: −15 dB
    CHECK (levelAt (out, 24000, 48000, b) < -40.0); // only the first voice's spill
    CHECK (levelAt (out, 100800, 115200, b) < -40.0);
}

TEST_CASE ("Both voices follow a melody in key", "[unit][pitch][pitchb][interval]")
{
    // C, D, E flat, G in C minor: a 3rd above is E flat, F, G, B flat; a 5th
    // above is G, A flat, B flat, D.
    const std::vector<double> notes{72.0, 74.0, 75.0, 79.0};
    const std::vector<int> thirds{3, 3, 4, 3}, fifths{7, 6, 7, 7};
    auto s = ParamSnapshot::defaults();
    setChoice (s, ParamId::pitchMode, PitchMode::Interval);
    setChoice (s, ParamId::pitchInterval, PitchInterval::Third);
    s.set (ParamId::pitchBOn, 1.0f); // Interval, a 5th up, by default

    const auto input = tone (
        [&] (double t) { return notes[std::min<std::size_t> (3, static_cast<std::size_t> (t * 2.0))]; }, kRate, 2.0, 5);
    PitchModule pitch;
    pitch.prepare ({kRate, 256, 2});
    run (pitch, input,
         [&] (std::size_t chunk)
         {
             // Late in each note, the shifts of the chunk before.
             const auto t = static_cast<double> (chunk) * 256.0 / kRate;
             const auto note = static_cast<std::size_t> (t * 2.0);
             if (std::fmod (t, 0.5) > 0.3)
             {
                 INFO ("note " << note << " at " << t);
                 CHECK_THAT (pitch.getCurrentShift(), WithinAbs (thirds[note], 1e-3));
                 CHECK_THAT (pitch.getVoiceB().getCurrentShift(), WithinAbs (fifths[note], 1e-3));
             }
             return s;
         });
    CHECK (pitch.getVoiceB().isTrackingNote());
}

TEST_CASE ("Pitch B follows the melody while the first voice moves by octaves", "[unit][pitch][pitchb][interval]")
{
    auto s = ParamSnapshot::defaults(); // Octave +1
    s.set (ParamId::pitchBOn, 1.0f);
    setChoice (s, ParamId::pitchBInterval, PitchInterval::Third);
    setChoice (s, ParamId::pitchBDirection, PitchDirection::Down);

    PitchModule pitch;
    pitch.prepare ({kRate, 256, 2});
    run (pitch, tone ([] (double) { return 67.0; }, kRate, 0.6, 5), [&] (std::size_t) { return s; });
    CHECK_THAT (pitch.getCurrentShift(), WithinAbs (12.0, 1e-4));
    CHECK_THAT (pitch.getVoiceB().getCurrentShift(), WithinAbs (-4.0, 1e-4)); // G down to E flat
}

TEST_CASE ("Thunderclap dives both voices", "[unit][pitch][pitchb][perform]")
{
    auto s = ParamSnapshot::defaults(); // octave up; B a 5th up
    s.set (ParamId::pitchBOn, 1.0f);
    perform::applyThunderclap (s, 1.0f);
    CHECK (s.getInt (ParamId::pitchSemitones) == 0);
    CHECK (s.getChoice<PitchInterval> (ParamId::pitchBInterval) == PitchInterval::Fourth);
    CHECK (s.getChoice<PitchDirection> (ParamId::pitchBDirection) == PitchDirection::Down);
}

TEST_CASE ("Generated layers use Pitch B only where Pitch is locked", "[unit][pitch][pitchb][generation]")
{
    generation::Request request;
    request.current.set (ParamId::pitchBOn, 1.0f);
    request.current.set (ParamId::pitchBLevel, -6.0f);
    for (std::uint32_t seed = 0; seed < 50; ++seed)
    {
        request.seed = seed;
        request.locks.set (params::Group::Pitch, false);
        CHECK_FALSE (generation::generate (request).sound.isOn (ParamId::pitchBOn));
        request.locks.set (params::Group::Pitch, true);
        const auto kept = generation::generate (request).sound;
        CHECK (kept.isOn (ParamId::pitchBOn));
        CHECK_THAT (kept.get (ParamId::pitchBLevel), WithinAbs (-6.0, 1e-6));
    }
}

TEST_CASE ("The Pitch panel has a side for each voice", "[unit][ui][pitchb]")
{
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("ThunderPitchBTests-" + juce::Uuid().toString());
    temp.createDirectory();
    {
        ThunderProcessor processor;
        processor.setSettingsFile (temp.getChildFile ("settings.xml"));
        test::chooseMotion (temp.getChildFile ("settings.xml"));
        std::unique_ptr<juce::AudioProcessorEditor> owner (processor.createEditorAndMakeActive());
        auto& editor = dynamic_cast<ThunderEditor&> (*owner);
        editor.selectModule (0);

        const auto set = [&] (ParamId id, float v)
        {
            auto& p = ui::parameter (processor.getValueTreeState(), id);
            p.setValueNotifyingHost (p.convertTo0to1 (v));
        };
        const auto control = [&] (ParamId id) -> juce::Component&
        {
            juce::Component* found = nullptr;
            for (auto* child : editor.getModulePanel (0).getChildren())
                for (auto* c : child->getChildren())
                    if (c->getComponentID() == ui::paramIdString (id) ||
                        c->findChildWithID (ui::paramIdString (id)) != nullptr)
                        found = c;
            REQUIRE (found != nullptr);
            return *found;
        };

        // Off: there to set up, but dimmed. On: like the first voice's.
        CHECK (control (ParamId::pitchBMode).getAlpha() < 1.0f);
        CHECK (control (ParamId::pitchBLevel).getAlpha() < 1.0f);
        CHECK_FALSE (control (ParamId::pitchBOn).getAlpha() < 1.0f);
        CHECK_FALSE (control (ParamId::pitchMode).getAlpha() < 1.0f);
        set (ParamId::pitchBOn, 1.0f);
        CHECK_FALSE (control (ParamId::pitchBMode).getAlpha() < 1.0f);
        CHECK_FALSE (control (ParamId::pitchBInterval).getAlpha() < 1.0f);

        // In every pair of modes: each side shows its mode's controls, and
        // nothing overlaps or leaves the panel.
        const std::vector<ParamId> all{
            ParamId::pitchMode,       ParamId::pitchOctave,     ParamId::pitchInterval, ParamId::pitchDirection,
            ParamId::pitchSemitones,  ParamId::pitchFine,       ParamId::pitchMix,      ParamId::pitchFormant,
            ParamId::pitchBOn,        ParamId::pitchBMode,      ParamId::pitchBOctave,  ParamId::pitchBInterval,
            ParamId::pitchBDirection, ParamId::pitchBSemitones, ParamId::pitchBFine,    ParamId::pitchBLevel};
        for (const auto a : {PitchMode::Octave, PitchMode::Interval, PitchMode::Semitone})
            for (const auto b : {PitchMode::Octave, PitchMode::Interval, PitchMode::Semitone})
            {
                INFO ("modes " << static_cast<int> (a) << " and " << static_cast<int> (b));
                set (ParamId::pitchMode, static_cast<float> (a));
                set (ParamId::pitchBMode, static_cast<float> (b));
                CHECK (control (ParamId::pitchOctave).isVisible() == (a == PitchMode::Octave));
                CHECK (control (ParamId::pitchInterval).isVisible() == (a == PitchMode::Interval));
                CHECK (control (ParamId::pitchFine).isVisible() == (a == PitchMode::Semitone));
                CHECK (control (ParamId::pitchBOctave).isVisible() == (b == PitchMode::Octave));
                CHECK (control (ParamId::pitchBDirection).isVisible() == (b == PitchMode::Interval));
                CHECK (control (ParamId::pitchBSemitones).isVisible() == (b == PitchMode::Semitone));

                std::vector<juce::Rectangle<int>> placed;
                for (const auto id : all)
                {
                    auto& c = control (id);
                    if (!c.isVisible())
                        continue;
                    INFO (ui::paramIdString (id));
                    CHECK_FALSE (c.getBounds().isEmpty());
                    CHECK (c.getParentComponent()->getLocalBounds().contains (c.getBounds()));
                    for (const auto& other : placed)
                        CHECK_FALSE (c.getBounds().intersects (other));
                    placed.push_back (c.getBounds());
                }
            }

        processor.editorBeingDeleted (owner.get());
        owner.reset();
    }
    temp.deleteRecursively();
}

