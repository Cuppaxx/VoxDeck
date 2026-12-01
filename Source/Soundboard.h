#pragma once
#include <JuceHeader.h>
#include "Hotkeys.h"
#include "Normalize.h"
#include <atomic>
#include <map>

struct Pad
{
    enum Mode { Toggle = 0, Restart = 1, Overlap = 2, Hold = 3 };

    juce::String name;
    juce::File file;
    float gain = 1.0f;     // linear
    float pan = 0.0f;      // -1 left .. +1 right
    bool muted = false;    // channel-rack mute LED: a muted channel doesn't play
    int mode = Toggle;
    bool bypassFx = false; // skip the Sounds FX insert (by default the whole SOUNDS strip goes through it, like an FL mixer track)
    bool loop = false;
    bool excludeNorm = false;   // intentionally loud / quiet sound: leave it out of loudness normalize
    Hotkey hotkey;
    juce::Colour colour { 0xff3a4252 };
    juce::String group;
    int uid = 0;
    juce::String key;      // stable id for MIDI bindings / the control API: saved with the session (uid is renumbered on every load)
};

class Soundboard : private juce::Timer
{
public:
    Soundboard();
    ~Soundboard() override;

    void prepare (double sr, int bs);
    // audio thread: renders into the two stereo buses (adds)
    void render (juce::AudioBuffer<float>& dryBus, juce::AudioBuffer<float>& fxBus, juce::AudioBuffer<float>& previewBus, int n);

    // message thread
    void trigger (int uid, float gainMul = 1.0f);   // gainMul: e.g. 0.5 for an Alt+click "quiet" play
    void release (int uid);  // for Hold mode
    void setLiveGain (int uid); // pad volume/pan changed: apply it to copies already playing
    // browser preview: plays on its own bus (A1 only). startSec / endSec (> start) play just that part (the crop window).
    void preview (const juce::File&, double startSec = 0.0, double endSec = -1.0);
    void togglePreview (const juce::File&);   // the file that's already previewing stops; any other file starts
    void stopPreview();
    double previewPosition() const;           // seconds into what's previewing (from startSec), -1 if nothing is
    void previewSound (juce::AudioBuffer<float> sound, double rate);   // a short in-memory sound on the preview bus (interface sounds)
    juce::File previewing() const;          // the file being previewed right now (empty if none)
    float previewLevel() const;              // its output peak since the last call
    void stopAll();
    bool isPlaying (int uid) const;
    double getProgress (int uid) const; // 0..1, or -1 when not playing
    void getPlaying (std::map<int, double>& out) const; // uid -> progress
    int numPlaying() const;
    void getLevels (std::map<int, float>& out) const;   // uid -> output peak since the last call (playing pads only)
    juce::String lastError;

    // PAD LOUDNESS NORMALIZE (see Normalize.h): a gain toward the target loudness, applied on top of the pad's own volume
    PadNormalizer normalizer;
    std::atomic<bool> normOn { false };
    std::atomic<float> normTargetLufs { -18.0f };       // pads: -18 LUFS by default
    static constexpr float normCeilingDb = -1.0f;       // true-peak ceiling for the normalised pad
    float normGainDb (const Pad&);                      // message thread: 0 when off / excluded / not analysed yet / silent
    float effectiveGain (const Pad& p) { return p.gain * juce::Decibels::decibelsToGain (normGainDb (p)); }
    void markNormalizeDirty() { normDirty = true; }      // the pad list / a file changed: the 20 Hz timer queues what needs analysing (once per batch)
    bool normDirty = false;
    void refreshNormalize();                            // pad list changed or normalize switched: queue what isn't analysed, re-apply to playing pads
    std::function<void()> onNormalizeChanged;           // an analysis result arrived (the owner marks the session dirty)
    int normSeenGeneration = 0;

    std::vector<Pad> pads;
    int nextUid = 1;
    Pad* find (int uid);
    Pad* findByKey (const juce::String& key);
    Pad* findByFile (const juce::File& f);   // the pad that plays this file (same path, any case), or nullptr
    void addPad (Pad p);
    void removePad (int uid);

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement&);

    juce::AudioFormatManager formats;
    std::function<void()> onChange;

private:
    void timerCallback() override;

    struct Voice
    {
        int uid = 0;
        std::atomic<float> gain { 1.0f }, pan { 0.0f };
        bool isPreview = false;
        float gainMul = 1.0f, smoothGain = -1.0f;
        bool fx = false;
        std::unique_ptr<juce::AudioFormatReaderSource> reader;
        std::unique_ptr<juce::MemoryAudioSource> mem;
        juce::AudioTransportSource transport;
        std::atomic<bool> stopRequested { false };
        std::atomic<bool> finished { false };
        float fade = 1.0f;
        std::atomic<float> peak { 0.0f };   // output peak since the UI last looked (pad visualizer)
        juce::uint32 startedMs = juce::Time::getMillisecondCounter();
    };

    juce::TimeSliceThread readThread { "VoxDeck sample reader" };
    // voices are only marked finished by render(): when no audio is running (device lost / stopped, test modes)
    // nothing would ever finish, so the timer retires them itself (stops at once, the rest after 2 s)
    std::atomic<juce::uint32> renders { 0 };
    juce::uint32 lastRenders = 0;
    int stalledTicks = 0;
    bool audioStalled() const { return stalledTicks >= 10; }
    static constexpr size_t kMaxVoices = 64;
    juce::File previewFile;
    juce::SpinLock voiceLock;
    std::vector<std::shared_ptr<Voice>> voices;   // shared with audio thread
    juce::AudioBuffer<float> tmp;
    double sampleRate = 48000.0;
    int blockSize = 512;
};
