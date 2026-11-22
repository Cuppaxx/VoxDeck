#pragma once
#include <JuceHeader.h>
#include "Engine.h"
#include "Style.h"

// UI for external control: right-click "Learn MIDI" on controls, and the Settings > MIDI & remote page.
namespace ControlUi
{
    // Tag a control with its action id and right-click offers Learn MIDI / Forget MIDI (see LearnListener).
    // Controls that already own a right-click menu (pads, REC, METRO) call showLearnMenu / startLearn from their own menu instead.
    inline void tag (juce::Component& c, const juce::String& actionId) { c.getProperties().set ("voxAction", actionId); }
    inline void untag (juce::Component& c) { c.getProperties().remove ("voxAction"); }

    inline std::function<void (const juce::String&, int kind)> toast;   // MainComponent hooks its toast here (0 info, 1 ok, 2 warning, 3 alarm)

    void startLearn (Engine&, const juce::String& actionId);       // bind the next CC / note / pitch bend (toast says so)
    void forget (Engine&, const juce::String& actionId);
    void showLearnMenu (Engine&, const juce::String& actionId);    // Learn / Forget / options, at the mouse

    // One global mouse listener: right-click on a tagged control (or a child of one) opens the menu.
    class LearnListener : public juce::MouseListener
    {
    public:
        explicit LearnListener (Engine&);
        ~LearnListener() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseEnter (const juce::MouseEvent& e) override { mouseMove (e); }
    private:
        Engine& engine;
        juce::Component::SafePointer<juce::Slider> hoverSlider;   // a right-click lands on a fader and would move it: put it back
        double hoverValue = 0.0;
    };

    // The page itself: MIDI inputs, learn status, bindings, LED feedback, remote control (Stream Deck).
    class ControlSettingsComp : public juce::Component, private juce::Timer
    {
    public:
        explicit ControlSettingsComp (Engine&);
        ~ControlSettingsComp() override;
        void paint (juce::Graphics&) override;
        void resized() override;
        static inline bool demo = false;   // snapshots: pretend a few devices are plugged in
        static constexpr int pageW = 680, pageH = 862;
    private:
        class BindModel;
        void timerCallback() override;
        void rebuildDevices();
        void applyFeedbackFields();
        void showAddMenu();
        Engine& engine;
        juce::OwnedArray<juce::ToggleButton> devButtons;
        juce::StringArray deviceNames;
        juce::TextButton rescan { "RESCAN" }, addBind { "+ BIND AN ACTION..." }, forgetSel { "FORGET" }, forgetAll { "FORGET ALL" }, cancelLearn { "CANCEL LEARN" };
        juce::Label learnStatus, lastMsg, noDevices;
        std::unique_ptr<BindModel> model;
        juce::ListBox list;
        juce::ToggleButton feedbackOn { "LED feedback: send state back to the device (pads light up, motor faders follow)" };
        juce::ComboBox preset;
        juce::TextEditor onEd, offEd, playEd;
        juce::ToggleButton allow { "Allow Stream Deck / remote control (this PC only, 127.0.0.1)" };
        juce::TextEditor portEd, tokenEd;
        juce::TextButton copyTok { "COPY" }, newTok { "NEW TOKEN" };
        juce::Label remoteStatus, help;
        juce::Rectangle<int> midiBox, remoteBox;
        int lastBindCount = -1, lastClients = -1;
        juce::String lastStatus;
    };

    // "Audio devices & hotkeys" | "MIDI & remote control" - the Settings window's two pages
    class SettingsTabs : public juce::Component
    {
    public:
        SettingsTabs (std::unique_ptr<juce::Component> audio, std::unique_ptr<juce::Component> midi, int startTab);
        void resized() override;
        void paint (juce::Graphics&) override;
        void showTab (int);
    private:
        std::unique_ptr<juce::Component> pages[2];
        juce::TextButton tabs[2] { juce::TextButton ("AUDIO DEVICES & HOTKEYS"), juce::TextButton ("MIDI & REMOTE CONTROL") };
        int current = 0;
    };
}
