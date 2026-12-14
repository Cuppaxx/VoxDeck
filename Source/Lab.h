#pragma once
#include <JuceHeader.h>
#include "VxCarriers.h"
#include "MidiMelody.h"
#include <atomic>
#include <memory>

// "Play Area": an FL-style sampler you can mess with live.
// Load any sound (or grab what your mic / desktop just heard), then pitch it, reverse it,
// stutter it, crush it, play it on your keyboard like a piano, and save the result as a pad.

struct LabSample
{
    juce::AudioBuffer<float> buf;   // stereo, at sourceRate
    double sourceRate = 48000.0;
    juce::String name;
    juce::File file;
};

struct LabParams
{
    std::atomic<float> pitch { 0.0f };      // semitones, -24..24
    std::atomic<float> speed { 1.0f };      // tape speed, 0.25..4 (changes pitch too, like FL's sampler)
    std::atomic<float> volumeDb { 0.0f };
    std::atomic<float> drive { 0.0f };      // 0..1
    std::atomic<float> crush { 0.0f };      // 0..1
    std::atomic<float> filter { 0.0f };     // -1 (low pass) .. 0 (off) .. 1 (high pass)
    std::atomic<float> echo { 0.0f };
    std::atomic<float> reverb { 0.0f };
    std::atomic<float> wobble { 0.0f };
    std::atomic<float> robot { 0.0f };
    std::atomic<float> stutter { 0.0f };
    std::atomic<float> regionStart { 0.0f }, regionEnd { 1.0f };
    std::atomic<bool> reverse { false }, loop { false }, fullLength { false };

    void reset();
};

// Voices + effects. Used live and for offline "save as pad" rendering.
class LabProcessor
{
public:
    static constexpr int maxVoices = 16;

    void prepare (double sampleRate, int blockSize);
    void render (const LabSample* s, const LabParams& p, juce::AudioBuffer<float>& out, int n); // adds into out

    void noteOn (int semis, bool oneShot);
    void noteOff (int semis);
    void stopAll();
    void tapeStop() { tapeStopping = true; }
    bool anyActive() const;
    void getPlayheads (const LabSample* s, std::vector<float>& out) const;

private:
    struct Voice
    {
        bool active = false, releasing = false, oneShot = false, started = false;
        int note = 0;
        double pos = 0.0;
        float env = 0.0f;
        double stutterAnchor = 0.0; int stutterCount = 0, stutterRepeats = 0;
    };
    Voice voices[maxVoices];
    std::atomic<int> pendingOn[maxVoices], pendingOff[maxVoices];
    std::atomic<bool> killAll { false };
    std::atomic<bool> tapeStopping { false };
    double tapeFactor = 1.0;

    double sr = 48000.0;
    double lfoPhase = 0.0, ringPhase = 0.0;
    float crushHold[2] {}; int crushCount = 0;
    juce::AudioBuffer<float> echoBuf; int echoPos = 0;
    float echoLp[2] {};
    juce::Reverb reverb;
    juce::dsp::StateVariableTPTFilter<float> filt;
    float lastFilter = 0.0f;
    juce::AudioBuffer<float> mixBuf;
    float playheadCache[maxVoices] {};
    friend class Lab;
};

class Lab
{
public:
    Lab();

    LabParams params;
    std::atomic<bool> previewOnly { false };   // play only to A1 (you), not to B1 (them)

    void prepare (double sr, int bs);
    void render (juce::AudioBuffer<float>& out, int n);          // audio thread
    void captureMic (const juce::AudioBuffer<float>& b, int n);  // audio thread
    void captureDesktop (const juce::AudioBuffer<float>& b, int n);

    // message thread
    void setSample (std::shared_ptr<LabSample>);
    std::shared_ptr<LabSample> getSample() const;
    bool loadFile (const juce::File&, juce::AudioFormatManager&, juce::String& err);
    void play()                 { proc.noteOn (0, true); }
    void noteOn (int semis)     { proc.noteOn (semis, params.fullLength.load()); vx::carriers::noteOn (60 + semis); }
    void noteOff (int semis)    { proc.noteOff (semis); vx::carriers::noteOff (60 + semis); }
    void stopAll()              { proc.stopAll(); }
    void tapeStop()             { proc.tapeStop(); }
    void getPlayheads (std::vector<float>& out) const;

    enum Source { Mic = 0, Desktop = 1 };
    std::shared_ptr<LabSample> grab (Source, double seconds);
    void startRecording (Source);
    std::shared_ptr<LabSample> stopRecording();
    bool isRecording() const { return recSource >= 0; }
    int recordingSource() const { return recSource; }
    double recordingSeconds() const;

    // Render the region with current settings and write a WAV. Returns the file or {} on failure.
    juce::File renderToWav (const juce::File& folder, juce::String& err, const juce::String& fileBase = {}, int format = 1);   // Playlist::RecFormat
    // Bounce the whole melody offline (the clip played through the tune, each note repitched) to a WAV.
    juce::File renderMelodyToWav (const Melody&, const juce::File& folder, juce::String& err, juce::String fileBase = {}, int format = 1);

private:
    struct Ring
    {
        juce::AudioBuffer<float> buf;
        std::atomic<juce::int64> written { 0 };
        void write (const juce::AudioBuffer<float>& b, int n);
        std::shared_ptr<LabSample> copyLast (juce::int64 frames, double rate) const;
    };

    LabProcessor proc;
    juce::SpinLock sampleLock;
    std::shared_ptr<LabSample> sample;
    Ring micRing, deskRing;
    std::atomic<double> rate { 48000.0 };
    int recSource = -1;
    juce::int64 recStart = 0;
};
