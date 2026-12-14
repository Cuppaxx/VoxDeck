#include "PlayArea.h"
#include "MainComponent.h"   // Theme

using namespace juce;

static bool anyAppOn (Engine& e) { for (auto& a : e.devices.apps) if (a.on) return true; return false; }

static Font paFont (float h, bool bold = false) { return Style::font (h, bold); }

// FL Studio's typing-keyboard-to-piano layout. Semitones relative to the sound's own pitch.
static const struct { int vk; int semi; const char* label; } kTyping[] = {
    { 'Z', -12, "Z" }, { 'S', -11, "S" }, { 'X', -10, "X" }, { 'D', -9, "D" }, { 'C', -8, "C" }, { 'V', -7, "V" },
    { 'G', -6, "G" },  { 'B', -5, "B" },  { 'H', -4, "H" },  { 'N', -3, "N" }, { 'J', -2, "J" }, { 'M', -1, "M" },
    { 'Q', 0, "Q" },   { '2', 1, "2" },   { 'W', 2, "W" },   { '3', 3, "3" },  { 'E', 4, "E" },  { 'R', 5, "R" },
    { '5', 6, "5" },   { 'T', 7, "T" },   { '6', 8, "6" },   { 'Y', 9, "Y" },  { '7', 10, "7" }, { 'U', 11, "U" },
    { 'I', 12, "I" },  { '9', 13, "9" },  { 'O', 14, "O" },  { '0', 15, "0" }, { 'P', 16, "P" },
};
static constexpr int kLowSemi = -12, kHighSemi = 16, kNumSemis = kHighSemi - kLowSemi + 1;

static const char* labelForSemi (int semi)
{
    for (auto& k : kTyping) if (k.semi == semi) return k.label;
    return "";
}

//==============================================================================
struct PlayAreaComp::Knob : public Component
{
    Knob (const String& name, double lo, double hi, double def, std::function<void (float)> set, std::function<String (double)> fmt)
        : setter (std::move (set)), format (std::move (fmt))
    {
        slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        slider.setRange (lo, hi, 0.0);
        slider.setDoubleClickReturnValue (true, def);
        slider.setColour (Slider::rotarySliderFillColourId, Theme::accent);
        slider.setColour (Slider::rotarySliderOutlineColourId, Theme::line);
        slider.setColour (Slider::thumbColourId, Theme::text);
        slider.setValue (def, dontSendNotification);
        slider.onValueChange = [this] { setter ((float) slider.getValue()); value.setText (format (slider.getValue()), dontSendNotification); };
        slider.setTooltip (name + " (double-click to reset)");
        label.setText (name, dontSendNotification);
        label.setJustificationType (Justification::centred);
        label.setFont (paFont (12.0f, true));
        label.setColour (Label::textColourId, Theme::dim);
        value.setJustificationType (Justification::centred);
        value.setFont (paFont (11.5f));
        value.setText (format (def), dontSendNotification);
        addAndMakeVisible (slider); addAndMakeVisible (label); addAndMakeVisible (value);
    }
    void set (double v) { slider.setValue (v, dontSendNotification); value.setText (format (v), dontSendNotification); }
    void resized() override
    {
        auto r = getLocalBounds();
        label.setBounds (r.removeFromTop (15));
        value.setBounds (r.removeFromBottom (15));
        slider.setBounds (r);
    }
    Slider slider;
    Label label, value;
    std::function<void (float)> setter;
    std::function<String (double)> format;
};

//==============================================================================
class PlayAreaComp::WaveView : public Component
{
public:
    explicit WaveView (Lab& l) : lab (l) {}

    void rebuild()
    {
        peaks.clear();
        auto s = lab.getSample();
        if (s == nullptr) { repaint(); return; }
        const int len = s->buf.getNumSamples();
        const int buckets = jmin (3000, len);
        peaks.resize ((size_t) buckets);
        for (int b = 0; b < buckets; ++b)
        {
            const int a = (int) ((int64) b * len / buckets), e = jmax (a + 1, (int) ((int64) (b + 1) * len / buckets));
            float lo = 0, hi = 0;
            for (int c = 0; c < jmin (2, s->buf.getNumChannels()); ++c)
            {
                auto mm = s->buf.findMinMax (c, a, e - a);
                lo = jmin (lo, mm.getStart()); hi = jmax (hi, mm.getEnd());
            }
            peaks[(size_t) b] = { lo, hi };
        }
        lengthSec = len / s->sourceRate;
        repaint();
    }

    void setPlayheads (const std::vector<float>& p)
    {
        if (p == heads) return;
        heads = p; repaint();
    }

    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        Style::well (g, r, 10.0f);
        if (peaks.empty())
        {
            g.setColour (Theme::dim);
            g.setFont (paFont (15.0f));
            g.drawFittedText ("Drop a sound here, LOAD SOUND, right-click a pad > Open in Play Area,\nor GRAB what your mic / apps just played.",
                              getLocalBounds().reduced (20), Justification::centred, 3);
            return;
        }
        const float w = r.getWidth(), h = r.getHeight(), mid = h * 0.5f;
        const float rs = lab.params.regionStart.load(), re = lab.params.regionEnd.load();

        // outside the region is dimmed
        g.setColour (Colours::black.withAlpha (0.35f));
        g.fillRect (0.0f, 0.0f, rs * w, h);
        g.fillRect (re * w, 0.0f, w - re * w, h);

        const int n = (int) peaks.size();
        for (int x = 0; x < (int) w; ++x)
        {
            const int b0 = x * n / (int) w, b1 = jmax (b0 + 1, (x + 1) * n / (int) w);
            float lo = 0, hi = 0;
            for (int b = b0; b < b1 && b < n; ++b) { lo = jmin (lo, peaks[(size_t) b].first); hi = jmax (hi, peaks[(size_t) b].second); }
            const float fx = (float) x / w;
            g.setColour (fx >= rs && fx <= re ? Theme::accent.withAlpha (0.85f) : Theme::dim.withAlpha (0.45f));
            g.drawVerticalLine (x, mid - hi * mid * 0.95f, mid - lo * mid * 0.95f + 1.0f);
        }

