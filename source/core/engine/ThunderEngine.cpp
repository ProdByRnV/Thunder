#include "ThunderEngine.h"

#include "core/util/Math.h"

#include <algorithm>

namespace thunder
{

using params::ParamId;

std::array<Module*, ThunderEngine::kChainLength> ThunderEngine::chainInOrder() noexcept
{
    const auto usual = chain();
    std::array<Module*, kChainLength> ordered{};
    for (std::size_t i = 0; i < kChainLength; ++i)
        ordered[i] = usual[params::enumIndex (runningOrder[i])];
    return ordered;
}

void ThunderEngine::runInOrder (const params::ChainOrder& order) noexcept
{
    runningOrder = order;
    const auto modules = chainInOrder();
    auto before = 0;
    for (std::size_t i = 0; i < modules.size(); ++i)
    {
        upstreamLatency[i] = before;
        before += modules[i]->getLatencySamples();
    }
    jassert (before == chainLatency); // the same in any order
}

void ThunderEngine::startOrder (const params::ChainOrder& order) noexcept
{
    runInOrder (order);
    // Fresh in their new places. Space can't be reset on the audio thread (its
    // delay lines take too long to clear); its tail carries on.
    for (auto* module : std::initializer_list<Module*>{&pitch, &time, &grains, &tone, &width, &shape})
        module->reset();
    fillRemaining = chainLatency + static_cast<int> (std::ceil (0.002 * sampleRate));
    orderChange = OrderChange::filling;
}

void ThunderEngine::prepare (double newSampleRate, params::Quality newQuality)
{
    jassert (newSampleRate > 0.0);
    sampleRate = newSampleRate;
    quality = newQuality;

    const PrepareSpec spec{sampleRate, kMaxChunkSize, kNumChannels, quality};
    for (auto* module : chain())
        module->prepare (spec);

    // The dry path matches the layer chain (in any order); the limiter after the
    // mix delays both.
    chainLatency = 0;
    for (auto* module : chain())
        chainLatency += module->getLatencySamples();
    runInOrder (runningOrder);
    orderFade.prepare (sampleRate, kOrderFadeSeconds);
    dryDelay.prepare (kNumChannels, chainLatency);
    staticModulator.prepare (sampleRate);
    performance.prepare (sampleRate);
    staticStage.prepare (sampleRate);
    duck.prepare (spec);

    limiter.prepare (sampleRate);
    latencySamples = chainLatency + limiter.getLatencySamples();

    for (auto& channel : dry)
        channel.assign (static_cast<std::size_t> (kMaxChunkSize), 0.0f);
    for (auto& channel : layerTap)
        channel.assign (static_cast<std::size_t> (kMaxChunkSize), 0.0f);
    for (auto& channel : inputTap)
        channel.assign (static_cast<std::size_t> (kMaxChunkSize), 0.0f);

    layerTapLimiter.prepare (sampleRate);
    layerTapActive = false;
    capture.prepare (sampleRate, latencySamples);
    visual.prepare (sampleRate, kMaxChunkSize, chainLatency);
    analysisTap.prepare (sampleRate);

    inputGain.prepare (sampleRate);
    layerLevel.prepare (sampleRate);
    outputGain.prepare (sampleRate);
    autoGain.prepare (sampleRate);
    output.prepare (sampleRate);
    audition.prepare (sampleRate, kMaxChunkSize);

    nonFiniteReplaced.store (0, std::memory_order_relaxed);
    moduleResets.store (0, std::memory_order_relaxed);
    prepared = true;
    reset();
}

void ThunderEngine::reset() noexcept
{
    transport = {};
    firstBlock = true;
    samplesProcessed = 0;
    snapOrder = true;
    orderChange = OrderChange::none;

    if (prepared)
    {
        for (auto* module : chain())
            module->reset();
        dryDelay.reset();
        staticModulator.reset();
        performance.reset();
        staticStage.reset();
        duck.reset();
        autoGain.reset();
        output.reset();
        limiter.reset();
        layerTapLimiter.reset();
        capture.reset();
    }
}

void ThunderEngine::process (float* const* channels, int numSamples, const TransportState& hostTransport,
                             const params::ParamSnapshot& snapshot) noexcept
{
    juce::ScopedNoDenormals noDenormals;

    if (numSamples <= 0)
        return;

    if (!prepared)
    {
        // A host that processes before preparing gets silence, not garbage.
        for (int ch = 0; ch < kNumChannels; ++ch)
            juce::FloatVectorOperations::clear (channels[ch], numSamples);
        return;
    }

    // The performance controls move the host's values (ARCHITECTURE §5.10):
    // Morph once per block; Storm, the strikes, the Riser and Variation per
    // chunk below. With none active the modules get `snapshot` itself.
    const auto& morphed = performance.apply (snapshot);
    performance.beginBlock (morphed);

    transport = hostTransport;

    // The layer tap runs only while a Layer capture is armed or recording. Its
    // limiter starts fresh; the recording starts at a bar line at least one
    // latency later, by which time the limiter's look-ahead is full.
    capture.handleRequests();
    if (capture.wantsLayer() && !layerTapActive)
        layerTapLimiter.reset();
    layerTapActive = capture.wantsLayer();
    visual.beginBlock();

    // While Static or a performance control moves anything, chunks also end on
    // the control grid, so values change at the same samples whatever the
    // host's block size.
    const auto performing = performance.isActive (morphed);
    const auto onGrid = performing || staticModulator.isActive (morphed);
    static_assert (dsp::StaticModulator::kControlInterval == perform::PerformanceStage::kControlInterval);

    const params::ParamSnapshot* last = &morphed;
    for (int offset = 0; offset < numSamples;)
    {
        auto chunk = std::min (kMaxChunkSize, numSamples - offset);
        if (onGrid)
        {
            const auto interval = dsp::StaticModulator::kControlInterval;
            chunk = std::min (chunk, interval - static_cast<int> (samplesProcessed % interval));
        }
        if (performing)
            chunk = performance.limitChunk (samplesProcessed, chunk);

        const auto& performed =
            performing
                ? performance.process (morphed, transport.delayedBy (chainLatency, sampleRate), samplesProcessed, chunk)
                : morphed;
        last = &performed;

        const auto inputDb = performed.get (ParamId::inputGain);
        const auto layerDb = performed.get (ParamId::layerLevel);
        const auto outputDb = performed.get (ParamId::outputGain);
        if (firstBlock)
        {
            inputGain.snapToDecibels (inputDb);
            layerLevel.snapToDecibels (layerDb);
            outputGain.snapToDecibels (outputDb);
            firstBlock = false;
        }
        else
        {
            inputGain.setTargetDecibels (inputDb);
            layerLevel.setTargetDecibels (layerDb);
            outputGain.setTargetDecibels (outputDb);
        }

        float* chunkChannels[kNumChannels] = {channels[0] + offset, channels[1] + offset};
        processChunk (chunkChannels, chunk, ProcessContext{transport, performed});

        offset += chunk;
        samplesProcessed += chunk;
        if (offset < numSamples)
            transport = transport.advancedBy (chunk, sampleRate);
    }

    performance.publish (*last, last != &snapshot);
}

void ThunderEngine::processChunk (float* const* channels, int numSamples, const ProcessContext& context) noexcept
{
    // The input as the host sent it: for live key detection, and for Input captures.
    analysisTap.push (channels, numSamples);
    float* inputChannels[kNumChannels] = {inputTap[0].data(), inputTap[1].data()};
    const auto inputTapActive = capture.wantsInput();
    if (inputTapActive)
    {
        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            juce::FloatVectorOperations::copy (inputChannels[ch], channels[ch], numSamples);
            util::replaceNonFinite (inputChannels[ch], numSamples);
        }
    }

