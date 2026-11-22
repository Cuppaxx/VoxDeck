#include <JuceHeader.h>
#include "MainComponent.h"
#include "SelfTest.h"
#include "Style.h"
#include "Anim.h"

//==============================================================================
// Intro splash: animated logo, what's loading, "Developed by Cuppax". Click or any key skips it.
// Audio starts while it's up - it only hides the window for a moment, never the sound.
class Splash : public juce::Component, private juce::Timer
{
public:
    Splash()
    {
        setSize (640, 360);
        setOpaque (true);
        start = juce::Time::getMillisecondCounterHiRes();
        setWantsKeyboardFocus (true);
    }

    void open()
    {
        addToDesktop (juce::ComponentPeer::windowHasDropShadow | juce::ComponentPeer::windowIsTemporary);
        centreWithSize (getWidth(), getHeight());
        setAlwaysOnTop (true);
        setVisible (true);
        toFront (true);
        startTimerHz (60);
    }

    void setStep (const juce::String& s)
    {
        step = s;
        ++steps;
        repaint();
        if (auto* p = getPeer()) p->performAnyPendingRepaintsNow();   // loading blocks the message loop; draw now
    }
    void setReady() { ready = true; readyAt = elapsed(); step = "Ready"; steps = 5; }

    std::function<void()> onDone;
    double forcedTime = -1.0;   // snapshots

