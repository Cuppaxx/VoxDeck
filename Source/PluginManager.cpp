#include "PluginManager.h"
#include "FxChain.h"
#include "Style.h"
#include "VxCore.h"
#include "Engine.h"

#if JUCE_WINDOWS
extern "C" __declspec(dllimport) unsigned int __stdcall SetErrorMode (unsigned int);
#endif

using namespace juce;

namespace
{
const char* star() { return "\xe2\x98\x85"; }
const char* hollowStar() { return "\xe2\x98\x86"; }

String statusText (PluginManager::Status s)
{
    switch (s)
    {
        case PluginManager::Status::ok: return "OK";
        case PluginManager::Status::needsBridge: return "32-bit";
        case PluginManager::Status::failed: return "Failed";
        case PluginManager::Status::crashed: return "Crashed";
        case PluginManager::Status::timedOut: return "Timed out";
        default: return "Pending";
    }
}
PluginManager::Status statusFrom (const String& s)
{
    if (s == "ok") return PluginManager::Status::ok;
    if (s == "bridge") return PluginManager::Status::needsBridge;
    if (s == "crashed") return PluginManager::Status::crashed;
    if (s == "timeout") return PluginManager::Status::timedOut;
    if (s == "failed") return PluginManager::Status::failed;
    return PluginManager::Status::pending;
}
String statusKey (PluginManager::Status s)
{
    switch (s)
    {
        case PluginManager::Status::ok: return "ok";
        case PluginManager::Status::needsBridge: return "bridge";
        case PluginManager::Status::crashed: return "crashed";
        case PluginManager::Status::timedOut: return "timeout";
        case PluginManager::Status::failed: return "failed";
        default: return "pending";
    }
}
}

//==============================================================================
String PluginManager::Entry::id() const
{
    return described ? desc.createIdentifierString() : "file:" + path;
}

String PluginManager::Entry::formatTag() const
{
    String f = desc.pluginFormatName == "VST3" ? "VST3" : "VST2";
    if (bits == 32) f << " 32-bit";
    return f;
}

PluginManager& PluginManager::get()
{
    static PluginManager m;
    return m;
}

PluginManager::PluginManager() : Thread ("VoxDeck plugin scan") {}

PluginManager::~PluginManager()
{
    cancelPendingUpdate();
    stopThread (4000);
}

File PluginManager::cacheFile() const
{
    if (cacheFileOverride != File()) return cacheFileOverride;
    // test sessions (snapshots, fuzz, menutest...) never touch the real cache
    if (Engine::sessionOverride != File()) return Engine::sessionOverride.getSiblingFile ("plugins-test.xml");
    return File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("plugins.xml");
}

StringArray PluginManager::defaultFolders()
{
    const String pf = "C:\\Program Files", pf86 = "C:\\Program Files (x86)";
    return { pf + "\\Common Files\\VST3",
             pf + "\\VstPlugins",
             pf + "\\Steinberg\\VstPlugins",
             pf + "\\Common Files\\VST2",
             pf + "\\VST Plugins",
             pf86 + "\\Common Files\\VST3",
             pf86 + "\\VstPlugins",
             pf86 + "\\Steinberg\\VstPlugins",
             pf86 + "\\Common Files\\VST2" };
}

int PluginManager::archOf (const File& f)
{
    if (f.isDirectory())
    {
        auto c = f.getChildFile ("Contents");
        if (c.getChildFile ("x86_64-win").isDirectory()) return 64;
        if (c.getChildFile ("x86-win").isDirectory()) return 32;
        return 0;
    }
    FileInputStream in (f);
    if (! in.openedOk()) return 0;
    char mz[2] {};
    if (in.read (mz, 2) != 2 || mz[0] != 'M' || mz[1] != 'Z') return 0;
    in.setPosition (0x3c);
    const int peOff = in.readInt();
    if (peOff <= 0 || peOff > (int) jmin ((int64) 1 << 24, in.getTotalLength())) return 0;
    in.setPosition (peOff + 4);
    const auto machine = (uint16) in.readShort();
    if (machine == 0x8664 || machine == 0xAA64) return 64;
    if (machine == 0x14c) return 32;
    return 0;
}

StringArray PluginManager::listPluginFiles (const StringArray& roots)
{
    StringArray out;
    for (auto& r : roots)
    {
        File root (r);
        if (! root.isDirectory()) continue;
        for (const auto& e : RangedDirectoryIterator (root, true, "*.vst3;*.dll", File::findFilesAndDirectories))
        {
            const auto f = e.getFile();
            const auto p = f.getFullPathName();
            if (f.hasFileExtension ("vst3"))
            {
                if (p.containsIgnoreCase (".vst3\\")) continue;   // the binary inside a bundle: list the bundle only
                out.addIfNotAlreadyThere (p);
            }
            else if (f.hasFileExtension ("dll") && ! e.isDirectory() && ! p.containsIgnoreCase (".vst3\\") && ! p.containsIgnoreCase ("Common Files\\VST3"))
                out.addIfNotAlreadyThere (p);
        }
    }
    out.sortNatural();
    return out;
}

String PluginManager::categorise (const PluginDescription& d)
{
    const auto cat = d.category.toLowerCase();
    const auto text = (d.name + " " + d.descriptiveName + " " + d.manufacturerName).toLowerCase();
    auto any = [] (const String& s, std::initializer_list<const char*> words) { for (auto* w : words) if (s.contains (w)) return true; return false; };
    if (d.isInstrument || any (cat, { "instrument", "synth", "sampler" })) return "Instrument";
    if (any (cat, { "eq" })) return "EQ";
    if (any (cat, { "dynamics", "compressor", "limiter", "gate", "expander" })) return "Dynamics";
    if (any (cat, { "reverb" })) return "Reverb";
    if (any (cat, { "delay" })) return "Delay";
    if (any (cat, { "pitch" })) return "Pitch";
    if (any (cat, { "distortion" })) return "Saturation";
    // name heuristics
    if (any (text, { "de-ess", "deess", "de ess", "pro-ds", "sibil" })) return "Dynamics";
    if (any (text, { " eq", "eq ", "eq-", "equaliz", "equalis", "pro-q", "q3", "q10", "filter", "parametric" }) || text.startsWith ("eq")) return "EQ";
    if (any (text, { "comp", "limit", "gate", "expander", "transient", "dynamic", "pro-c", "pro-l", "pro-g", "maxim", "leveler", "leveller", "loudness", "rider" })) return "Dynamics";
    if (any (text, { "verb", "room", "hall", "plate", "space", "ambien" })) return "Reverb";
    if (any (text, { "delay", "echo" })) return "Delay";
    if (any (text, { "tune", "pitch", "melod", "formant", "harmon", "voice", "vocod", "autotune", "auto-tune" })) return "Pitch";
    if (any (text, { "satur", "distort", "overdrive", "tube", "tape", "crush", "fuzz", "clipper", "decapitator", "saturn" })) return "Saturation";
    if (any (text, { "synth", "piano", "sampler", "drum", "organ", "strings", "bass" })) return "Instrument";
    return "Other";
}