        // region handles
        for (float pos : { rs, re })
        {
            const float x = pos * w;
            g.setColour (Theme::accent2);
            g.fillRect (x - 1.0f, 0.0f, 2.0f, h);
            g.fillRoundedRectangle (x - 6.0f, 0.0f, 12.0f, 14.0f, 3.0f);
        }
        // playheads
        g.setColour (Colours::white);
        for (float p : heads) g.fillRect (p * w - 1.0f, 0.0f, 2.0f, h);

        g.setColour (Theme::dim);
        g.setFont (paFont (11.0f));
        g.drawText (String (lengthSec * (re - rs), 2) + " s selected  |  drag the orange handles, double-click for all",
                    getLocalBounds().reduced (8, 4), Justification::bottomRight);
    }

    void mouseDown (const MouseEvent& e) override
    {
        if (peaks.empty()) return;
        const float w = (float) getWidth();
        const float x = (float) e.x / w;
        const float rs = lab.params.regionStart.load(), re = lab.params.regionEnd.load();
        const float grabDist = 8.0f / w;
        if (std::abs (x - rs) < grabDist) dragging = 1;
        else if (std::abs (x - re) < grabDist) dragging = 2;
        else { dragging = 3; anchor = x; }
    }
    void mouseDrag (const MouseEvent& e) override
    {
        const float x = jlimit (0.0f, 1.0f, (float) e.x / (float) getWidth());
        auto& p = lab.params;
        if (dragging == 1) p.regionStart = jmin (x, p.regionEnd.load() - 0.002f);
        else if (dragging == 2) p.regionEnd = jmax (x, p.regionStart.load() + 0.002f);
        else if (dragging == 3 && std::abs (x - anchor) > 0.003f) { p.regionStart = jmin (anchor, x); p.regionEnd = jmax (anchor, x); }
        repaint();
    }
    void mouseUp (const MouseEvent&) override { dragging = 0; }
    void mouseDoubleClick (const MouseEvent&) override { lab.params.regionStart = 0.0f; lab.params.regionEnd = 1.0f; repaint(); }
    void mouseMove (const MouseEvent& e) override
    {
        const float w = (float) getWidth(), x = (float) e.x / w, grabDist = 8.0f / w;
        const bool near = std::abs (x - lab.params.regionStart.load()) < grabDist || std::abs (x - lab.params.regionEnd.load()) < grabDist;
        setMouseCursor (near ? MouseCursor::LeftRightResizeCursor : MouseCursor::IBeamCursor);
    }

private:
    Lab& lab;
    std::vector<std::pair<float, float>> peaks;
    std::vector<float> heads;
    double lengthSec = 0.0;
    int dragging = 0;
    float anchor = 0.0f;
};

//==============================================================================
class PlayAreaComp::Piano : public Component
{
public:
    explicit Piano (PlayAreaComp& o) : owner (o) {}

    bool held[kNumSemis] {};
    std::function<void (int, bool)> onNote; // semi, down

    static bool isBlack (int semi) { const int m = ((semi % 12) + 12) % 12; return m == 1 || m == 3 || m == 6 || m == 8 || m == 10; }

    void layout (std::vector<Rectangle<float>>& rects) const
    {
        rects.assign (kNumSemis, {});
        int whites = 0;
        for (int s = kLowSemi; s <= kHighSemi; ++s) if (! isBlack (s)) ++whites;
        const float ww = (float) getWidth() / (float) whites, h = (float) getHeight();
        int wi = 0;
        for (int s = kLowSemi; s <= kHighSemi; ++s)
        {
            if (! isBlack (s))
            {
                rects[(size_t) (s - kLowSemi)] = { wi * ww, 0.0f, ww, h };
                ++wi;
            }
            else
            {
                rects[(size_t) (s - kLowSemi)] = { wi * ww - ww * 0.32f, 0.0f, ww * 0.64f, h * 0.6f };
            }
        }
    }

    int semiAt (Point<float> p) const
    {
        std::vector<Rectangle<float>> rects; layout (rects);
        for (int s = kLowSemi; s <= kHighSemi; ++s) if (isBlack (s) && rects[(size_t) (s - kLowSemi)].contains (p)) return s;
        for (int s = kLowSemi; s <= kHighSemi; ++s) if (! isBlack (s) && rects[(size_t) (s - kLowSemi)].contains (p)) return s;
        return INT_MIN;
    }

    void paint (Graphics& g) override
    {
        std::vector<Rectangle<float>> rects; layout (rects);
        for (int pass = 0; pass < 2; ++pass)
            for (int s = kLowSemi; s <= kHighSemi; ++s)
            {
                const bool black = isBlack (s);
                if ((pass == 0) == black) continue;
                auto r = rects[(size_t) (s - kLowSemi)].reduced (black ? 0.0f : 1.0f, 0.0f);
                const bool on = held[s - kLowSemi];
                // ivory / ebony keys lit from above; pressed keys glow in the accent colour
                if (on)
                {
                    Style::litFill (g, r, 4.0f, Theme::accent);
                }
                else if (black)
                {
                    g.setColour (Colours::black.withAlpha (0.5f));
                    g.fillRoundedRectangle (r.translated (1.0f, 2.0f), 4.0f);
                    g.setGradientFill (ColourGradient (Theme::tone (Colour (0xff3a404d)), 0.0f, r.getY(), Theme::tone (Colour (0xff0e1015)), 0.0f, r.getBottom(), false));
                    g.fillRoundedRectangle (r, 4.0f);
                    g.setColour (Colours::white.withAlpha (0.12f));
                    g.drawHorizontalLine ((int) r.getBottom() - 6, r.getX() + 3.0f, r.getRight() - 3.0f);
                }
                else
                {
                    const auto top = s == 0 ? Colour (0xffe4fbf8) : Colour (0xfff5f7fa);
                    g.setGradientFill (ColourGradient (top, 0.0f, r.getY(), Colour (0xffc9ced8), 0.0f, r.getBottom(), false));
                    g.fillRoundedRectangle (r, 4.0f);
                    g.setColour (Colours::black.withAlpha (0.35f));
                    g.drawRoundedRectangle (r, 4.0f, 1.0f);
                }
                g.setColour (black ? (on ? Colours::black : Theme::dim) : Colour (0xff6b7282));
                g.setFont (paFont (11.0f, true));
                g.drawText (labelForSemi (s), r.withTrimmedBottom (4.0f), Justification::centredBottom);
                if (s == 0 && ! on)
                {
                    g.setFont (paFont (9.5f));
                    g.drawText ("orig", r.withTrimmedBottom (18.0f), Justification::centredBottom);
                }
            }
    }

