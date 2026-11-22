// Stem separation: HT-Demucs (ONNX) on ONNX Runtime. See Stems.h.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include "Stems.h"
#include "Playlist.h"

// the C++ API's static initialisation would call OrtGetApiBase() at startup and so load the delay-loaded DLL:
// initialise it by hand once our own onnxruntime.dll is loaded
#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#include <mutex>
#include <thread>
#include <cmath>

using namespace juce;

namespace Stems
{
    String stemName (int s)
    {
        static const char* n[] = { "drums", "bass", "other", "vocals", "instrumental" };
        return s >= 0 && s < NumStems ? n[s] : "";
    }
    String stemTitle (int s) { return stemName (s).toUpperCase(); }
    Colour stemColour (int s)
    {
        static const uint32 c[] = { 0xffc96a3d, 0xff5a7bb0, 0xff88b04b, 0xffd25f9a, 0xffb59a3c };
        return Colour (s >= 0 && s < NumStems ? c[s] : 0xff4f7d8c);
    }

    //==========================================================================
    File modelFile()
    {
        if (modelOverride != File()) return modelOverride;
        return File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("models").getChildFile (kModelFileName);
    }

    bool modelPresent()
    {
        const auto f = modelFile();
        return f.existsAsFile() && f.getSize() == kModelBytes;
    }

    namespace
    {
        // incremental SHA-256 (Windows CNG)
        struct Sha256
        {
            Sha256()
            {
                if (BCryptOpenAlgorithmProvider (&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) { alg = nullptr; return; }
                if (BCryptCreateHash (alg, &hash, nullptr, 0, nullptr, 0, 0) != 0) hash = nullptr;
            }
            ~Sha256()
            {
                if (hash != nullptr) BCryptDestroyHash (hash);
                if (alg != nullptr) BCryptCloseAlgorithmProvider (alg, 0);
            }
            bool ok() const { return hash != nullptr; }
            void add (const void* d, size_t n) { if (hash != nullptr) BCryptHashData (hash, (PUCHAR) d, (ULONG) n, 0); }
            String hex()
            {
                if (hash == nullptr) return {};
                uint8 out[32] {};
                if (BCryptFinishHash (hash, out, 32, 0) != 0) return {};
                return String::toHexString (out, 32, 0).toLowerCase();
            }
            BCRYPT_ALG_HANDLE alg = nullptr;
            BCRYPT_HASH_HANDLE hash = nullptr;
        };
    }

    String sha256OfFile (const File& f, std::function<bool (double)> progress)
    {
        FileInputStream in (f);
        if (! in.openedOk()) return {};
        Sha256 h;
        if (! h.ok()) return {};
        HeapBlock<char> buf (1 << 20);
        const auto total = jmax ((int64) 1, in.getTotalLength());
        int64 done = 0;
        for (;;)
        {
            const int n = in.read (buf, 1 << 20);
            if (n <= 0) break;
            h.add (buf, (size_t) n);
            done += n;
            if (progress && ! progress ((double) done / (double) total)) return {};
        }
        return h.hex();
    }

    //==========================================================================
    ModelDownload::ModelDownload() : Thread ("VoxDeck stem model download") {}
    ModelDownload::~ModelDownload() { *alive = false; signalThreadShouldExit(); stopThread (8000); }
    void ModelDownload::start() { if (! isThreadRunning()) startThread (Thread::Priority::low); }
    void ModelDownload::cancel() { signalThreadShouldExit(); }

    void ModelDownload::finish (bool ok, const String& err)
    {
        auto cb = onDone; auto a = alive;
        MessageManager::callAsync ([cb, a, ok, err] { if (*a && cb) cb (ok, err); });
    }

