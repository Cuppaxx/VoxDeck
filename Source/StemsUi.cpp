// The stem separator panel: model consent + download, progress / time left / CANCEL, then keep / import. See StemsUi.h.
#include "StemsUi.h"
#include "Stems.h"
#include "MainComponent.h"
#include "FlUi.h"
#include "Style.h"
#include "Anim.h"

using namespace juce;

namespace
{
    enum class Mode { Clip, File };
    enum class State { Consent, Downloading, Ready, Separating, Done, Error };

    // Gentle unless you pick Fast (remembered while VoxDeck runs; every start is Gentle again: you may be live)
    Stems::Speed lastSpeed = Stems::Speed::Gentle;
    // seconds of work per second of audio, measured by --selftest stems on a Ryzen 7 3800X; only for the estimate
    constexpr double kGentleRtf = 1.15, kFastRtf = 0.9;

    String clockText (double s)
    {
        if (s < 0.0) return "--:--";
        const int t = (int) std::ceil (s);
        return String (t / 60).paddedLeft ('0', 2) + ":" + String (t % 60).paddedLeft ('0', 2);
    }

    MainComponent* mainFor (Component* c)
    {
        if (c == nullptr) return nullptr;
        if (auto* m = dynamic_cast<MainComponent*> (c)) return m;
        if (auto* m = c->findParentComponentOfClass<MainComponent>()) return m;
        return dynamic_cast<MainComponent*> (c->getTopLevelComponent());
    }

    struct Request
    {
        Mode mode = Mode::File;
        File source;
        Engine* engine = nullptr;
        Component::SafePointer<PlaylistComp> playlist;
        Component::SafePointer<Component> from;
        int clipId = -1;
        Playlist::Clip clip;   // a copy from when it was asked for (the clip may move or go while we work)
    };

