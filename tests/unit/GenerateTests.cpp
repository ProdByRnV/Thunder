// Working with generated layers (PRD FR-GEN-003…010, NFR-REL-002; ROADMAP
// T-1.3-04…06; UI.md §10.5): Undo and Redo through the sets made and the
// layers applied, what a project remembers of them, and the Generate panel.
// Headless: no window is shown.

#include "support/LayerRender.h"
#include "support/TestHost.h"
#include "support/TestSettings.h"

#include "core/capture/CaptureNaming.h"
#include "core/generation/History.h"
#include "core/generation/Workbench.h"
#include "core/state/StateIds.h"
#include "core/state/StateManager.h"
#include "core/state/UserSettings.h"
#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/params/ParameterLayout.h"
#include "plugin/ui/ParamUi.h"
#include "plugin/ui/theme/ThunderTheme.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <functional>
#include <limits>
#include <set>

using namespace thunder;
using namespace thunder::generation;
using Catch::Matchers::WithinAbs;
using params::Group;
using params::ParamId;
using Phase = Workbench::Phase;

namespace
{
constexpr double kRate = 48000.0;

struct TempFolder
{
    juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ThunderGenerateTests-" + juce::Uuid().toString());

    TempFolder() { folder.createDirectory(); }
    ~TempFolder() { folder.deleteRecursively(); }
};

bool waitFor (const std::function<bool()>& condition)
{
    for (int i = 0; i < 24000 && !condition(); ++i)
        juce::Thread::sleep (5);
    return condition();
}

// One bar at 120 BPM.
juce::File writeTune (const juce::File& folder, const juce::String& name = "Tune.wav",
                      std::vector<double> notes = {60, 63, 67, 70})
{
    const auto file = folder.getChildFile (name);
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    auto writer = capture::createWavWriter (stream, kRate, capture::CaptureFormat::Float32);
    REQUIRE (writer != nullptr);
    const auto audio = test::asStereo (test::playTune ({std::move (notes), 0.5, 0.002, 0.2, 5}, kRate, 2.0));
    REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    return file;
}

// A plugin as a project would have it, at Eco so the layers render quickly.
struct Plugin
{
    ThunderProcessor processor;

    explicit Plugin (const TempFolder& temp, bool prepare = true)
    {
        const auto settingsFile = temp.folder.getChildFile ("settings.xml");
        processor.setSettingsFile (settingsFile);
        test::chooseMotion (settingsFile);
        auto settings = state::UserSettings::load (settingsFile);
        settings.capturesFolder = temp.folder.getChildFile ("Captures");
        settings.save (settingsFile);
        processor.getPresetManager().setUserFolder (temp.folder.getChildFile ("Presets"));
        processor.setQuality (params::Quality::Eco);
        if (prepare)
            processor.prepareToPlay (kRate, 512);
    }

    Workbench& bench() { return processor.getWorkbench(); }

    void load (const juce::File& file)
    {
        processor.loadSourceFile (file);
        waitForSource();
    }

    void waitForSource()
    {
        REQUIRE (waitFor (
            [&]
            {
                return processor.getAnalysisWorker().getSourceStatus().phase ==
                       analysis::AnalysisWorker::SourcePhase::Ready;
            }));
    }

    std::vector<std::shared_ptr<const Candidate>> waitForSet()
    {
        REQUIRE (waitFor ([&] { return bench().getStatus().phase == Phase::Ready; }));
        return shown();
    }

    std::vector<std::shared_ptr<const Candidate>> shown()
    {
        std::vector<std::shared_ptr<const Candidate>> all;
        for (const auto& slot : bench().getStatus().slots)
            all.push_back (slot.candidate);
        return all;
    }

    void set (ParamId id, float value)
    {
        setParameterThroughHost (processor.getValueTreeState(), params::paramDef (id), value);
    }

    float get (ParamId id)
    {
        return processor.getValueTreeState().getRawParameterValue (ui::paramIdString (id))->load();
    }

    params::ParamSnapshot sound()
    {
        params::ParamSnapshot s;
        for (const auto& def : params::kParamDefs)
            s.values[params::toIndex (def.param)] = get (def.param);
        return s;
    }

