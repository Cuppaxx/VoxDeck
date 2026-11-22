#include "Playlist.h"

namespace Playlist
{
//==============================================================================
static juce::File reverseCacheFor (const juce::File& f)
{
    const auto key = juce::String::toHexString ((f.getFullPathName() + juce::String (f.getLastModificationTime().toMilliseconds())).hashCode64());
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("VoxDeck").getChildFile ("reversed").getChildFile (key + ".wav");
}

juce::File Clip::playbackFile() const
{
    if (! reverse) return file;
    auto cached = reverseCacheFor (file);
    return cached.existsAsFile() ? cached : file;
}

juce::File reversedCopy (const juce::File& f, juce::AudioFormatManager& fm)
{
    auto out = reverseCacheFor (f);
    if (out.existsAsFile()) return out;
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return {};
    const auto len = (int) juce::jmin (r->lengthInSamples, (juce::int64) (r->sampleRate * 60 * 20));
    juce::AudioBuffer<float> buf ((int) juce::jmax (1u, juce::jmin (2u, r->numChannels)), len);
    r->read (&buf, 0, len, 0, true, true);
    buf.reverse (0, len);
    out.getParentDirectory().createDirectory();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (out.createOutputStream());
    if (os == nullptr) return {};
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), r->sampleRate, (unsigned int) buf.getNumChannels(), 24, {}, 0));
    if (w == nullptr) return {};
    os.release();
    w->writeFromAudioSampleBuffer (buf, 0, len);
    return out;
}

float peakOf (const Clip& c, juce::AudioFormatManager& fm)
{
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (c.file));
    if (r == nullptr) return 1.0f;
    const auto start = (juce::int64) (c.offsetSec * r->sampleRate);
    const auto len = juce::jmin (r->lengthInSamples - start, (juce::int64) (r->sampleRate * 60 * 20));
    float lo[2] {}, hi[2] {};
    r->readMaxLevels (start, len, lo[0], hi[0], lo[1], hi[1]);
    return juce::jmax (std::abs (lo[0]), hi[0], std::abs (lo[1]), hi[1]);
}
//==============================================================================
Arrangement::Arrangement()
{
    for (int i = 0; i < 12; ++i) tracks.push_back ({ "Track " + juce::String (i + 1), false, 0.0f });
}

Clip* Arrangement::find (int id)
{
    for (auto& c : clips) if (c.id == id) return &c;
    return nullptr;
}

double Arrangement::endBeat() const
{
    double e = 0.0;
    for (auto& c : clips) e = juce::jmax (e, c.startBeat + c.lengthBeats);
    return e;
}

Clip* Arrangement::addFile (const juce::File& f, int track, double startBeat, juce::AudioFormatManager& fm, juce::Colour colour)
{
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr || r->sampleRate <= 0) return nullptr;
    Clip c;
    c.id = nextId++;
    c.track = juce::jlimit (0, (int) tracks.size() - 1, track);
    c.file = f;
    c.name = f.getFileNameWithoutExtension();
    c.fileSeconds = (double) r->lengthInSamples / r->sampleRate;
    c.startBeat = juce::jmax (0.0, startBeat);
    c.lengthBeats = juce::jmax (0.05, c.fileSeconds / secondsPerBeat());
    c.colour = colour;
    clips.push_back (c);
    return &clips.back();
}

std::unique_ptr<juce::XmlElement> Arrangement::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("Playlist");
    x->setAttribute ("bpm", bpm);
    x->setAttribute ("loopStart", loopStart);
    x->setAttribute ("loopEnd", loopEnd);
    x->setAttribute ("loopOn", loopOn);
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        auto* t = x->createNewChildElement ("Track");
        t->setAttribute ("index", (int) i);
        t->setAttribute ("name", tracks[i].name);
        t->setAttribute ("mute", tracks[i].mute);
        t->setAttribute ("gain", (double) tracks[i].gainDb);
    }
    for (auto& c : clips)
    {
        auto* e = x->createNewChildElement ("Clip");
        e->setAttribute ("track", c.track);
        e->setAttribute ("file", c.file.getFullPathName());
        e->setAttribute ("name", c.name);
        e->setAttribute ("start", c.startBeat);
        e->setAttribute ("length", c.lengthBeats);
        e->setAttribute ("offset", c.offsetSec);
        e->setAttribute ("gain", (double) c.gain);
        e->setAttribute ("colour", c.colour.toString());
        e->setAttribute ("fileSeconds", c.fileSeconds);
        if (std::abs (c.pan) > 0.001f) e->setAttribute ("pan", (double) c.pan);
        if (c.pitchSemis != 0) e->setAttribute ("semis", c.pitchSemis);
        if (std::abs (c.pitchCents) > 0.01f) e->setAttribute ("cents", (double) c.pitchCents);
        if (c.fadeInSec > 0.0) e->setAttribute ("fadeIn", c.fadeInSec);
        if (c.fadeOutSec > 0.0) e->setAttribute ("fadeOut", c.fadeOutSec);
        if (std::abs (c.fadeCurve - 0.5f) > 0.001f) e->setAttribute ("curve", (double) c.fadeCurve);
        if (c.reverse) e->setAttribute ("reverse", true);
        if (c.normalize) { e->setAttribute ("normalize", true); e->setAttribute ("normGain", (double) c.normGain); }
        if (! c.declick) e->setAttribute ("declick", false);
        if (c.loop) e->setAttribute ("loop", true);
        if (c.mute) e->setAttribute ("mute", true);
    }
    return x;
}

