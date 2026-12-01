#include "FlUi.h"
#include "Anim.h"
#include "MashupUi.h"
#include "StemsUi.h"
#include "CropUi.h"

using namespace juce;

std::size_t processPrivateBytes();   // ProcStats.cpp

static Font fl (float h, bool bold = false) { return Style::font (h, bold); }

//==============================================================================
// VFD window: dark glass, faint ghost segments, glowing seven-segment digits, a caption in the corner
void LcdDisplay::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (Colours::black);
    g.fillRoundedRectangle (r, 3.0f);
    auto glass = r.reduced (2.0f);
    g.setGradientFill (ColourGradient (Theme::vfd.brighter (0.15f), 0.0f, glass.getY(), Theme::vfd, 0.0f, glass.getBottom(), false));
    g.fillRoundedRectangle (glass, 2.0f);
    if (caption.isNotEmpty())
    {
        g.setColour (colour.withAlpha (0.55f));
        g.setFont (fl (8.0f, true));
        g.drawText (caption, glass.reduced (4.0f, 1.0f).removeFromTop (9.0f).toNearestInt(), Justification::topLeft);
    }
    auto digits = glass.reduced (6.0f, 3.0f).withTrimmedTop (caption.isNotEmpty() ? 8.0f : 0.0f);
    Style::sevenSeg (g, last, digits, colour, true);
    // glass reflection
    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.07f), 0.0f, glass.getY(), Colours::white.withAlpha (0.0f), 0.0f, glass.getCentreY(), false));
    g.fillRoundedRectangle (glass.withHeight (glass.getHeight() * 0.5f), 2.0f);
}

void LogoButton::paintButton (Graphics& g, bool over, bool down)
{
    // the app menu key (FL's top-left menu). Branding lives once, in the title bar.
    auto r = getLocalBounds().toFloat().reduced (1.5f, 4.0f);
    const float hov = Animator::get().value (*this, "anHov", over ? 1.0f : 0.0f, 0.2f);
    g.setColour (Colours::black.withAlpha (0.92f));
    g.fillRoundedRectangle (r, 2.5f);
    auto face = r.reduced (1.0f);
    auto top = Theme::tone (Colour (0xff474c54)).brighter (0.1f * hov), bot = Theme::tone (Colour (0xff23262b));
    if (down) std::swap (top, bot);
    g.setGradientFill (ColourGradient (top, 0.0f, face.getY(), bot, 0.0f, face.getBottom(), false));
    g.fillRoundedRectangle (face, 2.0f);
    g.setColour (Colours::white.withAlpha (down ? 0.04f : 0.16f));
    g.drawHorizontalLine ((int) face.getY(), face.getX() + 2.0f, face.getRight() - 2.0f);
    // three lit bars
    auto gl = face.withSizeKeepingCentre (14.0f, 11.0f).translated (0.0f, down ? 1.0f : 0.0f);
    for (int i = 0; i < 3; ++i)
    {
        auto bar = Rectangle<float> (gl.getX(), gl.getY() + i * 4.5f, gl.getWidth(), 2.0f);
        g.setColour (Theme::accent.withAlpha (0.25f + 0.25f * hov)); g.fillRect (bar.expanded (0.0f, 1.0f));
        g.setColour (Theme::accent.brighter (0.3f)); g.fillRect (bar);
    }
}
void LcdDisplay::mouseDown (const MouseEvent& e) { lastY = e.y; dragged = false; }

void LcdDisplay::mouseDrag (const MouseEvent& e)
{
    const int dy = lastY - e.y;
    if (std::abs (dy) >= 3 && onDrag)
    {
        onDrag ((double) (dy / 3) * (e.mods.isShiftDown() ? 0.1 : 1.0));
        lastY = e.y - dy % 3;
        dragged = true;
        refresh();
    }
}

void LcdDisplay::mouseUp (const MouseEvent&) { if (! dragged && onClick) onClick(); }

//==============================================================================
ToolbarComp::ToolbarComp (Engine& e) : engine (e)
{
    menuBtn.setTooltip ("# MENU\nImport FL project, audio devices, Sound settings, intro / animation options, About.");
    menuBtn.onClick = [this] { if (onMenu) onMenu(); };
    addAndMakeVisible (menuBtn);

    play.setButtonText (String::fromUTF8 ("\xe2\x96\xb6"));
    stop.setButtonText (String::fromUTF8 ("\xe2\x96\xa0"));
    rec.setButtonText (String::fromUTF8 ("\xe2\x97\x8f"));
    play.setTooltip ("Play / pause the playlist (Space)");
    stop.setTooltip ("Stop - back to where play started; press again for the start (Space)");
    rec.setTooltip ("Record: arm, then PLAY - records your mic (with FX) into the playlist");
    play.setColour (TextButton::buttonOnColourId, Theme::good);
    rec.setColour (TextButton::buttonOnColourId, Theme::danger);
    rec.setClickingTogglesState (true);
    play.onClick = [this] { if (onPlay) onPlay(); };
    stop.onClick = [this] { if (onStop) onStop(); };
    rec.onClick = [this] { if (onRecArm) onRecArm (rec.getToggleState()); };
    rec.addMouseListener (this, false);   // right-click: choose what REC records
    metro.addMouseListener (this, false); // right-click: metronome options
    for (auto* b : { &play, &stop, &rec }) addAndMakeVisible (b);
    // FL-style transport group: three keys sharing their borders
    play.setConnectedEdges (Button::ConnectedOnRight);
    stop.setConnectedEdges (Button::ConnectedOnLeft | Button::ConnectedOnRight);
    rec.setConnectedEdges (Button::ConnectedOnLeft);
    pat.setConnectedEdges (Button::ConnectedOnRight);
    song.setConnectedEdges (Button::ConnectedOnLeft);

    for (auto* b : { &pat, &song })
    {
        b->setColour (TextButton::buttonOnColourId, Theme::accent2);
        b->getProperties().set ("pill", true);
        addAndMakeVisible (b);
    }
    pat.setTooltip ("Pattern mode: loop the loop region (or the first 4 bars)");
    song.setTooltip ("Song mode: play the whole arrangement");
    song.setToggleState (true, dontSendNotification);
    pat.onClick  = [this] { pat.setToggleState (true, dontSendNotification); song.setToggleState (false, dontSendNotification); if (onPatternMode) onPatternMode (true); };
    song.onClick = [this] { song.setToggleState (true, dontSendNotification); pat.setToggleState (false, dontSendNotification); if (onPatternMode) onPatternMode (false); };

    bpm.caption = "TEMPO";
    bpm.text = [this] { return String (engine.arrangement.bpm, 3); };
    bpm.onDrag = [this] (double d) { if (onBpmChanged) onBpmChanged (jlimit (20.0, 400.0, engine.arrangement.bpm + d)); };
    bpm.onDoubleClick = [this]
    {
        auto* aw = new AlertWindow ("Tempo", "BPM", MessageBoxIconType::NoIcon);
        aw->addTextEditor ("bpm", String (engine.arrangement.bpm, 3));
        aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create ([this, aw] (int r)
        {
            if (r == 1 && onBpmChanged) onBpmChanged (jlimit (20.0, 400.0, aw->getTextEditorContents ("bpm").getDoubleValue()));
        }), true);
    };
    bpm.setTooltip ("Tempo: drag up/down (Shift = fine), double-click to type");
    time.caption = "SONG POS";
    time.colour = Theme::accent;
    time.text = [this]
    {
        if (engine.recorder.isRecording())
        {
            const int s = (int) engine.recorder.seconds();
            return String (s / 60) + ":" + String (s % 60).paddedLeft ('0', 2);
        }
        const double beats = engine.playlist.positionBeats();
        if (showBars)
        {
            const int bar = (int) (beats / 4.0) + 1, beat = (int) std::fmod (beats, 4.0) + 1;
            const int tick = (int) ((beats - std::floor (beats)) * 96.0);
            return String (bar) + ":" + String (beat).paddedLeft ('0', 2) + ":" + String (tick).paddedLeft ('0', 2);
        }
        const double sec = beats * engine.arrangement.secondsPerBeat();
        return String ((int) sec / 60) + ":" + String ((int) sec % 60).paddedLeft ('0', 2) + ":" + String ((int) (std::fmod (sec, 1.0) * 100.0)).paddedLeft ('0', 2);
    };
    time.onClick = [this] { showBars = ! showBars; time.refresh(); };
    time.setTooltip ("Song position - click to switch bars:beats / minutes:seconds");
    addAndMakeVisible (bpm); addAndMakeVisible (time);

    tap.setTooltip ("Tap tempo: click it on the beat a few times");
    tap.getProperties().set ("pill", true);
    tap.onClick = [this]
    {
        const double now = Time::getMillisecondCounterHiRes();
        if (! taps.isEmpty() && now - taps.getLast() > 2000.0) taps.clear();
        taps.add (now);
        while (taps.size() > 6) taps.remove (0);
        if (taps.size() >= 2 && onBpmChanged)
            onBpmChanged (jlimit (20.0, 400.0, std::round (60000.0 / ((taps.getLast() - taps.getFirst()) / (taps.size() - 1)) * 10.0) / 10.0));
    };
    metro.setTooltip ("Metronome while the playlist plays - only you hear it (A1). Right-click for sound, volume, accent and count-in.");
    metro.setClickingTogglesState (true);
    metro.setColour (TextButton::buttonOnColourId, Theme::accent2);
    metro.onClick = [this] { if (onMetronome) onMetronome (metro.getToggleState()); };
    addAndMakeVisible (tap); addAndMakeVisible (metro);

    hint.setFont (fl (12.0f));
    hint.setColour (Label::textColourId, Theme::dim);
    hint.setColour (Label::backgroundColourId, Colours::transparentBlack);
    hint.setMinimumHorizontalScale (0.6f);
    addAndMakeVisible (hint);

    const char* modeNames[] = { "MIX", "BOARD", "ARRANGE", "FX" };
    const char* modeTips[] = { "# MIX  (F9)\nThe full mixer with the FX inserts below it.",
                               "# BOARD  (F6)\nYour sounds as pads or channel rows, with the Play Area drawer.",
                               "# ARRANGE  (F5)\nThe playlist with the channel rack docked beside it.",
                               "# FX  (F8)\nThe mic and sounds insert chains, full size." };
    for (int i = 0; i < NumModes; ++i)
    {
        views[i].setButtonText (modeNames[i]);
        views[i].setTooltip (modeTips[i]);
        views[i].getProperties().set ("tab", true);
        views[i].setColour (TextButton::buttonOnColourId, Theme::accent);
        views[i].onClick = [this, i] { if (onView) onView (i); };
        addAndMakeVisible (views[i]);
    }
    const char* panelNames[] = { "BROWSER", "PLAY AREA" };
    const char* panelTips[] = { "# BROWSER  (Alt+F8)\nYour sounds, recordings and folders, in every mode.",
                                "# PLAY AREA  (F7)\nThe sampler drawer under BOARD and ARRANGE." };
    for (int i = 0; i < 2; ++i)
    {
        panels[i].setButtonText (panelNames[i]);
        panels[i].setTooltip (panelTips[i]);
        panels[i].setColour (TextButton::buttonOnColourId, Theme::accent.withSaturation (0.35f).darker (0.1f));
        panels[i].onClick = [this, i] { if (onPanelToggle) onPanelToggle (i); };
        addAndMakeVisible (panels[i]);
    }
}

void ToolbarComp::setModeState (int mode, bool browser, bool drawer)
{
    for (int i = 0; i < NumModes; ++i) views[i].setToggleState (i == mode, dontSendNotification);
    panels[PanelBrowser].setToggleState (browser, dontSendNotification);
    panels[PanelDrawer].setToggleState (drawer, dontSendNotification);
    panels[PanelDrawer].setEnabled (mode == ModeBoard || mode == ModeArrange);
}
void ToolbarComp::setHint (const String& s)
{
    if (hint.getText() != s) hint.setText (s, dontSendNotification);
}

String ToolbarComp::getTooltip()
{
    // the readout explains the dropout count per device; elsewhere the toolbar has no tooltip of its own
    if (cpuArea.contains (getMouseXYRelative())) return cpuTip;
    if (midiArea.contains (getMouseXYRelative()))
    {
        auto& m = engine.midi;
        String t = "# MIDI & REMOTE\n";
        t << "@" << (m.enabledDevices().isEmpty() ? "d" : "g") << "|MIDI inputs on|" << String (m.enabledDevices().size()) << "\n";
        t << "@d|Bindings|" << String ((int) m.all().size()) << "\n";
        if (m.lastMessageText.isNotEmpty()) t << "@d|Last message|" << m.lastMessageText << "\n";
        t << "@" << (engine.remote.isRunning() ? "g" : "d") << "|Stream Deck / remote|" << engine.remote.status() << "\n";
        t << "~Menu > MIDI & remote control. Right-click a fader, key or pad > Learn MIDI.";
        return t;
    }
    return {};
}

void ToolbarComp::mouseDown (const MouseEvent& e)
{
    if (e.eventComponent == &rec && e.mods.isPopupMenu() && onRecMenu) onRecMenu();
    if (e.eventComponent == &metro && e.mods.isPopupMenu() && onMetroMenu) onMetroMenu();
}

void ToolbarComp::tick()
{
    // REC: blinks while armed, solid red and a running clock in SONG POS while a take is being written
    const bool recording = engine.recorder.isRecording();
    const bool armed = rec.getToggleState();
    const bool blinkOn = recording || ((Time::getMillisecondCounter() / 420) % 2 == 0);
    const auto recCol = armed && blinkOn ? Theme::danger : Theme::danger.darker (0.9f);
    if (rec.findColour (TextButton::buttonOnColourId) != recCol) rec.setColour (TextButton::buttonOnColourId, recCol);
    // METRO blinks in time: a short flash on every click, brighter on the downbeat
    if (const int c = engine.metro.clicks.load(); c != metroClicksSeen)
    {
        metroClicksSeen = c;
        metroFlashUntil = Time::getMillisecondCounter() + 110;
        metroFlashAccent = engine.metro.lastWasAccent.load();
    }
    const bool flashing = Time::getMillisecondCounter() < metroFlashUntil;
    const auto metroCol = flashing ? (metroFlashAccent ? Theme::accent2.brighter (0.6f) : Theme::accent2.brighter (0.15f)) : Theme::accent2.darker (0.35f);
    if (metro.findColour (TextButton::buttonOnColourId) != metroCol) metro.setColour (TextButton::buttonOnColourId, metroCol);
    const String cap = recording ? "REC" : "SONG POS";
    if (time.caption != cap) { time.caption = cap; time.colour = recording ? Theme::danger : Theme::accent; time.repaint(); }
    play.setToggleState (engine.playlist.isPlaying(), dontSendNotification);
    bpm.refresh();
    time.refresh();
    {   // MIDI LED: amber flash on every message, red blink while learning, faint teal when an input is on
        const bool learning = engine.midi.isLearning();
        const int key = (int) (engine.midi.activity() * 8.0f) + (learning ? 100 + (int) ((Time::getMillisecondCounter() / 300) % 2) * 50 : 0) + (engine.midi.enabledDevices().isEmpty() ? 0 : 1000);
        if (key != midiKey) { midiKey = key; repaint (midiArea); }
    }
    const float c = engine.cpu();
    if (std::abs (c - cpuShown) > 0.005f) { cpuShown = c; repaint (cpuArea); }
    if (ramTick-- <= 0)   // the frame timer runs ~30 Hz and stops while minimised, so this pauses too
    {
        ramTick = 15;
        const int mb = (int) (processPrivateBytes() / (1024 * 1024));
        if (mb != ramMb) { ramMb = mb; repaint (cpuArea); }
        const int x = engine.glitchCount();
        if (x != xruns) { xruns = x; repaint (cpuArea); }
        cpuTip = "# PERFORMANCE\n@" + String::charToString (cpuShown < 0.5f ? 'g' : cpuShown < 0.8f ? 'a' : 'r') + "|Audio CPU|" + String (roundToInt (cpuShown * 100.0f)) + " %\n@d|Memory (VoxDeck)|" + String (ramMb) + " MB\n@" + String::charToString (xruns == 0 ? 'g' : xruns <= 5 ? 'a' : 'r') + "|Dropouts|" + String (xruns) + "\n~Click DROPOUTS in HARDWARE OUT for the per-source table.";
    }
}

void ToolbarComp::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    // brushed graphite bar with rack screws at the ends
    Style::brushed (g, r, Colour (0xff3b3f46));
    g.setColour (Colours::white.withAlpha (0.12f));
    g.drawHorizontalLine (0, 0.0f, r.getRight());
    g.setColour (Colours::black);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, r.getRight());
    g.setColour (Colours::black.withAlpha (0.5f));
    g.drawHorizontalLine (getHeight() - 2, 0.0f, r.getRight());
    Style::screw (g, { 7.0f, r.getCentreY() }, 3.0f, 0.5f);
    Style::screw (g, { r.getRight() - 7.0f, r.getCentreY() }, 3.0f, 1.6f);

    // MIDI activity LED
    if (! midiArea.isEmpty())
    {
        auto mr = midiArea.toFloat();
        Style::well (g, mr, 4.0f);
        const bool learning = engine.midi.isLearning(), armed = ! engine.midi.enabledDevices().isEmpty();
        const float act = engine.midi.activity();
        const bool blink = (Time::getMillisecondCounter() / 300) % 2 == 0;
        const Colour col = learning ? Theme::danger : Theme::accent2;
        const float lvl = learning ? (blink ? 1.0f : 0.25f) : act > 0.0f ? 0.45f + 0.55f * act : 0.0f;
        const auto ledBox = Rectangle<float> (mr.getX() + 8.0f, mr.getCentreY() - 4.5f, 9.0f, 9.0f);
        if (lvl > 0.0f) Style::led (g, ledBox, col, lvl);
        else Style::led (g, ledBox, armed ? Theme::accent : Theme::dim, armed ? 0.3f : 0.0f);
        g.setColour (learning ? Theme::danger : Theme::dim);
        g.setFont (fl (9.5f, true));
        g.drawText (learning ? "LEARN" : "MIDI", mr.withTrimmedLeft (21.0f).toNearestInt(), Justification::centredLeft);
    }

    // CPU meter: a small LED bar
    auto cr = cpuArea.toFloat();
    if (! cr.isEmpty())
    {
        Style::well (g, cr, 4.0f);
        auto in = cr.reduced (3.0f, 4.0f).withTrimmedTop (9.0f);
        const int segs = 10;
        const float w = (in.getWidth() - (segs - 1) * 1.5f) / segs;
        const int lit = (int) std::ceil (jlimit (0.0f, 1.0f, cpuShown) * segs);
        for (int i = 0; i < segs; ++i)
        {
            const auto col = i < 6 ? Theme::good : (i < 8 ? Theme::accent2 : Theme::danger);
            g.setColour (i < lit ? col : col.withAlpha (0.1f));
            g.fillRect (in.getX() + i * (w + 1.5f), in.getY(), w, in.getHeight());
        }
        g.setColour (Theme::dim);
        g.setFont (fl (9.0f, true));
        g.drawText ("CPU " + String (roundToInt (cpuShown * 100.0f)) + "%", cr.reduced (5.0f, 2.0f).toNearestInt(), Justification::topLeft);
        g.setColour (Theme::accent.withAlpha (0.85f));
        g.drawText ("RAM " + String (ramMb) + " MB", cr.reduced (5.0f, 2.0f).toNearestInt(), Justification::topRight);
        g.setColour (xruns > 0 ? Theme::danger : Theme::dim);
        g.drawText ("XRUN " + String (xruns), cr.reduced (5.0f, 2.0f).toNearestInt(), Justification::bottomRight);
    }
}

