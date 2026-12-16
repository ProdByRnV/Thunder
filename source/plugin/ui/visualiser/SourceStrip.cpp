#include "SourceStrip.h"

#include "plugin/ui/components/KeyBadge.h"
#include "plugin/ui/theme/ThunderFonts.h"
#include "plugin/ui/theme/ThunderTheme.h"

namespace thunder::ui
{

using namespace theme;
using Phase = analysis::AnalysisWorker::SourcePhase;

namespace
{
// Where the words change (brightness in Hz, attack sharpness 0–1).
constexpr float kWarmFromHz = 600.0f;
constexpr float kBrightFromHz = 1800.0f;
constexpr float kFirmFrom = 0.35f;
constexpr float kSharpFrom = 0.70f;

// "A#4": octaves as in scientific pitch notation (A4 = 440 Hz).
juce::String noteName (int note)
{
    return juce::String (std::string (params::kKeyRootNames[static_cast<std::size_t> (note % 12)])) +
           juce::String (note / 12 - 1);
}

juce::String brightnessWord (float hz)
{
    return hz < kWarmFromHz ? "dark" : hz < kBrightFromHz ? "warm" : "bright";
}

juce::String attackWord (float sharpness)
{
    return sharpness < kFirmFrom ? "soft" : sharpness < kSharpFrom ? "firm" : "sharp";
}

juce::String loudnessText (float lufs)
{
    const auto rounded = juce::roundToInt (lufs);
    return (rounded < 0 ? juce::String::fromUTF8 ("\xe2\x88\x92") : juce::String()) +
           juce::String (std::abs (rounded)) + " LUFS";
}

juce::String melodyTooltip (const analysis::AnalysisResult& m)
{
    if (!m.valid)
        return {};
    juce::String text = "What Thunder hears in this source: ";
    if (m.hasRegister)
        text += "notes from " + noteName (m.lowNote) + " to " + noteName (m.highNote) + ", ";
    return text + juce::String (m.notesPerSecond, 1) + " notes or chords a second, a " +
           brightnessWord (m.brightnessHz) + " tone with " + attackWord (m.attackSharpness) + " attacks, at " +
           loudnessText (m.loudnessLufs) + ".";
}
} // namespace

SourceStrip::SourceStrip()
    : removeButton ("Remove the source", icons::close())
{
    setTitle ("Source");
    removeButton.onClick = [this]
    {
        if (onRemove)
            onRemove();
    };
    addAndMakeVisible (removeButton);
    setVisible (false);
}

void SourceStrip::setStatus (const analysis::AnalysisWorker::SourceStatus& newStatus)
{
    status = newStatus;
    setVisible (status.phase != Phase::None);
    setDescription (getCaption());
    setTooltip (status.phase == Phase::Ready && status.buffer != nullptr ? melodyTooltip (status.buffer->melody)
                                                                         : juce::String());
    repaint();
}

void SourceStrip::setHostTempo (double bpm, int numerator, int denominator)
{
    if (bpm <= 0.0 || numerator <= 0 || denominator <= 0)
        return;
    if (juce::exactlyEqual (bpm, hostBpm) && numerator == hostNumerator && denominator == hostDenominator)
        return;
    hostBpm = bpm;
    hostNumerator = numerator;
    hostDenominator = denominator;
    if (status.buffer != nullptr && status.buffer->bpm <= 0.0)
        repaint (waveArea);
}

double SourceStrip::barSeconds() const noexcept
{
    const auto* b = status.buffer.get();
    const auto known = b != nullptr && b->bpm > 0.0;
    const auto bpm = known ? b->bpm : hostBpm;
    const auto quarters =
        known ? b->timeSigNumerator * 4.0 / b->timeSigDenominator : hostNumerator * 4.0 / hostDenominator;
    return quarters * 60.0 / bpm;
}

juce::String SourceStrip::getCaption() const
{
    const auto dot = juce::String::fromUTF8 (" \xc2\xb7 ");
    switch (status.phase)
    {
        case Phase::None:
            return {};
        case Phase::Loading:
            if (status.progress >= 1.0f)
                return status.name + dot + "Analysing";
            return status.name + dot + "Loading " + juce::String (juce::roundToInt (status.progress * 100.0f)) + "%";
        case Phase::Failed:
            return status.name + dot + source::describe (status.error);
        case Phase::Ready:
            break;
    }

    const auto& b = *status.buffer;
    auto text = status.name + dot +
                (b.fromCapture && b.bars > 0 ? juce::String (b.bars) + (b.bars == 1 ? " bar" : " bars")
                                             : juce::String (b.getSeconds(), 1) + " s");
    if (b.melody.key.valid)
        text += dot + KeyBadge::keyName (b.melody.key);
    if (b.melody.valid)
        text += dot + describeMelody (b.melody);
    return text;
}

juce::String SourceStrip::describeMelody (const analysis::AnalysisResult& melody)
{
    if (!melody.valid)
        return {};
    const auto dot = juce::String::fromUTF8 (" \xc2\xb7 ");
    juce::String text;
    if (melody.hasRegister)
        text = noteName (melody.lowNote) +
               (melody.highNote > melody.lowNote ? juce::String::fromUTF8 ("\xe2\x80\x93") + noteName (melody.highNote)
                                                 : juce::String()) +
               dot;
    return text + juce::String (melody.notesPerSecond, 1) + " notes/s" + dot + brightnessWord (melody.brightnessHz) +
           ", " + attackWord (melody.attackSharpness) + dot + loudnessText (melody.loudnessLufs);
}

std::vector<float> SourceStrip::barLinePositions() const
{
    std::vector<float> lines;
    if (status.buffer == nullptr || waveArea.isEmpty())
        return lines;

    const auto seconds = status.buffer->getSeconds();
    const auto bar = barSeconds();
    if (seconds <= 0.0 || bar <= 0.0)
        return lines;

    const auto offset = static_cast<double> (status.buffer->gridOffsetSamples) / status.buffer->sampleRate;
    // At most one line every 4 px: otherwise every fourth bar.
    const auto step = bar * (waveArea.getWidth() * bar / seconds < 4.0 ? 4.0 : 1.0);
    for (auto t = offset; t < seconds; t += step)
        lines.push_back (static_cast<float> (waveArea.getX()) +
                         static_cast<float> (t / seconds) * static_cast<float> (waveArea.getWidth()));
    return lines;
}

void SourceStrip::resized()
{
    auto area = getLocalBounds().reduced (space::s3, 0);
    removeButton.setBounds (
        area.removeFromRight (size::iconButton).withSizeKeepingCentre (size::iconButton, size::iconButton));
    area.removeFromRight (space::s2);
    labelArea = area.removeFromLeft (space::s7 + space::s2);
    nameArea = area.removeFromLeft (visualiser::sourceNameWidth);
    keyArea = area.removeFromRight (visualiser::sourceKeyWidth);
    area.removeFromRight (space::s2);
    waveArea = area.reduced (0, space::s2);
}

void SourceStrip::paint (juce::Graphics& g)
{
    g.setColour (colour::bgPanel.withAlpha (visualiser::sourceStripOpacity));
    g.fillRect (getLocalBounds());
    g.setColour (colour::borderSubtle);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, static_cast<float> (getWidth()));

