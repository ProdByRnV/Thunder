#include "ShapeDrawView.h"

#include "core/dsp/shape/ShapeModule.h"
#include "plugin/ui/Motion.h"
#include "plugin/ui/theme/ThunderPaint.h"
#include "plugin/ui/theme/ThunderTheme.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace thunder::ui
{

using namespace theme;
using params::ParamId;
using params::ShapeCurve;

namespace
{
const ShapeCurve::Point& pointOf (const ShapeCurve& curve, int index) noexcept
{
    return curve.points[static_cast<std::size_t> (index)];
}

juce::Rectangle<float> circle (juce::Point<float> centre, float diameter) noexcept
{
    return juce::Rectangle<float> (diameter, diameter).withCentre (centre);
}
} // namespace

ShapeDrawView::ShapeDrawView (const VisualModel& v, juce::AudioProcessorValueTreeState& state)
    : ModuleDisplay (v, state)
{
    setInterceptsMouseClicks (true, false);
    setMouseClickGrabsKeyboardFocus (false);
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::CrosshairCursor);
    setTitle ("Shape drawing");
    setDescription ("Your own shape: the level over one cycle, drawn with points and bent lines.");
    setTooltip ("Your own shape over one cycle, full level at the top. Click to add a point, drag to move it, "
                "double-click to remove it. Drag a line's ring to bend it. Hold Shift to place points freely. "
                "Right-click for more.");
}

void ShapeDrawView::curveChanged()
{
    if (held.part != Part::nothing || getCurve == nullptr)
        return; // the hand on it wins; release() hands the result over

    const auto latest = getCurve();
    if (latest == curve)
        return;

    // Another sound: steps back through the drawing before it make no sense.
    curve = latest;
    history.clear();
    hovered = {};
    keyed = {Part::point, 0};
    repaint();
}

// ---- Geometry

juce::Rectangle<float> ShapeDrawView::plotArea() const noexcept
{
    return getLocalBounds().toFloat().reduced (size::shapePoint);
}

juce::Point<float> ShapeDrawView::getPointPosition (int index) const noexcept
{
    const auto area = plotArea();
    const auto& p = pointOf (curve, index);
    return {area.getX() + area.getWidth() * p.at, area.getBottom() - area.getHeight() * p.level};
}

juce::Point<float> ShapeDrawView::getRingPosition (int line) const noexcept
{
    const auto a = getPointPosition (line), b = getPointPosition (line + 1);
    const auto way = static_cast<float> (ShapeCurve::bent (static_cast<double> (pointOf (curve, line).bend), 0.5));
    return {0.5f * (a.x + b.x), a.y + (b.y - a.y) * way};
}

// A line gets a ring where there is room for it and something to bend.
bool ShapeDrawView::hasRing (int line) const noexcept
{
    const auto a = getPointPosition (line), b = getPointPosition (line + 1);
    return b.x - a.x >= 2.0f * size::shapePointHit && std::abs (b.y - a.y) >= size::shapePoint;
}

ShapeDrawView::Hit ShapeDrawView::hitTestAt (juce::Point<float> position) const noexcept
{
    Hit nearest;
    auto distance = size::shapePointHit;
    const auto consider = [&] (Part part, int index, juce::Point<float> where)
    {
        if (const auto d = where.getDistanceFrom (position); d < distance)
        {
            distance = d;
            nearest = {part, index};
        }
    };

    for (int i = 0; i < curve.count; ++i)
        consider (Part::point, i, getPointPosition (i));
    if (nearest.part == Part::nothing) // a point comes before a ring close to it
        for (int i = 0; i + 1 < curve.count; ++i)
            if (hasRing (i))
                consider (Part::line, i, getRingPosition (i));
    return nearest;
}

// ---- Drawing on it

void ShapeDrawView::show (const ShapeCurve& newCurve)
{
    curve = newCurve;
    const auto last = keyed.part == Part::point ? curve.count - 1 : curve.count - 2;
    if (keyed.index > last)
        keyed = {Part::point, curve.count - 1};
    if (setCurve)
        setCurve (curve);
    repaint();
}

void ShapeDrawView::remember (const ShapeCurve& before)
{
    if (static_cast<int> (history.size()) >= kMaxUndo)
        history.erase (history.begin());
    history.push_back (before);
}

void ShapeDrawView::change (const ShapeCurve& newCurve)
{
    held = {};
    if (newCurve == curve)
        return;
    remember (curve);
    show (newCurve);
    if (onDrawn)
        onDrawn();
}

