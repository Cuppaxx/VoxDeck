#include "WinFrame.h"
#include "FxChain.h"
#include "EffectorLite.h"
#include "VoiceFx.h"
#include "VxCore.h"
#include "Style.h"
#include "Bridge.h"

PluginHost& PluginHost::get()
{
    static PluginHost h;
    return h;
}

PluginHost::PluginHost()
{
    formats.addDefaultFormats();
}

juce::Array<juce::PluginDescription> PluginHost::describe (const juce::String& path)
{
    auto it = cache.find (path);
    if (it != cache.end()) return it->second;
    if (Bridge::isX86Plugin (path))
    {
        // a 64-bit process can't open a 32-bit DLL: the bridge looks inside it
        juce::String err;
        auto out = Bridge::describe (path, Bridge::Arch::x86, err);
        if (! out.isEmpty()) cache[path] = out;
        return out;
    }

    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : formats.getFormats())
        if (f->fileMightContainThisPluginType (path))
            f->findAllTypesForFile (found, path);

    juce::Array<juce::PluginDescription> out;
    for (auto* d : found) out.add (*d);
    if (! out.isEmpty()) cache[path] = out;
    return out;
}

std::unique_ptr<juce::AudioPluginInstance> PluginHost::create (const juce::PluginDescription& d, double sr, int bs, juce::String& err)
{
    auto inst = Bridge::needsBridge (d) ? Bridge::create (d, sr, bs, err, Bridge::Arch::x86)   // 32-bit: own process
                                        : formats.createPluginInstance (d, sr, bs, err);
    if (inst == nullptr) err = explainLoadError (d, err);
    return inst;
}

// What a failed load means, in words a person can act on (UAD hardware / licence, iLok, a moved file...).
juce::String PluginHost::explainLoadError (const juce::PluginDescription& d, const juce::String& raw)
{
    juce::String why = raw.isEmpty() ? juce::String ("The plugin didn't load.") : raw;
    const juce::File f (d.fileOrIdentifier);
    const auto all = (d.manufacturerName + " " + d.name + " " + d.fileOrIdentifier + " " + raw).toLowerCase();
    if (d.fileOrIdentifier.isNotEmpty() && juce::File::isAbsolutePath (d.fileOrIdentifier) && ! f.exists())
        return "The plugin file isn't there any more:\n" + d.fileOrIdentifier + "\nReinstall it, or remove this slot.";
    if (all.contains ("universal audio") || d.name.startsWithIgnoreCase ("UAD") || all.contains ("uad-2") || all.contains ("uad spark"))
        return why + "\n\nUAD plugins need the UA software (UA Connect / UAD Console) running and a UAD device connected "
                     "(Apollo, Satellite, Arrow...), or a UAD Spark / Native licence on this PC. Start UA Connect, then switch this slot off and on.";
    if (all.contains ("licen") || all.contains ("authori") || all.contains ("ilok") || all.contains ("activat") || all.contains ("trial"))
        return why + "\n\nIt says it isn't licensed on this PC: activate it in its own app (or iLok License Manager), then switch this slot off and on.";
    return why;
}

static std::unique_ptr<juce::AudioPluginInstance> createForSlot (const juce::PluginDescription& d, bool sandbox, double sr, int bs, juce::String& err)
{
    if (sandbox && ! Bridge::needsBridge (d) && Bridge::hasHelper (Bridge::Arch::x64))
        return Bridge::create (d, sr, bs, err, Bridge::Arch::x64);
    return PluginHost::get().create (d, sr, bs, err);
}

