#include "Tour.h"
#include "SetupWizard.h"
#include "MainComponent.h"
#include "Anim.h"

using namespace juce;

namespace
{
    template <typename T> std::vector<T*> kids (Component& c)
    {
        std::vector<T*> v;
        for (auto* k : c.getChildren()) if (auto* t = dynamic_cast<T*> (k)) v.push_back (t);
        return v;
    }
    template <typename T> T* kid (Component& c) { auto v = kids<T> (c); return v.empty() ? nullptr : v.front(); }

    Rectangle<int> shownBounds (Component& root, Component* c)
    {
        if (c == nullptr || c->getWidth() < 4 || c->getHeight() < 4) return {};
        for (auto* p = c; p != nullptr && p != &root; p = p->getParentComponent()) if (! p->isVisible()) return {};   // not isShowing(): offscreen snapshots have no peer
        return Guide::boundsIn (root, *c);
    }

    struct StepText { const char* title; const char* body; };
    const StepText texts[TourOverlay::numSteps] = {
        { "Your mic strip",
          "This is your microphone. The fader sets how loud you are, MUTE silences you everywhere, and VOICE adds a built-in preset "
          "(Studio, Radio, Phone, Robot, Demon, Chipmunk). FX opens your plugin chain. Click the device name to switch mics, and Mic channel picks "
          "which input: any channel or pair of your interface, by its own names (an Apollo's Mic/Line 1-8, virtual inputs...)." },
        { "A1  A2  B1  B2",
          "Every strip has four sends. A1 and A2 are what YOU hear (headphones, speakers). B1 is your Discord mic, B2 your game / Chrome mic. "
          "Lit means this strip goes there - so you can hear music without Discord hearing it." },
        { "App channels",
          "Each APP strip captures an app (a game, your browser, Spotify) so it gets its own fader and sends. Click a strip's source to change "
          "what it captures, double-click its name to rename it." },
        { "Master section",
          "The four outputs. B1 plays into \"CABLE Input\" - Discord picks \"CABLE Output\" as its mic. B2 plays into the Steam Streaming Microphone "
          "for games and Chrome (trimmed -30 dB, because that cable adds +30 dB). Click a device to change it." },
        { "HARDWARE OUT",
          "Pick your A1 / A2 devices, the DRIVER (Windows Audio or ASIO) and the BUFFER. With ASIO, click A1 to choose the output pair (monitor, "
          "headphone outs...). If your interface sets its own buffer, BUFFER says \"set by driver\" and opens its control panel. The readout shows "
          "your real delay and any dropouts - click it for fixes. Popping while gaming? BUFFER > Gaming / safe." },
        { "DUCK, ON AIR, CLIP",
          "DUCK lowers the music or game while you talk. The mic key says ON AIR / OFF AIR when you use push-to-talk (set the key in Settings). "
          "CLIP saves the last minute of what you and your friends heard, SCENES recalls whole mixer setups, APPS is a per-app volume mixer." },
        { "MIC FX",
          "Your mic's insert chain, top to bottom. + ADD PLUGIN finds and loads VST / VST3 plugins, + VOXDECK FX adds VoxDeck's own effects (EQ, comp, denoise, tune...) and mic starter presets, PRESETS loads FL / saved chains, INSERT ON switches "
          "the whole chain for quick A/B. MIC / SOUNDS picks which insert you're editing." },
        { "Channel Rack / Pads",
          "Every sound you add lives here, as FL-style rack rows or big pads. Click a pad now to play it - right-click one for a hotkey, volume, "
          "play mode or Bypass Sounds FX." },
        { "Browser",
          "Your project's sounds, Recordings and folders. Click a file to preview it (only you hear it), drag it onto the playlist or the rack, "
          "or double-click to add it to the rack." },
        { "Playlist",
          "Arrange clips on tracks like FL Studio. Space plays, REC records your mic (with FX) straight onto it, double-click a clip for pitch, "
          "fades and reverse." },
        { "Play Area",
          "Chop, pitch and mangle any sound, play it on your computer keyboard, grab the last 10 seconds of your mic or apps, and save the "
          "result as a new pad. F7 opens and closes it." },
        { "Toolbar",
          "Transport and tempo: TAP finds a tempo, METRO clicks along (only you hear it - right-click for options). CPU / RAM / XRUN shows the load "
          "and dropouts. The tray key in the title bar hides VoxDeck while the audio keeps running." },
        { "Your look, your tips",
          "Menu > Appearance switches between Studio and Classic (a Voicemeeter / FL look). Menu > Tips & hints turns any tip, hint or hover "
          "tooltip off - every tip also has HIDE THIS. Safety warnings (talking while muted, feedback) stay on unless you switch them off themselves." },
        { "That's the tour",
          "You can take it again from Menu > Help > Take the tour, and run the setup from Menu > Run setup again. Hover anything for a hint "
          "in the toolbar. Have fun!" } };
}

