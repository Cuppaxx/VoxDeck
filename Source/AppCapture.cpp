#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objidl.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <cmath>
#include <map>
#include <set>

#include "AppCapture.h"
#pragma comment (lib, "shell32.lib")

// The process-loopback activation types (audioclientactivationparams.h only declares them for NTDDI_WIN10_FE+,
// and JUCE builds for plain Win10). Same layout as the SDK.
namespace
{
    enum VdActivationType { VdActivationDefault = 0, VdActivationProcessLoopback = 1 };
    enum VdLoopbackMode   { VdIncludeTargetTree = 0, VdExcludeTargetTree = 1 };
    struct VdProcessLoopbackParams { DWORD TargetProcessId; VdLoopbackMode ProcessLoopbackMode; };
    struct VdActivationParams { VdActivationType ActivationType; union { VdProcessLoopbackParams ProcessLoopbackParams; }; };
    const wchar_t* const kProcessLoopbackDevice = L"VAD\\Process_Loopback";

    using ActivateFn = HRESULT (WINAPI*) (LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*, IActivateAudioInterfaceAsyncOperation**);
    ActivateFn activateFn()
    {
        static ActivateFn fn = []
        {
            HMODULE m = LoadLibraryW (L"mmdevapi.dll");
            return m != nullptr ? (ActivateFn) (void*) GetProcAddress (m, "ActivateAudioInterfaceAsync") : nullptr;
        }();
        return fn;
    }

    // Completion handler for ActivateAudioInterfaceAsync. Must be agile: Windows calls it on one of its own threads.
    struct ActivateHandler : public IActivateAudioInterfaceCompletionHandler, public IAgileObject
    {
        ActivateHandler() { done = CreateEventW (nullptr, TRUE, FALSE, nullptr); }
        ~ActivateHandler() { CloseHandle (done); if (client != nullptr) client->Release(); }
        ULONG STDMETHODCALLTYPE AddRef() override  { return (ULONG) InterlockedIncrement (&refs); }
        ULONG STDMETHODCALLTYPE Release() override { const auto r = InterlockedDecrement (&refs); if (r == 0) delete this; return (ULONG) r; }
        HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void** ppv) override
        {
            if (riid == __uuidof (IUnknown) || riid == __uuidof (IActivateAudioInterfaceCompletionHandler))
                *ppv = static_cast<IActivateAudioInterfaceCompletionHandler*> (this);
            else if (riid == __uuidof (IAgileObject))
                *ppv = static_cast<IAgileObject*> (this);
            else { *ppv = nullptr; return E_NOINTERFACE; }
            AddRef();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE ActivateCompleted (IActivateAudioInterfaceAsyncOperation* op) override
        {
            IUnknown* u = nullptr; HRESULT ar = E_FAIL;
            hr = op->GetActivateResult (&ar, &u);
            if (SUCCEEDED (hr)) hr = ar;
            if (SUCCEEDED (hr) && u != nullptr) hr = u->QueryInterface (__uuidof (IAudioClient), (void**) &client);
            if (u != nullptr) u->Release();
            SetEvent (done);
            return S_OK;
        }
        LONG refs = 1;
        HANDLE done = nullptr;
        HRESULT hr = E_FAIL;
        IAudioClient* client = nullptr;
    };

    template <typename T> void safeRelease (T*& p) { if (p != nullptr) { p->Release(); p = nullptr; } }

    struct ComScope   // COM on this thread for the scope; fine if it's already initialised in another mode
    {
        ComScope() { const HRESULT hr = CoInitializeEx (nullptr, COINIT_MULTITHREADED); ok = hr == S_OK || hr == S_FALSE; }
        ~ComScope() { if (ok) CoUninitialize(); }
        bool ok = false;
    };