    // A generated layer being tried out, and its melody: they get the same
    // gains as the live signals. They come in after the chain's latency.
    const auto auditioning = audition.begin (context.transport.delayedBy (chainLatency, sampleRate), numSamples);
    float* const* tried[2] = {audition.melody(), audition.layer()};

    float* withMelody[2 * kNumChannels] = {channels[0], channels[1], tried[0][0], tried[0][1]};
    inputGain.apply (withMelody, auditioning ? 2 * kNumChannels : kNumChannels, numSamples);

    // After the input gain, so bad input and gain overflow are both caught
    // before anything reaches the DSP.
    sanitise (channels, numSamples);

    // Dry path: delayed by exactly the layer's latency so the two stay aligned.
    float* dryChannels[kNumChannels] = {dry[0].data(), dry[1].data()};
    for (int ch = 0; ch < kNumChannels; ++ch)
        juce::FloatVectorOperations::copy (dryChannels[ch], channels[ch], numSamples);
    dryDelay.process (dryChannels, kNumChannels, numSamples);

    // context.params is the performed snapshot. Static moves its targets' values for this chunk. Everything it touches
    // comes after the chain's latency (only Pitch has any), so it follows the
    // position of the chain's output.
    const auto& staticFrame =
        staticModulator.next (context.transport.delayedBy (chainLatency, sampleRate), context.params, samplesProcessed);
    effective = context.params;
    if (!staticFrame.isZero())
        dsp::StaticModulator::applyTo (staticFrame, effective);

