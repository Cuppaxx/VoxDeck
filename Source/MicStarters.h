#pragma once
#include <JuceHeader.h>
#include "FxChain.h"

// MIC STARTER PRESETS (docs/mic-presets.md): a clear, natural voice for Discord for each popular mic, built only from VoxDeck's
// own VX processors, so they work with no third-party plugins at all.
//
//   chain:  Trim + HPF (VX EQ) -> [Denoise] -> Expander (VX Gate) -> Clean-up EQ (VX EQ) -> Compressor (VX Comp)
//           -> De-esser (VX De-Ess) -> Presence EQ (VX EQ, + loudness makeup) -> [Leveler, off] -> Limiter -1 dBTP (VX Limit)
//   variants: Natural / Broadcast / Noisy room
//   calibrate(): 3 s of silence + 7 s of the user reading a sentence -> expander, compressor and de-esser thresholds,
//                loudness to -17 LUFS, extra low-mid cut for proximity boom, harshness cut, input-gain advice
//   Compare: level-matched bypass of the whole chain (hear the tone, not the volume)
//
// The wizard (and the PRESETS menu of the fst-presets branch) can use everything here. All of it runs on the message
// thread except calibrate(), which is pure offline work and may run on a background thread.
namespace MicStarters
{
    enum class Family { Dynamic, Condenser, Usb, Headset };
    enum class Variant { Natural = 0, Broadcast, NoisyRoom };
    juce::String variantName (Variant);

    struct Band { float freq, gain, q; int type; bool conditional; };   // type: 0 bell, 1 low shelf, 2 high shelf

    struct Mic
    {
        juce::String brand, model, character;   // character: one line on how the mic sounds
        Family family;
        float hpf; int hpfSlope;                 // Hz, dB/oct
        std::vector<Band> subtractive, additive; // "conditional" bands start off; calibration switches them on
        float ratio, attack, release;            // compressor starting point (Natural / Broadcast adjust it)
        float deEss; float deEssFreq;            // 0 none .. 4 firm
        int denoise;                             // 0 none, 1 light, 2 medium (Natural / Broadcast; Noisy room raises it)
        int expander;                            // 0 normal, 1 firm
        juce::String tip;                        // setup coaching for the wizard
        float lowMidNorm;                        // expected 100-250 Hz vs 250-2k energy (dB) for this mic, for boom detection
        juce::String presetName (Variant v) const { return "Starter: " + brand + " " + model + " - " + variantName (v); }
        juce::String id() const { return (brand + "-" + model).toLowerCase().retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789-+ ").replaceCharacter (' ', '-'); }
    };
    const std::vector<Mic>& mics();
    int findMic (const juce::String& brandModel);   // fuzzy, "sm7b", "Shure SM7B", "yeti" ... (-1 if none)

    //==========================================================================
    // Build the slots of a starter chain for `chain` (sample rate / block size come from it). Nothing is added yet.
    std::vector<std::shared_ptr<FxSlot>> build (FxChain& chain, int micIndex, Variant);
    // Replace the whole chain with a starter (message thread). Returns the replaced chain as XML (for undo).
    std::unique_ptr<juce::XmlElement> apply (FxChain& chain, int micIndex, Variant);

    // A starter as a .voxpreset document, the same format as the fst-presets branch's library:
    // <VoxPreset version name app created starter mic variant><MicChain><Slot kind="vx.eq" ...><State>base64</State></Slot>...
    std::unique_ptr<juce::XmlElement> toVoxPreset (int micIndex, Variant);
    // Writes every starter into `dir` ("Starter Shure SM7B - Natural.voxpreset" ...). Returns how many were written.
    int installStarters (const juce::File& dir, bool overwrite = false);

    //==========================================================================
    // Calibration
    struct Calibration
    {
        // measured
        float noiseFloorDb = -100.0f;   // dBFS RMS of the quiet part
        float speechPeakDb = -100.0f;   // sample peak while reading
        float lowMidExcessDb = 0.0f;    // proximity boom above this mic's norm
        float harshExcessDb = 0.0f;     // 2.5-5 kHz above the norm
        bool suggestNoisyRoom = false;
        juce::String gainAdvice;        // empty when the input level is fine
        // set
        float trimDb = 0.0f, expanderThreshold = -55.0f, compThreshold = -24.0f, deEssThreshold = -30.0f;
        float makeupDb = 0.0f, extraLowMidCutDb = 0.0f;
        bool harshCut = false;
        // result, measured on the user's clip after calibration
        float outLufs = -100.0f, outTruePeakDb = -100.0f, compGrMedianDb = 0.0f, deEssGrDb = 0.0f;
        bool ok = false;
        juce::StringArray report;       // plain lines for the wizard / dialog
        juce::AudioBuffer<float> before, after;   // the user's 7 s, dry and processed, loudness-matched (for playback)
    };
    // silence: ~3 s with nobody talking; speech: ~7 s reading SENTENCE. Mono or stereo, any length >= 1 s each.
    // Works on a copy of the chain (live audio is untouched); apply the result with applyCalibration().
    Calibration calibrate (FxChain& chain, const juce::AudioBuffer<float>& silence, const juce::AudioBuffer<float>& speech,
                           double sampleRate, Variant variant);
    void applyCalibration (FxChain& chain, const Calibration&);
    inline const char* sentence() { return "She sells six cheap speakers to Peter's busy podcast studio."; }

    // Records the chain's dry input (the mic) for calibration. start() arms it; the audio thread fills a preallocated
    // buffer; done() turns true when `seconds` have been captured.
    class Recorder
    {
    public:
        void start (FxChain&, double sampleRate, double seconds);
        void stop();
        bool done() const { return written.load() >= target; }
        float progress() const { return target > 0 ? juce::jlimit (0.0f, 1.0f, (float) written.load() / (float) target) : 0.0f; }
        float level() const { return peak.exchange (0.0f); }
        juce::AudioBuffer<float> take (int fromSample, int numSamples) const;
        double sampleRate = 48000.0;
        void push (const juce::AudioBuffer<float>&, int n);   // audio thread (via the chain observer)
    private:
        juce::AudioBuffer<float> buf;
        std::atomic<int> written { 0 };
        int target = 0;
        mutable std::atomic<float> peak { 0.0f };
        FxChain* chain = nullptr;
    };

    //==========================================================================
    // Level-matched Compare for a chain: while `bypassed`, the output is the chain's own input with a gain that matches the
    // processed loudness (K-weighted, followed over the last few seconds of speech). 30 ms crossfades.
    struct Compare
    {
        virtual ~Compare() = default;
        virtual void setBypassed (bool) = 0;
        virtual bool isBypassed() const = 0;
        virtual float matchGainDb() const = 0;
    };
    Compare& compareFor (FxChain&);   // created on first use, lives as long as the program (attach once per chain)

    //==========================================================================
    // Measurement helpers (tests, calibration)
    float integratedLufs (const juce::AudioBuffer<float>&, double sampleRate);           // BS.1770 (K-weighting, gated)
    float shortTermLufsMedian (const juce::AudioBuffer<float>&, double sampleRate, float gateLufs = -45.0f);
    float truePeakDb (const juce::AudioBuffer<float>&, double sampleRate);               // 4x oversampled
}
