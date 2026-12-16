#include "RuleSet.h"

#include <ThunderRuleData.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace thunder::generation
{

using params::Kind;

namespace
{
constexpr int kVersion = 1;

// Thrown while reading and caught in parse(): the rules are nested, and every
// level can be wrong.
struct Problem
{
    juce::String text;
};

[[noreturn]] void fail (const juce::String& where, const juce::String& what)
{
    throw Problem{where + ": " + what};
}

juce::String toString (std::string_view s)
{
    return juce::String::fromUTF8 (s.data(), static_cast<int> (s.size()));
}

const juce::NamedValueSet& object (const juce::var& v, const juce::String& where)
{
    auto* o = v.getDynamicObject();
    if (o == nullptr)
        fail (where, "expected { }");
    return o->getProperties();
}

double number (const juce::var& v, const juce::String& where)
{
    if (!v.isInt() && !v.isInt64() && !v.isDouble())
        fail (where, "expected a number");
    return static_cast<double> (v);
}

bool yesOrNo (const juce::var& v, const juce::String& where)
{
    if (!v.isBool())
        fail (where, "expected true or false");
    return static_cast<bool> (v);
}

std::array<double, 2> fromTo (const juce::var& v, const juce::String& where)
{
    const auto* a = v.getArray();
    if (a == nullptr || a->size() != 2)
        fail (where, "expected [from, to]");
    return {number (a->getReference (0), where), number (a->getReference (1), where)};
}

std::size_t featureIndex (const juce::String& name, const juce::String& where)
{
    const auto id = name.toStdString();
    const auto found = findFeature (id);
    if (!found)
        fail (where, "unknown feature " + name);
    return static_cast<std::size_t> (*found);
}

Weight readWeight (const juce::var& v, const juce::String& where)
{
    Weight w;
    if (v.getDynamicObject() == nullptr)
    {
        w.base = number (v, where);
        return w;
    }
    for (const auto& p : object (v, where))
    {
        const auto name = p.name.toString();
        const auto value = number (p.value, where + "." + name);
        if (name == "base")
            w.base = value;
        else if (name == "intensity")
            w.intensity = value;
        else
            w.features[featureIndex (name, where)] = value;
    }
    return w;
}

float optionIndex (const params::ParamDef& def, const juce::String& name, const juce::String& where)
{
    for (std::size_t i = 0; i < def.choices.size(); ++i)
        if (toString (def.choices[i]) == name)
            return static_cast<float> (i);
    fail (where, "unknown option " + name);
}

float inRange (const params::ParamDef& def, double value, const juce::String& where)
{
    if (!(value >= static_cast<double> (def.min) && value <= static_cast<double> (def.max)))
        fail (where, "out of range");
    return static_cast<float> (value);
}

float readFixed (const params::ParamDef& def, const juce::var& v, const juce::String& where)
{
    if (def.kind == Kind::Bool)
        return yesOrNo (v, where) ? 1.0f : 0.0f;
    if (def.kind == Kind::Choice)
    {
        if (!v.isString())
            fail (where, "expected an option's name");
        return optionIndex (def, v.toString(), where);
    }
    return inRange (def, number (v, where), where);
}

ValueRule readValue (const params::ParamDef& def, const juce::var& v, const juce::String& where)
{
    ValueRule rule;
    if (v.getDynamicObject() == nullptr)
    {
        rule.fixed = readFixed (def, v, where);
        return rule;
    }

    const auto& o = object (v, where);
    const auto isNumeric = def.kind == Kind::Float || def.kind == Kind::Int;
    auto kinds = 0;
    for (const auto& p : o)
    {
        const auto name = p.name.toString();
        if (name == "needsKey")
        {
            rule.needsKey = yesOrNo (p.value, where + ".needsKey");
        }
        else if (name == "subtle" && isNumeric)
        {
            ++kinds;
            rule.kind = ValueRule::Kind::range;
            const auto subtle = fromTo (p.value, where + ".subtle");
            const auto strong = fromTo (o["strong"], where + ".strong");
            if (subtle[0] > subtle[1] || strong[0] > strong[1])
                fail (where, "a range runs backwards");
            for (std::size_t i = 0; i < 2; ++i)
            {
                rule.subtle[i] = inRange (def, subtle[i], where);
                rule.strong[i] = inRange (def, strong[i], where);
            }
        }
        else if (name == "strong" && isNumeric)
        {
            if (!o.contains ("subtle"))
                fail (where, "strong without subtle");
        }
        else if (name == "chance" && def.kind == Kind::Bool)
        {
            ++kinds;
            rule.kind = ValueRule::Kind::chance;
            rule.chance = fromTo (p.value, where);
            for (const auto c : rule.chance)
                if (!(c >= 0.0 && c <= 1.0))
                    fail (where, "a chance is 0 to 1");
        }
        else if (name == "pick" && def.kind == Kind::Choice)
        {
            ++kinds;
            rule.kind = ValueRule::Kind::pick;
            for (const auto& option : object (p.value, where))
            {
                const auto optionName = option.name.toString();
                rule.picks.emplace_back (optionIndex (def, optionName, where),
                                         readWeight (option.value, where + "." + optionName));
            }
        }
        else
        {
            fail (where, "doesn't take " + name);
        }
    }
    if (kinds != 1 || (rule.kind == ValueRule::Kind::pick && rule.picks.empty()))
        fail (where, "expected one kind of value");
    return rule;
}

const params::ParamDef& parameter (const juce::String& name, const juce::String& where)
{
    const auto id = name.toStdString();
    const auto found = params::findParam (id);
    if (!found)
        fail (where, "unknown parameter " + name);
    const auto& def = params::paramDef (*found);
    if (!moduleIndex (def.group))
        fail (where, name + " isn't the generator's to set");
    return def;
}

ValueRules readValues (const juce::var& v, const juce::String& where)
{
    ValueRules rules;
    for (const auto& p : object (v, where))
    {
        const auto name = p.name.toString();
        const auto& def = parameter (name, where);
        rules[params::toIndex (def.param)] = readValue (def, p.value, where + "." + name);
    }
    return rules;
}

std::size_t moduleNamed (const juce::String& name, const juce::String& where)
{
    for (std::size_t i = 0; i < kModules.size(); ++i)
        if (toString (params::groupDef (kModules[i]).id) == name)
            return i;
    fail (where, "unknown module " + name);
}

Character readCharacter (const juce::var& v, const juce::String& where)
{
    Character c;
    for (const auto& p : object (v, where))
    {
        const auto name = p.name.toString();
        const auto here = where + "." + name;
        if (name == "name")
        {
            c.name = p.value.toString().trim();
        }
        else if (name == "about")
        {
            c.about = p.value.toString().trim();
        }
        else if (name == "weight")
        {
            c.weight = readWeight (p.value, here);
        }
        else if (name == "needs")
        {
            for (const auto& need : object (p.value, here))
                c.needs[featureIndex (need.name.toString(), here)] = number (need.value, here);
        }
        else if (name == "needsKey")
        {
            c.needsKey = yesOrNo (p.value, here);
        }
        else if (name == "core")
        {
            const auto* modules = p.value.getArray();
            if (modules == nullptr)
                fail (here, "expected [ ]");
            for (const auto& module : *modules)
                c.core.push_back (moduleNamed (module.toString(), here));
        }
        else if (name == "settings")
        {
            c.settings = readValues (p.value, here);
        }
        else
        {
            fail (where, "unknown entry " + name);
        }
    }
    if (c.name.isEmpty() || c.about.isEmpty())
        fail (where, "needs a name and an about");
    return c;
}

void readFollow (RuleSet& rules, const juce::var& v)
{
    for (const auto& followed : object (v, "follow"))
    {
        const auto where = "follow." + followed.name.toString();
        const auto& def = parameter (followed.name.toString(), "follow");
        if (def.kind != Kind::Float)
            fail (where, "only a range can follow the melody");
        for (const auto& by : object (followed.value, where))
            rules.follow[params::toIndex (def.param)][featureIndex (by.name.toString(), where)] =
                number (by.value, where);
    }
}

void readCharacters (RuleSet& rules, const juce::var& v)
{
    const auto* list = v.getArray();
    if (list == nullptr)
        fail ("characters", "expected [ ]");
    for (int i = 0; i < list->size(); ++i)
    {
        auto c = readCharacter (list->getReference (i), "characters[" + juce::String (i) + "]");
        for (const auto& other : rules.characters)
            if (other.name == c.name)
                fail ("characters", "two are called " + c.name);
        rules.characters.push_back (std::move (c));
    }
}

RuleSet readRules (const juce::String& json)
{
    juce::var root;
    if (const auto result = juce::JSON::parse (json, root); result.failed())
        fail ("rules", result.getErrorMessage());

    const auto& top = object (root, "rules");
    if (juce::roundToInt (number (top["version"], "version")) != kVersion)
        fail ("version", "not one this Thunder reads");

    RuleSet rules;
    for (const auto& p : top)
    {
        const auto name = p.name.toString();
        if (name == "defaults")
            rules.defaults = readValues (p.value, "defaults");
        else if (name == "follow")
            readFollow (rules, p.value);
        else if (name == "characters")
            readCharacters (rules, p.value);
        else if (name != "version")
            fail ("rules", "unknown entry " + name);
    }
    if (rules.characters.empty())
        fail ("characters", "there are none");
    return rules;
}
} // namespace

double Weight::at (double amount, const Features& melody) const noexcept
{
    auto w = base + intensity * amount;
    for (std::size_t i = 0; i < features.size(); ++i)
        w += features[i] * melody.values[i];
    return std::max (0.0, w);
}

std::optional<RuleSet> RuleSet::parse (const juce::String& json, juce::String& error)
{
    try
    {
        error = {};
        return readRules (json);
    }
    catch (const Problem& problem)
    {
        error = problem.text;
        return std::nullopt;
    }
}

juce::String RuleSet::factoryText()
{
    return juce::String::fromUTF8 (ThunderRuleData::rules_json, ThunderRuleData::rules_jsonSize);
}

const RuleSet& RuleSet::factory()
{
    static const auto rules = []
    {
        juce::String error;
        auto parsed = parse (factoryText(), error);
        jassert (parsed.has_value()); // a test checks this
        return parsed.value_or (RuleSet{});
    }();
    return rules;
}

} // namespace thunder::generation
