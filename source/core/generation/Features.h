#pragma once

#include "core/analysis/AnalysisResult.h"
#include "core/music/Scale.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace thunder::generation
{

// What the rules may ask about a melody. Each feature is −1 … 1, with 0 both
// the middle of the usual range and "not known", so a melody without, say, a
// register simply isn't treated as high or low.
enum class Feature
{
    density,        // notes a second: −1 = one every 2 s, 1 = 8 a second
    registerHeight, // where it is played: −1 = C2, 0 = C4, 1 = C6
    brightness,     // −1 = 300 Hz, 1 = 4 kHz
    sharpness,      // attacks: −1 = swelling, 1 = plucked
    singleLine      // −1 = chords or noise, 1 = one note at a time
};

// Their names in the rules, in the order of the enum.
inline constexpr std::array<std::string_view, 5> kFeatureNames{"density", "register", "brightness", "sharpness",
                                                               "singleLine"};
static_assert (kFeatureNames.size() == static_cast<std::size_t> (Feature::singleLine) + 1);

constexpr std::optional<Feature> findFeature (std::string_view name) noexcept
{
    for (std::size_t i = 0; i < kFeatureNames.size(); ++i)
        if (kFeatureNames[i] == name)
            return static_cast<Feature> (i);
    return std::nullopt;
}

struct Features
{
    std::array<double, kFeatureNames.size()> values{};

    // The key set in Thunder fits the melody, so parts that depend on it (an
    // in-key harmony, grains on scale notes) will sound right.
    bool keyFits = false;

    double get (Feature f) const noexcept { return values[static_cast<std::size_t> (f)]; }

    static Features from (const analysis::AnalysisResult& melody, const music::Key& key) noexcept;
};

// Whether a melody detected in one key can be harmonised in another: every
// note of the detected key is in it (the relative major or minor, a mode), or
// they share the tonic and the third (natural and harmonic minor). Never for
// Chromatic, which has no harmony of its own.
bool keysFit (const analysis::KeyEstimate& detected, const music::Key& key) noexcept;

} // namespace thunder::generation
