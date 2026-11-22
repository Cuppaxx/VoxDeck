// VoxDeck.exe --selftest mashup <log>
// Tempo detection on synthetic drum loops, the pitch-keeping stretch (drum onset spacing, a sine's pitch and
// smoothness, key shift), render speed on a 3-minute file, and a two-song mashup lined up on the playlist.
// Everything is written to a temp folder next to the log; Documents and the session are never touched.
#include "Mashup.h"
#include "SelfTest.h"

using namespace juce;

namespace
{
    // strong onsets (kick / snare): where short-term energy jumps far above what came just before
    std::vector<double> findOnsets (const AudioBuffer<float>& b, double sr, double refractorySec = 0.08)
    {
        const int n = b.getNumSamples();
        std::vector<double> pre ((size_t) n + 1, 0.0);
        for (int i = 0; i < n; ++i)
        {
            double v = 0.0;
            for (int c = 0; c < b.getNumChannels(); ++c) v += b.getSample (c, i);
            v /= b.getNumChannels();
            pre[(size_t) i + 1] = pre[(size_t) i] + v * v;
        }
        const int wa = (int) (sr * 0.004), wb = (int) (sr * 0.02);
        double peakE = 0.0;
        for (int i = 0; i + wa < n; i += wa) peakE = jmax (peakE, (pre[(size_t) (i + wa)] - pre[(size_t) i]) / wa);
        std::vector<double> out;
        int i = wb;
        while (i + wa < n)
        {
            const double after = (pre[(size_t) (i + wa)] - pre[(size_t) i]) / wa;
            const double before = (pre[(size_t) i] - pre[(size_t) (i - wb)]) / wb;
            if (after > 0.08 * peakE && after > 6.0 * before + 1.0e-9)
            {
                // the sharpest rise within the next 10 ms
                int best = i; double bestRise = -1.0;
                for (int j = i; j < jmin (n - wa, i + (int) (sr * 0.01)); ++j)
                {
                    const double a = (pre[(size_t) (j + wa)] - pre[(size_t) j]) / wa, bb = (pre[(size_t) j] - pre[(size_t) jmax (0, j - wa)]) / wa;
                    if (a - bb > bestRise) { bestRise = a - bb; best = j; }
                }
                out.push_back (best / sr);
                i = best + (int) (refractorySec * sr);
            }
            else ++i;
        }
        return out;
    }

    AudioBuffer<float> readAll (const File& f, AudioFormatManager& fm, double& sr)
    {
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr) return {};
        sr = r->sampleRate;
        AudioBuffer<float> b ((int) jmax (1u, r->numChannels), (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        return b;
    }

    // frequency by upward zero crossings (linear interpolation) over [from, to)
    double zeroCrossHz (const float* x, int from, int to, double sr)
    {
        double first = -1.0, last = -1.0; int count = 0;
        for (int i = from + 1; i < to; ++i)
            if (x[i - 1] < 0.0f && x[i] >= 0.0f)
            {
                const double t = (i - 1) + x[i - 1] / (x[i - 1] - x[i]);
                if (first < 0.0) first = t;
                last = t; ++count;
            }
        return count > 1 ? (count - 1) * sr / (last - first) : 0.0;
    }
}

int runMashupSelfTest (const File& logFile)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    AudioFormatManager fm;
    fm.registerBasicFormats();
    auto dir = logFile.getParentDirectory().getChildFile ("mashup-test");
    dir.deleteRecursively();
    dir.createDirectory();
    bool bad = false;
    auto check = [&] (bool ok, const String& line) { out (line + (ok ? "  ok" : "  FAIL")); if (! ok) bad = true; };

