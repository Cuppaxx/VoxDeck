#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <map>
#include <vector>

class Engine;

// MIDI input + MIDI learn for the action registry (Actions.h).
//  - opens the MIDI inputs the user ticked in Settings > MIDI (by name, so a re-plugged device still works)
//  - right-click a control > Learn MIDI: the next CC / note / pitch bend binds to it
//  - bindings live in session.xml (<Midi>): device-agnostic unless the binding is pinned to one device
//  - optional LED feedback: notes / CCs are sent back to the same device so pads and motor faders follow the app (off by default)
// Everything except the device callbacks runs on the MESSAGE thread; the callbacks only queue messages.
class MidiControl : private juce::MidiInputCallback, private juce::AsyncUpdater, private juce::Timer
{
public:
    explicit MidiControl (Engine&);
    ~MidiControl() override;
    void shutdown();   // closes every device, stops timers (called first in ~Engine)

    struct Binding
    {
        enum Kind { CC = 0, Note, PitchBend };
        enum Mode { Absolute = 0, RelTwos, RelOffset, RelSign };   // CC encodings: absolute | 1-63 up 65-127 down | 64 +- n | bit 6 = sign

        juce::String actionId;
        Kind kind = CC;
        int channel = 0;          // 1..16, 0 = any
        int number = 0;           // CC / note number (unused for pitch bend)
        juce::String device;      // empty = any device
        juce::String fromDevice;  // the device it was learned from (what "only this device" pins to)
        Mode mode = Absolute;
        bool toggle = true;       // Toggle actions on a button: true = each press flips, false = on while held
        bool softTakeover = true; // absolute faders wait until they cross the current value
        float relStep = 0.01f;    // relative encoders: fraction of travel per tick

        // runtime only
        bool picked = false, haveLast = false;
        double lastIn = 0.0, lastWritten = -1.0;
        int lastValue = -1;       // CC rising-edge detection
        int lastSent = -1;        // feedback
        juce::uint32 lastInputMs = 0;
        bool sameSource (const Binding& o) const   // the same physical control (a binding for any device overlaps one pinned to a device)
        { return kind == o.kind && channel == o.channel && (kind == PitchBend || number == o.number) && (device == o.device || device.isEmpty() || o.device.isEmpty()); }
    };

    //==== devices
    static juce::StringArray availableInputs();
    static juce::StringArray availableOutputs();
    void setEnabledDevices (const juce::StringArray& names);   // opens / closes
    const juce::StringArray& enabledDevices() const { return enabled; }
    bool isDeviceOpen (const juce::String& name) const;
    void rescan();                                             // try to open enabled devices that weren't there before

    //==== bindings
    std::vector<Binding>& all() { return bindings; }
    const Binding* bindingFor (const juce::String& actionId) const;
    void setBinding (Binding b);                               // replaces the action's old one and any other binding on the same source
    void forget (const juce::String& actionId);
    void forgetAll();
    juce::String describe (const Binding&) const;              // "CC 7 ch 1"
    std::function<void()> onBindingsChanged;

    //==== learn
    void startLearn (const juce::String& actionId, std::function<void (const Binding&)> done = {});
    void cancelLearn();
    bool isLearning() const { return learning.isNotEmpty(); }
    juce::String learningAction() const { return learning; }

    //==== input (also the entry point for tests: feed synthetic messages)
    void handleMessage (const juce::MidiMessage&, const juce::String& deviceName = {});
    void applyBinding (Binding&, const juce::MidiMessage&);

    //==== feedback (off by default)
    bool feedback = false;
    int fbOn = 127, fbOff = 0, fbPlaying = 127;    // note / CC values for "on", "off" and "pad playing"
    void setFeedback (bool on);
    void updateFeedback (bool force = false);      // timer; also callable by tests with a sink
    std::function<void (const juce::MidiMessage&, const juce::String& device)> feedbackSink;   // tests: capture instead of sending
    static void presetColours (int preset, int& on, int& off, int& playing);   // 0 plain, 1 Launchpad (Mk1 / S / Mini), 2 Launchpad Mk2 / Mini Mk3

    //==== activity LED
    float activity() const;                        // 1 right after a message, fades out over ~250 ms
    int messageCount() const { return msgCount.load(); }
    juce::String lastMessageText;                  // "CC 7 ch 1 = 64" (message thread)

    //==== session
    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);

private:
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void handleAsyncUpdate() override;
    void timerCallback() override;
    void openDevice (const juce::String& name);
    void openOutputs();
    void sendTo (const juce::String& device, const juce::MidiMessage&);
    static juce::String messageText (const juce::MidiMessage&);

    Engine& engine;
    juce::StringArray enabled;
    struct In { juce::String name; std::unique_ptr<juce::MidiInput> dev; };
    struct Out { juce::String name; std::unique_ptr<juce::MidiOutput> dev; };
    std::vector<std::unique_ptr<In>> inputs;
    std::vector<std::unique_ptr<Out>> outputs;
    std::vector<Binding> bindings;
    juce::String learning;
    std::function<void (const Binding&)> learnDone;

    struct Pending { juce::MidiMessage msg; juce::String device; };
    juce::CriticalSection queueLock;
    std::vector<Pending> queue;
    std::atomic<juce::uint32> lastActivityMs { 0 };
    std::atomic<int> msgCount { 0 };
    int tick = 0;
};