//==============================================================================
struct TourOverlay::PadListener : public MouseListener
{
    explicit PadListener (TourOverlay& o) : owner (o) {}
    void mouseDown (const MouseEvent& e) override
    {
        if (dynamic_cast<PadComp*> (e.eventComponent) != nullptr || e.eventComponent->findParentComponentOfClass<PadComp>() != nullptr)
            owner.padWasClicked();
    }
    TourOverlay& owner;
};

class TourOverlay::Callout : public Component
{
public:
    explicit Callout (TourOverlay& o) : owner (o)
    {
        back.setTooltip ("Previous step");
        next.setTooltip ("Next step (Enter or the right arrow)");
        skip.setTooltip ("End the tour (Esc)");
        next.setColour (TextButton::buttonOnColourId, Theme::accent);
        next.setToggleState (true, dontSendNotification);
        back.onClick = [this] { owner.goTo (owner.step - 1); };
        next.onClick = [this] { if (owner.step >= numSteps - 1) owner.end (true); else owner.goTo (owner.step + 1); };
        skip.onClick = [this] { owner.end (false); };
        for (auto* b : { &back, &next, &skip }) addAndMakeVisible (b);
    }

    void set (int s, const String& t, const String& b, const String& extra)
    {
        step = s; title = t; body = b; note = extra;
        back.setEnabled (s > 0);
        next.setButtonText (s >= numSteps - 1 ? "FINISH" : "NEXT");
        skip.setVisible (s < numSteps - 1);
        setSize (width, preferredHeight());
        repaint();
    }

    int preferredHeight() const
    {
        return 30 + 30 + textHeight (body, Style::font (13.5f)) + (note.isNotEmpty() ? textHeight (note, Style::font (13.0f, true)) + 8 : 0) + 16 + 34 + 16;
    }

    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (2.0f);
        Style::surface (g, r, 8.0f, Theme::panel2.darker (0.1f), true);
        g.setColour (Theme::accent);
        g.fillRoundedRectangle (r.withHeight (3.0f).reduced (8.0f, 0.0f), 1.5f);
        auto in = getLocalBounds().reduced (18, 14);
        auto top = in.removeFromTop (18);
        Style::engraved (g, "STEP " + String (step + 1) + " / " + String (numSteps), top, Justification::centredLeft, 11.0f, Theme::accent);
        Style::engraved (g, "ESC TO QUIT", top, Justification::centredRight, 9.5f);
        // step dots
        {
            const float dw = 7.0f, gap = 4.0f, total = numSteps * dw + (numSteps - 1) * gap;
            float x = (float) top.getCentreX() - total * 0.5f;
            for (int i = 0; i < numSteps; ++i, x += dw + gap)
            {
                g.setColour (i == step ? Theme::accent : i < step ? Theme::accent.withAlpha (0.4f) : Theme::line);
                g.fillRoundedRectangle (x, (float) top.getCentreY() - 2.0f, dw, 4.0f, 2.0f);
            }
        }
        in.removeFromTop (8);
        g.setColour (Theme::text);
        g.setFont (Style::display (21.0f));
        g.drawText (title, in.removeFromTop (28), Justification::centredLeft);
        in.removeFromTop (6);
        const int bh = textHeight (body, Style::font (13.5f));
        g.setColour (Theme::text.withAlpha (0.82f));
        g.setFont (Style::font (13.5f));
        g.drawFittedText (body, in.removeFromTop (bh), Justification::topLeft, 12, 1.0f);
        if (note.isNotEmpty())
        {
            in.removeFromTop (8);
            g.setColour (Theme::accent2);
            g.setFont (Style::font (13.0f, true));
            g.drawFittedText (note, in.removeFromTop (textHeight (note, Style::font (13.0f, true))), Justification::topLeft, 4, 1.0f);
        }
    }

    void resized() override
    {
        auto row = getLocalBounds().reduced (18, 14).removeFromBottom (32);
        next.setBounds (row.removeFromRight (110));
        row.removeFromRight (8);
        back.setBounds (row.removeFromRight (90));
        skip.setBounds (row.removeFromLeft (100));
    }

    static constexpr int width = 400;