void ToolbarComp::resized()
{
    auto r = getLocalBounds().reduced (16, 5);
    const bool narrow = getWidth() < 1300;
    menuBtn.setBounds (r.removeFromLeft (40)); r.removeFromLeft (8);
    play.setBounds (r.removeFromLeft (38));
    stop.setBounds (r.removeFromLeft (38));
    rec.setBounds (r.removeFromLeft (38)); r.removeFromLeft (8);
    pat.setBounds (r.removeFromLeft (44)); song.setBounds (r.removeFromLeft (50)); r.removeFromLeft (8);
    bpm.setBounds (r.removeFromLeft (98)); r.removeFromLeft (2);
    tap.setBounds (r.removeFromLeft (40).reduced (0, 4)); r.removeFromLeft (4);
    time.setBounds (r.removeFromLeft (104)); r.removeFromLeft (4);
    metro.setBounds (r.removeFromLeft (narrow ? 52 : 60).reduced (0, 4)); r.removeFromLeft (6);
    midiArea = r.removeFromLeft (narrow ? 52 : 58); r.removeFromLeft (4);
    cpuArea = r.removeFromLeft (narrow ? 100 : 118); r.removeFromLeft (8);

    // window buttons on the right, hint bar takes what's left
    // right: the sidebar / drawer toggles, then the mode switcher (one coherent group of tabs)
    const int vw = narrow ? 70 : 86, pw = narrow ? 74 : 88;
    for (int i = 1; i >= 0; --i) { panels[i].setBounds (r.removeFromRight (pw)); r.removeFromRight (2); }
    panels[PanelDrawer].setButtonText (narrow ? "PLAY" : "PLAY AREA");
    r.removeFromRight (10);
    for (int i = NumModes - 1; i >= 0; --i) { views[i].setBounds (r.removeFromRight (vw)); r.removeFromRight (1); }
    r.removeFromRight (8);
    hint.setBounds (r);
}

//==============================================================================
// Browser tree items
namespace
{
    const char* kAudioPattern = "*.wav;*.mp3;*.ogg;*.flac;*.aif;*.aiff;*.m4a;*.wma";
    bool isAudio (const File& f) { return f.hasFileExtension ("wav;mp3;ogg;flac;aif;aiff;m4a;wma"); }

    // per-row animation state, read from the browser: children of a just-opened folder fade + slide in (staggered),
    // the row under the mouse fades its highlight in, and the file being previewed shows a pulsing LED + level bar
    struct RowAnim { float alpha = 1.0f, slide = 0.0f, hover = 0.0f; bool previewing = false; float level = 0.0f; };
    RowAnim animFor (TreeViewItem* it, const File& file)
    {
        RowAnim a;
        auto* b = BrowserComp::current;
        if (b == nullptr || it == nullptr || ! Animator::get().enabled) return a;
        const double now = Time::getMillisecondCounterHiRes();
        if (b->revealing != nullptr && it->getParentItem() == b->revealing)
        {
            const double t = (now - b->revealStart - it->getIndexInParent() * 14.0) / 150.0;
            const float e = (float) jlimit (0.0, 1.0, t);
            const float eased = 1.0f - (1.0f - e) * (1.0f - e) * (1.0f - e);
            a.alpha = eased;
            a.slide = (1.0f - eased) * 10.0f;
        }
        if (b->hovered == it) a.hover = (float) jlimit (0.0, 1.0, (now - b->hoverStart) / 120.0);
        if (file != File() && file == b->previewFile) { a.previewing = true; a.level = b->previewLevel; }
        return a;
    }

    void paintRow (Graphics& g, int w, int h, const String& text, bool folder, bool open, bool selected, Colour tint = Colours::transparentBlack, const String& badge = {},
                   const RowAnim& anim = {})
    {
        Graphics::ScopedSaveState ss (g);
        if (anim.alpha < 0.999f) g.setOpacity (anim.alpha);
        if (anim.slide > 0.01f) g.addTransform (AffineTransform::translation (anim.slide, 0.0f));
        if (anim.hover > 0.0f && ! selected) { g.setColour (Colours::white.withAlpha (0.05f * anim.hover)); g.fillRoundedRectangle (1.0f, 1.0f, (float) w - 2.0f, (float) h - 2.0f, 3.0f); }
        if (anim.previewing)
        {
            // pulsing LED + a small live level bar on the row being previewed
            const float pulse = 0.55f + 0.45f * std::sin ((float) Time::getMillisecondCounter() * 0.012f);
            Style::led (g, Rectangle<float> ((float) w - 13.0f, h * 0.5f - 3.5f, 7.0f, 7.0f), Theme::accent, pulse);
            auto bar = Rectangle<float> ((float) w - 44.0f, h * 0.5f - 2.0f, 26.0f, 4.0f);
            g.setColour (Colours::black.withAlpha (0.6f)); g.fillRect (bar);
            const float fr = jlimit (0.0f, 1.0f, (Decibels::gainToDecibels (anim.level, -48.0f) + 48.0f) / 48.0f);
            g.setColour (Theme::accent); g.fillRect (bar.withWidth (bar.getWidth() * fr));
            w -= 48;
        }
        if (selected) { g.setColour (Theme::accent.withAlpha (0.16f)); g.fillRoundedRectangle (1.0f, 1.0f, (float) w - 2.0f, (float) h - 2.0f, 4.0f); }
        auto icon = Rectangle<float> (4.0f, (h - 12) * 0.5f, 14.0f, 12.0f);
        if (folder)
        {
            g.setColour (open ? Theme::accent2 : Theme::accent2.withAlpha (0.75f));
            g.fillRoundedRectangle (icon.withTrimmedTop (2.0f), 2.0f);
            g.fillRoundedRectangle (icon.withWidth (6.0f).withHeight (4.0f), 1.0f);
        }
        else
        {
            g.setColour (tint.isTransparent() ? Theme::accent.withAlpha (0.8f) : tint);
            for (int i = 0; i < 4; ++i)
            {
                const float bh = 3.0f + (float) ((i * 5 + 3) % 8);
                g.fillRect (icon.getX() + 2.0f + i * 3.0f, icon.getCentreY() - bh * 0.5f, 2.0f, bh);
            }
        }
        int textRight = w - 2;
        if (badge.isNotEmpty())
        {
            // small backlit tag: MIC / APPS / PAD / SOUNDS / B1 / SONG
            g.setFont (fl (8.5f, true));
            const int bw = (int) GlyphArrangement::getStringWidth (g.getCurrentFont(), badge) + 8;
            auto b = Rectangle<float> ((float) (w - bw - 4), (h - 13) * 0.5f, (float) bw, 13.0f);
            const auto col = badge == "CLIP" ? Theme::danger.brighter (0.1f) : badge == "PAD" ? Theme::accent2 : badge == "MIC" ? Theme::accent : badge == "APPS" ? Colour (0xff9b7be0) : Theme::good;
            g.setColour (Colours::black.withAlpha (0.7f)); g.fillRoundedRectangle (b, 2.0f);
            g.setColour (col.withAlpha (0.18f)); g.fillRoundedRectangle (b.reduced (1.0f), 1.5f);
            g.setColour (col); g.drawText (badge, b, Justification::centred);
            textRight = (int) b.getX() - 4;
        }
        g.setColour (folder ? Theme::text : Theme::text.withAlpha (0.85f));
        g.setFont (fl (12.5f, folder));
        g.drawText (text, 24, 0, textRight - 24, h, Justification::centredLeft, true);
    }

    struct FileItem : public TreeViewItem
    {
        FileItem (Engine& e, const File& f, std::function<void (const File&)> add) : engine (e), file (f), onAdd (std::move (add)) {}
        bool mightContainSubItems() override { return false; }
        int getItemHeight() const override { return 22; }
        void paintItem (Graphics& g, int w, int h) override { paintRow (g, w, h, file.getFileNameWithoutExtension(), false, false, isSelected(), Colours::transparentBlack, badge, animFor (this, file)); }
        void itemClicked (const MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu()) { engine.soundboard.togglePreview (file); return; }   // a second click stops it
            if (file == File()) return;
            const bool playing = engine.soundboard.previewing() == file;
            PopupMenu m;
            m.addItem (1, playing ? "Stop preview" : "Preview (only you hear it)");
            m.addItem (5, "Crop...");             // CropUi.cpp
            m.addItem (2, "Add to the Channel Rack", onAdd != nullptr);
            m.addItem (4, "Separate stems...");   // StemsUi.cpp
            m.addSeparator();
            m.addItem (3, "Show in Explorer");
            m.showMenuAsync ({}, [this] (int r)
            {
                if (r == 1) engine.soundboard.togglePreview (file);
                else if (r == 2 && onAdd) onAdd (file);
                else if (r == 3) file.revealToUser();
                else if (r == 4 && getOwnerView() != nullptr) StemsUi::separateFile (*getOwnerView(), engine, file);
                else if (r == 5 && getOwnerView() != nullptr) CropUi::open (*getOwnerView(), engine, file);
            });
        }
        String badge;
        void itemDoubleClicked (const MouseEvent&) override { if (onAdd) onAdd (file); }
        var getDragSourceDescription() override { return "file:" + file.getFullPathName(); }
        String getTooltip() override { return file.getFullPathName() + "\nClick: preview (only you hear it). Click again or Space: stop\nDrag: onto the playlist / rack, or out to Discord / Explorer\nDouble-click: add to the rack   Right-click: crop, stems..."; }
        Engine& engine; File file; std::function<void (const File&)> onAdd;
    };

    // takes in Recordings get a tag from their name
    String badgeFor (const File& f)
    {
        const auto n = f.getFileName();
        if (n.startsWith ("Clip ")) return "CLIP";   // CLIP THAT
        if (n.contains ("(pad)") || n.contains ("(lab)")) return "PAD";
        if (n.contains ("(edit)")) return "EDIT";
        if (n.startsWith ("Play Area")) return "PLAY";
        if (n.startsWith ("Mic+Sounds")) return "MIX";
        if (n.startsWith ("Mic")) return "MIC";
        if (n.startsWith ("Apps") || n.startsWith ("Desktop")) return "APPS";
        if (n.startsWith ("Sounds")) return "SOUNDS";
        if (n.startsWith ("B1")) return "B1";
        if (n.startsWith ("Rec ")) return "SONG";
        return {};
    }

    struct FolderItem : public TreeViewItem
    {
        FolderItem (Engine& e, const File& d, const String& label, std::function<void (const File&)> add) : engine (e), dir (d), name (label), onAdd (std::move (add)) {}
        bool mightContainSubItems() override { return true; }
        int getItemHeight() const override { return 23; }
        void paintItem (Graphics& g, int w, int h) override { paintRow (g, w, h, name, true, isOpen(), isSelected(), Colours::transparentBlack, {}, animFor (this, {})); }
        String getUniqueName() const override { return dir.getFullPathName(); }
        void itemClicked (const MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu()) return;
            PopupMenu m;
            m.addItem (1, "Show in Explorer");
            m.addItem (2, "Refresh");
            m.showMenuAsync ({}, [this] (int r)
            {
                if (r == 1) { dir.createDirectory(); dir.startAsProcess(); }
                else if (r == 2) refresh (true);
            });
        }
        void itemOpennessChanged (bool open) override
        {
            if (open && BrowserComp::current != nullptr) { BrowserComp::current->revealing = this; BrowserComp::current->revealStart = Time::getMillisecondCounterHiRes(); }
            if (! open || populated) return;
            populated = true;
            Array<File> dirs, files;
            std::vector<File> sources { dir };
            for (auto& x : extraDirs) sources.push_back (x);
            for (auto& src : sources)
                for (const auto& entry : RangedDirectoryIterator (src, false, "*", File::findFilesAndDirectories | File::ignoreHiddenFiles))
                {
                    auto f = entry.getFile();
                    if (f.isDirectory()) { if (src == dir) dirs.add (f); }
                    else if (isAudio (f)) files.add (f);
                    if (dirs.size() + files.size() > 3000) break;
                }
            auto byName = [] (const File& a, const File& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; };
            auto newest = [] (const File& a, const File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); };
            std::sort (dirs.begin(), dirs.end(), byName);
            if (newestFirst) std::sort (files.begin(), files.end(), newest); else std::sort (files.begin(), files.end(), byName);
            for (auto& d : dirs) addSubItem (new FolderItem (engine, d, d.getFileName(), onAdd));
            for (auto& f : files)
            {
                auto* it = new FileItem (engine, f, onAdd);
                if (badges) it->badge = badgeFor (f);
                addSubItem (it);
            }
            if (dirs.isEmpty() && files.isEmpty()) addSubItem (new FileItem (engine, File(), {}));   // keeps the arrow honest
            signature = computeSignature();
        }
        // cheap fingerprint of the folder(s): count + newest modification time
        String computeSignature() const
        {
            int count = 0; int64 newestMs = 0;
            std::vector<File> sources { dir };
            for (auto& x : extraDirs) sources.push_back (x);
            for (auto& src : sources)
                for (const auto& entry : RangedDirectoryIterator (src, false, "*", File::findFilesAndDirectories | File::ignoreHiddenFiles))
                {
                    ++count;
                    newestMs = jmax (newestMs, entry.getModificationTime().toMilliseconds());
                    if (count > 3000) break;
                }
            return String (count) + ":" + String (newestMs);
        }
        void refresh (bool force)
        {
            if (! isOpen()) { populated = false; return; }
            if (! force && computeSignature() == signature) return;
            clearSubItems();
            populated = false;
            itemOpennessChanged (true);
        }
        Engine& engine; File dir; String name; std::function<void (const File&)> onAdd; bool populated = false;
        std::vector<File> extraDirs;          // Recordings also lists the older Play Area saves (Documents\VoxDeck\Lab)
        bool newestFirst = false, badges = false;
        String signature;
    };
    struct PadItem : public TreeViewItem
    {
        PadItem (Engine& e, int u) : engine (e), uid (u) {}
        bool mightContainSubItems() override { return false; }
        int getItemHeight() const override { return 22; }
        void paintItem (Graphics& g, int w, int h) override
        {
            if (auto* p = engine.soundboard.find (uid)) paintRow (g, w, h, p->name, false, false, isSelected(), p->colour.brighter (0.4f));
        }
        void itemClicked (const MouseEvent& e) override { if (auto* p = engine.soundboard.find (uid)) if (! e.mods.isPopupMenu()) engine.soundboard.togglePreview (p->file); }
        void itemDoubleClicked (const MouseEvent&) override { engine.soundboard.trigger (uid); }
        var getDragSourceDescription() override { return "pad:" + String (uid); }
        String getTooltip() override { auto* p = engine.soundboard.find (uid); return p ? p->file.getFullPathName() + "\nClick: preview   Double-click: play it out   Drag: onto the playlist" : String(); }
        Engine& engine; int uid;
    };

    struct ProjectItem : public TreeViewItem
    {
        explicit ProjectItem (Engine& e) : engine (e) {}
        bool mightContainSubItems() override { return true; }
        int getItemHeight() const override { return 23; }
        void paintItem (Graphics& g, int w, int h) override { paintRow (g, w, h, "Current project  (" + String ((int) engine.soundboard.pads.size()) + ")", true, isOpen(), isSelected()); }
        String getUniqueName() const override { return "project"; }
        void itemOpennessChanged (bool open) override { if (open) rebuild(); }
        void rebuild()
        {
            clearSubItems();
            if (! isOpen()) return;
            for (auto& p : engine.soundboard.pads) addSubItem (new PadItem (engine, p.uid));
        }
        Engine& engine;
    };
}

class BrowserComp::Root : public TreeViewItem
{
public:
    Root (Engine& e, std::function<void (const File&)> add) : engine (e)
    {
        auto home = File::getSpecialLocation (File::userHomeDirectory);
        auto docs = File::getSpecialLocation (File::userDocumentsDirectory);
        project = new ProjectItem (engine);
        addSubItem (project);
        // every take and Play Area save, newest first (older pad saves still live in Documents\VoxDeck\Lab)
        recordings = new FolderItem (engine, docs.getChildFile ("VoxDeck\\Recordings"), "Recordings", add);
        recordings->extraDirs.push_back (docs.getChildFile ("VoxDeck\\Lab"));
        recordings->newestFirst = recordings->badges = true;
        addSubItem (recordings);
        addSubItem (new FolderItem (engine, home.getChildFile ("Downloads"), "Downloads", add));
        addSubItem (new FolderItem (engine, home.getChildFile ("Desktop"), "Desktop", add));
        addSubItem (new FolderItem (engine, home.getChildFile ("Music"), "Music", add));
        addSubItem (new FolderItem (engine, docs, "Documents", add));
        File packs ("C:\\Program Files\\Image-Line\\FL Studio 21\\Data\\Patches\\Packs");
        if (packs.isDirectory()) addSubItem (new FolderItem (engine, packs, "FL Studio packs", add));
    }
    bool mightContainSubItems() override { return true; }
    void paintItem (Graphics&, int, int) override {}
    Engine& engine;
    ProjectItem* project = nullptr;
    FolderItem* recordings = nullptr;
};

class BrowserComp::ResultsModel : public ListBoxModel
{
public:
    explicit ResultsModel (BrowserComp& b) : owner (b) {}
    int getNumRows() override { return (int) hits.size(); }
    void paintListBoxItem (int row, Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) hits.size()) return;
        paintRow (g, w, h, hits[(size_t) row].getFileNameWithoutExtension(), false, false, selected);
    }
    void listBoxItemClicked (int row, const MouseEvent&) override { if (row >= 0 && row < (int) hits.size()) owner.engine.soundboard.togglePreview (hits[(size_t) row]); }
    void listBoxItemDoubleClicked (int row, const MouseEvent&) override { if (row >= 0 && row < (int) hits.size() && owner.onAddToRack) owner.onAddToRack (hits[(size_t) row]); }
    var getDragSourceDescription (const SparseSet<int>& rows) override
    {
        return rows.size() > 0 && rows[0] < (int) hits.size() ? var ("file:" + hits[(size_t) rows[0]].getFullPathName()) : var();
    }
    String getTooltipForRow (int row) override { return row < (int) hits.size() ? hits[(size_t) row].getFullPathName() : String(); }
    BrowserComp& owner;
    std::vector<File> hits;
};

namespace
{
    class Indexer : public Thread
    {
    public:
        Indexer (std::vector<File>& out, CriticalSection& l, std::atomic<bool>& done) : Thread ("VoxDeck browser index"), result (out), lock (l), ready (done) {}
        void run() override
        {
            std::vector<File> found;
            auto home = File::getSpecialLocation (File::userHomeDirectory);
            const File roots[] = { home.getChildFile ("Downloads"), home.getChildFile ("Desktop"), home.getChildFile ("Music"),
                                   File::getSpecialLocation (File::userDocumentsDirectory),
                                   File ("C:\\Program Files\\Image-Line\\FL Studio 21\\Data\\Patches\\Packs") };
            for (auto& r : roots)
            {
                if (! r.isDirectory()) continue;
                for (const auto& e : RangedDirectoryIterator (r, true, kAudioPattern, File::findFiles | File::ignoreHiddenFiles))
                {
                    if (threadShouldExit()) return;
                    found.push_back (e.getFile());
                    if (found.size() > 40000) break;
                }
            }
            const ScopedLock sl (lock);
            result.swap (found);
            ready = true;
        }
        std::vector<File>& result; CriticalSection& lock; std::atomic<bool>& ready;
    };
}

BrowserComp::BrowserComp (Engine& e) : engine (e)
{
    search.setTextToShowWhenEmpty ("Search files...", Theme::dim);
    search.setFont (fl (13.0f));
    search.onTextChange = [this]
    {
        const auto q = search.getText().trim();
        results.setVisible (q.isNotEmpty());
        tree.setVisible (q.isEmpty());
        if (q.isNotEmpty()) { startIndexing(); startTimer (150); }
    };
    addAndMakeVisible (search);

    root = std::make_unique<Root> (engine, [this] (const File& f) { if (onAddToRack) onAddToRack (f); });
    tree.setRootItem (root.get());
    tree.setRootItemVisible (false);
    tree.setDefaultOpenness (false);
    tree.setIndentSize (14);
    tree.setColour (TreeView::backgroundColourId, Colours::transparentBlack);
    tree.setColour (TreeView::linesColourId, Theme::line);
    addAndMakeVisible (tree);

    resultsModel = std::make_unique<ResultsModel> (*this);
    results.setModel (resultsModel.get());
    results.setRowHeight (22);
    results.setColour (ListBox::backgroundColourId, Colours::transparentBlack);
    addChildComponent (results);

    current = this;
    struct Poll : Timer { BrowserComp& b; explicit Poll (BrowserComp& o) : b (o) {} void timerCallback() override { b.poll(); } };
    poller = std::make_unique<Poll> (*this);
    poller->startTimer (2000);
}

