#include "GeneratePanel.h"

#include "plugin/ThunderProcessor.h"
#include "plugin/ui/Motion.h"
#include "plugin/ui/theme/ThunderFonts.h"
#include "plugin/ui/theme/ThunderPaint.h"
#include "plugin/ui/theme/ThunderTheme.h"

#include <algorithm>
#include <utility>

namespace thunder::ui
{

using namespace theme;
using generation::CandidateWorker;
using generation::Workbench;
using SourcePhase = analysis::AnalysisWorker::SourcePhase;

namespace
{
juce::String groupName (params::Group group)
{
    for (const auto& def : params::kGroupDefs)
        if (def.group == group)
            return juce::String::fromUTF8 (def.name.data(), static_cast<int> (def.name.size()));
    return {};
}

juce::Rectangle<int> centred (juce::Rectangle<int> area, int height)
{
    return area.withSizeKeepingCentre (area.getWidth(), height);
}

juce::Rectangle<int> takeIcon (juce::Rectangle<int>& from)
{
    return from.removeFromRight (size::iconButton).withSizeKeepingCentre (size::iconButton, size::iconButton);
}
} // namespace

// ---- IntensitySlider
// --------------------------------------------------------------------------------------------------

GeneratePanel::IntensitySlider::IntensitySlider()
    : juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::NoTextBox)
{
    setTitle ("Intensity");
    setTooltip ("Intensity: how far the layers go, from subtle to strong. It counts for the next set you make.");
    setRange (0.0, 100.0, 1.0);
    setTextValueSuffix ("%");
    setDoubleClickReturnValue (true, 50.0);
    setMouseClickGrabsKeyboardFocus (false);
    setWantsKeyboardFocus (true);
}

void GeneratePanel::IntensitySlider::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto thumb = static_cast<float> (size::morphThumb);
    const auto y = bounds.getCentreY();
    const auto left = bounds.getX() + thumb * 0.5f;
    const auto right = bounds.getRight() - thumb * 0.5f;
    const auto x = left + static_cast<float> (valueToProportionOfLength (getValue())) * (right - left);

    g.setColour (colour::borderStrong);
    g.drawLine (left, y, right, y, size::morphTrack);
    g.setColour (colour::accentPrimary);
    g.drawLine (left, y, x, y, size::morphTrack);
    g.setColour (colour::textPrimary);
    g.fillEllipse (juce::Rectangle<float> (thumb, thumb).withCentre ({x, y}));

    if (hasKeyboardFocus (false))
        paint::drawFocusRing (g, bounds, radius::sm);
}

// ---- LockChip: a module that keeps its settings
// ------------------------------------------------------------------------

class GeneratePanel::LockChip final : public juce::ToggleButton
{
public:
    explicit LockChip (const juce::String& module)
        : juce::ToggleButton (module)
    {
        setTitle ("Lock " + module);
        setTooltip ("Lock " + module + ": the layers keep your " + module + " settings as they are");
        setMouseClickGrabsKeyboardFocus (false);
        setWantsKeyboardFocus (true);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        const auto on = getToggleState();
        const auto bounds = getLocalBounds().toFloat().reduced (border::width);
        const auto r = bounds.getHeight() * 0.5f;
        g.setColour (on ? colour::accentSecondary : (highlighted ? colour::bgHover : colour::bgRaised));
        g.fillRoundedRectangle (bounds, r);
        g.setColour (on ? colour::accentSecondary : colour::borderStrong);
        g.drawRoundedRectangle (bounds.reduced (border::width * 0.5f), r, border::width);
        if (hasKeyboardFocus (false))
            paint::drawFocusRing (g, bounds, r);

        // The padlock and the name, centred together.
        const auto font = fonts::ui (type::label, fonts::Weight::semiBold).withExtraKerningFactor (type::labelTracking);
        const auto width =
            size::lockIcon + space::s1 + juce::GlyphArrangement::getStringWidthInt (font, getButtonText()) + 1;
        auto area = getLocalBounds().withSizeKeepingCentre (std::min (width, getWidth()), getHeight());
        const auto glyph = static_cast<float> (size::lockIcon);
        g.setColour (on ? colour::textOnAccent : (highlighted ? colour::textPrimary : colour::textSecondary));
        icons::draw (g, icons::lock (on),
                     area.removeFromLeft (size::lockIcon).toFloat().withSizeKeepingCentre (glyph, glyph),
                     border::width);
        area.removeFromLeft (space::s1);
        g.setFont (font);
        g.drawText (getButtonText(), area, juce::Justification::centredLeft, false);
    }
};

