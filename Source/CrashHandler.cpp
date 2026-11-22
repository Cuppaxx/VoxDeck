#ifndef NOMINMAX
 #define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#include <csignal>
#include <cstdlib>
#include <exception>
#include <cstdio>
#include <typeinfo>
#include "CrashHandler.h"

// Writes a minidump (+ a short text note) to %APPDATA%\VoxDeck\crashes\ when VoxDeck dies:
// unhandled SEH exceptions (access violations...), CRT invalid-parameter failures (which would otherwise fail-fast
// with 0xc0000409), pure virtual calls, std::terminate and abort(). Stack-cookie (/GS) fail-fasts can't be caught
// in-process; Windows Error Reporting still logs those.
namespace
{
    wchar_t dumpDir[MAX_PATH] {};
    wchar_t buildInfo[256] {};
    volatile LONG dumping = 0;
    bool endAfterDump = false;   // test modes: don't wait for Windows Error Reporting (it can hang a headless run)

    void writeDump (EXCEPTION_POINTERS* ep, const wchar_t* why)
    {
        if (InterlockedExchange (&dumping, 1) != 0) return;   // one dump per crash, even if handlers chain
        CreateDirectoryW (dumpDir, nullptr);
        SYSTEMTIME t; GetLocalTime (&t);
        wchar_t base[MAX_PATH];
        swprintf_s (base, L"%s\\VoxDeck-%04d%02d%02d-%02d%02d%02d", dumpDir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        wchar_t path[MAX_PATH];
        swprintf_s (path, L"%s.dmp", base);
        HANDLE f = CreateFileW (path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
        {
            MINIDUMP_EXCEPTION_INFORMATION mei { GetCurrentThreadId(), ep, FALSE };
            MiniDumpWriteDump (GetCurrentProcess(), GetCurrentProcessId(), f,
                               (MINIDUMP_TYPE) (MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory | MiniDumpWithUnloadedModules),
                               ep != nullptr ? &mei : nullptr, nullptr, nullptr);
            CloseHandle (f);
        }
        swprintf_s (path, L"%s.txt", base);
        f = CreateFileW (path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
        {
            char text[1024];
            const DWORD code = ep != nullptr && ep->ExceptionRecord != nullptr ? ep->ExceptionRecord->ExceptionCode : 0;
            const void* addr = ep != nullptr && ep->ExceptionRecord != nullptr ? ep->ExceptionRecord->ExceptionAddress : nullptr;
            const auto exeBase = (const char*) GetModuleHandleW (nullptr);
            const int n = sprintf_s (text, "VoxDeck crash: %ls\r\nbuild: %ls\r\nexception 0x%08lx at %p (exe offset 0x%llx)\r\nthread %lu\r\n",
                                     why, buildInfo, code, addr, (unsigned long long) ((const char*) addr - exeBase), GetCurrentThreadId());
            DWORD w = 0;
            WriteFile (f, text, (DWORD) (n > 0 ? n : 0), &w, nullptr);
            // the stack, symbolised when the PDB sits next to the exe (exe offsets otherwise: map them with VoxDeck.map)
            void* frames[62];
            const USHORT count = CaptureStackBackTrace (0, 62, frames, nullptr);
            const HANDLE proc = GetCurrentProcess();
            SymSetOptions (SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
            const bool syms = SymInitialize (proc, nullptr, TRUE) != FALSE;
            alignas (SYMBOL_INFO) char symBuf[sizeof (SYMBOL_INFO) + 512];
            for (USHORT i = 0; i < count; ++i)
            {
                const auto a = (DWORD64) frames[i];
                HMODULE mod = nullptr;
                GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) frames[i], &mod);
                wchar_t modPath[MAX_PATH] = L"?";
                if (mod != nullptr) GetModuleFileNameW (mod, modPath, MAX_PATH);
                const wchar_t* modName = wcsrchr (modPath, L'\\'); modName = modName != nullptr ? modName + 1 : modPath;
                auto* si = (SYMBOL_INFO*) symBuf;
                si->SizeOfStruct = sizeof (SYMBOL_INFO); si->MaxNameLen = 511;
                DWORD64 disp = 0;
                const bool named = syms && SymFromAddr (proc, a, &disp, si);
                IMAGEHLP_LINE64 line { sizeof (IMAGEHLP_LINE64) };
                DWORD ld = 0;
                const bool hasLine = syms && SymGetLineFromAddr64 (proc, a, &ld, &line);
                const int m = sprintf_s (text, "  #%02u %ls+0x%llx  %s%s%s:%lu\r\n", (unsigned) i, modName,
                                         (unsigned long long) (a - (DWORD64) mod), named ? si->Name : "",
                                         hasLine ? "  " : "", hasLine ? line.FileName : "", hasLine ? line.LineNumber : 0ul);
                WriteFile (f, text, (DWORD) (m > 0 ? m : 0), &w, nullptr);
            }
            if (syms) SymCleanup (proc);
            CloseHandle (f);
        }
    }

    // a dump from a place that has no EXCEPTION_POINTERS: raise one so the dump carries this thread's stack
    void dumpHere (const wchar_t* why)
    {
        __try { RaiseException (0xE0564458 /* 'VDX' */, 0, 0, nullptr); }
        __except (writeDump (GetExceptionInformation(), why), EXCEPTION_EXECUTE_HANDLER) {}
    }

    LONG WINAPI onUnhandled (EXCEPTION_POINTERS* ep)
    {
        writeDump (ep, L"unhandled exception");
        if (endAfterDump) TerminateProcess (GetCurrentProcess(), ep != nullptr && ep->ExceptionRecord != nullptr ? ep->ExceptionRecord->ExceptionCode : 1);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    void onInvalidParameter (const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) { dumpHere (L"CRT invalid parameter"); TerminateProcess (GetCurrentProcess(), 0xc0000409); }
    void onPureCall() { dumpHere (L"pure virtual call"); TerminateProcess (GetCurrentProcess(), 0xc0000409); }
    void onAbort (int) { dumpHere (L"abort()"); TerminateProcess (GetCurrentProcess(), 3); }
    void onTerminate()
    {
        static wchar_t why[400];
        swprintf_s (why, L"std::terminate");
        if (auto ex = std::current_exception())
        {
            try { std::rethrow_exception (ex); }
            catch (const std::exception& e) { swprintf_s (why, L"std::terminate: uncaught %hs: %hs", typeid (e).name(), e.what()); }
            catch (...) { swprintf_s (why, L"std::terminate: uncaught non-std exception"); }
        }
        dumpHere (why);
        TerminateProcess (GetCurrentProcess(), 0xc0000409);
    }
}

void CrashHandler::install (const juce::String& build, const juce::File& dumpFolder)
{
    const auto dir = dumpFolder != juce::File() ? dumpFolder : folder();
    endAfterDump = dumpFolder != juce::File();   // an explicit folder = a test run
    wcsncpy_s (dumpDir, dir.getFullPathName().toWideCharPointer(), _TRUNCATE);
    wcsncpy_s (buildInfo, build.toWideCharPointer(), _TRUNCATE);
    SetUnhandledExceptionFilter (onUnhandled);
    _set_invalid_parameter_handler (onInvalidParameter);
    _set_purecall_handler (onPureCall);
    _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    signal (SIGABRT, onAbort);
    std::set_terminate (onTerminate);
}

juce::File CrashHandler::folder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("crashes");
}
