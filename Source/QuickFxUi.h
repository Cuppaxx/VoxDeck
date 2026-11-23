#pragma once
#include <JuceHeader.h>
#include "Engine.h"

// QUICK FX panel (the QUICK FX key in HARDWARE OUT, or the QFX light on the MIC strip): five big toggle keys - ECHO,
// REVERB, PITCH, PAN, BEHIND - each with its AMOUNT, quick picks (pitch -12 / -5 / +5 / +12, pan L / C / R), a global
// hotkey, and ALL OFF.
class QuickFxPanel : public juce::Component, private juce::Timer
{
public:
    explicit QuickFxPanel (Engine&);
    void paint (juce::Graphics&) override;
    void resized() override;

    static void open (Engine&, juce::Component& from);                          // as a call-out next to `from`
    static juce::Image render (Engine&, juce::LookAndFeel&);                    // snapshots (--quickfx-demo)
private:
    void timerCallback() override;
    void sync (bool force);
    void captureKey (juce::TextButton&, Hotkey& target);
    void keyLabel (juce::TextButton&, const Hotkey&);
    Engine& engine;
    std::shared_ptr<bool> engineAlive;
    struct Row
    {
        juce::TextButton key, hotkey;
        juce::Slider amount;
        juce::OwnedArray<juce::TextButton> picks;
        juce::Rectangle<int> caption;
    };
    Row rows[QuickFx::NumEffects];
    juce::TextButton allOff { "ALL OFF" }, allOffKey;
    juce::Label note;
};

// The small QFX light on the MIC strip: on while any quick effect is; click opens the panel.
class QuickFxLight : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit QuickFxLight (Engine& e) : engine (e) {}
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void tick();   // shows / hides itself, repaints when the set of effects changes
private:
    Engine& engine;
    int shown = -1;
};
