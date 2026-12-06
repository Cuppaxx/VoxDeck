#pragma once
#include <JuceHeader.h>
#include "DeviceIO.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// "Apps" sources for the APP strips: per-process loopback capture (Windows 10 2004+), no virtual cable or driver.
//
//   Device loopback  - the original mode: everything played on one playback device (LoopbackCapture).
//   Apps             - the audio of chosen programs (by exe name, or by full path to tell Discord from Picklecord),
//                      wherever they play; re-attached by itself when a program restarts.
//   Everything else  - every program with an audio session, except VoxDeck and the programs other strips claim.
//
// Process loopback taps each program's own stream inside the Windows audio engine, so the program keeps playing
// to your headphones as before. That's why A1 defaults off on a strip in these modes.
namespace AppCap
{
    enum SourceType { SourceDevice = 0, SourceApps = 1, SourceEverything = 2 };

    // A program to capture. A target picked from the list keeps its path: then the path has to match, with digit
    // runs ignored, so ...\Discord\app-1.0.9163\Discord.exe still matches after an update but Picklecord doesn't.
    struct Target
    {
        juce::String exe;    // "Discord.exe"
        juce::String path;   // full path when picked from the list, empty = any program with that exe name
        bool operator== (const Target& o) const { return exe.equalsIgnoreCase (o.exe) && normalisePath (path) == normalisePath (o.path); }
        static juce::String normalisePath (const juce::String&);
        bool matches (const juce::String& exeName, const juce::String& fullPath) const;
        juce::String describe() const;   // "Discord.exe" or "Discord.exe (Picklecord)"
    };

    // One program with at least one audio session on an active playback device.
    struct SessionInfo
    {
        unsigned long pid = 0, parentPid = 0;
        juce::String exe, path, displayName;
        juce::StringArray devices;   // playback devices it has sessions on (idle ones too: Windows keeps them until the app quits)
        juce::StringArray activeDevices;   // ...of those, where a stream is running right now
        bool active = false;         // a stream is running right now
    };

    bool isSupported();                              // process loopback works on this Windows (2004+)
    std::vector<SessionInfo> listSessions();         // all active render endpoints, one entry per process
    juce::StringArray runningExes (const juce::StringArray& prefixes);   // running programs whose exe starts with one of these (case ignored)
    juce::Image iconFor (const juce::String& exePath, int size = 32);
    unsigned long selfPid();
    juce::String processImagePath (unsigned long pid);   // "" if it can't be opened

    // Which processes a source should capture right now (pure, so the tests can check it on real data).
    struct Selection
    {
        std::vector<unsigned long> pids;
        juce::StringArray skipped;   // "name (why)" for the status tooltip
    };
    struct Config
    {
        int type = SourceApps;
        std::vector<Target> targets;             // SourceApps
        std::vector<Target> excluded;            // SourceEverything: claimed by other strips
        juce::StringArray excludedDevices;       // SourceEverything: devices captured by device-loopback strips
    };
    Selection choose (const std::vector<SessionInfo>&, const Config&, unsigned long ownPid);

    //==========================================================================
    // Loopback capture of one process tree (the process and everything it starts), 48 kHz float stereo,
    // event-driven, on an MMCSS "Pro Audio" (high) thread. Pushes into its own DriftFifo.
    class ProcessCapture
    {
    public:
        ProcessCapture() = default;
        ~ProcessCapture() { stop(); }
        void start (unsigned long pid);
        void stop();
        bool isRunning() const { return running.load(); }
        bool hasExited() const;   // the process is gone (poll thread)
        unsigned long getPid() const { return pid; }
        juce::String getStatus() const;
        DriftFifo& getFifo() { return fifo; }
        std::atomic<juce::int64> framesIn { 0 };
        std::atomic<float> peak { 0.0f };   // since the last exchange (tests)
    private:
        void run();
        unsigned long pid = 0;
        void* process = nullptr;   // HANDLE, held so the pid can't be reused under us
        std::thread thread;
        std::atomic<bool> running { false }, stopFlag { false };
        DriftFifo fifo { 96000 };
        mutable juce::CriticalSection statusLock;
        juce::String status;
    };

    //==========================================================================
    // A set of process captures for one strip, kept in step with the running programs by a 1 Hz poll of the
    // session lists, and summed on the audio thread.
    class Source
    {
    public:
        Source();
        ~Source() { stop(); }
        void setConfig (const Config&);   // any thread; takes effect on the next poll (triggered at once)
        Config getConfig() const;
        void start();
        void stop();
        bool isRunning() const { return running.load(); }

        // audio thread: sums every attached capture; false (and silence) when nothing is attached
        bool pull (float* l, float* r, int n, double consumerRate);

        juce::String getStatus() const;
        std::vector<unsigned long> capturedPids() const;
        juce::StringArray capturedNames() const;
        int getSplices() const;
        int getUnderruns() const;
        int getTarget() const;          // deepest bridge target (frames)
        void pollNow();                 // wake the poll thread now (e.g. after setConfig)
        std::atomic<int> polls { 0 };   // completed polls (tests wait on this)

        // tests: only attach to processes this accepts (so a test never taps the user's own apps)
        static inline std::function<bool (unsigned long)> testFilter;

    private:
        static constexpr int kSlots = 32;
        struct Slot
        {
            std::unique_ptr<ProcessCapture> cap;
            juce::String name;
            std::atomic<bool> active { false }, busy { false };
        };
        Slot slots[kSlots];
        void pollLoop();
        void poll();
        void retire (Slot&);

        juce::HeapBlock<float> tmpL, tmpR;
        static constexpr int kMaxBlock = 8192;
        std::thread thread;
        std::atomic<bool> running { false }, quit { false };
        void* wake = nullptr;   // HANDLE (auto-reset event)
        mutable std::mutex cfgLock;
        Config cfg;
        juce::StringArray skippedNow;
        int deadUnderruns = 0;  // underruns of captures already retired
    };

    // Test child: VoxDeck.exe --tone "<playback device>" <hz> <seconds>. Plays a sine at -12 dBFS until killed.
    int runToneProcess (const juce::String& device, double hz, double seconds);

    // Test helper: the session volume / mute of a process on all devices (ISimpleAudioVolume). Returns sessions changed.
    int setSessionVolume (unsigned long pid, float volume, bool mute);
}
