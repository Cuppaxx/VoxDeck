#include "WinFrame.h"
#include "DeviceIO.h"
#include "Playlist.h"
#include "ClipThat.h"
#include "Storage.h"
#include "Tips.h"
#include "Metronome.h"
#include "EffectorLite.h"
#include "SoundFx.h"
#include "VoiceFx.h"
#include "SelfTest.h"
#include "Engine.h"
#include "MainComponent.h"
#include "CropUi.h"
#include "Updater.h"
std::size_t processPrivateBytes();   // ProcStats.cpp

using namespace juce;

static String checkVst3StateMatches (FxSlot& slot, const FlpImport::Slot& fl)
{
    if (! fl.isVst3 || fl.vst3Component.getSize() == 0 || slot.proc == nullptr) return {};
    MemoryBlock mb;
    slot.proc->getStateInformation (mb);
    auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    if (xml == nullptr) return "no state xml";
    MemoryBlock comp;
    if (auto* c = xml->getChildByName ("IComponent")) comp.fromBase64Encoding (c->getAllSubText());
    if (comp == fl.vst3Component) return "component state identical to FL";
    return "component state differs from FL (" + String ((int) comp.getSize()) + " vs " + String ((int) fl.vst3Component.getSize()) + " bytes) - plugin re-serialised it";
}

int runLoadTest (const String& pluginPath, const File& logFile)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    out ("describe " + pluginPath);
    auto descs = PluginHost::get().describe (pluginPath);
    out ("  found " + String (descs.size()));
    if (descs.isEmpty()) return 1;
    out ("  " + descs[0].name + " fmt " + descs[0].pluginFormatName + " uid " + String (descs[0].uniqueId));
    String err;
    auto inst = PluginHost::get().create (descs[0], 48000.0, 480, err);
    out ("  create: " + (inst ? String ("ok") : err));
    if (! inst) return 1;
    int n = 0;
    for (auto* p : inst->getParameters()) { if (n++ < 12) out ("    param " + p->getName (40) + " = " + String (p->getValue(), 3)); }
    out ("  params total " + String (inst->getParameters().size()));
    inst->prepareToPlay (48000.0, 480);
    out ("  prepared, ins " + String (inst->getTotalNumInputChannels()) + " outs " + String (inst->getTotalNumOutputChannels()));
    AudioBuffer<float> b (jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), 480);
    MidiBuffer m;
    for (int i = 0; i < 50; ++i) { b.clear(); b.setSample (0, 0, 0.5f); inst->processBlock (b, m); }
    out ("  processed");
    out ("  latency " + String (inst->getLatencySamples()) + " samples (" + String (inst->getLatencySamples() / 48.0, 1) + " ms)");
    {
        // 2 s of a 440 Hz tone at the real block size: does sound come out, and how much later
        inst->releaseResources();
        inst->prepareToPlay (48000.0, 256);
        AudioBuffer<float> t (jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), 256);
        double inRms = 0, outRms = 0; int firstOut = -1;
        for (int k = 0; k < 375; ++k)
        {
            t.clear();
            for (int i = 0; i < 256; ++i)
            {
                const float v = 0.3f * (float) std::sin (MathConstants<double>::twoPi * 440.0 * (k * 256 + i) / 48000.0);
                for (int c = 0; c < 2; ++c) t.setSample (c, i, v);
                inRms += v * v;
            }
            inst->processBlock (t, m);
            for (int i = 0; i < 256; ++i)
            {
                const float o = t.getSample (0, i);
                outRms += o * o;
                if (firstOut < 0 && std::abs (o) > 0.01f) firstOut = k * 256 + i;
            }
        }
        out ("  tone through it at 256 / 48 kHz: out/in level " + String (std::sqrt (outRms / jmax (1.0e-12, inRms)), 2)
             + ", sound starts after " + String (firstOut) + " samples, latency now " + String (inst->getLatencySamples()));
    }
    MemoryBlock st; inst->getStateInformation (st);
    out ("  state " + String ((int) st.getSize()) + " bytes");
    logFile.getSiblingFile (File (pluginPath).getFileNameWithoutExtension() + ".state.bin").replaceWithData (st.getData(), st.getSize());
    inst->releaseResources();
    inst.reset();
    out ("LOADTEST DONE");
    return 0;
}

bool padWavesSelfCheck (const File&, String&);   // MainComponent.cpp
bool runExtrasSelfTest (Engine&, const std::function<void (const String&)>&);   // ExtrasTest.cpp

int runBridgeSelfTest (const File& logFile, bool withEditor, bool withEditorHold = false);   // below

// VoxDeck.exe --selftest playlist-stream <log>
// Plays a steady 440 Hz tone through the playlist in real time (one 256-sample block every 5.3 ms, like the
// audio callback) and counts what a listener would hear as crackle: gaps (8+ samples of silence) and clicks
// (a jump in the waveform). Cases: 48 kHz file, 44.1 kHz file (resampled), live pitch moves, a loop region
// cutting through the clip, and the whole-song loop.
static int runPlaylistStreamTest (const File& logFile)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    AudioFormatManager fm;
    fm.registerBasicFormats();
    auto dir = logFile.getParentDirectory().getChildFile ("stream-test");
    dir.createDirectory();

    auto writeTone = [&] (double rate, double seconds) -> File
    {
        auto f = dir.getChildFile ("tone-" + String ((int) rate) + ".wav");
        f.deleteFile();
        std::unique_ptr<OutputStream> os (f.createOutputStream().release());
        std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (os.get(), rate, 2, 24, {}, 0));
        if (w == nullptr) return {};
        os.release();
        const int n = (int) (rate * seconds);
        AudioBuffer<float> b (2, n);
        for (int i = 0; i < n; ++i)
        {
            const float v = 0.5f * (float) std::sin (MathConstants<double>::twoPi * 440.0 * i / rate);
            b.setSample (0, i, v); b.setSample (1, i, v);
        }
        w->writeFromAudioSampleBuffer (b, 0, n);
        return f;
    };
    const File t48 = writeTone (48000.0, 30.0), t44 = writeTone (44100.0, 30.0);
    if (! t48.existsAsFile() || ! t44.existsAsFile()) { out ("could not write test tones"); return 1; }

    struct Result { int gaps = 0, clicks = 0, wraps = 0; float peak = 0.0f; };
    // setup(arr) builds the arrangement; during(block, arr, player) may edit it while playing
    auto play = [&] (const File& f, double seconds, std::function<void (Playlist::Arrangement&)> setup,
                     std::function<bool (int, Playlist::Arrangement&)> during, bool clicksMatter) -> Result
    {
        Playlist::Arrangement arr;
        arr.bpm = 140.0;
        arr.addFile (f, 0, 0.0, fm);
        if (setup) setup (arr);
        Playlist::Player pl (fm);
        const int bs = 256;
        pl.prepare (48000.0, bs);
        pl.sync (arr);
        pl.setPositionBeats (0.0);
        pl.play();
        const int blocks = (int) (seconds * 48000.0 / bs);
        AudioBuffer<float> blk (2, bs);
        Result r;
        float x1 = 0.0f, x2 = 0.0f;
        int quiet = 0;
        double lastBeat = 0.0;
        const double t0 = Time::getMillisecondCounterHiRes();
        for (int k = 0; k < blocks; ++k)
        {
            // real-time pacing: block k is due at k * 5.33 ms
            const double due = t0 + k * (1000.0 * bs / 48000.0);
            while (Time::getMillisecondCounterHiRes() < due) Thread::sleep (1);
            if (during && during (k, arr)) pl.sync (arr);
            blk.clear();
            pl.render (blk, bs);
            const double beat = pl.positionBeats();
            if (beat < lastBeat - 0.5) ++r.wraps;
            lastBeat = beat;
            for (int i = 0; i < bs; ++i)
            {
                const float x = blk.getSample (0, i);
                r.peak = jmax (r.peak, std::abs (x));
                const bool started = k > 2;   // skip the 64-sample declick ramp at the very start
                if (started)
                {
                    if (std::abs (x) < 1.0e-4f) { if (++quiet == 8) ++r.gaps; }
                    else quiet = 0;
                    if (clicksMatter && std::abs (x - 2.0f * x1 + x2) > 0.02f) ++r.clicks;
                }
                x2 = x1; x1 = x;
            }
        }
        pl.stop();
        return r;
    };

    bool bad = false;
    auto report = [&] (const String& name, const Result& r, bool wantWraps)
    {
        const bool ok = r.gaps == 0 && r.clicks == 0 && r.peak > 0.3f && (! wantWraps || r.wraps > 0);
        out (name + ": gaps " + String (r.gaps) + ", clicks " + String (r.clicks) + ", loops " + String (r.wraps)
             + ", peak " + String (r.peak, 2) + (ok ? "  ok" : "  FAIL"));
        if (! ok) bad = true;
    };

    report ("48 kHz file, 8 s", play (t48, 8.0, {}, {}, true), false);
    report ("44.1 kHz file (resampled), 8 s", play (t44, 8.0, {}, {}, true), false);
    // live pitch moves: -1 semitone every 0.4 s, like dragging the PITCH knob down
    report ("44.1 kHz file, pitch knob moving while it plays", play (t44, 8.0, {}, [] (int k, Playlist::Arrangement& a)
    {
        if (k % 75 != 0 || k == 0) return false;
        a.clips.front().pitchSemis = jmax (-12, a.clips.front().pitchSemis - 1);
        return true;
    }, true), false);
    // a loop region inside the clip: gaps only (the waveform legitimately jumps at the loop point)
    report ("loop region beats 2-6 inside the clip", play (t44, 8.0, [] (Playlist::Arrangement& a)
    {
        a.loopStart = 2.0; a.loopEnd = 6.0; a.loopSet = a.loopOn = true;
        a.clips.front().startBeat = 0.0;
    }, {}, false), true);
    // LOOP on with no region: the whole song repeats. A clip filling both bars plays straight through the wrap...
    report ("whole-song loop, clip fills the song (2 bars)", play (t48, 8.0, [] (Playlist::Arrangement& a)
    {
        a.clips.front().lengthBeats = 8.0;
        a.loopOn = true;
    }, {}, false), true);
    // ...and a shorter one leaves its natural silence before the bar line, then starts again on time with no gap
    {
        auto r = play (t48, 8.0, [] (Playlist::Arrangement& a)
        {
            a.clips.front().lengthBeats = 7.0;   // the song end rounds up to 8 beats: 0.43 s of real silence per pass
            a.loopOn = true;
        }, {}, false);
        const bool ok = r.wraps > 0 && r.gaps <= r.wraps + 1 && r.clicks == 0;
        out ("whole-song loop, clip ends before the bar: silences " + String (r.gaps) + " for " + String (r.wraps)
             + " loops (one each = only the real tail)" + (ok ? "  ok" : "  FAIL"));
        if (! ok) bad = true;
    }

    // a session with the accidental quarter-beat loop at bar 5 loads with the loop off
    {
        Playlist::Arrangement a;
        auto x = parseXML ("<Playlist bpm=\"140.0\" loopStart=\"16.0\" loopEnd=\"16.25\" loopOn=\"1\"/>");
        a.fromXml (*x);
        const bool ok = ! a.loopOn && ! a.loopSet;
        out (String ("Accidental 0.25-beat loop from an old session is dropped") + (ok ? "  ok" : "  FAIL"));
        if (! ok) bad = true;
    }
    dir.deleteRecursively();
    out (bad ? "PLAYLIST STREAM: FAIL" : "PLAYLIST STREAM: ALL OK");
    return bad ? 1 : 0;
}

// VoxDeck.exe --selftest playlist-tools <log>
// The FL-style playlist tools. Part 1 runs the PlaylistTools edits on a bare Arrangement (slice, pencil, paint,
// delete, mute, slip); part 2 drives a real PlaylistComp with mouse events - the same handlers a click goes
// through - and checks each stroke is one undo step. No audio devices are opened.
static int runPlaylistToolsTest (const File& logFile)
{
    StringArray log;
    int fails = 0, checks = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { ++checks; if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto approx = [] (double a, double b) { return std::abs (a - b) < 1.0e-6; };
    AudioFormatManager fm;
    fm.registerBasicFormats();
    auto dir = logFile.getParentDirectory().getChildFile ("tools-test");
    dir.createDirectory();
    const auto wav = dir.getChildFile ("tone-8s.wav");
    {
        wav.deleteFile();
        std::unique_ptr<OutputStream> os (wav.createOutputStream().release());
        std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (os.get(), 48000.0, 1, 16, {}, 0));
        if (w == nullptr) { out ("could not write the test file"); return 1; }
        os.release();
        AudioBuffer<float> b (1, 48000 * 8);
        for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.3f * (float) std::sin (i * 0.05));
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    using namespace PlaylistTools;

    out ("Part 1: the edits on an Arrangement (120 BPM: 1 beat = 0.5 s; the file is 8 s = 16 beats)");
    {
        Playlist::Arrangement a;
        a.bpm = 120.0;
        auto* c0 = a.addFile (wav, 0, 0.0, fm);
        check (c0 != nullptr && approx (c0->lengthBeats, 16.0), "a clip for the 8 s file is 16 beats long");
        const int id0 = c0 != nullptr ? c0->id : -1;
        const auto before = a.toXml()->toString();

        // slice
        const int right = split (a, id0, 4.0);
        auto* L = a.find (id0); auto* R = a.find (right);
        check (right > 0 && L != nullptr && R != nullptr && approx (L->lengthBeats, 4.0) && approx (R->startBeat, 4.0) && approx (R->lengthBeats, 12.0) && approx (R->offsetSec, 2.0),
               "slice at beat 4: 4 + 12 beats, the right part starts 2 s into the file");
        check (split (a, id0, 0.0) < 0 && split (a, id0, 4.0) < 0, "slicing on a clip's edge does nothing");
        {
            Playlist::Arrangement r; r.bpm = 120.0;
            auto* rc = r.addFile (wav, 0, 0.0, fm); rc->reverse = true; const int rid = rc->id;
            const int rr = split (r, rid, 4.0);
            check (rr > 0 && approx (r.find (rid)->offsetSec, 6.0) && approx (r.find (rr)->offsetSec, 0.0), "slicing a reversed clip: the left part is the file's end (offset 6 s), the right its start");
        }
        // pencil
        const auto brush = *a.find (right);
        const int p1 = place (a, brush, 1, 2.0);
        check (p1 > 0 && a.find (p1)->track == 1 && approx (a.find (p1)->startBeat, 2.0) && approx (a.find (p1)->lengthBeats, 12.0), "pencil: a copy of the brush on track 2 at beat 2, same length");
        setLength (a, p1, brush, 3.0);
        check (approx (a.find (p1)->lengthBeats, 3.0), "pencil drag: length set to 3 beats");
        setLength (a, p1, brush, 100.0);
        check (approx (a.find (p1)->lengthBeats, 12.0), "pencil drag past the file's end stops at the end (12 beats left after the 2 s offset)");
        const int p2 = place (a, brush, 99, -3.0);
        check (p2 > 0 && a.find (p2)->track == (int) a.tracks.size() - 1 && approx (a.find (p2)->startBeat, 0.0), "pencil off the grid lands on the last track at beat 0");
        // paint
        const auto four = *a.find (id0);   // 4 beats long
        auto painted = paint (a, four, 2, 0.0, 15.0);
        check (painted.size() == 4, "paint beats 0 -> 15 with a 4-beat clip: 4 copies back to back (got " + String (painted.size()) + ")");
        bool backToBack = painted.size() == 4;
        for (int i = 0; i < painted.size() && backToBack; ++i) backToBack = approx (a.find (painted[i])->startBeat, 4.0 * i);
        check (backToBack, "painted copies sit at beats 0, 4, 8, 12");
        check (paint (a, four, 2, 0.0, 15.0).isEmpty(), "painting over the same stretch adds nothing (slots are taken)");
        check (paint (a, four, 3, 8.0, 1.0).size() == 3, "painting leftwards from beat 8 fills 0, 4 and 8");
        // delete
        const auto n = a.clips.size();
        check (erase (a, painted) == 4 && a.clips.size() == n - 4, "delete removes the 4 painted clips");
        // mute
        check (setMute (a, right, true) && a.find (right)->mute, "mute: the clip is muted");
        {
            Playlist::Arrangement back; back.fromXml (*a.toXml());
            check (back.find (right) != nullptr && back.find (right)->mute, "the mute survives the session / undo round trip");
        }
        check (! setMute (a, 99999, true), "muting a clip that isn't there is refused");
        // slip
        const auto orig = *a.find (right);   // offset 2 s, 6 s long, file 8 s: it can slide 0..2 s
        check (approx (slip (a, right, orig, 2.0), 1.0), "slip +2 beats: the sound starts 1 s earlier in the file (offset 2 -> 1 s)");
        check (approx (slip (a, right, orig, -10.0), 2.0), "slip can't run past the file's end (offset stays 2 s)");
        check (approx (slip (a, right, orig, 10.0), 0.0), "slip can't run past the file's start (offset 0)");
        check (approx (a.find (right)->startBeat, 4.0) && approx (a.find (right)->lengthBeats, 12.0), "slip leaves the clip where it is");
        // undo representation: the session XML brings everything back
        Playlist::Arrangement undone; undone.fromXml (*parseXML (before));
        check (undone.clips.size() == 1 && undone.toXml()->toString() == before, "restoring the saved state gives back the single clip");
        // keys
        check (toolForKey ('p') == Pencil && toolForKey ('B') == Paint && toolForKey ('c') == Slice && toolForKey ('D') == Erase
               && toolForKey ('t') == Mute && toolForKey ('S') == Slip && toolForKey ('z') == Zoom && toolForKey ('e') == Select && toolForKey ('x') < 0,
               "FL keys: E P B C D T S Z");
    }

    out ("Part 2: a PlaylistComp driven with mouse events");
    {
        Engine engine;
        auto& a = engine.arrangement;
        a.clips.clear();
        a.bpm = 120.0;
        PlaylistComp pl (engine);
        pl.setSize (1400, 420);
        pl.pxPerBeat = 22.0;
        auto* c0 = a.addFile (wav, 0, 0.0, fm);
        int id0 = c0 != nullptr ? c0->id : -1;
        pl.changed();
        auto src = Desktop::getInstance().getMainMouseSource();
        const ModifierKeys left (ModifierKeys::leftButtonModifier), rightBtn (ModifierKeys::rightButtonModifier);
        auto ev = [&] (Point<float> p, Point<float> down, ModifierKeys m, bool dragged)
        {
            return MouseEvent (src, p, m, MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &pl, &pl, Time::getCurrentTime(), down, Time::getCurrentTime(), 1, dragged);
        };
        auto click = [&] (Point<float> p, ModifierKeys m = ModifierKeys (ModifierKeys::leftButtonModifier))
        {
            pl.mouseDown (ev (p, p, m, false));
            pl.mouseUp (ev (p, p, ModifierKeys(), false));
        };
        auto stroke = [&] (Point<float> from, Point<float> to)
        {
            pl.mouseDown (ev (from, from, left, false));
            for (int i = 1; i <= 8; ++i) pl.mouseDrag (ev (from + (to - from) * (i / 8.0f), from, left, true));
            pl.mouseUp (ev (to, from, ModifierKeys(), true));
        };
        const int u0 = pl.undoDepth();

        pl.setTool (Slice);
        click (pl.pointFor (6.1, 0));   // snaps to beat 6
        check (a.clips.size() == 2 && a.find (id0) != nullptr && approx (a.find (id0)->lengthBeats, 6.0), "Slice click at beat ~6.1: cut on the beat grid at 6 (" + String ((int) a.clips.size()) + " clips)");
        check (pl.undoDepth() == u0 + 1, "  ... one undo step");
        pl.undo();
        check (a.clips.size() == 1 && approx (a.clips.front().lengthBeats, 16.0), "  ... Ctrl+Z puts the clip back whole");
        pl.setTool (Slice);
        pl.mouseDown (ev (pl.pointFor (6.1, 0), pl.pointFor (6.1, 0), ModifierKeys (ModifierKeys::leftButtonModifier | ModifierKeys::altModifier), false));
        pl.mouseUp (ev (pl.pointFor (6.1, 0), pl.pointFor (6.1, 0), ModifierKeys (ModifierKeys::altModifier), false));
        double cut = 0.0; for (auto& c : a.clips) if (c.startBeat > 0.0) cut = c.startBeat;
        check (a.clips.size() == 2 && std::abs (cut - 6.1) < 0.05, "Alt + Slice: cut exactly where clicked (beat " + String (cut, 2) + ")");
        pl.undo();

        // pencil: brush = the clip clicked last
        pl.setTool (Select);
        click (pl.clipCentre (a.clips.front().id));
        pl.setTool (Pencil);
        const auto n0 = a.clips.size();
        stroke (pl.pointFor (20.0, 1), pl.pointFor (26.0, 1));
        const Playlist::Clip* drawn = nullptr;
        for (auto& c : a.clips) if (c.track == 1) drawn = &c;
        check (a.clips.size() == n0 + 1 && drawn != nullptr && approx (drawn->startBeat, 20.0) && approx (drawn->lengthBeats, 6.0),
               "Pencil: click at beat 20 on track 2 and drag to 26 -> a 6-beat copy");
        click (pl.pointFor (40.0, 1));
        check (a.clips.size() == n0 + 2, "Pencil click: another copy, the brush's full length");

        // paint along track 4 with a 4-beat brush (undo reloads the arrangement, which renumbers the clips: find it again)
        for (auto& c : a.clips) if (c.track == 0) id0 = c.id;
        a.find (id0)->lengthBeats = 4.0;
        pl.setTool (Select);
        click (pl.clipCentre (id0));
        pl.setTool (Paint);
        const auto n1 = a.clips.size();
        const int u1 = pl.undoDepth();
        stroke (pl.pointFor (0.0, 3), pl.pointFor (15.0, 3));
        int onTrack4 = 0; for (auto& c : a.clips) if (c.track == 3) ++onTrack4;
        check (onTrack4 == 4 && a.clips.size() == n1 + 4, "Paint: dragging beats 0 -> 15 on track 4 paints 4 copies (" + String (onTrack4) + ")");
        check (pl.undoDepth() == u1 + 1, "  ... the whole stroke is one undo step");

        // delete by dragging across track 4
        pl.setTool (Erase);
        stroke (pl.pointFor (1.0, 3), pl.pointFor (14.0, 3));
        onTrack4 = 0; for (auto& c : a.clips) if (c.track == 3) ++onTrack4;
        check (onTrack4 == 0, "Delete: dragging over track 4 deletes all 4 painted clips");
        pl.undo();
        onTrack4 = 0; for (auto& c : a.clips) if (c.track == 3) ++onTrack4;
        check (onTrack4 == 4, "  ... and one Ctrl+Z brings all 4 back");

        // mute: click toggles, drag mutes several
        for (auto& c : a.clips) if (c.track == 0) id0 = c.id;
        pl.setTool (Mute);
        click (pl.clipCentre (id0));
        check (a.find (id0)->mute, "Mute: click mutes the clip");
        click (pl.clipCentre (id0));
        check (! a.find (id0)->mute, "  ... click again unmutes it");
        stroke (pl.pointFor (1.0, 3), pl.pointFor (14.0, 3));
        int mutedOn4 = 0; for (auto& c : a.clips) if (c.track == 3 && c.mute) ++mutedOn4;
        check (mutedOn4 == 4, "  ... dragging across track 4 mutes all 4 (" + String (mutedOn4) + ")");

        // slip: drag inside the long pencil clip; it stays put, its audio moves
        const Playlist::Clip* sc = nullptr;
        for (auto& c : a.clips) if (c.track == 1 && approx (c.startBeat, 40.0)) sc = &c;
        if (sc != nullptr)
        {
            const int sid = sc->id;
            a.find (sid)->offsetSec = 2.0; a.find (sid)->lengthBeats = 8.0;   // 4 s of the 8 s file, 2 s in: 2 s of room each way
            pl.changed();
            pl.setTool (Slip);
            const auto from = pl.clipCentre (sid);
            stroke (from, from.translated (2.0f * (float) pl.pxPerBeat, 0.0f));
            check (approx (a.find (sid)->offsetSec, 1.0) && approx (a.find (sid)->startBeat, 40.0), "Slip: dragging 2 beats right moves the audio (offset 2 -> " + String (a.find (sid)->offsetSec, 2) + " s), the clip stays at beat 40");
        }
        else check (false, "Slip: no clip to slip");

        // zoom: click in, right-click out
        pl.setTool (Zoom);
        const double z0 = pl.pxPerBeat;
        click (pl.pointFor (8.0, 0));
        check (pl.pxPerBeat > z0 * 1.4, "Zoom: click zooms in (" + String (z0, 1) + " -> " + String (pl.pxPerBeat, 1) + " px per beat)");
        click (pl.pointFor (8.0, 0), rightBtn);
        check (std::abs (pl.pxPerBeat - z0) < 0.01, "  ... right-click zooms back out");

        // the tool keys need the playlist to have the keyboard
        pl.setTool (Select);
        pl.keyPressed (KeyPress ('c'));
        check (pl.getTool() == Select, "C does nothing while the playlist doesn't have keyboard focus");
        pl.setTool (Select);
        pl.mouseDown (ev ({ 5.0f, 5.0f }, { 5.0f, 5.0f }, rightBtn, false));   // nothing left open
        pl.mouseUp (ev ({ 5.0f, 5.0f }, { 5.0f, 5.0f }, ModifierKeys(), false));

        // Channel settings open: Space still plays / pauses, and doesn't press a button in the window
        {
            int toggles = 0;
            pl.onTogglePlay = [&toggles] { ++toggles; };
            auto* cl = a.addFile (wav, 1, 0.0, fm);
            pl.changed();
            pl.openClipSettings (cl != nullptr ? cl->id : -1);
            auto* w = pl.clipSettingsWindow();
            check (w != nullptr, "Channel settings opens");
            if (w != nullptr)
            {
                int grabbers = 0, editors = 0;
                Array<bool> before;
                std::function<void (Component&)> walk = [&] (Component& c)
                {
                    for (auto* ch : c.getChildren())
                    {
                        if (dynamic_cast<TextEditor*> (ch) != nullptr) ++editors;
                        else if ((dynamic_cast<Button*> (ch) != nullptr || dynamic_cast<Slider*> (ch) != nullptr || dynamic_cast<ComboBox*> (ch) != nullptr)
                                 && (ch->getWantsKeyboardFocus() || ch->getMouseClickGrabsKeyboardFocus()))
                        {   // the controls that would react to Space themselves (press, nudge, open)
                            ++grabbers;
                            out ("        keeps the keyboard: " + String (typeid (*ch).name()) + " '" + ch->getName() + "' parent " + String (typeid (*ch->getParentComponent()).name()));
                        }
                        if (auto* b = dynamic_cast<Button*> (ch)) before.add (b->getToggleState());
                        walk (*ch);
                    }
                };
                walk (*w->getContentComponent());
                check (grabbers == 0, "no button / knob / list in Channel settings keeps the keyboard (" + String (grabbers) + " do)");
                check (editors >= 1, "...the name box still does, so names can have spaces");
                const auto st0 = cl->reverse, nm0 = cl->normalize, mu0 = cl->mute;
                w->keyPressed (KeyPress (KeyPress::spaceKey));
                check (toggles == 1, "Space in Channel settings: play");
                w->keyPressed (KeyPress (KeyPress::spaceKey));
                check (toggles == 2, "Space again: pause");
                auto* c2 = a.find (cl->id);
                check (c2 != nullptr && c2->reverse == st0 && c2->normalize == nm0 && c2->mute == mu0, "...and no clip setting changed");
            }
            pl.onTogglePlay = nullptr;
        }
        a.clips.clear();
        engine.playlist.sync (a);
    }
    dir.deleteRecursively();
    out (String (checks - fails) + " / " + String (checks) + " checks passed");
    out (fails == 0 ? "PLAYLIST TOOLS: ALL OK" : "PLAYLIST TOOLS: FAIL");
    return fails == 0 ? 0 : 1;
}
int runMashupSelfTest (const File& logFile);   // MashupTest.cpp

