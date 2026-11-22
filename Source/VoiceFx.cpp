#include "VoiceFx.h"

VoiceFx::VoiceFx()
    : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                       .withOutput ("Out", juce::AudioChannelSet::stereo()))
{
    using R = juce::NormalisableRange<float>;
    addParameter (hp       = new juce::AudioParameterFloat ({ "hp", 1 }, "Low cut (Hz)", R (20.0f, 1000.0f, 0.0f, 0.4f), 80.0f));
    addParameter (lp       = new juce::AudioParameterFloat ({ "lp", 1 }, "High cut (Hz)", R (1000.0f, 20000.0f, 0.0f, 0.4f), 18000.0f));
    addParameter (presence = new juce::AudioParameterFloat ({ "presence", 1 }, "Presence (dB)", -12.0f, 12.0f, 2.0f));
    addParameter (ratio    = new juce::AudioParameterFloat ({ "ratio", 1 }, "Compression ratio", 1.0f, 12.0f, 3.0f));
    addParameter (drive    = new juce::AudioParameterFloat ({ "drive", 1 }, "Drive", 0.0f, 1.0f, 0.0f));
    addParameter (crush    = new juce::AudioParameterFloat ({ "crush", 1 }, "Bit crush", 0.0f, 1.0f, 0.0f));
    addParameter (ring     = new juce::AudioParameterFloat ({ "ring", 1 }, "Robot (ring mod)", 0.0f, 1.0f, 0.0f));
    addParameter (pitch    = new juce::AudioParameterFloat ({ "pitch", 1 }, "Pitch (semitones)", -12.0f, 12.0f, 0.0f));
    addParameter (mix      = new juce::AudioParameterFloat ({ "mix", 1 }, "Mix", 0.0f, 1.0f, 1.0f));
    addParameter (outGain  = new juce::AudioParameterFloat ({ "out", 1 }, "Output (dB)", -24.0f, 12.0f, 0.0f));
}

void VoiceFx::applyPreset (int p)
{
    preset = juce::jlimit (0, NumPresets - 1, p);
    struct V { float hp, lp, pres, ratio, drive, crush, ring, pitch, out; };
    static const V v[NumPresets] = {
        {  80, 18000,  3.0f, 3.0f, 0.00f, 0.00f, 0.0f,   0.0f,  0.0f },   // Studio: clean, a touch of air and glue
        { 300,  3800,  4.0f, 6.0f, 0.30f, 0.00f, 0.0f,   0.0f,  1.0f },   // Radio: narrow band, squashed, a bit of grit
        { 450,  3000,  2.0f, 5.0f, 0.15f, 0.35f, 0.0f,   0.0f,  2.0f },   // Phone: tiny speaker, lo-fi
        { 120, 12000,  2.0f, 4.0f, 0.10f, 0.10f, 0.9f,   0.0f,  0.0f },   // Robot: ring modulated
        {  60,  6000, -2.0f, 4.0f, 0.45f, 0.00f, 0.0f,  -6.0f, -5.0f },   // Demon: pitched down and dirty
        { 120, 16000,  3.0f, 3.0f, 0.00f, 0.00f, 0.0f,   7.0f, -1.0f },   // Chipmunk
    };
    const auto& s = v[preset];
    auto set = [] (juce::AudioParameterFloat* prm, float val) { prm->setValueNotifyingHost (prm->convertTo0to1 (val)); };
    set (hp, s.hp); set (lp, s.lp); set (presence, s.pres); set (ratio, s.ratio); set (drive, s.drive);
    set (crush, s.crush); set (ring, s.ring); set (pitch, s.pitch); set (mix, 1.0f); set (outGain, s.out);
}

void VoiceFx::prepareToPlay (double sampleRate, int bs)
{
    sr = sampleRate;
    juce::dsp::ProcessSpec spec { sr, (juce::uint32) juce::jmax (1, bs), 2 };
    comp.prepare (spec);
    comp.setThreshold (-20.0f); comp.setAttack (5.0f); comp.setRelease (120.0f);
    delay.setSize (2, (int) (sr * 0.1) + 8); delay.clear(); writePos = 0;
    dry.setSize (2, juce::jmax (1, bs) * 2);
    lastHp = lastLp = -1; lastPres = -100;
    for (int c = 0; c < 2; ++c) { hpf[c].reset(); lpf[c].reset(); pres[c].reset(); }
}

void VoiceFx::updateFilters()
{
    if (hp->get() != lastHp) { lastHp = hp->get(); for (auto& f : hpf) f.setCoefficients (juce::IIRCoefficients::makeHighPass (sr, lastHp, 0.707)); }
    if (lp->get() != lastLp) { lastLp = lp->get(); for (auto& f : lpf) f.setCoefficients (juce::IIRCoefficients::makeLowPass (sr, juce::jmin ((double) lastLp, sr * 0.45), 0.707)); }
    if (presence->get() != lastPres)
    {
        lastPres = presence->get();
        for (auto& f : pres) f.setCoefficients (juce::IIRCoefficients::makePeakFilter (sr, 4000.0, 0.9, juce::Decibels::decibelsToGain (lastPres)));
    }
}

