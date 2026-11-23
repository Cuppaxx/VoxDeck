#include "QuickFxUi.h"
#include "ControlUi.h"
#include "Style.h"

using namespace juce;

namespace
{
    const char* captionFor (int fx)
    {
        switch (fx)
        {
            case QuickFx::Echo:   return "AMOUNT  (level + repeats)";
            case QuickFx::Reverb: return "ROOM  ..  HALL";
            case QuickFx::Pitch:  return "SEMITONES";
            case QuickFx::Pan:    return "LEFT  ..  RIGHT";
            case QuickFx::Behind: return "NEAR  ..  FAR";
            default:              return "";
        }
    }
    // the slider shows the units of the panel: semitones, % (pan -100 left .. +100 right)
    double toSlider (int fx, float a) { return fx == QuickFx::Pitch ? (double) a : (double) a * 100.0; }
    float fromSlider (int fx, double v) { return fx == QuickFx::Pitch ? (float) v : (float) (v / 100.0); }
}

QuickFxPanel::QuickFxPanel (Engine& e) : engine (e), engineAlive (e.alive)
{
    auto& q = engine.quick;
    for (int f = 0; f < QuickFx::NumEffects; ++f)
    {
        auto& r = rows[f];
        r.key.setButtonText (QuickFx::label (f));
        r.key.setClickingTogglesState (true);
        r.key.setToggleState (q.on[f].load(), dontSendNotification);
        r.key.setColour (TextButton::buttonOnColourId, Theme::accent2);
        r.key.setTooltip ("# " + QuickFx::label (f) + "\n" + QuickFx::blurb (f) + "\n~Right-click: Learn MIDI.");
        r.key.onClick = [this, f] { engine.quick.setOn (f, rows[f].key.getToggleState()); engine.markDirty(); };
        ControlUi::tag (r.key, String ("mic.quick.") + QuickFx::key (f));
        addAndMakeVisible (r.key);

        auto& s = r.amount;
        s.setSliderStyle (Slider::LinearHorizontal);
        s.setTextBoxStyle (Slider::TextBoxRight, false, 62, 20);
        if (f == QuickFx::Pitch) s.setRange (-12.0, 12.0, 1.0);
        else if (f == QuickFx::Pan) s.setRange (-100.0, 100.0, 1.0);
        else s.setRange (0.0, 100.0, 1.0);
        s.textFromValueFunction = [f] (double v) { return QuickFx::amountText (f, fromSlider (f, v)); };
        s.valueFromTextFunction = [f] (const String& t)
        {
            const auto tt = t.trim().toUpperCase();
            double v = tt.retainCharacters ("-+0123456789.").getDoubleValue();
            if (f == QuickFx::Pan && tt.startsWith ("L")) v = -std::abs (v);
            return v;
        };
        s.setDoubleClickReturnValue (true, toSlider (f, QuickFx::defaultAmount (f)));
        s.setValue (toSlider (f, q.amount[f].load()), dontSendNotification);
        s.onValueChange = [this, f] { engine.quick.setAmount (f, fromSlider (f, rows[f].amount.getValue())); engine.markDirty(); };
        s.setTooltip (QuickFx::blurb (f) + "  Double-click: default.");
        ControlUi::tag (s, String ("mic.quick.") + QuickFx::key (f) + ".amount");
        addAndMakeVisible (s);

        // quick picks: one tap sets the amount AND switches the effect on
        auto pick = [this, f, &r] (const String& text, float value)
        {
            auto* b = r.picks.add (new TextButton (text));
            b->setTooltip (QuickFx::label (f) + " " + QuickFx::amountText (f, value) + " (switches it on)");
            b->onClick = [this, f, value]
            {
                engine.quick.setAmount (f, value);
                engine.quick.setOn (f, true);
                engine.markDirty();
                sync (true);
            };
            addAndMakeVisible (b);
        };
        if (f == QuickFx::Pitch) { pick ("-12", -12.0f); pick ("-5", -5.0f); pick ("+5", 5.0f); pick ("+12", 12.0f); }
        if (f == QuickFx::Pan) { pick ("L", -1.0f); pick ("C", 0.0f); pick ("R", 1.0f); }

        r.hotkey.setTooltip ("A global hotkey that switches " + QuickFx::label (f) + " on / off (works in games). Esc while picking = none.");
        r.hotkey.onClick = [this, f] { captureKey (rows[f].hotkey, engine.quick.keys[f]); };
        addAndMakeVisible (r.hotkey);
    }
    allOff.setColour (TextButton::buttonColourId, Theme::danger.darker (0.55f));
    allOff.setTooltip ("Switch every quick effect off (the echo / reverb tails ring out).");
    allOff.onClick = [this] { engine.quick.allOff(); engine.markDirty(); sync (true); };
    ControlUi::tag (allOff, "mic.quick.alloff");
    addAndMakeVisible (allOff);
    allOffKey.setTooltip ("A global hotkey for ALL OFF. Esc while picking = none.");
    allOffKey.onClick = [this] { captureKey (allOffKey, engine.quick.allOffKey); };
    addAndMakeVisible (allOffKey);

    note.setFont (Style::font (11.0f));
    note.setColour (Label::textColourId, Theme::dim);
    note.setJustificationType (Justification::topLeft);
    note.setText ("Everyone hears these: Discord (B1), the game mic (B2), recordings, CLIP THAT and your headphones.\n"
                  "PAN and BEHIND are stereo: friends hear them move / come from behind when the B1 device (CABLE) is 2-channel and "
                  "their Discord and headphones are stereo. On a mono speaker you just sound a bit quieter / duller.\n"
                  "PITCH adds a small delay: 12 ms (22 ms for -2 st and lower).", dontSendNotification);
    addAndMakeVisible (note);
    setSize (600, 420);
    sync (true);
    startTimerHz (10);
}

