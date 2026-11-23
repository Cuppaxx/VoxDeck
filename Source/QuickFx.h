#pragma once
#include <JuceHeader.h>
#include "Hotkeys.h"
#include <atomic>
#include <memory>

// QUICK FX: one-tap effects on your voice for live calls - ECHO, REVERB, PITCH, PAN, BEHIND (someone behind you / far away).
// The engine runs them on the MIC strip right after the mic FX chain, before the strip fader, so B1 (Discord), B2,
// recordings, CLIP THAT and your headphones (A1) all hear the same thing.
//
// Every effect is an independent toggle with one AMOUNT. Switching or moving AMOUNT never clicks: wet / dry ramps over
// ~40 ms, ECHO / REVERB are sends whose tails ring out when switched off. With everything off (and the tails gone) the
// processor doesn't touch the buffer at all: bit-identical to no QUICK FX.
//
// The output stays stereo all the way to B1 (VB-CABLE is 2-channel): friends whose Discord / headphones are stereo hear PAN and
// BEHIND as stereo. PAN is a constant-power law (centre = unity, hard side +3 dB). BEHIND uses rear-pinna cues (a presence dip,
// high notches, dulled highs, slightly different per ear), a few early reflections that differ L / R, and a level drop -
// only positive taps, nothing phase-inverted, so a mono listener still hears it at a sensible level.
namespace QuickFx
{
    enum Effect { Echo = 0, Reverb, Pitch, Pan, Behind, NumEffects };

    const char* key (int fx);              // "echo", "reverb", "pitch", "pan", "behind" (action ids, XML)
    juce::String label (int fx);           // "ECHO" ...
    juce::String blurb (int fx);           // one line for tooltips
    float minAmount (int fx);              // PITCH: semitones -12..12, PAN: -1 (left)..1 (right), the rest 0..1
    float maxAmount (int fx);
    float defaultAmount (int fx);
    juce::String amountText (int fx, float amount);   // "+5 st", "L 100%", "60%"

    // Shared state: written on the message thread (UI, hotkeys, MIDI, remote), read by the audio thread(s).
    struct Settings
    {
        Settings();
        std::atomic<bool> on[NumEffects];
        std::atomic<float> amount[NumEffects];
        Hotkey keys[NumEffects], allOffKey;   // message thread only

        bool any() const;
        int count() const;
        void setOn (int fx, bool v)       { if (fx >= 0 && fx < NumEffects) on[fx] = v; }
        void toggle (int fx)              { if (fx >= 0 && fx < NumEffects) on[fx] = ! on[fx].load(); }
        void setAmount (int fx, float v);  // clamped to the effect's range
        void allOff()                     { for (auto& o : on) o = false; }

        // on / amount (scenes and the session); the hotkeys only in the session
        std::unique_ptr<juce::XmlElement> toXml (bool withKeys) const;
        void fromXml (const juce::XmlElement*, bool withKeys);   // null = leave everything as it is
    };

    // The DSP. One per signal path (the engine runs one on the mic strip and, for the zero-latency monitor, one on A1).
    class Processor
    {
    public:
        explicit Processor (const Settings&);
        ~Processor();
        void prepare (double sampleRate, int maxBlock);    // allocates; not on the audio thread
        void process (juce::AudioBuffer<float>& stereo, int n);   // in place, real-time safe
        bool running() const;                    // anything still processing (on, ramping, a tail ringing)
        int pitchLatencySamples() const;          // the PITCH path's fixed delay at the current amount (0 when off)
        float lastBlockMs() const;                // CPU: the last processed block's time

        // fixed design numbers (the tests check them)
        static constexpr double echoMs = 300.0, rampMs = 40.0;
    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
