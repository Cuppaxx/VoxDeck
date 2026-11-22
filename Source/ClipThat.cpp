#include "ClipThat.h"

ClipThat::ClipThat() = default;

ClipThat::~ClipThat()
{
    *alive = false;
    pool.removeAllJobs (true, 5000);
}

double ClipThat::estimateMb (int secs, double sr, bool withFriends)
{
    const double frames = (secs + 2.0) * sr;
    return frames * 2.0 * sizeof (float) * (withFriends ? 2.0 : 1.0) / (1024.0 * 1024.0);
}

void ClipThat::configure (double sr)
{
    rate = sr;
    if (! on.load()) { const juce::SpinLock::ScopedLockType sl (lock); rings.reset(); return; }
    auto r = std::make_shared<Rings>();
    r->len = (int) ((seconds.load() + 2.0) * sr);   // 2 s of slack so a grab never reads what the audio thread is overwriting
    r->hasFriends = friendsResolved.load() >= 0;
    r->you.setSize (2, r->len); r->you.clear();
    if (r->hasFriends) { r->friends.setSize (2, r->len); r->friends.clear(); }
    std::shared_ptr<Rings> old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        old = std::move (rings);
        rings = std::move (r);
    }
    // 'old' is freed here, on this thread, after the audio thread has moved on
}

double ClipThat::megabytes() const
{
    std::shared_ptr<Rings> r;
    { const juce::SpinLock::ScopedLockType sl (lock); r = rings; }
    if (r == nullptr) return 0.0;
    return (double) r->len * 2.0 * sizeof (float) * (r->hasFriends ? 2.0 : 1.0) / (1024.0 * 1024.0);
}

double ClipThat::bufferedSeconds() const
{
    std::shared_ptr<Rings> r;
    { const juce::SpinLock::ScopedLockType sl (lock); r = rings; }
    if (r == nullptr) return 0.0;
    return juce::jmin ((double) seconds.load(), (double) r->written.load() / juce::jmax (1.0, rate.load()));
}

bool ClipThat::resolveFriends (const juce::StringArray& appLabels, int firstAppStrip)
{
    int want = -1;
    const int mode = friendsStrip.load();
    if (mode >= 0) want = mode;
    else if (mode == -1)
        for (int i = 0; i < appLabels.size(); ++i)
            if (appLabels[i].containsIgnoreCase ("discord")) { want = firstAppStrip + i; break; }
    if (want == friendsResolved.load()) return false;
    friendsResolved = want;
    return true;
}

void ClipThat::push (const float* yl, const float* yr, const float* fl, const float* fr, int n)
{
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked() || rings == nullptr) return;   // being re-allocated: skip this block (rare, message thread only)
    auto& r = *rings;
    const juce::int64 w = r.written.load (std::memory_order_relaxed);
    int pos = (int) (w % r.len), left = n, done = 0;
    while (left > 0)
    {
        const int k = juce::jmin (left, r.len - pos);
        juce::FloatVectorOperations::copy (r.you.getWritePointer (0) + pos, yl + done, k);
        juce::FloatVectorOperations::copy (r.you.getWritePointer (1) + pos, yr + done, k);
        if (r.hasFriends)
        {
            if (fl != nullptr)
            {
                juce::FloatVectorOperations::copy (r.friends.getWritePointer (0) + pos, fl + done, k);
                juce::FloatVectorOperations::copy (r.friends.getWritePointer (1) + pos, fr + done, k);
            }
            else
            {
                juce::FloatVectorOperations::clear (r.friends.getWritePointer (0) + pos, k);
                juce::FloatVectorOperations::clear (r.friends.getWritePointer (1) + pos, k);
            }
        }
        pos = (pos + k) % r.len; done += k; left -= k;
    }
    r.written.store (w + n, std::memory_order_release);
}

