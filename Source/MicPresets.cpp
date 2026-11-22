#include "MicPresets.h"
#include "VoiceFx.h"

namespace MicPresets
{
//==============================================================================
juce::File libraryDir()
{
    auto d = libraryOverride != juce::File() ? libraryOverride
           : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("VoxDeck").getChildFile ("Mic Presets");
    return d;
}

juce::File flMixerPresetsDir()
{
    if (flDirOverride != juce::File()) return flDirOverride;
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("Image-Line").getChildFile ("FL Studio").getChildFile ("Presets").getChildFile ("Mixer presets");
}

juce::Array<Entry> list()
{
    juce::Array<Entry> out;

    juce::Array<juce::File> files;
    auto lib = libraryDir();
    if (lib.isDirectory())
        files = lib.findChildFiles (juce::File::findFiles, false, "*.voxpreset");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension(), false) < 0; });
    for (auto& f : files)
    {
        Entry e; e.source = Entry::Library; e.name = f.getFileNameWithoutExtension(); e.file = f;
        out.add (e);
    }

    auto names = VoiceFx::presetNames();
    for (int i = 0; i < names.size(); ++i)
    {
        Entry e; e.source = Entry::Voice; e.name = names[i]; e.voice = i;
        out.add (e);
    }

    auto fl = flMixerPresetsDir();
    if (fl.isDirectory())
    {
        juce::Array<juce::File> fst = fl.findChildFiles (juce::File::findFiles, true, "*.fst");
        std::sort (fst.begin(), fst.end(), [] (const juce::File& a, const juce::File& b)
                   { return a.getFullPathName().compareNatural (b.getFullPathName(), false) < 0; });
        for (auto& f : fst)
        {
            Entry e; e.source = Entry::FlMixer; e.file = f;
            e.name = f.getRelativePathFrom (fl).replace ("\\", "/").upToLastOccurrenceOf (".", false, false);
            out.add (e);
        }
    }
    return out;
}

//==============================================================================
int Report::count (ReportItem::Status s) const
{
    int n = 0;
    for (auto& i : items) if (i.status == s) ++n;
    return n;
}

int Report::loaded() const
{
    int n = 0;
    for (auto& i : items) if (i.status != ReportItem::Skipped && i.status != ReportItem::Failed && i.status != ReportItem::Info) ++n;
    return n;
}

int Report::problems() const
{
    return count (ReportItem::Skipped) + count (ReportItem::Failed) + count (ReportItem::Defaults) + count (ReportItem::Substituted);
}

juce::String Report::summary() const
{
    juce::StringArray p;
    auto add = [&] (ReportItem::Status s, const char* label)
    {
        if (const int n = count (s)) p.add (juce::String (n) + " " + label);
    };
    add (ReportItem::Exact, "exact");
    add (ReportItem::Substituted, "substituted");
    add (ReportItem::Defaults, "default settings");
    add (ReportItem::Off, "added off");
    add (ReportItem::Skipped, "skipped");
    add (ReportItem::Failed, "failed to load");
    return p.isEmpty() ? juce::String ("empty chain") : p.joinIntoString (", ");
}

juce::String Report::shortSummary() const
{
    const int exact = count (ReportItem::Exact);
    const int check = items.size() > 0 ? (int) items.size() - exact - count (ReportItem::Info) : 0;
    juce::String t = juce::String (exact) + " exact";
    if (check > 0) t << ", " << check << " to check";
    return t;
}

juce::StringArray Report::toLines() const
{
    juce::StringArray out;
    out.add (title + "  (" + summary() + ")");
    if (source.isNotEmpty()) out.add ("From: " + source);
    for (auto& e : extra) out.add ("  " + e);
    for (auto& i : items)
    {
        const char* tag = i.status == ReportItem::Exact ? "EXACT   " : i.status == ReportItem::Defaults ? "DEFAULTS"
                        : i.status == ReportItem::Substituted ? "SUBST   " : i.status == ReportItem::Off ? "OFF     "
                        : i.status == ReportItem::Skipped ? "SKIPPED " : i.status == ReportItem::Failed ? "FAILED  " : "INFO    ";
        out.add (juce::String ("  [") + tag + "] " + i.name + (i.offInFl ? "  (off in FL)" : "") + (i.detail.isNotEmpty() ? " - " + i.detail : juce::String()));
    }
    return out;
}