void Arrangement::fromXml (const juce::XmlElement& x)
{
    bpm = juce::jlimit (20.0, 400.0, x.getDoubleAttribute ("bpm", 140.0));
    loopStart = x.getDoubleAttribute ("loopStart", 0.0);
    loopEnd = x.getDoubleAttribute ("loopEnd", 16.0);
    loopOn = x.getBoolAttribute ("loopOn", false);
    for (auto* t : x.getChildWithTagNameIterator ("Track"))
    {
        const int i = t->getIntAttribute ("index", -1);
        if (i < 0 || i >= (int) tracks.size()) continue;
        tracks[(size_t) i] = { t->getStringAttribute ("name", tracks[(size_t) i].name), t->getBoolAttribute ("mute"), (float) t->getDoubleAttribute ("gain") };
    }
    clips.clear();
    for (auto* e : x.getChildWithTagNameIterator ("Clip"))
    {
        Clip c;
        c.id = nextId++;
        c.track = juce::jlimit (0, (int) tracks.size() - 1, e->getIntAttribute ("track"));
        c.file = juce::File (e->getStringAttribute ("file"));
        c.name = e->getStringAttribute ("name", c.file.getFileNameWithoutExtension());
        c.startBeat = e->getDoubleAttribute ("start");
        c.lengthBeats = juce::jmax (0.05, e->getDoubleAttribute ("length", 4.0));
        c.offsetSec = e->getDoubleAttribute ("offset");
        c.gain = (float) e->getDoubleAttribute ("gain", 1.0);
        c.colour = juce::Colour::fromString (e->getStringAttribute ("colour", "ff4f7d8c"));
        c.fileSeconds = e->getDoubleAttribute ("fileSeconds");
        c.pan = (float) e->getDoubleAttribute ("pan");
        c.pitchSemis = e->getIntAttribute ("semis");
        c.pitchCents = (float) e->getDoubleAttribute ("cents");
        c.fadeInSec = e->getDoubleAttribute ("fadeIn");
        c.fadeOutSec = e->getDoubleAttribute ("fadeOut");
        c.fadeCurve = (float) e->getDoubleAttribute ("curve", 0.5);
        c.reverse = e->getBoolAttribute ("reverse");
        c.normalize = e->getBoolAttribute ("normalize");
        c.normGain = (float) e->getDoubleAttribute ("normGain", 1.0);
        c.declick = e->getBoolAttribute ("declick", true);
        c.loop = e->getBoolAttribute ("loop");
        c.mute = e->getBoolAttribute ("mute");
        clips.push_back (c);
    }
}

//==============================================================================
// Where a clip starts reading in the file it plays. A reversed clip plays the same stretch of audio, backwards,
// from the reversed render, so its read start is mirrored.
static double clipSourceStart (const Clip& c, double secPerBeat, bool reversedFile)
{
    if (! reversedFile) return c.offsetSec;
    return juce::jmax (0.0, c.fileSeconds - c.offsetSec - c.lengthBeats * secPerBeat * c.speed());
}

static int tmpSizeFor (int bs, double srcRate, double sr) { return (int) std::ceil (bs * 2 * (srcRate / sr) * 4.2) + 64; }   // room for +24 st

Player::Player (juce::AudioFormatManager& f) : formats (f)
{
    thread.startThread (juce::Thread::Priority::high);
}

Player::~Player()
{
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        streams.clear();
    }
    thread.stopThread (2000);
}

