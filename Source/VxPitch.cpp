// VX Voice (pitch + formant shifter) and VX Tune (pitch correction), sharing one low-latency PSOLA engine.
//
// How it works: a YIN pitch tracker runs on a 12 kHz copy of the input. Grains two periods long are cut from the
// input at marks one period apart (so they stay in phase with each other) and overlap-added at the *output* period,
// which changes the pitch but keeps the grain's shape, so the formants stay where they were. Reading each grain
// faster or slower moves the formants on their own. Fixed latency: 22 ms (12 ms in low-latency mode).
#include "VxUi.h"
#include "VxCarriers.h"

using namespace juce;

namespace vx
{
namespace
{
class PsolaEngine
{
public:
    void prepare (double sampleRate, bool lowLatency)
    {
        sr = sampleRate;
        lfix = jmax (64, (int) std::round ((lowLatency ? 0.012 : 0.022) * sr));
        D = jmax (1, (int) std::round (sr / 12000.0));
        srD = sr / D;
        tauMin = jmax (2, (int) (srD / 1000.0));
        tauMax = jmin ((int) (srD / 70.0) + 2, yinN - yinW - 2);
        lp = Svf::make (FType::HighCut, sr, jmin (2600.0, sr * 0.2), 0.707, 0.0);
        for (int i = 0; i < hannN; ++i) hann[(size_t) i] = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) (hannN - 1));
        unvoicedT = (float) (0.006 * sr);
        reset();
    }
    void reset()
    {
        for (auto& b : in) b.fill (0.0f);
        for (auto& b : acc) b.fill (0.0f);
        wsum.fill (0.0f); decim.fill (0.0f);
        t = 0; nextMark = 0.0; aMark = 0.0; dcount = 0; dw = 0; hopCount = 0;
        period = 0.0f; voiced = false; lpSt.reset();
        hist[0] = hist[1] = hist[2] = 0.0f;
    }
    int latency() const { return lfix; }
    float detectedHz() const { return voiced && period > 0.0f ? (float) (sr / period) : 0.0f; }
    bool isVoiced() const { return voiced; }

    // ratioFn (period in samples, voiced) -> pitch ratio for the next grain
    template <typename RatioFn>
    void process (float* const* ch, int numCh, int n, float formant, float mix, RatioFn&& ratioFn)
    {
        const float dry = 1.0f - mix;
        for (int i = 0; i < n; ++i, ++t)
        {
            const int wi = (int) (t & mask);
            float mono = 0.0f;
            for (int c = 0; c < numCh; ++c) { in[(size_t) c][(size_t) wi] = ch[c][i]; mono += ch[c][i]; }
            if (numCh == 1) in[1][(size_t) wi] = in[0][(size_t) wi];
            // pitch tracker input: low-passed, decimated
            const float l = lpSt.run (lp, mono / (float) numCh);
            if (++dcount >= D)
            {
                dcount = 0;
                decim[(size_t) dw] = l; dw = (dw + 1) & (yinN - 1);
                if (++hopCount >= hop) { hopCount = 0; runYin(); }
            }
            // spawn grains for output marks that are due
            while ((double) t >= nextMark)
            {
                const float T = voiced ? period : unvoicedT;
                const float r = jlimit (0.25f, 4.0f, ratioFn (T, voiced));
                const float tOut = jmax (16.0f, T / r);
                const float phi = formant;
                // two input periods (in output time: 2T / formant); shorter only if the latency budget can't hold it
                const float slack = voiced ? 0.15f * T : 0.0f;
                float lg = 2.0f * T / phi;
                lg = jmin (lg, 2.0f * ((float) lfix - slack - 2.0f) / (1.0f + phi), (float) (size / 2));
                lg = jmax (8.0f, lg);
                const double c = (double) t + lg * 0.5 - lfix;
                // analysis marks one period apart, each re-centred on the waveform's peak (pitch-synchronous grains)
                if (aMark > c + slack || c - aMark > 6.0 * T) aMark = voiced ? peakNear (c - 0.5 * T, 0.5f * T) : c;
                while (aMark + T <= c) aMark = voiced ? peakNear (aMark + T, slack) : aMark + T;
                writeGrain (aMark, (int) lg, phi, numCh);
                nextMark += tOut;
                if (nextMark < (double) t - 4.0 * tOut) nextMark = (double) t;   // after a stall
            }
            // output
            const float w = wsum[(size_t) wi];
            const float norm = 1.0f / jmax (0.6f, w);
            const int di = (int) ((t - lfix) & mask);
            for (int c = 0; c < numCh; ++c)
            {
                const float y = acc[(size_t) c][(size_t) wi] * norm;
                ch[c][i] = mix >= 0.9999f ? y : y * mix + in[(size_t) c][(size_t) di] * dry;
                acc[(size_t) c][(size_t) wi] = 0.0f;
            }
            if (numCh == 1) acc[1][(size_t) wi] = 0.0f;
            wsum[(size_t) wi] = 0.0f;
        }
    }

private:
    static constexpr int size = 16384, mask = size - 1, hannN = 2048, yinN = 1024, yinW = 300, hop = 48;
    double sr = 48000.0, srD = 12000.0;
    int lfix = 1056, D = 4, tauMin = 12, tauMax = 172;
    std::array<float, size> in[2] {}, acc[2] {};
    std::array<float, size> wsum {};
    std::array<float, hannN> hann {};
    std::array<float, yinN> decim {};
    std::array<float, yinN> frame {}, df {};
    Svf lp; SvfState lpSt;
    long long t = 0;
    double nextMark = 0.0, aMark = 0.0;
    int dcount = 0, dw = 0, hopCount = 0;
    float period = 0.0f, unvoicedT = 288.0f;
    bool voiced = false;
    float hist[3] {};

