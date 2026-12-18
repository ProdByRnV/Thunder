// Keyboard navigation (PRD UI-A11Y-003, UI.md §7.4, §14): Tab reaches every
// control in reading order, and each one works from the keyboard.
//
// Tests run without a window, where JUCE gives no component the keyboard
// focus; so they check the order Tab follows and call the key handlers
// directly.

#include "support/TestSettings.h"

#include "core/params/ParamDefs.h"
#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/ui/Keyboard.h"
#include "plugin/ui/ParamUi.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>

using namespace thunder;
using Catch::Matchers::WithinAbs;
using params::ParamId;

namespace
{
constexpr int kTonePanel = 5;
constexpr int kWidthPanel = 6;
constexpr int kShapePanel = 7;

struct TempFolder
{
    juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ThunderKeyboardTests-" + juce::Uuid().toString());

    TempFolder() { folder.createDirectory(); }
    ~TempFolder() { folder.deleteRecursively(); }
};

struct Fixture
{
    TempFolder temp;
    ThunderProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> owner;
    ThunderEditor* editor = nullptr;

    Fixture()
    {
        const auto settings = temp.folder.getChildFile ("settings.xml");
        test::chooseMotion (settings);
        processor.setSettingsFile (settings);
        processor.getPresetManager().setUserFolder (temp.folder.getChildFile ("Presets"));
        processor.prepareToPlay (48000.0, 512);
        owner.reset (processor.createEditorAndMakeActive());
        editor = dynamic_cast<ThunderEditor*> (owner.get());
        REQUIRE (editor != nullptr);
    }

    ~Fixture()
    {
        processor.editorBeingDeleted (owner.get());
        owner.reset();
    }

    float value (ParamId id)
    {
        auto& p = ui::parameter (processor.getValueTreeState(), id);
        return p.convertFrom0to1 (p.getValue());
    }

    void set (ParamId id, float v)
    {
        auto& p = ui::parameter (processor.getValueTreeState(), id);
        p.setValueNotifyingHost (p.convertTo0to1 (v));
    }

    // The order Tab goes through the editor.
    std::vector<juce::Component*> tabOrder() const { return juce::KeyboardFocusTraverser().getAllComponents (editor); }
};

bool contains (const std::vector<juce::Component*>& list, const juce::Component* c)
{
    return std::find (list.begin(), list.end(), c) != list.end();
}

// Every visible, enabled button, slider, dropdown and text box under `c`.
void collectControls (juce::Component& c, std::vector<juce::Component*>& out)
{
    for (auto* child : c.getChildren())
    {
        if (!child->isVisible() || !child->isEnabled())
            continue;
        if (dynamic_cast<juce::Button*> (child) != nullptr || dynamic_cast<juce::Slider*> (child) != nullptr ||
            dynamic_cast<juce::ComboBox*> (child) != nullptr || dynamic_cast<juce::TextEditor*> (child) != nullptr)
            out.push_back (child);
        collectControls (*child, out);
    }
}

juce::String nameOf (const juce::Component* c)
{
    return c->getTitle().isNotEmpty() ? c->getTitle() : c->getName();
}

// Which region a component is in, in reading order (UI.md §14).
int regionOf (ThunderEditor& e, const juce::Component* c)
{
    const std::array<juce::Component*, 7> regions{&e.getTopBar(),
                                                  &e.getVisualiser(),
                                                  &e.getPerformPanel(),
                                                  &e.getChain(),
                                                  &e.getModulePanel (e.getSelectedModule()),
                                                  &e.getOutputPanel(),
                                                  &e.getCaptureWidget()};
    for (std::size_t i = 0; i < regions.size(); ++i)
        if (regions[i]->isParentOf (c))
            return static_cast<int> (i);
    return -1;
}

juce::KeyPress press (int code, juce::ModifierKeys mods = {})
{
    return juce::KeyPress (code, mods, 0);
}

const juce::ModifierKeys kShift{juce::ModifierKeys::shiftModifier};
const juce::ModifierKeys kCommand{juce::ModifierKeys::commandModifier};
} // namespace

