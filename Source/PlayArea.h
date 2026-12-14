#pragma once
#include <JuceHeader.h>
#include "Engine.h"
#include "MidiMelody.h"

// FL-style "Play Area": load a sound (or grab what the mic / desktop just heard),
// mangle it live (pitch, reverse, stutter, crush...), play it on your keyboard like a piano,
// and save the result as a new soundboard pad.
class PlayAreaComp : public juce::Component,
                     public juce::FileDragAndDropTarget,
                     public juce::DragAndDropTarget,
                     private juce::Timer
{
public:
    explicit PlayAreaComp (Engine&);
    ~PlayAreaComp() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int, int) override;
    // drops from the browser, the channel rack and playlist clips
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { dropHot = true; repaint(); }
    void itemDragExit (const SourceDetails&) override { dropHot = false; repaint(); }
    void itemDropped (const SourceDetails&) override;
    void paintOverChildren (juce::Graphics&) override;

    // workspace links
    std::function<juce::File (const juce::String& desc)> resolveDrop;          // "pad:12" -> file
    std::function<void (const juce::File& rendered, int clipId, bool replace)> onSendToPlaylist;
    void setSourceClip (int clipId) { sourceClip = clipId; updateSendKey(); }
    bool followRack() const { return followBtn.getToggleState(); }
    bool hasSample() const;
    juce::File renderResult (juce::String& err);   // current sound with all FX -> Recordings ("... (edit) <date>")

    void loadFile (const juce::File&);
    void sampleChanged();               // refresh waveform + name after the lab's sample changes
    std::function<void()> onPadAdded;
    std::function<void (const juce::File&)> onRecordingSaved;   // a take was written to Documents\VoxDeck\Recordings   // soundboard needs a rebuild

private:
    class WaveView;
    class Piano;
    class MelodyPlayer;
    struct Knob;

    void timerCallback() override;
    void pollTypingKeyboard();
    void setStatus (const juce::String&, bool bad = false);
    void refreshFromParams();
    void applyPreset (int which);
    void toggleRecord (Lab::Source);
    void grab (Lab::Source);
    void saveAsPad();

    // MIDI-melody: play the loaded clip through a dropped tune, each note repitched
    void loadMelody (const juce::File&);
    void toggleMelody();
    void saveMelodyAsPad();
    void updateMelodyUi();

    Engine& engine;
    Lab& lab;

    juce::Label title, nameLabel, statusLabel;
    juce::TextButton loadBtn { "LOAD SOUND" }, recMic { "REC MIC" }, recDesk { "REC APPS" },
                     grabMic { "GRAB MIC 10s" }, grabDesk { "GRAB APPS 10s" }, saveBtn { "SAVE AS PAD" },
                     preview { "PREVIEW (ONLY ME)" };
    juce::TextButton playBtn { "PLAY" }, stopBtn { "STOP" }, loopBtn { "LOOP" }, revBtn { "REVERSE" },
                     tapeBtn { "TAPE STOP" }, fullBtn { "FULL LENGTH" }, keysBtn { "TYPING KEYBOARD" };
    juce::OwnedArray<juce::TextButton> presets;
    void saveTake (const std::shared_ptr<LabSample>&, const juce::String& prefix);
    void updateSendKey();
    juce::TextButton sendBtn { "ADD TO PLAYLIST" }, followBtn { "FOLLOW RACK" };
    class DragGrip;
    std::unique_ptr<DragGrip> grip;
    int sourceClip = -1;
    bool dropHot = false;
    juce::TextButton presetMenu { juce::CharPointer_UTF8 ("PRESETS \xe2\x96\xbe") };   // stands in for the preset keys when there's no room
    juce::OwnedArray<Knob> knobs;
    std::unique_ptr<WaveView> wave;
    std::unique_ptr<Piano> piano;
    std::unique_ptr<juce::FileChooser> chooser;

    // MIDI-melody row
    juce::TextButton melodyBtn { "MELODY" }, melPlayBtn { juce::CharPointer_UTF8 ("\xe2\x96\xb6") },
                     melLoopBtn { "LOOP MEL" }, melSaveBtn { "MELODY \xe2\x86\x92 PAD" };
    juce::Label melNameLabel;
    std::unique_ptr<MelodyPlayer> melodyPlayer;
    Melody melody;
    bool lastMelodyRunning = false;

    bool keyHeld[40] {};
    int tick = 0;
};