    juce::String processPath (DWORD pid)
    {
        juce::String s;
        if (HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
        {
            wchar_t buf[2048]; DWORD len = (DWORD) std::size (buf);
            if (QueryFullProcessImageNameW (h, 0, buf, &len)) s = juce::String (buf, (size_t) len);
            CloseHandle (h);
        }
        return s;
    }

    // Parent links of every process, checked against creation times so a reused pid isn't taken for a parent.
    struct ProcessTree
    {
        std::map<DWORD, DWORD> parent;
        std::map<DWORD, juce::String> exe;
        mutable std::map<DWORD, juce::uint64> created;

        ProcessTree()
        {
            HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE) return;
            PROCESSENTRY32W pe {}; pe.dwSize = sizeof (pe);
            for (BOOL ok = Process32FirstW (snap, &pe); ok; ok = Process32NextW (snap, &pe))
            {
                parent[pe.th32ProcessID] = pe.th32ParentProcessID;
                exe[pe.th32ProcessID] = juce::String (pe.szExeFile);
            }
            CloseHandle (snap);
        }
        juce::uint64 creation (DWORD pid) const
        {
            auto it = created.find (pid);
            if (it != created.end()) return it->second;
            juce::uint64 t = 0;
            if (HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
            {
                FILETIME c, e, k, u;
                if (GetProcessTimes (h, &c, &e, &k, &u)) t = ((juce::uint64) c.dwHighDateTime << 32) | c.dwLowDateTime;
                CloseHandle (h);
            }
            created[pid] = t;
            return t;
        }
        DWORD parentOf (DWORD pid) const
        {
            auto it = parent.find (pid);
            if (it == parent.end() || it->second == 0 || it->second == pid) return 0;
            const auto pc = creation (it->second), cc = creation (pid);
            if (pc == 0 || cc == 0 || pc > cc) return 0;   // parent gone, or the pid now belongs to a younger process
            return it->second;
        }
        bool isAncestor (DWORD a, DWORD b) const   // a is b's parent, grandparent, ...
        {
            for (int depth = 0; depth < 64 && b != 0; ++depth)
            {
                b = parentOf (b);
                if (b == a) return true;
            }
            return false;
        }
    };
}

namespace AppCap
{
//==============================================================================
juce::String Target::normalisePath (const juce::String& p)
{
    juce::String s;
    bool inDigits = false;
    for (auto c : p.toLowerCase().replaceCharacter ('/', '\\'))
    {
        const bool d = juce::CharacterFunctions::isDigit (c);
        if (d && ! inDigits) s << '#';
        else if (! d) s << c;
        inDigits = d;
    }
    return s;
}

bool Target::matches (const juce::String& exeName, const juce::String& fullPath) const
{
    if (! exe.equalsIgnoreCase (exeName)) return false;
    return path.isEmpty() || normalisePath (path) == normalisePath (fullPath);
}

juce::String Target::describe() const
{
    if (path.isEmpty()) return exe;
    // the folder that tells programs with the same exe apart: ...\Picklecord\app-1.0.1\Discord.exe -> Picklecord
    auto dir = juce::File (path).getParentDirectory();
    for (int i = 0; i < 3 && dir.getFileName().isNotEmpty(); ++i)
    {
        const auto n = dir.getFileName();
        const bool generic = n.containsAnyOf ("0123456789") || n.equalsIgnoreCase ("bin") || n.equalsIgnoreCase ("application")
                              || n.equalsIgnoreCase ("x64") || n.equalsIgnoreCase ("release") || n.equalsIgnoreCase ("app")
                              || n.equalsIgnoreCase ("windowsapps") || n.startsWithIgnoreCase ("program files");
        if (! generic) return n.equalsIgnoreCase (juce::File (exe).getFileNameWithoutExtension()) ? exe : exe + " (" + n + ")";
        dir = dir.getParentDirectory();
    }
    return exe;
}

unsigned long selfPid() { return (unsigned long) GetCurrentProcessId(); }

juce::StringArray runningExes (const juce::StringArray& prefixes)
{
    juce::StringArray found;
    HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W pe {}; pe.dwSize = sizeof (pe);
    for (BOOL ok = Process32FirstW (snap, &pe); ok; ok = Process32NextW (snap, &pe))
    {
        const juce::String exe (pe.szExeFile);
        for (auto& p : prefixes) if (exe.startsWithIgnoreCase (p)) { found.addIfNotAlreadyThere (exe, true); break; }
    }
    CloseHandle (snap);
    return found;
}
juce::String processImagePath (unsigned long pid) { return processPath ((DWORD) pid); }

bool isSupported()
{
    static const bool ok = []
    {
        // process loopback arrived in Windows 10 2004 (build 19041)
        using RtlGetVersionFn = LONG (WINAPI*) (OSVERSIONINFOW*);
        auto fn = (RtlGetVersionFn) (void*) GetProcAddress (GetModuleHandleW (L"ntdll.dll"), "RtlGetVersion");
        OSVERSIONINFOW v {}; v.dwOSVersionInfoSize = sizeof (v);
        if (fn == nullptr || fn (&v) != 0) return false;
        return activateFn() != nullptr && (v.dwMajorVersion > 10 || (v.dwMajorVersion == 10 && v.dwBuildNumber >= 19041));
    }();
    return ok;
}

//==============================================================================
std::vector<SessionInfo> listSessions()
{
    ComScope com;
    std::map<DWORD, SessionInfo> byPid;
    IMMDeviceEnumerator* en = nullptr;
    IMMDeviceCollection* coll = nullptr;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &en)))
        return {};
    if (SUCCEEDED (en->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &coll)))
    {
        UINT count = 0; coll->GetCount (&count);
        for (UINT i = 0; i < count; ++i)
        {
            IMMDevice* dev = nullptr;
            if (FAILED (coll->Item (i, &dev))) continue;
            juce::String devName;
            IPropertyStore* props = nullptr;
            if (SUCCEEDED (dev->OpenPropertyStore (STGM_READ, &props)))
            {
                PROPVARIANT pv; PropVariantInit (&pv);
                if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) devName = juce::String (pv.pwszVal);
                PropVariantClear (&pv);
                props->Release();
            }
            IAudioSessionManager2* mgr = nullptr;
            IAudioSessionEnumerator* sessions = nullptr;
            if (SUCCEEDED (dev->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**) &mgr))
                && SUCCEEDED (mgr->GetSessionEnumerator (&sessions)))
            {
                int n = 0; sessions->GetCount (&n);
                for (int k = 0; k < n; ++k)
                {
                    IAudioSessionControl* ctl = nullptr;
                    IAudioSessionControl2* ctl2 = nullptr;
                    if (FAILED (sessions->GetSession (k, &ctl))) continue;
                    if (SUCCEEDED (ctl->QueryInterface (__uuidof (IAudioSessionControl2), (void**) &ctl2)))
                    {
                        DWORD pid = 0;
                        AudioSessionState state = AudioSessionStateExpired;
                        ctl2->GetState (&state);
                        if (ctl2->IsSystemSoundsSession() != S_OK && SUCCEEDED (ctl2->GetProcessId (&pid)) && pid != 0
                             && state != AudioSessionStateExpired)
                        {
                            auto& s = byPid[pid];
                            s.pid = pid;
                            s.devices.addIfNotAlreadyThere (devName);
                            if (state == AudioSessionStateActive) { s.active = true; s.activeDevices.addIfNotAlreadyThere (devName); }
                            if (s.displayName.isEmpty())
                            {
                                LPWSTR dn = nullptr;
                                if (SUCCEEDED (ctl2->GetDisplayName (&dn)) && dn != nullptr)
                                {
                                    const juce::String d (dn);
                                    if (! d.startsWithChar ('@')) s.displayName = d;   // "@%SystemRoot%\..." resource ids aren't names
                                    CoTaskMemFree (dn);
                                }
                            }
                        }
                    }
                    safeRelease (ctl2); safeRelease (ctl);
                }
            }
            safeRelease (sessions); safeRelease (mgr); safeRelease (dev);
        }
    }
    safeRelease (coll); safeRelease (en);

    ProcessTree tree;
    std::vector<SessionInfo> out;
    for (auto& [pid, s] : byPid)
    {
        s.path = processPath (pid);
        s.exe = s.path.isNotEmpty() ? juce::File (s.path).getFileName() : tree.exe[pid];
        s.parentPid = tree.parentOf (pid);
        if (s.exe.isEmpty()) continue;   // already gone
        out.push_back (s);
    }
    std::sort (out.begin(), out.end(), [] (const SessionInfo& a, const SessionInfo& b)
    {
        if (a.active != b.active) return a.active;
        return a.exe.compareIgnoreCase (b.exe) < 0;
    });
    return out;
}

