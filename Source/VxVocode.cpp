// VX Vocode: a channel vocoder. The mic (this slot's input) is the modulator; the carrier is a song / sound file, another
// strip (Spotify, Desktop, pads, the playlist...) or a built-in synth played from the Play Area keyboard or a fixed chord.
//
// Zero latency: IIR band-pass filter bank (8-40 log-spaced bands, 4th order), envelope followers, a formant shift (the
// carrier's bands move against the voice's), carrier whitening (dull songs still vocode clearly), and an unvoiced pass
// (the mic's own "s / t / k" or shaped noise) so the words stay intelligible. Auto level, dry / wet, carrier mix and a
// -1 dBFS safety limiter at the end.
#include "VxUi.h"
#include "VxCarriers.h"

using namespace juce;

namespace vx
{
namespace
{
constexpr int maxBands = 40;
constexpr int maxVoices = 8;
const StringArray& sourceNames()
{
    static StringArray s = []
    {
        StringArray n { "File" };
        for (auto& l : carriers::sourceLabels) n.add (l);
        n.add ("Synth");
        return n;
    }();
    return s;
}
constexpr int srcFile = 0, srcSynth = 9;
const StringArray chordNames { "Single note", "Fifth", "Major", "Minor", "Sus4", "Octaves", "Major 7", "Minor 7" };
const std::vector<std::vector<int>> chordNotes { { 0 }, { 0, 7 }, { 0, 4, 7, 12 }, { 0, 3, 7, 12 }, { 0, 5, 7, 12 }, { 0, 12, 24 }, { 0, 4, 7, 11 }, { 0, 3, 7, 10 } };
const StringArray keyNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

inline float polyBlep (float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

struct Clip
{
    AudioBuffer<float> mono;
    std::vector<float> peaks;   // for the waveform overview
    String name;
    File file;
    double rate = 48000.0;
};
}

class VxVocode : public Processor, private Timer
{
public:
    static P::Layout layout()
    {
        P::Layout l;
        P::choice (l, "source", "Carrier", sourceNames(), srcSynth);
        P::number (l, "bands", "Bands", 8.0f, 40.0f, 20.0f, 1.0e9f, [] (float v) { return String (roundToInt (v)); });
        P::freq (l, "lo", "Low", 110.0f, 50.0f, 1000.0f);
        P::freq (l, "hi", "High", 9000.0f, 2000.0f, 16000.0f);
        P::number (l, "width", "Bandwidth", 0.5f, 2.0f, 1.0f, 1.0e9f, [] (float v) { return "x" + String (v, 2); });
        P::number (l, "formant", "Formant", -12.0f, 12.0f, 0.0f, 1.0e9f, [] (float v) { return (v > 0.04f ? "+" : "") + String (v, 1) + " st"; }, "st");
        P::number (l, "emphasis", "Emphasis", 0.0f, 12.0f, 4.0f, 1.0e9f, [] (float v) { return "+" + String (v, 1) + " dB"; }, "dB");
        P::millis (l, "attack", "Attack", 0.5f, 50.0f, 3.0f, 6.0f);
        P::millis (l, "release", "Release", 5.0f, 400.0f, 40.0f, 60.0f);
        P::percent (l, "sibilance", "Consonants", 50.0f);
        P::choice (l, "sibmode", "Consonant Source", { "Mic", "Noise" }, 0);
        P::percent (l, "flatten", "Flatten", 50.0f);
        P::percent (l, "carriermix", "Carrier Mix", 0.0f);
        P::percent (l, "mix", "Mix", 100.0f);
        P::decibels (l, "output", "Output", -24.0f, 12.0f, 0.0f);
        P::toggle (l, "duck", "Duck Source", false);
        P::choice (l, "wave", "Synth Wave", { "Saw", "Supersaw", "Pulse", "Noise" }, 0);
        P::choice (l, "notes", "Synth Notes", { "Play Area keyboard", "Fixed" }, 1);
        P::choice (l, "key", "Key", keyNames, 0);
        P::choice (l, "chord", "Chord", chordNames, 0);
        P::number (l, "octave", "Octave", -2.0f, 2.0f, 0.0f, 1.0e9f, [] (float v) { const int o = roundToInt (v); return (o > 0 ? "+" : "") + String (o); });
        P::toggle (l, "followtune", "Follow VX Tune Key", false);
        P::toggle (l, "play", "Play", true);
        P::toggle (l, "loop", "Loop", true);
        P::toggle (l, "follow", "Follow Transport", false);
        return l;
    }

