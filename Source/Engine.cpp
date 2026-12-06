#include "Storage.h"
#include "Tips.h"
#include "Engine.h"
#include "VxCarriers.h"
#include "VxCore.h"
std::size_t processPrivateBytes();   // ProcStats.cpp
#include "Bridge.h"
#include "EffectorLite.h"

static constexpr int kMaxBlock = 8192;

// Default devices for the 3 channels (DESKTOP, DISCORD, SPOTIFY) and what to use if one isn't installed.
static const char* const kAppDefaultDevices[NumApps] = {
    "VoiceMeeter VAIO3 Input (VB-Audio VoiceMeeter VAIO3)",
    "VoiceMeeter Aux Input (VB-Audio VoiceMeeter AUX VAIO)",
    "VoiceMeeter Input (VB-Audio VoiceMeeter VAIO)" };
// Older Windows only (no per-app capture): other silent sinks. Never "Windows default output": that would put
// everything you hear on one strip.
static const char* const kAppFallbackDevices[NumApps] = {
    "Speakers (Steam Streaming Speakers)",
    "Realtek Digital Output (Realtek(R) Audio)",
    "" };
// With per-app capture (Windows 10 2004+): DESKTOP = everything else, DISCORD = Discord, SPOTIFY = Spotify
static const char* const kAppDefaultExes[NumApps] = { "", "Discord.exe", "Spotify.exe" };

Engine::Engine()
{
    const char* sl[] = { "MIC", "SOUNDS", "APP 1", "APP 2", "APP 3", "AUX IN" };
    const char* bl[] = { "A1", "A2", "B1", "B2" };
    for (int i = 0; i < NumStrips; ++i) { strips[i].label = sl[i]; stripBuf[i].setSize (2, kMaxBlock); }
    for (int i = 0; i < NumBuses; ++i)  { buses[i].label = bl[i]; busBuf[i].setSize (2, kMaxBlock); }
    // disk footprint settings (max take length, silence stop, keep-under, starred takes) ride in the session
    sessionWriters.push_back ([] (juce::XmlElement& x) { x.addChildElement (Storage::toXml().release()); });
    sessionReaders.push_back ([] (const juce::XmlElement& x) { Storage::fromXml (x.getChildByName ("Storage")); });
    fxBus.setSize (2, kMaxBlock);
    for (auto* rb : { &recMic, &recSounds, &recMix, &micMon }) rb->setSize (2, kMaxBlock);
    labBuf.setSize (2, kMaxBlock);
    appMix.setSize (2, kMaxBlock);
    previewBuf.setSize (2, kMaxBlock);

    // Defaults. B1 = Discord mic (everything), B2 = clean mic for games / Chrome (no app audio, so nothing hears itself).
    strips[StripMic].route[BusB1] = true;
    strips[StripMic].route[BusB2] = true;
    strips[StripSounds].route[BusA1] = true;
    strips[StripSounds].route[BusB1] = true;
    strips[StripSounds].route[BusB2] = true;
    // the 3 channels default to A1 only (you hear them); send them to Discord yourself with B1
    for (int a = 0; a < NumApps; ++a) strips[StripApp1 + a].route[BusA1] = true;
    strips[StripAux].route[BusA1] = true;

    // Voicemeeter-style channels on the VB virtual devices (they accept audio even with Voicemeeter closed).
    // applyDevices() falls back to other silent sinks if a VB device isn't installed.
    devices.apps[0] = { "DESKTOP", kAppDefaultDevices[0], true };
    devices.apps[1] = { "DISCORD", kAppDefaultDevices[1], true };
    devices.apps[2] = { "SPOTIFY", kAppDefaultDevices[2], true };
    for (int a = 0; a < NumApps; ++a) strips[StripApp1 + a].label = devices.apps[a].label;

    micChain.onChange = [this] { markDirty(); };
    soundsChain.onChange = [this] { markDirty(); };
    soundboard.onChange = [this] { markDirty(); rebuildHotkeys(); };
    soundboard.onNormalizeChanged = [this] { markDirty(); };   // a loudness analysis result arrived: save the cache
    clip.key = Hotkey::parse ("67:1:1:0");                      // Ctrl+Shift+C: CLIP THAT
    for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) routeSmooth[s][b] = strips[s].route[b].load() ? 1.0f : 0.0f;

    // external control: MIDI bindings + the local API settings live in their own session elements
    sessionWriters.push_back ([this] (juce::XmlElement& x) { x.addChildElement (midi.toXml().release()); x.addChildElement (remote.toXml().release()); });
    sessionReaders.push_back ([this] (const juce::XmlElement& x) { if (auto* m = x.getChildByName ("Midi")) midi.fromXml (m); remote.fromXml (x.getChildByName ("Remote")); });

    deviceManager.initialise (0, 0, nullptr, false);
    deviceManager.addAudioCallback (this);
    startTimer (1000);
}

void Engine::fadeOutOutputs()
{
    auto* d = deviceManager.getCurrentAudioDevice();
    if (d == nullptr || ! d->isPlaying() || outMuted.load()) return;
    const auto before = callbacks.load();
    stopFadeLen = juce::jmax (1, (int) (juce::jmax (8000.0, rate.load()) * 0.12));
    stopFade = stopFadeLen;
    // wait for the callback to finish the fade (bounded: a stalled device must not hang quitting)
    for (int i = 0; i < 60 && ! outMuted.load(); ++i) juce::Thread::sleep (5);
    if (callbacks.load() == before) outMuted = true;   // the device wasn't calling back anyway
    juce::Thread::sleep (12);                            // one more block of silence reaches the outputs
}

Engine::~Engine()
{
    fadeOutOutputs();
    *alive = false;
    midi.shutdown();
    remote.stop();
    stopTimer();
    sessionWriter.removeAllJobs (false, 4000);
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
    stopAppStrips();
    outA1.close(); outA2.close(); outB1.close(); outB2.close(); auxIn.close();
}

juce::String Engine::defaultOutputName()
{
    std::unique_ptr<juce::AudioIODeviceType> t (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::shared));
    t->scanForDevices();
    return t->getDeviceNames (false)[t->getDefaultDeviceIndex (false)];
}

juce::String Engine::appDeviceName (int app)
{
    const auto& a = devices.apps[app];
    return a.device.isNotEmpty() ? a.device : defaultOutputName();
}

juce::String Engine::appStatus (int app) const
{
    const auto& a = devices.apps[app];
    if (! a.on) return "off";
    if (appSource[app].isRunning()) return appSource[app].getStatus();
    return appCapture[app].isRunning() ? appCapture[app].getStatus() : juce::String ("not capturing");
}

juce::StringArray Engine::echoWarnings()
{
    juce::StringArray w;
    if (devices.a1Out.isEmpty()) return w;
    for (int a = 0; a < NumApps; ++a)
        if (devices.apps[a].on && devices.apps[a].sourceType == AppCap::SourceDevice && strips[StripApp1 + a].route[BusA1].load() && appDeviceName (a) == devices.a1Out)
            w.add (devices.apps[a].label + " captures " + devices.a1Out + ", which is also A1 - routing it back to A1 would echo forever, so A1 was switched off for that strip.");
    return w;
}

juce::StringArray Engine::inputNames()
{
    std::unique_ptr<juce::AudioIODeviceType> t (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::shared));
    t->scanForDevices();
    return t->getDeviceNames (true);
}

juce::StringArray Engine::asioDriverNames()
{
   #if JUCE_ASIO
    std::unique_ptr<juce::AudioIODeviceType> t (juce::AudioIODeviceType::createAudioIODeviceType_ASIO());
    if (t == nullptr) return {};
    t->scanForDevices();   // lists installed drivers from the registry; doesn't open any of them
    return t->getDeviceNames (true);
   #else
    return {};
   #endif
}

juce::StringArray Engine::typeNames()
{
    juce::StringArray t { "Windows Audio (Low Latency Mode)", "Windows Audio", "Windows Audio (Exclusive Mode)" };
   #if JUCE_ASIO
    t.add ("ASIO");
   #endif
    return t;
}

juce::StringArray Engine::outputNames()
{
    std::unique_ptr<juce::AudioIODeviceType> t (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (juce::WASAPIDeviceMode::shared));
    t->scanForDevices();
    return t->getDeviceNames (false);
}

int Engine::fixMissingAppDefaults (const juce::StringArray& outs, bool perAppCapture)
{
    int changed = 0;
    for (int a = 0; a < NumApps; ++a)
    {
        auto& app = devices.apps[a];
        if (! app.on || app.sourceType != AppCap::SourceDevice || app.device != kAppDefaultDevices[a] || outs.contains (app.device)) continue;
        ++changed;
        if (perAppCapture)
        {
            const juce::String exe (kAppDefaultExes[a]);
            app.device = {};
            app.targets.clear();
            if (exe.isNotEmpty()) { AppCap::Target t; t.exe = exe; app.targets.push_back (t); }
            setAppSourceType (a, exe.isEmpty() ? AppCap::SourceEverything : AppCap::SourceApps);   // also turns A1 off: the apps play to you themselves
            continue;
        }
        const juce::String fb (kAppFallbackDevices[a]);
        if (fb.isNotEmpty() && outs.contains (fb)) app.device = fb;
        else app.on = false;
    }
    if (changed > 0) markDirty();
    return changed;
}

