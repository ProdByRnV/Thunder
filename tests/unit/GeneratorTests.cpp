// The layer generator (PRD FR-GEN-002/005/007/008; ROADMAP T-1.2-01…05): the
// built-in rules are valid and bad ones are refused with a reason; the same
// seed, intensity, locks and melody always give the same settings and the same
// audio; locked modules and the user's own controls stay as they are; intensity
// and the melody steer the result; and harmony only appears in a key that fits.

#include "support/LayerRender.h"

#include "core/analysis/MelodyAnalyzer.h"
#include "core/generation/Generator.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace thunder;
using generation::Feature;
using generation::Features;
using generation::generate;
using generation::Locks;
using generation::Request;
using generation::RuleSet;
using params::Group;
using params::KeyRoot;
using params::ParamId;
using params::Scale;

namespace
{
analysis::KeyEstimate key (KeyRoot root, Scale scale, float confidence = 0.9f)
{
    return {true, root, scale, confidence, 10.0};
}

// An ordinary melody in C minor (Thunder's default key).
analysis::AnalysisResult melody (float notesPerSecond = 2.0f, int middleNote = 64, float brightnessHz = 1100.0f,
                                 float sharpness = 0.6f, float singleNotes = 0.95f)
{
    analysis::AnalysisResult m;
    m.valid = true;
    m.key = key (KeyRoot::C, Scale::NaturalMinor);
    m.seconds = 8.0;
    m.noteCount = juce::roundToInt (8.0f * notesPerSecond);
    m.notesPerSecond = notesPerSecond;
    m.hasRegister = true;
    m.lowNote = middleNote - 7;
    m.middleNote = middleNote;
    m.highNote = middleNote + 7;
    m.singleNoteShare = singleNotes;
    m.brightnessHz = brightnessHz;
    m.attackSharpness = sharpness;
    m.loudnessLufs = -16.0f;
    return m;
}

Request request (std::uint32_t seed, float intensity = 0.5f, const analysis::AnalysisResult& m = melody())
{
    Request r;
    r.melody = m;
    r.intensity = intensity;
    r.seed = seed;
    return r;
}

bool same (const generation::GeneratedSound& a, const generation::GeneratedSound& b)
{
    if (a.character != b.character || a.seed != b.seed)
        return false;
    for (std::size_t i = 0; i < params::kNumParams; ++i)
        if (!juce::exactlyEqual (a.sound.values[i], b.sound.values[i]))
            return false;
    return true;
}

// The average of a parameter over many seeds.
double average (ParamId id, float intensity, const analysis::AnalysisResult& m, int seeds = 400)
{
    double sum = 0.0;
    for (int seed = 0; seed < seeds; ++seed)
        sum +=
            static_cast<double> (generate (request (static_cast<std::uint32_t> (seed), intensity, m)).sound.get (id));
    return sum / seeds;
}

// How often each character comes up, as a share.
std::map<juce::String, double> characters (float intensity, const analysis::AnalysisResult& m, const Locks& locks = {},
                                           int seeds = 1000)
{
    std::map<juce::String, double> share;
    for (int seed = 0; seed < seeds; ++seed)
    {
        auto r = request (static_cast<std::uint32_t> (seed), intensity, m);
        r.locks = locks;
        share[generate (r).character] += 1.0 / seeds;
    }
    return share;
}

juce::String errorOf (const juce::String& json)
{
    juce::String error;
    CHECK_FALSE (RuleSet::parse (json, error).has_value());
    return error;
}

// Rules with one character whose settings are `settings`.
juce::String rulesWith (const juce::String& settings, const juce::String& extra = {})
{
    return "{\"version\": 1, \"characters\": [{\"name\": \"A\", \"about\": \"B\", \"weight\": 1, \"settings\": {" +
           settings + "}" + extra + "}]}";
}
} // namespace

// ---------------------------------------------------------------------------
// The rules (T-1.2-01)
// ---------------------------------------------------------------------------

