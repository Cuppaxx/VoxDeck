#include "QuickFx.h"
#include "VxCore.h"

using namespace juce;

namespace QuickFx
{
const char* key (int fx)
{
    static const char* k[] = { "echo", "reverb", "pitch", "pan", "behind" };
    return fx >= 0 && fx < NumEffects ? k[fx] : "?";
}

String label (int fx)
{
    static const char* l[] = { "ECHO", "REVERB", "PITCH", "PAN", "BEHIND" };
    return fx >= 0 && fx < NumEffects ? l[fx] : "?";
}

String blurb (int fx)
{
    switch (fx)
    {
        case Echo:   return "A 300 ms echo. AMOUNT = how loud and how many repeats.";
        case Reverb: return "Reverb. AMOUNT = from a small room to a big hall.";
        case Pitch:  return "Pitch shift in semitones (-12 .. +12). Adds 12 ms of delay (22 ms below -1 st).";
        case Pan:    return "Move your voice left / right (constant-power pan). Stereo all the way to B1: friends with stereo Discord hear it move.";
        case Behind: return "Sounds like you're behind the listener: dulled highs, rear-ear notches, a little room (different on each side), a bit quieter.";
        default:     return {};
    }
}

float minAmount (int fx) { return fx == Pitch ? -12.0f : fx == Pan ? -1.0f : 0.0f; }
float maxAmount (int fx) { return fx == Pitch ? 12.0f : 1.0f; }
float defaultAmount (int fx) { return fx == Pitch ? 5.0f : fx == Pan ? -1.0f : fx == Behind ? 0.6f : 0.5f; }

String amountText (int fx, float a)
{
    if (fx == Pitch) { const int s = roundToInt (a); return s == 0 ? String ("0 st") : (s > 0 ? "+" : "") + String (s) + " st"; }
    if (fx == Pan)
    {
        const int p = roundToInt (std::abs (a) * 100.0f);
        return p == 0 ? String ("C") : (a < 0.0f ? "L " : "R ") + String (p) + "%";
    }
    return String (roundToInt (a * 100.0f)) + "%";
}

//==============================================================================
Settings::Settings()
{
    for (int f = 0; f < NumEffects; ++f) { on[f] = false; amount[f] = defaultAmount (f); }
}

bool Settings::any() const
{
    for (auto& o : on) if (o.load()) return true;
    return false;
}

int Settings::count() const
{
    int c = 0;
    for (auto& o : on) if (o.load()) ++c;
    return c;
}

void Settings::setAmount (int fx, float v)
{
    if (fx < 0 || fx >= NumEffects || ! std::isfinite (v)) return;
    if (fx == Pitch) v = std::round (v);   // whole semitones: what the panel and the actions offer
    amount[fx] = jlimit (minAmount (fx), maxAmount (fx), v);
}

std::unique_ptr<XmlElement> Settings::toXml (bool withKeys) const
{
    auto x = std::make_unique<XmlElement> ("QuickFx");
    for (int f = 0; f < NumEffects; ++f)
    {
        x->setAttribute (key (f), on[f].load());
        x->setAttribute (String (key (f)) + "Amt", (double) amount[f].load());
        if (withKeys && keys[f].isSet()) x->setAttribute (String (key (f)) + "Key", keys[f].serialise());
    }
    if (withKeys && allOffKey.isSet()) x->setAttribute ("allOffKey", allOffKey.serialise());
    return x;
}

void Settings::fromXml (const XmlElement* x, bool withKeys)
{
    if (x == nullptr) return;
    for (int f = 0; f < NumEffects; ++f)
    {
        on[f] = x->getBoolAttribute (key (f), false);
        setAmount (f, (float) x->getDoubleAttribute (String (key (f)) + "Amt", defaultAmount (f)));
        if (withKeys) keys[f] = Hotkey::parse (x->getStringAttribute (String (key (f)) + "Key"));
    }
    if (withKeys) allOffKey = Hotkey::parse (x->getStringAttribute ("allOffKey"));
}

//==============================================================================
namespace
{
    // linear ramp toward a target at a fixed rate per sample: wet / dry, sends, pan position
    struct Lin
    {
        float cur = 0.0f, target = 0.0f, rate = 0.001f;
        inline float next() noexcept
        {
            if (cur < target) cur = std::min (target, cur + rate);
            else if (cur > target) cur = std::max (target, cur - rate);
            return cur;
        }
        bool idle() const noexcept { return cur == 0.0f && target == 0.0f; }
        bool settled() const noexcept { return cur == target; }
    };

