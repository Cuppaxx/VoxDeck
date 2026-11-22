#include "Metronome.h"

void Metronome::prepare (double sampleRate)
{
    sr = sampleRate;
    reset();
}

void Metronome::trigger (int offset, bool isAccent) { addVoice (offset, isAccent); }

void Metronome::addVoice (int offset, bool isAccent)
{
    // reuse the oldest voice
    Voice* v = &voices[0];
    for (auto& x : voices) if (! x.active) { v = &x; break; } else if (x.age > v->age) v = &x;
    *v = {};
    v->active = true;
    v->acc = isAccent && accent.load();
    v->start = juce::jmax (0, offset);
    const int s = sound.load();
    v->length = (int) (sr * (s == HiHat ? (v->acc ? 0.07 : 0.045) : s == Beep ? 0.045 : 0.04));
    v->noise = 0x9e3779b9u ^ (juce::uint32) (offset * 2654435761u);
    clicks.fetch_add (1);
    lastWasAccent = v->acc;
}

float Metronome::next (Voice& v)
{
    const int s = sound.load();
    const double t = v.age / sr;
    const float attack = (float) juce::jlimit (0.0, 1.0, v.age / (sr * 0.0005));      // 0.5 ms raised-cosine: no DC step
    const float atk = 0.5f - 0.5f * std::cos (attack * juce::MathConstants<float>::pi);
    const float tail = (float) juce::jlimit (0.0, 1.0, (v.length - v.age) / (sr * 0.003));   // 3 ms fade at the very end
    auto white = [&v]
    {
        v.noise = v.noise * 1664525u + 1013904223u;
        return (float) ((v.noise >> 8) & 0xffff) / 32768.0f - 1.0f;
    };
    float out = 0.0f;
    switch (s)
    {
        case Woodblock:
        {
            const double f = v.acc ? 1250.0 : 900.0;
            const float env = (float) std::exp (-t / 0.012);
            v.phase += juce::MathConstants<double>::twoPi * f / sr;
            v.phase2 += juce::MathConstants<double>::twoPi * f * 2.71 / sr;
            out = env * (0.8f * (float) std::sin (v.phase) + 0.3f * (float) std::sin (v.phase2));
            break;
        }
        case HiHat:
        {
            const float n = white();
            const float hp = n - v.lastNoise;   // crude high-pass: bright and metallic
            v.lastNoise = n;
            out = hp * 0.45f * (float) std::exp (-t / (v.acc ? 0.022 : 0.012));
            break;
        }
        case Beep:
        {
            const double f = v.acc ? 1760.0 : 880.0;
            v.phase += juce::MathConstants<double>::twoPi * f / sr;
            out = 0.5f * (float) std::sin (v.phase);
            break;
        }
        default:   // Classic: a sine "tock" plus a short band-passed noise tick
        {
            const double f = v.acc ? 1600.0 : 1100.0;
            v.phase += juce::MathConstants<double>::twoPi * f / sr;
            const float tock = (float) std::sin (v.phase) * (float) std::exp (-t / 0.009);
            // two-pole resonator on noise around 3 kHz for the "tick"
            const float r = 0.92f, w = (float) (juce::MathConstants<double>::twoPi * 3000.0 / sr);
            const float bp = white() * (1.0f - r) + 2.0f * r * std::cos (w) * v.bp1 - r * r * v.bp2;
            v.bp2 = v.bp1; v.bp1 = bp;
            out = 0.75f * tock + 1.6f * bp * (float) std::exp (-t / 0.003);
            break;
        }
    }
    return out * atk * tail;
}

void Metronome::render (juce::AudioBuffer<float>& out, int n, double before, double after, double spb, int beatsPerBar)
{
    if (spb > 1.0)
    {
        beatsPerBar = juce::jmax (1, beatsPerBar);
        auto schedule = [&] (double from, double to, int base)
        {
            // every beat k with from <= k < to lands at the sample where it falls
            for (double k = std::ceil (from - 1.0e-9); k < to - 1.0e-9; k += 1.0)
            {
                const int off = base + (int) std::llround ((k - from) * spb);
                if (off >= 0 && off < n) addVoice (off, ((long long) k % beatsPerBar) == 0);
            }
        };
        if (after >= before) schedule (before, after, 0);
        else schedule (after - n / spb, after, 0);   // jumped back (loop): the beats after the jump
    }

    bool any = false;
    for (auto& v : voices) any |= v.active;
    if (! any) return;
    const float g = juce::Decibels::decibelsToGain (volumeDb.load());
    for (auto& v : voices)
    {
        if (! v.active) continue;
        const float vg = g * (v.acc ? 1.0f : (accent.load() ? 0.55f : 0.8f));
        for (int i = v.start; i < n; ++i)
        {
            if (v.age >= v.length) { v.active = false; break; }
            const float x = next (v) * vg;
            ++v.age;
            out.addSample (0, i, x);
            if (out.getNumChannels() > 1) out.addSample (1, i, x);
        }
        v.start = 0;
    }
}