TEST_CASE ("Tab reaches every control, region by region in reading order", "[unit][ui][keyboard]")
{
    Fixture f;
    for (int m = 0; m < f.editor->getNumModules(); ++m)
    {
        f.editor->selectModule (m);
        INFO ("module " << m);
        const auto order = f.tabOrder();

        // Top bar → visualiser → Perform → chain → module → output → capture.
        int region = 0;
        for (auto* c : order)
        {
            INFO (nameOf (c));
            const auto r = regionOf (*f.editor, c);
            REQUIRE (r >= 0);
            CHECK (r >= region);
            region = std::max (region, r);
        }

        std::vector<juce::Component*> controls;
        collectControls (*f.editor, controls);
        CHECK (controls.size() > 30);
        for (auto* c : controls)
        {
            INFO (nameOf (c));
            CHECK (contains (order, c));
        }
    }
}

TEST_CASE ("Tab goes through Tone and Width in the order they read", "[unit][ui][keyboard]")
{
    Fixture f;
    const auto inModule = [&f]
    {
        juce::StringArray names;
        auto& panel = f.editor->getModulePanel (f.editor->getSelectedModule());
        for (auto* c : f.tabOrder())
            if (panel.isParentOf (c) && !nameOf (c).startsWith ("Lock") && !nameOf (c).startsWith ("Reset") &&
                !nameOf (c).endsWith (" On"))
                names.add (nameOf (c));
        return names.joinIntoString (", ");
    };

    f.editor->selectModule (kTonePanel);
    CHECK (inModule() == "High-pass, 12, 24, Mid freq, Mid gain, Low-pass, 12, 24, High-pass cutoff, Mid band, "
                         "Low-pass cutoff, Open in Spectrum");

    f.editor->selectModule (kWidthPanel);
    f.set (ParamId::autopanOn, 1.0f);
    CHECK (inModule() == "Width, Autopan, Autopan Rate, Depth");
}

TEST_CASE ("The filter curve's handles move from the keyboard", "[unit][ui][keyboard][tone]")
{
    Fixture f;
    f.editor->showSpectrum();
    auto& spectrum = f.editor->getVisualiser().getSpectrum();
    CHECK (contains (f.tabOrder(), &spectrum.getHighPassHandle()));
    CHECK (contains (f.tabOrder(), &spectrum.getMidHandle()));

    // A cutoff: → and ↑ up, ← and ↓ down, Shift finer.
    auto& hp = spectrum.getHighPassHandle();
    const auto before = f.value (ParamId::hpFreq);
    CHECK (hp.keyPressed (press (juce::KeyPress::rightKey)));
    const auto step = f.value (ParamId::hpFreq) / before;
    CHECK (step > 1.03f);
    CHECK (hp.keyPressed (press (juce::KeyPress::downKey)));
    CHECK_THAT (f.value (ParamId::hpFreq), WithinAbs (before, 0.5));
    CHECK (hp.keyPressed (press (juce::KeyPress::upKey, kShift)));
    CHECK (f.value (ParamId::hpFreq) / before < (step - 1.0f) / 3.0f + 1.0f);
    CHECK_FALSE (hp.keyPressed (press (juce::KeyPress::returnKey)));

    // The mid band: sideways its frequency, up and down its gain.
    auto& mid = spectrum.getMidHandle();
    CHECK (mid.keyPressed (press (juce::KeyPress::upKey)));
    CHECK (mid.keyPressed (press (juce::KeyPress::upKey)));
    CHECK_THAT (f.value (ParamId::toneMidGain), WithinAbs (1.0, 1e-3));
    CHECK (mid.keyPressed (press (juce::KeyPress::downKey, kShift)));
    CHECK_THAT (f.value (ParamId::toneMidGain), WithinAbs (0.9, 1e-3));
    CHECK (mid.keyPressed (press (juce::KeyPress::leftKey)));
    CHECK (f.value (ParamId::toneMidFreq) < 1000.0f);
    CHECK_THAT (f.value (ParamId::toneMidGain), WithinAbs (0.9, 1e-3));
}

