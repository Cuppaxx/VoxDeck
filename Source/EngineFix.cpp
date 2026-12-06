// FIX MY SETUP: one click (Menu > Fix my setup automatically..., VoxDeck.exe --fix-setup, the "VoxDeck Fixer" exe)
// that turns a Voicemeeter-style setup into the standard VoxDeck one. See Engine::autoFixSetup in Engine.h.
#include "Engine.h"
#include <algorithm>

namespace
{
    bool fixIsCable (const juce::String& d)      // VB-CABLE's playback side (same rule as the routing check)
    {
        return d.containsIgnoreCase ("CABLE Input") || (d.startsWithIgnoreCase ("CABLE") && d.containsIgnoreCase ("VB-Audio"));
    }

    bool fixIsVirtual (const juce::String& d)    // a device nobody listens to (Voicemeeter, VB-Audio, Steam Streaming...)
    {
        return fixIsCable (d) || d.containsIgnoreCase ("VB-Audio") || d.containsIgnoreCase ("VoiceMeeter")
            || d.containsIgnoreCase ("Steam Streaming") || d.containsIgnoreCase ("Virtual");
    }

    bool fixIsDiscord (const juce::String& exe) { return exe.startsWithIgnoreCase ("Discord"); }

    juce::String fixShortName (const juce::String& d)   // "CABLE Input (VB-Audio Virtual Cable)" -> "CABLE Input"
    {
        const auto s = d.upToFirstOccurrenceOf (" (", false, false).trim();
        return s.isNotEmpty() ? s : d;
    }
}

