#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <memory>
#include <vector>

// FL-style playlist: tracks with audio clips on a bar/beat timeline. Clips stream from disk.
namespace Playlist
{
    struct Clip
    {
        int id = 0;
        int track = 0;
        juce::File file;
        juce::String name;
        double startBeat = 0.0;     // where it sits on the timeline
        double lengthBeats = 4.0;   // how long it plays
        double offsetSec = 0.0;     // trimmed-off start inside the file
        float gain = 1.0f;
        juce::Colour colour { 0xff4f7d8c };
        double fileSeconds = 0.0;   // full length of the source file
        // FL-style channel settings for the clip
        float pan = 0.0f;           // -1..1
        int pitchSemis = 0;         // resample: pitch follows speed (no time-stretch)
        float pitchCents = 0.0f;
        double fadeInSec = 0.0, fadeOutSec = 0.0;
        float fadeCurve = 0.5f;     // 0 = fast (log-ish), 0.5 = linear, 1 = slow (exp-ish)
        bool reverse = false, normalize = false, declick = true, loop = false, mute = false;
        float normGain = 1.0f;      // computed when normalize is switched on

        double speed() const { return std::pow (2.0, (pitchSemis + pitchCents / 100.0) / 12.0); }
        juce::File playbackFile() const;   // the reversed render when reverse is on
    };

    // Renders (once) a reversed copy of a file into the temp folder and returns it.
    juce::File reversedCopy (const juce::File&, juce::AudioFormatManager&);
    // Peak of a clip's source region, for normalize.
    float peakOf (const Clip&, juce::AudioFormatManager&);

    struct Track
    {
        juce::String name;
        bool mute = false;
        float gainDb = 0.0f;
    };

    struct Arrangement
    {
        Arrangement();
        double bpm = 140.0;
        int beatsPerBar = 4;
        std::vector<Track> tracks;
        std::vector<Clip> clips;
        double loopStart = 0.0, loopEnd = 16.0;   // beats: the region dragged on the ruler
        bool loopOn = false;
        bool loopSet = false;                     // false: LOOP repeats the whole song (FL-style); true: the dragged region
        int nextId = 1;
        static constexpr double minLoopBeats = 1.0;   // shorter "loops" are accidental ruler clicks

        double songEndBeat() const;               // end of the last clip, rounded up to a bar (4 bars when empty)
        double loopFrom() const { return loopSet ? loopStart : 0.0; }
        double loopTo() const   { return loopSet ? loopEnd : songEndBeat(); }

        double secondsPerBeat() const { return 60.0 / bpm; }
        Clip* find (int id);
        double endBeat() const;
        // makes a clip for a file at a position, reading its length; returns nullptr if unreadable
        Clip* addFile (const juce::File&, int track, double startBeat, juce::AudioFormatManager&, juce::Colour = juce::Colour (0xff4f7d8c));

        std::unique_ptr<juce::XmlElement> toXml() const;
        void fromXml (const juce::XmlElement&);
    };

    // Plays an Arrangement. Audio thread: render(). Message thread: everything else.
    class Player
    {
    public:
        Player (juce::AudioFormatManager& formats);
        ~Player();

        void prepare (double sampleRate, int blockSize);
        void render (juce::AudioBuffer<float>& out, int n);   // adds into out

        void sync (const Arrangement&);       // call after any edit
        void play();
        void stop();                          // stops and rewinds to where play started (FL behaviour)
        void pause();
        bool isPlaying() const { return playing.load(); }
        double positionBeats() const;
        void setPositionBeats (double);
        void setPatternMode (bool p) { patternMode = p; }
        bool isPatternMode() const { return patternMode.load(); }
        double startBeat() const { return playStartBeat; }
        std::atomic<bool> highQuality { false };   // windowed-sinc instead of Lagrange when a clip is resampled

