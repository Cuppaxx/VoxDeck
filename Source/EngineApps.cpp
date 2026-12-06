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

//==============================================================================
// ROUTING CHECK: what new users get wrong, in plain words. A1 / A2 = what you hear, B1 = your Discord mic (it plays
// into CABLE Input; Discord's Input Device = CABLE Output), B2 = the game mic.
static bool routingIsCable (const juce::String& d)       // VB-CABLE's playback side: "CABLE Input (VB-Audio Virtual Cable)", "CABLE-A Input"...
{
    return d.containsIgnoreCase ("CABLE Input") || (d.startsWithIgnoreCase ("CABLE") && d.containsIgnoreCase ("VB-Audio"));
}

static bool routingIsVirtual (const juce::String& d)     // a device nobody listens to
{
    return routingIsCable (d) || d.containsIgnoreCase ("VB-Audio") || d.containsIgnoreCase ("VoiceMeeter")
        || d.containsIgnoreCase ("Steam Streaming") || d.containsIgnoreCase ("Virtual");
}

static bool routingIsDiscord (const juce::String& exe)   // Discord.exe, DiscordPTB.exe, DiscordCanary.exe
{
    return exe.startsWithIgnoreCase ("Discord");
}

static juce::String routingShortName (const juce::String& d)   // "CABLE Input (VB-Audio Virtual Cable)" -> "CABLE Input"
{
    const auto s = d.upToFirstOccurrenceOf (" (", false, false).trim();
    return s.isNotEmpty() ? s : d;
}

Engine::RoutingFacts Engine::routingFacts (bool scanApps)
{
    RoutingFacts f;
    std::unique_ptr<juce::AudioIODeviceType> t (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::shared));
    if (t != nullptr)
    {
        t->scanForDevices();
        f.outs = t->getDeviceNames (false);
        f.defaultOut = f.outs[t->getDefaultDeviceIndex (false)];
    }
    f.perAppCapture = AppCap::isSupported();
    // Windows keeps an app's sessions on every device it ever played to until it quits: only running streams say
    // where it plays now (the idle ones go in the bug report, marked as such)
    auto addApp = [&f] (const juce::String& exe, const juce::StringArray& all, const juce::StringArray& active)
    {
        juce::StringArray idle;
        for (auto& dv : all) if (! active.contains (dv)) idle.add (dv);
        f.appDevices.push_back ({ exe, active });
        f.appIdleDevices.push_back ({ exe, idle });
    };
    if (appMixer.isRunning() && appMixer.revision() > 0)   // the APPS mixer already knows: no scan of our own
    {
        for (auto& r : appMixer.rows()) if (r.running) addApp (r.exe, r.devices, r.activeDevices);
        f.appsKnown = true;
    }
    else if (scanApps)
    {
        for (auto& s : AppCap::listSessions()) addApp (s.exe, s.devices, s.activeDevices);
        f.appsKnown = true;
    }
    f.voicemeeter = AppCap::runningExes ({ "voicemeeter" });
    return f;
}

