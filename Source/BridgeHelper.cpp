// VoxDeckBridge32.exe / VoxDeckBridge64.exe - hosts ONE plugin in its own process for VoxDeck.
// 32-bit build: runs 32-bit VST2 / VST3 plugins next to 64-bit VoxDeck. 64-bit build: "Run in sandbox".
// If the plugin crashes, only this process dies; VoxDeck passes the audio dry and offers a reload.
//
//   VoxDeckBridge32.exe --bridge <base> --parent <pid>
//
// Threads: message thread (plugin calls + editor, like any host), pipe thread (commands from VoxDeck, run on the
// message thread), audio thread (MMCSS "Pro Audio": waits for VoxDeck's block, processes it, signals back).
#include "BridgeProtocol.h"
#include <avrt.h>
#include <cstdlib>
#include <csignal>
#include <thread>

using namespace BridgeIpc;

namespace
{
LONG WINAPI crashFilter (EXCEPTION_POINTERS*)
{
    // never sit in a Windows "stopped working" dialog: die at once so VoxDeck sees it and passes audio dry
    TerminateProcess (GetCurrentProcess(), 0xB0D1);
    return EXCEPTION_EXECUTE_HANDLER;
}
void abortHandler (int) { TerminateProcess (GetCurrentProcess(), 0xB0D2); }
void pureCallHandler() { TerminateProcess (GetCurrentProcess(), 0xB0D3); }

void installCrashGuards()
{
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter (crashFilter);
    _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::signal (SIGABRT, abortHandler);
    _set_purecall_handler (pureCallHandler);
}

struct ShmPlayHead : juce::AudioPlayHead
{
    Shared* s = nullptr;
    juce::Optional<PositionInfo> getPosition() const override
    {
        if (s == nullptr || s->hasTransport == 0) return {};
        PositionInfo p;
        p.setBpm (s->bpm);
        p.setPpqPosition (s->ppq);
        p.setPpqPositionOfLastBarStart (s->ppqLastBar);
        p.setTimeInSamples (s->timeInSamples);
        p.setTimeInSeconds (s->sampleRate > 0 ? (double) s->timeInSamples / s->sampleRate : 0.0);
        p.setIsPlaying (s->isPlaying != 0);
        p.setTimeSignature (juce::AudioPlayHead::TimeSignature { juce::jmax (1, (int) s->timeSigNum), juce::jmax (1, (int) s->timeSigDen) });
        return p;
    }
};

// The native X did nothing: this window has a close and a minimise button but no maximise button, and Windows'
// hit test reports the X's area as HTMAXBUTTON - which JUCE ignores because there is no maximise button. A press
// on the X (HTCLOSE, or HTMAXBUTTON within the rightmost caption button) closes the window.
static WNDPROC& editorOrigProc() { static WNDPROC p = nullptr; return p; }
static LRESULT CALLBACK editorFrameProc (HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCLBUTTONDOWN && (w == HTCLOSE || w == HTMAXBUTTON))
    {
        RECT r {}; GetWindowRect (h, &r);
        const int x = (short) LOWORD (l);
        const int buttonW = GetSystemMetrics (SM_CXSIZE) + 2 * GetSystemMetrics (SM_CXFRAME) + 4;
        if (w == HTCLOSE || x >= r.right - buttonW) { PostMessageW (h, WM_CLOSE, 0, 0); return 0; }
    }
    if (msg == WM_NCDESTROY) { auto orig = editorOrigProc(); SetWindowLongPtrW (h, GWLP_WNDPROC, (LONG_PTR) orig); editorOrigProc() = nullptr; return CallWindowProcW (orig, h, msg, w, l); }
    return CallWindowProcW (editorOrigProc(), h, msg, w, l);
}

