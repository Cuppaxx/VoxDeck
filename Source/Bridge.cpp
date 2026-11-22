#include "BridgeProtocol.h"   // windows.h first (NOMINMAX / lean)
#include "Bridge.h"
#include "FxChain.h"
#include "Style.h"
#include <mmsystem.h>
#include <map>
#include <mutex>

using BridgeIpc::Shared;

namespace
{
std::atomic<juce::int64> gDropouts { 0 };
std::atomic<int> gGeneration { 0 };
std::atomic<int> gCounter { 0 };

// Every helper joins this job: when VoxDeck exits (or crashes) Windows kills them all.
HANDLE helperJob()
{
    static HANDLE job = []
    {
        HANDLE j = CreateJobObjectW (nullptr, nullptr);
        if (j != nullptr)
        {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION li {};
            li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
            SetInformationJobObject (j, JobObjectExtendedLimitInformation, &li, sizeof (li));
        }
        return j;
    }();
    return job;
}

void ensureTimerResolution()
{
    // the block handshake waits a few ms; make Windows' timer honour that
    static const bool once = [] { timeBeginPeriod (1); return true; }();
    juce::ignoreUnused (once);
}

std::mutex x86CacheLock;
std::map<juce::String, bool> x86Cache;

//==============================================================================
// One helper process + its shared memory, events and command pipe.
struct Endpoint
{
    juce::String base;
    HANDLE mapping = nullptr, req = nullptr, ack = nullptr, proc = nullptr;
    DWORD pid = 0;
    Shared* shm = nullptr;
    BridgeIpc::Pipe pipe;
    juce::CriticalSection pipeLock;
    std::atomic<bool> broken { false };

    ~Endpoint() { kill(); closeAll(); }

    bool createIpc (juce::String& err)
    {
        base = juce::String ((int) GetCurrentProcessId()) + "_" + juce::String (++gCounter) + "_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt());
        mapping = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, (DWORD) sizeof (Shared), BridgeIpc::shmName (base).toWideCharPointer());
        if (mapping == nullptr) { err = "bridge: can't create shared memory"; return false; }
        shm = (Shared*) MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Shared));
        if (shm == nullptr) { err = "bridge: can't map shared memory"; return false; }
        std::memset ((void*) shm, 0, sizeof (Shared));
        shm->magic = BridgeIpc::kMagic;
        shm->version = BridgeIpc::kVersion;
        shm->maxBlock = BridgeIpc::kMaxBlock;
        req = CreateEventW (nullptr, FALSE, FALSE, BridgeIpc::reqName (base).toWideCharPointer());
        ack = CreateEventW (nullptr, FALSE, FALSE, BridgeIpc::ackName (base).toWideCharPointer());
        if (req == nullptr || ack == nullptr) { err = "bridge: can't create events"; return false; }
        if (! pipe.create (BridgeIpc::pipeName (base))) { err = "bridge: can't create pipe"; return false; }
        return true;
    }

    bool launch (Bridge::Arch arch, juce::String& err)
    {
        const auto exe = Bridge::helperExe (arch);
        if (! exe.existsAsFile()) { err = exe.getFileName() + " is missing (it should sit next to VoxDeck.exe)"; return false; }
        juce::String cmd = "\"" + exe.getFullPathName() + "\" --bridge " + base + " --parent " + juce::String ((int) GetCurrentProcessId());
        std::wstring cl (cmd.toWideCharPointer());
        STARTUPINFOW si {}; si.cb = sizeof (si);
        PROCESS_INFORMATION pi {};
        if (! CreateProcessW (exe.getFullPathName().toWideCharPointer(), cl.data(), nullptr, nullptr, FALSE,
                              CREATE_SUSPENDED, nullptr, exe.getParentDirectory().getFullPathName().toWideCharPointer(), &si, &pi))
        {
            err = "can't start " + exe.getFileName() + " (error " + juce::String ((int) GetLastError()) + ")";
            return false;
        }
        if (auto j = helperJob()) AssignProcessToJobObject (j, pi.hProcess);
        ResumeThread (pi.hThread);
        CloseHandle (pi.hThread);
        proc = pi.hProcess; pid = pi.dwProcessId;
        pipe.peer = proc;
        if (! pipe.waitForClient (15000))
        {
            err = exe.getFileName() + " didn't start (exit code " + juce::String ((int) exitCode()) + ")";
            kill();
            return false;
        }
        return true;
    }

    DWORD exitCode() const { DWORD c = 0; if (proc) GetExitCodeProcess (proc, &c); return c; }
    bool alive() const { return proc != nullptr && WaitForSingleObject (proc, 0) == WAIT_TIMEOUT; }

    // Synchronous command. A timeout or broken pipe leaves the stream unusable, so the endpoint is then "broken".
    bool call (const juce::MemoryBlock& request, juce::MemoryBlock& response, int timeoutMs)
    {
        if (broken.load()) return false;
        const bool onMsg = juce::MessageManager::existsAndIsCurrentThread();
        if (onMsg)
        {
            // keep handling window messages sent from the helper's editor while we wait for the lock
            while (! pipeLock.tryEnter())
            {
                MsgWaitForMultipleObjects (0, nullptr, FALSE, 1, QS_SENDMESSAGE);
                MSG m; PeekMessageW (&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
            }
        }
        else pipeLock.enter();
        struct Unlock { juce::CriticalSection& c; ~Unlock() { c.exit(); } } unlock { pipeLock };   // entered above
        if (broken.load()) return false;
        pipe.pumpSentMessages = onMsg;
        const bool ok = pipe.sendFrame (request, timeoutMs) && pipe.recvFrame (response, timeoutMs);
        if (! ok) broken = true;
        return ok;
    }

    void kill()
    {
        if (proc != nullptr && alive()) { TerminateProcess (proc, 1); WaitForSingleObject (proc, 2000); }
    }

    void closeAll()
    {
        pipe.peer = nullptr;
        pipe.close();
        if (shm) UnmapViewOfFile (shm);
        shm = nullptr;
        for (auto* h : { &mapping, &req, &ack, &proc }) if (*h) { CloseHandle (*h); *h = nullptr; }
    }

    // polite shutdown, then make sure it's gone
    void shutdown()
    {
        if (proc != nullptr && alive() && ! broken.load())
        {
            juce::MemoryBlock resp;
            BridgeIpc::Writer w; w.str ("shutdown");
            call (w.done(), resp, 3000);
            if (WaitForSingleObject (proc, 3000) != WAIT_OBJECT_0) kill();
        }
        else kill();
    }
};

