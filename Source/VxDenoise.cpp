// VX Denoise: real-time noise suppression with RNNoise (Xiph, BSD-3-Clause, libs/rnnoise).
//
// RNNoise works on 480-sample frames at 48 kHz. Input is collected into frames (resampled to 48 kHz first if the
// session runs at another rate), each frame is denoised, and the result is played back a fixed time later. The dry
// signal is delayed by exactly the same amount inside the 48 kHz domain, so AMOUNT blends without comb filtering and
// AMOUNT 0 is a bit-exact (delayed) pass-through at 48 kHz.
#include "VxUi.h"
#include <rnnoise.h>

using namespace juce;

namespace vx
{
namespace
{
constexpr int frame = 480;
// RNNoise 0.2's own delay inside rnnoise_process_frame: the analysis window overlaps the previous frame, and the gains
// are applied one frame late (its look-ahead), so a frame comes back two frames later. With the 480-sample framing
// that makes 1440 samples = 30 ms in total at 48 kHz. The self-test cross-correlates input and output to check it.
constexpr int rnnDelay = 2 * frame;

inline float hermite (float y0, float y1, float y2, float y3, float x)
{
    const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * x + c2) * x + c1) * x + y1;
}

// Streaming cubic resampler: push input samples, it emits output samples at the other rate (2 samples of delay).
struct Resampler
{
    double step = 1.0;   // input samples per output sample
    float x[4] {};
    long long n = -1;
    double next = 0.0;
    void setup (double inRate, double outRate) { step = inRate / outRate; reset(); }
    void reset() { std::fill (std::begin (x), std::end (x), 0.0f); n = -1; next = 0.0; }
    template <typename Emit> void push (float v, Emit&& emit)
    {
        x[0] = x[1]; x[1] = x[2]; x[2] = x[3]; x[3] = v; ++n;
        while (next < (double) (n - 1))
        {
            emit (hermite (x[0], x[1], x[2], x[3], (float) (next - (double) (n - 2))));
            next += step;
        }
    }
};

String pct (float v) { return String (roundToInt (v)) + " %"; }
}

class VxDenoise : public Processor
{
public:
    static P::Layout layout()
    {
        P::Layout l;
        P::percent (l, "amount", "Amount", 100.0f);
        P::toggle (l, "vadgate", "Voice Gate", false);
        P::number (l, "vadthr", "Voice Threshold", 0.0f, 100.0f, 50.0f, 1.0e9f, pct, "%");
        P::number (l, "breaths", "Keep Breaths", 0.0f, 100.0f, 25.0f, 1.0e9f, pct, "%");
        P::decibels (l, "output", "Output", -12.0f, 12.0f, 0.0f);
        return l;
    }

    VxDenoise() : Processor ("denoise", "VX Denoise", layout())
    {
        amount = raw ("amount"); gate = raw ("vadgate"); thr = raw ("vadthr"); soft = raw ("breaths"); out = raw ("output");
        for (auto& s : st) s = rnnoise_create (nullptr);
        presets = {
            { "Light", { { "amount", 70 }, { "vadgate", 0 }, { "breaths", 50 } } },
            { "Gaming keyboard", { { "amount", 100 }, { "vadgate", 1 }, { "vadthr", 70 }, { "breaths", 15 } } },
            { "Fan noise", { { "amount", 100 }, { "vadgate", 0 }, { "breaths", 25 } } },
            { "Streamer clean", { { "amount", 100 }, { "vadgate", 1 }, { "vadthr", 50 }, { "breaths", 35 } } },
        };
    }
    ~VxDenoise() override { for (auto* s : st) if (s != nullptr) rnnoise_destroy (s); }

    AudioProcessorEditor* createEditor() override;
    float latencyMs() const { return (float) (getLatencySamples() * 1000.0 / sampleRate); }
    String debugInfo() const override { return "voice " + String (vadNow.load(), 2) + ", reduction " + String (reductionDb.load(), 1) + " dB"; }

