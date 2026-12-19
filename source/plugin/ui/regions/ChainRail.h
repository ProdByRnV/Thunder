#pragma once

#include "core/params/ChainOrder.h"
#include "plugin/ui/Keyboard.h"
#include "plugin/ui/ParamUi.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace thunder::ui
{

// R-CHAIN (UI.md §8.3) as the v0.5 "plain buttons" version: IN, one node per
// module in processing order, OUT, on a wire. Clicking a node shows that
// module; its dot switches the module on or off (§9.3).
//
// The seven audio modules can be put in any order (FR-CORE-010; PRD DEC-090):
// drag one along the rail, or press Ctrl (⌘) with ← or → on it; Shift F10 or a
// right-click offers Move earlier, Move later and Reset order. Their nodes sit
// in the chain's order in the rail's places (each place carries its
// `chainSlot` parameter), around Static, which keeps its place (it moves other
// modules' values rather than processing the sound), and Duck, which is always
// last. ← and → move between the nodes.
class ChainRail final
    : public juce::Component
    , public HasContextMenu
{
public:
    struct Module
    {
        juce::String name;
        params::ParamId onParam;
        std::optional<params::ChainModule> inChain = {}; // one of the seven that can move
    };

    ChainRail (juce::AudioProcessorValueTreeState& apvts, std::vector<Module> modules);
    ~ChainRail() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

    std::function<void (int)> onSelect;
    void setSelected (int index);
    int getSelected() const noexcept { return selected; }

    // [MSG] As a click on node `index`'s body or dot would.
    void clickNode (int index);
    void clickDot (int index);

    // [MSG] The order (as the host's slots hold it), and changing it through
    // the host (one change per slot that moves).
    params::ChainOrder getOrder() const noexcept { return order; }
    void setOrder (const params::ChainOrder& newOrder);
    void resetOrder() { setOrder (params::kUsualChainOrder); }
    // [MSG] Moves node `index`'s module `places` along the chain (−1 earlier, +1 later).
    void moveModule (int index, int places);
    // [MSG] Node `index` dragged to `x` (in the rail) and let go: its module
    // takes the place nearest there.
    void dropModule (int index, float x);
    // The nodes, left to right (node indices).
    std::vector<int> getDisplayOrder() const;
    juce::Component& getNode (int index);

    void showContextMenu() override;

private:
    class Node;

    void orderChanged();
    void focusNeighbour (int index, int step);

    juce::AudioProcessorValueTreeState& apvts;
    std::vector<std::unique_ptr<Node>> nodes;
    std::vector<std::unique_ptr<ParameterWatcher>> slotWatchers;
    params::ChainOrder order = params::kUsualChainOrder;
    int selected = 0;

    JUCE_DECLARE_NON_COPYABLE (ChainRail)
};

} // namespace thunder::ui