    void paint (juce::Graphics& g) override
    {
        using namespace juce;
        const float t = (float) (forcedTime >= 0.0 ? forcedTime : elapsed());
        auto r = getLocalBounds().toFloat();
        auto ease = [] (float x) { x = jlimit (0.0f, 1.0f, x); return 1.0f - std::pow (1.0f - x, 3.0f); };
        auto back = [] (float x) { x = jlimit (0.0f, 1.0f, x); const float c1 = 1.4f, c3 = c1 + 1.0f; return 1.0f + c3 * std::pow (x - 1.0f, 3.0f) + c1 * std::pow (x - 1.0f, 2.0f); };

        // --- the plate: deep graphite, brushed, lit from the upper left, with a soft teal beam
        Style::brushed (g, r, Colour (0xff262a30));
        g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.06f), r.getX(), r.getY(), Colours::black.withAlpha (0.55f), r.getRight(), r.getBottom(), false));
        g.fillRect (r);
        {
            Path beam;
            beam.addQuadrilateral (r.getX() + 120.0f, r.getY(), r.getX() + 300.0f, r.getY(), r.getX() + 160.0f, r.getBottom(), r.getX() - 20.0f, r.getBottom());
            g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.07f * ease (t / 0.8f)), r.getX() + 150.0f, r.getY(), Colours::transparentBlack, r.getX() + 150.0f, r.getBottom(), false));
            g.fillPath (beam);
        }
        // big faint emblem watermark on the right edge
        {
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (r.toNearestInt());
            g.beginTransparencyLayer (0.035f);
            Style::logoEmblem (g, Rectangle<float> (300.0f, 300.0f).withCentre ({ r.getRight() - 40.0f, r.getCentreY() - 10.0f }), 0.0f, 1.0f);
            g.endTransparencyLayer();
        }
        // bevelled frame
        g.setColour (Colours::black);
        g.drawRect (r, 1.0f);
        g.setColour (Colours::white.withAlpha (0.12f));
        g.drawLine (r.getX() + 1.0f, r.getY() + 1.5f, r.getRight() - 1.0f, r.getY() + 1.5f, 1.0f);
        Style::screws (g, r, 10.0f);

        // --- emblem: pops in, then its meter bars light from the bridge down
        const float pop = back (t / 0.5f);
        const float es = 168.0f * (0.78f + 0.22f * pop);
        auto em = Rectangle<float> (es, es).withCentre ({ 140.0f, 150.0f });
        const float glow = jlimit (0.0f, 1.0f, (t - 0.5f) / 0.5f) * (0.6f + 0.25f * std::sin (t * 3.0f));
        {
            Graphics::ScopedSaveState ss (g);
            g.beginTransparencyLayer (jlimit (0.0f, 1.0f, t / 0.25f));
            Style::logoEmblem (g, em, glow, ease ((t - 0.2f) / 0.7f));
            g.endTransparencyLayer();
        }

        // --- lockup on the right: wordmark, rule, descriptor, tagline
        const float x0 = 252.0f;
        const float wa = ease ((t - 0.35f) / 0.45f);
        const float wh = 62.0f;
        auto wm = Rectangle<float> (std::ceil (Style::wordmarkWidth (wh)) + 6.0f, wh).withPosition (x0 + (1.0f - wa) * 24.0f, 92.0f);
        Style::logoWordmark (g, wm, wa);
        const float sweep = (t - 0.95f) / 0.65f;
        if (sweep > 0.0f && sweep < 1.0f && wa > 0.99f)
        {
            if (wordMask.isNull())   // the shine only lights the letters: clip to the wordmark's own pixels
            {
                wordMask = Image (Image::ARGB, (int) wm.getWidth(), (int) wm.getHeight(), true);
                Graphics mg (wordMask);
                Style::logoWordmark (mg, wordMask.getBounds().toFloat(), 1.0f);
            }
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (wordMask, AffineTransform::translation (wm.getX(), wm.getY()));
            const float x = wm.getX() - 60.0f + sweep * (wm.getWidth() + 120.0f);
            ColourGradient cg (Colours::transparentWhite, x - 34.0f, wm.getY(), Colours::transparentWhite, x + 34.0f, wm.getBottom(), false);
            cg.addColour (0.5, Colours::white.withAlpha (0.55f));
            g.setGradientFill (cg);
            g.fillRect (wm);
        }
        // glowing rule that draws itself under the wordmark
        const float ruleW = (r.getWidth() - x0 - 40.0f) * ease ((t - 0.6f) / 0.5f);
        if (ruleW > 1.0f)
        {
            auto rule = Rectangle<float> (x0 + 2.0f, 164.0f, ruleW, 2.0f);
            g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.9f), rule.getX(), 0.0f, Theme::accent.withAlpha (0.0f), rule.getRight(), 0.0f, false));
            g.fillRect (rule);
            g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.25f), rule.getX(), 0.0f, Theme::accent.withAlpha (0.0f), rule.getRight(), 0.0f, false));
            g.fillRect (rule.expanded (0.0f, 3.0f));
        }
        const float ta = ease ((t - 0.75f) / 0.45f);
        {
            Font caps (FontOptions ("Tahoma", 11.0f, Font::bold));
            caps.setExtraKerningFactor (0.22f);
            g.setFont (caps);
            g.setColour (Theme::dim.brighter (0.25f).withAlpha (ta));
            g.drawText ("VOICE MIXER  /  SOUNDBOARD  /  STUDIO", Rectangle<float> (x0 + 2.0f, 174.0f, r.getWidth() - x0, 16.0f), Justification::centredLeft);
            g.setColour (Theme::text.withAlpha (0.92f * ta));
            g.setFont (Style::font (13.5f, true));
            g.drawText ("A mixer + DAW for your voice on Discord", Rectangle<float> (x0 + 2.0f, 200.0f, r.getWidth() - x0, 18.0f), Justification::centredLeft);
            g.setColour (Theme::dim.withAlpha (ta));
            g.setFont (Style::font (11.5f));
            g.drawText ("Voicemeeter-style routing, FL-style workspace, one light app.", Rectangle<float> (x0 + 2.0f, 220.0f, r.getWidth() - x0, 16.0f), Justification::centredLeft);
        }

        // --- status bar: recessed well with the real loading step + LED progress
        auto bar = Rectangle<float> (0.0f, r.getBottom() - 58.0f, r.getWidth(), 58.0f);
        g.setGradientFill (ColourGradient (Colour (0xff1a1c20), 0.0f, bar.getY(), Colour (0xff111215), 0.0f, bar.getBottom(), false));
        g.fillRect (bar.reduced (1.0f, 0.0f).withTrimmedBottom (1.0f));
        g.setColour (Colours::black.withAlpha (0.8f)); g.drawHorizontalLine ((int) bar.getY(), 1.0f, r.getRight() - 1.0f);
        g.setColour (Colours::white.withAlpha (0.06f)); g.drawHorizontalLine ((int) bar.getY() + 1, 1.0f, r.getRight() - 1.0f);
        auto well = Rectangle<float> (26.0f, bar.getY() + 10.0f, r.getWidth() - 52.0f, 20.0f);
        Style::well (g, well, 3.0f);
        auto ws = well.reduced (8.0f, 0.0f);
        const int lit = jlimit (0, 5, steps);
        auto leds = ws.removeFromRight (5 * 12.0f);
        for (int i = 0; i < 5; ++i)
            Style::led (g, Rectangle<float> (leds.getX() + i * 12.0f + 2.0f, leds.getCentreY() - 3.5f, 7.0f, 7.0f), Theme::accent, i < lit ? 1.0f : 0.0f);
        g.setColour (Theme::accent.withAlpha (0.9f));
        g.setFont (Style::font (11.0f, true));
        g.drawText (step, ws, Justification::centredLeft);
        Style::engraved (g, "v" + JUCEApplication::getInstance()->getApplicationVersion(), Rectangle<int> (28, (int) r.getBottom() - 22, 120, 14), Justification::centredLeft, 10.0f, Theme::dim.withAlpha (0.8f));
        Style::engraved (g, "Developed by Cuppax", Rectangle<int> (0, (int) r.getBottom() - 22, (int) r.getWidth() - 28, 14), Justification::centredRight, 11.0f, Theme::text.withAlpha (0.75f));
    }
    void mouseDown (const juce::MouseEvent&) override { skip(); }
    bool keyPressed (const juce::KeyPress&) override { skip(); return true; }