//==============================================================================
void PluginManager::load()
{
    const ScopedLock sl (lock);
    if (loaded) return;
    loaded = true;
    folders = defaultFolders();
    auto xml = parseXML (cacheFile());
    if (xml == nullptr || ! xml->hasTagName ("VOXDECK_PLUGINS")) return;
    if (auto* fs = xml->getChildByName ("FOLDERS"))
    {
        folders.clear();
        for (auto* f : fs->getChildWithTagNameIterator ("FOLDER")) folders.addIfNotAlreadyThere (f->getStringAttribute ("path"));
    }
    if (auto* fv = xml->getChildByName ("FAVOURITES"))
        for (auto* f : fv->getChildWithTagNameIterator ("F")) favourites.addIfNotAlreadyThere (f->getStringAttribute ("id"));
    if (auto* rc = xml->getChildByName ("RECENT"))
        for (auto* r : rc->getChildWithTagNameIterator ("R")) recent[r->getStringAttribute ("id")] = r->getStringAttribute ("t").getLargeIntValue();
    if (auto* fl = xml->getChildByName ("FILES"))
        for (auto* f : fl->getChildWithTagNameIterator ("FILE"))
        {
            FileRecord r;
            r.path = f->getStringAttribute ("path");
            r.modTime = f->getStringAttribute ("mod").getLargeIntValue();
            r.size = f->getStringAttribute ("size").getLargeIntValue();
            r.bits = f->getIntAttribute ("bits", 64);
            r.status = statusFrom (f->getStringAttribute ("status"));
            r.error = f->getStringAttribute ("error");
            files.push_back (r);
        }
    if (auto* pl = xml->getChildByName ("PLUGINS"))
        for (auto* e : pl->getChildWithTagNameIterator ("ENTRY"))
        {
            Entry en;
            en.path = e->getStringAttribute ("path");
            en.bits = e->getIntAttribute ("bits", 64);
            en.described = e->getBoolAttribute ("described", true);
            if (auto* d = e->getChildByName ("PLUGIN")) en.desc.loadFromXml (*d);
            en.category = e->getStringAttribute ("category", categorise (en.desc));
            en.favourite = favourites.contains (en.id());
            if (auto it = recent.find (en.id()); it != recent.end()) en.lastUsed = it->second;
            list.push_back (en);
        }
}

void PluginManager::save()
{
    XmlElement x ("VOXDECK_PLUGINS");
    x.setAttribute ("version", 1);
    {
        const ScopedLock sl (lock);
        auto* fs = x.createNewChildElement ("FOLDERS");
        for (auto& f : folders) fs->createNewChildElement ("FOLDER")->setAttribute ("path", f);
        auto* fv = x.createNewChildElement ("FAVOURITES");
        for (auto& f : favourites) fv->createNewChildElement ("F")->setAttribute ("id", f);
        auto* rc = x.createNewChildElement ("RECENT");
        for (auto& [id, t] : recent) { auto* r = rc->createNewChildElement ("R"); r->setAttribute ("id", id); r->setAttribute ("t", String (t)); }
        auto* fl = x.createNewChildElement ("FILES");
        for (auto& r : files)
        {
            if (r.status == Status::pending) continue;
            auto* f = fl->createNewChildElement ("FILE");
            f->setAttribute ("path", r.path);
            f->setAttribute ("mod", String (r.modTime));
            f->setAttribute ("size", String (r.size));
            f->setAttribute ("bits", r.bits);
            f->setAttribute ("status", statusKey (r.status));
            if (r.error.isNotEmpty()) f->setAttribute ("error", r.error);
        }
        auto* pl = x.createNewChildElement ("PLUGINS");
        for (auto& e : list)
        {
            auto* en = pl->createNewChildElement ("ENTRY");
            en->setAttribute ("path", e.path);
            en->setAttribute ("bits", e.bits);
            en->setAttribute ("category", e.category);
            if (! e.described) en->setAttribute ("described", false);
            en->addChildElement (e.desc.createXml().release());
        }
    }
    auto f = cacheFile();
    f.getParentDirectory().createDirectory();
    x.writeTo (f);
}

StringArray PluginManager::getFolders() const { const ScopedLock sl (lock); return folders; }
void PluginManager::addFolder (const String& f) { { const ScopedLock sl (lock); folders.addIfNotAlreadyThere (f); } save(); sendChangeMessage(); }
void PluginManager::removeFolder (const String& f) { { const ScopedLock sl (lock); folders.removeString (f); } save(); sendChangeMessage(); }

std::vector<PluginManager::Entry> PluginManager::entries() const { const ScopedLock sl (lock); return list; }
std::vector<PluginManager::FileRecord> PluginManager::fileRecords() const { const ScopedLock sl (lock); return files; }
std::vector<PluginManager::FileRecord> PluginManager::problems() const
{
    const ScopedLock sl (lock);
    std::vector<FileRecord> out;
    for (auto& r : files) if (r.isProblem()) out.push_back (r);
    return out;
}
PluginManager::Progress PluginManager::progress() const { const ScopedLock sl (lock); return prog; }

const PluginManager::Entry* PluginManager::findById (const String& id) const
{
    const ScopedLock sl (lock);
    for (auto& e : list) if (e.id() == id) return &e;
    return nullptr;
}

void PluginManager::setFavourite (const String& id, bool on)
{
    {
        const ScopedLock sl (lock);
        if (on) favourites.addIfNotAlreadyThere (id); else favourites.removeString (id);
        for (auto& e : list) if (e.id() == id) e.favourite = on;
    }
    save();
    sendChangeMessage();
}

void PluginManager::markUsed (const String& id)
{
    {
        const ScopedLock sl (lock);
        const auto now = Time::currentTimeMillis();
        recent[id] = now;
        // keep the 12 most recent
        while (recent.size() > 12)
        {
            auto oldest = recent.begin();
            for (auto it = recent.begin(); it != recent.end(); ++it) if (it->second < oldest->second) oldest = it;
            recent.erase (oldest);
        }
        for (auto& e : list) { auto it = recent.find (e.id()); e.lastUsed = it != recent.end() ? it->second : 0; }
    }
    save();
    sendChangeMessage();
}

std::vector<PluginManager::Entry> PluginManager::search (const String& text, const String& category) const
{
    auto tokens = StringArray::fromTokens (text.toLowerCase(), " ", "\"");
    tokens.removeEmptyStrings();
    std::vector<Entry> out;
    {
        const ScopedLock sl (lock);
        for (auto& e : list)
        {
            if (category == "*fav" && ! e.favourite) continue;
            if (category == "*recent" && e.lastUsed == 0) continue;
            if (category.isNotEmpty() && ! category.startsWith ("*") && e.category != category) continue;
            const auto hay = (e.desc.name + " " + e.desc.manufacturerName + " " + e.category + " " + e.formatTag()).toLowerCase();
            bool ok = true;
            for (auto& t : tokens) if (! hay.contains (t)) { ok = false; break; }
            if (ok) out.push_back (e);
        }
    }
    const auto first = tokens.isEmpty() ? String() : tokens[0];
    std::stable_sort (out.begin(), out.end(), [&] (const Entry& a, const Entry& b)
    {
        if (a.favourite != b.favourite) return a.favourite;
        if (category == "*recent" && a.lastUsed != b.lastUsed) return a.lastUsed > b.lastUsed;
        if (first.isNotEmpty())
        {
            const bool pa = a.desc.name.toLowerCase().startsWith (first), pb = b.desc.name.toLowerCase().startsWith (first);
            if (pa != pb) return pa;
        }
        if (a.described != b.described) return a.described;
        return a.desc.name.compareNatural (b.desc.name) < 0;
    });
    return out;
}

//==============================================================================
void PluginManager::scan (bool full)
{
    load();
    {
        const ScopedLock sl (lock);
        folderScanPending = true;
        fullPending = fullPending || full;
    }
    startThreadIfNeeded();
}

