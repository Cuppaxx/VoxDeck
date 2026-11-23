#include "ExtrasUi.h"

using namespace juce;

//==============================================================================
CoachChip::CoachChip()
{
    fix.setColour (TextButton::buttonColourId, Theme::accent.darker (0.25f));
    fix.onClick = [this] { auto h = hint; hide(); if (onFix) onFix (h); };
    close.onClick = [this] { hide(); };
    close.setTooltip ("Dismiss");
    hideKind.setTooltip ("Don't show this hint again (Menu > Tips & hints > Reset brings it back)");
    hideKind.onClick = [this] { auto h = hint; hide(); if (onHideForGood) onHideForGood (h); };
    tipsLink.setTooltip ("Settings > Tips & hints");
    tipsLink.onClick = [this] { hide(); if (onTips) onTips(); };
    addAndMakeVisible (fix);
    addAndMakeVisible (close);
    addAndMakeVisible (hideKind);
    addAndMakeVisible (tipsLink);
    setVisible (false);
}

void CoachChip::show (const CoachHint& h, double seconds)
{
    hint = h;
    hold = seconds;
    shownAt = Time::getMillisecondCounterHiRes();
    fix.setButtonText (h.fixLabel);
    fix.setVisible (h.fix != CoachHint::NoFix);
    place();
    resized();
    setVisible (true);
    toFront (false);
    repaint();
}

void CoachChip::place()
{
    auto* p = getParentComponent();
    if (p == nullptr) return;
    const auto f = Style::font (12.5f, true);
    const int fixW = hint.fix != CoachHint::NoFix ? (int) GlyphArrangement::getStringWidth (Style::font (11.5f, true), hint.fixLabel) + 28 : 0;
    const int textW = (int) GlyphArrangement::getStringWidth (f, hint.text) + 44;
    const int w = jmin (p->getWidth() - 24, textW + fixW + 40 + 2 * 76);   // + HIDE THIS / TIPS...
    setBounds (Rectangle<int> (jmax (260, w), 40).withCentre ({ p->getWidth() / 2, p->getHeight() - 94 }));
}

void CoachChip::tick()
{
    if (! isVisible()) return;
    const double age = (Time::getMillisecondCounterHiRes() - shownAt) / 1000.0;
    if (age > hold) hide();
}

void CoachChip::resized()
{
    auto r = getLocalBounds().reduced (10, 6);
    close.setBounds (r.removeFromRight (24));
    r.removeFromRight (4);
    tipsLink.setBounds (r.removeFromRight (64));
    r.removeFromRight (4);
    hideKind.setBounds (r.removeFromRight (76));
    r.removeFromRight (6);
    if (fix.isVisible()) fix.setBounds (r.removeFromRight ((int) GlyphArrangement::getStringWidth (Style::font (11.5f, true), hint.fixLabel) + 28));
}

void CoachChip::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const auto col = hint.kind == CoachHint::TooQuiet ? Theme::accent2 : Theme::danger;
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r.translated (0.0f, 2.0f), r.getHeight() * 0.5f);
    g.setGradientFill (ColourGradient (Theme::tone (Colour (0xf4262a30)), 0.0f, r.getY(), Theme::tone (Colour (0xf4121417)), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (col.withAlpha (0.6f));
    g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.5f, 1.0f);
    Style::led (g, Rectangle<float> (9.0f, 9.0f).withCentre ({ r.getX() + 18.0f, r.getCentreY() }), col, 1.0f);
    g.setColour (Theme::text);
    g.setFont (Style::font (12.5f, true));
    const int rightEdge = fix.isVisible() ? fix.getX() : hideKind.getX();
    g.drawFittedText (hint.text, Rectangle<int> (30, 2, jmax (10, rightEdge - 38), getHeight() - 4), Justification::centredLeft, 2, 0.9f);
}