    VxVocode() : Processor ("vocode", "VX Vocode", layout())
    {
        source = raw ("source"); bands = raw ("bands"); lo = raw ("lo"); hi = raw ("hi"); width = raw ("width"); formant = raw ("formant");
        emphasis = raw ("emphasis"); att = raw ("attack"); rel = raw ("release"); sib = raw ("sibilance"); sibMode = raw ("sibmode");
        flatten = raw ("flatten"); carrierMix = raw ("carriermix"); mix = raw ("mix"); out = raw ("output"); duck = raw ("duck");
        wave = raw ("wave"); notesMode = raw ("notes"); key = raw ("key"); chord = raw ("chord"); octave = raw ("octave");
        followTune = raw ("followtune"); play = raw ("play"); loop = raw ("loop"); follow = raw ("follow");
        presets = {
            { "Classic Robot", { { "source", (float) srcSynth }, { "wave", 0 }, { "notes", 1 }, { "chord", 0 }, { "key", 0 }, { "octave", 0 }, { "bands", 16 },
                                 { "emphasis", 4 }, { "attack", 2 }, { "release", 30 }, { "sibilance", 45 }, { "flatten", 40 } } },
            { "Daft-ish Talkbox", { { "source", (float) srcSynth }, { "wave", 2 }, { "notes", 0 }, { "chord", 0 }, { "bands", 24 }, { "emphasis", 6 },
                                    { "attack", 1.5f }, { "release", 22 }, { "sibilance", 55 }, { "formant", 1 }, { "width", 0.8f } } },
            { "Choir", { { "source", (float) srcSynth }, { "wave", 1 }, { "notes", 1 }, { "chord", 2 }, { "key", 9 }, { "octave", 0 }, { "bands", 32 },
                         { "attack", 12 }, { "release", 140 }, { "formant", -2 }, { "sibilance", 30 }, { "emphasis", 3 } } },
            { "Song Vocode", { { "source", (float) srcFile }, { "bands", 24 }, { "flatten", 80 }, { "sibilance", 50 }, { "emphasis", 5 }, { "attack", 3 },
                               { "release", 50 }, { "play", 1 }, { "loop", 1 } } },
            { "Whisper", { { "source", (float) srcSynth }, { "wave", 3 }, { "bands", 28 }, { "sibilance", 70 }, { "sibmode", 1 }, { "emphasis", 6 },
                           { "attack", 2 }, { "release", 35 } } },
            { "Spotify Sing-along", { { "source", 4 }, { "bands", 24 }, { "flatten", 70 }, { "sibilance", 60 }, { "emphasis", 5 }, { "duck", 1 },
                                      { "attack", 3 }, { "release", 45 } } },
        };
        startTimer (500);
    }

    ~VxVocode() override
    {
        stopTimer();
        setListening (-1);
        setDuck (-1, false);
        delete clip.exchange (nullptr);
    }

    AudioProcessorEditor* createEditor() override;

    // ---- file carrier (message thread)
    void loadFile (const File& f)
    {
        loading = true; loadError = {};
        const double sr = sampleRate;
        Component::SafePointer<Component> none;
        auto self = this;
        auto token = loadToken.fetch_add (1) + 1;
        Thread::launch ([self, f, sr, token]
        {
            String err;
            auto c = decode (f, sr, err);
            MessageManager::callAsync ([self, c, err, token, f]
            {
                // the processor may be gone: only touch it if it's still registered
                if (! alive (self) || token != self->loadToken.load()) { delete c; return; }
                self->loading = false;
                if (c == nullptr) { self->loadError = err; return; }
                self->apvts.state.setProperty ("file", f.getFullPathName(), nullptr);
                self->retire (self->clip.exchange (c));
                self->pos = 0.0;
                self->restartFlag = true;
            });
        });
    }
    void restart() { restartFlag = true; }
    static Clip* decodeForTest (const File& f, double sr, String& err) { return decode (f, sr, err); }
    void installClip (Clip* c) { apvts.state.setProperty ("file", c->file.getFullPathName(), nullptr); retire (clip.exchange (c)); pos = 0.0; restartFlag = true; }
    String debugInfo() const override
    {
        String s = "synth notes:";
        for (int v = 0; v < maxVoices; ++v) if (voicesShown[v].load() >= 0) s << " " << voicesShown[v].load();
        return s;
    }
    String fileName() const { auto* c = clip.load(); return c != nullptr ? c->name : String(); }
    const Clip* currentClip() const { return clip.load(); }
    bool isLoading() const { return loading; }
    String lastError() const { return loadError; }
    double position() const { return posShown.load(); }

    // ---- display
    std::array<std::atomic<float>, maxBands> modLevel {}, outLevel {};
    std::atomic<int> bandCount { 20 };
    std::atomic<float> carrierLevel { 0.0f }, inLevel { 0.0f }, outPeak { 0.0f }, sibLevel { 0.0f };
    std::atomic<int> voicesShown[maxVoices] {};
    float bandFreq (int i) const { return bandF[(size_t) jlimit (0, maxBands - 1, i)]; }
    ScopeTap<4096> carrierScope;

    void getStateInformation (MemoryBlock& mb) override { Processor::getStateInformation (mb); }
    void setStateInformation (const void* d, int n) override
    {
        Processor::setStateInformation (d, n);
        const File f (apvts.state.getProperty ("file").toString());
        if (f.existsAsFile() && (clip.load() == nullptr || clip.load()->file != f)) loadFile (f);
    }

private:
    std::atomic<float> *source, *bands, *lo, *hi, *width, *formant, *emphasis, *att, *rel, *sib, *sibMode, *flatten, *carrierMix, *mix, *out, *duck,
                       *wave, *notesMode, *key, *chord, *octave, *followTune, *play, *loop, *follow;

    // filter bank
    struct Band { Svf m, c; SvfState m1, m2, c1, c2; float envM = 0.0f, envC = 0.0f; float emph = 1.0f; };
    std::array<Band, maxBands> bank;
    std::array<float, maxBands> bandF {};
    int nb = 20;
    float lastKey = -1.0f;
    Svf hpSib, hpNoise; SvfState hs1, hs2, hn1;
    float envHf = 0.0f, envAll = 0.0f;
    float autoMs = 1.0e-6f, outMs = 1.0e-6f, autoGain = 1.0f;
    float limEnv = 1.0f;
    Smooth wetS, outS, cmixS;
    Random noise;

    // file
    std::atomic<Clip*> clip { nullptr };
    std::vector<std::pair<Clip*, uint32>> retired;
    double pos = 0.0;
    std::atomic<double> posShown { 0.0 };
    std::atomic<bool> restartFlag { false };
    bool loading = false;
    String loadError;
    std::atomic<int> loadToken { 0 };