juce::Image iconFor (const juce::String& exePath, int size)
{
    if (exePath.isEmpty()) return {};
    SHFILEINFOW sfi {};
    if (SHGetFileInfoW (exePath.toWideCharPointer(), 0, &sfi, sizeof (sfi), SHGFI_ICON | SHGFI_LARGEICON) == 0 || sfi.hIcon == nullptr)
        return {};
    juce::Image img (juce::Image::ARGB, size, size, true);
    // draw into a 32-bit DIB twice (on black and on white) and derive the alpha from the difference:
    // works for alpha icons and old mask-only ones alike
    BITMAPINFO bi {}; bi.bmiHeader.biSize = sizeof (bi.bmiHeader); bi.bmiHeader.biWidth = size; bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = CreateCompatibleDC (nullptr);
    void* bitsB = nullptr; void* bitsW = nullptr;
    HBITMAP bmB = CreateDIBSection (dc, &bi, DIB_RGB_COLORS, &bitsB, nullptr, 0);
    HBITMAP bmW = CreateDIBSection (dc, &bi, DIB_RGB_COLORS, &bitsW, nullptr, 0);
    if (bmB != nullptr && bmW != nullptr)
    {
        auto drawOn = [&] (HBITMAP bm, void* bits, BYTE fill)
        {
            auto old = SelectObject (dc, bm);
            memset (bits, fill, (size_t) size * (size_t) size * 4);
            DrawIconEx (dc, 0, 0, sfi.hIcon, size, size, 0, nullptr, DI_NORMAL);
            SelectObject (dc, old);
        };
        drawOn (bmB, bitsB, 0); drawOn (bmW, bitsW, 255);
        GdiFlush();
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
        auto* pb = (const juce::uint8*) bitsB; auto* pw = (const juce::uint8*) bitsW;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                const int o = (y * size + x) * 4;
                const int a = juce::jlimit (0, 255, 255 - (pw[o + 1] - pb[o + 1]));   // green channel difference
                // on black the pixel is premultiplied colour * alpha: un-premultiply for the image
                auto unp = [a] (int c) { return a > 0 ? juce::jlimit (0, 255, c * 255 / a) : 0; };
                bd.setPixelColour (x, y, juce::Colour ((juce::uint8) unp (pb[o + 2]), (juce::uint8) unp (pb[o + 1]), (juce::uint8) unp (pb[o]), (juce::uint8) a));
            }
    }
    if (bmB != nullptr) DeleteObject (bmB);
    if (bmW != nullptr) DeleteObject (bmW);
    DeleteDC (dc);
    DestroyIcon (sfi.hIcon);
    return img;
}

