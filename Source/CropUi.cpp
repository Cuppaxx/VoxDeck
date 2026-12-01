#include "CropUi.h"
#include "MainComponent.h"
#include "FlUi.h"
#include "Anim.h"
#include "Storage.h"

using namespace juce;

namespace CropUi
{
int formatFor (const File& src, AudioFormatManager& fm, int fallback)
{
    const auto ext = src.getFileExtension().toLowerCase();
    if (ext == ".flac") return Playlist::RecFlac24;
    if (ext == ".ogg") return Playlist::RecOgg;
    if (ext == ".wav")
    {
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (src));
        if (r != nullptr) return r->usesFloatingPointData ? Playlist::RecWav32f : r->bitsPerSample <= 16 ? Playlist::RecWav16 : Playlist::RecWav24;
        return Playlist::RecWav24;
    }
    return fallback;   // mp3 / m4a / aiff...: VoxDeck can't write those, so the crop uses the recording format
}

File cropName (const File& src, int format)
{
    auto base = src.getFileNameWithoutExtension();
    if (base.endsWith (" (crop)")) base = base.dropLastCharacters (7);
    return src.getParentDirectory().getNonexistentChildFile (base + " (crop)", Playlist::extensionFor (format), false);
}

String writeCrop (AudioFormatManager& fm, const File& src, double startSec, double endSec, const File& dst, int format)
{
    std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (src));
    if (r == nullptr) return "Can't read " + src.getFileName();
    const double sr = r->sampleRate;
    const int64 len = r->lengthInSamples;
    const int64 from = jlimit ((int64) 0, len, (int64) std::llround (startSec * sr));
    const int64 to = jlimit (from, len, (int64) std::llround (endSec * sr));
    if (to - from < (int64) (sr * 0.05)) return "The selection is too short";
    const int ch = jlimit (1, 2, (int) r->numChannels);

    dst.getParentDirectory().createDirectory();
    dst.deleteFile();
    std::unique_ptr<OutputStream> os (dst.createOutputStream());
    auto w = Playlist::createWriter (os, sr, ch, format);
    if (w == nullptr) { os.reset(); dst.deleteFile(); return "Can't write " + dst.getFullPathName(); }

    const int64 total = to - from;
    const int64 fade = jmin ((int64) (sr * 0.005), total / 4);   // 5 ms in and out: no click at the cuts
    constexpr int kBlock = 65536;
    AudioBuffer<float> buf (ch, kBlock);
    for (int64 pos = from; pos < to;)
    {
        const int n = (int) jmin ((int64) kBlock, to - pos);
        buf.clear();
        if (! r->read (&buf, 0, n, pos, true, ch > 1)) { w.reset(); dst.deleteFile(); return "Reading " + src.getFileName() + " failed"; }
        // only the first and last `fade` samples of the selection are touched
        auto ramp = [&] (int64 a, int64 b)   // [a, b) in selection-relative samples
        {
            const int64 lo = jmax (a, pos - from), hi = jmin (b, pos - from + n);
            for (int64 k = lo; k < hi; ++k)
            {
                const int i = (int) (k - (pos - from));
                float g = 1.0f;
                if (k < fade) g *= (float) k / (float) fade;
                if (total - 1 - k < fade) g *= (float) (total - 1 - k) / (float) fade;
                for (int c = 0; c < ch; ++c) buf.getWritePointer (c)[i] *= g;
            }
        };
        if (fade > 0) { ramp (0, fade); ramp (jmax (fade, total - fade), total); }
        if (! w->writeFromAudioSampleBuffer (buf, 0, n)) { w.reset(); dst.deleteFile(); return "Writing " + dst.getFileName() + " failed (disk full?)"; }
        pos += n;
    }
    w.reset();   // finishes the file
    return {};
}

// File::moveFileTo deletes whatever is at the destination, so it's only used when nothing is there
bool moveIntoPlace (const File& crop, const File& target) { return ! target.exists() && crop.moveFileTo (target); }
bool canReplace (const File& src) { return src.isOnHardDisk(); }

namespace
{
    String clock (double s)
    {
        s = jmax (0.0, s);
        const int m = (int) (s / 60.0);
        return String (m) + ":" + String (s - m * 60.0, 2).paddedLeft ('0', 5);
    }

    MainComponent* mainFor (Component* c)
    {
        if (c == nullptr) return nullptr;
        if (auto* m = dynamic_cast<MainComponent*> (c)) return m;
        if (auto* m = c->findParentComponentOfClass<MainComponent>()) return m;
        return dynamic_cast<MainComponent*> (c->getTopLevelComponent());
    }

