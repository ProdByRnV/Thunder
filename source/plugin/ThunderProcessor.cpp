#include "ThunderProcessor.h"

#include "ThunderEditor.h"
#include "core/host/TransportState.h"
#include "core/state/ShapeCurveState.h"
#include "core/state/StateIds.h"
#include "core/state/StateManager.h"
#include "core/state/UserSettings.h"
#include "core/util/Crossfade.h"
#include "params/ParameterLayout.h"

#include <algorithm>
#include <cmath>

namespace thunder
{

ThunderProcessor::ThunderProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    , apvts (*this, nullptr, state::ids::parameters, createParameterLayout())
    , settingsFile (state::UserSettings::defaultFile())
{
    // Cache a pointer to every parameter's live value once, so the audio thread
    // never looks parameters up by name.
    for (const auto& def : params::kParamDefs)
    {
        const auto id = juce::String::fromUTF8 (def.id.data(), static_cast<int> (def.id.size()));
        parameterRefs[params::toIndex (def.param)] = apvts.getRawParameterValue (id);
        jassert (parameterRefs[params::toIndex (def.param)] != nullptr);
    }

    // A finished Input capture becomes the source (PRD FR-INPUT-003). Called on
    // the writer's thread; the worker takes requests from any thread.
    captureWriter.onCaptureFinished = [this] (const juce::File& file, const capture::CaptureStart& start)
    {
        if (start.source == capture::CaptureSource::Input)
            analysisWorker.loadCapture (
                file, {start.bpm, start.bars, start.timeSigNumerator, start.timeSigDenominator, start.songStart});

        // Every finished capture goes into the tray (PRD FR-CAPT-011).
        const juce::ScopedLock lock (trayLock);
        captureTray.add ({file, start.bars, start.source, start.tail, start.loop});
    };

    // The host's preset menu follows presets loaded in Thunder (FR-PRESET-015).
    presetManager.onLoaded = [this] (const juce::String& key) { programLoaded (key); };
}

ThunderProcessor::~ThunderProcessor()
{
    cancelPendingUpdate();
}

void ThunderProcessor::prepareToPlay (double sampleRate, int)
{
    // The engine processes in fixed-size chunks, so the host's block size
    // (which some hosts exceed or vary anyway) doesn't size anything.
    preparedSampleRate = sampleRate;
    engine.prepare (sampleRate, getSessionState().quality);
    setLatencySamples (engine.getLatencySamples());
    prepareBypass();

    analysisWorker.setLiveDetection (getSessionState().keyAutoDetect);
    analysisWorker.start();

    // Candidates play at the sample rate they were made for.
    workbench.setSampleRate (sampleRate);
}

void ThunderProcessor::releaseResources() {}

void ThunderProcessor::reset()
{
    engine.reset();
}

bool ThunderProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Stereo out; stereo or mono in (mono input is treated as dual-mono).
    const auto& in = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::stereo())
        return false;

    return in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono();
}

void ThunderProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    process (buffer, false);
}

void ThunderProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    process (buffer, true);
}

void ThunderProcessor::prepareBypass()
{
    bypassDelay = engine.getLatencySamples();
    const auto size = static_cast<int> (juce::nextPowerOfTwo (bypassDelay + kBypassPart));
    for (auto& line : bypassLine)
        line.assign (static_cast<std::size_t> (size), 0.0f);
    bypassMask = size - 1;
    bypassWrite = 0;
    bypassStep = static_cast<float> (1.0 / std::max (1.0, util::kBypassFadeSeconds * preparedSampleRate));
}

