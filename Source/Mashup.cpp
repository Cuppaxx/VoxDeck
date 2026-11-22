#include "Mashup.h"
#include <cmath>
#include <cstring>
#include <complex>
#include <map>

namespace Mashup
{
using cpx = std::complex<float>;
static constexpr double kTwoPi = juce::MathConstants<double>::twoPi;

static inline double princarg (double a) { return a - kTwoPi * std::floor ((a + juce::MathConstants<double>::pi) / kTwoPi); }

static int log2Exact (int n) { int o = 0; while ((1 << o) < n) ++o; return o; }

static std::vector<float> periodicHann (int n)
{
    std::vector<float> w ((size_t) n);
    for (int i = 0; i < n; ++i) w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (kTwoPi * i / n));
    return w;
}

// Linear interpolation into a vector (0 outside).
static inline float at (const std::vector<float>& v, double x)
{
    if (x < 0.0) return 0.0f;
    const auto i = (size_t) x;
    if (i + 1 >= v.size()) return i < v.size() ? v[i] : 0.0f;
    const float f = (float) (x - (double) i);
    return v[i] + f * (v[i + 1] - v[i]);
}

//==============================================================================
// Tempo detection
//==============================================================================
double TempoInfo::gridBeatAtOrAfter (double t) const
{
    const double p = beatPeriod();
    const double k = std::ceil ((t - gridPhaseSec) / p - 1.0e-6);
    return gridPhaseSec + k * p;
}

double foldTo (double bpm, double reference)
{
    if (bpm <= 0.0 || reference <= 0.0) return bpm;
    while (bpm < reference / std::sqrt (2.0)) bpm *= 2.0;
    while (bpm > reference * std::sqrt (2.0)) bpm /= 2.0;
    return bpm;
}

// Prior for the octave choice: 1 inside 80-160 BPM, falling off (gaussian in octaves) outside it.
static double octavePrior (double bpm)
{
    if (bpm <= 0.0) return 0.0;
    const double o = bpm < 80.0 ? std::log2 (80.0 / bpm) : bpm > 160.0 ? std::log2 (bpm / 160.0) : 0.0;
    return std::exp (-o * o / (2.0 * 0.2 * 0.2));
}

