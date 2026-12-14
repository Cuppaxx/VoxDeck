#include "Lab.h"
#include "Playlist.h"

void LabParams::reset()
{
    pitch = 0.0f; speed = 1.0f; volumeDb = 0.0f; drive = 0.0f; crush = 0.0f; filter = 0.0f;
    echo = 0.0f; reverb = 0.0f; wobble = 0.0f; robot = 0.0f; stutter = 0.0f;
    reverse = false; loop = false;
}

//==============================================================================
void LabProcessor::prepare (double sampleRate, int blockSize)
{
    sr = sampleRate;
    echoBuf.setSize (2, (int) (sr * 1.0) + 8); echoBuf.clear(); echoPos = 0;
    reverb.setSampleRate (sr);
    juce::dsp::ProcessSpec spec { sr, (juce::uint32) juce::jmax (1, blockSize), 2 };
    filt.prepare (spec);
    mixBuf.setSize (2, juce::jmax (blockSize, 64) * 4);
    for (auto& a : pendingOn) a = 0;
    for (auto& a : pendingOff) a = 0;
    for (auto& v : voices) v.active = false;
}

void LabProcessor::noteOn (int semis, bool oneShot)
{
    const int code = (((semis + 64) << 1) | (oneShot ? 1 : 0)) + 1;
    for (auto& slot : pendingOn)
    {
        int expected = 0;
        if (slot.compare_exchange_strong (expected, code)) return;
    }
}

void LabProcessor::noteOff (int semis)
{
    for (auto& slot : pendingOff)
    {
        int expected = 0;
        if (slot.compare_exchange_strong (expected, semis + 1000)) return;
    }
}

void LabProcessor::stopAll() { killAll = true; }

bool LabProcessor::anyActive() const
{
    for (auto& v : voices) if (v.active) return true;
    for (auto& a : pendingOn) if (a.load() != 0) return true;
    return false;
}

void LabProcessor::getPlayheads (const LabSample*, std::vector<float>& out) const
{
    out.clear();
    for (int i = 0; i < maxVoices; ++i)
        if (voices[i].active && playheadCache[i] >= 0.0f) out.push_back (playheadCache[i]);
}

static inline float hermite (const float* d, int len, double pos)
{
    const int i = (int) std::floor (pos);
    const float t = (float) (pos - i);
    auto at = [d, len] (int k) { return d[juce::jlimit (0, len - 1, k)]; };
    const float xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
    const float c = (x1 - xm1) * 0.5f;
    const float v = x0 - x1;
    const float w = c + v;
    const float a = w + v + (x2 - x0) * 0.5f;
    const float b = w + a;
    return ((((a * t) - b) * t + c) * t + x0);
}

