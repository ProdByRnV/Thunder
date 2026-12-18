#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace thunder::ui
{

// Keyboard use of the editor (PRD UI-A11Y-003, UI.md §7.4, §14). Tab goes
// through every control in reading order; what the mouse does by
// right-clicking, Shift F10 does for whatever has the focus; a control's
// tooltip shows when Tab reaches it.

// Shift F10: the context menu, as on every desktop.
bool isContextMenuKey (const juce::KeyPress& key) noexcept;

// Something with a right-click menu that the keyboard can open.
class HasContextMenu
{
public:
    virtual ~HasContextMenu() = default;
    virtual void showContextMenu() = 0;
};

// [MSG] Opens the menu of `focused` or the nearest component around it that
// has one. False if none does.
bool showContextMenuFor (juce::Component* focused);

// An overlay keeps Tab inside it (it is a keyboard focus container). While the
// overlay itself has the focus, the first Tab goes to its first control (Shift
// Tab to its last). True if it did; call it first in the overlay's keyPressed.
bool tabIntoOverlay (juce::Component& overlay, const juce::KeyPress& key);

// Where Tab (or, with `last`, Shift Tab) goes into `overlay`; null if nothing
// in it takes the focus.
juce::Component* tabTargetIn (juce::Component& overlay, bool last);

// The tooltip for `c`: its own, or that of the nearest component around it
// that has one, stopping at `stopAt`.
juce::String tooltipFor (juce::Component* c, const juce::Component& stopAt);

// A tooltip shown for the control the keyboard just reached, under it (or
// above, near the bottom). It goes when the focus moves on, the mouse moves or
// after a few seconds.
class FocusTip final
    : public juce::Component
    , private juce::Timer
{
public:
    FocusTip();

    // [MSG] Shows `text` next to `target` (a component inside this one's parent).
    void showFor (juce::Component& target, const juce::String& text);
    void hide();

    const juce::String& getText() const noexcept { return text; }

    void paint (juce::Graphics& g) override;

    static constexpr int kShowMs = 4000;

private:
    void timerCallback() override;

    juce::String text;
};

} // namespace thunder::ui
