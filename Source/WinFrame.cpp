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
#else
void WinFrame::fixTitleBarDoubleClick (void*, std::function<void()>) {}
#endif
