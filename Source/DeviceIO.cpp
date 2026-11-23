#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include "DeviceIO.h"
#include <avrt.h>
#include <timeapi.h>
#pragma comment (lib, "avrt.lib")
#pragma comment (lib, "winmm.lib")

//==============================================================================
void RtThread::boostCurrent (bool critical)
{
    if (! enabled.load()) return;
    DWORD task = 0;
    if (HANDLE h = AvSetMmThreadCharacteristicsW (L"Pro Audio", &task))
        AvSetMmThreadPriority (h, critical ? AVRT_PRIORITY_CRITICAL : AVRT_PRIORITY_HIGH);
    else
        SetThreadPriority (GetCurrentThread(), critical ? THREAD_PRIORITY_TIME_CRITICAL : THREAD_PRIORITY_HIGHEST);
}

void RtThread::setMessageThreadBackground (bool background)
{
    SetThreadPriority (GetCurrentThread(), background ? THREAD_PRIORITY_BELOW_NORMAL : THREAD_PRIORITY_NORMAL);
}

void RtThread::boostOncePerThread (bool critical)
{
    thread_local bool done = false;
    if (! done) { done = true; boostCurrent (critical); }
}

void RtThread::raiseProcessPriority()
{
    // Deliberately nothing: ABOVE_NORMAL for the whole process lifted the UI above games and caused micro-stutters.
    // Only the audio threads are raised (MMCSS, per thread).
}
static juce::AudioIODeviceType* createTypeByName (const juce::String& typeName)
{
    using M = juce::WASAPIDeviceMode;
    if (typeName.containsIgnoreCase ("low latency")) return juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (M::sharedLowLatency);
    if (typeName.containsIgnoreCase ("exclusive"))   return juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (M::exclusive);
    return juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (M::shared);
}

static double pickRate (juce::AudioIODevice& d, double wanted)
{
    auto rates = d.getAvailableSampleRates();
    if (rates.contains (wanted) || rates.isEmpty()) return wanted;
    return rates.getLast();
}

//==============================================================================
bool CallbackClock::onCallback (double now, int n, double sr)
{
    const double period = n / juce::jmax (1.0, sr);
    bool missed = false;
    if (anchor <= 0.0) { anchor = now; samples = 0.0; highRun = 0; }
    else
    {
        const int w = written.load();
        ring[w % ringSize] = (float) ((now - last) * 1000.0);
        written = w + 1;
        const double lag = now - (anchor + samples / sr);
        if (lag > 2.5 * period) { missed = true; anchor = now; samples = 0.0; highRun = 0; }        // fell far behind at once
        else if (lag > 0.9 * period)
        {
            if (++highRun >= 8) { missed = true; anchor = now; samples = 0.0; highRun = 0; }      // stayed a buffer behind: one was skipped
        }
        else
        {
            highRun = 0;
            if (lag < -1.0 * period) { anchor = now; samples = 0.0; }                              // early: restart or clock jump
            else anchor += lag * 0.002;                                                             // follow slow PC-vs-device clock drift
        }
    }
    last = now;
    samples += n;
    return missed;
}

CallbackClock::Stats CallbackClock::stats() const
{
    Stats s;
    const int w = written.load();
    const int cnt = juce::jmin (w, ringSize);
    if (cnt < 2) return s;
    std::vector<float> v ((size_t) cnt);
    for (int i = 0; i < cnt; ++i) v[(size_t) i] = ring[(w - 1 - i + ringSize * 4) % ringSize];
    std::sort (v.begin(), v.end());
    double sum = 0; for (auto x : v) sum += x;
    s.minMs = v.front(); s.maxMs = v.back(); s.avgMs = (float) (sum / cnt);
    s.p99Ms = v[(size_t) juce::jmin (cnt - 1, (int) std::floor (cnt * 0.99))];
    s.count = cnt;
    return s;
}

//==============================================================================
DriftFifo::DriftFifo (int capacityFrames) : fifo (capacityFrames), buf (2, capacityFrames) {}