class EditorWindow : public juce::DocumentWindow
{
public:
    // The native frame on purpose: a JUCE-drawn title bar (tried) repaints over the plugin's own child window and
    // makes it flicker. Esc closes it too.
    EditorWindow (const juce::String& title, juce::AudioProcessorEditor* ed)
        : DocumentWindow (title, juce::Colour (0xff1e222a), DocumentWindow::closeButton | DocumentWindow::minimiseButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (ed, true);
        setResizable (ed->isResizable(), false);
        setWantsKeyboardFocus (true);
        hookClose();
    }
    void hookClose()
    {
        auto h = (HWND) getWindowHandle();
        if (h == nullptr || editorOrigProc() != nullptr) return;
        editorOrigProc() = (WNDPROC) GetWindowLongPtrW (h, GWLP_WNDPROC);
        SetWindowLongPtrW (h, GWLP_WNDPROC, (LONG_PTR) &editorFrameProc);
    }
    void closeButtonPressed() override { if (onClose) onClose(); }
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey) { closeButtonPressed(); return true; }
        return DocumentWindow::keyPressed (k);
    }
    std::function<void()> onClose;
};
} // namespace

//==============================================================================
class Helper : private juce::Thread, private juce::AudioProcessorListener
{
public:
    Helper() : juce::Thread ("Bridge pipe") { formats.addDefaultFormats(); }

    ~Helper() override { stopAudioAndPlugin(); }

    bool start (const juce::String& base, int parentPid, juce::String& err)
    {
        parent = OpenProcess (SYNCHRONIZE, FALSE, (DWORD) parentPid);
        if (parent == nullptr) { err = "parent process not found"; return false; }

        mapping = OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, shmName (base).toWideCharPointer());
        if (mapping == nullptr) { err = "no shared memory"; return false; }
        shm = (Shared*) MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Shared));
        if (shm == nullptr || shm->magic != kMagic || shm->version != kVersion) { err = "shared memory mismatch"; return false; }
        shm->helperPid = (int32_t) GetCurrentProcessId();
        playHead.s = shm;

        req = OpenEventW (SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, reqName (base).toWideCharPointer());
        ack = OpenEventW (SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, ackName (base).toWideCharPointer());
        if (req == nullptr || ack == nullptr) { err = "no events"; return false; }

        pipe.peer = parent;
        if (! pipe.open (pipeName (base), 10000)) { err = "pipe not found"; return false; }

        audio = std::make_unique<AudioThread> (*this);
        audio->startThread (juce::Thread::Priority::highest);
        startThread();
        return true;
    }

    void stopAudioAndPlugin()
    {
        signalThreadShouldExit();
        if (audio != nullptr) { audio->signalThreadShouldExit(); if (req) SetEvent (req); audio->stopThread (2000); audio.reset(); }
        closePlugin();
    }