    // ---- 1. tempo detection
    out ("== Tempo detection (40 s synthetic songs, 44.1 kHz) ==");
    struct Case { double bpm, swing, intro; double sr; const char* what; };
    const Case cases[] = {
        { 90.0, 0.0, 0.0, 44100.0, "straight" },
        { 90.0, 0.3, 0.0, 44100.0, "swing 30%" },
        { 120.0, 0.0, 3.0, 44100.0, "3 s silent intro" },
        { 128.0, 0.0, 0.0, 48000.0, "straight, 48 kHz" },
        { 128.0, 0.2, 0.0, 44100.0, "swing 20%" },
        { 140.0, 0.0, 0.0, 44100.0, "straight" },
        { 140.0, 0.25, 3.0, 44100.0, "swing 25% + 3 s intro" },
        { 174.0, 0.0, 0.0, 44100.0, "straight" },
        { 174.0, 0.0, 3.0, 44100.0, "3 s silent intro" },
    };
    int seed = 7;
    for (auto& c : cases)
    {
        auto song = Mashup::synthSong (c.bpm, 40.0, c.sr, c.swing, c.intro, seed++, true);
        auto f = dir.getChildFile ("detect-" + String ((int) c.bpm) + "-" + String (seed) + ".wav");
        Mashup::writeWav (f, song, c.sr);
        const double t0 = Time::getMillisecondCounterHiRes();
        auto info = Mashup::detectTempo (f, fm, 0.0, 90.0);
        const double ms = Time::getMillisecondCounterHiRes() - t0;
        const double folded = Mashup::foldTo (info.bpm, c.bpm);
        const double firstErr = (info.firstBeatSec - c.intro) * 1000.0;
        // the first beat may be any beat of the first bar (the grid is the same), so compare modulo one beat
        const double beatMs = 60000.0 / c.bpm;
        double gridErr = std::fmod (std::abs (info.gridPhaseSec - c.intro) * 1000.0, beatMs);
        gridErr = jmin (gridErr, beatMs - gridErr);
        check (info.ok && std::abs (folded - c.bpm) <= 1.0 && std::abs (firstErr) <= 15.0,
               String (c.bpm, 0) + " BPM " + c.what + ": detected " + String (info.bpm, 2) + " (raw " + String (info.rawBpm, 2)
               + ", folded " + String (folded, 2) + ", err " + String (folded - c.bpm, 2) + "), confidence " + String (roundToInt (info.confidence * 100)) + "% (periodicity " + String (info.periodicity, 2) + ", grid contrast " + String (info.gridContrast, 2) + ")"
               + ", first beat " + String (info.firstBeatSec, 3) + " s (expected " + String (c.intro, 3) + ", " + String (firstErr, 1) + " ms)"
               + ", grid off by " + String (gridErr, 1) + " ms, downbeat guess " + String (info.downbeatSec, 3) + " s, " + String (ms, 0) + " ms");
    }
    {
        // noise has no tempo: confidence should be low
        AudioBuffer<float> nz (1, 44100 * 20);
        Random r (3);
        for (int i = 0; i < nz.getNumSamples(); ++i) nz.setSample (0, i, 0.2f * (r.nextFloat() * 2.0f - 1.0f));
        auto info = Mashup::detectTempo (nz, 44100.0);
        check (info.confidence < 0.3, "white noise: " + String (info.bpm, 1) + " BPM, confidence " + String (roundToInt (info.confidence * 100)) + "% (periodicity " + String (info.periodicity, 2) + ", grid contrast " + String (info.gridContrast, 2) + "): low, as it should be");
        auto silent = Mashup::detectTempo (AudioBuffer<float> (1, 44100 * 10), 44100.0);
        check (! silent.ok, "silence: no tempo (" + silent.error + ")");
    }

