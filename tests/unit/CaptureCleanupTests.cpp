// Cleanup of old captures (PRD FR-CAPT-010): off unless chosen, and then only
// Thunder's own captures older than the chosen period.

#include "support/TestSettings.h"

#include "core/capture/CaptureCleanup.h"
#include "core/capture/CaptureNaming.h"
#include "core/state/UserSettings.h"
#include "plugin/ThunderEditor.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/ui/overlays/SettingsPanel.h"

#include <catch2/catch_test_macros.hpp>

using namespace thunder;
using namespace thunder::capture;

namespace
{
struct TempFolder
{
    juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ThunderCleanupTests-" + juce::Uuid().toString());

    TempFolder() { folder.createDirectory(); }
    ~TempFolder() { folder.deleteRecursively(); }
};

// A file `days` old (by its last change).
juce::File makeFile (const juce::File& folder, const juce::String& name, int days)
{
    const auto file = folder.getChildFile (name);
    file.getParentDirectory().createDirectory();
    file.replaceWithText ("RIFF");
    file.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (days));
    return file;
}

const juce::String kOld = "Thunder_Night-Static_A-min_140bpm_4bars_20261101-143005.wav";
const juce::String kRecent = "Thunder_A-min_92.5bpm_8bars_20261216-090000.wav";
} // namespace

TEST_CASE ("Only the names Thunder gives captures count as captures", "[unit][capture][cleanup]")
{
    CHECK (isCaptureFileName (kOld));
    CHECK (isCaptureFileName (kRecent));
    CHECK (isCaptureFileName ("Thunder_A-min_140bpm_4bars_20261101-143005_2.wav")); // a taken name
    CHECK (isCaptureFileName ("Thunder_A-min_140bpm_4bars_20261101-143005.wav.partial"));
    CHECK (isCaptureFileName ("Thunder_A-min_140bpm_4bars_20261101-143005.WAV"));

    // As Thunder names them today.
    CaptureStart start;
    start.bpm = 128.0;
    start.bars = 4;
    const auto name = buildCaptureName (start, "Dust & Glass", juce::Time (2026, 10, 3, 4, 5, 6));
    CHECK (isCaptureFileName (name + ".wav"));
    CHECK (isCaptureFileName (buildCaptureName (start, {}, juce::Time::getCurrentTime()) + ".wav"));

    for (const auto* other : {"Thunder_mix.wav", "MyBeat_A-min_140bpm_4bars_20261101-143005.wav",
                              "thunder_A-min_140bpm_4bars_20261101-143005.wav",
                              "Thunder_A-min_140bpm_4bars_20261101-1430.wav",
                              "Thunder_A-min_140bpm_4bars_2026110a-143005.wav",
                              "Thunder_A-min_140bpm_4bars_20261101-143005.mp3",
                              "Thunder_A-min_140bpm_4bars_20261101-143005.wav.bak", "Thunder_20261101-143005.wav",
                              "Thunder_A-min_140bpm_4bars_20261101-143005_final.wav"})
    {
        INFO (other);
        CHECK_FALSE (isCaptureFileName (other));
    }
}

TEST_CASE ("Cleanup removes only Thunder's captures older than the period", "[unit][capture][cleanup]")
{
    TempFolder temp;
    const auto& folder = temp.folder;
    const auto old = makeFile (folder, kOld, 40);
    const auto oldPartial = makeFile (folder, "Thunder_C-maj_120bpm_2bars_20261101-120000.wav.partial", 40);
    const auto recent = makeFile (folder, kRecent, 2);
    const auto mine = makeFile (folder, "My vocal take.wav", 400);
    const auto nested = makeFile (folder.getChildFile ("Keep"), kOld, 400);
    const auto now = juce::Time::getCurrentTime();

    // Off, or a period longer than their age: nothing goes.
    CHECK (removeOldCaptures (folder, 0, now, false) == 0);
    CHECK (removeOldCaptures (folder, 90, now, false) == 0);
    CHECK (old.existsAsFile());

    // 30 days: the old capture and the old leftover.
    CHECK (removeOldCaptures (folder, 30, now, false) == 2);
    CHECK_FALSE (old.exists());
    CHECK_FALSE (oldPartial.exists());
    CHECK (recent.existsAsFile());
    CHECK (mine.existsAsFile());
    CHECK (nested.existsAsFile());

    // A folder that isn't there is fine.
    CHECK (removeOldCaptures (folder.getChildFile ("Missing"), 7, now, false) == 0);

    // It stops when asked.
    makeFile (folder, kOld, 40);
    CHECK (removeOldCaptures (folder, 7, now, false, [] { return true; }) == 0);
}