void ThunderProcessor::process (juce::AudioBuffer<float>& buffer, bool bypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numIn = getTotalNumInputChannels();
    const auto numOut = getTotalNumOutputChannels();

    if (numSamples == 0 || numOut < ThunderEngine::kNumChannels ||
        buffer.getNumChannels() < ThunderEngine::kNumChannels)
        return;

    // Mono input: the engine is stereo, so copy the single channel to the right
    // (dual-mono) instead of leaving whatever the host had there.
    if (numIn == 1)
        buffer.copyFrom (1, 0, buffer, 0, 0, numSamples);

    for (auto ch = ThunderEngine::kNumChannels; ch < numOut; ++ch)
        buffer.clear (ch, 0, numSamples);

    snapshot.readFrom (parameterRefs);
    shapeCurveForAudio.update();
    snapshot.shapeCurve = shapeCurveForAudio.get();
    engine.getCapture().setOfflineRender (isNonRealtime());
    engine.getAudition().setOfflineRender (isNonRealtime());
    auto transport = TransportState::fromPlayHead (getPlayHead());
    songBpm.store (transport.bpm, std::memory_order_relaxed);
    songNumerator.store (transport.timeSigNumerator, std::memory_order_relaxed);
    songDenominator.store (transport.timeSigDenominator, std::memory_order_relaxed);

    // In parts the bypass line has room for (a multiple of the engine's chunk,
    // so the output is the same as one call).
    auto* const* channels = buffer.getArrayOfWritePointers();
    for (int offset = 0; offset < numSamples;)
    {
        const auto part = std::min (kBypassPart, numSamples - offset);
        float* partChannels[ThunderEngine::kNumChannels] = {channels[0] + offset, channels[1] + offset};
        processPart (partChannels, part, transport, bypass);
        offset += part;
        if (offset < numSamples)
            transport = transport.advancedBy (part, preparedSampleRate);
    }
}

void ThunderProcessor::processPart (float* const* channels, int numSamples, const TransportState& transport,
                                    bool bypass) noexcept
{
    // The input goes into the line first, so bypass can start from it at any time.
    const auto start = bypassWrite;
    const auto haveLine = bypassMask > 0;
    if (haveLine)
    {
        for (int ch = 0; ch < ThunderEngine::kNumChannels; ++ch)
            for (int i = 0; i < numSamples; ++i)
                bypassLine[static_cast<std::size_t> (ch)][static_cast<std::size_t> ((start + i) & bypassMask)] =
                    channels[ch][i];
        bypassWrite = (start + numSamples) & bypassMask;
    }

    engine.process (channels, numSamples, transport, snapshot);

    const auto target = bypass ? 1.0f : 0.0f;
    if (!haveLine || (juce::exactlyEqual (bypassGain, 0.0f) && !bypass))
        return;

    for (int i = 0; i < numSamples; ++i)
    {
        bypassGain = bypassGain < target ? std::min (target, bypassGain + bypassStep)
                                         : std::max (target, bypassGain - bypassStep);
        const auto read = static_cast<std::size_t> ((start + i - bypassDelay) & bypassMask);
        for (int ch = 0; ch < ThunderEngine::kNumChannels; ++ch)
        {
            const auto delayed = bypassLine[static_cast<std::size_t> (ch)][read];
            channels[ch][i] += (delayed - channels[ch][i]) * bypassGain;
        }
    }
}

juce::AudioProcessorEditor* ThunderProcessor::createEditor()
{
    cleanUpOldCaptures (false);
    return new ThunderEditor (*this);
}

bool ThunderProcessor::hasEditor() const
{
    return true;
}

const juce::String ThunderProcessor::getName() const
{
    return "Thunder";
}

bool ThunderProcessor::acceptsMidi() const
{
    return false;
}

bool ThunderProcessor::producesMidi() const
{
    return false;
}

double ThunderProcessor::getTailLengthSeconds() const
{
    return engine.getTailSeconds();
}

// Host programs (PRD FR-PRESET-015): Init and the factory presets, in the DAW's
// own preset menu, loaded through the same path as the browser.
int ThunderProcessor::getNumPrograms()
{
    return PresetManager::numPrograms();
}