    // position of the largest sample within +-radius of pos (input index), never later than the newest sample
    double peakNear (double pos, float radius) const
    {
        const long long a = (long long) std::floor (pos - radius), b = jmin ((long long) std::ceil (pos + radius), t);
        long long best = (long long) std::round (pos);
        float bv = -1.0e9f;
        for (long long p = a; p <= b; ++p)
        {
            const float v = in[0][(size_t) (p & mask)] + in[1][(size_t) (p & mask)];
            if (v > bv) { bv = v; best = p; }
        }
        return (double) best;
    }

    void writeGrain (double centre, int lg, float phi, int numCh)
    {
        const double start = centre - lg * 0.5 * phi;
        const float hs = (float) (hannN - 1) / (float) jmax (1, lg - 1);
        for (int j = 0; j < lg; ++j)
        {
            const float hp = j * hs;
            const int hi = (int) hp;
            const float w = hann[(size_t) hi] + (hann[(size_t) jmin (hannN - 1, hi + 1)] - hann[(size_t) hi]) * (hp - hi);
            const double pos = start + j * (double) phi;
            const long long p0 = (long long) std::floor (pos);
            const float fr = (float) (pos - (double) p0);
            const int i0 = (int) (p0 & mask), i1 = (int) ((p0 + 1) & mask);
            const int o = (int) ((t + j) & mask);
            for (int c = 0; c < numCh; ++c)
            {
                const auto& b = in[(size_t) c];
                acc[(size_t) c][(size_t) o] += w * (b[(size_t) i0] + (b[(size_t) i1] - b[(size_t) i0]) * fr);
            }
            wsum[(size_t) o] += w;
        }
    }

    void runYin()
    {
        const int N = yinW + tauMax + 1;
        int r = (dw - N) & (yinN - 1);
        double energy = 0.0;
        for (int i = 0; i < N; ++i) { frame[(size_t) i] = decim[(size_t) r]; energy += frame[(size_t) i] * frame[(size_t) i]; r = (r + 1) & (yinN - 1); }
        if (energy / N < 2.0e-6) { voiced = false; return; }   // ~ -57 dBFS: silence / room tone
        df[0] = 1.0f;
        double run = 0.0;
        int best = -1; float bestV = 1.0e9f;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            float d = 0.0f;
            const float* a = frame.data();
            const float* b = frame.data() + tau;
            for (int j = 0; j < yinW; ++j) { const float x = a[j] - b[j]; d += x * x; }
            run += d;
            df[(size_t) tau] = run > 0.0 ? (float) (d * tau / run) : 1.0f;
        }
        for (int tau = tauMin; tau <= tauMax; ++tau)
        {
            if (df[(size_t) tau] < 0.15f)
            {
                while (tau + 1 <= tauMax && df[(size_t) (tau + 1)] < df[(size_t) tau]) ++tau;
                best = tau; bestV = df[(size_t) tau];
                break;
            }
            if (df[(size_t) tau] < bestV) { bestV = df[(size_t) tau]; best = tau; }
        }
        if (best < 0 || bestV > 0.3f) { voiced = false; return; }
        float tf = (float) best;
        if (best > tauMin && best < tauMax)
        {
            const float a = df[(size_t) (best - 1)], b = df[(size_t) best], c = df[(size_t) (best + 1)];
            const float den = a - 2.0f * b + c;
            if (std::abs (den) > 1.0e-9f) tf += jlimit (-0.5f, 0.5f, 0.5f * (a - c) / den);
        }
        float p = tf * (float) D;
        // refine at the full rate: difference function around the coarse lag, parabolic fit
        if (D > 1)
        {
            const int W = jmin (1024, (int) (srD / 70.0) * D);
            const int lo = jmax (2, (int) p - D - 1), hi = (int) p + D + 1;
            float d[64]; int k = 0;
            for (int lag = lo; lag <= hi && k < 64; ++lag, ++k)
            {
                float s = 0.0f;
                for (int j = 0; j < W; ++j)
                {
                    const long long i0 = t - W - hi + j;
                    const float x0 = in[0][(size_t) (i0 & mask)] + in[1][(size_t) (i0 & mask)];
                    const float x1 = in[0][(size_t) ((i0 + lag) & mask)] + in[1][(size_t) ((i0 + lag) & mask)];
                    s += (x0 - x1) * (x0 - x1);
                }
                d[k] = s;
            }
            int bi = 0; for (int i = 1; i < k; ++i) if (d[i] < d[bi]) bi = i;
            if (bi > 0 && bi < k - 1)
            {
                const float den = d[bi - 1] - 2.0f * d[bi] + d[bi + 1];
                const float off = std::abs (den) > 1.0e-12f ? jlimit (-0.5f, 0.5f, 0.5f * (d[bi - 1] - d[bi + 1]) / den) : 0.0f;
                p = (float) (lo + bi) + off;
            }
        }
        hist[0] = hist[1]; hist[1] = hist[2]; hist[2] = p;
        // median of the last three estimates rejects single octave jumps
        float m = p;
        if (hist[0] > 0.0f && hist[1] > 0.0f)
            m = jmax (jmin (hist[0], hist[1]), jmin (jmax (hist[0], hist[1]), hist[2]));
        period = m;
        voiced = true;
    }
};

