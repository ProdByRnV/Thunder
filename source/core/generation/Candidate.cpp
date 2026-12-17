#include "Candidate.h"

#include "core/capture/CaptureNaming.h"
#include "core/engine/ThunderEngine.h"

#include <algorithm>
#include <cmath>

namespace thunder::generation
{

using params::ParamId;

namespace
{
constexpr double kSettleSeconds = 12.0; // Auto Gain takes about 5 s, long reverbs and grains the rest
constexpr double kJoinSeconds = 0.050;  // the crossfade at the loop's end
constexpr int kBlock = 512;
constexpr float kCeilingDb = -0.3f; // the safety limiter's (dsp::SafetyLimiter)
} // namespace

params::ParamSnapshot renderSettings (const GeneratedSound& sound)
{
    auto settings = sound.sound;
    for (const auto& def : params::kParamDefs)
        if (def.group == params::Group::Perform)
            settings.set (def.param, def.def);

    settings.set (ParamId::outputMode, static_cast<float> (params::enumIndex (params::OutputMode::LayerOnly)));
    settings.set (ParamId::layerLevel, 0.0f);
    settings.set (ParamId::outputGain, 0.0f);
    settings.set (ParamId::safetyLimiter, 1.0f);
    return settings;
}

std::shared_ptr<const Candidate> renderCandidate (const GeneratedSound& sound, const Locks& locks,
                                                  std::shared_ptr<const SourceLoop> source, params::Quality quality,
                                                  const std::function<bool (float)>& progress)
{
    if (source == nullptr || source->getNumFrames() == 0)
        return nullptr;

    const auto& loop = *source;
    const auto frames = loop.getNumFrames();
    const auto settings = renderSettings (sound);

    auto engine = std::make_unique<ThunderEngine>();
    engine->prepare (loop.sampleRate, quality);

    // Output frames: the settling, then the loop, then enough of the next time
    // round to join the end to the start. Everything is late by the latency.
    const auto settle = static_cast<std::int64_t> (kSettleSeconds * loop.sampleRate);
    const auto join = std::min (frames, static_cast<int> (kJoinSeconds * loop.sampleRate));
    const auto first = settle + engine->getLatencySamples();
    const auto total = first + frames + join;

    auto candidate = std::make_shared<Candidate>();
    candidate->sound = sound;
    candidate->locks = locks;
    candidate->audio.setSize (2, frames);
    juce::AudioBuffer<float> next (2, join);
    juce::AudioBuffer<float> block (2, kBlock);

    // The loop is at its start when the settling ends.
    auto position = static_cast<int> ((frames - settle % frames) % frames);
    for (std::int64_t done = 0; done < total;)
    {
        if (progress && !progress (static_cast<float> (static_cast<double> (done) / static_cast<double> (total))))
            return nullptr;

        // A block ends where the loop does, as in a DAW.
        const auto n = static_cast<int> (std::min<std::int64_t> ({kBlock, frames - position, total - done}));
        for (int ch = 0; ch < 2; ++ch)
            block.copyFrom (ch, 0, loop.audio, ch, position, n);
        engine->process (block.getArrayOfWritePointers(), n, loop.transportAt (position), settings);

        for (int i = 0; i < n; ++i)
        {
            const auto at = done + i - first;
            if (at < 0)
                continue;
            for (int ch = 0; ch < 2; ++ch)
            {
                if (at < frames)
                    candidate->audio.setSample (ch, static_cast<int> (at), block.getSample (ch, i));
                else
                    next.setSample (ch, static_cast<int> (at - frames), block.getSample (ch, i));
            }
        }

        done += n;
        position = (position + n) % frames;
    }

    // What follows the loop's end fades into its start, so the repeat is as
    // continuous as the engine's own output.
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* out = candidate->audio.getWritePointer (ch);
        const auto* after = next.getReadPointer (ch);
        for (int i = 0; i < join; ++i)
        {
            const auto g = static_cast<float> (i) / static_cast<float> (join);
            out[i] = after[i] * (1.0f - g) + out[i] * g;
        }
    }

    candidate->peaks.resize (Candidate::kPeakCount);
    for (int slice = 0; slice < Candidate::kPeakCount; ++slice)
    {
        const auto from = static_cast<int> (static_cast<std::int64_t> (frames) * slice / Candidate::kPeakCount);
        const auto to = static_cast<int> (static_cast<std::int64_t> (frames) * (slice + 1) / Candidate::kPeakCount);
        candidate->peaks[static_cast<std::size_t> (slice)] =
            candidate->audio.getMagnitude (from, std::max (1, to - from));
    }

    candidate->source = std::move (source);
    if (progress && !progress (1.0f))
        return nullptr;
    return candidate;
}

juce::File exportCandidate (const Candidate& candidate, const ExportSettings& settings)
{
    if (candidate.source == nullptr || candidate.audio.getNumSamples() == 0)
        return {};

    const auto& loop = *candidate.source;
    capture::CaptureStart start;
    start.sampleRate = loop.sampleRate;
    start.bpm = loop.bpm;
    start.timeSigNumerator = loop.timeSigNumerator;
    start.timeSigDenominator = loop.timeSigDenominator;
    start.bars = loop.bars;
    start.source = capture::CaptureSource::Layer;
    start.keyRoot = candidate.sound.sound.getInt (ParamId::keyRoot);
    start.keyScale = candidate.sound.sound.getInt (ParamId::keyScale);

    const auto name = (candidate.sound.character + " " + seedToText (candidate.sound.seed)).trim();
    auto claimed = capture::claimCaptureFile (settings.folder,
                                              capture::buildCaptureName (start, name, juce::Time::getCurrentTime()));
    if (claimed.stream == nullptr)
        return {};

    const auto partial = capture::partialFileFor (claimed.finalFile);
    std::unique_ptr<juce::OutputStream> stream = std::move (claimed.stream);
    auto writer = capture::createWavWriter (stream, loop.sampleRate, settings.format);

    auto audio = candidate.audio;
    const auto peak = audio.getMagnitude (0, audio.getNumSamples());
    const auto ceiling = juce::Decibels::decibelsToGain (kCeilingDb);
    auto gain = juce::Decibels::decibelsToGain (settings.gainDb);
    if (peak * gain > ceiling)
        gain = ceiling / peak;
    audio.applyGain (gain);

    const auto written =
        writer != nullptr && writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()) && writer->flush();
    writer.reset(); // closes the file
    stream.reset();
    const auto finished = written ? capture::finishCaptureFile (partial, claimed.finalFile) : juce::File();
    if (finished == juce::File())
        partial.deleteFile();
    return finished;
}

} // namespace thunder::generation