bool ClipThat::grab (int wantSeconds, Clip& out) const
{
    std::shared_ptr<Rings> r;
    { const juce::SpinLock::ScopedLockType sl (lock); r = rings; }
    if (r == nullptr) return false;
    const double sr = rate.load();
    const juce::int64 w = r->written.load (std::memory_order_acquire);
    const juce::int64 maxFrames = juce::jmin<juce::int64> ((juce::int64) (juce::jmin (wantSeconds, seconds.load()) * sr), (juce::int64) r->len - (juce::int64) (sr * 1.5));
    const int n = (int) juce::jmin<juce::int64> (w, maxFrames);
    if (n <= 0) return false;
    out.rate = sr; out.seconds = n / sr; out.hasFriends = r->hasFriends;
    out.you.setSize (2, n); out.mix.setSize (2, n);
    if (r->hasFriends) out.friends.setSize (2, n); else out.friends.setSize (0, 0);
    juce::int64 start = w - n;
    int pos = (int) (start % r->len), left = n, done = 0;
    while (left > 0)
    {
        const int k = juce::jmin (left, r->len - pos);
        for (int c = 0; c < 2; ++c)
        {
            out.you.copyFrom (c, done, r->you, c, pos, k);
            out.mix.copyFrom (c, done, r->you, c, pos, k);
            if (r->hasFriends)
            {
                out.friends.copyFrom (c, done, r->friends, c, pos, k);
                out.mix.addFrom (c, done, r->friends, c, pos, k);
            }
        }
        pos = (pos + k) % r->len; done += k; left -= k;
    }
    return true;
}

juce::String ClipThat::clipName() { return "Clip " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"); }

static bool writeAudio (const juce::File& f, const juce::AudioBuffer<float>& b, double sr, int format)
{
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
    if (os == nullptr) return false;
    juce::WavAudioFormat wav;
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatWriter> w (format == 3 ? flac.createWriterFor (os.get(), sr, 2, 24, {}, 0)
                                                            : wav.createWriterFor (os.get(), sr, 2, format == 0 ? 16 : format == 2 ? 32 : 24, {}, 0));
    if (w == nullptr) { os.reset(); f.deleteFile(); return false; }
    os.release();
    const bool ok = w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    w.reset();
    return ok;
}

juce::File ClipThat::save (const Clip& c, const juce::File& folder, const juce::String& baseName) const
{
    if (c.mix.getNumSamples() <= 0) return {};
    folder.createDirectory();
    const auto base = juce::File::createLegalFileName (baseName.isNotEmpty() ? baseName : clipName());
    const juce::String ext = format == 3 ? ".flac" : ".wav";
    auto f = folder.getNonexistentChildFile (base, ext, false);
    if (! writeAudio (f, c.mix, c.rate, format)) return {};
    if (stems.load())
    {
        auto dir = folder.getChildFile (f.getFileNameWithoutExtension() + " stems");
        dir.createDirectory();
        writeAudio (dir.getChildFile ("you (B1)" + ext), c.you, c.rate, format);
        if (c.hasFriends) writeAudio (dir.getChildFile ("friends" + ext), c.friends, c.rate, format);
    }
    return f;
}

void ClipThat::saveAsync (const juce::File& folder, std::function<void (juce::File, double)> done)
{
    auto clip = std::make_shared<Clip>();
    if (! grab (seconds.load(), *clip)) { if (done) done ({}, 0.0); return; }   // nothing buffered yet
    auto token = alive;
    pool.addJob ([this, clip, folder, done = std::move (done), token]
    {
        const auto f = save (*clip, folder);
        const double secs = clip->seconds;
        juce::MessageManager::callAsync ([done, f, secs, token] { if (token->load() && done) done (f, secs); });
    });
}

std::unique_ptr<juce::XmlElement> ClipThat::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("Clip");
    x->setAttribute ("on", on.load());
    x->setAttribute ("seconds", seconds.load());
    x->setAttribute ("stems", stems.load());
    x->setAttribute ("friends", friendsStrip.load());
    x->setAttribute ("key", key.serialise());
    return x;
}

void ClipThat::fromXml (const juce::XmlElement* x)
{
    if (x == nullptr) return;
    on = x->getBoolAttribute ("on", true);
    const int s = x->getIntAttribute ("seconds", 60);
    seconds = (s <= 30) ? 30 : (s >= 120) ? 120 : 60;
    stems = x->getBoolAttribute ("stems", false);
    friendsStrip = x->getIntAttribute ("friends", -1);
    if (x->hasAttribute ("key")) key = Hotkey::parse (x->getStringAttribute ("key"));
}
