#include "Actions.h"
#include "Engine.h"

using namespace juce;

namespace Actions
{
    const char* stripKey (int s)
    {
        static const char* k[] = { "mic", "sounds", "app1", "app2", "app3", "aux" };
        return s >= 0 && s < NumStrips ? k[s] : "?";
    }
    const char* busKey (int b)
    {
        static const char* k[] = { "a1", "a2", "b1", "b2" };
        return b >= 0 && b < NumBuses ? k[b] : "?";
    }

    const char* Action::kindName (Kind k)
    {
        switch (k) { case Kind::Continuous: return "continuous"; case Kind::Toggle: return "toggle"; case Kind::Trigger: return "trigger"; case Kind::Meter: return "meter"; }
        return "?";
    }

    double Action::clampValue (double v) const
    {
        if (kind == Kind::Toggle || kind == Kind::Trigger) return v >= 0.5 ? 1.0 : 0.0;
        return jlimit (min, max, v);
    }

    static NormalisableRange<double> rangeOf (const Action& a)
    {
        NormalisableRange<double> r (a.min, a.max);
        if (! std::isnan (a.skewCentre) && a.skewCentre > a.min && a.skewCentre < a.max) r.setSkewForCentre (a.skewCentre);
        return r;
    }
    double Action::toNorm (double v) const
    {
        if (kind == Kind::Toggle || kind == Kind::Trigger) return v >= 0.5 ? 1.0 : 0.0;
        return jlimit (0.0, 1.0, rangeOf (*this).convertTo0to1 (jlimit (min, max, v)));
    }
    double Action::fromNorm (double n) const
    {
        if (kind == Kind::Toggle || kind == Kind::Trigger) return n >= 0.5 ? 1.0 : 0.0;
        return rangeOf (*this).convertFrom0to1 (jlimit (0.0, 1.0, n));
    }

    var Action::describe() const
    {
        auto* o = new DynamicObject();
        o->setProperty ("id", id);
        o->setProperty ("name", name);
        o->setProperty ("group", group);
        o->setProperty ("type", kindName (kind));
        o->setProperty ("min", min);
        o->setProperty ("max", max);
        o->setProperty ("unit", unit);
        o->setProperty ("momentary", momentary);
        o->setProperty ("readOnly", ! canSet());
        return var (o);
    }

    //==========================================================================
    static Action cont (const String& id, const String& name, const String& group, double lo, double hi, const String& unit,
                        std::function<double()> get, std::function<void (double)> set, double centre = std::numeric_limits<double>::quiet_NaN())
    {
        Action a; a.id = id; a.name = name; a.group = group; a.kind = Kind::Continuous; a.min = lo; a.max = hi; a.unit = unit;
        a.skewCentre = centre; a.get = std::move (get); a.set = std::move (set);
        return a;
    }
    static Action toggle (const String& id, const String& name, const String& group, std::function<double()> get, std::function<void (double)> set, bool momentary = false)
    {
        Action a; a.id = id; a.name = name; a.group = group; a.kind = Kind::Toggle; a.momentary = momentary; a.get = std::move (get); a.set = std::move (set);
        return a;
    }
    static Action trig (const String& id, const String& name, const String& group, std::function<void (double)> set, std::function<double()> get = {}, bool momentary = false)
    {
        Action a; a.id = id; a.name = name; a.group = group; a.kind = Kind::Trigger; a.momentary = momentary; a.get = std::move (get); a.set = std::move (set);
        return a;
    }

