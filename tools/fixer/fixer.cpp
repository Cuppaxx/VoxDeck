// "VoxDeck Fixer": one double-click that sets VoxDeck up for Discord on someone else's PC.
//
//   1. asks first (what it's going to do)
//   2. finds VoxDeck.exe: the running copy, else the installer's folder (its Apps & features entry), else
//      %LOCALAPPDATA%\Programs\VoxDeck, Program Files, or the folder this exe sits in
//   3. VoxDeck older than FIXER_MIN_VERSION: "update first" (offers to start it) and stops
//   4. Voicemeeter running: asks, closes it (WM_CLOSE, then - asked again - End task)
//   5. VoxDeck running: closes it cleanly (VoxDeck.exe --quit asks the running copy to save and quit; WM_CLOSE to its
//      window as a fallback; End task only if you say so)
//   6. starts VoxDeck.exe --fix-setup: VoxDeck makes every change itself (with a backup of its settings) and shows
//      what it changed and what's left for you (Discord's settings, Windows' output device)
//
// Plain Win32, no JUCE, static CRT. Never touches Windows' default device, the registry (read only) or VoxDeck's
// session file. Built by CMakeLists.txt as "VoxDeck Fixer.exe" (FIXER_NAME; -DVOXDECK_EXTRA_FIXER adds a renamed copy).
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <cwctype>
#include <string>
#include <vector>

#ifndef FIXER_NAME
 #define FIXER_NAME "VoxDeck Fixer"
#endif
#ifndef FIXER_MIN_VERSION
 #define FIXER_MIN_VERSION "1.2.4"
#endif
#define FIXER_WIDEN2(x) L##x
#define FIXER_WIDEN(x) FIXER_WIDEN2(x)

static const wchar_t* const kTitle = FIXER_WIDEN (FIXER_NAME);
static const wchar_t* const kMinVersion = FIXER_WIDEN (FIXER_MIN_VERSION);
static const wchar_t* const kReleases = L"https://github.com/Cuppaxx/VoxDeck/releases/latest";

static int ask (const std::wstring& text, UINT flags) { return MessageBoxW (nullptr, text.c_str(), kTitle, flags | MB_SETFOREGROUND); }

static std::wstring lower (std::wstring s)
{
    for (auto& c : s) c = (wchar_t) towlower (c);
    return s;
}

