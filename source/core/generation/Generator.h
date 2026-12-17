#pragma once

#include "RuleSet.h"

#include "core/params/ParamSnapshot.h"

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace thunder::generation
{

// ---- Seeds (PRD FR-GEN-008) ----------------------------------------------------------------------------------------

// Seeds are 0 … 999,999: short enough to read out or type.
inline constexpr std::uint32_t kNumSeeds = 1000000;

// The seed as the user sees, copies and pastes it.
juce::String seedToText (std::uint32_t seed);

// What the user typed or pasted: up to six digits, with spaces around them or
// a # in front.
std::optional<std::uint32_t> seedFromText (const juce::String& text);

// The seed that follows `seed`, for Re-roll: far from it, and always the same one.
std::uint32_t nextSeed (std::uint32_t seed) noexcept;

// ---- Locks (PRD FR-GEN-005) ----------------------------------------------------------------------------------------

// Which modules keep their current settings, in kModules order.
struct Locks
{
    std::array<bool, kModules.size()> locked{};

    bool isLocked (params::Group module) const noexcept;
    void set (params::Group module, bool shouldBeLocked) noexcept;
    Locks with (const Locks& others) const noexcept; // locked in either
    bool operator== (const Locks&) const noexcept = default;
};

// The switch of a module in kModules.
params::ParamId moduleSwitch (params::Group module) noexcept;

// ---- Generating ----------------------------------------------------------------------------------------------------

struct Request
{
    analysis::AnalysisResult melody; // may be invalid: the rules then treat it as average
    params::ParamSnapshot current = params::ParamSnapshot::defaults(); // the sound now, which locked modules keep
    Locks locks;
    float intensity = 0.5f; // 0 … 1
    std::uint32_t seed = 0;
};

struct GeneratedSound
{
    params::ParamSnapshot sound; // every parameter, ready to play or apply
    juce::String character;      // "Haze"; empty if the locks left none to choose
    juce::String about;
    std::uint32_t seed = 0;
};

// Makes a layer for a melody from the rules (PRD FR-GEN-002/007).
//
// The same request and rules always give the same sound, on every computer:
// Thunder's own random numbers (util::Rng), and values rounded to what someone
// would dial in. Each parameter draws its own number from the seed, so locking
// a module, or adding a rule, never changes what another parameter draws.
//
// Never touches the output, key or performance controls. Allocates: not for
// the audio thread.
GeneratedSound generate (const Request& request, const RuleSet& rules = RuleSet::factory());

// `count` seeds for one set of candidates, starting with the request's own.
// Their characters differ as long as there are enough to go round.
std::vector<std::uint32_t> candidateSeeds (const Request& request, int count,
                                           const RuleSet& rules = RuleSet::factory());

} // namespace thunder::generation
