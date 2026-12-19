// Renders the editor to PNG files for a visual check of the layout (hidden:
// run with "[editorshot]"). Files go to the temp folder: Thunder-editor-*.png.

#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/ui/ParamUi.h"
#include "plugin/ui/regions/ModulePanels.h"
#include "support/TestHost.h"
#include "support/TestSettings.h"

#include <catch2/catch_test_macros.hpp>

#include <iostream>

using namespace thunder;

namespace
{
void save (ThunderEditor& e, const juce::String& name, float scale)
{
    // The base-size content at `scale`, the way a window at that size shows it.
    auto& c = e.getContent();
    const auto image = c.createComponentSnapshot (c.getLocalBounds(), true, scale);
    const auto file =
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editor-" + name + ".png");
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (image, out);
    std::cout << file.getFullPathName() << "\n";
}
} // namespace

TEST_CASE ("Editor snapshot", "[.][editorshot]")
{
    ThunderProcessor processor;
    processor.setSettingsFile (
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editorshot-settings.xml"));
    processor.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);

    for (int i = 0; i < e.getNumModules(); ++i)
    {
        e.selectModule (i);
        save (e, "module" + juce::String (i), 1.0f);
    }

    e.selectModule (2);
    save (e, "module2-200", 2.0f);

    // The chain in another order: Space, Grains, Tone, (Static), Pitch, Time, Width, Shape.
    {
        auto& apvts = processor.getValueTreeState();
        const int order[] = {3, 2, 4, 0, 1, 5, 6};
        for (int i = 0; i < 7; ++i)
        {
            auto* slot = apvts.getParameter ("chainSlot" + juce::String (i + 1));
            slot->setValueNotifyingHost (slot->convertTo0to1 (static_cast<float> (order[i])));
        }
        e.selectModule (4);
        save (e, "chain-reordered", 1.0f);
        for (int i = 0; i < 7; ++i)
        {
            auto* slot = apvts.getParameter ("chainSlot" + juce::String (i + 1));
            slot->setValueNotifyingHost (slot->getDefaultValue());
        }
    }

    // Time reversing by the beat.
    {
        auto* reverse = processor.getValueTreeState().getParameter ("timeReverse");
        reverse->setValueNotifyingHost (reverse->convertTo0to1 (1.0f));
        e.selectModule (1);
        save (e, "time-reverse", 1.0f);
        reverse->setValueNotifyingHost (0.0f);
    }

    // Space with its pre-delay synced and a reverse swell by the bar.
    processor.getValueTreeState().getParameter ("spacePreDelaySync")->setValueNotifyingHost (1.0f);
    processor.getValueTreeState().getParameter ("spaceSwell")->setValueNotifyingHost (1.0f);
    e.selectModule (4);
    save (e, "space-sync", 1.0f);
    processor.getValueTreeState().getParameter ("spacePreDelaySync")->setValueNotifyingHost (0.0f);

    e.selectModule (0);
    e.openSettings();
    save (e, "settings", 1.0f);
    e.getSettingsPanel()->close();

    e.openAbout();
    save (e, "about", 1.0f);

    e.getToast().show ("That preset couldn't be loaded. Your sound wasn't changed.", true);
    e.openSaveForm (true);
    save (e, "saveform", 1.0f);

    processor.editorBeingDeleted (editor.get());
}

