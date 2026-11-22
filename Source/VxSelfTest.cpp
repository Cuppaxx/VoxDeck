// Self-tests and editor snapshots for the VX suite and the plugin manager.
//   VoxDeck.exe --selftest vx      <log.txt>    DSP: null tests, gain / GR math, pitch accuracy, NaN / denormals, CPU, state
//   VoxDeck.exe --selftest vxsnap  <dir>        every editor at two sizes, plus the plugin manager and picker
//   VoxDeck.exe --selftest plugins <log.txt>    crash-safe scanner on a few real plugins + a crashing and a hanging fake
#include "SelfTest.h"
#include "VxUi.h"
#include "FxChain.h"
#include "PluginManager.h"
#include "MainComponent.h"
#include "VxCarriers.h"

using namespace juce;

namespace
{
constexpr double SR = 48000.0;
constexpr int BS = 480;

struct Log
{
    File file; StringArray lines; int pass = 0, fail = 0;
    void out (const String& s) { lines.add (s); file.replaceWithText (lines.joinIntoString ("\r\n")); }
    bool check (bool ok, const String& what, const String& detail = {})
    {
        (ok ? pass : fail)++;
        out (String (ok ? "  PASS  " : "  FAIL  ") + what + (detail.isNotEmpty() ? "   [" + detail + "]" : String()));
        return ok;
    }
};

// a voice-ish test signal: a 140 Hz glottal buzz with vibrato through three formants, syllable envelope, sibilant bursts
struct VoiceSignal
{
    double t = 0.0, ph = 0.0;
    Random rnd { 1234 };
    vx::Svf f1 = vx::Svf::make (vx::FType::BandPass, SR, 700, 4, 0), f2 = vx::Svf::make (vx::FType::BandPass, SR, 1200, 5, 0), f3 = vx::Svf::make (vx::FType::BandPass, SR, 2600, 6, 0);
    vx::Svf sib = vx::Svf::make (vx::FType::LowCut, SR, 5500, 0.7, 0);
    vx::SvfState s1, s2, s3, ss;
    float next()
    {
        t += 1.0 / SR;
        const double f0 = 140.0 * (1.0 + 0.012 * std::sin (t * 2.0 * MathConstants<double>::pi * 5.5));
        ph += f0 / SR; if (ph >= 1.0) ph -= 1.0;
        const float buzz = (float) (2.0 * ph - 1.0) * 0.6f;
        const float v = s1.run (f1, buzz) * 1.6f + s2.run (f2, buzz) * 1.0f + s3.run (f3, buzz) * 0.5f;
        const double syl = std::fmod (t, 0.5);
        const float env = (float) jlimit (0.0, 1.0, std::sin (MathConstants<double>::pi * jmin (1.0, syl / 0.38))) * (std::fmod (t, 4.0) > 3.2 ? 0.0f : 1.0f);
        const bool s = std::fmod (t, 1.0) > 0.82 && std::fmod (t, 4.0) < 3.2;
        const float hiss = ss.run (sib, rnd.nextFloat() * 2.0f - 1.0f) * (s ? 0.35f : 0.0f);
        const float floor = (rnd.nextFloat() * 2.0f - 1.0f) * 0.0015f;
        return v * env * 0.5f + hiss + floor;
    }
    void fill (AudioBuffer<float>& b) { for (int i = 0; i < b.getNumSamples(); ++i) { const float x = next(); b.setSample (0, i, x); b.setSample (1, i, x * 0.97f); } }
};

float peakOf (const AudioBuffer<float>& b, int start = 0) { float p = 0; for (int c = 0; c < b.getNumChannels(); ++c) for (int i = start; i < b.getNumSamples(); ++i) p = jmax (p, std::abs (b.getSample (c, i))); return p; }
float dB (float g) { return vx::gainToDb (g); }
bool allFinite (const AudioBuffer<float>& b) { for (int c = 0; c < b.getNumChannels(); ++c) for (int i = 0; i < b.getNumSamples(); ++i) if (! std::isfinite (b.getSample (c, i))) return false; return true; }

std::unique_ptr<vx::Processor> make (const String& id)
{
    auto p = vx::create (id);
    std::unique_ptr<vx::Processor> v (dynamic_cast<vx::Processor*> (p.release()));
    v->setRateAndBufferSizeDetails (SR, BS);
    v->prepareToPlay (SR, BS);
    return v;
}

// run `seconds` of a signal through p; returns the output (stereo)
template <typename Gen>
AudioBuffer<float> run (vx::Processor& p, double seconds, Gen&& gen, AudioBuffer<float>* inputCopy = nullptr)
{
    const int total = (int) (seconds * SR);
    AudioBuffer<float> out (2, total), blk (2, BS);
    if (inputCopy) inputCopy->setSize (2, total);
    MidiBuffer m;
    for (int s = 0; s < total; s += BS)
    {
        const int n = jmin (BS, total - s);
        AudioBuffer<float> view (blk.getArrayOfWritePointers(), 2, n);
        for (int i = 0; i < n; ++i) { const auto lr = gen (s + i); view.setSample (0, i, lr.first); view.setSample (1, i, lr.second); }
        if (inputCopy) for (int c = 0; c < 2; ++c) inputCopy->copyFrom (c, s, view, c, 0, n);
        p.processBlock (view, m);
        for (int c = 0; c < 2; ++c) out.copyFrom (c, s, view, c, 0, n);
    }
    return out;
}

auto sine (double hz, float amp) { return [hz, amp] (int i) { const float v = amp * (float) std::sin (2.0 * MathConstants<double>::pi * hz * i / SR); return std::pair<float, float> { v, v }; }; }
auto saw (double hz, float amp)
{
    return [hz, amp] (int i)
    {
        // band-limited: harmonics up to 5 kHz
        double v = 0.0;
        for (int k = 1; k * hz < 5000.0; ++k) v += std::sin (2.0 * MathConstants<double>::pi * hz * k * i / SR) / k;
        return std::pair<float, float> { amp * (float) v * 0.6f, amp * (float) v * 0.6f };
    };
}

// a sung vowel: band-limited glottal pulses through two formants (what PSOLA is built for)
auto pulseVoice (double hz, float amp)
{
    struct St { vx::Svf f1, f2; vx::SvfState s1, s2; };
    auto st = std::make_shared<St>();
    st->f1 = vx::Svf::make (vx::FType::BandPass, SR, 650, 3, 0);
    st->f2 = vx::Svf::make (vx::FType::BandPass, SR, 1700, 4, 0);
    return [hz, amp, st] (int i)
    {
        double v = 0.0;
        for (int k = 1; k * hz < 4500.0; ++k) v += std::cos (2.0 * MathConstants<double>::pi * hz * k * i / SR);
        const float x = (float) v * 0.05f;
        const float y = (st->s1.run (st->f1, x) * 1.5f + st->s2.run (st->f2, x)) * amp;
        return std::pair<float, float> { y, y };
    };
}

// fundamental by normalised autocorrelation (60 .. 1000 Hz)
float estimateHz (const AudioBuffer<float>& b, int start, int len)
{
    const float* x = b.getReadPointer (0) + start;
    const int minLag = (int) (SR / 1000.0), maxLag = (int) (SR / 60.0);
    std::vector<float> r ((size_t) maxLag + 2);
    double e0 = 0; for (int i = 0; i < len; ++i) e0 += x[i] * x[i];
    float best = 0; int bl = -1;
    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double s = 0, e1 = 0;
        for (int i = 0; i < len; ++i) { s += x[i] * x[i + lag]; e1 += x[i + lag] * x[i + lag]; }
        r[(size_t) lag] = (float) (s / std::sqrt (jmax (1e-12, e0 * e1)));
    }
    for (int lag = minLag; lag <= maxLag; ++lag) best = jmax (best, r[(size_t) lag]);
    for (int lag = minLag + 1; lag < maxLag; ++lag)
        if (r[(size_t) lag] > 0.9f * best && r[(size_t) lag] >= r[(size_t) (lag - 1)] && r[(size_t) lag] >= r[(size_t) (lag + 1)]) { bl = lag; break; }
    if (bl < 0) return 0.0f;
    const float a = r[(size_t) (bl - 1)], c = r[(size_t) (bl + 1)], m = r[(size_t) bl];
    const float off = 0.5f * (a - c) / jmax (1e-9f, a - 2 * m + c);
    return (float) (SR / (bl + jlimit (-0.5f, 0.5f, off)));
}

