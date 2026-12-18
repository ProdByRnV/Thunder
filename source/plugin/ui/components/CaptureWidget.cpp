#include "CaptureWidget.h"

#include "core/state/UserSettings.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/ui/Keyboard.h"
#include "plugin/ui/theme/ThunderPaint.h"
#include "plugin/ui/theme/ThunderFonts.h"
#include "plugin/ui/theme/ThunderTheme.h"

namespace thunder::ui
{

namespace
{
constexpr int kBarChoices[] = {1, 2, 4, 8, 16};

using Phase = capture::CaptureStatus::Phase;
} // namespace

// The capture result: status text, a progress bar while recording, and the
// drag source for drag-out (UI.md §16.1).
class CaptureWidget::Chip final
    : public juce::Component
    , public juce::SettableTooltipClient
    , public ui::HasContextMenu
{
public:
    explicit Chip (CaptureWidget& w)
        : owner (w)
    {
        setRepaintsOnMouseActivity (true);
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (false);
    }

    // From the keyboard (PRD UI-A11Y-003): Enter or Shift F10 opens the menu
    // with Save as… and Show in folder, the keyboard's way to the file.
    void showContextMenu() override { owner.showChipMenu(); }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() != juce::KeyPress::returnKey && key.getKeyCode() != juce::KeyPress::spaceKey)
            return false;
        owner.showChipMenu();
        return true;
    }

    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

    void paint (juce::Graphics& g) override
    {
        const auto& s = owner.status;
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

        g.setColour (theme::colour::bgRaised);
        g.fillRoundedRectangle (bounds, theme::radius::sm);

        if (s.phase == Phase::Recording)
        {
            g.setColour (theme::colour::accentPrimaryDim);
            g.fillRoundedRectangle (bounds.withWidth (bounds.getWidth() * s.progress), theme::radius::sm);

            // One segment per bar.
            g.setColour (theme::colour::borderSubtle);
            for (int bar = 1; bar < s.bars; ++bar)
            {
                const auto x =
                    bounds.getX() + bounds.getWidth() * static_cast<float> (bar) / static_cast<float> (s.bars);
                g.drawVerticalLine (juce::roundToInt (x), bounds.getY(), bounds.getBottom());
            }
        }

        const auto highlight = s.phase == Phase::Ready && juce::Time::getMillisecondCounter() < owner.successUntil;
        g.setColour (highlight ? theme::colour::stateSuccess : theme::colour::borderSubtle);
        g.drawRoundedRectangle (bounds, theme::radius::sm, 1.0f);
        if (hasKeyboardFocus (false))
            paint::drawFocusRing (g, bounds.reduced (theme::border::focusOffset + theme::border::width), theme::radius::sm);

        auto text = getLocalBounds().reduced (theme::space::s2, 0);
        if (owner.getDraggableFile() != juce::File())
        {
            // ⠿ drag handle
            g.setColour (theme::colour::textSecondary);
            g.setFont (fonts::ui (theme::type::body));
            g.drawText (juce::String::fromUTF8 ("\xe2\xa0\xbf"), text.removeFromLeft (theme::space::s3),
                        juce::Justification::centredLeft);
            text.removeFromLeft (theme::space::s1);
        }

        g.setColour (s.phase == Phase::Failed ? theme::colour::stateError : theme::colour::textPrimary);
        g.setFont (fonts::ui (theme::type::body));
        g.drawFittedText (owner.getChipText(), text, juce::Justification::centredLeft, 1);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragStarted = false;
        if (e.mods.isPopupMenu())
            owner.showChipMenu();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto file = owner.getDraggableFile();
        if (dragStarted || file == juce::File() || e.mods.isPopupMenu() ||
            e.getDistanceFromDragStart() <= theme::size::dragThreshold)
            return;

        dragStarted = true;
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({file.getFullPathName()}, false, this);
    }

    void mouseUp (const juce::MouseEvent&) override { dragStarted = false; }

    juce::MouseCursor getMouseCursor() override
    {
        return owner.getDraggableFile() != juce::File() ? juce::MouseCursor::DraggingHandCursor
                                                        : juce::MouseCursor::NormalCursor;
    }