    void ModelDownload::run()
    {
        const auto target = modelFile();
        target.getParentDirectory().createDirectory();
        const auto part = target.getSiblingFile (target.getFileName() + ".part");
        part.deleteFile();
        int status = 0;
        auto in = URL (kModelUrl).createInputStream (URL::InputStreamOptions (URL::ParameterHandling::inAddress)
                                                         .withConnectionTimeoutMs (20000)
                                                         .withNumRedirectsToFollow (8)
                                                         .withExtraHeaders ("User-Agent: VoxDeck")
                                                         .withStatusCode (&status));
        if (threadShouldExit()) { finish (false, {}); return; }
        if (in == nullptr || status != 200)
        {
            finish (false, "Couldn't reach huggingface.co" + (status > 0 ? " (HTTP " + String (status) + ")" : String()) + ". Check the internet connection and try again.");
            return;
        }
        Sha256 sha;
        bool wrote = true;
        int64 done = 0;
        {
            FileOutputStream os (part);
            if (! os.openedOk()) { finish (false, "Couldn't write to " + part.getParentDirectory().getFullPathName()); return; }
            HeapBlock<char> buf (1 << 18);
            double t0 = Time::getMillisecondCounterHiRes(), lastT = t0; int64 lastBytes = 0;
            while (! threadShouldExit())
            {
                const int n = in->read (buf, 1 << 18);
                if (n <= 0) break;
                if (! os.write (buf, (size_t) n)) { wrote = false; break; }
                sha.add (buf, (size_t) n);
                done += n;
                bytesDone = done;
                progress = jlimit (0.0, 1.0, (double) done / (double) kModelBytes);
                const double now = Time::getMillisecondCounterHiRes();
                if (now - lastT > 700.0)
                {
                    const double bps = (double) (done - lastBytes) * 1000.0 / (now - lastT);
                    bytesPerSecond = bytesPerSecond.load() <= 0.0 ? bps : bytesPerSecond.load() * 0.6 + bps * 0.4;
                    lastT = now; lastBytes = done;
                }
                if (done > kModelBytes + 1024) break;   // not the file we expect
            }
            os.flush();
            if (os.getStatus().failed()) wrote = false;
        }
        in.reset();
        if (threadShouldExit()) { part.deleteFile(); finish (false, {}); return; }
        if (! wrote) { part.deleteFile(); finish (false, "Couldn't write the model to disk (is the drive full?)"); return; }
        if (done != kModelBytes) { part.deleteFile(); finish (false, "The download stopped early (" + String ((double) done / 1.0e6, 1) + " of 166 MB). Try again."); return; }
        const auto got = sha.hex();
        if (got != kModelSha256) { part.deleteFile(); finish (false, "The downloaded file didn't match the expected checksum, so VoxDeck deleted it. Try again later."); return; }
        target.deleteFile();
        if (! part.moveFileTo (target)) { part.deleteFile(); finish (false, "Couldn't move the model into " + target.getParentDirectory().getFullPathName()); return; }
        progress = 1.0;
        finish (true, {});
    }

    //==========================================================================
    // ONNX Runtime loading
    namespace
    {
        std::mutex rtLock;
        int rtState = 0;            // 0 not tried, 1 ok, 2 failed
        String rtError, rtVersion, rtPath;
        HMODULE rtModule = nullptr;
        Ort::Env* env = nullptr;   // created once, never destroyed (the DLL stays loaded until exit)

        // the delay-loaded import: a missing DLL or entry point raises an SEH exception instead of failing at startup
        const OrtApiBase* delayLoadedApiBase()
        {
            __try { return OrtGetApiBase(); }
            __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
        }

        String moduleFileName (HMODULE m)
        {
            wchar_t buf[MAX_PATH * 2] {};
            GetModuleFileNameW (m, buf, (DWORD) (sizeof (buf) / sizeof (buf[0])));
            return String (buf);
        }

        // ORT's worker threads. Fast: below normal priority. Gentle: background mode (lowest CPU priority, and low I/O and
        // memory priority too), so the audio engine and the UI always come first.
        struct LowThread { std::thread t; };
        int gentleFlag = 1, fastFlag = 0;   // what the creation-options pointer points at
        OrtCustomThreadHandle createLowThread (void* options, OrtThreadWorkerFn fn, void* param)
        {
            const bool gentle = options == nullptr || *(const int*) options != 0;
            auto* lt = new LowThread();
            lt->t = std::thread ([fn, param, gentle]
            {
                if (! gentle || ! SetThreadPriority (GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN))
                    SetThreadPriority (GetCurrentThread(), gentle ? THREAD_PRIORITY_IDLE : THREAD_PRIORITY_BELOW_NORMAL);
                fn (param);
            });
            return reinterpret_cast<OrtCustomThreadHandle> (lt);
        }
        // the calling thread runs inference too: same treatment for as long as a separation runs
        struct ScopedWorkerPriority
        {
            explicit ScopedWorkerPriority (bool gentle)
            {
                if (depth++ > 0) return;   // nested (Job -> separate -> prepare): the outermost one decides
                outer = true;
                old = GetThreadPriority (GetCurrentThread());
                if (gentle) background = SetThreadPriority (GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN) != 0;
                if (! background) SetThreadPriority (GetCurrentThread(), gentle ? THREAD_PRIORITY_IDLE : THREAD_PRIORITY_BELOW_NORMAL);
            }
            ~ScopedWorkerPriority()
            {
                --depth;
                if (! outer) return;
                if (background) SetThreadPriority (GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
                SetThreadPriority (GetCurrentThread(), old);
            }
            static inline thread_local int depth = 0;
            int old = THREAD_PRIORITY_NORMAL; bool background = false, outer = false;
        };
        void joinLowThread (OrtCustomThreadHandle h)
        {
            auto* lt = (LowThread*) h;
            if (lt == nullptr) return;
            if (lt->t.joinable()) lt->t.join();
            delete lt;
        }
    }

