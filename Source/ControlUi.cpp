#include "ControlUi.h"

using namespace juce;

static Font uiFont (float h, bool bold = false) { return Style::font (h, bold); }

namespace ControlUi
{
    //==========================================================================
    static void say (const String& text, int kind) { if (toast) toast (text, kind); }

    void startLearn (Engine& e, const String& actionId)
    {
        Actions::Action a;
        if (! e.actions.find (actionId, a) || ! a.canSet()) return;
        if (e.midi.enabledDevices().isEmpty())
            say ("No MIDI input is on yet - tick your device in Settings > MIDI & remote control", 2);
        else
            say ("Move a control on your MIDI device to bind " + a.name + "  (Esc cancels)", 0);
        e.midi.startLearn (actionId, [&e, a] (const MidiControl::Binding& b) { say (e.midi.describe (b) + "  >  " + a.name, 1); });
    }

    void forget (Engine& e, const String& actionId)
    {
        Actions::Action a;
        if (e.midi.bindingFor (actionId) == nullptr) return;
        e.midi.forget (actionId);
        if (e.actions.find (actionId, a)) say ("MIDI binding removed from " + a.name, 0);
    }

    void showLearnMenu (Engine& e, const String& id)
    {
        Actions::Action a;
        if (! e.actions.find (id, a) || ! a.canSet() || a.kind == Actions::Kind::Meter) return;
        const auto* b = e.midi.bindingFor (id);
        const bool learningThis = e.midi.learningAction() == id;
        PopupMenu m;
        m.addSectionHeader ("MIDI  -  " + a.name);
        m.addItem (1, learningThis ? "Waiting for MIDI...  (click to cancel)" : "Learn MIDI", true, learningThis);
        if (b != nullptr)
        {
            m.addItem (2, "Forget MIDI   (" + e.midi.describe (*b) + ")");
            PopupMenu opt;
            if (a.kind == Actions::Kind::Continuous)
            {
                opt.addItem (10, "Absolute (fader / knob)", true, b->mode == MidiControl::Binding::Absolute);
                opt.addItem (11, "Relative: 2's complement (1-63 up, 65-127 down)", true, b->mode == MidiControl::Binding::RelTwos);
                opt.addItem (12, "Relative: binary offset (64 = still)", true, b->mode == MidiControl::Binding::RelOffset);
                opt.addItem (13, "Relative: sign bit (bit 6 = down)", true, b->mode == MidiControl::Binding::RelSign);
                opt.addSeparator();
                opt.addItem (20, "Soft takeover (wait until the fader reaches the value)", b->mode == MidiControl::Binding::Absolute, b->softTakeover);
            }
            else
            {
                opt.addItem (30, "Each press flips it", ! a.momentary, b->toggle && ! a.momentary);
                opt.addItem (31, "On while held", ! a.momentary, ! b->toggle || a.momentary);
            }
            opt.addSeparator();
            opt.addItem (40, "Any MIDI channel", true, b->channel == 0);
            opt.addItem (41, b->fromDevice.isEmpty() ? String ("Only this device") : "Only listen to " + b->fromDevice, b->fromDevice.isNotEmpty() || b->device.isNotEmpty(), b->device.isNotEmpty());
            m.addSubMenu ("MIDI options", opt);
        }
        if (e.midi.enabledDevices().isEmpty())
        {
            m.addSeparator();
            m.addItem (900, "No MIDI input is on yet: menu > MIDI & remote control", false, false);
        }
        Engine* ep = &e;
        m.showMenuAsync (PopupMenu::Options(), [ep, id] (int r)
        {
            if (r == 0) return;
            auto& e2 = *ep;
            if (r == 1) { if (e2.midi.learningAction() == id) e2.midi.cancelLearn(); else startLearn (e2, id); return; }
            if (r == 2) { forget (e2, id); return; }
            for (auto& bb : e2.midi.all())
                if (bb.actionId == id)
                {
                    if (r >= 10 && r <= 13) { bb.mode = (MidiControl::Binding::Mode) (r - 10); bb.picked = false; }
                    else if (r == 20) bb.softTakeover = ! bb.softTakeover;
                    else if (r == 30) bb.toggle = true;
                    else if (r == 31) bb.toggle = false;
                    else if (r == 40) bb.channel = bb.channel == 0 ? 1 : 0;
                    else if (r == 41) bb.device = bb.device.isEmpty() ? bb.fromDevice : String();
                    e2.markDirty();
                    if (e2.midi.onBindingsChanged) e2.midi.onBindingsChanged();
                    break;
                }
        });
    }

