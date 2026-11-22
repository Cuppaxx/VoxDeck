#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <map>
#include <set>

// PAD LOUDNESS NORMALIZE.
// Every pad's file is analysed once in the background (BS.1770-4 integrated loudness + 4x true peak). The result is cached
// (keyed by path + size + modification time, saved in session.xml) and turned into a gain toward a target loudness, applied
// on top of the pad's own volume. The gain never lets the true peak go above the ceiling, so normalised pads never clip.
namespace Loudness
{
    struct Result
    {
        bool ok = false;
        float lufs = -70.0f;         // integrated loudness
        float truePeakDb = -100.0f;  // dBTP
        double seconds = 0.0;
    };

    // K-weighting (BS.1770 stage 1 shelf + stage 2 high-pass) for any sample rate.
    class KWeight
    {
    public:
        void prepare (double sampleRate);
        void reset();
        float process (float x)
        {
            double y = x;
            for (int s = 0; s < 2; ++s)
            {
                const double out = c[s].b0 * y + z1[s];
                z1[s] = c[s].b1 * y - c[s].a1 * out + z2[s];
                z2[s] = c[s].b2 * y - c[s].a2 * out;
                y = out;
            }
            return (float) y;
        }
    private:
        struct Coef { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; } c[2];
        double z1[2] {}, z2[2] {};
    };

    // Streams audio in (stereo) and produces integrated loudness + true peak at the end.
    class Analyser
    {
    public:
        explicit Analyser (double sampleRate);
        void feed (const float* l, const float* r, int n);
        Result finish();
    private:
        double sr;
        KWeight kl, kr;
        int subLen, subFill = 0;
        double subSum = 0.0, totalSum = 0.0; juce::int64 totalFrames = 0;
        double lastSubs[4] {}; int subsSeen = 0;
        std::vector<double> blocks;
        // true peak: 4x oversampled with a windowed sinc, delayed by 'taps' samples
        static constexpr int taps = 8;
        std::vector<float> hist[2];
        float samplePeak = 0.0f, truePeak = 0.0f;
        void processPeaks (bool flush);
        float kernel[3][2 * taps] {};
    };

    // one call for a file or reader (reads at most maxSeconds)
    Result analyse (juce::AudioFormatReader&, double maxSeconds = 180.0, const std::atomic<bool>* cancel = nullptr);
    Result analyse (const juce::File&, juce::AudioFormatManager&, double maxSeconds = 180.0, const std::atomic<bool>* cancel = nullptr);

    // gain (dB) that brings 'lufs' to 'targetLufs' without the true peak ending above 'ceilingDb'
    inline float gainDb (float lufs, float truePeakDb, float targetLufs, float ceilingDb = -1.0f, float maxBoost = 12.0f, float maxCut = -40.0f)
    {
        float g = targetLufs - lufs;
        g = juce::jmin (g, ceilingDb - truePeakDb);   // true-peak limit applies to boosts and to "cuts" alike (never above the ceiling)
        return juce::jlimit (maxCut, maxBoost, g);
    }
}

class PadNormalizer : private juce::Thread
{
public:
    struct Entry { bool ok = false; float lufs = -70.0f, tp = -100.0f; juce::int64 size = 0, mtime = 0; };

    PadNormalizer();
    ~PadNormalizer() override;

    // message thread
    void setWanted (const std::vector<juce::File>& files, bool analyse = true);   // the pads' files: queues the ones without a valid entry
    bool lookup (const juce::File&, Entry& out);                     // a valid cached result (size + mtime match); else queues it
    bool peek (const juce::File&, Entry& out) const;                 // same, never queues (tooltips)
    void progress (int& done, int& total) const;                     // "analysed 212/449"
    bool busy() const;
    void clear();                                                    // forget everything (tests)

    std::atomic<int> generation { 0 };       // bumped whenever a result arrives
    std::atomic<int> decoded { 0 };          // files actually analysed (not cache hits): tests

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);

    static juce::String keyFor (const juce::File& f) { return f.getFullPathName().toLowerCase(); }

private:
    void run() override;
    void enqueue (const juce::File&);
    mutable juce::CriticalSection lock;
    std::map<juce::String, Entry> cache;
    std::set<juce::String> wanted;
    std::vector<juce::File> queue;
    std::set<juce::String> queued;
    juce::AudioFormatManager formats;
    std::atomic<bool> working { false };
};