TEST_CASE ("The drawn shape can be drawn from the keyboard", "[unit][ui][keyboard][shape]")
{
    Fixture f;
    f.editor->selectModule (kShapePanel);
    f.set (ParamId::shapeCustom, 1.0f);
    auto& view = dynamic_cast<ui::ShapePanel&> (f.editor->getModulePanel (kShapePanel)).getDrawing();
    REQUIRE (view.isVisible());
    CHECK (contains (f.tabOrder(), &view));
    using Part = ui::ShapeDrawView::Part;

    // New instances: (0, 0) bent, (0.5, 1), (1, 1). The keyboard starts on the first point.
    const auto curve = [&view] { return view.getShownCurve(); };
    CHECK (view.getKeyboardTarget().part == Part::point);
    CHECK (view.getKeyboardTarget().index == 0);

    // → to the bent line, → to the middle point; ↓ lowers it a sixteenth.
    CHECK (view.keyPressed (press (juce::KeyPress::rightKey)));
    CHECK (view.getKeyboardTarget().part == Part::line);
    CHECK (view.keyPressed (press (juce::KeyPress::rightKey)));
    CHECK (view.getKeyboardTarget().part == Part::point);
    CHECK (view.getKeyboardTarget().index == 1);
    CHECK (view.keyPressed (press (juce::KeyPress::downKey)));
    CHECK_THAT (curve().points[1].level, WithinAbs (15.0 / 16.0, 1e-3));

    // Ctrl (⌘) → moves it along the cycle; Shift makes it finer.
    CHECK (view.keyPressed (press (juce::KeyPress::rightKey, kCommand)));
    CHECK_THAT (curve().points[1].at, WithinAbs (0.5625, 1e-3));
    CHECK (view.keyPressed (press (juce::KeyPress::leftKey, kCommand.withFlags (juce::ModifierKeys::shiftModifier))));
    CHECK_THAT (curve().points[1].at, WithinAbs (0.5625 - 1.0 / 64.0, 1e-3));

    // Insert adds a point after it, on the line; Delete removes it again.
    CHECK (view.keyPressed (press (juce::KeyPress::insertKey)));
    CHECK (curve().count == 4);
    CHECK (view.getKeyboardTarget().index == 2);
    CHECK (view.keyPressed (press (juce::KeyPress::deleteKey)));
    CHECK (curve().count == 3);
    CHECK (view.getKeyboardTarget().index == 1);

    // Keys it doesn't use go on to the editor; the ends stay.
    CHECK_FALSE (view.keyPressed (press (juce::KeyPress::homeKey)));
    for (int i = 0; i < 4; ++i)
        view.keyPressed (press (juce::KeyPress::leftKey));
    CHECK (view.getKeyboardTarget().index == 0);
    CHECK (view.keyPressed (press (juce::KeyPress::deleteKey)));
    CHECK (curve().count == 3);

    // ↑ on a line bends it; Delete straightens it.
    view.keyPressed (press (juce::KeyPress::rightKey));
    REQUIRE (view.getKeyboardTarget().part == Part::line);
    const auto bent = std::min (1.0f, curve().points[0].bend + 0.2f);
    CHECK (view.keyPressed (press (juce::KeyPress::upKey)));
    CHECK_THAT (curve().points[0].bend, WithinAbs (bent, 1e-3));
    CHECK (view.keyPressed (press (juce::KeyPress::deleteKey)));
    CHECK_THAT (curve().points[0].bend, WithinAbs (0.0, 1e-6));

    // Every step is one undo; Ctrl (⌘) Z steps back.
    CHECK (view.keyPressed (press ('z', kCommand)));
    CHECK_THAT (curve().points[0].bend, WithinAbs (bent, 1e-3));

    // The project has the drawn shape.
    CHECK (f.processor.getShapeCurve() == curve());
}