void DriftFifo::reset()
{
    fifo.reset();
    needsReset.store (true);
}

void DriftFifo::push (const float* l, const float* r, int n)
{
    producerBlock.store (n);
    lastPushMs = juce::Time::getMillisecondCounterHiRes();
    {
        const double pr = producerRate.load(), cr = consumerRateSeen.load();
        if (cr > 0.0 && pr > cr * 1.05)
        {
            if (aaFor != cr)
            {
                // four biquads = 8th-order Butterworth
                const double qs[] = { 0.5098, 0.6013, 0.9000, 2.5629 };
                for (auto& ch : aa)
                    for (int s = 0; s < 4; ++s) { ch[s].setCoefficients (juce::IIRCoefficients::makeLowPass (pr, 0.45 * cr, qs[s])); ch[s].reset(); }
                aaFor = cr;
            }
            if (aaScratchSize < n) { aaScratch.realloc ((size_t) n * 2); aaScratchSize = n; }   // once, at the first big block
            float* fl = aaScratch.get();
            float* fr = aaScratch.get() + aaScratchSize;
            std::memcpy (fl, l, sizeof (float) * (size_t) n);
            std::memcpy (fr, r, sizeof (float) * (size_t) n);
            for (int s = 0; s < 4; ++s) { aa[0][s].processSamples (fl, n); aa[1][s].processSamples (fr, n); }
            l = fl; r = fr;
        }
    }
    n = juce::jmin (n, fifo.getFreeSpace());
    if (n <= 0) return;
    int s1, n1, s2, n2;
    fifo.prepareToWrite (n, s1, n1, s2, n2);
    if (n1 > 0) { buf.copyFrom (0, s1, l, n1); buf.copyFrom (1, s1, r, n1); }
    if (n2 > 0) { buf.copyFrom (0, s2, l + n1, n2); buf.copyFrom (1, s2, r + n1, n2); }
    fifo.finishedWrite (n1 + n2);
}