    // Layer path, processed in place in the output buffer. Each module gets the
    // song position of the audio it processes.
    juce::dsp::AudioBlock<float> layer (channels, kNumChannels, static_cast<std::size_t> (numSamples));

    // The modules' order (FR-CORE-010): a new one waits for the layer to dip out.
    const auto wanted = params::chainOrderOf (context.params);
    if (snapOrder)
    {
        runInOrder (wanted);
        orderFade.snapTo (1.0f);
        orderChange = OrderChange::none;
        snapOrder = false;
    }
    else if (wanted != runningOrder && (orderChange == OrderChange::none || orderChange == OrderChange::fadingIn))
    {
        orderChange = OrderChange::fadingOut;
        orderFade.setTarget (0.0f);
    }
    else if (wanted == runningOrder && orderChange == OrderChange::fadingOut)
    {
        orderChange = OrderChange::fadingIn; // changed back before it went: no need to go
        orderFade.setTarget (1.0f);
    }

    const auto modules = chainInOrder();
    auto moduleTransport = context.transport;
    auto transportLatency = 0;
    for (std::size_t i = 0; i < modules.size(); ++i)
    {
        if (upstreamLatency[i] != transportLatency)
        {
            transportLatency = upstreamLatency[i];
            moduleTransport = context.transport.delayedBy (transportLatency, sampleRate);
        }
        runModule (*modules[i], layer, ProcessContext{moduleTransport, effective});
    }