juce::StringArray Engine::applyDevices()
{
    DriftFifo::safeMargin = devices.safeMode ? 1024 : 0;   // every bridge keeps ~21 ms more in hand
    juce::StringArray problems;
    fadeOutOutputs();   // no pop when switching devices / buffer sizes
    deviceManager.closeAudioDevice();
    stopAppStrips();
    outA1.close(); outA2.close(); outB1.close(); outB2.close(); auxIn.close();
    const bool asio = isAsio();
    asioActive = asio;
    applying = true;
    struct Done { std::atomic<bool>& f; ~Done() { f = false; } } done { applying };
    // bridged devices always use WASAPI; in ASIO mode use its low-latency flavour
    const juce::String bridgeType = asio ? juce::String ("Windows Audio (Low Latency Mode)") : devices.type;

    // The Steam Streaming Microphone cable adds +30 dB, so trim B2 when it's pointed there for the first time.
    const bool b2IsSteamMic = devices.b2Out.containsIgnoreCase ("Steam Streaming Microphone");
    if (b2IsSteamMic && (devices.b2Out != lastB2Out || ! b2GainSaved) && std::abs (buses[BusB2].gainDb.load()) < 0.01f)
        buses[BusB2].gainDb = -30.0f;
    lastB2Out = devices.b2Out;
    b2GainSaved = true;

    // a default VB channel device that isn't installed (no Voicemeeter): capture the apps themselves instead
    {
        bool any = false;
        for (int a = 0; a < NumApps && ! any; ++a)
            any = devices.apps[a].on && devices.apps[a].sourceType == AppCap::SourceDevice && devices.apps[a].device == kAppDefaultDevices[a];
        if (any) fixMissingAppDefaults (outputNames(), AppCap::isSupported());
    }

    // an app strip that captures the A1 device must not also play to A1
    for (int a = 0; a < NumApps; ++a)
        if (devices.apps[a].on && devices.apps[a].sourceType == AppCap::SourceDevice && devices.a1Out.isNotEmpty() && appDeviceName (a) == devices.a1Out)
            strips[StripApp1 + a].route[BusA1] = false;

    if (simulatedClock)
    {
        // test mode: behave like ASIO (B1 bridged), but the test thread is the clock
        asioActive = true;
        const double ssr = devices.sampleRate > 0 ? devices.sampleRate : 48000.0;
        const int sbs = devices.bufferSize > 0 ? devices.bufferSize : 256;
        rate = ssr; block = sbs;
        prepareAll (ssr, sbs);
        const int sbb = (devices.safeMode || bridgeDefaultPeriods) ? 0 : 128;
        auto e0 = outB1.open ("Windows Audio (Low Latency Mode)", devices.b1Out, ssr, sbb); if (e0.isNotEmpty()) problems.add ("B1: " + e0);
        auto e3 = outB2.open ("Windows Audio (Low Latency Mode)", devices.b2Out, ssr, sbb); if (e3.isNotEmpty()) problems.add ("B2: " + e3);
        for (auto* o : { &outA1, &outA2, &outB1, &outB2 }) o->getFifo().setProducerRate (ssr);
        for (int a = 0; a < NumApps; ++a) startAppStrip (a);
        return problems;
    }

    // the main device (mic in + B1 out) is the master clock for everything
    if (deviceManager.getCurrentAudioDeviceType() != devices.type)
        deviceManager.setCurrentAudioDeviceType (devices.type, false);

    if (safeOutputs) { devices.b1Out = {}; devices.a1Out = {}; devices.a2Out = {}; devices.b2Out = {}; }

    // Main device = the master clock. WASAPI: mic in + B1 out. ASIO: the interface's driver for mic in
    // AND A1 out (outputs 1-2), so the path you monitor on is as short as the driver allows; B1 is bridged.
    const juce::String mainIn = noInputs ? juce::String() : asio ? devices.asioDriver : devices.micIn;
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    setup.inputDeviceName = mainIn;
    setup.outputDeviceName = asio ? devices.asioDriver : devices.b1Out;
    setup.sampleRate = devices.sampleRate;
    setup.bufferSize = devices.bufferSize;
    setup.useDefaultInputChannels = false;
    setup.useDefaultOutputChannels = false;
    // any channel or pair: only the mic's inputs are enabled (the callback gets them compacted, see inPosA / inPosB)
    auto chooseChannels = [&]
    {
        setup.inputChannels.clear();
        setup.outputChannels.clear();
        if (mainIn.isNotEmpty())
        {
            setup.inputChannels.setBit (juce::jmax (0, devices.micInA));
            if (devices.micChannels != 0) setup.inputChannels.setBit (juce::jmax (0, devices.micInB));
        }
        if (setup.outputDeviceName.isNotEmpty() && ! (asio && safeOutputs))
            setup.outputChannels.setRange (asio ? juce::jmax (0, devices.outPair) : 0, 2, true);
    };
    chooseChannels();

    if (mainIn.isNotEmpty() || setup.outputDeviceName.isNotEmpty())
    {
        auto err = deviceManager.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty())
        {
            // retry at the device's own rate
            setup.sampleRate = 0;
            err = deviceManager.setAudioDeviceSetup (setup, true);
        }
        if (err.isNotEmpty() && setup.bufferSize != 0)
        {
            // ...and at the device's default buffer size
            setup.bufferSize = 0;
            err = deviceManager.setAudioDeviceSetup (setup, true);
        }
        if (err.isNotEmpty()) problems.add ("Main device: " + err);
        // the driver may number its channels differently now (another interface, a changed setup): follow the names
        if (err.isEmpty())
            if (auto* d = deviceManager.getCurrentAudioDevice())
            {
                const auto ins = d->getInputChannelNames(), outs = d->getOutputChannelNames();
                bool moved = false;
                auto follow = [&] (int& idx, const juce::String& name, const juce::StringArray& names)
                {
                    const int want = resolveChannel (idx, name, names);
                    if (want != idx) { idx = want; moved = true; }
                };
                if (! ins.isEmpty()) { follow (devices.micInA, devices.micInAName, ins); follow (devices.micInB, devices.micInBName, ins); }
                if (asio && outs.size() >= 2)
                {
                    follow (devices.outPair, devices.outPairName, outs);
                    devices.outPair = juce::jmin (devices.outPair, outs.size() - 2);
                }
                if (moved)
                {
                    chooseChannels();
                    setup.sampleRate = d->getCurrentSampleRate();
                    setup.bufferSize = d->getCurrentBufferSizeSamples();
                    const auto e2 = deviceManager.setAudioDeviceSetup (setup, true);
                    if (e2.isNotEmpty()) problems.add ("Main device: " + e2);
                }
            }
        refreshDeviceInfo (deviceManager.getCurrentAudioDevice());
    }
    else
    {
        problems.add ("Pick a microphone (or a B1 output) in Settings - it drives the whole mixer.");
    }

    const double sr = rate.load();
    // ASIO: ask the bridged WASAPI outputs for small periods (128 = 2.7 ms; the device falls back if it can't),
    // unless Gaming / safe wants the roomy default
    const int bb = asio ? (devices.safeMode ? 0 : 128) : devices.bufferSize;
    if (! asio) { auto e1 = outA1.open (bridgeType, devices.a1Out, sr, bb); if (e1.isNotEmpty()) problems.add ("A1: " + e1); }
    else        { auto e0 = outB1.open (bridgeType, devices.b1Out, sr, bb); if (e0.isNotEmpty()) problems.add ("B1: " + e0); }
    auto e2 = outA2.open (bridgeType, devices.a2Out, sr, bb); if (e2.isNotEmpty()) problems.add ("A2: " + e2);
    auto e3 = outB2.open (bridgeType, devices.b2Out, sr, bb); if (e3.isNotEmpty()) problems.add ("B2: " + e3);
    auto e4 = auxIn.open (bridgeType, noInputs ? juce::String() : devices.auxIn, sr, bb); if (e4.isNotEmpty()) problems.add ("Aux: " + e4);
    for (auto* o : { &outA1, &outA2, &outB1, &outB2 }) o->getFifo().setProducerRate (sr);
    for (int a = 0; a < NumApps; ++a) startAppStrip (a);

    lastDeviceProblems = problems;
    markDirty();
    return problems;
}

void Engine::prepareAll (double sr, int bs)
{
    micChain.prepare (sr, bs);
    soundsChain.prepare (sr, bs);
    soundboard.prepare (sr, bs);
    lab.prepare (sr, bs);
    playlist.prepare (sr, bs);
    micPrep.prepare (sr);
    quickMic.prepare (sr, kMaxBlock);   // any block the callback can get (it may be bigger than the device's nominal size)
    quickMon.prepare (sr, kMaxBlock);
    metro.prepare (sr);
    for (auto& s : busSound) s.prepare (sr);
    for (int ch = 0; ch < 2; ++ch)
    {
        kShelf[ch].setCoefficients (juce::IIRCoefficients::makeHighShelf (sr, 1681.97, 0.7071, juce::Decibels::decibelsToGain (4.0f)));
        kHigh[ch].setCoefficients (juce::IIRCoefficients::makeHighPass (sr, 38.13, 0.5));
        kShelf[ch].reset(); kHigh[ch].reset();
    }
    safety.prepare (sr);
    autoGainPrev = 1.0f;
    for (int s = 0; s < NumStrips; ++s) for (int b = 0; b < NumBuses; ++b) routeSmooth[s][b] = strips[s].route[b].load() ? 1.0f : 0.0f;
    {
        juce::StringArray labels;
        for (int a = 0; a < NumApps; ++a) labels.add (strips[StripApp1 + a].label);
        clip.resolveFriends (labels, StripApp1);
        clip.format = recorder.format.load();
        clip.configure (sr);
    }
    lufsBlockLen = juce::jmax (64, (int) (sr * 0.1));
    lastCbTicks = 0;
    cbClock.reset();   // a (re)started device isn't a missed block
    lufsBlockSum = 0.0; lufsBlockFill = 0;
    for (auto& v : lufsBlocks) v = 0.0;
}

std::vector<Engine::GlitchRow> Engine::glitchRows()
{
    std::vector<GlitchRow> rows;
    {
        GlitchRow r;
        r.key = "main";
        int x = -1;
        if (auto* d = deviceManager.getCurrentAudioDevice()) { x = d->getXRunCount(); r.device = d->getName(); }
        r.driverNA = x < 0;
        r.count = juce::jmax (0, x) + cbOverruns.load() + cbLate.load();
        r.name = juce::String::fromUTF8 ("MAIN \xc2\xb7 ") + (asioActive.load() ? juce::String ("ASIO") : juce::String (devices.type.containsIgnoreCase ("Windows Audio") ? "WASAPI" : devices.type));
        rows.push_back (r);
    }
    const char* keys[] = { "A1", "A2", "B1", "B2" };
    const char* names[] = { "A1 \xc2\xb7 Headphones", "A2 \xc2\xb7 Second output", "B1 \xc2\xb7 Discord mic", "B2 \xc2\xb7 Game mic" };
    int i = 0;
    for (auto* o : { &outA1, &outA2, &outB1, &outB2 })
    {
        if (o->isOpen()) rows.push_back ({ keys[i], juce::String::fromUTF8 (names[i]), o->getName(), o->getFifo().getUnderruns(), true, false });
        ++i;
    }
    if (auxIn.isOpen()) rows.push_back ({ "AUX", "AUX", devices.auxIn, auxIn.getFifo().getUnderruns(), true, false });
    for (int a = 0; a < NumApps; ++a)
        if (appCapture[a].isRunning()) rows.push_back ({ "APP" + juce::String (a), strips[StripApp1 + a].label, appDeviceName (a), appCapture[a].getFifo().getUnderruns(), true, false });
    for (auto& r : rows) { auto it = glitchBase.find (r.key); r.count = juce::jmax (0, r.count - (it != glitchBase.end() ? it->second : 0)); }
    return rows;
}

void Engine::resetGlitches()
{
    glitchBase.clear();
    for (auto& r : glitchRows()) glitchBase[r.key] = r.count;
}

int Engine::glitchCount()
{
    int total = 0;
    for (auto& r : glitchRows()) total += r.count;
    return total;
}

juce::String Engine::glitchReport()
{
    juce::StringArray lines;
    for (auto& r : glitchRows()) lines.add (r.name + " (" + r.device + "): " + juce::String (r.count));
    return lines.joinIntoString ("\n");
}

juce::String Engine::glitchTooltip()
{
    // rich tooltip markup: "# title", "@<led>|left|right" rows, "~dim line"
    juce::String t = "# DROPOUTS " + juce::String (glitchBase.empty() ? "since start" : "since reset") + "\n";
    int mainCount = 0, bridgeCount = 0;
    for (auto& r : glitchRows())
    {
        const char led = r.count == 0 ? 'g' : r.count <= 5 ? 'a' : 'r';
        t << "@" << led << "|" << r.name << "|" << juce::String (r.count) << "\n";
        if (r.key == "main")
        {
            int dx = -1; if (auto* d = deviceManager.getCurrentAudioDevice()) dx = d->getXRunCount();
            t << "~   driver xruns " << (dx < 0 ? juce::String ("n/a") : juce::String (dx)) << " · over budget " << cbOverruns.load() << " · missed blocks " << cbLate.load() << "\n";
            const auto st = cbClock.stats();
            if (st.count > 10)
                t << "~   callback spacing min " << juce::String (st.minMs, 1) << " / avg " << juce::String (st.avgMs, 1)
                  << " / max " << juce::String (st.maxMs, 1) << " / p99 " << juce::String (st.p99Ms, 1) << " ms\n";
        }
        (r.bridge ? bridgeCount : mainCount) += r.count;
    }
    t << "~" << (mainCount > 0 ? "Main climbing? Raise the BUFFER."
                 : bridgeCount > 0 ? "Bridges dipping? Try BUFFER > Gaming / safe."
                 : "All clean.");
    return t;
}

