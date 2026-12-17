#pragma once

#include "core/params/ShapeCurve.h"

#include <juce_data_structures/juce_data_structures.h>

#include <optional>

// The drawn shape in saved projects and preset files (PRD FR-SHAPE-005):
//
//   <ShapeCurve>
//     <Point at="0" level="0" bend="0.6"/>
//     <Point at="0.5" level="1"/>
//     <Point at="1" level="1"/>
//   </ShapeCurve>
//
// Left out where the curve is the default. Not for the audio thread.

namespace thunder::state
{

// Invalid (nothing to save) for the default curve.
juce::ValueTree shapeCurveToTree (const params::ShapeCurve& curve);

// The default curve when `tree` isn't valid (there was nothing saved); nullopt
// when it is damaged: a missing, unreadable or out-of-range value, points out
// of order, too few or too many.
std::optional<params::ShapeCurve> shapeCurveFromTree (const juce::ValueTree& tree);

} // namespace thunder::state