TempoInfo detectTempo (const juce::AudioBuffer<float>& audio, double sr, double startSec, const std::atomic<bool>* cancel)
{
    TempoInfo info;
    info.analysedFrom = startSec;
    const int len = audio.getNumSamples();
    info.analysedSec = len / juce::jmax (1.0, sr);
    if (sr <= 0.0 || len < (int) (sr * 6.0)) { info.error = "Too short to find a tempo (needs 6 s or more)"; return info; }
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load(); };

    // ---- onset strength: log-magnitude spectral flux in 4 bands, each normalised to its own mean
    const int N = sr > 60000.0 ? 2048 : 1024;
    const int hop = N / 4;
    const double fr = sr / hop;                       // envelope frames per second
    // mono mix, after one frame of silence so a hit right at the start still counts as an onset
    const int pad = N;
    std::vector<float> x ((size_t) (len + pad), 0.0f);
    const int nch = juce::jmax (1, audio.getNumChannels());
    for (int c = 0; c < nch; ++c)
    {
        const float* s = audio.getReadPointer (juce::jmin (c, audio.getNumChannels() - 1));
        for (int i = 0; i < len; ++i) x[(size_t) (i + pad)] += s[i] / (float) nch;
    }
    const int xlen = len + pad;
    const int frames = (xlen - N) / hop + 1;
    juce::dsp::FFT fft (log2Exact (N));
    const auto win = periodicHann (N);
    std::vector<cpx> buf ((size_t) N), spec ((size_t) N);
    const int half = N / 2;
    std::vector<float> prevL ((size_t) half + 1, 0.0f), L ((size_t) half + 1);
    const double edgesHz[] = { 30.0, 150.0, 800.0, 4000.0, sr * 0.5 };
    constexpr int numBands = 4;
    int bandLo[numBands], bandHi[numBands];
    for (int b = 0; b < numBands; ++b)
    {
        bandLo[b] = juce::jlimit (1, half, (int) std::floor (edgesHz[b] * N / sr));
        bandHi[b] = juce::jlimit (bandLo[b] + 1, half + 1, (int) std::floor (edgesHz[b + 1] * N / sr));
    }
    std::vector<std::vector<float>> flux (numBands, std::vector<float> ((size_t) frames, 0.0f));
    for (int n = 0; n < frames; ++n)
    {
        if ((n & 255) == 0 && cancelled()) { info.error = "cancelled"; return info; }
        const float* src = x.data() + (size_t) n * (size_t) hop;
        for (int i = 0; i < N; ++i) buf[(size_t) i] = cpx (src[i] * win[(size_t) i], 0.0f);
        fft.perform (reinterpret_cast<juce::dsp::Complex<float>*> (buf.data()), reinterpret_cast<juce::dsp::Complex<float>*> (spec.data()), false);
        for (int k = 0; k <= half; ++k) L[(size_t) k] = std::log1p (100.0f * std::abs (spec[(size_t) k]));
        for (int b = 0; b < numBands; ++b)
            {
                float f = 0.0f;
                for (int k = bandLo[b]; k < bandHi[b]; ++k) f += juce::jmax (0.0f, L[(size_t) k] - prevL[(size_t) k]);
                flux[(size_t) b][(size_t) n] = f;
            }
        std::swap (L, prevL);
    }
    std::vector<float> onset ((size_t) frames, 0.0f), low ((size_t) frames, 0.0f);
    for (int b = 0; b < numBands; ++b)
    {
        double mean = 0.0;
        for (auto v : flux[(size_t) b]) mean += v;
        mean /= frames;
        if (mean <= 1.0e-9) continue;
        for (int n = 0; n < frames; ++n)
        {
            const float v = (float) (flux[(size_t) b][(size_t) n] / mean);
            onset[(size_t) n] += v;
            if (b == 0) low[(size_t) n] = v;
        }
    }
    // remove the slow trend (local mean over ~0.5 s), keep the positive part, smooth a touch
    auto detrend = [&] (std::vector<float>& e)
    {
        const int w = juce::jmax (2, (int) (fr * 0.25));
        std::vector<double> pre ((size_t) frames + 1, 0.0);
        for (int n = 0; n < frames; ++n) pre[(size_t) n + 1] = pre[(size_t) n] + e[(size_t) n];
        std::vector<float> o ((size_t) frames);
        for (int n = 0; n < frames; ++n)
        {
            const int a = juce::jmax (0, n - w), b = juce::jmin (frames, n + w + 1);
            o[(size_t) n] = juce::jmax (0.0f, e[(size_t) n] - (float) ((pre[(size_t) b] - pre[(size_t) a]) / (b - a)));
        }
        for (int n = 0; n < frames; ++n)
            e[(size_t) n] = 0.25f * o[(size_t) juce::jmax (0, n - 1)] + 0.5f * o[(size_t) n] + 0.25f * o[(size_t) juce::jmin (frames - 1, n + 1)];
    };
    detrend (onset);
    detrend (low);
    double total = 0.0;
    for (auto v : onset) total += v;
    if (total <= 1.0e-6) { info.error = "No beats found (silent?)"; return info; }

    // ---- autocorrelation of the onset envelope (mean removed, unbiased)
    const double mean = total / frames;
    std::vector<float> o0 ((size_t) frames);
    for (int n = 0; n < frames; ++n) o0[(size_t) n] = (float) (onset[(size_t) n] - mean);
    const int maxLag = juce::jmin (frames - 1, (int) std::ceil (4.0 * 60.0 * fr / 40.0) + 2);
    std::vector<float> ac ((size_t) maxLag + 1, 0.0f);
    for (int l = 1; l <= maxLag; ++l)
    {
        if ((l & 63) == 0 && cancelled()) { info.error = "cancelled"; return info; }
        double s = 0.0;
        const float* a = o0.data();
        const float* b = o0.data() + l;
        const int cnt = frames - l;
        for (int n = 0; n < cnt; ++n) s += a[n] * b[n];
        ac[(size_t) l] = (float) juce::jmax (0.0, s / cnt);
    }
    // comb score: the beat lag and its multiples
    auto score = [&] (double bpm)
    {
        const double lag = 60.0 * fr / bpm;
        static const double wts[] = { 1.0, 0.5, 0.33, 0.25 };
        double s = 0.0;
        for (int k = 0; k < 4; ++k) { const double l = lag * (k + 1); if (l < maxLag) s += wts[k] * at (ac, l); }
        return s;
    };
    double best = -1.0, bestBpm = 120.0;
    for (double b = 60.0; b <= 200.0; b += 0.05)
    {
        const double s = score (b);
        if (s > best) { best = s; bestBpm = b; }
    }
    info.rawBpm = bestBpm;
    double ac0 = 0.0;
    for (auto v : o0) ac0 += (double) v * v;
    ac0 /= frames;

    // ---- octave choice: x0.5 / x1 / x2, weighted by the 80-160 prior
    double chosen = bestBpm, chosenScore = -1.0;
    for (double m : { 0.5, 1.0, 2.0 })
    {
        const double c = bestBpm * m;
        if (c < 40.0 || c > 300.0) continue;
        // the best comb score within +-2% of the candidate (the multiple may sit slightly off)
        double cs = 0.0, cb = c;
        for (double d = -0.02; d <= 0.02; d += 0.002) { const double s = score (c * (1.0 + d)); if (s > cs) { cs = s; cb = c * (1.0 + d); } }
        const double w = cs * octavePrior (cb);
        if (w > chosenScore) { chosenScore = w; chosen = cb; }
    }

    // ---- refine tempo + phase: pulse-train fit over the whole analysed stretch
    double fineBpm = chosen, fineScore = -1.0, phase = 0.0;
    auto pulse = [&] (double bpm, double& bestPhase)
    {
        const double P = 60.0 * fr / bpm;
        const int beats = (int) ((frames - 1) / P);
        double bs = -1.0;
        for (double ph = 0.0; ph < P; ph += 0.5)
        {
            double s = 0.0;
            for (int k = 0; k < beats; ++k) s += at (onset, ph + k * P);
            if (s > bs) { bs = s; bestPhase = ph; }
        }
        return bs / juce::jmax (1, beats);
    };
    for (double b = chosen - 1.5; b <= chosen + 1.5; b += 0.02)
    {
        if (cancelled()) { info.error = "cancelled"; return info; }
        double ph = 0.0;
        const double s = pulse (b, ph);
        if (s > fineScore) { fineScore = s; fineBpm = b; phase = ph; }
    }
    for (double b = fineBpm - 0.03; b <= fineBpm + 0.03; b += 0.005)   // last digit
    {
        double ph = 0.0;
        const double s = pulse (b, ph);
        if (s > fineScore) { fineScore = s; fineBpm = b; phase = ph; }
    }
    {
        // songs made in a DAW sit on a whole BPM: take it when it fits the beats as well as the fine value
        // (compared with a fine phase search around the phase found: 0.5-frame phase steps can favour a hair-off tempo)
        auto finePulse = [&] (double bpm, double ph0, double& bestPh)
        {
            const double Pf = 60.0 * fr / bpm;
            const int nb = (int) ((frames - 1 - (ph0 + 1.0)) / Pf);
            double bs = -1.0;
            for (double ph = juce::jmax (0.0, ph0 - 1.0); ph <= ph0 + 1.0; ph += 0.05)
            {
                double s = 0.0;
                for (int k = 0; k < nb; ++k) s += at (onset, ph + k * Pf);
                s /= juce::jmax (1, nb);
                if (s > bs) { bs = s; bestPh = ph; }
            }
            return bs;
        };
        const double whole = std::round (fineBpm);
        if (std::abs (whole - fineBpm) < 0.05)
        {
            double phF = phase, phW = phase;
            const double sF = finePulse (fineBpm, phase, phF), sW = finePulse (whole, phase, phW);
            if (sW >= sF * 0.995) { fineBpm = whole; phase = phW; fineScore = juce::jmax (fineScore, sW); }
        }
    }
    info.bpm = fineBpm;
    // confidence: how periodic the envelope is at the chosen beat (autocorrelation / energy) and how much of it
    // sits on the grid (on-grid mean / overall mean)
    info.periodicity = juce::jlimit (0.0, 1.0, score (fineBpm) / (2.08 * juce::jmax (1.0e-12, ac0)));
    info.gridContrast = fineScore / juce::jmax (1.0e-12, mean);
    info.confidence = juce::jlimit (0.0, 1.0, 0.5 * juce::jlimit (0.0, 1.0, (info.periodicity - 0.1) / 0.4)
                                             + 0.5 * juce::jlimit (0.0, 1.0, (info.gridContrast - 3.5) / 8.0));

    // ---- the grid in seconds; correct the flux bias with the waveform (where the energy actually jumps)
    const double P = 60.0 * fr / fineBpm;
    const double periodSec = 60.0 / fineBpm;
    auto frameTime = [&] (double f) { return (f * hop + N * 0.5 - pad) / sr; };   // buffer time of an envelope frame
    std::vector<double> pre ((size_t) xlen + 1, 0.0);
    for (int i = 0; i < xlen; ++i) pre[(size_t) i + 1] = pre[(size_t) i] + (double) x[(size_t) i] * x[(size_t) i];
    const int wE = juce::jmax (8, (int) (sr * 0.004));
    auto onsetNear = [&] (double t, double& out)
    {
        const int c = (int) (t * sr) + pad, r = (int) (sr * 0.04);
        double bestRise = 0.0; int bi = -1;
        for (int i = juce::jmax (wE, c - r); i < juce::jmin (xlen - wE, c + r); ++i)
        {
            const double after = pre[(size_t) (i + wE)] - pre[(size_t) i], before = pre[(size_t) i] - pre[(size_t) (i - wE)];
            const double rise = after - 2.0 * before;
            if (rise > bestRise) { bestRise = rise; bi = i; }
        }
        if (bi < 0) return false;
        out = (bi - pad) / sr;
        return true;
    };
    const int beats = (int) ((frames - 1 - phase) / P) + 1;
    std::vector<float> strength ((size_t) juce::jmax (1, beats)), lowStr ((size_t) juce::jmax (1, beats));
    for (int k = 0; k < beats; ++k)
    {
        const double f = phase + k * P;
        float s = 0.0f, l = 0.0f;
        for (int d = -2; d <= 2; ++d) { s = juce::jmax (s, at (onset, f + d)); l = juce::jmax (l, at (low, f + d)); }
        strength[(size_t) k] = s; lowStr[(size_t) k] = l;
    }
    auto sorted = strength;
    std::sort (sorted.begin(), sorted.end());
    const float ref = sorted[(size_t) juce::jlimit (0, (int) sorted.size() - 1, (int) (sorted.size() * 0.75))];
    int k0 = 0;
    while (k0 < beats - 1 && strength[(size_t) k0] < 0.3f * ref) ++k0;

    double gridSec = frameTime (phase);
    {
        std::vector<double> offs;
        for (int k = k0; k < beats && offs.size() < 24; ++k)
        {
            if (strength[(size_t) k] < 0.5f * ref) continue;
            const double t = gridSec + k * periodSec;
            double o = 0.0;
            if (onsetNear (t, o)) offs.push_back (o - t);
        }
        if (! offs.empty())
        {
            std::sort (offs.begin(), offs.end());
            const double bias = offs[offs.size() / 2];
            if (std::abs (bias) < 0.04) gridSec += bias;
        }
    }
    info.gridPhaseSec = startSec + gridSec;
    info.firstBeatSec = info.gridPhaseSec + k0 * periodSec;
    // downbeat: the bar position (of 4) with the most low-band onset energy
    double bar[4] {};
    for (int k = k0; k < beats; ++k) bar[(k - k0) % 4] += lowStr[(size_t) k];
    int bj = 0;
    for (int j = 1; j < 4; ++j) if (bar[j] > bar[bj] * 1.05) bj = j;
    info.downbeatSec = info.firstBeatSec + bj * periodSec;
    info.ok = true;
    return info;
}