    static void builtins (Engine& e, std::vector<Action>& out)
    {
        // ---- strips: gain, mute, routing keys
        for (int s = 0; s < NumStrips; ++s)
        {
            const String key = stripKey (s);
            const String label = e.strips[s].label.isEmpty() ? key.toUpperCase() : e.strips[s].label;
            out.push_back (cont ("strip." + key + ".gain", label + " gain", "Mixer", -60.0, 12.0, "dB",
                                 [&e, s] { return (double) e.strips[s].gainDb.load(); },
                                 [&e, s] (double v) { e.strips[s].gainDb = (float) v; }, -12.0));
            if (s == StripMic)
                out.push_back (toggle ("mic.mute", "Mic mute", "Mic", [&e] { return e.strips[StripMic].mute.load() ? 1.0 : 0.0; },
                                       [&e] (double v) { e.strips[StripMic].mute = v >= 0.5; }));
            else
                out.push_back (toggle ("strip." + key + ".mute", label + " mute", "Mixer", [&e, s] { return e.strips[s].mute.load() ? 1.0 : 0.0; },
                                       [&e, s] (double v) { e.strips[s].mute = v >= 0.5; }));
            for (int b = 0; b < NumBuses; ++b)
                out.push_back (toggle ("strip." + key + ".route." + busKey (b), label + " > " + e.buses[b].label, "Routing",
                                       [&e, s, b] { return e.strips[s].route[b].load() ? 1.0 : 0.0; },
                                       [&e, s, b] (double v) { e.strips[s].route[b] = v >= 0.5; }));
        }
        // ---- buses
        for (int b = 0; b < NumBuses; ++b)
        {
            const String key = busKey (b);
            const String label = e.buses[b].label.isEmpty() ? key.toUpperCase() : e.buses[b].label;
            out.push_back (cont ("bus." + key + ".gain", label + " gain", "Buses", -60.0, 12.0, "dB",
                                 [&e, b] { return (double) e.buses[b].gainDb.load(); },
                                 [&e, b] (double v) { e.buses[b].gainDb = (float) v; }, -12.0));
            out.push_back (toggle ("bus." + key + ".mute", label + " mute", "Buses", [&e, b] { return e.buses[b].mute.load() ? 1.0 : 0.0; },
                                   [&e, b] (double v) { e.buses[b].mute = v >= 0.5; }));
        }
        // ---- mic: push-to-talk / push-to-mute held from a controller, duck, low latency
        out.push_back (toggle ("mic.ptt", "Push-to-talk (hold)", "Mic", [&e] { return e.pttDown ? 1.0 : 0.0; },
                               [&e] (double v) { e.pttDown = v >= 0.5; e.updateMicGate(); }, true));
        out.push_back (toggle ("mic.ptt.mode", "Push-to-talk mode (mic closed unless held)", "Mic", [&e] { return e.pttRemote ? 1.0 : 0.0; },
                               [&e] (double v) { e.pttRemote = v >= 0.5; e.updateMicGate(); }));
        out.push_back (toggle ("mic.ptm", "Push-to-mute (hold)", "Mic", [&e] { return e.ptmDown ? 1.0 : 0.0; },
                               [&e] (double v) { e.ptmRemote = true; e.ptmDown = v >= 0.5; e.updateMicGate(); }, true));
        out.push_back (toggle ("duck.on", "Auto-duck", "Mic", [&e] { return e.duck.on.load() ? 1.0 : 0.0; },
                               [&e] (double v) { e.duck.on = v >= 0.5; }));
        out.push_back (cont ("duck.depth", "Duck amount (master)", "Mic", -40.0, 0.0, "dB", [&e] { return (double) e.duck.depthDb.load(); },
                             [&e] (double v) { e.duck.depthDb = (float) v; }));
        out.push_back (toggle ("mic.lowlat", "LOW LAT (mic chain)", "Mic", [&e] { return e.micChain.isLowLatency() ? 1.0 : 0.0; },
                               [&e] (double v) { if (e.micChain.isLowLatency() != (v >= 0.5)) e.micChain.setLowLatency (v >= 0.5); }));
        // ---- QUICK FX: one toggle + one AMOUNT per effect, and ALL OFF
        for (int f = 0; f < QuickFx::NumEffects; ++f)
        {
            const String id = String ("mic.quick.") + QuickFx::key (f);
            const String nm = "Quick FX: " + QuickFx::label (f);
            out.push_back (toggle (id, nm, "Quick FX", [&e, f] { return e.quick.on[f].load() ? 1.0 : 0.0; },
                                   [&e, f] (double v) { e.quick.setOn (f, v >= 0.5); }));
            // AMOUNT in the units the panel shows: semitones for PITCH, % for the rest (PAN: -100 left .. 100 right)
            const double scale = f == QuickFx::Pitch ? 1.0 : 100.0;
            out.push_back (cont (id + ".amount", nm + (f == QuickFx::Pitch ? " (semitones)" : f == QuickFx::Pan ? " position" : " amount"), "Quick FX",
                                 QuickFx::minAmount (f) * scale, QuickFx::maxAmount (f) * scale, f == QuickFx::Pitch ? "st" : "%",
                                 [&e, f, scale] { return (double) e.quick.amount[f].load() * scale; },
                                 [&e, f, scale] (double v) { e.quick.setAmount (f, (float) (v / scale)); }));
        }
        out.push_back (trig ("mic.quick.alloff", "Quick FX: all off", "Quick FX", [&e] (double v) { if (v >= 0.5) e.quick.allOff(); },
                             [&e] { return e.quick.any() ? 1.0 : 0.0; }));
        // ---- safety + soundboard
        out.push_back (trig ("panic", "Panic (stop everything, mute mic)", "Safety", [&e] (double v) { if (v >= 0.5) { if (e.onPanic) e.onPanic(); else e.panic(); } }));
        out.push_back (trig ("pads.stopall", "Stop all sounds", "Pads", [&e] (double v) { if (v >= 0.5) e.soundboard.stopAll(); },
                             [&e] { return e.soundboard.numPlaying() > 0 ? 1.0 : 0.0; }));
        // ---- pads (change when the soundboard changes)
        for (auto& p : e.soundboard.pads)
        {
            const int uid = p.uid;
            const String pre = "pad." + p.key;
            const bool hold = p.mode == Pad::Hold;
            out.push_back (trig (pre + ".play", p.name, "Pads",
                                 [&e, uid] (double v)
                                 {
                                     if (v >= 0.5) e.soundboard.trigger (uid);
                                     else if (auto* pp = e.soundboard.find (uid)) { if (pp->mode == Pad::Hold) e.soundboard.release (uid); }
                                 },
                                 [&e, uid] { return e.soundboard.isPlaying (uid) ? 1.0 : 0.0; }, hold));
            out.push_back (trig (pre + ".stop", p.name + " (stop)", "Pads", [&e, uid] (double v) { if (v >= 0.5) e.soundboard.release (uid); }));
            out.push_back (cont (pre + ".volume", p.name + " volume", "Pads", -40.0, 12.0, "dB",
                                 [&e, uid] { auto* pp = e.soundboard.find (uid); return pp != nullptr ? (double) Decibels::gainToDecibels (pp->gain, -60.0f) : 0.0; },
                                 [&e, uid] (double v)
                                 {
                                     if (auto* pp = e.soundboard.find (uid)) { pp->gain = Decibels::decibelsToGain ((float) v, -60.0f); e.soundboard.setLiveGain (uid); }
                                 }));
        }
        // ---- levels (read only; peaks since the UI last drew them)
        auto meter = [&out] (const String& id, const String& name, Meter* m)
        {
            Action a; a.id = id; a.name = name; a.group = "Levels"; a.kind = Kind::Meter; a.min = -60.0; a.max = 6.0; a.unit = "dB";
            a.get = [m] { return (double) Decibels::gainToDecibels (jmax (m->l.load(), m->r.load()), -60.0f); };
            out.push_back (std::move (a));
        };
        for (int s = 0; s < NumStrips; ++s) meter (String ("level.strip.") + stripKey (s), (e.strips[s].label.isEmpty() ? String (stripKey (s)) : e.strips[s].label) + " level", &e.strips[s].meter);
        for (int b = 0; b < NumBuses; ++b) meter (String ("level.bus.") + busKey (b), e.buses[b].label + " level", &e.buses[b].meter);
    }