private:
    //==========================================================================
    struct AudioThread : juce::Thread
    {
        explicit AudioThread (Helper& o) : juce::Thread ("Bridge audio"), h (o) {}
        void run() override
        {
            DWORD task = 0;
            HANDLE mm = AvSetMmThreadCharacteristicsW (L"Pro Audio", &task);
            if (mm != nullptr) AvSetMmThreadPriority (mm, AVRT_PRIORITY_HIGH);
            SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            HANDLE hs[2] = { h.req, h.parent };
            while (! threadShouldExit())
            {
                const DWORD r = WaitForMultipleObjects (2, hs, FALSE, 250);
                if (r == WAIT_OBJECT_0 + 1) TerminateProcess (GetCurrentProcess(), 0);   // VoxDeck is gone
                if (threadShouldExit()) break;
                if (r != WAIT_OBJECT_0) continue;
                h.processOne();
            }
            if (mm != nullptr) AvRevertMmThreadCharacteristics (mm);
        }
        Helper& h;
    };

    void processOne()
    {
        auto* s = shm;
        const uint32_t seq = s->seq.load (std::memory_order_acquire);
        const int n = juce::jlimit (0, kMaxBlock, (int) s->numSamples);
        const int hostCh = juce::jlimit (1, kMaxChannels, (int) s->numChannels);
        const auto t0 = juce::Time::getHighResolutionTicks();
        {
            const juce::ScopedTryLock sl (procLock);
            if (sl.isLocked() && plugin != nullptr && prepared && n > 0 && n <= scratch.getNumSamples())
            {
                const int ch = scratch.getNumChannels();
                for (int c = 0; c < ch; ++c)
                    juce::FloatVectorOperations::copy (scratch.getWritePointer (c), s->audio[juce::jmin (c, hostCh - 1)], n);
                juce::AudioBuffer<float> view (scratch.getArrayOfWritePointers(), ch, n);
                midi.clear();
                plugin->processBlock (view, midi);
                const int outCh = juce::jmax (1, plugin->getTotalNumOutputChannels());
                for (int c = 0; c < hostCh; ++c)
                    juce::FloatVectorOperations::copy (s->audio[c], view.getReadPointer (juce::jmin (c, outCh - 1)), n);
            }
            // else: leave the block untouched (= dry)
        }
        s->processSeconds = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
        s->blocksProcessed = s->blocksProcessed + 1;
        s->doneSeq.store (seq, std::memory_order_release);
        SetEvent (ack);
    }

    //==========================================================================
    // pipe thread: read a command, run it on the message thread, send the answer
    void run() override
    {
        juce::MemoryBlock in;
        while (! threadShouldExit())
        {
            if (! pipe.recvFrame (in, -1)) break;   // VoxDeck closed the pipe or died
            Reader r (in);
            const auto cmd = r.str();
            Writer w;
            struct Ctx { Helper* self; const juce::String* cmd; Reader* r; Writer* w; };
            Ctx ctx { this, &cmd, &r, &w };
            juce::MessageManager::getInstance()->callFunctionOnMessageThread ([] (void* p) -> void*
            {
                auto* c = (Ctx*) p;
                c->self->handle (*c->cmd, *c->r, *c->w);
                return nullptr;
            }, &ctx);
            if (! pipe.sendFrame (w.done(), 10000)) break;
            if (cmd == "shutdown") break;
        }
        // orderly exit, but never hang around: VoxDeck already treats us as gone
        juce::MessageManager::callAsync ([] { juce::JUCEApplicationBase::quit(); });
        std::thread ([] { Sleep (3000); TerminateProcess (GetCurrentProcess(), 0); }).detach();
    }

    void handle (const juce::String& cmd, Reader& r, Writer& w)
    {
        if (cmd == "ping") { w.b (true); return; }
        if (cmd == "describe")
        {
            const auto path = r.str();
            juce::OwnedArray<juce::PluginDescription> found;
            for (auto* f : formats.getFormats())
                if (f->fileMightContainThisPluginType (path))
                    f->findAllTypesForFile (found, path);
            w.b (true).i32 (found.size());
            for (auto* d : found) w.str (d->createXml()->toString (juce::XmlElement::TextFormat().singleLine()));
            return;
        }
        if (cmd == "load")
        {
            const auto xml = juce::parseXML (r.str());
            const double sr = r.f64(); const int bs = r.i32();
            juce::PluginDescription d;
            if (xml == nullptr || ! d.loadFromXml (*xml)) { w.b (false).str ("bad plugin description"); return; }
            juce::String err;
            auto inst = formats.createPluginInstance (d, sr, bs, err);
            if (inst == nullptr) { w.b (false).str (err.isEmpty() ? juce::String ("plugin failed to load") : err); return; }
            juce::AudioProcessor::BusesLayout layout;
            layout.inputBuses.add (juce::AudioChannelSet::stereo());
            layout.outputBuses.add (juce::AudioChannelSet::stereo());
            if (! inst->setBusesLayout (layout)) inst->enableAllBuses();
            inst->setPlayHead (&playHead);
            {
                const juce::ScopedLock sl (procLock);
                plugin = std::move (inst);
                prepared = false;
            }
            plugin->addListener (this);
            prepare (sr, bs);
            w.b (true).str ({});
            writeInfo (w);
            return;
        }
        if (plugin == nullptr) { w.b (false).str ("no plugin loaded"); return; }

        if (cmd == "prepare")
        {
            const double sr = r.f64(); const int bs = r.i32();
            prepare (sr, bs);
            w.b (true).i32 (plugin->getLatencySamples());
        }
        else if (cmd == "getState")
        {
            juce::MemoryBlock mb;
            plugin->getStateInformation (mb);
            w.b (true).blob (mb);
        }
        else if (cmd == "setState")
        {
            const auto mb = r.blob();
            if (mb.getSize() > 0) plugin->setStateInformation (mb.getData(), (int) mb.getSize());
            snapshotParams();
            w.b (true);
        }
        else if (cmd == "setParams")
        {
            const int k = r.i32();
            auto& ps = plugin->getParameters();
            for (int i = 0; i < k; ++i)
            {
                const int idx = r.i32(); const float v = r.f32();
                if (idx >= 0 && idx < ps.size())
                {
                    ps[idx]->setValue (v);
                    if ((size_t) idx < sent.size()) sent[(size_t) idx] = ps[idx]->getValue();
                }
            }
            w.b (true);
        }
        else if (cmd == "poll")
        {
            auto& ps = plugin->getParameters();
            juce::Array<int> changed;
            for (int i = 0; i < ps.size() && (size_t) i < sent.size(); ++i)
            {
                const float v = ps[i]->getValue();
                if (v != sent[(size_t) i]) { sent[(size_t) i] = v; changed.add (i); }
            }
            shm->latency.store (plugin->getLatencySamples());
            w.b (true).i32 (plugin->getLatencySamples()).b (window != nullptr && window->isVisible()).b (stateChanged.exchange (false));
            w.i32 (changed.size());
            for (int i : changed) w.i32 (i).f32 (sent[(size_t) i]).str (ps[i]->getCurrentValueAsText());
        }
        else if (cmd == "getParams")
        {
            auto& ps = plugin->getParameters();
            snapshotParams();
            w.b (true).i32 (ps.size());
            for (int i = 0; i < ps.size(); ++i) w.i32 (i).f32 (sent[(size_t) i]).str (ps[i]->getCurrentValueAsText());
        }
        else if (cmd == "setProgram")
        {
            plugin->setCurrentProgram (r.i32());
            w.b (true);
        }
        else if (cmd == "showEditor")
        {
            const auto owner = (HWND) (intptr_t) r.i64();
            const int x = r.i32(), y = r.i32();
            showEditor (owner, x, y);
            w.b (window != nullptr).i32 (window ? window->getWidth() : 0).i32 (window ? window->getHeight() : 0);
        }
        else if (cmd == "hideEditor")
        {
            window.reset();
            w.b (true);
        }
        else if (cmd == "getLatency")
        {
            w.b (true).i32 (plugin->getLatencySamples());
        }
        else if (cmd == "shutdown")
        {
            window.reset();
            closePlugin();
            w.b (true);
        }
        else w.b (false).str ("unknown command " + cmd);
    }

    void writeInfo (Writer& w)
    {
        auto& p = *plugin;
        w.str (p.getName()).i32 (p.getTotalNumInputChannels()).i32 (p.getTotalNumOutputChannels()).i32 (p.getLatencySamples())
         .b (p.hasEditor()).f64 (p.getTailLengthSeconds()).b (p.acceptsMidi());
        const int np = juce::jlimit (0, 512, p.getNumPrograms());
        w.i32 (np).i32 (p.getCurrentProgram());
        for (int i = 0; i < np; ++i) w.str (p.getProgramName (i));
        auto& ps = p.getParameters();
        w.i32 (ps.size());
        for (auto* q : ps)
            w.str (q->getName (128)).str (q->getLabel()).f32 (q->getDefaultValue()).f32 (q->getValue())
             .i32 (q->getNumSteps()).b (q->isDiscrete()).b (q->isBoolean()).str (q->getCurrentValueAsText());
        snapshotParams();
    }

    void snapshotParams()
    {
        sent.clear();
        for (auto* q : plugin->getParameters()) sent.push_back (q->getValue());
    }

    void prepare (double sr, int bs)
    {
        bs = juce::jlimit (16, kMaxBlock, bs);
        const juce::ScopedLock sl (procLock);
        if (prepared) plugin->releaseResources();
        plugin->setRateAndBufferSizeDetails (sr, bs);
        plugin->prepareToPlay (sr, bs);
        const int ch = juce::jlimit (2, 32, juce::jmax (plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()));
        scratch.setSize (ch, kMaxBlock);
        scratch.clear();
        prepared = true;
        shm->latency.store (plugin->getLatencySamples());
    }

    void closePlugin()
    {
        window.reset();
        std::unique_ptr<juce::AudioPluginInstance> old;
        {
            const juce::ScopedLock sl (procLock);
            old = std::move (plugin);
            prepared = false;
        }
        if (old != nullptr)
        {
            old->removeListener (this);
            old->releaseResources();
        }
    }

    void showEditor (HWND owner, int x, int y)
    {
        if (window == nullptr)
        {
            juce::AudioProcessorEditor* ed = plugin->hasEditor() ? plugin->createEditorIfNeeded() : nullptr;
            if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (*plugin);
           #if defined (_WIN64)
            const juce::String tag = "  (VoxDeck sandbox)";
           #else
            const juce::String tag = "  (32-bit, VoxDeck bridge)";
           #endif
            window = std::make_unique<EditorWindow> (plugin->getName() + tag, ed);
            window->onClose = [this] { juce::MessageManager::callAsync ([this] { window.reset(); }); };
            if (owner != nullptr && IsWindow (owner))
                SetWindowLongPtrW ((HWND) window->getWindowHandle(), GWLP_HWNDPARENT, (LONG_PTR) owner);   // stays above VoxDeck, no taskbar entry
            window->setTopLeftPosition (x, y);
            if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForPoint ({ x, y }))
                window->setBounds (window->getBounds().constrainedWithin (d->userArea));
        }
        window->setVisible (true);
        window->toFront (true);
    }

    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
    {
        if (d.nonParameterStateChanged || d.programChanged) stateChanged = true;
        if (d.latencyChanged && shm != nullptr && plugin != nullptr) shm->latency.store (plugin->getLatencySamples());
    }

    juce::AudioPluginFormatManager formats;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::CriticalSection procLock;
    bool prepared = false;
    juce::AudioBuffer<float> scratch;
    juce::MidiBuffer midi;
    std::vector<float> sent;
    std::atomic<bool> stateChanged { false };
    std::unique_ptr<EditorWindow> window;
    ShmPlayHead playHead;
    std::unique_ptr<AudioThread> audio;

    Pipe pipe;
    HANDLE parent = nullptr, mapping = nullptr, req = nullptr, ack = nullptr;
    Shared* shm = nullptr;
};