int ThunderProcessor::getCurrentProgram()
{
    // The loaded preset itself when it is a program (so the menu follows it
    // whatever number a project saved), else the program last set.
    const auto s = getSessionState();
    const auto byKey = PresetManager::programForKey (s.presetKey);
    return juce::jlimit (0, getNumPrograms() - 1, byKey >= 0 ? byKey : s.presetProgram);
}

void ThunderProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= getNumPrograms())
        return;

    // Loading writes parameters and the session: on the message thread only.
    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        loadProgramUnlessCurrent (index);
        return;
    }

    pendingProgram.store (index);
    triggerAsyncUpdate();
}

void ThunderProcessor::handleAsyncUpdate()
{
    const auto index = pendingProgram.exchange (-1);
    if (index >= 0 && index < getNumPrograms())
        loadProgramUnlessCurrent (index);
}

void ThunderProcessor::loadProgramUnlessCurrent (int index)
{
    // A host sending the program the project is on (many do when a project
    // reopens) must never load over its own, perhaps edited, sound. Once
    // another preset is loaded in Thunder, choosing the program loads it.
    const auto onIt = PresetManager::programForKey (presetManager.getCurrent().key) == index;
    if (index == getSessionState().presetProgram && onIt)
        return;

    presetManager.loadProgram (index);
}

void ThunderProcessor::programLoaded (const juce::String& key)
{
    // Init and factory presets are programs: the host's menu shows them. Other
    // presets leave the host's program as it was.
    const auto program = PresetManager::programForKey (key);
    if (program < 0)
        return;

    auto s = getSessionState();
    if (s.presetProgram == program)
        return;

    s.presetProgram = program;
    setSessionState (s);
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
}

const juce::String ThunderProcessor::getProgramName (int index)
{
    return PresetManager::programName (index);
}

void ThunderProcessor::changeProgramName (int, const juce::String&) {}

void ThunderProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto current = getSessionState();
    current.presetModified = presetManager.isModified();
    const auto b = getSoundB();
    juce::ValueTree tray;
    {
        const juce::ScopedLock lock (trayLock);
        tray = captureTray.toValueTree();
    }
    // Each continuous parameter's own value, exactly: the parameter tree keeps
    // it by way of 0…1 and back, which on a curved range can be a bit off, so a
    // project saved again after opening wouldn't match itself.
    auto parameters = apvts.copyState();
    for (auto saved : parameters)
        if (auto* f = dynamic_cast<juce::AudioParameterFloat*> (
                apvts.getParameter (saved.getProperty (state::ids::parameterId).toString())))
            saved.setProperty (state::ids::parameterValue, static_cast<double> (f->get()), nullptr);

    const auto tree = state::createState (parameters, current, THUNDER_VERSION_STRING,
                                          analysisWorker.getSourceRef().toValueTree(),
                                          b ? b->toValueTree (THUNDER_VERSION_STRING) : juce::ValueTree(), tray,
                                          workbench.toValueTree(), state::shapeCurveToTree (getShapeCurve()));

    state::writeBinaryState (tree, destData);
}

void ThunderProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    // Anything unreadable leaves the current state untouched. Projects saved
    // before v1.0 hold the state as XML.
    auto tree = state::readBinaryState (data, static_cast<std::size_t> (std::max (0, sizeInBytes)));
    if (!tree.isValid())
        if (const auto xml = getXmlFromBinary (data, sizeInBytes))
            tree = juce::ValueTree::fromXml (*xml);
    if (!tree.isValid())
        return;

    const auto loaded = state::loadState (tree);
    if (!loaded)
        return;

    // (A copy: the parameter tree shares what it is given and rewrites it.)
    const auto savedParameters = loaded->parameters.createCopy();
    apvts.replaceState (loaded->parameters);

    // Saved again, a project must give back exactly what it loaded. The saved
    // values are real units; a parameter is set through 0…1, and on a curved
    // range the nearest 0…1 value can map back a bit off the saved one. Every
    // value Thunder saves came from some 0…1 value, so a neighbour of the
    // nearest one gives it back exactly: use that (a continuous parameter keeps
    // the real value it was set to, which is what is saved).
    for (const auto& saved : savedParameters)
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (
            apvts.getParameter (saved.getProperty (state::ids::parameterId).toString()));
        const auto* value = saved.getPropertyPointer (state::ids::parameterValue);
        if (ranged == nullptr || value == nullptr || ranged->isDiscrete())
            continue;

        const auto wanted = static_cast<float> (static_cast<double> (*value));
        const auto nearest = ranged->getValue();
        if (juce::exactlyEqual (ranged->convertFrom0to1 (nearest), wanted))
            continue;
        auto below = nearest, above = nearest;
        for (int step = 0; step < 8; ++step)
        {
            below = std::nextafter (below, 0.0f);
            above = std::nextafter (above, 1.0f);
            const auto exact = juce::exactlyEqual (ranged->convertFrom0to1 (below), wanted) ? below
                             : juce::exactlyEqual (ranged->convertFrom0to1 (above), wanted) ? above
                                                                                             : -1.0f;
            if (exact >= 0.0f)
            {
                ranged->setValue (exact);
                ranged->sendValueChangedMessageToListeners (exact);
                break;
            }
        }
    }

    // A host can leave a switch or choice holding an in-between raw value (a
    // switch at 0.67 reads as on). The parameter tree then counts a saved "on"
    // as no change and skips it, so the raw value would outlive the restore and
    // the host would read it back. Every stepped parameter ends on a legal value.
    for (auto* parameter : getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter);
            ranged != nullptr && ranged->isDiscrete())
        {
            const auto raw = ranged->getValue();
            const auto legal = ranged->convertTo0to1 (ranged->convertFrom0to1 (raw));
            if (std::abs (legal - raw) > 1.0e-6f)
            {
                ranged->setValue (legal);
                ranged->sendValueChangedMessageToListeners (legal);
            }
        }

    // A damaged drawing is the only thing lost with it.
    setShapeCurve (state::shapeCurveFromTree (loaded->shapeCurve).value_or (params::ShapeCurve{}));

    setSessionState (loaded->session);
    presetManager.rememberLoadedSound (loaded->session);
    loadedNewerState.store (loaded->fromNewerVersion);

    // Morph's sound B is the project's: restored with it, or none.
    setSoundB (perform::SoundB::fromValueTree (loaded->morphSoundB));

    // So is the capture tray.
    {
        const juce::ScopedLock lock (trayLock);
        captureTray = capture::CaptureTray::fromValueTree (loaded->captureTray);
    }

    // And the layers: their settings and history. The audio is made again when
    // the Generate panel shows them.
    workbench.restore (loaded->generation);

    // The project's source loads in the background; a missing file is reported
    // by the editor, never here (PRD FR-INPUT-005).
    const auto source = source::SourceRef::fromValueTree (loaded->source);
    if (!source.isEmpty())
        analysisWorker.start();
    analysisWorker.restore (source);
}

state::SessionState ThunderProcessor::getSessionState() const
{
    const juce::ScopedLock lock (sessionLock);
    return session;
}

void ThunderProcessor::setSessionState (const state::SessionState& newState)
{
    params::Quality previous;
    {
        const juce::ScopedLock lock (sessionLock);
        previous = session.quality;
        session = newState;
    }

    analysisWorker.setLiveDetection (newState.keyAutoDetect);
    if (newState.quality != previous)
        applyQuality (newState.quality);
}

void ThunderProcessor::setQuality (params::Quality quality)
{
    auto s = getSessionState();
    s.quality = quality;
    setSessionState (s);
}

void ThunderProcessor::applyQuality (params::Quality quality)
{
    // Before the host prepares, prepareToPlay picks the session's Quality up.
    if (preparedSampleRate <= 0.0)
        return;

    // Re-preparing allocates and resets: never while processBlock runs.
    suspendProcessing (true);
    engine.prepare (preparedSampleRate, quality);
    setLatencySamples (engine.getLatencySamples()); // tells the host when it changed
    prepareBypass();
    suspendProcessing (false);
}