private:
    static int textHeight (const String& s, const Font& f)
    {
        AttributedString as (s);
        as.setFont (f);
        as.setWordWrap (AttributedString::byWord);
        TextLayout tl;
        tl.createLayout (as, (float) (width - 36));
        return (int) std::ceil (tl.getHeight()) + 2;
    }

    TourOverlay& owner;
    int step = 0;
    String title, body, note;
public:
    TextButton back { "BACK" }, next { "NEXT" }, skip { "SKIP TOUR" };
};

//==============================================================================
TourOverlay::TourOverlay (MainComponent& m) : mc (m)
{
    setWantsKeyboardFocus (true);
    callout = std::make_unique<Callout> (*this);
    addAndMakeVisible (*callout);
    padListener = std::make_unique<PadListener> (*this);

    // remember what was open so the tour can put it back
    wasMode = mc.currentMode();
    wasDeck = mc.deckIsOpen();
    wasBrowser = mc.browserIsOn();
    wasDrawer = mc.drawerIsOn();

    mc.addComponentListener (this);
    mc.addAndMakeVisible (this);
    setBounds (mc.getLocalBounds());
    toFront (true);
    t0 = Time::getMillisecondCounterHiRes();
    goTo (0, false);
    ring = ringTarget.isEmpty() ? getLocalBounds().toFloat().withSizeKeepingCentre (10.0f, 10.0f) : ringTarget.expanded (60.0f);   // the ring lands on the first target
    startTimerHz (60);
    if (! Guide::dryRun) grabKeyboardFocus();
}

TourOverlay::~TourOverlay()
{
    stopTimer();
    if (listeningTo != nullptr) listeningTo->removeMouseListener (padListener.get());
    mc.removeComponentListener (this);
}

void TourOverlay::componentMovedOrResized (Component&, bool, bool resizedNow)
{
    if (resizedNow) { setBounds (mc.getLocalBounds()); placeCallout (false); }
}

void TourOverlay::resized() {}

Rectangle<int> TourOverlay::targetNow() const
{
    auto& m = mc;
    auto strips = kids<StripComp> (m);
    auto unite = [&m] (std::initializer_list<Component*> cs)
    {
        Rectangle<int> u;
        for (auto* c : cs) { auto b = shownBounds (m, c); if (! b.isEmpty()) u = u.isEmpty() ? b : u.getUnion (b); }
        return u;
    };
    switch (step)
    {
        case 0: return strips.size() > StripMic ? shownBounds (m, strips[StripMic]) : Rectangle<int>();
        case 1:
        {
            if (strips.size() <= StripMic) return {};
            Rectangle<int> u;
            for (auto* c : strips[StripMic]->getChildren())
                if (auto* b = dynamic_cast<TextButton*> (c))
                    if (StringArray { "A1", "A2", "B1", "B2" }.contains (b->getButtonText()))
                    {
                        auto r = shownBounds (m, b);
                        if (! r.isEmpty()) u = u.isEmpty() ? r : u.getUnion (r);
                    }
            return u.isEmpty() ? shownBounds (m, strips[StripMic]) : u;
        }
        case 2: return strips.size() > StripApp1 + NumApps - 1 ? unite ({ strips[StripApp1], strips[StripApp1 + 1], strips[StripApp1 + 2] }) : Rectangle<int>();
        case 3:
        {
            Rectangle<int> u;
            for (auto* b : kids<BusComp> (m)) { auto r = shownBounds (m, b); if (! r.isEmpty()) u = u.isEmpty() ? r : u.getUnion (r); }
            return u;
        }
        case 4: return shownBounds (m, kid<HwOutComp> (m));
        case 5:
        {
            // the live keys of HARDWARE OUT: DUCK, the mic key (ON AIR / OFF AIR), CLIP, SCENES, APPS
            Rectangle<int> u;
            if (auto* hw = kid<HwOutComp> (m))
                for (auto* c : hw->getChildren())
                    if (auto* b = dynamic_cast<TextButton*> (c))
                        for (auto t : { "DUCK", "MIC MUTE", "ON AIR", "OFF AIR", "CLIP", "SCENES", "APPS" })
                            if (b->getButtonText().startsWith (t)) { auto r = shownBounds (m, b); if (! r.isEmpty()) u = u.isEmpty() ? r : u.getUnion (r); break; }
            return u.isEmpty() ? shownBounds (m, kid<HwOutComp> (m)) : u;
        }
        case 6: return shownBounds (m, kid<ChainComp> (m));
        case 7: return shownBounds (m, kid<BoardComp> (m));
        case 8: return shownBounds (m, kid<BrowserComp> (m));
        case 9: return shownBounds (m, kid<PlaylistComp> (m));
        case 10: return shownBounds (m, kid<PlayAreaComp> (m));
        case 11: return shownBounds (m, kid<ToolbarComp> (m));
        case 12: case 13: if (auto* t = kid<ToolbarComp> (m)) return shownBounds (m, &t->menuBtn); return {};
        default: return {};
    }
}