//==============================================================================
// The name FL showed for the slot (event 203) when it says the same thing as the plugin's name; when the user renamed the slot to
// something else, both are kept ("Boogex (TDR Nova x64)") so the chain still says which plugin it really is.
static juce::String slotLabel (const FlpImport::Slot& s)
{
    const auto& c = s.customName;
    const auto& v = s.vstName;
    if (c.isEmpty() && v.isEmpty()) return s.internalName;
    if (c.isEmpty()) return v;
    if (v.isEmpty() || s.internalName != "Fruity Wrapper") return c;
    if (c.containsIgnoreCase (v) || v.containsIgnoreCase (c)) return c;
    return v + " (" + c + ")";
}

// "Pro-G (on): exact settings imported" -> "exact settings imported"
static juce::String afterColon (const juce::StringArray& notes)
{
    auto t = notes.joinIntoString (" ");
    const int i = t.indexOf (": ");
    return i >= 0 ? t.substring (i + 2) : t;
}

bool buildFromPreset (Engine& engine, const FstImport::Preset& P, Built& out)
{
    out = {};
    out.name = P.name;
    out.fromFl = true;
    out.lowLatency = 0;   // fresh plugins at the preset's own settings: nothing for LOW LAT to restore
    out.report.title = "Mic preset: " + P.name;
    out.report.source = P.name + (P.kind == FstImport::Kind::PluginPreset ? "  (FL plugin preset)" : "  (FL mixer-track preset)");
    out.report.extra = P.notes;
    if (P.flVersion.isNotEmpty()) out.report.extra.add ("Saved by FL Studio " + P.flVersion);

    auto addGain = [&] (const FlpImport::Slot& s)
    {
        juce::StringArray n;
        auto slot = engine.slotFromFl (s, engine.micChain, n, nullptr);
        if (slot == nullptr) return;
        slot->name = "Insert fader (FL)";
        out.slots.push_back (slot);
        ReportItem it; it.status = ReportItem::Exact; it.name = slot->name;
        it.detail = (s.gainDb >= 0 ? "+" : "") + juce::String (s.gainDb, 1) + " dB, same level as the FL fader";
        out.report.items.push_back (it);
    };

    for (auto& s : P.slots)
    {
        if (s.internalName == "VoxDeck Gain") { addGain (s); continue; }   // .flp: the faders ride along as gain slots

        juce::StringArray n;
        FlpImport::Outcome o = FlpImport::Outcome::Skipped;
        auto slot = engine.slotFromFl (s, engine.micChain, n, &o);

        ReportItem it;
        it.name = slotLabel (s);
        it.offInFl = ! s.enabled;
        switch (o)
        {
            case FlpImport::Outcome::Exact:
                it.status = ReportItem::Exact;
                it.detail = s.isVst3 ? "settings imported exactly (VST3 state)" : "settings imported exactly (VST2 chunk)";
                break;
            case FlpImport::Outcome::Defaults:
                it.status = ReportItem::Defaults;
                it.detail = "loaded with default settings - the state saved in the preset couldn't be applied to this plugin";
                break;
            case FlpImport::Outcome::Substituted:
                it.status = ReportItem::Substituted;
                it.detail = afterColon (juce::StringArray (n[0]));   // the first note names the swap; a second one only repeats "default settings"
                break;
            case FlpImport::Outcome::EffectorOff:
                it.status = ReportItem::Off;
                it.detail = "VoxDeck's Effector added switched OFF - FL's Effector settings can't be read exactly; set it by ear";
                break;
            case FlpImport::Outcome::LoadFailed:
                it.status = ReportItem::Failed;
                it.detail = slot != nullptr && slot->loadError.isNotEmpty() ? slot->loadError : afterColon (n);
                break;
            case FlpImport::Outcome::Gain:
                it.status = ReportItem::Exact; it.detail = afterColon (n);
                break;
            case FlpImport::Outcome::Skipped:
            default:
                it.status = ReportItem::Skipped;
                it.detail = afterColon (n);
                break;
        }
        if (slot != nullptr)
        {
            if (s.internalName == "Fruity Wrapper" && slot->isLoaded()) slot->name = slotLabel (s);   // the name FL showed
            out.slots.push_back (slot);
        }
        out.report.items.push_back (it);
    }

    if (P.hasFaderGain())
    {
        FlpImport::Slot g; g.internalName = "VoxDeck Gain"; g.gainDb = P.faderDb();
        addGain (g);
    }
    return true;
}

