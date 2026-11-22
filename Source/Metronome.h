#pragma once
#include <JuceHeader.h>
#include <atomic>

// DAW-style metronome, synthesised (nothing bundled). Clicks are scheduled at the exact sample a beat falls on,
// from the song position the audio callback hands in. Accented downbeat (beat 1 of the bar).
class Metronome
{
public:
    enum Sound { Classic = 0, Woodblock, HiHat, Beep, NumSounds };
    static juce::StringArray soundNames() { return { "Classic click", "Woodblock", "Hi-hat", "Beep" }; }

    std::atomic<int> sound { Classic };
    std::atomic<float> volumeDb { -6.0f };
    std::atomic<bool> accent { true };

    // for the UI: bumps on every click, so the METRO key can blink in time
    std::atomic<int> clicks { 0 };
    std::atomic<bool> lastWasAccent { false };

    void prepare (double sampleRate);
    // Adds clicks into out[0..n) for a block during which the song position moved from beatsBefore to beatsAfter.
    // samplesPerBeat is the tempo at this moment; a jump backwards (loop) is handled.
    void render (juce::AudioBuffer<float>& out, int n, double beatsBefore, double beatsAfter, double samplesPerBeat, int beatsPerBar);
    // Free-running clicks (count-in): beatIndex counts from 0, offset is where in this block the beat falls.
    void trigger (int offset, bool isAccent);
    void reset() { for (auto& v : voices) v.active = false; }

private:
    struct Voice
    {
        bool active = false, acc = false;
        int start = 0;        // samples to wait inside the current block
        int age = 0, length = 0;
        double phase = 0.0, phase2 = 0.0;
        juce::uint32 noise = 1;
        float bp1 = 0.0f, bp2 = 0.0f, lastNoise = 0.0f;
    };
    void addVoice (int offset, bool isAccent);
    float next (Voice&);
    double sr = 48000.0;
    Voice voices[4];
};