void LabProcessor::render (const LabSample* s, const LabParams& p, juce::AudioBuffer<float>& out, int n)
{
    if (n > mixBuf.getNumSamples()) return;

    // ---- control messages from the UI thread
    if (killAll.exchange (false)) for (auto& v : voices) v.active = false;
    for (auto& slot : pendingOff)
    {
        const int code = slot.exchange (0);
        if (code == 0) continue;
        const int semis = code - 1000;
        for (auto& v : voices) if (v.active && ! v.oneShot && v.note == semis) v.releasing = true;
    }
    const float start = juce::jlimit (0.0f, 1.0f, p.regionStart.load());
    const float end   = juce::jlimit (start, 1.0f, p.regionEnd.load());
    const bool reverse = p.reverse.load();
    const int len = s != nullptr ? s->buf.getNumSamples() : 0;
    double s0 = start * len, s1 = juce::jmax ((double) end * len, s0 + 64.0);
    s1 = juce::jmin (s1, (double) len);

    for (auto& slot : pendingOn)
    {
        const int code = slot.exchange (0);
        if (code == 0 || len < 64) continue;
        const int c = code - 1;
        Voice* v = nullptr;
        for (auto& x : voices) if (! x.active) { v = &x; break; }
        if (v == nullptr) for (auto& x : voices) if (x.releasing) { v = &x; break; }
        if (v == nullptr) v = &voices[0];
        v->active = true; v->releasing = false; v->started = true;
        v->oneShot = (c & 1) != 0;
        v->note = (c >> 1) - 64;
        v->pos = reverse ? s1 - 1.0 : s0;
        v->env = 0.0f;
        v->stutterAnchor = v->pos; v->stutterCount = 0; v->stutterRepeats = 0;
        tapeFactor = 1.0; tapeStopping = false;
    }

    mixBuf.clear (0, n);
    if (s == nullptr || len < 64)
    {
        for (int i = 0; i < maxVoices; ++i) { voices[i].active = false; playheadCache[i] = -1.0f; }
        return;
    }

    const float* src[2] = { s->buf.getReadPointer (0), s->buf.getReadPointer (s->buf.getNumChannels() > 1 ? 1 : 0) };
    float* mix[2] = { mixBuf.getWritePointer (0), mixBuf.getWritePointer (1) };

    const double baseInc = p.speed.load() * std::pow (2.0, p.pitch.load() / 12.0) * (s->sourceRate / sr);
    const float wob = p.wobble.load();
    const float stut = p.stutter.load();
    const bool loop = p.loop.load();
    const int stutLen = juce::jmax (64, (int) (sr * (0.25 - 0.22 * stut)));
    const float att = 1.0f / (float) (0.003 * sr), rel = 1.0f / (float) (0.04 * sr);
    const float fadeLen = (float) (0.004 * sr);
    const double dir = reverse ? -1.0 : 1.0;

    bool anyVoice = false;
    for (auto& v : voices) anyVoice |= v.active;

    if (anyVoice)
    {
        for (int i = 0; i < n; ++i)
        {
            lfoPhase += 5.5 / sr; if (lfoPhase >= 1.0) lfoPhase -= 1.0;
            const double wobMul = wob > 0.001f ? std::pow (2.0, (wob * 1.5 * std::sin (lfoPhase * juce::MathConstants<double>::twoPi)) / 12.0) : 1.0;
            if (tapeStopping.load())
            {
                tapeFactor -= 1.0 / (0.8 * sr);
                if (tapeFactor <= 0.0) { tapeFactor = 1.0; tapeStopping = false; for (auto& v : voices) v.active = false; break; }
            }

            for (auto& v : voices)
            {
                if (! v.active) continue;
                if (v.releasing) { v.env -= rel; if (v.env <= 0.0f) { v.active = false; continue; } }
                else if (v.env < 1.0f) v.env = juce::jmin (1.0f, v.env + att);

                float g = v.env;
                if (stut > 0.01f)
                {
                    const float edge = (float) juce::jmin (v.stutterCount, stutLen - v.stutterCount);
                    g *= juce::jmin (1.0f, edge / fadeLen);
                }
                mix[0][i] += hermite (src[0], len, v.pos) * g;
                mix[1][i] += hermite (src[1], len, v.pos) * g;

                v.pos += dir * baseInc * std::pow (2.0, v.note / 12.0) * wobMul * tapeFactor;

                if (stut > 0.01f && ++v.stutterCount >= stutLen)
                {
                    v.stutterCount = 0;
                    if (++v.stutterRepeats < 3) v.pos = v.stutterAnchor;
                    else { v.stutterRepeats = 0; v.stutterAnchor = v.pos; }
                }

                if ((dir > 0 && v.pos >= s1) || (dir < 0 && v.pos < s0))
                {
                    if (loop) { v.pos = dir > 0 ? s0 : s1 - 1.0; v.stutterAnchor = v.pos; }
                    else v.active = false;
                }
            }
        }
    }
    for (int k = 0; k < maxVoices; ++k)
        playheadCache[k] = voices[k].active ? (float) (voices[k].pos / len) : -1.0f;

    // ---- effects (run even when voices stop so echo/reverb tails ring out)
    const float robot = p.robot.load(), drive = p.drive.load(), crush = p.crush.load();
    const float echo = p.echo.load(), verb = p.reverb.load(), fil = p.filter.load();
    const int elen = echoBuf.getNumSamples();
    const int edel = juce::jlimit (1, elen - 1, (int) (sr * 0.32));

    for (int i = 0; i < n; ++i)
    {
        float l = mix[0][i], r = mix[1][i];
        if (robot > 0.001f)
        {
            ringPhase += 55.0 / sr; if (ringPhase >= 1.0) ringPhase -= 1.0;
            const float m = (float) std::sin (ringPhase * juce::MathConstants<double>::twoPi);
            l = l * (1.0f - robot) + l * m * robot * 1.6f;
            r = r * (1.0f - robot) + r * m * robot * 1.6f;
        }
        if (drive > 0.001f)
        {
            const float k = 1.0f + drive * drive * 60.0f;
            l = std::tanh (l * k) / std::tanh (juce::jmin (k, 3.0f));
            r = std::tanh (r * k) / std::tanh (juce::jmin (k, 3.0f));
        }
        if (crush > 0.001f)
        {
            const int hold = 1 + (int) (crush * crush * 24.0f);
            if (++crushCount >= hold) { crushCount = 0; crushHold[0] = l; crushHold[1] = r; }
            const float levels = std::pow (2.0f, 16.0f - crush * 13.0f);
            l = std::round (crushHold[0] * levels) / levels;
            r = std::round (crushHold[1] * levels) / levels;
        }
        mix[0][i] = l; mix[1][i] = r;
    }

    if (std::abs (fil) > 0.01f)
    {
        if (fil < 0) { filt.setType (juce::dsp::StateVariableTPTFilterType::lowpass);  filt.setCutoffFrequency (18000.0f * std::pow (0.011f, -fil)); }
        else         { filt.setType (juce::dsp::StateVariableTPTFilterType::highpass); filt.setCutoffFrequency (20.0f * std::pow (150.0f, fil)); }
        filt.setResonance (1.2f);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) mix[c][i] = filt.processSample (c, mix[c][i]);
    }
    else if (std::abs (lastFilter) > 0.01f) filt.reset();
    lastFilter = fil;

    if (echo > 0.001f)
    {
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < 2; ++c)
            {
                const int rp = (echoPos - edel + elen) % elen;
                const float d = echoBuf.getSample (c, rp);
                echoLp[c] += 0.35f * (d - echoLp[c]);
                echoBuf.setSample (c, echoPos, mix[c][i] + echoLp[c] * (0.25f + echo * 0.5f));
                mix[c][i] += echoLp[c] * echo;
            }
            echoPos = (echoPos + 1) % elen;
        }
    }
    if (verb > 0.001f)
    {
        juce::Reverb::Parameters rp;
        rp.roomSize = 0.88f; rp.damping = 0.35f; rp.wetLevel = verb * 0.8f; rp.dryLevel = 1.0f - verb * 0.35f; rp.width = 1.0f;
        reverb.setParameters (rp);
        reverb.processStereo (mix[0], mix[1], n);
    }

    const float g = juce::Decibels::decibelsToGain (p.volumeDb.load());
    for (int c = 0; c < 2; ++c)
    {
        auto* o = out.getWritePointer (c);
        for (int i = 0; i < n; ++i) o[i] += juce::jlimit (-1.0f, 1.0f, mix[c][i] * g);
    }
}

