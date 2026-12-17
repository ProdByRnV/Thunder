// Shape's drawn shape (PRD FR-SHAPE-005, DEC-076; UI.md §11.8; ROADMAP
// T-1.4-02): the curve and drawing on it, what Shape plays from it, where it
// is saved (projects, presets, Morph's sound B, Generate's history), and the
// Shape panel's picker and drawing. Headless: no window is shown.

#include "support/TestHost.h"
#include "support/TestSettings.h"
#include "support/TestSignals.h"

#include "core/dsp/shape/ShapeModule.h"
#include "core/generation/Candidate.h"
#include "core/generation/Generator.h"
#include "core/generation/History.h"
#include "core/perform/SoundB.h"
#include "core/presets/PresetDocument.h"
#include "core/state/ShapeCurveState.h"
#include "core/state/StateIds.h"
#include "core/state/StateManager.h"
#include "core/util/Rng.h"
#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/ui/ParamUi.h"
#include "plugin/ui/regions/ModulePanels.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace thunder;
using Catch::Matchers::WithinAbs;
using params::ParamId;
using params::ParamSnapshot;
using params::ShapeCurve;
using params::ShapeType;

namespace
{
constexpr double kRate = 48000.0;
constexpr std::size_t kBar = 96000; // 4/4 at 120 BPM
constexpr int kShapePanel = 7;

const ShapeCurve::Point& at (const ShapeCurve& c, int i)
{
    return c.points[static_cast<std::size_t> (i)];
}

// Up, a step down, a level line and back up: every kind of line.
ShapeCurve drawing()
{
    ShapeCurve c;
    c.move (0, 0.0f, 0.2f);
    c.setBend (0, -0.5f);
    c.move (1, 0.25f, 1.0f);
    c.add (0.5f, 0.9f);
    c.add (0.5f, 0.1f); // a step
    c.add (0.75f, 0.1f);
    c.move (5, 1.0f, 0.6f);
    c.setBend (4, 0.8f);
    return c;
}

// The same level all through the cycle.
ShapeCurve levelLine (float level)
{
    auto c = ShapeCurve::from (ShapeType::RampUp);
    c.move (0, 0.0f, level);
    c.move (1, 1.0f, level);
    return c;
}

ParamSnapshot playing (const ShapeCurve& curve, float depth = 100.0f, float smooth = 0.0f)
{
    auto p = ParamSnapshot::defaults();
    p.set (ParamId::shapeOn, 1.0f);
    p.set (ParamId::shapeCustom, 1.0f);
    p.set (ParamId::shapeRate, 1.0f); // 1 bar
    p.set (ParamId::shapeDepth, depth);
    p.set (ParamId::shapeSmooth, smooth);
    p.shapeCurve = curve;
    return p;
}

// One bar from the song's start of a steady 1.0 through Shape.
template<typename SettingsFor> std::vector<float> run (int blockSize, SettingsFor&& settingsFor)
{
    dsp::ShapeModule shape;
    shape.prepare ({kRate, 4096, 2});

    TransportState t;
    t.hasHostInfo = true;
    t.isPlaying = true;
    std::vector<float> left (kBar, 1.0f), right (kBar, 1.0f);
    for (std::size_t from = 0, block = 0; from < kBar; ++block)
    {
        const auto n = std::min (static_cast<std::size_t> (blockSize), kBar - from);
        float* channels[] = {left.data() + from, right.data() + from};
        juce::dsp::AudioBlock<float> audio (channels, 2, n);
        const ParamSnapshot settings = settingsFor (block);
        shape.process (audio, ProcessContext{t, settings});
        t = t.advancedBy (static_cast<int> (n), kRate);
        from += n;
    }
    return left;
}

struct TempFolder
{
    juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ThunderShapeDrawingTests-" + juce::Uuid().toString());
    TempFolder() { folder.createDirectory(); }
    ~TempFolder() { folder.deleteRecursively(); }
};

struct Plugin
{
    TempFolder temp;
    ThunderProcessor processor;

    Plugin()
    {
        const auto settings = temp.folder.getChildFile ("settings.xml");
        processor.setSettingsFile (settings);
        test::chooseMotion (settings);
        processor.getPresetManager().setUserFolder (temp.folder.getChildFile ("Presets"));
    }