std::vector<Engine::RoutingProblem> Engine::routingProblems (const RoutingFacts& f)
{
    using P = RoutingProblem;
    std::vector<P> out;
    const auto& d = devices;
    const bool asio = isAsio();   // A1 is the ASIO driver's outputs then, not a1Out
    auto present = [&] (const juce::String& dev) { return f.outs.isEmpty() || f.outs.contains (dev); };   // no list: assume it's there
    auto appDevice = [&] (int a) { return d.apps[a].device.isNotEmpty() ? d.apps[a].device : f.defaultOut; };
    juce::String cable;
    for (auto& o : f.outs) if (o.containsIgnoreCase ("CABLE Input")) { cable = o; break; }
    if (cable.isEmpty()) for (auto& o : f.outs) if (routingIsCable (o)) { cable = o; break; }
    juce::StringArray discordDevices;   // where Discord plays (when known)
    for (auto& [exe, devs] : f.appDevices) if (routingIsDiscord (exe)) discordDevices.addArray (devs);
    discordDevices.removeDuplicates (true);

    // 1. A1: what you hear
    if (! asio)
    {
        const bool none = d.a1Out.isEmpty(), gone = ! none && ! present (d.a1Out), toCable = ! none && routingIsCable (d.a1Out);
        if (none || gone || toCable)
        {
            P p;
            p.key = "a1"; p.fix = P::FixPickA1;
            p.text = toCable ? juce::String ("You hear nothing: A1 plays into CABLE, pick your headphones")
                   : gone ? juce::String ("You hear nothing: your headphones (A1) aren't connected")
                          : juce::String ("You hear nothing: pick your headphones for A1");
            p.detail = (toCable ? "A1 is set to \"" + d.a1Out + "\", the virtual cable Discord listens to - so Discord gets everything you hear and you hear none of it. "
                        : gone ? "A1 is set to \"" + d.a1Out + "\", which isn't plugged in (or was renamed). "
                               : juce::String ("A1 has no device. "))
                     + "A1 is what you hear: your own voice, your sounds and the APP strips. Pick your headphones or speakers for A1.";
            if (f.defaultOut.isNotEmpty() && ! routingIsVirtual (f.defaultOut) && f.defaultOut != d.b1Out && f.defaultOut != d.b2Out)
            {
                p.device = f.defaultOut;
                p.fixLabel = "Use the Windows default for A1: " + f.defaultOut;
            }
            out.push_back (p);
        }
    }

    // 2. B1: your Discord mic
    {
        const bool none = d.b1Out.isEmpty(), gone = ! none && ! present (d.b1Out);
        const bool toA1 = ! none && ! gone && ! asio && d.b1Out == d.a1Out && ! routingIsCable (d.b1Out);
        if (none || gone || toA1)
        {
            P p;
            p.key = "b1";
            const juce::String why = none ? juce::String ("B1 has no device")
                                   : gone ? "B1 is set to \"" + d.b1Out + "\", which isn't there any more"
                                          : "B1 plays into your headphones (" + d.b1Out + "), the same device as A1";
            if (cable.isNotEmpty())
            {
                p.fix = P::FixPickB1; p.device = cable;
                p.text = "Discord can't hear you: pick CABLE Input for B1";
                p.detail = why + ". B1 is your Discord mic: VoxDeck plays it into \"" + cable + "\" and Discord listens to CABLE Output "
                           "(Discord > User Settings > Voice & Video > Input Device).";
                p.fixLabel = "Send B1 to " + cable;
            }
            else
            {
                p.fix = P::FixInstallCable;
                p.text = "Discord can't hear you: install VB-CABLE";
                p.detail = why + ". B1 is your Discord mic, and it needs VB-CABLE, a free virtual cable: VoxDeck plays B1 into CABLE Input "
                           "and Discord listens to CABLE Output. Install it, restart VoxDeck, then pick CABLE Input for B1.";
                p.fixLabel = "Get VB-CABLE (free) from vb-audio.com...";
            }
            out.push_back (p);
        }
    }

    // 3. the mic itself goes to B1
    if (! strips[StripMic].route[BusB1].load())
    {
        P p;
        p.key = "mic-b1"; p.fix = P::FixMicB1On; p.strip = StripMic;
        p.text = "Discord can't hear your mic: MIC isn't sent to B1";
        p.detail = "The MIC strip's B1 key is off, so your voice never reaches B1, your Discord mic.";
        p.fixLabel = "Turn B1 on for MIC";
        out.push_back (p);
    }

    // 4. Discord (your friends) sent to B1: they hear themselves
    bool discordClaimed = false;   // a strip of its own captures Discord (Everything else leaves it out then)
    for (int a = 0; a < NumApps; ++a)
    {
        const auto& s = d.apps[a];
        if (! s.on) continue;
        if (s.sourceType == AppCap::SourceApps) for (auto& t : s.targets) discordClaimed = discordClaimed || routingIsDiscord (t.exe);
        if (s.sourceType == AppCap::SourceDevice && (s.label.containsIgnoreCase ("DISCORD") || discordDevices.contains (appDevice (a)))) discordClaimed = true;
    }
    for (int a = 0; a < NumApps; ++a)
    {
        const auto& s = d.apps[a];
        if (! s.on || ! strips[StripApp1 + a].route[BusB1].load()) continue;
        bool discord = false, viaEverything = false;
        if (s.sourceType == AppCap::SourceApps)
            for (auto& t : s.targets) discord = discord || routingIsDiscord (t.exe);
        else if (s.sourceType == AppCap::SourceDevice)
            discord = s.label.containsIgnoreCase ("DISCORD") || discordDevices.contains (appDevice (a));
        else
            viaEverything = discord = ! discordClaimed && ! discordDevices.isEmpty();   // Everything else: Discord too (when it plays), unless another strip has it
        if (! discord) continue;
        P p;
        p.key = "discord-b1"; p.fix = P::FixStripB1Off; p.strip = StripApp1 + a;
        p.text = viaEverything ? "Friends hear themselves: " + s.label + " sends Discord to B1"
                               : juce::String ("Friends hear themselves: Discord is sent to your Discord mic (B1)");
        p.detail = viaEverything
            ? s.label + " captures every app except the ones on other strips, and no strip has Discord - so your friends' voices go to B1, "
                        "your Discord mic, and straight back to them. Turn B1 off here, or give Discord a strip of its own (click a strip's "
                        "source line > Apps > Discord.exe)."
            : s.label + " carries Discord (your friends' voices) and is routed to B1, your Discord mic, so they hear themselves with a delay. "
                        "Discord belongs on A1 (what you hear) only.";
        p.fixLabel = "Turn B1 off on " + s.label;
        out.push_back (p);
    }

    // 5. Discord's own Output Device is the cable (or B1 / B2): nothing VoxDeck can change
    if (f.appsKnown)
    {
        juce::String into;
        for (auto& dev : discordDevices)
            if (dev.isNotEmpty() && dev != f.defaultOut && (routingIsCable (dev) || dev == d.b1Out || dev == d.b2Out)) { into = dev; break; }
        if (into.isNotEmpty())
        {
            P p;
            p.key = "discord-out";
            p.text = "Discord's Output Device is " + routingShortName (into) + ": set it to your headphones";
            p.detail = "Discord plays your friends into \"" + into + "\" - " + juce::String (into == d.b1Out ? "that's B1, your Discord mic, so they hear themselves"
                                                                                                  : into == d.b2Out ? "that's B2, your game mic" : "a virtual cable, so you don't hear them")
                     + ". In Discord > User Settings > Voice & Video, set Output Device to your headphones (or Default) and keep Input Device "
                       "on CABLE Output. Changed it just now? Restart Discord to clear this.";
            out.push_back (p);   // no fixLabel: it's Discord's own setting
        }
    }

    // 6. Windows' default output is the cable: every app plays to your friends
    if (f.defaultOut.isNotEmpty() && f.defaultOut != d.a1Out && (routingIsCable (f.defaultOut) || f.defaultOut == d.b1Out || f.defaultOut == d.b2Out))
    {
        P p;
        p.key = "default-cable"; p.fix = P::FixSoundSettings;
        p.text = "Windows plays everything into " + routingShortName (f.defaultOut) + ": friends hear your PC";
        p.detail = "Your Windows default playback device is \"" + f.defaultOut + "\" - " + juce::String (f.defaultOut == d.b2Out ? "B2, your game mic" : "your Discord mic")
                 + ". Every app on Default (games, browser, Discord) plays into it instead of your headphones. In Windows > Sound > Output, choose your headphones.";
        p.fixLabel = "Open Windows Sound settings...";
        out.push_back (p);
    }

    // 7. an APP strip loopback-captures the A1 device: everything you hear, VoxDeck included
    if (! asio && d.a1Out.isNotEmpty())
        for (int a = 0; a < NumApps; ++a)
        {
            const auto& s = d.apps[a];
            const bool deviceMode = s.sourceType == AppCap::SourceDevice || ! f.perAppCapture;   // older Windows: always device loopback
            if (! s.on || ! deviceMode || appDevice (a) != d.a1Out) continue;
            const bool toB1 = strips[StripApp1 + a].route[BusB1].load();
            P p;
            p.key = "echo"; p.strip = StripApp1 + a; p.serious = toB1;
            p.text = s.label + " records everything you hear (A1's device)";
            p.detail = s.label + " captures \"" + d.a1Out + "\", which is also A1 - your headphones. That's everything you hear: Discord, games and VoxDeck "
                       "itself. Sent back to A1 it would echo forever (VoxDeck keeps its A1 off)" + juce::String (toB1 ? ", and on B1 your friends hear themselves" : "") + ".";
            if (f.perAppCapture)
            {
                juce::String exe = s.label.containsIgnoreCase ("DISCORD") ? "Discord.exe" : s.label.containsIgnoreCase ("SPOTIFY") ? "Spotify.exe" : "";
                for (int b = 0; b < NumApps && exe.isNotEmpty(); ++b)   // another strip has that app already: Everything else instead
                    if (b != a && d.apps[b].on && d.apps[b].sourceType == AppCap::SourceApps)
                        for (auto& t : d.apps[b].targets) if (t.exe.equalsIgnoreCase (exe)) exe = {};
                p.fix = P::FixAppSource; p.exe = exe;
                p.fixLabel = "Switch " + s.label + " to " + (exe.isEmpty() ? juce::String ("Everything else") : exe) + " (per-app capture, no device needed)";
            }
            else
                p.detail << " Point it at a device you don't listen to (click the strip's device line), e.g. a VB-Audio or Steam Streaming device, "
                            "and send apps there in Windows > Sound > App volume and device preferences.";
            out.push_back (p);
        }

    // the app an APP strip is named after ("" for DESKTOP and other names): the per-app fix gives it that app
    auto appFor = [&] (int a)
    {
        const auto& s = d.apps[a];
        juce::String exe = s.label.containsIgnoreCase ("DISCORD") ? "Discord.exe" : s.label.containsIgnoreCase ("SPOTIFY") ? "Spotify.exe" : "";
        for (int b = 0; b < NumApps && exe.isNotEmpty(); ++b)   // another strip has that app already
            if (b != a && d.apps[b].on && d.apps[b].sourceType == AppCap::SourceApps)
                for (auto& t : d.apps[b].targets) if (t.exe.equalsIgnoreCase (exe)) exe = {};
        return exe;
    };

    // 8. Windows' default output is the device a named APP strip captures: every app comes out of that strip
    if (f.defaultOut.isNotEmpty() && (asio || f.defaultOut != d.a1Out) && ! routingIsCable (f.defaultOut) && f.defaultOut != d.b1Out && f.defaultOut != d.b2Out)
        for (int a = 0; a < NumApps; ++a)
        {
            const auto& s = d.apps[a];
            const bool deviceMode = s.sourceType == AppCap::SourceDevice || ! f.perAppCapture;
            const bool named = s.label.containsIgnoreCase ("DISCORD") || s.label.containsIgnoreCase ("SPOTIFY");
            if (! s.on || ! deviceMode || ! named || appDevice (a) != f.defaultOut) continue;
            const bool toB1 = strips[StripApp1 + a].route[BusB1].load();
            P p;
            p.key = "default-into-strip"; p.strip = StripApp1 + a; p.serious = toB1;
            p.text = "Everything on your PC plays into " + s.label;
            p.detail = "Windows' default output is \"" + f.defaultOut + "\", the device " + s.label + " captures - so every app on Default (games, browser, "
                       "desktop sounds) comes out of the " + s.label + " strip, not just " + s.label.toLowerCase() + "."
                     + juce::String (toB1 ? " It's on B1 too, so your friends hear your whole PC." : "");
            if (f.perAppCapture)
            {
                const auto exe = appFor (a);
                p.fix = P::FixAppSource; p.exe = exe;
                p.fixLabel = "Switch " + s.label + " to " + (exe.isEmpty() ? juce::String ("Everything else") : exe) + " (per-app capture, no device needed)";
            }
            else
            {
                p.fix = P::FixSoundSettings;
                p.detail << " In Windows > Sound > Output, choose your headphones (or the device DESKTOP captures).";
                p.fixLabel = "Open Windows Sound settings...";
            }
            out.push_back (p);
        }

    // 9. an APP strip that captures something but goes nowhere: you never hear it
    if (f.appsKnown)
        for (int a = 0; a < NumApps; ++a)
        {
            const auto& s = d.apps[a];
            const bool deviceMode = s.sourceType == AppCap::SourceDevice || ! f.perAppCapture;
            if (! s.on || ! deviceMode || strips[StripApp1 + a].mute.load()) continue;
            bool routed = false;
            for (int b = 0; b < NumBuses; ++b) routed = routed || strips[StripApp1 + a].route[b].load();
            if (routed) continue;
            const auto dev = appDevice (a);
            juce::String who;   // an app playing into that device right now
            for (auto& [exe, devs] : f.appDevices) if (devs.contains (dev) && ! exe.startsWithIgnoreCase ("VoxDeck")) { who = exe; break; }
            if (who.isEmpty()) continue;
            P p;
            p.key = "strip-silent"; p.strip = StripApp1 + a; p.serious = false;
            p.text = s.label + " goes nowhere: you don't hear " + who;
            p.detail = who + " plays into \"" + dev + "\", which " + s.label + " captures - but " + s.label + " isn't sent to A1 or anywhere else, "
                       "so you never hear it. Turn A1 on for " + s.label + " (what you hear).";
            p.fix = P::FixStripA1On;
            p.fixLabel = "Turn A1 on for " + s.label;
            out.push_back (p);
        }

    // 11. a stereo mic with the voice on one side only: Discord hears you in one ear
    if (devices.micChannels == 2)
    {
        const int side = micOneSided();
        if (side == 0 || side == 1)
        {
            P p;
            p.key = "mic-one-side"; p.fix = P::FixMicMono; p.micSide = side; p.serious = true;
            p.text = juce::String ("Your mic is only in the ") + (side == 0 ? "left" : "right") + " ear: make it mono";
            p.detail = juce::String ("MIC is set to stereo (two inputs), but only the ") + (side == 0 ? "first" : "second")
                     + " input has your voice - so Discord and everyone else hear you in one ear. Most mics are mono: use Mono for that input.";
            p.fixLabel = juce::String ("Make the mic mono (") + (side == 0 ? "first" : "second") + " input, both ears)";
            out.push_back (p);
        }
    }

    // 10. Voicemeeter runs too: both pick up the same virtual devices and both play to your headphones
    if (! f.voicemeeter.isEmpty())
    {
        P p;
        p.key = "voicemeeter"; p.serious = false;
        p.text = "Voicemeeter is running too: you may hear things twice";
        p.detail = "Voicemeeter (" + f.voicemeeter.joinIntoString (", ") + ") is open alongside VoxDeck. Both pick up the same virtual devices and both "
                   "play to your headphones, so sounds can double or echo, and Voicemeeter can hold your audio interface. VoxDeck replaces "
                   "Voicemeeter: close it (system tray > Voicemeeter > Exit) and turn off its \"start with Windows\". If you use it on purpose, "
                   "make sure only one of them plays each app to your headphones.";
        out.push_back (p);   // no fixLabel: VoxDeck doesn't close other programs
    }

    std::stable_partition (out.begin(), out.end(), [] (const P& p) { return p.serious; });   // red ones first
    return out;
}

