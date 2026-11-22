#pragma once
#include <JuceHeader.h>
#include <atomic>

// Sound settings: small, careful processing for the mic input and each output bus.
// Everything is off by default, so a session that never touches it sounds exactly as before.
// Settings are atomics (message thread writes, audio thread reads); filter state lives on the audio thread.

// MIC input conditioning, before the FX chain.
class MicPrep
{
public:
    std::atomic<bool> rumble { false };     // 80 Hz high-pass, 12 dB/oct: desk thumps, AC hum, plosive rumble
    std::atomic<bool> dcBlock { false };    // removes DC offset some interfaces add
    std::atomic<bool> invert { false };     // polarity flip
    std::atomic<bool> gate { false };       // noise gate
    std::atomic<float> gateDb { -50.0f };   // gate threshold

    bool active() const { return rumble.load() || dcBlock.load() || invert.load() || gate.load(); }
    void prepare (double sampleRate);
    void process (juce::AudioBuffer<float>&, int n);   // audio thread

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);

private:
    double sr = 48000.0;
    juce::IIRFilter hp[2];
    float dcX[2] {}, dcY[2] {};
    float env = 0.0f, gateGain = 1.0f;
    int holdLeft = 0;
};

// One output bus: tone, balance, mono, crossfeed, then a lookahead peak limiter.
class BusSound
{
public:
    std::atomic<float> lowDb { 0.0f }, midDb { 0.0f }, highDb { 0.0f };   // shelf 100 Hz, peak 1 kHz, shelf 8 kHz
    std::atomic<float> balance { 0.0f };                                   // -1 left .. +1 right
    std::atomic<bool> mono { false };
    std::atomic<int> crossfeed { 0 };                                      // 0 off, 1 light, 2 strong (headphones)
    std::atomic<bool> limiter { false };
    std::atomic<float> ceilingDb { -1.0f };

    bool active() const;
    void prepare (double sampleRate);
    void process (juce::AudioBuffer<float>&, int n);   // audio thread
    int latencySamples() const { return limiter.load() ? lookahead : 0; }

    std::unique_ptr<juce::XmlElement> toXml (int busIndex) const;
    void fromXml (const juce::XmlElement*);

private:
    void updateTone();
    double sr = 48000.0;
    juce::IIRFilter lo[2], md[2], hi[2];
    float curLo = 999.0f, curMid = 999.0f, curHigh = 999.0f;
    bool toneOn = false;
    // crossfeed: each ear also gets the other channel, low-passed and ~0.3 ms late
    juce::IIRFilter xlp[2];
    float xdelay[2][64] {};
    int xpos = 0, xd = 14;
    // limiter
    static constexpr int maxLook = 192;
    int lookahead = 64;
    float dl[2][maxLook] {}, need[maxLook] {};
    int lpos = 0;
    float gain = 1.0f;
};