// median spacing of the big positive peaks (pulse-like signals)
float pulseHz (const AudioBuffer<float>& b, int start, int len)
{
    const float* x = b.getReadPointer (0) + start;
    float mx = 0; for (int i = 0; i < len; ++i) mx = jmax (mx, x[i]);
    std::vector<int> peaks;
    for (int i = 1; i < len - 1; ++i)
        if (x[i] > 0.6f * mx && x[i] >= x[i - 1] && x[i] > x[i + 1] && (peaks.empty() || i - peaks.back() > 20)) peaks.push_back (i);
    std::vector<float> d;
    for (size_t i = 1; i < peaks.size(); ++i) d.push_back ((float) (peaks[i] - peaks[i - 1]));
    if (d.empty()) return 0.0f;
    float sum = 0; for (auto v : d) sum += v;
    return (float) (SR / (sum / d.size()));
}

float centroid (const AudioBuffer<float>& b, int start)
{
    dsp::FFT fft (12);
    std::vector<float> w (8192, 0.0f);
    for (int i = 0; i < 4096; ++i) w[(size_t) i] = b.getSample (0, start + i) * (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * i / 4095.0f));
    fft.performFrequencyOnlyForwardTransform (w.data());
    double num = 0, den = 0;
    for (int k = 1; k < 2048; ++k) { const double f = k * SR / 4096.0; num += f * w[(size_t) k]; den += w[(size_t) k]; }
    return (float) (num / jmax (1e-9, den));
}

float maxDiff (const AudioBuffer<float>& a, const AudioBuffer<float>& b, int delay = 0)
{
    float d = 0;
    for (int c = 0; c < 2; ++c)
        for (int i = delay; i < a.getNumSamples(); ++i) d = jmax (d, std::abs (a.getSample (c, i) - b.getSample (c, i - delay)));
    return d;
}

float steadyPeakDb (const AudioBuffer<float>& b, double fromSec) { return dB (peakOf (b, (int) (fromSec * SR))); }
}

