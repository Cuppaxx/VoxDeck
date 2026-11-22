// Self tests for external control: the action registry, MIDI learn / dispatch (synthetic messages), the local WebSocket API on loopback.
//   VoxDeck.exe --controltest "<log.txt>" [--serve <seconds>]
// runSelfTest() calls runControlChecks() too. Nothing here opens a MIDI device, an audio device, or touches %APPDATA%\VoxDeck.
#include "SelfTest.h"
#include "Engine.h"
#define NOMINMAX
#include <windows.h>

using namespace juce;

namespace
{
    struct Checks
    {
        std::function<void (const String&)> out;
        int failed = 0, passed = 0;
        void check (const String& name, bool ok, const String& detail = {})
        {
            if (ok) { ++passed; out ("  ok    " + name); }
            else    { ++failed; out ("  FAIL  " + name + (detail.isNotEmpty() ? "   (" + detail + ")" : String())); }
        }
        static bool approx (double a, double b, double tol = 0.15) { return std::abs (a - b) <= tol; }
    };

    // run the message loop for a while (JUCE_MODAL_LOOPS_PERMITTED is off, so no MessageManager::runDispatchLoopUntil)
    void pump (int ms)
    {
        const auto end = Time::getMillisecondCounter() + (uint32) ms;
        do
        {
            MSG m;
            while (PeekMessage (&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&m); DispatchMessage (&m); }
            Thread::sleep (1);
        } while (Time::getMillisecondCounter() < end);
    }

    File makeTone (const File& dir)
    {
        auto f = dir.getChildFile ("voxdeck-controltest-tone.wav");
        f.deleteFile();
        WavAudioFormat wav;
        if (auto os = std::unique_ptr<FileOutputStream> (f.createOutputStream()))
            if (auto w = std::unique_ptr<AudioFormatWriter> (wav.createWriterFor (os.get(), 48000.0, 2, 16, {}, 0)))
            {
                os.release();
                AudioBuffer<float> b (2, 48000 * 2);
                for (int i = 0; i < b.getNumSamples(); ++i) { const float v = 0.3f * std::sin (i * 0.05f); b.setSample (0, i, v); b.setSample (1, i, v); }
                w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }
        return f;
    }

    MidiMessage cc (int ch, int n, int v) { return MidiMessage::controllerEvent (ch, n, v); }

    //==========================================================================
    // a minimal WebSocket client, the way the Stream Deck plugin talks to the server. It pumps the message loop while it waits,
    // because the server answers on the message thread - the same thread this test runs on.
    struct WsClient
    {
        StreamingSocket sock;
        MemoryBlock buf;
        bool closed = false;
        String statusLine, accept;
        int nextReq = 1;

        bool open (int port, const String& host = "127.0.0.1", const String& key = "dGhlIHNhbXBsZSBub25jZQ==")
        {
            if (! sock.connect ("127.0.0.1", port, 2000)) return false;
            const String req = "GET / HTTP/1.1\r\nHost: " + host + ":" + String (port) + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key
                               + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
            sock.write (req.toRawUTF8(), (int) req.getNumBytesAsUTF8());
            std::string resp;
            for (int i = 0; i < 300 && resp.find ("\r\n\r\n") == std::string::npos && ! closed; ++i)
            {
                pump (10);
                char tmp[2048];
                if (sock.waitUntilReady (true, 5) == 1)
                {
                    const int n = sock.read (tmp, sizeof (tmp), false);
                    if (n <= 0) closed = true; else resp.append (tmp, (size_t) n);
                }
            }
            const auto text = String (resp);
            statusLine = text.upToFirstOccurrenceOf ("\r\n", false, false);
            for (auto& l : StringArray::fromLines (text)) if (l.startsWithIgnoreCase ("sec-websocket-accept:")) accept = l.fromFirstOccurrenceOf (":", false, false).trim();
            const auto rest = resp.substr (resp.find ("\r\n\r\n") == std::string::npos ? resp.size() : resp.find ("\r\n\r\n") + 4);
            if (! rest.empty()) buf.append (rest.data(), rest.size());
            return statusLine.contains (" 101 ");
        }

        void send (const String& text)
        {
            const auto u = text.toStdString();
            MemoryBlock f;
            const uint8 b0 = 0x81;
            f.append (&b0, 1);
            if (u.size() < 126) { const uint8 l = (uint8) (0x80 | u.size()); f.append (&l, 1); }
            else { const uint8 l[3] = { 0xFE, (uint8) (u.size() >> 8), (uint8) u.size() }; f.append (l, 3); }
            const uint8 mask[4] = { 0x12, 0x34, 0x56, 0x78 };
            f.append (mask, 4);
            for (size_t i = 0; i < u.size(); ++i) { const uint8 c = (uint8) u[i] ^ mask[i & 3]; f.append (&c, 1); }
            sock.write (f.getData(), (int) f.getSize());
        }

