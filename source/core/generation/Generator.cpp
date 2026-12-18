#include "Generator.h"

#include "core/util/Rng.h"

#include <algorithm>
#include <cmath>

namespace thunder::generation
{

using params::Group;
using params::Kind;
using params::ParamDef;
using params::ParamId;
using params::ParamSnapshot;

namespace
{
// SplitMix64's finaliser (S. Vigna, public domain): neighbouring inputs give
// unrelated outputs.
constexpr std::uint64_t scramble (std::uint64_t x) noexcept
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27u)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31u);
}

// What a seed's numbers are for: the character, then one for each parameter.
constexpr std::uint64_t kCharacterDraw = 0;
constexpr std::uint64_t kFirstParameterDraw = 1;

// A number in [0, 1) that depends only on the seed and what it is for.
double draw (std::uint32_t seed, std::uint64_t purpose) noexcept
{
    return static_cast<double> (util::Rng (scramble (scramble (seed) ^ purpose)).nextFloat());
}

// The index of the weight that `at` (0 … 1) falls on, or −1 if all are 0.
int choose (const std::vector<double>& weights, double at) noexcept
{
    double total = 0.0;
    for (const auto w : weights)
        total += w;

    auto left = at * total;
    auto chosen = -1;
    for (std::size_t i = 0; i < weights.size(); ++i)
    {
        if (!(weights[i] > 0.0))
            continue;
        chosen = static_cast<int> (i);
        if (left < weights[i])
            break;
        left -= weights[i];
    }
    return chosen;
}

// A value's place on its control's travel (0 … 1), and back.
double toTravel (const ParamDef& def, float value) noexcept
{
    const auto low = static_cast<double> (def.min), high = static_cast<double> (def.max);
    const auto v = static_cast<double> (value);
    return def.taper == params::Taper::Log ? std::log (v / low) / std::log (high / low) : (v - low) / (high - low);
}

double fromTravel (const ParamDef& def, double travel) noexcept
{
    const auto low = static_cast<double> (def.min), high = static_cast<double> (def.max);
    return def.taper == params::Taper::Log ? low * std::pow (high / low, travel) : low + travel * (high - low);
}

// Two significant digits on logarithmic controls, whole units on the others
// (half semitones): what someone would dial in. It also drops the last digits,
// where one computer's arithmetic may differ from another's.
float tidy (const ParamDef& def, double value) noexcept
{
    // Dividing by whole numbers keeps 0.3 exactly the nearest float to 0.3.
    auto perUnit = 1.0, unit = 1.0;
    if (def.taper == params::Taper::Log)
    {
        while (value * perUnit < 10.0 && perUnit < 1000.0)
            perUnit *= 10.0;
        while (value >= 100.0 * unit)
            unit *= 10.0;
    }
    else if (def.unit == params::Unit::Semitones && def.kind == Kind::Float)
    {
        perUnit = 2.0;
    }
    return std::clamp (static_cast<float> (std::round (value * perUnit / unit) * unit / perUnit), def.min, def.max);
}

float rangeValue (const ParamDef& def, const ValueRule& rule, const RuleSet& rules, const Features& melody,
                  double intensity, double at) noexcept
{
    // On the control's own travel, so a logarithmic one moves evenly.
    const auto edge = [&def, &rule, intensity] (std::size_t i)
    {
        const auto from = toTravel (def, rule.subtle[i]);
        return from + intensity * (toTravel (def, rule.strong[i]) - from);
    };
    auto travel = edge (0) + at * (edge (1) - edge (0));

    const auto& follow = rules.follow[params::toIndex (def.param)];
    for (std::size_t i = 0; i < follow.size(); ++i)
        travel += follow[i] * melody.values[i];
    return tidy (def, fromTravel (def, std::clamp (travel, 0.0, 1.0)));
}

float valueFor (const ParamDef& def, const ValueRule& rule, const RuleSet& rules, const Features& melody,
                double intensity, double at)
{
    if (rule.needsKey && !melody.keyFits)
        return def.def;

    switch (rule.kind)
    {
        case ValueRule::Kind::fixed:
            return rule.fixed;

        case ValueRule::Kind::range:
            return rangeValue (def, rule, rules, melody, intensity, at);

        case ValueRule::Kind::chance:
            return at < rule.chance[0] + intensity * (rule.chance[1] - rule.chance[0]) ? 1.0f : 0.0f;

        case ValueRule::Kind::pick:
        {
            std::vector<double> weights;
            weights.reserve (rule.picks.size());
            for (const auto& option : rule.picks)
                weights.push_back (option.second.at (intensity, melody));
            const auto chosen = choose (weights, at);
            return chosen < 0 ? def.def : rule.picks[static_cast<std::size_t> (chosen)].first;
        }
    }
    return def.def;
}

// Whole per cents, as the Intensity control shows.
double tidyIntensity (float intensity) noexcept
{
    if (!std::isfinite (intensity))
        return 0.5;
    return std::round (100.0 * std::clamp (static_cast<double> (intensity), 0.0, 1.0)) / 100.0;
}

const Character* chooseCharacter (const RuleSet& rules, const Features& melody, const Locks& locks, double intensity,
                                  std::uint32_t seed)
{
    std::vector<double> weights;
    weights.reserve (rules.characters.size());
    for (const auto& c : rules.characters)
    {
        auto possible = !c.needsKey || melody.keyFits;
        for (std::size_t i = 0; i < c.needs.size(); ++i)
            possible = possible && (!c.needs[i] || melody.values[i] >= *c.needs[i]);
        for (const auto module : c.core)
            possible = possible && !locks.locked[module];
        weights.push_back (possible ? c.weight.at (intensity, melody) : 0.0);
    }
    const auto chosen = choose (weights, draw (seed, kCharacterDraw));
    return chosen < 0 ? nullptr : &rules.characters[static_cast<std::size_t> (chosen)];
}

