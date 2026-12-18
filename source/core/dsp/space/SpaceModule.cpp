#include "SpaceModule.h"

#include <DSP/ReverbController.h>

#include <algorithm>
#include <cmath>

namespace thunder::dsp
{

using params::ParamId;
namespace CP = Cloudseed::Parameter;

static_assert (SpaceModule::kReverbBlock == BUFFER_SIZE, "CloudSeed is built for blocks of kReverbBlock samples");

namespace
{
constexpr double kMinDecaySeconds = 0.4;
constexpr double kMaxDecaySeconds = 20.0;
constexpr double kMaxDampingHz = 18000.0; // damping 0%
constexpr double kMinDampingHz = 1000.0;  // damping 100%

// The settings change in steps per chunk, so they glide a little more slowly
// than the default to keep each step small.
constexpr double kSettingsRampSeconds = 0.1;

// Thunder's "Cloud" character, as CloudSeed's normalised (0..1) parameter
// values. Decay, pre-delay and damping are set from Thunder's parameters.
struct CloudSetting
{
    int id;
    double value;
};

// clang-format off
constexpr CloudSetting kCloudSettings[] = {
    {CP::Interpolation,         1.0},
    {CP::InputMix,              0.25},  // a little left/right cross-feed: wider, more even
    {CP::LowCutEnabled,         1.0},
    {CP::LowCut,                0.5},   // ≈ 215 Hz: keeps the reverb out of the low end
    {CP::HighCutEnabled,        1.0},
    {CP::HighCut,               0.85},  // ≈ 12.9 kHz
    {CP::DryOut,                0.0},   // muted: the module mixes dry and wet itself
    {CP::EarlyOut,              0.7},   // -9 dB
    {CP::LateOut,               1.0},   // 0 dB

    {CP::TapEnabled,            0.0},   // no discrete echoes; pre-delay still applies
    {CP::TapCount,              0.2},
    {CP::TapDecay,              1.0},
    {CP::TapLength,             0.98},

    {CP::EarlyDiffuseEnabled,   1.0},
    {CP::EarlyDiffuseCount,     0.4},   // 5 stages
    {CP::EarlyDiffuseDelay,     0.3},
    {CP::EarlyDiffuseModAmount, 0.2},
    {CP::EarlyDiffuseFeedback,  0.7},
    {CP::EarlyDiffuseModRate,   0.25},

    {CP::LateMode,              1.0},   // taps after the diffusers: smoother
    {CP::LateLineCount,         0.6},   // 8 delay lines
    {CP::LateDiffuseEnabled,    1.0},
    {CP::LateDiffuseCount,      0.5},
    {CP::LateLineSize,          0.55},  // ≈ 135 ms: a large space
    {CP::LateLineModAmount,     0.3},
    {CP::LateDiffuseDelay,      0.25},
    {CP::LateDiffuseModAmount,  0.2},
    {CP::LateLineModRate,       0.25},
    {CP::LateDiffuseFeedback,   0.8},
    {CP::LateDiffuseModRate,    0.2},

    {CP::EqLowShelfEnabled,     0.0},
    {CP::EqHighShelfEnabled,    1.0},
    {CP::EqLowpassEnabled,      1.0},   // the damping filter
    {CP::EqLowFreq,             0.4},
    {CP::EqHighFreq,            0.5},
    {CP::EqLowGain,             0.55},
    {CP::EqHighGain,            0.75},  // -5 dB high shelf in the tail
    {CP::EqCrossSeed,           0.0},   // left and right fully decorrelated

    {CP::SeedTap,               0.334},
    {CP::SeedDiffusion,         0.185},
    {CP::SeedDelay,             0.218},
    {CP::SeedPostDiffusion,     0.365},
};
// clang-format on

// CloudSeed takes 0..1 values and maps them onto real units with its own
// curves (Parameters.h, ScaleParam). These invert those curves so Thunder can
// ask for seconds, milliseconds and hertz directly.
double normalisedLineDecay (double seconds) // 0.05 + Resp3dec(x) · 59.95
{
    const auto r = std::clamp ((seconds - 0.05) / 59.95, 0.0, 1.0);
    return std::log10 (r * 999.0 + 1.0) / 3.0;
}

double normalisedPreDelay (double milliseconds) // Resp1dec(x) · 500
{
    const auto r = std::clamp (milliseconds / 500.0, 0.0, 1.0);
    return std::log10 (r * 9.0 + 1.0);
}

double normalisedEqCutoff (double hertz) // 400 + Resp4oct(x) · 19600
{
    const auto r = std::clamp ((hertz - 400.0) / 19600.0, 0.0, 1.0);
    return std::log2 (r * 15.0 + 1.0) / 4.0;
}
} // namespace

double SpaceModule::syncedPreDelayMs (params::SyncedRate note, double bpm) noexcept
{
    const auto longest = static_cast<double> (params::paramDef (ParamId::spacePreDelay).max);
    auto ms = params::rateLength (note).quarters * 60000.0 / std::clamp (bpm, 1.0, 999.0);
    while (ms > longest)
        ms *= 0.5;
    return ms;
}

namespace
{
// The pre-delay asked for: the knob's, or the synced note's at the song's tempo.
float wantedPreDelayMs (const params::ParamSnapshot& p, const TransportState& transport) noexcept
{
    if (!p.isOn (ParamId::spacePreDelaySync))
        return p.get (ParamId::spacePreDelay);
    const auto note = params::preDelayNoteToSynced (static_cast<std::size_t> (p.getInt (ParamId::spacePreDelayNote)));
    return static_cast<float> (SpaceModule::syncedPreDelayMs (note, transport.bpm));
}
} // namespace

float SpaceModule::swellSample (std::int64_t segmentStart, std::int64_t now, int channel) const noexcept
{
    // The previous segment, backwards; silence where nothing is held.
    const auto index = segmentStart - 1 - (now - segmentStart);
    return index >= wetHistory.getOldestIndex() && index < wetHistory.getWriteCount() ? wetHistory.read (channel, index)
                                                                                      : 0.0f;
}

// Reverse swell: `wet` becomes, where Swell is on, the reverb of the previous
// segment backwards.
void SpaceModule::processSwell (int numSamples, const ProcessContext& context) noexcept
{
    const auto mode = context.params.getChoice<params::SpaceSwell> (ParamId::spaceSwell);
    const auto target = mode != params::SpaceSwell::Off ? 1.0f : 0.0f;
    if (firstSwellChunk)
        swellLevel.snapTo (target);
    else
        swellLevel.setTarget (target);
    firstSwellChunk = false;
    if (mode != params::SpaceSwell::Off)
        swellMode = mode;

    // The reverb as it came, always, so a swell switched on has something to play.
    const float* channels[2] = {wet[0].data(), wet[1].data()};
    const auto chunkStart = wetHistory.getWriteCount();
    wetHistory.write (channels, 2, numSamples);
    const auto position = clock.next (context.transport, numSamples);

    if (!swellLevel.isSmoothing() && swellLevel.current() <= 0.0f)
    {
        swellStart = previousSwellStart = -1; // off: the reverb as it comes, untouched
        return;
    }

    // Where the next beat or bar line falls in this chunk, if it does.
    const auto barSamples = position.quarterNotesPerBar * position.samplesPerQuarter;
    auto segmentSamples = barSamples;
    if (swellMode == params::SpaceSwell::Beat)
    {
        const auto denominator = std::max (1, context.transport.timeSigDenominator);
        segmentSamples = std::min (barSamples, 4.0 / denominator * position.samplesPerQuarter);
    }
    const auto into = std::fmod ((position.ppq - position.barStart) * position.samplesPerQuarter, segmentSamples);
    int lineAt = -1;
    if (position.jumped || into < 1.0 - 1.0e-9)
        lineAt = 0;
    else if (const auto toNext = std::ceil (segmentSamples - into - 1.0e-6); toNext < numSamples)
        lineAt = std::max (0, static_cast<int> (toNext));

    for (int i = 0; i < numSamples; ++i)
    {
        const auto now = chunkStart + i;
        if ((swellStart < 0 || i == lineAt || now - swellStart >= maxSwellSamples) && now != swellStart)
        {
            previousSwellStart = swellStart;
            swellStart = now;
            joinPosition = previousSwellStart >= 0 ? 0.0 : 1.0;
            ++swellsStarted;
        }

        const auto level = swellLevel.next();
        const auto joinAngle = static_cast<float> (joinPosition * juce::MathConstants<double>::halfPi);
        const auto levelAngle = level * juce::MathConstants<float>::halfPi;
        for (int ch = 0; ch < 2; ++ch)
        {
            auto reversed = swellSample (swellStart, now, ch);
            if (joinPosition < 1.0)
                reversed = reversed * std::sin (joinAngle) + swellSample (previousSwellStart, now, ch) * std::cos (joinAngle);

            auto& sample = wet[static_cast<std::size_t> (ch)][static_cast<std::size_t> (i)];
            sample = level >= 1.0f ? reversed : sample * std::cos (levelAngle) + reversed * std::sin (levelAngle);
        }
        joinPosition = std::min (1.0, joinPosition + joinStep);
    }
}

SpaceModule::SpaceModule() = default;
SpaceModule::~SpaceModule() = default;

double SpaceModule::decaySeconds (float decayPercent) noexcept
{
    const auto t = std::clamp (static_cast<double> (decayPercent) / 100.0, 0.0, 1.0);
    return kMinDecaySeconds * std::pow (kMaxDecaySeconds / kMinDecaySeconds, t);
}

double SpaceModule::decaySeconds (params::SpaceMode mode, float decayPercent) noexcept
{
    const auto t = std::clamp (static_cast<double> (decayPercent) / 100.0, 0.0, 1.0);
    const auto range = [t] (double shortest, double longest) { return shortest * std::pow (longest / shortest, t); };

    switch (mode)
    {
        case params::SpaceMode::Cloud:
            return decaySeconds (decayPercent);
        case params::SpaceMode::Plate:
            return range (0.5, 8.0);
        case params::SpaceMode::Room:
            return range (0.2, 3.0);
        case params::SpaceMode::Shimmer:
            return range (1.0, 20.0);
    }
    return decaySeconds (decayPercent);
}

bool SpaceModule::isEngineRunning (params::SpaceMode mode) const noexcept
{
    const auto e = params::enumIndex (mode);
    const auto& input = engineInput[e];
    return input.target() > 0.0f || input.current() > 0.0f || engineQuiet[e] < quietThreshold;
}

double SpaceModule::dampingCutoffHz (float dampingPercent) noexcept
{
    const auto t = std::clamp (static_cast<double> (dampingPercent) / 100.0, 0.0, 1.0);
    return kMaxDampingHz * std::pow (kMinDampingHz / kMaxDampingHz, t);
}

void SpaceModule::prepare (const PrepareSpec& spec)
{
    const auto sampleRate = static_cast<int> (std::lround (spec.sampleRate));
    sampleRateHz = spec.sampleRate;

    // CloudSeed allocates its delay memory when it is built, sized for the
    // rate (Thunder's patch), so a new rate builds it again.
    if (reverb == nullptr || sampleRate != preparedSampleRate)
    {
        // Every reverb starts its modulation from the same phases, so every
        // instance (and every reopened session) sounds the same. See
        // cmake/compat/CloudSeedDeterministic.h.
        Cloudseed::ThunderPhaseSeed() = 1;
        Cloudseed::ThunderDelayRate() = sampleRate;
        reverb.reset();
        reverb = std::make_unique<Cloudseed::ReverbController> (sampleRate);
        for (const auto& setting : kCloudSettings)
            reverb->SetParameter (setting.id, setting.value);
        preparedSampleRate = sampleRate;
    }

    for (auto* buffers : {&wet, &engineIn, &engineOut})
        for (auto& channel : *buffers)
            channel.assign (static_cast<std::size_t> (spec.maxBlockSize), 0.0f);

    fdn[0].prepare (spec.sampleRate, FdnReverb::Character::plate);
    fdn[1].prepare (spec.sampleRate, FdnReverb::Character::room);
    fdn[2].prepare (spec.sampleRate, FdnReverb::Character::shimmer);
    for (auto& input : engineInput)
        input.prepare (spec.sampleRate, kModeFadeSeconds);

    decay.prepare (spec.sampleRate, kSettingsRampSeconds);
    preDelayMs.prepare (spec.sampleRate, kSettingsRampSeconds);
    damping.prepare (spec.sampleRate, kSettingsRampSeconds);
    mix.prepare (spec.sampleRate, util::kDefaultRampSeconds);

    // Quiet for longer than the longest pre-delay plus one reverb block means
    // nothing is still travelling through the delay lines.
    quietThreshold = static_cast<std::int64_t> (
                         std::ceil (params::paramDef (ParamId::spacePreDelay).max / 1000.0 * spec.sampleRate)) +
                     2 * kReverbBlock;

    // The reverse swell reads up to two segments back (backwards ages the audio
    // twice as fast), plus a join and a chunk.
    maxSwellSamples = static_cast<std::int64_t> (kMaxSwellSeconds * spec.sampleRate);
    wetHistory.prepare (2, static_cast<int> (2 * maxSwellSamples) +
                               static_cast<int> (std::ceil ((kSwellJoinSeconds + 0.1) * spec.sampleRate)) +
                               spec.maxBlockSize);
    clock.prepare (spec.sampleRate);
    swellLevel.prepare (spec.sampleRate, kModeFadeSeconds);
    joinStep = 1.0 / std::max (1.0, kSwellJoinSeconds * spec.sampleRate);

    // prepare() runs off the audio thread: always clear here.
    quietSamples = 0;
    reset();
}

void SpaceModule::reset() noexcept
{
    // Clearing CloudSeed's delay lines takes a few milliseconds (2 s of memory
    // per line, 7–10 ms at 192 kHz). When the reverb has been quiet long enough
    // there is nothing to clear, which is the usual case: tails die out while
    // the transport is stopped (PRD DEC-043).
    // Either way the modulation returns to its start (Thunder's CloudSeed patch),
    // so a reset reverb sounds like a fresh one.
    if (reverb != nullptr)
    {
        Cloudseed::ThunderSkipDelayZeroing() = isQuiet();
        reverb->ClearBuffers();
        Cloudseed::ThunderSkipDelayZeroing() = false;
    }
    quietSamples = quietThreshold;

    for (auto* buffers : {&reverbIn, &reverbOut})
        for (auto& channel : *buffers)
            channel.fill (0.0f);
    blockPosition = 0;

    // Thunder's own reverbs clear in well under a millisecond.
    for (auto& f : fdn)
        f.reset();
    engineQuiet.fill (quietThreshold);

    firstChunk = true;
    firstEngineChunk = true;

    wetHistory.reset();
    clock.reset();
    swellStart = previousSwellStart = -1;
    joinPosition = 1.0;
    swellsStarted = 0;
    firstSwellChunk = true;
}

double SpaceModule::getTailSeconds() const noexcept
{
    // The longest possible tail, whatever the current settings: a host that
    // reads the tail once and keeps it would otherwise cut a longer reverb short
    // (PRD DEC-043). Constant, so it is safe to read from any thread.
    return kMaxDecaySeconds + params::paramDef (ParamId::spacePreDelay).max / 1000.0 + kMaxSwellSeconds;
}

void SpaceModule::applyReverbSettings (bool force) noexcept
{
    // Only settings whose CloudSeed update is allocation-free are changed while
    // playing. (Thunder builds CloudSeed with a small patch that makes the
    // decay update allocation-free; see cmake/CloudSeed.cmake.)
    if (force || !juce::exactlyEqual (decay.current(), appliedDecay))
    {
        appliedDecay = decay.current();
        reverb->SetParameter (CP::LateLineDecay, normalisedLineDecay (decaySeconds (appliedDecay)));
    }

    if (force || !juce::exactlyEqual (preDelayMs.current(), appliedPreDelay))
    {
        appliedPreDelay = preDelayMs.current();
        // The fixed-block buffering already delays the wet signal by one block.
        const auto blockMs = 1000.0 * kReverbBlock / sampleRateHz;
        reverb->SetParameter (CP::TapPredelay, normalisedPreDelay (std::max (0.0, appliedPreDelay - blockMs)));
    }

    if (force || !juce::exactlyEqual (damping.current(), appliedDamping))
    {
        appliedDamping = damping.current();
        reverb->SetParameter (CP::EqCutoff, normalisedEqCutoff (dampingCutoffHz (appliedDamping)));
    }
}

// Cloud: fills `wet` with CloudSeed's output for its (faded) input.
void SpaceModule::processCloud (const float* left, const float* right, int numSamples) noexcept
{
    constexpr auto cloud = static_cast<std::size_t> (0);
    auto& input = engineInput[cloud];

    if (!isEngineRunning (params::SpaceMode::Cloud))
    {
        // Resting: nothing to compute, but the settings keep gliding.
        input.skip (numSamples);
        decay.skip (numSamples);
        preDelayMs.skip (numSamples);
        damping.skip (numSamples);
        for (auto& channel : wet)
            juce::FloatVectorOperations::clear (channel.data(), numSamples);
        return;
    }

    // Fully on, the input goes in as it is (bit for bit what it always did).
    const auto scaled = input.isSmoothing() || input.current() < 1.0f;
    float* in[2] = {engineIn[0].data(), engineIn[1].data()};
    for (int i = 0; i < numSamples; ++i)
    {
        const auto g = scaled ? input.next() : 1.0f;
        in[0][i] = scaled ? left[i] * g : left[i];
        in[1][i] = scaled ? right[i] * g : right[i];
    }

    // CloudSeed always gets whole blocks of kReverbBlock samples: its delay
    // lines feed back one block late, so other block sizes would change the
    // sound (and an offline bounce would differ from playback). The wet signal
    // comes out exactly kReverbBlock samples later, which the pre-delay
    // compensates for.
    float loudest = 0.0f;
    for (int done = 0; done < numSamples;)
    {
        const auto n = std::min (kReverbBlock - blockPosition, numSamples - done);
        const auto from = static_cast<std::size_t> (done);
        const auto at = static_cast<std::size_t> (blockPosition);

        std::copy_n (in[0] + done, n, reverbIn[0].data() + at);
        std::copy_n (in[1] + done, n, reverbIn[1].data() + at);
        std::copy_n (reverbOut[0].data() + at, n, wet[0].data() + from);
        std::copy_n (reverbOut[1].data() + at, n, wet[1].data() + from);

        blockPosition += n;
        done += n;

        if (blockPosition == kReverbBlock)
        {
            decay.skip (kReverbBlock);
            preDelayMs.skip (kReverbBlock);
            damping.skip (kReverbBlock);
            applyReverbSettings (false);

            reverb->Process (reverbIn[0].data(), reverbIn[1].data(), reverbOut[0].data(), reverbOut[1].data(),
                             kReverbBlock);
            blockPosition = 0;
        }
    }

    for (const auto& channel : wet)
        for (int i = 0; i < numSamples; ++i)
            loudest = std::max (loudest, std::abs (channel[static_cast<std::size_t> (i)]));
    engineQuiet[cloud] = loudest < kQuietLevel ? std::min (engineQuiet[cloud] + numSamples, quietThreshold) : 0;
}

// Plate, Room, Shimmer: each running engine adds its output to `wet`.
void SpaceModule::processPlates (const float* left, const float* right, int numSamples) noexcept
{
    constexpr std::array<params::SpaceMode, kModes - 1> modes{params::SpaceMode::Plate, params::SpaceMode::Room,
                                                              params::SpaceMode::Shimmer};

    for (std::size_t k = 0; k < modes.size(); ++k)
    {
        const auto e = params::enumIndex (modes[k]);
        auto& input = engineInput[e];
        if (!isEngineRunning (modes[k]))
        {
            input.skip (numSamples);
            continue;
        }

        auto& reverbEngine = fdn[k];
        reverbEngine.setDecaySeconds (decaySeconds (modes[k], decay.current()));
        reverbEngine.setDampingHz (dampingCutoffHz (damping.current()));
        reverbEngine.setPreDelaySeconds (preDelayMs.current() / 1000.0);

        float* in[2] = {engineIn[0].data(), engineIn[1].data()};
        for (int i = 0; i < numSamples; ++i)
        {
            const auto g = input.next();
            in[0][i] = left[i] * g;
            in[1][i] = right[i] * g;
        }

        reverbEngine.process (in[0], in[1], engineOut[0].data(), engineOut[1].data(), numSamples);

        float loudest = 0.0f;
        for (std::size_t ch = 0; ch < 2; ++ch)
        {
            juce::FloatVectorOperations::add (wet[ch].data(), engineOut[ch].data(), numSamples);
            for (int i = 0; i < numSamples; ++i)
                loudest = std::max (loudest, std::abs (engineOut[ch][static_cast<std::size_t> (i)]));
        }
        engineQuiet[e] = loudest < kQuietLevel ? std::min (engineQuiet[e] + numSamples, quietThreshold) : 0;
    }
}

void SpaceModule::process (juce::dsp::AudioBlock<float>& block, const ProcessContext& context) noexcept
{
    const auto numSamples = static_cast<int> (block.getNumSamples());
    if (numSamples == 0 || reverb == nullptr)
        return;

    jassert (static_cast<std::size_t> (numSamples) <= wet[0].size());
    jassert (block.getNumChannels() >= 2);

    const auto& p = context.params;
    const auto mixTarget = p.get (ParamId::spaceMix) / 100.0f;

    if (firstChunk)
    {
        decay.snapTo (p.get (ParamId::spaceDecay));
        preDelayMs.snapTo (wantedPreDelayMs (p, context.transport));
        damping.snapTo (p.get (ParamId::spaceDamping));
        mix.snapTo (mixTarget);
        applyReverbSettings (true);
        firstChunk = false;
    }
    else
    {
        decay.setTarget (p.get (ParamId::spaceDecay));
        preDelayMs.setTarget (wantedPreDelayMs (p, context.transport));
        damping.setTarget (p.get (ParamId::spaceDamping));
        mix.setTarget (mixTarget);
    }

    auto* left = block.getChannelPointer (0);
    auto* right = block.getChannelPointer (1);

    // The selected mode's engine gets the input; the others fade theirs out.
    const auto mode = params::enumIndex (p.getChoice<params::SpaceMode> (ParamId::spaceMode));
    for (std::size_t e = 0; e < static_cast<std::size_t> (kModes); ++e)
    {
        const auto target = e == mode ? 1.0f : 0.0f;
        if (firstEngineChunk)
            engineInput[e].snapTo (target);
        else
            engineInput[e].setTarget (target);
    }
    firstEngineChunk = false;

    processCloud (left, right, numSamples);
    processPlates (left, right, numSamples);
    processSwell (numSamples, context);

    // Equal-power wet/dry: the reverb is uncorrelated with the dry signal, so
    // this keeps the overall level steady as Mix moves. On the way, the
    // loudest input or reverb sample, for the quiet tracking.
    float loudest = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const auto angle = mix.next() * juce::MathConstants<float>::halfPi;
        const auto dryGain = std::cos (angle);
        const auto wetGain = std::sin (angle);
        const auto index = static_cast<std::size_t> (i);

        loudest = std::max (
            {loudest, std::abs (left[i]), std::abs (right[i]), std::abs (wet[0][index]), std::abs (wet[1][index])});

        left[i] = left[i] * dryGain + wet[0][index] * wetGain;
        right[i] = right[i] * dryGain + wet[1][index] * wetGain;
    }

    quietSamples = loudest < kQuietLevel ? std::min (quietSamples + numSamples, quietThreshold) : 0;
}

} // namespace thunder::dsp
