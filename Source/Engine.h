#pragma once
#include <JuceHeader.h>
#include "DeviceIO.h"
#include "FxChain.h"
#include "Soundboard.h"
#include "Hotkeys.h"
#include "FlpImport.h"
#include "Lab.h"
#include "Playlist.h"
#include "SoundFx.h"
#include "Metronome.h"
#include "AppCapture.h"
#include "AppMixer.h"
#include "ClipThat.h"
#include "Scenes.h"
#include "MicSafety.h"
#include "Actions.h"
#include "MidiControl.h"
#include "RemoteApi.h"
#include "QuickFx.h"
#include <atomic>

// APP strips capture what an app plays into its own (otherwise unused) playback device, Voicemeeter-style.
// That gives mix-minus: e.g. the game goes to B1 (Discord) but not to B2 (the mic the game itself uses).
enum StripId { StripMic = 0, StripSounds, StripApp1, StripApp2, StripApp3, StripAux, NumStrips };
enum BusId   { BusA1 = 0, BusA2, BusB1, BusB2, NumBuses };
static constexpr int NumApps = 3;
inline bool isAppStrip (int s) { return s >= StripApp1 && s < StripApp1 + NumApps; }

struct Meter
{
    std::atomic<float> l { 0.0f }, r { 0.0f };
    void feed (const juce::AudioBuffer<float>& b, int n)
    {
        upd (l, b.getMagnitude (0, 0, n));
        upd (r, b.getMagnitude (1, 0, n));
    }
    static void upd (std::atomic<float>& a, float v)
    {
        float cur = a.load();
        while (v > cur && ! a.compare_exchange_weak (cur, v)) {}
    }
};

struct StripState
{
    juce::String label;
    std::atomic<float> gainDb { 0.0f };
    std::atomic<bool> mute { false };
    std::atomic<bool> route[NumBuses] {};
    Meter meter;
    float smoothGain = 1.0f;
};

struct BusState
{
    juce::String label;
    std::atomic<float> gainDb { 0.0f };
    std::atomic<bool> mute { false };
    Meter meter;
    float smoothGain = 1.0f;
};

struct AppSource
{
    juce::String label;      // user-editable, e.g. GAME, CHROME, MUSIC
    juce::String device;     // playback device to loopback-capture; empty = Windows default output
    bool on = false;
    int sourceType = AppCap::SourceDevice;   // Device loopback / Apps / Everything else (AppCapture.h)
    std::vector<AppCap::Target> targets;     // the programs, in Apps mode
};

struct DeviceSettings
{
    juce::String type = "Windows Audio (Low Latency Mode)";
    juce::String micIn, b1Out, a1Out, a2Out, b2Out, auxIn;
    juce::String asioDriver;   // used when type == "ASIO": mic in + A1 out on this driver
    AppSource apps[NumApps];
    int micChannels = 0;   // 0 = first channel mono, 1 = second channel mono, 2 = first+second stereo, 3 = first+second summed mono
    int micInA = 0, micInB = 1;            // which inputs of the main device: any channel or pair (Apollo: Mic/Line 1-8, virtual, ADAT...)
    juce::String micInAName, micInBName;   // their driver names: kept by name, the index is the fallback
    int outPair = 0;                       // ASIO: first output of the A1 pair (0 = outputs 1-2; monitor vs HP outs, 3-4...)
    juce::String outPairName;
    double sampleRate = 48000.0;
    int bufferSize = 0;    // 0 = device default
    bool safeMode = false; // BUFFER > Gaming / safe: bigger buffer + deeper bridges (more delay, no pops)
};

