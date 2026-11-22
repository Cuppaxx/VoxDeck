// The MIC PRESETS UI on the MIC FX panel (ChainComp): PRESETS dropdown, import (button and drag-drop), save / rename / delete,
// revert, and the import report. The preset logic itself is in MicPresets.cpp.
#include "MainComponent.h"
#include "MicPresets.h"

using namespace juce;

namespace
{
Font presetFont (float h, bool bold = false) { return Style::font (h, bold); }

Colour statusColour (MicPresets::ReportItem::Status s)
{
    using S = MicPresets::ReportItem;
    switch (s)
    {
        case S::Exact: return Theme::good;
        case S::Defaults: case S::Substituted: return Theme::warn;
        case S::Off: return Theme::accent2;
        case S::Skipped: case S::Failed: return Theme::danger;
        default: return Theme::dim;
    }
}

const char* statusText (MicPresets::ReportItem::Status s)
{
    using S = MicPresets::ReportItem;
    switch (s)
    {
        case S::Exact: return "EXACT";
        case S::Defaults: return "DEFAULT SETTINGS";
        case S::Substituted: return "SUBSTITUTED";
        case S::Off: return "ADDED OFF";
        case S::Skipped: return "SKIPPED";
        case S::Failed: return "FAILED TO LOAD";
        default: return "INFO";
    }
}

// The import report: one row per plugin, coloured by what became of it.
class PresetReportView : public Component
{
public:
    explicit PresetReportView (const MicPresets::Report& r) : report (r) {}

    int layoutFor (int w)
    {
        width = w;
        rows.clear();
        int y = 10;
        headH = 0;
        {
            AttributedString a;
            a.append (report.title, presetFont (16.0f, true), Theme::text);
            a.append ("\n" + report.summary(), presetFont (13.0f), report.problems() > 0 ? Theme::warn : Theme::good);
            for (auto& e : report.extra) a.append ("\n" + e, presetFont (11.5f), Theme::dim);
            a.setWordWrap (AttributedString::byWord);
            head.createLayout (a, (float) (w - 28));
            headH = (int) std::ceil (head.getHeight()) + 8;
            y += headH;
        }
        for (auto& it : report.items)
        {
            Row r;
            r.y = y;
            AttributedString d;
            d.append (it.detail, presetFont (12.0f), Theme::dim);
            d.setWordWrap (AttributedString::byWord);
            r.detail.createLayout (d, (float) (w - 60));
            r.h = 24 + (it.detail.isNotEmpty() ? (int) std::ceil (r.detail.getHeight()) + 2 : 0) + 8;
            y += r.h;
            rows.push_back (std::move (r));
        }
        totalH = y + 10;
        return totalH;
    }

    void paint (Graphics& g) override
    {
        g.fillAll (Theme::panel);
        head.draw (g, Rectangle<float> (14.0f, 10.0f, (float) (width - 28), (float) headH));
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto& r = rows[i];
            auto& it = report.items[i];
            auto area = Rectangle<float> (8.0f, (float) r.y, (float) (width - 16), (float) (r.h - 4));
            Style::surface (g, area, 7.0f, Theme::panel2, false);
            const auto col = statusColour (it.status);
            Style::led (g, Rectangle<float> (area.getX() + 9.0f, area.getY() + 8.0f, 9.0f, 9.0f), col, 1.0f);
            auto top = area.withTrimmedLeft (28.0f).withHeight (22.0f).withTrimmedRight (10.0f);
            g.setColour (Theme::text);
            g.setFont (presetFont (14.0f, true));
            auto chip = top.removeFromRight (130.0f);
            g.drawFittedText (it.name + (it.offInFl ? "   (off in the preset)" : ""), top.toNearestInt(), Justification::centredLeft, 1, 0.8f);
            g.setColour (col);
            g.setFont (presetFont (10.5f, true));
            g.drawText (statusText (it.status), chip, Justification::centredRight);
            if (it.detail.isNotEmpty())
                r.detail.draw (g, Rectangle<float> (area.getX() + 28.0f, area.getY() + 24.0f, area.getWidth() - 40.0f, (float) r.h));
        }
    }

private:
    struct Row { int y = 0, h = 0; TextLayout detail; };
    MicPresets::Report report;
    std::vector<Row> rows;
    TextLayout head;
    int width = 600, headH = 0, totalH = 0;
};

// A one-line text prompt (save as / rename).
void askName (const String& title, const String& message, const String& initial, std::function<void (const String&)> done)
{
    auto* aw = new AlertWindow (title, message, MessageBoxIconType::NoIcon);
    aw->addTextEditor ("name", initial);
    aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
    aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
    aw->enterModalState (true, ModalCallbackFunction::create ([aw, done] (int r)
    {
        if (r == 1) done (aw->getTextEditorContents ("name").trim());
    }), true);
}
}