TempoInfo detectTempo (const juce::File& f, juce::AudioFormatManager& fm, double fromSec, double maxSeconds, const std::atomic<bool>* cancel)
{
    TempoInfo info;
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr || r->sampleRate <= 0.0) { info.error = "Can't read " + f.getFileName(); return info; }
    const auto start = juce::jlimit ((juce::int64) 0, r->lengthInSamples, (juce::int64) (fromSec * r->sampleRate));
    const auto n = (int) juce::jmin (r->lengthInSamples - start, (juce::int64) (maxSeconds * r->sampleRate));
    if (n <= 0) { info.error = "Nothing to analyse"; return info; }
    const int ch = (int) juce::jlimit (1u, 2u, r->numChannels);
    juce::AudioBuffer<float> buf (ch, n);
    r->read (&buf, 0, n, start, true, ch > 1);
    return detectTempo (buf, r->sampleRate, start / r->sampleRate, cancel);
}

TempoInfo detectTempoCached (const juce::File& f, juce::AudioFormatManager& fm, double fromSec, const std::atomic<bool>* cancel)
{
    static juce::CriticalSection lock;
    static std::map<juce::String, TempoInfo> cache;
    const auto key = f.getFullPathName() + "|" + juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds())
                   + "|" + juce::String (juce::roundToInt (fromSec * 1000.0));
    {
        const juce::ScopedLock sl (lock);
        auto it = cache.find (key);
        if (it != cache.end()) return it->second;
    }
    auto info = detectTempo (f, fm, fromSec, 90.0, cancel);
    if (info.error != "cancelled")
    {
        const juce::ScopedLock sl (lock);
        if (cache.size() > 64) cache.clear();
        cache[key] = info;
    }
    return info;
}