TEST_CASE ("The built-in rules are valid and every character can come up", "[unit][generation]")
{
    juce::String error;
    const auto rules = RuleSet::parse (RuleSet::factoryText(), error);
    CHECK (error == "");
    REQUIRE (rules.has_value());
    CHECK (rules->characters.size() == 10);
    CHECK (RuleSet::factory().characters.size() == rules->characters.size());

    std::set<juce::String> seen;
    for (const auto intensity : {0.0f, 0.5f, 1.0f})
        for (const auto& m : {melody(), melody (0.7f, 76), melody (7.0f, 48)})
            for (const auto& [name, share] : characters (intensity, m))
                if (share > 0.0)
                    seen.insert (name);
    for (const auto& c : rules->characters)
    {
        INFO (c.name);
        CHECK (seen.count (c.name) == 1);
    }
}

TEST_CASE ("Rules with mistakes are refused, saying where", "[unit][generation]")
{
    juce::String error;
    CHECK (RuleSet::parse (rulesWith ("\"grainAmount\": 40"), error).has_value());

    CHECK (errorOf ("not json").isNotEmpty());
    CHECK (errorOf ("[]").contains ("rules"));
    CHECK (errorOf ("{\"characters\": []}").contains ("version"));
    CHECK (errorOf ("{\"version\": 2}").contains ("version"));
    CHECK (errorOf ("{\"version\": 1}").contains ("characters"));
    CHECK (errorOf ("{\"version\": 1, \"typo\": 1}").contains ("typo"));
    CHECK (errorOf (rulesWith ("", ", \"settigns\": {}")).contains ("settigns"));
    CHECK (errorOf (rulesWith ("\"grainAmuont\": 40")).contains ("grainAmuont"));
    CHECK (errorOf (rulesWith ("\"grainAmount\": 140")).contains ("out of range"));
    CHECK (errorOf (rulesWith ("\"grainAmount\": \"lots\"")).contains ("grainAmount"));
    CHECK (errorOf (rulesWith ("\"grainOn\": 1")).contains ("true or false"));
    CHECK (errorOf (rulesWith ("\"spaceMode\": \"Hall\"")).contains ("Hall"));
    CHECK (errorOf (rulesWith ("\"spaceMode\": {\"pick\": {\"Hall\": 1}}")).contains ("Hall"));
    CHECK (errorOf (rulesWith ("\"spaceMode\": {\"pick\": {}}")).contains ("spaceMode"));
    CHECK (errorOf (rulesWith ("\"spaceMode\": {\"pick\": {\"Cloud\": {\"loudness\": 1}}}")).contains ("loudness"));
    CHECK (errorOf (rulesWith ("\"grainOn\": {\"chance\": [0, 2]}")).contains ("chance"));
    CHECK (errorOf (rulesWith ("\"grainAmount\": {\"chance\": [0, 1]}")).contains ("chance"));
    CHECK (errorOf (rulesWith ("\"grainAmount\": {\"subtle\": [10, 20]}")).contains ("strong"));
    CHECK (
        errorOf (rulesWith ("\"grainAmount\": {\"subtle\": [20, 10], \"strong\": [30, 40]}")).contains ("backwards"));
    CHECK (errorOf (rulesWith ("", ", \"core\": [\"reverb\"]")).contains ("reverb"));

    // The user's own controls are out of bounds.
    for (const auto* id : {"mix", "outputGain", "keyRoot", "keyScale", "stormAmount", "morphAmount"})
    {
        INFO (id);
        CHECK (errorOf (rulesWith ("\"" + juce::String (id) + "\": 1")).contains ("isn't the generator's"));
    }
}

// ---------------------------------------------------------------------------
// The same every time (T-1.2-02, T-1.2-05)
// ---------------------------------------------------------------------------

TEST_CASE ("The same seed, intensity, locks and melody give the same layer", "[unit][generation]")
{
    for (const auto seed : {0u, 1u, 48213u, 999999u})
    {
        auto r = request (seed, 0.6f);
        r.locks.set (Group::Space, true);
        CHECK (same (generate (r), generate (r)));
    }

    // Other seeds give other layers.
    std::set<std::vector<float>> sounds;
    for (std::uint32_t seed = 0; seed < 200; ++seed)
    {
        const auto s = generate (request (seed)).sound.values;
        sounds.insert (std::vector<float> (s.begin(), s.end()));
    }
    CHECK (sounds.size() == 200);

    // Intensity counts in whole per cents, as it is shown.
    CHECK (same (generate (request (7, 0.60f)), generate (request (7, 0.6004f))));
}