    if (orderChange != OrderChange::none)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const auto g = orderFade.next();
            channels[0][i] *= g;
            channels[1][i] *= g;
        }

        // Out, the new order filling unheard, back in.
        if (orderChange == OrderChange::fadingOut && !orderFade.isSmoothing())
            startOrder (wanted);
        else if (orderChange == OrderChange::filling && (fillRemaining -= numSamples) <= 0)
        {
            if (wanted != runningOrder)
                startOrder (wanted); // another one came meanwhile
            else
            {
                orderChange = OrderChange::fadingIn;
                orderFade.setTarget (1.0f);
            }
        }
        else if (orderChange == OrderChange::fadingIn && !orderFade.isSmoothing())
            orderChange = OrderChange::none;
    }

    // Gain staging (ARCHITECTURE §5.8 OutputStage): Auto Gain holds the layer
    // below the dry signal, then Layer Level and Static's pan and level, then
    // Output Mode and Mix combine the layer with the aligned dry signal, then
    // Output Gain.
    autoGain.process (channels, dryChannels, kNumChannels, numSamples, context.params.isOn (ParamId::autoGain));
    float* withLayer[2 * kNumChannels] = {channels[0], channels[1], tried[1][0], tried[1][1]};
    layerLevel.apply (withLayer, auditioning ? 2 * kNumChannels : kNumChannels, numSamples);
    staticStage.process (channels, numSamples, staticFrame);

    // Duck keys from the aligned dry signal, after Auto Gain (PRD DEC-051).
    juce::dsp::AudioBlock<float> layerBlock (channels, kNumChannels, static_cast<std::size_t> (numSamples));
    duck.process (layerBlock, ProcessContext{context.transport, context.params, dryChannels});

    const auto* outputParams = &context.params;
    if (auditioning)
    {
        audition.mixInto (channels, dryChannels, numSamples);
        if (audition.isPlaying())
        {
            const auto mode = audition.isSolo() ? params::OutputMode::LayerOnly : params::OutputMode::Blend;
            auditionParams = context.params;
            auditionParams.set (ParamId::outputMode, static_cast<float> (params::enumIndex (mode)));
            outputParams = &auditionParams;
        }
    }

    // The visualiser sees the aligned dry signal and the layer before the mix.
    if (visual.isActive())
        visual.tapLayer (channels, dryChannels, numSamples);

    float* tapChannels[kNumChannels] = {layerTap[0].data(), layerTap[1].data()};
    if (layerTapActive)
        for (int ch = 0; ch < kNumChannels; ++ch)
            juce::FloatVectorOperations::copy (tapChannels[ch], channels[ch], numSamples);

    output.process (channels, dryChannels, kNumChannels, numSamples, *outputParams);

    // One smoother for both, so the tap gets exactly the output's gain curve.
    float* gained[2 * kNumChannels] = {channels[0], channels[1], tapChannels[0], tapChannels[1]};
    outputGain.apply (gained, layerTapActive ? 2 * kNumChannels : kNumChannels, numSamples);

    // Gains can push extreme (but finite) input to Inf; never let that reach
    // the limiter or the output.
    sanitise (channels, numSamples);

    // Nothing leaves above −0.3 dBFS.
    const auto limiterOn = context.params.isOn (ParamId::safetyLimiter);
    limiter.process (channels, kNumChannels, numSamples, limiterOn);

    if (layerTapActive)
    {
        for (auto* tap : tapChannels)
            util::replaceNonFinite (tap, numSamples);
        layerTapLimiter.process (tapChannels, kNumChannels, numSamples, limiterOn);
    }

    capture.process (channels, layerTapActive ? tapChannels : nullptr, inputTapActive ? inputChannels : nullptr,
                     numSamples, context.transport, context.params);

    // ... and the final output, for the meters, and where the grains read.
    if (visual.isActive())
    {
        visual::ModuleActivity activity;
        activity.staticValues = staticFrame.values;
        activity.duckReductionDb = duck.getReductionDb();
        const auto& bands = duck.getBandReductionsDb();
        static_assert (std::tuple_size_v<dsp::SpectralDuck::Bands> == visual::ModuleActivity::kDuckBands);
        for (std::size_t b = 0; b < bands.size(); ++b)
            activity.duckBands[b] = static_cast<std::uint8_t> (std::clamp (bands[b] * 10.0f + 0.5f, 0.0f, 255.0f));
        activity.shapePhase = shape.get().getLastPhase();
        activity.shapeGain = shape.get().getLastGain();
        visual.tapOutput (channels, numSamples, context.transport, limiter.getGainReductionDb(), activity);
        visual.tapGrains (grains.get(), grains.isActive(), numSamples);
    }
}

void ThunderEngine::runModule (Module& module, juce::dsp::AudioBlock<float>& block,
                               const ProcessContext& context) noexcept
{
    module.process (block, context);

    // A module that produced NaN/Inf has corrupted its own state (filters and
    // feedback keep recirculating it). Fail safe: reset it and output silence for
    // this chunk instead of noise (ARCHITECTURE §14).
    int bad = 0;
    for (std::size_t ch = 0; ch < block.getNumChannels(); ++ch)
        bad += util::replaceNonFinite (block.getChannelPointer (ch), static_cast<int> (block.getNumSamples()));

    if (bad > 0)
    {
        module.reset();
        block.clear();
        moduleResets.fetch_add (1, std::memory_order_relaxed);
    }
}

void ThunderEngine::sanitise (float* const* channels, int numSamples) noexcept
{
    int replaced = 0;
    for (int ch = 0; ch < kNumChannels; ++ch)
        replaced += util::replaceNonFinite (channels[ch], numSamples);

    if (replaced > 0)
        nonFiniteReplaced.fetch_add (static_cast<std::uint64_t> (replaced), std::memory_order_relaxed);
}

} // namespace thunder
