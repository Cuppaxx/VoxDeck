#pragma once
#include "Tips.h"
#include <JuceHeader.h>
#include "Engine.h"
#include "PlayArea.h"
#include "Style.h"
#include "FlUi.h"
#include "MicPresets.h"
#include "ExtrasUi.h"
#include "QuickFxUi.h"
#include "ControlUi.h"
#include "SetupWizard.h"

class VoxLookAndFeel : public juce::LookAndFeel_V4
{
public:
    VoxLookAndFeel();
    void refreshColours();   // re-reads the Theme palette (skin change)
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawTickBox (juce::Graphics&, juce::Component&, float x, float y, float w, float h, bool ticked, bool enabled, bool over, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int thumbStart, int thumbSize, bool over, bool down) override;
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    void preparePopupMenuWindow (juce::Component&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return Style::font (juce::jmin (13.5f, h * 0.5f), true); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return Style::font (13.5f); }
    juce::Font getPopupMenuFont() override { return Style::font (14.0f); }
    juce::Font getLabelFont (juce::Label& l) override { return l.getFont(); }
    // window frame: our own title bar, square hardware keys, bevelled border (all windows, incl. plugins and dialogs)
    void drawDocumentWindowTitleBar (juce::DocumentWindow&, juce::Graphics&, int w, int h, int titleSpaceX, int titleSpaceW,
                                     const juce::Image* icon, bool drawTitleTextOnLeft) override;
    juce::Button* createDocumentWindowButton (int buttonType) override;
    void positionDocumentWindowButtons (juce::DocumentWindow&, int titleBarX, int titleBarY, int titleBarW, int titleBarH,
                                        juce::Button* minimiseButton, juce::Button* maximiseButton, juce::Button* closeButton,
                                        bool positionTitleBarButtonsOnLeft) override;
    void drawResizableWindowBorder (juce::Graphics&, int w, int h, const juce::BorderSize<int>&, juce::ResizableWindow&) override;
    // tooltips + call-outs: smoked glass, rich layout (title / LED rows / dim footer)
    void drawTooltip (juce::Graphics&, const juce::String& text, int w, int h) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawCallOutBoxBackground (juce::CallOutBox&, juce::Graphics&, const juce::Path&, juce::Image&) override;
};

// A title-bar key: minimise (1), maximise / restore (2), close (4), or "hide to tray" (8).
class FrameButton : public juce::Button
{
public:
    explicit FrameButton (int t);
    void paintButton (juce::Graphics&, bool over, bool down) override;
    const int type;
    int faceTop = 0, faceH = 0, faceRightPad = 0;   // the drawn key inside the clickable column
};

class MeterComp : public juce::Component
{
public:
    void setLevels (float l, float r);
    void paint (juce::Graphics&) override;
    bool horizontal = false;
private:
    float dl = 0, dr = 0, holdL = 0, holdR = 0; int holdTicks = 0;
    int lastKey = -1;   // last drawn state, so a steady signal doesn't repaint
    int clipTicks = 0;  // clip LED latch
};

