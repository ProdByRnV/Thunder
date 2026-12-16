#pragma once

#include "core/analysis/AnalysisWorker.h"
#include "plugin/ui/components/Buttons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace thunder::ui
{

// The source strip (UI.md §16.2): the top 40 px of the visualiser well while
// there is a source. SOURCE, its name with what Thunder hears in the melody
// under it, its waveform with bar lines, its key, and ✕ to remove it. While
// loading it shows the progress; if loading failed, why.
//
// Bar lines: a captured source knows its tempo and meter; a dropped file
// follows the host's (setHostTempo), starting from the file's first sample.
class SourceStrip final
    : public juce::Component
    , public juce::SettableTooltipClient
{
public:
    SourceStrip();

    // [MSG] What to show. Hidden when there is no source.
    void setStatus (const analysis::AnalysisWorker::SourceStatus& status);
    void setHostTempo (double bpm, int numerator, int denominator);

    // Remove the source (✕).
    std::function<void()> onRemove;

    void paint (juce::Graphics& g) override;
    void resized() override;

    // What the strip says, for tests and screen readers:
    // "melody.wav · 8.0 s · D minor · A3–A#4 · 2.5 notes/s · warm, soft · −18 LUFS".
    juce::String getCaption() const;

    // The melody in a few words: "A3–A#4 · 2.5 notes/s · warm, soft · −18 LUFS".
    // Empty when there is nothing to describe; without notes when there are no
    // clear ones.
    static juce::String describeMelody (const analysis::AnalysisResult& melody);

    // The x positions of the bar lines in the waveform area (for tests).
    std::vector<float> barLinePositions() const;
    juce::Rectangle<int> getWaveArea() const noexcept { return waveArea; }
    IconButton& getRemoveButton() noexcept { return removeButton; }

private:
    double barSeconds() const noexcept;

    analysis::AnalysisWorker::SourceStatus status;
    double hostBpm = 120.0;
    int hostNumerator = 4;
    int hostDenominator = 4;

    IconButton removeButton;
    juce::Rectangle<int> labelArea, nameArea, waveArea, keyArea;
};

} // namespace thunder::ui