//==============================================================================
// CLIP THAT panel
ClipPanel::ClipPanel (Engine& e, std::function<void()> clipNowFn, std::function<void()> folderFn)
    : engine (e), clipNow (std::move (clipNowFn)), openFolder (std::move (folderFn))
{
    engineAlive = e.alive;
    auto& c = engine.clip;
    on.setClickingTogglesState (true);
    on.setToggleState (c.on.load(), dontSendNotification);
    on.setColour (TextButton::buttonOnColourId, Theme::accent);
    on.setTooltip ("The replay buffer. Off frees its memory.");
    on.onClick = [this] { engine.clip.on = on.getToggleState(); reconfigure(); };
    addAndMakeVisible (on);

    const int secs[3] = { 30, 60, 120 };
    for (int i = 0; i < 3; ++i)
    {
        len[i].setButtonText (String (secs[i]) + " s");
        len[i].setClickingTogglesState (true);
        len[i].setRadioGroupId (4711);
        len[i].setToggleState (c.seconds.load() == secs[i], dontSendNotification);
        len[i].setColour (TextButton::buttonOnColourId, Theme::accent);
        len[i].onClick = [this, i, secs] { engine.clip.seconds = secs[i]; reconfigure(); };
        addAndMakeVisible (len[i]);
    }
    friends.addItem ("Auto: the strip named DISCORD", 1);
    friends.addItem ("None: only B1 (you)", 2);
    for (int a = 0; a < NumApps; ++a) friends.addItem ("Strip " + engine.strips[StripApp1 + a].label, 10 + a);
    const int fs = c.friendsStrip.load();
    friends.setSelectedId (fs == -1 ? 1 : fs == -2 ? 2 : 10 + (fs - StripApp1), dontSendNotification);
    friends.onChange = [this]
    {
        const int id = friends.getSelectedId();
        engine.clip.friendsStrip = id == 1 ? -1 : id == 2 ? -2 : StripApp1 + (id - 10);
        reconfigure();
    };
    addAndMakeVisible (friends);
    stems.setClickingTogglesState (true);
    stems.setButtonText ("ALSO SAVE STEMS  (you and friends on their own)");
    stems.setToggleState (c.stems.load(), dontSendNotification);
    stems.setColour (TextButton::buttonOnColourId, Theme::accent2);
    stems.onClick = [this] { engine.clip.stems = stems.getToggleState(); engine.markDirty(); };
    addAndMakeVisible (stems);
    key.setButtonText (c.key.isSet() ? c.key.toString() : "click, then press a key");
    key.setTooltip ("Global hotkey: works while a game has focus. Esc = none.");
    key.onClick = [this]
    {
        key.setButtonText ("press a key... (Esc = none)");
        Component::SafePointer<ClipPanel> safe (this);
        auto* eng = &engine;
        engine.hotkeys.capture ([safe, eng] (Hotkey k)
        {
            eng->stealHotkey (k);
            eng->clip.key = k;
            eng->rebuildHotkeys();
            eng->markDirty();
            if (safe != nullptr) safe->key.setButtonText (k.isSet() ? k.toString() : "click, then press a key");
        });
    };
    addAndMakeVisible (key);
    readout.setFont (Style::font (11.5f));
    readout.setColour (Label::textColourId, Theme::dim);
    readout.setJustificationType (Justification::topLeft);
    addAndMakeVisible (readout);
    now.setColour (TextButton::buttonColourId, Theme::accent.darker (0.3f));
    now.onClick = [this] { if (clipNow) clipNow(); };
    folder.onClick = [this] { if (openFolder) openFolder(); };
    addAndMakeVisible (now);
    addAndMakeVisible (folder);
    setSize (400, 304);
    updateReadout();
    startTimerHz (3);
}

void ClipPanel::reconfigure()
{
    StringArray labels;
    for (int a = 0; a < NumApps; ++a) labels.add (engine.strips[StripApp1 + a].label);
    engine.clip.resolveFriends (labels, StripApp1);
    engine.clip.configure (engine.clip.sampleRate());
    engine.markDirty();
    updateReadout();
    repaint();
}