//==============================================================================
int runVxSelfTest (const File& logFile)
{
    Log L; L.file = logFile;
    L.out ("VX suite self-test, " + String (SR) + " Hz, " + String (BS) + "-sample blocks");
    VoiceSignal voiceGen;
    auto voice = [&voiceGen] (int) { const float v = voiceGen.next(); return std::pair<float, float> { v, v * 0.97f }; };

    // ---- every effect: build, parameters, presets, state, robustness, CPU
    for (auto& info : vx::catalogue())
    {
        L.out ("");
        L.out ("== " + info.name + "  (" + info.id + ")");
        auto p = make (info.id);
        if (! L.check (p != nullptr, "creates")) continue;
        int automatable = 0;
        StringArray ids;
        for (auto* ap : p->getParameters()) { if (ap->isAutomatable()) ++automatable; if (auto* rp = dynamic_cast<RangedAudioParameter*> (ap)) ids.add (rp->getParameterID()); }
        L.check (automatable == p->getParameters().size() && automatable > 0, "all " + String (automatable) + " parameters automatable", ids.joinIntoString (" "));
        L.check (p->presets.size() >= 3, String ((int) p->presets.size()) + " factory presets");
        L.check (p->getLatencySamples() == 0 || info.id == "voice" || info.id == "tune" || info.id == "denoise", "zero latency by default (or reported)", String (p->getLatencySamples()) + " samples");

        // presets: each one on the voice signal stays finite and sane
        bool presetsOk = true; String worst;
        for (int i = 0; i < (int) p->presets.size(); ++i)
        {
            p->applyPreset (i);
            auto out = run (*p, 0.6, voice);
            const float pk = peakOf (out);
            if (! allFinite (out) || pk > 8.0f) { presetsOk = false; worst << p->presets[(size_t) i].name << " peak " << pk << "; "; }
        }
        L.check (presetsOk, "every preset finite and sane", worst);

        // state round trip
        p->applyPreset (1);
        MemoryBlock st; p->getStateInformation (st);
        auto q = make (info.id);
        q->setStateInformation (st.getData(), (int) st.getSize());
        bool same = q->currentPreset == 1;
        for (auto* ap : p->getParameters())
            if (auto* rp = dynamic_cast<RangedAudioParameter*> (ap))
                if (std::abs (q->value (rp->getParameterID()) - p->value (rp->getParameterID())) > 1.0e-4f * (1.0f + std::abs (p->value (rp->getParameterID())))) same = false;
        L.check (same, "state save / restore", String ((int) st.getSize()) + " bytes");

        // NaN in -> clean out; silence after signal -> no denormals (and no CPU blow-up)
        {
            AudioBuffer<float> b (2, BS); MidiBuffer m;
            voiceGen.fill (b); b.setSample (0, 100, std::numeric_limits<float>::quiet_NaN());
            p->processBlock (b, m);
            voiceGen.fill (b); p->processBlock (b, m);
            voiceGen.fill (b); p->processBlock (b, m);
            L.check (allFinite (b), "recovers from a NaN input");
        }
        {
            p->applyPreset (1);
            auto loud = run (*p, 1.0, voice);
            const auto t0 = Time::getHighResolutionTicks();
            auto quiet = run (*p, 6.0, [] (int) { return std::pair<float, float> { 0.0f, 0.0f }; });
            const double silentUs = Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) * 1.0e6 / (6.0 * SR / BS);
            float tail = 0.0f; bool denormal = false;
            for (int c = 0; c < 2; ++c)
                for (int i = quiet.getNumSamples() - BS; i < quiet.getNumSamples(); ++i)
                {
                    const float v = quiet.getSample (c, i);
                    tail = jmax (tail, std::abs (v));
                    if (v != 0.0f && std::abs (v) < 1.17549435e-38f) denormal = true;
                }
            L.check (allFinite (quiet) && ! denormal, "silence after signal: no denormals, tail " + String (dB (tail), 1) + " dB", "silent block " + String (silentUs, 1) + " us");
        }
        // CPU: the heaviest-ish setting (last preset) on the voice signal
        {
            p->applyPreset ((int) p->presets.size() - 1);
            if (info.id == "saturate") p->setValue ("oversampling", 2.0f);
            const int blocks = (int) (4.0 * SR / BS);
            AudioBuffer<float> b (2, BS); MidiBuffer m;
            double total = 0, worstB = 0;
            for (int k = 0; k < blocks; ++k)
            {
                voiceGen.fill (b);
                const auto t0 = Time::getHighResolutionTicks();
                p->processBlock (b, m);
                const double us = Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) * 1.0e6;
                total += us; worstB = jmax (worstB, us);
            }
            const double avg = total / blocks, budget = BS / SR * 1.0e6;
            L.check (avg < budget * 0.15, "CPU per block " + String (avg, 1) + " us avg (" + String (100.0 * avg / budget, 2) + "% of " + String (budget / 1000.0, 1) + " ms), worst " + String (worstB, 0) + " us");
        }
    }

    // ---- null tests where the settings are neutral
    L.out ("");
    L.out ("== Null tests (neutral settings: output must equal input)");
    auto nullTest = [&] (const String& id, std::initializer_list<std::pair<const char*, float>> set, const String& what, bool delayed = false)
    {
        auto p = make (id);
        for (auto& [k, v] : set) p->setValue (k, v);
        p->prepareToPlay (SR, BS);   // settle the smoothers on the new values
        AudioBuffer<float> in;
        VoiceSignal g;
        auto out = run (*p, 1.0, [&g] (int) { const float v = g.next(); return std::pair<float, float> { v, -v * 0.8f }; }, &in);
        const int d = delayed ? p->getLatencySamples() : 0;
        const float diff = maxDiff (out, in, d);
        L.check (diff < 1.0e-6f, id + ": " + what, "max diff " + String (dB (diff), 1) + " dB" + (d > 0 ? ", latency " + String (d) : String()));
    };
    nullTest ("eq", {}, "all bands off");
    nullTest ("eq", { { "b3on", 1 }, { "b3gain", 0 }, { "b4on", 1 }, { "b4type", 1 }, { "b4gain", 0 } }, "bell + shelf at 0 dB");
    nullTest ("comp", { { "ratio", 1 } }, "ratio 1:1");
    nullTest ("comp", { { "mix", 0 } }, "mix 0 %");
    nullTest ("gate", { { "range", 0 } }, "range 0 dB");
    nullTest ("deess", { { "range", 0 } }, "range 0 dB");
    nullTest ("limit", { { "ceiling", 0 } }, "ceiling 0 dBFS, signal below");
    nullTest ("limit", { { "ceiling", 0 }, { "lookahead", 2 } }, "2 ms lookahead = pure delay", true);
    nullTest ("verb", { { "mix", 0 } }, "mix 0 %");
    nullTest ("echo", { { "mix", 0 } }, "mix 0 %");
    nullTest ("saturate", { { "mix", 0 } }, "mix 0 %");
    nullTest ("saturate", { { "mix", 0 }, { "oversampling", 2 } }, "mix 0 % with 4x oversampling (dry delayed to match)", true);
    nullTest ("voice", { { "mix", 0 } }, "mix 0 % = dry delayed by the reported latency", true);
    nullTest ("tune", { { "mix", 0 } }, "mix 0 % = dry delayed by the reported latency", true);
    nullTest ("denoise", { { "amount", 0 } }, "amount 0 % = dry delayed by the reported latency", true);

    // ---- gain / GR math
    L.out ("");
    L.out ("== Gain and gain-reduction math");
    {
        auto p = make ("eq");
        p->setValue ("b3on", 1); p->setValue ("b3type", 0); p->setValue ("b3freq", 1000); p->setValue ("b3gain", 6); p->setValue ("b3q", 1);
        const float at1k = steadyPeakDb (run (*p, 0.5, sine (1000, 0.25f)), 0.3) - dB (0.25f);
        const float at100 = steadyPeakDb (run (*p, 0.5, sine (100, 0.25f)), 0.3) - dB (0.25f);
        L.check (std::abs (at1k - 6.0f) < 0.25f && std::abs (at100) < 0.6f, "EQ bell +6 dB @ 1 kHz", "1 kHz " + String (at1k, 2) + " dB, 100 Hz " + String (at100, 2) + " dB");
        auto c = make ("eq");
        c->setValue ("b1on", 1); c->setValue ("b1type", 3); c->setValue ("b1freq", 200); c->setValue ("b1slope", 3); c->setValue ("b1q", 0.71f);
        const float at50 = steadyPeakDb (run (*c, 0.6, sine (50, 0.25f)), 0.4) - dB (0.25f);
        const float at2k = steadyPeakDb (run (*c, 0.6, sine (2000, 0.25f)), 0.4) - dB (0.25f);
        L.check (at50 < -40.0f && std::abs (at2k) < 0.3f, "EQ low cut 24 dB/oct @ 200 Hz", "50 Hz " + String (at50, 1) + " dB, 2 kHz " + String (at2k, 2) + " dB");
        auto a = make ("eq");
        a->setValue ("autogain", 1); a->setValue ("b3on", 1); a->setValue ("b3type", 2); a->setValue ("b3freq", 2000); a->setValue ("b3gain", 8);
        run (*a, 0.3, voice);
        const float mid = steadyPeakDb (run (*a, 0.5, sine (1000, 0.25f)), 0.3) - dB (0.25f);
        L.check (mid < -1.0f, "EQ auto gain pulls the level back after a +8 dB shelf", "1 kHz " + String (mid, 2) + " dB");
    }
    {
        auto p = make ("comp");
        p->setValue ("threshold", -20); p->setValue ("ratio", 4); p->setValue ("knee", 0); p->setValue ("attack", 0.05f); p->setValue ("release", 80);
        const float outPk = steadyPeakDb (run (*p, 1.0, sine (1000, vx::dbToGain (-8))), 0.6);
        L.check (std::abs (outPk - (-17.0f)) < 0.8f, "Comp -8 dB in, thr -20, 4:1 -> about -17 dB out", String (outPk, 2) + " dB");
        p->setValue ("makeup", 5);
        const float withMk = steadyPeakDb (run (*p, 1.0, sine (1000, vx::dbToGain (-8))), 0.6);
        L.check (std::abs (withMk - outPk - 5.0f) < 0.3f, "Comp makeup +5 dB", String (withMk - outPk, 2) + " dB");
    }
    {
        auto p = make ("limit");
        p->setValue ("ceiling", -1);
        const float c0 = steadyPeakDb (run (*p, 1.0, sine (997, 2.0f)), 0.2);
        p->setValue ("lookahead", 3);
        const float c3 = steadyPeakDb (run (*p, 1.0, sine (997, 2.0f)), 0.2);
        p->setValue ("truepeak", 1);
        VoiceSignal g;
        const float tp = steadyPeakDb (run (*p, 1.0, [&g] (int) { const float v = g.next() * 6.0f; return std::pair<float, float> { v, v }; }), 0.2);
        L.check (c0 <= -0.999f && c3 <= -0.999f && tp <= -0.999f, "Limit +6 dBFS in never exceeds the -1 dB ceiling", "0 ms " + String (c0, 3) + ", 3 ms " + String (c3, 3) + ", true peak " + String (tp, 3) + " dB, latency " + String (p->getLatencySamples()));
        L.check (p->getLatencySamples() == (int) std::round (0.003 * SR) + 8, "Limit reports its lookahead (+8 for true peak) as latency", String (p->getLatencySamples()));
    }
    {
        auto p = make ("gate");
        p->setValue ("threshold", -40); p->setValue ("range", 40); p->setValue ("release", 50); p->setValue ("hold", 10);
        const float quietOut = steadyPeakDb (run (*p, 1.0, sine (300, vx::dbToGain (-55))), 0.6);
        const float loudOut = steadyPeakDb (run (*p, 1.0, sine (300, vx::dbToGain (-20))), 0.4);
        L.check (std::abs (quietOut - (-95.0f)) < 1.5f && std::abs (loudOut - (-20.0f)) < 0.3f, "Gate: -55 dB below threshold -> -40 dB range; -20 dB passes", "quiet " + String (quietOut, 1) + ", loud " + String (loudOut, 2) + " dB");
    }
    {
        auto p = make ("deess");
        p->setValue ("freq", 6000); p->setValue ("threshold", -30); p->setValue ("range", 8);
        const float ess = steadyPeakDb (run (*p, 0.6, sine (8000, vx::dbToGain (-10))), 0.3) + 10.0f;
        const float ess12 = steadyPeakDb (run (*p, 0.6, sine (12000, vx::dbToGain (-10))), 0.3) + 10.0f;
        const float low = steadyPeakDb (run (*p, 0.6, sine (300, vx::dbToGain (-10))), 0.3) + 10.0f;
        L.check (ess < -6.5f && ess > -10.5f && std::abs (ess12 + 8.0f) < 1.5f && low > -0.5f, "De-Ess: sibilance cut by about the 8 dB range, 300 Hz untouched",
                 "8 kHz " + String (ess, 2) + " dB, 12 kHz " + String (ess12, 2) + " dB, 300 Hz " + String (low, 2) + " dB");
    }
    {
        auto p = make ("saturate");
        p->setValue ("drive", 0); p->setValue ("autogain", 0);
        p->prepareToPlay (SR, BS);
        const float small = steadyPeakDb (run (*p, 0.3, sine (500, 0.01f)), 0.1) - dB (0.01f);
        L.check (std::abs (small) < 0.1f, "Saturate tape at 0 dB drive is unity for small signals", String (small, 3) + " dB");
        p->setValue ("drive", 24); p->setValue ("autogain", 1);
        p->prepareToPlay (SR, BS);
        auto hotOut = run (*p, 0.3, sine (500, 0.25f));
        double sq = 0; const int from = (int) (0.1 * SR);
        for (int i = from; i < hotOut.getNumSamples(); ++i) sq += hotOut.getSample (0, i) * hotOut.getSample (0, i);
        const float rms = dB ((float) std::sqrt (sq / (hotOut.getNumSamples() - from))), inRms = dB (0.25f / std::sqrt (2.0f));
        L.check (std::abs (rms - inRms) < 1.5f, "Saturate +24 dB drive with auto gain keeps the loudness (RMS)", String (rms - inRms, 2) + " dB RMS change");
    }
    {
        auto p = make ("verb");
        p->setValue ("decay", 1.0f); p->setValue ("mix", 100); p->setValue ("predelay", 0);
        auto out = run (*p, 2.5, [] (int i) { return std::pair<float, float> { i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f }; });
        float e1 = 0, e2 = 0;
        for (int i = (int) (0.1 * SR); i < (int) (0.2 * SR); ++i) e1 += out.getSample (0, i) * out.getSample (0, i);
        for (int i = (int) (0.6 * SR); i < (int) (0.7 * SR); ++i) e2 += out.getSample (0, i) * out.getSample (0, i);
        const float slope = 10.0f * std::log10 (jmax (1e-20f, e2) / jmax (1e-20f, e1)) / 0.5f;   // dB per second
        L.check (slope < -40.0f && slope > -200.0f, "Verb decay 1 s falls ~60 dB/s", String (slope, 1) + " dB/s");
    }
    {
        auto p = make ("echo");
        p->setValue ("time", 250); p->setValue ("feedback", 0); p->setValue ("mix", 100); p->setValue ("mode", 0); p->setValue ("wow", 0); p->setValue ("drive", 0);
        p->setValue ("lowcut", 20); p->setValue ("highcut", 20000);
        p->prepareToPlay (SR, BS);
        auto out = run (*p, 0.5, [] (int i) { return std::pair<float, float> { i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f }; });
        int at = 0; float mx = 0; for (int i = 0; i < out.getNumSamples(); ++i) if (std::abs (out.getSample (0, i)) > mx) { mx = std::abs (out.getSample (0, i)); at = i; }
        L.check (std::abs (at - 12000) <= 2, "Echo 250 ms puts the repeat at 12000 samples", String (at));
        vx::hostBpm = 100.0;
        p->setValue ("sync", 1); p->setValue ("note", 8);   // 1/4 at 100 BPM = 600 ms
        p->prepareToPlay (SR, BS);
        auto o2 = run (*p, 0.8, [] (int i) { return std::pair<float, float> { i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f }; });
        int at2 = 0; float mx2 = 0; for (int i = 0; i < o2.getNumSamples(); ++i) if (std::abs (o2.getSample (0, i)) > mx2) { mx2 = std::abs (o2.getSample (0, i)); at2 = i; }
        L.check (std::abs (at2 - 28800) <= 2, "Echo synced 1/4 note at 100 BPM = 600 ms", String (at2) + " samples");
        vx::hostBpm = 120.0;
    }
    // ---- pitch
    L.out ("");
    L.out ("== Pitch (VX Voice / VX Tune)");
    {
        auto p = make ("voice");
        p->setValue ("pitch", 12);
        p->prepareToPlay (SR, BS);
        auto out = run (*p, 1.2, saw (150, 0.3f));
        const float hz = estimateHz (out, (int) (0.8 * SR), 4096);
        L.check (std::abs (hz / 300.0f - 1.0f) < 0.03f, "Voice +12 st: 150 Hz -> 300 Hz", String (hz, 1) + " Hz, latency " + String (p->getLatencySamples() * 1000.0 / SR, 1) + " ms, " + p->debugInfo());
        p->setValue ("pitch", -7);
        p->prepareToPlay (SR, BS);
        auto out2 = run (*p, 1.2, pulseVoice (150, 0.3f));
        const float hz2 = pulseHz (out2, (int) (0.8 * SR), 9600);
        L.check (std::abs (hz2 / 100.1f - 1.0f) < 0.03f, "Voice -7 st: 150 Hz -> 100 Hz", String (hz2, 1) + " Hz");
        auto ref = make ("voice");
        auto dry = run (*ref, 1.2, saw (150, 0.3f));
        p->setValue ("pitch", 0); p->setValue ("formant", 6);
        p->prepareToPlay (SR, BS);
        auto out3 = run (*p, 1.2, saw (150, 0.3f));
        const float hz3 = estimateHz (out3, (int) (0.8 * SR), 4096);
        const float cRatio = centroid (out3, (int) (0.8 * SR)) / jmax (1.0f, centroid (dry, (int) (0.8 * SR)));
        L.check (std::abs (hz3 / 150.0f - 1.0f) < 0.03f && cRatio > 1.12f, "Voice formant +6 st keeps 150 Hz, moves the spectrum up", String (hz3, 1) + " Hz, centroid x" + String (cRatio, 2));
        p->setValue ("formant", 0); p->setValue ("lowlatency", 1);
        run (*p, 0.1, saw (150, 0.3f));
        L.check (p->getLatencySamples() < (int) (0.013 * SR), "Voice low-latency mode", String (p->getLatencySamples() * 1000.0 / SR, 1) + " ms");
    }
    {
        {
            String sweep;
            for (double f : { 90.0, 140.0, 220.0, 330.0, 445.0, 620.0 })
            {
                auto v = make ("voice");
                run (*v, 0.6, saw (f, 0.3f));
                const float det = v->debugInfo().fromFirstOccurrenceOf ("detected ", false, false).getFloatValue();
                sweep << String (f, 0) << ":" << String (1200.0 * std::log2 (jmax (1.0f, det) / f), 1) << "ct  ";
            }
            L.out ("  pitch tracker error (saw): " + sweep);
        }
        auto p = make ("tune");
        p->setValue ("key", 0); p->setValue ("scale", 0); p->setValue ("retune", 0); p->setValue ("humanize", 0);
        const double in = 440.0 * std::pow (2.0, 0.3 / 12.0);   // 30 cents sharp
        p->prepareToPlay (SR, BS);
        AudioBuffer<float> inBuf;
        auto out = run (*p, 1.2, pulseVoice (in, 0.3f), &inBuf);
        const float hz = pulseHz (out, (int) (0.8 * SR), 9600);   // pulse spacing: exact for a pulse train
        L.check (std::abs (1200.0f * std::log2 (hz / 440.0f)) < 6.0f, "Tune: A4 +30 ct -> A4 (chromatic, hard)", String (hz, 2) + " Hz (" + String (1200.0f * std::log2 (hz / 440.0f), 1) + " ct), " + p->debugInfo());
        p->setValue ("scale", 1);   // C major: G#4 (415 Hz) -> A4 or G4
        p->prepareToPlay (SR, BS);
        auto out2 = run (*p, 1.2, pulseVoice (415.3, 0.3f));
        const float hz2 = pulseHz (out2, (int) (0.8 * SR), 9600);
        const bool ok = std::abs (1200.0f * std::log2 (hz2 / 440.0f)) < 8.0f || std::abs (1200.0f * std::log2 (hz2 / 392.0f)) < 8.0f;
        L.check (ok, "Tune C major: G#4 snaps to a scale note", String (hz2, 1) + " Hz, " + p->debugInfo());
    }

    // ---- VX Denoise (RNNoise)
    L.out ("");
    L.out ("== Denoise (RNNoise)");
    {
        auto rms = [] (const AudioBuffer<float>& b, int from, int to)
        {
            double s = 0; for (int i = from; i < to; ++i) s += b.getSample (0, i) * b.getSample (0, i);
            return dB ((float) std::sqrt (s / jmax (1, to - from)));
        };
        // noise only: white + a "fan" (low-passed noise) at about -30 dBFS
        auto noiseGen = [] ()
        {
            auto rnd = std::make_shared<Random> (77);
            auto lp = std::make_shared<float> (0.0f);
            return [rnd, lp] (int)
            {
                const float w = rnd->nextFloat() * 2.0f - 1.0f;
                *lp += (w - *lp) * 0.05f;
                const float v = w * 0.02f + *lp * 0.18f;
                return std::pair<float, float> { v, v };
            };
        };
        auto p = make ("denoise");
        AudioBuffer<float> in;
        auto out = run (*p, 4.0, noiseGen(), &in);
        const int a = (int) (1.5 * SR), b = (int) (4.0 * SR);
        const float red = rms (in, a, b) - rms (out, a, b);
        L.check (red >= 15.0f, "noise only is attenuated by at least 15 dB", "-" + String (red, 1) + " dB (in " + String (rms (in, a, b), 1) + " dBFS), " + p->debugInfo());

        // speech-like (glottal buzz through formants, syllables): passes
        auto q = make ("denoise");
        VoiceSignal vs;
        AudioBuffer<float> vin;
        auto vout = run (*q, 3.0, [&vs] (int) { const float v = vs.next(); return std::pair<float, float> { v, v }; }, &vin);
        const int d = q->getLatencySamples();
        // level over the voiced parts (0.5-3.0 s, aligned by the latency)
        double ei = 0, eo = 0;
        for (int i = (int) (0.5 * SR); i < vin.getNumSamples() - d; ++i) { ei += vin.getSample (0, i) * vin.getSample (0, i); eo += vout.getSample (0, i + d) * vout.getSample (0, i + d); }
        const float keep = (float) (10.0 * std::log10 (jmax (1e-12, eo) / jmax (1e-12, ei)));
        L.check (keep > -6.0f, "speech-like input passes", String (keep, 1) + " dB, " + q->debugInfo());
        // the reported latency really is where the output lines up with the input
        int bestLag = 0; double best = -1;
        for (int lag = 0; lag < 2400; ++lag)
        {
            double s = 0;
            for (int i = (int) (0.5 * SR); i < (int) (2.5 * SR); i += 2) s += vin.getSample (0, i) * vout.getSample (0, i + lag);
            if (s > best) { best = s; bestLag = lag; }
        }
        L.check (std::abs (bestLag - d) <= 2, "reported latency matches the measured delay", String (d) + " reported, " + String (bestLag) + " measured (" + String (d * 1000.0 / SR, 1) + " ms)");

        // 44.1 kHz session: resampled to 48 k and back
        auto r = make ("denoise");
        r->setRateAndBufferSizeDetails (44100.0, 441);
        r->prepareToPlay (44100.0, 441);
        AudioBuffer<float> b44 (2, 441), in44 (1, 44100 * 4), out44 (1, 44100 * 4);
        auto gen = noiseGen();
        MidiBuffer m;
        for (int s0 = 0; s0 < in44.getNumSamples(); s0 += 441)
        {
            for (int i = 0; i < 441; ++i) { const auto v = gen (s0 + i); b44.setSample (0, i, v.first); b44.setSample (1, i, v.second); in44.setSample (0, s0 + i, v.first); }
            r->processBlock (b44, m);
            out44.copyFrom (0, s0, b44, 0, 0, 441);
        }
        const float red44 = rms (in44, 66150, 176400) - rms (out44, 66150, 176400);
        L.check (red44 >= 15.0f && allFinite (out44), "at 44.1 kHz (resampled) noise is still cut by 15 dB+", "-" + String (red44, 1) + " dB, latency " + String (r->getLatencySamples()) + " samples");
        auto z = make ("denoise");
        z->setRateAndBufferSizeDetails (44100.0, 441);
        z->prepareToPlay (44100.0, 441);
        z->setValue ("amount", 0);
        z->prepareToPlay (44100.0, 441);
        AudioBuffer<float> s44 (2, 441), si (1, 44100), so (1, 44100);
        for (int s0 = 0; s0 < 44100; s0 += 441)
        {
            for (int i = 0; i < 441; ++i) { const float v = 0.3f * (float) std::sin (2.0 * MathConstants<double>::pi * 440.0 * (s0 + i) / 44100.0); s44.setSample (0, i, v); s44.setSample (1, i, v); si.setSample (0, s0 + i, v); }
            z->processBlock (s44, m);
            so.copyFrom (0, s0, s44, 0, 0, 441);
        }
        const int dz = z->getLatencySamples();
        float err = 0; for (int i = 22050; i < 44100; ++i) err = jmax (err, std::abs (so.getSample (0, i) - si.getSample (0, i - dz)));
        L.check (err < 0.05f, "at 44.1 kHz the dry path lines up with the reported latency", "max error " + String (dB (err), 1) + " dB at " + String (dz) + " samples");
    }

    // ---- VX Vocode (offline only: nothing goes to a device)
    L.out ("");
    L.out ("== Vocode");
    {
        // a "song": two-chord saw pad with a kick, written as a WAV (decoded by the same code as an mp3)
        const auto song = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-vocode-test.wav");
        {
            AudioBuffer<float> s (2, (int) (6.0 * SR));
            for (int i = 0; i < s.getNumSamples(); ++i)
            {
                const double t = i / SR;
                const double root = (std::fmod (t, 2.0) < 1.0) ? 110.0 : 98.0;
                double v = 0.0;
                for (double r : { 1.0, 1.26, 1.5, 2.0 })
                    for (int k = 1; k * root * r < 6000.0; ++k) v += std::sin (2.0 * MathConstants<double>::pi * root * r * k * t) / k;
                const double kick = std::fmod (t, 0.5) < 0.12 ? std::sin (2.0 * MathConstants<double>::pi * 55.0 * t) * (1.0 - std::fmod (t, 0.5) / 0.12) : 0.0;
                const float x = (float) (v * 0.08 + kick * 0.5);
                s.setSample (0, i, x); s.setSample (1, i, x);
            }
            song.deleteFile();
            WavAudioFormat wav;
            if (auto w = std::unique_ptr<AudioFormatWriter> (wav.createWriterFor (new FileOutputStream (song), SR, 2, 16, {}, 0)))
                w->writeFromAudioSampleBuffer (s, 0, s.getNumSamples());
        }
        auto rmsDb = [] (const AudioBuffer<float>& b, int from, int to) { double e = 0; for (int i = from; i < to; ++i) e += b.getSample (0, i) * b.getSample (0, i); return dB ((float) std::sqrt (e / jmax (1, to - from))); };
        // envelope correlation between the voice and the vocoded output (10 ms RMS): the words come through
        auto envCorr = [] (const AudioBuffer<float>& a, const AudioBuffer<float>& b)
        {
            const int w = (int) (0.01 * SR);
            std::vector<double> x, y;
            for (int s = (int) (0.5 * SR); s + w <= a.getNumSamples(); s += w) { x.push_back (a.getRMSLevel (0, s, w)); y.push_back (b.getRMSLevel (0, s, w)); }
            double mx = 0, my = 0; for (size_t i = 0; i < x.size(); ++i) { mx += x[i]; my += y[i]; } mx /= (double) x.size(); my /= (double) y.size();
            double sxy = 0, sxx = 0, syy = 0; for (size_t i = 0; i < x.size(); ++i) { sxy += (x[i] - mx) * (y[i] - my); sxx += (x[i] - mx) * (x[i] - mx); syy += (y[i] - my) * (y[i] - my); }
            return sxy / std::sqrt (jmax (1e-20, sxx * syy));
        };
        auto p = make ("vocode");
        L.check (p->getLatencySamples() == 0, "zero reported latency (IIR filter bank)");
        const bool loaded = vx::vocodeLoadFileNow (*p, song);
        p->setValue ("bands", 24); p->setValue ("flatten", 80);
        p->prepareToPlay (SR, BS);
        VoiceSignal vs;
        AudioBuffer<float> vin;
        auto vout = run (*p, 4.0, [&vs] (int) { const float v = vs.next(); return std::pair<float, float> { v, v }; }, &vin);
        const float lvl = rmsDb (vout, (int) (0.5 * SR), vout.getNumSamples());
        const double corr = envCorr (vin, vout);
        L.check (loaded && allFinite (vout) && lvl > -40.0f && corr > 0.6, "speech-like voice x song (file carrier): vocoded, follows the voice",
                 "level " + String (lvl, 1) + " dBFS, envelope correlation " + String (corr, 2));
        // the song must not leak while you're quiet (carrier mix 0)
        auto silentOut = run (*p, 2.0, [] (int) { return std::pair<float, float> { 0.0f, 0.0f }; });
        const float leak = rmsDb (silentOut, (int) (0.5 * SR), silentOut.getNumSamples());
        L.check (leak < -70.0f, "carrier doesn't leak when the voice is silent (carrier mix 0)", String (leak, 1) + " dBFS");
        p->setValue ("carriermix", 50);
        auto withCar = run (*p, 2.0, [] (int) { return std::pair<float, float> { 0.0f, 0.0f }; });
        const float carLvl = rmsDb (withCar, (int) (0.5 * SR), withCar.getNumSamples());
        L.check (carLvl > -40.0f, "carrier mix brings the carrier in", String (carLvl, 1) + " dBFS");
        p->setValue ("carriermix", 0);
        // hot voice: never over -1 dBFS
        auto hot = run (*p, 2.0, [&vs] (int) { const float v = jlimit (-1.0f, 1.0f, vs.next() * 6.0f); return std::pair<float, float> { v, v }; });
        L.check (peakOf (hot) <= vx::dbToGain (-1.0f) + 1.0e-4f, "safety limiter: a hot voice stays under -1 dBFS", String (dB (peakOf (hot)), 2) + " dBFS peak");

        // strip carrier (what the engine publishes, e.g. SPOTIFY), with ducking
        auto q = make ("vocode");
        q->setValue ("source", 4);   // SPOTIFY
        q->setValue ("duck", 1);
        q->prepareToPlay (SR, BS);
        AudioBuffer<float> songBuf (2, BS);
        double ph = 0.0;
        VoiceSignal vs2;
        AudioBuffer<float> qin (2, (int) (3.0 * SR)), qout (2, (int) (3.0 * SR));
        MidiBuffer mm;
        for (int s0 = 0; s0 + BS <= qout.getNumSamples(); s0 += BS)
        {
            for (int i = 0; i < BS; ++i) { ph += 110.0 / SR; if (ph >= 1.0) ph -= 1.0; const float v = (float) (2.0 * ph - 1.0) * 0.3f; songBuf.setSample (0, i, v); songBuf.setSample (1, i, v); }
            AudioBuffer<float> blk (2, BS);
            for (int i = 0; i < BS; ++i) { const float v = vs2.next(); blk.setSample (0, i, v); blk.setSample (1, i, v); qin.setSample (0, s0 + i, v); }
            q->processBlock (blk, mm);   // the MIC chain runs first...
            vx::carriers::write (vx::carriers::App3, songBuf, BS); vx::carriers::commit (vx::carriers::App3);   // ...then the engine publishes the strip
            qout.copyFrom (0, s0, blk, 0, 0, BS); qout.copyFrom (1, s0, blk, 1, 0, BS);
        }
        const double c2 = envCorr (qin, qout);
        L.check (vx::carriers::listeners[vx::carriers::App3].load() == 1 && vx::carriers::stripDuck[4].load() == 0.0f && allFinite (qout) && c2 > 0.6,
                 "strip carrier (SPOTIFY): listens to the tap, ducks the strip, vocodes", "envelope correlation " + String (c2, 2));
        q->setValue ("source", 9);   // synth: stops listening, un-ducks
        run (*q, 0.05, [] (int) { return std::pair<float, float> { 0.0f, 0.0f }; });
        L.check (vx::carriers::listeners[vx::carriers::App3].load() == 0 && vx::carriers::stripDuck[4].load() == 1.0f, "switching away releases the tap and the duck");

        // built-in synth: a chord, 40 bands, supersaw (the heaviest setting): CPU per instance
        auto r = make ("vocode");
        r->setValue ("source", 9); r->setValue ("wave", 1); r->setValue ("chord", 2); r->setValue ("bands", 40);
        r->prepareToPlay (SR, BS);
        AudioBuffer<float> b (2, BS);
        double total = 0, worst = 0;
        VoiceSignal vs3;
        const int blocks = (int) (3.0 * SR / BS);
        for (int k = 0; k < blocks; ++k)
        {
            vs3.fill (b);
            const auto t0 = Time::getHighResolutionTicks();
            r->processBlock (b, mm);
            const double us = Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0) * 1.0e6;
            total += us; worst = jmax (worst, us);
        }
        const double avg = total / blocks;
        L.check (avg < 0.15 * BS / SR * 1.0e6 && allFinite (b), "synth carrier, 40 bands, supersaw chord: CPU per instance",
                 String (avg, 1) + " us avg per 10 ms block (" + String (100.0 * avg / (BS / SR * 1.0e6), 2) + "%), worst " + String (worst, 0) + " us");
        // Play Area keyboard notes reach the synth (and stay latched after release)
        r->setValue ("notes", 0);
        vx::carriers::noteOn (64); vx::carriers::noteOn (67);
        run (*r, 0.05, [] (int) { return std::pair<float, float> { 0.0f, 0.0f }; });
        vx::carriers::noteOff (64); vx::carriers::noteOff (67);
        run (*r, 0.05, [] (int) { return std::pair<float, float> { 0.0f, 0.0f }; });
        L.check (r->debugInfo().contains ("64") && r->debugInfo().contains ("67"), "Play Area notes drive the synth (latched)", r->debugInfo());
        song.deleteFile();
    }


    // ---- FX chain integration
    L.out ("");
    L.out ("== FX chain");
    {
        FxChain a; a.prepare (SR, BS);
        for (auto& i : vx::catalogue()) if (auto s = a.makeVxSlot (i.id)) a.add (s);
        if (auto s = a.get (0)) if (auto* v = dynamic_cast<vx::Processor*> (s->proc.get())) { v->setValue ("b2on", 1); v->setValue ("b2gain", 4.5f); }
        AudioBuffer<float> b (2, BS); VoiceSignal g; g.fill (b);
        a.process (b, BS);
        auto x = a.toXml ("MIC");
        FxChain c; c.prepare (SR, BS);
        c.fromXml (*x);
        bool ok = c.size() == (int) vx::catalogue().size();
        for (int i = 0; ok && i < c.size(); ++i) ok = c.get (i)->kind == "vx." + vx::catalogue()[(size_t) i].id && c.get (i)->proc != nullptr;
        float g2 = 0; if (auto s = c.get (0)) if (auto* v = dynamic_cast<vx::Processor*> (s->proc.get())) g2 = v->value ("b2gain");
        L.check (ok && std::abs (g2 - 4.5f) < 1e-3f, "all 10 as FX slots, saved and restored through the session XML", String (c.size()) + " slots, EQ band 2 " + String (g2, 2) + " dB");
        L.check (allFinite (b), "chain of all 10 processes cleanly");
    }

    L.out ("");
    L.out ("VX SELFTEST " + String (L.fail == 0 ? "PASSED" : "FAILED") + "  " + String (L.pass) + " passed, " + String (L.fail) + " failed");
    return L.fail == 0 ? 0 : 1;
}