    juce::RangedAudioParameter& param (ParamId id) { return ui::parameter (processor.getValueTreeState(), id); }
    void set (ParamId id, float v) { param (id).setValueNotifyingHost (param (id).convertTo0to1 (v)); }
    float get (ParamId id)
    {
        return processor.getValueTreeState().getRawParameterValue (ui::paramIdString (id))->load();
    }
    juce::MemoryBlock save()
    {
        juce::MemoryBlock data;
        processor.getStateInformation (data);
        return data;
    }
    void open (const juce::MemoryBlock& data)
    {
        processor.setStateInformation (data.getData(), static_cast<int> (data.getSize()));
    }
};

struct WithEditor : Plugin
{
    std::unique_ptr<juce::AudioProcessorEditor> owner;
    ThunderEditor* editor = nullptr;

    WithEditor()
    {
        processor.prepareToPlay (kRate, 512);
        owner.reset (processor.createEditorAndMakeActive());
        editor = dynamic_cast<ThunderEditor*> (owner.get());
        REQUIRE (editor != nullptr);
        editor->selectModule (kShapePanel);
    }

    ~WithEditor()
    {
        processor.editorBeingDeleted (owner.get());
        owner.reset();
    }

    ui::ShapePanel& panel() { return dynamic_cast<ui::ShapePanel&> (editor->getModulePanel (kShapePanel)); }
    ui::ShapeDrawView& view() { return panel().getDrawing(); }

    ui::SegmentedControl& picker()
    {
        ui::SegmentedControl* found = nullptr;
        const auto id = ui::paramIdString (ParamId::shapeType);
        for (auto* child : panel().getChildren())
            if (auto* c = dynamic_cast<ui::SegmentedControl*> (child->findChildWithID (id)))
                found = c;
        REQUIRE (found != nullptr);
        return *found;
    }

    // Where a place in the cycle and a level are in the drawing.
    juce::Point<float> spot (float where, float level)
    {
        const auto first = view().getPointPosition (0);
        const auto last = view().getPointPosition (view().getShownCurve().count - 1);
        const auto height = static_cast<float> (view().getHeight()) - 2.0f * first.x;
        return {first.x + (last.x - first.x) * where, first.x + height * (1.0f - level)};
    }
};

// Counts how often the host hears that the project changed.
struct ChangeCounter final : juce::AudioProcessorListener
{
    int changes = 0;
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
    {
        if (details.nonParameterStateChanged)
            ++changes;
    }
};

bool identical (const std::vector<float>& a, const std::vector<float>& b)
{
    return std::equal (a.begin(), a.end(), b.begin(), b.end(),
                       [] (float x, float y) { return juce::exactlyEqual (x, y); });
}

float largestStep (const std::vector<float>& s)
{
    auto largest = 0.0f;
    for (std::size_t i = 1; i < s.size(); ++i)
        largest = std::max (largest, std::abs (s[i] - s[i - 1]));
    return largest;
}
} // namespace

// ---- The curve
// -------------------------------------------------------------------------------------------------------

TEST_CASE ("A drawn shape goes through its points, straight or bent between them", "[unit][shape][drawing]")
{
    const auto c = drawing();
    REQUIRE (c.isValid());
    REQUIRE (c.count == 6);
    CHECK_THAT (c.levelAt (0.0), WithinAbs (0.2, 1e-6));
    CHECK_THAT (c.levelAt (0.25), WithinAbs (1.0, 1e-6));
    CHECK_THAT (c.levelAt (0.375), WithinAbs (0.95, 1e-6)); // straight
    CHECK_THAT (c.levelAt (0.4999), WithinAbs (0.9, 1e-3)); // before the step
    CHECK_THAT (c.levelAt (0.5), WithinAbs (0.1, 1e-6));    // and after it
    CHECK_THAT (c.levelAt (1.25), WithinAbs (1.0, 1e-6));   // the next cycle

    // Bent down, then up: half way along, a full bend is 7/16 off the middle.
    CHECK_THAT (c.levelAt (0.125), WithinAbs (0.2 + 0.8 * (0.5 - 0.5 * 0.4375), 1e-5));
    CHECK_THAT (c.levelAt (0.875), WithinAbs (0.1 + 0.5 * (0.5 + 0.8 * 0.4375), 1e-5));

    // A bent line only moves towards its end, whatever the bend.
    for (const auto bend : {-1.0, -0.3, 0.0, 0.6, 1.0})
        for (int i = 0; i < 100; ++i)
            CHECK (ShapeCurve::bent (bend, (i + 1) / 100.0) >= ShapeCurve::bent (bend, i / 100.0));
}

