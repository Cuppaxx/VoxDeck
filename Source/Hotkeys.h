#pragma once
#include <JuceHeader.h>
#include <bitset>

// Global hotkeys that work while a game or Discord has focus.
// Polls the async key state (no keyboard hook, nothing is swallowed).
struct Hotkey
{
    int vk = 0;          // Windows virtual-key code, 0 = none
    bool ctrl = false, shift = false, alt = false;

    bool isSet() const { return vk != 0; }
    bool operator== (const Hotkey& o) const { return vk == o.vk && ctrl == o.ctrl && shift == o.shift && alt == o.alt; }
    juce::String toString() const;           // e.g. "Ctrl+Num 1"
    juce::String serialise() const;          // e.g. "97:1:0:0"
    static Hotkey parse (const juce::String&);
    // Arrow / End / Page Down... : what the numpad sends with NumLock off (or Shift held). Windows' key state can't tell
    // those from the real navigation keys, so assigning one explains itself. Empty for every other key.
    juce::String navigationWarning() const;
};

class Hotkeys : private juce::Timer
{
public:
    // reader: a simulated keyboard for tests (vk -> down?); then nothing runs by itself, the test calls poll()
    explicit Hotkeys (std::function<bool (int)> reader = {});
    ~Hotkeys() override;
    void poll();

    void clear();
    void add (const Hotkey& k, std::function<void()> fn);
    void addHold (const Hotkey& k, std::function<void (bool down)> fn);   // push-to-talk style: called on press and on release

    // Capture mode: the next key combo pressed anywhere is reported (Esc cancels). Keys that are already down when it
    // starts (the click that started it, or a key Windows thinks is stuck) don't count until they're let go.
    void capture (std::function<void (Hotkey)> cb);
    bool isCapturing() const { return captureCb != nullptr; }
    std::function<void (const Hotkey&)> onCaptured;   // after a key was assigned (not on Esc)

    // While true, normal bindings don't fire (Play Area typing-keyboard is using the keys).
    std::atomic<bool> suspended { false };

    // true if the given Windows virtual key is held right now
    static bool isDown (int vk) { return down (vk); }

private:
    void timerCallback() override { poll(); }
    static bool down (int vk);
    bool key (int vk) const { return readKey ? readKey (vk) : down (vk); }

    struct Binding { Hotkey key; std::function<void()> fn; bool wasDown = false; std::function<void (bool)> hold; };
    std::vector<Binding> bindings;
    std::function<void (Hotkey)> captureCb;
    std::function<bool (int)> readKey;
    // Per key, not per binding, so they survive rebuilding the bindings (which happens inside the callbacks).
    std::bitset<256> used;          // this press already fired something (or was down before we looked): no plain binding fires again
    std::bitset<256> swallowed;     // this press assigned a hotkey: nothing fires until it's let go, push-to-talk included
    std::bitset<256> heldAtCapture; // down when capture() was called and not let go since
};
