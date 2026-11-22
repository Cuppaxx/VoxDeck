#include "Normalize.h"

namespace Loudness
{
void KWeight::prepare (double fs)
{
    // BS.1770 stage 1: high shelf (+4 dB, ~1.68 kHz); stage 2: RLB high-pass (~38 Hz), for any sample rate
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (juce::MathConstants<double>::pi * f0 / fs);
        const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        c[0] = { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (juce::MathConstants<double>::pi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        c[1] = { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    reset();
}

void KWeight::reset() { for (int s = 0; s < 2; ++s) z1[s] = z2[s] = 0.0; }

Analyser::Analyser (double sampleRate) : sr (sampleRate)
{
    kl.prepare (sr); kr.prepare (sr);
    subLen = juce::jmax (16, (int) (sr * 0.1));
    for (auto& h : hist) h.assign (taps - 1, 0.0f);   // virtual samples before the start
    for (int p = 0; p < 3; ++p)
    {
        const double f = (p + 1) / 4.0;
        for (int k = -(taps - 1); k <= taps; ++k)
        {
            const double t = k - f;
            const double sinc = std::abs (t) < 1.0e-9 ? 1.0 : std::sin (juce::MathConstants<double>::pi * t) / (juce::MathConstants<double>::pi * t);
            const double win = 0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * t / taps));
            kernel[p][k + taps - 1] = (float) (sinc * win);
        }
    }
}

void Analyser::processPeaks (bool flush)
{
    if (flush) for (auto& h : hist) h.insert (h.end(), (size_t) taps, 0.0f);
    const size_t n = hist[0].size();
    size_t c = (size_t) (taps - 1);
    for (; c + (size_t) taps < n; ++c)
        for (auto& h : hist)
        {
            const float* x = h.data() + c - (taps - 1);
            const float a0 = std::abs (h[c]), a1 = std::abs (h[c + 1]);
            samplePeak = juce::jmax (samplePeak, a0);
            truePeak = juce::jmax (truePeak, a0);
            if (juce::jmax (a0, a1) < 0.25f * truePeak) continue;   // far below the peak so far: the samples between can't beat it (saves ~90 % of the work)
            for (int p = 0; p < 3; ++p)
            {
                float y = 0.0f;
                for (int k = 0; k < 2 * taps; ++k) y += x[k] * kernel[p][k];
                truePeak = juce::jmax (truePeak, std::abs (y));
            }
        }
    if (! flush && c > (size_t) (taps - 1))
        for (auto& h : hist) h.erase (h.begin(), h.begin() + (long) (c - (size_t) (taps - 1)));
}

void Analyser::feed (const float* l, const float* r, int n)
{
    for (int i = 0; i < n; ++i)
    {
        const float a = kl.process (l[i]), b = kr.process (r[i]);
        const double e = (double) a * a + (double) b * b;
        subSum += e; totalSum += e; ++totalFrames;
        if (++subFill >= subLen)
        {
            lastSubs[0] = lastSubs[1]; lastSubs[1] = lastSubs[2]; lastSubs[2] = lastSubs[3]; lastSubs[3] = subSum;
            subSum = 0.0; subFill = 0;
            if (++subsSeen >= 4) blocks.push_back ((lastSubs[0] + lastSubs[1] + lastSubs[2] + lastSubs[3]) / (4.0 * subLen));   // 400 ms, 75 % overlap
        }
    }
    hist[0].insert (hist[0].end(), l, l + n);
    hist[1].insert (hist[1].end(), r, r + n);
    processPeaks (false);
}

Result Analyser::finish()
{
    processPeaks (true);
    Result res;
    res.seconds = totalFrames / sr;
    if (totalFrames <= 0) return res;
    auto toLufs = [] (double ms) { return -0.691 + 10.0 * std::log10 (juce::jmax (1.0e-12, ms)); };
    double z = 0.0;
    if (blocks.empty()) z = totalSum / (double) totalFrames;   // shorter than 400 ms: the whole sound is the one block
    else
    {
        // absolute gate -70 LUFS, then relative gate 10 LU below the mean of what's left
        double sum = 0.0; int cnt = 0;
        for (double b : blocks) if (toLufs (b) > -70.0) { sum += b; ++cnt; }
        if (cnt == 0) z = 0.0;
        else
        {
            const double gate = toLufs (sum / cnt) - 10.0;
            double s2 = 0.0; int c2 = 0;
            for (double b : blocks) if (toLufs (b) > -70.0 && toLufs (b) > gate) { s2 += b; ++c2; }
            z = c2 > 0 ? s2 / c2 : sum / cnt;
        }
    }
    res.lufs = z > 0.0 ? (float) juce::jmax (-70.0, toLufs (z)) : -70.0f;
    res.truePeakDb = juce::Decibels::gainToDecibels (truePeak, -100.0f);
    res.ok = true;
    return res;
}

Result analyse (juce::AudioFormatReader& r, double maxSeconds, const std::atomic<bool>* cancel)
{
    if (r.sampleRate <= 0.0 || r.lengthInSamples <= 0 || r.numChannels == 0) return {};
    const juce::int64 len = juce::jmin (r.lengthInSamples, (juce::int64) (maxSeconds * r.sampleRate));
    Analyser a (r.sampleRate);
    juce::AudioBuffer<float> buf (2, 65536);
    for (juce::int64 pos = 0; pos < len;)
    {
        if (cancel != nullptr && cancel->load()) return {};
        const int n = (int) juce::jmin<juce::int64> (65536, len - pos);
        buf.clear();
        if (! r.read (&buf, 0, n, pos, true, true)) break;
        if (r.numChannels == 1) buf.copyFrom (1, 0, buf, 0, 0, n);   // a mono file plays on both sides
        a.feed (buf.getReadPointer (0), buf.getReadPointer (1), n);
        pos += n;
    }
    return a.finish();
}

Result analyse (const juce::File& f, juce::AudioFormatManager& fm, double maxSeconds, const std::atomic<bool>* cancel)
{
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return {};
    return analyse (*r, maxSeconds, cancel);
}
}   // namespace Loudness

//==============================================================================
PadNormalizer::PadNormalizer() : juce::Thread ("VoxDeck loudness")
{
    formats.registerBasicFormats();
    startThread (juce::Thread::Priority::low);
}

PadNormalizer::~PadNormalizer()
{
    signalThreadShouldExit();
    notify();
    stopThread (4000);
}

static bool entryValid (const PadNormalizer::Entry& e, const juce::File& f)
{
    return f.existsAsFile() && f.getSize() == e.size && f.getLastModificationTime().toMilliseconds() == e.mtime;
}

void PadNormalizer::enqueue (const juce::File& f)
{
    const auto k = keyFor (f);
    if (queued.count (k) != 0) return;
    queued.insert (k);
    queue.push_back (f);
}

void PadNormalizer::setWanted (const std::vector<juce::File>& files, bool analyse)
{
    bool any = false;
    {
        const juce::ScopedLock sl (lock);
        wanted.clear();
        for (auto& f : files)
        {
            const auto k = keyFor (f);
            wanted.insert (k);
            auto it = cache.find (k);
            if (analyse && (it == cache.end() || ! entryValid (it->second, f))) { if (f.existsAsFile()) { enqueue (f); any = true; } }
        }
    }
    if (any) notify();
}

bool PadNormalizer::lookup (const juce::File& f, Entry& out)
{
    {
        const juce::ScopedLock sl (lock);
        auto it = cache.find (keyFor (f));
        if (it != cache.end() && entryValid (it->second, f)) { out = it->second; return out.ok; }
        if (! f.existsAsFile()) return false;
        enqueue (f);
    }
    notify();
    return false;
}

bool PadNormalizer::peek (const juce::File& f, Entry& out) const
{
    const juce::ScopedLock sl (lock);
    auto it = cache.find (keyFor (f));
    if (it == cache.end() || ! entryValid (it->second, f)) return false;
    out = it->second;
    return out.ok;
}

void PadNormalizer::progress (int& done, int& total) const
{
    const juce::ScopedLock sl (lock);
    total = (int) wanted.size();
    done = 0;
    for (auto& k : wanted) if (cache.count (k) != 0) ++done;
}

bool PadNormalizer::busy() const
{
    const juce::ScopedLock sl (lock);
    return ! queue.empty() || working.load();
}

void PadNormalizer::clear()
{
    const juce::ScopedLock sl (lock);
    cache.clear(); wanted.clear(); queue.clear(); queued.clear();
}

void PadNormalizer::run()
{
    while (! threadShouldExit())
    {
        juce::File f;
        {
            const juce::ScopedLock sl (lock);
            if (! queue.empty())
            {
                f = queue.front();
                queue.erase (queue.begin());
                working = true;
            }
        }
        if (f == juce::File())
        {
            working = false;
            wait (1500);
            continue;
        }
        Entry e;
        e.size = f.getSize();
        e.mtime = f.getLastModificationTime().toMilliseconds();
        std::atomic<bool> stop { false };
        const auto r = Loudness::analyse (f, formats, 180.0, &stop);
        e.ok = r.ok; e.lufs = r.lufs; e.tp = r.truePeakDb;
        {
            const juce::ScopedLock sl (lock);
            cache[keyFor (f)] = e;
            queued.erase (keyFor (f));
        }
        ++decoded;
        ++generation;
        working = false;
    }
}

std::unique_ptr<juce::XmlElement> PadNormalizer::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("LoudnessCache");
    const juce::ScopedLock sl (lock);
    for (auto& [k, e] : cache)
    {
        if (! wanted.empty() && wanted.count (k) == 0) continue;
        auto* t = x->createNewChildElement ("T");
        t->setAttribute ("p", k);
        t->setAttribute ("s", juce::String (e.size));
        t->setAttribute ("m", juce::String (e.mtime));
        if (e.ok) { t->setAttribute ("l", (double) e.lufs); t->setAttribute ("t", (double) e.tp); }
        else t->setAttribute ("bad", true);
    }
    return x;
}

void PadNormalizer::fromXml (const juce::XmlElement* x)
{
    const juce::ScopedLock sl (lock);
    cache.clear();
    if (x == nullptr) return;
    for (auto* t : x->getChildWithTagNameIterator ("T"))
    {
        Entry e;
        e.size = t->getStringAttribute ("s").getLargeIntValue();
        e.mtime = t->getStringAttribute ("m").getLargeIntValue();
        e.ok = ! t->getBoolAttribute ("bad");
        e.lufs = (float) t->getDoubleAttribute ("l", -70.0);
        e.tp = (float) t->getDoubleAttribute ("t", -100.0);
        cache[t->getStringAttribute ("p")] = e;
    }
}
