#include "FstImport.h"

namespace FstImport
{
bool Preset::hasFaderGain() const
{
    return volume >= 0.0f && std::abs (faderDb()) > 0.05f;
}

float Preset::faderDb() const
{
    return volume >= 0.0f ? FlpImport::faderToDb (volume) : 0.0f;
}

bool isPresetFile (const juce::File& f) { return f.hasFileExtension ("fst"); }

bool loadFromBlock (const juce::MemoryBlock& data, const juce::String& name, Preset& out, juce::String& err)
{
    out = {};
    out.name = name;
    std::vector<FlpImport::Event> ev;
    if (! FlpImport::parseEvents (data, ev, err))
    {
        err = "Not an FL Studio preset (.fst)";
        return false;
    }

    bool sawMixer = false, hasPending = false;
    FlpImport::Slot pending;
    const juce::uint8* params = nullptr; size_t paramsSize = 0;

    auto flush = [&] (int index)
    {
        pending.index = index;
        out.slots.push_back (pending);
        hasPending = false;
    };

    for (auto& e : ev)
    {
        switch (e.id)
        {
            case 199: out.flVersion = FlpImport::eventText (e.data, e.size); break;
            case 236: sawMixer = true; break;   // start of the (single) insert
            case 201:
                if (hasPending) flush (0);      // plugin preset: one slot, never closed by a slot number
                pending = {}; hasPending = true;
                pending.internalName = FlpImport::eventText (e.data, e.size);
                break;
            case 203: if (hasPending) pending.customName = FlpImport::eventText (e.data, e.size); break;
            case 213:
                if (hasPending)
                {
                    if (pending.internalName == "Fruity Wrapper") FlpImport::fillVst (pending, e.data, e.size);
                    else pending.nativeData = juce::MemoryBlock (e.data, e.size);
                }
                break;
            case 98: if (hasPending) flush ((int) e.value); break;   // slot number closes a mixer slot
            case 225: params = e.data; paramsSize = e.size; break;
            default: break;
        }
    }
    if (hasPending) flush (0);

    out.kind = sawMixer ? Kind::MixerPreset : Kind::PluginPreset;
    if (out.slots.empty())
    {
        err = sawMixer ? "This mixer preset has no plugins in it" : "No plugin found in this preset";
        return false;
    }

    if (params != nullptr)
    {
        // the records name the insert the preset was saved from; a preset only holds that one
        auto list = FlpImport::mixerParams (params, paramsSize);
        const int ins = list.empty() ? 0 : list.front().insert;
        for (auto& m : list)
        {
            if (m.insert != ins) continue;
            if (m.pid == 0xc0) { out.volume = FlpImport::volumeToFader (m.value); continue; }
            if (m.pid != 0 && m.pid != 1) continue;
            for (auto& s : out.slots)
                if (s.index == m.slot)
                {
                    if (m.pid == 0) s.enabled = m.value != 0;
                    else s.mix = juce::jlimit (0.0f, 1.0f, (float) m.value / 12800.0f);
                }
        }
    }
    return true;
}

bool load (const juce::File& f, Preset& out, juce::String& err)
{
    juce::MemoryBlock data;
    if (! f.loadFileAsData (data)) { err = "Can't read " + f.getFullPathName(); return false; }
    return loadFromBlock (data, f.getFileNameWithoutExtension(), out, err);
}

bool loadFromProject (const juce::File& flp, Preset& out, juce::String& err)
{
    out = {};
    FlpImport::Project P;
    if (! FlpImport::load (flp, P, err)) return false;
    out.kind = Kind::MixerPreset;
    out.name = flp.getFileNameWithoutExtension();
    out.flVersion = P.flVersion;
    out.slots = P.micChain;   // already ends with each insert's fader as a "VoxDeck Gain" slot
    if (out.slots.empty()) { err = "That project has no plugins on the inserts that feed the master"; return false; }
    out.notes.add ("Project: the inserts that feed the master, then the master, in signal order");
    return true;
}

bool loadAny (const juce::File& f, Preset& out, juce::String& err)
{
    if (f.hasFileExtension ("flp")) return loadFromProject (f, out, err);
    return load (f, out, err);
}
}
