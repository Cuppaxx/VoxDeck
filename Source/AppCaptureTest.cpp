// Self-test for the Apps sources: VoxDeck.exe --apptest "<log>" (also run at the end of --selftest).
// Plays tones from child processes into a silent device, captures them per process, restarts one,
// and checks that "Everything else" leaves a claimed app out. Never touches anything it didn't start.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cmath>
#include <set>
#include "AppCapture.h"
#include "AppPicker.h"
#include "MainComponent.h"

using namespace juce;

namespace
{
    const char* const kSilentDevice = "Speakers (Steam Streaming Speakers)";

    struct Child
    {
        HANDLE process = nullptr; DWORD pid = 0;
        bool start (const File& exe, double hz)
        {
            String cmd = exe.getFullPathName().quoted() + " --tone " + String (kSilentDevice).quoted() + " " + String (hz) + " 90";
            STARTUPINFOW si {}; si.cb = sizeof (si);
            PROCESS_INFORMATION pi {};
            std::wstring w (cmd.toWideCharPointer());
            if (! CreateProcessW (nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
            CloseHandle (pi.hThread);
            process = pi.hProcess; pid = pi.dwProcessId;
            return true;
        }
        void kill()
        {
            if (process == nullptr) return;
            TerminateProcess (process, 0);
            WaitForSingleObject (process, 3000);
            CloseHandle (process); process = nullptr; pid = 0;
        }
        ~Child() { kill(); }
    };

    std::mutex mine;
    std::set<unsigned long> ourPids;
    void allow (DWORD p) { std::lock_guard<std::mutex> g (mine); ourPids.insert (p); }

    // Amplitude of the strongest component within +-3% of hz. The bridge's drift resampler moves the pitch by up to +-1%,
    // and a 1 s window resolves 1 Hz, so a single fixed bin would miss a perfectly good tone.
    float goertzel (const std::vector<float>& x, double hz)
    {
        float best = 0.0f;
        for (double f = hz * 0.97; f <= hz * 1.03; f += 0.5)
        {
            const double w = MathConstants<double>::twoPi * f / 48000.0, c = 2.0 * std::cos (w);
            double s1 = 0, s2 = 0;
            for (auto v : x) { const double s = v + c * s1 - s2; s2 = s1; s1 = s; }
            best = jmax (best, (float) (std::sqrt (s1 * s1 + s2 * s2 - c * s1 * s2) * 2.0 / (double) jmax ((size_t) 1, x.size())));
        }
        return best;
    }

    struct Level { float peak = 0, rms = 0, tailPeak = 0; std::vector<float> mono; };   // tail = the last 0.4 s, settled

    // pull at real-time pace for `secs` like the mixer would, keep the last second
    Level measure (AppCap::Source& src, double secs)
    {
        Level lv;
        std::vector<float> l (480), r (480);
        const double t0 = Time::getMillisecondCounterHiRes();
        double pulled = 0;
        while (Time::getMillisecondCounterHiRes() - t0 < secs * 1000.0)
        {
            const double due = (Time::getMillisecondCounterHiRes() - t0) * 48.0;
            while (pulled + 480 <= due)
            {
                src.pull (l.data(), r.data(), 480, 48000.0);
                for (int i = 0; i < 480; ++i) lv.mono.push_back (0.5f * (l[(size_t) i] + r[(size_t) i]));
                pulled += 480;
            }
            Thread::sleep (2);
        }
        if (lv.mono.size() > 48000) lv.mono.erase (lv.mono.begin(), lv.mono.end() - 48000);
        double sq = 0;
        for (size_t i = 0; i < lv.mono.size(); ++i)
        {
            const float v = lv.mono[i];
            lv.peak = jmax (lv.peak, std::abs (v)); sq += v * v;
            if (i + 19200 >= lv.mono.size()) lv.tailPeak = jmax (lv.tailPeak, std::abs (v));
        }
        lv.rms = (float) std::sqrt (sq / jmax ((size_t) 1, lv.mono.size()));
        return lv;
    }

    bool waitFor (std::function<bool()> cond, int ms, AppCap::Source* src = nullptr)
    {
        for (int t = 0; t < ms; t += 50)
        {
            if (cond()) return true;
            if (src != nullptr && t % 250 == 0) src->pollNow();
            Thread::sleep (50);
        }
        return cond();
    }

    bool has (const std::vector<unsigned long>& v, unsigned long p) { return std::find (v.begin(), v.end(), p) != v.end(); }
}

int runAppCaptureTest (std::function<void (const String&)> out, const File& logFile)
{
    out ("App capture (per-process loopback):");
    if (! AppCap::isSupported()) { out ("  SKIP: needs Windows 10 2004+"); return 0; }
    if (! LoopbackCapture::getRenderDeviceNames().contains (kSilentDevice)) { out (String ("  SKIP: no ") + kSilentDevice); return 0; }
    bool bad = false;
    auto check = [&] (bool ok, const String& what) { out (String ("  ") + (ok ? "ok    " : "FAIL  ") + what); if (! ok) bad = true; return ok; };

    // --- matching rules
    {
        AppCap::Target discord { "Discord.exe", "C:\\Users\\X\\AppData\\Local\\Discord\\app-1.0.9163\\Discord.exe" };
        check (discord.matches ("Discord.exe", "C:\\Users\\X\\AppData\\Local\\Discord\\app-1.0.9175\\Discord.exe"), "Discord still matches after an update (app-1.0.9163 -> 9175)");
        check (! discord.matches ("Discord.exe", "C:\\Users\\X\\AppData\\Local\\Picklecord\\app-1.0.9163\\Discord.exe"), "Picklecord's Discord.exe is a different app");
        check (AppCap::Target { "Discord.exe", {} }.matches ("discord.exe", "D:\\any\\Discord.exe"), "a name-only target matches any path");
        check (AppCap::Target { "Discord.exe", "C:\\U\\AppData\\Local\\Picklecord\\app-1.0.1\\Discord.exe" }.describe() == "Discord.exe (Picklecord)"
               && discord.describe() == "Discord.exe", "names: " + discord.describe() + " / Discord.exe (Picklecord)");
    }

    // --- children: A and B = copies of this exe under other names (VoxToneA/B.exe), 440 / 660 Hz
    const File self = File::getSpecialLocation (File::currentExecutableFile);
    const File dir = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-apptest");
    dir.createDirectory();
    const File exeA = dir.getChildFile ("VoxToneA.exe"), exeB = dir.getChildFile ("VoxToneB.exe");
    exeA.deleteFile(); exeB.deleteFile();
    if (! self.copyFileTo (exeA) || ! self.copyFileTo (exeB)) { check (false, "copy test exes"); return 1; }
    AppCap::Source::testFilter = [] (unsigned long p) { std::lock_guard<std::mutex> g (mine); return ourPids.count (p) > 0; };

    Child a, b;
    if (! check (a.start (exeA, 440.0), "start tone child A (440 Hz on " + String (kSilentDevice) + ")")) return 1;
    allow (a.pid);
    const AppCap::Target targetA { exeA.getFileName(), exeA.getFullPathName() };

    AppCap::Source apps;
    AppCap::Config ca; ca.type = AppCap::SourceApps; ca.targets = { targetA };
    apps.setConfig (ca);
    apps.start();
    double t0 = Time::getMillisecondCounterHiRes();
    const bool attached = waitFor ([&] { return has (apps.capturedPids(), a.pid); }, 8000, &apps);
    check (attached, "Apps source attached to child A (pid " + String (a.pid) + ") in " + String ((Time::getMillisecondCounterHiRes() - t0) / 1000.0, 2) + " s");
    auto la = measure (apps, 1.5);
    const float g440 = goertzel (la.mono, 440.0), g660 = goertzel (la.mono, 660.0);
    check (la.peak > 0.15f && la.peak < 0.35f && g440 > 10.0f * g660,
           "level " + String (Decibels::gainToDecibels (la.peak), 1) + " dBFS peak (tone is -12), 440 Hz " + String (g440, 3) + " vs 660 Hz " + String (g660, 4));
    out ("        status: " + apps.getStatus().replace ("\n", " | ") + ", underruns " + String (apps.getUnderruns()));

    // --- pre- or post- the app's Windows session volume (the per-app slider in the volume mixer)?
    {
        const int n = AppCap::setSessionVolume (a.pid, 0.25f, false);
        auto lv = measure (apps, 1.5);   // measure keeps pulling throughout, so nothing piles up in the bridge
        AppCap::setSessionVolume (a.pid, 1.0f, true);
        auto lm = measure (apps, 1.5);
        AppCap::setSessionVolume (a.pid, 1.0f, false);   // put it back
        auto lr = measure (apps, 1.5);
        const float ref = jmax (1.0e-6f, la.tailPeak);
        const float ratio = lv.tailPeak / ref;
        const bool post = std::abs (ratio - 0.25f) < 0.08f;
        const bool pre = std::abs (ratio - 1.0f) < 0.15f;
        out ("        session volume 25%: level x" + String (ratio, 3) + "; muted: " + String (Decibels::gainToDecibels (lm.tailPeak + 1.0e-9f), 1)
             + " dBFS (whole window " + String (Decibels::gainToDecibels (lm.peak + 1.0e-9f), 1) + "); restored: x" + String (lr.tailPeak / ref, 3)
             + "  (" + String (n) + " session(s))");
        const bool muteSilences = lm.tailPeak < 0.003f, muteIgnored = lm.tailPeak / ref > 0.85f;
        check (n > 0 && (pre || post) && (muteSilences || muteIgnored) && lr.tailPeak / ref > 0.85f,
               String ("capture is ") + (post ? "POST" : pre ? "PRE" : "?") + "-session-volume"
               + (post ? " (the app's Windows volume slider applies to what VoxDeck gets)" : " (the app's Windows volume slider doesn't change what VoxDeck gets)")
               + "; session mute " + (muteSilences ? "silences it" : muteIgnored ? "doesn't change it" : "partly lowers it?"));
    }

    // --- restart the app: the source re-attaches to the new process by itself
    {
        const DWORD oldPid = a.pid;
        a.kill();
        const bool dropped = waitFor ([&] { return ! has (apps.capturedPids(), oldPid); }, 4000, &apps);
        check (dropped, "child A killed: capture dropped");
        if (! check (a.start (exeA, 440.0), "restart child A")) return 1;
        allow (a.pid);
        t0 = Time::getMillisecondCounterHiRes();
        const bool back = waitFor ([&] { return has (apps.capturedPids(), a.pid); }, 8000);   // no nudging: the 1 Hz poll alone
        check (back, "re-attached to the new pid " + String (a.pid) + " in " + String ((Time::getMillisecondCounterHiRes() - t0) / 1000.0, 2) + " s (1 Hz poll)");
        auto lb = measure (apps, 1.5);
        check (lb.peak > 0.15f, "level after restart " + String (Decibels::gainToDecibels (lb.peak), 1) + " dBFS");
    }

    // --- "Everything else" leaves out VoxDeck and the apps claimed by another strip
    {
        if (! check (b.start (exeB, 660.0), "start tone child B (660 Hz, " + exeB.getFileName() + ")")) return 1;
        allow (b.pid);
        AppCap::Config ce; ce.type = AppCap::SourceEverything; ce.excluded = { targetA };
        waitFor ([&] { for (auto& s : AppCap::listSessions()) if (s.pid == b.pid) return true; return false; }, 5000);
        const auto sessions = AppCap::listSessions();
        const auto sel = AppCap::choose (sessions, ce, AppCap::selfPid());
        check (has (sel.pids, b.pid) && ! has (sel.pids, a.pid) && ! has (sel.pids, AppCap::selfPid()),
               "selection over all " + String ((int) sessions.size()) + " running audio apps: B in, claimed A out, VoxDeck out ("
               + String ((int) sel.pids.size()) + " picked; left out: " + sel.skipped.joinIntoString (", ") + ")");
        AppCap::Source rest;
        rest.setConfig (ce);
        rest.start();
        check (waitFor ([&] { return has (rest.capturedPids(), b.pid); }, 8000, &rest), "Everything else attached to B");
        measure (rest, 0.7);   // warm-up: the bridge primes before it plays
        auto le = measure (rest, 1.5);
        const auto pids = rest.capturedPids();
        const float e440 = goertzel (le.mono, 440.0), e660 = goertzel (le.mono, 660.0);
        { int nz = 0; for (auto v : le.mono) if (std::abs (v) > 0.01f) ++nz;
          out ("        diag: peak " + String (le.peak, 3) + " tail " + String (le.tailPeak, 3) + " rms " + String (le.rms, 3) + " nonzero " + String (100.0 * nz / jmax ((size_t) 1, le.mono.size()), 1) + "%, underruns " + String (rest.getUnderruns()) + ", pids " + String ((int) pids.size()) + ", " + rest.getStatus().replace ("\n", " | ")); }
        check (has (pids, b.pid) && ! has (pids, a.pid) && e660 > 0.05f && e440 < e660 * 0.02f,
               "Everything else captures B only: 660 Hz " + String (e660, 3) + ", 440 Hz " + String (e440, 5));
        rest.stop();
    }
    apps.stop();

    // --- the strips: source type persists, old sessions load unchanged, A1 off in Apps mode
    const File oldOverride = Engine::sessionOverride;
    {
        const File sf = dir.getChildFile ("session.xml");
        Engine::sessionOverride = sf;
        {
            Engine e;
            const bool a1Before = e.strips[StripApp2].route[BusA1].load();
            e.setAppSourceType (1, AppCap::SourceApps);
            e.devices.apps[1].targets = { { "Discord.exe", "C:\\Users\\X\\AppData\\Local\\Picklecord\\app-1.0.5\\Discord.exe" }, { "Spotify.exe", {} } };
            e.setAppSourceType (2, AppCap::SourceEverything);
            check (a1Before && ! e.strips[StripApp2].route[BusA1].load() && ! e.strips[StripApp3].route[BusA1].load(), "switching to Apps / Everything else turns A1 off");
            const auto cfg = e.appConfig (2);
            check (cfg.excluded.size() == 2 && cfg.excludedDevices.size() == 1,
                   "Everything else excludes strip 2's apps and strip 1's device (" + cfg.excludedDevices.joinIntoString (", ") + ")");
            e.save (true);
        }
        {
            Engine e;
            e.load();
            const auto& s = e.devices.apps[1];
            check (s.sourceType == AppCap::SourceApps && s.targets.size() == 2 && s.targets[0].path.contains ("Picklecord") && s.targets[1].path.isEmpty()
                   && e.devices.apps[2].sourceType == AppCap::SourceEverything && e.devices.apps[0].sourceType == AppCap::SourceDevice
                   && ! e.strips[StripApp2].route[BusA1].load(),
                   "session.xml round trip: " + e.appSourceLine (1) + " / " + e.appSourceLine (2) + " / " + e.appSourceLine (0));
        }
        {
            // a session from before this feature: no source attributes
            auto x = XmlDocument::parse (sf);
            for (auto* app : x->getChildByName ("Devices")->getChildWithTagNameIterator ("App"))
            {
                app->removeAttribute ("source");
                app->deleteAllChildElementsWithTagName ("Target");
            }
            sf.replaceWithText (x->toString());
            Engine e;
            e.load();
            bool allDevice = true;
            for (auto& s : e.devices.apps) allDevice &= s.sourceType == AppCap::SourceDevice && s.targets.empty();
            check (allDevice && e.devices.apps[0].device == Engine().devices.apps[0].device, "an older session loads as device loopback, devices unchanged");
        }
        sf.deleteFile();
    }

    // --- picker snapshot, with the tone children in the list
    {
        Engine e;
        e.setAppSourceType (0, AppCap::SourceApps);
        e.devices.apps[0].targets = { targetA, { "Discord.exe", "C:\\Users\\Owner\\AppData\\Local\\Picklecord\\app-1.0.9\\Discord.exe" } };
        e.setAppSourceType (1, AppCap::SourceApps);
        e.devices.apps[1].targets = { { exeB.getFileName(), exeB.getFullPathName() } };
        VoxLookAndFeel lf;
        auto img = AppPicker::renderPicker (e, 0, &lf);
        const File png = logFile.getSiblingFile (logFile.getFileNameWithoutExtension() + "-apppicker.png");
        png.deleteFile();
        FileOutputStream os (png);
        const bool wrote = img.isValid() && os.openedOk() && PNGImageFormat().writeImageToStream (img, os);
        check (wrote, "picker snapshot " + png.getFullPathName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
        Engine::sessionOverride = dir.getChildFile ("unused-session.xml");   // these engines must not write anywhere real
    }
    Engine::sessionOverride = oldOverride;

    a.kill(); b.kill();
    AppCap::Source::testFilter = nullptr;
    Thread::sleep (200);
    exeA.deleteFile(); exeB.deleteFile();
    out (bad ? "App capture: FAIL" : "App capture: ok");
    return bad ? 1 : 0;
}