TEST_CASE ("A seed means the same layer on every computer", "[unit][generation]")
{
    // A fingerprint of 1500 layers (FNV-1a over every value). It changes only
    // when the rules or the generator do, and then every seed someone noted
    // down gives another layer: after a release, that needs a good reason.
    std::uint64_t print = 0xcbf29ce484222325ULL;
    const auto add = [&print] (std::uint64_t x) { print = (print ^ x) * 0x100000001b3ULL; };
    for (const auto intensity : {0.2f, 0.5f, 0.9f})
        for (std::uint32_t seed = 0; seed < 500; ++seed)
        {
            const auto sound = generate (request (seed * 1999, intensity, melody (3.1f, 66, 1370.0f, 0.43f))).sound;
            for (const auto& def : params::kParamDefs)
                if (def.versionHint <= params::kReleaseV1_0)
                    add (static_cast<std::uint64_t> (
                        std::llround (static_cast<double> (sound.get (def.param)) * 1000.0) + 1000000000));
                else // later additions stay out of what a seed gives
                    REQUIRE (juce::exactlyEqual (sound.get (def.param), def.def));
        }
    CHECK (juce::String::toHexString (static_cast<juce::int64> (print)) == "42e4b7432d934fb7");
}

TEST_CASE ("The same layer renders to the same audio, and it can be heard", "[unit][generation]")
{
    constexpr double rate = 48000.0;
    const auto input = test::playTune ({{60, 63, 67, 70, 68, 67, 63, 62}}, rate, 8.0);
    const auto analysed = analysis::MelodyAnalyzer::analyse (test::asStereo (input), rate);
    REQUIRE (analysed.valid);

    const std::vector<float> excerpt (input.begin(), input.begin() + static_cast<std::ptrdiff_t> (3.0 * rate));
    for (const auto seed : {11u, 48213u, 700001u})
    {
        INFO (seed);
        auto first = generate (request (seed, 0.8f, analysed));
        const auto second = generate (request (seed, 0.8f, analysed));
        REQUIRE (same (first, second));
        INFO (first.character);

        first.sound.set (ParamId::outputMode, 1.0f); // Layer Only
        const auto a = test::renderLayer (excerpt, first.sound, rate);
        const auto b = test::renderLayer (excerpt, first.sound, rate);
        auto identical = true, finite = true;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
            {
                identical = identical && juce::exactlyEqual (a.getSample (ch, i), b.getSample (ch, i));
                finite = finite && std::isfinite (a.getSample (ch, i));
            }
        CHECK (identical);
        CHECK (finite);
        CHECK (a.getRMSLevel (0, 0, a.getNumSamples()) > 0.005f);
        CHECK (a.getMagnitude (0, a.getNumSamples()) <= 1.0f);
    }
}

TEST_CASE ("A generated layer is neither lost under the melody nor over it", "[unit][generation]")
{
    // Ducking is where a layer could disappear, so seeds that duck are the ones rendered.
    constexpr double rate = 48000.0;
    const auto input = test::playTune ({{60, 63, 67, 70, 68, 67, 63, 62}, 0.25}, rate, 4.0);
    const auto analysed = analysis::MelodyAnalyzer::analyse (test::asStereo (input), rate);
    REQUIRE (analysed.valid);

    auto rendered = 0;
    for (std::uint32_t seed = 0; rendered < 3; ++seed)
    {
        auto layer = generate (request (seed, 1.0f, analysed));
        if (!layer.sound.isOn (ParamId::duckOn))
            continue;
        ++rendered;
        INFO (seed << " " << layer.character);
        layer.sound.set (ParamId::outputMode, 1.0f); // Layer Only
        const auto audio = test::renderLayer (input, layer.sound, rate);
        juce::AudioBuffer<float> settled (2, audio.getNumSamples() / 2); // once Auto Gain has found its level
        for (int ch = 0; ch < 2; ++ch)
            settled.copyFrom (ch, 0, audio, ch, settled.getNumSamples(), settled.getNumSamples());
        const auto difference =
            analysis::MelodyAnalyzer::integratedLoudness (settled, rate) - static_cast<double> (analysed.loudnessLufs);
        CHECK (difference > -14.0);
        CHECK (difference < 1.0);
    }
}

