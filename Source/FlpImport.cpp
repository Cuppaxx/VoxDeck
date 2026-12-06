#include "FlpImport.h"
#include <map>

namespace FlpImport
{
namespace
{
    juce::String text (const juce::uint8* d, size_t n)
    {
        if (n == 0) return {};
        size_t zeros = 0;
        for (size_t i = 0; i < n; ++i) if (d[i] == 0) ++zeros;
        juce::String s;
        if (n >= 2 && zeros >= n / 3)
            s = juce::String (juce::CharPointer_UTF16 ((const juce::CharPointer_UTF16::CharType*) d), juce::CharPointer_UTF16 ((const juce::CharPointer_UTF16::CharType*) (d + (n & ~(size_t) 1))));
        else
            s = juce::String::fromUTF8 ((const char*) d, (int) n);
        const int nul = s.indexOfChar (0);
        return (nul >= 0 ? s.substring (0, nul) : s).trim();
    }

}

juce::String eventText (const juce::uint8* d, size_t n) { return text (d, n); }

namespace
{
    // FL 26 changed event 172 (0xAC, in the fixed 4-byte DWORD range 128..191) into a varint-length data event.
    // FL 2024/2025 still write it as a plain DWORD and FL 21 and older don't write it at all. Reading an FL 26 file
    // the old way consumes 4 bytes where FL wrote 2, every later event is misaligned and the stream falls apart
    // right after the header - no channels, no inserts. (Found and verified on real FL 25.2.5 / 26.1.1 saves by the
    // PyFLP fork github.com/Meowrium/PyFLP, commits 1fee4318 + 9cae5fdf.)
    enum class Ev172 { ByVersion, Dword, Varint };

    struct StreamResult { bool complete = false; size_t stoppedAt = 0, dataEnd = 0; int flMajor = 0; };

    bool readEventStream (const juce::MemoryBlock& file, std::vector<Event>& out, juce::String& err, Ev172 mode, StreamResult& res)
    {
        auto* p = (const juce::uint8*) file.getData();
        const size_t size = file.getSize();
        if (size < 22 || std::memcmp (p, "FLhd", 4) != 0) { err = "Not an FL Studio project"; return false; }
        const auto hl = juce::ByteOrder::littleEndianInt (p + 4);
        size_t pos = 8 + hl;
        if (pos + 8 > size || std::memcmp (p + pos, "FLdt", 4) != 0) { err = "FL project data chunk missing"; return false; }
        const size_t dl = juce::ByteOrder::littleEndianInt (p + pos + 4);
        pos += 8;
        const size_t end = juce::jmin (size, pos + dl);
        res = {};
        res.dataEnd = end;
        auto readVarint = [&] (size_t& len)
        {
            len = 0; int shift = 0;
            while (pos < end)
            {
                const auto b = p[pos++];
                if (shift < 63) len |= (size_t) (b & 0x7f) << shift;
                shift += 7;
                if ((b & 0x80) == 0) return true;
            }
            return false;
        };
        bool ok = true;
        while (pos < end)
        {
            const int id = p[pos++];
            Event e { id, 0, nullptr, 0 };
            const bool varint172 = id == 172 && (mode == Ev172::Varint || (mode == Ev172::ByVersion && res.flMajor >= 26));
            if (id < 64)       { if (pos + 1 > end) { ok = false; break; } e.value = p[pos]; pos += 1; }
            else if (id < 128) { if (pos + 2 > end) { ok = false; break; } e.value = juce::ByteOrder::littleEndianShort (p + pos); pos += 2; }
            else if (id < 192 && ! varint172) { if (pos + 4 > end) { ok = false; break; } e.value = juce::ByteOrder::littleEndianInt (p + pos); pos += 4; }
            else
            {
                size_t len = 0;
                if (! readVarint (len) || len > end - pos) { ok = false; break; }
                e.data = p + pos; e.size = len; pos += len;
            }
            if (id == 199) res.flMajor = text (e.data, e.size).upToFirstOccurrenceOf (".", false, false).getIntValue();   // "26.1.4.5589" -> 26
            out.push_back (e);
        }
        res.complete = ok && pos == end;
        res.stoppedAt = pos;
        return true;
    }

