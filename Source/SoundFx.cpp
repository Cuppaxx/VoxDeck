#include "SoundFx.h"

//==============================================================================
void MicPrep::prepare (double sampleRate)
{
    sr = sampleRate;
    for (auto& f : hp) { f.setCoefficients (juce::IIRCoefficients::makeHighPass (sr, 80.0, 0.7071)); f.reset(); }
    for (int c = 0; c < 2; ++c) dcX[c] = dcY[c] = 0.0f;
    env = 0.0f; gateGain = 1.0f; holdLeft = 0;
}

void MicPrep::process (juce::AudioBuffer<float>& b, int n)
{
    if (! active()) return;
    const int nch = juce::jmin (2, b.getNumChannels());
    if (rumble.load()) for (int c = 0; c < nch; ++c) hp[c].processSamples (b.getWritePointer (c), n);
    if (dcBlock.load())
    {
        const float R = 1.0f - (float) (juce::MathConstants<double>::twoPi * 8.0 / sr);   // ~8 Hz corner
        for (int c = 0; c < nch; ++c)
        {
            auto* d = b.getWritePointer (c);
            for (int i = 0; i < n; ++i) { const float y = d[i] - dcX[c] + R * dcY[c]; dcX[c] = d[i]; dcY[c] = y; d[i] = y; }
        }
    }
    if (invert.load()) for (int c = 0; c < nch; ++c) juce::FloatVectorOperations::negate (b.getWritePointer (c), b.getReadPointer (c), n);
    if (gate.load())
    {
        const float thr = juce::Decibels::decibelsToGain (gateDb.load());
        const float envRel = std::exp (-1.0f / (float) (sr * 0.05));
        const float open = 1.0f - std::exp (-1.0f / (float) (sr * 0.001)), close = 1.0f - std::exp (-1.0f / (float) (sr * 0.12));
        const int hold = (int) (sr * 0.06);
        const float floor = juce::Decibels::decibelsToGain (-70.0f);
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            for (int c = 0; c < nch; ++c) x = juce::jmax (x, std::abs (b.getSample (c, i)));
            env = x > env ? x : env * envRel + x * (1.0f - envRel);
            if (env > thr) holdLeft = hold;
            const float target = holdLeft-- > 0 ? 1.0f : floor;
            gateGain += (target - gateGain) * (target > gateGain ? open : close);
            for (int c = 0; c < nch; ++c) b.setSample (c, i, b.getSample (c, i) * gateGain);
        }
    }
}

std::unique_ptr<juce::XmlElement> MicPrep::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("MicPrep");
    x->setAttribute ("rumble", rumble.load());
    x->setAttribute ("dc", dcBlock.load());
    x->setAttribute ("invert", invert.load());
    x->setAttribute ("gate", gate.load());
    x->setAttribute ("gateDb", (double) gateDb.load());
    return x;
}

void MicPrep::fromXml (const juce::XmlElement* x)
{
    if (x == nullptr) return;
    rumble = x->getBoolAttribute ("rumble");
    dcBlock = x->getBoolAttribute ("dc");
    invert = x->getBoolAttribute ("invert");
    gate = x->getBoolAttribute ("gate");
    gateDb = (float) juce::jlimit (-90.0, -10.0, x->getDoubleAttribute ("gateDb", -50.0));
}

//==============================================================================
bool BusSound::active() const
{
    return std::abs (lowDb.load()) > 0.05f || std::abs (midDb.load()) > 0.05f || std::abs (highDb.load()) > 0.05f
        || std::abs (balance.load()) > 0.005f || mono.load() || crossfeed.load() > 0 || limiter.load();
}

void BusSound::prepare (double sampleRate)
{
    sr = sampleRate;
    curLo = curMid = curHigh = 999.0f;
    for (int c = 0; c < 2; ++c)
    {
        lo[c].reset(); md[c].reset(); hi[c].reset();
        xlp[c].setCoefficients (juce::IIRCoefficients::makeLowPass (sr, 700.0, 0.6));
        xlp[c].reset();
        std::fill (std::begin (xdelay[c]), std::end (xdelay[c]), 0.0f);
        std::fill (std::begin (dl[c]), std::end (dl[c]), 0.0f);
    }
    std::fill (std::begin (need), std::end (need), 1.0f);
    xd = juce::jlimit (1, 63, (int) std::round (sr * 0.0003));
    lookahead = juce::jlimit (16, maxLook - 1, (int) std::round (sr * 0.0015));   // 1.5 ms
    xpos = lpos = 0;
    gain = 1.0f;
}