// ---- Sheet: the panel's surface and its fixed text
// ---------------------------------------------------------------------

class GeneratePanel::Sheet final : public juce::Component
{
public:
    explicit Sheet (GeneratePanel& p)
        : panel (p)
    {
        setOpaque (true);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::bgPanel);

        auto header = getLocalBounds().removeFromTop (size::moduleHeaderHeight);
        g.setColour (colour::borderSubtle);
        g.drawHorizontalLine (header.getBottom() - 1, 0.0f, static_cast<float> (getWidth()));
        g.drawHorizontalLine (0, 0.0f, static_cast<float> (getWidth()));

        header = header.reduced (space::s4, 0);
        const auto titleFont =
            fonts::ui (type::title, fonts::Weight::semiBold).withExtraKerningFactor (type::titleTracking);
        g.setColour (colour::textPrimary);
        g.setFont (titleFont);
        g.drawText ("GENERATE", header, juce::Justification::centredLeft);
        header.removeFromLeft (juce::GlyphArrangement::getStringWidthInt (titleFont, "GENERATE") + space::s4);

        const auto captionBefore = [&g] (juce::Rectangle<int> control, const juce::String& text)
        {
            g.setColour (colour::textSecondary);
            g.setFont (fonts::ui (type::label, fonts::Weight::semiBold).withExtraKerningFactor (type::labelTracking));
            const auto area = control.withX (control.getX() - size::generateCaptionWidth - space::s2)
                                  .withWidth (size::generateCaptionWidth);
            g.drawText (text, area, juce::Justification::centredRight);
            return area;
        };
        const auto intensityCaption = captionBefore (panel.intensity.getBounds(), "INTENSITY");
        captionBefore (panel.seedField.getBounds(), "SEED");
        g.drawText ("LOCK", panel.locks.front()->getBounds().withX (space::s4).withWidth (size::generateCaptionWidth),
                    juce::Justification::centredLeft);

        g.setFont (fonts::ui (type::body));
        g.drawFittedText (panel.sourceName, header.withRight (intensityCaption.getX() - space::s3),
                          juce::Justification::centredLeft, 1, 1.0f);

        // No cards yet: what to do, in their place.
        if (panel.emptyText.isNotEmpty())
        {
            auto area = panel.cards.front()->getBounds().getUnion (panel.cards.back()->getBounds());
            g.setColour (colour::bgDeep);
            g.fillRoundedRectangle (area.toFloat(), radius::md);
            g.setColour (colour::borderSubtle);
            g.drawRoundedRectangle (area.toFloat().reduced (border::width * 0.5f), radius::md, border::width);

            const auto bolt =
                area.removeFromTop (area.getHeight() * 3 / 5).withSizeKeepingCentre (size::emptyBolt, size::emptyBolt);
            g.setColour (colour::accentPrimary.withAlpha (opacity::placeholder));
            g.fillPath (icons::fitted (icons::bolt(), bolt.toFloat()));
            g.setColour (colour::textSecondary);
            g.drawFittedText (panel.emptyText, area.reduced (space::s7, 0), juce::Justification::centredTop, 2, 1.0f);
        }
    }

private:
    GeneratePanel& panel;
};

// ---- GeneratePanel
// ----------------------------------------------------------------------------------------------------

