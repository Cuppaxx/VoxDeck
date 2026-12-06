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
#include <urlmon.h>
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

// every VoxDeck.exe on this PC: running copies first, then the installed one and the usual folders
static std::vector<std::wstring> allVoxDecks (DWORD& runningPid)
{
    runningPid = 0;
    std::vector<std::wstring> found;
    auto add = [&found] (const std::wstring& path)
    {
        if (path.empty() || ! fileExists (path)) return;
        for (auto& f : found) if (lstrcmpiW (f.c_str(), path.c_str()) == 0) return;
        found.push_back (path);
    };
    for (auto& p : findProcs (L"VoxDeck.exe", true))
    {
        if (runningPid == 0) runningPid = p.pid;
        add (imagePath (p.pid));
    }
    add (installedVoxDeck());
    add (envPath (L"LOCALAPPDATA", L"\\Programs\\VoxDeck\\VoxDeck.exe"));
    add (envPath (L"ProgramFiles", L"\\VoxDeck\\VoxDeck.exe"));
    wchar_t self[MAX_PATH * 2] {};
    if (GetModuleFileNameW (nullptr, self, (DWORD) (sizeof (self) / sizeof (self[0]))) > 0)
        add (folderOf (self) + L"\\VoxDeck.exe");   // the fixer put next to VoxDeck
    return found;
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

static bool olderThan (const int a[3], const int b[3])
{
    return a[0] != b[0] ? a[0] < b[0] : a[1] != b[1] ? a[1] < b[1] : a[2] < b[2];
}

// the newest VoxDeck.exe of all the copies (an old copy running from another folder doesn't hide an updated install)
static std::wstring findVoxDeck (DWORD& runningPid, int version[3], std::wstring& copies)
{
    version[0] = version[1] = version[2] = -1;
    copies.clear();
    std::wstring best;
    for (auto& path : allVoxDecks (runningPid))
    {
        int v[3] { -1, -1, -1 };
        const bool known = fileVersion (path, v);
        copies += L"\n\x2022  " + (known ? versionText (v) : std::wstring (L"?")) + L"   " + path;
        if (best.empty() || (known && olderThan (version, v))) { best = path; if (known) { version[0] = v[0]; version[1] = v[1]; version[2] = v[2]; } }
    }
    return best;
}

// downloads the latest VoxDeck-Setup.exe from GitHub and runs it (it asks "Install VoxDeck?" itself); true once it has run
static bool installLatest()
{
    wchar_t tmp[MAX_PATH] {};
    if (GetTempPathW (MAX_PATH, tmp) == 0) return false;
    const std::wstring setup = std::wstring (tmp) + L"VoxDeck-Setup-latest.exe";
    DeleteFileW (setup.c_str());
    if (URLDownloadToFileW (nullptr, L"https://github.com/Cuppaxx/VoxDeck/releases/latest/download/VoxDeck-Setup.exe", setup.c_str(), 0, nullptr) != S_OK)
        return false;
    // a real exe of a sensible size, not an error page
    HANDLE h = CreateFileW (setup.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size {}; char mz[2] {}; DWORD got = 0;
    const bool ok = GetFileSizeEx (h, &size) && size.QuadPart > 1000000 && ReadFile (h, mz, 2, &got, nullptr) && got == 2 && mz[0] == 'M' && mz[1] == 'Z';
    CloseHandle (h);
    if (! ok) return false;
    return run (setup, L"", true, INFINITE);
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

    // 2. VoxDeck itself: the newest copy on this PC
    DWORD voxPid = 0;
    int have[3] {}, need[3] {};
    parseVersion (kMinVersion, need);
    std::wstring copies;
    auto voxdeck = findVoxDeck (voxPid, have, copies);
    if (voxdeck.empty())
    {
        if (ask (L"VoxDeck isn't installed on this PC (or I can't find it).\n\nInstall VoxDeck first - download VoxDeck-Setup.exe from\n"
                 + std::wstring (kReleases) + L"\n\nthen run me again. Open that page now?", MB_YESNO | MB_ICONINFORMATION) == IDYES)
            ShellExecuteW (nullptr, L"open", kReleases, nullptr, nullptr, SW_SHOWNORMAL);
        return 1;
    }

    // 3. new enough for --quit / --fix-setup: if not, offer to install the latest VoxDeck right now
    if (have[0] < 0 || olderThan (have, need))
    {
        if (ask (L"I need VoxDeck " + std::wstring (kMinVersion) + L" or newer. The VoxDeck copies on this PC:" + copies
                 + L"\n\nInstall the latest VoxDeck now? I'll download VoxDeck-Setup.exe from VoxDeck's GitHub page and run it "
                   L"(your settings stay).\n\nNo = update it yourself (VoxDeck > Menu > Check for updates), then run me again.",
                 MB_YESNO | MB_ICONQUESTION) != IDYES)
            return 1;
        if (! installLatest())
        {
            if (ask (L"I couldn't download or run the VoxDeck installer. Open the download page instead?", MB_YESNO | MB_ICONWARNING) == IDYES)
                ShellExecuteW (nullptr, L"open", kReleases, nullptr, nullptr, SW_SHOWNORMAL);
            return 1;
        }
        voxdeck = findVoxDeck (voxPid, have, copies);
        if (voxdeck.empty() || have[0] < 0 || olderThan (have, need))
        {
            ask (L"VoxDeck still isn't " + std::wstring (kMinVersion) + L" or newer (the installer may have been cancelled). The copies on this PC:"
                 + copies + L"\n\nUpdate VoxDeck, then run me again.", MB_OK | MB_ICONINFORMATION);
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
    {
        size_t n = 0;
        for (size_t i = copies.find (L'\x2022'); i != std::wstring::npos; i = copies.find (L'\x2022', i + 1)) ++n;
        if (n > 1)
            ask (L"There's more than one VoxDeck on this PC:" + copies + L"\n\nI'm using the newest one:\n" + voxdeck
                 + L"\n\nDelete the other copies (or their shortcuts) so you don't open an old one by mistake.", MB_OK | MB_ICONINFORMATION);
    }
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