static bool fileExists (const std::wstring& p)
{
    const DWORD a = GetFileAttributesW (p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

static std::wstring folderOf (const std::wstring& p)
{
    const auto i = p.find_last_of (L"\\/");
    return i == std::wstring::npos ? std::wstring() : p.substr (0, i);
}

//==============================================================================
struct Proc { DWORD pid = 0; std::wstring exe; };

// running processes; exact = the exe name must match `name` (case ignored), else it only has to start with it
static std::vector<Proc> findProcs (const std::wstring& name, bool exact)
{
    std::vector<Proc> out;
    const auto want = lower (name);
    HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe {};
    pe.dwSize = sizeof (pe);
    for (BOOL ok = Process32FirstW (snap, &pe); ok; ok = Process32NextW (snap, &pe))
    {
        const auto exe = lower (pe.szExeFile);
        if (exact ? exe == want : exe.compare (0, want.size(), want) == 0)
            out.push_back ({ pe.th32ProcessID, pe.szExeFile });
    }
    CloseHandle (snap);
    return out;
}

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

static bool isRunning (DWORD pid)
{
    HANDLE h = OpenProcess (SYNCHRONIZE, FALSE, pid);
    if (h == nullptr) return GetLastError() == ERROR_ACCESS_DENIED;   // there, but not ours to open
    const bool running = WaitForSingleObject (h, 0) == WAIT_TIMEOUT;
    CloseHandle (h);
    return running;
}

// waits until none of `pids` runs any more; false after `ms`
static bool waitGone (const std::vector<DWORD>& pids, DWORD ms)
{
    const ULONGLONG until = GetTickCount64() + ms;
    for (;;)
    {
        bool any = false;
        for (DWORD p : pids) any = any || isRunning (p);
        if (! any) return true;
        if (GetTickCount64() >= until) return false;
        Sleep (200);
    }
}

struct CloseCtx { DWORD pid; const wchar_t* title; int posted; };

// WM_CLOSE to a process's top-level windows (title = only the window with exactly that title)
static int postClose (DWORD pid, const wchar_t* title = nullptr)
{
    CloseCtx ctx { pid, title, 0 };
    EnumWindows ([] (HWND w, LPARAM lp) -> BOOL
    {
        auto& c = *reinterpret_cast<CloseCtx*> (lp);
        DWORD owner = 0;
        GetWindowThreadProcessId (w, &owner);
        if (owner != c.pid || GetWindow (w, GW_OWNER) != nullptr) return TRUE;
        if (c.title != nullptr)
        {
            wchar_t t[256] {};
            GetWindowTextW (w, t, 256);
            if (lstrcmpW (t, c.title) != 0) return TRUE;
        }
        else if (! IsWindowVisible (w)) return TRUE;   // hidden helper windows (message-only, tray) aren't the program's windows
        if (PostMessageW (w, WM_CLOSE, 0, 0)) ++c.posted;
        return TRUE;
    }, reinterpret_cast<LPARAM> (&ctx));
    return ctx.posted;
}

static bool endTask (DWORD pid)
{
    HANDLE h = OpenProcess (PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (h == nullptr) return false;
    const bool ok = TerminateProcess (h, 1) != FALSE && WaitForSingleObject (h, 5000) == WAIT_OBJECT_0;
    CloseHandle (h);
    return ok;
}

static bool run (const std::wstring& exe, const std::wstring& args, bool wait, DWORD waitMs = 0)
{
    SHELLEXECUTEINFOW sei {};
    sei.cbSize = sizeof (sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"open";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    const auto dir = folderOf (exe);
    sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (! ShellExecuteExW (&sei)) return false;
    if (sei.hProcess != nullptr)
    {
        if (wait) WaitForSingleObject (sei.hProcess, waitMs);
        CloseHandle (sei.hProcess);
    }
    return true;
}

//==============================================================================
static std::wstring envPath (const wchar_t* var, const wchar_t* rest)
{
    wchar_t buf[MAX_PATH * 2] {};
    const DWORD n = GetEnvironmentVariableW (var, buf, (DWORD) (sizeof (buf) / sizeof (buf[0])));
    if (n == 0 || n >= sizeof (buf) / sizeof (buf[0])) return {};
    return std::wstring (buf) + rest;
}

static std::wstring installedVoxDeck()   // the installer's Apps & features entry (installer\install.ps1: per user)
{
    wchar_t buf[MAX_PATH * 2] {};
    DWORD size = sizeof (buf);
    if (RegGetValueW (HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VoxDeck", L"InstallLocation",
                      RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS && buf[0] != 0)
    {
        std::wstring dir (buf);
        while (! dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        return dir + L"\\VoxDeck.exe";
    }
    return {};
}

// where VoxDeck.exe is: the running copy first
static std::wstring findVoxDeck (DWORD& runningPid)
{
    runningPid = 0;
    for (auto& p : findProcs (L"VoxDeck.exe", true))
    {
        const auto path = imagePath (p.pid);
        runningPid = p.pid;
        if (! path.empty() && fileExists (path)) return path;
    }
    std::vector<std::wstring> candidates { installedVoxDeck(),
                                           envPath (L"LOCALAPPDATA", L"\\Programs\\VoxDeck\\VoxDeck.exe"),
                                           envPath (L"ProgramFiles", L"\\VoxDeck\\VoxDeck.exe") };
    wchar_t self[MAX_PATH * 2] {};
    if (GetModuleFileNameW (nullptr, self, (DWORD) (sizeof (self) / sizeof (self[0]))) > 0)
        candidates.push_back (folderOf (self) + L"\\VoxDeck.exe");   // the fixer put next to VoxDeck
    for (auto& c : candidates) if (! c.empty() && fileExists (c)) return c;
    return {};
}

// "1.2.4" from the exe's version resource; false if it has none
static bool fileVersion (const std::wstring& path, int v[3])
{
    DWORD dummy = 0;
    const DWORD size = GetFileVersionInfoSizeW (path.c_str(), &dummy);
    if (size == 0) return false;
    std::vector<unsigned char> data (size);
    if (! GetFileVersionInfoW (path.c_str(), 0, size, data.data())) return false;
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (! VerQueryValueW (data.data(), L"\\", reinterpret_cast<void**> (&fi), &len) || fi == nullptr || len < sizeof (VS_FIXEDFILEINFO)) return false;
    v[0] = HIWORD (fi->dwFileVersionMS); v[1] = LOWORD (fi->dwFileVersionMS); v[2] = HIWORD (fi->dwFileVersionLS);
    return true;
}

static void parseVersion (const wchar_t* s, int v[3])
{
    v[0] = v[1] = v[2] = 0;
    for (int i = 0; i < 3 && *s != 0; ++i)
    {
        while (*s >= L'0' && *s <= L'9') v[i] = v[i] * 10 + (*s++ - L'0');
        if (*s == L'.') ++s;
    }
}

static std::wstring versionText (const int v[3])
{
    return std::to_wstring (v[0]) + L"." + std::to_wstring (v[1]) + L"." + std::to_wstring (v[2]);
}

//==============================================================================
int WINAPI wWinMain (HINSTANCE, HINSTANCE, PWSTR, int)
{
    // 1. what this does
    if (ask (std::wstring (kTitle) + L" sets VoxDeck up for Discord:\n\n"
             L"\x2022  closes Voicemeeter (VoxDeck replaces it)\n"
             L"\x2022  restarts VoxDeck and fixes its routing\n\n"
             L"Your plugins and sounds stay. VoxDeck keeps a backup of its settings and shows you what it changed.\n\n"
             L"Go ahead?", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;

    // 2. VoxDeck itself
    DWORD voxPid = 0;
    const auto voxdeck = findVoxDeck (voxPid);
    if (voxdeck.empty())
    {
        if (ask (L"VoxDeck isn't installed on this PC (or I can't find it).\n\nInstall VoxDeck first - download VoxDeck-Setup.exe from\n"
                 + std::wstring (kReleases) + L"\n\nthen run me again. Open that page now?", MB_YESNO | MB_ICONINFORMATION) == IDYES)
            ShellExecuteW (nullptr, L"open", kReleases, nullptr, nullptr, SW_SHOWNORMAL);
        return 1;
    }

    // 3. new enough for --quit / --fix-setup
    {
        int have[3] {}, need[3] {};
        parseVersion (kMinVersion, need);
        const bool known = fileVersion (voxdeck, have);
        const bool old = ! known || have[0] < need[0] || (have[0] == need[0] && (have[1] < need[1] || (have[1] == need[1] && have[2] < need[2])));
        if (old)
        {
            const std::wstring what = known ? L"This PC has VoxDeck " + versionText (have) + L"; I need " + kMinVersion + L" or newer."
                                            : L"I need VoxDeck " + std::wstring (kMinVersion) + L" or newer.";
            if (ask (L"Update VoxDeck first: open VoxDeck > Menu > Check for updates, then run me again.\n\n" + what
                     + (voxPid != 0 ? std::wstring() : std::wstring (L"\n\nStart VoxDeck now?")),
                     (voxPid != 0 ? MB_OK : MB_YESNO) | MB_ICONINFORMATION) == IDYES)
                run (voxdeck, L"", false);
            return 1;
        }
    }

    // 4. Voicemeeter: both running plays everything twice
    bool closedVoicemeeter = false;
    {
        auto vm = findProcs (L"voicemeeter", false);
        if (! vm.empty())
        {
            std::wstring names;
            for (auto& p : vm) names += (names.empty() ? L"" : L", ") + p.exe;
            if (ask (L"Close Voicemeeter? VoxDeck replaces it; running both plays everything twice.\n\n(Running now: " + names + L")",
                     MB_YESNO | MB_ICONQUESTION) == IDYES)
            {
                std::vector<DWORD> pids;
                for (auto& p : vm) { pids.push_back (p.pid); postClose (p.pid); }
                if (! waitGone (pids, 8000)
                    && ask (L"Voicemeeter is still running (it may have gone to the system tray).\n\nEnd it now? That's the same as "
                            L"End task in Task Manager.", MB_YESNO | MB_ICONQUESTION) == IDYES)
                    for (DWORD p : pids) if (isRunning (p)) endTask (p);
                closedVoicemeeter = waitGone (pids, 3000);
                if (! closedVoicemeeter)
                    ask (L"Voicemeeter is still running - close it yourself (right-click its tray icon > Exit). I'll carry on with VoxDeck.",
                         MB_OK | MB_ICONINFORMATION);
            }
        }
    }

    // 5. close VoxDeck cleanly: it saves everything on the way out
    if (voxPid != 0 && isRunning (voxPid))
    {
        run (voxdeck, L"--quit", true, 10000);   // hands "--quit" to the running copy (VoxDeck's single-instance message), then exits
        bool gone = waitGone ({ voxPid }, 15000);
        if (! gone)
        {
            postClose (voxPid, L"VoxDeck");      // an older copy that doesn't know --quit: its main window's close button
            gone = waitGone ({ voxPid }, 10000);
        }
        if (! gone)
        {
            if (ask (L"VoxDeck didn't close (a window or question may be open in it).\n\nEnd it now? Your VoxDeck settings are saved "
                     L"automatically; changes from the last few seconds may be lost.\n\nNo = close VoxDeck yourself, then run me again.",
                     MB_YESNO | MB_ICONQUESTION) != IDYES)
                return 1;
            if (! endTask (voxPid))
            {
                ask (L"I couldn't close VoxDeck. Close it yourself (tray icon > Quit), then run me again.", MB_OK | MB_ICONWARNING);
                return 1;
            }
        }
        Sleep (1000);   // let the audio driver go before the new copy opens it
    }

    // 6. VoxDeck does the rest and shows what it changed
    if (closedVoicemeeter)
        ask (L"Voicemeeter is closed. If it starts with Windows, turn that off so it doesn't come back: Task Manager > Startup apps > "
             L"Voicemeeter > Disable.\n\nVoxDeck starts now and shows what it changed and what's left for you (Discord's settings, "
             L"Windows' output device).", MB_OK | MB_ICONINFORMATION);
    if (! run (voxdeck, L"--fix-setup", false))
    {
        ask (L"I couldn't start VoxDeck (" + voxdeck + L").\n\nStart it yourself and use Menu > Fix my setup automatically...", MB_OK | MB_ICONWARNING);
        return 1;
    }
    return 0;
}
