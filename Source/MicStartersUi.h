#pragma once
#include "MicStarters.h"

// Mic starter presets: UI entry points (MicStartersUi.cpp)
namespace MicStarters
{
    using PreviewFn = std::function<void (juce::AudioBuffer<float>, double sampleRate)>;   // plays a clip on A1 only (never Discord)
    // mic-specific tips ("speak into the side of the Yeti") go through the app's Tips switchboard: MainComponent sets this
    inline std::function<void (const juce::String& id, const juce::String& text)> showTip;

    // The "Mic starter presets" section of the + VOXDECK FX menu (MIC insert only): brand / model / variant, Quick calibrate,
    // Compare, Undo. Item ids 4900 and up.
    void addMenuItems (juce::PopupMenu&, FxChain& micChain);
    bool handleMenuResult (int result, FxChain& micChain, juce::Component* centreOver, PreviewFn, std::function<void()> onChanged);

    // The Quick calibrate dialog (3 s quiet + 7 s reading, then APPLY). The wizard can open it directly.
    void showCalibrate (FxChain& micChain, juce::Component* centreOver, PreviewFn, std::function<void()> onApplied);
    juce::Image renderCalibrateDialog (FxChain&, int stage /* 0 intro, 1 quiet, 2 read, 4 done */, const Calibration* = nullptr);
}