void Player::prepare (double sampleRate, int blockSize)
{
    sr = sampleRate; bs = juce::jmax (32, blockSize);
    work.setSize (2, bs * 2 + 64);
    const juce::SpinLock::ScopedLockType sl (lock);
    for (auto& s : streams)
        s->tmp.setSize (2, tmpSizeFor (bs, s->srcRate, sr));
}

void Player::sync (const Arrangement& a)
{
    std::vector<std::unique_ptr<Stream>> next, old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        old.swap (streams);
    }
    for (auto& c : a.clips)
    {
        std::unique_ptr<Stream> s;
        for (auto& o : old)
            if (o != nullptr && o->clip.id == c.id && o->clip.playbackFile() == c.playbackFile()) { s = std::move (o); break; }
        if (s == nullptr)
        {
            auto* r = formats.createReaderFor (c.playbackFile());
            if (r == nullptr) continue;
            s = std::make_unique<Stream>();
            s->srcRate = r->sampleRate;
            s->reader = std::make_unique<juce::AudioFormatReaderSource> (r, true);
            s->buffer = std::make_unique<juce::BufferingAudioSource> (s->reader.get(), thread, false, (int) (s->srcRate * 0.75), 2, false);   // 0.75 s read-ahead per clip (2 s cost ~1 MB a clip)
            s->buffer->prepareToPlay (bs, s->srcRate);
            const auto startFrame = (juce::int64) (clipSourceStart (c, 60.0 / a.bpm, c.reverse && c.playbackFile() != c.file) * s->srcRate);
            s->buffer->setNextReadPosition (startFrame);
            s->expected = startFrame;
            s->tmp.setSize (2, tmpSizeFor (bs, s->srcRate, sr));
        }
        s->clip = c;
        s->reversed = c.reverse && c.playbackFile() != c.file;
        next.push_back (std::move (s));
    }
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        streams.swap (next);
        tracks = a.tracks;
        bpm = a.bpm; loopStart = a.loopStart; loopEnd = a.loopEnd; loopOn = a.loopOn;
    }
    // old / unused streams are destroyed here, outside the lock
}

double Player::positionBeats() const
{
    return posSamples.load() / (sr * 60.0 / bpm);
}

void Player::setPositionBeats (double b)
{
    posSamples = juce::jmax (0.0, b) * (sr * 60.0 / bpm);
}

void Player::preroll (double atBeat)
{
    const double spb = sr * 60.0 / bpm;
    const double at = atBeat * spb;
    const juce::SpinLock::ScopedLockType sl (lock);
    for (auto& s : streams)
    {
        const double S = s->clip.startBeat * spb, E = S + s->clip.lengthBeats * spb;
        const double within = (at >= S && at < E) ? (at - S) : 0.0;
        const double startF = clipSourceStart (s->clip, 60.0 / bpm, s->reversed) * s->srcRate;
        double srcWithin = within * (s->srcRate / sr) * s->clip.speed();
        const double loopLen = (double) s->reader->getTotalLength() - startF;
        if (s->clip.loop && loopLen > 64) srcWithin = std::fmod (srcWithin, loopLen);
        const auto frame = (juce::int64) (startF + srcWithin);
        s->buffer->setNextReadPosition (frame);
        s->expected = frame;
        s->interp[0].reset(); s->interp[1].reset(); s->sinc[0].reset(); s->sinc[1].reset();
        if (at >= S - spb && at < E)   // about to be heard: make sure data is ready
        {
            juce::AudioSourceChannelInfo info (&s->tmp, 0, juce::jmin (s->tmp.getNumSamples(), 256));
            s->buffer->waitForNextAudioBlockReady (info, 250);
        }
    }
}

void Player::play()
{
    playStartBeat = positionBeats();
    preroll (playStartBeat);
    playing = true;
}

void Player::pause() { playing = false; }

void Player::stop()
{
    const bool was = playing.exchange (false);
    if (was) setPositionBeats (playStartBeat);
    else setPositionBeats (0.0);   // second STOP goes back to the start, like FL
}

void Player::render (juce::AudioBuffer<float>& out, int n)
{
    if (! playing.load()) return;
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked()) return;
    if (n > work.getNumSamples()) return;

    const double spb = sr * 60.0 / bpm;
    const bool pat = patternMode.load();
    double ls = loopStart * spb, le = loopEnd * spb;
    bool looping = loopOn || pat;
    if (pat && ! loopOn) { ls = 0.0; le = 16.0 * spb; }
    if (le <= ls + 64) looping = false;

    double pos = posSamples.load();
    int done = 0;
    while (done < n)
    {
        int seg = n - done;
        if (looping && pos < le && pos + seg > le) seg = juce::jmax (1, (int) (le - pos));
        renderSegment (out, done, seg, pos);
        pos += seg;
        done += seg;
        if (looping && pos >= le) pos = ls + (pos - le);
    }
    posSamples = pos;
}