TEST_CASE ("Editor snapshot with the visualiser playing", "[.][editorshot]")
{
    constexpr double rate = 48000.0;
    ThunderProcessor processor;
    processor.setSettingsFile (
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editorshot-settings.xml"));
    processor.prepareToPlay (rate, 512);
    test::TestPlayHead head;
    head.bpm = 110.0;
    processor.setPlayHead (&head);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);
    e.selectModule (2);

    // Grains spread in pitch and pan, so the sparks spread out.
    auto& apvts = processor.getValueTreeState();
    for (const auto& [id, value] : {std::pair<const char*, float>{"grainPitchSpread", 7.0f},
                                    {"grainPanSpread", 80.0f},
                                    {"grainDensity", 40.0f},
                                    {"grainPosSpread", 60.0f}})
    {
        auto* p = apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (value));
    }

    // As the frame timer would: a frame after every block (~10.7 ms here).
    const auto frame = [&e] { e.updateVisuals (true, 512.0 / rate); };
    e.updateVisuals (true, 0.0);
    test::playMelody (processor, head, 7.0, rate, 512, frame);
    save (e, "visualiser-wave", 1.0f);
    save (e, "visualiser-wave-200", 2.0f);

    e.showSpectrum();
    e.updateVisuals (true, 0.0);
    test::playMelody (processor, head, 1.0, rate, 512, frame);
    save (e, "visualiser-spectrum", 1.0f);

    e.selectModule (5);
    test::playMelody (processor, head, 0.5, rate, 512, frame);
    save (e, "visualiser-tone", 1.0f);

    // With the mid band boosting.
    for (const auto& [id, value] : {std::pair<const char*, float>{"toneMidFreq", 2500.0f}, {"toneMidGain", 6.0f}})
    {
        auto* p = apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (value));
    }
    test::playMelody (processor, head, 0.5, rate, 512, frame);
    save (e, "visualiser-tone-mid", 1.0f);

    processor.setPlayHead (nullptr);
    processor.editorBeingDeleted (editor.get());
}

TEST_CASE ("Editor snapshot of the module panels' live displays", "[.][editorshot]")
{
    constexpr double rate = 48000.0;
    ThunderProcessor processor;
    processor.setSettingsFile (
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editorshot-settings.xml"));
    processor.prepareToPlay (rate, 512);
    test::TestPlayHead head;
    processor.setPlayHead (&head);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);

    // Every module with a display on, and moving.
    auto& apvts = processor.getValueTreeState();
    for (const auto& [id, value] : {std::pair<const char*, float>{"grainPitchSpread", 7.0f},
                                    {"grainPosSpread", 60.0f},
                                    {"staticOn", 1.0f},
                                    {"staticAmount", 80.0f},
                                    {"staticRate", 3.0f},
                                    {"shapeOn", 1.0f},
                                    {"shapeDepth", 80.0f},
                                    {"duckOn", 1.0f},
                                    {"duckAmount", 60.0f},
                                    {"widthAmount", 140.0f}})
    {
        auto* p = apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (value));
    }

    const auto frame = [&e] { e.updateVisuals (true, 512.0 / rate); };
    for (const auto& [index, name] : {std::pair<int, const char*>{2, "grains"},
                                      {3, "static"},
                                      {4, "space"},
                                      {6, "width"},
                                      {7, "shape"},
                                      {8, "duck"}})
    {
        e.selectModule (index);
        e.updateVisuals (true, 0.0);
        test::playMelody (processor, head, 2.3, rate, 512, frame);
        save (e, juce::String ("display-") + name, 1.0f);
    }

    // Pitch with both voices, and with the second off.
    e.selectModule (0);
    save (e, "pitch-b-off", 1.0f);
    apvts.getParameter ("pitchBOn")->setValueNotifyingHost (1.0f);
    save (e, "pitch-b", 1.0f);
    for (const auto* id : {"pitchMode", "pitchBMode"})
        apvts.getParameter (id)->setValueNotifyingHost (apvts.getParameter (id)->convertTo0to1 (2.0f));
    save (e, "pitch-b-semitone", 1.0f);
    for (const auto* id : {"pitchMode", "pitchBMode", "pitchBOn"})
        apvts.getParameter (id)->setValueNotifyingHost (apvts.getParameter (id)->getDefaultValue());

    // A drawn shape, with the pointer on one of its points.
    e.selectModule (7);
    processor.setShapeCurve (params::ShapeCurve::from (params::ShapeType::Swell));
    apvts.getParameter ("shapeCustom")->setValueNotifyingHost (1.0f);
    e.updateVisuals (true, 0.0);
    auto& drawing = dynamic_cast<ui::ShapePanel&> (e.getModulePanel (7)).getDrawing();
    drawing.press ({120.0f, 60.0f}, true);
    drawing.dragTo ({140.0f, 70.0f}, true);
    drawing.release();
    drawing.press ({300.0f, 160.0f}, true);
    test::playMelody (processor, head, 2.3, rate, 512, frame);
    save (e, "display-shape-custom", 1.0f);
    save (e, "display-shape-custom-200", 2.0f);
    drawing.release();
    e.selectModule (8);

    auto* duckMode = apvts.getParameter ("duckMode");
    duckMode->setValueNotifyingHost (1.0f);
    test::playMelody (processor, head, 2.3, rate, 512, frame);
    save (e, "display-duck-spectral", 1.0f);

    processor.setPlayHead (nullptr);
    processor.editorBeingDeleted (editor.get());
}