void PluginManager::scanFiles (const StringArray& paths)
{
    load();
    {
        const ScopedLock sl (lock);
        for (auto& p : paths)
            if (std::find (queue.begin(), queue.end(), p) == queue.end()) { queue.push_back (p); ++prog.total; }
    }
    startThreadIfNeeded();
}

void PluginManager::retryProblems()
{
    StringArray p;
    for (auto& r : problems()) p.add (r.path);
    if (! p.isEmpty()) scanFiles (p);
}

void PluginManager::startThreadIfNeeded()
{
    {
        const ScopedLock sl (lock);
        if (scanning.load()) return;
        scanning = true;
        if (prog.done >= prog.total) { prog.done = 0; prog.total = (int) queue.size(); }
    }
    stopThread (3000);   // a run that was just finishing
    startThread();
    sendChangeMessage();
}

void PluginManager::waitForScan (int ms)
{
    const auto end = Time::getMillisecondCounter() + (uint32) ms;
    while (scanning.load() && Time::getMillisecondCounter() < end) Thread::sleep (20);
    if (MessageManager::getInstance()->isThisTheMessageThread()) handleUpdateNowIfNeeded();
}

void PluginManager::run()
{
    struct Job { String path; std::unique_ptr<ChildProcess> cp; File out; uint32 started = 0; };
    std::vector<Job> jobs;
    const auto exe = File::getSpecialLocation (File::currentExecutableFile).getFullPathName();
    const auto tmp = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-scan");
    tmp.createDirectory();

    while (! threadShouldExit())
    {
        bool doFolders = false, full = false;
        StringArray roots;
        {
            const ScopedLock sl (lock);
            doFolders = folderScanPending; full = fullPending;
            folderScanPending = fullPending = false;
            roots = folders;
        }
        if (doFolders)
        {
            const auto found = listPluginFiles (roots);
            const ScopedLock sl (lock);
            // forget files that are gone
            files.erase (std::remove_if (files.begin(), files.end(), [&] (const FileRecord& r) { return ! found.contains (r.path) && File::isAbsolutePath (r.path) && ! File (r.path).exists(); }), files.end());
            list.erase (std::remove_if (list.begin(), list.end(), [&] (const Entry& e) { return File::isAbsolutePath (e.path) && ! File (e.path).exists(); }), list.end());
            for (auto& p : found)
            {
                const File f (p);
                const auto mod = f.getLastModificationTime().toMilliseconds();
                const auto size = f.isDirectory() ? (int64) 0 : f.getSize();
                auto it = std::find_if (files.begin(), files.end(), [&] (const FileRecord& r) { return r.path == p; });
                const bool known = it != files.end() && it->modTime == mod && it->size == size && it->status != Status::pending;
                if (known && ! full) continue;   // cached (including blacklisted: those wait for Retry)
                if (std::find (queue.begin(), queue.end(), p) == queue.end()) { queue.push_back (p); ++prog.total; }
            }
        }
        // start child processes
        while ((int) jobs.size() < maxJobs)
        {
            String next;
            {
                const ScopedLock sl (lock);
                if (queue.empty()) break;
                next = queue.front();
                queue.erase (queue.begin());
                prog.current = File::isAbsolutePath (next) ? File (next).getFileNameWithoutExtension() : next;
            }
            Job j;
            j.path = next;
            j.out = tmp.getNonexistentChildFile ("scan", ".xml", false);
            j.cp = std::make_unique<ChildProcess>();
            j.started = Time::getMillisecondCounter();
            if (! j.cp->start (StringArray { exe, "--scan-plugin", next, j.out.getFullPathName() }, 0))
            {
                applyResult (next, -2, false, j.out);
                continue;
            }
            jobs.push_back (std::move (j));
        }
        // collect finished / hung ones
        for (size_t i = 0; i < jobs.size();)
        {
            auto& j = jobs[i];
            if (! j.cp->isRunning())
            {
                applyResult (j.path, (int) j.cp->getExitCode(), false, j.out);
                jobs.erase (jobs.begin() + (long) i);
            }
            else if (Time::getMillisecondCounter() - j.started > (uint32) timeoutMs)
            {
                j.cp->kill();
                applyResult (j.path, -1, true, j.out);
                jobs.erase (jobs.begin() + (long) i);
            }
            else ++i;
        }
        {
            const ScopedLock sl (lock);
            if (jobs.empty() && queue.empty() && ! folderScanPending)
            {
                prog.current = {};
                scanning = false;
                break;
            }
        }
        wait (15);
    }
    for (auto& j : jobs) j.cp->kill();
    scanning = false;
    triggerAsyncUpdate();
}

void PluginManager::applyResult (const String& path, int exitCode, bool timedOut, const File& out)
{
    OwnedArray<PluginDescription> descs;
    bool wrote = false;
    if (auto xml = parseXML (out))
        if ((wrote = xml->hasTagName ("SCAN")))
        for (auto* p : xml->getChildWithTagNameIterator ("PLUGIN"))
        {
            auto d = std::make_unique<PluginDescription>();
            if (d->loadFromXml (*p)) descs.add (d.release());
        }
    out.deleteFile();

    FileRecord rec;
    rec.path = path;
    const File f (File::isAbsolutePath (path) ? path : File::getCurrentWorkingDirectory().getChildFile ("__none__").getFullPathName());
    if (File::isAbsolutePath (path))
    {
        rec.modTime = f.getLastModificationTime().toMilliseconds();
        rec.size = f.isDirectory() ? 0 : f.getSize();
        rec.bits = archOf (f);
        if (rec.bits == 0) rec.bits = 64;
    }
    // the child writes its result before it shuts down, so a written result counts even if the exit was messy
    if (! descs.isEmpty()) rec.status = Status::ok;
    else if (rec.bits == 32) { rec.status = Status::needsBridge; rec.error = "32-bit plugin: needs the 32-bit bridge"; }
    else if (timedOut) { rec.status = Status::timedOut; rec.error = "Didn't finish loading within " + String (timeoutMs / 1000) + " s (a hidden dialog or a hang)"; }
    else if (wrote) { rec.status = Status::failed; rec.error = "Not a VST / VST3 plugin, or it refused to load"; }
    else if (exitCode == -2) { rec.status = Status::failed; rec.error = "Couldn't start the scanner"; }
    else { rec.status = Status::crashed; rec.error = "Crashed while loading (code 0x" + String::toHexString ((uint32) exitCode).toUpperCase() + ")"; }

    const ScopedLock sl (lock);
    auto it = std::find_if (files.begin(), files.end(), [&] (const FileRecord& r) { return r.path == path; });
    if (it != files.end()) *it = rec; else files.push_back (rec);
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const Entry& e) { return e.path == path; }), list.end());
    for (auto* d : descs)
    {
        Entry e;
        e.desc = *d; e.path = path; e.bits = rec.bits;
        e.category = categorise (*d);
        e.favourite = favourites.contains (e.id());
        if (auto r = recent.find (e.id()); r != recent.end()) e.lastUsed = r->second;
        list.push_back (e);
    }
    if (rec.status == Status::needsBridge)
    {
        // listed (and tagged) so the bridge can pick it up; not loadable on this build
        Entry e;
        e.path = path; e.bits = 32; e.described = false;
        e.desc.name = f.getFileNameWithoutExtension();
        e.desc.descriptiveName = e.desc.name;
        e.desc.pluginFormatName = f.hasFileExtension ("vst3") ? "VST3" : "VST";
        e.desc.fileOrIdentifier = path;
        e.desc.manufacturerName = f.getParentDirectory().getFileName();
        e.category = categorise (e.desc);
        e.favourite = favourites.contains (e.id());
        list.push_back (e);
    }
    ++prog.done;
    triggerAsyncUpdate();
}