juce::String singleLineXml (const juce::PluginDescription& d)
{
    return d.createXml()->toString (juce::XmlElement::TextFormat().singleLine());
}
} // namespace

//==============================================================================
namespace Bridge
{
int peMachine (const juce::File& f)
{
    juce::FileInputStream in (f);
    if (! in.openedOk() || in.getTotalLength() < 0x40) return 0;
    char mz[2] {}; in.read (mz, 2);
    if (mz[0] != 'M' || mz[1] != 'Z') return 0;
    in.setPosition (0x3c);
    const int peOff = in.readInt();
    if (peOff <= 0 || peOff > in.getTotalLength() - 6) return 0;
    in.setPosition (peOff);
    char pe[4] {}; in.read (pe, 4);
    if (pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0 || pe[3] != 0) return 0;
    return (int) (juce::uint16) in.readShort();
}

static bool computeIsX86 (const juce::File& f)
{
    if (f.isDirectory())
    {
        if (! f.hasFileExtension ("vst3")) return false;
        auto contents = f.getChildFile ("Contents");
        if (contents.getChildFile ("x86_64-win").isDirectory()) return false;   // has a 64-bit binary: load that one
        auto x86 = contents.getChildFile ("x86-win");
        if (! x86.isDirectory()) return false;
        for (const auto& e : juce::RangedDirectoryIterator (x86, false, "*.vst3", juce::File::findFiles))
            if (peMachine (e.getFile()) == 0x14c) return true;
        return false;
    }
    if (! f.existsAsFile() || ! f.hasFileExtension ("dll;vst3")) return false;
    return peMachine (f) == 0x14c;
}

bool isX86Plugin (const juce::String& path)
{
    if (path.isEmpty() || ! juce::File::isAbsolutePath (path)) return false;
    {
        std::lock_guard<std::mutex> l (x86CacheLock);
        if (auto it = x86Cache.find (path); it != x86Cache.end()) return it->second;
    }
    const bool r = computeIsX86 (juce::File (path));
    std::lock_guard<std::mutex> l (x86CacheLock);
    x86Cache[path] = r;
    return r;
}

juce::File helperExe (Arch a)
{
    const auto name = a == Arch::x86 ? "VoxDeckBridge32.exe" : "VoxDeckBridge64.exe";
    auto f = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile (name);
    if (f.existsAsFile()) return f;
    const auto dir = juce::SystemStats::getEnvironmentVariable ("VOXDECK_BRIDGE_DIR", {});
    if (dir.isNotEmpty() && juce::File (dir).getChildFile (name).existsAsFile()) return juce::File (dir).getChildFile (name);
    return f;
}

bool hasHelper (Arch a) { return helperExe (a).existsAsFile(); }
bool canBridge (const juce::String& path) { return isX86Plugin (path) && hasHelper (Arch::x86); }

bool needsBridge (const juce::PluginDescription& d)
{
    return (d.pluginFormatName == "VST" || d.pluginFormatName == "VST3") && isX86Plugin (d.fileOrIdentifier);
}

juce::String menuTag (const juce::String& path)
{
    juce::File f (path);
    if (isX86Plugin (path)) return f.hasFileExtension ("vst3") ? "  (32-bit VST3, bridged)" : "  (32-bit, bridged)";
    return f.hasFileExtension ("dll") ? "  (VST2)" : "";
}

std::atomic<juce::int64>& totalDropouts() { return gDropouts; }
int statusGeneration() { return gGeneration.load(); }

juce::Array<juce::PluginDescription> describe (const juce::String& path, Arch arch, juce::String& err)
{
    juce::Array<juce::PluginDescription> out;
    Endpoint ep;
    if (! ep.createIpc (err) || ! ep.launch (arch, err)) return out;
    BridgeIpc::Writer w; w.str ("describe").str (path);
    juce::MemoryBlock resp;
    if (! ep.call (w.done(), resp, 60000)) { err = "the bridge didn't answer while scanning " + juce::File (path).getFileName(); ep.kill(); return out; }
    BridgeIpc::Reader r (resp);
    if (r.b())
    {
        const int n = r.i32();
        for (int i = 0; i < n; ++i)
            if (auto x = juce::parseXML (r.str()))
            {
                juce::PluginDescription d;
                if (d.loadFromXml (*x)) out.add (d);
            }
    }
    if (out.isEmpty() && err.isEmpty()) err = "no plugin found in " + juce::File (path).getFileName();
    ep.shutdown();
    return out;
}

std::unique_ptr<juce::AudioPluginInstance> create (const juce::PluginDescription& d, double sr, int bs, juce::String& err, Arch arch)
{
    auto inst = std::make_unique<BridgedPluginInstance> (d, arch);
    if (! inst->start (sr, bs, err)) return nullptr;
    return inst;
}
} // namespace Bridge

