// Settings > Storage: what VoxDeck keeps on disk, clean-up to the Recycle Bin, recording limits.
// Plus the runaway-recording checks (MainComponent::storageTick) and the files the session plays (filesInUse).
#include "MainComponent.h"
#include "Storage.h"
#include "Playlist.h"

using namespace juce;

namespace
{
    String sizeText (int64 b)
    {
        if (b >= ((int64) 1 << 30)) return String ((double) b / (double) ((int64) 1 << 30), 2) + " GB";
        if (b >= (1 << 20)) return String ((double) b / (1 << 20), 1) + " MB";
        if (b >= 1024) return String ((double) b / 1024.0, 0) + " KB";
        return String (b) + " B";
    }

    class StorageWindow : public DocumentWindow
    {
    public:
        StorageWindow (const String& title, Component* content, Component& centreOn, std::function<void()> closed)
            : DocumentWindow (title, Theme::bg, DocumentWindow::closeButton), onClosed (std::move (closed))
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (24);
            setContentOwned (content, true);
            setResizable (false, false);
            centreAroundComponent (&centreOn, getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { if (onClosed) MessageManager::callAsync (onClosed); }
    private:
        std::function<void()> onClosed;
    };

    //==============================================================================
    // The clean-up list for one category: tick what goes (to the Recycle Bin), star what keep-under must never move.
    class CleanUpComp : public Component, private ListBoxModel
    {
    public:
        CleanUpComp (Storage::Category c, std::function<void()> changed) : cat (c), onChanged (std::move (changed))
        {
            files = Storage::filesIn (cat);
            for (auto& f : files) sizes.add (f.isDirectory() ? dirSize (f) : f.getSize());
            ticked.insertMultiple (0, false, files.size());
            sortBy.addItemList ({ "Oldest first", "Largest first" }, 1);
            sortBy.setSelectedId (1, dontSendNotification);
            sortBy.onChange = [this] { resort(); };
            addAndMakeVisible (sortBy);
            list.setModel (this);
            list.setRowHeight (24);
            list.setColour (ListBox::backgroundColourId, Theme::well);
            addAndMakeVisible (list);
            recycle.setColour (TextButton::buttonColourId, Theme::danger.darker (0.5f));
            recycle.onClick = [this] { moveTicked(); };
            addAndMakeVisible (recycle);
            update();
            setSize (620, 460);
        }
        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            g.setColour (Theme::text); g.setFont (Style::display (14.0f));
            g.drawText ("CLEAN UP: " + Storage::name (cat).toUpperCase(), 18, 12, getWidth() - 36, 20, Justification::centredLeft);
            g.setColour (Theme::dim); g.setFont (Style::font (11.5f));
            g.drawText (Storage::isUserAudio (cat) ? "Tick what can go: it moves to the Recycle Bin (nothing is deleted for good). The star keeps a take safe from \"keep under\"."
                                                   : "Tick what can go: it moves to the Recycle Bin.",
                        18, 32, getWidth() - 36, 16, Justification::centredLeft);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (18, 0);
            r.removeFromTop (54);
            sortBy.setBounds (r.removeFromTop (24).removeFromLeft (180));
            r.removeFromTop (6);
            auto bottom = r.removeFromBottom (44);
            recycle.setBounds (bottom.removeFromRight (260).reduced (0, 8));
            list.setBounds (r);
        }
    private:
        static int64 dirSize (const File& d) { int64 t = 0; for (auto& f : d.findChildFiles (File::findFiles, true)) t += f.getSize(); return t; }
        int getNumRows() override { return files.size(); }
        void paintListBoxItem (int row, Graphics& g, int w, int h, bool) override
        {
            if (row < 0 || row >= files.size()) return;
            const auto& f = files[row];
            auto r = Rectangle<int> (0, 0, w, h);
            if (ticked[row]) { g.setColour (Theme::danger.withAlpha (0.15f)); g.fillRect (r); }
            auto box = r.removeFromLeft (28).withSizeKeepingCentre (14, 14).toFloat();
            g.setColour (Theme::dim); g.drawRoundedRectangle (box, 2.0f, 1.0f);
            if (ticked[row]) { g.setColour (Theme::danger); g.fillRoundedRectangle (box.reduced (3.0f), 1.5f); }
            if (Storage::isUserAudio (cat))
            {
                const bool star = Storage::settings().starred.contains (f.getFileName());
                g.setColour (star ? Theme::accent2 : Theme::dim.withAlpha (0.5f));
                g.setFont (Style::font (15.0f, true));
                g.drawText (star ? CharPointer_UTF8 ("\xe2\x98\x85") : CharPointer_UTF8 ("\xe2\x98\x86"), r.removeFromLeft (24), Justification::centred);
            }
            g.setColour (Theme::text); g.setFont (Style::font (12.0f));
            g.drawText (sizeText (sizes[row]), r.removeFromRight (80), Justification::centredRight);
            g.setColour (Theme::dim);
            g.drawText (f.getLastModificationTime().formatted ("%Y-%m-%d %H:%M"), r.removeFromRight (120), Justification::centredRight);
            g.setColour (Theme::text);
            g.drawText (f.getFileName(), r.reduced (6, 0), Justification::centredLeft, true);
        }
        void listBoxItemClicked (int row, const MouseEvent& e) override
        {
            if (row < 0 || row >= files.size()) return;
            if (Storage::isUserAudio (cat) && e.x >= 28 && e.x < 52)
            {
                auto& st = Storage::settings().starred;
                const auto n = files[row].getFileName();
                if (st.contains (n)) st.removeString (n); else st.add (n);
                if (onChanged) onChanged();
            }
            else ticked.set (row, ! ticked[row]);
            update();
        }
        void resort()
        {
            std::vector<int> idx ((size_t) files.size());
            for (int i = 0; i < files.size(); ++i) idx[(size_t) i] = i;
            if (sortBy.getSelectedId() == 2) std::sort (idx.begin(), idx.end(), [this] (int a, int b) { return sizes[a] > sizes[b]; });
            else std::sort (idx.begin(), idx.end(), [this] (int a, int b) { return files[a].getLastModificationTime() < files[b].getLastModificationTime(); });
            Array<File> f2; Array<int64> s2; Array<bool> t2;
            for (int i : idx) { f2.add (files[i]); s2.add (sizes[i]); t2.add (ticked[i]); }
            files = f2; sizes = s2; ticked = t2;
            update();
        }
        void moveTicked()
        {
            int moved = 0;
            for (int i = files.size(); --i >= 0;)
                if (ticked[i] && Storage::moveToRecycleBin (files[i])) { files.remove (i); sizes.remove (i); ticked.remove (i); ++moved; }
            if (onChanged) onChanged();
            update();
        }
        void update()
        {
            int64 t = 0; int n = 0;
            for (int i = 0; i < files.size(); ++i) if (ticked[i]) { t += sizes[i]; ++n; }
            recycle.setButtonText (n > 0 ? "MOVE " + String (n) + " TO RECYCLE BIN  (" + sizeText (t) + ")" : "TICK FILES TO MOVE");
            recycle.setEnabled (n > 0);
            list.updateContent();
            list.repaint();
        }
        Storage::Category cat;
        std::function<void()> onChanged;
        Array<File> files;
        Array<int64> sizes;
        Array<bool> ticked;
        ComboBox sortBy;
        ListBox list;
        TextButton recycle;
    };