BrowserComp::~BrowserComp()
{
    if (current == this) current = nullptr;
    stopTimer();
    if (indexer) indexer->stopThread (3000);
    tree.setRootItem (nullptr);
}

void BrowserComp::startIndexing()
{
    if (indexer != nullptr) return;
    indexer = std::make_unique<Indexer> (index, indexLock, indexReady);
    indexer->startThread (Thread::Priority::low);
}

void BrowserComp::tick()
{
    const double now = Time::getMillisecondCounterHiRes();
    bool animating = revealing != nullptr && now - revealStart < 600.0;
    if (! animating) revealing = nullptr;
    // hover: which row is under the mouse
    TreeViewItem* h = nullptr;
    if (tree.isMouseOver (true))
    {
        auto p = tree.getMouseXYRelative();
        h = tree.getItemAt (p.y);
    }
    if (h != hovered) { hovered = h; hoverStart = now; animating = true; }
    if (hovered != nullptr && now - hoverStart < 150.0) animating = true;
    // preview indicator
    const auto pf = engine.soundboard.previewing();
    const float lvl = engine.soundboard.previewLevel();
    previewLevel = lvl > previewLevel ? lvl : previewLevel * 0.8f;
    if (pf != previewFile) { previewFile = pf; animating = true; }
    if (previewFile != File()) animating = true;
    if (animating && isShowing()) tree.repaint();
}

void BrowserComp::refreshRecordings()
{
    if (root != nullptr && root->recordings != nullptr) root->recordings->refresh (true);
}

void BrowserComp::poll()
{
    if (! isShowing() || root == nullptr) return;   // hidden or minimised: no disk scans
    std::function<void (TreeViewItem*)> walk = [&] (TreeViewItem* it)
    {
        for (int i = 0; i < it->getNumSubItems(); ++i)
        {
            auto* sub = it->getSubItem (i);
            if (auto* f = dynamic_cast<FolderItem*> (sub))
            {
                if (! f->isOpen()) continue;
                if (f->getNumSubItems() < 600) f->refresh (false);   // giant folders only refresh on demand
                walk (f);
            }
        }
    };
    walk (root.get());
}

void BrowserComp::timerCallback()
{
    stopTimer();
    const auto q = search.getText().trim();
    std::vector<File> hits;
    // pads first, then files from the background index
    for (auto& p : engine.soundboard.pads)
        if (p.name.containsIgnoreCase (q)) hits.push_back (p.file);
    {
        const ScopedLock sl (indexLock);
        for (auto& f : index)
        {
            if (hits.size() > 600) break;
            if (f.getFileName().containsIgnoreCase (q)) hits.push_back (f);
        }
    }
    resultsModel->hits.swap (hits);
    results.updateContent();
    results.repaint();
    if (! indexReady.load()) startTimer (500);   // index still building: refresh again soon
}

void BrowserComp::refreshProject()
{
    if (root && root->project) { root->project->rebuild(); root->project->repaintItem(); }
}

void BrowserComp::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (3.5f, 3.0f).withTrimmedBottom (3.0f);
    Style::surface (g, r, 12.0f);
    g.setColour (Theme::dim);
    g.setFont (fl (11.5f, true));
    g.drawText ("BROWSER", getLocalBounds().reduced (16, 10).removeFromTop (14), Justification::centredLeft);
}

void BrowserComp::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    r.removeFromTop (18);
    search.setBounds (r.removeFromTop (26));
    r.removeFromTop (6);
    tree.setBounds (r);
    results.setBounds (r);
}

//==============================================================================
static Rectangle<float> clipBand (Rectangle<float> r) { return r.withHeight (jmin (15.0f, r.getHeight() * 0.35f)); }
static Rectangle<float> clipIcon (Rectangle<float> r)
{
    if (r.getWidth() < 30.0f) return {};
    auto b = clipBand (r);
    return { b.getX() + 2.0f, b.getY() + 2.0f, b.getHeight() - 4.0f, b.getHeight() - 4.0f };
}

static const uint32 kClipPalette[] = { 0xff4f7d8c, 0xff6b5b95, 0xff88b04b, 0xffc96a3d, 0xff3f8f6f, 0xff9b5a7b,
                                       0xff5a7bb0, 0xffb59a3c, 0xffb04b4b, 0xff4bb0a6, 0xff7a7f88, 0xffd08a2e };
static const char* kClipPaletteNames[] = { "Slate", "Violet", "Moss", "Rust", "Jade", "Plum", "Steel", "Brass", "Brick", "Teal", "Graphite", "Amber" };

//==============================================================================
// Icons for the tool strip and panel keys, drawn in a unit square (FL draws its tools diagonally, so do we).
void IconKey::drawIcon (Graphics& g, int icon, Rectangle<float> area, Colour c)
{
    const float s = jmin (area.getWidth(), area.getHeight());
    auto b = area.withSizeKeepingCentre (s, s);
    auto P = [&] (float x, float y) { return Point<float> (b.getX() + x * s, b.getY() + y * s); };
    const float sw = jmax (1.2f, s * 0.095f);
    const auto diag = AffineTransform::rotation (-MathConstants<float>::pi * 0.25f, b.getCentreX(), b.getCentreY());
    g.setColour (c);
    auto fillDiag = [&] (Path p, float alpha = 1.0f) { p.applyTransform (diag); g.setColour (c.withMultipliedAlpha (alpha)); g.fillPath (p); g.setColour (c); };
    auto box = [&] (float x0, float y0, float x1, float y1) { return Rectangle<float> (P (x0, y0), P (x1, y1)); };
    switch (icon)
    {
        case Select:
        {
            Path p;
            p.startNewSubPath (P (0.28f, 0.10f)); p.lineTo (P (0.28f, 0.80f)); p.lineTo (P (0.44f, 0.64f)); p.lineTo (P (0.56f, 0.90f));
            p.lineTo (P (0.67f, 0.85f)); p.lineTo (P (0.55f, 0.60f)); p.lineTo (P (0.77f, 0.60f)); p.closeSubPath();
            g.fillPath (p);
            break;
        }
        case Pencil:
        {
            Path body; body.addRectangle (box (0.36f, 0.35f, 0.80f, 0.65f));
            fillDiag (body);
            Path tip; tip.addTriangle (P (0.36f, 0.35f), P (0.36f, 0.65f), P (0.06f, 0.50f));
            fillDiag (tip, 0.6f);
            Path lead; lead.addTriangle (P (0.16f, 0.45f), P (0.16f, 0.55f), P (0.06f, 0.50f));
            fillDiag (lead);
            Path cap; cap.addRoundedRectangle (box (0.84f, 0.35f, 0.96f, 0.65f), s * 0.04f);
            fillDiag (cap, 0.55f);
            break;
        }
        case Paint:
        {
            Path handle; handle.addRoundedRectangle (box (0.54f, 0.43f, 0.96f, 0.57f), s * 0.05f);
            fillDiag (handle, 0.7f);
            Path ferrule; ferrule.addRectangle (box (0.42f, 0.34f, 0.54f, 0.66f));
            fillDiag (ferrule, 0.5f);
            Path bristles;
            bristles.startNewSubPath (P (0.42f, 0.28f));
            bristles.cubicTo (P (0.22f, 0.24f), P (0.06f, 0.36f), P (0.02f, 0.50f));
            bristles.cubicTo (P (0.06f, 0.64f), P (0.22f, 0.76f), P (0.42f, 0.72f));
            bristles.closeSubPath();
            fillDiag (bristles);
            break;
        }
        case Slice:
        {
            Path handle; handle.addRoundedRectangle (box (0.62f, 0.44f, 0.96f, 0.66f), s * 0.06f);
            fillDiag (handle, 0.6f);
            Path blade;
            blade.startNewSubPath (P (0.62f, 0.26f));
            blade.lineTo (P (0.62f, 0.66f));
            blade.lineTo (P (0.22f, 0.66f));
            blade.quadraticTo (P (0.06f, 0.62f), P (0.02f, 0.44f));
            blade.lineTo (P (0.26f, 0.26f));
            blade.closeSubPath();
            fillDiag (blade);
            break;
        }        case Erase:
        {
            Path body; body.addRoundedRectangle (box (0.14f, 0.34f, 0.86f, 0.66f), s * 0.06f);
            fillDiag (body, 0.45f);
            Path end; end.addRoundedRectangle (box (0.14f, 0.34f, 0.42f, 0.66f), s * 0.06f);
            fillDiag (end);
            break;
        }
        case Mute:
        {
            Path spk;
            spk.startNewSubPath (P (0.12f, 0.39f)); spk.lineTo (P (0.26f, 0.39f)); spk.lineTo (P (0.46f, 0.20f));
            spk.lineTo (P (0.46f, 0.80f)); spk.lineTo (P (0.26f, 0.61f)); spk.lineTo (P (0.12f, 0.61f)); spk.closeSubPath();
            g.fillPath (spk);
            g.drawLine (Line<float> (P (0.60f, 0.36f), P (0.86f, 0.64f)), sw);
            g.drawLine (Line<float> (P (0.86f, 0.36f), P (0.60f, 0.64f)), sw);
            break;
        }
        case Slip:
        {
            Path wave;
            for (int i = 0; i <= 24; ++i)
            {
                const float t = (float) i / 24.0f;
                const auto pt = P (0.12f + t * 0.76f, 0.34f - 0.15f * std::sin (t * MathConstants<float>::twoPi * 1.5f));
                if (i == 0) wave.startNewSubPath (pt); else wave.lineTo (pt);
            }
            g.strokePath (wave, PathStrokeType (sw * 0.9f, PathStrokeType::curved, PathStrokeType::rounded));
            g.drawArrow (Line<float> (P (0.50f, 0.74f), P (0.90f, 0.74f)), sw * 0.9f, s * 0.22f, s * 0.18f);
            g.drawArrow (Line<float> (P (0.50f, 0.74f), P (0.10f, 0.74f)), sw * 0.9f, s * 0.22f, s * 0.18f);
            break;
        }
        case Zoom:
        {
            g.drawEllipse (box (0.16f, 0.16f, 0.66f, 0.66f), sw);
            g.drawLine (Line<float> (P (0.60f, 0.60f), P (0.88f, 0.88f)), sw * 1.6f);
            g.drawLine (Line<float> (P (0.30f, 0.41f), P (0.52f, 0.41f)), sw * 0.85f);
            g.drawLine (Line<float> (P (0.41f, 0.30f), P (0.41f, 0.52f)), sw * 0.85f);
            break;
        }
        case Close:
            g.drawLine (Line<float> (P (0.28f, 0.28f), P (0.72f, 0.72f)), sw * 1.1f);
            g.drawLine (Line<float> (P (0.72f, 0.28f), P (0.28f, 0.72f)), sw * 1.1f);
            break;
        case Swap:
            g.drawArrow (Line<float> (P (0.14f, 0.34f), P (0.86f, 0.34f)), sw * 0.9f, s * 0.24f, s * 0.20f);
            g.drawArrow (Line<float> (P (0.86f, 0.66f), P (0.14f, 0.66f)), sw * 0.9f, s * 0.24f, s * 0.20f);
            break;
        case SwapV:
            g.drawArrow (Line<float> (P (0.34f, 0.86f), P (0.34f, 0.14f)), sw * 0.9f, s * 0.24f, s * 0.20f);
            g.drawArrow (Line<float> (P (0.66f, 0.14f), P (0.66f, 0.86f)), sw * 0.9f, s * 0.24f, s * 0.20f);
            break;
        case StackRows:   // two panels one above the other
        case StackCols:   // two panels side by side
        {
            auto frame = box (0.14f, 0.18f, 0.86f, 0.82f);
            g.drawRect (frame, sw * 0.8f);
            auto half = icon == StackRows ? frame.withTrimmedTop (frame.getHeight() * 0.5f) : frame.withTrimmedLeft (frame.getWidth() * 0.5f);
            g.setColour (c.withMultipliedAlpha (0.6f));
            g.fillRect (half.reduced (sw * 0.8f));
            g.setColour (c);
            if (icon == StackRows) g.drawLine (Line<float> (frame.getX(), frame.getCentreY(), frame.getRight(), frame.getCentreY()), sw * 0.8f);
            else g.drawLine (Line<float> (frame.getCentreX(), frame.getY(), frame.getCentreX(), frame.getBottom()), sw * 0.8f);
            break;
        }
        case Rack:   // channel rack rows: an LED and a name bar each
            for (float y : { 0.26f, 0.50f, 0.74f })
            {
                g.fillEllipse (box (0.12f, y - 0.07f, 0.26f, y + 0.07f));
                g.fillRoundedRectangle (box (0.34f, y - 0.06f, 0.88f, y + 0.06f), s * 0.03f);
            }
            break;
        case PlaylistLanes:   // lanes with clips on them
            g.setColour (c.withMultipliedAlpha (0.45f));
            for (float y : { 0.30f, 0.50f, 0.70f }) g.drawLine (Line<float> (P (0.10f, y), P (0.90f, y)), sw * 0.5f);
            g.setColour (c);
            g.fillRoundedRectangle (box (0.12f, 0.20f, 0.52f, 0.40f), s * 0.03f);
            g.fillRoundedRectangle (box (0.40f, 0.60f, 0.88f, 0.80f), s * 0.03f);
            break;
        default: break;
    }
}

void IconKey::paintButton (Graphics& g, bool over, bool down)
{
    const bool on = getToggleState();
    getLookAndFeel().drawButtonBackground (g, *this, findColour (on ? TextButton::buttonOnColourId : TextButton::buttonColourId), over, down);
    const auto lit = findColour (TextButton::buttonOnColourId);
    const auto c = ! isEnabled() ? Theme::dim.withAlpha (0.4f)
                 : on ? lit.brighter (0.45f)
                 : Theme::text.withAlpha (over ? 1.0f : 0.72f);
    auto r = getLocalBounds().toFloat().reduced (1.5f, 2.0f);
    const float side = jmin (r.getWidth(), r.getHeight()) - 4.0f;
    if (on)   // a faint halo behind the lit icon, like a backlit legend
    {
        g.setColour (lit.withAlpha (0.18f));
        g.fillEllipse (r.withSizeKeepingCentre (side + 6.0f, side + 6.0f));
    }
    drawIcon (g, icon, r.withSizeKeepingCentre (side, side).translated (0.0f, down ? 0.5f : 0.0f), c);
}

//==============================================================================
namespace PlaylistTools
{
    juce::String name (int t)
    {
        static const char* n[] = { "Select", "Pencil", "Paint", "Slice", "Delete", "Mute", "Slip", "Zoom" };
        return isPositiveAndBelow (t, (int) NumTools) ? n[t] : "";
    }

    int keyFor (int t)
    {
        static const char k[] = { 'E', 'P', 'B', 'C', 'D', 'T', 'S', 'Z' };
        return isPositiveAndBelow (t, (int) NumTools) ? k[t] : 0;
    }

    int toolForKey (int keyCode)
    {
        if (keyCode <= 0 || keyCode > 255) return -1;
        const int up = (int) CharacterFunctions::toUpperCase ((juce_wchar) keyCode);
        for (int t = 0; t < NumTools; ++t) if (keyFor (t) == up) return t;
        return -1;
    }

    juce::String tip (int t)
    {
        switch (t)
        {
            case Select: return "Select (E): click to select, drag to move, drag an edge to trim, Shift+edge for fades, Ctrl+drag copies";
            case Pencil: return "Pencil (P): click empty grid to place a copy of the last clip you clicked, drag right to set its length. Click a clip to pick it as the brush";
            case Paint:  return "Paint (B): drag along a track to paint copies back to back. Click a clip to pick it as the brush";
            case Slice:  return "Slice (C): click a clip to cut it at the grid line, drag down to cut several tracks at once (Alt = no snap)";
            case Erase:  return "Delete (D): click a clip, or drag over clips, to delete them (Ctrl+Z brings them back)";
            case Mute:   return "Mute (T): click a clip to mute / unmute it, drag to do the same to several";
            case Slip:   return "Slip (S): drag inside a clip to slide the audio in it; the clip stays where it is (Alt = no snap)";
            case Zoom:   return "Zoom (Z): click to zoom in around that spot, right-click to zoom out";
            default:     return {};
        }
    }

    MouseCursor cursor (int t)
    {
        static MouseCursor made[NumTools];
        static bool done[NumTools] = {};
        if (! isPositiveAndBelow (t, (int) NumTools)) return MouseCursor::NormalCursor;
        if (t == Select) return MouseCursor::NormalCursor;
        if (! done[t])
        {
            const int S = 28;
            Image img (Image::ARGB, S, S, true);
            {
                Graphics g (img);
                auto r = Rectangle<float> (2.0f, 2.0f, (float) S - 4.0f, (float) S - 4.0f);
                // a dark outline under a light icon so it reads on clips and on empty lanes
                for (int dx = -1; dx <= 1; ++dx)
                    for (int dy = -1; dy <= 1; ++dy)
                        if (dx != 0 || dy != 0) IconKey::drawIcon (g, t, r.translated ((float) dx * 1.2f, (float) dy * 1.2f), Colours::black.withAlpha (0.85f));
                IconKey::drawIcon (g, t, r, Colours::white);
            }
            // hot spot: the tip for the diagonal tools, the lens for zoom, the middle for the rest
            Point<int> hs (S / 2, S / 2);
            if (t == Pencil || t == Paint || t == Slice || t == Erase) hs = { 2 + roundToInt (0.22f * (S - 4)), 2 + roundToInt (0.78f * (S - 4)) };
            else if (t == Zoom) hs = { 2 + roundToInt (0.41f * (S - 4)), 2 + roundToInt (0.41f * (S - 4)) };
            made[t] = MouseCursor (img, hs.x, hs.y);
            done[t] = true;
        }
        return made[t];
    }

    double maxLength (const Playlist::Arrangement& a, const Playlist::Clip& c)
    {
        if (c.loop || c.fileSeconds <= 0.0) return 1.0e6;
        const double srcPerBeat = a.secondsPerBeat() * c.speed();
        // reversed: growing to the right reaches back toward the file's start
        return c.reverse ? (c.offsetSec + c.lengthBeats * srcPerBeat) / srcPerBeat : (c.fileSeconds - c.offsetSec) / srcPerBeat;
    }

    bool isFree (const Playlist::Arrangement& a, int track, double from, double to, int ignoreId)
    {
        for (auto& c : a.clips)
            if (c.track == track && c.id != ignoreId && c.startBeat < to - 1.0e-6 && c.startBeat + c.lengthBeats > from + 1.0e-6)
                return false;
        return true;
    }

    int split (Playlist::Arrangement& a, int id, double beat)
    {
        auto* c = a.find (id);
        if (c == nullptr || beat <= c->startBeat + 0.01 || beat >= c->startBeat + c->lengthBeats - 0.01) return -1;
        Playlist::Clip right = *c;
        right.id = a.nextId++;
        const double l = beat - c->startBeat, L = c->lengthBeats, off = c->offsetSec;
        const double srcPerBeat = a.secondsPerBeat() * c->speed();
        if (c->reverse) { c->offsetSec = off + (L - l) * srcPerBeat; right.offsetSec = off; }   // mirrored: the left half is the file's later part
        else right.offsetSec = off + l * srcPerBeat;
        c->lengthBeats = l;
        c->fadeOutSec = 0.0;
        right.startBeat = beat;
        right.lengthBeats = L - l;
        right.fadeInSec = 0.0;
        a.clips.push_back (right);   // c is invalid from here
        return right.id;
    }