private:
    CaptureWidget& owner;
    bool dragStarted = false;
};

CaptureWidget::CaptureWidget (ThunderProcessor& p)
    : processor (p)
    , chip (std::make_unique<Chip> (*this))
    , folderButton ("Open the captures folder", icons::folder())
{
    title.setText ("CAPTURE", juce::dontSendNotification);
    title.setFont (fonts::ui (theme::type::label, fonts::Weight::semiBold));
    title.setColour (juce::Label::textColourId, theme::colour::textSecondary);
    addAndMakeVisible (title);

    for (const auto bars : kBarChoices)
        barsBox.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);
    barsBox.setTitle ("Capture length");
    barsBox.setTooltip ("Capture length: how many bars to record. The menu also has Include tail (keep recording "
                        "while the sound rings out) and Loop (fold that tail onto the start, so the file loops "
                        "seamlessly).");
    barsBox.onChange = [this] { writeSessionChoices(); };
    addAndMakeVisible (barsBox);

    sourceBox.addItem ("Layer", 1);
    sourceBox.addItem ("Full Mix", 2);
    sourceBox.addItem ("Input", 3);
    sourceBox.setTitle ("Capture source");
    sourceBox.setTooltip ("Capture source: Layer records the layer alone; Full Mix records everything Thunder outputs; "
                          "Input records what comes into Thunder and loads it as the source.");
    sourceBox.onChange = [this] { writeSessionChoices(); };
    addAndMakeVisible (sourceBox);

    armButton.setTooltip ("Recording starts at the next bar while your DAW plays");
    armButton.onClick = [this] { toggleArm(); };
    addAndMakeVisible (armButton);

    chip->setTooltip ("Drag into your DAW. Right-click for Save as and Show in folder.");
    addAndMakeVisible (*chip);

    folderButton.onClick = [this] { openCapturesFolder(); };
    addAndMakeVisible (folderButton);

    trayButton.setTitle ("Capture tray");
    trayButton.setTooltip ("Your last captures in this project: drag any of them into your DAW");
    trayButton.onClick = [this]
    {
        if (onOpenTray)
            onOpenTray();
    };
    addChildComponent (trayButton);

    // Show the session's choices, and the last capture if there is one.
    const auto session = processor.getSessionState();
    barsBox.setSelectedId (session.captureBars, juce::dontSendNotification);
    sourceBox.setSelectedId (session.captureSource == state::CaptureSource::FullMix ? 2
                             : session.captureSource == state::CaptureSource::Input ? 3
                                                                                    : 1,
                             juce::dontSendNotification);
    updateLengthTexts();
    seenCompleted = processor.getCaptureWriter().getCompletedCount();

    refresh();
    startTimerHz (theme::timing::uiRefreshHz);
}

CaptureWidget::~CaptureWidget() = default;

void CaptureWidget::paint (juce::Graphics& g)
{
    g.fillAll (theme::colour::bgPanel);
    g.setColour (theme::colour::borderSubtle);
    g.drawHorizontalLine (0, 0.0f, static_cast<float> (getWidth()));

    if (status.phase == Phase::Recording || status.phase == Phase::Armed || status.phase == Phase::WaitingForPlay)
    {
        // Recording dot next to the Arm button.
        const auto dot =
            armButton.getBounds()
                .toFloat()
                .withWidth (static_cast<float> (theme::space::s2))
                .withSizeKeepingCentre (static_cast<float> (theme::space::s2), static_cast<float> (theme::space::s2))
                .translated (-static_cast<float> (theme::space::s3), 0.0f);
        g.setColour (theme::colour::stateRecording);
        g.fillEllipse (dot);
    }
}