void PluginManager::handleAsyncUpdate()
{
    save();
    sendChangeMessage();
}

int PluginManager::runScanChild (const String& path, const File& out)
{
   #if JUCE_WINDOWS
    SetErrorMode (0x0001 | 0x0002 | 0x8000);   // no "stopped working" / missing-file boxes: a crash just ends this process
   #endif
    if (path == "VOXDECK_TEST_CRASH") { volatile int* p = nullptr; *p = 1; }
    if (path == "VOXDECK_TEST_HANG") for (;;) Thread::sleep (1000);
    auto descs = PluginHost::get().describe (path);
    XmlElement x ("SCAN");
    x.setAttribute ("path", path);
    for (auto& d : descs) x.addChildElement (d.createXml().release());
    out.replaceWithText (x.toString());
    return descs.isEmpty() ? 2 : 0;
}

//==============================================================================
// UI
namespace
{
Font uiF (float h, bool bold = false) { return Style::font (h, bold); }

void tabKey (TextButton& b)
{
    b.getProperties().set ("tab", true);
    b.setColour (TextButton::buttonOnColourId, Theme::accent);
    b.setClickingTogglesState (false);
}

void paintTag (Graphics& g, Rectangle<float> r, const String& t, Colour c)
{
    g.setColour (c.withAlpha (0.14f));
    g.fillRoundedRectangle (r, 2.5f);
    g.setColour (c.withAlpha (0.6f));
    g.drawRoundedRectangle (r, 2.5f, 1.0f);
    g.setColour (c.brighter (0.3f));
    g.setFont (uiF (r.getHeight() * 0.68f, true));
    g.drawText (t, r, Justification::centred);
}

class PMWindow;
std::unique_ptr<PMWindow> pmWindow;

// ---------------------------------------------------------------- manager window content
class ManagerComp : public Component, private TableListBoxModel, private ChangeListener, private Timer
{
public:
    std::function<void (const PluginDescription&)> onAdd;

    ManagerComp()
    {
        auto& pm = PluginManager::get();
        pm.load();
        pm.addChangeListener (this);

        title.setText ("PLUGIN MANAGER", dontSendNotification);
        for (auto* b : { &addFolder, &removeFolder, &rescan, &fullRescan, &retryAll, &addKey, &retryOne })
            addAndMakeVisible (b);
        addFolder.onClick = [this]
        {
            chooser = std::make_shared<FileChooser> ("Add a plugin folder", File ("C:\\Program Files"));
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories, [this] (const FileChooser& c)
            {
                if (c.getResult().isDirectory()) { PluginManager::get().addFolder (c.getResult().getFullPathName()); PluginManager::get().scan(); }
            });
        };
        removeFolder.onClick = [this]
        {
            const auto f = PluginManager::get().getFolders();
            if (isPositiveAndBelow (selFolder, f.size())) PluginManager::get().removeFolder (f[selFolder]);
            selFolder = -1;
        };
        rescan.setColour (TextButton::buttonOnColourId, Theme::accent);
        rescan.onClick = [] { PluginManager::get().scan (false); };
        fullRescan.onClick = [] { PluginManager::get().scan (true); };
        retryAll.onClick = [] { PluginManager::get().retryProblems(); };
        retryOne.onClick = [this]
        {
            auto p = PluginManager::get().problems();
            if (isPositiveAndBelow (selProblem, (int) p.size())) PluginManager::get().retry (p[(size_t) selProblem].path);
        };
        addKey.setColour (TextButton::buttonOnColourId, Theme::accent);
        addKey.onClick = [this] { addSelected(); };
        rescan.setTooltip ("Scan the folders for new or changed plugins");
        fullRescan.setTooltip ("Scan every plugin again (slower)");
        retryAll.setTooltip ("Try the plugins that crashed or timed out again");

        search.setTextToShowWhenEmpty ("Search plugins, makers, categories...", Theme::dim);
        search.setFont (uiF (14.0f));
        search.onTextChange = [this] { refresh(); };
        search.onReturnKey = [this] { addSelected(); };
        addAndMakeVisible (search);

        const StringArray cats { "ALL", String (CharPointer_UTF8 (star())) + " FAVS", "RECENT", "EQ", "DYNAMICS", "REVERB", "DELAY", "PITCH", "SATURATION", "OTHER" };
        for (int i = 0; i < cats.size(); ++i)
        {
            auto* b = catKeys.add (new TextButton (cats[i]));
            tabKey (*b);
            b->onClick = [this, i] { category = i; refresh(); };
            addAndMakeVisible (b);
        }

        table.setModel (this);
        table.setRowHeight (24);
        table.setColour (ListBox::backgroundColourId, Theme::well);
        table.setColour (ListBox::outlineColourId, Colours::black);
        table.setOutlineThickness (1);
        auto& h = table.getHeader();
        h.addColumn (String (CharPointer_UTF8 (star())), 1, 30, 30, 30, TableHeaderComponent::notResizableOrSortable);
        h.addColumn ("NAME", 2, 280, 120, 600);
        h.addColumn ("MAKER", 3, 170, 80, 400);
        h.addColumn ("FORMAT", 4, 100, 70, 160);
        h.addColumn ("CATEGORY", 5, 110, 70, 200);
        h.setSortColumnId (2, true);
        addAndMakeVisible (table);
        refresh();
        startTimerHz (8);
        setSize (1000, 640);
    }
    ~ManagerComp() override { PluginManager::get().removeChangeListener (this); }