juce::StringArray PluginHost::findPluginFiles()
{
    juce::StringArray out;
    juce::StringArray roots { "C:\\Program Files\\Common Files\\VST3",
                              "C:\\Program Files\\VstPlugins",
                              "C:\\Program Files\\Steinberg\\VstPlugins",
                              "C:\\Program Files\\Common Files\\VST2",
                              "C:\\Program Files\\VST Plugins",
                              // 32-bit plugins (run through VoxDeckBridge32)
                              "C:\\Program Files (x86)\\VstPlugins",
                              "C:\\Program Files (x86)\\Steinberg\\VstPlugins",
                              "C:\\Program Files (x86)\\Common Files\\VST2",
                              "C:\\Program Files (x86)\\VST Plugins",
                              "C:\\Program Files (x86)\\Common Files\\VST3" };
    const bool bridge32 = Bridge::hasHelper (Bridge::Arch::x86);
    for (auto& r : roots)
    {
        juce::File root (r);
        if (! root.isDirectory()) continue;
        for (const auto& e : juce::RangedDirectoryIterator (root, true, "*.vst3;*.dll", juce::File::findFilesAndDirectories))
        {
            auto f = e.getFile();
            if (f.hasFileExtension ("vst3"))
            {
                // a .vst3 bundle folder contains another .vst3 inside Contents; only list the outer one
                if (f.getFullPathName().containsIgnoreCase (".vst3\\Contents")) continue;
                if (! bridge32 && Bridge::isX86Plugin (f.getFullPathName())) continue;
                out.addIfNotAlreadyThere (f.getFullPathName());
            }
            else if (f.hasFileExtension ("dll") && ! f.getFullPathName().containsIgnoreCase (".vst3\\")
                     && ! f.getFullPathName().containsIgnoreCase ("Common Files\\VST3"))
            {
                if (! bridge32 && Bridge::isX86Plugin (f.getFullPathName())) continue;
                out.addIfNotAlreadyThere (f.getFullPathName());
            }
        }
    }
    out.sortNatural();
    return out;
}

//==============================================================================
// A plain smoothed volume stage. Used for FL insert faders and handy as a trim anywhere in a chain.
class GainStage : public juce::AudioProcessor
{
public:
    GainStage()
        : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                           .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        addParameter (gain = new juce::AudioParameterFloat ({ "gain", 1 }, "Gain (dB)", -60.0f, 24.0f, 0.0f));
    }
    const juce::String getName() const override { return "Gain"; }
    void prepareToPlay (double, int) override { current = target(); }
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
    {
        const float t = target();
        for (int c = 0; c < b.getNumChannels(); ++c) b.applyGainRamp (c, 0, b.getNumSamples(), current, t);
        current = t;
    }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& mb) override
    {
        juce::XmlElement x ("Gain"); x.setAttribute ("db", (double) gain->get()); copyXmlToBinary (x, mb);
    }
    void setStateInformation (const void* d, int n) override
    {
        if (auto x = getXmlFromBinary (d, n)) *gain = (float) x->getDoubleAttribute ("db", 0.0);
    }
    juce::AudioParameterFloat* gain;
private:
    float target() const { return juce::Decibels::decibelsToGain (gain->get(), -60.0f); }
    float current = 1.0f;
};

static void setStereo (juce::AudioProcessor& p)
{
    // stereo on the main buses; any other buses (sidechain, aux) keep what the plugin has - the layout has to
    // list every bus the plugin has, or JUCE rejects it (and asserts)
    auto layout = p.getBusesLayout();
    if (! layout.inputBuses.isEmpty()) layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    if (! layout.outputBuses.isEmpty()) layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    if (! p.setBusesLayout (layout))
    {
        // keep whatever the plugin wants; we adapt channel counts at process time
        p.enableAllBuses();
    }
}

void FxChain::preparePlugin (FxSlot& s)
{
    if (s.proc == nullptr) return;
    s.proc->setRateAndBufferSizeDetails (sampleRate, blockSize);
    s.proc->prepareToPlay (sampleRate, blockSize);
    const int ch = juce::jmax (2, s.proc->getTotalNumInputChannels(), s.proc->getTotalNumOutputChannels());
    s.work.setSize (ch, blockSize * 2);
    s.dry.setSize (2, blockSize * 2);
    s.latency = s.proc->getLatencySamples();
}

void FxChain::prepare (double sr, int bs)
{
    const juce::ScopedLock sl (lock);
    sampleRate = sr; blockSize = juce::jmax (32, bs);
    for (auto& s : slots) preparePlugin (*s);
}

void FxChain::process (juce::AudioBuffer<float>& io, int n)
{
    juce::AudioBuffer<float>* none = nullptr;
    processImpl (io, n, none, 0);
}

void FxChain::process (juce::AudioBuffer<float>& io, int n, juce::AudioBuffer<float>& tap, int tapMode)
{
    juce::AudioBuffer<float>* t = &tap;
    processImpl (io, n, t, tapMode);
}