TEST_CASE ("Seeds can be copied, pasted and re-rolled", "[unit][generation]")
{
    using namespace generation;
    CHECK (seedToText (48213) == "48213");
    CHECK (seedToText (0) == "0");
    CHECK (seedFromText ("48213") == 48213u);
    CHECK (seedFromText ("  #48213 \n") == 48213u);
    CHECK (seedFromText ("007") == 7u);
    CHECK (seedFromText ("999999") == 999999u);
    for (const auto* text : {"", " ", "#", "1000000", "-5", "12.5", "0x1F", "lots", "12 34"})
    {
        INFO (text);
        CHECK_FALSE (seedFromText (text).has_value());
    }

    std::set<std::uint32_t> seen;
    auto seed = 1u;
    for (int i = 0; i < 200; ++i)
    {
        CHECK (seed < kNumSeeds);
        CHECK (seedFromText (seedToText (seed)) == seed);
        seen.insert (seed);
        CHECK (nextSeed (seed) == nextSeed (seed));
        CHECK (nextSeed (seed) != seed);
        seed = nextSeed (seed);
    }
    CHECK (seen.size() == 200);
}

TEST_CASE ("A set of candidates has different characters", "[unit][generation]")
{
    for (const auto base : {0u, 5u, 48213u, 999999u})
    {
        INFO (base);
        const auto r = request (base, 0.5f);
        const auto seeds = generation::candidateSeeds (r, 4);
        REQUIRE (seeds.size() == 4);
        CHECK (seeds.front() == base);
        CHECK (seeds == generation::candidateSeeds (r, 4));

        std::set<juce::String> names;
        for (const auto seed : seeds)
        {
            auto one = r;
            one.seed = seed;
            names.insert (generate (one).character);
        }
        CHECK (names.size() == 4);
    }

    // More than there are characters, or none to choose from: still enough seeds.
    CHECK (generation::candidateSeeds (request (3), 24).size() == 24);
    auto locked = request (3);
    locked.locks.locked.fill (true);
    const auto seeds = generation::candidateSeeds (locked, 4);
    CHECK (std::set<std::uint32_t> (seeds.begin(), seeds.end()).size() == 4);
}

// ---------------------------------------------------------------------------
// Values and locks (T-1.2-04)
// ---------------------------------------------------------------------------

TEST_CASE ("Generated values are ones the controls can have", "[unit][generation]")
{
    for (const auto intensity : {0.0f, 0.37f, 1.0f})
        for (const auto& m :
             {melody(), melody (0.2f, 20, 60.0f, 0.0f, 0.0f), melody (30.0f, 110, 15000.0f, 1.0f, 1.0f)})
            for (std::uint32_t seed = 0; seed < 300; ++seed)
            {
                const auto sound = generate (request (seed, intensity, m)).sound;
                for (const auto& def : params::kParamDefs)
                {
                    const auto value = sound.get (def.param);
                    const auto whole =
                        def.kind == params::Kind::Float || juce::exactlyEqual (value, std::round (value));
                    if (!(value >= def.min && value <= def.max && whole))
                        FAIL (std::string (def.id) << " = " << value << " with seed " << seed);
                }
                REQUIRE (sound.get (ParamId::grainFreeze) < 0.5f); // never frozen: nothing new would be heard
            }
}