//==============================================================================
Selection choose (const std::vector<SessionInfo>& sessions, const Config& c, unsigned long ownPid)
{
    Selection sel;
    ProcessTree tree;
    const auto ownExe = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFileName();
    auto claimed = [&] (const SessionInfo& s)
    {
        for (auto& t : c.excluded) if (t.matches (s.exe, s.path)) return true;
        return false;
    };
    auto onCapturedDevice = [&] (const SessionInfo& s)
    {
        if (c.excludedDevices.isEmpty() || s.devices.isEmpty()) return false;
        for (auto& d : s.devices) if (! c.excludedDevices.contains (d)) return false;
        return true;
    };

    std::vector<const SessionInfo*> cand;
    std::vector<DWORD> keepOut { (DWORD) ownPid };   // trees that hold one of these would double or loop audio
    for (auto& s : sessions)
    {
        if (s.pid == 0 || s.pid == ownPid) continue;
        if (c.type == SourceEverything && s.exe.equalsIgnoreCase (ownExe)) { sel.skipped.add (s.exe + " (another VoxDeck)"); continue; }   // a second copy would feed back
        if (c.type == SourceApps)
        {
            bool want = false;
            for (auto& t : c.targets) if (t.matches (s.exe, s.path)) { want = true; break; }
            if (want) cand.push_back (&s);
        }
        else if (c.type == SourceEverything)
        {
            if (claimed (s))               { keepOut.push_back (s.pid); sel.skipped.add (s.exe + " (on another strip)"); }
            else if (onCapturedDevice (s)) { keepOut.push_back (s.pid); sel.skipped.add (s.exe + " (its device is on another strip)"); }
            else cand.push_back (&s);
        }
    }

    // A capture takes the whole process tree, so never pick a process that VoxDeck (or, for "everything else",
    // a claimed program) runs under - e.g. a launcher or explorer.exe that has made a sound once.
    std::vector<const SessionInfo*> ok;
    for (auto* s : cand)
    {
        bool bad = false;
        for (auto k : keepOut)
            if (tree.isAncestor ((DWORD) s->pid, k))
            {
                sel.skipped.add (s->exe + " (would also take " + (k == ownPid ? juce::String ("VoxDeck") : tree.exe[k]) + ")");
                bad = true; break;
            }
        if (! bad) ok.push_back (s);
    }
    // ...and a child of a process we already take comes along with it (Chrome, Discord: one tree, many sessions)
    for (auto* s : ok)
    {
        bool covered = false;
        for (auto* o : ok) if (o != s && tree.isAncestor ((DWORD) o->pid, (DWORD) s->pid)) { covered = true; break; }
        if (! covered) sel.pids.push_back (s->pid);
    }
    return sel;
}