// ONE-SIDED MIC detector (Engine::micOneSided()). While the mic strip is in stereo (micChannels 2) the audio thread sums
// each side's raw input energy over ~1 s windows (plain members, audio thread only) and publishes every finished window
// through the atomics; Engine::judgeMicSides() (message thread, 1 Hz) judges them. A window may be read half-published
// (L of one window, R of the next): harmless for a verdict that needs several windows in a row.
struct MicSideMeter
{
    // audio thread
    void feed (const float* l, const float* r, int n, double sr) noexcept
    {
        double el = 0.0, er = 0.0;
        for (int i = 0; i < n; ++i) { el += (double) l[i] * (double) l[i]; er += (double) r[i] * (double) r[i]; }
        accL += el; accR += er; accN += n;
        if (accN >= (int) juce::jmax (8000.0, sr))
        {
            winL.store (accL); winR.store (accR); winN.store (accN); winSeq.fetch_add (1);
            accL = accR = 0.0; accN = 0;
        }
    }
    void idle() noexcept { accL = accR = 0.0; accN = 0; }   // not in stereo: nothing to judge, start afresh later
    double accL = 0.0, accR = 0.0; int accN = 0;
    std::atomic<double> winL { 0.0 }, winR { 0.0 };          // the last finished window: energy (sum of squares) per side
    std::atomic<int> winN { 0 }, winSeq { 0 };               // its length in samples; +1 per finished window
    // message thread (judgeMicSides)
    int lastSeq = 0, streakSide = -1, streak = 0, lastPair = -1;
};

class Engine : public juce::AudioIODeviceCallback, private juce::Timer
{
public:
    Engine();
    ~Engine() override;

    // devices
    DeviceSettings devices;
    juce::StringArray applyDevices();                 // returns problems (empty = ok)
    juce::StringArray inputNames();
    juce::StringArray outputNames();
    static juce::StringArray typeNames();
    static juce::StringArray asioDriverNames();
    bool isAsio() const { return devices.type == "ASIO"; }
    std::atomic<bool> asioActive { false };   // main device is an ASIO driver (mic in + A1 out)

    // ---- any interface (simple API: the setup wizard uses these too)
    juce::StringArray inputChannelNames();    // the main device's inputs: driver names, or "Input N"
    juce::StringArray outputChannelNames();
    std::atomic<bool> bufferLocked { false }, rateLocked { false };   // the driver decides (its own control panel / UA Console...)
    bool hasDriverPanel();
    void showDriverPanel();                   // the driver's control panel; re-applies whatever it changed
    std::atomic<bool> deviceLost { false };   // the main device went away: running silent, reconnecting by itself
    juce::String lostDeviceName;
    std::atomic<int> deviceRestarts { 0 }, deviceReconnects { 0 };   // the driver restarted us / the device came back
    juce::String restartInfo;                 // e.g. "96 kHz / 64": what the driver changed to
    std::atomic<int> inPosA { 0 }, inPosB { 1 };   // where micInA / micInB sit in the callback's (compacted) input array

    // ---- ONE-SIDED MIC: a single mic on a 2-input interface (AudioBox Go: input 2 is the instrument jack) set to
    // stereo comes out on the LEFT only - Discord hears you in one ear. Detected only while micChannels == 2.
    // micOneSided(): -1 none / unknown (not stereo, not enough talking yet, or both sides carry signal),
    //                 0 only the left (input A, micInA) has signal, 1 only the right (input B, micInB) has signal.
    // Needs about 3 s of talking (silent seconds are skipped); judged once a second by timerCallback(). Any thread.
    int micOneSided() const { return micSide.load(); }
    // The fix, message thread: side 0 -> micChannels 0 (mono from input A), side 1 -> micChannels 1 (mono from input B).
    // Takes effect on the next audio block (the callback reads micChannels live) and marks the session dirty.
    // applyDevices() afterwards is optional when coming from stereo (the case micOneSided() reports): both inputs are
    // already open, so the sound is right without it; it only closes the now unused second input (side 0) at the cost of
    // a short device restart. Coming from mono input A (micChannels 0), side 1 DOES need applyDevices() (input B is closed).
    void setMicMono (int side);
    // One window's verdict, pure (tests): energies are sums of squares of `samples` raw samples per side.
    // 0 / 1 = only that side has signal (loudest side >= -55 dBFS RMS, the other under -70 dBFS or 30 dB+ quieter),
    // -1 = both sides carry signal (a real stereo source), -2 = too quiet to tell (nobody talking).
    static int oneSidedFrom (double energyL, double energyR, int samples);
    static constexpr int micSideWindows = 3;      // one-sided windows in a row (each ~1 s of talking) before micOneSided() says so
    void judgeMicSides();                         // message thread: timerCallback() calls it; public for --selftest mic-mono
    static int compactPos (const juce::BigInteger& active, int channel);   // index among the enabled channels
    static int resolveChannel (int index, const juce::String& name, const juce::StringArray& names);   // by name, else the index (clamped)
    static bool latencyLooksOdd (int inSamples, int outSamples, double sampleRate);
    static bool lockedFrom (const juce::Array<int>& available, int requested, int actual);

