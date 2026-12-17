#pragma once

#include "core/generation/Workbench.h"
#include "plugin/ui/components/Buttons.h"
#include "plugin/ui/components/CandidateCard.h"
#include "plugin/ui/components/Controls.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>

namespace thunder
{
class ThunderProcessor;
}

namespace thunder::ui
{

// The Generate panel (UI.md §10.5; PRD FR-GEN-003…010): slides up over the
// module and Output panels, so the visualiser stays in view.
//
//   GENERATE  tune.wav          INTENSITY ──●── 60%   SEED [48213] ⧉   ✕
//   [ A ] [ B ] [ C ] [ D ]     [Generate] [Re-roll]
//                               [In context | Solo]  ↶ ↷
//   LOCK  (Pitch) (Time) (Grains) …
//
// - Generate makes four layers with the settings shown; Re-roll does with a new
//   seed. Cancel stops either.
// - A click on a card plays it in place of the layer. While another set is
//   made, undone or redone, the same card goes on with its new layer.
// - Closing the panel goes back to the live layer.
//
// Message thread only. The editor's frame timer calls refresh().
class GeneratePanel final : public juce::Component
{
public:
    static constexpr int kNumCards = generation::CandidateWorker::kDefaultCount;

    explicit GeneratePanel (ThunderProcessor& processor);
    ~GeneratePanel() override; // back to the live layer

    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;

    // [MSG] One frame: the progress, the candidates, the playhead, the slide.
    // `showing` = the window is visible; hiding it goes back to the live layer.
    void refresh (double seconds, bool showing);

    // [MSG] Slides it away, then calls onClosed.
    void close();
    bool isFullyOpen() const noexcept { return !closing && slide >= 1.0; }

    std::function<void()> onClosed;
    std::function<void (const juce::String& text, bool isError)> onMessage;

    // [MSG] What the buttons do.
    void generate();
    void reroll();
    void cancel();
    void undo();
    void redo();
    void play (int card); // again: back to the live layer
    void apply (int card);
    void copySeed() const;
    bool enterSeed (const juce::String& text); // false if it isn't a seed

    CandidateCard& getCard (int index) { return *cards[static_cast<std::size_t> (index)]; }
    ThunderButton& getGenerateButton() noexcept { return generateButton; }
    ThunderButton& getRerollButton() noexcept { return rerollButton; }
    ThunderButton& getCancelButton() noexcept { return cancelButton; }
    IconButton& getUndoButton() noexcept { return undoButton; }
    IconButton& getRedoButton() noexcept { return redoButton; }
    juce::Slider& getIntensity() noexcept { return intensity; }
    juce::TextEditor& getSeedField() noexcept { return seedField; }
    SegmentedControl& getListenControl() noexcept { return listen; }
    juce::Button& getLock (params::Group module);
    juce::String getHint() const { return hint.getText(); }
    juce::String getEmptyText() const { return emptyText; }
    int getPlayingCard() const noexcept { return playing; }

private:
    class Sheet;
    class LockChip;

    // "──●──"
    class IntensitySlider final : public juce::Slider
    {
    public:
        IntensitySlider();
        void paint (juce::Graphics& g) override;
    };

    void layOut();
    void showSettings (const generation::SetSettings& settings);
    void followPlaying (const generation::Workbench::Status& status);
    void commitSeed (bool thenGenerate);
    void stopPlaying();

    ThunderProcessor& processor;

    std::unique_ptr<Sheet> sheet; // everything, moved as one while it slides
    std::array<std::unique_ptr<CandidateCard>, static_cast<std::size_t> (kNumCards)> cards;
    IntensitySlider intensity;
    juce::Label intensityValue;
    juce::TextEditor seedField;
    IconButton copyButton, closeButton, undoButton, redoButton;
    ThunderButton generateButton{"Generate"}, rerollButton{"Re-roll"}, cancelButton{"Cancel"};
    SegmentedControl listen;
    std::array<std::unique_ptr<LockChip>, generation::kModules.size()> locks;
    juce::Label hint;

    double slide = 0.0; // 0 = away, 1 = open
    bool closing = false;
    int playing = -1; // the card being heard

    juce::String sourceName;
    juce::String emptyText;                                // in place of the cards, when there are none to show
    std::shared_ptr<const generation::Candidate> toReveal; // Show WAV in folder, once it is written

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GeneratePanel)
};

} // namespace thunder::ui
