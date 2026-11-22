#pragma once
#include <JuceHeader.h>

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
};

class Hotkeys : private juce::Timer
{
public:
    Hotkeys();
    ~Hotkeys() override;

    void clear();
    void add (const Hotkey& k, std::function<void()> fn);
    void addHold (const Hotkey& k, std::function<void (bool down)> fn);   // push-to-talk style: called on press and on release

    // Capture mode: the next key combo pressed anywhere is reported (Esc cancels).
    void capture (std::function<void (Hotkey)> cb);
    bool isCapturing() const { return captureCb != nullptr; }

    // While true, normal bindings don't fire (Play Area typing-keyboard is using the keys).
    std::atomic<bool> suspended { false };

    // true if the given Windows virtual key is held right now
    static bool isDown (int vk) { return down (vk); }

private:
    void timerCallback() override;
    static bool down (int vk);

    struct Binding { Hotkey key; std::function<void()> fn; bool wasDown = false; std::function<void (bool)> hold; };
    std::vector<Binding> bindings;
    std::function<void (Hotkey)> captureCb;
    bool captureArmed = false;
};