    int inferenceThreads (Speed s)
    {
        const int half = jlimit (1, 4, SystemStats::getNumCpus() / 2);
        return s == Speed::Gentle ? jmin (2, half) : half;
    }

    File optimizedModelFile()
    {
        const auto dir = cacheDirOverride != File() ? cacheDirOverride : modelFile().getParentDirectory();
        return dir.getChildFile (File (kModelFileName).getFileNameWithoutExtension() + ".ort-" + runtimeVersion() + ".opt.onnx");
    }

    bool runtimeAvailable (String& why)
    {
        std::lock_guard<std::mutex> g (rtLock);
        if (rtState == 1) return true;
        if (rtState == 2) { why = rtError; return false; }
        auto fail = [&why] (const String& e) { rtState = 2; rtError = e; why = e; return false; };
        const auto dir = File::getSpecialLocation (File::currentExecutableFile).getParentDirectory();
        const auto dll = dir.getChildFile ("onnxruntime.dll");
        if (! dll.existsAsFile())
            return fail ("Stem separation isn't available: onnxruntime.dll is missing from " + dir.getFullPathName() + ". Reinstall VoxDeck to get it back.");
        // by full path, so it's ours and not the older one Windows keeps in System32 for Windows ML. The altered search path
        // lets it find onnxruntime_providers_shared.dll next to it.
        rtModule = LoadLibraryExW (dll.getFullPathName().toWideCharPointer(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (rtModule == nullptr)
            return fail ("Stem separation isn't available: Windows couldn't load onnxruntime.dll (error " + String ((int) GetLastError()) + ").");
        // the delay-load import now binds to the module that's already loaded under that name - check it really is ours
        const OrtApiBase* base = delayLoadedApiBase();
        HMODULE owner = nullptr;
        if (base != nullptr)
            GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) (const void*) base, &owner);
        if (base == nullptr || owner != rtModule)
        {
            // another onnxruntime.dll was in the process first: call ours directly
            using GetBase = const OrtApiBase* (ORT_API_CALL*) ();
            auto fn = (GetBase) (void*) GetProcAddress (rtModule, "OrtGetApiBase");
            base = fn != nullptr ? fn() : nullptr;
        }
        if (base == nullptr) return fail ("Stem separation isn't available: onnxruntime.dll has no OrtGetApiBase.");
        rtVersion = String (base->GetVersionString());
        rtPath = moduleFileName (rtModule);
        if (! rtVersion.startsWith ("1.30."))
            return fail ("Stem separation isn't available: onnxruntime.dll is version " + rtVersion + ", VoxDeck needs 1.30 (" + rtPath + ").");
        const OrtApi* api = base->GetApi (ORT_API_VERSION);
        if (api == nullptr) return fail ("Stem separation isn't available: onnxruntime.dll " + rtVersion + " doesn't offer API version " + String (ORT_API_VERSION) + ".");
        Ort::InitApi (api);
        try { env = new Ort::Env (ORT_LOGGING_LEVEL_ERROR, "VoxDeck"); }
        catch (const std::exception& e) { return fail ("Stem separation isn't available: ONNX Runtime didn't start (" + String (e.what()) + ")."); }
        rtState = 1;
        return true;
    }
    String runtimeVersion() { std::lock_guard<std::mutex> g (rtLock); return rtVersion; }
    String runtimePath()    { std::lock_guard<std::mutex> g (rtLock); return rtPath; }