//==============================================================================
namespace
{
struct BridgedParam : public juce::AudioPluginInstance::HostedParameter
{
    BridgedParam (std::atomic<bool>& anyPending, int idx) : pendingFlag (anyPending), index (idx) {}

    float getValue() const override { return value.load(); }
    void setValue (float v) override { value = v; pending = true; pendingFlag = true; }
    float getDefaultValue() const override { return def; }
    juce::String getName (int maxLen) const override { return name.substring (0, maxLen); }
    juce::String getLabel() const override { return label; }
    juce::String getText (float v, int maxLen) const override
    {
        if (std::abs (v - value.load()) < 1.0e-6f)
        {
            const juce::SpinLock::ScopedLockType sl (textLock);
            if (text.isNotEmpty()) return text.substring (0, maxLen);
        }
        return juce::String (v, 3).substring (0, maxLen);
    }
    float getValueForText (const juce::String& t) const override { return juce::jlimit (0.0f, 1.0f, t.getFloatValue()); }
    int getNumSteps() const override { return steps; }
    bool isDiscrete() const override { return discrete; }
    bool isBoolean() const override { return boolean; }
    juce::String getParameterID() const override { return juce::String (index); }

    void setText (const juce::String& t) { const juce::SpinLock::ScopedLockType sl (textLock); text = t; }

    std::atomic<bool>& pendingFlag;
    const int index;
    juce::String name, label;
    float def = 0.0f;
    int steps = 0x7fffffff;
    bool discrete = false, boolean = false;
    std::atomic<float> value { 0.0f };
    std::atomic<bool> pending { false };
    mutable juce::SpinLock textLock;
    juce::String text;
};
} // namespace

struct BridgedPluginInstance::Impl : public juce::Thread
{
    explicit Impl (BridgedPluginInstance& o) : juce::Thread ("Bridge poll"), owner (o) {}

    BridgedPluginInstance& owner;
    std::shared_ptr<Endpoint> ep;           // message / poll threads: use getEp() (it can be swapped by a reload)
    std::atomic<Endpoint*> rtEp { nullptr }; // audio thread (valid while ready; reload waits for active == 0)
    std::shared_ptr<Endpoint> getEp() const { return std::atomic_load (&ep); }
    void setEp (std::shared_ptr<Endpoint> e) { rtEp = e.get(); std::atomic_store (&ep, std::move (e)); }
    std::atomic<bool> ready { false }, crashed { false };
    std::atomic<int> active { 0 };   // audio-thread calls in flight (reload waits for 0)

    // audio thread only
    juce::uint32 seq = 0;
    bool inFlight = false;

    // plugin info
    juce::String name;
    int numIn = 2, numOut = 2;
    double tail = 0.0;
    bool midiIn = false;
    juce::StringArray programs;
    std::atomic<int> currentProgram { 0 };
    double sampleRate = 48000.0;
    int blockSize = 512;
    std::atomic<bool> paramsPending { false };

    juce::CriticalSection stateLock;
    juce::MemoryBlock lastState;   // the newest state we know: restored after a crash, saved while crashed

    // editor (requests are carried out by the poll thread so the UI never waits on a plugin GUI opening)
    std::atomic<bool> editorShowing { false };
    std::atomic<int> editorRequest { 0 };   // 1 = show
    std::atomic<juce::int64> editorOwner { 0 };
    std::atomic<int> editorX { 100 }, editorY { 100 };

    // stats
    std::atomic<juce::int64> dropouts { 0 }, blocks { 0 }, rtNanos { 0 }, procNanos { 0 }, maxOverheadNanos { 0 };

