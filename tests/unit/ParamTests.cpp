// The parameter table (PRD §9), value formatting (UI.md §4.3) and the
// per-block parameter snapshot.

#include "core/params/ParamDefs.h"
#include "core/params/ParamSnapshot.h"
#include "core/params/ParamText.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>

using namespace thunder::params;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace
{
juce::String text (ParamId id, float value)
{
    return toText (paramDef (id), value);
}

std::optional<float> parse (ParamId id, const juce::String& typed)
{
    return fromText (paramDef (id), typed);
}

bool parsesTo (ParamId id, const juce::String& typed, float expected)
{
    const auto value = parse (id, typed);
    return value.has_value() && std::abs (*value - expected) < 1.0e-4f;
}
} // namespace

TEST_CASE ("The parameter table holds every parameter, each with its release", "[unit][params]")
{
    // v0.5's 39, v1.0's 36, then each later release's (PRD §9.3–§9.11, §9.14).
    // `timeReverse`, reserved since v1.0, arrives in v2.2; `quality` and
    // `keyAutoDetect` aren't host parameters (DEC-050).
    const std::array<std::string_view, 9> v2_0{"pitchBOn",       "pitchBMode",      "pitchBOctave",
                                               "pitchBInterval", "pitchBDirection", "pitchBSemitones",
                                               "pitchBFine",     "pitchBLevel",     "shapeCustom"};
    const std::array<std::string_view, 4> v2_1{"spacePreDelaySync", "spacePreDelayNote", "toneMidFreq", "toneMidGain"};
    const std::array<std::string_view, 2> v2_2{"timeReverse", "spaceSwell"};
    const std::array<std::string_view, 7> v2_3{"chainSlot1", "chainSlot2", "chainSlot3", "chainSlot4",
                                               "chainSlot5", "chainSlot6", "chainSlot7"};
    CHECK (kNumParams == 75u + v2_0.size() + v2_1.size() + v2_2.size() + v2_3.size());

    // v1.0's keep their places: what comes later goes behind them.
    CHECK (toIndex (ParamId::variationAmount) == 74u);
    for (std::size_t i = 0; i < v2_0.size(); ++i)
        CHECK (kParamDefs[75 + i].id == v2_0[i]);

    const std::array<std::string_view, 36> v1_0{
        "timeOn",           "halftimeSpeed",   "halftimeSmooth",    "grainScaleLock", "grainSync",
        "grainFreeze",      "staticOn",        "staticAmount",      "staticRate",     "staticSync",
        "staticRateSynced", "staticCharacter", "staticTgtPosition", "staticTgtPitch", "staticTgtFilter",
        "staticTgtPan",     "staticTgtLevel",  "autopanOn",         "autopanRate",    "autopanDepth",
        "shapeOn",          "shapeType",       "shapeRate",         "shapeDepth",     "shapeSmooth",
        "duckOn",           "duckAmount",      "duckRelease",       "duckMode",       "morphAmount",
        "stormAmount",      "strikeClap",      "strikeScatter",     "riserBars",      "riserGo",
        "variationAmount"};

    for (const auto& def : kParamDefs)
    {
        INFO (std::string (def.id));

        // IDs are plain identifiers: hosts and preset files store them.
        for (const auto c : def.id)
            CHECK (std::isalnum (static_cast<unsigned char> (c)));

        CHECK (findParam (def.id) == def.param);
        const auto isV1_0 = std::find (v1_0.begin(), v1_0.end(), def.id) != v1_0.end();
        const auto isV2_0 = std::find (v2_0.begin(), v2_0.end(), def.id) != v2_0.end();
        const auto isV2_1 = std::find (v2_1.begin(), v2_1.end(), def.id) != v2_1.end();
        const auto isV2_2 = std::find (v2_2.begin(), v2_2.end(), def.id) != v2_2.end();
        const auto isV2_3 = std::find (v2_3.begin(), v2_3.end(), def.id) != v2_3.end();
        CHECK (def.versionHint == (isV2_3   ? kReleaseV2_3
                                   : isV2_2 ? kReleaseV2_2
                                   : isV2_1 ? kReleaseV2_1
                                   : isV2_0 ? kReleaseV2_0
                                   : isV1_0 ? kReleaseV1_0
                                            : kReleaseV0_5));
        CHECK (def.automatable == (def.group != Group::Chain)); // an order isn't drawn as a curve

        if (def.kind == Kind::Choice)
            CHECK (def.numChoices() >= 2);
        else
            CHECK (def.choices.empty());
    }

    for (const auto id : v1_0)
        CHECK (findParam (id).has_value());
    CHECK (findParam ("timeReverse") == ParamId::timeReverse);
    CHECK_FALSE (findParam ("noSuchParameter").has_value());
}