// VoxDeck.exe --selftest fifo-splice <log>
// A bridge FIFO (app capture / B1 / B2) carrying a steady 440 Hz tone; the reading side stalls for 200 ms like
// a CPU hiccup, the buffer over-fills and the reader skips ahead. A hard jump there was a pop; the splice must be
// no bigger a step than the tone's own, and the tone must come back.
static int runFifoSpliceTest (const File& logFile)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    DriftFifo f (48000);
    f.setProducerRate (48000.0);
    f.setProducerBlock (480);
    const int pb = 480, cb = 256;
    double ph = 0.0;
    const double w = MathConstants<double>::twoPi * 440.0 / 48000.0;
    std::vector<float> pl (pb), pr (pb), cl (cb), cr (cb);
    auto produce = [&]
    {
        for (int i = 0; i < pb; ++i) { pl[i] = pr[i] = (float) (0.5 * std::sin (ph)); ph += w; }
        f.push (pl.data(), pr.data(), pb);
    };
    // the clean tone's largest step between samples
    const float cleanStep = (float) (0.5 * 2.0 * std::sin (w / 2.0));
    double produced = 0.0, consumed = 0.0;
    float last = 0.0f, worstStep = 0.0f, worstAtSplice = 0.0f;
    int spliceBlock = -1, blocks = 0;
    bool stalled = false;
    for (int k = 0; k < 4000; ++k)
    {
        // keep both clocks in step: 480-frame pushes against 256-frame pulls
        while (produced <= consumed + 2000) { produce(); produced += pb; }
        if (k == 1500 && ! stalled)
        {
            // stall: the producer keeps delivering 200 ms while the consumer doesn't pull
            for (int i = 0; i < 20; ++i) { produce(); produced += pb; }
            stalled = true;
        }
        const int before = f.getSplices();
        const bool ok = f.pull (cl.data(), cr.data(), cb, 48000.0);
        consumed += cb;
        if (! ok) { last = cl[cb - 1]; continue; }
        ++blocks;
        const bool spliceNow = f.getSplices() != before;
        if (spliceNow) spliceBlock = k;
        for (int i = 0; i < cb; ++i)
        {
            const float step = std::abs (cl[i] - last);
            if (k > 50) worstStep = jmax (worstStep, step);
            if (spliceNow) worstAtSplice = jmax (worstAtSplice, step);
            last = cl[i];
        }
    }
    const bool spliced = f.getSplices() > 0;
    const bool smooth = worstAtSplice <= cleanStep * 1.6f && worstStep <= cleanStep * 1.6f;
    out ("Clean tone step " + String (cleanStep, 4) + ", worst step anywhere " + String (worstStep, 4) + " (" + String (worstStep / cleanStep, 2)
         + "x), at the splice " + String (worstAtSplice, 4) + " (" + String (worstAtSplice / cleanStep, 2) + "x)");
    out ("Splices " + String (f.getSplices()) + " (block " + String (spliceBlock) + "), underruns " + String (f.getUnderruns()) + ", blocks out " + String (blocks));
    const bool okAll = spliced && smooth;
    out (okAll ? "FIFO SPLICE: ALL OK" : "FIFO SPLICE: FAIL");
    return okAll ? 0 : 1;
}
int runStemsSelfTest (const String& which, const File& logFile);   // StemsTest.cpp
int runQuickFxTest (const File& logFile);                          // QuickFxTest.cpp

// VoxDeck.exe --selftest monitor-default <log> [<session.xml to load a copy of>]
// You hear your processed voice: a session saved with the zero-latency monitor (not picked on purpose) loads on the
// full chain; one where the user picked it keeps it; starter scenes don't switch it.
int runMonitorDefaultTest (const File& logFile, const File& sessionCopy)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto loadWith = [&] (const String& mixerAttrs) -> int
    {
        const auto f = logFile.getSiblingFile ("monitor-session.xml");
        f.replaceWithText ("<VoxDeck><Mixer " + mixerAttrs + "/></VoxDeck>");
        Engine::sessionOverride = f;
        Engine e;
        e.load();
        return e.monitorMode.load();
    };
    check (loadWith ("monitor=\"1\"") == 0, "saved zero-latency, never picked on purpose -> loads on the full chain");
    check (loadWith ("monitor=\"2\"") == 0, "saved dry, never picked -> full chain");
    check (loadWith ("monitor=\"1\" monitorChosen=\"1\"") == 1, "picked on purpose -> kept");
    if (sessionCopy.existsAsFile())
    {
        Engine::sessionOverride = sessionCopy;
        Engine e;
        e.load();
        check (e.monitorMode.load() == 0, "the user's own session (a copy) loads on the full chain");
        e.scenes.ensureStarters();
        for (auto& sc : e.scenes.scenes) { e.scenes.recall (sc.id, false); check (e.monitorMode.load() == 0, "scene \"" + sc.name + "\" keeps the full chain"); }
    }
    // YOU IN HEADPHONES: +6 dB raises only the mic's A1 copy; Discord (B1) hears exactly the same
    {
        Engine::sessionOverride = logFile.getSiblingFile ("monitor-session.xml");
        Engine e;
        e.prepareAll (48000.0, 480);
        for (int st = 0; st < NumStrips; ++st) for (int b = 0; b < NumBuses; ++b) { e.strips[st].route[b] = false; e.routeSmooth[st][b] = 0.0f; }
        for (int b : { (int) BusA1, (int) BusB1 }) { e.strips[StripMic].route[b] = true; e.routeSmooth[StripMic][b] = 1.0f; }
        e.strips[StripMic].mute = false; e.strips[StripMic].gainDb = 0.0f; e.micFxBypass = true; e.monitorMode = 0;
        for (auto& b : e.buses) { b.gainDb = 0.0f; b.mute = false; }
        std::vector<float> in (480), o0 (480), o1 (480);
        const float* ins[2] = { in.data(), in.data() };
        float* outs[2] = { o0.data(), o1.data() };
        auto rms = [&] (bool a1, float hearDb)
        {
            e.asioActive = a1;   // the main output carries A1 with ASIO, B1 without
            e.micHearDb = hearDb;
            double sum = 0.0; int cnt = 0;
            for (int k = 0; k < 40; ++k)
            {
                for (int i = 0; i < 480; ++i) in[(size_t) i] = 0.25f * (float) std::sin ((k * 480 + i) * 0.05);
                e.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
                if (k >= 10) for (float v : o0) { sum += v * v; ++cnt; }
            }
            return Decibels::gainToDecibels ((float) std::sqrt (sum / jmax (1, cnt)), -120.0f);
        };
        const float b1At0 = rms (false, 0.0f), a1At0 = rms (true, 0.0f), a1At6 = rms (true, 6.0f), b1At6 = rms (false, 6.0f), a1AtM12 = rms (true, -12.0f);
        out ("  levels: B1 " + String (b1At0, 2) + " dB, A1 " + String (a1At0, 2) + " dB at 0; A1 " + String (a1At6, 2) + " / B1 " + String (b1At6, 2) + " at +6; A1 " + String (a1AtM12, 2) + " at -12");
        check (std::abs (a1At0 - b1At0) < 0.05f, "at 0 dB you hear your voice as loud as Discord gets it");
        check (std::abs ((a1At6 - a1At0) - 6.0f) < 0.1f, "YOU +6 dB: your headphones 6 dB louder");
        check (std::abs (b1At6 - b1At0) < 0.05f, "...and Discord exactly the same");
        check (std::abs ((a1AtM12 - a1At0) + 12.0f) < 0.1f, "YOU -12 dB: 12 dB quieter in your headphones");
    }
    out (fails == 0 ? "MONITOR DEFAULT: ALL OK" : "MONITOR DEFAULT: FAIL");
    return fails == 0 ? 0 : 1;
}

// VoxDeck.exe --selftest rack-drop <log>
// Dropping a sound that is already a pad onto the channel rack must not make another pad - by every route a
// drop arrives: an in-app drag ("file:" from the browser / Play Area, "clip:" from the playlist), a Windows file
// drop, the browser's / playlist's "Add to the Channel Rack", a different-case path, and the same file twice in
// one drop. New sounds still get added. A real BoardComp, no audio devices.
// --selftest crop <log>: the crop writer, click-to-stop previews, drag-out file lookup, update-download cleanup.
// Everything happens in a folder next to the log; no audio device is opened.
// --selftest app-defaults <log>: a PC without Voicemeeter. The APP strips must not end up capturing the whole
// default output (everything you hear on SPOTIFY), and strips you set yourself must stay as they are.
static int runBugReportTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    Engine e;
    e.strips[StripApp1 + 1].route[BusB1] = true;   // a routing mistake the report must list (DISCORD sent to B1)
    const auto t = MainComponent::bugReportText (e);
    logFile.getSiblingFile ("bug-report-sample.txt").replaceWithText (t);
    for (auto* sec : { "SYSTEM, AUDIO AND ROUTING", "Routing:", "AUDIO DEVICES WINDOWS HAS", "APPS PLAYING SOUND", "APP STRIPS", "EVERY SETTING", "Session file:" })
        check (t.contains (sec), String ("has ") + sec);
    const auto home = File::getSpecialLocation (File::userHomeDirectory).getFullPathName();
    check (! t.containsIgnoreCase (home), "the Windows user folder is hidden");
    check (t.contains ("%USERPROFILE%"), "paths say %USERPROFILE% instead");
    bool longLine = false;
    for (auto& l : StringArray::fromLines (t)) longLine = longLine || l.length() > 4000;
    check (! longLine, "no huge plugin blobs");
    check (t.length() < 400000, "a sensible size (" + String (t.length()) + " chars)");
    auto img = MainComponent::renderBugReport (e);
    check (img.isValid() && img.getWidth() >= 800, "the window renders");
    FileOutputStream os (logFile.getSiblingFile ("bug-report.png"));
    if (os.openedOk()) { os.setPosition (0); os.truncate(); PNGImageFormat().writeImageToStream (img, os); }
    out (fails == 0 ? "BUG REPORT: ALL OK" : "BUG REPORT: FAIL");
    return fails == 0 ? 0 : 1;
}

