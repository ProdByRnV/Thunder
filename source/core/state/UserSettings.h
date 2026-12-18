#pragma once

#include "core/capture/CaptureTypes.h"

#include <juce_core/juce_core.h>

namespace thunder::state
{

// Global settings shared by every Thunder instance and session (ARCHITECTURE
// §9.1), stored in `Thunder/settings.xml` in the user's app-data folder.
// Settings are added here as their features arrive.
//
// Message thread only. Each call reads or writes the file, so instances never
// work from a stale copy.
struct UserSettings
{
    juce::File capturesFolder;                                            // empty → the default
    capture::CaptureFormat captureFormat = capture::CaptureFormat::Int24; // PRD FR-CAPT-005
    int deleteCapturesAfterDays = 0; // 0 (never), 7, 30 or 90 (PRD FR-CAPT-010)
    bool preservePresetSession = true; // keep Key, Scale and Output Mode when loading presets (FR-PRESET-006)
    juce::String presetAuthor;         // remembered after the first save (UI.md §9.16)
    float uiScale = 0.0f;              // the editor size last chosen (UI.md §10.3); 0 = not set
    bool showTooltips = true;          // UI.md §10.3
    bool spectrumByDefault = false;    // the visualiser view for projects that haven't chosen one (UI.md §10.3)
    int visualiserBars = 2;            // the waveform's time window: 1, 2 or 4 bars (UI.md §10.1)
    bool showDry = true;               // the dry signal in the waveform and the spectrum
    bool showGrains = true;            // the live grain view (UI.md §9.19)

    // Reduce Motion (PRD UI-FX-005, UI.md §12.5): no lightning, flashes or
    // other animation. Until it is chosen, the editor follows the operating
    // system's "reduce animations" setting where it can read it.
    bool reduceMotion = false;
    bool reduceMotionChosen = false;
    int frameRate = 60; // 60 or 30 animation updates a second (UI.md §10.3, PRD UI-FX-004)

    // Favourite presets (PRD FR-PRESET-004), by their library key.
    static constexpr int kMaxFavourites = 10000;
    juce::StringArray favouritePresets;

    // `<user documents>/Thunder/Captures`.
    static juce::File defaultCapturesFolder();

    // The folder captures go to: the chosen one, or the default.
    juce::File getCapturesFolder() const;

    // `Thunder/settings.xml` in the user's app-data folder.
    static juce::File defaultFile();

    // Missing or unreadable settings give the defaults.
    static UserSettings load (const juce::File& file = defaultFile());

    // Returns false if the file couldn't be written.
    bool save (const juce::File& file = defaultFile()) const;

    bool operator== (const UserSettings& other) const noexcept
    {
        return capturesFolder == other.capturesFolder && captureFormat == other.captureFormat &&
               deleteCapturesAfterDays == other.deleteCapturesAfterDays &&
               preservePresetSession == other.preservePresetSession && presetAuthor == other.presetAuthor &&
               juce::exactlyEqual (uiScale, other.uiScale) && showTooltips == other.showTooltips &&
               spectrumByDefault == other.spectrumByDefault && visualiserBars == other.visualiserBars &&
               showDry == other.showDry && showGrains == other.showGrains && reduceMotion == other.reduceMotion &&
               reduceMotionChosen == other.reduceMotionChosen && frameRate == other.frameRate &&
               favouritePresets == other.favouritePresets;
    }
};

} // namespace thunder::state
