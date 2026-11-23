// VX Verb (8-line feedback delay network) and VX Echo (tempo-syncable stereo / ping-pong delay)
#include "VxUi.h"

using namespace juce;

namespace vx
{
namespace
{
// dry stays at full level until 50 %, then fades; wet rises to full at 50 %
inline void mixGains (float m, float& dry, float& wet) { dry = jmin (1.0f, 2.0f * (1.0f - m)); wet = jmin (1.0f, 2.0f * m); }

struct DelayLine
{
    std::vector<float> buf; int mask = 0, w = 0;
    void allocate (int maxSamples) { int n = 1; while (n < maxSamples + 4) n <<= 1; buf.assign ((size_t) n, 0.0f); mask = n - 1; w = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
    inline void push (float x) noexcept { buf[(size_t) w] = x; w = (w + 1) & mask; }
    inline float tap (int d) const noexcept { return buf[(size_t) ((w - 1 - d) & mask)]; }
    inline float linear (float d) const noexcept
    {
        const int i = (int) d; const float f = d - (float) i;
        return tap (i) + (tap (i + 1) - tap (i)) * f;
    }
    inline float cubic (float d) const noexcept
    {
        const int i = (int) d; const float f = d - (float) i;
        const float y0 = tap (i - 1 < 0 ? 0 : i - 1), y1 = tap (i), y2 = tap (i + 1), y3 = tap (i + 2);
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
};

struct Allpass
{
    DelayLine d; int len = 1;
    inline float run (float x, float g) noexcept
    {
        const float v = d.tap (len - 1);
        const float u = x + g * v;
        d.push (u);
        return v - g * u;
    }
};
}

//==============================================================================
class VxVerb : public Processor
{
public:
    static constexpr int lines = 8;
    static P::Layout layout()
    {
        P::Layout l;
        P::choice (l, "type", "Space", { "Room", "Hall", "Plate" }, 0);
        P::percent (l, "size", "Size", 45.0f);
        P::number (l, "decay", "Decay", 0.2f, 20.0f, 1.6f, 2.0f, [] (float v) { return String (v, v < 10.0f ? 2 : 1) + " s"; }, "s");
        P::millis (l, "predelay", "Pre-delay", 0.0f, 250.0f, 12.0f, 40.0f);
        P::freq (l, "damping", "HF Damping", 6500.0f, 1000.0f, 20000.0f);
        P::freq (l, "lowcut", "Low Cut", 140.0f, 20.0f, 1000.0f);
        P::percent (l, "diffusion", "Diffusion", 75.0f);
        P::percent (l, "modulation", "Modulation", 30.0f);
        P::percent (l, "width", "Width", 100.0f, 0.0f, 150.0f);
        P::percent (l, "mix", "Mix", 22.0f);
        return l;
    }
    VxVerb() : Processor ("verb", "VX Verb", layout())
    {
        type = raw ("type"); size = raw ("size"); decay = raw ("decay"); pre = raw ("predelay"); damp = raw ("damping");
        lowcut = raw ("lowcut"); diff = raw ("diffusion"); mod = raw ("modulation"); width = raw ("width"); mix = raw ("mix");
        tailSeconds = 8.0f;
        presets = {
            { "Small booth", { { "type", 0 }, { "size", 25 }, { "decay", 0.5f }, { "predelay", 4 }, { "damping", 5500 }, { "mix", 14 } } },
            { "Podcast warmth", { { "type", 0 }, { "size", 40 }, { "decay", 0.8f }, { "predelay", 10 }, { "damping", 4500 }, { "lowcut", 220 }, { "mix", 10 } } },
            { "Vocal plate", { { "type", 2 }, { "size", 55 }, { "decay", 1.9f }, { "predelay", 28 }, { "damping", 9000 }, { "lowcut", 200 }, { "diffusion", 85 }, { "mix", 20 } } },
            { "Big hall", { { "type", 1 }, { "size", 80 }, { "decay", 4.2f }, { "predelay", 35 }, { "damping", 6000 }, { "mix", 26 } } },
            { "Cathedral", { { "type", 1 }, { "size", 100 }, { "decay", 9.0f }, { "predelay", 60 }, { "damping", 4000 }, { "width", 130 }, { "mix", 32 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;
    std::atomic<float> wetLevel { 0.0f };

private:
    std::atomic<float> *type, *size, *decay, *pre, *damp, *lowcut, *diff, *mod, *width, *mix;
    DelayLine preL, preR, fdn[lines];
    Allpass ap[2][4];
    float lp[lines] {};
    Smooth len[lines], wetS, dryS;
    Svf hp; SvfState hpSt[2]; float lastHp = -1.0f;
    float ls[lines] {}, lc[lines] {};   // per-line LFO phasors (sin, cos), rotated each sample
    float gkPrev[lines] {}; bool gkFresh = true;   // last block's loop gains: a DECAY change glides across the block (no zipper)
    float lastSizeKey = -1.0f;

    static constexpr float baseMs[lines] = { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.1f, 73.1f };
    static constexpr int apBase[4] = { 142, 107, 379, 277 };

    float scaleFor (int t, float sz) const { const float base = t == 1 ? 1.25f : t == 2 ? 0.85f : 0.55f; return base * (0.4f + 1.2f * sz); }

    void prepare() override
    {
        const double maxScale = 1.25 * 1.6;
        for (int i = 0; i < lines; ++i) fdn[i].allocate ((int) (baseMs[i] * 0.001 * sampleRate * maxScale) + 64);
        preL.allocate ((int) (0.26 * sampleRate)); preR.allocate ((int) (0.26 * sampleRate));
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < 4; ++k)
            {
                ap[c][k].d.allocate ((int) (apBase[k] * 2.0 * sampleRate / 48000.0) + 8);
                ap[c][k].len = jmax (1, (int) (apBase[k] * (c == 0 ? 1.0 : 1.11) * sampleRate / 48000.0));
            }
        for (auto& s : len) s.setTime (120.0f, sampleRate);
        lastSizeKey = -1.0f; lastHp = -1.0f;
        wetS.setTime (20.0f, sampleRate); dryS.setTime (20.0f, sampleRate);
        float d, w; mixGains (mix->load() * 0.01f, d, w); dryS.reset (d); wetS.reset (w);
        onReset();
    }
    void onReset() override
    {
        for (auto& f : fdn) f.clear();
        preL.clear(); preR.clear();
        for (auto& c : ap) for (auto& a : c) a.d.clear();
        std::fill (std::begin (lp), std::end (lp), 0.0f);
        hpSt[0].reset(); hpSt[1].reset();
        gkFresh = true;
    }

    void process (float* const* ch, int numCh, int n) override
    {
        const int t = (int) type->load();
        const float sc = scaleFor (t, size->load() * 0.01f);
        const float key = sc * 10.0f + (float) t;
        if (key != lastSizeKey)
        {
            const bool first = lastSizeKey < 0.0f;
            for (int i = 0; i < lines; ++i)
            {
                len[i].target = jlimit (8.0f, (float) fdn[i].mask - 40.0f, (float) (baseMs[i] * 0.001 * sampleRate * sc));
                if (first) len[i].reset (len[i].target);
            }
            lastSizeKey = key;
        }
        if (lowcut->load() != lastHp) { lastHp = lowcut->load(); hp = Svf::make (FType::LowCut, sampleRate, lastHp, 0.707, 0.0); }
        const float rt = decay->load();
        const float dampC = (float) std::exp (-MathConstants<double>::twoPi * damp->load() / sampleRate);
        const float g = jlimit (0.0f, 0.95f, diff->load() * 0.01f * (t == 2 ? 0.75f : 0.65f));
        const float depth = mod->load() * 0.01f * (float) (sampleRate / 48000.0) * 9.0f;
        const int preN = jlimit (0, preL.mask - 4, (int) (pre->load() * 0.001 * sampleRate));
        const float w = width->load() * 0.01f;
        float dg, wg; mixGains (mix->load() * 0.01f, dg, wg);
        dryS.target = dg; wetS.target = wg;
        float gk[lines], rs[lines], rcos[lines];
        for (int k = 0; k < lines; ++k)
        {
            // decay: the gain that makes this line fall 60 dB in `rt` seconds (damping makes the highs fall faster)
            gk[k] = std::pow (10.0f, -3.0f * len[k].cur / (rt * (float) sampleRate));
            const double om = MathConstants<double>::twoPi * (0.45 + 0.11 * k) / sampleRate;
            rs[k] = (float) std::sin (om); rcos[k] = (float) std::cos (om);
            const float mag = std::sqrt (ls[k] * ls[k] + lc[k] * lc[k]);
            if (mag < 0.5f) { ls[k] = std::sin (k * 0.9f); lc[k] = std::cos (k * 0.9f); }
            else { ls[k] /= mag; lc[k] /= mag; }
        }
        if (gkFresh) { std::copy (gk, gk + lines, gkPrev); gkFresh = false; }
        float gkStep[lines];
        for (int k = 0; k < lines; ++k) gkStep[k] = (gk[k] - gkPrev[k]) / (float) jmax (1, n);
        float wetPk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float xl = ch[0][i], xr = numCh > 1 ? ch[1][i] : xl;
            preL.push (xl); preR.push (xr);
            float il = preL.tap (preN), ir = preR.tap (preN);
            for (int k = 0; k < 4; ++k) { il = ap[0][k].run (il, g); ir = ap[1][k].run (ir, g); }
            float o[lines], sum = 0.0f;
            for (int k = 0; k < lines; ++k)
            {
                const float L = len[k].next();
                const float s0 = ls[k];
                ls[k] = s0 * rcos[k] + lc[k] * rs[k];
                lc[k] = lc[k] * rcos[k] - s0 * rs[k];
                float v = fdn[k].linear (jmax (1.0f, L + depth * ls[k]));
                lp[k] = v + (lp[k] - v) * dampC;
                gkPrev[k] += gkStep[k];
                v = lp[k] * gkPrev[k];
                o[k] = v; sum += v;
            }
            const float hh = sum * (2.0f / lines);   // Householder reflection: energy-preserving mix
            float yl = 0.0f, yr = 0.0f;
            for (int k = 0; k < lines; ++k)
            {
                const float in = (k & 1) ? ir : il;
                fdn[k].push (o[k] - hh + in * 0.6f);
                if (k & 1) yr += (k & 2 ? -o[k] : o[k]); else yl += (k & 2 ? -o[k] : o[k]);
            }
            yl *= 0.5f; yr *= 0.5f;
            yl = hpSt[0].run (hp, yl); yr = hpSt[1].run (hp, yr);
            const float mid = 0.5f * (yl + yr), side = 0.5f * (yl - yr) * w;
            yl = mid + side; yr = mid - side;
            const float d = dryS.next(), wv = wetS.next();
            wetPk = std::max (wetPk, std::abs (yl) + std::abs (yr));
            if (numCh > 1) { ch[0][i] = xl * d + yl * wv; ch[1][i] = xr * d + yr * wv; }
            else ch[0][i] = xl * d + 0.5f * (yl + yr) * wv;
        }
        std::copy (gk, gk + lines, gkPrev);
        if (wetPk > wetLevel.load()) wetLevel.store (wetPk);
    }
};
constexpr float VxVerb::baseMs[];
constexpr int VxVerb::apBase[];

//==============================================================================
class VxEcho : public Processor
{
public:
    static const StringArray& notes() { static StringArray n { "1/32", "1/16T", "1/16", "1/16D", "1/8T", "1/8", "1/8D", "1/4T", "1/4", "1/4D", "1/2", "1/2D", "1/1" }; return n; }
    static float noteBeats (int i) { static const float b[] = { 0.125f, 1.0f / 6.0f, 0.25f, 0.375f, 1.0f / 3.0f, 0.5f, 0.75f, 2.0f / 3.0f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f }; return b[jlimit (0, 12, i)]; }
    static P::Layout layout()
    {
        P::Layout l;
        P::toggle (l, "sync", "Tempo Sync", false);
        P::millis (l, "time", "Time", 1.0f, 2000.0f, 320.0f, 300.0f);
        P::choice (l, "note", "Note", notes(), 5);
        P::percent (l, "feedback", "Feedback", 38.0f);
        P::choice (l, "mode", "Mode", { "Mono", "Stereo", "Ping-Pong" }, 2);
        P::percent (l, "spread", "Spread", 30.0f);
        P::freq (l, "lowcut", "Low Cut", 180.0f, 20.0f, 2000.0f);
        P::freq (l, "highcut", "High Cut", 6500.0f, 1000.0f, 20000.0f);
        P::percent (l, "drive", "Tape Drive", 15.0f);
        P::percent (l, "wow", "Wow", 10.0f);
        P::percent (l, "duck", "Ducking", 0.0f);
        P::percent (l, "mix", "Mix", 25.0f);
        return l;
    }
    VxEcho() : Processor ("echo", "VX Echo", layout())
    {
        sync = raw ("sync"); time = raw ("time"); note = raw ("note"); fb = raw ("feedback"); mode = raw ("mode"); spread = raw ("spread");
        lowcut = raw ("lowcut"); highcut = raw ("highcut"); drive = raw ("drive"); wow = raw ("wow"); duck = raw ("duck"); mix = raw ("mix");
        tailSeconds = 6.0f;
        presets = {
            { "Slapback", { { "time", 95 }, { "feedback", 10 }, { "mode", 0 }, { "highcut", 5000 }, { "mix", 22 } } },
            { "Ping-pong eighths", { { "sync", 1 }, { "note", 5 }, { "feedback", 40 }, { "mode", 2 }, { "mix", 24 } } },
            { "Talk-over echo", { { "time", 280 }, { "feedback", 30 }, { "mode", 1 }, { "duck", 70 }, { "mix", 30 } } },
            { "Dub tape", { { "sync", 1 }, { "note", 6 }, { "feedback", 68 }, { "mode", 2 }, { "lowcut", 300 }, { "highcut", 2800 }, { "drive", 55 }, { "wow", 35 }, { "mix", 32 } } },
            { "Radio tail", { { "time", 420 }, { "feedback", 45 }, { "mode", 1 }, { "lowcut", 600 }, { "highcut", 3000 }, { "mix", 18 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;
    float delayMs() const
    {
        if (sync->load() > 0.5f) return jlimit (1.0f, 2400.0f, (float) (60000.0 / jmax (20.0, hostBpm.load()) * noteBeats ((int) note->load())));
        return time->load();
    }
    std::atomic<float> wetLevel { 0.0f };

private:
    std::atomic<float> *sync, *time, *note, *fb, *mode, *spread, *lowcut, *highcut, *drive, *wow, *duck, *mix;
    DelayLine dl[2];
    Smooth dt[2], dryS, wetS;
    Svf hp, lp; SvfState hpSt[2], lpSt[2]; float lastHp = -1, lastLp = -1;
    float duckEnv = 0.0f;
    double wowPh = 0.0;
    float fPrev = -1.0f;   // last block's feedback: a FEEDBACK change glides across the block (no zipper)

    void prepare() override
    {
        for (auto& d : dl) d.allocate ((int) (2.6 * sampleRate));
        const float ms = delayMs();
        for (auto& s : dt) { s.setTime (90.0f, sampleRate); s.reset ((float) (ms * 0.001 * sampleRate)); }
        dryS.setTime (20.0f, sampleRate); wetS.setTime (20.0f, sampleRate);
        float d, w; mixGains (mix->load() * 0.01f, d, w); dryS.reset (d); wetS.reset (w);
        lastHp = lastLp = -1;
        onReset();
    }
    void onReset() override { for (auto& d : dl) d.clear(); for (auto& s : hpSt) s.reset(); for (auto& s : lpSt) s.reset(); duckEnv = 0.0f; fPrev = -1.0f; }

    void process (float* const* ch, int numCh, int n) override
    {
        if (lowcut->load() != lastHp) { lastHp = lowcut->load(); hp = Svf::make (FType::LowCut, sampleRate, lastHp, 0.707, 0.0); }
        if (highcut->load() != lastLp) { lastLp = highcut->load(); lp = Svf::make (FType::HighCut, sampleRate, lastLp, 0.707, 0.0); }
        const int md = (int) mode->load();
        const float base = (float) (delayMs() * 0.001 * sampleRate);
        const float sp = md == 1 ? spread->load() * 0.01f * 0.25f : 0.0f;
        const float maxD = (float) dl[0].mask - 8.0f;
        dt[0].target = jlimit (2.0f, maxD, base * (1.0f - sp));
        dt[1].target = jlimit (2.0f, maxD, base * (1.0f + sp));
        const float fTarget = jmin (0.98f, fb->load() * 0.01f * 1.02f);
        if (fPrev < 0.0f) fPrev = fTarget;
        const float fStep = (fTarget - fPrev) / (float) jmax (1, n);
        float f = fPrev;
        const float dr = drive->load() * 0.01f;
        const float k = 1.0f + dr * 4.0f;
        const float wowDepth = wow->load() * 0.01f * (float) (sampleRate * 0.0025);
        const double wowInc = MathConstants<double>::twoPi * 0.55 / sampleRate;
        const float dk = duck->load() * 0.01f;
        const float duckA = msCoef (5.0f, sampleRate), duckR = msCoef (250.0f, sampleRate);
        float dg, wg; mixGains (mix->load() * 0.01f, dg, wg);
        dryS.target = dg; wetS.target = wg;
        float wetPk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float xl = ch[0][i], xr = numCh > 1 ? ch[1][i] : xl;
            f += fStep;
            wowPh += wowInc; if (wowPh > MathConstants<double>::twoPi) wowPh -= MathConstants<double>::twoPi;
            const float wv = wowDepth * (float) (std::sin (wowPh) + 0.3 * std::sin (wowPh * 3.7 + 1.0));
            const float d0 = dt[0].next() + wv, d1 = dt[1].next() + wv;
            float ol = dl[0].cubic (jmax (1.0f, d0)), orr = dl[1].cubic (jmax (1.0f, d1));
            auto colour = [&] (float x, int c)
            {
                x = lpSt[c].run (lp, hpSt[c].run (hp, x));
                if (dr > 0.001f) x = std::tanh (x * k) / k;
                return x;
            };
            float inL, inR;
            const float mono = 0.5f * (xl + xr);
            if (md == 0) { inL = mono + f * colour (ol, 0); inR = 0.0f; orr = ol; }
            else if (md == 1) { inL = xl + f * colour (ol, 0); inR = xr + f * colour (orr, 1); }
            else { inL = mono + f * colour (orr, 1); inR = f * colour (ol, 0); }   // ping-pong: L feeds R feeds L
            dl[0].push (inL); dl[1].push (md == 0 ? 0.0f : inR);
            // ducking: the echoes get out of the way while you talk
            const float a = std::abs (mono);
            duckEnv = a + (duckEnv - a) * (a > duckEnv ? duckA : duckR);
            const float dgain = 1.0f / (1.0f + dk * 12.0f * duckEnv);
            const float d = dryS.next(), w = wetS.next() * dgain;
            wetPk = std::max (wetPk, std::abs (ol) + std::abs (orr));
            if (numCh > 1) { ch[0][i] = xl * d + ol * w; ch[1][i] = xr * d + orr * w; }
            else ch[0][i] = xl * d + 0.5f * (ol + orr) * w;
        }
        fPrev = fTarget;
        if (wetPk > wetLevel.load()) wetLevel.store (wetPk);
    }
};

//==============================================================================
// Reverb decay display: the energy envelope (pre-delay, build-up, decay to -60 dB) and how much faster the highs die.
class DecayView : public Component
{
public:
    DecayView (VxVerb& p) : verb (p) {}
    float scale = 1.0f, live = 0.0f;
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = full.reduced (8.0f * scale, 10.0f * scale);
        const float pre = verb.value ("predelay") * 0.001f, rt = verb.value ("decay");
        const float span = jmax (1.0f, (pre + rt) * 1.25f);
        auto X = [&] (float s) { return r.getX() + r.getWidth() * s / span; };
        auto Y = [&] (float db) { return jmap (db, -66.0f, 3.0f, r.getBottom(), r.getY()); };
        for (float db : { 0.0f, -20.0f, -40.0f, -60.0f })
        {
            g.setColour (ui::gridColour (db == 0.0f ? 2.0f : 1.0f)); g.drawHorizontalLine (roundToInt (Y (db)), r.getX(), r.getRight());
            ui::gridLabel (g, String ((int) db) + " dB", { r.getRight() - 46.0f * scale, Y (db) - 12.0f * scale, 44.0f * scale, 10.0f * scale }, Justification::centredRight, 9.0f * scale);
        }
        const float stepS = span > 8 ? 2.0f : span > 3 ? 0.5f : 0.25f;
        for (float s = 0; s <= span; s += stepS)
        {
            g.setColour (ui::gridColour (0.8f)); g.drawVerticalLine (roundToInt (X (s)), r.getY(), r.getBottom());
            ui::gridLabel (g, String (s, stepS < 1 ? 2 : 0) + " s", { X (s) + 3.0f, r.getBottom() - 11.0f * scale, 50.0f, 10.0f * scale }, Justification::centredLeft, 9.0f * scale);
        }
        // HF decay: damping shortens the top end's decay
        const float dampHz = verb.value ("damping");
        const float hfRt = rt * jlimit (0.15f, 1.0f, std::pow (dampHz / 20000.0f, 0.55f));
        const float diff = verb.value ("diffusion") * 0.01f;
        auto envelope = [&] (float rtx)
        {
            Path p;
            p.startNewSubPath (X (0), Y (-66.0f));
            p.lineTo (X (pre), Y (-66.0f));
            const float build = 0.015f + 0.06f * diff;
            p.lineTo (X (pre + build), Y (0.0f));
            for (int i = 1; i <= 60; ++i)
            {
                const float t = rtx * 1.1f * (float) i / 60.0f;
                p.lineTo (X (pre + build + t), Y (jmax (-66.0f, -60.0f * t / rtx)));
            }
            p.lineTo (X (pre + build + rtx * 1.1f), Y (-66.0f));
            return p;
        };
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.toNearestInt());
        auto main = envelope (rt);
        g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.35f + live * 0.25f), 0.0f, r.getY(), Theme::accent.withAlpha (0.04f), 0.0f, r.getBottom(), false));
        g.fillPath (main);
        g.setColour (Theme::accent.brighter (0.25f));
        g.strokePath (main, PathStrokeType (1.6f * scale));
        auto hf = envelope (hfRt);
        g.setColour (Theme::accent2.withAlpha (0.85f));
        Path dashed; const float dash[] = { 5.0f * scale, 3.0f * scale };
        PathStrokeType (1.3f * scale).createDashedStroke (dashed, hf, dash, 2);
        g.fillPath (dashed);
        // early reflections: little ticks after the pre-delay
        Random rnd (7);
        for (int i = 0; i < 9; ++i)
        {
            const float t = pre + 0.004f + rnd.nextFloat() * (0.02f + 0.05f * verb.value ("size") * 0.01f);
            const float h = 0.35f + rnd.nextFloat() * 0.5f;
            g.setColour (Theme::text.withAlpha (0.35f));
            g.drawVerticalLine (roundToInt (X (t)), Y (-66.0f + 30.0f * h), Y (-66.0f));
        }
        ui::gridLabel (g, "RT60  " + String (rt, 2) + " s", { r.getX() + 4.0f, r.getY() + 2.0f, 200.0f, 12.0f * scale }, Justification::centredLeft, 10.5f * scale);
        g.setColour (Theme::accent2.withAlpha (0.8f));
        g.setFont (Style::font (9.5f * scale, true));
        g.drawText ("HF  " + String (hfRt, 2) + " s", Rectangle<float> (r.getX() + 4.0f, r.getY() + 15.0f * scale, 200.0f, 12.0f * scale), Justification::centredLeft);
        ui::glassGlare (g, full);
    }
private:
    VxVerb& verb;
};

class VxVerbEditor : public ui::Editor
{
public:
    VxVerbEditor (VxVerb& p) : Editor (p, 860, 500), verb (p), view (p), type (p.apvts, "type", { "ROOM", "HALL", "PLATE" }),
        size (p.apvts, "size", "Size"), decay (p.apvts, "decay", "Decay", Theme::accent2), pre (p.apvts, "predelay", "Pre-delay"),
        damp (p.apvts, "damping", "HF Damp"), low (p.apvts, "lowcut", "Low Cut"), diff (p.apvts, "diffusion", "Diffusion"),
        mod (p.apvts, "modulation", "Modulation"), width (p.apvts, "width", "Width"), mix (p.apvts, "mix", "Mix")
    {
        out.caption = "WET"; out.range = 48.0f;
        addAndMakeVisible (view); addAndMakeVisible (type); addAndMakeVisible (out);
        for (auto* k : { &size, &decay, &pre, &damp, &low, &diff, &mod, &width, &mix }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        view.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        out.setBounds (r.removeFromRight (roundToInt (24.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        type.setBounds (r.removeFromTop (roundToInt (26.0f * s)).removeFromLeft (roundToInt (240.0f * s)));
        r.removeFromTop (roundToInt (8.0f * s));
        view.setBounds (r);
        knobPanel = knobs;
        ui::layoutRow (knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s)), { &size, &decay, &pre, &damp, &low, &diff, &mod, &width, &mix }, roundToInt (2.0f * s));
    }
    void paintBody (Graphics& g) override { section (g, knobPanel, "REVERB"); }
    void tick() override
    {
        const float w = verb.wetLevel.exchange (0.0f);
        out.set (gainToDb (w));
        view.live = view.live * 0.85f + jmin (1.0f, w * 2.0f) * 0.15f;
        view.repaint();
    }
private:
    VxVerb& verb;
    DecayView view;
    ui::Segments type; ui::Meter out;
    ui::Knob size, decay, pre, damp, low, diff, mod, width, mix;
    Rectangle<int> knobPanel;
};

// Echo taps: each repeat as a bar at its time, left (teal) / right (amber), falling with the feedback.
class TapView : public Component
{
public:
    TapView (VxEcho& p) : echo (p) {}
    float scale = 1.0f, live = 0.0f;
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = full.reduced (10.0f * scale, 12.0f * scale);
        const float ms = echo.delayMs();
        const int md = (int) echo.value ("mode");
        const float f = jmin (0.98f, echo.value ("feedback") * 0.01f * 1.02f);
        const float span = ms * 9.0f;
        auto X = [&] (float t) { return r.getX() + r.getWidth() * t / span; };
        auto Y = [&] (float db) { return jmap (jmax (-48.0f, db), -48.0f, 0.0f, r.getBottom(), r.getY()); };
        for (float db : { 0.0f, -12.0f, -24.0f, -36.0f })
        {
            g.setColour (ui::gridColour (db == 0 ? 2.0f : 1.0f)); g.drawHorizontalLine (roundToInt (Y (db)), r.getX(), r.getRight());
            ui::gridLabel (g, String ((int) db), { r.getRight() - 30.0f * scale, Y (db) - 11.0f * scale, 28.0f * scale, 10.0f * scale }, Justification::centredRight, 9.0f * scale);
        }
        // the dry hit
        g.setColour (Theme::text.withAlpha (0.55f));
        g.fillRect (Rectangle<float> (X (0) - 1.5f * scale, Y (0), 3.0f * scale, r.getBottom() - Y (0)));
        const float sp = md == 1 ? echo.value ("spread") * 0.01f * 0.25f : 0.0f;
        const float barW = jlimit (3.0f, 14.0f, r.getWidth() / 40.0f);
        for (int k = 1; k <= 8; ++k)
        {
            const float lvl = gainToDb (std::pow (jmax (1.0e-4f, f), (float) (k - 1)));
            auto bar = [&] (float t, Colour c)
            {
                auto b = Rectangle<float> (X (t) - barW * 0.5f, Y (lvl), barW, r.getBottom() - Y (lvl));
                g.setGradientFill (ColourGradient (c.withAlpha (0.9f), 0.0f, b.getY(), c.withAlpha (0.15f), 0.0f, b.getBottom(), false));
                g.fillRect (b);
                g.setColour (c.brighter (0.4f)); g.fillRect (b.withHeight (2.0f * scale));
            };
            if (md == 0) bar (ms * k, Theme::accent);
            else if (md == 1) { bar (ms * k * (1.0f - sp) - barW * 0.3f * span / r.getWidth(), Theme::accent); bar (ms * k * (1.0f + sp) + barW * 0.3f * span / r.getWidth(), Theme::accent2); }
            else bar (ms * k, (k & 1) ? Theme::accent : Theme::accent2);
        }
        String t = echo.value ("sync") > 0.5f ? echo.apvts.getParameter ("note")->getCurrentValueAsText() + "  @ " + String (hostBpm.load(), 1) + " BPM  =  " + P::ms (ms) : P::ms (ms);
        ui::gridLabel (g, "TIME  " + t, { r.getX() + 6.0f, r.getY() + 2.0f, 400.0f, 12.0f * scale }, Justification::centredLeft, 10.5f * scale);
        g.setFont (Style::font (9.5f * scale, true));
        g.setColour (Theme::accent); g.drawText (md == 0 ? "MONO" : "L", Rectangle<float> (r.getX() + 6.0f, r.getY() + 16.0f * scale, 60.0f, 11.0f * scale), Justification::centredLeft);
        if (md != 0) { g.setColour (Theme::accent2); g.drawText ("R", Rectangle<float> (r.getX() + 22.0f * scale, r.getY() + 16.0f * scale, 60.0f, 11.0f * scale), Justification::centredLeft); }
        ui::glassGlare (g, full);
    }
private:
    VxEcho& echo;
};

class VxEchoEditor : public ui::Editor
{
public:
    VxEchoEditor (VxEcho& p) : Editor (p, 900, 500), echo (p), view (p),
        mode (p.apvts, "mode", { "MONO", "STEREO", "PING-PONG" }), sync (p.apvts, "sync", "SYNC", Theme::accent2), note (p.apvts, "note"),
        time (p.apvts, "time", "Time", Theme::accent2), fb (p.apvts, "feedback", "Feedback"), spread (p.apvts, "spread", "Spread"),
        low (p.apvts, "lowcut", "Low Cut"), high (p.apvts, "highcut", "High Cut"), drive (p.apvts, "drive", "Tape Drive"),
        wow (p.apvts, "wow", "Wow"), duck (p.apvts, "duck", "Ducking"), mix (p.apvts, "mix", "Mix")
    {
        sync.setTooltip ("Sync the time to the project tempo (note value)");
        duck.slider.setTooltip ("Ducking: the echoes get quieter while you talk and come back in the gaps");
        out.caption = "WET"; out.range = 48.0f;
        addAndMakeVisible (view); addAndMakeVisible (mode); addAndMakeVisible (sync); addAndMakeVisible (note); addAndMakeVisible (out);
        for (auto* k : { &time, &fb, &spread, &low, &high, &drive, &wow, &duck, &mix }) addKnob (*k);
        finishSetup();
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        view.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        out.setBounds (r.removeFromRight (roundToInt (24.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        auto top = r.removeFromTop (roundToInt (26.0f * s));
        mode.setBounds (top.removeFromLeft (roundToInt (300.0f * s)));
        top.removeFromLeft (roundToInt (14.0f * s));
        sync.setBounds (top.removeFromLeft (roundToInt (64.0f * s)));
        top.removeFromLeft (roundToInt (4.0f * s));
        note.setBounds (top.removeFromLeft (roundToInt (90.0f * s)));
        r.removeFromTop (roundToInt (8.0f * s));
        view.setBounds (r);
        knobPanel = knobs;
        ui::layoutRow (knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s)), { &time, &fb, &spread, &low, &high, &drive, &wow, &duck, &mix }, roundToInt (2.0f * s));
    }
    void paintBody (Graphics& g) override { section (g, knobPanel, "DELAY"); }
    void tick() override
    {
        const bool synced = echo.value ("sync") > 0.5f;
        time.setAlpha (synced ? 0.35f : 1.0f); note.setAlpha (synced ? 1.0f : 0.45f);
        spread.setAlpha ((int) echo.value ("mode") == 1 ? 1.0f : 0.35f);
        out.set (gainToDb (echo.wetLevel.exchange (0.0f)));
        view.repaint();
    }
private:
    VxEcho& echo;
    TapView view;
    ui::Segments mode; ui::Key sync; ui::ChoiceKey note; ui::Meter out;
    ui::Knob time, fb, spread, low, high, drive, wow, duck, mix;
    Rectangle<int> knobPanel;
};

AudioProcessorEditor* VxVerb::createEditor() { return new VxVerbEditor (*this); }
AudioProcessorEditor* VxEcho::createEditor() { return new VxEchoEditor (*this); }
std::unique_ptr<Processor> makeVerb() { return std::make_unique<VxVerb>(); }
std::unique_ptr<Processor> makeEcho() { return std::make_unique<VxEcho>(); }
}