void Engine::writeStatus (bool force)
{
    if (statusOverride == juce::File() && (sessionOverride != juce::File() || safeOutputs || simulatedClock)) return;   // test modes don't touch the real status file
    auto* o = new juce::DynamicObject();
    juce::var root (o);
    if (auto* app = juce::JUCEApplicationBase::getInstance()) o->setProperty ("version", app->getApplicationVersion());
    o->setProperty ("type", devices.type);
    o->setProperty ("asioDriver", devices.asioDriver);
    o->setProperty ("asioActive", asioActive.load());
    o->setProperty ("sampleRate", currentRate());
    o->setProperty ("buffer", currentBlock());
    o->setProperty ("safeMode", devices.safeMode);
    o->setProperty ("monitorMode", juce::StringArray { "full", "zero-latency", "dry" }[juce::jlimit (0, 2, monitorMode.load())]);
    o->setProperty ("lowLatencyPlugins", micChain.isLowLatency());
    {
        auto* d = new juce::DynamicObject();
        int dx = -1; if (auto* dev = deviceManager.getCurrentAudioDevice()) dx = dev->getXRunCount();
        d->setProperty ("driverXruns", dx);
        d->setProperty ("overBudget", cbOverruns.load());
        d->setProperty ("missedBlocks", cbLate.load());
        for (auto& r : glitchRows()) d->setProperty (r.key, r.count);
        const auto st = cbClock.stats();
        auto* sp = new juce::DynamicObject();
        sp->setProperty ("minMs", st.minMs); sp->setProperty ("avgMs", st.avgMs); sp->setProperty ("maxMs", st.maxMs); sp->setProperty ("p99Ms", st.p99Ms);
        d->setProperty ("callbackSpacing", juce::var (sp));
        // soft skip-aheads (a bridge's buffer over-filled while the main callback stalled): heard as a tiny dip
        auto* sl = new juce::DynamicObject();
        sl->setProperty ("B1", outB1.isOpen() ? outB1.getFifo().getSplices() : 0);
        sl->setProperty ("B2", outB2.isOpen() ? outB2.getFifo().getSplices() : 0);
        sl->setProperty ("AUX", auxIn.isOpen() ? auxIn.getFifo().getSplices() : 0);
        for (int a = 0; a < 3; ++a) sl->setProperty ("APP" + juce::String (a), appCapture[a].isRunning() ? appCapture[a].getFifo().getSplices() : 0);
        d->setProperty ("splices", juce::var (sl));
        o->setProperty ("dropouts", juce::var (d));
    }
    {
        const auto L = latency();
        auto* l = new juce::DynamicObject();
        l->setProperty ("micToA1Ms", L.micToA1); l->setProperty ("micToB1Ms", L.micToB1); l->setProperty ("fxMs", L.fxChain);
        l->setProperty ("bufferMs", L.block); l->setProperty ("driverMs", L.driver); l->setProperty ("bridgeB1Ms", L.bridgeB1);
        if (L.worstPluginMs > 0) { l->setProperty ("worstPlugin", L.worstPlugin); l->setProperty ("worstPluginMs", L.worstPluginMs); }
        o->setProperty ("latency", juce::var (l));
    }
    {
        auto* dv = new juce::DynamicObject();
        auto* main = deviceManager.getCurrentAudioDevice();
        dv->setProperty ("main", main != nullptr ? main->getName() : juce::String());
        dv->setProperty ("mainOpen", main != nullptr && main->isOpen());
        dv->setProperty ("A1", outA1.isOpen() ? outA1.getName() : juce::String()); dv->setProperty ("A2", outA2.isOpen() ? outA2.getName() : juce::String());
        dv->setProperty ("B1", outB1.isOpen() ? outB1.getName() : juce::String()); dv->setProperty ("B2", outB2.isOpen() ? outB2.getName() : juce::String());
        dv->setProperty ("aux", auxIn.isOpen());
        juce::Array<juce::var> apps; for (int a = 0; a < NumApps; ++a) apps.add (juce::var (appCapture[a].isRunning() ? strips[StripApp1 + a].label + ": " + appCapture[a].getStatus() : juce::String()));
        dv->setProperty ("apps", apps);
        juce::Array<juce::var> errs; for (auto& e : lastDeviceProblems) errs.add (e);
        dv->setProperty ("errors", errs);
        o->setProperty ("devices", juce::var (dv));
    }
    // CPU / memory change all the time: rounded, so an idle app doesn't count as "changed"
    o->setProperty ("cpuPercent", juce::roundToInt (cpu() * 100.0f));
    o->setProperty ("privateMB", (int) (processPrivateBytes() / (1024 * 1024) / 8) * 8);
    const auto body = juce::JSON::toString (root);
    const auto now = juce::Time::getMillisecondCounter();
    // write when something changed; otherwise a heartbeat once a minute
    if (! force && body == lastStatusBody && now - lastStatusWriteMs < 60000) return;
    lastStatusBody = body;
    lastStatusWriteMs = now;
    o->setProperty ("written", juce::Time::getCurrentTime().toISO8601 (true));
    auto f = statusOverride != juce::File() ? statusOverride : sessionFile().getSiblingFile ("status.json");
    auto tmp = f.getSiblingFile ("status.tmp");
    if (tmp.replaceWithText (juce::JSON::toString (root))) tmp.moveFileTo (f);
}

juce::String Engine::glitchSummary()
{
    // short per-source counters for the HARDWARE OUT panel: tells ASIO-side pops from bridge underruns
    juce::String s;
    for (auto& r : glitchRows())
    {
        if (s.isNotEmpty()) s << "   ";
        s << (r.key == "main" ? (asioActive.load() ? "ASIO" : "Main") : r.key.startsWith ("APP") ? r.name : r.key) << " " << r.count;
    }
    return s;
}
void Engine::copyAnalysis (float* dest, int n) const
{
    const int w = analysisWrite.load();
    for (int i = 0; i < n; ++i) dest[i] = analysisRing[(w - n + i + analysisSize * 2) % analysisSize];
}

void Engine::renderMetronome (double before, double after, int n)
{
    // count-in: free-running clicks before the transport starts (REC with "Count-in 1 bar")
    if (const int ci = countInBeats.load(); ci > 0)
    {
        if (! countInRunning) { countInRunning = true; countInPos = 0.0; countInDoneBeats = 0; }
        const double spb = countInSpb.load();
        while (countInDoneBeats < ci)
        {
            const double at = countInDoneBeats * spb - countInPos;
            if (at >= n) break;
            metro.trigger ((int) std::llround (juce::jmax (0.0, at)), countInDoneBeats % juce::jmax (1, arrangementBeatsPerBar) == 0);
            ++countInDoneBeats;
        }
        countInPos += n;
        if (countInPos >= ci * spb) { countInBeats = 0; countInRunning = false; countInDone = true; }
    }
    else countInRunning = false;

    const bool on = metronome.load() && playlist.isPlaying() && (! metroOnlyRec.load() || recorder.isRecording());
    if (on && after > before) lastSpb = n / (after - before);
    // into previewBuf: A1 only, never Discord, never through Sounds FX
    metro.render (previewBuf, n, before, after, on ? lastSpb : 0.0, arrangementBeatsPerBar);
}
void Engine::measureLoudness (const juce::AudioBuffer<float>& b, int n)
{
    // spectrum tap (mono)
    int w = analysisWrite.load();
    const float* l = b.getReadPointer (0);
    const float* r = b.getReadPointer (1);
    for (int i = 0; i < n; ++i) { analysisRing[w] = 0.5f * (l[i] + r[i]); w = (w + 1) % analysisSize; }
    analysisWrite = w;

    // BS.1770: K-weight, mean square per 100 ms block, short-term = last 3 s, momentary = last 400 ms
    for (int i = 0; i < n; ++i)
    {
        const float kl = kHigh[0].processSingleSampleRaw (kShelf[0].processSingleSampleRaw (l[i]));
        const float kr = kHigh[1].processSingleSampleRaw (kShelf[1].processSingleSampleRaw (r[i]));
        lufsBlockSum += (double) kl * kl + (double) kr * kr;
        if (++lufsBlockFill >= lufsBlockLen)
        {
            lufsBlocks[lufsBlockIdx] = lufsBlockSum / lufsBlockLen;
            lufsBlockIdx = (lufsBlockIdx + 1) % 30;
            lufsBlockSum = 0.0; lufsBlockFill = 0;
            double st = 0.0, mo = 0.0;
            for (int k = 0; k < 30; ++k) st += lufsBlocks[k];
            for (int k = 1; k <= 4; ++k) mo += lufsBlocks[(lufsBlockIdx - k + 30) % 30];
            auto toLufs = [] (double ms) { return ms > 1.0e-10 ? (float) (-0.691 + 10.0 * std::log10 (ms)) : -70.0f; };
            lufsShort = juce::jmax (-70.0f, toLufs (st / 30.0));
            lufsMomentary = juce::jmax (-70.0f, toLufs (mo / 4.0));
        }
    }
}

void Engine::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    const double sr = d->getCurrentSampleRate();
    const int bs = d->getCurrentBufferSizeSamples();
    rate = sr; block = bs;
    for (auto* o : { &outA1, &outA2, &outB1, &outB2 }) o->getFifo().setProducerRate (sr);
    prepareAll (sr, juce::jmin (bs, kMaxBlock));
    load_.reset (sr, bs);
    startHold = (int) (sr * 0.06);
    startFadeLen = startFade = (int) (sr * 0.40);
    stopFade = 0; outMuted = false;
    mainStatus = d->getName() + " @ " + juce::String ((int) sr) + " Hz / " + juce::String (bs);
    if (! applying.load())
    {
        // the driver restarted us (ASIO reset request, rate / buffer changed in its own panel): adapt, keep the bridges
        refreshDeviceInfo (d);
        restartInfo = juce::String (sr / 1000.0, sr == std::floor (sr / 1000.0) * 1000.0 ? 0 : 1) + " kHz / " + juce::String (bs);
        ++deviceRestarts;
    }
}

int Engine::resolveChannel (int index, const juce::String& name, const juce::StringArray& names)
{
    if (names.isEmpty()) return juce::jmax (0, index);
    const int byName = name.isNotEmpty() ? names.indexOf (name) : -1;
    if (byName >= 0) return byName;
    return juce::jlimit (0, names.size() - 1, index);   // fewer channels on this interface: the nearest one
}

int Engine::compactPos (const juce::BigInteger& active, int channel)
{
    if (channel < 0 || ! active[channel]) return 0;
    int pos = 0;
    for (int i = 0; i < channel; ++i) if (active[i]) ++pos;
    return pos;
}