void Player::renderSegment (juce::AudioBuffer<float>& out, int outOffset, int n, double from)
{
    const double spb = sr * 60.0 / bpm;
    const double to = from + n;
    for (auto& sp : streams)
    {
        auto& s = *sp;
        const double S = s.clip.startBeat * spb, E = S + s.clip.lengthBeats * spb;
        const auto startFrame = (juce::int64) (clipSourceStart (s.clip, 60.0 / bpm, s.reversed) * s.srcRate);

        if (E <= from || S >= to)
        {
            // coming up soon: get the buffer filling from the clip's start so it doesn't begin with a gap
            if (S >= to && S - from < sr * 1.5 && s.expected != startFrame)
            {
                s.buffer->setNextReadPosition (startFrame);
                s.expected = startFrame;
                s.interp[0].reset(); s.interp[1].reset(); s.sinc[0].reset(); s.sinc[1].reset();
            }
            continue;
        }
        const int tr = juce::jlimit (0, (int) tracks.size() - 1, s.clip.track);
        if (s.clip.mute || tracks.empty() || tracks[(size_t) tr].mute) { s.expected = -1; continue; }

        const double a = juce::jmax (S, from), b = juce::jmin (E, to);
        const int count = juce::jmin ((int) std::round (b - a), work.getNumSamples());
        if (count <= 0) continue;
        const int oo = outOffset + (int) std::round (a - from);
        const double ratio = s.srcRate / sr * s.clip.speed();   // resample: pitch and speed move together
        const double loopLen = (double) (s.reader->getTotalLength() - startFrame);

        // read in pieces so a looping clip wraps exactly at the end of the file
        int got = 0;
        while (got < count)
        {
            double within = (a - S + got) * ratio;
            int piece = count - got;
            if (s.clip.loop && loopLen > 64)
            {
                within = std::fmod (within, loopLen);
                piece = juce::jlimit (1, count - got, (int) std::ceil ((loopLen - within) / ratio));
            }
            const auto want = startFrame + (juce::int64) std::floor (within);
            if (std::llabs (want - s.expected) > 2)
            {
                s.expected = want;
                s.interp[0].reset(); s.interp[1].reset(); s.sinc[0].reset(); s.sinc[1].reset();
            }
            const int need = juce::jmin (s.tmp.getNumSamples(), (int) std::ceil (piece * ratio) + 4);
            s.buffer->setNextReadPosition (s.expected);
            juce::AudioSourceChannelInfo info (&s.tmp, 0, need);
            s.buffer->getNextAudioBlock (info);

            int used = piece;
            if (std::abs (ratio - 1.0) < 1.0e-9)
            {
                for (int c = 0; c < 2; ++c) work.copyFrom (c, got, s.tmp, c, 0, piece);
            }
            else
            {
                if (highQuality.load())
                {
                    used = s.sinc[0].process (ratio, s.tmp.getReadPointer (0), work.getWritePointer (0, got), piece);
                    s.sinc[1].process (ratio, s.tmp.getReadPointer (1), work.getWritePointer (1, got), piece);
                }
                else
                {
                    used = s.interp[0].process (ratio, s.tmp.getReadPointer (0), work.getWritePointer (0, got), piece);
                    s.interp[1].process (ratio, s.tmp.getReadPointer (1), work.getWritePointer (1, got), piece);
                }
            }
            s.expected += used;
            got += piece;
        }

        // gain, pan, fades (with the chosen curve) and the 64-sample declick at the clip's edges
        const float g = s.clip.gain * (s.clip.normalize ? s.clip.normGain : 1.0f)
                      * juce::Decibels::decibelsToGain (tracks[(size_t) tr].gainDb, -60.0f);
        const float pl = g * juce::jmin (1.0f, 1.0f - s.clip.pan), pr = g * juce::jmin (1.0f, 1.0f + s.clip.pan);
        const double fi = s.clip.fadeInSec * sr, fo = s.clip.fadeOutSec * sr;
        const float expo = std::pow (4.0f, (s.clip.fadeCurve - 0.5f) * 2.0f);
        for (int i = 0; i < count; ++i)
        {
            const double t = a - S + i, tEnd = E - (a + i);
            float env = s.clip.declick ? (float) juce::jmin (1.0, juce::jmin (t, tEnd) / 64.0) : 1.0f;
            if (fi > 1.0 && t < fi) env *= std::pow ((float) (t / fi), expo);
            if (fo > 1.0 && tEnd < fo) env *= std::pow ((float) (tEnd / fo), expo);
            out.addSample (0, oo + i, work.getSample (0, i) * pl * env);
            out.addSample (1, oo + i, work.getSample (1, i) * pr * env);
        }
    }
}
//==============================================================================
juce::File recordingsFolder()
{
    auto d = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("VoxDeck").getChildFile ("Recordings");
    d.createDirectory();
    return d;
}

