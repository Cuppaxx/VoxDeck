#include "Playlist.h"
// Selftests for: pad loudness normalize, CLIP THAT, scenes, mic safety (talking while muted, level coach, AUTO-LEVEL).
// Called from runSelfTest (SelfTest.cpp) with one line; headless, uses temp files only.
#include "Engine.h"
#include "SelfTest.h"

using namespace juce;

namespace
{
    // a stereo (or mono) float WAV of a sine: amplitude in dBFS peak
    File writeSine (const File& f, double sr, double seconds, double freq, double peakDb, int channels = 2, double phase = 0.0,
                    std::function<void (AudioBuffer<float>&)> post = {})
    {
        const int n = (int) (sr * seconds);
        AudioBuffer<float> b (channels, n);
        const double a = std::pow (10.0, peakDb / 20.0);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < n; ++i) b.setSample (c, i, (float) (a * std::sin (phase + MathConstants<double>::twoPi * freq * i / sr)));
        if (post) post (b);
        f.deleteFile();
        std::unique_ptr<OutputStream> os (f.createOutputStream());
        WavAudioFormat wav;
        std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, (unsigned) channels, 32, {}, 0));
        if (w == nullptr) return {};
        os.release();
        w->writeFromAudioSampleBuffer (b, 0, n);
        return f;
    }

    // block-driven "voice": tone bursts (on) separated by noise-floor pauses (off); amplitude from a target loudness
    struct VoiceSim
    {
        double sr = 48000.0; float onLufs = -22.0f; double onSec = 0.5, offSec = 0.3; double t = 0.0, ph = 0.0; Random rnd { 5 };
        void block (float* l, float* r, int n)
        {
            for (int i = 0; i < n; ++i)
            {
                const double cyc = std::fmod (t, onSec + offSec);
                float v;
                if (cyc < onSec) { ph += MathConstants<double>::twoPi * 1000.0 / sr; v = (float) (std::pow (10.0, onLufs / 20.0) * std::sin (ph)); }   // a 1 kHz tone: LUFS = its dBFS peak (L = R)
                else v = (rnd.nextFloat() - 0.5f) * 0.0006f;   // room noise, about -70 dBFS
                l[i] = r[i] = v;
                t += 1.0 / sr;
            }
        }
    };
}

