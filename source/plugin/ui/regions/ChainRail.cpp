#include "ChainRail.h"

#include "plugin/params/ParameterLayout.h"
#include "plugin/ui/ParamHelp.h"
#include "plugin/ui/theme/ThunderFonts.h"
#include "plugin/ui/theme/ThunderPaint.h"
#include "plugin/ui/theme/ThunderTheme.h"

#include <algorithm>
#include <limits>

namespace thunder::ui
{

using namespace theme;

// C-CHAINNODE (UI.md §9.3): a pill with the module's name and an on/off dot.
// The selected node is outlined in the accent with a soft glow and a notch
// pointing down at the module panel. Screen readers see a button ("Pitch
// module") that shows the module, and a switch ("Pitch on").
class ChainRail::Node final : public juce::Component
{
public:
    Node (ChainRail& o, int i, juce::AudioProcessorValueTreeState& state, const Module& module)
        : owner (o)
        , index (i)
        , name (module.name)
        , inChain (module.inChain)
        , dot (state, module.onParam)
    {
        setTitle (module.name + " module");
        setDescription ("Shows the " + module.name + " controls");
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (false);
        tooltip.setTooltip (baseTooltip());
        dot.button.setTitle (module.name + " on");
        dot.button.setDescription (help::describe (module.onParam));
        dot.button.setTooltip ("Switch " + module.name + " on or off");
        addAndMakeVisible (tooltip);
        addAndMakeVisible (dot.button);
        watcher = std::make_unique<ParameterWatcher> (state, module.onParam,
                                                      [this] (float v)
                                                      {
                                                          on = v >= 0.5f;
                                                          repaint();
                                                          owner.repaint(); // the lit wire
                                                      });
    }

    void paint (juce::Graphics& g) override
    {
        const auto isSelected = owner.selected == index;
        const auto bounds = pill();
        const auto r = bounds.getHeight() * 0.5f;

        if (isSelected)
        {
            juce::Path outline;
            outline.addRoundedRectangle (bounds, r);
            selectedGlow.draw (g, outline, colour::glowPrimary, glow::subtle, glow::subtle.opacity);
        }

        g.setColour (on || isSelected ? colour::bgRaised : colour::bgPanel);
        g.fillRoundedRectangle (bounds, r);
        g.setColour (isSelected ? colour::accentPrimary : (on ? colour::borderStrong : colour::borderSubtle));
        g.drawRoundedRectangle (bounds, r, border::width);

        if (isSelected)
        {
            // The notch under the node, pointing at the module panel.
            const auto n = size::chainNotch;
            juce::Path notch;
            notch.addTriangle (bounds.getCentreX() - n, bounds.getBottom() + border::width, bounds.getCentreX() + n,
                               bounds.getBottom() + border::width, bounds.getCentreX(),
                               bounds.getBottom() + border::width + n);
            g.setColour (colour::accentPrimary);
            g.fillPath (notch);
        }

        if (hasKeyboardFocus (false))
            paint::drawFocusRing (g, bounds, r);

        g.setColour (on || isSelected ? colour::textPrimary : colour::textSecondary);
        g.setFont (fonts::ui (type::label, fonts::Weight::semiBold).withExtraKerningFactor (type::labelTracking));
        g.drawText (name.toUpperCase(), bounds.toNearestInt().withTrimmedLeft (size::chainDot + space::s3),
                    juce::Justification::centred);

        // The dot: filled = on, hollow = off (not colour alone; UI.md §14).
        const auto d = static_cast<float> (size::chainDot);
        const auto dotArea = juce::Rectangle<float> (d, d).withCentre (dot.button.getBounds().toFloat().getCentre());
        if (on)
        {
            g.setColour (colour::accentPrimary);
            g.fillEllipse (dotArea);
        }
        else
        {
            g.setColour (colour::textSecondary);
            g.drawEllipse (dotArea.reduced (border::width * 0.5f), border::width);
        }
    }

    void resized() override
    {
        const auto bounds = pill().toNearestInt();
        tooltip.setBounds (bounds);
        dot.button.setBounds (bounds.withWidth (size::chainDot + space::s4));
    }