        // the next text frame as JSON (pumping the message loop meanwhile). false on timeout / closed
        bool recv (var& out, int timeoutMs = 2000)
        {
            const auto t0 = Time::getMillisecondCounter();
            while (Time::getMillisecondCounter() - t0 < (uint32) timeoutMs)
            {
                if (parse (out)) return true;
                if (closed) return false;
                pump (8);
                char tmp[4096];
                if (sock.waitUntilReady (true, 4) == 1)
                {
                    const int n = sock.read (tmp, sizeof (tmp), false);
                    if (n <= 0) closed = true; else buf.append (tmp, (size_t) n);
                }
            }
            return false;
        }

        bool parse (var& out)
        {
            auto* d = static_cast<const uint8*> (buf.getData());
            const size_t have = buf.getSize();
            if (have < 2) return false;
            const int op = d[0] & 0x0f;
            size_t len = d[1] & 0x7f, pos = 2;
            if (len == 126) { if (have < 4) return false; len = ((size_t) d[2] << 8) | d[3]; pos = 4; }
            else if (len == 127) { if (have < 10) return false; len = 0; for (int i = 0; i < 8; ++i) len = (len << 8) | d[2 + i]; pos = 10; }
            if (have < pos + len) return false;
            const auto text = String::fromUTF8 (reinterpret_cast<const char*> (d + pos), (int) len);
            buf.removeSection (0, pos + len);
            if (op == 0x8) { closed = true; return false; }
            if (op != 0x1) return parse (out);
            return JSON::parse (text, out).wasOk();
        }

        // request / reply: events that arrive meanwhile are kept in `events`
        std::vector<var> events;
        var rpc (const String& jsonBody, int timeoutMs = 2000)   // jsonBody without braces, e.g. "\"op\":\"list\""
        {
            const int id = nextReq++;
            send ("{" + jsonBody + ",\"req\":" + String (id) + "}");
            const auto t0 = Time::getMillisecondCounter();
            var v;
            while (Time::getMillisecondCounter() - t0 < (uint32) timeoutMs && recv (v, 500))
            {
                if (v.hasProperty ("req") && (int) v["req"] == id) return v;
                events.push_back (v);
            }
            return {};
        }
        // wait for an event / levels message that satisfies the predicate
        bool waitFor (const std::function<bool (const var&)>& pred, int timeoutMs = 2000)
        {
            for (auto& e : events) if (pred (e)) return true;
            const auto t0 = Time::getMillisecondCounter();
            var v;
            while (Time::getMillisecondCounter() - t0 < (uint32) timeoutMs && recv (v, 300))
            {
                events.push_back (v);
                if (pred (v)) return true;
            }
            return false;
        }
        void close() { sock.close(); }
    };
}