//==============================================================================
void ProcessCapture::start (unsigned long p)
{
    stop();
    pid = p;
    process = OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD) p);
    fifo.reset();
    fifo.setProducerRate (48000.0);
    framesIn = 0;
    stopFlag = false;
    running = true;
    thread = std::thread ([this] { run(); });
}

void ProcessCapture::stop()
{
    stopFlag = true;
    if (thread.joinable()) thread.join();
    running = false;
    if (process != nullptr) { CloseHandle ((HANDLE) process); process = nullptr; }
}

bool ProcessCapture::hasExited() const
{
    return process == nullptr || WaitForSingleObject ((HANDLE) process, 0) == WAIT_OBJECT_0;
}

juce::String ProcessCapture::getStatus() const
{
    const juce::ScopedLock sl (statusLock);
    return status;
}

void ProcessCapture::run()
{
    auto setStatus = [this] (const juce::String& s) { const juce::ScopedLock sl (statusLock); status = s; };
    CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    IAudioClient* client = nullptr;
    IAudioCaptureClient* cap = nullptr;
    HANDLE ready = nullptr;
    auto finish = [&] (const juce::String& why)
    {
        if (client != nullptr) client->Stop();
        safeRelease (cap); safeRelease (client);
        if (ready != nullptr) CloseHandle (ready);
        if (why.isNotEmpty()) setStatus (why);
        CoUninitialize();
        running = false;
    };

    auto fn = activateFn();
    if (fn == nullptr) { finish ("Process capture needs Windows 10 2004 or newer"); return; }

    VdActivationParams params {};
    params.ActivationType = VdActivationProcessLoopback;
    params.ProcessLoopbackParams.TargetProcessId = (DWORD) pid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = VdIncludeTargetTree;
    PROPVARIANT pv {}; pv.vt = VT_BLOB; pv.blob.cbSize = sizeof (params); pv.blob.pBlobData = (BYTE*) &params;

    auto* handler = new ActivateHandler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = fn (kProcessLoopbackDevice, __uuidof (IAudioClient), &pv, handler, &op);
    if (SUCCEEDED (hr))
    {
        for (int waited = 0; waited < 5000 && ! stopFlag.load(); waited += 50)
            if (WaitForSingleObject (handler->done, 50) == WAIT_OBJECT_0) break;
        if (WaitForSingleObject (handler->done, 0) == WAIT_OBJECT_0 && SUCCEEDED (handler->hr) && handler->client != nullptr)
        { client = handler->client; client->AddRef(); }
        else hr = FAILED (handler->hr) ? handler->hr : E_FAIL;
    }
    safeRelease (op);
    handler->Release();
    if (client == nullptr) { finish ("Can't capture this app (0x" + juce::String::toHexString ((int) hr) + ")"); return; }

    // process loopback has no mix format of its own: ask for 48 kHz float stereo and let Windows convert
    WAVEFORMATEX wf {};
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT; wf.nChannels = 2; wf.nSamplesPerSec = 48000; wf.wBitsPerSample = 32;
    wf.nBlockAlign = 8; wf.nAvgBytesPerSec = 48000 * 8;
    ready = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200000, 0, &wf, nullptr);
    if (FAILED (hr) || FAILED (client->SetEventHandle (ready)) || FAILED (client->GetService (__uuidof (IAudioCaptureClient), (void**) &cap)))
    { finish ("Capture init failed (0x" + juce::String::toHexString ((int) hr) + ")"); return; }

    client->Start();
    setStatus ("Capturing");
    RtThread::boostCurrent (false);   // MMCSS "Pro Audio", high, like the device loopback
    std::vector<float> L (96000), R (96000);
    juce::uint32 lastData = juce::Time::getMillisecondCounter();
    while (! stopFlag.load())
    {
        WaitForSingleObject (ready, 20);
        UINT32 packet = 0;
        bool got = false;
        while (SUCCEEDED (cap->GetNextPacketSize (&packet)) && packet > 0)
        {
            BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
            if (FAILED (cap->GetBuffer (&data, &frames, &flags, nullptr, nullptr))) break;
            if (frames > L.size()) { cap->ReleaseBuffer (frames); continue; }
            float pk = 0.0f;
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || data == nullptr)
            {
                std::fill (L.begin(), L.begin() + frames, 0.0f); std::fill (R.begin(), R.begin() + frames, 0.0f);
            }
            else
            {
                auto* f = (const float*) data;
                for (UINT32 i = 0; i < frames; ++i)
                {
                    L[i] = f[i * 2]; R[i] = f[i * 2 + 1];
                    pk = juce::jmax (pk, std::abs (L[i]), std::abs (R[i]));
                }
            }
            cap->ReleaseBuffer (frames);
            if (frames > 0)
            {
                fifo.push (L.data(), R.data(), (int) frames);
                framesIn += frames;
                for (float cur = peak.load(); pk > cur && ! peak.compare_exchange_weak (cur, pk);) {}
                got = true;
            }
        }
        const auto now = juce::Time::getMillisecondCounter();
        if (got) lastData = now;
        else if (now - lastData >= 30)
        {
            // The app isn't playing and Windows sends nothing: keep the bridge fed with silence so it doesn't
            // count dropouts (or start late) while the app is quiet. Only up to a small cushion.
            std::fill (L.begin(), L.begin() + 480, 0.0f); std::fill (R.begin(), R.begin() + 480, 0.0f);
            for (juce::uint32 t = lastData; now - t >= 10 && fifo.getFill() < 1440; t += 10) fifo.push (L.data(), R.data(), 480);
            lastData = now - 20;
        }
    }
    finish ("Stopped");
}