    // ---- 2. drum loop 120 -> 128 BPM: onset spacing
    out ("== Stretch: 120 BPM drum loop to 128 BPM ==");
    {
        const double sr = 44100.0;
        auto loop = Mashup::synthSong (120.0, 16.0, sr, 0.0, 0.0, 11, false);
        const double ratio = 120.0 / 128.0;
        const double t0 = Time::getMillisecondCounterHiRes();
        auto st = Mashup::Stretcher::process (loop, sr, ratio, 0.0);
        const double ms = Time::getMillisecondCounterHiRes() - t0;
        auto onIn = findOnsets (loop, sr), onOut = findOnsets (st, sr);
        double sum = 0.0, worst = 0.0; int n = 0;
        for (size_t i = 1; i < onOut.size(); ++i)
        {
            const double d = onOut[i] - onOut[i - 1];
            sum += d; ++n;
            worst = jmax (worst, std::abs (d - 60.0 / 128.0));
        }
        const double meanMs = n > 0 ? sum / n * 1000.0 : 0.0;
        // each output onset vs the input onset moved by the ratio
        double posWorst = 0.0;
        for (size_t i = 0; i < jmin (onIn.size(), onOut.size()); ++i) posWorst = jmax (posWorst, std::abs (onOut[i] - onIn[i] * ratio));
        check (onOut.size() + 1 >= onIn.size() && onOut.size() <= onIn.size() + 1 && std::abs (meanMs - 468.75) < 1.0 && worst < 0.006,
               "onsets in " + String ((int) onIn.size()) + ", out " + String ((int) onOut.size()) + "; spacing mean " + String (meanMs, 2)
               + " ms (expected 468.75), worst deviation " + String (worst * 1000.0, 2) + " ms, worst position error " + String (posWorst * 1000.0, 2)
               + " ms; length " + String (st.getNumSamples() / sr, 3) + " s (expected " + String (16.0 * ratio, 3) + "); " + String (ms, 0) + " ms");
        auto again = Mashup::detectTempo (st, sr);
        check (std::abs (Mashup::foldTo (again.bpm, 128.0) - 128.0) <= 1.0, "the stretched loop detects as " + String (again.bpm, 2) + " BPM");
        Mashup::writeWav (dir.getChildFile ("loop-120-to-128.wav"), st, sr);
    }