    inline void setRaw (vx::Processor& p, const char* id, float v)
    {
        if (auto* a = p.apvts.getRawParameterValue (id)) a->store (v);
    }

    // above 0.9 a hard-panned (boosted) side bends smoothly toward 1.0 instead of clipping
    inline float soft (float v) noexcept
    {
        const float a = std::abs (v);
        if (a <= 0.9f) return v;
        const float s = 0.9f + 0.1f * std::tanh ((a - 0.9f) * 10.0f);
        return v < 0.0f ? -s : s;
    }
}

struct Processor::Impl
{
    explicit Impl (const Settings& s) : set (s) {}
    const Settings& set;
    double sr = 48000.0;
    int maxBlock = 512;
    juce::MidiBuffer midi;

    // ---- PITCH: VX Voice (the PSOLA shifter) with the formant following the pitch (a sine moves by exactly the ratio).
    // Lane 0 = its low-latency mode (12 ms), lane 1 = normal (22 ms): bigger downward shifts need longer grains.
    struct Lane
    {
        std::unique_ptr<vx::Processor> proc;
        juce::AudioBuffer<float> buf;
        Lin gain;
        int prime = 0;
        bool runningNow = false;
    } lanes[2];
    static int laneFor (float semis) { return semis > -1.5f ? 0 : 1; }

    // ---- BEHIND: muffled, a pinna-like dip, less proximity bass, a few early reflections, quieter
    Lin behindMix, bRefl;   // bRefl: the reflections fade in once their delay line holds fresh audio
    int bSince = 0, bMaxTap = 1;
    float bLvl = -1.0f, bReflAmt = 0.0f;   // last block's level / reflection amount: glide across the block
    vx::Svf bLp, bDip[2], bNotch[2], bLow; vx::SvfState bLpS[2], bDipS[2], bNotchS[2], bLowS[2];
    float bAmt = -1.0f, bAmtSm = 0.6f;
    std::vector<float> bRing[2]; int bMask = 0, bW = 0;
    static constexpr int nTaps = 6;
    // early reflections: a different (positive) set on each side = a little room, slightly decorrelated L / R
    static constexpr float tapMs[2][nTaps] = { { 7.3f, 11.9f, 17.1f, 23.3f, 31.7f, 41.9f }, { 8.9f, 13.7f, 19.6f, 26.1f, 29.3f, 44.7f } };
    static constexpr float tapG[nTaps]  = { 0.42f, 0.33f, 0.27f, 0.21f, 0.16f, 0.12f };
    int tapN[2][nTaps] {};

    // ---- ECHO / REVERB: sends into VX Echo / VX Verb (100 % wet), returns added back; tails ring out
    struct Send
    {
        std::unique_ptr<vx::Processor> proc;
        juce::AudioBuffer<float> buf;
        Lin send, ret;
        int quiet = 0;              // samples in a row the return has been silent while the send is closed
        bool runningNow = false;
        float amtSm = 0.5f;
    } echo, verb;

    // ---- PAN (last: the whole voice, tails included, moves)
    Lin pan;

    juce::AudioBuffer<float> dry;   // the input, for the pitch crossfade
    std::atomic<float> blockMs { 0.0f };
    std::atomic<int> pitchLatency { 0 };