bool Engine::lockedFrom (const juce::Array<int>& available, int requested, int actual)
{
    if (available.size() <= 1) return true;                       // the driver offers exactly one size / rate
    return requested > 0 && actual > 0 && requested != actual;    // we asked, it said no
}

bool Engine::latencyLooksOdd (int inSamples, int outSamples, double sampleRate)
{
    // drivers that don't report (0), or report nonsense (negative, or more than half a second)
    const double maxSamples = sampleRate * 0.5;
    return inSamples <= 0 || outSamples <= 0 || inSamples > maxSamples || outSamples > maxSamples;
}

void Engine::refreshDeviceInfo (juce::AudioIODevice* d)
{
    if (d == nullptr) return;
    const auto activeIn = d->getActiveInputChannels();
    inPosA = compactPos (activeIn, devices.micInA);
    inPosB = devices.micChannels != 0 ? compactPos (activeIn, devices.micInB) : inPosA.load();
    const auto ins = d->getInputChannelNames(), outs = d->getOutputChannelNames();
    if (devices.micInA >= 0 && devices.micInA < ins.size()) devices.micInAName = ins[devices.micInA];
    if (devices.micInB >= 0 && devices.micInB < ins.size()) devices.micInBName = ins[devices.micInB];
    if (asioActive.load() && devices.outPair >= 0 && devices.outPair < outs.size()) devices.outPairName = outs[devices.outPair];
    juce::Array<int> rates;
    for (auto r : d->getAvailableSampleRates()) rates.add ((int) r);
    bufferLocked = lockedFrom (d->getAvailableBufferSizes(), devices.bufferSize, d->getCurrentBufferSizeSamples());
    rateLocked = lockedFrom (rates, (int) devices.sampleRate, (int) d->getCurrentSampleRate());
}

juce::StringArray Engine::inputChannelNames()
{
    if (auto* d = deviceManager.getCurrentAudioDevice())
    {
        auto n = d->getInputChannelNames();
        if (! n.isEmpty()) return n;
    }
    return { "Input 1", "Input 2" };
}

juce::StringArray Engine::outputChannelNames()
{
    if (auto* d = deviceManager.getCurrentAudioDevice())
    {
        auto n = d->getOutputChannelNames();
        if (! n.isEmpty()) return n;
    }
    return { "Output 1", "Output 2" };
}

bool Engine::hasDriverPanel()
{
    auto* d = deviceManager.getCurrentAudioDevice();
    return d != nullptr && d->hasControlPanel();
}

void Engine::showDriverPanel()
{
    auto* d = deviceManager.getCurrentAudioDevice();
    if (d == nullptr || ! d->hasControlPanel()) return;
    // JUCE closes and reopens the device around the panel when the driver needs it; re-apply so our channels,
    // bridges and flags follow whatever was changed in there
    if (d->showControlPanel()) applyDevices();
    else refreshDeviceInfo (deviceManager.getCurrentAudioDevice());
}

void Engine::checkDevice()
{
    if (safeOutputs || noInputs || simulatedClock || applying.load()) return;   // test modes never open a real device
    const bool asio = isAsio();
    const juce::String want = asio ? devices.asioDriver : (devices.micIn.isNotEmpty() ? devices.micIn : devices.b1Out);
    if (want.isEmpty()) return;
    auto* d = deviceManager.getCurrentAudioDevice();
    const auto setup = deviceManager.getAudioDeviceSetup();
    const bool ours = d != nullptr && (asio ? d->getName() == devices.asioDriver
                                            : (devices.micIn.isEmpty() || setup.inputDeviceName == devices.micIn));
    if (ours && d->isPlaying())
    {
        lostChecks = 0; retryIn = retryWait = 2;
        if (deviceLost.exchange (false)) ++deviceReconnects;
        return;
    }
    if (++lostChecks < 2) return;   // one bad look can be a restart in progress
    if (! deviceLost.load())
    {
        deviceLost = true;
        lostDeviceName = want;
        // never let some other device take over (it could be a virtual cable to Discord): stay silent instead
        if (d != nullptr && ! ours) deviceManager.closeAudioDevice();
    }
    // is it back? (backing off, so a device that's present but busy isn't hammered and the bridges stay steady)
    if (--retryIn > 0) return;
    retryWait = juce::jmin (30, retryWait * 2);
    retryIn = retryWait;
    for (auto* t : deviceManager.getAvailableDeviceTypes())
        if (t->getTypeName() == devices.type)
        {
            t->scanForDevices();
            if (t->getDeviceNames (true).contains (want) || t->getDeviceNames (false).contains (want))
                applyDevices();
            break;
        }
}

void Engine::audioDeviceStopped() { block = 0; }

float Engine::cpu() const { return (float) const_cast<juce::AudioProcessLoadMeasurer&> (load_).getLoadAsProportion(); }

juce::String Engine::statusText() const
{
    juce::String s = block.load() > 0 ? mainStatus : juce::String ("Audio stopped");
    int running = 0, on = 0;
    for (int a = 0; a < NumApps; ++a) { if (devices.apps[a].on) ++on; if (appCapture[a].isRunning() || appSource[a].isRunning()) ++running; }
    if (on > 0) s << "  |  Apps " << running << "/" << on << " capturing";
    return s;
}

static void applyGainSmooth (juce::AudioBuffer<float>& b, int n, float& smooth, float target)
{
    for (int c = 0; c < 2; ++c) b.applyGainRamp (c, 0, n, smooth, target);
    smooth = target;
}