bool DriftFifo::pull (float* l, float* r, int n, double consumerRate)
{
    if (needsReset.exchange (false))
    {
        interpL.reset(); interpR.reset();
        priming = true; smoothedErr = 0.0; integral = 0.0;
        margin = kMinMargin; calmPulls = 0; everRan = false; pulledSinceReset = 0;
    }

    consumerRateSeen.store (consumerRate);
    const double nominal = producerRate.load() / juce::jmax (1.0, consumerRate);
    // Adaptive depth: just enough for one consumer block, one producer block and a small safety margin.
    // The margin grows only when we actually run dry, and creeps back down after a long calm stretch.
    // Floor: at least two of the larger block, so a late wake-up on either side doesn't run us dry under load.
    const int bigger = juce::jmax ((int) std::ceil (n * nominal), producerBlock.load());
    // ...and a head start that scales with the block, so big ASIO buffers don't have to learn it the hard way under load
    const int target = juce::jmax ((int) std::ceil (n * nominal) + producerBlock.load(), 2 * bigger) + juce::jmax (margin, bigger / 2 + 192) + safeMargin.load();
    lastTarget = target;
    const int avail = fifo.getNumReady();

    // a dropout fades out from the last sample over ~1.5 ms instead of stepping to zero (a soft dip, not a click)
    auto silence = [&]
    {
        const int f = juce::jmin (n, 64);
        for (int i = 0; i < f; ++i) { const float g = 1.0f - (float) (i + 1) / (float) f; l[i] = lastL * g; r[i] = lastR * g; }
        if (n > f) { juce::FloatVectorOperations::clear (l + f, n - f); juce::FloatVectorOperations::clear (r + f, n - f); }
        lastL = lastR = 0.0f;
    };

    if (priming)
    {
        if (avail < target) { silence(); return false; }
        if (everRan) fadeIn = 256;   // coming back from a dropout: fade in
        priming = false;
        everRan = true;
        smoothedErr = 0.0;
    }

    // way too much latency built up (e.g. the consumer stalled under CPU load): skip ahead, but as a soft
    // splice - the old signal's last sample decays out while the new position fades in (a hard jump was a pop)
    bool spliced = false;
    if (avail > target * 4)
    {
        fifo.finishedRead (avail - target);
        interpL.reset(); interpR.reset();
        spliced = true;
    }

    // PI control of the resampling ratio keeps the fill on target, so no steady extra latency builds up
    const double err = (double) (fifo.getNumReady() - target) / (double) target;
    smoothedErr += 0.01 * (err - smoothedErr);
    integral = juce::jlimit (-0.005, 0.005, integral + smoothedErr * 0.00002);
    const double ratio = nominal * (1.0 + juce::jlimit (-0.01, 0.01, smoothedErr * 0.004 + integral));

    const int need = (int) std::ceil (n * ratio) + 6;
    if (fifo.getNumReady() < need)
    {
        silence(); priming = true;
        // count it as this bridge's dropout only after start-up settling, and only if the producer was still
        // delivering: when the main device itself stalls, that's counted once, on MAIN, not again on every bridge
        const double producerBlockMs = producerBlock.load() * 1000.0 / juce::jmax (1.0, producerRate.load());
        const bool producerStalled = juce::Time::getMillisecondCounterHiRes() - lastPushMs.load() > juce::jmax (30.0, 3.0 * producerBlockMs);
        if (pulledSinceReset > (juce::int64) (consumerRate * 5.0) && ! producerStalled) ++underruns;
        if (everRan) margin = juce::jmin (kMaxMargin, margin + margin / 2 + 64);   // ran dry: give it more room
        calmPulls = 0;
        return false;
    }
    if (++calmPulls > (int) (consumerRate * 60.0 / juce::jmax (1, n)) && margin > kMinMargin)
    {
        margin = juce::jmax (kMinMargin, margin - 32);   // a full minute without a dropout: tighten up again, slowly
        calmPulls = 0;
    }

    if (tmpSize < need) { tmpL.realloc ((size_t) need * 2); tmpR.realloc ((size_t) need * 2); tmpSize = need * 2; }

    int s1, n1, s2, n2;
    fifo.prepareToRead (need, s1, n1, s2, n2);
    std::memcpy (tmpL.get(),      buf.getReadPointer (0, s1), sizeof (float) * (size_t) n1);
    std::memcpy (tmpR.get(),      buf.getReadPointer (1, s1), sizeof (float) * (size_t) n1);
    if (n2 > 0)
    {
        std::memcpy (tmpL.get() + n1, buf.getReadPointer (0, s2), sizeof (float) * (size_t) n2);
        std::memcpy (tmpR.get() + n1, buf.getReadPointer (1, s2), sizeof (float) * (size_t) n2);
    }

    const int used = interpL.process (ratio, tmpL.get(), l, n);
    interpR.process (ratio, tmpR.get(), r, n);
    fifo.finishedRead (juce::jmin (used, n1 + n2));
    if (spliced)
    {
        const int f = juce::jmin (n, 128);
        for (int i = 0; i < f; ++i)
        {
            const float x = (float) i / (float) f, gIn = x * x * (3.0f - 2.0f * x);   // smoothstep
            l[i] = l[i] * gIn + lastL * (1.0f - gIn);
            r[i] = r[i] * gIn + lastR * (1.0f - gIn);
        }
        ++splices;
    }
    if (fadeIn > 0)
    {
        const int f = juce::jmin (n, fadeIn);
        for (int i = 0; i < f; ++i) { const float g = (float) (256 - fadeIn + i) / 256.0f; l[i] *= g; r[i] *= g; }
        fadeIn -= f;
    }
    lastL = l[n - 1]; lastR = r[n - 1];
    pulledSinceReset += n;
    return true;
}

