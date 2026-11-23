// VoxDeck-Setup.exe: tiny self-extractor. The payload files are embedded as RCDATA resources
// (ids 100.., names listed in resource 99 as a newline-separated table). They're unpacked to a
// temp folder, install.ps1 runs, and the temp folder is removed.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>

static std::wstring tempDir()
{
    wchar_t base[MAX_PATH]; GetTempPathW(MAX_PATH, base);
    std::wstring dir = std::wstring(base) + L"VoxDeckSetup-" + std::to_wstring(GetTickCount64());
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

static bool resource(int id, const void*& data, DWORD& size)
{
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return false;
    HGLOBAL g = LoadResource(nullptr, r);
    data = LockResource(g); size = SizeofResource(nullptr, r);
    return data != nullptr;
}

static void removeDir(const std::wstring& dir)
{
    std::wstring from = dir + L'\0';
    SHFILEOPSTRUCTW op = {}; op.wFunc = FO_DELETE; op.pFrom = from.c_str();
    op.fFlags = FOF_NO_UI;
    SHFileOperationW(&op);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    const void* table; DWORD tableSize;
    if (!resource(99, table, tableSize)) { MessageBoxW(nullptr, L"Setup is damaged (no file table).", L"VoxDeck Setup", MB_ICONERROR); return 1; }

    std::vector<std::wstring> names;
    std::string t((const char*) table, tableSize), cur;
    for (char c : t) { if (c == '\n') { if (!cur.empty()) names.emplace_back(cur.begin(), cur.end()); cur.clear(); } else if (c != '\r') cur += c; }
    if (!cur.empty()) names.emplace_back(cur.begin(), cur.end());

    // "--extract-to <dir>": just unpack the payload (used to test the package)
    std::wstring cmdLine = GetCommandLineW();
    const size_t ex = cmdLine.find(L"--extract-to ");
    const bool extractOnly = ex != std::wstring::npos;
    std::wstring dir;
    if (extractOnly)
    {
        dir = cmdLine.substr(ex + 13);
        while (!dir.empty() && (dir.back() == L' ' || dir.back() == L'"')) dir.pop_back();
        if (!dir.empty() && dir.front() == L'"') dir.erase(0, 1);
        CreateDirectoryW(dir.c_str(), nullptr);
    }
    else dir = tempDir();
    for (size_t i = 0; i < names.size(); ++i)
    {
        const void* data; DWORD size;
        if (!resource(100 + (int) i, data, size)) { MessageBoxW(nullptr, (L"Setup is damaged: " + names[i]).c_str(), L"VoxDeck Setup", MB_ICONERROR); return 1; }
        HANDLE h = CreateFileW((dir + L"\\" + names[i]).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) { MessageBoxW(nullptr, L"Can't write to the temp folder.", L"VoxDeck Setup", MB_ICONERROR); return 1; }
        DWORD written = 0; WriteFile(h, data, size, &written, nullptr); CloseHandle(h);
    }

    if (extractOnly) return 0;

    // "--update": VoxDeck's UPDATE NOW started us - install without questions and start VoxDeck again
    const bool update = cmdLine.find(L"--update") != std::wstring::npos;
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + dir + L"\\install.ps1\"" + (update ? L" -Update" : L"");
    STARTUPINFOW si = { sizeof(si) }; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    DWORD code = 1;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi))
    {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    else
    {
        MessageBoxW(nullptr, L"Couldn't start PowerShell to run the installer.", L"VoxDeck Setup", MB_ICONERROR);
    }
    removeDir(dir);
    return (int) code;
}