void ShapeDrawView::press (juce::Point<float> position, bool snap)
{
    beforeDrag = curve;
    justAdded = false;
    held = hitTestAt (position);

    if (held.part == Part::nothing)
    {
        const auto area = plotArea();
        auto at = std::clamp ((position.x - area.getX()) / area.getWidth(), 0.0f, 1.0f);
        if (snap)
            at = std::round (at * kSnapSteps) / kSnapSteps;
        auto next = curve;
        const auto index = next.add (at, (area.getBottom() - position.y) / area.getHeight());
        if (index < 0)
            return; // as many points as there can be
        held = {Part::point, index};
        justAdded = true;
        grab = {};
        show (next);
        return;
    }

    grab = (held.part == Part::point ? getPointPosition (held.index) : getRingPosition (held.index)) - position;
    repaint();
}

void ShapeDrawView::dragTo (juce::Point<float> position, bool snap)
{
    if (held.part == Part::nothing)
        return;

    const auto area = plotArea();
    const auto target = position + grab;
    const auto level = std::clamp ((area.getBottom() - target.y) / area.getHeight(), 0.0f, 1.0f);

    auto next = curve;
    if (held.part == Part::point)
    {
        auto at = std::clamp ((target.x - area.getX()) / area.getWidth(), 0.0f, 1.0f);
        if (snap)
            at = std::round (at * kSnapSteps) / kSnapSteps;
        next.move (held.index, at, level);
    }
    else
    {
        next.bendThrough (held.index, level);
    }

    if (!(next == curve))
        show (next);
}

void ShapeDrawView::release()
{
    if (held.part == Part::nothing)
        return;

    held = {};
    if (!(curve == beforeDrag))
    {
        remember (beforeDrag);
        if (onDrawn)
            onDrawn();
    }
    curveChanged(); // anything that came while it was held
    repaint();
}

void ShapeDrawView::doubleClick (juce::Point<float> position)
{
    // Someone who double-clicks to add a point gets one: its first click made it.
    if (std::exchange (justAdded, false))
        return;

    const auto hit = hitTestAt (position);
    if (hit.part == Part::point)
        removePoint (hit.index);
    else if (hit.part == Part::line)
        straighten (hit.index);
}

void ShapeDrawView::removePoint (int index)
{
    auto next = curve;
    if (next.remove (index))
        change (next);
}

void ShapeDrawView::straighten (int line)
{
    auto next = curve;
    next.setBend (line, 0.0f);
    change (next);
}

void ShapeDrawView::startFrom (params::ShapeType shape)
{
    change (ShapeCurve::from (shape));
}

void ShapeDrawView::startOver()
{
    change (ShapeCurve{});
}

void ShapeDrawView::undo()
{
    if (history.empty())
        return;

    held = {};
    const auto before = history.back();
    history.pop_back();
    show (before);
    if (onDrawn)
        onDrawn();
}

juce::PopupMenu ShapeDrawView::buildMenu (Hit hit)
{
    // The menu outlives nothing it points at: the view may go while it is open.
    const juce::Component::SafePointer<ShapeDrawView> safe (this);

    juce::PopupMenu menu;
    if (hit.part == Part::point)
        menu.addItem ("Remove point", hit.index > 0 && hit.index < curve.count - 1, false,
                      [safe, hit]
                      {
                          if (safe != nullptr)
                              safe->removePoint (hit.index);
                      });
    if (hit.part == Part::line)
        menu.addItem ("Straighten line",
                      [safe, hit]
                      {
                          if (safe != nullptr)
                              safe->straighten (hit.index);
                      });
    if (hit.part != Part::nothing)
        menu.addSeparator();

    juce::PopupMenu shapes;
    for (std::size_t i = 0; i < params::kShapeTypeNames.size(); ++i)
    {
        const auto name = params::kShapeTypeNames[i];
        shapes.addItem (juce::String::fromUTF8 (name.data(), static_cast<int> (name.size())),
                        [safe, i]
                        {
                            if (safe != nullptr)
                                safe->startFrom (static_cast<params::ShapeType> (i));
                        });
    }
    menu.addSubMenu ("Start from", shapes);
    menu.addItem ("Undo", canUndo(), false,
                  [safe]
                  {
                      if (safe != nullptr)
                          safe->undo();
                  });
    return menu;
}

// ---- The keyboard

void ShapeDrawView::showContextMenu()
{
    buildMenu (keyed).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
}

void ShapeDrawView::stepTarget (int direction)
{
    // Point 0, its line (if it has a ring), point 1, …, the last point.
    std::vector<Hit> targets;
    for (int i = 0; i < curve.count; ++i)
    {
        targets.push_back ({Part::point, i});
        if (i + 1 < curve.count && hasRing (i))
            targets.push_back ({Part::line, i});
    }

    auto at = 0;
    for (std::size_t i = 0; i < targets.size(); ++i)
        if (targets[i].part == keyed.part && targets[i].index == keyed.index)
            at = static_cast<int> (i);
    keyed = targets[static_cast<std::size_t> (std::clamp (at + direction, 0, static_cast<int> (targets.size()) - 1))];
    repaint();
}