//==============================================================================
Source::Source()
{
    tmpL.allocate (kMaxBlock, true);
    tmpR.allocate (kMaxBlock, true);
}

void Source::setConfig (const Config& c)
{
    { std::lock_guard<std::mutex> g (cfgLock); cfg = c; }
    pollNow();
}

Config Source::getConfig() const
{
    std::lock_guard<std::mutex> g (cfgLock);
    return cfg;
}

void Source::start()
{
    stop();
    quit = false;
    deadUnderruns = 0;
    wake = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    running = true;
    thread = std::thread ([this] { pollLoop(); });
}

void Source::stop()
{
    if (! thread.joinable()) { running = false; return; }
    quit = true;
    SetEvent ((HANDLE) wake);
    thread.join();
    CloseHandle ((HANDLE) wake); wake = nullptr;
    running = false;
}

void Source::pollNow()
{
    if (wake != nullptr) SetEvent ((HANDLE) wake);
}

void Source::pollLoop()
{
    ComScope com;
    while (! quit.load())
    {
        poll();
        ++polls;
        WaitForSingleObject ((HANDLE) wake, 1000);
    }
    std::lock_guard<std::mutex> g (cfgLock);
    for (auto& s : slots) if (s.active.load()) retire (s);
}

void Source::retire (Slot& s)
{
    s.active = false;
    while (s.busy.load()) std::this_thread::yield();   // the audio thread finishes its pull first
    deadUnderruns += s.cap->getFifo().getUnderruns();
    s.cap->stop();
}

void Source::poll()
{
    const auto sessions = listSessions();
    Config c = getConfig();
    auto sel = choose (sessions, c, selfPid());
    if (testFilter) sel.pids.erase (std::remove_if (sel.pids.begin(), sel.pids.end(), [] (unsigned long p) { return ! testFilter (p); }), sel.pids.end());

    std::lock_guard<std::mutex> g (cfgLock);
    skippedNow = sel.skipped;
    // drop what's gone or no longer wanted
    for (auto& s : slots)
        if (s.active.load())
        {
            const bool wanted = std::find (sel.pids.begin(), sel.pids.end(), s.cap->getPid()) != sel.pids.end();
            if (! wanted || s.cap->hasExited() || ! s.cap->isRunning()) retire (s);
        }
    // attach what's new (a restarted app comes back here with its new pid)
    for (auto pid : sel.pids)
    {
        bool have = false;
        for (auto& s : slots) if (s.active.load() && s.cap->getPid() == pid) { have = true; break; }
        if (have) continue;
        for (auto& s : slots)
        {
            if (s.active.load()) continue;
            if (s.cap == nullptr) s.cap = std::make_unique<ProcessCapture>();
            s.cap->start (pid);
            s.name = "?";
            for (auto& ss : sessions) if (ss.pid == pid) { s.name = ss.exe; break; }
            s.active = true;
            break;
        }
    }
}