    void mouseDown (const MouseEvent& e) override { press (semiAt (e.position)); }
    void mouseDrag (const MouseEvent& e) override { const int s = semiAt (e.position); if (s != current) { release(); press (s); } }
    void mouseUp (const MouseEvent&) override { release(); }

private:
    void press (int s) { if (s == INT_MIN) return; current = s; if (onNote) onNote (s, true); }
    void release() { if (current != INT_MIN && onNote) onNote (current, false); current = INT_MIN; }
    PlayAreaComp& owner;
    int current = INT_MIN;
};

//==============================================================================
// Drives lab.noteOn / noteOff on a dedicated high-resolution timer thread (off the message thread; the Lab's
// note calls only set atomics, so that's safe). Each tick fires any note whose start has passed and releases any
// whose end has passed. The melody has its own length; LOOP MEL restarts it from the top.
class PlayAreaComp::MelodyPlayer : public HighResolutionTimer
{
public:
    explicit MelodyPlayer (Lab& l) : lab (l) {}
    ~MelodyPlayer() override { stop(); }

    void start (const Melody& m, bool loop)
    {
        stop();                       // stopTimer() blocks for any pending callback, so no race on melody
        melody = m;
        looping = loop;
        if (melody.notes.empty()) return;
        state.assign (melody.notes.size(), 0);
        startMs = Time::getMillisecondCounterHiRes();
        running = true;
        startTimer (5);
    }

    void stop()
    {
        stopTimer();
        releaseAll();
        running = false;
    }

    void setLoop (bool l) { looping = l; }
    bool isRunning() const { return running.load(); }

    void hiResTimerCallback() override
    {
        const double t = (Time::getMillisecondCounterHiRes() - startMs) / 1000.0;
        const int n = (int) melody.notes.size();
        for (int i = 0; i < n; ++i)
        {
            const auto& mn = melody.notes[(size_t) i];
            const bool on = t >= mn.startSec && t < mn.startSec + mn.lenSec;
            if (on && ! state[(size_t) i])      { lab.noteOn  (mn.note - 60); state[(size_t) i] = 1; }
            else if (! on && state[(size_t) i]) { lab.noteOff (mn.note - 60); state[(size_t) i] = 0; }
        }
        if (t >= melody.lengthSec + 0.03)
        {
            if (looping.load()) { startMs = Time::getMillisecondCounterHiRes(); for (auto& s : state) s = 0; }
            else { stopTimer(); running = false; }   // all notes already released above
        }
    }

private:
    void releaseAll()
    {
        for (int i = 0; i < (int) state.size(); ++i)
            if (state[(size_t) i]) { lab.noteOff (melody.notes[(size_t) i].note - 60); state[(size_t) i] = 0; }
    }

    Lab& lab;
    Melody melody;
    std::vector<char> state;         // per-note: currently sounding? (timer thread only)
    double startMs = 0.0;
    std::atomic<bool> looping { false }, running { false };
};