    void refresh()
    {
        static const StringArray keys { "", "*fav", "*recent", "EQ", "Dynamics", "Reverb", "Delay", "Pitch", "Saturation", "Other" };
        rows = PluginManager::get().search (search.getText(), keys[category]);
        const int col = table.getHeader().getSortColumnId();
        const bool fwd = table.getHeader().isSortedForwards();
        if (col >= 3)
            std::stable_sort (rows.begin(), rows.end(), [col, fwd] (const PluginManager::Entry& a, const PluginManager::Entry& b)
            {
                const String& x = col == 3 ? a.desc.manufacturerName : col == 4 ? a.formatTag() : a.category;
                const String& y = col == 3 ? b.desc.manufacturerName : col == 4 ? b.formatTag() : b.category;
                const int c = x.compareNatural (y);
                return fwd ? c < 0 : c > 0;
            });
        else if (col == 2 && ! fwd) std::reverse (rows.begin(), rows.end());
        for (int i = 0; i < catKeys.size(); ++i) catKeys[i]->setToggleState (i == category, dontSendNotification);
        table.updateContent();
        table.repaint();
        problemsCache = PluginManager::get().problems();
        foldersCache = PluginManager::get().getFolders();
        addKey.setEnabled (onAdd != nullptr);
        addKey.setVisible (onAdd != nullptr);
        repaint();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (Theme::bg);
        Style::surface (g, getLocalBounds().toFloat(), 4.0f, Theme::panel, false);
        // header strip
        auto h = headerArea.toFloat();
        Style::brushed (g, h);
        g.setColour (Colours::black.withAlpha (0.8f)); g.drawHorizontalLine ((int) h.getBottom() - 1, h.getX(), h.getRight());
        auto hr = headerArea.reduced (14, 0);
        g.setFont (Style::display (17.0f));
        g.setColour (Theme::text);
        g.drawText ("FIND PLUGINS", hr.removeFromLeft (170), Justification::centredLeft);
        // scan status: LED, text, progress bar
        auto& pm = PluginManager::get();
        const auto pr = pm.progress();
        auto st = statusArea.toFloat();
        Style::well (g, st, 4.0f);
        auto in = st.reduced (8.0f, 5.0f);
        const bool busy = pm.isScanning();
        Style::led (g, in.removeFromLeft (10.0f).withSizeKeepingCentre (9.0f, 9.0f), busy ? Theme::accent2 : Theme::good, busy ? (0.5f + 0.5f * std::sin ((float) Time::getMillisecondCounter() * 0.01f)) : 1.0f);
        in.removeFromLeft (8.0f);
        const auto all = pm.entries();
        int n32 = 0; for (auto& e : all) if (e.bits == 32) ++n32;
        String text = busy ? "Scanning " + String (pr.done) + " / " + String (jmax (pr.done, pr.total)) + (pr.current.isNotEmpty() ? ":  " + pr.current : String())
                           : String ((int) all.size()) + " plugins" + (n32 > 0 ? "  (" + String (n32) + " 32-bit)" : String()) + "   " + String ((int) problemsCache.size()) + " blocked";
        g.setColour (Theme::text); g.setFont (uiF (12.0f, true));
        auto barR = in.removeFromRight (jmin (220.0f, in.getWidth() * 0.4f)).withSizeKeepingCentre (jmin (220.0f, in.getWidth() * 0.4f), 8.0f);
        g.drawFittedText (text, in.toNearestInt(), Justification::centredLeft, 1, 0.8f);
        if (busy && pr.total > 0)
        {
            g.setColour (Colours::black.withAlpha (0.7f)); g.fillRoundedRectangle (barR, 2.0f);
            g.setColour (Theme::accent2);
            g.fillRoundedRectangle (barR.withWidth (barR.getWidth() * jlimit (0.0f, 1.0f, (float) pr.done / (float) pr.total)), 2.0f);
        }
        // left column: folders + blocked
        section (g, folderArea, "SCAN FOLDERS");
        section (g, problemArea, "BLOCKED (CRASHED / TIMED OUT)");
        auto fr = folderList.toFloat();
        Style::well (g, fr, 4.0f);
        {
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (folderList.reduced (2));
            const float rh = 22.0f;
            for (int i = 0; i < foldersCache.size(); ++i)
            {
                auto row = Rectangle<float> (fr.getX() + 2.0f, fr.getY() + 3.0f + i * rh, fr.getWidth() - 4.0f, rh);
                if (row.getY() > fr.getBottom()) break;
                if (i == selFolder) { g.setColour (Theme::accent.withAlpha (0.18f)); g.fillRect (row); }
                const bool exists = File (foldersCache[i]).isDirectory();
                Style::led (g, row.removeFromLeft (16.0f).withSizeKeepingCentre (7.0f, 7.0f), exists ? Theme::good : Theme::dim, exists ? 1.0f : 0.15f);
                g.setColour (exists ? Theme::text : Theme::dim);
                g.setFont (uiF (11.5f));
                g.drawFittedText (foldersCache[i].replace ("C:\\", ""), row.toNearestInt().withTrimmedRight (4), Justification::centredLeft, 1, 0.6f);
            }
        }
        auto pa = problemList.toFloat();
        Style::well (g, pa, 4.0f);
        {
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (problemList.reduced (2));
            const float rh = 34.0f;
            if (problemsCache.empty())
            {
                g.setColour (Theme::dim); g.setFont (uiF (11.5f));
                g.drawFittedText ("Nothing blocked. Plugins that crash or hang while being scanned show up here, so they can't take VoxDeck down.", problemList.reduced (10), Justification::centredTop, 4);
            }
            for (int i = 0; i < (int) problemsCache.size(); ++i)
            {
                auto row = Rectangle<float> (pa.getX() + 2.0f, pa.getY() + 3.0f + i * rh, pa.getWidth() - 4.0f, rh);
                if (row.getY() > pa.getBottom()) break;
                if (i == selProblem) { g.setColour (Theme::danger.withAlpha (0.15f)); g.fillRect (row); }
                const auto& r = problemsCache[(size_t) i];
                Style::led (g, row.removeFromLeft (16.0f).withSizeKeepingCentre (7.0f, 7.0f), r.status == PluginManager::Status::timedOut ? Theme::warn : Theme::danger, 1.0f);
                g.setColour (Theme::text); g.setFont (uiF (11.5f, true));
                g.drawFittedText (File::isAbsolutePath (r.path) ? File (r.path).getFileName() : r.path, row.removeFromTop (17.0f).toNearestInt(), Justification::centredLeft, 1, 0.7f);
                g.setColour (Theme::dim); g.setFont (uiF (10.0f));
                g.drawFittedText (statusText (r.status) + ": " + r.error, row.toNearestInt(), Justification::centredLeft, 1, 0.7f);
            }
        }
        if (! Theme::classic())
        {
            Style::screw (g, { 8.0f, (float) getHeight() - 8.0f }, 3.0f, 0.5f);
            Style::screw (g, { (float) getWidth() - 8.0f, (float) getHeight() - 8.0f }, 3.0f, 2.1f);
        }
    }

    void paintOverChildren (Graphics& g) override
    {
        if (rows.empty())
        {
            g.setColour (Theme::dim); g.setFont (uiF (13.0f));
            const String msg = PluginManager::get().isScanning() ? "Looking for plugins..." : search.getText().isNotEmpty() ? "No plugin matches \"" + search.getText() + "\""
                             : "No plugins found yet. Press RESCAN, or ADD FOLDER... if yours live somewhere else.";
            g.drawFittedText (msg, table.getBounds().reduced (30, 60), Justification::centredTop, 3);
        }
    }

    void section (Graphics& g, Rectangle<int> r, const String& t)
    {
        auto rf = r.toFloat();
        g.setColour (Colours::black.withAlpha (0.35f)); g.drawRoundedRectangle (rf.translated (0.0f, 1.0f), 4.0f, 1.0f);
        g.setColour (Colours::white.withAlpha (0.06f)); g.drawRoundedRectangle (rf, 4.0f, 1.0f);
        auto f = Style::display (9.5f);
        const float tw = GlyphArrangement::getStringWidth (f, t) * 1.12f + 12.0f;
        auto tr = Rectangle<float> (rf.getX() + 10.0f, rf.getY() - 6.0f, tw, 12.0f);
        g.setColour (Theme::tone (Theme::panel)); g.fillRect (tr);
        Style::engraved (g, t, tr.toNearestInt(), Justification::centred, 9.5f, Theme::dim.brighter (0.15f));
    }

