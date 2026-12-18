// The Cloud reverb: mix, decay, pre-delay, damping, reset (PRD FR-SPACE-001…003).

#include "support/TestSignals.h"

#include "core/dsp/space/SpaceModule.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <functional>
#include <tuple>

using namespace thunder;
using namespace thunder::test;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using dsp::SpaceModule;
using params::ParamId;
using params::ParamSnapshot;

namespace
{
constexpr double kSampleRate = 48000.0;

std::size_t at (double seconds)
{
    return static_cast<std::size_t> (seconds * kSampleRate);
}

ParamSnapshot space (float mix, float decay = 50.0f, float preDelay = 0.0f, float damping = 50.0f)
{
    auto s = ParamSnapshot::defaults();
    s.set (ParamId::spaceMix, mix);
    s.set (ParamId::spaceDecay, decay);
    s.set (ParamId::spacePreDelay, preDelay);
    s.set (ParamId::spaceDamping, damping);
    return s;
}

// The reverb's response to an impulse, fully wet.
std::vector<float> impulseResponse (const ParamSnapshot& snapshot, double seconds = 4.0)
{
    SpaceModule reverb;
    reverb.prepare ({kSampleRate, 256, 2});
    return runModule (reverb, impulse (at (seconds), 0), snapshot);
}

// Energy of the first difference: a rough measure of high-frequency content.
double brightness (const std::vector<float>& s, std::size_t from, std::size_t to)
{
    double e = 0.0;
    for (auto i = from + 1; i < to; ++i)
    {
        const auto d = static_cast<double> (s[i]) - static_cast<double> (s[i - 1]);
        e += d * d;
    }
    return e / (energy (s, from, to) + 1e-30);
}
} // namespace

TEST_CASE ("The parameter mappings cover the documented ranges", "[unit][space]")
{
    CHECK_THAT (SpaceModule::decaySeconds (0.0f), WithinRel (0.4, 1e-9));
    CHECK_THAT (SpaceModule::decaySeconds (100.0f), WithinRel (20.0, 1e-9));
    CHECK_THAT (SpaceModule::dampingCutoffHz (0.0f), WithinRel (18000.0, 1e-9));
    CHECK_THAT (SpaceModule::dampingCutoffHz (100.0f), WithinRel (1000.0, 1e-9));
}

TEST_CASE ("At 0% mix the signal passes through untouched", "[unit][space]")
{
    SpaceModule reverb;
    reverb.prepare ({kSampleRate, 256, 2});

    const auto input = sine (330.0, kSampleRate, 0.5);
    const auto out = runModule (reverb, input, space (0.0f));
    CHECK (out == input);
}

TEST_CASE ("The reverb tail decays, and longer Decay lasts longer", "[unit][space]")
{
    const auto shortTail = impulseResponse (space (100.0f, 20.0f));
    const auto longTail = impulseResponse (space (100.0f, 80.0f));

    CHECK (allFinite (shortTail));
    CHECK (allFinite (longTail));

    // Each tail dies away...
    CHECK (energy (longTail, at (2.5), at (3.0)) < energy (longTail, at (0.1), at (0.6)));
    // ...and the longer Decay keeps far more energy late on.
    CHECK (energy (longTail, at (2.0), at (3.0)) > 10.0 * energy (shortTail, at (2.0), at (3.0)));
}

TEST_CASE ("Pre-delay holds the reverb back", "[unit][space]")
{
    const auto immediate = impulseResponse (space (100.0f, 50.0f, 0.0f), 1.0);
    const auto delayed = impulseResponse (space (100.0f, 50.0f, 200.0f), 1.0);

    const auto total = energy (delayed, 0, delayed.size());
    CHECK (energy (delayed, 0, at (0.19)) < total * 1.0e-6); // nothing in the first 190 ms
    CHECK (energy (immediate, 0, at (0.19)) > total * 0.01);
}

TEST_CASE ("Damping darkens the tail", "[unit][space]")
{
    const auto bright = impulseResponse (space (100.0f, 60.0f, 0.0f, 0.0f), 2.0);
    const auto dark = impulseResponse (space (100.0f, 60.0f, 0.0f, 100.0f), 2.0);

    CHECK (brightness (dark, at (0.5), at (1.5)) < 0.5 * brightness (bright, at (0.5), at (1.5)));
}