    // ---- 3. sine: pitch kept, no clicks
    out ("== Stretch: 440 Hz sine ==");
    {
        const double sr = 44100.0;
        AudioBuffer<float> sine (2, (int) (sr * 8.0));
        for (int i = 0; i < sine.getNumSamples(); ++i)
        {
            const float v = 0.5f * (float) std::sin (MathConstants<double>::twoPi * 440.0 * i / sr);
            sine.setSample (0, i, v); sine.setSample (1, i, v);
        }
        struct S { double ratio, semis, expectHz; };
        for (auto s : { S { 0.8, 0.0, 440.0 }, S { 1.25, 0.0, 440.0 }, S { 1.0, 3.0, 440.0 * std::pow (2.0, 3.0 / 12.0) },
                        S { 0.9375, -2.0, 440.0 * std::pow (2.0, -2.0 / 12.0) } })
        {
            auto y = Mashup::Stretcher::process (sine, sr, s.ratio, s.semis);
            const int n = y.getNumSamples();
            const int a = (int) (sr * 0.5), b = n - (int) (sr * 0.5);
            const float* x = y.getReadPointer (0);
            const double hz = zeroCrossHz (x, a, b, sr);
            // clicks: the largest second difference vs a clean sine's; level ripple over 20 ms windows
            const double w = MathConstants<double>::twoPi * s.expectHz / sr;
            double d2 = 0.0;
            for (int i = a + 2; i < b; ++i) d2 = jmax (d2, (double) std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
            const double d2Clean = 0.5 * w * w;
            double lo = 1.0e9, hi = 0.0;
            const int win = (int) (sr * 0.02);
            for (int i = a; i + win < b; i += win)
            {
                double e = 0.0;
                for (int j = 0; j < win; ++j) e += x[i + j] * x[i + j];
                e = std::sqrt (e / win);
                lo = jmin (lo, e); hi = jmax (hi, e);
            }
            const double rippleDb = 20.0 * std::log10 (hi / jmax (1.0e-9, lo));
            const double lenErr = n - sine.getNumSamples() * s.ratio;
            check (std::abs (hz - s.expectHz) <= 2.0 && d2 < d2Clean * 1.5 && rippleDb < 1.0 && std::abs (lenErr) <= 1.0,
                   "x" + String (s.ratio, 4) + (s.semis != 0.0 ? ", " + String (s.semis, 0) + " st" : String()) + ": " + String (hz, 2) + " Hz (expected "
                   + String (s.expectHz, 2) + "), largest step " + String (d2 / d2Clean, 2) + "x a clean sine's, level ripple " + String (rippleDb, 2)
                   + " dB, RMS " + String (hi, 3) + ", length " + String (n) + " (expected " + String (sine.getNumSamples() * s.ratio, 0) + ")");
        }
    }

    // ---- 4. a 3-minute stereo 44.1 kHz render
    out ("== Render speed: 3:00 stereo 44.1 kHz ==");
    {
        const double sr = 44100.0;
        auto f = dir.getChildFile ("three-minutes.wav");
        Mashup::writeWav (f, Mashup::synthSong (120.0, 180.0, sr, 0.1, 0.0, 21, true), sr);
        for (double semis : { 0.0, 2.0 })
        {
            auto o = dir.getChildFile (semis == 0.0 ? "three-minutes-128.flac" : "three-minutes-128-plus2.flac");
            String err;
            int calls = 0;
            const double t0 = Time::getMillisecondCounterHiRes();
            const bool ok = Mashup::renderRegion (f, fm, 0.0, 180.0, 120.0 / 128.0, semis, o, Playlist::RecFlac24, [&] (double) { ++calls; return true; }, err);
            const double ms = Time::getMillisecondCounterHiRes() - t0;
            double osr = 0.0;
            auto b = readAll (o, fm, osr);
            check (ok && std::abs (b.getNumSamples() - 180.0 * sr * 120.0 / 128.0) <= 1.0 && b.getNumChannels() == 2,
                   String (semis == 0.0 ? "120 -> 128 BPM" : "120 -> 128 BPM, +2 st") + " to FLAC 24: " + String (ms / 1000.0, 2) + " s ("
                   + String (180000.0 / ms, 1) + "x real time), " + String (b.getNumSamples() / sr, 3) + " s out, " + String (b.getNumChannels())
                   + " ch, " + String (calls) + " progress updates" + (ok ? String() : " - " + err));
        }
        // cancel stops it and leaves no file
        auto o = dir.getChildFile ("cancelled.wav");
        String err;
        const bool ok = Mashup::renderRegion (f, fm, 0.0, 180.0, 0.9, 0.0, o, Playlist::RecWav24, [] (double p) { return p < 0.2; }, err);
        check (! ok && ! o.existsAsFile() && err == "cancelled", "cancel at 20%: stopped, no file left");
    }

    // ---- 5. a mashup on the playlist
    out ("== Mashup: 120 BPM (3 s intro) + 140 BPM, target 130 (average) ==");
    {
        const double sr = 44100.0;
        auto fa = dir.getChildFile ("Song A 120.wav"), fb = dir.getChildFile ("Song B 140.wav");
        Mashup::writeWav (fa, Mashup::synthSong (120.0, 50.0, sr, 0.0, 3.0, 31, true), sr);
        Mashup::writeWav (fb, Mashup::synthSong (140.0, 50.0, 48000.0, 0.15, 0.0, 32, true), 48000.0);
        Playlist::Arrangement arr;
        arr.bpm = 140.0;
        const int ida = arr.addFile (fa, 0, 4.0, fm) != nullptr ? arr.clips.back().id : -1;
        const int idb = arr.addFile (fb, 1, 8.0, fm) != nullptr ? arr.clips.back().id : -1;
        if (ida < 0 || idb < 0) { check (false, "test songs unreadable"); }
        else
        {
            Mashup::Settings st;
            const Playlist::Clip* clips[] = { arr.find (ida), arr.find (idb) };
            for (int i = 0; i < 2; ++i)
            {
                auto& s = st.song[i];
                s = Mashup::songFromClip (*clips[i], arr.secondsPerBeat());
                auto info = Mashup::detectTempoCached (s.file, fm, s.startSec);
                s.bpm = info.bpm;
                s.firstBeatSec = Mashup::firstBeatInRegion (info, s.startSec, s.lenSec);
                out (String ("song ") + (i == 0 ? "A" : "B") + ": " + String (info.bpm, 2) + " BPM, first beat " + String (s.firstBeatSec, 3) + " s");
            }
            // a second lookup comes from the cache
            const double tc = Time::getMillisecondCounterHiRes();
            Mashup::detectTempoCached (fa, fm, 0.0);
            check (Time::getMillisecondCounterHiRes() - tc < 5.0, "second analysis of the same file comes from the cache");
            st.song[1].semitones = -1.0;
            st.song[1].level = 0.8f;
            st.targetBpm = (st.song[0].bpm + st.song[1].bpm) * 0.5;
            st.outDir = dir.getChildFile ("Recordings");
            st.format = Playlist::RecFlac24;
            const auto clipsBefore = arr.clips.size();
            auto res = Mashup::render (st, fm, {});
            const bool placed = res.ok && Mashup::place (arr, res, st, fm);
            check (placed && arr.clips.size() == clipsBefore + 2 && std::abs (arr.bpm - st.targetBpm) < 1.0e-9,
                   "rendered in " + String (res.renderMs / 1000.0, 2) + " s, placed on tracks " + String (res.track[0] + 1) + " and " + String (res.track[1] + 1)
                   + ", project tempo " + String (arr.bpm, 2) + (res.ok ? String() : " - " + res.error));
            if (placed)
            {
                const double spb = arr.secondsPerBeat();
                std::vector<double> on[2];
                double startSec[2] {};
                for (int i = 0; i < 2; ++i)
                {
                    auto* c = arr.find (res.newClipId[i]);
                    double fsr = 0.0;
                    auto b = readAll (c->file, fm, fsr);
                    startSec[i] = c->startBeat * spb;
                    for (double t : findOnsets (b, fsr)) on[i].push_back (startSec[i] + t);
                }
                const double sharedBeat = (arr.find (res.newClipId[0])->startBeat * spb + res.firstBeatOut[0]) / spb;
                out ("shared first beat at beat " + String (sharedBeat, 3) + " (bar line: " + String (std::abs (sharedBeat / 4.0 - std::round (sharedBeat / 4.0)) < 1.0e-6 ? "yes" : "no") + ")"
                     + "; A starts at beat " + String (arr.find (res.newClipId[0])->startBeat, 3) + ", B at " + String (arr.find (res.newClipId[1])->startBeat, 3));
                // every onset of A in the overlap vs the nearest onset of B
                std::vector<double> diffs;
                for (double t : on[0])
                {
                    if (t < on[1].front() - 0.01 || t > on[1].back() + 0.01) continue;
                    double best = 1.0e9;
                    for (double u : on[1]) if (std::abs (u - t) < std::abs (best)) best = u - t;
                    diffs.push_back (best);
                }
                double worst = 0.0, med = 0.0, last = 0.0;
                if (! diffs.empty())
                {
                    auto s = diffs;
                    for (auto& d : s) d = std::abs (d);
                    std::sort (s.begin(), s.end());
                    med = s[s.size() / 2]; worst = s.back(); last = diffs.back();
                }
                check (diffs.size() >= 32 && worst <= 0.010,
                       String ((int) diffs.size()) + " onsets of A matched against B: median " + String (med * 1000.0, 2) + " ms, worst " + String (worst * 1000.0, 2)
                       + " ms, last one " + String (last * 1000.0, 2) + " ms (A " + String ((int) on[0].size()) + " onsets, B " + String ((int) on[1].size()) + ")");
                check (res.file[0].getParentDirectory() == st.outDir && fa.existsAsFile() && fb.existsAsFile(),
                       "new files in the output folder (" + res.file[0].getFileName() + ", " + res.file[1].getFileName() + "), originals untouched");
                const auto* nb = arr.find (res.newClipId[1]);
                check (nb != nullptr && std::abs (nb->gain - 0.8f) < 1.0e-6, "level carried to the new clip's gain");
            }
        }
    }

    dir.deleteRecursively();
    out (bad ? "MASHUP: FAIL" : "MASHUP: ALL OK");
    return bad ? 1 : 0;
}