    HistoryFifo* historyFifo() override { return &history; }
    HistoryFifo history;                 // in = before (dB), out = after (dB), gr = removed (dB), flag = voice
    std::atomic<float> vadNow { 0.0f }, reductionDb { 0.0f }, inPeak { 0.0f }, outPeak { 0.0f };

private:
    std::atomic<float> *amount, *gate, *thr, *soft, *out;
    DenoiseState* st[2] { nullptr, nullptr };
    bool direct = true;                  // the session runs at 48 kHz: no resampling
    Resampler inRs[2], outRs[2];
    Svf aa; SvfState aaIn[2][2], aaOut[2][2]; bool aaOnIn = false, aaOnOut = false;
    // 48 kHz domain
    float inF[2][frame] {}; int inCount = 0;
    static constexpr int ringSize = 8192, ringMask = ringSize - 1;
    std::array<float, ringSize> dryRing[2] {}, outRing[2] {};
    long long dryW = 0, outW = 0;        // absolute write positions (48 kHz samples)
    double outR = 0.0;                   // absolute read position (48 kHz samples)
    double outStep = 1.0;
    int prefill = frame;
    // state
    float amt = 1.0f, gateGain = 1.0f, vadS = 0.0f, redS = 0.0f;
    Smooth outS;

    void prepare() override
    {
        direct = std::abs (sampleRate - 48000.0) < 0.5;
        for (int c = 0; c < 2; ++c)
        {
            inRs[c].setup (sampleRate, 48000.0);
            outRs[c].setup (48000.0, sampleRate);
        }
        outStep = 48000.0 / sampleRate;
        // anti-aliasing: before going down to 48 k, or before coming down from 48 k to the session rate
        aaOnIn = sampleRate > 48000.5;
        aaOnOut = sampleRate < 47999.5;
        aa = Svf::make (FType::HighCut, aaOnIn ? sampleRate : 48000.0, 0.45 * jmin (sampleRate, 48000.0), 0.707, 0.0);
        prefill = direct ? frame : frame + 8;
        outS.setTime (20.0f, sampleRate); outS.reset (dbToGain (out->load()));
        amt = amount->load() * 0.01f;
        gateGain = 1.0f;
        clearBuffers();
        // reported latency, in session samples: frame buffering + RNNoise's own delay (+ resampler slack)
        // (a 48 k sample m stands for input time m * sr / 48000, so the resamplers add no offset of their own; the
        // anti-alias low-pass adds about one sample)
        const double lat48 = prefill + rnnDelay;
        setLatencySamples (direct ? (int) lat48 : roundToInt (lat48 * sampleRate / 48000.0) + 1);
    }

    void clearBuffers()
    {
        for (auto& r : dryRing) r.fill (0.0f);
        for (auto& r : outRing) r.fill (0.0f);
        std::memset (inF, 0, sizeof (inF));
        inCount = 0;
        dryW = 0;
        outW = prefill;   // prefilled with silence: the read side never catches up with the write side
        outR = 0.0;
        for (auto& r : inRs) r.reset();
        for (auto& r : outRs) r.reset();
        for (auto& a : aaIn) for (auto& s : a) s.reset();
        for (auto& a : aaOut) for (auto& s : a) s.reset();
    }

    void onReset() override
    {
        for (auto* s : st) if (s != nullptr) rnnoise_init (s, nullptr);   // no allocation (built-in model)
        for (auto& r : dryRing) r.fill (0.0f);
        for (auto& r : outRing) r.fill (0.0f);
        vadS = 0.0f;
    }

