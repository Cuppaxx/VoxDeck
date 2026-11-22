#include "EffectorLite.h"

juce::StringArray EffectorLite::modeNames()
{
    return { "Distort", "Lo-Fi", "Flanger", "Phaser", "Filter", "Delay", "Reverb", "Stereo", "Trans", "Grain", "Vox", "Ring" };
}

EffectorLite::EffectorLite()
    : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                       .withOutput ("Out", juce::AudioChannelSet::stereo()))
{
    addParameter (mode    = new juce::AudioParameterChoice ({ "mode", 1 }, "Effect", modeNames(), 0));
    addParameter (x       = new juce::AudioParameterFloat ({ "x", 1 }, "X", 0.0f, 1.0f, 0.5f));
    addParameter (y       = new juce::AudioParameterFloat ({ "y", 1 }, "Y", 0.0f, 1.0f, 0.5f));
    addParameter (xMod    = new juce::AudioParameterFloat ({ "xmod", 1 }, "X Mod", -1.0f, 1.0f, 0.0f));
    addParameter (yMod    = new juce::AudioParameterFloat ({ "ymod", 1 }, "Y Mod", -1.0f, 1.0f, 0.0f));
    addParameter (lfoHz   = new juce::AudioParameterFloat ({ "lfo", 1 }, "LFO / Tempo (Hz)", juce::NormalisableRange<float> (0.05f, 16.0f, 0.0f, 0.4f), 2.0f));
    addParameter (mix     = new juce::AudioParameterFloat ({ "mix", 1 }, "Dry/Wet", 0.0f, 1.0f, 1.0f));
    addParameter (inGain  = new juce::AudioParameterFloat ({ "in", 1 }, "Input Gain (dB)", -24.0f, 24.0f, 0.0f));
    addParameter (outGain = new juce::AudioParameterFloat ({ "out", 1 }, "Output Gain (dB)", -24.0f, 24.0f, 0.0f));
}

void EffectorLite::BP::set (double sr, double f, double q)
{
    const double w = juce::MathConstants<double>::twoPi * juce::jlimit (30.0, sr * 0.45, f) / sr;
    const double alpha = std::sin (w) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    b0 = (float) (alpha / a0); b1 = 0.0f; b2 = (float) (-alpha / a0);
    a1 = (float) (-2.0 * std::cos (w) / a0); a2 = (float) ((1.0 - alpha) / a0);
}

float EffectorLite::BP::run (float in, int ch)
{
    const float out = b0 * in + z1[ch];
    z1[ch] = b1 * in - a1 * out + z2[ch];
    z2[ch] = b2 * in - a2 * out;
    return out;
}

void EffectorLite::prepareToPlay (double sr, int bs)
{
    sampleRate = sr;
    delayBuf.setSize (2, (int) (sr * 2.0) + 8); delayBuf.clear(); delayWrite = 0;
    grainBuf.setSize (2, (int) (sr * 4.0) + 8); grainBuf.clear(); grainWrite = 0; grainPos = 0;
    juce::dsp::ProcessSpec spec { sr, (juce::uint32) juce::jmax (1, bs), 2 };
    svf.prepare (spec);
    reverb.setSampleRate (sr);
    dry.setSize (2, juce::jmax (1, bs) * 2);
    std::fill (std::begin (fbState), std::end (fbState), 0.0f);
    std::memset (apState, 0, sizeof (apState));
}