    //==========================================================================
    // one stem: LED tick, name, colour strip, level meter. Click toggles (when the result is in).
    class StemRow : public Component, public SettableTooltipClient
    {
    public:
        StemRow (int s) : stem (s) { setRepaintsOnMouseActivity (true); }
        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (0.0f, 2.0f);
            const auto col = Stems::stemColour (stem);
            const bool on = ticked && enabled;
            Style::well (g, r, 4.0f);
            if (isMouseOver() && enabled) { g.setColour (Colours::white.withAlpha (0.04f)); g.fillRoundedRectangle (r, 4.0f); }
            auto inner = r.reduced (8.0f, 4.0f);
            Style::led (g, inner.removeFromLeft (12.0f).withSizeKeepingCentre (10.0f, 10.0f), on ? Theme::accent : Theme::dim, on ? 1.0f : 0.0f);
            inner.removeFromLeft (8.0f);
            g.setColour (col.withAlpha (enabled ? 1.0f : 0.35f));
            g.fillRoundedRectangle (inner.removeFromLeft (4.0f).reduced (0.0f, 2.0f), 1.5f);
            inner.removeFromLeft (8.0f);
            g.setColour (enabled ? Theme::text : Theme::dim);
            g.setFont (Style::font (12.0f, true));
            g.drawText (Stems::stemTitle (stem), inner.removeFromLeft (110.0f), Justification::centredLeft);
            g.setColour (Theme::dim);
            g.setFont (Style::font (10.5f));
            g.drawText (note, inner.removeFromLeft (150.0f), Justification::centredLeft, true);
            // meter: the stem's level, 40 segments from -48 to 0 dBFS
            auto m = inner.reduced (4.0f, 6.0f);
            const int segs = 30;
            const float lit = level <= -99.0f ? 0.0f : jlimit (0.0f, 1.0f, (level + 48.0f) / 48.0f);
            const float sw = m.getWidth() / segs;
            for (int i = 0; i < segs; ++i)
            {
                auto seg = Rectangle<float> (m.getX() + i * sw, m.getY(), sw - 1.5f, m.getHeight());
                const bool l = (float) i / segs < lit;
                g.setColour (l ? col.brighter (0.2f).withAlpha (on ? 1.0f : 0.45f) : Colours::black.withAlpha (0.45f));
                g.fillRoundedRectangle (seg, 1.0f);
            }
        }
        void mouseUp (const MouseEvent& e) override
        {
            if (! enabled || ! getLocalBounds().contains (e.getPosition())) return;
            ticked = ! ticked;
            repaint();
            if (onToggle) onToggle();
        }
        const int stem;
        bool ticked = true, enabled = false;
        float level = -100.0f;
        String note;
        std::function<void()> onToggle;
    };

    //==========================================================================
    class StemsPanel : public Component, private Timer
    {
    public:
        StemsPanel (Request r) : req (std::move (r))
        {
            for (int s = 0; s < Stems::NumStems; ++s)
            {
                auto* row = rows.add (new StemRow (s));
                row->ticked = s != Stems::Instrumental;
                row->note = s == Stems::Instrumental ? "drums + bass + other" : "";
                row->onToggle = [this] { updateButtons(); };
                addAndMakeVisible (row);
            }
            for (auto* b : { &primary, &secondary, &folder })
            {
                addAndMakeVisible (b);
                b->setColour (TextButton::buttonOnColourId, Theme::accent);
            }
            primary.onClick = [this] { primaryClicked(); };
            secondary.onClick = [this] { secondaryClicked(); };
            folder.onClick = [this] { if (result.folder.isDirectory()) result.folder.startAsProcess(); };
            folder.setButtonText ("SHOW FOLDER");
            folder.setTooltip ("Open the folder with the stem files");
            gentle.setButtonText ("GENTLE  -  LIVE-SAFE");
            fast.setButtonText ("FAST  -  WHEN NOT LIVE");
            gentle.setTooltip ("2 threads in Windows background mode (lowest CPU, disk and memory priority). Slower, but your mic and Discord audio stay clean.");
            fast.setTooltip ("Up to 4 threads at below-normal priority: about twice as fast, but it can disturb live audio. Use it when you're not on a call.");
            for (auto* b : { &gentle, &fast })
            {
                b->setClickingTogglesState (true);
                b->setRadioGroupId (0x57e5);
                b->setColour (TextButton::buttonOnColourId, b == &gentle ? Theme::accent : Theme::accent2);
                b->onClick = [this] { lastSpeed = fast.getToggleState() ? Stems::Speed::Fast : Stems::Speed::Gentle; repaint(); };
                addChildComponent (b);
            }
            (lastSpeed == Stems::Speed::Fast ? fast : gentle).setToggleState (true, dontSendNotification);
            setSize (560, 452);
        }
        ~StemsPanel() override { job.reset(); download.reset(); }

        std::function<void()> onClose;

        void begin()
        {
            String why;
            if (! Stems::runtimeAvailable (why)) { fail (why, false); return; }
            {
                // already separated: straight to the result
                Stems::Result cached;
                if (Stems::findCached (req.source, {}, cached)) { showResult (cached); return; }
            }
            if (req.engine != nullptr)
                if (std::unique_ptr<AudioFormatReader> r { req.engine->soundboard.formats.createReaderFor (req.source) })
                    if (r->sampleRate > 0) songSeconds = (double) r->lengthInSamples / r->sampleRate;
            if (! Stems::modelPresent()) { setState (State::Consent); return; }
            setState (State::Ready);
        }

        bool busy() const { return state == State::Downloading || state == State::Separating; }

        // the title bar's X: anything running stops (the CANCEL key does the same)
        void closeRequested()
        {
            if (job != nullptr && state == State::Separating) { job->cancel(); }
            if (download != nullptr) download->cancel();
            if (onClose) onClose();
        }

        // snapshots: fake a state without doing any work
        void demo (int which)
        {
            demoMode = true;
            req.source = File ("C:\\Music\\Moonlight Mood Light.mp3");
            switch (which)
            {
                case 0: setState (State::Consent); break;
                case 1: setState (State::Downloading); dlProgress = 0.42; dlBytes = (int64) (0.42 * Stems::kModelBytes); dlBps = 9.4e6; break;
                case 2: songSeconds = 214.0; setState (State::Ready); break;
                case 3: setState (State::Separating); phase = 3; chunk = 15; chunks = 37; progress = 0.08 + 0.9 * 15.0 / 37.0; shownLeft = 178.0; break;
                case 4: case 5:
                {
                    req.mode = which == 4 ? Mode::Clip : Mode::File;
                    Stems::Result r; r.ok = true; r.audioSeconds = 214.0; r.workSeconds = 160.0;
                    const float lv[] = { -17.5f, -19.0f, -21.5f, -16.0f, -14.0f };
                    for (int s = 0; s < Stems::NumStems; ++s) { r.levelDb[(size_t) s] = lv[s]; r.files[(size_t) s] = File ("C:\\x\\" + Stems::stemName (s) + ".flac"); }
                    showResult (r);
                    break;
                }
                default: fail ("Stem separation isn't available: onnxruntime.dll is missing from C:\\Users\\you\\AppData\\Local\\Programs\\VoxDeck. Reinstall VoxDeck to get it back.", false); break;
            }
        }

        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            auto r = getLocalBounds().toFloat().reduced (4.0f);
            Style::surface (g, r, 6.0f, Theme::panel, false);
            Style::screws (g, r, 8.0f);

            // header
            g.setColour (Theme::text);
            g.setFont (Style::display (16.0f));
            g.drawText ("STEM SEPARATOR", header.withTrimmedLeft (2), Justification::topLeft);
            Style::engraved (g, "HT-DEMUCS AI  -  RUNS ON THIS PC", header.withTrimmedTop (20), Justification::topLeft, 10.0f);
            {
                auto hb = header;
                auto badge = hb.removeFromRight (108).removeFromTop (20).toFloat();
                const auto col = state == State::Error ? Theme::danger : busy() ? Theme::accent2 : state == State::Done ? Theme::good : Theme::dim;
                g.setColour (Colours::black.withAlpha (0.7f)); g.fillRoundedRectangle (badge, 3.0f);
                g.setColour (col.withAlpha (0.16f)); g.fillRoundedRectangle (badge.reduced (1.0f), 2.5f);
                Style::led (g, badge.removeFromLeft (18.0f).withSizeKeepingCentre (8.0f, 8.0f), col, busy() || state == State::Done ? 1.0f : 0.3f);
                g.setColour (col);
                g.setFont (Style::font (9.5f, true));
                const char* t = state == State::Consent ? "MODEL NEEDED" : state == State::Downloading ? "DOWNLOADING" : state == State::Separating ? "WORKING"
                              : state == State::Ready ? "STANDING BY" : state == State::Done ? "DONE" : "UNAVAILABLE";
                g.drawText (t, badge.withTrimmedRight (6.0f), Justification::centred);
            }

            // the display
            Style::well (g, display.toFloat(), 5.0f);
            auto glass = display.toFloat().reduced (5.0f);
            g.setColour (Theme::vfd); g.fillRoundedRectangle (glass, 3.0f);
            auto d = display.reduced (16, 12);
            if (state == State::Consent)
            {
                g.setColour (Theme::accent2);
                g.setFont (Style::font (13.5f, true));
                g.drawFittedText ("Download the stem separation model (166 MB) from huggingface.co/StemSplitio/htdemucs-onnx?", d.removeFromTop (38), Justification::topLeft, 2, 1.0f);
                d.removeFromTop (6);
                g.setColour (Theme::text.withAlpha (0.85f));
                g.setFont (Style::font (11.5f));
                g.drawFittedText ("VoxDeck splits a song into drums, bass, vocals and the rest with HT-Demucs, an AI model by Meta AI Research (MIT licence). "
                                  "It isn't part of VoxDeck: it's downloaded once over HTTPS, checked (SHA-256) and kept in %APPDATA%\\VoxDeck\\models.\n\n"
                                  "Nothing else is sent anywhere: your songs are separated on this PC, at low priority so your mic and Discord keep going.",
                                  d, Justification::topLeft, 8, 1.0f);
                return;
            }
            if (state == State::Error)
            {
                g.setColour (Theme::danger);
                g.setFont (Style::font (13.0f, true));
                g.drawText (errorTitle, d.removeFromTop (20), Justification::topLeft);
                d.removeFromTop (6);
                g.setColour (Theme::text.withAlpha (0.85f));
                g.setFont (Style::font (11.5f));
                g.drawFittedText (error, d, Justification::topLeft, 7, 1.0f);
                return;
            }
            // song name + status, progress segments, time left
            auto right = d.removeFromRight (128);
            g.setColour (Theme::accent2);
            g.setFont (Style::font (14.0f, true));
            const String title = state == State::Downloading ? String ("htdemucs_fp16weights.onnx") : req.source.getFileNameWithoutExtension();
            g.drawText (title, d.removeFromTop (20), Justification::centredLeft, true);
            g.setColour (Theme::accent.withAlpha (0.9f));
            g.setFont (Style::font (11.5f));
            g.drawText (statusText(), d.removeFromTop (18), Justification::centredLeft, true);
            d.removeFromTop (8);
            const double p = state == State::Downloading ? dlProgress : state == State::Done ? 1.0 : progress;
            auto bar = d.removeFromTop (14).toFloat();
            const int segs = 48;
            const float sw = bar.getWidth() / segs;
            for (int i = 0; i < segs && state != State::Ready; ++i)
            {
                auto seg = Rectangle<float> (bar.getX() + i * sw, bar.getY(), sw - 2.0f, bar.getHeight());
                const bool lit = (i + 0.5) / segs <= p;
                g.setColour (lit ? (state == State::Done ? Theme::good : Theme::accent) : Theme::accent.withAlpha (0.07f));
                g.fillRoundedRectangle (seg, 1.0f);
            }
            d.removeFromTop (6);
            g.setColour (Theme::dim);
            g.setFont (Style::font (10.5f));
            g.drawText (detailText(), d.removeFromTop (16), Justification::centredLeft, true);
            // time left, seven-segment
            auto clock = right.withTrimmedLeft (16);
            Style::engraved (g, state == State::Done ? "TOOK" : state == State::Ready ? "ABOUT" : "TIME LEFT", clock.removeFromTop (14), Justification::centredRight, 9.5f, Theme::accent2.withAlpha (0.7f));
            const double secs = state == State::Done ? (result.cached ? -1.0 : result.workSeconds)
                              : state == State::Ready ? estimate (lastSpeed)
                              : state == State::Downloading ? (dlBps > 1.0 ? (Stems::kModelBytes - dlBytes) / dlBps : -1.0) : shownLeft;
            Style::sevenSeg (g, clockText (secs), clock.removeFromTop (40).toFloat().reduced (0.0f, 2.0f), Theme::accent2);
            g.setColour (Theme::accent2.withAlpha (0.8f));
            g.setFont (Style::font (11.0f, true));
            if (state != State::Ready) g.drawText (String (roundToInt (p * 100.0)) + " %", clock.removeFromTop (18), Justification::centredRight);

            if (state == State::Ready)
            {
                // under the two speed keys: what each one does
                auto describe = [&g] (Rectangle<int> a, const String& t, bool on)
                {
                    g.setColour (on ? Theme::text.withAlpha (0.9f) : Theme::dim);
                    g.setFont (Style::font (11.0f));
                    g.drawFittedText (t, a, Justification::topLeft, 4, 1.0f);
                };
                describe (gentleNote, "2 threads in Windows background mode: your mic, Discord and the game come first. About "
                                      + clockText (estimate (Stems::Speed::Gentle)) + " for this song.", lastSpeed == Stems::Speed::Gentle);
                describe (fastNote, String (Stems::inferenceThreads (Stems::Speed::Fast)) + " threads at below-normal priority: faster ("
                                    + clockText (estimate (Stems::Speed::Fast)) + "), but it can make live audio crackle.", lastSpeed == Stems::Speed::Fast);
                Style::engraved (g, "SPEED", speedCaption, Justification::centredLeft, 10.0f);
            }
        }

        double estimate (Stems::Speed s) const
        {
            if (songSeconds <= 0.0) return -1.0;
            return songSeconds * (s == Stems::Speed::Gentle ? kGentleRtf : kFastRtf) + (Stems::optimizedModelFile().existsAsFile() ? 2.0 : 12.0);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20, 18);
            header = r.removeFromTop (38);
            r.removeFromTop (8);
            display = r.removeFromTop (state == State::Consent || state == State::Error ? 150 : 120);
            r.removeFromTop (10);
            auto buttons = r.removeFromBottom (30);
            r.removeFromBottom (10);
            const bool showRows = state != State::Consent && state != State::Error && state != State::Ready;
            for (auto* row : rows) { row->setVisible (showRows); if (showRows) row->setBounds (r.removeFromTop (34)); }
            const bool ready = state == State::Ready;
            gentle.setVisible (ready); fast.setVisible (ready);
            if (ready)
            {
                speedCaption = r.removeFromTop (16);
                r.removeFromTop (6);
                auto keys = r.removeFromTop (40);
                const int w = (keys.getWidth() - 12) / 2;
                gentle.setBounds (keys.removeFromLeft (w));
                fast.setBounds (keys.removeFromRight (w));
                r.removeFromTop (10);
                auto notes = r.removeFromTop (60);
                gentleNote = notes.removeFromLeft (w).reduced (4, 0);
                fastNote = notes.removeFromRight (w).reduced (4, 0);
            }
            primary.setBounds (buttons.removeFromRight (200));
            buttons.removeFromRight (8);
            secondary.setBounds (buttons.removeFromRight (120));
            folder.setBounds (buttons.removeFromLeft (130));
            folder.setVisible (state == State::Done);
        }

    private:
        void setState (State s)
        {
            state = s;
            for (auto* row : rows) row->enabled = s == State::Done;
            primary.setVisible (true); secondary.setVisible (true);
            primary.setToggleState (s == State::Consent || s == State::Done || s == State::Ready, dontSendNotification);
            primary.setEnabled (true);
            switch (s)
            {
                case State::Ready:
                    primary.setButtonText ("START SEPARATING");
                    primary.setTooltip ("Drums, bass, other and vocals (+ instrumental) into Documents\\VoxDeck\\Recordings\\Stems");
                    secondary.setButtonText ("CANCEL");
                    secondary.setTooltip ("Close without separating");
                    break;
                case State::Consent:
                    primary.setButtonText ("DOWNLOAD (166 MB)");
                    primary.setTooltip ("Downloads htdemucs_fp16weights.onnx from huggingface.co/StemSplitio/htdemucs-onnx over HTTPS, checks its SHA-256 and keeps it in %APPDATA%\\VoxDeck\\models");
                    secondary.setButtonText ("NOT NOW");
                    secondary.setTooltip ("Nothing is downloaded");
                    break;
                case State::Downloading:
                case State::Separating:
                    primary.setButtonText ("CANCEL");
                    primary.setTooltip (s == State::Downloading ? "Stop the download (the partial file is deleted)" : "Stop separating (nothing is kept)");
                    secondary.setVisible (false);
                    break;
                case State::Done: updateButtons(); break;
                case State::Error:
                    primary.setButtonText (retryDownload ? "TRY AGAIN" : "CLOSE");
                    primary.setToggleState (retryDownload, dontSendNotification);
                    secondary.setButtonText ("CLOSE");
                    secondary.setVisible (retryDownload);
                    break;
            }
            if (busy()) startTimerHz (15); else stopTimer();
            // the consent / error variants are dialog-sized; the window follows its content
            const int h = s == State::Consent || s == State::Error ? 18 + 38 + 8 + 150 + 10 + 30 + 18 : 452;
            if (getHeight() != h) setSize (getWidth(), h); else resized();
            repaint();
        }

        int tickedCount() const { int n = 0; for (auto* r : rows) if (r->ticked && result.files[(size_t) r->stem] != File()) ++n; return n; }

        void updateButtons()
        {
            if (state != State::Done) return;
            const int n = tickedCount();
            if (req.mode == Mode::Clip)
            {
                primary.setButtonText (n > 0 ? "PUT " + String (n) + (n == 1 ? " STEM" : " STEMS") + " ON THE PLAYLIST" : "TICK STEMS TO IMPORT");
                primary.setTooltip ("New tracks right under the clip, lined up with it; the original clip is muted. Ctrl+Z undoes it.");
                secondary.setButtonText ("JUST SAVE");
                secondary.setTooltip ("Keep the files in Recordings\\Stems and leave the playlist as it is");
            }
            else
            {
                primary.setButtonText (n > 0 ? "KEEP " + String (n) + (n == 1 ? " STEM" : " STEMS") : "TICK STEMS TO KEEP");
                primary.setTooltip ("Stems you untick go to the Recycle Bin");
                secondary.setButtonText ("KEEP ALL");
                secondary.setTooltip ("Keep all five files");
            }
            primary.setEnabled (n > 0);
            repaint();
        }

        String statusText() const
        {
            if (state == State::Downloading) return dlCancelling ? "Cancelling..." : "Downloading from huggingface.co...";
            if (state == State::Ready) return songSeconds > 0.0 ? clockText (songSeconds) + " of audio - pick a speed and start" : "Pick a speed and start";
            if (state == State::Done)
                return result.cached ? "Already separated - using the stems from last time"
                                     : "Done: " + String (result.audioSeconds / 60.0, 1) + " min of audio";
            if (cancelling) return "Cancelling...";
            switch (phase)
            {
                case 1: return "Reading the song...";
                case 2: return Stems::optimizedModelFile().existsAsFile() ? "Loading the AI model..." : "Preparing the AI model (first time only)...";
                case 3: return chunks > 0 ? "Separating: part " + String (jmin (chunk + 1, chunks)) + " of " + String (chunks) : "Separating...";
                case 4: return "Saving the stems...";
                default: return "Starting...";
            }
        }

        String detailText() const
        {
            if (state == State::Downloading)
                return String ((double) dlBytes / 1.0e6, 1) + " of 166 MB" + (dlBps > 1.0 ? "   " + String (dlBps / 1.0e6, 1) + " MB/s" : String());
            if (state == State::Done)
                return req.mode == Mode::Clip ? "Pick the stems for the playlist, then click below." : "Saved to Recordings > Stems > " + result.folder.getFileName();
            if (state == State::Ready) return "Output: drums, bass, other, vocals + instrumental, 44.1 kHz stereo";
            return runningSpeed == Stems::Speed::Gentle ? "Gentle: " + String (Stems::inferenceThreads (Stems::Speed::Gentle)) + " threads in background mode, your mic and Discord come first."
                                                        : "Fast: " + String (Stems::inferenceThreads (Stems::Speed::Fast)) + " threads. Switch to Gentle when you're live.";
        }

        void timerCallback() override
        {
            if (demoMode) return;
            if (state == State::Downloading && download != nullptr)
            {
                dlProgress = download->progress.load();
                dlBytes = download->bytesDone.load();
                dlBps = download->bytesPerSecond.load();
            }
            if (state == State::Separating && job != nullptr)
            {
                progress = job->progress.load();
                phase = job->phase.load();
                chunk = job->chunk.load(); chunks = job->chunks.load();
                const double left = job->secondsLeft.load();
                const double now = Time::getMillisecondCounterHiRes() / 1000.0;
                if (left != lastLeft) { lastLeft = left; leftAt = now; }
                shownLeft = left < 0.0 ? -1.0 : jmax (0.0, left - (now - leftAt));
            }
            repaint (display);
        }

        void startDownload()
        {
            download = std::make_unique<Stems::ModelDownload>();
            dlCancelling = false;
            dlProgress = 0.0; dlBytes = 0; dlBps = 0.0;
            download->onDone = [this] (bool ok, const String& err)
            {
                download.reset();
                if (ok) { setState (State::Ready); return; }
                if (err.isEmpty()) { setState (State::Consent); return; }   // cancelled
                fail (err, true);
            };
            setState (State::Downloading);
            download->start();
        }

        void startJob()
        {
            if (req.engine == nullptr) return;
            cancelling = false;
            progress = 0.0; phase = 0; chunk = chunks = 0; shownLeft = lastLeft = -1.0;
            runningSpeed = lastSpeed;
            job = std::make_unique<Stems::Job> (req.engine->soundboard.formats, req.source, req.engine->recorder.format.load(), File(), runningSpeed);
            job->onDone = [this] (const Stems::Result& r)
            {
                job.reset();
                if (r.cancelled) { if (onClose) onClose(); return; }
                if (! r.ok) { fail (r.error, false); return; }
                showResult (r);
                if (req.mode == Mode::File)
                {
                    if (BrowserComp::current != nullptr) BrowserComp::current->refreshRecordings();
                    if (auto* m = mainFor (req.from.getComponent())) m->toast ("Stems saved: Recordings > Stems > " + r.folder.getFileName(), 1, 4.0);
                }
                else if (auto* m = mainFor (req.playlist.getComponent()))
                    m->toast ("Stems ready for " + req.clip.name + ": pick which go on the playlist", 1, 4.0);
            };
            setState (State::Separating);
            job->start();
        }

        void showResult (const Stems::Result& r)
        {
            result = r;
            for (auto* row : rows)
            {
                row->level = r.levelDb[(size_t) row->stem];
                if (r.files[(size_t) row->stem] == File()) { row->ticked = false; row->note = "not written"; }
            }
            setState (State::Done);
        }

        void fail (const String& why, bool fromDownload)
        {
            retryDownload = fromDownload;
            errorTitle = fromDownload ? "The model didn't download" : why.startsWith ("Stem separation isn't available") ? "Stem separation isn't available" : "Couldn't separate this song";
            error = why;
            setState (State::Error);
        }

        void primaryClicked()
        {
            switch (state)
            {
                case State::Consent: startDownload(); break;
                case State::Ready: startJob(); break;
                case State::Downloading: if (download != nullptr) { dlCancelling = true; download->cancel(); } break;
                case State::Separating: if (job != nullptr) { cancelling = true; job->cancel(); } repaint(); break;
                case State::Done: finish (false); break;
                case State::Error: if (retryDownload) startDownload(); else if (onClose) onClose(); break;
            }
        }

        void secondaryClicked()
        {
            if (state == State::Done) { finish (true); return; }
            if (onClose) onClose();
        }

        // Done: clip -> import the ticked stems (or just save); file -> keep the ticked ones (or all)
        void finish (bool secondaryChoice)
        {
            if (demoMode) return;
            if (req.mode == Mode::Clip)
            {
                if (! secondaryChoice) importToPlaylist();
                else if (auto* m = mainFor (req.playlist.getComponent())) m->toast ("Stems saved to Recordings > Stems > " + result.folder.getFileName(), 1, 3.5);
                if (BrowserComp::current != nullptr) BrowserComp::current->refreshRecordings();
            }
            else
            {
                int binned = 0;
                if (! secondaryChoice)
                    for (auto* row : rows)
                        if (! row->ticked && result.files[(size_t) row->stem].existsAsFile() && result.files[(size_t) row->stem].moveToTrash()) ++binned;
                if (BrowserComp::current != nullptr) BrowserComp::current->refreshRecordings();
                if (auto* m = mainFor (req.from.getComponent()))
                    m->toast ("Kept " + String (Stems::NumStems - binned) + " stems in Recordings > Stems > " + result.folder.getFileName()
                              + (binned > 0 ? " (" + String (binned) + " to the Recycle Bin)" : String()), 1, 3.5);
            }
            if (onClose) onClose();
        }

        void importToPlaylist()
        {
            auto* pc = req.playlist.getComponent();
            if (pc == nullptr || req.engine == nullptr) return;
            std::vector<int> stems;
            for (auto* row : rows) if (row->ticked && result.files[(size_t) row->stem].existsAsFile()) stems.push_back (row->stem);
            const bool stillThere = req.engine->arrangement.find (req.clipId) != nullptr;
            const int n = StemsUi::putStemsOnPlaylist (*pc, *req.engine, req.clipId, req.clip, result.files, stems);
            if (n > 0)
                if (auto* m = mainFor (pc))
                    m->toast (String (n) + (n == 1 ? " stem" : " stems") + " on new tracks under " + req.clip.name + (stillThere ? " (the original is muted, Ctrl+Z undoes it)" : ""), 1, 4.0);
        }

        Request req;
        State state = State::Consent;
        OwnedArray<StemRow> rows;
        TextButton primary, secondary, folder, gentle, fast;
        Rectangle<int> header, display, speedCaption, gentleNote, fastNote;
        double songSeconds = 0.0;
        Stems::Speed runningSpeed = Stems::Speed::Gentle;
        std::unique_ptr<Stems::ModelDownload> download;
        std::unique_ptr<Stems::Job> job;
        Stems::Result result;
        String error, errorTitle;
        bool retryDownload = false, cancelling = false, dlCancelling = false, demoMode = false;
        double progress = 0.0, shownLeft = -1.0, lastLeft = -2.0, leftAt = 0.0;
        int phase = 0, chunk = 0, chunks = 0;
        double dlProgress = 0.0, dlBps = 0.0;
        int64 dlBytes = 0;
    };

    //==========================================================================
    class StemsWindow : public DocumentWindow
    {
    public:
        StemsWindow (Request r, Component* centreOn)
            : DocumentWindow ("Stem separator", Theme::bg, DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (24);
            panel = new StemsPanel (std::move (r));
            setContentOwned (panel, true);
            setResizable (false, false);
            if (centreOn != nullptr) centreAroundComponent (centreOn->getTopLevelComponent(), getWidth(), getHeight());
            else centreWithSize (getWidth(), getHeight());
            setVisible (true);
            Animator::get().fadeIn (*this, 140);
        }
        void closeButtonPressed() override { panel->closeRequested(); }
        bool keyPressed (const KeyPress& k) override
        {
            if (k == KeyPress::escapeKey && ! panel->busy()) { closeButtonPressed(); return true; }
            return DocumentWindow::keyPressed (k);
        }
        WindowControlKind findControlAtPoint (Point<float> p) const override { if (auto k = Style::frameKeyAt (*this, p)) return *k; return DocumentWindow::findControlAtPoint (p); }
        StemsPanel* panel = nullptr;
    };

    std::unique_ptr<StemsWindow> window;

    // the window goes with the main window (never outlives the message loop)
    struct Watcher : ComponentListener
    {
        void componentBeingDeleted (Component& c) override { c.removeComponentListener (this); window.reset(); watching = nullptr; }
        Component* watching = nullptr;
    };
    Watcher watcher;

    void open (Request r, Component* from)
    {
        if (window != nullptr && window->panel->busy())
        {
            window->toFront (true);
            if (auto* m = mainFor (from)) m->toast ("One separation at a time: the current one is still running", 2, 3.0);
            return;
        }
        window.reset();
        if (auto* m = mainFor (from))
            if (watcher.watching != m) { if (watcher.watching != nullptr) watcher.watching->removeComponentListener (&watcher); m->addComponentListener (&watcher); watcher.watching = m; }
        window = std::make_unique<StemsWindow> (std::move (r), from);
        window->panel->onClose = [] { MessageManager::callAsync ([] { window.reset(); }); };
        window->panel->begin();
    }
}