void FxChain::processImpl (juce::AudioBuffer<float>& io, int n, juce::AudioBuffer<float>*& tap, int tapMode)
{
    auto takeTap = [&]
    {
        if (tap == nullptr) return;
        for (int c = 0; c < 2; ++c) tap->copyFrom (c, 0, io, c, 0, n);
        tap = nullptr;   // taken
    };
    if (tapMode == 2) takeTap();
    auto peakIn = juce::jmax (io.getMagnitude (0, 0, n), io.getMagnitude (1, 0, n));
    for (float cur = inPeak.load(); peakIn > cur && ! inPeak.compare_exchange_weak (cur, peakIn);) {}
    auto* obs = observer.load();
    if (obs != nullptr) obs->chainInput (io, n);
    struct OutMeter
    {
        FxChain& ch; juce::AudioBuffer<float>& b; int n;
        ~OutMeter()
        {
            const float p = juce::jmax (b.getMagnitude (0, 0, n), b.getMagnitude (1, 0, n));
            for (float cur = ch.outPeak.load(); p > cur && ! ch.outPeak.compare_exchange_weak (cur, p);) {}
        }
    } outMeter { *this, io, n };

    const juce::ScopedTryLock sl (lock);
    if (! sl.isLocked()) { takeTap(); return; } // chain is being edited: pass audio through untouched

    juce::MidiBuffer midi;
    for (auto& sp : slots)
    {
        auto& s = *sp;
        if (s.proc == nullptr || ! s.enabled.load()) continue;
        if (tapMode == 1 && s.proc->getLatencySamples() > 0) takeTap();   // the monitor skips everything from the first lookahead on
        if (s.work.getNumSamples() < n) continue; // block larger than prepared; skip rather than allocate

        const int ch = s.work.getNumChannels();
        const float mix = s.mix.load();
        for (int c = 0; c < ch; ++c)
            s.work.copyFrom (c, 0, io, juce::jmin (c, 1), 0, n);
        if (mix < 0.999f)
            for (int c = 0; c < 2; ++c) s.dry.copyFrom (c, 0, io, c, 0, n);

        juce::AudioBuffer<float> view (s.work.getArrayOfWritePointers(), ch, n);
        const auto t0 = juce::Time::getHighResolutionTicks();
        s.proc->processBlock (view, midi);
        {
            // how much of this block's time budget the plugin took (for the FX panel's warning LED)
            const double used = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
            const float frac = (float) (used / juce::jmax (1.0e-6, n / sampleRate));
            for (float cur = s.load.load(); frac > cur && ! s.load.compare_exchange_weak (cur, frac);) {}
        }
        midi.clear();

        const int outCh = s.proc->getTotalNumOutputChannels();
        for (int c = 0; c < 2; ++c)
            io.copyFrom (c, 0, view, juce::jmin (c, juce::jmax (0, outCh - 1)), 0, n);

        if (mix < 0.999f)
            for (int c = 0; c < 2; ++c)
            {
                io.applyGain (c, 0, n, mix);
                io.addFrom (c, 0, s.dry, c, 0, n, 1.0f - mix);
            }
    }
    if (obs != nullptr) obs->chainOutput (io, n);
    takeTap();   // no lookahead anywhere: the monitor gets the whole chain
}

int FxChain::activeCount() const
{
    // message thread only (where slots are edited): no lock, so the audio thread's try-lock never fails because of the UI
    int k = 0;
    for (auto& s : slots) if (s->proc != nullptr && s->enabled.load()) ++k;
    return k;
}

struct FxSlot::Watcher : juce::AudioProcessorListener
{
    explicit Watcher (FxSlot& s) : slot (s) {}
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { slot.stateDirty = true; FxSlot::anyStateChanged = true; }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
    {
        if (d.programChanged || d.parameterInfoChanged || d.nonParameterStateChanged) { slot.stateDirty = true; FxSlot::anyStateChanged = true; }
    }
    FxSlot& slot;
};

void FxSlot::watch()
{
    if (proc == nullptr || watcher != nullptr) return;
    watcher = std::make_unique<Watcher> (*this);
    proc->addListener (watcher.get());
}

void FxSlot::unwatch()
{
    if (proc != nullptr && watcher != nullptr) proc->removeListener (watcher.get());
    watcher.reset();
}

FxSlot::~FxSlot()
{
    if (proc != nullptr && watcher != nullptr) proc->removeListener (watcher.get());
}

static bool isLatencyParam (const juce::String& name)
{
    const auto s = name.trim().toLowerCase();
    return s.contains ("lookahead") || s.contains ("look-ahead") || s.contains ("look ahead") || s.contains ("oversampl") || s == "latency";
}

