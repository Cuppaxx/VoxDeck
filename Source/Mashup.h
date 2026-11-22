#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include "Playlist.h"

// Mashup: beat-match two playlist clips. Tempo detection (onset envelope + autocorrelation / pulse-train fit),
// a pitch-keeping time stretch (phase vocoder, identity phase locking, phase reset on drum hits) with an optional
// key shift, and the render that writes the stretched copies to Recordings and lines them up on the playlist.
// Everything here is offline (message thread or a worker thread), never on the audio thread.
namespace Mashup
{
    //==========================================================================
    struct TempoInfo
    {
        bool ok = false;
        juce::String error;
        double bpm = 0.0;            // after the octave choice (80-160 BPM preferred)
        double rawBpm = 0.0;         // the strongest periodicity in 60-200 BPM, before the octave choice
        double gridPhaseSec = 0.0;   // beat grid: gridPhaseSec + k * 60 / bpm (file time)
        double firstBeatSec = 0.0;   // the first strong beat (file time)
        double downbeatSec = 0.0;    // a guess at the first bar line (the beat with the most kick under it)
        double confidence = 0.0;     // 0..1: how much the winning tempo stands out
        double periodicity = 0.0;    // (parts of the confidence) normalised autocorrelation at the beat lag
        double gridContrast = 0.0;   // onset strength on the beat grid / on average
        double analysedFrom = 0.0, analysedSec = 0.0;

        double beatPeriod() const { return bpm > 0.0 ? 60.0 / bpm : 0.5; }
        double gridBeatAtOrAfter (double t) const;   // the first grid beat >= t
    };

    // `audio` starts at file time startSec. cancel (optional) is polled.
    TempoInfo detectTempo (const juce::AudioBuffer<float>& audio, double sampleRate, double startSec = 0.0,
                           const std::atomic<bool>* cancel = nullptr);
    // Reads at most maxSeconds from fromSec.
    TempoInfo detectTempo (const juce::File&, juce::AudioFormatManager&, double fromSec = 0.0, double maxSeconds = 90.0,
                           const std::atomic<bool>* cancel = nullptr);
    // Same, cached per file (path + size + modification time + start). Thread-safe.
    TempoInfo detectTempoCached (const juce::File&, juce::AudioFormatManager&, double fromSec = 0.0,
                                 const std::atomic<bool>* cancel = nullptr);
    // octave-fold `bpm` (x2 / /2) to the value nearest `reference`
    double foldTo (double bpm, double reference);

    //==========================================================================
    // Streaming time stretch: push input, pull output. timeRatio = output length / input length
    // (0.25..4). semitones shifts the pitch (stretch by ratio * 2^(st/12), then a windowed-sinc resample).
    class Stretcher
    {
    public:
        Stretcher (int numChannels, double sampleRate, double timeRatio, double semitones = 0.0);
        ~Stretcher();

        void push (const float* const* input, int numSamples);
        void finish();                         // no more input: the rest comes out (exactly round(in * timeRatio) samples in all)
        int available() const;
        int pull (float* const* output, int maxSamples);
        juce::int64 totalOut() const { return outPulled; }

        // whole-buffer convenience (tests)
        static juce::AudioBuffer<float> process (const juce::AudioBuffer<float>&, double sampleRate, double timeRatio, double semitones = 0.0);

        int transientResets = 0;               // frames where the phases were reset on a drum hit (diagnostics)
    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
        juce::int64 outPulled = 0;
    };

    // Stretches [startSec, startSec + lenSec) of `src` into `out` (format: Playlist::RecFormat). Mono files stay mono.
    // progress(0..1) returns false to cancel. Returns false (and err) on failure / cancel; `out` is removed then.
    bool renderRegion (const juce::File& src, juce::AudioFormatManager&, double startSec, double lenSec,
                       double timeRatio, double semitones, const juce::File& out, int format,
                       const std::function<bool (double)>& progress, juce::String& err);

    //==========================================================================
    struct Song
    {
        int clipId = -1;
        juce::File file;
        juce::String name;
        juce::Colour colour { 0xff4f7d8c };
        double startSec = 0.0, lenSec = 0.0;   // the region of the file the clip plays
        double startBeat = 0.0;                // where the clip sits
        double bpm = 120.0;                    // the song's tempo (detected or typed)
        double firstBeatSec = 0.0;             // file time of the first beat to line up (inside the region)
        double semitones = 0.0;                // key shift
        float level = 1.0f;                    // clip gain on the new clip
        double ratio (double target) const { return bpm / juce::jmax (1.0, target); }   // output / input length
    };

    // The region a playlist clip plays (file time), its tempo info filled from `info` when given.
    Song songFromClip (const Playlist::Clip&, double secPerBeat);
    double firstBeatInRegion (const TempoInfo&, double regionStart, double regionLen);

    struct Settings
    {
        Song song[2];
        double targetBpm = 120.0;
        bool alignBeats = true;
        bool setProjectBpm = true;
        int format = Playlist::kDefaultRecFormat;
        juce::File outDir;                     // Documents\VoxDeck\Recordings in the app; a temp folder in tests
    };

    struct Result
    {
        bool ok = false;
        juce::String error;
        juce::File file[2];
        double firstBeatOut[2] {};             // seconds into each new file where its first beat lands
        double renderMs = 0.0;
        int newClipId[2] { -1, -1 };
        int track[2] { -1, -1 };
    };

    // Worker thread: writes the two stretched files. progress(0..1) returns false to cancel.
    Result render (const Settings&, juce::AudioFormatManager&, const std::function<bool (double)>& progress);
    // Message thread: puts the rendered files on two free tracks, first beats lined up (on a bar line when the
    // project tempo is the target), and sets the project tempo when asked. The caller pushes undo first.
    bool place (Playlist::Arrangement&, Result&, const Settings&, juce::AudioFormatManager&);

    // Test material: a drum loop (kick / snare / hats, optional swing, a bass + chord bed), stereo.
    juce::AudioBuffer<float> synthSong (double bpm, double seconds, double sampleRate, double swing = 0.0,
                                        double silentIntroSec = 0.0, int seed = 1, bool withTones = true);
    bool writeWav (const juce::File&, const juce::AudioBuffer<float>&, double sampleRate);
}