bool Source::pull (float* l, float* r, int n, double consumerRate)
{
    juce::FloatVectorOperations::clear (l, n);
    juce::FloatVectorOperations::clear (r, n);
    if (! running.load() || n > kMaxBlock) return false;
    bool any = false;
    for (auto& s : slots)
    {
        if (! s.active.load()) continue;
        s.busy = true;
        if (s.active.load())
        {
            s.cap->getFifo().pull (tmpL.get(), tmpR.get(), n, consumerRate);
            juce::FloatVectorOperations::add (l, tmpL.get(), n);
            juce::FloatVectorOperations::add (r, tmpR.get(), n);
            any = true;
        }
        s.busy = false;
    }
    return any;
}

std::vector<unsigned long> Source::capturedPids() const
{
    std::lock_guard<std::mutex> g (cfgLock);
    std::vector<unsigned long> v;
    for (auto& s : slots) if (s.active.load()) v.push_back (s.cap->getPid());
    return v;
}

juce::StringArray Source::capturedNames() const
{
    std::lock_guard<std::mutex> g (cfgLock);
    juce::StringArray v;
    for (auto& s : slots) if (s.active.load()) v.addIfNotAlreadyThere (s.name);
    return v;
}

int Source::getSplices() const
{
    int k = 0;
    for (auto& s : slots) if (s.active.load()) k += s.cap->getFifo().getSplices();
    return k;
}

int Source::getUnderruns() const
{
    std::lock_guard<std::mutex> g (cfgLock);
    int u = deadUnderruns;
    for (auto& s : slots) if (s.active.load()) u += s.cap->getFifo().getUnderruns();
    return u;
}

int Source::getTarget() const
{
    std::lock_guard<std::mutex> g (cfgLock);
    int t = 0;
    for (auto& s : slots) if (s.active.load()) t = juce::jmax (t, s.cap->getFifo().getTarget());
    return t;
}

juce::String Source::getStatus() const
{
    if (! running.load()) return "off";
    const auto names = capturedNames();
    const auto c = getConfig();
    juce::String s;
    if (names.isEmpty())
    {
        if (c.type == SourceApps)
        {
            juce::StringArray want; for (auto& t : c.targets) want.add (t.describe());
            s = want.isEmpty() ? juce::String ("no apps picked") : "waiting for " + want.joinIntoString (", ");
        }
        else s = "nothing else is playing";
    }
    else s = "Capturing " + names.joinIntoString (", ");
    std::lock_guard<std::mutex> g (cfgLock);
    if (skippedNow.size() > 0) s << "\nLeft out: " << skippedNow.joinIntoString (", ");
    return s;
}

//==============================================================================
static IMMDevice* findRender (IMMDeviceEnumerator* en, const juce::String& name)
{
    IMMDevice* found = nullptr;
    IMMDeviceCollection* coll = nullptr;
    if (FAILED (en->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &coll))) return nullptr;
    UINT count = 0; coll->GetCount (&count);
    for (UINT i = 0; i < count && found == nullptr; ++i)
    {
        IMMDevice* d = nullptr;
        if (FAILED (coll->Item (i, &d))) continue;
        IPropertyStore* props = nullptr;
        if (SUCCEEDED (d->OpenPropertyStore (STGM_READ, &props)))
        {
            PROPVARIANT pv; PropVariantInit (&pv);
            if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && juce::String (pv.pwszVal) == name)
            { found = d; d = nullptr; }
            PropVariantClear (&pv);
            props->Release();
        }
        safeRelease (d);
    }
    coll->Release();
    return found;
}