juce::String takeName (const juce::String& prefix)
{
    return prefix + " " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
}

juce::String extensionFor (int format) { return format == RecFlac24 ? ".flac" : format == RecOgg ? ".ogg" : ".wav"; }

juce::String formatName (int format)
{
    switch (format)
    {
        case RecWav16:  return "WAV 16-bit";
        case RecWav24:  return "WAV 24-bit";
        case RecWav32f: return "WAV 32-bit float";
        case RecOgg:    return "OGG Vorbis (small)";
        default:        return "FLAC 24-bit (lossless)";
    }
}

std::unique_ptr<juce::AudioFormatWriter> createWriter (std::unique_ptr<juce::OutputStream>& os, double sr, int channels, int format)
{
    if (os == nullptr) return {};
    const auto ch = (unsigned) juce::jlimit (1, 2, channels);
    std::unique_ptr<juce::AudioFormatWriter> w;
    if (format == RecFlac24)  { juce::FlacAudioFormat flac; w.reset (flac.createWriterFor (os.get(), sr, ch, 24, {}, 0)); }
    else if (format == RecOgg)
    {
        juce::OggVorbisAudioFormat ogg;
        const auto q = ogg.getQualityOptions();
        int qi = q.indexOf ("160 kbps"); if (qi < 0) qi = juce::jmax (0, q.size() / 2);
        w.reset (ogg.createWriterFor (os.get(), sr, ch, 16, {}, qi));
    }
    else { juce::WavAudioFormat wav; w.reset (wav.createWriterFor (os.get(), sr, ch, format == RecWav16 ? 16 : format == RecWav32f ? 32 : 24, {}, 0)); }
    if (w != nullptr) os.release();
    return w;
}

int channelsWorthWriting (const juce::AudioBuffer<float>& b)
{
    if (b.getNumChannels() < 2) return 1;
    const float* l = b.getReadPointer (0);
    const float* r = b.getReadPointer (1);
    for (int i = 0; i < b.getNumSamples(); ++i) if (std::abs (l[i] - r[i]) > 1.0e-7f) return 2;
    return 1;
}

juce::File writeTake (const juce::String& baseName, const juce::AudioBuffer<float>& b, double sr, int format)
{
    auto f = recordingsFolder().getNonexistentChildFile (juce::File::createLegalFileName (baseName), extensionFor (format), false);
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
    if (os == nullptr) return {};
    auto w = createWriter (os, sr, channelsWorthWriting (b), format);
    if (w == nullptr) { os.reset(); f.deleteFile(); return {}; }
    w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    return f;
}

//==============================================================================
Recorder::Recorder() { thread.startThread(); }
Recorder::~Recorder() { stop(); thread.stopThread (2000); }

bool Recorder::start (const juce::File& f, double sampleRate, int channels)
{
    stop();
    f.getParentDirectory().createDirectory();
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
    if (os == nullptr) return false;
    auto w = createWriter (os, sampleRate, channels, format.load());
    if (w == nullptr) { os.reset(); f.deleteFile(); return false; }
    lastSoundMs = juce::Time::getMillisecondCounterHiRes();
    const juce::ScopedLock sl (writerLock);
    writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), thread, 65536);
    file = f;
    startedMs = juce::Time::getMillisecondCounterHiRes();
    active = true;
    return true;
}

void Recorder::write (const juce::AudioBuffer<float>& b, int n)
{
    if (! active.load()) return;
    const juce::ScopedTryLock sl (writerLock);
    if (sl.isLocked() && writer != nullptr) writer->write (b.getArrayOfReadPointers(), n);
    // runaway protection: when did this take last have anything but digital silence?
    if (b.getMagnitude (0, 0, n) > 1.0e-5f || (b.getNumChannels() > 1 && b.getMagnitude (1, 0, n) > 1.0e-5f)) lastSoundMs = juce::Time::getMillisecondCounterHiRes();
}

juce::File Recorder::stop()
{
    if (! active.exchange (false)) return {};
    const juce::ScopedLock sl (writerLock);
    writer.reset();   // flushes and closes the file
    return file;
}
}