    //==========================================================================
    Registry::Registry (Engine& e) : engine (e) {}

    void Registry::add (Action a)
    {
        for (auto& f : fixed) if (f.id == a.id) { f = std::move (a); return; }
        fixed.push_back (std::move (a));
    }
    void Registry::addProvider (Provider p) { providers.push_back (std::move (p)); }

    std::vector<Action> Registry::list() const
    {
        std::vector<Action> out;
        builtins (engine, out);
        for (auto& f : fixed)
        {
            bool replaced = false;
            for (auto& o : out) if (o.id == f.id) { o = f; replaced = true; break; }
            if (! replaced) out.push_back (f);
        }
        for (auto& p : providers) p (out);
        return out;
    }

    bool Registry::find (const String& id, Action& out) const
    {
        for (auto& a : list()) if (a.id == id) { out = a; return true; }
        return false;
    }

    bool Registry::getValue (const String& id, double& out) const
    {
        Action a;
        if (! find (id, a) || ! a.get) return false;
        out = a.get();
        return true;
    }

    bool Registry::setValue (const String& id, double v)
    {
        Action a;
        if (! find (id, a)) { lastError = "unknown action " + id; return false; }
        if (! a.canSet() || a.kind == Kind::Meter) { lastError = id + " is read-only"; return false; }
        a.set (a.clampValue (v));
        if (a.kind != Kind::Trigger) engine.markDirty();
        if (! id.startsWith ("pad.")) markUi (DirtyMixer);                  // strips, buses, mic...
        else if (id.endsWith (".volume")) markUi (DirtyPads);               // a pad's knob (play / stop show up by themselves)
        return true;
    }

    bool Registry::setNormalised (const String& id, double n)
    {
        Action a;
        if (! find (id, a)) { lastError = "unknown action " + id; return false; }
        return setValue (id, a.fromNorm (n));
    }

    bool Registry::setBool (const String& id, bool on) { return setValue (id, on ? 1.0 : 0.0); }

    bool Registry::trigger (const String& id)
    {
        Action a;
        if (! find (id, a)) { lastError = "unknown action " + id; return false; }
        if (a.kind == Kind::Trigger) return setValue (id, 1.0);
        if (a.kind == Kind::Toggle)  return setValue (id, (a.get && a.get() >= 0.5) ? 0.0 : 1.0);
        lastError = id + " is not a trigger or toggle";
        return false;
    }
}