    juce::MemoryBlock save()
    {
        juce::MemoryBlock data;
        processor.getStateInformation (data);
        return data;
    }
};

// Whether two sounds agree, as far as a host keeps values.
bool same (const params::ParamSnapshot& a, const params::ParamSnapshot& b)
{
    return std::all_of (params::kParamDefs.begin(), params::kParamDefs.end(),
                        [&] (const params::ParamDef& def)
                        {
                            const auto scale = 1.0e-4f * (def.max - def.min);
                            if (std::abs (a.get (def.param) - b.get (def.param)) <= scale)
                                return true;
                            UNSCOPED_INFO (std::string (def.id)
                                           << ": " << a.get (def.param) << " and " << b.get (def.param));
                            return false;
                        });
}

std::shared_ptr<LayerSet> makeSet (std::uint32_t seed, int numCandidates = 0, int frames = 0)
{
    auto set = std::make_shared<LayerSet>();
    set->settings.seed = seed;
    for (int i = 0; i < numCandidates; ++i)
    {
        auto c = std::make_shared<Candidate>();
        c->audio.setSize (2, frames);
        set->candidates.push_back (c);
    }
    return set;
}

AppliedSound makeApplied (const juce::String& name, float before, float after)
{
    AppliedSound a;
    a.name = name;
    a.before.values[params::toIndex (ParamId::grainAmount)] = before;
    a.after.values[params::toIndex (ParamId::grainAmount)] = after;
    return a;
}
} // namespace

// ---------------------------------------------------------------------------
// History
// ---------------------------------------------------------------------------

TEST_CASE ("The history goes back and forward through sets and applied layers", "[unit][generate]")
{
    History h;
    CHECK (h.isEmpty());
    CHECK (h.toUndo() == nullptr);
    CHECK (h.getShown() == nullptr);

    const auto first = makeSet (1), second = makeSet (2), third = makeSet (3);
    h.add (first);
    h.add (makeApplied ("Haze", 10.0f, 20.0f));
    h.add (second);
    CHECK (h.getShown() == second);
    CHECK (h.toUndo()->describe() == "new layers (seed 2)");
    CHECK (h.toRedo() == nullptr);

    h.undo();
    CHECK (h.getShown() == first);
    CHECK (h.toUndo()->describe() == "applying Haze");
    CHECK (h.toRedo()->set == second);
    h.undo();
    h.undo();
    h.undo(); // one too many
    CHECK (h.getShown() == nullptr);
    CHECK (h.toUndo() == nullptr);

    h.redo();
    h.redo();
    CHECK (h.getShown() == first);

    // Something new: what was undone is gone.
    h.add (third);
    CHECK (h.getShown() == third);
    CHECK (h.toRedo() == nullptr);
    CHECK (h.find (second->id) == nullptr);
    CHECK (h.find (first->id) == first);
    CHECK (h.getNumSteps() == 3);
}

TEST_CASE ("The history keeps its latest steps, and the set before them", "[unit][generate]")
{
    STATIC_REQUIRE (History::kMaxSteps >= 20); // PRD FR-GEN-006
    History h;
    for (int i = 0; i < History::kMaxSteps + 5; ++i)
        h.add (makeSet (static_cast<std::uint32_t> (i)));
    CHECK (h.getNumSteps() == History::kMaxSteps);

    auto undone = 0;
    while (h.toUndo() != nullptr)
    {
        h.undo();
        ++undone;
    }
    CHECK (undone == History::kMaxSteps);
    REQUIRE (h.getShown() != nullptr);
    CHECK (h.getShown()->settings.seed == 4);
}

TEST_CASE ("Audio far back in the history is forgotten, never the set shown", "[unit][generate]")
{
    History h;
    constexpr int kFrames = 1000;
    constexpr std::size_t kSetBytes = 4 * 2 * kFrames * sizeof (float);
    std::vector<std::shared_ptr<LayerSet>> sets;
    for (int i = 0; i < 6; ++i)
    {
        sets.push_back (makeSet (static_cast<std::uint32_t> (i), 4, kFrames));
        h.add (sets.back());
    }
    const auto inMemory = [&]
    {
        std::string s;
        for (const auto& set : sets)
            s += set->isInMemory() ? 'x' : '-';
        return s;
    };

    h.forgetOldAudio (3 * kSetBytes);
    CHECK (inMemory() == "---xxx");
    h.undo();
    h.undo();
    h.forgetOldAudio (2 * kSetBytes);
    CHECK (h.getShown() == sets[3]);
    CHECK (sets[3]->isInMemory());
    h.forgetOldAudio (0);
    CHECK (inMemory() == "---x--");
}