// A device / source name you click to change it in place (Voicemeeter-style), with a small chevron.
class SourceButton : public juce::Button
{
public:
    SourceButton() : Button ({}) {}
    void setText (const juce::String& t) { text = t; repaint(); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
    juce::String text;
    juce::Colour colour = Theme::dim;
    float fontSize = 11.5f;
    bool boxed = false;   // header-button look (used for A1/A2 pickers)
};

// Called when an in-place picker changed devices, so every strip/bus can refresh.
using DevicesChanged = std::function<void()>;

class StripComp : public juce::Component
{
public:
    StripComp (Engine&, int stripIndex, std::function<void (int)> onSelectFx, DevicesChanged);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void tick();
    bool selected = false;
private:
    void showSourceMenu();
    void showVoiceMenu();
    void showChannelMenu();       // MIC only: the MONO / ST / L+R key
    void refreshChannelKey();
    Engine& engine; int idx;
    DevicesChanged devicesChanged;
    juce::Label title;
    SourceButton source;
    MeterComp meter;
    juce::Slider fader;
    juce::TextButton mute { "MUTE" }, fx { "FX" }, voice { "VOICE" };
    juce::TextButton chan { "MONO" };   // MIC only, next to MUTE: mono / stereo / summed; lights red when only one side has signal
    int chanShown = -99;                // micChannels * 10 + micOneSided() last drawn (tick() only refreshes on a change)
    // MIC only: YOU IN HEADPHONES level (the A1 copy of your voice): a small bar that fills from 0 dB, drawn here
    struct HearBar : juce::Slider { void paint (juce::Graphics&) override; } hear;
    std::unique_ptr<QuickFxLight> quickLight;   // MIC only: lit while any QUICK FX is on
    juce::TextButton route[NumBuses];
};

// One bus in the bottom MASTER SECTION: name, clickable device, horizontal meter + fader, MUTE.
class BusComp : public juce::Component
{
public:
    BusComp (Engine&, int busIndex, DevicesChanged);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void tick();
private:
    void showDeviceMenu();
    Engine& engine; int idx;
    DevicesChanged devicesChanged;
    juce::Label title, hint, value;
    SourceButton device;
    MeterComp meter;
    juce::Slider fader;
    juce::TextButton mute { "MUTE" };
};

// B1 spectrum analyser + short-term loudness (what Discord hears), drawn on VFD glass.
class SpectrumComp : public juce::Component
{
public:
    explicit SpectrumComp (Engine& e) : engine (e) {}
    static inline bool demo = false;   // snapshots: show a voice-like signal instead of silence
    void paint (juce::Graphics&) override;
    void tick();
private:
    static constexpr int order = 11, size = 1 << order, numBands = 40;
    Engine& engine;
    juce::dsp::FFT fft { order };
    juce::dsp::WindowingFunction<float> window { (size_t) size, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> buf = std::vector<float> ((size_t) size * 2);
    float bands[numBands] {}, peaks[numBands] {};
    int hold[numBands] {};
    float lufsS = -70.0f, lufsM = -70.0f;
};

// Top-right HARDWARE OUT panel: A1 / A2 device pickers plus a few big live controls.
class HwOutComp : public juce::Component
{
public:
    HwOutComp (Engine&, DevicesChanged);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void tick();
private:
    Engine& engine;
    DevicesChanged devicesChanged;
    void showDriverMenu();
    void showBufferMenu();
    SourceButton a1, a2, driver, buffer;
    juce::TextButton micMute { "MIC MUTE" }, stopAll { "STOP ALL" }, sound { "SOUND" }, duck { "DUCK" }, apps { "APPS" }, clipBtn { "CLIP" }, scenesBtn { "SCENES" }, quickBtn { "QUICK FX" };
    bool micPulse = false; juce::uint32 clipFlashUntil = 0;
public:
    std::function<void()> onSoundSettings;
    std::function<void (juce::Component&)> onDuck;
    std::function<void()> onClip;                                        // CLIP THAT
    std::function<void (juce::Component&)> onClipMenu, onScenes;         // right-click CLIP: its settings; SCENES: the panel
    void flashClip() { clipFlashUntil = juce::Time::getMillisecondCounter() + 900; }
private:
    juce::Label status, latency, drops;
    void mouseDown (const juce::MouseEvent&) override;   // click the latency line: fixes
public:
    std::function<void()> onTuneBuffer, onMeasureLatency;
private:
    SpectrumComp spectrum { engine };
    int tickCount = 0;
    // ROUTING CHECK: one red line while something is routed wrong; click = each problem with its fix (Engine::routingProblems)
    juce::Label routing;
    std::vector<Engine::RoutingProblem> problems;
    Engine::RoutingFacts facts;
    juce::uint32 factsAtMs = 0;
    juce::String factsFor;                 // the device setup the facts were read for (a change re-reads them)
    struct RoutingScan;                    // which apps play where, read off the message thread every 20 s (MainComponent.cpp)
    std::shared_ptr<RoutingScan> routingScan;
    void updateRouting (bool fresh);
    void showRoutingMenu();
};

class ChainComp : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    explicit ChainComp (Engine&);
    ~ChainComp() override;
    void setChain (FxChain* c, const juce::String& title);
    void syncToggles();   // INSERT ON / LOW LAT follow the engine again (changed from outside)
    std::function<void (int strip)> onSelectStrip;   // MIC / SOUNDS selector
    void setFixed (bool f) { micSel.setVisible (! f); soundsSel.setVisible (! f); resized(); }   // FX mode: one chain per panel
    void paint (juce::Graphics&) override;
    void resized() override;
    void rebuild();
    void closeWindowsFor (FxSlot*);
    void closeAllWindows();
    bool openFirstBuiltInEditor();   // --uifuzz: the window of a VoxDeck effect (never a third-party plugin)