    //==========================================================================
    LearnListener::LearnListener (Engine& e) : engine (e) { Desktop::getInstance().addGlobalMouseListener (this); }
    LearnListener::~LearnListener() { Desktop::getInstance().removeGlobalMouseListener (this); }

    static Component* taggedAncestor (Component* c)
    {
        for (; c != nullptr; c = c->getParentComponent())
            if (c->getProperties().contains ("voxAction")) return c;
        return nullptr;
    }

    void LearnListener::mouseMove (const MouseEvent& e)
    {
        if (e.mods.isAnyMouseButtonDown()) return;
        auto* t = taggedAncestor (e.eventComponent);
        if (auto* sl = dynamic_cast<Slider*> (t)) { hoverSlider = sl; hoverValue = sl->getValue(); }
    }

    void LearnListener::mouseDown (const MouseEvent& e)
    {
        if (! e.mods.isPopupMenu()) return;
        auto* t = taggedAncestor (e.eventComponent);
        if (t == nullptr) return;
        if (auto* sl = dynamic_cast<Slider*> (t))   // the click went through to the fader and moved it: undo that
            if (hoverSlider == sl && std::abs (sl->getValue() - hoverValue) > 1.0e-9) sl->setValue (hoverValue, sendNotification);
        showLearnMenu (engine, t->getProperties()["voxAction"].toString());
    }

    //==========================================================================
    class ControlSettingsComp::BindModel : public ListBoxModel
    {
    public:
        explicit BindModel (Engine& e) : engine (e) {}
        int getNumRows() override { return (int) engine.midi.all().size(); }
        void paintListBoxItem (int row, Graphics& g, int w, int h, bool selected) override
        {
            auto& all = engine.midi.all();
            if (row < 0 || row >= (int) all.size()) return;
            auto& b = all[(size_t) row];
            if (selected) { g.setColour (Theme::accent.withAlpha (0.18f)); g.fillRect (0, 0, w, h); }
            else if (row % 2 == 1) { g.setColour (Colours::white.withAlpha (0.025f)); g.fillRect (0, 0, w, h); }
            Actions::Action a;
            const bool known = engine.actions.find (b.actionId, a);
            g.setFont (uiFont (12.5f));
            g.setColour (known ? Theme::text : Theme::dim);
            g.drawText (known ? a.name : b.actionId + "  (not available now)", 8, 0, 270, h, Justification::centredLeft, true);
            g.setColour (Theme::accent);
            g.drawText (engine.midi.describe (b), 282, 0, 210, h, Justification::centredLeft, true);
            String extra;
            if (b.kind == MidiControl::Binding::CC && b.mode != MidiControl::Binding::Absolute)
                extra = b.mode == MidiControl::Binding::RelTwos ? "relative 1" : b.mode == MidiControl::Binding::RelOffset ? "relative 2" : "relative 3";
            else if (known && a.kind == Actions::Kind::Continuous && b.softTakeover) extra = "soft takeover";
            else if (known && a.kind != Actions::Kind::Continuous) extra = (b.toggle && ! a.momentary) ? "press flips" : "on while held";
            g.setColour (Theme::dim);
            g.drawText (extra, 496, 0, w - 500, h, Justification::centredLeft, true);
        }
        void deleteKeyPressed (int row) override
        {
            auto& all = engine.midi.all();
            if (row >= 0 && row < (int) all.size()) engine.midi.forget (all[(size_t) row].actionId);
        }
        Engine& engine;
    };