TEST_CASE ("Parameter defaults follow the PRD", "[unit][params]")
{
    const auto defaults = ParamSnapshot::defaults();

    CHECK (defaults.getChoice<OutputMode> (ParamId::outputMode) == OutputMode::Blend);
    CHECK_THAT (defaults.get (ParamId::mix), WithinAbs (50.0, 1e-6));
    CHECK (defaults.isOn (ParamId::autoGain));
    CHECK (defaults.isOn (ParamId::safetyLimiter));
    CHECK (defaults.getChoice<KeyRoot> (ParamId::keyRoot) == KeyRoot::C);
    CHECK (defaults.getChoice<Scale> (ParamId::keyScale) == Scale::NaturalMinor);
    CHECK (defaults.getChoice<PitchMode> (ParamId::pitchMode) == PitchMode::Octave);
    CHECK (defaults.getChoice<PitchOctave> (ParamId::pitchOctave) == PitchOctave::Up1);
    CHECK (defaults.getChoice<PitchInterval> (ParamId::pitchInterval) == PitchInterval::Third);
    CHECK (defaults.getInt (ParamId::pitchSemitones) == 0);
    CHECK_THAT (defaults.get (ParamId::grainSize), WithinAbs (80.0, 1e-6));
    CHECK (defaults.getChoice<SpaceMode> (ParamId::spaceMode) == SpaceMode::Cloud);
    CHECK_THAT (defaults.get (ParamId::hpFreq), WithinAbs (200.0, 1e-6));
    CHECK (defaults.getChoice<FilterSlope> (ParamId::hpSlope) == FilterSlope::Db24);
    CHECK_THAT (defaults.get (ParamId::lpFreq), WithinAbs (16000.0, 1e-6));
    CHECK (defaults.getChoice<FilterSlope> (ParamId::lpSlope) == FilterSlope::Db12);
    CHECK_FALSE (defaults.isOn (ParamId::spacePreDelaySync)); // the knob's milliseconds, as before
    CHECK (preDelayNoteToSynced (static_cast<std::size_t> (defaults.getInt (ParamId::spacePreDelayNote))) ==
           SyncedRate::Sixteenth);
    CHECK_THAT (defaults.get (ParamId::toneMidFreq), WithinAbs (1000.0, 1e-6));
    CHECK_THAT (defaults.get (ParamId::toneMidGain), WithinAbs (0.0, 1e-6)); // changes nothing
    CHECK_THAT (defaults.get (ParamId::widthAmount), WithinAbs (100.0, 1e-6));

    // v1.0's modules arrive switched off, so older sounds don't change.
    for (const auto id : {ParamId::timeOn, ParamId::staticOn, ParamId::autopanOn, ParamId::shapeOn, ParamId::duckOn,
                          ParamId::grainSync, ParamId::grainFreeze, ParamId::shapeCustom, ParamId::pitchBOn})
        CHECK_FALSE (defaults.isOn (id));
    CHECK (defaults.isOn (ParamId::grainScaleLock));
    CHECK (defaults.getChoice<HalftimeSpeed> (ParamId::halftimeSpeed) == HalftimeSpeed::Half);
    CHECK (defaults.getChoice<TimeReverse> (ParamId::timeReverse) == TimeReverse::Off); // Halftime, as before
    CHECK (defaults.getChoice<SpaceSwell> (ParamId::spaceSwell) == SpaceSwell::Off);    // the reverb as it comes
    CHECK_THAT (defaults.get (ParamId::halftimeSmooth), WithinAbs (30.0, 1e-6));
    CHECK_THAT (defaults.get (ParamId::staticAmount), WithinAbs (30.0, 1e-6));
    CHECK_THAT (defaults.get (ParamId::staticRate), WithinAbs (0.5, 1e-6));
    CHECK (defaults.getChoice<SyncedRate> (ParamId::staticRateSynced) == SyncedRate::Bar1);
    CHECK (defaults.getChoice<StaticCharacter> (ParamId::staticCharacter) == StaticCharacter::Smooth);
    CHECK (defaults.getChoice<SyncedRate> (ParamId::autopanRate) == SyncedRate::Quarter);
    CHECK (defaults.getChoice<ShapeType> (ParamId::shapeType) == ShapeType::Pump);
    CHECK (shapeRateToSynced (static_cast<std::size_t> (defaults.getInt (ParamId::shapeRate))) == SyncedRate::Quarter);
    CHECK_THAT (defaults.get (ParamId::shapeDepth), WithinAbs (60.0, 1e-6));
    CHECK_THAT (defaults.get (ParamId::shapeSmooth), WithinAbs (20.0, 1e-6));
    CHECK_THAT (defaults.get (ParamId::duckAmount), WithinAbs (40.0, 1e-6));
    CHECK_THAT (defaults.get (ParamId::duckRelease), WithinAbs (150.0, 1e-6));
    CHECK (defaults.getChoice<DuckMode> (ParamId::duckMode) == DuckMode::Envelope);
}