void QuickFxPanel::captureKey (TextButton& b, Hotkey& target)
{
    b.setButtonText ("press a key...");
    Component::SafePointer<QuickFxPanel> safe (this);
    auto* eng = &engine;
    auto* tgt = &target;
    auto alive = engineAlive;
    engine.hotkeys.capture ([safe, eng, tgt, alive] (Hotkey k)
    {
        if (! *alive) return;
        eng->stealHotkey (k);
        *tgt = k;
        eng->rebuildHotkeys();
        eng->markDirty();
        if (safe != nullptr) safe->sync (true);
    });
}

void QuickFxPanel::keyLabel (TextButton& b, const Hotkey& k)
{
    if (b.getButtonText() == "press a key..." && engine.hotkeys.isCapturing()) return;   // still picking
    const String t = k.isSet() ? k.toString() : String ("KEY");
    if (b.getButtonText() != t) b.setButtonText (t);
}

void QuickFxPanel::sync (bool force)
{
    auto& q = engine.quick;
    for (int f = 0; f < QuickFx::NumEffects; ++f)
    {
        auto& r = rows[f];
        if (r.key.getToggleState() != q.on[f].load()) r.key.setToggleState (q.on[f].load(), dontSendNotification);
        const double v = toSlider (f, q.amount[f].load());
        if ((force || ! r.amount.isMouseButtonDown()) && std::abs (r.amount.getValue() - v) > 1.0e-6) r.amount.setValue (v, dontSendNotification);
        keyLabel (r.hotkey, q.keys[f]);
    }
    keyLabel (allOffKey, q.allOffKey);
    allOff.setEnabled (q.any());
}

void QuickFxPanel::timerCallback()
{
    if (! *engineAlive) { stopTimer(); return; }
    sync (false);
}

void QuickFxPanel::paint (Graphics& g)
{
    if (! *engineAlive) return;
    auto r = getLocalBounds().reduced (14);
    Style::engraved (g, "QUICK FX", r.removeFromTop (22), Justification::centredLeft, 13.0f, Theme::text);
    g.setColour (Theme::dim);
    g.setFont (Style::font (11.0f));
    g.drawText ("One tap: an effect on your voice, live. Each key on its own; mix them.", r.removeFromTop (16), Justification::centredLeft);
    g.setFont (Style::font (10.0f, true));
    for (int f = 0; f < QuickFx::NumEffects; ++f)
    {
        const auto& row = rows[f];
        g.setColour (Theme::dim);
        g.drawText (captionFor (f), row.caption, Justification::centredLeft);
        // a little LED under each key's label: lit while the effect is on
        const bool on = engine.quick.on[f].load();
        Style::led (g, Rectangle<float> (7.0f, 7.0f).withCentre ({ (float) row.key.getRight() + 9.0f, (float) row.key.getBounds().getCentreY() }), Theme::accent2, on ? 1.0f : 0.0f);
    }
    g.setColour (Theme::dim);
    g.drawText ("HOTKEY", rows[0].hotkey.getBounds().translated (0, -16).withHeight (12), Justification::centred);
}