    // MIC PRESETS (MicPresetsUi.cpp): the PRESETS dropdown, import, save / rename / delete, revert, report
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }
    void importPresetFiles (const juce::StringArray& paths);   // .fst / .flp / .voxpreset: build, swap in, keep a copy in the library
    void showPresetsMenu();
    void revertPreset();
    bool canRevertPreset() const { return presetUndo.valid(); }
private:
    void initPresetsUi();
    void paintPresetsOverlay (juce::Graphics&);
    void loadPresetEntry (const MicPresets::Entry&);
    void swapInPreset (MicPresets::Built&, bool showDialog);
    void savePresetAs();
    void renamePreset (const juce::File&);
    void deletePreset (const juce::File&);
    void chooseAndImportPreset();
    void showPresetReport (const MicPresets::Report&);
    void toast (const juce::String&);
    juce::TextButton presetsBtn { "PRESETS" };
    MicPresets::Undo presetUndo;
    bool dropHover = false;
    std::shared_ptr<juce::FileChooser> presetChooser;
    struct Row : public juce::Component, public juce::SettableTooltipClient
    {
        Row (ChainComp&, int index);
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;   // bridge: crashed -> reload, right click -> sandbox menu
        void resized() override;
        ChainComp& owner; int index;
        float shownLoad = 0.0f;   // decayed peak CPU share of the block budget
        juce::ToggleButton power;
        juce::Label name;
        juce::Slider mix;
        juce::TextButton edit { "EDIT" }, up { juce::CharPointer_UTF8 ("\xe2\x96\xb2") }, down { juce::CharPointer_UTF8 ("\xe2\x96\xbc") }, del { "X" };
        juce::TextButton monTag { "DISCORD ONLY" };   // zero-latency monitoring skips this slot in your headphones
    };
    void updateMonitorTags();   // which mic slots your headphones skip (zero-latency monitor), shown on the rows
    void openEditor (int index);
    void showAddMenu();
public:
    void openEditorFor (const std::shared_ptr<FxSlot>&);   // opens the slot's window (no toggle)
private:

    Engine& engine;
    FxChain* chain = nullptr;
    juce::String title;
    juce::OwnedArray<Row> rows;
    juce::TextButton add { "+ ADD PLUGIN" }, addFx { "+ VOXDECK FX" };
    juce::TextButton power { "INSERT ON" };   // the insert's on/off key (off = everything passes dry)
    juce::TextButton lowLat { "LOW LAT" };      // plugin lookahead / oversampling off
    juce::String flash; juce::uint32 flashUntil = 0;   // a short message in the status line
    juce::Rectangle<int> statusArea;
    float inLvl = 0.0f, outLvl = 0.0f;
    int loadTick = 0;
    int bridgeGen = 0;   // Bridge::statusGeneration() the rows were built with
    std::atomic<bool>& bypassFlag();
public:
    void tick();   // status line + in/out meters
private:
    juce::TextButton closeAllBtn { "CLOSE WINDOWS" }, micSel { "MIC" }, soundsSel { "SOUNDS" };
    juce::Viewport view; juce::Component holder;
    std::vector<std::unique_ptr<PluginWindow>> windows;
    juce::StringArray pluginFiles;
};