TEST_CASE ("The history survives being saved", "[unit][generate][state]")
{
    History h;
    auto first = makeSet (48213);
    first->settings.intensity = 0.35f;
    first->settings.locks.set (Group::Space, true);
    first->settings.locks.set (Group::Tone, true);
    first->current.values[params::toIndex (ParamId::spaceDecay)] = 12.5f; // locked: it shaped the set
    first->current.values[params::toIndex (ParamId::keyRoot)] = 7.0f;
    first->current.values[params::toIndex (ParamId::grainAmount)] = 99.0f; // not locked: it didn't
    h.add (first);
    auto applied = makeApplied ("Half Light", 12.0f, 34.0f);
    applied.locks.set (Group::Duck, true);
    h.add (applied);
    h.add (makeSet (999999));
    h.undo();

    juce::ValueTree tree{state::ids::generation};
    h.writeTo (tree);

    // As the project stores it.
    juce::MemoryBlock data;
    state::writeBinaryState (tree, data);
    auto loaded = History::readFrom (state::readBinaryState (data.getData(), data.getSize()));

    CHECK (loaded.getNumSteps() == 3);
    REQUIRE (loaded.toRedo() != nullptr);
    REQUIRE (loaded.toRedo()->set != nullptr);
    CHECK (loaded.toRedo()->set->settings.seed == 999999);
    REQUIRE (loaded.toUndo() != nullptr);
    CHECK (loaded.toUndo()->describe() == "applying Half Light");
    CHECK (loaded.toUndo()->applied.locks == applied.locks);
    CHECK_THAT (loaded.toUndo()->applied.before.get (ParamId::grainAmount), WithinAbs (12.0, 1.0e-6));
    CHECK_THAT (loaded.toUndo()->applied.after.get (ParamId::grainAmount), WithinAbs (34.0, 1.0e-6));

    const auto shown = loaded.getShown();
    REQUIRE (shown != nullptr);
    CHECK (shown->settings == first->settings);
    CHECK (shown->id != first->id);
    CHECK_FALSE (shown->isInMemory());
    CHECK (shown->fits (first->current));
    CHECK_THAT (shown->current.get (ParamId::spaceDecay), WithinAbs (12.5, 1.0e-6));

    // Another key, or another setting in a locked module, makes other layers.
    auto now = first->current;
    now.values[params::toIndex (ParamId::grainAmount)] = 1.0f;
    CHECK (shown->fits (now));
    now.values[params::toIndex (ParamId::spaceDecay)] = 3.0f;
    CHECK_FALSE (shown->fits (now));
    now = first->current;
    now.values[params::toIndex (ParamId::keyRoot)] = 2.0f;
    CHECK_FALSE (shown->fits (now));
}

TEST_CASE ("A damaged history loads what it can", "[unit][generate][state]")
{
    History h;
    h.add (makeSet (5));
    h.add (makeApplied ("Haze", 10.0f, 20.0f));
    h.add (makeSet (6));
    juce::ValueTree good{state::ids::generation};
    h.writeTo (good);
    const auto setTree = [&] (int index) { return good.getChild (index); };

    // A set without a readable seed, and steps that aren't complete, drop out.
    setTree (2).setProperty (state::ids::generationSeed, "not a seed", nullptr);
    good.appendChild (juce::ValueTree{"Nonsense"}, nullptr);
    good.appendChild (juce::ValueTree{state::ids::appliedSound}, nullptr);
    setTree (0).setProperty (state::ids::generationIntensity, std::numeric_limits<double>::quiet_NaN(), nullptr);
    setTree (0).setProperty (state::ids::generationLocks, "space nothing 12", nullptr);
    auto before = setTree (1).getChildWithName (state::ids::appliedBefore);
    before.setProperty ("grainAmount", 1.0e9, nullptr);
    before.setProperty ("spaceDecay", std::numeric_limits<double>::infinity(), nullptr);
    before.setProperty ("unknownControl", 1.0, nullptr);
    good.setProperty (state::ids::generationDone, 1000, nullptr);

    const auto loaded = History::readFrom (good);
    CHECK (loaded.getNumSteps() == 2);
    CHECK (loaded.toRedo() == nullptr);
    REQUIRE (loaded.toUndo() != nullptr);
    const auto& values = loaded.toUndo()->applied.before;
    CHECK_THAT (values.get (ParamId::grainAmount), WithinAbs (params::paramDef (ParamId::grainAmount).max, 1.0e-6));
    CHECK_THAT (values.get (ParamId::spaceDecay), WithinAbs (params::paramDef (ParamId::spaceDecay).def, 1.0e-6));
    REQUIRE (loaded.getShown() != nullptr);
    CHECK_THAT (loaded.getShown()->settings.intensity, WithinAbs (0.5, 1.0e-6));
    CHECK (locksToText (loaded.getShown()->settings.locks) == "space");

    // Far too many steps: the limit holds.
    juce::ValueTree many{state::ids::generation};
    for (int i = 0; i < 500; ++i)
        many.appendChild (setTree (0).createCopy(), nullptr);
    CHECK (History::readFrom (many).getNumSteps() == History::kMaxSteps);
    CHECK (History::readFrom ({}).isEmpty());
}

// ---------------------------------------------------------------------------
// The workbench, in the plugin
// ---------------------------------------------------------------------------