void QuickFxPanel::resized()
{
    auto r = getLocalBounds().reduced (14);
    auto top = r.removeFromTop (22);
    allOffKey.setBounds (top.removeFromRight (70).withHeight (22));
    top.removeFromRight (4);
    allOff.setBounds (top.removeFromRight (90).withHeight (22));
    r.removeFromTop (16 + 14);
    for (int f = 0; f < QuickFx::NumEffects; ++f)
    {
        auto& row = rows[f];
        auto line = r.removeFromTop (48);
        r.removeFromTop (6);
        row.key.setBounds (line.removeFromLeft (124));
        line.removeFromLeft (20);   // the LED
        row.hotkey.setBounds (line.removeFromRight (96).withSizeKeepingCentre (96, 28));
        line.removeFromRight (10);
        if (! row.picks.isEmpty())
        {
            const int pw = 38;
            auto pr = line.removeFromRight (row.picks.size() * (pw + 3)).withTrimmedTop (16);
            for (auto* p : row.picks) { p->setBounds (pr.removeFromLeft (pw).withHeight (26)); pr.removeFromLeft (3); }
            line.removeFromRight (6);
        }
        row.caption = line.removeFromTop (14);
        line.removeFromTop (2);
        row.amount.setBounds (line.withHeight (26));
    }
    r.removeFromTop (4);
    note.setBounds (r);
}

void QuickFxPanel::open (Engine& e, Component& from)
{
    CallOutBox::launchAsynchronously (std::make_unique<QuickFxPanel> (e), from.getScreenBounds(), nullptr);
}

Image QuickFxPanel::render (Engine& e, LookAndFeel& lf)
{
    QuickFxPanel p (e);
    p.setLookAndFeel (&lf);
    p.resized();
    auto panel = p.createComponentSnapshot (p.getLocalBounds());
    p.setLookAndFeel (nullptr);
    Image out (Image::ARGB, panel.getWidth(), panel.getHeight(), true);
    {
        Graphics g (out);
        g.fillAll (Theme::panel);
        g.drawImageAt (panel, 0, 0);
    }
    return out;
}

//==============================================================================
void QuickFxLight::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (Colours::black.withAlpha (0.8f));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (Theme::accent2.withAlpha (0.22f));
    g.fillRoundedRectangle (r.reduced (1.0f), r.getHeight() * 0.5f);
    g.setColour (Theme::accent2.withAlpha (0.75f));
    g.drawRoundedRectangle (r.reduced (1.0f), r.getHeight() * 0.5f, 1.0f);
    const float d = r.getHeight() - 6.0f;
    Style::led (g, Rectangle<float> (d, d).withCentre ({ r.getX() + 3.0f + d * 0.5f + 1.0f, r.getCentreY() }), Theme::accent2, 1.0f);
    g.setColour (Theme::accent2.brighter (0.3f));
    g.setFont (Style::font (9.5f, true));
    g.drawText ("QFX", r.withTrimmedLeft (d + 5.0f).toNearestInt(), Justification::centred, false);
}

void QuickFxLight::mouseUp (const MouseEvent& e)
{
    if (e.mouseWasClicked()) QuickFxPanel::open (engine, *this);
}

void QuickFxLight::tick()
{
    int mask = 0;
    for (int f = 0; f < QuickFx::NumEffects; ++f) if (engine.quick.on[f].load()) mask |= 1 << f;
    if (mask == shown) return;
    shown = mask;
    setVisible (mask != 0);
    StringArray on;
    for (int f = 0; f < QuickFx::NumEffects; ++f) if (mask & (1 << f)) on.add (QuickFx::label (f) + " " + QuickFx::amountText (f, engine.quick.amount[f].load()));
    setTooltip ("QUICK FX on: " + on.joinIntoString (", ") + ". Click to change.");
    repaint();
}
