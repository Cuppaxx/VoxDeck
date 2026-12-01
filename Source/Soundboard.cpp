#include "Soundboard.h"

Soundboard::Soundboard()
{
    formats.registerBasicFormats();
    readThread.startThread (juce::Thread::Priority::high);
    startTimerHz (20);
}

Soundboard::~Soundboard()
{
    stopTimer();
    {
        const juce::SpinLock::ScopedLockType sl (voiceLock);
        voices.clear();
    }
    readThread.stopThread (2000);
}

void Soundboard::prepare (double sr, int bs)
{
    sampleRate = sr; blockSize = bs;
    tmp.setSize (2, juce::jmax (bs, 64) * 4);
    const juce::SpinLock::ScopedLockType sl (voiceLock);
    for (auto& v : voices) v->transport.prepareToPlay (bs, sr);
}

void Soundboard::render (juce::AudioBuffer<float>& dryBus, juce::AudioBuffer<float>& fxBus, juce::AudioBuffer<float>& previewBus, int n)
{
    renders.fetch_add (1, std::memory_order_relaxed);
    const juce::SpinLock::ScopedTryLockType sl (voiceLock);
    if (! sl.isLocked() || n > tmp.getNumSamples()) return;

    for (auto& v : voices)
    {
        if (v->finished.load()) continue;
        juce::AudioSourceChannelInfo info (&tmp, 0, n);
        v->transport.getNextAudioBlock (info);

        // pad volume can change while it plays (mouse wheel), so ramp to the new value
        const float target = v->gain.load() * v->gainMul;
        if (v->smoothGain < 0.0f) v->smoothGain = target;
        for (int c = 0; c < 2; ++c) tmp.applyGainRamp (c, 0, n, v->smoothGain, target);
        v->smoothGain = target;
        const float g = 1.0f;
        if (v->stopRequested.load())
        {
            // short fade instead of a click
            const float start = v->fade;
            const float end = juce::jmax (0.0f, start - (float) n / (float) (sampleRate * 0.03));
            for (int c = 0; c < 2; ++c) tmp.applyGainRamp (c, 0, n, start, end);
            v->fade = end;
            if (end <= 0.0f) v->finished = true;
        }
        auto& dst = v->isPreview ? previewBus : (v->fx ? fxBus : dryBus);
        const float pan = v->pan.load();
        dst.addFrom (0, 0, tmp, 0, 0, n, g * juce::jmin (1.0f, 1.0f - pan));
        dst.addFrom (1, 0, tmp, 1, 0, n, g * juce::jmin (1.0f, 1.0f + pan));
        const float pk = juce::jmax (tmp.getMagnitude (0, 0, n), tmp.getMagnitude (1, 0, n));
        for (float cur = v->peak.load(); pk > cur && ! v->peak.compare_exchange_weak (cur, pk);) {}

        if (v->transport.hasStreamFinished()) v->finished = true;
    }
}

Pad* Soundboard::find (int uid)
{
    for (auto& p : pads) if (p.uid == uid) return &p;
    return nullptr;
}

Pad* Soundboard::findByKey (const juce::String& key)
{
    for (auto& p : pads) if (p.key == key) return &p;
    return nullptr;
}

Pad* Soundboard::findByFile (const juce::File& f)
{
    if (f == juce::File()) return nullptr;
    const auto want = f.getFullPathName().replaceCharacter ('/', '\\');
    for (auto& p : pads)
        if (p.file != juce::File() && p.file.getFullPathName().replaceCharacter ('/', '\\').equalsIgnoreCase (want)) return &p;
    return nullptr;
}

static juce::String newPadKey (const std::vector<Pad>& pads)
{
    for (;;)
    {
        const auto k = juce::String::toHexString ((int) (juce::Random::getSystemRandom().nextInt() & 0x7fffffff)).paddedLeft ('0', 8);
        bool taken = false;
        for (auto& p : pads) if (p.key == k) taken = true;
        if (! taken) return k;
    }
}