    BridgedParam* param (int i) const
    {
        return dynamic_cast<BridgedParam*> (owner.getHostedParameter (i));
    }

    void markCrashed()
    {
        if (! crashed.exchange (true)) ++gGeneration;
    }

    bool call (BridgeIpc::Writer& w, juce::MemoryBlock& resp, int timeoutMs)
    {
        auto e = getEp();
        if (e == nullptr || crashed.load()) return false;
        if (e->call (w.done(), resp, timeoutMs)) return true;
        e->kill();          // timed out or died: the pipe is out of step, so this helper is finished either way
        if (getEp() == e) markCrashed();
        return false;
    }

    void applyParamValues (BridgeIpc::Reader& r, bool notify)
    {
        const int k = r.i32();
        for (int i = 0; i < k; ++i)
        {
            const int idx = r.i32(); const float v = r.f32(); const auto t = r.str();
            if (auto* p = param (idx))
            {
                if (p->pending.load()) continue;   // the host just moved it; ours wins
                p->setText (t);
                if (p->value.load() != v)
                {
                    p->value = v;
                    if (notify) p->sendValueChangedMessageToListeners (v);
                }
            }
        }
    }

    void fetchAllParams()
    {
        BridgeIpc::Writer w; w.str ("getParams");
        juce::MemoryBlock resp;
        if (! call (w, resp, 5000)) return;
        BridgeIpc::Reader r (resp);
        if (r.b()) applyParamValues (r, true);
    }

    void flushParams()
    {
        if (! paramsPending.exchange (false)) return;
        BridgeIpc::Writer w; w.str ("setParams");
        juce::Array<std::pair<int, float>> list;
        for (int i = 0; i < owner.getParameters().size(); ++i)
            if (auto* p = param (i); p != nullptr && p->pending.exchange (false)) list.add ({ i, p->value.load() });
        w.i32 (list.size());
        for (auto& [i, v] : list) w.i32 (i).f32 (v);
        juce::MemoryBlock resp;
        call (w, resp, 5000);
    }

    void fetchState()
    {
        BridgeIpc::Writer w; w.str ("getState");
        juce::MemoryBlock resp;
        if (! call (w, resp, 15000)) return;
        BridgeIpc::Reader r (resp);
        if (! r.b()) return;
        auto mb = r.blob();
        const juce::ScopedLock sl (stateLock);
        lastState = std::move (mb);
    }

    // poll thread: parameter changes from the plugin's own window, latency, crash / hang detection
    void run() override
    {
        bool stateStale = false;
        juce::uint32 lastChange = 0, lastPoll = 0;
        while (! threadShouldExit())
        {
            wait (25);
            if (threadShouldExit()) break;
            if (! ready.load() || crashed.load()) continue;
            auto e = getEp();
            if (e == nullptr) continue;
            if (! e->alive()) { if (getEp() == e) markCrashed(); continue; }

            if (editorRequest.exchange (0) == 1)
            {
                AllowSetForegroundWindow (e->pid);
                BridgeIpc::Writer w; w.str ("showEditor").i64 (editorOwner.load()).i32 (editorX.load()).i32 (editorY.load());
                juce::MemoryBlock resp;
                if (call (w, resp, 20000)) { BridgeIpc::Reader r (resp); editorShowing = r.b(); }
            }

            flushParams();

            const auto now = juce::Time::getMillisecondCounter();
            if (now - lastPoll < 60) continue;
            lastPoll = now;
            BridgeIpc::Writer w; w.str ("poll");
            juce::MemoryBlock resp;
            if (! call (w, resp, 4000)) continue;
            BridgeIpc::Reader r (resp);
            if (! r.b()) continue;
            const int lat = r.i32();
            editorShowing = r.b();
            const bool stateChanged = r.b();
            const auto before = r.s.getPosition();
            const int nChanged = r.i32();
            r.s.setPosition (before);
            applyParamValues (r, true);
            if (lat != owner.getLatencySamples()) owner.setLatencySamples (lat);
            if (stateChanged) owner.updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
            if (stateChanged || nChanged > 0) { stateStale = true; lastChange = now; }
            // keep a fresh copy of the settings for crash recovery, once the user stopped turning knobs
            if (stateStale && now - lastChange > 1500) { fetchState(); stateStale = false; }
        }
    }
};

//==============================================================================
BridgedPluginInstance::BridgedPluginInstance (const juce::PluginDescription& d, Bridge::Arch a)
    : AudioPluginInstance (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                            .withOutput ("Out", juce::AudioChannelSet::stereo())),
      desc (d), arch (a), impl (std::make_unique<Impl> (*this))
{
    impl->name = d.name;
}

BridgedPluginInstance::~BridgedPluginInstance()
{
    impl->signalThreadShouldExit();
    impl->notify();
    impl->stopThread (5000);
    impl->ready = false;
    while (impl->active.load() > 0) juce::Thread::yield();
    if (auto e = impl->getEp()) e->shutdown();
    impl->setEp (nullptr);
}