//==============================================================================
void ChainComp::initPresetsUi()
{
    presetsBtn.setTooltip ("Mic presets: your saved chains, the built-in VOICE presets and your FL Studio mixer presets.\n"
                           "You can also drop an FL .fst (or .flp) on this panel to import it.");
    presetsBtn.setColour (TextButton::buttonOnColourId, Theme::accent);
    presetsBtn.onClick = [this] { showPresetsMenu(); };
    addChildComponent (presetsBtn);   // shown only for the MIC chain (setChain)
}

void ChainComp::toast (const String& text)
{
    flash = text;
    flashUntil = Time::getMillisecondCounter() + 9000;
    repaint (statusArea);
}

void ChainComp::paintPresetsOverlay (Graphics& g)
{
    if (! dropHover) return;
    auto r = getLocalBounds().toFloat().reduced (4.0f);
    g.setColour (Theme::accent.withAlpha (0.10f));
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (Theme::accent.withAlpha (0.9f));
    g.drawRoundedRectangle (r, 10.0f, 2.0f);
    g.setFont (presetFont (15.0f, true));
    g.drawText ("Drop the FL preset here to import it as a mic preset", r.toNearestInt(), Justification::centred);
}

bool ChainComp::isInterestedInFileDrag (const StringArray& files)
{
    if (chain != &engine.micChain) return false;
    for (auto& f : files)
        if (File (f).hasFileExtension ("fst;flp;voxpreset")) return true;
    return false;
}

void ChainComp::filesDropped (const StringArray& files, int, int)
{
    dropHover = false;
    repaint();
    importPresetFiles (files);
}

//==============================================================================
void ChainComp::showPresetsMenu()
{
    if (chain != &engine.micChain) return;
    auto entries = MicPresets::list();
    auto menu = MicPresets::buildMenu (entries, presetUndo);
    menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&presetsBtn).withMinimumWidth (260),
                        [safe = Component::SafePointer<ChainComp> (this), entries] (int r)
    {
        if (safe == nullptr || r == 0) return;
        using namespace MicPresets;
        if (r == MenuSave) safe->savePresetAs();
        else if (r == MenuImport) safe->chooseAndImportPreset();
        else if (r == MenuRevert) safe->revertPreset();
        else if (r == MenuShowFolder)
        {
            auto d = libraryDir();
            d.createDirectory();
            d.revealToUser();
        }
        else if (r >= MenuDeleteBase && r - MenuDeleteBase < entries.size()) safe->deletePreset (entries[r - MenuDeleteBase].file);
        else if (r >= MenuRenameBase && r - MenuRenameBase < entries.size()) safe->renamePreset (entries[r - MenuRenameBase].file);
        else if (r >= MenuLoadBase && r - MenuLoadBase < entries.size()) safe->loadPresetEntry (entries[r - MenuLoadBase]);
    });
}

void ChainComp::loadPresetEntry (const MicPresets::Entry& e)
{
    MicPresets::Built b;
    String err;
    MouseCursor::showWaitCursor();
    bool ok = false;
    if (e.source == MicPresets::Entry::Voice) ok = MicPresets::buildVoice (engine, e.voice, b);
    else ok = MicPresets::buildFromFile (engine, e.file, b, err);
    MouseCursor::hideWaitCursor();
    if (! ok)
    {
        toast ("Couldn't load " + e.name + (err.isNotEmpty() ? ": " + err : String()));
        if (! MainComponent::headless) AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Couldn't load preset", err.isNotEmpty() ? err : e.name);
        return;
    }
    swapInPreset (b, b.fromFl || b.report.problems() > 0);
}

void ChainComp::swapInPreset (MicPresets::Built& b, bool showDialog)
{
    closeAllWindows();   // plugin windows hold the slots that are about to be replaced
    const auto report = b.report;
    const auto name = b.name;
    presetUndo = MicPresets::apply (engine, b);
    lowLat.setToggleState (chain->isLowLatency(), dontSendNotification);
    rebuild();
    toast ("Loaded " + name + ": " + report.shortSummary());
    if (showDialog) showPresetReport (report);
}

void ChainComp::revertPreset()
{
    if (! presetUndo.valid()) return;
    closeAllWindows();
    MouseCursor::showWaitCursor();
    String err;
    const bool ok = MicPresets::revert (engine, presetUndo, err);
    MouseCursor::hideWaitCursor();
    lowLat.setToggleState (chain->isLowLatency(), dontSendNotification);
    rebuild();
    toast (ok ? "Reverted to the previous chain" : "Couldn't revert: " + err);
}

void ChainComp::savePresetAs()
{
    askName ("Save mic preset", "Name for this preset (it is saved in Documents\\VoxDeck\\Mic Presets):", "My mic preset",
            [safe = Component::SafePointer<ChainComp> (this)] (const String& name)
    {
        if (safe == nullptr || name.isEmpty()) return;
        auto doSave = [safe, name]
        {
            if (safe == nullptr) return;
            File written; String err;
            if (MicPresets::save (safe->engine, name, written, err))
                safe->toast ("Saved " + written.getFileNameWithoutExtension() + " to MY PRESETS");
            else
            {
                safe->toast ("Couldn't save: " + err);
                if (! MainComponent::headless) AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Couldn't save preset", err);
            }
        };
        if (MicPresets::fileForName (name).existsAsFile())
            AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Replace preset?", "A preset called \"" + name + "\" already exists. Replace it?",
                                          "Replace", "Cancel", nullptr, ModalCallbackFunction::create ([doSave] (int r) { if (r == 1) doSave(); }));
        else doSave();
    });
}

