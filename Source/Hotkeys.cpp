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

juce::String Hotkey::navigationWarning() const
{
    const char* num = nullptr;
    switch (vk)
    {
        case VK_INSERT: num = "Num 0"; break;   case VK_END:  num = "Num 1"; break;   case VK_DOWN:   num = "Num 2"; break;
        case VK_NEXT:   num = "Num 3"; break;   case VK_LEFT: num = "Num 4"; break;   case VK_CLEAR:  num = "Num 5"; break;
        case VK_RIGHT:  num = "Num 6"; break;   case VK_HOME: num = "Num 7"; break;   case VK_UP:     num = "Num 8"; break;
        case VK_PRIOR:  num = "Num 9"; break;   case VK_DELETE: num = "Num ."; break;
        default: return {};
    }
    return "Set to " + toString() + ". Did you press " + num + "? Turn NumLock on (and let go of Shift), then set it again.";
}

Hotkeys::Hotkeys (std::function<bool (int)> reader) : readKey (std::move (reader)) 
{
    for (int vk = 1; vk < 256; ++vk) if (key (vk)) used.set ((size_t) vk);   // already down at startup: not a press
    if (! readKey) startTimer (12);
}
Hotkeys::~Hotkeys() { stopTimer(); }

bool Hotkeys::down (int vk) { return (GetAsyncKeyState (vk) & 0x8000) != 0; }

void Hotkeys::clear() { bindings.clear(); }

void Hotkeys::add (const Hotkey& k, std::function<void()> fn)
{
    if (k.vk > 0 && k.vk < 256) bindings.push_back ({ k, std::move (fn), false });
}

void Hotkeys::addHold (const Hotkey& k, std::function<void (bool)> fn)
{
    if (k.vk > 0 && k.vk < 256) bindings.push_back ({ k, nullptr, false, std::move (fn) });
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

void Hotkeys::capture (std::function<void (Hotkey)> cb)
{
    captureCb = std::move (cb);
    heldAtCapture.reset();
    for (int vk = 0x08; vk <= 0xFE; ++vk)
        if (! isModifier (vk) && key (vk)) heldAtCapture.set ((size_t) vk);
}

void Hotkeys::poll()
{
    const bool c = key (VK_CONTROL), s = key (VK_SHIFT), a = key (VK_MENU);
    for (int vk = 1; vk < 256; ++vk)
    {
        const auto i = (size_t) vk;
        if ((used[i] || swallowed[i] || heldAtCapture[i]) && ! key (vk)) { used.reset (i); swallowed.reset (i); heldAtCapture.reset (i); }
    }

    // Copies, run once all the state is settled: a callback may rebuild the bindings.
    std::vector<std::function<void()>> todo;
    auto run = [&todo] { for (auto& fn : todo) fn(); };

    // push-to-talk releases count in every mode, whatever the modifiers
    for (auto& b : bindings)
        if (b.hold && b.wasDown && ! key (b.key.vk)) { b.wasDown = false; todo.push_back ([fn = b.hold] { fn (false); }); }

    if (captureCb != nullptr)
    {
        for (int vk = 0x08; vk <= 0xFE; ++vk)
        {
            if (isModifier (vk) || heldAtCapture[(size_t) vk] || ! key (vk)) continue;
            Hotkey k;
            if (vk != VK_ESCAPE) { k.vk = vk; k.ctrl = c; k.shift = s; k.alt = a; }
            swallowed.set ((size_t) vk);
            for (int d = 1; d < 256; ++d) if (key (d)) used.set ((size_t) d);   // anything else that's down isn't a new press either
            heldAtCapture.reset();
            auto cb = std::move (captureCb);
            captureCb = nullptr;
            auto told = onCaptured;
            run();
            cb (k);
            if (k.isSet() && told) told (k);
            return;
        }
        run();
        return;
    }

    if (suspended.load())
    {
        // keys pressed while suspended must not fire when suspension ends
        for (auto& b : bindings) if (! b.hold && key (b.key.vk)) used.set ((size_t) b.key.vk);
        run();
        return;
    }

    std::bitset<256> pressed;
    for (auto& b : bindings)
    {
        if (! key (b.key.vk) || c != b.key.ctrl || s != b.key.shift || a != b.key.alt) continue;
        const auto i = (size_t) b.key.vk;
        if (swallowed[i]) continue;
        if (b.hold)
        {
            // not gated by `used`: push-to-talk resumes when the bindings are rebuilt while it's held
            if (! b.wasDown) { b.wasDown = true; todo.push_back ([fn = b.hold] { fn (true); }); }
        }
        else if (! used[i]) { pressed.set (i); todo.push_back (b.fn); }
    }
    used |= pressed;
    run();
}