TEST_CASE ("Drawing keeps the points in order and in range", "[unit][shape][drawing]")
{
    ShapeCurve c;
    CHECK (c.isValid());

    // The ends stay at the ends, and can't go.
    c.move (0, 0.4f, 0.7f);
    CHECK_THAT (at (c, 0).at, WithinAbs (0.0, 1e-9));
    CHECK_THAT (at (c, 0).level, WithinAbs (0.7, 1e-6));
    CHECK_FALSE (c.remove (0));
    CHECK_FALSE (c.remove (c.count - 1));

    // Others stop at their neighbours.
    c.move (1, 1.7f, -3.0f);
    CHECK_THAT (at (c, 1).at, WithinAbs (1.0, 1e-9));
    CHECK_THAT (at (c, 1).level, WithinAbs (0.0, 1e-9));

    // There is a limit.
    while (c.count < ShapeCurve::kMaxPoints)
        REQUIRE (c.add (0.5f, 0.5f) > 0);
    CHECK (c.add (0.5f, 0.5f) == -1);
    CHECK (c.isValid());

    // Nothing anyone can do, with any numbers, breaks it.
    util::Rng rng (77);
    const auto any = [&rng]
    {
        const auto v = 3.0f * rng.nextFloat() - 1.0f;
        return v > 1.95f ? std::numeric_limits<float>::quiet_NaN() : v;
    };
    for (int i = 0; i < 20000; ++i)
    {
        const auto index = static_cast<int> (rng.nextFloat() * 36.0f) - 2;
        const auto x = any();
        const auto y = any();
        switch (static_cast<int> (rng.nextFloat() * 5.0f))
        {
            case 0:
                c.add (x, y);
                break;
            case 1:
                c.remove (index);
                break;
            case 2:
                c.move (index, x, y);
                break;
            case 3:
                c.setBend (index, x);
                break;
            default:
                c.bendThrough (index, x);
                break;
        }
        REQUIRE (c.isValid());
    }
}

TEST_CASE ("A line bends through where its middle is dragged", "[unit][shape][drawing]")
{
    ShapeCurve c;
    c.move (0, 0.0f, 0.2f);
    for (const auto level : {0.3f, 0.6f, 0.85f})
    {
        c.bendThrough (0, level);
        CHECK_THAT (c.levelAt (0.25), WithinAbs (level, 1e-3));
    }
    c.bendThrough (0, 0.999f); // further than it can: as far as it goes
    CHECK_THAT (at (c, 0).bend, WithinAbs (1.0, 1e-6));

    const auto before = c;
    c.bendThrough (1, 0.4f); // level from 1 to 1: nothing to bend
    CHECK (c == before);
}

TEST_CASE ("The built-in shapes can be drawn on from", "[unit][shape][drawing]")
{
    for (int s = 0; s < dsp::ShapeModule::kNumShapes; ++s)
    {
        const auto type = static_cast<ShapeType> (s);
        const auto c = ShapeCurve::from (type);
        INFO ("shape " << s);
        REQUIRE (c.isValid());
        for (int i = 0; i < 1000; ++i)
        {
            const auto phase = (i + 0.5) / 1000.0;
            const auto after = dsp::ShapeModule::shapeAt (type, phase + 0.002);
            const auto before = dsp::ShapeModule::shapeAt (type, phase - 0.002);
            if (std::abs (after - before) < 0.5f) // not right at a step
                REQUIRE_THAT (c.levelAt (phase), WithinAbs (dsp::ShapeModule::shapeAt (type, phase), 0.05));
        }
    }
}

TEST_CASE ("Smoothing a drawn shape averages it", "[unit][shape][drawing]")
{
    dsp::DrawnShape drawn;
    for (const auto& c : {ShapeCurve{}, drawing(), ShapeCurve::from (ShapeType::Chop)})
    {
        drawn.set (c);
        for (const auto width : {0.01, 0.1, 0.5})
            for (const auto phase : {0.0, 0.1, 0.26, 0.5, 0.76, 0.99})
            {
                auto sum = 0.0;
                constexpr int taps = 20000;
                for (int i = 0; i < taps; ++i)
                    sum += static_cast<double> (c.levelAt (phase + width * ((i + 0.5) / taps - 0.5)));
                CHECK_THAT (drawn.smoothedAt (phase, width), WithinAbs (sum / taps, 2e-4));
            }
    }
}

// ---- What Shape plays
// ------------------------------------------------------------------------------------------------