TEST_CASE ("Re-rolling makes other layers; Undo and Redo bring sets back at once", "[unit][generate][plugin]")
{
    TempFolder temp;
    Plugin p (temp);
    p.load (writeTune (temp.folder));
    p.bench().setSeed (48213);
    p.bench().setIntensity (0.4f);
    CHECK (p.processor.wouldGenerateDifferently());

    p.processor.generateCandidates (2);
    CHECK (p.bench().getStatus().phase == Phase::Rendering);
    CHECK (p.bench().getStatus().undo.isEmpty()); // not while a set is being made
    const auto first = p.waitForSet();
    REQUIRE (first.size() == 2);
    CHECK (first.front()->sound.seed == 48213);
    CHECK_FALSE (p.processor.wouldGenerateDifferently());

    p.bench().setIntensity (0.9f);
    CHECK (p.processor.wouldGenerateDifferently());
    p.processor.rerollCandidates();
    CHECK (p.bench().getSettings().seed != 48213);
    const auto second = p.waitForSet();
    for (const auto& c : second)
        for (const auto& old : first)
            CHECK (c->sound.seed != old->sound.seed);

    // The very same audio, without rendering, and the controls go with it.
    p.processor.undoGeneration();
    CHECK (p.bench().getStatus().phase == Phase::Ready);
    CHECK (p.shown() == first);
    CHECK (p.bench().getSettings().seed == 48213);
    CHECK_THAT (p.bench().getSettings().intensity, WithinAbs (0.4, 1.0e-6));
    CHECK_FALSE (p.processor.wouldGenerateDifferently());
    p.processor.redoGeneration();
    CHECK (p.shown() == second);
    CHECK_THAT (p.bench().getSettings().intensity, WithinAbs (0.9, 1.0e-6));

    // Back before the first set there is none.
    p.processor.undoGeneration();
    p.processor.undoGeneration();
    CHECK (p.bench().getStatus().phase == Phase::Idle);
    CHECK_FALSE (p.bench().getStatus().shown.has_value());
    p.processor.redoGeneration();
    CHECK (p.shown() == first);
}

TEST_CASE ("Cancelling a re-roll leaves everything as it was", "[unit][generate][plugin]")
{
    TempFolder temp;
    Plugin p (temp);

    // Without a melody nothing starts, and the seed stays.
    p.bench().setSeed (7);
    p.processor.generateCandidates();
    CHECK (p.bench().getStatus().phase == Phase::Idle);
    CHECK (p.bench().getStatus().failure == CandidateWorker::Failure::NoSource);
    p.processor.rerollCandidates();
    CHECK (p.bench().getSettings().seed == 7);
    CHECK (p.bench().getStatus().undo.isEmpty());

    p.load (writeTune (temp.folder));
    p.processor.generateCandidates (1);
    const auto first = p.waitForSet();

    p.processor.rerollCandidates();
    CHECK (p.bench().getStatus().phase == Phase::Rendering);
    p.processor.undoGeneration(); // does nothing now
    CHECK (p.bench().getStatus().phase == Phase::Rendering);
    p.bench().cancel();
    CHECK (p.bench().getStatus().phase == Phase::Ready);
    CHECK (p.shown() == first);
    CHECK (p.bench().getSettings().seed == 7);
    CHECK (p.bench().getStatus().undo == "new layers (seed 7)");
    CHECK (p.bench().getStatus().redo.isEmpty());
}

TEST_CASE ("Undoing an applied layer brings the sound back, and Redo what it had become", "[unit][generate][plugin]")
{
    TempFolder temp;
    Plugin p (temp);
    p.set (ParamId::grainAmount, 33.0f);
    p.set (ParamId::spaceDecay, 7.0f);
    const auto own = p.sound();
    p.load (writeTune (temp.folder));
    p.bench().setSeed (11);
    p.processor.generateCandidates (1);
    const auto candidate = p.waitForSet().front();

    // Locked after it was made: still left alone.
    p.bench().setLocked (Group::Space, true);
    CHECK_FALSE (p.processor.isApplied (*candidate));
    p.processor.applyCandidate (*candidate);
    CHECK (p.processor.isApplied (*candidate));
    CHECK_THAT (p.get (ParamId::spaceDecay), WithinAbs (7.0, 0.01));
    CHECK_FALSE (same (p.sound(), own));
    CHECK (p.bench().getStatus().undo == "applying " + candidate->sound.character);

    // Again: nothing changes, so there is nothing more to undo.
    p.processor.applyCandidate (*candidate);

    // Changed by hand since, also a control that isn't a module's.
    p.set (ParamId::widthAmount, 133.0f);
    p.set (ParamId::mix, 21.0f);
    const auto worked = p.sound();
    CHECK_FALSE (p.processor.isApplied (*candidate));

    p.processor.undoGeneration();
    auto expected = own;
    expected.values[params::toIndex (ParamId::mix)] = 21.0f;
    CHECK (same (p.sound(), expected));
    CHECK (p.bench().getStatus().undo == "new layers (seed 11)");
    CHECK (p.bench().getStatus().redo == "applying " + candidate->sound.character);

    p.processor.redoGeneration();
    CHECK (same (p.sound(), worked));
    p.processor.undoGeneration();
    CHECK (same (p.sound(), expected));
}