bool BridgedPluginInstance::start (double sr, int bs, juce::String& err)
{
    ensureTimerResolution();
    auto& I = *impl;
    I.sampleRate = sr > 0 ? sr : 48000.0;
    I.blockSize = juce::jlimit (16, BridgeIpc::kMaxBlock, bs > 0 ? bs : 512);

    auto e = std::make_shared<Endpoint>();
    if (! e->createIpc (err) || ! e->launch (arch, err)) return false;

    BridgeIpc::Writer w; w.str ("load").str (singleLineXml (desc)).f64 (I.sampleRate).i32 (I.blockSize);
    juce::MemoryBlock resp;
    if (! e->call (w.done(), resp, 90000))   // copy-protected plugins can take a while
    {
        err = e->alive() ? "the plugin didn't finish loading in the bridge" : "the bridge process crashed while loading the plugin";
        e->kill();
        return false;
    }
    BridgeIpc::Reader r (resp);
    if (! r.b()) { err = r.str(); e->shutdown(); return false; }
    r.str();
    I.name = r.str();
    I.numIn = r.i32(); I.numOut = r.i32();
    const int lat = r.i32();
    r.b();   // the plugin's own hasEditor (we always offer one: generic if it has none)
    I.tail = r.f64();
    I.midiIn = r.b();
    const int np = r.i32();
    I.currentProgram = r.i32();
    I.programs.clear();
    for (int i = 0; i < np; ++i) I.programs.add (r.str());
    const int nParams = r.i32();
    const bool firstTime = getParameters().isEmpty();
    for (int i = 0; i < nParams; ++i)
    {
        const auto pname = r.str(), label = r.str();
        const float def = r.f32(), val = r.f32();
        const int steps = r.i32();
        const bool disc = r.b(), boo = r.b();
        const auto text = r.str();
        if (firstTime)
        {
            auto p = std::make_unique<BridgedParam> (I.paramsPending, i);
            p->name = pname; p->label = label; p->def = def; p->steps = steps; p->discrete = disc; p->boolean = boo;
            p->value = val; p->setText (text);
            addHostedParameter (std::move (p));
        }
        else if (auto* p = I.param (i))
        {
            p->value = val; p->setText (text); p->pending = false;
        }
    }
    I.paramsPending = false;
    setLatencySamples (lat);
    setRateAndBufferSizeDetails (I.sampleRate, I.blockSize);

    I.seq = 0; I.inFlight = false;
    I.setEp (std::move (e));
    const bool wasCrashed = I.crashed.exchange (false);
    I.ready = true;
    if (wasCrashed) ++gGeneration;
    if (! I.isThreadRunning()) I.startThread (juce::Thread::Priority::low);
    return true;
}

bool BridgedPluginInstance::hasCrashed() const { return impl->crashed.load(); }

bool BridgedPluginInstance::reload (juce::String& err)
{
    auto& I = *impl;
    // wait until the audio thread is out, then swap the helper
    I.crashed = true;   // until the new one is up
    I.ready = false;
    while (I.active.load() > 0) juce::Thread::yield();
    if (auto old = I.getEp()) old->kill();
    I.setEp (nullptr);
    if (! start (I.sampleRate, I.blockSize, err)) { ++gGeneration; return false; }
    juce::MemoryBlock st;
    { const juce::ScopedLock sl (I.stateLock); st = I.lastState; }
    if (st.getSize() > 0)
    {
        BridgeIpc::Writer w; w.str ("setState").blob (st);
        juce::MemoryBlock resp;
        I.call (w, resp, 15000);
        I.fetchAllParams();
    }
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true));
    return ! I.crashed.load();
}

bool BridgedPluginInstance::killHelperForTest()
{
    if (auto e = impl->getEp(); e != nullptr && e->proc != nullptr) return TerminateProcess (e->proc, 9) != 0;
    return false;
}

juce::String BridgedPluginInstance::getHelperStatus() const
{
    auto e = impl->getEp();
    if (e == nullptr || e->proc == nullptr) return "no helper";
    return "pid " + juce::String ((int) e->pid) + (e->alive() ? juce::String (" running") : " exited (code " + juce::String ((int) e->exitCode()) + ")");
}

juce::int64 BridgedPluginInstance::getDropouts() const { return impl->dropouts.load(); }
juce::int64 BridgedPluginInstance::getBlocks() const { return impl->blocks.load(); }
double BridgedPluginInstance::getAverageRoundTripMicros() const { const auto b = impl->blocks.load(); return b > 0 ? impl->rtNanos.load() / 1000.0 / (double) b : 0.0; }
double BridgedPluginInstance::getAverageProcessMicros() const { const auto b = impl->blocks.load(); return b > 0 ? impl->procNanos.load() / 1000.0 / (double) b : 0.0; }
double BridgedPluginInstance::getMaxOverheadMicros() const { return impl->maxOverheadNanos.load() / 1000.0; }
void BridgedPluginInstance::resetStats() { impl->blocks = 0; impl->rtNanos = 0; impl->procNanos = 0; impl->maxOverheadNanos = 0; impl->dropouts = 0; }
int BridgedPluginInstance::getHelperPid() const { auto e = impl->getEp(); return e != nullptr ? (int) e->pid : 0; }
bool BridgedPluginInstance::isEditorShowing() const { return impl->editorShowing.load(); }

