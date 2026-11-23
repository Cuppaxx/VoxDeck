#pragma once
#include <JuceHeader.h>
#include "Engine.h"
#include "Style.h"

// FL Studio-style workspace pieces: toolbar (transport / BPM / time / hint bar / window buttons),
// file browser, and the playlist (arrangement timeline). No FL artwork - same workflow and layout.

//==============================================================================
class LcdDisplay : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<juce::String()> text;
    std::function<void (double delta)> onDrag;   // vertical drag, in "units" (1 per 3 px)
    std::function<void()> onDoubleClick, onClick;
    juce::String caption;
    juce::Colour colour { 0xffffb547 };
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override { if (onDoubleClick) onDoubleClick(); }
    void refresh() { const auto t = text ? text() : juce::String(); if (t != last) { last = t; repaint(); } }
private:
    juce::String last;
    int lastY = 0; bool dragged = false;
};

// The logo, used as the main menu button (like FL's top-left menu).
class LogoButton : public juce::Button
{
public:
    LogoButton() : Button ("VoxDeck") {}
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

class ToolbarComp : public juce::Component, public juce::TooltipClient
{
public:
    // One workspace, four modes (see docs/ui-architecture.md). The mixer deck sits above all of them.
    enum Mode { ModeMix = 0, ModeBoard, ModeArrange, ModeFx, NumModes };
    enum Panel { PanelBrowser = 0, PanelDrawer };
    // older names, still used by tests and links between panes
    enum View { ViewPlaylist = ModeArrange, ViewRack = ModeBoard, ViewPlayArea = 100 };

    explicit ToolbarComp (Engine&);
    void mouseDown (const juce::MouseEvent&) override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void tick();                                   // ~30 Hz from MainComponent
    void setHint (const juce::String&);
    void setModeState (int mode, bool browser, bool drawer);   // mode tab lit, sidebar / drawer keys

    std::function<void()> onPlay, onStop, onMenu;
    std::function<void (bool)> onRecArm, onPatternMode;
    std::function<void()> onRecMenu;   // right-click REC: what to record
    std::function<void()> onMetroMenu; // right-click METRO: sound, volume, accent, count-in
    int metroClicksSeen = 0; juce::uint32 metroFlashUntil = 0; bool metroFlashAccent = false;
    std::function<void (int)> onView;
    std::function<void (int)> onPanelToggle;
    std::function<void (double)> onBpmChanged;
    std::function<void (bool)> onMetronome;

    LogoButton menuBtn;
    juce::TextButton play, stop, rec, pat { "PAT" }, song { "SONG" }, tap { "TAP" }, metro { "METRO" };
    juce::TextButton views[NumModes], panels[2];
private:
    Engine& engine;
    LcdDisplay bpm, time;
    juce::Label hint;
    float cpuShown = 0.0f;
    int ramMb = 0, ramTick = 0;   // process private memory, refreshed ~2x a second
    int xruns = 0;                // dropouts since start (device xruns + bridge underruns)
    juce::String cpuTip;
    juce::String getTooltip() override;
    bool showBars = true;
    juce::Rectangle<int> cpuArea, midiArea;   // midiArea: the MIDI activity LED
    int midiKey = -1;
    juce::Array<double> taps;   // tap-tempo timestamps (ms)
};

//==============================================================================
class BrowserComp : public juce::Component, private juce::Timer
{
public:
    explicit BrowserComp (Engine&);
    ~BrowserComp() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshProject();                          // soundboard changed
    void refreshRecordings();                       // a take was saved: rescan Recordings now
    void tick();                                    // frame timer: preview indicator
    static inline BrowserComp* current = nullptr;   // for the tree items' animations
    std::function<void (const juce::File&)> onAddToRack;
private:
    void timerCallback() override;
    void startIndexing();
    void poll();                                    // rescan open folders (every ~2 s)
    std::unique_ptr<juce::Timer> poller;
public:
    juce::TreeViewItem* revealing = nullptr;         // folder whose children are sliding in
    double revealStart = 0.0;
    juce::TreeViewItem* hovered = nullptr; double hoverStart = 0.0;
    juce::File previewFile; float previewLevel = 0.0f;
    juce::TreeView& getTree() { return tree; }
private:
    class Root;
    class ResultsModel;
    Engine& engine;
    juce::TextEditor search;
    juce::TreeView tree;
    juce::ListBox results;
    std::unique_ptr<Root> root;
    std::unique_ptr<ResultsModel> resultsModel;
    std::unique_ptr<juce::Thread> indexer;
    std::vector<juce::File> index;
    juce::CriticalSection indexLock;
    std::atomic<bool> indexReady { false };
    friend class ResultsModel;
};

//==============================================================================
// A small key with a vector icon: the playlist tool strip and the panel header keys. Same key face as every
// other button (VoxLookAndFeel); the icon is a Graphics path, lit in the key's on-colour while toggled on.
class IconKey : public juce::TextButton
{
public:
    enum Icon { Select = 0, Pencil, Paint, Slice, Erase, Mute, Slip, Zoom,            // playlist tools (same order as PlaylistTools::Tool)
                Close, Swap, SwapV, StackRows, StackCols, Rack, PlaylistLanes };
    explicit IconKey (int iconId = Select) : icon (iconId) {}
    int icon;
    void paintButton (juce::Graphics&, bool over, bool down) override;
    static void drawIcon (juce::Graphics&, int icon, juce::Rectangle<float>, juce::Colour);
};

// FL-style playlist tools. The edits are plain functions on an Arrangement so the mouse handlers and
// --selftest playlist-tools run exactly the same code.
namespace PlaylistTools
{
    enum Tool { Select = 0, Pencil, Paint, Slice, Erase, Mute, Slip, Zoom, NumTools };
    juce::String name (int tool);
    juce::String tip (int tool);
    int keyFor (int tool);                       // 'E', 'P', 'B', 'C', 'D', 'T', 'S', 'Z'
    int toolForKey (int keyCode);                // -1 if none
    juce::MouseCursor cursor (int tool);         // drawn from the tool's icon