    void setLength (Playlist::Arrangement& a, int id, const Playlist::Clip& orig, double len)
    {
        auto* c = a.find (id);
        if (c == nullptr) return;
        const double srcPerBeat = a.secondsPerBeat() * orig.speed();
        c->lengthBeats = orig.loop ? jmax (0.05, len) : jlimit (0.05, jmax (0.05, maxLength (a, orig)), len);
        if (orig.reverse && ! orig.loop)   // growing a reversed clip to the right reaches further back into the file
            c->offsetSec = jmax (0.0, orig.offsetSec - (c->lengthBeats - orig.lengthBeats) * srcPerBeat);
        const double lenSec = c->lengthBeats * a.secondsPerBeat();
        c->fadeInSec = jmin (c->fadeInSec, lenSec * 0.5);
        c->fadeOutSec = jmin (c->fadeOutSec, lenSec - c->fadeInSec);
    }

    int place (Playlist::Arrangement& a, const Playlist::Clip& b, int track, double startBeat, double lengthBeats)
    {
        if (a.tracks.empty()) return -1;
        Playlist::Clip c = b;
        c.id = a.nextId++;
        c.track = jlimit (0, (int) a.tracks.size() - 1, track);
        c.startBeat = jmax (0.0, startBeat);
        c.mute = false;   // a fresh stroke plays even if the brush clip was muted
        a.clips.push_back (c);
        if (lengthBeats > 0.0) setLength (a, c.id, b, lengthBeats);
        return c.id;
    }

    Array<int> paint (Playlist::Arrangement& a, const Playlist::Clip& b, int track, double anchor, double toBeat)
    {
        Array<int> ids;
        const double len = jmax (0.05, b.lengthBeats);
        const double lo = jmin (anchor, toBeat), hi = jmax (anchor, toBeat);
        const int k0 = (int) std::floor ((lo - anchor) / len + 1.0e-9), k1 = (int) std::floor ((hi - anchor) / len + 1.0e-9);
        for (int k = k0, guard = 0; k <= k1 && guard < 512; ++k, ++guard)
        {
            const double s = anchor + k * len;
            if (s < -1.0e-9) continue;
            if (isFree (a, jlimit (0, jmax (0, (int) a.tracks.size() - 1), track), s, s + len))
                ids.add (place (a, b, track, s));
        }
        ids.removeAllInstancesOf (-1);
        return ids;
    }

    int erase (Playlist::Arrangement& a, const Array<int>& ids)
    {
        const auto before = a.clips.size();
        a.clips.erase (std::remove_if (a.clips.begin(), a.clips.end(), [&ids] (auto& x) { return ids.contains (x.id); }), a.clips.end());
        return (int) (before - a.clips.size());
    }

    bool setMute (Playlist::Arrangement& a, int id, bool m)
    {
        auto* c = a.find (id);
        if (c == nullptr) return false;
        c->mute = m;
        return true;
    }

    double slip (Playlist::Arrangement& a, int id, const Playlist::Clip& orig, double deltaBeats)
    {
        auto* c = a.find (id);
        if (c == nullptr) return 0.0;
        const double srcPerBeat = a.secondsPerBeat() * orig.speed();
        const double span = orig.lengthBeats * srcPerBeat;
        const double fileLen = orig.fileSeconds > 0.0 ? orig.fileSeconds : 1.0e9;
        const double hiOff = orig.loop ? jmax (0.0, fileLen - 0.01) : jmax (0.0, fileLen - span);
        // the sound moves with the mouse: right = it starts later inside the clip (an earlier part of the file shows)
        const double off = orig.reverse ? orig.offsetSec + deltaBeats * srcPerBeat : orig.offsetSec - deltaBeats * srcPerBeat;
        c->offsetSec = jlimit (0.0, hiOff, off);
        return c->offsetSec;
    }
}

//==============================================================================
PlaylistComp::PlaylistComp (Engine& e) : engine (e), arr (e.arrangement)
{
    title.setText ("PLAYLIST  -  Arrangement", dontSendNotification);
    title.setFont (Style::display (13.5f));
    title.setColour (Label::textColourId, Theme::text);
    addAndMakeVisible (title);
    snapBox.addItemList ({ "Snap: bar", "Snap: beat", "Snap: 1/2 beat", "Snap: 1/4 beat", "Snap: none" }, 1);
    snapBox.setSelectedId (2, dontSendNotification);
    snapBox.setTooltip ("Grid snap for moving and trimming clips");
    addAndMakeVisible (snapBox);
    zoomIn.onClick = [this] { pxPerBeat = jmin (200.0, pxPerBeat * 1.4); updateScrollBars(); repaint(); };
    zoomOut.onClick = [this] { pxPerBeat = jmax (2.0, pxPerBeat / 1.4); updateScrollBars(); repaint(); };
    zoomIn.setTooltip ("Zoom in (Ctrl + wheel)");
    zoomOut.setTooltip ("Zoom out (Ctrl + wheel)");
    loopBtn.setClickingTogglesState (true);
    loopBtn.setColour (TextButton::buttonOnColourId, Theme::accent2);
    loopBtn.setTooltip ("Loop the region you drag on the ruler");
    loopBtn.onClick = [this] { arr.loopOn = loopBtn.getToggleState(); changed(); };
    addBtn.setTooltip ("Add audio files at the playhead");
    addBtn.onClick = [this]
    {
        chooser = std::make_unique<FileChooser> ("Add audio to the playlist", File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"), kAudioPattern);
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems, [this] (const FileChooser& c)
        {
            double at = engine.playlist.positionBeats();
            for (auto& f : c.getResults())
            {
                // first track that's free at that spot
                int t = 0;
                for (; t < (int) arr.tracks.size(); ++t)
                {
                    bool busy = false;
                    for (auto& cl : arr.clips) if (cl.track == t && cl.startBeat < at + 1 && cl.startBeat + cl.lengthBeats > at) busy = true;
                    if (! busy) break;
                }
                arr.addFile (f, jmin (t, (int) arr.tracks.size() - 1), at, engine.soundboard.formats);
            }
            changed();
        });
    };
    clearBtn.setTooltip ("Remove every clip from the playlist");
    clearBtn.onClick = [this]
    {
        auto* aw = new AlertWindow ("Clear playlist", "Remove all " + String ((int) arr.clips.size()) + " clips?", MessageBoxIconType::QuestionIcon);
        aw->addButton ("Clear", 1); aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create ([this] (int r) { if (r == 1) { pushUndo(); arr.clips.clear(); selection.clear(); changed(); } }), true);
    };
    for (Component* c : { (Component*) &zoomOut, (Component*) &zoomIn, (Component*) &loopBtn, (Component*) &addBtn, (Component*) &clearBtn }) addAndMakeVisible (c);
    loopBtn.setToggleState (arr.loopOn, dontSendNotification);

    // FL-style tool strip: one key per tool, the active one lit
    for (int i = 0; i < PlaylistTools::NumTools; ++i)
    {
        auto* k = toolKeys.add (new IconKey (i));
        k->setTooltip (PlaylistTools::tip (i));
        k->setColour (TextButton::buttonOnColourId, Theme::accent);
        k->setConnectedEdges ((i > 0 ? Button::ConnectedOnLeft : 0) | (i < PlaylistTools::NumTools - 1 ? Button::ConnectedOnRight : 0));
        k->setWantsKeyboardFocus (false);
        k->onClick = [this, i] { setTool (i); grabKeyboardFocus(); };
        addAndMakeVisible (k);
    }
    toolKeys[tool]->setToggleState (true, dontSendNotification);
    // workspace keys: the channel rack beside the playlist, and hiding the playlist itself
    rackKey.setTooltip ("Channel rack next to the playlist: show / hide it");
    rackKey.setColour (TextButton::buttonOnColourId, Theme::accent);
    rackKey.setConnectedEdges (Button::ConnectedOnRight);
    rackKey.onClick = [this] { if (onToggleRack) onToggleRack(); };
    hideKey.setTooltip ("Hide the playlist (ARRANGE / F5 brings it back)");
    hideKey.setConnectedEdges (Button::ConnectedOnLeft);
    hideKey.onClick = [this] { if (onHide) onHide(); };
    for (auto* k : { &rackKey, &hideKey }) { k->setWantsKeyboardFocus (false); addAndMakeVisible (k); }

    hbar.setAutoHide (false); vbar.setAutoHide (false);
    hbar.addListener (this); vbar.addListener (this);
    addAndMakeVisible (hbar); addAndMakeVisible (vbar);
    setWantsKeyboardFocus (true);
}

PlaylistComp::~PlaylistComp()
{
    for (auto& [k, t] : thumbs) t->removeChangeListener (this);
}

void PlaylistComp::changed()
{
    engine.playlist.sync (arr);
    engine.markDirty();
    loopBtn.setToggleState (arr.loopOn, dontSendNotification);
    updateScrollBars();
    repaint();
}

Rectangle<int> PlaylistComp::gridArea() const
{
    // short (the mixer deck and the Play Area drawer both open on a small screen): tighter margins and no horizontal
    // scrollbar (Shift + wheel still scrolls), so the lanes keep every pixel there is
    const bool tight = isShort();
    auto r = getLocalBounds().reduced (8, tight ? 3 : 6);
    r.removeFromTop (barH);
    r.removeFromRight (12);
    r.removeFromBottom (tight ? 2 : 12);
    return r;
}

double PlaylistComp::snap (double beat) const
{
    switch (snapBox.getSelectedId())
    {
        case 1: return std::round (beat / arr.beatsPerBar) * arr.beatsPerBar;
        case 2: return std::round (beat);
        case 3: return std::round (beat * 2.0) / 2.0;
        case 4: return std::round (beat * 4.0) / 4.0;
        default: return beat;
    }
}

double PlaylistComp::xToBeat (float x) const { return scrollBeat + (x - (float) (gridArea().getX() + headerW)) / pxPerBeat; }
float PlaylistComp::beatToX (double b) const { return (float) (gridArea().getX() + headerW + (b - scrollBeat) * pxPerBeat); }
float PlaylistComp::trackY (int t) const { return (float) (gridArea().getY() + rulerH) + t * trackH - scrollY; }
int PlaylistComp::yToTrack (float y) const { return (int) std::floor ((y - (float) (gridArea().getY() + rulerH) + scrollY) / (float) trackH); }

Rectangle<float> PlaylistComp::clipRect (const Playlist::Clip& c) const
{
    const float x0 = beatToX (c.startBeat), x1 = beatToX (c.startBeat + c.lengthBeats);
    return { x0, trackY (c.track) + 2.0f, jmax (3.0f, x1 - x0), (float) trackH - 4.0f };
}

Playlist::Clip* PlaylistComp::clipAt (Point<float> p, int& edge)
{
    edge = 0;
    for (int i = (int) arr.clips.size() - 1; i >= 0; --i)
    {
        auto& c = arr.clips[(size_t) i];
        auto r = clipRect (c);
        if (! r.contains (p)) continue;
        const float zone = jmin (7.0f, r.getWidth() / 4.0f);
        if (p.x < r.getX() + zone) edge = -1;
        else if (p.x > r.getRight() - zone) edge = 1;
        return &c;
    }
    return nullptr;
}

AudioThumbnail* PlaylistComp::thumbFor (const File& f)
{
    auto key = f.getFullPathName();
    auto it = thumbs.find (key);
    if (it != thumbs.end()) return it->second.get();
    if (thumbs.size() > 48)   // cap: forget thumbnails of files no clip uses any more
        for (auto i = thumbs.begin(); i != thumbs.end();)
        {
            bool used = false;
            for (auto& c : arr.clips) if (c.file.getFullPathName() == i->first) { used = true; break; }
            if (! used) { i->second->removeChangeListener (this); i = thumbs.erase (i); } else ++i;
        }
    auto t = std::make_unique<AudioThumbnail> (1024, engine.soundboard.formats, thumbCache);
    t->setSource (new FileInputSource (f));
    t->addChangeListener (this);
    auto* raw = t.get();
    thumbs[key] = std::move (t);
    return raw;
}

void PlaylistComp::updateScrollBars()
{
    auto g = gridArea();
    const double visibleBeats = jmax (1.0, (g.getWidth() - headerW) / pxPerBeat);
    const double total = jmax (arr.endBeat() + 32.0, scrollBeat + visibleBeats);
    hbar.setRangeLimits (0.0, total);
    hbar.setCurrentRange (scrollBeat, visibleBeats, dontSendNotification);
    const double totalH = (double) arr.tracks.size() * trackH;
    const double visH = jmax (1, g.getHeight() - rulerH);
    vbar.setRangeLimits (0.0, jmax (totalH, visH));
    vbar.setCurrentRange (scrollY, visH, dontSendNotification);
}

void PlaylistComp::scrollBarMoved (ScrollBar* b, double start)
{
    if (b == &hbar) scrollBeat = jmax (0.0, start);
    else scrollY = (float) jmax (0.0, start);
    repaint();
}

void PlaylistComp::resized()
{
    auto r = getLocalBounds().reduced (8, isShort() ? 3 : 6);
    auto top = r.removeFromTop (barH).reduced (4, 3);
    // right end: the workspace keys (rack beside / hide), then LOOP and + AUDIO; the tool strip comes next after
    // the title. When it's narrow (docked next to the rack) the extras go in order - CLEAR, the zoom keys, snap,
    // the long title - rather than squashing keys or the tools.
    const int keyW = jlimit (22, 26, top.getHeight());
    hideKey.setBounds (top.removeFromRight (keyW));
    rackKey.setBounds (top.removeFromRight (keyW));
    top.removeFromRight (10);
    const int nt = PlaylistTools::NumTools;
    const bool compact = top.getWidth() < 84 + 6 + 64 + 8 + nt * 22 + 8 + 70;   // not even the short title fits: smaller transport keys
    addBtn.setButtonText (compact ? "+" : "+ AUDIO");
    loopBtn.setButtonText ("LOOP");
    int room = top.getWidth() - (compact ? 34 + 6 + 54 + 8 : 84 + 6 + 64 + 8);
    const int toolKeyW = jlimit (18, 24, (room - 8) / nt);
    room -= toolKeyW * nt + 8;
    const bool shortTitle = room >= 92;  if (shortTitle) room -= 92;
    const bool showSnap = room >= 116;   if (showSnap) room -= 116;
    const bool showZoom = room >= 76;    if (showZoom) room -= 76;
    const bool showClear = room >= 76;   if (showClear) room -= 76;
    const bool longTitle = shortTitle && room >= 160;
    clearBtn.setVisible (showClear); zoomIn.setVisible (showZoom); zoomOut.setVisible (showZoom); snapBox.setVisible (showSnap);
    if (showClear) { clearBtn.setBounds (top.removeFromRight (70)); top.removeFromRight (6); }
    addBtn.setBounds (top.removeFromRight (compact ? 34 : 84)); top.removeFromRight (6);
    loopBtn.setBounds (top.removeFromRight (compact ? 54 : 64)); top.removeFromRight (8);
    if (showZoom) { zoomIn.setBounds (top.removeFromRight (32)); top.removeFromRight (2); zoomOut.setBounds (top.removeFromRight (32)); top.removeFromRight (8); }
    if (showSnap) { snapBox.setBounds (top.removeFromRight (108 + jmin (20, room))); top.removeFromRight (8); }
    title.setVisible (shortTitle);
    title.setText (longTitle ? "PLAYLIST  -  Arrangement" : "PLAYLIST", dontSendNotification);
    if (shortTitle) title.setBounds (top.removeFromLeft (longTitle ? 230 : 92));
    auto strip = top.removeFromLeft (toolKeyW * nt);
    for (auto* k : toolKeys) k->setBounds (strip.removeFromLeft (toolKeyW));
    auto g = gridArea();
    hbar.setVisible (! isShort());
    hbar.setBounds (g.getX() + headerW, g.getBottom(), g.getWidth() - headerW, 12);
    vbar.setBounds (g.getRight(), g.getY() + rulerH, 12, g.getHeight() - rulerH);
    updateScrollBars();
}