//==============================================================================
Lab::Lab() {}

void Lab::prepare (double sr, int bs)
{
    rate = sr;
    proc.prepare (sr, bs);
    const int ringLen = (int) (sr * 60.0);
    if (micRing.buf.getNumSamples() != ringLen) { micRing.buf.setSize (2, ringLen); micRing.buf.clear(); micRing.written = 0; }
    if (deskRing.buf.getNumSamples() != ringLen) { deskRing.buf.setSize (2, ringLen); deskRing.buf.clear(); deskRing.written = 0; }
}

void Lab::render (juce::AudioBuffer<float>& out, int n)
{
    const juce::SpinLock::ScopedTryLockType sl (sampleLock);
    if (! sl.isLocked()) return;
    proc.render (sample.get(), params, out, n);
}

void Lab::Ring::write (const juce::AudioBuffer<float>& b, int n)
{
    const int len = buf.getNumSamples();
    if (len == 0 || n > len) return;
    const int start = (int) (written.load() % len);
    const int n1 = juce::jmin (n, len - start);
    for (int c = 0; c < 2; ++c)
    {
        const int sc = juce::jmin (c, b.getNumChannels() - 1);
        buf.copyFrom (c, start, b, sc, 0, n1);
        if (n > n1) buf.copyFrom (c, 0, b, sc, n1, n - n1);
    }
    written += n;
}

