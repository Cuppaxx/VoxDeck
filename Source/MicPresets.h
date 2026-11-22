#pragma once
#include <JuceHeader.h>
#include "Engine.h"
#include "FstImport.h"

// MIC PRESETS: whole mic chains you can switch between.
//   - the library: .voxpreset files in Documents\VoxDeck\Mic Presets (XML: the chain's slots with plugin descriptions and base64
//     state, on/off, mix, gain stages, plus the A1 monitor mode),
//   - built-in VOICE presets (Studio, Radio, ...),
//   - FL Studio mixer-track presets (.fst) from FL's own "Mixer presets" folder, imported on demand.
// Loading builds the new chain completely first (message thread) and then swaps it in under one lock, so the audio never hears a
// half-built chain. Everything here runs on the message thread.
namespace MicPresets
{
    //==========================================================================
    // where things live (the overrides are for tests)
    juce::File libraryDir();             // Documents\VoxDeck\Mic Presets (created when first needed)
    juce::File flMixerPresetsDir();      // Documents\Image-Line\FL Studio\Presets\Mixer presets (may not exist)
    inline juce::File libraryOverride, flDirOverride;

    struct Entry
    {
        enum Source { Library, Voice, FlMixer } source = Library;
        juce::String name;      // shown in the menu
        juce::File file;        // Library / FlMixer
        int voice = -1;         // Voice: VoiceFx preset index
    };
    juce::Array<Entry> list();   // library (A-Z), then VOICE presets, then FL mixer presets (A-Z)

    //==========================================================================
    // what happened to every plugin when a preset was built
    struct ReportItem
    {
        enum Status { Exact, Defaults, Substituted, Off, Skipped, Failed, Info };
        Status status = Info;
        juce::String name, detail;
        bool offInFl = false;   // the slot was switched off in the preset (it keeps its settings, just bypassed)
    };

    struct Report
    {
        juce::String title, source;               // "Mic preset", "Mic preset.fst"
        std::vector<ReportItem> items;
        juce::StringArray extra;                  // file-level notes
        int count (ReportItem::Status s) const;
        int loaded() const;                       // slots that now exist in the chain
        int problems() const;                     // skipped + failed + defaults + substituted (things to look at)
        juce::String summary() const;             // "7 exact, 1 default settings, 1 skipped"
        juce::String shortSummary() const;        // "7 exact, 3 to check" (fits the status line)
        juce::StringArray toLines() const;        // plain text (headless log, tests)
    };

    //==========================================================================
    struct Built
    {
        juce::String name;
        std::vector<std::shared_ptr<FxSlot>> slots;
        int monitorMode = -1;        // -1 = leave the monitor as it is
        int lowLatency = -1;         // -1 = leave the LOW LAT flag
        Report report;
        bool fromFl = false;         // came from an .fst / .flp (the report is worth showing)
    };

    bool buildFromFile (Engine&, const juce::File&, Built&, juce::String& error);   // .voxpreset, .fst, .flp
    bool buildFromPreset (Engine&, const FstImport::Preset&, Built&);                // an already parsed FL preset
    bool buildFromXml (Engine&, const juce::XmlElement& chainElement, Built&, int monitorMode = -1);
    bool buildVoice (Engine&, int voiceIndex, Built&);                               // chain = just that VOICE preset

    // The chain as a .voxpreset document (what save() writes).
    std::unique_ptr<juce::XmlElement> toXml (Engine&, const juce::String& name);
    bool save (Engine&, const juce::String& name, juce::File& writtenTo, juce::String& error, bool overwrite = true);
    juce::File fileForName (const juce::String& name);                // libraryDir()/<legal name>.voxpreset
    juce::File uniqueFile (const juce::String& name);                 // same, but never an existing file ("Name (2)")
    bool rename (const juce::File&, const juce::String& newName, juce::File& newFile, juce::String& error);
    bool remove (const juce::File&);                                  // to the recycle bin

    //==========================================================================
    // What a swap replaced, so it can be reverted.
    struct Undo
    {
        std::unique_ptr<juce::XmlElement> chain;   // MicChain element with every slot's state
        int monitorMode = 0;
        juce::String name;                         // what was loaded (shown in the menu)
        bool valid() const { return chain != nullptr; }
    };

    // Swap in a built chain (atomic for the audio thread). Returns what it replaced; dropping the old plugins happens here.
    Undo apply (Engine&, Built&);
    // Put a snapshot back (rebuilds the plugins from their saved state, then swaps).
    bool revert (Engine&, Undo&, juce::String& error);

    //==========================================================================
    // The PRESETS menu (what the PRESETS button on the MIC FX panel opens).
    enum MenuAction { MenuSave = 1, MenuImport, MenuRevert, MenuShowFolder, MenuLoadBase = 1000, MenuRenameBase = 10000, MenuDeleteBase = 20000 };
    juce::PopupMenu buildMenu (const juce::Array<Entry>&, const Undo&);   // load / rename / delete ids are base + index into the list

    // The report as the dialog draws it (MicPresetsUi.cpp), for snapshots.
    juce::Image renderReportImage (const Report&, int width = 624);
}
