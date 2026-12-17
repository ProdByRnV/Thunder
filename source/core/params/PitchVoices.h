#pragma once

#include "ParamDefs.h"

namespace thunder::params
{

// The parameters that set one pitch voice's shift. Pitch has two: its own, and
// Pitch B for two-part harmonies (PRD FR-PITCH-009).
struct PitchVoiceIds
{
    ParamId mode, octave, interval, direction, semitones, fine;
};

inline constexpr PitchVoiceIds kPitchVoiceA{ParamId::pitchMode,      ParamId::pitchOctave,    ParamId::pitchInterval,
                                            ParamId::pitchDirection, ParamId::pitchSemitones, ParamId::pitchFine};
inline constexpr PitchVoiceIds kPitchVoiceB{ParamId::pitchBMode,      ParamId::pitchBOctave,    ParamId::pitchBInterval,
                                            ParamId::pitchBDirection, ParamId::pitchBSemitones, ParamId::pitchBFine};

} // namespace thunder::params