void ChainComp::renamePreset (const File& f)
{
    askName ("Rename mic preset", "New name:", f.getFileNameWithoutExtension(),
            [safe = Component::SafePointer<ChainComp> (this), f] (const String& name)
    {
        if (safe == nullptr || name.isEmpty() || name == f.getFileNameWithoutExtension()) return;
        File nf; String err;
        if (MicPresets::rename (f, name, nf, err)) safe->toast ("Renamed to " + nf.getFileNameWithoutExtension());
        else
        {
            safe->toast ("Couldn't rename: " + err);
            if (! MainComponent::headless) AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Couldn't rename preset", err);
        }
    });
}

void ChainComp::deletePreset (const File& f)
{
    AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Delete preset?",
                                  "Move \"" + f.getFileNameWithoutExtension() + "\" to the Recycle Bin?", "Delete", "Cancel", nullptr,
                                  ModalCallbackFunction::create ([safe = Component::SafePointer<ChainComp> (this), f] (int r)
    {
        if (r != 1 || safe == nullptr) return;
        safe->toast (MicPresets::remove (f) ? "Deleted " + f.getFileNameWithoutExtension() + " (Recycle Bin)" : "Couldn't delete " + f.getFileName());
    }));
}

void ChainComp::chooseAndImportPreset()
{
    auto start = MicPresets::flMixerPresetsDir();
    if (! start.isDirectory()) start = File::getSpecialLocation (File::userDocumentsDirectory);
    presetChooser = std::make_shared<FileChooser> ("Import FL Studio mixer presets or projects", start, "*.fst;*.flp;*.voxpreset");
    auto keep = presetChooser;
    presetChooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
                                [safe = Component::SafePointer<ChainComp> (this), keep] (const FileChooser& c)
    {
        if (safe == nullptr) return;
        StringArray paths;
        for (auto& f : c.getResults()) paths.add (f.getFullPathName());
        if (! paths.isEmpty()) safe->importPresetFiles (paths);
    });
}

void ChainComp::importPresetFiles (const StringArray& paths)
{
    if (chain != &engine.micChain) return;
    for (auto& p : paths)
    {
        File f (p);
        if (! f.hasFileExtension ("fst;flp;voxpreset")) continue;

        MicPresets::Built b;
        String err;
        MouseCursor::showWaitCursor();
        const bool ok = MicPresets::buildFromFile (engine, f, b, err);
        MouseCursor::hideWaitCursor();
        if (! ok)
        {
            toast ("Couldn't import " + f.getFileName() + ": " + err);
            if (! MainComponent::headless) AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Couldn't import " + f.getFileName(), err);
            continue;
        }

        swapInPreset (b, true);

        // keep a copy in the library so it shows up under MY PRESETS
        String saveErr;
        File written;
        if (f.hasFileExtension ("voxpreset"))
        {
            if (f.getParentDirectory() != MicPresets::libraryDir())
            {
                MicPresets::libraryDir().createDirectory();
                auto dest = MicPresets::uniqueFile (f.getFileNameWithoutExtension());
                if (f.copyFileTo (dest)) toast (flash + " - added to MY PRESETS");
            }
        }
        else
        {
            const auto dest = MicPresets::uniqueFile (f.getFileNameWithoutExtension());
            if (MicPresets::save (engine, dest.getFileNameWithoutExtension(), written, saveErr))
                toast (flash + " - saved to MY PRESETS");
            else
                toast (flash + " - not saved: " + saveErr);
        }
    }
}

void ChainComp::showPresetReport (const MicPresets::Report& report)
{
    if (MainComponent::headless) { MainComponent::headlessLog.add ("== Import report"); MainComponent::headlessLog.addArray (report.toLines()); return; }
    auto* view = new PresetReportView (report);
    auto* vp = new Viewport();
    const int w = 640;
    const int contentH = view->layoutFor (w - 16);
    view->setSize (w - 16, contentH);
    vp->setViewedComponent (view, true);
    vp->setScrollBarsShown (true, false);
    vp->setSize (w, jlimit (160, 560, contentH + 2));
    DialogWindow::LaunchOptions o;
    o.content.setOwned (vp);
    o.dialogTitle = "Mic preset import report";
    o.dialogBackgroundColour = Theme::panel;
    o.useNativeTitleBar = false;
    o.resizable = false;
    o.componentToCentreAround = getTopLevelComponent();
    o.launchAsync();
}

//==============================================================================
Image MicPresets::renderReportImage (const Report& report, int width)
{
    PresetReportView view (report);
    const int h = view.layoutFor (width);
    view.setSize (width, h);
    return view.createComponentSnapshot (view.getLocalBounds());
}