//==============================================================================
bool runControlChecks (const std::function<void (const String&)>& out, int serveSeconds)
{
    // sandbox: nothing here may write the real session or status
    const auto oldSession = Engine::sessionOverride;
    const auto tmpDir = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-controltest");
    tmpDir.createDirectory();
    Engine::sessionOverride = tmpDir.getChildFile ("session.xml");

    Checks T { out };
    {
        Engine engine;
        engine.micChain.prepare (48000.0, 480);
        engine.soundsChain.prepare (48000.0, 480);
        engine.soundboard.prepare (48000.0, 480);
        auto& reg = engine.actions;
        auto& midi = engine.midi;
        auto mut = [&midi] (const String& id) -> MidiControl::Binding* { for (auto& b : midi.all()) if (b.actionId == id) return &b; return nullptr; };

        //---- 1. action registry ----------------------------------------------------------------------------
        out ("Action registry");
        {
            Pad p; p.name = "Test tone"; p.file = makeTone (tmpDir);
            engine.soundboard.addPad (p);
            const int uid = engine.soundboard.pads.back().uid;
            const String padId = "pad." + engine.soundboard.pads.back().key;

            auto list = reg.list();
            StringArray ids; bool dup = false;
            for (auto& a : list) { if (ids.contains (a.id)) dup = true; ids.add (a.id); }
            T.check ("ids are unique (" + String ((int) list.size()) + " actions)", ! dup);
            for (auto* want : { "strip.mic.gain", "strip.sounds.gain", "strip.app1.mute", "strip.mic.route.b1", "bus.a1.gain", "bus.b2.mute", "mic.mute", "mic.ptt",
                                "duck.on", "duck.depth", "mic.lowlat", "panic", "pads.stopall", "level.strip.mic" })
                T.check (String ("has ") + want, ids.contains (want));
            T.check ("pad actions appear with the pad", ids.contains (padId + ".play") && ids.contains (padId + ".stop") && ids.contains (padId + ".volume"));

            Actions::Action a;
            T.check ("find + describe", reg.find ("strip.mic.gain", a) && a.kind == Actions::Kind::Continuous && a.min == -60.0 && a.max == 12.0 && a.describe()["type"].toString() == "continuous");

            T.check ("set gain -9 dB", reg.setValue ("strip.mic.gain", -9.0) && Checks::approx (engine.strips[StripMic].gainDb.load(), -9.0));
            T.check ("gain is clamped to the range", reg.setValue ("strip.mic.gain", 40.0) && Checks::approx (engine.strips[StripMic].gainDb.load(), 12.0));
            T.check ("normalised 0.5 is the fader's middle (-12 dB)", reg.setNormalised ("strip.mic.gain", 0.5) && Checks::approx (engine.strips[StripMic].gainDb.load(), -12.0, 0.2));
            double v = 0; T.check ("get", reg.getValue ("strip.mic.gain", v) && Checks::approx (v, -12.0, 0.2));
            T.check ("toggle: mute on", reg.setValue ("mic.mute", 1.0) && engine.strips[StripMic].mute.load());
            T.check ("toggle: flip", reg.trigger ("mic.mute") && ! engine.strips[StripMic].mute.load());
            T.check ("route key", reg.setValue ("strip.sounds.route.a2", 1.0) && engine.strips[StripSounds].route[BusA2].load());
            T.check ("bus mute", reg.setValue ("bus.b1.mute", 1.0) && engine.buses[BusB1].mute.load());
            engine.buses[BusB1].mute = false;
            T.check ("duck amount + on/off", reg.setValue ("duck.depth", -18.0) && Checks::approx (engine.duck.depthDb.load(), -18.0) && reg.setValue ("duck.on", 1.0) && engine.duck.on.load());
            engine.duck.on = false; engine.duck.depthDb = -12.0f;
            T.check ("low latency toggle", reg.setValue ("mic.lowlat", 1.0) && engine.micChain.isLowLatency() && reg.setValue ("mic.lowlat", 0.0) && ! engine.micChain.isLowLatency());
            T.check ("unknown id fails", ! reg.setValue ("nope", 1.0) && reg.lastError.contains ("unknown"));
            T.check ("meters are read-only", ! reg.setValue ("level.strip.mic", 0.0));
            T.check ("a continuous action is not a trigger", ! reg.trigger ("strip.mic.gain"));
            T.check ("pad volume", reg.setValue (padId + ".volume", -6.0) && Checks::approx (Decibels::gainToDecibels (engine.soundboard.find (uid)->gain), -6.0, 0.1));
            engine.soundboard.find (uid)->gain = 1.0f;

            reg.setValue (padId + ".play", 1.0);
            T.check ("pad play", engine.soundboard.isPlaying (uid) && reg.getValue (padId + ".play", v) && v > 0.5, engine.soundboard.lastError);
            T.check ("pad stop", reg.setValue (padId + ".stop", 1.0));
            for (int i = 0; i < 100 && engine.soundboard.isPlaying (uid); ++i) { engine.soundboard.prepare (48000.0, 480); Thread::sleep (5); }   // (the stop is a ramp the audio thread finishes: none runs here)
            engine.soundboard.stopAll();

            engine.pttKey = {}; engine.pttDown = false;
            reg.setValue ("mic.ptt.mode", 1.0);
            T.check ("PTT mode closes the mic until held", engine.micGated.load());
            reg.setValue ("mic.ptt", 1.0);
            T.check ("PTT held opens it", ! engine.micGated.load());
            reg.setValue ("mic.ptt", 0.0);
            T.check ("PTT released closes it", engine.micGated.load());
            reg.setValue ("mic.ptt.mode", 0.0);
            T.check ("PTT mode off: open again", ! engine.micGated.load());
            reg.setValue ("mic.ptm", 1.0);
            T.check ("push-to-mute held", engine.micGated.load());
            reg.setValue ("mic.ptm", 0.0);
            engine.ptmRemote = false; engine.updateMicGate();

            bool panicked = false;
            engine.onPanic = [&] { panicked = true; };
            T.check ("panic trigger", reg.trigger ("panic") && panicked);
            engine.onPanic = nullptr;

            // other modules add their own
            int fired = 0;
            Actions::Action sc; sc.id = "scene.1.recall"; sc.name = "Scene 1"; sc.group = "Scenes"; sc.kind = Actions::Kind::Trigger; sc.set = [&fired] (double x) { if (x >= 0.5) ++fired; };
            reg.addProvider ([sc] (std::vector<Actions::Action>& o) { o.push_back (sc); });
            T.check ("a provider adds actions", reg.trigger ("scene.1.recall") && fired == 1);
            {
                Soundboard other;   // a pad keeps its key through the session, even though the uid is renumbered
                auto xs = engine.soundboard.toXml();
                other.fromXml (*xs);
                T.check ("a pad's key is saved with the session", ! engine.soundboard.pads.back().key.isEmpty() && other.pads.size() == engine.soundboard.pads.size()
                                                                  && other.pads.back().key == engine.soundboard.pads.back().key);
            }
            engine.soundboard.removePad (uid);
            T.check ("pad actions go with the pad", ! reg.find (padId + ".play", a));
            reg.takeUiDirty();
            reg.setValue ("strip.mic.gain", -3.0);
            T.check ("UI is told to refresh", (reg.takeUiDirty() & Actions::Registry::DirtyMixer) != 0);
            reg.setValue ("strip.mic.gain", 0.0);
        }

        //---- 2. MIDI learn + dispatch ---------------------------------------------------------------------
        out ("MIDI learn and dispatch (synthetic messages)");
        {
            engine.strips[StripMic].mute = false;
            T.check ("no MIDI input is open by default", midi.enabledDevices().isEmpty() && midi.all().empty());
            midi.startLearn ("strip.mic.gain");
            T.check ("learning", midi.isLearning());
            midi.handleMessage (MidiMessage::noteOff (1, 60));
            T.check ("a note-off doesn't bind", midi.isLearning());
            midi.handleMessage (cc (3, 7, 64), "Fake Controller");
            auto* b = midi.bindingFor ("strip.mic.gain");
            T.check ("the next CC binds (CC 7 ch 3)", ! midi.isLearning() && b != nullptr && b->kind == MidiControl::Binding::CC && b->number == 7 && b->channel == 3
                                                    && b->device.isEmpty() && b->softTakeover && b->mode == MidiControl::Binding::Absolute);
            T.check ("device-agnostic by default, remembers where it came from", b != nullptr && b->device.isEmpty() && b->fromDevice == "Fake Controller");
            T.check ("the MIDI LED lights", midi.activity() > 0.0f);

            // soft takeover
            engine.strips[StripMic].gainDb = -20.0f;
            midi.handleMessage (cc (3, 7, 127));
            T.check ("soft takeover: a far-away fader is ignored", Checks::approx (engine.strips[StripMic].gainDb.load(), -20.0));
            Actions::Action g; reg.find ("strip.mic.gain", g);
            midi.handleMessage (cc (3, 7, 0));   // crosses the current value
            T.check ("...picks up once it crosses the value", engine.strips[StripMic].gainDb.load() < -50.0f);
            midi.handleMessage (cc (3, 7, (int) std::round (g.toNorm (-6.0) * 127.0)));
            T.check ("...and follows after that", Checks::approx (engine.strips[StripMic].gainDb.load(), -6.0, 0.6), String (engine.strips[StripMic].gainDb.load()));
            reg.setValue ("strip.mic.gain", -30.0);   // moved from the UI
            midi.handleMessage (cc (3, 7, 127));
            T.check ("re-arms after the UI moved the target", Checks::approx (engine.strips[StripMic].gainDb.load(), -30.0));
            midi.handleMessage (cc (4, 7, 0));
            T.check ("another channel is ignored", Checks::approx (engine.strips[StripMic].gainDb.load(), -30.0));

            // relative encoders
            auto relBinding = [&] (MidiControl::Binding::Mode m)
            {
                MidiControl::Binding rb; rb.actionId = "strip.sounds.gain"; rb.kind = MidiControl::Binding::CC; rb.channel = 1; rb.number = 20; rb.mode = m; rb.relStep = 0.05f;
                midi.setBinding (rb);
                reg.setNormalised ("strip.sounds.gain", 0.5);
                return g.fromNorm (0.5);
            };
            const double mid = relBinding (MidiControl::Binding::RelTwos);
            midi.handleMessage (cc (1, 20, 1));   // +1
            const double up = engine.strips[StripSounds].gainDb.load();
            midi.handleMessage (cc (1, 20, 127)); midi.handleMessage (cc (1, 20, 127));   // -2
            const double down = engine.strips[StripSounds].gainDb.load();
            T.check ("relative, two's complement: 1 = up, 127 = down", up > mid && down < mid && down < up);
            relBinding (MidiControl::Binding::RelOffset);
            midi.handleMessage (cc (1, 20, 66));
            const double upO = engine.strips[StripSounds].gainDb.load();
            midi.handleMessage (cc (1, 20, 62)); midi.handleMessage (cc (1, 20, 62));
            T.check ("relative, binary offset: 64 +- n", upO > mid && engine.strips[StripSounds].gainDb.load() < mid);
            relBinding (MidiControl::Binding::RelSign);
            midi.handleMessage (cc (1, 20, 0x41));   // bit 6 = down
            const double dnS = engine.strips[StripSounds].gainDb.load();
            midi.handleMessage (cc (1, 20, 0x03)); midi.handleMessage (cc (1, 20, 0x03));
            T.check ("relative, sign bit", dnS < mid && engine.strips[StripSounds].gainDb.load() > dnS);
            midi.forget ("strip.sounds.gain");

            // pitch bend on a bus fader
            midi.startLearn ("bus.b1.gain");
            midi.handleMessage (MidiMessage::pitchWheel (2, 8192));
            auto* pb = mut ("bus.b1.gain");
            T.check ("pitch bend binds", pb != nullptr && pb->kind == MidiControl::Binding::PitchBend && pb->channel == 2);
            if (pb) pb->softTakeover = false;
            midi.handleMessage (MidiMessage::pitchWheel (2, 16383));
            const double top = engine.buses[BusB1].gainDb.load();
            midi.handleMessage (MidiMessage::pitchWheel (2, 0));
            T.check ("pitch bend moves the fader end to end", Checks::approx (top, 12.0) && engine.buses[BusB1].gainDb.load() < -59.0f);

            // notes: toggle and momentary
            midi.startLearn ("mic.mute");
            midi.handleMessage (MidiMessage::noteOn (1, 36, (uint8) 100));
            auto* nb = mut ("mic.mute");
            T.check ("a note binds, toggle by default", nb != nullptr && nb->kind == MidiControl::Binding::Note && nb->number == 36 && nb->toggle);
            midi.handleMessage (MidiMessage::noteOn (1, 36, (uint8) 100));
            T.check ("note on: mute flips on", engine.strips[StripMic].mute.load());
            midi.handleMessage (MidiMessage::noteOff (1, 36));
            T.check ("note off: toggle ignores it", engine.strips[StripMic].mute.load());
            midi.handleMessage (MidiMessage::noteOn (1, 36, (uint8) 100));
            T.check ("note on again: flips off", ! engine.strips[StripMic].mute.load());
            if (nb) nb->toggle = false;
            midi.handleMessage (MidiMessage::noteOn (1, 36, (uint8) 100));
            const bool heldOn = engine.strips[StripMic].mute.load();
            midi.handleMessage (MidiMessage::noteOff (1, 36));
            T.check ("momentary: on while held, off on release", heldOn && ! engine.strips[StripMic].mute.load());

            midi.startLearn ("mic.ptt");
            midi.handleMessage (MidiMessage::noteOn (1, 37, (uint8) 90));
            T.check ("push-to-talk learns as momentary", midi.bindingFor ("mic.ptt") != nullptr && ! midi.bindingFor ("mic.ptt")->toggle);
            midi.handleMessage (MidiMessage::noteOn (1, 37, (uint8) 90));   // (the learning press itself only binds)
            T.check ("...and holds", engine.pttDown);
            midi.handleMessage (MidiMessage::noteOff (1, 37));
            T.check ("...releases", ! engine.pttDown);

            // a CC button on a toggle
            midi.startLearn ("bus.a2.mute");
            midi.handleMessage (cc (1, 50, 127));   // binds
            midi.handleMessage (cc (1, 50, 0));
            midi.handleMessage (cc (1, 50, 127));   // first real press
            midi.handleMessage (cc (1, 50, 0));
            const bool afterPress = engine.buses[BusA2].mute.load();
            midi.handleMessage (cc (1, 50, 127));
            T.check ("CC button on a toggle flips on each press", afterPress && ! engine.buses[BusA2].mute.load());

            // device-specific bindings
            if (auto* mb = mut ("mic.mute")) { mb->device = "Pad Box"; mb->toggle = true; }
            midi.handleMessage (MidiMessage::noteOn (1, 36, (uint8) 100), "Other Box");
            T.check ("a device-specific binding ignores other devices", ! engine.strips[StripMic].mute.load());
            midi.handleMessage (MidiMessage::noteOn (1, 36, (uint8) 100), "Pad Box");
            T.check ("...and answers its own", engine.strips[StripMic].mute.load());
            engine.strips[StripMic].mute = false;

            // two sources, one binding each: learning a source that is taken moves it
            midi.startLearn ("strip.aux.mute");
            midi.handleMessage (MidiMessage::noteOn (1, 36, (uint8) 100), "Pad Box");
            T.check ("a source drives one action: learning it again moves it", midi.bindingFor ("mic.mute") == nullptr && midi.bindingFor ("strip.aux.mute") != nullptr);
            midi.startLearn ("mic.mute");
            midi.handleMessage (MidiMessage::noteOn (1, 38, (uint8) 100));

            // trigger: pad play + stop all
            Pad p; p.name = "Tone"; p.file = makeTone (tmpDir);
            engine.soundboard.addPad (p);
            const int uid = engine.soundboard.pads.back().uid;
            midi.startLearn ("pad." + engine.soundboard.pads.back().key + ".play");
            midi.handleMessage (MidiMessage::noteOn (10, 44, (uint8) 127));
            T.check ("pad learns on note 44, ch 10", midi.bindingFor ("pad." + engine.soundboard.find (uid)->key + ".play") != nullptr);
            midi.handleMessage (MidiMessage::noteOn (10, 44, (uint8) 127));
            T.check ("...and pressing the pad plays it", engine.soundboard.isPlaying (uid));

            // feedback
            std::vector<MidiMessage> sent;
            midi.feedbackSink = [&sent] (const MidiMessage& m, const String&) { sent.push_back (m); };
            int on, off, play; MidiControl::presetColours (2, on, off, play);
            midi.fbOn = on; midi.fbOff = off; midi.fbPlaying = play;
            midi.setFeedback (true);
            auto lastFor = [&sent] (int note) { int v = -1; for (auto& m : sent) if (m.isNoteOn (true) && m.getNoteNumber() == note) v = m.getVelocity(); return v; };
            T.check ("LED feedback: a playing pad lights in the playing colour", lastFor (44) == play, String (lastFor (44)));
            T.check ("LED feedback: an unmuted key is off", lastFor (38) == off);
            engine.strips[StripMic].mute = true;
            midi.updateFeedback();
            T.check ("LED feedback follows the app (muted = on colour)", lastFor (38) == on);
            sent.clear(); midi.updateFeedback();
            T.check ("...and only sends changes", sent.empty());
            midi.setFeedback (false);
            midi.feedbackSink = nullptr;
            engine.strips[StripMic].mute = false;
            engine.soundboard.stopAll();
            engine.soundboard.removePad (uid);

            // persistence
            midi.fbOn = 99;
            auto xml = engine.buildSession();
            auto* mx = xml->getChildByName ("Midi");
            T.check ("bindings are saved in the session", mx != nullptr && mx->getNumChildElements() == (int) midi.all().size() && mx->getNumChildElements() > 3);
            const int n = (int) midi.all().size();
            const bool hadRel = [&] { for (auto& x : midi.all()) if (x.kind == MidiControl::Binding::PitchBend) return true; return false; }();
            midi.forgetAll();
            T.check ("forget all", midi.all().empty());
            engine.loadFrom (*xml);
            T.check ("...and load back", (int) midi.all().size() == n && midi.fbOn == 99 && hadRel && midi.bindingFor ("bus.b1.gain") != nullptr
                                         && midi.bindingFor ("bus.b1.gain")->kind == MidiControl::Binding::PitchBend && midi.bindingFor ("strip.mic.gain")->channel == 3);
            midi.forget ("strip.mic.gain");
            engine.strips[StripMic].gainDb = -10.0f;
            midi.handleMessage (cc (3, 7, 64));
            T.check ("forget removes the binding", Checks::approx (engine.strips[StripMic].gainDb.load(), -10.0));
            midi.forgetAll();
        }

        //---- 3. the local WebSocket API --------------------------------------------------------------------
        out ("Local control API (WebSocket on 127.0.0.1)");
        {
            auto& api = engine.remote;
            T.check ("off by default", ! api.enabled && ! api.isRunning());
            T.check ("a random token exists", api.token.length() >= 32);
            T.check ("two tokens differ", RemoteApi::generateToken() != RemoteApi::generateToken());
            T.check ("handshake hash matches RFC 6455", RemoteApi::sha1Base64 ("dGhlIHNhbXBsZSBub25jZQ==258EAFA5-E914-47DA-95CA-C5AB0DC85B11") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
            T.check ("token compare", RemoteApi::tokensEqual ("abc", "abc") && ! RemoteApi::tokensEqual ("abc", "abd") && ! RemoteApi::tokensEqual ("abc", "abcd"));

            api.token = serveSeconds > 0 ? String ("test-token-0123456789abcdef0123") : RemoteApi::generateToken();
            const String token = api.token;
            int port = serveSeconds > 0 ? 47801 : 47811;
            api.port = port;
            bool up = api.start();
            for (int i = 0; i < 8 && ! up; ++i) { api.port = ++port; up = api.start(); }
            T.check ("starts on port " + String (api.port), up, api.lastError);
            if (up)
            {
                engine.strips[StripMic].mute = false; engine.strips[StripMic].gainDb = 0.0f;
                Pad p; p.name = "API tone"; p.file = makeTone (tmpDir);
                engine.soundboard.addPad (p);
                const int uid = engine.soundboard.pads.back().uid;

                {   // not reachable on another interface
                    Array<IPAddress> addrs; IPAddress::findAllAddresses (addrs);
                    String lan;
                    for (auto& a : addrs) { const auto s = a.toString(); if (! s.startsWith ("127.") && s != "0.0.0.0") { lan = s; break; } }
                    if (lan.isEmpty()) out ("  skip  loopback-only check (no other network address on this PC)");
                    else { StreamingSocket s; T.check ("not reachable on " + lan + " (loopback only)", ! s.connect (lan, api.port, 800)); }
                }
                {
                    WsClient c;
                    T.check ("a bad Host header is refused (DNS rebinding)", ! c.open (api.port, "evil.example.com") && c.statusLine.contains ("403"));
                }
                {
                    WsClient c;
                    T.check ("WebSocket upgrade", c.open (api.port) && c.accept == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
                    var hello; T.check ("hello first", c.recv (hello) && hello["op"].toString() == "hello" && (bool) hello["authRequired"]);
                    c.send ("{\"op\":\"list\",\"req\":1}");
                    var r; const bool got = c.recv (r);
                    T.check ("no auth, no actions", got && ! (bool) r["ok"] && r["error"].toString().contains ("auth"));
                    var more; c.recv (more, 800);
                    T.check ("...and it hangs up", c.closed);
                }
                {
                    WsClient c; c.open (api.port); var h; c.recv (h);
                    auto r = c.rpc ("\"op\":\"auth\",\"token\":\"" + RemoteApi::generateToken() + "\"");
                    T.check ("a wrong token is rejected", r.isObject() && ! (bool) r["ok"]);
                    var more; c.recv (more, 800);
                    T.check ("...and the connection closes", c.closed);
                }
                {
                    WsClient c; c.open (api.port); var h; c.recv (h);
                    auto r = c.rpc ("\"op\":\"auth\",\"token\":\"" + token + "\"");
                    T.check ("the right token is accepted", r.isObject() && (bool) r["ok"]);
                    T.check ("clients are counted", api.clientCount() == 1);

                    auto l = c.rpc ("\"op\":\"list\"");
                    bool hasMute = false, hasPad = false;
                    if (auto* a = l["actions"].getArray()) for (auto& e : *a) { if (e["id"].toString() == "mic.mute") hasMute = true; if (e["id"].toString() == "pad." + engine.soundboard.find (uid)->key + ".play") hasPad = true; }
                    T.check ("list: actions with id / name / type / range", (bool) l["ok"] && hasMute && hasPad);

                    auto s = c.rpc ("\"op\":\"set\",\"id\":\"strip.mic.gain\",\"value\":-9");
                    T.check ("set a fader", (bool) s["ok"] && Checks::approx (engine.strips[StripMic].gainDb.load(), -9.0) && Checks::approx ((double) s["value"], -9.0));
                    auto s2 = c.rpc ("\"op\":\"set\",\"id\":\"strip.mic.gain\",\"normalized\":1.0");
                    T.check ("set by normalised position", (bool) s2["ok"] && Checks::approx (engine.strips[StripMic].gainDb.load(), 12.0));
                    auto m1 = c.rpc ("\"op\":\"set\",\"id\":\"mic.mute\",\"value\":true");
                    T.check ("set a toggle", (bool) m1["ok"] && engine.strips[StripMic].mute.load());
                    auto m2 = c.rpc ("\"op\":\"trigger\",\"id\":\"mic.mute\"");
                    T.check ("trigger flips a toggle", (bool) m2["ok"] && ! engine.strips[StripMic].mute.load());
                    auto m3 = c.rpc ("\"op\":\"set\",\"id\":\"mic.mute\",\"value\":\"toggle\"");
                    T.check ("\"toggle\" as the value", (bool) m3["ok"] && engine.strips[StripMic].mute.load());
                    auto bad = c.rpc ("\"op\":\"set\",\"id\":\"no.such.thing\",\"value\":1");
                    T.check ("unknown action is an error", ! (bool) bad["ok"] && bad["error"].toString().isNotEmpty());
                    auto nv = c.rpc ("\"op\":\"set\",\"id\":\"strip.mic.gain\"");
                    T.check ("missing value is an error", ! (bool) nv["ok"]);
                    auto gt = c.rpc ("\"op\":\"get\",\"ids\":[\"mic.mute\",\"strip.mic.gain\"]");
                    T.check ("get", (bool) gt["ok"] && (double) gt["values"]["mic.mute"] > 0.5 && Checks::approx ((double) gt["values"]["strip.mic.gain"], 12.0));
                    auto pl = c.rpc ("\"op\":\"trigger\",\"id\":\"pad." + engine.soundboard.find (uid)->key + ".play\"");
                    T.check ("trigger a pad", (bool) pl["ok"] && engine.soundboard.isPlaying (uid));
                    engine.soundboard.stopAll();
                    auto pg = c.rpc ("\"op\":\"nonsense\"");
                    T.check ("unknown op is an error", ! (bool) pg["ok"]);

                    // subscribe: state changes and levels
                    engine.strips[StripMic].mute = true;
                    auto sub = c.rpc ("\"op\":\"subscribe\",\"ids\":[\"mic.mute\",\"bus.*\"],\"levels\":true");
                    T.check ("subscribe", (bool) sub["ok"]);
                    T.check ("...sends the current state first", c.waitFor ([] (const var& v) { return v["op"].toString() == "event" && (double) v["changes"]["mic.mute"] > 0.5 && v["changes"].hasProperty ("bus.a1.gain"); }));
                    c.events.clear();
                    engine.strips[StripMic].mute = false;
                    T.check ("...then pushes changes (mic unmuted)", c.waitFor ([] (const var& v) { return v["op"].toString() == "event" && v["changes"].hasProperty ("mic.mute") && (double) v["changes"]["mic.mute"] < 0.5; }, 1500));
                    engine.strips[StripMic].gainDb = -3.0f;
                    c.waitFor ([] (const var&) { return false; }, 400);   // collect what arrives
                    bool leaked = false; for (auto& e : c.events) if (e["op"].toString() == "event" && e["changes"].hasProperty ("strip.mic.gain")) leaked = true;
                    c.events.clear();
                    T.check ("...only what was asked for", ! leaked);
                    engine.strips[StripMic].meter.l = 0.5f;
                    T.check ("...and levels (-6 dB)", c.waitFor ([] (const var& v) { return v["op"].toString() == "levels" && Checks::approx ((double) v["values"]["level.strip.mic"], -6.0, 0.3); }, 1500));
                    c.send ("{\"op\":\"ping\"}");
                    T.check ("ping", c.waitFor ([] (const var& v) { return v["op"].toString() == "pong"; }, 1000));
                    c.close();
                }
                api.setEnabled (false);
                T.check ("stops", ! api.isRunning());
                {
                    WsClient c;
                    T.check ("nothing listens once it's off", ! c.open (api.port));
                }

                if (serveSeconds > 0)
                {
                    api.setPort (api.port);
                    api.setEnabled (true);
                    out ("SERVING port " + String (api.port) + " token " + api.token + " for " + String (serveSeconds) + " s");
                    engine.strips[StripMic].mute = false;
                    const auto t0 = Time::getMillisecondCounter();
                    while (Time::getMillisecondCounter() - t0 < (uint32) serveSeconds * 1000u) pump (50);
                    api.setEnabled (false);
                }
                engine.soundboard.removePad (uid);
            }
        }
        T.out ("");
        engine.micChain.clear(); engine.soundsChain.clear();
    }
    out ("Control: " + String (T.passed) + " passed, " + String (T.failed) + " failed");
    Engine::sessionOverride = oldSession;
    tmpDir.deleteRecursively();
    return T.failed == 0;
}

int runControlTest (const File& logFile, int serveSeconds)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    const bool ok = runControlChecks (out, serveSeconds);
    out (ok ? "CONTROLTEST DONE" : "CONTROLTEST FAILED");
    return ok ? 0 : 2;
}