// Open a bridged device, falling back gracefully: requested buffer -> device default -> plain shared mode.
// (Some devices refuse a second low-latency stream, or small periods altogether.)
static std::unique_ptr<juce::AudioIODevice> openWithFallback (juce::OwnedArray<juce::AudioIODeviceType>& types, const juce::String& typeName,
                                                              const juce::String& deviceName, bool input, double sr, int bufferSize, juce::String& err)
{
    struct Attempt { juce::String type; int buffer; };
    const Attempt attempts[] = { { typeName, bufferSize }, { typeName, 0 }, { "Windows Audio", 0 } };
    for (auto& a : attempts)
    {
        types.clear();
        types.add (createTypeByName (a.type));
        auto* t = types[0];
        t->scanForDevices();
        std::unique_ptr<juce::AudioIODevice> d (input ? t->createDevice ({}, deviceName) : t->createDevice (deviceName, {}));
        if (d == nullptr) { err = "Can't find " + juce::String (input ? "input" : "output") + " device: " + deviceName; continue; }
        juce::BigInteger ch; ch.setRange (0, 2, true);
        err = input ? d->open (ch, {}, pickRate (*d, sr), a.buffer) : d->open ({}, ch, pickRate (*d, sr), a.buffer);
        if (err.isEmpty()) return d;
        err = deviceName + ": " + err;
    }
    return nullptr;
}

//==============================================================================
SecondaryOutput::SecondaryOutput() {}SecondaryOutput::~SecondaryOutput() { close(); }

juce::String SecondaryOutput::open (const juce::String& typeName, const juce::String& deviceName, double sr, int bufferSize)
{
    close();
    if (deviceName.isEmpty()) return {};
    juce::String err;
    auto d = openWithFallback (types, typeName, deviceName, false, sr, bufferSize, err);
    if (d == nullptr) return err;

    fifo.reset();
    fifo.setProducerRate (sr);
    name = deviceName;
    device = std::move (d);
    device->start (this);
    return {};
}

void SecondaryOutput::close()
{
    if (device != nullptr) { device->stop(); device->close(); device.reset(); }
    name = {};
}

void SecondaryOutput::audioDeviceAboutToStart (juce::AudioIODevice* d) { rate = d->getCurrentSampleRate(); }

void SecondaryOutput::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                                        const juce::AudioIODeviceCallbackContext&)
{
    if (numOut <= 0) return;
    RtThread::boostOncePerThread (true);
    float* l = out[0];
    float* r = numOut > 1 ? out[1] : nullptr;
    if (r == nullptr)
    {
        // a 1-channel device: both sides summed (only the left was written before, so a voice panned right vanished)
        float* rs = fifo.scratch (n);   // grows once, then never allocates
        fifo.pull (l, rs, n, rate);
        for (int i = 0; i < n; ++i) l[i] = 0.5f * (l[i] + rs[i]);
    }
    else
    {
        fifo.pull (l, r, n, rate);
    }
    for (int c = 2; c < numOut; ++c)
        if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
}

//==============================================================================
SecondaryInput::SecondaryInput() {}
SecondaryInput::~SecondaryInput() { close(); }

juce::String SecondaryInput::open (const juce::String& typeName, const juce::String& deviceName, double sr, int bufferSize)
{
    close();
    if (deviceName.isEmpty()) return {};
    juce::String err;
    auto d = openWithFallback (types, typeName, deviceName, true, sr, bufferSize, err);
    if (d == nullptr) return err;

    fifo.reset();
    device = std::move (d);
    device->start (this);
    return {};
}

void SecondaryInput::close()
{
    if (device != nullptr) { device->stop(); device->close(); device.reset(); }
}

void SecondaryInput::audioDeviceAboutToStart (juce::AudioIODevice* d) { fifo.setProducerRate (d->getCurrentSampleRate()); }

void SecondaryInput::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const*, int, int n,
                                                       const juce::AudioIODeviceCallbackContext&)
{
    if (numIn <= 0 || in[0] == nullptr) return;
    RtThread::boostOncePerThread (true);
    const float* l = in[0];
    const float* r = (numIn > 1 && in[1] != nullptr) ? in[1] : in[0];
    fifo.push (l, r, n);
}