    // Parse the stream; if it doesn't come out clean, try the other reading of event 172 and keep whichever is clean.
    bool parseEventsChecked (const juce::MemoryBlock& file, std::vector<Event>& out, juce::String& err, StreamResult& res)
    {
        if (! readEventStream (file, out, err, Ev172::ByVersion, res)) return false;
        if (res.complete) return true;
        for (auto alt : { Ev172::Varint, Ev172::Dword })
        {
            std::vector<Event> ev2; StreamResult r2; juce::String e2;
            if (readEventStream (file, ev2, e2, alt, r2) && r2.complete) { out.swap (ev2); res = r2; return true; }
        }
        return true;   // keep the first, partial reading; the caller reports it
    }
}

bool parseEvents (const juce::MemoryBlock& file, std::vector<Event>& out, juce::String& err)
{
    StreamResult res;
    return parseEventsChecked (file, out, err, res);
}

namespace
{
    // VST wrapper data: u32 type, then records of (u32 id, u64 size, bytes)
    std::map<int, juce::MemoryBlock> vstRecords (const juce::uint8* d, size_t n)
    {
        std::map<int, juce::MemoryBlock> r;
        size_t i = 4;
        while (i + 12 <= n)
        {
            const int id = (int) juce::ByteOrder::littleEndianInt (d + i);
            const auto sz = (size_t) juce::ByteOrder::littleEndianInt64 (d + i + 4);
            i += 12;
            if (sz > n - i) break;
            r[id] = juce::MemoryBlock (d + i, sz);
            i += sz;
        }
        return r;
    }

    juce::String recText (const std::map<int, juce::MemoryBlock>& r, int id)
    {
        auto it = r.find (id);
        return it == r.end() ? juce::String() : text ((const juce::uint8*) it->second.getData(), it->second.getSize());
    }

}

void fillVst (Slot& s, const juce::uint8* d, size_t n)
{
    auto r = vstRecords (d, n);
    s.vstName = recText (r, 54);
    s.vstPath = recText (r, 55);
    s.vendor  = recText (r, 56);
    s.isVst3  = r.count (52) > 0;
    auto st = r.find (53);
    if (st == r.end()) return;
    auto* b = (const juce::uint8*) st->second.getData();
    const size_t bn = st->second.getSize();
    if (s.isVst3)
    {
        // FL VST3 state: 80-byte header, then (u32 id, u64 size) records; 3 = component, 2 = controller
        size_t i = 80;
        while (i + 12 <= bn)
        {
            const int id = (int) juce::ByteOrder::littleEndianInt (b + i);
            const auto sz = (size_t) juce::ByteOrder::littleEndianInt64 (b + i + 4);
            i += 12;
            if (sz > bn - i) break;
            if (id == 3) s.vst3Component = juce::MemoryBlock (b + i, sz);
            if (id == 2) s.vst3Controller = juce::MemoryBlock (b + i, sz);
            i += sz;
        }
    }
    else
    {
        s.vst2Blob = st->second;
    }
}

namespace
{
    juce::File flInstallDir()
    {
        juce::File base ("C:\\Program Files\\Image-Line");
        juce::File best;
        for (const auto& e : juce::RangedDirectoryIterator (base, false, "FL Studio*", juce::File::findDirectories))
            if (e.getFile().getChildFile ("Data").isDirectory() && e.getFile().getFileName() > best.getFileName())
                best = e.getFile();
        return best;
    }