TEST_CASE ("The synced rate list and its lengths", "[unit][params]")
{
    // The shared list's order is permanent (PRD §9.13); Shape uses it from 2 bars.
    CHECK (text (ParamId::staticRateSynced, 0.0f) == "4 bars");
    CHECK (text (ParamId::staticRateSynced, 14.0f) == "1/16T");
    CHECK (text (ParamId::shapeRate, 0.0f) == "2 bars");
    CHECK (text (ParamId::shapeRate, 13.0f) == "1/16T");
    for (std::size_t i = 0; i < kShapeRateNames.size(); ++i)
        CHECK (kShapeRateNames[i] == kSyncedRateNames[enumIndex (shapeRateToSynced (i))]);

    CHECK_THAT (rateLength (SyncedRate::Bars2).bars, WithinAbs (2.0, 1e-12));
    CHECK_THAT (rateLength (SyncedRate::Quarter).quarters, WithinAbs (1.0, 1e-12));
    CHECK_THAT (rateLength (SyncedRate::QuarterDotted).quarters, WithinAbs (1.5, 1e-12));
    CHECK_THAT (rateLength (SyncedRate::EighthTriplet).quarters, WithinAbs (1.0 / 3.0, 1e-12));
    CHECK_THAT (rateLength (SyncedRate::SixteenthDotted).quarters, WithinAbs (0.375, 1e-12));

    // Slow rates show their decimals; audio frequencies don't.
    CHECK (text (ParamId::staticRate, 0.5f) == "0.50 Hz");
    CHECK (text (ParamId::staticRate, 2.5f) == "2.5 Hz");
    CHECK (text (ParamId::staticRate, 20.0f) == "20 Hz");
    CHECK (text (ParamId::hpFreq, 20.0f) == "20 Hz");
    CHECK (parsesTo (ParamId::staticRate, "0.25 Hz", 0.25f));
}

TEST_CASE ("The snapshot copies live values and keeps choices in range", "[unit][params]")
{
    std::array<std::atomic<float>, kNumParams> live;
    ParamRefs refs{};
    for (std::size_t i = 0; i < kNumParams; ++i)
    {
        live[i].store (kParamDefs[i].def);
        refs[i] = &live[i];
    }

    live[toIndex (ParamId::mix)].store (75.0f);
    live[toIndex (ParamId::keyScale)].store (99.0f); // out of range
    live[toIndex (ParamId::pitchSemitones)].store (-6.6f);

    auto snapshot = ParamSnapshot::defaults();
    snapshot.readFrom (refs);

    CHECK_THAT (snapshot.get (ParamId::mix), WithinAbs (75.0, 1e-6));
    CHECK (snapshot.getChoice<Scale> (ParamId::keyScale) == Scale::Chromatic);
    CHECK (snapshot.getInt (ParamId::pitchSemitones) == -7);
}

