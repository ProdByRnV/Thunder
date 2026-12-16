#pragma once

#include "Features.h"

#include "core/params/ParamDefs.h"

#include <juce_core/juce_core.h>

#include <array>
#include <optional>
#include <utility>
#include <vector>

// The rules that turn a melody into a layer (PRD FR-GEN-002): data, so they can
// be tuned without touching code. The built-in set is assets/generation/rules.json.
//
//   {
//     "version": 1,
//     "defaults":   { "<parameter>": <value>, … },            for every character
//     "follow":     { "<parameter>": { "<feature>": x, … } }, how values follow the melody
//     "characters": [ { "name", "about", "weight", "needs", "needsKey", "core", "settings" }, … ]
//   }
//
// A value is one of
//   62, true, "Cloud"                       fixed (real units; choices by name)
//   { "subtle": [a, b], "strong": [c, d] }  anywhere in a range that moves from the first at
//                                           Intensity 0 to the second at 100%
//   { "chance": [a, b] }                    a switch: how likely it is on, at 0 and at 100%
//   { "pick": { "Cloud": w, "Plate": w } }  one of these, by weight
// and one in braces may add "needsKey": true: used only when the key set in
// Thunder fits the melody.
//
// A weight is a number, or { "base": b, "intensity": i, "<feature>": x, … }:
// b + i × Intensity + x × feature (−1 … 1), never below 0.
//
// "follow" moves a range by x of the control's whole travel at feature = 1.
//
// A character is picked by its weight, provided its "needs" are met (each
// feature at least that high) and no module in its "core" is locked. Its
// settings replace the defaults; a parameter neither names gets its normal
// default value.
//
// Only the modules' parameters can be set: never the output, the key or the
// performance controls, which belong to the user.

namespace thunder::generation
{

// The chain's modules: what the generator sets and the user can lock (PRD FR-GEN-005).
inline constexpr std::array<params::Group, 9> kModules{
    params::Group::Pitch, params::Group::Time,  params::Group::Grains, params::Group::Static, params::Group::Space,
    params::Group::Tone,  params::Group::Width, params::Group::Shape,  params::Group::Duck};

constexpr std::optional<std::size_t> moduleIndex (params::Group group) noexcept
{
    for (std::size_t i = 0; i < kModules.size(); ++i)
        if (kModules[i] == group)
            return i;
    return std::nullopt;
}

struct Weight
{
    double base = 0.0;
    double intensity = 0.0;
    std::array<double, kFeatureNames.size()> features{};

    double at (double amount, const Features& melody) const noexcept;
};

struct ValueRule
{
    enum class Kind
    {
        fixed,
        range,
        chance,
        pick
    };

    Kind kind = Kind::fixed;
    bool needsKey = false;
    float fixed = 0.0f;
    std::array<float, 2> subtle{}, strong{};     // range
    std::array<double, 2> chance{};              // at Intensity 0 and 100%
    std::vector<std::pair<float, Weight>> picks; // option index, weight
};

using ValueRules = std::array<std::optional<ValueRule>, params::kNumParams>;

struct Character
{
    juce::String name;
    juce::String about;
    Weight weight;
    std::array<std::optional<double>, kFeatureNames.size()> needs{};
    bool needsKey = false;
    std::vector<std::size_t> core; // indices into kModules
    ValueRules settings{};
};

struct RuleSet
{
    ValueRules defaults{};
    std::array<std::array<double, kFeatureNames.size()>, params::kNumParams> follow{};
    std::vector<Character> characters;

    // Reads and checks rules. Anything wrong (an unknown name, a value out of
    // range, a range the wrong way round) refuses them all; `error` says where.
    static std::optional<RuleSet> parse (const juce::String& json, juce::String& error);

    // The rules built into Thunder.
    static const RuleSet& factory();
    static juce::String factoryText();
};

} // namespace thunder::generation
