// --selftest micpresets "<folder>": the quality gate of docs/mic-presets.md section 4 for every starter preset.
// Writes <folder>/<mic>.png (response plots), <folder>/summary.md, <folder>/log.txt and <folder>/voxpreset/*.voxpreset.
#include "SelfTest.h"
#include "MicStartersUi.h"
#include "VxCore.h"
#include "Style.h"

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

// speech-like: glottal buzz with vibrato through three formants, syllables, sibilant bursts, pauses
struct Voice
{
    double t = 0.0, ph = 0.0, f0 = 135.0;
    Random rnd;
    vx::Svf f0lp, f1, f2, f3, sib; vx::SvfState s0, s1, s2, s3, ss;
    explicit Voice (int seed, double pitch = 135.0) : f0 (pitch), rnd (seed)
    {
        f0lp = vx::Svf::make (vx::FType::HighCut, SR, 320, 0.7, 0);   // the fundamental and low harmonics (body), like a real voice
        f1 = vx::Svf::make (vx::FType::BandPass, SR, 650, 4, 0); f2 = vx::Svf::make (vx::FType::BandPass, SR, 1150, 5, 0);
        f3 = vx::Svf::make (vx::FType::BandPass, SR, 2500, 6, 0); sib = vx::Svf::make (vx::FType::LowCut, SR, 5000, 0.7, 0);
    }
    float next()
    {
        t += 1.0 / SR;
        const double f = f0 * (1.0 + 0.015 * std::sin (t * 2.0 * MathConstants<double>::pi * 5.3) + 0.06 * std::sin (t * 1.7));
        const double dt = f / SR;
        ph += dt; if (ph >= 1.0) ph -= 1.0;
        // band-limited sawtooth (PolyBLEP): a real voice has no energy piled up at Nyquist
        double blep = 0.0;
        if (ph < dt) { const double x = ph / dt; blep = x + x - x * x - 1.0; }
        else if (ph > 1.0 - dt) { const double x = (ph - 1.0) / dt; blep = x * x + x + x + 1.0; }
        const float buzz = (float) (2.0 * ph - 1.0 - blep) * 0.6f;
        const float v = s0.run (f0lp, buzz) * 0.45f + s1.run (f1, buzz) * 1.6f + s2.run (f2, buzz) + s3.run (f3, buzz) * 0.5f;
        const double syl = std::fmod (t, 0.42);
        const float env = (float) jlimit (0.0, 1.0, std::sin (MathConstants<double>::pi * jmin (1.0, syl / 0.33))) * (std::fmod (t, 3.3) > 2.8 ? 0.0f : 1.0f)
                        * (float) (0.75 + 0.25 * std::sin (t * 0.9));
        const bool s = std::fmod (t, 0.84) > 0.72 && std::fmod (t, 3.3) < 2.8;
        const float hiss = ss.run (sib, rnd.nextFloat() * 2.0f - 1.0f) * (s ? 0.28f : 0.0f);
        return v * env * 0.5f + hiss;
    }
};

struct Pink
{
    Random rnd; float b0 = 0, b1 = 0, b2 = 0;
    explicit Pink (int seed) : rnd (seed) {}
    float next()
    {
        const float w = rnd.nextFloat() * 2.0f - 1.0f;
        b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f; b2 = 0.57000f * b2 + w * 1.0526913f;
        return (b0 + b1 + b2 + w * 0.1848f) * 0.2f;
    }
};

// pink room noise at exactly floorDb RMS
AudioBuffer<float> makeNoise (int seed, double seconds, float floorDb)
{
    AudioBuffer<float> b (2, (int) (seconds * SR));
    Pink p (seed);
    for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, p.next());
    const float rms = b.getRMSLevel (0, 0, b.getNumSamples());
    b.applyGain (0, 0, b.getNumSamples(), vx::dbToGain (floorDb) / jmax (1.0e-9f, rms));
    b.copyFrom (1, 0, b, 0, 0, b.getNumSamples());
    return b;
}

