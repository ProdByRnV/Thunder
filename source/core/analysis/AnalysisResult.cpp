#include "AnalysisResult.h"

#include <cmath>

namespace thunder::analysis
{

namespace
{
const juce::Identifier kType{"MelodyAnalysis"};
const juce::Identifier kVersion{"version"};
const juce::Identifier kSeconds{"seconds"};
const juce::Identifier kNoteCount{"noteCount"};
const juce::Identifier kNotesPerSecond{"notesPerSecond"};
const juce::Identifier kLowNote{"lowNote"};
const juce::Identifier kHighNote{"highNote"};
const juce::Identifier kMiddleNote{"middleNote"};
const juce::Identifier kSingleNoteShare{"singleNoteShare"};
const juce::Identifier kBrightnessHz{"brightnessHz"};
const juce::Identifier kAttackSharpness{"attackSharpness"};
const juce::Identifier kLoudnessLufs{"loudnessLufs"};
const juce::Identifier kKeyRoot{"keyRoot"};
const juce::Identifier kKeyScale{"keyScale"};
const juce::Identifier kKeyConfidence{"keyConfidence"};
const juce::Identifier kKeySeconds{"keySeconds"};

// Raised when a value starts to mean something else: older analyses are then
// made again instead of being misread.
constexpr int kCurrentVersion = 1;

// Reads a number that must be present and within [min, max].
bool read (const juce::ValueTree& tree, const juce::Identifier& id, double min, double max, double& value)
{
    if (!tree.hasProperty (id))
        return false;
    const auto& v = tree[id];
    if (v.isString() && !v.toString().trim().containsOnly ("+-.0123456789eE"))
        return false;
    value = static_cast<double> (v);
    return std::isfinite (value) && value >= min && value <= max;
}
} // namespace

juce::ValueTree AnalysisResult::toValueTree() const
{
    if (!valid)
        return {};

    juce::ValueTree tree{kType};
    tree.setProperty (kVersion, kCurrentVersion, nullptr);
    tree.setProperty (kSeconds, seconds, nullptr);
    tree.setProperty (kNoteCount, noteCount, nullptr);
    tree.setProperty (kNotesPerSecond, static_cast<double> (notesPerSecond), nullptr);
    if (hasRegister)
    {
        tree.setProperty (kLowNote, lowNote, nullptr);
        tree.setProperty (kHighNote, highNote, nullptr);
        tree.setProperty (kMiddleNote, middleNote, nullptr);
    }
    tree.setProperty (kSingleNoteShare, static_cast<double> (singleNoteShare), nullptr);
    tree.setProperty (kBrightnessHz, static_cast<double> (brightnessHz), nullptr);
    tree.setProperty (kAttackSharpness, static_cast<double> (attackSharpness), nullptr);
    tree.setProperty (kLoudnessLufs, static_cast<double> (loudnessLufs), nullptr);
    if (key.valid)
    {
        tree.setProperty (kKeyRoot, static_cast<int> (params::enumIndex (key.root)), nullptr);
        tree.setProperty (kKeyScale, static_cast<int> (params::enumIndex (key.scale)), nullptr);
        tree.setProperty (kKeyConfidence, static_cast<double> (key.confidence), nullptr);
        tree.setProperty (kKeySeconds, key.seconds, nullptr);
    }
    return tree;
}

AnalysisResult AnalysisResult::fromValueTree (const juce::ValueTree& tree)
{
    if (!tree.hasType (kType) || static_cast<int> (tree[kVersion]) != kCurrentVersion)
        return {};

    AnalysisResult r;
    double count = 0.0, density = 0.0, share = 0.0, brightness = 0.0, sharpness = 0.0, loudness = 0.0;
    if (!read (tree, kSeconds, 0.0, 1.0e6, r.seconds) || !read (tree, kNoteCount, 0.0, 1.0e7, count) ||
        !read (tree, kNotesPerSecond, 0.0, 1000.0, density) || !read (tree, kSingleNoteShare, 0.0, 1.0, share) ||
        !read (tree, kBrightnessHz, 0.0, 1.0e5, brightness) || !read (tree, kAttackSharpness, 0.0, 1.0, sharpness) ||
        !read (tree, kLoudnessLufs, -200.0, 100.0, loudness))
        return {};

    r.noteCount = static_cast<int> (count);
    r.notesPerSecond = static_cast<float> (density);
    r.singleNoteShare = static_cast<float> (share);
    r.brightnessHz = static_cast<float> (brightness);
    r.attackSharpness = static_cast<float> (sharpness);
    r.loudnessLufs = static_cast<float> (loudness);

    if (tree.hasProperty (kLowNote))
    {
        double low = 0.0, high = 0.0, middle = 0.0;
        if (!read (tree, kLowNote, 0.0, 127.0, low) || !read (tree, kHighNote, low, 127.0, high) ||
            !read (tree, kMiddleNote, low, high, middle))
            return {};
        r.hasRegister = true;
        r.lowNote = static_cast<int> (low);
        r.highNote = static_cast<int> (high);
        r.middleNote = static_cast<int> (middle);
    }

    if (tree.hasProperty (kKeyRoot))
    {
        double root = 0.0, scale = 0.0, confidence = 0.0;
        if (!read (tree, kKeyRoot, 0.0, static_cast<double> (params::kKeyRootNames.size() - 1), root) ||
            !read (tree, kKeyScale, 0.0, static_cast<double> (params::kScaleNames.size() - 1), scale) ||
            !read (tree, kKeyConfidence, 0.0, 1.0, confidence) || !read (tree, kKeySeconds, 0.0, 1.0e6, r.key.seconds))
            return {};
        r.key.valid = true;
        r.key.root = static_cast<params::KeyRoot> (static_cast<int> (root));
        r.key.scale = static_cast<params::Scale> (static_cast<int> (scale));
        r.key.confidence = static_cast<float> (confidence);
    }

    r.valid = true;
    return r;
}

} // namespace thunder::analysis