//==============================================================================
class BridgeApp : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "VoxDeckBridge"; }
    const juce::String getApplicationVersion() override { return "1.0.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }   // one process per plugin

    void initialise (const juce::String& cmd) override
    {
        installCrashGuards();
        auto args = juce::StringArray::fromTokens (cmd, true);
        args.trim(); args.removeEmptyStrings();
        for (auto& a : args) a = a.unquoted();
        const int bi = args.indexOf ("--bridge"), pi = args.indexOf ("--parent");
        if (bi < 0 || pi < 0)
        {
            juce::NativeMessageBox::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "VoxDeck plugin bridge",
                "This runs plugins for VoxDeck in their own process. VoxDeck starts it by itself - there's no need to open it.");
            juce::Timer::callAfterDelay (8000, [] { quit(); });
            return;
        }
        helper = std::make_unique<Helper>();
        juce::String err;
        if (! helper->start (args[bi + 1], args[pi + 1].getIntValue(), err))
        {
            setApplicationReturnValue (2);
            quit();
        }
    }

    void shutdown() override
    {
        // plugin closed on the message thread, then out: the pipe thread may still sit in a read
        if (helper != nullptr) helper->stopAudioAndPlugin();
        TerminateProcess (GetCurrentProcess(), 0);
    }
    void systemRequestedQuit() override { quit(); }
    void anotherInstanceStarted (const juce::String&) override {}

private:
    std::unique_ptr<Helper> helper;
};

START_JUCE_APPLICATION (BridgeApp)