TEST_CASE ("Shape plays the drawn shape in time with the song", "[unit][shape][drawing]")
{
    const auto c = drawing();
    for (const auto depth : {100.0f, 50.0f})
    {
        const auto out = run (256, [&] (std::size_t) { return playing (c, depth); });
        for (const auto phase : {0.1, 0.2, 0.3, 0.45, 0.6, 0.7, 0.9})
        {
            INFO ("phase " << phase << " depth " << depth);
            const auto level = 1.0f - depth / 100.0f * (1.0f - c.levelAt (phase));
            CHECK_THAT (out[static_cast<std::size_t> (phase * static_cast<double> (kBar))], WithinAbs (level, 5e-3));
        }
    }

    // Whatever the host's block size.
    const auto small = run (32, [&] (std::size_t) { return playing (c, 80.0f, 30.0f); });
    const auto large = run (4096, [&] (std::size_t) { return playing (c, 80.0f, 30.0f); });
    auto worst = 0.0f;
    for (std::size_t i = 0; i < kBar; ++i)
        worst = std::max (worst, std::abs (small[i] - large[i]));
    CHECK (worst < 1.0e-5f);

    // With Custom off the drawing is ignored.
    const auto builtIn = [] (const ShapeCurve& curve)
    {
        auto p = playing (curve);
        p.set (ParamId::shapeCustom, 0.0f);
        return p;
    };
    CHECK (identical (run (256, [&] (std::size_t) { return builtIn (c); }),
                      run (256, [&] (std::size_t) { return builtIn ({}); })));
}

TEST_CASE ("Drawing while the song plays, and switching Custom, never clicks", "[unit][shape][drawing]")
{
    // From silence to full at every block: the gain follows with its 1 ms
    // glide, so no step is larger than that allows.
    const auto silent = levelLine (0.0f), full = levelLine (1.0f);
    const auto allowed = static_cast<float> (1.0 - std::exp (-1.0 / (0.001 * kRate))) * 1.01f;

    const auto drawn = run (512, [&] (std::size_t block) { return playing (block % 2 == 0 ? full : silent); });
    CHECK (largestStep (drawn) > 0.01f);
    CHECK (largestStep (drawn) <= allowed);

    const auto switched = run (512,
                               [&] (std::size_t block)
                               {
                                   auto p = playing (full);
                                   p.set (ParamId::shapeCustom, block % 2 == 0 ? 1.0f : 0.0f);
                                   return p;
                               });
    CHECK (largestStep (switched) > 0.001f);
    CHECK (largestStep (switched) <= allowed);
}

TEST_CASE ("The plugin plays a shape as it is drawn", "[unit][shape][drawing][plugin]")
{
    Plugin p;
    p.processor.prepareToPlay (kRate, 512);
    p.set (ParamId::outputMode, 1.0f); // Layer Only
    p.set (ParamId::shapeOn, 1.0f);
    p.set (ParamId::shapeCustom, 1.0f);
    p.set (ParamId::shapeDepth, 100.0f);

    const auto tone = test::sine (220.0, kRate, 1.0, 0.25f);
    const auto level = [&]
    {
        juce::AudioBuffer<float> block (2, 512);
        juce::MidiBuffer midi;
        auto last = 0.0f;
        for (int b = 0; b < 90; ++b)
        {
            for (int ch = 0; ch < 2; ++ch)
                block.copyFrom (ch, 0, tone.data() + b * 512, 512);
            p.processor.processBlock (block, midi);
            last = block.getRMSLevel (0, 0, 512);
        }
        return last;
    };

    p.processor.setShapeCurve (levelLine (1.0f));
    level();
    CHECK (level() > 0.01f);
    p.processor.setShapeCurve (levelLine (0.0f));
    level();
    CHECK (level() < 1.0e-4f);
}

// ---- Saving it
// -------------------------------------------------------------------------------------------------------

TEST_CASE ("A saved drawing comes back exactly", "[unit][shape][drawing][state]")
{
    // Nothing is saved for the curve everyone starts with.
    CHECK_FALSE (state::shapeCurveToTree ({}).isValid());
    const auto none = state::shapeCurveFromTree ({});
    REQUIRE (none.has_value());
    CHECK (*none == ShapeCurve{});

    // Every position and level there can be, through XML text.
    for (int from = 1; from < 10000; from += 30)
    {
        ShapeCurve c;
        REQUIRE (c.remove (1));
        for (int i = 0; i < 30; ++i)
        {
            const auto v = static_cast<float> (std::min (from + i, 10000)) / 10000.0f;
            REQUIRE (c.add (v, v) > 0);
            c.setBend (i, i % 2 == 0 ? v : -v);
        }
        const auto xml = state::shapeCurveToTree (c).createXml();
        REQUIRE (xml != nullptr);
        const auto again = juce::parseXML (xml->toString());
        REQUIRE (again != nullptr);
        const auto read = state::shapeCurveFromTree (juce::ValueTree::fromXml (*again));
        REQUIRE (read.has_value());
        REQUIRE (*read == c);
    }
}