TEST_CASE ("A reopened project makes the same layers again", "[unit][generate][plugin][state]")
{
    TempFolder temp;
    juce::MemoryBlock data;
    std::vector<std::shared_ptr<const Candidate>> made;
    std::uint32_t rerolled = 0;
    {
        Plugin p (temp);
        p.load (writeTune (temp.folder));
        p.set (ParamId::keyRoot, 3.0f);
        p.set (ParamId::toneOn, 1.0f);
        p.set (ParamId::hpFreq, 345.0f);
        p.bench().setSeed (222);
        p.bench().setIntensity (0.7f);
        p.bench().setLocked (Group::Tone, true);
        p.processor.generateCandidates();
        made = p.waitForSet();
        p.processor.applyCandidate (*made[1]);
        p.processor.rerollCandidates();
        p.waitForSet();
        rerolled = p.bench().getSettings().seed;
        p.processor.undoGeneration();
        data = p.save();
    }

    // The settings and the history are there at once, the audio isn't.
    Plugin p (temp);
    p.processor.setStateInformation (data.getData(), static_cast<int> (data.getSize()));
    CHECK (p.bench().getSettings().seed == 222);
    CHECK (p.bench().getSettings().locks.isLocked (Group::Tone));
    CHECK (p.bench().getStatus().phase == Phase::Idle);
    REQUIRE (p.bench().getStatus().shown.has_value());
    CHECK (p.bench().getStatus().undo == "applying " + made[1]->sound.character);
    CHECK (p.bench().getStatus().redo == "new layers (seed " + seedToText (rerolled) + ")");

    p.waitForSource();
    p.processor.bringBackCandidates();
    CHECK (p.bench().getStatus().phase == Phase::Rendering);
    CHECK (p.bench().getStatus().redo.isNotEmpty()); // it isn't a new set
    const auto again = p.waitForSet();
    REQUIRE (again.size() == made.size());
    for (std::size_t i = 0; i < made.size(); ++i)
    {
        INFO ("layer " << i);
        CHECK (again[i]->sound.seed == made[i]->sound.seed);
        CHECK (again[i]->sound.character == made[i]->sound.character);
        // (the output and performance controls aren't part of a layer)
        auto same_ = true;
        for (const auto& def : params::kParamDefs)
            if (moduleIndex (def.group))
                same_ = same_ && std::abs (again[i]->sound.sound.get (def.param) -
                                           made[i]->sound.sound.get (def.param)) <= 1.0e-4f * (def.max - def.min);
        CHECK (same_);

        const auto frames = made[i]->audio.getNumSamples();
        REQUIRE (again[i]->audio.getNumSamples() == frames);
        auto difference = 0.0f;
        for (int n = 0; n < frames; ++n)
            difference =
                std::max (difference, std::abs (again[i]->audio.getSample (0, n) - made[i]->audio.getSample (0, n)));
        CHECK (difference < 1.0e-3f);
    }

    // Applying still undoes, and bringing back is done once.
    p.processor.bringBackCandidates();
    CHECK (p.bench().getStatus().phase == Phase::Ready);
    CHECK_FALSE (p.processor.wouldGenerateDifferently());

    // A saved state without any layers clears them.
    Plugin fresh (temp);
    const auto empty = fresh.save();
    p.processor.setStateInformation (empty.getData(), static_cast<int> (empty.getSize()));
    CHECK (p.bench().getStatus().phase == Phase::Idle);
    CHECK_FALSE (p.bench().getStatus().shown.has_value());
    CHECK (p.bench().getStatus().undo.isEmpty());
}

TEST_CASE ("Projects that never made layers are saved as before", "[unit][generate][state]")
{
    TempFolder temp;
    Plugin p (temp, false);
    const auto sessionOf = [] (const juce::MemoryBlock& data)
    { return state::readBinaryState (data.getData(), data.getSize()).getChildWithName (state::ids::session); };

    CHECK_FALSE (sessionOf (p.save()).getChildWithName (state::ids::generation).isValid());
    p.bench().setIntensity (0.25f);
    const auto saved = sessionOf (p.save()).getChildWithName (state::ids::generation);
    REQUIRE (saved.isValid());
    const auto settings = readSettings (saved);
    REQUIRE (settings.has_value());
    CHECK (*settings == p.bench().getSettings()); // with the seed it picked

    // Nothing about older projects changes: the state version is still 2.
    CHECK (state::kCurrentStateVersion == 2);
}