    // one 480-sample frame at 48 kHz
    void processFrame (int numCh)
    {
        float vad = 0.0f;
        float den[2][frame];
        const bool same = numCh == 2 && std::memcmp (inF[0], inF[1], sizeof (inF[0])) == 0;
        for (int c = 0; c < numCh; ++c)
        {
            // keep the dry frame for the blend (read back rnnDelay later, aligned with RNNoise's output)
            for (int i = 0; i < frame; ++i) dryRing[c][(size_t) ((dryW + i) & ringMask)] = inF[c][i];
            if (c == 1 && same) { std::memcpy (den[1], den[0], sizeof (den[0])); continue; }
            float x[frame], y[frame];
            for (int i = 0; i < frame; ++i) x[i] = inF[c][i] * 32768.0f;   // RNNoise works in 16-bit units
            if (st[c] != nullptr) vad = jmax (vad, rnnoise_process_frame (st[c], y, x));
            else std::memcpy (y, x, sizeof (x));
            for (int i = 0; i < frame; ++i) den[c][i] = y[i] * (1.0f / 32768.0f);
        }
        // voice probability: rises at once, falls over ~100 ms (so word endings don't flicker)
        vadS = vad > vadS ? vad : vadS + (vad - vadS) * 0.12f;
        vadNow.store (vadS);

        const float s = soft->load() * 0.01f;
        const bool gateOn = gate->load() > 0.5f;
        const float gateTarget = (gateOn && vadS < thr->load() * 0.01f) ? dbToGain (-60.0f + 36.0f * s) : 1.0f;
        const float openC = msCoef (1.0f, 48000.0), closeC = msCoef (40.0f + 220.0f * s, 48000.0);
        const float keep = 0.15f * s;   // "keep breaths": a little of what was removed stays (at most about -16 dB)
        const float a0 = amt, a1 = amount->load() * 0.01f;
        amt = a1;
        float pkIn = 0.0f, pkOut = 0.0f;
        double eIn = 0.0, eOut = 0.0;
        for (int i = 0; i < frame; ++i)
        {
            const float a = a0 + (a1 - a0) * (float) (i + 1) / (float) frame;
            gateGain = gateTarget + (gateGain - gateTarget) * (gateTarget > gateGain ? openC : closeC);
            for (int c = 0; c < numCh; ++c)
            {
                const float dry = dryRing[c][(size_t) ((dryW + i - rnnDelay) & ringMask)];
                const float removed = dry - den[c][i];
                float y = a <= 0.0f ? dry : dry - a * (1.0f - keep) * removed;
                if (gateGain < 0.99999f) y *= gateGain;
                outRing[c][(size_t) ((outW + i) & ringMask)] = y;
                pkIn = jmax (pkIn, std::abs (dry)); pkOut = jmax (pkOut, std::abs (y));
                eIn += dry * dry; eOut += y * y;
            }
        }
        dryW += frame;
        outW += frame;
        // reduction readout: only meaningful while there's something to reduce
        if (eIn > 1.0e-9)
        {
            const float r = (float) (10.0 * std::log10 (eIn / jmax (1.0e-12, eOut)));
            redS += (jlimit (0.0f, 60.0f, r) - redS) * 0.1f;
            reductionDb.store (redS);
        }
        const float inDb = gainToDb (pkIn), outDb = gainToDb (pkOut);
        history.push ({ inDb, outDb, jmax (0.0f, inDb - outDb), vadS >= thr->load() * 0.01f ? 1.0f : 0.0f });
    }

    inline void pushIn48 (int c, float v, int numCh)
    {
        inF[c][inCount] = std::isfinite (v) ? v : 0.0f;
        if (c == numCh - 1 && ++inCount == frame) { processFrame (numCh); inCount = 0; }
    }

    void process (float* const* ch, int numCh, int n) override
    {
        outS.target = dbToGain (out->load());
        float pi = 0.0f, po = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            // ---- in
            if (direct)
            {
                for (int c = 0; c < numCh; ++c) pushIn48 (c, ch[c][i], numCh);
            }
            else
            {
                // both channels emit the same number of 48 k samples (same resampler timing)
                float buf[2][4]; int cnt = 0;
                for (int c = 0; c < numCh; ++c)
                {
                    float v = ch[c][i];
                    if (aaOnIn) v = aaIn[c][1].run (aa, aaIn[c][0].run (aa, v));
                    int k = 0;
                    inRs[c].push (v, [&] (float y) { if (k < 4) buf[c][k++] = y; });
                    cnt = k;
                }
                for (int k = 0; k < cnt; ++k)
                    for (int c = 0; c < numCh; ++c) pushIn48 (c, buf[c][k], numCh);
            }
            // ---- out (never read past what's been written: can't happen at a steady rate, recover if it does)
            if ((direct ? outR : outR + 2.0) >= (double) outW) outR = (double) outW - (double) prefill;
            const float og = outS.next();
            for (int c = 0; c < numCh; ++c)
            {
                pi = jmax (pi, std::abs (ch[c][i]));
                float y;
                if (direct) y = outRing[c][(size_t) ((long long) outR & ringMask)];
                else
                {
                    const long long p = (long long) std::floor (outR);
                    const float f = (float) (outR - (double) p);
                    auto at = [&] (long long k) { return outRing[c][(size_t) (k & ringMask)]; };
                    y = hermite (at (p - 1), at (p), at (p + 1), at (p + 2), f);
                    if (aaOnOut) y = aaOut[c][1].run (aa, aaOut[c][0].run (aa, y));
                }
                ch[c][i] = y * og;
                po = jmax (po, std::abs (ch[c][i]));
            }
            outR += direct ? 1.0 : outStep;
        }
        if (pi > inPeak.load()) inPeak.store (pi);
        if (po > outPeak.load()) outPeak.store (po);
    }
};

