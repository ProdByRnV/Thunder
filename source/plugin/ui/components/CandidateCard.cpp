#include "CandidateCard.h"

#include "plugin/ui/Motion.h"
#include "plugin/ui/theme/ThunderFonts.h"
#include "plugin/ui/theme/ThunderPaint.h"
#include "plugin/ui/theme/ThunderTheme.h"

#include <algorithm>
#include <cmath>

namespace thunder::ui
{

using namespace theme;

namespace
{
const juce::String kDot = juce::String::fromUTF8 (" \xc2\xb7 ");
} // namespace

// ---- Face: everything above the handle and Apply, one button
// ---------------------------------------------------------

class CandidateCard::Face final : public juce::Button
{
public:
    explicit Face (CandidateCard& c)
        : juce::Button ("Layer " + c.letter)
        , card (c)
    {
        setMouseClickGrabsKeyboardFocus (false);
        setWantsKeyboardFocus (true);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            card.showMenu();
        else
            juce::Button::mouseDown (e);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        const auto* c = card.shown.candidate.get();
        auto area = getLocalBounds().reduced (space::s2, 0).withTrimmedTop (space::s2);

        // "A  Haze          48213", or "▶ playing" while it plays.
        auto header = area.removeFromTop (size::candidateHeader);
        g.setFont (fonts::ui (type::body, fonts::Weight::semiBold));
        g.setColour (c != nullptr ? colour::accentPrimary : colour::textDisabled);
        g.drawText (card.letter, header.removeFromLeft (space::s4), juce::Justification::centredLeft);
        if (c != nullptr)
        {
            g.setColour (colour::textPrimary);
            g.drawText (c->sound.character.isEmpty() ? juce::String ("Layer") : c->sound.character, header,
                        juce::Justification::centredLeft);
            if (card.shown.playing)
            {
                g.setColour (colour::accentPrimary);
                g.setFont (fonts::ui (type::caption, fonts::Weight::semiBold));
                g.drawText ("playing", header, juce::Justification::centredRight);
                const auto width = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "playing");
                const auto glyph = static_cast<float> (size::limiterIcon);
                g.fillPath (icons::fitted (icons::arrow (true), header.withTrimmedRight (width + space::s1)
                                                                    .removeFromRight (size::limiterIcon)
                                                                    .toFloat()
                                                                    .withSizeKeepingCentre (glyph, glyph)));
            }
            else
            {
                g.setColour (highlighted ? colour::textPrimary : colour::textSecondary);
                g.setFont (fonts::mono (type::caption));
                g.drawText (generation::seedToText (c->sound.seed), header, juce::Justification::centredRight);
            }
        }

        area.removeFromTop (space::s2);
        paintWave (g, area.removeFromTop (size::candidateWave).toFloat());
        area.removeFromTop (space::s2);

        g.setFont (fonts::ui (type::caption));
        g.setColour (colour::textSecondary);
        const auto uses = c != nullptr           ? describeModules (*c)
                          : card.shown.rendering ? juce::String (juce::roundToInt (100.0f * card.shown.progress)) + "%"
                                                 : juce::String();
        g.drawFittedText (uses, area.removeFromTop (size::candidateSummary), juce::Justification::topLeft, 2, 1.0f);