void PlaylistComp::paint (Graphics& g)
{
    Style::surface (g, getLocalBounds().toFloat().reduced (3.5f, 3.0f).withTrimmedBottom (3.0f), 12.0f);
    auto area = gridArea();
    const int gx = area.getX() + headerW;
    const float spbPx = (float) pxPerBeat;
    const double firstBeat = std::floor (scrollBeat), lastBeat = xToBeat ((float) area.getRight()) + 1.0;
    const int bpb = arr.beatsPerBar;

    g.saveState();
    g.reduceClipRegion (area);

    // --- track lanes
    for (int t = 0; t < (int) arr.tracks.size(); ++t)
    {
        const float y = trackY (t);
        if (y > area.getBottom() || y + trackH < area.getY() + rulerH) continue;
        g.setColour ((t % 2 == 0) ? Theme::panel.brighter (0.02f) : Theme::panel.darker (0.08f));
        g.fillRect ((float) gx, y, (float) (area.getRight() - gx), (float) trackH);
    }
    // --- grid lines (beats dim, bars brighter); thin out when zoomed far out
    const int beatStep = spbPx < 4 ? bpb * 4 : spbPx < 9 ? bpb : 1;
    for (double b = firstBeat - std::fmod (firstBeat, beatStep); b <= lastBeat; b += beatStep)
    {
        const float x = beatToX (b);
        if (x < gx) continue;
        const bool bar = std::fmod (b, bpb) == 0.0;
        g.setColour (bar ? Colours::black.withAlpha (0.55f) : Colours::black.withAlpha (0.25f));
        g.drawVerticalLine ((int) x, (float) area.getY() + rulerH, (float) area.getBottom());
        if (bar) { g.setColour (Colours::white.withAlpha (0.03f)); g.drawVerticalLine ((int) x + 1, (float) area.getY() + rulerH, (float) area.getBottom()); }
    }
    // --- clips
    const double secPerBeat = arr.secondsPerBeat();
    for (auto& c : arr.clips)
    {
        auto r = clipRect (c);
        if (r.getRight() < gx || r.getX() > area.getRight() || r.getBottom() < area.getY() + rulerH || r.getY() > area.getBottom()) continue;
        const bool sel = isSelected (c.id);
        const bool muted = c.mute || (c.track < (int) arr.tracks.size() && arr.tracks[(size_t) c.track].mute);
        auto col = muted ? c.colour.withSaturation (0.05f).darker (0.4f) : c.colour;
        g.setGradientFill (ColourGradient (col.brighter (0.22f), 0, r.getY(), col.darker (0.38f), 0, r.getBottom(), false));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Colours::white.withAlpha (0.09f));   // glassy top half
        g.fillRoundedRectangle (r.withHeight (r.getHeight() * 0.42f).reduced (1.0f, 1.0f), 2.5f);
        // name band
        auto band = clipBand (r);
        g.setColour (Colours::black.withAlpha (0.30f));
        g.fillRoundedRectangle (band, 3.0f);
        auto text = band.reduced (5.0f, 0.0f);
        auto icon = clipIcon (r);
        if (! icon.isEmpty())
        {
            // FL-style clip menu button
            g.setColour (Colours::black.withAlpha (0.45f));
            g.fillRoundedRectangle (icon, 1.5f);
            g.setColour (Theme::text.withAlpha (0.8f));
            Path tri;
            tri.addTriangle (icon.getX() + 2.0f, icon.getY() + icon.getHeight() * 0.35f, icon.getRight() - 2.0f, icon.getY() + icon.getHeight() * 0.35f,
                             icon.getCentreX(), icon.getBottom() - 2.5f);
            g.fillPath (tri);
            text.setLeft (icon.getRight() + 4.0f);
        }
        // badges for what's switched on
        StringArray tags;
        if (c.pitchSemis != 0 || std::abs (c.pitchCents) > 0.5f) tags.add ((c.pitchSemis + c.pitchCents / 100.0f > 0 ? "+" : "") + String (c.pitchSemis + c.pitchCents / 100.0f, std::abs (c.pitchCents) > 0.5f ? 2 : 0) + "st");
        if (c.reverse) tags.add ("REV");
        if (c.loop) tags.add ("LOOP");
        if (c.normalize) tags.add ("NORM");
        if (c.mute) tags.add ("MUTE");
        g.setFont (fl (9.5f, true));
        const auto tagText = tags.joinIntoString (" ");
        const float tagW = tags.isEmpty() ? 0.0f : GlyphArrangement::getStringWidth (g.getCurrentFont(), tagText) + 6.0f;
        if (tagW > 0.0f && text.getWidth() > tagW + 30.0f)
        {
            g.setColour (Theme::accent2.withAlpha (muted ? 0.4f : 0.9f));
            g.drawText (tagText, text.removeFromRight (tagW).toNearestInt(), Justification::centredRight, false);
        }
        g.setColour (Theme::text.withAlpha (muted ? 0.5f : 0.95f));
        g.setFont (fl (11.0f, true));
        g.drawText (c.name, text.toNearestInt(), Justification::centredLeft, true);
        // waveform for the part of the file the clip plays (mirrored when reversed, repeated when looping)
        auto wave = r.withTrimmedTop (band.getHeight()).reduced (2.0f, 2.0f);
        if (wave.getHeight() > 6.0f)
            if (auto* th = thumbFor (c.file))
                if (th->getTotalLength() > 0.0)
                {
                    const double srcLen = c.lengthBeats * secPerBeat * c.speed();
                    const double fileLen = c.fileSeconds > 0.0 ? c.fileSeconds : th->getTotalLength();
                    const double seg = c.loop ? jmax (0.05, fileLen - c.offsetSec) : srcLen;
                    const float pxPerSec = wave.getWidth() / (float) jmax (0.001, srcLen);
                    g.saveState();
                    g.reduceClipRegion (wave.toNearestInt());
                    if (c.reverse) g.addTransform (AffineTransform::scale (-1.0f, 1.0f, wave.getCentreX(), wave.getCentreY()));
                    g.setColour (Colours::black.withAlpha (muted ? 0.3f : 0.55f));
                    int guard = 0;
                    for (double done = 0.0; done < srcLen && guard < 64; done += seg, ++guard)
                    {
                        const double len = jmin (seg, srcLen - done);
                        auto piece = Rectangle<float> (wave.getX() + (float) done * pxPerSec, wave.getY(), (float) len * pxPerSec, wave.getHeight());
                        th->drawChannels (g, piece.toNearestInt(), c.offsetSec, c.offsetSec + len, (float) (c.normalize ? jmin (4.0f, c.normGain) : 1.0f));
                    }
                    g.restoreState();
                }
        // fades: shade what the envelope removes and draw the curve
        const float expo = std::pow (4.0f, (c.fadeCurve - 0.5f) * 2.0f);
        auto drawFade = [&] (double sec, bool in)
        {
            if (sec <= 0.0005) return;
            const float w = jmin (r.getWidth(), (float) (sec / secPerBeat * pxPerBeat));
            const float top = band.getBottom(), bottom = r.getBottom() - 1.0f, h = bottom - top;
            Path shade, line;
            for (int i = 0; i <= 20; ++i)
            {
                const float t = (float) i / 20.0f;
                const float x = in ? r.getX() + t * w : r.getRight() - t * w;
                const float y = bottom - std::pow (t, expo) * h;
                if (i == 0) { line.startNewSubPath (x, y); shade.startNewSubPath (x, top); shade.lineTo (x, y); }
                else { line.lineTo (x, y); shade.lineTo (x, y); }
            }
            shade.lineTo (in ? r.getX() + w : r.getRight() - w, top);
            shade.closeSubPath();
            g.setColour (Colours::black.withAlpha (0.35f));
            g.fillPath (shade);
            g.setColour (Theme::text.withAlpha (0.75f));
            g.strokePath (line, PathStrokeType (1.2f));
            g.setColour (Theme::accent2);
            g.fillEllipse ((in ? r.getX() + w : r.getRight() - w) - 3.0f, top - 3.0f, 6.0f, 6.0f);
        };
        drawFade (c.fadeInSec, true);
        drawFade (c.fadeOutSec, false);
        g.setColour (sel ? Theme::accent2 : Colours::black.withAlpha (0.6f));
        g.drawRoundedRectangle (r, 3.0f, sel ? 1.8f : 1.0f);
        if (! sel && highlightFile != File() && c.file == highlightFile)
        {
            // linked to the channel selected in the rack
            Path outline; outline.addRoundedRectangle (r.reduced (1.0f), 3.0f);
            Path dashed; const float dashes[] = { 4.0f, 3.0f };
            PathStrokeType (1.6f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (Theme::accent2);
            g.fillPath (dashed);
        }
    }
    if (! marquee.isEmpty())
    {
        g.setColour (Theme::accent.withAlpha (0.12f));
        g.fillRect (marquee);
        g.setColour (Theme::accent.withAlpha (0.8f));
        g.drawRect (marquee, 1.0f);
    }
    if (! dropHint.isEmpty())
    {
        g.setColour (Theme::accent.withAlpha (0.35f));
        g.fillRect (dropHint);
    }
    if (tool != PlaylistTools::Select)
    {
        Graphics::ScopedSaveState ss (g);
        auto lanes = area.withTrimmedLeft (headerW).withTrimmedTop (rulerH);
        g.reduceClipRegion (lanes);
        paintToolHover (g, lanes);
    }
    g.restoreState();

    // --- ruler
    auto ruler = Rectangle<int> (gx, area.getY(), area.getRight() - gx, rulerH);
    g.setColour (Theme::well);
    g.fillRect (ruler);
    if ((arr.loopSet || arr.loopOn) && arr.loopTo() > arr.loopFrom())
    {
        const float lx0 = jmax ((float) gx, beatToX (arr.loopFrom())), lx1 = jmin ((float) area.getRight(), beatToX (arr.loopTo()));
        if (lx1 > lx0)
        {
            g.setColour ((arr.loopOn ? Theme::accent2 : Theme::dim).withAlpha (arr.loopOn ? (arr.loopSet ? 0.35f : 0.18f) : 0.12f));
            g.fillRect (lx0, (float) ruler.getY() + 2.0f, lx1 - lx0, (float) rulerH - 4.0f);
        }
    }
    g.setFont (fl (10.5f, true));
    const int barStep = jmax (1, (int) std::ceil (36.0 / (spbPx * bpb)));
    for (double b = firstBeat - std::fmod (firstBeat, bpb); b <= lastBeat; b += bpb)
    {
        const float x = beatToX (b);
        if (x < gx) continue;
        const int bar = (int) (b / bpb) + 1;
        g.setColour (Theme::line.brighter (0.3f));
        g.drawVerticalLine ((int) x, (float) ruler.getBottom() - 8.0f, (float) ruler.getBottom());
        if ((bar - 1) % barStep == 0)
        {
            g.setColour (Theme::dim);
            g.drawText (String (bar), (int) x + 3, ruler.getY(), 40, rulerH - 4, Justification::bottomLeft);
        }
    }

    // --- track headers (FL: name button, mute LED, volume)
    for (int t = 0; t < (int) arr.tracks.size(); ++t)
    {
        const float y = trackY (t);
        if (y > area.getBottom() || y + trackH < area.getY() + rulerH) continue;
        auto h = Rectangle<float> ((float) area.getX(), y, (float) headerW - 4.0f, (float) trackH).reduced (2.0f, 2.0f);
        g.saveState();
        g.reduceClipRegion (area.withTrimmedTop (rulerH));
        Style::surface (g, h, 6.0f, Theme::panel2, false);
        auto& tr = arr.tracks[(size_t) t];
        auto led = Rectangle<float> (h.getX() + 7.0f, h.getCentreY() - 5.0f, 10.0f, 10.0f);
        g.setColour (tr.mute ? Theme::line : Theme::good);
        g.fillEllipse (led);
        if (! tr.mute) { g.setColour (Theme::good.withAlpha (0.3f)); g.drawEllipse (led.expanded (2.0f), 2.0f); }
        g.setColour (tr.mute ? Theme::dim : Theme::text);
        g.setFont (fl (12.0f, true));
        g.drawText (tr.name, Rectangle<float> (h.getX() + 24.0f, h.getY() + 2.0f, h.getWidth() - 28.0f, h.getHeight() * 0.55f).toNearestInt(), Justification::centredLeft, true);
        // volume bar
        auto vol = Rectangle<float> (h.getX() + 24.0f, h.getBottom() - 10.0f, h.getWidth() - 32.0f, 4.0f);
        g.setColour (Theme::well);
        g.fillRoundedRectangle (vol, 2.0f);
        const float frac = jlimit (0.0f, 1.0f, (tr.gainDb + 40.0f) / 46.0f);
        g.setColour (Theme::accent.withAlpha (tr.mute ? 0.3f : 0.9f));
        g.fillRoundedRectangle (vol.withWidth (vol.getWidth() * frac), 2.0f);
        g.restoreState();
    }

    // --- playhead
    const float px = beatToX (engine.playlist.positionBeats());
    if (px >= gx && px <= area.getRight())
    {
        g.setColour (Theme::accent.withAlpha (0.3f));
        g.fillRect (px - 1.5f, (float) area.getY(), 3.0f, (float) area.getHeight());
        g.setColour (Theme::accent);
        g.drawVerticalLine ((int) px, (float) area.getY(), (float) area.getBottom());
        Path tri; tri.addTriangle (px - 6.0f, (float) area.getY(), px + 6.0f, (float) area.getY(), px, (float) area.getY() + 8.0f);
        g.fillPath (tri);
    }
    lastPlayheadX = px;

    if (arr.clips.empty())
    {
        // empty: a hint sized to the room there is - the full how-to when the lanes are tall, one line when they're
        // short, nothing when there's no room. Measured, so it never spills over the grid or the scrollbar.
        auto lanes = area.withTrimmedLeft (headerW).withTrimmedTop (rulerH);
        auto box = lanes.reduced (jmin (28, lanes.getWidth() / 14), jmin (12, lanes.getHeight() / 10));
        struct Hint { const char* text; float size; };
        static const Hint hints[] = {
            { "Drag music, sounds or folders' files here from the BROWSER, the CHANNEL RACK or Explorer.\n"
              "Click or drag the ruler to move the playhead, Shift+drag it to loop a part (double-click: loop the whole song). Space plays. Double-click a clip for its settings, "
              "right-click for its menu. Ctrl+drag copies, Shift+drag an edge for fades, Alt = no snap.", 14.0f },
            { "Drag music or sounds here from the BROWSER, the CHANNEL RACK or Explorer.\nSpace plays, double-click a clip for its settings.", 13.5f },
            { "Drag music or sounds here from the BROWSER, the RACK or Explorer", 13.0f },
            { "Drag sounds here", 13.0f } };
        for (auto& h : hints)
        {
            if (box.getWidth() < 120 || box.getHeight() < 16) break;
            AttributedString as;
            as.setJustification (Justification::centred);
            as.setWordWrap (AttributedString::byWord);
            as.append (h.text, fl (h.size), Theme::dim);
            TextLayout tl;
            tl.createLayout (as, (float) box.getWidth());
            const bool oneLine = String (h.text).containsChar ('\n') == false;
            if (tl.getHeight() > (float) box.getHeight() || (oneLine && tl.getNumLines() > 1)) continue;
            g.saveState();
            g.reduceClipRegion (lanes);
            tl.draw (g, box.toFloat().withSizeKeepingCentre ((float) box.getWidth(), tl.getHeight()));
            g.restoreState();
            break;
        }
    }
}

void PlaylistComp::paintToolHover (Graphics& g, Rectangle<int> lanes)
{
    using namespace PlaylistTools;
    const bool hovering = lanes.contains (hoverPos.toInt());
    auto badge = [&] (Rectangle<float> clip, int icon, Colour c)
    {
        // a small dark pill with the tool's icon in the middle of the clip
        const float bs = jlimit (12.0f, 20.0f, clip.getHeight() - 6.0f);
        auto b = Rectangle<float> (bs + 8.0f, bs).withCentre (clip.getCentre());
        if (b.getWidth() > clip.getWidth() - 4.0f) return;
        g.setColour (Colours::black.withAlpha (0.6f));
        g.fillRoundedRectangle (b, bs * 0.5f);
        IconKey::drawIcon (g, icon, b.reduced (5.0f, 2.0f), c);
    };
    if (tool == Slice)
    {
        // the cut line: across the clip under the mouse, or every track the drag spans
        double beat; int t0, t1;
        if (drag == Drag::Tool) { beat = toolBeat; t0 = jmin (toolTrack, toolTrack2); t1 = jmax (toolTrack, toolTrack2); }
        else
        {
            int edge = 0;
            auto* c = hovering ? clipAt (hoverPos, edge) : nullptr;
            if (c == nullptr) return;
            beat = snapE (xToBeat (hoverPos.x));
            if (beat <= c->startBeat + 0.01 || beat >= c->startBeat + c->lengthBeats - 0.01) return;
            t0 = t1 = c->track;
        }
        const float x = std::round (beatToX (beat)) + 0.5f, y0 = trackY (t0) + 1.0f, y1 = trackY (t1) + (float) trackH - 1.0f;
        Path line; line.startNewSubPath (x, y0); line.lineTo (x, y1);
        Path dashed; const float dashes[] = { 4.0f, 3.0f };
        PathStrokeType (1.6f).createDashedStroke (dashed, line, dashes, 2);
        g.setColour (Colours::black.withAlpha (0.6f));
        g.strokePath (line, PathStrokeType (3.5f));
        g.setColour (Theme::accent2);
        g.fillPath (dashed);
        Path notch;
        notch.addTriangle (x - 5.0f, y0, x + 5.0f, y0, x, y0 + 6.0f);
        notch.addTriangle (x - 5.0f, y1, x + 5.0f, y1, x, y1 - 6.0f);
        g.fillPath (notch);
        return;
    }
    if (! hovering || drag == Drag::Tool) return;
    int edge = 0;
    auto* under = clipAt (hoverPos, edge);
    if (tool == Pencil || tool == Paint)
    {
        if (under != nullptr) return;   // on a clip the pencil picks it / moves it like Select
        Playlist::Clip b;
        if (! pickBrush (b)) return;
        const int t = yToTrack (hoverPos.y);
        if (t < 0 || t >= (int) arr.tracks.size()) return;
        b.track = t;
        b.startBeat = jmax (0.0, snapE (xToBeat (hoverPos.x)));
        auto r = clipRect (b);
        g.setColour (b.colour.withAlpha (0.28f));
        g.fillRoundedRectangle (r, 3.0f);
        Path outline; outline.addRoundedRectangle (r.reduced (0.5f), 3.0f);
        Path dashed; const float dashes[] = { 4.0f, 3.0f };
        PathStrokeType (1.3f).createDashedStroke (dashed, outline, dashes, 2);
        g.setColour (Theme::text.withAlpha (0.75f));
        g.fillPath (dashed);
        g.setFont (fl (11.0f, true));
        g.setColour (Theme::text.withAlpha (0.6f));
        g.drawText (b.name, clipBand (r).reduced (5.0f, 0.0f).toNearestInt(), Justification::centredLeft, true);
        return;
    }
    if (under == nullptr) return;
    auto r = clipRect (*under);
    if (tool == Erase)
    {
        g.setColour (Theme::danger.withAlpha (0.28f));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Theme::danger);
        g.drawRoundedRectangle (r, 3.0f, 1.6f);
        badge (r, IconKey::Erase, Theme::danger.brighter (0.3f));
    }
    else if (tool == Mute) { g.setColour (Theme::text.withAlpha (0.7f)); g.drawRoundedRectangle (r, 3.0f, 1.4f); badge (r, IconKey::Mute, under->mute ? Theme::good : Theme::text); }
    else if (tool == Slip) { g.setColour (Theme::accent.withAlpha (0.8f)); g.drawRoundedRectangle (r, 3.0f, 1.4f); badge (r, IconKey::Slip, Theme::accent); }
}

void PlaylistComp::tick()
{
    // follow the playhead and repaint only the strip it moved through
    const double pos = engine.playlist.positionBeats();
    auto area = gridArea();
    const float px = beatToX (pos);
    if (engine.playlist.isPlaying() && (px > area.getRight() - 20 || px < area.getX() + headerW))
    {
        scrollBeat = jmax (0.0, pos - 2.0);
        updateScrollBars();
        repaint();
        return;
    }
    if (std::abs (px - lastPlayheadX) >= 1.0f)
    {
        const int x0 = (int) jmin (px, lastPlayheadX) - 8, x1 = (int) jmax (px, lastPlayheadX) + 8;
        repaint (x0, area.getY(), x1 - x0, area.getHeight());
    }
}