GeneratePanel::GeneratePanel (ThunderProcessor& p)
    : processor (p)
    , sheet (std::make_unique<Sheet> (*this))
    , copyButton ("Copy seed", icons::copy())
    , closeButton ("Close", icons::close())
    , undoButton ("Undo", icons::bend (false))
    , redoButton ("Redo", icons::bend (true))
    , listen ("Listen", {"In context", "Solo"},
              [this] (int option)
              {
                  listen.setSelectedOption (option);
                  processor.getAudition().setSolo (option == 1);
              })
{
    setTitle ("Generate");
    setWantsKeyboardFocus (true);
    setFocusContainerType (juce::Component::FocusContainerType::focusContainer);
    addAndMakeVisible (*sheet);

    // In reading order, which is also the keyboard order.
    intensity.onValueChange = [this]
    { processor.getWorkbench().setIntensity (static_cast<float> (intensity.getValue() / 100.0)); };
    intensityValue.setFont (fonts::mono (type::value));
    intensityValue.setJustificationType (juce::Justification::centredRight);
    intensityValue.setAccessible (false); // the slider says it

    seedField.setTitle ("Seed");
    seedField.setTooltip ("Seed: the same melody, seed, Intensity and locks always give the same layers. Type or paste "
                          "one (0 to 999999) and press Enter.");
    seedField.setFont (fonts::mono (type::value));
    seedField.setInputRestrictions (7, "#0123456789");
    seedField.setIndents (space::s2, 0);
    seedField.setJustification (juce::Justification::centredLeft);
    seedField.setSelectAllWhenFocused (true);
    seedField.onReturnKey = [this] { commitSeed (true); };
    seedField.onFocusLost = [this] { commitSeed (false); };
    seedField.onEscapeKey = [this]
    {
        seedField.setText (generation::seedToText (processor.getWorkbench().getSettings().seed), false);
        grabKeyboardFocus();
    };
    copyButton.setTooltip ("Copy the seed");
    copyButton.onClick = [this] { copySeed(); };
    closeButton.setTooltip ("Close: back to your own layer and its controls");
    closeButton.onClick = [this] { close(); };
    for (auto* c :
         std::initializer_list<juce::Component*>{&intensity, &intensityValue, &seedField, &copyButton, &closeButton})
        sheet->addAndMakeVisible (c);

    for (int i = 0; i < kNumCards; ++i)
    {
        auto card = std::make_unique<CandidateCard> (i);
        card->onPlay = [this, i] { play (i); };
        card->onApply = [this, i] { apply (i); };
        const auto candidate = [this, i] { return getCard (i).getShown().candidate; };
        card->writeFile = [this, candidate] { processor.exportCandidate (candidate()); };
        card->getFile = [this, candidate]
        {
            const auto status = processor.getCandidateExport (candidate());
            return status.phase == CandidateWorker::ExportPhase::Ready ? status.file : juce::File();
        };
        card->showFile = [this, candidate]
        {
            toReveal = candidate();
            processor.exportCandidate (toReveal);
        };
        sheet->addChildComponent (*card);
        cards[static_cast<std::size_t> (i)] = std::move (card);
    }

    generateButton.setVariant (ThunderButton::Variant::primary);
    generateButton.setTooltip ("Makes four layers for your melody with the Intensity, seed and locks shown here");
    generateButton.onClick = [this] { generate(); };
    rerollButton.setTooltip ("Makes four new layers with another seed. Locked modules stay as they are.");
    rerollButton.onClick = [this] { reroll(); };
    cancelButton.setTooltip ("Stops, and goes back to the last set");
    cancelButton.onClick = [this] { cancel(); };
    listen.setTooltip ("In context: a layer plays with its melody. Solo: the layer alone.");
    listen.setSelectedOption (processor.getAudition().isSolo() ? 1 : 0);
    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    hint.setFont (fonts::ui (type::caption));
    hint.setColour (juce::Label::textColourId, colour::textSecondary);
    hint.setJustificationType (juce::Justification::topLeft);
    hint.setBorderSize ({});
    hint.setMinimumHorizontalScale (1.0f);
    hint.setInterceptsMouseClicks (false, false);
    for (auto* c : std::initializer_list<juce::Component*>{&generateButton, &rerollButton, &cancelButton, &listen,
                                                           &undoButton, &redoButton, &hint})
        sheet->addAndMakeVisible (c);

    for (std::size_t i = 0; i < locks.size(); ++i)
    {
        const auto module = generation::kModules[i];
        locks[i] = std::make_unique<LockChip> (groupName (module));
        locks[i]->onClick = [this, i, module]
        { processor.getWorkbench().setLocked (module, locks[i]->getToggleState()); };
        sheet->addAndMakeVisible (*locks[i]);
    }

    processor.getWorkbench().begin();
    refresh (0.0, true);
}