    // how long a clip may get from where it starts (the file's end unless it loops)
    double maxLength (const Playlist::Arrangement&, const Playlist::Clip&);
    bool isFree (const Playlist::Arrangement&, int track, double from, double to, int ignoreId = -1);
    // Slice: splits a clip at a beat; returns the new right-hand part's id, or -1 if the beat isn't inside it
    int split (Playlist::Arrangement&, int clipId, double beat);
    // Pencil: a copy of `brush` at track / start (length <= 0: the brush's length); returns its id
    int place (Playlist::Arrangement&, const Playlist::Clip& brush, int track, double startBeat, double lengthBeats = -1.0);
    // Pencil drag / right edge: sets the length the way trimming the right edge does (reversed clips reach back into the file)
    void setLength (Playlist::Arrangement&, int clipId, const Playlist::Clip& original, double lengthBeats);
    // Paint: copies of `brush` back to back from `anchor` (both ways) covering [anchor, toBeat], skipping occupied slots; new ids
    juce::Array<int> paint (Playlist::Arrangement&, const Playlist::Clip& brush, int track, double anchor, double toBeat);
    // Delete: removes clips; returns how many went
    int erase (Playlist::Arrangement&, const juce::Array<int>& ids);
    // Mute: sets one clip's mute; returns false if there's no such clip
    bool setMute (Playlist::Arrangement&, int clipId, bool mute);
    // Slip: moves the audio inside the clip by deltaBeats (positive = the sound moves later), clip stays put;
    // `original` is the clip when the drag started. Returns the offset it ended on.
    double slip (Playlist::Arrangement&, int clipId, const Playlist::Clip& original, double deltaBeats);
}

//==============================================================================
class PlaylistComp : public juce::Component,
                     public juce::DragAndDropTarget,
                     public juce::FileDragAndDropTarget,
                     private juce::ChangeListener,
                     private juce::ScrollBar::Listener
{
public:
    explicit PlaylistComp (Engine&);
    ~PlaylistComp() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void tick();                                   // playhead follow
    void changed();                                // arrangement edited: resync player + save

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int x, int y) override;

    double pxPerBeat = 22.0;
    int trackH = 44;

    // clip editing (also used by the clip settings window)
    std::function<void (const juce::File&)> onOpenInPlayArea;
    std::function<void (const juce::File&)> onVocode;   // "Vocode to this" (VX Vocode on MIC)
    std::function<void (const juce::File&)> onAddToRack, onClipSelected;   // workspace links
    int lastOpenedClip = -1;                    // which clip "Open in Play Area" came from (for SEND BACK)
    juce::File highlightFile;                   // the channel selected in the rack: its clips light up
    void setHighlightFile (const juce::File& f) { if (f != highlightFile) { highlightFile = f; repaint(); } }
    Playlist::Clip* addFileAtPlayhead (const juce::File&, juce::Colour = juce::Colours::transparentBlack);
    void notifySelection();
    void pushUndo();
    void undo();
    void redo();
    void openClipSettings (int clipId);
    juce::Image renderClipSettings (int clipId);   // snapshots: the settings panel drawn offscreen
    void deleteClips (juce::Array<int> ids);
    void duplicateSelection();
    void setReverse (Playlist::Clip&, bool);
    void setNormalize (Playlist::Clip&, bool);
    juce::Array<int> selection;

