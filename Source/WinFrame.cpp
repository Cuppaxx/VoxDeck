// Title-bar fixes that need Win32 (kept out of the JUCE-heavy files: windows.h clashes with juce names).
#include "WinFrame.h"

#if JUCE_WINDOWS
#include <windows.h>
#include <map>

namespace
{
    struct Hooked { WNDPROC original = nullptr; std::function<void()> toggleMaximised; };
    std::map<HWND, Hooked>& hooks() { static std::map<HWND, Hooked> m; return m; }

    LRESULT CALLBACK frameProc (HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        auto it = hooks().find (h);
        if (it == hooks().end()) return DefWindowProcW (h, msg, w, l);
        const WNDPROC original = it->second.original;

        // VoxDeck draws its own title bar, but the window keeps WS_SYSMENU, so Windows still has an invisible
        // system-menu icon in the top-left corner - right where the logo is. A double-click there is Windows'
        // old "Close" shortcut, and VoxDeck quit. Any title-bar double-click maximises / restores instead.
        if (msg == WM_NCLBUTTONDBLCLK && w == HTCAPTION)
        {
            if (it->second.toggleMaximised) it->second.toggleMaximised();
            return 0;
        }
        if (msg == WM_NCDESTROY)
        {
            SetWindowLongPtrW (h, GWLP_WNDPROC, (LONG_PTR) original);
            hooks().erase (it);
        }
        return CallWindowProcW (original, h, msg, w, l);
    }
}

void WinFrame::fixTitleBarDoubleClick (void* hwnd, std::function<void()> toggleMaximised)
{
    auto h = (HWND) hwnd;
    if (h == nullptr) return;
    auto& m = hooks();
    if (auto it = m.find (h); it != m.end()) { it->second.toggleMaximised = std::move (toggleMaximised); return; }
    Hooked hk;
    hk.toggleMaximised = std::move (toggleMaximised);
    hk.original = (WNDPROC) GetWindowLongPtrW (h, GWLP_WNDPROC);
    m[h] = std::move (hk);
    SetWindowLongPtrW (h, GWLP_WNDPROC, (LONG_PTR) &frameProc);
}
namespace
{
    std::map<HWND, WNDPROC>& closeHooks() { static std::map<HWND, WNDPROC> m; return m; }
    LRESULT CALLBACK closeProc (HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        auto it = closeHooks().find (h);
        if (it == closeHooks().end()) return DefWindowProcW (h, msg, w, l);
        const WNDPROC original = it->second;
        if (msg == WM_NCLBUTTONDOWN && (w == HTCLOSE || w == HTMAXBUTTON))
        {
            RECT r {}; GetWindowRect (h, &r);
            const int x = (short) LOWORD (l);
            const int buttonW = GetSystemMetrics (SM_CXSIZE) + 2 * GetSystemMetrics (SM_CXFRAME) + 4;
            if (w == HTCLOSE || x >= r.right - buttonW) { PostMessageW (h, WM_CLOSE, 0, 0); return 0; }
        }
        if (msg == WM_NCDESTROY) { SetWindowLongPtrW (h, GWLP_WNDPROC, (LONG_PTR) original); closeHooks().erase (it); }
        return CallWindowProcW (original, h, msg, w, l);
    }
}

void WinFrame::fixNativeCloseButton (void* hwnd)
{
    auto h = (HWND) hwnd;
    if (h == nullptr || closeHooks().count (h) != 0) return;
    closeHooks()[h] = (WNDPROC) GetWindowLongPtrW (h, GWLP_WNDPROC);
    SetWindowLongPtrW (h, GWLP_WNDPROC, (LONG_PTR) &closeProc);
}

void WinFrame::pumpMessages (int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    do
    {
        MSG m;
        while (PeekMessageW (&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&m); DispatchMessageW (&m); }
        juce::Thread::sleep (1);
    } while (juce::Time::getMillisecondCounter() < end);
}
#else
void WinFrame::fixTitleBarDoubleClick (void*, std::function<void()>) {}
void WinFrame::pumpMessages (int ms) { juce::Thread::sleep (ms); }
void WinFrame::fixNativeCloseButton (void*) {}
#endif