    class CropPanel : public Component, private Timer, private ChangeListener
    {
    public:
        CropPanel (Engine& e, const File& f, MainComponent* m) : engine (e), file (f), main (m), thumb (600, e.soundboard.formats, cache)
        {
            setWantsKeyboardFocus (true);
            if (std::unique_ptr<AudioFormatReader> r { engine.soundboard.formats.createReaderFor (file) })
                length = (double) r->lengthInSamples / r->sampleRate;
            selEnd = length;
            thumb.addChangeListener (this);
            thumb.setSource (new FileInputSource (file));

            for (auto* b : { &playBtn, &saveBtn, &replaceBtn, &closeBtn })
            {
                addAndMakeVisible (b);
                b->setWantsKeyboardFocus (false);
                b->setMouseClickGrabsKeyboardFocus (false);   // Space stays with the panel
            }
            playBtn.onClick = [this] { togglePlay(); };
            saveBtn.onClick = [this] { save (false); };
            replaceBtn.onClick = [this] { askReplace(); };
            closeBtn.onClick = [this] { if (onClose) onClose(); };
            saveBtn.setTooltip ("Writes the selection next to the original as \"" + file.getFileNameWithoutExtension() + " (crop)\"");
            replaceBtn.setTooltip ("Puts the crop in place of the original. The original goes to the Recycle Bin.");
            if (main != nullptr && main->filesInUse().contains (file.getFullPathName(), true))
            {
                replaceBtn.setEnabled (false);
                replaceBtn.setTooltip ("A pad or a playlist clip plays this file, so it stays as it is: use SAVE AS NEW");
            }
            else if (! canReplace (file))
            {
                replaceBtn.setEnabled (false);
                replaceBtn.setTooltip ("This drive has no Recycle Bin, so the original couldn't be got back: use SAVE AS NEW");
            }
            setSize (760, 330);
            startTimerHz (30);
        }
        ~CropPanel() override
        {
            if (engine.soundboard.previewing() == file) engine.soundboard.stopPreview();
            thumb.removeChangeListener (this);
            thumb.setSource (nullptr);
        }

        std::function<void()> onClose;

        void setSelection (double a, double b) { selStart = jlimit (0.0, length, jmin (a, b)); selEnd = jlimit (0.0, length, jmax (a, b)); repaint(); }
        bool waveformReady() const { return thumb.isFullyLoaded(); }

        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            Style::surface (g, getLocalBounds().toFloat().reduced (6.0f), 5.0f, Theme::panel, false);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("CROP", 18, 12, 60, 22, Justification::centredLeft);
            g.setColour (Theme::dim); g.setFont (Style::font (12.5f));
            g.drawFittedText (file.getFileName(), 74, 12, getWidth() - 92, 22, Justification::centredLeft, 1);

            auto wv = waveArea().toFloat();
            Style::well (g, wv, 4.0f);
            auto inner = wv.reduced (2.0f);
            if (thumb.getTotalLength() > 0.0)
            {
                g.setColour (Theme::accent.withAlpha (0.85f));
                thumb.drawChannels (g, inner.toNearestInt(), 0.0, length, 1.0f);
            }
            else
            {
                g.setColour (Theme::dim); g.setFont (Style::font (12.0f));
                g.drawText (length > 0.0 ? "Reading the waveform..." : "Can't read this file", inner, Justification::centred);
            }
            // outside the selection: dimmed
            const float xa = xFor (selStart), xb = xFor (selEnd);
            g.setColour (Colours::black.withAlpha (0.62f));
            g.fillRect (inner.withRight (xa));
            g.fillRect (inner.withLeft (xb));
            g.setColour (Theme::accent2.withAlpha (0.08f));
            g.fillRect (Rectangle<float> (xa, inner.getY(), xb - xa, inner.getHeight()));
            // handles
            for (float x : { xa, xb })
            {
                g.setColour (Theme::accent2);
                g.fillRect (x - 1.0f, inner.getY(), 2.0f, inner.getHeight());
                Path tab; tab.addTriangle (x - 6.0f, inner.getY(), x + 6.0f, inner.getY(), x, inner.getY() + 8.0f);
                tab.addTriangle (x - 6.0f, inner.getBottom(), x + 6.0f, inner.getBottom(), x, inner.getBottom() - 8.0f);
                g.fillPath (tab);
            }
            // playhead
            if (playPos >= 0.0)
            {
                const float x = xFor (selStart + playPos);
                g.setColour (Theme::text); g.fillRect (x - 0.5f, inner.getY(), 1.5f, inner.getHeight());
            }
            // times
            auto t = timesArea();
            g.setFont (Style::font (12.5f, true));
            auto cell = [&] (const String& label, const String& value, Colour c)
            {
                auto r = t.removeFromLeft (170);
                g.setColour (Theme::dim); g.drawText (label, r.removeFromLeft (52), Justification::centredLeft);
                g.setColour (c); g.drawText (value, r, Justification::centredLeft);
            };
            cell ("START", clock (selStart), Theme::accent2);
            cell ("END", clock (selEnd), Theme::accent2);
            cell ("LENGTH", clock (selEnd - selStart) + "  of " + clock (length), Theme::text);
            g.setColour (Theme::dim); g.setFont (Style::font (11.5f));
            g.drawText ("Drag the handles or across the wave. Double-click: everything. Space: play / stop. Enter: save as new. Esc: close.",
                        hintArea(), Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (18, 14).removeFromBottom (32);
            closeBtn.setBounds (r.removeFromRight (90));
            r.removeFromRight (8);
            replaceBtn.setBounds (r.removeFromRight (170));
            r.removeFromRight (8);
            saveBtn.setBounds (r.removeFromRight (140));
            playBtn.setBounds (r.removeFromLeft (110));
        }

