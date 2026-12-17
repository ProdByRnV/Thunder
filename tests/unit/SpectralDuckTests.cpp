// Duck's Spectral mode (PRD FR-DUCK-002; PRD DEC-075): it turns the layer down
// where the melody is and leaves the rest, without clicks or added latency.

#include "support/TestSettings.h"
#include "support/TestSignals.h"

#include "core/dsp/duck/DuckModule.h"
#include "core/dsp/duck/SpectralDuck.h"
#include "core/engine/ThunderEngine.h"
#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace thunder;
using Catch::Matchers::WithinAbs;
using dsp::SpectralDuck;
using params::DuckMode;
using params::ParamId;
using params::ParamSnapshot;

namespace
{
constexpr double kRate = 48000.0;

ParamSnapshot duckSettings (DuckMode mode, float amount = 100.0f, float release = 150.0f)
{
    auto p = ParamSnapshot::defaults();
    p.set (ParamId::duckOn, 1.0f);
    p.set (ParamId::duckAmount, amount);
    p.set (ParamId::duckRelease, release);
    test::setChoice (p, ParamId::duckMode, mode);
    return p;
}

// `layer` after Duck with `key` as the melody, in blocks of `blockSize`. `change`
// may alter the settings before each block.
template<typename Change>
std::vector<float> duck (const std::vector<float>& layer, const std::vector<float>& key, ParamSnapshot p, double rate,
                         int blockSize, Change&& change)
{
    dsp::DuckModule module;
    module.prepare ({rate, 256, 2});
    auto left = layer, right = layer;
    for (std::size_t from = 0; from < left.size(); from += static_cast<std::size_t> (blockSize))
    {
        change (from, p);
        const auto n = std::min (static_cast<std::size_t> (blockSize), left.size() - from);
        float* channels[] = {left.data() + from, right.data() + from};
        const float* keys[] = {key.data() + from, key.data() + from};
        juce::dsp::AudioBlock<float> block (channels, 2, n);
        module.process (block, ProcessContext{TransportState{}, p, keys});
    }
    CHECK (left == right);
    return left;
}

std::vector<float> duck (const std::vector<float>& layer, const std::vector<float>& key, const ParamSnapshot& p,
                         double rate = kRate, int blockSize = 256)
{
    return duck (layer, key, p, rate, blockSize, [] (std::size_t, ParamSnapshot&) {});
}

// How far a layer's note at `hz` goes down under `key`, in dB, once it has settled.
double reductionAt (double hz, const std::vector<float>& key, const ParamSnapshot& p, double rate = kRate)
{
    const auto layer = test::sine (hz, rate, static_cast<double> (key.size()) / rate, 0.25f);
    const auto out = duck (layer, key, p, rate);
    const auto from = layer.size() / 2;
    return 10.0 * std::log10 (test::energy (layer, from, layer.size()) / test::energy (out, from, out.size()));
}

double largestStep (const std::vector<float>& s, std::size_t from)
{
    auto largest = 0.0f;
    for (auto i = std::max<std::size_t> (from, 1); i < s.size(); ++i)
        largest = std::max (largest, std::abs (s[i] - s[i - 1]));
    return largest;
}
} // namespace

TEST_CASE ("Spectral ducking turns the layer down where the melody is and leaves the rest", "[unit][duck]")
{
    const auto rate = GENERATE (44100.0, 48000.0, 96000.0, 192000.0);
    CAPTURE (rate);
    // A pure 500 Hz melody at −6 dBFS: the full 24 dB, on the middle of a band.
    const auto melody = test::sine (500.0, rate, 1.0, 0.5f);
    const auto p = duckSettings (DuckMode::Spectral);

    CHECK_THAT (reductionAt (500.0, melody, p, rate), WithinAbs (24.0, 2.0));
    CHECK (reductionAt (125.0, melody, p, rate) < 1.5);
    CHECK (reductionAt (2000.0, melody, p, rate) < 1.5);
    CHECK (reductionAt (6000.0, melody, p, rate) < 0.3);

    // Envelope turns all of it down.
    CHECK_THAT (reductionAt (6000.0, melody, duckSettings (DuckMode::Envelope), rate), WithinAbs (24.0, 0.5));
}