void CaptureWidget::resized()
{
    auto row = getLocalBounds().reduced (theme::space::s3, 0);
    row = row.withSizeKeepingCentre (row.getWidth(), theme::size::controlHeight);

    title.setBounds (row.removeFromLeft (theme::size::captureTitleWidth));
    barsBox.setBounds (row.removeFromLeft (theme::size::barsDropdownWidth));
    row.removeFromLeft (theme::space::s2);
    sourceBox.setBounds (row.removeFromLeft (theme::size::sourceDropdownWidth));
    row.removeFromLeft (theme::space::s3 + theme::space::s3);
    armButton.setBounds (row.removeFromLeft (theme::size::armButtonWidth));

    folderButton.setBounds (row.removeFromRight (theme::size::iconButton));
    row.removeFromRight (theme::space::s2);
    trayButton.setBounds (row.removeFromRight (theme::size::trayButtonWidth));
    row.removeFromRight (theme::space::s2);
    row.removeFromLeft (theme::space::s3);
    chip->setBounds (row);
}

void CaptureWidget::timerCallback()
{
    refresh();
}

void CaptureWidget::refresh()
{
    status = processor.getCaptureStatus();

    if (--framesUntilTrayCheck <= 0)
        refreshTray();

    if (const auto completed = processor.getCaptureWriter().getCompletedCount(); completed != seenCompleted)
    {
        seenCompleted = completed;
        successUntil =
            juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (theme::timing::successHighlightMs);
    }

    switch (status.phase)
    {
        case Phase::WaitingForPlay:
        case Phase::Armed:
            armButton.setButtonText ("Armed");
            break;
        case Phase::Recording:
            armButton.setButtonText ("Stop");
            break;
        case Phase::Idle:
        case Phase::Saving:
        case Phase::Ready:
        case Phase::Failed:
            armButton.setButtonText ("Arm");
            break;
    }

    armButton.setEnabled (status.phase != Phase::Saving);
    barsBox.setEnabled (status.phase != Phase::Recording && status.phase != Phase::Saving);
    sourceBox.setEnabled (barsBox.isEnabled());

    repaint();
}

juce::String CaptureWidget::getChipText() const
{
    return status.describe();
}

juce::File CaptureWidget::getDraggableFile() const
{
    if (status.phase != Phase::Ready && status.phase != Phase::Idle)
        return {};

    return status.file.existsAsFile() ? status.file : juce::File();
}

void CaptureWidget::toggleArm()
{
    if (status.isActive())
        processor.cancelCapture();
    else if (status.phase != Phase::Saving)
        processor.armCapture();

    refresh();
}

void CaptureWidget::writeSessionChoices()
{
    auto session = processor.getSessionState();
    session.captureBars = barsBox.getSelectedId() > 0 ? barsBox.getSelectedId() : session.captureBars;
    session.captureSource = sourceBox.getSelectedId() == 2   ? state::CaptureSource::FullMix
                            : sourceBox.getSelectedId() == 3 ? state::CaptureSource::Input
                                                             : state::CaptureSource::Layer;
    processor.setSessionState (session);
    updateLengthTexts();

    // An armed capture takes the new length and source.
    if (status.phase == Phase::Armed || status.phase == Phase::WaitingForPlay)
        processor.armCapture();
}

void CaptureWidget::LengthBox::showPopup()
{
    owner.buildLengthMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                                           [safe = juce::Component::SafePointer<CaptureWidget> (&owner)] (int result)
                                           {
                                               if (safe != nullptr && result != 0)
                                                   safe->chooseLengthMenuItem (result);
                                           });
}

juce::PopupMenu CaptureWidget::buildLengthMenu() const
{
    const auto session = processor.getSessionState();
    const auto hasTail = session.captureSource != state::CaptureSource::Input;

    juce::PopupMenu menu;
    for (const auto bars : kBarChoices)
        menu.addItem (bars, juce::String (bars) + (bars == 1 ? " bar" : " bars"), true, session.captureBars == bars);
    menu.addSeparator();
    menu.addItem (kMenuTail, "Include tail", hasTail, hasTail && session.captureTail);
    menu.addItem (kMenuLoop, "Loop (fold the tail onto the start)", hasTail, hasTail && session.captureLoop);
    return menu;
}

