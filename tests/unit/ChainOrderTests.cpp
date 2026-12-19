// The reorderable chain (PRD FR-CORE-010, DEC-088): the seven `chainSlot`
// parameters set the order the audio modules run in; a new order comes in
// without a click, and the latency is the same in any order.

#include "support/TestSignals.h"

#include "core/engine/ThunderEngine.h"
#include "core/params/ChainOrder.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace thunder;
using params::ChainModule;
using params::ChainOrder;
using params::ParamId;
using params::ParamSnapshot;

namespace
{
constexpr double kRate = 48000.0;
constexpr int kBlock = 256;

// A layer with Pitch an octave up, Grains, Space and Tone on, the layer alone.
ParamSnapshot layerSettings (const ChainOrder& order = params::kUsualChainOrder)
{
    auto s = ParamSnapshot::defaults();
    s.set (ParamId::grainOn, 1.0f);
    s.set (ParamId::mix, 100.0f);
    test::setChoice (s, ParamId::outputMode, params::OutputMode::LayerOnly);
    s.set (ParamId::autoGain, 0.0f);
    params::setChainOrder (s, order);
    return s;
}

// Runs `input` (mono, as both channels) through a fresh engine; `settingsAt`
// gives the settings for the block that starts at a sample.
std::vector<float> render (const std::vector<float>& input,
                           const std::function<ParamSnapshot (std::size_t)>& settingsAt, int* latency = nullptr)
{
    ThunderEngine engine;
    engine.prepare (kRate);
    if (latency != nullptr)
        *latency = engine.getLatencySamples();
    auto left = input, right = input;
    TransportState transport;
    for (std::size_t start = 0; start < left.size(); start += kBlock)
    {
        const auto n = std::min<std::size_t> (kBlock, left.size() - start);
        float* channels[] = {left.data() + start, right.data() + start};
        engine.process (channels, static_cast<int> (n), transport, settingsAt (start));
    }
    return left;
}

constexpr ChainOrder kSpaceFirst{ChainModule::Space, ChainModule::Grains, ChainModule::Tone, ChainModule::Pitch,
                                 ChainModule::Time,  ChainModule::Width,  ChainModule::Shape};
} // namespace

TEST_CASE ("The slots give each module once, the usual order by default", "[unit][chain]")
{
    CHECK (params::chainOrderOf (ParamSnapshot::defaults()) == params::kUsualChainOrder);

    auto s = ParamSnapshot::defaults();
    params::setChainOrder (s, kSpaceFirst);
    CHECK (params::chainOrderOf (s) == kSpaceFirst);

    // A module named twice counts where it first comes; the one left out
    // follows in the usual order.
    s.set (ParamId::chainSlot5, static_cast<float> (params::enumIndex (ChainModule::Space)));
    const ChainOrder expected{ChainModule::Space, ChainModule::Grains, ChainModule::Tone, ChainModule::Pitch,
                              ChainModule::Width, ChainModule::Shape,  ChainModule::Time};
    CHECK (params::chainOrderOf (s) == expected);

    // Every slot naming one module: that one, then the rest as usual.
    for (const auto slot : params::kChainSlots)
        s.set (slot, static_cast<float> (params::enumIndex (ChainModule::Shape)));
    const auto order = params::chainOrderOf (s);
    CHECK (order[0] == ChainModule::Shape);
    CHECK (std::equal (order.begin() + 1, order.end(), params::kUsualChainOrder.begin()));
}