TEST_CASE ("Spectral ducking follows Amount and never goes past Envelope's reduction", "[unit][duck]")
{
    // A rich melody: 220 Hz and its overtones.
    const auto melody = test::steadyTone (57.0, kRate, 1.0, 12, 0.4f);
    const auto amount = GENERATE (25.0f, 50.0f, 100.0f);
    CAPTURE (amount);
    const auto envelope = reductionAt (1000.0, melody, duckSettings (DuckMode::Envelope, amount));
    const auto spectral = duckSettings (DuckMode::Spectral, amount);

    auto largest = 0.0;
    for (auto hz = 40.0; hz < 18000.0; hz *= 1.3)
    {
        CAPTURE (hz);
        const auto reduction = reductionAt (hz, melody, spectral);
        CHECK (reduction > -0.1); // it never adds
        CHECK (reduction < envelope + 1.0);
        largest = std::max (largest, reduction);
    }
    CHECK (largest > 0.75 * envelope);
    CHECK (reductionAt (12000.0, melody, spectral) < 0.15 * envelope);
}

TEST_CASE ("With sound everywhere, Spectral ducking is close to even", "[unit][duck]")
{
    // Equal power in every half octave (pink noise, as sines).
    std::vector<float> melody (static_cast<std::size_t> (kRate), 0.0f);
    auto phase = 0.0;
    for (auto hz = 45.0; hz < 18000.0; hz *= 1.0353)
    {
        phase += 2.4;
        for (std::size_t i = 0; i < melody.size(); ++i)
            melody[i] +=
                0.03f * static_cast<float> (std::sin (test::kTwoPi * hz * static_cast<double> (i) / kRate + phase));
    }
    const auto p = duckSettings (DuckMode::Spectral);
    for (auto hz = 88.0; hz < 8000.0; hz *= 1.2)
    {
        CAPTURE (hz);
        CHECK_THAT (reductionAt (hz, melody, p), WithinAbs (21.0, 4.0));
    }
}

TEST_CASE ("A melody in one channel, or with its channels opposed, still ducks", "[unit][duck]")
{
    SpectralDuck spectral;
    for (const auto& [leftGain, rightGain] : {std::pair{1.0f, 0.0f}, std::pair{0.0f, 1.0f}, std::pair{1.0f, -1.0f}})
    {
        CAPTURE (leftGain, rightGain);
        spectral.prepare (kRate, 0.005);
        auto left = test::sine (500.0, kRate, 0.5, 0.5f), right = left;
        juce::FloatVectorOperations::multiply (left.data(), leftGain, static_cast<int> (left.size()));
        juce::FloatVectorOperations::multiply (right.data(), rightGain, static_cast<int> (right.size()));
        std::vector<float> layer (left.size(), 0.0f), other = layer, wanted (left.size(), 12.0f),
                                                      on (left.size(), 1.0f);
        float* layers[] = {layer.data(), other.data()};
        const float* keys[] = {left.data(), right.data()};
        spectral.process (layers, 2, keys, static_cast<int> (left.size()), {wanted.data(), on.data(), 0.1});
        CHECK_THAT (spectral.getLargestReductionDb(), WithinAbs (12.0, 0.1));
        CHECK_THAT (spectral.getReductionsDb()[6], WithinAbs (12.0, 0.1)); // 500 Hz
    }
}