//==============================================================================
PlayAreaComp::PlayAreaComp (Engine& e) : engine (e), lab (e.lab)
{
    title.setText ("PLAY AREA", dontSendNotification);
    title.setFont (paFont (15.0f, true));
    nameLabel.setFont (paFont (14.0f, true));
    nameLabel.setColour (Label::textColourId, Theme::accent);
    nameLabel.setMinimumHorizontalScale (0.6f);
    statusLabel.setFont (paFont (12.0f));
    statusLabel.setColour (Label::textColourId, Theme::dim);
    statusLabel.setInterceptsMouseClicks (false, false);
    statusLabel.setColour (Label::backgroundColourId, Theme::bg.withAlpha (0.8f));
    addAndMakeVisible (nameLabel);   // the tab button above already says "PLAY AREA"

    loadBtn.onClick = [this]
    {
        chooser = std::make_unique<FileChooser> ("Load a sound to play with", File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"),
                                                 "*.mp3;*.wav;*.ogg;*.flac;*.m4a;*.aif;*.aiff;*.wma");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& c) { if (c.getResult().existsAsFile()) loadFile (c.getResult()); });
    };
    recMic.setTooltip ("Record your mic (with your voice FX) until you click again");
    recDesk.setTooltip ("Record what your APP strips are playing (game, browser...) until you click again");
    grabMic.setTooltip ("Pull in the last 10 seconds of your mic");
    grabDesk.setTooltip ("Pull in the last 10 seconds of your APP strips (game, browser...)");
    saveBtn.setTooltip ("Render the selection with all current FX to a WAV and add it to the soundboard");
    preview.setTooltip ("On: only you hear the Play Area (A1). Off: it goes out with the SOUNDS strip (A1 + B1).");
    preview.setClickingTogglesState (true);
    preview.setColour (TextButton::buttonOnColourId, Theme::accent2);
    preview.onClick = [this] { lab.previewOnly = preview.getToggleState(); };
    recMic.onClick   = [this] { toggleRecord (Lab::Mic); };
    recDesk.onClick  = [this] { toggleRecord (Lab::Desktop); };
    grabMic.onClick  = [this] { grab (Lab::Mic); };
    grabDesk.onClick = [this] { grab (Lab::Desktop); };
    saveBtn.setColour (TextButton::buttonColourId, Theme::accent.darker (0.45f));
    saveBtn.onClick  = [this] { saveAsPad(); };
    for (auto* b : { &loadBtn, &recMic, &recDesk, &grabMic, &grabDesk, &saveBtn, &preview }) addAndMakeVisible (b);

    playBtn.setColour (TextButton::buttonColourId, Theme::good.darker (0.55f));
    playBtn.onClick = [this] { lab.play(); };
    stopBtn.onClick = [this] { lab.stopAll(); };
    tapeBtn.setTooltip ("Slow everything down to a halt, like a record being stopped");
    tapeBtn.onClick = [this] { lab.tapeStop(); };
    for (auto* b : { &loopBtn, &revBtn, &fullBtn, &keysBtn }) b->setClickingTogglesState (true);
    loopBtn.onClick = [this] { lab.params.loop = loopBtn.getToggleState(); };
    revBtn.onClick  = [this] { lab.params.reverse = revBtn.getToggleState(); };
    fullBtn.setTooltip ("Off: notes stop when you let go (like FL). On: every note plays to the end.");
    fullBtn.onClick = [this] { lab.params.fullLength = fullBtn.getToggleState(); };
    keysBtn.setTooltip ("Play the sound on your computer keyboard like FL: Z S X D C... (low) and Q 2 W 3 E... (high). Pad hotkeys pause while this is on.");
    keysBtn.setColour (TextButton::buttonOnColourId, Theme::accent2);
    keysBtn.onClick = [this] { repaint(); };
    for (auto* b : { &playBtn, &stopBtn, &loopBtn, &revBtn, &tapeBtn, &fullBtn, &keysBtn }) addAndMakeVisible (b);

    const char* presetNames[] = { "CHIPMUNK", "DEMON", "EARRAPE", "UNDERWATER", "ROBOT", "STUTTER", "SLOW-MO", "RESET FX" };
    for (int i = 0; i < 8; ++i)
    {
        auto* b = presets.add (new TextButton (presetNames[i]));
        if (i == 7) b->setColour (TextButton::buttonColourId, Theme::panel2.darker (0.3f));
        b->onClick = [this, i] { applyPreset (i); };
        addAndMakeVisible (b);
    }
    presetMenu.setTooltip ("Effect presets");
    presetMenu.onClick = [this]
    {
        juce::PopupMenu m;
        for (int i = 0; i < presets.size(); ++i) m.addItem (i + 1, presets[i]->getButtonText());
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetMenu), [this] (int r)
        {
            if (r > 0 && r <= presets.size()) presets[r - 1]->triggerClick();
        });
    };
    addChildComponent (presetMenu);

    sendBtn.setTooltip ("Render the current sound with all FX and put it on the playlist at the playhead");
    sendBtn.onClick = [this]
    {
        auto send = [this] (bool replace)
        {
            String err;
            auto f = renderResult (err);
            if (f == File()) { setStatus (err, true); return; }
            if (onSendToPlaylist) onSendToPlaylist (f, sourceClip, replace);
            setStatus (replace ? "Replaced the playlist clip with the edited sound" : "Added to the playlist: " + f.getFileName());
        };
        if (sourceClip < 0) { send (false); return; }
        juce::PopupMenu m;
        m.addItem (1, "Replace the clip it came from");
        m.addItem (2, "Add as a new clip");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&sendBtn), [send] (int r) { if (r > 0) send (r == 1); });
    };
    followBtn.setClickingTogglesState (true);
    followBtn.setTooltip ("The typing keyboard / piano plays whatever channel you select in the Channel Rack");
    grip = std::make_unique<DragGrip> (*this);
    for (auto* c : { (Component*) &sendBtn, (Component*) &followBtn, (Component*) grip.get() }) addAndMakeVisible (c);
    auto pct = [] (double v) { return String (roundToInt (v * 100.0)) + "%"; };
    auto& p = lab.params;
    knobs.add (new Knob ("PITCH", -24, 24, 0, [&p] (float v) { p.pitch = (float) std::round (v); }, [] (double v) { auto s = roundToInt (v); return (s > 0 ? "+" : "") + String (s) + " st"; }));
    knobs.add (new Knob ("SPEED", 0.25, 4.0, 1.0, [&p] (float v) { p.speed = v; }, [] (double v) { return String (v, 2) + "x"; }));
    knobs.getLast()->slider.setSkewFactorFromMidPoint (1.0);
    knobs.add (new Knob ("VOLUME", -30, 12, 0, [&p] (float v) { p.volumeDb = v; }, [] (double v) { return String (v, 1) + " dB"; }));
    knobs.add (new Knob ("DRIVE", 0, 1, 0, [&p] (float v) { p.drive = v; }, pct));
    knobs.add (new Knob ("CRUSH", 0, 1, 0, [&p] (float v) { p.crush = v; }, pct));
    knobs.add (new Knob ("FILTER", -1, 1, 0, [&p] (float v) { p.filter = v; }, [] (double v) { return std::abs (v) < 0.01 ? String ("off") : (v < 0 ? "LP " : "HP ") + String (roundToInt (std::abs (v) * 100.0)) + "%"; }));
    knobs.add (new Knob ("ECHO", 0, 1, 0, [&p] (float v) { p.echo = v; }, pct));
    knobs.add (new Knob ("REVERB", 0, 1, 0, [&p] (float v) { p.reverb = v; }, pct));
    knobs.add (new Knob ("WOBBLE", 0, 1, 0, [&p] (float v) { p.wobble = v; }, pct));
    knobs.add (new Knob ("ROBOT", 0, 1, 0, [&p] (float v) { p.robot = v; }, pct));
    knobs.add (new Knob ("STUTTER", 0, 1, 0, [&p] (float v) { p.stutter = v; }, pct));
    for (auto* k : knobs) addAndMakeVisible (k);

    // MIDI melody: drop or pick a .mid, then play the loaded clip through that tune
    melodyPlayer = std::make_unique<MelodyPlayer> (lab);
    melodyBtn.setTooltip ("Pick a MIDI file (.mid) - the loaded clip then plays through that melody, each note repitched. You can also just drop a .mid onto the Play Area.");
    melodyBtn.onClick = [this]
    {
        chooser = std::make_unique<FileChooser> ("Pick a MIDI melody", File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"), "*.mid;*.midi");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& c) { if (c.getResult().existsAsFile()) loadMelody (c.getResult()); });
    };
    melPlayBtn.setTooltip ("Load a clip, drop a MIDI, then play the clip through that melody");
    melPlayBtn.onClick = [this] { toggleMelody(); };
    melLoopBtn.setClickingTogglesState (true);
    melLoopBtn.setColour (TextButton::buttonOnColourId, Theme::accent2);
    melLoopBtn.setTooltip ("Loop the melody: restart it from the top when it reaches the end");
    melLoopBtn.onClick = [this] { if (melodyPlayer) melodyPlayer->setLoop (melLoopBtn.getToggleState()); };
    melSaveBtn.setColour (TextButton::buttonColourId, Theme::accent.darker (0.45f));
    melSaveBtn.setTooltip ("Bounce the whole melody (the clip played through the tune, with all FX) to a WAV and add it to the soundboard");
    melSaveBtn.onClick = [this] { saveMelodyAsPad(); };
    melNameLabel.setFont (paFont (12.0f));
    melNameLabel.setColour (Label::textColourId, Theme::dim);
    melNameLabel.setMinimumHorizontalScale (0.6f);
    melNameLabel.setText ("drop a .mid to play this clip as a melody", dontSendNotification);
    for (auto* c : { (Component*) &melodyBtn, (Component*) &melPlayBtn, (Component*) &melLoopBtn, (Component*) &melSaveBtn, (Component*) &melNameLabel }) addAndMakeVisible (c);

    wave = std::make_unique<WaveView> (lab);
    addAndMakeVisible (*wave);
    addAndMakeVisible (statusLabel);   // overlays the waveform's top-left corner

    piano = std::make_unique<Piano> (*this);
    piano->onNote = [this] (int s, bool down)
    {
        piano->held[s - kLowSemi] = down;
        if (down) lab.noteOn (s); else lab.noteOff (s);
        piano->repaint();
    };
    addAndMakeVisible (*piano);

    sampleChanged();
    refreshFromParams();
    startTimer (10);
}

