#include "ShapeCurveState.h"

#include "StateIds.h"

#include <cmath>

namespace thunder::state
{

namespace
{
// Curves hold steps of 1/10000: as text these are exact and stay short.
juce::String toText (float value)
{
    return juce::String::formatted ("%.6g", static_cast<double> (value));
}

// A plain decimal number, or nothing.
std::optional<float> fromText (const juce::String& text)
{
    if (text.isEmpty() || text.length() > 16 || !text.containsOnly ("0123456789.-+eE") ||
        !text.containsAnyOf ("0123456789"))
        return std::nullopt;

    const auto value = text.getFloatValue();
    return std::isfinite (value) ? std::optional<float> (value) : std::nullopt;
}
} // namespace

juce::ValueTree shapeCurveToTree (const params::ShapeCurve& curve)
{
    if (!curve.isValid() || curve == params::ShapeCurve{})
        return {};

    juce::ValueTree tree{ids::shapeCurve};
    for (int i = 0; i < curve.count; ++i)
    {
        const auto& p = curve.points[static_cast<std::size_t> (i)];
        juce::ValueTree point{ids::shapePoint};
        point.setProperty (ids::shapePointAt, toText (p.at), nullptr);
        point.setProperty (ids::shapePointLevel, toText (p.level), nullptr);
        if (!juce::exactlyEqual (p.bend, 0.0f))
            point.setProperty (ids::shapePointBend, toText (p.bend), nullptr);
        tree.appendChild (point, nullptr);
    }
    return tree;
}

std::optional<params::ShapeCurve> shapeCurveFromTree (const juce::ValueTree& tree)
{
    if (!tree.isValid())
        return params::ShapeCurve{};
    if (!tree.hasType (ids::shapeCurve) || tree.getNumChildren() > params::ShapeCurve::kMaxPoints)
        return std::nullopt;

    params::ShapeCurve curve;
    curve.count = 0;
    for (const auto& point : tree)
    {
        const auto at = fromText (point[ids::shapePointAt].toString());
        const auto level = fromText (point[ids::shapePointLevel].toString());
        const auto bend = point.hasProperty (ids::shapePointBend) ? fromText (point[ids::shapePointBend].toString())
                                                                  : std::optional<float> (0.0f);
        if (!point.hasType (ids::shapePoint) || !at || !level || !bend)
            return std::nullopt;
        curve.points[static_cast<std::size_t> (curve.count++)] = {*at, *level, *bend};
    }
    return curve.isValid() ? std::optional<params::ShapeCurve> (curve) : std::nullopt;
}

} // namespace thunder::state