std::shared_ptr<LabSample> Lab::Ring::copyLast (juce::int64 frames, double r) const
{
    const int len = buf.getNumSamples();
    const auto w = written.load();
    frames = juce::jmin (frames, w, (juce::int64) len);
    if (frames < 256) return nullptr;
    auto s = std::make_shared<LabSample>();
    s->sourceRate = r;
    s->buf.setSize (2, (int) frames);
    const int start = (int) ((w - frames) % len);
    const int n1 = juce::jmin ((int) frames, len - start);
    for (int c = 0; c < 2; ++c)
    {
        s->buf.copyFrom (c, 0, buf, c, start, n1);
        if (frames > n1) s->buf.copyFrom (c, n1, buf, c, 0, (int) frames - n1);
    }
    return s;
}

void Lab::captureMic (const juce::AudioBuffer<float>& b, int n)     { micRing.write (b, n); }
void Lab::captureDesktop (const juce::AudioBuffer<float>& b, int n) { deskRing.write (b, n); }

static void trimSilence (LabSample& s)
{
    const int len = s.buf.getNumSamples();
    const float thr = juce::Decibels::decibelsToGain (-48.0f);
    int a = 0, b = len - 1;
    while (a < len && s.buf.getMagnitude (a, 1) < thr) ++a;
    while (b > a && s.buf.getMagnitude (b, 1) < thr) --b;
    if (a >= b) return;
    const int margin = (int) (s.sourceRate * 0.03);
    a = juce::jmax (0, a - margin); b = juce::jmin (len - 1, b + margin);
    juce::AudioBuffer<float> t (2, b - a + 1);
    for (int c = 0; c < 2; ++c) t.copyFrom (c, 0, s.buf, c, a, b - a + 1);
    s.buf = std::move (t);
}

std::shared_ptr<LabSample> Lab::grab (Source src, double seconds)
{
    auto s = (src == Mic ? micRing : deskRing).copyLast ((juce::int64) (seconds * rate.load()), rate.load());
    if (s == nullptr) return nullptr;
    trimSilence (*s);
    s->name = (src == Mic ? "Mic grab " : "Desktop grab ") + juce::Time::getCurrentTime().formatted ("%H-%M-%S");
    return s;
}

void Lab::startRecording (Source src)
{
    recSource = (int) src;
    recStart = (src == Mic ? micRing : deskRing).written.load();
}

double Lab::recordingSeconds() const
{
    if (recSource < 0) return 0.0;
    auto& ring = recSource == Mic ? micRing : deskRing;
    return (double) (ring.written.load() - recStart) / rate.load();
}

std::shared_ptr<LabSample> Lab::stopRecording()
{
    if (recSource < 0) return nullptr;
    auto& ring = recSource == Mic ? micRing : deskRing;
    auto s = ring.copyLast (ring.written.load() - recStart, rate.load());
    const auto src = recSource;
    recSource = -1;
    if (s == nullptr) return nullptr;
    trimSilence (*s);
    s->name = (src == Mic ? "Mic rec " : "Desktop rec ") + juce::Time::getCurrentTime().formatted ("%H-%M-%S");
    return s;
}

void Lab::setSample (std::shared_ptr<LabSample> s)
{
    proc.stopAll();
    {
        const juce::SpinLock::ScopedLockType sl (sampleLock);
        std::swap (sample, s);
    }
    params.regionStart = 0.0f;
    params.regionEnd = 1.0f;
    s.reset(); // old sample freed outside the lock
}

std::shared_ptr<LabSample> Lab::getSample() const
{
    const juce::SpinLock::ScopedLockType sl (sampleLock);
    return sample;
}

