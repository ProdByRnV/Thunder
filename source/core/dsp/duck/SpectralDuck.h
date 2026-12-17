#pragma once

#include <array>
#include <cstdint>

namespace thunder::dsp
{

// Duck's Spectral mode (PRD FR-DUCK-002; PRD DEC-075): turns the layer down
// only where the melody is, so the rest of it stays audible.
//
// - 16 bands, half an octave apart from 62.5 Hz to 11.3 kHz.
// - Listening: two band-pass filters in a row per band and channel on the dry
//   signal, and the power that comes out. The melody's strongest band is the
//   reference: it gets the whole reduction, a band 30 dB weaker gets none, in a
//   straight line (in dB) between. So Spectral never reduces more than Envelope
//   would at the same settings, only in fewer places.
// - Timing: each band's reduction goes down in 5 ms and back up with Release,
//   as in Envelope mode.
// - Reducing: one bell filter per band, in a row, on the layer. Neighbouring
//   bells overlap, so their depths are corrected for each other and the bands
//   together give the reductions wanted. A bell at 0 dB passes its input
//   untouched, and filters rather than an FFT add no latency, so switching modes
//   can't move the sound in time.
// - The bells' depths are worked out every 2/3 ms and move in a straight line
//   between, counted in samples from when the mode starts, not in host blocks.
class SpectralDuck
{
public:
    static constexpr int kNumBands = 16;
    static constexpr int kMaxChannels = 2;
    static constexpr double kLowestHz = 62.5;
    static constexpr double kBandsPerOctave = 2.0;
    static constexpr double kQ = 2.87;       // about half an octave wide
    static constexpr float kRangeDb = 30.0f; // this far under the strongest band: no reduction

    using Bands = std::array<float, kNumBands>;

    // What one chunk needs besides the audio, per sample.
    struct Control
    {
        const float* wantedDb = nullptr; // the reduction the melody's level asks for (≥ 0)
        const float* presence = nullptr; // 0 … 1: fades the mode in and out
        double releaseSeconds = 0.15;
    };

    // [NRT]
    void prepare (double sampleRate, double attackSeconds) noexcept;

    // [RT] As if nothing had played yet.
    void reset() noexcept;

    // [RT] Reduces `layer` by what `key` (two channels) plays, in place.
    void process (float* const* layer, int numChannels, const float* const* key, int numSamples,
                  const Control& control) noexcept;

    // [RT] True when the bells have no effect left, so processing may stop.
    bool isSettledAtZero() const noexcept;

    // The reduction in each band now (dB, ≥ 0), and the largest of them.
    const Bands& getReductionsDb() const noexcept { return applied; }
    float getLargestReductionDb() const noexcept;

    static double centreHz (int band) noexcept;

    // Each band's part (0 … 1) of the reduction for its power, against the
    // strongest band's.
    static float shareOf (float power, float strongest) noexcept;

private:
    static constexpr std::size_t kBands = static_cast<std::size_t> (kNumBands);
    static constexpr std::size_t kChannels = static_cast<std::size_t> (kMaxChannels);

    void listen (const float* const* key, int from, int count) noexcept;
    void reduce (float* const* layer, int numChannels, int from, int count) noexcept;
    void update (float wantedDb, float presence) noexcept;
    void prepareCorrection();

    double rate = 44100.0;
    int interval = 32; // samples between updates
    int untilUpdate = 32;
    int usedBands = kNumBands; // those that fit under the sample rate

    // Listening.
    struct TwoPoles
    {
        std::array<Bands, 2> s1{}, s2{}; // by stage
    };
    Bands keyG{}, keyA1{}, keyA2{}, powerCoeff{};
    std::array<TwoPoles, kChannels> keyState{};
    Bands power{};

    // Reducing. A bell's A1 and Mix set its depth; the rest only depend on its
    // frequency.
    struct Bell
    {
        float g = 0.0f;
        float a1 = 1.0f, mix = 0.0f;         // now
        float a1Step = 0.0f, mixStep = 0.0f; // per sample until the next update
        float a1End = 1.0f, mixEnd = 0.0f;
        bool active = false;
        std::array<float, kChannels> s1{}, s2{};
    };
    void aim (Bell& bell, float reductionDb) const noexcept;
    std::array<Bell, kBands> bells{};
    std::array<Bands, kBands> correction{}; // the bells' depths for the bands' reductions
    Bands reductions{};                     // following the wanted ones
    Bands applied{};                        // the same with `presence`
    float attackCoeff = 0.0f, releaseCoeff = 0.0f;
};

} // namespace thunder::dsp