void ClipPanel::updateReadout()
{
    auto& c = engine.clip;
    String t;
    if (! c.on.load()) t = "Off: nothing is being kept in memory.";
    else
    {
        const int fs = c.friendsResolved.load();
        t << roundToInt (c.megabytes()) << " MB of memory, fixed ("
          << (fs >= 0 ? "B1 + " + engine.strips[fs].label : String ("B1 only")) << ", stereo, " << String (c.sampleRate() / 1000.0, 1) << " kHz).\n"
          << roundToInt (c.bufferedSeconds()) << " of " << c.seconds.load() << " s filled. Saved as \"Clip <date time>\" in Documents\\VoxDeck\\Recordings.";
    }
    if (readout.getText() != t) readout.setText (t, dontSendNotification);
}

void ClipPanel::paint (Graphics& g)
{
    auto r = getLocalBounds().reduced (14);
    Style::engraved (g, "CLIP THAT", r.removeFromTop (22), Justification::centredLeft, 13.0f, Theme::text);
    g.setColour (Theme::dim);
    g.setFont (Style::font (11.0f));
    g.drawText ("Saves the last seconds of what you and your friends hear.", r.removeFromTop (16), Justification::centredLeft);
    g.setFont (Style::font (10.5f, true));
    g.drawText ("SAVE THE LAST", len[0].getBounds().translated (0, -14).withHeight (12).withWidth (160), Justification::centredLeft);
    g.drawText ("FRIENDS (MIXED IN WITH B1)", friends.getBounds().translated (0, -14).withHeight (12), Justification::centredLeft);
    g.drawText ("HOTKEY", key.getBounds().translated (-62, 0).withWidth (58), Justification::centredLeft);
}

void ClipPanel::resized()
{
    auto r = getLocalBounds().reduced (14);
    on.setBounds (r.removeFromTop (22).removeFromRight (64));
    r.removeFromTop (16);
    r.removeFromTop (16);
    auto lr = r.removeFromTop (28);
    const int w = (lr.getWidth() - 8) / 3;
    for (int i = 0; i < 3; ++i) { len[i].setBounds (lr.removeFromLeft (w)); lr.removeFromLeft (4); }
    r.removeFromTop (18);
    friends.setBounds (r.removeFromTop (26));
    r.removeFromTop (8);
    stems.setBounds (r.removeFromTop (26));
    r.removeFromTop (8);
    auto kr = r.removeFromTop (26);
    kr.removeFromLeft (62);
    key.setBounds (kr);
    r.removeFromTop (8);
    readout.setBounds (r.removeFromTop (54));
    auto br = r.removeFromBottom (30);
    now.setBounds (br.removeFromLeft (150));
    br.removeFromLeft (8);
    folder.setBounds (br);
}

//==============================================================================
// SCENES panel
ScenesPanel::Row::Row (ScenesPanel& o, int sceneId) : owner (o), id (sceneId)
{
    auto* sc = owner.engine.scenes.find (id);
    recall.setButtonText (sc != nullptr ? sc->name : String());
    recall.setClickingTogglesState (false);
    recall.setToggleState (owner.engine.scenes.currentId == id, dontSendNotification);
    recall.setColour (TextButton::buttonOnColourId, Theme::accent);
    recall.setTooltip ("Recall this scene: faders crossfade, the rest switches.");
    recall.onClick = [this] { owner.engine.scenes.recall (id); owner.rebuild(); };
    keyBtn.setButtonText (sc != nullptr && sc->key.isSet() ? sc->key.toString() : "KEY");
    keyBtn.setTooltip ("A global hotkey that recalls this scene (works in games). Esc = none.");
    keyBtn.onClick = [this]
    {
        keyBtn.setButtonText ("press a key...");
        Component::SafePointer<ScenesPanel> safe (&owner);
        auto* e = &owner.engine; const int sid = id;
        owner.engine.hotkeys.capture ([safe, e, sid] (Hotkey k)
        {
            e->stealHotkey (k);
            e->scenes.setKey (sid, k);
            if (safe != nullptr) { safe->rebuild(); if (safe->changed) safe->changed(); }
        });
    };
    update.setTooltip ("Overwrite this scene with the mixer as it is now.");
    update.onClick = [this] { owner.engine.scenes.update (id); owner.rebuild(); if (owner.changed) owner.changed(); };
    rename.onClick = [this]
    {
        Component::SafePointer<ScenesPanel> safe (&owner); const int sid = id;
        auto* sc2 = owner.engine.scenes.find (id);
        owner.askName ("Rename scene", sc2 != nullptr ? sc2->name : String(), [safe, sid] (const String& n)
        {
            if (safe == nullptr) return;
            safe->engine.scenes.rename (sid, n); safe->rebuild(); if (safe->changed) safe->changed();
        });
    };
    del.setTooltip ("Delete this scene");
    del.setColour (TextButton::buttonColourId, Theme::danger.darker (0.6f));
    del.onClick = [this]
    {
        Component::SafePointer<ScenesPanel> safe (&owner); const int sid = id;
        auto* sc2 = owner.engine.scenes.find (id);
        AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Delete scene?", "Delete \"" + (sc2 != nullptr ? sc2->name : String()) + "\"? This can't be undone.",
                                      "DELETE", "CANCEL", &owner, ModalCallbackFunction::create ([safe, sid] (int ok)
                                      { if (ok != 0 && safe != nullptr) { safe->engine.scenes.remove (sid); safe->rebuild(); if (safe->changed) safe->changed(); } }));
    };
    for (auto* b : { &recall, &keyBtn, &update, &rename, &del }) addAndMakeVisible (b);
}