class PadComp : public juce::Component, public juce::SettableTooltipClient
{
public:
    PadComp (class BoardComp& b, int uid) : board (b), uid (uid) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void resized() override;
    juce::String getTooltip() override;  // the usual text plus the LUFS badge (loudness normalize)
    void makeRack();                     // switch this pad to an FL channel-rack row
    void syncFromEngine();               // volume / pan changed from outside (MIDI, remote API)
    BoardComp& board; int uid;
    double progress = -1.0;
    juce::uint32 volumeShownUntil = 0;   // the dB bar stays up briefly after a wheel change
    void pushLevel (float peak);         // visualizer: one frame of this pad's output
    void flash();                        // backlight flash on press / start
    float level = 0.0f;                  // decayed level (rack row meter)
    float vis[16] {};                    // pad visualizer: smoothed level history (0..1), newest last
    float smoothDb = -60.0f;             // level with meter ballistics (fast attack, slow release)
private:
    void paintRack (juce::Graphics&);
    bool rack = false, dragged = false;
    std::unique_ptr<juce::Slider> pan, vol;
    juce::Rectangle<int> ledArea, nameArea, fxArea;
};

class BoardComp : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    explicit BoardComp (Engine&);
    void resized() override;
    void paint (juce::Graphics&) override;
    void rebuild();
    void relayout();
    void tick();
    void syncPads();   // pad volumes changed from outside (MIDI, remote API): move the knobs, no rebuild
    void padMenu (int uid);
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int, int) override;
    void addFiles (const juce::StringArray&);   // skips sounds that already have a pad (and lights that pad up)
    juce::StringArray lastSkipped;              // names skipped by the last addFiles (tests)
    // drops from the browser, playlist clips and the Play Area's drag handle
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { dropHot = true; repaint(); }
    void itemDragExit (const SourceDetails&) override { dropHot = false; repaint(); }
    void itemDropped (const SourceDetails&) override;
    void paintOverChildren (juce::Graphics&) override;
    bool dropHot = false;
    // selection link with the playlist
    std::function<void (int uid)> onPadSelected, onAddToPlaylist;
    juce::File highlightFile;   // clips selected in the playlist light up their channel
    void setHighlightFile (const juce::File& f) { if (f != highlightFile) { highlightFile = f; repaint(); for (auto* c : getChildren()) c->repaint(); grid.repaint(); } }
    Engine& engine;
    std::function<void (int uid)> onOpenInPlayArea;
    std::function<void (const juce::File&)> onVocode;   // "Vocode to this": VX Vocode on MIC with this sound as the carrier
    bool rackView = true;                // FL channel rack rows (default) or the pad grid
    void setRackView (bool);
    void demoPlaying();   // snapshots: a few pads look like they're playing
    juce::String getFilterGroup() const;                 // "" = all sounds, "@playing", "@hotkeys" or a group name (scenes remember it)
    void setFilterGroup (const juce::String&);
    void updateNormBar (bool force = false);             // NORMALIZE toggle, target, "analysed 212/449"
    // workspace header keys: with the playlist showing - swap side, stack / side by side, hide; alone - show the playlist, hide
    std::function<void()> onShowPlaylist, onSwapSide, onToggleStack, onHide;
    void setDockState (bool playlistShown, bool stacked);
private:
    IconKey plKey { IconKey::PlaylistLanes }, swapKey { IconKey::Swap }, stackKey { IconKey::StackRows }, hideKey { IconKey::Close };
    bool dockWithPlaylist = true;
    juce::TextButton normBtn { "NORMALIZE" }, normTargetBtn;
    juce::Label normInfo;
    int normTick = 0, normSeenGen = -1;
    juce::TextEditor search;
    juce::ComboBox group;
    juce::Slider size;
    juce::TextButton stopAll { "STOP ALL" }, addBtn { "+ ADD SOUNDS" }, rackBtn { "RACK" }, padsBtn { "PADS" };
    juce::Label count;
    juce::Viewport view; juce::Component grid;
    juce::OwnedArray<PadComp> pads;
    std::map<int, double> playing;
    std::map<int, float> levels;
    int waveGen = 0; juce::uint32 lastWaveRepaint = 0;
    std::unique_ptr<juce::FileChooser> chooser;
};