TEST_CASE ("Layers follow the DAW's sample rate, wherever the history is", "[unit][generate][plugin]")
{
    TempFolder temp;
    Plugin p (temp);
    p.load (writeTune (temp.folder));
    p.processor.generateCandidates (1);
    const auto first = p.waitForSet();
    p.processor.rerollCandidates();
    p.waitForSet();
    p.processor.undoGeneration();
    REQUIRE (p.shown() == first);

    p.processor.prepareToPlay (44100.0, 512);
    const auto again = p.waitForSet();
    REQUIRE (again.size() == 1);
    CHECK_THAT (again.front()->source->sampleRate, WithinAbs (44100.0, 1.0e-9));
    CHECK (again.front()->sound.seed == first.front()->sound.seed);

    // The other set was made at the old rate, so going to it renders it again.
    p.processor.redoGeneration();
    CHECK (p.bench().getStatus().phase == Phase::Rendering);
    CHECK_THAT (p.waitForSet().front()->source->sampleRate, WithinAbs (44100.0, 1.0e-9));
}

// ---------------------------------------------------------------------------
// The panel (UI.md §10.5)
// ---------------------------------------------------------------------------

namespace
{
struct Window
{
    TempFolder temp;
    Plugin plugin{temp};
    std::unique_ptr<juce::AudioProcessorEditor> owner;
    ThunderEditor* editor = nullptr;

    Window()
    {
        owner.reset (plugin.processor.createEditorAndMakeActive());
        editor = dynamic_cast<ThunderEditor*> (owner.get());
        REQUIRE (editor != nullptr);
    }

    ~Window() { plugin.processor.editorBeingDeleted (owner.get()); }

    ui::GeneratePanel& open()
    {
        editor->openGeneratePanel();
        editor->updateGeneration (true, 1.0);
        REQUIRE (editor->getGeneratePanel() != nullptr);
        return *editor->getGeneratePanel();
    }

    void frame (double seconds = 0.016) { editor->updateGeneration (true, seconds); }

    void waitForCards()
    {
        REQUIRE (waitFor (
            [&]
            {
                frame();
                return plugin.bench().getStatus().phase == Phase::Ready;
            }));
        frame();
    }
};
} // namespace

TEST_CASE ("Generate opens the panel over the module, and a module click closes it", "[unit][ui][generate]")
{
    Window w;
    auto& e = *w.editor;
    REQUIRE (e.getTopBar().onGenerate);
    e.getTopBar().onGenerate();
    REQUIRE (e.getGeneratePanel() != nullptr);
    auto& panel = *e.getGeneratePanel();

    // It slides in over 320 ms; then nothing behind it can be reached.
    w.frame (0.1);
    CHECK_FALSE (panel.isFullyOpen());
    CHECK (e.getOutputPanel().isVisible());
    w.frame (0.3);
    CHECK (panel.isFullyOpen());
    CHECK_FALSE (e.getOutputPanel().isVisible());
    CHECK_FALSE (e.getModulePanel (0).isVisible());
    CHECK (e.getVisualiser().isVisible());
    CHECK (panel.getBounds() == juce::Rectangle<int> (0, 348, 1040, 280));

    auto closed = false;
    const auto after = panel.onClosed;
    panel.onClosed = [&] { closed = true; };
    e.getChain().onSelect (3);
    w.frame (0.1);
    CHECK_FALSE (closed);
    CHECK (e.getModulePanel (3).isVisible()); // seen as it slides away
    CHECK (e.getOutputPanel().isVisible());
    w.frame (0.3);
    CHECK (closed);
}

