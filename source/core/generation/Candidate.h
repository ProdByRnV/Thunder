#pragma once

#include "Generator.h"
#include "SourceLoop.h"

#include "core/capture/CaptureTypes.h"
#include "core/params/Enums.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace thunder::generation
{

// A generated layer and what it sounds like (PRD FR-GEN-003): the settings to
// apply, and the layer they make from the source, rendered as a loop of whole
// bars. Never changed once made, so any thread may read it.
struct Candidate
{
    GeneratedSound sound;
    Locks locks; // as they were when it was made: applying it leaves these modules alone

    std::shared_ptr<const SourceLoop> source;

    // The layer alone, the same length as the source's loop. Layer Level and
    // Output Gain are not in it: they are added when it is played or saved, so
    // they can still be changed.
    juce::AudioBuffer<float> audio;

    // The loudest sample in each of kPeakCount equal slices, to draw it.
    static constexpr int kPeakCount = 256;
    std::vector<float> peaks;
};

// What a candidate is rendered with: its sound, alone and at unity level, with
// the performance controls at rest (they are for playing the applied sound).
params::ParamSnapshot renderSettings (const GeneratedSound& sound);

// [BG] Renders a candidate with an engine of its own, exactly as Thunder plays
// it live on a DAW loop: the loop runs until reverb, echoes and Auto Gain have
// settled, and the next time round is the candidate, joined end to start without
// a click. The same sound and source always give the same audio.
//
// `progress` gets the fraction done; once it returns false the result is null.
std::shared_ptr<const Candidate> renderCandidate (const GeneratedSound& sound, const Locks& locks,
                                                  std::shared_ptr<const SourceLoop> source, params::Quality quality,
                                                  const std::function<bool (float)>& progress = {});

// ---- Saving as WAV (PRD FR-GEN-009) --------------------------------------------------------------------------------

struct ExportSettings
{
    juce::File folder;
    capture::CaptureFormat format = capture::CaptureFormat::Int24;
    float gainDb = 0.0f; // Layer Level and Output Gain together

    bool operator== (const ExportSettings& other) const noexcept
    {
        return folder == other.folder && format == other.format && juce::exactlyEqual (gainDb, other.gainDb);
    }
};

// [BG] Writes a candidate next to the captures, named like one after its
// character and seed ("Thunder_Haze-48213_A-min_140bpm_4bars_….wav"). Turned
// down if the gain would take it over the safety limiter's ceiling. An empty
// File if it couldn't be written.
juce::File exportCandidate (const Candidate& candidate, const ExportSettings& settings);

} // namespace thunder::generation
