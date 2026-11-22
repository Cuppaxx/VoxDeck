#pragma once
#include <JuceHeader.h>
#include "Normalize.h"
#include <atomic>

// MIC SAFETY HELPERS
//  (a) "you're talking while muted": raw input over a threshold for > 400 ms while the mic strip / B1 / push-to-talk is closed
//  (b) level coach: clip warning (input or post-chain peak >= -0.3 dBFS) and a "too quiet" hint, each with a one-click fix
//  (c) AUTO-LEVEL: a slow, transparent leveler on the mic's B1 send toward -16 LUFS short-term, at most +-9 dB, only while you speak
// The detectors are small state machines driven by block sizes, so they can be tested without audio hardware.

class MutedTalkDetector
{
public:
    float thresholdDb = -38.0f;      // raw input peak
    double sustainMs = 400.0;        // how long it has to keep going
    double gapMs = 150.0;            // pauses between words shorter than this don't restart the count
    double cooldownSec = 20.0;       // at most one warning per this long
    double holdMs = 1500.0;          // the "talking while muted" state (pulsing key) lingers this long

    void reset() { accum = gap = cool = activeLeft = 0.0; }
    // true = raise the warning now (already rate limited)
    bool process (float peak, int n, double sampleRate, bool muted);
    bool active() const { return activeLeft > 0.0; }
private:
    double accum = 0.0, gap = 0.0, cool = 0.0, activeLeft = 0.0;
};

class AutoLeveler
{
public:
    std::atomic<bool> on { false };
    std::atomic<float> targetLufs { -16.0f };
    std::atomic<float> maxGainDb { 9.0f };
    std::atomic<float> gainDbNow { 0.0f };       // for the UI
    std::atomic<float> voicedLufs { -70.0f };    // loudness of your voice (voiced blocks only)

    void prepare (double sampleRate);
    // the mic strip (post fader), one callback block. Returns the linear gain the mic's B1 send should have at the END of this block.
    float process (const float* l, const float* r, int n);
    void reset();
private:
    double sr = 48000.0;
    Loudness::KWeight kw[2];
    int blockLen = 4800, fill = 0;
    double sum = 0.0, floorDb = -70.0, dbNow = 0.0;
    float blockPeak = 0.0f, peakHoldDb = -100.0f;
    double voicedRing[30] {}; int ringCount = 0, ringPos = 0;
};

struct CoachHint
{
    enum Kind { None = 0, ClipInput, ClipChain, TooQuiet, NumKinds };
    enum Fix  { NoFix = 0, LowerMicFader, OpenSoundSettings, AutoLevelOn, RaiseMicFader };
    int kind = None, fix = NoFix;
    juce::String text, fixLabel;
};

class LevelCoach
{
public:
    struct Inputs
    {
        int clipRawEvents = 0, clipChainEvents = 0;   // running counters from the audio thread
        float b1ShortLufs = -70.0f;
        bool talking = false, micMuted = false, autoLevelOn = false;
        float rawPeakDb = -100.0f, chainPeakDb = -100.0f;
    };
    double minRepeatMs = 60000.0;     // the same hint never twice within a minute
    double quietNeedMs = 8000.0;      // talking this long below the threshold before saying so
    float quietLufs = -30.0f;
    // call ~10-30x a second. Returns a hint when one should appear now, else kind == None.
    CoachHint update (double nowMs, const Inputs&);
    void reset();
private:
    double lastMs = -1.0, lastShown[CoachHint::NumKinds] {}, quietAccum = 0.0;
    bool shownOnce[CoachHint::NumKinds] {};
    int seenRaw = 0, seenChain = 0;
};

class MicSafety
{
public:
    std::atomic<bool> warnMuted { true };      // "you're talking while muted"
    std::atomic<bool> coach { true };          // clip / too-quiet hints
    std::atomic<bool> mutedTone { false };     // also a soft tone on A1 (only you hear it)
    AutoLeveler level;

    // audio thread: raw input peak (before any processing), post-chain peak, and whether the mic can't reach Discord right now
    void feedMic (float rawPeak, float chainPeak, int n, double sampleRate, bool micClosed);

    // for the UI
    std::atomic<int> mutedEvents { 0 };        // warnings raised (rate limited)
    std::atomic<bool> talkingMuted { false };  // talking right now while closed (pulsing key)
    std::atomic<bool> talking { false };       // raw input above the voice threshold in the last ~0.6 s
    std::atomic<int> clipRawEvents { 0 }, clipChainEvents { 0 };
    std::atomic<float> rawPeakDb { -100.0f }, chainPeakDb { -100.0f };   // slow-decaying peaks
    std::atomic<float> mutedThresholdDb { -38.0f };
    std::atomic<double> mutedCooldownSec { 20.0 };

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);
    void prepare (double sr) { level.prepare (sr); }
    void resetDetectors() { muted.reset(); }

private:
    MutedTalkDetector muted;
    double clipRawCool = 0.0, clipChainCool = 0.0, talkLeft = 0.0;
};