//==============================================================================
// FL-style channel settings for one playlist clip. Every change is live and saved with the session.
class ClipSettingsComp : public Component
{
public:
    ClipSettingsComp (PlaylistComp& o, int clipId) : owner (o), id (clipId)
    {
        auto* c = clip();
        const double secPerBeat = owner.arr.secondsPerBeat();
        const double lenSec = c != nullptr ? c->lengthBeats * secPerBeat : 4.0;
        const double fileSec = c != nullptr && c->fileSeconds > 0.0 ? c->fileSeconds : 1.0;

        name.setText (c != nullptr ? c->name : String(), false);
        name.setJustification (Justification::centredLeft);
        name.onTextChange = [this]
        {
            if (auto* cl = clip())
            {
                cl->name = name.getText().substring (0, 40);
                owner.changed();
                if (auto* w = findParentComponentOfClass<DocumentWindow>()) w->setName ("Channel settings - " + cl->name);
            }
        };
        addAndMakeVisible (name);

        colourBtn.setTooltip ("Clip colour");
        colourBtn.onClick = [this]
        {
            PopupMenu m;
            for (int i = 0; i < 12; ++i) m.addColouredItem (i + 1, kClipPaletteNames[i], Colour (kClipPalette[i]));
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&colourBtn), [this] (int r)
            {
                if (r <= 0) return;
                if (auto* cl = clip()) { owner.pushUndo(); cl->colour = Colour (kClipPalette[r - 1]); owner.changed(); repaint(); }
            });
        };
        addAndMakeVisible (colourBtn);

        auto dB = [] (double v) { return v <= 0.0001 ? String ("-inf") : String (Decibels::gainToDecibels (v), 1) + " dB"; };
        knob (vol, "VOLUME", 0.0, 2.0, 0.0, c ? c->gain : 1.0f, dB, [] (Playlist::Clip& x, double v) { x.gain = (float) v; });
        vol.setSkewFactorFromMidPoint (0.5);
        vol.setDoubleClickReturnValue (true, 1.0);
        knob (pan, "PANNING", -1.0, 1.0, 0.0, c ? c->pan : 0.0f,
              [] (double v) { return std::abs (v) < 0.005 ? String ("Centre") : String (roundToInt (std::abs (v) * 100.0)) + (v < 0 ? "% L" : "% R"); },
              [] (Playlist::Clip& x, double v) { x.pan = (float) v; });
        pan.setDoubleClickReturnValue (true, 0.0);
        knob (semis, "PITCH", -24.0, 24.0, 1.0, c ? c->pitchSemis : 0,
              [] (double v) { const int s = roundToInt (v); return (s > 0 ? "+" : "") + String (s) + " st"; },
              [] (Playlist::Clip& x, double v) { x.pitchSemis = roundToInt (v); });
        semis.setDoubleClickReturnValue (true, 0.0);
        knob (cents, "FINE", -100.0, 100.0, 1.0, c ? c->pitchCents : 0.0f,
              [] (double v) { const int s = roundToInt (v); return (s > 0 ? "+" : "") + String (s) + " ct"; },
              [] (Playlist::Clip& x, double v) { x.pitchCents = (float) v; });
        cents.setDoubleClickReturnValue (true, 0.0);
        auto secs = [] (double v) { return v < 0.0005 ? String ("off") : v < 1.0 ? String (roundToInt (v * 1000.0)) + " ms" : String (v, 2) + " s"; };
        knob (fin, "FADE IN", 0.0, jmax (0.01, lenSec), 0.0, c ? c->fadeInSec : 0.0, secs,
              [lenSec] (Playlist::Clip& x, double v) { x.fadeInSec = jmin (v, lenSec - x.fadeOutSec); });
        fin.setSkewFactorFromMidPoint (jmin (0.5, lenSec * 0.25));
        knob (fout, "FADE OUT", 0.0, jmax (0.01, lenSec), 0.0, c ? c->fadeOutSec : 0.0, secs,
              [lenSec] (Playlist::Clip& x, double v) { x.fadeOutSec = jmin (v, lenSec - x.fadeInSec); });
        fout.setSkewFactorFromMidPoint (jmin (0.5, lenSec * 0.25));
        knob (curve, "CURVE", 0.0, 1.0, 0.0, c ? c->fadeCurve : 0.5f,
              [] (double v) { return v < 0.4 ? String ("Fast") : v > 0.6 ? String ("Slow") : String ("Linear"); },
              [] (Playlist::Clip& x, double v) { x.fadeCurve = (float) v; });
        curve.setDoubleClickReturnValue (true, 0.5);

        start.setSliderStyle (Slider::LinearHorizontal);
        start.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        start.setRange (0.0, jmax (0.01, fileSec - 0.01), 0.001);
        start.setValue (c ? c->offsetSec : 0.0, dontSendNotification);
        start.onDragStart = [this] { owner.pushUndo(); };
        start.onValueChange = [this] { if (auto* cl = clip()) { cl->offsetSec = start.getValue(); owner.changed(); repaint(); } };
        addAndMakeVisible (start);

        mode.addItem ("Resample", 1);
        mode.addItem ("Stretch (not available)", 2);
        mode.setItemEnabled (2, false);
        mode.setSelectedId (1, dontSendNotification);
        mode.setTooltip ("Resample: pitch and speed change together, like FL's default. Time-stretch isn't available in VoxDeck.");
        addAndMakeVisible (mode);

        toggle (rev, "REVERSE", c && c->reverse, Theme::accent2, [this] (Playlist::Clip& x, bool on) { owner.setReverse (x, on); });
        toggle (norm, "NORMALIZE", c && c->normalize, Theme::accent2, [this] (Playlist::Clip& x, bool on) { owner.setNormalize (x, on); });
        toggle (declick, "DECLICK", c == nullptr || c->declick, Theme::accent, [] (Playlist::Clip& x, bool on) { x.declick = on; });
        toggle (loop, "LOOP / FILL", c && c->loop, Theme::accent, [] (Playlist::Clip& x, bool on) { x.loop = on; });
        toggle (mute, "MUTE", c && c->mute, Theme::danger, [] (Playlist::Clip& x, bool on) { x.mute = on; });
        rev.setTooltip ("Play the clip backwards (rendered once to a temp file)");
        norm.setTooltip ("Raise the clip so its loudest peak sits just under 0 dB");
        declick.setTooltip ("Tiny fades at the clip's edges so cuts never click");
        loop.setTooltip ("Repeat the sample to fill the whole clip when it's longer than the file");

        openPA.onClick = [this] { if (auto* cl = clip()) if (owner.onOpenInPlayArea) { owner.lastOpenedClip = id; owner.onOpenInPlayArea (cl->file); } };
        dup.onClick = [this] { owner.selection.clearQuick(); owner.selection.add (id); owner.duplicateSelection(); };
        del.onClick = [this]
        {
            const int me = id;
            auto sp = Component::SafePointer<PlaylistComp> (&owner);
            MessageManager::callAsync ([sp, me] { if (sp != nullptr) sp->deleteClips ({ me }); });
        };
        del.setColour (TextButton::buttonColourId, Theme::danger.darker (0.6f));
        for (auto* b : { &openPA, &dup, &del }) addAndMakeVisible (b);
        setSize (480, 430);
    }

    Playlist::Clip* clip() { return owner.arr.find (id); }

    void paint (Graphics& g) override
    {
        g.fillAll (Theme::bg);
        auto r = getLocalBounds().toFloat().reduced (4.0f);
        Style::surface (g, r, 6.0f, Theme::panel, false);
        Style::screws (g, r, 8.0f);
        // recessed sections behind the knob rows
        for (auto& sec : sections) Style::well (g, sec.toFloat(), 5.0f);
        for (auto& k : knobs)
        {
            auto b = k.s->getBounds();
            Style::engraved (g, k.caption, { b.getX() - 10, b.getY() - 17, b.getWidth() + 20, 14 }, Justification::centred, 10.0f);
            auto val = Rectangle<float> ((float) b.getX() - 4.0f, (float) b.getBottom() + 3.0f, (float) b.getWidth() + 8.0f, 16.0f);
            g.setColour (Theme::vfd); g.fillRoundedRectangle (val, 2.5f);
            g.setColour (Colours::black.withAlpha (0.6f)); g.drawRoundedRectangle (val, 2.5f, 1.0f);
            g.setColour (Theme::accent);
            g.setFont (Style::font (10.5f, true));
            g.drawText (k.fmt (k.s->getValue()), val.toNearestInt(), Justification::centred);
        }
        auto sb = start.getBounds();
        Style::engraved (g, "START OFFSET", { sb.getX(), sb.getY() - 15, 140, 14 }, Justification::centredLeft, 10.0f);
        g.setColour (Theme::accent);
        g.setFont (Style::font (11.0f, true));
        g.drawText (String (start.getValue(), 3) + " s", sb.getRight() - 90, sb.getY() - 16, 90, 14, Justification::centredRight);
        Style::engraved (g, "MODE", { mode.getX(), mode.getY() - 17, mode.getWidth(), 14 }, Justification::centred, 10.0f);
        if (auto* c = clip())
        {
            // colour swatch on the colour button
            auto cb = colourBtn.getBounds().toFloat().reduced (8.0f, 7.0f);
            g.setColour (c->colour); g.fillRoundedRectangle (cb, 2.0f);
            g.setColour (Colours::black.withAlpha (0.6f)); g.drawRoundedRectangle (cb, 2.0f, 1.0f);
            g.setColour (Theme::dim);
            g.setFont (Style::font (10.5f));
            const String len = String (c->fileSeconds, 2) + " s file";
            g.drawFittedText (c->file.getFileName() + "   (" + len + ")\nResample mode: pitch changes the playback speed. Time-stretch isn't available.",
                              note, Justification::centredLeft, 2);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (18, 16);
        auto top = r.removeFromTop (26);
        colourBtn.setBounds (top.removeFromRight (56));
        top.removeFromRight (8);
        name.setBounds (top);
        r.removeFromTop (12);
        sections.clear();
        auto row = [&] (std::initializer_list<Component*> cells)
        {
            auto band = r.removeFromTop (100);
            sections.add (band.reduced (0, 2));
            const int w = band.getWidth() / 4;
            int i = 0;
            for (auto* c : cells)
            {
                auto cell = Rectangle<int> (band.getX() + i++ * w, band.getY() + 20, w, 58);
                if (c == &mode) c->setBounds (cell.withSizeKeepingCentre (w - 14, 24));
                else c->setBounds (cell.withSizeKeepingCentre (56, 56));
            }
            r.removeFromTop (8);
        };
        row ({ &vol, &pan, &semis, &cents });
        row ({ &fin, &fout, &curve, &mode });
        r.removeFromTop (14);
        start.setBounds (r.removeFromTop (22));
        r.removeFromTop (10);
        auto t = r.removeFromTop (26);
        const int tw = (t.getWidth() - 4 * 6) / 5;
        for (auto* b : { &rev, &norm, &declick, &loop, &mute }) { b->setBounds (t.removeFromLeft (tw)); t.removeFromLeft (6); }
        r.removeFromTop (8);
        auto bt = r.removeFromTop (26);
        openPA.setBounds (bt.removeFromLeft (160)); bt.removeFromLeft (6);
        dup.setBounds (bt.removeFromLeft (100)); bt.removeFromLeft (6);
        del.setBounds (bt.removeFromRight (90));
        r.removeFromTop (6);
        note = r;
    }

private:
    struct KnobInfo { Slider* s; String caption; std::function<String (double)> fmt; };

    void knob (Slider& s, const String& cap, double lo, double hi, double step, double val,
               std::function<String (double)> fmt, std::function<void (Playlist::Clip&, double)> apply)
    {
        s.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        s.setRange (lo, hi, step);
        s.setValue (val, dontSendNotification);
        s.setPopupDisplayEnabled (false, false, nullptr);
        s.onDragStart = [this] { owner.pushUndo(); };
        s.onValueChange = [this, &s, apply] { if (auto* c = clip()) { apply (*c, s.getValue()); owner.changed(); repaint(); } };
        addAndMakeVisible (s);
        knobs.push_back ({ &s, cap, std::move (fmt) });
    }

    void toggle (TextButton& b, const String& text, bool on, Colour colour, std::function<void (Playlist::Clip&, bool)> apply)
    {
        b.setButtonText (text);
        b.setClickingTogglesState (true);
        b.setToggleState (on, dontSendNotification);
        b.setColour (TextButton::buttonOnColourId, colour);
        b.onClick = [this, &b, apply]
        {
            if (auto* c = clip())
            {
                owner.pushUndo();
                apply (*c, b.getToggleState());
                b.setToggleState (&b == &rev ? c->reverse : b.getToggleState(), dontSendNotification);
                owner.changed();
            }
        };
        addAndMakeVisible (b);
    }

    PlaylistComp& owner;
    const int id;
    TextEditor name;
    TextButton colourBtn;
    Slider vol, pan, semis, cents, fin, fout, curve, start;
    ComboBox mode;
    TextButton rev, norm, declick, loop, mute;
    TextButton openPA { "OPEN IN PLAY AREA" }, dup { "DUPLICATE" }, del { "DELETE" };
    std::vector<KnobInfo> knobs;
    Array<Rectangle<int>> sections;
    Rectangle<int> note;
};

class ClipWindow : public DocumentWindow
{
public:
    ClipWindow (PlaylistComp& o, int clipId)
        : DocumentWindow ("Channel settings", Theme::bg, DocumentWindow::closeButton), owner (o)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (24);
        auto* content = new ClipSettingsComp (o, clipId);
        if (auto* c = content->clip()) setName ("Channel settings - " + c->name);
        setContentOwned (content, true);
        // Space must reach play / pause (FL style) instead of pressing whichever button was clicked last: the knobs
        // and buttons don't keep the keyboard; only the name box does, so typing a name with spaces still works
        std::function<void (Component&)> noFocus = [&noFocus] (Component& c)
        {
            for (auto* ch : c.getChildren())
            {
                if (dynamic_cast<TextEditor*> (ch) == nullptr) { ch->setWantsKeyboardFocus (false); ch->setMouseClickGrabsKeyboardFocus (false); }
                noFocus (*ch);
            }
        };
        noFocus (*content);
        content->setWantsKeyboardFocus (true);
        setResizable (false, false);
        getProperties().set ("clip", clipId);
        centreAroundComponent (&o, getWidth(), getHeight());
        setVisible (true);
        Animator::get().fadeIn (*this, 140);
    }
    void closeButtonPressed() override
    {
        auto sp = Component::SafePointer<PlaylistComp> (&owner);
        MessageManager::callAsync ([sp] { if (sp != nullptr) sp->clipWin.reset(); });
    }
    bool keyPressed (const KeyPress& k) override
    {
        if (k == KeyPress::escapeKey) { closeButtonPressed(); return true; }
        if (k == KeyPress::spaceKey && dynamic_cast<TextEditor*> (Component::getCurrentlyFocusedComponent()) == nullptr)
        {
            if (owner.onTogglePlay) owner.onTogglePlay();
            return true;
        }
        return DocumentWindow::keyPressed (k);
    }
    WindowControlKind findControlAtPoint (Point<float> p) const override { if (auto k = Style::frameKeyAt (*this, p)) return *k; return DocumentWindow::findControlAtPoint (p); }
private:
    PlaylistComp& owner;
};

//==============================================================================
void PlaylistComp::notifySelection()
{
    File f;
    if (! selection.isEmpty()) if (auto* c = arr.find (selection.getLast())) f = c->file;
    if (onClipSelected) onClipSelected (f);
}

Playlist::Clip* PlaylistComp::addFileAtPlayhead (const File& f, Colour colour)
{
    // at the playhead, on the selected clip's track if it's free there, else the first free track
    const double at = engine.playlist.positionBeats();
    auto freeAt = [this, at] (int t)
    {
        for (auto& cl : arr.clips) if (cl.track == t && cl.startBeat < at + 1 && cl.startBeat + cl.lengthBeats > at) return false;
        return true;
    };
    int track = -1;
    if (! selection.isEmpty()) if (auto* c = arr.find (selection.getLast())) if (freeAt (c->track)) track = c->track;
    for (int t = 0; track < 0 && t < (int) arr.tracks.size(); ++t) if (freeAt (t)) track = t;
    pushUndo();
    static const uint32 palette[] = { 0xff4f7d8c, 0xff6b5b95, 0xff88b04b, 0xffc96a3d, 0xff3f8f6f, 0xff9b5a7b, 0xff5a7bb0, 0xffb59a3c };
    if (colour.isTransparent()) colour = Colour (palette[(size_t) (f.getFileName().hashCode() & 0x7fffffff) % 8]);
    auto* c = arr.addFile (f, jmax (0, track), at, engine.soundboard.formats, colour);
    changed();
    return c;
}

void PlaylistComp::pushUndo()
{
    undoStack.push_back (arr.toXml()->toString());
    if (undoStack.size() > 40) undoStack.erase (undoStack.begin());
    redoStack.clear();
}

void PlaylistComp::restore (const String& xml)
{
    if (auto x = parseXML (xml))
    {
        clipWin.reset();
        arr.fromXml (*x);
        selection.clear();
        changed();
    }
}

void PlaylistComp::undo()
{
    if (undoStack.empty()) return;
    redoStack.push_back (arr.toXml()->toString());
    auto s = undoStack.back();
    undoStack.pop_back();
    restore (s);
}

void PlaylistComp::redo()
{
    if (redoStack.empty()) return;
    undoStack.push_back (arr.toXml()->toString());
    if (undoStack.size() > 40) undoStack.erase (undoStack.begin());
    auto s = redoStack.back();
    redoStack.pop_back();
    restore (s);
}

void PlaylistComp::openClipSettings (int clipId)
{
    if (arr.find (clipId) == nullptr) return;
    clipWin.reset();
    clipWin = std::make_unique<ClipWindow> (*this, clipId);
}

Image PlaylistComp::renderClipSettings (int clipId)
{
    if (arr.find (clipId) == nullptr) return {};
    ClipSettingsComp comp (*this, clipId);
    comp.setLookAndFeel (&getLookAndFeel());
    comp.resized();
    auto img = comp.createComponentSnapshot (comp.getLocalBounds());
    comp.setLookAndFeel (nullptr);
    return img;
}

void PlaylistComp::deleteClips (Array<int> ids)
{
    if (ids.isEmpty()) return;
    pushUndo();
    if (clipWin != nullptr && ids.contains ((int) clipWin->getProperties()["clip"])) clipWin.reset();
    arr.clips.erase (std::remove_if (arr.clips.begin(), arr.clips.end(), [&ids] (auto& x) { return ids.contains (x.id); }), arr.clips.end());
    for (int id : ids) selection.removeAllInstancesOf (id);
    changed();
}

void PlaylistComp::duplicateSelection()
{
    if (selection.isEmpty()) return;
    double s0 = 1.0e9, s1 = 0.0;
    for (int id : selection) if (auto* c = arr.find (id)) { s0 = jmin (s0, c->startBeat); s1 = jmax (s1, c->startBeat + c->lengthBeats); }
    if (s1 <= s0) return;
    double span = s1 - s0;
    if (span >= 1.0) span = std::ceil (span - 1.0e-6);   // FL: the copy lands on the next whole beat after the selection
    pushUndo();
    std::vector<Playlist::Clip> add;
    for (int id : selection) if (auto* c = arr.find (id)) { auto cp = *c; cp.id = arr.nextId++; cp.startBeat += span; add.push_back (cp); }
    selection.clearQuick();
    for (auto& a : add) { arr.clips.push_back (a); selection.add (a.id); }
    changed();
}

void PlaylistComp::setReverse (Playlist::Clip& c, bool on)
{
    if (on)
    {
        MouseCursor::showWaitCursor();
        const auto f = Playlist::reversedCopy (c.file, engine.soundboard.formats);
        MouseCursor::hideWaitCursor();
        if (f == File()) return;
    }
    c.reverse = on;
}

void PlaylistComp::setNormalize (Playlist::Clip& c, bool on)
{
    if (on)
    {
        const float peak = Playlist::peakOf (c, engine.soundboard.formats);
        c.normGain = peak > 1.0e-4f ? jmin (16.0f, 0.98f / peak) : 1.0f;
    }
    c.normalize = on;
}

void PlaylistComp::splitClip (int id, double beat)
{
    PlaylistTools::split (arr, id, beat);   // the Slice tool runs the same code
}

//==============================================================================
// Tools
void PlaylistComp::setTool (int t)
{
    t = jlimit (0, (int) PlaylistTools::NumTools - 1, t);
    if (drag == Drag::Tool) return;   // not halfway through a stroke
    tool = t;
    for (int i = 0; i < toolKeys.size(); ++i) toolKeys[i]->setToggleState (i == t, dontSendNotification);
    if (onHint) onHint (PlaylistTools::tip (t));
    setMouseCursor (MouseCursor::NormalCursor);
    repaint();
}

void PlaylistComp::setRackShown (bool on) { rackKey.setToggleState (on, dontSendNotification); }

Point<float> PlaylistComp::clipCentre (int id) const
{
    for (auto& c : arr.clips) if (c.id == id) return clipRect (c).getCentre();
    return {};
}

bool PlaylistComp::pickBrush (Playlist::Clip& out)
{
    if (! hasBrush)
    {
        const Playlist::Clip* c = nullptr;
        if (! selection.isEmpty()) c = arr.find (selection.getLast());
        if (c == nullptr && ! arr.clips.empty()) c = &arr.clips.back();
        if (c == nullptr) return false;
        brush = *c;
        hasBrush = true;
    }
    out = brush;
    return true;
}

void PlaylistComp::zoomAround (float x, double factor)
{
    const double anchor = xToBeat (x);
    pxPerBeat = jlimit (2.0, 200.0, pxPerBeat * factor);
    scrollBeat = jmax (0.0, anchor - (x - (gridArea().getX() + headerW)) / pxPerBeat);
    updateScrollBars();
    repaint();
}

Array<int> PlaylistComp::clipsAlong (Point<float> from, Point<float> to)
{
    // every clip the mouse passed over since the last event (a fast drag skips pixels)
    Array<int> ids;
    const int steps = jmax (1, (int) (from.getDistanceFrom (to) / 3.0f));
    for (int i = 0; i <= steps; ++i)
    {
        int edge = 0;
        if (auto* c = clipAt (from + (to - from) * ((float) i / (float) steps), edge)) ids.addIfNotAlreadyThere (c->id);
    }
    return ids;
}