bool buildFromXml (Engine& engine, const juce::XmlElement& chainEl, Built& out, int monitorMode)
{
    out.slots = engine.micChain.slotsFromXml (chainEl);
    out.monitorMode = monitorMode;
    out.lowLatency = chainEl.getBoolAttribute ("lowLatency", false) ? 1 : 0;

    for (auto& s : out.slots)
    {
        ReportItem it;
        it.name = s->name;
        if (s->kind != "plugin") { it.status = ReportItem::Exact; it.detail = s->kind == "gain" ? "gain stage" : "built-in effect"; }
        else if (s->sleeping) { it.status = ReportItem::Exact; it.offInFl = true; it.detail = "switched off, loads when you turn it on"; }
        else if (s->proc == nullptr)
        {
            it.status = ReportItem::Failed;
            it.detail = s->loadError.isNotEmpty() ? s->loadError : juce::String ("plugin failed to load");
            it.detail += " (its saved state is kept)";
        }
        else { it.status = ReportItem::Exact; it.detail = "plugin and settings restored from the preset"; }
        out.report.items.push_back (it);
    }
    return true;
}

bool buildVoice (Engine& engine, int voice, Built& out)
{
    out = {};
    auto names = VoiceFx::presetNames();
    if (voice < 0 || voice >= names.size()) return false;
    out.name = "Voice: " + names[voice];
    out.lowLatency = 0;
    out.slots.push_back (engine.micChain.makeVoiceFxSlot (voice));
    out.report.title = "Mic preset: " + out.name;
    out.report.source = "built-in VOICE preset";
    ReportItem it; it.status = ReportItem::Exact; it.name = out.slots.front()->name; it.detail = "built-in";
    out.report.items.push_back (it);
    return true;
}

bool buildFromFile (Engine& engine, const juce::File& f, Built& out, juce::String& err)
{
    out = {};
    if (! f.existsAsFile()) { err = "Can't find " + f.getFullPathName(); return false; }

    if (f.hasFileExtension ("voxpreset"))
    {
        auto x = juce::XmlDocument::parse (f);
        if (x == nullptr || ! x->hasTagName ("VoxPreset")) { err = "Not a VoxDeck mic preset: " + f.getFileName(); return false; }
        auto* chain = x->getChildByName ("MicChain");
        if (chain == nullptr) { err = "This preset has no chain in it"; return false; }
        out.name = x->getStringAttribute ("name", f.getFileNameWithoutExtension());
        const int mon = x->hasAttribute ("monitor") ? juce::jlimit (0, 2, x->getIntAttribute ("monitor")) : -1;
        buildFromXml (engine, *chain, out, mon);
        out.report.title = "Mic preset: " + out.name;
        out.report.source = f.getFileName();
        return true;
    }

    FstImport::Preset P;
    if (! FstImport::loadAny (f, P, err)) return false;
    return buildFromPreset (engine, P, out);
}

//==============================================================================
std::unique_ptr<juce::XmlElement> toXml (Engine& engine, const juce::String& name)
{
    auto x = std::make_unique<juce::XmlElement> ("VoxPreset");
    x->setAttribute ("version", 1);
    x->setAttribute ("name", name);
    x->setAttribute ("app", "VoxDeck");
    x->setAttribute ("created", juce::Time::getCurrentTime().toISO8601 (true));
    x->setAttribute ("monitor", engine.monitorMode.load());
    x->addChildElement (engine.micChain.toXml ("MicChain").release());
    return x;
}

juce::File fileForName (const juce::String& name)
{
    auto legal = juce::File::createLegalFileName (name.trim());
    if (legal.isEmpty()) legal = "Mic preset";
    return libraryDir().getChildFile (legal + ".voxpreset");
}

juce::File uniqueFile (const juce::String& name)
{
    auto f = fileForName (name);
    if (! f.exists()) return f;
    for (int i = 2; i < 1000; ++i)
    {
        auto g = fileForName (name + " (" + juce::String (i) + ")");
        if (! g.exists()) return g;
    }
    return f;
}

bool save (Engine& engine, const juce::String& name, juce::File& written, juce::String& err, bool overwrite)
{
    const auto f = fileForName (name);
    if (f.exists() && ! overwrite) { err = "A preset with that name already exists"; return false; }
    if (! libraryDir().createDirectory()) { err = "Can't create " + libraryDir().getFullPathName(); return false; }
    auto x = toXml (engine, f.getFileNameWithoutExtension());
    auto tmp = f.getSiblingFile (f.getFileName() + ".tmp");
    if (! tmp.replaceWithText (x->toString()) || ! tmp.moveFileTo (f)) { tmp.deleteFile(); err = "Couldn't write " + f.getFullPathName(); return false; }
    written = f;
    return true;
}