PlayAreaComp::~PlayAreaComp()
{
    stopTimer();
    if (melodyPlayer) melodyPlayer->stop();
    engine.hotkeys.suspended = false;
}

void PlayAreaComp::setStatus (const String& s, bool bad)
{
    statusLabel.setText (s, dontSendNotification);
    statusLabel.setColour (Label::textColourId, bad ? Theme::danger : Theme::dim);
}

void PlayAreaComp::sampleChanged()
{
    auto s = lab.getSample();
    nameLabel.setText (s ? s->name + "   (" + String (s->buf.getNumSamples() / s->sourceRate, 1) + " s)" : String ("nothing loaded"), dontSendNotification);
    wave->rebuild();
    updateMelodyUi();   // the melody play button enables once both a clip and a melody are loaded
}

void PlayAreaComp::loadFile (const File& f)
{
    sourceClip = -1;   // a fresh sound; callers that opened a playlist clip set it again
    String err;
    if (lab.loadFile (f, engine.soundboard.formats, err)) { sampleChanged(); setStatus ("Loaded " + f.getFileName()); }
    else setStatus (err, true);
}

void PlayAreaComp::filesDropped (const StringArray& files, int, int)
{
    if (files.isEmpty()) return;
    const File f (files[0]);
    const String ext = f.getFileExtension().toLowerCase();
    if (ext == ".mid" || ext == ".midi") { loadMelody (f); return; }   // a melody, not a new clip
    loadFile (f);
}

void PlayAreaComp::loadMelody (const File& f)
{
    Melody m;
    if (! m.load (f)) { setStatus ("Couldn't read MIDI notes from " + f.getFileName(), true); return; }
    if (melodyPlayer) melodyPlayer->stop();
    melody = m;
    melNameLabel.setText (melody.name + "  (" + String ((int) melody.notes.size()) + " notes, " + String (melody.lengthSec, 1) + " s)", dontSendNotification);
    if (lab.getSample() == nullptr)
    {
        setStatus ("Melody loaded: " + melody.name + " - load a clip, then press the melody play button");
        updateMelodyUi();
    }
    else
    {
        updateMelodyUi();
        toggleMelody();   // a clip is ready: start playing it through the tune at once
    }
}

void PlayAreaComp::toggleMelody()
{
    if (melodyPlayer == nullptr) return;
    if (melodyPlayer->isRunning()) { melodyPlayer->stop(); setStatus ("Melody stopped"); }
    else
    {
        if (lab.getSample() == nullptr) { setStatus ("Load a clip first, then play the melody", true); return; }
        if (melody.notes.empty())       { setStatus ("Drop a MIDI file first (.mid / .midi)", true); return; }
        melodyPlayer->start (melody, melLoopBtn.getToggleState());
        setStatus ("Playing \"" + melody.name + "\" (" + String ((int) melody.notes.size()) + " notes) through this clip");
    }
    updateMelodyUi();
}

void PlayAreaComp::saveMelodyAsPad()
{
    if (lab.getSample() == nullptr) { setStatus ("Load a clip first", true); return; }
    if (melody.notes.empty())       { setStatus ("Drop a MIDI file first (.mid / .midi)", true); return; }
    String err;
    const String base = (melody.name.isNotEmpty() ? melody.name : String ("melody")) + " (melody) " + Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
    auto f = lab.renderMelodyToWav (melody, Playlist::recordingsFolder(), err, base, engine.recorder.format.load());
    if (f == File()) { setStatus (err, true); return; }
    Pad pad;
    pad.name = f.getFileNameWithoutExtension();
    pad.file = f;
    pad.group = "Lab";
    pad.colour = Colour (0xff805ad5);
    engine.soundboard.addPad (pad);
    if (onPadAdded) onPadAdded();
    setStatus ("Bounced melody \"" + pad.name + "\" to the soundboard (group Lab) and Recordings");
    if (onRecordingSaved) onRecordingSaved (f);
}

void PlayAreaComp::updateMelodyUi()
{
    const bool haveMelody = ! melody.notes.empty();
    const bool haveClip   = lab.getSample() != nullptr;
    const bool running    = melodyPlayer != nullptr && melodyPlayer->isRunning();
    melPlayBtn.setEnabled (haveMelody && haveClip);
    melSaveBtn.setEnabled (haveMelody && haveClip);
    melPlayBtn.setButtonText (running ? String::fromUTF8 ("\xe2\x96\xa0") : String::fromUTF8 ("\xe2\x96\xb6"));
    melPlayBtn.setColour (TextButton::buttonColourId, running ? Theme::danger : Theme::good.darker (0.55f));
    lastMelodyRunning = running;
}

void PlayAreaComp::refreshFromParams()
{
    auto& p = lab.params;
    const float vals[] = { p.pitch.load(), p.speed.load(), p.volumeDb.load(), p.drive.load(), p.crush.load(), p.filter.load(),
                           p.echo.load(), p.reverb.load(), p.wobble.load(), p.robot.load(), p.stutter.load() };
    for (int i = 0; i < knobs.size(); ++i) knobs[i]->set (vals[i]);
    loopBtn.setToggleState (p.loop.load(), dontSendNotification);
    revBtn.setToggleState (p.reverse.load(), dontSendNotification);
    fullBtn.setToggleState (p.fullLength.load(), dontSendNotification);
}