    void prepare (double rate, int bs)
    {
        sr = rate > 0.0 ? rate : 48000.0;
        maxBlock = jmax (32, bs);
        const float gainRate = (float) (1.0 / (Processor::rampMs * 0.001 * sr));
        for (int l = 0; l < 2; ++l)
        {
            auto& ln = lanes[l];
            if (ln.proc == nullptr) ln.proc = vx::makeVoice();
            setRaw (*ln.proc, "lowlatency", l == 0 ? 1.0f : 0.0f);
            setRaw (*ln.proc, "mix", 100.0f);
            setRaw (*ln.proc, "output", 0.0f);
            setRaw (*ln.proc, "pitch", set.amount[Pitch].load());
            setRaw (*ln.proc, "formant", set.amount[Pitch].load());
            ln.proc->prepareToPlay (sr, maxBlock);
            ln.buf.setSize (2, maxBlock);
            ln.buf.clear();
            {   // one silent block now: the shifter sets itself up (and reports its latency) here, not on the audio thread
                AudioBuffer<float> view (ln.buf.getArrayOfWritePointers(), 2, jmin (maxBlock, 64));
                ln.proc->processBlock (view, midi);
            }
            ln.gain = {}; ln.gain.rate = gainRate;
            ln.prime = 0; ln.runningNow = false;
        }
        if (echo.proc == nullptr) echo.proc = vx::makeEcho();
        if (verb.proc == nullptr) verb.proc = vx::makeVerb();
        {
            auto& e = *echo.proc;
            setRaw (e, "sync", 0.0f); setRaw (e, "time", (float) Processor::echoMs); setRaw (e, "mode", 0.0f);   // mono: identical on both sides
            setRaw (e, "lowcut", 150.0f); setRaw (e, "highcut", 5500.0f); setRaw (e, "drive", 0.0f); setRaw (e, "wow", 0.0f);
            setRaw (e, "duck", 0.0f); setRaw (e, "mix", 100.0f);
            auto& v = *verb.proc;
            setRaw (v, "type", 1.0f); setRaw (v, "predelay", 14.0f); setRaw (v, "damping", 6000.0f); setRaw (v, "lowcut", 160.0f);   // pre-delay fixed: a moving one would jump
            setRaw (v, "diffusion", 75.0f); setRaw (v, "modulation", 25.0f); setRaw (v, "width", 100.0f); setRaw (v, "mix", 100.0f);
        }
        for (auto* s : { &echo, &verb })
        {
            s->amtSm = set.amount[s == &echo ? Echo : Reverb].load();
            mapSend (*s, s == &echo);
            s->proc->prepareToPlay (sr, maxBlock);
            s->buf.setSize (2, maxBlock);
            s->send = {}; s->send.rate = gainRate;
            s->ret = {}; s->ret.rate = (float) (1.0 / (0.05 * sr));
            s->ret.cur = s->ret.target = returnGain (s == &echo, s->amtSm);
            s->quiet = 0; s->runningNow = false;
        }
        behindMix = {}; behindMix.rate = gainRate;
        bRefl = {}; bRefl.rate = gainRate; bSince = 0;
        {
            int len = 1; while (len < (int) (0.05 * sr) + 8) len <<= 1;
            for (auto& r : bRing) r.assign ((size_t) len, 0.0f);
            bMask = len - 1; bW = 0;
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < nTaps; ++k) { tapN[c][k] = jlimit (1, bMask - 1, (int) std::round (tapMs[c][k] * 0.001 * sr)); bMaxTap = jmax (bMaxTap, tapN[c][k]); }
        }
        bAmt = -1.0f; bAmtSm = set.amount[Behind].load();
        for (int c = 0; c < 2; ++c) { bLpS[c].reset(); bDipS[c].reset(); bNotchS[c].reset(); bLowS[c].reset(); }
        pan = {}; pan.rate = (float) (2.0 / (0.05 * sr));   // a full L <-> R swing in 50 ms
        dry.setSize (2, maxBlock);
        midi.ensureSize (16);
    }