bool Lab::loadFile (const juce::File& f, juce::AudioFormatManager& fm, juce::String& err)
{
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) { err = "Can't read " + f.getFileName(); return false; }
    const auto maxLen = (juce::int64) (r->sampleRate * 90.0);   // the Play Area is for sounds: 90 s max keeps a song from taking ~100 MB
    const int len = (int) juce::jmin (r->lengthInSamples, maxLen);
    if (len < 64) { err = "Sound is empty"; return false; }
    auto s = std::make_shared<LabSample>();
    s->sourceRate = r->sampleRate;
    s->buf.setSize (2, len);
    r->read (&s->buf, 0, len, 0, true, true);
    if (r->numChannels == 1) s->buf.copyFrom (1, 0, s->buf, 0, 0, len);
    s->name = f.getFileNameWithoutExtension();
    s->file = f;
    setSample (s);
    return true;
}

void Lab::getPlayheads (std::vector<float>& out) const { proc.getPlayheads (nullptr, out); }

juce::File Lab::renderToWav (const juce::File& folder, juce::String& err, const juce::String& fileBase, int format)
{
    auto s = getSample();
    if (s == nullptr) { err = "Nothing loaded"; return {}; }

    LabParams p;
    p.pitch = params.pitch.load(); p.speed = params.speed.load(); p.volumeDb = params.volumeDb.load();
    p.drive = params.drive.load(); p.crush = params.crush.load(); p.filter = params.filter.load();
    p.echo = params.echo.load(); p.reverb = params.reverb.load(); p.wobble = params.wobble.load();
    p.robot = params.robot.load(); p.stutter = params.stutter.load();
    p.regionStart = params.regionStart.load(); p.regionEnd = params.regionEnd.load();
    p.reverse = params.reverse.load(); p.loop = false; p.fullLength = true;

    const double sr = rate.load();
    const int bs = 512;
    LabProcessor off;
    off.prepare (sr, bs);
    off.noteOn (0, true);

    juce::AudioBuffer<float> all (2, 0);
    juce::AudioBuffer<float> block (2, bs);
    const int maxBlocks = (int) (sr * 300.0 / bs);
    int quietBlocks = 0, total = 0;
    std::vector<juce::AudioBuffer<float>> chunks;
    for (int b = 0; b < maxBlocks; ++b)
    {
        block.clear();
        off.render (s.get(), p, block, bs);
        chunks.push_back (block);
        total += bs;
        if (! off.anyActive())
        {
            if (block.getMagnitude (0, bs) < 1.0e-4f) { if (++quietBlocks > (int) (sr * 0.3 / bs)) break; }
            else quietBlocks = 0;
            if (total > maxBlocks * bs) break;
        }
    }
    all.setSize (2, total);
    int pos = 0;
    for (auto& c : chunks) { for (int ch = 0; ch < 2; ++ch) all.copyFrom (ch, pos, c, ch, 0, bs); pos += bs; }

    LabSample tmp; tmp.buf = all; tmp.sourceRate = sr;
    trimSilence (tmp);

    folder.createDirectory();
    auto name = juce::File::createLegalFileName (s->name.isEmpty() ? juce::String ("lab") : s->name);
    auto file = folder.getNonexistentChildFile (fileBase.isNotEmpty() ? juce::File::createLegalFileName (fileBase) : name + " (lab)", Playlist::extensionFor (format), false);
    std::unique_ptr<juce::OutputStream> os (file.createOutputStream());
    if (os == nullptr) { err = "Can't write " + file.getFullPathName(); return {}; }
    auto w = Playlist::createWriter (os, sr, Playlist::channelsWorthWriting (tmp.buf), format);
    if (w == nullptr) { os.reset(); file.deleteFile(); err = "Couldn't create the file writer"; return {}; }
    w->writeFromAudioSampleBuffer (tmp.buf, 0, tmp.buf.getNumSamples());
    return file;
}

