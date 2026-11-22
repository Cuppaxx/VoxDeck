// VX Comp, VX Gate, VX De-Ess, VX Limit
#include "VxUi.h"

using namespace juce;

namespace vx
{
namespace
{
String ratioText (float v) { return v >= 19.95f ? String (CharPointer_UTF8 ("\xe2\x88\x9e : 1")) : String (v, v < 10.0f ? 1 : 0) + " : 1"; }
String offHz (float v, float off, bool below) { return (below ? v <= off : v >= off) ? String ("Off") : P::hz (v); }

// soft-knee gain computer: returns the gain change in dB (<= 0)
inline float compGain (float level, float thr, float ratio, float knee)
{
    const float over = level - thr, slope = 1.0f / ratio - 1.0f;
    if (knee > 0.01f && std::abs (over) * 2.0f <= knee) { const float t = over + knee * 0.5f; return slope * t * t / (2.0f * knee); }
    return over > 0.0f ? slope * over : 0.0f;
}
}

//==============================================================================
// VX Comp
class VxComp : public Processor
{
public:
    static P::Layout layout()
    {
        P::Layout l;
        P::decibels (l, "threshold", "Threshold", -60.0f, 0.0f, -18.0f);
        P::number (l, "ratio", "Ratio", 1.0f, 20.0f, 3.0f, 4.0f, ratioText);
        P::number (l, "knee", "Knee", 0.0f, 24.0f, 6.0f, 1.0e9f, [] (float v) { return String (v, 1) + " dB"; }, "dB");
        P::millis (l, "attack", "Attack", 0.05f, 250.0f, 10.0f, 12.0f);
        P::millis (l, "release", "Release", 5.0f, 2000.0f, 120.0f, 160.0f);
        P::decibels (l, "makeup", "Makeup", -12.0f, 24.0f, 0.0f);
        P::percent (l, "mix", "Mix", 100.0f);
        P::number (l, "schpf", "Sidechain HPF", 20.0f, 1000.0f, 20.0f, 150.0f, [] (float v) { return offHz (v, 20.5f, true); }, "Hz");
        P::choice (l, "detect", "Detection", { "Peak", "RMS" }, 0);
        P::toggle (l, "automakeup", "Auto Makeup", false);
        return l;
    }
    VxComp() : Processor ("comp", "VX Comp", layout())
    {
        thr = raw ("threshold"); ratio = raw ("ratio"); knee = raw ("knee"); att = raw ("attack"); rel = raw ("release");
        makeup = raw ("makeup"); mix = raw ("mix"); hpf = raw ("schpf"); detect = raw ("detect"); autoMk = raw ("automakeup");
        presets = {
            { "Gentle leveler", { { "threshold", -20 }, { "ratio", 2.0f }, { "knee", 10 }, { "attack", 15 }, { "release", 250 }, { "automakeup", 1 } } },
            { "Podcast warmth", { { "threshold", -22 }, { "ratio", 3.0f }, { "knee", 8 }, { "attack", 8 }, { "release", 160 }, { "makeup", 4 }, { "schpf", 90 } } },
            { "Discord loudness", { { "threshold", -28 }, { "ratio", 5.0f }, { "knee", 6 }, { "attack", 3 }, { "release", 90 }, { "makeup", 9 }, { "schpf", 120 } } },
            { "Vocal glue", { { "threshold", -16 }, { "ratio", 2.5f }, { "knee", 4 }, { "attack", 25 }, { "release", 120 }, { "makeup", 2.5f } } },
            { "Parallel punch", { { "threshold", -32 }, { "ratio", 8.0f }, { "knee", 2 }, { "attack", 1 }, { "release", 60 }, { "makeup", 12 }, { "mix", 40 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;

    float makeupDb() const
    {
        float m = makeup->load();
        if (autoMk->load() > 0.5f) m += -compGain (-12.0f, thr->load(), ratio->load(), knee->load()) * 0.8f;   // keep roughly the same level at a typical -12 dB voice peak
        return m;
    }
    float curveAt (float in) const { return in + compGain (in, thr->load(), ratio->load(), knee->load()) + makeupDb(); }

    HistoryFifo history;
    HistoryFifo* historyFifo() override { return &history; }
    std::atomic<float> grNow { 0.0f }, inNow { -100.0f }, outNow { -100.0f };

private:
    std::atomic<float> *thr, *ratio, *knee, *att, *rel, *makeup, *mix, *hpf, *detect, *autoMk;
    Svf sc; SvfState scSt[2];
    float env = 0.0f, rms = 0.0f, lastHpf = -1.0f;
    Smooth mk, wet;
    HistoryWriter hw;

    void prepare() override
    {
        env = rms = 0.0f; lastHpf = -1.0f; scSt[0].reset(); scSt[1].reset();
        mk.setTime (20.0f, sampleRate); mk.reset (dbToGain (makeupDb()));
        wet.setTime (20.0f, sampleRate); wet.reset (mix->load() * 0.01f);
        hw.prepare (sampleRate);
    }
    void onReset() override { env = rms = 0.0f; scSt[0].reset(); scSt[1].reset(); }

    void process (float* const* ch, int numCh, int n) override
    {
        const float T = thr->load(), R = ratio->load(), K = knee->load();
        const float ac = msCoef (att->load(), sampleRate), rc = msCoef (rel->load(), sampleRate);
        const bool useRms = detect->load() > 0.5f;
        const float rmsC = msCoef (8.0f, sampleRate);
        const float hp = hpf->load();
        if (hp != lastHpf) { sc = Svf::make (FType::LowCut, sampleRate, hp, 0.707, 0.0); lastHpf = hp; }
        const bool useHp = hp > 20.5f;
        mk.target = dbToGain (makeupDb());
        wet.target = mix->load() * 0.01f;
        float grMax = 0.0f, inPk = 0.0f, outPk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            float s = 0.0f, xin = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                xin = std::max (xin, std::abs (x));
                s = std::max (s, std::abs (useHp ? scSt[c].run (sc, x) : x));
            }
            float det = s;
            if (useRms) { rms = s * s + (rms - s * s) * rmsC; det = std::sqrt (rms) * 1.4142f; }
            const float target = -compGain (gainToDb (det), T, R, K);   // reduction, >= 0
            env = target + (env - target) * (target > env ? ac : rc);
            const float g = dbToGain (-env) * mk.next();
            const float w = wet.next();
            float yo = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                const float y = w >= 0.9999f ? x * g : x * (1.0f - w) + x * g * w;
                ch[c][i] = y;
                yo = std::max (yo, std::abs (y));
            }
            grMax = std::max (grMax, env);
            inPk = std::max (inPk, xin); outPk = std::max (outPk, yo);
            hw.add (history, xin, yo, env, 0.0f);
        }
        grNow.store (grMax); inNow.store (gainToDb (inPk)); outNow.store (gainToDb (outPk));
    }
};

//==============================================================================
// VX Gate
class VxGate : public Processor
{
public:
    static P::Layout layout()
    {
        P::Layout l;
        P::decibels (l, "threshold", "Threshold", -80.0f, 0.0f, -45.0f);
        P::number (l, "range", "Range", 0.0f, 80.0f, 40.0f, 1.0e9f, [] (float v) { return v >= 79.5f ? String ("-inf dB") : "-" + String (v, 1) + " dB"; }, "dB");
        P::number (l, "ratio", "Ratio", 1.2f, 20.0f, 20.0f, 4.0f, ratioText);
        P::number (l, "hysteresis", "Hysteresis", 0.0f, 20.0f, 4.0f, 1.0e9f, [] (float v) { return String (v, 1) + " dB"; }, "dB");
        P::millis (l, "attack", "Attack", 0.05f, 50.0f, 0.8f, 4.0f);
        P::millis (l, "hold", "Hold", 0.0f, 500.0f, 60.0f, 80.0f);
        P::millis (l, "release", "Release", 5.0f, 2000.0f, 150.0f, 160.0f);
        P::number (l, "schpf", "Sidechain HPF", 20.0f, 2000.0f, 20.0f, 200.0f, [] (float v) { return offHz (v, 20.5f, true); }, "Hz");
        P::number (l, "sclpf", "Sidechain LPF", 1000.0f, 20000.0f, 20000.0f, 6000.0f, [] (float v) { return offHz (v, 19900.0f, false); }, "Hz");
        return l;
    }
    VxGate() : Processor ("gate", "VX Gate", layout())
    {
        thr = raw ("threshold"); range = raw ("range"); ratio = raw ("ratio"); hyst = raw ("hysteresis");
        att = raw ("attack"); hold = raw ("hold"); rel = raw ("release"); hpf = raw ("schpf"); lpf = raw ("sclpf");
        presets = {
            { "Quiet room", { { "threshold", -50 }, { "range", 30 }, { "hysteresis", 5 }, { "hold", 80 }, { "release", 200 } } },
            { "Keyboard killer", { { "threshold", -38 }, { "range", 60 }, { "hysteresis", 6 }, { "attack", 0.5f }, { "hold", 40 }, { "release", 90 }, { "schpf", 150 }, { "sclpf", 6000 } } },
            { "Fan / hum floor", { { "threshold", -46 }, { "range", 22 }, { "ratio", 3 }, { "hysteresis", 3 }, { "hold", 120 }, { "release", 300 }, { "schpf", 200 } } },
            { "Soft expander", { { "threshold", -42 }, { "range", 18 }, { "ratio", 2 }, { "hysteresis", 0 }, { "hold", 20 }, { "release", 250 } } },
            { "Tight streamer", { { "threshold", -34 }, { "range", 80 }, { "hysteresis", 8 }, { "attack", 0.3f }, { "hold", 30 }, { "release", 60 }, { "schpf", 120 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;
    float curveAt (float in) const
    {
        const float T = thr->load(), R = ratio->load(), rg = range->load();
        if (in >= T) return in;
        const float red = R >= 19.95f ? rg : jmin (rg, (T - in) * (R - 1.0f));
        return in - red;
    }

    HistoryFifo history;
    HistoryFifo* historyFifo() override { return &history; }
    std::atomic<float> grNow { 0.0f }, inNow { -100.0f };
    std::atomic<bool> isOpen { false };

private:
    std::atomic<float> *thr, *range, *ratio, *hyst, *att, *hold, *rel, *hpf, *lpf;
    Svf hp, lp; SvfState hpSt, lpSt; float lastHp = -1, lastLp = -1;
    float det = 0.0f, gdb = 0.0f; int holdCnt = 0; bool open = false;
    HistoryWriter hw;

    void prepare() override { det = 0.0f; gdb = -range->load(); open = false; holdCnt = 0; lastHp = lastLp = -1; hpSt.reset(); lpSt.reset(); hw.prepare (sampleRate); }
    void onReset() override { det = 0.0f; hpSt.reset(); lpSt.reset(); }

    void process (float* const* ch, int numCh, int n) override
    {
        const float T = thr->load(), rg = range->load(), R = ratio->load(), H = hyst->load();
        const bool gate = R >= 19.95f;
        const float ac = msCoef (att->load(), sampleRate), rc = msCoef (rel->load(), sampleRate);
        const float detRel = msCoef (12.0f, sampleRate);
        const int holdN = (int) (hold->load() * 0.001 * sampleRate);
        if (hpf->load() != lastHp) { lastHp = hpf->load(); hp = Svf::make (FType::LowCut, sampleRate, lastHp, 0.707, 0.0); }
        if (lpf->load() != lastLp) { lastLp = lpf->load(); lp = Svf::make (FType::HighCut, sampleRate, lastLp, 0.707, 0.0); }
        const bool useHp = lastHp > 20.5f, useLp = lastLp < 19900.0f;
        float grMax = 0.0f, inPk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            float m = 0.0f, pk = 0.0f;
            for (int c = 0; c < numCh; ++c) { m += ch[c][i]; pk = std::max (pk, std::abs (ch[c][i])); }
            m /= (float) numCh;
            if (useHp) m = hpSt.run (hp, m);
            if (useLp) m = lpSt.run (lp, m);
            const float a = std::abs (m);
            det = a > det ? a : a + (det - a) * detRel;
            const float L = gainToDb (det);
            if (L > T) { open = true; holdCnt = holdN; }
            else if (open)
            {
                if (holdCnt > 0) --holdCnt;
                else if (L < T - H) open = false;
            }
            float target = 0.0f;
            if (! open) target = gate ? -rg : -jmin (rg, jmax (0.0f, (T - L) * (R - 1.0f)));
            gdb = target + (gdb - target) * (target > gdb ? ac : rc);
            const float g = rg <= 0.0f ? 1.0f : dbToGain (gdb);
            float yo = 0.0f;
            for (int c = 0; c < numCh; ++c) { ch[c][i] *= g; yo = std::max (yo, std::abs (ch[c][i])); }
            grMax = std::max (grMax, -gdb);
            inPk = std::max (inPk, pk);
            hw.add (history, pk, yo, -gdb, open ? 1.0f : 0.0f);
        }
        grNow.store (grMax); inNow.store (gainToDb (inPk)); isOpen.store (open);
    }
};

//==============================================================================
// VX De-Ess
class VxDeEss : public Processor
{
public:
    static P::Layout layout()
    {
        P::Layout l;
        P::freq (l, "freq", "Frequency", 6500.0f, 2000.0f, 16000.0f);
        P::decibels (l, "threshold", "Threshold", -60.0f, 0.0f, -32.0f);
        P::number (l, "range", "Range", 0.0f, 24.0f, 8.0f, 1.0e9f, [] (float v) { return "-" + String (v, 1) + " dB"; }, "dB");
        P::choice (l, "mode", "Mode", { "Split band", "Wideband" }, 0);
        P::toggle (l, "listen", "Listen", false);
        P::millis (l, "release", "Release", 10.0f, 300.0f, 60.0f, 60.0f);
        return l;
    }
    VxDeEss() : Processor ("deess", "VX De-Ess", layout())
    {
        freq = raw ("freq"); thr = raw ("threshold"); range = raw ("range"); mode = raw ("mode"); listen = raw ("listen"); rel = raw ("release");
        presets = {
            { "Gentle", { { "freq", 6500 }, { "threshold", -30 }, { "range", 5 } } },
            { "De-harsh", { { "freq", 5200 }, { "threshold", -36 }, { "range", 9 }, { "release", 80 } } },
            { "Bright mic tamer", { { "freq", 7800 }, { "threshold", -38 }, { "range", 12 }, { "release", 50 } } },
            { "Lisp-safe wideband", { { "freq", 6000 }, { "threshold", -30 }, { "range", 6 }, { "mode", 1 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;

    HistoryFifo history;
    HistoryFifo* historyFifo() override { return &history; }
    ScopeTap<8192> tap;
    std::atomic<float> grNow { 0.0f };

private:
    std::atomic<float> *freq, *thr, *range, *mode, *listen, *rel;
    Svf hp, lp; SvfState scSt[2], pathSt[2][2]; float lastF = -1.0f;
    float det = 0.0f, gdb = 0.0f;
    HistoryWriter hw;
    Smooth listenAmt;

    void prepare() override
    {
        det = gdb = 0.0f; lastF = -1.0f;
        for (auto& s : scSt) s.reset();
        for (auto& c : pathSt) for (auto& s : c) s.reset();
        hw.prepare (sampleRate);
        listenAmt.setTime (10.0f, sampleRate); listenAmt.reset (listen->load());
    }
    void onReset() override { for (auto& s : scSt) s.reset(); for (auto& c : pathSt) for (auto& s : c) s.reset(); det = 0.0f; }

    void process (float* const* ch, int numCh, int n) override
    {
        tap.push (ch[0], numCh > 1 ? ch[1] : nullptr, n);
        if (freq->load() != lastF)
        {
            lastF = freq->load();
            hp = Svf::make (FType::LowCut, sampleRate, lastF, 0.6, 0.0);         // detection band
            lp = Svf::make (FType::HighCut, sampleRate, lastF * 0.85, 0.5, 0.0);  // audio split: low + (x - low) sums back to x exactly
        }
        const float T = thr->load(), rg = range->load();
        const bool wide = mode->load() > 0.5f;
        const float ac = msCoef (0.4f, sampleRate), rc = msCoef (rel->load(), sampleRate);
        listenAmt.target = listen->load() > 0.5f ? 1.0f : 0.0f;
        float grMax = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            float s = 0.0f, pk = 0.0f;
            float high[2] {};
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                pk = std::max (pk, std::abs (x));
                const float h = scSt[c].run (hp, x);
                high[c] = h;
                s = std::max (s, std::abs (h));
            }
            det = s > det ? s + (det - s) * ac : s + (det - s) * rc;
            const float L = gainToDb (det);
            const float target = jmin (rg, jmax (0.0f, (L - T) * 0.75f));   // ~4:1 above the threshold, at most `range`
            gdb = target + (gdb - target) * (target > gdb ? ac : rc);
            const float g = dbToGain (-gdb);
            const float la = listenAmt.next();
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                // split band: y = low + g * (x - low), so only the part above `freq` is turned down (and g = 1 is exact)
                const float low = pathSt[c][0].run (lp, x);
                float y = wide ? x * g : x * g + (1.0f - g) * low;
                if (la > 0.0001f) y = y * (1.0f - la) + high[c] * la;
                ch[c][i] = y;
            }
            grMax = std::max (grMax, gdb);
            hw.add (history, det, pk, gdb, gdb > 0.3f ? 1.0f : 0.0f);
        }
        grNow.store (grMax);
    }
};

//==============================================================================
// VX Limit
class VxLimit : public Processor
{
public:
    static P::Layout layout()
    {
        P::Layout l;
        P::decibels (l, "gain", "Gain", 0.0f, 24.0f, 0.0f);
        P::decibels (l, "ceiling", "Ceiling", -12.0f, 0.0f, -1.0f);
        P::millis (l, "release", "Release", 1.0f, 1000.0f, 80.0f, 80.0f);
        P::millis (l, "lookahead", "Lookahead", 0.0f, 5.0f, 0.0f, 1.5f);
        P::toggle (l, "truepeak", "True Peak", false);
        return l;
    }
    VxLimit() : Processor ("limit", "VX Limit", layout())
    {
        gain = raw ("gain"); ceil = raw ("ceiling"); rel = raw ("release"); look = raw ("lookahead"); tp = raw ("truepeak");
        presets = {
            { "Safety net", { { "gain", 0 }, { "ceiling", -1 }, { "release", 80 } } },
            { "Discord loudness", { { "gain", 8 }, { "ceiling", -1.5f }, { "release", 60 }, { "lookahead", 1.5f } } },
            { "Transparent master", { { "gain", 3 }, { "ceiling", -0.3f }, { "release", 150 }, { "lookahead", 3 }, { "truepeak", 1 } } },
            { "Zero latency loud", { { "gain", 6 }, { "ceiling", -1 }, { "release", 40 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;

    HistoryFifo history;
    HistoryFifo* historyFifo() override { return &history; }
    std::atomic<float> grNow { 0.0f }, outNow { -100.0f }, inNow { -100.0f };
    float latencyMs() const { return (float) (getLatencySamples() * 1000.0 / sampleRate); }

private:
    std::atomic<float> *gain, *ceil, *rel, *look, *tp;
    static constexpr int maxLook = 2048;   // > 5 ms at 192 kHz + true-peak delay
    std::array<float, maxLook> dl[2] {}, ring {}, box {};
    std::array<long long, maxLook> dqIdx {};
    std::array<float, maxLook> dqVal {};
    int dqHead = 0, dqTail = 0;   // monotonic deque for the window minimum
    int wpos = 0, curLook = -1, curL = 0;
    double boxSum = 0.0;
    float env = 1.0f;
    float hist[2][16] {};         // last 16 input samples per channel (true peak)
    Smooth inGain;
    HistoryWriter hw;
    long long t = 0;

    void prepare() override { curLook = -1; inGain.setTime (20.0f, sampleRate); inGain.reset (dbToGain (gain->load())); hw.prepare (sampleRate); clearState(); }
    void onReset() override { clearState(); }
    void clearState()
    {
        for (auto& d : dl) d.fill (0.0f);
        box.fill (1.0f); boxSum = (double) (curL + 1); dqHead = dqTail = 0; env = 1.0f; wpos = 0; t = 0;
        std::memset (hist, 0, sizeof (hist));
    }

    // 4x true-peak interpolation (BS.1770 style): Kaiser-windowed sinc, 16 taps per phase, for the points 1/4, 1/2, 3/4
    // of the way to the next sample. Unity gain at DC.
    static const std::array<std::array<float, 16>, 3>& tpKernel()
    {
        static const auto k = []
        {
            std::array<std::array<float, 16>, 3> t {};
            auto i0 = [] (double x) { double s = 1.0, term = 1.0; for (int k = 1; k < 30; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); s += term; } return s; };
            const double beta = 7.0, R = 8.5;
            for (int p = 0; p < 3; ++p)
            {
                const double phi = 0.25 * (p + 1);
                double sum = 0.0;
                for (int d = -7; d <= 8; ++d)
                {
                    const double x = phi - d;
                    const double sinc = std::abs (x) < 1e-9 ? 1.0 : std::sin (MathConstants<double>::pi * x) / (MathConstants<double>::pi * x);
                    const double w = i0 (beta * std::sqrt (jmax (0.0, 1.0 - (x / R) * (x / R)))) / i0 (beta);
                    t[(size_t) p][(size_t) (d + 7)] = (float) (sinc * w);
                    sum += sinc * w;
                }
                for (auto& v : t[(size_t) p]) v = (float) (v / sum);
            }
            return t;
        }();
        return k;
    }

    void process (float* const* ch, int numCh, int n) override
    {
        const bool truePeak = tp->load() > 0.5f;
        const int L = jlimit (0, maxLook - 8, (int) std::round (look->load() * 0.001 * sampleRate));
        const int extra = truePeak ? 8 : 0;   // the interpolator looks 8 samples ahead
        const int delay = L + extra;
        if (delay * 4 + extra != curLook)
        {
            curLook = delay * 4 + extra;
            curL = L;
            setLatencySamples (delay);
            clearState();
        }
        const float C = dbToGain (ceil->load());
        const float rc = msCoef (rel->load(), sampleRate);
        inGain.target = dbToGain (gain->load());
        const int W = L + 1;
        float grMax = 0.0f, inPk = 0.0f, outPk = 0.0f;
        for (int i = 0; i < n; ++i, ++t)
        {
            const float gIn = inGain.next();
            float pk = 0.0f, raw0 = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i] * gIn;
                raw0 = std::max (raw0, std::abs (ch[c][i]));
                auto& h = hist[c];
                std::memmove (h, h + 1, 15 * sizeof (float));
                h[15] = x;
                dl[c][(size_t) wpos] = x;
                if (truePeak)
                {
                    // the sample 8 back, and the true peaks between it and the next one (4x oversampled)
                    float p = std::abs (h[7]);
                    for (const auto& k : tpKernel())
                    {
                        float v = 0.0f;
                        for (int j = 0; j < 16; ++j) v += h[j] * k[(size_t) j];
                        p = std::max (p, std::abs (v));
                    }
                    pk = std::max (pk, p);
                }
                else pk = std::max (pk, std::abs (x));
            }
            if (numCh == 1) dl[1][(size_t) wpos] = dl[0][(size_t) wpos];
            const float req = pk > C ? C / pk : 1.0f;
            // window minimum of `req` over the last W samples (monotonic deque)
            while (dqTail != dqHead && dqVal[(size_t) ((dqTail - 1 + maxLook) % maxLook)] >= req) dqTail = (dqTail - 1 + maxLook) % maxLook;
            dqVal[(size_t) dqTail] = req; dqIdx[(size_t) dqTail] = t; dqTail = (dqTail + 1) % maxLook;
            while (dqHead != dqTail && t - dqIdx[(size_t) dqHead] >= W) dqHead = (dqHead + 1) % maxLook;
            const float held = dqVal[(size_t) dqHead];
            env = held < env ? held : held + (env - held) * rc;
            float g = env;
            if (L > 0)
            {
                // moving average over W: the gain ramps down before the peak arrives
                const int bi = (int) (t % W);
                boxSum += env - box[(size_t) bi];
                box[(size_t) bi] = env;
                g = (float) (boxSum / W);
                if ((t & 4095) == 0) { double s = 0; for (int k = 0; k < W; ++k) s += box[(size_t) k]; boxSum = s; }
            }
            const int rpos = (wpos - delay + maxLook) % maxLook;
            float yo = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                float y = dl[c][(size_t) rpos] * g;
                y = jlimit (-C, C, y);   // final safety (inter-sample estimate gaps, float rounding)
                ch[c][i] = y;
                yo = std::max (yo, std::abs (y));
            }
            wpos = (wpos + 1) % maxLook;
            const float grDb = -gainToDb (g);
            grMax = std::max (grMax, grDb);
            inPk = std::max (inPk, raw0 * gIn); outPk = std::max (outPk, yo);
            hw.add (history, raw0 * gIn, yo, grDb, 0.0f);
        }
        grNow.store (grMax); inNow.store (gainToDb (inPk)); outNow.store (gainToDb (outPk));
    }
};

//==============================================================================
// Editors

class VxCompEditor : public ui::Editor
{
public:
    VxCompEditor (VxComp& p) : Editor (p, 900, 520), comp (p),
        thr (p.apvts, "threshold", "Threshold", Theme::accent2), ratio (p.apvts, "ratio", "Ratio"), knee (p.apvts, "knee", "Knee"),
        att (p.apvts, "attack", "Attack"), rel (p.apvts, "release", "Release"), makeup (p.apvts, "makeup", "Makeup"),
        mix (p.apvts, "mix", "Mix"), hpf (p.apvts, "schpf", "SC Low Cut"), detect (p.apvts, "detect"), autoMk (p.apvts, "automakeup", "AUTO MAKEUP")
    {
        hist.threshold = p.apvts.getParameter ("threshold");
        hist.caption = "INPUT / OUTPUT / GAIN REDUCTION";
        addAndMakeVisible (hist); addAndMakeVisible (curve); addAndMakeVisible (gr); addAndMakeVisible (detect); addAndMakeVisible (autoMk);
        curve.curve = [&p] (float d) { return p.curveAt (d); };
        curve.caption = "TRANSFER";
        gr.caption = "GR"; gr.range = 24.0f; gr.mode = ui::Meter::GainReduction;
        for (auto* k : { &thr, &ratio, &knee, &att, &rel, &makeup, &mix, &hpf }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        hist.scale = curve.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        gr.setBounds (r.removeFromRight (roundToInt (26.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        auto side = r.removeFromRight (r.getHeight());
        r.removeFromRight (roundToInt (8.0f * s));
        hist.setBounds (r);
        auto keys = side.removeFromBottom (roundToInt (26.0f * s));
        side.removeFromBottom (roundToInt (6.0f * s));
        curve.setBounds (side);
        detect.setBounds (keys.removeFromLeft (keys.getWidth() / 2 - 3));
        keys.removeFromLeft (6);
        autoMk.setBounds (keys);
        knobPanel = knobs;
        ui::layoutRow (knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s)), { &thr, &ratio, &knee, &att, &rel, &makeup, &mix, &hpf }, roundToInt (4.0f * s));
    }
    void paintBody (Graphics& g) override { section (g, knobPanel, "COMPRESSOR"); }
    void tick() override
    {
        hist.feed (comp.history);
        gr.set (comp.grNow.exchange (0.0f));
        curve.levelIn = comp.inNow.exchange (-100.0f);
        curve.repaint();
    }
private:
    VxComp& comp;
    ui::HistoryView hist; ui::TransferView curve; ui::Meter gr;
    ui::Knob thr, ratio, knee, att, rel, makeup, mix, hpf;
    ui::Segments detect; ui::Key autoMk;
    Rectangle<int> knobPanel;
};

class VxGateEditor : public ui::Editor
{
public:
    VxGateEditor (VxGate& p) : Editor (p, 900, 520), gate (p),
        thr (p.apvts, "threshold", "Threshold", Theme::accent2), range (p.apvts, "range", "Range"), ratio (p.apvts, "ratio", "Ratio"),
        hyst (p.apvts, "hysteresis", "Hysteresis"), att (p.apvts, "attack", "Attack"), hold (p.apvts, "hold", "Hold"),
        rel (p.apvts, "release", "Release"), hpf (p.apvts, "schpf", "SC Low Cut"), lpf (p.apvts, "sclpf", "SC High Cut")
    {
        hist.threshold = p.apvts.getParameter ("threshold");
        hist.threshold2Offset = 0.0f;
        hist.dbLo = -80.0f; hist.grRange = 80.0f; hist.showOut = true;
        hist.flagName = "CLOSED"; hist.flagWhenZero = true; hist.flagColour = Theme::danger;
        hist.caption = "LEVEL / GATE";
        curve.lo = -80.0f;
        curve.curve = [&p] (float d) { return p.curveAt (d); };
        curve.caption = "TRANSFER";
        gr.caption = "GR"; gr.range = 60.0f; gr.mode = ui::Meter::GainReduction;
        addAndMakeVisible (hist); addAndMakeVisible (curve); addAndMakeVisible (gr);
        for (auto* k : { &thr, &range, &ratio, &hyst, &att, &hold, &rel, &hpf, &lpf }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        hist.scale = curve.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        gr.setBounds (r.removeFromRight (roundToInt (26.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        auto side = r.removeFromRight (r.getHeight());
        r.removeFromRight (roundToInt (8.0f * s));
        hist.setBounds (r);
        stateArea = side.removeFromBottom (roundToInt (30.0f * s));
        side.removeFromBottom (roundToInt (6.0f * s));
        curve.setBounds (side);
        knobPanel = knobs;
        ui::layoutRow (knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s)), { &thr, &range, &ratio, &hyst, &att, &hold, &rel, &hpf, &lpf }, roundToInt (2.0f * s));
    }
    void paintBody (Graphics& g) override
    {
        section (g, knobPanel, "GATE / EXPANDER");
        const bool open = gate.isOpen.load();
        auto r = stateArea.toFloat();
        Style::well (g, r, 4.0f);
        auto in = r.reduced (8.0f * sc(), 4.0f * sc());
        Style::led (g, in.removeFromLeft (in.getHeight()).reduced (3.0f * sc()), open ? Theme::good : Theme::danger, 1.0f);
        g.setFont (Style::display (13.0f * sc()));
        g.setColour (open ? Theme::good : Theme::danger.brighter (0.2f));
        g.drawText (open ? "OPEN" : "CLOSED", in.withTrimmedLeft (8.0f * sc()), Justification::centredLeft);
        hist.threshold2Offset = gate.value ("hysteresis");
    }
    void tick() override
    {
        hist.feed (gate.history);
        gr.set (gate.grNow.exchange (0.0f));
        curve.levelIn = gate.inNow.exchange (-100.0f);
        curve.repaint();
        repaint (stateArea);
    }
private:
    VxGate& gate;
    ui::HistoryView hist; ui::TransferView curve; ui::Meter gr;
    ui::Knob thr, range, ratio, hyst, att, hold, rel, hpf, lpf;
    Rectangle<int> knobPanel, stateArea;
};

// spectrum strip with the de-esser's band shaded and a draggable frequency marker
class DeEssBand : public Component
{
public:
    DeEssBand (VxDeEss& p) : de (p), spec (p.sampleRate) { spec.fall = 0.85f; }
    void update() { spec.update (de.tap); repaint(); }
    ui::FreqAxis axis() const { ui::FreqAxis a; a.r = getLocalBounds().toFloat().reduced (3.0f); a.lo = 200.0f; return a; }
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto ax = axis();
        for (float f : { 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
        {
            g.setColour (ui::gridColour (1.2f)); g.drawVerticalLine (roundToInt (ax.x (f)), ax.r.getY(), ax.r.getBottom());
            ui::gridLabel (g, f >= 1000 ? String ((int) (f / 1000)) + "k" : String ((int) f), { ax.x (f) + 3.0f, ax.r.getBottom() - 12.0f * scale, 30.0f, 10.0f * scale }, Justification::centredLeft, 9.0f * scale);
        }
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (ax.r.toNearestInt());
        const float fx = ax.x (de.value ("freq"));
        const float gr = de.grNow.load();
        g.setColour (Theme::accent2.withAlpha (0.08f + jmin (0.25f, gr * 0.03f)));
        g.fillRect (Rectangle<float> (fx, ax.r.getY(), ax.r.getRight() - fx, ax.r.getHeight()));
        auto p = spec.path (ax, -90.0f, 0.0f, true);
        g.setColour (Theme::accent.withAlpha (0.25f)); g.fillPath (p);
        g.setColour (Theme::accent.withAlpha (0.6f)); g.strokePath (spec.path (ax, -90.0f, 0.0f, false), PathStrokeType (1.0f));
        g.setColour (Theme::accent2);
        g.fillRect (fx - 1.0f, ax.r.getY(), 2.0f, ax.r.getHeight());
        auto knob = Rectangle<float> (12.0f * scale, 12.0f * scale).withCentre ({ fx, ax.r.getY() + 10.0f * scale });
        Style::led (g, knob, Theme::accent2, 1.0f);
        ui::gridLabel (g, "DETECTION BAND  " + P::hz (de.value ("freq")), { fx + 10.0f * scale, ax.r.getY() + 3.0f, 200.0f, 12.0f * scale }, Justification::centredLeft, 10.0f * scale);
        ui::glassGlare (g, full);
    }
    void mouseDown (const MouseEvent& e) override { if (auto* p = de.apvts.getParameter ("freq")) { p->beginChangeGesture(); mouseDrag (e); } }
    void mouseDrag (const MouseEvent& e) override
    {
        if (auto* p = de.apvts.getParameter ("freq")) p->setValueNotifyingHost (p->convertTo0to1 (jlimit (2000.0f, 16000.0f, axis().f (e.position.x))));
        repaint();
    }
    void mouseUp (const MouseEvent&) override { if (auto* p = de.apvts.getParameter ("freq")) p->endChangeGesture(); }
    float scale = 1.0f;
private:
    VxDeEss& de;
    ui::Spectrum spec;
};

class VxDeEssEditor : public ui::Editor
{
public:
    VxDeEssEditor (VxDeEss& p) : Editor (p, 820, 520), de (p), band (p),
        freq (p.apvts, "freq", "Frequency"), thr (p.apvts, "threshold", "Threshold", Theme::accent2), range (p.apvts, "range", "Range"),
        rel (p.apvts, "release", "Release"), mode (p.apvts, "mode", { "SPLIT", "WIDE" }), listen (p.apvts, "listen", "LISTEN", Theme::accent2)
    {
        hist.threshold = p.apvts.getParameter ("threshold");
        hist.showOut = false; hist.grRange = 24.0f;
        hist.caption = "SIBILANCE LEVEL / REDUCTION";
        hist.flagName = "DE-ESSING"; hist.flagColour = Theme::accent2;
        gr.caption = "GR"; gr.range = 24.0f; gr.mode = ui::Meter::GainReduction;
        listen.setTooltip ("Listen: hear only the band that's being detected (find the harsh 'S' frequency)");
        addAndMakeVisible (band); addAndMakeVisible (hist); addAndMakeVisible (gr); addAndMakeVisible (mode); addAndMakeVisible (listen);
        for (auto* k : { &freq, &thr, &range, &rel }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        hist.scale = band.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        gr.setBounds (r.removeFromRight (roundToInt (26.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        band.setBounds (r.removeFromTop (r.getHeight() * 2 / 5));
        r.removeFromTop (roundToInt (8.0f * s));
        hist.setBounds (r);
        knobPanel = knobs;
        auto k = knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s));
        auto keys = k.removeFromRight (roundToInt (170.0f * s));
        const int kh = roundToInt (26.0f * s);
        mode.setBounds (keys.removeFromTop (keys.getHeight() / 2).withSizeKeepingCentre (keys.getWidth(), kh));
        listen.setBounds (keys.withSizeKeepingCentre (keys.getWidth(), kh));
        ui::layoutRow (k, { &freq, &thr, &range, &rel }, roundToInt (4.0f * s));
    }
    void paintBody (Graphics& g) override { section (g, knobPanel, "DE-ESSER"); }
    void tick() override { band.update(); hist.feed (de.history); gr.set (de.grNow.exchange (0.0f)); }
private:
    VxDeEss& de;
    DeEssBand band;
    ui::HistoryView hist; ui::Meter gr;
    ui::Knob freq, thr, range, rel;
    ui::Segments mode; ui::Key listen;
    Rectangle<int> knobPanel;
};

class VxLimitEditor : public ui::Editor
{
public:
    VxLimitEditor (VxLimit& p) : Editor (p, 860, 500), lim (p),
        gain (p.apvts, "gain", "Gain"), ceil (p.apvts, "ceiling", "Ceiling", Theme::accent2), rel (p.apvts, "release", "Release"),
        look (p.apvts, "lookahead", "Lookahead"), tp (p.apvts, "truepeak", "TRUE PEAK", Theme::accent2)
    {
        hist.threshold = p.apvts.getParameter ("ceiling");
        hist.thresholdName = "CEILING";
        hist.dbLo = -36.0f; hist.dbHi = 3.0f; hist.grRange = 12.0f;
        hist.caption = "LEVEL / LIMITING";
        tp.setTooltip ("True peak: also catches peaks between samples, 4x oversampled (adds 8 samples of latency)");
        gr.caption = "GR"; gr.range = 18.0f; gr.mode = ui::Meter::GainReduction;
        out.caption = "OUT"; out.range = 36.0f;
        addAndMakeVisible (hist); addAndMakeVisible (gr); addAndMakeVisible (out); addAndMakeVisible (tp);
        for (auto* k : { &gain, &ceil, &rel, &look }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        hist.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        out.setBounds (r.removeFromRight (roundToInt (26.0f * s)));
        r.removeFromRight (roundToInt (6.0f * s));
        gr.setBounds (r.removeFromRight (roundToInt (26.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        hist.setBounds (r);
        knobPanel = knobs;
        auto k = knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s));
        auto side = k.removeFromRight (roundToInt (190.0f * s));
        const int kh = roundToInt (26.0f * s);
        tp.setBounds (side.removeFromTop (side.getHeight() / 2).withSizeKeepingCentre (side.getWidth() - roundToInt (20.0f * s), kh));
        latArea = side.withSizeKeepingCentre (side.getWidth() - roundToInt (20.0f * s), roundToInt (22.0f * s));
        ui::layoutRow (k, { &gain, &ceil, &rel, &look }, roundToInt (4.0f * s));
    }
    void paintBody (Graphics& g) override
    {
        section (g, knobPanel, "LIMITER");
        const float ms = lim.latencyMs();
        ui::readout (g, latArea.toFloat(), "LATENCY  " + (ms <= 0.0f ? String ("0 ms") : String (ms, 2) + " ms"), ms > 0.0f ? Theme::accent2 : Theme::good, 11.0f * sc());
    }
    void tick() override
    {
        hist.feed (lim.history);
        gr.set (lim.grNow.exchange (0.0f));
        out.set (lim.outNow.exchange (-100.0f));
        repaint (latArea);
    }
private:
    VxLimit& lim;
    ui::HistoryView hist; ui::Meter gr, out;
    ui::Knob gain, ceil, rel, look; ui::Key tp;
    Rectangle<int> knobPanel, latArea;
};

AudioProcessorEditor* VxComp::createEditor() { return new VxCompEditor (*this); }
AudioProcessorEditor* VxGate::createEditor() { return new VxGateEditor (*this); }
AudioProcessorEditor* VxDeEss::createEditor() { return new VxDeEssEditor (*this); }
AudioProcessorEditor* VxLimit::createEditor() { return new VxLimitEditor (*this); }
std::unique_ptr<Processor> makeComp() { return std::make_unique<VxComp>(); }
std::unique_ptr<Processor> makeGate() { return std::make_unique<VxGate>(); }
std::unique_ptr<Processor> makeDeEss() { return std::make_unique<VxDeEss>(); }
std::unique_ptr<Processor> makeLimit() { return std::make_unique<VxLimit>(); }
}