    static float returnGain (bool isEcho, float a) { return isEcho ? 0.45f + 0.35f * a : 0.30f + 0.45f * a; }

    void mapSend (Send& s, bool isEcho)
    {
        const float a = s.amtSm;
        if (isEcho) setRaw (*s.proc, "feedback", 20.0f + 45.0f * a);   // 20 .. 65 %: 2 .. 6 audible repeats
        else
        {
            setRaw (*s.proc, "size", 25.0f + 65.0f * a);               // room .. hall
            setRaw (*s.proc, "decay", 0.45f + 3.3f * a * a + 0.25f * a);
        }
    }

    void updateBehind (float a)
    {
        if (std::abs (a - bAmt) < 1.0e-4f) return;
        bAmt = a;
        // sources behind the head: no pinna presence (a dip around 3 kHz), rear-pinna notches up high, duller top end.
        // Slightly different on each ear, so it doesn't sit dead-centre "inside your head".
        bLp = vx::Svf::make (vx::FType::HighCut, sr, jmin (0.45 * sr, 7000.0 * std::pow (2600.0 / 7000.0, (double) a)), 0.707, 0.0);
        for (int c = 0; c < 2; ++c)
        {
            bDip[c] = vx::Svf::make (vx::FType::Bell, sr, c == 0 ? 2900.0 : 3400.0, 1.3, -(5.0 + 5.0 * a));
            bNotch[c] = vx::Svf::make (vx::FType::Bell, sr, jmin (0.45 * sr, c == 0 ? 8000.0 : 9300.0), 3.0, -(8.0 + 6.0 * a));
        }
        bLow = vx::Svf::make (vx::FType::LowShelf, sr, 220.0, 0.707, -(1.0 + 3.0 * a));
    }

    bool running() const
    {
        for (auto& l : lanes) if (l.runningNow) return true;
        return ! behindMix.idle() || echo.runningNow || verb.runningNow || ! pan.idle();
    }