bool Engine::applyRoutingFix (const RoutingProblem& p, bool& needsApply)
{
    using P = RoutingProblem;
    needsApply = false;
    switch (p.fix)
    {
        case P::FixPickA1:
            if (p.device.isEmpty()) return false;   // nothing safe to pick: the UI opens the A1 picker
            devices.a1Out = p.device;
            needsApply = true;
            break;
        case P::FixPickB1:
            if (p.device.isEmpty()) return false;
            devices.b1Out = p.device;
            needsApply = true;
            break;
        case P::FixStripB1Off:
        case P::FixMicB1On:
            if (p.strip < 0 || p.strip >= NumStrips) return false;
            strips[p.strip].route[BusB1] = p.fix == P::FixMicB1On;
            break;
        case P::FixMicMono:
            if (p.micSide != 0 && p.micSide != 1) return false;
            setMicMono (p.micSide);   // live: both inputs are open in stereo
            return true;              // setMicMono marks the session dirty
        case P::FixStripA1On:
            if (p.strip < 0 || p.strip >= NumStrips) return false;
            strips[p.strip].route[BusA1] = true;
            break;
        case P::FixAppSource:
        {
            if (! isAppStrip (p.strip)) return false;
            const int a = p.strip - StripApp1;
            auto& s = devices.apps[a];
            if (p.exe.isNotEmpty()) { AppCap::Target t; t.exe = p.exe; s.targets.clear(); s.targets.push_back (t); }
            setAppSourceType (a, p.exe.isEmpty() ? AppCap::SourceEverything : AppCap::SourceApps);   // A1 goes off: the apps play to you themselves
            needsApply = true;   // restarts the strip's capture
            break;
        }
        default:
            return false;   // VB-CABLE download, Windows / Discord settings: the user does it
    }
    markDirty();
    return true;
}

juce::String Engine::routingReport (const std::vector<RoutingProblem>& list)
{
    if (list.empty()) return "Routing check: no problems found\n";
    juce::String s;
    s << "Routing check: " << (int) list.size() << (list.size() == 1 ? " problem\n" : " problems\n");
    for (auto& p : list)
    {
        s << "  " << (p.serious ? "[!] " : "[-] ") << p.text << "  (" << p.key << ")\n";
        s << "      " << p.detail << "\n";
    }
    return s;
}