    // strips
    int listening = -1;
    long long rpos = 0;
    int ducked = -1;

    // synth
    struct Voice { float phase[7] {}; float freq = 0.0f, target = 0.0f; bool on = false; };
    std::array<Voice, maxVoices> voices;
    int latched[maxVoices] {}; int latchedCount = 0;

    // processors alive (for async callbacks)
    static std::set<VxVocode*>& registry() { static std::set<VxVocode*> r; return r; }
    static bool alive (VxVocode* p) { return registry().count (p) > 0; }
    struct Reg { VxVocode* p; Reg (VxVocode* x) : p (x) { registry().insert (p); } ~Reg() { registry().erase (p); } } reg { this };

    static Clip* decode (const File& f, double sr, String& err)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr) { err = "Can't read " + f.getFileName() + " (mp3, wav, flac, ogg, aiff, wma)"; return nullptr; }
        const auto maxLen = (int64) (r->sampleRate * 360.0);   // 6 minutes
        const int len = (int) jmin (r->lengthInSamples, maxLen);
        if (len <= 0) { err = f.getFileName() + " is empty"; return nullptr; }
        AudioBuffer<float> raw ((int) jmax (1u, r->numChannels), len);
        r->read (&raw, 0, len, 0, true, true);
        AudioBuffer<float> mono (1, len);
        mono.clear();
        for (int c = 0; c < raw.getNumChannels(); ++c) mono.addFrom (0, 0, raw, c, 0, len, 1.0f / raw.getNumChannels());
        auto* c = new Clip();
        c->name = f.getFileNameWithoutExtension();
        c->file = f;
        c->rate = sr;
        if (std::abs (r->sampleRate - sr) > 0.5)
        {
            const double ratio = r->sampleRate / sr;
            const int outLen = (int) (len / ratio);
            c->mono.setSize (1, outLen);
            LagrangeInterpolator li;
            li.process (ratio, mono.getReadPointer (0), c->mono.getWritePointer (0), outLen);
        }
        else c->mono = std::move (mono);
        const int bins = 800;
        c->peaks.assign (bins, 0.0f);
        const int per = jmax (1, c->mono.getNumSamples() / bins);
        for (int b = 0; b < bins; ++b)
            c->peaks[(size_t) b] = c->mono.getMagnitude (0, jmin (b * per, c->mono.getNumSamples() - 1), jmin (per, c->mono.getNumSamples() - b * per));
        return c;
    }

    void retire (Clip* old) { if (old != nullptr) retired.push_back ({ old, Time::getMillisecondCounter() }); }
    void timerCallback() override
    {
        // clips the audio thread may still have been reading: deleted a second later
        const auto now = Time::getMillisecondCounter();
        retired.erase (std::remove_if (retired.begin(), retired.end(), [now] (auto& r) { if (now - r.second > 1000) { delete r.first; return true; } return false; }), retired.end());
        // sample-rate change: decode the file again at the new rate
        if (auto* c = clip.load()) if (std::abs (c->rate - sampleRate) > 0.5 && ! loading) loadFile (c->file);
    }

    void setListening (int src)
    {
        if (src == listening) return;
        if (listening >= 0) carriers::listeners[listening].fetch_sub (1);
        listening = src;
        if (listening >= 0) { carriers::listeners[listening].fetch_add (1); rpos = carriers::rings[listening].w.load(); }
    }
    void setDuck (int src, bool on)
    {
        const int strip = on && src >= 0 ? carriers::stripOf (src) : -1;
        if (strip == ducked) return;
        if (ducked >= 0) carriers::stripDuck[ducked] = 1.0f;
        ducked = strip;
        if (ducked >= 0) carriers::stripDuck[ducked] = 0.0f;
    }

    void design()
    {
        nb = jlimit (8, maxBands, roundToInt (bands->load()));
        const double f0 = lo->load(), f1 = jmax (f0 * 2.0, (double) hi->load());
        const double perOct = nb / std::log2 (f1 / f0);
        const double r = std::pow (2.0, 1.0 / perOct);
        const double q = jlimit (1.0, 40.0, std::sqrt (r) / (r - 1.0) / width->load());
        const double shift = std::exp2 (formant->load() / 12.0);
        const float emph = emphasis->load();
        for (int i = 0; i < nb; ++i)
        {
            const double f = f0 * std::pow (f1 / f0, (i + 0.5) / nb);
            bandF[(size_t) i] = (float) f;
            auto& b = bank[(size_t) i];
            b.m = Svf::make (FType::BandPass, sampleRate, f, q, 0.0);
            b.c = Svf::make (FType::BandPass, sampleRate, jmin (sampleRate * 0.45, f * shift), q, 0.0);
            b.emph = dbToGain (emph * (float) i / (float) jmax (1, nb - 1));
        }
        bandCount = nb;
    }
    float designKey() const { return bands->load() * 7.1f + lo->load() * 0.013f + hi->load() * 0.0007f + width->load() * 3.3f + formant->load() * 1.9f + emphasis->load() * 0.37f; }