        void mouseDown (const MouseEvent& e) override
        {
            if (! waveArea().contains (e.getPosition()) || length <= 0.0) { dragging = None; return; }
            const float x = (float) e.x;
            if (std::abs (x - xFor (selStart)) < 8.0f) dragging = Start;
            else if (std::abs (x - xFor (selEnd)) < 8.0f) dragging = End;
            else { dragging = New; anchor = timeFor (x); }
        }
        void mouseDrag (const MouseEvent& e) override
        {
            const double t = timeFor ((float) e.x);
            if (dragging == Start) selStart = jlimit (0.0, selEnd - 0.05, t);
            else if (dragging == End) selEnd = jlimit (selStart + 0.05, length, t);
            else if (dragging == New && e.getDistanceFromDragStartX() != 0) setSelection (anchor, t);
            else return;
            stopIfPlaying();
            repaint();
        }
        void mouseDoubleClick (const MouseEvent& e) override { if (waveArea().contains (e.getPosition())) { setSelection (0.0, length); stopIfPlaying(); } }
        void mouseMove (const MouseEvent& e) override
        {
            const float x = (float) e.x;
            const bool onHandle = waveArea().contains (e.getPosition()) && (std::abs (x - xFor (selStart)) < 8.0f || std::abs (x - xFor (selEnd)) < 8.0f);
            setMouseCursor (onHandle ? MouseCursor::LeftRightResizeCursor : MouseCursor::NormalCursor);
        }

        bool keyPressed (const KeyPress& k) override
        {
            if (k == KeyPress::spaceKey) { togglePlay(); return true; }
            if (k == KeyPress::returnKey) { save (false); return true; }
            if (k == KeyPress::escapeKey) { if (onClose) onClose(); return true; }
            return false;
        }

    private:
        enum Drag { None, Start, End, New };
        Engine& engine;
        File file;
        MainComponent* main;
        AudioThumbnailCache cache { 2 };
        AudioThumbnail thumb;
        double length = 0.0, selStart = 0.0, selEnd = 0.0, anchor = 0.0, playPos = -1.0;
        Drag dragging = None;
        TextButton playBtn { "PLAY" }, saveBtn { "SAVE AS NEW" }, replaceBtn { "REPLACE ORIGINAL" }, closeBtn { "CLOSE" };

        Rectangle<int> waveArea() const { return { 18, 42, getWidth() - 36, getHeight() - 42 - 104 }; }
        Rectangle<int> timesArea() const { auto w = waveArea(); return { w.getX() + 2, w.getBottom() + 6, w.getWidth(), 20 }; }
        Rectangle<int> hintArea() const { auto t = timesArea(); return t.translated (0, 20); }
        float xFor (double t) const { auto w = waveArea().toFloat().reduced (2.0f); return w.getX() + (float) (length > 0.0 ? t / length : 0.0) * w.getWidth(); }
        double timeFor (float x) const { auto w = waveArea().toFloat().reduced (2.0f); return jlimit (0.0, length, (double) ((x - w.getX()) / w.getWidth()) * length); }

        bool playing() const { return engine.soundboard.previewing() == file; }
        void stopIfPlaying() { if (playing()) engine.soundboard.stopPreview(); }
        void togglePlay()
        {
            if (playing()) engine.soundboard.stopPreview();
            else engine.soundboard.preview (file, selStart, selEnd);
        }

        void timerCallback() override
        {
            const double p = playing() ? engine.soundboard.previewPosition() : -1.0;
            const auto label = p >= 0.0 ? "STOP" : "PLAY";
            if (playBtn.getButtonText() != label) playBtn.setButtonText (label);
            if (p != playPos) { playPos = p; repaint (waveArea()); }
        }
        void changeListenerCallback (ChangeBroadcaster*) override { repaint(); }

