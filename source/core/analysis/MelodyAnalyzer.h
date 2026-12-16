#pragma once

#include "AnalysisResult.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <functional>
#include <vector>

namespace thunder::analysis
{

// Describes the melody in a whole source (PRD FR-GEN-001, ARCHITECTURE §7.5,
// §11). Background threads only: it allocates and takes a while (well under a
// second for a few bars).
//
// - Key: KeyDetector over the whole source.
// - Note density: onsets from the spectral flux of a log-magnitude spectrogram
//   with about two bands per semitone, compared with a version of the earlier
//   frame widened by one band each way so vibrato isn't taken for new notes
//   (S. Böck and G. Widmer, "Maximum Filter Vibrato Suppression for Onset
//   Detection", DAFx-13, 2013). An onset is a peak of the flux that stands out
//   from its surroundings and from the source's own typical peaks. Where a
//   legato line moves to a new pitch without one, the pitch tracker's change of
//   note counts as the start.
// - Register: the pitch tracker's notes for single lines. For chords, which it
//   doesn't follow, the spectral peaks that aren't overtones of a lower one.
//   Notes held for only a tiny share of the time are left out.
// - Brightness: the spectral centroid of each frame, averaged on a logarithmic
//   scale (as pitch is heard) with louder frames counting more.
// - Attack sharpness: for each onset, how steeply the level rises and by how
//   much, averaged over the onsets.
// - Loudness: integrated, gated loudness (ITU-R BS.1770-4).
//
// Level-independent except for loudness: a quiet recording is described like a
// loud one. The same source at another sample rate gives the same answer within
// small tolerances.
class MelodyAnalyzer
{
public:
    // Asked now and then; return false to give up (a newer source was chosen,
    // or the plugin is closing). The result is then invalid.
    using KeepGoing = std::function<bool()>;

    static AnalysisResult analyse (const juce::AudioBuffer<float>& audio, double sampleRate,
                                   const KeepGoing& keepGoing = {});

    // Integrated loudness in LUFS; −70 for silence. One channel counts as
    // played on both speakers. Exposed for tests.
    static double integratedLoudness (const juce::AudioBuffer<float>& audio, double sampleRate);
};

} // namespace thunder::analysis