int FxChain::setLowLatency (bool on)
{
    lowLatency = on;
    int changed = 0;
    for (auto& s : slots)
    {
        if (s->proc == nullptr) continue;
        auto& params = s->proc->getParameters();
        if (on)
        {
            for (int i = 0; i < params.size(); ++i)
                if (auto* p = params[i]; p != nullptr && isLatencyParam (p->getName (64)) && p->getValue() > 0.0f)
                {
                    s->llSaved[i] = p->getValue();
                    p->beginChangeGesture(); p->setValueNotifyingHost (0.0f); p->endChangeGesture();
                    ++changed;
                }
        }
        else
        {
            for (auto& [i, v] : s->llSaved)
                if (i < params.size()) { auto* p = params[i]; p->beginChangeGesture(); p->setValueNotifyingHost (v); p->endChangeGesture(); ++changed; }
            s->llSaved.clear();
        }
        s->stateDirty = true;
    }
    FxSlot::anyStateChanged = true;
    if (onChange) onChange();
    return changed;
}

void FxChain::setPowered (const std::shared_ptr<FxSlot>& s, bool on)
{
    if (s == nullptr) return;
    s->heldBySafeStart = false;   // the user decided
    if (s->kind == "flnative") { s->enabled = false; return; }   // nothing to switch on: it stays bypassed, state kept
    if (! on)
    {
        s->enabled = false;
        if (s->kind != "plugin" || s->proc == nullptr) return;
        // unload it: switched-off plugins (Auto-Tune, Volcano...) can each hold tens of MB
        s->proc->getStateInformation (s->savedState);
        s->unwatch();
        std::unique_ptr<juce::AudioProcessor> old;
        {
            const juce::ScopedLock sl (lock);
            old = std::move (s->proc);
        }
        old.reset();   // destroyed outside the lock
        s->sleeping = true;
        return;
    }
    if (s->kind == "plugin" && s->proc == nullptr && s->sleeping)
    {
        juce::String err;
        auto inst = createForSlot (s->desc, s->sandbox, sampleRate, blockSize, err);
        if (inst == nullptr) { s->loadError = err.isEmpty() ? "Plugin failed to load" : err; return; }
        setStereo (*inst);
        if (s->savedState.getSize() > 0) inst->setStateInformation (s->savedState.getData(), (int) s->savedState.getSize());
        inst->setRateAndBufferSizeDetails (sampleRate, blockSize);
        inst->prepareToPlay (sampleRate, blockSize);
        const int ch = juce::jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels());
        s->work.setSize (ch, blockSize * 2);   // slot is off, so the audio thread isn't touching these
        s->dry.setSize (2, blockSize * 2);
        s->latency = inst->getLatencySamples();
        {
            const juce::ScopedLock sl (lock);
            s->proc = std::move (inst);
        }
        s->sleeping = false;
        s->stateDirty = true;
        s->watch();
    }
    s->enabled = true;
}

void FxChain::add (std::shared_ptr<FxSlot> slot, int index)
{
    slot->watch();
    preparePlugin (*slot);
    {
        const juce::ScopedLock sl (lock);
        if (index < 0 || index > (int) slots.size()) slots.push_back (slot);
        else slots.insert (slots.begin() + index, slot);
    }
    if (onChange) onChange();
}

void FxChain::remove (int index)
{
    std::shared_ptr<FxSlot> gone;
    {
        const juce::ScopedLock sl (lock);
        if (index < 0 || index >= (int) slots.size()) return;
        gone = slots[(size_t) index];
        slots.erase (slots.begin() + index);
    }
    gone.reset(); // plugin destroyed outside the lock
    if (onChange) onChange();
}

void FxChain::move (int from, int to)
{
    {
        const juce::ScopedLock sl (lock);
        if (from < 0 || from >= (int) slots.size()) return;
        to = juce::jlimit (0, (int) slots.size() - 1, to);
        auto s = slots[(size_t) from];
        slots.erase (slots.begin() + from);
        slots.insert (slots.begin() + to, s);
    }
    if (onChange) onChange();
}

void FxChain::clear()
{
    std::vector<std::shared_ptr<FxSlot>> gone;
    {
        const juce::ScopedLock sl (lock);
        gone.swap (slots);
    }
    gone.clear();
    if (onChange) onChange();
}

std::shared_ptr<FxSlot> FxChain::makePluginSlot (const juce::PluginDescription& d, juce::String& err, bool sandbox)
{
    auto s = std::make_shared<FxSlot>();
    s->kind = "plugin";
    s->desc = d;
    s->name = d.name;
    s->sandbox = sandbox && ! Bridge::needsBridge (d);
    auto inst = createForSlot (d, s->sandbox, sampleRate, blockSize, err);
    if (inst != nullptr)
    {
        setStereo (*inst);
        s->proc = std::move (inst);
    }
    else
    {
        s->loadError = err.isEmpty() ? "Plugin failed to load" : err;
    }
    return s;
}