TEST_CASE ("The Generate panel says what to do before there are layers", "[unit][ui][generate]")
{
    Window w;
    auto& panel = w.open();
    CHECK (panel.getEmptyText().contains ("Drop an audio file"));
    CHECK_FALSE (panel.getCard (0).isVisible());
    CHECK_FALSE (panel.getGenerateButton().isEnabled());
    CHECK_FALSE (panel.getRerollButton().isEnabled());
    CHECK_FALSE (panel.getUndoButton().isEnabled());

    // It starts with a seed of its own, ready to copy.
    CHECK (seedFromText (panel.getSeedField().getText()) == w.plugin.bench().getSettings().seed);

    w.plugin.load (writeTune (w.temp.folder));
    w.frame();
    CHECK (panel.getEmptyText().contains ("Generate makes four"));
    CHECK (panel.getGenerateButton().isEnabled());
    CHECK (panel.getGenerateButton().getVariant() == ui::ThunderButton::Variant::primary);
    CHECK_FALSE (panel.getRerollButton().isEnabled());

    // A silent file has no layers.
    {
        const auto file = w.temp.folder.getChildFile ("Silence.wav");
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        auto writer = capture::createWavWriter (stream, kRate, capture::CaptureFormat::Float32);
        juce::AudioBuffer<float> silence (2, 48000);
        silence.clear();
        writer->writeFromAudioSampleBuffer (silence, 0, 48000);
        writer.reset();
        w.plugin.processor.loadSourceFile (file);

        // Until it is loaded, nothing is made from the one before (checked below).
        panel.getSeedField().setText ("123", false);
        panel.getSeedField().onReturnKey();
        REQUIRE (waitFor (
            [&]
            {
                const auto s = w.plugin.processor.getAnalysisWorker().getSourceStatus();
                return s.phase == analysis::AnalysisWorker::SourcePhase::Ready && s.name == "Silence.wav";
            }));
    }
    panel.generate();
    REQUIRE (waitFor ([&] { return w.plugin.bench().getStatus().failure != CandidateWorker::Failure::None; }));
    w.frame();
    CHECK (panel.getEmptyText() == CandidateWorker::describe (CandidateWorker::Failure::SilentSource));
    CHECK_FALSE (w.plugin.bench().getStatus().shown.has_value());
}

TEST_CASE ("The panel makes, plays, applies and undoes layers", "[unit][ui][generate]")
{
    Window w;
    auto& processor = w.plugin.processor;
    auto& audition = processor.getAudition();
    auto& panel = w.open();
    w.plugin.load (writeTune (w.temp.folder));

    // A seed typed or pasted, then Enter.
    panel.getSeedField().setText ("#48213", false);
    panel.getSeedField().onReturnKey();
    CHECK (panel.getSeedField().getText() == "48213");
    CHECK (w.plugin.bench().getStatus().phase == Phase::Rendering);
    CHECK (panel.getCancelButton().isVisible());
    CHECK_FALSE (panel.getGenerateButton().isVisible());
    CHECK (panel.getCard (0).isVisible());
    CHECK (panel.getEmptyText().isEmpty());
    w.waitForCards();

    CHECK_FALSE (panel.getCancelButton().isVisible());
    CHECK_FALSE (panel.getGenerateButton().isEnabled()); // it would only make the same
    CHECK (panel.getRerollButton().isEnabled());
    CHECK (panel.getRerollButton().getVariant() == ui::ThunderButton::Variant::primary);
    std::set<juce::String> characters;
    for (int i = 0; i < ui::GeneratePanel::kNumCards; ++i)
    {
        auto& card = panel.getCard (i);
        REQUIRE (card.getShown().candidate != nullptr);
        characters.insert (card.getShown().candidate->sound.character);
        CHECK (card.getApplyButton().isEnabled());
        CHECK (ui::CandidateCard::describeModules (*card.getShown().candidate).isNotEmpty());
        CHECK (card.getPlayButton().getTitle().startsWith ("Layer "));
    }
    CHECK (characters.size() == 4);

    // A click plays a card, another switches, the same again goes back.
    panel.getCard (1).getPlayButton().onClick();
    CHECK (audition.getPlaying() == panel.getCard (1).getShown().candidate);
    CHECK (panel.getCard (1).getShown().playing);
    CHECK (panel.getHint().startsWith ("B plays"));
    panel.getCard (2).getPlayButton().onClick();
    CHECK (audition.getPlaying() == panel.getCard (2).getShown().candidate);
    CHECK_FALSE (panel.getCard (1).getShown().playing);
    panel.getCard (2).getPlayButton().onClick();
    CHECK (audition.getPlaying() == nullptr);
    panel.getListenControl().choose (1);
    CHECK (audition.isSolo());

    // Re-roll while C plays: C goes on until the new one is there.
    const auto oldC = panel.getCard (2).getShown().candidate;
    panel.play (2);
    panel.reroll();
    CHECK (audition.getPlaying() == oldC);
    w.waitForCards();
    const auto newC = panel.getCard (2).getShown().candidate;
    CHECK (newC != oldC);
    CHECK (audition.getPlaying() == newC);
    CHECK (panel.getUndoButton().isEnabled());
    CHECK (panel.getUndoButton().getTooltip().startsWith ("Undo new layers"));
    panel.undo();
    CHECK (audition.getPlaying() == oldC);
    CHECK (panel.getSeedField().getText() == "48213");

    // Apply: the controls move, the card says so, and the live layer is back.
    const auto own = w.plugin.sound();
    panel.getCard (2).getApplyButton().onClick();
    CHECK (audition.getPlaying() == nullptr);
    CHECK (processor.isApplied (*oldC));
    CHECK (panel.getCard (2).getShown().applied);
    CHECK (panel.getCard (2).getApplyButton().getButtonText() == "Applied");
    panel.undo();
    CHECK (same (w.plugin.sound(), own));
    CHECK (panel.getCard (2).getApplyButton().getButtonText() == "Apply");

    // The WAV for dragging.
    auto& card = panel.getCard (0);
    CHECK (card.getFile() == juce::File());
    card.writeFile();
    REQUIRE (waitFor ([&] { return card.getFile() != juce::File(); }));
    CHECK (card.getFile().existsAsFile());
    CHECK (card.getFile().getParentDirectory() == processor.getCapturesFolder());

    // Nothing plays on unseen: not with the window hidden, nor the panel closed.
    panel.play (0);
    w.editor->updateGeneration (false, 0.25);
    CHECK (audition.getPlaying() == nullptr);
    panel.play (0);
    CHECK (audition.getPlaying() != nullptr);
    panel.close();
    CHECK (audition.getPlaying() == nullptr);
}