TEST_CASE ("A damaged drawing is refused whole", "[unit][shape][drawing][state]")
{
    const auto isReadable = [] (const juce::String& points)
    {
        const auto xml = juce::parseXML ("<ShapeCurve>" + points + "</ShapeCurve>");
        REQUIRE (xml != nullptr);
        return state::shapeCurveFromTree (juce::ValueTree::fromXml (*xml)).has_value();
    };
    const auto point = [] (const juce::String& where, const juce::String& level)
    { return "<Point at=\"" + where + "\" level=\"" + level + "\"/>"; };
    const auto start = point ("0", "1"), end = point ("1", "0");

    CHECK (isReadable (start + end));
    const juce::StringArray damaged{
        {},
        start,
        end + start,
        start + "<Point at=\"0.5\"/>" + end,
        start + point ("half", "1") + end,
        start + point ("0.5", "1.5") + end,
        start + point ("nan", "1") + end,
        start + point ("1e99", "1") + end,
        start + point ("-", "1") + end,
        start + "<Point at=\"0.5\" level=\"1\" bend=\"2\"/>" + end,
        start + point ("0.6", "1") + point ("0.5", "1") + end,
        start + "<Spot at=\"0.5\" level=\"1\"/>" + end,
        start + juce::String::repeatedString (point ("0.5", "1"), 31) + end,
    };
    for (const auto& bad : damaged)
    {
        INFO (bad);
        CHECK_FALSE (isReadable (bad));
    }
    CHECK_FALSE (state::shapeCurveFromTree (juce::ValueTree ("Something")).has_value());
}

TEST_CASE ("The project keeps the drawn shape", "[unit][shape][drawing][state][plugin]")
{
    Plugin a;
    const auto untouched = a.save();
    CHECK_FALSE (state::readBinaryState (untouched.getData(), untouched.getSize())
                     .getChildWithName (state::ids::session)
                     .getChildWithName (state::ids::shapeCurve)
                     .isValid());

    a.set (ParamId::shapeCustom, 1.0f);
    a.processor.setShapeCurve (drawing());
    CHECK (a.processor.getPresetManager().isModified());
    const auto saved = a.save();

    Plugin b;
    b.open (saved);
    CHECK (b.processor.getShapeCurve() == drawing());
    CHECK_THAT (b.get (ParamId::shapeCustom), WithinAbs (1.0, 1e-6));
    CHECK (b.processor.getPresetManager().isModified());

    // A project without one, as every project saved before, has the first curve.
    b.open (untouched);
    CHECK (b.processor.getShapeCurve() == ShapeCurve{});
    CHECK_THAT (b.get (ParamId::shapeCustom), WithinAbs (0.0, 1e-6));
    CHECK_FALSE (b.processor.getPresetManager().isModified());

    // A damaged one loses the drawing only.
    auto tree = state::readBinaryState (saved.getData(), saved.getSize());
    auto secondPoint =
        tree.getChildWithName (state::ids::session).getChildWithName (state::ids::shapeCurve).getChild (1);
    REQUIRE (secondPoint.isValid());
    secondPoint.setProperty (state::ids::shapePointLevel, "7", nullptr);
    juce::MemoryBlock damaged;
    state::writeBinaryState (tree, damaged);
    b.processor.setShapeCurve (drawing());
    b.open (damaged);
    CHECK (b.processor.getShapeCurve() == ShapeCurve{});
    CHECK_THAT (b.get (ParamId::shapeCustom), WithinAbs (1.0, 1e-6));
}