    void resized() override
    {
        auto r = getLocalBounds();
        headerArea = r.removeFromTop (44);
        auto hr = headerArea.reduced (12, 9);
        hr.removeFromLeft (170);
        fullRescan.setBounds (hr.removeFromRight (104));
        hr.removeFromRight (4);
        rescan.setBounds (hr.removeFromRight (84));
        hr.removeFromRight (10);
        statusArea = hr;
        r = r.reduced (12, 12);
        auto left = r.removeFromLeft (270);
        r.removeFromLeft (12);
        folderArea = left.removeFromTop (left.getHeight() / 2 - 6);
        left.removeFromTop (14);
        problemArea = left;
        {
            auto fa = folderArea.reduced (8, 12);
            auto keys = fa.removeFromBottom (26);
            addFolder.setBounds (keys.removeFromLeft (keys.getWidth() / 2 - 3));
            keys.removeFromLeft (6);
            removeFolder.setBounds (keys);
            fa.removeFromBottom (6);
            folderList = fa;
        }
        {
            auto pa = problemArea.reduced (8, 12);
            auto keys = pa.removeFromBottom (26);
            retryOne.setBounds (keys.removeFromLeft (keys.getWidth() / 2 - 3));
            keys.removeFromLeft (6);
            retryAll.setBounds (keys);
            pa.removeFromBottom (6);
            problemList = pa;
        }
        auto top = r.removeFromTop (28);
        if (onAdd) { addKey.setBounds (top.removeFromRight (150)); top.removeFromRight (8); }
        search.setBounds (top);
        r.removeFromTop (8);
        auto tabs = r.removeFromTop (26);
        const int tw = tabs.getWidth() / catKeys.size();
        for (auto* b : catKeys) b->setBounds (tabs.removeFromLeft (tw));
        r.removeFromTop (6);
        table.setBounds (r);
        const int fixed = 30 + 100 + 110 + 20;
        table.getHeader().setColumnWidth (2, jmax (120, (r.getWidth() - fixed) * 6 / 10));
        table.getHeader().setColumnWidth (3, jmax (80, (r.getWidth() - fixed) * 4 / 10));
    }

    void mouseDown (const MouseEvent& e) override
    {
        if (folderList.contains (e.getPosition()))
        {
            selFolder = (int) ((e.position.y - folderList.getY() - 3.0f) / 22.0f);
            repaint (folderArea);
        }
        else if (problemList.contains (e.getPosition()))
        {
            selProblem = (int) ((e.position.y - problemList.getY() - 3.0f) / 34.0f);
            repaint (problemArea);
        }
    }

private:
    int getNumRows() override { return (int) rows.size(); }
    void paintRowBackground (Graphics& g, int row, int w, int h, bool selected) override
    {
        g.setColour (selected ? Theme::accent.withAlpha (0.2f) : (row & 1) ? Colours::white.withAlpha (0.025f) : Colours::transparentBlack);
        g.fillRect (0, 0, w, h);
        if (isPositiveAndBelow (row, (int) rows.size()) && ! rows[(size_t) row].described)
        {
            g.setColour (Colours::black.withAlpha (0.25f));
            g.fillRect (0, 0, w, h);
        }
    }
    void paintCell (Graphics& g, int row, int col, int w, int h, bool) override
    {
        if (! isPositiveAndBelow (row, (int) rows.size())) return;
        const auto& e = rows[(size_t) row];
        auto r = Rectangle<int> (0, 0, w, h).reduced (6, 0);
        switch (col)
        {
            case 1:
                g.setFont (uiF (15.0f));
                g.setColour (e.favourite ? Theme::accent2 : Theme::dim.withAlpha (0.5f));
                g.drawText (String (CharPointer_UTF8 (e.favourite ? star() : hollowStar())), Rectangle<int> (0, 0, w, h), Justification::centred);
                break;
            case 2:
                g.setFont (uiF (13.0f, true)); g.setColour (e.described ? Theme::text : Theme::dim);
                g.drawFittedText (e.desc.name, r, Justification::centredLeft, 1, 0.8f);
                break;
            case 3:
                g.setFont (uiF (12.0f)); g.setColour (Theme::dim);
                g.drawFittedText (e.desc.manufacturerName, r, Justification::centredLeft, 1, 0.8f);
                break;
            case 4:
                paintTag (g, r.toFloat().withSizeKeepingCentre (jmin ((float) r.getWidth(), e.bits == 32 ? 86.0f : 44.0f), 16.0f).withX ((float) r.getX()),
                          e.formatTag(), e.bits == 32 ? Theme::warn : e.desc.pluginFormatName == "VST3" ? Theme::accent : Theme::accent2);
                break;
            case 5:
                g.setFont (uiF (12.0f)); g.setColour (Theme::dim.brighter (0.2f));
                g.drawFittedText (e.category, r, Justification::centredLeft, 1, 0.8f);
                break;
            default: break;
        }
    }
    void cellClicked (int row, int col, const MouseEvent&) override
    {
        if (col == 1 && isPositiveAndBelow (row, (int) rows.size()))
            PluginManager::get().setFavourite (rows[(size_t) row].id(), ! rows[(size_t) row].favourite);
    }
    void cellDoubleClicked (int row, int col, const MouseEvent&) override { if (col != 1) { table.selectRow (row); addSelected(); } }
    void sortOrderChanged (int, bool) override { refresh(); }
    String getCellTooltip (int row, int) override
    {
        if (! isPositiveAndBelow (row, (int) rows.size())) return {};
        const auto& e = rows[(size_t) row];
        return e.path + (e.described ? String() : "\n32-bit: can't load without the 32-bit bridge");
    }

    void addSelected()
    {
        const int r = table.getSelectedRow();
        if (onAdd == nullptr || ! isPositiveAndBelow (r, (int) rows.size()) || ! rows[(size_t) r].described) return;
        PluginManager::get().markUsed (rows[(size_t) r].id());
        onAdd (rows[(size_t) r].desc);
    }

    void changeListenerCallback (ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override { if (PluginManager::get().isScanning()) repaint (statusArea); }

    Label title;
    TextButton addFolder { "ADD FOLDER..." }, removeFolder { "REMOVE" }, rescan { "RESCAN" }, fullRescan { "FULL RESCAN" },
               retryAll { "RETRY ALL" }, retryOne { "RETRY" }, addKey { "ADD TO INSERT" };
    TextEditor search;
    OwnedArray<TextButton> catKeys;
    TableListBox table;
    std::vector<PluginManager::Entry> rows;
    std::vector<PluginManager::FileRecord> problemsCache;
    StringArray foldersCache;
    int category = 0, selFolder = -1, selProblem = -1;
    Rectangle<int> headerArea, statusArea, folderArea, problemArea, folderList, problemList;
    std::shared_ptr<FileChooser> chooser;
};

class PMWindow : public DocumentWindow
{
public:
    PMWindow (Component* centreOver, std::function<void (const PluginDescription&)> onAdd)
        : DocumentWindow ("VoxDeck - Plugin Manager", Theme::panel, DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (30);
        setColour (DocumentWindow::textColourId, Theme::text);
        auto* c = new ManagerComp();
        c->onAdd = std::move (onAdd);
        c->refresh();
        setContentOwned (c, true);
        setResizable (true, false);
        setResizeLimits (760, 460, 2400, 1600);
        if (centreOver != nullptr && centreOver->isShowing()) centreAroundComponent (centreOver, getWidth(), getHeight());
        else centreWithSize (getWidth(), getHeight());
        setVisible (true);
        toFront (true);
    }
    void closeButtonPressed() override { MessageManager::callAsync ([] { pmWindow.reset(); }); }
    bool keyPressed (const KeyPress& k) override { if (k == KeyPress::escapeKey) { closeButtonPressed(); return true; } return DocumentWindow::keyPressed (k); }
    WindowControlKind findControlAtPoint (Point<float> p) const override
    {
        if (auto k = Style::frameKeyAt (*this, p)) return *k;
        return DocumentWindow::findControlAtPoint (p);
    }
};

// ---------------------------------------------------------------- picker
class Picker : public Component, private ListBoxModel, private ChangeListener
{
public:
    std::function<void (const PluginDescription&)> onPlugin;
    std::function<void (const String&)> onVx;

