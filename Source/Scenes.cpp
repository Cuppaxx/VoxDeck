#include "Scenes.h"
#include "Engine.h"
#include "VoiceFx.h"

SceneManager::SceneManager (Engine& e) : engine (e) {}

std::unique_ptr<juce::XmlElement> SceneManager::capture() const
{
    auto x = std::make_unique<juce::XmlElement> ("State");
    x->setAttribute ("monitor", engine.monitorMode.load());
    x->setAttribute ("monitorChosen", engine.monitorChosen);
    x->setAttribute ("autoLevel", engine.safety.level.on.load());
    x->setAttribute ("board", getBoardFilter ? getBoardFilter() : juce::String());
    for (int s = 0; s < NumStrips; ++s)
    {
        auto* e = x->createNewChildElement ("Strip");
        e->setAttribute ("id", s);
        e->setAttribute ("gain", (double) engine.strips[s].gainDb.load());
        e->setAttribute ("mute", engine.strips[s].mute.load());
        juce::String r; for (int b = 0; b < NumBuses; ++b) r << (engine.strips[s].route[b].load() ? "1" : "0");
        e->setAttribute ("route", r);
    }
    for (int b = 0; b < NumBuses; ++b)
    {
        auto* e = x->createNewChildElement ("Bus");
        e->setAttribute ("id", b);
        e->setAttribute ("gain", (double) engine.buses[b].gainDb.load());
        e->setAttribute ("mute", engine.buses[b].mute.load());
    }
    {
        auto* dk = x->createNewChildElement ("Duck");
        auto& d = engine.duck;
        dk->setAttribute ("on", d.on.load());
        dk->setAttribute ("depth", (double) d.depthDb.load());
        dk->setAttribute ("threshold", (double) d.thresholdDb.load());
        dk->setAttribute ("attack", (double) d.attackMs.load());
        dk->setAttribute ("release", (double) d.releaseMs.load());
        juce::String t; for (int s = 0; s < NumStrips; ++s) t << (d.target[s].load() ? "1" : "0");
        dk->setAttribute ("targets", t);
    }
    {
        // the mic: the VOICE preset and which slots of the chain are switched on
        auto* m = x->createNewChildElement ("Mic");
        int voice = -1;
        if (auto vs = engine.micChain.findKind ("voicefx"))
            if (auto* vf = dynamic_cast<VoiceFx*> (vs->proc.get())) if (vs->enabled.load()) voice = vf->currentPreset();
        m->setAttribute ("voice", voice);
        juce::String flags; juce::StringArray names;
        for (int i = 0; i < engine.micChain.size(); ++i)
        {
            auto sl = engine.micChain.get (i);
            flags << (sl->enabled.load() ? "1" : "0");
            names.add (sl->kind == "voicefx" ? juce::String ("voicefx") : sl->name);
        }
        m->setAttribute ("slots", flags);
        m->setAttribute ("slotNames", names.joinIntoString ("|"));
    }
    x->addChildElement (engine.quick.toXml (false).release());   // QUICK FX: which are on, and their amounts
    return x;
}

Scene* SceneManager::find (int id)
{
    for (auto& s : scenes) if (s.id == id) return &s;
    return nullptr;
}

int SceneManager::indexOf (int id) const
{
    for (size_t i = 0; i < scenes.size(); ++i) if (scenes[i].id == id) return (int) i;
    return -1;
}

int SceneManager::add (const juce::String& name)
{
    Scene s;
    s.id = nextId++;
    s.name = name.isNotEmpty() ? name : "Scene " + juce::String (s.id);
    s.state = capture();
    scenes.push_back (std::move (s));
    currentId = scenes.back().id;
    engine.markDirty();
    if (onChanged) onChanged();
    return currentId;
}

void SceneManager::update (int id)
{
    if (auto* s = find (id)) { s->state = capture(); currentId = id; engine.markDirty(); if (onChanged) onChanged(); }
}

void SceneManager::rename (int id, const juce::String& name)
{
    if (auto* s = find (id)) { if (name.trim().isNotEmpty()) s->name = name.trim(); engine.markDirty(); if (onChanged) onChanged(); }
}

void SceneManager::setKey (int id, const Hotkey& k)
{
    if (auto* s = find (id)) { s->key = k; engine.markDirty(); engine.rebuildHotkeys(); if (onChanged) onChanged(); }
}

void SceneManager::remove (int id)
{
    const int i = indexOf (id);
    if (i < 0) return;
    scenes.erase (scenes.begin() + i);
    if (currentId == id) currentId = -1;
    engine.markDirty();
    engine.rebuildHotkeys();
    if (onChanged) onChanged();
}

//==============================================================================
static std::atomic<float>& gainRef (Engine& e, int i) { return i < NumStrips ? e.strips[i].gainDb : e.buses[i - NumStrips].gainDb; }