void Engine::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                               const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals nd;
    RtThread::boostOncePerThread (true);   // MMCSS Pro Audio / critical for whichever driver thread calls us
    ++callbacks;
    // callback health: a block that arrives late (ASIO) or takes longer than its own duration is a pop
    const auto cbStart = juce::Time::getHighResolutionTicks();
    const double periodSec = n / juce::jmax (8000.0, rate.load());
    if (cbClock.onCallback (juce::Time::highResolutionTicksToSeconds (cbStart), n, juce::jmax (8000.0, rate.load()))) ++cbLate;
    struct CbTimer
    {
        std::atomic<int>& over; juce::int64 start; double budget;
        ~CbTimer() { if (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - start) > budget) ++over; }
    } cbTimer { cbOverruns, cbStart, periodSec };   // over a whole block = it can't have made the deadline
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (load_, n);
    if (n > kMaxBlock) { for (int c = 0; c < numOut; ++c) if (out[c]) juce::FloatVectorOperations::clear (out[c], n); return; }
    const double sr = rate.load();

    // ---- round-trip probe: listen for our click on the raw input
    if (rtPhase.load() == 2)
    {
        const auto clock = sampleClock.load();
        for (int c = 0; c < juce::jmin (2, numIn) && rtPhase.load() == 2; ++c)
            if (in[c] != nullptr)
                for (int i = 0; i < n; ++i)
                    if (std::abs (in[c][i]) > 0.2f) { rtResult = clock + i - rtEmitAt; rtPhase = 0; break; }
        if (rtPhase.load() == 2 && clock - rtEmitAt > (juce::int64) rate.load()) { rtResult = -2; rtPhase = 0; }
    }

    // ---- MIC
    {
        auto& b = stripBuf[StripMic];
        const int pa = inPosA.load(), pb = inPosB.load();
        const float* i0 = numIn > pa ? in[pa] : (numIn > 0 ? in[0] : nullptr);
        const float* i1 = numIn > pb ? in[pb] : nullptr;
        if (i1 == nullptr) i1 = i0;
        switch (devices.micChannels)
        {
            case 1:  if (i1) { b.copyFrom (0, 0, i1, n); b.copyFrom (1, 0, i1, n); } else b.clear (0, n); break;
            case 2:  if (i0) { b.copyFrom (0, 0, i0, n); b.copyFrom (1, 0, i1, n); } else b.clear (0, n); break;
            case 3:  if (i0) { b.copyFrom (0, 0, i0, n, 0.5f); b.addFrom (0, 0, i1, n, 0.5f); b.copyFrom (1, 0, b, 0, 0, n); } else b.clear (0, n); break;
            default: if (i0) { b.copyFrom (0, 0, i0, n); b.copyFrom (1, 0, i0, n); } else b.clear (0, n); break;
        }
        // ONE-SIDED MIC (micOneSided()): the raw sides, only while in stereo; judged on the message thread
        if (devices.micChannels == 2 && i0 != nullptr) micSides.feed (i0, i1, n, sr); else micSides.idle();
        const float rawPeak = juce::jmax (b.getMagnitude (0, 0, n), b.getMagnitude (1, 0, n));   // before anything touches it (MIC SAFETY)
        micPrep.process (b, n);
        const int mon = monitorMode.load();
        if (micFxBypass.load()) { if (mon != 0) for (int c = 0; c < 2; ++c) micMon.copyFrom (c, 0, b, c, 0, n); }
        else if (mon != 0) micChain.process (b, n, micMon, mon);   // A1 monitor tapped before the lookahead (or dry)
        else micChain.process (b, n);
        // QUICK FX: after the chain, before the fader - so B1 / B2, REC, CLIP THAT and A1 (full-chain monitor) all get it.
        // Untouched (bit-identical) while every effect is off and its tail has gone.
        quickMic.process (b, n);
        if (mon == 1) quickMon.process (micMon, n);   // the zero-latency monitor hears them too (the dry monitor stays dry)
        safety.feedMic (rawPeak, juce::jmax (b.getMagnitude (0, 0, n), b.getMagnitude (1, 0, n)), n, sr,
                        strips[StripMic].mute.load() || buses[BusB1].mute.load() || micGated.load());
        lab.captureMic (b, n);   // rolling 60 s buffer for "grab" / "rec mic" in the Play Area
        if (recorder.isRecording()) for (int c = 0; c < 2; ++c) recMic.copyFrom (c, 0, b, c, 0, n);   // REC taps (mixed below)
    }

    // ---- SOUNDS
    {
        auto& b = stripBuf[StripSounds];
        // One insert for the whole strip, like an FL mixer track: pads, channel rack, playlist and Play Area
        // all go through Sounds FX. Only pads set to "Bypass Sounds FX" (and previews) skip it.
        b.clear (0, n); fxBus.clear (0, n); previewBuf.clear (0, n);
        soundboard.render (b, fxBus, previewBuf, n);
        const bool taps = vx::carriers::any();   // VX Vocode carriers: pads / playlist / Play Area on their own
        if (taps) { vx::carriers::write (vx::carriers::Pads, b, n); vx::carriers::write (vx::carriers::Pads, fxBus, n, 1.0f, true); vx::carriers::write (vx::carriers::Playlist, fxBus, n, -1.0f); }
        const double beatsBefore = playlist.positionBeats();
        playlist.render (fxBus, n);
        if (taps) { vx::carriers::write (vx::carriers::Playlist, fxBus, n, 1.0f, true); vx::carriers::commit (vx::carriers::Pads); vx::carriers::commit (vx::carriers::Playlist); }
        renderMetronome (beatsBefore, playlist.positionBeats(), n);   // into previewBuf: A1 only
        labBuf.clear (0, n);
        lab.render (labBuf, n);
        if (taps) { vx::carriers::write (vx::carriers::PlayArea, labBuf, n); vx::carriers::commit (vx::carriers::PlayArea); }
        if (! lab.previewOnly.load())
            for (int c = 0; c < 2; ++c) fxBus.addFrom (c, 0, labBuf, c, 0, n);
        if (! soundsFxBypass.load()) soundsChain.process (fxBus, n);
        for (int c = 0; c < 2; ++c) b.addFrom (c, 0, fxBus, c, 0, n);
        if (taps) { vx::carriers::write (vx::carriers::Sounds, b, n); vx::carriers::commit (vx::carriers::Sounds); }
        if (recorder.isRecording()) for (int c = 0; c < 2; ++c) recSounds.copyFrom (c, 0, b, c, 0, n);
    }

    // ---- APP strips (loopback of each app's own playback device) / AUX
    {
        bool anyApp = false;
        appMix.clear (0, n);
        for (int ap = 0; ap < NumApps; ++ap)
        {
            auto& d = stripBuf[StripApp1 + ap];
            if (pullAppStrip (ap, d, n, sr))
            {
                for (int c = 0; c < 2; ++c) appMix.addFrom (c, 0, d, c, 0, n);
                anyApp = true;
            }
            else d.clear (0, n);
        }
        if (anyApp) lab.captureDesktop (appMix, n);   // Play Area "grab / rec apps"
        auto& a = stripBuf[StripAux];
        if (auxIn.isOpen()) auxIn.getFifo().pull (a.getWritePointer (0), a.getWritePointer (1), n, sr);
        else a.clear (0, n);
        if (vx::carriers::any())
        {
            for (int ap = 0; ap < NumApps && ap < 3; ++ap) { vx::carriers::write (vx::carriers::App1 + ap, stripBuf[StripApp1 + ap], n); vx::carriers::commit (vx::carriers::App1 + ap); }
            vx::carriers::write (vx::carriers::Aux, a, n); vx::carriers::commit (vx::carriers::Aux);
        }
        vx::carriers::transportPlaying = playlist.isPlaying();
        if (lastSpb > 1.0) vx::hostBpm = 60.0 * juce::jmax (8000.0, sr) / lastSpb;   // tempo for synced VX effects (measured from the playhead)
    }

    // ---- PLAY AREA: into the SOUNDS strip, or straight to A1 when previewing
    const bool labPreview = lab.previewOnly.load();   // rendered with SOUNDS above; previews go to A1 only


    // ---- latency probes (only while --latencytest has armed them)
    if (probeArmed.load())
    {
        const auto clock = sampleClock.load();
        for (int s = 0; s < NumStrips; ++s)
        {
            if (probeAt[s].load() >= 0) continue;
            const float* d = stripBuf[s].getReadPointer (0);
            for (int i = 0; i < n; ++i)
                if (std::abs (d[i]) > probeThreshold) { probeAt[s] = clock + i; break; }
        }
    }

    // ---- strip gain / mute / meters
    float duckLin = 1.0f;   // set once the mic (strip 0) is done
    for (int s = 0; s < NumStrips; ++s)
    {
        auto& st = strips[s];
        const bool silent = st.mute.load() || (s == StripMic && micGated.load());
        float g = silent ? 0.0f : juce::Decibels::decibelsToGain (st.gainDb.load(), -60.0f);
        if (s != StripMic && duckLin < 0.9999f && duck.target[s].load()) g *= duckLin;
        g *= vx::carriers::stripDuck[s].load();   // VX Vocode "duck source": the carrier strip steps back
        if (s == StripMic && monitorMode.load() != 0) applyGainSmooth (micMon, n, monSmoothGain, g);   // same fader / mute for the monitor
        applyGainSmooth (stripBuf[s], n, st.smoothGain, g);
        st.meter.feed (stripBuf[s], n);
        if (s == StripMic) duckLin = updateDuck (stripBuf[StripMic], n);
    }

    // AUTO-LEVEL: measures the mic strip (post fader) and levels only the mic's send to B1 (what Discord hears)
    const float autoGain = safety.level.process (stripBuf[StripMic].getReadPointer (0), stripBuf[StripMic].getReadPointer (1), n);

    // ---- buses
    for (int b = 0; b < NumBuses; ++b)
    {
        auto& bb = busBuf[b];
        bb.clear (0, n);
        for (int s = 0; s < NumStrips; ++s)
        {
            // a send that switches on / off (route key, scene recall) ramps over this block instead of clicking
            const float tgt = strips[s].route[b].load() ? 1.0f : 0.0f;
            const bool lvl = s == StripMic && b == BusB1;
            const bool hear = s == StripMic && b == BusA1;   // YOU IN HEADPHONES: only your own copy of your voice
            const float hearNow = hear ? juce::Decibels::decibelsToGain (micHearDb.load(), -60.0f) : 1.0f;
            const float g0 = routeSmooth[s][b] * (lvl ? autoGainPrev : 1.0f) * (hear ? micHearPrev : 1.0f),
                        g1 = tgt * (lvl ? autoGain : 1.0f) * hearNow;
            if (hear) micHearPrev = hearNow;
            routeSmooth[s][b] = tgt;
            if (g0 == 0.0f && g1 == 0.0f) continue;
            // A1 hears the low-latency monitor of the mic; everything else hears the full chain
            const auto& srcBuf = (s == StripMic && b == BusA1 && monitorMode.load() != 0) ? micMon : stripBuf[s];
            for (int c = 0; c < 2; ++c)
            {
                if (g0 == 1.0f && g1 == 1.0f) bb.addFrom (c, 0, srcBuf, c, 0, n);
                else bb.addFromWithRamp (c, 0, srcBuf.getReadPointer (c), n, g0, g1);
            }
        }
        if (labPreview && b == BusA1)
            for (int c = 0; c < 2; ++c) bb.addFrom (c, 0, labBuf, c, 0, n);
        if (b == BusA1)   // browser previews: only you hear them
            for (int c = 0; c < 2; ++c) bb.addFrom (c, 0, previewBuf, c, 0, n);
        auto& bs = buses[b];
        const float g = bs.mute.load() ? 0.0f : juce::Decibels::decibelsToGain (bs.gainDb.load(), -60.0f);
        applyGainSmooth (bb, n, bs.smoothGain, g);
        busSound[b].process (bb, n);
        if (b == BusA1 || b == BusA2)   // Accessibility (one ear / mono): only what you hear - B1 / B2 (Discord, games) never
            ears.process (b == BusA1 ? 0 : 1, bb.getWritePointer (0), bb.getWritePointer (1), n, sr);
        bs.meter.feed (bb, n);
    }

    autoGainPrev = autoGain;
    measureLoudness (busBuf[BusB1], n);

    // ---- CLIP THAT: B1 (you, as Discord hears it) and your Discord strip (friends) into the replay rings. A memcpy, nothing else.
    {
        const int fs = clip.friendsResolved.load();
        const bool friends = fs >= 0 && fs < NumStrips && ! strips[fs].route[BusB1].load();   // already in B1 if it's routed there
        clip.push (busBuf[BusB1].getReadPointer (0), busBuf[BusB1].getReadPointer (1),
                   friends ? stripBuf[fs].getReadPointer (0) : nullptr, friends ? stripBuf[fs].getReadPointer (1) : nullptr, n);
    }

    // ---- toolbar REC: the chosen source, written on the recorder's own thread
    if (recorder.isRecording())
    {
        const int src = recordSource.load();
        for (int c = 0; c < 2; ++c)
        {
            if (src == 3) recMix.copyFrom (c, 0, busBuf[BusB1], c, 0, n);
            else if (src == 4) recMix.copyFrom (c, 0, labBuf, c, 0, n);   // the Play Area on its own
            else
            {
                if (src == 1) recMix.clear (c, 0, n); else recMix.copyFrom (c, 0, recMic, c, 0, n);
                if (src >= 1) recMix.addFrom (c, 0, recSounds, c, 0, n);
            }
        }
        recorder.write (recMix, n);
    }

    // ---- round-trip probe: while measuring, only a click on A1 goes out (Discord / games hear nothing)
    if (const int ph = rtPhase.load(); ph != 0)
    {
        for (auto& bb : busBuf) bb.clear (0, n);
        if (ph == 1)
        {
            for (int i = 0; i < juce::jmin (n, 24); ++i)
            {
                const float v = 0.8f * (1.0f - i / 24.0f);
                busBuf[BusA1].setSample (0, i, v); busBuf[BusA1].setSample (1, i, v);
            }
            rtEmitAt = sampleClock.load();
            rtPhase = 2;
        }
    }

    // ---- device just started: hold silent, then a smooth (raised-cosine) fade in on every bus
    if (startHold > 0 || startFade > 0)
    {
        for (int i = 0; i < n; ++i)
        {
            float g = 0.0f;
            if (startHold > 0) --startHold;
            else if (startFade > 0)
            {
                const float x = 1.0f - (float) startFade / (float) startFadeLen;
                g = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * x);
                --startFade;
            }
            else g = 1.0f;
            for (auto& bb : busBuf) { bb.getWritePointer (0)[i] *= g; bb.getWritePointer (1)[i] *= g; }
        }
    }

    // ---- about to close: fade out, then silence until the device stops
    if (outMuted.load() || stopFade.load() > 0)
    {
        int left = stopFade.load();
        for (int i = 0; i < n; ++i)
        {
            float g = 0.0f;
            if (left > 0)
            {
                const float x = (float) left / (float) juce::jmax (1, stopFadeLen);
                g = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * x);
                --left;
            }
            for (auto& bb : busBuf) { bb.getWritePointer (0)[i] *= g; bb.getWritePointer (1)[i] *= g; }
        }
        stopFade = left;
        if (left == 0) outMuted = true;
    }

    // ---- outputs (main device carries B1 with WASAPI, A1 with ASIO)
    const int mainBus = asioActive.load() ? BusA1 : BusB1;
    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr)
        {
            if (c < 2) juce::FloatVectorOperations::copy (out[c], busBuf[mainBus].getReadPointer (c), n);
            else juce::FloatVectorOperations::clear (out[c], n);
        }

    if (outA1.isOpen()) outA1.getFifo().push (busBuf[BusA1].getReadPointer (0), busBuf[BusA1].getReadPointer (1), n);
    if (outB1.isOpen()) outB1.getFifo().push (busBuf[BusB1].getReadPointer (0), busBuf[BusB1].getReadPointer (1), n);
    if (outA2.isOpen()) outA2.getFifo().push (busBuf[BusA2].getReadPointer (0), busBuf[BusA2].getReadPointer (1), n);
    if (outB2.isOpen()) outB2.getFifo().push (busBuf[BusB2].getReadPointer (0), busBuf[BusB2].getReadPointer (1), n);
    sampleClock += n;
}

int Engine::fifoTarget (int bus) const
{
    const SecondaryOutput* o = bus == BusA1 ? &outA1 : bus == BusA2 ? &outA2 : bus == BusB1 ? &outB1 : &outB2;
    return o->isOpen() ? const_cast<SecondaryOutput*> (o)->getFifo().getTarget() : -1;
}

int Engine::fifoFill (int bus) const
{
    const SecondaryOutput* o = bus == BusA1 ? &outA1 : bus == BusA2 ? &outA2 : bus == BusB1 ? &outB1 : &outB2;
    return o->isOpen() ? const_cast<SecondaryOutput*> (o)->getFifo().getFill() : -1;
}

