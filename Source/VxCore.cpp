#include "VxCore.h"

using namespace juce;

namespace vx
{
const std::vector<Info>& catalogue()
{
    static const std::vector<Info> list {
        { "eq",       "VX EQ",       "8-band parametric EQ with a live spectrum: drag the dots, wheel for Q, double-click to add", "EQ" },
        { "comp",     "VX Comp",     "Compressor with a knee, sidechain filter and a level / gain-reduction history",               "Dynamics" },
        { "gate",     "VX Gate",     "Noise gate / expander with hold, hysteresis and a sidechain filter",                          "Dynamics" },
        { "denoise",  "VX Denoise",  "Real-time noise suppression (RNNoise): fans, keyboards, room hum (30 ms latency)",            "Dynamics" },
        { "deess",    "VX De-Ess",   "De-esser (split-band or wideband) with a listen key",                                         "Dynamics" },
        { "limit",    "VX Limit",    "Peak limiter with a ceiling, optional lookahead and true-peak detection",                    "Dynamics" },
        { "verb",     "VX Verb",     "Algorithmic room / hall / plate reverb",                                                      "Reverb" },
        { "echo",     "VX Echo",     "Tempo-syncable stereo / ping-pong delay with filters and ducking",                            "Delay" },
        { "saturate", "VX Saturate", "Tape, tube, wavefold and bitcrush saturation with optional oversampling",                    "Saturation" },
        { "voice",    "VX Voice",    "Live voice changer: pitch and formant shift, independent of each other",                     "Pitch" },
        { "tune",     "VX Tune",     "Real-time pitch correction to a key and scale",                                               "Pitch" },
        { "vocode",   "VX Vocode",   "Vocoder: talk through a song, another strip (Spotify...) or a synth chord. Zero latency",    "Pitch" },
    };
    return list;
}

std::unique_ptr<AudioProcessor> create (const String& id)
{
    if (id == "eq") return makeEq();
    if (id == "comp") return makeComp();
    if (id == "gate") return makeGate();
    if (id == "denoise") return makeDenoise();
    if (id == "deess") return makeDeEss();
    if (id == "limit") return makeLimit();
    if (id == "verb") return makeVerb();
    if (id == "echo") return makeEcho();
    if (id == "saturate") return makeSaturate();
    if (id == "voice") return makeVoice();
    if (id == "tune") return makeTune();
    if (id == "vocode") return makeVocode();
    return nullptr;
}

//==============================================================================
namespace P
{
    String hz (float v)
    {
        if (v >= 10000.0f) return String (v / 1000.0f, 1) + " kHz";
        if (v >= 1000.0f) return String (v / 1000.0f, 2) + " kHz";
        if (v >= 100.0f) return String (roundToInt (v)) + " Hz";
        return String (v, 1) + " Hz";
    }
    String db (float v, int decimals)
    {
        if (v <= -99.0f) return "-inf dB";
        return (v > 0.04f ? "+" : "") + String (v, decimals) + " dB";
    }
    String ms (float v)
    {
        if (v >= 1000.0f) return String (v / 1000.0f, 2) + " s";
        if (v >= 100.0f) return String (roundToInt (v)) + " ms";
        if (v >= 10.0f) return String (v, 1) + " ms";
        return String (v, 2) + " ms";
    }

    static NormalisableRange<float> logRange (float lo, float hi)
    {
        return { lo, hi,
                 [] (float s, float e, float t) { return s * std::pow (e / s, t); },
                 [] (float s, float e, float v) { return std::log (jlimit (s, e, v) / s) / std::log (e / s); },
                 [] (float s, float e, float v) { return jlimit (s, e, v); } };
    }
    static NormalisableRange<float> skewed (float lo, float hi, float centre)
    {
        NormalisableRange<float> r (lo, hi);
        if (centre > lo && centre < hi) r.setSkewForCentre (centre);
        return r;
    }
    static void addFloat (Layout& l, const String& id, const String& name, NormalisableRange<float> r, float def,
                          std::function<String (float)> text, const String& label = {})
    {
        auto attr = AudioParameterFloatAttributes()
                        .withStringFromValueFunction ([text] (float v, int) { return text (v); })
                        .withLabel (label);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def, attr));
    }

    void freq (Layout& l, const String& id, const String& name, float def, float lo, float hi)
    {
        addFloat (l, id, name, logRange (lo, hi), def, [] (float v) { return hz (v); }, "Hz");
    }
    void decibels (Layout& l, const String& id, const String& name, float lo, float hi, float def, float centre)
    {
        addFloat (l, id, name, skewed (lo, hi, centre), def, [] (float v) { return db (v); }, "dB");
    }
    void millis (Layout& l, const String& id, const String& name, float lo, float hi, float def, float centre)
    {
        addFloat (l, id, name, skewed (lo, hi, centre), def, [] (float v) { return ms (v); }, "ms");
    }
    void percent (Layout& l, const String& id, const String& name, float def, float lo, float hi)
    {
        addFloat (l, id, name, NormalisableRange<float> (lo, hi), def, [] (float v) { return String (roundToInt (v)) + " %"; }, "%");
    }
    void number (Layout& l, const String& id, const String& name, float lo, float hi, float def, float centre,
                 std::function<String (float)> text, const String& label)
    {
        addFloat (l, id, name, skewed (lo, hi, centre), def, std::move (text), label);
    }
    void choice (Layout& l, const String& id, const String& name, const StringArray& items, int def)
    {
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def));
    }
    void toggle (Layout& l, const String& id, const String& name, bool def)
    {
        l.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def));
    }
}

