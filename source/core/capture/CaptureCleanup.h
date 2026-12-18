#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>

namespace thunder::capture
{

// Cleanup of old captures (PRD FR-CAPT-010). Off unless the user chooses a
// period in Settings; then captures older than it are moved to the Recycle Bin
// (Trash), or deleted where there is none.
//
// Only Thunder's own finished captures go, and leftovers of ones that never
// finished: files named as Thunder names them
// (Thunder_…_<yyyyMMdd-HHmmss>[_N].wav, or that with .partial), directly in
// the captures folder, last changed longer ago than the period. Nothing else in
// the folder, and nothing in folders inside it, is touched.

// The periods Settings offers, in days; 0 is off.
inline constexpr int kCleanupPeriods[] = {0, 7, 30, 90};

// Whether `days` is one of kCleanupPeriods.
constexpr bool isCleanupPeriod (int days) noexcept
{
    for (const auto period : kCleanupPeriods)
        if (period == days)
            return true;
    return false;
}

// Whether `fileName` (no folder) is a name Thunder gives a capture or its
// unfinished `.partial`.
bool isCaptureFileName (const juce::String& fileName);

// [BG] Moves the captures in `folder` last changed before `now` − `days` to
// the trash (or, where that fails or `useTrash` is false, deletes them). Does
// nothing when `days` is 0. Stops early when `shouldStop` says so. Returns how
// many went.
int removeOldCaptures (const juce::File& folder, int days, juce::Time now, bool useTrash = true,
                       const std::function<bool()>& shouldStop = {});

// One cleanup at a time, on a thread of its own, at most once an hour in a
// process unless asked again (a new period, a new folder). The owner stops it
// when it goes.
class CaptureCleaner final : private juce::Thread
{
public:
    CaptureCleaner();
    ~CaptureCleaner() override;

    // [MSG] Starts a cleanup of `folder` for `days` unless one ran in this
    // process within the last hour (or `force`). Does nothing when `days` is 0
    // or one is running.
    void start (const juce::File& folder, int days, bool force);

    // [MSG] Waits for a running cleanup to finish (tests).
    void waitForIt();

    // How many captures the last cleanup removed.
    int lastRemoved() const noexcept { return removed.load(); }

    // Tests delete instead of filling the Recycle Bin.
    void setUseTrash (bool shouldUseTrash) noexcept { useTrash = shouldUseTrash; }

private:
    void run() override;

    juce::File folder;
    int days = 0;
    bool useTrash = true;
    std::atomic<int> removed{0};
};

} // namespace thunder::capture