void Soundboard::addPad (Pad p)
{
    p.uid = nextUid++;
    if (p.key.isEmpty()) p.key = newPadKey (pads);
    pads.push_back (std::move (p));
    markNormalizeDirty();
    if (onChange) onChange();
}

void Soundboard::removePad (int uid)
{
    release (uid);
    for (auto& v : voices) if (v->uid == uid) v->stopRequested = true;   // flags only (message thread)
    pads.erase (std::remove_if (pads.begin(), pads.end(), [uid] (const Pad& p) { return p.uid == uid; }), pads.end());
    if (onChange) onChange();
}

bool Soundboard::isPlaying (int uid) const
{
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    for (auto& v : voices) if (v->uid == uid && ! v->finished.load() && ! v->stopRequested.load()) return true;
    return false;
}

double Soundboard::getProgress (int uid) const
{
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    for (auto& v : voices)
        if (v->uid == uid && ! v->finished.load() && ! v->stopRequested.load())
        {
            auto len = v->transport.getLengthInSeconds();
            return len > 0 ? juce::jlimit (0.0, 1.0, v->transport.getCurrentPosition() / len) : 0.0;
        }
    return -1.0;
}

void Soundboard::getPlaying (std::map<int, double>& out) const
{
    out.clear();
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    for (auto& v : voices)
        if (! v->finished.load() && ! v->stopRequested.load())
        {
            auto len = v->transport.getLengthInSeconds();
            out[v->uid] = len > 0 ? juce::jlimit (0.0, 1.0, v->transport.getCurrentPosition() / len) : 0.0;
        }
}

void Soundboard::getLevels (std::map<int, float>& out) const
{
    out.clear();
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    for (auto& v : voices)
        if (! v->finished.load() && ! v->isPreview)
        {
            auto& slot = out[v->uid];
            slot = juce::jmax (slot, v->peak.exchange (0.0f));
        }
}

int Soundboard::numPlaying() const
{
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    int n = 0;
    for (auto& v : voices) if (! v->finished.load() && ! v->stopRequested.load()) ++n;
    return n;
}

void Soundboard::trigger (int uid, float gainMul)
{
    auto* p = find (uid);
    if (p == nullptr || p->muted) return;

    const bool playing = isPlaying (uid);
    if (playing && p->mode == Pad::Toggle) { release (uid); return; }
    if (playing && (p->mode == Pad::Restart || p->mode == Pad::Hold))
    {
        const juce::SpinLock::ScopedLockType sl (voiceLock);
        for (auto& v : voices) if (v->uid == uid) v->stopRequested = true;
    }

    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (p->file));
    if (r == nullptr)
    {
        lastError = "Can't play " + p->file.getFullPathName();
        if (onChange) onChange();
        return;
    }
    const double srcRate = r->sampleRate;
    auto v = std::make_shared<Voice>();
    v->uid = uid;
    v->gain = effectiveGain (*p);
    v->pan = p->pan;
    v->gainMul = gainMul;
    v->fx = ! p->bypassFx;
    v->reader = std::make_unique<juce::AudioFormatReaderSource> (r.release(), true);
    v->reader->setLooping (p->loop);
    v->transport.setSource (v->reader.get(), 32768, &readThread, srcRate, 2);
    v->transport.prepareToPlay (blockSize, sampleRate);
    v->transport.start();

    const juce::SpinLock::ScopedLockType sl (voiceLock);
    voices.push_back (std::move (v));
}

void Soundboard::setLiveGain (int uid)
{
    auto* p = find (uid);
    if (p == nullptr) return;
    const juce::SpinLock::ScopedLockType sl (voiceLock);
    for (auto& v : voices) if (v->uid == uid) { v->gain = effectiveGain (*p); v->pan = p->pan; }
}

