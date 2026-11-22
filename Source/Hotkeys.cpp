#ifndef NOMINMAX
 #define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "Hotkeys.h"

juce::String Hotkey::toString() const
{
    if (vk == 0) return {};
    juce::String s;
    if (ctrl)  s << "Ctrl+";
    if (shift) s << "Shift+";
    if (alt)   s << "Alt+";

    UINT scan = MapVirtualKeyW ((UINT) vk, MAPVK_VK_TO_VSC);
    switch (vk)
    {
        case VK_LEFT: case VK_UP: case VK_RIGHT: case VK_DOWN: case VK_PRIOR: case VK_NEXT:
        case VK_END: case VK_HOME: case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
            scan |= 0x100; break;
        default: break;
    }
    wchar_t name[64] = {};
    if (vk >= VK_F13 && vk <= VK_F24) s << "F" << (vk - VK_F1 + 1);
    else if (GetKeyNameTextW ((LONG) (scan << 16), name, 64) > 0) s << juce::String (name);
    else s << "Key " << vk;
    return s;
}

juce::String Hotkey::serialise() const
{
    return juce::String (vk) + ":" + (ctrl ? "1" : "0") + ":" + (shift ? "1" : "0") + ":" + (alt ? "1" : "0");
}

Hotkey Hotkey::parse (const juce::String& s)
{
    Hotkey k;
    auto t = juce::StringArray::fromTokens (s, ":", "");
    if (t.size() == 4)
    {
        k.vk = t[0].getIntValue(); k.ctrl = t[1] == "1"; k.shift = t[2] == "1"; k.alt = t[3] == "1";
    }
    return k;
}

Hotkeys::Hotkeys() { startTimer (12); }
Hotkeys::~Hotkeys() { stopTimer(); }

bool Hotkeys::down (int vk) { return (GetAsyncKeyState (vk) & 0x8000) != 0; }

void Hotkeys::clear() { bindings.clear(); }

void Hotkeys::add (const Hotkey& k, std::function<void()> fn)
{
    if (k.isSet()) bindings.push_back ({ k, std::move (fn), false });
}

void Hotkeys::addHold (const Hotkey& k, std::function<void (bool)> fn)
{
    if (k.isSet()) bindings.push_back ({ k, nullptr, false, std::move (fn) });
}

void Hotkeys::capture (std::function<void (Hotkey)> cb)
{
    captureCb = std::move (cb);
    captureArmed = false;
}

static bool isModifier (int vk)
{
    switch (vk)
    {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN:
        case VK_LBUTTON: case VK_RBUTTON: case VK_MBUTTON: case VK_XBUTTON1: case VK_XBUTTON2:
            return true;
        default: return false;
    }
}

void Hotkeys::timerCallback()
{
    const bool c = down (VK_CONTROL), s = down (VK_SHIFT), a = down (VK_MENU);

    if (captureCb != nullptr)
    {
        // wait until all keys are released (so the click that started capture isn't caught)
        bool any = false;
        for (int vk = 0x08; vk <= 0xFE; ++vk)
            if (! isModifier (vk) && down (vk)) { any = true; break; }
        if (! captureArmed) { if (! any) captureArmed = true; return; }

        for (int vk = 0x08; vk <= 0xFE; ++vk)
        {
            if (isModifier (vk) || ! down (vk)) continue;
            auto cb = std::move (captureCb);
            captureCb = nullptr;
            Hotkey k;
            if (vk != VK_ESCAPE) { k.vk = vk; k.ctrl = c; k.shift = s; k.alt = a; }
            // swallow the press for normal bindings
            for (auto& b : bindings) b.wasDown = true;
            cb (k);
            return;
        }
        return;
    }

    if (suspended.load())
    {
        // keys pressed while suspended must not fire when suspension ends (but a held key let go still releases)
        for (auto& b : bindings)
        {
            const bool d = down (b.key.vk);
            if (b.hold && b.wasDown && ! d) { auto fn = b.hold; b.wasDown = false; fn (false); return; }
            if (! b.hold) b.wasDown = d;
        }
        return;
    }

    for (size_t i = 0; i < bindings.size(); ++i)
    {
        auto& b = bindings[i];
        const bool isDown = down (b.key.vk) && c == b.key.ctrl && s == b.key.shift && a == b.key.alt;
        if (isDown && ! b.wasDown)
        {
            b.wasDown = true;
            if (b.hold) { auto fn = b.hold; fn (true); return; }
            auto fn = b.fn;   // binding list may be rebuilt inside the callback
            fn();
            return;
        }
        if (! down (b.key.vk))
        {
            const bool was = b.wasDown;
            b.wasDown = false;
            if (was && b.hold) { auto fn = b.hold; fn (false); return; }   // released (modifiers don't matter on the way up)
        }
    }
}