juce::File Lab::renderMelodyToWav (const Melody& mel, const juce::File& folder, juce::String& err, juce::String fileBase, int format)
{
    auto s = getSample();
    if (s == nullptr) { err = "Nothing loaded"; return {}; }
    if (mel.notes.empty()) { err = "No melody notes"; return {}; }

    // Same param snapshot the live "save as pad" render uses.
    LabParams p;
    p.pitch = params.pitch.load(); p.speed = params.speed.load(); p.volumeDb = params.volumeDb.load();
    p.drive = params.drive.load(); p.crush = params.crush.load(); p.filter = params.filter.load();
    p.echo = params.echo.load(); p.reverb = params.reverb.load(); p.wobble = params.wobble.load();
    p.robot = params.robot.load(); p.stutter = params.stutter.load();
    p.regionStart = params.regionStart.load(); p.regionEnd = params.regionEnd.load();
    p.reverse = params.reverse.load(); p.loop = false; p.fullLength = true;

    const double sr = rate.load();
    const int bs = 512;
    LabProcessor off;
    off.prepare (sr, bs);

    // Note-ons at startSec, note-offs at startSec+lenSec, each sorted by time.
    struct Ev { double t; int semis; };
    std::vector<Ev> ons, offs;
    ons.reserve (mel.notes.size()); offs.reserve (mel.notes.size());
    for (auto& mn : mel.notes)
    {
        ons.push_back  ({ mn.startSec,              mn.note - 60 });
        offs.push_back ({ mn.startSec + mn.lenSec,  mn.note - 60 });
    }
    std::sort (ons.begin(),  ons.end(),  [] (const Ev& a, const Ev& b) { return a.t < b.t; });
    std::sort (offs.begin(), offs.end(), [] (const Ev& a, const Ev& b) { return a.t < b.t; });
    size_t oi = 0, fi = 0;

    const double tail = 2.0;                        // let reverb / echo tails ring out
    const double totalSec = mel.lengthSec + tail;
    const int maxBlocks = (int) (sr * 300.0 / bs);  // hard cap: 5 minutes

    std::vector<juce::AudioBuffer<float>> chunks;
    juce::AudioBuffer<float> block (2, bs);
    int total = 0, quietBlocks = 0;
    for (int b = 0; b < maxBlocks; ++b)
    {
        const double blockEndSec = (double) (total + bs) / sr;
        // fire everything up to the end of this block, offs before ons so a retrigger of the same note works
        while (fi < offs.size() && offs[fi].t < blockEndSec) { off.noteOff (offs[fi].semis); ++fi; }
        while (oi < ons.size()  && ons[oi].t  < blockEndSec) { off.noteOn  (ons[oi].semis, false); ++oi; }

        block.clear();
        off.render (s.get(), p, block, bs);
        chunks.push_back (block);
        total += bs;

        if (oi >= ons.size() && fi >= offs.size() && blockEndSec >= totalSec)
        {
            if (! off.anyActive() && block.getMagnitude (0, bs) < 1.0e-4f) { if (++quietBlocks > (int) (sr * 0.3 / bs)) break; }
            else quietBlocks = 0;
        }
    }

    juce::AudioBuffer<float> all (2, total);
    int pos = 0;
    for (auto& c : chunks) { for (int ch = 0; ch < 2; ++ch) all.copyFrom (ch, pos, c, ch, 0, bs); pos += bs; }

    LabSample tmp; tmp.buf = all; tmp.sourceRate = sr;
    trimSilence (tmp);

    folder.createDirectory();
    auto name = juce::File::createLegalFileName (mel.name.isEmpty() ? juce::String ("melody") : mel.name);
    auto file = folder.getNonexistentChildFile (fileBase.isNotEmpty() ? juce::File::createLegalFileName (fileBase) : name + " (melody)", Playlist::extensionFor (format), false);
    std::unique_ptr<juce::OutputStream> os (file.createOutputStream());
    if (os == nullptr) { err = "Can't write " + file.getFullPathName(); return {}; }
    auto w = Playlist::createWriter (os, sr, Playlist::channelsWorthWriting (tmp.buf), format);
    if (w == nullptr) { os.reset(); file.deleteFile(); err = "Couldn't create the file writer"; return {}; }
    w->writeFromAudioSampleBuffer (tmp.buf, 0, tmp.buf.getNumSamples());
    return file;
}