// --selftest auto-fix <log>: Menu > Fix my setup automatically (Engine::autoFixSetup, EngineFix.cpp) on a setup like a
// real bug report: ASIO, Voicemeeter running too, the APP strips loopbacking Voicemeeter devices, Windows' default output
// = VoiceMeeter Aux Input (every app lands on DISCORD), DISCORD on B1, SPOTIFY routed nowhere, Discord playing into
// CABLE Input, a stereo mic. Test engines (no audio device, applyDevices() never called), made-up RoutingFacts.
static int runAutoFixTest (const File& logFile)
{
    using P = Engine::RoutingProblem;
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto exeOf = [] (const AppSource& s) { return s.targets.size() == 1 ? s.targets.front().exe : String ("(" + String ((int) s.targets.size()) + " targets)"); };
    auto keys = [] (const std::vector<P>& v) { StringArray k; for (auto& p : v) k.add (p.key); return k.isEmpty() ? String ("none") : k.joinIntoString (", "); };
    auto fixable = [] (const std::vector<P>& v)
    {
        StringArray k;
        for (auto& p : v)
            if (p.fixLabel.isNotEmpty() && p.fix != P::FixNone && p.fix != P::FixInstallCable && p.fix != P::FixSoundSettings) k.add (p.key);
        return k;
    };
    auto mentions = [] (const StringArray& lines, const String& what) { for (auto& l : lines) if (l.containsIgnoreCase (what)) return true; return false; };
    auto dump = [&] (const Engine::FixReport& r)
    {
        for (auto& c : r.changed) out ("        changed: " + c);
        for (auto& y : r.youDo) out ("        you do:  " + y);
    };

    const String audiobox = "Speakers (AudioBox USB 96)", cable = "CABLE Input (VB-Audio Virtual Cable)";
    const String vaio3 = "VoiceMeeter VAIO3 Input (VB-Audio VoiceMeeter VAIO3)", aux = "VoiceMeeter Aux Input (VB-Audio VoiceMeeter AUX VAIO)",
                 vaio = "VoiceMeeter Input (VB-Audio VoiceMeeter VAIO)";
    Engine::RoutingFacts f;
    f.outs = { audiobox, cable, vaio3, aux, vaio };
    f.defaultOut = aux;
    f.appDevices.push_back ({ "Discord.exe", StringArray (cable) });   // Discord's Output Device is the cable
    f.appDevices.push_back ({ "chrome.exe", StringArray (aux) });      // on Default = VoiceMeeter Aux Input
    f.appDevices.push_back ({ "Spotify.exe", StringArray (vaio) });
    f.appsKnown = true;
    f.perAppCapture = true;
    f.voicemeeter = { "voicemeeter8.exe" };
    auto friendSetup = [&] (Engine& e)
    {
        e.devices.type = "ASIO"; e.devices.asioDriver = "AudioBox ASIO Driver";
        e.devices.b1Out = cable;
        e.devices.micChannels = 2;                                               // stereo: a single mic in one ear
        for (int b = 0; b < NumBuses; ++b) e.strips[StripMic].route[b] = b == BusB1;   // MIC on B1 only
        e.devices.apps[0].device = vaio3; e.devices.apps[1].device = aux; e.devices.apps[2].device = vaio;   // the Voicemeeter defaults
        for (int a = 0; a < NumApps; ++a) { e.devices.apps[a].on = true; e.devices.apps[a].sourceType = AppCap::SourceDevice; }
        e.strips[StripApp1 + 1].route[BusB1] = true;                             // DISCORD on B1: friends hear themselves
        for (int b = 0; b < NumBuses; ++b) e.strips[StripApp1 + 2].route[b] = false;   // SPOTIFY routed nowhere
    };

    out ("1. The bug report's setup (per-app capture)");
    {
        Engine e;
        friendSetup (e);
        out ("    before: " + keys (e.routingProblems (f)));
        const auto r = e.autoFixSetup (f);
        dump (r);
        const auto& d = e.devices.apps;
        check (d[0].on && d[0].sourceType == AppCap::SourceEverything && d[0].label == "DESKTOP", "DESKTOP: everything else");
        check (d[1].on && d[1].sourceType == AppCap::SourceApps && exeOf (d[1]) == "Discord.exe" && d[1].label == "DISCORD", "DISCORD: Discord.exe (" + exeOf (d[1]) + ")");
        check (d[2].on && d[2].sourceType == AppCap::SourceApps && exeOf (d[2]) == "Spotify.exe" && d[2].label == "SPOTIFY", "SPOTIFY: Spotify.exe (" + exeOf (d[2]) + ")");
        bool labels = true, a1 = false, onDevice = false;
        for (int a = 0; a < NumApps; ++a)
        {
            labels = labels && e.strips[StripApp1 + a].label == d[a].label;
            a1 = a1 || e.strips[StripApp1 + a].route[BusA1].load();
            onDevice = onDevice || d[a].device.isNotEmpty();
        }
        check (labels, "the strips show the same labels");
        check (! a1, "A1 is off on all three (the apps play to the headphones themselves)");
        check (! onDevice, "no strip loopbacks a Voicemeeter device any more");
        check (! e.strips[StripApp1 + 1].route[BusB1].load(), "DISCORD is not on B1");
        check (e.strips[StripMic].route[BusB1].load(), "MIC is still on B1");
        check (e.devices.micChannels == 0, "the mic is mono (micChannels " + String (e.devices.micChannels) + ")");
        check (e.devices.b1Out == cable && e.isAsio(), "B1 (CABLE Input) and the ASIO driver are kept");
        check (r.needsApply, "asks for applyDevices()");
        const auto left = e.routingProblems (f);
        check (fixable (left).isEmpty(), "no auto-fixable routing problem is left (left: " + keys (left) + ")");
        check (mentions (r.youDo, "Voice & Video") && mentions (r.youDo, "CABLE Output"), "you do: Discord's Voice & Video settings (Input = CABLE Output)");
        check (mentions (r.youDo, "Close Voicemeeter"), "you do: close Voicemeeter");
        check (mentions (r.youDo, "Windows Sound > Output") && r.soundSettings, "you do: Windows' output to the headphones (the window offers the button)");
        check (mentions (r.youDo, "Right now"), "you do: Discord plays into CABLE Input right now");
        const auto again = e.autoFixSetup (f);
        check (again.changed.isEmpty() && ! again.needsApply, "a second run changes nothing (" + String (again.changed.size()) + " changes)");
        check (mentions (again.youDo, "Voice & Video"), "...and still lists Discord's settings");
    }

    out ("2. Older Windows (no per-app capture): the strips stay on their devices");
    {
        Engine e;
        friendSetup (e);
        auto g = f; g.perAppCapture = false;
        const auto r = e.autoFixSetup (g);
        dump (r);
        bool kept = true;
        for (int a = 0; a < NumApps; ++a) kept = kept && e.devices.apps[a].sourceType == AppCap::SourceDevice && e.devices.apps[a].device.isNotEmpty();
        check (kept, "every strip keeps its device");
        check (! e.strips[StripApp1 + 1].route[BusB1].load(), "DISCORD still comes off B1 (a routing fix)");
        check (mentions (r.youDo, "Update Windows"), "you do: update Windows for per-app capture");
        check (fixable (e.routingProblems (g)).isEmpty(), "no auto-fixable routing problem is left (left: " + keys (e.routingProblems (g)) + ")");
    }

    out ("3. A setup that's already right: nothing changes");
    {
        Engine e;
        const String phones = "Headphones (USB Audio)";
        Engine::RoutingFacts h;
        h.outs = { phones, cable };
        h.defaultOut = phones;
        h.appsKnown = true;
        e.devices.a1Out = phones; e.devices.b1Out = cable;
        e.strips[StripMic].route[BusB1] = true;
        const auto plan = Guide::planAppStrips ({}, {});
        Guide::applyAppPlan (e, plan);
        const auto r = e.autoFixSetup (h);
        dump (r);
        check (r.changed.isEmpty() && ! r.needsApply, "no changes (" + String (r.changed.size()) + ")");
        check (! r.soundSettings && ! mentions (r.youDo, "Voicemeeter"), "no Windows / Voicemeeter steps");
        check (mentions (r.youDo, "Voice & Video"), "Discord's settings are still listed");
    }

    out ("4. A strip on a device that isn't there / on A1's device, another strip already on Discord.exe");
    {
        Engine e;
        const String phones = "Headphones (USB Audio)";
        Engine::RoutingFacts h;
        h.outs = { phones, cable };
        h.defaultOut = phones;
        e.devices.a1Out = phones; e.devices.b1Out = cable;
        auto& d = e.devices.apps;
        AppCap::Target t; t.exe = "Discord.exe";
        d[0].device = phones;                                                    // A1's device: everything you hear
        d[1].targets = { t }; e.setAppSourceType (1, AppCap::SourceApps); d[1].label = "VOICE";   // Discord on its own strip already
        d[2].device = "Speakers (Gone)";                                         // unplugged
        const auto r = e.autoFixSetup (h);
        dump (r);
        check (d[0].sourceType == AppCap::SourceEverything, "the A1-device strip: everything else");
        check (d[1].sourceType == AppCap::SourceApps && exeOf (d[1]) == "Discord.exe" && d[1].label == "VOICE", "the strip you set up is kept");
        check (d[2].sourceType == AppCap::SourceApps && exeOf (d[2]) == "Spotify.exe", "the unplugged strip: Spotify.exe (Discord isn't doubled)");
    }

    out (fails == 0 ? "AUTO FIX: ALL OK" : "AUTO FIX: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

static int runAppDefaultsTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    const StringArray noVoicemeeter { "Speakers (Realtek(R) Audio)", "CABLE Input (VB-Audio Virtual Cable)", "Headphones (USB Audio)" };
    auto exeOf = [] (const AppSource& s) { return s.targets.size() == 1 ? s.targets.front().exe : String ("(" + String ((int) s.targets.size()) + " targets)"); };

    out ("Windows 10 2004+ (per-app capture), no Voicemeeter");
    {
        Engine e;
        for (int a = 0; a < 3; ++a) e.strips[StripApp1 + a].route[BusB1] = false;
        check (e.fixMissingAppDefaults (noVoicemeeter, true) == 3, "all three default strips are fixed");
        auto& d = e.devices.apps;
        check (d[0].on && d[0].sourceType == AppCap::SourceEverything, "DESKTOP: everything else");
        check (d[1].on && d[1].sourceType == AppCap::SourceApps && exeOf (d[1]) == "Discord.exe", "DISCORD: Discord.exe (" + exeOf (d[1]) + ")");
        check (d[2].on && d[2].sourceType == AppCap::SourceApps && exeOf (d[2]) == "Spotify.exe", "SPOTIFY: Spotify.exe (" + exeOf (d[2]) + ")");
        bool a1 = false, b1 = false;
        for (int a = 0; a < 3; ++a) { a1 = a1 || e.strips[StripApp1 + a].route[BusA1].load(); b1 = b1 || e.strips[StripApp1 + a].route[BusB1].load(); }
        check (! a1, "A1 is off on all three (the apps play to your headphones themselves, no doubling)");
        check (! b1, "nothing is sent to Discord (B1) unless you turn it on");
        bool anyDefaultOutput = false;
        for (auto& s : d) anyDefaultOutput = anyDefaultOutput || (s.on && s.sourceType == AppCap::SourceDevice && s.device.isEmpty());
        check (! anyDefaultOutput, "no strip captures the Windows default output");
        check (e.fixMissingAppDefaults (noVoicemeeter, true) == 0, "running it again changes nothing");
    }
    out ("Older Windows (no per-app capture), no Voicemeeter");
    {
        Engine e;
        e.fixMissingAppDefaults (noVoicemeeter, false);
        auto& d = e.devices.apps;
        bool anyDefaultOutput = false;
        for (auto& s : d) anyDefaultOutput = anyDefaultOutput || (s.on && s.device.isEmpty());
        check (! anyDefaultOutput, "no strip captures the Windows default output");
        check (! d[2].on, "SPOTIFY is off (no silent device to fall back to)");
        Engine f;
        f.fixMissingAppDefaults (StringArray { "Speakers (Steam Streaming Speakers)" }, false);
        check (f.devices.apps[0].on && f.devices.apps[0].device == "Speakers (Steam Streaming Speakers)", "a silent fallback device is still used where there is one");
    }
    out ("Strips that aren't on a missing default stay as they are");
    {
        Engine e;
        auto& d = e.devices.apps;
        d[0].device = "Speakers (Realtek(R) Audio)";                       // picked by the user
        e.setAppSourceType (2, AppCap::SourceApps);                        // Apps mode, set by the user
        AppCap::Target t; t.exe = "chrome.exe"; d[2].targets = { t };
        e.fixMissingAppDefaults (noVoicemeeter, true);
        check (d[0].sourceType == AppCap::SourceDevice && d[0].device == "Speakers (Realtek(R) Audio)", "a device you picked is kept");
        check (d[2].sourceType == AppCap::SourceApps && exeOf (d[2]) == "chrome.exe", "apps you picked are kept");
        check (d[1].sourceType == AppCap::SourceApps && exeOf (d[1]) == "Discord.exe", "the untouched default next to them is fixed");
        Engine g;
        StringArray withVm (noVoicemeeter); withVm.add (g.devices.apps[1].device);
        const auto vm = g.devices.apps[1].device;
        g.fixMissingAppDefaults (withVm, true);
        check (g.devices.apps[1].sourceType == AppCap::SourceDevice && g.devices.apps[1].device == vm, "with Voicemeeter installed, its device is kept");
    }
    out (fails == 0 ? "APP DEFAULTS: ALL OK" : "APP DEFAULTS: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

// --selftest routing <log>: the ROUTING CHECK (Engine::routingProblems / applyRoutingFix). Made-up device lists on test
// engines (no audio device is opened, applyDevices() is never called): each mistake is found, its one-click fix clears it,
// and a sane setup has no problems at all.
static int runRoutingCheckTest (const File& logFile)
{
    using P = Engine::RoutingProblem;
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    const String phones = "Headphones (USB Audio)", cable = "CABLE Input (VB-Audio Virtual Cable)", speakers = "Speakers (Realtek(R) Audio)";
    Engine::RoutingFacts facts;
    facts.outs = { phones, cable, speakers };
    facts.defaultOut = phones;
    facts.appsKnown = true;
    facts.perAppCapture = true;
    auto find = [] (const std::vector<P>& v, const String& key, int strip = -1) -> const P*
    {
        for (auto& p : v) if (p.key == key && (strip < 0 || p.strip == strip)) return &p;
        return nullptr;
    };
    auto keys = [] (const std::vector<P>& v) { StringArray k; for (auto& p : v) k.add (p.key); return k.isEmpty() ? String ("none") : k.joinIntoString (", "); };
    // a test engine routed the way it should be: A1 = headphones, B1 = CABLE Input, mic on B1, apps on A1 only
    auto sane = [&] (Engine& e)
    {
        e.devices.a1Out = phones;
        e.devices.b1Out = cable;
        e.strips[StripMic].route[BusB1] = true;
        for (int a = 0; a < NumApps; ++a) { e.strips[StripApp1 + a].route[BusB1] = false; e.devices.apps[a].on = false; }
    };

    out ("1. A1 / B1 with no device (a fresh install)");
    {
        Engine e;
        e.devices.a1Out = {}; e.devices.b1Out = {};
        auto pr = e.routingProblems (facts);
        const auto* a1 = find (pr, "a1");
        const auto* b1 = find (pr, "b1");
        check (a1 != nullptr && a1->serious && a1->fix == P::FixPickA1 && a1->device == phones && a1->fixLabel.isNotEmpty(), "A1 missing: found, fix = the Windows default (" + (a1 ? a1->device : String ("-")) + ")");
        check (b1 != nullptr && b1->fix == P::FixPickB1 && b1->device == cable, "B1 missing: found, fix = CABLE Input");
        bool needsApply = false;
        check (a1 != nullptr && e.applyRoutingFix (*a1, needsApply) && needsApply && e.devices.a1Out == phones, "A1 fix picks the headphones (and asks for applyDevices)");
        check (b1 != nullptr && e.applyRoutingFix (*b1, needsApply) && needsApply && e.devices.b1Out == cable, "B1 fix picks CABLE Input");
        pr = e.routingProblems (facts);
        check (find (pr, "a1") == nullptr && find (pr, "b1") == nullptr, "...and both are gone (left: " + keys (pr) + ")");
    }
    {
        Engine e;
        e.devices.a1Out = {};
        auto f = facts; f.defaultOut = cable;
        const auto pr = e.routingProblems (f);
        const auto* a1 = find (pr, "a1");
        bool needsApply = false;
        check (a1 != nullptr && a1->device.isEmpty() && ! e.applyRoutingFix (*a1, needsApply), "Windows default is CABLE: A1's fix doesn't pick the cable (the picker opens instead)");
        check (find (pr, "default-cable") != nullptr, "...and \"Windows plays everything into CABLE\" is reported");
        Engine g;
        g.devices.type = "ASIO"; g.devices.asioDriver = "Test ASIO"; g.devices.a1Out = {};
        check (find (g.routingProblems (facts), "a1") == nullptr, "ASIO: A1 is the driver's outputs, no A1 device needed");
        Engine h;
        sane (h);
        auto noCable = facts; noCable.outs = { phones, speakers };
        h.devices.b1Out = {};
        const auto pb = h.routingProblems (noCable);
        const auto* b1 = find (pb, "b1");
        check (b1 != nullptr && b1->fix == P::FixInstallCable && ! h.applyRoutingFix (*b1, needsApply), "no VB-CABLE: \"install VB-CABLE\" (the link opens only on a click)");
    }

    out ("A sane setup");
    {
        Engine e;
        sane (e);
        const auto pr = e.routingProblems (facts);
        check (pr.empty(), "no problems (" + keys (pr) + ")");
    }

    out ("3. Discord sent to B1 (friends hear themselves)");
    {
        Engine e;
        sane (e);
        auto& d = e.devices.apps[1];
        d.on = true; d.sourceType = AppCap::SourceApps;
        AppCap::Target t; t.exe = "Discord.exe"; d.targets = { t };
        e.strips[StripApp2].route[BusB1] = true;
        auto pr = e.routingProblems (facts);
        const auto* p = find (pr, "discord-b1", StripApp2);
        check (p != nullptr && p->serious && p->fix == P::FixStripB1Off, "DISCORD (Apps: Discord.exe) on B1: found");
        bool needsApply = true;
        check (p != nullptr && e.applyRoutingFix (*p, needsApply) && ! needsApply && ! e.strips[StripApp2].route[BusB1].load(), "fix: B1 off on that strip (nothing to re-apply)");
        check (find (e.routingProblems (facts), "discord-b1") == nullptr, "...and it's gone");

        // DESKTOP = Everything else on B1 with no strip of Discord's own: Discord goes to B1 too
        Engine g;
        sane (g);
        g.devices.apps[0].on = true; g.devices.apps[0].sourceType = AppCap::SourceEverything;
        g.strips[StripApp1].route[BusB1] = true;
        auto f = facts; f.appDevices = { { "Discord.exe", StringArray { phones } } };
        check (find (g.routingProblems (f), "discord-b1", StripApp1) != nullptr, "Everything else on B1 and no Discord strip: found");
        g.devices.apps[1].on = true; g.devices.apps[1].sourceType = AppCap::SourceApps; g.devices.apps[1].targets = { t };
        check (find (g.routingProblems (f), "discord-b1") == nullptr, "...not once Discord has a strip of its own (off B1)");
    }

    out ("4. Discord's own Output Device is the cable");
    {
        Engine e;
        sane (e);
        auto f = facts; f.appDevices = { { "Discord.exe", StringArray { cable } } };
        const auto pr = e.routingProblems (f);
        const auto* p = find (pr, "discord-out");
        bool needsApply = false;
        check (p != nullptr && p->fixLabel.isEmpty() && p->detail.contains ("Voice & Video") && ! e.applyRoutingFix (*p, needsApply), "found; no one-click fix, Discord's setting is explained");
        auto unknown = f; unknown.appsKnown = false; unknown.appDevices.clear();
        check (find (e.routingProblems (unknown), "discord-out") == nullptr, "not guessed when nobody has read the app list");
    }

    out ("5. An APP strip captures the A1 device (echo)");
    {
        Engine e;
        sane (e);
        auto& s = e.devices.apps[2];
        s.on = true; s.sourceType = AppCap::SourceDevice; s.device = phones;
        e.strips[StripApp3].route[BusB1] = true;
        auto pr = e.routingProblems (facts);
        const auto* p = find (pr, "echo", StripApp3);
        check (p != nullptr && p->serious && p->fix == P::FixAppSource && p->exe == "Spotify.exe", "SPOTIFY on the headphones' device: found, fix = per-app Spotify.exe");
        auto old = facts; old.perAppCapture = false;
        const auto po = e.routingProblems (old);
        const auto* q = find (po, "echo", StripApp3);
        bool needsApply = false;
        check (q != nullptr && q->fixLabel.isEmpty() && ! e.applyRoutingFix (*q, needsApply), "older Windows: explained, no one-click fix");
        check (p != nullptr && e.applyRoutingFix (*p, needsApply) && needsApply, "fix applied (asks for applyDevices to restart the capture)");
        check (s.sourceType == AppCap::SourceApps && s.targets.size() == 1 && s.targets.front().exe == "Spotify.exe" && ! e.strips[StripApp3].route[BusA1].load(),
               "SPOTIFY now captures Spotify.exe itself, A1 off");
        check (find (e.routingProblems (facts), "echo") == nullptr, "...and the echo warning is gone");

        Engine g;
        sane (g);
        g.devices.apps[0].on = true; g.devices.apps[0].sourceType = AppCap::SourceDevice; g.devices.apps[0].device = {};   // Windows default = the headphones
        const auto pg = g.routingProblems (facts);
        const auto* r = find (pg, "echo", StripApp1);
        check (r != nullptr && ! r->serious && r->exe.isEmpty(), "DESKTOP on the default output (= A1): found (not red: not on B1), fix = Everything else");
        check (r != nullptr && g.applyRoutingFix (*r, needsApply) && g.devices.apps[0].sourceType == AppCap::SourceEverything, "fix: DESKTOP = Everything else");
    }

    out ("6. The mic isn't sent to B1");
    {
        Engine e;
        sane (e);
        e.strips[StripMic].route[BusB1] = false;
        const auto pr = e.routingProblems (facts);
        const auto* p = find (pr, "mic-b1");
        bool needsApply = true;
        check (p != nullptr && p->serious && p->fix == P::FixMicB1On, "found");
        check (p != nullptr && e.applyRoutingFix (*p, needsApply) && ! needsApply && e.strips[StripMic].route[BusB1].load(), "fix: MIC B1 on");
        check (e.routingProblems (facts).empty(), "...and nothing is left");
    }

    {
        Engine e;
        e.devices.a1Out = {};
        e.strips[StripMic].route[BusB1] = false;
        const auto pr = e.routingProblems (facts);
        const auto report = Engine::routingReport (pr);
        check (report.contains ("problems") && report.contains ("A1") && report.contains ("B1"), "the bug-report text lists them");
        check (Engine::routingReport ({}).contains ("no problems"), "...and says so when there are none");
    }

    out ("7. Idle sessions, Voicemeeter, the default output into a named strip, a strip that goes nowhere (1.2.4)");
    {
        const String vmAux = "VoiceMeeter Aux Input (VB-Audio VoiceMeeter AUX VAIO)", vmIn = "VoiceMeeter Input (VB-Audio VoiceMeeter VAIO)";
        Engine e;
        sane (e);
        auto f = facts;
        f.appDevices = { { "Discord.exe", StringArray { phones } } };      // playing to the headphones now...
        f.appIdleDevices = { { "Discord.exe", StringArray { cable } } };   // ...an old idle session on CABLE doesn't count
        check (find (e.routingProblems (f), "discord-out") == nullptr, "an idle Discord session on CABLE isn't reported");
        f.appDevices = { { "Discord.exe", StringArray() } };
        check (find (e.routingProblems (f), "discord-out") == nullptr, "...nor when Discord plays nothing at all");

        auto vm = facts; vm.voicemeeter = { "voicemeeter8.exe" };
        const auto vmList = e.routingProblems (vm);
        const auto* v = find (vmList, "voicemeeter");
        check (v != nullptr && ! v->serious && v->fixLabel.isEmpty() && v->detail.contains ("voicemeeter8.exe"), "Voicemeeter running: amber, explained, no fix");
        check (find (e.routingProblems (facts), "voicemeeter") == nullptr, "...and nothing when it isn't");

        // the friend's report: Windows default = VoiceMeeter Aux Input, which DISCORD captures
        auto d = facts; d.outs.add (vmAux); d.outs.add (vmIn); d.defaultOut = vmAux;
        auto& s = e.devices.apps[1];
        s.on = true; s.label = "DISCORD"; s.sourceType = AppCap::SourceDevice; s.device = vmAux;
        e.strips[StripApp2].route[BusA1] = true;
        const auto pr = e.routingProblems (d);
        const auto* p = find (pr, "default-into-strip", StripApp2);
        check (p != nullptr && p->fix == P::FixAppSource && p->exe == "Discord.exe", "default output into DISCORD: found, fix = Discord.exe (" + keys (pr) + ")");
        bool needsApply = false;
        check (p != nullptr && e.applyRoutingFix (*p, needsApply) && needsApply && s.sourceType == AppCap::SourceApps, "fix: DISCORD captures Discord.exe");
        check (find (e.routingProblems (d), "default-into-strip") == nullptr, "...and it's gone");
        auto old = d; old.perAppCapture = false;
        Engine o; sane (o);
        o.devices.apps[1] = AppSource(); o.devices.apps[1].on = true; o.devices.apps[1].label = "DISCORD"; o.devices.apps[1].sourceType = AppCap::SourceDevice; o.devices.apps[1].device = vmAux;
        const auto oldList = o.routingProblems (old);
        const auto* q = find (oldList, "default-into-strip");
        check (q != nullptr && q->fix == P::FixSoundSettings, "older Windows: points to Windows Sound settings");
        auto desk = d;   // DESKTOP on the default output is how it's meant to be
        Engine k; sane (k);
        k.devices.apps[0].on = true; k.devices.apps[0].label = "DESKTOP"; k.devices.apps[0].sourceType = AppCap::SourceDevice; k.devices.apps[0].device = vmAux;
        check (find (k.routingProblems (desk), "default-into-strip") == nullptr, "DESKTOP on the default output: fine");

        // SPOTIFY captures a device Spotify plays into, but goes nowhere
        Engine g; sane (g);
        auto& sp = g.devices.apps[2];
        sp.on = true; sp.label = "SPOTIFY"; sp.sourceType = AppCap::SourceDevice; sp.device = vmIn;
        for (int b = 0; b < NumBuses; ++b) g.strips[StripApp3].route[b] = false;
        auto pl = d; pl.appDevices = { { "Spotify.exe", StringArray { vmIn } } };
        const auto plList = g.routingProblems (pl);
        const auto* z = find (plList, "strip-silent", StripApp3);
        check (z != nullptr && ! z->serious && z->fix == P::FixStripA1On && z->text.contains ("Spotify.exe"), "SPOTIFY goes nowhere while Spotify plays: found");
        check (z != nullptr && g.applyRoutingFix (*z, needsApply) && g.strips[StripApp3].route[BusA1].load(), "fix: A1 on");
        check (find (g.routingProblems (pl), "strip-silent") == nullptr, "...and it's gone");
        auto quiet = d; quiet.appDevices = {};
        for (int b = 0; b < NumBuses; ++b) g.strips[StripApp3].route[b] = false;
        check (find (g.routingProblems (quiet), "strip-silent") == nullptr, "nothing playing into it: not reported");
    }
    out (fails == 0 ? "ROUTING CHECK: ALL OK" : "ROUTING CHECK: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

// --selftest accessibility <log>: Accessibility (hearing in one ear, EarMix in SoundFx.h). The maths on its own - off is
// bit-identical, mono, one ear only, balance, never louder, the glide, saved settings - then through the mixer on a
// test engine (no audio device): A1 moves to one ear, B1 (what Discord hears) keeps its stereo.
// prepare: runSelfTest hands in the engine's prepareAll (private).
static int runAccessibilityTest (const File& logFile, const std::function<void (Engine&)>& prepare)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    constexpr size_t N = 256;
    std::vector<float> srcL (N), srcR (N);
    const std::vector<float> zero (N, 0.0f);
    for (size_t i = 0; i < N; ++i) { srcL[i] = 0.5f * (float) std::sin ((double) i * 0.07); srcR[i] = 0.3f * (float) std::sin ((double) i * 0.19 + 1.0); }
    // one setting, straight to its target (k = 1), on a copy of the signal
    auto mixed = [&] (int mode, float bal, const std::vector<float>& l, const std::vector<float>& r)
    {
        std::pair<std::vector<float>, std::vector<float>> o { l, r };
        EarMix::Matrix cur;
        EarMix::apply (o.first.data(), o.second.data(), (int) N, cur, EarMix::target (mode, bal), 1.0f);
        return o;
    };
    auto peak = [] (const std::vector<float>& v) { float p = 0.0f; for (float x : v) p = jmax (p, std::abs (x)); return p; };

    out ("EarMix on its own");
    {
        EarMix off;
        std::vector<float> L (srcL), R (srcR);
        off.process (0, L.data(), R.data(), (int) N, 48000.0);
        check (! off.active(), "off by default");
        check (L == srcL && R == srcR, "off: the signal passes bit-identical");
        check (EarMix::target (EarMix::Stereo, 0.0f).isIdentity() && EarMix::target (EarMix::Stereo, 0.004f).isIdentity(), "both ears, centred: exactly the identity");
    }
    {
        const auto m = mixed (EarMix::Mono, 0.0f, srcL, srcR);
        bool same = true, avg = true;
        for (size_t i = 0; i < N; ++i) { same = same && m.first[i] == m.second[i]; avg = avg && std::abs (m.first[i] - 0.5f * (srcL[i] + srcR[i])) < 1.0e-6f; }
        check (same, "mono: left == right");
        check (avg, "mono: each ear gets (L + R) / 2");
    }
    {
        const auto lo = mixed (EarMix::LeftOnly, 0.0f, srcL, srcR);
        bool avg = true;
        for (size_t i = 0; i < N; ++i) avg = avg && std::abs (lo.first[i] - 0.5f * (srcL[i] + srcR[i])) < 1.0e-6f;
        check (peak (lo.second) == 0.0f, "left ear only: the right ear is silent");
        check (avg, "left ear only: the left ear gets the full mono mix (L + R) / 2");
        const auto fromL = mixed (EarMix::LeftOnly, 0.0f, srcL, zero), fromR = mixed (EarMix::LeftOnly, 0.0f, zero, srcR);
        check (peak (fromL.first) > 0.2f && peak (fromR.first) > 0.1f && peak (fromL.second) == 0.0f && peak (fromR.second) == 0.0f,
               "left ear only: a sound only on the left AND a sound only on the right both reach the left ear ("
               + String (peak (fromL.first), 3) + " / " + String (peak (fromR.first), 3) + ")");
        const auto ro = mixed (EarMix::RightOnly, 0.0f, srcL, zero);
        check (peak (ro.first) == 0.0f && peak (ro.second) > 0.2f, "right ear only: a left-only sound moves to the right ear, the left is silent");
    }
    {
        check (EarMix::target (EarMix::Stereo, -1.0f) == EarMix::target (EarMix::LeftOnly, 0.0f)
               && EarMix::target (EarMix::Stereo, 1.0f) == EarMix::target (EarMix::RightOnly, 0.0f), "balance all the way: the same as one ear only");
        const auto half = mixed (EarMix::Stereo, -0.5f, zero, srcR);
        check (peak (half.first) > 0.05f && peak (half.second) < 0.3f * 0.75f, "balance half left: a right-only sound still reaches the left ear, the right is quieter");
        bool notLouder = true;
        for (int mode = EarMix::Stereo; mode <= EarMix::RightOnly; ++mode)
            for (float bal : { -1.0f, -0.6f, -0.2f, 0.0f, 0.3f, 0.7f, 1.0f })
            {
                const auto o = mixed (mode, bal, srcL, srcR);
                for (size_t i = 0; i < N; ++i)
                {
                    const float lim = jmax (std::abs (srcL[i]), std::abs (srcR[i])) + 1.0e-6f;
                    notLouder = notLouder && std::abs (o.first[i]) <= lim && std::abs (o.second[i]) <= lim;
                }
            }
        check (notLouder, "every setting: no sample louder than the louder input channel (a limiter's ceiling still holds)");
    }
    {
        // the glide: switching on doesn't jump, settles exactly, and switching off ends bit-identical again
        EarMix g;
        g.mode = EarMix::LeftOnly;
        std::vector<float> L (480), R (480);
        float maxStep = 0.0f, prevR = 0.2f;
        for (int k = 0; k < 50; ++k)
        {
            std::fill (L.begin(), L.end(), 0.5f); std::fill (R.begin(), R.end(), 0.2f);
            g.process (0, L.data(), R.data(), 480, 48000.0);
            if (k == 0) for (float v : R) { maxStep = jmax (maxStep, std::abs (v - prevR)); prevR = v; }
        }
        check (maxStep < 0.005f, "switching to one ear glides (largest step " + String (maxStep, 5) + ")");
        check (R[479] == 0.0f && std::abs (L[479] - 0.35f) < 1.0e-6f, "after half a second: exactly one ear");
        g.mode = EarMix::Stereo;
        for (int k = 0; k < 50; ++k)
        {
            std::fill (L.begin(), L.end(), 0.5f); std::fill (R.begin(), R.end(), 0.2f);
            g.process (0, L.data(), R.data(), 480, 48000.0);
        }
        check (L[0] == 0.5f && R[0] == 0.2f && L[479] == 0.5f && R[479] == 0.2f, "back to normal: bit-identical again");
    }
    {
        EarMix a; a.mode = EarMix::RightOnly; a.balance = 0.25f;
        auto x = a.toXml();
        EarMix b; b.fromXml (x.get());
        check (b.mode.load() == EarMix::RightOnly && std::abs (b.balance.load() - 0.25f) < 1.0e-6f, "saved and loaded");
        b.fromXml (nullptr);
        check (b.mode.load() == EarMix::RightOnly, "a session without the setting leaves it as it is");
    }

    out ("Through the mixer (test engine, no audio device)");
    const auto prevOverride = Engine::sessionOverride;
    Engine::sessionOverride = logFile.getSiblingFile ("accessibility-session.xml");
    {
        Engine e;
        check (e.ears.mode.load() == EarMix::Stereo && ! e.ears.active(), "a new engine starts off (existing users hear no change)");
        e.ears.mode = EarMix::LeftOnly;
        auto s = e.buildSession();
        auto* snd = s != nullptr ? s->getChildByName ("Sound") : nullptr;
        auto* acc = snd != nullptr ? snd->getChildByName ("Accessibility") : nullptr;
        check (acc != nullptr && acc->getIntAttribute ("hearIn", -1) == EarMix::LeftOnly, "saved in the session (<Sound><Accessibility>)");
        Engine f;
        if (auto xml = XmlDocument::parse (String ("<VoxDeck><Sound><Accessibility hearIn=\"3\" balance=\"0\"/></Sound></VoxDeck>"))) f.loadFrom (*xml);
        check (f.ears.mode.load() == EarMix::RightOnly, "loaded from the session");
        if (auto xml = XmlDocument::parse (String ("<VoxDeck><Sound resampler=\"standard\"/></VoxDeck>"))) f.loadFrom (*xml);
        check (f.ears.mode.load() == EarMix::RightOnly, "an older session without it doesn't switch it off");
    }
    {
        Engine e;
        prepare (e);
        for (int st = 0; st < NumStrips; ++st) for (int b = 0; b < NumBuses; ++b) e.strips[st].route[b] = false;
        for (int b : { (int) BusA1, (int) BusA2, (int) BusB1 }) e.strips[StripMic].route[b] = true;
        e.devices.micChannels = 2;   // the mic strip in stereo: input 1 left, input 2 right
        e.strips[StripMic].mute = false; e.strips[StripMic].gainDb = 0.0f; e.micFxBypass = true; e.monitorMode = 0; e.micHearDb = 0.0f;
        for (auto& b : e.buses) { b.gainDb = 0.0f; b.mute = false; }
        std::vector<float> inL (480), inR (480), o0 (480), o1 (480);
        const float* ins[2] = { inL.data(), inR.data() };
        float* outs[2] = { o0.data(), o1.data() };
        struct Lr { float l = 0.0f, r = 0.0f; };
        // rms of the main output's left / right: A1 with asioActive (ASIO carries A1), B1 without
        auto hear = [&] (bool a1, float lAmp, float rAmp)
        {
            e.asioActive = a1;
            double sumL = 0.0, sumR = 0.0; int cnt = 0;
            for (int k = 0; k < 40; ++k)
            {
                for (size_t i = 0; i < 480; ++i) { const float v = (float) std::sin ((double) (k * 480 + (int) i) * 0.05); inL[i] = lAmp * v; inR[i] = rAmp * v; }
                static_cast<AudioIODeviceCallback&> (e).audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
                if (k >= 20) for (size_t i = 0; i < 480; ++i) { sumL += o0[i] * o0[i]; sumR += o1[i] * o1[i]; ++cnt; }
            }
            Lr res; res.l = (float) std::sqrt (sumL / jmax (1, cnt)); res.r = (float) std::sqrt (sumR / jmax (1, cnt));
            return res;
        };
        const float quiet = 1.0e-6f;
        auto lvl = [] (const Lr& x) { return "L " + String (x.l, 4) + " / R " + String (x.r, 4); };
        e.ears.mode = EarMix::Stereo; e.ears.balance = 0.0f;
        const auto offA1 = hear (true, 0.25f, 0.0f);
        check (offA1.l > 0.05f && offA1.r < quiet, "off: a left-only sound stays on the left in A1 (" + lvl (offA1) + ")");
        e.ears.mode = EarMix::LeftOnly;
        const auto loR = hear (true, 0.0f, 0.25f), loL = hear (true, 0.25f, 0.0f);
        check (loR.r < quiet && loL.r < quiet, "left ear only: A1's right ear is silent (" + lvl (loR) + ", " + lvl (loL) + ")");
        check (loR.l > 0.4f * offA1.l && loL.l > 0.4f * offA1.l, "...and A1's left ear carries what was on the right and what was on the left");
        const auto b1 = hear (false, 0.0f, 0.25f);
        check (b1.r > 0.05f && b1.l < quiet, "B1 (Discord) unchanged: a right-only sound stays on the right (" + lvl (b1) + ")");
        e.ears.mode = EarMix::Mono;
        const auto mo = hear (true, 0.25f, 0.0f);
        check (mo.l > 0.05f && std::abs (mo.l - mo.r) <= 1.0e-4f * mo.l, "mono: A1 left == right (" + lvl (mo) + ")");
        const auto b1m = hear (false, 0.25f, 0.0f);
        check (b1m.l > 0.05f && b1m.r < quiet, "B1 is never mono-folded (" + lvl (b1m) + ")");
        e.ears.mode = EarMix::RightOnly;
        const auto ro = hear (true, 0.25f, 0.0f);
        check (ro.l < quiet && ro.r > 0.4f * offA1.l, "right ear only: a left-only sound moves to A1's right ear (" + lvl (ro) + ")");
    }
    Engine::sessionOverride = prevOverride;
    out (fails == 0 ? "ACCESSIBILITY: ALL OK" : "ACCESSIBILITY: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

static int runCropTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto dir = logFile.getParentDirectory().getChildFile ("crop-test");
    dir.deleteRecursively();
    dir.createDirectory();
    const double sr = 48000.0;
    // L: 440 Hz, R: 660 Hz, 3 s at 0.5; the crop is compared sample by sample against this
    auto sig = [&] (int c, int64 i) { return 0.5f * (float) std::sin (2.0 * MathConstants<double>::pi * (c == 0 ? 440.0 : 660.0) * (double) i / sr); };
    auto writeSrc = [&] (const File& f, int channels, int format)
    {
        AudioBuffer<float> b (channels, (int) (3.0 * sr));
        for (int c = 0; c < channels; ++c) for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (c, i, sig (c, i));
        std::unique_ptr<OutputStream> os (f.createOutputStream().release());
        auto w = Playlist::createWriter (os, sr, channels, format);
        if (w == nullptr) return false;
        return w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    };
    AudioFormatManager fm;
    fm.registerBasicFormats();
    const auto wav = dir.getChildFile ("Clip 2026-11-26 12-00-00.wav"), flac = dir.getChildFile ("Mic grab 2026-11-26.flac"), ogg = dir.getChildFile ("Apps grab.ogg");
    check (writeSrc (wav, 2, Playlist::RecWav24) && writeSrc (flac, 1, Playlist::RecFlac24) && writeSrc (ogg, 2, Playlist::RecOgg), "test recordings written (WAV 24 stereo, FLAC mono, OGG)");

    out ("Crop: format and name");
    check (CropUi::formatFor (wav, fm, Playlist::RecOgg) == Playlist::RecWav24, "a 24-bit WAV is cropped to a 24-bit WAV");
    check (CropUi::formatFor (flac, fm, Playlist::RecWav16) == Playlist::RecFlac24, "FLAC stays FLAC");
    check (CropUi::formatFor (ogg, fm, Playlist::RecWav16) == Playlist::RecOgg, "OGG stays OGG");
    check (CropUi::formatFor (dir.getChildFile ("song.mp3"), fm, Playlist::RecFlac24) == Playlist::RecFlac24, "an mp3 is written in the recording format (VoxDeck can't write mp3)");
    const auto name1 = CropUi::cropName (wav, Playlist::RecWav24);
    check (name1.getFileName() == "Clip 2026-11-26 12-00-00 (crop).wav", "name: " + name1.getFileName());

    out ("Crop: what gets written");
    {
        const auto err = CropUi::writeCrop (fm, wav, 0.5, 2.0, name1, Playlist::RecWav24);
        check (err.isEmpty(), "0.5 s .. 2.0 s of the WAV written" + (err.isEmpty() ? String() : ": " + err));
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (name1));
        check (r != nullptr && r->numChannels == 2 && std::abs (r->lengthInSamples - (int64) (1.5 * sr)) <= 1, "stereo, 1.5 s long (" + (r ? String (r->lengthInSamples) : String ("unreadable")) + " samples)");
        if (r != nullptr)
        {
            AudioBuffer<float> b (2, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            float maxErr = 0.0f;
            for (int c = 0; c < 2; ++c) for (int i = 480; i < b.getNumSamples() - 480; ++i) maxErr = jmax (maxErr, std::abs (b.getSample (c, i) - sig (c, i + (int64) (0.5 * sr))));
            check (maxErr < 1.0e-4f, "the middle is the original, sample for sample (max diff " + String (maxErr, 6) + ")");
            check (std::abs (b.getSample (0, 0)) < 1.0e-4f && std::abs (b.getSample (1, b.getNumSamples() - 1)) < 1.0e-4f, "first and last samples are faded to silence (no click)");
            const float at120 = std::abs (b.getSample (0, 120)), want120 = std::abs (sig (0, 120 + (int64) (0.5 * sr))) * 120.0f / 240.0f;
            check (std::abs (at120 - want120) < 2.0e-3f, "a 5 ms fade-in: half level 2.5 ms in");
        }
        const auto name2 = CropUi::cropName (wav, Playlist::RecWav24);
        check (name2 != name1 && name2.getParentDirectory() == wav.getParentDirectory(), "a second crop doesn't overwrite the first (" + name2.getFileName() + ")");
        check (CropUi::cropName (name1, Playlist::RecWav24).getFileName().startsWith ("Clip 2026-11-26 12-00-00 (crop)") && ! CropUi::cropName (name1, Playlist::RecWav24).getFileName().contains ("(crop) (crop)"), "cropping a crop doesn't stack \"(crop) (crop)\"");
    }
    {
        const auto dst = CropUi::cropName (flac, Playlist::RecFlac24);
        const auto err = CropUi::writeCrop (fm, flac, 1.0, 1.25, dst, Playlist::RecFlac24);
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (dst));
        check (err.isEmpty() && r != nullptr && r->numChannels == 1 && std::abs (r->lengthInSamples - 12000) <= 1, "mono FLAC: 0.25 s, still mono (" + (r ? String (r->numChannels) + " ch, " + String (r->lengthInSamples) : String ("unreadable")) + ")");
    }
    {
        const auto dst = CropUi::cropName (ogg, Playlist::RecOgg);
        const auto err = CropUi::writeCrop (fm, ogg, 0.0, 1.0, dst, Playlist::RecOgg);
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (dst));
        check (err.isEmpty() && r != nullptr && std::abs ((double) r->lengthInSamples / r->sampleRate - 1.0) < 0.05, "OGG: about 1 s");
    }
    check (CropUi::writeCrop (fm, wav, 1.0, 1.01, dir.getChildFile ("tiny.wav"), Playlist::RecWav24).isNotEmpty() && ! dir.getChildFile ("tiny.wav").exists(), "a 10 ms selection is refused, nothing written");
    check (CropUi::writeCrop (fm, dir.getChildFile ("missing.wav"), 0.0, 1.0, dir.getChildFile ("x.wav"), Playlist::RecWav24).isNotEmpty(), "a missing file says so");
    check (CropUi::writeCrop (fm, wav, 2.5, 9.0, dir.getChildFile ("tail.wav"), Playlist::RecWav24).isEmpty(), "an end past the file is clamped to its end");

    out ("Replace original");
    {
        // cropping song.mp3 writes a FLAC: a song.flac that's already there must survive
        const auto taken = dir.getChildFile ("song.flac"), crop = dir.getChildFile ("song (crop).flac");
        taken.replaceWithText ("someone else's file");
        crop.replaceWithText ("the crop");
        check (! CropUi::moveIntoPlace (crop, taken), "a name another file has isn't taken over");
        check (taken.loadFileAsString() == "someone else's file" && crop.loadFileAsString() == "the crop", "...and both files are untouched");
        taken.deleteFile();
        check (CropUi::moveIntoPlace (crop, taken) && taken.loadFileAsString() == "the crop" && ! crop.exists(), "a free name is");
        check (CropUi::canReplace (dir), "a hard disk has a Recycle Bin");
        check (! CropUi::canReplace (File ("\\\\localhost\\share\\song.mp3")), "a network folder doesn't");
    }

    out ("Preview: click again to stop");
    {
        Engine engine;
        auto& sb = engine.soundboard;
        sb.togglePreview (wav);
        check (sb.previewing() == wav, "first click: previewing");
        sb.togglePreview (wav);
        check (sb.previewing() == File(), "second click on the same file: stopped");
        sb.togglePreview (wav);
        sb.togglePreview (flac);
        check (sb.previewing() == flac, "a click on another file switches to it");
        sb.stopPreview();
        sb.preview (wav, 1.0, 2.0);
        check (sb.previewing() == wav && sb.previewPosition() >= 0.0 && sb.previewPosition() < 0.5, "a range preview starts at its own 0");
        sb.stopPreview();
        check (sb.previewPosition() < 0.0, "stopped: no position");

        out ("Drag out of the window");
        check (MainComponent::fileForDragDescription ("file:" + wav.getFullPathName(), sb) == wav, "a browser file drags out as itself");
        check (MainComponent::fileForDragDescription ("clip:7|" + flac.getFullPathName(), sb) == flac, "a playlist clip drags out as its file");
        check (MainComponent::fileForDragDescription ("file:" + dir.getChildFile ("gone.wav").getFullPathName(), sb) == File(), "a missing file doesn't start an external drag");
        Pad p; p.name = "Test pad"; p.file = ogg;
        sb.addPad (p);
        const int uid = sb.pads.empty() ? -1 : sb.pads.back().uid;
        check (MainComponent::fileForDragDescription ("pad:" + String (uid), sb) == ogg, "a pad drags out as its sound file");
        check (MainComponent::fileForDragDescription ("rack:3", sb) == File(), "anything else stays an internal drag");

        out ("Crop window");
        VoxLookAndFeel lnf;
        auto img = CropUi::render (engine, wav, 0.5, 2.0, lnf);
        PNGImageFormat png;
        FileOutputStream os (logFile.getSiblingFile (logFile.getFileNameWithoutExtension() + "-crop.png"));
        if (os.openedOk()) { os.setPosition (0); os.truncate(); png.writeImageToStream (img, os); }
        check (img.getWidth() >= 700 && img.getHeight() >= 300, "drawn (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
    }

    out ("Update downloads");
    {
        const auto ud = dir.getChildFile ("update");
        ud.createDirectory();
        const auto cur = Updater::current().toString();
        auto mk = [&] (const String& n) { auto f = ud.getChildFile (n); f.replaceWithText ("x"); return f; };
        const auto old = mk ("VoxDeck-Setup-1.0.0.exe"), same = mk ("VoxDeck-Setup-" + cur + ".exe"), newer = mk ("VoxDeck-Setup-99.0.0.exe"),
                   freshPart = mk ("VoxDeck-Setup-99.0.0.part"), stalePart = mk ("VoxDeck-Setup-98.0.0.part"), other = mk ("notes.txt");
        stalePart.setLastModificationTime (Time::getCurrentTime() - RelativeTime::hours (3));
        const int n = Updater::cleanOldDownloads (ud);
        check (n == 3 && ! old.exists() && ! same.exists() && ! stalePart.exists(), "installed setups (older and this " + cur + ") and a stale .part deleted (" + String (n) + ")");
        check (newer.exists() && freshPart.exists() && other.exists(), "a newer setup, a download in progress and other files stay");
    }
    dir.deleteRecursively();
    out (fails == 0 ? "CROP: ALL OK" : "CROP: FAIL");
    return fails == 0 ? 0 : 1;
}

static int runRackDropTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto dir = logFile.getParentDirectory().getChildFile ("rack-drop-test");
    dir.deleteRecursively();
    dir.createDirectory();
    auto makeWav = [&] (const String& name) -> File
    {
        auto f = dir.getChildFile (name);
        std::unique_ptr<OutputStream> os (f.createOutputStream().release());
        std::unique_ptr<AudioFormatWriter> w (WavAudioFormat().createWriterFor (os.get(), 48000.0, 1, 16, {}, 0));
        if (w == nullptr) return {};
        os.release();
        AudioBuffer<float> b (1, 4800);
        for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.2f * (float) std::sin (i * 0.07));
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return f;
    };
    const auto a = makeWav ("Air Horn.wav"), b = makeWav ("Bruh.wav"), c = makeWav ("Vine Boom.wav");
    if (! a.existsAsFile() || ! b.existsAsFile() || ! c.existsAsFile()) { out ("could not write the test files"); return 1; }
    {
        Engine engine;
        auto& sb = engine.soundboard;
        sb.pads.clear();
        BoardComp board (engine);
        board.setSize (900, 500);
        auto count = [&] (const File& f) { int n = 0; for (auto& p : sb.pads) if (p.file == f) ++n; return n; };
        auto dropDesc = [&] (const String& desc)
        {
            DragAndDropTarget::SourceDetails d (var (desc), nullptr, { 50, 50 });
            board.itemDropped (d);
        };

        board.addFiles ({ a.getFullPathName(), b.getFullPathName() });
        check (sb.pads.size() == 2 && count (a) == 1 && count (b) == 1, "two new sounds -> two pads (have " + String ((int) sb.pads.size()) + ")");

        dropDesc ("file:" + a.getFullPathName());
        check (count (a) == 1, "drag a sound that's already a pad onto the rack: still one pad");
        check (board.lastSkipped.contains ("Air Horn"), "...and it says it's already there");
        dropDesc ("clip:7|" + b.getFullPathName());
        check (count (b) == 1, "drag a playlist clip of an existing pad onto the rack: still one pad");
        board.filesDropped ({ a.getFullPathName() }, 10, 10);
        check (count (a) == 1, "Windows file drop of an existing sound: still one pad");
        board.addFiles ({ a.getFullPathName().toUpperCase() });
        check (sb.pads.size() == 2, "same file, different capitals: still no copy");
        board.addFiles ({ a.getFullPathName().replaceCharacter ('\\', '/') });
        check (sb.pads.size() == 2, "same file with forward slashes: still no copy");

        board.addFiles ({ c.getFullPathName(), c.getFullPathName(), a.getFullPathName() });
        check (count (c) == 1 && count (a) == 1 && sb.pads.size() == 3, "one drop with a new sound twice + an old one: the new one added once, nothing else");
        check (board.lastSkipped.size() == 2, "...the repeat and the old one are reported as skipped");

        dropDesc ("file:" + c.getFullPathName());
        dropDesc ("file:" + c.getFullPathName());
        dropDesc ("file:" + c.getFullPathName());
        check (sb.pads.size() == 3, "drag the same sound in three times: still 3 pads");
    }
    dir.deleteRecursively();
    out (fails == 0 ? "RACK DROP: ALL OK" : "RACK DROP: FAIL");
    return fails == 0 ? 0 : 1;
}

// FL project reading without loading any plugin: synthetic FL 21 / 25 / 26 event streams (FL 26 writes event 172 as a
// varint-length data event, FL 2024/25 as a dword), a file cut short, the "nothing found" explanation for the import
// dialog, and real .flp files on this PC (read only) - plus any .flp placed next to the log file.
static int runFlpParseTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto dir = logFile.getParentDirectory().getChildFile ("flp-parse-test");
    dir.deleteRecursively();
    dir.createDirectory();
    const auto kick = dir.getChildFile ("kick.wav");
    kick.replaceWithText ("x");   // only has to exist: the importer resolves the path, it doesn't decode the audio

    struct Opt { String version, samplePath; int ev172 = 0; bool micInput = true, masterPlugin = true, sampleChannel = true; int cut = 0; };
    auto build = [] (const Opt& o)
    {
        MemoryOutputStream d;
        auto varint = [&] (size_t n) { do { auto c = (int) (n & 0x7f); n >>= 7; if (n != 0) c |= 0x80; d.writeByte ((char) c); } while (n != 0); };
        auto data = [&] (int id, const void* p, size_t n) { d.writeByte ((char) id); varint (n); d.write (p, n); };
        auto utf16 = [&] (int id, const String& s)   // FL's strings: UTF-16LE, NUL-terminated (test strings are ASCII)
        {
            MemoryOutputStream m;
            for (int i = 0; i < s.length(); ++i) m.writeShort ((short) s[i]);
            m.writeShort (0);
            data (id, m.getData(), m.getDataSize());
        };
        auto byteEv  = [&] (int id, int v) { d.writeByte ((char) id); d.writeByte ((char) v); };
        auto wordEv  = [&] (int id, int v) { d.writeByte ((char) id); d.writeShort ((short) v); };
        auto dwordEv = [&] (int id, int v) { d.writeByte ((char) id); d.writeInt (v); };
        const char zeros[8] = {}, toMaster[3] = { 1, 0, 0 };
        auto slot = [&] (const String& name, int idx) { utf16 (201, name); data (213, zeros, 8); wordEv (98, idx); };

        data (199, o.version.toRawUTF8(), o.version.getNumBytesAsUTF8() + 1);   // FL version, ASCII + NUL, always first
        if (o.ev172 == 1) dwordEv (172, 1);                                       // FL 2024/2025
        if (o.ev172 == 2) { const char one = 1; data (172, &one, 1); }            // FL 26: varint length + data
        wordEv (64, 0); utf16 (203, "Kick");
        if (o.sampleChannel) utf16 (196, o.samplePath);
        byteEv (22, 2);
        wordEv (64, 1); utf16 (203, "Vox Synth"); byteEv (22, 0);
        // Master, insert 1 (mic input, EQ + compressor), insert 2 (reverb, where the sounds go)
        data (236, zeros, 4); if (o.masterPlugin) slot ("Fruity Limiter", 0); dwordEv (154, -1); dwordEv (147, 0);
        data (236, zeros, 4); slot ("Fruity Parametric EQ 2", 0); slot ("Fruity Compressor", 1); data (235, toMaster, 3);
        dwordEv (154, o.micInput ? 0 : -1); dwordEv (147, 0);
        data (236, zeros, 4); slot ("Fruity Reeverb 2", 0); data (235, toMaster, 3); dwordEv (154, -1); dwordEv (147, 0);

        MemoryOutputStream f;
        f.write ("FLhd", 4); f.writeInt (6); f.writeShort (0); f.writeShort (2); f.writeShort (96);
        f.write ("FLdt", 4); f.writeInt ((int) d.getDataSize());
        f.write (d.getData(), d.getDataSize() - (size_t) o.cut);
        return f.getMemoryBlock();
    };
    auto loadBytes = [&] (const String& name, const MemoryBlock& mb, FlpImport::Project& P)
    {
        auto f = dir.getChildFile (name);
        f.replaceWithData (mb.getData(), mb.getSize());
        String err;
        const bool ok = FlpImport::load (f, P, err);
        if (! ok) out ("     load error: " + err);
        return ok;
    };
    auto soundCount = [] (const FlpImport::Project& P) { int n = 0; for (auto& s : P.samples) if (s.rawPath.isNotEmpty()) ++n; return n; };
    auto describe = [&] (const FlpImport::Project& P)
    {
        return "FL '" + P.flVersion + "', events " + String (P.eventCount) + (P.streamComplete ? String() : " (stream cut at byte " + String (P.streamStoppedAt) + " of " + String (P.streamEnd) + ")")
             + ", channels " + String ((int) P.samples.size()) + ", inserts " + String ((int) P.inserts.size()) + ", mic chain " + String ((int) P.micChain.size())
             + ", sounds FX " + String ((int) P.soundsChain.size()) + " (insert " + String (P.soundsInsert) + "), sounds " + String (soundCount (P));
    };

    struct Case { const char* label; const char* version; int ev172; };
    for (auto c : { Case { "FL 26 (event 172 = varint data)", "26.1.4.5589", 2 }, Case { "FL 25 (event 172 = dword)", "25.2.5.4880", 1 },
                    Case { "FL 21 (no event 172)", "21.2.3.4004", 0 } })
    {
        Opt o; o.version = c.version; o.ev172 = c.ev172; o.samplePath = kick.getFullPathName();
        FlpImport::Project P;
        const bool ok = loadBytes ("synth-" + String (c.ev172) + ".flp", build (o), P);
        out (String (c.label) + ": " + describe (P));
        check (ok && P.streamComplete, String (c.label) + ": the whole event stream is read");
        check (P.flVersion == c.version, String (c.label) + ": version read");
        check (P.samples.size() == 2 && soundCount (P) == 1 && P.samples[0].found && P.samples[0].name == "Kick", String (c.label) + ": both channels, the sample channel's file found");
        check (P.micChain.size() == 3 && P.micChain[0].internalName == "Fruity Parametric EQ 2" && P.micChain[1].internalName == "Fruity Compressor"
                   && P.micChain[2].internalName == "Fruity Limiter", String (c.label) + ": mic chain = insert 1 (EQ, compressor), then Master (limiter)");
        check (P.soundsInsert == 2 && P.soundsChain.size() == 1 && P.soundsChain[0].internalName == "Fruity Reeverb 2", String (c.label) + ": Sounds FX = insert 2 (reverb)");
        check (FlpImport::explainFindings (P).isEmpty(), String (c.label) + ": nothing to explain when every part was found");
    }

    {
        Opt o; o.version = "26.1.4.5589"; o.ev172 = 2; o.samplePath = kick.getFullPathName(); o.cut = 3;
        FlpImport::Project P;
        const bool ok = loadBytes ("synth-truncated.flp", build (o), P);
        out ("cut short: " + describe (P));
        check (ok && ! P.streamComplete, "a file cut short mid-event is reported as only partly read");
        check (FlpImport::explainFindings (P).joinIntoString (" ").contains ("only read part"), "...and the import dialog says so");
    }

    {
        Opt o; o.version = "26.1.4.5589"; o.ev172 = 2; o.micInput = false; o.masterPlugin = false; o.sampleChannel = false;
        FlpImport::Project P;
        const bool ok = loadBytes ("synth-beat.flp", build (o), P);
        out ("beat project: " + describe (P));
        check (ok && P.streamComplete && P.micChain.empty() && P.soundsChain.empty() && soundCount (P) == 0,
               "a beat project (no mic input, no Master plugins, no audio files) reads as 0 / 0 / 0");
        const auto why = FlpImport::explainFindings (P);
        for (auto& w : why) out ("     | " + w);
        const auto all = why.joinIntoString ("\n");
        check (all.contains ("audio input selected") && all.contains ("Insert 1 (2 plugins)") && all.contains ("none plays an audio file"),
               "...and the import dialog says where VoxDeck looked and what it found instead");
    }

    // real projects: the newest "FL SETTINGS" style one, the newest FL backup, and any .flp next to the log
    Array<File> real;
    auto addOnce = [&] (const File& f) { if (f.existsAsFile() && ! real.contains (f)) real.add (f); };
    addOnce (FlpImport::findDefaultProject());
    {
        File newest;
        for (const auto& e : RangedDirectoryIterator (File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("Image-Line\\FL Studio\\Projects\\Backup"), false, "*.flp", File::findFiles))
            if (newest == File() || e.getFile().getLastModificationTime() > newest.getLastModificationTime()) newest = e.getFile();
        addOnce (newest);
    }
    for (const auto& e : RangedDirectoryIterator (logFile.getParentDirectory(), false, "*.flp", File::findFiles)) addOnce (e.getFile());
    if (real.isEmpty()) out ("(no FL projects on this PC - real-file part skipped)");
    for (auto& f : real)
    {
        FlpImport::Project P; String err;
        const bool ok = FlpImport::load (f, P, err);
        out (f.getFileName() + ": " + (ok ? describe (P) : "LOAD FAILED: " + err));
        for (auto& w : FlpImport::explainFindings (P)) out ("     | " + w);
        check (ok && P.streamComplete && P.flVersion.isNotEmpty() && ! P.inserts.empty(), f.getFileName() + ": read to the end, version and mixer found");
    }

    dir.deleteRecursively();
    out (fails == 0 ? "FLP PARSE: ALL OK" : "FLP PARSE: FAIL");
    return fails == 0 ? 0 : 1;
}

// --selftest wizard-apps <log>: the setup wizard's APP CHANNELS > PICK APPS on a PC without Voicemeeter (SetupWizard.cpp).
// Nothing ticked gives DESKTOP = everything else, DISCORD = Discord, SPOTIFY = Spotify; Discord and Spotify land on their own
// strips whatever order they're ticked in; other apps fill the free strips; Discord is never on B1; no strip is left on a
// missing Voicemeeter device. Engine state only: no audio device is opened, nothing is captured.
static int runWizardAppsTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto exeOf = [] (const AppSource& s) { return s.targets.size() == 1 ? s.targets.front().exe : String ("(" + String ((int) s.targets.size()) + " targets)"); };
    const StringArray noVoicemeeter { "Speakers (Realtek(R) Audio)", "CABLE Input (VB-Audio Virtual Cable)", "Headphones (USB Audio)" };
    const String trio ("DESKTOP = everything else, DISCORD = Discord, SPOTIFY = Spotify");

    out ("Nothing ticked");
    {
        const auto plan = Guide::planAppStrips ({}, {});
        check (Guide::describeAppPlan (plan) == trio, "the page says: " + Guide::describeAppPlan (plan));
        Engine e;
        for (int a = 0; a < NumApps; ++a) { e.strips[StripApp1 + a].route[BusB1] = true; e.strips[StripApp1 + a].route[BusA1] = true; }   // worst case before
        Guide::applyAppPlan (e, plan);
        auto& d = e.devices.apps;
        check (d[0].on && d[0].sourceType == AppCap::SourceEverything && d[0].label == "DESKTOP", "DESKTOP: everything else");
        check (d[1].on && d[1].sourceType == AppCap::SourceApps && exeOf (d[1]) == "Discord.exe" && d[1].label == "DISCORD", "DISCORD: Discord.exe (" + exeOf (d[1]) + ")");
        check (d[2].on && d[2].sourceType == AppCap::SourceApps && exeOf (d[2]) == "Spotify.exe" && d[2].label == "SPOTIFY", "SPOTIFY: Spotify.exe (" + exeOf (d[2]) + ")");
        check (! e.strips[StripApp2].route[BusB1].load(), "the DISCORD strip is not on B1 (friends would hear themselves)");
        bool a1 = false;
        for (int a = 0; a < NumApps; ++a) a1 = a1 || e.strips[StripApp1 + a].route[BusA1].load();
        check (! a1, "A1 off on all three: the apps play to your headphones themselves (no doubling)");
        bool onDevice = false;
        for (auto& s : d) onDevice = onDevice || (s.on && s.sourceType == AppCap::SourceDevice);
        check (! onDevice, "no strip left on a playback device (the Voicemeeter ones don't exist here)");
        check (e.fixMissingAppDefaults (noVoicemeeter, true) == 0, "nothing left for the engine's missing-default fix");
        const auto cfg = e.appConfig (0);
        bool exDiscord = false, exSpotify = false;
        for (auto& t : cfg.excluded) { exDiscord = exDiscord || t.exe.equalsIgnoreCase ("Discord.exe"); exSpotify = exSpotify || t.exe.equalsIgnoreCase ("Spotify.exe"); }
        check (exDiscord && exSpotify, "DESKTOP leaves Discord and Spotify to their own strips (no double capture)");
        check (e.strips[StripApp1].label == "DESKTOP" && e.strips[StripApp2].label == "DISCORD" && e.strips[StripApp3].label == "SPOTIFY", "strip labels match");
    }
    out ("Spotify and Discord ticked, in that order (they come pre-ticked without Voicemeeter)");
    {
        const auto plan = Guide::planAppStrips ({ "Spotify.exe", "Discord.exe" }, { "Spotify", "Discord" });
        check (Guide::describeAppPlan (plan) == trio, "same strips as nothing ticked: " + Guide::describeAppPlan (plan));
        check (plan[1].picked && plan[2].picked && ! plan[0].picked, "Discord and Spotify on their own strips, DESKTOP filled in");
    }
    out ("Other apps");
    {
        auto plan = Guide::planAppStrips ({ "chrome.exe" }, { "Google Chrome" });
        check (plan[0].exe == "chrome.exe" && plan[0].label == "GOOGLE CHR" && plan[1].exe == "Discord.exe" && plan[2].exe == "Spotify.exe",
               "one app takes DESKTOP's strip: " + Guide::describeAppPlan (plan));
        plan = Guide::planAppStrips ({ "chrome.exe", "game.exe" }, { "Chrome", "Game" });
        check (plan[0].exe == "chrome.exe" && plan[2].exe == "game.exe" && plan[1].exe == "Discord.exe", "two apps leave the DISCORD strip alone: " + Guide::describeAppPlan (plan));
        plan = Guide::planAppStrips ({ "DiscordPTB.exe", "chrome.exe" }, { "Discord PTB", "Chrome" });
        check (plan[1].exe == "DiscordPTB.exe" && plan[0].exe == "chrome.exe" && plan[2].exe == "Spotify.exe", "Discord PTB goes on the DISCORD strip: " + Guide::describeAppPlan (plan));
        plan = Guide::planAppStrips ({ "Discord.exe", "discord.exe" }, { "Discord", "Discord" });
        check (plan[1].exe == "Discord.exe" && plan[0].everythingElse && plan[2].exe == "Spotify.exe", "the same app twice counts once");
        Engine e;
        for (int a = 0; a < NumApps; ++a) e.strips[StripApp1 + a].route[BusB1] = true;
        Guide::applyAppPlan (e, Guide::planAppStrips ({ "a.exe", "b.exe", "Discord.exe" }, { "A", "B", "Discord" }));
        check (e.devices.apps[1].label == "DISCORD" && ! e.strips[StripApp2].route[BusB1].load(), "Discord ticked after two others: still the DISCORD strip, not on B1");
        check (e.strips[StripApp1].route[BusB1].load() && e.strips[StripApp3].route[BusB1].load(), "the other strips keep the B1 setting you gave them");
    }
    out (fails == 0 ? "WIZARD APPS: ALL OK" : "WIZARD APPS: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

// --selftest mic-mono <log>: ONE-SIDED MIC. A single mic on a 2-input interface (AudioBox Go: input 2 is the instrument
// jack) set to stereo comes out on the left only. The per-window verdict on its own, then a test engine (no audio device)
// fed left-only talking: micOneSided() says "left" after 3 talking seconds, a silent second keeps it, a real stereo
// source clears it; setMicMono() puts the voice in both ears, live; the mode survives a session save / load.
// prepare: runSelfTest hands in the engine's prepareAll (private).
static int runMicMonoTest (const File& logFile, const std::function<void (Engine&)>& prepare)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };

    out ("One window's verdict (Engine::oneSidedFrom)");
    {
        const int N = 48000;
        auto en = [N] (double rmsDb) { const double g = std::pow (10.0, rmsDb / 20.0); return g * g * (double) N; };   // energy of N samples at that rms
        check (Engine::oneSidedFrom (en (-30.0), 0.0, N) == 0, "left talking, right empty: left only");
        check (Engine::oneSidedFrom (0.0, en (-30.0), N) == 1, "right talking, left empty: right only");
        check (Engine::oneSidedFrom (en (-30.0), en (-75.0), N) == 0, "right at -75 dBFS (a bare instrument jack's hiss): still left only");
        check (Engine::oneSidedFrom (en (-25.0), en (-58.0), N) == 0, "33 dB apart: left only");
        check (Engine::oneSidedFrom (en (-30.0), en (-33.0), N) == -1, "both sides talking (a stereo mic): not one-sided");
        check (Engine::oneSidedFrom (en (-40.0), en (-60.0), N) == -1, "20 dB apart and the quiet side still alive: not one-sided");
        check (Engine::oneSidedFrom (en (-62.0), 0.0, N) == -2, "too quiet to tell (-62 dBFS)");
        check (Engine::oneSidedFrom (0.0, 0.0, N) == -2 && Engine::oneSidedFrom (en (-30.0), 0.0, 0) == -2, "silence / no samples: too quiet to tell");
    }

    out ("Through the mixer (test engine, no audio device)");
    const auto prevOverride = Engine::sessionOverride;
    Engine::sessionOverride = logFile.getSiblingFile ("mic-mono-session.xml");
    {
        Engine e;
        prepare (e);
        for (int st = 0; st < NumStrips; ++st) for (int b = 0; b < NumBuses; ++b) e.strips[st].route[b] = false;
        e.strips[StripMic].route[BusB1] = true;
        e.strips[StripMic].mute = false; e.strips[StripMic].gainDb = 0.0f; e.micFxBypass = true; e.monitorMode = 0; e.micHearDb = 0.0f;
        for (auto& b : e.buses) { b.gainDb = 0.0f; b.mute = false; }
        e.asioActive = false;   // B1 (what Discord hears) is the main output
        std::vector<float> inL (480), inR (480), o0 (480), o1 (480);
        const float* ins[2] = { inL.data(), inR.data() };
        float* outs[2] = { o0.data(), o1.data() };
        int64 t = 0;
        float bl = 0.0f, br = 0.0f;   // B1's rms, left / right, over the second half of the last second
        // one second of "talking" (a 0.1 sine, about -23 dBFS rms) on the chosen inputs, then the 1 Hz judgement
        auto second = [&] (float lAmp, float rAmp)
        {
            double sumL = 0.0, sumR = 0.0; int cnt = 0;
            for (int k = 0; k < 100; ++k)
            {
                for (size_t i = 0; i < 480; ++i) { const float v = (float) std::sin ((double) (t++) * 0.05); inL[i] = lAmp * v; inR[i] = rAmp * v; }
                static_cast<AudioIODeviceCallback&> (e).audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
                if (k >= 50) for (size_t i = 0; i < 480; ++i) { sumL += o0[i] * o0[i]; sumR += o1[i] * o1[i]; ++cnt; }
            }
            bl = (float) std::sqrt (sumL / jmax (1, cnt)); br = (float) std::sqrt (sumR / jmax (1, cnt));
            e.judgeMicSides();   // what timerCallback() does once a second
        };
        const float quiet = 1.0e-6f;
        auto lvl = [&] { return "B1 L " + String (bl, 4) + " / R " + String (br, 4); };
        check (e.micOneSided() == -1, "a new engine: no verdict");

        e.devices.micChannels = 2; e.devices.micInA = 0; e.devices.micInB = 1;   // stereo: input 1 left, input 2 right
        e.judgeMicSides();   // the timer's first look in stereo: starts counting
        second (0.1f, 0.0f);
        check (bl > 0.01f && br < quiet, "stereo with the mic on input 1 only: Discord hears the left ear only - the bug (" + lvl() + ")");
        check (e.micOneSided() == -1, "after 1 talking second: no verdict yet");
        second (0.1f, 0.0f);
        check (e.micOneSided() == -1, "after 2: still none");
        second (0.1f, 0.0f);
        check (e.micOneSided() == 0, "after 3 talking seconds: only the left (input A) has signal");
        second (0.0f, 0.0f);
        check (e.micOneSided() == 0, "a silent second (not talking) keeps the verdict");
        second (0.1f, 0.1f);
        check (e.micOneSided() == -1, "both sides carry signal (a real stereo source): cleared");
        for (int s = 0; s < 3; ++s) second (0.0f, 0.1f);
        check (e.micOneSided() == 1, "the mic on input 2 only, 3 seconds: only the right (input B)");

        e.setMicMono (1);
        check (e.devices.micChannels == 1 && e.micOneSided() == -1, "setMicMono (1): mono from input B, the warning gone");
        second (0.0f, 0.1f);
        check (bl > 0.01f && std::abs (bl - br) <= 1.0e-4f * bl, "...live, no device restart: the voice in both ears (" + lvl() + ")");
        e.setMicMono (0);
        check (e.devices.micChannels == 0, "setMicMono (0): mono from input A");
        second (0.1f, 0.0f);
        check (bl > 0.01f && std::abs (bl - br) <= 1.0e-4f * bl, "...both ears (" + lvl() + ")");
        second (0.0f, 0.1f);
        check (bl < quiet && br < quiet, "...and input B is no longer heard (" + lvl() + ")");
        for (int s = 0; s < 3; ++s) second (0.1f, 0.0f);
        check (e.micOneSided() == -1, "in mono nothing is one-sided: no verdict however long you talk");
        e.devices.micChannels = 2;
        e.judgeMicSides();
        for (int s = 0; s < 2; ++s) second (0.0f, 0.1f);
        e.devices.micInA = 2; e.devices.micInB = 3;   // other inputs picked: start counting again
        e.judgeMicSides();
        second (0.0f, 0.1f);
        check (e.micOneSided() == -1, "another input pair: the count starts again");
    }
    {
        Engine e;
        e.devices.micChannels = 1;
        auto s = e.buildSession();
        auto* dev = s != nullptr ? s->getChildByName ("Devices") : nullptr;
        check (dev != nullptr && dev->getIntAttribute ("micChannels", -1) == 1, "saved in the session (<Devices micChannels=\"1\">)");
        Engine f;
        bool all = true;
        for (int mode : { 0, 1, 2, 3 })
        {
            e.devices.micChannels = mode;
            auto s2 = e.buildSession();
            XmlElement root ("VoxDeck");
            if (auto* d2 = s2 != nullptr ? s2->getChildByName ("Devices") : nullptr) root.addChildElement (new XmlElement (*d2));
            f.devices.micChannels = mode == 0 ? 2 : 0;
            f.loadFrom (root);
            if (f.devices.micChannels != mode) { all = false; out ("    mode " + String (mode) + " came back as " + String (f.devices.micChannels)); }
        }
        check (all, "every mode (mono 1, mono 2, stereo, summed) saved and loaded");
        f.devices.micChannels = 2;
        if (auto xml = XmlDocument::parse (String ("<VoxDeck><Devices mic=\"Microphone (AudioBox Go)\"/></VoxDeck>"))) f.loadFrom (*xml);
        check (f.devices.micChannels == 0, "an older session without it: mono (input 1)");
    }
    Engine::sessionOverride = prevOverride;
    out (fails == 0 ? "MIC MONO: ALL OK" : "MIC MONO: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

// VoxDeck.exe --selftest midi-melody <log>
// The MIDI-melody feature. Writes a tiny type-1 .mid (120 BPM, 480 tpqn, 3 notes) next to the log, reads it back
// with Melody::load and checks the note count, pitches and tick->second timing; then bounces it offline through a
// loaded clip with Lab::renderMelodyToWav and checks the WAV is non-silent and about the right length. No audio device.
static int runMidiMelodyTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto approx = [] (double a, double b, double tol) { return std::abs (a - b) < tol; };

    const int tpqn = 480;
    const double secPerBeat = 0.5;   // 120 BPM
    auto midiFile = logFile.getSiblingFile ("melody-test.mid");
    {
        MidiMessageSequence track;
        track.addEvent (MidiMessage::tempoMetaEvent (500000));   // 120 BPM = 500000 us / quarter
        auto addNote = [&] (int note, double startBeat, double lenBeats, float vel)
        {
            track.addEvent (MidiMessage::noteOn  (1, note, vel).withTimeStamp (startBeat * tpqn));
            track.addEvent (MidiMessage::noteOff (1, note).withTimeStamp ((startBeat + lenBeats) * tpqn));
        };
        addNote (60, 0.0, 1.0, 0.8f);   // C4 at beat 0, 1 beat
        addNote (64, 1.0, 1.0, 0.8f);   // E4 at beat 1, 1 beat
        addNote (67, 2.0, 2.0, 0.8f);   // G4 at beat 2, 2 beats
        track.updateMatchedPairs();
        MidiFile mf;
        mf.setTicksPerQuarterNote (tpqn);
        mf.addTrack (track);
        midiFile.deleteFile();
        FileOutputStream os (midiFile);
        if (! os.openedOk()) { out ("could not write the test MIDI file"); return 1; }
        mf.writeTo (os);
    }

    out ("Parser (120 BPM: 1 beat = 0.5 s)");
    Melody mel;
    check (mel.load (midiFile), "Melody::load reads the file");
    check (mel.notes.size() == 3, "3 notes parsed (" + String ((int) mel.notes.size()) + ")");
    if (mel.notes.size() == 3)
    {
        check (mel.notes[0].note == 60 && mel.notes[1].note == 64 && mel.notes[2].note == 67, "pitches 60, 64, 67 in time order");
        check (approx (mel.notes[0].startSec, 0.0, 0.005), "note 1 starts at 0.0 s (" + String (mel.notes[0].startSec, 3) + ")");
        check (approx (mel.notes[1].startSec, secPerBeat, 0.005), "note 2 starts at 0.5 s (" + String (mel.notes[1].startSec, 3) + ")");
        check (approx (mel.notes[2].startSec, 2.0 * secPerBeat, 0.005), "note 3 starts at 1.0 s (" + String (mel.notes[2].startSec, 3) + ")");
        check (approx (mel.notes[0].lenSec, secPerBeat, 0.005), "note 1 is 0.5 s long (" + String (mel.notes[0].lenSec, 3) + ")");
        check (approx (mel.notes[2].lenSec, 2.0 * secPerBeat, 0.005), "note 3 is 1.0 s long (" + String (mel.notes[2].lenSec, 3) + ")");
    }
    check (approx (mel.lengthSec, 4.0 * secPerBeat, 0.01), "melody length is 2.0 s (" + String (mel.lengthSec, 3) + ")");

    out ("Offline bounce (Lab::renderMelodyToWav)");
    {
        Lab lab;
        lab.prepare (48000.0, 512);
        auto clip = std::make_shared<LabSample>();
        clip->sourceRate = 48000.0;
        clip->buf.setSize (2, 24000);   // 0.5 s of a 220 Hz tone
        for (int i = 0; i < 24000; ++i)
        {
            const float v = 0.4f * (float) std::sin (MathConstants<double>::twoPi * 220.0 * i / 48000.0);
            clip->buf.setSample (0, i, v); clip->buf.setSample (1, i, v);
        }
        clip->name = "tone";
        lab.setSample (clip);

        auto dir = logFile.getParentDirectory().getChildFile ("melody-bounce");
        dir.createDirectory();
        String err;
        auto wav = lab.renderMelodyToWav (mel, dir, err, "melody-bounce-test", Playlist::RecWav16);
        check (wav != File() && wav.existsAsFile(), "a WAV was written (" + (wav == File() ? err : wav.getFileName()) + ")");
        if (wav.existsAsFile())
        {
            AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (wav));
            check (r != nullptr, "the WAV reads back");
            if (r != nullptr)
            {
                const double secs = r->lengthInSamples / r->sampleRate;
                check (secs > 1.0 && secs < 4.5, "about the right length (melody 2 s): " + String (secs, 2) + " s");
                const int toRead = (int) jmin (r->lengthInSamples, (juce::int64) 480000);
                AudioBuffer<float> b ((int) r->numChannels, toRead);
                r->read (&b, 0, toRead, 0, true, true);
                check (b.getMagnitude (0, toRead) > 0.01f, "the bounce is not silent (peak " + String (b.getMagnitude (0, toRead), 3) + ")");
            }
        }
        dir.deleteRecursively();
    }
    midiFile.deleteFile();
    out (fails == 0 ? "MIDI MELODY: ALL OK" : "MIDI MELODY: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

// The one-click update toast: a bright INSTALL button that runs the install action.
static int runToastActionTest (const File& logFile)
{
    StringArray log;
    int fails = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { if (! ok) ++fails; out (String (ok ? "  ok    " : "  FAIL  ") + what); };
    auto render = [] (ToastComp& tc) { Image img (Image::ARGB, jmax (1, tc.getWidth()), jmax (1, tc.getHeight()), true); Graphics g (img); tc.paint (g); };   // populates the button rects

    out ("Update toast: one-click INSTALL");
    Component parent;
    parent.setSize (700, 200);
    ToastComp tc;
    parent.addAndMakeVisible (tc);

    tc.show ("Just some info", 0, 5.0);
    render (tc);
    check (tc.actionBounds().isEmpty(), "a plain toast has no action button");

    bool fired = false;
    tc.show ("VoxDeck 9.9.9 is ready - one click installs it", 1, 30.0, {}, Tips::Toasts, "INSTALL", [&] { fired = true; });
    check (tc.isVisible(), "the update toast is showing");
    render (tc);
    auto ab = tc.actionBounds();
    check (! ab.isEmpty(), "it has an INSTALL button");
    check (tc.hitTest (ab.getCentreX(), ab.getCentreY()), "the button is clickable (hitTest)");
    check (tc.clickAt (ab.getCentre()), "clicking the button is consumed");
    check (fired, "...and runs the install action");
    check (! tc.isVisible(), "...and the toast dismisses");

    fired = false;
    tc.show ("again", 1, 30.0, {}, Tips::Toasts, "INSTALL", [&] { fired = true; });
    render (tc);
    check (! tc.clickAt (Point<int> (48, tc.getHeight() / 2)), "clicking the message text isn't the button");
    check (! fired, "...so it doesn't install by accident");

    out (fails == 0 ? "TOAST ACTION: ALL OK" : "TOAST ACTION: FAIL (" + String (fails) + ")");
    return fails == 0 ? 0 : 1;
}

int runSelfTest (const String& flpPath, const File& logFile)
{
    if (flpPath == "rack-drop") return runRackDropTest (logFile);
    if (flpPath == "app-defaults") return runAppDefaultsTest (logFile);   // APP strips on a PC without Voicemeeter
    if (flpPath == "routing") return runRoutingCheckTest (logFile);       // ROUTING CHECK: problems found, one-click fixes clear them
    if (flpPath == "accessibility") return runAccessibilityTest (logFile, [] (Engine& e) { e.prepareAll (48000.0, 480); });   // A1 / A2 in one ear, B1 untouched
    if (flpPath == "crop") return runCropTest (logFile);   // crop writer, click-to-stop previews, drag-out, update cleanup
    if (flpPath == "hotkeys") { extern int runHotkeySelfTest (const File&); return runHotkeySelfTest (logFile); }   // HotkeyTest.cpp: simulated keyboard
    if (flpPath == "update" || flpPath == "update-live") { extern int runUpdaterSelfTest (bool, const File&); return runUpdaterSelfTest (flpPath == "update-live", logFile); }
    if (flpPath == "monitor-default") return runMonitorDefaultTest (logFile, logFile.getSiblingFile ("user-session-copy.xml"));
    if (flpPath == "quickfx") return runQuickFxTest (logFile);   // QuickFxTest.cpp: QUICK FX through the mixer
    if (flpPath == "fifo-splice") return runFifoSpliceTest (logFile);
    if (flpPath == "playlist-stream") return runPlaylistStreamTest (logFile);
    if (flpPath == "playlist-tools") return runPlaylistToolsTest (logFile);
    if (flpPath == "mashup") return runMashupSelfTest (logFile);   // tempo detection, time-stretch, mashup render
    if (flpPath == "stems" || flpPath == "stems-runtime") return runStemsSelfTest (flpPath, logFile);
    // VoxDeck.exe --selftest bridge <log>   ("bridge-ui" also opens the plugin's own window for a moment)
    if (flpPath.equalsIgnoreCase ("bridge") || flpPath.equalsIgnoreCase ("bridge-ui")) return runBridgeSelfTest (logFile, flpPath.endsWithIgnoreCase ("-ui"));
    if (flpPath.equalsIgnoreCase ("bridge-ui-hold")) return runBridgeSelfTest (logFile, true, true);
    if (flpPath == "vx") return runVxSelfTest (logFile);
    if (flpPath == "vxsnap") return runVxSnapshots (logFile);
    if (flpPath == "plugins") return runPluginScanTest (logFile);
    if (flpPath == "micpresets") return runMicPresetsTest (logFile);
    if (flpPath == "flp-parse") return runFlpParseTest (logFile);   // FL project reading only (FL 21/25/26 streams), no plugins loaded
    if (flpPath == "wizard-apps") return runWizardAppsTest (logFile);   // setup wizard: APP strips for a PC without Voicemeeter
    if (flpPath == "bug-report") return runBugReportTest (logFile);   // Menu > Bug report / diagnostics
    if (flpPath == "midi-melody") return runMidiMelodyTest (logFile);   // Play Area: drop a .mid, play the clip through the tune, bounce to a pad
    if (flpPath == "toast-action") return runToastActionTest (logFile); // the one-click INSTALL update toast
    if (flpPath == "auto-fix") return runAutoFixTest (logFile);        // Menu > Fix my setup automatically (Engine::autoFixSetup)
    if (flpPath == "mic-mono") return runMicMonoTest (logFile, [] (Engine& e) { e.prepareAll (48000.0, 480); });   // ONE-SIDED MIC: detection, setMicMono, the saved mode
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };

    File flp (flpPath);
    if (! flp.existsAsFile()) flp = FlpImport::findDefaultProject();
    out ("Project: " + flp.getFullPathName());

    FlpImport::Project P; String err;
    if (! FlpImport::load (flp, P, err)) { out ("LOAD FAILED: " + err); return 1; }
    out ("FL version " + P.flVersion + ", inserts " + String ((int) P.inserts.size()) + ", samples " + String ((int) P.samples.size()));
    for (auto& s : P.micChain)
        out ("  mic slot: ins " + String (s.insert) + " #" + String (s.index) + " " + s.internalName + " / " + s.vstName
             + (s.enabled ? " [on]" : " [off]") + " mix " + String (s.mix, 2) + " vst3comp " + String ((int) s.vst3Component.getSize()));
    out ("  sounds insert: " + String (P.soundsInsert) + " slots " + String ((int) P.soundsChain.size()));
    int found = 0, total = 0;
    for (auto& s : P.samples) if (s.rawPath.isNotEmpty()) { ++total; if (s.found) ++found; }
    out ("  samples with files: " + String (found) + " / " + String (total));

    Engine engine;
    engine.micChain.prepare (48000.0, 480);
    engine.soundsChain.prepare (48000.0, 480);
    engine.soundboard.prepare (48000.0, 480);
    StringArray notes;
    for (auto& s : P.micChain)
    {
        out ("  loading " + s.internalName + " / " + s.vstName + " ...");
        StringArray n;
        if (auto slot = engine.slotFromFl (s, engine.micChain, n)) engine.micChain.add (slot);
        notes.addArray (n);
        out ("     " + n.joinIntoString (" | "));
    }
    for (auto& s : P.soundsChain)
    {
        out ("  loading (sounds) " + s.internalName + " / " + s.vstName + " ...");
        StringArray n;
        if (auto slot = engine.slotFromFl (s, engine.soundsChain, n)) engine.soundsChain.add (slot);
        notes.addArray (n);
        out ("     " + n.joinIntoString (" | "));
    }
    notes.addArray (engine.importFlp (P, false, true));
    out ("Import notes:");
    for (auto& n : notes) out ("  " + n);

    // compare restored VST3 state with what FL saved
    int k = 0;
    for (auto& s : P.micChain)
    {
        if (s.internalName != "Fruity Wrapper" || ! s.isVst3) continue;
        for (int i = 0; i < engine.micChain.size(); ++i)
        {
            auto slot = engine.micChain.get (i);
            if (slot->desc.name.equalsIgnoreCase (s.vstName) || slot->name.equalsIgnoreCase (s.vstName))
            { out ("  state check " + s.vstName + ": " + checkVst3StateMatches (*slot, s)); ++k; break; }
        }
    }

    out ("Mic chain now:");
    for (int i = 0; i < engine.micChain.size(); ++i)
    {
        auto s = engine.micChain.get (i);
        String params;
        if (s->proc != nullptr && s->name.containsIgnoreCase ("Fresh Air"))
            for (auto* p : s->proc->getParameters()) params << p->getName (32) << "=" << String (p->getValue(), 3) << " ";
        out ("  " + String (i + 1) + ". " + s->name + (s->enabled.load() ? " [on]" : " [off]") + (s->isLoaded() ? "" : "  NOT LOADED: " + s->loadError)
             + "  latency " + String (s->latency) + (params.isNotEmpty() ? "  {" + params + "}" : String()));
    }

    // push a voice-like test signal through the chain
    AudioBuffer<float> buf (2, 480);
    Random rnd (1);
    double phase = 0;
    float peakIn = 0, peakOut = 0; bool bad = false;
    const auto t0 = Time::getMillisecondCounterHiRes();
    const int blocks = 200;
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 480; ++i)
        {
            const float env = (b / 25) % 2 == 0 ? 0.3f : 0.02f;
            const float v = env * ((float) std::sin (phase) * 0.7f + (rnd.nextFloat() * 2 - 1) * 0.3f);
            phase += 2 * MathConstants<double>::pi * 180.0 / 48000.0;
            buf.setSample (0, i, v); buf.setSample (1, i, v);
            peakIn = jmax (peakIn, std::abs (v));
        }
        engine.micChain.process (buf, 480);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 480; ++i)
            {
                const float v = buf.getSample (c, i);
                if (! std::isfinite (v)) bad = true;
                peakOut = jmax (peakOut, std::abs (v));
            }
    }
    const double ms = Time::getMillisecondCounterHiRes() - t0;
    out ("Processed " + String (blocks) + " blocks (" + String (blocks * 10) + " ms of audio) in " + String (ms, 1) + " ms. peak in "
         + String (peakIn, 3) + " out " + String (peakOut, 3) + (bad ? "  NaN/Inf DETECTED" : "  (all finite)"));

    // decode a few sounds
    int ok = 0, tried = 0;
    for (auto& p : engine.soundboard.pads)
    {
        if (! p.file.existsAsFile() || tried >= 12) continue;
        ++tried;
        std::unique_ptr<AudioFormatReader> r (engine.soundboard.formats.createReaderFor (p.file));
        if (r != nullptr) ++ok;
        else out ("  can't decode: " + p.file.getFullPathName());
    }
    out ("Decoded " + String (ok) + " / " + String (tried) + " sample files");

    StringArray exts; int dec = 0, all = 0;
    for (auto& p : engine.soundboard.pads)
    {
        if (! p.file.existsAsFile()) continue;
        ++all;
        if (engine.soundboard.formats.findFormatForFileExtension (p.file.getFileExtension()) != nullptr) ++dec;
        else exts.addIfNotAlreadyThere (p.file.getFileExtension());
    }
    out ("Pads with a supported format: " + String (dec) + " / " + String (all) + (exts.isEmpty() ? String() : "  unsupported: " + exts.joinIntoString (",")));

    // ---- Play Area (lab)
    {
        auto& lab = engine.lab;
        lab.prepare (48000.0, 480);
        File src;
        for (auto& p : engine.soundboard.pads) if (p.file.existsAsFile() && p.file.hasFileExtension ("wav;mp3")) { src = p.file; break; }
        String labErr;
        if (! lab.loadFile (src, engine.soundboard.formats, labErr)) { out ("LAB load failed: " + labErr); bad = true; }
        else
        {
            auto s = lab.getSample();
            out ("Lab loaded " + src.getFileName() + "  " + String (s->buf.getNumSamples() / s->sourceRate, 2) + " s @ " + String ((int) s->sourceRate));

            struct Case { const char* name; std::function<void (LabParams&)> set; int note; };
            std::vector<Case> cases = {
                { "plain",            [] (LabParams&) {}, 0 },
                { "chipmunk",         [] (LabParams& p) { p.pitch = 12.0f; }, 0 },
                { "demon+reverse",    [] (LabParams& p) { p.pitch = -12.0f; p.drive = 0.35f; p.reverb = 0.25f; p.reverse = true; }, 0 },
                { "earrape",          [] (LabParams& p) { p.drive = 1.0f; p.crush = 0.35f; p.volumeDb = 6.0f; }, 0 },
                { "underwater",       [] (LabParams& p) { p.filter = -0.75f; p.wobble = 0.6f; p.reverb = 0.3f; }, 0 },
                { "robot+stutter",    [] (LabParams& p) { p.robot = 0.9f; p.stutter = 0.6f; p.echo = 0.4f; }, 0 },
                { "keyboard note +7", [] (LabParams&) {}, 7 },
                { "slowmo+highpass",  [] (LabParams& p) { p.speed = 0.5f; p.filter = 0.5f; }, 0 },
            };
            AudioBuffer<float> b (2, 480);
            for (auto& c : cases)
            {
                lab.params.reset();
                c.set (lab.params);
                lab.stopAll();
                b.clear(); lab.render (b, 480);   // consume the stop
                if (c.note != 0) lab.noteOn (c.note); else lab.play();
                float peak = 0; bool finite = true; int voicesSeen = 0;
                for (int blk = 0; blk < 300; ++blk)
                {
                    b.clear();
                    lab.render (b, 480);
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 480; ++i) { const float v = b.getSample (ch, i); if (! std::isfinite (v)) finite = false; peak = jmax (peak, std::abs (v)); }
                    std::vector<float> heads; lab.getPlayheads (heads); voicesSeen = jmax (voicesSeen, (int) heads.size());
                }
                if (c.note != 0) lab.noteOff (c.note);
                const bool caseOk = finite && peak > 0.001f && peak <= 1.0f;
                if (! caseOk) bad = true;
                out ("  lab " + String (c.name).paddedRight (' ', 18) + " peak " + String (peak, 3) + " voices " + String (voicesSeen) + (finite ? "" : "  NaN!") + (caseOk ? "  ok" : "  FAIL"));
            }

            // tape stop must bring everything to silence
            lab.params.reset(); lab.play();
            for (int blk = 0; blk < 20; ++blk) { b.clear(); lab.render (b, 480); }
            lab.tapeStop();
            for (int blk = 0; blk < 120; ++blk) { b.clear(); lab.render (b, 480); }
            std::vector<float> heads; lab.getPlayheads (heads);
            out ("  lab tape stop: voices left " + String ((int) heads.size()) + (heads.empty() ? "  ok" : "  FAIL"));
            if (! heads.empty()) bad = true;

            // save-as-pad render
            lab.params.reset(); lab.params.pitch = 5.0f; lab.params.echo = 0.3f;
            lab.params.regionStart = 0.0f; lab.params.regionEnd = 0.5f;
            String werr;
            auto wav = lab.renderToWav (logFile.getParentDirectory().getChildFile ("lab-test"), werr);
            std::unique_ptr<AudioFormatReader> rd (wav.existsAsFile() ? engine.soundboard.formats.createReaderFor (wav) : nullptr);
            out ("  lab renderToWav: " + (rd ? wav.getFileName() + "  " + String (rd->lengthInSamples / rd->sampleRate, 2) + " s" : "FAILED " + werr));
            if (rd == nullptr) bad = true;
        }

        // grab from the rolling mic buffer
        AudioBuffer<float> tone (2, 480);
        double ph = 0;
        for (int blk = 0; blk < 300; ++blk)   // 1 s silence, 1 s tone, 1 s silence
        {
            for (int i = 0; i < 480; ++i)
            {
                const float v = (blk >= 100 && blk < 200) ? 0.4f * (float) std::sin (ph) : 0.0f;
                ph += 2 * MathConstants<double>::pi * 440.0 / 48000.0;
                tone.setSample (0, i, v); tone.setSample (1, i, v);
            }
            lab.captureMic (tone, 480);
        }
        auto g = lab.grab (Lab::Mic, 10.0);
        const double gs = g ? g->buf.getNumSamples() / g->sourceRate : 0.0;
        out ("  lab grab mic: " + String (gs, 2) + " s after silence trim (expect ~1.06)" + (gs > 0.9 && gs < 1.3 ? "  ok" : "  FAIL"));
        if (! (gs > 0.9 && gs < 1.3)) bad = true;
    }

    // ---- routing matrix / mix-minus, driven offline through the real mixer callback
    {
        engine.prepareAll (48000.0, 480);
        for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) engine.strips[s].route[b] = false;
        engine.strips[StripMic].route[BusB1] = true;       // Discord hears the mic
        engine.strips[StripMic].route[BusB2] = true;       // the game hears the mic
        engine.strips[StripSounds].route[BusB1] = true;    // sounds only to Discord
        engine.buses[BusB2].gainDb = -30.0f;               // Steam Streaming Mic trim
        engine.micFxBypass = true;
        std::vector<float> inL (480), o0 (480), o1 (480);
        const float* ins[2] = { inL.data(), inL.data() };
        float* outs[2] = { o0.data(), o1.data() };
        auto runBlocks = [&] (int count, float level)
        {
            for (int k = 0; k < count; ++k)
            {
                if (k == 3) for (auto& b : engine.buses) { b.meter.l = 0; b.meter.r = 0; }   // skip the gain ramp-in
                for (int i = 0; i < 480; ++i) inL[(size_t) i] = level * (float) std::sin (i * 0.05);
                engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
            }
        };
        runBlocks (20, 0.5f);
        const float b1 = engine.buses[BusB1].meter.l.load(), b2 = engine.buses[BusB2].meter.l.load(), a1 = engine.buses[BusA1].meter.l.load();
        const bool okMix = b1 > 0.4f && b2 > 0.01f && b2 < 0.03f && a1 == 0.0f;
        out ("Routing: mic -> B1 " + String (b1, 3) + ", B2 (-30 dB trim) " + String (b2, 4) + ", A1 " + String (a1, 3) + (okMix ? "  ok" : "  FAIL"));
        if (! okMix) bad = true;
        engine.strips[StripMic].route[BusB2] = false;
        runBlocks (20, 0.5f);
        const bool okMinus = engine.buses[BusB2].meter.l.load() == 0.0f;
        out (String ("Routing: mic unrouted from B2 -> B2 silent") + (okMinus ? "  ok" : "  FAIL"));
        if (! okMinus) bad = true;
        engine.micFxBypass = false;
    }

    // ---- Sounds FX is one insert on the whole SOUNDS strip: an enabled effect must change a pad; a bypassed pad stays dry
    {
        const File snareFile ("C:/Program Files/Image-Line/FL Studio 21/Data/Patches/Packs/Legacy/Drums/Dance/Basic 808 Snare.wav");
        if (! snareFile.existsAsFile()) out ("Sounds FX insert: test sample missing");
        else
        {
            engine.prepareAll (48000.0, 480);
            for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) engine.strips[s].route[b] = false;
            engine.strips[StripSounds].route[BusB1] = true;   // B1 is the main output with WASAPI
            engine.buses[BusB2].gainDb = 0.0f;
            engine.soundsChain.clear();
            engine.soundsFxBypass = false;
            Pad pad;
            pad.name = "fxtest";
            pad.file = snareFile;
            engine.soundboard.addPad (pad);
            const int uid = engine.soundboard.pads.back().uid;
            std::vector<float> silence (480, 0.0f), o0 (480), o1 (480);
            const float* ins[2] = { silence.data(), silence.data() };
            float* outs[2] = { o0.data(), o1.data() };
            auto render = [&] (std::vector<float>& rec)
            {
                engine.soundboard.stopAll();
                for (int k = 0; k < 10; ++k) engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
                engine.soundboard.trigger (uid);
                rec.clear();
                for (int k = 0; k < 40; ++k)
                {
                    engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 480, {});
                    rec.insert (rec.end(), o0.begin(), o0.end());
                }
            };
            auto diffRatio = [] (const std::vector<float>& a, const std::vector<float>& b)
            {
                double d = 0, e = 0;
                for (size_t i = 0; i < a.size() && i < b.size(); ++i) { d += (a[i] - b[i]) * (a[i] - b[i]); e += a[i] * a[i]; }
                return e > 0 ? std::sqrt (d / e) : 0.0;
            };
            std::vector<float> dry, wet, bypassed;
            render (dry);
            auto slot = engine.soundsChain.makeEffectorSlot();
            if (auto* fx = dynamic_cast<EffectorLite*> (slot->proc.get()))
            {
                *fx->mode = 0;   // Distort
                *fx->x = 1.0f; *fx->y = 1.0f; *fx->mix = 1.0f;
            }
            slot->enabled = true;
            slot->mix = 1.0f;
            engine.soundsChain.add (slot);
            render (wet);
            engine.soundboard.find (uid)->bypassFx = true;
            render (bypassed);
            engine.soundboard.find (uid)->bypassFx = false;
            engine.soundsFxBypass = true;
            std::vector<float> insertOff;
            render (insertOff);
            engine.soundsFxBypass = false;
            double dryLevel = 0; for (auto v : dry) dryLevel = jmax (dryLevel, (double) std::abs (v));
            const double dWet = diffRatio (dry, wet), dByp = diffRatio (dry, bypassed), dOff = diffRatio (dry, insertOff);
            const bool okFx = dryLevel > 0.05 && dWet > 0.1 && dByp < 0.01 && dOff < 0.01;
            out ("Sounds FX insert (Effector Distort 100%): dry peak " + String (dryLevel, 3) + ", change " + String (dWet * 100.0, 1)
                 + "%, bypassed pad " + String (dByp * 100.0, 2) + "%, insert off " + String (dOff * 100.0, 2) + "%" + (okFx ? "  ok" : "  FAIL"));
            if (! okFx) bad = true;
            engine.soundboard.stopAll();
            engine.soundsChain.clear();
            engine.soundboard.removePad (uid);
        }
    }
    // ---- metronome: clicks land on the beat sample (±1) at 120 BPM for 4 bars, downbeats louder
    {
        Metronome mt;
        mt.prepare (48000.0);
        const double spb = 48000.0 * 60.0 / 120.0;   // 24000
        const int bs = 480, total = (int) (spb * 16) + bs;
        AudioBuffer<float> all (2, total);
        all.clear();
        AudioBuffer<float> blk (2, bs);
        for (int pos = 0; pos + bs <= total; pos += bs)
        {
            blk.clear();
            mt.render (blk, bs, pos / spb, (pos + bs) / spb, spb, 4);
            for (int c = 0; c < 2; ++c) all.copyFrom (c, pos, blk, c, 0, bs);
        }
        int worst = 0; bool found = true;
        float accPeak = 0.0f, otherPeak = 0.0f;
        for (int k = 0; k < 16; ++k)
        {
            const int at = (int) (k * spb);
            int onset = -1;
            for (int i = jmax (0, at - 50); i < at + 200 && i < total; ++i) if (std::abs (all.getSample (0, i)) > 1.0e-7f) { onset = i; break; }
            if (onset < 0) { found = false; continue; }
            worst = jmax (worst, std::abs ((onset - 1) - at));   // the raised-cosine attack starts at 0, so the first non-zero sample is at+1
            const float pk = all.getMagnitude (0, at, (int) (48000 * 0.04));
            if (k % 4 == 0) accPeak = jmax (accPeak, pk); else otherPeak = jmax (otherPeak, pk);
        }
        const bool okMetro = found && worst <= 1 && accPeak > otherPeak * 1.2f;
        out ("Metronome 120 BPM, 4 bars: worst timing error " + String (worst) + " samples, accent " + String (accPeak, 3) + " vs " + String (otherPeak, 3) + (okMetro ? "  ok" : "  FAIL"));
        if (! okMetro) bad = true;
    }

    {
        String info;
        const File kick ("C:/Program Files/Image-Line/FL Studio 21/Data/Patches/Packs/Legacy/Drums/Dance/Basic 808 Kick.wav");
        const bool okWave = kick.existsAsFile() && padWavesSelfCheck (kick, info);
        out ("Pad mini waveform: " + info + (okWave ? "  ok" : "  FAIL"));
        if (! okWave) bad = true;
    }
    // ---- A1 monitor tap: dry = the input, zero-latency (no lookahead slots) = the full chain; the main signal is always full
    {
        FxChain ch;
        ch.prepare (48000.0, 480);
        auto slot = ch.makeEffectorSlot();
        if (auto* fx = dynamic_cast<EffectorLite*> (slot->proc.get())) { *fx->mode = 0; *fx->x = 1.0f; *fx->mix = 1.0f; }
        slot->enabled = true;
        ch.add (slot);
        AudioBuffer<float> sig (2, 480), ref (2, 480), tap (2, 480);
        auto fill = [&] { for (int i = 0; i < 480; ++i) { const float v = 0.4f * (float) std::sin (i * 0.07); sig.setSample (0, i, v); sig.setSample (1, i, v); } };
        fill(); ref.makeCopyOf (sig);
        ch.process (sig, 480, tap, 2);
        float dDry = 0, dFull = 0;
        for (int i = 0; i < 480; ++i) dDry = jmax (dDry, std::abs (tap.getSample (0, i) - ref.getSample (0, i)));
        fill();
        ch.process (sig, 480, tap, 1);
        for (int i = 0; i < 480; ++i) dFull = jmax (dFull, std::abs (tap.getSample (0, i) - sig.getSample (0, i)));
        const bool okTap = dDry < 1.0e-6f && dFull < 1.0e-6f;
        out ("A1 monitor tap: dry tap = input " + String (dDry, 6) + ", zero-latency tap = full chain " + String (dFull, 6) + (okTap ? "  ok" : "  FAIL"));
        if (! okTap) bad = true;
    }
    // ---- missed-block detection: bursty-but-on-time callbacks count nothing, a skipped buffer counts once
    {
        const double sr = 48000.0; const int bs = 256; const double p = bs / sr;
        // drivers jitter around a fixed time grid (they can't drift away from the hardware clock), so the cases
        // are given as each callback's absolute time
        auto run = [&] (std::function<double (int)> at, int blocks)
        {
            CallbackClock cc; int missed = 0;
            for (int k = 0; k < blocks; ++k) if (cc.onCallback (100.0 + at (k), bs, sr)) ++missed;
            return missed;
        };
        Random rnd (11);
        const int regular = run ([&] (int k) { return k * p; }, 4000);
        const int bursty  = run ([&] (int k) { return k * p + (k % 2 == 1 ? 0.7 * p : 0.0); }, 4000);   // spacing 1.7 / 0.3
        const int bursty2 = run ([&] (int k) { return k * p + (k % 2 == 1 ? 0.9 * p : 0.0); }, 4000);   // spacing 1.9 / 0.1
        const int jitter  = run ([&] (int k) { return k * p + 0.8 * p * rnd.nextDouble(); }, 4000);
        const int drift   = run ([&] (int k) { return k * p * 1.0003; }, 20000);                         // PC clock vs device clock
        const int skipped = run ([&] (int k) { return k * p + (k >= 1500 ? p : 0.0); }, 4000);           // one buffer never came
        const int stall   = run ([&] (int k) { return k * p + (k >= 1500 ? 5.0 * p : 0.0); }, 4000);     // a long stall
        const bool okCb = regular == 0 && bursty == 0 && bursty2 == 0 && jitter == 0 && drift == 0 && skipped == 1 && stall == 1;
        out ("Missed-block detection: regular " + String (regular) + ", bursty 0.3/1.7 " + String (bursty) + ", bursty 0.1/1.9 " + String (bursty2)
             + ", random jitter " + String (jitter) + ", clock drift " + String (drift) + ", one skipped buffer " + String (skipped) + ", stall " + String (stall) + (okCb ? "  ok" : "  FAIL"));
        if (! okCb) bad = true;
    }

    {
        const File dir ("C:/Program Files/Image-Line/FL Studio 21/Data/Patches/Packs/Legacy/Drums/Dance");
        const File kick = dir.getChildFile ("Basic 808 Kick.wav"), snare = dir.getChildFile ("Basic 808 Snare.wav");
        Playlist::Arrangement arr;
        arr.bpm = 140.0;
        auto* c1 = arr.addFile (kick, 0, 0.0, engine.soundboard.formats);
        auto* c2 = arr.addFile (snare, 1, 2.0, engine.soundboard.formats);
        if (c1 == nullptr || c2 == nullptr) { out ("Playlist: test samples missing"); bad = true; }
        else
        {
            auto renderAll = [&] (Playlist::Arrangement& a, int blocks, AudioBuffer<float>& all)
            {
                Playlist::Player pl (engine.soundboard.formats);
                pl.prepare (48000.0, 480);
                pl.sync (a);
                pl.setPositionBeats (0.0);
                pl.play();
                all.setSize (2, blocks * 480); all.clear();
                AudioBuffer<float> blk (2, 480);
                for (int b = 0; b < blocks; ++b)
                {
                    blk.clear();
                    pl.render (blk, 480);
                    for (int ch = 0; ch < 2; ++ch) all.copyFrom (ch, b * 480, blk, ch, 0, 480);
                    Thread::sleep (1);   // let the disk-reader thread keep up, like a real-time callback would
                }
            };
            AudioBuffer<float> mixdown;
            renderAll (arr, 300, mixdown);
            bool finite = true; float peak = 0;
            for (int ch = 0; ch < 2; ++ch) for (int i = 0; i < mixdown.getNumSamples(); ++i)
            { const float v = mixdown.getSample (ch, i); if (! std::isfinite (v)) finite = false; peak = jmax (peak, std::abs (v)); }
            const bool okRender = finite && peak > 0.05f;
            out ("Playlist render (kick @ beat 1, snare @ beat 3, 140 BPM, 3 s): peak " + String (peak, 3) + (okRender ? "  ok" : "  FAIL"));
            if (! okRender) bad = true;

            // timing: snare alone at beat 2 (0-based) must start ~2 * 60/140 s in
            Playlist::Arrangement only;
            only.bpm = 140.0;
            only.addFile (snare, 0, 2.0, engine.soundboard.formats);
            renderAll (only, 200, mixdown);
            int first = -1;
            for (int i = 0; i < mixdown.getNumSamples() && first < 0; ++i) if (std::abs (mixdown.getSample (0, i)) > 0.02f) first = i;
            const int expect = (int) std::round (2.0 * 60.0 / 140.0 * 48000.0);
            const bool okTime = first >= 0 && std::abs (first - expect) < 600;
            out ("Playlist timing: snare starts at sample " + String (first) + ", expected ~" + String (expect) + (okTime ? "  ok" : "  FAIL"));
            if (! okTime) bad = true;

            // clip channel settings: pitch (resample), reverse, fades, pan, mute
            auto renderClip = [&] (std::function<void (Playlist::Clip&)> setup, AudioBuffer<float>& all)
            {
                Playlist::Arrangement a;
                a.bpm = 140.0;
                if (auto* cl = a.addFile (snare, 0, 0.0, engine.soundboard.formats)) setup (*cl);
                renderAll (a, 100, all);
            };
            auto lastAbove = [] (const AudioBuffer<float>& b, float th) { int l = -1; for (int i = 0; i < b.getNumSamples(); ++i) if (std::abs (b.getSample (0, i)) > th) l = i; return l; };
            auto peakAt = [] (const AudioBuffer<float>& b) { int at = 0; float p = 0; for (int i = 0; i < b.getNumSamples(); ++i) if (std::abs (b.getSample (0, i)) > p) { p = std::abs (b.getSample (0, i)); at = i; } return at; };
            auto rms = [] (const AudioBuffer<float>& b, int ch, int from, int n) { double s = 0; for (int i = from; i < from + n; ++i) s += b.getSample (ch, i) * b.getSample (ch, i); return (float) std::sqrt (s / n); };
            AudioBuffer<float> plain, up, rev, faded, panned, muted;
            renderClip ([] (Playlist::Clip&) {}, plain);
            renderClip ([] (Playlist::Clip& x) { x.pitchSemis = 12; }, up);
            renderClip ([&] (Playlist::Clip& x) { Playlist::reversedCopy (x.file, engine.soundboard.formats); x.reverse = true; }, rev);
            renderClip ([] (Playlist::Clip& x) { x.fadeInSec = x.lengthBeats * 60.0 / 140.0 * 0.5; }, faded);
            renderClip ([] (Playlist::Clip& x) { x.pan = -1.0f; }, panned);
            renderClip ([] (Playlist::Clip& x) { x.mute = true; }, muted);
            const int lp = lastAbove (plain, 0.01f), lu = lastAbove (up, 0.01f);
            const float ratio = lp > 0 ? (float) lu / (float) lp : 0.0f;
            const bool okPitch = ratio > 0.4f && ratio < 0.62f;
            out ("Clip pitch +12 st (resample): length ratio " + String (ratio, 2) + " (expect ~0.5)" + (okPitch ? "  ok" : "  FAIL"));
            const bool okRev = peakAt (rev) > peakAt (plain) + 2000;
            out ("Clip reverse: peak at " + String (peakAt (rev)) + " vs " + String (peakAt (plain)) + (okRev ? "  ok" : "  FAIL"));
            const float r0 = rms (plain, 0, 0, 1200), r1 = rms (faded, 0, 0, 1200);
            const bool okFade = r0 > 0.0f && r1 < r0 * 0.3f;
            out ("Clip fade-in: first 25 ms RMS " + String (r1, 4) + " vs " + String (r0, 4) + (okFade ? "  ok" : "  FAIL"));
            const bool okPan = rms (panned, 1, 0, 9600) < 1.0e-4f && rms (panned, 0, 0, 9600) > 0.001f;
            out (String ("Clip pan hard left: right channel silent") + (okPan ? "  ok" : "  FAIL"));
            const bool okMute = rms (muted, 0, 0, muted.getNumSamples()) < 1.0e-6f;
            out (String ("Clip mute: silent") + (okMute ? "  ok" : "  FAIL"));
            if (! (okPitch && okRev && okFade && okPan && okMute)) bad = true;
        }
    }

    // ---- built-in voice presets: every preset makes finite, non-silent audio
    {
        const auto names = VoiceFx::presetNames();
        StringArray res;
        bool allOk = true;
        for (int p = 0; p < names.size(); ++p)
        {
            VoiceFx v;
            v.applyPreset (p);
            v.prepareToPlay (48000.0, 480);
            AudioBuffer<float> b (2, 480);
            MidiBuffer midi;
            Random noise (p + 1);
            double ph = 0.0, sum = 0.0; bool finite = true;
            for (int blk = 0; blk < 100; ++blk)
            {
                for (int i = 0; i < 480; ++i)
                {
                    ph += 160.0 / 48000.0; ph -= std::floor (ph);
                    const float s = (float) (ph * 2.0 - 1.0) * 0.25f + (noise.nextFloat() - 0.5f) * 0.02f;
                    b.setSample (0, i, s); b.setSample (1, i, s);
                }
                v.processBlock (b, midi);
                for (int i = 0; i < 480; ++i) { const float o = b.getSample (0, i); if (! std::isfinite (o)) finite = false; if (blk >= 50) sum += o * o; }
            }
            const float r = (float) std::sqrt (sum / (50.0 * 480.0));
            const bool presetOk = finite && r > 0.01f && r < 2.0f;
            if (! presetOk) allOk = false;
            res.add (names[p] + " " + String (r, 3) + (presetOk ? "" : " FAIL"));
        }
        out ("Voice presets (RMS): " + res.joinIntoString (", ") + (allOk ? "  ok" : "  FAIL"));
        if (! allOk) bad = true;
    }
    // ---- Sound settings DSP: limiter ceiling, mono, crossfeed, rumble filter, gate; off = untouched
    {
        auto tone = [] (AudioBuffer<float>& b, double hz, float amp, float rightAmp)
        {
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const float s = (float) std::sin (MathConstants<double>::twoPi * hz * i / 48000.0);
                b.setSample (0, i, s * amp); b.setSample (1, i, s * rightAmp);
            }
        };
        const int N = 48000;
        AudioBuffer<float> b (2, N), ref (2, N);
        bool sndOk = true;
        StringArray res;

        BusSound off; off.prepare (48000.0);
        tone (b, 440.0, 0.5f, 0.5f); ref.makeCopyOf (b);
        for (int i = 0; i < N; i += 480) { AudioBuffer<float> blk (b.getArrayOfWritePointers(), 2, i, 480); off.process (blk, 480); }
        bool same = true; for (int i = 0; i < N; ++i) if (b.getSample (0, i) != ref.getSample (0, i)) { same = false; break; }
        res.add (String ("off=bit-exact ") + (same ? "ok" : "FAIL")); sndOk &= same;

        BusSound lim; lim.limiter = true; lim.ceilingDb = -1.0f; lim.prepare (48000.0);
        tone (b, 220.0, 1.8f, 1.8f);   // +5 dB over full scale
        for (int i = 0; i < N; i += 480) { AudioBuffer<float> blk (b.getArrayOfWritePointers(), 2, i, 480); lim.process (blk, 480); }
        const float pk = b.getMagnitude (0, N);
        const bool limOk = pk <= Decibels::decibelsToGain (-1.0f) + 1.0e-4f && pk > 0.5f;
        res.add ("limiter peak " + String (Decibels::gainToDecibels (pk), 2) + " dB " + (limOk ? "ok" : "FAIL")); sndOk &= limOk;

        BusSound mo; mo.mono = true; mo.prepare (48000.0);
        tone (b, 440.0, 0.6f, 0.0f);
        mo.process (b, 4800);
        const bool monoOk = std::abs (b.getSample (0, 100) - b.getSample (1, 100)) < 1.0e-6f && std::abs (b.getSample (0, 100)) > 0.0f;
        res.add (String ("mono ") + (monoOk ? "ok" : "FAIL")); sndOk &= monoOk;

        BusSound xf; xf.crossfeed = 2; xf.prepare (48000.0);
        tone (b, 200.0, 0.6f, 0.0f);
        for (int i = 0; i < N; i += 480) { AudioBuffer<float> blk (b.getArrayOfWritePointers(), 2, i, 480); xf.process (blk, 480); }
        const float bleed = b.getMagnitude (1, N / 2, N / 2), main = b.getMagnitude (0, N / 2, N / 2);
        const bool xfOk = bleed > main * 0.1f && bleed < main * 0.6f;
        res.add ("crossfeed far ear " + String (Decibels::gainToDecibels (bleed / jmax (1.0e-6f, main)), 1) + " dB " + (xfOk ? "ok" : "FAIL")); sndOk &= xfOk;

        MicPrep mp; mp.rumble = true; mp.prepare (48000.0);
        tone (b, 30.0, 0.5f, 0.5f);
        for (int i = 0; i < N; i += 480) { AudioBuffer<float> blk (b.getArrayOfWritePointers(), 2, i, 480); mp.process (blk, 480); }
        const float rum = b.getMagnitude (0, N / 2, N / 2);
        const bool rumOk = rum < 0.5f * 0.2f;
        res.add ("rumble 30 Hz " + String (Decibels::gainToDecibels (rum / 0.5f), 1) + " dB " + (rumOk ? "ok" : "FAIL")); sndOk &= rumOk;

        MicPrep gt; gt.gate = true; gt.gateDb = -40.0f; gt.prepare (48000.0);
        tone (b, 300.0, 0.003f, 0.003f);   // -50 dB hiss-level signal: should be gated
        for (int i = 0; i < N; i += 480) { AudioBuffer<float> blk (b.getArrayOfWritePointers(), 2, i, 480); gt.process (blk, 480); }
        const bool gateOk = b.getMagnitude (0, N / 2, N / 2) < 0.003f * 0.05f;
        res.add (String ("gate ") + (gateOk ? "ok" : "FAIL")); sndOk &= gateOk;

        out ("Sound settings: " + res.joinIntoString (", ") + (sndOk ? "  ok" : "  FAIL"));
        if (! sndOk) bad = true;
    }
    {
        // premium extras: auto-duck, push-to-talk / push-to-mute gate, export -> import round trip, safe start
        StringArray res; bool ok = true;
        auto& d = engine.duck;
        d.on = true; d.depthDb = -12.0f; d.thresholdDb = -40.0f; d.attackMs = 20.0f; d.releaseMs = 300.0f;
        AudioBuffer<float> mic (2, 480);
        float g = 1.0f;
        for (int i = 0; i < 100; ++i)   // talking (-20 dBFS) for 1 s
        {
            for (int s = 0; s < 480; ++s) { const float v = 0.1f * std::sin (s * 0.13f); mic.setSample (0, s, v); mic.setSample (1, s, v); }
            g = engine.updateDuck (mic, 480);
        }
        const float duckedDb = Decibels::gainToDecibels (g);
        mic.clear();
        for (int i = 0; i < 400; ++i) g = engine.updateDuck (mic, 480);   // 4 s of silence
        const float backDb = Decibels::gainToDecibels (g);
        const bool duckOk = duckedDb < -11.0f && duckedDb > -12.5f && backDb > -0.5f;
        res.add ("duck " + String (duckedDb, 1) + " dB then " + String (backDb, 1) + " dB " + (duckOk ? "ok" : "FAIL")); ok &= duckOk;
        d.on = false;

        engine.pttKey = Hotkey::parse ("123:0:0:0");   // F12
        engine.pttDown = false; engine.updateMicGate();
        const bool closedWhenUp = engine.micGated.load();
        engine.pttDown = true; engine.updateMicGate();
        const bool openWhenHeld = ! engine.micGated.load();
        engine.pttKey = {}; engine.ptmKey = Hotkey::parse ("19:0:0:0");
        engine.ptmDown = true; engine.updateMicGate();
        const bool ptmCloses = engine.micGated.load();
        engine.ptmDown = false; engine.updateMicGate();
        const bool pttOk = closedWhenUp && openWhenHeld && ptmCloses && ! engine.micGated.load();
        res.add (String ("ptt/ptm ") + (pttOk ? "ok" : "FAIL")); ok &= pttOk;

        // export -> import: keys and duck settings survive (chains left out: they'd reload every plugin)
        engine.duck.depthDb = -17.0f; engine.duck.target[StripSounds] = true;
        engine.panicKey = Hotkey::parse ("19:1:0:0");
        auto x = engine.buildSession();
        x->removeChildElement (x->getChildByName ("MicChain"), true);
        x->removeChildElement (x->getChildByName ("SoundsChain"), true);
        engine.duck.depthDb = -3.0f; engine.duck.target[StripSounds] = false; engine.panicKey = {}; engine.ptmKey = {};
        engine.loadFrom (*x);
        const bool rtOk = std::abs (engine.duck.depthDb.load() + 17.0f) < 0.01f && engine.duck.target[StripSounds].load()
                          && engine.panicKey.serialise() == "19:1:0:0" && engine.ptmKey.serialise() == "19:0:0:0";
        res.add (String ("export/import ") + (rtOk ? "ok" : "FAIL")); ok &= rtOk;
        engine.pttKey = engine.ptmKey = engine.panicKey = {}; engine.duck.depthDb = -12.0f; engine.duck.target[StripSounds] = false;
        engine.rebuildHotkeys();

        // safe start: a switched-on plugin stays unloaded but is still saved as on
        FxChain::safeStart = true;
        FxChain sc;
        sc.prepare (48000.0, 480);
        XmlElement cx ("MicChain");
        auto* slotX = cx.createNewChildElement ("Slot");
        slotX->setAttribute ("kind", "plugin"); slotX->setAttribute ("name", "Held plugin"); slotX->setAttribute ("enabled", true);
        slotX->createNewChildElement ("PLUGIN")->setAttribute ("name", "Held plugin");
        sc.fromXml (cx);
        FxChain::safeStart = false;
        auto back = sc.toXml ("MicChain");
        const auto* bs = back->getChildByName ("Slot");
        const bool safeOk = sc.size() == 1 && sc.get (0)->proc == nullptr && ! sc.get (0)->enabled.load() && bs != nullptr && bs->getBoolAttribute ("enabled");
        res.add (String ("safe start ") + (safeOk ? "ok" : "FAIL")); ok &= safeOk;

        // FL Studio's own plugins: an imported one becomes a bypassed "needs FL Studio" slot that keeps its FL state
        // byte-for-byte through save / load, can't be switched on, and passes audio untouched
        {
            MemoryBlock blob;
            Random br (7);
            for (int i = 0; i < 1500; ++i) { const auto b = (uint8) br.nextInt (256); blob.append (&b, 1); }
            FlpImport::Slot fs; fs.internalName = "Soundgoodizer"; fs.nativeData = blob; fs.enabled = true; fs.mix = 0.6f;
            FlpImport::Slot fe; fe.internalName = "Effector"; fe.nativeData = blob; fe.enabled = false;
            FxChain fc;
            fc.prepare (48000.0, 480);
            StringArray fn;
            if (auto a = engine.slotFromFl (fs, fc, fn)) fc.add (a);
            if (auto b = engine.slotFromFl (fe, fc, fn)) fc.add (b);
            if (auto p0 = fc.get (0)) fc.setPowered (p0, true);
            AudioBuffer<float> fb (2, 480), ref (2, 480);
            for (int i = 0; i < 480; ++i) fb.setSample (0, i, std::sin (i * 0.05f) * 0.5f), fb.setSample (1, i, std::cos (i * 0.03f) * 0.5f);
            ref.makeCopyOf (fb);
            fc.process (fb, 480);
            bool same = true;
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 480; ++i) same &= fb.getSample (c, i) == ref.getSample (c, i);
            auto fx = fc.toXml ("MicChain");
            FxChain fc2;
            fc2.prepare (48000.0, 480);
            fc2.fromXml (*fx);
            auto g0 = fc2.get (0), g1 = fc2.get (1);
            const bool flOk = fc.size() == 2 && same && ! fc.get (0)->enabled.load()
                && g0 != nullptr && g0->kind == "flnative" && g0->proc == nullptr && ! g0->enabled.load() && g0->flEnabled
                && g0->flName == "Soundgoodizer" && g0->flState == blob && std::abs (g0->mix.load() - 0.6f) < 0.001f
                && g0->name == "needs FL Studio: Soundgoodizer"
                && g1 != nullptr && g1->kind == "effector" && g1->flName == "Effector" && g1->flState == blob && ! g1->flEnabled;
            res.add (String ("fl placeholders ") + (flOk ? "ok" : "FAIL")); ok &= flOk;
        }

        out ("Extras: " + res.joinIntoString (", ") + (ok ? "  ok" : "  FAIL"));
        if (! ok) bad = true;
    }
    {
        // any interface: channel layouts (2 / 8 / 18 inputs), names that move, drivers that lock the buffer / rate,
        // drivers that report no latency, and bridges between 44.1 / 48 / 88.2 / 96 / 192 kHz
        StringArray res; bool ok = true;
        StringArray apollo;   // an Apollo-like layout
        for (int i = 1; i <= 8; ++i) apollo.add ("MIC/LINE/HIZ " + String (i));
        for (auto s : { "VIRTUAL 1", "VIRTUAL 2", "S/PDIF L", "S/PDIF R", "ADAT 1", "ADAT 2", "ADAT 3", "ADAT 4", "TALKBACK 1", "TALKBACK 2" }) apollo.add (s);
        BigInteger act; act.setBit (4); act.setBit (11);
        const bool posOk = Engine::compactPos (act, 4) == 0 && Engine::compactPos (act, 11) == 1 && Engine::compactPos (act, 7) == 0;
        res.add (String ("18-in compact ") + (posOk ? "ok" : "FAIL")); ok &= posOk;
        const bool nameOk = Engine::resolveChannel (0, "MIC/LINE/HIZ 3", apollo) == 2              // found by name
                            && Engine::resolveChannel (12, "ADAT 1", { "Input 1", "Input 2" }) == 1   // 2-in device: nearest
                            && Engine::resolveChannel (5, "", { "1", "2", "3", "4", "5", "6", "7", "8" }) == 5;   // 8-in: by index
        res.add (String ("channel names ") + (nameOk ? "ok" : "FAIL")); ok &= nameOk;
        const bool lockOk = Engine::lockedFrom ({ 256 }, 128, 256) && ! Engine::lockedFrom ({ 64, 128, 256 }, 128, 128)
                            && Engine::lockedFrom ({ 64, 128 }, 128, 256) && ! Engine::lockedFrom ({ 44100, 48000, 96000 }, 0, 48000);
        res.add (String ("locked driver ") + (lockOk ? "ok" : "FAIL")); ok &= lockOk;
        const bool latOk = Engine::latencyLooksOdd (0, 200, 48000.0) && Engine::latencyLooksOdd (200, 30000, 48000.0) && ! Engine::latencyLooksOdd (180, 220, 96000.0);
        res.add (String ("odd latency ") + (latOk ? "ok" : "FAIL")); ok &= latOk;

        // bridges: a 1 kHz tone in at one rate, out at another, paced like two real clocks
        auto bridge = [] (double pr, double cr, double freq, double seconds, double& outFreq, double& outLevel)
        {
            DriftFifo f (65536);
            f.setProducerRate (pr);
            const int pb = (int) std::round (pr * 0.005), cb = (int) std::round (cr * 0.010);   // 5 ms in, 10 ms out
            std::vector<float> pl ((size_t) pb), pr2 ((size_t) pb), ol ((size_t) cb), orr ((size_t) cb);
            double ph = 0.0, tp = 0.0, tc = 0.0;
            std::vector<float> got;
            while (tc < seconds)
            {
                while (tp <= tc + 0.02)
                {
                    for (int i = 0; i < pb; ++i) { pl[(size_t) i] = pr2[(size_t) i] = (float) (0.5 * std::sin (ph)); ph += MathConstants<double>::twoPi * freq / pr; }
                    f.push (pl.data(), pr2.data(), pb);
                    tp += pb / pr;
                }
                f.pull (ol.data(), orr.data(), cb, cr);
                tc += cb / cr;
                if (tc > seconds * 0.5) got.insert (got.end(), ol.begin(), ol.end());
            }
            int zc = 0; float pk = 0.0f;
            for (size_t i = 1; i < got.size(); ++i) { if ((got[i - 1] < 0.0f) != (got[i] < 0.0f)) ++zc; pk = jmax (pk, std::abs (got[i])); }
            outFreq = got.size() > 1 ? zc * 0.5 / (got.size() / cr) : 0.0;
            outLevel = pk;
        };
        for (auto [pr, cr] : std::initializer_list<std::pair<double, double>> { { 44100.0, 48000.0 }, { 48000.0, 44100.0 }, { 88200.0, 48000.0 },
                                                                                { 96000.0, 48000.0 }, { 192000.0, 48000.0 }, { 48000.0, 192000.0 } })
        {
            double fq = 0.0, lv = 0.0;
            bridge (pr, cr, 1000.0, 3.0, fq, lv);
            const bool b = std::abs (fq - 1000.0) < 15.0 && lv > 0.4 && lv < 0.6;
            res.add (String (pr / 1000.0, 1) + ">" + String (cr / 1000.0, 1) + "k " + String (fq, 0) + " Hz " + (b ? "ok" : "FAIL")); ok &= b;
        }
        {
            double fq = 0.0, lv = 0.0;
            bridge (192000.0, 48000.0, 40000.0, 3.0, fq, lv);   // ultrasonic: must not fold back into the audible band
            const bool aaOk = lv < 0.5 * 0.03;                  // > 30 dB down
            res.add ("192k 40 kHz alias " + String (Decibels::gainToDecibels (lv / 0.5), 0) + " dB " + (aaOk ? "ok" : "FAIL")); ok &= aaOk;
        }
        out ("Interfaces: " + res.joinIntoString (", ") + (ok ? "  ok" : "  FAIL"));
        if (! ok) bad = true;
    }
    {
        // Tips: master vs safety, per-id dismissal, persistence (and nothing changes for older sessions)
        auto& t = Tips::get();
        auto saved = t.toXml();
        bool ok = true;
        t.fromXml (nullptr);
        ok &= t.allowed (Tips::MicCoaching, "x") && t.allowed (Tips::MicSafety);
        t.setAll (false);
        ok &= ! t.allowed (Tips::MicCoaching) && ! t.allowed (Tips::Toasts) && t.allowed (Tips::MicSafety) && t.allowed (Tips::RoutingWarnings);   // safety keeps going
        t.setCategory (Tips::MicSafety, false);
        ok &= ! t.allowed (Tips::MicSafety);
        t.setAll (true); t.setCategory (Tips::MicSafety, true);
        t.dismiss ("yeti-side");
        ok &= ! t.allowed (Tips::MicCoaching, "yeti-side") && t.allowed (Tips::MicCoaching, "other");
        t.setCategory (Tips::HoverTooltips, false); t.tooltipDelayMs = 300;
        auto x = t.toXml();
        t.fromXml (nullptr);
        t.fromXml (x.get());
        ok &= t.isDismissed ("yeti-side") && ! t.on[Tips::HoverTooltips] && t.tooltipDelayMs == 300 && t.all;
        t.resetDismissed();
        ok &= t.allowed (Tips::MicCoaching, "yeti-side");
        t.fromXml (saved.get());
        out (String ("Tips: master / safety / dismiss / persistence ") + (ok ? "ok" : "FAIL"));
        if (! ok) bad = true;
    }
    {
        // FL placeholder blobs: big ones go to a sidecar once, the session keeps a hash; exports stay self-contained
        const auto savedFolder = FlBlobs::folder;
        FlBlobs::folder = logFile.getParentDirectory().getChildFile ("blob-test");
        FlBlobs::folder.deleteRecursively();
        MemoryBlock big (2900000);
        for (size_t i = 0; i < big.getSize(); ++i) big[i] = (char) ((i * 2654435761u) >> 13);
        String hash;
        XmlElement a ("FlNative");
        FlBlobs::write (a, big, hash);
        const auto sideFile = FlBlobs::folder.getChildFile (hash + ".bin");   // zlib-compressed in the store
        const bool side = a.hasAttribute ("blob") && a.getAllSubText().isEmpty() && sideFile.existsAsFile() && sideFile.getSize() < (int64) big.getSize();
        String h2; const auto back = FlBlobs::read (a, h2);
        const bool same = back == big && h2 == hash;
        const double t0 = Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 50; ++i) { XmlElement e ("FlNative"); FlBlobs::write (e, big, hash); }
        const double perSave = (Time::getMillisecondCounterHiRes() - t0) / 50.0;
        FlBlobs::inlineAll = true;
        XmlElement ex ("FlNative"); String h3; FlBlobs::write (ex, big, h3);
        FlBlobs::inlineAll = false;
        String h4; const bool exportInline = ! ex.hasAttribute ("blob") && FlBlobs::read (ex, h4) == big;
        MemoryBlock small (1000, true); XmlElement s ("FlNative"); String h5; FlBlobs::write (s, small, h5);
        const bool smallInline = ! s.hasAttribute ("blob");
        const bool ok = side && same && perSave < 2.0 && exportInline && smallInline;
        out ("FL blobs: sidecar " + String (side ? "ok" : "FAIL") + ", round trip " + (same ? "ok" : "FAIL") + ", per autosave " + String (perSave, 3)
             + " ms (was a 3.9 MB base64 re-encode), export inline " + (exportInline ? "ok" : "FAIL") + ", small inline " + (smallInline ? "ok" : "FAIL") + (ok ? "  ok" : "  FAIL"));
        if (! ok) bad = true;
        FlBlobs::folder.deleteRecursively();
        FlBlobs::folder = savedFolder;
    }
    if (! runExtrasSelfTest (engine, out)) bad = true;   // pad normalize, clip that, scenes, mic safety
    out ("Control (registry, MIDI, local API):");
    if (! runControlChecks (out)) bad = true;
    {
        // disk footprint: MB per minute for each format and source, Clip That RAM, session size with the FL chain, housekeeping caps
        StringArray res; bool ok = true;
        const auto dir = logFile.getParentDirectory().getChildFile ("storage-test");
        dir.deleteRecursively(); dir.createDirectory();
        const double sr = 48000.0; const int len = (int) (sr * 20.0);
        // a voice-like test signal: band-limited noise in syllables with pauses (a mic take), and a stereo music-like one
        AudioBuffer<float> voice (2, len), music (2, len);
        Random rnd (7); float lp = 0.0f, lp2 = 0.0f;
        for (int i = 0; i < len; ++i)
        {
            const double t = i / sr;
            const float env = (float) (std::fmod (t, 0.6) < 0.35 && std::fmod (t, 5.0) < 3.8 ? 0.25 * std::sin (MathConstants<double>::pi * std::fmod (t, 0.6) / 0.35) : 0.0);
            lp += 0.25f * ((rnd.nextFloat() * 2.0f - 1.0f) - lp);
            const float v = env * (lp + 0.6f * (float) std::sin (MathConstants<double>::twoPi * 140.0 * t));
            voice.setSample (0, i, v); voice.setSample (1, i, v);
            lp2 += 0.1f * ((rnd.nextFloat() * 2.0f - 1.0f) - lp2);
            music.setSample (0, i, 0.3f * (float) std::sin (MathConstants<double>::twoPi * 220.0 * t) + 0.2f * lp2);
            music.setSample (1, i, 0.3f * (float) std::sin (MathConstants<double>::twoPi * 330.0 * t) + 0.2f * lp2);
        }
        auto mbPerMin = [&] (const AudioBuffer<float>& b, int fmt, int& chOut) -> double
        {
            auto f = dir.getChildFile ("t" + String (fmt) + String (b.getNumChannels()) + Playlist::extensionFor (fmt));
            f.deleteFile();
            std::unique_ptr<OutputStream> os (f.createOutputStream());
            chOut = Playlist::channelsWorthWriting (b);
            auto w = Playlist::createWriter (os, sr, chOut, fmt);
            if (w == nullptr) return -1.0;
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            w.reset();
            return (double) f.getSize() / (1024.0 * 1024.0) * (60.0 / 20.0);
        };
        for (int fmt : { (int) Playlist::RecFlac24, (int) Playlist::RecWav24, (int) Playlist::RecOgg })
        {
            int chV = 0, chM = 0;
            const double v = mbPerMin (voice, fmt, chV), m = mbPerMin (music, fmt, chM);
            res.add (Playlist::formatName (fmt) + ": mic " + String (v, 2) + " MB/min (" + String (chV) + " ch), stereo " + String (m, 2) + " MB/min");
            ok &= v > 0.0 && m > 0.0 && chV == 1 && chM == 2;
        }
        res.add ("CLIP THAT RAM (16-bit, you + friends): 30 s " + String (ClipThat::estimateMb (30, sr, true), 1) + " MB, 60 s " + String (ClipThat::estimateMb (60, sr, true), 1)
                 + " MB, 120 s " + String (ClipThat::estimateMb (120, sr, true), 1) + " MB (you only: " + String (ClipThat::estimateMb (60, sr, false), 1) + " MB at 60 s)");
        ok &= ClipThat::estimateMb (60, sr, true) < 30.0;

        // the session with this run's FL chain: blobs in the sidecar vs everything inline
        {
            const auto saved = FlBlobs::folder;
            FlBlobs::folder = dir.getChildFile ("blobs");
            auto side = engine.buildSession();
            const auto sideKb = side->toString().getNumBytesAsUTF8() / 1024;
            FlBlobs::inlineAll = true;
            auto inl = engine.buildSession();
            FlBlobs::inlineAll = false;
            const auto inlKb = inl->toString().getNumBytesAsUTF8() / 1024;
            res.add ("session.xml with the FL chain: " + String ((int) sideKb) + " KB (blobs in the store, zlib), " + String ((int) inlKb) + " KB inline");
            ok &= sideKb <= inlKb;
            FlBlobs::folder = saved;
        }

        // housekeeping caps on a scratch "app data" folder
        {
            const auto app = dir.getChildFile ("appdata");
            app.getChildFile ("crashes").createDirectory();
            for (int i = 0; i < 8; ++i)
            {
                auto d = app.getChildFile ("crashes").getChildFile ("VoxDeck-" + String (i) + ".dmp"); d.replaceWithText ("x");
                d.setLastModificationTime (Time::getCurrentTime() - RelativeTime::hours (i)); d.withFileExtension ("txt").replaceWithText ("x");
            }
            for (int i = 0; i < 13; ++i) { auto b = app.getChildFile ("session.before-" + String (i) + ".xml"); b.replaceWithText ("x"); b.setLastModificationTime (Time::getCurrentTime() - RelativeTime::hours (i)); }
            { MemoryBlock big (6 * 1024 * 1024, true); app.getChildFile ("voxdeck.log").replaceWithData (big.getData(), big.getSize()); }
            Storage::setSessionDir (app);
            Storage::housekeeping();
            const int dumps = app.getChildFile ("crashes").findChildFiles (File::findFiles, false, "*.dmp").size();
            const int befores = app.findChildFiles (File::findFiles, false, "session.before-*.xml").size();
            const bool rotated = app.getChildFile ("voxdeck.log.1").existsAsFile() && ! app.getChildFile ("voxdeck.log").existsAsFile();
            const bool newestKept = app.getChildFile ("crashes").getChildFile ("VoxDeck-0.dmp").existsAsFile();
            res.add ("housekeeping: dumps 8 -> " + String (dumps) + ", session.before 13 -> " + String (befores) + ", 6 MB log rotated " + (rotated ? "yes" : "no"));
            ok &= dumps == 5 && befores == 10 && rotated && newestKept;
            Storage::setSessionDir (engine.sessionFile().getParentDirectory());
        }
        dir.deleteRecursively();
        out ("Storage:");
        for (auto& l : res) out ("  " + l);
        out (String ("Storage: ") + (ok ? "ok" : "FAIL"));
        if (! ok) bad = true;
    }
    out ("ASIO drivers: " + Engine::asioDriverNames().joinIntoString (" | "));
    out ("Formats: " + [&] { String s; for (auto* f : PluginHost::get().formats.getFormats()) s << f->getName() << " "; return s; }());
    engine.micChain.clear();
    engine.soundsChain.clear();
    if (runAppCaptureTest ([&] (const String& s) { out (s); }, logFile) != 0) bad = true;
    out ("SELFTEST DONE");
    return bad ? 2 : 0;
}