TEST_CASE ("The cleanup period is a user setting, off unless chosen", "[unit][capture][cleanup][state]")
{
    TempFolder temp;
    const auto file = temp.folder.getChildFile ("settings.xml");
    CHECK (state::UserSettings::load (file).deleteCapturesAfterDays == 0);

    for (const auto days : kCleanupPeriods)
    {
        state::UserSettings settings;
        settings.deleteCapturesAfterDays = days;
        REQUIRE (settings.save (file));
        CHECK (state::UserSettings::load (file).deleteCapturesAfterDays == days);
    }

    // Anything Settings doesn't offer reads as off.
    for (const auto* damaged : {"5", "-30", "365", "thirty"})
    {
        INFO (damaged);
        REQUIRE (file.replaceWithText (juce::String ("<PROPERTIES><VALUE name=\"deleteCapturesAfterDays\" val=\"") +
                                       damaged + "\"/></PROPERTIES>"));
        CHECK (state::UserSettings::load (file).deleteCapturesAfterDays == 0);
    }
}

TEST_CASE ("Choosing a period in Settings cleans up at once; opening the editor does when it is on",
           "[unit][capture][cleanup][ui]")
{
    TempFolder temp;
    const auto settingsFile = temp.folder.getChildFile ("settings.xml");
    const auto captures = temp.folder.getChildFile ("Captures");
    test::chooseMotion (settingsFile);
    {
        auto settings = state::UserSettings::load (settingsFile);
        settings.capturesFolder = captures;
        REQUIRE (settings.save (settingsFile));
    }

    ThunderProcessor processor;
    processor.setSettingsFile (settingsFile);
    processor.getCaptureCleaner().setUseTrash (false);
    processor.prepareToPlay (48000.0, 512);

    // Off: opening the editor leaves even a year-old capture.
    const auto ancient = makeFile (captures, kOld, 365);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditorAndMakeActive());
    processor.getCaptureCleaner().waitForIt();
    CHECK (ancient.existsAsFile());

    // Chosen in Settings: saved, shown, and done straight away.
    auto& e = dynamic_cast<ThunderEditor&> (*editor);
    e.openSettings();
    auto* panel = e.getSettingsPanel();
    REQUIRE (panel != nullptr);
    CHECK (panel->getCleanupBox().getText() == "Never");
    const auto recent = makeFile (captures, kRecent, 10);
    panel->getCleanupBox().setSelectedId (30 + 1, juce::sendNotificationSync);
    processor.getCaptureCleaner().waitForIt();
    CHECK (state::UserSettings::load (settingsFile).deleteCapturesAfterDays == 30);
    CHECK (panel->getCleanupBox().getText() == "After 30 days");
    CHECK_FALSE (ancient.exists());
    CHECK (recent.existsAsFile());
    CHECK (processor.getCaptureCleaner().lastRemoved() == 1);

    // A shorter period, chosen again, goes at once too.
    panel->setDeleteCapturesAfterDays (7);
    processor.getCaptureCleaner().waitForIt();
    CHECK_FALSE (recent.exists());
    processor.editorBeingDeleted (editor.get());
    editor.reset();

    // Back to Never: nothing more goes.
    const auto another = makeFile (captures, kOld, 365);
    {
        auto settings = state::UserSettings::load (settingsFile);
        settings.deleteCapturesAfterDays = 0;
        REQUIRE (settings.save (settingsFile));
    }
    processor.cleanUpOldCaptures (true);
    processor.getCaptureCleaner().waitForIt();
    CHECK (another.existsAsFile());
}