class SettingsComp : public juce::Component
{
public:
    explicit SettingsComp (Engine&);
    void resized() override;
    void paint (juce::Graphics&) override;
    std::function<void()> onApplied;
private:
    void fill();
    void apply();
    Engine& engine;
    juce::OwnedArray<juce::Label> labels;
    juce::ComboBox type, mic, micCh, b1, a1, a2, b2, aux, buffer;
    juce::ToggleButton appOn[NumApps];
    juce::TextEditor appLabel[NumApps];
    juce::ComboBox appDev[NumApps];
    juce::ToggleButton startup { "Start VoxDeck with Windows (goes straight to the tray)" };
    juce::TextButton micKey, stopKey, pttBtn, ptmBtn, panicBtn, applyBtn { "APPLY" };
    Hotkey micMute, stopAll, ptt, ptm, panicK;
    juce::Label info;
};

// One consistent toast for things that just happened (bottom centre, fades).
class ToastComp : public juce::Component
{
public:
    ToastComp() { setInterceptsMouseClicks (true, false); }
    // kind: 0 info, 1 ok, 2 warning, 3 alarm. id: the tip's own "Don't show again"; category: its TIPS link.
    // actionLabel/action: an optional bright button on the left of the links - one click runs `action` (e.g. INSTALL).
    void show (const juce::String& text, int kind, double seconds, const juce::String& id = {}, int category = Tips::Toasts,
               const juce::String& actionLabel = {}, std::function<void()> action = {});
    void tick();
    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override { return hideRect.contains (x, y) || tipsRect.contains (x, y) || actionRect.contains (x, y); }   // the rest clicks through
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    bool clickAt (juce::Point<int> p);                               // dispatch a click to hide / tips / action; true if one fired
    juce::Rectangle<int> actionBounds() const { return actionRect; }  // for self-test (valid after a paint)
    std::function<void (int category)> onOpenTips;
private:
    juce::String text, id, actionText;
    std::function<void()> onAction;
    int kind = 0, category = Tips::Toasts;
    double shownAt = 0.0, hold = 2.6;
    juce::Rectangle<int> hideRect, tipsRect, actionRect;
};

