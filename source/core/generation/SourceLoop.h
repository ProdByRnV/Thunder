#pragma once

#include "core/host/TransportState.h"
#include "core/source/SourceBuffer.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <functional>
#include <memory>

namespace thunder::generation
{

// The song's tempo and meter, for sources that don't know their own.
struct SongTempo
{
    double bpm = TransportState::kFallbackBpm;
    int timeSigNumerator = TransportState::kFallbackNumerator;
    int timeSigDenominator = TransportState::kFallbackDenominator;
};

// The part of a source that candidates are made from: whole bars from its first
// bar line, in stereo at the song's sample rate, ready to loop (PRD FR-GEN-003).
// Never changed once made, so any thread may read it.
struct SourceLoop
{
    // The longest loop: as many bars as the longest capture, and short enough
    // that a set of candidates stays a reasonable size in memory.
    static constexpr int kMaxBars = 16;
    static constexpr double kMaxSeconds = 64.0;

    juce::AudioBuffer<float> audio;
    double sampleRate = 0.0;
    double bpm = TransportState::kFallbackBpm;
    int timeSigNumerator = TransportState::kFallbackNumerator;
    int timeSigDenominator = TransportState::kFallbackDenominator;
    int bars = 0;

    // Where the loop starts in the song, in quarter notes: where it was
    // captured, or the start of the song for a file.
    double songStart = 0.0;

    juce::String name; // the source's

    int getNumFrames() const noexcept { return audio.getNumSamples(); }
    double samplesPerQuarterNote() const noexcept { return sampleRate * 60.0 / bpm; }

    // The song playing at `frame` of the loop.
    TransportState transportAt (int frame) const noexcept;
};

// How many bars of a source make its loop. Captures know; a file is measured:
// its whole length if that is a whole number of bars, else the bars with sound
// in them (so a reverb tail that rings out doesn't count when it is quiet).
int countLoopBars (const source::SourceBuffer& source, double samplesPerBar);

// [BG] Cuts the loop out of `source`. A source that doesn't know its tempo
// follows `song`. Null if the loop would be silent, or `keepGoing` said stop.
std::shared_ptr<const SourceLoop> makeSourceLoop (const source::SourceBuffer& source, const SongTempo& song,
                                                  double sampleRate, const std::function<bool()>& keepGoing = {});

// [BG] `frames` frames at `toRate` of `input`, which is at `fromRate`, from input
// position `start`; silence outside it. Band-limited, so nothing aliases.
juce::AudioBuffer<float> resample (const juce::AudioBuffer<float>& input, double fromRate, double toRate, double start,
                                   int frames, const std::function<bool()>& keepGoing = {});

} // namespace thunder::generation
