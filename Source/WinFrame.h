#pragma once
#include <JuceHeader.h>
#include <functional>

namespace WinFrame
{
    // A double-click anywhere on the drawn title bar (logo included) maximises / restores; without this, Windows
    // reads a double-click on the top-left corner as "Close". Safe to call again (e.g. after the peer is recreated).
    void fixTitleBarDoubleClick (void* hwnd, std::function<void()> toggleMaximised);
    // Native-frame windows with a close (+ minimise) button but no maximise button: Windows reports the X's area
    // as HTMAXBUTTON, which JUCE ignores, so the X did nothing. After this a press on the X closes the window.
    void fixNativeCloseButton (void* hwnd);
    // tests: run the Win32 message loop for a while (JUCE's modal loops are off), so windows repaint and timers fire
    void pumpMessages (int milliseconds);
}
