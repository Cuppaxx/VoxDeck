#include "Tips.h"
// Mic starter presets: the menu section (in "+ VOXDECK FX" on the MIC insert) and the Quick calibrate dialog.
#include "MicStarters.h"
#include "MicStartersUi.h"
#include "VxUi.h"

using namespace juce;

namespace MicStarters
{
namespace
{
constexpr int idCalibrate = 4900, idCompare = 4901, idUndo = 4902, idBase = 5000;
std::map<FxChain*, std::unique_ptr<XmlElement>> undoFor;

Font uiF (float h, bool bold = false) { return Style::font (h, bold); }

// ------------------------------------------------------------------ Quick calibrate
class CalibComp : public Component, private Timer
{
public:
    enum Stage { Intro, Quiet, Read, Analysing, Done, Failed };
    CalibComp (FxChain& c, PreviewFn p, std::function<void()> applied) : chain (c), preview (std::move (p)), onApplied (std::move (applied))
    {
        for (auto* b : { &start, &cancel, &apply, &playBefore, &playAfter, &again })
            addAndMakeVisible (b);
        start.setColour (TextButton::buttonOnColourId, Theme::accent);
        start.onClick = [this] { begin(); };
        again.onClick = [this] { begin(); };
        cancel.onClick = [this] { close(); };
        apply.setColour (TextButton::buttonOnColourId, Theme::good);
        apply.onClick = [this] { applyCalibration (chain, cal); if (onApplied) onApplied(); close(); };
        playBefore.onClick = [this] { if (preview) preview (cal.before, rec.sampleRate); };
        playAfter.onClick = [this] { if (preview) preview (cal.after, rec.sampleRate); };
        // which mic / variant (from the starter's slot names)
        if (chain.size() > 0 && chain.get (0) != nullptr)
        {
            const auto n = chain.get (0)->name;
            micName = n.fromFirstOccurrenceOf ("(", false, false).upToLastOccurrenceOf (")", false, false);
            for (auto& m : mics()) if (micName == m.brand + " " + m.model && Tips::get().allowed (Tips::MicCoaching, "mic:" + m.id())) tip = m.tip;
        }
        layoutButtons();
        setSize (620, 430);
        startTimerHz (30);
    }
    ~CalibComp() override { rec.stop(); stopTimer(); }