    void prepare() override
    {
        for (auto& b : bank) { b.m1.reset(); b.m2.reset(); b.c1.reset(); b.c2.reset(); b.envM = b.envC = 0.0f; }
        design(); lastKey = designKey();
        hpSib = Svf::make (FType::LowCut, sampleRate, 4500.0, 0.707, 0.0);
        hpNoise = Svf::make (FType::LowCut, sampleRate, 3500.0, 0.707, 0.0);
        wetS.setTime (20.0f, sampleRate); wetS.reset (mix->load() * 0.01f);
        outS.setTime (20.0f, sampleRate); outS.reset (dbToGain (out->load()));
        cmixS.setTime (20.0f, sampleRate); cmixS.reset (carrierMix->load() * 0.01f);
        autoGain = 1.0f; autoMs = outMs = 1.0e-6f; limEnv = 1.0f;
        for (auto& v : voices) v = {};
    }
    void onReset() override { for (auto& b : bank) { b.m1.reset(); b.m2.reset(); b.c1.reset(); b.c2.reset(); b.envM = b.envC = 0.0f; } }

    // the notes the synth plays now
    int synthNotes (int* outNotes)
    {
        int n = 0;
        if (notesMode->load() < 0.5f)
        {
            const uint64 a = carriers::heldNotes[0].load(), b = carriers::heldNotes[1].load();
            if (a != 0 || b != 0)
            {
                latchedCount = 0;
                for (int m = 0; m < 128 && latchedCount < maxVoices; ++m)
                    if (((m < 64 ? a : b) >> (m & 63)) & 1) latched[latchedCount++] = m;
            }
            for (int i = 0; i < latchedCount; ++i) outNotes[n++] = latched[i];
            if (n > 0) return n;
        }
        int k = (int) key->load();
        if (followTune->load() > 0.5f && carriers::tuneKey.load() >= 0) k = carriers::tuneKey.load();
        const int root = 48 + k + 12 * roundToInt (octave->load());
        for (int iv : chordNotes[(size_t) jlimit (0, (int) chordNotes.size() - 1, (int) chord->load())])
            if (n < maxVoices) outNotes[n++] = root + iv;
        return n;
    }

    float synthSample (int w, float dtGlide)
    {
        if (w == 3) return noise.nextFloat() * 2.0f - 1.0f;
        float s = 0.0f; int on = 0;
        // supersaw spread: 0, +-0.11, +-0.23, +-0.37 semitones, as frequency ratios
        static const float detune[7] { 1.0f, 0.993666f, 1.006375f, 0.986802f, 1.013375f, 0.978852f, 1.021604f };
        for (auto& v : voices)
        {
            if (! v.on) continue;
            ++on;
            v.freq += (v.target - v.freq) * dtGlide;
            const int layers = w == 1 ? 7 : 1;
            for (int l = 0; l < layers; ++l)
            {
                const float f = v.freq * detune[l];
                const float dt = jmin (0.45f, f / (float) sampleRate);
                float& ph = v.phase[l];
                ph += dt; if (ph >= 1.0f) ph -= 1.0f;
                if (w == 2)
                {
                    float p2 = ph + 0.65f; if (p2 >= 1.0f) p2 -= 1.0f;
                    s += ((ph < 0.35f ? 1.0f : -1.0f) + polyBlep (ph, dt) - polyBlep (p2, dt)) * 0.8f;
                }
                else s += (2.0f * ph - 1.0f - polyBlep (ph, dt)) * (layers > 1 ? 0.45f : 1.0f);
            }
        }
        return on > 0 ? s / std::sqrt ((float) on) : 0.0f;
    }

