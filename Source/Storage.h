#pragma once
#include <JuceHeader.h>
#include <atomic>

// VoxDeck's disk footprint, kept small and bounded.
//  - What it uses, per category (Recordings, Clips, Play Area renders, pad recordings, plugin-state blobs, crash dumps,
//    logs / backups, temp), measured on a background thread for Settings > Storage.
//  - Clean-up never hard-deletes: what the user ticks goes to the Recycle Bin. User recordings are never touched
//    automatically, except by the OFF-by-default "keep Recordings under X GB", which skips starred takes.
//  - Housekeeping caps: newest 5 crash dumps, newest 10 session.before-*.xml, logs rotated at 5 MB (3 kept),
//    VoxDeck's temp scratch cleared on exit (the reversed-clip cache only loses entries unused for 30 days).
//  - Runaway recording protection: maximum take length, auto-stop after a stretch of digital silence, a warning under
//    5 GB free and a clean stop (the file finalised) under 1 GB.
namespace Storage
{
    enum Category { Recordings = 0, Clips, PlayAreaRenders, PadRecordings, Blobs, CrashDumps, LogsBackups, Temp, NumCategories };
    juce::String name (Category);
    bool isUserAudio (Category c);   // the first four: only ever moved to the Recycle Bin by the user's own choice

    inline constexpr juce::int64 kWarnBelow = (juce::int64) 5 << 30;   // 5 GB
    inline constexpr juce::int64 kStopBelow = (juce::int64) 1 << 30;   // 1 GB
    juce::int64 freeBytes (const juce::File& anywhereOnTheVolume);

    // settings (saved in the session's <Storage> element)
    struct Settings
    {
        std::atomic<int> maxTakeMinutes { 120 };        // 0 = no limit
        std::atomic<int> silenceStopMinutes { 10 };     // 0 = never
        bool keepUnderOn = false;                       // OFF by default
        int keepUnderGB = 20;
        juce::StringArray starred;                      // file names in Recordings that "keep under" never touches
    };
    Settings& settings();
    std::unique_ptr<juce::XmlElement> toXml();
    void fromXml (const juce::XmlElement*);

    // where things live (sessionDir = %APPDATA%\VoxDeck, or a test session's folder)
    void setSessionDir (const juce::File&);
    juce::File folderFor (Category);
    juce::Array<juce::File> filesIn (Category);            // oldest first
    struct Usage { juce::int64 bytes[NumCategories] {}; int files[NumCategories] {}; };
    Usage measure();                                      // walks the folders (call off the message thread)

    // housekeeping (startup / quit)
    void housekeeping();
    void clearTempOnExit();
    // OFF by default: oldest unstarred takes to the Recycle Bin until Recordings + Clips + renders fit. Returns how many.
    int enforceKeepUnder (const juce::StringArray& inUse);   // inUse: full paths the session plays (pads, clips): never moved
    bool moveToRecycleBin (const juce::File&);            // never a hard delete
}