TEST_CASE ("The output, key and performance controls are left alone", "[unit][generation]")
{
    auto r = request (0, 1.0f);
    r.current.set (ParamId::mix, 73.0f);
    r.current.set (ParamId::layerLevel, -4.0f);
    r.current.set (ParamId::keyRoot, 3.0f);
    r.current.set (ParamId::keyScale, 0.0f);
    r.current.set (ParamId::stormAmount, 20.0f);
    for (r.seed = 0; r.seed < 100; ++r.seed)
    {
        const auto sound = generate (r).sound;
        for (const auto& def : params::kParamDefs)
            if (!generation::moduleIndex (def.group))
                REQUIRE (juce::exactlyEqual (sound.get (def.param), r.current.get (def.param)));
    }
}

TEST_CASE ("Locked modules keep their settings", "[unit][generation]")
{
    // A sound no rule would make.
    auto r = request (0, 0.8f);
    for (const auto& def : params::kParamDefs)
        if (generation::moduleIndex (def.group))
            r.current.set (def.param, def.max);

    for (const auto module : generation::kModules)
    {
        INFO (std::string (params::groupDef (module).name));
        auto comparable = 0;
        for (r.seed = 0; r.seed < 60; ++r.seed)
        {
            r.locks = {};
            const auto open = generate (r);
            r.locks.set (module, true);
            const auto locked = generate (r);
            for (const auto& def : params::kParamDefs)
                if (def.group == module)
                    REQUIRE (juce::exactlyEqual (locked.sound.get (def.param), def.max));

            // A character built on that module isn't chosen: it couldn't be heard.
            for (const auto& c : RuleSet::factory().characters)
                if (c.name == locked.character)
                    for (const auto core : c.core)
                        REQUIRE (generation::kModules[core] != module);

            // With the same character, everything else is as it was.
            if (locked.character != open.character)
                continue;
            ++comparable;
            for (const auto& def : params::kParamDefs)
                if (def.group != module)
                    REQUIRE (juce::exactlyEqual (locked.sound.get (def.param), open.sound.get (def.param)));
        }
        CHECK (comparable > 0);
    }

    // Everything locked: nothing changes.
    r.locks.locked.fill (true);
    const auto all = generate (r);
    CHECK (all.character.isEmpty());
    CHECK (all.sound.values == r.current.values);
}

// ---------------------------------------------------------------------------
// Intensity (T-1.2-03) and the melody
// ---------------------------------------------------------------------------

TEST_CASE ("More intensity means more of everything", "[unit][generation]")
{
    for (const auto id : {ParamId::grainAmount, ParamId::grainPosSpread, ParamId::spaceMix, ParamId::spaceDecay,
                          ParamId::widthAmount, ParamId::grainReverse})
    {
        INFO (std::string (params::paramDef (id).id));
        const auto subtle = average (id, 0.0f, melody());
        const auto half = average (id, 0.5f, melody());
        const auto strong = average (id, 1.0f, melody());
        CHECK (subtle < half);
        CHECK (half < strong);
    }

    // At 0 the layer stays near the melody: no big grain clouds or washes.
    for (std::uint32_t seed = 0; seed < 300; ++seed)
    {
        const auto sound = generate (request (seed, 0.0f)).sound;
        REQUIRE (sound.get (ParamId::grainAmount) <= 50.0f);
        REQUIRE (sound.get (ParamId::spaceMix) <= 45.0f);
        REQUIRE (sound.get (ParamId::shapeDepth) <= 60.0f);
    }
}

TEST_CASE ("The layer suits the melody", "[unit][generation]")
{
    // A busy melody: longer grains but fewer of them, and a drier, shorter space.
    const auto sparse = melody (0.8f), busy = melody (7.0f);
    CHECK (average (ParamId::grainSize, 0.5f, busy) > average (ParamId::grainSize, 0.5f, sparse));
    CHECK (average (ParamId::grainDensity, 0.5f, busy) < average (ParamId::grainDensity, 0.5f, sparse));
    CHECK (average (ParamId::spaceDecay, 0.5f, busy) < average (ParamId::spaceDecay, 0.5f, sparse) - 5.0);
    CHECK (average (ParamId::spaceMix, 0.5f, busy) < average (ParamId::spaceMix, 0.5f, sparse) - 5.0);

    // A bright melody: a darker layer.
    CHECK (average (ParamId::lpFreq, 0.5f, melody (2.0f, 64, 3500.0f)) <
           0.85 * average (ParamId::lpFreq, 0.5f, melody (2.0f, 64, 400.0f)));

    // A high melody is doubled below far more often than a low one, which never is.
    const auto high = characters (0.5f, melody (2.0f, 80)), low = characters (0.5f, melody (2.0f, 45));
    CHECK (high.at ("Undertow") > 0.15);
    CHECK (low.count ("Undertow") == 0);

    // Nothing known about the melody: still a layer.
    const auto unknown = generate (request (5, 0.5f, {}));
    CHECK (unknown.character.isNotEmpty());
}