    juce::String baseTooltip() const
    {
        return name + ": click to show its controls; the dot switches it on or off" +
               (inChain ? juce::String (". Drag it to move it in the chain.") : juce::String ("."));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = false;
        if (e.mods.isPopupMenu())
        {
            owner.setSelected (index);
            owner.showContextMenu();
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        // One of the seven: it follows the pointer along the rail.
        if (!inChain || e.mods.isPopupMenu() || (!dragging && e.getDistanceFromDragStart() <= size::dragThreshold))
            return;
        if (!dragging)
        {
            dragging = true;
            startX = getX();
            toFront (false);
        }
        const auto x = std::clamp (startX + e.getDistanceFromDragStartX(), 0, owner.getWidth() - getWidth());
        setTopLeftPosition (x, getY());
        owner.repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragging)
        {
            dragging = false;
            owner.dropModule (index, static_cast<float> (getBounds().getCentreX()));
            return;
        }
        if (e.mouseWasClicked() && !e.mods.isPopupMenu())
            owner.clickNode (index);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        const auto code = key.getKeyCode();
        if (code == juce::KeyPress::returnKey)
        {
            owner.clickNode (index);
            return true;
        }
        if (code == juce::KeyPress::spaceKey)
        {
            toggle(); // UI.md §7.4
            return true;
        }
        if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
        {
            const auto step = code == juce::KeyPress::rightKey ? 1 : -1;
            if (key.getModifiers().isCommandDown())
                owner.moveModule (index, step);
            else
                owner.focusNeighbour (index, step);
            return true;
        }
        return false;
    }

    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

    void toggle() { dot.button.setToggleState (!dot.button.getToggleState(), juce::sendNotificationSync); }

    // The node's pill: the component leaves room around it for the glow and notch.
    juce::Rectangle<float> pill() const
    {
        return getLocalBounds()
            .toFloat()
            .withSizeKeepingCentre (static_cast<float> (size::chainNodeWidth),
                                    static_cast<float> (size::chainNodeHeight))
            .reduced (border::width * 0.5f);
    }

private:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (
            *this, juce::AccessibilityRole::button,
            juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press,
                                                    [this] { owner.clickNode (index); }));
    }

    // The dot's button: invisible, the node draws it.
    struct Dot
    {
        Dot (juce::AudioProcessorValueTreeState& state, params::ParamId id)
            : attachment (state, paramIdString (id), button)
        {
            button.setClickingTogglesState (true);
            button.setAlpha (0.0f);
            button.setMouseClickGrabsKeyboardFocus (false);
        }

        juce::ToggleButton button;
        juce::AudioProcessorValueTreeState::ButtonAttachment attachment;
    };

    // Gives the whole node a tooltip without stealing its clicks.
    struct TooltipArea final
        : public juce::Component
        , public juce::SettableTooltipClient
    {
        TooltipArea()
        {
            setInterceptsMouseClicks (false, false);
            setAccessible (false);
        }
    };

    ChainRail& owner;
    int index;
    juce::String name;
    std::optional<params::ChainModule> inChain;
    bool dragging = false;
    int startX = 0;
    TooltipArea tooltip;
    Dot dot;
    bool on = true;
    paint::GlowCache selectedGlow;
    std::unique_ptr<ParameterWatcher> watcher;

    friend class ChainRail;
};

ChainRail::ChainRail (juce::AudioProcessorValueTreeState& state, std::vector<Module> modules)
    : apvts (state)
{
    setTitle ("Module chain");
    setFocusContainerType (juce::Component::FocusContainerType::focusContainer);
    for (std::size_t i = 0; i < modules.size(); ++i)
    {
        nodes.push_back (std::make_unique<Node> (*this, static_cast<int> (i), state, modules[i]));
        addAndMakeVisible (*nodes.back());
    }

    // The order follows the host's slots, whoever changes them (a drag, a
    // preset, Morph, undo).
    for (const auto slot : params::kChainSlots)
        slotWatchers.push_back (
            std::make_unique<ParameterWatcher> (state, slot, [this] (float) { orderChanged(); }));
    orderChanged();
}

ChainRail::~ChainRail() = default;