//==============================================================================
juce::StringArray LoopbackCapture::getRenderDeviceNames()
{
    std::unique_ptr<juce::AudioIODeviceType> t (createTypeByName ("Windows Audio"));
    t->scanForDevices();
    return t->getDeviceNames (false);
}

juce::String LoopbackCapture::getStatus() const
{
    const juce::ScopedLock sl (statusLock);
    return status;
}

void LoopbackCapture::start (const juce::String& renderDeviceName)
{
    stop();
    fifo.reset();
    stopFlag.store (false);
    running.store (true);
    thread = std::thread ([this, renderDeviceName] { run (renderDeviceName); });
}

void LoopbackCapture::stop()
{
    stopFlag.store (true);
    if (thread.joinable()) thread.join();
    running.store (false);
}

template <typename T> static void safeRelease (T*& p) { if (p != nullptr) { p->Release(); p = nullptr; } }

void LoopbackCapture::run (juce::String deviceName)
{
    auto setStatus = [this] (const juce::String& s) { const juce::ScopedLock sl (statusLock); status = s; };

    CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    IAudioClient* client = nullptr;
    IAudioCaptureClient* cap = nullptr;
    WAVEFORMATEX* wf = nullptr;

    auto cleanup = [&]
    {
        if (client != nullptr) client->Stop();
        safeRelease (cap); safeRelease (client); safeRelease (dev); safeRelease (en);
        if (wf != nullptr) CoTaskMemFree (wf);
        CoUninitialize();
        running.store (false);
    };

    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &en)))
    { setStatus ("No audio enumerator"); cleanup(); return; }

    if (deviceName.isEmpty())
    {
        en->GetDefaultAudioEndpoint (eRender, eConsole, &dev);
    }
    else
    {
        IMMDeviceCollection* coll = nullptr;
        if (SUCCEEDED (en->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &coll)))
        {
            UINT count = 0; coll->GetCount (&count);
            for (UINT i = 0; i < count && dev == nullptr; ++i)
            {
                IMMDevice* d = nullptr;
                if (FAILED (coll->Item (i, &d))) continue;
                IPropertyStore* props = nullptr;
                if (SUCCEEDED (d->OpenPropertyStore (STGM_READ, &props)))
                {
                    PROPVARIANT pv; PropVariantInit (&pv);
                    if (SUCCEEDED (props->GetValue (PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR
                         && juce::String (pv.pwszVal) == deviceName)
                    { dev = d; d = nullptr; }
                    PropVariantClear (&pv);
                    props->Release();
                }
                safeRelease (d);
            }
            coll->Release();
        }
    }

    if (dev == nullptr) { setStatus ("Desktop device not found"); cleanup(); return; }
    if (FAILED (dev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client)))
    { setStatus ("Can't open desktop device"); cleanup(); return; }
    client->GetMixFormat (&wf);

    bool isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        isFloat = ((WAVEFORMATEXTENSIBLE*) wf)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    const int ch = wf->nChannels;
    const int bits = wf->wBitsPerSample;

    // Event-driven where Windows supports it for loopback (Windows 10+); otherwise poll with a short wait.
    HANDLE ready = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    bool eventMode = SUCCEEDED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                                    0, 0, wf, nullptr))
                     && SUCCEEDED (client->SetEventHandle (ready));
    if (! eventMode)
    {
        safeRelease (client);
        if (FAILED (dev->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client))
            || FAILED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 200000, 0, wf, nullptr)))
        { setStatus ("Loopback init failed"); CloseHandle (ready); cleanup(); return; }
    }
    if (FAILED (client->GetService (__uuidof (IAudioCaptureClient), (void**) &cap)))
    { setStatus ("Loopback init failed"); CloseHandle (ready); cleanup(); return; }

    fifo.setProducerRate ((double) wf->nSamplesPerSec);
    client->Start();
    setStatus ("Capturing " + juce::String ((int) wf->nSamplesPerSec) + " Hz");

    RtThread::boostCurrent (false);   // MMCSS "Pro Audio", high: games can't starve the capture
    std::vector<float> L, R;
    L.reserve (96000); R.reserve (96000);   // never reallocates in the loop
    if (! eventMode) timeBeginPeriod (1);
    while (! stopFlag.load())
    {
        if (eventMode) WaitForSingleObject (ready, 20);   // wakes as soon as a packet is ready (timeout: still poll)
        else Sleep (2);
        UINT32 packet = 0;
        while (SUCCEEDED (cap->GetNextPacketSize (&packet)) && packet > 0)
        {
            BYTE* data = nullptr; UINT32 frames = 0; DWORD flags = 0;
            if (FAILED (cap->GetBuffer (&data, &frames, &flags, nullptr, nullptr))) break;
            if (frames > L.capacity()) { cap->ReleaseBuffer (frames); continue; }   // absurdly large packet: drop rather than allocate
            L.resize (frames); R.resize (frames);
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || data == nullptr)
            {
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
            }
            else if (isFloat && bits == 32)
            {
                auto* f = (const float*) data;
                for (UINT32 i = 0; i < frames; ++i) { L[i] = f[i * ch]; R[i] = f[i * ch + (ch > 1 ? 1 : 0)]; }
            }
            else if (bits == 16)
            {
                auto* s = (const int16_t*) data;
                for (UINT32 i = 0; i < frames; ++i) { L[i] = s[i * ch] / 32768.0f; R[i] = s[i * ch + (ch > 1 ? 1 : 0)] / 32768.0f; }
            }
            else if (bits == 32)
            {
                auto* s = (const int32_t*) data;
                for (UINT32 i = 0; i < frames; ++i) { L[i] = (float) (s[i * ch] / 2147483648.0); R[i] = (float) (s[i * ch + (ch > 1 ? 1 : 0)] / 2147483648.0); }
            }
            cap->ReleaseBuffer (frames);
            if (frames > 0) fifo.push (L.data(), R.data(), (int) frames);
        }
    }
    if (! eventMode) timeEndPeriod (1);
    CloseHandle (ready);
    setStatus ("Stopped");
    cleanup();
}