        void askReplace()
        {
            if (selStart <= 0.0005 && selEnd >= length - 0.0005) { say ("Nothing to cut: drag the handles first", 2); return; }
            SafePointer<CropPanel> safe (this);
            AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Replace the original?",
                "\"" + file.getFileName() + "\" becomes just the selected " + clock (selEnd - selStart) + ".\nThe original goes to the Recycle Bin, so you can still get it back.",
                "REPLACE", "CANCEL", this, ModalCallbackFunction::create ([safe] (int ok) { if (ok != 0 && safe != nullptr) safe->save (true); }));
        }

        void save (bool replace)
        {
            if (! replace && selStart <= 0.0005 && selEnd >= length - 0.0005) { say ("Nothing to cut: drag the handles first", 2); return; }
            stopIfPlaying();
            const int format = formatFor (file, engine.soundboard.formats, engine.recorder.format.load());
            const auto dst = cropName (file, format);
            const auto err = writeCrop (engine.soundboard.formats, file, selStart, selEnd, dst, format);
            if (err.isNotEmpty()) { say (err, 2); return; }
            const auto len = " (" + clock (selEnd - selStart) + ")";
            if (! replace) say ("Saved: " + dst.getFileName() + len, 1);
            else
            {
                thumb.setSource (nullptr);   // let go of the original
                const auto target = file.getSiblingFile (file.getFileNameWithoutExtension() + dst.getFileExtension());
                bool binned = false;
                for (int i = 0; i < 25 && ! (binned = Storage::moveToRecycleBin (file)); ++i) Thread::sleep (20);   // the preview may still hold it a moment
                if (! binned) say ("The original is in use, so the crop was saved as " + dst.getFileName(), 2);
                else if (moveIntoPlace (dst, target)) say ("Replaced: " + target.getFileName() + len + ". The original is in the Recycle Bin", 1);
                else say ("The original is in the Recycle Bin; the crop is " + dst.getFileName(), 2);
            }
            if (BrowserComp::current != nullptr) BrowserComp::current->refreshRecordings();
            if (onClose) onClose();
        }

        void say (const String& s, int kind)
        {
            if (main != nullptr) main->toast (s, kind, 3.5);
            else MainComponent::headlessLog.add (s);
        }
    };

    class CropWindow : public DocumentWindow
    {
    public:
        CropWindow (Engine& e, const File& f, Component& from)
            : DocumentWindow ("Crop", Theme::bg, DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (24);
            panel = new CropPanel (e, f, mainFor (&from));
            setContentOwned (panel, true);
            setResizable (true, false);
            setResizeLimits (520, 300, 1800, 700);
            centreAroundComponent (from.getTopLevelComponent(), getWidth(), getHeight());
            setVisible (true);
            Animator::get().fadeIn (*this, 140);
            panel->grabKeyboardFocus();
        }
        void closeButtonPressed() override { if (panel->onClose) panel->onClose(); }
        WindowControlKind findControlAtPoint (Point<float> p) const override { if (auto k = Style::frameKeyAt (*this, p)) return *k; return DocumentWindow::findControlAtPoint (p); }
        CropPanel* panel = nullptr;
    };

    std::unique_ptr<CropWindow> window;

    // the window goes with the main window (never outlives the message loop)
    struct Watcher : ComponentListener
    {
        void componentBeingDeleted (Component& c) override { c.removeComponentListener (this); window.reset(); watching = nullptr; }
        Component* watching = nullptr;
    };
    Watcher watcher;
}

void open (Component& from, Engine& e, const File& f)
{
    if (! f.existsAsFile()) return;
    window.reset();
    if (auto* m = mainFor (&from))
        if (watcher.watching != m) { if (watcher.watching != nullptr) watcher.watching->removeComponentListener (&watcher); m->addComponentListener (&watcher); watcher.watching = m; }
    window = std::make_unique<CropWindow> (e, f, from);
    window->panel->onClose = [] { MessageManager::callAsync ([] { window.reset(); }); };
}

Image render (Engine& e, const File& f, double startSec, double endSec, LookAndFeel& lnf)
{
    CropPanel p (e, f, nullptr);
    p.setLookAndFeel (&lnf);
    p.setSelection (startSec, endSec);
    for (int i = 0; i < 250 && ! p.waveformReady(); ++i) Thread::sleep (20);   // the thumbnail reads the file on its own thread
    p.resized();
    auto img = p.createComponentSnapshot (p.getLocalBounds());
    p.setLookAndFeel (nullptr);
    return img;
}
}   // namespace CropUi