    private:
        struct Stream
        {
            Clip clip;
            double srcRate = 44100.0;
            std::unique_ptr<juce::AudioFormatReaderSource> reader;
            std::unique_ptr<juce::BufferingAudioSource> buffer;
            juce::LagrangeInterpolator interp[2];
            juce::WindowedSincInterpolator sinc[2];   // high-quality resampling (Sound settings)
            juce::int64 expected = -1;   // next source frame we expect to read
            bool reversed = false;       // playing the reversed render
            juce::AudioBuffer<float> tmp;
            // the disk buffer is only ever read forward: tmp keeps the few samples the resampler looks ahead,
            // so nothing is read twice (stepping back makes BufferingAudioSource drop its cache = clicks)
            juce::int64 readPos = -1;    // the frame the disk buffer delivers next
            juce::int64 tmpStart = 0;    // source frame of tmp's first sample
            int have = 0;                // valid samples in tmp
            double srcOffset = 0.0;      // a live pitch change carries on from where the clip is (no jump, no re-read)
            double lastRatio = 0.0;
            // when the loop region cuts through this clip: a second disk buffer already reading the loop start,
            // swapped in at the wrap so the loop restarts without a gap
            std::unique_ptr<juce::AudioFormatReaderSource> reader2;
            std::unique_ptr<juce::BufferingAudioSource> buffer2;
            juce::int64 spareAt = -1;
        };
        void renderSegment (juce::AudioBuffer<float>& out, int outOffset, int n, double fromSample, bool looping, double ls, double le);
        std::unique_ptr<Stream> openStream (const Clip&, bool withSpare, double secPerBeat);   // message thread: opens the file
        void preroll (double atBeat);
        static void seek (Stream&, juce::int64 frame);    // jump: the next read starts here, resampler state cleared
        static void fill (Stream&, int need);             // tmp[0, need) = source from s.expected, reading forward only
        double renderedTo = -1.0;                         // audio thread: where the last block ended (a jump resets live offsets)

        juce::AudioFormatManager& formats;
        juce::TimeSliceThread thread { "VoxDeck playlist reader" };
        juce::SpinLock lock;
        std::vector<std::unique_ptr<Stream>> streams;
        std::vector<Track> tracks;
        double bpm = 140.0, loopStart = 0.0, loopEnd = 16.0;   // the effective region (whole song unless one was dragged)
        bool loopOn = false;
        std::atomic<bool> playing { false }, patternMode { false };
        std::atomic<double> posSamples { 0.0 };
        double playStartBeat = 0.0;
        double sr = 48000.0;
        int bs = 512;
        juce::AudioBuffer<float> work;
    };

    // Documents\VoxDeck\Recordings: every take lands here (created on first use).
    juce::File recordingsFolder();
    // "Mic take 2026-11-22 00-45-10" style names
    juce::String takeName (const juce::String& prefix);
    // Writes a finished take (Play Area recordings / grabs) in the chosen format: 0 WAV16, 1 WAV24, 2 WAV32f, 3 FLAC24.
    juce::File writeTake (const juce::String& baseName, const juce::AudioBuffer<float>&, double sampleRate, int format);

// Recording formats, one place for every writer (REC, pad recordings, Play Area renders, CLIP THAT).
// The numbers are what sessions store (older sessions: 0-3).
enum RecFormat { RecWav16 = 0, RecWav24 = 1, RecWav32f = 2, RecFlac24 = 3, RecOgg = 4 };
inline constexpr int kDefaultRecFormat = RecFlac24;   // lossless, about half the size of WAV
juce::String extensionFor (int format);               // ".flac" / ".wav" / ".ogg"
juce::String formatName (int format);
// A writer for `os` (taken over on success). channels 1 or 2.
std::unique_ptr<juce::AudioFormatWriter> createWriter (std::unique_ptr<juce::OutputStream>& os, double sampleRate, int channels, int format);
// 1 when both channels carry the same signal (a mono mic duplicated to stereo): written as mono, half the size
int channelsWorthWriting (const juce::AudioBuffer<float>&);

    // Records the (processed) mic into a WAV on a background thread while the transport runs.
    class Recorder
    {
    public:
        Recorder();
        ~Recorder();
        bool start (const juce::File&, double sampleRate, int channels = 2);   // 1 = a mono source (the mic), written mono
        void write (const juce::AudioBuffer<float>&, int n);   // audio thread
        juce::File stop();                                     // returns the finished file
        bool isRecording() const { return active.load(); }
        std::atomic<int> format { kDefaultRecFormat };   // RecFormat (FLAC 24-bit by default)
        juce::String extension() const { return extensionFor (format.load()); }
        std::atomic<double> lastSoundMs { 0.0 };   // the last block that wasn't digital silence (auto-stop)
        double seconds() const { return active.load() ? (juce::Time::getMillisecondCounterHiRes() - startedMs) / 1000.0 : 0.0; }
    private:
        juce::TimeSliceThread thread { "VoxDeck recorder" };
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
        juce::CriticalSection writerLock;
        std::atomic<bool> active { false };
        juce::File file;
        double startedMs = 0.0;
    };
}
