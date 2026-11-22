#pragma once
#include <JuceHeader.h>

// Reads an FL Studio .flp project: the mixer effect chains and the sample channels.
namespace FlpImport
{
    struct Slot
    {
        juce::String internalName;   // "Fruity Wrapper" for VSTs, else FL native name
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
    };

    bool load (const juce::File& flp, Project& out, juce::String& error);

    // Most recent "FL SETTINGS" style project: newest .flp among likely candidates.
    juce::File findDefaultProject();

    // Effector stores 12 floats; pull them out of its native data.
    std::vector<float> effectorParams (const juce::MemoryBlock& nativeData);
}
