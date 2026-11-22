#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <memory>
#include <vector>

// Loads VST2 / VST3 plugins.
class PluginHost
{
public:
    static PluginHost& get();

    juce::AudioPluginFormatManager formats;

    // Describe the plugin(s) inside a .vst3 / .dll file (instantiates briefly).
    juce::Array<juce::PluginDescription> describe (const juce::String& path);
    std::unique_ptr<juce::AudioPluginInstance> create (const juce::PluginDescription&, double sr, int bs, juce::String& err);
    static juce::String explainLoadError (const juce::PluginDescription&, const juce::String& raw);   // UAD / licence / missing-file hints

    // Fast listing of plugin files in the usual folders (no instantiation).
    juce::StringArray findPluginFiles();

private:
    PluginHost();
    std::map<juce::String, juce::Array<juce::PluginDescription>> cache;
};

struct FxSlot
{
    juce::String kind;               // "plugin", "effector", "gain", "voicefx" or "flnative" (an FL Studio native plugin placeholder)
    juce::String name;
    juce::PluginDescription desc;    // for plugins
    std::unique_ptr<juce::AudioProcessor> proc;
    juce::MemoryBlock savedState;    // kept when the plugin can't be loaded, so nothing is lost
    juce::String loadError;
    std::atomic<bool> enabled { true };
    std::atomic<float> mix { 1.0f };
    juce::AudioBuffer<float> work, dry;
    int latency = 0;
    std::atomic<float> load { 0.0f };   // peak share of the block budget this slot used (UI reads + decays it)

    // Saving asks a plugin for its state only when it changed (parameter / program change, or its editor closed),
    // so autosave never pokes all 14 plugins on the message thread.
    std::atomic<bool> stateDirty { true };
    juce::MemoryBlock cachedState;
    static inline std::atomic<bool> anyStateChanged { false };
    void watch();
    void unwatch();
    ~FxSlot();
    bool heldBySafeStart = false;   // safe-mode start kept this (switched-on) plugin unloaded; it's still saved as on
    bool sandbox = false;    // 64-bit plugin running in its own VoxDeckBridge64 process (Bridge.h); 32-bit ones always do
    bool sleeping = false;   // a switched-off plugin, unloaded to save memory (state kept in savedState)
    std::map<int, float> llSaved;   // parameters LOW LAT changed (index -> original value), restored when it's switched off

    // FL Studio native plugin data from an imported .flp (event 213), kept byte-for-byte so the slot can come back
    // exactly once VoxDeck can host FL's own plugins. A "flnative" slot is only this: bypassed, nothing loaded.
    // The Effector import keeps it next to its EffectorLite stand-in.
    juce::String flName;             // FL's internal plugin name, e.g. "Fruity Parametric EQ 2"
    juce::MemoryBlock flState;
    juce::String flHash;   // FlBlobs: the sidecar hash of flState (computed once)
    bool flEnabled = true;           // the slot's on / off in FL (a placeholder itself always stays bypassed)

    bool isLoaded() const { return proc != nullptr; }
private:
    struct Watcher;
    std::unique_ptr<Watcher> watcher;
};

// FL's own data for placeholder slots can be big (Edison keeps its recorded audio: 2.9 MB). Re-encoding that as base64
// on every autosave cost time on the message thread and grew session.xml to megabytes. Blobs >= 64 KB are written once
// to a content-addressed, zlib-compressed sidecar (%APPDATA%\VoxDeck\blobs\<hash>.bin, deduplicated) and the session only
// keeps the hash; the hash is cached per blob, so an autosave doesn't even re-hash. Small blobs stay inline, and
// exports (.voxdeck) always inline everything so they stay self-contained.
namespace FlBlobs
{
    inline juce::File folder;                    // set by the engine (next to its session file); empty = always inline
    inline thread_local bool inlineAll = false;  // export: keep everything inside the document
    void write (juce::XmlElement& e, const juce::MemoryBlock&, juce::String& cachedHash);   // cachedHash lives with the blob's owner
    juce::MemoryBlock read (const juce::XmlElement& e, juce::String& hashOut);
    void beginSession();                                                // before a session build: start the referenced-set
    int collectGarbage (const juce::Array<juce::File>& alsoKeepFrom);   // delete blobs nobody references (returns how many)
}

class FxChain
{
public:
    static inline bool safeStart = false;   // safe-mode start: plugins that were on stay unloaded (and stay saved as on)
    FxChain() = default;

    void prepare (double sr, int bs);
    void process (juce::AudioBuffer<float>& stereo, int numSamples); // audio thread
    // Same, and also hands back a copy for a low-latency monitor: tapMode 1 = just before the first slot that adds
    // delay (lookahead), 2 = the dry input. The main signal still gets the whole chain.
    void process (juce::AudioBuffer<float>& stereo, int numSamples, juce::AudioBuffer<float>& tap, int tapMode);
    int latencyBeforeFirstLatent() const { return 0; }   // by definition: the tap sits before any delay