    ControlSettingsComp::ControlSettingsComp (Engine& e) : engine (e)
    {
        model = std::make_unique<BindModel> (e);
        auto labelStyle = [] (Label& l, float size, Colour c = Theme::dim) { l.setFont (uiFont (size)); l.setColour (Label::textColourId, c); };
        labelStyle (learnStatus, 13.0f, Theme::text); labelStyle (lastMsg, 12.0f); labelStyle (noDevices, 12.5f);
        labelStyle (remoteStatus, 12.5f); labelStyle (help, 12.0f);
        help.setJustificationType (Justification::topLeft);
        noDevices.setText ("No MIDI input devices found. Plug one in (or add a loopMIDI port) and press RESCAN.", dontSendNotification);
        addAndMakeVisible (learnStatus); addAndMakeVisible (lastMsg); addAndMakeVisible (noDevices);
        for (auto* b : { &rescan, &addBind, &forgetSel, &forgetAll, &cancelLearn }) addAndMakeVisible (b);
        cancelLearn.onClick = [this] { engine.midi.cancelLearn(); };
        rescan.onClick = [this] { engine.midi.rescan(); rebuildDevices(); };
        addBind.onClick = [this] { showAddMenu(); };
        forgetSel.onClick = [this] { const int r = list.getSelectedRow(); if (r >= 0 && r < (int) engine.midi.all().size()) engine.midi.forget (engine.midi.all()[(size_t) r].actionId); };
        forgetAll.onClick = [this] { engine.midi.forgetAll(); };
        rescan.setTooltip ("Look for MIDI devices again");
        addBind.setTooltip ("Pick an action, then move a control on your device. You can also right-click any fader, key or pad in VoxDeck > Learn MIDI.");

        list.setModel (model.get());
        list.setRowHeight (22);
        list.setColour (ListBox::backgroundColourId, Theme::well);
        list.setColour (ListBox::outlineColourId, Theme::line);
        list.setOutlineThickness (1);
        addAndMakeVisible (list);
        engine.midi.onBindingsChanged = [this] { list.updateContent(); list.repaint(); };

        feedbackOn.setToggleState (engine.midi.feedback, dontSendNotification);
        feedbackOn.onClick = [this] { engine.midi.setFeedback (feedbackOn.getToggleState()); };
        addAndMakeVisible (feedbackOn);
        preset.addItemList ({ "Plain notes / CC (127 = on)", "Launchpad Mk1 / S / Mini (red, green)", "Launchpad Mk2 / Mini Mk3 (red, green)", "Custom values" }, 1);
        addAndMakeVisible (preset);
        for (auto* t : { &onEd, &offEd, &playEd })
        {
            t->setInputRestrictions (3, "0123456789");
            t->setJustification (Justification::centred);
            t->onTextChange = [this] { applyFeedbackFields(); };
            addAndMakeVisible (t);
        }
        onEd.setText (String (engine.midi.fbOn), dontSendNotification);
        offEd.setText (String (engine.midi.fbOff), dontSendNotification);
        playEd.setText (String (engine.midi.fbPlaying), dontSendNotification);
        onEd.setTooltip ("Value sent for a switched-on key (mute, route...)");
        offEd.setTooltip ("Value sent for off");
        playEd.setTooltip ("Value sent while a pad is playing (Launchpad: a colour)");
        {
            int on, off, play, sel = 4;
            for (int p = 0; p < 3; ++p) { MidiControl::presetColours (p, on, off, play); if (on == engine.midi.fbOn && off == engine.midi.fbOff && play == engine.midi.fbPlaying) { sel = p + 1; break; } }
            preset.setSelectedId (sel, dontSendNotification);
        }
        preset.onChange = [this]
        {
            const int p = preset.getSelectedId() - 1;
            if (p >= 3) return;
            int on, off, play; MidiControl::presetColours (p, on, off, play);
            onEd.setText (String (on), dontSendNotification); offEd.setText (String (off), dontSendNotification); playEd.setText (String (play), dontSendNotification);
            applyFeedbackFields();
        };

        allow.setToggleState (engine.remote.enabled, dontSendNotification);
        allow.onClick = [this] { engine.remote.setEnabled (allow.getToggleState()); lastStatus = {}; };
        addAndMakeVisible (allow);
        portEd.setInputRestrictions (5, "0123456789");
        portEd.setText (String (engine.remote.port), dontSendNotification);
        portEd.onReturnKey = portEd.onFocusLost = [this]
        {
            const int p = portEd.getText().getIntValue();
            if (p >= 1024 && p <= 65535) engine.remote.setPort (p);
            portEd.setText (String (engine.remote.port), dontSendNotification);
        };
        addAndMakeVisible (portEd);
        tokenEd.setReadOnly (true);
        tokenEd.setFont (Font (FontOptions (Font::getDefaultMonospacedFontName(), 13.0f, Font::plain)));
        tokenEd.setText (engine.remote.token, dontSendNotification);
        tokenEd.setSelectAllWhenFocused (true);
        addAndMakeVisible (tokenEd);
        copyTok.onClick = [this] { SystemClipboard::copyTextToClipboard (engine.remote.token); say ("Token copied", 1); };
        newTok.onClick = [this]
        {
            engine.remote.newToken();
            tokenEd.setText (engine.remote.token, dontSendNotification);
            say ("New token - paste it into the Stream Deck plugin again", 2);
        };
        addAndMakeVisible (copyTok); addAndMakeVisible (newTok);
        addAndMakeVisible (remoteStatus);
        help.setText ("Install the plugin from integrations/streamdeck (see its README), then open any VoxDeck key in the Stream Deck app and paste the token. "
                      "The token stops other programs and web pages from controlling VoxDeck. Only programs on this PC can connect; nothing is reachable from your network. "
                      "Keep the token private: whoever has it can mute your mic and play your sounds.", dontSendNotification);
        addAndMakeVisible (help);

        rebuildDevices();
        setSize (pageW, pageH);
        timerCallback();   // fill the status lines now (snapshots never wait for the timer)
        startTimerHz (8);
    }

