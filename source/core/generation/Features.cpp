#include "Features.h"

#include <algorithm>
#include <cmath>

namespace thunder::generation
{

namespace
{
// `value` on a logarithmic scale between `low` (−1) and `high` (1).
double onLogScale (double value, double low, double high) noexcept
{
    if (!(value > 0.0))
        return 0.0;
    return std::clamp (2.0 * std::log (value / low) / std::log (high / low) - 1.0, -1.0, 1.0);
}
} // namespace

bool keysFit (const analysis::KeyEstimate& detected, const music::Key& key) noexcept
{
    if (!detected.valid || key.scale == params::Scale::Chromatic)
        return false;

    const music::Key heard{static_cast<int> (params::enumIndex (detected.root)), detected.scale};
    const music::Key chosen{key.root, music::parentScale (key.scale)};

    auto allShared = true;
    for (int note = 0; note < music::kSemitonesPerOctave; ++note)
        allShared = allShared && (!heard.contains (note) || chosen.contains (note));
    if (allShared)
        return true;

    const auto hasMinorThird = [] (const music::Key& k) { return k.contains (k.root + 3) && !k.contains (k.root + 4); };
    return heard.root == chosen.root && hasMinorThird (heard) == hasMinorThird (chosen);
}

Features Features::from (const analysis::AnalysisResult& melody, const music::Key& key) noexcept
{
    Features f;
    f.keyFits = keysFit (melody.key, key);
    if (!melody.valid)
        return f;

    const auto put = [&f] (Feature feature, double value)
    { f.values[static_cast<std::size_t> (feature)] = std::clamp (value, -1.0, 1.0); };
    put (Feature::density, onLogScale (static_cast<double> (melody.notesPerSecond), 0.5, 8.0));
    if (melody.hasRegister)
        put (Feature::registerHeight, (melody.middleNote - 60) / 24.0);
    put (Feature::brightness, onLogScale (static_cast<double> (melody.brightnessHz), 300.0, 4000.0));
    put (Feature::sharpness, 2.0 * static_cast<double> (melody.attackSharpness) - 1.0);
    put (Feature::singleLine, 2.0 * static_cast<double> (melody.singleNoteShare) - 1.0);
    return f;
}

} // namespace thunder::generation