//==============================================================================
Svf Svf::make (FType t, double sr, double freq, double q, double gainDb)
{
    Svf c;
    c.active = true;
    freq = jlimit (5.0, sr * 0.48, freq);
    q = jlimit (0.025, 40.0, q);
    const double A = std::pow (10.0, gainDb / 40.0);
    double g = std::tan (MathConstants<double>::pi * freq / sr), k = 1.0 / q;
    double m0 = 1, m1 = 0, m2 = 0;
    switch (t)
    {
        case FType::Bell:      k = 1.0 / (q * A); m1 = k * (A * A - 1.0); break;
        case FType::LowShelf:  g /= std::sqrt (A); m1 = k * (A - 1.0); m2 = A * A - 1.0; break;
        case FType::HighShelf: g *= std::sqrt (A); m0 = A * A; m1 = k * (1.0 - A) * A; m2 = 1.0 - A * A; break;
        case FType::LowCut:    m0 = 1; m1 = -k; m2 = -1; break;
        case FType::HighCut:   m0 = 0; m1 = 0; m2 = 1; break;
        case FType::Notch:     m0 = 1; m1 = -k; m2 = 0; break;
        case FType::BandPass:  m0 = 0; m1 = k; m2 = 0; break;
        case FType::Tilt:      break;   // built from two shelves by the EQ
    }
    c.g = (float) g; c.k = (float) k;
    const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
    c.a1 = (float) a1; c.a2 = (float) a2; c.a3 = (float) a3;
    c.m0 = (float) m0; c.m1 = (float) m1; c.m2 = (float) m2;
    return c;
}

Svf Svf::onePoleLowCut (double sr, double freq)
{
    Svf c = onePoleHighCut (sr, freq);
    c.onePoleHigh = true;
    return c;
}

Svf Svf::onePoleHighCut (double sr, double freq)
{
    Svf c;
    c.active = true;
    c.onePole = true;
    freq = jlimit (5.0, sr * 0.48, freq);
    const double g = std::tan (MathConstants<double>::pi * freq / sr);
    c.g = (float) g;
    c.G = (float) (g / (1.0 + g));
    return c;
}

std::complex<double> Svf::response (double f, double sr) const
{
    if (! active) return 1.0;
    const std::complex<double> S (0.0, std::tan (MathConstants<double>::pi * jlimit (1.0, sr * 0.4999, f) / sr) / (double) g);
    if (onePole) return onePoleHigh ? S / (1.0 + S) : 1.0 / (1.0 + S);
    return (double) m0 + ((double) m1 * S + (double) m2) / (S * S + (double) k * S + 1.0);
}

int makeCut (Svf* out, bool highCut, double sr, double freq, double q, int slopeDb)
{
    const int N = jlimit (1, 8, slopeDb / 6);
    int n = 0;
    if (N & 1) out[n++] = highCut ? Svf::onePoleHighCut (sr, freq) : Svf::onePoleLowCut (sr, freq);
    const int pairs = N / 2;
    const double res = q * MathConstants<double>::sqrt2;   // the user's Q scales the sharpest section (0.707 = flat Butterworth)
    for (int i = 1; i <= pairs; ++i)
    {
        const double qk = (N & 1) ? 1.0 / (2.0 * std::cos (i * MathConstants<double>::pi / N))
                                  : 1.0 / (2.0 * std::cos ((2 * i - 1) * MathConstants<double>::pi / (2.0 * N)));
        const bool sharpest = i == pairs;   // the last section has the highest Q
        out[n++] = Svf::make (highCut ? FType::HighCut : FType::LowCut, sr, freq, sharpest ? qk * res : qk, 0.0);
    }
    return n;
}