void TourOverlay::goTo (int s, bool animate)
{
    s = jlimit (0, numSteps - 1, s);
    step = s;
    padClicked = false;
    advanceAt = 0;
    if (listeningTo != nullptr) { listeningTo->removeMouseListener (padListener.get()); listeningTo = nullptr; }

    // open whatever this step points at
    // workspace modes: MIX for the deck, FX for the inserts, BOARD for pads, ARRANGE for the playlist
    if (s <= 5 && mc.currentMode() != ToolbarComp::ModeMix) mc.setMode (ToolbarComp::ModeMix);
    if (s == 6) { if (mc.currentMode() != ToolbarComp::ModeFx) mc.setMode (ToolbarComp::ModeFx); mc.selectFx (StripMic); }
    if (s == padStep)
    {
        if (mc.currentMode() != ToolbarComp::ModeBoard) mc.setMode (ToolbarComp::ModeBoard);
        if (auto* b = kid<BoardComp> (mc)) { b->addMouseListener (padListener.get(), true); listeningTo = b; }
    }
    if (s == 8 && ! mc.browserIsOn()) mc.setPanel (ToolbarComp::PanelBrowser, true);
    if (s == 9 && mc.currentMode() != ToolbarComp::ModeArrange) mc.setMode (ToolbarComp::ModeArrange);
    if (s == 10 && ! mc.drawerIsOn()) mc.openPane (ToolbarComp::ViewPlayArea);
    toFront (false);

    String note;
    if (s == padStep)
    {
        const bool any = ! mc.engine.soundboard.pads.empty();
        note = any ? "Click any pad (or rack row) to continue - or press NEXT." : "No sounds yet: + ADD SOUNDS or drag files in. Press NEXT to go on.";
    }
    callout->set (s, texts[s].title, texts[s].body, note);
    const auto tr = targetNow();
    hasTarget = ! tr.isEmpty();
    ringTarget = tr.toFloat().expanded (6.0f);
    if (! animate || ! Animator::get().enabled) ring = ringTarget;
    placeCallout (animate && Animator::get().enabled);
    repaint();
}

void TourOverlay::placeCallout (bool animate)
{
    const int w = Callout::width, h = callout->getHeight(), m = 14;
    auto area = getLocalBounds().reduced (12);
    auto t = ringTarget.toNearestInt();
    Rectangle<int> c;
    if (! hasTarget) c = Rectangle<int> (w, h).withCentre (area.getCentre());
    else if (t.getRight() + m + w <= area.getRight()) c = { t.getRight() + m, t.getY(), w, h };
    else if (t.getBottom() + m + h <= area.getBottom()) c = { t.getX(), t.getBottom() + m, w, h };
    else if (t.getY() - m - h >= area.getY()) c = { t.getX(), t.getY() - m - h, w, h };
    else if (t.getX() - m - w >= area.getX()) c = { t.getX() - m - w, t.getY(), w, h };
    else c = Rectangle<int> (w, h).withCentre (t.getCentre());   // a huge target: float over its middle
    c = c.constrainedWithin (area);
    calloutTarget = c.toFloat();
    if (! animate || calloutAt.isEmpty()) calloutAt = calloutTarget;
    callout->setBounds (calloutAt.toNearestInt());
}

