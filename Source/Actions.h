#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <vector>

class Engine;

// ACTION REGISTRY - the one list of everything an outside controller (MIDI, the local API, the Stream Deck plugin)
// may read or change. Every action has a stable id, a name, a kind, a range and get / set functions.
//
// Threading: get() and set() run on the MESSAGE thread only (the audio thread's values are atomics, read with load()).
// The MIDI input and the WebSocket server hand their requests over to the message thread before they touch the registry.
//
// Other modules add their own actions without editing this file:
//     engine.actions.add (action);                         // one fixed action, or
//     engine.actions.addProvider ([&] (std::vector<Actions::Action>& out) { ... });   // a list that changes (scenes, pads...)
namespace Actions
{
    enum class Kind
    {
        Continuous,   // a value in a range: fader, knob (min..max in `unit`)
        Toggle,       // on / off: mute, route key, mic mute, duck. set (>= 0.5 = on). `momentary` = meant to be held (push-to-talk)
        Trigger,      // fire and forget: play pad, stop all, panic. set (>= 0.5 = fire). get (optional) = "is active" (pad playing)
        Meter         // read-only level (dB)
    };

    struct Action
    {
        juce::String id;        // stable, e.g. "strip.mic.gain", "pad.12.play"
        juce::String name;      // for lists: "MIC gain"
        juce::String group;     // "Mixer", "Buses", "Pads"...
        Kind kind = Kind::Trigger;
        double min = 0.0, max = 1.0;
        juce::String unit;      // "dB" or ""
        double skewCentre = std::numeric_limits<double>::quiet_NaN();   // Continuous: the value that sits at 50 % of travel (like the faders)
        bool momentary = false; // Toggle / Trigger: on while held (PTT, a Hold-mode pad)
        std::function<double()> get;        // current value (Trigger: 1 while active, 0 otherwise; may be empty)
        std::function<void (double)> set;   // empty = read-only

        bool canSet() const { return (bool) set; }
        double clampValue (double v) const;
        double toNorm (double v) const;      // value -> 0..1 (honours skewCentre)
        double fromNorm (double n) const;    // 0..1 -> value
        juce::var describe() const;          // {id,name,group,type,min,max,unit,momentary,readOnly}
        static const char* kindName (Kind);
    };

    class Registry
    {
    public:
        explicit Registry (Engine&);

        using Provider = std::function<void (std::vector<Action>&)>;
        void add (Action a);                     // replaces an action with the same id
        void addProvider (Provider);             // called on every list() - for things that come and go (pads, scenes)

        std::vector<Action> list() const;                    // builtins + added + providers, in a stable order
        bool find (const juce::String& id, Action& out) const;

        // convenience, message thread. They mark the session dirty and ask the UI to refresh its widgets.
        bool getValue (const juce::String& id, double& out) const;
        bool setValue (const juce::String& id, double nativeValue);
        bool setNormalised (const juce::String& id, double norm01);
        bool trigger (const juce::String& id);               // Trigger: fire. Toggle: flip. else false
        bool setBool (const juce::String& id, bool on);      // Toggle / Trigger

        // the UI polls this (~30 Hz) and refreshes strips / pads when something other than the UI changed a value
        enum UiDirty { DirtyMixer = 1, DirtyPads = 2 };
        void markUi (int flags) { uiDirty.fetch_or (flags); }
        int takeUiDirty() { return uiDirty.exchange (0); }

        juce::String lastError;     // why the last setValue / trigger failed (message thread)

    private:
        Engine& engine;
        std::vector<Action> fixed;
        std::vector<Provider> providers;
        std::atomic<int> uiDirty { 0 };
    };

    // "strip.mic.gain" etc: how the built-in ids name the strips and buses
    const char* stripKey (int strip);
    const char* busKey (int bus);
}