    ControlSettingsComp::~ControlSettingsComp()
    {
        engine.midi.onBindingsChanged = nullptr;
        if (engine.midi.isLearning()) engine.midi.cancelLearn();
    }

    void ControlSettingsComp::rebuildDevices()
    {
        devButtons.clear();
        deviceNames = demo ? StringArray { "Launchpad Mini MK3", "Arturia KeyLab 49", "loopMIDI Port" } : MidiControl::availableInputs();
        for (auto& n : engine.midi.enabledDevices()) if (! deviceNames.contains (n)) deviceNames.add (n);   // enabled but unplugged
        for (auto& n : deviceNames)
        {
            auto* t = devButtons.add (new ToggleButton (n));
            t->setToggleState (engine.midi.enabledDevices().contains (n), dontSendNotification);
            t->onClick = [this]
            {
                StringArray on;
                for (auto* b : devButtons) if (b->getToggleState()) on.add (b->getButtonText());
                engine.midi.setEnabledDevices (on);
                lastStatus = {};
            };
            addAndMakeVisible (t);
        }
        noDevices.setVisible (deviceNames.isEmpty());
        resized();
    }

    void ControlSettingsComp::applyFeedbackFields()
    {
        engine.midi.fbOn = jlimit (0, 127, onEd.getText().getIntValue());
        engine.midi.fbOff = jlimit (0, 127, offEd.getText().getIntValue());
        engine.midi.fbPlaying = jlimit (0, 127, playEd.getText().getIntValue());
        int on, off, play, sel = 4;
        for (int p = 0; p < 3; ++p) { MidiControl::presetColours (p, on, off, play); if (on == engine.midi.fbOn && off == engine.midi.fbOff && play == engine.midi.fbPlaying) { sel = p + 1; break; } }
        preset.setSelectedId (sel, dontSendNotification);
        for (auto& b : engine.midi.all()) b.lastSent = -1;
        engine.markDirty();
    }