void TourOverlay::finishAnimation()
{
    ringTarget = targetNow().toFloat().expanded (6.0f);
    hasTarget = ! ringTarget.isEmpty();
    ring = ringTarget;
    placeCallout (false);
    repaint();
}

void TourOverlay::timerCallback()
{
    // follow the target (panes slide), glide the ring and the callout
    const auto tr = targetNow();
    if (! tr.isEmpty())
    {
        const auto nt = tr.toFloat().expanded (6.0f);
        if (nt != ringTarget) { ringTarget = nt; hasTarget = true; placeCallout (true); }
    }
    const auto oldRing = ring;
    const auto oldCallout = calloutAt;
    auto glide = [] (Rectangle<float>& r, Rectangle<float> to)
    {
        const float k = Animator::get().enabled ? 0.2f : 1.0f;
        r = { r.getX() + (to.getX() - r.getX()) * k, r.getY() + (to.getY() - r.getY()) * k,
              r.getWidth() + (to.getWidth() - r.getWidth()) * k, r.getHeight() + (to.getHeight() - r.getHeight()) * k };
        if (std::abs (r.getX() - to.getX()) + std::abs (r.getY() - to.getY()) + std::abs (r.getWidth() - to.getWidth()) + std::abs (r.getHeight() - to.getHeight()) < 0.6f) r = to;
    };
    glide (ring, ringTarget);
    glide (calloutAt, calloutTarget);
    if (calloutAt != oldCallout) callout->setBounds (calloutAt.toNearestInt());
    if (ring != oldRing) repaint();   // the dim hole moved: whole overlay
    else if (Animator::get().enabled && hasTarget) repaint (ring.expanded (26.0f).toNearestInt());   // just the pulsing glow

    if (advanceAt != 0 && Time::getMillisecondCounter() >= advanceAt) { advanceAt = 0; goTo (step + 1); }
}

void TourOverlay::padWasClicked()
{
    if (step != 6 || padClicked) return;
    padClicked = true;
    callout->set (step, texts[step].title, texts[step].body, "Nice - that's a pad. Moving on...");
    placeCallout (true);
    advanceAt = Time::getMillisecondCounter() + 1400;
}

void TourOverlay::paint (Graphics& g)
{
    const float t = (float) ((Time::getMillisecondCounterHiRes() - t0) / 1000.0);
    const float pulse = Animator::get().enabled && ! Guide::dryRun ? 0.5f + 0.5f * std::sin (t * 3.2f) : 0.6f;
    Path dim;
    dim.addRectangle (getLocalBounds().toFloat());
    if (hasTarget)
    {
        dim.addRoundedRectangle (ring, 10.0f);
        dim.setUsingNonZeroWinding (false);
    }
    g.setColour (Colours::black.withAlpha (0.68f));
    g.fillPath (dim);
    if (! hasTarget) return;

    // the glow ring: a soft teal halo, a crisp lit edge, and a slow ripple
    for (int i = 6; i >= 1; --i)
    {
        const float grow = 2.2f * (float) i;
        g.setColour (Theme::accent.withAlpha ((0.05f + 0.04f * pulse) * (7 - i) / 6.0f));
        g.drawRoundedRectangle (ring.expanded (grow), 10.0f + grow, 2.4f);
    }
    g.setColour (Theme::accent.withAlpha (0.85f + 0.15f * pulse));
    g.drawRoundedRectangle (ring, 10.0f, 2.0f);
    g.setColour (Colours::white.withAlpha (0.25f * pulse));
    g.drawRoundedRectangle (ring.reduced (1.5f), 9.0f, 1.0f);
    if (Animator::get().enabled && ! Guide::dryRun)
    {
        const float ph = std::fmod (t * 0.7f, 1.0f);
        g.setColour (Theme::accent.withAlpha (0.35f * (1.0f - ph)));
        g.drawRoundedRectangle (ring.expanded (4.0f + 16.0f * ph), 10.0f + 8.0f * ph, 1.5f);
    }
}

