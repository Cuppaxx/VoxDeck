#include "MidiControl.h"
#include "VxCarriers.h"
#include "Engine.h"

using namespace juce;

MidiControl::MidiControl (Engine& e) : engine (e) { startTimer (50); }
MidiControl::~MidiControl() { shutdown(); }

void MidiControl::shutdown()
{
    stopTimer();
    cancelPendingUpdate();
    for (auto& i : inputs) if (i->dev != nullptr) i->dev->stop();
    inputs.clear();
    outputs.clear();
}

//==============================================================================
StringArray MidiControl::availableInputs()
{
    StringArray n;
    for (auto& d : MidiInput::getAvailableDevices()) n.add (d.name);
    return n;
}
StringArray MidiControl::availableOutputs()
{
    StringArray n;
    for (auto& d : MidiOutput::getAvailableDevices()) n.add (d.name);
    return n;
}

bool MidiControl::isDeviceOpen (const String& name) const
{
    for (auto& i : inputs) if (i->name == name && i->dev != nullptr) return true;
    return false;
}

void MidiControl::openDevice (const String& name)
{
    if (isDeviceOpen (name) || Engine::noInputs || Engine::safeOutputs) return;   // snapshots / tests never touch real devices
    for (auto& d : MidiInput::getAvailableDevices())
        if (d.name == name)
        {
            auto in = std::make_unique<In>();
            in->name = name;
            in->dev = MidiInput::openDevice (d.identifier, this);
            if (in->dev != nullptr)
            {
                in->dev->start();
                inputs.push_back (std::move (in));
            }
            return;
        }
}

void MidiControl::openOutputs()
{
    outputs.clear();
    if (! feedback || Engine::noInputs || Engine::safeOutputs) return;
    for (auto& n : enabled)
        for (auto& d : MidiOutput::getAvailableDevices())
            if (d.name == n)
            {
                auto o = std::make_unique<Out>();
                o->name = n;
                o->dev = MidiOutput::openDevice (d.identifier);
                if (o->dev != nullptr) outputs.push_back (std::move (o));
                break;
            }
}

void MidiControl::setEnabledDevices (const StringArray& names)
{
    enabled = names;
    for (int i = (int) inputs.size(); --i >= 0;)
        if (! enabled.contains (inputs[(size_t) i]->name))
        {
            if (inputs[(size_t) i]->dev != nullptr) inputs[(size_t) i]->dev->stop();
            inputs.erase (inputs.begin() + i);
        }
    for (auto& n : enabled) openDevice (n);
    openOutputs();
    engine.markDirty();
}

void MidiControl::rescan()
{
    for (auto& n : enabled) openDevice (n);
    if (feedback && outputs.size() < (size_t) enabled.size()) openOutputs();
}

//==============================================================================
const MidiControl::Binding* MidiControl::bindingFor (const String& id) const
{
    for (auto& b : bindings) if (b.actionId == id) return &b;
    return nullptr;
}

void MidiControl::setBinding (Binding nb)
{
    nb.picked = false; nb.haveLast = false; nb.lastValue = -1; nb.lastSent = -1;
    bindings.erase (std::remove_if (bindings.begin(), bindings.end(), [&] (const Binding& b) { return b.actionId == nb.actionId || b.sameSource (nb); }), bindings.end());
    bindings.push_back (std::move (nb));
    engine.markDirty();
    if (onBindingsChanged) onBindingsChanged();
}

void MidiControl::forget (const String& id)
{
    for (auto it = bindings.begin(); it != bindings.end(); ++it)
        if (it->actionId == id)
        {
            // switch its LED off
            if (feedback && it->kind != Binding::PitchBend && it->lastSent > 0)
            {
                const int ch = jmax (1, it->channel);
                sendTo (it->device, it->kind == Binding::Note ? MidiMessage::noteOn (ch, it->number, (uint8) fbOff) : MidiMessage::controllerEvent (ch, it->number, fbOff));
            }
            bindings.erase (it);
            break;
        }
    engine.markDirty();
    if (onBindingsChanged) onBindingsChanged();
}

void MidiControl::forgetAll()
{
    while (! bindings.empty()) forget (bindings.back().actionId);
}

String MidiControl::describe (const Binding& b) const
{
    String s;
    if (b.kind == Binding::CC) s = "CC " + String (b.number);
    else if (b.kind == Binding::Note) s = "Note " + MidiMessage::getMidiNoteName (b.number, true, true, 3) + " (" + String (b.number) + ")";
    else s = "Pitch bend";
    s << (b.channel == 0 ? " any ch" : " ch " + String (b.channel));
    if (b.device.isNotEmpty()) s << " @ " + b.device;
    return s;
}