//==============================================================================
// Time stretch
//==============================================================================
namespace
{
    // a growable FIFO of floats with an absolute index for its front sample
    struct Fifo
    {
        std::vector<float> d;
        size_t r = 0;
        juce::int64 base = 0;                         // absolute index of d[r]
        size_t size() const { return d.size() - r; }
        juce::int64 end() const { return base + (juce::int64) size(); }
        float get (juce::int64 i) const { return (i < base || i >= end()) ? 0.0f : d[r + (size_t) (i - base)]; }
        void push (float v) { d.push_back (v); }
        void dropBefore (juce::int64 i)
        {
            if (i <= base) return;
            const auto n = (size_t) juce::jmin ((juce::int64) size(), i - base);
            r += n; base += (juce::int64) n;
            if (r > 65536 && r > d.size() / 2) { d.erase (d.begin(), d.begin() + (std::ptrdiff_t) r); r = 0; }
        }
    };
}

struct Stretcher::Impl
{
    int C = 1;
    double alpha = 1.0, pitch = 1.0, alphaS = 1.0;   // total ratio, pitch factor, phase-vocoder ratio
    int N = 2048, Hs = 512, half = 1024;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> win;
    float outScale = 1.0f;

    std::vector<Fifo> in, s1, out;                   // input, stretched, final (s1 == out when there's no pitch shift)
    juce::int64 inTotal = 0;
    bool finished = false;

    juce::int64 m = 0, prevA = 0;
    bool firstFrame = true;
    int sinceReset = 100;
    float prevFrac = 0.0f;
    std::vector<double> prevPh, synPh, prevSynStore;
    std::vector<float> prevMag, mag;
    std::vector<double> ph;
    std::vector<std::vector<float>> ola;
    std::vector<std::vector<cpx>> X;
    std::vector<cpx> tmpIn, tmpOut, rot;
    std::vector<int> peaks;
    juce::int64 s1Final = 0, s1Total = -1;
    int resets = 0;

    // resampler (pitch != 1)
    bool resample = false;
    double fc = 1.0;
    int Z = 12, W = 12;
    std::vector<float> kernel;                       // K(v), v in [0, Z], 512 steps per unit
    std::vector<float> weights;
    juce::int64 outIdx = 0, outTotal = -1;

    Impl (int channels, double sr, double ratio, double semis)
    {
        C = juce::jlimit (1, 2, channels);
        pitch = std::pow (2.0, semis / 12.0);
        alpha = juce::jlimit (0.2, 5.0, ratio);
        alphaS = juce::jlimit (0.2, 5.0, alpha * pitch);
        N = sr > 60000.0 ? 4096 : 2048;
        Hs = N / 4; half = N / 2;
        fft = std::make_unique<juce::dsp::FFT> (log2Exact (N));
        win = periodicHann (N);
        tmpIn.resize ((size_t) N); tmpOut.resize ((size_t) N);
        // FFT round trip gain (forward + inverse), measured once
        {
            std::fill (tmpIn.begin(), tmpIn.end(), cpx (0.0f, 0.0f));
            tmpIn[3] = cpx (1.0f, 0.0f);
            fft->perform (reinterpret_cast<juce::dsp::Complex<float>*> (tmpIn.data()), reinterpret_cast<juce::dsp::Complex<float>*> (tmpOut.data()), false);
            fft->perform (reinterpret_cast<juce::dsp::Complex<float>*> (tmpOut.data()), reinterpret_cast<juce::dsp::Complex<float>*> (tmpIn.data()), true);
            const float g = std::abs (tmpIn[3]);
            // Hann analysis * Hann synthesis at 75% overlap sums to 1.5
            outScale = 1.0f / (juce::jmax (1.0e-9f, g) * 1.5f);
        }
        in.resize ((size_t) C); s1.resize ((size_t) C); out.resize ((size_t) C);
        prevPh.assign ((size_t) half + 1, 0.0); prevSynStore.assign ((size_t) half + 1, 0.0); synPh.assign ((size_t) half + 1, 0.0); ph.assign ((size_t) half + 1, 0.0);
        prevMag.assign ((size_t) half + 1, 0.0f); mag.assign ((size_t) half + 1, 0.0f);
        ola.assign ((size_t) C, std::vector<float> ((size_t) N, 0.0f));
        X.assign ((size_t) C, std::vector<cpx> ((size_t) N));

        resample = std::abs (pitch - 1.0) > 1.0e-6;
        if (resample)
        {
            fc = juce::jmin (1.0, 1.0 / pitch) * 0.96;
            W = (int) std::ceil (Z / fc) + 1;
            kernel.resize ((size_t) (Z * 512 + 2));
            const double beta = 7.5, i0b = juce::dsp::SpecialFunctions::besselI0 (beta);
            for (size_t i = 0; i < kernel.size(); ++i)
            {
                const double v = (double) i / 512.0;
                const double sinc = v < 1.0e-9 ? 1.0 : std::sin (juce::MathConstants<double>::pi * v) / (juce::MathConstants<double>::pi * v);
                const double t = v / Z;
                const double kw = t >= 1.0 ? 0.0 : juce::dsp::SpecialFunctions::besselI0 (beta * std::sqrt (1.0 - t * t)) / i0b;
                kernel[i] = (float) (sinc * kw);
            }
        }
    }

    juce::int64 frameStart (juce::int64 frame) const { return (juce::int64) std::llround ((double) frame * Hs / alphaS) - N / 2; }
    std::vector<Fifo>& stage1Out() { return resample ? s1 : out; }

    float inputAt (int c, juce::int64 i) const { return (i < 0 || i >= inTotal) ? 0.0f : in[(size_t) c].get (i); }