// Keyboard shortcuts overlay (? / F1).
class ShortcutOverlay : public juce::Component
{
public:
    explicit ShortcutOverlay (Engine& e) : engine (e) { setWantsKeyboardFocus (true); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { close(); }
    bool keyPressed (const juce::KeyPress&) override { close(); return true; }
    void close();
private:
    Engine& engine;
};

class MainComponent : public juce::Component, public juce::DragAndDropContainer, private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    void importFlp (bool askForFile);
    // a browser file / pad / playlist clip dragged out of the window becomes a real file drag (Discord, Explorer...)
    bool shouldDropFilesWhenDraggedExternally (const juce::DragAndDropTarget::SourceDetails&, juce::StringArray& files, bool& canMoveFiles) override;
    static juce::File fileForDragDescription (const juce::String& desc, Soundboard&);
    void openSettings (int tab = 0);   // 0 audio devices & hotkeys, 1 MIDI & remote control
    juce::Image renderControlSettings();   // snapshots
    Engine engine;
    static inline bool headless = false;      // snapshot/test mode: no dialogs
    static inline juce::StringArray headlessLog;
    int frameCount = 0;   // UI frames drawn (tests)
    static inline std::function<void (const juce::String&)> loadStep;   // the intro splash shows these while we load
    void showAbout();
    void showUpdates (bool autoInstall = false);   // Menu > Check for updates (GitHub Releases); autoInstall = start the download at once
    void startUpdateCheck();     // the quiet check after startup
    juce::String updateFound;    // newer version GitHub has, "" = none seen
    void setSkin (int skin);   // 0 Studio, 1 Classic: live, everything repaints
    // Feedback for something that just happened. Goes through Tips (Toasts); essential = errors from what you just did, always shown.
    void toast (const juce::String& text, int kind = 0, double seconds = 2.6, bool essential = false);
    // A toast with one bright action button (e.g. an update's INSTALL). Always shown (essential); one click runs `action`.
    void toastAction (const juce::String& text, const juce::String& actionLabel, std::function<void()> action, int kind = 0, double seconds = 30.0);
    // A tip / hint / warning: shown only if Tips allows its category and id; it gets "Don't show again" + a TIPS link.
    // Every part of the app (wizard, tour, mic coach, plugin notices...) shows its tips through this.
    bool tip (const juce::String& id, Tips::Category, const juce::String& text, int kind = 0, double seconds = 5.0);
    void openTipsSettings (int highlightCategory = -1);
    void openStorage();                       // Settings > Storage (StorageUi.cpp)
    void storageTick();                       // runaway-recording protection, every frame while REC runs
    juce::StringArray filesInUse() const;     // pads and playlist clips: never moved by keep-under
    static void installWizardHooks();
    juce::Image renderTipsSettings (int highlightCategory);   // snapshots
    static inline juce::String startupNoticeId;
    void showShortcuts();
    void clipThat();                                  // CLIP THAT: save the last N seconds to Recordings
    void openClipPanel (juce::Component& from);
    void openScenes (juce::Component& from);
    void extrasDemo();                                // snapshots: show the new UI states
    void extrasRefresh();                             // snapshots: the frame timer barely runs offscreen, so refresh the readouts by hand
    juce::Image renderExtrasPanel (int which);        // snapshots: 0 CLIP THAT panel, 1 SCENES panel
    void panic();   // stop the transport, every sound and preview; mute the mic
    void openDuck (juce::Component& from);
    void exportSettings();
    juce::String menuStressStep (int step);   // --menutest: opens / closes every menu and dropdown in turn
    juce::String fuzzStep (juce::Random&, const juce::Array<int>& only = {});   // --uifuzz: one random, valid user action (only: these kinds)
    void importSettings();
    static inline juce::String startupNotice;   // shown as a toast once the window is up (safe mode, crash recovery)
    static inline int startupNoticeKind = 0;
    BoardComp& getBoard() { return board; }
    ChainComp& getChain() { return chain; }
    void openSoundSettings();
    void openBufferTuner();
    void openLatencyMeter();
    void openAccessibility();             // main menu > Accessibility... (hear A1 / A2 in one ear)
    void openDiagnostics();               // main menu > Bug report / diagnostics... (everything, for support)
    // main menu > Fix my setup automatically... (Engine::autoFixSetup): asks first unless `ask` is false (--fix-setup,
    // the fixer exe asked already), backs up the session (session.before-fix-<date>.xml), fixes, shows what changed
    void runAutoFix (bool ask = true);
    std::unique_ptr<juce::DocumentWindow> toolWin;
    juce::Image renderSoundSettings();   // snapshots
    juce::Image renderAbout (double birdTime, int tab);
    static juce::String bugReportText (Engine&);   // Menu > Bug report / diagnostics (tests)
    static juce::Image renderBugReport (Engine&);
    void playUiSound (int which);   // 0 intro tick, 1 bird chirp: synthesized, A1 preview bus only
    std::unique_ptr<juce::DocumentWindow> soundWin;

    // FL-style workspace: centre view + side panels
    void showView (int view);                 // ToolbarComp::ViewPlaylist / ViewRack / ViewPlayArea
    void setPanel (int panel, bool on);       // ToolbarComp::PanelBrowser / PanelMixer / PanelFx
    void openPadInPlayArea (int uid);
    void vocodeTo (const juce::File&);   // VX Vocode on the MIC insert with this file as the carrier (added if needed), editor open
    void closeAllPluginWindows() { chain.closeAllWindows(); chain2.closeAllWindows(); }
    void selectFx (int strip);
    bool keyPressed (const juce::KeyPress&) override;
    void togglePlay();
    void startPlayback();   // after an optional count-in
    bool countingIn = false;
    bool wasBackground = false;
    void stopTransport();
    PlaylistComp& getPlaylist() { return playlist; }

private:
    void timerCallback() override;
    void firstRunSetup();
    void showReport (const juce::String& title, const juce::StringArray& lines);
    void refreshAll();
    void showMenu();
    void saveUiState();
    void loadUiState();
    void setBpm (double);
    void finishRecording();
    void updateHint();