TEST_CASE ("Editor snapshot of lightning", "[.][editorshot]")
{
    constexpr double rate = 48000.0;
    ThunderProcessor processor;
    processor.setSettingsFile (
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editorshot-settings.xml"));
    processor.prepareToPlay (rate, 512);
    test::TestPlayHead head;
    processor.setPlayHead (&head);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);
    auto& lightning = e.getVisualiser().getLightning();

    // Play until a few bolts have struck, saving the moment just after each
    // of the first three strikes (full brightness).
    int saved = 0;
    auto seen = lightning.getStrikeCount();
    const auto frame = [&]
    {
        e.updateVisuals (true, 512.0 / rate);
        if (lightning.getStrikeCount() != seen && saved < 3)
        {
            seen = lightning.getStrikeCount();
            if (seen > 2)
                save (e, "lightning-" + juce::String (++saved), 1.0f);
        }
    };
    e.updateVisuals (true, 0.0);
    test::playMelody (processor, head, 6.0, rate, 512, frame);
    std::cout << "strikes: " << lightning.getStrikeCount() << "\n";

    processor.setPlayHead (nullptr);
    processor.editorBeingDeleted (editor.get());
}

TEST_CASE ("Editor snapshot of the source and key detection", "[.][editorshot]")
{
    constexpr double rate = 48000.0;
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory);
    ThunderProcessor processor;
    processor.setSettingsFile (temp.getChildFile ("Thunder-editorshot-settings.xml"));
    processor.prepareToPlay (rate, 512);
    test::TestPlayHead head;
    processor.setPlayHead (&head);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);

    // Live detection of the test melody, with the waveform playing.
    test::playMelody (processor, head, 8.0, rate, 512, [&] { e.updateVisuals (true, 512.0 / rate); });
    juce::Thread::sleep (300);
    e.refreshSource();
    save (e, "key-live", 1.0f);

    // Dragging files over the window.
    e.fileDragEnter ({temp.getChildFile ("loop.wav").getFullPathName()}, 10, 10);
    save (e, "drop-supported", 1.0f);
    e.fileDragEnter ({temp.getChildFile ("notes.pdf").getFullPathName()}, 10, 10);
    save (e, "drop-unsupported", 1.0f);
    e.fileDragExit ({});

    // A dropped source: 4 bars of the melody, written as a file.
    const auto file = temp.getChildFile ("Thunder-editorshot-melody.wav");
    {
        juce::AudioBuffer<float> audio (2, static_cast<int> (8.0 * rate));
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const auto v = test::melodyAt (i * 2.0 / rate, 120.0);
            audio.setSample (0, i, v);
            audio.setSample (1, i, v);
        }
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    e.filesDropped ({file.getFullPathName()}, 10, 10);
    e.refreshSource();
    save (e, "source-loading", 1.0f);
    for (int i = 0; i < 300 && processor.getAnalysisWorker().getSourceStatus().phase !=
                                   analysis::AnalysisWorker::SourcePhase::Ready;
         ++i)
        juce::Thread::sleep (10);
    test::playMelody (processor, head, 2.0, rate, 512, [&] { e.updateVisuals (true, 512.0 / rate); });
    e.refreshSource();
    save (e, "source", 1.0f);
    save (e, "source-200", 2.0f);

    // A project whose source file has gone.
    e.getVisualiser().getSourceStrip().onRemove();
    source::SourceRef missing;
    missing.path = temp.getChildFile ("Thunder-editorshot-gone.wav").getFullPathName();
    processor.getAnalysisWorker().restore (missing);
    for (int i = 0; i < 300 && processor.getAnalysisWorker().getSourceStatus().phase !=
                                   analysis::AnalysisWorker::SourcePhase::Failed;
         ++i)
        juce::Thread::sleep (10);
    e.refreshSource();
    save (e, "source-missing", 1.0f);

    // The capture bar with Input and Loop.
    auto session = processor.getSessionState();
    session.captureSource = state::CaptureSource::Layer;
    processor.setSessionState (session);
    e.getCaptureWidget().chooseLengthMenuItem (ui::CaptureWidget::kMenuLoop);
    save (e, "capture-loop", 1.0f);

    file.deleteFile();
    processor.setPlayHead (nullptr);
    processor.editorBeingDeleted (editor.get());
}

