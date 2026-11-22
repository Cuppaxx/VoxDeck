#pragma once
#include <JuceHeader.h>
#include "Engine.h"
#include "Style.h"

// UI pieces for the "extras" round: CLIP THAT panel, SCENES panel, the level-coach chip, and the MIC SAFETY menu items.
// (The NORMALIZE bar lives in BoardComp, the CLIP / SCENES keys in HARDWARE OUT; see docs/extras.md.)

// A small pill above the toast: "You're quiet on Discord ...  [TURN ON AUTO-LEVEL]  x"
class CoachChip : public juce::Component
{
public:
    CoachChip();
    void show (const CoachHint&, double seconds = 14.0);
    void hide() { setVisible (false); }
    void tick();                                        // hides itself after a while
    void place();                                       // bottom centre of the parent, above the toast
    std::function<void (const CoachHint&)> onFix;
    std::function<void (const CoachHint&)> onHideForGood;   // Tips: don't show this kind of hint again
    std::function<void()> onTips;                           // Tips: open Settings > Tips & hints (Mic coaching)
    const CoachHint& current() const { return hint; }
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    CoachHint hint;
    juce::TextButton fix, close { "x" }, hideKind { "HIDE THIS" }, tipsLink { "TIPS..." };
    double shownAt = 0.0, hold = 14.0;
};

// CLIP THAT settings (a call-out from the CLIP key / the menu)
class ClipPanel : public juce::Component, private juce::Timer
{
public:
    ClipPanel (Engine&, std::function<void()> clipNow, std::function<void()> openFolder);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void timerCallback() override { if (! *engineAlive) { stopTimer(); return; } updateReadout(); }
    std::shared_ptr<bool> engineAlive;
    void updateReadout();
    void reconfigure();
    Engine& engine;
    std::function<void()> clipNow, openFolder;
    juce::TextButton on { "ON" }, len[3], stems { "STEMS" }, key, now { "CLIP NOW" }, folder { "OPEN RECORDINGS" };
    juce::ComboBox friends;
    juce::Label readout;
};

// SCENES: recall with one click, save the current mixer, rename, hotkey, update, delete
class ScenesPanel : public juce::Component
{
public:
    ScenesPanel (Engine&, std::function<void()> changed);
    void paint (juce::Graphics&) override;
    void resized() override;
    void rebuild();
private:
    struct Row : public juce::Component
    {
        Row (ScenesPanel&, int sceneId);
        void resized() override;
        void paint (juce::Graphics&) override;
        ScenesPanel& owner; int id;
        juce::TextButton recall, keyBtn, update { "UPDATE" }, rename { "RENAME" }, del { "X" };
    };
    Engine& engine;
    std::function<void()> changed;
    juce::OwnedArray<Row> rows;
    juce::TextButton save { "+ SAVE THE MIXER AS A NEW SCENE" };
    juce::Label hint;
    void askName (const juce::String& title, const juce::String& initial, std::function<void (const juce::String&)> done);
};

juce::AudioBuffer<float> makeMutedTone (double sampleRate);            // a soft two-note cue (A1 only)
void addSafetyMenu (juce::PopupMenu&, Engine&);                        // "Mic safety" submenu for the MIC strip menu
bool handleSafetyMenu (int result, Engine&, const std::function<void (const juce::String&, int)>& toast);
juce::String padLoudnessText (Soundboard&, const Pad&);                // tooltip line(s): LUFS badge, true peak, normalize gain
