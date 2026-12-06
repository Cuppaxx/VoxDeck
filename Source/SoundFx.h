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

// Accessibility (hearing in one ear): moves everything you hear on A1 / A2 to one ear, or to both ears in mono,
// with a fine balance. Applied after each listening bus' fader and Sound settings (so after its limiter); never on
// B1 / B2 - what Discord and games hear is not changed. Off by default. One setting for A1 and A2; the smoothing
// state of each bus lives on the audio thread. Every output sample is a weighted average of L and R (weights <= 1),
// so it can never be louder than the louder input channel - a limiter's ceiling still holds.
class EarMix
{
public:
    enum Mode { Stereo = 0, Mono, LeftOnly, RightOnly };
    std::atomic<int> mode { Stereo };       // what the UI calls "Hear everything in"
    std::atomic<float> balance { 0.0f };    // -1 left .. +1 right, used with Stereo / Mono. Leaning folds the stereo in,
                                            // so content panned to the quiet side is never lost (fully left = LeftOnly)

    // L' = ll * L + lr * R,  R' = rl * L + rr * R
    struct Matrix
    {
        float ll = 1.0f, lr = 0.0f, rl = 0.0f, rr = 1.0f;
        bool operator== (const Matrix& o) const { return ll == o.ll && lr == o.lr && rl == o.rl && rr == o.rr; }
        bool isIdentity() const { return ll == 1.0f && lr == 0.0f && rl == 0.0f && rr == 1.0f; }
    };
    // pure: the mix a setting asks for (Stereo at centre is exactly the identity)
    static Matrix target (int hearIn, float bal);
    // pure: mixes n samples in place, gliding cur towards to by k per sample (k = 1: jump straight there)
    static void apply (float* L, float* R, int n, Matrix& cur, const Matrix& to, float k);

    bool active() const { return mode.load() != Stereo || std::abs (balance.load()) > 0.005f; }
    void process (int which, float* L, float* R, int n, double sampleRate);   // audio thread; which: 0 = A1, 1 = A2

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);   // nullptr (older session / import without it): keeps what is set

private:
    Matrix cur[2];
};
