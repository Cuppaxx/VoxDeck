// Engine: the APP strips' sources (device loopback, or per-process capture from AppCapture.h).
#include "Engine.h"

void Engine::startAppStrip (int a)
{
    const auto& s = devices.apps[a];
    if (! s.on || noInputs) return;   // snapshots / tests never capture anything
    if (s.sourceType == AppCap::SourceDevice || ! AppCap::isSupported())
    {
        appCapture[a].start (s.device);   // older Windows: device loopback is all there is
        return;
    }
    appSource[a].setConfig (appConfig (a));
    appSource[a].start();
}

void Engine::stopAppStrips()
{
    for (auto& c : appCapture) c.stop();
    for (auto& s : appSource) s.stop();
}

bool Engine::pullAppStrip (int a, juce::AudioBuffer<float>& d, int n, double sr)
{
    if (appSource[a].isRunning())
    {
        appSource[a].pull (d.getWritePointer (0), d.getWritePointer (1), n, sr);
        return true;
    }
    if (appCapture[a].isRunning())
    {
        appCapture[a].getFifo().pull (d.getWritePointer (0), d.getWritePointer (1), n, sr);
        return true;
    }
    return false;
}

AppCap::Config Engine::appConfig (int a)
{
    AppCap::Config c;
    const auto& s = devices.apps[a];
    c.type = s.sourceType;
    c.targets = s.targets;
    if (c.type == AppCap::SourceEverything)
        for (int b = 0; b < NumApps; ++b)
        {
            const auto& o = devices.apps[b];
            if (b == a || ! o.on) continue;
            if (o.sourceType == AppCap::SourceApps) c.excluded.insert (c.excluded.end(), o.targets.begin(), o.targets.end());
            else if (o.sourceType == AppCap::SourceDevice) c.excludedDevices.addIfNotAlreadyThere (appDeviceName (b));
        }
    return c;
}

void Engine::setAppSourceType (int a, int type)
{
    auto& s = devices.apps[a];
    // In Apps / Everything else the programs still play to your headphones themselves, so A1 would double them.
    // Back on device loopback the app plays into a device you don't hear, so A1 comes back on.
    if (type != AppCap::SourceDevice && s.sourceType == AppCap::SourceDevice) strips[StripApp1 + a].route[BusA1] = false;
    if (type == AppCap::SourceDevice && s.sourceType != AppCap::SourceDevice) strips[StripApp1 + a].route[BusA1] = true;
    s.sourceType = type;
    s.on = true;
    markDirty();
}

void Engine::updateAppSources()
{
    for (int a = 0; a < NumApps; ++a)
        if (appSource[a].isRunning()) appSource[a].setConfig (appConfig (a));
    markDirty();
}

juce::String Engine::appSourceLine (int a, juce::String* tooltip)
{
    const auto& s = devices.apps[a];
    juce::String line, tip;
    if (! s.on)
    {
        line = "off - click to pick";
        tip = "Click to pick what this strip captures";
    }
    else if (s.sourceType == AppCap::SourceApps)
    {
        if (s.targets.empty()) line = "apps - click to pick";
        else line = s.targets.front().describe() + (s.targets.size() > 1 ? " +" + juce::String ((int) s.targets.size() - 1) : juce::String());
        juce::StringArray all; for (auto& t : s.targets) all.add (t.describe());
        tip = "Captures these apps directly: " + (all.isEmpty() ? juce::String ("(none picked)") : all.joinIntoString (", "))
              + "\n" + appStatus (a) + "\nClick to change.";
    }
    else if (s.sourceType == AppCap::SourceEverything)
    {
        line = "everything else";
        tip = "Captures every app that plays sound, except VoxDeck and the apps on the other strips.\n" + appStatus (a) + "\nClick to change.";
    }
    else
    {
        line = s.device.isEmpty() ? juce::String ("default output") : s.device;
        tip = "Captures everything played on: " + line + "\nClick to change. Point an app at that device in Windows > Sound > App volume and device preferences.";
    }
    if (tooltip != nullptr) *tooltip = tip;
    return line;
}

void Engine::saveAppSource (int a, juce::XmlElement& e) const
{
    const auto& s = devices.apps[a];
    const char* names[] = { "device", "apps", "everything" };
    e.setAttribute ("source", names[juce::jlimit (0, 2, s.sourceType)]);
    for (auto& t : s.targets)
    {
        auto* x = e.createNewChildElement ("Target");
        x->setAttribute ("exe", t.exe);
        if (t.path.isNotEmpty()) x->setAttribute ("path", t.path);
    }
}

void Engine::saveAppVolumes (juce::XmlElement& root) const
{
    const auto locks = appMixer.getLocks();
    if (locks.empty()) return;   // nothing pinned: nothing saved (Windows owns the volumes)
    auto* e = root.createNewChildElement ("AppVolumes");
    for (auto& l : locks)
    {
        auto* x = e->createNewChildElement ("Pin");
        x->setAttribute ("exe", l.target.exe);
        if (l.target.path.isNotEmpty()) x->setAttribute ("path", l.target.path);
        x->setAttribute ("volume", (double) l.volume);
        x->setAttribute ("mute", l.mute);
    }
}

void Engine::loadAppVolumes (const juce::XmlElement& root)
{
    std::vector<AppCap::VolumeLock> locks;
    if (auto* e = root.getChildByName ("AppVolumes"))
        for (auto* x : e->getChildWithTagNameIterator ("Pin"))
            if (x->getStringAttribute ("exe").isNotEmpty())
                locks.push_back ({ { x->getStringAttribute ("exe"), x->getStringAttribute ("path") },
                                   (float) x->getDoubleAttribute ("volume", 1.0), x->getBoolAttribute ("mute") });
    appMixer.setLocks (std::move (locks));
}

void Engine::loadAppSource (int a, const juce::XmlElement& e)
{
    auto& s = devices.apps[a];
    const auto src = e.getStringAttribute ("source", "device");   // older sessions: device loopback, as before
    s.sourceType = src == "apps" ? AppCap::SourceApps : src == "everything" ? AppCap::SourceEverything : AppCap::SourceDevice;
    s.targets.clear();
    for (auto* x : e.getChildWithTagNameIterator ("Target"))
        if (x->getStringAttribute ("exe").isNotEmpty())
            s.targets.push_back ({ x->getStringAttribute ("exe"), x->getStringAttribute ("path") });
}
