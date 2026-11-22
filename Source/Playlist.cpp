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

double Arrangement::songEndBeat() const
{
    const double bar = juce::jmax (1, beatsPerBar);
    const double e = endBeat();
    return e <= 0.0 ? 4.0 * bar : std::ceil (e / bar - 1.0e-6) * bar;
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
    x->setAttribute ("loopSet", loopSet);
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
    // older sessions: a region counts as set unless it's the untouched default; a sub-beat "loop" was an accidental click
    loopSet = x.getBoolAttribute ("loopSet", ! (loopStart == 0.0 && loopEnd == 16.0));
    if (loopSet && loopEnd - loopStart < minLoopBeats) { loopSet = false; loopOn = false; loopStart = 0.0; loopEnd = 16.0; }
    {
        // 12 tracks at least; more when the arrangement has them (e.g. stems added under a clip). Undo shrinks back.
        int saved = 0;
        for (auto* t : x.getChildWithTagNameIterator ("Track")) saved = juce::jmax (saved, t->getIntAttribute ("index", -1) + 1);
        const int want = juce::jlimit (12, 128, saved);
        while ((int) tracks.size() < want) tracks.push_back ({ "Track " + juce::String ((int) tracks.size() + 1), false, 0.0f });
        if ((int) tracks.size() > want) tracks.resize ((size_t) want);
    }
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
    {
        s->tmp.setSize (2, tmpSizeFor (bs, s->srcRate, sr));
        s->have = 0;
    }
}

void Player::seek (Stream& s, juce::int64 frame)
{
    s.buffer->setNextReadPosition (frame);
    s.readPos = s.expected = s.tmpStart = frame;
    s.have = 0;
    s.srcOffset = 0.0;
    s.interp[0].reset(); s.interp[1].reset(); s.sinc[0].reset(); s.sinc[1].reset();
}

// tmp[0, need) = the source from s.expected on. Samples already in tmp are kept (the resampler looks a few samples
// ahead of what it consumes); only the missing ones are read, always moving forward through the disk buffer.
void Player::fill (Stream& s, int need)
{
    if (s.have > 0 && s.expected >= s.tmpStart && s.expected <= s.tmpStart + s.have)
    {
        const int drop = (int) (s.expected - s.tmpStart), keep = s.have - drop;
        if (drop > 0 && keep > 0)
            for (int c = 0; c < s.tmp.getNumChannels(); ++c)
            {
                auto* p = s.tmp.getWritePointer (c);
                std::memmove (p, p + drop, sizeof (float) * (size_t) keep);
            }
        s.have = keep;
    }
    else s.have = 0;
    s.tmpStart = s.expected;
    if (s.have >= need) return;

    const auto from = s.tmpStart + s.have;
    if (s.readPos != from) { s.buffer->setNextReadPosition (from); s.readPos = from; }
    juce::AudioSourceChannelInfo info (&s.tmp, s.have, need - s.have);
    s.buffer->getNextAudioBlock (info);
    s.readPos += need - s.have;
    s.have = need;
}

std::unique_ptr<Player::Stream> Player::openStream (const Clip& c, bool withSpare, double secPerBeat)
{
    auto* r = formats.createReaderFor (c.playbackFile());
    if (r == nullptr) return nullptr;
    auto s = std::make_unique<Stream>();
    s->srcRate = r->sampleRate;
    s->reader = std::make_unique<juce::AudioFormatReaderSource> (r, true);
    s->buffer = std::make_unique<juce::BufferingAudioSource> (s->reader.get(), thread, false, (int) (s->srcRate * 0.75), 2, false);   // 0.75 s read-ahead per clip
    s->buffer->prepareToPlay (bs, s->srcRate);
    s->clip = c;
    s->reversed = c.reverse && c.playbackFile() != c.file;
    s->tmp.setSize (2, tmpSizeFor (bs, s->srcRate, sr));
    seek (*s, (juce::int64) (clipSourceStart (c, secPerBeat, s->reversed) * s->srcRate));
    if (withSpare)
        if (auto* r2 = formats.createReaderFor (c.playbackFile()))
        {
            s->reader2 = std::make_unique<juce::AudioFormatReaderSource> (r2, true);
            s->buffer2 = std::make_unique<juce::BufferingAudioSource> (s->reader2.get(), thread, false, (int) (s->srcRate * 0.75), 2, false);
            s->buffer2->prepareToPlay (bs, s->srcRate);
        }
    return s;
}