//==============================================================================
// Voice probability: a tall LED column, the threshold as a draggable amber index.
class VoiceMeter : public Component, public SettableTooltipClient
{
public:
    VoiceMeter (VxDenoise& p) : dn (p) { setTooltip ("Voice probability (RNNoise). Drag the amber mark to set the voice gate threshold."); }
    float scale = 1.0f, shown = 0.0f;
    Rectangle<float> bar() const { auto r = getLocalBounds().toFloat(); r.removeFromTop (16.0f * scale); r.removeFromBottom (20.0f * scale); return r; }
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        Style::engraved (g, "VOICE", full.removeFromTop (14.0f * scale).toNearestInt(), Justification::centred, 9.5f * scale, Theme::dim);
        auto r = bar();
        Style::well (g, r, 3.0f);
        auto in = r.reduced (3.0f * scale);
        const float t = dn.value ("vadthr") * 0.01f;
        const bool gateOn = dn.value ("vadgate") > 0.5f;
        const int segs = jmax (10, (int) (in.getHeight() / (6.0f * scale)));
        const float sh = in.getHeight() / (float) segs;
        for (int i = 0; i < segs; ++i)
        {
            const float frac = (i + 0.5f) / (float) segs;
            auto seg = Rectangle<float> (in.getX(), in.getBottom() - (i + 1) * sh + 0.8f, in.getWidth(), sh - 1.6f);
            const auto c = frac >= t ? Theme::good : Theme::accent;
            const bool on = frac <= shown;
            g.setColour (on ? c : c.withAlpha (0.08f));
            g.fillRect (seg);
            if (on) { g.setColour (Colours::white.withAlpha (0.18f)); g.fillRect (seg.withHeight (seg.getHeight() * 0.4f)); }
        }
        const float ty = in.getBottom() - t * in.getHeight();
        Path tri;
        tri.addTriangle (r.getX() - 1.0f, ty - 5.0f * scale, r.getX() - 1.0f, ty + 5.0f * scale, r.getX() + 7.0f * scale, ty);
        g.setColour (gateOn ? Theme::accent2 : Theme::accent2.withAlpha (0.45f));
        g.fillPath (tri);
        g.fillRect (Rectangle<float> (in.getX(), ty - 0.75f, in.getWidth(), 1.5f));
        g.setColour (Theme::text);
        g.setFont (Style::display (12.0f * scale));
        g.drawText (String (roundToInt (shown * 100.0f)) + "%", full.removeFromBottom (18.0f * scale), Justification::centred);
    }
    void mouseDown (const MouseEvent& e) override { if (auto* p = dn.apvts.getParameter ("vadthr")) { p->beginChangeGesture(); mouseDrag (e); } }
    void mouseDrag (const MouseEvent& e) override
    {
        auto in = bar().reduced (3.0f * scale);
        if (auto* p = dn.apvts.getParameter ("vadthr"))
            p->setValueNotifyingHost (p->convertTo0to1 (jlimit (0.0f, 100.0f, (in.getBottom() - e.position.y) / in.getHeight() * 100.0f)));
        repaint();
    }
    void mouseUp (const MouseEvent&) override { if (auto* p = dn.apvts.getParameter ("vadthr")) p->endChangeGesture(); }
private:
    VxDenoise& dn;
};