AudioBuffer<float> makeSpeech (int seed, double seconds, float peakDb, float floorDb, float boomDb = 0.0f)
{
    AudioBuffer<float> b (2, (int) (seconds * SR));
    Voice v (seed);
    vx::Svf boom = vx::Svf::make (vx::FType::LowShelf, SR, 160, 0.7, boomDb); vx::SvfState bs;
    for (int i = 0; i < b.getNumSamples(); ++i) { float x = v.next(); if (boomDb != 0.0f) x = bs.run (boom, x); b.setSample (0, i, x); }
    const float pk = b.getMagnitude (0, 0, b.getNumSamples());
    b.applyGain (0, 0, b.getNumSamples(), vx::dbToGain (peakDb) / jmax (1.0e-6f, pk));
    const auto noise = makeNoise (seed + 7, seconds, floorDb);
    for (int i = 0; i < b.getNumSamples(); ++i) { const float x = b.getSample (0, i) + noise.getSample (0, i); b.setSample (0, i, x); b.setSample (1, i, x); }
    return b;
}



void runChain (FxChain& ch, AudioBuffer<float>& b)
{
    AudioBuffer<float> blk (2, BS);
    for (int s = 0; s < b.getNumSamples(); s += BS)
    {
        const int n = jmin (BS, b.getNumSamples() - s);
        for (int c = 0; c < 2; ++c) blk.copyFrom (c, 0, b, c, s, n);
        ch.process (blk, n);
        for (int c = 0; c < 2; ++c) b.copyFrom (c, s, blk, c, 0, n);
    }
}

vx::Processor* findKind (FxChain& ch, const String& kind, const String& nameNot = {})
{
    for (int i = 0; i < ch.size(); ++i)
        if (auto s = ch.get (i))
            if (s->kind == kind && (nameNot.isEmpty() || ! s->name.containsIgnoreCase (nameNot)))
                return dynamic_cast<vx::Processor*> (s->proc.get());
    return nullptr;
}

// static EQ response of the chain (all VX EQs, without their output gains = without trim / loudness makeup)
double eqCurve (FxChain& ch, double f)
{
    double db = 0.0;
    for (int i = 0; i < ch.size(); ++i)
        if (auto s = ch.get (i))
            if (s->kind == "vx.eq" && s->enabled.load())
                if (auto* p = dynamic_cast<vx::Processor*> (s->proc.get())) db += vx::eqResponseDb (*p, f) - p->value ("output");
    return db;
}

std::vector<double> logFreqs (int n) { std::vector<double> f; for (int i = 0; i < n; ++i) f.push_back (20.0 * std::pow (1000.0, i / (double) (n - 1))); return f; }

// pink-noise transfer through the whole (dynamic) chain, normalised at 1 kHz, 1/6-octave smoothed
std::vector<double> measuredResponse (FxChain& ch, const std::vector<double>& freqs)
{
    const int N = 8192;
    AudioBuffer<float> in = makeNoise (99, 6.0, -26.0f), out (in);
    runChain (ch, out);
    dsp::FFT fft (13);
    std::vector<double> pin (N / 2, 0.0), pout (N / 2, 0.0);
    std::vector<float> w ((size_t) N * 2);
    for (int s = (int) (1.0 * SR); s + N <= in.getNumSamples(); s += N / 2)
        for (int which = 0; which < 2; ++which)
        {
            auto& src = which == 0 ? in : out;
            std::fill (w.begin(), w.end(), 0.0f);
            for (int i = 0; i < N; ++i) w[(size_t) i] = src.getSample (0, s + i) * (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * i / (N - 1)));
            fft.performFrequencyOnlyForwardTransform (w.data());
            auto& acc = which == 0 ? pin : pout;
            for (int k = 0; k < N / 2; ++k) acc[(size_t) k] += (double) w[(size_t) k] * w[(size_t) k];
        }
    auto at = [&] (double f)
    {
        const double lo = f / std::pow (2.0, 1.0 / 12.0), hi = f * std::pow (2.0, 1.0 / 12.0);
        double a = 0, b = 0;
        for (int k = jmax (1, (int) (lo * N / SR)); k <= jmin (N / 2 - 1, (int) (hi * N / SR) + 1); ++k) { a += pout[(size_t) k]; b += pin[(size_t) k]; }
        return 10.0 * std::log10 ((a + 1e-20) / (b + 1e-20));
    };
    const double ref = at (1000.0);
    std::vector<double> r;
    for (auto f : freqs) r.push_back (at (f) - ref);
    return r;
}