bool PlaylistComp::toolDown (const MouseEvent& e, Playlist::Clip* under)
{
    using namespace PlaylistTools;
    const auto p = e.position;
    const int track = jlimit (0, jmax (0, (int) arr.tracks.size() - 1), yToTrack (p.y));
    toolVisited.clearQuick();
    toolMoved = false;
    toolClip = -1;
    lastToolPos = p;
    auto begin = [this] { pendingUndo = arr.toXml()->toString(); drag = Drag::Tool; };
    switch (tool)
    {
        case Pencil:
        case Paint:
        {
            if (under != nullptr) { brush = *under; hasBrush = true; return false; }   // on a clip: pick it as the brush, move / trim it as usual
            Playlist::Clip b;
            if (! pickBrush (b))
            {
                if (onHint) onHint ("Nothing to draw with yet: drop a sound on the playlist first (the pencil places copies of the last clip you clicked)");
                return true;
            }
            begin();
            toolBeat = jmax (0.0, snapE (xToBeat (p.x)));
            toolTrack = track;
            selection.clearQuick();
            if (tool == Pencil)
            {
                toolClip = PlaylistTools::place (arr, b, track, toolBeat);
                if (auto* c = arr.find (toolClip)) dragOrig = *c;
                selection.add (toolClip);
            }
            else
                for (int id : PlaylistTools::paint (arr, b, track, toolBeat, toolBeat)) selection.add (id);
            repaint();
            return true;
        }
        case Slice:
            begin();
            toolBeat = snapE (xToBeat (p.x));
            toolTrack = toolTrack2 = track;
            repaint();
            return true;
        case Erase:
            begin();
            if (under != nullptr)
            {
                const int id = under->id;
                if (clipWin != nullptr && (int) clipWin->getProperties()["clip"] == id) clipWin.reset();
                PlaylistTools::erase (arr, Array<int> (id));
                selection.removeAllInstancesOf (id);
            }
            repaint();
            return true;
        case Mute:
            begin();
            toolTarget = under != nullptr ? ! under->mute : true;   // the first clip decides: everything dragged over follows it
            if (under != nullptr) { toolVisited.add (under->id); PlaylistTools::setMute (arr, under->id, toolTarget); }
            repaint();
            return true;
        case Slip:
            if (under == nullptr) return true;   // nothing to slide
            begin();
            toolClip = under->id;
            dragOrig = *under;
            selection.clearQuick();
            selection.add (toolClip);
            brush = *under; hasBrush = true;
            repaint();
            return true;
        default:
            return false;
    }
}

void PlaylistComp::toolDrag (const MouseEvent& e)
{
    using namespace PlaylistTools;
    const auto p = e.position;
    if (p.getDistanceFrom (downPos) > 3.0f) toolMoved = true;
    switch (tool)
    {
        case Pencil:
            if (toolClip >= 0 && toolMoved)
            {
                // drag right to set the length (down to one grid step; Alt = free)
                const int sid = snapBox.getSelectedId();
                const double step = noSnap ? 0.0 : sid == 1 ? (double) arr.beatsPerBar : sid == 2 ? 1.0 : sid == 3 ? 0.5 : sid == 4 ? 0.25 : 0.0;
                const double len = snapE (xToBeat (p.x)) - toolBeat;
                PlaylistTools::setLength (arr, toolClip, dragOrig, jmax (jmax (0.05, step), len));
            }
            break;
        case Paint:
        {
            Playlist::Clip b;
            if (pickBrush (b)) for (int id : PlaylistTools::paint (arr, b, toolTrack, toolBeat, xToBeat (p.x))) selection.add (id);
            break;
        }
        case Slice:
            toolBeat = snapE (xToBeat (p.x));
            toolTrack2 = jlimit (0, jmax (0, (int) arr.tracks.size() - 1), yToTrack (p.y));
            break;
        case Erase:
        {
            auto ids = clipsAlong (lastToolPos, p);
            if (! ids.isEmpty())
            {
                if (clipWin != nullptr && ids.contains ((int) clipWin->getProperties()["clip"])) clipWin.reset();
                PlaylistTools::erase (arr, ids);
                for (int id : ids) selection.removeAllInstancesOf (id);
            }
            break;
        }
        case Mute:
            for (int id : clipsAlong (lastToolPos, p))
                if (! toolVisited.contains (id)) { toolVisited.add (id); PlaylistTools::setMute (arr, id, toolTarget); }
            break;
        case Slip:
            if (toolClip >= 0)
            {
                const double dBeat = (p.x - downPos.x) / pxPerBeat;
                PlaylistTools::slip (arr, toolClip, dragOrig, snapE (dragOrig.startBeat + dBeat) - dragOrig.startBeat);
            }
            break;
        default: break;
    }
    lastToolPos = p;
    repaint();
}

void PlaylistComp::toolUp()
{
    if (tool == PlaylistTools::Slice)
    {
        // cut every clip the line crosses, on the tracks the drag spanned
        const int t0 = jmin (toolTrack, toolTrack2), t1 = jmax (toolTrack, toolTrack2);
        Array<int> hit;
        for (auto& c : arr.clips)
            if (c.track >= t0 && c.track <= t1 && toolBeat > c.startBeat + 0.01 && toolBeat < c.startBeat + c.lengthBeats - 0.01) hit.add (c.id);
        for (int id : hit)
        {
            const int right = PlaylistTools::split (arr, id, toolBeat);
            if (right >= 0 && selection.contains (id)) selection.add (right);
        }
        if (hit.isEmpty() && onHint) onHint ("Slice: click on a clip to cut it at the grid line (Alt = anywhere)");
    }
}

void PlaylistComp::chopClip (int id, double step)
{
    int cur = id;
    for (int guard = 0; guard < 256; ++guard)
    {
        auto* c = arr.find (cur);
        if (c == nullptr) return;
        const double next = (std::floor (c->startBeat / step + 1.0e-6) + 1.0) * step;
        if (next >= c->startBeat + c->lengthBeats - 0.01) return;
        splitClip (cur, next);
        cur = arr.nextId - 1;
        selection.addIfNotAlreadyThere (cur);
    }
}

void PlaylistComp::showClipMenu (int id, Point<float> at)
{
    if (! isSelected (id)) { selection.clearQuick(); selection.add (id); repaint(); }
    auto* c = arr.find (id);
    if (c == nullptr) return;
    const double atBeat = snapE (xToBeat (at.x));
    const Array<int> targets = selection;
    const bool many = targets.size() > 1;

    PopupMenu m;
    m.addSectionHeader (many ? String (targets.size()) + " clips" : c->name);
    m.addItem (1, "Channel settings...  (double-click)");
    m.addItem (2, "Rename...", ! many);
    PopupMenu col;
    for (int i = 0; i < 12; ++i) col.addColouredItem (100 + i, kClipPaletteNames[i], Colour (kClipPalette[i]));
    m.addSubMenu ("Colour", col);
    m.addSeparator();
    m.addItem (3, "Split at cursor", atBeat > c->startBeat + 0.01 && atBeat < c->startBeat + c->lengthBeats - 0.01);
    PopupMenu chop;
    chop.addItem (43, "Into bars");
    chop.addItem (40, "Into beats");
    chop.addItem (41, "Into 1/2 beats");
    chop.addItem (42, "Into 1/4 beats");
    m.addSubMenu ("Chop", chop);
    m.addItem (4, "Make unique  (audio clips are already unique)", false);
    m.addSeparator();
    m.addItem (5, "Mute", true, c->mute);
    PopupMenu fades;
    fades.addItem (60, "No fades");
    fades.addItem (61, "Short in + out (10 ms)");
    fades.addItem (62, "Fade in (1 beat)");
    fades.addItem (63, "Fade out (1 beat)");
    fades.addItem (64, "Fade in + out (1 beat)");
    fades.addItem (65, "Swell in (1 bar)");
    fades.addItem (66, "Long fade out (1 bar)");
    m.addSubMenu ("Fade presets", fades);
    m.addItem (6, "Reverse", true, c->reverse);
    m.addItem (7, "Normalize", true, c->normalize);
    m.addSeparator();
    m.addItem (8, "Open in Play Area", onOpenInPlayArea != nullptr && ! many);
    m.addItem (12, "Vocode to this  (VX Vocode on MIC)", onVocode != nullptr && ! many);
    m.addItem (11, "Add to the Channel Rack", onAddToRack != nullptr);
    m.addItem (13, "Mashup these 2...  (beat-match by BPM)", targets.size() == 2);
    m.addItem (300, "Separate stems...", ! many);   // StemsUi.cpp
    m.addItem (9, "Duplicate  (Ctrl+B)");
    m.addItem (10, "Delete  (Del)");

    m.showMenuAsync (PopupMenu::Options(), [this, id, targets, atBeat] (int r)
    {
        if (r == 0) return;
        auto* clicked = arr.find (id);
        if (clicked == nullptr) return;
        auto forEach = [&] (auto fn) { for (int t : targets) if (auto* x = arr.find (t)) fn (*x); };
        const double spb = arr.secondsPerBeat();
        auto setFades = [&] (double in, double out)
        {
            pushUndo();
            forEach ([&] (Playlist::Clip& x)
            {
                const double len = x.lengthBeats * spb;
                x.fadeInSec = jmin (in, len * 0.5);
                x.fadeOutSec = jmin (out, len - x.fadeInSec);
            });
            changed();
        };
        if (r == 1) openClipSettings (id);
        else if (r == 2)
        {
            auto* aw = new AlertWindow ("Rename clip", "", MessageBoxIconType::NoIcon);
            aw->addTextEditor ("n", clicked->name);
            aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
            aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
            aw->enterModalState (true, ModalCallbackFunction::create ([this, aw, id] (int res)
            {
                if (res != 1) return;
                if (auto* x = arr.find (id)) { pushUndo(); x->name = aw->getTextEditorContents ("n").trim().substring (0, 40); changed(); }
            }), true);
        }
        else if (r >= 100 && r < 112) { pushUndo(); forEach ([r] (Playlist::Clip& x) { x.colour = Colour (kClipPalette[r - 100]); }); changed(); }
        else if (r == 3) { pushUndo(); splitClip (id, atBeat); changed(); }
        else if (r >= 40 && r <= 43)
        {
            const double step = r == 40 ? 1.0 : r == 41 ? 0.5 : r == 42 ? 0.25 : (double) arr.beatsPerBar;
            pushUndo();
            for (int t : targets) chopClip (t, step);
            changed();
        }
        else if (r == 5) { pushUndo(); const bool m2 = ! clicked->mute; forEach ([m2] (Playlist::Clip& x) { x.mute = m2; }); changed(); }
        else if (r == 60) setFades (0.0, 0.0);
        else if (r == 61) setFades (0.01, 0.01);
        else if (r == 62) setFades (spb, 0.0);
        else if (r == 63) setFades (0.0, spb);
        else if (r == 64) setFades (spb, spb);
        else if (r == 65) setFades (spb * arr.beatsPerBar, 0.0);
        else if (r == 66) setFades (0.0, spb * arr.beatsPerBar);
        else if (r == 6) { pushUndo(); const bool on = ! clicked->reverse; forEach ([this, on] (Playlist::Clip& x) { setReverse (x, on); }); changed(); }
        else if (r == 7) { pushUndo(); const bool on = ! clicked->normalize; forEach ([this, on] (Playlist::Clip& x) { setNormalize (x, on); }); changed(); }
        else if (r == 8) { lastOpenedClip = id; if (onOpenInPlayArea) onOpenInPlayArea (clicked->file); }
        else if (r == 12) { if (onVocode) onVocode (clicked->file); }
        else if (r == 11) { if (onAddToRack) forEach ([this] (Playlist::Clip& x) { onAddToRack (x.file); }); }
        else if (r == 13 && targets.size() == 2) MashupUi::open (*this, engine, targets[0], targets[1]);
        else if (r == 300) StemsUi::separateClip (*this, engine, id);
        else if (r == 9) duplicateSelection();
        else if (r == 10) deleteClips (targets);
    });
}

//==============================================================================
void PlaylistComp::mouseDown (const MouseEvent& e)
{
    grabKeyboardFocus();
    auto area = gridArea();
    const auto p = e.position;
    downPos = p;
    drag = Drag::None;
    rulerDragged = false;
    noSnap = e.mods.isAltDown();

    // ruler: click / drag = move the playhead (scrub, heard while playing); Shift+drag = draw a loop region;
    // grab a drawn region's edge to move it. Never a loop by accident.
    if (p.y >= area.getY() && p.y < area.getY() + rulerH && p.x >= area.getX() + headerW)
    {
        drag = Drag::Ruler;
        dragStartBeat = snapE (xToBeat (p.x));
        rulerMode = RulerMode::Scrub;
        if (arr.loopSet && std::abs (p.x - beatToX (arr.loopStart)) <= 5.0f) rulerMode = RulerMode::LoopStart;
        else if (arr.loopSet && std::abs (p.x - beatToX (arr.loopEnd)) <= 5.0f) rulerMode = RulerMode::LoopEnd;
        else if (e.mods.isShiftDown()) rulerMode = RulerMode::NewLoop;
        if (rulerMode == RulerMode::Scrub)
        {
            engine.playlist.setPositionBeats (dragStartBeat);
            repaint();
        }
        else pushUndo();
        return;
    }
    // track header: mute LED / volume / rename
    if (p.x < area.getX() + headerW && p.y > area.getY() + rulerH)
    {
        const int t = yToTrack (p.y);
        if (t < 0 || t >= (int) arr.tracks.size()) return;
        const float y = trackY (t);
        if (e.mods.isPopupMenu())
        {
            PopupMenu m;
            m.addItem (1, arr.tracks[(size_t) t].mute ? "Unmute track" : "Mute track");
            m.addItem (2, "Rename track...");
            m.addItem (4, "Select clips on this track");
            m.addItem (3, "Delete clips on this track");
            m.showMenuAsync ({}, [this, t] (int r)
            {
                auto& tr = arr.tracks[(size_t) t];
                if (r == 1) { tr.mute = ! tr.mute; changed(); }
                else if (r == 2)
                {
                    auto* aw = new AlertWindow ("Rename track", "", MessageBoxIconType::NoIcon);
                    aw->addTextEditor ("n", tr.name);
                    aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
                    aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                    aw->enterModalState (true, ModalCallbackFunction::create ([this, aw, t] (int res)
                    {
                        if (res == 1) { arr.tracks[(size_t) t].name = aw->getTextEditorContents ("n").trim().substring (0, 24); changed(); }
                    }), true);
                }
                else if (r == 3)
                {
                    Array<int> ids;
                    for (auto& c : arr.clips) if (c.track == t) ids.add (c.id);
                    deleteClips (ids);
                }
                else if (r == 4) { selection.clearQuick(); for (auto& c : arr.clips) if (c.track == t) selection.add (c.id); repaint(); }
            });
            return;
        }
        if (p.x < area.getX() + 24 && p.y > y + 4 && p.y < y + trackH - 4) { arr.tracks[(size_t) t].mute = ! arr.tracks[(size_t) t].mute; changed(); return; }
        if (p.y > y + trackH - 16) { drag = Drag::Volume; dragTrack = t; mouseDrag (e); return; }
        return;
    }
    if (! area.contains (p.toInt())) return;

    int edge = 0;
    auto* c = clipAt (p, edge);
    const bool inLanes = p.x >= area.getX() + headerW && p.y >= area.getY() + rulerH;
    if (tool == PlaylistTools::Zoom && inLanes) { zoomAround (p.x, e.mods.isPopupMenu() ? 1.0 / 1.5 : 1.5); return; }   // right-click zooms out
    if (! e.mods.isPopupMenu() && tool != PlaylistTools::Select && inLanes && toolDown (e, c)) return;
    if (e.mods.isPopupMenu())
    {
        if (c != nullptr) { showClipMenu (c->id, p); return; }
        PopupMenu m;
        m.addItem (1, "Undo  (Ctrl+Z)", ! undoStack.empty());
        m.addItem (2, "Redo  (Ctrl+Y)", ! redoStack.empty());
        m.addSeparator();
        m.addItem (3, "Select all  (Ctrl+A)", ! arr.clips.empty());
        m.addItem (4, "Duplicate selection  (Ctrl+B)", ! selection.isEmpty());
        m.addItem (5, "Delete selection  (Del)", ! selection.isEmpty());
        m.showMenuAsync ({}, [this] (int r)
        {
            if (r == 1) undo();
            else if (r == 2) redo();
            else if (r == 3) { selection.clearQuick(); for (auto& x : arr.clips) selection.add (x.id); repaint(); }
            else if (r == 4) duplicateSelection();
            else if (r == 5) deleteClips (selection);
        });
        return;
    }
    if (c == nullptr)
    {
        // empty space: rubber-band select (Shift / Ctrl adds to the selection)
        drag = Drag::Marquee;
        marqueeBase = (e.mods.isShiftDown() || e.mods.isCtrlDown()) ? selection : Array<int>();
        selection = marqueeBase;
        marquee = Rectangle<float> (p, p);
        repaint();
        return;
    }
    if (clipIcon (clipRect (*c)).contains (p)) { showClipMenu (c->id, p); return; }
    if (e.mods.isShiftDown() && edge == 0)
    {
        if (isSelected (c->id)) selection.removeAllInstancesOf (c->id); else selection.add (c->id);
        repaint();
        return;
    }
    if (! isSelected (c->id)) { selection.clearQuick(); selection.add (c->id); }
    pendingUndo = arr.toXml()->toString();

    if (e.mods.isShiftDown() && edge != 0)   // Shift + edge = fade handle
    {
        dragClip = c->id;
        dragOrig = *c;
        drag = edge < 0 ? Drag::FadeIn : Drag::FadeOut;
        repaint();
        return;
    }
    if (e.mods.isCtrlDown() && edge == 0)   // Ctrl+drag copies the selection
    {
        const int clicked = c->id;
        int newClicked = -1;
        std::vector<Playlist::Clip> add;
        for (int id : selection)
            if (auto* s = arr.find (id)) { auto cp = *s; cp.id = arr.nextId++; if (id == clicked) newClicked = cp.id; add.push_back (cp); }
        selection.clearQuick();
        for (auto& a : add) { arr.clips.push_back (a); selection.add (a.id); }
        c = arr.find (newClicked);
        if (c == nullptr) return;
    }
    dragClip = c->id;
    dragOrig = *c;
    brush = *c; hasBrush = true;   // the pencil / paint brush is the last clip clicked
    dragOrigs.clear();
    for (int id : selection) if (auto* s = arr.find (id)) dragOrigs.push_back (*s);
    drag = edge < 0 ? Drag::TrimL : edge > 0 ? Drag::TrimR : Drag::Move;
    repaint();
}