int Engine::mainOutputLatency() const
{
    auto* d = const_cast<juce::AudioDeviceManager&> (deviceManager).getCurrentAudioDevice();
    return d != nullptr ? d->getOutputLatencyInSamples() : 0;
}

int Engine::mainInputLatency() const
{
    auto* d = const_cast<juce::AudioDeviceManager&> (deviceManager).getCurrentAudioDevice();
    return d != nullptr ? d->getInputLatencyInSamples() : 0;
}

void Engine::rebuildHotkeys()
{
    hotkeys.clear();
    for (auto& p : soundboard.pads)
        if (p.hotkey.isSet())
        {
            const int uid = p.uid;
            hotkeys.add (p.hotkey, [this, uid] { soundboard.trigger (uid); if (onHotkeyAction) onHotkeyAction(); });
        }
    hotkeys.add (micMuteKey, [this] { strips[StripMic].mute = ! strips[StripMic].mute.load(); if (onHotkeyAction) onHotkeyAction(); });
    hotkeys.add (stopAllKey, [this] { soundboard.stopAll(); if (onHotkeyAction) onHotkeyAction(); });
    pttDown = ptmDown = false;
    hotkeys.addHold (pttKey, [this] (bool d) { pttDown = d; updateMicGate(); if (onHotkeyAction) onHotkeyAction(); });
    hotkeys.addHold (ptmKey, [this] (bool d) { ptmDown = d; updateMicGate(); if (onHotkeyAction) onHotkeyAction(); });
    hotkeys.add (panicKey, [this] { if (onPanic) onPanic(); else panic(); });
    hotkeys.add (clip.key, [this] { clipNow(); });
    for (auto& sc : scenes.scenes) { const int id = sc.id; hotkeys.add (sc.key, [this, id] { scenes.recall (id); }); }
    for (int f = 0; f < QuickFx::NumEffects; ++f)   // QUICK FX toggles (global, like mic mute)
        hotkeys.add (quick.keys[f], [this, f] { quick.toggle (f); markDirty(); actions.markUi (Actions::Registry::DirtyMixer); if (onHotkeyAction) onHotkeyAction(); });
    hotkeys.add (quick.allOffKey, [this] { quick.allOff(); markDirty(); actions.markUi (Actions::Registry::DirtyMixer); if (onHotkeyAction) onHotkeyAction(); });
    updateMicGate();
}

void Engine::clipNow()
{
    if (onClipRequest) { onClipRequest(); return; }
    clip.saveAsync (Playlist::recordingsFolder(), {});
}

void Engine::stealHotkey (const Hotkey& k)
{
    if (! k.isSet()) return;
    for (auto& p : soundboard.pads) if (p.hotkey == k) p.hotkey = {};
    for (auto* h : { &micMuteKey, &stopAllKey, &pttKey, &ptmKey, &panicKey, &clip.key }) if (*h == k) *h = {};
    for (auto& sc : scenes.scenes) if (sc.key == k) sc.key = {};
    for (auto& q : quick.keys) if (q == k) q = {};
    if (quick.allOffKey == k) quick.allOffKey = {};
}

void Engine::panic()
{
    soundboard.stopAll();
    soundboard.stopPreview();
    lab.stopAll();
    strips[StripMic].mute = true;
    markDirty();
}

float Engine::updateDuck (const juce::AudioBuffer<float>& mic, int n)
{
    if (! duck.on.load()) { duck.gainDb = 0.0f; duck.holdLeft = 0; duck.nowDb = 0.0f; return 1.0f; }
    const double sr = juce::jmax (8000.0, currentRate());
    const float pk = juce::jmax (mic.getMagnitude (0, 0, n), mic.getNumChannels() > 1 ? mic.getMagnitude (1, 0, n) : 0.0f);
    const bool talking = juce::Decibels::gainToDecibels (pk, -100.0f) > duck.thresholdDb.load();
    duck.holdLeft = talking ? (int) (sr * 0.25) : juce::jmax (0, duck.holdLeft - n);   // hold between words: no pumping
    const float want = (talking || duck.holdLeft > 0) ? duck.depthDb.load() : 0.0f;
    const float ms = want < duck.gainDb ? duck.attackMs.load() : duck.releaseMs.load();
    const float k = 1.0f - std::exp (-(float) n / (float) (sr * juce::jmax (1.0f, ms) * 0.001));
    duck.gainDb += (want - duck.gainDb) * k;
    duck.nowDb = duck.gainDb;
    return juce::Decibels::decibelsToGain (duck.gainDb);
}

//==============================================================================
static juce::File findVst3ByName (const juce::String& name)
{
    if (name.isEmpty()) return {};
    juce::File root ("C:\\Program Files\\Common Files\\VST3");
    juce::File best;
    for (const auto& e : juce::RangedDirectoryIterator (root, true, "*.vst3", juce::File::findFilesAndDirectories))
    {
        auto f = e.getFile();
        if (f.getFullPathName().containsIgnoreCase (".vst3\\")) continue;
        auto stem = f.getFileNameWithoutExtension();
        if (stem.equalsIgnoreCase (name) || stem.removeCharacters (" _-").equalsIgnoreCase (name.removeCharacters (" _-")))
            return f;
        if (best == juce::File() && stem.containsIgnoreCase (name)) best = f;
    }
    return best;
}

static bool is64BitDll (const juce::File& f)
{
    juce::FileInputStream in (f);
    if (! in.openedOk()) return false;
    char mz[2]; in.read (mz, 2);
    if (mz[0] != 'M' || mz[1] != 'Z') return false;
    in.setPosition (0x3c);
    const int peOff = in.readInt();
    in.setPosition (peOff + 4);
    const auto machine = (juce::uint16) in.readShort();
    return machine == 0x8664;
}

std::shared_ptr<FxSlot> Engine::slotFromFl (const FlpImport::Slot& s, FxChain& chain, juce::StringArray& notes, FlpImport::Outcome* outcome)
{
    const juce::String state = s.enabled ? "on" : "off";
    FlpImport::Outcome dummy;
    auto& out = outcome != nullptr ? *outcome : dummy;
    out = FlpImport::Outcome::Skipped;

    if (s.internalName == "VoxDeck Gain")
    {
        auto slot = chain.makeGainSlot (s.gainDb);
        slot->name = s.insert == 0 ? "Master fader (FL)" : "Insert " + juce::String (s.insert) + " fader (FL)";
        notes.add (slot->name + ": " + (s.gainDb >= 0 ? "+" : "") + juce::String (s.gainDb, 1) + " dB, same level as in FL");
        out = FlpImport::Outcome::Gain;
        return slot;
    }
    if (s.internalName == "Effector")
    {
        // FL's Effector data can't be mapped reliably (a wrong guess turned the voice into a stutter),
        // so it comes in switched off and neutral: Distort, 0% wet. Turn it on and set it by ear.
        auto slot = chain.makeEffectorSlot();
        if (auto* fx = dynamic_cast<EffectorLite*> (slot->proc.get()))
        {
            fx->mode->setValueNotifyingHost (fx->mode->convertTo0to1 (0.0f));
            fx->mix->setValueNotifyingHost (0.0f);
        }
        slot->enabled = false;
        slot->mix = s.mix;
        // the real Effector's settings ride along untouched, so they're there when FL's own plugins can be hosted
        slot->flName = s.internalName; slot->flState = s.nativeData; slot->flEnabled = s.enabled;
        notes.add ("Effector (was " + state + " in FL): added switched OFF - FL Effector settings can't be read reliably; turn it on and set it by ear (FL's own settings kept with it)");
        out = FlpImport::Outcome::EffectorOff;
        return slot;
    }
    if (s.internalName != "Fruity Wrapper")
    {
        // FL Studio's own plugins (Parametric EQ, Soundgoodizer, PanOMatic, Edison ...) can't run in VoxDeck:
        // keep each one as a bypassed placeholder holding its exact FL state, in its place in the chain
        auto slot = FxChain::makeFlNativeSlot (s.internalName, s.nativeData, s.enabled);
        slot->mix = s.mix;
        notes.add (s.internalName + " (" + state + " in FL): FL Studio's own plugin - kept as a bypassed \"needs FL Studio\" slot with its FL settings");
        return slot;
    }

    juce::File file (s.vstPath);
    juce::String name = s.vstName;
    bool substituted = false;

    if (! s.isVst3)
    {
        if (file.existsAsFile() && (is64BitDll (file) || Bridge::canBridge (file.getFullPathName())))   // 32-bit: through the bridge
        {
            // load the exact VST2 that FL used - its settings chunk can be restored byte-for-byte
        }
        else if (auto alt = findVst3ByName (name); alt.exists())
        {
            file = alt; substituted = true;
        }
        else if (name.containsIgnoreCase ("Auto-Tune")
                 && juce::File ("C:\\Program Files\\Common Files\\VST3\\Antares\\Auto-Tune Pro.vst3").exists())
        {
            file = juce::File ("C:\\Program Files\\Common Files\\VST3\\Antares\\Auto-Tune Pro.vst3");
            substituted = true;
            notes.add (name + " (" + state + "): 32-bit only, replaced with Auto-Tune Pro - set your key/retune speed again");
            name = "Auto-Tune Pro";
        }
        else
        {
            notes.add (name + " (" + state + "): can't load (missing or 32-bit), skipped");
            return nullptr;
        }
    }
    if (! file.exists()) file = findVst3ByName (name);
    if (! file.exists()) { notes.add (name + ": plugin file not found, skipped"); return nullptr; }

    auto descs = PluginHost::get().describe (file.getFullPathName());
    if (descs.isEmpty()) { notes.add (name + ": couldn't open " + file.getFullPathName()); return nullptr; }
    juce::PluginDescription d = descs[0];
    for (auto& x : descs) if (x.name.equalsIgnoreCase (name)) d = x;

    juce::String err;
    auto slot = chain.makePluginSlot (d, err);
    slot->enabled = s.enabled; slot->mix = s.mix;
    if (slot->proc == nullptr) { notes.add (name + ": " + slot->loadError); out = FlpImport::Outcome::LoadFailed; return slot; }

    if (s.isVst3 && s.vst3Component.getSize() > 0)
    {
        juce::XmlElement st ("VST3PluginState");
        st.createNewChildElement ("IComponent")->addTextElement (s.vst3Component.toBase64Encoding());
        if (s.vst3Controller.getSize() > 0)
            st.createNewChildElement ("IEditController")->addTextElement (s.vst3Controller.toBase64Encoding());
        juce::MemoryBlock mb;
        juce::AudioProcessor::copyXmlToBinary (st, mb);
        slot->proc->setStateInformation (mb.getData(), (int) mb.getSize());
        notes.add (name + " (" + state + "): exact settings imported");
        out = FlpImport::Outcome::Exact;
    }
    else if (! s.isVst3 && ! substituted && FlpImport::applyVst2Chunk (*slot->proc, s.vst2Blob))
    {
        notes.add (name + " (" + state + "): exact settings imported (VST2)");
        out = FlpImport::Outcome::Exact;
    }
    else if (substituted)
    {
        notes.add (name + " (" + state + "): loaded the VST3 version with default settings - set it once");
        out = FlpImport::Outcome::Substituted;
    }
    else
    {
        notes.add (name + " (" + state + "): loaded with default settings");
        out = FlpImport::Outcome::Defaults;
    }
    slot->name = name;
    return slot;
}