    void processFrame()
    {
        const juce::int64 a = frameStart (m);
        for (int c = 0; c < C; ++c)
        {
            for (int n = 0; n < N; ++n) tmpIn[(size_t) n] = cpx (inputAt (c, a + n) * win[(size_t) n], 0.0f);
            fft->perform (reinterpret_cast<juce::dsp::Complex<float>*> (tmpIn.data()), reinterpret_cast<juce::dsp::Complex<float>*> (X[(size_t) c].data()), false);
        }
        float maxMag = 0.0f;
        for (int k = 0; k <= half; ++k)
        {
            cpx r = X[0][(size_t) k];
            for (int c = 1; c < C; ++c) r += X[(size_t) c][(size_t) k];
            mag[(size_t) k] = std::abs (r);
            ph[(size_t) k] = std::arg (r);
            maxMag = juce::jmax (maxMag, mag[(size_t) k]);
        }
        // drum hit: a large share of the (audible) bins jumped by 3+ dB since the last frame
        const float floorMag = juce::jmax (1.0e-6f, maxMag * 1.0e-3f);
        int active = 0, rising = 0;
        for (int k = 1; k < half; ++k)
        {
            if (mag[(size_t) k] < floorMag && prevMag[(size_t) k] < floorMag) continue;
            ++active;
            if (mag[(size_t) k] > 1.41f * prevMag[(size_t) k]) ++rising;
        }
        const float frac = active > 0 ? (float) rising / (float) active : 0.0f;
        const bool transient = ! firstFrame && frac > 0.35f && frac > prevFrac && sinceReset > 2;
        prevFrac = frac;
        ++sinceReset;

        if (firstFrame || transient)
        {
            for (int k = 0; k <= half; ++k) synPh[(size_t) k] = ph[(size_t) k];
            if (transient) { ++resets; sinceReset = 0; }
        }
        else
        {
            const double Ha = (double) (a - prevA);
            // peaks
            peaks.clear();
            for (int k = 2; k < half - 1; ++k)
            {
                const float v = mag[(size_t) k];
                if (v > floorMag && v > mag[(size_t) k - 1] && v >= mag[(size_t) k + 1] && v > mag[(size_t) k - 2] && v >= mag[(size_t) k + 2])
                    peaks.push_back (k);
            }
            if (peaks.empty()) peaks.push_back (1);
            for (int k : peaks)
            {
                const double omega = kTwoPi * k / N;
                const double dphi = princarg (ph[(size_t) k] - prevPh[(size_t) k] - omega * Ha);
                const double inst = omega + dphi / juce::jmax (1.0, Ha);
                synPh[(size_t) k] = prevSynStore[(size_t) k] + inst * Hs;
            }
            // identity phase locking: every bin keeps its phase relation to the peak it belongs to
            size_t pi = 0;
            for (int k = 0; k <= half; ++k)
            {
                while (pi + 1 < peaks.size() && k > (peaks[pi] + peaks[pi + 1]) / 2) ++pi;
                const int p = peaks[pi];
                if (k != p) synPh[(size_t) k] = synPh[(size_t) p] + (ph[(size_t) k] - ph[(size_t) p]);
            }
        }
        // the same rotation for every channel keeps the stereo image
        rot.resize ((size_t) half + 1);
        for (int k = 0; k <= half; ++k)
        {
            const double a2 = synPh[(size_t) k] - ph[(size_t) k];
            rot[(size_t) k] = cpx ((float) std::cos (a2), (float) std::sin (a2));
        }
        for (int c = 0; c < C; ++c)
        {
            auto& Xc = X[(size_t) c];
            for (int k = 0; k <= half; ++k) Xc[(size_t) k] *= rot[(size_t) k];
            for (int k = 1; k < half; ++k) Xc[(size_t) (N - k)] = std::conj (Xc[(size_t) k]);
            fft->perform (reinterpret_cast<juce::dsp::Complex<float>*> (Xc.data()), reinterpret_cast<juce::dsp::Complex<float>*> (tmpOut.data()), true);
            auto& o = ola[(size_t) c];
            for (int n = 0; n < N; ++n) o[(size_t) n] += tmpOut[(size_t) n].real() * win[(size_t) n] * outScale;
        }
        for (int k = 0; k <= half; ++k) { prevPh[(size_t) k] = ph[(size_t) k]; prevSynStore[(size_t) k] = synPh[(size_t) k]; }
        std::swap (prevMag, mag);
        prevA = a;
        firstFrame = false;

        // the first Hs samples of the overlap-add buffer are final now
        const juce::int64 s = m * Hs - N / 2;
        auto& dst = stage1Out();
        for (int c = 0; c < C; ++c)
        {
            auto& o = ola[(size_t) c];
            for (int n = 0; n < Hs; ++n)
            {
                const juce::int64 idx = s + n;
                if (idx >= 0 && (s1Total < 0 || idx < s1Total)) dst[(size_t) c].push (o[(size_t) n]);
            }
            std::memmove (o.data(), o.data() + Hs, sizeof (float) * (size_t) (N - Hs));
            std::fill (o.begin() + (N - Hs), o.end(), 0.0f);
        }
        if (s + Hs > 0) s1Final = juce::jmax (s1Final, s1Total >= 0 ? juce::jmin (s + Hs, s1Total) : s + Hs);
        ++m;
        // input before the next frame is no longer needed
        const juce::int64 next = frameStart (m);
        for (auto& f : in) f.dropBefore (juce::jmax ((juce::int64) 0, next));
    }

