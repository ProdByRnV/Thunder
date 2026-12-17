#pragma once

#include <juce_core/juce_core.h>

// Names used in Thunder's saved state (ARCHITECTURE §9.2). They are part of the
// saved-file format: never rename one; add new ones instead.

namespace thunder::state::ids
{

inline const juce::Identifier root{"ThunderState"};
inline const juce::Identifier stateVersion{"stateVersion"};
inline const juce::Identifier pluginVersion{"pluginVersion"};

// Host parameters, as written by juce::AudioProcessorValueTreeState: one
// <PARAM id="…" value="…"/> per parameter, values in real units.
inline const juce::Identifier parameters{"PARAMETERS"};
inline const juce::Identifier parameter{"PARAM"};
inline const juce::Identifier parameterId{"id"};
inline const juce::Identifier parameterValue{"value"};

inline const juce::Identifier session{"Session"};
inline const juce::Identifier presetName{"presetName"};
inline const juce::Identifier presetModified{"presetModified"};
inline const juce::Identifier presetKey{"presetKey"};
inline const juce::Identifier captureBars{"captureBars"};
inline const juce::Identifier captureSource{"captureSource"};
inline const juce::Identifier uiScale{"uiScale"};
inline const juce::Identifier uiView{"uiView"};
inline const juce::Identifier quality{"quality"};
inline const juce::Identifier captureTail{"captureTail"};
inline const juce::Identifier captureLoop{"captureLoop"};
inline const juce::Identifier keyAutoDetect{"keyAutoDetect"};

// The session's source (PRD §9.12, FR-INPUT-004): a child of Session.
inline const juce::Identifier source{"Source"};
inline const juce::Identifier sourcePath{"path"};
inline const juce::Identifier sourceGridOffset{"gridOffsetSamples"};
inline const juce::Identifier sourceCaptured{"captured"};
inline const juce::Identifier sourceBpm{"bpm"};
inline const juce::Identifier sourceBars{"bars"};
inline const juce::Identifier sourceTimeSigNumerator{"timeSigNumerator"};
inline const juce::Identifier sourceTimeSigDenominator{"timeSigDenominator"};
inline const juce::Identifier sourceSongStart{"songStart"}; // quarter notes; captures only
inline const juce::Identifier sourceEmbedded{"embedded"};   // FLAC, base64

// Morph's sound B (PRD §9.12 morphSoundB, FR-PLAY-002): a child of Session
// holding one ThunderPreset document (perform::SoundB).
inline const juce::Identifier morphSoundB{"MorphB"};

// The capture tray (PRD §9.12 captureTray, FR-CAPT-011): a child of Session
// (capture::CaptureTray).
inline const juce::Identifier captureTray{"CaptureTray"};

// Layer generation (PRD §9.12 genSeed, genIntensity, genLocks, genHistory;
// generation::Workbench): a child of Session, there once it has been used.
inline const juce::Identifier generation{"Generation"};
inline const juce::Identifier generationSeed{"seed"};
inline const juce::Identifier generationIntensity{"intensity"};
inline const juce::Identifier generationLocks{"locks"}; // the modules' group ids, spaced
inline const juce::Identifier generationDone{"done"};   // how many of the steps aren't undone
inline const juce::Identifier generatedSet{"Set"};
inline const juce::Identifier generatedFirst{"first"}; // the set from before the oldest step
inline const juce::Identifier generatedFrom{"From"};   // the key and locked modules it was made with
inline const juce::Identifier appliedSound{"Applied"};
inline const juce::Identifier appliedName{"name"};
inline const juce::Identifier appliedBefore{"Before"};
inline const juce::Identifier appliedAfter{"After"};

// The drawn shape (state::shapeCurveToTree): a child of Session, of a preset
// file, and of the sounds generation keeps. Left out while it is the default.
inline const juce::Identifier shapeCurve{"ShapeCurve"};
inline const juce::Identifier shapePoint{"Point"};
inline const juce::Identifier shapePointAt{"at"};
inline const juce::Identifier shapePointLevel{"level"};
inline const juce::Identifier shapePointBend{"bend"};

// The host program last set or reported (PRD §9.12, FR-PRESET-015).
inline const juce::Identifier presetProgram{"presetProgram"};

} // namespace thunder::state::ids