void EffectorLite::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd;
    const int n = buffer.getNumSamples();
    const int nch = juce::jmin (2, buffer.getNumChannels());
    if (nch == 0) return;
    if (dry.getNumSamples() < n) dry.setSize (2, n, false, false, true);

    buffer.applyGain (juce::Decibels::decibelsToGain (inGain->get()));
    for (int c = 0; c < nch; ++c) dry.copyFrom (c, 0, buffer, c, 0, n);

    const int m = mode->getIndex();
    const float lfoInc = (float) (lfoHz->get() / sampleRate);
    float* L = buffer.getWritePointer (0);
    float* R = nch > 1 ? buffer.getWritePointer (1) : nullptr;
    const int dlen = delayBuf.getNumSamples();

    for (int i = 0; i < n; ++i)
    {
        lfoPhase += lfoInc; if (lfoPhase >= 1.0) lfoPhase -= 1.0;
        const float lfo = (float) std::sin (lfoPhase * juce::MathConstants<double>::twoPi);
        const float X = juce::jlimit (0.0f, 1.0f, x->get() + xMod->get() * 0.5f * lfo);
        const float Y = juce::jlimit (0.0f, 1.0f, y->get() + yMod->get() * 0.5f * lfo);
        float s[2] = { L[i], R != nullptr ? R[i] : L[i] };

        switch (m)
        {
            case 0: // distort
            {
                const float drive = 1.0f + X * 40.0f;
                const float coeff = std::exp (-juce::MathConstants<float>::twoPi * (400.0f + Y * Y * 17600.0f) / (float) sampleRate);
                for (int c = 0; c < 2; ++c)
                {
                    float v = std::tanh (s[c] * drive) / std::tanh (drive);
                    toneState[c] = v + coeff * (toneState[c] - v);
                    s[c] = toneState[c];
                }
                break;
            }
            case 1: // lo-fi
            {
                const float levels = std::pow (2.0f, 16.0f - X * 14.0f);
                const int hold = 1 + (int) (Y * 40.0f);
                if (++lofiCounter >= hold) { lofiCounter = 0; lofiHold[0] = s[0]; lofiHold[1] = s[1]; }
                for (int c = 0; c < 2; ++c) s[c] = std::round (lofiHold[c] * levels) / levels;
                break;
            }
            case 2: // flanger
            {
                const float d = (float) sampleRate * (0.0005f + 0.0045f * X * (0.5f + 0.5f * lfo));
                for (int c = 0; c < 2; ++c)
                {
                    float rp = (float) delayWrite - d; while (rp < 0) rp += (float) dlen;
                    const int i0 = (int) rp; const float fr = rp - (float) i0;
                    const float del = delayBuf.getSample (c, i0 % dlen) * (1 - fr) + delayBuf.getSample (c, (i0 + 1) % dlen) * fr;
                    delayBuf.setSample (c, delayWrite, s[c] + del * Y * 0.9f);
                    s[c] = 0.5f * (s[c] + del);
                }
                delayWrite = (delayWrite + 1) % dlen;
                break;
            }
            case 3: // phaser
            {
                const float f = 200.0f * std::pow (20.0f, 0.5f + 0.5f * lfo * X);
                const float t = std::tan (juce::MathConstants<float>::pi * f / (float) sampleRate);
                const float a = (t - 1.0f) / (t + 1.0f);
                for (int c = 0; c < 2; ++c)
                {
                    float v = s[c] + phaserFb[c] * Y * 0.85f;
                    for (int k = 0; k < 6; ++k)
                    {
                        const float out = a * v + apState[c][k];
                        apState[c][k] = v - a * out;
                        v = out;
                    }
                    phaserFb[c] = v;
                    s[c] = 0.5f * (s[c] + v * X + s[c] * (1.0f - X));
                }
                break;
            }
            case 4: // filter (left = low pass, right = high pass)
            {
                if (X < 0.5f) { svf.setType (juce::dsp::StateVariableTPTFilterType::lowpass);  svf.setCutoffFrequency (100.0f * std::pow (200.0f, X * 2.0f)); }
                else          { svf.setType (juce::dsp::StateVariableTPTFilterType::highpass); svf.setCutoffFrequency (20.0f * std::pow (400.0f, (X - 0.5f) * 2.0f)); }
                svf.setResonance (0.7f + Y * 9.0f);
                for (int c = 0; c < 2; ++c) s[c] = svf.processSample (c, s[c]);
                break;
            }
            case 5: // delay
            {
                const int d = juce::jlimit (1, dlen - 1, (int) (sampleRate / juce::jmax (0.5f, lfoHz->get())));
                const float coeff = std::exp (-juce::MathConstants<float>::twoPi * (500.0f + (1.0f - Y) * 15000.0f) / (float) sampleRate);
                for (int c = 0; c < 2; ++c)
                {
                    const float del = delayBuf.getSample (c, (delayWrite - d + dlen) % dlen);
                    fbState[c] = del + coeff * (fbState[c] - del);
                    delayBuf.setSample (c, delayWrite, s[c] + fbState[c] * X * 0.92f);
                    s[c] = s[c] + fbState[c];
                }
                delayWrite = (delayWrite + 1) % dlen;
                break;
            }
            case 7: // stereo: pan + haas width
            {
                const float pan = X * 2.0f - 1.0f;
                const int d = (int) (Y * 0.02 * sampleRate);
                delayBuf.setSample (1, delayWrite, s[1]);
                const float delayedR = delayBuf.getSample (1, (delayWrite - d + dlen) % dlen);
                delayWrite = (delayWrite + 1) % dlen;
                s[1] = delayedR;
                s[0] *= juce::jmin (1.0f, 1.0f - pan); s[1] *= juce::jmin (1.0f, 1.0f + pan);
                break;
            }
            case 8: // trance gate
            {
                const float target = lfoPhase < 0.5 ? 1.0f : 1.0f - Y;
                const float rel = std::exp (-1.0f / (float) (sampleRate * (0.001 + X * 0.15)));
                transEnv = target + rel * (transEnv - target);
                s[0] *= transEnv; s[1] *= transEnv;
                break;
            }
            case 9: // grain / stutter
            {
                const int glen = juce::jmax (64, (int) (sampleRate / juce::jmax (0.5f, lfoHz->get() * 4.0f)));
                const int gsize = grainBuf.getNumSamples();
                grainBuf.setSample (0, grainWrite, s[0]); grainBuf.setSample (1, grainWrite, s[1]);
                if (grainPos >= glen * 2 || grainLen != glen) { grainLen = glen; grainPos = 0; grainStart = (grainWrite - glen + gsize) % gsize; }
                const int rp = (grainStart + (grainPos % glen)) % gsize;
                const float ph = (float) (grainPos % glen) / (float) glen;
                const float w = juce::jmin (1.0f, juce::jmin (ph, 1.0f - ph) * 20.0f);
                s[0] = grainBuf.getSample (0, rp) * w; s[1] = grainBuf.getSample (1, rp) * w;
                ++grainPos;
                grainWrite = (grainWrite + 1) % gsize;
                break;
            }
            case 10: // vox formant
            {
                static const float F[5][3] = { { 800, 1150, 2900 }, { 400, 1600, 2700 }, { 350, 1700, 2700 }, { 450, 800, 2830 }, { 325, 700, 2530 } };
                if ((i & 31) == 0)
                {
                    const float pos = X * 4.0f; const int v0 = juce::jlimit (0, 3, (int) pos); const float fr = pos - (float) v0;
                    const float scale = 0.7f + Y * 0.8f;
                    for (int k = 0; k < 3; ++k) formant[k].set (sampleRate, (F[v0][k] * (1 - fr) + F[v0 + 1][k] * fr) * scale, 8.0);
                }
                for (int c = 0; c < 2; ++c)
                    s[c] = (formant[0].run (s[c], c) + formant[1].run (s[c], c) * 0.7f + formant[2].run (s[c], c) * 0.4f) * 2.5f;
                break;
            }
            case 11: // ring mod
            {
                ringPhase += (20.0 * std::pow (100.0, (double) X)) / sampleRate; if (ringPhase >= 1.0) ringPhase -= 1.0;
                const float mod = (float) std::sin (ringPhase * juce::MathConstants<double>::twoPi);
                s[0] *= mod; s[1] *= mod;
                break;
            }
            default: break;
        }

        L[i] = s[0];
        if (R != nullptr) R[i] = s[1];
    }

    if (m == 6)
    {
        juce::Reverb::Parameters p;
        p.roomSize = 0.3f + x->get() * 0.68f; p.damping = 0.5f; p.wetLevel = y->get(); p.dryLevel = 1.0f; p.width = 1.0f;
        reverb.setParameters (p);
        if (R != nullptr) reverb.processStereo (L, R, n); else reverb.processMono (L, n);
    }

    const float wet = mix->get();
    for (int c = 0; c < nch; ++c)
    {
        buffer.applyGain (c, 0, n, wet);
        buffer.addFrom (c, 0, dry, c, 0, n, 1.0f - wet);
    }
    buffer.applyGain (juce::Decibels::decibelsToGain (outGain->get()));
}