bool TourOverlay::hitTest (int x, int y)
{
    // the spotlit area stays clickable on the pads step; everything else is blocked while the tour runs
    if (step == padStep && hasTarget && ring.contains ((float) x, (float) y)) return false;
    return true;
}

bool TourOverlay::keyPressed (const KeyPress& k)
{
    if (k == KeyPress::escapeKey) { end (false); return true; }
    if (k == KeyPress::returnKey || k == KeyPress::rightKey) { callout->next.triggerClick(); return true; }
    if (k == KeyPress::leftKey) { if (step > 0) goTo (step - 1); return true; }
    return true;
}

void TourOverlay::restorePanes()
{
    // back to the mode, deck, browser and drawer the user had
    if (mc.currentMode() != wasMode) mc.setMode (wasMode);
    if (wasMode != ToolbarComp::ModeMix && mc.deckIsOpen() != wasDeck) mc.setDeckOpen (wasDeck);
    if (mc.browserIsOn() != wasBrowser) mc.setPanel (ToolbarComp::PanelBrowser, wasBrowser);
    if (mc.drawerIsOn() != wasDrawer) mc.showView (ToolbarComp::ViewPlayArea);
}

void TourOverlay::end (bool completed)
{
    stopTimer();
    if (listeningTo != nullptr) { listeningTo->removeMouseListener (padListener.get()); listeningTo = nullptr; }
    restorePanes();
    if (completed || step >= 3) Guide::setTourDone (mc.engine);   // skipping late still counts as seen
    setVisible (false);
    Guide::closeTour();
}

//==============================================================================
// Short tooltips for controls that don't have one yet (only fills empty ones).
void Guide::addMissingTooltips (Component& root)
{
    std::function<void (Component&)> walk = [&walk] (Component& c)
    {
        auto* parent = c.getParentComponent();
        const bool inStrip = c.findParentComponentOfClass<StripComp>() != nullptr;
        const bool inBus = c.findParentComponentOfClass<BusComp>() != nullptr;
        const bool inBoard = c.findParentComponentOfClass<BoardComp>() != nullptr;
        const bool inBrowser = c.findParentComponentOfClass<BrowserComp>() != nullptr;
        if (auto* b = dynamic_cast<Button*> (&c); b != nullptr && b->getTooltip().isEmpty())
        {
            const auto t = b->getButtonText();
            String tip;
            if (t == "MUTE") tip = inBus ? "Mute this output bus" : "Mute this channel on every bus";
            else if (t == "MIC MUTE") tip = "Mute your mic on every bus (set a hotkey in Audio devices & hotkeys)";
            else if (t == "STOP ALL") tip = "Stop every sound that's playing";
            else if (t == "+ ADD SOUNDS") tip = "Add audio files to the channel rack";
            else if (t == "+ ADD PLUGIN") tip = "Add a VST / VST3 plugin to this chain";
            else if (t == "EDIT") tip = "Open this plugin's window";
            else if (t == "X") tip = "Remove this plugin";
            else if (t == "SOUND") tip = "Sound settings";
            if (tip.isNotEmpty()) b->setTooltip (tip);
        }
        else if (auto* s = dynamic_cast<Slider*> (&c); s != nullptr && s->getTooltip().isEmpty())
        {
            if (inStrip) s->setTooltip ("Channel volume - drag, double-click for 0 dB");
            else if (inBus) s->setTooltip ("Output level of this bus - drag, double-click for 0 dB");
            else if (inBoard) s->setTooltip (parent != nullptr && dynamic_cast<PadComp*> (parent) != nullptr ? "Pad volume / pan" : "Pad size");
        }
        else if (auto* cb = dynamic_cast<ComboBox*> (&c); cb != nullptr && cb->getTooltip().isEmpty())
        {
            if (inBoard) cb->setTooltip ("Show all sounds, the playing ones, or one group");
        }
        else if (auto* te = dynamic_cast<TextEditor*> (&c); te != nullptr && te->getTooltip().isEmpty())
        {
            if (inBoard) te->setTooltip ("Search your sounds by name");
            else if (inBrowser) te->setTooltip ("Search every file in the browser");
        }
        for (auto* k : c.getChildren()) walk (*k);
    };
    walk (root);
}
