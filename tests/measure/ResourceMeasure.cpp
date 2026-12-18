// Load time and memory per instance (hidden: run with "[resourcemeasure]").
//
// Times what a host does when it adds Thunder to a track: create the plugin,
// prepare it (48 kHz, 256 samples) and open the editor, painted once. Memory
// is the process's private memory before and after, so the second instance
// shows the cost of one more Thunder without the one-off costs (fonts, the
// factory preset list) that the first one also carries. Windows only for the
// memory figures; the times are printed everywhere.
//
// A second measure makes sets of layers from a short and a long melody: how
// long a set takes and how much memory it holds while it renders and after.

#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "support/LayerRender.h"
#include "support/TestHost.h"
#include "support/TestSettings.h"

#include "core/capture/CaptureNaming.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <iostream>
#include <memory>
#include <vector>

#if JUCE_WINDOWS
// windows.h first: psapi.h needs its types.
// clang-format off
#include <windows.h>
#include <psapi.h>
// clang-format on
#pragma comment(lib, "psapi.lib")
#endif

using namespace thunder;

namespace
{
double privateMegabytes()
{
#if JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof (counters);
    if (GetProcessMemoryInfo (GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&counters),
                              sizeof (counters)))
        return static_cast<double> (counters.PrivateUsage) / (1024.0 * 1024.0);
#endif
    return 0.0;
}

struct Instance
{
    std::unique_ptr<ThunderProcessor> processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
};
} // namespace

TEST_CASE ("Load time and memory per instance", "[.][measure][resourcemeasure]")
{
    std::vector<Instance> instances;
    for (int n = 1; n <= 3; ++n)
    {
        const auto before = privateMegabytes();
        const auto start = juce::Time::getMillisecondCounterHiRes();

        Instance instance;
        instance.processor = std::make_unique<ThunderProcessor>();
        const auto created = juce::Time::getMillisecondCounterHiRes();
        instance.processor->prepareToPlay (48000.0, 256);
        const auto prepared = juce::Time::getMillisecondCounterHiRes();
        const auto afterPrepare = privateMegabytes();

        instance.editor.reset (instance.processor->createEditorAndMakeActive());
        {
            juce::Image image (juce::Image::ARGB, instance.editor->getWidth(), instance.editor->getHeight(), true);
            juce::Graphics g (image);
            instance.editor->paintEntireComponent (g, true);
        }
        const auto opened = juce::Time::getMillisecondCounterHiRes();
        const auto afterEditor = privateMegabytes();

        std::cout << "Instance " << n << ": create " << juce::String (created - start, 1) << " ms, prepare "
                  << juce::String (prepared - created, 1) << " ms, editor open + first paint "
                  << juce::String (opened - prepared, 1) << " ms, total " << juce::String (opened - start, 1) << " ms\n"
                  << "  memory: plugin " << juce::String (afterPrepare - before, 1) << " MB, editor "
                  << juce::String (afterEditor - afterPrepare, 1) << " MB, total "
                  << juce::String (afterEditor - before, 1) << " MB\n";
        instances.push_back (std::move (instance));
    }

    for (auto& instance : instances)
    {
        instance.processor->editorBeingDeleted (instance.editor.get());
        instance.editor.reset();
    }
}

TEST_CASE ("Time and memory to make layers", "[.][measure][resourcemeasure]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ThunderResourceMeasure-" + juce::Uuid().toString());
    folder.createDirectory();
    constexpr double rate = 48000.0;

    for (const auto quality : {params::Quality::Eco, params::Quality::Standard})
    {
        for (const int bars : {4, 16})
        {
            // Whole bars at 120 BPM, the tempo a file follows without a DAW.
            const auto file = folder.getChildFile ("Tune" + juce::String (bars) + ".wav");
            {
                std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
                auto writer = capture::createWavWriter (stream, rate, capture::CaptureFormat::Float32);
                REQUIRE (writer != nullptr);
                const auto audio =
                    test::asStereo (test::playTune ({{60, 63, 67, 70, 72, 67}, 0.25, 0.002, 0.2, 5}, rate, 2.0 * bars));
                REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
            }

            const auto settingsFile = folder.getChildFile ("settings.xml");
            const auto before = privateMegabytes();
            {
                ThunderProcessor processor;
                processor.setSettingsFile (settingsFile);
                test::chooseMotion (settingsFile);
                processor.getPresetManager().setUserFolder (folder.getChildFile ("Presets"));
                processor.setQuality (quality);
                processor.prepareToPlay (rate, 256);
                processor.loadSourceFile (file);

                const auto wait = [] (const std::function<bool()>& done, double& peak)
                {
                    for (int i = 0; i < 60000 && !done(); ++i)
                    {
                        peak = (std::max) (peak, privateMegabytes());
                        juce::Thread::sleep (2);
                    }
                    return done();
                };

                double peak = 0.0;
                REQUIRE (wait (
                    [&]
                    {
                        return processor.getAnalysisWorker().getSourceStatus().phase ==
                               analysis::AnalysisWorker::SourcePhase::Ready;
                    },
                    peak));
                const auto loaded = privateMegabytes();

                const auto start = juce::Time::getMillisecondCounterHiRes();
                processor.generateCandidates();
                REQUIRE (wait (
                    [&] { return processor.getWorkbench().getStatus().phase == generation::Workbench::Phase::Ready; },
                    peak));
                const auto first = juce::Time::getMillisecondCounterHiRes() - start;
                const auto afterFirst = privateMegabytes();

                // Re-roll four more times: older sets' audio is forgotten past the history's limit.
                for (int roll = 0; roll < 4; ++roll)
                {
                    processor.generateCandidates();
                    REQUIRE (wait (
                        [&]
                        { return processor.getWorkbench().getStatus().phase == generation::Workbench::Phase::Ready; },
                        peak));
                }
                const auto afterFive = privateMegabytes();

                std::cout << (quality == params::Quality::Eco ? "Eco" : "Standard") << ", " << bars << " bars ("
                          << 2 * bars << " s): a set of four in " << juce::String (first / 1000.0, 2)
                          << " s; memory with the source " << juce::String (loaded - before, 1) << " MB, after one set "
                          << juce::String (afterFirst - before, 1) << " MB, after five "
                          << juce::String (afterFive - before, 1) << " MB, peak " << juce::String (peak - before, 1)
                          << " MB\n";
            }
        }
    }
    folder.deleteRecursively();
}