// Plays a soundboard pad to an unused virtual device and records it back via desktop loopback.
int runDeviceTest (const String& deviceArg, const File& logFile)
{
    const String deviceName = deviceArg.upToFirstOccurrenceOf ("|", false, false);
    const String micName = deviceArg.fromFirstOccurrenceOf ("|", false, false);
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString (newLine)); };

    Engine engine;
    auto outs = engine.outputNames();
    if (! outs.contains (deviceName)) { out ("device not found: " + deviceName + "  have: " + outs.joinIntoString (" | ")); return 1; }

    engine.devices.micIn = micName;
    engine.devices.b1Out = deviceName;
    engine.devices.a1Out = deviceName;
    engine.devices.apps[0] = { "TEST", deviceName, true };
    engine.devices.apps[1].on = false;
    engine.devices.apps[2].on = false;
    for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) engine.strips[s].route[b] = false;

    auto problems = engine.applyDevices();
    out ("applyDevices: " + (problems.isEmpty() ? String ("ok") : problems.joinIntoString (" / ")));
    out ("status: " + engine.statusText());

    Pad p;
    p.name = "test";
    p.file = File ("C:/Program Files/Image-Line/FL Studio 21/Data/Patches/Packs/Legacy/Drums/Dance/Basic 808 Kick.wav");
    p.loop = true;
    p.mode = Pad::Overlap;
    engine.soundboard.addPad (p);
    const int uid = engine.soundboard.pads.back().uid;

    auto measure = [&] (const String& label, int ms)
    {
        float busA1 = 0, busB1 = 0, busA2 = 0, busB2 = 0, desk = 0, snd = 0;
        const auto end = Time::getMillisecondCounter() + (uint32) ms;
        while (Time::getMillisecondCounter() < end)
        {
            Thread::sleep (50);
            busA1 = jmax (busA1, engine.buses[BusA1].meter.l.exchange (0.0f));
            busB1 = jmax (busB1, engine.buses[BusB1].meter.l.exchange (0.0f));
            desk  = jmax (desk,  engine.strips[StripApp1].meter.l.exchange (0.0f));
            busA2 = jmax (busA2, engine.buses[BusA2].meter.l.exchange (0.0f));
            busB2 = jmax (busB2, engine.buses[BusB2].meter.l.exchange (0.0f));
            snd   = jmax (snd,   engine.strips[StripSounds].meter.l.exchange (0.0f));
        }
        out ("  callbacks=" + String (engine.callbacks.load()) + " playing=" + String (engine.soundboard.numPlaying()) + " err=" + engine.soundboard.lastError + " exists=" + String ((int) engine.soundboard.pads.back().file.existsAsFile()));
        out (label + ":  sounds strip " + String (snd, 3) + "  A1 bus " + String (busA1, 3) + "  B1 bus " + String (busB1, 3)
             + "  APP1 loopback heard " + String (desk, 3) + "  A2 bus " + String (busA2, 3) + "  B2 bus " + String (busB2, 3) + "   [" + engine.statusText() + "]");
    };

    measure ("idle (nothing playing)", 1500);
    engine.soundboard.trigger (uid);
    engine.strips[StripSounds].route[BusA1] = true;
    measure ("kick -> A1 (secondary output bridge)", 3000);
    engine.strips[StripSounds].route[BusA1] = false;
    measure ("kick -> nowhere", 1500);
    engine.strips[StripSounds].route[BusB1] = true;
    measure ("kick -> B1 (main output)", 3000);
    // mix-minus: the captured app goes to A2 only, so B2 (a game's mic) must stay silent
    engine.strips[StripApp1].route[BusA2] = true;
    measure ("mix-minus: APP1 -> A2 only, B2 must stay 0", 2000);
    engine.strips[StripApp1].route[BusA2] = false;
    engine.soundboard.stopAll();
    measure ("stopped", 1500);
    out ("DEVTEST DONE");
    return 0;
}

