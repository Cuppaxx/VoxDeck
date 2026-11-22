#pragma once
// Shared between VoxDeck (host, x64) and VoxDeckBridge32 / VoxDeckBridge64 (helper processes).
// Everything in here must have the same layout in a 32-bit and a 64-bit build: fixed-size types only, no pointers.
//
// One helper process per plugin instance:
//   shared memory  "Local\VoxDeckBr_<base>_shm"  - audio in/out (processed in place) + block size, rate, transport
//   event          "Local\VoxDeckBr_<base>_req"  - host -> helper: a block is ready (auto-reset)
//   event          "Local\VoxDeckBr_<base>_ack"  - helper -> host: the block is done   (auto-reset)
//   named pipe     "\\.\pipe\VoxDeckBr_<base>"   - non-real-time commands (load, state, parameters, editor ...)
// The host creates all of them, then starts the helper with:  --bridge <base> --parent <host pid>

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <JuceHeader.h>

namespace BridgeIpc
{
constexpr uint32_t kMagic       = 0x31424456;   // "VDB1"
constexpr int32_t  kVersion     = 1;
constexpr int      kMaxChannels = 8;
constexpr int      kMaxBlock    = 8192;

static_assert (sizeof (std::atomic<uint32_t>) == 4 && sizeof (std::atomic<int32_t>) == 4, "atomics must be plain 32-bit words");

struct Shared
{
    // ---- 8-byte fields first (same offsets on x86 and x64)
    double  sampleRate;          // host
    double  bpm;                 // host transport
    double  ppq;
    double  ppqLastBar;
    int64_t timeInSamples;
    double  processSeconds;      // helper: how long the plugin's processBlock took for the last block
    int64_t blocksProcessed;     // helper
    // ---- 4-byte fields
    uint32_t magic;
    int32_t  version;
    int32_t  numSamples;         // host: samples in this block
    int32_t  numChannels;        // host: channels filled in audio[]
    std::atomic<uint32_t> seq;       // host: bumped for every block it sends
    std::atomic<uint32_t> doneSeq;   // helper: seq of the last block it finished
    int32_t  isPlaying;
    int32_t  timeSigNum;
    int32_t  timeSigDen;
    int32_t  hasTransport;
    std::atomic<int32_t> latency;    // helper: plugin latency in samples
    int32_t  helperPid;
    int32_t  maxBlock;
    int32_t  reserved[25];
    // ---- audio, processed in place
    float audio[kMaxChannels][kMaxBlock];
};
static_assert (sizeof (Shared) == 208 + sizeof (float) * kMaxChannels * kMaxBlock, "Shared layout must match between x86 and x64");

inline juce::String shmName  (const juce::String& base) { return "Local\\VoxDeckBr_" + base + "_shm"; }
inline juce::String reqName  (const juce::String& base) { return "Local\\VoxDeckBr_" + base + "_req"; }
inline juce::String ackName  (const juce::String& base) { return "Local\\VoxDeckBr_" + base + "_ack"; }
inline juce::String pipeName (const juce::String& base) { return "\\\\.\\pipe\\VoxDeckBr_" + base; }

//==============================================================================
// Byte pipe with timeouts that also gives up at once when the other process dies (peer handle).
// On the host's message thread the waits keep handling *sent* window messages, so a helper window that
// is owned by a VoxDeck window can never deadlock against a pipe call.
class Pipe
{
public:
    Pipe() { ev = CreateEventW (nullptr, TRUE, FALSE, nullptr); }
    ~Pipe() { close(); if (ev) CloseHandle (ev); }