//==============================================================================
void MidiControl::startLearn (const String& actionId, std::function<void (const Binding&)> done)
{
    learning = actionId;
    learnDone = std::move (done);
}
void MidiControl::cancelLearn() { learning.clear(); learnDone = nullptr; }

//==============================================================================
void MidiControl::handleIncomingMidiMessage (MidiInput* src, const MidiMessage& m)
{
    if (! (m.isController() || m.isNoteOnOrOff() || m.isPitchWheel())) return;   // clock, sensing, sysex: not ours
    {
        const ScopedLock sl (queueLock);
        if (queue.size() < 4096) queue.push_back ({ m, src != nullptr ? src->getName() : String() });
    }
    lastActivityMs = Time::getMillisecondCounter();
    ++msgCount;
    triggerAsyncUpdate();
}

void MidiControl::handleAsyncUpdate()
{
    std::vector<Pending> q;
    { const ScopedLock sl (queueLock); q.swap (queue); }
    for (auto& p : q) handleMessage (p.msg, p.device);
}

String MidiControl::messageText (const MidiMessage& m)
{
    if (m.isController()) return "CC " + String (m.getControllerNumber()) + " ch " + String (m.getChannel()) + " = " + String (m.getControllerValue());
    if (m.isNoteOn()) return "Note on " + MidiMessage::getMidiNoteName (m.getNoteNumber(), true, true, 3) + " ch " + String (m.getChannel()) + " vel " + String ((int) m.getVelocity());
    if (m.isNoteOff()) return "Note off " + MidiMessage::getMidiNoteName (m.getNoteNumber(), true, true, 3) + " ch " + String (m.getChannel());
    if (m.isPitchWheel()) return "Pitch bend ch " + String (m.getChannel()) + " = " + String (m.getPitchWheelValue());
    return {};
}

void MidiControl::handleMessage (const MidiMessage& m, const String& device)
{
    const bool cc = m.isController(), noteOn = m.isNoteOn (false), noteOff = m.isNoteOff (true), pb = m.isPitchWheel();
    if (! (cc || noteOn || noteOff || pb)) return;
    // notes also play VX Vocode's synth carrier (a MIDI keyboard = the vocoder's keys); bound notes still run their actions
    if (noteOn) vx::carriers::noteOn (m.getNoteNumber());
    else if (noteOff) vx::carriers::noteOff (m.getNoteNumber());
    lastMessageText = messageText (m);
    if (Time::getMillisecondCounter() - lastActivityMs.load() > 50) lastActivityMs = Time::getMillisecondCounter();   // synthetic messages light the LED too

    if (learning.isNotEmpty())
    {
        if (noteOff) return;                          // wait for a press
        if (cc && m.getControllerNumber() >= 120) return;   // channel-mode messages (all notes off...)
        Binding b;
        b.actionId = learning;
        b.kind = cc ? Binding::CC : noteOn ? Binding::Note : Binding::PitchBend;
        b.channel = m.getChannel();
        b.number = cc ? m.getControllerNumber() : noteOn ? m.getNoteNumber() : 0;
        b.fromDevice = device;
        Actions::Action a;
        if (engine.actions.find (b.actionId, a))
        {
            b.toggle = ! a.momentary;                // PTT-style and Hold-mode pads follow the button; the rest flip
            b.softTakeover = a.kind == Actions::Kind::Continuous;
        }
        auto done = std::move (learnDone);
        cancelLearn();
        setBinding (b);
        if (const auto* nb = bindingFor (b.actionId)) { if (done) done (*nb); }
        return;
    }

    for (auto& b : bindings)
    {
        if (b.device.isNotEmpty() && b.device != device) continue;
        if (b.channel != 0 && b.channel != m.getChannel()) continue;
        if (b.kind == Binding::CC && ! (cc && m.getControllerNumber() == b.number)) continue;
        if (b.kind == Binding::Note && ! ((noteOn || noteOff) && m.getNoteNumber() == b.number)) continue;
        if (b.kind == Binding::PitchBend && ! pb) continue;
        b.lastInputMs = Time::getMillisecondCounter();
        applyBinding (b, m);
    }
}

