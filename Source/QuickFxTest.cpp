// VoxDeck.exe --selftest quickfx <log>
// QUICK FX through the real mixer callback, offline: a test signal on the mic (mic FX chain bypassed, so it's empty),
// measured on A1 (headphones) and B1 (Discord) straight from the bus buffers.
#include "Engine.h"
#include "QuickFx.h"

using namespace juce;

namespace
{
    constexpr double SR = 48000.0;
    constexpr int BS = 480;

    struct Capture { std::vector<float> a1l, a1r, b1l, b1r; void clear() { a1l.clear(); a1r.clear(); b1l.clear(); b1r.clear(); } };

    double rmsDb (const std::vector<float>& x, size_t from, size_t to)
    {
        double s = 0.0; to = jmin (to, x.size());
        for (size_t i = from; i < to; ++i) s += (double) x[i] * x[i];
        return 10.0 * std::log10 (jmax (1.0e-20, s / (double) jmax ((size_t) 1, to - from)));
    }
    std::vector<float> monoOf (const std::vector<float>& l, const std::vector<float>& r)
    {
        std::vector<float> m (l.size());
        for (size_t i = 0; i < l.size(); ++i) m[i] = 0.5f * (l[i] + r[i]);
        return m;
    }
    // peak frequency (Hann window, 32k FFT, parabolic interpolation on log magnitude)
    double peakHz (const std::vector<float>& x, size_t from)
    {
        constexpr int order = 15, N = 1 << order;
        dsp::FFT fft (order);
        std::vector<float> w ((size_t) N * 2, 0.0f);
        for (int i = 0; i < N && from + (size_t) i < x.size(); ++i)
            w[(size_t) i] = x[from + (size_t) i] * (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * i / (N - 1)));
        fft.performFrequencyOnlyForwardTransform (w.data());
        int best = 2;
        for (int k = 2; k < N / 2 - 1; ++k) if (w[(size_t) k] > w[(size_t) best]) best = k;
        const double a = std::log (jmax (1e-12f, w[(size_t) best - 1])), b = std::log (jmax (1e-12f, w[(size_t) best])), c = std::log (jmax (1e-12f, w[(size_t) best + 1]));
        const double off = 0.5 * (a - c) / (a - 2.0 * b + c);
        return (best + jlimit (-0.5, 0.5, off)) * SR / N;
    }
    // energy in a band (Hz), summed over 8k-FFT frames of a range
    double bandDb (const std::vector<float>& x, size_t from, size_t to, double lo, double hi)
    {
        constexpr int order = 13, N = 1 << order;
        dsp::FFT fft (order);
        double e = 0.0;
        for (size_t s = from; s + N <= jmin (to, x.size()); s += N)
        {
            std::vector<float> w ((size_t) N * 2, 0.0f);
            for (int i = 0; i < N; ++i) w[(size_t) i] = x[s + (size_t) i] * (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * i / (N - 1)));
            fft.performFrequencyOnlyForwardTransform (w.data());
            for (int k = 1; k < N / 2; ++k) { const double f = k * SR / N; if (f >= lo && f < hi) e += (double) w[(size_t) k] * w[(size_t) k]; }
        }
        return 10.0 * std::log10 (jmax (1e-20, e));
    }
}

int runQuickFxTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    Engine::sessionOverride = logFile.getSiblingFile ("quickfx-session.xml");

    auto setup = [] (Engine& e)
    {
        e.prepareAll (SR, BS);
        for (int st = 0; st < NumStrips; ++st) for (int b = 0; b < NumBuses; ++b) { e.strips[st].route[b] = false; e.routeSmooth[st][b] = 0.0f; }
        for (int b : { (int) BusA1, (int) BusB1 }) { e.strips[StripMic].route[b] = true; e.routeSmooth[StripMic][b] = 1.0f; }
        e.strips[StripMic].mute = false; e.strips[StripMic].gainDb = 0.0f; e.micFxBypass = true; e.monitorMode = 0;
        for (auto& b : e.buses) { b.gainDb = 0.0f; b.mute = false; }
        e.asioActive = false;
    };
    // run `samples` of gen(sample index) through the mic; capture A1 / B1 from the bus buffers
    juce::int64 clock = 0;
    auto run = [&clock] (Engine& e, const std::function<float (juce::int64)>& gen, int samples, Capture* cap, const std::function<void (int)>& perBlock = {})
    {
        std::vector<float> in (BS), o0 (BS), o1 (BS);
        const float* ins[2] = { in.data(), in.data() };
        float* outs[2] = { o0.data(), o1.data() };
        for (int done = 0, blk = 0; done < samples; done += BS, ++blk)
        {
            if (perBlock) perBlock (blk);
            for (int i = 0; i < BS; ++i) in[(size_t) i] = gen (clock + i);
            e.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, BS, {});
            clock += BS;
            if (cap != nullptr)
                for (int i = 0; i < BS; ++i)
                {
                    cap->a1l.push_back (e.busBuf[BusA1].getSample (0, i)); cap->a1r.push_back (e.busBuf[BusA1].getSample (1, i));
                    cap->b1l.push_back (e.busBuf[BusB1].getSample (0, i)); cap->b1r.push_back (e.busBuf[BusB1].getSample (1, i));
                }
        }
    };
    // a voice-ish test signal: 140 Hz harmonics with a slow syllable envelope plus a little noise
    auto voice = [] (juce::int64 t)
    {
        const double s = (double) t / SR;
        double v = 0.0;
        for (int k = 1; k * 140.0 < 7000.0; ++k) v += std::sin (MathConstants<double>::twoPi * 140.0 * k * s + k * 0.7) / k;
        const double env = 0.55 + 0.45 * std::sin (MathConstants<double>::twoPi * 2.3 * s);
        Random r ((int64) t * 7919 + 13);
        return (float) (0.12 * env * v + 0.01 * (r.nextFloat() - 0.5f));
    };
    auto sine = [] (double hz, float amp) { return [hz, amp] (juce::int64 t) { return amp * (float) std::sin (MathConstants<double>::twoPi * hz * (double) t / SR); }; };

    out ("QUICK FX self test  (" + String (SR / 1000.0, 0) + " kHz, " + String (BS) + "-sample blocks, mic chain bypassed, mic -> A1 + B1)");

    // ---- 1. each effect on, then off: once its ramp / tail is done the output is bit-identical to a mixer that never had it
    out ("");
    out ("== Off = bit-identical (each effect on for 0.5 s, off, tail allowed to finish)");
    for (int f = 0; f < QuickFx::NumEffects; ++f)
    {
        Engine ref, e;
        setup (ref); setup (e);
        Capture cr, ce;
        const auto start = clock;
        // the two engines must see the same samples: run them block by block from the same clock
        auto gen = [&voice, start] (juce::int64 t) { return voice (t - start); };
        const int total = (int) (SR * 10.0), onAt = (int) (SR * 0.5) / BS, offAt = (int) (SR * 1.0) / BS;
        auto saved = clock;
        run (ref, gen, total, &cr);
        clock = saved;
        run (e, gen, total, &ce, [&] (int blk) { if (blk == onAt) e.quick.setOn (f, true); if (blk == offAt) e.quick.setOn (f, false); });
        const size_t from = (size_t) (SR * 9.0);
        float d = 0.0f; bool sameA = true, sameB = true;
        for (size_t i = from; i < ce.b1l.size(); ++i)
        {
            sameB &= ce.b1l[i] == cr.b1l[i] && ce.b1r[i] == cr.b1r[i];
            sameA &= ce.a1l[i] == cr.a1l[i] && ce.a1r[i] == cr.a1r[i];
            d = jmax (d, std::abs (ce.b1l[i] - cr.b1l[i]));
        }
        // and while it was on it really did something
        float diffOn = 0.0f;
        for (size_t i = (size_t) (SR * 0.7); i < (size_t) (SR * 1.0); ++i) diffOn = jmax (diffOn, std::abs (ce.b1l[i] - cr.b1l[i]) + std::abs (ce.b1r[i] - cr.b1r[i]));
        check (sameA && sameB && ! e.quickMic.running() && diffOn > 1.0e-3f,
               QuickFx::label (f) + ": 8 s after off, A1 + B1 bit-identical to dry (max diff " + String (d, 9) + "), stopped running; while on it changed the signal by up to " + String (diffOn, 3));
    }

    // ---- 2. no clicks: switching on / off (and moving AMOUNT) mid-signal. A 110 Hz sine has nothing above 4 kHz, a click
    // does: the 4 kHz high-passed output right after each switch must stay at the level the effect itself makes elsewhere.
    out ("");
    out ("== No clicks (110 Hz sine 0.3; 12 on/off switches + 15 AMOUNT moves at odd moments; HF = 4 kHz high-pass peak in the 120 ms after each event)");
    {
        const float amp = 0.3f;
        const double drySt = amp * 2.0 * std::sin (MathConstants<double>::pi * 110.0 / SR);
        for (int f = 0; f < QuickFx::NumEffects; ++f)
        {
            Engine e; setup (e);
            if (f == QuickFx::Pitch) e.quick.setAmount (f, -5.0f);
            if (f == QuickFx::Pan) e.quick.setAmount (f, 1.0f);
            Capture c;
            Random rnd (f + 3);
            std::vector<size_t> events; StringArray evName;
            const auto start = clock;
            run (e, sine (110.0, amp), (int) (SR * 8.0), &c, [&] (int blk)
            {
                const size_t at = (size_t) (clock - start);
                if (blk > 20 && blk % 37 == 0) { e.quick.toggle (f); events.push_back (at); evName.add (e.quick.on[f].load() ? "on" : "off"); }   // on / off
                if (blk > 20 && blk % 53 == 0)
                {
                    const float lo = QuickFx::minAmount (f), hi = QuickFx::maxAmount (f);
                    e.quick.setAmount (f, f == QuickFx::Pitch ? -12.0f + rnd.nextFloat() * 24.0f : lo + rnd.nextFloat() * (hi - lo));
                    events.push_back (at); evName.add ("amount " + QuickFx::amountText (f, e.quick.amount[f].load()) + (e.quick.on[f].load() ? " (on)" : " (off)"));
                }
            });
            std::vector<bool> inEvt (c.b1l.size(), false);
            for (auto ev : events) for (size_t i = ev; i < jmin (inEvt.size(), ev + (size_t) (SR * 0.12)); ++i) inEvt[i] = true;
            double evHf = 0.0, stHf = 0.0, evSt = 0.0, stSt = 0.0;
            for (auto* v : { &c.b1l, &c.b1r, &c.a1l, &c.a1r })
            {
                IIRFilter h1, h2;
                h1.setCoefficients (IIRCoefficients::makeHighPass (SR, 4000.0, 0.54)); h2.setCoefficients (IIRCoefficients::makeHighPass (SR, 4000.0, 1.31));
                std::vector<float> hp (*v);
                h1.processSamples (hp.data(), (int) hp.size()); h2.processSamples (hp.data(), (int) hp.size());
                for (size_t i = (size_t) (SR * 0.2); i < hp.size(); ++i)
                {
                    const double a = std::abs (hp[i]), st = std::abs ((*v)[i] - (*v)[i - 1]);
                    if (inEvt[i]) { evHf = jmax (evHf, a); evSt = jmax (evSt, st); } else { stHf = jmax (stHf, a); stSt = jmax (stSt, st); }
                }
            }
            auto db = [] (double x) { return 20.0 * std::log10 (jmax (1.0e-9, x)); };
            const bool ok = db (evHf) <= jmax (db (stHf) + 6.0, -70.0) && evSt <= jmax (stSt, drySt) * 1.25;
            check (ok, QuickFx::label (f) + ": HF after switches " + String (db (evHf), 1) + " dBFS (elsewhere " + String (db (stHf), 1) + "), largest step "
                       + String (evSt / drySt, 2) + "x the dry sine's (elsewhere " + String (stSt / drySt, 2) + "x)");
        }
    }
    // ---- 3. ECHO: the repeat lands 300 ms later and decays by the feedback
    out ("");
    out ("== ECHO timing and decay (a 20 ms 1 kHz burst, AMOUNT 50 %)");
    {
        Engine e; setup (e);
        e.quick.setAmount (QuickFx::Echo, 0.5f); e.quick.setOn (QuickFx::Echo, true);
        run (e, [] (juce::int64) { return 0.0f; }, (int) (SR * 0.3), nullptr);
        const auto t0 = clock;
        const int burstLen = (int) (SR * 0.02);
        auto burst = [t0, burstLen] (juce::int64 t) -> float
        {
            const auto k = t - t0;
            if (k < 0 || k >= burstLen) return 0.0f;
            return 0.5f * (float) (std::sin (MathConstants<double>::twoPi * 1000.0 * k / SR) * (0.5 - 0.5 * std::cos (MathConstants<double>::twoPi * k / burstLen)));
        };
        Capture c;
        run (e, burst, (int) (SR * 1.4), &c);
        // cross-correlate with the burst around each expected repeat
        auto corrAt = [&] (int centre, int& bestLag)
        {
            double best = -1.0; bestLag = centre;
            for (int lag = centre - 2400; lag <= centre + 2400; ++lag)
            {
                if (lag < 0 || lag + burstLen >= (int) c.b1l.size()) continue;
                double s = 0.0;
                for (int k = 0; k < burstLen; ++k) s += c.b1l[(size_t) (lag + k)] * burst (t0 + k);
                if (std::abs (s) > best) { best = std::abs (s); bestLag = lag; }
            }
            return best;
        };
        int l0, l1, l2;
        const double c0 = corrAt (0, l0), c1 = corrAt ((int) (SR * 0.3), l1), c2 = corrAt ((int) (SR * 0.6), l2);
        const double ms1 = (l1 - l0) * 1000.0 / SR, ms2 = (l2 - l1) * 1000.0 / SR;
        const double r1 = 20.0 * std::log10 (c1 / c0), r2 = 20.0 * std::log10 (c2 / c1);
        out ("  repeat 1 at +" + String (ms1, 2) + " ms, " + String (r1, 1) + " dB vs the voice; repeat 2 at +" + String (ms2, 2) + " ms, " + String (r2, 1) + " dB vs repeat 1");
        check (std::abs (ms1 - 300.0) < 0.5 && std::abs (ms2 - 300.0) < 0.5, "repeats 300 ms apart");
        check (std::abs (r1 - 20.0 * std::log10 (0.625)) < 1.0, "first repeat at the return level (0.625 = -4.1 dB at 50 %)");
        check (r2 < -5.0 && r2 > -10.0, "each repeat decays by the feedback (42.5 % = -7.4 dB, plus the tone filter)");
        // A1 hears the same
        check (std::abs (rmsDb (c.a1l, 0, c.a1l.size()) - rmsDb (c.b1l, 0, c.b1l.size())) < 0.01, "A1 (headphones) gets the same echo as B1");
    }

    // ---- 4. REVERB: the tail gets longer with AMOUNT
    out ("");
    out ("== REVERB tail (RT60 from the energy decay of a 50 ms noise burst, T20 fit)");
    {
        double prev = 0.0; bool grows = true; String line;
        for (float a : { 0.0f, 0.5f, 1.0f })
        {
            Engine e; setup (e);
            e.quick.setAmount (QuickFx::Reverb, a); e.quick.setOn (QuickFx::Reverb, true);
            run (e, [] (juce::int64) { return 0.0f; }, (int) (SR * 0.3), nullptr);
            const auto t0 = clock;
            Capture c;
            run (e, [t0] (juce::int64 t) { Random r (t); return (t - t0) < (juce::int64) (SR * 0.05) ? 0.3f * (r.nextFloat() * 2.0f - 1.0f) : 0.0f; }, (int) (SR * 7.0), &c);
            // Schroeder backward integration of the wet tail (mono sum) after the burst
            auto m = monoOf (c.b1l, c.b1r);
            const size_t s0 = (size_t) (SR * 0.06);
            std::vector<double> sch (m.size() - s0 + 1, 0.0);
            for (size_t i = m.size(); i-- > s0;) sch[i - s0] = sch[i - s0 + 1] + (double) m[i] * m[i];
            const double e0 = sch[0];
            auto timeAt = [&] (double db) { for (size_t i = 0; i < sch.size(); ++i) if (10.0 * std::log10 (sch[i] / e0 + 1e-30) <= db) return (double) i / SR; return -1.0; };
            const double t5 = timeAt (-5.0), t25 = timeAt (-25.0);
            const double rt = (t25 - t5) * 3.0;
            line << "amount " << roundToInt (a * 100) << "%: RT60 " << String (rt, 2) << " s   ";
            if (rt <= prev) grows = false;
            prev = rt;
        }
        out ("  " + line);
        check (grows, "RT60 grows with AMOUNT (room -> hall)");
    }

    // ---- 5. PITCH: a sine moves by exactly the ratio; latency
    out ("");
    out ("== PITCH (220 Hz sine)");
    for (float st : { 12.0f, -12.0f, 5.0f, -5.0f })
    {
        Engine e; setup (e);
        e.quick.setAmount (QuickFx::Pitch, st); e.quick.setOn (QuickFx::Pitch, true);
        Capture c;
        run (e, sine (220.0, 0.3f), (int) (SR * 2.0), &c);
        const double want = 220.0 * std::pow (2.0, st / 12.0);
        const double hzB = peakHz (c.b1l, (size_t) (SR * 1.0)), hzA = peakHz (c.a1l, (size_t) (SR * 1.0));
        const double lvl = rmsDb (c.b1l, (size_t) (SR * 1.0), (size_t) (SR * 2.0)) - rmsDb (std::vector<float> (1, 0.3f / std::sqrt (2.0f)), 0, 1);
        const int lat = e.quickMic.pitchLatencySamples();
        check (std::abs (hzB / want - 1.0) < 0.01 && std::abs (hzA / want - 1.0) < 0.01,
               (st > 0 ? "+" : "") + String ((int) st) + " st: B1 " + String (hzB, 2) + " Hz, A1 " + String (hzA, 2) + " Hz (want " + String (want, 2)
               + ", error " + String ((hzB / want - 1.0) * 100.0, 3) + " %), level " + String (lvl, 1) + " dB, latency " + String (lat) + " samples = " + String (lat * 1000.0 / SR, 1) + " ms");
    }
    {
        // measured latency: a tone that starts after silence, onset (half the steady level) vs the dry path
        auto onsetMs = [&] (bool on, float st)
        {
            Engine e; setup (e);
            e.quick.setAmount (QuickFx::Pitch, st); e.quick.setOn (QuickFx::Pitch, on);
            run (e, [] (juce::int64) { return 0.0f; }, (int) (SR * 0.5), nullptr);
            const auto t0 = clock;
            Capture c;
            run (e, [t0] (juce::int64 t) { return 0.3f * (float) std::sin (MathConstants<double>::twoPi * 220.0 * (double) (t - t0) / SR); }, (int) (SR * 0.5), &c);
            float steady = 0.0f; for (size_t i = (size_t) (SR * 0.3); i < c.b1l.size(); ++i) steady = jmax (steady, std::abs (c.b1l[i]));
            for (size_t i = 0; i < c.b1l.size(); ++i) if (std::abs (c.b1l[i]) > 0.5f * steady) return i * 1000.0 / SR;
            return -1.0;
        };
        const double dry = onsetMs (false, 0.0f), up = onsetMs (true, 5.0f), down = onsetMs (true, -12.0f);
        out ("  measured onset delay vs dry: +5 st " + String (up - dry, 1) + " ms, -12 st " + String (down - dry, 1) + " ms");
        check (up - dry < 20.0 && down - dry < 35.0, "pitch latency: low-latency lane for up-shifts, longer grains only for big down-shifts");
    }

    // ---- 6. PAN
    out ("");
    out ("== PAN (constant-power; 1 kHz sine 0.25)");
    {
        auto levels = [&] (bool on, float p, double& l, double& r, double& mono, bool& differs)
        {
            Engine e; setup (e);
            e.quick.setAmount (QuickFx::Pan, p); e.quick.setOn (QuickFx::Pan, on);
            Capture c;
            run (e, sine (1000.0, 0.25f), (int) (SR * 1.0), &c);
            const size_t a = (size_t) (SR * 0.5), b = c.b1l.size();
            l = rmsDb (c.b1l, a, b); r = rmsDb (c.b1r, a, b); mono = rmsDb (monoOf (c.b1l, c.b1r), a, b);
            differs = false; for (size_t i = a; i < b; ++i) differs |= c.b1l[i] != c.b1r[i];
        };
        double cl, cr, cm, l, r, m; bool d0, d1;
        levels (false, 0.0f, cl, cr, cm, d0);
        for (float p : { -1.0f, -0.5f, 0.5f, 1.0f })
        {
            levels (true, p, l, r, m, d1);
            out ("  " + QuickFx::amountText (QuickFx::Pan, p) + ":  B1 L " + String (l - cl, 2) + " dB, R " + (r < -150 ? String ("silent") : String (r - cr, 2) + " dB")
                 + ",  power " + String (10.0 * std::log10 ((std::pow (10.0, l / 10.0) + std::pow (10.0, r / 10.0)) / (std::pow (10.0, cl / 10.0) + std::pow (10.0, cr / 10.0))), 2)
                 + " dB,  mono sum (L+R)/2 " + String (m - cm, 2) + " dB vs centre");
            if (std::abs (p) == 1.0f)
                check (d1 && std::abs ((p < 0 ? l - cl : r - cr) - 3.01) < 0.05 && (p < 0 ? r : l) < -150.0, "hard " + String (p < 0 ? "L" : "R") + ": that side +3 dB, the other silent, B1 L != R (stereo reaches B1)");
        }
        check (! d0, "PAN off: B1 L == R (mono mic)");
    }

    // ---- 7. BEHIND
    out ("");
    out ("== BEHIND (voice-like signal, AMOUNT 60 %)");
    {
        Engine ref, e; setup (ref); setup (e);
        e.quick.setOn (QuickFx::Behind, true);
        const auto start = clock;
        auto gen = [&voice, start] (juce::int64 t) { return voice (t - start); };
        Capture cr, ce;
        auto saved = clock;
        run (ref, gen, (int) (SR * 3.0), &cr);
        clock = saved;
        run (e, gen, (int) (SR * 3.0), &ce);
        const size_t a = (size_t) (SR * 0.5), b = (size_t) (SR * 3.0);
        auto dm = monoOf (cr.b1l, cr.b1r), wm = monoOf (ce.b1l, ce.b1r);
        const double hfDrop = bandDb (wm, a, b, 4000.0, 16000.0) - bandDb (dm, a, b, 4000.0, 16000.0);
        const double midDrop = bandDb (wm, a, b, 2500.0, 4000.0) - bandDb (dm, a, b, 2500.0, 4000.0);
        const double lowDrop = bandDb (wm, a, b, 80.0, 600.0) - bandDb (dm, a, b, 80.0, 600.0);
        const double lvl = rmsDb (wm, a, b) - rmsDb (dm, a, b);
        const double chAvg = 10.0 * std::log10 (0.5 * (std::pow (10.0, rmsDb (ce.b1l, a, b) / 10.0) + std::pow (10.0, rmsDb (ce.b1r, a, b) / 10.0)));
        const double monoVsCh = rmsDb (wm, a, b) - chAvg;
        double num = 0, el = 0, er = 0;
        for (size_t i = a; i < b; ++i) { num += (double) ce.b1l[i] * ce.b1r[i]; el += (double) ce.b1l[i] * ce.b1l[i]; er += (double) ce.b1r[i] * ce.b1r[i]; }
        const double corr = num / std::sqrt (el * er);
        out ("  mono sum vs dry: 4-16 kHz " + String (hfDrop, 1) + " dB, 2.5-4 kHz " + String (midDrop, 1) + " dB, 80-600 Hz " + String (lowDrop, 1) + " dB, overall " + String (lvl, 1) + " dB");
        out ("  L/R correlation " + String (corr, 3) + ", mono sum vs the channels' own level " + String (monoVsCh, 2) + " dB");
        check (hfDrop < -12.0, "the highs drop clearly (behind / far away)");
        check (lvl < -2.0 && lvl > -12.0, "a bit quieter overall, nothing near silence");
        check (corr > 0.6 && corr < 0.9999 && monoVsCh > -1.5, "stereo: L and R differ (decorrelated room), but the mono sum doesn't cancel");
    }

    // ---- 8. monitor modes: the zero-latency monitor hears QUICK FX too, the dry monitor stays dry
    out ("");
    out ("== A1 monitor modes (PAN hard L)");
    for (int mode : { 1, 2 })
    {
        Engine e; setup (e); e.monitorMode = mode;
        e.quick.setAmount (QuickFx::Pan, -1.0f); e.quick.setOn (QuickFx::Pan, true);
        Capture c;
        run (e, sine (500.0, 0.2f), (int) (SR * 0.5), &c);
        const double l = rmsDb (c.a1l, (size_t) (SR * 0.25), c.a1l.size()), r = rmsDb (c.a1r, (size_t) (SR * 0.25), c.a1r.size());
        check (mode == 1 ? r < -150.0 : std::abs (l - r) < 0.01, String (mode == 1 ? "zero-latency monitor: A1 panned too" : "dry monitor: A1 stays dry") + " (L " + String (l, 1) + " / R " + (r < -150 ? String ("silent") : String (r, 1)) + " dB)");
    }

    // ---- 9. session round trip, scenes
    out ("");
    out ("== Session + scenes");
    {
        Engine e; setup (e);
        e.quick.setOn (QuickFx::Echo, true); e.quick.setAmount (QuickFx::Echo, 0.3f);
        e.quick.setOn (QuickFx::Pan, true); e.quick.setAmount (QuickFx::Pan, 0.42f);
        e.quick.setAmount (QuickFx::Pitch, -7.0f);
        e.quick.keys[QuickFx::Behind] = Hotkey::parse ("118:1:1:0");
        e.quick.allOffKey = Hotkey::parse ("119:0:1:0");
        auto x = e.buildSession();
        Engine back;
        back.loadFrom (*x);
        bool same = true;
        for (int f = 0; f < QuickFx::NumEffects; ++f)
            same &= back.quick.on[f].load() == e.quick.on[f].load() && std::abs (back.quick.amount[f].load() - e.quick.amount[f].load()) < 1e-6f && back.quick.keys[f] == e.quick.keys[f];
        same &= back.quick.allOffKey == e.quick.allOffKey;
        check (same, "save / load: every on / amount / hotkey comes back (" + e.quick.toXml (true)->toString (XmlElement::TextFormat().singleLine().withoutHeader()) + ")");
        // older session without <QuickFx>: all off
        back.quick.setOn (QuickFx::Reverb, true);
        XmlElement old ("VoxDeck"); old.createNewChildElement ("Mixer");
        back.loadFrom (old);
        check (! back.quick.any(), "an older session (no <QuickFx>) loads with everything off");

        // scenes
        const int sA = e.scenes.add ("Echo + pan");
        e.quick.allOff(); e.quick.setAmount (QuickFx::Echo, 0.9f); e.quick.setOn (QuickFx::Behind, true);
        e.scenes.recall (sA, false);
        check (e.quick.on[QuickFx::Echo].load() && e.quick.on[QuickFx::Pan].load() && ! e.quick.on[QuickFx::Behind].load()
               && std::abs (e.quick.amount[QuickFx::Echo].load() - 0.3f) < 1e-6f, "scene recall restores which are on and their amounts");
        e.scenes.ensureStarters();
        bool startersOff = true;
        for (auto& sc : e.scenes.scenes) if (sc.name != "Echo + pan") { e.scenes.recall (sc.id, false); startersOff &= ! e.quick.any(); }
        check (startersOff, "a scene saved with no QUICK FX on (the starters) switches them off");
        // a scene from before QUICK FX: leaves it alone
        e.quick.setOn (QuickFx::Pitch, true);
        if (auto* sc = e.scenes.find (sA)) if (sc->state != nullptr) sc->state->deleteAllChildElementsWithTagName ("QuickFx");
        e.scenes.recall (sA, false);
        check (e.quick.on[QuickFx::Pitch].load(), "a scene saved before QUICK FX existed leaves it as it is");
        // actions (MIDI / Stream Deck / remote)
        e.quick.allOff();
        const bool okT = e.actions.trigger ("mic.quick.behind") && e.quick.on[QuickFx::Behind].load();
        const bool okA = e.actions.setValue ("mic.quick.pitch.amount", 12.0) && e.quick.amount[QuickFx::Pitch].load() == 12.0f;
        const bool okP = e.actions.setValue ("mic.quick.pan.amount", -100.0) && e.quick.amount[QuickFx::Pan].load() == -1.0f;
        const bool okO = e.actions.trigger ("mic.quick.alloff") && ! e.quick.any();
        int n = 0; for (auto& a : e.actions.list()) if (a.id.startsWith ("mic.quick.")) ++n;
        check (okT && okA && okP && okO && n == 11, "actions: mic.quick.<fx> toggles, .amount values, mic.quick.alloff (" + String (n) + " actions)");
    }

    // ---- 10. CPU with everything on
    out ("");
    out ("== CPU (everything on, voice-like signal, 20 s)");
    {
        Engine e; setup (e);
        e.quick.setAmount (QuickFx::Pitch, -5.0f);   // the heavier (22 ms) pitch lane
        for (int f = 0; f < QuickFx::NumEffects; ++f) e.quick.setOn (f, true);
        double sum = 0.0, mx = 0.0; int cnt = 0;
        run (e, voice, (int) (SR * 20.0), nullptr, [&] (int blk)
        {
            if (blk > 50) { const double ms = e.quickMic.lastBlockMs(); sum += ms; mx = jmax (mx, ms); ++cnt; }
        });
        const double blockMs = BS * 1000.0 / SR;
        out ("  per " + String (blockMs, 1) + " ms block: average " + String (sum / jmax (1, cnt), 3) + " ms (" + String (100.0 * sum / jmax (1, cnt) / blockMs, 2) + " % of one core), max " + String (mx, 3) + " ms");
        check (sum / jmax (1, cnt) < blockMs * 0.08, "light: well under 8 % of the block time on average");
    }

    out ("");
    out (fails == 0 ? "QUICK FX: ALL OK" : "QUICK FX: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}
