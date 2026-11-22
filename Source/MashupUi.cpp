#include "MashupUi.h"
#include "Mashup.h"
#include "FlUi.h"
#include "Anim.h"

using namespace juce;

namespace
{
//==============================================================================
// A tempo readout: VFD digits; drag up / down to change (Shift = fine), double-click to type.
class BpmField : public Component, public SettableTooltipClient
{
public:
    std::function<void (double)> onChange;
    Colour colour = Theme::accent;
    double value = 120.0;
    bool enabled = true;

    void setValue (double v, bool notify)
    {
        v = jlimit (30.0, 300.0, std::round (v * 100.0) / 100.0);
        if (std::abs (v - value) < 1.0e-9) return;
        value = v;
        repaint();
        if (notify && onChange) onChange (value);
    }
    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        Style::well (g, r, 4.0f);
        g.setColour (Theme::vfd); g.fillRoundedRectangle (r.reduced (3.0f), 3.0f);
        auto t = r.reduced (9.0f, 7.0f);
        auto unit = t.removeFromRight (30.0f);
        Style::sevenSeg (g, String (value, 2).paddedLeft (' ', 6), t, enabled ? colour : Theme::dim.withAlpha (0.5f));
        Style::engraved (g, "BPM", unit.toNearestInt().withTrimmedTop ((int) unit.getHeight() / 2), Justification::centredRight, 9.5f);
    }
    void mouseDown (const MouseEvent&) override { lastY = 0; dragging = false; }
    void mouseDrag (const MouseEvent& e) override
    {
        if (! enabled || editor != nullptr) return;
        const int dy = e.getDistanceFromDragStartY();
        const int step = dy - lastY;
        if (std::abs (step) < 2) return;
        dragging = true;
        lastY = dy;
        setValue (value - step * (e.mods.isShiftDown() ? 0.005 : 0.05), true);
    }
    void mouseDoubleClick (const MouseEvent&) override
    {
        if (! enabled) return;
        editor = std::make_unique<TextEditor>();
        editor->setFont (Style::font (18.0f, true));
        editor->setJustification (Justification::centred);
        editor->setInputRestrictions (7, "0123456789.,");
        editor->setText (String (value, 2), false);
        editor->selectAll();
        editor->setColour (TextEditor::backgroundColourId, Theme::vfd);
        editor->setColour (TextEditor::textColourId, colour);
        editor->setColour (TextEditor::outlineColourId, colour.withAlpha (0.6f));
        editor->setColour (TextEditor::focusedOutlineColourId, colour);
        addAndMakeVisible (*editor);
        editor->setBounds (getLocalBounds().reduced (4));
        auto commit = [this] (bool ok)
        {
            if (editor == nullptr) return;
            const double v = editor->getText().replaceCharacter (',', '.').getDoubleValue();
            auto sp = SafePointer<BpmField> (this);
            MessageManager::callAsync ([sp] { if (sp != nullptr) sp->editor.reset(); });
            if (ok && v >= 30.0 && v <= 300.0) setValue (v, true);
        };
        editor->onReturnKey = [commit] { commit (true); };
        editor->onEscapeKey = [commit] { commit (false); };
        editor->onFocusLost = [commit] { commit (true); };
        editor->grabKeyboardFocus();
    }
private:
    int lastY = 0;
    bool dragging = false;
    std::unique_ptr<TextEditor> editor;
};

class Worker : public Thread
{
public:
    Worker (const String& name, std::function<void (Worker&)> f) : Thread (name), fn (std::move (f)) {}
    void run() override { fn (*this); }
private:
    std::function<void (Worker&)> fn;
};