bool FxChain::setSandboxed (const std::shared_ptr<FxSlot>& s, bool on, juce::String& err)
{
    if (s == nullptr || s->kind != "plugin") return false;
    if (Bridge::needsBridge (s->desc)) { err = "32-bit plugins always run in their own process"; return false; }
    if (on && ! Bridge::hasHelper (Bridge::Arch::x64)) { err = "VoxDeckBridge64.exe is missing (it should sit next to VoxDeck.exe)"; return false; }
    if (s->proc == nullptr) { s->sandbox = on; return true; }   // switched off: takes effect when it's switched on
    juce::MemoryBlock state;
    s->proc->getStateInformation (state);
    auto inst = createForSlot (s->desc, on, sampleRate, blockSize, err);
    if (inst == nullptr) return false;
    setStereo (*inst);
    if (state.getSize() > 0) inst->setStateInformation (state.getData(), (int) state.getSize());
    inst->setRateAndBufferSizeDetails (sampleRate, blockSize);
    inst->prepareToPlay (sampleRate, blockSize);
    const int ch = juce::jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels());
    juce::AudioBuffer<float> work (ch, blockSize * 2), dry (2, blockSize * 2);
    s->unwatch();
    std::unique_ptr<juce::AudioProcessor> old;
    {
        const juce::ScopedLock sl (lock);
        old = std::move (s->proc);
        s->proc = std::move (inst);
        s->work = std::move (work);
        s->dry = std::move (dry);
        s->latency = s->proc->getLatencySamples();
    }
    old.reset();   // destroyed outside the lock
    s->sandbox = on;
    s->stateDirty = true;
    FxSlot::anyStateChanged = true;
    s->watch();
    if (onChange) onChange();
    return true;
}

std::shared_ptr<FxSlot> FxChain::makeGainSlot (float db)
{
    auto s = std::make_shared<FxSlot>();
    s->kind = "gain";
    s->name = "Gain";
    auto g = std::make_unique<GainStage>();
    *g->gain = db;
    s->proc = std::move (g);
    return s;
}

std::shared_ptr<FxSlot> FxChain::makeVoiceFxSlot (int preset)
{
    auto s = std::make_shared<FxSlot>();
    s->kind = "voicefx";
    auto v = std::make_unique<VoiceFx>();
    v->applyPreset (preset);
    s->name = "Voice: " + VoiceFx::presetNames()[preset];
    s->proc = std::move (v);
    return s;
}

std::shared_ptr<FxSlot> FxChain::makeVxSlot (const juce::String& vxId)
{
    auto proc = vx::create (vxId);
    if (proc == nullptr) return nullptr;
    auto s = std::make_shared<FxSlot>();
    s->kind = "vx." + vxId;
    s->name = proc->getName();
    s->proc = std::move (proc);
    return s;
}

std::shared_ptr<FxSlot> FxChain::makeFlNativeSlot (const juce::String& flName, const juce::MemoryBlock& flState, bool flEnabled)
{
    auto s = std::make_shared<FxSlot>();
    s->kind = "flnative";
    s->flName = flName.isNotEmpty() ? flName : juce::String ("FL plugin");
    s->flState = flState;
    s->flEnabled = flEnabled;
    s->name = "needs FL Studio: " + s->flName;
    s->loadError = s->flName + " is one of FL Studio's own plugins, which VoxDeck can't run. Its settings from FL ("
                   + juce::String ((int) flState.getSize()) + " bytes, " + (flEnabled ? "on" : "off")
                   + " in FL) are kept in this bypassed slot and saved with the chain, so nothing is lost.";
    s->enabled = false;
    return s;
}

std::shared_ptr<FxSlot> FxChain::findKind (const juce::String& kind) const
{
    const juce::ScopedLock sl (lock);
    for (auto& s : slots) if (s->kind == kind) return s;
    return nullptr;
}

std::shared_ptr<FxSlot> FxChain::makeEffectorSlot()
{
    auto s = std::make_shared<FxSlot>();
    s->kind = "effector";
    s->name = "Effector (VoxDeck)";
    s->proc = std::make_unique<EffectorLite>();
    return s;
}

std::unique_ptr<juce::XmlElement> FxChain::toXml (const juce::String& tag) const
{
    const juce::ScopedLock sl (lock);
    return slotsToXml (slots, tag, lowLatency);
}

