#pragma once

#include "plugin/ui/Keyboard.h"
#include "plugin/ui/components/Controls.h"
#include "plugin/ui/visualiser/LightningView.h"
#include "plugin/ui/visualiser/SourceStrip.h"
#include "plugin/ui/visualiser/SpectrumView.h"
#include "plugin/ui/visualiser/VisualModel.h"
#include "plugin/ui/visualiser/WaveformView.h"

#include <functional>
#include <memory>

namespace thunder::ui
{

// R-VISUALISER (UI.md §8.2): the well's contents. The waveform view (default)
// or the spectrum view, switched by the WAVE | SPECTRUM control in the
// bottom-right corner (half-transparent until the pointer is over it).
// Right-click: time window (1, 2 or 4 bars), Freeze display, Show dry, Show
// grains (UI.md §10.1, §9.19). The editor remembers the view per project and
// the menu's choices for every project.
//
// The source strip (UI.md §16.2) sits across the top while there is a source,
// and while a file is dragged over the window the well shows whether it can be
// dropped as the source.
class VisualiserRegion final
    : public juce::Component
    , public HasContextMenu
{
public:
    // Shift F10 opens the right-click menu (PRD UI-A11Y-003).
    void showContextMenu() override;
    enum class View
    {
        wave,
        spectrum
    };

    struct Options
    {
        int bars = theme::visualiser::defaultBars;
        bool showDry = true;
        bool showGrains = true;
    };

    // Menu items (for tests).
    static constexpr int kMenuBars = 10; // + 1, 2 or 4
    static constexpr int kMenuFreeze = 20;
    static constexpr int kMenuShowDry = 21;
    static constexpr int kMenuShowGrains = 22;

    VisualiserRegion (VisualModel& model, juce::AudioProcessorValueTreeState& apvts);
    ~VisualiserRegion() override;

    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;

    // [MSG] Without calling onViewChosen (the editor sets the remembered view).
    void setView (View newView);
    View getView() const noexcept { return view; }
    void setOptions (const Options& newOptions);

    // [MSG] While a file is dragged over the window (UI.md §16.2).
    enum class DropHint
    {
        none,
        supported,  // "Drop to load as source"
        unsupported // "File type not supported"
    };
    void setDropHint (DropHint hint);
    DropHint getDropHint() const noexcept { return dropHint; }

    SourceStrip& getSourceStrip() noexcept { return sourceStrip; }

    // [MSG] Reduce Motion (UI.md §12.5): no lightning, and still grain dots.
    void setReduceMotion (bool reduce);
    const Options& getOptions() const noexcept { return options; }

    // Set by the editor.
    std::function<void (View)> onViewChosen;
    std::function<void (const Options&)> onOptionsChanged;

    // [MSG] The parts of the visual data it needs now (UiBridge::kFrames …).
    std::uint32_t wantedParts() const noexcept;

    // [MSG] After VisualModel::update: repaints the visible view if it changed.
    void refresh (const VisualModel::Changes& changes, double seconds);

    // [MSG] The right-click menu, and what choosing an item does.
    juce::PopupMenu buildMenu() const;
    void chooseMenuItem (int itemId);

    WaveformView& getWaveform() noexcept { return waveform; }
    SpectrumView& getSpectrum() noexcept { return spectrum; }
    LightningView& getLightning() noexcept { return lightning; }
    SegmentedControl& getViewToggle() noexcept { return toggle; }

private:
    class HoverFade;
    class DropOverlay;

    void chooseView (View newView);

    VisualModel& model;
    WaveformView waveform;
    SpectrumView spectrum;
    LightningView lightning; // over both views (UI.md §12.1)
    SegmentedControl toggle;
    SourceStrip sourceStrip; // over the views and the lightning
    std::unique_ptr<DropOverlay> dropOverlay;
    DropHint dropHint = DropHint::none;
    std::unique_ptr<HoverFade> hoverFade;
    Options options;
    View view = View::wave;
};

} // namespace thunder::ui
