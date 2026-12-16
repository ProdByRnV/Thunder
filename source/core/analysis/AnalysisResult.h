#pragma once

#include "KeyDetector.h"

#include <juce_data_structures/juce_data_structures.h>

namespace thunder::analysis
{

// What Thunder knows about a source's melody (PRD FR-GEN-001): the input to
// the layer generator, and what the source strip sums up. Made by
// MelodyAnalyzer on a background thread and never changed afterwards.
struct AnalysisResult
{
    // Enough sound was found to describe. When false only `key` may still say
    // something; every other value is at its default.
    bool valid = false;

    KeyEstimate key;

    // From the first sound to the last, in seconds: silence around the melody
    // doesn't count, rests inside it do.
    double seconds = 0.0;

    // Note density: how many notes (or chords) start, in all and per second.
    int noteCount = 0;
    float notesPerSecond = 0.0f;

    // Register, as note numbers (69 = A4 = 440 Hz): the lowest and highest
    // notes that matter, and the one in the middle of the time played.
    // hasRegister is false for sounds without clear notes (drums, noise).
    bool hasRegister = false;
    int lowNote = 0;
    int highNote = 0;
    int middleNote = 0;

    // How much of the time one clear note sounds, 0–1: near 1 for a melody
    // line, near 0 for chords and noise.
    float singleNoteShare = 0.0f;

    // Brightness: the spectral centroid in Hz, louder moments counting more.
    float brightnessHz = 0.0f;

    // Transient sharpness, 0–1: 1 = notes start at once and stand out (plucks,
    // keys), 0 = they swell in or flow into each other (pads, legato).
    float attackSharpness = 0.0f;

    // Integrated loudness (ITU-R BS.1770-4), as heard on two speakers.
    float loudnessLufs = -70.0f;

    // For saving. An invalid tree when there is no analysis.
    juce::ValueTree toValueTree() const;

    // Missing or damaged values make the whole analysis invalid: it can always
    // be made again from the source, so half of one is never used.
    static AnalysisResult fromValueTree (const juce::ValueTree& tree);
};

} // namespace thunder::analysis