    std::function<void()> onClose;
    // snapshots: draw a stage without recording
    void testState (Stage s, const Calibration* c, float elapsedSecs, float level)
    {
        stage = s; testElapsed = elapsedSecs; shownLevel = level;
        if (c != nullptr) cal = *c;
        layoutButtons();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (Theme::bg);
        Style::surface (g, getLocalBounds().toFloat(), 4.0f, Theme::panel, false);
        auto r = getLocalBounds().reduced (22, 16);
        g.setFont (Style::display (19.0f)); g.setColour (Theme::text);
        g.drawText ("QUICK CALIBRATE", r.removeFromTop (28), Justification::centredLeft);
        g.setFont (uiF (12.0f)); g.setColour (Theme::dim);
        g.drawText (micName.isNotEmpty() ? "Starter: " + micName : String ("Your MIC chain"), r.removeFromTop (18), Justification::centredLeft);
        r.removeFromTop (12);
        auto body = r.withTrimmedBottom (50);
        if (stage == Intro)
        {
            g.setFont (uiF (14.0f)); g.setColour (Theme::text);
            g.drawFittedText ("10 seconds that make the preset fit your voice and your room:\n\n"
                              "1.  3 s of quiet (just breathe, don't type)\n"
                              "2.  7 s reading one sentence out loud, the way you talk on Discord\n\n"
                              "VoxDeck then sets the expander, compressor and de-esser to your voice, brings your level to about -17 LUFS "
                              "for Discord, and checks your input gain. Nothing changes until you press APPLY.",
                              body.removeFromTop (170), Justification::topLeft, 10);
            if (tip.isNotEmpty())
            {
                auto t = body.removeFromTop (70).toFloat();
                Style::well (g, t, 4.0f);
                g.setColour (Theme::accent2); g.setFont (uiF (12.0f, true));
                g.drawFittedText ("Setup tip: " + tip, t.reduced (10, 6).toNearestInt(), Justification::centredLeft, 4);
            }
        }
        else if (stage == Quiet || stage == Read)
        {
            const bool quiet = stage == Quiet;
            const float elapsed = testElapsed >= 0.0f ? testElapsed : rec.progress() * total;
            g.setFont (Style::display (15.0f)); g.setColour (quiet ? Theme::accent : Theme::accent2);
            g.drawText (quiet ? "STAY QUIET..." : "NOW READ THIS OUT LOUD:", body.removeFromTop (24), Justification::centredLeft);
            body.removeFromTop (10);
            auto big = body.removeFromTop (110).toFloat();
            vx::ui::glass (g, big);
            g.setColour (Theme::text);
            if (quiet)
            {
                g.setFont (Style::display (54.0f));
                g.drawText (String (jmax (1, (int) std::ceil (quietSecs - elapsed))), big, Justification::centred);
            }
            else
            {
                g.setFont (uiF (22.0f, true));
                g.drawFittedText (String ("\"") + sentence() + "\"", big.reduced (18, 8).toNearestInt(), Justification::centred, 3);
            }
            vx::ui::glassGlare (g, big);
            body.removeFromTop (14);
            // progress + input meter
            auto bar = body.removeFromTop (10).toFloat();
            Style::well (g, bar, 3.0f);
            g.setColour (quiet ? Theme::accent : Theme::accent2);
            const float p = quiet ? elapsed / quietSecs : (elapsed - quietSecs) / (total - quietSecs);
            g.fillRect (bar.reduced (2.0f).withWidth ((bar.getWidth() - 4.0f) * jlimit (0.0f, 1.0f, p)));
            body.removeFromTop (12);
            auto m = body.removeFromTop (16).toFloat();
            g.setFont (uiF (11.0f, true)); g.setColour (Theme::dim);
            g.drawText ("INPUT", m.removeFromLeft (50.0f), Justification::centredLeft);
            Style::well (g, m, 3.0f);
            const float db = vx::gainToDb (shownLevel);
            const float fr = jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            g.setColour (db > -3.0f ? Theme::danger : db > -18.0f ? Theme::good : Theme::accent);
            g.fillRect (m.reduced (2.0f).withWidth ((m.getWidth() - 4.0f) * fr));
            if (noAudio)
            {
                body.removeFromTop (12);
                g.setColour (Theme::warn); g.setFont (uiF (12.0f, true));
                g.drawFittedText ("No sound is reaching the MIC chain. Is a mic picked on the MIC strip and its insert ON?", body.removeFromTop (34), Justification::centredLeft, 2);
            }
        }
        else if (stage == Analysing)
        {
            g.setFont (Style::display (15.0f)); g.setColour (Theme::accent);
            g.drawText ("LISTENING BACK AND SETTING IT UP...", body.removeFromTop (24), Justification::centredLeft);
        }
        else
        {
            g.setFont (Style::display (15.0f)); g.setColour (stage == Done ? Theme::good : Theme::danger);
            g.drawText (stage == Done ? "READY" : "THAT DIDN'T WORK", body.removeFromTop (24), Justification::centredLeft);
            body.removeFromTop (6);
            auto t = body.toFloat();
            Style::well (g, t, 4.0f);
            auto in = t.reduced (12, 8);
            g.setFont (uiF (12.5f));
            for (auto& line : cal.report)
            {
                const bool warn = line.contains ("turn the mic") || line.contains ("noisy");
                g.setColour (warn ? Theme::warn : Theme::text);
                const int h = line.length() > 90 ? 32 : 18;
                g.drawFittedText (line, in.removeFromTop ((float) h).toNearestInt(), Justification::centredLeft, 2);
                in.removeFromTop (3.0f);
            }
        }
    }

    void resized() override { layoutButtons(); }

private:
    void layoutButtons()
    {
        auto r = getLocalBounds().reduced (22, 16).removeFromBottom (32);
        cancel.setBounds (r.removeFromRight (100));
        r.removeFromRight (8);
        const bool done = stage == Done;
        start.setVisible (stage == Intro);
        again.setVisible (done || stage == Failed);
        apply.setVisible (done); playBefore.setVisible (done && preview != nullptr); playAfter.setVisible (done && preview != nullptr);
        if (stage == Intro) start.setBounds (r.removeFromRight (140));
        if (done) apply.setBounds (r.removeFromRight (110));
        r.removeFromRight (8);
        if (done || stage == Failed) again.setBounds (r.removeFromRight (90));
        r.removeFromRight (12);
        if (done) { const int w = jmin (130, (r.getWidth() - 6) / 2); playBefore.setBounds (r.removeFromLeft (w)); r.removeFromLeft (6); playAfter.setBounds (r.removeFromLeft (w)); }
        cancel.setButtonText (done ? "CANCEL" : "CLOSE");
    }