void PlaylistComp::mouseDrag (const MouseEvent& e)
{
    const auto p = e.position;
    noSnap = e.mods.isAltDown();   // Alt = no snap, like FL
    if (drag == Drag::Tool) { toolDrag (e); return; }
    if (drag == Drag::Ruler)
    {
        const double b = jmax (0.0, snapE (xToBeat (p.x)));
        if (rulerMode == RulerMode::Scrub)
        {
            // scrub: the playhead follows the mouse (while playing you hear it jump there)
            engine.playlist.setPositionBeats (b);
            rulerDragged = std::abs (p.x - downPos.x) > 2.0f;
            repaint();
            return;
        }
        if (rulerMode == RulerMode::LoopStart || rulerMode == RulerMode::LoopEnd)
        {
            const double minLen = Playlist::Arrangement::minLoopBeats;
            if (rulerMode == RulerMode::LoopStart) arr.loopStart = jlimit (0.0, arr.loopEnd - minLen, b);
            else arr.loopEnd = jmax (arr.loopStart + minLen, b);
            rulerDragged = true;
            repaint();
            return;
        }
        // Shift+drag: a new loop region (at least a beat)
        const double lo = jmax (0.0, jmin (dragStartBeat, b)), hi = jmax (dragStartBeat, b);
        if (std::abs (p.x - downPos.x) > 8.0f && hi - lo >= Playlist::Arrangement::minLoopBeats)
        {
            rulerDragged = true;
            arr.loopStart = lo;
            arr.loopEnd = hi;
            arr.loopSet = arr.loopOn = true;
            repaint();
        }
        else if (rulerDragged && hi - lo < Playlist::Arrangement::minLoopBeats)
        {
            // dragged back to (almost) nothing: no region, LOOP goes back to the whole song
            rulerDragged = false;
            arr.loopSet = false;
            repaint();
        }
        return;
    }
    if (drag == Drag::Volume && dragTrack >= 0)
    {
        auto area = gridArea();
        const float x0 = (float) area.getX() + 24.0f, w = (float) headerW - 36.0f;
        const float frac = jlimit (0.0f, 1.0f, (p.x - x0) / w);
        arr.tracks[(size_t) dragTrack].gainDb = frac * 46.0f - 40.0f;
        repaint (area.withWidth (headerW));
        return;
    }
    if (drag == Drag::Marquee)
    {
        marquee = Rectangle<float> (downPos, p);
        selection = marqueeBase;
        for (auto& c : arr.clips) if (clipRect (c).intersects (marquee)) selection.addIfNotAlreadyThere (c.id);
        repaint();
        return;
    }
    auto* c = arr.find (dragClip);
    if (c == nullptr) return;
    const double dBeat = (p.x - downPos.x) / pxPerBeat;
    const double spb = arr.secondsPerBeat();
    const double srcPerBeat = spb * c->speed();
    if (drag == Drag::Move && dragOrigs.size() == 1 && ! getLocalBounds().contains (p.toInt()))
    {
        // left the playlist: put the clip back and hand it to the other panes as a drag-and-drop
        for (auto& o : dragOrigs) if (auto* m = arr.find (o.id)) *m = o;
        const auto clipCopy = dragOrigs.front();
        drag = Drag::None;
        pendingUndo = {};
        repaint();
        if (auto* dc = DragAndDropContainer::findParentDragContainerFor (this))
        {
            Image ghost (Image::ARGB, 180, 26, true);
            {
                Graphics gg (ghost);
                gg.setColour (clipCopy.colour.withAlpha (0.85f)); gg.fillRoundedRectangle (0.0f, 0.0f, 180.0f, 26.0f, 3.0f);
                gg.setColour (Colours::black.withAlpha (0.7f)); gg.drawRoundedRectangle (0.5f, 0.5f, 179.0f, 25.0f, 3.0f, 1.0f);
                gg.setColour (Theme::text); gg.setFont (fl (11.5f, true));
                gg.drawFittedText (clipCopy.name, 8, 0, 166, 26, Justification::centredLeft, 1);
            }
            dc->startDragging ("clip:" + String (clipCopy.id) + "|" + clipCopy.file.getFullPathName(), this, ScaledImage (ghost));
        }
        return;
    }
    if (drag == Drag::Move)
    {
        double delta = jmax (0.0, snapE (dragOrig.startBeat + dBeat)) - dragOrig.startBeat;
        int dTrack = yToTrack (p.y) - yToTrack (downPos.y);
        for (auto& o : dragOrigs)   // keep the whole group on the grid
        {
            delta = jmax (delta, -o.startBeat);
            dTrack = jlimit (-o.track, (int) arr.tracks.size() - 1 - o.track, dTrack);
        }
        for (auto& o : dragOrigs)
            if (auto* m = arr.find (o.id)) { m->startBeat = o.startBeat + delta; m->track = o.track + dTrack; }
    }
    else if (drag == Drag::TrimL)
    {
        const double end = dragOrig.startBeat + dragOrig.lengthBeats;
        double ns = snapE (dragOrig.startBeat + dBeat);
        // how far left it may grow: back to the file's start (or, reversed, its end)
        const double room = dragOrig.reverse ? jmax (0.0, dragOrig.fileSeconds - dragOrig.offsetSec - dragOrig.lengthBeats * srcPerBeat) / srcPerBeat
                                             : dragOrig.offsetSec / srcPerBeat;
        ns = jlimit (jmax (0.0, dragOrig.startBeat - (dragOrig.loop ? 1.0e6 : room)), end - 0.05, ns);
        const double delta = ns - dragOrig.startBeat;
        c->startBeat = ns;
        c->lengthBeats = end - ns;
        c->offsetSec = dragOrig.reverse ? dragOrig.offsetSec : jmax (0.0, dragOrig.offsetSec + delta * srcPerBeat);
    }
    else if (drag == Drag::TrimR)
    {
        const double ne = snapE (dragOrig.startBeat + dragOrig.lengthBeats + dBeat);
        double maxLen = 1.0e6;
        if (c->fileSeconds > 0 && ! c->loop)
            maxLen = c->reverse ? (dragOrig.offsetSec + dragOrig.lengthBeats * srcPerBeat) / srcPerBeat
                                : (c->fileSeconds - c->offsetSec) / srcPerBeat;
        c->lengthBeats = jlimit (0.05, jmax (0.05, maxLen), ne - c->startBeat);
        if (c->reverse)   // growing a reversed clip to the right reaches further back into the file
            c->offsetSec = jmax (0.0, dragOrig.offsetSec - (c->lengthBeats - dragOrig.lengthBeats) * srcPerBeat);
    }
    else if (drag == Drag::FadeIn || drag == Drag::FadeOut)
    {
        const auto r = clipRect (*c);
        const double lenSec = c->lengthBeats * spb;
        const double px = drag == Drag::FadeIn ? p.x - r.getX() : r.getRight() - p.x;
        const double sec = jlimit (0.0, lenSec, px / pxPerBeat * spb);
        if (drag == Drag::FadeIn) c->fadeInSec = jmin (sec, lenSec - c->fadeOutSec);
        else c->fadeOutSec = jmin (sec, lenSec - c->fadeInSec);
    }
    repaint();
}

void PlaylistComp::mouseUp (const MouseEvent&)
{
    if (drag == Drag::Tool) toolUp();
    if (drag == Drag::Marquee) { marquee = {}; repaint(); }
    else if (drag == Drag::Volume) changed();
    else if (drag == Drag::Ruler) { if (rulerMode != RulerMode::Scrub) changed(); }
    else if (drag != Drag::None)
    {
        if (pendingUndo.isNotEmpty() && arr.toXml()->toString() != pendingUndo)
        {
            undoStack.push_back (pendingUndo);
            if (undoStack.size() > 40) undoStack.erase (undoStack.begin());
            redoStack.clear();
        }
        changed();
    }
    pendingUndo = {};
    drag = Drag::None;
    dragClip = -1; dragTrack = -1;
    dragOrigs.clear();
    notifySelection();
}

void PlaylistComp::mouseExit (const MouseEvent&)
{
    if (hoverPos.x >= 0.0f) { hoverPos = { -1.0f, -1.0f }; if (tool != PlaylistTools::Select) repaint(); }
}

void PlaylistComp::mouseMove (const MouseEvent& e)
{
    int edge = 0;
    const auto area = gridArea();
    auto* c = area.contains (e.getPosition()) && e.position.x > area.getX() + headerW ? clipAt (e.position, edge) : nullptr;
    noSnap = e.mods.isAltDown();
    // the ruler: arrows on a loop region's edge, otherwise a pointer for moving the playhead
    if (e.position.y >= area.getY() && e.position.y < area.getY() + rulerH && e.position.x >= area.getX() + headerW)
    {
        const bool onEdge = arr.loopSet && (std::abs (e.position.x - beatToX (arr.loopStart)) <= 5.0f || std::abs (e.position.x - beatToX (arr.loopEnd)) <= 5.0f);
        setMouseCursor (onEdge ? MouseCursor::LeftRightResizeCursor : MouseCursor::PointingHandCursor);
        return;
    }
    if (tool != PlaylistTools::Select)
    {
        const bool inLanes = area.contains (e.getPosition()) && e.position.x > area.getX() + headerW && e.position.y > area.getY() + rulerH;
        hoverPos = inLanes ? e.position : Point<float> (-1.0f, -1.0f);
        repaint (area);
        // pencil / paint over a clip pick it up and move it like Select, so they show Select's cursors there
        const bool selectLike = c != nullptr && (tool == PlaylistTools::Pencil || tool == PlaylistTools::Paint);
        if (inLanes && ! selectLike) { setMouseCursor (PlaylistTools::cursor (tool)); return; }
        if (! inLanes) { setMouseCursor (MouseCursor::NormalCursor); return; }
    }
    if (c != nullptr && clipIcon (clipRect (*c)).contains (e.position)) setMouseCursor (MouseCursor::PointingHandCursor);
    else setMouseCursor (c == nullptr ? MouseCursor::NormalCursor
                         : edge != 0 ? (e.mods.isShiftDown() ? MouseCursor::UpDownLeftRightResizeCursor : MouseCursor::LeftRightResizeCursor)
                         : MouseCursor::DraggingHandCursor);
}

void PlaylistComp::mouseDoubleClick (const MouseEvent& e)
{
    auto area = gridArea();
    if (e.position.y >= area.getY() && e.position.y < area.getY() + rulerH && e.position.x >= area.getX() + headerW)
    {
        // double-click the ruler: forget the loop region, LOOP repeats the whole song again
        if (arr.loopSet) { pushUndo(); arr.loopSet = false; changed(); }
        return;
    }
    if (e.position.x >= area.getX() + headerW && e.position.y > area.getY() + rulerH)
    {
        int edge = 0;
        if (auto* c = clipAt (e.position, edge)) openClipSettings (c->id);
        return;
    }
    if (e.position.x < area.getX() + headerW && e.position.y > area.getY() + rulerH)
    {
        const int t = yToTrack (e.position.y);
        if (t < 0 || t >= (int) arr.tracks.size()) return;
        auto* aw = new AlertWindow ("Rename track", "", MessageBoxIconType::NoIcon);
        aw->addTextEditor ("n", arr.tracks[(size_t) t].name);
        aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create ([this, aw, t] (int r)
        {
            if (r == 1) { arr.tracks[(size_t) t].name = aw->getTextEditorContents ("n").trim().substring (0, 24); changed(); }
        }), true);
    }
}

void PlaylistComp::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    const float dy = w.deltaY != 0.0f ? w.deltaY : w.deltaX;
    if (e.mods.isCtrlDown())
    {
        const double anchor = xToBeat (e.position.x);
        pxPerBeat = jlimit (2.0, 200.0, pxPerBeat * (dy > 0 ? 1.18 : 1.0 / 1.18));
        scrollBeat = jmax (0.0, anchor - (e.position.x - (gridArea().getX() + headerW)) / pxPerBeat);
    }
    else if (e.mods.isAltDown())
        trackH = jlimit (24, 120, trackH + (dy > 0 ? 4 : -4));
    else if (e.mods.isShiftDown() || w.deltaX != 0.0f)
        scrollBeat = jmax (0.0, scrollBeat - dy * 60.0 / pxPerBeat);
    else
    {
        const float maxY = jmax (0.0f, (float) arr.tracks.size() * trackH - (gridArea().getHeight() - rulerH));
        scrollY = jlimit (0.0f, maxY, scrollY - dy * 120.0f);
    }
    updateScrollBars();
    repaint();
}

bool PlaylistComp::keyPressed (const KeyPress& k)
{
    // tool keys (FL's letters) only while the playlist itself has the keyboard: never while typing somewhere,
    // in the Play Area's typing keyboard, or when the letter is a pad / global hotkey
    const bool typingKeyboardOn = engine.hotkeys.suspended.load();   // the Play Area's typing keyboard owns the letters
    if (hasKeyboardFocus (true) && ! k.getModifiers().isAnyModifierKeyDown() && ! typingKeyboardOn && ! engine.hotkeys.isCapturing())
    {
        const int t = PlaylistTools::toolForKey (k.getKeyCode());
        auto bareHotkey = [this] (int vk)
        {
            auto bare = [vk] (const Hotkey& h) { return h.vk == vk && ! h.ctrl && ! h.shift && ! h.alt; };
            for (auto& p : engine.soundboard.pads) if (bare (p.hotkey)) return true;
            return bare (engine.micMuteKey) || bare (engine.stopAllKey) || bare (engine.pttKey) || bare (engine.ptmKey) || bare (engine.panicKey);
        };
        if (t >= 0 && ! bareHotkey ((int) CharacterFunctions::toUpperCase ((juce_wchar) k.getKeyCode()))) { setTool (t); return true; }
        if (k == KeyPress::escapeKey && tool != PlaylistTools::Select) { setTool (PlaylistTools::Select); return true; }
    }
    if ((k == KeyPress::deleteKey || k == KeyPress::backspaceKey) && ! selection.isEmpty()) { deleteClips (selection); return true; }
    if (k == KeyPress ('b', ModifierKeys::ctrlModifier, 0)) { duplicateSelection(); return true; }
    if (k == KeyPress ('z', ModifierKeys::ctrlModifier, 0)) { undo(); return true; }
    if (k == KeyPress ('y', ModifierKeys::ctrlModifier, 0) || k == KeyPress ('z', ModifierKeys::ctrlModifier | ModifierKeys::shiftModifier, 0)) { redo(); return true; }
    if (k == KeyPress ('a', ModifierKeys::ctrlModifier, 0)) { selection.clearQuick(); for (auto& c : arr.clips) selection.add (c.id); repaint(); return true; }
    if (k == KeyPress::escapeKey && ! selection.isEmpty()) { selection.clear(); repaint(); return true; }
    return false;
}

static File fileFromDrag (Engine& engine, const var& desc, Colour& colour)
{
    const auto s = desc.toString();
    if (s.startsWith ("file:")) return File (s.fromFirstOccurrenceOf ("file:", false, false));
    if (s.startsWith ("pad:"))
        if (auto* p = engine.soundboard.find (s.fromFirstOccurrenceOf ("pad:", false, false).getIntValue()))
        {
            colour = p->colour.getBrightness() < 0.3f ? p->colour.brighter (0.6f) : p->colour;
            return p->file;
        }
    return {};
}

bool PlaylistComp::isInterestedInDragSource (const SourceDetails& d)
{
    const auto s = d.description.toString();
    return s.startsWith ("file:") || s.startsWith ("pad:");
}

void PlaylistComp::itemDragMove (const SourceDetails& d)
{
    const int t = jlimit (0, (int) arr.tracks.size() - 1, yToTrack ((float) d.localPosition.y));
    const float x = beatToX (snap (xToBeat ((float) d.localPosition.x)));
    dropHint = Rectangle<int> ((int) x, (int) trackY (t), (int) jmax (6.0, pxPerBeat * 2.0), trackH);
    repaint();
}

void PlaylistComp::itemDragExit (const SourceDetails&) { dropHint = {}; repaint(); }

void PlaylistComp::addFileAt (const File& f, Point<int> pos, Colour colour)
{
    if (! f.existsAsFile()) return;
    const int t = jlimit (0, (int) arr.tracks.size() - 1, yToTrack ((float) pos.y));
    const double b = jmax (0.0, snap (xToBeat ((float) pos.x)));
    static const uint32 palette[] = { 0xff4f7d8c, 0xff6b5b95, 0xff88b04b, 0xffc96a3d, 0xff3f8f6f, 0xff9b5a7b, 0xff5a7bb0, 0xffb59a3c };
    if (colour.isTransparent()) colour = Colour (palette[(size_t) (f.getFileName().hashCode() & 0x7fffffff) % 8]);
    arr.addFile (f, t, b, engine.soundboard.formats, colour);
}

void PlaylistComp::itemDropped (const SourceDetails& d)
{
    dropHint = {};
    Colour col = Colours::transparentBlack;
    addFileAt (fileFromDrag (engine, d.description, col), d.localPosition, col);
    changed();
}

void PlaylistComp::filesDropped (const StringArray& files, int x, int y)
{
    int row = 0;
    for (auto& f : files) addFileAt (File (f), { x, y + row++ * trackH }, Colours::transparentBlack);
    changed();
}

//==============================================================================
MiniMixerBar::MiniMixerBar (Engine& e) : engine (e)
{
    expand.setTooltip ("Show the full mixer (F9)");
    expand.getProperties().set ("pill", true);
    expand.onClick = [this] { if (onExpand) onExpand(); };
    micMute.setClickingTogglesState (true);
    micMute.setColour (TextButton::buttonOnColourId, Theme::danger);
    micMute.onClick = [this] { engine.strips[StripMic].mute = micMute.getToggleState(); engine.markDirty(); };
    stopAll.setColour (TextButton::buttonColourId, Theme::danger.darker (0.55f));
    stopAll.setTooltip ("Stop every sound, the Play Area and previews");
    stopAll.onClick = [this] { engine.soundboard.stopAll(); engine.lab.stopAll(); };
    clipBtn.setTooltip ("CLIP THAT: save the last seconds of what you and your friends hear (Ctrl+Shift+C by default)");
    clipBtn.onClick = [this] { if (onClip) onClip(); };
    addAndMakeVisible (expand); addAndMakeVisible (micMute); addAndMakeVisible (stopAll); addAndMakeVisible (clipBtn);
}

void MiniMixerBar::tick()
{
    bool changed = false;
    for (int b = 0; b < NumBuses; ++b)
    {
        // peek at the bus meters without stealing them from the (hidden) full mixer
        const float v = jmax (engine.buses[b].meter.l.load(), engine.buses[b].meter.r.load());
        const float nv = jmax (v, levels[b] * 0.85f);
        if (std::abs (nv - levels[b]) > 0.002f) { levels[b] = nv; changed = true; }
        engine.buses[b].meter.l = 0.0f; engine.buses[b].meter.r = 0.0f;
    }
    const bool m = engine.strips[StripMic].mute.load();
    if (micMute.getToggleState() != m) micMute.setToggleState (m, dontSendNotification);
    {
        // MIC SAFETY: talking while muted -> the key pulses red
        const bool tm = engine.safety.talkingMuted.load();
        if (tm)
        {
            const float ph = 0.5f + 0.5f * std::sin (Time::getMillisecondCounter() * 0.0105f);
            const auto c = Theme::danger.interpolatedWith (Colours::white, 0.4f * ph);
            micMute.setColour (TextButton::buttonOnColourId, c);
            micMute.setColour (TextButton::buttonColourId, c.darker (0.25f));
            micMute.setButtonText (micMute.getWidth() >= 110 ? "YOU'RE MUTED!" : "MUTED!");
        }
        else if (micPulse) { micMute.setColour (TextButton::buttonOnColourId, Theme::danger); micMute.removeColour (TextButton::buttonColourId); micMute.setButtonText ("MIC MUTE"); }
        micPulse = tm;
    }
    if (changed) repaint();
}

void MiniMixerBar::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (3.5f, 2.0f);
    Style::surface (g, r, 10.0f);
    auto m = getLocalBounds().reduced (12, 6);
    m.removeFromLeft (expand.getRight() - getX() + 10);
    m.removeFromRight (getWidth() - clipBtn.getX() + 6);
    const int w = m.getWidth() / NumBuses;
    for (int b = 0; b < NumBuses; ++b)
    {
        auto cell = m.removeFromLeft (w).reduced (6, 2);
        const auto col = b < BusB1 ? Theme::accent : Theme::accent2;
        g.setColour (col);
        g.setFont (fl (12.0f, true));
        g.drawText (engine.buses[b].label, cell.removeFromLeft (26), Justification::centredLeft);
        auto bar = cell.toFloat().withSizeKeepingCentre ((float) cell.getWidth(), 6.0f);
        Style::well (g, bar, 3.0f);
        const float frac = jlimit (0.0f, 1.0f, (Decibels::gainToDecibels (levels[b], -60.0f) + 60.0f) / 66.0f);
        g.setColour (col.withAlpha (0.9f));
        g.fillRoundedRectangle (bar.reduced (1.0f).withWidth ((bar.getWidth() - 2.0f) * frac), 2.0f);
    }
}

void MiniMixerBar::resized()
{
    auto r = getLocalBounds().reduced (12, 4);
    expand.setBounds (r.removeFromLeft (90));
    micMute.setBounds (r.removeFromRight (96));
    r.removeFromRight (4);
    stopAll.setBounds (r.removeFromRight (90));
    r.removeFromRight (4);
    clipBtn.setBounds (r.removeFromRight (64));
}