void BusSound::updateTone()
{
    const float l = lowDb.load(), m = midDb.load(), h = highDb.load();
    if (l == curLo && m == curMid && h == curHigh) return;
    curLo = l; curMid = m; curHigh = h;
    for (int c = 0; c < 2; ++c)
    {
        lo[c].setCoefficients (juce::IIRCoefficients::makeLowShelf (sr, 100.0, 0.7071, juce::Decibels::decibelsToGain (l)));
        md[c].setCoefficients (juce::IIRCoefficients::makePeakFilter (sr, 1000.0, 0.7, juce::Decibels::decibelsToGain (m)));
        hi[c].setCoefficients (juce::IIRCoefficients::makeHighShelf (sr, 8000.0, 0.7071, juce::Decibels::decibelsToGain (h)));
    }
    toneOn = std::abs (l) > 0.05f || std::abs (m) > 0.05f || std::abs (h) > 0.05f;
}

void BusSound::process (juce::AudioBuffer<float>& b, int n)
{
    if (! active()) { gain = 1.0f; return; }
    float* L = b.getWritePointer (0);
    float* R = b.getWritePointer (1);

    updateTone();
    if (toneOn)
        for (int c = 0; c < 2; ++c)
        {
            lo[c].processSamples (b.getWritePointer (c), n);
            md[c].processSamples (b.getWritePointer (c), n);
            hi[c].processSamples (b.getWritePointer (c), n);
        }

    if (mono.load())
        for (int i = 0; i < n; ++i) { const float m = 0.5f * (L[i] + R[i]); L[i] = R[i] = m; }

    if (const int xf = crossfeed.load(); xf > 0 && ! mono.load())
    {
        const float k = xf == 1 ? 0.25f : 0.45f;         // about -12 / -7 dB of the far ear
        const float norm = 1.0f / (1.0f + k * 0.6f);
        for (int i = 0; i < n; ++i)
        {
            const float fl = xlp[0].processSingleSampleRaw (L[i]);
            const float fr = xlp[1].processSingleSampleRaw (R[i]);
            xdelay[0][xpos] = fl; xdelay[1][xpos] = fr;
            const int rp = (xpos - xd + 64) & 63;
            const float l = L[i] + k * xdelay[1][rp], r = R[i] + k * xdelay[0][rp];
            L[i] = l * norm; R[i] = r * norm;
            xpos = (xpos + 1) & 63;
        }
    }

    if (const float bal = balance.load(); std::abs (bal) > 0.005f)
    {
        juce::FloatVectorOperations::multiply (L, juce::jmin (1.0f, 1.0f - bal), n);
        juce::FloatVectorOperations::multiply (R, juce::jmin (1.0f, 1.0f + bal), n);
    }

    if (limiter.load())
    {
        // lookahead peak limiter: the gain starts dropping 1.5 ms before a peak arrives, then a hard ceiling as a backstop
        const float ceil = juce::Decibels::decibelsToGain (ceilingDb.load());
        const float att = 1.0f - std::exp (-4.0f / (float) lookahead);
        const float rel = 1.0f - std::exp (-1.0f / (float) (sr * 0.08));
        for (int i = 0; i < n; ++i)
        {
            const float pk = juce::jmax (std::abs (L[i]), std::abs (R[i]));
            need[lpos] = pk > ceil ? ceil / pk : 1.0f;
            dl[0][lpos] = L[i]; dl[1][lpos] = R[i];
            float want = 1.0f;
            for (int j = 0; j <= lookahead; ++j) want = juce::jmin (want, need[(lpos - j + maxLook) % maxLook]);
            gain += (want - gain) * (want < gain ? att : rel);
            const int rp = (lpos - lookahead + maxLook) % maxLook;
            L[i] = juce::jlimit (-ceil, ceil, dl[0][rp] * gain);
            R[i] = juce::jlimit (-ceil, ceil, dl[1][rp] * gain);
            lpos = (lpos + 1) % maxLook;
        }
    }
}

std::unique_ptr<juce::XmlElement> BusSound::toXml (int busIndex) const
{
    auto x = std::make_unique<juce::XmlElement> ("BusSound");
    x->setAttribute ("bus", busIndex);
    x->setAttribute ("low", (double) lowDb.load());
    x->setAttribute ("mid", (double) midDb.load());
    x->setAttribute ("high", (double) highDb.load());
    x->setAttribute ("balance", (double) balance.load());
    x->setAttribute ("mono", mono.load());
    x->setAttribute ("crossfeed", crossfeed.load());
    x->setAttribute ("limiter", limiter.load());
    x->setAttribute ("ceiling", (double) ceilingDb.load());
    return x;
}

