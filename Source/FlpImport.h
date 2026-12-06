#pragma once
#include <JuceHeader.h>

// Reads an FL Studio .flp project: the mixer effect chains and the sample channels.
namespace FlpImport
{
    struct Slot
    {
        juce::String internalName;   // "Fruity Wrapper" for VSTs, else FL native name
        juce::String customName;     // the name the user gave the slot in FL (event 203), e.g. "Pro-G"
        juce::String vstName, vstPath, vendor;
        bool isVst3 = false;
        juce::MemoryBlock vst3Component, vst3Controller; // exact VST3 state
        juce::MemoryBlock vst2Blob;                      // FL-wrapped VST2 state (not portable)
        juce::MemoryBlock nativeData;                    // FL native plugin data
        bool enabled = true;
        float mix = 1.0f;
        int insert = 0, index = 0;
        float gainDb = 0.0f;   // only for the synthetic "VoxDeck Gain" slot (an insert's fader)
    };

    // What became of one FL slot when it was turned into a VoxDeck slot (Engine::slotFromFl reports it).
    enum class Outcome { Exact, Defaults, Substituted, EffectorOff, Gain, Skipped, LoadFailed };

    // FL mixer fader position (0..1, 0.8 = 0 dB, 1.0 = +5.6 dB) to dB.
    float faderToDb (float pos);

    struct Insert
    {
        int index = 0;
        juce::String name;
        float volume = 0.8f;   // fader position, 0.8 = 0 dB
        int audioInput = -1, audioOutput = -1;
        juce::Array<int> routesTo;
        std::vector<Slot> slots;
    };

    struct Sample
    {
        juce::String name;
        juce::String rawPath;
        juce::File file;
        bool found = false;
        float gain = 1.0f;
        int targetInsert = 0;
        juce::Colour colour;
    };

    struct Project
    {
        juce::String flVersion;
        std::vector<Insert> inserts;
        std::vector<Sample> samples;
        std::vector<Slot> micChain;    // inserts that feed the master + master itself, in signal order
        std::vector<Slot> soundsChain; // the insert most sound channels are routed to (if not master)
        int soundsInsert = -1;
        juce::StringArray notes;

        // How far the event stream could be read. false = it fell apart before its end (an FL format VoxDeck
        // doesn't know yet), so whatever came after streamStoppedAt is missing.
        bool streamComplete = true;
        juce::int64 streamStoppedAt = 0, streamEnd = 0;
        int eventCount = 0;
    };

    bool load (const juce::File& flp, Project& out, juce::String& error);

    // Plain-language lines for the import dialog: where VoxDeck looks for the mic chain, Sounds FX and sounds,
    // what it actually found in this project, and why a part came out empty. Empty when nothing needs explaining.
    juce::StringArray explainFindings (const Project& P);

    // Most recent "FL SETTINGS" style project: newest .flp among likely candidates.
    juce::File findDefaultProject();

    // Effector stores 12 floats; pull them out of its native data.
    std::vector<float> effectorParams (const juce::MemoryBlock& nativeData);

    //==========================================================================
    // Shared helpers (also used by FstImport for FL mixer-track / plugin presets, which use the same event stream).
    struct Event { int id; juce::uint32 value; const juce::uint8* data; size_t size; };
    juce::String eventText (const juce::uint8* data, size_t size);                       // FL strings: UTF-16 or UTF-8, trimmed
    bool parseEvents (const juce::MemoryBlock& file, std::vector<Event>& out, juce::String& err);   // FLhd + FLdt event stream
    void fillVst (Slot& s, const juce::uint8* data, size_t size);                         // event 213 of a "Fruity Wrapper" slot

    // Event 225: 12-byte records. pid 0 = slot on, 1 = slot mix (x/12800), 0xc0 (192) = insert volume (x/16000 = fader position).
    struct MixerParam { int pid = 0, insert = 0, slot = 0, value = 0; };
    std::vector<MixerParam> mixerParams (const juce::uint8* data, size_t size);
    float volumeToFader (int rawVolume);   // raw insert volume (12800 = 0 dB) to a fader position (0.8 = 0 dB)

    // FL wraps a VST2 plugin's own chunk as: int32 -9, int32 -499, u8, u32 size, 8 bytes, <chunk>. JUCE restores VST2 state
    // from an .fxb/.fxp image, so splice FL's chunk into one built from the plugin's current state.
    bool applyVst2Chunk (juce::AudioProcessor& p, const juce::MemoryBlock& blob);
}
