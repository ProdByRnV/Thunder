#pragma once

#include "core/generation/CandidateWorker.h"
#include "plugin/ui/Keyboard.h"
#include "plugin/ui/components/Buttons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace thunder::ui
{

// C-CANDIDATE (UI.md §10.5): one generated layer. Its letter and character,
// its seed, its waveform and the modules it uses; a click plays it in place of
// the layer (again: back to the layer). ⠿ drags it into the DAW as a WAV,
// Apply makes it the plugin's sound. Right-click: Copy seed, Show WAV in folder.
//
// While it renders, the waveform is a placeholder with a light passing over it
// (none under Reduce Motion) and a progress line.
class CandidateCard final
    : public juce::Component
    , public HasContextMenu
{
public:
    // Shift F10 on the card opens its right-click menu (PRD UI-A11Y-003).
    void showContextMenu() override { showMenu(); }
    struct Shown
    {
        std::shared_ptr<const generation::Candidate> candidate; // null while it renders
        float progress = 0.0f;                                  // of rendering
        bool rendering = false;
        bool playing = false;
        float position = -1.0f; // of the playhead (0 … 1); −1 = none
        bool applied = false;   // the plugin's sound is this one
    };

    explicit CandidateCard (int index);
    ~CandidateCard() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

    // [MSG] `seconds` moves the light of a card that is rendering.
    void setShown (const Shown& newShown, double seconds);
    const Shown& getShown() const noexcept { return shown; }

    std::function<void()> onPlay;  // a click on the card
    std::function<void()> onApply; // Apply

    // The WAV: ask for it, and get it once it is complete (else an empty File).
    std::function<void()> writeFile;
    std::function<juce::File()> getFile;
    std::function<void()> showFile; // Show WAV in folder

    juce::Button& getPlayButton() noexcept;
    ThunderButton& getApplyButton() noexcept { return apply; }

    // "Grains · Space · Width": the modules a layer uses.
    static juce::String describeModules (const generation::Candidate& candidate);

    // [MSG] The menu's actions (for tests too).
    static constexpr int kMenuCopySeed = 1;
    static constexpr int kMenuShowFile = 2;
    void showMenu();
    void chooseMenuItem (int itemId);

private:
    class Face;
    class Handle;

    juce::String letter; // "A"
    Shown shown;
    double shimmer = 0.0; // 0 … 1 across the card
    std::unique_ptr<Face> face;
    std::unique_ptr<Handle> handle;
    ThunderButton apply{"Apply"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CandidateCard)
};

} // namespace thunder::ui
