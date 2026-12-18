#pragma once

#include "Svf.h"

#include "core/engine/Module.h"
#include "core/util/Smoother.h"

namespace thunder::dsp
{

// High-pass and low-pass filters on the layer (PRD §7.7, FR-TONE-001/002). The
// high-pass keeps the layer's low end out of the melody's way; the low-pass
// tames brightness. Each has a 12 or 24 dB/oct slope:
// - 12 dB/oct: one 2-pole Butterworth section (Q = 0.707);
// - 24 dB/oct: two sections with the 4th-order Butterworth Q values (0.541 and
//   1.307), so the response is maximally flat and exactly −3 dB at the cutoff.
//
// Both slopes run all the time (a few multiplies per sample), so switching
// between them is a 30 ms crossfade between two filters that are already
// settled, never a click. Cutoffs glide in equal ratios over 50 ms
// (util::FrequencySmoother); the TPT filters (Svf) stay clean while they move.
// The high-pass comes first, then the mid band, then the low-pass.
//
// The mid band (FR-TONE-003) is a peak: a TPT bell (Simper), the state-variable
// filter's band output added to the input, boosting or cutting up to 12 dB
// around its frequency. Its width follows the gain, so a small boost or cut
// stays broad and gentle. At 0 dB it is left out entirely, so a project that
// doesn't use it sounds bit for bit as before; it starts again from silence
// with its gain at 0 dB, so it fades in without a click.
class ToneModule final : public Module
{
public:
    // Cutoffs are kept below this fraction of the sample rate.
    static constexpr double kMaxNormalisedCutoff = 0.45;
    // The mid band's Q at 0 dB (about two octaves wide).
    static constexpr double kMidQ = 0.7;

    // The mid band's filter damping (1/Q) and the gain its band output is
    // scaled by, for a gain in dB (also used to draw the curve).
    static double midDamping (double decibels) noexcept;
    static double midBandGain (double decibels) noexcept;

    void prepare (const PrepareSpec& spec) override;
    void reset() noexcept override;
    void process (juce::dsp::AudioBlock<float>& block, const ProcessContext& context) noexcept override;

private:
    // One filter with both slopes, and the crossfade between them.
    struct Filter
    {
        Svf single, first, second; // 12 dB: single; 24 dB: first → second
        Svf::Coefficients cSingle, cFirst, cSecond;
        util::FrequencySmoother cutoff;
        util::LinearSmoother steepness; // 0 = 12 dB/oct, 1 = 24 dB/oct
        bool highPass = false;

        void setCutoff (double hz, double rate) noexcept;
        void reset() noexcept;
        float process (int channel, float x, float steep) noexcept;
    };

    // The peak between the filters.
    struct Mid
    {
        Svf filter;
        Svf::Coefficients coefficients;
        float bandGain = 0.0f; // 0 at 0 dB
        util::FrequencySmoother frequency;
        util::LinearSmoother decibels;
        bool active = false; // whether it is running (not at 0 dB)

        void update (double rate) noexcept;
    };

    double sampleRate = 48000.0;
    int numChannels = 2;
    Filter highPass, lowPass;
    Mid mid;
    bool firstChunk = true;
};

} // namespace thunder::dsp