namespace StemsUi
{
    int putStemsOnPlaylist (PlaylistComp& pc, Engine& e, int clipId, const Playlist::Clip& asked,
                            const std::array<File, 5>& files, const std::vector<int>& stemsIn)
    {
        auto& arr = e.arrangement;
        auto& fm = e.soundboard.formats;
        std::vector<int> stems;
        for (int s : stemsIn) if (s >= 0 && s < Stems::NumStems && files[(size_t) s].existsAsFile()) stems.push_back (s);
        if (stems.empty()) return 0;
        pc.pushUndo();
        Playlist::Clip base = asked;
        if (auto* live = arr.find (clipId)) base = *live;
        const int n = (int) stems.size();
        const int at = jlimit (0, (int) arr.tracks.size(), base.track + 1);
        const auto srcTrack = base.track >= 0 && base.track < (int) arr.tracks.size() ? arr.tracks[(size_t) base.track] : Playlist::Track { "", false, 0.0f };
        // new tracks right under the clip's; everything below moves down
        std::vector<Playlist::Track> add;
        for (int s : stems) add.push_back ({ base.name.substring (0, 18) + " " + Stems::stemName (s), false, srcTrack.gainDb });
        arr.tracks.insert (arr.tracks.begin() + at, add.begin(), add.end());
        for (auto& c : arr.clips) if (c.track >= at) c.track += n;
        int k = 0;
        for (int s : stems)
        {
            Playlist::Clip c = base;   // same start, length, offset, gain, pan, pitch, fades, normalize gain
            c.id = arr.nextId++;
            c.track = at + k++;
            c.file = files[(size_t) s];
            c.name = base.name + " " + Stems::stemName (s);
            c.colour = Stems::stemColour (s);
            c.mute = false;
            if (std::unique_ptr<AudioFormatReader> rd { fm.createReaderFor (c.file) })
                if (rd->sampleRate > 0) c.fileSeconds = (double) rd->lengthInSamples / rd->sampleRate;
            if (c.reverse && Playlist::reversedCopy (c.file, fm) == File()) c.reverse = false;
            arr.clips.push_back (c);
        }
        if (auto* orig = arr.find (clipId)) orig->mute = true;
        pc.changed();
        return n;
    }

    void separateClip (PlaylistComp& pc, Engine& e, int clipId)
    {
        auto* c = e.arrangement.find (clipId);
        if (c == nullptr) return;
        Request r;
        r.mode = Mode::Clip;
        r.source = c->file;
        r.engine = &e;
        r.playlist = &pc;
        r.clipId = clipId;
        r.clip = *c;
        open (std::move (r), &pc);
    }

    void separateFile (Component& from, Engine& e, const File& f)
    {
        Request r;
        r.mode = Mode::File;
        r.source = f;
        r.engine = &e;
        r.from = &from;
        open (std::move (r), &from);
    }

    Image renderPanel (int state, LookAndFeel& lnf)
    {
        StemsPanel p { Request() };
        p.setLookAndFeel (&lnf);
        p.demo (state);
        p.resized();
        auto img = p.createComponentSnapshot (p.getLocalBounds());
        p.setLookAndFeel (nullptr);
        return img;
    }
}