Engine::FixReport Engine::autoFixSetup (const RoutingFacts& f)
{
    using P = RoutingProblem;
    FixReport r;
    auto& d = devices;
    const bool asio = isAsio();

    // 1. APP strips: the standard trio, with per-app capture, wherever a strip loopbacks a device that can't be right
    {
        static_assert (NumApps == 3, "the standard trio is DESKTOP / DISCORD / SPOTIFY");
        const char* labels[NumApps] = { "DESKTOP", "DISCORD", "SPOTIFY" };
        const char* exes[NumApps] = { "", "Discord.exe", "Spotify.exe" };   // "" = everything else
        juce::String why[NumApps];
        for (int a = 0; a < NumApps; ++a)
        {
            const auto& s = d.apps[a];
            if (! s.on || s.sourceType != AppCap::SourceDevice) continue;
            const auto dev = s.device.isNotEmpty() ? s.device : f.defaultOut;
            if (s.device.isEmpty() || (dev.isNotEmpty() && dev == f.defaultOut))
                why[a] = "Windows' default output (\"" + fixShortName (dev.isNotEmpty() ? dev : juce::String ("Default")) + "\") - everything you hear";
            else if (dev.containsIgnoreCase ("VoiceMeeter"))
                why[a] = "the Voicemeeter device \"" + fixShortName (dev) + "\"";
            else if (fixIsVirtual (dev))
                why[a] = "the virtual device \"" + fixShortName (dev) + "\"";
            else if (! asio && d.a1Out.isNotEmpty() && dev == d.a1Out)
                why[a] = "\"" + fixShortName (dev) + "\", A1's device - everything you hear";
            else if (f.outs.size() > 0 && ! f.outs.contains (dev))
                why[a] = "\"" + fixShortName (dev) + "\", which isn't connected";
        }
        bool any = false;
        for (auto& w : why) any = any || w.isNotEmpty();
        if (any && ! f.perAppCapture)
        {
            r.youDo.add ("Update Windows (Windows 10 version 2004 or newer) so VoxDeck can capture single apps: DESKTOP / DISCORD / SPOTIFY stay on their "
                         "devices until then (click a strip's device line to pick another one).");
        }
        else if (any)
        {
            // what the strips that stay as they are already capture: never give two strips the same app
            juce::StringArray taken;   // exe names; "" = Everything else
            for (int a = 0; a < NumApps; ++a)
            {
                const auto& s = d.apps[a];
                if (why[a].isNotEmpty() || ! s.on) continue;
                if (s.sourceType == AppCap::SourceEverything) taken.add (juce::String());
                else if (s.sourceType == AppCap::SourceApps) for (auto& t : s.targets) taken.add (t.exe.toLowerCase());
            }
            auto isTaken = [&] (const juce::String& exe) { return taken.contains (exe.toLowerCase()); };
            for (int a = 0; a < NumApps; ++a)
            {
                if (why[a].isEmpty()) continue;
                auto& s = d.apps[a];
                auto& strip = strips[StripApp1 + a];
                const auto oldLabel = s.label;
                int pick = isTaken (exes[a]) ? -1 : a;
                for (int k = 0; k < NumApps && pick < 0; ++k) if (! isTaken (exes[k])) pick = k;
                if (pick < 0)   // every app of the trio has a strip already: this one would only double one of them
                {
                    s.on = false;
                    r.changed.add (oldLabel + ": turned off - it captured " + why[a] + ", and the other strips already capture what it would");
                    r.needsApply = true;
                    continue;
                }
                const juce::String exe (exes[pick]);
                taken.add (exe.toLowerCase());
                s.label = labels[pick];
                strip.label = labels[pick];
                s.device = {};
                s.targets.clear();
                if (exe.isNotEmpty()) { AppCap::Target t; t.exe = exe; s.targets.push_back (t); }
                setAppSourceType (a, exe.isEmpty() ? AppCap::SourceEverything : AppCap::SourceApps);   // also turns the strip on
                strip.route[BusA1] = false;                       // the app keeps playing to your headphones: A1 would double it
                if (fixIsDiscord (exe)) strip.route[BusB1] = false;   // Discord into Discord: your friends would hear themselves
                r.changed.add ((oldLabel != s.label ? oldLabel + " -> " : juce::String()) + s.label + ": "
                               + (exe.isEmpty() ? juce::String ("every app except the ones on the other strips") : exe.upToLastOccurrenceOf (".", false, false))
                               + " (per-app capture) instead of " + why[a]);
                r.needsApply = true;   // restarts the strip's capture
            }
            if (r.needsApply)
                r.changed.add ("A1 is off on those strips: the apps keep playing to your headphones themselves, so you don't hear them twice");
        }
    }

    // 2. every routing problem VoxDeck can fix by itself (the same one-click fixes HARDWARE OUT offers)
    {
        juce::StringArray done;   // key + strip: a fix that didn't clear its problem isn't applied again
        for (int pass = 0; pass < 5; ++pass)
        {
            bool applied = false;
            std::vector<int> touched;   // one fix per strip per pass (two problems on one strip can share a fix)
            for (auto& p : routingProblems (f))
            {
                if (p.fixLabel.isEmpty() || p.fix == P::FixNone || p.fix == P::FixInstallCable || p.fix == P::FixSoundSettings) continue;
                if (p.strip >= 0 && std::find (touched.begin(), touched.end(), p.strip) != touched.end()) continue;
                const auto id = p.key + ":" + juce::String (p.strip);
                if (done.contains (id)) continue;
                done.add (id);
                bool na = false;
                if (! applyRoutingFix (p, na)) continue;
                if (p.strip >= 0) touched.push_back (p.strip);
                r.needsApply = r.needsApply || na;
                r.changed.add (p.fixLabel + "  (" + p.text + ")");
                applied = true;
            }
            if (! applied) break;   // nothing left that VoxDeck can fix
        }
    }

    // 3. the mic: stereo puts a single (mono) mic in one ear - most mics are mono
    if (d.micChannels == 2)
    {
        const int side = micOneSided() == 1 ? 1 : 0;   // the one-sided detector heard only the right input: keep that one
        setMicMono (side);
        const auto name = side == 1 ? d.micInBName : d.micInAName;
        r.changed.add ("MIC: mono (" + (name.isNotEmpty() ? name : "input " + juce::String ((side == 1 ? d.micInB : d.micInA) + 1))
                       + ") instead of stereo - with one mic, stereo puts your voice in one ear only");
        r.needsApply = true;   // closes the unused second input (the sound is right even before that)
    }

    // 4. what only you can do, in plain words
    const auto left = routingProblems (f);
    auto has = [&left] (const juce::String& key) { for (auto& p : left) if (p.key == key) return true; return false; };
    if (! f.voicemeeter.isEmpty())
        r.youDo.add ("Close Voicemeeter (" + f.voicemeeter.joinIntoString (", ") + " is running): VoxDeck replaces it, and with both running you hear "
                     "everything twice. Right-click its tray icon > Exit, and turn off its start with Windows (Task Manager > Startup apps > Voicemeeter > Disable).");
    const juce::String phones = ! asio && d.a1Out.isNotEmpty() && ! fixIsVirtual (d.a1Out) ? "your headphones (" + fixShortName (d.a1Out) + ")"
                                                                                             : juce::String ("your headphones");
    const bool defaultWrong = f.defaultOut.isNotEmpty()
                           && (fixIsVirtual (f.defaultOut) || f.defaultOut == d.b1Out || f.defaultOut == d.b2Out);
    if (defaultWrong)
    {
        r.youDo.add ("Windows Sound > Output: choose " + phones + ". It's \"" + fixShortName (f.defaultOut) + "\" now, so apps play into "
                     + (fixIsCable (f.defaultOut) || f.defaultOut == d.b1Out ? juce::String ("your Discord mic") : juce::String ("a device nobody listens to"))
                     + " instead of your headphones. VoxDeck can't change Windows' default device for you.");
        r.soundSettings = true;
    }
    for (auto& p : left)
    {
        if (p.key == "voicemeeter" || p.key == "discord-out") continue;   // covered by the Voicemeeter / Discord lines
        if (p.fix == P::FixSoundSettings) { r.soundSettings = true; if (defaultWrong) continue; }
        if (p.fixLabel.isNotEmpty() && p.fix != P::FixInstallCable && p.fix != P::FixSoundSettings) continue;   // fixable: tried above
        r.youDo.add (p.text + ". " + p.detail);
    }
    {
        const juce::String cableOut = fixIsCable (d.b1Out) ? d.b1Out.replace ("Input", "Output") : juce::String ("CABLE Output (VB-Audio Virtual Cable)");
        juce::String s = "Discord > User Settings > Voice & Video: Input Device = " + cableOut + ", Output Device = " + phones
                       + " (or Default once Windows plays to your headphones).";
        if (has ("discord-out"))
            for (auto& p : left) if (p.key == "discord-out") { s << " Right now: " << p.text << " (restart Discord after changing it)."; break; }
        r.youDo.add (s);
    }
    {
        const auto L = latency();
        if (L.micToB1 > 60.0)
        {
            juce::String s = "Discord hears you about " + juce::String (juce::roundToInt (L.micToB1)) + " ms late. ";
            if (L.worstPlugin.isNotEmpty() && L.worstPluginMs >= 20.0)
                s << "Most of it is " << L.worstPlugin << " (" << juce::roundToInt (L.worstPluginMs) << " ms of lookahead / linear phase). "
                  << "Turn on LOW LAT on the MIC FX chain (it switches lookahead and oversampling off), or set " << L.worstPlugin
                  << " to its zero-latency / minimum-phase mode in its own window.";
            else
                s << "Most of it is the audio buffer: HARDWARE OUT > buffer > Find the lowest safe buffer.";
            r.youDo.add (s);
        }
    }

    // 5. saved with the next autosave
    if (! r.changed.isEmpty()) markDirty();
    return r;
}
