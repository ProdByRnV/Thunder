#pragma once

#include "ModuleDisplays.h"

#include "plugin/ui/Keyboard.h"

#include "core/params/ShapeCurve.h"

#include <functional>
#include <vector>

namespace thunder::ui
{

// Shape's drawing (UI.md §11.8, PRD FR-SHAPE-005): the drawn shape over one
// cycle, full level at the top, to draw on. The line is the drawing; the fill
// under it is the level Shape applies, with Depth and Smooth.
//
// - Click an empty spot: a new point, which the same drag moves.
// - Drag a point, or the small ring in the middle of a line to bend it.
//   Points snap to sixteenths of the cycle; Shift places them freely.
// - Double-click a point to remove it, a ring to straighten its line.
// - Right-click: remove or straighten, start from a built-in shape, undo.
//
// From the keyboard (PRD UI-A11Y-003): ← and → step through the points and the
// lines between them; ↑ and ↓ raise or lower the point (a sixteenth of full
// level) or bend the line; Ctrl (⌘) with ← or → moves the point along the
// cycle by a sixteenth; Shift makes any step a quarter as big. Insert or +
// adds a point in the middle of the line (or after the point), Delete removes
// the point, Ctrl (⌘) Z undoes, Shift F10 opens the menu.
class ShapeDrawView final
    : public ModuleDisplay
    , public HasContextMenu
{
public:
    // Shift F10: the right-click menu for the point or line the keyboard is on.
    void showContextMenu() override;
    ShapeDrawView (const VisualModel& visuals, juce::AudioProcessorValueTreeState& apvts);

    // Where the curve is kept. `onDrawn` comes once after each drag or command
    // that changed it.
    std::function<params::ShapeCurve()> getCurve;
    std::function<void (const params::ShapeCurve&)> setCurve;
    std::function<void()> onDrawn;

    // [MSG] Takes the curve from where it is kept (it was loaded or changed elsewhere).
    void curveChanged();
    const params::ShapeCurve& getShownCurve() const noexcept { return curve; }

    static constexpr int kSnapSteps = 16;
    static constexpr int kMaxUndo = 50;

    // What is under the pointer.
    enum class Part
    {
        nothing,
        point,
        line // the ring in the middle of the line from point `index` on
    };
    struct Hit
    {
        Part part = Part::nothing;
        int index = -1;
    };
    Hit hitTestAt (juce::Point<float> position) const noexcept;
    juce::Point<float> getPointPosition (int index) const noexcept;
    juce::Point<float> getRingPosition (int line) const noexcept;

    // [MSG] What the mouse does.
    void press (juce::Point<float> position, bool snap);
    void dragTo (juce::Point<float> position, bool snap);
    void release();
    void doubleClick (juce::Point<float> position);

    // [MSG] The right-click menu's commands.
    void removePoint (int index);
    void straighten (int line);
    void startFrom (params::ShapeType shape);
    void startOver(); // the curve new instances have
    bool canUndo() const noexcept { return !history.empty(); }
    void undo();
    juce::PopupMenu buildMenu (Hit hit);

    // What the keyboard is on: a point or a line.
    Hit getKeyboardTarget() const noexcept { return keyed; }
    bool keyPressed (const juce::KeyPress& key) override;

private:
    void paintContent (juce::Graphics& g, juce::Rectangle<float> area) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }
    void stepTarget (int direction); // to the next point or line with a ring

    juce::Rectangle<float> plotArea() const noexcept;
    bool hasRing (int line) const noexcept;
    void show (const params::ShapeCurve& newCurve);   // and hand it over
    void change (const params::ShapeCurve& newCurve); // a whole step: undo, hand over, tell
    void remember (const params::ShapeCurve& before);

    params::ShapeCurve curve;
    Hit held, hovered;
    Hit keyed{Part::point, 0};
    juce::Point<float> grab; // from the pointer to what it holds
    params::ShapeCurve beforeDrag;
    bool justAdded = false; // the last press made a point: a double click there doesn't remove it
    std::vector<params::ShapeCurve> history;
};

} // namespace thunder::ui