    // what the status bar shows
    struct Latency { double micToB1 = 0, micToA1 = 0, fxChain = 0, block = 0, driver = 0, bridgeB1 = 0, worstPluginMs = 0; juce::String worstPlugin; bool estimated = false; };
    Latency latency();
    juce::String statusText() const;
    double currentRate() const { return rate.load(); }
    int currentBlock() const { return block.load(); }
    float cpu() const;
    juce::String defaultOutputName();                 // what Windows currently uses as default playback
    juce::String appDeviceName (int app);             // the device an APP strip actually captures
    juce::String appStatus (int app) const;
    juce::StringArray echoWarnings();                 // APP strips that capture the A1 device while routed to A1

    // ROUTING CHECK (EngineApps.cpp): routing mistakes in plain words, each with a one-click fix where VoxDeck can
    // make one (HARDWARE OUT shows them; About > System copies them for support). Pure on `RoutingFacts`, so tests
    // can feed made-up device lists.
    struct RoutingProblem
    {
        enum Fix { FixNone = 0, FixPickA1, FixPickB1, FixInstallCable, FixStripB1Off, FixAppSource, FixMicB1On, FixSoundSettings, FixStripA1On, FixMicMono };
        juce::String key;              // "a1", "b1", "mic-b1", "discord-b1", "discord-out", "default-cable", "echo"
        bool serious = true;           // red: you / Discord hear nothing, or friends hear themselves
        juce::String text, detail;     // the one-liner; what's wrong and what to do, in plain words
        int fix = FixNone;
        int strip = -1;                // StripId the fix changes (FixStripB1Off / FixAppSource)
        juce::String device, exe;      // FixPickA1 / FixPickB1: the device to pick; FixAppSource: the exe ("" = Everything else)
        juce::String fixLabel;         // the menu item; "" = nothing VoxDeck can change (the detail says what to do)
        int micSide = -1;              // FixMicMono: the input that has the voice (0 = first, 1 = second)
    };
    struct RoutingFacts
    {
        juce::StringArray outs;        // playback devices
        juce::String defaultOut;       // Windows default playback device
        std::vector<std::pair<juce::String, juce::StringArray>> appDevices;   // exe -> playback devices it is playing on right now (running streams)
        std::vector<std::pair<juce::String, juce::StringArray>> appIdleDevices;   // exe -> devices it only has idle sessions on (old; reports only)
        juce::StringArray voicemeeter;   // Voicemeeter programs running alongside VoxDeck (voicemeeter8.exe...)
        bool appsKnown = false;        // appDevices was read (the "Discord plays into CABLE" check needs it)
        bool perAppCapture = true;     // AppCap::isSupported()
    };
    RoutingFacts routingFacts (bool scanApps);        // one WASAPI scan; apps from the APPS mixer if it runs, else listSessions() if scanApps
    std::vector<RoutingProblem> routingProblems (const RoutingFacts&);
    // Applies p's fix. False: it needs the user (a picker, a web page, Discord's own settings). needsApply: call
    // applyDevices() (and refresh the UI) afterwards.
    bool applyRoutingFix (const RoutingProblem& p, bool& needsApply);
    static juce::String routingReport (const std::vector<RoutingProblem>&);   // plain text, for bug reports