//==============================================================================
static void writePng (const Image& img, const File& f)
{
    f.deleteFile();
    FileOutputStream os (f);
    if (os.openedOk()) PNGImageFormat().writeImageToStream (img, os);
}

int runVxSnapshots (const File& dir)
{
    dir.createDirectory();
    StringArray log;
    const auto progressFile = dir.getChildFile ("snapshots.txt");
    auto step = [&] (const String& t) { log.add (t); progressFile.replaceWithText (log.joinIntoString ("\r\n")); };
    step ("start");
    VoxLookAndFeel lnf;
    LookAndFeel::setDefaultLookAndFeel (&lnf);
    step ("look and feel");
    const std::map<String, int> showPreset { { "eq", 1 }, { "comp", 2 }, { "gate", 1 }, { "deess", 1 }, { "limit", 1 }, { "verb", 2 },
                                             { "echo", 1 }, { "saturate", 2 }, { "voice", 1 }, { "tune", 0 }, { "denoise", 1 }, { "vocode", 2 } };
    for (auto& info : vx::catalogue())
    {
        auto p = make (info.id);
        if (auto it = showPreset.find (info.id); it != showPreset.end()) p->applyPreset (it->second);
        if (info.id == "eq") { p->setValue ("autogain", 1); }
        AudioBuffer<float> b (2, BS); MidiBuffer m;
        step ("editor " + info.id);
        std::unique_ptr<AudioProcessorEditor> ed (p->createEditor());
        auto* ve = dynamic_cast<vx::ui::Editor*> (ed.get());
        step ("  made " + String (ed->getWidth()) + "x" + String (ed->getHeight()));
        const int w0 = ed->getWidth(), h0 = ed->getHeight();
        for (float s : { 1.0f, 1.35f })
        {
            ed->setSize (roundToInt (w0 * s), roundToInt (h0 * s));
            VoiceSignal g;
            for (int k = 0; k < 270; ++k)   // 2.7 s of audio (ends mid-syllable), a display update every 50 ms
            {
                g.fill (b);
                if (info.id == "limit") b.applyGain (5.0f);
                p->processBlock (b, m);
                if (k % 5 == 4 && ve != nullptr) ve->pump();
            }
            const auto f = dir.getChildFile ("vx-" + info.id + "-" + String (ed->getWidth()) + "x" + String (ed->getHeight()) + ".png");
            writePng (ed->createComponentSnapshot (ed->getLocalBounds()), f);
            step ("  " + f.getFileName());
        }
        ed.reset();
    }
    // the plugin manager and the picker (with whatever the scanner test cached)
    PluginManager::cacheFileOverride = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-plugins-test.xml");
    PluginManager::get().load();
    step ("plugin manager");
    writePng (renderPluginManager (1000, 640), dir.getChildFile ("plugin-manager.png"));
    step ("picker");
    writePng (renderPluginPicker ({}), dir.getChildFile ("plugin-picker.png"));
    writePng (renderPluginPicker ("comp"), dir.getChildFile ("plugin-picker-search.png"));
    LookAndFeel::setDefaultLookAndFeel (nullptr);
    step ("done");
    return 0;
}