TEST_CASE ("Editor snapshot of the preset browser and Morph", "[.][editorshot]")
{
    const auto temp =
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editorshot-library");
    temp.deleteRecursively();
    const auto library = temp.getChildFile ("Presets");

    // A small library: two banks, tags and descriptions.
    const auto add = [] (const juce::File& folder, const char* name, const char* category, const char* tags,
                         const char* author, const char* description)
    {
        presets::Preset p;
        p.meta = {name, author, category, tags, description};
        p.values[params::toIndex (params::ParamId::grainAmount)] = 70.0f;
        presets::writePresetFile (folder.getChildFile (juce::String (name) + presets::kFileExtension), p, "0.9.0");
    };
    add (library, "Late Haze", "Atmos", "dark,trap,wide", "Mira", "Slow grains under a cloud reverb.");
    add (library.getChildFile ("Trap"), "Night Bounce", "Rhythmic", "trap,bounce", "Mira", "");
    add (library.getChildFile ("Lo-Fi"), "Tape Dust", "Lo-Fi", "warm", "Abe", "Halftime and a dark tone.");

    ThunderProcessor processor;
    processor.setSettingsFile (temp.getChildFile ("settings.xml"));
    processor.getPresetManager().setUserFolder (library);
    processor.getPresetManager().rescanNow();
    processor.getPresetManager().setFavourite (presets::factoryKey ("Night Static"), true);
    processor.getPresetManager().loadProgram (7);
    processor.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);

    e.openPresetBrowser();
    processor.getPresetManager().waitForScan();
    e.getPresetBrowser()->refreshList();
    save (e, "browser", 1.0f);

    e.getPresetBrowser()->setCategory ("Atmos");
    e.getPresetBrowser()->highlightRow (e.getPresetBrowser()->getNumRows() - 1);
    e.getPresetBrowser()->startRename();
    save (e, "browser-rename", 1.0f);
    e.getPresetBrowser()->cancelPrompt();
    e.getPresetBrowser()->setCategory ({});
    e.getPresetBrowser()->close();
    e.getPresetBrowser()->setVisible (false);

    // Morph: no B, then B from a preset at 40%, with the Grains panel's rings.
    e.selectModule (2);
    e.updateMorph();
    save (e, "morph-none", 1.0f);
    e.setSoundBFromPreset (*processor.getPresetManager().findEntry (presets::factoryKey ("Glass Choir")));
    e.getTopBar().getMorph().getSlider().setValue (40.0, juce::sendNotificationSync);
    e.updateMorph();
    save (e, "morph", 1.0f);
    save (e, "morph-200", 2.0f);

    e.openSaveForm (false);
    save (e, "saveform-banks", 1.0f);

    processor.editorBeingDeleted (editor.get());
    temp.deleteRecursively();
}

TEST_CASE ("Editor snapshot of PERFORM and the capture tray", "[.][editorshot]")
{
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editorshot-perform");
    temp.deleteRecursively();
    temp.createDirectory();

    ThunderProcessor processor;
    processor.setSettingsFile (temp.getChildFile ("settings.xml"));
    processor.prepareToPlay (48000.0, 512);

    // Three captures in the tray.
    const char* names[] = {"Thunder_Night-Static_A-min_140bpm_4bars_20261126-101500.wav",
                           "Thunder_Night-Static_A-min_140bpm_8bars_20261126-101830.wav",
                           "Thunder_Input_A-min_140bpm_2bars_20261126-102210.wav"};
    const int bars[] = {4, 8, 2};
    const state::CaptureSource sources[] = {state::CaptureSource::Layer, state::CaptureSource::FullMix,
                                            state::CaptureSource::Input};
    for (int i = 0; i < 3; ++i)
    {
        const auto file = temp.getChildFile (names[i]);
        file.replaceWithText ("x");
        capture::CaptureStart start;
        start.bars = bars[i];
        start.source = sources[i];
        start.tail = i == 1;
        processor.getCaptureWriter().onCaptureFinished (file, start);
    }

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);
    e.selectModule (2);

    // Storm at 62%, Variation 20%, FREEZE held, 4 bars.
    auto& apvts = processor.getValueTreeState();
    auto set = [&] (params::ParamId id, float v)
    {
        auto& p = ui::parameter (apvts, id);
        p.setValueNotifyingHost (p.convertTo0to1 (v));
    };
    set (params::ParamId::stormAmount, 62.0f);
    set (params::ParamId::variationAmount, 20.0f);
    e.getPerformPanel().getFreeze().press();

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 20; ++i)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
    }
    e.getCaptureWidget().refreshTray();
    e.updateMorph();
    e.getPerformPanel().refresh();
    save (e, "perform", 1.0f);

    // A rise under way.
    e.getPerformPanel().getFreeze().release();
    e.getPerformPanel().getRise().rise();
    for (int i = 0; i < 120; ++i)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
    }
    e.updateMorph();
    e.getPerformPanel().refresh();
    save (e, "perform-rise", 1.0f);
    save (e, "perform-200", 2.0f);

    e.openCaptureTray();
    save (e, "tray", 1.0f);

    processor.editorBeingDeleted (editor.get());
    temp.deleteRecursively();
}