bool ShapeDrawView::keyPressed (const juce::KeyPress& key)
{
    if (held.part != Part::nothing)
        return false; // the mouse has it

    const auto mods = key.getModifiers();
    const auto code = key.getKeyCode();
    const auto fine = mods.isShiftDown();
    const auto sideways = code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey;
    const auto upDown = code == juce::KeyPress::upKey || code == juce::KeyPress::downKey;
    const auto sign = (code == juce::KeyPress::rightKey || code == juce::KeyPress::upKey) ? 1.0f : -1.0f;
    const auto adds = code == juce::KeyPress::insertKey || key.getTextCharacter() == '+' ||
                      key.getTextCharacter() == '=';
    const auto removes = code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey;

    if (key == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0))
    {
        undo();
        return true;
    }

    if (sideways && !mods.isCommandDown())
    {
        stepTarget (static_cast<int> (sign));
        return true;
    }

    const auto i = static_cast<std::size_t> (keyed.index);
    auto next = curve;
    auto nextTarget = keyed;
    if (keyed.part == Part::point)
    {
        const auto& p = curve.points[i];
        if (upDown)
            next.move (keyed.index, p.at, std::clamp (p.level + sign * (fine ? 1.0f / 64.0f : 1.0f / 16.0f), 0.0f, 1.0f));
        else if (sideways) // with Ctrl (⌘)
            next.move (keyed.index, p.at + sign * (fine ? 1.0f / 64.0f : 1.0f / static_cast<float> (kSnapSteps)),
                       p.level);
        else if (removes)
        {
            if (!next.remove (keyed.index))
                return true; // the ends stay
            nextTarget = {Part::point, keyed.index - 1};
        }
        else if (adds)
        {
            const auto from = keyed.index + 1 < curve.count ? keyed.index : keyed.index - 1;
            const auto at = (curve.points[static_cast<std::size_t> (from)].at +
                             curve.points[static_cast<std::size_t> (from + 1)].at) * 0.5f;
            const auto added = next.add (at, curve.levelAt (at));
            if (added < 0)
                return true; // as many points as there can be
            nextTarget = {Part::point, added};
        }
        else
            return false;
    }
    else
    {
        const auto& p = curve.points[i];
        if (upDown)
            next.setBend (keyed.index, std::clamp (p.bend + sign * (fine ? 0.05f : 0.2f), -1.0f, 1.0f));
        else if (removes)
            next.setBend (keyed.index, 0.0f);
        else if (adds)
        {
            const auto at = (p.at + curve.points[i + 1].at) * 0.5f;
            const auto added = next.add (at, curve.levelAt (at));
            if (added < 0)
                return true;
            nextTarget = {Part::point, added};
        }
        else
            return false;
    }

    keyed = nextTarget;
    change (next);
    repaint();
    return true;
}

// ---- The mouse

void ShapeDrawView::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        buildMenu (hitTestAt (e.position))
            .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        return;
    }

    // The second press of a double click must not forget what the first one did.
    const auto added = justAdded && e.getNumberOfClicks() > 1;
    press (e.position, !e.mods.isShiftDown());
    justAdded = justAdded || added;
}

void ShapeDrawView::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mouseWasDraggedSinceMouseDown())
        dragTo (e.position, !e.mods.isShiftDown());
}

void ShapeDrawView::mouseUp (const juce::MouseEvent&)
{
    release();
}

void ShapeDrawView::mouseMove (const juce::MouseEvent& e)
{
    const auto hit = hitTestAt (e.position);
    if (hit.part == hovered.part && hit.index == hovered.index)
        return;

    hovered = hit;
    setMouseCursor (hit.part == Part::point  ? juce::MouseCursor::DraggingHandCursor
                    : hit.part == Part::line ? juce::MouseCursor::UpDownResizeCursor
                                             : juce::MouseCursor::CrosshairCursor);
    repaint();
}

void ShapeDrawView::mouseExit (const juce::MouseEvent&)
{
    hovered = {};
    repaint();
}

void ShapeDrawView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (!e.mods.isPopupMenu())
        doubleClick (e.position);
}

// ---- Painting