TEST_CASE ("Values are displayed as UI.md specifies", "[unit][params]")
{
    CHECK (text (ParamId::inputGain, 3.5f) == "+3.5 dB");
    CHECK (text (ParamId::inputGain, -12.0f) == "-12.0 dB");
    CHECK (text (ParamId::inputGain, 0.0f) == "0.0 dB");
    CHECK (text (ParamId::inputGain, -0.04f) == "0.0 dB");

    CHECK (text (ParamId::mix, 45.2f) == "45%");

    CHECK (text (ParamId::hpFreq, 200.0f) == "200 Hz");
    CHECK (text (ParamId::lpFreq, 16000.0f) == "16.0 kHz");
    CHECK (text (ParamId::hpFreq, 1250.0f) == "1.25 kHz");

    CHECK (text (ParamId::grainSize, 80.0f) == "80 ms");
    const auto longTime =
        detail::floatParam (ParamId::grainSize, "t", "t", Group::Grains, 0.0f, 5000.0f, 0.0f, Unit::Milliseconds);
    CHECK (toText (longTime, 1500.0f) == "1.50 s");

    CHECK (text (ParamId::pitchSemitones, 7.0f) == "+7 st");
    CHECK (text (ParamId::pitchSemitones, -12.0f) == "-12 st");
    CHECK (text (ParamId::pitchSemitones, 0.0f) == "0 st");
    CHECK (text (ParamId::pitchFine, -12.0f) == "-12 cents");
    CHECK (text (ParamId::grainPitchSpread, 3.5f) == "3.5 st");

    CHECK (text (ParamId::grainDensity, 20.0f) == "20 grains/s");
    CHECK (text (ParamId::grainDensity, 2.5f) == "2.5 grains/s");

    CHECK (text (ParamId::keyScale, 1.0f) == "Natural Minor");
    CHECK (text (ParamId::pitchOctave, 0.0f) == "-2");
    CHECK (text (ParamId::hpSlope, 1.0f) == "24 dB/oct");
    CHECK (text (ParamId::pitchOn, 1.0f) == "On");
    CHECK (text (ParamId::pitchOn, 0.0f) == "Off");
}

TEST_CASE ("Typed values are understood", "[unit][params]")
{
    CHECK (parsesTo (ParamId::hpFreq, "1.5k", 1500.0f));
    CHECK (parsesTo (ParamId::hpFreq, "1.5 kHz", 1500.0f));
    CHECK (parsesTo (ParamId::hpFreq, "200 Hz", 200.0f));
    CHECK (parsesTo (ParamId::hpFreq, "200", 200.0f));
    CHECK (parsesTo (ParamId::hpFreq, "5", 20.0f)); // clamped to the range

    CHECK (parsesTo (ParamId::spacePreDelay, "0.1 s", 100.0f));
    CHECK (parsesTo (ParamId::spacePreDelay, "80 ms", 80.0f));

    CHECK (parsesTo (ParamId::inputGain, "-6 dB", -6.0f));
    CHECK (parsesTo (ParamId::inputGain,
                     juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"
                                                           "6 dB")),
                     -6.0f));
    CHECK (parsesTo (ParamId::inputGain, "+3.5", 3.5f));

    CHECK (parsesTo (ParamId::keyScale, "dorian", 3.0f));
    CHECK (parsesTo (ParamId::keyScale, "2", 2.0f));
    CHECK (parsesTo (ParamId::pitchOctave, "-1", 1.0f));
    CHECK (parsesTo (ParamId::pitchOn, "off", 0.0f));
    CHECK (parsesTo (ParamId::pitchSemitones, "+7 st", 7.0f));

    CHECK_FALSE (parse (ParamId::mix, "loud").has_value());
    CHECK_FALSE (parse (ParamId::mix, "").has_value());
}

TEST_CASE ("Every displayed value reads back as the same value", "[unit][params]")
{
    for (const auto& def : kParamDefs)
    {
        const auto range = makeRange (def);

        for (int step = 0; step <= 20; ++step)
        {
            const auto value = range.convertFrom0to1 (static_cast<float> (step) / 20.0f);
            const auto shown = toText (def, value);
            const auto readBack = fromText (def, shown);

            INFO (std::string (def.id) << " = " << value << " shown as \"" << shown << "\"");
            REQUIRE (readBack.has_value());
            CHECK (toText (def, *readBack) == shown);
        }
    }
}

TEST_CASE ("Log parameters spread equal ratios evenly", "[unit][params]")
{
    // 20 Hz–2 kHz: the middle of the control is the geometric mean, 200 Hz.
    const auto hp = makeRange (paramDef (ParamId::hpFreq));
    CHECK_THAT (hp.convertFrom0to1 (0.0f), WithinRel (20.0f, 1e-5f));
    CHECK_THAT (hp.convertFrom0to1 (0.5f), WithinRel (200.0f, 1e-4f));
    CHECK_THAT (hp.convertFrom0to1 (1.0f), WithinRel (2000.0f, 1e-5f));
    CHECK_THAT (hp.convertTo0to1 (200.0f), WithinAbs (0.5, 1e-5));

    const auto mix = makeRange (paramDef (ParamId::mix));
    CHECK_THAT (mix.convertFrom0to1 (0.5f), WithinAbs (50.0, 1e-4));

    const auto semitones = makeRange (paramDef (ParamId::pitchSemitones));
    CHECK_THAT (semitones.snapToLegalValue (3.4f), WithinAbs (3.0, 1e-6));
}
