// The splash's own window + thread (see SplashWindow.h). Kept out of Main.cpp: windows.h's Rectangle() clashes with
// juce::Rectangle under `using namespace juce`.
#include "SplashWindow.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>

struct SplashWindowProc
{
    static LRESULT CALLBACK proc (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)
            if (auto* self = reinterpret_cast<SplashWindow*> (GetWindowLongPtrW (hwnd, GWLP_USERDATA)))
                if (self->onInput) self->onInput();
        if (msg == WM_SETCURSOR && LOWORD (lp) == HTCLIENT) { SetCursor (LoadCursorW (nullptr, MAKEINTRESOURCEW (32650))); return TRUE; }
        return DefWindowProcW (hwnd, msg, wp, lp);
    }
};

SplashWindow::SplashWindow (int w, int h, float s, DrawFn d, std::function<void()> in)
    : juce::Thread ("VoxDeck splash"), width (w), height (h), scale (juce::jmax (0.5f, s)), draw (std::move (d)), onInput (std::move (in))
{
}

SplashWindow::~SplashWindow()
{
    stopThread (3000);
}

void SplashWindow::run()
{
    const auto inst = GetModuleHandleW (nullptr);
    static const wchar_t* cls = L"VoxDeckSplashWindow";
    WNDCLASSEXW wc {};
    wc.cbSize = sizeof (wc);
    wc.lpfnWndProc = SplashWindowProc::proc;
    wc.hInstance = inst;
    wc.lpszClassName = cls;
    wc.hCursor = LoadCursorW (nullptr, MAKEINTRESOURCEW (32650));
    RegisterClassExW (&wc);   // fails harmlessly when it's already registered

    // physical pixels (the process is per-monitor DPI aware), centred on the primary monitor's work area
    const int pw = juce::roundToInt ((float) width * scale), ph = juce::roundToInt ((float) height * scale);
    MONITORINFO mi {};
    mi.cbSize = sizeof (mi);
    GetMonitorInfoW (MonitorFromPoint ({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi);
    const int x = (mi.rcWork.left + mi.rcWork.right - pw) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - ph) / 2;

    HWND hwnd = CreateWindowExW (WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls, L"VoxDeck", WS_POPUP,
                                 x, y, pw, ph, nullptr, nullptr, inst, nullptr);
    if (hwnd == nullptr) return;
    SetWindowLongPtrW (hwnd, GWLP_USERDATA, (LONG_PTR) this);

    BITMAPINFO bi {};
    bi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = pw;
    bi.bmiHeader.biHeight = -ph;   // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC (nullptr);
    HDC mem = CreateCompatibleDC (screen);
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection (screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ oldBmp = dib != nullptr ? SelectObject (mem, dib) : nullptr;

    // JUCE's software ARGB is premultiplied BGRA in memory: exactly what UpdateLayeredWindow wants
    juce::Image frame (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    bool shown = false;
    const double frameMs = 1000.0 / 60.0;

    while (dib != nullptr && bits != nullptr && ! threadShouldExit())
    {
        MSG msg;
        while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&msg); DispatchMessageW (&msg); }

        const double t0 = juce::Time::getMillisecondCounterHiRes();
        juce::uint8 alpha = 255;
        bool more = true;
        {
            juce::Graphics g (frame);
            g.addTransform (juce::AffineTransform::scale (scale));
            more = draw (g, alpha);
        }
        if (! more) break;

        {
            const juce::Image::BitmapData bd (frame, juce::Image::BitmapData::readOnly);
            for (int row = 0; row < ph; ++row)
                memcpy (static_cast<char*> (bits) + (size_t) row * (size_t) pw * 4, bd.getLinePointer (row), (size_t) pw * 4);
        }
        POINT src { 0, 0 }, pos { x, y };
        SIZE sz { pw, ph };
        BLENDFUNCTION bf { AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA };
        UpdateLayeredWindow (hwnd, screen, &pos, &sz, mem, &src, 0, &bf, ULW_ALPHA);
        if (! shown)
        {
            ShowWindow (hwnd, SW_SHOW);
            SetForegroundWindow (hwnd);   // so a key press can skip it
            shown = true;
        }

        const double spent = juce::Time::getMillisecondCounterHiRes() - t0;
        if (spent < frameMs) wait ((int) (frameMs - spent));
    }

    SetWindowLongPtrW (hwnd, GWLP_USERDATA, 0);
    DestroyWindow (hwnd);
    if (oldBmp != nullptr) SelectObject (mem, oldBmp);
    if (dib != nullptr) DeleteObject (dib);
    DeleteDC (mem);
    ReleaseDC (nullptr, screen);
}