void ShapeDrawView::paintContent (juce::Graphics& g, juce::Rectangle<float> frame)
{
    const auto area = plotArea();

    // Sixteenths (where points snap) and quarters of the cycle, half level.
    for (int s = 0; s <= kSnapSteps; ++s)
    {
        g.setColour (s % 4 == 0 ? colour::gridBar : colour::gridBeat);
        const auto x = area.getX() + area.getWidth() * static_cast<float> (s) / kSnapSteps;
        g.fillRect (juce::Rectangle<float> (x - border::width * 0.5f, frame.getY(), border::width, frame.getHeight()));
    }
    g.setColour (colour::gridBeat);
    g.fillRect (juce::Rectangle<float> (frame.getX(), area.getCentreY(), frame.getWidth(), border::width));

    // The level Shape applies, as the module works it out.
    dsp::DrawnShape drawn;
    drawn.set (curve);
    const auto depth = std::clamp (value (ParamId::shapeDepth) / 100.0f, 0.0f, 1.0f);
    const auto smooth = std::clamp (value (ParamId::shapeSmooth) / 100.0f, 0.0f, 1.0f);
    const auto width = std::max (0.004, 0.5 * static_cast<double> (smooth));
    const auto yFor = [&area] (float level) { return area.getBottom() - area.getHeight() * level; };

    juce::Path fill;
    fill.startNewSubPath (area.getBottomLeft());
    const auto steps = std::max (2, static_cast<int> (area.getWidth()) / 2);
    for (int i = 0; i <= steps; ++i)
    {
        const auto share = static_cast<float> (i) / static_cast<float> (steps);
        const auto level = drawn.smoothedAt (static_cast<double> (share), width);
        fill.lineTo (area.getX() + area.getWidth() * share, yFor (1.0f - depth * (1.0f - level)));
    }
    fill.lineTo (area.getBottomRight());
    fill.closeSubPath();
    g.setColour (colour::accentPrimary.withAlpha (0.12f));
    g.fillPath (fill);

    // The drawing itself.
    juce::Path line;
    line.startNewSubPath (getPointPosition (0));
    for (int i = 0; i + 1 < curve.count; ++i)
    {
        const auto a = getPointPosition (i), b = getPointPosition (i + 1);
        const auto bend = static_cast<double> (pointOf (curve, i).bend);
        if (!juce::exactlyEqual (bend, 0.0))
        {
            const auto parts = std::max (2, static_cast<int> ((b.x - a.x) / 2.0f));
            for (int k = 1; k < parts; ++k)
            {
                const auto t = static_cast<float> (k) / static_cast<float> (parts);
                const auto way = static_cast<float> (ShapeCurve::bent (bend, static_cast<double> (t)));
                line.lineTo (a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * way);
            }
        }
        line.lineTo (b);
    }
    g.setColour (colour::accentPrimary);
    g.strokePath (line, juce::PathStrokeType (size::displayStroke, juce::PathStrokeType::curved));

    // Rings, then points, the one under the pointer or held brighter (or,
    // with the keyboard, the one it is on).
    const auto keyboard = hasKeyboardFocus (false) && hovered.part == Part::nothing ? keyed : Hit{};
    const auto active = held.part != Part::nothing ? held : hovered.part != Part::nothing ? hovered : keyboard;
    if (hasKeyboardFocus (false))
        paint::drawFocusRing (g, frame.reduced (border::focusOffset + border::width), radius::sm);
    for (int i = 0; i + 1 < curve.count; ++i)
    {
        if (!hasRing (i))
            continue;
        const auto isActive = active.part == Part::line && active.index == i;
        const auto ring = circle (getRingPosition (i), size::shapeRing);
        g.setColour (colour::bgDeep);
        g.fillEllipse (ring);
        g.setColour (isActive ? colour::accentHot : colour::accentPrimary.withAlpha (0.7f));
        g.drawEllipse (ring.reduced (border::width * 0.5f), border::width);
    }
    for (int i = 0; i < curve.count; ++i)
    {
        const auto isActive = active.part == Part::point && active.index == i;
        g.setColour (isActive ? colour::accentHot : colour::accentPrimary);
        g.fillEllipse (circle (getPointPosition (i), size::shapePoint));
    }

    // The playhead, as in ShapeView.
    if (value (ParamId::shapeOn) >= 0.5f && !reduceMotion::isOn())
    {
        const auto& activity = visuals.getActivity();
        const auto x = area.getX() + area.getWidth() * std::clamp (activity.shapePhase, 0.0f, 1.0f);
        g.setColour (colour::accentHot.withAlpha (0.6f));
        g.fillRect (juce::Rectangle<float> (x - border::width * 0.5f, frame.getY(), border::width, frame.getHeight()));
        g.setColour (colour::accentHot);
        g.fillEllipse (circle ({x, yFor (std::clamp (activity.shapeGain, 0.0f, 1.0f))}, size::displayDotMax));
    }
}

} // namespace thunder::ui
