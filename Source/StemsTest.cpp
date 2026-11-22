// VoxDeck.exe --selftest stems <log>          stem separator: runtime, model check, resampler, separation quality on a mix
//                                              with known sources, speed / RAM, the audio thread while it runs, the file job
//                                              (48 kHz in, cache, cancel). Never downloads: the model comes from
//                                              VOXDECK_STEMS_MODEL or C:\Users\Owner\Downloads\VoxDeck-deps\htdemucs.
// VoxDeck.exe --selftest stems-runtime <log>  only the ONNX Runtime loading (run it with the DLL renamed away to see the
//                                              "unavailable" path)
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <avrt.h>
#include <timeapi.h>
#include "Stems.h"
#include "StemsUi.h"
#include "Playlist.h"
#include "Engine.h"
#include "FlUi.h"
#include <thread>
#include <numeric>

using namespace juce;

namespace
{
    struct Log
    {
        File file; StringArray lines; int failed = 0, passed = 0;
        void out (const String& s) { lines.add (s); file.replaceWithText (lines.joinIntoString ("\r\n")); }
        bool check (const String& name, bool ok, const String& detail = {})
        {
            if (ok) ++passed; else ++failed;
            out (String (ok ? "  ok    " : "  FAIL  ") + name + (detail.isNotEmpty() ? "   (" + detail + ")" : String()));
            return ok;
        }
    };

    void pump (int ms)
    {
        const auto end = Time::getMillisecondCounter() + (uint32) ms;
        do
        {
            MSG m;
            while (PeekMessage (&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&m); DispatchMessage (&m); }
            Thread::sleep (1);
        } while (Time::getMillisecondCounter() < end);
    }