    void process (float* const* ch, int numCh, int n) override
    {
        if (designKey() != lastKey) { design(); lastKey = designKey(); }
        const int src = jlimit (0, srcSynth, (int) source->load());
        const int strip = src >= 1 && src <= 8 ? src - 1 : -1;
        setListening (strip);
        setDuck (strip, duck->load() > 0.5f);

        // ---- carrier for this block
        float car[2048];
        const int nn = jmin (n, 2048);
        if (src == srcFile)
        {
            auto* c = clip.load();
            if (restartFlag.exchange (false)) pos = 0.0;
            const bool running = c != nullptr && play->load() > 0.5f && (follow->load() < 0.5f || carriers::transportPlaying.load());
            for (int i = 0; i < nn; ++i)
            {
                float v = 0.0f;
                if (running)
                {
                    const int len = c->mono.getNumSamples();
                    if (pos >= len) { if (loop->load() > 0.5f) pos = 0.0; }
                    if (pos < len) { v = c->mono.getSample (0, (int) pos); pos += 1.0; }
                }
                car[i] = v;
            }
            posShown = c != nullptr ? pos / c->mono.getNumSamples() : 0.0;
        }
        else if (strip >= 0)
        {
            auto& r = carriers::rings[strip];
            const long long w = r.w.load (std::memory_order_acquire);
            if (rpos > w || w - rpos > (long long) (carriers::Ring::size / 2) || w - rpos > (long long) n * 3 + 4096) rpos = w - n;
            for (int i = 0; i < nn; ++i)
            {
                const long long p = rpos + i;
                car[i] = p < w ? r.data[(size_t) (p & carriers::Ring::mask)] : 0.0f;
            }
            rpos = jmin (w, rpos + nn);
        }
        else
        {
            int notes[maxVoices]; const int count = synthNotes (notes);
            for (int v = 0; v < maxVoices; ++v)
            {
                auto& vo = voices[(size_t) v];
                const bool on = v < count;
                if (on)
                {
                    const float f = 440.0f * std::exp2 ((notes[v] - 69) / 12.0f);
                    if (! vo.on) vo.freq = f;
                    vo.target = f;
                }
                vo.on = on;
                voicesShown[v] = on ? notes[v] : -1;
            }
            const int w = (int) wave->load();
            const float glide = 1.0f - msCoef (15.0f, sampleRate);
            for (int i = 0; i < nn; ++i) car[i] = synthSample (w, glide) * 0.5f;
        }
        carrierScope.push (car, nullptr, nn);

        // ---- the vocoder
        const float aC = msCoef (att->load(), sampleRate), rC = msCoef (rel->load(), sampleRate);
        const float caC = msCoef (5.0f, sampleRate), crC = msCoef (60.0f, sampleRate);
        const float fl = flatten->load() * 0.01f;
        const float sibAmt = sib->load() * 0.01f;
        const bool sibNoise = sibMode->load() > 0.5f;
        const float hfA = msCoef (1.0f, sampleRate), hfR = msCoef (30.0f, sampleRate);
        const float msC = msCoef (250.0f, sampleRate);
        wetS.target = mix->load() * 0.01f; outS.target = dbToGain (out->load()); cmixS.target = carrierMix->load() * 0.01f;
        const float C = dbToGain (-1.0f), limR = msCoef (60.0f, sampleRate);
        float inPk = 0.0f, carPk = 0.0f, outPkB = 0.0f, sibPk = 0.0f;
        for (int i = 0; i < nn; ++i)
        {
            float m = 0.0f;
            for (int c = 0; c < numCh; ++c) m += ch[c][i];
            m /= (float) numCh;
            const float cIn = car[i];
            inPk = jmax (inPk, std::abs (m)); carPk = jmax (carPk, std::abs (cIn));
            // carrier level across bands (for whitening)
            float sumC = 0.0f;
            for (int b = 0; b < nb; ++b) sumC += bank[(size_t) b].envC;
            const float avgC = sumC / (float) nb + 1.0e-6f;
            float y = 0.0f;
            for (int b = 0; b < nb; ++b)
            {
                auto& bd = bank[(size_t) b];
                const float mb = bd.m2.run (bd.m, bd.m1.run (bd.m, m));
                const float cb = bd.c2.run (bd.c, bd.c1.run (bd.c, cIn));
                const float am = std::abs (mb), ac = std::abs (cb);
                bd.envM = am + (bd.envM - am) * (am > bd.envM ? aC : rC);
                bd.envC = ac + (bd.envC - ac) * (ac > bd.envC ? caC : crC);
                const float norm = 1.0f / (fl * bd.envC + (1.0f - fl) * avgC + 1.0e-5f);
                y += cb * norm * bd.envM * bd.emph;
            }
            // unvoiced pass: consonants ("s", "t", "k") straight from the mic or as shaped noise
            const float hf = hs2.run (hpSib, hs1.run (hpSib, m));
            const float ahf = std::abs (hf), aall = std::abs (m);
            envHf = ahf + (envHf - ahf) * (ahf > envHf ? hfA : hfR);
            envAll = aall + (envAll - aall) * (aall > envAll ? hfA : hfR);
            const float unvoiced = jlimit (0.0f, 1.0f, (envHf / (envAll + 1.0e-6f) - 0.22f) * 4.0f);
            float s = 0.0f;
            if (sibAmt > 0.0f && unvoiced > 0.0f)
                s = (sibNoise ? hn1.run (hpNoise, noise.nextFloat() * 2.0f - 1.0f) * envHf * 3.0f : hf * 1.5f) * unvoiced * sibAmt;
            sibPk = jmax (sibPk, std::abs (s));
            // auto level: the vocoded voice sits about where the dry voice was
            autoMs = m * m + (autoMs - m * m) * msC;
            outMs = y * y + (outMs - y * y) * msC;
            if (autoMs > 3.0e-6f && outMs > 1.0e-12f)
            {
                const float want = jlimit (0.05f, 30.0f, std::sqrt (autoMs / outMs));
                autoGain += (want - autoGain) * 0.0005f;
            }
            const float wet = (y * autoGain + s) * outS.next();
            const float w = wetS.next(), cm = cmixS.next();
            for (int c = 0; c < numCh; ++c)
            {
                float o = ch[c][i] * (1.0f - w) + wet * w + cIn * cm;
                ch[c][i] = o;
            }
            // safety limiter (-1 dBFS)
            float pk = 0.0f;
            for (int c = 0; c < numCh; ++c) pk = jmax (pk, std::abs (ch[c][i]));
            const float req = pk > C ? C / pk : 1.0f;
            limEnv = req < limEnv ? req : req + (limEnv - req) * limR;
            for (int c = 0; c < numCh; ++c) { ch[c][i] = jlimit (-C, C, ch[c][i] * limEnv); outPkB = jmax (outPkB, std::abs (ch[c][i])); }
        }
        for (int i = nn; i < n; ++i) for (int c = 0; c < numCh; ++c) ch[c][i] = 0.0f;   // (blocks are split to maxBlock, never larger than 2048 here)
        for (int b = 0; b < maxBands; ++b)
        {
            const float mv = b < nb ? bank[(size_t) b].envM : 0.0f;
            if (mv > modLevel[(size_t) b].load()) modLevel[(size_t) b] = mv;
            const float ov = b < nb ? bank[(size_t) b].envC * bank[(size_t) b].envM / (avgEnvC() + 1.0e-5f) : 0.0f;
            if (ov > outLevel[(size_t) b].load()) outLevel[(size_t) b] = ov;
        }
        if (inPk > inLevel.load()) inLevel = inPk;
        if (carPk > carrierLevel.load()) carrierLevel = carPk;
        if (outPkB > outPeak.load()) outPeak = outPkB;
        if (sibPk > sibLevel.load()) sibLevel = sibPk;
    }
    float avgEnvC() const { float s = 0.0f; for (int b = 0; b < nb; ++b) s += bank[(size_t) b].envC; return s / (float) jmax (1, nb); }