    juce::File resolve (juce::String raw)
    {
        auto docs = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        raw = raw.replace ("%FLStudioFactoryData%", flInstallDir().getFullPathName(), true)
                 .replace ("%FLStudioUserData%", docs.getChildFile ("Image-Line\\FL Studio").getFullPathName(), true)
                 .replace ("%USERPROFILE%", juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName(), true);
        if (! juce::File::isAbsolutePath (raw)) return {};
        return juce::File (raw);
    }
}

float faderToDb (float pos)
{
    // FL's mixer fader: 80% = 0 dB, 100% = +5.6 dB, silent at 0. A power curve through those
    // two points (exponent ~2.89 on amplitude) is a close approximation of FL's taper.
    if (pos <= 0.0001f) return -60.0f;
    const float exponent = 5.6f / (20.0f * std::log10 (1.25f));
    return juce::jmax (-60.0f, exponent * 20.0f * std::log10 (pos / 0.8f));
}

std::vector<MixerParam> mixerParams (const juce::uint8* d, size_t n)
{
    std::vector<MixerParam> r;
    for (size_t k = 0; k + 12 <= n; k += 12)
    {
        MixerParam m;
        m.pid = d[k + 4];
        const int cd = juce::ByteOrder::littleEndianShort (d + k + 6);
        m.value = (int) juce::ByteOrder::littleEndianInt (d + k + 8);
        m.insert = (cd >> 6) & 0x7f;
        m.slot = cd & 0x3f;
        r.push_back (m);
    }
    return r;
}

float volumeToFader (int rawVolume)
{
    // 12800 is FL's default insert volume = 0 dB = fader position 0.8, so the raw range is 0..16000 for 0..1.
    return juce::jlimit (0.0f, 1.0f, (float) rawVolume / 16000.0f);
}

bool applyVst2Chunk (juce::AudioProcessor& p, const juce::MemoryBlock& blob)
{
    auto* b = (const juce::uint8*) blob.getData();
    if (blob.getSize() < 21 || (int) juce::ByteOrder::littleEndianInt (b) != -9) return false;
    const auto size = (size_t) juce::ByteOrder::littleEndianInt (b + 9);
    if (size == 0 || 21 + size > blob.getSize()) return false;

    juce::MemoryBlock cur;
    p.getStateInformation (cur);
    auto* c = (const char*) cur.getData();
    if (cur.getSize() < 60 || std::memcmp (c, "CcnK", 4) != 0) return false;
    const bool bank = std::memcmp (c + 8, "FBCh", 4) == 0;
    const bool prog = std::memcmp (c + 8, "FPCh", 4) == 0;
    if (! bank && ! prog) return false;
    const size_t hdr = bank ? 160 : 60;
    if (cur.getSize() < hdr) return false;

    juce::MemoryBlock out (cur.getData(), hdr);
    out.append (b + 21, size);
    auto* o = (juce::uint8*) out.getData();
    const auto total = (juce::uint32) (out.getSize() - 8);
    o[4] = (juce::uint8) (total >> 24); o[5] = (juce::uint8) (total >> 16); o[6] = (juce::uint8) (total >> 8); o[7] = (juce::uint8) total;
    const auto cs = (juce::uint32) size;
    o[hdr - 4] = (juce::uint8) (cs >> 24); o[hdr - 3] = (juce::uint8) (cs >> 16); o[hdr - 2] = (juce::uint8) (cs >> 8); o[hdr - 1] = (juce::uint8) cs;
    p.setStateInformation (out.getData(), (int) out.getSize());
    return true;
}

std::vector<float> effectorParams (const juce::MemoryBlock& d)
{
    std::vector<float> f;
    if (d.getSize() < 316 || std::memcmp (d.getData(), "SSLF", 4) != 0) return f;
    auto* p = (const juce::uint8*) d.getData();
    for (int i = 0; i < 12; ++i)
    {
        float v; std::memcpy (&v, p + 268 + i * 4, 4);
        f.push_back (juce::jlimit (0.0f, 1.0f, v));
    }
    return f;
}

juce::File findDefaultProject()
{
    auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    auto docs = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    juce::Array<juce::File> dirs { home.getChildFile ("Desktop"), docs.getChildFile ("Image-Line\\FL Studio\\Projects"),
                                   docs.getChildFile ("Image-Line\\FL Studio\\Projects\\Backup"), docs };
    juce::File best;
    for (auto& d : dirs)
        for (const auto& e : juce::RangedDirectoryIterator (d, false, "FL SETTINGS*.flp", juce::File::findFiles))
            if (best == juce::File() || e.getFile().getLastModificationTime() > best.getLastModificationTime())
                best = e.getFile();
    return best;
}

bool load (const juce::File& flp, Project& P, juce::String& err)
{
    juce::MemoryBlock data;
    if (! flp.loadFileAsData (data)) { err = "Can't read " + flp.getFullPathName(); return false; }
    std::vector<Event> ev;
    StreamResult sr;
    if (! parseEventsChecked (data, ev, err, sr)) return false;
    P.streamComplete = sr.complete;
    P.streamStoppedAt = (juce::int64) sr.stoppedAt;
    P.streamEnd = (juce::int64) sr.dataEnd;
    P.eventCount = (int) ev.size();

    bool inMixer = false;
    int chIdx = -1;
    Insert cur;
    Slot pending;
    bool hasPending = false;
    juce::String pendingInternal;
    const juce::uint8* mixerParamsData = nullptr; size_t mixerParamsSize = 0;

    for (auto& e : ev)
    {
        if (e.id == 199) P.flVersion = text (e.data, e.size);

        if (! inMixer)
        {
            if (e.id == 236) { inMixer = true; cur = {}; cur.index = 0; }
            else
            {
                if (e.id == 64) { P.samples.push_back ({}); chIdx = (int) P.samples.size() - 1; continue; }
                if (chIdx < 0) continue;
                auto* ch = &P.samples[(size_t) chIdx];
                switch (e.id)
                {
                    case 203: ch->name = text (e.data, e.size); break;
                    case 196: ch->rawPath = text (e.data, e.size); break;
                    case 22:  ch->targetInsert = (int) e.value; break;
                    case 128: ch->colour = juce::Colour ((juce::uint8) (e.value & 0xff), (juce::uint8) ((e.value >> 8) & 0xff), (juce::uint8) ((e.value >> 16) & 0xff)); break;
                    case 219:
                        if (e.size >= 8)
                        {
                            const int vol = (int) juce::ByteOrder::littleEndianInt (e.data + 4);
                            ch->gain = juce::jlimit (0.0f, 2.0f, (float) vol / 10000.0f);
                        }
                        break;
                    default: break;
                }
                continue;
            }
        }

        // ---- mixer ----
        switch (e.id)
        {
            case 236: break;
            case 201: pending = {}; hasPending = true; pending.internalName = text (e.data, e.size); break;
            case 203: if (hasPending) pending.customName = text (e.data, e.size); break;
            case 213:
                if (hasPending)
                {
                    if (pending.internalName == "Fruity Wrapper") fillVst (pending, e.data, e.size);
                    else pending.nativeData = juce::MemoryBlock (e.data, e.size);
                }
                break;
            case 98:
                if (hasPending)
                {
                    pending.insert = cur.index; pending.index = (int) e.value;
                    cur.slots.push_back (pending);
                }
                hasPending = false;
                break;
            case 204: cur.name = text (e.data, e.size); break;
            case 235:
                for (size_t k = 0; k < e.size; ++k) if (e.data[k] != 0) cur.routesTo.add ((int) k);
                break;
            case 154: cur.audioInput = (int) e.value; break;
            case 147:
            {
                cur.audioOutput = (int) e.value;
                const int next = cur.index + 1;
                P.inserts.push_back (cur);
                cur = {}; cur.index = next;
                break;
            }
            case 225: mixerParamsData = e.data; mixerParamsSize = e.size; break;
            default: break;
        }
    }

    // slot enable + mix live in the mixer params blob: 12-byte records
    if (mixerParamsData != nullptr)
    {
        for (auto& m : mixerParams (mixerParamsData, mixerParamsSize))
        {
            if (m.insert >= (int) P.inserts.size()) continue;
            if (m.pid == 0xc0) { P.inserts[(size_t) m.insert].volume = volumeToFader (m.value); continue; }   // raw 12800 = FL's default = 0 dB (fader 0.8)
            if (m.pid != 0 && m.pid != 1) continue;
            for (auto& s : P.inserts[(size_t) m.insert].slots)
                if (s.index == m.slot)
                {
                    if (m.pid == 0) s.enabled = m.value != 0;
                    else s.mix = juce::jlimit (0.0f, 1.0f, (float) m.value / 12800.0f);
                }
        }
    }

    // resolve sample files, search common folders for anything that moved
    std::map<juce::String, juce::File> index;
    bool indexed = false;
    for (auto& s : P.samples)
    {
        if (s.rawPath.isEmpty()) continue;
        s.file = resolve (s.rawPath);
        s.found = s.file.existsAsFile();
        if (! s.found)
        {
            if (! indexed)
            {
                indexed = true;
                auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
                for (auto dirName : { "Downloads", "Desktop", "Documents", "Music" })
                {
                    auto root = home.getChildFile (dirName);
                    juce::RangedDirectoryIterator it (root, true, "*.mp3;*.wav;*.ogg;*.flac;*.m4a;*.aif;*.aiff;*.wma", juce::File::findFiles);
                    int count = 0;
                    for (const auto& f : it)
                    {
                        index.emplace (f.getFile().getFileName().toLowerCase(), f.getFile());
                        if (++count > 200000) break;
                    }
                }
            }
            auto fname = s.rawPath.fromLastOccurrenceOf ("\\", false, false).toLowerCase();
            auto it = index.find (fname);
            if (it != index.end()) { s.file = it->second; s.found = true; }
        }
        if (s.name.isEmpty()) s.name = s.file.getFileNameWithoutExtension();
    }

    // signal chain: inserts with an audio input that route into master, then master
    // Each insert's fader sits after its effects, so it becomes a gain stage right after them.
    auto faderSlot = [] (const Insert& in)
    {
        Slot g;
        g.internalName = "VoxDeck Gain";
        g.insert = in.index;
        g.gainDb = faderToDb (in.volume);
        return g;
    };
    auto appendInsert = [&] (std::vector<Slot>& chain, const Insert& in)
    {
        for (auto& s : in.slots) chain.push_back (s);
        if (std::abs (faderToDb (in.volume)) > 0.05f) chain.push_back (faderSlot (in));
    };

    if (! P.inserts.empty())
    {
        for (size_t i = 1; i < P.inserts.size(); ++i)
        {
            auto& in = P.inserts[i];
            if (in.audioInput >= 0 && in.routesTo.contains (0) && ! in.slots.empty())
                appendInsert (P.micChain, in);
        }
        appendInsert (P.micChain, P.inserts[0]);

        // where do most sounds go?
        std::map<int, int> counts;
        for (auto& s : P.samples) if (s.rawPath.isNotEmpty()) counts[s.targetInsert]++;
        int bestIns = -1, bestCount = 0;
        for (auto& [ins, c] : counts) if (ins > 0 && c > bestCount && ins < (int) P.inserts.size()) { bestIns = ins; bestCount = c; }
        if (bestIns > 0)
        {
            P.soundsInsert = bestIns;
            appendInsert (P.soundsChain, P.inserts[(size_t) bestIns]);
        }
    }
    return true;
}

juce::StringArray explainFindings (const Project& P)
{
    juce::StringArray r;
    auto insName = [] (const Insert& in)
    {
        if (in.index == 0) return juce::String ("Master");
        return "Insert " + juce::String (in.index) + (in.name.isNotEmpty() ? " \"" + in.name + "\"" : juce::String());
    };

    int sounds = 0;
    for (auto& s : P.samples) if (s.rawPath.isNotEmpty()) ++sounds;
    const int channels = (int) P.samples.size();
    auto plugins = [] (const std::vector<Slot>& chain)   // real plugins, not the synthetic fader gain stages
    {
        int n = 0;
        for (auto& s : chain) if (s.internalName != "VoxDeck Gain") ++n;
        return n;
    };
    const bool micEmpty = plugins (P.micChain) == 0, fxEmpty = plugins (P.soundsChain) == 0, soundsEmpty = sounds == 0;

    if (! P.streamComplete)
        r.add ("VoxDeck could only read part of this project (it stopped at byte " + juce::String (P.streamStoppedAt) + " of "
               + juce::String (P.streamEnd) + "). FL Studio " + (P.flVersion.isNotEmpty() ? P.flVersion : juce::String ("(unknown version)"))
               + " may save something this VoxDeck version doesn't understand yet, so anything after that point is missing.");

    if (! micEmpty && ! soundsEmpty && ! fxEmpty) return r;

    if (micEmpty)
    {
        r.add ("Mic chain: VoxDeck takes it from the mixer inserts that have an audio input selected (your mic) and send to Master, "
               "followed by Master's own plugins.");
        int withPlugins = 0;
        juce::StringArray why;
        for (auto& in : P.inserts)
        {
            if (in.slots.empty()) continue;
            ++withPlugins;
            if (why.size() < 4 && in.index > 0)
                why.add (insName (in) + " (" + juce::String ((int) in.slots.size()) + " plugins): "
                         + (in.audioInput < 0 ? "no audio input selected" : "doesn't send to Master"));
        }
        if (P.inserts.empty())
            r.add ("  Found: no mixer inserts at all in this project.");
        else if (withPlugins == 0)
            r.add ("  Found: " + juce::String ((int) P.inserts.size()) + " mixer inserts, none of them with any plugins (Master included).");
        else
        {
            r.add ("  Found: " + juce::String (withPlugins) + " of " + juce::String ((int) P.inserts.size())
                   + " mixer inserts carry plugins, but none is fed by a mic input, and Master has no plugins:");
            for (auto& w : why) r.add ("    " + w);
            if (withPlugins > why.size()) r.add ("    ...");
            r.add ("  To bring one in: in FL pick your mic as that insert's audio input (mixer, top right) and save, or put the plugins on Master.");
        }
    }

    if (soundsEmpty)
    {
        r.add ("Sounds: VoxDeck takes them from channels that play an audio file (Sampler / audio clip channels).");
        r.add (channels == 0 ? juce::String ("  Found: no channels at all in this project.")
                             : "  Found: " + juce::String (channels) + " channels, all instruments or plugins - none plays an audio file.");
    }
    else if (fxEmpty)
    {
        r.add ("Sounds FX: VoxDeck takes it from the mixer insert most sound channels are routed to.");
        if (P.soundsInsert < 0)
            r.add ("  Found: all " + juce::String (sounds) + " sound channels go straight to Master, so there is no separate Sounds FX chain.");
        else if ((size_t) P.soundsInsert < P.inserts.size())
            r.add ("  Found: most sound channels go to " + insName (P.inserts[(size_t) P.soundsInsert]) + ", which has no plugins.");
    }
    return r;
}
}
