// VoxDeck.exe --presettest "<log.txt>": FL .fst import + the mic preset library, headless.
// FL's own preset files are only ever read. The library under test lives next to the log, never in Documents\VoxDeck.
#include "SelfTest.h"
#include "Engine.h"
#include "MainComponent.h"
#include "MicPresets.h"
#include "FstImport.h"
#include "VoiceFx.h"
#include <thread>

using namespace juce;

namespace
{
String vst3ComponentVsFl (FxSlot& slot, const FlpImport::Slot& fl, bool& match)
{
    match = false;
    if (! fl.isVst3 || fl.vst3Component.getSize() == 0 || slot.proc == nullptr) return "n/a (not VST3)";
    MemoryBlock mb;
    slot.proc->getStateInformation (mb);
    auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    if (xml == nullptr) return "no state xml";
    MemoryBlock comp;
    if (auto* c = xml->getChildByName ("IComponent")) comp.fromBase64Encoding (c->getAllSubText());
    match = comp == fl.vst3Component;
    return match ? "component state byte-identical to the preset (" + String ((int) comp.getSize()) + " bytes)"
                 : "component state differs (" + String ((int) comp.getSize()) + " vs " + String ((int) fl.vst3Component.getSize()) + " bytes) - the plugin re-serialised it";
}

void writePng (const Image& img, const File& f)
{
    f.deleteFile();
    FileOutputStream os (f);
    if (os.openedOk()) PNGImageFormat().writeImageToStream (img, os);
}

// The PRESETS popup, drawn with the app's look and feel (a real popup can't be shown offscreen).
Image renderMenu (const PopupMenu& menu, int highlightIndex)
{
    VoxLookAndFeel lnf;
    struct Item { String text; bool sep = false, header = false, enabled = true, ticked = false, sub = false; int w = 0, h = 0; };
    std::vector<Item> items;
    PopupMenu::MenuItemIterator it (menu);
    while (it.next())
    {
        auto& m = it.getItem();
        Item i;
        i.text = m.text; i.sep = m.isSeparator; i.header = m.isSectionHeader; i.enabled = m.isEnabled; i.ticked = m.isTicked; i.sub = m.subMenu != nullptr;
        if (i.header) { i.w = lnf.getPopupMenuFont().getStringWidth (i.text) + 24; i.h = 26; }
        else lnf.getIdealPopupMenuItemSize (i.text, i.sep, -1, i.w, i.h);
        items.push_back (i);
    }
    int W = 300, H = 8;
    for (auto& i : items) { W = jmax (W, i.w + 30); H += i.h; }
    Image img (Image::ARGB, W, H, true);
    {
        Graphics g (img);
        lnf.drawPopupMenuBackground (g, W, H);
        int y = 4, idx = 0;
        for (auto& i : items)
        {
            Rectangle<int> r (0, y, W, i.h);
            if (i.header) lnf.drawPopupMenuSectionHeader (g, r.reduced (4, 0), i.text);
            else lnf.drawPopupMenuItem (g, r, i.sep, i.enabled, idx == highlightIndex, i.ticked, i.sub, i.text, {}, nullptr, nullptr);
            y += i.h; ++idx;
        }
    }
    return img;
}
}