    struct Mem { double peakWsMb = 0, peakPrivMb = 0, privMb = 0; };
    Mem memNow()
    {
        PROCESS_MEMORY_COUNTERS_EX pmc {};
        GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &pmc, sizeof (pmc));
        return { pmc.PeakWorkingSetSize / 1048576.0, pmc.PeakPagefileUsage / 1048576.0, pmc.PrivateUsage / 1048576.0 };
    }

    double energy (const AudioBuffer<float>& b, int n = -1)
    {
        if (n < 0) n = b.getNumSamples();
        double e = 0;
        for (int c = 0; c < b.getNumChannels(); ++c) { auto* p = b.getReadPointer (c); for (int i = 0; i < n; ++i) e += (double) p[i] * p[i]; }
        return e;
    }
    double dot (const AudioBuffer<float>& a, const AudioBuffer<float>& b)
    {
        const int n = jmin (a.getNumSamples(), b.getNumSamples());
        double e = 0;
        for (int c = 0; c < jmin (a.getNumChannels(), b.getNumChannels()); ++c)
        {
            auto* p = a.getReadPointer (c); auto* q = b.getReadPointer (c);
            for (int i = 0; i < n; ++i) e += (double) p[i] * q[i];
        }
        return e;
    }
    double diffEnergy (const AudioBuffer<float>& a, const AudioBuffer<float>& b)
    {
        const int n = jmin (a.getNumSamples(), b.getNumSamples());
        double e = 0;
        for (int c = 0; c < jmin (a.getNumChannels(), b.getNumChannels()); ++c)
        {
            auto* p = a.getReadPointer (c); auto* q = b.getReadPointer (c);
            for (int i = 0; i < n; ++i) { const double d = (double) p[i] - q[i]; e += d * d; }
        }
        return e;
    }
    double dB (double ratio) { return 10.0 * std::log10 (jmax (1.0e-20, ratio)); }
    void scaleToRms (AudioBuffer<float>& b, double dbfs)
    {
        const double rms = std::sqrt (energy (b) / jmax (1.0, (double) b.getNumSamples() * b.getNumChannels()));
        if (rms > 1.0e-9) b.applyGain ((float) (Decibels::decibelsToGain (dbfs) / rms));
    }

    constexpr double SR = Stems::kModelRate;

    //==========================================================================
    // test material
    struct Sources { std::array<AudioBuffer<float>, 4> src; AudioBuffer<float> mix; String description; };

    bool loadFile (AudioFormatManager& fm, const File& f, AudioBuffer<float>& out)
    {
        String err;
        return f.existsAsFile() && Stems::decodeTo44k (fm, f, out, err);
    }

    // place `clip` into `dst` at sample `at` (adds)
    void place (AudioBuffer<float>& dst, const AudioBuffer<float>& clip, int at, float gain = 1.0f)
    {
        const int n = jmin (clip.getNumSamples(), dst.getNumSamples() - at);
        if (n <= 0 || at < 0) return;
        for (int c = 0; c < 2; ++c) dst.addFrom (c, at, clip, jmin (c, clip.getNumChannels() - 1), 0, n, gain);
    }

    AudioBuffer<float> synthBass (int n)
    {
        AudioBuffer<float> b (2, n); b.clear();
        const double notes[] = { 55.0, 43.65, 65.41, 49.0 };   // A1 F1 C2 G1, one bar each at 120 BPM
        const int beat = (int) (SR * 0.5);
        double ph = 0;
        for (int i = 0; i < n; ++i)
        {
            const int bt = i / beat;
            const double f = notes[(bt / 4) % 4] * ((bt % 4) == 3 ? 2.0 : 1.0);
            ph += MathConstants<double>::twoPi * f / SR;
            const double t = (double) (i % beat) / SR;
            const double env = std::exp (-t * 3.0) * jmin (1.0, t * 200.0);
            const float v = (float) (env * (std::sin (ph) + 0.35 * std::sin (2 * ph) + 0.15 * std::sin (3 * ph)));
            b.setSample (0, i, v); b.setSample (1, i, v);
        }
        return b;
    }

    AudioBuffer<float> synthDrums (int n)
    {
        AudioBuffer<float> b (2, n); b.clear();
        Random rnd (7);
        const int eighth = (int) (SR * 0.25);
        IIRFilter snareBp[2], hatHp[2];
        for (int c = 0; c < 2; ++c) { snareBp[c].setCoefficients (IIRCoefficients::makeBandPass (SR, 1800.0, 0.8)); hatHp[c].setCoefficients (IIRCoefficients::makeHighPass (SR, 7000.0)); }
        for (int i = 0; i < n; ++i)
        {
            const int step = i / eighth;          // eighth notes
            const double t = (double) (i % eighth) / SR;
            double v = 0.0;
            const int inBar = step % 8;
            if (inBar == 0 || inBar == 4 || inBar == 5)   // kick on 1, 3 and the "and" of 3
            {
                const double f = 45.0 + 80.0 * std::exp (-t * 35.0);
                v += 0.9 * std::exp (-t * 9.0) * std::sin (MathConstants<double>::twoPi * f * t);
            }
            const float noise = rnd.nextFloat() * 2.0f - 1.0f;
            float sn = 0.0f, ht = 0.0f;
            if (inBar == 2 || inBar == 6)   // snare on 2 and 4
                sn = (float) (std::exp (-t * 22.0) * (0.6 * noise + 0.4 * std::sin (MathConstants<double>::twoPi * 190.0 * t)));
            ht = (float) (std::exp (-t * 60.0) * noise * 0.5);
            for (int c = 0; c < 2; ++c)
            {
                const float s = snareBp[c].processSingleSampleRaw (sn) * 2.0f + sn * 0.3f;
                const float h = hatHp[c].processSingleSampleRaw (ht);
                b.setSample (c, i, (float) v + s + h * (c == 0 ? 0.8f : 1.0f));
            }
        }
        return b;
    }

    AudioBuffer<float> synthChords (int n)
    {
        AudioBuffer<float> b (2, n); b.clear();
        const double chords[4][3] = { { 220.0, 261.63, 329.63 }, { 174.61, 220.0, 261.63 }, { 196.0, 261.63, 329.63 }, { 196.0, 246.94, 293.66 } };
        double ph[3][2] {};
        float lp[2] {};
        const int bar = (int) (SR * 2.0);
        for (int i = 0; i < n; ++i)
        {
            const int k = (i / bar) % 4;
            const double t = (double) (i % bar) / SR;
            const double env = jmin (1.0, t * 4.0) * (t > 1.85 ? jmax (0.0, (2.0 - t) / 0.15) : 1.0);
            for (int c = 0; c < 2; ++c)
            {
                double v = 0;
                for (int j = 0; j < 3; ++j)
                {
                    ph[j][c] += chords[k][j] * (c == 0 ? 1.0 : 1.003) / SR;
                    ph[j][c] -= std::floor (ph[j][c]);
                    v += 2.0 * ph[j][c] - 1.0;   // saw
                }
                lp[c] += 0.08f * ((float) (v * env) - lp[c]);   // soft low-pass
                b.setSample (c, i, lp[c]);
            }
        }
        return b;
    }

    // a "voice": sawtooth melody with vibrato through three vowel formants, sung in syllables
    AudioBuffer<float> synthVoice (int n)
    {
        AudioBuffer<float> b (2, n); b.clear();
        const double melody[] = { 440.0, 493.88, 523.25, 587.33, 523.25, 493.88, 440.0, 392.0 };
        const double vowels[3][3] = { { 730, 1090, 2440 }, { 270, 2290, 3010 }, { 570, 840, 2410 } };   // ah, ee, oh
        IIRFilter f[3];
        const int syl = (int) (SR * 0.5);
        double ph = 0;
        int lastVowel = -1;
        for (int i = 0; i < n; ++i)
        {
            const int s = i / syl;
            const int v = s % 3;
            if (v != lastVowel) { for (int j = 0; j < 3; ++j) f[j].setCoefficients (IIRCoefficients::makeBandPass (SR, vowels[v][j], 6.0)); lastVowel = v; }
            const double t = (double) (i % syl) / SR;
            const double f0 = melody[s % 8] * (1.0 + 0.012 * std::sin (MathConstants<double>::twoPi * 5.5 * (double) i / SR));
            ph += f0 / SR; ph -= std::floor (ph);
            const float saw = (float) (2.0 * ph - 1.0);
            const bool singing = (s % 8) != 7;   // a breath every 4 s
            const double env = singing ? jmin (1.0, t * 30.0) * jmin (1.0, (0.5 - t) * 12.0) : 0.0;
            const float y = (f[0].processSingleSampleRaw (saw) * 1.0f + f[1].processSingleSampleRaw (saw) * 0.6f + f[2].processSingleSampleRaw (saw) * 0.3f) * (float) env;
            b.setSample (0, i, y); b.setSample (1, i, y);
        }
        return b;
    }

    Sources makeSynthetic (int n)
    {
        Sources s;
        s.src[0] = synthDrums (n); s.src[1] = synthBass (n); s.src[2] = synthChords (n); s.src[3] = synthVoice (n);
        s.description = "synthetic: kick/snare/hat pattern, sine bass line, saw chord pad, formant-filtered saw 'voice'";
        return s;
    }

    // real sounds from FL Studio's own sample packs where they exist (drums = a drum break, vocals = sung / spoken
    // phrases, other = pad samples); the bass line is synthesized (the packs only have short bass one-shots)
    bool makeFromSamples (AudioFormatManager& fm, int n, Sources& s)
    {
        const File packs ("C:/Program Files/Image-Line/FL Studio 21/Data/Patches/Packs");
        AudioBuffer<float> loop, pad1, pad2;
        if (! loadFile (fm, packs.getChildFile ("Legacy/Loops/DL_Power Break.wav"), loop)) return false;
        if (! loadFile (fm, packs.getChildFile ("Legacy/Instruments/Pads/PAD_LeanS_C3.wav"), pad1)) return false;
        if (! loadFile (fm, packs.getChildFile ("Legacy/Instruments/Pads/PAD_FieldChorus.wav"), pad2)) return false;
        StringArray voiceNames { "Vocals/Laurie Webb Ooh B.wav", "Vocals/Laurie Webb Falling.wav", "Vocals/Laurie Webb Ahh C.wav", "Vocals/Laurie Webb La La.wav",
                                 "Legacy/Vocals/FLS_SpokenWord 001.wav", "Vocals/Laurie Webb Ooh C.wav", "Vocals/Laurie Webb Feel It.wav", "Vocals/Laurie Webb Ahh A.wav",
                                 "Vocals/Laurie Webb Ooh A.wav", "Legacy/Vocals/FLS_ShallWeStart.wav" };
        std::vector<AudioBuffer<float>> voices;
        for (auto& v : voiceNames) { AudioBuffer<float> b; if (loadFile (fm, packs.getChildFile (v), b)) voices.push_back (std::move (b)); }
        if (voices.size() < 4) return false;
        for (auto& b : s.src) { b.setSize (2, n); b.clear(); }
        for (int at = 0; at < n; at += loop.getNumSamples()) place (s.src[0], loop, at);
        s.src[1] = synthBass (n);
        for (int k = 0, at = 0; at < n; ++k, at += (int) (SR * 2.0)) place (s.src[2], k % 2 == 0 ? pad1 : pad2, at);
        size_t k = 0;
        for (int at = (int) (SR * 0.4); at < n - (int) (SR * 0.3); ++k)
        {
            const auto& v = voices[k % voices.size()];
            place (s.src[3], v, at);
            at += v.getNumSamples() + (int) (SR * 0.18);
        }
        s.description = "FL Studio samples: DL_Power Break (drums), PAD_LeanS_C3 + PAD_FieldChorus (other), "
                        + String ((int) voices.size()) + " Laurie Webb / FLS vocal phrases (vocals); synthesized bass line";
        return true;
    }

    void finishMix (Sources& s, int n)
    {
        const double levels[] = { -17.0, -19.0, -22.0, -18.0 };   // drums, bass, other, vocals (dBFS RMS)
        for (int k = 0; k < 4; ++k) { s.src[(size_t) k].setSize (2, n, true); scaleToRms (s.src[(size_t) k], levels[k]); }
        s.mix.setSize (2, n); s.mix.clear();
        for (auto& b : s.src) for (int c = 0; c < 2; ++c) s.mix.addFrom (c, 0, b, c, 0, n);
        const float peak = s.mix.getMagnitude (0, n);
        if (peak > 0.95f)
        {
            const float g = 0.95f / peak;
            s.mix.applyGain (g);
            for (auto& b : s.src) b.applyGain (g);
        }
    }

    bool writeWav (const File& f, const AudioBuffer<float>& b, double rate)
    {
        f.deleteFile();
        std::unique_ptr<OutputStream> os (f.createOutputStream());
        if (os == nullptr) return false;
        std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (os.get(), rate, (unsigned) b.getNumChannels(), 24, {}, 0));
        if (w == nullptr) return false;
        os.release();
        return w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }

    //==========================================================================
    // A simulated audio callback like DeviceIO's RtThread: MMCSS "Pro Audio", 256-sample blocks at 48 kHz (5.33 ms),
    // paced in real time, each doing the same fixed chunk of DSP: an EQ bank plus a "reverb" that reads taps spread over a
    // 4 MB delay line (so it's sensitive to cache and memory-bandwidth contention, not just to CPU time).
    struct DspLoad
    {
        DspLoad() : delay ((size_t) 1 << 20, 0.0f)
        {
            for (auto& ch : eq) for (int j = 0; j < 12; ++j) ch[j].setCoefficients (IIRCoefficients::makePeakFilter (48000.0, 100.0 * (j + 1), 1.0, 1.5f));
        }
        float process (AudioBuffer<float>& blk, int reps)
        {
            const int bs = blk.getNumSamples();
            float acc = 0.0f;
            for (int r = 0; r < reps; ++r)
            {
                for (int c = 0; c < 2; ++c) for (auto& f : eq[c]) f.processSamples (blk.getWritePointer (c), bs);
                const size_t mask = delay.size() - 1;
                for (int i = 0; i < bs; ++i)
                {
                    float s = blk.getSample (0, i) * 0.5f;
                    for (int t = 0; t < 24; ++t) s += delay[(pos + (size_t) t * 40961u + (size_t) r * 7919u) & mask] * 0.02f;
                    delay[pos] = s * 0.5f;
                    pos = (pos + 1) & mask;
                    acc += s;
                }
            }
            return acc;
        }
        IIRFilter eq[2][12];
        std::vector<float> delay;
        size_t pos = 0;
    };

    struct CallbackStats
    {
        int blocks = 0, overBudget = 0, lateBlocks = 0;   // own work > 5.33 ms; finished > one period after it was due
        double p50 = 0, p99 = 0, p999 = 0, maxWork = 0, worstLate = 0;
    };

    int calibrateReps (double targetMs)
    {
        DspLoad d; AudioBuffer<float> blk (2, 256); blk.clear(); blk.setSample (0, 0, 1.0f);
        for (int i = 0; i < 50; ++i) d.process (blk, 1);
        std::vector<double> t;
        for (int i = 0; i < 300; ++i) { const double a = Time::getMillisecondCounterHiRes(); d.process (blk, 1); t.push_back (Time::getMillisecondCounterHiRes() - a); }
        std::sort (t.begin(), t.end());
        return jmax (1, roundToInt (targetMs / jmax (0.001, t[t.size() / 2])));
    }

    CallbackStats runCallbackLoop (std::atomic<bool>& stop, int reps, double maxSeconds)
    {
        CallbackStats st;
        std::thread t ([&]
        {
            DWORD task = 0;
            HANDLE mm = AvSetMmThreadCharacteristicsW (L"Pro Audio", &task);
            if (mm != nullptr) AvSetMmThreadPriority (mm, AVRT_PRIORITY_HIGH);
            SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            const int bs = 256;
            const double period = 1000.0 * bs / 48000.0;
            AudioBuffer<float> blk (2, bs);
            DspLoad dsp;
            std::vector<double> work;
            double ph = 0;
            float sink = 0;
            const double t0 = Time::getMillisecondCounterHiRes() + 5.0;
            for (int k = 0; ! stop.load() && k * period < maxSeconds * 1000.0; ++k)
            {
                const double due = t0 + k * period;
                while (Time::getMillisecondCounterHiRes() < due - 1.6) Sleep (1);
                while (Time::getMillisecondCounterHiRes() < due) YieldProcessor();
                const double start = Time::getMillisecondCounterHiRes();
                for (int i = 0; i < bs; ++i) { ph += 440.0 / 48000.0; blk.setSample (0, i, (float) std::sin (MathConstants<double>::twoPi * ph)); blk.setSample (1, i, blk.getSample (0, i)); }
                sink += dsp.process (blk, reps);
                const double end = Time::getMillisecondCounterHiRes();
                work.push_back (end - start);
                if (end - start > period) ++st.overBudget;
                if (end - due > period) ++st.lateBlocks;
                st.worstLate = jmax (st.worstLate, end - due);
                ++st.blocks;
            }
            if (mm != nullptr) AvRevertMmThreadCharacteristics (mm);
            if (! work.empty())
            {
                std::sort (work.begin(), work.end());
                auto pct = [&work] (double p) { return work[(size_t) jmin ((int) work.size() - 1, (int) (work.size() * p))]; };
                st.p50 = pct (0.5); st.p99 = pct (0.99); st.p999 = pct (0.999); st.maxWork = work.back();
            }
            ignoreUnused (sink);
        });
        t.join();
        return st;
    }
    String cbText (const CallbackStats& s)
    {
        return String (s.blocks) + " blocks: DSP time median " + String (s.p50, 2) + " / 99% " + String (s.p99, 2) + " / 99.9% " + String (s.p999, 2) + " / max " + String (s.maxWork, 2)
             + " ms; over the 5.33 ms budget: " + String (s.overBudget) + " (" + String (100.0 * s.overBudget / jmax (1, s.blocks), 2) + " %); finished a period late: " + String (s.lateBlocks)
             + "; worst finish " + String (s.worstLate, 2) + " ms after due";
    }

    //==========================================================================
    struct Quality { double residualDb = 0; std::array<double, 4> sdr {}; double share[4][4] {}; };

    Quality measure (const Sources& s, const std::array<AudioBuffer<float>, 4>& est)
    {
        Quality q;
        const int n = s.mix.getNumSamples();
        AudioBuffer<float> sum (2, n); sum.clear();
        for (auto& e : est) for (int c = 0; c < 2; ++c) sum.addFrom (c, 0, e, c, 0, jmin (n, e.getNumSamples()));
        q.residualDb = dB (diffEnergy (s.mix, sum) / energy (s.mix));
        for (int k = 0; k < 4; ++k)
        {
            q.sdr[(size_t) k] = dB (energy (s.src[(size_t) k]) / diffEnergy (s.src[(size_t) k], est[(size_t) k]));
            for (int j = 0; j < 4; ++j) q.share[j][k] = dot (est[(size_t) j], s.src[(size_t) k]) / energy (s.src[(size_t) k]);   // share of source k in stem j
        }
        return q;
    }

    void report (Log& L, const String& name, const Quality& q)
    {
        L.out ("  " + name + ": stems summed vs the mix: residual " + String (q.residualDb, 1) + " dB");
        L.out ("  SDR vs the true source (dB):  drums " + String (q.sdr[0], 1) + "   bass " + String (q.sdr[1], 1) + "   other " + String (q.sdr[2], 1) + "   vocals " + String (q.sdr[3], 1));
        L.out ("  where each source's energy went (projection, columns = true source):");
        L.out ("               drums   bass  other vocals");
        for (int j = 0; j < 4; ++j)
        {
            String row = "    " + Stems::stemName (j).paddedRight (' ', 8) + " ";
            for (int k = 0; k < 4; ++k) row << String (q.share[j][k], 2).paddedLeft (' ', 6) << " ";
            L.out (row);
        }
    }

    // run the separation on a low-priority thread (like the app's Job) and collect the stems in memory
    struct SepRun { std::array<AudioBuffer<float>, 4> est; Stems::RunStats st; bool ok = false; double maxPrivMb = 0, maxPrivRunningMb = 0; };
    void separateInBackground (const AudioBuffer<float>& mix, SepRun& out, std::atomic<bool>& finished, Stems::Speed speed)
    {
        for (auto& b : out.est) { b.setSize (2, mix.getNumSamples()); b.clear(); }
        std::thread ([&mix, &out, &finished, speed]
        {
            std::atomic<bool> chunking { false };
            std::thread sampler ([&]   // memory, sampled (the process-wide peak can't be reset between runs)
            {
                while (! finished.load())
                {
                    const double p = memNow().privMb;
                    out.maxPrivMb = jmax (out.maxPrivMb, p);
                    if (chunking.load()) out.maxPrivRunningMb = jmax (out.maxPrivRunningMb, p);
                    Thread::sleep (40);
                }
            });
            out.ok = Stems::separate (mix, [&out] (const AudioBuffer<float>& b, int64 start, int n)
            {
                for (int s = 0; s < 4; ++s) for (int c = 0; c < 2; ++c) out.est[(size_t) s].copyFrom (c, (int) start, b, s * 2 + c, 0, n);
            }, [&chunking] (int, int) { chunking = true; }, nullptr, out.st, speed);
            finished = true;
            sampler.join();
        }).detach();
    }

    // separate `mix` while the simulated callback runs; returns the callback's stats
    CallbackStats separateWithCallback (const AudioBuffer<float>& mix, SepRun& run, Stems::Speed speed, int reps)
    {
        std::atomic<bool> fin { false }, stop { false };
        separateInBackground (mix, run, fin, speed);
        std::thread watcher ([&] { while (! fin.load()) Thread::sleep (5); stop = true; });
        auto cb = runCallbackLoop (stop, reps, 900.0);
        watcher.join();
        while (! fin.load()) Thread::sleep (5);
        Thread::sleep (60);   // the sampler thread
        return cb;
    }

    String runText (const SepRun& r)
    {
        return String (r.st.chunks) + " chunks, " + String (r.st.threads) + " threads: total " + String (r.st.seconds, 1) + " s for 20 s of audio = real-time factor "
             + String (r.st.seconds / 20.0, 2) + " (model " + (r.st.builtOptimizedModel ? "optimised now in " + String (r.st.optimizeSeconds, 1) + " s, " : String ("from the cache, "))
             + "load " + String (r.st.loadSeconds, 1) + " s; chunks only: " + String ((r.st.seconds - r.st.loadSeconds) / 20.0, 2) + " x real time); memory sampled: max private "
             + String (r.maxPrivMb, 0) + " MB, while running chunks " + String (r.maxPrivRunningMb, 0) + " MB";
    }
}