std::unique_ptr<juce::XmlElement> FxChain::slotsToXml (const std::vector<std::shared_ptr<FxSlot>>& list, const juce::String& tag, bool lowLat)
{
    auto xml = std::make_unique<juce::XmlElement> (tag);
    if (lowLat) xml->setAttribute ("lowLatency", true);
    for (auto& s : list)
    {
        auto* e = xml->createNewChildElement ("Slot");
        e->setAttribute ("kind", s->kind);
        e->setAttribute ("name", s->name);
        e->setAttribute ("enabled", s->enabled.load() || s->heldBySafeStart);
        e->setAttribute ("mix", (double) s->mix.load());
        if (! s->llSaved.empty()) { juce::String t; for (auto& [i, v] : s->llSaved) t << i << "=" << v << ";"; e->setAttribute ("llSaved", t); }
        if (s->kind == "plugin")
            e->addChildElement (s->desc.createXml().release());
        if (s->sandbox) e->setAttribute ("sandbox", true);
        if (s->flName.isNotEmpty())
        {
            auto* fl = e->createNewChildElement ("FlNative");
            fl->setAttribute ("plugin", s->flName);
            fl->setAttribute ("enabled", s->flEnabled);
            if (s->flState.getSize() > 0) FlBlobs::write (*fl, s->flState, s->flHash);   // big ones live in a sidecar file, see FlBlobs
        }

        juce::MemoryBlock state;
        if (s->proc != nullptr)
        {
            if (s->stateDirty.exchange (false) || s->cachedState.getSize() == 0) s->proc->getStateInformation (s->cachedState);
            state = s->cachedState;
        }
        else state = s->savedState;
        if (state.getSize() > 0)
            e->createNewChildElement ("State")->addTextElement (state.toBase64Encoding());
    }
    return xml;
}

std::shared_ptr<FxSlot> FxChain::slotFromXml (const juce::XmlElement& xmlSlot)
{
    const auto* e = &xmlSlot;
    std::shared_ptr<FxSlot> s;
    const auto kind = e->getStringAttribute ("kind");
    juce::String flName, flHash; juce::MemoryBlock flState; bool flEnabled = true;
    if (auto* fl = e->getChildByName ("FlNative"))
    {
        flName = fl->getStringAttribute ("plugin");
        flEnabled = fl->getBoolAttribute ("enabled", true);
        flState = FlBlobs::read (*fl, flHash);
    }
    if (kind == "flnative")
    {
        s = makeFlNativeSlot (flName, flState, flEnabled);
    }
    else if (kind == "effector")
    {
        s = makeEffectorSlot();
    }
    else if (kind == "voicefx")
    {
        s = makeVoiceFxSlot (0);   // saved state below restores the real preset
    }
    else if (kind == "gain")
    {
        s = makeGainSlot (0.0f);   // real value comes from the saved state below
    }
    else if (kind.startsWith ("vx."))
    {
        s = makeVxSlot (kind.substring (3));
        if (s == nullptr)   // a session from a newer build: keep the slot and its state, pass audio through
        {
            s = std::make_shared<FxSlot>();
            s->kind = kind; s->name = kind; s->loadError = "This VoxDeck effect isn't in this version";
        }
    }
    else
    {
        juce::PluginDescription d;
        if (auto* pd = e->getChildByName ("PLUGIN")) d.loadFromXml (*pd);
        if (! e->getBoolAttribute ("enabled", true) || safeStart)
        {
            // off: keep the description + state, load it only when it's switched on (saves memory and startup time)
            s = std::make_shared<FxSlot>();
            s->kind = "plugin"; s->desc = d; s->name = d.name; s->sleeping = true;
            s->sandbox = e->getBoolAttribute ("sandbox", false);
        }
        else
        {
            juce::String err;
            s = makePluginSlot (d, err, e->getBoolAttribute ("sandbox", false));
        }
    }
    s->name = e->getStringAttribute ("name", s->name);
    s->enabled = kind != "flnative" && e->getBoolAttribute ("enabled", true);
    if (kind != "flnative" && flName.isNotEmpty()) { s->flName = flName; s->flState = flState; s->flEnabled = flEnabled; }
    if (flName.isNotEmpty()) s->flHash = flHash;
    if (safeStart && s->kind == "plugin" && s->enabled.load()) { s->enabled = false; s->heldBySafeStart = true; }
    s->mix = (float) e->getDoubleAttribute ("mix", 1.0);
    for (auto& kv : juce::StringArray::fromTokens (e->getStringAttribute ("llSaved"), ";", {}))
        if (kv.contains ("=")) s->llSaved[kv.upToFirstOccurrenceOf ("=", false, false).getIntValue()] = kv.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
    if (auto* st = e->getChildByName ("State"))
    {
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding (st->getAllSubText()))
        {
            if (s->proc != nullptr) s->proc->setStateInformation (mb.getData(), (int) mb.getSize());
            else s->savedState = mb;
        }
    }
    return s;
}