juce::StringArray Engine::importFlp (const FlpImport::Project& P, bool chains, bool sounds)
{
    juce::StringArray notes;
    if (chains)
    {
        micChain.clear();
        for (auto& s : P.micChain)
            if (auto slot = slotFromFl (s, micChain, notes)) micChain.add (slot);
        soundsChain.clear();
        if (P.soundsInsert > 0)
        {
            notes.add ("--- Sounds FX (FL insert " + juce::String (P.soundsInsert) + ")");
            for (auto& s : P.soundsChain)
                if (auto slot = slotFromFl (s, soundsChain, notes)) soundsChain.add (slot);
        }
    }
    if (sounds)
    {
        soundboard.stopAll();
        soundboard.pads.clear();
        int missing = 0;
        for (auto& s : P.samples)
        {
            if (s.rawPath.isEmpty()) continue;
            Pad p;
            p.name = s.name;
            p.file = s.file;
            p.gain = s.gain;
            p.bypassFx = false;   // the Sounds FX insert covers the whole SOUNDS strip
            auto c = s.colour;
            p.colour = (c.getBrightness() < 0.12f || c.getSaturation() < 0.08f) ? juce::Colour (0xff3a4252) : c.withMultipliedBrightness (0.8f);
            p.group = s.found ? juce::String() : "Missing";
            if (! s.found) ++missing;
            p.uid = soundboard.nextUid++;
            soundboard.pads.push_back (p);
        }
        notes.add (juce::String ((int) soundboard.pads.size()) + " sounds imported" + (missing > 0 ? ", " + juce::String (missing) + " files not found (grouped as Missing)" : juce::String()));
        if (soundboard.onChange) soundboard.onChange();
    }
    markDirty();
    // switched-off plugins from the FL project: keep their state, free their memory until they're switched on
    for (auto* ch : { &micChain, &soundsChain })
        for (int i = 0; i < ch->size(); ++i) if (auto s = ch->get (i)) if (! s->enabled.load()) ch->setPowered (s, false);
    return notes;
}

//==============================================================================
juce::File Engine::sessionFile() const
{
    if (sessionOverride != juce::File()) return sessionOverride;
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("session.xml");
}

void Engine::saveAll()
{
    for (auto* ch : { &micChain, &soundsChain })
        for (int i = 0; i < ch->size(); ++i) if (auto s = ch->get (i)) s->stateDirty = true;
    save (true);
}

void Engine::save (bool synchronous)
{
    auto xp = buildSession();
    auto f = sessionFile();
    dirty = false;
    // blobs nobody points at any more (a placeholder removed, a chain replaced) go, at most every 10 minutes
    if (synchronous || juce::Time::getMillisecondCounter() - lastBlobGcMs > 10u * 60u * 1000u)
    {
        lastBlobGcMs = juce::Time::getMillisecondCounter();
        juce::Array<juce::File> backups;
        backups.add (f.getSiblingFile ("session.bak.xml"));
        for (auto& b : f.getParentDirectory().findChildFiles (juce::File::findFiles, false, "session.before-*.xml")) backups.add (b);
        FlBlobs::collectGarbage (backups);
    }
    auto write = [f, text = xp->toString()]
    {
        f.getParentDirectory().createDirectory();
        // keep the previous good session as a backup (at most once a minute): crash recovery falls back to it
        auto bak = f.getSiblingFile ("session.bak.xml");
        if (f.existsAsFile() && (! bak.existsAsFile() || bak.getLastModificationTime() < juce::Time::getCurrentTime() - juce::RelativeTime::minutes (1)))
            f.copyFileTo (bak);
        auto tmp = f.getSiblingFile ("session.tmp");
        if (tmp.replaceWithText (text)) tmp.moveFileTo (f);
    };
    if (synchronous) { sessionWriter.removeAllJobs (false, 2000); write(); }
    else { sessionWriter.removeAllJobs (false, 0); sessionWriter.addJob (std::move (write)); }   // newest wins; disk I/O off the UI thread
}

std::unique_ptr<juce::XmlElement> Engine::buildSession()
{
    FlBlobs::folder = sessionFile().getSiblingFile ("blobs");
    FlBlobs::beginSession();
    Storage::setSessionDir (sessionFile().getParentDirectory());
    auto xp = std::make_unique<juce::XmlElement> ("VoxDeck");
    auto& x = *xp;
    x.setAttribute ("layout", 2);   // 2 = MIC, SOUNDS, APP1-3, AUX strip ids
    auto* d = x.createNewChildElement ("Devices");
    d->setAttribute ("type", devices.type);
    d->setAttribute ("mic", devices.micIn);
    d->setAttribute ("asio", devices.asioDriver);
    d->setAttribute ("micChannels", devices.micChannels);
    d->setAttribute ("micInA", devices.micInA); d->setAttribute ("micInAName", devices.micInAName);
    d->setAttribute ("micInB", devices.micInB); d->setAttribute ("micInBName", devices.micInBName);
    d->setAttribute ("outPair", devices.outPair); d->setAttribute ("outPairName", devices.outPairName);
    d->setAttribute ("b1", devices.b1Out);
    d->setAttribute ("a1", devices.a1Out);
    d->setAttribute ("a2", devices.a2Out);
    d->setAttribute ("b2", devices.b2Out);
    d->setAttribute ("aux", devices.auxIn);
    for (int a = 0; a < NumApps; ++a)
    {
        auto* e = d->createNewChildElement ("App");
        e->setAttribute ("index", a);
        e->setAttribute ("label", devices.apps[a].label);
        e->setAttribute ("device", devices.apps[a].device);
        e->setAttribute ("on", devices.apps[a].on);
        saveAppSource (a, *e);
    }
    d->setAttribute ("rate", devices.sampleRate);
    d->setAttribute ("buffer", devices.bufferSize);
    if (devices.safeMode) d->setAttribute ("safe", true);

    auto* m = x.createNewChildElement ("Mixer");
    for (int s = 0; s < NumStrips; ++s)
    {
        auto* e = m->createNewChildElement ("Strip");
        e->setAttribute ("id", s);
        e->setAttribute ("gain", (double) strips[s].gainDb.load());
        e->setAttribute ("mute", strips[s].mute.load());
        juce::String r; for (int b = 0; b < NumBuses; ++b) r << (strips[s].route[b].load() ? "1" : "0");
        e->setAttribute ("route", r);
    }
    for (int b = 0; b < NumBuses; ++b)
    {
        auto* e = m->createNewChildElement ("Bus");
        e->setAttribute ("id", b);
        e->setAttribute ("gain", (double) buses[b].gainDb.load());
        e->setAttribute ("mute", buses[b].mute.load());
    }
    m->setAttribute ("monitor", monitorMode.load());
    m->setAttribute ("monitorChosen", monitorChosen);
    m->setAttribute ("micHearDb", (double) micHearDb.load());
    m->addChildElement (quick.toXml (true).release());   // QUICK FX: on / amount / hotkeys
    {
        auto* dk = m->createNewChildElement ("Duck");
        dk->setAttribute ("on", duck.on.load());
        dk->setAttribute ("depth", (double) duck.depthDb.load());
        dk->setAttribute ("threshold", (double) duck.thresholdDb.load());
        dk->setAttribute ("attack", (double) duck.attackMs.load());
        dk->setAttribute ("release", (double) duck.releaseMs.load());
        juce::String t; for (int s = 0; s < NumStrips; ++s) t << (duck.target[s].load() ? "1" : "0");
        dk->setAttribute ("targets", t);
    }
    auto* k = x.createNewChildElement ("Keys");
    k->setAttribute ("micMute", micMuteKey.serialise());
    k->setAttribute ("stopAll", stopAllKey.serialise());
    k->setAttribute ("ptt", pttKey.serialise());
    k->setAttribute ("ptm", ptmKey.serialise());
    k->setAttribute ("panic", panicKey.serialise());

    saveAppVolumes (x);
    x.addChildElement (micChain.toXml ("MicChain").release());
    x.addChildElement (soundsChain.toXml ("SoundsChain").release());
    x.addChildElement (soundboard.toXml().release());
    x.addChildElement (arrangement.toXml().release());
    {
        auto* snd = x.createNewChildElement ("Sound");
        snd->setAttribute ("resampler", playlist.highQuality.load() ? "sinc" : "standard");
        snd->setAttribute ("recFormat", recorder.format.load());
        snd->setAttribute ("recFormatV", 2);   // 2 = the format was saved knowing FLAC is the default
        snd->addChildElement (micPrep.toXml().release());
        for (int b = 0; b < NumBuses; ++b) snd->addChildElement (busSound[b].toXml (b).release());
        snd->addChildElement (ears.toXml().release());   // Accessibility (A1 / A2 in one ear)
    }
    x.addChildElement (clip.toXml().release());
    x.addChildElement (scenes.toXml().release());
    x.addChildElement (safety.toXml().release());
    if (uiState != nullptr) x.addChildElement (new juce::XmlElement (*uiState));
    x.addChildElement (Tips::get().toXml().release());
    for (auto& w : sessionWriters) w (x);
    return xp;
}

bool Engine::load()
{
    auto xp = juce::XmlDocument::parse (sessionFile());
    if (xp == nullptr || ! xp->hasTagName ("VoxDeck"))
    {
        // unreadable (crash mid-write, disk trouble): fall back to the last good backup
        auto bak = sessionFile().getSiblingFile ("session.bak.xml");
        if (! bak.existsAsFile()) return false;
        xp = juce::XmlDocument::parse (bak);
        if (xp == nullptr || ! xp->hasTagName ("VoxDeck")) return false;
        recoveredFromBackup = true;
    }
    return loadFrom (*xp);
}