    struct Row { int kind = 0; String text, sub, vx; PluginManager::Entry e; };   // kind 0 header, 1 vx, 2 plugin

    struct Search : TextEditor
    {
        Picker& owner;
        explicit Search (Picker& p) : owner (p) {}
        bool keyPressed (const KeyPress& k) override
        {
            if (k == KeyPress::upKey) { owner.moveSel (-1); return true; }
            if (k == KeyPress::downKey) { owner.moveSel (1); return true; }
            if (k == KeyPress::escapeKey) { owner.dismiss(); return true; }
            return TextEditor::keyPressed (k);
        }
    } search { *this };

    Picker()
    {
        auto& pm = PluginManager::get();
        pm.load();
        pm.addChangeListener (this);
        if (! pm.hasCache() && ! pm.isScanning() && Engine::sessionOverride == File()) pm.scan();   // first use: find what's installed (not in test sessions)
        search.setTextToShowWhenEmpty ("Type to search plugins...", Theme::dim);
        search.setFont (uiF (14.0f));
        search.onTextChange = [this] { refresh(); };
        search.onReturnKey = [this] { pick (list.getSelectedRow()); };
        addAndMakeVisible (search);
        list.setModel (this);
        list.setRowHeight (26);
        list.setColour (ListBox::backgroundColourId, Theme::well);
        addAndMakeVisible (list);
        for (auto* b : { &find, &browse }) addAndMakeVisible (b);
        find.setTooltip ("Plugin manager: scan folders, add a folder, favourites, retry blocked plugins");
        find.onClick = [this]
        {
            auto cb = onPlugin;
            auto* top = getTopLevelComponent();
            dismiss();
            showPluginManager (top, cb);
        };
        browse.onClick = [this]
        {
            chooser = std::make_shared<FileChooser> ("Choose a plugin", File ("C:\\Program Files\\Common Files\\VST3"), "*.vst3;*.dll");
            auto cb = onPlugin;
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectDirectories,
                                  [cb, keep = chooser] (const FileChooser& c)
            {
                const auto f = c.getResult();
                if (f == File()) return;
                // scanned in a child process like everything else, then added
                auto& m = PluginManager::get();
                m.scanFiles ({ f.getFullPathName() });
                auto path = f.getFullPathName();
                std::shared_ptr<std::function<void()>> poll = std::make_shared<std::function<void()>>();
                *poll = [cb, path, poll, tries = 0] () mutable
                {
                    auto& pm = PluginManager::get();
                    if (pm.isScanning() && ++tries < 800) { Timer::callAfterDelay (100, *poll); return; }
                    for (auto& e : pm.entries())
                        if (e.path == path && e.described) { pm.markUsed (e.id()); if (cb) cb (e.desc); return; }
                    String why = "Not a 64-bit VST / VST3 plugin, or it failed to open.";
                    for (auto& r : pm.fileRecords()) if (r.path == path && r.error.isNotEmpty()) why = r.error;
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Couldn't load", path + "\n\n" + why);
                };
                Timer::callAfterDelay (150, *poll);
            });
            dismiss();
        };
        refresh();
        setSize (400, 500);
    }
    ~Picker() override { PluginManager::get().removeChangeListener (this); }

    void dismiss() { if (auto* b = findParentComponentOfClass<CallOutBox>()) b->dismiss(); }
    void moveSel (int d)
    {
        int r = list.getSelectedRow() + d;
        while (isPositiveAndBelow (r, (int) rows.size()) && rows[(size_t) r].kind == 0) r += d;
        if (isPositiveAndBelow (r, (int) rows.size())) { list.selectRow (r); list.scrollToEnsureRowIsOnscreen (r); }
    }

    void refresh()
    {
        rows.clear();
        auto& pm = PluginManager::get();
        const auto q = search.getText().trim();
        auto found = pm.search (q);
        // VoxDeck's own effects (always available)
        std::vector<Row> vx;
        auto toks = StringArray::fromTokens (q.toLowerCase(), " ", ""); toks.removeEmptyStrings();
        for (auto& i : vx::catalogue())
        {
            const auto hay = (i.name + " " + i.blurb + " " + i.category + " voxdeck builtin").toLowerCase();
            bool ok = true; for (auto& t : toks) if (! hay.contains (t)) { ok = false; break; }
            if (ok) vx.push_back ({ 1, i.name, i.category, i.id, {} });
        }
        std::vector<Row> favs, rec, all;
        std::vector<PluginManager::Entry> recents;
        for (auto& e : found)
        {
            if (e.favourite) favs.push_back ({ 2, e.desc.name, e.desc.manufacturerName, {}, e });
            else { all.push_back ({ 2, e.desc.name, e.desc.manufacturerName, {}, e }); if (e.lastUsed > 0) recents.push_back (e); }
        }
        std::sort (recents.begin(), recents.end(), [] (auto& a, auto& b) { return a.lastUsed > b.lastUsed; });
        for (size_t i = 0; i < recents.size() && i < 5; ++i) rec.push_back ({ 2, recents[i].desc.name, recents[i].desc.manufacturerName, {}, recents[i] });
        auto section = [this] (const String& title, std::vector<Row>& v) { if (v.empty()) return; rows.push_back ({ 0, title, {}, {}, {} }); rows.insert (rows.end(), v.begin(), v.end()); };
        section (String (CharPointer_UTF8 (star())) + "  FAVOURITES", favs);
        if (q.isEmpty()) section ("RECENTLY USED", rec);
        if (q.isNotEmpty()) section ("VOXDECK FX", vx);
        section (q.isEmpty() ? "ALL PLUGINS" : "PLUGINS", all);
        if (q.isEmpty()) section ("VOXDECK FX", vx);
        list.updateContent();
        int first = -1;
        for (int i = 0; i < (int) rows.size(); ++i) if (rows[(size_t) i].kind != 0 && (rows[(size_t) i].kind == 1 || rows[(size_t) i].e.described)) { first = i; break; }
        if (first >= 0) list.selectRow (first); else list.deselectAllRows();
        repaint();
    }