    bool create (const juce::String& name)   // server (host)
    {
        close();
        h = CreateNamedPipeW (name.toWideCharPointer(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                              PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 1 << 16, 1 << 16, 0, nullptr);
        server = true;
        return h != INVALID_HANDLE_VALUE;
    }

    bool waitForClient (int timeoutMs)
    {
        if (h == INVALID_HANDLE_VALUE) return false;
        OVERLAPPED o {}; o.hEvent = ev; ResetEvent (ev);
        if (ConnectNamedPipe (h, &o)) return true;
        const auto e = GetLastError();
        if (e == ERROR_PIPE_CONNECTED) return true;
        if (e != ERROR_IO_PENDING) return false;
        DWORD n = 0;
        return finish (o, n, timeoutMs);
    }

    bool open (const juce::String& name, int timeoutMs)   // client (helper)
    {
        close();
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
        for (;;)
        {
            h = CreateFileW (name.toWideCharPointer(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (h != INVALID_HANDLE_VALUE) return true;
            if (juce::Time::getMillisecondCounter() > end) return false;
            WaitNamedPipeW (name.toWideCharPointer(), 50);
        }
    }

    void close()
    {
        if (h != INVALID_HANDLE_VALUE)
        {
            CancelIo (h);
            if (server) DisconnectNamedPipe (h);
            CloseHandle (h);
        }
        h = INVALID_HANDLE_VALUE;
    }

    bool isOpen() const { return h != INVALID_HANDLE_VALUE; }

    bool readExact (void* dst, size_t size, int timeoutMs)
    {
        auto* p = (char*) dst;
        while (size > 0)
        {
            OVERLAPPED o {}; o.hEvent = ev; ResetEvent (ev);
            DWORD n = 0;
            const DWORD want = (DWORD) juce::jmin<size_t> (size, 1 << 20);
            if (! ReadFile (h, p, want, &n, &o))
            {
                if (GetLastError() != ERROR_IO_PENDING || ! finish (o, n, timeoutMs)) return false;
            }
            else if (! GetOverlappedResult (h, &o, &n, FALSE)) return false;
            if (n == 0) return false;
            p += n; size -= n;
        }
        return true;
    }

    bool writeAll (const void* src, size_t size, int timeoutMs)
    {
        auto* p = (const char*) src;
        while (size > 0)
        {
            OVERLAPPED o {}; o.hEvent = ev; ResetEvent (ev);
            DWORD n = 0;
            const DWORD want = (DWORD) juce::jmin<size_t> (size, 1 << 20);
            if (! WriteFile (h, p, want, &n, &o))
            {
                if (GetLastError() != ERROR_IO_PENDING || ! finish (o, n, timeoutMs)) return false;
            }
            else if (! GetOverlappedResult (h, &o, &n, FALSE)) return false;
            if (n == 0) return false;
            p += n; size -= n;
        }
        return true;
    }

    // frame = uint32 length + payload
    bool sendFrame (const juce::MemoryBlock& m, int timeoutMs)
    {
        const uint32_t n = (uint32_t) m.getSize();
        return writeAll (&n, 4, timeoutMs) && (n == 0 || writeAll (m.getData(), n, timeoutMs));
    }

    bool recvFrame (juce::MemoryBlock& m, int timeoutMs)
    {
        uint32_t n = 0;
        if (! readExact (&n, 4, timeoutMs) || n > (256u << 20)) return false;
        m.setSize (n, false);
        return n == 0 || readExact (m.getData(), n, timeoutMs);
    }

    HANDLE peer = nullptr;         // process handle of the other side (not owned): a wait ends as soon as it dies
    bool pumpSentMessages = false; // host message thread: keep dispatching cross-thread SendMessage calls while waiting

private:
    bool finish (OVERLAPPED& o, DWORD& n, int timeoutMs)
    {
        HANDLE hs[2] = { ev, peer };
        const DWORD nh = peer != nullptr ? 2 : 1;
        const auto start = GetTickCount64();
        for (;;)
        {
            const auto elapsed = (int) (GetTickCount64() - start);
            const DWORD left = timeoutMs < 0 ? INFINITE : (DWORD) juce::jmax (0, timeoutMs - elapsed);
            const DWORD r = pumpSentMessages ? MsgWaitForMultipleObjects (nh, hs, FALSE, left, QS_SENDMESSAGE)
                                             : WaitForMultipleObjects (nh, hs, FALSE, left);
            if (r == WAIT_OBJECT_0) return GetOverlappedResult (h, &o, &n, FALSE) != 0;
            if (pumpSentMessages && r == WAIT_OBJECT_0 + nh)
            {
                MSG msg;
                PeekMessageW (&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);   // runs pending sent messages
                continue;
            }
            // timeout, peer died, or error
            CancelIo (h);
            GetOverlappedResult (h, &o, &n, TRUE);
            return false;
        }
    }

    HANDLE h = INVALID_HANDLE_VALUE, ev = nullptr;
    bool server = false;
};

//==============================================================================
// Little helpers for building / reading messages (JUCE streams: same encoding in both bitnesses).
struct Writer
{
    juce::MemoryBlock mb;
    juce::MemoryOutputStream s { mb, false };
    Writer& str (const juce::String& v) { s.writeString (v); return *this; }
    Writer& i32 (int v) { s.writeInt (v); return *this; }
    Writer& i64 (juce::int64 v) { s.writeInt64 (v); return *this; }
    Writer& f32 (float v) { s.writeFloat (v); return *this; }
    Writer& f64 (double v) { s.writeDouble (v); return *this; }
    Writer& b (bool v) { s.writeBool (v); return *this; }
    Writer& blob (const juce::MemoryBlock& v) { s.writeInt ((int) v.getSize()); s.write (v.getData(), v.getSize()); return *this; }
    juce::MemoryBlock& done() { s.flush(); return mb; }
};

struct Reader
{
    explicit Reader (const juce::MemoryBlock& m) : s (m, false) {}
    juce::MemoryInputStream s;
    juce::String str() { return s.readString(); }
    int i32() { return s.readInt(); }
    juce::int64 i64() { return s.readInt64(); }
    float f32() { return s.readFloat(); }
    double f64() { return s.readDouble(); }
    bool b() { return s.readBool(); }
    juce::MemoryBlock blob()
    {
        const int n = s.readInt();
        juce::MemoryBlock m;
        if (n > 0 && n <= s.getNumBytesRemaining()) { m.setSize ((size_t) n); s.read (m.getData(), n); }
        return m;
    }
};
} // namespace BridgeIpc