void BridgedPluginInstance::fillInPluginDescription (juce::PluginDescription& d) const { d = desc; }
const juce::String BridgedPluginInstance::getName() const { return impl->name; }
double BridgedPluginInstance::getTailLengthSeconds() const { return impl->tail; }
bool BridgedPluginInstance::acceptsMidi() const { return impl->midiIn; }

bool BridgedPluginInstance::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannels(), out = l.getMainOutputChannels();
    return in >= 1 && in <= 2 && out >= 1 && out <= 2;
}

void BridgedPluginInstance::prepareToPlay (double sr, int bs)
{
    auto& I = *impl;
    bs = juce::jlimit (16, BridgeIpc::kMaxBlock, bs);
    if (sr <= 0 || (sr == I.sampleRate && bs == I.blockSize)) return;   // start() already prepared it like this
    I.sampleRate = sr; I.blockSize = bs;
    BridgeIpc::Writer w; w.str ("prepare").f64 (sr).i32 (bs);
    juce::MemoryBlock resp;
    if (I.call (w, resp, 15000)) { BridgeIpc::Reader r (resp); if (r.b()) setLatencySamples (r.i32()); }
}

void BridgedPluginInstance::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    auto& I = *impl;
    struct Guard { std::atomic<int>& a; Guard (std::atomic<int>& x) : a (x) { ++a; } ~Guard() { --a; } } guard (I.active);
    if (! I.ready.load() || I.crashed.load()) return;   // dry
    auto* e = I.rtEp.load();
    if (e == nullptr) return;
    auto* s = e->shm;

    if (I.inFlight)
    {
        // the helper is still busy with a block we gave up on: don't overwrite its buffer, stay dry
        if (s->doneSeq.load (std::memory_order_acquire) != I.seq)
        {
            ++I.dropouts; ++gDropouts;
            if (! e->alive()) I.markCrashed();
            return;
        }
        I.inFlight = false;
        WaitForSingleObject (e->ack, 0);   // eat its late signal
    }

    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            s->hasTransport = 1;
            s->bpm = pos->getBpm().orFallback (120.0);
            s->ppq = pos->getPpqPosition().orFallback (0.0);
            s->ppqLastBar = pos->getPpqPositionOfLastBarStart().orFallback (0.0);
            s->timeInSamples = pos->getTimeInSamples().orFallback (0);
            s->isPlaying = pos->getIsPlaying() ? 1 : 0;
            const auto ts = pos->getTimeSignature().orFallback (juce::AudioPlayHead::TimeSignature {});
            s->timeSigNum = ts.numerator; s->timeSigDen = ts.denominator;
        }
        else s->hasTransport = 0;
    }
    else s->hasTransport = 0;

    const int total = buffer.getNumSamples();
    const int ch = juce::jmin (buffer.getNumChannels(), BridgeIpc::kMaxChannels);
    if (ch <= 0) return;
    s->sampleRate = I.sampleRate;
    for (int off = 0; off < total; off += BridgeIpc::kMaxBlock)
    {
        const int n = juce::jmin (BridgeIpc::kMaxBlock, total - off);
        for (int c = 0; c < ch; ++c) std::memcpy (s->audio[c], buffer.getReadPointer (c, off), sizeof (float) * (size_t) n);
        s->numSamples = n;
        s->numChannels = ch;
        const auto seq = ++I.seq;
        s->seq.store (seq, std::memory_order_release);
        const auto t0 = juce::Time::getHighResolutionTicks();
        SetEvent (e->req);

        // wait at most ~80% of this block's own duration
        const DWORD budget = (DWORD) juce::jmax (1, (int) (n * 800.0 / I.sampleRate));
        const auto start = GetTickCount64();
        bool done = false;
        for (;;)
        {
            const auto el = (DWORD) (GetTickCount64() - start);
            const DWORD left = el >= budget ? 0 : budget - el;
            const DWORD r = WaitForSingleObject (e->ack, left);
            if (r == WAIT_OBJECT_0)
            {
                if (s->doneSeq.load (std::memory_order_acquire) == seq) { done = true; break; }
                continue;   // a late signal from an earlier block
            }
            break;   // timeout
        }
        if (! done)
        {
            ++I.dropouts; ++gDropouts;
            if (! e->alive()) I.markCrashed();
            else I.inFlight = true;
            return;   // this block (and the rest of it) stays dry
        }
        for (int c = 0; c < ch; ++c) std::memcpy (buffer.getWritePointer (c, off), s->audio[c], sizeof (float) * (size_t) n);

        const auto rt = (juce::int64) (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1.0e9);
        const auto pr = (juce::int64) (s->processSeconds * 1.0e9);
        ++I.blocks;
        I.rtNanos += rt;
        I.procNanos += pr;
        const auto over = rt - pr;
        if (over > I.maxOverheadNanos.load()) I.maxOverheadNanos = over;
    }
}