//==============================================================================
Processor::Processor (const String& i, const String& n, P::Layout layout)
    : AudioProcessor (BusesProperties().withInput ("In", AudioChannelSet::stereo()).withOutput ("Out", AudioChannelSet::stereo())),
      apvts (*this, nullptr, "VX", std::move (layout)), id (i), displayName (n)
{
}

bool Processor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    return in == out && (in == AudioChannelSet::mono() || in == AudioChannelSet::stereo());
}

void Processor::prepareToPlay (double sr, int bs)
{
    sampleRate = sr > 0.0 ? sr : 48000.0;
    maxBlock = jmax (32, bs);
    prepare();
}

void Processor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    const auto t0 = Time::getHighResolutionTicks();
    const int numCh = jmin (2, buffer.getNumChannels());
    const int total = buffer.getNumSamples();
    if (numCh == 0 || total == 0) return;
    if (pendingReset.exchange (false)) onReset();
    float* ptrs[2] = { buffer.getWritePointer (0), buffer.getWritePointer (numCh > 1 ? 1 : 0) };
    for (int start = 0; start < total; start += maxBlock)
    {
        const int n = jmin (maxBlock, total - start);
        float* p[2] = { ptrs[0] + start, ptrs[1] + start };
        process (p, numCh, n);
    }
    // safety net: a non-finite sample means a filter blew up; output silence for this block and start clean
    bool bad = false;
    for (int c = 0; c < numCh && ! bad; ++c)
    {
        const float* d = buffer.getReadPointer (c);
        for (int i = 0; i < total; ++i) if (! std::isfinite (d[i])) { bad = true; break; }
    }
    if (bad) { buffer.clear(); onReset(); }
    const double used = Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - t0);
    const float frac = (float) (used / jmax (1.0e-6, total / sampleRate));
    for (float cur = cpu.load(); frac > cur && ! cpu.compare_exchange_weak (cur, frac);) {}
}

void Processor::getStateInformation (MemoryBlock& mb)
{
    auto state = apvts.copyState();
    auto xml = state.createXml();
    if (xml == nullptr) return;
    xml->setAttribute ("vx", id);
    xml->setAttribute ("version", 1);
    xml->setAttribute ("preset", currentPreset);
    copyXmlToBinary (*xml, mb);
}

void Processor::setStateInformation (const void* d, int n)
{
    auto xml = getXmlFromBinary (d, n);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    currentPreset = xml->getIntAttribute ("preset", -1);
    xml->removeAttribute ("vx"); xml->removeAttribute ("version"); xml->removeAttribute ("preset");
    apvts.replaceState (ValueTree::fromXml (*xml));
    pendingReset = true;
}

void Processor::applyPreset (int index)
{
    if (! isPositiveAndBelow (index, (int) presets.size())) return;
    const auto& p = presets[(size_t) index];
    for (auto* ap : getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (ap))
        {
            float v01 = rp->getDefaultValue();
            for (auto& [pid, val] : p.values)
                if (pid == rp->getParameterID()) { v01 = rp->convertTo0to1 (val); break; }
            rp->beginChangeGesture();
            rp->setValueNotifyingHost (v01);
            rp->endChangeGesture();
        }
    currentPreset = index;
    pendingReset = true;
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
}

void Processor::resetToDefaults()
{
    for (auto* ap : getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (ap))
        {
            rp->beginChangeGesture(); rp->setValueNotifyingHost (rp->getDefaultValue()); rp->endChangeGesture();
        }
    currentPreset = -1;
}

float Processor::value (const String& pid) const
{
    if (auto* p = apvts.getParameter (pid)) return p->convertFrom0to1 (p->getValue());
    jassertfalse;
    return 0.0f;
}

void Processor::setValue (const String& pid, float v)
{
    if (auto* p = apvts.getParameter (pid))
    {
        p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (v)); p->endChangeGesture();
    }
}

void Processor::switchAB (int slot)
{
    slot = jlimit (0, 1, slot);
    if (slot == abActive) return;
    ab[abActive] = apvts.copyState();
    if (ab[slot].isValid()) apvts.replaceState (ab[slot].createCopy());
    abActive = slot;
}

void Processor::copyAB()
{
    ab[1 - abActive] = apvts.copyState();
}
}