void EffectorLite::getStateInformation (juce::MemoryBlock& mb)
{
    juce::XmlElement xml ("EffectorLite");
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            xml.setAttribute (rp->getParameterID(), rp->getValue());
    copyXmlToBinary (xml, mb);
}

void EffectorLite::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        for (auto* p : getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (xml->hasAttribute (rp->getParameterID()))
                    rp->setValueNotifyingHost ((float) xml->getDoubleAttribute (rp->getParameterID()));
}

void EffectorLite::applyFlParams (const std::vector<float>& f)
{
    if (f.size() < 12) return;
    // Layout observed in FL 21 project data: [effect, ?, ?, X, Y, tempo, tempoKnob, xmod, ymod, shape, ?, wet]
    mode->setValueNotifyingHost (mode->convertTo0to1 ((float) juce::roundToInt (f[0] * 11.0f)));
    x->setValueNotifyingHost (f[3]);
    y->setValueNotifyingHost (f[4]);
    xMod->setValueNotifyingHost (f[7]);
    yMod->setValueNotifyingHost (f[8]);
    static const float tempoHz[] = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 16.0f, 16.0f, 16.0f };
    const float hz = tempoHz[juce::jlimit (0, 9, juce::roundToInt (f[5] * 9.0f))];
    lfoHz->setValueNotifyingHost (lfoHz->convertTo0to1 (juce::jlimit (0.05f, 16.0f, hz * 0.5f)));
    mix->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, f[11] * 1.0f));
}