    friend class VxVocodeEditor;
};

//==============================================================================
// Band display: the voice's band envelopes (teal) and what comes out (amber), with the carrier on top.
class BandView : public Component
{
public:
    BandView (VxVocode& p) : vo (p) {}
    float scale = 1.0f;
    std::array<float, maxBands> m {}, o {};
    void update()
    {
        const int nb = vo.bandCount.load();
        for (int b = 0; b < maxBands; ++b)
        {
            const float mv = b < nb ? gainToDb (vo.modLevel[(size_t) b].exchange (0.0f)) : -100.0f;
            const float ov = b < nb ? gainToDb (vo.outLevel[(size_t) b].exchange (0.0f)) : -100.0f;
            m[(size_t) b] = mv > m[(size_t) b] ? mv : m[(size_t) b] - 1.8f;
            o[(size_t) b] = ov > o[(size_t) b] ? ov : o[(size_t) b] - 1.8f;
        }
        repaint();
    }
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = full.reduced (8.0f * scale, 8.0f * scale);
        const int nb = vo.bandCount.load();
        auto Y = [&] (float db) { return jmap (jlimit (-72.0f, 0.0f, db), -72.0f, 0.0f, r.getBottom(), r.getY() + 14.0f * scale); };
        for (float db : { 0.0f, -24.0f, -48.0f })
        {
            g.setColour (ui::gridColour (1.0f)); g.drawHorizontalLine (roundToInt (Y (db)), r.getX(), r.getRight());
        }
        const float bw = r.getWidth() / (float) nb;
        for (int b = 0; b < nb; ++b)
        {
            auto col = Rectangle<float> (r.getX() + b * bw + 1.5f * scale, r.getY(), bw - 3.0f * scale, r.getHeight());
            const float ym = Y (m[(size_t) b] + 12.0f), yo = Y (o[(size_t) b] + 12.0f);
            g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.75f), 0.0f, ym, Theme::accent.withAlpha (0.12f), 0.0f, r.getBottom(), false));
            g.fillRect (col.withTop (ym));
            g.setColour (Theme::accent2);
            g.fillRect (col.getX(), yo - 1.5f * scale, col.getWidth(), 3.0f * scale);
            if (nb <= 24 || b % 2 == 0)
            {
                const float f = vo.bandFreq (b);
                ui::gridLabel (g, f >= 1000.0f ? String (f / 1000.0f, 1) + "k" : String (roundToInt (f)), col.withY (r.getBottom() - 12.0f * scale).withHeight (11.0f * scale).expanded (6.0f, 0.0f),
                               Justification::centred, 8.5f * scale);
            }
        }
        ui::gridLabel (g, "VOICE BANDS (teal)  /  VOCODED (amber)", { r.getX() + 2.0f, r.getY(), 400.0f, 12.0f * scale }, Justification::centredLeft, 10.0f * scale);
        ui::glassGlare (g, full);
    }
private:
    VxVocode& vo;
};

// Carrier area: the file's waveform with the playhead (drop a song here), the strip's level, or the synth's notes.
class CarrierView : public Component, public FileDragAndDropTarget
{
public:
    CarrierView (VxVocode& p) : vo (p) {}
    float scale = 1.0f;
    bool hover = false;
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = full.reduced (10.0f * scale, 6.0f * scale);
        const int src = (int) vo.value ("source");
        if (src == srcFile)
        {
            if (auto* c = vo.currentClip())
            {
                const auto& pk = c->peaks;
                Path p;
                for (size_t i = 0; i < pk.size(); ++i)
                {
                    const float x = r.getX() + r.getWidth() * (float) i / (float) pk.size();
                    const float h = jmin (1.0f, pk[i] * 1.4f) * r.getHeight() * 0.48f;
                    p.addRectangle (x, r.getCentreY() - h, jmax (1.0f, r.getWidth() / (float) pk.size()), h * 2.0f);
                }
                g.setColour (Theme::accent.withAlpha (0.55f)); g.fillPath (p);
                const float x = r.getX() + r.getWidth() * (float) vo.position();
                g.setColour (Theme::accent2.withAlpha (0.25f)); g.fillRect (r.withRight (x));
                g.setColour (Theme::accent2); g.fillRect (x - 1.0f, r.getY(), 2.0f, r.getHeight());
                ui::gridLabel (g, c->name + "   " + String (c->mono.getNumSamples() / jmax (1.0, c->rate), 1) + " s", { r.getX() + 4.0f, r.getY() + 2.0f, 500.0f, 12.0f * scale }, Justification::centredLeft, 10.0f * scale);
            }
            else
            {
                g.setColour (hover ? Theme::accent2 : Theme::dim);
                g.setFont (Style::font (13.0f * scale, true));
                g.drawText (vo.isLoading() ? "Loading..." : vo.lastError().isNotEmpty() ? vo.lastError() : "Drop a song here (mp3, wav, flac, ogg) or press LOAD",
                            r, Justification::centred);
            }
        }
        else if (src == srcSynth)
        {
            String t;
            for (int v = 0; v < maxVoices; ++v) { const int n = vo.voicesShown[v].load(); if (n >= 0) t << keyNames[n % 12] << (n / 12 - 1) << "  "; }
            g.setColour (Theme::accent); g.setFont (Style::display (16.0f * scale));
            g.drawText (t.isEmpty() ? String ("(no notes: hold keys in the Play Area)") : "SYNTH  " + t, r, Justification::centredLeft);
        }
        else
        {
            const float l = level;
            const float fr = jlimit (0.0f, 1.0f, (gainToDb (l) + 60.0f) / 60.0f);
            auto bar = r.withSizeKeepingCentre (r.getWidth(), 10.0f * scale).withTrimmedLeft (160.0f * scale);
            Style::well (g, bar, 3.0f);
            g.setColour (Theme::accent); g.fillRect (bar.reduced (2.0f).withWidth ((bar.getWidth() - 4.0f) * fr));
            g.setColour (Theme::text); g.setFont (Style::display (14.0f * scale));
            g.drawText (vx::carriers::sourceLabels[src - 1], r.withWidth (150.0f * scale), Justification::centredLeft);
            if (l < 1.0e-4f)
            {
                g.setColour (Theme::dim); g.setFont (Style::font (11.0f * scale, true));
                g.drawText ("silent: play something on that strip", bar.translated (0.0f, 12.0f * scale), Justification::centredLeft);
            }
        }
        if (hover) { g.setColour (Theme::accent2); g.drawRoundedRectangle (full.reduced (2.0f), 4.0f, 2.0f); }
        ui::glassGlare (g, full);
    }
    bool isInterestedInFileDrag (const StringArray& f) override { return f.size() == 1 && File (f[0]).hasFileExtension ("mp3;wav;flac;ogg;aif;aiff;wma;m4a"); }
    void fileDragEnter (const StringArray&, int, int) override { hover = true; repaint(); }
    void fileDragExit (const StringArray&) override { hover = false; repaint(); }
    void filesDropped (const StringArray& f, int, int) override
    {
        hover = false;
        vo.setValue ("source", (float) srcFile);
        vo.loadFile (File (f[0]));
        repaint();
    }
    void mouseDown (const MouseEvent& e) override
    {
        if ((int) vo.value ("source") != srcFile || vo.currentClip() == nullptr) return;
        ignoreUnused (e);   // (seeking isn't offered: RESTART and the transport cover it)
    }
    float level = 0.0f;