juce::File ThunderProcessor::getCapturesFolder() const
{
    return state::UserSettings::load (settingsFile).getCapturesFolder();
}

void ThunderProcessor::cleanUpOldCaptures (bool now)
{
    const auto settings = state::UserSettings::load (settingsFile);
    captureCleaner.start (settings.getCapturesFolder(), settings.deleteCapturesAfterDays, now);
}

void ThunderProcessor::armCapture()
{
    const auto current = getSessionState();
    const auto settings = state::UserSettings::load (settingsFile);

    // Init isn't a name worth putting in a file name.
    const auto preset = presetManager.getCurrent();
    captureWriter.setSettings (
        {settings.getCapturesFolder(), settings.captureFormat, preset.isInit() ? juce::String() : preset.name});

    auto& controller = engine.getCapture();
    controller.allocateQueue();
    controller.arm (current.captureBars, current.captureSource, current.captureTail, current.captureLoop);
    captureWriter.start();
}

void ThunderProcessor::cancelCapture()
{
    engine.getCapture().cancel();
}

void ThunderProcessor::loadSourceFile (const juce::File& file)
{
    analysisWorker.start();
    analysisWorker.loadFile (file);
}

void ThunderProcessor::setSoundB (std::optional<perform::SoundB> b)
{
    // One writer at a time: the UI and a host restoring state may both set it.
    const juce::ScopedLock lock (soundBLock);
    soundB = std::move (b);
    engine.getPerformance().setMorphSound (soundB ? soundB->toMorphSound() : perform::MorphSound{});
}

std::optional<perform::SoundB> ThunderProcessor::getSoundB() const
{
    const juce::ScopedLock lock (soundBLock);
    return soundB;
}

void ThunderProcessor::setShapeCurve (const params::ShapeCurve& curve)
{
    if (!curve.isValid())
        return;

    // One writer at a time, as for sound B.
    const juce::ScopedLock lock (shapeCurveLock);
    if (curve == shapeCurve)
        return;
    shapeCurve = curve;
    shapeCurveForAudio.write (curve);
    shapeCurveVersion.fetch_add (1, std::memory_order_relaxed);
}

params::ShapeCurve ThunderProcessor::getShapeCurve() const
{
    const juce::ScopedLock lock (shapeCurveLock);
    return shapeCurve;
}