// Round-trip latency of the output paths, measured with a quiet click and a loopback capture of the same
// device. Uses only the given (silent, virtual) device: the mic is never opened or routed.
int runLatencyTest (const String& arg, const File& logFile, const String& type, int buffer)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString (newLine)); };
    const String dev = arg.upToFirstOccurrenceOf ("|", false, false);
    const String capIn = arg.fromFirstOccurrenceOf ("|", false, false);

    Engine engine;
    if (! engine.outputNames().contains (dev)) { out ("device not found: " + dev); return 1; }
    engine.devices.type = type.isNotEmpty() ? type : String ("Windows Audio");
    engine.devices.bufferSize = buffer;
    engine.devices.micIn = {};
    engine.devices.b1Out = dev; engine.devices.a1Out = dev; engine.devices.a2Out = {}; engine.devices.b2Out = {};
    engine.devices.auxIn = capIn;
    engine.devices.apps[0] = { "LOOP", dev, capIn.isEmpty() };
    engine.devices.apps[1].on = false; engine.devices.apps[2].on = false;
    for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) engine.strips[s].route[b] = false;
    auto problems = engine.applyDevices();
    for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) engine.strips[s].route[b] = false;   // applyDevices may re-route
    const double sr = engine.currentRate();
    out ("driver: " + engine.devices.type + "   requested buffer: " + String (buffer));
    out ("applyDevices: " + (problems.isEmpty() ? String ("ok") : problems.joinIntoString (" / ")));
    out ("status: " + engine.statusText());
    out ("main block " + String (engine.currentBlock()) + " @ " + String ((int) sr) + " Hz  = " + String (engine.currentBlock() * 1000.0 / sr, 2)
         + " ms;  device-reported output latency " + String (engine.mainOutputLatency()) + " samples");

    // a 4 ms, -18 dBFS 1 kHz blip at the very start of a short file
    auto click = logFile.getSiblingFile ("latency-click.wav");
    {
        AudioBuffer<float> b (2, 4800); b.clear();
        for (int i = 0; i < 192; ++i) { const float v = 0.125f * (float) std::sin (i * MathConstants<double>::twoPi * 1000.0 / 48000.0); b.setSample (0, i, v); b.setSample (1, i, v); }
        click.deleteFile();
        WavAudioFormat wav;
        std::unique_ptr<OutputStream> os (click.createOutputStream());
        std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), 48000.0, 2, 24, {}, 0));
        if (w != nullptr) { os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
    }
    Pad p; p.name = "click"; p.file = click; p.mode = Pad::Overlap;
    engine.soundboard.addPad (p);
    const int uid = engine.soundboard.pads.back().uid;
    Thread::sleep (800);

    const int dest = capIn.isNotEmpty() ? (int) StripAux : (int) StripApp1;
    auto measure = [&] (int bus, const String& label)
    {
        for (int b = 0; b < NumBuses; ++b) engine.strips[StripSounds].route[b] = (b == bus);
        Array<double> ms; double fifoT = 0, fifoF = 0; int fifoN = 0;
        for (int k = 0; k < 6; ++k)
        {
            engine.armProbe();
            engine.soundboard.trigger (uid);
            const auto end = Time::getMillisecondCounter() + 1500;
            while (Time::getMillisecondCounter() < end && engine.probeAt[dest].load() < 0)
            {
                Thread::sleep (5);
                if (bus == BusA1 && engine.fifoTarget (BusA1) > 0) { fifoT += engine.fifoTarget (BusA1); fifoF += engine.fifoFill (BusA1); ++fifoN; }
            }
            const auto a = engine.probeAt[StripSounds].load(), d = engine.probeAt[dest].load();
            engine.probeArmed = false;
            if (a >= 0 && d >= a) ms.add ((double) (d - a) * 1000.0 / sr);
            Thread::sleep (250);
        }
        double sum = 0, mn = 1e9, mx = 0; for (auto v : ms) { sum += v; mn = jmin (mn, v); mx = jmax (mx, v); }
        String line = label + ": " + (ms.isEmpty() ? String ("no click detected") : String (sum / ms.size(), 1) + " ms avg (" + String (mn, 1) + " - " + String (mx, 1) + ", " + String (ms.size()) + " runs)");
        if (fifoN > 0) line << "   A1 bridge target " << String (fifoT / fifoN, 0) << " / fill " << String (fifoF / fifoN, 0) << " frames (" << String (fifoT / fifoN * 1000.0 / sr, 1) << " ms)";
        out (line);
    };
    out ("measured = click leaves the mixer -> device -> loopback capture back into VoxDeck"
         + String (capIn.isEmpty() ? "  (includes the capture bridge, target " + String (engine.appFifoTarget (0)) + " frames)" : String()));
    measure (BusB1, "B1 path (main device out)");
    measure (BusA1, "A1 path (bridged output)  ");
    if (capIn.isEmpty()) out ("capture bridge target now " + String (engine.appFifoTarget (0)) + " frames = " + String (engine.appFifoTarget (0) * 1000.0 / sr, 1) + " ms");
    engine.soundboard.stopAll();
    out ("LATENCYTEST DONE");
    return 0;
}