//==============================================================================
void SimulatedClock::start (std::function<void()> callback, int blockSize, double sampleRate)
{
    stop();
    quit = false;
    thread = std::thread ([this, callback, blockSize, sampleRate]
    {
        RtThread::boostCurrent (true);
        timeBeginPeriod (1);
        HANDLE timer = CreateWaitableTimerExW (nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        if (timer == nullptr) timer = CreateWaitableTimerW (nullptr, FALSE, nullptr);
        const double period = blockSize / sampleRate;
        LARGE_INTEGER freq, now;
        QueryPerformanceFrequency (&freq);
        QueryPerformanceCounter (&now);
        const double t0 = (double) now.QuadPart / (double) freq.QuadPart;
        long long k = 0;
        while (! quit.load())
        {
            const double deadline = t0 + (double) k * period;
            QueryPerformanceCounter (&now);
            double t = (double) now.QuadPart / (double) freq.QuadPart;
            if (deadline - t > 0.0003)
            {
                LARGE_INTEGER due; due.QuadPart = -(LONGLONG) ((deadline - t - 0.0002) * 1.0e7);
                SetWaitableTimer (timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject (timer, 50);
            }
            do { QueryPerformanceCounter (&now); t = (double) now.QuadPart / (double) freq.QuadPart; } while (t < deadline);   // last 0.2 ms: spin
            callback();
            QueryPerformanceCounter (&now);
            const double done = (double) now.QuadPart / (double) freq.QuadPart;
            const double ms = (done - deadline) * 1000.0;
            sumMs = sumMs.load() + ms;
            if (ms > worstMs.load()) worstMs = ms;
            ++blocks;
            ++k;
            // an ASIO driver needs the block back before the next period starts; later = a dropout
            if (done > t0 + (double) k * period) { ++missed; k = (long long) std::ceil ((done - t0) / period); }
        }
        CloseHandle (timer);
        timeEndPeriod (1);
    });
}

void SimulatedClock::stop()
{
    quit = true;
    if (thread.joinable()) thread.join();
}