bool runExtrasSelfTest (Engine& engine, const std::function<void (const String&)>& out)
{
    bool allOk = true;
    auto report = [&] (const String& name, StringArray& res, bool ok) { out (name + ": " + res.joinIntoString (", ") + (ok ? "  ok" : "  FAIL")); if (! ok) allOk = false; };
    auto tmp = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-extras-test");
    tmp.deleteRecursively();
    tmp.createDirectory();
    const auto savedOverride = Engine::sessionOverride;
    if (savedOverride == File()) Engine::sessionOverride = tmp.getChildFile ("session.xml");   // never the user's real session

    // ============================================================ 1. pad loudness normalize
    {
        StringArray res; bool ok = true;
        auto check = [&] (const String& what, bool c, const String& detail = {}) { res.add (what + (detail.isNotEmpty() ? " " + detail : String()) + (c ? " ok" : " FAIL")); ok &= c; };
        const double sr = 44100.0;
        auto quiet = writeSine (tmp.getChildFile ("quiet.wav"), sr, 3.0, 1000.0, -26.0);
        auto loud  = writeSine (tmp.getChildFile ("loud.wav"),  sr, 3.0, 1000.0, -6.0);
        auto mono  = writeSine (tmp.getChildFile ("mono.wav"),  sr, 3.0, 1000.0, -20.0, 1);
        auto peaky = writeSine (tmp.getChildFile ("peaky.wav"), sr, 3.0, 1000.0, -40.0, 2, 0.0, [] (AudioBuffer<float>& b) { b.setSample (0, 22050, 0.9f); b.setSample (1, 22050, 0.9f); });
        auto inter = writeSine (tmp.getChildFile ("intersample.wav"), sr, 2.0, sr / 4.0, -6.02, 2, MathConstants<double>::pi / 4.0);   // samples peak at 0.707 of the real peak
        AudioFormatManager fm; fm.registerBasicFormats();
        const auto rq = Loudness::analyse (quiet, fm), rl = Loudness::analyse (loud, fm), rm = Loudness::analyse (mono, fm), rp = Loudness::analyse (peaky, fm), ri = Loudness::analyse (inter, fm);
        check ("-26 dBFS sine", rq.ok && std::abs (rq.lufs + 26.0f) < 0.2f, String (rq.lufs, 2) + " LUFS");
        check ("-6 dBFS sine", rl.ok && std::abs (rl.lufs + 6.0f) < 0.2f, String (rl.lufs, 2));
        check ("mono plays as dual-mono", rm.ok && std::abs (rm.lufs + 20.0f) < 0.2f, String (rm.lufs, 2));
        {
            auto longFile = writeSine (tmp.getChildFile ("long.wav"), sr, 120.0, 220.0, -20.0);
            const double t0 = Time::getMillisecondCounterHiRes();
            const auto rr = Loudness::analyse (longFile, fm);
            const double ms = Time::getMillisecondCounterHiRes() - t0;
            check ("analysis speed", rr.ok && ms < 4000.0, "120 s of stereo audio in " + String (ms, 0) + " ms");
        }
        check ("true peak sees between samples", ri.ok && std::abs (ri.truePeakDb + 6.02f) < 0.35f, String (ri.truePeakDb, 2) + " dBTP vs -6.02 (sample peak -9.0)");
        const float gQ = Loudness::gainDb (rq.lufs, rq.truePeakDb, -18.0f), gL = Loudness::gainDb (rl.lufs, rl.truePeakDb, -18.0f), gP = Loudness::gainDb (rp.lufs, rp.truePeakDb, -18.0f);
        check ("quiet pad boosted to -18", std::abs (gQ - 8.0f) < 0.25f, "+" + String (gQ, 2) + " dB");
        check ("loud pad cut to -18", std::abs (gL + 12.0f) < 0.25f, String (gL, 2) + " dB");
        check ("never clips: peak+gain <= -1 dBTP", rp.truePeakDb + gP <= -0.99f && gP > -2.0f, "spiky pad " + String (rp.truePeakDb, 1) + " dBTP -> " + String (gP, 2) + " dB (wanted +" + String (-18.0f - rp.lufs, 1) + ")");

        // the cache: path + size + mtime; a second pass over the same files decodes nothing
        {
            PadNormalizer n1;
            std::vector<File> files { quiet, loud, mono };
            n1.setWanted (files);
            int done = 0, total = 0;
            for (int i = 0; i < 600 && done < 3; ++i) { Thread::sleep (25); n1.progress (done, total); }
            check ("background analysis", done == 3 && total == 3 && n1.decoded.load() == 3, String (done) + "/" + String (total));
            auto xml = n1.toXml();
            PadNormalizer n2;
            n2.fromXml (xml.get());
            n2.setWanted (files);
            Thread::sleep (300);
            PadNormalizer::Entry e;
            check ("cache hit, no re-decode", n2.decoded.load() == 0 && n2.lookup (quiet, e) && std::abs (e.lufs + 26.0f) < 0.2f, "decoded " + String (n2.decoded.load()));
            writeSine (quiet, sr, 3.0, 1000.0, -16.0);   // the file changes: size / mtime differ, so it's analysed again
            quiet.setLastModificationTime (Time::getCurrentTime() + RelativeTime::seconds (5));
            n2.setWanted (files);
            for (int i = 0; i < 600 && n2.decoded.load() < 1; ++i) Thread::sleep (25);
            check ("changed file re-analysed", n2.decoded.load() == 1 && n2.lookup (quiet, e) && std::abs (e.lufs + 16.0f) < 0.3f, String (e.lufs, 1));
        }

        // soundboard: normalize on top of the user's volume, exclusion, off
        {
            Soundboard sb;
            for (auto& f : { loud, mono, peaky }) { Pad p; p.name = f.getFileNameWithoutExtension(); p.file = f; sb.addPad (p); }
            sb.pads[0].gain = Decibels::decibelsToGain (-6.0f);       // the user's own volume on the loud pad
            sb.pads[1].excludeNorm = true;                            // the meme sound that is meant to be loud
            sb.normTargetLufs = -18.0f;
            const float offGain = sb.normGainDb (sb.pads[0]);
            sb.normOn = true;
            sb.refreshNormalize();
            for (int i = 0; i < 600; ++i) { int d = 0, t = 0; sb.normalizer.progress (d, t); if (d == 2) break; Thread::sleep (25); }   // the excluded pad is never analysed
            const float g0 = sb.normGainDb (sb.pads[0]), g1 = sb.normGainDb (sb.pads[1]), g2 = sb.normGainDb (sb.pads[2]);
            check ("off = 0 dB", offGain == 0.0f);
            check ("normalize on top of volume", std::abs (g0 + 12.0f) < 0.3f && std::abs (Decibels::gainToDecibels (sb.effectiveGain (sb.pads[0])) + 18.0f) < 0.3f,
                  String (g0, 1) + " dB, total " + String (Decibels::gainToDecibels (sb.effectiveGain (sb.pads[0])), 1));
            check ("excluded pad untouched", g1 == 0.0f && sb.effectiveGain (sb.pads[1]) == sb.pads[1].gain);
            check ("spiky pad capped by true peak", g2 < 0.5f && g2 > -2.0f, String (g2, 2) + " dB");
            // saved in the session and read back (cache + switches)
            auto xml = sb.toXml();
            Soundboard sb2;
            sb2.fromXml (*xml);
            check ("saved + restored", sb2.normOn.load() && std::abs (sb2.normTargetLufs.load() + 18.0f) < 0.01f && sb2.pads[1].excludeNorm && ! sb2.pads[0].excludeNorm
                                       && xml->getChildByName ("LoudnessCache") != nullptr && xml->getChildByName ("LoudnessCache")->getNumChildElements() == 2);
            Thread::sleep (200);
            check ("restored cache needs no analysis", sb2.normalizer.decoded.load() == 0 && std::abs (sb2.normGainDb (sb2.pads[0]) + 12.0f) < 0.3f);
            sb.stopAll(); sb2.stopAll();
        }
        report ("Pad normalize", res, ok);
    }

    // ============================================================ 2. CLIP THAT
    {
        StringArray res; bool ok = true;
        auto check = [&] (const String& what, bool c, const String& detail = {}) { res.add (what + (detail.isNotEmpty() ? " " + detail : String()) + (c ? " ok" : " FAIL")); ok &= c; };
        const double sr = 48000.0;
        ClipThat ct;
        ct.seconds = 60; ct.friendsStrip = -1;
        ct.resolveFriends (StringArray { "DESKTOP", "DISCORD", "SPOTIFY" }, StripApp1);
        check ("friends = the DISCORD strip", ct.friendsResolved.load() == StripApp2);
        ct.configure (sr);
        const double mb = ct.megabytes();
        check ("memory shown", std::abs (mb - ClipThat::estimateMb (60, sr, true)) < 0.01 && mb > 20.0 && mb < 26.0, String (mb, 1) + " MB for 60 s with friends (16-bit rings)");
        // 70 s through a 60 s buffer: a counter in the left channel shows nothing is lost or reordered across the wrap
        const int blk = 480; const juce::int64 total = (juce::int64) (70 * sr);
        std::vector<float> yl (blk), yr (blk), fl (blk), fr (blk);
        for (juce::int64 pos = 0; pos < total; pos += blk)
        {
            for (int i = 0; i < blk; ++i)
            {
                yl[(size_t) i] = (float) ((pos + i) % 1000) / 1000.0f;
                yr[(size_t) i] = 0.25f;
                fl[(size_t) i] = 0.1f; fr[(size_t) i] = -0.1f;
            }
            ct.push (yl.data(), yr.data(), fl.data(), fr.data(), blk);
        }
        ClipThat::Clip c;
        const bool got = ct.grab (60, c);
        const int want = (int) (60 * sr);
        bool content = got && c.mix.getNumSamples() == want;
        for (int i = 0; content && i < want; i += 7)
        {
            const float expectL = (float) ((total - want + i) % 1000) / 1000.0f;
            content = std::abs (c.you.getSample (0, i) - expectL) < 1.0e-4f && std::abs (c.mix.getSample (0, i) - (expectL + 0.1f)) < 1.0e-4f
                      && std::abs (c.mix.getSample (1, i) - 0.15f) < 1.0e-4f && std::abs (c.friends.getSample (1, i) + 0.1f) < 1.0e-4f;   // 16-bit rings
        }
        check ("last 60 s, intact across the wrap", content, String (got ? c.seconds : 0.0, 2) + " s");
        ct.stems = true;
        const auto f = ct.save (c, tmp);
        std::unique_ptr<AudioFormatReader> rd;
        { AudioFormatManager fm; fm.registerBasicFormats(); if (f.existsAsFile()) rd.reset (fm.createReaderFor (f)); }
        check ("one file, 'Clip <date time>', 60 s stereo", rd != nullptr && f.getFileName().startsWith ("Clip 20") && rd->numChannels == 2 && std::abs (rd->lengthInSamples / rd->sampleRate - 60.0) < 0.01
                                                             && rd->sampleRate == sr, f.getFileName() + " " + String (rd != nullptr ? rd->lengthInSamples / rd->sampleRate : 0.0, 2) + " s");
        if (rd != nullptr)
        {
            AudioBuffer<float> back (2, 4800);
            rd->read (&back, 0, 4800, 100000, true, true);
            const float expectL = (float) ((total - want + 100000) % 1000) / 1000.0f;
            check ("file content = you + friends", std::abs (back.getSample (0, 0) - (expectL + 0.1f)) < 1.0e-4f && std::abs (back.getSample (1, 10) - 0.15f) < 1.0e-4f);
        }
        check ("stems folder", tmp.getChildFile (f.getFileNameWithoutExtension() + " stems").getChildFile ("friends" + Playlist::extensionFor (ct.format)).existsAsFile()
                               && tmp.getChildFile (f.getFileNameWithoutExtension() + " stems").getChildFile ("you (B1)" + Playlist::extensionFor (ct.format)).existsAsFile());
        ClipThat::Clip c30;
        check ("30 s option", ct.grab (30, c30) && std::abs (c30.seconds - 30.0) < 0.01);
        ClipThat empty; empty.configure (sr);
        ClipThat::Clip none;
        check ("nothing buffered = nothing saved", ! empty.grab (60, none));
        ct.seconds = 120; ct.friendsStrip = -2; ct.resolveFriends ({}, StripApp1); ct.configure (sr);
        check ("120 s without friends is half the size per second", std::abs (ct.megabytes() - ClipThat::estimateMb (120, sr, false)) < 0.01, String (ct.megabytes(), 1) + " MB");

        // through the real mixer callback: B1 reaches the rings, no extra latency (the same block)
        engine.prepareAll (sr, 480);
        for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) { engine.strips[s].route[b] = false; engine.routeSmooth[s][b] = 0.0f; }
        engine.strips[StripMic].route[BusB1] = true; engine.routeSmooth[StripMic][BusB1] = 1.0f;
        engine.micFxBypass = true; engine.strips[StripMic].mute = false; engine.strips[StripMic].gainDb = 0.0f;
        engine.clip.on = true; engine.clip.seconds = 30; engine.clip.friendsStrip = -2; engine.clip.resolveFriends ({}, StripApp1); engine.clip.configure (sr);
        std::vector<float> inL (480), o0 (480), o1 (480);
        const float* ins[2] = { inL.data(), inL.data() };
        float* outs[2] = { o0.data(), o1.data() };
        for (int k = 0; k < 400; ++k)
        {
            for (int i = 0; i < 480; ++i) inL[(size_t) i] = 0.3f * (float) std::sin ((k * 480 + i) * 0.05);
            engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
        }
        ClipThat::Clip viaMixer;
        const bool gotMixer = engine.clip.grab (30, viaMixer);
        const float last = gotMixer ? viaMixer.mix.getSample (0, viaMixer.mix.getNumSamples() - 1) : 0.0f;
        check ("B1 reaches the buffer this block", gotMixer && std::abs (viaMixer.seconds - 4.0) < 0.01 && std::abs (last - o0[479]) < 1.0e-4f && viaMixer.mix.getMagnitude (0, 0, viaMixer.mix.getNumSamples()) > 0.25f,
               String (viaMixer.seconds, 2) + " s buffered");
        engine.clip.seconds = 60; engine.clip.friendsStrip = -1; engine.micFxBypass = false;
        report ("Clip That", res, ok);
    }

    // ============================================================ 3. scenes
    {
        StringArray res; bool ok = true;
        auto check = [&] (const String& what, bool c, const String& detail = {}) { res.add (what + (detail.isNotEmpty() ? " " + detail : String()) + (c ? " ok" : " FAIL")); ok &= c; };
        auto& sm = engine.scenes;
        sm.fromXml (nullptr);
        sm.ensureStarters();
        check ("3 starter scenes", sm.scenes.size() == 3 && sm.scenes[0].name == "Gaming" && sm.scenes[1].name == "Streaming" && sm.scenes[2].name == "Music session");
        sm.ensureStarters();
        check ("starters only once", sm.scenes.size() == 3);

        // state A
        engine.strips[StripMic].gainDb = -3.0f; engine.strips[StripMic].mute = false;
        engine.strips[StripApp1].gainDb = -12.0f; engine.strips[StripApp1].route[BusB1] = true; engine.strips[StripApp1].route[BusA1] = false;
        engine.buses[BusB1].gainDb = -2.0f; engine.buses[BusA1].mute = false;
        engine.monitorMode = 1; engine.monitorChosen = true; engine.duck.on = true; engine.duck.depthDb = -9.0f; engine.duck.target[StripAux] = true;
        const int idA = sm.add ("A");
        // state B: everything different
        engine.strips[StripMic].gainDb = 4.0f; engine.strips[StripMic].mute = true;
        engine.strips[StripApp1].gainDb = 0.0f; engine.strips[StripApp1].route[BusB1] = false; engine.strips[StripApp1].route[BusA1] = true;
        engine.buses[BusB1].gainDb = 0.0f; engine.buses[BusA1].mute = true;
        engine.monitorMode = 0; engine.monitorChosen = false; engine.duck.on = false; engine.duck.depthDb = -20.0f; engine.duck.target[StripAux] = false;
        sm.recall (idA, false);
        const bool restored = std::abs (engine.strips[StripMic].gainDb.load() + 3.0f) < 0.001f && ! engine.strips[StripMic].mute.load()
                              && std::abs (engine.strips[StripApp1].gainDb.load() + 12.0f) < 0.001f && engine.strips[StripApp1].route[BusB1].load() && ! engine.strips[StripApp1].route[BusA1].load()
                              && std::abs (engine.buses[BusB1].gainDb.load() + 2.0f) < 0.001f && ! engine.buses[BusA1].mute.load()
                              && engine.monitorMode.load() == 1 && engine.duck.on.load() && std::abs (engine.duck.depthDb.load() + 9.0f) < 0.001f && engine.duck.target[StripAux].load();
        check ("recall restores faders, routes, mutes, monitor, duck", restored);

        // crossfade: faders glide, the rest switches; finishing lands exactly
        engine.strips[StripMic].gainDb = 6.0f;
        sm.recall (idA, true);
        const float atStart = engine.strips[StripMic].gainDb.load();
        const bool gliding = sm.fading() && atStart > -2.9f;   // still at (or near) where it was
        sm.finishFade();
        check ("faders crossfade", gliding && ! sm.fading() && std::abs (engine.strips[StripMic].gainDb.load() + 3.0f) < 0.001f, "start " + String (atStart, 2) + " -> " + String (engine.strips[StripMic].gainDb.load(), 2));

        // saved in session.xml and in an export (.voxdeck = the same XML), with hotkeys
        sm.setKey (idA, Hotkey::parse ("112:1:0:0"));
        auto session = engine.buildSession();
        auto* sc = session->getChildByName ("Scenes");
        check ("in session.xml / export", sc != nullptr && sc->getNumChildElements() == 4 && sc->getChildElement (3)->getStringAttribute ("key") == "112:1:0:0");
        const auto before = sm.scenes.size();
        sm.fromXml (nullptr);
        check ("cleared", sm.scenes.empty());
        sm.fromXml (sc);
        check ("round trip", sm.scenes.size() == before && sm.find (idA) != nullptr && sm.find (idA)->name == "A" && sm.find (idA)->key.serialise() == "112:1:0:0");
        engine.rebuildHotkeys();
        sm.remove (idA);
        check ("delete + rename", sm.find (idA) == nullptr && sm.scenes.size() == 3);
        sm.rename (sm.scenes[0].id, "Gaming 2");
        check ("rename", sm.scenes[0].name == "Gaming 2");

        // recalling never clicks: a route that switches mid-signal ramps (largest step between samples stays near the sine's own)
        {
            engine.prepareAll (48000.0, 480);
            for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) { engine.strips[s].route[b] = false; engine.routeSmooth[s][b] = 0.0f; }
            engine.strips[StripMic].route[BusB1] = true; engine.routeSmooth[StripMic][BusB1] = 1.0f;
            engine.strips[StripMic].mute = false; engine.strips[StripMic].gainDb = 0.0f; engine.micFxBypass = true; engine.monitorMode = 0;
            for (auto& b : engine.buses) { b.gainDb = 0.0f; b.mute = false; }
            std::vector<float> inL (480), o0 (480), o1 (480);
            const float* ins[2] = { inL.data(), inL.data() };
            float* outs[2] = { o0.data(), o1.data() };
            float maxStep = 0.0f, prev = 0.0f; bool first = true;
            for (int k = 0; k < 60; ++k)
            {
                if (k == 30) engine.strips[StripMic].route[BusB1] = false;   // what a scene recall does
                for (int i = 0; i < 480; ++i) inL[(size_t) i] = 0.5f * (float) std::sin ((k * 480 + i) * 0.05);
                engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
                if (k > 5) for (int i = 0; i < 480; ++i) { if (! first) maxStep = jmax (maxStep, std::abs (o0[(size_t) i] - prev)); prev = o0[(size_t) i]; first = false; }
            }
            check ("route change doesn't click", maxStep < 0.06f, "largest step " + String (maxStep, 3) + " (a hard cut would be ~0.5)");
            engine.strips[StripMic].route[BusB1] = true; engine.micFxBypass = false;
        }
        report ("Scenes", res, ok);
    }

    // ============================================================ 4a. talking while muted
    {
        StringArray res; bool ok = true;
        auto check = [&] (const String& what, bool c, const String& detail = {}) { res.add (what + (detail.isNotEmpty() ? " " + detail : String()) + (c ? " ok" : " FAIL")); ok &= c; };
        MutedTalkDetector d;
        const double sr = 48000.0; const int blk = 480;
        auto run = [&] (double seconds, float peak, bool muted)
        {
            int fires = 0;
            for (int i = 0; i < (int) (seconds * sr / blk); ++i) if (d.process (peak, blk, sr, muted)) ++fires;
            return fires;
        };
        const float talk = Decibels::decibelsToGain (-20.0f), hush = Decibels::decibelsToGain (-60.0f);
        check ("not muted: silent", run (2.0, talk, false) == 0);
        check ("muted but quiet: silent", run (2.0, hush, true) == 0);
        const int shortBurst = run (0.3, talk, true); run (1.0, hush, true);
        check ("300 ms of noise: silent", shortBurst == 0);
        const int first = run (1.0, talk, true);
        check ("talking >400 ms fires once", first == 1 && d.active());
        const int again = run (6.0, talk, true);
        check ("rate limited", again == 0, "(20 s cooldown)");
        run (1.0, hush, true);   // stops talking
        const int later = run (21.0, talk, true);
        check ("fires again after the cooldown", later == 1);
        run (3.0, hush, true);
        check ("state clears", ! d.active());
        // word gaps (short pauses) don't restart the count
        MutedTalkDetector d2; int f2 = 0;
        for (int w = 0; w < 4; ++w) { for (int i = 0; i < 12; ++i) f2 += d2.process (talk, blk, sr, true); for (int i = 0; i < 6; ++i) f2 += d2.process (hush, blk, sr, true); }
        check ("speech with short gaps still counts", f2 == 1);

        // through the mixer: mic strip mute, B1 mute and push-to-talk each count as "muted"
        engine.prepareAll (sr, 480);
        for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) { engine.strips[s].route[b] = false; engine.routeSmooth[s][b] = 0.0f; }
        engine.strips[StripMic].route[BusB1] = true; engine.routeSmooth[StripMic][BusB1] = 1.0f;
        engine.micFxBypass = true; engine.strips[StripMic].gainDb = 0.0f;
        std::vector<float> inL (480), o0 (480), o1 (480);
        const float* ins[2] = { inL.data(), inL.data() };
        float* outs[2] = { o0.data(), o1.data() };
        auto drive = [&] (int blocks, float amp)
        {
            for (int k = 0; k < blocks; ++k)
            {
                for (int i = 0; i < 480; ++i) inL[(size_t) i] = amp * (float) std::sin ((k * 480 + i) * 0.07);
                engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
            }
        };
        auto muteCase = [&] (const String& name, std::function<void (bool)> setMuted)
        {
            engine.safety.resetDetectors();
            const int e0 = engine.safety.mutedEvents.load();
            setMuted (false); drive (100, 0.2f);
            const bool silentWhenOpen = engine.safety.mutedEvents.load() == e0;
            setMuted (true); drive (100, 0.2f);
            const bool fired = engine.safety.mutedEvents.load() == e0 + 1 && engine.safety.talkingMuted.load();
            drive (200, 0.2f);
            const bool limited = engine.safety.mutedEvents.load() == e0 + 1;
            setMuted (false); drive (400, 0.0f);
            check (name, silentWhenOpen && fired && limited);
        };
        muteCase ("mic strip mute", [&] (bool m) { engine.strips[StripMic].mute = m; });
        muteCase ("B1 mute", [&] (bool m) { engine.buses[BusB1].mute = m; });
        engine.pttKey = Hotkey::parse ("123:0:0:0");
        muteCase ("push-to-talk (key up)", [&] (bool m) { engine.pttDown = ! m; engine.updateMicGate(); });
        engine.pttKey = {}; engine.pttDown = false; engine.updateMicGate();
        engine.micFxBypass = false;
        report ("Talking while muted", res, ok);
    }

    // ============================================================ 4b. level coach
    {
        StringArray res; bool ok = true;
        auto check = [&] (const String& what, bool c, const String& detail = {}) { res.add (what + (detail.isNotEmpty() ? " " + detail : String()) + (c ? " ok" : " FAIL")); ok &= c; };
        LevelCoach lc;
        LevelCoach::Inputs in; in.b1ShortLufs = -20.0f;
        double now = 1000.0;
        auto step = [&] (double ms) { CoachHint last; for (double t = 0; t < ms; t += 100) { now += 100; auto h = lc.update (now, in); if (h.kind != CoachHint::None) last = h; } return last; };
        check ("quiet start, nothing to say", step (3000).kind == CoachHint::None);
        in.clipRawEvents = 1; in.rawPeakDb = -0.1f;
        auto h1 = step (200);
        check ("input clip -> hint + fix", h1.kind == CoachHint::ClipInput && h1.fix == CoachHint::OpenSoundSettings && h1.text.contains ("clipping"));
        in.clipRawEvents = 2;
        check ("same hint rate limited", step (500).kind == CoachHint::None);
        step (61000);
        in.clipRawEvents = 3;
        check ("again after a minute", step (200).kind == CoachHint::ClipInput);
        in.clipChainEvents = 1; in.chainPeakDb = -0.2f;
        auto h2 = step (200);
        check ("post-chain clip -> lower the fader", h2.kind == CoachHint::ClipChain && h2.fix == CoachHint::LowerMicFader);
        // too quiet
        LevelCoach q; LevelCoach::Inputs qi; qi.talking = true; qi.b1ShortLufs = -34.0f;
        double tq = 0; CoachHint qh; bool earlyHint = false;
        for (int i = 0; i < 150; ++i) { tq += 100; auto h = q.update (tq, qi); if (h.kind != CoachHint::None) { if (tq < 7500) earlyHint = true; if (qh.kind == CoachHint::None) qh = h; } }
        check ("talking quietly for 8 s -> hint with AUTO-LEVEL as the fix", ! earlyHint && qh.kind == CoachHint::TooQuiet && qh.fix == CoachHint::AutoLevelOn);
        LevelCoach q2; LevelCoach::Inputs q2i; q2i.talking = true; q2i.b1ShortLufs = -24.0f; bool any = false;
        for (int i = 0; i < 300; ++i) any |= q2.update (i * 100.0, q2i).kind != CoachHint::None;
        check ("normal level: nothing", ! any);
        LevelCoach q3; LevelCoach::Inputs q3i; q3i.talking = false; q3i.b1ShortLufs = -45.0f; any = false;
        for (int i = 0; i < 300; ++i) any |= q3.update (i * 100.0, q3i).kind != CoachHint::None;
        check ("silence isn't 'too quiet'", ! any);
        // the audio side counts clip events (debounced)
        MicSafety ms;
        for (int i = 0; i < 5; ++i) ms.feedMic (1.0f, 0.2f, 480, 48000.0, false);   // 50 ms of clipping input
        const int one = ms.clipRawEvents.load();
        for (int i = 0; i < 60; ++i) ms.feedMic (1.0f, 0.2f, 480, 48000.0, false);   // 600 ms more
        check ("clip events debounced", one == 1 && ms.clipRawEvents.load() >= 2 && ms.clipRawEvents.load() <= 3 && ms.clipChainEvents.load() == 0, String (ms.clipRawEvents.load()) + " events");
        report ("Level coach", res, ok);
    }

    // ============================================================ 4c. AUTO-LEVEL
    {
        StringArray res; bool ok = true;
        auto check = [&] (const String& what, bool c, const String& detail = {}) { res.add (what + (detail.isNotEmpty() ? " " + detail : String()) + (c ? " ok" : " FAIL")); ok &= c; };
        const double sr = 48000.0; const int blk = 480;
        auto converge = [&] (float voiceLufs, double seconds, float& maxSeen, float& minSeen)
        {
            AutoLeveler al; al.prepare (sr); al.on = true;
            VoiceSim v; v.sr = sr; v.onLufs = voiceLufs;
            std::vector<float> l ((size_t) blk), r ((size_t) blk);
            maxSeen = -100.0f; minSeen = 100.0f;
            for (int k = 0; k < (int) (seconds * sr / blk); ++k)
            {
                v.block (l.data(), r.data(), blk);
                al.process (l.data(), r.data(), blk);
                maxSeen = jmax (maxSeen, al.gainDbNow.load()); minSeen = jmin (minSeen, al.gainDbNow.load());
            }
            return al.gainDbNow.load();
        };
        float mx, mn;
        const float g1 = converge (-22.0f, 60.0, mx, mn);
        check ("-22 LUFS voice converges to +6 dB", std::abs (g1 - 6.0f) < 0.8f && mx < 6.9f, "gain " + String (g1, 2) + " dB (peak " + String (mx, 2) + ")");
        const float g2 = converge (-38.0f, 60.0, mx, mn);
        check ("very quiet voice stops at +9 dB", std::abs (g2 - 9.0f) < 0.01f && mx <= 9.0001f, String (g2, 2));
        const float g3 = converge (-6.0f, 60.0, mx, mn);
        check ("very loud voice stops at -9 dB", std::abs (g3 + 9.0f) < 0.01f && mn >= -9.0001f, String (g3, 2));
        const float g4 = converge (-16.0f, 40.0, mx, mn);
        check ("already at target: stays put", std::abs (g4) < 0.7f, String (g4, 2));
        {
            AutoLeveler al; al.prepare (sr); al.on = true;
            Random rnd (3); std::vector<float> l ((size_t) blk), r ((size_t) blk);
            for (int k = 0; k < (int) (40 * sr / blk); ++k) { for (int i = 0; i < blk; ++i) l[(size_t) i] = r[(size_t) i] = (rnd.nextFloat() - 0.5f) * 0.0012f; al.process (l.data(), r.data(), blk); }
            check ("noise / silence never lifts the gain", std::abs (al.gainDbNow.load()) < 0.01f, String (al.gainDbNow.load(), 3));
        }
        {
            // speed: gentle, never a jump (max change per second)
            AutoLeveler al; al.prepare (sr); al.on = true; VoiceSim v; v.sr = sr; v.onLufs = -28.0f;
            std::vector<float> l ((size_t) blk), r ((size_t) blk); float prev = 0.0f, maxRate = 0.0f;
            for (int k = 0; k < (int) (20 * sr / blk); ++k)
            {
                v.block (l.data(), r.data(), blk); al.process (l.data(), r.data(), blk);
                if ((k + 1) % 100 == 0) { maxRate = jmax (maxRate, std::abs (al.gainDbNow.load() - prev)); prev = al.gainDbNow.load(); }   // change per second
            }
            check ("slow: no more than ~1.5 dB per second upward", maxRate <= 1.55f, String (maxRate, 2) + " dB/s");
        }
        {
            AutoLeveler al; al.prepare (sr); al.on = true; VoiceSim v; v.sr = sr; v.onLufs = -26.0f;
            std::vector<float> l ((size_t) blk), r ((size_t) blk);
            for (int k = 0; k < (int) (30 * sr / blk); ++k) { v.block (l.data(), r.data(), blk); al.process (l.data(), r.data(), blk); }
            const float on = al.gainDbNow.load();
            al.on = false;
            for (int k = 0; k < (int) (10 * sr / blk); ++k) { v.block (l.data(), r.data(), blk); al.process (l.data(), r.data(), blk); }
            check ("off: glides back to 0 dB", on > 5.0f && std::abs (al.gainDbNow.load()) < 0.01f, String (on, 1) + " -> " + String (al.gainDbNow.load(), 2));
        }

        // in the mixer: only B1 is leveled; A1 (what you hear) is untouched
        engine.prepareAll (sr, 480);
        for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) { engine.strips[s].route[b] = false; engine.routeSmooth[s][b] = 0.0f; }
        engine.strips[StripMic].route[BusB1] = true; engine.strips[StripMic].route[BusA1] = true;
        engine.routeSmooth[StripMic][BusB1] = 1.0f; engine.routeSmooth[StripMic][BusA1] = 1.0f;
        engine.micFxBypass = true; engine.monitorMode = 0; engine.strips[StripMic].mute = false; engine.strips[StripMic].gainDb = 0.0f; engine.strips[StripMic].meter.l = 0;
        for (auto& b : engine.buses) { b.gainDb = 0.0f; b.mute = false; }
        engine.safety.level.on = true;
        VoiceSim v; v.sr = sr; v.onLufs = -24.0f;
        std::vector<float> inL (480), inR (480), o0 (480), o1 (480);
        const float* ins[2] = { inL.data(), inL.data() };
        float* outs[2] = { o0.data(), o1.data() };
        float a1Peak = 0.0f, b1Peak = 0.0f;
        for (int k = 0; k < (int) (40 * sr / 480); ++k)
        {
            v.block (inL.data(), inR.data(), 480);
            if (k == (int) (35 * sr / 480)) { for (auto& bu : engine.buses) { bu.meter.l = 0.0f; bu.meter.r = 0.0f; } }
            engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
        }
        a1Peak = engine.buses[BusA1].meter.l.load(); b1Peak = engine.buses[BusB1].meter.l.load();
        const float diffDb = Decibels::gainToDecibels (b1Peak) - Decibels::gainToDecibels (a1Peak);
        check ("applies to B1 only", a1Peak > 0.01f && std::abs (diffDb - engine.safety.level.gainDbNow.load()) < 0.3f && engine.safety.level.gainDbNow.load() > 5.0f,
              "B1 is " + String (diffDb, 1) + " dB over A1, leveler at " + String (engine.safety.level.gainDbNow.load(), 1) + " dB");
        engine.safety.level.on = false; engine.safety.level.reset(); engine.micFxBypass = false;
        report ("Auto-level", res, ok);
    }
    Engine::sessionOverride = savedOverride;
    tmp.deleteRecursively();
    return allOk;
}

int runExtrasTest (const File& logFile)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString (newLine)); };
    Engine engine;
    const bool ok = runExtrasSelfTest (engine, out);
    out (ok ? "EXTRAS TEST PASSED" : "EXTRAS TEST FAILED");
    return ok ? 0 : 2;
}