    // FIX MY SETUP (EngineFix.cpp; Menu > Fix my setup automatically..., --fix-setup, the "VoxDeck Fixer" exe): with
    // per-app capture the APP strips become DESKTOP = everything else / DISCORD = Discord.exe / SPOTIFY = Spotify.exe
    // wherever they loopback a Voicemeeter / virtual device, the Windows default output, A1's device or a missing one;
    // then every one-click routing fix; a stereo mic becomes mono. Plugins and sounds aren't touched. Pure on `f`
    // (tests feed made-up facts). `changed`: what it did; `youDo`: what only you can do (Voicemeeter, Windows, Discord).
    struct FixReport
    {
        juce::StringArray changed, youDo;
        bool needsApply = false;       // call applyDevices() (and refresh the UI) afterwards
        bool soundSettings = false;    // one of youDo is Windows Sound settings (the UI offers a button)
    };
    FixReport autoFixSetup (const RoutingFacts& f);

    // APP strip sources (EngineApps.cpp): device loopback or per-process capture
    AppCap::Source appSource[NumApps];
    void setAppSourceType (int app, int type);        // A1 goes off when leaving device loopback; then applyDevices()
    // APP strips still on their default Voicemeeter device that isn't in `outs`: with per-app capture they become
    // DESKTOP = Everything else, DISCORD = Discord.exe, SPOTIFY = Spotify.exe; without it a silent fallback device or off.
    // Returns how many strips changed. applyDevices() calls it; public for --selftest app-defaults.
    int fixMissingAppDefaults (const juce::StringArray& outs, bool perAppCapture);
    void updateAppSources();                          // new targets / exclusions to the running app sources, live
    AppCap::Config appConfig (int app);
    juce::String appSourceLine (int app, juce::String* tooltip = nullptr);   // the strip's device line
    AppCap::Mixer appMixer;                           // APP VOLUME MIXER: Windows session volumes (AppMixer.cpp); pins saved in the session

    StripState strips[NumStrips];
    BusState buses[NumBuses];
    FxChain micChain, soundsChain;
    Soundboard soundboard;
    Lab lab;                       // Play Area sampler; plays through the SOUNDS strip (or A1 only when previewing)
    Playlist::Arrangement arrangement;            // the FL-style playlist (message thread)
    Playlist::Player playlist { soundboard.formats };   // plays it through the SOUNDS strip
    Playlist::Recorder recorder;                  // REC: mic (with FX) to a WAV while the transport runs
    std::unique_ptr<juce::XmlElement> uiState;    // window layout, saved with the session

    // fun / analysis
    std::atomic<bool> metronome { false };        // click on every beat while the playlist plays (A1 only)
    Metronome metro;                              // the click itself (sound, volume, accent; sample-accurate)
    std::atomic<bool> metroOnlyRec { false }, metroCountIn { false };
    std::atomic<int> countInBeats { 0 };          // >0: play that many free-running clicks, then set countInDone
    std::atomic<double> countInSpb { 24000.0 };
    std::atomic<bool> countInDone { false };
    std::atomic<float> lufsShort { -70.0f };      // short-term loudness (3 s, K-weighted) of B1 = what Discord hears
    std::atomic<float> lufsMomentary { -70.0f };  // 400 ms
    static constexpr int analysisSize = 8192;
    float analysisRing[analysisSize] {};          // mono B1 for the spectrum view (benign races are fine here)
    std::atomic<int> analysisWrite { 0 };
    void copyAnalysis (float* dest, int n) const; // newest n samples
    bool showIntro = true, reduceAnimations = false, minimiseToTray = false, introTick = false, funSounds = true, updateCheck = true;   // UI prefs, saved in the session's UI element
    Hotkeys hotkeys;
    Hotkey micMuteKey, stopAllKey;
    Hotkey pttKey, ptmKey, panicKey;        // push-to-talk / push-to-mute (held, global) and panic
    std::atomic<bool> micGated { false };   // PTT let go or PTM held: the mic is silent (separate from MUTE)
    bool pttDown = false, ptmDown = false;  // message thread
    bool pttRemote = false, ptmRemote = false;   // push-to-talk / -mute driven by MIDI or the remote API instead of a keyboard hotkey
    void updateMicGate() { micGated = ((pttKey.isSet() || pttRemote) && ! pttDown) || ((ptmKey.isSet() || ptmRemote) && ptmDown); }
    std::function<void()> onPanic;          // the UI runs the full panic (it owns the transport)
    void panic();                           // stop every sound and preview, mute the mic