    void process (AudioBuffer<float>& b, int n)
    {
        const bool onP = set.on[Pitch].load(), onB = set.on[Behind].load(), onE = set.on[Echo].load(),
                   onR = set.on[Reverb].load(), onPan = set.on[Pan].load();
        if (! (onP || onB || onE || onR || onPan) && ! running()) { blockMs = 0.0f; pitchLatency = 0; return; }   // bit-identical
        if (n > maxBlock || b.getNumChannels() < 2) return;
        const auto t0 = Time::getHighResolutionTicks();
        float* L = b.getWritePointer (0);
        float* R = b.getWritePointer (1);
        const float kBlock = 1.0f - std::exp (-(float) n / (float) (0.03 * sr));   // per-block smoothing of AMOUNTs

        // ---- PITCH (insert: dry -> wet crossfade; a lane primes silently for its latency before it fades in)
        {
            const float semis = set.amount[Pitch].load();
            const int want = onP ? laneFor (semis) : -1;
            for (int l = 0; l < 2; ++l)
            {
                auto& ln = lanes[l];
                if (l == want && ! ln.runningNow)
                {
                    ln.runningNow = true;
                    ln.prime = ln.proc->getLatencySamples() * 3 + 256;   // its delay line still holds old audio: flush it unheard
                    ln.gain.cur = ln.gain.target = 0.0f;
                }
            }
            const bool newPriming = want >= 0 && lanes[want].prime > 0;
            for (int l = 0; l < 2; ++l)
            {
                auto& ln = lanes[l];
                if (! ln.runningNow) continue;
                if (l == want) ln.gain.target = ln.prime > 0 ? 0.0f : 1.0f;
                else ln.gain.target = (newPriming && ln.gain.cur > 0.0f) ? 1.0f : 0.0f;   // hold the old lane until the new one is ready
            }
            bool anyLane = false;
            for (auto& ln : lanes) anyLane |= ln.runningNow;
            if (anyLane)
            {
                for (int c = 0; c < 2; ++c) dry.copyFrom (c, 0, b, c, 0, n);
                for (int l = 0; l < 2; ++l)
                {
                    auto& ln = lanes[l];
                    if (! ln.runningNow) continue;
                    setRaw (*ln.proc, "pitch", semis);
                    setRaw (*ln.proc, "formant", semis);   // formant follows: a plain pitch shift (sines land exactly)
                    for (int c = 0; c < 2; ++c) ln.buf.copyFrom (c, 0, b, c, 0, n);
                    AudioBuffer<float> view (ln.buf.getArrayOfWritePointers(), 2, n);
                    ln.proc->processBlock (view, midi);
                }
                float* wl[2] = { lanes[0].buf.getWritePointer (0), lanes[1].buf.getWritePointer (0) };
                float* wr[2] = { lanes[0].buf.getWritePointer (1), lanes[1].buf.getWritePointer (1) };
                const float* dl = dry.getReadPointer (0);
                const float* dr = dry.getReadPointer (1);
                const bool r0 = lanes[0].runningNow, r1 = lanes[1].runningNow;
                for (int i = 0; i < n; ++i)
                {
                    const float g0 = r0 ? lanes[0].gain.next() : 0.0f, g1 = r1 ? lanes[1].gain.next() : 0.0f;
                    const float gd = jmax (0.0f, 1.0f - g0 - g1);
                    float l = dl[i] * gd, r = dr[i] * gd;
                    if (r0) { l += wl[0][i] * g0; r += wr[0][i] * g0; }
                    if (r1) { l += wl[1][i] * g1; r += wr[1][i] * g1; }
                    L[i] = l; R[i] = r;
                }
                for (int l = 0; l < 2; ++l)
                {
                    auto& ln = lanes[l];
                    if (! ln.runningNow) continue;
                    ln.prime = jmax (0, ln.prime - n);
                    if (l != want && ln.gain.idle()) ln.runningNow = false;
                }
            }
            int lat = 0;
            for (int l = 0; l < 2; ++l) if (lanes[l].runningNow && lanes[l].gain.target > 0.0f) lat = jmax (lat, lanes[l].proc->getLatencySamples());
            pitchLatency = lat;
        }

        // ---- BEHIND (insert)
        behindMix.target = onB ? 1.0f : 0.0f;
        if (! behindMix.idle())
        {
            if (behindMix.cur == 0.0f)   // engaging from rest: no stale state
            {
                for (auto& r : bRing) std::fill (r.begin(), r.end(), 0.0f);
                bRefl.cur = bRefl.target = 0.0f; bSince = 0;
                for (int c = 0; c < 2; ++c) { bLpS[c].reset(); bDipS[c].reset(); bNotchS[c].reset(); bLowS[c].reset(); }
            }
            // AMOUNT glides in 32-sample steps (filters re-tuned each step, level / room glide per sample): no zipper
            const float target = set.amount[Behind].load();
            const float kChunk = 1.0f - std::exp (-32.0f / (float) (0.03 * sr));
            float* ch[2] = { L, R };
            for (int i0 = 0; i0 < n; i0 += 32)
            {
                const int m = jmin (32, n - i0);
                bAmtSm += (target - bAmtSm) * kChunk;
                updateBehind (bAmtSm);
                const float lvlT = vx::dbToGain (-(2.5f + 5.5f * bAmt)), reflT = 0.45f + 0.4f * bAmt;
                if (bLvl < 0.0f) { bLvl = lvlT; bReflAmt = reflT; }
                const float lvlStep = (lvlT - bLvl) / (float) m, reflStep = (reflT - bReflAmt) / (float) m;
                for (int i = i0; i < i0 + m; ++i)
                {
                    const float g = behindMix.next();
                    if (bSince <= bMaxTap) ++bSince;
                    bRefl.target = bSince > bMaxTap ? 1.0f : 0.0f;
                    const float rg = bRefl.next();
                    bLvl += lvlStep; bReflAmt += reflStep;
                    const float lvl = bLvl, rgain = rg * bReflAmt;
                    for (int c = 0; c < 2; ++c)
                    {
                        const float x = ch[c][i];
                        float d = bLowS[c].run (bLow, bNotchS[c].run (bNotch[c], bDipS[c].run (bDip[c], bLpS[c].run (bLp, x))));
                        auto& ring = bRing[c];
                        ring[(size_t) bW] = d;
                        float e = 0.0f;
                        for (int k = 0; k < nTaps; ++k) e += tapG[k] * ring[(size_t) ((bW - tapN[c][k]) & bMask)];
                        ch[c][i] = x * (1.0f - g) + (d + e * rgain) * lvl * g;
                    }
                    bW = (bW + 1) & bMask;
                }                bLvl = lvlT; bReflAmt = reflT;
            }
        }

        // ---- ECHO / REVERB (sends from here, returns added after both have their input)
        auto runSend = [&] (Send& s, bool isEcho, bool isOn)
        {
            s.send.target = isOn ? 1.0f : 0.0f;
            if (isOn && ! s.runningNow) { s.runningNow = true; s.quiet = 0; }
            if (! s.runningNow) return;
            s.amtSm += (set.amount[isEcho ? Echo : Reverb].load() - s.amtSm) * kBlock;
            mapSend (s, isEcho);
            s.ret.target = returnGain (isEcho, s.amtSm);
            float* sl = s.buf.getWritePointer (0);
            float* srr = s.buf.getWritePointer (1);
            for (int i = 0; i < n; ++i) { const float g = s.send.next(); sl[i] = L[i] * g; srr[i] = R[i] * g; }
            AudioBuffer<float> view (s.buf.getArrayOfWritePointers(), 2, n);
            s.proc->processBlock (view, midi);
        };
        runSend (echo, true, onE);
        runSend (verb, false, onR);
        for (auto* s : { &echo, &verb })
        {
            if (! s->runningNow) continue;
            const float* sl = s->buf.getReadPointer (0);
            const float* srr = s->buf.getReadPointer (1);
            float pk = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float g = s->ret.next();
                L[i] += sl[i] * g; R[i] += srr[i] * g;
                pk = jmax (pk, std::abs (sl[i]), std::abs (srr[i]));
            }
            // switched off and the tail has died away (-100 dB for half a second): stop running it
            if (s->send.idle() && pk < 1.0e-5f) { s->quiet += n; if (s->quiet > (int) (0.5 * sr)) s->runningNow = false; }
            else s->quiet = 0;
        }