    void resampleAvailable()
    {
        if (! resample) return;
        const bool s1Done = s1Total >= 0 && s1Final >= s1Total;
        const juce::int64 have = s1[0].end();   // absolute end of finished stretched samples
        while (outTotal < 0 || outIdx < outTotal)
        {
            const double t = (double) outIdx * pitch;
            const auto i0 = (juce::int64) std::floor (t);
            if (! s1Done && i0 + W + 1 >= have) break;
            if (s1Done && outTotal < 0) break;
            // the kernel weights once per output sample, shared by the channels
            const juce::int64 lo = i0 - W + 1;
            const int taps = 2 * W;
            weights.resize ((size_t) taps);
            for (int j = 0; j < taps; ++j)
            {
                const double v = std::abs (t - (double) (lo + j)) * fc * 512.0;
                const auto vi = (size_t) v;
                weights[(size_t) j] = vi + 1 >= kernel.size() ? 0.0f : kernel[vi] + (float) (v - (double) vi) * (kernel[vi + 1] - kernel[vi]);
            }
            for (int c = 0; c < C; ++c)
            {
                auto& f = s1[(size_t) c];
                float y = 0.0f;
                if (lo >= f.base && lo + taps <= f.end())
                {
                    const float* p = f.d.data() + f.r + (size_t) (lo - f.base);
                    for (int j = 0; j < taps; ++j) y += weights[(size_t) j] * p[j];
                }
                else
                    for (int j = 0; j < taps; ++j) y += weights[(size_t) j] * f.get (lo + j);
                out[(size_t) c].push ((float) (y * fc));
            }
            ++outIdx;
            for (auto& f : s1) f.dropBefore (i0 - W - 2);
        }
    }

    void pump()
    {
        for (;;)
        {
            if (s1Total >= 0 && s1Final >= s1Total) break;
            const juce::int64 a = frameStart (m);
            if (! finished && a + N > inTotal) break;
            processFrame();
        }
        resampleAvailable();
    }
};

Stretcher::Stretcher (int ch, double sr, double ratio, double semis) : impl (std::make_unique<Impl> (ch, sr, ratio, semis))
{
    for (auto& f : impl->out) f.base = 0;
    for (auto& f : impl->s1) f.base = 0;
}
Stretcher::~Stretcher() = default;

void Stretcher::push (const float* const* input, int n)
{
    if (impl->finished || n <= 0) return;
    for (int c = 0; c < impl->C; ++c)
    {
        auto& f = impl->in[(size_t) c];
        f.d.reserve (f.d.size() + (size_t) n);
        for (int i = 0; i < n; ++i) f.push (input[c][i]);
    }
    impl->inTotal += n;
    impl->pump();
    transientResets = impl->resets;
}

void Stretcher::finish()
{
    if (impl->finished) return;
    impl->finished = true;
    impl->s1Total = (juce::int64) std::llround ((double) impl->inTotal * impl->alphaS);
    impl->outTotal = impl->resample ? (juce::int64) std::llround ((double) impl->inTotal * impl->alpha) : impl->s1Total;
    impl->pump();
    transientResets = impl->resets;
}

int Stretcher::available() const
{
    auto n = (juce::int64) impl->out[0].size();
    if (! impl->resample && impl->outTotal >= 0) n = juce::jmin (n, impl->outTotal - outPulled);
    return (int) juce::jmax ((juce::int64) 0, n);
}

int Stretcher::pull (float* const* output, int maxN)
{
    const int n = juce::jmin (maxN, available());
    for (int c = 0; c < impl->C; ++c)
    {
        auto& f = impl->out[(size_t) c];
        for (int i = 0; i < n; ++i) output[c][i] = f.get (f.base + i);
        f.dropBefore (f.base + n);
    }
    outPulled += n;
    return n;
}

juce::AudioBuffer<float> Stretcher::process (const juce::AudioBuffer<float>& src, double sr, double ratio, double semis)
{
    const int C = juce::jlimit (1, 2, src.getNumChannels());
    Stretcher st (C, sr, ratio, semis);
    const auto expect = (int) std::llround (src.getNumSamples() * juce::jlimit (0.2, 5.0, ratio));
    juce::AudioBuffer<float> out (C, juce::jmax (1, expect));
    out.clear();
    int got = 0;
    const int block = 8192;
    std::vector<const float*> ip ((size_t) C);
    std::vector<float*> op ((size_t) C);
    auto drain = [&]
    {
        for (;;)
        {
            const int room = expect - got;
            if (room <= 0) break;
            for (int c = 0; c < C; ++c) op[(size_t) c] = out.getWritePointer (c, got);
            const int n = st.pull (op.data(), room);
            if (n <= 0) break;
            got += n;
        }
    };
    for (int pos = 0; pos < src.getNumSamples(); pos += block)
    {
        const int n = juce::jmin (block, src.getNumSamples() - pos);
        for (int c = 0; c < C; ++c) ip[(size_t) c] = src.getReadPointer (c, pos);
        st.push (ip.data(), n);
        drain();
    }
    st.finish();
    drain();
    return out;
}