private:
    double elapsed() const { return (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0; }
    void skip() { if (ready) finish(); else skipRequested = true; }
    void finish()
    {
        if (done) return;
        done = true;
        stopTimer();
        setVisible (false);
        if (onDone) juce::MessageManager::callAsync (onDone);
    }
    void timerCallback() override
    {
        repaint();
        if (! ready) return;
        const double e = elapsed();
        if (skipRequested) { finish(); return; }
        // at least ~1.9 s in total, and a beat after loading finished
        if (fadeStart <= 0.0 && e > juce::jmax (1.9, readyAt + 0.25)) fadeStart = e;
        if (fadeStart > 0.0)
        {
            setAlpha (juce::jlimit (0.0f, 1.0f, 1.0f - (float) ((e - fadeStart) / 0.22)));
            if (e - fadeStart > 0.22) finish();
        }
    }

    juce::Image wordMask;
    double start = 0.0, readyAt = 0.0, fadeStart = 0.0;
    juce::String step { "Starting..." };
    int steps = 0;
    bool ready = false, done = false, skipRequested = false;
};

// Writes Resources/icon-*.png and installer/VoxDeck.ico from the vector logo.
static int makeIcons (const juce::File& root)
{
    auto res = root.getChildFile ("Resources");
    res.createDirectory();
    juce::MemoryOutputStream ico;
    const int sizes[] = { 16, 24, 32, 48, 64, 128, 256 };
    juce::Array<juce::MemoryBlock> pngs;
    for (int s : sizes)
    {
        auto img = Style::renderEmblem (s);
        juce::MemoryOutputStream m;
        juce::PNGImageFormat().writeImageToStream (img, m);
        pngs.add (m.getMemoryBlock());
        if (s == 32 || s == 256 || s == 512)
            res.getChildFile ("icon-" + juce::String (s) + ".png").replaceWithData (m.getData(), m.getDataSize());
    }
    {
        auto big = Style::renderEmblem (512);
        juce::MemoryOutputStream m;
        juce::PNGImageFormat().writeImageToStream (big, m);
        res.getChildFile ("icon-512.png").replaceWithData (m.getData(), m.getDataSize());
    }
    // ICO with PNG-compressed entries (Vista+)
    const int n = (int) std::size (sizes);
    ico.writeShort (0); ico.writeShort (1); ico.writeShort ((short) n);
    int offset = 6 + 16 * n;
    for (int i = 0; i < n; ++i)
    {
        ico.writeByte ((char) (sizes[i] >= 256 ? 0 : sizes[i]));
        ico.writeByte ((char) (sizes[i] >= 256 ? 0 : sizes[i]));
        ico.writeByte (0); ico.writeByte (0);
        ico.writeShort (1); ico.writeShort (32);
        ico.writeInt ((int) pngs[i].getSize());
        ico.writeInt (offset);
        offset += (int) pngs[i].getSize();
    }
    for (auto& p : pngs) ico.write (p.getData(), p.getSize());
    root.getChildFile ("installer").createDirectory();
    return root.getChildFile ("installer").getChildFile ("VoxDeck.ico").replaceWithData (ico.getData(), ico.getDataSize()) ? 0 : 1;
}