void Soundboard::preview (const juce::File& f, double startSec, double endSec)
{
    stopPreview();
    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
    if (r == nullptr) return;
    const double srcRate = r->sampleRate;
    if (startSec > 0.0 || endSec > startSec)
    {
        const auto from = juce::jlimit ((juce::int64) 0, r->lengthInSamples, (juce::int64) (startSec * srcRate));
        const auto to = endSec > startSec ? juce::jlimit (from, r->lengthInSamples, (juce::int64) (endSec * srcRate)) : r->lengthInSamples;
        if (to <= from) return;
        auto* whole = r.release();
        r = std::make_unique<juce::AudioSubsectionReader> (whole, from, to - from, true);
    }
    auto v = std::make_shared<Voice>();
    v->uid = -1;
    v->isPreview = true;
    previewFile = f;
    v->reader = std::make_unique<juce::AudioFormatReaderSource> (r.release(), true);
    v->transport.setSource (v->reader.get(), 32768, &readThread, srcRate, 2);
    v->transport.prepareToPlay (blockSize, sampleRate);
    v->transport.start();
    const juce::SpinLock::ScopedLockType sl (voiceLock);
    voices.push_back (std::move (v));
}

void Soundboard::previewSound (juce::AudioBuffer<float> sound, double rate)
{
    auto v = std::make_shared<Voice>();
    v->uid = -2;
    v->isPreview = true;
    v->mem = std::make_unique<juce::MemoryAudioSource> (sound, true, false);
    v->transport.setSource (v->mem.get(), 0, nullptr, rate, 2);
    v->transport.prepareToPlay (blockSize, sampleRate);
    v->transport.start();
    const juce::SpinLock::ScopedLockType sl (voiceLock);
    voices.push_back (std::move (v));
}

juce::File Soundboard::previewing() const
{
    for (auto& v : voices) if (v->isPreview && v->uid == -1 && ! v->finished.load() && ! v->stopRequested.load()) return previewFile;
    return {};
}

void Soundboard::togglePreview (const juce::File& f)
{
    if (f != juce::File() && previewing() == f) stopPreview();
    else preview (f);
}

double Soundboard::previewPosition() const
{
    for (auto& v : voices) if (v->isPreview && v->uid == -1 && ! v->finished.load() && ! v->stopRequested.load()) return v->transport.getCurrentPosition();
    return -1.0;
}

float Soundboard::previewLevel() const
{
    float p = 0.0f;
    for (auto& v : voices) if (v->isPreview && ! v->finished.load()) p = juce::jmax (p, v->peak.exchange (0.0f));
    return p;
}

void Soundboard::stopPreview()
{
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    for (auto& v : voices) if (v->isPreview) v->stopRequested = true;
}

void Soundboard::release (int uid)
{
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    for (auto& v : voices) if (v->uid == uid) v->stopRequested = true;
}

void Soundboard::stopAll()
{
    // message thread only, like every change to the voice list, so no lock: the audio thread never waits on the UI
    for (auto& v : voices) v->stopRequested = true;
}

float Soundboard::normGainDb (const Pad& p)
{
    if (! normOn.load() || p.excludeNorm || ! p.file.existsAsFile()) return 0.0f;
    PadNormalizer::Entry e;
    if (! normalizer.lookup (p.file, e) || e.lufs < -60.0f) return 0.0f;
    return Loudness::gainDb (e.lufs, e.tp, normTargetLufs.load(), normCeilingDb);
}

void Soundboard::refreshNormalize()
{
    std::vector<juce::File> files;
    files.reserve (pads.size());
    for (auto& p : pads) if (! p.excludeNorm) files.push_back (p.file);
    normalizer.setWanted (files, normOn.load());
    for (auto& v : voices)   // pads that are playing right now follow the new target / switch
        if (auto* p = find (v->uid)) v->gain = effectiveGain (*p);
}

