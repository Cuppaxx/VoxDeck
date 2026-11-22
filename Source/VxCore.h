#pragma once
#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <complex>
#include <vector>

// VoxDeck's bundled effects ("VX" suite): built-in processors with their own editors, used as FX slots like
// EffectorLite. Everything here is real-time safe: buffers are sized in prepareToPlay, processBlock never allocates,
// parameters are read from atomics once per block and smoothed. Latency is zero unless lookahead / oversampling is on.
namespace vx
{
//==============================================================================
// Registry
struct Info
{
    juce::String id;        // "eq", "comp", ... (an FX slot's kind is "vx." + id)
    juce::String name;      // "VX EQ"
    juce::String blurb;     // one line for menus / tooltips
    juce::String category;  // EQ / Dynamics / Reverb / Delay / Saturation / Pitch
};
const std::vector<Info>& catalogue();
std::unique_ptr<juce::AudioProcessor> create (const juce::String& id);   // nullptr if unknown

// Tempo for synced effects (VX Echo). The integrator can feed it from the engine's tempo; 120 until then.
inline std::atomic<double> hostBpm { 120.0 };

//==============================================================================
// Parameter helpers (real units in, nice strings out)
namespace P
{
    using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;
    juce::String hz (float v);
    juce::String db (float v, int decimals = 1);
    juce::String ms (float v);
    void freq (Layout&, const juce::String& id, const juce::String& name, float def, float lo = 20.0f, float hi = 20000.0f);
    void decibels (Layout&, const juce::String& id, const juce::String& name, float lo, float hi, float def, float centre = 1.0e9f);
    void millis (Layout&, const juce::String& id, const juce::String& name, float lo, float hi, float def, float centre);
    void percent (Layout&, const juce::String& id, const juce::String& name, float def, float lo = 0.0f, float hi = 100.0f);
    void number (Layout&, const juce::String& id, const juce::String& name, float lo, float hi, float def, float centre,
                 std::function<juce::String (float)> text, const juce::String& label = {});
    void choice (Layout&, const juce::String& id, const juce::String& name, const juce::StringArray& items, int def);
    void toggle (Layout&, const juce::String& id, const juce::String& name, bool def);
}

//==============================================================================
// Small DSP blocks

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g) { return 20.0f * std::log10 (std::max (g, 1.0e-9f)); }
inline float msCoef (float ms, double sr) { return ms <= 0.0f ? 0.0f : (float) std::exp (-1.0 / (ms * 0.001 * sr)); }

// One-pole smoother for control values (per-sample next(), or per-block skip()).
struct Smooth
{
    float cur = 0.0f, target = 0.0f, coef = 0.0f;
    void setTime (float ms, double sr) { coef = msCoef (ms, sr); }
    void reset (float v) { cur = target = v; }
    float next() { cur = target + (cur - target) * coef; return cur; }
    float skip (int n) { cur = target + (cur - target) * std::pow (coef, (float) n); return cur; }   // n steps at once
    bool settled() const { return std::abs (cur - target) < 1.0e-6f * (1.0f + std::abs (target)); }
};

// Andrew Simper's trapezoidal SVF (modulation-friendly). One coefficient set is shared by all channels.
enum class FType { Bell = 0, LowShelf, HighShelf, LowCut, HighCut, Notch, BandPass, Tilt };
struct Svf
{
    float g = 0.0f, k = 1.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    bool onePole = false, onePoleHigh = false;   // 6 dB/oct section
    float G = 0.0f;                               // one-pole gain
    bool active = false;

    static Svf make (FType, double sr, double freq, double q, double gainDb);
    static Svf onePoleLowCut (double sr, double freq);
    static Svf onePoleHighCut (double sr, double freq);
    std::complex<double> response (double freq, double sr) const;   // exact (bilinear) response for drawing
};
struct SvfState
{
    float ic1 = 0.0f, ic2 = 0.0f;
    void reset() { ic1 = ic2 = 0.0f; }
    inline float run (const Svf& c, float v0) noexcept
    {
        if (c.onePole)
        {
            const float v = (v0 - ic1) * c.G, lp = v + ic1;
            ic1 = lp + v;
            return c.onePoleHigh ? v0 - lp : lp;
        }
        const float v3 = v0 - ic2;
        const float v1 = c.a1 * ic1 + c.a2 * v3;
        const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return c.m0 * v0 + c.m1 * v1 + c.m2 * v2;
    }
};

// Butterworth cascade for cut filters: slope in dB/oct (6..48) -> up to 4 sections. Returns the section count.
int makeCut (Svf* out, bool highCut, double sr, double freq, double q, int slopeDb);

// Fixed-size ring of the latest mono samples for analysers / scopes. The audio thread writes, the UI reads a
// (possibly torn, which is fine for a display) copy of the newest n samples.
template <int N>
struct ScopeTap
{
    static_assert ((N & (N - 1)) == 0, "power of two");
    std::array<float, N> data {};
    std::atomic<int> write { 0 };
    void push (const float* l, const float* r, int n) noexcept
    {
        int w = write.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) { data[(size_t) w] = r != nullptr ? 0.5f * (l[i] + r[i]) : l[i]; w = (w + 1) & (N - 1); }
        write.store (w, std::memory_order_release);
    }
    void latest (float* dst, int n) const noexcept
    {
        int r = (write.load (std::memory_order_acquire) - n) & (N - 1);
        for (int i = 0; i < n; ++i) { dst[i] = data[(size_t) r]; r = (r + 1) & (N - 1); }
    }
};