void ScenesPanel::Row::paint (Graphics&) {}

void ScenesPanel::Row::resized()
{
    auto r = getLocalBounds();
    del.setBounds (r.removeFromRight (30)); r.removeFromRight (4);
    rename.setBounds (r.removeFromRight (62)); r.removeFromRight (4);
    update.setBounds (r.removeFromRight (62)); r.removeFromRight (4);
    keyBtn.setBounds (r.removeFromRight (84)); r.removeFromRight (6);
    recall.setBounds (r);
}

ScenesPanel::ScenesPanel (Engine& e, std::function<void()> ch) : engine (e), changed (std::move (ch))
{
    save.setColour (TextButton::buttonColourId, Theme::accent.darker (0.3f));
    save.onClick = [this]
    {
        Component::SafePointer<ScenesPanel> safe (this);
        askName ("Save scene", "Scene " + String ((int) engine.scenes.scenes.size() + 1), [safe] (const String& n)
        {
            if (safe == nullptr) return;
            safe->engine.scenes.add (n); safe->rebuild(); if (safe->changed) safe->changed();
        });
    };
    addAndMakeVisible (save);
    hint.setFont (Style::font (11.0f));
    hint.setColour (Label::textColourId, Theme::dim);
    hint.setJustificationType (Justification::topLeft);
    hint.setText ("A scene remembers the strip faders and bus keys, mutes, bus faders, monitor mode, AUTO-DUCK, the mic voice preset / chain on-off, QUICK FX, AUTO-LEVEL and the soundboard group. "
                  "Recalling crossfades the faders.", dontSendNotification);
    addAndMakeVisible (hint);
    rebuild();
}

void ScenesPanel::askName (const String& title, const String& initial, std::function<void (const String&)> done)
{
    auto* aw = new AlertWindow (title, "Name", MessageBoxIconType::NoIcon);
    aw->addTextEditor ("t", initial);
    aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
    aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
    aw->enterModalState (true, ModalCallbackFunction::create ([aw, done] (int r) { if (r == 1) done (aw->getTextEditorContents ("t").trim()); }), true);
}

void ScenesPanel::rebuild()
{
    rows.clear();
    for (auto& s : engine.scenes.scenes) { auto* r = rows.add (new Row (*this, s.id)); addAndMakeVisible (r); }
    setSize (460, 54 + jmax (1, (int) rows.size()) * 32 + 40 + 56);
    resized();
    repaint();
}

void ScenesPanel::paint (Graphics& g)
{
    auto r = getLocalBounds().reduced (14);
    Style::engraved (g, "SCENES", r.removeFromTop (22), Justification::centredLeft, 13.0f, Theme::text);
    if (rows.isEmpty())
    {
        g.setColour (Theme::dim);
        g.setFont (Style::font (12.0f));
        g.drawText ("No scenes yet. Set the mixer up the way you want it, then save it.", r.removeFromTop (30), Justification::centredLeft);
    }
}