    //==========================================================================
    // Resampling: windowed sinc (Kaiser, beta 9), 24 zero crossings, kernel tabulated and linearly interpolated.
    namespace
    {
        double besselI0 (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; if (term < 1.0e-12 * sum) break; }
            return sum;
        }
    }

    AudioBuffer<float> resample (const AudioBuffer<float>& in, double inRate, double outRate)
    {
        const int nIn = in.getNumSamples(), chans = in.getNumChannels();
        if (std::abs (inRate - outRate) < 1.0e-6 || nIn == 0) return in;
        const double ratio = outRate / inRate;                   // output samples per input sample
        const int nOut = (int) std::llround ((double) nIn * ratio);
        const double fc = jmin (1.0, ratio) * 0.92;              // cutoff, relative to the input's Nyquist (20.3 kHz at 44.1)
        constexpr int zeroCrossings = 32;
        const double halfWidth = zeroCrossings / fc;             // in input samples
        constexpr int tableRes = 512;                            // kernel points per input sample
        const int tableLen = (int) std::ceil (halfWidth * tableRes) + 2;
        std::vector<float> table ((size_t) tableLen);
        const double beta = 9.0, i0b = besselI0 (beta);
        for (int i = 0; i < tableLen; ++i)
        {
            const double u = (double) i / tableRes;
            if (u >= halfWidth) { table[(size_t) i] = 0.0f; continue; }
            const double z = fc * u;
            const double sinc = z < 1.0e-9 ? 1.0 : std::sin (MathConstants<double>::pi * z) / (MathConstants<double>::pi * z);
            const double r = u / halfWidth;
            table[(size_t) i] = (float) (fc * sinc * besselI0 (beta * std::sqrt (jmax (0.0, 1.0 - r * r))) / i0b);
        }
        auto kernel = [&] (double u) -> float
        {
            u = std::abs (u) * tableRes;
            const int i = (int) u;
            if (i + 1 >= tableLen) return 0.0f;
            const float f = (float) (u - i);
            return table[(size_t) i] + f * (table[(size_t) i + 1] - table[(size_t) i]);
        };
        AudioBuffer<float> out (chans, nOut);
        const int span = (int) std::ceil (halfWidth);
        for (int k = 0; k < nOut; ++k)
        {
            const double x = (double) k / ratio;                 // position in input samples
            const int centre = (int) std::floor (x);
            const int n0 = jmax (0, centre - span + 1), n1 = jmin (nIn - 1, centre + span);
            for (int c = 0; c < chans; ++c)
            {
                const float* s = in.getReadPointer (c);
                float acc = 0.0f;
                for (int n = n0; n <= n1; ++n) acc += s[n] * kernel (x - n);
                out.setSample (c, k, acc);
            }
        }
        return out;
    }

    bool decodeTo44k (AudioFormatManager& fm, const File& f, AudioBuffer<float>& out, String& err, double* sourceRate, std::function<bool()> cancelled)
    {
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr || r->sampleRate <= 0.0 || r->lengthInSamples <= 0) { err = "VoxDeck can't read " + f.getFileName() + " (WAV, FLAC, MP3 and OGG work)."; return false; }
        if (sourceRate != nullptr) *sourceRate = r->sampleRate;
        const double secs = (double) r->lengthInSamples / r->sampleRate;
        if (secs > 30.0 * 60.0) { err = f.getFileName() + " is " + String (secs / 60.0, 0) + " minutes long: stem separation takes songs up to 30 minutes."; return false; }
        const int n = (int) r->lengthInSamples;
        AudioBuffer<float> src (2, n);
        src.clear();
        const bool mono = r->numChannels < 2;
        for (int pos = 0; pos < n;)
        {
            if (cancelled && cancelled()) { err = {}; return false; }
            const int len = jmin (1 << 16, n - pos);
            r->read (&src, pos, len, pos, true, ! mono);
            pos += len;
        }
        if (mono) src.copyFrom (1, 0, src, 0, 0, n);
        out = std::abs (r->sampleRate - kModelRate) < 0.5 ? std::move (src) : resample (src, r->sampleRate, kModelRate);
        return true;
    }

    //==========================================================================
    void CancelToken::cancel()
    {
        flag = true;
        const ScopedLock sl (lock);
        if (running != nullptr) static_cast<Ort::RunOptions*> (running)->SetTerminate();
    }