class VxDenoiseEditor : public ui::Editor
{
public:
    VxDenoiseEditor (VxDenoise& p) : Editor (p, 860, 520), dn (p), vm (p),
        amount (p.apvts, "amount", "Amount", Theme::accent2), thr (p.apvts, "vadthr", "Voice Threshold"),
        breaths (p.apvts, "breaths", "Keep Breaths"), out (p.apvts, "output", "Output"), gate (p.apvts, "vadgate", "VOICE GATE", Theme::accent2)
    {
        hist.caption = "BEFORE (fill)  /  AFTER (line)  /  REMOVED";
        hist.grRange = 48.0f;
        hist.flagName = "VOICE"; hist.flagColour = Theme::good;
        gate.setTooltip ("Voice gate: when the voice probability drops under the threshold, mute what's left (keyboard clicks between words)");
        breaths.slider.setTooltip ("Keep breaths: gentler, more natural. Lets a little of the removed sound through and softens the voice gate");
        addAndMakeVisible (hist); addAndMakeVisible (vm); addAndMakeVisible (gate);
        for (auto* k : { &amount, &thr, &breaths, &out }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        hist.scale = vm.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        info = r.removeFromRight (roundToInt (170.0f * s));
        r.removeFromRight (roundToInt (8.0f * s));
        vm.setBounds (r.removeFromRight (roundToInt (52.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        hist.setBounds (r);
        knobPanel = knobs;
        auto k = knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s));
        auto keys = k.removeFromRight (roundToInt (170.0f * s));
        gate.setBounds (keys.withSizeKeepingCentre (keys.getWidth() - roundToInt (16.0f * s), roundToInt (28.0f * s)));
        ui::layoutRow (k, { &amount, &thr, &breaths, &out }, roundToInt (4.0f * s));
    }
    void paintBody (Graphics& g) override
    {
        const float s = sc();
        section (g, knobPanel, "NOISE SUPPRESSION");
        auto r = info.toFloat();
        ui::glass (g, r);
        auto in = r.reduced (12.0f * s, 12.0f * s);
        const bool voice = vm.shown >= dn.value ("vadthr") * 0.01f;
        // state LED
        auto led = in.removeFromTop (30.0f * s);
        Style::led (g, led.removeFromLeft (led.getHeight()).reduced (5.0f * s), voice ? Theme::good : Theme::accent, 1.0f);
        g.setFont (Style::display (14.0f * s));
        g.setColour (voice ? Theme::good : Theme::accent);
        g.drawText (voice ? "VOICE" : "NOISE ONLY", led.withTrimmedLeft (8.0f * s), Justification::centredLeft);
        in.removeFromTop (10.0f * s);
        auto line = [&] (const String& cap, const String& val, Colour c)
        {
            Style::engraved (g, cap, in.removeFromTop (14.0f * s).toNearestInt(), Justification::centredLeft, 9.5f * s, Theme::dim);
            g.setFont (Style::display (20.0f * s));
            auto vr = in.removeFromTop (28.0f * s);
            g.setColour (c.withAlpha (0.25f)); g.drawText (val, vr.translated (0.0f, 1.0f), Justification::centredLeft);
            g.setColour (c); g.drawText (val, vr, Justification::centredLeft);
            in.removeFromTop (8.0f * s);
        };
        line ("REMOVED", "-" + String (dn.reductionDb.load(), 1) + " dB", Theme::accent2);
        line ("LATENCY", String (dn.latencyMs(), 1) + " ms", Theme::good);
        Style::engraved (g, "RNNOISE  48 kHz", in.removeFromBottom (14.0f * s).toNearestInt(), Justification::centredLeft, 8.5f * s, Theme::dim.withAlpha (0.7f));
        ui::glassGlare (g, r);
    }
    void tick() override
    {
        hist.feed (dn.history);
        const float v = dn.vadNow.load();
        vm.shown = v > vm.shown ? v : vm.shown + (v - vm.shown) * 0.3f;
        vm.repaint();
        repaint (info);
    }
private:
    VxDenoise& dn;
    ui::HistoryView hist;
    VoiceMeter vm;
    ui::Knob amount, thr, breaths, out;
    ui::Key gate;
    Rectangle<int> knobPanel, info;
};

AudioProcessorEditor* VxDenoise::createEditor() { return new VxDenoiseEditor (*this); }
std::unique_ptr<Processor> makeDenoise() { return std::make_unique<VxDenoise>(); }
}