void PlayAreaComp::applyPreset (int which)
{
    auto& p = lab.params;
    const bool rev = p.reverse.load(), loop = p.loop.load();
    p.reset();
    p.reverse = rev; p.loop = loop;
    switch (which)
    {
        case 0: p.pitch = 12.0f; break;                                                  // chipmunk
        case 1: p.pitch = -12.0f; p.drive = 0.35f; p.reverb = 0.25f; break;              // demon
        case 2: p.drive = 1.0f; p.crush = 0.35f; p.volumeDb = 6.0f; break;               // earrape
        case 3: p.filter = -0.75f; p.wobble = 0.6f; p.reverb = 0.3f; break;              // underwater
        case 4: p.robot = 0.9f; p.crush = 0.15f; break;                                  // robot
        case 5: p.stutter = 0.6f; break;                                                 // stutter
        case 6: p.speed = 0.5f; p.reverb = 0.3f; break;                                  // slow-mo
        default: break;                                                                  // reset
    }
    refreshFromParams();
}

void PlayAreaComp::toggleRecord (Lab::Source src)
{
    if (lab.isRecording())
    {
        const int was = lab.recordingSource();
        const bool same = was == (int) src;
        auto s = lab.stopRecording();
        if (s != nullptr) { lab.setSample (s); sampleChanged(); saveTake (s, was == Lab::Desktop ? String ("Apps rec") : String ("Mic rec")); }
        else setStatus ("Nothing was recorded (no signal?)", true);
        if (same) return;
    }
    if (src == Lab::Desktop && ! anyAppOn (engine))
    {
        setStatus ("Turn on an APP strip in Settings first (that's where game / browser audio comes from)", true);
        return;
    }
    lab.startRecording (src);
    setStatus (src == Lab::Mic ? "Recording mic... click again to stop" : "Recording app audio... click again to stop");
}

void PlayAreaComp::saveTake (const std::shared_ptr<LabSample>& s, const String& prefix)
{
    const double secs = s->buf.getNumSamples() / s->sourceRate;
    auto f = Playlist::writeTake (Playlist::takeName (prefix), s->buf, s->sourceRate, engine.recorder.format.load());
    if (f == File()) { setStatus ("Couldn't write to Documents\\VoxDeck\\Recordings", true); return; }
    s->file = f;
    setStatus (String (secs, 1) + " s - saved to Recordings: " + f.getFileName());
    if (onRecordingSaved) onRecordingSaved (f);
}

//==============================================================================
// Drag handle: pulls the rendered result out to the playlist or the rack
class PlayAreaComp::DragGrip : public Component, public SettableTooltipClient
{
public:
    explicit DragGrip (PlayAreaComp& o) : owner (o) { setTooltip ("Drag the rendered result onto the playlist or the Channel Rack"); setMouseCursor (MouseCursor::DraggingHandCursor); setRepaintsOnMouseActivity (true); }
    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.5f, 2.0f);
        g.setColour (Colours::black.withAlpha (0.9f)); g.fillRoundedRectangle (r, 2.5f);
        auto f = r.reduced (1.0f);
        g.setGradientFill (ColourGradient (Theme::tone (Colour (0xff3d424a)).brighter (isMouseOver() ? 0.1f : 0.0f), 0.0f, f.getY(), Theme::tone (Colour (0xff24272c)), 0.0f, f.getBottom(), false));
        g.fillRoundedRectangle (f, 2.0f);
        g.setColour (Theme::accent);
        for (int i = 0; i < 3; ++i) for (int k = 0; k < 2; ++k) g.fillEllipse (f.getCentreX() - 6.0f + i * 5.0f, f.getCentreY() - 3.5f + k * 5.0f, 2.2f, 2.2f);
    }
    void mouseDrag (const MouseEvent& e) override
    {
        if (started || e.getDistanceFromDragStart() < 6) return;
        started = true;
        String err;
        auto f = owner.renderResult (err);
        if (f == File()) { owner.setStatus (err, true); return; }
        if (auto* dc = DragAndDropContainer::findParentDragContainerFor (this))
        {
            Image ghost (Image::ARGB, 180, 26, true);
            {
                Graphics g (ghost);
                g.setColour (Colours::black.withAlpha (0.75f)); g.fillRoundedRectangle (0.0f, 0.0f, 180.0f, 26.0f, 3.0f);
                g.setColour (Theme::accent); g.drawRoundedRectangle (0.5f, 0.5f, 179.0f, 25.0f, 3.0f, 1.0f);
                g.setColour (Theme::text); g.setFont (Style::font (11.5f, true));
                g.drawFittedText (f.getFileNameWithoutExtension(), 8, 0, 166, 26, Justification::centredLeft, 1);
            }
            dc->startDragging ("file:" + f.getFullPathName(), this, ScaledImage (ghost));
        }
    }
    void mouseUp (const MouseEvent&) override { started = false; }
private:
    PlayAreaComp& owner;
    bool started = false;
};

bool PlayAreaComp::hasSample() const { return lab.getSample() != nullptr; }

File PlayAreaComp::renderResult (String& err)
{
    auto cur = lab.getSample();
    const String base = (cur != nullptr && cur->name.isNotEmpty() ? cur->name : String ("Play Area")) + " (edit) " + Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
    auto f = lab.renderToWav (Playlist::recordingsFolder(), err, base, engine.recorder.format.load());
    if (f != File() && onRecordingSaved) onRecordingSaved (f);
    return f;
}

void PlayAreaComp::updateSendKey() { resized(); }

bool PlayAreaComp::isInterestedInDragSource (const SourceDetails& d)
{
    const auto s = d.description.toString();
    return (s.startsWith ("file:") || s.startsWith ("pad:") || s.startsWith ("clip:")) && d.sourceComponent.get() != grip.get();
}