Features featuresOf (const Request& request) noexcept
{
    const auto& s = request.current;
    return Features::from (request.melody,
                           {s.getChoice<int> (ParamId::keyRoot), s.getChoice<params::Scale> (ParamId::keyScale)});
}
} // namespace

// ---- Seeds ---------------------------------------------------------------------------------------------------------

juce::String seedToText (std::uint32_t seed)
{
    return juce::String (seed % kNumSeeds);
}

std::optional<std::uint32_t> seedFromText (const juce::String& text)
{
    auto digits = text.trim();
    if (digits.startsWithChar ('#'))
        digits = digits.substring (1).trim();
    if (digits.isEmpty() || digits.length() > 6 || !digits.containsOnly ("0123456789"))
        return std::nullopt;
    return static_cast<std::uint32_t> (digits.getIntValue());
}

Locks Locks::with (const Locks& others) const noexcept
{
    auto both = *this;
    for (std::size_t i = 0; i < locked.size(); ++i)
        both.locked[i] = locked[i] || others.locked[i];
    return both;
}

ParamId moduleSwitch (Group module) noexcept
{
    switch (module)
    {
        case Group::Pitch:
            return ParamId::pitchOn;
        case Group::Time:
            return ParamId::timeOn;
        case Group::Grains:
            return ParamId::grainOn;
        case Group::Static:
            return ParamId::staticOn;
        case Group::Space:
            return ParamId::spaceOn;
        case Group::Tone:
            return ParamId::toneOn;
        case Group::Width:
            return ParamId::widthOn;
        case Group::Shape:
            return ParamId::shapeOn;
        case Group::Duck:
            return ParamId::duckOn;
        case Group::Output:
        case Group::Key:
        case Group::Perform:
        case Group::Chain:
            break;
    }
    jassertfalse; // not a module
    return ParamId::duckOn;
}

std::uint32_t nextSeed (std::uint32_t seed) noexcept
{
    const auto next = static_cast<std::uint32_t> (scramble (seed) % kNumSeeds);
    return next == seed ? (next + 1) % kNumSeeds : next;
}

// ---- Locks ---------------------------------------------------------------------------------------------------------

bool Locks::isLocked (Group module) const noexcept
{
    const auto index = moduleIndex (module);
    return index && locked[*index];
}

void Locks::set (Group module, bool shouldBeLocked) noexcept
{
    if (const auto index = moduleIndex (module))
        locked[*index] = shouldBeLocked;
}

// ---- Generating ----------------------------------------------------------------------------------------------------

GeneratedSound generate (const Request& request, const RuleSet& rules)
{
    const auto intensity = tidyIntensity (request.intensity);
    const auto melody = featuresOf (request);
    const auto* character = chooseCharacter (rules, melody, request.locks, intensity, request.seed);

    GeneratedSound result;
    result.seed = request.seed;
    result.sound = request.current;
    if (character != nullptr)
    {
        result.character = character->name;
        result.about = character->about;
    }

    // (The drawn shape comes along as it is. It only plays where Shape is
    // locked: rules never choose it.)
    const auto isOurs = [&request] (const ParamDef& def)
    { return moduleIndex (def.group).has_value() && !request.locks.isLocked (def.group); };

    for (const auto& def : params::kParamDefs)
    {
        if (!isOurs (def))
            continue;

        const auto i = params::toIndex (def.param);
        const auto& rule =
            character != nullptr && character->settings[i].has_value() ? character->settings[i] : rules.defaults[i];
        result.sound.set (def.param, rule.has_value() ? valueFor (def, *rule, rules, melody, intensity,
                                                                  draw (request.seed, kFirstParameterDraw + i))
                                                      : def.def);
    }

    // A module left off has its controls at their defaults, so switching it on
    // later starts from somewhere sensible.
    for (const auto& def : params::kParamDefs)
        if (isOurs (def) && def.param != moduleSwitch (def.group) && !result.sound.isOn (moduleSwitch (def.group)))
            result.sound.set (def.param, def.def);

    return result;
}

std::vector<std::uint32_t> candidateSeeds (const Request& request, int count, const RuleSet& rules)
{
    const auto intensity = tidyIntensity (request.intensity);
    const auto melody = featuresOf (request);

    // Plenty of tries for even the rarest character; after that, any will do.
    constexpr int kTriesForVariety = 200;

    std::vector<std::uint32_t> seeds;
    std::vector<const Character*> used;
    auto seed = request.seed % kNumSeeds;
    for (int tries = 0; static_cast<int> (seeds.size()) < count; ++tries)
    {
        if (std::find (seeds.begin(), seeds.end(), seed) != seeds.end())
        {
            seed = (seed + 1) % kNumSeeds; // nextSeed came round to one already used
            continue;
        }
        const auto* character = chooseCharacter (rules, melody, request.locks, intensity, seed);
        if (tries >= kTriesForVariety || std::find (used.begin(), used.end(), character) == used.end())
        {
            seeds.push_back (seed);
            used.push_back (character);
        }
        seed = nextSeed (seed);
    }
    return seeds;
}

} // namespace thunder::generation
