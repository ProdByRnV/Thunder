#include "ModulePanels.h"

#include "core/dsp/shape/ShapeModule.h"
#include "core/dsp/space/SpaceModule.h"
#include "plugin/params/ParameterLayout.h"
#include "plugin/ui/Motion.h"
#include "plugin/ui/ParamHelp.h"
#include "plugin/ui/theme/ThunderFonts.h"
#include "plugin/ui/theme/ThunderIcons.h"
#include "plugin/ui/theme/ThunderTheme.h"

namespace thunder::ui
{

using namespace theme;
using params::ParamId;

namespace
{
juce::Rectangle<int> knobIn (juce::Rectangle<int> cellArea, ThunderKnob::Size s)
{
    const auto preferred = ThunderKnob::preferredBounds (s);
    return cellArea.withSizeKeepingCentre (std::min (cellArea.getWidth(), preferred.getWidth()), preferred.getHeight())
        .withY (cellArea.getY());
}

int knobHeight (ThunderKnob::Size s)
{
    return ThunderKnob::preferredBounds (s).getHeight();
}

// A caption over a control that carries its own name (a dropdown, a display).
void setUpCaption (juce::Label& caption, const juce::String& text)
{
    caption.setText (text, juce::dontSendNotification);
    caption.setFont (fonts::ui (type::label, fonts::Weight::medium));
    caption.setColour (juce::Label::textColourId, colour::textSecondary);
    caption.setJustificationType (juce::Justification::centred);
    caption.setInterceptsMouseClicks (false, false);
    caption.setAccessible (false);
}

// The built-in shapes, then the drawn one.
juce::StringArray shapeTileNames()
{
    juce::StringArray names;
    for (const auto name : params::kShapeTypeNames)
        names.add (juce::String::fromUTF8 (name.data(), static_cast<int> (name.size())));
    names.add ("Custom");
    return names;
}
} // namespace

// ---- ModulePanel
// -------------------------------------------------------------------------------------------------------

ModulePanel::ModulePanel (juce::AudioProcessorValueTreeState& state, const juce::String& titleText, ParamId onParam)
    : apvts (state)
    , title (titleText)
    , toggle (state, onParam)
    , resetButton ("Reset " + titleText, icons::reset())
    , lockButton ("Lock " + titleText, icons::lock (false))
    , moduleOnParam (onParam)
    , onWatcher (state, onParam,
                 [this] (float on)
                 {
                     body.setAlpha (on >= 0.5f ? 1.0f : opacity::disabledBody);
                     repaint();
                 })
{
    setTitle (titleText);
    resetButton.setTooltip ("Reset " + titleText + ": every " + titleText + " control back to its default");
    resetButton.onClick = [this] { resetToDefaults(); };
    lockButton.setTooltip ("Lock " + titleText + ": Generate keeps these settings as they are");
    lockButton.setAccent (colour::accentSecondary);
    lockButton.onClick = [this]
    {
        setLocked (!lockButton.getToggleState());
        if (onLock)
            onLock (lockButton.getToggleState());
    };
    addAndMakeVisible (lockButton);
    addAndMakeVisible (resetButton);
    addAndMakeVisible (toggle);
    addAndMakeVisible (body);
}

ModulePanel::~ModulePanel() = default;

void ModulePanel::resetToDefaults()
{
    const auto group = params::paramDef (moduleOnParam).group;
    for (const auto& def : params::kParamDefs)
    {
        if (def.group != group || def.param == moduleOnParam)
            continue;

        auto& p = parameter (apvts, def.param);
        p.beginChangeGesture();
        p.setValueNotifyingHost (p.getDefaultValue());
        p.endChangeGesture();
    }
    resetMore();
}

void ModulePanel::setLocked (bool shouldBeLocked)
{
    if (lockButton.getToggleState() == shouldBeLocked)
        return;
    lockButton.setToggleState (shouldBeLocked, juce::dontSendNotification);
    lockButton.setIcon (icons::lock (shouldBeLocked));
}

ThunderKnob& ModulePanel::addKnob (ParamId id, const juce::String& label, ThunderKnob::Size s)
{
    auto knob = std::make_unique<ThunderKnob> (apvts, id, label, s);
    auto& ref = *knob;
    body.addAndMakeVisible (ref);
    controls.push_back (std::move (knob));
    return ref;
}

SegmentedControl& ModulePanel::addSegmented (ParamId id, std::vector<int> options, juce::StringArray labels)
{
    auto control = std::make_unique<SegmentedControl> (apvts, id, std::move (options), std::move (labels));
    auto& ref = *control;
    body.addAndMakeVisible (ref);
    controls.push_back (std::move (control));
    return ref;
}

ParamCheckbox& ModulePanel::addCheckbox (ParamId id, const juce::String& label)
{
    auto box = std::make_unique<ParamCheckbox> (apvts, id, label);
    auto& ref = *box;
    body.addAndMakeVisible (ref);
    controls.push_back (std::move (box));
    return ref;
}

ParamChip& ModulePanel::addChip (ParamId id, const juce::String& label, juce::Colour accent)
{
    auto chip = std::make_unique<ParamChip> (apvts, id, label, accent);
    auto& ref = *chip;
    body.addAndMakeVisible (ref);
    controls.push_back (std::move (chip));
    return ref;
}

ParamDropdown& ModulePanel::addDropdown (ParamId id)
{
    auto dropdown = std::make_unique<ParamDropdown> (apvts, id);
    auto& ref = *dropdown;
    body.addAndMakeVisible (ref);
    controls.push_back (std::move (dropdown));
    return ref;
}

void ModulePanel::setTabOrder (std::initializer_list<juce::Component*> inOrder)
{
    int order = 0;
    for (auto* c : inOrder)
        c->setExplicitFocusOrder (++order);
}

juce::Rectangle<int> ModulePanel::cell (juce::Rectangle<int> row, int column, int span)
{
    const auto x = row.getX() + column * (size::moduleColumnWidth + size::moduleGutter);
    const auto w = span * size::moduleColumnWidth + (span - 1) * size::moduleGutter;
    return {x, row.getY(), w, row.getHeight()};
}

void ModulePanel::paint (juce::Graphics& g)
{
    g.fillAll (colour::bgPanel);

    auto header = getLocalBounds().removeFromTop (size::moduleHeaderHeight).reduced (space::s4, 0);
    g.setColour (colour::textPrimary);
    g.setFont (fonts::ui (type::title, fonts::Weight::semiBold).withExtraKerningFactor (type::titleTracking));
    g.drawText (title.toUpperCase(), header, juce::Justification::centredLeft);

    g.setColour (colour::borderSubtle);
    g.drawVerticalLine (getWidth() - 1, 0.0f, static_cast<float> (getHeight()));
}

void ModulePanel::resized()
{
    auto area = getLocalBounds();
    auto header = area.removeFromTop (size::moduleHeaderHeight).reduced (space::s4, 0);
    toggle.setBounds (header.removeFromRight (size::toggleWidth + space::s2)
                          .withSizeKeepingCentre (size::toggleWidth + space::s2, size::controlHeight));
    header.removeFromRight (space::s2);
    resetButton.setBounds (
        header.removeFromRight (size::iconButton).withSizeKeepingCentre (size::iconButton, size::iconButton));
    lockButton.setBounds (
        header.removeFromRight (size::iconButton).withSizeKeepingCentre (size::iconButton, size::iconButton));
    header.removeFromRight (space::s4);

    // What is left after the title, for a panel's header controls.
    const auto titleFont =
        fonts::ui (type::title, fonts::Weight::semiBold).withExtraKerningFactor (type::titleTracking);
    header.removeFromLeft (juce::GlyphArrangement::getStringWidthInt (titleFont, title.toUpperCase()) + space::s6);
    layoutHeader (header);

    body.setBounds (area.reduced (space::s4, 0).withTrimmedBottom (space::s3));
    layoutBody (body.getLocalBounds());
}

// ---- Pitch (UI.md §11.1)
// -----------------------------------------------------------------------------------------------

PitchPanel::PitchPanel (juce::AudioProcessorValueTreeState& state)
    : ModulePanel (state, "Pitch", ParamId::pitchOn)
    , a (addVoice (params::kPitchVoiceA))
    , b (addVoice (params::kPitchVoiceB))
    , mix (addKnob (ParamId::pitchMix, "Mix"))
    , levelB (addKnob (ParamId::pitchBLevel, "Level"))
    , bOn (addCheckbox (ParamId::pitchBOn, "Pitch B"))
    , formants (addCheckbox (ParamId::pitchFormant, "Preserve formants"))
    , modeWatcher (state, ParamId::pitchMode, [this] (float m) { showControlsForMode (a, juce::roundToInt (m)); })
    , modeBWatcher (state, ParamId::pitchBMode, [this] (float m) { showControlsForMode (b, juce::roundToInt (m)); })
    , bOnWatcher (state, ParamId::pitchBOn,
                  [this] (float on)
                  {
                      const auto alpha = on >= 0.5f ? 1.0f : opacity::disabledBody;
                      for (auto* c : std::initializer_list<juce::Component*>{
                               &b.mode, &b.octave, &b.interval, &b.direction, &b.semitones, &b.fine, &levelB})
                          c->setAlpha (alpha);
                  })
{
}

PitchPanel::Voice PitchPanel::addVoice (const params::PitchVoiceIds& ids)
{
    return {addSegmented (ids.mode),      addKnob (ids.octave, "Octave"),       addKnob (ids.interval, "Interval"),
            addSegmented (ids.direction), addKnob (ids.semitones, "Semitones"), addKnob (ids.fine, "Fine")};
}

void PitchPanel::showControlsForMode (const Voice& voice, int mode)
{
    const auto modeIs = [mode] (params::PitchMode m) { return mode == static_cast<int> (params::enumIndex (m)); };
    voice.octave.setVisible (modeIs (params::PitchMode::Octave));
    voice.interval.setVisible (modeIs (params::PitchMode::Interval));
    voice.direction.setVisible (modeIs (params::PitchMode::Interval));
    voice.semitones.setVisible (modeIs (params::PitchMode::Semitone));
    voice.fine.setVisible (modeIs (params::PitchMode::Semitone)); // octaves and intervals are exact
}

// The shift, then what belongs to it (Direction or Fine), then the voice's last knob.
void PitchPanel::layoutVoice (const Voice& voice, ThunderKnob& last, juce::Rectangle<int> row)
{
    const auto s = ThunderKnob::Size::medium;
    const auto knobWidth = ThunderKnob::preferredBounds (s).getWidth();
    const auto first = row.removeFromLeft (knobWidth);
    for (auto* knob : {&voice.octave, &voice.interval, &voice.semitones})
        knob->setBounds (knobIn (first, s));
    last.setBounds (knobIn (row.removeFromRight (knobWidth), s));
    voice.direction.setBounds (row.withSizeKeepingCentre (2 * size::pitchDirectionSegment, size::controlHeight));
    voice.fine.setBounds (knobIn (row, s));
}

void PitchPanel::paint (juce::Graphics& g)
{
    ModulePanel::paint (g);
    g.setColour (colour::borderSubtle);
    g.fillRect (juce::Rectangle<float> (static_cast<float> (dividerX), static_cast<float> (body.getY()), border::width,
                                        static_cast<float> (body.getHeight()))
                    .reduced (0.0f, static_cast<float> (space::s1)));
}

void PitchPanel::layoutBody (juce::Rectangle<int> area)
{
    // Two halves, a voice each, with a line between them.
    auto left = area.removeFromLeft ((area.getWidth() - size::moduleGutter) / 2);
    auto right = area.withTrimmedLeft (size::moduleGutter);
    dividerX = body.getX() + left.getRight() + size::moduleGutter / 2;

    auto row = left.removeFromTop (size::controlHeight);
    a.mode.setBounds (row.withWidth (a.mode.getNumSegments() * size::segmentedSegment));
    row = right.removeFromTop (size::controlHeight);
    b.mode.setBounds (row.removeFromRight (b.mode.getNumSegments() * size::segmentedSegment));
    bOn.setBounds (row.withTrimmedRight (space::s2));

    left.removeFromTop (space::s3);
    right.removeFromTop (space::s3);
    const auto height = knobHeight (ThunderKnob::Size::medium);
    layoutVoice (a, mix, left.removeFromTop (height));
    layoutVoice (b, levelB, right.removeFromTop (height));

    left.removeFromTop (space::s3);
    formants.setBounds (left.removeFromTop (size::controlHeight).withWidth (size::checkboxRowWidth));
}

// ---- Time (§11.2)
// ------------------------------------------------------------------------------------------------------

TimePanel::TimePanel (juce::AudioProcessorValueTreeState& state)
    : ModulePanel (state, "Time", ParamId::timeOn)
    , speed (addSegmented (ParamId::halftimeSpeed))
    , reverse (addSegmented (ParamId::timeReverse))
    , smooth (addKnob (ParamId::halftimeSmooth, "Smooth"))
    , reverseWatcher (state, ParamId::timeReverse,
                      [this] (float r)
                      {
                          // Reverse plays in place of Halftime: its speed has nothing to do.
                          speed.setEnabled (juce::roundToInt (r) == 0);
                      })
{
    setUpCaption (reverseCaption, "REVERSE");
    reverseCaption.setJustificationType (juce::Justification::centredRight);
    body.addAndMakeVisible (reverseCaption);
}

void TimePanel::layoutBody (juce::Rectangle<int> area)
{
    // Halftime's speed, then Reverse with its caption before it.
    auto row = area.removeFromTop (size::controlHeight);
    speed.setBounds (row.withWidth (speed.getNumSegments() * size::segmentedSegment));
    reverseCaption.setBounds (cell (row, 1).withTrimmedRight (space::s2));
    reverse.setBounds (cell (row, 2).withWidth (reverse.getNumSegments() * size::segmentedSegment));
    area.removeFromTop (space::s3);
    smooth.setBounds (
        knobIn (cell (area.removeFromTop (knobHeight (ThunderKnob::Size::medium)), 0), ThunderKnob::Size::medium));
}

// ---- Grains (§11.3)
// ----------------------------------------------------------------------------------------------------

GrainsPanel::GrainsPanel (juce::AudioProcessorValueTreeState& state, const VisualModel& visuals)
    : ModulePanel (state, "Grains", ParamId::grainOn)
    , amount (addKnob (ParamId::grainAmount, "Amount", ThunderKnob::Size::large))
    , grainSize (addKnob (ParamId::grainSize, "Size"))
    , density (addKnob (ParamId::grainDensity, "Density"))
    , position (addKnob (ParamId::grainPosSpread, "Position"))
    , pitchSpread (addKnob (ParamId::grainPitchSpread, "Pitch spread"))
    , panSpread (addKnob (ParamId::grainPanSpread, "Pan spread"))
    , reverse (addKnob (ParamId::grainReverse, "Reverse"))
    , scaleLock (state, ParamId::grainScaleLock, "Scale lock")
    , tempoSync (state, ParamId::grainSync, "Tempo sync")
    , freeze (state, ParamId::grainFreeze, "Freeze", colour::accentPrimary)
    , cloud (visuals, state)
{
    for (juce::Component* c : {static_cast<juce::Component*> (&scaleLock), static_cast<juce::Component*> (&tempoSync),
                               static_cast<juce::Component*> (&freeze)})
        addAndMakeVisible (*c);
    body.addAndMakeVisible (cloud);
}

std::uint32_t GrainsPanel::wantedParts() const noexcept
{
    return UiBridge::kGrains;
}

void GrainsPanel::refresh (const VisualModel::Changes& changes)
{
    if (changes.grains)
        cloud.repaint();
}

void GrainsPanel::layoutHeader (juce::Rectangle<int> area)
{
    const auto checkbox = size::checkboxRowWidth * 2 / 3;
    scaleLock.setBounds (area.removeFromLeft (checkbox).withSizeKeepingCentre (checkbox, size::controlHeight));
    tempoSync.setBounds (area.removeFromLeft (checkbox).withSizeKeepingCentre (checkbox, size::controlHeight));
    area.removeFromLeft (space::s2);
    freeze.setBounds (
        area.removeFromLeft (size::chipWidth).withSizeKeepingCentre (size::chipWidth, size::controlHeight));
}

void GrainsPanel::layoutBody (juce::Rectangle<int> area)
{
    auto row1 = area.removeFromTop (knobHeight (ThunderKnob::Size::large));
    amount.setBounds (knobIn (cell (row1, 0), ThunderKnob::Size::large));
    grainSize.setBounds (knobIn (cell (row1, 1), ThunderKnob::Size::medium));
    density.setBounds (knobIn (cell (row1, 2), ThunderKnob::Size::medium));
    position.setBounds (knobIn (cell (row1, 3), ThunderKnob::Size::medium));

    area.removeFromTop (space::s2);
    auto row2 = area.removeFromTop (knobHeight (ThunderKnob::Size::medium));
    pitchSpread.setBounds (knobIn (cell (row2, 0), ThunderKnob::Size::medium));
    panSpread.setBounds (knobIn (cell (row2, 1), ThunderKnob::Size::medium));
    reverse.setBounds (knobIn (cell (row2, 2), ThunderKnob::Size::medium));
    cloud.setBounds (cell (row2, 3).withSizeKeepingCentre (size::grainCloudWidth, size::grainCloudHeight));
}

// ---- Static (§11.4)
// ----------------------------------------------------------------------------------------------------

StaticPanel::StaticPanel (juce::AudioProcessorValueTreeState& state, const VisualModel& visuals)
    : ModulePanel (state, "Static", ParamId::staticOn)
    , character (addSegmented (ParamId::staticCharacter))
    , amount (addKnob (ParamId::staticAmount, "Amount", ThunderKnob::Size::large))
    , rate (addKnob (ParamId::staticRate, "Rate"))
    , rateSynced (addKnob (ParamId::staticRateSynced, "Rate"))
    , sync (addCheckbox (ParamId::staticSync, "Sync"))
    , syncWatcher (state, ParamId::staticSync,
                   [this] (float on)
                   {
                       // One Rate knob at a time: Hz, or a note value while synced.
                       rate.setVisible (on < 0.5f);
                       rateSynced.setVisible (on >= 0.5f);
                   })
    , trace (visuals, state)
{
    character.setAccent (colour::accentSecondary);
    body.addAndMakeVisible (trace);

    const std::array<std::pair<ParamId, const char*>, 5> chips{{{ParamId::staticTgtPosition, "Position"},
                                                                {ParamId::staticTgtPitch, "Pitch"},
                                                                {ParamId::staticTgtFilter, "Filter"},
                                                                {ParamId::staticTgtPan, "Pan"},
                                                                {ParamId::staticTgtLevel, "Level"}}};
    for (std::size_t i = 0; i < chips.size(); ++i)
        targets[i] = &addChip (chips[i].first, chips[i].second, colour::accentSecondary);
}

void StaticPanel::layoutBody (juce::Rectangle<int> area)
{
    character.setBounds (
        area.removeFromTop (size::controlHeight).withWidth (character.getNumSegments() * size::segmentedSegment));
    area.removeFromTop (space::s3);

    const auto large = ThunderKnob::Size::large;
    auto row = area.removeFromTop (knobHeight (large));
    amount.setBounds (knobIn (cell (row, 0), large));
    rate.setBounds (knobIn (cell (row, 1), ThunderKnob::Size::medium));
    rateSynced.setBounds (rate.getBounds());
    sync.setBounds (cell (row, 2).withSizeKeepingCentre (size::checkboxRowWidth / 2, size::controlHeight));

    // The trace: as wide as the last column allows (UI.md §11.4 asks for 200).
    const auto traceCell = cell (row, 3);
    trace.setBounds (traceCell.withSizeKeepingCentre (std::min (size::staticTraceWidth, traceCell.getWidth()),
                                                      size::staticTraceHeight));

    area.removeFromTop (space::s3);
    auto chipRow = area.removeFromTop (size::controlHeight);
    for (auto* chip : targets)
    {
        chip->setBounds (chipRow.removeFromLeft (size::chipWidth));
        chipRow.removeFromLeft (size::chipGap);
    }
}

void StaticPanel::refresh (const VisualModel::Changes& changes)
{
    if (changes.modules)
        trace.repaint();
}

// ---- Space (§11.5)
// -----------------------------------------------------------------------------------------------------

SpacePanel::SpacePanel (juce::AudioProcessorValueTreeState& state)
    : ModulePanel (state, "Space", ParamId::spaceOn)
    , mode (addSegmented (ParamId::spaceMode))
    , mix (addKnob (ParamId::spaceMix, "Mix"))
    , decay (addKnob (ParamId::spaceDecay, "Decay"))
    , preDelay (addKnob (ParamId::spacePreDelay, "Pre-delay"))
    , preDelayNote (addKnob (ParamId::spacePreDelayNote, "Pre-delay"))
    , preDelaySync (addCheckbox (ParamId::spacePreDelaySync, "Sync"))
    , damping (addKnob (ParamId::spaceDamping, "Damping"))
    , swell (addSegmented (ParamId::spaceSwell))
    , modeWatcher (state, ParamId::spaceMode,
                   [this] (float m)
                   {
                       currentMode = static_cast<params::SpaceMode> (juce::roundToInt (m));
                       decay.refreshValueText();
                   })
    , syncWatcher (state, ParamId::spacePreDelaySync,
                   [this] (float on)
                   {
                       // Milliseconds, or a note value while synced.
                       preDelay.setVisible (on < 0.5f);
                       preDelayNote.setVisible (on >= 0.5f);
                   })
{
    setUpCaption (swellCaption, "REVERSE SWELL");
    swellCaption.setJustificationType (juce::Justification::centredRight);
    body.addAndMakeVisible (swellCaption);

    // Decay reads as the decay time of the current mode (UI.md §11.5).
    decay.setValueFormatter (
        [this] (double percent)
        { return decayText (dsp::SpaceModule::decaySeconds (currentMode, static_cast<float> (percent))); });
}

juce::String SpacePanel::decayText (double seconds)
{
    if (seconds < 9.95)
        return juce::String (seconds, 1) + " s";
    return juce::String (juce::roundToInt (seconds)) + " s";
}

void SpacePanel::layoutBody (juce::Rectangle<int> area)
{
    // The Sync box sits in the mode row, right above the Pre-delay knob.
    auto modeRow = area.removeFromTop (size::controlHeight);
    mode.setBounds (modeRow.withWidth (mode.getNumSegments() * size::segmentedSegment));
    preDelaySync.setBounds (cell (modeRow, 2).withSizeKeepingCentre (size::checkboxRowWidth / 2, size::controlHeight));
    area.removeFromTop (space::s3);

    auto row = area.removeFromTop (knobHeight (ThunderKnob::Size::medium));
    mix.setBounds (knobIn (cell (row, 0), ThunderKnob::Size::medium));
    decay.setBounds (knobIn (cell (row, 1), ThunderKnob::Size::medium));
    preDelay.setBounds (knobIn (cell (row, 2), ThunderKnob::Size::medium));
    preDelayNote.setBounds (preDelay.getBounds());
    damping.setBounds (knobIn (cell (row, 3), ThunderKnob::Size::medium));

    // The reverse swell, under the knobs.
    area.removeFromTop (space::s3);
    auto swellRow = area.removeFromTop (size::controlHeight);
    swellCaption.setBounds (cell (swellRow, 0).withTrimmedRight (space::s2));
    swell.setBounds (cell (swellRow, 1).withWidth (swell.getNumSegments() * size::segmentedSegment));
}

// ---- Tone (§11.6)
// ------------------------------------------------------------------------------------------------------

TonePanel::TonePanel (juce::AudioProcessorValueTreeState& state, const VisualModel& visuals)
    : ModulePanel (state, "Tone", ParamId::toneOn)
    , highPass (addKnob (ParamId::hpFreq, "High-pass"))
    , highPassSlope (addSegmented (ParamId::hpSlope, {}, {"12", "24"}))
    , midFrequency (addKnob (ParamId::toneMidFreq, "Mid freq"))
    , midGain (addKnob (ParamId::toneMidGain, "Mid gain"))
    , lowPass (addKnob (ParamId::lpFreq, "Low-pass"))
    , lowPassSlope (addSegmented (ParamId::lpSlope, {}, {"12", "24"}))
    , curve (visuals, state, true)
{
    body.addAndMakeVisible (curve);
    body.addAndMakeVisible (openSpectrum);
    setTabOrder ({&highPass, &highPassSlope, &midFrequency, &midGain, &lowPass, &lowPassSlope, &curve, &openSpectrum});
    openSpectrum.setTooltip ("Show the spectrum and the filter curve in the visualiser.");
    openSpectrum.onClick = [this]
    {
        if (onOpenSpectrum)
            onOpenSpectrum();
    };
}

void TonePanel::layoutBody (juce::Rectangle<int> area)
{
    // Each column holds two: a knob on the left and its slope (or the second
    // mid knob) on the right.
    auto row = area.removeFromTop (knobHeight (ThunderKnob::Size::medium));
    const auto left = [] (juce::Rectangle<int> c) { return c.removeFromLeft (c.getWidth() / 2); };
    const auto right = [] (juce::Rectangle<int> c) { return c.withTrimmedLeft (c.getWidth() / 2); };
    const auto slope = [] (juce::Rectangle<int> c)
    { return c.withSizeKeepingCentre (size::segmentedSegment, size::controlHeight); };
    const auto medium = ThunderKnob::Size::medium;

    highPass.setBounds (knobIn (left (cell (row, 0)), medium));
    highPassSlope.setBounds (slope (right (cell (row, 0))));
    midFrequency.setBounds (knobIn (left (cell (row, 1)), medium));
    midGain.setBounds (knobIn (right (cell (row, 1)), medium));
    lowPass.setBounds (knobIn (left (cell (row, 2)), medium));
    lowPassSlope.setBounds (slope (right (cell (row, 2))));

    area.removeFromTop (space::s2);
    auto row2 = area.removeFromTop (size::toneCurveHeight);
    curve.setBounds (row2.removeFromLeft (size::toneCurveWidth));
    row2.removeFromLeft (space::s4);
    openSpectrum.setBounds (row2.removeFromLeft (size::dialogButtonWidth * 2)
                                .withSizeKeepingCentre (size::dialogButtonWidth * 2, size::controlHeight));
}

std::uint32_t TonePanel::wantedParts() const noexcept
{
    return UiBridge::kSpectrum; // the curve's spectrum
}

void TonePanel::refresh (const VisualModel::Changes& changes)
{
    if (changes.spectrum)
        curve.repaint();
}

// ---- Width (§11.7)
// -----------------------------------------------------------------------------------------------------

WidthPanel::WidthPanel (juce::AudioProcessorValueTreeState& state, const VisualModel& visuals)
    : ModulePanel (state, "Width", ParamId::widthOn)
    , width (addKnob (ParamId::widthAmount, "Width", ThunderKnob::Size::large))
    , autopan (addCheckbox (ParamId::autopanOn, "Autopan"))
    , autopanRate (addDropdown (ParamId::autopanRate))
    , autopanDepth (addKnob (ParamId::autopanDepth, "Depth"))
    , correlation (visuals.getMeters())
{
    setUpCaption (autopanRateCaption, "RATE");
    body.addAndMakeVisible (autopanRateCaption);
    setUpCaption (correlationCaption, "CORRELATION");
    body.addAndMakeVisible (correlationCaption);
    body.addAndMakeVisible (correlation);
    setTabOrder ({&width, &autopan, &autopanRate, &autopanDepth});
}

void WidthPanel::refresh (const VisualModel::Changes& changes)
{
    if (changes.meters)
        correlation.repaint();
}

void WidthPanel::layoutBody (juce::Rectangle<int> area)
{
    const auto large = ThunderKnob::Size::large;
    const auto medium = ThunderKnob::Size::medium;
    auto row1 = area.removeFromTop (knobHeight (large));
    width.setBounds (knobIn (cell (row1, 0), large));

    // The correlation of the output, larger than the Output panel's (UI.md
    // §11.7 row 3, here beside Width: the body has no third row).
    auto meterArea = cell (row1, 1, 2);
    correlationCaption.setBounds (meterArea.removeFromTop (size::labelHeight));
    correlation.setBounds (meterArea.withSizeKeepingCentre (meterArea.getWidth(), size::correlationMiniHeight));

    // Row 2 (UI.md §11.7): Autopan, its rate and depth.
    area.removeFromTop (space::s2);
    auto row = area.removeFromTop (knobHeight (medium));
    autopan.setBounds (cell (row, 0).withSizeKeepingCentre (size::checkboxRowWidth / 2, size::controlHeight));
    auto rateCell = cell (row, 1);
    autopanRateCaption.setBounds (rateCell.removeFromTop (size::labelHeight));
    autopanRate.setBounds (rateCell.withSizeKeepingCentre (size::rateDropdownWidth, size::controlHeight));
    autopanDepth.setBounds (knobIn (cell (row, 2), medium));
}

// ---- Duck (§11.9)
// ------------------------------------------------------------------------------------------------------

DuckPanel::DuckPanel (juce::AudioProcessorValueTreeState& state, const VisualModel& visuals)
    : ModulePanel (state, "Duck", ParamId::duckOn)
    , mode (addSegmented (ParamId::duckMode))
    , amount (addKnob (ParamId::duckAmount, "Amount"))
    , release (addKnob (ParamId::duckRelease, "Release"))
    , meter (visuals, state)
    , bands (visuals, state)
    , modeWatcher (state, ParamId::duckMode, [this] (float index)
                   { bands.setVisible (juce::roundToInt (index) == static_cast<int> (params::DuckMode::Spectral)); })
    , visualModel (visuals)
{
    setUpCaption (meterCaption, "REDUCTION");
    body.addAndMakeVisible (meterCaption);
    body.addAndMakeVisible (meter);
    body.addChildComponent (bands);
}

void DuckPanel::refresh (const VisualModel::Changes& changes)
{
    const auto reduction = meter.getValueText();
    if (changes.modules && reduction != shownReduction)
    {
        shownReduction = reduction;
        meter.repaint();
    }
    const auto& now = visualModel.getActivity().duckBands;
    if (changes.modules && now != shownBands)
    {
        shownBands = now;
        bands.repaint();
    }
}

void DuckPanel::layoutBody (juce::Rectangle<int> area)
{
    mode.setBounds (
        area.removeFromTop (size::controlHeight).withWidth (mode.getNumSegments() * size::segmentedSegment));
    area.removeFromTop (space::s3);

    const auto medium = ThunderKnob::Size::medium;
    auto row = area.removeFromTop (knobHeight (medium));
    amount.setBounds (knobIn (cell (row, 0), medium));
    release.setBounds (knobIn (cell (row, 1), medium));

    auto meterArea = cell (row, 2, 2);
    meterCaption.setBounds (meterArea.removeFromTop (size::labelHeight));
    meter.setBounds (meterArea.withSizeKeepingCentre (meterArea.getWidth(), size::reductionMeterHeight));

    area.removeFromTop (space::s3);
    bands.setBounds (area.removeFromTop (size::duckBandsHeight).withWidth (size::duckBandsWidth));
}

// ---- Shape (§11.8)
// -----------------------------------------------------------------------------------------------------

ShapePanel::ShapePanel (juce::AudioProcessorValueTreeState& state, const VisualModel& visuals, ShapeCurveAccess curve)
    : ModulePanel (state, "Shape", ParamId::shapeOn)
    , picker ("Shape", shapeTileNames(), [this] (int tile) { choose (tile); })
    , rate (addDropdown (ParamId::shapeRate))
    , depth (addKnob (ParamId::shapeDepth, "Depth"))
    , smooth (addKnob (ParamId::shapeSmooth, "Smooth"))
    , display (visuals, state)
    , drawing (visuals, state)
    , access (std::move (curve))
    , typeWatcher (state, ParamId::shapeType, [this] (float) { showChoice(); })
    , customWatcher (state, ParamId::shapeCustom, [this] (float) { showChoice(); })
    , depthWatcher (state, ParamId::shapeDepth, [this] (float) { repaintDisplays(); })
    , smoothWatcher (state, ParamId::shapeSmooth, [this] (float) { repaintDisplays(); })
    , visualModel (visuals)
{
    // The picker stands for two parameters: which built-in shape, and whether
    // the drawn one plays instead.
    picker.setComponentID (paramIdString (ParamId::shapeType));
    picker.setDescription (help::describe (ParamId::shapeType));
    picker.setTooltip (help::name (ParamId::shapeType) + ": " + help::describe (ParamId::shapeType));
    picker.getSegment (kCustom).setComponentID (paramIdString (ParamId::shapeCustom));
    picker.getSegment (kCustom).setDescription (help::describe (ParamId::shapeCustom));
    picker.setOptionPainter ([this] (juce::Graphics& g, int tile, juce::Rectangle<float> area, juce::Colour ink)
                             { paintTile (g, tile, area, ink); });
    body.addAndMakeVisible (picker);
    body.addChildComponent (display);
    body.addChildComponent (drawing);

    drawing.getCurve = access.get;
    drawing.setCurve = [this] (const params::ShapeCurve& c)
    {
        access.set (c);
        shownVersion = access.getVersion();
        picker.repaint(); // its tile
    };
    drawing.onDrawn = access.onDrawn;
    collectCurve();

    setUpCaption (rateCaption, "RATE");
    body.addAndMakeVisible (rateCaption);
    setUpCaption (
        drawingHint,
        "Click to add a point, drag to move it. Drag a ring to bend its line. Double-click "
        "removes a point. Hold Shift to place points freely. Right-click to start from a built-in shape or undo.");
    drawingHint.setJustificationType (juce::Justification::topLeft);
    drawingHint.setMinimumHorizontalScale (1.0f);
    body.addChildComponent (drawingHint);
    showChoice();
}

void ShapePanel::choose (int tile)
{
    const auto custom = tile == kCustom;
    if (!custom)
        setParameterThroughHost (apvts, params::paramDef (ParamId::shapeType), static_cast<float> (tile));
    setParameterThroughHost (apvts, params::paramDef (ParamId::shapeCustom), custom ? 1.0f : 0.0f);
}

void ShapePanel::showChoice()
{
    const auto custom = parameter (apvts, ParamId::shapeCustom).getValue() >= 0.5f;
    const auto* type = apvts.getRawParameterValue (paramIdString (ParamId::shapeType));
    picker.setSelectedOption (custom ? kCustom : juce::roundToInt (type->load()));
    display.setVisible (!custom);
    drawing.setVisible (custom);
    drawingHint.setVisible (custom);
    repaintDisplays();
}

void ShapePanel::repaintDisplays()
{
    display.repaint();
    drawing.repaint();
}

void ShapePanel::collectCurve()
{
    const auto version = access.getVersion();
    if (version == shownVersion)
        return;
    shownVersion = version;
    drawing.curveChanged();
    picker.repaint();
}

void ShapePanel::resetMore()
{
    drawing.startOver();
}

// A tile draws its curve over one cycle (full level at the top).
void ShapePanel::paintTile (juce::Graphics& g, int tile, juce::Rectangle<float> area, juce::Colour ink) const
{
    const auto steps = std::max (2, static_cast<int> (area.getWidth()) * 2);

    juce::Path curve;
    for (int i = 0; i <= steps; ++i)
    {
        // Just inside the cycle at the end, so a curve that resets at the next
        // cycle shows its last value.
        const auto phase = std::min (static_cast<double> (i) / steps, 0.9999);
        const auto level = tile == kCustom ? drawing.getShownCurve().levelAt (phase)
                                           : dsp::ShapeModule::shapeAt (static_cast<params::ShapeType> (tile), phase);
        const auto x = area.getX() + area.getWidth() * static_cast<float> (i) / static_cast<float> (steps);
        const auto y = area.getBottom() - area.getHeight() * level;
        if (i == 0)
            curve.startNewSubPath (x, y);
        else
            curve.lineTo (x, y);
    }

    g.setColour (ink);
    g.strokePath (curve, juce::PathStrokeType (size::shapeThumbStroke, juce::PathStrokeType::mitered));
}

void ShapePanel::refresh (const VisualModel::Changes& changes)
{
    collectCurve(); // a preset, a project or a layer may have brought another

    // The playhead moves only while the song does (or Shape counts its own time).
    const auto& activity = visualModel.getActivity();
    if (changes.modules && !reduceMotion::isOn() &&
        (!juce::exactlyEqual (activity.shapePhase, shownPhase) || !juce::exactlyEqual (activity.shapeGain, shownGain)))
    {
        shownPhase = activity.shapePhase;
        shownGain = activity.shapeGain;
        repaintDisplays();
    }
}

void ShapePanel::layoutBody (juce::Rectangle<int> area)
{
    // The shape over one cycle on the right, the whole height: room to draw.
    const auto right = area.removeFromRight (size::shapeDisplayWidth);
    display.setBounds (right);
    drawing.setBounds (right);

    const auto tile = size::shapeThumbWidth + 2 * space::s1;
    area.setWidth (picker.getNumSegments() * tile);
    picker.setBounds (area.removeFromTop (size::shapeThumbHeight + 2 * space::s1));
    area.removeFromTop (space::s3);

    const auto medium = ThunderKnob::Size::medium;
    auto row = area.removeFromTop (knobHeight (medium));
    const auto column = row.getWidth() / 3;

    // The dropdown lines up with the knobs' dials, its caption with their labels.
    auto rateCell = row.removeFromLeft (column);
    rateCaption.setBounds (rateCell.removeFromTop (size::labelHeight));
    rate.setBounds (rateCell.withSizeKeepingCentre (size::rateDropdownWidth, size::controlHeight));

    depth.setBounds (knobIn (row.removeFromLeft (column), medium));
    smooth.setBounds (knobIn (row, medium));

    area.removeFromTop (space::s3);
    drawingHint.setBounds (area);
}

} // namespace thunder::ui