const StringArray noteNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
String noteName (float midi) { const int m = roundToInt (midi); return noteNames[((m % 12) + 12) % 12] + String (m / 12 - 1); }
inline float hzToMidi (float hz) { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }
}

//==============================================================================
class VxVoice : public Processor
{
public:
    static P::Layout layout()
    {
        P::Layout l;
        auto st = [] (float v) { return (v > 0.004f ? "+" : "") + String (v, 2) + " st"; };
        P::number (l, "pitch", "Pitch", -12.0f, 12.0f, 0.0f, 1.0e9f, st, "st");
        P::number (l, "formant", "Formant", -12.0f, 12.0f, 0.0f, 1.0e9f, st, "st");
        P::percent (l, "mix", "Mix", 100.0f);
        P::decibels (l, "output", "Output", -24.0f, 12.0f, 0.0f);
        P::toggle (l, "lowlatency", "Low Latency", false);
        return l;
    }
    VxVoice() : Processor ("voice", "VX Voice", layout())
    {
        pitch = raw ("pitch"); formant = raw ("formant"); mix = raw ("mix"); out = raw ("output"); lowLat = raw ("lowlatency");
        presets = {
            { "Natural", {} },
            { "Deep voice", { { "pitch", -4 }, { "formant", -3 } } },
            { "Giant", { { "pitch", -9 }, { "formant", -6 } } },
            { "Chipmunk", { { "pitch", 9 }, { "formant", 6 } } },
            { "Other gender (up)", { { "pitch", 5 }, { "formant", 3 } } },
            { "Other gender (down)", { { "pitch", -5 }, { "formant", -3 } } },
            { "Small creature", { { "pitch", 3 }, { "formant", 8 } } },
            { "Ogre", { { "pitch", -2 }, { "formant", -9 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;
    std::atomic<float> detectedHz { 0.0f };
    float latencyMs() const { return (float) (getLatencySamples() * 1000.0 / sampleRate); }

private:
    std::atomic<float> *pitch, *formant, *mix, *out, *lowLat;
    PsolaEngine eng;
    Smooth ratioS, formS, outS;
    int curLL = -1;
    void prepare() override
    {
        curLL = -1;
        ratioS.setTime (35.0f, sampleRate); ratioS.reset (std::exp2 (pitch->load() / 12.0f));
        formS.setTime (35.0f, sampleRate); formS.reset (std::exp2 (formant->load() / 12.0f));
        outS.setTime (20.0f, sampleRate); outS.reset (dbToGain (out->load()));
    }
    void onReset() override { eng.reset(); }
    void process (float* const* ch, int numCh, int n) override
    {
        const int ll = lowLat->load() > 0.5f ? 1 : 0;
        if (ll != curLL) { curLL = ll; eng.prepare (sampleRate, ll == 1); setLatencySamples (eng.latency()); }
        ratioS.target = std::exp2 (pitch->load() / 12.0f);
        formS.target = std::exp2 (formant->load() / 12.0f);
        const float r = ratioS.skip (n), f = formS.skip (n);
        eng.process (ch, numCh, n, f, mix->load() * 0.01f, [r] (float, bool) { return r; });
        outS.target = dbToGain (out->load());
        for (int i = 0; i < n; ++i) { const float g = outS.next(); for (int c = 0; c < numCh; ++c) ch[c][i] *= g; }
        detectedHz.store (eng.detectedHz());
    }
    String debugInfo() const override { return "detected " + String (detectedHz.load(), 1) + " Hz"; }
};

//==============================================================================
class VxTune : public Processor
{
public:
    static const StringArray& scales() { static StringArray s { "Chromatic", "Major", "Minor", "Harmonic minor", "Major pentatonic", "Minor pentatonic", "Blues" }; return s; }
    static int scaleMask (int s)
    {
        static const int masks[] = { 0xFFF, 0xAB5, 0x5AD, 0x9AD, 0x295, 0x4A9, 0x4E9 };
        return masks[jlimit (0, 6, s)];
    }
    static P::Layout layout()
    {
        P::Layout l;
        P::choice (l, "key", "Key", noteNames, 0);
        P::choice (l, "scale", "Scale", scales(), 1);
        P::millis (l, "retune", "Retune Speed", 0.0f, 400.0f, 40.0f, 60.0f);
        P::percent (l, "humanize", "Humanize", 30.0f);
        P::percent (l, "mix", "Mix", 100.0f);
        P::toggle (l, "lowlatency", "Low Latency", false);
        return l;
    }
    VxTune() : Processor ("tune", "VX Tune", layout())
    {
        key = raw ("key"); scale = raw ("scale"); retune = raw ("retune"); human = raw ("humanize"); mix = raw ("mix"); lowLat = raw ("lowlatency");
        presets = {
            { "Gentle correction", { { "scale", 0 }, { "retune", 90 }, { "humanize", 60 } } },
            { "Pop tight (C major)", { { "key", 0 }, { "scale", 1 }, { "retune", 25 }, { "humanize", 25 } } },
            { "Hard tune robot", { { "key", 0 }, { "scale", 0 }, { "retune", 0 }, { "humanize", 0 } } },
            { "A minor ballad", { { "key", 9 }, { "scale", 2 }, { "retune", 60 }, { "humanize", 50 } } },
            { "Pentatonic sing-along", { { "key", 7 }, { "scale", 4 }, { "retune", 35 }, { "humanize", 35 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;

    float targetFor (float midi) const
    {
        const int k = (int) key->load(), mk = scaleMask ((int) scale->load());
        float best = midi; float bd = 1.0e9f;
        for (int c = (int) std::floor (midi) - 6; c <= (int) std::ceil (midi) + 6; ++c)
        {
            const int pc = ((c - k) % 12 + 12) % 12;
            if (((mk >> pc) & 1) == 0) continue;
            const float d = std::abs ((float) c - midi);
            if (d < bd) { bd = d; best = (float) c; }
        }
        return best;
    }
    bool inScale (int pc) const { const int k = (int) key->load(); return ((scaleMask ((int) scale->load()) >> (((pc - k) % 12 + 12) % 12)) & 1) != 0; }

    HistoryFifo history;   // in = detected midi, out = corrected midi, flag = voiced
    std::atomic<float> detMidi { 0.0f }, outMidi { 0.0f };
    std::atomic<bool> voicedNow { false };
    float latencyMs() const { return (float) (getLatencySamples() * 1000.0 / sampleRate); }

private:
    std::atomic<float> *key, *scale, *retune, *human, *mix, *lowLat;
    PsolaEngine eng;
    int curLL = -1;
    float corr = 0.0f;          // current correction in semitones (smoothed)
    float lastTarget = -1.0f, heldSec = 0.0f;
    int histCount = 0;
    float lastDet = 0.0f, lastOut = 0.0f; bool lastVoiced = false;

    void prepare() override { curLL = -1; corr = 0.0f; lastTarget = -1.0f; heldSec = 0.0f; histCount = 0; }
    void onReset() override { eng.reset(); corr = 0.0f; }
    void process (float* const* ch, int numCh, int n) override
    {
        const int ll = lowLat->load() > 0.5f ? 1 : 0;
        if (ll != curLL) { curLL = ll; eng.prepare (sampleRate, ll == 1); setLatencySamples (eng.latency()); }
        const float retuneMs = retune->load(), hum = human->load() * 0.01f;
        carriers::tuneKey = (int) key->load(); carriers::tuneScale = (int) scale->load();
        const double sr = sampleRate;
        eng.process (ch, numCh, n, 1.0f, mix->load() * 0.01f, [&] (float T, bool voiced)
        {
            const float dtSec = (float) (T / sr);
            if (! voiced)
            {
                corr *= 0.9f; heldSec = 0.0f; lastVoiced = false;
                return std::exp2 (corr / 12.0f);
            }
            const float midi = hzToMidi ((float) (sr / T));
            float target = targetFor (midi);
            // hysteresis: stay on the current note until the voice is clearly closer to another one
            if (lastTarget >= 0.0f && target != lastTarget && inScale (((int) lastTarget % 12 + 12) % 12)
                && std::abs (midi - lastTarget) < std::abs (midi - target) + 0.2f && std::abs (midi - lastTarget) < 0.8f)
                target = lastTarget;
            if (target != lastTarget) { lastTarget = target; heldSec = 0.0f; } else heldSec += dtSec;
            // humanize: on a held note, ease off so natural vibrato survives
            const float ms = retuneMs + hum * 250.0f * jmin (1.0f, heldSec / 0.35f);
            const float want = target - midi;
            const float k = ms <= 0.5f ? 1.0f : 1.0f - std::exp (-dtSec * 1000.0f / ms);
            corr += (want - corr) * k;
            lastDet = midi; lastOut = midi + corr; lastVoiced = true;
            return std::exp2 (corr / 12.0f);
        });
        // ~100 history points a second for the pitch display
        histCount += n;
        if (histCount >= (int) (sampleRate * 0.01))
        {
            histCount = 0;
            history.push ({ lastDet, lastOut, 0.0f, lastVoiced && eng.isVoiced() ? 1.0f : 0.0f });
        }
        detMidi.store (lastDet); outMidi.store (lastOut); voicedNow.store (lastVoiced && eng.isVoiced());
    }
    String debugInfo() const override { return "detected " + String (440.0 * std::exp2 ((detMidi.load() - 69.0) / 12.0), 1) + " Hz -> " + String (440.0 * std::exp2 ((outMidi.load() - 69.0) / 12.0), 1) + " Hz"; }
};

//==============================================================================
// Voice character pad: X = formant, Y = pitch. Drag the puck; named spots for quick picks.
class VoicePad : public Component, public SettableTooltipClient
{
public:
    VoicePad (VxVoice& p) : voice (p) {}
    float scale = 1.0f;
    Rectangle<float> area() const { return getLocalBounds().toFloat().reduced (14.0f * scale); }
    Point<float> posFor (float pitch, float formant) const
    {
        auto r = area();
        return { jmap (formant, -12.0f, 12.0f, r.getX(), r.getRight()), jmap (pitch, -12.0f, 12.0f, r.getBottom(), r.getY()) };
    }
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = area();
        for (int s = -12; s <= 12; ++s)
        {
            const float a = s == 0 ? 2.4f : s % 12 == 0 ? 1.4f : s % 3 == 0 ? 0.9f : 0.35f;
            g.setColour (ui::gridColour (a));
            const auto p = posFor ((float) s, (float) s);
            g.drawVerticalLine (roundToInt (p.x), r.getY(), r.getBottom());
            g.drawHorizontalLine (roundToInt (p.y), r.getX(), r.getRight());
        }
        // diagonal: pitch and formant together (plain resampling, the "chipmunk" line)
        g.setColour (ui::gridColour (1.2f));
        g.drawLine (r.getX(), r.getBottom(), r.getRight(), r.getY(), 1.0f);
        const float lh = 10.0f * scale;
        ui::gridLabel (g, "PITCH +12", { r.getX() + 4.0f, r.getY() + 2.0f, 120.0f, lh }, Justification::centredLeft, lh);
        ui::gridLabel (g, "PITCH -12", { r.getX() + 4.0f, r.getBottom() - lh - 2.0f, 120.0f, lh }, Justification::centredLeft, lh);
        ui::gridLabel (g, "FORMANT +12", { r.getRight() - 124.0f, r.getCentreY() + 3.0f, 120.0f, lh }, Justification::centredRight, lh);
        ui::gridLabel (g, "FORMANT -12", { r.getX() + 4.0f, r.getCentreY() + 3.0f, 120.0f, lh }, Justification::centredLeft, lh);
        // preset spots
        const auto cur = posFor (voice.value ("pitch"), voice.value ("formant"));
        for (int i = 1; i < (int) voice.presets.size(); ++i)
        {
            float pv = 0, fv = 0;
            for (auto& [id, v] : voice.presets[(size_t) i].values) { if (id == "pitch") pv = v; if (id == "formant") fv = v; }
            const auto p = posFor (pv, fv);
            if (p.getDistanceFrom (cur) < 14.0f * scale) continue;   // the puck sits on it
            g.setColour (Theme::text.withAlpha (0.35f));
            g.drawEllipse (Rectangle<float> (7.0f * scale, 7.0f * scale).withCentre (p), 1.0f);
            g.setFont (Style::font (9.5f * scale, true));
            g.setColour (Theme::dim.withAlpha (0.8f));
            g.drawText (voice.presets[(size_t) i].name, Rectangle<float> (p.x + 6.0f * scale, p.y - 6.0f * scale, 140.0f * scale, 12.0f * scale), Justification::centredLeft);
        }
        g.setColour (Theme::accent2.withAlpha (0.35f));
        g.drawVerticalLine (roundToInt (cur.x), r.getY(), r.getBottom());
        g.drawHorizontalLine (roundToInt (cur.y), r.getX(), r.getRight());
        auto puck = Rectangle<float> (18.0f * scale, 18.0f * scale).withCentre (cur);
        g.setColour (Theme::accent2.withAlpha (0.25f)); g.fillEllipse (puck.expanded (6.0f * scale));
        Style::led (g, puck, Theme::accent2, 1.0f);
        ui::glassGlare (g, full);
    }
    void mouseDown (const MouseEvent& e) override
    {
        for (auto* id : { "pitch", "formant" }) if (auto* p = voice.apvts.getParameter (id)) p->beginChangeGesture();
        mouseDrag (e);
    }
    void mouseDrag (const MouseEvent& e) override
    {
        auto r = area();
        float pv = jmap (e.position.y, r.getBottom(), r.getY(), -12.0f, 12.0f);
        float fv = jmap (e.position.x, r.getX(), r.getRight(), -12.0f, 12.0f);
        if (e.mods.isShiftDown()) { pv = std::round (pv); fv = std::round (fv); }   // whole semitones
        if (auto* p = voice.apvts.getParameter ("pitch")) p->setValueNotifyingHost (p->convertTo0to1 (jlimit (-12.0f, 12.0f, pv)));
        if (auto* p = voice.apvts.getParameter ("formant")) p->setValueNotifyingHost (p->convertTo0to1 (jlimit (-12.0f, 12.0f, fv)));
        repaint();
    }
    void mouseUp (const MouseEvent&) override { for (auto* id : { "pitch", "formant" }) if (auto* p = voice.apvts.getParameter (id)) p->endChangeGesture(); }
    void mouseDoubleClick (const MouseEvent&) override { voice.setValue ("pitch", 0.0f); voice.setValue ("formant", 0.0f); repaint(); }
private:
    VxVoice& voice;
};

class VxVoiceEditor : public ui::Editor
{
public:
    VxVoiceEditor (VxVoice& p) : Editor (p, 820, 540), voice (p), pad (p),
        pitch (p.apvts, "pitch", "Pitch", Theme::accent2), formant (p.apvts, "formant", "Formant"), mix (p.apvts, "mix", "Mix"),
        out (p.apvts, "output", "Output"), lowLat (p.apvts, "lowlatency", "LOW LATENCY", Theme::accent2)
    {
        pad.setTooltip ("Drag: pitch up / down, formant (voice size) left / right. Shift = whole semitones, double-click = reset");
        lowLat.setTooltip ("Low latency: 12 ms instead of 22 ms (very low voices get a little rougher)");
        addAndMakeVisible (pad); addAndMakeVisible (lowLat);
        for (auto* k : { &pitch, &formant, &mix, &out }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        pad.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        info = r.removeFromRight (roundToInt (190.0f * s));
        r.removeFromRight (roundToInt (8.0f * s));
        pad.setBounds (r);
        auto ir = info;
        lowLat.setBounds (ir.removeFromBottom (roundToInt (26.0f * s)));
        knobPanel = knobs;
        ui::layoutRow (knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s)), { &pitch, &formant, &mix, &out }, roundToInt (4.0f * s));
    }
    void paintBody (Graphics& g) override
    {
        const float s = sc();
        section (g, knobPanel, "VOICE");
        auto ir = info.toFloat().withTrimmedBottom (34.0f * s);
        ui::glass (g, ir);
        auto in = ir.reduced (12.0f * s, 12.0f * s);
        const float hz = voice.detectedHz.load();
        const float shift = voice.value ("pitch");
        auto line = [&] (const String& cap, const String& val, Colour c)
        {
            Style::engraved (g, cap, in.removeFromTop (14.0f * s).toNearestInt(), Justification::centredLeft, 9.5f * s, Theme::dim);
            g.setFont (Style::display (22.0f * s));
            g.setColour (c.withAlpha (0.25f));
            g.drawText (val, in.removeFromTop (30.0f * s).translated (0.0f, 1.0f), Justification::centredLeft);
            g.setColour (c);
            g.drawText (val, in.withHeight (30.0f * s).translated (0.0f, -30.0f * s), Justification::centredLeft);
            in.removeFromTop (8.0f * s);
        };
        line ("YOUR VOICE", hz > 0.0f ? noteName (hzToMidi (hz)) + "  " + String (roundToInt (hz)) + " Hz" : String ("--"), Theme::accent);
        line ("OUT", hz > 0.0f ? noteName (hzToMidi (hz) + shift) + "  " + String (roundToInt (hz * std::exp2 (shift / 12.0f))) + " Hz" : String ("--"), Theme::accent2);
        const float ms = voice.latencyMs();
        line ("LATENCY", String (ms, 1) + " ms", Theme::good);
        ui::glassGlare (g, ir);
    }
    void tick() override { repaint (info); pad.repaint(); }
private:
    VxVoice& voice;
    VoicePad pad;
    ui::Knob pitch, formant, mix, out;
    ui::Key lowLat;
    Rectangle<int> knobPanel, info;
};

// Pitch history for VX Tune: what you sang (teal) and what comes out (amber), on a semitone grid.
class PitchView : public Component
{
public:
    PitchView (VxTune& p) : tune (p), ring (1200) {}
    float scale = 1.0f, centre = 60.0f;
    void feed()
    {
        HistoryPoint tmp[256];
        int n;
        while ((n = tune.history.pull (tmp, 256)) > 0)
            for (int i = 0; i < n; ++i)
            {
                ring[(size_t) head] = tmp[i]; head = (head + 1) % (int) ring.size();
                if (tmp[i].flag > 0.5f) centre += (tmp[i].in - centre) * 0.02f;   // the view follows your voice
            }
        repaint();
    }
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = full.reduced (4.0f);
        auto keys = r.removeFromLeft (44.0f * scale);
        const float span = 14.0f;
        const float lo = std::round (centre) - span * 0.5f, hi = lo + span;
        auto Y = [&] (float m) { return jmap (m, lo - 0.5f, hi + 0.5f, r.getBottom(), r.getY()); };
        for (int m = (int) lo; m <= (int) hi; ++m)
        {
            const int pc = ((m % 12) + 12) % 12;
            const bool in = tune.inScale (pc);
            const float y0 = Y ((float) m + 0.5f), y1 = Y ((float) m - 0.5f);
            if (in) { g.setColour (Theme::accent.withAlpha (0.05f)); g.fillRect (Rectangle<float>::leftTopRightBottom (r.getX(), y0, r.getRight(), y1)); }
            g.setColour (ui::gridColour (in ? 1.3f : 0.5f));
            g.drawHorizontalLine (roundToInt (Y ((float) m)), r.getX(), r.getRight());
            // a little piano key with the note name
            const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            auto kr = Rectangle<float>::leftTopRightBottom (keys.getX(), y0 + 0.5f, keys.getRight(), y1 - 0.5f);
            g.setColour (black ? Colour (0xff15171a) : Colour (0xffc9ced6).withAlpha (in ? 0.9f : 0.45f));
            g.fillRect (kr);
            g.setColour (in ? Theme::accent : Theme::dim.withAlpha (0.6f));
            g.setFont (Style::font (9.0f * scale, true));
            g.drawText (noteName ((float) m), kr.reduced (3.0f, 0.0f), Justification::centredRight);
        }
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.toNearestInt());
        const float step = 2.0f * scale;
        const int visible = jmin ((int) ring.size() - 1, (int) (r.getWidth() / step));
        Path det, cor;
        bool penD = false, penC = false;
        for (int i = 0; i < visible; ++i)
        {
            const auto& p = ring[(size_t) ((head - 1 - i + (int) ring.size()) % (int) ring.size())];
            const float x = r.getRight() - i * step;
            if (p.flag < 0.5f) { penD = penC = false; continue; }
            if (! penD) { det.startNewSubPath (x, Y (p.in)); penD = true; } else det.lineTo (x, Y (p.in));
            if (! penC) { cor.startNewSubPath (x, Y (p.out)); penC = true; } else cor.lineTo (x, Y (p.out));
        }
        g.setColour (Theme::accent.withAlpha (0.8f)); g.strokePath (det, PathStrokeType (1.4f * scale));
        g.setColour (Theme::accent2.withAlpha (0.25f)); g.strokePath (cor, PathStrokeType (5.0f * scale));
        g.setColour (Theme::accent2); g.strokePath (cor, PathStrokeType (2.0f * scale));
        ui::glassGlare (g, full);
    }
private:
    VxTune& tune;
    std::vector<HistoryPoint> ring;
    int head = 0;
};

class VxTuneEditor : public ui::Editor
{
public:
    VxTuneEditor (VxTune& p) : Editor (p, 880, 540), tune (p), view (p), key (p.apvts, "key", "KEY  "), scaleKey (p.apvts, "scale", "SCALE  "),
        retune (p.apvts, "retune", "Retune", Theme::accent2), human (p.apvts, "humanize", "Humanize"), mix (p.apvts, "mix", "Mix"),
        lowLat (p.apvts, "lowlatency", "LOW LATENCY", Theme::accent2)
    {
        retune.slider.setTooltip ("Retune speed: 0 ms = hard, robotic snaps; 50-100 ms = natural correction");
        addAndMakeVisible (view); addAndMakeVisible (key); addAndMakeVisible (scaleKey); addAndMakeVisible (lowLat);
        for (auto* k : { &retune, &human, &mix }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        view.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        auto top = r.removeFromTop (roundToInt (26.0f * s));
        key.setBounds (top.removeFromLeft (roundToInt (110.0f * s)));
        top.removeFromLeft (roundToInt (6.0f * s));
        scaleKey.setBounds (top.removeFromLeft (roundToInt (220.0f * s)));
        lowLat.setBounds (top.removeFromRight (roundToInt (120.0f * s)));
        r.removeFromTop (roundToInt (8.0f * s));
        view.setBounds (r);
        knobPanel = knobs;
        auto k = knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s));
        tuner = k.removeFromRight (roundToInt (300.0f * s)).reduced (roundToInt (8.0f * s), roundToInt (10.0f * s));
        ui::layoutRow (k, { &retune, &human, &mix }, roundToInt (4.0f * s));
    }
    void paintBody (Graphics& g) override
    {
        const float s = sc();
        section (g, knobPanel, "CORRECTION");
        // tuner: note + cents needle
        auto r = tuner.toFloat();
        ui::glass (g, r);
        auto in = r.reduced (10.0f * s, 8.0f * s);
        const bool v = tune.voicedNow.load();
        const float det = tune.detMidi.load(), tgt = tune.targetFor (det);
        g.setFont (Style::display (24.0f * s));
        g.setColour (v ? Theme::accent2 : Theme::dim.withAlpha (0.5f));
        g.drawText (v ? noteName (tgt) : String ("--"), in.removeFromLeft (70.0f * s), Justification::centred);
        auto scaleR = in.reduced (4.0f * s, in.getHeight() * 0.28f);
        for (int c = -50; c <= 50; c += 10)
        {
            const float x = jmap ((float) c, -50.0f, 50.0f, scaleR.getX(), scaleR.getRight());
            g.setColour (ui::gridColour (c == 0 ? 3.0f : 1.2f));
            g.drawVerticalLine (roundToInt (x), scaleR.getY(), scaleR.getBottom());
        }
        if (v)
        {
            const float cents = jlimit (-50.0f, 50.0f, (det - tgt) * 100.0f);
            const float x = jmap (cents, -50.0f, 50.0f, scaleR.getX(), scaleR.getRight());
            const auto c = std::abs (cents) < 10.0f ? Theme::good : std::abs (cents) < 25.0f ? Theme::warn : Theme::danger;
            g.setColour (c.withAlpha (0.3f)); g.fillRect (x - 4.0f * s, scaleR.getY(), 8.0f * s, scaleR.getHeight());
            g.setColour (c); g.fillRect (x - 1.5f * s, scaleR.getY(), 3.0f * s, scaleR.getHeight());
            ui::gridLabel (g, (cents >= 0 ? "+" : "") + String (roundToInt (cents)) + " ct", { scaleR.getX(), scaleR.getBottom() + 1.0f, scaleR.getWidth(), 11.0f * s }, Justification::centred, 9.5f * s);
        }
        ui::gridLabel (g, "LATENCY " + String (tune.latencyMs(), 1) + " ms", { scaleR.getX(), r.getY() + 3.0f, scaleR.getWidth(), 11.0f * s }, Justification::centredRight, 9.0f * s);
        ui::glassGlare (g, r);
    }
    void tick() override { view.feed(); repaint (tuner); }
private:
    VxTune& tune;
    PitchView view;
    ui::ChoiceKey key, scaleKey;
    ui::Knob retune, human, mix;
    ui::Key lowLat;
    Rectangle<int> knobPanel, tuner;
};

AudioProcessorEditor* VxVoice::createEditor() { return new VxVoiceEditor (*this); }
AudioProcessorEditor* VxTune::createEditor() { return new VxTuneEditor (*this); }
std::unique_ptr<Processor> makeVoice() { return std::make_unique<VxVoice>(); }
std::unique_ptr<Processor> makeTune() { return std::make_unique<VxTune>(); }
}
