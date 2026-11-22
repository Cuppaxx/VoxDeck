#pragma once
#include <JuceHeader.h>
#include "FlpImport.h"

// Reads FL Studio .fst presets. They use the same FLhd/FLdt event stream as a .flp:
//   - a MIXER-TRACK preset holds one insert: its slots (event 201 plugin, 203 name, 213 state, 98 slot number) and the
//     insert's mixer parameters (event 225: slot on / mix, insert volume),
//   - a PLUGIN preset holds a single plugin's state (a Fruity Wrapper VST, or an FL native plugin such as Effector).
// Both come out as a list of FlpImport::Slot, which Engine::slotFromFl turns into real FxSlots.
namespace FstImport
{
    enum class Kind { MixerPreset, PluginPreset };

    struct Preset
    {
        Kind kind = Kind::MixerPreset;
        juce::String name;                    // file name without extension
        juce::String flVersion;
        float volume = -1.0f;                 // insert fader position 0..1 (0.8 = 0 dB); -1 when the file doesn't store one
        std::vector<FlpImport::Slot> slots;   // in slot order (empty slots are not listed), enabled / mix filled in
        juce::StringArray notes;              // things the parser noticed (not about individual plugins)

        // The insert's fader as a gain stage placed after its slots, like FlpImport does for projects. Empty when it is at 0 dB.
        bool hasFaderGain() const;
        float faderDb() const;
    };

    bool isPresetFile (const juce::File&);                                        // .fst
    bool load (const juce::File& fst, Preset& out, juce::String& error);          // .fst
    bool loadFromBlock (const juce::MemoryBlock& data, const juce::String& name, Preset& out, juce::String& error);

    // A .flp project as a mic preset: its mic chain (inserts feeding the master, then the master), same slot model.
    bool loadFromProject (const juce::File& flp, Preset& out, juce::String& error);

    // Either of the above, by extension (.fst / .flp).
    bool loadAny (const juce::File&, Preset& out, juce::String& error);
}
