#include "ParameterLayout.h"

#include "core/params/ParamDefs.h"
#include "core/params/ParamText.h"

#include <array>
#include <cmath>

namespace thunder
{

namespace
{
using namespace params;

juce::String toJuceString (std::string_view text)
{
    return juce::String::fromUTF8 (text.data(), static_cast<int> (text.size()));
}

std::unique_ptr<juce::RangedAudioParameter> createParameter (const ParamDef& def)
{
    const juce::ParameterID id{toJuceString (def.id), def.versionHint};
    const auto name = toJuceString (def.name);

    // `def` refers into the constexpr table, which outlives every parameter.
    const auto* d = &def;
    auto toTextFn = [d] (float value, int /*maximumLength*/) { return toText (*d, value); };
    auto fromTextFn = [d] (const juce::String& text) { return fromText (*d, text).value_or (d->def); };

    switch (def.kind)
    {
        case Kind::Float:
            return std::make_unique<juce::AudioParameterFloat> (id, name, makeRange (def), def.def,
                                                                juce::AudioParameterFloatAttributes()
                                                                    .withStringFromValueFunction (toTextFn)
                                                                    .withValueFromStringFunction (fromTextFn)
                                                                    .withAutomatable (def.automatable));

        case Kind::Int:
            return std::make_unique<juce::AudioParameterInt> (
                id, name, juce::roundToInt (def.min), juce::roundToInt (def.max), juce::roundToInt (def.def),
                juce::AudioParameterIntAttributes()
                    .withStringFromValueFunction ([d] (int value, int)
                                                  { return toText (*d, static_cast<float> (value)); })
                    .withValueFromStringFunction ([d] (const juce::String& text)
                                                  { return juce::roundToInt (fromText (*d, text).value_or (d->def)); })
                    .withAutomatable (def.automatable));

        case Kind::Bool:
            return std::make_unique<juce::AudioParameterBool> (
                id, name, def.def >= 0.5f, juce::AudioParameterBoolAttributes().withAutomatable (def.automatable));

        case Kind::Choice:
        {
            juce::StringArray choices;
            for (const auto choice : def.choices)
                choices.add (toJuceString (choice));

            return std::make_unique<juce::AudioParameterChoice> (
                id, name, choices, juce::roundToInt (def.def),
                juce::AudioParameterChoiceAttributes().withAutomatable (def.automatable));
        }
    }

    jassertfalse;
    return nullptr;
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // Hosts list parameters in this order, and some remember them by their
    // place in it: what each later release adds comes in groups of its own
    // after all earlier ones' (v2.0's groups end in "2", v2.1's in "21", v2.2's in "22",
    // v2.3's in "23"). Groups with nothing in a release are left out.
    static constexpr std::array<const char*, kLaterReleases.size() + 1> suffixes{"", "2", "21", "22", "23"};
    for (std::size_t block = 0; block < suffixes.size(); ++block)
        for (const auto& group : kGroupDefs)
        {
            auto parameterGroup = std::make_unique<juce::AudioProcessorParameterGroup> (
                toJuceString (group.id) + suffixes[block], toJuceString (group.name), "|");

            for (const auto& def : kParamDefs)
                if (def.group == group.group && releaseBlock (def.versionHint) == static_cast<int> (block))
                    parameterGroup->addChild (createParameter (def));

            if (!parameterGroup->getParameters (false).isEmpty())
                layout.add (std::move (parameterGroup));
        }

    return layout;
}

void setParameterThroughHost (juce::AudioProcessorValueTreeState& apvts, const params::ParamDef& def, float value)
{
    if (auto* parameter = apvts.getParameter (toJuceString (def.id)))
    {
        const auto target = parameter->convertTo0to1 (value);
        if (std::abs (parameter->getValue() - target) < 1.0e-7f)
            return;

        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost (target);
        parameter->endChangeGesture();
    }
}

} // namespace thunder
