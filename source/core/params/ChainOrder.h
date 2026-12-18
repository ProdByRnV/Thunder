#pragma once

#include "ParamSnapshot.h"

#include <array>

namespace thunder::params
{

// The order of the seven audio modules (FR-CORE-010; PRD DEC-088), from the
// seven `chainSlot` parameters: the module in each place of the chain.
using ChainOrder = std::array<ChainModule, 7>;

// The usual order (DEC-005): Pitch, Time, Grains, Space, Tone, Width, Shape.
inline constexpr ChainOrder kUsualChainOrder{ChainModule::Pitch, ChainModule::Time,  ChainModule::Grains,
                                             ChainModule::Space, ChainModule::Tone,  ChainModule::Width,
                                             ChainModule::Shape};

inline constexpr std::array<ParamId, 7> kChainSlots{ParamId::chainSlot1, ParamId::chainSlot2, ParamId::chainSlot3,
                                                    ParamId::chainSlot4, ParamId::chainSlot5, ParamId::chainSlot6,
                                                    ParamId::chainSlot7};

// [RT] The order the slots give. A module named twice (only a hand-edited file
// can do that) counts where it first comes; the ones left out follow in the
// usual order, so the result always has each module once.
inline ChainOrder chainOrderOf (const ParamSnapshot& p) noexcept
{
    ChainOrder order{};
    std::array<bool, 7> placed{};
    std::size_t count = 0;
    for (const auto slot : kChainSlots)
    {
        const auto m = p.getChoice<ChainModule> (slot);
        if (const auto i = enumIndex (m); i < placed.size() && !placed[i])
        {
            placed[i] = true;
            order[count++] = m;
        }
    }
    for (const auto m : kUsualChainOrder)
        if (!placed[enumIndex (m)])
            order[count++] = m;
    return order;
}

// Writes `order` into the slots of `p`.
inline void setChainOrder (ParamSnapshot& p, const ChainOrder& order) noexcept
{
    for (std::size_t i = 0; i < order.size(); ++i)
        p.set (kChainSlots[i], static_cast<float> (enumIndex (order[i])));
}

} // namespace thunder::params