struct PresetResult
{
    String mic, variant;
    double maxBoost = 0, span = 0, peak = 0;
    float lufs = -100, tp = -100, gr = 0, deess = 0, sampPeak = 0, chop = 0;
    bool pass = true;
};

void plot (const File& f, const String& title, const String& character, const std::vector<double>& freqs,
           const std::vector<std::vector<double>>& curves, const std::vector<double>& measured, const StringArray& notes)
{
    const int W = 900, H = 430;
    Image img (Image::ARGB, W, H, true);
    {
        Graphics g (img);
        g.fillAll (Colour (0xff17181b));
        auto r = Rectangle<float> (60, 64, W - 90, H - 140);
        g.setColour (Colour (0xff071210)); g.fillRoundedRectangle (r.expanded (6), 4.0f);
        auto X = [&] (double fr) { return r.getX() + r.getWidth() * (float) (std::log (fr / 20.0) / std::log (1000.0)); };
        auto Y = [&] (double db) { return jmap ((float) db, -18.0f, 9.0f, r.getBottom(), r.getY()); };
        g.setFont (Font (FontOptions ("Tahoma", 11.0f, Font::plain)));
        for (double fr : { 20.0, 50.0, 100.0, 200.0, 300.0, 500.0, 1000.0, 2000.0, 5000.0, 6000.0, 10000.0, 20000.0 })
        {
            g.setColour (Colour (0xff27d3c3).withAlpha (fr == 300.0 || fr == 6000.0 ? 0.22f : 0.10f));
            g.drawVerticalLine ((int) X (fr), r.getY(), r.getBottom());
            g.setColour (Colour (0xff8e95a3));
            g.drawText (fr >= 1000 ? String (fr / 1000.0, fr == 6000.0 ? 0 : 0) + "k" : String ((int) fr), (int) X (fr) - 20, (int) r.getBottom() + 6, 40, 14, Justification::centred);
        }
        for (int db = -18; db <= 9; db += 3)
        {
            g.setColour (Colour (0xff27d3c3).withAlpha (db == 0 ? 0.3f : 0.08f));
            g.drawHorizontalLine ((int) Y (db), r.getX(), r.getRight());
            g.setColour (Colour (0xff8e95a3));
            g.drawText ((db > 0 ? "+" : "") + String (db), (int) r.getX() - 44, (int) Y (db) - 7, 38, 14, Justification::centredRight);
        }
        g.setColour (Colour (0xffff4b55).withAlpha (0.6f));
        { Path d; d.startNewSubPath (r.getX(), Y (3.5)); d.lineTo (r.getRight(), Y (3.5)); Path dd; const float dash[] = { 5, 4 }; PathStrokeType (1.0f).createDashedStroke (dd, d, dash, 2); g.fillPath (dd); }
        g.drawText ("+3.5 dB limit", (int) r.getRight() - 110, (int) Y (3.5) - 16, 106, 14, Justification::centredRight);
        const Colour cols[] = { Colour (0xff27d3c3), Colour (0xffffae2a), Colour (0xffc9ced6) };
        const char* names[] = { "Natural", "Broadcast", "Noisy room" };
        for (size_t c = 0; c < curves.size(); ++c)
        {
            Path p;
            for (size_t i = 0; i < freqs.size(); ++i) { const float x = X (freqs[i]), y = jlimit (r.getY(), r.getBottom(), Y (curves[c][i])); if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y); }
            g.setColour (cols[c].withAlpha (0.25f)); g.strokePath (p, PathStrokeType (5.0f));
            g.setColour (cols[c]); g.strokePath (p, PathStrokeType (c == 0 ? 2.2f : 1.5f));
        }
        if (! measured.empty())
        {
            Path p;
            for (size_t i = 0; i < freqs.size(); ++i) { const float x = X (freqs[i]), y = jlimit (r.getY(), r.getBottom(), Y (measured[i])); if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y); }
            Path dd; const float dash[] = { 3, 3 }; PathStrokeType (1.2f).createDashedStroke (dd, p, dash, 2);
            g.setColour (Colours::white.withAlpha (0.55f)); g.fillPath (dd);
        }
        g.setColour (Colour (0xffe4e7ec));
        g.setFont (Font (FontOptions ("Bahnschrift", 20.0f, Font::bold)));
        g.drawText (title, 20, 12, W - 40, 24, Justification::centredLeft);
        g.setFont (Font (FontOptions ("Tahoma", 12.0f, Font::plain)));
        g.setColour (Colour (0xff8e95a3));
        g.drawText (character, 20, 36, W - 40, 18, Justification::centredLeft);
        float lx = 20;
        for (int c = 0; c < 3; ++c)
        {
            g.setColour (cols[c]); g.fillRect (lx, (float) H - 52, 18.0f, 3.0f);
            g.setColour (Colour (0xffe4e7ec)); g.drawText (String (names[c]) + " (static EQ)", (int) lx + 24, H - 60, 160, 18, Justification::centredLeft);
            lx += 180;
        }
        g.setColour (Colours::white.withAlpha (0.55f)); g.drawText ("- - measured, pink noise through the whole Natural chain (dynamics on), 0 dB at 1 kHz", (int) lx, H - 60, 420, 18, Justification::centredLeft);
        g.setColour (Colour (0xff8e95a3));
        g.drawFittedText (notes.joinIntoString ("    "), 20, H - 36, W - 40, 30, Justification::centredLeft, 2);
    }
    f.deleteFile();
    FileOutputStream os (f);
    if (os.openedOk()) PNGImageFormat().writeImageToStream (img, os);
}
}