TEST_CASE ("Spectral ducking lets the layer back up with Release", "[unit][duck]")
{
    auto melody = test::sine (500.0, kRate, 0.5, 0.5f);
    melody.resize (static_cast<std::size_t> (kRate) * 2, 0.0f);
    const auto layer = test::sine (500.0, kRate, 2.0, 0.25f);
    const auto out = duck (layer, melody, duckSettings (DuckMode::Spectral, 100.0f, 200.0f));

    const auto levelDb = [&] (double at)
    {
        const auto from = static_cast<std::size_t> (at * kRate), to = from + 960; // 20 ms: ten cycles
        return 10.0 * std::log10 (test::energy (out, from, to) / test::energy (layer, from, to));
    };
    CHECK (levelDb (0.45) < -20.0);
    CHECK (levelDb (0.60) < -8.0); // 100 ms after: on its way back
    CHECK (levelDb (1.30) > -1.0); // four release times after
    CHECK_THAT (levelDb (1.95), WithinAbs (0.0, 0.05));
}

TEST_CASE ("Switching Duck's mode, or Spectral on and off, never jumps", "[unit][duck]")
{
    const auto melody = test::steadyTone (57.0, kRate, 2.0, 8, 0.5f);
    // A low layer, whose own steps are small, next to a melody that fills it in.
    const auto layer = test::sine (220.0, kRate, 2.0, 0.25f);
    const auto own = largestStep (layer, 0);
    for (const auto release : {10.0f, 1000.0f})
    {
        CAPTURE (release);
        const auto switching = [&] (auto&& change)
        {
            return largestStep (duck (layer, melody, duckSettings (DuckMode::Spectral, 100.0f, release), kRate, 256,
                                      [&] (std::size_t at, ParamSnapshot& p) { change ((at / 256) % 40 < 20, p); }),
                                0);
        };
        CHECK (
            switching ([] (bool first, ParamSnapshot& p)
                       { test::setChoice (p, ParamId::duckMode, first ? DuckMode::Spectral : DuckMode::Envelope); }) <
            1.1 * own);
        CHECK (switching ([] (bool first, ParamSnapshot& p) { p.set (ParamId::duckOn, first ? 1.0f : 0.0f); }) <
               1.1 * own);
        CHECK (switching ([] (bool first, ParamSnapshot& p) { p.set (ParamId::duckAmount, first ? 100.0f : 0.0f); }) <
               1.1 * own);
    }
}

TEST_CASE ("Spectral ducking passes a layer untouched when there is nothing to duck", "[unit][duck]")
{
    const auto layer = test::whiteNoise (kRate, 1.0);
    const std::vector<float> silence (layer.size(), 0.0f);
    CHECK (duck (layer, silence, duckSettings (DuckMode::Spectral)) == layer);
    CHECK (duck (layer, layer, duckSettings (DuckMode::Spectral, 0.0f)) == layer);

    // After it is switched off, exactly the layer again.
    const auto out = duck (layer, layer, duckSettings (DuckMode::Spectral), kRate, 256,
                           [&] (std::size_t at, ParamSnapshot& p)
                           {
                               if (at >= layer.size() / 2)
                                   p.set (ParamId::duckOn, 0.0f);
                           });
    const auto from = static_cast<std::ptrdiff_t> (layer.size() / 2 + 2048);
    CHECK (std::equal (out.begin() + from, out.end(), layer.begin() + from));
    CHECK_FALSE (std::equal (out.begin(), out.begin() + from, layer.begin()));
}

TEST_CASE ("Spectral ducking doesn't depend on the block size and stays finite", "[unit][duck]")
{
    const auto melody = test::steadyTone (64.0, kRate, 1.0, 10, 0.9f);
    const auto layer = test::whiteNoise (kRate, 1.0);
    const auto p = duckSettings (DuckMode::Spectral);
    const auto whole = duck (layer, melody, p);
    CHECK (test::allFinite (whole));
    for (const auto blockSize : {1, 37, 128})
    {
        CAPTURE (blockSize);
        const auto out = duck (layer, melody, p, kRate, blockSize);
        // Release is read once a block; everything else is counted in samples.
        CHECK (out == whole);
    }
}

