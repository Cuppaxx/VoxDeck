#pragma once
#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <functional>

// Stem separation with HT-Demucs (Meta AI's Hybrid Transformer Demucs, MIT; the single-file 4-stem ONNX export from
// huggingface.co/StemSplitio/htdemucs-onnx) on ONNX Runtime (Microsoft, MIT, libs/onnxruntime).
//
//  - The model is never bundled: it lives in %APPDATA%\VoxDeck\models and is downloaded once, only after the user says yes
//    (ModelDownload: HTTPS, .part file, full SHA-256 check before it's renamed into place).
//  - onnxruntime.dll is delay-loaded: VoxDeck starts without it, and the feature then says it's unavailable. It is loaded by
//    full path from VoxDeck.exe's folder (Windows has an older onnxruntime.dll of its own in System32).
//  - Separation runs on a background thread with no spin-waiting. Gentle (default, live-safe): 2 inference threads in
//    Windows background mode. Fast: up to 4 (half the logical cores) at below-normal priority. See Speed.
//  - The model is graph-optimised once and cached next to it (optimizedModelFile), and ORT's memory arena is off.
//  - Output: drums / bass / other / vocals (+ instrumental = drums + bass + other), 44.1 kHz stereo, in the recording format,
//    in Documents\VoxDeck\Recordings\Stems\<song>\. A song already separated (same path, size and date) is not done again.
namespace Stems
{
    enum Stem { Drums = 0, Bass, Other, Vocals, Instrumental, NumStems };
    constexpr int kModelStems = 4;                 // what the model outputs (instrumental is summed from the first three)
    constexpr double kModelRate = 44100.0;
    constexpr int kChunk = 343980;                 // 7.8 s at 44.1 kHz: the model's fixed input length
    constexpr int kOverlap = kChunk / 4;           // as in the reference infer.py
    constexpr int kStride = kChunk - kOverlap;

    juce::String stemName (int stem);              // "drums" / "bass" / "other" / "vocals" / "instrumental"
    juce::String stemTitle (int stem);             // "DRUMS" ...
    juce::Colour stemColour (int stem);

    //==========================================================================
    // The model file
    inline constexpr const char* kModelFileName = "htdemucs_fp16weights.onnx";
    inline constexpr const char* kModelUrl = "https://huggingface.co/StemSplitio/htdemucs-onnx/resolve/main/htdemucs_fp16weights.onnx";
    inline constexpr const char* kModelSha256 = "d05c269d0178d2a72ad484b10b11dd370193fc923201c3b27a99f848745db70a";
    inline constexpr juce::int64 kModelBytes = 165612636;
    inline juce::File modelOverride;               // tests: a local copy (nothing is ever downloaded then)
    juce::File modelFile();                        // %APPDATA%\VoxDeck\models\htdemucs_fp16weights.onnx (or the override)
    bool modelPresent();                           // there and the right size (the hash was checked when it arrived)
    juce::String sha256OfFile (const juce::File&, std::function<bool (double)> progress = {});   // lower-case hex, empty on error

    // Downloads the model on its own thread after the user agreed. Writes <model>.part, checks the SHA-256, then renames.
    class ModelDownload : private juce::Thread
    {
    public:
        ModelDownload();
        ~ModelDownload() override;
        void start();
        void cancel();
        bool isRunning() const { return isThreadRunning(); }
        std::atomic<double> progress { 0.0 };      // 0..1
        std::atomic<juce::int64> bytesDone { 0 };
        std::atomic<double> bytesPerSecond { 0.0 };
        // message thread, once: ok, or why not (cancelled = empty message)
        std::function<void (bool ok, const juce::String& error)> onDone;
    private:
        void run() override;
        void finish (bool ok, const juce::String& err);
        std::shared_ptr<std::atomic<bool>> alive { std::make_shared<std::atomic<bool>> (true) };
    };

    //==========================================================================
    // ONNX Runtime: load our onnxruntime.dll (next to VoxDeck.exe), check its version. Cheap after the first call.
    bool runtimeAvailable (juce::String& why);
    juce::String runtimeVersion();                 // "1.30.0" once loaded
    juce::String runtimePath();

    // Gentle (the default, live-safe): 2 inference threads in Windows background mode (lowest CPU, I/O and memory
    // priority). Fast (when you're not live): half the logical cores (up to 4) at below-normal priority.
    enum class Speed { Gentle, Fast };
    int inferenceThreads (Speed);

