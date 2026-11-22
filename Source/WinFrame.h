#pragma once
#include <JuceHeader.h>
#include <functional>

namespace WinFrame
{
    // A double-click anywhere on the drawn title bar (logo included) maximises / restores; without this, Windows
    // reads a double-click on the top-left corner as "Close". Safe to call again (e.g. after the peer is recreated).
    void fixTitleBarDoubleClick (void* hwnd, std::function<void()> toggleMaximised);
}