TEST_CASE ("Spectral ducking adds no latency, and Envelope is what it was", "[unit][duck][engine]")
{
    const auto input = test::steadyTone (57.0, kRate, 1.5, 8, 0.5f);
    const auto render = [&] (DuckMode mode, float amount)
    {
        auto p = duckSettings (mode, amount);
        test::setChoice (p, ParamId::outputMode, params::OutputMode::LayerOnly);
        auto engine = std::make_unique<ThunderEngine>();
        engine->prepare (kRate);
        auto left = input, right = input;
        for (std::size_t from = 0; from < left.size(); from += 256)
        {
            float* channels[] = {left.data() + from, right.data() + from};
            engine->process (channels, static_cast<int> (std::min<std::size_t> (256, left.size() - from)), {}, p);
        }
        return std::pair{left, engine->getLatencySamples()};
    };

    const auto [envelope, envelopeLatency] = render (DuckMode::Envelope, 60.0f);
    const auto [spectral, spectralLatency] = render (DuckMode::Spectral, 60.0f);
    CHECK (envelopeLatency == spectralLatency);

    // At Amount 0 both are the plain layer, sample for sample.
    CHECK (render (DuckMode::Envelope, 0.0f).first == render (DuckMode::Spectral, 0.0f).first);

    // The layer an octave above the melody keeps more of itself in Spectral.
    const auto from = static_cast<std::size_t> (kRate);
    CHECK (test::energy (spectral, from, input.size()) > 1.2 * test::energy (envelope, from, input.size()));
}

TEST_CASE ("Duck's panel offers both modes and shows the bands in Spectral", "[unit][ui][duck][plugin]")
{
    ThunderProcessor processor;
    const juce::TemporaryFile settings (".xml");
    test::chooseMotion (settings.getFile());
    processor.setSettingsFile (settings.getFile());
    processor.prepareToPlay (kRate, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);
    e.selectModule (8);
    auto& panel = dynamic_cast<ui::DuckPanel&> (e.getModulePanel (8));

    CHECK_FALSE (panel.getBands().isVisible());
    auto* mode = processor.getValueTreeState().getParameter ("duckMode");
    mode->setValueNotifyingHost (1.0f);
    CHECK (panel.getBands().isVisible());
    CHECK (panel.getBands().getBottom() <= panel.getBands().getParentComponent()->getHeight());
    CHECK (panel.getBands().getTitle().isNotEmpty());
    mode->setValueNotifyingHost (0.0f);
    CHECK_FALSE (panel.getBands().isVisible());

    // A band's bar hangs from the top: half way at 12 dB; 1 kHz sits in its own column.
    const juce::Rectangle<float> area (0.0f, 0.0f, 320.0f, 60.0f);
    const auto bar = ui::DuckBandsView::barFor (8, 12.0f, area);
    CHECK_THAT (bar.getY(), WithinAbs (0.0, 1.0e-4));
    CHECK_THAT (bar.getHeight(), WithinAbs (30.0, 1.0e-3));
    CHECK_THAT (bar.getCentreX(), WithinAbs (ui::DuckBandsView::xFor (1000.0, area), 1.0e-3));

    processor.editorBeingDeleted (editor.get());
}

TEST_CASE ("The editor sees which bands Duck turns down", "[unit][visual][duck][engine]")
{
    ThunderEngine engine;
    engine.prepare (kRate);
    auto& tap = engine.getVisualTap();
    tap.setWanted (visual::VisualTap::kFrames);
    auto p = duckSettings (DuckMode::Spectral);
    auto left = test::sine (500.0, kRate, 1.0, 0.5f), right = left;
    std::vector<visual::WaveFrame> frames (4096);
    visual::ModuleActivity last;
    for (std::size_t from = 0; from + 256 <= left.size(); from += 256)
    {
        float* channels[] = {left.data() + from, right.data() + from};
        engine.process (channels, 256, {}, p);
        if (const auto count = tap.readFrames (frames.data(), static_cast<int> (frames.size())); count > 0)
            last = frames[static_cast<std::size_t> (count - 1)].activity;
    }
    CHECK_THAT (last.duckReductionDb, WithinAbs (24.0, 0.5));
    CHECK (last.duckBands[6] >= 235); // 500 Hz, in tenths of a dB
    CHECK (last.duckBands[0] == 0);
    CHECK (last.duckBands[12] == 0);
}