TEST_CASE ("Reset silences the tail", "[unit][space]")
{
    SpaceModule reverb;
    reverb.prepare ({kSampleRate, 256, 2});
    runModule (reverb, sine (330.0, kSampleRate, 0.5), space (100.0f, 90.0f));

    reverb.reset();
    const auto out = runModule (reverb, std::vector<float> (at (0.5), 0.0f), space (100.0f, 90.0f));
    CHECK (energy (out, 0, out.size()) < 1.0e-12);
}

TEST_CASE ("The reverb is stereo", "[unit][space]")
{
    SpaceModule reverb;
    reverb.prepare ({kSampleRate, 256, 2});

    std::vector<float> right;
    const auto left = runModule (reverb, impulse (at (1.0), 0), space (100.0f), 256, &right);

    // Same input on both sides, different tails: the two channels decorrelate.
    double diff = 0.0;
    for (std::size_t i = 0; i < left.size(); ++i)
        diff += std::abs (static_cast<double> (left[i]) - static_cast<double> (right[i]));
    CHECK (diff > 1.0e-3);
}

// ---- Pre-delay synced to the tempo (PRD FR-SPACE-004) ------------------------------------------------------------

TEST_CASE ("A synced pre-delay is its note value at the tempo, halved until it fits", "[unit][space]")
{
    using params::SyncedRate;
    CHECK_THAT (SpaceModule::syncedPreDelayMs (SyncedRate::Sixteenth, 120.0), WithinRel (125.0, 1e-9));
    CHECK_THAT (SpaceModule::syncedPreDelayMs (SyncedRate::Eighth, 120.0), WithinRel (250.0, 1e-9));
    CHECK_THAT (SpaceModule::syncedPreDelayMs (SyncedRate::SixteenthTriplet, 120.0), WithinRel (250.0 / 3.0, 1e-9));
    CHECK_THAT (SpaceModule::syncedPreDelayMs (SyncedRate::SixteenthDotted, 100.0), WithinRel (225.0, 1e-9));

    // Longer than 250 ms: half, or a quarter, of the note (still on the beat).
    CHECK_THAT (SpaceModule::syncedPreDelayMs (SyncedRate::Quarter, 120.0), WithinRel (250.0, 1e-9));
    CHECK_THAT (SpaceModule::syncedPreDelayMs (SyncedRate::Quarter, 90.0), WithinRel (1000.0 / 6.0, 1e-9));
    CHECK_THAT (SpaceModule::syncedPreDelayMs (SyncedRate::EighthDotted, 100.0), WithinRel (225.0, 1e-9));

    // Every note value at every tempo lands inside the knob's range.
    for (std::size_t i = 0; i < params::kPreDelayNoteNames.size(); ++i)
        for (const auto bpm : {20.0, 60.0, 97.0, 140.0, 300.0})
        {
            const auto ms = SpaceModule::syncedPreDelayMs (params::preDelayNoteToSynced (i), bpm);
            CHECK (ms > 0.0);
            CHECK (ms <= 250.0);
        }
}

TEST_CASE ("Pre-delay Sync holds the reverb back by the note at the song's tempo", "[unit][space]")
{
    const auto run = [] (double bpm, std::size_t note)
    {
        auto s = space (100.0f, 50.0f, 0.0f);
        s.set (ParamId::spacePreDelaySync, 1.0f);
        s.set (ParamId::spacePreDelayNote, static_cast<float> (note));
        TransportState transport;
        transport.bpm = bpm;
        transport.hasHostInfo = true;

        SpaceModule reverb;
        reverb.prepare ({kSampleRate, 256, 2});
        auto left = impulse (at (1.0), 0), right = left;
        for (std::size_t start = 0; start < left.size(); start += 256)
        {
            float* channels[] = {left.data() + start, right.data() + start};
            juce::dsp::AudioBlock<float> block (channels, 2, std::min<std::size_t> (256, left.size() - start));
            reverb.process (block, ProcessContext{transport, s});
        }
        return left;
    };

    const auto sixteenth = params::enumIndex (params::SyncedRate::Sixteenth) - params::kPreDelayNoteOffset;
    const auto eighth = params::enumIndex (params::SyncedRate::Eighth) - params::kPreDelayNoteOffset;
    for (const auto& [bpm, note, ms] : {std::tuple{120.0, eighth, 250.0}, std::tuple{120.0, sixteenth, 125.0},
                                        std::tuple{80.0, sixteenth, 187.5}})
    {
        INFO (bpm << " BPM, " << ms << " ms");
        const auto out = run (bpm, note);
        const auto total = energy (out, 0, out.size());
        CHECK (energy (out, 0, at ((ms - 10.0) / 1000.0)) < total * 1.0e-6); // nothing before the note
        CHECK (energy (out, 0, at ((ms + 40.0) / 1000.0)) > total * 1.0e-3); // and the reverb right after
    }
}

