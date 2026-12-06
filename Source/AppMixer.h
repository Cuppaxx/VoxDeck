#pragma once
#include <JuceHeader.h>
#include "AppCapture.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

// APP VOLUME MIXER: every program with a Windows audio session, with its Windows session volume, mute, live peak and
// output device. It reads and writes the same ISimpleAudioVolume the Windows Volume Mixer uses, so a change made in
// either place shows up in the other. VoxDeck remembers nothing by default; an optional per-app "lock" re-applies a
// volume when that app starts again (the pin follows the fader in VoxDeck; it doesn't fight the Windows mixer).
//
// Light on resources: nothing runs unless the panel is open (10 Hz) or a lock exists (1 Hz).
namespace AppCap
{
    struct MixerRow
    {
        Target target;            // exe + full path: Discord and Picklecord are different rows
        juce::String exe, path;
        juce::StringArray devices;   // playback devices its sessions are on (idle ones too)
        juce::StringArray activeDevices;   // ...where a stream is running right now
        std::vector<unsigned long> pids;
        float volume = 1.0f;      // Windows session volume, 0..1
        bool muted = false;
        float peak = 0.0f;        // live, after the volume (0..1)
        bool active = false;      // a stream is running
        bool running = true;      // false: only a lock for an app that isn't running
        bool locked = false;
    };

    struct VolumeLock { Target target; float volume = 1.0f; bool mute = false; };

    class Mixer
    {
    public:
        Mixer();
        ~Mixer();
        // call-out panels can outlive the mixer when VoxDeck quits with one open: they check this before touching it
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);

        void setFast (bool panelOpen);                      // 10 Hz while the panel is open
        void setVolume (const Target&, float volume);       // 0..1, applied to all of that app's sessions (+ its lock, if any)
        void setMute (const Target&, bool);
        void setLock (const Target&, bool on, float volume, bool mute);
        void setLocks (std::vector<VolumeLock>);            // session load
        std::vector<VolumeLock> getLocks() const;

        std::vector<MixerRow> rows() const;                 // latest snapshot
        int revision() const { return rev.load(); }         // bumps with every refresh; 0 = nothing read yet
        void refreshNow();                                  // wake the thread (tests)
        bool isRunning() const { return thread.joinable(); }

    private:
        struct Cmd { Target target; int kind = 0; float value = 0; };   // 0 volume, 1 mute
        void updateRun();
        void run();
        void post (Cmd);

        std::thread thread;
        std::atomic<bool> quit { false }, fast { false };
        void* wake = nullptr;                               // HANDLE, auto-reset
        mutable std::mutex lock;
        std::vector<Cmd> cmds;
        std::vector<VolumeLock> locks;
        std::vector<MixerRow> snapshot;
        std::atomic<int> rev { 0 };
        std::atomic<bool> needEnum { false };
    };

    // The panel: a popover from the APPS key in HARDWARE OUT. dirty: called when a pinned app's volume changed (session needs saving).
    class MixerPanel : public juce::Component, private juce::Timer
    {
    public:
        MixerPanel (Mixer&, std::function<void()> dirty);
        ~MixerPanel() override;
        void paint (juce::Graphics&) override;
        void resized() override;
        bool hasLoaded() const { return loaded; }
        void refreshNow() { timerCallback(); }   // snapshots (no message loop running)
        int numRows() const;
        static constexpr int width = 660, height = 440;
    private:
        void timerCallback() override;
        struct RowComp;
        class List;
        Mixer& mixer;
        std::shared_ptr<bool> mixerAlive;
        std::function<void()> dirty;
        std::unique_ptr<List> list;
        juce::Viewport view;
        juce::String keys;
        bool loaded = false;
    };

    void openMixerPanel (Mixer&, std::function<void()> dirty, juce::Component& anchor);
    juce::Image renderMixerPanel (Mixer&, juce::LookAndFeel* = nullptr);   // snapshots / tests (waits for the first read)
}