int runToneProcess (const juce::String& device, double hz, double seconds)
{
    ComScope com;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &en))) return 2;
    IMMDevice* dev = findRender (en, device);
    en->Release();
    if (dev == nullptr) return 3;   // never fall back to the default device: that would be audible
    IAudioClient* client = nullptr;
    IAudioRenderClient* rc = nullptr;
    WAVEFORMATEX* wf = nullptr;
    int result = 4;
    HANDLE ev = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    if (SUCCEEDED (dev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client))
        && SUCCEEDED (client->GetMixFormat (&wf))
        && SUCCEEDED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200000, 0, wf, nullptr))
        && SUCCEEDED (client->SetEventHandle (ev))
        && SUCCEEDED (client->GetService (__uuidof (IAudioRenderClient), (void**) &rc)))
    {
        bool isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE) isFloat = ((WAVEFORMATEXTENSIBLE*) wf)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        const int ch = wf->nChannels;
        const double sr = wf->nSamplesPerSec;
        UINT32 bufFrames = 0; client->GetBufferSize (&bufFrames);
        double phase = 0.0;
        const double inc = juce::MathConstants<double>::twoPi * hz / sr;
        client->Start();
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        while (seconds <= 0.0 || juce::Time::getMillisecondCounterHiRes() - t0 < seconds * 1000.0)
        {
            WaitForSingleObject (ev, 50);
            UINT32 pad = 0; client->GetCurrentPadding (&pad);
            const UINT32 n = bufFrames - pad;
            if (n == 0) continue;
            BYTE* data = nullptr;
            if (FAILED (rc->GetBuffer (n, &data))) break;
            for (UINT32 i = 0; i < n; ++i)
            {
                const float v = 0.25f * (float) std::sin (phase);   // -12 dBFS
                phase += inc; if (phase > juce::MathConstants<double>::twoPi) phase -= juce::MathConstants<double>::twoPi;
                for (int c = 0; c < ch; ++c)
                {
                    if (isFloat && wf->wBitsPerSample == 32) ((float*) data)[i * ch + c] = v;
                    else if (wf->wBitsPerSample == 16) ((int16_t*) data)[i * ch + c] = (int16_t) (v * 32767.0f);
                }
            }
            rc->ReleaseBuffer (n, 0);
        }
        client->Stop();
        result = 0;
    }
    safeRelease (rc); safeRelease (client);
    if (wf != nullptr) CoTaskMemFree (wf);
    dev->Release();
    CloseHandle (ev);
    return result;
}

int setSessionVolume (unsigned long pid, float volume, bool mute)
{
    ComScope com;
    int changed = 0;
    IMMDeviceEnumerator* en = nullptr;
    IMMDeviceCollection* coll = nullptr;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &en))) return 0;
    if (SUCCEEDED (en->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &coll)))
    {
        UINT count = 0; coll->GetCount (&count);
        for (UINT i = 0; i < count; ++i)
        {
            IMMDevice* dev = nullptr;
            IAudioSessionManager2* mgr = nullptr;
            IAudioSessionEnumerator* se = nullptr;
            if (SUCCEEDED (coll->Item (i, &dev)) && SUCCEEDED (dev->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**) &mgr))
                && SUCCEEDED (mgr->GetSessionEnumerator (&se)))
            {
                int n = 0; se->GetCount (&n);
                for (int k = 0; k < n; ++k)
                {
                    IAudioSessionControl* ctl = nullptr; IAudioSessionControl2* ctl2 = nullptr; ISimpleAudioVolume* vol = nullptr;
                    DWORD p = 0;
                    if (SUCCEEDED (se->GetSession (k, &ctl)) && SUCCEEDED (ctl->QueryInterface (__uuidof (IAudioSessionControl2), (void**) &ctl2))
                        && SUCCEEDED (ctl2->GetProcessId (&p)) && p == (DWORD) pid
                        && SUCCEEDED (ctl->QueryInterface (__uuidof (ISimpleAudioVolume), (void**) &vol)))
                    {
                        vol->SetMasterVolume (volume, nullptr);
                        vol->SetMute (mute ? TRUE : FALSE, nullptr);
                        ++changed;
                    }
                    safeRelease (vol); safeRelease (ctl2); safeRelease (ctl);
                }
            }
            safeRelease (se); safeRelease (mgr); safeRelease (dev);
        }
    }
    safeRelease (coll); safeRelease (en);
    return changed;
}
}