void Player::sync (const Arrangement& a)
{
    // Message thread only, and the only writer of `streams`, so the list can be read here without the lock.
    // Files are opened first; the lock is then held just to move pointers, and the audio thread never sees
    // an empty list in between (it used to, on every edit: a short gap each time a knob moved).
    const double secPerBeat = 60.0 / a.bpm;
    const bool pat = patternMode.load();
    double ls = a.loopFrom(), le = a.loopTo();
    const bool looping = a.loopOn || pat;
    if (pat && ! a.loopOn) { ls = 0.0; le = 16.0; }
    const double soonBeats = 1.5 / secPerBeat;
    // a clip still playing in the last 1.5 s before the loop end can't pre-read the loop start with its own buffer
    auto spareFor = [&] (const Clip& c)
    {
        return looping && le > ls && c.startBeat < le && c.startBeat + c.lengthBeats > le - soonBeats
            && c.startBeat + c.lengthBeats > ls && c.startBeat < ls + soonBeats;
    };

    const size_t n = a.clips.size();
    std::vector<Stream*> kept (n, nullptr);
    std::vector<std::unique_ptr<Stream>> fresh (n);
    std::vector<std::unique_ptr<juce::AudioFormatReaderSource>> newReader2 (n);
    std::vector<std::unique_ptr<juce::BufferingAudioSource>> newBuffer2 (n);
    for (size_t i = 0; i < n; ++i)
    {
        const auto& c = a.clips[i];
        for (auto& o : streams)
            if (o->clip.id == c.id && o->clip.playbackFile() == c.playbackFile() && std::find (kept.begin(), kept.end(), o.get()) == kept.end())
            {
                kept[i] = o.get();
                break;
            }
        if (kept[i] == nullptr) { fresh[i] = openStream (c, spareFor (c), secPerBeat); continue; }
        if (spareFor (c) && kept[i]->buffer2 == nullptr)
            if (auto* r = formats.createReaderFor (c.playbackFile()))
            {
                newReader2[i] = std::make_unique<juce::AudioFormatReaderSource> (r, true);
                newBuffer2[i] = std::make_unique<juce::BufferingAudioSource> (newReader2[i].get(), thread, false, (int) (kept[i]->srcRate * 0.75), 2, false);
                newBuffer2[i]->prepareToPlay (bs, kept[i]->srcRate);
            }
    }

    std::vector<std::unique_ptr<Stream>> next, old;
    std::vector<std::unique_ptr<juce::AudioFormatReaderSource>> oldReader2;
    std::vector<std::unique_ptr<juce::BufferingAudioSource>> oldBuffer2;   // declared last: destroyed before their readers
    next.reserve (n);
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        old.swap (streams);
        for (size_t i = 0; i < n; ++i)
        {
            if (kept[i] != nullptr)
            {
                auto it = std::find_if (old.begin(), old.end(), [&] (const std::unique_ptr<Stream>& o) { return o.get() == kept[i]; });
                if (it == old.end()) continue;
                auto s = std::move (*it);
                s->clip = a.clips[i];
                s->reversed = s->clip.reverse && s->clip.playbackFile() != s->clip.file;
                if (newBuffer2[i] != nullptr)
                {
                    s->reader2 = std::move (newReader2[i]);
                    s->buffer2 = std::move (newBuffer2[i]);
                    s->spareAt = -1;
                }
                else if (s->buffer2 != nullptr && ! spareFor (s->clip))
                {
                    oldBuffer2.push_back (std::move (s->buffer2));
                    oldReader2.push_back (std::move (s->reader2));
                    s->spareAt = -1;
                }
                next.push_back (std::move (s));
            }
            else if (fresh[i] != nullptr) next.push_back (std::move (fresh[i]));
        }
        streams.swap (next);
        tracks = a.tracks;
        bpm = a.bpm; loopStart = a.loopFrom(); loopEnd = a.loopTo(); loopOn = a.loopOn;
    }
    // streams and spare buffers no longer used are destroyed here, outside the lock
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
        seek (*s, (juce::int64) (startF + srcWithin));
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
    if (! playing.load()) { renderedTo = -1.0; return; }
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked()) return;
    if (n > work.getNumSamples()) return;

    const double spb = sr * 60.0 / bpm;
    const bool pat = patternMode.load();
    double ls = loopStart * spb, le = loopEnd * spb;
    bool looping = loopOn || pat;
    if (pat && ! loopOn) { ls = 0.0; le = 16.0 * spb; }
    if (le <= ls + 64) looping = false;

    // the playhead jumped (moved by hand, or the loop wrapped): clips go back to their timeline positions
    auto jumped = [this] { for (auto& s : streams) s->srcOffset = 0.0; };
    double pos = posSamples.load();
    if (std::abs (pos - renderedTo) > 1.0) jumped();
    int done = 0;
    while (done < n)
    {
        int seg = n - done;
        if (looping && pos < le && pos + seg > le) seg = juce::jmax (1, (int) (le - pos));
        renderSegment (out, done, seg, pos, looping, ls, le);
        pos += seg;
        done += seg;
        if (looping && pos >= le) { pos = ls + (pos - le); jumped(); }
    }
    posSamples = pos;
    renderedTo = pos;
}