int runPresetTest (const File& logFile, const File& flDirArg)
{
    StringArray log;
    bool bad = false;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { out (String (ok ? "  ok    " : "  FAIL  ") + what); if (! ok) bad = true; };

    const File work = logFile.getParentDirectory().getChildFile ("preset-test-library");
    work.deleteRecursively();
    work.createDirectory();
    MicPresets::libraryOverride = work;
    if (flDirArg != File()) MicPresets::flDirOverride = flDirArg;
    const File flDir = MicPresets::flMixerPresetsDir();
    out ("FL mixer presets folder: " + flDir.getFullPathName() + (flDir.isDirectory() ? "" : "  (missing)"));
    out ("Library under test:      " + work.getFullPathName());

    Engine engine;
    engine.micChain.prepare (48000.0, 480);

    //==========================================================================
    out ("");
    out ("== 1. Parse FL presets (read-only)");
    const File flRoot = flDir.getParentDirectory().getParentDirectory();   // ...\\Presets\\Mixer presets -> ...\\FL Studio
    struct Case { File file; int expectSlots; String note; };
    std::vector<Case> cases = {
        { flDir.getChildFile ("Mic preset.fst"),    10, "the user's mic chain" },
        { flDir.getChildFile ("HYPERPOP.fst"),       8, "mixer preset with an Effector in it" },
        { flDir.getChildFile ("tag reverb.fst"),     1, "FL Fruity Delay 3 (FL-only plugin)" },
        { flDir.getChildFile ("master crush.fst"),   2, "dblue Crusher + FL Fruity Limiter" },
        { flRoot.getChildFile ("Presets/Plugin database/Effects/Misc/Effector.fst"), 1, "single FL plugin preset: Effector" },
        { flRoot.getChildFile ("Presets/Plugin presets/Effects/Fruity Wrapper - dblue Glitch v1.3/etehereal glith.fst"), 1, "single VST preset (Fruity Wrapper)" },
    };

    std::vector<FstImport::Preset> parsed (cases.size());
    std::vector<bool> parsedOk (cases.size(), false);
    for (size_t i = 0; i < cases.size(); ++i)
    {
        auto& c = cases[i];
        if (! c.file.existsAsFile()) { out ("  skip  " + c.file.getFileName() + " (not on this machine)"); continue; }
        String err;
        const auto bytesBefore = c.file.getSize();
        const auto timeBefore = c.file.getLastModificationTime();
        parsedOk[i] = FstImport::load (c.file, parsed[i], err);
        check (parsedOk[i], c.file.getFileName() + "  (" + c.note + ")" + (parsedOk[i] ? "" : "  " + err));
        check (c.file.getSize() == bytesBefore && c.file.getLastModificationTime() == timeBefore, "  file untouched");
        if (! parsedOk[i]) continue;
        auto& P = parsed[i];
        out (String ("     kind ") + (P.kind == FstImport::Kind::MixerPreset ? "mixer-track" : "plugin") + ", FL " + P.flVersion + ", insert fader "
             + (P.volume < 0 ? String ("not stored") : String (P.faderDb(), 1) + " dB") + ", " + String ((int) P.slots.size()) + " slot(s)");
        for (auto& s : P.slots)
            out ("       #" + String (s.index) + " " + s.internalName + " / " + (s.customName.isNotEmpty() ? s.customName : s.vstName)
                 + (s.vstName.isNotEmpty() && s.customName.isNotEmpty() ? " [" + s.vstName + "]" : String())
                 + (s.isVst3 ? " VST3 comp " + String ((int) s.vst3Component.getSize()) + "B ctl " + String ((int) s.vst3Controller.getSize()) + "B"
                             : s.vst2Blob.getSize() > 0 ? " VST2 blob " + String ((int) s.vst2Blob.getSize()) + "B" : String())
                 + (s.enabled ? "  on" : "  OFF") + "  mix " + String (s.mix, 2));
        if (c.expectSlots > 0) check ((int) P.slots.size() == c.expectSlots, "  slot count " + String ((int) P.slots.size()) + " (expected " + String (c.expectSlots) + ")");
    }

    // the mic preset in detail
    if (parsedOk[0])
    {
        auto& P = parsed[0];
        check (P.kind == FstImport::Kind::MixerPreset, "Mic preset is a mixer-track preset");
        check (P.slots[0].vstName.containsIgnoreCase ("Pro-G") && P.slots[0].customName == "Pro-G", "slot 1 is Pro-G with its FL name");
        check (P.slots[3].vstName == "Boogex" && P.slots[3].customName == "TDR Nova x64", "slot 4 is Boogex, renamed by the user in FL");
        check (P.slots[0].isVst3 && P.slots[0].vst3Component.getSize() > 0, "Pro-G carries VST3 component state");
        check (P.slots[4].internalName == "Effector", "slot 5 is the FL Effector");
        check (P.slots[0].enabled, "Pro-G is on");
        check (! P.slots[5].enabled, "Auto-Tune Evo (slot 6) is off, as in FL");
        check (P.slots[2].vst2Blob.getSize() > 0 && ! P.slots[2].isVst3, "Fresh Air is VST2 with a chunk");
        check (! P.hasFaderGain(), "insert fader ~0 dB (raw 12806) gives no extra gain stage");
    }

    //==========================================================================
    out ("");
    out ("== 2. Build chains from the presets (plugins really load)");
    int vst3Total = 0, vst3Match = 0;
    for (size_t i = 0; i < cases.size(); ++i)
    {
        if (! parsedOk[i]) continue;
        MicPresets::Built b;
        const auto t0 = Time::getMillisecondCounterHiRes();
        MicPresets::buildFromPreset (engine, parsed[i], b);
        out ("  " + cases[i].file.getFileName() + "  built in " + String ((int) (Time::getMillisecondCounterHiRes() - t0)) + " ms");
        for (auto& l : b.report.toLines()) out ("    " + l);

        // every FL slot has a report row (+1 for the fader if it was added)
        check (b.report.items.size() == parsed[i].slots.size() + (parsed[i].hasFaderGain() ? 1u : 0u), "  one report row per slot");
        int made = 0; for (auto& it : b.report.items) if (it.status != MicPresets::ReportItem::Skipped) ++made;
        // FL's own plugins are skipped but kept as bypassed "needs FL Studio" placeholders (fruity-host): they don't count
        int real = 0; for (auto& s : b.slots) if (s != nullptr && s->kind != "flnative") ++real;
        check (real == made, "  chain has " + String (real) + " slots (+ " + String ((int) b.slots.size() - real) + " FL placeholders) = rows that were not skipped");

        // VST3 state vs the preset, byte for byte
        size_t k = 0;
        for (size_t s = 0; s < parsed[i].slots.size(); ++s)
        {
            if (b.report.items[s].status == MicPresets::ReportItem::Skipped) continue;
            auto slot = b.slots[k++];
            auto& fl = parsed[i].slots[s];
            if (b.report.items[s].status == MicPresets::ReportItem::Exact || b.report.items[s].status == MicPresets::ReportItem::Failed)
                check (slot->isLoaded() || b.report.items[s].status == MicPresets::ReportItem::Failed, "  " + slot->name + " loaded");
            if (fl.isVst3 && fl.vst3Component.getSize() > 0 && slot->isLoaded())
            {
                bool match = false;
                const auto txt = vst3ComponentVsFl (*slot, fl, match);
                ++vst3Total; if (match) ++vst3Match;
                out ("    state check " + slot->name + ": " + txt);
            }
            check (slot->enabled.load() == fl.enabled || fl.internalName == "Effector", "  " + slot->name + " keeps its on/off (" + String (fl.enabled ? "on" : "off") + ")");
            check (std::abs (slot->mix.load() - fl.mix) < 0.001f, "  " + slot->name + " keeps its mix");
        }
    }
    out ("  VST3 component state byte-identical: " + String (vst3Match) + " of " + String (vst3Total) + " (the rest were re-serialised by the plugin)");
    check (vst3Total == 0 || vst3Match > 0, "at least one VST3 plugin restored byte-for-byte");

    //==========================================================================
    out ("");
    out ("== 3. Swap into the live chain, save as .voxpreset, reload, compare");
    MicPresets::Built mic;
    String err;
    check (MicPresets::buildFromFile (engine, flDir.getChildFile ("Mic preset.fst"), mic, err), "buildFromFile (Mic preset.fst)");
    const int builtCount = (int) mic.slots.size();
    auto undoA = MicPresets::apply (engine, mic);
    check (engine.micChain.size() == builtCount, "swapped in " + String (builtCount) + " slots");
    check (undoA.valid(), "undo snapshot taken");

    // (a plugin doesn't always serialise the same bytes twice, so "before" is the state toXml hands out - the same one save() writes)
    struct SlotInfo { String kind, name; bool enabled; float mix; MemoryBlock state; std::vector<float> params; };
    auto snapshot = [&] (FxChain& c)
    {
        std::vector<SlotInfo> v;
        auto xml = c.toXml ("MicChain");
        int i = 0;
        for (auto* e : xml->getChildWithTagNameIterator ("Slot"))
        {
            auto s = c.get (i++);
            SlotInfo si { s->kind, s->name, s->enabled.load(), s->mix.load(), {}, {} };
            if (auto* st = e->getChildByName ("State")) si.state.fromBase64Encoding (st->getAllSubText());
            if (s->proc != nullptr) for (auto* p : s->proc->getParameters()) si.params.push_back (p->getValue());
            v.push_back (std::move (si));
        }
        return v;
    };
    const auto before = snapshot (engine.micChain);

    engine.monitorMode = 1;
    engine.monitorChosen = true;   // a preset only carries the monitor when the user picked one on purpose
    File saved;
    const bool savedOk = MicPresets::save (engine, "Test: Mic preset", saved, err);
    check (savedOk, "save as .voxpreset -> " + saved.getFileName() + (err.isEmpty() ? "" : "  " + err));
    check (saved.existsAsFile() && saved.hasFileExtension ("voxpreset"), "file is in the library folder");
    check (saved.getParentDirectory() == work, "library folder is the override, not Documents");
    {
        auto x = XmlDocument::parse (saved);
        check (x != nullptr && x->hasTagName ("VoxPreset") && x->getIntAttribute ("monitor", -1) == 1, "XML root VoxPreset, monitor mode 1 recorded");
        auto* chain = x != nullptr ? x->getChildByName ("MicChain") : nullptr;
        check (chain != nullptr && chain->getNumChildElements() == builtCount, "chain element has " + String (builtCount) + " slots");
        int withState = 0, withDesc = 0;
        if (chain != nullptr)
            for (auto* s : chain->getChildWithTagNameIterator ("Slot"))
            {
                if (s->getChildByName ("State") != nullptr) ++withState;
                if (s->getChildByName ("PLUGIN") != nullptr) ++withDesc;
            }
        out ("  slots with base64 state: " + String (withState) + ", with plugin description: " + String (withDesc));
        check (withState > 0 && withDesc > 0, "plugin descriptions and state are in the file");
    }

    engine.monitorMode = 0;
    // load something else first so the reload really replaces the chain
    MicPresets::Built voice;
    check (MicPresets::buildVoice (engine, 1, voice), "built-in VOICE preset (Radio)");
    auto undoB = MicPresets::apply (engine, voice);
    check (engine.micChain.size() == 1, "chain replaced by the VOICE preset (1 slot)");

    MicPresets::Built re;
    check (MicPresets::buildFromFile (engine, saved, re, err), "reload the .voxpreset");
    out ("  reload report: " + re.report.summary());
    auto undoC = MicPresets::apply (engine, re);
    check (engine.monitorMode.load() == 1, "monitor mode restored (1)");
    const auto after = snapshot (engine.micChain);
    check (after.size() == before.size(), "same slot count after reload (" + String ((int) after.size()) + ")");
    int stateSame = 0, stateTotal = 0;
    for (size_t i = 0; i < jmin (before.size(), after.size()); ++i)
    {
        const bool structural = before[i].kind == after[i].kind && before[i].name == after[i].name && before[i].enabled == after[i].enabled && std::abs (before[i].mix - after[i].mix) < 0.001f;
        check (structural, "  slot " + String ((int) i + 1) + " " + before[i].name + ": kind / name / on-off / mix identical");
        ++stateTotal;
        const bool same = before[i].state == after[i].state;
        if (same) ++stateSame;
        // a plugin may serialise the same settings to different bytes: then every parameter value has to be the same instead
        bool paramsSame = before[i].params.size() == after[i].params.size();
        float worst = 0.0f;
        for (size_t k = 0; paramsSame && k < before[i].params.size(); ++k) worst = jmax (worst, std::abs (before[i].params[k] - after[i].params[k]));
        paramsSame = paramsSame && worst < 1.0e-4f;
        if (! same)
            out ("       state bytes differ for " + before[i].name + " (" + String ((int) before[i].state.getSize()) + " vs " + String ((int) after[i].state.getSize())
                 + " bytes); " + String ((int) before[i].params.size()) + " parameters, largest difference " + String (worst, 5));
        check (same || paramsSame, "  slot " + String ((int) i + 1) + " " + before[i].name + ": " + (same ? "state byte-identical" : "re-serialised, every parameter value identical"));
    }
    out ("  plugin state byte-identical after the round trip: " + String (stateSame) + " of " + String (stateTotal));

    // saved bytes == what the live plugins reported when saving
    {
        auto x = XmlDocument::parse (saved);
        int same = 0, total = 0;
        if (auto* chain = x != nullptr ? x->getChildByName ("MicChain") : nullptr)
        {
            int i = 0;
            for (auto* s : chain->getChildWithTagNameIterator ("Slot"))
            {
                MemoryBlock mb;
                if (auto* st = s->getChildByName ("State")) mb.fromBase64Encoding (st->getAllSubText());
                ++total; if (i < (int) before.size() && mb == before[(size_t) i].state) ++same;
                ++i;
            }
        }
        check (same == total && total > 0, "the file stores exactly the state the plugins reported (" + String (same) + " of " + String (total) + ")");
    }

    //==========================================================================
    out ("");
    out ("== 4. Undo, rename, list");
    {
        // undoC holds the chain from before the reload (the VOICE preset): reverting brings it back
        String uerr;
        check (MicPresets::revert (engine, undoC, uerr), "revert to previous chain");
        check (engine.micChain.size() == 1 && engine.micChain.get (0)->kind == "voicefx", "chain is the VOICE preset again");
        check (! undoC.valid(), "undo is used up");
    }
    {
        File renamed;
        check (MicPresets::rename (saved, "Test: renamed", renamed, err) && renamed.existsAsFile() && ! saved.existsAsFile(), "rename moves the file");
        auto x = XmlDocument::parse (renamed);
        check (x != nullptr && x->getStringAttribute ("name") == renamed.getFileNameWithoutExtension(), "name inside the file follows the rename");
        File dup;
        MicPresets::save (engine, "Dup", dup, err);
        MicPresets::save (engine, "Dup", dup, err, false);
        check (err.isNotEmpty(), "saving over an existing name without overwrite is refused");
        check (MicPresets::uniqueFile ("Dup").getFileName() == "Dup (2).voxpreset", "uniqueFile numbers duplicates");
        saved = renamed;
    }
    auto entries = MicPresets::list();
    int nLib = 0, nVoice = 0, nFl = 0;
    for (auto& e : entries) { if (e.source == MicPresets::Entry::Library) ++nLib; else if (e.source == MicPresets::Entry::Voice) ++nVoice; else ++nFl; }
    out ("  list(): " + String (nLib) + " library, " + String (nVoice) + " voice, " + String (nFl) + " FL mixer presets");
    check (nLib == 2, "library lists the 2 saved presets");
    check (nVoice == VoiceFx::presetNames().size(), "all built-in VOICE presets are listed");
    check (nFl == (flDir.isDirectory() ? flDir.findChildFiles (File::findFiles, true, "*.fst").size() : 0), "every .fst in FL's Mixer presets folder is listed");

    //==========================================================================
    out ("");
    out ("== 5. Swapping never exposes half a chain (audio thread running)");
    {
        FxChain tc;
        tc.prepare (48000.0, 480);
        tc.add (tc.makeGainSlot (-6.0f));                  // chain A: 0.5 -> 0.25
        std::atomic<bool> stop { false };
        std::atomic<int> blocks { 0 }, onlyA { 0 }, onlyB { 0 }, dry { 0 }, mixed { 0 };
        std::atomic<float> odd0 { 0.0f }, odd1 { 0.0f };
        std::thread audio ([&]
        {
            AudioBuffer<float> b (2, 480);
            while (! stop.load())
            {
                for (int c = 0; c < 2; ++c) for (int i = 0; i < 480; ++i) b.setSample (c, i, 0.5f);
                tc.process (b, 480);
                const float v0 = b.getSample (0, 0), v1 = b.getSample (1, 479);
                auto is = [] (float v, float t) { return std::abs (v - t) < 1.0e-3f; };
                const float gA = 0.5f * Decibels::decibelsToGain (-6.0f), gB = 0.5f * Decibels::decibelsToGain (-12.0f);
                if (is (v0, gA) && is (v1, gA)) ++onlyA;
                else if (is (v0, gB) && is (v1, gB)) ++onlyB;
                else if (is (v0, 0.5f) && is (v1, 0.5f)) ++dry;     // chain being edited: one block untouched (try-lock)
                else { ++mixed; odd0 = v0; odd1 = v1; }
                ++blocks;
                Thread::sleep (1);
            }
        });
        int swaps = 0;
        const auto t0 = Time::getMillisecondCounter();
        while (Time::getMillisecondCounter() - t0 < 2500)
        {
            std::vector<std::shared_ptr<FxSlot>> next;
            next.push_back (tc.makeGainSlot (swaps % 2 == 0 ? -12.0f : -6.0f));
            auto old = tc.replaceAll (std::move (next));
            old.clear();
            ++swaps;
            Thread::sleep (2);
        }
        stop = true;
        audio.join();
        out ("  " + String (swaps) + " swaps while " + String (blocks.load()) + " blocks were processed: A " + String (onlyA.load()) + ", B " + String (onlyB.load())
             + ", untouched passthrough " + String (dry.load()) + ", mixed " + String (mixed.load())
             + (mixed.load() > 0 ? "  (last odd block: " + String (odd0.load(), 5) + " / " + String (odd1.load(), 5) + ")" : String()));
        check (mixed.load() == 0, "never a half-built chain (every block is entirely the old or the new chain)");
        check (onlyA.load() > 0 && onlyB.load() > 0, "both chains were heard");
        check (dry.load() <= jmax (1, blocks.load() / 200), "passthrough blocks (lock contention) are rare: " + String (dry.load()));
    }
    {
        // a real preset swapped in while the audio thread runs: every sample stays finite, and the audio thread never waits on the build
        std::atomic<bool> stop { false }, finite { true };
        std::atomic<int> blocks { 0 };
        std::atomic<double> worstMs { 0.0 };
        std::thread audio ([&]
        {
            AudioBuffer<float> b (2, 480);
            Random rnd (7);
            while (! stop.load())
            {
                for (int c = 0; c < 2; ++c) for (int i = 0; i < 480; ++i) b.setSample (c, i, 0.2f * (rnd.nextFloat() * 2.0f - 1.0f));
                const auto t = Time::getMillisecondCounterHiRes();
                engine.micChain.process (b, 480);
                const double ms = Time::getMillisecondCounterHiRes() - t;
                if (ms > worstMs.load()) worstMs = ms;
                for (int c = 0; c < 2; ++c) for (int i = 0; i < 480; ++i) if (! std::isfinite (b.getSample (c, i))) finite = false;
                ++blocks;
                Thread::sleep (8);
            }
        });
        MicPresets::Built b2;
        MicPresets::buildFromFile (engine, flDir.getChildFile ("HYPERPOP.fst"), b2, err);
        auto u2 = MicPresets::apply (engine, b2);
        MicPresets::Built b3;
        MicPresets::buildFromFile (engine, saved, b3, err);
        auto u3 = MicPresets::apply (engine, b3);
        Thread::sleep (300);
        stop = true;
        audio.join();
        out ("  HYPERPOP then the saved preset swapped in under load: " + String (blocks.load()) + " blocks, worst block " + String (worstMs.load(), 2) + " ms");
        check (finite.load(), "all output samples finite during and after the swaps");
    }

    //==========================================================================
    out ("");
    out ("== 6. Report + PRESETS menu snapshots");
    {
        MicPresets::Built b;
        MicPresets::buildFromFile (engine, flDir.getChildFile ("Mic preset.fst"), b, err);
        const auto rep = logFile.getSiblingFile ("presets-report.png");
        writePng (MicPresets::renderReportImage (b.report), rep);
        check (rep.existsAsFile() && rep.getSize() > 1000, "import report snapshot " + rep.getFileName());
        for (auto& l : b.report.toLines()) out ("    " + l);

        MicPresets::Undo u;
        u.chain = std::make_unique<XmlElement> ("MicChain"); u.name = "Mic preset";
        entries = MicPresets::list();
        auto menu = MicPresets::buildMenu (entries, u);
        int count = 0; bool hasMy = false, hasVoice = false, hasFl = false, hasSave = false, hasImport = false, hasRevert = false, hasRename = false, hasDelete = false, hasShow = false;
        PopupMenu::MenuItemIterator it (menu);
        while (it.next())
        {
            auto& m = it.getItem();
            ++count;
            hasMy |= m.text == "MY PRESETS"; hasVoice |= m.text == "BUILT-IN VOICE"; hasFl |= m.text == "FL MIXER PRESETS";
            hasSave |= m.text.startsWith ("Save current as"); hasImport |= m.text.startsWith ("Import .fst");
            hasRevert |= m.text.startsWith ("Revert to previous chain") && m.isEnabled; hasRename |= m.text == "Rename" && m.subMenu != nullptr;
            hasDelete |= m.text == "Delete" && m.subMenu != nullptr; hasShow |= m.text == "Show in Explorer";
        }
        out ("  menu has " + String (count) + " entries");
        check (hasMy && hasVoice && hasFl, "sections MY PRESETS / BUILT-IN VOICE / FL MIXER PRESETS");
        check (hasSave && hasImport && hasRevert && hasRename && hasDelete && hasShow, "actions: Save current as, Import, Revert, Rename, Delete, Show in Explorer");
        const auto png = logFile.getSiblingFile ("presets-menu.png");
        writePng (renderMenu (menu, 9), png);
        check (png.existsAsFile() && png.getSize() > 1000, "PRESETS menu snapshot " + png.getFileName());

        // and the empty state (fresh install, no FL)
        MicPresets::libraryOverride = work.getChildFile ("empty");
        MicPresets::flDirOverride = work.getChildFile ("no-fl");
        auto emptyEntries = MicPresets::list();
        auto emptyMenu = MicPresets::buildMenu (emptyEntries, MicPresets::Undo());
        writePng (renderMenu (emptyMenu, -1), logFile.getSiblingFile ("presets-menu-empty.png"));
        check (emptyEntries.size() == VoiceFx::presetNames().size(), "no library and no FL folder: only the VOICE presets");
    }

    // leave the engine and the machine as they were
    engine.micChain.clear();
    MicPresets::libraryOverride = {};
    MicPresets::flDirOverride = {};
    work.deleteRecursively();

    out ("");
    out (bad ? "PRESET TEST FAILED" : "PRESET TEST PASSED");
    return bad ? 1 : 0;
}