    void paint (Graphics& g) override
    {
        auto f = footer.toFloat();
        auto& pm = PluginManager::get();
        g.setColour (Theme::dim); g.setFont (uiF (11.0f, true));
        const auto pr = pm.progress();
        const String s = pm.isScanning() ? "Scanning " + String (pr.done) + " / " + String (jmax (pr.done, pr.total)) + "..." : String ((int) pm.entries().size()) + " plugins";
        g.drawText (s, f.removeFromTop (16.0f), Justification::centredLeft);
    }
    void paintOverChildren (Graphics& g) override
    {
        if (rows.empty())
        {
            g.setColour (Theme::dim); g.setFont (uiF (13.0f));
            g.drawFittedText ("Nothing matches. Try another word, or FIND PLUGINS... to scan your folders.", list.getBounds().reduced (24), Justification::centred, 3);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (4);
        search.setBounds (r.removeFromTop (30));
        r.removeFromTop (6);
        auto bottom = r.removeFromBottom (48);
        footer = bottom;
        auto keys = bottom.removeFromBottom (28);
        find.setBounds (keys.removeFromLeft (keys.getWidth() / 2 - 3));
        keys.removeFromLeft (6);
        browse.setBounds (keys);
        r.removeFromBottom (4);
        list.setBounds (r);
    }
    void visibilityChanged() override { if (isShowing()) search.grabKeyboardFocus(); }
    void parentHierarchyChanged() override { if (isShowing()) search.grabKeyboardFocus(); }

private:
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int i, Graphics& g, int w, int h, bool selected) override
    {
        if (! isPositiveAndBelow (i, (int) rows.size())) return;
        const auto& row = rows[(size_t) i];
        auto r = Rectangle<float> (0, 0, (float) w, (float) h);
        if (row.kind == 0)
        {
            g.setColour (Colours::black.withAlpha (0.35f)); g.fillRect (r);
            Style::engraved (g, row.text, r.reduced (8.0f, 0.0f).toNearestInt(), Justification::centredLeft, 9.5f, Theme::dim.brighter (0.2f));
            return;
        }
        const bool usable = row.kind == 1 || row.e.described;
        if (selected) { g.setColour (Theme::accent.withAlpha (0.22f)); g.fillRect (r); g.setColour (Theme::accent); g.fillRect (r.withWidth (2.0f)); }
        auto in = r.reduced (8.0f, 0.0f);
        // star (plugins) or the VX badge
        auto lead = in.removeFromLeft (20.0f);
        if (row.kind == 2)
        {
            g.setFont (uiF (14.0f));
            g.setColour (row.e.favourite ? Theme::accent2 : Theme::dim.withAlpha (0.45f));
            g.drawText (String (CharPointer_UTF8 (row.e.favourite ? star() : hollowStar())), lead, Justification::centredLeft);
        }
        else
        {
            g.setFont (Style::display (10.0f)); g.setColour (Theme::accent);
            g.drawText ("VX", lead, Justification::centredLeft);
        }
        auto tagR = in.removeFromRight (row.kind == 1 ? 70.0f : row.e.bits == 32 ? 78.0f : 40.0f).withSizeKeepingCentre (row.kind == 1 ? 70.0f : row.e.bits == 32 ? 78.0f : 40.0f, 15.0f);
        if (row.kind == 1) paintTag (g, tagR, row.sub.toUpperCase(), Theme::accent);
        else paintTag (g, tagR, row.e.formatTag(), row.e.bits == 32 ? Theme::warn : row.e.desc.pluginFormatName == "VST3" ? Theme::accent : Theme::accent2);
        in.removeFromRight (6.0f);
        g.setFont (uiF (13.0f, true)); g.setColour (usable ? Theme::text : Theme::dim);
        const float nameW = jmin (in.getWidth() * 0.7f, GlyphArrangement::getStringWidth (g.getCurrentFont(), row.text) + 6.0f);
        g.drawFittedText (row.text, in.removeFromLeft (nameW).toNearestInt(), Justification::centredLeft, 1, 0.8f);
        g.setFont (uiF (11.5f)); g.setColour (Theme::dim);
        g.drawFittedText (row.kind == 2 ? row.sub : String(), in.toNearestInt(), Justification::centredLeft, 1, 0.8f);
    }
    void listBoxItemClicked (int row, const MouseEvent& e) override
    {
        if (! isPositiveAndBelow (row, (int) rows.size())) return;
        const auto& r = rows[(size_t) row];
        if (r.kind == 2 && e.x < 30) { PluginManager::get().setFavourite (r.e.id(), ! r.e.favourite); return; }
    }
    void listBoxItemDoubleClicked (int row, const MouseEvent&) override { pick (row); }
    void returnKeyPressed (int row) override { pick (row); }
    String getTooltipForRow (int row) override
    {
        if (! isPositiveAndBelow (row, (int) rows.size())) return {};
        const auto& r = rows[(size_t) row];
        if (r.kind == 1) for (auto& i : vx::catalogue()) if (i.id == r.vx) return i.blurb;
        if (r.kind == 2) return r.e.path + (r.e.described ? String() : "\n32-bit: needs the 32-bit bridge");
        return {};
    }
    void pick (int row)
    {
        if (! isPositiveAndBelow (row, (int) rows.size())) return;
        const auto r = rows[(size_t) row];
        if (r.kind == 1) { auto cb = onVx; dismiss(); if (cb) cb (r.vx); }
        else if (r.kind == 2 && r.e.described) { PluginManager::get().markUsed (r.e.id()); auto cb = onPlugin; dismiss(); if (cb) cb (r.e.desc); }
    }
    void changeListenerCallback (ChangeBroadcaster*) override
    {
        const int sel = list.getSelectedRow();
        refresh();
        if (sel >= 0 && sel < (int) rows.size()) list.selectRow (sel);
    }

    ListBox list;
    std::vector<Row> rows;
    TextButton find { "FIND PLUGINS..." }, browse { "BROWSE FILE..." };
    Rectangle<int> footer;
    std::shared_ptr<FileChooser> chooser;
};
}

void showPluginManager (Component* centreOver, std::function<void (const PluginDescription&)> onAdd)
{
    if (pmWindow != nullptr) { pmWindow->toFront (true); return; }
    pmWindow = std::make_unique<PMWindow> (centreOver, std::move (onAdd));
}

void showPluginPicker (Component& anchor, std::function<void (const PluginDescription&)> onPlugin, std::function<void (const String&)> onVx)
{
    auto p = std::make_unique<Picker>();
    p->onPlugin = std::move (onPlugin);
    p->onVx = std::move (onVx);
    auto& box = CallOutBox::launchAsynchronously (std::move (p), anchor.getScreenBounds(), nullptr);
    box.setDismissalMouseClicksAreAlwaysConsumed (true);
}

void showVxMenu (Component& anchor, std::function<void (const String&)> onVx, std::function<void()> onEffector,
                 std::function<void (PopupMenu&)> extend, std::function<void (int)> onOther)
{
    PopupMenu m;
    m.addSectionHeader ("VoxDeck FX  (built in, no plugins needed)");
    String lastCat;
    const auto& cat = vx::catalogue();
    for (int i = 0; i < (int) cat.size(); ++i)
    {
        if (cat[(size_t) i].category != lastCat && i > 0) m.addSeparator();
        lastCat = cat[(size_t) i].category;
        PopupMenu::Item it (cat[(size_t) i].name);
        it.itemID = i + 1;
        it.shortcutKeyDescription = cat[(size_t) i].category;
        m.addItem (it);
    }
    m.addSeparator();
    PopupMenu::Item eff ("Effector  (FL-style multi-effect)");
    eff.itemID = 1000;
    m.addItem (eff);
    if (extend) { m.addSeparator(); extend (m); }
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&anchor), [onVx, onEffector, onOther] (int r)
    {
        const auto& c = vx::catalogue();
        if (r == 1000) { if (onEffector) onEffector(); }
        else if (r >= 1 && r <= (int) c.size() && onVx) onVx (c[(size_t) (r - 1)].id);
        else if (r >= 4900 && onOther) onOther (r);
    });
}

Image renderPluginManager (int w, int h)
{
    ManagerComp c;
    c.onAdd = [] (const PluginDescription&) {};
    c.setSize (w, h);
    c.refresh();
    return c.createComponentSnapshot (c.getLocalBounds());
}

Image renderPluginPicker (const String& text)
{
    Picker p;
    p.search.setText (text, true);
    p.refresh();
    Image img (Image::ARGB, p.getWidth() + 24, p.getHeight() + 24, true);
    {
        Graphics g (img);
        g.fillAll (Theme::panel2);
        auto sub = p.createComponentSnapshot (p.getLocalBounds());
        g.drawImageAt (sub, 12, 12);
    }
    return img;
}