    // ORT session options shared by the one-time optimisation and the real session
    static void baseOptions (Ort::SessionOptions& so, int threads, Speed speed)
    {
        so.SetIntraOpNumThreads (threads);
        so.SetInterOpNumThreads (1);
        so.SetExecutionMode (ExecutionMode::ORT_SEQUENTIAL);
        so.AddConfigEntry ("session.intra_op.allow_spinning", "0");   // idle workers sleep instead of burning a core
        so.AddConfigEntry ("session.inter_op.allow_spinning", "0");
        // no arena: it kept ~3x more memory committed (measured: 7.9 GB peak with it, 2.5 GB without)
        so.DisableCpuMemArena();
        so.SetCustomCreateThreadFn (createLowThread);
        so.SetCustomThreadCreationOptions (speed == Speed::Gentle ? &gentleFlag : &fastFlag);
        so.SetCustomJoinThreadFn (joinLowThread);
    }

    bool prepareOptimizedModel (Speed speed, String& err, bool* built)
    {
        if (built != nullptr) *built = false;
        String why;
        if (! runtimeAvailable (why)) { err = why; return false; }
        const auto opt = optimizedModelFile();
        if (opt.existsAsFile() && opt.getSize() > 50 * 1000 * 1000) return true;
        if (! modelFile().existsAsFile()) { err = "The stem separation model isn't downloaded yet."; return false; }
        // Graph optimisation (constant folding the fp16 weights to fp32 and so on) peaks at ~4.6 GB for a few seconds, so
        // it's done once and the result kept next to the model: later sessions load it in under a second and peak ~2.5 GB.
        ScopedWorkerPriority prio (speed == Speed::Gentle);
        const auto tmp = opt.getSiblingFile (opt.getFileName() + ".part");
        tmp.deleteFile();
        opt.getParentDirectory().createDirectory();
        try
        {
            Ort::SessionOptions so;
            baseOptions (so, 1, speed);
            so.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_ENABLE_EXTENDED);   // portable: no CPU-specific layouts
            so.SetOptimizedModelFilePath (tmp.getFullPathName().toWideCharPointer());
            Ort::Session session (*env, modelFile().getFullPathName().toWideCharPointer(), so);
        }
        catch (const std::exception& e) { tmp.deleteFile(); err = "Couldn't prepare the AI model: " + String (e.what()); return false; }
        if (! tmp.existsAsFile() || ! tmp.moveFileTo (opt)) { tmp.deleteFile(); err = "Couldn't write the prepared model to " + opt.getParentDirectory().getFullPathName(); return false; }
        if (built != nullptr) *built = true;
        return true;
    }

    bool separate (const AudioBuffer<float>& mix, const Sink& sink, std::function<void (int, int)> progress, CancelToken* cancel, RunStats& st, Speed speed)
    {
        const double t0 = Time::getMillisecondCounterHiRes();
        auto isCancelled = [cancel] { return cancel != nullptr && cancel->cancelled(); };
        String why;
        if (! runtimeAvailable (why)) { st.error = why; return false; }
        const auto model = modelFile();
        if (! model.existsAsFile()) { st.error = "The stem separation model isn't downloaded yet."; return false; }
        const int total = mix.getNumSamples();
        if (total <= 0 || mix.getNumChannels() < 2) { st.error = "Nothing to separate."; return false; }
        st.threads = inferenceThreads (speed);
        ScopedWorkerPriority prio (speed == Speed::Gentle);
        try
        {
            if (! prepareOptimizedModel (speed, st.error, &st.builtOptimizedModel)) return false;
            st.optimizeSeconds = st.builtOptimizedModel ? (Time::getMillisecondCounterHiRes() - t0) / 1000.0 : 0.0;
            if (isCancelled()) { st.cancelled = true; return false; }
            Ort::SessionOptions so;
            baseOptions (so, st.threads, speed);
            so.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_DISABLE_ALL);   // already optimised (ORT_ENABLE_EXTENDED)
            std::unique_ptr<Ort::Session> sp;
            try { sp = std::make_unique<Ort::Session> (*env, optimizedModelFile().getFullPathName().toWideCharPointer(), so); }
            catch (const std::exception&)
            {
                // a damaged cache: build it again once
                optimizedModelFile().deleteFile();
                if (! prepareOptimizedModel (speed, st.error, &st.builtOptimizedModel)) return false;
                sp = std::make_unique<Ort::Session> (*env, optimizedModelFile().getFullPathName().toWideCharPointer(), so);
            }
            auto& session = *sp;
            {
                auto info = session.GetInputTypeInfo (0).GetTensorTypeAndShapeInfo().GetShape();
                if (info.size() != 3 || info[1] != 2 || (info[2] > 0 && info[2] != kChunk))
                { st.error = "The model file has an unexpected input shape."; return false; }
            }
            st.loadSeconds = (Time::getMillisecondCounterHiRes() - t0) / 1000.0;
            if (isCancelled()) { st.cancelled = true; return false; }

            const int nChunks = jmax (1, (total + kStride - 1) / kStride);
            st.chunks = nChunks;
            if (progress) progress (0, nChunks);
            std::vector<float> window ((size_t) kChunk, 1.0f);
            for (int k = 0; k < kOverlap; ++k)
            {
                const float fade = (float) k / (float) (kOverlap - 1);   // np.linspace(0, 1, overlap)
                window[(size_t) k] = fade;
                window[(size_t) (kChunk - 1 - k)] = fade;
            }
            std::vector<float> input ((size_t) 2 * kChunk), output ((size_t) 8 * kChunk);
            AudioBuffer<float> acc (8, kChunk), block (8, kChunk);
            std::vector<float> wsum ((size_t) kChunk, 0.0f);
            acc.clear();
            auto mem = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);
            const int64_t inShape[3] = { 1, 2, kChunk };
            const int64_t outShape[4] = { 1, 4, 2, kChunk };
            const char* inNames[] = { "mix" };
            const char* outNames[] = { "stems" };

            for (int i = 0; i < nChunks; ++i)
            {
                if (isCancelled()) { st.cancelled = true; return false; }
                const int start = i * kStride;
                const int end = jmin (start + kChunk, total);
                const int clen = end - start;
                for (int c = 0; c < 2; ++c)
                {
                    float* d = input.data() + (size_t) c * kChunk;
                    std::memcpy (d, mix.getReadPointer (c, start), sizeof (float) * (size_t) clen);
                    std::fill (d + clen, d + kChunk, 0.0f);
                }
                auto x = Ort::Value::CreateTensor<float> (mem, input.data(), input.size(), inShape, 3);
                auto y = Ort::Value::CreateTensor<float> (mem, output.data(), output.size(), outShape, 4);
                Ort::RunOptions ro;
                if (cancel != nullptr) { const ScopedLock sl (cancel->lock); cancel->running = &ro; }
                try { session.Run (ro, inNames, &x, 1, outNames, &y, 1); }
                catch (...)
                {
                    if (cancel != nullptr) { const ScopedLock sl (cancel->lock); cancel->running = nullptr; }
                    if (isCancelled()) { st.cancelled = true; return false; }
                    throw;
                }
                if (cancel != nullptr) { const ScopedLock sl (cancel->lock); cancel->running = nullptr; }

                // out[:, :, start:end] += stems[:, :, :clen] * w ;  weight[start:end] += w
                for (int ch = 0; ch < 8; ++ch)
                {
                    float* a = acc.getWritePointer (ch);
                    const float* s = output.data() + (size_t) ch * kChunk;
                    for (int j = 0; j < clen; ++j) a[j] += s[j] * window[(size_t) j];
                }
                for (int j = 0; j < clen; ++j) wsum[(size_t) j] += window[(size_t) j];
                // [start, start + stride) can't change any more (only the next chunk overlaps, from start + stride on)
                const int emit = i == nChunks - 1 ? clen : jmin (kStride, clen);
                for (int ch = 0; ch < 8; ++ch)
                {
                    const float* a = acc.getReadPointer (ch);
                    float* b = block.getWritePointer (ch);
                    for (int j = 0; j < emit; ++j) b[j] = a[j] / jmax (wsum[(size_t) j], 1.0e-8f);   // out /= max(weight, 1e-8)
                }
                if (sink) sink (block, (int64) start, emit);
                // slide the accumulators on by one stride
                for (int ch = 0; ch < 8; ++ch)
                {
                    float* a = acc.getWritePointer (ch);
                    std::memmove (a, a + kStride, sizeof (float) * (size_t) kOverlap);
                    std::fill (a + kOverlap, a + kChunk, 0.0f);
                }
                std::memmove (wsum.data(), wsum.data() + kStride, sizeof (float) * (size_t) kOverlap);
                std::fill (wsum.begin() + kOverlap, wsum.end(), 0.0f);
                if (progress) progress (i + 1, nChunks);
            }
        }
        catch (const std::exception& e)
        {
            if (isCancelled()) { st.cancelled = true; return false; }
            st.error = "Stem separation failed: " + String (e.what());
            return false;
        }
        st.seconds = (Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        return true;
    }

    //==========================================================================
    File stemsRoot() { return Playlist::recordingsFolder().getChildFile ("Stems"); }

    namespace
    {
        std::unique_ptr<XmlElement> readManifest (const File& dir) { return parseXML (dir.getChildFile ("stems.xml")); }
        String songName (const File& source)
        {
            auto n = File::createLegalFileName (source.getFileNameWithoutExtension()).trim();
            return n.isEmpty() ? String ("Song") : n.substring (0, 80);
        }
    }

    File folderFor (const File& source, const File& rootIn)
    {
        const auto root = rootIn != File() ? rootIn : stemsRoot();
        const auto base = songName (source);
        for (int k = 1; k < 1000; ++k)
        {
            auto dir = root.getChildFile (k == 1 ? base : base + " (" + String (k) + ")");
            if (! dir.exists()) return dir;
            auto m = readManifest (dir);
            if (m == nullptr || m->getStringAttribute ("source").equalsIgnoreCase (source.getFullPathName())) return dir;
        }
        return root.getChildFile (base + " " + String (Time::currentTimeMillis()));
    }

    bool findCached (const File& source, const File& root, Result& r)
    {
        const auto dir = folderFor (source, root);
        auto m = readManifest (dir);
        if (m == nullptr) return false;
        if (! m->getStringAttribute ("source").equalsIgnoreCase (source.getFullPathName())
            || m->getStringAttribute ("size").getLargeIntValue() != source.getSize()
            || m->getStringAttribute ("modified").getLargeIntValue() != source.getLastModificationTime().toMilliseconds())
            return false;
        Result c;
        c.folder = dir;
        int found = 0;
        for (auto* e : m->getChildWithTagNameIterator ("File"))
        {
            const int s = e->getIntAttribute ("stem", -1);
            const auto f = dir.getChildFile (e->getStringAttribute ("name"));
            if (s >= 0 && s < NumStems && f.existsAsFile()) { c.files[(size_t) s] = f; c.levelDb[(size_t) s] = (float) e->getDoubleAttribute ("levelDb", -100.0); ++found; }
        }
        for (int s = 0; s < kModelStems; ++s) if (c.files[(size_t) s] == File()) return false;   // the four must be there
        c.ok = c.cached = true;
        c.audioSeconds = m->getDoubleAttribute ("seconds");
        r = c;
        return found > 0;
    }

    //==========================================================================
    Job::Job (AudioFormatManager& fm, const File& src, int recFormat, File r, Speed s)
        : Thread ("VoxDeck stem separation"), source (src), formats (fm), format (recFormat), root (r), speed (s) {}

    Job::~Job()
    {
        *alive = false;
        token.cancel();
        stopThread (15000);
    }

    void Job::start() { if (! isThreadRunning()) startThread (Thread::Priority::low); }
    void Job::cancel() { token.cancel(); signalThreadShouldExit(); }

    void Job::run()
    {
        ScopedWorkerPriority prio (speed == Speed::Gentle);
        const double t0 = Time::getMillisecondCounterHiRes();
        Result res;
        auto deliver = [this, &res]
        {
            phase = 5;
            auto cb = onDone; auto a = alive; auto r = res;
            MessageManager::callAsync ([cb, a, r] { if (*a && cb) cb (r); });
        };
        if (findCached (source, root, res)) { progress = 1.0; deliver(); return; }

        phase = 1;
        AudioBuffer<float> mix;
        if (! decodeTo44k (formats, source, mix, res.error, nullptr, [this] { return token.cancelled(); }))
        {
            res.cancelled = token.cancelled();
            deliver();
            return;
        }
        res.audioSeconds = mix.getNumSamples() / kModelRate;
        progress = 0.03;

        // writers for the five files (stereo 44.1 kHz, the recording format)
        res.folder = folderFor (source, root);
        res.folder.createDirectory();
        res.folder.getChildFile ("stems.xml").deleteFile();   // until this run finishes, the folder isn't a valid cache
        const auto song = songName (source);
        std::array<std::unique_ptr<AudioFormatWriter>, NumStems> writers;
        auto cleanUp = [&]
        {
            for (auto& w : writers) w.reset();
            for (auto& f : res.files) if (f != File()) f.deleteFile();
            res.files = {};
            if (res.folder.isDirectory() && res.folder.getNumberOfChildFiles (File::findFilesAndDirectories) == 0) res.folder.deleteFile();
        };
        for (int s = 0; s < NumStems; ++s)
        {
            auto f = res.folder.getChildFile (song + " - " + stemName (s) + Playlist::extensionFor (format));
            f.deleteFile();
            res.files[(size_t) s] = f;
            std::unique_ptr<OutputStream> os (f.createOutputStream());
            writers[(size_t) s] = Playlist::createWriter (os, kModelRate, 2, format);
            if (writers[(size_t) s] == nullptr) { res.error = "Couldn't write to " + res.folder.getFullPathName(); cleanUp(); deliver(); return; }
        }

        phase = 2;
        AudioBuffer<float> two (2, kChunk);
        std::array<double, NumStems> energy {};
        auto addEnergy = [&] (int s, int n)
        {
            for (int c = 0; c < 2; ++c) { const float* p = two.getReadPointer (c); for (int i = 0; i < n; ++i) energy[(size_t) s] += (double) p[i] * p[i]; }
        };
        auto sink = [&] (const AudioBuffer<float>& b, int64, int n)
        {
            for (int s = 0; s < kModelStems; ++s)
            {
                two.copyFrom (0, 0, b, s * 2, 0, n);
                two.copyFrom (1, 0, b, s * 2 + 1, 0, n);
                writers[(size_t) s]->writeFromAudioSampleBuffer (two, 0, n);
                addEnergy (s, n);
            }
            // instrumental: drums + bass + other
            for (int c = 0; c < 2; ++c)
            {
                two.copyFrom (c, 0, b, c, 0, n);
                two.addFrom (c, 0, b, 2 + c, 0, n);
                two.addFrom (c, 0, b, 4 + c, 0, n);
            }
            writers[Instrumental]->writeFromAudioSampleBuffer (two, 0, n);
            addEnergy (Instrumental, n);
        };
        double firstChunkAt = 0.0;
        RunStats st;
        const bool ok = separate (mix, sink, [&] (int done, int total)
        {
            chunks = total;
            chunk = done;
            phase = 3;
            const double now = Time::getMillisecondCounterHiRes();
            if (done == 0) firstChunkAt = now;
            else secondsLeft = (now - firstChunkAt) / 1000.0 / done * (total - done) + 0.5;
            progress = 0.08 + 0.9 * (double) done / (double) jmax (1, total);
        }, &token, st, speed);
        if (! ok)
        {
            res.cancelled = st.cancelled;
            res.error = st.error;
            cleanUp();
            deliver();
            return;
        }
        phase = 4;
        for (auto& w : writers) { if (w != nullptr) w->flush(); w.reset(); }
        XmlElement m ("Stems");
        m.setAttribute ("source", source.getFullPathName());
        m.setAttribute ("size", String (source.getSize()));
        m.setAttribute ("modified", String (source.getLastModificationTime().toMilliseconds()));
        m.setAttribute ("seconds", res.audioSeconds);
        m.setAttribute ("model", kModelFileName);
        m.setAttribute ("separatedIn", st.seconds);
        const double count = jmax (1.0, 2.0 * mix.getNumSamples());
        for (int s = 0; s < NumStems; ++s)
        {
            res.levelDb[(size_t) s] = (float) Decibels::gainToDecibels (std::sqrt (energy[(size_t) s] / count), -100.0);
            auto* e = m.createNewChildElement ("File");
            e->setAttribute ("stem", s);
            e->setAttribute ("name", res.files[(size_t) s].getFileName());
            e->setAttribute ("levelDb", (double) res.levelDb[(size_t) s]);
        }
        m.writeTo (res.folder.getChildFile ("stems.xml"));
        res.ok = true;
        res.workSeconds = (Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        progress = 1.0;
        secondsLeft = 0.0;
        deliver();
    }
}