    // tools (FL: E select, P pencil, B paint, C slice, D delete, T mute, S slip, Z zoom)
    void setTool (int tool);
    int getTool() const { return tool; }
    std::function<void (const juce::String&)> onHint;              // toolbar hint bar
    std::function<void()> onTogglePlay;                            // Space in a floating window (Channel settings): play / pause
    juce::DocumentWindow* clipSettingsWindow() const { return clipWin.get(); }   // tests
    // workspace header keys: hide this panel / show-hide the channel rack beside it
    std::function<void()> onHide, onToggleRack;
    void setRackShown (bool);
    void previewHover (juce::Point<float> p) { hoverPos = p; repaint(); }   // snapshots: what the tool shows under the mouse
    juce::Point<float> clipCentre (int clipId) const;                       // snapshots / tests
    juce::Point<float> pointFor (double beat, int track) const { return { beatToX (beat), trackY (track) + (float) trackH * 0.5f }; }
    int undoDepth() const { return (int) undoStack.size(); }
    void mouseExit (const juce::MouseEvent&) override;

private:
    friend class ClipSettingsComp;
    friend class ClipWindow;
    void showClipMenu (int clipId, juce::Point<float> at);
    void splitClip (int clipId, double beat);
    void chopClip (int clipId, double stepBeats);
    void restore (const juce::String& xml);
    bool isSelected (int id) const { return selection.contains (id); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }
    void scrollBarMoved (juce::ScrollBar*, double) override;
    void updateScrollBars();
    double snap (double beat) const;
    double xToBeat (float x) const;
    float beatToX (double beat) const;
    int yToTrack (float y) const;
    float trackY (int t) const;
    juce::Rectangle<float> clipRect (const Playlist::Clip&) const;
    Playlist::Clip* clipAt (juce::Point<float>, int& edge);
    juce::AudioThumbnail* thumbFor (const juce::File&);
    void addFileAt (const juce::File&, juce::Point<int>, juce::Colour);
    juce::Rectangle<int> gridArea() const;
    bool isShort() const { return getHeight() < 190; }

    Engine& engine;
    Playlist::Arrangement& arr;
    juce::ComboBox snapBox;
    juce::TextButton zoomIn { "+" }, zoomOut { "-" }, loopBtn { "LOOP" }, addBtn { "+ AUDIO" }, clearBtn { "CLEAR" };
    juce::OwnedArray<IconKey> toolKeys;
    IconKey rackKey { IconKey::Rack }, hideKey { IconKey::Close };
    juce::Label title;
    juce::ScrollBar hbar { false }, vbar { true };
    double scrollBeat = 0.0;
    float scrollY = 0.0f;
    static constexpr int headerW = 150, rulerH = 26, barH = 32;

    // interaction
    enum class Drag { None, Move, TrimL, TrimR, FadeIn, FadeOut, Marquee, Ruler, Volume, Tool };
    int tool = PlaylistTools::Select;
    Playlist::Clip brush;                      // what the pencil / paint brush places: the last clip clicked or placed
    bool hasBrush = false;
    bool pickBrush (Playlist::Clip&);          // the brush, else the selected clip, else the last clip; false when there's none
    bool toolDown (const juce::MouseEvent&, Playlist::Clip* under);   // true: the tool took the click
    void toolDrag (const juce::MouseEvent&);
    void toolUp();
    void zoomAround (float x, double factor);
    juce::Array<int> clipsAlong (juce::Point<float> from, juce::Point<float> to);
    int toolClip = -1, toolTrack = -1, toolTrack2 = -1;
    double toolBeat = 0.0;
    bool toolTarget = false, toolMoved = false;
    juce::Array<int> toolVisited;
    juce::Point<float> lastToolPos, hoverPos { -1.0f, -1.0f };
    void paintToolHover (juce::Graphics&, juce::Rectangle<int> lanes);
    Drag drag = Drag::None;
    int dragClip = -1, dragTrack = -1;
    Playlist::Clip dragOrig;
    std::vector<Playlist::Clip> dragOrigs;   // the whole selection, for group moves
    juce::Array<int> marqueeBase;
    juce::Rectangle<float> marquee;
    bool noSnap = false;
    double snapE (double beat) const { return noSnap ? beat : snap (beat); }
    juce::String pendingUndo;
    std::vector<juce::String> undoStack, redoStack;
    std::unique_ptr<juce::DocumentWindow> clipWin;
    double dragStartBeat = 0.0;
    juce::Point<float> downPos;
    bool rulerDragged = false;
    enum class RulerMode { Scrub, NewLoop, LoopStart, LoopEnd } rulerMode = RulerMode::Scrub;   // what a ruler drag does
    juce::Rectangle<int> dropHint;
    float lastPlayheadX = -1.0f;

    juce::AudioThumbnailCache thumbCache { 128 };
    std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbs;
    std::unique_ptr<juce::FileChooser> chooser;
};

//==============================================================================
// Collapsed mixer: a thin bar with bus meters, so the mixer can fold away like in FL.
class MiniMixerBar : public juce::Component
{
public:
    explicit MiniMixerBar (Engine&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void tick();
    std::function<void()> onExpand;
    juce::TextButton expand { "MIXER" }, micMute { "MIC MUTE" }, stopAll { "STOP ALL" }, clipBtn { "CLIP" };
    std::function<void()> onClip;
private:
    Engine& engine;
    juce::OwnedArray<juce::Component> meters;
    float levels[NumBuses] {};
    bool micPulse = false;
};