int BridgedPluginInstance::getNumPrograms() { return juce::jmax (1, impl->programs.size()); }
int BridgedPluginInstance::getCurrentProgram() { return impl->currentProgram.load(); }
const juce::String BridgedPluginInstance::getProgramName (int i) { return impl->programs[i]; }

void BridgedPluginInstance::setCurrentProgram (int i)
{
    if (i < 0 || i >= impl->programs.size()) return;
    impl->currentProgram = i;
    BridgeIpc::Writer w; w.str ("setProgram").i32 (i);
    juce::MemoryBlock resp;
    if (impl->call (w, resp, 10000)) impl->fetchAllParams();
}

void BridgedPluginInstance::getStateInformation (juce::MemoryBlock& dest)
{
    auto& I = *impl;
    if (I.ready.load() && ! I.crashed.load())
    {
        I.flushParams();
        I.fetchState();
    }
    const juce::ScopedLock sl (I.stateLock);
    dest = I.lastState;   // while crashed: the last settings we had, so saving the session keeps them
}

void BridgedPluginInstance::setStateInformation (const void* data, int size)
{
    auto& I = *impl;
    juce::MemoryBlock mb (data, (size_t) juce::jmax (0, size));
    { const juce::ScopedLock sl (I.stateLock); I.lastState = mb; }
    if (! I.ready.load() || I.crashed.load()) return;
    BridgeIpc::Writer w; w.str ("setState").blob (mb);
    juce::MemoryBlock resp;
    if (I.call (w, resp, 15000)) I.fetchAllParams();
}

//==============================================================================
void BridgedPluginInstance::showEditorWindow (juce::Component* nearComp)
{
    // owner: VoxDeck's main window (biggest window on screen that isn't the small plugin frame), so the
    // plugin's own window always stays above VoxDeck and has no taskbar button of its own
    juce::Component* top = nearComp != nullptr ? nearComp->getTopLevelComponent() : nullptr;
    juce::Component* main = nullptr;
    auto& desk = juce::Desktop::getInstance();
    for (int i = 0; i < desk.getNumComponents(); ++i)
        if (auto* c = desk.getComponent (i); c != nullptr && c != top && c->isShowing()
                                              && (main == nullptr || c->getWidth() * c->getHeight() > main->getWidth() * main->getHeight()))
            main = c;
    if (main == nullptr) main = top;
    if (main != nullptr)
        if (auto* peer = main->getPeer()) impl->editorOwner = (juce::int64) (intptr_t) peer->getNativeHandle();
    if (top != nullptr)
    {
        const auto b = top->getScreenBounds();
        impl->editorX = b.getX(); impl->editorY = b.getBottom() + 6;
    }
    impl->editorRequest = 1;
    impl->notify();
}

void BridgedPluginInstance::hideEditorWindow()
{
    impl->editorRequest = 0;
    if (! impl->ready.load() || impl->crashed.load()) return;
    BridgeIpc::Writer w; w.str ("hideEditor");
    juce::MemoryBlock resp;
    impl->call (w, resp, 5000);
    impl->editorShowing = false;
}

namespace
{
// What VoxDeck's plugin window shows for a bridged plugin: the plugin's own GUI runs in the helper process,
// in its own window kept over VoxDeck. This panel opens / re-opens it and shows crashes.
class BridgeEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit BridgeEditor (BridgedPluginInstance& p) : AudioProcessorEditor (p), inst (p)
    {
        setOpaque (true);
        show.onClick = [this]
        {
            if (inst.hasCrashed())
            {
                juce::String err;
                juce::MouseCursor::showWaitCursor();
                const bool ok = inst.reload (err);
                juce::MouseCursor::hideWaitCursor();
                if (! ok) status = "Reload failed: " + err;
                else inst.showEditorWindow (this);
                refresh();
                return;
            }
            if (inst.isEditorShowing()) inst.hideEditorWindow();
            else inst.showEditorWindow (this);
        };
        addAndMakeVisible (show);
        setSize (440, 116);
        startTimerHz (5);
    }