//==============================================================================
// Stress test: a steady tone goes out through the A1 bridge to a virtual device, comes back through a loopback
// capture (APP strip, another bridge), while every core is kept busy at normal priority. Counts the dropouts.
int runStressTest (const String& deviceName, const File& logFile, const StressOptions& opt)
{
    StringArray log;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString (newLine)); };
    // never the user's live paths
    for (auto* banned : { "CABLE", "Steam Streaming Microphone", "VoiceMeeter", "Voicemeeter", "AudioBox" })
        if (deviceName.containsIgnoreCase (banned)) { out ("refusing to test on " + deviceName); return 1; }
    const int seconds = opt.seconds;
    RtThread::enabled = opt.rt;
    if (opt.rt) RtThread::raiseProcessPriority();
    Engine::simulatedClock = opt.asioSim > 0;
    Engine::bridgeDefaultPeriods = opt.oldBridges;
    MainComponent::headless = true;

    auto mb = [] { return String ((int) (processPrivateBytes() / (1024 * 1024))) + " MB"; };
    out ("memory at start: " + mb());
    Engine engine;
    auto outs = engine.outputNames();
    if (! outs.contains (deviceName)) { out ("device not found: " + deviceName); return 1; }

    // the user's real load: their FL mic chain (Denoiser, Pro-G, Pro-DS, Fresh Air, Boogex, gain stages...) and pads
    if (opt.asioSim > 0)
    {
        FlpImport::Project P; String err;
        const auto flp = FlpImport::findDefaultProject();
        if (FlpImport::load (flp, P, err))
        {
            engine.importFlp (P, true, true);
            String names;
            for (int i = 0; i < engine.micChain.size(); ++i) if (auto s = engine.micChain.get (i)) names << s->name << (s->enabled.load() ? "" : " (off)") << ", ";
            out ("mic chain from " + flp.getFileName() + ": " + names.dropLastCharacters (2));
            out ("pads: " + String ((int) engine.soundboard.pads.size()) + "   memory after loading the chain + pads: " + mb());
        }
        else out ("FL project not loaded (" + err + ") - testing without the plugin chain");
    }

    engine.devices.type = "Windows Audio (Low Latency Mode)";
    engine.devices.sampleRate = 48000.0;
    engine.devices.micIn = {};
    engine.devices.a2Out = engine.devices.auxIn = {};
    engine.devices.apps[0] = { "TEST", deviceName, true };
    engine.devices.apps[1].on = engine.devices.apps[2].on = false;
    for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) engine.strips[s].route[b] = false;
    engine.devices.safeMode = opt.safe;
    if (opt.asioSim > 0)
    {
        // like the user's ASIO setup: the interface is the clock, B1 (Discord) and B2 (game) are bridged
        engine.devices.bufferSize = opt.asioSim;
        engine.devices.b1Out = deviceName;
        engine.devices.b2Out = deviceName;
        engine.devices.a1Out = {};
        engine.strips[StripSounds].route[BusB1] = true;   // tone -> B1 bridge -> device -> loopback -> APP1
        engine.strips[StripMic].route[BusB2] = true;      // the processed mic -> B2 bridge
    }
    else
    {
        engine.devices.bufferSize = opt.safe ? 960 : 0;
        engine.devices.b1Out = deviceName;
        engine.devices.a1Out = deviceName;
        engine.devices.b2Out = {};
        engine.strips[StripSounds].route[BusA1] = true;   // tone -> A1 bridge -> device -> loopback -> APP1
    }
    auto problems = engine.applyDevices();
    const auto appliedAt = Time::getMillisecondCounter();
    String lastCounts;
    auto watchCounts = [&]
    {
        String s; for (auto& r : engine.glitchRows()) s << r.key << "=" << r.count << " ";
        if (s != lastCounts) { out ("  [" + String ((int) (Time::getMillisecondCounter() - appliedAt)) + " ms after start] " + s); lastCounts = s; }
    };
    out ("devices: " + (problems.isEmpty() ? String ("ok") : problems.joinIntoString (" / ")) + "   [" + engine.statusText() + "]");

    // a long, steady tone so gaps and clicks are easy to see
    const double sr = 48000.0;
    auto toneFile = File::getSpecialLocation (File::tempDirectory).getChildFile ("voxdeck-stress-tone.wav");
    {
        AudioBuffer<float> t (2, (int) sr * 30);
        for (int i = 0; i < t.getNumSamples(); ++i) { const float v = 0.5f * (float) std::sin (MathConstants<double>::twoPi * 440.0 * i / sr); t.setSample (0, i, v); t.setSample (1, i, v); }
        toneFile.deleteFile();
        WavAudioFormat wav;
        std::unique_ptr<OutputStream> os (toneFile.createOutputStream());
        std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 2, 24, {}, 0));
        if (w != nullptr) { os.release(); w->writeFromAudioSampleBuffer (t, 0, t.getNumSamples()); }
    }
    Pad p; p.name = "tone"; p.file = toneFile; p.loop = true; p.mode = Pad::Overlap; p.bypassFx = true;
    engine.soundboard.addPad (p);
    const int uid = engine.soundboard.pads.back().uid;

    // the simulated ASIO callback, fed with a voice-like mic signal so the plugins do real work
    SimulatedClock clock;
    std::vector<float> micSig ((size_t) sr * 2), inL ((size_t) jmax (1, opt.asioSim)), o0 (inL.size()), o1 (inL.size());
    for (size_t i = 0; i < micSig.size(); ++i)
    {
        float s = 0.0f;
        for (int h = 1; h < 12; ++h) s += (float) std::sin (MathConstants<double>::twoPi * 130.0 * h * (double) i / sr) * 0.12f / (float) h;
        micSig[i] = s * (0.6f + 0.4f * (float) std::sin (MathConstants<double>::twoPi * 3.0 * (double) i / sr));   // syllable-ish envelope
    }
    size_t micPos = 0;
    if (opt.asioSim > 0)
    {
        const int bs = opt.asioSim;
        clock.start ([&, bs]
        {
            for (int i = 0; i < bs; ++i) { inL[(size_t) i] = micSig[micPos]; micPos = (micPos + 1) % micSig.size(); }
            const float* ins[2] = { inL.data(), inL.data() };
            float* outsp[2] = { o0.data(), o1.data() };
            static_cast<AudioIODeviceCallback&> (engine).audioDeviceIOCallbackWithContext (ins, 2, outsp, 2, bs, {});
        }, bs, sr);
    }

    // UI load like the real app: pad grid with visualizers + spectrum, painted at 60 fps on this (the message) thread
    std::unique_ptr<BoardComp> board;
    std::unique_ptr<SpectrumComp> spectrum;
    if (opt.ui)
    {
        board = std::make_unique<BoardComp> (engine);
        board->setSize (900, 620);
        board->setRackView (false);
        board->rebuild();
        spectrum = std::make_unique<SpectrumComp> (engine);
        spectrum->setSize (420, 90);
    }
    int uiFrames = 0;
    auto uiFrame = [&]
    {
        if (! opt.ui) return;
        board->tick();
        spectrum->tick();
        auto a = board->createComponentSnapshot (board->getLocalBounds());
        auto b = spectrum->createComponentSnapshot (spectrum->getLocalBounds());
        ++uiFrames;
    };

    const auto settle = Time::getMillisecondCounter();
    while (Time::getMillisecondCounter() - settle < 1500) { uiFrame(); watchCounts(); Thread::sleep (16); }
    engine.soundboard.trigger (uid);
    // a few pads playing too, so the visualizers have work
    for (int k = 0, n = 0; k < (int) engine.soundboard.pads.size() && n < 4; ++k)
        if (engine.soundboard.pads[(size_t) k].file.existsAsFile() && engine.soundboard.pads[(size_t) k].uid != uid) { engine.soundboard.trigger (engine.soundboard.pads[(size_t) k].uid, 0.05f); ++n; }
    const auto warm = Time::getMillisecondCounter();
    while (Time::getMillisecondCounter() - warm < 7000) { uiFrame(); watchCounts(); Thread::sleep (16); }   // long enough to see start-up settling
    const int glitchBefore = engine.glitchCount();
    const int missedBefore = clock.missed.load(), blocksBefore = clock.blocks.load();
    const double sumBefore = clock.sumMs.load();
    clock.worstMs = 0.0;

    // full CPU load: one busy thread per core at normal priority (like a game's worker threads)
    std::atomic<bool> stop { false };
    std::vector<std::thread> burners;
    const unsigned cores = jmax (1u, std::thread::hardware_concurrency());
    for (unsigned i = 0; i < cores; ++i)
        burners.emplace_back ([&stop, i]
        {
            volatile double x = 1.0 + i;
            while (! stop.load (std::memory_order_relaxed)) for (int k = 0; k < 10000; ++k) x = std::sqrt (x * 1.0000001 + 0.5);
        });
    out ("burning " + String ((int) cores) + " cores at normal priority for " + String (seconds) + " s"
         + (opt.asioSim > 0 ? ", simulated ASIO at " + String (opt.asioSim) + " samples (" + String (opt.asioSim * 1000.0 / sr, 2) + " ms deadline)" : String())
         + (opt.ui ? ", UI painting pads + spectrum" : String()) + (opt.rt ? "" : ", MMCSS/priorities OFF") + (opt.safe ? ", Gaming/safe" : ""));
    const auto t0 = Time::getMillisecondCounter();
    while (Time::getMillisecondCounter() - t0 < (uint32) seconds * 1000u) { uiFrame(); Thread::sleep (16); }
    stop = true;
    for (auto& t : burners) t.join();
    clock.stop();

    const int glitches = engine.glitchCount() - glitchBefore;
    auto take = engine.lab.grab (Lab::Desktop, (double) seconds);
    int gaps = 0, clicks = 0;
    double capturedSec = 0.0;
    if (take != nullptr)
    {
        const auto& b = take->buf;
        const int n = b.getNumSamples();
        capturedSec = n / take->sourceRate;
        const int win = (int) (take->sourceRate * 0.003);
        bool inGap = false;
        for (int i = 0; i + win < n; i += win)
        {
            const bool low = b.getMagnitude (0, i, win) < 0.15f;
            if (low && ! inGap) ++gaps;
            inGap = low;
        }
        const auto* d = b.getReadPointer (0);
        for (int i = 2; i < n; ++i)
            if (std::abs (d[i] - 2.0f * d[i - 1] + d[i - 2]) > 0.05f) { ++clicks; i += (int) (take->sourceRate * 0.005); }
    }
    out ("captured " + String (capturedSec, 1) + " s of the tone back through loopback;  UI frames painted: " + String (uiFrames) + ";  memory now " + mb());
    if (opt.asioSim > 0)
    {
        const int blocks = clock.blocks.load() - blocksBefore;
        out ("ASIO-sim: " + String (blocks) + " blocks, missed deadlines " + String (clock.missed.load() - missedBefore)
             + ", avg " + String ((clock.sumMs.load() - sumBefore) / jmax (1, blocks), 3) + " ms, worst " + String (clock.worstMs.load(), 2) + " ms per block");
    }
    {
        const auto L = engine.latency();
        out ("latency (calculated, interface driver latency not included): mic->B1 " + String (L.micToB1, 1) + " ms (bridge " + String (L.bridgeB1, 1) + " ms), mic->A1 " + String (L.micToA1, 1) + " ms, FX " + String (L.fxChain, 1) + " ms");
    }
    out ("RESULT  dropouts " + String (glitches) + (opt.asioSim > 0 ? "   ASIO-side missed " + String (clock.missed.load() - missedBefore) : String())
         + "   audible gaps " + String (gaps) + "   clicks " + String (clicks));
    out (engine.glitchReport());
    engine.soundboard.stopAll();
    board.reset(); spectrum.reset();
    engine.micChain.clear(); engine.soundsChain.clear();
    Engine::statusOverride = logFile.withFileExtension ("status.json");
    engine.writeStatus (true);
    out ("STRESSTEST DONE");
    return 0;
}