//==============================================================================
class MashupComp : public Component, private Timer
{
public:
    MashupComp (PlaylistComp& o, Engine& e, int clipA, int clipB, bool synchronous = false)
        : owner (&o), engine (e)
    {
        formats.registerBasicFormats();
        const int ids[2] = { clipA, clipB };
        for (int i = 0; i < 2; ++i)
        {
            auto& s = side[i];
            if (auto* c = e.arrangement.find (ids[i])) s.song = Mashup::songFromClip (*c, e.arrangement.secondsPerBeat());
            s.song.bpm = e.arrangement.bpm;
            s.bpm.colour = i == 0 ? Theme::accent : Theme::accent2;
            s.bpm.setTooltip ("This song's tempo. Drag up / down (Shift = fine), double-click to type.");
            s.bpm.onChange = [this, i] (double v) { side[i].song.bpm = v; side[i].typed = true; targetChanged(); };
            addAndMakeVisible (s.bpm);
            s.half.onClick = [this, i] { side[i].bpm.setValue (side[i].bpm.value * 0.5, true); };
            s.dbl.onClick = [this, i] { side[i].bpm.setValue (side[i].bpm.value * 2.0, true); };
            s.tap.onClick = [this, i] { tap (i); };
            s.det.onClick = [this, i]
            {
                if (side[i].info.ok) { side[i].bpm.setValue (side[i].info.bpm, true); side[i].typed = false; repaint(); }
            };
            s.half.setTooltip ("Half the tempo (a song detected at double time)");
            s.dbl.setTooltip ("Double the tempo (a song detected at half time)");
            s.tap.setTooltip ("Tap along with the song's beat (4+ taps)");
            s.det.setTooltip ("Back to the detected tempo");
            for (auto* b : { &s.half, &s.dbl, &s.tap, &s.det }) addAndMakeVisible (b);
            knob (s.key, -12.0, 12.0, 1.0, 0.0, [this, i] (double v) { side[i].song.semitones = v; });
            s.key.setTooltip ("Key shift in semitones (pitch only, the tempo stays). Double-click: 0");
            knob (s.level, 0.0, 2.0, 0.0, 1.0, [this, i] (double v) { side[i].song.level = (float) v; });
            s.level.setSkewFactorFromMidPoint (0.5);
            s.level.setDoubleClickReturnValue (true, 1.0);
            s.level.setValue (s.song.level, dontSendNotification);
            s.level.setTooltip ("Level: the new clip's volume. Double-click: 0 dB");
        }
        const char* names[] = { "SONG A", "SONG B", "AVERAGE", "TYPED" };
        for (int m = 0; m < 4; ++m)
        {
            auto& b = modeBtn[m];
            b.setButtonText (names[m]);
            b.setClickingTogglesState (true);
            b.setRadioGroupId (4711);
            b.setColour (TextButton::buttonOnColourId, m == 0 ? Theme::accent : m == 1 ? Theme::accent2 : Theme::good);
            b.onClick = [this, m] { if (modeBtn[m].getToggleState()) { mode = m; targetChanged(); } };
            addAndMakeVisible (b);
        }
        modeBtn[2].setToggleState (true, dontSendNotification);
        target.colour = Theme::good;
        target.setTooltip ("The tempo both songs are stretched to. Drag or double-click to type your own.");
        target.onChange = [this] (double) { mode = 3; modeBtn[3].setToggleState (true, dontSendNotification); targetChanged(); };
        addAndMakeVisible (target);

        align.setButtonText ("ALIGN FIRST BEATS");
        align.setTooltip ("Line the two songs up so their first strong beats land together (on a bar line)");
        setBpm.setButtonText ("SET PROJECT TEMPO");
        setBpm.setTooltip ("Set the playlist's BPM to the target so the bar grid matches the mashup");
        for (auto* b : { &align, &setBpm })
        {
            b->setClickingTogglesState (true);
            b->setToggleState (true, dontSendNotification);
            b->setColour (TextButton::buttonOnColourId, Theme::accent);
            addAndMakeVisible (b);
        }
        renderBtn.setColour (TextButton::buttonColourId, Theme::accent.darker (0.5f));
        renderBtn.setTooltip ("Write the stretched copies to Documents\\VoxDeck\\Recordings and put them on two new tracks (Ctrl+Z undoes)");
        renderBtn.onClick = [this] { if (rendering) cancelRender(); else startRender(); };
        closeBtn.onClick = [this] { closeWindow(); };
        addAndMakeVisible (renderBtn);
        addAndMakeVisible (closeBtn);

        for (int i = 0; i < 2; ++i) analyse (i, synchronous);
        setSize (680, 492);
        startTimerHz (30);
    }