void ThunderProcessor::shapeCurveDrawn()
{
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

params::ParamSnapshot ThunderProcessor::soundNow() const
{
    params::ParamSnapshot now;
    now.readFrom (parameterRefs);
    now.shapeCurve = getShapeCurve();
    return now;
}

std::optional<params::ParamSnapshot> ThunderProcessor::getMorphedValues() const
{
    const auto a = soundNow();
    const auto t = juce::jlimit (0.0f, 1.0f, a.get (params::ParamId::morphAmount) / 100.0f);

    const auto b = getSoundB();
    if (!b || t <= 0.0f)
        return std::nullopt;

    params::ParamSnapshot morphed;
    perform::applyMorph (a, b->toMorphSound(), t, morphed);
    return morphed;
}

bool ThunderProcessor::readPerformedValues (std::optional<params::ParamSnapshot>& out)
{
    perform::PerformedValues v;
    if (!engine.getPerformance().readPublished (v))
        return false;
    out = v.moved ? std::optional<params::ParamSnapshot> (v.values) : std::nullopt;
    return true;
}

capture::CaptureTray ThunderProcessor::getCaptureTray()
{
    // Checking a handful of files is cheap; the editor asks about once a second.
    const juce::ScopedLock lock (trayLock);
    captureTray.dropMissing();
    return captureTray;
}

void ThunderProcessor::removeFromCaptureTray (const juce::File& file)
{
    const juce::ScopedLock lock (trayLock);
    captureTray.remove (file);
}

generation::Workbench::Job ThunderProcessor::makeGenerationJob()
{
    generation::Workbench::Job job;
    // While another file loads, the one before it is still there: not for this.
    if (auto source = analysisWorker.getSourceStatus(); source.phase == analysis::AnalysisWorker::SourcePhase::Ready)
        job.source = std::move (source.buffer);
    job.request.current = soundNow();
    job.song = {songBpm.load(), songNumerator.load(), songDenominator.load()};
    if (preparedSampleRate > 0.0)
        job.sampleRate = preparedSampleRate;
    job.quality = getSessionState().quality;
    return job;
}

void ThunderProcessor::generateCandidates (int count)
{
    auto job = makeGenerationJob();
    job.count = count;
    workbench.generate (std::move (job));
}

void ThunderProcessor::rerollCandidates()
{
    workbench.reroll (makeGenerationJob());
}

void ThunderProcessor::bringBackCandidates()
{
    workbench.bringBack (makeGenerationJob());
}

bool ThunderProcessor::wouldGenerateDifferently()
{
    const auto job = makeGenerationJob();
    return !workbench.isUpToDate (job.source, job.request.current);
}

void ThunderProcessor::undoGeneration()
{
    if (const auto change = workbench.undo (makeGenerationJob()))
        setModules (change->values, change->locks);
}

void ThunderProcessor::redoGeneration()
{
    if (const auto change = workbench.redo (makeGenerationJob()))
        setModules (change->values, change->locks);
}

void ThunderProcessor::setModules (const params::ParamSnapshot& values, const generation::Locks& except)
{
    for (const auto& def : params::kParamDefs)
        if (generation::moduleIndex (def.group) && !except.isLocked (def.group))
            setParameterThroughHost (apvts, def, values.get (def.param));

    // A drawn shape that wouldn't play doesn't replace the one there.
    if (!except.isLocked (params::Group::Shape) && values.isOn (params::ParamId::shapeCustom))
        setShapeCurve (values.shapeCurve);
}

void ThunderProcessor::auditionCandidate (std::shared_ptr<const generation::Candidate> candidate)
{
    engine.getAudition().play (std::move (candidate));
}

void ThunderProcessor::applyCandidate (const generation::Candidate& candidate)
{
    if (!isApplied (candidate)) // again changes nothing, so it isn't a step to undo
    {
        const auto before = soundNow();
        setModules (candidate.sound.sound, workbench.keptBy (candidate));
        workbench.applied (candidate, before);
    }
    engine.getAudition().stop();
}

bool ThunderProcessor::isApplied (const generation::Candidate& candidate) const
{
    const auto now = soundNow();
    const auto kept = workbench.keptBy (candidate);
    if (!kept.isLocked (params::Group::Shape) && candidate.sound.sound.isOn (params::ParamId::shapeCustom) &&
        !(now.shapeCurve == candidate.sound.sound.shapeCurve))
        return false;
    return std::all_of (params::kParamDefs.begin(), params::kParamDefs.end(),
                        [&] (const params::ParamDef& def)
                        {
                            return !generation::moduleIndex (def.group) || kept.isLocked (def.group) ||
                                   std::abs (now.get (def.param) - candidate.sound.sound.get (def.param)) <=
                                       1.0e-4f * (def.max - def.min);
                        });
}

void ThunderProcessor::exportCandidate (std::shared_ptr<const generation::Candidate> candidate)
{
    const auto now = soundNow();
    const auto settings = state::UserSettings::load (settingsFile);
    workbench.requestExport (std::move (candidate),
                             {settings.getCapturesFolder(), settings.captureFormat,
                              now.get (params::ParamId::layerLevel) + now.get (params::ParamId::outputGain)});
}

capture::CaptureStatus ThunderProcessor::getCaptureStatus() const
{
    return capture::CaptureStatus::from (engine.getCapture(), captureWriter);
}

} // namespace thunder