// Lock-free single-producer / single-consumer queue of display points (levels per ~5 ms).
struct HistoryPoint { float in = -100.0f, out = -100.0f, gr = 0.0f, flag = 0.0f; };
struct HistoryFifo
{
    static constexpr int size = 2048;
    juce::AbstractFifo fifo { size };
    std::array<HistoryPoint, size> buf {};
    void push (const HistoryPoint& p) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 > 0) buf[(size_t) s1] = p;
        fifo.finishedWrite (n1);
    }
    int pull (HistoryPoint* out, int maxN) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (maxN, s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) out[i] = buf[(size_t) (s1 + i)];
        for (int i = 0; i < n2; ++i) out[n1 + i] = buf[(size_t) (s2 + i)];
        fifo.finishedRead (n1 + n2);
        return n1 + n2;
    }
};

// Accumulates per-block peaks into history points every `period` samples.
struct HistoryWriter
{
    int period = 240, count = 0;
    float in = 0.0f, out = 0.0f, gr = 0.0f, flag = 0.0f;
    void prepare (double sr) { period = juce::jmax (16, (int) (sr * 0.005)); count = 0; in = out = gr = flag = 0.0f; }
    // gr: gain reduction in dB (positive number = reduction)
    inline void add (HistoryFifo& f, float inAbs, float outAbs, float grDb, float fl) noexcept
    {
        in = std::max (in, inAbs); out = std::max (out, outAbs); gr = std::max (gr, grDb); flag = std::max (flag, fl);
        if (++count >= period)
        {
            f.push ({ gainToDb (in), gainToDb (out), gr, flag });
            count = 0; in = out = gr = flag = 0.0f;
        }
    }
};

//==============================================================================
// Base class for every VX processor: stereo in/out, an APVTS, factory presets as programs, A/B compare,
// state as XML, CPU meter, no-denormals processing.
class Processor : public juce::AudioProcessor
{
public:
    struct Preset { juce::String name; std::vector<std::pair<juce::String, float>> values; };   // real units; others -> default

    Processor (const juce::String& id, const juce::String& name, P::Layout layout);

    const juce::String getName() const override { return displayName; }
    const juce::String& vxId() const { return id; }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void prepareToPlay (double sr, int bs) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool hasEditor() const override { return true; }
    double getTailLengthSeconds() const override { return tailSeconds; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    int getNumPrograms() override { return juce::jmax (1, (int) presets.size()); }
    int getCurrentProgram() override { return juce::jmax (0, currentPreset); }
    void setCurrentProgram (int i) override { applyPreset (i); }
    const juce::String getProgramName (int i) override { return juce::isPositiveAndBelow (i, (int) presets.size()) ? presets[(size_t) i].name : juce::String(); }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    void applyPreset (int index);
    void resetToDefaults();
    float value (const juce::String& paramId) const;          // real units (message thread / tests)
    void setValue (const juce::String& paramId, float v);      // real units, notifies host
    virtual juce::String debugInfo() const { return {}; }      // tests: internal state worth logging
    virtual HistoryFifo* historyFifo() { return nullptr; }     // level / GR points (comp, gate, de-ess, limit, denoise)

    // A/B compare: two complete settings; switching stores the current one and loads the other.
    void switchAB (int slot);
    void copyAB();   // the other slot becomes a copy of the current settings
    int activeAB() const { return abActive; }

    juce::AudioProcessorValueTreeState apvts;
    std::vector<Preset> presets;
    int currentPreset = -1;
    double sampleRate = 48000.0;
    int maxBlock = 512;
    std::atomic<float> cpu { 0.0f };   // share of the block's real-time budget (peak, the UI decays it)
    float tailSeconds = 0.0f;

protected:
    // subclasses
    virtual void prepare() = 0;                               // sampleRate / maxBlock are set
    virtual void process (float* const* ch, int numCh, int n) = 0;   // numCh is 1 or 2
    virtual void onReset() {}   // audio thread: after a preset / state load, or after a non-finite block (clear filter states)
    std::atomic<float>* raw (const juce::String& paramId) const { return apvts.getRawParameterValue (paramId); }

private:
    juce::String id, displayName;
    juce::ValueTree ab[2];
    int abActive = 0;
    std::atomic<bool> pendingReset { false };
};

// shared factory functions (each in its own .cpp)
std::unique_ptr<Processor> makeEq();
double eqResponseDb (juce::AudioProcessor& vxEq, double freq);   // VX EQ's static curve incl. output gain (0 if not a VX EQ)
std::unique_ptr<Processor> makeComp();
std::unique_ptr<Processor> makeGate();
std::unique_ptr<Processor> makeDenoise();
std::unique_ptr<Processor> makeDeEss();
std::unique_ptr<Processor> makeLimit();
std::unique_ptr<Processor> makeVerb();
std::unique_ptr<Processor> makeEcho();
std::unique_ptr<Processor> makeSaturate();
std::unique_ptr<Processor> makeVoice();
std::unique_ptr<Processor> makeTune();
std::unique_ptr<Processor> makeVocode();
bool vocodeLoadFile (juce::AudioProcessor& vxVocode, const juce::File&);   // carrier = that file, playing, looped (decoded in the background)
bool vocodeLoadFileNow (juce::AudioProcessor& vxVocode, const juce::File&);  // same, decoded right here (tests)
}