GeneratePanel::~GeneratePanel()
{
    stopPlaying();
}

juce::Button& GeneratePanel::getLock (params::Group module)
{
    return *locks[generation::moduleIndex (module).value_or (0)];
}

void GeneratePanel::resized()
{
    layOut();
}

void GeneratePanel::layOut()
{
    // Eases in and out (UI.md §13).
    const auto t = slide * slide * (3.0 - 2.0 * slide);
    sheet->setBounds (getLocalBounds().withY (juce::roundToInt ((1.0 - t) * getHeight())));

    auto area = sheet->getLocalBounds();
    auto header = area.removeFromTop (size::moduleHeaderHeight).reduced (space::s4, 0);
    closeButton.setBounds (takeIcon (header));
    header.removeFromRight (space::s5);
    copyButton.setBounds (takeIcon (header));
    header.removeFromRight (space::s1);
    seedField.setBounds (centred (header.removeFromRight (size::seedFieldWidth), size::controlHeight));
    header.removeFromRight (size::generateCaptionWidth + space::s2);
    intensityValue.setBounds (centred (header.removeFromRight (size::intensityValueWidth), size::controlHeight));
    intensity.setBounds (centred (header.removeFromRight (size::intensityWidth), size::controlHeight));

    area = area.reduced (space::s4, 0);
    area.removeFromTop (space::s4);
    auto row = area.removeFromTop (size::candidateHeight);
    for (auto& card : cards)
    {
        card->setBounds (row.removeFromLeft (size::candidateWidth));
        row.removeFromLeft (space::s3);
    }
    row.removeFromLeft (space::s1);

    auto buttons = row.removeFromTop (size::primaryButtonHeight);
    cancelButton.setBounds (buttons);
    generateButton.setBounds (buttons.removeFromLeft ((buttons.getWidth() - space::s2) / 2));
    buttons.removeFromLeft (space::s2);
    rerollButton.setBounds (buttons);
    row.removeFromTop (space::s3);

    auto second = row.removeFromTop (size::controlHeight);
    redoButton.setBounds (takeIcon (second));
    undoButton.setBounds (takeIcon (second));
    second.removeFromRight (space::s2);
    listen.setBounds (second);
    row.removeFromTop (space::s3);
    hint.setBounds (row);

    area.removeFromTop (space::s4);
    auto chips = area.removeFromTop (size::controlHeight);
    const auto count = static_cast<int> (locks.size());
    const auto width = (chips.getWidth() - size::generateCaptionWidth - (count - 1) * space::s2) / count;
    chips = chips.removeFromRight (count * width + (count - 1) * space::s2);
    for (auto& chip : locks)
    {
        chip->setBounds (chips.removeFromLeft (width));
        chips.removeFromLeft (space::s2);
    }
}

bool GeneratePanel::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey)
        return false;
    close();
    return true;
}

// ---- What the buttons do
// ----------------------------------------------------------------------------------------------

void GeneratePanel::generate()
{
    processor.generateCandidates (kNumCards);
    refresh (0.0, true);
}

void GeneratePanel::reroll()
{
    processor.rerollCandidates();
    refresh (0.0, true);
}

void GeneratePanel::cancel()
{
    processor.getWorkbench().cancel();
    refresh (0.0, true);
}

void GeneratePanel::undo()
{
    processor.undoGeneration();
    refresh (0.0, true);
}

void GeneratePanel::redo()
{
    processor.redoGeneration();
    refresh (0.0, true);
}

