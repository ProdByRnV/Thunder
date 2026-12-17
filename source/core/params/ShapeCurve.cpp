#include "ShapeCurve.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <type_traits>

namespace thunder::params
{

static_assert (std::is_trivially_copyable_v<ShapeCurve>, "the audio thread gets it by plain copy");

namespace
{
// A bent line is part straight, part a fourth power.
constexpr double kBentMiddle = 0.4375; // how far a full bend moves the middle (1/2 − 1/16)

float tidy (float value, float low, float high) noexcept
{
    return std::clamp (std::round (value * 10000.0f) / 10000.0f, low, high) + 0.0f; // + 0: no −0
}

bool isIn (float value, float low, float high) noexcept
{
    return std::isfinite (value) && value >= low && value <= high;
}

ShapeCurve curveOf (std::initializer_list<ShapeCurve::Point> points) noexcept
{
    ShapeCurve c;
    c.count = 0;
    for (const auto& p : points)
        c.points[static_cast<std::size_t> (c.count++)] = p;
    return c;
}
} // namespace

bool ShapeCurve::isValid() const noexcept
{
    if (count < kMinPoints || count > kMaxPoints)
        return false;

    auto previous = 0.0f;
    for (int i = 0; i < count; ++i)
    {
        const auto& p = points[static_cast<std::size_t> (i)];
        if (!isIn (p.at, previous, 1.0f) || !isIn (p.level, 0.0f, 1.0f) || !isIn (p.bend, -1.0f, 1.0f))
            return false;
        previous = p.at;
    }
    return juce::exactlyEqual (points[0].at, 0.0f) && juce::exactlyEqual (previous, 1.0f);
}

bool ShapeCurve::operator== (const ShapeCurve& other) const noexcept
{
    return count == other.count &&
           std::equal (points.begin(), points.begin() + std::clamp (count, 0, kMaxPoints), other.points.begin(),
                       [] (const Point& a, const Point& b)
                       {
                           return juce::exactlyEqual (a.at, b.at) && juce::exactlyEqual (a.level, b.level) &&
                                  juce::exactlyEqual (a.bend, b.bend);
                       });
}

double ShapeCurve::bent (double bend, double t) noexcept
{
    const auto share = std::abs (bend);
    const auto u = bend < 0.0 ? t : 1.0 - t;
    const auto power = u * u * u * u;
    return (1.0 - share) * t + share * (bend < 0.0 ? power : 1.0 - power);
}

double ShapeCurve::bentArea (double bend, double t) noexcept
{
    const auto share = std::abs (bend);
    const auto u = bend < 0.0 ? t : 1.0 - t;
    const auto fifth = u * u * u * u * u / 5.0;
    return (1.0 - share) * 0.5 * t * t + share * (bend < 0.0 ? fifth : t - (0.2 - fifth));
}

float ShapeCurve::levelAt (double phase) const noexcept
{
    const auto p = phase - std::floor (phase);
    auto i = std::clamp (count, kMinPoints, kMaxPoints) - 2;
    while (i > 0 && static_cast<double> (points[static_cast<std::size_t> (i)].at) > p)
        --i;

    const auto& a = points[static_cast<std::size_t> (i)];
    const auto& b = points[static_cast<std::size_t> (i + 1)];
    const auto width = static_cast<double> (b.at) - static_cast<double> (a.at);
    if (width <= 0.0)
        return b.level;

    const auto t = std::clamp ((p - static_cast<double> (a.at)) / width, 0.0, 1.0);
    const auto rise = static_cast<double> (b.level) - static_cast<double> (a.level);
    return static_cast<float> (static_cast<double> (a.level) + rise * bent (static_cast<double> (a.bend), t));
}

int ShapeCurve::add (float at, float level) noexcept
{
    if (count >= kMaxPoints || !std::isfinite (at) || !std::isfinite (level))
        return -1;

    at = tidy (at, 0.0f, 1.0f);
    auto index = 1;
    while (index < count - 1 && points[static_cast<std::size_t> (index)].at <= at)
        ++index;

    for (int i = count; i > index; --i)
        points[static_cast<std::size_t> (i)] = points[static_cast<std::size_t> (i - 1)];
    ++count;
    points[static_cast<std::size_t> (index)] = {at, tidy (level, 0.0f, 1.0f), 0.0f};
    return index;
}

bool ShapeCurve::remove (int index) noexcept
{
    if (index <= 0 || index >= count - 1)
        return false;
    for (int i = index; i < count - 1; ++i)
        points[static_cast<std::size_t> (i)] = points[static_cast<std::size_t> (i + 1)];
    --count;
    return true;
}

void ShapeCurve::move (int index, float at, float level) noexcept
{
    if (index < 0 || index >= count || !std::isfinite (at) || !std::isfinite (level))
        return;

    auto& p = points[static_cast<std::size_t> (index)];
    p.level = tidy (level, 0.0f, 1.0f);
    if (index > 0 && index < count - 1)
        p.at =
            tidy (at, points[static_cast<std::size_t> (index - 1)].at, points[static_cast<std::size_t> (index + 1)].at);
}

void ShapeCurve::setBend (int index, float bend) noexcept
{
    if (index >= 0 && index < count - 1 && std::isfinite (bend))
        points[static_cast<std::size_t> (index)].bend = tidy (bend, -1.0f, 1.0f);
}

void ShapeCurve::bendThrough (int index, float level) noexcept
{
    if (index < 0 || index >= count - 1)
        return;

    const auto from = static_cast<double> (points[static_cast<std::size_t> (index)].level);
    const auto rise = static_cast<double> (points[static_cast<std::size_t> (index + 1)].level) - from;
    if (std::abs (rise) < 1.0e-6)
        return;
    setBend (index, static_cast<float> (
                        std::clamp (((static_cast<double> (level) - from) / rise - 0.5) / kBentMiddle, -1.0, 1.0)));
}

ShapeCurve ShapeCurve::from (ShapeType shape) noexcept
{
    switch (shape)
    {
        case ShapeType::Pump: // through the middle of 1 − (1 − φ)³
            return curveOf ({{0.0f, 0.0f, 0.8571f}, {1.0f, 1.0f, 0.0f}});
        case ShapeType::Swell: // through sin²'s quarter points
            return curveOf ({{0.0f, 0.0f, -0.4735f}, {0.5f, 0.5f, 0.4735f}, {1.0f, 1.0f, 0.0f}});
        case ShapeType::Gate:
            return curveOf ({{0.0f, 1.0f, 0.0f}, {0.5f, 1.0f, 0.0f}, {0.5f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
        case ShapeType::RampUp:
            return curveOf ({{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}});
        case ShapeType::RampDown:
            return curveOf ({{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
        case ShapeType::Chop:
            break;
    }

    // Four slices, each full for its first 60%.
    ShapeCurve c;
    c.count = 0;
    const auto put = [&c] (float at, float level)
    { c.points[static_cast<std::size_t> (c.count++)] = {at, level, 0.0f}; };
    for (int slice = 0; slice < 4; ++slice)
    {
        const auto start = 0.25f * static_cast<float> (slice);
        put (start, 1.0f);
        put (tidy (start + 0.15f, 0.0f, 1.0f), 1.0f);
        put (tidy (start + 0.15f, 0.0f, 1.0f), 0.0f);
        put (start + 0.25f, 0.0f);
    }
    return c;
}

} // namespace thunder::params