int runStemsSelfTest (const String& which, const File& logFile)
{
    Log L; L.file = logFile;
    timeBeginPeriod (1);
    L.out ("STEMS SELFTEST  " + Time::getCurrentTime().toString (true, true));
    L.out ("CPU: " + SystemStats::getCpuModel() + ", " + String (SystemStats::getNumCpus()) + " logical cores; inference threads Gentle " + String (Stems::inferenceThreads (Stems::Speed::Gentle))
           + ", Fast " + String (Stems::inferenceThreads (Stems::Speed::Fast)) + "; test process priority class " + String ((int) GetPriorityClass (GetCurrentProcess())));

    // ---- ONNX Runtime
    const auto mem0 = memNow();
    String why;
    const bool rt = Stems::runtimeAvailable (why);
    const auto exeDir = File::getSpecialLocation (File::currentExecutableFile).getParentDirectory();
    if (which == "stems-runtime")
    {
        const bool dllThere = exeDir.getChildFile ("onnxruntime.dll").existsAsFile();
        L.out ("onnxruntime.dll next to the exe: " + String (dllThere ? "yes" : "no"));
        L.out ("runtimeAvailable: " + String (rt ? "yes, " + Stems::runtimeVersion() + " from " + Stems::runtimePath() : "no: " + why));
        if (dllThere) L.check ("ORT 1.30 loaded from the exe folder", rt && File (Stems::runtimePath()).getParentDirectory() == exeDir);
        else L.check ("without the DLL: clean 'unavailable' message, no crash", ! rt && why.contains ("onnxruntime.dll"));
        // the panel draws in that state too
        LookAndFeel_V4 lnf;
        auto img = StemsUi::renderPanel (rt ? 0 : 6, lnf);
        L.check ("panel renders", img.isValid());
        L.out (L.failed == 0 ? "STEMS RUNTIME: ALL OK" : "STEMS RUNTIME: FAIL");
        timeEndPeriod (1);
        return L.failed == 0 ? 0 : 1;
    }
    if (! L.check ("ONNX Runtime loads", rt, why)) { L.out ("STEMS: FAIL"); timeEndPeriod (1); return 1; }
    L.out ("  version " + Stems::runtimeVersion() + " from " + Stems::runtimePath());
    L.check ("it's ours (exe folder, 1.30.x), not Windows' System32 copy", File (Stems::runtimePath()).getParentDirectory() == exeDir && Stems::runtimeVersion().startsWith ("1.30."));
    if (HMODULE sys = GetModuleHandleW (L"onnxruntime.dll"))
    {
        wchar_t p[MAX_PATH] {}; GetModuleFileNameW (sys, p, MAX_PATH);
        L.out ("  the module named onnxruntime.dll in this process: " + String (p));
    }

    // ---- the model (local copy only: tests never download)
    {
        auto env = SystemStats::getEnvironmentVariable ("VOXDECK_STEMS_MODEL", {});
        Stems::modelOverride = env.isNotEmpty() ? File (env) : File ("C:\\Users\\Owner\\Downloads\\VoxDeck-deps\\htdemucs\\htdemucs_fp16weights.onnx");
    }
    if (! L.check ("model present (local copy, size " + String (Stems::kModelBytes) + ")", Stems::modelPresent(), Stems::modelFile().getFullPathName()))
    { L.out ("STEMS: FAIL"); timeEndPeriod (1); return 1; }
    {
        const double t0 = Time::getMillisecondCounterHiRes();
        const auto h = Stems::sha256OfFile (Stems::modelFile());
        L.check ("SHA-256 check (the download verifier) matches", h == Stems::kModelSha256, h + " in " + String ((Time::getMillisecondCounterHiRes() - t0) / 1000.0, 2) + " s");
        L.out ("  sha256 " + h);
    }

    // ---- resampler: 48 kHz -> 44.1 kHz against the exact signal
    {
        const int n = 48000 * 2;
        AudioBuffer<float> a (1, n);
        auto sig = [] (double t) { return 0.4 * std::sin (MathConstants<double>::twoPi * 1000.0 * t) + 0.3 * std::sin (MathConstants<double>::twoPi * 15000.0 * t + 0.3); };
        for (int i = 0; i < n; ++i) a.setSample (0, i, (float) sig (i / 48000.0));
        auto b = Stems::resample (a, 48000.0, 44100.0);
        double err = 0, ref = 0;
        const int m = b.getNumSamples();
        for (int i = 2000; i < m - 2000; ++i) { const double x = sig (i / 44100.0); const double d = b.getSample (0, i) - x; err += d * d; ref += x * x; }
        L.check ("resampler 48 -> 44.1 kHz: " + String (m) + " samples (expected 88200), error " + String (dB (err / ref), 1) + " dB", m == 88200 && dB (err / ref) < -60.0);
        // and a 23.5 kHz tone (above 44.1 kHz's 22.05 kHz Nyquist) must vanish, not fold back to 20.6 kHz
        for (int i = 0; i < n; ++i) a.setSample (0, i, (float) (0.5 * std::sin (MathConstants<double>::twoPi * 23500.0 * i / 48000.0)));
        auto c = Stems::resample (a, 48000.0, 44100.0);
        double e = 0; for (int i = 2000; i < c.getNumSamples() - 2000; ++i) e += (double) c.getSample (0, i) * c.getSample (0, i);
        const double alias = dB (e / ((c.getNumSamples() - 4000) * 0.125));
        L.check ("resampler: a 23.5 kHz tone doesn't alias (" + String (alias, 1) + " dB)", alias < -60.0);
    }

    AudioFormatManager fm;
    fm.registerBasicFormats();
    auto dir = logFile.getParentDirectory().getChildFile ("stems-test");
    dir.deleteRecursively();
    dir.createDirectory();
    Stems::cacheDirOverride = dir.getChildFile ("model-cache");   // built fresh here, never in %APPDATA%
    const int n = (int) (20.0 * SR);

    Sources real;
    const bool haveReal = makeFromSamples (fm, n, real);
    Sources syn = makeSynthetic (n);
    finishMix (syn, n);
    if (haveReal) finishMix (real, n);
    Sources& A = haveReal ? real : syn;
    L.out ("");
    L.out ("Mix A (20 s, 44.1 kHz): " + A.description);
    writeWav (dir.getChildFile ("mixA.wav"), A.mix, SR);
    for (int k = 0; k < 4; ++k) writeWav (dir.getChildFile ("mixA-true-" + Stems::stemName (k) + ".wav"), A.src[(size_t) k], SR);

    // ---- the one-time model optimisation (its memory peak, on its own)
    {
        const auto m0 = memNow();
        double maxPriv = 0; std::atomic<bool> fin { false };
        std::thread sampler ([&] { while (! fin.load()) { maxPriv = jmax (maxPriv, memNow().privMb); Thread::sleep (40); } });
        String err; bool built = false;
        const double t0 = Time::getMillisecondCounterHiRes();
        const bool ok = Stems::prepareOptimizedModel (Stems::Speed::Gentle, err, &built);
        fin = true; sampler.join();
        L.check ("one-time model optimisation (" + String ((Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1) + " s, peak private "
                 + String (jmax (maxPriv, memNow().peakPrivMb), 0) + " MB, process was " + String (m0.privMb, 0) + " MB; cache "
                 + String (Stems::optimizedModelFile().getSize() / 1.0e6, 0) + " MB)", ok && built, err);
    }

    // ---- the simulated audio callback: no separation, then while separating Gentle, then Fast (same mix)
    const int reps = calibrateReps (2.7);   // about half the 5.33 ms budget, like a busy live chain
    L.out ("");
    L.out ("Simulated audio callback (MMCSS Pro Audio, 256 @ 48 kHz, fixed DSP chunk = " + String (reps) + " passes of a 12-band EQ + 4 MB reverb tap read, ~2.7 ms):");
    // baselines before, between and after: this PC also runs other things, so the noise floor moves
    auto baseline = [&] (const String& label)
    {
        std::atomic<bool> stop { false };
        auto b = runCallbackLoop (stop, reps, 12.0);
        L.out ("  " + label + cbText (b));
        return b;
    };
    auto pct = [] (const CallbackStats& s) { return 100.0 * s.overBudget / jmax (1, s.blocks); };
    SepRun runA, runF;
    const auto base1 = baseline ("no separation (12 s):    ");
    const auto gentle = separateWithCallback (A.mix, runA, Stems::Speed::Gentle, reps);
    L.out ("  while separating GENTLE: " + cbText (gentle));
    const auto base2 = baseline ("no separation (12 s):    ");
    const auto fastCb = separateWithCallback (A.mix, runF, Stems::Speed::Fast, reps);
    L.out ("  while separating FAST:   " + cbText (fastCb));
    const auto base3 = baseline ("no separation (12 s):    ");
    const double noise = jmax (pct (base1), pct (base2), pct (base3));
    const double baseMedian = (base1.p50 + base2.p50 + base3.p50) / 3.0;
    L.out ("  over budget: Gentle " + String (pct (gentle), 2) + " %, Fast " + String (pct (fastCb), 2) + " %, no separation " + String (pct (base1), 2) + " / "
           + String (pct (base2), 2) + " / " + String (pct (base3), 2) + " %; median DSP time vs no separation: Gentle x" + String (gentle.p50 / baseMedian, 2)
           + ", Fast x" + String (fastCb.p50 / baseMedian, 2));
    const auto& base = base1;
    if (! L.check ("separation of mix A ran (Gentle and Fast)", runA.ok && runF.ok, runA.st.error + runF.st.error)) { L.out ("STEMS: FAIL"); timeEndPeriod (1); return 1; }
    L.out ("  Gentle: " + runText (runA));
    L.out ("  Fast:   " + runText (runF));
    L.out ("  peak over the whole test so far: private " + String (memNow().peakPrivMb, 0) + " MB, working set " + String (memNow().peakWsMb, 0) + " MB");
    // Gentle must stay within this PC's own noise (the worst no-separation run + 0.25 % of blocks) and well under Fast.
    // (A first version gated on a fixed 0.1 %; a later no-separation run alone measured 0.89 %, so that was below the noise.)
    ignoreUnused (base);
    L.check ("Gentle: over-budget blocks within the no-separation noise + 0.25 % (" + String (pct (gentle), 2) + " % vs " + String (noise, 2) + " %)", pct (gentle) <= noise + 0.25);
    L.check ("Gentle disturbs the callback less than Fast (" + String (pct (gentle), 2) + " % vs " + String (pct (fastCb), 2) + " %)", pct (gentle) < pct (fastCb));
    {
        double worst = 1.0e9;
        for (int s = 0; s < 4; ++s) worst = jmin (worst, dB (energy (runA.est[(size_t) s]) / diffEnergy (runA.est[(size_t) s], runF.est[(size_t) s])));
        L.check ("Gentle and Fast give the same stems (" + String (worst, 1) + " dB apart at worst)", worst > 40.0);
    }

    for (int k = 0; k < 4; ++k) writeWav (dir.getChildFile ("mixA-est-" + Stems::stemName (k) + ".wav"), runA.est[(size_t) k], SR);
    L.out ("");
    const auto qa = measure (A, runA.est);
    report (L, "Mix A", qa);
    L.check ("mix A: stems sum back to the mix (residual < -20 dB)", qa.residualDb < -20.0, String (qa.residualDb, 1) + " dB");
    L.check ("mix A: the drums stem carries most of the drums (share > 0.5, SDR > 0)", qa.share[0][0] > 0.5 && qa.sdr[0] > 0.0);
    L.check ("mix A: the vocals stem carries most of the vocals (share > 0.5, SDR > 0)", qa.share[3][3] > 0.5 && qa.sdr[3] > 0.0);

    // ---- synthetic mix: quality only (informational)
    if (haveReal)
    {
        L.out ("");
        L.out ("Mix B (20 s): " + syn.description);
        writeWav (dir.getChildFile ("mixB.wav"), syn.mix, SR);
        SepRun runB;
        std::atomic<bool> doneB { false };
        separateInBackground (syn.mix, runB, doneB, Stems::Speed::Gentle);
        while (! doneB.load()) Thread::sleep (20);
        Thread::sleep (60);
        if (L.check ("separation of mix B ran", runB.ok, runB.st.error))
        {
            L.out ("  " + runText (runB));
            for (int k = 0; k < 4; ++k) writeWav (dir.getChildFile ("mixB-est-" + Stems::stemName (k) + ".wav"), runB.est[(size_t) k], SR);
            const auto qb = measure (syn, runB.est);
            report (L, "Mix B", qb);
            L.out (String ("  (mix B is informational: synthetic sounds aren't what the model learned; drums share ") + String (qb.share[0][0], 2) + ", vocals share " + String (qb.share[3][3], 2) + ")");
            L.check ("mix B: stems sum back to the mix (residual < -20 dB)", qb.residualDb < -20.0, String (qb.residualDb, 1) + " dB");
        }
    }

    // ---- the file job: mix A as a 48 kHz WAV -> decode, resample to 44.1 kHz, separate, write FLAC; then the cache; then cancel
    L.out ("");
    L.out ("File job: mix A written at 48 kHz, separated through Stems::Job (decode + resample + writers)");
    const auto in48 = dir.getChildFile ("Mix A 48k.wav");
    writeWav (in48, Stems::resample (A.mix, SR, 48000.0), 48000.0);
    const auto outRoot = dir.getChildFile ("Stems");
    Stems::Result jr; bool got = false;
    double jobSecs = 0;
    {
        Stems::Job job (fm, in48, Playlist::RecFlac24, outRoot);
        job.onDone = [&] (const Stems::Result& r) { jr = r; got = true; };
        const double t0 = Time::getMillisecondCounterHiRes();
        job.start();
        while (! got && Time::getMillisecondCounterHiRes() - t0 < 600000.0) pump (20);
        jobSecs = (Time::getMillisecondCounterHiRes() - t0) / 1000.0;
    }
    if (L.check ("job finished", got && jr.ok, jr.error))
    {
        L.out ("  " + String (jobSecs, 1) + " s, folder " + jr.folder.getFullPathName());
        bool allOk = true;
        AudioBuffer<float> vox;
        for (int s = 0; s < Stems::NumStems; ++s)
        {
            std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (jr.files[(size_t) s]));
            const bool ok = r != nullptr && r->sampleRate == 44100.0 && r->numChannels == 2 && std::abs ((int) r->lengthInSamples - n) <= 1;
            L.out ("  " + jr.files[(size_t) s].getFileName() + ": " + (r ? String (r->sampleRate, 0) + " Hz, " + String ((int) r->numChannels) + " ch, " + String (r->lengthInSamples) + " samples, level "
                                                                         + String (jr.levelDb[(size_t) s], 1) + " dBFS" : String ("unreadable")));
            allOk = allOk && ok;
        }
        L.check ("five files, 44.1 kHz stereo, same length as the song", allOk);
        // the 48 kHz path vs the 44.1 kHz in-memory run: same stems, same timing
        String err;
        std::array<AudioBuffer<float>, 4> fromFile;
        for (int s = 0; s < 4; ++s) Stems::decodeTo44k (fm, jr.files[(size_t) s], fromFile[(size_t) s], err);
        double worst = 1.0e9;
        for (int s = 0; s < 4; ++s) worst = jmin (worst, dB (energy (runA.est[(size_t) s]) / diffEnergy (runA.est[(size_t) s], fromFile[(size_t) s])));
        int bestLag = 0; double best = -1.0e30;
        for (int lag = -40; lag <= 40; ++lag)
        {
            double c = 0;
            const auto& a = runA.est[3]; const auto& b = fromFile[3];
            for (int i = 50000; i < 50000 + 200000; ++i) c += (double) a.getSample (0, i) * b.getSample (0, i + lag);
            if (c > best) { best = c; bestLag = lag; }
        }
        L.check ("48 kHz input: stems match the 44.1 kHz run (worst stem " + String (worst, 1) + " dB apart), time offset " + String (bestLag) + " samples", worst > 20.0 && bestLag == 0);
        const auto qf = measure (A, fromFile);
        L.out ("  48 kHz path quality: residual " + String (qf.residualDb, 1) + " dB, SDR drums " + String (qf.sdr[0], 1) + " vocals " + String (qf.sdr[3], 1));
        AudioBuffer<float> inst;
        Stems::decodeTo44k (fm, jr.files[Stems::Instrumental], inst, err);
        AudioBuffer<float> dbo (2, n); dbo.clear();
        for (int s = 0; s < 3; ++s) for (int c = 0; c < 2; ++c) dbo.addFrom (c, 0, fromFile[(size_t) s], c, 0, n);
        L.check ("instrumental = drums + bass + other", dB (diffEnergy (inst, dbo) / energy (dbo)) < -60.0, String (dB (diffEnergy (inst, dbo) / energy (dbo)), 1) + " dB");

        // cache: the same file again is instant
        Stems::Result jr2; bool got2 = false;
        const double t1 = Time::getMillisecondCounterHiRes();
        {
            Stems::Job job (fm, in48, Playlist::RecFlac24, outRoot);
            job.onDone = [&] (const Stems::Result& r) { jr2 = r; got2 = true; };
            job.start();
            while (! got2 && Time::getMillisecondCounterHiRes() - t1 < 20000.0) pump (5);
        }
        const double cacheMs = Time::getMillisecondCounterHiRes() - t1;
        L.check ("same file again: cached (" + String (cacheMs, 0) + " ms), same folder", got2 && jr2.ok && jr2.cached && jr2.folder == jr.folder && cacheMs < 2000.0);
        // "Put 4 stems on the playlist": tracks inserted under the clip, clips lined up, original muted, one undo step
        {
            Engine engine;
            PlaylistComp pc (engine);
            auto& arr = engine.arrangement;
            arr.clips.clear();
            auto* c = arr.addFile (in48, 2, 4.0, fm);
            c->offsetSec = 1.5; c->lengthBeats = 16.0; c->pitchSemis = 2; c->gain = 0.8f; c->fadeInSec = 0.1; c->pan = -0.25f;
            const int id = c->id;
            const Playlist::Clip orig = *c;
            const int otherId = arr.addFile (in48, 5, 0.0, fm)->id;
            pc.changed();
            const int tracksBefore = (int) arr.tracks.size();
            const int added = StemsUi::putStemsOnPlaylist (pc, engine, id, orig, jr.files, { Stems::Drums, Stems::Bass, Stems::Other, Stems::Vocals });
            bool aligned = added == 4;
            for (int k = 0; k < 4 && aligned; ++k)
            {
                const Playlist::Clip* s = nullptr;
                for (auto& x : arr.clips) if (x.file == jr.files[(size_t) k]) s = &x;
                aligned = s != nullptr && s->track == 3 + k && s->startBeat == orig.startBeat && s->lengthBeats == orig.lengthBeats && s->offsetSec == orig.offsetSec
                          && s->pitchSemis == orig.pitchSemis && s->gain == orig.gain && s->pan == orig.pan && s->fadeInSec == orig.fadeInSec && ! s->mute
                          && std::abs (s->fileSeconds - 20.0) < 0.01;
            }
            L.check ("playlist: 4 new tracks under the clip (" + String (tracksBefore) + " -> " + String ((int) arr.tracks.size()) + "), stem clips lined up with it (start, length, offset, pitch, gain, pan, fades)",
                     aligned && (int) arr.tracks.size() == tracksBefore + 4 && arr.tracks[3].name.endsWith ("drums"));
            L.check ("playlist: the original clip is muted, the clip below moved down 4 tracks", arr.find (id) != nullptr && arr.find (id)->mute && arr.find (otherId)->track == 9);
            {
                Playlist::Arrangement a2;
                a2.fromXml (*arr.toXml());
                int onTrack6 = 0; for (auto& x : a2.clips) if (x.track == 6) ++onTrack6;
                L.check ("playlist: saved and loaded again it keeps the 16 tracks and the clips' places", a2.tracks.size() == arr.tracks.size() && a2.clips.size() == arr.clips.size() && onTrack6 == 1);
            }
            pc.undo();
            L.check ("playlist: one Ctrl+Z puts it all back (12 tracks, 2 clips, original playing, other clip on track 6)",
                     (int) arr.tracks.size() == tracksBefore && arr.clips.size() == 2 && arr.clips[0].track == 2 && ! arr.clips[0].mute && arr.clips[1].track == 5);
            pc.redo();
            L.check ("playlist: redo brings the stems back", (int) arr.tracks.size() == tracksBefore + 4 && arr.clips.size() == 6);
        }

        // touching the file invalidates the cache
        in48.setLastModificationTime (Time::getCurrentTime());
        Stems::Result c3;
        L.check ("a changed file isn't taken from the cache", ! Stems::findCached (in48, outRoot, c3));
    }

    // cancel in the middle of a chunk
    {
        const auto copy = dir.getChildFile ("Cancel me.wav");
        in48.copyFileTo (copy);
        Stems::Result cr; bool gotC = false;
        Stems::Job job (fm, copy, Playlist::RecFlac24, outRoot);
        job.onDone = [&] (const Stems::Result& r) { cr = r; gotC = true; };
        job.start();
        const double t0 = Time::getMillisecondCounterHiRes();
        while (job.phase.load() < 3 && Time::getMillisecondCounterHiRes() - t0 < 60000.0) pump (10);
        pump (1500);   // into the first chunk
        const double tc = Time::getMillisecondCounterHiRes();
        job.cancel();
        while (! gotC && Time::getMillisecondCounterHiRes() - tc < 30000.0) pump (5);
        const double cancelMs = Time::getMillisecondCounterHiRes() - tc;
        const auto folder = Stems::folderFor (copy, outRoot);
        L.check ("CANCEL mid-chunk stops in " + String (cancelMs, 0) + " ms and leaves nothing behind", gotC && cr.cancelled && cancelMs < 3000.0
                 && (! folder.exists() || folder.getNumberOfChildFiles (File::findFiles) == 0));
    }

    // the panel in every state
    {
        LookAndFeel_V4 lnf;
        bool ok = true;
        for (int s = 0; s < StemsUi::kPanelStates; ++s) ok = ok && StemsUi::renderPanel (s, lnf).isValid();
        L.check ("panel renders in all " + String (StemsUi::kPanelStates) + " states", ok);
    }

    L.out ("");
    L.out (String (L.passed) + " passed, " + String (L.failed) + " failed. Audio files for listening: " + dir.getFullPathName());
    L.out (L.failed == 0 ? "STEMS: ALL OK" : "STEMS: FAIL");
    timeEndPeriod (1);
    return L.failed == 0 ? 0 : 1;
}