void PlayAreaComp::itemDropped (const SourceDetails& d)
{
    dropHot = false;
    const auto s = d.description.toString();
    // "clip:<id>|<path>" comes from the playlist: remember the clip so SEND BACK can replace it
    int clipId = -1;
    File f;
    if (s.startsWith ("clip:")) { clipId = s.fromFirstOccurrenceOf ("clip:", false, false).upToFirstOccurrenceOf ("|", false, false).getIntValue(); f = File (s.fromFirstOccurrenceOf ("|", false, false)); }
    else if (s.startsWith ("file:")) f = File (s.fromFirstOccurrenceOf ("file:", false, false));
    else if (resolveDrop) f = resolveDrop (s);
    if (f.existsAsFile()) { loadFile (f); setSourceClip (clipId); }
    repaint();
}

void PlayAreaComp::paintOverChildren (Graphics& g)
{
    if (! dropHot) return;
    g.setColour (Theme::accent.withAlpha (0.12f));
    g.fillRect (getLocalBounds());
    g.setColour (Theme::accent);
    g.drawRect (getLocalBounds(), 2);
}

void PlayAreaComp::grab (Lab::Source src)
{
    if (src == Lab::Desktop && ! anyAppOn (engine))
    {
        setStatus ("Turn on an APP strip in Settings first (that's where game / browser audio comes from)", true);
        return;
    }
    auto s = lab.grab (src, 10.0);
    if (s == nullptr) { setStatus ("Nothing to grab yet", true); return; }
    lab.setSample (s);
    sampleChanged();
    saveTake (s, src == Lab::Mic ? "Mic grab" : "Apps grab");
}

void PlayAreaComp::saveAsPad()
{
    String err;
    // pad saves live in Recordings too (older ones stay in Documents\VoxDeck\Lab, where their pads point)
    auto cur = lab.getSample();
    const String base = (cur != nullptr && cur->name.isNotEmpty() ? cur->name : String ("Play Area")) + " (pad) " + Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
    auto f = lab.renderToWav (Playlist::recordingsFolder(), err, base, engine.recorder.format.load());
    if (f == File()) { setStatus (err, true); return; }
    Pad pad;
    pad.name = f.getFileNameWithoutExtension();
    pad.file = f;
    pad.group = "Lab";
    pad.colour = Colour (0xff805ad5);
    engine.soundboard.addPad (pad);
    if (onPadAdded) onPadAdded();
    setStatus ("Saved \"" + pad.name + "\" to the soundboard (group Lab) and Recordings");
    if (onRecordingSaved) onRecordingSaved (f);
}

void PlayAreaComp::pollTypingKeyboard()
{
    const bool active = keysBtn.getToggleState() && isShowing() && Process::isForegroundProcess()
                        && dynamic_cast<TextEditor*> (Component::getCurrentlyFocusedComponent()) == nullptr;
    engine.hotkeys.suspended = active;

    for (auto& k : kTyping)
    {
        const int idx = k.semi - kLowSemi;
        const bool down = active && Hotkeys::isDown (k.vk);
        if (down != keyHeld[idx])
        {
            keyHeld[idx] = down;
            piano->held[idx] = down;
            if (down) lab.noteOn (k.semi); else lab.noteOff (k.semi);
            piano->repaint();
        }
    }
}

void PlayAreaComp::visibilityChanged()
{
    if (! isShowing())
    {
        for (auto& k : kTyping)
            if (keyHeld[k.semi - kLowSemi]) { keyHeld[k.semi - kLowSemi] = false; lab.noteOff (k.semi); }
        if (melodyPlayer) melodyPlayer->stop();   // stop the melody + release its notes when the panel hides
        engine.hotkeys.suspended = false;
    }
}

void PlayAreaComp::timerCallback()
{
    if (! isShowing())
    {
        // other tab, minimised or in the tray: release keys, give the hotkeys back, and idle
        visibilityChanged();
        if (engine.hotkeys.suspended.load()) engine.hotkeys.suspended = false;
        if (getTimerInterval() != 200) startTimer (200);
        return;
    }
    if (getTimerInterval() != 10) startTimer (10);
    pollTypingKeyboard();
    if (melodyPlayer != nullptr && melodyPlayer->isRunning() != lastMelodyRunning) updateMelodyUi();   // reflect auto-stop at the end
    if (++tick % 3 != 0) return;

    std::vector<float> heads;
    lab.getPlayheads (heads);
    wave->setPlayheads (heads);

    const bool rec = lab.isRecording();
    const String secs = rec ? " " + String (lab.recordingSeconds(), 1) + "s" : String();
    recMic.setButtonText (rec && lab.recordingSource() == Lab::Mic ? "STOP" + secs : "REC MIC");
    recDesk.setButtonText (rec && lab.recordingSource() == Lab::Desktop ? "STOP" + secs : "REC APPS");
    recMic.setColour (TextButton::buttonColourId, rec && lab.recordingSource() == Lab::Mic ? Theme::danger : Theme::panel2);
    recDesk.setColour (TextButton::buttonColourId, rec && lab.recordingSource() == Lab::Desktop ? Theme::danger : Theme::panel2);
}

void PlayAreaComp::paint (Graphics& g)
{
    Style::surface (g, getLocalBounds().toFloat().reduced (3.5f, 3.0f).withTrimmedBottom (3.0f), 14.0f);
    if (keysBtn.getToggleState() && piano->isVisible())
    {
        g.setColour (Theme::accent2);
        g.setFont (paFont (11.5f, true));
        g.drawText ("TYPING KEYBOARD ON - pad hotkeys paused", piano->getBounds().translated (0, -16).withHeight (14), Justification::centredRight);
    }
}

