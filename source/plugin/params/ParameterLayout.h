#pragma once

#include "core/params/ParamDefs.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace thunder
{

// Builds every host parameter from the table in core/params/ParamDefs.h, in
// groups (Output, Key, Pitch, ...) that hosts and the generic editor show as
// sections.
juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

// [MSG] Sets a parameter (in real units) the way a hand on its control would:
// through the host, with a change gesture. Does nothing if it is already there.
void setParameterThroughHost (juce::AudioProcessorValueTreeState& apvts, const params::ParamDef& def, float value);

} // namespace thunder