void MidiControl::applyBinding (Binding& b, const MidiMessage& m)
{
    Actions::Action a;
    if (! engine.actions.find (b.actionId, a) || ! a.canSet()) return;
    using Actions::Kind;

    const bool isCC = m.isController(), isNoteOn = m.isNoteOn (false), isNoteOff = m.isNoteOff (true), isPB = m.isPitchWheel();
    const int ccv = isCC ? m.getControllerValue() : 0;
    // 0..1 position of an absolute source
    const double pos = isCC ? ccv / 127.0 : isPB ? m.getPitchWheelValue() / 16383.0 : isNoteOn ? m.getVelocity() / 127.0 : 0.0;

    if (a.kind == Kind::Continuous)
    {
        double target = -1.0;
        if (isCC && b.mode != Binding::Absolute)
        {
            int delta = 0;
            if (b.mode == Binding::RelTwos)        delta = ccv == 0 ? 0 : (ccv < 64 ? ccv : ccv - 128);
            else if (b.mode == Binding::RelOffset) delta = ccv - 64;
            else                                   delta = (ccv & 0x40) != 0 ? -(ccv & 0x3f) : (ccv & 0x3f);
            if (delta == 0) return;
            double cur = 0.0; if (a.get) cur = a.get();
            target = jlimit (0.0, 1.0, a.toNorm (cur) + delta * (double) b.relStep);
        }
        else if (isCC || isPB || isNoteOn)
        {
            double curN = a.get ? a.toNorm (a.get()) : 0.0;
            if (b.softTakeover && ! isNoteOn)
            {
                if (b.picked && b.lastWritten >= 0.0 && std::abs (curN - b.lastWritten) > 0.02) b.picked = false;   // the UI / API moved it: pick it up again
                if (! b.picked)
                {
                    const bool near = std::abs (pos - curN) < 0.025;
                    const bool crossed = b.haveLast && (b.lastIn - curN) * (pos - curN) <= 0.0;
                    b.lastIn = pos; b.haveLast = true;
                    if (! near && ! crossed) return;   // still on the wrong side of the fader: ignore
                    b.picked = true;
                }
            }
            b.lastIn = pos; b.haveLast = true;
            target = pos;
        }
        else return;   // note off on a fader: nothing
        const double v = a.fromNorm (target);
        engine.actions.setValue (a.id, v);
        b.lastWritten = a.toNorm (a.clampValue (v));
        return;
    }

    // toggles and triggers
    const bool press = isNoteOn || (isCC && ccv >= 64 && b.lastValue < 64) || (isPB && m.getPitchWheelValue() > 12000 && b.lastValue < 64);
    const bool release = isNoteOff || (isCC && ccv < 64) || (isPB && m.getPitchWheelValue() < 4000);
    if (isCC) b.lastValue = ccv;
    if (isPB) b.lastValue = m.getPitchWheelValue() > 8191 ? 127 : 0;

    if (a.kind == Kind::Trigger)
    {
        if (press) engine.actions.setValue (a.id, 1.0);
        else if (release && a.momentary) engine.actions.setValue (a.id, 0.0);
        return;
    }
    if (a.kind == Kind::Toggle)
    {
        const bool momentaryButton = ! b.toggle || a.momentary;
        if (b.kind == Binding::CC && b.toggle && ! a.momentary)
        {
            // a CC on a toggle: a switch or a button. 64+ turns it on, below turns it off, unless it's set to flip on each press
            if (press) engine.actions.trigger (a.id);
            return;
        }
        if (momentaryButton)
        {
            if (press) engine.actions.setValue (a.id, 1.0);
            else if (release) engine.actions.setValue (a.id, 0.0);
        }
        else if (press) engine.actions.trigger (a.id);
    }
}

//==============================================================================
void MidiControl::sendTo (const String& device, const MidiMessage& m)
{
    if (feedbackSink) { feedbackSink (m, device); return; }
    for (auto& o : outputs)
        if (o->dev != nullptr && (device.isEmpty() || device == o->name)) o->dev->sendMessageNow (m);
}

void MidiControl::setFeedback (bool on)
{
    feedback = on;
    openOutputs();
    for (auto& b : bindings) b.lastSent = -1;
    if (on) updateFeedback (true);
    engine.markDirty();
}

void MidiControl::presetColours (int preset, int& on, int& off, int& playing)
{
    off = 0;
    if (preset == 1)      { on = 15;  playing = 60; }   // Launchpad Mk1 / S / Mini: red = 15, green = 60
    else if (preset == 2) { on = 5;   playing = 21; }   // Launchpad Mk2 / Mini Mk3 palette: red = 5, green = 21
    else                  { on = 127; playing = 127; }
}

