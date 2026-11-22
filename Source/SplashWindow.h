#pragma once
#include <JuceHeader.h>

// A borderless, always-on-top window with its own thread and its own message loop, so an animation keeps running
// while the message thread is busy (VoxDeck's start-up: session, plugins, ASIO, the soundboard all load there).
// Windows only. The draw function runs on the splash thread: it must only composite software images, paths and
// gradients (no fonts, no native / Direct2D images, no components).
class SplashWindow : private juce::Thread
{
public:
    // draw: called ~60 times a second with a Graphics already scaled to logical units, onto an opaque frame.
    //   Set alpha (0..255) for the whole window; return false when the splash is finished (the window closes).
    // onInput: a click or key press on the window (called on the splash thread).
    using DrawFn = std::function<bool (juce::Graphics&, juce::uint8& alpha)>;

    SplashWindow (int logicalWidth, int logicalHeight, float scale, DrawFn draw, std::function<void()> onInput);
    ~SplashWindow() override;   // closes the window and joins the thread

    void open() { startThread (juce::Thread::Priority::high); }

private:
    void run() override;
    const int width, height;
    const float scale;
    DrawFn draw;
    std::function<void()> onInput;
    friend struct SplashWindowProc;
};