TEST_CASE ("Editor snapshot of the Generate panel", "[.][editorshot]")
{
    constexpr double rate = 48000.0;
    const auto temp =
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Thunder-editorshot-generate");
    temp.deleteRecursively();
    temp.createDirectory();

    ThunderProcessor processor;
    processor.setSettingsFile (temp.getChildFile ("settings.xml"));
    test::chooseMotion (temp.getChildFile ("settings.xml"));
    processor.prepareToPlay (rate, 512);
    test::TestPlayHead head;
    processor.setPlayHead (&head);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    auto& e = dynamic_cast<ThunderEditor&> (*editor);

    e.openGeneratePanel();
    auto& panel = *e.getGeneratePanel();
    e.updateGeneration (true, 0.12);
    save (e, "generate-sliding", 1.0f);
    e.updateGeneration (true, 1.0);
    save (e, "generate-no-source", 1.0f);

    const auto file = temp.getChildFile ("Night melody.wav");
    {
        juce::AudioBuffer<float> audio (2, static_cast<int> (8.0 * rate));
        for (int i = 0; i < audio.getNumSamples(); ++i)
            for (int ch = 0; ch < 2; ++ch)
                audio.setSample (ch, i, test::melodyAt (i * 2.0 / rate, 120.0));
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    e.filesDropped ({file.getFullPathName()}, 10, 10);
    for (int i = 0; i < 1000 && processor.getAnalysisWorker().getSourceStatus().buffer == nullptr; ++i)
        juce::Thread::sleep (10);
    e.refreshSource();
    processor.getWorkbench().setSeed (48213);
    e.updateGeneration (true, 0.016);
    save (e, "generate-ready", 1.0f);

    panel.generate();
    for (int i = 0; i < 1000 && panel.getCard (0).getShown().candidate == nullptr; ++i)
    {
        juce::Thread::sleep (5);
        e.updateGeneration (true, 0.005);
    }
    save (e, "generate-rendering", 1.0f);
    for (int i = 0; i < 2000 && processor.getWorkbench().getStatus().phase != generation::Workbench::Phase::Ready; ++i)
        juce::Thread::sleep (10);
    panel.getLock (params::Group::Space).triggerClick();
    processor.getWorkbench().setLocked (params::Group::Space, true);
    e.updateGeneration (true, 0.016);
    save (e, "generate-set", 1.0f);

    panel.play (1);
    test::playMelody (processor, head, 3.0, rate, 512,
                      [&]
                      {
                          e.updateVisuals (true, 512.0 / rate);
                          e.updateGeneration (true, 512.0 / rate);
                      });
    save (e, "generate-playing", 1.0f);
    save (e, "generate-playing-200", 2.0f);
    save (e, "generate-playing-75", 0.75f);
    panel.apply (1);
    save (e, "generate-applied", 1.0f);
    panel.close();
    e.updateGeneration (true, 1.0);
    e.selectModule (4);
    save (e, "generate-module-locked", 1.0f);

    processor.setPlayHead (nullptr);
    processor.editorBeingDeleted (editor.get());
    editor.reset();
    temp.deleteRecursively();
}
