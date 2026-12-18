#include "CaptureCleanup.h"

#include <functional>

namespace thunder::capture
{

namespace
{
// When a cleanup last started in this process (any instance), in ms.
std::atomic<juce::int64> lastStart{0};
constexpr juce::int64 kMinGapMs = 60 * 60 * 1000;

bool isDigits (const juce::String& s, int count)
{
    return s.length() == count && s.containsOnly ("0123456789");
}
} // namespace

bool isCaptureFileName (const juce::String& fileName)
{
    auto name = fileName;
    if (name.endsWithIgnoreCase (".partial"))
        name = name.dropLastCharacters (8);
    if (!name.startsWith ("Thunder_") || !name.endsWithIgnoreCase (".wav"))
        return false;
    name = name.dropLastCharacters (4);

    // A "_2", "_3"… after the time, for names that were taken.
    auto parts = juce::StringArray::fromTokens (name, "_", "");
    if (parts.size() >= 2 && parts[parts.size() - 1].containsOnly ("0123456789") &&
        parts[parts.size() - 1].length() <= 4 && !parts[parts.size() - 1].isEmpty())
        parts.remove (parts.size() - 1);

    // The time: yyyyMMdd-HHmmss.
    if (parts.size() < 3)
        return false;
    const auto time = parts[parts.size() - 1];
    return time.length() == 15 && time[8] == '-' && isDigits (time.substring (0, 8), 8) &&
           isDigits (time.substring (9), 6);
}

int removeOldCaptures (const juce::File& folder, int days, juce::Time now, bool useTrash,
                       const std::function<bool()>& shouldStop)
{
    if (days <= 0 || !folder.isDirectory())
        return 0;

    const auto before = now - juce::RelativeTime::days (days);
    int count = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFiles))
    {
        if (shouldStop && shouldStop())
            break;

        const auto& file = entry.getFile();
        if (!isCaptureFileName (file.getFileName()) || file.getLastModificationTime() >= before)
            continue;
        if ((useTrash && file.moveToTrash()) || file.deleteFile())
            ++count;
    }
    return count;
}

CaptureCleaner::CaptureCleaner()
    : juce::Thread ("Thunder capture cleanup")
{
}

// Normal priority and no timeout, as every Thunder thread (PRD DEC-067): it
// checks for the stop between files, so this returns quickly.
CaptureCleaner::~CaptureCleaner()
{
    stopThread (-1);
}

void CaptureCleaner::start (const juce::File& newFolder, int newDays, bool force)
{
    if (newDays <= 0 || isThreadRunning())
        return;

    const auto now = juce::Time::currentTimeMillis();
    auto last = lastStart.load();
    do
    {
        if (!force && last != 0 && now - last < kMinGapMs)
            return;
    } while (!lastStart.compare_exchange_weak (last, now));

    folder = newFolder;
    days = newDays;
    startThread (juce::Thread::Priority::normal);
}

void CaptureCleaner::waitForIt()
{
    while (isThreadRunning())
        juce::Thread::sleep (2);
}

void CaptureCleaner::run()
{
    removed = removeOldCaptures (folder, days, juce::Time::getCurrentTime(), useTrash,
                                 [this] { return threadShouldExit(); });
}

} // namespace thunder::capture