std::vector<std::shared_ptr<FxSlot>> FxChain::slotsFromXml (const juce::XmlElement& xml)
{
    std::vector<std::shared_ptr<FxSlot>> out;
    for (auto* e : xml.getChildWithTagNameIterator ("Slot"))
        out.push_back (slotFromXml (*e));
    return out;
}

void FxChain::fromXml (const juce::XmlElement& xml)
{
    clear();
    lowLatency = xml.getBoolAttribute ("lowLatency", false);
    for (auto* e : xml.getChildWithTagNameIterator ("Slot"))
        add (slotFromXml (*e));
}

std::vector<std::shared_ptr<FxSlot>> FxChain::replaceAll (std::vector<std::shared_ptr<FxSlot>> next, int lowLat)
{
    for (auto& s : next)
    {
        if (s == nullptr) continue;
        s->watch();
        preparePlugin (*s);   // heavy work happens here, before the lock
    }
    std::vector<std::shared_ptr<FxSlot>> old;
    {
        const juce::ScopedLock sl (lock);
        old.swap (slots);
        slots = std::move (next);
        if (lowLat >= 0) lowLatency = lowLat != 0;
    }
    if (onChange) onChange();
    return old;
}

std::vector<std::shared_ptr<FxSlot>> FxChain::getSlots() const
{
    const juce::ScopedLock sl (lock);
    return slots;
}

//==============================================================================
PluginWindow::PluginWindow (std::shared_ptr<FxSlot> s, juce::Component* centreOver)
    : DocumentWindow (s->name, Theme::panel, DocumentWindow::closeButton), slot (std::move (s))
{
    // The native frame: a JUCE-drawn title bar repaints over the plugin's own child window and flickers (measured
    // on Auto-Tune Evo). Its X used to do nothing - Windows reports that area as the (absent) maximise button -
    // which WinFrame::fixNativeCloseButton fixes.
    setUsingNativeTitleBar (true);
    setColour (DocumentWindow::textColourId, Theme::text);
    setColour (ResizableWindow::backgroundColourId, Theme::panel);

    juce::AudioProcessorEditor* ed = nullptr;
    if (slot->proc != nullptr)
    {
        ed = slot->proc->hasEditor() ? slot->proc->createEditorIfNeeded() : nullptr;
        if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (*slot->proc);
    }
    if (ed != nullptr) setContentOwned (ed, true);
    setResizable (ed != nullptr && ed->isResizable(), false);
    setAlwaysOnTop (false);

    // open over VoxDeck itself (whatever monitor it's on), not over the primary display
    const int w = juce::jmax (300, getWidth()), h = juce::jmax (150, getHeight());
    if (centreOver != nullptr && centreOver->isShowing()) centreAroundComponent (centreOver, w, h);
    else centreWithSize (w, h);
    setVisible (true);
    WinFrame::fixNativeCloseButton (getWindowHandle());
    toFront (true);
}

PluginWindow::~PluginWindow()
{
    if (slot != nullptr) { slot->stateDirty = true; FxSlot::anyStateChanged = true; }   // some plugins change state in the editor without telling the host
    // tell the processor its editor is going, or it keeps a dangling "active editor" and the next
    // createEditorIfNeeded() hands back freed memory
    if (auto* ed = dynamic_cast<juce::AudioProcessorEditor*> (getContentComponent()))
        if (auto* proc = ed->getAudioProcessor()) proc->editorBeingDeleted (ed);
    clearContentComponent();
}

void PluginWindow::closeButtonPressed()
{
    if (onClose) onClose (this);
}

bool PluginWindow::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey) { closeButtonPressed(); return true; }
    return DocumentWindow::keyPressed (k);
}