    void begin()
    {
        const double sr = jmax (8000.0, chain.getSampleRate());
        rec.start (chain, sr, total + 0.2);
        stage = Quiet; noAudio = false; startMs = Time::getMillisecondCounter();
        layoutButtons(); repaint();
    }

    void timerCallback() override
    {
        const float l = rec.level();
        shownLevel = l > shownLevel ? l : shownLevel * 0.85f;
        if (stage == Quiet || stage == Read)
        {
            const float elapsed = rec.progress() * total;
            if (stage == Quiet && elapsed >= quietSecs) stage = Read;
            // nothing coming in after 2 s: the chain isn't running (no mic, insert off)
            noAudio = rec.progress() == 0.0f && Time::getMillisecondCounter() - startMs > 2000;
            if (rec.done()) analyse();
            repaint();
        }
    }

    void analyse()
    {
        stage = Analysing; layoutButtons(); repaint();
        const double sr = rec.sampleRate;
        auto silence = rec.take ((int) (0.3 * sr), (int) ((quietSecs - 0.4) * sr));
        auto speech = rec.take ((int) ((quietSecs + 0.2) * sr), (int) ((total - quietSecs) * sr));
        rec.stop();
        // a private copy of the chain (built here, on the message thread) for the offline work
        auto copy = std::make_shared<FxChain>();
        copy->prepare (sr, 512);
        if (auto x = chain.toXml ("MicChain")) copy->fromXml (*x);
        Component::SafePointer<CalibComp> sp (this);
        Thread::launch ([sp, copy, silence, speech, sr]
        {
            auto result = std::make_shared<Calibration> (calibrate (*copy, silence, speech, sr, Variant::Natural));
            MessageManager::callAsync ([sp, result, copy]
            {
                if (sp == nullptr) return;
                sp->cal = std::move (*result);
                sp->stage = sp->cal.ok ? Done : Failed;
                sp->layoutButtons();
                sp->repaint();
            });
        });
    }

    void close() { rec.stop(); if (onClose) onClose(); }

