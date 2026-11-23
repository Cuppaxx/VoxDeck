#pragma once
#include <JuceHeader.h>
#include "Hotkeys.h"
#include <functional>
#include <memory>
#include <vector>

class Engine;

// SCENES / PROFILES: a named snapshot of how the mixer is set up - all strip bus keys and faders, mutes, bus faders,
// the monitor mode, AUTO-DUCK, the mic voice preset / chain on-off state, QUICK FX (on / amount), AUTO-LEVEL, and which group the soundboard shows.
// Recalling one crossfades the faders (no clicks), applies the rest, and can have its own global hotkey.
// Stored in session.xml (<Scenes>), so it travels with a .voxdeck export.
struct Scene
{
    int id = 0;
    juce::String name;
    Hotkey key;
    std::unique_ptr<juce::XmlElement> state;
};

class SceneManager : private juce::Timer
{
public:
    explicit SceneManager (Engine&);
    ~SceneManager() override = default;

    std::vector<Scene> scenes;
    int currentId = -1;             // the last scene recalled (shown on the SCENES key)
    bool startersMade = false;
    double fadeMs = 200.0;

    // UI hooks (the soundboard filter lives in the UI)
    std::function<juce::String()> getBoardFilter;                   // current group filter ("" = all sounds)
    std::function<void (const juce::String&)> setBoardFilter;
    std::function<void (const Scene&)> onRecalled;                  // refresh the mixer, toast
    std::function<void()> onChanged;                                // list / names / keys changed

    std::unique_ptr<juce::XmlElement> capture() const;              // the mixer as it is right now
    int add (const juce::String& name);                             // saves the current state as a new scene; returns its id
    void update (int id);                                           // overwrite a scene with the current state
    void rename (int id, const juce::String& name);
    void setKey (int id, const Hotkey&);
    void remove (int id);
    Scene* find (int id);
    int indexOf (int id) const;
    bool recall (int id, bool crossfade = true);
    bool fading() const { return isTimerRunning(); }
    void finishFade();                                              // jump to the end of a running crossfade (tests, quick recalls)
    void ensureStarters();                                          // Gaming / Streaming / Music session, built from the current mixer, once

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);                         // null = none stored (starters get made again)

private:
    void timerCallback() override;
    void applyNow (const juce::XmlElement&, bool fadeFaders);
    Engine& engine;
    int nextId = 1;
    struct Fade { double from[16] {}, to[16] {}; int n = 0; double start = 0.0; } fade;
    void stepFade (double t01);
};