void VoiceFx::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd;
    const int n = b.getNumSamples(), nch = juce::jmin (2, b.getNumChannels());
    if (nch == 0) return;
    if (dry.getNumSamples() < n) dry.setSize (2, n, false, false, true);
    for (int c = 0; c < nch; ++c) dry.copyFrom (c, 0, b, c, 0, n);

    updateFilters();
    for (int c = 0; c < nch; ++c)
    {
        hpf[c].processSamples (b.getWritePointer (c), n);
        lpf[c].processSamples (b.getWritePointer (c), n);
        pres[c].processSamples (b.getWritePointer (c), n);
    }

    // pitch shift: delay taps moving at (1 - ratio) samples per sample, two of them half a window apart, crossfaded
    const float semis = pitch->get();
    if (std::abs (semis) > 0.01f)
    {
        const double ratioP = std::pow (2.0, semis / 12.0);
        const int len = delay.getNumSamples();
        const double window = sr * 0.05;   // 50 ms
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < nch; ++c) delay.setSample (c, writePos, b.getSample (c, i));
            tapPhase += (1.0 - ratioP) / window;
            tapPhase -= std::floor (tapPhase);
            for (int c = 0; c < nch; ++c)
            {
                float out = 0.0f;
                for (int t = 0; t < 2; ++t)
                {
                    const double ph = std::fmod (tapPhase + 0.5 * t, 1.0);
                    const double d = 4.0 + ph * window;
                    double rp = writePos - d; while (rp < 0) rp += len;
                    const int i0 = (int) rp; const float fr = (float) (rp - i0);
                    const float s = delay.getSample (c, i0 % len) * (1.0f - fr) + delay.getSample (c, (i0 + 1) % len) * fr;
                    out += s * (float) std::sin (juce::MathConstants<double>::pi * ph);   // crossfade window
                }
                b.setSample (c, i, out);
            }
            writePos = (writePos + 1) % len;
        }
    }

    // ring mod (robot)
    const float rg = ring->get();
    if (rg > 0.001f)
        for (int i = 0; i < n; ++i)
        {
            ringPhase += 70.0 / sr; if (ringPhase >= 1.0) ringPhase -= 1.0;
            const float m = (float) std::sin (ringPhase * juce::MathConstants<double>::twoPi);
            for (int c = 0; c < nch; ++c) { const float s = b.getSample (c, i); b.setSample (c, i, s * (1.0f - rg) + s * m * rg * 1.6f); }
        }

    // compressor
    comp.setRatio (ratio->get());
    juce::dsp::AudioBlock<float> blk (b.getArrayOfWritePointers(), (size_t) nch, (size_t) n);
    comp.process (juce::dsp::ProcessContextReplacing<float> (blk));

    // drive + crush
    const float dr = drive->get(), cr = crush->get();
    if (dr > 0.001f || cr > 0.001f)
    {
        const float k = 1.0f + dr * dr * 30.0f;
        const int hold = 1 + (int) (cr * cr * 10.0f);
        const float levels = std::pow (2.0f, 16.0f - cr * 11.0f);
        for (int i = 0; i < n; ++i)
        {
            const bool take = ++crushCount >= hold;
            if (take) crushCount = 0;
            for (int c = 0; c < nch; ++c)
            {
                float s = b.getSample (c, i);
                if (dr > 0.001f) s = std::tanh (s * k) / std::tanh (juce::jmin (k, 3.0f));
                if (cr > 0.001f) { if (take) crushHold[c] = s; s = std::round (crushHold[c] * levels) / levels; }
                b.setSample (c, i, s);
            }
        }
    }

    const float wet = mix->get(), g = juce::Decibels::decibelsToGain (outGain->get());
    for (int c = 0; c < nch; ++c)
    {
        b.applyGain (c, 0, n, wet * g);
        b.addFrom (c, 0, dry, c, 0, n, (1.0f - wet) * g);
    }
}

void VoiceFx::getStateInformation (juce::MemoryBlock& mb)
{
    juce::XmlElement x ("VoiceFx");
    x.setAttribute ("preset", preset);
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p)) x.setAttribute (rp->getParameterID(), rp->getValue());
    copyXmlToBinary (x, mb);
}

void VoiceFx::setStateInformation (const void* d, int size)
{
    if (auto x = getXmlFromBinary (d, size))
    {
        preset = x->getIntAttribute ("preset", Studio);
        for (auto* p : getParameters())
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (x->hasAttribute (rp->getParameterID())) rp->setValueNotifyingHost ((float) x->getDoubleAttribute (rp->getParameterID()));
    }
}
