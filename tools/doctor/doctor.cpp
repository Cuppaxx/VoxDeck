// "VoxDeck Audio Doctor": one double-click that checks the part of the Windows audio setup VoxDeck itself cannot see.
//
// VoxDeck reads its own routing but NOT the two Windows-wide settings that keep breaking a Discord streamer's PC: the
// DEFAULT PLAYBACK device (plus the separate "communication" default) and the DEFAULT RECORDING device (microphone).
// They quietly reset to "CABLE Input" (the Discord mic cable), so the whole PC plays into the mic: the user hears
// nothing and their friends hear the PC. This tool shows every playback/recording device, which are the Windows
// defaults, which programs play where, and whether VB-CABLE / Voicemeeter / VoxDeck are present; writes a plain-English
// report to the Desktop + clipboard; and - only if asked, one step at a time - puts the Windows default output (and
// optionally the mic) back on a REAL device.
//
// Plain Win32, no JUCE, static CRT (/MT): one self-contained .exe, nothing to install. Built by CMakeLists.txt as
// "VoxDeck Audio Doctor.exe". Flags: --dryrun = change nothing (prints "WOULD set ..."), safe for a test machine;
// --report-only = just write the report and exit (handy for scripts).
//
// It NEVER sets a virtual device (CABLE / VB-Audio / Voicemeeter / Steam Streaming / "Virtual") as a default - that is
// the very bug it exists to fix. Every change asks first. It cannot touch Discord's own in-app settings; instead the
// report tells the user the exact Discord clicks.
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>                      // WAVEFORMATEX (used in the IPolicyConfig declaration)
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>   // PKEY_Device_FriendlyName
#include <tlhelp32.h>
#include <shellapi.h>
#include <shlobj.h>                           // SHGetFolderPathW (Desktop)
#include <cstdio>                             // swprintf
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>
#include <map>
#include <set>

#ifndef DOCTOR_NAME
 #define DOCTOR_NAME "VoxDeck Audio Doctor"
#endif
#define DOCTOR_WIDEN2(x) L##x
#define DOCTOR_WIDEN(x) DOCTOR_WIDEN2(x)
static const wchar_t* const kTitle = DOCTOR_WIDEN (DOCTOR_NAME);

// The undocumented IPolicyConfig interface (a.k.a. the Windows 7+ "IPolicyConfigVista" family) - the only way, short of
// a GUI click, to change the Windows default device. The CLSID and IID below are the long-standing values used by
// EarTrumpet, nircmd, EndPointController and similar tools, and work on Windows 7 through 11. We only ever call
// SetDefaultEndpoint; the earlier vtable slots must stay present and IN THIS ORDER so that slot lands at the right
// offset - do NOT reorder or delete any of them - but their exact parameter types do not matter (we never call them).
// ERole (eConsole / eMultimedia / eCommunications) comes from mmdeviceapi.h.
struct DeviceShareMode;   // opaque: only used by methods we never call