    g.setColour (colour::textSecondary);
    g.setFont (fonts::ui (type::label, fonts::Weight::semiBold).withExtraKerningFactor (type::labelTracking));
    g.drawText ("SOURCE", labelArea, juce::Justification::centredLeft);

    g.setColour (status.phase == Phase::Failed ? colour::stateError : colour::textPrimary);
    g.setFont (fonts::ui (type::body));
    auto text = nameArea.reduced (space::s1, 0);
    if (status.phase == Phase::Ready && status.buffer != nullptr && status.buffer->melody.valid)
    {
        // The name, and what the melody is like under it.
        text = text.reduced (0, space::s1);
        const auto readout = text.removeFromBottom (text.getHeight() / 2);
        g.drawFittedText (status.name, text, juce::Justification::centredLeft, 1);
        g.setColour (colour::textSecondary);
        g.setFont (fonts::ui (type::caption));
        g.drawFittedText (describeMelody (status.buffer->melody), readout, juce::Justification::centredLeft, 1);
    }
    else
    {
        g.drawFittedText (status.name, text, juce::Justification::centredLeft, 1);
    }

    const auto wave = waveArea.toFloat();
    if (status.phase == Phase::Loading)
    {
        // Progress, like the capture chip's.
        const auto track = wave.withSizeKeepingCentre (wave.getWidth(), static_cast<float> (space::s1));
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (track, radius::sm);
        g.setColour (colour::accentPrimaryDim);
        g.fillRoundedRectangle (track.withWidth (track.getWidth() * status.progress), radius::sm);
        g.setColour (colour::textSecondary);
        g.setFont (fonts::ui (type::caption));
        g.drawText (status.progress >= 1.0f ? "Analysing" : "Loading", keyArea, juce::Justification::centredRight);
        return;
    }

    if (status.phase == Phase::Failed) // why
    {
        g.setColour (colour::stateError);
        g.setFont (fonts::ui (type::caption));
        g.drawFittedText (source::describe (status.error), waveArea.withRight (keyArea.getRight()),
                          juce::Justification::centredLeft, 2);
        return;
    }

    if (status.buffer == nullptr)
        return;

    // The waveform: one bar per pixel column, mirrored about the centre.
    const auto& peaks = status.buffer->peaks;
    if (!peaks.empty() && wave.getWidth() > 0.0f)
    {
        juce::Path shape;
        const auto columns = static_cast<int> (wave.getWidth());
        const auto mid = wave.getCentreY();
        const auto half = wave.getHeight() * 0.5f;
        for (int x = 0; x < columns; ++x)
        {
            const auto from = static_cast<std::size_t> (x) * peaks.size() / static_cast<std::size_t> (columns);
            const auto to = std::max (from + 1, static_cast<std::size_t> (x + 1) * peaks.size() /
                                                    static_cast<std::size_t> (columns));
            float peak = 0.0f;
            for (auto i = from; i < std::min (to, peaks.size()); ++i)
                peak = std::max (peak, peaks[i]);
            const auto h = std::max (0.5f, std::min (1.0f, peak) * half);
            shape.addRectangle (wave.getX() + static_cast<float> (x), mid - h, 1.0f, 2.0f * h);
        }
        g.setColour (colour::waveDryEdge);
        g.fillPath (shape);
    }

    g.setColour (colour::borderStrong);
    for (const auto x : barLinePositions())
        g.drawVerticalLine (juce::roundToInt (x), wave.getY(), wave.getBottom());

    if (const auto& key = status.buffer->melody.key; key.valid)
    {
        g.setColour (colour::textSecondary);
        g.setFont (fonts::ui (type::caption));
        g.drawText (KeyBadge::keyName (key) + " " + juce::String (juce::roundToInt (key.confidence * 100.0f)) + "%",
                    keyArea, juce::Justification::centredRight);
    }
}

} // namespace thunder::ui