void ScenesPanel::resized()
{
    auto r = getLocalBounds().reduced (14);
    r.removeFromTop (28);
    for (auto* row : rows) { row->setBounds (r.removeFromTop (28)); r.removeFromTop (4); }
    if (rows.isEmpty()) r.removeFromTop (32);
    r.removeFromTop (4);
    save.setBounds (r.removeFromTop (30));
    r.removeFromTop (6);
    hint.setBounds (r);
}

//==============================================================================
AudioBuffer<float> makeMutedTone (double sr)
{
    // two soft descending notes, quiet: "you're muted"
    const int n = (int) (sr * 0.42);
    AudioBuffer<float> b (2, n);
    b.clear();
    double ph = 0.0;
    struct Note { double at, len, f; };
    for (auto note : { Note { 0.0, 0.16, 880.0 }, Note { 0.19, 0.2, 659.25 } })
    {
        const int s0 = (int) (note.at * sr), len = (int) (note.len * sr);
        for (int i = 0; i < len && s0 + i < n; ++i)
        {
            const double x = (double) i / len;
            ph += MathConstants<double>::twoPi * note.f / sr;
            const float v = (float) (0.1 * std::sin (MathConstants<double>::pi * std::pow (x, 0.4)) * (1.0 - 0.5 * x) * std::sin (ph));
            b.addSample (0, s0 + i, v); b.addSample (1, s0 + i, v);
        }
    }
    return b;
}

void addSafetyMenu (PopupMenu& m, Engine& e)
{
    m.addSeparator();
    m.addSectionHeader ("Voice level");
    m.addItem (5004, "AUTO-LEVEL my voice on B1  (toward -16 LUFS, at most +-9 dB)", true, e.safety.level.on.load());
    if (e.safety.level.on.load())
        m.addItem (5010, "Now " + String (e.safety.level.gainDbNow.load(), 1) + " dB   (your voice " + String (e.safety.level.voicedLufs.load(), 1) + " LUFS)", false);
    PopupMenu s;
    s.addItem (5001, "Warn when I talk while muted", true, e.safety.warnMuted.load());
    s.addItem (5003, "... also play a soft tone on A1 (only I hear it)", e.safety.warnMuted.load(), e.safety.mutedTone.load());
    s.addItem (5002, "Level coach: clipping and too-quiet hints", true, e.safety.coach.load());
    m.addSubMenu ("Mic safety", s);
}

bool handleSafetyMenu (int r, Engine& e, const std::function<void (const String&, int)>& toast)
{
    if (r < 5001 || r > 5010) return false;
    if (r == 5001) e.safety.warnMuted = ! e.safety.warnMuted.load();
    else if (r == 5002) e.safety.coach = ! e.safety.coach.load();
    else if (r == 5003) e.safety.mutedTone = ! e.safety.mutedTone.load();
    else if (r == 5004)
    {
        e.safety.level.on = ! e.safety.level.on.load();
        if (toast) toast (e.safety.level.on.load() ? "AUTO-LEVEL on: your voice is levelled toward -16 LUFS on B1" : "AUTO-LEVEL off", 1);
    }
    e.markDirty();
    return true;
}

String padLoudnessText (Soundboard& sb, const Pad& p)
{
    if (p.excludeNorm) return "Loudness normalize: excluded";
    PadNormalizer::Entry en;
    if (! sb.normalizer.peek (p.file, en)) return sb.normOn.load() ? "Loudness: analysing..." : "Loudness: not analysed (switch NORMALIZE on)";
    String t = String (en.lufs, 1) + " LUFS   |   true peak " + String (en.tp, 1) + " dBTP";
    if (sb.normOn.load())
    {
        const float g = en.lufs < -60.0f ? 0.0f : Loudness::gainDb (en.lufs, en.tp, sb.normTargetLufs.load(), Soundboard::normCeilingDb);
        t << "   |   normalize " << (g > 0.05f ? "+" : "") << String (g, 1) << " dB";
    }
    return t;
}
