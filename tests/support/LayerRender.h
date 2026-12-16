#pragma once

#include "support/TestSignals.h"

#include "core/engine/ThunderEngine.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

// Synthetic melodies and offline renders of the layer, for the generator's
// tests and measurements.

namespace thunder::test
{

struct Tune
{
    std::vector<double> notes;
    double spacing = 0.5; // seconds from one note to the next
    double attack = 0.002;
    double decay = 0.2; // time constant in seconds; 0 = held
    int harmonics = 6;
};

// The tune over and over for `seconds`, as mono samples.
inline std::vector<float> playTune (const Tune& tune, double sampleRate, double seconds)
{
    std::vector<float> out (static_cast<std::size_t> (seconds * sampleRate), 0.0f);
    const auto length = 0.95 * tune.spacing;
    for (int n = 0; n * tune.spacing < seconds; ++n)
    {
        const auto start = static_cast<std::size_t> (n * tune.spacing * sampleRate);
        const auto tone = steadyTone (tune.notes[static_cast<std::size_t> (n) % tune.notes.size()], sampleRate, length,
                                      tune.harmonics, 0.25f);
        for (std::size_t i = 0; i < tone.size() && start + i < out.size(); ++i)
        {
            const auto t = static_cast<double> (i) / sampleRate;
            auto e = std::min ({1.0, t / tune.attack, (length - t) / 0.02});
            if (tune.decay > 0.0)
                e *= std::exp (-t / tune.decay);
            out[start + i] += tone[i] * static_cast<float> (std::max (0.0, e));
        }
    }
    return out;
}

inline juce::AudioBuffer<float> asStereo (const std::vector<float>& mono)
{
    juce::AudioBuffer<float> audio (2, static_cast<int> (mono.size()));
    for (int ch = 0; ch < 2; ++ch)
        audio.copyFrom (ch, 0, mono.data(), static_cast<int> (mono.size()));
    return audio;
}

// `input` through the whole engine with the song playing from its start at
// 120 BPM. The output is the plugin's, so `snapshot`'s Output Mode counts.
inline juce::AudioBuffer<float> renderLayer (const std::vector<float>& input, const params::ParamSnapshot& snapshot,
                                             double sampleRate)
{
    auto engine = std::make_unique<ThunderEngine>();
    engine->prepare (sampleRate);
    auto audio = asStereo (input);
    constexpr int kBlock = 512;
    for (int start = 0; start < audio.getNumSamples(); start += kBlock)
    {
        TransportState transport;
        transport.isPlaying = true;
        transport.hasHostInfo = true;
        transport.samplePosition = start;
        transport.ppqPosition = start / transport.samplesPerQuarterNote (sampleRate);
        transport.ppqLastBarStart = std::floor (transport.ppqPosition / 4.0) * 4.0;
        float* channels[] = {audio.getWritePointer (0, start), audio.getWritePointer (1, start)};
        engine->process (channels, std::min (kBlock, audio.getNumSamples() - start), transport, snapshot);
    }
    return audio;
}

} // namespace thunder::test