    // message-thread edits
    void add (std::shared_ptr<FxSlot> slot, int index = -1);
    void remove (int index);
    void move (int from, int to);
    void clear();
    int size() const { return (int) slots.size(); }
    double getSampleRate() const { return sampleRate; }
    std::shared_ptr<FxSlot> get (int i) const { return i >= 0 && i < (int) slots.size() ? slots[(size_t) i] : nullptr; }

    std::shared_ptr<FxSlot> makePluginSlot (const juce::PluginDescription&, juce::String& err, bool sandbox = false);
    // move a loaded plugin into / out of its own process (state kept)
    bool setSandboxed (const std::shared_ptr<FxSlot>&, bool on, juce::String& err);
    std::shared_ptr<FxSlot> makeEffectorSlot();
    std::shared_ptr<FxSlot> makeGainSlot (float db);   // simple volume stage (e.g. an FL insert fader)
    std::shared_ptr<FxSlot> makeVoiceFxSlot (int preset);   // built-in voice preset (Studio / Radio / Phone ...)
    std::shared_ptr<FxSlot> makeVxSlot (const juce::String& vxId);   // VoxDeck FX suite ("eq", "comp", ...); kind "vx.<id>"
    // "needs FL Studio: <name>": an FL native plugin VoxDeck can't host, kept bypassed with its FL state
    static std::shared_ptr<FxSlot> makeFlNativeSlot (const juce::String& flName, const juce::MemoryBlock& flState, bool flEnabled);
    std::shared_ptr<FxSlot> findKind (const juce::String& kind) const;
    void preparePlugin (FxSlot&);
    // switching a plugin off unloads it (its state is kept); switching it on loads it again
    void setPowered (const std::shared_ptr<FxSlot>&, bool on);
    // LOW LAT: lookahead / oversampling parameters off on every plugin that exposes them (originals kept and restored)
    int setLowLatency (bool on);   // returns how many parameters it changed
    bool isLowLatency() const { return lowLatency; }

    std::unique_ptr<juce::XmlElement> toXml (const juce::String& tag) const;
    void fromXml (const juce::XmlElement&);

    // Whole-chain swap (mic presets). Build the new slots first (slotFromXml / makePluginSlot ... on the message thread, nothing
    // touches the audio thread), then replaceAll() prepares them and swaps the list in one locked step: the audio thread hears
    // the old chain or the new one, never half of each. The old slots come back so the caller can drop them outside the lock.
    std::shared_ptr<FxSlot> slotFromXml (const juce::XmlElement& slotElement);       // one <Slot> element, not added to the chain
    std::vector<std::shared_ptr<FxSlot>> slotsFromXml (const juce::XmlElement& chainElement);
    std::vector<std::shared_ptr<FxSlot>> replaceAll (std::vector<std::shared_ptr<FxSlot>> next, int lowLatency = -1);   // -1 keeps the flag
    std::vector<std::shared_ptr<FxSlot>> getSlots() const;
    // The same XML toXml() writes, for a list of slots that is not (or no longer) in the chain - nothing touches the audio lock.
    static std::unique_ptr<juce::XmlElement> slotsToXml (const std::vector<std::shared_ptr<FxSlot>>&, const juce::String& tag, bool lowLatency = false);

    std::function<void()> onChange;

    // Optional listener on the audio thread: sees the chain's input before the first slot and may change its output
    // after the last one (level-matched Compare, calibration capture). The owner keeps it alive while it's set.
    struct Observer
    {
        virtual ~Observer() = default;
        virtual void chainInput (juce::AudioBuffer<float>&, int numSamples) = 0;
        virtual void chainOutput (juce::AudioBuffer<float>&, int numSamples) = 0;
    };
    std::atomic<Observer*> observer { nullptr };

    // for the FX panel: peak in / out since the UI last looked, and how many slots actually do something
    std::atomic<float> inPeak { 0.0f }, outPeak { 0.0f };
    int activeCount() const;

private:
    void processImpl (juce::AudioBuffer<float>& io, int n, juce::AudioBuffer<float>*& tap, int tapMode);
    juce::CriticalSection lock;
    std::vector<std::shared_ptr<FxSlot>> slots;
    double sampleRate = 48000.0;
    int blockSize = 512;
    bool lowLatency = false;
};

// Window that hosts a plugin's own editor.
class PluginWindow : public juce::DocumentWindow
{
public:
    PluginWindow (std::shared_ptr<FxSlot> s, juce::Component* centreOver);
    ~PluginWindow() override;
    void closeButtonPressed() override;
    bool keyPressed (const juce::KeyPress&) override;   // Esc closes
    WindowControlKind findControlAtPoint (juce::Point<float>) const override;   // title keys win over the resize border
    void childBoundsChanged (juce::Component*) override;   // ignores 1-2 px size flip-flops (the window "pulsing")
    std::shared_ptr<FxSlot> slot;
    std::function<void (PluginWindow*)> onClose;
private:
    juce::Rectangle<int> stableSize;
    juce::uint32 lastJitterMs = 0;
    int jitterCount = 0;
};
