#pragma once
#include <JuceHeader.h>
#include <array>
#include <atomic>

// Audio the engine shares with VX effects that need something other than their own input (VX Vocode's carrier):
// strip / bus taps, the transport, held Play Area notes and VX Tune's key. Light enough to include anywhere.
//
// Strip taps are written by the engine's audio callback (same thread as the FX chains) and only while some effect is
// listening. The MIC chain runs first in each block, so a tap read from the MIC chain holds the previous block: the
// carrier is one block late, the voice path itself has no added latency.
namespace vx::carriers
{
    enum Source { Sounds = 0, App1, App2, App3, Aux, Pads, Playlist, PlayArea, NumSources };
    inline juce::String sourceLabels[NumSources] { "SOUNDS strip", "DESKTOP", "DISCORD", "SPOTIFY", "AUX", "Pads", "Playlist", "Play Area" };

    struct Ring
    {
        static constexpr int size = 1 << 15, mask = size - 1;
        std::array<float, size> data {};
        std::atomic<long long> w { 0 };   // committed write position
        long long pending = 0;            // samples written but not committed (engine thread only)
    };
    inline Ring rings[NumSources];
    inline std::atomic<int> listeners[NumSources] {};

    inline bool any() noexcept
    {
        for (auto& l : listeners) if (l.load (std::memory_order_relaxed) > 0) return true;
        return false;
    }
    inline bool wanted (int s) noexcept { return listeners[s].load (std::memory_order_relaxed) > 0; }

    // engine side: write (or add) a block's mono mix, then commit once per block
    inline void write (int s, const juce::AudioBuffer<float>& b, int n, float gain = 1.0f, bool add = false) noexcept
    {
        if (! wanted (s)) return;
        auto& r = rings[s];
        const long long w = r.w.load (std::memory_order_relaxed);
        const float* l = b.getReadPointer (0);
        const float* rr = b.getReadPointer (b.getNumChannels() > 1 ? 1 : 0);
        for (int i = 0; i < n; ++i)
        {
            auto& d = r.data[(size_t) ((w + i) & Ring::mask)];
            const float v = 0.5f * (l[i] + rr[i]) * gain;
            d = add ? d + v : v;
        }
        r.pending = n;
    }
    inline void commit (int s) noexcept
    {
        auto& r = rings[s];
        if (r.pending > 0) { r.w.store (r.w.load (std::memory_order_relaxed) + r.pending, std::memory_order_release); r.pending = 0; }
    }

    // engine state for synced / keyboard-driven carriers
    inline std::atomic<bool> transportPlaying { false };
    inline std::atomic<juce::uint64> heldNotes[2] {};   // MIDI notes 0..127 held on the Play Area keyboard
    inline void noteOn (int midi) noexcept  { if (midi >= 0 && midi < 128) heldNotes[midi >> 6].fetch_or ((juce::uint64) 1 << (midi & 63)); }
    inline void noteOff (int midi) noexcept { if (midi >= 0 && midi < 128) heldNotes[midi >> 6].fetch_and (~((juce::uint64) 1 << (midi & 63))); }
    inline std::atomic<int> tuneKey { -1 }, tuneScale { -1 };   // last VX Tune's key / scale (-1: none)

    // ducking: a strip's level while an effect uses it as a carrier (1 = untouched). Index = the engine's StripId.
    inline std::atomic<float> stripDuck[8] { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    // which engine strip a source lives on (for ducking): Sounds, App1..3, Aux, and pads / playlist / Play Area are all on Sounds
    inline int stripOf (int s) noexcept { const int map[NumSources] { 1, 2, 3, 4, 5, 1, 1, 1 }; return juce::isPositiveAndBelow (s, (int) NumSources) ? map[s] : -1; }
}
