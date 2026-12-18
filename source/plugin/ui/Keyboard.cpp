#include "Keyboard.h"

#include "plugin/ui/theme/ThunderTheme.h"

namespace thunder::ui
{

using namespace theme;

bool isContextMenuKey (const juce::KeyPress& key) noexcept
{
    return key.getKeyCode() == juce::KeyPress::F10Key && key.getModifiers().isShiftDown() &&
           !key.getModifiers().isCommandDown() && !key.getModifiers().isAltDown();
}

bool showContextMenuFor (juce::Component* focused)
{
    for (auto* c = focused; c != nullptr; c = c->getParentComponent())
        if (auto* owner = dynamic_cast<HasContextMenu*> (c))
        {
            owner->showContextMenu();
            return true;
        }
    return false;
}

juce::Component* tabTargetIn (juce::Component& overlay, bool last)
{
    const auto inside = juce::KeyboardFocusTraverser().getAllComponents (&overlay);
    if (inside.empty())
        return nullptr;
    return last ? inside.back() : inside.front();
}

bool tabIntoOverlay (juce::Component& overlay, const juce::KeyPress& key)
{
    if (key.getKeyCode() != juce::KeyPress::tabKey || !overlay.hasKeyboardFocus (false))
        return false;

    auto* target = tabTargetIn (overlay, key.getModifiers().isShiftDown());
    if (target == nullptr)
        return false;
    target->grabKeyboardFocus();
    return true;
}

juce::String tooltipFor (juce::Component* c, const juce::Component& stopAt)
{
    for (; c != nullptr && c != &stopAt; c = c->getParentComponent())
        if (auto* client = dynamic_cast<juce::TooltipClient*> (c))
            if (const auto tip = client->getTooltip(); tip.isNotEmpty())
                return tip;
    return {};
}

FocusTip::FocusTip()
{
    setInterceptsMouseClicks (false, false);
    setAlwaysOnTop (true);
    setAccessible (false); // a screen reader reads the control's own description
    setVisible (false);
}

void FocusTip::showFor (juce::Component& target, const juce::String& newText)
{
    auto* parent = getParentComponent();
    if (parent == nullptr || newText.isEmpty())
    {
        hide();
        return;
    }

    text = newText;
    const auto area = parent->getLocalArea (&target, target.getLocalBounds());
    // The look-and-feel places tips beside a point, turning them back inside
    // the area near its edges: under the control, or above it near the bottom.
    const auto below = area.getBottom() + space::s1 < parent->getHeight() * 3 / 4;
    const auto anchor = below ? juce::Point<int> (area.getX(), area.getBottom())
                              : juce::Point<int> (area.getX(), area.getY());
    auto bounds = getLookAndFeel().getTooltipBounds (text, anchor, parent->getLocalBounds());
    bounds.setY (below ? area.getBottom() + space::s1 : area.getY() - space::s1 - bounds.getHeight());
    setBounds (bounds.constrainedWithin (parent->getLocalBounds()));
    setVisible (true);
    toFront (false);
    repaint();
    startTimer (kShowMs);
}

void FocusTip::hide()
{
    stopTimer();
    setVisible (false);
}

void FocusTip::paint (juce::Graphics& g)
{
    getLookAndFeel().drawTooltip (g, text, getWidth(), getHeight());
}

void FocusTip::timerCallback()
{
    hide();
}

} // namespace thunder::ui