void SceneManager::applyNow (const juce::XmlElement& s, bool fadeFaders)
{
    fade = {};
    for (auto* e : s.getChildWithTagNameIterator ("Strip"))
    {
        const int id = e->getIntAttribute ("id", -1);
        if (id < 0 || id >= NumStrips) continue;
        engine.strips[id].mute = e->getBoolAttribute ("mute");
        const auto r = e->getStringAttribute ("route");
        for (int b = 0; b < NumBuses && b < r.length(); ++b) engine.strips[id].route[b] = r[b] == '1';   // the mixer ramps route changes (no clicks)
        fade.from[id] = gainRef (engine, id).load();
        fade.to[id] = e->getDoubleAttribute ("gain");
    }
    for (auto* e : s.getChildWithTagNameIterator ("Bus"))
    {
        const int id = e->getIntAttribute ("id", -1);
        if (id < 0 || id >= NumBuses) continue;
        engine.buses[id].mute = e->getBoolAttribute ("mute");
        fade.from[NumStrips + id] = gainRef (engine, NumStrips + id).load();
        fade.to[NumStrips + id] = e->getDoubleAttribute ("gain");
    }
    fade.n = NumStrips + NumBuses;
    // a scene only changes what you hear of yourself if that monitor was picked on purpose when it was saved
    if (s.getBoolAttribute ("monitorChosen", false))
    {
        engine.monitorMode = juce::jlimit (0, 2, s.getIntAttribute ("monitor", engine.monitorMode.load()));
        engine.monitorChosen = engine.monitorMode.load() != 0;
    }
    engine.safety.level.on = s.getBoolAttribute ("autoLevel", engine.safety.level.on.load());
    if (auto* dk = s.getChildByName ("Duck"))
    {
        auto& d = engine.duck;
        d.on = dk->getBoolAttribute ("on", false);
        d.depthDb = (float) juce::jlimit (-40.0, 0.0, dk->getDoubleAttribute ("depth", -12.0));
        d.thresholdDb = (float) juce::jlimit (-80.0, 0.0, dk->getDoubleAttribute ("threshold", -40.0));
        d.attackMs = (float) juce::jlimit (1.0, 500.0, dk->getDoubleAttribute ("attack", 20.0));
        d.releaseMs = (float) juce::jlimit (20.0, 5000.0, dk->getDoubleAttribute ("release", 500.0));
        const auto t = dk->getStringAttribute ("targets");
        for (int i = 0; i < NumStrips && i < t.length(); ++i) d.target[i] = t[i] == '1';
    }
    if (auto* m = s.getChildByName ("Mic"))
    {
        const int voice = m->getIntAttribute ("voice", -1);
        auto vs = engine.micChain.findKind ("voicefx");
        if (voice >= 0)
        {
            const auto names = VoiceFx::presetNames();
            if (vs == nullptr) engine.micChain.add (engine.micChain.makeVoiceFxSlot (voice));
            else if (auto* vf = dynamic_cast<VoiceFx*> (vs->proc.get()))
            {
                if (vf->currentPreset() != voice) { vf->applyPreset (voice); vs->name = "Voice: " + names[voice]; }
                vs->enabled = true;
            }
        }
        else if (vs != nullptr) vs->enabled = false;
        // the chain's on / off state, when the chain is still the one the scene was saved with
        const auto flags = m->getStringAttribute ("slots");
        const auto names = juce::StringArray::fromTokens (m->getStringAttribute ("slotNames"), "|", "");
        if (flags.length() == engine.micChain.size() && names.size() == flags.length())
            for (int i = 0; i < engine.micChain.size(); ++i)
            {
                auto sl = engine.micChain.get (i);
                if (sl->kind == "voicefx" || names[i] != sl->name) continue;
                const bool want = flags[i] == '1';
                if (sl->enabled.load() != want) engine.micChain.setPowered (sl, want);
            }
        if (engine.micChain.onChange) engine.micChain.onChange();
    }
    if (auto* q = s.getChildByName ("QuickFx")) engine.quick.fromXml (q, false);   // scenes saved before QUICK FX leave it alone
    if (setBoardFilter) setBoardFilter (s.getStringAttribute ("board"));

    if (fadeFaders && fadeMs > 0.0)
    {
        fade.start = juce::Time::getMillisecondCounterHiRes();
        stepFade (0.0);
        startTimerHz (60);
    }
    else
    {
        stopTimer();
        stepFade (1.0);
    }
}

void SceneManager::stepFade (double t)
{
    const double e = t * t * (3.0 - 2.0 * t);   // smoothstep: no sudden start or stop
    for (int i = 0; i < fade.n; ++i)
        gainRef (engine, i) = (float) (t >= 1.0 ? fade.to[i] : fade.from[i] + (fade.to[i] - fade.from[i]) * e);
}

void SceneManager::timerCallback()
{
    const double t = (juce::Time::getMillisecondCounterHiRes() - fade.start) / fadeMs;
    if (t >= 1.0) { stopTimer(); stepFade (1.0); engine.markDirty(); if (onChanged) onChanged(); return; }
    stepFade (t);
}

void SceneManager::finishFade()
{
    if (! isTimerRunning()) return;
    stopTimer();
    stepFade (1.0);
}

bool SceneManager::recall (int id, bool crossfade)
{
    auto* s = find (id);
    if (s == nullptr || s->state == nullptr) return false;
    finishFade();
    applyNow (*s->state, crossfade);
    currentId = id;
    engine.markDirty();
    if (onRecalled) onRecalled (*s);
    return true;
}

