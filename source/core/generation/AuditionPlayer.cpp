#include "AuditionPlayer.h"

#include "core/capture/CaptureController.h"

#include <algorithm>
#include <cmath>

namespace thunder::generation
{

namespace
{
// The song is at the candidate's tempo when they agree this closely: 3 ms apart
// after a minute, long before the two are heard as out of time.
constexpr double kTempoTolerance = 5.0e-5;
} // namespace

AuditionPlayer::~AuditionPlayer()
{
    delete incoming.load();
    for (auto& slot : finished)
        delete slot.load();
    if (previous.handle != current.handle)
        delete previous.handle;
    delete current.handle;
}

void AuditionPlayer::prepare (double newSampleRate, int maxChunkSize)
{
    sampleRate = newSampleRate;
    fadeLength = std::max (1, static_cast<int> (kFadeSeconds * sampleRate));
    for (std::size_t ch = 0; ch < 2; ++ch)
    {
        melodyBuffer[ch].assign (static_cast<std::size_t> (maxChunkSize), 0.0f);
        layerBuffer[ch].assign (static_cast<std::size_t> (maxChunkSize), 0.0f);
        melodyChannels[ch] = melodyBuffer[ch].data();
        layerChannels[ch] = layerBuffer[ch].data();
    }
    liveGain.assign (static_cast<std::size_t> (maxChunkSize), 1.0f);
}

void AuditionPlayer::play (std::shared_ptr<const Candidate> candidate)
{
    collectGarbage();
    if (candidate == wanted)
        return;

    wanted = candidate;
    auto* handle = new Handle{std::move (candidate)};

    // Still there if the audio thread hadn't taken it: nobody else has it.
    delete incoming.exchange (handle, std::memory_order_acq_rel);
}

void AuditionPlayer::collectGarbage()
{
    for (auto& slot : finished)
        delete slot.exchange (nullptr, std::memory_order_acq_rel);
}

bool AuditionPlayer::playable (const Handle* handle) const noexcept
{
    return handle != nullptr && handle->candidate != nullptr && handle->candidate->audio.getNumSamples() > 0 &&
           juce::exactlyEqual (handle->candidate->source->sampleRate, sampleRate);
}

void AuditionPlayer::startFadeTo (Voice voice) noexcept
{
    previous = current;
    current = voice;
    fadeLeft = fadeLength;
}

void AuditionPlayer::takeRequest() noexcept
{
    if (fadeLeft > 0)
        return;

    // The fade is over: give the old candidate back. If the message thread
    // hasn't emptied the slots yet, try again next chunk.
    if (previous.handle != nullptr && previous.handle != current.handle)
    {
        for (auto& slot : finished)
        {
            Handle* empty = nullptr;
            if (slot.compare_exchange_strong (empty, previous.handle, std::memory_order_acq_rel))
            {
                previous.handle = nullptr;
                break;
            }
        }
        if (previous.handle != nullptr)
            return;
    }
    previous.handle = nullptr;

    if (incoming.load (std::memory_order_relaxed) == nullptr)
        return;
    auto* handle = incoming.exchange (nullptr, std::memory_order_acq_rel);
    if (handle == nullptr)
        return;

    // Another candidate of the same loop carries on from the same place.
    Voice next{handle, 0};
    if (playable (handle) && playable (current.handle) &&
        handle->candidate->audio.getNumSamples() == current.handle->candidate->audio.getNumSamples())
        next.frame = current.frame;
    startFadeTo (next);
}

void AuditionPlayer::followSong (const TransportState& transport) noexcept
{
    const auto wasFollowing = following;
    following = false;
    if (!playable (current.handle) || !transport.isPlaying || !transport.hasHostInfo)
        return;

    const auto& loop = *current.handle->candidate->source;
    if (std::abs (transport.bpm / loop.bpm - 1.0) > kTempoTolerance)
        return;
    following = true;

    const auto frames = loop.getNumFrames();
    const auto samplesPerQuarter = loop.samplesPerQuarterNote();
    auto expected =
        std::fmod ((transport.ppqPosition - loop.songStart) * samplesPerQuarter, static_cast<double> (frames));
    if (expected < 0.0)
        expected += frames;
    const auto frame = static_cast<int> (std::llround (expected)) % frames;

    const auto apart = std::abs (frame - current.frame);
    const auto difference = std::min (apart, frames - apart); // around the loop
    if (difference == 0)
        return;

    // Just started fading in: it can simply start in the right place.
    if (fadeLeft == fadeLength)
    {
        current.frame = frame;
        return;
    }

    // Some hosts round their position, so once it is in time only a real jump
    // moves it. While another fade runs, it waits for that to end.
    if (wasFollowing && difference <= capture::CaptureController::kPositionTolerance * samplesPerQuarter)
        return;
    if (fadeLeft == 0 && previous.handle == nullptr)
        startFadeTo ({current.handle, frame});
    else
        following = false;
}

void AuditionPlayer::read (Voice& voice, int index, float gain) noexcept
{
    const auto i = static_cast<std::size_t> (index);
    if (!playable (voice.handle))
    {
        liveGain[i] += gain;
        return;
    }

    const auto& candidate = *voice.handle->candidate;
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto c = static_cast<std::size_t> (ch);
        melodyBuffer[c][i] += gain * candidate.source->audio.getReadPointer (ch)[voice.frame];
        layerBuffer[c][i] += gain * candidate.audio.getReadPointer (ch)[voice.frame];
    }
    if (++voice.frame >= candidate.audio.getNumSamples())
        voice.frame = 0;
}

bool AuditionPlayer::begin (const TransportState& transport, int numSamples) noexcept
{
    takeRequest();
    if (offlineRender || (!playable (current.handle) && (fadeLeft == 0 || !playable (previous.handle))))
    {
        fadeLeft = 0;
        position.store (-1.0f, std::memory_order_relaxed);
        return false;
    }

    followSong (transport);

    const auto count = static_cast<std::size_t> (numSamples);
    std::fill_n (liveGain.begin(), count, 0.0f);
    for (std::size_t ch = 0; ch < 2; ++ch)
    {
        std::fill_n (melodyBuffer[ch].begin(), count, 0.0f);
        std::fill_n (layerBuffer[ch].begin(), count, 0.0f);
    }

    for (int i = 0; i < numSamples; ++i)
    {
        if (fadeLeft > 0)
        {
            const auto out = static_cast<float> (fadeLeft) / static_cast<float> (fadeLength);
            read (previous, i, out);
            read (current, i, 1.0f - out);
            --fadeLeft;
        }
        else
        {
            read (current, i, 1.0f);
        }
    }

    position.store (playable (current.handle)
                        ? static_cast<float> (current.frame) /
                              static_cast<float> (current.handle->candidate->audio.getNumSamples())
                        : -1.0f,
                    std::memory_order_relaxed);
    return true;
}

void AuditionPlayer::mixInto (float* const* liveLayer, float* const* liveDry, int numSamples) const noexcept
{
    for (int ch = 0; ch < 2; ++ch)
    {
        juce::FloatVectorOperations::multiply (liveLayer[ch], liveGain.data(), numSamples);
        juce::FloatVectorOperations::add (liveLayer[ch], layerChannels[static_cast<std::size_t> (ch)], numSamples);
        juce::FloatVectorOperations::multiply (liveDry[ch], liveGain.data(), numSamples);
        juce::FloatVectorOperations::add (liveDry[ch], melodyChannels[static_cast<std::size_t> (ch)], numSamples);
    }
}

} // namespace thunder::generation