void ChainRail::orderChanged()
{
    auto slots = params::ParamSnapshot::defaults();
    for (const auto slot : params::kChainSlots)
    {
        auto& p = parameter (apvts, slot);
        slots.set (slot, p.convertFrom0to1 (p.getValue()));
    }
    order = params::chainOrderOf (slots);

    // Each place carries its slot: what it is, in the node's tooltip.
    for (auto& n : nodes)
        if (n->inChain)
            for (std::size_t place = 0; place < order.size(); ++place)
                if (order[place] == *n->inChain)
                {
                    const auto slot = params::kChainSlots[place];
                    n->tooltip.setComponentID (paramIdString (slot));
                    n->tooltip.setDescription (help::describe (slot));
                    n->tooltip.setTooltip (n->baseTooltip() + " " + help::describe (slot));
                }

    resized();
    repaint();
}

std::vector<int> ChainRail::getDisplayOrder() const
{
    // Static and Duck keep their places; the seven fill the others in order.
    std::vector<int> shown (nodes.size(), -1);
    std::vector<std::size_t> free;
    for (std::size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i]->inChain)
            free.push_back (i);
        else
            shown[i] = static_cast<int> (i);

    std::size_t next = 0;
    for (const auto m : order)
        for (std::size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i]->inChain == m && next < free.size())
                shown[free[next++]] = static_cast<int> (i);
    return shown;
}

juce::Component& ChainRail::getNode (int index)
{
    return *nodes[static_cast<std::size_t> (index)];
}

void ChainRail::setOrder (const params::ChainOrder& newOrder)
{
    for (std::size_t place = 0; place < newOrder.size(); ++place)
    {
        const auto& def = params::paramDef (params::kChainSlots[place]);
        auto& p = parameter (apvts, def.param);
        const auto wanted = static_cast<float> (params::enumIndex (newOrder[place]));
        if (juce::roundToInt (p.convertFrom0to1 (p.getValue())) != juce::roundToInt (wanted))
            setParameterThroughHost (apvts, def, wanted);
    }
    orderChanged(); // also puts a dragged node back in its place
}

void ChainRail::moveModule (int index, int places)
{
    const auto& n = *nodes[static_cast<std::size_t> (index)];
    if (!n.inChain)
        return;
    auto newOrder = order;
    const auto from = static_cast<int> (std::find (newOrder.begin(), newOrder.end(), *n.inChain) - newOrder.begin());
    const auto to = std::clamp (from + places, 0, static_cast<int> (newOrder.size()) - 1);
    if (to == from)
        return;
    const auto moving = newOrder[static_cast<std::size_t> (from)];
    if (to > from)
        std::copy (newOrder.begin() + from + 1, newOrder.begin() + to + 1, newOrder.begin() + from);
    else
        std::copy_backward (newOrder.begin() + to, newOrder.begin() + from, newOrder.begin() + from + 1);
    newOrder[static_cast<std::size_t> (to)] = moving;
    setOrder (newOrder);
}

void ChainRail::dropModule (int index, float x)
{
    // The place (among the seven's) whose cell centre is nearest the drop.
    const auto shown = getDisplayOrder();
    auto area = getLocalBounds().reduced (space::s4, 0);
    area.removeFromLeft (space::s6);
    area.removeFromRight (space::s6);
    const auto cell = static_cast<float> (area.getWidth()) / static_cast<float> (std::max<std::size_t> (1, nodes.size()));

    int place = 0, nearestPlace = 0;
    auto nearest = std::numeric_limits<float>::max();
    int current = 0;
    for (std::size_t p = 0; p < shown.size(); ++p)
    {
        const auto& n = *nodes[static_cast<std::size_t> (shown[p])];
        if (!n.inChain)
            continue;
        const auto centre = static_cast<float> (area.getX()) + (static_cast<float> (p) + 0.5f) * cell;
        if (std::abs (centre - x) < nearest)
        {
            nearest = std::abs (centre - x);
            nearestPlace = place;
        }
        if (shown[p] == index)
            current = place;
        ++place;
    }
    if (nearestPlace == current)
        orderChanged(); // back where it was
    else
        moveModule (index, nearestPlace - current);
}

void ChainRail::focusNeighbour (int index, int step)
{
    const auto shown = getDisplayOrder();
    const auto at = static_cast<int> (std::find (shown.begin(), shown.end(), index) - shown.begin());
    const auto next = std::clamp (at + step, 0, static_cast<int> (shown.size()) - 1);
    nodes[static_cast<std::size_t> (shown[static_cast<std::size_t> (next)])]->grabKeyboardFocus();
}