void MidiControl::updateFeedback (bool force)
{
    if (! feedback || bindings.empty()) return;
    if (feedbackSink == nullptr && outputs.empty()) return;
    const auto now = Time::getMillisecondCounter();
    const auto all = engine.actions.list();   // once per pass, not once per binding
    std::map<String, const Actions::Action*> byId;
    for (auto& x : all) byId[x.id] = &x;
    for (auto& b : bindings)
    {
        auto it = byId.find (b.actionId);
        if (it == byId.end() || ! it->second->get) continue;
        const Actions::Action& a = *it->second;
        const int ch = jmax (1, b.channel);
        int v = -1;
        if (a.kind == Actions::Kind::Toggle) v = a.get() >= 0.5 ? fbOn : fbOff;
        else if (a.kind == Actions::Kind::Trigger) v = a.get() >= 0.5 ? fbPlaying : fbOff;
        else if (a.kind == Actions::Kind::Continuous)
        {
            if (now - b.lastInputMs < 400) continue;   // you're holding it: don't fight the hand
            const double n = a.toNorm (a.get());
            v = b.kind == Binding::PitchBend ? roundToInt (n * 16383.0) : roundToInt (n * 127.0);
        }
        if (v < 0 || (v == b.lastSent && ! force)) continue;
        b.lastSent = v;
        if (b.kind == Binding::Note) sendTo (b.device, MidiMessage::noteOn (ch, b.number, (uint8) jlimit (0, 127, v)));
        else if (b.kind == Binding::CC) sendTo (b.device, MidiMessage::controllerEvent (ch, b.number, jlimit (0, 127, v)));
        else sendTo (b.device, MidiMessage::pitchWheel (ch, jlimit (0, 16383, v)));
    }
}

void MidiControl::timerCallback()
{
    ++tick;
    if (feedback) updateFeedback();
    if (tick % 60 == 0 && enabled.size() > (int) inputs.size() && ! Engine::noInputs && ! Engine::safeOutputs) rescan();   // a device plugged in later
}

float MidiControl::activity() const
{
    const auto dt = Time::getMillisecondCounter() - lastActivityMs.load();
    return dt >= 250 || lastActivityMs.load() == 0 ? 0.0f : 1.0f - (float) dt / 250.0f;
}

//==============================================================================
std::unique_ptr<XmlElement> MidiControl::toXml() const
{
    auto x = std::make_unique<XmlElement> ("Midi");
    x->setAttribute ("devices", enabled.joinIntoString ("|"));
    if (feedback) x->setAttribute ("feedback", true);
    x->setAttribute ("fbOn", fbOn); x->setAttribute ("fbOff", fbOff); x->setAttribute ("fbPlaying", fbPlaying);
    for (auto& b : bindings)
    {
        auto* e = x->createNewChildElement ("Bind");
        e->setAttribute ("action", b.actionId);
        e->setAttribute ("kind", b.kind == Binding::CC ? "cc" : b.kind == Binding::Note ? "note" : "pb");
        e->setAttribute ("ch", b.channel);
        e->setAttribute ("num", b.number);
        if (b.device.isNotEmpty()) e->setAttribute ("dev", b.device);
        if (b.fromDevice.isNotEmpty()) e->setAttribute ("from", b.fromDevice);
        const char* modes[] = { "abs", "rel-twos", "rel-offset", "rel-sign" };
        e->setAttribute ("mode", modes[(int) b.mode]);
        e->setAttribute ("toggle", b.toggle);
        e->setAttribute ("soft", b.softTakeover);
        if (std::abs (b.relStep - 0.01f) > 1.0e-6f) e->setAttribute ("step", (double) b.relStep);
    }
    return x;
}

void MidiControl::fromXml (const XmlElement* x)
{
    bindings.clear();
    if (x == nullptr) return;
    fbOn = x->getIntAttribute ("fbOn", 127); fbOff = x->getIntAttribute ("fbOff", 0); fbPlaying = x->getIntAttribute ("fbPlaying", 127);
    for (auto* e : x->getChildWithTagNameIterator ("Bind"))
    {
        Binding b;
        b.actionId = e->getStringAttribute ("action");
        if (b.actionId.isEmpty()) continue;
        const auto k = e->getStringAttribute ("kind");
        b.kind = k == "note" ? Binding::Note : k == "pb" ? Binding::PitchBend : Binding::CC;
        b.channel = jlimit (0, 16, e->getIntAttribute ("ch"));
        b.number = jlimit (0, 127, e->getIntAttribute ("num"));
        b.device = e->getStringAttribute ("dev");
        b.fromDevice = e->getStringAttribute ("from");
        const auto m = e->getStringAttribute ("mode", "abs");
        b.mode = m == "rel-twos" ? Binding::RelTwos : m == "rel-offset" ? Binding::RelOffset : m == "rel-sign" ? Binding::RelSign : Binding::Absolute;
        b.toggle = e->getBoolAttribute ("toggle", true);
        b.softTakeover = e->getBoolAttribute ("soft", true);
        b.relStep = (float) e->getDoubleAttribute ("step", 0.01);
        bindings.push_back (b);
    }
    feedback = x->getBoolAttribute ("feedback", false);
    StringArray devs; devs.addTokens (x->getStringAttribute ("devices"), "|", "");
    devs.removeEmptyStrings();
    setEnabledDevices (devs);   // (also reopens the outputs when feedback is on)
}