void PlayAreaComp::resized()
{
    auto r = getLocalBounds().reduced (10, 8);

    // top row: keys share whatever width there is (names shorten when it's tight), never dropped
    auto top = r.removeFromTop (30);
    const bool tight = top.getWidth() < 860;
    grabDesk.setButtonText (tight ? "GRAB APPS" : "GRAB APPS 10s");
    grabMic.setButtonText (tight ? "GRAB MIC" : "GRAB MIC 10s");
    preview.setButtonText (tight ? "PREVIEW" : "PREVIEW (ONLY ME)");
    loadBtn.setButtonText (tight ? "LOAD" : "LOAD SOUND");
    {
        struct Item { juce::Component* c; int w; };
        sendBtn.setButtonText (sourceClip >= 0 ? (tight ? "SEND BACK" : String::fromUTF8 ("SEND BACK \xe2\x96\xbe")) : (tight ? "TO PLAYLIST" : "ADD TO PLAYLIST"));
        const Item items[] = { { &loadBtn, 104 }, { &recMic, 90 }, { &recDesk, 100 }, { &grabMic, 112 }, { &grabDesk, 128 }, { &saveBtn, 110 }, { &sendBtn, 130 }, { grip.get(), 54 }, { &preview, 150 } };
        int want = 0; for (auto& it : items) want += it.w + 4;
        const float k = juce::jmin (1.0f, (float) (top.getWidth() - (tight ? 0 : 160)) / (float) want);
        auto right = top;
        for (int i = (int) std::size (items) - 1; i >= 0; --i)
        {
            items[i].c->setBounds (right.removeFromRight (juce::roundToInt (items[i].w * k)));
            right.removeFromRight (4);
        }
        nameLabel.setVisible (! tight);
        nameLabel.setBounds (right);
    }

    r.removeFromTop (6);

    // MIDI-melody row: MELODY | play/stop | loop | melody-name | MELODY -> PAD
    {
        auto mel = r.removeFromTop (26);
        melodyBtn.setBounds (mel.removeFromLeft (tight ? 72 : 90));
        mel.removeFromLeft (4);
        melPlayBtn.setBounds (mel.removeFromLeft (40));
        mel.removeFromLeft (4);
        melLoopBtn.setBounds (mel.removeFromLeft (tight ? 56 : 74));
        mel.removeFromLeft (8);
        melSaveBtn.setButtonText (tight ? String::fromUTF8 ("MEL \xe2\x86\x92 PAD") : String::fromUTF8 ("MELODY \xe2\x86\x92 PAD"));
        melSaveBtn.setBounds (mel.removeFromRight (tight ? 100 : 136));
        mel.removeFromRight (8);
        melNameLabel.setBounds (mel);
        r.removeFromTop (6);
    }

    // knobs + piano. A short drawer (the usual case with the mixer and playlist showing) puts them side by side,
    // so the waveform keeps real room; a tall one stacks them full width.
    // Whatever the size, the waveform and the transport row always keep their room; the piano is the first thing to go
    // (the typing keyboard still plays without it).
    const int nk = knobs.size();
    const int avail = r.getHeight(), transportH = 36, minWave = 64;
    const bool sideBySide = avail < 400 && r.getWidth() >= nk * 50 + 14 + 340;
    Rectangle<int> knobRow, pianoArea;
    bool showPiano = true;
    if (sideBySide)
    {
        const int bh = jlimit (60, 112, jmin (jmax (84, avail * 36 / 100), avail - transportH - minWave - 8));
        auto bottom = r.removeFromBottom (bh);
        r.removeFromBottom (8);
        const int kw = jlimit (50, 74, (bottom.getWidth() - 14 - 560) / nk);
        knobRow = bottom.removeFromLeft (kw * nk);
        bottom.removeFromLeft (14);
        pianoArea = bottom.withTrimmedTop (16);   // the "typing keyboard on" note sits just above the keys
    }
    else
    {
        const int pianoH = jlimit (54, 80, avail / 6);
        showPiano = avail - transportH - minWave - 92 - 6 >= pianoH + 18;
        if (showPiano) { pianoArea = r.removeFromBottom (pianoH); r.removeFromBottom (18); }
        knobRow = r.removeFromBottom (jlimit (64, 92, avail - transportH - minWave - 6));
        r.removeFromBottom (6);
    }
    piano->setVisible (showPiano);
    auto transport = r.removeFromBottom (30);
    r.removeFromBottom (6);

    wave->setBounds (r);
    statusLabel.setBounds (r.getX() + 6, r.getY() + 4, jmin (r.getWidth() - 12, 520), 18);

    // transport keys sized to their names (short names when it's tight), then the preset keys if they all fit
    // at their natural width, else one PRESETS menu key. Nothing gets squeezed until the text touches the edges.
    const auto keyFont = Style::font (13.5f, true);
    auto textW = [&] (const TextButton& b) { return roundToInt (GlyphArrangement::getStringWidth (keyFont, b.getButtonText())) + 24; };
    TextButton* tkeys[] = { &playBtn, &stopBtn, &loopBtn, &revBtn, &tapeBtn, &fullBtn, &keysBtn, &followBtn };
    auto shortNames = [&] (bool s)
    {
        revBtn.setButtonText (s ? "REV" : "REVERSE");
        tapeBtn.setButtonText (s ? "TAPE" : "TAPE STOP");
        fullBtn.setButtonText (s ? "FULL" : "FULL LENGTH");
        keysBtn.setButtonText (s ? "KEYBOARD" : "TYPING KEYBOARD");
        followBtn.setButtonText (s ? "FOLLOW" : "FOLLOW RACK");
    };
    auto keysWidth = [&] { int w = 0; for (auto* b : tkeys) w += textW (*b) + 4; return w + 8; };
    int presetsWidth = 0;
    for (auto* b : presets) presetsWidth += textW (*b) + 4;

    shortNames (false);
    if (keysWidth() + presetsWidth > transport.getWidth()) shortNames (true);
    const bool roomForPresets = keysWidth() + presetsWidth <= transport.getWidth();
    const int menuW = textW (presetMenu);
    const float k = jmin (1.0f, (float) (transport.getWidth() - (roomForPresets ? presetsWidth : menuW + 10)) / (float) keysWidth());
    for (auto* b : tkeys)
    {
        b->setBounds (transport.removeFromLeft (roundToInt (textW (*b) * k)));
        transport.removeFromLeft (b == &followBtn ? 12 : 4);
    }
    presetMenu.setVisible (! roomForPresets);
    for (auto* b : presets) b->setVisible (roomForPresets);
    if (roomForPresets)
    {
        // spare room is shared out, a little each, so the group reads as one row of equal-feeling keys
        const int extra = jmin (28, jmax (0, transport.getWidth() - presetsWidth) / presets.size());
        for (auto* b : presets) { b->setBounds (transport.removeFromLeft (textW (*b) + extra)); transport.removeFromLeft (4); }
    }
    else presetMenu.setBounds (transport.removeFromLeft (jmin (menuW + 10, transport.getWidth())));

    const int kw = knobRow.getWidth() / jmax (1, nk);
    for (auto* kn : knobs) kn->setBounds (knobRow.removeFromLeft (kw).reduced (sideBySide ? 2 : 4, 0));

    piano->setBounds (pianoArea);
}