void Player::renderSegment (juce::AudioBuffer<float>& out, int outOffset, int n, double from, bool looping, double ls, double le)
{
    const double spb = sr * 60.0 / bpm;
    const double to = from + n;
    const double soon = sr * 1.5;
    const bool wrapSoon = looping && le > ls && from < le && le - from < soon;
    for (auto& sp : streams)
    {
        auto& s = *sp;
        const double S = s.clip.startBeat * spb, E = S + s.clip.lengthBeats * spb;
        const auto startFrame = (juce::int64) (clipSourceStart (s.clip, 60.0 / bpm, s.reversed) * s.srcRate);
        const double ratio = s.srcRate / sr * s.clip.speed();   // resample: pitch and speed move together
        const double loopLen = (double) (s.reader->getTotalLength() - startFrame);
        auto frameAt = [&] (double t)   // the source frame heard at timeline sample t
        {
            double within = juce::jmax (0.0, t - S) * ratio;
            if (s.clip.loop && loopLen > 64) within = std::fmod (within, loopLen);
            return startFrame + (juce::int64) std::floor (within);
        };

        // the loop is about to restart and this clip is heard right after: have those samples read already
        const bool afterWrap = wrapSoon && E > ls && S < ls + soon;
        if (afterWrap)
        {
            const auto target = frameAt (juce::jmax (ls, S));
            const bool busy = S < le && E > from;   // still to be heard before the wrap
            if (! busy) { if (s.expected != target) seek (s, target); }
            else if (s.buffer2 != nullptr && s.spareAt != target) { s.buffer2->setNextReadPosition (target); s.spareAt = target; }
        }

        if (E <= from || S >= to)
        {
            // coming up soon in this pass: get the buffer filling from the clip's start so it doesn't begin with a gap
            if (! afterWrap && S >= to && S - from < soon && (! looping || S < le) && s.expected != startFrame)
                seek (s, startFrame);
            continue;
        }
        const int tr = juce::jlimit (0, (int) tracks.size() - 1, s.clip.track);
        if (s.clip.mute || tracks.empty() || tracks[(size_t) tr].mute) { s.expected = -1; continue; }

        const double a = juce::jmax (S, from), b = juce::jmin (E, to);
        const int count = juce::jmin ((int) std::round (b - a), work.getNumSamples());
        if (count <= 0) continue;
        const int oo = outOffset + (int) std::round (a - from);

        // pitch moved while this clip plays: carry on from the sample it's at (the new pitch is heard at once,
        // nothing is re-read); it lines up with the timeline again at the next jump or loop
        if (s.lastRatio > 0.0 && std::abs (ratio - s.lastRatio) > 1.0e-9 && s.expected >= 0)
            s.srcOffset = (double) (s.expected - startFrame) - (a - S) * ratio;
        s.lastRatio = ratio;

        // read in pieces so a looping clip wraps exactly at the end of the file
        int got = 0;
        while (got < count)
        {
            double within = (a - S + got) * ratio + s.srcOffset;
            int piece = count - got;
            if (s.clip.loop && loopLen > 64)
            {
                within = std::fmod (juce::jmax (0.0, within), loopLen);
                piece = juce::jlimit (1, count - got, (int) std::ceil ((loopLen - within) / ratio));
            }
            const auto want = startFrame + (juce::int64) std::floor (juce::jmax (0.0, within));
            if (std::llabs (want - s.expected) > 2)
            {
                if (s.buffer2 != nullptr && s.spareAt >= 0 && std::llabs (want - s.spareAt) <= 2)
                {
                    // the loop wrapped: the spare buffer has been reading from here, it becomes the main one
                    std::swap (s.buffer, s.buffer2);
                    std::swap (s.reader, s.reader2);
                    s.readPos = s.expected = s.tmpStart = s.spareAt;
                    s.have = 0;
                    s.spareAt = -1;
                }
                else s.expected = want;   // fill() moves the disk buffer
                s.interp[0].reset(); s.interp[1].reset(); s.sinc[0].reset(); s.sinc[1].reset();
            }
            const int need = juce::jmin (s.tmp.getNumSamples(), (int) std::ceil (piece * ratio) + 4);
            fill (s, need);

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