//==============================================================================
void SceneManager::ensureStarters()
{
    if (startersMade) return;
    startersMade = true;
    if (! scenes.empty()) return;
    const auto base = capture();
    if (auto* q = base->getChildByName ("QuickFx"))   // the starters are plain voice: no QUICK FX
        for (int f = 0; f < QuickFx::NumEffects; ++f) q->setAttribute (QuickFx::key (f), false);
    auto setRoute = [] (juce::XmlElement& st, int strip, int bus, bool on)
    {
        for (auto* e : st.getChildWithTagNameIterator ("Strip"))
            if (e->getIntAttribute ("id") == strip)
            {
                auto r = e->getStringAttribute ("route").paddedRight ('0', NumBuses);
                r = r.replaceSection (bus, 1, on ? "1" : "0");
                e->setAttribute ("route", r);
            }
    };
    auto duck = [] (juce::XmlElement& st, bool on, double depth)
    {
        if (auto* d = st.getChildByName ("Duck")) { d->setAttribute ("on", on); d->setAttribute ("depth", depth); }
    };
    auto make = [&] (const char* name) { auto st = std::make_unique<juce::XmlElement> (*base); Scene s; s.id = nextId++; s.name = name; s.state = std::move (st); return s; };

    {   // Gaming: music and game get out of the way when you talk
        auto s = make ("Gaming");
        s.state->setAttribute ("monitor", 0);
        s.state->setAttribute ("autoLevel", false);
        duck (*s.state, true, -8.0);
        for (auto* e : s.state->getChildWithTagNameIterator ("Strip")) if (e->getIntAttribute ("id") == StripMic) e->setAttribute ("mute", false);
        setRoute (*s.state, StripSounds, BusA1, true); setRoute (*s.state, StripSounds, BusB1, true);
        scenes.push_back (std::move (s));
    }
    {   // Streaming: your whole chain on A1, a steady voice (AUTO-LEVEL), music ducks deeper
        auto s = make ("Streaming");
        s.state->setAttribute ("monitor", 0);
        s.state->setAttribute ("autoLevel", true);
        duck (*s.state, true, -14.0);
        for (auto* e : s.state->getChildWithTagNameIterator ("Strip")) if (e->getIntAttribute ("id") == StripMic) e->setAttribute ("mute", false);
        setRoute (*s.state, StripSounds, BusA1, true); setRoute (*s.state, StripSounds, BusB1, true);
        scenes.push_back (std::move (s));
    }
    {   // Music session: no ducking; music apps (never the Discord strip) also go to B1 so your friends hear them
        auto s = make ("Music session");
        s.state->setAttribute ("monitor", 0);
        s.state->setAttribute ("autoLevel", false);
        duck (*s.state, false, -12.0);
        for (int a = 0; a < NumApps; ++a)
        {
            const auto label = engine.strips[StripApp1 + a].label;
            if (label.containsIgnoreCase ("spotify") || label.containsIgnoreCase ("music")) setRoute (*s.state, StripApp1 + a, BusB1, true);
        }
        for (auto* e : s.state->getChildWithTagNameIterator ("Strip")) if (e->getIntAttribute ("id") == StripMic) e->setAttribute ("mute", false);
        setRoute (*s.state, StripSounds, BusA1, true); setRoute (*s.state, StripSounds, BusB1, true);
        scenes.push_back (std::move (s));
    }
    engine.markDirty();
    if (onChanged) onChanged();
}

//==============================================================================
std::unique_ptr<juce::XmlElement> SceneManager::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("Scenes");
    x->setAttribute ("current", currentId);
    x->setAttribute ("starters", startersMade);
    x->setAttribute ("next", nextId);
    for (auto& s : scenes)
    {
        auto* e = x->createNewChildElement ("Scene");
        e->setAttribute ("id", s.id);
        e->setAttribute ("name", s.name);
        if (s.key.isSet()) e->setAttribute ("key", s.key.serialise());
        if (s.state != nullptr) e->addChildElement (new juce::XmlElement (*s.state));
    }
    return x;
}

void SceneManager::fromXml (const juce::XmlElement* x)
{
    stopTimer();
    scenes.clear();
    currentId = -1; startersMade = false; nextId = 1;
    if (x == nullptr) return;
    startersMade = x->getBoolAttribute ("starters", false);
    nextId = juce::jmax (1, x->getIntAttribute ("next", 1));
    for (auto* e : x->getChildWithTagNameIterator ("Scene"))
    {
        Scene s;
        s.id = e->getIntAttribute ("id", nextId++);
        s.name = e->getStringAttribute ("name");
        s.key = Hotkey::parse (e->getStringAttribute ("key"));
        if (auto* st = e->getChildByName ("State")) s.state = std::make_unique<juce::XmlElement> (*st);
        else continue;
        nextId = juce::jmax (nextId, s.id + 1);
        scenes.push_back (std::move (s));
    }
    currentId = x->getIntAttribute ("current", -1);
    if (indexOf (currentId) < 0) currentId = -1;
}