void CaptureWidget::chooseLengthMenuItem (int itemId)
{
    if (itemId != kMenuTail && itemId != kMenuLoop)
    {
        barsBox.setSelectedId (itemId, juce::sendNotificationSync); // writes the session
        return;
    }

    auto session = processor.getSessionState();
    if (itemId == kMenuTail)
    {
        session.captureTail = !session.captureTail;
        session.captureLoop = session.captureLoop && session.captureTail; // Loop needs the tail
    }
    else
    {
        session.captureLoop = !session.captureLoop;
        session.captureTail = session.captureTail || session.captureLoop;
    }
    processor.setSessionState (session);
    updateLengthTexts();

    // An armed capture takes the new options.
    if (status.phase == Phase::Armed || status.phase == Phase::WaitingForPlay)
        processor.armCapture();
}

void CaptureWidget::updateLengthTexts()
{
    // "4 bars", "4 bars +tail" or "4 bars loop": the options show where they are chosen.
    const auto session = processor.getSessionState();
    const auto hasTail = session.captureSource != state::CaptureSource::Input;
    const auto suffix = !hasTail ? juce::String() : session.captureLoop ? " loop" : session.captureTail ? " +tail" : "";
    for (const auto bars : kBarChoices)
        barsBox.changeItemText (bars, juce::String (bars) + (bars == 1 ? " bar" : " bars") + suffix);
    // Renaming an item doesn't redraw the shown text; setting the text (which
    // matches the item) does, and keeps it selected.
    barsBox.setText (barsBox.getItemText (barsBox.indexOfItemId (session.captureBars)), juce::dontSendNotification);
}

void CaptureWidget::chooseSource (state::CaptureSource source)
{
    sourceBox.setSelectedId (source == state::CaptureSource::FullMix ? 2
                             : source == state::CaptureSource::Input ? 3
                                                                     : 1,
                             juce::sendNotificationSync);
}

void CaptureWidget::showChipMenu()
{
    const auto file = getDraggableFile();
    if (file == juce::File())
        return;

    juce::PopupMenu menu;
    menu.addItem (juce::String::fromUTF8 ("Save as\xe2\x80\xa6"), [this] { saveAs(); });
    menu.addItem ("Show in folder", [this] { showInFolder(); });
    menu.addSeparator();
    menu.addItem ("Delete capture", [this] { deleteCapture(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (chip.get()));
}

void CaptureWidget::showInFolder()
{
    if (const auto file = getDraggableFile(); file != juce::File())
        file.revealToUser();
}

void CaptureWidget::saveAs()
{
    const auto file = getDraggableFile();
    if (file == juce::File())
        return;

    const auto start =
        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (file.getFileName());
    chooser = std::make_unique<juce::FileChooser> ("Save the capture as", start, "*.wav");

    const auto chooserFlags = juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                              juce::FileBrowserComponent::warnAboutOverwriting;

    chooser->launchAsync (chooserFlags,
                          [file] (const juce::FileChooser& fc)
                          {
                              auto target = fc.getResult();
                              if (target == juce::File() || target == file)
                                  return;

                              if (!target.hasFileExtension ("wav"))
                                  target = target.withFileExtension ("wav");

                              if (!file.copyFileTo (target))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                          "Thunder",
                                                                          "The capture couldn't be saved there.");
                          });
}

void CaptureWidget::deleteCapture()
{
    processor.getCaptureWriter().deleteLastCapture();
    refresh();
}

void CaptureWidget::openCapturesFolder()
{
    const auto folder = processor.getCapturesFolder();
    if (folder.createDirectory())
        folder.startAsProcess();
}

void CaptureWidget::refreshTray()
{
    framesUntilTrayCheck = theme::timing::uiRefreshHz;

    // Every finished capture is in the tray; the button counts them.
    const auto count = processor.getCaptureTray().size();
    if (count != trayCount || trayButton.isVisible() != (count > 0))
    {
        trayCount = count;
        trayButton.setButtonText ("+" + juce::String (count));
        trayButton.setVisible (count > 0);
    }
}

} // namespace thunder::ui