    //==============================================================================
    class StorageComp : public Component, private Timer
    {
    public:
        StorageComp (Engine& e, std::function<void (Storage::Category)> cleanUp) : engine (e), onCleanUp (std::move (cleanUp))
        {
            auto& s = Storage::settings();
            for (int c = 0; c < Storage::NumCategories; ++c)
            {
                auto* open = opens.add (new TextButton ("OPEN"));
                open->onClick = [c] { auto d = Storage::folderFor ((Storage::Category) c); d.createDirectory(); d.startAsProcess(); };
                addAndMakeVisible (open);
                auto* clean = cleans.add (new TextButton ("CLEAN UP..."));
                clean->onClick = [this, c] { if (onCleanUp) onCleanUp ((Storage::Category) c); };
                addAndMakeVisible (clean);
            }
            maxLen.addItemList ({ "30 minutes", "1 hour", "2 hours", "4 hours", "No limit" }, 1);
            const int ml[] = { 30, 60, 120, 240, 0 };
            for (int i = 0; i < 5; ++i) if (ml[i] == s.maxTakeMinutes.load()) maxLen.setSelectedId (i + 1, dontSendNotification);
            maxLen.onChange = [this] { const int v[] = { 30, 60, 120, 240, 0 }; Storage::settings().maxTakeMinutes = v[maxLen.getSelectedId() - 1]; engine.markDirty(); };
            addAndMakeVisible (maxLen);
            silence.addItemList ({ "5 minutes", "10 minutes", "30 minutes", "Never" }, 1);
            const int sl[] = { 5, 10, 30, 0 };
            for (int i = 0; i < 4; ++i) if (sl[i] == s.silenceStopMinutes.load()) silence.setSelectedId (i + 1, dontSendNotification);
            silence.onChange = [this] { const int v[] = { 5, 10, 30, 0 }; Storage::settings().silenceStopMinutes = v[silence.getSelectedId() - 1]; engine.markDirty(); };
            addAndMakeVisible (silence);
            keepOn.setButtonText ("Keep Recordings under");
            keepOn.setToggleState (s.keepUnderOn, dontSendNotification);
            keepOn.setTooltip ("OFF by default. When on, the oldest takes that aren't starred (and aren't used by a pad or the playlist) move to the Recycle Bin when Recordings, Clips and renders grow past this.");
            keepOn.onClick = [this] { Storage::settings().keepUnderOn = keepOn.getToggleState(); engine.markDirty(); };
            addAndMakeVisible (keepOn);
            keepGb.addItemList ({ "5 GB", "10 GB", "20 GB", "50 GB", "100 GB" }, 1);
            const int gb[] = { 5, 10, 20, 50, 100 };
            for (int i = 0; i < 5; ++i) if (gb[i] == s.keepUnderGB) keepGb.setSelectedId (i + 1, dontSendNotification);
            keepGb.onChange = [this] { const int v[] = { 5, 10, 20, 50, 100 }; Storage::settings().keepUnderGB = v[keepGb.getSelectedId() - 1]; engine.markDirty(); };
            addAndMakeVisible (keepGb);
            setSize (640, 560);
            refresh();
            startTimer (4000);
        }
        ~StorageComp() override { stopTimer(); *alive = false; }
        void refresh()
        {
            // measuring walks folders: off the message thread
            auto a = alive;
            auto sp = SafePointer<StorageComp> (this);
            Thread::launch ([a, sp]
            {
                auto u = Storage::measure();
                const auto freeB = Storage::freeBytes (Playlist::recordingsFolder());
                MessageManager::callAsync ([a, sp, u, freeB] { if (*a && sp != nullptr) { sp->usage = u; sp->freeBytes = freeB; sp->measured = true; sp->repaint(); } });
            });
        }
        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            auto r = getLocalBounds().reduced (18, 12);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("STORAGE", r.removeFromTop (22), Justification::centredLeft);
            int64 total = 0; for (auto b : usage.bytes) total += b;
            g.setFont (Style::font (12.0f));
            g.setColour (freeBytes > 0 && freeBytes < Storage::kWarnBelow ? Theme::accent2 : Theme::dim);
            g.drawText (measured ? "VoxDeck uses " + sizeText (total) + "   -   " + sizeText (freeBytes) + " free on the recordings drive" : String ("Measuring..."),
                        r.removeFromTop (18), Justification::centredLeft);
            r.removeFromTop (8);
            for (int c = 0; c < Storage::NumCategories; ++c)
            {
                auto row = rowArea (c);
                g.setColour (c % 2 == 0 ? Colours::white.withAlpha (0.03f) : Colours::transparentBlack);
                g.fillRect (row);
                g.setColour (Storage::isUserAudio ((Storage::Category) c) ? Theme::text : Theme::text.withAlpha (0.8f));
                g.setFont (Style::font (12.5f, true));
                g.drawText (Storage::name ((Storage::Category) c), row.withWidth (200).withTrimmedLeft (8), Justification::centredLeft);
                g.setFont (Style::font (12.0f));
                g.setColour (Theme::dim);
                g.drawText (measured ? sizeText (usage.bytes[c]) + "   (" + String (usage.files[c]) + ")" : String ("..."), row.withX (row.getX() + 210).withWidth (140), Justification::centredLeft);
            }
            g.setColour (Theme::dim); g.setFont (Style::font (11.5f, true));
            auto lim = limitsArea();
            g.drawText ("RECORDING LIMITS", lim.removeFromTop (18), Justification::centredLeft);
            g.drawText ("Stop a take after", maxLen.getBounds().withX (lim.getX()).withWidth (150), Justification::centredLeft);
            g.drawText ("Stop after silence", silence.getBounds().withX (lim.getX()).withWidth (150), Justification::centredLeft);
            g.setFont (Style::font (11.0f));
            g.drawText ("Under 5 GB free you get a warning; under 1 GB a take stops by itself and its file is finished properly.",
                        keepOn.getBounds().translated (0, 30).withX (lim.getX()).withWidth (getWidth() - 36), Justification::centredLeft);
        }
        void resized() override
        {
            for (int c = 0; c < Storage::NumCategories; ++c)
            {
                auto row = rowArea (c);
                cleans[c]->setBounds (row.removeFromRight (110).reduced (0, 3));
                row.removeFromRight (6);
                opens[c]->setBounds (row.removeFromRight (70).reduced (0, 3));
            }
            auto lim = limitsArea();
            lim.removeFromTop (22);
            maxLen.setBounds (lim.removeFromTop (26).withTrimmedLeft (160).withWidth (180)); lim.removeFromTop (6);
            silence.setBounds (lim.removeFromTop (26).withTrimmedLeft (160).withWidth (180)); lim.removeFromTop (10);
            auto k = lim.removeFromTop (26);
            keepOn.setBounds (k.removeFromLeft (200));
            keepGb.setBounds (k.removeFromLeft (120));
        }
    private:
        Rectangle<int> rowArea (int c) const { return { 18, 62 + c * 30, getWidth() - 36, 28 }; }
        Rectangle<int> limitsArea() const { return { 18, 62 + Storage::NumCategories * 30 + 14, getWidth() - 36, 200 }; }
        void timerCallback() override { refresh(); }
        Engine& engine;
        std::function<void (Storage::Category)> onCleanUp;
        OwnedArray<TextButton> opens, cleans;
        ComboBox maxLen, silence, keepGb;
        ToggleButton keepOn;
        Storage::Usage usage;
        int64 freeBytes = 0;
        bool measured = false;
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    };
}

