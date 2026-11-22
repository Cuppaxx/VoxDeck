#pragma once
#include <JuceHeader.h>
#include "Hotkeys.h"
#include <atomic>
#include <memory>

// "CLIP THAT": a replay buffer. Two fixed-size stereo rings run all the time at bus level (no extra latency, nothing is
// allocated on the audio thread): B1 (what Discord hears: you) and the friends strip (your Discord app strip). A hotkey
// (or the CLIP key) saves the last N seconds as one stereo file, "Clip <date time>", in Documents\VoxDeck\Recordings.
class ClipThat
{
public:
    ClipThat();
    ~ClipThat();

    // settings (message thread)
    std::atomic<bool> on { true };
    std::atomic<int> seconds { 60 };           // 30 / 60 / 120
    std::atomic<bool> stems { false };         // also write "you" and "friends" on their own
    std::atomic<int> friendsStrip { -1 };      // -1 auto (the app strip named like DISCORD), -2 none, else a strip index
    std::atomic<int> friendsResolved { -1 };   // what the audio thread mixes in: a strip index or -1
    Hotkey key;                                // global hotkey (Engine sets Ctrl+Shift+C as the default)
    int format = 3;                            // Playlist::RecFormat (follows the recorder format; FLAC by default)

    static constexpr int kMaxSeconds = 120;

    // (re)allocates the rings for the current length at this sample rate. Message thread / device start - never the audio thread.
    void configure (double sampleRate);
    double sampleRate() const { return rate.load(); }
    double megabytes() const;                                  // what the rings occupy right now
    static double estimateMb (int seconds, double sampleRate, bool withFriends);
    double bufferedSeconds() const;                            // how much of the buffer has been filled (up to 'seconds')
    // chooses the friends strip from the app strips' names (auto), returns true if it changed (then call configure())
    bool resolveFriends (const juce::StringArray& appLabels, int firstAppStrip);

    // audio thread: one block of B1 and, if there is one, the friends strip (post fader; null = silence)
    void push (const float* youL, const float* youR, const float* frL, const float* frR, int n);

    struct Clip
    {
        juce::AudioBuffer<float> mix, you, friends;
        double seconds = 0.0, rate = 48000.0;
        bool hasFriends = false;
    };
    bool grab (int wantSeconds, Clip& out) const;              // the most recent audio (less if the buffer isn't full yet)
    // writes it. Returns the "Clip <date time>" file (or {} on failure). Stems go in a folder next to it.
    juce::File save (const Clip&, const juce::File& folder, const juce::String& baseName = {}) const;
    static juce::String clipName();                            // "Clip 2026-11-22 14-05-33"
    // grab + save on a background thread; 'done' runs on the message thread with the file ({} = nothing to save / failed)
    void saveAsync (const juce::File& folder, std::function<void (juce::File, double seconds)> done);

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);

private:
    // RAM only, nothing touches the disk until CLIP is pressed. Stored as 16-bit (96 dB of range, plenty for a clip of a
    // Discord call): half the memory of float. 60 s with friends at 48 kHz = about 23 MB.
    struct Rings
    {
        juce::HeapBlock<juce::int16> you[2], friends[2];
        int len = 0;
        bool hasFriends = false;
        std::atomic<juce::int64> written { 0 };
    };
    mutable juce::SpinLock lock;
    std::shared_ptr<Rings> rings;
    std::atomic<double> rate { 48000.0 };
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (1).withThreadName ("VoxDeck clip writer") };
    std::shared_ptr<std::atomic<bool>> alive { std::make_shared<std::atomic<bool>> (true) };
};