bool renderRegion (const juce::File& src, juce::AudioFormatManager& fm, double startSec, double lenSec,
                   double ratio, double semis, const juce::File& outFile, int format,
                   const std::function<bool (double)>& progress, juce::String& err)
{
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (src));
    if (r == nullptr || r->sampleRate <= 0.0) { err = "Can't read " + src.getFileName(); return false; }
    const double sr = r->sampleRate;
    const auto start = juce::jlimit ((juce::int64) 0, r->lengthInSamples, (juce::int64) std::llround (startSec * sr));
    const auto len = juce::jmin (r->lengthInSamples - start, (juce::int64) std::llround (lenSec * sr));
    if (len < (juce::int64) (sr * 0.1)) { err = src.getFileName() + ": the clip is too short"; return false; }
    const int C = (int) juce::jlimit (1u, 2u, r->numChannels);
    ratio = juce::jlimit (0.2, 5.0, ratio);

    outFile.getParentDirectory().createDirectory();
    std::unique_ptr<juce::OutputStream> os (outFile.createOutputStream());
    if (os == nullptr) { err = "Can't write " + outFile.getFullPathName(); return false; }
    auto w = Playlist::createWriter (os, sr, C, format);
    if (w == nullptr) { os.reset(); outFile.deleteFile(); err = "Can't create the " + Playlist::formatName (format) + " writer"; return false; }

    Stretcher st (C, sr, ratio, semis);
    const auto expect = (juce::int64) std::llround ((double) len * ratio);
    const int fadeN = juce::jmax (1, (int) (sr * 0.004));   // 4 ms edge fades: a cut region never clicks
    juce::int64 written = 0;
    const int block = 32768;
    juce::AudioBuffer<float> inBuf (C, block), outBuf (C, block);
    bool ok = true;
    auto drain = [&]
    {
        for (;;)
        {
            const int n = st.pull (outBuf.getArrayOfWritePointers(), block);
            if (n <= 0) break;
            const int keep = (int) juce::jmin ((juce::int64) n, expect - written);
            for (int c = 0; c < C; ++c)
            {
                float* d = outBuf.getWritePointer (c);
                for (int i = 0; i < keep; ++i)
                {
                    const auto idx = written + i;
                    if (idx < fadeN) d[i] *= (float) idx / fadeN;
                    if (expect - 1 - idx < fadeN) d[i] *= (float) (expect - 1 - idx) / fadeN;
                }
            }
            if (keep > 0 && ! w->writeFromAudioSampleBuffer (outBuf, 0, keep)) { ok = false; err = "Disk write failed"; return; }
            written += keep;
        }
    };
    for (juce::int64 pos = 0; pos < len && ok; pos += block)
    {
        const int n = (int) juce::jmin ((juce::int64) block, len - pos);
        r->read (&inBuf, 0, n, start + pos, true, C > 1);
        st.push (inBuf.getArrayOfReadPointers(), n);
        drain();
        if (progress && ! progress ((double) (pos + n) / (double) len * 0.98)) { ok = false; err = "cancelled"; }
    }
    if (ok) { st.finish(); drain(); }
    w.reset();
    if (! ok) { outFile.deleteFile(); return false; }
    if (progress) progress (1.0);
    return true;
}

//==============================================================================
// The mashup
//==============================================================================
Song songFromClip (const Playlist::Clip& c, double secPerBeat)
{
    Song s;
    s.clipId = c.id;
    s.file = c.file;
    s.name = c.name;
    s.colour = c.colour;
    s.startBeat = c.startBeat;
    s.startSec = c.offsetSec;
    const double played = c.lengthBeats * secPerBeat * c.speed();
    s.lenSec = c.fileSeconds > 0.0 ? juce::jmin (played, c.fileSeconds - c.offsetSec) : played;
    s.level = c.gain;
    s.firstBeatSec = s.startSec;
    return s;
}

double firstBeatInRegion (const TempoInfo& info, double rs, double len)
{
    if (! info.ok) return rs;
    double t = info.firstBeatSec;
    if (t < rs - 0.02) t = info.gridBeatAtOrAfter (rs - 0.02);
    t = juce::jmax (t, rs);
    return t < rs + len ? t : rs;
}

Result render (const Settings& st, juce::AudioFormatManager& fm, const std::function<bool (double)>& progress)
{
    Result res;
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    const double target = juce::jlimit (30.0, 300.0, st.targetBpm);
    for (int i = 0; i < 2; ++i)
    {
        const auto& s = st.song[i];
        const double ratio = s.ratio (target);
        auto name = "Mashup - " + s.name.substring (0, 40).trim() + " (" + juce::String (target, 1) + " BPM";
        if (std::abs (s.semitones) > 0.01) name << (s.semitones > 0 ? ", +" : ", ") << juce::String (s.semitones, 1) << " st";
        name << ")";
        auto dir = st.outDir == juce::File() ? Playlist::recordingsFolder() : st.outDir;
        dir.createDirectory();
        auto out = dir.getNonexistentChildFile (juce::File::createLegalFileName (name), Playlist::extensionFor (st.format), false);
        juce::String err;
        auto part = [&] (double p) { return ! progress || progress ((i + p) * 0.5); };
        if (! renderRegion (s.file, fm, s.startSec, s.lenSec, ratio, s.semitones, out, st.format, part, err))
        {
            if (i == 1) res.file[0].deleteFile();
            res.error = err;
            return res;
        }
        res.file[i] = out;
        res.firstBeatOut[i] = juce::jmax (0.0, (s.firstBeatSec - s.startSec) * ratio);
    }
    res.renderMs = juce::Time::getMillisecondCounterHiRes() - t0;
    res.ok = true;
    return res;
}

bool place (Playlist::Arrangement& arr, Result& res, const Settings& st, juce::AudioFormatManager& fm)
{
    if (! res.ok) return false;
    const double target = juce::jlimit (30.0, 300.0, st.targetBpm);
    if (st.setProjectBpm && std::abs (arr.bpm - target) > 1.0e-6)
    {
        // like the toolbar's tempo change: audio clips keep their real length, so their length in beats follows
        const double ratio = target / arr.bpm;
        for (auto& c : arr.clips) c.lengthBeats *= ratio;
        arr.bpm = target;
    }
    const double spb = arr.secondsPerBeat();
    const double anchor = juce::jmin (st.song[0].startBeat, st.song[1].startBeat);
    double start[2] { anchor, anchor };
    if (st.alignBeats)
    {
        const double d = juce::jmax (res.firstBeatOut[0], res.firstBeatOut[1]);
        double beat = anchor + d / spb;
        if (st.setProjectBpm)   // the grid is the songs' tempo: put the shared first beat on a bar line
        {
            const double bar = juce::jmax (1, arr.beatsPerBar);
            beat = std::ceil (beat / bar - 1.0e-6) * bar;
        }
        for (int i = 0; i < 2; ++i) start[i] = beat - res.firstBeatOut[i] / spb;
    }
    // two tracks: empty ones first, else ones free over the mashup's span
    double lenBeats[2] {};
    for (int i = 0; i < 2; ++i)
    {
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (res.file[i]));
        if (r == nullptr) { res.error = "Can't read the rendered " + res.file[i].getFileName(); return false; }
        lenBeats[i] = (double) r->lengthInSamples / r->sampleRate / spb;
    }
    const double s0 = juce::jmin (start[0], start[1]), s1 = juce::jmax (start[0] + lenBeats[0], start[1] + lenBeats[1]);
    std::vector<int> picks;
    const int nt = (int) arr.tracks.size();
    for (int pass = 0; pass < 2 && picks.size() < 2; ++pass)
        for (int t = 0; t < nt && picks.size() < 2; ++t)
        {
            if (std::find (picks.begin(), picks.end(), t) != picks.end()) continue;
            bool busy = false;
            for (auto& c : arr.clips)
                if (c.track == t && (pass == 0 || (c.startBeat < s1 && c.startBeat + c.lengthBeats > s0))) { busy = true; break; }
            if (! busy) picks.push_back (t);
        }
    if (picks.size() < 2) { res.error = "No free playlist tracks for the mashup"; return false; }
    std::sort (picks.begin(), picks.end());
    for (int i = 0; i < 2; ++i)
    {
        auto* c = arr.addFile (res.file[i], picks[(size_t) i], juce::jmax (0.0, start[i]), fm, st.song[i].colour);
        if (c == nullptr) { res.error = "Can't add " + res.file[i].getFileName(); return false; }
        c->gain = st.song[i].level;
        c->name = st.song[i].name.substring (0, 28).trim() + " @" + juce::String (target, 1);
        res.newClipId[i] = c->id;
        res.track[i] = picks[(size_t) i];
        auto& tr = arr.tracks[(size_t) picks[(size_t) i]];
        if (tr.name.startsWith ("Track ")) tr.name = juce::String ("Mashup ") + (i == 0 ? "A" : "B");
    }
    return true;
}

