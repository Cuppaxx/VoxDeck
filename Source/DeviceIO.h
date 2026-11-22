#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <thread>

// Real-time thread helpers (Windows MMCSS). Call from the thread itself; repeated calls are cheap no-ops.
namespace RtThread
{
    void boostCurrent (bool critical);          // "Pro Audio" task, CRITICAL (callbacks) or HIGH (capture / readers)
    void boostOncePerThread (bool critical);    // for audio callbacks: registers each driver thread the first time
    void raiseProcessPriority();                // (no-op now: a raised process class made games stutter)
    void setMessageThreadBackground (bool background);   // below-normal while another app is in front
    inline std::atomic<bool> enabled { true }; // --stresstest --no-rt: measure without any of this
}

// Tells real missed buffers from harmless callback jitter. Some drivers (the AudioBox ASIO one, for example)
// call back in bursts: two callbacks close together, then a long gap. On average they're on time and nothing is
// lost, so "gap > N periods" would count false dropouts. Instead this tracks where the stream *should* be
// (an anchor + samples delivered, slowly following clock drift) and counts a miss only when the stream stays a
// full buffer behind (a block really was skipped) or falls far behind at once.
class CallbackClock
{
public:
    void reset() { anchor = 0.0; }
    // at the start of each callback: returns true when this callback revealed a missed block
    bool onCallback (double nowSeconds, int n, double sampleRate);
    // spacing between callbacks, in ms, for the tooltip (written by the audio thread, read by the UI)
    struct Stats { float minMs = 0, avgMs = 0, maxMs = 0, p99Ms = 0; int count = 0; };
    Stats stats() const;
private:
    double anchor = 0.0, last = 0.0, samples = 0.0;
    int highRun = 0;
    static constexpr int ringSize = 2048;
    float ring[ringSize] {};
    std::atomic<int> written { 0 };
};

// Stereo single-producer / single-consumer FIFO that bridges two audio clocks.
// The consumer resamples with a ratio that is nudged by the fill level, so slow
// drift between devices never causes clicks from over/underruns.
class DriftFifo
{
public:
    explicit DriftFifo (int capacityFrames = 48000);

    void reset();
    void setProducerRate (double sr) { producerRate.store (sr); }
    void setProducerBlock (int n)    { producerBlock.store (n); }

    // producer thread
    void push (const float* l, const float* r, int n);

    // consumer thread: returns false (and writes silence) while priming/underrun
    bool pull (float* l, float* r, int n, double consumerRate);

    int getTarget() const { return lastTarget.load(); }   // frames the consumer aims to keep queued
    int getFill() const   { return fifo.getNumReady(); }
    int getUnderruns() const { return underruns.load(); }
    int getSplices() const { return splices.load(); }

private:
    juce::AbstractFifo fifo;
    juce::AudioBuffer<float> buf;
    std::atomic<double> producerRate { 48000.0 };
    std::atomic<int> producerBlock { 480 };
    std::atomic<bool> needsReset { true };

    juce::LagrangeInterpolator interpL, interpR;
    juce::HeapBlock<float> tmpL, tmpR;
    int tmpSize = 0;
    bool priming = true;
    double smoothedErr = 0.0, integral = 0.0;
    static constexpr int kMinMargin = 288, kMaxMargin = 4096;   // ~6 ms head start: under a game's load the first wake-ups are the late ones
    int margin = kMinMargin, calmPulls = 0;
    float lastL = 0.0f, lastR = 0.0f;   // last output sample: a dropout fades from here instead of jumping to 0
    int fadeIn = 0;                     // samples of fade-in left after recovering from a dropout
    juce::int64 pulledSinceReset = 0;   // start-up settling isn't counted as a dropout
    std::atomic<double> lastPushMs { 0.0 };   // when the producer last delivered (a stalled producer isn't this bridge's fault)
    juce::HeapBlock<float> monoScratch; int monoScratchSize = 0;
    // downsampling bridges (an interface at 96 / 192 kHz feeding a 48 kHz device) low-pass first so nothing folds back
    std::atomic<double> consumerRateSeen { 0.0 };
    juce::IIRFilter aa[2][4];   // [channel][stage]: 8th-order Butterworth at 0.45 x the consumer rate
    double aaFor = 0.0;
    juce::HeapBlock<float> aaScratch; int aaScratchSize = 0;
public:
    static inline std::atomic<int> safeMargin { 0 };   // extra frames for every bridge (BUFFER > Gaming / safe)
    float* scratch (int n) { if (monoScratchSize < n) { monoScratch.realloc ((size_t) n); monoScratchSize = n; } return monoScratch.get(); }
private:
    bool everRan = false;
    std::atomic<int> lastTarget { 0 }, underruns { 0 }, splices { 0 };   // splices: soft skip-aheads after a stall
};

// A device that only plays (A1/A2/B2 buses). Pulls from a DriftFifo.
class SecondaryOutput : private juce::AudioIODeviceCallback
{
public:
    SecondaryOutput();
    ~SecondaryOutput() override;

    juce::String open (const juce::String& typeName, const juce::String& deviceName, double sr, int bufferSize = 0);
    void close();
    bool isOpen() const { return device != nullptr; }
    juce::String getName() const { return name; }

    DriftFifo& getFifo() { return fifo; }

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}

    std::unique_ptr<juce::AudioIODevice> device;
    juce::OwnedArray<juce::AudioIODeviceType> types;
    DriftFifo fifo { 96000 };
    double rate = 48000.0;
    juce::String name;
};

// A device that only records (AUX strip). Pushes into a DriftFifo.
class SecondaryInput : private juce::AudioIODeviceCallback
{
public:
    SecondaryInput();
    ~SecondaryInput() override;

    juce::String open (const juce::String& typeName, const juce::String& deviceName, double sr, int bufferSize = 0);
    void close();
    bool isOpen() const { return device != nullptr; }
    DriftFifo& getFifo() { return fifo; }

private:
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const*, int, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}

    std::unique_ptr<juce::AudioIODevice> device;
    juce::OwnedArray<juce::AudioIODeviceType> types;
    DriftFifo fifo { 96000 };
};

// WASAPI loopback capture of a render (playback) device = "desktop audio".
class LoopbackCapture
{
public:
    LoopbackCapture() = default;
    ~LoopbackCapture() { stop(); }

    // empty name = current Windows default output device
    void start (const juce::String& renderDeviceName);
    void stop();
    bool isRunning() const { return running.load(); }
    juce::String getStatus() const;

    DriftFifo& getFifo() { return fifo; }

    static juce::StringArray getRenderDeviceNames();

private:
    void run (juce::String deviceName);

    std::thread thread;
    std::atomic<bool> running { false }, stopFlag { false };
    DriftFifo fifo { 96000 };
    mutable juce::CriticalSection statusLock;
    juce::String status;
};

// Test helper: drives a callback on a fixed buffer period from its own MMCSS "Pro Audio" critical thread, the way an
// ASIO driver would, and counts the blocks that weren't finished before the next deadline (= what would be xruns).
class SimulatedClock
{
public:
    ~SimulatedClock() { stop(); }
    void start (std::function<void()> callback, int blockSize, double sampleRate);
    void stop();
    std::atomic<int> blocks { 0 }, missed { 0 };
    std::atomic<double> worstMs { 0.0 }, sumMs { 0.0 };
private:
    std::thread thread;
    std::atomic<bool> quit { false };
};