    FxChain& chain;
    PreviewFn preview;
    std::function<void()> onApplied;
    Recorder rec;
    Calibration cal;
    Stage stage = Intro;
    String micName, tip;
    float shownLevel = 0.0f, testElapsed = -1.0f;
    bool noAudio = false;
    uint32 startMs = 0;
    static constexpr float quietSecs = 3.0f, total = 10.0f;
    TextButton start { "START" }, cancel { "CLOSE" }, apply { "APPLY" }, playBefore { "PLAY BEFORE" }, playAfter { "PLAY AFTER" }, again { "AGAIN" };
};

class CalibWindow : public DocumentWindow
{
public:
    CalibWindow (FxChain& c, Component* centreOver, PreviewFn p, std::function<void()> applied)
        : DocumentWindow ("VoxDeck - Quick calibrate", Theme::panel, DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (30);
        auto* comp = new CalibComp (c, std::move (p), std::move (applied));
        comp->onClose = [this] { closeButtonPressed(); };
        setContentOwned (comp, true);
        if (centreOver != nullptr && centreOver->isShowing()) centreAroundComponent (centreOver, getWidth(), getHeight());
        else centreWithSize (getWidth(), getHeight());
        setVisible (true);
        toFront (true);
    }
    void closeButtonPressed() override;
    WindowControlKind findControlAtPoint (Point<float> p) const override
    {
        if (auto k = Style::frameKeyAt (*this, p)) return *k;
        return DocumentWindow::findControlAtPoint (p);
    }
};
std::unique_ptr<CalibWindow> calibWindow;
void CalibWindow::closeButtonPressed() { MessageManager::callAsync ([] { calibWindow.reset(); }); }
}

void showCalibrate (FxChain& chain, Component* centreOver, PreviewFn preview, std::function<void()> onApplied)
{
    calibWindow.reset();
    calibWindow = std::make_unique<CalibWindow> (chain, centreOver, std::move (preview), std::move (onApplied));
}

void addMenuItems (PopupMenu& m, FxChain& chain)
{
    m.addSectionHeader ("Mic starter presets  (VX effects only)");
    const char* famNames[] = { "Dynamic mics", "Condenser mics", "USB mics", "Headsets" };
    for (int f = 0; f < 4; ++f)
    {
        PopupMenu fam;
        for (int i = 0; i < (int) mics().size(); ++i)
        {
            const auto& mic = mics()[(size_t) i];
            if ((int) mic.family != f) continue;
            PopupMenu vars;
            for (int v = 0; v < 3; ++v)
            {
                PopupMenu::Item it (variantName ((Variant) v));
                it.itemID = idBase + i * 4 + v;
                it.shortcutKeyDescription = v == 0 ? "light touch" : v == 1 ? "radio polish" : "+ denoise";
                vars.addItem (it);
            }
            fam.addSubMenu (mic.brand + " " + mic.model, vars);
        }
        m.addSubMenu (famNames[f], fam);
    }
    m.addItem (idCalibrate, "Quick calibrate (10 s)...");
    m.addItem (idCompare, "Compare: hear it bypassed (level-matched)", true, compareFor (chain).isBypassed());
    if (undoFor[&chain] != nullptr) m.addItem (idUndo, "Undo starter preset (back to the previous chain)");
}

bool handleMenuResult (int r, FxChain& chain, Component* centreOver, PreviewFn preview, std::function<void()> onChanged)
{
    if (r == idCompare) { auto& c = compareFor (chain); c.setBypassed (! c.isBypassed()); return true; }
    if (r == idCalibrate) { showCalibrate (chain, centreOver, preview, onChanged); return true; }
    if (r == idUndo)
    {
        if (auto& u = undoFor[&chain]; u != nullptr) { chain.fromXml (*u); u.reset(); if (onChanged) onChanged(); }
        return true;
    }
    if (r < idBase || r >= idBase + (int) mics().size() * 4) return false;
    const int mi = (r - idBase) / 4;
    const auto v = (Variant) ((r - idBase) % 4);
    const auto& mic = mics()[(size_t) mi];
    Component::SafePointer<Component> sp (centreOver);
    auto doApply = [&chain, mi, v, preview, onChanged, sp, tip = mic.tip, tipId = "mic:" + mic.id(), name = mic.presetName (v)]
    {
        undoFor[&chain] = apply (chain, mi, v);
        if (onChanged) onChanged();
        if (showTip && tip.isNotEmpty()) showTip (tipId, tip);   // shown (or not) by Tips, with its own HIDE THIS
        auto* aw = new AlertWindow (name, "Loaded.\n\nCalibrate now? It takes 10 seconds and fits the thresholds and level to your voice.", MessageBoxIconType::InfoIcon);
        aw->addButton ("CALIBRATE NOW", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("LATER", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create ([&chain, preview, onChanged, sp] (int res)
        {
            if (res == 1) showCalibrate (chain, sp.getComponent(), preview, onChanged);
        }), true);
    };
    if (chain.size() == 0) { doApply(); return true; }
    auto* aw = new AlertWindow ("Load " + mic.presetName (v) + "?",
                                "This replaces the " + String (chain.size()) + " effects on the MIC insert with the starter chain.\n"
                                "You can go back with \"Undo starter preset\" in this menu.", MessageBoxIconType::QuestionIcon);
    aw->addButton ("LOAD", 1, KeyPress (KeyPress::returnKey));
    aw->addButton ("CANCEL", 0, KeyPress (KeyPress::escapeKey));
    aw->enterModalState (true, ModalCallbackFunction::create ([doApply] (int res) { if (res == 1) doApply(); }), true);
    return true;
}

Image renderCalibrateDialog (FxChain& chain, int stage, const Calibration* result)
{
    CalibComp c (chain, [] (AudioBuffer<float>, double) {}, {});
    c.setSize (620, 430);
    c.testState ((CalibComp::Stage) stage, result, stage == 1 ? 1.2f : 6.0f, 0.22f);
    return c.createComponentSnapshot (c.getLocalBounds());
}
}