    // AUTO-DUCK: while you talk (mic over the threshold), the chosen strips drop by depth dB
    struct Duck
    {
        std::atomic<bool> on { false };
        std::atomic<float> depthDb { -12.0f }, thresholdDb { -40.0f }, attackMs { 20.0f }, releaseMs { 500.0f };
        std::atomic<bool> target[NumStrips] { false, false, true, true, true, false };   // MIC, SOUNDS, APP 1-3, AUX
        std::atomic<float> nowDb { 0.0f };   // current reduction, for the UI
        float gainDb = 0.0f; int holdLeft = 0;   // audio thread
    } duck;
    // CLIP THAT / SCENES / MIC SAFETY (see ClipThat.h, Scenes.h, MicSafety.h)
    ClipThat clip;                          // replay buffer: B1 + the Discord strip; hotkey = clip.key (default Ctrl+Shift+C)
    SceneManager scenes { *this };          // named mixer snapshots, recalled with a crossfade
    MicSafety safety;                       // talking-while-muted, level coach, AUTO-LEVEL on the mic's B1 send
    std::function<void()> onClipRequest;    // the UI runs the clip (toast, Recordings refresh); without one the hotkey saves silently
    void clipNow();                         // save the last N seconds now (hotkey / CLIP key)
    void stealHotkey (const Hotkey&);       // a key was just assigned somewhere: take it away from every other binding
    // external control (see Actions.h, MidiControl.h, RemoteApi.h). Other modules add actions with actions.add / actions.addProvider.
    Actions::Registry actions { *this };
    MidiControl midi { *this };
    RemoteApi remote { *this };
    // session extension points: whatever a module wants saved goes in an element of its own, written at the end of
    // buildSession() and read back (before the hotkeys are rebuilt) by loadFrom()
    std::vector<std::function<void (juce::XmlElement&)>> sessionWriters;
    // UI panels in call-outs can outlive the engine when VoxDeck quits with one open: they check this first
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    std::vector<std::function<void (const juce::XmlElement&)>> sessionReaders;
    bool recoveredFromBackup = false;       // load(): session.xml was unreadable, the backup was used
    std::unique_ptr<juce::XmlElement> buildSession();   // everything save() writes (also: export)
    bool loadFrom (const juce::XmlElement&);            // load() / import
    std::atomic<bool> micFxBypass { false };
    // What you hear on A1 from your mic: 0 full FX chain, 1 zero-latency FX (skips slots with lookahead), 2 dry.
    // B1 / B2 always get the full chain.
    std::atomic<int> monitorMode { 0 };   // headphones (A1): 0 the full processed chain (default), 1 zero-latency, 2 dry
    bool monitorChosen = false;
    std::atomic<float> micHearDb { 0.0f };   // your voice in your headphones only (the mic's A1 send), -24..+24 dB; Discord unaffected
    float micHearPrev = 1.0f;                // audio thread: last block's linear value (ramped)
    // QUICK FX (QuickFx.h): echo / reverb / pitch / pan / behind on the MIC strip, after the FX chain and before the fader.
    // Saved in <Mixer>, part of scenes, never touched by mic presets.
    QuickFx::Settings quick;
    QuickFx::Processor quickMic { quick }, quickMon { quick };   // the strip itself; the zero-latency monitor (monitorMode 1)
    // Measure real latency: 1 = emit a click on A1 next block, 2 = listening for it on the raw input
    std::atomic<int> rtPhase { 0 };
    std::atomic<juce::int64> rtResult { -1 };   // samples from click out to click in (-2 = not heard)
    juce::int64 rtEmitAt = 0;
    std::atomic<bool> soundsFxBypass { false };
    std::atomic<int> recordSource { 0 };   // toolbar REC: 0 mic (with FX), 1 sounds, 2 mic + sounds, 3 everything on B1, 4 Play Area   // SOUNDS insert off (everything on the strip goes through it otherwise)
    MicPrep micPrep;                    // Sound settings: mic input conditioning (all off by default)
    BusSound busSound[NumBuses];        // Sound settings: tone / mono / crossfeed / limiter per bus
    EarMix ears;                        // Accessibility: hear everything (A1 / A2 only) in one ear / mono / balance; off by default