void ChainRail::showContextMenu()
{
    // For the node with the focus, or the one shown.
    auto index = selected;
    for (std::size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i]->hasKeyboardFocus (true))
            index = static_cast<int> (i);
    const auto& n = *nodes[static_cast<std::size_t> (index)];
    const auto place = n.inChain ? std::find (order.begin(), order.end(), *n.inChain) - order.begin() : -1;

    juce::PopupMenu menu;
    juce::Component::SafePointer<ChainRail> safe (this);
    menu.addItem ("Move " + n.name + " earlier", n.inChain && place > 0,
                  false, [safe, index] { if (safe != nullptr) safe->moveModule (index, -1); });
    menu.addItem ("Move " + n.name + " later", n.inChain && place + 1 < static_cast<std::ptrdiff_t> (order.size()), false,
                  [safe, index] { if (safe != nullptr) safe->moveModule (index, 1); });
    menu.addSeparator();
    menu.addItem ("Reset order", order != params::kUsualChainOrder, false,
                  [safe] { if (safe != nullptr) safe->resetOrder(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&*nodes[static_cast<std::size_t> (index)]));
}

void ChainRail::setSelected (int index)
{
    selected = juce::jlimit (0, static_cast<int> (nodes.size()) - 1, index);
    repaint();
    for (auto& n : nodes)
        n->repaint();
}

void ChainRail::clickNode (int index)
{
    setSelected (index);
    if (onSelect)
        onSelect (selected);
}

void ChainRail::clickDot (int index)
{
    if (index >= 0 && index < static_cast<int> (nodes.size()))
        nodes[static_cast<std::size_t> (index)]->toggle();
}

void ChainRail::paint (juce::Graphics& g)
{
    g.fillAll (colour::bgPanel);

    const auto y = static_cast<float> (getHeight()) * 0.5f;
    auto area = getLocalBounds().reduced (space::s4, 0);

    g.setColour (colour::textSecondary);
    g.setFont (fonts::ui (type::label, fonts::Weight::semiBold).withExtraKerningFactor (type::labelTracking));
    const auto in = area.removeFromLeft (space::s6);
    const auto out = area.removeFromRight (space::s6);
    g.drawText ("IN", in, juce::Justification::centredLeft);
    g.drawText ("OUT", out, juce::Justification::centredRight);

    // The wire: the stretch between two switched-on modules is lit (static
    // until the energy pulse arrives with the motion work, UI.md §8.3).
    g.setColour (colour::borderStrong);
    g.drawLine (static_cast<float> (area.getX()), y, static_cast<float> (area.getRight()), y, size::chainWire);

    const auto shown = getDisplayOrder();
    for (std::size_t p = 0; p + 1 < shown.size(); ++p)
        if (const auto& a = *nodes[static_cast<std::size_t> (shown[p])],
            &b = *nodes[static_cast<std::size_t> (shown[p + 1])];
            a.on && b.on && !a.dragging && !b.dragging)
        {
            const auto from = a.getBounds().toFloat().getCentreX() + size::chainNodeWidth * 0.5f;
            const auto to = b.getBounds().toFloat().getCentreX() - size::chainNodeWidth * 0.5f;
            g.setColour (colour::accentPrimaryDim);
            g.drawLine (from, y, to, y, size::chainWire);
        }

    g.setColour (colour::borderSubtle);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, static_cast<float> (getWidth()));
}

void ChainRail::resized()
{
    auto area = getLocalBounds().reduced (space::s4, 0);
    area.removeFromLeft (space::s6);
    area.removeFromRight (space::s6);

    // Each node gets room around its pill for the selection glow and notch,
    // in the place the chain's order gives it (a node being dragged stays with
    // the pointer).
    const auto shown = getDisplayOrder();
    const auto count = static_cast<int> (shown.size());
    const auto slot = count > 0 ? area.getWidth() / count : 0;
    for (int p = 0; p < count; ++p)
    {
        auto& n = *nodes[static_cast<std::size_t> (shown[static_cast<std::size_t> (p)])];
        if (n.dragging)
            continue;
        const auto cell = area.withX (area.getX() + p * slot).withWidth (slot);
        n.setBounds (cell.withSizeKeepingCentre (size::chainNodeWidth + 2 * space::s3,
                                                 size::chainNodeHeight + 2 * space::s3));
    }
}

} // namespace thunder::ui