private:
    VxVocode& vo;
};

class VxVocodeEditor : public ui::Editor
{
public:
    VxVocodeEditor (VxVocode& p) : Editor (p, 960, 600), vo (p), bandsView (p), carrier (p),
        sourceKey (p.apvts, "source", "CARRIER  "),
        bands (p.apvts, "bands", "Bands"), lo (p.apvts, "lo", "Low"), hi (p.apvts, "hi", "High"), width (p.apvts, "width", "Bandwidth"),
        formant (p.apvts, "formant", "Formant", Theme::accent2), emph (p.apvts, "emphasis", "Emphasis"), att (p.apvts, "attack", "Attack"),
        rel (p.apvts, "release", "Release"), sibK (p.apvts, "sibilance", "Consonants"), flat (p.apvts, "flatten", "Flatten"),
        cmix (p.apvts, "carriermix", "Carrier Mix"), mixK (p.apvts, "mix", "Mix"), outK (p.apvts, "output", "Output"),
        sibMode (p.apvts, "sibmode", { "MIC", "NOISE" }), duck (p.apvts, "duck", "DUCK SOURCE", Theme::accent2),
        wave (p.apvts, "wave", { "SAW", "SUPER", "PULSE", "NOISE" }), notes (p.apvts, "notes", { "PLAY AREA", "FIXED" }),
        keyK (p.apvts, "key", "KEY  "), chordK (p.apvts, "chord"), octK (p.apvts, "octave", "Octave"), followTune (p.apvts, "followtune", "TUNE KEY", Theme::accent2),
        playK (p.apvts, "play", "PLAY", Theme::good), loopK (p.apvts, "loop", "LOOP"), followK (p.apvts, "follow", "TRANSPORT")
    {
        loadKey.onClick = [this]
        {
            chooser = std::make_shared<FileChooser> ("Pick a song or sound to vocode with", File::getSpecialLocation (File::userMusicDirectory), "*.mp3;*.wav;*.flac;*.ogg;*.aif;*.aiff;*.wma;*.m4a");
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& c)
            {
                if (c.getResult().existsAsFile()) { vo.setValue ("source", (float) srcFile); vo.loadFile (c.getResult()); }
            });
        };
        restartKey.onClick = [this] { vo.restart(); };
        loadKey.setTooltip ("Load a song or sound (mp3, wav, flac, ogg) as the carrier, or drop one on the carrier strip");
        restartKey.setTooltip ("Back to the start");
        duck.setTooltip ("Turn that strip down while it's the carrier, so Discord hears the vocoded voice instead of the song");
        followTune.setTooltip ("Use the key of the VX Tune in your chain");
        followK.setTooltip ("Play the file only while the VoxDeck transport plays");
        cmix.slider.setTooltip ("Carrier mix: add the carrier itself to the output (0 = only the vocoded voice)");
        sibK.slider.setTooltip ("Consonants: lets s / t / k through so words stay clear");
        flat.slider.setTooltip ("Flatten: evens out the carrier's tone, so dull or bassy songs still vocode clearly");
        for (auto* c : std::initializer_list<Component*> { &bandsView, &carrier, &sourceKey, &sibMode, &duck, &wave, &notes, &keyK, &chordK, &followTune, &playK, &loopK, &followK, &loadKey, &restartKey })
            addAndMakeVisible (c);
        for (auto* k : { &bands, &lo, &hi, &width, &formant, &emph, &att, &rel, &sibK, &flat, &cmix, &mixK, &outK, &octK }) addKnob (*k);
        meterIn.caption = "IN"; meterOut.caption = "OUT";
        addAndMakeVisible (meterIn); addAndMakeVisible (meterOut);
        finishSetup();
    }

    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        bandsView.scale = carrier.scale = s;
        const int kh = roundToInt (26.0f * s);
        auto top = r.removeFromTop (kh);
        sourceKey.setBounds (top.removeFromLeft (roundToInt (200.0f * s)));
        top.removeFromLeft (roundToInt (10.0f * s));
        srcRow = top;
        r.removeFromTop (roundToInt (8.0f * s));
        auto knobs = r.removeFromBottom (roundToInt (118.0f * s));
        r.removeFromBottom (roundToInt (10.0f * s));
        meterOut.setBounds (r.removeFromRight (roundToInt (22.0f * s)));
        r.removeFromRight (roundToInt (4.0f * s));
        meterIn.setBounds (r.removeFromRight (roundToInt (22.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        carrier.setBounds (r.removeFromTop (roundToInt (64.0f * s)));
        r.removeFromTop (roundToInt (8.0f * s));
        bandsView.setBounds (r);
        knobPanel = knobs;
        auto k = knobs.reduced (roundToInt (6.0f * s), roundToInt (12.0f * s));
        auto side = k.removeFromRight (roundToInt (110.0f * s));
        sibMode.setBounds (side.removeFromTop (side.getHeight() / 2).withSizeKeepingCentre (side.getWidth(), kh));
        duck.setBounds (side.withSizeKeepingCentre (side.getWidth(), kh));
        ui::layoutRow (k, { &bands, &lo, &hi, &width, &formant, &emph, &att, &rel, &sibK, &flat, &cmix, &mixK, &outK }, roundToInt (1.0f * s));
        layoutSourceRow();
    }

    void layoutSourceRow()
    {
        const float s = sc();
        const int src = (int) vo.value ("source");
        auto row = srcRow;
        for (auto* c : std::initializer_list<Component*> { &wave, &notes, &keyK, &chordK, &octK, &followTune, &playK, &loopK, &followK, &loadKey, &restartKey }) c->setVisible (false);
        if (src == srcFile)
        {
            for (auto* c : std::initializer_list<Component*> { &loadKey, &playK, &restartKey, &loopK, &followK }) { c->setVisible (true); c->setBounds (row.removeFromLeft (roundToInt (92.0f * s))); row.removeFromLeft (roundToInt (4.0f * s)); }
        }
        else if (src == srcSynth)
        {
            wave.setVisible (true); wave.setBounds (row.removeFromLeft (roundToInt (220.0f * s))); row.removeFromLeft (roundToInt (8.0f * s));
            notes.setVisible (true); notes.setBounds (row.removeFromLeft (roundToInt (150.0f * s))); row.removeFromLeft (roundToInt (8.0f * s));
            keyK.setVisible (true); keyK.setBounds (row.removeFromLeft (roundToInt (70.0f * s))); row.removeFromLeft (roundToInt (4.0f * s));
            chordK.setVisible (true); chordK.setBounds (row.removeFromLeft (roundToInt (120.0f * s))); row.removeFromLeft (roundToInt (4.0f * s));
            followTune.setVisible (true); followTune.setBounds (row.removeFromLeft (roundToInt (86.0f * s)));
        }
        octK.setVisible (false);   // octave lives on the knob row only when the synth is the carrier
        lastSrc = src;
    }

    void paintBody (Graphics& g) override
    {
        section (g, knobPanel, "FILTER BANK  /  VOICE");
    }

    void tick() override
    {
        if ((int) vo.value ("source") != lastSrc) { layoutSourceRow(); repaint(); }
        bandsView.update();
        const float cl = vo.carrierLevel.exchange (0.0f);
        carrier.level = cl > carrier.level ? cl : carrier.level * 0.85f;
        carrier.repaint();
        meterIn.set (gainToDb (vo.inLevel.exchange (0.0f)));
        meterOut.set (gainToDb (vo.outPeak.exchange (0.0f)));
    }

private:
    VxVocode& vo;
    BandView bandsView;
    CarrierView carrier;
    ui::ChoiceKey sourceKey;
    ui::Knob bands, lo, hi, width, formant, emph, att, rel, sibK, flat, cmix, mixK, outK;
    ui::Segments sibMode; ui::Key duck;
    ui::Segments wave, notes; ui::ChoiceKey keyK, chordK; ui::Knob octK; ui::Key followTune;
    ui::Key playK, loopK, followK;
    TextButton loadKey { "LOAD..." }, restartKey { "RESTART" };
    ui::Meter meterIn, meterOut;
    Rectangle<int> knobPanel, srcRow;
    int lastSrc = -1;
    std::shared_ptr<FileChooser> chooser;
};

AudioProcessorEditor* VxVocode::createEditor() { return new VxVocodeEditor (*this); }
std::unique_ptr<Processor> makeVocode() { return std::make_unique<VxVocode>(); }

bool vocodeLoadFileNow (AudioProcessor& p, const File& f)
{
    auto* v = dynamic_cast<VxVocode*> (&p);
    if (v == nullptr) return false;
    String err;
    auto* c = VxVocode::decodeForTest (f, v->sampleRate, err);
    if (c == nullptr) return false;
    v->setValue ("source", (float) srcFile);
    v->installClip (c);
    return true;
}

bool vocodeLoadFile (AudioProcessor& p, const File& f)
{
    auto* v = dynamic_cast<VxVocode*> (&p);
    if (v == nullptr || ! f.existsAsFile()) return false;
    v->setValue ("source", (float) srcFile);
    v->setValue ("play", 1.0f);
    v->setValue ("loop", 1.0f);
    v->loadFile (f);
    return true;
}
}