        // ---- PAN: constant-power (-3 dB) law, normalised so the centre is unity: hard L = L +3 dB, R silent
        pan.target = onPan ? set.amount[Pan].load() : 0.0f;
        if (! pan.idle())
            for (int i = 0; i < n; ++i)
            {
                const float p = pan.next();
                const float th = (p + 1.0f) * MathConstants<float>::pi * 0.25f;
                const float gl = MathConstants<float>::sqrt2 * std::cos (th), gr = MathConstants<float>::sqrt2 * std::sin (th);
                const float l = L[i] * gl, r = R[i] * gr;
                L[i] = gl > 1.0f ? soft (l) : l;
                R[i] = gr > 1.0f ? soft (r) : r;
            }

        blockMs = (float) (Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) * 1000.0);
    }
};
constexpr float Processor::Impl::tapMs[2][Processor::Impl::nTaps];
constexpr float Processor::Impl::tapG[];

Processor::Processor (const Settings& s) : impl (std::make_unique<Impl> (s)) {}
Processor::~Processor() = default;
void Processor::prepare (double sr, int bs) { impl->prepare (sr, bs); }
void Processor::process (AudioBuffer<float>& b, int n) { impl->process (b, n); }
bool Processor::running() const { return impl->running(); }
int Processor::pitchLatencySamples() const { return impl->pitchLatency.load(); }
float Processor::lastBlockMs() const { return impl->blockMs.load(); }
}