//==============================================================================
int runPluginScanTest (const File& logFile)
{
    Log L; L.file = logFile;
    const auto cache = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-plugins-test.xml");
    cache.deleteFile();
    PluginManager::cacheFileOverride = cache;
    auto& pm = PluginManager::get();
    pm.timeoutMs = 6000;
    pm.load();
    L.out ("Plugin manager test. Cache: " + cache.getFullPathName());

    const auto folders = PluginManager::defaultFolders();
    const auto files = PluginManager::listPluginFiles (folders);
    int n32 = 0, n64 = 0;
    for (auto& f : files) { const int a = PluginManager::archOf (File (f)); if (a == 32) ++n32; else if (a == 64) ++n64; }
    L.out ("Default folders: " + String (folders.size()) + ", plugin files: " + String (files.size()) + " (" + String (n64) + " 64-bit, " + String (n32) + " 32-bit)");
    L.check (files.size() > 0, "finds plugin files in the default folders");

    // a few real files (64-bit VST3 and VST2, and a 32-bit one if there is one) + a crashing and a hanging fake
    StringArray pick;
    for (auto& f : files) if (f.endsWithIgnoreCase (".vst3") && pick.size() < 4) pick.add (f);
    for (auto& f : files) if (f.endsWithIgnoreCase (".dll") && PluginManager::archOf (File (f)) == 64 && pick.size() < 7) pick.add (f);
    for (auto& f : files) if (PluginManager::archOf (File (f)) == 32) { pick.add (f); break; }
    pick.add ("VOXDECK_TEST_CRASH");
    pick.add ("VOXDECK_TEST_HANG");
    for (auto& p : pick) L.out ("  queue: " + p);
    const auto t0 = Time::getMillisecondCounter();
    pm.scanFiles (pick);
    pm.waitForScan (180000);
    const auto ms = Time::getMillisecondCounter() - t0;
    L.check (! pm.isScanning(), "scan finished", String (ms) + " ms for " + String (pick.size()) + " files, " + String (pm.maxJobs) + " at a time");

    auto recs = pm.fileRecords();
    auto statusOf = [&recs] (const String& p) { for (auto& r : recs) if (r.path == p) return r.status; return PluginManager::Status::pending; };
    L.check (statusOf ("VOXDECK_TEST_CRASH") == PluginManager::Status::crashed, "a plugin that crashes is blacklisted (and VoxDeck is still here)");
    L.check (statusOf ("VOXDECK_TEST_HANG") == PluginManager::Status::timedOut, "a plugin that hangs is killed after the timeout and blacklisted");
    int okCount = 0;
    for (auto& r : recs)
    {
        L.out ("  " + String (r.status == PluginManager::Status::ok ? "ok      " : r.status == PluginManager::Status::needsBridge ? "32-bit  " : "BLOCKED ")
               + (File::isAbsolutePath (r.path) ? File (r.path).getFileName() : r.path) + "  (" + String (r.bits) + "-bit) " + r.error);
        if (r.status == PluginManager::Status::ok) ++okCount;
    }
    L.check (okCount >= 1, "real plugins described in the child process", String (okCount) + " ok");
    for (auto& e : pm.entries())
        L.out ("    " + e.desc.name + "  |  " + e.desc.manufacturerName + "  |  " + e.formatTag() + "  |  " + e.category);

    // favourites + recents + search
    auto all = pm.search ({});
    if (all.size() >= 2)
    {
        const auto favId = all.back().id(), usedId = all.front().id();
        pm.setFavourite (favId, true);
        pm.markUsed (usedId);
        auto again = pm.search ({});
        L.check (again.front().id() == favId, "favourites sort first");
        auto rec = pm.search ({}, "*recent");
        L.check (! rec.empty() && rec.front().id() == usedId, "recently used is remembered");
        const auto word = again.front().desc.name.substring (0, 3);
        auto s = pm.search (word);
        L.check (! s.empty(), "search-as-you-type finds \"" + word + "\"", String ((int) s.size()) + " hits");
    }
    // retry keeps a crasher blacklisted
    pm.retry ("VOXDECK_TEST_CRASH");
    pm.waitForScan (30000);
    recs = pm.fileRecords();
    L.check (statusOf ("VOXDECK_TEST_CRASH") == PluginManager::Status::crashed, "Retry runs it again (still crashes, still blocked)");

    // the cache file
    pm.save();
    auto xml = parseXML (cache);
    int cachedEntries = 0;
    if (xml != nullptr) if (auto* pl = xml->getChildByName ("PLUGINS")) cachedEntries = pl->getNumChildElements();
    L.check (xml != nullptr && cachedEntries == (int) pm.entries().size(), "cache written (" + cache.getFileName() + ")", String (cachedEntries) + " entries, " + String ((int) cache.getSize()) + " bytes");

    // categories
    auto cat = [] (const String& name, const String& vst3Cat = {}) { PluginDescription d; d.name = name; d.category = vst3Cat; return PluginManager::categorise (d); };
    const bool cats = cat ("Pro-Q 3") == "EQ" && cat ("Something", "Fx|Dynamics") == "Dynamics" && cat ("ValhallaVintageVerb") == "Reverb"
                   && cat ("EchoBoy") == "Delay" && cat ("Auto-Tune Access") == "Pitch" && cat ("Pro-DS") == "Dynamics" && cat ("RoughRider3") == "Dynamics"
                   && cat ("Decapitator") == "Saturation" && cat ("Plain thing") == "Other";
    L.check (cats, "categories from VST3 tags and names");

    L.out ("");
    L.out ("PLUGIN SCAN TEST " + String (L.fail == 0 ? "PASSED" : "FAILED") + "  " + String (L.pass) + " passed, " + String (L.fail) + " failed");
    return L.fail == 0 ? 0 : 1;
}