TEST_CASE ("Presets keep the drawn shape", "[unit][shape][drawing][presets][plugin]")
{
    Plugin p;
    auto& manager = p.processor.getPresetManager();
    p.set (ParamId::shapeCustom, 1.0f);
    p.processor.setShapeCurve (drawing());
    presets::Metadata meta;
    meta.name = "Drawn";
    REQUIRE (manager.saveAs (meta) == presets::SaveResult::ok);
    CHECK_FALSE (manager.isModified());
    const auto file = manager.fileForName ("Drawn");
    REQUIRE (file.has_value());

    // Drawing on is a change to the sound, and Esc in the browser takes a
    // preview back, drawing and all.
    auto further = drawing();
    further.move (1, 0.2f, 0.8f);
    p.processor.setShapeCurve (further);
    CHECK (manager.isModified());
    const auto before = manager.makeRevertPoint();
    CHECK (manager.loadInit().isEmpty());
    CHECK (p.processor.getShapeCurve() == ShapeCurve{});
    CHECK_FALSE (manager.isModified());
    manager.revertTo (before);
    CHECK (p.processor.getShapeCurve() == further);
    CHECK (manager.isModified());

    CHECK (manager.loadFile (*file).isEmpty());
    CHECK (p.processor.getShapeCurve() == drawing());
    CHECK_THAT (p.get (ParamId::shapeCustom), WithinAbs (1.0, 1e-6));
    CHECK_FALSE (manager.isModified());

    // A preset whose drawing is damaged is refused like any damaged preset.
    const auto text = file->loadFileAsString();
    REQUIRE (text.contains ("at=\"0.25\""));
    const auto broken = p.temp.folder.getChildFile ("Broken.thunderpreset");
    REQUIRE (broken.replaceWithText (text.replace ("at=\"0.25\"", "at=\"0.95\"")));
    CHECK (manager.loadFile (broken).isNotEmpty());
    CHECK (p.processor.getShapeCurve() == drawing());
}

TEST_CASE ("Morph changes to sound B's drawing half way", "[unit][shape][drawing][perform]")
{
    auto a = ParamSnapshot::defaults();
    a.shapeCurve = ShapeCurve::from (ShapeType::Gate);

    auto b = perform::SoundB::defaults ("B");
    b.shapeCurve = drawing();
    b.values[params::toIndex (ParamId::shapeCustom)] = 1.0f;

    ParamSnapshot out;
    perform::applyMorph (a, b.toMorphSound(), 0.49f, out);
    CHECK (out.shapeCurve == a.shapeCurve);
    CHECK_FALSE (out.isOn (ParamId::shapeCustom));
    perform::applyMorph (a, b.toMorphSound(), 0.5f, out);
    CHECK (out.shapeCurve == drawing());
    CHECK (out.isOn (ParamId::shapeCustom));

    // Saved with the project.
    const auto again = perform::SoundB::fromValueTree (b.toValueTree ("2.0.0"));
    REQUIRE (again.has_value());
    CHECK (again->shapeCurve == drawing());
    CHECK (*again == b);
    b.shapeCurve = {};
    CHECK_FALSE (*again == b);
}

TEST_CASE ("Applying a layer leaves the drawing, and Undo brings back the one that played",
           "[unit][shape][drawing][generate][plugin]")
{
    Plugin p;
    p.set (ParamId::shapeOn, 1.0f);
    p.set (ParamId::shapeCustom, 1.0f);
    p.processor.setShapeCurve (drawing());

    // A generated layer plays a built-in shape or none.
    generation::Candidate layer;
    layer.sound.sound = ParamSnapshot::defaults();
    layer.sound.sound.set (ParamId::grainAmount, 91.0f);
    layer.sound.character = "Haze";
    p.processor.applyCandidate (layer);
    CHECK (p.processor.isApplied (layer));
    CHECK_THAT (p.get (ParamId::shapeCustom), WithinAbs (0.0, 1e-6));
    CHECK (p.processor.getShapeCurve() == drawing());

    p.processor.setShapeCurve (ShapeCurve::from (ShapeType::Gate)); // drawn on since
    p.processor.undoGeneration();
    CHECK_THAT (p.get (ParamId::shapeCustom), WithinAbs (1.0, 1e-6));
    CHECK (p.processor.getShapeCurve() == drawing());
}