    // The model, graph-optimised once (constant folding peaks at ~4.6 GB for a few seconds) and kept next to it as
    // <model>.ort-<version>.opt.onnx; every session after that loads it in under a second.
    inline juce::File cacheDirOverride;            // tests: keep it out of %APPDATA%
    juce::File optimizedModelFile();
    bool prepareOptimizedModel (Speed, juce::String& err, bool* built = nullptr);

    //==========================================================================
    // Audio helpers
    // Band-limited windowed-sinc resampler (zero delay: sample k of the output is at time k / outRate). Offline use.
    juce::AudioBuffer<float> resample (const juce::AudioBuffer<float>& in, double inRate, double outRate);
    // Decode any file the app reads into 44.1 kHz stereo (mono goes to both sides, extra channels are dropped).
    bool decodeTo44k (juce::AudioFormatManager&, const juce::File&, juce::AudioBuffer<float>& out, juce::String& err,
                      double* sourceRate = nullptr, std::function<bool()> cancelled = {});

    //==========================================================================
    // The separation itself (any thread). mix: 2 x N at 44.1 kHz. Calls sink with finished stretches of the 4 stems in
    // order (stems: 8 channels = drums L R, bass L R, other L R, vocals L R; start = sample index). progress (chunks done,
    // chunks) after the model loaded and after every chunk. Chunking and overlap-add exactly as the model's reference infer.py.
    struct RunStats
    {
        double seconds = 0.0, loadSeconds = 0.0, optimizeSeconds = 0.0;   // load includes optimize (first time only)
        int chunks = 0, threads = 0;
        bool builtOptimizedModel = false, cancelled = false;
        juce::String error;
    };
    using Sink = std::function<void (const juce::AudioBuffer<float>& stems, juce::int64 start, int numSamples)>;
    // Cancel from any thread: stops between chunks and also aborts the chunk that's running (ORT RunOptions terminate).
    class CancelToken
    {
    public:
        void cancel();
        bool cancelled() const { return flag.load(); }
    private:
        friend bool separate (const juce::AudioBuffer<float>&, const Sink&, std::function<void (int, int)>, CancelToken*, RunStats&, Speed);
        std::atomic<bool> flag { false };
        juce::CriticalSection lock;
        void* running = nullptr;   // Ort::RunOptions of the chunk in flight
    };
    bool separate (const juce::AudioBuffer<float>& mix, const Sink&, std::function<void (int done, int total)> progress, CancelToken*, RunStats&,
                   Speed = Speed::Gentle);

    //==========================================================================
    // A whole job: file in, stem files out (used by the UI on a background thread).
    struct Result
    {
        bool ok = false, cached = false, cancelled = false;
        juce::String error;
        juce::File folder;
        std::array<juce::File, NumStems> files;    // empty where a stem wasn't written
        std::array<float, NumStems> levelDb {};    // RMS of each stem (dBFS), for the panel's meters
        double audioSeconds = 0.0, workSeconds = 0.0;
    };
    juce::File stemsRoot();                        // Documents\VoxDeck\Recordings\Stems
    juce::File folderFor (const juce::File& source, const juce::File& root);   // <root>\<song name>[ (2)]: reuses the one for this file
    bool findCached (const juce::File& source, const juce::File& root, Result&);   // same path + size + date, all files there

    class Job : private juce::Thread
    {
    public:
        Job (juce::AudioFormatManager&, const juce::File& source, int recFormat, juce::File root = {}, Speed = Speed::Gentle);
        ~Job() override;
        void start();
        void cancel();
        bool isRunning() const { return isThreadRunning(); }
        const juce::File source;
        // live state for the panel (any thread writes, the message thread reads)
        std::atomic<double> progress { 0.0 };     // 0..1 over the whole job
        std::atomic<double> secondsLeft { -1.0 };
        std::atomic<int> phase { 0 };             // 0 waiting, 1 decoding, 2 loading the model, 3 separating, 4 writing, 5 done
        std::atomic<int> chunk { 0 }, chunks { 0 };
        std::function<void (const Result&)> onDone;   // message thread
    private:
        void run() override;
        juce::AudioFormatManager& formats;
        const int format;
        const juce::File root;
        const Speed speed;
        CancelToken token;
        std::shared_ptr<std::atomic<bool>> alive { std::make_shared<std::atomic<bool>> (true) };
    };
}