    void rebuildHotkeys();
    float updateDuck (const juce::AudioBuffer<float>& mic, int n);   // audio thread: returns the duck gain for this block
    void refreshDeviceInfo (juce::AudioIODevice*);   // channel positions, names, locked flags after a (re)start
    void checkDevice();                               // 1 Hz watchdog: device lost / back
    std::atomic<bool> applying { false };
    int lostChecks = 0, retryIn = 2, retryWait = 2;
    juce::uint32 lastBlobGcMs = 0;   // reconnect attempts back off (2, 4, 8 ... 30 s) when the device is there but won't open

    // FL import
    juce::StringArray importFlp (const FlpImport::Project&, bool chains, bool sounds);
    std::shared_ptr<FxSlot> slotFromFl (const FlpImport::Slot&, FxChain& chain, juce::StringArray& notes, FlpImport::Outcome* outcome = nullptr);

    // persistence
    juce::File sessionFile() const;
    void save (bool synchronous = false);   // builds the session; writes it on a background thread unless synchronous
    void saveAll();                         // quit: refresh every plugin's state and write now
    bool load();
    void markDirty() { dirty = true; dirtyAtMs = juce::Time::getMillisecondCounter(); }
    std::function<void()> onHotkeyAction; // UI refresh

    juce::AudioDeviceManager deviceManager;

    // test hooks: alternate session file, and never open output devices
    static inline juce::File sessionOverride;
    static inline bool safeOutputs = false;
    static inline bool noInputs = false;   // snapshots: open no capture device at all (mic, aux, app loopbacks) - the settings stay as they are
    static inline bool simulatedClock = false;
    static inline bool bridgeDefaultPeriods = false;   // --stresstest --old-bridges: the previous bridge setup, for before/after   // --stresstest: no main device; the test drives the callback like ASIO would
    // main callback health (the ASIO side of pops): blocks that ran over their time budget, or arrived late
    std::atomic<int> cbOverruns { 0 }, cbLate { 0 };
    CallbackClock cbClock;   // missed-block detection that ignores harmless bursty spacing; also the spacing stats
    juce::String glitchSummary();   // one line per source, for the HARDWARE OUT panel
    std::atomic<juce::int64> callbacks { 0 };