        if (hasKeyboardFocus (false))
            paint::drawFocusRing (g, getLocalBounds().toFloat().reduced (border::focusOffset + border::width),
                                  radius::sm);
    }

private:
    void paintWave (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        const auto& s = card.shown;
        const auto middle = area.getCentreY();
        const auto width = area.getWidth() / static_cast<float> (size::candidateBars);
        const auto column = [&] (int i, float level)
        {
            const auto h = std::max (border::width, level * area.getHeight());
            return juce::Rectangle<float> (area.getX() + static_cast<float> (i) * width, middle - 0.5f * h,
                                           width - border::width, h);
        };

        if (s.candidate == nullptr)
        {
            // A placeholder: even, grey, lit by the passing light.
            const auto moving = s.rendering && !reduceMotion::isOn();
            for (int i = 0; i < size::candidateBars; ++i)
            {
                const auto at = static_cast<double> (i) / size::candidateBars;
                const auto level = 0.28f + 0.16f * static_cast<float> (std::sin (at * 21.0) * std::sin (at * 9.0));
                g.setColour (colour::borderSubtle);
                g.fillRect (column (i, s.rendering ? level : 0.0f));
                if (moving)
                {
                    const auto distance = std::abs (at - (card.shimmer * 1.4 - 0.2));
                    const auto light = static_cast<float> (std::max (0.0, 1.0 - distance / 0.2));
                    g.setColour (colour::highlight.withAlpha (opacity::shimmer * light));
                    g.fillRect (column (i, level));
                }
            }
            if (s.rendering)
            {
                const auto line = area.withTop (area.getBottom() - size::candidateProgress);
                g.setColour (colour::borderSubtle);
                g.fillRect (line);
                g.setColour (colour::accentPrimary);
                g.fillRect (line.withWidth (line.getWidth() * juce::jlimit (0.0f, 1.0f, s.progress)));
            }
            return;
        }

        // The layer, as tall as its own loudest moment, so quiet ones read too.
        const auto& peaks = s.candidate->peaks;
        const auto loudest = peaks.empty() ? 0.0f : *std::max_element (peaks.begin(), peaks.end());
        const auto played = reduceMotion::isOn() || !s.playing ? -1.0f : s.position;
        for (int i = 0; i < size::candidateBars; ++i)
        {
            const auto from = peaks.size() * static_cast<std::size_t> (i) / size::candidateBars;
            const auto to = peaks.size() * static_cast<std::size_t> (i + 1) / size::candidateBars;
            auto level = 0.0f;
            for (auto p = from; p < to; ++p)
                level = std::max (level, peaks[p]);
            const auto at = (static_cast<float> (i) + 0.5f) / static_cast<float> (size::candidateBars);
            g.setColour (s.playing ? (at <= played || played < 0.0f ? colour::waveLayer : colour::accentPrimaryDim)
                                   : colour::accentPrimary.withAlpha (visualiser::layerFill));
            g.fillRect (column (i, loudest > 0.0f ? level / loudest : 0.0f));
        }
    }

    CandidateCard& card;
};

// ---- Handle: drags the WAV into the DAW (UI.md §16.1)
// -------------------------------------------------------------------

class CandidateCard::Handle final
    : public juce::Component
    , public juce::SettableTooltipClient
{
public:
    explicit Handle (CandidateCard& c)
        : card (c)
    {
        setTitle ("Drag layer " + c.letter + " into your DAW");
        setTooltip ("Drag into your DAW: the layer alone, as a WAV that loops. It is also saved in your captures "
                    "folder.");
        setRepaintsOnMouseActivity (true);
    }

    void paint (juce::Graphics& g) override
    {
        if (!isEnabled())
            g.setColour (colour::textDisabled);
        else
            g.setColour (isMouseOverOrDragging() ? colour::textPrimary : colour::textSecondary);
        g.setFont (fonts::ui (type::body));
        g.drawText (juce::String::fromUTF8 ("\xe2\xa0\xbf Drag"), getLocalBounds(), juce::Justification::centredLeft);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = asked = false;
        if (e.mods.isPopupMenu())
            card.showMenu();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging || e.mods.isPopupMenu() || card.shown.candidate == nullptr)
            return;

        if (!asked)
        {
            if (e.getDistanceFromDragStart() <= size::dragThreshold)
                return;
            // Writing the file takes a moment; keep getting drag events until it is there.
            asked = true;
            if (card.writeFile)
                card.writeFile();
            beginDragAutoRepeat (timing::dragFileCheckMs);
        }

        const auto file = card.getFile ? card.getFile() : juce::File();
        if (!file.existsAsFile())
            return;
        dragging = true;
        beginDragAutoRepeat (0);
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({file.getFullPathName()}, false, this);
    }

    juce::MouseCursor getMouseCursor() override
    {
        return isEnabled() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor;
    }

private:
    void enablementChanged() override { repaint(); }

    CandidateCard& card;
    bool dragging = false;
    bool asked = false;
};

// ---- CandidateCard
// ----------------------------------------------------------------------------------------------------

CandidateCard::CandidateCard (int index)
    : letter (juce::String::charToString (static_cast<juce::juce_wchar> ('A' + index)))
    , face (std::make_unique<Face> (*this))
    , handle (std::make_unique<Handle> (*this))
{
    setTitle ("Layer " + letter);
    face->onClick = [this]
    {
        if (onPlay)
            onPlay();
    };
    apply.setTitle ("Apply layer " + letter);
    apply.onClick = [this]
    {
        if (onApply)
            onApply();
    };
    addAndMakeVisible (*face);
    addAndMakeVisible (*handle);
    addAndMakeVisible (apply);
    setShown ({}, 0.0);
}