    VoxLookAndFeel lnf;
    ToolbarComp toolbar { engine };
    MiniMixerBar miniMixer { engine };
    juce::OwnedArray<StripComp> strips;     // indexed by StripId
    juce::OwnedArray<BusComp> buses;        // indexed by BusId
    std::unique_ptr<HwOutComp> hwOut;
    BrowserComp browser { engine };
    PlaylistComp playlist { engine };
    ChainComp chain { engine };
    ChainComp chain2 { engine };   // FX mode: the SOUNDS insert next to the MIC one
    bool fxPanelsSet = false;
    BoardComp board { engine };
    PlayAreaComp playArea { engine };
    int centerView = ToolbarComp::ViewPlaylist;   // last pane toggled (keyboard focus)
    int mode = ToolbarComp::ModeArrange;           // MIX / BOARD / ARRANGE / FX
    bool deckOpen = false, drawerWanted = false;   // the mixer deck unfolded outside MIX; Play Area drawer in BOARD / ARRANGE
    juce::TextButton foldDeck { juce::CharPointer_UTF8 ("FOLD \xe2\x96\xb2") };
    void applyMode();                              // derive panes from the mode and lay them out
    // FL-style workspace: playlist in the middle, channel rack docked beside it, Play Area as a bottom drawer
    bool plOn = true, rackOn = false, drawerOn = false;
    int rackW = 380, drawerH = 290;
    float drawerShown = 0.0f;   // 0..1, the drawer slides
    // the user's arrangement of the workspace (saved in <UI>): the rack beside the playlist in ARRANGE, the rack in
    // BOARD (off = the Play Area takes the middle), and where the rack docks next to the playlist
    bool arrRack = true, boardRack = true;
    int rackPos = 0;            // RackRight / RackLeft / RackBelow / RackAbove
    int rackH = 260;            // stacked: the rack's height
    bool rackStacked = false;   // the last layout actually stacked them (it falls back to side by side when it can't fit)
    class SplitBar;
    std::unique_ptr<SplitBar> rackSplit, drawerSplit, rackSplitH;
    void syncWorkspaceKeys();
public:
    enum RackPos { RackRight = 0, RackLeft, RackBelow, RackAbove };
    void setRackShown (bool);      // in the current workspace mode (ARRANGE: beside the playlist)
    void setPlaylistShown (bool);  // hiding the playlist leaves the rack (or, with the rack hidden too, the Play Area)
    void setRackPos (int);
    int getRackPos() const { return rackPos; }
    bool rackIsOn() const { return rackOn; }
    bool playlistIsOn() const { return plOn; }
    void openPane (int v);       // make sure a pane is showing (Open in Play Area etc.)
    void setMode (int m);
    void setDeckOpen (bool);
    void settleLayout() { drawerShown = drawerOn ? 1.0f : 0.0f; resized(); }   // snapshots: skip the slide
    int currentMode() const { return mode; }
    bool deckIsOpen() const { return deckOpen; }
    bool browserIsOn() const { return browserOn; }
    bool drawerIsOn() const { return drawerOn; }
private:
    bool browserOn = true, fxOn = true, mixerOn = true;
    bool recArmed = false;
    bool recSilenceWarned = false, recDiskWarned = false;
    juce::uint32 lastDiskCheckMs = 0;
    double recStartBeat = 0.0;
    juce::Rectangle<int> hwInSection, virtInSection, masterSection;   // painted section frames
    int fxStrip = StripMic;
    juce::String lastHint;
    std::unique_ptr<juce::FileChooser> chooser;
    ToastComp toastComp;
    CoachChip coachChip;                      // clip / too-quiet hints with a one-click fix
    LevelCoach coach;
    int seenMutedEvents = 0;
    void extrasTick();                        // mic safety events -> toast / tone / coach chip (runs even while hidden)
    void applyCoachFix (const CoachHint&);
    std::unique_ptr<ControlUi::LearnListener> learnListener;
    ShortcutOverlay shortcuts { engine };
    juce::Component::SafePointer<juce::DialogWindow> settingsWindow;
    // hover tooltips: Settings > Tips & hints decides the delay, or turns them off
    struct VoxTooltipWindow : juce::TooltipWindow
    {
        using juce::TooltipWindow::TooltipWindow;
        juce::String getTipFor (juce::Component& c) override { return Tips::get().allowed (Tips::HoverTooltips) ? juce::TooltipWindow::getTipFor (c) : juce::String(); }
    };
    VoxTooltipWindow tips { this, 600 };
};