void GeneratePanel::play (int card)
{
    if (card == playing)
    {
        stopPlaying();
    }
    else if (const auto candidate = getCard (card).getShown().candidate)
    {
        playing = card;
        processor.auditionCandidate (candidate);
    }
    refresh (0.0, true);
}

void GeneratePanel::apply (int card)
{
    if (const auto candidate = getCard (card).getShown().candidate)
    {
        processor.applyCandidate (*candidate); // and back to the live layer, which is now this one
        playing = -1;
        refresh (0.0, true);
    }
}

void GeneratePanel::stopPlaying()
{
    playing = -1;
    auto& audition = processor.getAudition();
    if (audition.getPlaying() != nullptr)
        audition.stop();
}

void GeneratePanel::copySeed() const
{
    juce::SystemClipboard::copyTextToClipboard (generation::seedToText (processor.getWorkbench().getSettings().seed));
}

bool GeneratePanel::enterSeed (const juce::String& text)
{
    const auto seed = generation::seedFromText (text);
    if (seed)
        processor.getWorkbench().setSeed (*seed);
    return seed.has_value();
}

void GeneratePanel::commitSeed (bool thenGenerate)
{
    const auto ok = enterSeed (seedField.getText());
    seedField.setText (generation::seedToText (processor.getWorkbench().getSettings().seed), false);
    if (thenGenerate && ok)
    {
        grabKeyboardFocus();
        refresh (0.0, true);
        if (generateButton.isEnabled())
            generate();
    }
}

// ---- Every frame
// ------------------------------------------------------------------------------------------------------

void GeneratePanel::close()
{
    closing = true;
    stopPlaying();
}

void GeneratePanel::followPlaying (const Workbench::Status& status)
{
    if (playing < 0)
        return;

    auto& audition = processor.getAudition();
    if (const auto slot = static_cast<std::size_t> (playing); slot < status.slots.size())
    {
        // Until the card has its new layer, the one it had goes on.
        const auto& candidate = status.slots[slot].candidate;
        if (candidate != nullptr && audition.getPlaying() != candidate)
            audition.play (candidate);
    }
    else if (status.phase != Workbench::Phase::Rendering)
    {
        stopPlaying(); // there is no set any more
    }
}

void GeneratePanel::showSettings (const generation::SetSettings& settings)
{
    if (!intensity.isMouseButtonDown())
        intensity.setValue (100.0 * static_cast<double> (settings.intensity), juce::dontSendNotification);
    intensityValue.setText (juce::String (juce::roundToInt (intensity.getValue())) + "%", juce::dontSendNotification);

    if (const auto text = generation::seedToText (settings.seed);
        !seedField.hasKeyboardFocus (true) && seedField.getText() != text)
        seedField.setText (text, false);
    for (std::size_t i = 0; i < locks.size(); ++i)
        locks[i]->setToggleState (settings.locks.locked[i], juce::dontSendNotification);
}