//==============================================================================
// Test material
//==============================================================================
juce::AudioBuffer<float> synthSong (double bpm, double seconds, double sr, double swing, double intro, int seed, bool tones)
{
    const int n = (int) (seconds * sr);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    juce::Random rnd (seed);
    const double beat = 60.0 / bpm, step = beat / 4.0;
    auto add = [&] (int ch, double t, float v) { const int i = (int) t; if (i >= 0 && i < n) b.addSample (ch, i, v); };
    auto kick = [&] (double t0)
    {
        double phase = 0.0;
        const int len = (int) (0.4 * sr);
        const int i0 = (int) std::llround (t0 * sr);
        for (int i = 0; i < len; ++i)
        {
            const double t = i / sr;
            phase += kTwoPi * (45.0 + 90.0 * std::exp (-t / 0.04)) / sr;
            float v = (float) (0.9 * std::exp (-t / 0.22) * std::sin (phase));
            if (i < (int) (0.002 * sr)) v += 0.3f * (rnd.nextFloat() * 2.0f - 1.0f);
            add (0, i0 + i, v); add (1, i0 + i, v);
        }
    };
    auto snare = [&] (double t0)
    {
        const int len = (int) (0.25 * sr);
        const int i0 = (int) std::llround (t0 * sr);
        float last = 0.0f;
        for (int i = 0; i < len; ++i)
        {
            const double t = i / sr;
            const float nz = rnd.nextFloat() * 2.0f - 1.0f;
            const float hp = nz - last; last = nz;
            const float v = (float) (0.35 * std::exp (-t / 0.06) * std::sin (kTwoPi * 185.0 * t) + 0.32 * std::exp (-t / 0.09) * hp);
            add (0, i0 + i, v); add (1, i0 + i, v * 0.95f);
        }
    };
    auto hat = [&] (double t0, double decay, float amp)
    {
        const int len = (int) (decay * 4.0 * sr);
        const int i0 = (int) std::llround (t0 * sr);
        float last = 0.0f;
        for (int i = 0; i < len; ++i)
        {
            const float nz = rnd.nextFloat() * 2.0f - 1.0f;
            const float v = (float) (amp * std::exp (-(i / sr) / decay)) * (nz - last) * 0.5f;
            last = nz;
            add (0, i0 + i, v * 0.8f); add (1, i0 + i, v);
        }
    };
    const int steps = (int) ((seconds - intro) / step) + 1;
    for (int s = 0; s < steps; ++s)
    {
        double t = intro + s * step;
        const int pos = s % 16;
        if (pos % 4 == 2) t += swing * 2.0 * step;   // swung off-beat 8ths
        if (pos == 0 || pos == 8) kick (t);
        if (pos == 4 || pos == 12) snare (t);
        if (pos % 2 == 0) hat (t, pos == 14 ? 0.08 : 0.025, pos == 14 ? 0.1f : 0.12f);
    }
    if (tones)
    {
        static const double roots[] = { 55.0, 43.65, 65.41, 49.0 };   // A1 F1 C2 G1
        const double barLen = beat * 4.0;
        for (int i = (int) (intro * sr); i < n; ++i)
        {
            const double t = i / sr - intro;
            const int bar = (int) (t / barLen);
            const double f = roots[bar % 4];
            const double inBeat = std::fmod (t, beat);
            const double env = 0.13 * std::exp (-inBeat / 0.3);
            const float bass = (float) (env * (std::sin (kTwoPi * f * t) + 0.3 * std::sin (kTwoPi * 2.0 * f * t)));
            const double pf = f * 4.0;
            const float padL = (float) (0.03 * (std::sin (kTwoPi * pf * t) + std::sin (kTwoPi * pf * 1.26 * t) + std::sin (kTwoPi * pf * 1.5 * t)));
            const float padR = (float) (0.03 * (std::sin (kTwoPi * pf * 1.002 * t) + std::sin (kTwoPi * pf * 1.262 * t) + std::sin (kTwoPi * pf * 1.503 * t)));
            b.addSample (0, i, bass + padL);
            b.addSample (1, i, bass + padR);
        }
    }
    return b;
}

bool writeWav (const juce::File& f, const juce::AudioBuffer<float>& b, double sr)
{
    f.deleteFile();
    f.getParentDirectory().createDirectory();
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
    if (os == nullptr) return false;
    std::unique_ptr<juce::AudioFormatWriter> w (juce::WavAudioFormat().createWriterFor (os.get(), sr, (unsigned) b.getNumChannels(), 24, {}, 0));
    if (w == nullptr) return false;
    os.release();
    return w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}
}