TEST_CASE ("Another order changes the sound, never the latency or the dry signal", "[unit][chain]")
{
    const auto input = test::sine (330.0, kRate, 1.0, 0.3f);
    int usualLatency = 0, spaceFirstLatency = 0;
    const auto usual = render (input, [] (std::size_t) { return layerSettings(); }, &usualLatency);
    const auto spaceFirst = render (input, [] (std::size_t) { return layerSettings (kSpaceFirst); }, &spaceFirstLatency);
    CHECK (usualLatency == spaceFirstLatency);

    double difference = 0.0;
    for (std::size_t i = input.size() / 2; i < input.size(); ++i)
        difference += std::abs (static_cast<double> (usual[i]) - static_cast<double> (spaceFirst[i]));
    CHECK (difference > 1.0); // the reverb now feeds the grains and the pitch shift

    // Mix 0%: the dry signal, aligned exactly as before, in either order.
    const auto dryOnly = [] (const ChainOrder& order)
    {
        auto s = layerSettings (order);
        s.set (ParamId::mix, 0.0f);
        test::setChoice (s, ParamId::outputMode, params::OutputMode::Blend);
        return s;
    };
    const auto dryUsual = render (input, [&] (std::size_t) { return dryOnly (params::kUsualChainOrder); });
    const auto dryMoved = render (input, [&] (std::size_t) { return dryOnly (kSpaceFirst); });
    CHECK (dryUsual == dryMoved);
}

TEST_CASE ("A new order comes in with a short dip, never a click", "[unit][chain]")
{
    const auto input = test::sine (220.0, kRate, 1.5, 0.3f);
    constexpr auto changeAt = static_cast<std::size_t> (0.6 * kRate);
    const auto out = render (input,
                             [] (std::size_t start)
                             { return layerSettings (start < changeAt ? params::kUsualChainOrder : kSpaceFirst); });
    CHECK (test::allFinite (out));

    const auto largestStep = [&out] (std::size_t from, std::size_t to)
    {
        float step = 0.0f;
        for (auto i = from + 1; i < to; ++i)
            step = std::max (step, std::abs (out[i] - out[i - 1]));
        return step;
    };
    // Each order has its own sound (the new one is brighter: the octave comes
    // after the reverb), so the change is measured against both.
    const auto before = largestStep (changeAt - 9600, changeAt);
    const auto after = largestStep (changeAt + 14400, out.size());
    const auto around = largestStep (changeAt, changeAt + 4800);
    INFO ("before " << before << ", after " << after << ", around the change " << around);
    CHECK (around < 1.2f * std::max (before, after) + 0.002f);

    // The layer dips (out over 10 ms, silent while the new order fills the
    // chain's latency, back over 10 ms), then plays on.
    const auto rms = [&out] (std::size_t from, std::size_t length)
    { return std::sqrt (test::energy (out, from, from + length) / static_cast<double> (length)); };
    double quietest = 1.0;
    for (auto at = changeAt; at < changeAt + 2400; at += 48)
        quietest = std::min (quietest, rms (at, 96));
    CHECK (quietest < 0.2 * rms (changeAt - 4800, 4800));
    CHECK (rms (changeAt + 9600, 4800) > 0.3 * rms (changeAt - 4800, 4800));
}

// ---- The chain rail (10B) ------------------------------------------------------------------------------------------

#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "support/TestSettings.h"

namespace
{
// Node indices in the rail (the module panels' order).
constexpr int kPitch = 0, kTime = 1, kGrains = 2, kStatic = 3, kSpace = 4, kTone = 5, kWidth = 6, kShape = 7, kDuck = 8;

struct WithEditor
{
    juce::File settings = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("ThunderChainTests-" + juce::Uuid().toString() + ".xml");
    ThunderProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> owner;
    ThunderEditor* editor = nullptr;

    WithEditor()
    {
        test::chooseMotion (settings);
        processor.setSettingsFile (settings);
        processor.prepareToPlay (kRate, 512);
        owner.reset (processor.createEditorAndMakeActive());
        editor = dynamic_cast<ThunderEditor*> (owner.get());
        REQUIRE (editor != nullptr);
    }

    ~WithEditor()
    {
        processor.editorBeingDeleted (owner.get());
        owner.reset();
        settings.deleteFile();
    }

    ui::ChainRail& rail() { return editor->getChain(); }