void Soundboard::timerCallback()
{
    const auto r = renders.load();
    stalledTicks = r == lastRenders ? juce::jmin (stalledTicks + 1, 1000) : 0;
    lastRenders = r;
    if (normDirty) { normDirty = false; refreshNormalize(); }
    if (const int g = normalizer.generation.load(); g != normSeenGeneration)
    {
        normSeenGeneration = g;
        if (normOn.load()) for (auto& v : voices) if (auto* p = find (v->uid)) v->gain = effectiveGain (*p);
        if (onNormalizeChanged) onNormalizeChanged();
    }
    std::vector<std::shared_ptr<Voice>> dead;
    {
        const juce::SpinLock::ScopedLockType sl (voiceLock);
        // too many at once (Overlap mode hammered): the oldest go first
        for (size_t i = 0; voices.size() > kMaxVoices && i < voices.size() - kMaxVoices; ++i) voices[i]->stopRequested = true;
        for (auto it = voices.begin(); it != voices.end();)
        {
            // no audio running: a stop can't fade out in render(), so finish it here
            if (audioStalled() && ((*it)->stopRequested.load() || juce::Time::getMillisecondCounter() - (*it)->startedMs > 2000)) (*it)->finished = true;
            if ((*it)->finished.load()) { dead.push_back (*it); it = voices.erase (it); }
            else ++it;
        }
    }
    for (auto& v : dead) v->transport.setSource (nullptr);
    dead.clear();
}

std::unique_ptr<juce::XmlElement> Soundboard::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("Soundboard");
    for (auto& p : pads)
    {
        auto* e = x->createNewChildElement ("Pad");
        e->setAttribute ("name", p.name);
        if (p.key.isNotEmpty()) e->setAttribute ("key", p.key);
        e->setAttribute ("file", p.file.getFullPathName());
        e->setAttribute ("gain", (double) p.gain);
        if (std::abs (p.pan) > 0.001f) e->setAttribute ("pan", (double) p.pan);
        if (p.muted) e->setAttribute ("muted", true);
        e->setAttribute ("mode", p.mode);
        e->setAttribute ("fx", ! p.bypassFx);   // older builds read this; true = through the insert
        if (p.bypassFx) e->setAttribute ("bypassFx", true);
        e->setAttribute ("loop", p.loop);
        if (p.excludeNorm) e->setAttribute ("noNorm", true);
        e->setAttribute ("hotkey", p.hotkey.serialise());
        e->setAttribute ("colour", p.colour.toString());
        e->setAttribute ("group", p.group);
    }
    if (normOn.load()) x->setAttribute ("normalize", true);
    x->setAttribute ("normTarget", (double) normTargetLufs.load());
    x->addChildElement (normalizer.toXml().release());   // analysis cache: path + size + mtime -> LUFS / true peak
    return x;
}

void Soundboard::fromXml (const juce::XmlElement& x)
{
    stopAll();
    pads.clear();
    normOn = x.getBoolAttribute ("normalize", false);
    normTargetLufs = (float) juce::jlimit (-40.0, -6.0, x.getDoubleAttribute ("normTarget", -18.0));
    normalizer.fromXml (x.getChildByName ("LoudnessCache"));
    for (auto* e : x.getChildWithTagNameIterator ("Pad"))
    {
        Pad p;
        p.name = e->getStringAttribute ("name");
        p.file = juce::File (e->getStringAttribute ("file"));
        p.gain = (float) e->getDoubleAttribute ("gain", 1.0);
        p.pan = (float) e->getDoubleAttribute ("pan", 0.0);
        p.muted = e->getBoolAttribute ("muted", false);
        p.mode = e->getIntAttribute ("mode", Pad::Toggle);
        // older sessions' per-pad "fx" flag no longer decides anything: the whole strip goes through Sounds FX
        p.bypassFx = e->getBoolAttribute ("bypassFx", false);
        p.loop = e->getBoolAttribute ("loop");
        p.excludeNorm = e->getBoolAttribute ("noNorm", false);
        p.hotkey = Hotkey::parse (e->getStringAttribute ("hotkey"));
        p.colour = juce::Colour::fromString (e->getStringAttribute ("colour", "ff3a4252"));
        p.group = e->getStringAttribute ("group");
        p.uid = nextUid++;
        p.key = e->getStringAttribute ("key");
        if (p.key.isEmpty()) p.key = newPadKey (pads);   // sessions from before the control API: a key from now on
        pads.push_back (p);
    }
    refreshNormalize();
    if (onChange) onChange();
}