// Reads "Show intro on startup" straight from the saved session (read-only), default on.
static bool introEnabled()
{
    auto f = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("session.xml");
    if (auto x = juce::parseXML (f))
        if (auto* ui = x->getChildByName ("UI"))
            return ui->getBoolAttribute ("intro", true);
    return true;
}
class VoxDeckApp : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "VoxDeck"; }
    const juce::String getApplicationVersion() override { return "1.1.0"; }
    bool moreThanOneInstanceAllowed() override
    {
        // test modes run headless next to a normal running copy
        const auto cmd = getCommandLineParameters();
        return cmd.contains ("--selftest") || cmd.contains ("--loadtest") || cmd.contains ("--devtest") || cmd.contains ("--snapshot") || cmd.contains ("--latencytest") || cmd.contains ("--make-icons") || cmd.contains ("--animtest") || cmd.contains ("--stresstest") || cmd.contains ("--presettest");
    }

    void initialise (const juce::String& cmd) override
    {
        if (cmd.contains ("--make-icons"))
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            setApplicationReturnValue (makeIcons (juce::File (args[args.indexOf ("--make-icons") + 1])));
            quit();
            return;
        }
        if (cmd.contains ("--animtest"))
        {
            // checks that UI animation timers tick (no audio engine involved)
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const juce::File out (args[args.indexOf ("--animtest") + 1]);
            animProbe = std::make_unique<juce::Component>();
            animProbe->setSize (100, 100);
            Animator::get().fadeIn (*animProbe, 200);
            animTicker = std::make_unique<AnimTicker>();
            juce::Timer::callAfterDelay (700, [this, out]
            {
                out.replaceWithText ("ticks=" + juce::String (Animator::get().ticks) + " alpha=" + juce::String (animProbe->getAlpha(), 2));
                animTicker.reset();
                animProbe.reset();
                quit();
            });
            return;
        }
        if (cmd.contains ("--snapshot-frame"))
        {
            // the real framed main window, never shown: safe outputs, throwaway session
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            snapshotFile = juce::File (args[args.indexOf ("--snapshot-frame") + 1]);
            auto session = snapshotFile.withFileExtension ("session.xml");
            session.deleteFile();
            Engine::sessionOverride = session;
            Engine::safeOutputs = true;
            MainComponent::headless = true;
            window = std::make_unique<Window> (false);
            if (args.contains ("--workarea"))   // what a maximised window covers on the main monitor
            {
                if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                    window->setBounds (d->userArea);
            }
            else if (args.contains ("--size"))
            {
                const auto sz = args[args.indexOf ("--size") + 1];
                window->setSize (sz.upToFirstOccurrenceOf ("x", false, true).getIntValue(), sz.fromFirstOccurrenceOf ("x", false, true).getIntValue());
            }
            juce::Timer::callAfterDelay (7000, [this]
            {
                Animator::get().finishAll();
                auto img = window->createComponentSnapshot (window->getLocalBounds());
                snapshotFile.deleteFile();
                juce::FileOutputStream os (snapshotFile);
                if (os.openedOk()) juce::PNGImageFormat().writeImageToStream (img, os);
                window.reset();
                quit();
            });
            return;
        }
        if (cmd.contains ("--snapshot-splash"))
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const juce::File out (args[args.indexOf ("--snapshot-splash") + 1]);
            Splash s;
            s.setStep ("Loading session and plugins...");
            s.setStep ("Starting audio devices...");
            s.forcedTime = args.contains ("--at") ? args[args.indexOf ("--at") + 1].getDoubleValue() : 1.3;
            auto img = s.createComponentSnapshot (s.getLocalBounds());
            out.deleteFile();
            juce::FileOutputStream os (out);
            if (os.openedOk()) juce::PNGImageFormat().writeImageToStream (img, os);
            quit();
            return;
        }
        if (cmd.contains ("--latencytest"))
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const int i = args.indexOf ("--latencytest");
            const juce::String type = args.contains ("--type") ? args[args.indexOf ("--type") + 1] : juce::String();
            const int buffer = args.contains ("--buffer") ? args[args.indexOf ("--buffer") + 1].getIntValue() : 0;
            setApplicationReturnValue (runLatencyTest (args[i + 1], juce::File (args[i + 2]), type, buffer));
            quit();
            return;
        }
        if (cmd.contains ("--presettest"))
        {
            // FL .fst import + mic preset library (headless, read-only on FL's own files)
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const int i = args.indexOf ("--presettest");
            const juce::File flDir = args.contains ("--fl-dir") ? juce::File (args[args.indexOf ("--fl-dir") + 1]) : juce::File();
            setApplicationReturnValue (runPresetTest (juce::File (args[i + 1]), flDir));
            quit();
            return;
        }
        if (cmd.contains ("--stresstest"))
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const int i = args.indexOf ("--stresstest");
            const int secs = args.contains ("--seconds") ? args[args.indexOf ("--seconds") + 1].getIntValue() : 20;
            StressOptions o;
            o.seconds = juce::jlimit (3, 120, secs);
            o.safe = args.contains ("--safe");
            o.asioSim = args.contains ("--asio") ? args[args.indexOf ("--asio") + 1].getIntValue() : 0;
            o.ui = ! args.contains ("--no-ui");
            o.rt = ! args.contains ("--no-rt");
            o.oldBridges = args.contains ("--old-bridges");
            setApplicationReturnValue (runStressTest (args[i + 1], juce::File (args[i + 2]), o));
            quit();
            return;
        }
        if (cmd.contains ("--selftest") || cmd.contains ("--loadtest") || cmd.contains ("--devtest"))
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const bool lt = args.contains ("--loadtest");
            const bool dt = args.contains ("--devtest");
            const int i = args.indexOf (dt ? "--devtest" : lt ? "--loadtest" : "--selftest");
            const juce::String flp = args[i + 1];
            const juce::File log (args[i + 2].isNotEmpty() ? args[i + 2] : juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("voxdeck-selftest.txt").getFullPathName());
            setApplicationReturnValue (dt ? runDeviceTest (flp, log) : lt ? runLoadTest (flp, log) : runSelfTest (flp, log));
            quit();
            return;
        }
        if (cmd.contains ("--snapshot"))
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            snapshotFile = juce::File (args[args.indexOf ("--snapshot") + 1]);
            auto session = snapshotFile.withFileExtension ("session.xml");
            if (! cmd.contains ("--keep-session")) session.deleteFile();
            Engine::sessionOverride = session;
            Engine::safeOutputs = true;
            MainComponent::headless = true;
            if (args.contains ("--import-fst"))   // --import-fst <file>: import an FL preset into the MIC chain (the library goes next to the snapshot, never to Documents)
                MicPresets::libraryOverride = snapshotFile.getSiblingFile ("preset-library");
            offscreen = std::make_unique<MainComponent>();
            {
                const auto sz = args[args.indexOf ("--size") + 1];   // e.g. --size 1180x720
                const int w = args.contains ("--size") ? sz.upToFirstOccurrenceOf ("x", false, true).getIntValue() : 1440;
                const int h = args.contains ("--size") ? sz.fromFirstOccurrenceOf ("x", false, true).getIntValue() : 920;
                offscreen->setSize (juce::jmax (800, w), juce::jmax (500, h));
            }
            // --view playlist|rack|pads|playarea   --mixer open|folded   --browser off   --fx off   --demo (sample arrangement)
            {
                const auto view = args.contains ("--view") ? args[args.indexOf ("--view") + 1] : juce::String ("playlist");
                const auto mixer = args.contains ("--mixer") ? args[args.indexOf ("--mixer") + 1] : juce::String ("open");
                const bool noBrowser = args.contains ("--browser") && args[args.indexOf ("--browser") + 1] == "off";
                const bool noFx = args.contains ("--fx") && args[args.indexOf ("--fx") + 1] == "off";
                const bool demo = args.contains ("--demo");
                SpectrumComp::demo = demo;
                juce::Timer::callAfterDelay (6500, [this, view, mixer, noBrowser, noFx, demo]
                {
                    auto& mc = *offscreen;
                    if (demo)
                    {
                        auto& arr = mc.engine.arrangement;
                        const juce::File dir ("C:/Program Files/Image-Line/FL Studio 21/Data/Patches/Packs/Legacy/Drums/Dance");
                        int k = 0;
                        for (auto& p : mc.engine.soundboard.pads)
                        {
                            if (! p.file.existsAsFile() || p.file.getSize() < 400000) continue;   // a few longer tracks
                            arr.addFile (p.file, k, 4.0 * k, mc.engine.soundboard.formats, p.colour.brighter (0.5f));
                            if (++k >= 3) break;
                        }
                        for (int b = 0; b < 8; ++b)
                        {
                            arr.addFile (dir.getChildFile ("Basic 808 Kick.wav"), 4, b * 2.0, mc.engine.soundboard.formats, juce::Colour (0xffc96a3d));
                            arr.addFile (dir.getChildFile ("Basic 808 Snare.wav"), 5, b * 2.0 + 1.0, mc.engine.soundboard.formats, juce::Colour (0xff6b5b95));
                        }
                        arr.loopStart = 0.0; arr.loopEnd = 8.0; arr.loopOn = true;
                        mc.getPlaylist().changed();
                        mc.engine.playlist.setPositionBeats (5.5);
                    }
                    if (mixer == "folded") mc.setPanel (ToolbarComp::PanelMixer, false);
                    if (noBrowser) mc.setPanel (ToolbarComp::PanelBrowser, false);
                    if (noFx) mc.setPanel (ToolbarComp::PanelFx, false);
                    // panes: playlist is always there; rack docks beside it, the Play Area drawer slides up from the bottom
                    if (view == "rack" || view == "all") { mc.openPane (ToolbarComp::ViewRack); mc.getBoard().setRackView (true); mc.getBoard().demoPlaying(); }
                    else if (view == "pads") { mc.openPane (ToolbarComp::ViewRack); mc.getBoard().setRackView (false); mc.getBoard().demoPlaying(); }
                    if (view == "playarea" || view == "all") mc.openPane (ToolbarComp::ViewPlayArea);
                    mc.settleLayout();
                });
            }
            if (cmd.contains ("--play-area"))
                juce::Timer::callAfterDelay (6000, [this]
                {
                    // show the Play Area with a sound loaded, a region picked and a note playing
                    for (auto& p : offscreen->engine.soundboard.pads)
                        if (p.file.existsAsFile() && p.file.hasFileExtension ("mp3;wav"))
                        {
                            offscreen->openPadInPlayArea (p.uid);
                            break;
                        }
                    auto& lab = offscreen->engine.lab;
                    lab.params.regionStart = 0.08f;
                    lab.params.regionEnd = 0.72f;
                    lab.play();
                });
            juce::Timer::callAfterDelay (9000, [this, args]
            {
                if (args.contains ("--import-fst"))
                    offscreen->getChain().importPresetFiles (juce::StringArray (args[args.indexOf ("--import-fst") + 1]));
                if (args.contains ("--clip-window") && ! offscreen->engine.arrangement.clips.empty())
                {
                    auto& cl = offscreen->engine.arrangement.clips.front();
                    cl.pitchSemis = 3; cl.fadeInSec = 0.25; cl.fadeOutSec = 0.8; cl.pan = -0.3f; cl.normalize = true; cl.normGain = 1.4f;
                    auto si = offscreen->renderSoundSettings();
                    juce::FileOutputStream sos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-sound.png"));
                    if (sos.openedOk()) { sos.setPosition (0); sos.truncate(); juce::PNGImageFormat().writeImageToStream (si, sos); }
                    auto ci = offscreen->getPlaylist().renderClipSettings (cl.id);
                    juce::FileOutputStream cos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-clip.png"));
                    if (cos.openedOk()) { cos.setPosition (0); cos.truncate(); juce::PNGImageFormat().writeImageToStream (ci, cos); }
                    offscreen->getPlaylist().changed();
                }
                if (args.contains ("--tips"))
                {
                    // the rich tooltips, drawn side by side (they can't appear in an offscreen snapshot)
                    auto& lf = offscreen->getLookAndFeel();
                    juce::StringArray tips { offscreen->engine.glitchTooltip(),
                                             "# LATENCY\n@g|You hear yourself (A1)|16.7 ms\n@a|Discord hears you (B1)|34.9 ms\n@d|Buffer (per block)|5.3 ms\n@d|Driver / interface|6.1 ms\n@d|B1 bridge|29.0 ms\n~Biggest part: the B1 bridge.\n~Click for one-click fixes.",
                                             "A plain tooltip wraps nicely too: this one is long enough to need a second line, so it shows the word wrap at the maximum width." };
                    int x = 10, h = 0;
                    std::vector<juce::Rectangle<int>> rs;
                    for (auto& t : tips) { auto b = lf.getTooltipBounds (t, { 0, 0 }, { 0, 0, 4000, 4000 }); rs.push_back (b.withPosition (x, 10)); x += b.getWidth() + 14; h = juce::jmax (h, b.getHeight()); }
                    juce::Image img (juce::Image::ARGB, x, h + 20, true);
                    {
                        juce::Graphics g (img);   // (Direct2D: the drawing lands when this goes out of scope)
                        g.fillAll (juce::Colour (0xff2a2d32));
                        for (size_t i = 0; i < rs.size(); ++i)
                        {
                            juce::Graphics::ScopedSaveState ss (g);
                            g.setOrigin (rs[i].getPosition());
                            lf.drawTooltip (g, tips[(int) i], rs[i].getWidth(), rs[i].getHeight());
                        }
                    }
                    juce::FileOutputStream tos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-tips.png"));
                    if (tos.openedOk()) { tos.setPosition (0); tos.truncate(); juce::PNGImageFormat().writeImageToStream (img, tos); }
                }
                MainComponent::headlessLog.add ("ui frames: " + juce::String (offscreen->frameCount) + ", animator frames: " + juce::String (Animator::get().ticks) + (Animator::get().busy() ? " (still animating)" : " (settled)"));
                Animator::get().shutdown();
                auto img = offscreen->createComponentSnapshot (offscreen->getLocalBounds());
                juce::FileOutputStream os (snapshotFile);
                if (os.openedOk()) { os.setPosition (0); os.truncate(); juce::PNGImageFormat().writeImageToStream (img, os); }
                snapshotFile.withFileExtension ("txt").replaceWithText (MainComponent::headlessLog.joinIntoString (juce::newLine) + juce::newLine + "STATUS " + offscreen->engine.statusText());
                offscreen.reset();
                quit();
            });
            return;
        }
        const bool minimized = cmd.contains ("--minimized");
        if (! minimized && introEnabled())
        {
            splash = std::make_unique<Splash>();
            splash->onDone = [this] { splash.reset(); showWindow(); };
            splash->open();
            MainComponent::loadStep = [this] (const juce::String& s) { if (splash != nullptr) splash->setStep (s); };
            splash->setStep ("Starting...");   // paints the splash right now
            juce::MessageManager::callAsync ([this]   // then load (audio starts in here); a posted message, not a timer callback
            {
                window = std::make_unique<Window> (false);
                tray = std::make_unique<Tray> (*this);
                MainComponent::loadStep = nullptr;
                if (splash != nullptr) splash->setReady(); else showWindow();
            });
            return;
        }
        window = std::make_unique<Window> (! minimized);
        tray = std::make_unique<Tray> (*this);
    }
    std::unique_ptr<Splash> splash;
    std::unique_ptr<juce::Component> animProbe;
    struct AnimTicker : juce::Timer { AnimTicker() { startTimer (16); } void timerCallback() override { if (Animator::get().busy()) Animator::get().tick(); } };
    std::unique_ptr<AnimTicker> animTicker;
    juce::File snapshotFile;
    std::unique_ptr<MainComponent> offscreen;
    void shutdown() override { splash.reset(); tray.reset(); offscreen.reset(); window.reset(); Animator::get().shutdown(); }
    void systemRequestedQuit() override { quit(); }
    void anotherInstanceStarted (const juce::String&) override { showWindow(); }

    void showWindow()
    {
        if (window == nullptr) return;
        window->setVisible (true);
        window->setMinimised (false);
        window->toFront (true);
    }

    MainComponent* main() const { return window ? dynamic_cast<MainComponent*> (window->getContentComponent()) : nullptr; }

    // Minimise goes to the tray; the audio keeps running and the UI stops drawing.
    class Window : public juce::DocumentWindow
    {
    public:
        explicit Window (bool show) : DocumentWindow ("VoxDeck", juce::Colour (0xff121419), DocumentWindow::allButtons)
        {
            setContentOwned (new MainComponent(), true);   // this also makes VoxLookAndFeel the default
            // our own frame: drawn title bar + keys, but Windows still gets real caption / button / edge hit-tests
            // (JUCE 8 maps them in WM_NCHITTEST), so dragging, Aero Snap, Win+arrows and maximise-to-work-area all work
            setUsingNativeTitleBar (false);
            setTitleBarHeight (32);
            sendLookAndFeelChange();
            tray.onClick = [this] { setVisible (false); };
            juce::Component::addAndMakeVisible (tray);
            setResizable (true, false);
            setResizeLimits (1180 + 8, 720 + 30 + 8, 4000, 3000);
            setIcon (Style::renderEmblem (64));
            centreWithSize (getWidth(), getHeight());
            setVisible (show);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
        void minimiseButtonPressed() override
        {
            auto* mc = dynamic_cast<MainComponent*> (getContentComponent());
            if (mc != nullptr && mc->engine.minimiseToTray) setVisible (false);   // Menu > Minimise to tray
            else setMinimised (true);
        }
        void resized() override
        {
            DocumentWindow::resized();
            if (auto* m = dynamic_cast<FrameButton*> (getMinimiseButton()))
            {
                tray.setBounds (m->getBounds().translated (-m->getWidth(), 0));
                tray.faceTop = m->faceTop; tray.faceH = m->faceH; tray.faceRightPad = m->faceRightPad;
                tray.getProperties().set ("faceX", m->getProperties()["faceX"]);
            }
            tray.toFront (false);
        }
        WindowControlKind findControlAtPoint (juce::Point<float> p) const override
        {
            if (tray.isVisible() && tray.getBounds().toFloat().contains (p)) return WindowControlKind::client;   // our extra key is clickable
            if (auto k = Style::frameKeyAt (*this, p)) return *k;   // keys win over the resize border, edge to edge
            return DocumentWindow::findControlAtPoint (p);
        }
        FrameButton tray { 8 };
    };

    class Tray : public juce::SystemTrayIconComponent
    {
    public:
        explicit Tray (VoxDeckApp& a) : app (a)
        {
            auto img = Style::renderEmblem (32);
            setIconImage (img, img);
            setIconTooltip ("VoxDeck - click to show");
        }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu()) { app.showWindow(); return; }
            auto* mc = app.main();
            juce::PopupMenu m;
            m.addItem (1, "Show VoxDeck");
            if (mc != nullptr)
            {
                m.addItem (2, "Mute mic", true, mc->engine.strips[StripMic].mute.load());
                m.addItem (3, "Stop all sounds");
                m.addItem (5, "Close all plugin windows");
            }
            m.addSeparator();
            m.addItem (4, "Quit");
            m.showMenuAsync ({}, [this] (int r)
            {
                auto* mc2 = app.main();
                if (r == 1) app.showWindow();
                else if (r == 2 && mc2) { auto& mu = mc2->engine.strips[StripMic].mute; mu = ! mu.load(); mc2->engine.markDirty(); }
                else if (r == 3 && mc2) mc2->engine.soundboard.stopAll();
                else if (r == 5 && mc2) mc2->closeAllPluginWindows();
                else if (r == 4) app.systemRequestedQuit();
            });
        }
    private:
        VoxDeckApp& app;
    };

private:
    std::unique_ptr<Window> window;
    std::unique_ptr<Tray> tray;
};

START_JUCE_APPLICATION (VoxDeckApp)