void MainComponent::openStorage()
{
    auto sp = Component::SafePointer<MainComponent> (this);
    toolWin = std::make_unique<StorageWindow> ("Storage", new StorageComp (engine, [sp] (Storage::Category c)
    {
        if (sp == nullptr) return;
        // the clean-up list replaces the storage page; closing it brings the page back
        sp->toolWin = std::make_unique<StorageWindow> ("Clean up - " + Storage::name (c), new CleanUpComp (c, [sp] { if (sp != nullptr) sp->engine.markDirty(); }), *sp,
                                                       [sp] { if (sp != nullptr) { sp->toolWin.reset(); sp->openStorage(); } });
    }), *this, [sp] { if (sp != nullptr) sp->toolWin.reset(); });
}

juce::StringArray MainComponent::filesInUse() const
{
    StringArray in;
    for (auto& p : engine.soundboard.pads) in.addIfNotAlreadyThere (p.file.getFullPathName());
    for (auto& c : engine.arrangement.clips) in.addIfNotAlreadyThere (c.file.getFullPathName());
    return in;
}

void MainComponent::storageTick()
{
    // runaway protection while REC runs: take length, silence, disk space. Stopping goes through finishRecording,
    // which closes the writer, so the file is always complete.
    auto& rec = engine.recorder;
    if (! rec.isRecording()) return;
    auto& s = Storage::settings();
    const double now = Time::getMillisecondCounterHiRes();
    const int maxMin = s.maxTakeMinutes.load(), silMin = s.silenceStopMinutes.load();
    if (maxMin > 0 && rec.seconds() > maxMin * 60.0)
    {
        stopTransport();
        tip ("rec-max-length", Tips::RoutingWarnings, "Recording stopped after " + String (maxMin) + " minutes (the take limit in Settings > Storage) - the take is saved", 2, 8.0);
        return;
    }
    if (silMin > 0 && now - rec.lastSoundMs.load() > silMin * 60000.0)
    {
        stopTransport();
        tip ("rec-silence-stop", Tips::RoutingWarnings, "Recording stopped: " + String (silMin) + " minutes of silence - the take is saved", 2, 8.0);
        return;
    }
    if (Time::getMillisecondCounter() - lastDiskCheckMs > 5000)
    {
        lastDiskCheckMs = Time::getMillisecondCounter();
        const auto freeB = Storage::freeBytes (Playlist::recordingsFolder());
        if (freeB > 0 && freeB < Storage::kStopBelow)
        {
            stopTransport();
            tip ("disk-full", Tips::RoutingWarnings, "Recording stopped: less than 1 GB free - the take is saved. Settings > Storage can make room.", 3, 9.0);
        }
        else if (freeB > 0 && freeB < Storage::kWarnBelow && ! recDiskWarned)
        {
            recDiskWarned = true;
            tip ("disk-low", Tips::RoutingWarnings, "Less than 5 GB free - recording stops by itself under 1 GB", 2, 6.0);
        }
    }
}