void PluginWindow::childBoundsChanged (juce::Component* c)
{
    // Older VST2 editors (Soundtoys...) report a size that rounds 1-2 px differently from the one they were given
    // when Windows display scaling isn't 100%. JUCE re-fits the window every ~200 ms, the editor answers with the
    // other size, and the whole window flickers in and out. Tiny back-and-forth changes keep the window as it is;
    // a real resize (the plugin's own size buttons) still goes through.
    if (c != nullptr && c == getContentComponent())
    {
        const auto now = juce::Time::getMillisecondCounter();
        const auto sz = c->getLocalBounds();
        const bool tiny = ! stableSize.isEmpty() && sz != stableSize
                          && std::abs (sz.getWidth() - stableSize.getWidth()) <= 2 && std::abs (sz.getHeight() - stableSize.getHeight()) <= 2;
        if (tiny)
        {
            jitterCount = now - lastJitterMs < 1500 ? jitterCount + 1 : 1;
            lastJitterMs = now;
            if (jitterCount >= 2) return;   // flip-flopping: hold the window still
        }
        else
        {
            stableSize = sz;
            jitterCount = 0;
        }
    }
    DocumentWindow::childBoundsChanged (c);
}

auto PluginWindow::findControlAtPoint (juce::Point<float> p) const -> WindowControlKind
{
    if (auto k = Style::frameKeyAt (*this, p)) return *k;
    return DocumentWindow::findControlAtPoint (p);
}

//==============================================================================
namespace FlBlobs
{
    static constexpr size_t kInlineMax = 64 * 1024;
    static std::set<juce::String> referenced;   // hashes written by the current session build (for GC)

    static juce::File fileFor (const juce::String& hash) { return folder.getChildFile (hash + ".bin"); }

    void beginSession() { referenced.clear(); }

    void write (juce::XmlElement& e, const juce::MemoryBlock& mb, juce::String& hash)
    {
        if (inlineAll || folder == juce::File() || mb.getSize() < kInlineMax) { e.addTextElement (mb.toBase64Encoding()); return; }
        if (hash.isEmpty())   // once per blob: the slot keeps it. 64-bit FNV-1a + the size names the file
        {
            juce::uint64 h = 14695981039346656037ull;
            auto* p = static_cast<const juce::uint8*> (mb.getData());
            for (size_t i = 0; i < mb.getSize(); ++i) { h ^= p[i]; h *= 1099511628211ull; }
            hash = juce::String::toHexString ((juce::int64) h).paddedLeft ('0', 16) + "-" + juce::String ((juce::int64) mb.getSize());
        }
        referenced.insert (hash);
        const auto f = fileFor (hash);
        if (! f.existsAsFile())   // content-addressed: same hash = same data, written once (deduplicated)
        {
            folder.createDirectory();
            juce::MemoryOutputStream zipped;
            {
                juce::GZIPCompressorOutputStream gz (zipped, 6);
                gz.write (mb.getData(), mb.getSize());
            }
            if (! f.replaceWithData (zipped.getData(), zipped.getDataSize())) { e.addTextElement (mb.toBase64Encoding()); return; }   // can't write: inline
        }
        e.setAttribute ("blob", hash);
        e.setAttribute ("size", (int) mb.getSize());
    }

    juce::MemoryBlock read (const juce::XmlElement& e, juce::String& hashOut)
    {
        juce::MemoryBlock mb;
        const auto hash = e.getStringAttribute ("blob");
        hashOut = hash;
        if (hash.isEmpty()) { mb.fromBase64Encoding (e.getAllSubText()); return mb; }
        if (folder == juce::File()) return mb;
        juce::MemoryBlock packed;
        if (! fileFor (hash).loadFileAsData (packed)) return mb;   // a missing sidecar loses only FL's opaque data; the slot still loads
        juce::MemoryInputStream in (packed, false);
        juce::GZIPDecompressorInputStream gz (in);
        juce::MemoryOutputStream out;
        out.writeFromInputStream (gz, -1);
        if ((int) out.getDataSize() == e.getIntAttribute ("size", (int) out.getDataSize())) mb = out.getMemoryBlock();
        else mb = packed;   // an uncompressed sidecar from an earlier build
        return mb;
    }

    int collectGarbage (const juce::Array<juce::File>& alsoKeepFrom)
    {
        // a blob stays while the session or any of its backups (session.bak / session.before-*.xml) still points at it
        if (folder == juce::File() || ! folder.isDirectory()) return 0;
        std::set<juce::String> keep = referenced;
        for (auto& xmlFile : alsoKeepFrom)
        {
            const auto text = xmlFile.loadFileAsString();
            for (int p = text.indexOf ("blob=\""); p >= 0; p = text.indexOf (p + 1, "blob=\""))
                keep.insert (text.substring (p + 6, text.indexOfChar (p + 6, '"')));
        }
        int removed = 0;
        for (auto& f : folder.findChildFiles (juce::File::findFiles, false, "*.bin"))
            if (keep.count (f.getFileNameWithoutExtension()) == 0 && f.deleteFile()) ++removed;
        return removed;
    }
}