int runMicPresetsTest (const File& dir)
{
    dir.createDirectory();
    Log L; L.file = dir.getChildFile ("log.txt");
    using namespace MicStarters;
    L.out ("Mic starter presets: quality gate (docs/mic-presets.md section 4), " + String ((int) mics().size()) + " mics x 3 variants");
    const auto freqs = logFreqs (241);
    std::vector<PresetResult> results;
    {
        // the meter itself: a 997 Hz sine at -1 dBFS reads -1 dBTP; fs/4 at 45 degrees has sample peaks 3 dB under its true peak
        AudioBuffer<float> a (2, 48000), b (2, 48000);
        for (int i = 0; i < 48000; ++i)
        {
            const float x = vx::dbToGain (-1.0f) * (float) std::sin (2.0 * MathConstants<double>::pi * 997.0 * i / SR);
            const float y = vx::dbToGain (-1.0f) * (float) std::sin (MathConstants<double>::halfPi * i + MathConstants<double>::pi / 4.0);
            a.setSample (0, i, x); a.setSample (1, i, x); b.setSample (0, i, y); b.setSample (1, i, y);
        }
        const float ta = truePeakDb (a, SR), tb = truePeakDb (b, SR);
        L.check (std::abs (ta + 1.0f) < 0.1f && std::abs (tb + 1.0f) < 0.3f, "true-peak meter", "997 Hz: " + String (ta, 2) + " dBTP, fs/4 at 45 deg (samples at "
                 + String (vx::gainToDb (b.getMagnitude (0, 0, 48000)), 2) + " dBFS): " + String (tb, 2) + " dBTP");
    }
    const auto t0 = Time::getMillisecondCounter();

    const int micCount = SystemStats::getEnvironmentVariable ("VOXDECK_MICPRESETS_QUICK", {}).getIntValue() > 0
                       ? jmin ((int) mics().size(), SystemStats::getEnvironmentVariable ("VOXDECK_MICPRESETS_QUICK", {}).getIntValue()) : (int) mics().size();
    for (int mi = 0; mi < micCount; ++mi)
    {
        const auto& m = mics()[(size_t) mi];
        L.out ("");
        L.out ("== " + m.brand + " " + m.model);
        std::vector<std::vector<double>> curves;
        std::vector<double> measured;
        StringArray notes;
        for (auto v : { Variant::Natural, Variant::Broadcast, Variant::NoisyRoom })
        {
            PresetResult res; res.mic = m.brand + " " + m.model; res.variant = variantName (v);
            FxChain ch;
            ch.prepare (SR, BS);
            for (auto& s : build (ch, mi, v)) ch.add (s);
            // ---- static EQ
            std::vector<double> c;
            for (auto f : freqs) c.push_back (eqCurve (ch, f));
            curves.push_back (c);
            double lo = 1e9, hi = -1e9, peakProm = 0.0;
            for (size_t i = 0; i < freqs.size(); ++i)
            {
                res.maxBoost = jmax (res.maxBoost, c[i]);
                if (freqs[i] >= 300.0 && freqs[i] <= 6000.0) { lo = jmin (lo, c[i]); hi = jmax (hi, c[i]); }
                if (i > 0 && i + 1 < freqs.size() && c[i] >= c[i - 1] && c[i] >= c[i + 1])
                {
                    const double a = eqCurve (ch, freqs[i] / std::pow (2.0, 1.0 / 3.0)), b = eqCurve (ch, freqs[i] * std::pow (2.0, 1.0 / 3.0));
                    peakProm = jmax (peakProm, c[i] - jmax (a, b));
                }
            }
            res.span = hi - lo; res.peak = peakProm;
            // ---- calibrate on a synthetic user (speech peaks -14 dBFS, room at -64 dBFS), then a different clip through the chain
            const auto silence = makeNoise (11 + mi, 3.0, -64.0f), speech = makeSpeech (21 + mi, 7.0, -14.0f, -64.0f);
            auto cal = calibrate (ch, silence, speech, SR, v);
            applyCalibration (ch, cal);
            if (v == Variant::Natural) measured = measuredResponse (ch, freqs);
            ch.prepare (SR, BS);   // fresh state
            auto clip = makeSpeech (31 + mi, 10.0, -14.0f, -64.0f);
            AudioBuffer<float> tail (2, (int) (3.0 * SR)); tail.clear();
            AudioBuffer<float> all (2, clip.getNumSamples() + tail.getNumSamples());
            for (int cc = 0; cc < 2; ++cc) { all.copyFrom (cc, 0, clip, cc, 0, clip.getNumSamples()); all.clear (cc, clip.getNumSamples(), tail.getNumSamples()); }
            auto* comp = findKind (ch, "vx.comp", "Leveler");
            if (comp != nullptr) { vx::HistoryPoint tmp[256]; while (comp->historyFifo()->pull (tmp, 256) > 0) {} }
            std::vector<vx::HistoryPoint> pts;
            AudioBuffer<float> blk (2, BS);
            for (int s = 0; s < all.getNumSamples(); s += BS)
            {
                const int n = jmin (BS, all.getNumSamples() - s);
                for (int cc = 0; cc < 2; ++cc) blk.copyFrom (cc, 0, all, cc, s, n);
                ch.process (blk, n);
                for (int cc = 0; cc < 2; ++cc) all.copyFrom (cc, s, blk, cc, 0, n);
                if (comp != nullptr) { vx::HistoryPoint tmp[256]; int k; while ((k = comp->historyFifo()->pull (tmp, 256)) > 0) pts.insert (pts.end(), tmp, tmp + k); }
            }
            AudioBuffer<float> talk (2, (int) (9.0 * SR));
            for (int cc = 0; cc < 2; ++cc) talk.copyFrom (cc, 0, all, cc, (int) (1.0 * SR), talk.getNumSamples());
            res.lufs = shortTermLufsMedian (talk, SR, -45.0f);
            res.tp = truePeakDb (talk, SR);
            res.sampPeak = talk.getMagnitude (0, 0, talk.getNumSamples());
            std::vector<float> gr;
            float lvl = -100.0f;
            { std::vector<float> ins; for (auto& p : pts) ins.push_back (p.in); std::sort (ins.begin(), ins.end()); if (! ins.empty()) lvl = ins[ins.size() * 6 / 10]; }
            for (size_t i = (size_t) (1.0 / 0.005); i < pts.size() && i < (size_t) (10.0 / 0.005); ++i) if (pts[i].in > lvl - 12.0f) gr.push_back (pts[i].gr);
            std::sort (gr.begin(), gr.end());
            res.gr = gr.empty() ? 0.0f : gr[gr.size() / 2];
            res.deess = cal.deEssGrDb;
            bool finite = true, denormal = false;
            for (int cc = 0; cc < 2; ++cc) for (int i = 0; i < all.getNumSamples(); ++i)
            {
                const float x = all.getSample (cc, i);
                if (! std::isfinite (x)) finite = false;
                if (x != 0.0f && std::abs (x) < 1.17549435e-38f) denormal = true;
            }
            // ---- expander must not chop: a decaying tone, gain steps per 10 ms
            {
                auto* gate = findKind (ch, "vx.gate");
                if (gate != nullptr)
                {
                    gate->prepareToPlay (SR, BS);
                    AudioBuffer<float> tone (2, (int) (3.0 * SR));
                    for (int i = 0; i < tone.getNumSamples(); ++i)
                    {
                        const float a = vx::dbToGain (-20.0f - 25.0f * (float) i / (float) SR) * (float) std::sin (2.0 * MathConstants<double>::pi * 300.0 * i / SR);
                        tone.setSample (0, i, a); tone.setSample (1, i, a);
                    }
                    AudioBuffer<float> o (tone);
                    MidiBuffer mm;
                    for (int s = 0; s < o.getNumSamples(); s += BS) { AudioBuffer<float> vv (o.getArrayOfWritePointers(), 2, s, jmin (BS, o.getNumSamples() - s)); gate->processBlock (vv, mm); }
                    const int w = (int) (0.01 * SR);
                    float prev = 0.0f; bool first = true;
                    for (int s = 0; s + w <= o.getNumSamples(); s += w)
                    {
                        const float gi = tone.getRMSLevel (0, s, w), go = o.getRMSLevel (0, s, w);
                        if (gi < 1e-7f) break;
                        const float g = vx::gainToDb (go / gi);
                        if (! first) res.chop = jmax (res.chop, std::abs (g - prev));
                        prev = g; first = false;
                    }
                }
            }
            res.pass = res.maxBoost <= 3.5 && res.span <= 6.0 && res.peak <= 3.0 && res.lufs >= -18.0f && res.lufs <= -15.0f && res.tp <= -1.0f
                    && res.sampPeak < 1.0f && res.gr >= 3.0f && res.gr <= 7.0f && finite && ! denormal && res.chop <= 2.0f;
            L.check (res.pass, res.variant,
                     "max boost " + String (res.maxBoost, 2) + " dB, 300-6k span " + String (res.span, 1) + " dB, peak prominence " + String (res.peak, 1)
                     + " | " + String (res.lufs, 1) + " LUFS, " + String (res.tp, 2) + " dBTP, comp GR " + String (res.gr, 1) + " dB, de-ess " + String (res.deess, 1)
                     + " dB, expander step " + String (res.chop, 2) + " dB/10ms, sample peak " + String (vx::gainToDb (res.sampPeak), 2) + " dBFS" + (finite ? "" : ", NOT FINITE") + (denormal ? ", DENORMALS" : ""));
            notes.add (res.variant + ": " + String (res.lufs, 1) + " LUFS, " + String (res.tp, 1) + " dBTP, GR " + String (res.gr, 1) + " dB");
            results.push_back (res);
        }
        plot (dir.getChildFile (m.id() + ".png"), "Starter: " + m.brand + " " + m.model, m.character, freqs, curves, measured, notes);
    }

    // ---- calibration adapts to the user
    L.out ("");
    L.out ("== Calibration");
    {
        const int sm7b = findMic ("SM7B"), yeti = findMic ("Yeti");
        L.check (sm7b >= 0 && yeti >= 0 && findMic ("Shure SM58") >= 0 && findMic ("quadcast") >= 0, "mic lookup by name");
        auto run = [&] (int mic, float peak, float floor, float boom)
        {
            FxChain ch; ch.prepare (SR, BS);
            for (auto& s : build (ch, mic, Variant::Natural)) ch.add (s);
            auto cal = calibrate (ch, makeNoise (5, 3.0, floor), makeSpeech (6, 7.0, peak, floor, boom), SR, Variant::Natural);
            return cal;
        };
        auto quiet = run (sm7b, -32.0f, -80.0f, 0.0f);
        L.check (quiet.gainAdvice.contains ("up") && quiet.trimDb > 0.0f && std::abs (quiet.outLufs + 17.0f) < 1.5f, "quiet mic: asks for more gain, trims meanwhile, still lands at -17 LUFS",
                 String (quiet.speechPeakDb, 1) + " dBFS peaks, trim +" + String (quiet.trimDb, 1) + " dB, " + String (quiet.outLufs, 1) + " LUFS");
        auto hot = run (sm7b, -0.3f, -70.0f, 0.0f);
        L.check (hot.gainAdvice.contains ("down") && std::abs (hot.outLufs + 17.0f) < 1.5f, "clipping mic: asks for less gain", hot.gainAdvice);
        auto boomy = run (sm7b, -14.0f, -70.0f, 8.0f), flat = run (sm7b, -14.0f, -70.0f, 0.0f);
        L.check (boomy.extraLowMidCutDb > 0.4f && flat.extraLowMidCutDb < 0.05f, "proximity boom gets an extra low-mid cut (and a normal voice doesn't)",
                 "boomy +" + String (boomy.lowMidExcessDb, 1) + " dB over norm -> -" + String (boomy.extraLowMidCutDb, 1) + " dB; normal " + String (flat.lowMidExcessDb, 1) + " dB -> -" + String (flat.extraLowMidCutDb, 1));
        auto noisy = run (yeti, -14.0f, -44.0f, 0.0f);
        L.check (noisy.suggestNoisyRoom && noisy.expanderThreshold > -58.0f && noisy.expanderThreshold < -30.0f, "noisy room: suggests the Noisy room variant (expander sits over the floor it sees after denoise)",
                 "floor " + String (noisy.noiseFloorDb, 1) + " dBFS, expander " + String (noisy.expanderThreshold, 1));
        for (auto& line : flat.report) L.out ("    " + line);
    }

    // ---- level-matched compare
    L.out ("");
    L.out ("== Compare (level-matched bypass)");
    {
        FxChain ch; ch.prepare (SR, BS);
        const int mic = findMic ("SM7B");
        for (auto& s : build (ch, mic, Variant::Broadcast)) ch.add (s);
        applyCalibration (ch, calibrate (ch, makeNoise (1, 3.0, -64.0f), makeSpeech (2, 7.0, -14.0f, -64.0f), SR, Variant::Broadcast));
        auto& cmp = compareFor (ch);
        auto a = makeSpeech (3, 10.0, -14.0f, -64.0f), b (a);
        cmp.setBypassed (false); runChain (ch, a);
        cmp.setBypassed (true);  runChain (ch, b);
        AudioBuffer<float> a2 (2, (int) (6 * SR)), b2 (2, (int) (6 * SR));
        for (int c = 0; c < 2; ++c) { a2.copyFrom (c, 0, a, c, (int) (4 * SR), a2.getNumSamples()); b2.copyFrom (c, 0, b, c, (int) (4 * SR), b2.getNumSamples()); }
        const float la = integratedLufs (a2, SR), lb = integratedLufs (b2, SR);
        L.check (std::abs (la - lb) < 1.5f, "bypass is loudness-matched to the processed chain", "processed " + String (la, 1) + " LUFS, bypassed " + String (lb, 1) + " LUFS (match gain " + String (cmp.matchGainDb(), 1) + " dB)");
        cmp.setBypassed (false);
        ch.observer = nullptr;
    }

    // ---- the Quick calibrate dialog (snapshots of each stage)
    {
        FxChain ch; ch.prepare (SR, BS);
        for (auto& sl : build (ch, findMic ("Yeti"), Variant::Natural)) ch.add (sl);
        auto cal = calibrate (ch, makeNoise (8, 3.0, -52.0f), makeSpeech (9, 7.0, -27.0f, -52.0f), SR, Variant::Natural);
        const int stages[] = { 0, 1, 2, 4 };
        for (int st : stages)
        {
            auto img = renderCalibrateDialog (ch, st, &cal);
            auto f = dir.getChildFile ("calibrate-" + String (st) + ".png");
            f.deleteFile();
            FileOutputStream os (f);
            if (os.openedOk()) PNGImageFormat().writeImageToStream (img, os);
        }
        L.out ("  calibrate dialog snapshots: calibrate-0/1/2/4.png");
    }

    // ---- .voxpreset files
    L.out ("");
    L.out ("== .voxpreset library files");
    {
        auto lib = dir.getChildFile ("voxpreset");
        lib.deleteRecursively();
        const int n = installStarters (lib, true);
        int ok = 0;
        for (auto& f : lib.findChildFiles (File::findFiles, false, "*.voxpreset"))
            if (auto x = parseXML (f))
                if (x->hasTagName ("VoxPreset") && x->getChildByName ("MicChain") != nullptr && x->getStringAttribute ("name").startsWith ("Starter: "))
                {
                    FxChain ch; ch.prepare (SR, BS);
                    ch.fromXml (*x->getChildByName ("MicChain"));
                    bool allVx = ch.size() >= 6;
                    for (int i = 0; i < ch.size(); ++i) allVx = allVx && ch.get (i)->kind.startsWith ("vx.") && ch.get (i)->proc != nullptr;
                    if (allVx) ++ok;
                }
        L.check (n == (int) mics().size() * 3 && ok == n, "every starter written as a .voxpreset that loads back into a chain of VX effects", String (n) + " written, " + String (ok) + " load");
    }

    // ---- summary table
    {
        StringArray md;
        md.add ("# Mic starter presets: quality gate");
        md.add ("");
        md.add ("Generated by `VoxDeck.exe --selftest micpresets \"<this folder>\"` (docs/mic-presets.md section 4). Each preset was calibrated on a synthetic voice "
                "(speech peaks -14 dBFS, room noise -64 dBFS), then a different 10 s clip went through the whole chain.");
        md.add ("Checks: static EQ boost <= +3.5 dB, 300 Hz-6 kHz span <= 6 dB, no resonant peaks (prominence <= 3 dB over 1/3 octave), short-term loudness -18..-15 LUFS, "
                "true peak <= -1.0 dBTP, compressor GR median 3-7 dB while talking, expander gain steps <= 2 dB per 10 ms, finite, no denormals.");
        md.add ("");
        md.add ("| Mic | Variant | Max boost | 300-6k span | LUFS | dBTP | Comp GR | De-ess | Expander step | Result |");
        md.add ("|---|---|---|---|---|---|---|---|---|---|");
        for (auto& r : results)
            md.add ("| " + r.mic + " | " + r.variant + " | " + String (r.maxBoost, 2) + " dB | " + String (r.span, 1) + " dB | " + String (r.lufs, 1) + " | " + String (r.tp, 2)
                    + " | " + String (r.gr, 1) + " dB | " + String (r.deess, 1) + " dB | " + String (r.chop, 2) + " dB | " + (r.pass ? "pass" : "**FAIL**") + " |");
        md.add ("");
        md.add ("Response plots: one PNG per mic (`<brand>-<model>.png`): the static EQ of each variant, and the measured response of the Natural chain with pink noise (dynamics on).");
        dir.getChildFile ("README.md").replaceWithText (md.joinIntoString ("\n") + "\n");
    }
    L.out ("");
    L.out ("MIC PRESETS TEST " + String (L.fail == 0 ? "PASSED" : "FAILED") + "  " + String (L.pass) + " passed, " + String (L.fail) + " failed  ("
           + String ((Time::getMillisecondCounter() - t0) / 1000.0, 1) + " s)");
    return L.fail == 0 ? 0 : 1;
}