bool Engine::loadFrom (const juce::XmlElement& root)
{
    FlBlobs::folder = sessionFile().getSiblingFile ("blobs");
    Storage::setSessionDir (sessionFile().getParentDirectory());
    const auto* x = &root;
    if (auto* d = x->getChildByName ("Devices"))
    {
        devices.type = d->getStringAttribute ("type", devices.type);
        devices.micIn = d->getStringAttribute ("mic");
        devices.asioDriver = d->getStringAttribute ("asio");
        devices.micChannels = d->getIntAttribute ("micChannels");
        devices.micInA = juce::jmax (0, d->getIntAttribute ("micInA", 0)); devices.micInAName = d->getStringAttribute ("micInAName");
        devices.micInB = juce::jmax (0, d->getIntAttribute ("micInB", 1)); devices.micInBName = d->getStringAttribute ("micInBName");
        devices.outPair = juce::jmax (0, d->getIntAttribute ("outPair", 0)); devices.outPairName = d->getStringAttribute ("outPairName");
        devices.b1Out = d->getStringAttribute ("b1");
        devices.a1Out = d->getStringAttribute ("a1");
        devices.a2Out = d->getStringAttribute ("a2");
        devices.b2Out = d->getStringAttribute ("b2");
        devices.auxIn = d->getStringAttribute ("aux");
        devices.sampleRate = d->getDoubleAttribute ("rate", 48000.0);
        devices.bufferSize = d->getIntAttribute ("buffer");
        devices.safeMode = d->getBoolAttribute ("safe", false);

        bool hadApps = false;
        for (auto* e : d->getChildWithTagNameIterator ("App"))
        {
            const int a = e->getIntAttribute ("index", -1); if (a < 0 || a >= NumApps) continue;
            devices.apps[a].label = e->getStringAttribute ("label", devices.apps[a].label);
            devices.apps[a].device = e->getStringAttribute ("device");
            devices.apps[a].on = e->getBoolAttribute ("on");
            loadAppSource (a, *e);
            hadApps = true;
        }
        // older sessions had one DESKTOP loopback: it becomes the DESKTOP channel (APP 1)
        if (! hadApps && d->getBoolAttribute ("desktopOn"))
            devices.apps[0] = { "DESKTOP", d->getStringAttribute ("desktop"), true };
    }
    for (int a = 0; a < NumApps; ++a) strips[StripApp1 + a].label = devices.apps[a].label;
    loadAppVolumes (*x);
    if (auto* snd = x->getChildByName ("Sound"))   // newer sessions only; older ones keep everything off
    {
        playlist.highQuality = snd->getStringAttribute ("resampler") == "sinc";
        // sessions from before FLAC was the default saved WAV 24-bit (1) without anyone choosing it: they move to FLAC
        const int savedFmt = juce::jlimit (0, 4, snd->getIntAttribute ("recFormat", Playlist::kDefaultRecFormat));
        recorder.format = (snd->getIntAttribute ("recFormatV", 1) < 2 && savedFmt == Playlist::RecWav24) ? Playlist::kDefaultRecFormat : savedFmt;
        micPrep.fromXml (snd->getChildByName ("MicPrep"));
        for (auto* e : snd->getChildWithTagNameIterator ("BusSound"))
        {
            const int b = e->getIntAttribute ("bus", -1);
            if (b >= 0 && b < NumBuses) busSound[b].fromXml (e);
        }
        ears.fromXml (snd->getChildByName ("Accessibility"));   // absent (older session): stays as it is (off)
    }
    lastB2Out = devices.b2Out;

    if (auto* m = x->getChildByName ("Mixer"))
    {
        // you hear your processed voice, like Discord does: the full chain unless you picked another monitor yourself
        monitorChosen = m->getBoolAttribute ("monitorChosen", false);
        monitorMode = monitorChosen ? juce::jlimit (0, 2, m->getIntAttribute ("monitor", 0)) : 0;
        micHearDb = (float) juce::jlimit (-24.0, 24.0, m->getDoubleAttribute ("micHearDb", 0.0));
        if (auto* q = m->getChildByName ("QuickFx")) quick.fromXml (q, true);
        else quick.allOff();   // older sessions / imports: no QUICK FX
        if (auto* dk = m->getChildByName ("Duck"))
        {
            duck.on = dk->getBoolAttribute ("on", false);
            duck.depthDb = (float) juce::jlimit (-40.0, 0.0, dk->getDoubleAttribute ("depth", -12.0));
            duck.thresholdDb = (float) juce::jlimit (-80.0, 0.0, dk->getDoubleAttribute ("threshold", -40.0));
            duck.attackMs = (float) juce::jlimit (1.0, 500.0, dk->getDoubleAttribute ("attack", 20.0));
            duck.releaseMs = (float) juce::jlimit (20.0, 5000.0, dk->getDoubleAttribute ("release", 500.0));
            const auto t = dk->getStringAttribute ("targets");
            for (int s = 0; s < NumStrips && s < t.length(); ++s) duck.target[s] = t[s] == '1';
        }
        const bool newLayout = x->getIntAttribute ("layout", 1) >= 2;
        for (auto* e : m->getChildWithTagNameIterator ("Strip"))
        {
            int s = e->getIntAttribute ("id", -1);
            if (! newLayout)   // old ids: 0 mic, 1 sounds, 2 desktop, 3 aux
            {
                if (s == 2) s = StripApp1;   // DESKTOP channel
                else if (s == 3) s = StripAux;
                else if (s > 3) s = -1;
            }
            if (s < 0 || s >= NumStrips) continue;
            strips[s].gainDb = (float) e->getDoubleAttribute ("gain");
            strips[s].mute = e->getBoolAttribute ("mute");
            auto r = e->getStringAttribute ("route");
            for (int b = 0; b < NumBuses && b < r.length(); ++b) strips[s].route[b] = r[b] == '1';
        }
        for (auto* e : m->getChildWithTagNameIterator ("Bus"))
        {
            const int b = e->getIntAttribute ("id", -1); if (b < 0 || b >= NumBuses) continue;
            buses[b].gainDb = (float) e->getDoubleAttribute ("gain");
            buses[b].mute = e->getBoolAttribute ("mute");
            if (b == BusB2 && e->hasAttribute ("gain")) b2GainSaved = true;
        }
    }
    if (auto* k = x->getChildByName ("Keys"))
    {
        micMuteKey = Hotkey::parse (k->getStringAttribute ("micMute"));
        stopAllKey = Hotkey::parse (k->getStringAttribute ("stopAll"));
        pttKey = Hotkey::parse (k->getStringAttribute ("ptt"));
        ptmKey = Hotkey::parse (k->getStringAttribute ("ptm"));
        panicKey = Hotkey::parse (k->getStringAttribute ("panic"));
    }
    if (auto* c = x->getChildByName ("MicChain")) micChain.fromXml (*c);
    if (auto* c = x->getChildByName ("SoundsChain")) soundsChain.fromXml (*c);
    if (auto* sb = x->getChildByName ("Soundboard")) soundboard.fromXml (*sb);
    if (auto* pl = x->getChildByName ("Playlist")) { arrangement.fromXml (*pl); playlist.sync (arrangement); }
    clip.fromXml (x->getChildByName ("Clip"));
    safety.fromXml (x->getChildByName ("Safety"));
    scenes.fromXml (x->getChildByName ("Scenes"));
    if (auto* ui = x->getChildByName ("UI")) uiState = std::make_unique<juce::XmlElement> (*ui);
    Tips::get().fromXml (x->getChildByName ("Tips"));
    for (auto& r : sessionReaders) r (*x);
    rebuildHotkeys();
    dirty = false;
    return true;
}

void Engine::timerCallback()
{
    checkDevice();
    if (++statusTick % 5 == 0) writeStatus();
    // only when something changed, and only once it's been quiet for 3 s (no periodic saves, no hitches)
    if (FxSlot::anyStateChanged.exchange (false)) markDirty();
    if (dirty.load() && juce::Time::getMillisecondCounter() - dirtyAtMs.load() > 3000) save();
    judgeMicSides();
}

// ---- ONE-SIDED MIC (see Engine.h: micOneSided / setMicMono)
int Engine::oneSidedFrom (double energyL, double energyR, int samples)
{
    if (samples <= 0) return -2;
    const auto dbOf = [samples] (double e) { return juce::Decibels::gainToDecibels ((float) std::sqrt (juce::jmax (0.0, e) / (double) samples), -150.0f); };
    const float l = dbOf (energyL), r = dbOf (energyR);
    const float loud = juce::jmax (l, r), quiet = juce::jmin (l, r);
    if (loud < -55.0f) return -2;                                   // nobody talking (speech averages well above this)
    if (quiet < -70.0f || loud - quiet >= 30.0f) return l >= r ? 0 : 1;   // the other side is empty (a bare instrument jack)
    return -1;                                                      // both sides carry signal: a real stereo source
}

void Engine::judgeMicSides()
{
    auto& m = micSides;
    const int seq = m.winSeq.load();
    const int pair = devices.micInA * 4096 + devices.micInB;
    auto restart = [&] { m.streak = 0; m.streakSide = -1; micSide = -1; };
    if (devices.micChannels != 2 || pair != m.lastPair) { restart(); m.lastSeq = seq; m.lastPair = pair; return; }
    if (seq == m.lastSeq) return;                                   // no new window (no device, or < 1 s since the last)
    m.lastSeq = seq;
    const int v = oneSidedFrom (m.winL.load(), m.winR.load(), m.winN.load());
    if (v == -2) return;                                            // a silent second: keep whatever we had
    if (v < 0) { restart(); return; }
    if (v != m.streakSide) { m.streakSide = v; m.streak = 0; }
    if (++m.streak >= micSideWindows) micSide = v;
}

void Engine::setMicMono (int side)
{
    devices.micChannels = side == 1 ? 1 : 0;   // the callback reads it live: mono from that input on the next block
    micSides.streak = 0; micSides.streakSide = -1; micSide = -1;
    markDirty();
}

Engine::Latency Engine::latency()
{
    Latency L;
    const double sr = juce::jmax (1.0, rate.load());
    const int bs = block.load();
    double fx = 0;
    for (int i = 0; i < micChain.size(); ++i)
        if (auto s = micChain.get (i)) if (s->enabled.load() && s->proc != nullptr) fx += s->proc->getLatencySamples();
    const double quickLat = quickMic.pitchLatencySamples();   // QUICK FX PITCH (12 / 22 ms) while it's on
    fx += quickLat;
    double inLat = mainInputLatency(), outLat = mainOutputLatency();
    // drivers that report nothing (or nonsense): assume about a buffer each way and say it's an estimate
    L.estimated = deviceManager.getCurrentAudioDevice() != nullptr && latencyLooksOdd ((int) inLat, (int) outLat, sr);
    if (L.estimated) { inLat = bs; outLat = bs; }
    // mic -> processed block -> output device buffer (+ bridge if that bus is bridged)
    const double direct = inLat + bs + outLat + fx;
    const auto bridged = [&] (int bus) { const int t = fifoTarget (bus); return t > 0 ? inLat + bs + t + bs + fx : direct; };
    L.micToB1 = (asioActive.load() ? bridged (BusB1) : direct) * 1000.0 / sr;
    {
        // the A1 monitor may skip the lookahead (zero-latency FX) or the whole chain (dry)
        const double fxA1 = monitorMode.load() == 0 ? fx : monitorMode.load() == 1 ? quickLat : 0.0;
        const double directA1 = inLat + bs + outLat + fxA1;
        const int t = fifoTarget (BusA1);
        L.micToA1 = (asioActive.load() ? directA1 : (t > 0 ? inLat + bs + t + bs + fxA1 : directA1)) * 1000.0 / sr;
    }
    L.fxChain = fx * 1000.0 / sr;
    L.block = bs * 1000.0 / sr;
    L.driver = (inLat + outLat) * 1000.0 / sr;
    L.bridgeB1 = asioActive.load() ? fifoTarget (BusB1) * 1000.0 / sr : 0.0;
    for (int i = 0; i < micChain.size(); ++i)
        if (auto s = micChain.get (i)) if (s->enabled.load() && s->proc != nullptr)
        {
            const double ms = s->proc->getLatencySamples() * 1000.0 / sr;
            if (ms > L.worstPluginMs) { L.worstPluginMs = ms; L.worstPlugin = s->name; }
        }
    if (quickLat * 1000.0 / sr > L.worstPluginMs) { L.worstPluginMs = quickLat * 1000.0 / sr; L.worstPlugin = "QUICK FX: PITCH"; }
    return L;
}