void BusSound::fromXml (const juce::XmlElement* x)
{
    if (x == nullptr) return;
    lowDb = (float) juce::jlimit (-12.0, 12.0, x->getDoubleAttribute ("low"));
    midDb = (float) juce::jlimit (-12.0, 12.0, x->getDoubleAttribute ("mid"));
    highDb = (float) juce::jlimit (-12.0, 12.0, x->getDoubleAttribute ("high"));
    balance = (float) juce::jlimit (-1.0, 1.0, x->getDoubleAttribute ("balance"));
    mono = x->getBoolAttribute ("mono");
    crossfeed = juce::jlimit (0, 2, x->getIntAttribute ("crossfeed"));
    limiter = x->getBoolAttribute ("limiter");
    ceilingDb = (float) juce::jlimit (-12.0, 0.0, x->getDoubleAttribute ("ceiling", -1.0));
}

//==============================================================================
EarMix::Matrix EarMix::target (int m, float bal)
{
    bal = juce::jlimit (-1.0f, 1.0f, bal);
    if (std::abs (bal) <= 0.005f) bal = 0.0f;
    // fold: 0 = the stereo as it is, 1 = both channels summed ((L + R) / 2). gL / gR: how much reaches each ear.
    float fold = 1.0f, gL = 1.0f, gR = 1.0f;
    switch (m)
    {
        case LeftOnly:  gR = 0.0f; break;   // the whole mono mix in the left ear, the right one silent
        case RightOnly: gL = 0.0f; break;
        case Mono:      gL = juce::jmin (1.0f, 1.0f - bal); gR = juce::jmin (1.0f, 1.0f + bal); break;
        default:        // Stereo: the balance also folds the stereo in as it leans, so nothing gets lost in the quiet ear
            fold = std::abs (bal);
            gL = juce::jmin (1.0f, 1.0f - bal); gR = juce::jmin (1.0f, 1.0f + bal);
            break;
    }
    const float w = 1.0f - fold;   // stereo width that is left
    Matrix x;
    x.ll = gL * 0.5f * (1.0f + w); x.lr = gL * 0.5f * (1.0f - w);
    x.rl = gR * 0.5f * (1.0f - w); x.rr = gR * 0.5f * (1.0f + w);
    return x;   // Stereo at centre: w = 1, gains 1 -> exactly { 1, 0, 0, 1 }
}

void EarMix::apply (float* L, float* R, int n, Matrix& cur, const Matrix& to, float k)
{
    int i = 0;
    for (; i < n && ! (cur == to); ++i)   // gliding: one small step per sample
    {
        cur.ll += (to.ll - cur.ll) * k; cur.lr += (to.lr - cur.lr) * k;
        cur.rl += (to.rl - cur.rl) * k; cur.rr += (to.rr - cur.rr) * k;
        if (std::abs (to.ll - cur.ll) < 1.0e-4f && std::abs (to.lr - cur.lr) < 1.0e-4f
            && std::abs (to.rl - cur.rl) < 1.0e-4f && std::abs (to.rr - cur.rr) < 1.0e-4f)
            cur = to;
        const float l = L[i], r = R[i];
        L[i] = cur.ll * l + cur.lr * r;
        R[i] = cur.rl * l + cur.rr * r;
    }
    if (cur.isIdentity()) return;
    for (; i < n; ++i)
    {
        const float l = L[i], r = R[i];
        L[i] = cur.ll * l + cur.lr * r;
        R[i] = cur.rl * l + cur.rr * r;
    }
}

void EarMix::process (int which, float* L, float* R, int n, double sampleRate)
{
    auto& c = cur[juce::jlimit (0, 1, which)];
    const Matrix t = target (mode.load(), balance.load());
    if (c.isIdentity() && t.isIdentity()) return;   // off: the bus passes untouched (bit-identical)
    const float k = 1.0f - std::exp (-1.0f / (float) (juce::jmax (8000.0, sampleRate) * 0.015));   // ~15 ms glide, no clicks
    apply (L, R, n, c, t, k);
}

std::unique_ptr<juce::XmlElement> EarMix::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("Accessibility");
    x->setAttribute ("hearIn", mode.load());
    x->setAttribute ("balance", (double) balance.load());
    return x;
}

void EarMix::fromXml (const juce::XmlElement* x)
{
    if (x == nullptr) return;
    mode = juce::jlimit ((int) Stereo, (int) RightOnly, x->getIntAttribute ("hearIn", Stereo));
    balance = (float) juce::jlimit (-1.0, 1.0, x->getDoubleAttribute ("balance", 0.0));
}