TEST_CASE ("A locked Shape keeps its drawing in the history", "[unit][shape][drawing][generate][state]")
{
    generation::Request request;
    request.seed = 4711;
    request.intensity = 0.8f;
    request.locks.set (params::Group::Shape, true);
    request.current.set (ParamId::shapeOn, 1.0f);
    request.current.set (ParamId::shapeCustom, 1.0f);
    request.current.shapeCurve = drawing();
    const auto sound = generation::generate (request).sound;
    CHECK (sound.isOn (ParamId::shapeCustom));
    CHECK (sound.shapeCurve == drawing());
    request.locks.set (params::Group::Shape, false);
    CHECK_FALSE (generation::generate (request).sound.isOn (ParamId::shapeCustom));

    // The set was made with that drawing: another one gives other layers.
    auto set = std::make_shared<generation::LayerSet>();
    set->settings.locks.set (params::Group::Shape, true);
    set->current = request.current;
    CHECK (set->fits (request.current));
    auto other = request.current;
    other.shapeCurve = {};
    CHECK_FALSE (set->fits (other));

    generation::History history;
    history.add (set);
    generation::AppliedSound applied;
    applied.before.set (ParamId::shapeCustom, 1.0f);
    applied.before.shapeCurve = drawing();
    history.add (applied);

    juce::ValueTree tree ("Generation");
    history.writeTo (tree);
    auto again = generation::History::readFrom (tree);
    REQUIRE (again.getNumSteps() == 2);
    REQUIRE (again.getShown() != nullptr);
    CHECK (again.getShown()->current.shapeCurve == drawing());
    REQUIRE (again.toUndo() != nullptr);
    CHECK (again.toUndo()->applied.before.shapeCurve == drawing());
    CHECK (again.toUndo()->applied.after.shapeCurve == ShapeCurve{});
}

// ---- The panel
// -------------------------------------------------------------------------------------------------------

TEST_CASE ("Custom in Shape's picker shows the drawing", "[unit][ui][shape][drawing]")
{
    WithEditor e;
    auto& picker = e.picker();
    REQUIRE (picker.getNumSegments() == 7);
    CHECK (picker.getSegment (6).getTitle() == "Custom");
    CHECK (e.panel().getDisplay().isVisible());
    CHECK_FALSE (e.view().isVisible());

    picker.choose (2);
    picker.choose (6);
    CHECK_THAT (e.get (ParamId::shapeCustom), WithinAbs (1.0, 1e-6));
    CHECK_THAT (e.get (ParamId::shapeType), WithinAbs (2.0, 1e-6)); // Gate waits
    CHECK (picker.getSelectedOption() == 6);
    CHECK_FALSE (e.panel().getDisplay().isVisible());
    CHECK (e.view().isVisible());
    CHECK (e.view().getWidth() == 380);
    CHECK (e.view().getHeight() > 200);
    CHECK (e.view().getParentComponent()->getLocalBounds().contains (e.view().getBounds()));
    CHECK_FALSE (e.view().getBounds().intersects (picker.getBounds()));

    picker.choose (0);
    CHECK_THAT (e.get (ParamId::shapeCustom), WithinAbs (0.0, 1e-6));
    CHECK_THAT (e.get (ParamId::shapeType), WithinAbs (0.0, 1e-6));
    CHECK (e.panel().getDisplay().isVisible());

    // The host's automation moves the picker too.
    e.set (ParamId::shapeCustom, 1.0f);
    CHECK (picker.getSelectedOption() == 6);
    e.set (ParamId::shapeType, 4.0f);
    CHECK (picker.getSelectedOption() == 6);
    e.set (ParamId::shapeCustom, 0.0f);
    CHECK (picker.getSelectedOption() == 4);
}

TEST_CASE ("Points are added, moved and removed with the mouse", "[unit][ui][shape][drawing]")
{
    using Part = ui::ShapeDrawView::Part;
    WithEditor e;
    e.picker().choose (6);
    auto& view = e.view();
    ChangeCounter host;
    e.processor.addListener (&host);

    // A press on an empty spot adds a point at the nearest sixteenth; the same
    // drag moves it.
    const auto start = e.processor.getShapeCurve();
    view.press (e.spot (0.26f, 0.3f), true);
    REQUIRE (e.processor.getShapeCurve().count == 4); // heard at once
    CHECK_THAT (at (e.processor.getShapeCurve(), 1).at, WithinAbs (0.25, 1e-6));
    CHECK (host.changes == 0);
    view.dragTo (e.spot (0.38f, 0.5f), true);
    view.dragTo (e.spot (0.37f, 0.4f), true);
    view.release();
    CHECK (host.changes == 1); // once, when it is done
    auto c = e.processor.getShapeCurve();
    CHECK_THAT (at (c, 1).at, WithinAbs (0.375, 1e-6));
    CHECK_THAT (at (c, 1).level, WithinAbs (0.4, 5e-3));

    // With Shift it goes anywhere.
    view.press (view.getPointPosition (1), false);
    view.dragTo (e.spot (0.11f, 0.4f), false);
    view.release();
    CHECK_THAT (at (e.processor.getShapeCurve(), 1).at, WithinAbs (0.11, 5e-3));

    // A press alone moves nothing, and is no change.
    c = e.processor.getShapeCurve();
    const auto changes = host.changes;
    view.press (view.getPointPosition (1) + juce::Point<float> (3.0f, 2.0f), true);
    view.release();
    CHECK (e.processor.getShapeCurve() == c);
    CHECK (host.changes == changes);

    // A double click removes a point ...
    view.press (view.getPointPosition (1), true);
    view.release();
    view.doubleClick (view.getPointPosition (1));
    CHECK (e.processor.getShapeCurve() == start);

    // ... but not the one its first click has just made.
    const auto spot = e.spot (0.25f, 0.95f);
    REQUIRE (view.hitTestAt (spot).part == Part::nothing);
    view.press (spot, true);
    view.release();
    view.doubleClick (spot);
    CHECK (e.processor.getShapeCurve().count == 4);

    e.processor.removeListener (&host);
}