    ~MashupComp() override
    {
        stopTimer();
        cancel = true;
        for (auto& s : side) if (s.worker != nullptr) s.worker->stopThread (5000);
        if (renderer != nullptr) renderer->stopThread (10000);
    }

    void setPretendProgress (double p) { rendering = p >= 0.0; progress = p; status = "Stretching " + side[p < 0.5 ? 0 : 1].song.name + "..."; refreshButtons(); }

    void paint (Graphics& g) override
    {
        g.fillAll (Theme::bg);
        auto r = getLocalBounds().toFloat().reduced (4.0f);
        Style::surface (g, r, 6.0f, Theme::panel, false);
        Style::screws (g, r, 8.0f);

        g.setColour (Theme::text);
        g.setFont (Style::display (17.0f));
        g.drawText ("MASHUP", header.withWidth (120), Justification::centredLeft);
        g.setColour (Theme::dim);
        g.setFont (Style::font (11.0f));
        g.drawText ("Beat-match two songs: both are time-stretched to one tempo (pitch kept), first beats lined up.",
                    header.withTrimmedLeft (104), Justification::centredLeft);

        for (int i = 0; i < 2; ++i)
        {
            auto& s = side[i];
            const Colour col = i == 0 ? Theme::accent : Theme::accent2;
            Style::well (g, s.area.toFloat(), 5.0f);
            auto a = s.area.reduced (12, 8);
            auto top = a.removeFromTop (20);
            Style::led (g, top.removeFromLeft (12).toFloat().withSizeKeepingCentre (9.0f, 9.0f), s.song.colour, 1.0f);
            top.removeFromLeft (6);
            g.setColour (col);
            g.setFont (Style::font (11.0f, true));
            g.drawText (i == 0 ? "A" : "B", top.removeFromRight (16), Justification::centredRight);
            g.setColour (Theme::text);
            g.setFont (Style::font (13.0f, true));
            g.drawText (s.song.name.isEmpty() ? String ("(missing clip)") : s.song.name, top, Justification::centredLeft, true);
            auto line = a.removeFromTop (16);
            g.setFont (Style::font (10.5f));
            if (s.analysing)
            {
                g.setColour (Theme::warn);
                const int dots = (int) (Time::getMillisecondCounter() / 300) % 4;
                g.drawText ("Finding the tempo" + String::repeatedString (".", dots), line, Justification::centredLeft);
            }
            else if (s.info.ok)
            {
                g.setColour (Theme::dim);
                String t = "DETECTED " + String (s.info.bpm, 2) + " BPM  " + String (roundToInt (s.info.confidence * 100)) + "% sure  -  1st beat "
                         + String (s.song.firstBeatSec - s.song.startSec, 2) + " s";
                if (s.typed) t = "DETECTED " + String (s.info.bpm, 2) + " BPM  -  yours: " + String (s.bpm.value, 2);
                g.drawText (t, line, Justification::centredLeft, true);
            }
            else
            {
                g.setColour (Theme::danger);
                g.drawText ("No tempo found (" + s.info.error + ") - type or tap it", line, Justification::centredLeft, true);
            }
            // knob captions + values
            for (auto* k : { &s.key, &s.level })
            {
                auto b = k->getBounds();
                Style::engraved (g, k == &s.key ? "KEY" : "LEVEL", { b.getX() - 10, b.getY() - 15, b.getWidth() + 20, 13 }, Justification::centred, 10.0f);
                auto val = Rectangle<float> ((float) b.getX() - 6.0f, (float) b.getBottom() + 3.0f, (float) b.getWidth() + 12.0f, 16.0f);
                g.setColour (Theme::vfd); g.fillRoundedRectangle (val, 2.5f);
                g.setColour (Colours::black.withAlpha (0.6f)); g.drawRoundedRectangle (val, 2.5f, 1.0f);
                g.setColour (col);
                g.setFont (Style::font (10.5f, true));
                const double v = k->getValue();
                String txt;
                if (k == &s.key) { const int st = roundToInt (v); txt = st == 0 ? String ("0 st") : (st > 0 ? "+" : "") + String (st) + " st"; }
                else txt = v <= 0.0001 ? String ("-inf") : String (Decibels::gainToDecibels (v), 1) + " dB";
                g.drawText (txt, val.toNearestInt(), Justification::centred);
            }
            // what the stretch does
            const double tgt = target.value;
            const double ratio = s.song.ratio (tgt);
            auto fmtT = [] (double sec) { const int t = roundToInt (sec); return String (t / 60) + ":" + String (t % 60).paddedLeft ('0', 2); };
            auto info = s.infoArea;
            g.setFont (Style::font (11.0f, true));
            g.setColour (std::abs (ratio - 1.0) > 0.25 ? Theme::warn : Theme::text);
            g.drawText ("x" + String (1.0 / ratio, 3) + " speed", info.removeFromTop (18), Justification::centredLeft);
            g.setColour (Theme::dim);
            g.setFont (Style::font (10.5f));
            g.drawText (fmtT (s.song.lenSec) + "  ->  " + fmtT (s.song.lenSec * ratio), info.removeFromTop (16), Justification::centredLeft);
            g.drawText (String (s.bpm.value, 1) + " -> " + String (tgt, 1) + " BPM", info.removeFromTop (16), Justification::centredLeft);
            if (std::abs (ratio - 1.0) > 0.25)
            {
                g.setColour (Theme::warn);
                g.drawText ("big stretch: try /2 or x2", info.removeFromTop (16), Justification::centredLeft);
            }
        }

        Style::well (g, targetArea.toFloat(), 5.0f);
        Style::engraved (g, "TARGET TEMPO", targetArea.reduced (12, 6).removeFromTop (14), Justification::centredLeft, 10.0f);

        // progress
        auto pb = progressArea.toFloat();
        Style::well (g, pb, 4.0f);
        if (rendering || progress >= 1.0)
        {
            auto fill = pb.reduced (3.0f);
            fill = fill.withWidth (fill.getWidth() * (float) jlimit (0.0, 1.0, progress.load()));
            Style::litFill (g, fill, 3.0f, rendering ? Theme::accent : Theme::good);
        }
        g.setColour (rendering && progress > 0.45 ? Theme::ink : Theme::text);
        g.setFont (Style::font (11.0f, rendering));
        g.drawText (rendering ? status + "  " + String (roundToInt (progress.load() * 100.0)) + "%" : status, progressArea.reduced (10, 0), Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (18, 14);
        header = r.removeFromTop (26);
        r.removeFromTop (8);
        auto songs = r.removeFromTop (226);
        const int w = (songs.getWidth() - 12) / 2;
        for (int i = 0; i < 2; ++i)
        {
            auto& s = side[i];
            s.area = (i == 0 ? songs.removeFromLeft (w) : songs.removeFromRight (w));
            auto a = s.area.reduced (12, 8);
            a.removeFromTop (20 + 16 + 8);
            auto row = a.removeFromTop (50);
            s.bpm.setBounds (row.removeFromLeft (168));
            row.removeFromLeft (8);
            auto grid = row;
            const int bw = (grid.getWidth() - 4) / 2;
            auto r1 = grid.removeFromTop (23), r2 = grid.withTrimmedTop (4);
            s.half.setBounds (r1.removeFromLeft (bw)); s.dbl.setBounds (r1.withTrimmedLeft (4));
            s.tap.setBounds (r2.removeFromLeft (bw)); s.det.setBounds (r2.withTrimmedLeft (4));
            a.removeFromTop (26);
            auto kr = a.removeFromTop (60);
            s.key.setBounds (kr.removeFromLeft (70).withSizeKeepingCentre (54, 54));
            kr.removeFromLeft (8);
            s.level.setBounds (kr.removeFromLeft (70).withSizeKeepingCentre (54, 54));
            kr.removeFromLeft (14);
            s.infoArea = kr.withTrimmedTop (-6);
        }
        r.removeFromTop (10);
        targetArea = r.removeFromTop (78);
        {
            auto t = targetArea.reduced (12, 8);
            t.removeFromTop (18);
            target.setBounds (t.removeFromRight (168));
            t.removeFromRight (14);
            auto btns = t.withSizeKeepingCentre (t.getWidth(), 28);
            const int bw = (btns.getWidth() - 3 * 6) / 4;
            for (auto& b : modeBtn) { b.setBounds (btns.removeFromLeft (bw)); btns.removeFromLeft (6); }
        }
        r.removeFromTop (10);
        auto opts = r.removeFromTop (28);
        align.setBounds (opts.removeFromLeft (200)); opts.removeFromLeft (8);
        setBpm.setBounds (opts.removeFromLeft (200));
        r.removeFromTop (12);
        auto bottom = r.removeFromTop (32);
        closeBtn.setBounds (bottom.removeFromRight (90));
        bottom.removeFromRight (8);
        renderBtn.setBounds (bottom.removeFromRight (130));
        bottom.removeFromRight (10);
        progressArea = bottom;
    }

    bool keyPressed (const KeyPress& k) override
    {
        if (k == KeyPress::escapeKey) { closeWindow(); return true; }
        return false;
    }

private:
    struct Side
    {
        Mashup::Song song;
        Mashup::TempoInfo info;
        bool analysing = false, typed = false;
        BpmField bpm;
        TextButton half { "/2" }, dbl { "x2" }, tap { "TAP" }, det { "DETECTED" };
        Slider key, level;
        Array<double> taps;
        std::unique_ptr<Worker> worker;
        Rectangle<int> area, infoArea;
    };

    void knob (Slider& s, double lo, double hi, double step, double val, std::function<void (double)> apply)
    {
        s.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        s.setRange (lo, hi, step);
        s.setValue (val, dontSendNotification);
        s.setDoubleClickReturnValue (true, val);
        s.onValueChange = [this, &s, apply] { apply (s.getValue()); repaint(); };
        addAndMakeVisible (s);
    }

    void analyse (int i, bool synchronous)
    {
        auto& s = side[i];
        if (! s.song.file.existsAsFile()) { s.info.error = "file missing"; return; }
        s.analysing = true;
        const auto file = s.song.file;
        const double from = s.song.startSec;
        if (synchronous)
        {
            applyAnalysis (i, Mashup::detectTempoCached (file, formats, from, &cancel));
            return;
        }
        auto sp = SafePointer<MashupComp> (this);
        s.worker = std::make_unique<Worker> ("VoxDeck tempo", [this, sp, i, file, from] (Worker&)
        {
            auto info = Mashup::detectTempoCached (file, formats, from, &cancel);
            MessageManager::callAsync ([sp, i, info] { if (sp != nullptr) sp->applyAnalysis (i, info); });
        });
        s.worker->startThread (Thread::Priority::low);
    }

    void applyAnalysis (int i, const Mashup::TempoInfo& info)
    {
        auto& s = side[i];
        s.analysing = false;
        s.info = info;
        if (info.ok)
        {
            s.song.firstBeatSec = Mashup::firstBeatInRegion (info, s.song.startSec, s.song.lenSec);
            if (! s.typed) { s.bpm.setValue (info.bpm, false); s.song.bpm = s.bpm.value; }
        }
        else if (! s.typed) { s.bpm.setValue (engine.arrangement.bpm, false); s.song.bpm = s.bpm.value; }
        targetChanged();
    }

    void tap (int i)
    {
        auto& s = side[i];
        const double now = Time::getMillisecondCounterHiRes();
        if (! s.taps.isEmpty() && now - s.taps.getLast() > 2000.0) s.taps.clear();
        s.taps.add (now);
        if (s.taps.size() > 12) s.taps.remove (0);
        if (s.taps.size() >= 4)
            s.bpm.setValue (60000.0 / ((s.taps.getLast() - s.taps.getFirst()) / (s.taps.size() - 1)), true);
        status = s.taps.size() < 4 ? "Tap " + String (4 - s.taps.size()) + " more..." : "Tapped " + String (s.bpm.value, 1) + " BPM for " + s.song.name;
        repaint();
    }

    void targetChanged()
    {
        if (mode == 0) target.setValue (side[0].bpm.value, false);
        else if (mode == 1) target.setValue (side[1].bpm.value, false);
        else if (mode == 2) target.setValue ((side[0].bpm.value + side[1].bpm.value) * 0.5, false);
        refreshButtons();
        repaint();
    }

    bool ready() const { return ! side[0].analysing && ! side[1].analysing && side[0].song.file.existsAsFile() && side[1].song.file.existsAsFile(); }

    void refreshButtons()
    {
        renderBtn.setButtonText (rendering ? "CANCEL" : "RENDER");
        renderBtn.setEnabled (rendering || ready());
        for (auto& s : side) for (Component* c : { (Component*) &s.bpm, (Component*) &s.half, (Component*) &s.dbl, (Component*) &s.tap, (Component*) &s.det, (Component*) &s.key, (Component*) &s.level })
            c->setEnabled (! rendering);
        for (auto& s : side) { s.bpm.enabled = ! rendering; s.det.setEnabled (! rendering && s.info.ok); }
        target.enabled = ! rendering;
        for (auto& b : modeBtn) b.setEnabled (! rendering);
        align.setEnabled (! rendering); setBpm.setEnabled (! rendering);
        if (! rendering && status.isEmpty()) status = ready() ? "Ready. RENDER writes two new files; the originals aren't touched." : "Analysing...";
    }

    void startRender()
    {
        if (! ready() || rendering) return;
        settings = {};
        for (int i = 0; i < 2; ++i)
        {
            settings.song[i] = side[i].song;
            settings.song[i].bpm = side[i].bpm.value;
            settings.song[i].semitones = side[i].key.getValue();
            settings.song[i].level = (float) side[i].level.getValue();
            // the clip may have moved since the window opened
            if (auto* c = engine.arrangement.find (side[i].song.clipId)) settings.song[i].startBeat = c->startBeat;
        }
        settings.targetBpm = target.value;
        settings.alignBeats = align.getToggleState();
        settings.setProjectBpm = setBpm.getToggleState();
        settings.format = engine.recorder.format.load();
        settings.outDir = Playlist::recordingsFolder();
        rendering = true;
        progress = 0.0;
        status = "Stretching...";
        refreshButtons();
        auto sp = SafePointer<MashupComp> (this);
        const auto st = settings;
        renderer = std::make_unique<Worker> ("VoxDeck mashup render", [this, sp, st] (Worker& w)
        {
            auto res = Mashup::render (st, formats, [this, &w] (double p)
            {
                progress = p;
                return ! w.threadShouldExit() && ! cancel.load() && ! renderCancel.load();
            });
            MessageManager::callAsync ([sp, res] { if (sp != nullptr) sp->renderDone (res); });
        });
        renderer->startThread (Thread::Priority::low);   // never competes with the audio
    }

    void cancelRender() { renderCancel = true; status = "Cancelling..."; repaint(); }

    void renderDone (Mashup::Result res)
    {
        if (renderer != nullptr) renderer->stopThread (2000);
        rendering = false;
        renderCancel = false;
        if (! res.ok)
        {
            progress = 0.0;
            status = res.error == "cancelled" ? String ("Cancelled - nothing was written.") : "Failed: " + res.error;
        }
        else if (owner == nullptr) status = "The playlist went away";
        else
        {
            owner->pushUndo();
            if (Mashup::place (engine.arrangement, res, settings, formats))
            {
                owner->changed();
                progress = 1.0;
                status = "Done in " + String (res.renderMs / 1000.0, 1) + " s: on tracks " + String (res.track[0] + 1) + " + " + String (res.track[1] + 1)
                       + " at " + String (settings.targetBpm, 2) + " BPM (Ctrl+Z undoes)";
            }
            else
            {
                owner->undo();   // nothing changed, but keep the undo stack honest
                status = "Failed: " + res.error;
            }
        }
        refreshButtons();
        repaint();
    }

    void closeWindow()
    {
        auto* w = findParentComponentOfClass<DocumentWindow>();
        if (w != nullptr) w->closeButtonPressed();
    }

    void timerCallback() override
    {
        if (owner == nullptr) { stopTimer(); closeWindow(); return; }
        if (rendering || side[0].analysing || side[1].analysing) repaint();
    }

    SafePointer<PlaylistComp> owner;
    Engine& engine;
    AudioFormatManager formats;          // our own: used from the worker threads
    Side side[2];
    TextButton modeBtn[4];
    int mode = 2;
    BpmField target;
    TextButton align, setBpm, renderBtn { "RENDER" }, closeBtn { "CLOSE" };
    Rectangle<int> header, targetArea, progressArea;
    std::atomic<bool> cancel { false }, renderCancel { false };
    std::atomic<double> progress { 0.0 };
    bool rendering = false;
    String status;
    Mashup::Settings settings;
    std::unique_ptr<Worker> renderer;
};

//==============================================================================
class MashupWindow : public DocumentWindow
{
public:
    MashupWindow (PlaylistComp& o, Engine& e, int a, int b)
        : DocumentWindow ("Mashup", Theme::bg, DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (24);
        auto* content = new MashupComp (o, e, a, b);
        setContentOwned (content, true);
        setResizable (false, false);
        centreAroundComponent (&o, getWidth(), getHeight());
        setVisible (true);
        Animator::get().fadeIn (*this, 140);
    }
    void closeButtonPressed() override;
    bool keyPressed (const KeyPress& k) override
    {
        if (k == KeyPress::escapeKey) { closeButtonPressed(); return true; }
        return DocumentWindow::keyPressed (k);
    }
    WindowControlKind findControlAtPoint (Point<float> p) const override { if (auto k = Style::frameKeyAt (*this, p)) return *k; return DocumentWindow::findControlAtPoint (p); }
};

// one mashup window at a time, gone before JUCE shuts down
class Holder : public DeletedAtShutdown
{
public:
    std::unique_ptr<MashupWindow> win;
    ~Holder() override { win.reset(); slot() = nullptr; }
    static Holder*& slot() { static Holder* h = nullptr; return h; }
    static Holder& get() { if (slot() == nullptr) slot() = new Holder(); return *slot(); }
};

void MashupWindow::closeButtonPressed()
{
    MessageManager::callAsync ([] { if (auto* h = Holder::slot()) h->win.reset(); });
}
}

namespace MashupUi
{
void open (PlaylistComp& owner, Engine& engine, int a, int b)
{
    auto* h = &Holder::get();
    h->win.reset();
    h->win = std::make_unique<MashupWindow> (owner, engine, a, b);
    h->win->toFront (true);
}

Image render (PlaylistComp& owner, Engine& engine, int a, int b, double progress)
{
    MashupComp comp (owner, engine, a, b, true);
    comp.setLookAndFeel (&owner.getLookAndFeel());
    comp.resized();
    if (progress >= 0.0) comp.setPretendProgress (progress);
    auto img = comp.createComponentSnapshot (comp.getLocalBounds());
    comp.setLookAndFeel (nullptr);
    return img;
}
}