void GeneratePanel::refresh (double seconds, bool showing)
{
    // The slide (UI.md §13: motion.slow), at once under Reduce Motion.
    const auto target = closing ? 0.0 : 1.0;
    if (!juce::exactlyEqual (slide, target))
    {
        const auto step = reduceMotion::isOn() || !showing ? 1.0 : 1000.0 * seconds / motion::slow;
        slide = juce::jlimit (0.0, 1.0, closing ? slide - step : slide + step);
        layOut();
    }
    if (closing)
    {
        if (slide <= 0.0 && onClosed)
            std::exchange (onClosed, nullptr)();
        return;
    }

    if (showing)
        processor.bringBackCandidates();
    else
        stopPlaying(); // nobody sees what is playing
    processor.getAudition().collectGarbage();

    auto& bench = processor.getWorkbench();
    const auto status = bench.getStatus();
    followPlaying (status);
    showSettings (bench.getSettings());

    const auto source = processor.getAnalysisWorker().getSourceStatus();
    const auto ready = source.phase == SourcePhase::Ready && source.buffer != nullptr;
    const auto rendering = status.phase == Workbench::Phase::Rendering;
    const auto changed = processor.wouldGenerateDifferently();

    // The cards.
    const auto numSlots = static_cast<int> (status.slots.size());
    for (int i = 0; i < kNumCards; ++i)
    {
        CandidateCard::Shown s;
        if (i < numSlots)
        {
            const auto& slot = status.slots[static_cast<std::size_t> (i)];
            s.candidate = slot.candidate;
            s.progress = slot.progress;
            s.rendering = rendering && slot.candidate == nullptr;
            s.playing = i == playing;
            s.position = s.playing ? processor.getAudition().getPosition() : -1.0f;
            s.applied = slot.candidate != nullptr && processor.isApplied (*slot.candidate);
        }
        getCard (i).setShown (s, seconds);
        getCard (i).setVisible (numSlots > 0);
    }

    // The buttons: the one that comes next is the bright one.
    const auto hasSet = status.shown.has_value();
    const auto setVariant = [] (ThunderButton& button, bool primary)
    {
        const auto variant = primary ? ThunderButton::Variant::primary : ThunderButton::Variant::secondary;
        if (button.getVariant() != variant)
            button.setVariant (variant);
    };
    setVariant (generateButton, !hasSet);
    setVariant (rerollButton, hasSet);
    generateButton.setVisible (!rendering);
    rerollButton.setVisible (!rendering);
    cancelButton.setVisible (rendering);
    generateButton.setEnabled (ready && changed);
    rerollButton.setEnabled (ready && hasSet);
    undoButton.setEnabled (status.undo.isNotEmpty());
    undoButton.setTooltip (status.undo.isEmpty() ? juce::String ("Undo") : "Undo " + status.undo);
    redoButton.setEnabled (status.redo.isNotEmpty());
    redoButton.setTooltip (status.redo.isEmpty() ? juce::String ("Redo") : "Redo " + status.redo);

    // The words.
    juce::String empty, text;
    const auto failed = status.failure != CandidateWorker::Failure::None && !rendering;
    if (numSlots == 0)
    {
        if (source.phase == SourcePhase::Loading)
            empty = juce::String::fromUTF8 ("Reading your melody\xe2\x80\xa6");
        else if (!ready)
            empty = "Drop an audio file of your melody on Thunder, or capture its input at the bottom of the window. "
                    "Thunder then makes layers for it.";
        else if (failed)
            empty = CandidateWorker::describe (status.failure);
        else
            empty = "Generate makes four different layers for your melody.";
    }
    else if (rendering)
    {
        text = juce::String::fromUTF8 ("Making layers\xe2\x80\xa6 ") +
               juce::String (juce::roundToInt (100.0f * status.progress)) + "%";
    }
    else if (failed)
    {
        text = CandidateWorker::describe (status.failure);
    }
    else if (playing >= 0)
    {
        text = juce::String::charToString (static_cast<juce::juce_wchar> ('A' + playing)) +
               " plays in place of your layer. Click it again to go back.";
    }
    else if (ready && changed)
    {
        text = "Something has changed since these were made. Generate makes a set with what is set now.";
    }
    else
    {
        text = "Click a layer to hear it. Apply sets Thunder's controls to it, or drag it into your song as audio.";
    }
    hint.setText (text, juce::dontSendNotification);

    const auto name = source.phase == SourcePhase::None ? juce::String ("No melody yet") : source.name;
    if (empty != emptyText || name != sourceName)
    {
        emptyText = empty;
        sourceName = name;
        sheet->repaint();
    }

    // Show WAV in folder, once it is written.
    if (toReveal != nullptr)
    {
        const auto file = processor.getCandidateExport (toReveal);
        if (file.phase == CandidateWorker::ExportPhase::Ready)
            file.file.revealToUser();
        else if (file.phase == CandidateWorker::ExportPhase::Failed && onMessage)
            onMessage ("The WAV couldn't be saved. Check the captures folder in Settings.", true);
        if (file.phase != CandidateWorker::ExportPhase::Writing)
            toReveal = nullptr;
    }
}

} // namespace thunder::ui