TEST_CASE ("Panels over the editor keep Tab inside; Shift F10 opens the focused control's menu",
           "[unit][ui][keyboard]")
{
    Fixture f;
    f.editor->openSettings();
    auto* settings = f.editor->getSettingsPanel();
    REQUIRE (settings != nullptr);
    CHECK (settings->isKeyboardFocusContainer());
    CHECK (ui::tabTargetIn (*settings, false) == &settings->getScaleBox());
    CHECK (ui::tabTargetIn (*settings, true) != nullptr);
    settings->close();

    f.editor->openAbout();
    REQUIRE (f.editor->getAboutPanel() != nullptr);
    CHECK (f.editor->getAboutPanel()->isKeyboardFocusContainer());
    f.editor->getAboutPanel()->close();

    f.editor->openPresetBrowser();
    REQUIRE (f.editor->getPresetBrowser() != nullptr);
    CHECK (f.editor->getPresetBrowser()->isKeyboardFocusContainer());

    // Shift F10, and only that, is the menu key.
    CHECK (ui::isContextMenuKey (press (juce::KeyPress::F10Key, kShift)));
    CHECK_FALSE (ui::isContextMenuKey (press (juce::KeyPress::F10Key)));
    CHECK_FALSE (
        ui::isContextMenuKey (press (juce::KeyPress::F10Key, kShift.withFlags (juce::ModifierKeys::commandModifier))));

    // The menu belongs to the focused control or the nearest one around it.
    struct WithMenu final
        : juce::Component
        , ui::HasContextMenu
    {
        int shown = 0;
        void showContextMenu() override { ++shown; }
    } outer;
    juce::Component inner, alone;
    outer.addAndMakeVisible (inner);
    CHECK (ui::showContextMenuFor (&inner));
    CHECK (outer.shown == 1);
    CHECK_FALSE (ui::showContextMenuFor (&alone));
    CHECK_FALSE (ui::showContextMenuFor (nullptr));

    CHECK (dynamic_cast<ui::HasContextMenu*> (&f.editor->getVisualiser()) != nullptr);
}

TEST_CASE ("A control the keyboard reaches shows its tooltip", "[unit][ui][keyboard]")
{
    Fixture f;
    auto& tip = f.editor->getFocusTip();
    auto& content = f.editor->getContent();
    CHECK_FALSE (tip.isVisible());

    // A knob's dial shows the knob's tooltip, under it.
    f.editor->selectModule (kTonePanel);
    auto& panel = f.editor->getModulePanel (kTonePanel);
    juce::Component* dial = nullptr;
    for (auto* c : f.tabOrder())
        if (panel.isParentOf (c) && nameOf (c) == "Mid gain")
            dial = c;
    REQUIRE (dial != nullptr);
    f.editor->showFocusTip (*dial);
    CHECK (tip.isVisible());
    CHECK (tip.getText().contains ("mid frequency"));
    CHECK (content.getLocalBounds().contains (tip.getBounds()));
    CHECK (tip.getY() >= content.getLocalArea (dial, dial->getLocalBounds()).getBottom());

    // Near the bottom it goes above.
    juce::Component* low = nullptr;
    for (auto* c : f.tabOrder())
        if (f.editor->getCaptureWidget().isParentOf (c) && ui::tooltipFor (c, content).isNotEmpty())
            low = c;
    REQUIRE (low != nullptr);
    f.editor->showFocusTip (*low);
    CHECK (tip.isVisible());
    CHECK (tip.getBottom() <= content.getLocalArea (low, low->getLocalBounds()).getY());

    // A control without a tooltip shows none.
    juce::Component plain;
    content.addAndMakeVisible (plain);
    f.editor->showFocusTip (plain);
    CHECK_FALSE (tip.isVisible());
    content.removeChildComponent (&plain);

    // With tooltips off in Settings, none at all.
    f.editor->openSettings();
    f.editor->getSettingsPanel()->setShowTooltips (false);
    f.editor->showFocusTip (*dial);
    CHECK_FALSE (tip.isVisible());
}
