#pragma once
#include <JuceHeader.h>
#include <functional>
#include <vector>

// Easy VST finder: scan folders, a crash-safe background scanner (each file is opened in a child process,
// "VoxDeck.exe --scan-plugin <file> <out.xml>", so a crashing plugin can't take VoxDeck down), a blacklist with
// retry, a cache (%APPDATA%\VoxDeck\plugins.xml), categories, favourites and recently used.
//
// 32-bit plugins are tagged (bits = 32) and listed; on this branch they can't be opened, so their status is
// "needs bridge". With the bridge32 branch merged, PluginHost::describe() routes x86 files to the bridge and the
// same child-process scan describes them normally.
class PluginManager : private juce::Thread, private juce::AsyncUpdater, public juce::ChangeBroadcaster
{
public:
    enum class Status { ok, needsBridge, failed, crashed, timedOut, pending };

    struct FileRecord
    {
        juce::String path;
        juce::int64 modTime = 0, size = 0;
        int bits = 64;
        Status status = Status::pending;
        juce::String error;
        bool isProblem() const { return status == Status::failed || status == Status::crashed || status == Status::timedOut; }
    };

    struct Entry
    {
        juce::PluginDescription desc;
        juce::String path, category;
        int bits = 64;
        bool described = true;     // false: listed from the file only (32-bit without the bridge)
        bool favourite = false;
        juce::int64 lastUsed = 0;
        juce::String id() const;   // stable key for favourites / recents
        juce::String formatTag() const;   // "VST3", "VST2 32-bit"
    };

    static PluginManager& get();
    ~PluginManager() override;

    // where the cache lives (tests point this at a temp file)
    static inline juce::File cacheFileOverride;
    juce::File cacheFile() const;
    static juce::StringArray defaultFolders();

    void load();                        // reads the cache once (later calls do nothing)
    void save();
    bool hasCache() const { return loaded && ! files.empty(); }

    // folders (message thread)
    juce::StringArray getFolders() const;
    void addFolder (const juce::String&);
    void removeFolder (const juce::String&);

    // scanning
    void scan (bool full = false);              // new / changed files in the folders (full: everything again)
    void scanFiles (const juce::StringArray&);  // just these (also used for Retry and tests)
    void retry (const juce::String& path) { scanFiles ({ path }); }
    void retryProblems();
    bool isScanning() const { return scanning.load(); }
    void waitForScan (int timeoutMs);           // tests
    struct Progress { int done = 0, total = 0; juce::String current; };
    Progress progress() const;
    int timeoutMs = 30000;
    int maxJobs = 3;

    // results (message thread copies)
    std::vector<Entry> entries() const;
    std::vector<FileRecord> fileRecords() const;
    std::vector<FileRecord> problems() const;
    const Entry* findById (const juce::String& id) const;   // valid until the next change
    void setFavourite (const juce::String& id, bool);
    void markUsed (const juce::String& id);

    // search: favourites first, then recently used, then by name
    std::vector<Entry> search (const juce::String& text, const juce::String& category = {}) const;
    static juce::String categorise (const juce::PluginDescription&);
    static juce::StringArray categories() { return { "EQ", "Dynamics", "Reverb", "Delay", "Pitch", "Saturation", "Instrument", "Other" }; }
    static int archOf (const juce::File&);      // 32 / 64 (0 = unknown)
    static juce::StringArray listPluginFiles (const juce::StringArray& folders);

    // child process: describe one file and write the descriptions to `out`. Returns 0 (found), 2 (none found).
    static int runScanChild (const juce::String& path, const juce::File& out);

private:
    PluginManager();
    void run() override;
    void handleAsyncUpdate() override;
    void applyResult (const juce::String& path, int exitCode, bool timedOut, const juce::File& out);
    void startThreadIfNeeded();

    mutable juce::CriticalSection lock;
    std::vector<FileRecord> files;
    std::vector<Entry> list;
    juce::StringArray folders;
    std::map<juce::String, juce::int64> recent;   // id -> last used (ms)
    juce::StringArray favourites;
    std::vector<juce::String> queue;
    std::atomic<bool> scanning { false };
    bool loaded = false, fullPending = false, folderScanPending = false;
    Progress prog;
};

// UI entry points (FX panel / menus)
void showPluginManager (juce::Component* centreOver, std::function<void (const juce::PluginDescription&)> onAdd = {});
// The "+ ADD PLUGIN" picker: search-as-you-type, favourites first, VX effects included. onVx gets a VX id ("eq", ...).
void showPluginPicker (juce::Component& anchor, std::function<void (const juce::PluginDescription&)> onPlugin,
                       std::function<void (const juce::String&)> onVx);
// The "+ VOXDECK FX" menu
void showVxMenu (juce::Component& anchor, std::function<void (const juce::String&)> onVx, std::function<void()> onEffector,
                 std::function<void (juce::PopupMenu&)> extend = {}, std::function<void (int)> onOther = {});   // extend: extra items (ids >= 4900)

// for snapshots / tests: the manager and picker drawn offscreen
juce::Image renderPluginManager (int w, int h);
juce::Image renderPluginPicker (const juce::String& search);