TEST_CASE ("Lines are bent by their rings", "[unit][ui][shape][drawing]")
{
    using Part = ui::ShapeDrawView::Part;
    WithEditor e;
    e.picker().choose (6);
    auto& view = e.view();

    const auto ring = view.getRingPosition (0);
    REQUIRE (view.hitTestAt (ring).part == Part::line);
    REQUIRE (view.hitTestAt (ring).index == 0);
    CHECK (view.hitTestAt (view.getRingPosition (1)).part == Part::nothing); // a level line has none

    view.press (ring, true);
    view.dragTo (e.spot (0.25f, 0.2f), true);
    view.release();
    CHECK_THAT (e.processor.getShapeCurve().levelAt (0.25), WithinAbs (0.2, 5e-3));
    CHECK (e.processor.getShapeCurve().count == 3);

    view.doubleClick (view.getRingPosition (0));
    CHECK_THAT (e.processor.getShapeCurve().levelAt (0.25), WithinAbs (0.5, 1e-5));
}

TEST_CASE ("The drawing's menu starts from a built-in shape and undoes", "[unit][ui][shape][drawing]")
{
    WithEditor e;
    e.picker().choose (6);
    auto& view = e.view();
    const auto first = e.processor.getShapeCurve();
    CHECK_FALSE (view.canUndo());

    view.startFrom (ShapeType::Chop);
    CHECK (e.processor.getShapeCurve() == ShapeCurve::from (ShapeType::Chop));
    view.press (e.spot (0.5f, 0.5f), true);
    view.dragTo (e.spot (0.5f, 0.7f), true);
    view.release();
    view.undo(); // the whole drag
    CHECK (e.processor.getShapeCurve() == ShapeCurve::from (ShapeType::Chop));
    view.undo();
    CHECK (e.processor.getShapeCurve() == first);
    CHECK_FALSE (view.canUndo());
    CHECK (view.buildMenu ({}).getNumItems() == 2);

    // The header's reset puts the first curve back, and that can be undone.
    view.startFrom (ShapeType::Gate);
    e.panel().resetToDefaults();
    CHECK (e.processor.getShapeCurve() == ShapeCurve{});
    CHECK_THAT (e.get (ParamId::shapeCustom), WithinAbs (0.0, 1e-6));
    view.undo();
    CHECK (e.processor.getShapeCurve() == ShapeCurve::from (ShapeType::Gate));
}

TEST_CASE ("The drawing follows a preset loaded meanwhile", "[unit][ui][shape][drawing]")
{
    WithEditor e;
    e.picker().choose (6);
    e.view().startFrom (ShapeType::Gate);
    e.processor.setShapeCurve (drawing()); // as a preset does
    e.editor->updateVisuals (true, 0.0);
    CHECK (e.view().getShownCurve() == drawing());
    CHECK_FALSE (e.view().canUndo()); // those steps belonged to another sound

    // Not while a hand is on it; once it lets go, it does.
    e.view().press (e.view().getPointPosition (1), true);
    e.processor.setShapeCurve ({});
    e.editor->updateVisuals (true, 0.0);
    CHECK (e.view().getShownCurve() == drawing());
    e.view().release();
    e.editor->updateVisuals (true, 0.0);
    CHECK (e.view().getShownCurve() == e.processor.getShapeCurve());
}