TEST_CASE ("Locks and Intensity in the panel are the project's", "[unit][ui][generate]")
{
    Window w;
    auto& panel = w.open();
    auto& bench = w.plugin.bench();

    // A padlock on the module's own panel is the same lock.
    auto& space = w.editor->getModulePanel (4);
    REQUIRE (space.getGroup() == Group::Space);
    space.getLockButton().onClick();
    CHECK (bench.getSettings().locks.isLocked (Group::Space));
    w.frame();
    CHECK (panel.getLock (Group::Space).getToggleState());
    panel.getLock (Group::Space).setToggleState (false, juce::dontSendNotification);
    panel.getLock (Group::Space).onClick();
    CHECK_FALSE (bench.getSettings().locks.isLocked (Group::Space));
    w.frame();
    CHECK_FALSE (space.getLockButton().getToggleState());

    panel.getIntensity().setValue (80.0, juce::sendNotificationSync);
    CHECK_THAT (bench.getSettings().intensity, WithinAbs (0.8, 1.0e-6));

    // What isn't a seed changes nothing.
    bench.setSeed (321);
    w.frame();
    panel.getSeedField().setText ("", false);
    panel.getSeedField().onFocusLost();
    CHECK (bench.getSettings().seed == 321);
    CHECK (panel.getSeedField().getText() == "321");
    CHECK (panel.enterSeed (" #99 "));
    CHECK (bench.getSettings().seed == 99);
}

TEST_CASE ("Under Reduce Motion the panel opens and closes at once", "[unit][ui][generate][motion]")
{
    TempFolder temp;
    Plugin p (temp);
    test::chooseMotion (temp.folder.getChildFile ("settings.xml"), true);
    std::unique_ptr<juce::AudioProcessorEditor> owner (p.processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*owner);
    e.openGeneratePanel();
    CHECK (e.getGeneratePanel()->isFullyOpen());
    auto closed = false;
    e.getGeneratePanel()->onClosed = [&] { closed = true; };
    e.getGeneratePanel()->close();
    e.updateGeneration (true, 0.001);
    CHECK (closed);
    p.processor.editorBeingDeleted (owner.get());
    owner.reset();

    // The switch is shared by every window: off again for the other tests.
    test::chooseMotion (temp.folder.getChildFile ("settings.xml"), false);
    owner.reset (p.processor.createEditorAndMakeActive());
    p.processor.editorBeingDeleted (owner.get());
}

TEST_CASE ("Everything in the Generate panel has a name and says what it does", "[unit][ui][generate]")
{
    Window w;
    auto& panel = w.open();
    auto checked = 0;
    std::function<void (juce::Component&)> check = [&] (juce::Component& c)
    {
        if (dynamic_cast<juce::Button*> (&c) != nullptr || dynamic_cast<juce::Slider*> (&c) != nullptr ||
            dynamic_cast<juce::TextEditor*> (&c) != nullptr)
        {
            auto* button = dynamic_cast<juce::Button*> (&c);
            const auto name = c.getTitle().isNotEmpty() ? c.getTitle()
                              : button != nullptr       ? button->getButtonText()
                                                        : juce::String();
            INFO (name);
            CHECK (name.isNotEmpty());
            auto* tip = dynamic_cast<juce::TooltipClient*> (&c);
            CHECK ((tip != nullptr && tip->getTooltip().isNotEmpty()));
            ++checked;
            return;
        }
        for (auto* child : c.getChildren())
            check (*child);
    };
    check (panel);
    CHECK (checked >= 4 * 2 + 9 + 10);
}