CandidateCard::~CandidateCard() = default;

juce::Button& CandidateCard::getPlayButton() noexcept
{
    return *face;
}

juce::String CandidateCard::describeModules (const generation::Candidate& candidate)
{
    juce::StringArray names;
    for (const auto module : generation::kModules)
        if (candidate.sound.sound.isOn (generation::moduleSwitch (module)))
            for (const auto& def : params::kGroupDefs)
                if (def.group == module)
                    names.add (juce::String::fromUTF8 (def.name.data(), static_cast<int> (def.name.size())));
    return names.joinIntoString (kDot);
}

void CandidateCard::setShown (const Shown& s, double seconds)
{
    const auto changed = s.candidate != shown.candidate || s.rendering != shown.rendering ||
                         s.playing != shown.playing || s.applied != shown.applied ||
                         !juce::exactlyEqual (s.progress, shown.progress) ||
                         !juce::exactlyEqual (s.position, shown.position);
    const auto first = face->getDescription().isEmpty() && face->getTooltip().isEmpty();
    const auto otherSound = s.candidate != shown.candidate || s.rendering != shown.rendering || first;
    shown = s;

    if (s.rendering && s.candidate == nullptr && !reduceMotion::isOn())
    {
        shimmer = std::fmod (shimmer + seconds / motion::shimmerSeconds, 1.0);
        face->repaint();
    }
    if (!changed && !otherSound)
        return;

    const auto* c = s.candidate.get();
    if (otherSound)
    {
        face->setEnabled (c != nullptr);
        handle->setEnabled (c != nullptr);
        if (c != nullptr)
        {
            face->setTitle ("Layer " + letter + ", " + c->sound.character);
            face->setTooltip (c->sound.character + ": " + c->sound.about + "\nSeed " +
                              generation::seedToText (c->sound.seed) +
                              "\nClick to hear it in place of your layer, and again to go back. Right-click for more.");
        }
        else
        {
            face->setTitle ("Layer " + letter);
            face->setTooltip (s.rendering ? juce::String ("Being made") : juce::String ("No layer yet"));
        }
    }
    face->setToggleState (s.playing, juce::dontSendNotification);
    apply.setEnabled (c != nullptr && !s.applied);
    apply.setButtonText (s.applied ? "Applied" : "Apply");
    apply.setTooltip (s.applied
                          ? "Thunder's controls are set to this layer"
                          : "Sets Thunder's controls to this layer. Locked modules, your key, the Output panel and "
                            "Perform stay as they are.");
    repaint();
}

void CandidateCard::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (border::width * 0.5f);
    if (shown.playing)
        juce::DropShadow (colour::glowPrimary.withAlpha (glow::subtle.opacity), juce::roundToInt (glow::subtle.blur),
                          {})
            .drawForRectangle (g, getLocalBounds().reduced (space::s1));
    paint::fillRaised (g, bounds, radius::md, colour::bgRaised,
                       shown.playing ? colour::accentPrimary : colour::borderSubtle);
}

void CandidateCard::resized()
{
    auto area = getLocalBounds();
    auto bottom = area.removeFromBottom (size::controlHeight + space::s2).reduced (space::s2, 0);
    bottom.removeFromBottom (space::s2);
    apply.setBounds (bottom.removeFromRight (size::candidateApplyWidth));
    handle->setBounds (bottom.removeFromLeft (size::candidateHandleWidth));
    face->setBounds (area);
}

void CandidateCard::showMenu()
{
    juce::PopupMenu menu;
    menu.addItem (kMenuCopySeed, "Copy seed", shown.candidate != nullptr);
    menu.addItem (kMenuShowFile, "Show WAV in folder", shown.candidate != nullptr);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (face.get()),
                        [safe = juce::Component::SafePointer<CandidateCard> (this)] (int id)
                        {
                            if (safe != nullptr && id != 0)
                                safe->chooseMenuItem (id);
                        });
}

void CandidateCard::chooseMenuItem (int itemId)
{
    if (shown.candidate == nullptr)
        return;
    if (itemId == kMenuCopySeed)
        juce::SystemClipboard::copyTextToClipboard (generation::seedToText (shown.candidate->sound.seed));
    else if (itemId == kMenuShowFile && showFile)
        showFile();
}

} // namespace thunder::ui