//==============================================================================
// VoxDeck.exe --selftest bridge "<log.txt>"
// 32-bit plugin bridge: load Auto-Tune Evo (x86) through VoxDeckBridge32, process 200 blocks, round-trip its state,
// measure the bridge's own cost per block, import it from the FL project (exact chunk, stays off), kill the helper
// mid-run (host keeps running, audio passes dry), reload it, and run a 64-bit plugin in the x64 sandbox.
#include "Bridge.h"

int runBridgeSelfTest (const File& logFile, bool withEditor, bool withEditorHold)
{
    StringArray log;
    int failures = 0;
    auto out = [&] (const String& s) { log.add (s); logFile.replaceWithText (log.joinIntoString ("\r\n")); };
    auto check = [&] (bool ok, const String& what) { out (String (ok ? "  PASS  " : "  FAIL  ") + what); if (! ok) ++failures; return ok; };
    auto finish = [&]
    {
        out (failures == 0 ? "BRIDGE SELFTEST PASSED" : "BRIDGE SELFTEST FAILED (" + String (failures) + ")");
        return failures == 0 ? 0 : 1;
    };

    const double sr = 48000.0;
    const int bs = 256;
    const double blockUs = bs * 1.0e6 / sr;   // 5333 us
    const String evo = "C:\\Program Files (x86)\\VstPlugins\\Antares x86\\Auto-Tune_Evo_VST.dll";

    out ("Bridge self-test  (" + String (bs) + " samples @ " + String ((int) sr) + " Hz = " + String (blockUs, 0) + " us per block)");
    out ("  helper x86: " + Bridge::helperExe (Bridge::Arch::x86).getFullPathName());
    out ("  helper x64: " + Bridge::helperExe (Bridge::Arch::x64).getFullPathName());
    check (Bridge::hasHelper (Bridge::Arch::x86), "VoxDeckBridge32.exe is next to VoxDeck.exe");
    check (Bridge::peMachine (File (evo)) == 0x14c, "Auto-Tune Evo VST is a 32-bit DLL (PE machine 0x14c)");
    check (Bridge::peMachine (File::getSpecialLocation (File::currentExecutableFile)) == 0x8664, "VoxDeck.exe itself is 64-bit (0x8664)");
    check (Bridge::isX86Plugin (evo) && Bridge::canBridge (evo), "detected as a bridgeable 32-bit plugin");

    // ---- plugin list (the + ADD PLUGIN menu)
    {
        const auto files = PluginHost::get().findPluginFiles();
        int x86 = 0;
        for (auto& f : files) if (Bridge::isX86Plugin (f)) ++x86;
        check (files.contains (evo), "plugin list has Auto-Tune Evo, tagged \"" + Bridge::menuTag (evo).trim() + "\"  (" + String (x86) + " 32-bit plugins of " + String (files.size()) + ")");
    }

    // ---- describe (the helper opens the 32-bit DLL for us)
    auto t0 = Time::getMillisecondCounterHiRes();
    const auto descs = PluginHost::get().describe (evo);
    if (! check (! descs.isEmpty(), "describe through the bridge (" + String (Time::getMillisecondCounterHiRes() - t0, 0) + " ms)")) return finish();
    const auto d = descs[0];
    out ("  " + d.name + "  fmt " + d.pluginFormatName + "  uid " + String (d.uniqueId) + "  by " + d.manufacturerName);

    // ---- load it into a chain exactly like the FX panel does
    FxChain chain;
    chain.prepare (sr, bs);
    String err;
    t0 = Time::getMillisecondCounterHiRes();
    auto slot = chain.makePluginSlot (d, err);
    auto* b = dynamic_cast<BridgedPluginInstance*> (slot->proc.get());
    if (! check (b != nullptr, "loaded through VoxDeckBridge32 (" + String (Time::getMillisecondCounterHiRes() - t0, 0) + " ms)" + (err.isNotEmpty() ? "  " + err : String())))
        return finish();
    chain.add (slot);
    out ("  helper pid " + String (b->getHelperPid()) + ", " + String (b->getParameters().size()) + " parameters, " + String (b->getNumPrograms()) + " programs, latency "
         + String (b->getLatencySamples()) + " samples, slot label \"" + slot->name + Bridge::slotTag (*slot) + "\"");

    // ---- 200 blocks through the chain
    AudioBuffer<float> buf (2, bs), in (2, bs);
    Random rnd (7);
    double phase = 0.0;
    auto fill = [&]
    {
        for (int i = 0; i < bs; ++i)
        {
            const float v = 0.3f * (float) std::sin (phase) + 0.02f * (rnd.nextFloat() * 2.0f - 1.0f);
            phase += 2.0 * MathConstants<double>::pi * 220.0 / sr;
            buf.setSample (0, i, v); buf.setSample (1, i, v);
        }
        in.makeCopyOf (buf, true);
    };
    // Auto-Tune Evo writes 40 bytes of uninitialised memory (heap pointers, stale strings) at the start of its
    // VST2 chunk - FL's saved copy has them too - so "same settings" = byte-identical apart from chunk bytes 0..39.
    auto sameSettings = [] (const MemoryBlock& a, const MemoryBlock& b)
    {
        if (a.getSize() != b.getSize() || a.getSize() < 60) return false;
        const auto* x = (const uint8*) a.getData(); const auto* y = (const uint8*) b.getData();
        const size_t chunk = std::memcmp (x + 8, "FBCh", 4) == 0 ? 160 : 60;
        for (size_t i = 0; i < a.getSize(); ++i)
            if (x[i] != y[i] && ! (i >= chunk && i < chunk + 40)) return false;
        return true;
    };
    auto isDry = [&] { for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) if (buf.getSample (c, i) != in.getSample (c, i)) return false; return true; };
    bool finite = true;
    double maxCallUs = 0.0;
    b->resetStats();
    for (int k = 0; k < 200; ++k)
    {
        fill();
        const auto c0 = Time::getHighResolutionTicks();
        chain.process (buf, bs);
        maxCallUs = jmax (maxCallUs, Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - c0) * 1.0e6);
        for (int c = 0; c < 2; ++c) for (int i = 0; i < bs; ++i) if (! std::isfinite (buf.getSample (c, i))) finite = false;
    }
    const double rt = b->getAverageRoundTripMicros(), pr = b->getAverageProcessMicros(), over = jmax (0.0, rt - pr);
    check (b->getBlocks() >= 195, "processed 200 blocks: " + String (b->getBlocks()) + " came back from the helper, " + String (b->getDropouts()) + " dropouts");
    check (finite, "output is finite");
    out ("  round trip " + String (rt, 1) + " us/block, plugin itself " + String (pr, 1) + " us, slowest chain call " + String (maxCallUs, 0) + " us");
    check (over < 0.1 * blockUs, "BRIDGE OVERHEAD " + String (over, 1) + " us per block = " + String (over * 100.0 / blockUs, 2) + "% of a 256-sample block @ 48 kHz (max "
                                  + String (b->getMaxOverheadMicros(), 0) + " us)");

    // ---- the plugin's own window (helper process), opened and closed while audio runs
    if (withEditor)
    {
        b->resetStats();
        // hold mode: a VoxDeck-like owner window that redraws 60x a second (meters), like the real app
        struct Busy : Component, Timer
        {
            Busy() { setSize (900, 420); startTimerHz (60); }
            void timerCallback() override { ++n; repaint(); }
            void paint (Graphics& g) override
            {
                g.fillAll (Colour (0xff1d2025));
                for (int i = 0; i < 40; ++i)
                {
                    const int hgt = (n * 7 + i * 13) % 300;
                    g.setColour (Colour (0xff35d0c0)); g.fillRect (10 + i * 22, 400 - hgt, 16, hgt);
                }
            }
            int n = 0;
        };
        std::unique_ptr<DocumentWindow> ownerWin;
        if (withEditorHold)
        {
            ownerWin = std::make_unique<DocumentWindow> ("VoxDeck test owner", Colours::black, 0);
            ownerWin->setUsingNativeTitleBar (true);
            ownerWin->setContentOwned (new Busy(), true);
            ownerWin->setTopLeftPosition (40, 60);
            ownerWin->setVisible (true);
            WinFrame::pumpMessages (200);
        }
        b->showEditorWindow (ownerWin.get());
        bool shown = false;
        for (int k = 0; k < 600 && ! shown; ++k) { fill(); chain.process (buf, bs); shown = b->isEditorShowing(); if (withEditorHold) WinFrame::pumpMessages (5); else Thread::sleep (5); }
        check (shown, "the plugin's own window opened in the helper");
        // bridge-ui-hold: keep it up ~45 s (screenshot / click its close key from outside); stops early if it was closed
        const int holdBlocks = withEditorHold ? 8500 : 100;   // hold: ~45 s
        bool closedByUser = false;
        for (int k = 0; k < holdBlocks; ++k)
        {
            fill(); chain.process (buf, bs);
            if (withEditorHold) WinFrame::pumpMessages (5); else Thread::sleep (5);
            if (withEditorHold && k > 50 && ! b->isEditorShowing()) { closedByUser = true; break; }
        }
        if (withEditorHold) out (String ("  window closed with its own close key: ") + (closedByUser ? "yes" : "no"));
        b->hideEditorWindow();
        check (! b->isEditorShowing() && ! b->hasCrashed(), "window closed again, helper still fine");
        check (b->getDropouts() == 0, "no dropouts while the window was open (" + String (b->getBlocks()) + " blocks)");
    }

    // ---- state round trip
    MemoryBlock s1, s2, s3;
    b->getStateInformation (s1);
    check (s1.getSize() > 0, "state: " + String ((int) s1.getSize()) + " bytes" + (s1.getSize() >= 4 && std::memcmp (s1.getData(), "CcnK", 4) == 0 ? " (fxb/fxp)" : ""));
    AudioProcessorParameter* moved = nullptr;
    for (auto* p : b->getParameters())
        if (! p->isBoolean() && p->getName (64).isNotEmpty() && ! p->getName (64).containsIgnoreCase ("automatable")) { moved = p; break; }
    if (moved != nullptr)
    {
        const float old = moved->getValue();
        const float nv = old < 0.5f ? old + 0.37f : old - 0.37f;
        moved->beginChangeGesture(); moved->setValueNotifyingHost (nv); moved->endChangeGesture();
        b->getStateInformation (s2);   // sends the pending parameter first
        check (s2 != s1, "moving \"" + moved->getName (40) + "\" " + String (old, 3) + " -> " + String (nv, 3) + " changes the state");
        b->setStateInformation (s1.getData(), (int) s1.getSize());
        check (std::abs (moved->getValue() - old) < 1.0e-4f, "restoring the state puts \"" + moved->getName (40) + "\" back to " + String (moved->getValue(), 3));
        b->getStateInformation (s3);
        check (s3 == s1, "state identical after the round trip (" + String ((int) s3.getSize()) + " bytes)");
    }

    // ---- session save / restore (session.xml path)
    {
        auto xml = chain.toXml ("MicChain");
        FxChain again;
        again.prepare (sr, bs);
        again.fromXml (*xml);
        auto s = again.get (0);
        auto* b2 = s != nullptr ? dynamic_cast<BridgedPluginInstance*> (s->proc.get()) : nullptr;
        MemoryBlock sb;
        if (b2 != nullptr) b2->getStateInformation (sb);
        logFile.getSiblingFile ("bridge_s1.bin").replaceWithData (s1.getData(), s1.getSize());
        logFile.getSiblingFile ("bridge_sb.bin").replaceWithData (sb.getData(), sb.getSize());
        check (b2 != nullptr && sameSettings (sb, s1), "session save + restore brings the bridged plugin back with the same settings ("
                                                         + String (sb == s1 ? "byte-identical" : "identical apart from the plugin's 40 scratch bytes") + ")");
        again.clear();
    }

    // ---- FL import: the exact FL chunk goes through the bridge, and it stays OFF like in FL
    {
        auto flp = FlpImport::findDefaultProject();
        FlpImport::Project P; String e;
        if (flp.existsAsFile() && FlpImport::load (flp, P, e))
        {
            const FlpImport::Slot* fs = nullptr;
            for (auto& x : P.micChain) if (x.vstPath.containsIgnoreCase ("Auto-Tune_Evo")) fs = &x;
            for (auto& x : P.soundsChain) if (fs == nullptr && x.vstPath.containsIgnoreCase ("Auto-Tune_Evo")) fs = &x;
            if (fs != nullptr)
            {
                Engine engine;
                engine.micChain.prepare (sr, bs);
                StringArray notes;
                auto fl = engine.slotFromFl (*fs, engine.micChain, notes);
                out ("  FL project " + flp.getFileName() + ": " + notes.joinIntoString (" | "));
                auto* fb = fl != nullptr ? dynamic_cast<BridgedPluginInstance*> (fl->proc.get()) : nullptr;
                check (fb != nullptr, "FL import loads Auto-Tune Evo through the bridge (no Auto-Tune Pro substitute)");
                check (fl != nullptr && fl->enabled.load() == fs->enabled, String ("it is ") + (fs->enabled ? "ON" : "OFF") + " like in FL");
                if (fb != nullptr)
                {
                    MemoryBlock st;
                    fb->getStateInformation (st);
                    logFile.getSiblingFile ("bridge_fl_state.bin").replaceWithData (st.getData(), st.getSize());
                    logFile.getSiblingFile ("bridge_fl_blob.bin").replaceWithData (fs->vst2Blob.getData(), fs->vst2Blob.getSize());
                    auto* blob = (const uint8*) fs->vst2Blob.getData();
                    const size_t n = fs->vst2Blob.getSize() >= 21 ? (size_t) ByteOrder::littleEndianInt (blob + 9) : 0;
                    // the fxb image wraps the chunk after a 160-byte bank header
                    bool same = n > 0 && 21 + n <= fs->vst2Blob.getSize() && st.getSize() == 160 + n;
                    int scratch = 0;
                    for (size_t i = 0; same && i < n; ++i)
                        if (((const uint8*) st.getData())[160 + i] != blob[21 + i])
                        {
                            if (i < 40) ++scratch;
                            else same = false;
                        }
                    check (same, "the plugin reports FL's " + String ((int) n) + "-byte chunk back (" + String ((int) n - scratch) + " bytes identical, "
                                 + String (scratch) + " are the plugin's uninitialised scratch bytes)");
                }
            }
            else out ("  (FL project " + flp.getFileName() + " has no Auto-Tune Evo slot - skipped)");
        }
        else out ("  (no FL project found - FL import case skipped)");
    }

    // ---- kill the helper mid-run: VoxDeck keeps going and the slot passes dry
    {
        b->resetStats();
        for (int k = 0; k < 50; ++k) { fill(); chain.process (buf, bs); }
        MemoryBlock beforeKill;
        b->getStateInformation (beforeKill);
        const int pid = b->getHelperPid();
        const bool killed = b->killHelperForTest();
        // keep feeding blocks in real time (one per 5 ms) until the crash is noticed, then 100 more
        int dryBlocks = 0, wetAfterCrash = 0, k = 0, detectedAt = -1, postBlocks = 0;
        double worstUs = 0.0;
        const auto killT = Time::getMillisecondCounterHiRes();
        double detectMs = -1.0;
        for (; k < 2000 && postBlocks < 100; ++k)
        {
            fill();
            const auto c0 = Time::getHighResolutionTicks();
            chain.process (buf, bs);
            worstUs = jmax (worstUs, Time::highResolutionTicksToSeconds (Time::getHighResolutionTicks() - c0) * 1.0e6);
            if (k > 0) { if (isDry()) ++dryBlocks; else ++wetAfterCrash; }   // block 0 may still have been processed
            if (b->hasCrashed() && detectedAt < 0) { detectedAt = k; detectMs = Time::getMillisecondCounterHiRes() - killT; }
            if (detectedAt >= 0) ++postBlocks;
            Thread::sleep (5);
        }
        out ("  TerminateProcess " + String (killed ? "ok" : "FAILED") + "; now " + b->getHelperStatus());
        check (b->hasCrashed() && detectMs >= 0 && detectMs < 5000, "killed helper pid " + String (pid) + ": crash noticed after " + String (detectMs, 0) + " ms (block " + String (detectedAt) + ")");
        check (wetAfterCrash == 0 && dryBlocks >= 99, "all " + String (dryBlocks) + " blocks after the kill passed dry (" + String (wetAfterCrash) + " not), VoxDeck kept running");
        check (worstUs < blockUs, "slowest block around the crash " + String (worstUs, 0) + " us (never blocks past the deadline)");
        check (Bridge::slotTag (*slot).contains ("crashed"), "slot label: \"" + slot->name + Bridge::slotTag (*slot) + "\"");
        out ("  bridge dropouts counted: " + String (b->getDropouts()) + " (whole app " + String (Bridge::totalDropouts().load()) + ")");
        MemoryBlock kept;
        b->getStateInformation (kept);
        check (kept == beforeKill, "while crashed, saving still returns its last settings (" + String ((int) kept.getSize()) + " bytes)");

        t0 = Time::getMillisecondCounterHiRes();
        String rerr;
        const bool ok = b->reload (rerr);
        check (ok && ! b->hasCrashed(), "click to reload: new helper pid " + String (b->getHelperPid()) + " in " + String (Time::getMillisecondCounterHiRes() - t0, 0) + " ms" + (rerr.isNotEmpty() ? "  " + rerr : String()));
        b->resetStats();
        for (int j = 0; j < 50; ++j) { fill(); chain.process (buf, bs); }
        MemoryBlock after;
        b->getStateInformation (after);
        check (b->getBlocks() >= 48 && sameSettings (after, beforeKill), "after reload it processes again (" + String (b->getBlocks()) + "/50 blocks) with the same settings");
    }

    // ---- teardown: helper processes end with the slot
    {
        const int pid = b->getHelperPid();
        chain.clear();
        slot.reset();   // last reference: the bridged instance shuts its helper down
        b = nullptr;
        bool stillThere = false;
        ChildProcess tl;
        if (tl.start ("tasklist /FI \"PID eq " + String (pid) + "\" /NH")) stillThere = tl.readAllProcessOutput().contains (String (pid));
        check (! stillThere, "removing the slot ends its helper process (pid " + String (pid) + ")");
    }

    // ---- 64-bit sandbox (same helper, x64 build)
    if (Bridge::hasHelper (Bridge::Arch::x64))
    {
        File pick;
        for (auto name : { "RoughRider3.vst3", "Bertom_Denoiser.vst3", "Chips2.vst3" })
            if (File ("C:\\Program Files\\Common Files\\VST3").getChildFile (name).exists()) { pick = File ("C:\\Program Files\\Common Files\\VST3").getChildFile (name); break; }
        if (pick.exists())
        {
            auto ds = PluginHost::get().describe (pick.getFullPathName());
            if (check (! ds.isEmpty(), "describe 64-bit " + pick.getFileName()))
            {
                FxChain sb;
                sb.prepare (sr, bs);
                String e2;
                auto s = sb.makePluginSlot (ds[0], e2, true);
                auto* bb = dynamic_cast<BridgedPluginInstance*> (s->proc.get());
                if (check (bb != nullptr && s->sandbox, "\"" + ds[0].name + "\" runs in the x64 sandbox" + (e2.isNotEmpty() ? "  " + e2 : String())))
                {
                    sb.add (s);
                    for (int k = 0; k < 100; ++k) { fill(); sb.process (buf, bs); }
                    const double o2 = jmax (0.0, bb->getAverageRoundTripMicros() - bb->getAverageProcessMicros());
                    check (bb->getBlocks() >= 98, "sandbox processed " + String (bb->getBlocks()) + "/100 blocks, overhead " + String (o2, 1) + " us/block ("
                                                  + String (o2 * 100.0 / blockUs, 2) + "%)");
                    // switching it back in-process keeps the state
                    MemoryBlock before; s->proc->getStateInformation (before);
                    String e3;
                    check (sb.setSandboxed (s, false, e3) && dynamic_cast<BridgedPluginInstance*> (s->proc.get()) == nullptr && ! s->sandbox,
                           "sandbox off: back in VoxDeck's own process" + (e3.isNotEmpty() ? "  " + e3 : String()));
                }
                sb.clear();
            }
        }
        else out ("  (no small 64-bit VST3 found for the sandbox case - skipped)");
    }
    else out ("  (VoxDeckBridge64.exe not found - sandbox case skipped)");

    return finish();
}