struct IPolicyConfig : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat        (PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat     (PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat   (PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat     (PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod (PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod (PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode        (PCWSTR, DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode        (PCWSTR, DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue    (PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue    (PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint  (PCWSTR wszDeviceId, ERole eRole) = 0;   // <- the one we call
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility (PCWSTR, INT) = 0;
};

static const CLSID CLSID_PolicyConfig = { 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };
static const IID   IID_IPolicyConfig  = { 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };

template <typename T> static void safeRelease (T*& p) { if (p != nullptr) { p->Release(); p = nullptr; } }

static int ask (const std::wstring& text, UINT flags) { return MessageBoxW (nullptr, text.c_str(), kTitle, flags | MB_SETFOREGROUND); }

static std::wstring lower (std::wstring s)
{
    for (auto& c : s) c = (wchar_t) towlower (c);
    return s;
}

static bool contains (const std::wstring& hay, const wchar_t* needle)
{
    return lower (hay).find (lower (needle)) != std::wstring::npos;
}

// A device nobody really listens to through speakers/headphones: a cable or a mixer's virtual port. Mirrors the
// routingIsVirtual() check in Source\EngineApps.cpp so the doctor flags exactly what VoxDeck would.
static bool isVirtual (const std::wstring& name)
{
    return contains (name, L"CABLE") || contains (name, L"VB-Audio") || contains (name, L"VoiceMeeter")
        || contains (name, L"Virtual") || contains (name, L"Steam Streaming");
}

// The Windows user name must not leak into the report (it ships to whoever is helping): turn C:\Users\Bob\... into
// %USERPROFILE%\... Mirrors hideUser() in Source\MainComponent.cpp.
static std::wstring hideUser (std::wstring t)
{
    wchar_t home[MAX_PATH * 2] {};
    const DWORD n = GetEnvironmentVariableW (L"USERPROFILE", home, (DWORD) (sizeof (home) / sizeof (home[0])));
    if (n > 3 && n < sizeof (home) / sizeof (home[0]))
    {
        const std::wstring h (home), lc = lower (h);
        std::wstring lt = lower (t);
        for (size_t i = lt.find (lc); i != std::wstring::npos; i = lt.find (lc, i + 1))
        {
            t.replace (i, h.size(), L"%USERPROFILE%");
            lt.replace (i, h.size(), L"%USERPROFILE%");
        }
    }
    return t;
}

static std::string toUtf8 (const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), nullptr, 0, nullptr, nullptr);
    std::string s ((size_t) n, '\0');
    WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

// Running processes whose exe name starts with `prefix` (case ignored); pid -> exe name.
static std::map<DWORD, std::wstring> findProcs (const wchar_t* prefix)
{
    std::map<DWORD, std::wstring> out;
    const std::wstring want = lower (prefix);
    HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe {}; pe.dwSize = sizeof (pe);
    for (BOOL ok = Process32FirstW (snap, &pe); ok; ok = Process32NextW (snap, &pe))
        if (lower (pe.szExeFile).compare (0, want.size(), want) == 0)
            out[pe.th32ProcessID] = pe.szExeFile;
    CloseHandle (snap);
    return out;
}

// Full image path of a process (so we can show where Discord et al. actually run from, de-user-named later).
static std::wstring imagePath (DWORD pid)
{
    std::wstring path;
    if (HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
    {
        wchar_t buf[MAX_PATH * 2] {};
        DWORD n = (DWORD) (sizeof (buf) / sizeof (buf[0]));
        if (QueryFullProcessImageNameW (h, 0, buf, &n)) path.assign (buf, n);
        CloseHandle (h);
    }
    return path;
}

static std::wstring fileNameOf (const std::wstring& path)
{
    const auto i = path.find_last_of (L"\\/");
    return i == std::wstring::npos ? path : path.substr (i + 1);
}

// "1.2.4" from an exe's version resource, or empty if it has none.
static std::wstring fileVersion (const std::wstring& path)
{
    DWORD dummy = 0;
    const DWORD size = GetFileVersionInfoSizeW (path.c_str(), &dummy);
    if (size == 0) return {};
    std::vector<unsigned char> data (size);
    if (! GetFileVersionInfoW (path.c_str(), 0, size, data.data())) return {};
    VS_FIXEDFILEINFO* fi = nullptr; UINT len = 0;
    if (! VerQueryValueW (data.data(), L"\\", (void**) &fi, &len) || fi == nullptr) return {};
    return std::to_wstring (HIWORD (fi->dwFileVersionMS)) + L"." + std::to_wstring (LOWORD (fi->dwFileVersionMS))
         + L"." + std::to_wstring (HIWORD (fi->dwFileVersionLS));
}

// VoxDeck's install folder from its Apps & features entry (installer\install.ps1 writes it, per user).
static std::wstring installedVoxDeckExe()
{
    wchar_t buf[MAX_PATH * 2] {}; DWORD size = sizeof (buf);
    if (RegGetValueW (HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VoxDeck",
                      L"InstallLocation", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS && buf[0] != 0)
    {
        std::wstring dir (buf);
        while (! dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        return dir + L"\\VoxDeck.exe";
    }
    return {};
}

struct Device
{
    std::wstring id;      // the opaque endpoint id string (what IPolicyConfig::SetDefaultEndpoint wants)
    std::wstring name;    // the friendly name the user sees in Windows
    bool active = false;  // plugged in and enabled right now
    bool virt = false;    // a cable / mixer port, not real speakers or a real mic
};

// Every render (playback) or capture (recording) endpoint, friendly name and id, with active/virtual flags.
static std::vector<Device> enumEndpoints (IMMDeviceEnumerator* en, EDataFlow flow)
{
    std::vector<Device> out;
    IMMDeviceCollection* coll = nullptr;
    // Everything except "not present" hardware, so a disabled or unplugged device still shows up in the report.
    if (FAILED (en->EnumAudioEndpoints (flow, DEVICE_STATE_ACTIVE | DEVICE_STATE_DISABLED | DEVICE_STATE_UNPLUGGED, &coll)) || coll == nullptr)
        return out;
    UINT count = 0; coll->GetCount (&count);
    for (UINT i = 0; i < count; ++i)
    {
        IMMDevice* dev = nullptr;
        if (FAILED (coll->Item (i, &dev)) || dev == nullptr) continue;
        Device d;
        LPWSTR id = nullptr;
        if (SUCCEEDED (dev->GetId (&id)) && id != nullptr) { d.id = id; CoTaskMemFree (id); }
        DWORD state = 0;
        if (SUCCEEDED (dev->GetState (&state))) d.active = (state == DEVICE_STATE_ACTIVE);
        IPropertyStore* props = nullptr;
        if (SUCCEEDED (dev->OpenPropertyStore (STGM_READ, &props)) && props != nullptr)
        {
            PROPVARIANT pv; PropVariantInit (&pv);
            if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) d.name = pv.pwszVal;
            PropVariantClear (&pv);
            props->Release();
        }
        d.virt = isVirtual (d.name);
        if (! d.id.empty()) out.push_back (d);
        safeRelease (dev);
    }
    safeRelease (coll);
    return out;
}

// The id of the current default endpoint for one data-flow + role, or empty if there is none.
static std::wstring defaultId (IMMDeviceEnumerator* en, EDataFlow flow, ERole role)
{
    std::wstring result;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED (en->GetDefaultAudioEndpoint (flow, role, &dev)) && dev != nullptr)
    {
        LPWSTR id = nullptr;
        if (SUCCEEDED (dev->GetId (&id)) && id != nullptr) { result = id; CoTaskMemFree (id); }
    }
    safeRelease (dev);
    return result;
}

static const Device* byId (const std::vector<Device>& list, const std::wstring& id)
{
    if (id.empty()) return nullptr;
    for (auto& d : list) if (d.id == id) return &d;
    return nullptr;
}

static std::wstring nameOf (const std::vector<Device>& list, const std::wstring& id)
{
    const Device* d = byId (list, id);
    return d != nullptr ? d->name : (id.empty() ? std::wstring (L"(none)") : std::wstring (L"(unknown device)"));
}

struct Sess { std::wstring exe, path; std::set<std::wstring> devices, activeDevices; };

// Which programs are playing (or ready to play) audio and on which playback device - mirrors AppCapture.cpp's
// listSessions(): walk each render endpoint's audio sessions, map every session to its process.
static std::vector<Sess> listSessions (IMMDeviceEnumerator* en)
{
    std::map<DWORD, Sess> byPid;
    IMMDeviceCollection* coll = nullptr;
    if (FAILED (en->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &coll)) || coll == nullptr) return {};
    UINT count = 0; coll->GetCount (&count);
    for (UINT i = 0; i < count; ++i)
    {
        IMMDevice* dev = nullptr;
        if (FAILED (coll->Item (i, &dev)) || dev == nullptr) continue;
        std::wstring devName;
        IPropertyStore* props = nullptr;
        if (SUCCEEDED (dev->OpenPropertyStore (STGM_READ, &props)) && props != nullptr)
        {
            PROPVARIANT pv; PropVariantInit (&pv);
            if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) devName = pv.pwszVal;
            PropVariantClear (&pv);
            props->Release();
        }
        IAudioSessionManager2* mgr = nullptr;
        IAudioSessionEnumerator* sessions = nullptr;
        if (SUCCEEDED (dev->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**) &mgr)) && mgr != nullptr
            && SUCCEEDED (mgr->GetSessionEnumerator (&sessions)) && sessions != nullptr)
        {
            int n = 0; sessions->GetCount (&n);
            for (int k = 0; k < n; ++k)
            {
                IAudioSessionControl* ctl = nullptr;
                IAudioSessionControl2* ctl2 = nullptr;
                if (FAILED (sessions->GetSession (k, &ctl)) || ctl == nullptr) continue;
                if (SUCCEEDED (ctl->QueryInterface (__uuidof (IAudioSessionControl2), (void**) &ctl2)) && ctl2 != nullptr)
                {
                    DWORD pid = 0;
                    AudioSessionState state = AudioSessionStateExpired;
                    ctl2->GetState (&state);
                    if (ctl2->IsSystemSoundsSession() != S_OK && SUCCEEDED (ctl2->GetProcessId (&pid)) && pid != 0
                        && state != AudioSessionStateExpired)
                    {
                        auto& s = byPid[pid];
                        s.devices.insert (devName);
                        if (state == AudioSessionStateActive) s.activeDevices.insert (devName);
                    }
                }
                safeRelease (ctl2); safeRelease (ctl);
            }
        }
        safeRelease (sessions); safeRelease (mgr); safeRelease (dev);
    }
    safeRelease (coll);

    std::vector<Sess> out;
    for (auto& [pid, s] : byPid)
    {
        s.path = imagePath (pid);
        s.exe = s.path.empty() ? std::wstring (L"(pid ") + std::to_wstring (pid) + L")" : fileNameOf (s.path);
        out.push_back (s);
    }
    return out;
}

// Set one real device as the default for all three roles via IPolicyConfig. Guarded so it can never promote a virtual
// device. Returns true if Windows accepted the change (or, in dry-run, if it would have been attempted).
static bool setDefault (IPolicyConfig* pc, const Device& d, bool dryrun, std::wstring& err)
{
    if (d.virt)   // belt-and-braces: callers only pass real devices, but never set a cable as a default
    {
        err = L"refused: '" + d.name + L"' is a virtual device";
        return false;
    }
    if (dryrun || pc == nullptr) return true;   // dry-run: the caller prints "WOULD set ..." instead
    for (ERole role : { eConsole, eMultimedia, eCommunications })
    {
        const HRESULT hr = pc->SetDefaultEndpoint (d.id.c_str(), role);
        if (FAILED (hr))
        {
            wchar_t buf[64] {};
            swprintf (buf, 64, L"SetDefaultEndpoint failed (0x%08lX)", (unsigned long) hr);
            err = buf;
            return false;
        }
    }
    return true;
}

// Ask the user, one real device at a time, which should become the default; set it when they say yes.
// `label` is "playback (speakers)" or "recording (microphone)". Returns the device chosen, or nullptr.
static const Device* offerFix (IPolicyConfig* pc, const std::vector<Device>& list, const wchar_t* label, bool dryrun)
{
    for (auto& d : list)
    {
        if (d.virt || ! d.active) continue;   // only real, usable hardware
        const std::wstring q = std::wstring (L"Set Windows ") + label + L" to:\n\n    " + d.name + L"\n\n"
                             + (dryrun ? L"(dry run - nothing will actually change)\n\n" : L"")
                             + L"[Yes] use this one    [No] show me the next one    [Cancel] leave it alone";
        const int r = ask (q, MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return nullptr;
        if (r == IDYES)
        {
            std::wstring err;
            if (setDefault (pc, d, dryrun, err))
                return &d;
            ask (L"Couldn't set that device:\n\n" + err + L"\n\nTry another?", MB_OK | MB_ICONWARNING);
        }
    }
    ask (std::wstring (L"No more real ") + label + L" devices to try.", MB_OK | MB_ICONINFORMATION);
    return nullptr;
}

// Write the report to the Desktop as "VoxDeck Audio Report <date>.txt" (UTF-8 with BOM so Notepad shows the bullets).
static std::wstring writeToDesktop (const std::wstring& report)
{
    wchar_t desktop[MAX_PATH] {};
    if (FAILED (SHGetFolderPathW (nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, SHGFP_TYPE_CURRENT, desktop))) return {};
    SYSTEMTIME st {}; GetLocalTime (&st);
    wchar_t stamp[32] {};
    swprintf (stamp, 32, L"%04u-%02u-%02u", st.wYear, st.wMonth, st.wDay);
    const std::wstring path = std::wstring (desktop) + L"\\VoxDeck Audio Report " + stamp + L".txt";
    HANDLE h = CreateFileW (path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    const std::string utf8 = toUtf8 (report);
    const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    DWORD wrote = 0;
    WriteFile (h, bom, 3, &wrote, nullptr);
    if (! utf8.empty()) WriteFile (h, utf8.data(), (DWORD) utf8.size(), &wrote, nullptr);
    CloseHandle (h);
    return path;
}

static void copyToClipboard (const std::wstring& text)
{
    if (! OpenClipboard (nullptr)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof (wchar_t);
    if (HGLOBAL mem = GlobalAlloc (GMEM_MOVEABLE, bytes))
    {
        if (void* p = GlobalLock (mem))
        {
            memcpy (p, text.c_str(), bytes);
            GlobalUnlock (mem);
            SetClipboardData (CF_UNICODETEXT, mem);   // the clipboard owns `mem` now
        }
        else GlobalFree (mem);
    }
    CloseClipboard();
}

int WINAPI wWinMain (HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int)
{
    const std::wstring cmd = lower (lpCmdLine != nullptr ? lpCmdLine : L"");
    const bool dryrun     = cmd.find (L"--dryrun") != std::wstring::npos;
    const bool reportOnly = cmd.find (L"--report-only") != std::wstring::npos;

    // STA, as required for IPolicyConfig and the session managers used here.
    const HRESULT ci = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
    const bool comOwned = SUCCEEDED (ci);   // S_FALSE = already initialised; still balance with CoUninitialize

    IMMDeviceEnumerator* en = nullptr;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &en)) || en == nullptr)
    {
        ask (L"Windows wouldn't let me read the audio devices (no device enumerator). Nothing was changed.", MB_OK | MB_ICONERROR);
        if (comOwned) CoUninitialize();
        return 1;
    }

    // ---- 1. read everything ----
    std::vector<Device> render  = enumEndpoints (en, eRender);
    std::vector<Device> capture = enumEndpoints (en, eCapture);
    const std::wstring defRenderConsole  = defaultId (en, eRender,  eConsole);
    const std::wstring defRenderMulti    = defaultId (en, eRender,  eMultimedia);
    const std::wstring defRenderComms    = defaultId (en, eRender,  eCommunications);
    const std::wstring defCaptureConsole = defaultId (en, eCapture, eConsole);
    const std::wstring defCaptureMulti   = defaultId (en, eCapture, eMultimedia);
    const std::wstring defCaptureComms   = defaultId (en, eCapture, eCommunications);
    std::vector<Sess> sessions = listSessions (en);

    // ---- 2. what software is present ----
    bool cableSeen = false, voicemeeterSeen = false;
    for (const auto* list : { &render, &capture })
        for (auto& d : *list)
        {
            if (contains (d.name, L"CABLE")) cableSeen = true;
            if (contains (d.name, L"VoiceMeeter")) voicemeeterSeen = true;
        }
    const auto vmProcs  = findProcs (L"voicemeeter");
    const auto voxProcs = findProcs (L"VoxDeck");
    const std::wstring voxExe = installedVoxDeckExe();
    const std::wstring voxVer = voxExe.empty() ? std::wstring() : fileVersion (voxExe);

    // ---- 3. build the verdict (short, blunt, non-techie) ----
    std::vector<std::wstring> verdict;
    const Device* dRc = byId (render, defRenderConsole);
    const Device* dRcomm = byId (render, defRenderComms);
    const Device* dCc = byId (capture, defCaptureConsole);
    const Device* dCcomm = byId (capture, defCaptureComms);

    if (dRc != nullptr && dRc->virt)
        verdict.push_back (L"PROBLEM: Windows is sending all sound to '" + dRc->name + L"' - that's not speakers or headphones. "
                           L"You'll hear nothing and your friends may hear your whole PC.");
    else if (dRc != nullptr)
        verdict.push_back (L"OK: Windows output is '" + dRc->name + L"'.");
    else
        verdict.push_back (L"PROBLEM: Windows has no default playback device set.");

    if (dRcomm != nullptr && dRcomm->virt && (dRc == nullptr || dRcomm->id != dRc->id))
        verdict.push_back (L"PROBLEM: the 'communication' playback default is '" + dRcomm->name + L"' - also not real speakers.");

    if (dCc != nullptr && dCc->virt)
        verdict.push_back (L"PROBLEM: your microphone (default recording) is set to '" + dCc->name + L"' - that's not a real mic input.");
    else if (dCc != nullptr)
        verdict.push_back (L"OK: your microphone is '" + dCc->name + L"'.");

    if (dCcomm != nullptr && dCcomm->virt && (dCc == nullptr || dCcomm->id != dCc->id))
        verdict.push_back (L"PROBLEM: the 'communication' recording default is '" + dCcomm->name + L"'.");

    for (auto& s : sessions)
        if (lower (s.exe).compare (0, 7, L"discord") == 0)
            for (auto& dv : s.activeDevices)
                if (isVirtual (dv))
                    verdict.push_back (L"PROBLEM: Discord is playing into '" + dv + L"' - you won't hear Discord. Set Discord's Output Device to your real speakers.");

    if (verdict.empty()) verdict.push_back (L"OK: nothing obviously wrong with the Windows audio defaults.");

    // ---- 4. assemble the full report ----
    SYSTEMTIME now {}; GetLocalTime (&now);
    wchar_t when[64] {};
    swprintf (when, 64, L"%04u-%02u-%02u %02u:%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute);

    std::wstring r;
    auto line = [&r] (const std::wstring& s = L"") { r += s; r += L"\r\n"; };

    line (L"===== VoxDeck Audio Doctor =====");
    line (std::wstring (L"Made ") + when + (dryrun ? L"   (dry run)" : L""));
    line();
    line (L"----- VERDICT (read this first) -----");
    for (auto& v : verdict) line (std::wstring (L"  ") + v);
    line();
    line (L"----- WINDOWS DEFAULT DEVICES -----");
    line (L"Playback, normal apps : " + nameOf (render, defRenderConsole));
    if (defRenderMulti != defRenderConsole) line (L"Playback, media       : " + nameOf (render, defRenderMulti));
    line (L"Playback, calls/chat  : " + nameOf (render, defRenderComms));
    line (L"Recording, normal apps: " + nameOf (capture, defCaptureConsole));
    if (defCaptureMulti != defCaptureConsole) line (L"Recording, media      : " + nameOf (capture, defCaptureMulti));
    line (L"Recording, calls/chat : " + nameOf (capture, defCaptureComms));
    // One device per line: "* " = active, [virtual] = a cable, and an arrow on whichever is a Windows default.
    auto listDevices = [&line] (const std::vector<Device>& list, const std::wstring& defMain, const std::wstring& defMulti,
                                const std::wstring& defComms, const wchar_t* mainTag)
    {
        for (auto& d : list)
        {
            std::wstring tag;
            if (d.id == defMain || d.id == defMulti) tag += std::wstring (L"  <-- ") + mainTag;
            if (d.id == defComms) tag += L"  <-- default for calls";
            line (std::wstring (L"  ") + (d.active ? L"* " : L"  ") + d.name + (d.virt ? L"  [virtual]" : L"")
                  + (d.active ? L"" : L"  (not active)") + tag);
        }
    };
    line();
    line (L"----- PLAYBACK (OUTPUT) DEVICES -----");
    listDevices (render, defRenderConsole, defRenderMulti, defRenderComms, L"default output");
    line();
    line (L"----- RECORDING (INPUT) DEVICES -----");
    listDevices (capture, defCaptureConsole, defCaptureMulti, defCaptureComms, L"default mic");
    line();
    line (L"----- PROGRAMS PLAYING AUDIO -----");
    if (sessions.empty()) line (L"  (none right now)");
    for (auto& s : sessions)
    {
        std::wstring devs;
        for (auto& dv : s.devices) devs += (devs.empty() ? L"" : L", ") + dv;
        const bool anyActive = ! s.activeDevices.empty();
        line (std::wstring (L"  ") + s.exe + L"  ->  " + (devs.empty() ? L"(no device)" : devs) + (anyActive ? L"   (playing now)" : L"   (idle)"));
        if (! s.path.empty()) line (L"        from " + s.path);
    }
    line();
    line (L"----- SOFTWARE -----");
    line (std::wstring (L"VB-CABLE (Discord mic cable): ") + (cableSeen ? L"installed" : L"not found"));
    line (std::wstring (L"Voicemeeter: ") + (voicemeeterSeen ? L"installed" : L"not found")
          + (vmProcs.empty() ? L", not running" : L", RUNNING"));
    if (voxExe.empty())
        line (L"VoxDeck: not installed (no Apps & features entry)");
    else
        line (std::wstring (L"VoxDeck: installed") + (voxVer.empty() ? L"" : L" v" + voxVer)
              + (voxProcs.empty() ? L", not running" : L", running") + L"  (" + voxExe + L")");
    line();
    line (L"----- WHAT TO DO IN DISCORD (the doctor can't change these for you) -----");
    line (L"  Discord > Settings (gear) > Voice & Video:");
    line (L"    Output Device = your real speakers/headphones (NOT a CABLE)");
    line (L"    Input Device  = CABLE Output (VB-Audio Virtual Cable)   -- this is how VoxDeck feeds your mic");
    line (L"  Then fully restart Discord.");
    line();

    // Hide the Windows user name in every path before the report leaves this PC.
    r = hideUser (r);

    // ---- 5. deliver the report: Desktop file + clipboard ----
    const std::wstring savedPath = writeToDesktop (r);
    if (! savedPath.empty()) { r += L"Report saved to: " + hideUser (savedPath) + L"\r\n"; }
    copyToClipboard (r);

    // Pop up the first ~15 verdict/summary lines with the headline result.
    {
        std::wstring box;
        int shown = 0;
        for (auto& v : verdict) { if (shown++ >= 15) break; box += v + L"\n\n"; }
        box += L"------\n";
        box += savedPath.empty() ? L"(couldn't save the report to the Desktop)\n"
                                  : L"Full report saved to your Desktop and copied to the clipboard:\n" + hideUser (savedPath) + L"\n";
        if (! reportOnly)
            box += L"\nI can put the Windows output (and your mic) back on a real device next.";
        ask (box, MB_OK | MB_ICONINFORMATION);
    }

    // ---- 6. offer the fix (never in --report-only) ----
    bool fixedOutput = false, fixedMic = false;
    if (! reportOnly)
    {
        const bool outputBad = (dRc == nullptr) || dRc->virt;
        std::wstring intro = outputBad
            ? L"Windows output is on the wrong (virtual) device. Shall I set it to a real speaker/headphone device?\n\n"
            : L"Windows output already looks fine. Do you still want to pick a different real output device?\n\n";
        intro += dryrun ? L"(dry run: I'll only say what I WOULD change.)" : L"I'll ask you about each device, one at a time.";

        IPolicyConfig* pc = nullptr;
        if (! dryrun)
            CoCreateInstance (CLSID_PolicyConfig, nullptr, CLSCTX_ALL, IID_IPolicyConfig, (void**) &pc);
        if (! dryrun && pc == nullptr)
        {
            ask (L"I can't reach the Windows setting that changes the default device on this PC. Change it yourself:\n\n"
                 L"Right-click the speaker icon by the clock > Sound settings > choose your real speakers as Output, and "
                 L"your real microphone as Input.", MB_OK | MB_ICONWARNING);
        }
        else if (ask (intro, MB_YESNO | MB_ICONQUESTION) == IDYES)
        {
            if (const Device* chosen = offerFix (pc, render, L"output (speakers/headphones)", dryrun))
            {
                fixedOutput = true;
                ask ((dryrun ? L"WOULD set default playback to '" : L"Windows output is now '") + chosen->name + L"'.",
                     MB_OK | MB_ICONINFORMATION);
            }
            if (ask (L"Also set your microphone (the default recording device) to a real mic?", MB_YESNO | MB_ICONQUESTION) == IDYES)
                if (const Device* chosen = offerFix (pc, capture, L"microphone", dryrun))
                {
                    fixedMic = true;
                    ask ((dryrun ? L"WOULD set default recording to '" : L"Microphone is now '") + chosen->name + L"'.",
                         MB_OK | MB_ICONINFORMATION);
                }
        }
        safeRelease (pc);

        // ---- 7. re-read and show the new defaults (real changes only) ----
        if ((fixedOutput || fixedMic) && ! dryrun)
        {
            const std::wstring nOut = nameOf (enumEndpoints (en, eRender),  defaultId (en, eRender,  eConsole));
            const std::wstring nMic = nameOf (enumEndpoints (en, eCapture), defaultId (en, eCapture, eConsole));
            ask (L"Done. Windows now uses:\n\n    Output: " + nOut + L"\n    Microphone: " + nMic
                 + L"\n\nLast step is in Discord (Settings > Voice & Video):\n"
                   L"    Output Device = " + nOut + L"\n    Input Device  = CABLE Output\n\nThen restart Discord.",
                 MB_OK | MB_ICONINFORMATION);
        }
    }

    safeRelease (en);
    if (comOwned) CoUninitialize();
    return 0;
}