    ChainOrder hostOrder()
    {
        auto s = ParamSnapshot::defaults();
        for (const auto slot : params::kChainSlots)
        {
            auto* p = processor.getValueTreeState().getParameter (ui::paramIdString (slot));
            s.set (slot, p->convertFrom0to1 (p->getValue()));
        }
        return params::chainOrderOf (s);
    }
};
} // namespace

TEST_CASE ("The rail shows the modules in the chain's order, Static and Duck in their places", "[unit][chain][ui]")
{
    WithEditor f;
    auto& rail = f.rail();
    CHECK (rail.getDisplayOrder() == std::vector<int>{kPitch, kTime, kGrains, kStatic, kSpace, kTone, kWidth, kShape, kDuck});

    rail.setOrder (kSpaceFirst);
    CHECK (f.hostOrder() == kSpaceFirst);
    const std::vector<int> shown{kSpace, kGrains, kTone, kStatic, kPitch, kTime, kWidth, kShape, kDuck};
    CHECK (rail.getDisplayOrder() == shown);
    for (std::size_t p = 1; p < shown.size(); ++p)
        CHECK (rail.getNode (shown[p - 1]).getX() < rail.getNode (shown[p]).getX());

    // The first place carries the first slot, now Space's.
    const auto first = ui::paramIdString (ParamId::chainSlot1);
    CHECK (rail.getNode (kSpace).findChildWithID (first) != nullptr);
    CHECK (rail.getNode (kPitch).findChildWithID (first) == nullptr);

    // From the host (a preset, Morph, undo) as well.
    auto* slot1 = f.processor.getValueTreeState().getParameter ("chainSlot1");
    slot1->setValueNotifyingHost (slot1->convertTo0to1 (static_cast<float> (params::enumIndex (ChainModule::Shape))));
    CHECK (rail.getDisplayOrder().front() == kShape);
}

TEST_CASE ("A module dragged along the rail, or moved with Ctrl and the arrows, takes its new place",
           "[unit][chain][ui]")
{
    WithEditor f;
    auto& rail = f.rail();

    // Shape dropped on Pitch's place: first in the chain.
    rail.dropModule (kShape, static_cast<float> (rail.getNode (kPitch).getBounds().getCentreX()));
    CHECK (f.hostOrder() == ChainOrder{ChainModule::Shape, ChainModule::Pitch, ChainModule::Time, ChainModule::Grains,
                                       ChainModule::Space, ChainModule::Tone, ChainModule::Width});

    // Dropped where it is: nothing changes, and it goes back to its place.
    const auto before = f.hostOrder();
    const auto x = rail.getNode (kShape).getX();
    rail.dropModule (kShape, static_cast<float> (rail.getNode (kShape).getBounds().getCentreX() + 3));
    CHECK (f.hostOrder() == before);
    CHECK (rail.getNode (kShape).getX() == x);

    // Ctrl (⌘) → and ←, one place at a time; never past the ends; Static stays.
    const juce::ModifierKeys command{juce::ModifierKeys::commandModifier};
    auto& pitch = rail.getNode (kPitch);
    CHECK (pitch.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, command, 0)));
    CHECK (f.hostOrder()[2] == ChainModule::Pitch);
    CHECK (rail.getNode (kShape).keyPressed (juce::KeyPress (juce::KeyPress::leftKey, command, 0)));
    CHECK (f.hostOrder()[0] == ChainModule::Shape);
    CHECK (rail.getNode (kStatic).keyPressed (juce::KeyPress (juce::KeyPress::rightKey, command, 0)));
    CHECK (rail.getDisplayOrder()[3] == kStatic);

    // A plain click still shows the module.
    rail.clickNode (kTone);
    CHECK (f.editor->getSelectedModule() == kTone);

    // Reset order: the usual one, and the rail as it always looked.
    rail.resetOrder();
    CHECK (f.hostOrder() == params::kUsualChainOrder);
    CHECK (rail.getDisplayOrder() == std::vector<int>{kPitch, kTime, kGrains, kStatic, kSpace, kTone, kWidth, kShape, kDuck});
}