    ~BridgeEditor() override
    {
        stopTimer();
        inst.hideEditorWindow();   // gone before our window (its owner side) goes
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (Theme::panel);
        auto r = getLocalBounds().reduced (12, 8);
        g.setColour (Theme::text);
        g.setFont (Style::font (15.0f, true));
        g.drawText (inst.getName(), r.removeFromTop (20), juce::Justification::centredLeft);
        g.setFont (Style::font (12.5f));
        g.setColour (inst.hasCrashed() ? Theme::danger : Theme::dim);
        const bool x86 = inst.getArch() == Bridge::Arch::x86;
        juce::String line = inst.hasCrashed() ? juce::String ("The plugin's process crashed. Audio passes dry - VoxDeck is fine.")
                          : (x86 ? juce::String ("32-bit plugin, running in VoxDeckBridge32") : juce::String ("Sandboxed, running in VoxDeckBridge64"))
                                + "  (pid " + juce::String (inst.getHelperPid()) + ")";
        g.drawText (line, r.removeFromTop (18), juce::Justification::centredLeft);
        g.setColour (Theme::dim);
        juce::String stats;
        if (status.isNotEmpty()) stats = status;
        else if (! inst.hasCrashed())
            stats = "Bridge cost " + juce::String (juce::jmax (0.0, inst.getAverageRoundTripMicros() - inst.getAverageProcessMicros()), 0)
                  + juce::String::fromUTF8 (" \xc2\xb5s per block  \xc2\xb7  ") + juce::String (inst.getDropouts()) + " dropouts";
        g.drawText (stats, r.removeFromTop (18), juce::Justification::centredLeft);
    }

    void resized() override { show.setBounds (getLocalBounds().reduced (12, 8).removeFromBottom (30).removeFromLeft (260)); }

private:
    void timerCallback() override
    {
        if (! opened && getPeer() != nullptr && ! inst.hasCrashed()) { opened = true; inst.showEditorWindow (this); }
        refresh();
    }

    void refresh()
    {
        const bool c = inst.hasCrashed();
        show.setButtonText (c ? juce::String::fromUTF8 ("Crashed \xe2\x80\x93 click to reload")
                              : inst.isEditorShowing() ? "Hide plugin window" : "Show plugin window");
        show.setColour (juce::TextButton::buttonColourId, c ? Theme::danger.darker (0.3f) : Theme::panel2);
        repaint();
    }

    BridgedPluginInstance& inst;
    juce::TextButton show { "Show plugin window" };
    juce::String status;
    bool opened = false;
};
} // namespace

juce::AudioProcessorEditor* BridgedPluginInstance::createEditor() { return new BridgeEditor (*this); }

//==============================================================================
namespace Bridge
{
static BridgedPluginInstance* bridged (const FxSlot& s) { return dynamic_cast<BridgedPluginInstance*> (s.proc.get()); }

bool isCrashed (const FxSlot& s)
{
    auto* b = bridged (s);
    return b != nullptr && b->hasCrashed();
}

juce::String slotTag (const FxSlot& s)
{
    if (s.kind != "plugin") return {};
    if (isCrashed (s)) return juce::String::fromUTF8 ("  \xe2\x80\x93 crashed \xe2\x80\x93 click to reload");
    if (s.sandbox) return "  [sandbox]";
    if (bridged (s) != nullptr || isX86Plugin (s.desc.fileOrIdentifier)) return "  [32-bit]";
    return {};
}

bool handleSlotClick (FxChain& chain, const std::shared_ptr<FxSlot>& slot, const juce::MouseEvent& e, std::function<void()> changed)
{
    if (slot == nullptr || slot->kind != "plugin") return false;
    auto* b = bridged (*slot);
    if (e.mods.isPopupMenu())
    {
        const bool x86 = isX86Plugin (slot->desc.fileOrIdentifier);
        juce::PopupMenu m;
        if (x86) m.addItem (1, "32-bit plugin: always runs in the VoxDeck bridge", false, true);
        else m.addItem (2, "Run in sandbox (own process: a crash can't take VoxDeck down)", hasHelper (Arch::x64), slot->sandbox);
        if (b != nullptr) m.addItem (3, b->hasCrashed() ? "Reload crashed plugin" : "Restart the plugin's process");
        auto* chainPtr = &chain;
        m.showMenuAsync (juce::PopupMenu::Options(), [chainPtr, slot, changed] (int r)
        {
            juce::String err;
            if (r == 2)
            {
                juce::MouseCursor::showWaitCursor();
                const bool ok = chainPtr->setSandboxed (slot, ! slot->sandbox, err);
                juce::MouseCursor::hideWaitCursor();
                if (! ok) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, slot->name, "Couldn't switch the sandbox:\n" + err);
            }
            else if (r == 3)
            {
                if (auto* bb = bridged (*slot))
                {
                    juce::MouseCursor::showWaitCursor();
                    if (! bb->hasCrashed()) { juce::MemoryBlock latest; bb->getStateInformation (latest); }   // restart with the newest settings
                    if (! bb->reload (err))
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, slot->name, "The plugin couldn't be restarted: " + err);
                    juce::MouseCursor::hideWaitCursor();
                    slot->stateDirty = true;
                }
            }
            if (r > 0 && changed) changed();
        });
        return true;
    }
    if (b != nullptr && b->hasCrashed() && e.mods.isLeftButtonDown())
    {
        juce::String err;
        juce::MouseCursor::showWaitCursor();
        const bool ok = b->reload (err);
        juce::MouseCursor::hideWaitCursor();
        if (! ok) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, slot->name, "The plugin couldn't be reloaded:\n" + err);
        slot->stateDirty = true;
        if (changed) changed();
        return true;
    }
    return false;
}
} // namespace Bridge
