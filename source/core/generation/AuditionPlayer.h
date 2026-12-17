#pragma once

#include "Candidate.h"

#include "core/host/TransportState.h"

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace thunder::generation
{

// Plays a candidate in place of the live layer (PRD FR-GEN-004), so it goes
// through the same Mix, Output Gain and limiter and is seen on the visualiser.
//
// - The candidate's own source plays as the melody, so the two always belong
//   together, whatever the track plays.
// - While the song plays at the candidate's tempo, it follows the song; stopped
//   (or at another tempo) it loops by itself.
// - Switching candidates, starting, stopping and song jumps are 10 ms
//   crossfades that keep the place in the loop: instant A/B.
// - The live layer keeps running underneath, so going back to it is instant too.
// - Never part of an offline render: an export always has the live sound.
//
// Threads: play/stop/getPlaying/collectGarbage on the message thread, the rest
// on the audio thread. A candidate is handed over as one atomic pointer, and
// comes back through another for the message thread to free.
class AuditionPlayer
{
public:
    static constexpr double kFadeSeconds = 0.010;

    AuditionPlayer() = default;
    ~AuditionPlayer();

    // [NRT] Keeps what is playing; a candidate at another sample rate is silent
    // (the live layer plays) until one at this rate replaces it.
    void prepare (double sampleRate, int maxChunkSize);

    // [MSG] Starts a candidate, or switches to it.
    void play (std::shared_ptr<const Candidate> candidate);

    // [MSG] Back to the live layer.
    void stop() { play (nullptr); }

    // [MSG] What was last asked for; null = the live layer.
    std::shared_ptr<const Candidate> getPlaying() const { return wanted; }

    // [MSG] Frees candidates the audio thread is done with. play() does too;
    // call it now and then so the last one doesn't linger.
    void collectGarbage();

    // [MSG] Solo: the candidate alone, without its melody.
    void setSolo (bool shouldBeSolo) noexcept { solo.store (shouldBeSolo, std::memory_order_relaxed); }
    bool isSolo() const noexcept { return solo.load (std::memory_order_relaxed); }

    // [any thread] How far through the loop it is (0 … 1), or −1 when not playing.
    float getPosition() const noexcept { return position.load (std::memory_order_relaxed); }

    // [RT] Set every block.
    void setOfflineRender (bool offline) noexcept { offlineRender = offline; }

    // [RT] Reads the chunk's audio. `transport` is the position of the audio in
    // the chain where mixInto() comes. False when only the live layer plays.
    bool begin (const TransportState& transport, int numSamples) noexcept;

    // [RT] After begin() returned true: what it read, for the gains the live
    // signals get on the way.
    float* const* melody() noexcept { return melodyChannels.data(); }
    float* const* layer() noexcept { return layerChannels.data(); }

    // [RT] Puts it in place of the live layer and dry signal.
    void mixInto (float* const* liveLayer, float* const* liveDry, int numSamples) const noexcept;

    // [RT] A candidate plays (not just the last one fading out).
    bool isPlaying() const noexcept { return playable (current.handle); }

private:
    // What crosses between the threads. A null candidate = the live layer.
    struct Handle
    {
        std::shared_ptr<const Candidate> candidate;
    };

    struct Voice
    {
        Handle* handle = nullptr;
        int frame = 0;
    };

    bool playable (const Handle* handle) const noexcept;
    void takeRequest() noexcept;
    void startFadeTo (Voice voice) noexcept;
    void followSong (const TransportState& transport) noexcept;
    void read (Voice& voice, int index, float gain) noexcept;

    static_assert (std::atomic<Handle*>::is_always_lock_free);
    std::atomic<Handle*> incoming{nullptr};         // [MSG] → [RT]
    std::array<std::atomic<Handle*>, 4> finished{}; // [RT] → [MSG]
    std::shared_ptr<const Candidate> wanted;        // [MSG]
    std::atomic<bool> solo{false};
    std::atomic<float> position{-1.0f};

    // Audio-thread state.
    double sampleRate = 44100.0;
    bool offlineRender = false;
    Voice current, previous; // `previous` is fading out while fadeLeft > 0
    int fadeLength = 441;
    int fadeLeft = 0;
    bool following = false; // in time with the song since the last chunk
    std::array<std::vector<float>, 2> melodyBuffer, layerBuffer;
    std::array<float*, 2> melodyChannels{}, layerChannels{};
    std::vector<float> liveGain; // how much of the live signals each sample keeps

    JUCE_DECLARE_NON_COPYABLE (AuditionPlayer)
};

} // namespace thunder::generation
