#include "ParamHelp.h"

namespace thunder::ui::help
{

using params::ParamId;

juce::String describe (ParamId id)
{
    switch (id)
    {
        // Output
        case ParamId::outputMode:
            return "Blend mixes the layer with your melody; Layer only plays the layer by itself.";
        case ParamId::mix:
            return "The balance between your melody and the layer, in Blend.";
        case ParamId::inputGain:
            return "The level going into Thunder.";
        case ParamId::layerLevel:
            return "The level of the layer before it is mixed.";
        case ParamId::outputGain:
            return "The level coming out of Thunder.";
        case ParamId::autoGain:
            return "Keeps the layer at a steady level under your melody, whatever the other settings.";
        case ParamId::safetyLimiter:
            return "Keeps the output from going over -0.3 dBFS.";

        // Key
        case ParamId::keyRoot:
            return "The key your melody is in. Interval mode stays in this key.";
        case ParamId::keyScale:
            return "The scale of the key your melody is in.";

        // Pitch
        case ParamId::pitchOn:
            return "Switches pitch shifting on or off.";
        case ParamId::pitchMode:
            return "Octave shifts by whole octaves, Interval adds an in-key interval to each note, Semitone shifts by "
                   "a fixed amount.";
        case ParamId::pitchOctave:
            return "How many octaves the layer moves up or down.";
        case ParamId::pitchInterval:
            return "The in-key interval added above or below each note.";
        case ParamId::pitchDirection:
            return "Whether the interval goes up or down.";
        case ParamId::pitchSemitones:
            return "A fixed shift in semitones.";
        case ParamId::pitchFine:
            return "Fine tuning in cents.";
        case ParamId::pitchBOn:
            return "Adds a second pitch voice, for two-part harmonies.";
        case ParamId::pitchBMode:
            return "How the second voice is shifted: by whole octaves, by an in-key interval, or by a fixed amount.";
        case ParamId::pitchBOctave:
            return "How many octaves the second voice moves up or down.";
        case ParamId::pitchBInterval:
            return "The second voice's in-key interval above or below each note.";
        case ParamId::pitchBDirection:
            return "Whether the second voice's interval goes up or down.";
        case ParamId::pitchBSemitones:
            return "The second voice's fixed shift in semitones.";
        case ParamId::pitchBFine:
            return "The second voice's fine tuning in cents.";
        case ParamId::pitchBLevel:
            return "How loud the second voice is next to the first. Together they stay as loud as one.";
        case ParamId::pitchFormant:
            return "Keeps voices sounding natural when the pitch goes up.";
        case ParamId::pitchMix:
            return "How much of the shifted sound the layer uses.";

        // Time
        case ParamId::timeOn:
            return "Switches halftime on or off.";
        case ParamId::halftimeSpeed:
            return "Plays the start of each bar at half or quarter speed, keeping its pitch, so the layer moves at a "
                   "slower feel.";
        case ParamId::halftimeSmooth:
            return "Softens the jump at the start of each bar.";
        case ParamId::timeReverse:
            return "Plays each beat or bar of the layer backwards, in time with your song (each one plays the one "
                   "before it). Off for Halftime.";

        // Grains
        case ParamId::grainOn:
            return "Switches the grain cloud on or off.";
        case ParamId::grainAmount:
            return "How much of the layer is made of grains.";
        case ParamId::grainSize:
            return "The length of each grain.";
        case ParamId::grainDensity:
            return "How many grains start each second.";
        case ParamId::grainPosSpread:
            return "How far back in time grains can reach.";
        case ParamId::grainPitchSpread:
            return "How far each grain's pitch can wander.";
        case ParamId::grainPanSpread:
            return "How widely grains spread across the stereo field.";
        case ParamId::grainReverse:
            return "The chance that a grain plays backwards.";
        case ParamId::grainScaleLock:
            return "Keeps grain pitches to intervals that stay in your key: fourths, fifths and octaves.";
        case ParamId::grainSync:
            return "Starts grains in time with your song.";
        case ParamId::grainFreeze:
            return "Holds the grains on the sound they have now, so it sustains.";

        // Static
        case ParamId::staticOn:
            return "Switches Static's random movement on or off.";
        case ParamId::staticAmount:
            return "How far Static moves the controls it reaches.";
        case ParamId::staticRate:
            return "How fast Static moves.";
        case ParamId::staticSync:
            return "Moves in note values of your song's tempo instead of a free rate.";
        case ParamId::staticRateSynced:
            return "How fast Static moves, in note values.";
        case ParamId::staticCharacter:
            return "Smooth glides, Stepped jumps from value to value, Spark fires sudden bursts that fade.";
        case ParamId::staticTgtPosition:
            return "Lets Static move how far back the grains reach.";
        case ParamId::staticTgtPitch:
            return "Lets Static widen the grains' pitch spread.";
        case ParamId::staticTgtFilter:
            return "Lets Static move the layer's filters.";
        case ParamId::staticTgtPan:
            return "Lets Static move the layer left and right.";
        case ParamId::staticTgtLevel:
            return "Lets Static dip the layer's level.";

        // Space
        case ParamId::spaceOn:
            return "Switches the reverb on or off.";
        case ParamId::spaceMode:
            return "The character of the reverb.";
        case ParamId::spaceMix:
            return "How much reverb the layer gets.";
        case ParamId::spaceDecay:
            return "How long the reverb rings.";
        case ParamId::spacePreDelay:
            return "The gap before the reverb starts.";
        case ParamId::spaceDamping:
            return "Darkens the reverb's tail.";
        // Chain
        case ParamId::chainSlot1:
        case ParamId::chainSlot2:
        case ParamId::chainSlot3:
        case ParamId::chainSlot4:
        case ParamId::chainSlot5:
        case ParamId::chainSlot6:
        case ParamId::chainSlot7:
            return "Which module is at this place in the chain. Drag the modules in the chain to change the order.";

        case ParamId::spaceSwell:
            return "Plays the reverb backwards so it swells into each beat or bar (each one swells with the reverb "
                   "of the one before).";
        case ParamId::spacePreDelaySync:
            return "Sets the pre-delay as a note value at your song's tempo.";
        case ParamId::spacePreDelayNote:
            return "The pre-delay as a note value. A note longer than 250 ms at your tempo is halved until it fits, "
                   "so it stays on the beat.";

        // Tone
        case ParamId::toneOn:
            return "Switches the layer's filters on or off.";
        case ParamId::hpFreq:
            return "Removes the layer's low end below this frequency.";
        case ParamId::hpSlope:
            return "How steeply the high-pass cuts, in dB per octave.";
        case ParamId::lpFreq:
            return "Removes the layer's high end above this frequency.";
        case ParamId::lpSlope:
            return "How steeply the low-pass cuts, in dB per octave.";
        case ParamId::toneMidFreq:
            return "The centre of the mid band, between the two filters.";
        case ParamId::toneMidGain:
            return "Boosts or cuts the layer around the mid frequency. At 0 dB it does nothing.";

        // Width
        case ParamId::widthOn:
            return "Switches stereo width on or off.";
        case ParamId::widthAmount:
            return "The layer's stereo width: 0% is mono, 100% unchanged, 200% extra wide.";
        case ParamId::autopanOn:
            return "Moves the layer from side to side in time with your song.";
        case ParamId::autopanRate:
            return "How fast the layer moves from side to side, in note values.";
        case ParamId::autopanDepth:
            return "How far the layer moves from side to side.";

        // Shape
        case ParamId::shapeOn:
            return "Switches the rhythmic volume shape on or off.";
        case ParamId::shapeType:
            return "The volume shape repeated in time with your song.";
        case ParamId::shapeCustom:
            return "Plays the shape you draw instead of a built-in one.";
        case ParamId::shapeRate:
            return "How long one shape lasts, in note values.";
        case ParamId::shapeDepth:
            return "How deep the shape cuts into the layer's volume.";
        case ParamId::shapeSmooth:
            return "Softens the shape's edges.";

        // Duck
        case ParamId::duckOn:
            return "Switches ducking on or off.";
        case ParamId::duckAmount:
            return "How much quieter the layer gets while your melody plays.";
        case ParamId::duckRelease:
            return "How quickly the layer comes back up after your melody.";
        case ParamId::duckMode:
            return "Envelope turns the whole layer down while your melody plays; Spectral only the parts of its sound "
                   "where your melody is.";

        // Performance
        case ParamId::morphAmount:
            return "Moves the sound from A (your settings) towards sound B.";
        case ParamId::stormAmount:
            return "Builds the storm: denser, wider grains, a bigger reverb, a brighter and louder layer and more "
                   "Static, all at once. At 0% the sound is just your settings.";
        case ParamId::strikeClap:
            return "While held, the layer's pitch dives an octave and the reverb swells.";
        case ParamId::strikeScatter:
            return "While held, the grains scatter: position, pitch and pan spread go to their maximum.";
        case ParamId::riserBars:
            return "How many bars a rise lasts.";
        case ParamId::riserGo:
            return "Starts a rise: Storm climbs to 100% and drops back on a bar line, the chosen number of bars "
                   "from the nearest one.";
        case ParamId::variationAmount:
            return "Changes the grains a little on every bar, the same way each time the same bar plays.";
    }

    // Only an ID outside the table gets here (every parameter has a case above).
    return "A Thunder control.";
}

juce::String name (ParamId id)
{
    const auto& def = params::paramDef (id);
    return juce::String::fromUTF8 (def.name.data(), static_cast<int> (def.name.size()));
}

juce::String tooltip (ParamId id, const juce::RangedAudioParameter& parameter)
{
    const auto& def = params::paramDef (id);
    auto text = name (id) + ": " + describe (id);

    if (def.kind == params::Kind::Float || def.kind == params::Kind::Int)
        text << "\n"
             << parameter.getCurrentValueAsText() << "  (" << parameter.getText (0.0f, 32) << " to "
             << parameter.getText (1.0f, 32) << ")";

    return text;
}

} // namespace thunder::ui::help