// ---- Reverse swell (PRD FR-TIME-005) -----------------------------------------------------------------------------

namespace
{
// Runs `input` through a fresh reverb while the host plays from the song's start at 120 BPM.
std::vector<float> runSwell (const std::vector<float>& input, const ParamSnapshot& s, std::int64_t* swells = nullptr,
                             const std::function<ParamSnapshot (std::size_t)>& changing = {})
{
    SpaceModule reverb;
    reverb.prepare ({kSampleRate, 256, 2});
    TransportState transport;
    transport.bpm = 120.0;
    transport.isPlaying = true;
    transport.hasHostInfo = true;
    auto left = input, right = input;
    for (std::size_t start = 0; start < left.size(); start += 256)
    {
        const auto n = std::min<std::size_t> (256, left.size() - start);
        float* channels[] = {left.data() + start, right.data() + start};
        juce::dsp::AudioBlock<float> block (channels, 2, n);
        const auto settings = changing ? changing (start) : s;
        reverb.process (block, ProcessContext{transport, settings});
        transport = transport.advancedBy (static_cast<int> (n), kSampleRate);
    }
    if (swells != nullptr)
        *swells = reverb.getSwellsStarted();
    return left;
}

ParamSnapshot swellSettings (params::SpaceSwell swell)
{
    auto s = space (100.0f, 50.0f, 0.0f);
    test::setChoice (s, ParamId::spaceMode, params::SpaceMode::Room);
    test::setChoice (s, ParamId::spaceSwell, swell);
    return s;
}
} // namespace

TEST_CASE ("Reverse swell plays each bar's reverb backwards during the next, rising into its line", "[unit][space]")
{
    constexpr std::size_t bar = 96000; // 4/4 at 120 BPM
    const auto input = impulse (3 * bar, 0);
    const auto plain = runSwell (input, swellSettings (params::SpaceSwell::Off));
    std::int64_t swells = 0;
    const auto swelled = runSwell (input, swellSettings (params::SpaceSwell::Bar), &swells);
    CHECK (swells == 3);

    // Nothing came before the first bar.
    CHECK (energy (swelled, 1, bar - 300) < 1.0e-12);

    // After the 5 ms join, sample for sample the reverb of the bar before, backwards.
    int wrong = 0;
    for (std::size_t t = 300; t < bar - 300; ++t)
        if (std::abs (swelled[bar + t] - plain[bar - 1 - t]) > 1.0e-7f)
            ++wrong;
    CHECK (wrong == 0);

    // The tail dies away over bar 1, so bar 2 swells: far more at its end than its start.
    const auto tenth = bar / 10;
    CHECK (energy (swelled, 2 * bar - tenth - 300, 2 * bar - 300) > 10.0 * energy (swelled, bar + 300, bar + tenth));
}

TEST_CASE ("Reverse swell follows the beats, and switches without clicks", "[unit][space]")
{
    std::int64_t swells = 0;
    runSwell (std::vector<float> (48000, 0.0f), swellSettings (params::SpaceSwell::Beat), &swells);
    CHECK (swells == 2); // two beats in a second at 120 BPM

    // A tone through the reverb, Swell on and off every 0.15 s.
    const auto tone = sine (220.0, kSampleRate, 2.0, 0.3f);
    const auto largestStep = [] (const std::vector<float>& s)
    {
        float step = 0.0f;
        for (std::size_t i = 1; i < s.size(); ++i)
            step = std::max (step, std::abs (s[i] - s[i - 1]));
        return step;
    };
    auto settings = swellSettings (params::SpaceSwell::Off);
    settings.set (ParamId::spaceMix, 50.0f);
    const auto steady = largestStep (runSwell (tone, settings));
    const auto switching = runSwell (tone, settings, nullptr,
                                     [&settings] (std::size_t start)
                                     {
                                         auto s = settings;
                                         test::setChoice (s, ParamId::spaceSwell,
                                                          (start / 7200) % 2 == 0 ? params::SpaceSwell::Off
                                                                                  : params::SpaceSwell::Beat);
                                         return s;
                                     });
    CHECK (allFinite (switching));
    INFO ("steady " << steady << ", switching " << largestStep (switching));
    CHECK (largestStep (switching) < 2.0f * steady + 0.01f);
}