bool rename (const juce::File& f, const juce::String& newName, juce::File& newFile, juce::String& err)
{
    newFile = fileForName (newName);
    if (newFile == f) return true;
    if (newFile.exists() && newFile.getFullPathName().compareIgnoreCase (f.getFullPathName()) != 0) { err = "A preset with that name already exists"; return false; }
    if (! f.moveFileTo (newFile)) { err = "Couldn't rename the file"; return false; }
    if (auto x = juce::XmlDocument::parse (newFile))   // keep the name inside the file in step
        if (x->hasTagName ("VoxPreset")) { x->setAttribute ("name", newFile.getFileNameWithoutExtension()); newFile.replaceWithText (x->toString()); }
    return true;
}

bool remove (const juce::File& f) { return f.moveToTrash(); }

//==============================================================================
Undo apply (Engine& engine, Built& built)
{
    Undo u;
    u.monitorMode = engine.monitorMode.load();
    u.name = built.name;
    const bool wasLowLat = engine.micChain.isLowLatency();

    auto old = engine.micChain.replaceAll (std::move (built.slots), built.lowLatency);
    built.slots.clear();
    if (built.monitorMode >= 0 && engine.monitorChosen) engine.monitorMode = built.monitorMode;   // presets never take your processed voice away

    // The replaced plugins no longer run, so their state can be read without holding the audio thread's lock (a state read under that
    // lock would pass the mic through dry for its duration); the snapshot is what "Revert to previous chain" rebuilds from.
    u.chain = FxChain::slotsToXml (old, "MicChain", wasLowLat);
    old.clear();   // destroyed here, on the message thread
    engine.markDirty();
    return u;
}

bool revert (Engine& engine, Undo& u, juce::String& err)
{
    if (! u.valid()) { err = "Nothing to revert"; return false; }
    Built b;
    b.name = "previous chain";
    buildFromXml (engine, *u.chain, b, u.monitorMode);
    apply (engine, b);
    u = {};
    return true;
}

//==============================================================================
juce::PopupMenu buildMenu (const juce::Array<Entry>& entries, const Undo& undo)
{
    juce::PopupMenu m;
    m.addItem (MenuSave, "Save current as...");
    m.addItem (MenuImport, "Import .fst / .flp...");
    m.addSeparator();
    m.addItem (MenuRevert, undo.valid() ? "Revert to previous chain  (undo \"" + undo.name + "\")" : juce::String ("Revert to previous chain"), undo.valid());
    m.addSeparator();

    int libCount = 0, voiceCount = 0, flCount = 0;
    for (auto& e : entries) { if (e.source == Entry::Library) ++libCount; else if (e.source == Entry::Voice) ++voiceCount; else ++flCount; }

    m.addSectionHeader ("MY PRESETS");
    if (libCount == 0) m.addItem (999, "(none yet - Save current as...)", false);
    for (int i = 0; i < entries.size(); ++i)
        if (entries[i].source == Entry::Library) m.addItem (MenuLoadBase + i, entries[i].name);

    if (voiceCount > 0)
    {
        m.addSectionHeader ("BUILT-IN VOICE");
        for (int i = 0; i < entries.size(); ++i)
            if (entries[i].source == Entry::Voice) m.addItem (MenuLoadBase + i, entries[i].name);
    }

    m.addSectionHeader ("FL MIXER PRESETS");
    if (flCount == 0) m.addItem (999, flMixerPresetsDir().isDirectory() ? "(no .fst files in FL's Mixer presets folder)" : "(FL Studio's Mixer presets folder wasn't found)", false);
    for (int i = 0; i < entries.size(); ++i)
        if (entries[i].source == Entry::FlMixer) m.addItem (MenuLoadBase + i, entries[i].name);

    m.addSeparator();
    if (libCount > 0)
    {
        juce::PopupMenu ren, del;
        for (int i = 0; i < entries.size(); ++i)
            if (entries[i].source == Entry::Library) { ren.addItem (MenuRenameBase + i, entries[i].name); del.addItem (MenuDeleteBase + i, entries[i].name); }
        m.addSubMenu ("Rename", ren);
        m.addSubMenu ("Delete", del);
    }
    else
    {
        m.addItem (999, "Rename", false);
        m.addItem (999, "Delete", false);
    }
    m.addItem (MenuShowFolder, "Show in Explorer");
    return m;
}
}