    // latency probes (--latencytest): sample-clock time a click first appears on a strip
    std::atomic<juce::int64> sampleClock { 0 };
    // device start: every bus stays silent for a moment (plugins settle), then fades in - no pop on A1, B1 or B2
    int startHold = 0, startFade = 0, startFadeLen = 1;
    // ...and before the device closes (quitting, switching devices): fade every bus out, then hold silence
    std::atomic<int> stopFade { 0 };
    std::atomic<bool> outMuted { false };
    int stopFadeLen = 1;
    void fadeOutOutputs();   // message thread: ~120 ms fade, waits for it (no-op when no device runs)
    std::atomic<bool> probeArmed { false };
    std::atomic<juce::int64> probeAt[NumStrips];
    float probeThreshold = 0.03f;
    void armProbe() { for (auto& p : probeAt) p = -1; probeArmed = true; }
    int fifoTarget (int bus) const;     // current A1/A2/B2 bridge target depth (frames), -1 if unused
    int fifoFill (int bus) const;
    int appFifoTarget (int app) { return appCapture[app].getFifo().getTarget(); }
    // dropouts so far: the main device's xruns plus every bridge's underruns (toolbar XRUN readout, stress test)
    int glitchCount();
    juce::String glitchReport();
    struct GlitchRow { juce::String key, name, device; int count = 0; bool bridge = false, driverNA = false; };
    std::vector<GlitchRow> glitchRows();       // per source, counted since start or the last reset
    void resetGlitches();
    juce::String glitchTooltip();             // rich tooltip markup (see RichTip in MainComponent.cpp)
    void writeStatus (bool force = false);     // %APPDATA%\VoxDeck\status.json for headless checks
    static inline juce::File statusOverride;   // tests: write the status here instead (and allowed in test modes)
    juce::StringArray lastDeviceProblems;
    int mainOutputLatency() const;      // device-reported, samples
    int mainInputLatency() const;

private:
    friend int runSelfTest (const juce::String&, const juce::File&);   // drives the mixer offline
    friend bool runExtrasSelfTest (Engine&, const std::function<void (const juce::String&)>&);   // ExtrasTest.cpp
    friend int runMonitorDefaultTest (const juce::File&, const juce::File&);   // SelfTest.cpp: YOU IN HEADPHONES level
    friend int runQuickFxTest (const juce::File&);                              // QuickFxTest.cpp: QUICK FX through the mixer
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void timerCallback() override;
    void prepareAll (double sr, int bs);
    void startAppStrip (int app);                     // EngineApps.cpp
    void stopAppStrips();
    bool pullAppStrip (int app, juce::AudioBuffer<float>& d, int n, double sr);
    void saveAppSource (int app, juce::XmlElement&) const;
    void loadAppSource (int app, const juce::XmlElement&);
    void saveAppVolumes (juce::XmlElement& root) const;   // the pinned app volumes
    void loadAppVolumes (const juce::XmlElement& root);

    SecondaryOutput outA1, outA2, outB1, outB2;   // outB1 is only used in ASIO mode
    SecondaryInput auxIn;
    LoopbackCapture appCapture[NumApps];

    float routeSmooth[NumStrips][NumBuses] {};   // audio thread: bus sends ramp over one block, so recalling a scene / clicking a route never clicks
    float autoGainPrev = 1.0f;                  // audio thread: AUTO-LEVEL gain at the end of the previous block
    juce::AudioBuffer<float> stripBuf[NumStrips], busBuf[NumBuses], fxBus, labBuf, appMix, previewBuf, recMic, recSounds, recMix, micMon;
    float monSmoothGain = 1.0f;
    juce::String lastB2Out;
    // metronome click state
    int arrangementBeatsPerBar = 4;
    juce::int64 lastCbTicks = 0;
    std::map<juce::String, int> glitchBase;   // message thread: counts at the last reset
    juce::String lastStatusBody; juce::uint32 lastStatusWriteMs = 0; int statusTick = 0;
    double lastSpb = 24000.0, countInPos = 0.0; int countInDoneBeats = 0; bool countInRunning = false;
    void renderMetronome (double beatsBefore, double beatsAfter, int n);
    // LUFS (BS.1770 K-weighting) state
    juce::IIRFilter kShelf[2], kHigh[2];
    double lufsBlockSum = 0.0; int lufsBlockFill = 0, lufsBlockLen = 4800;
    double lufsBlocks[30] {}; int lufsBlockIdx = 0;
    void measureLoudness (const juce::AudioBuffer<float>& b, int n);
    bool b2GainSaved = false;
    MicSideMeter micSides;                  // ONE-SIDED MIC: raw per-side energy (audio thread) + the streak (judgeMicSides)
    std::atomic<int> micSide { -1 };        // micOneSided()
    std::atomic<double> rate { 48000.0 };
    std::atomic<int> block { 0 };
    juce::String mainStatus;
    std::atomic<bool> dirty { false };
    std::atomic<juce::uint32> dirtyAtMs { 0 };
    juce::ThreadPool sessionWriter { juce::ThreadPoolOptions{}.withNumberOfThreads (1).withThreadName ("VoxDeck session writer") };
    juce::AudioProcessLoadMeasurer load_;
};