TEST_CASE ("Harmony only comes up when the key fits the melody", "[unit][generation]")
{
    using generation::keysFit;
    const auto inKey = [] (int root, Scale scale) { return music::Key{root, scale}; };

    const auto cMinor = key (KeyRoot::C, Scale::NaturalMinor);
    CHECK (keysFit (cMinor, inKey (0, Scale::NaturalMinor)));
    CHECK (keysFit (cMinor, inKey (3, Scale::Major)));           // the relative major
    CHECK (keysFit (cMinor, inKey (5, Scale::Dorian)));          // the same notes
    CHECK (keysFit (cMinor, inKey (0, Scale::HarmonicMinor)));   // the same tonic and third
    CHECK (keysFit (cMinor, inKey (0, Scale::MinorPentatonic))); // harmonised in C minor
    CHECK_FALSE (keysFit (cMinor, inKey (0, Scale::Major)));
    CHECK_FALSE (keysFit (cMinor, inKey (7, Scale::NaturalMinor)));
    CHECK_FALSE (keysFit (cMinor, inKey (2, Scale::NaturalMinor)));
    CHECK_FALSE (keysFit (cMinor, inKey (0, Scale::Chromatic)));
    CHECK_FALSE (keysFit ({}, inKey (0, Scale::NaturalMinor))); // no key heard

    // Thunder is set to C minor, its default.
    CHECK (characters (0.5f, melody()).at ("Harmony") > 0.15);

    auto elsewhere = melody();
    elsewhere.key = key (KeyRoot::FSharp, Scale::Major);
    auto chords = melody();
    chords.singleNoteShare = 0.1f;
    for (const auto& m : {elsewhere, chords})
    {
        CHECK (characters (0.5f, m).count ("Harmony") == 0);
        for (std::uint32_t seed = 0; seed < 300; ++seed)
            REQUIRE (juce::exactlyEqual (generate (request (seed, 1.0f, m)).sound.get (ParamId::pitchMode), 0.0f));
    }
    for (std::uint32_t seed = 0; seed < 300; ++seed)
        REQUIRE (juce::exactlyEqual (generate (request (seed, 1.0f, elsewhere)).sound.get (ParamId::grainPitchSpread),
                                     0.0f));
}

TEST_CASE ("Features describe the melody between -1 and 1", "[unit][generation]")
{
    const music::Key cMinor{0, Scale::NaturalMinor};
    const auto near = [] (double a, double b) { return std::abs (a - b) < 0.01; };

    const auto middle = Features::from (melody (2.0f, 60, 1095.4f, 0.5f, 0.5f), cMinor);
    for (const auto f :
         {Feature::density, Feature::registerHeight, Feature::brightness, Feature::sharpness, Feature::singleLine})
        CHECK (near (middle.get (f), 0.0));
    CHECK (middle.keyFits);

    const auto extreme = Features::from (melody (100.0f, 120, 20000.0f, 1.0f, 1.0f), cMinor);
    const auto quiet = Features::from (melody (0.01f, 5, 20.0f, 0.0f, 0.0f), cMinor);
    for (const auto f :
         {Feature::density, Feature::registerHeight, Feature::brightness, Feature::sharpness, Feature::singleLine})
    {
        CHECK (near (extreme.get (f), 1.0));
        CHECK (near (quiet.get (f), -1.0));
    }

    for (const auto v : Features::from ({}, cMinor).values)
        CHECK (near (v, 0.0));
}