    void ControlSettingsComp::showAddMenu()
    {
        auto all = std::make_shared<std::vector<Actions::Action>> (engine.actions.list());
        std::map<String, PopupMenu> groups;
        StringArray order;
        for (size_t i = 0; i < all->size(); ++i)
        {
            auto& a = (*all)[i];
            if (! a.canSet() || a.kind == Actions::Kind::Meter) continue;
            if (! order.contains (a.group)) order.add (a.group);
            groups[a.group].addItem ((int) i + 1, a.name, true, engine.midi.bindingFor (a.id) != nullptr);
        }
        PopupMenu m;
        m.addSectionHeader ("Bind a MIDI control to...");
        for (auto& g : order) m.addSubMenu (g, groups[g]);
        Component::SafePointer<ControlSettingsComp> safe (this);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&addBind), [safe, all] (int r)
        {
            if (r <= 0 || safe == nullptr) return;
            startLearn (safe->engine, (*all)[(size_t) r - 1].id);
        });
    }

    void ControlSettingsComp::timerCallback()
    {
        auto& m = engine.midi;
        String ls;
        if (m.isLearning())
        {
            Actions::Action a; engine.actions.find (m.learningAction(), a);
            ls = "LEARNING  " + a.name + "  -  move a control on your device...";
        }
        else ls = m.enabledDevices().isEmpty() ? "Learn: tick a MIDI input above first" : "Learn: idle  (right-click any fader, key or pad in VoxDeck > Learn MIDI)";
        if (learnStatus.getText() != ls)
        {
            learnStatus.setText (ls, dontSendNotification);
            learnStatus.setColour (Label::textColourId, m.isLearning() ? Theme::accent2 : Theme::dim);
        }
        cancelLearn.setVisible (m.isLearning());
        const String lm = m.lastMessageText.isEmpty() ? String ("Last message: none yet") : "Last message: " + m.lastMessageText;
        if (lastMsg.getText() != lm) lastMsg.setText (lm, dontSendNotification);
        const auto st = engine.remote.status();
        if (st != lastStatus)
        {
            lastStatus = st;
            remoteStatus.setText (st, dontSendNotification);
            remoteStatus.setColour (Label::textColourId, engine.remote.isRunning() ? Theme::good : (engine.remote.enabled ? Theme::danger : Theme::dim));
        }
        if (lastBindCount != (int) m.all().size()) { lastBindCount = (int) m.all().size(); list.updateContent(); list.repaint(); }
        if (tokenEd.getText() != engine.remote.token) tokenEd.setText (engine.remote.token, dontSendNotification);
    }

    void ControlSettingsComp::paint (Graphics& g)
    {
        g.setGradientFill (ColourGradient (Theme::panel.brighter (0.03f), 0, 0, Theme::bg2, 0, (float) getHeight(), false));
        g.fillAll();
        auto frame = [&g] (Rectangle<int> r, const String& title)
        {
            auto f = r.toFloat();
            g.setColour (Colours::black.withAlpha (0.25f)); g.fillRoundedRectangle (f, 4.0f);
            g.setColour (Theme::line); g.drawRoundedRectangle (f.reduced (0.5f), 4.0f, 1.0f);
            g.setColour (Theme::accent.withAlpha (0.9f));
            g.setFont (uiFont (11.0f, true));
            g.drawText (title, r.getX() + 10, r.getY() + 5, 300, 16, Justification::centredLeft);
        };
        frame (midiBox, "MIDI");
        frame (remoteBox, "STREAM DECK / REMOTE CONTROL");
        g.setColour (Theme::dim);
        g.setFont (uiFont (11.0f));
        g.drawText ("preset", preset.getX(), preset.getY() - 14, 80, 13, Justification::centredLeft);
        g.drawText ("on", onEd.getX(), onEd.getY() - 14, onEd.getWidth(), 13, Justification::centred);
        g.drawText ("off", offEd.getX(), offEd.getY() - 14, offEd.getWidth(), 13, Justification::centred);
        g.drawText ("pad playing", playEd.getX() - 10, playEd.getY() - 14, playEd.getWidth() + 20, 13, Justification::centred);
        g.drawText ("port", portEd.getX() - 40, portEd.getY(), 36, portEd.getHeight(), Justification::centredRight);
        g.drawText ("token", tokenEd.getX() - 46, tokenEd.getY(), 42, tokenEd.getHeight(), Justification::centredRight);
    }

    void ControlSettingsComp::resized()
    {
        auto r = getLocalBounds().reduced (14, 12);
        auto remote = r.removeFromBottom (232);
        r.removeFromBottom (10);
        midiBox = r;
        remoteBox = remote;

        auto m = midiBox.reduced (12, 8);
        m.removeFromTop (18);
        auto devs = m.removeFromTop (4 * 24);
        auto rs = devs.removeFromRight (86).removeFromTop (24);
        rescan.setBounds (rs);
        for (int i = 0; i < devButtons.size(); ++i)
            devButtons[i]->setBounds (Rectangle<int> (devs.getX() + (i % 2) * (devs.getWidth() / 2), devs.getY() + (i / 2) * 24, devs.getWidth() / 2 - 4, 24));
        noDevices.setBounds (devs.removeFromTop (24));
        m.removeFromTop (4);
        auto lr = m.removeFromTop (24);
        cancelLearn.setBounds (lr.removeFromRight (120).reduced (0, 1));
        learnStatus.setBounds (lr);
        lastMsg.setBounds (m.removeFromTop (20));
        m.removeFromTop (4);
        auto btns = m.removeFromBottom (28);
        m.removeFromBottom (6);
        auto fb = m.removeFromBottom (60);
        m.removeFromBottom (6);
        list.setBounds (m);
        addBind.setBounds (btns.removeFromLeft (190));
        btns.removeFromLeft (6);
        forgetSel.setBounds (btns.removeFromLeft (90));
        btns.removeFromLeft (6);
        forgetAll.setBounds (btns.removeFromLeft (110));
        feedbackOn.setBounds (fb.removeFromTop (24));
        fb.removeFromTop (16);
        auto fr = fb.removeFromTop (22);
        preset.setBounds (fr.removeFromLeft (330));
        fr.removeFromLeft (20);
        onEd.setBounds (fr.removeFromLeft (46)); fr.removeFromLeft (14);
        offEd.setBounds (fr.removeFromLeft (46)); fr.removeFromLeft (14);
        playEd.setBounds (fr.removeFromLeft (46));

        auto q = remoteBox.reduced (12, 8);
        q.removeFromTop (18);
        allow.setBounds (q.removeFromTop (26));
        q.removeFromTop (4);
        auto pr = q.removeFromTop (26);
        portEd.setBounds (pr.removeFromLeft (46 + 80).withTrimmedLeft (46));
        pr.removeFromLeft (20);
        remoteStatus.setBounds (pr);
        q.removeFromTop (4);
        auto tr = q.removeFromTop (26);
        newTok.setBounds (tr.removeFromRight (100)); tr.removeFromRight (6);
        copyTok.setBounds (tr.removeFromRight (64)); tr.removeFromRight (8);
        tokenEd.setBounds (tr.withTrimmedLeft (46));
        q.removeFromTop (6);
        help.setBounds (q);
    }

    //==========================================================================
    SettingsTabs::SettingsTabs (std::unique_ptr<Component> audio, std::unique_ptr<Component> midi, int startTab)
    {
        pages[0] = std::move (audio);
        pages[1] = std::move (midi);
        for (int i = 0; i < 2; ++i)
        {
            addChildComponent (*pages[i]);
            addAndMakeVisible (tabs[i]);
            tabs[i].setClickingTogglesState (false);
            tabs[i].setColour (TextButton::buttonOnColourId, Theme::accent);
            tabs[i].onClick = [this, i] { showTab (i); };
        }
        setSize (pages[0]->getWidth(), pages[0]->getHeight() + 34);
        showTab (startTab);
    }

    void SettingsTabs::showTab (int t)
    {
        current = jlimit (0, 1, t);
        for (int i = 0; i < 2; ++i) { pages[i]->setVisible (i == current); tabs[i].setToggleState (i == current, dontSendNotification); }
        repaint();
    }

    void SettingsTabs::paint (Graphics& g) { g.fillAll (Theme::panel); }

    void SettingsTabs::resized()
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (34).reduced (8, 4);
        tabs[0].setBounds (bar.removeFromLeft (250)); bar.removeFromLeft (6);
        tabs[1].setBounds (bar.removeFromLeft (230));
        for (auto& p : pages) p->setBounds (r);
    }
}
