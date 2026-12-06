#include <JuceHeader.h>
#include "MainComponent.h"
#include "SelfTest.h"
#include "PluginManager.h"
#include "Style.h"
#include "Anim.h"
#include "CrashHandler.h"
#include "Storage.h"
std::size_t processPrivateBytes();   // ProcStats.cpp
extern "C" __declspec(dllimport) int __stdcall AllowSetForegroundWindow (unsigned long processId);   // user32
#include "SetupWizard.h"
#include "WinFrame.h"
#include "SplashWindow.h"
#include "Mashup.h"
#include "MashupUi.h"
#include "StemsUi.h"

//==============================================================================
// Intro: a power-on sequence on a brushed plate. The emblem's LED bars sweep up and the tile powers on with a glow,
// the wordmark arrives letter by letter and gets a chrome shine, a glass reflection crosses the plate, and a VU bar
// shows the real loading steps. ~2.2 s; click or any key skips it. Audio starts while it's up.
// Static art (plate, grain, vignette, watermark, wordmark) is rendered once at the screen's scale; frames only composite.
// The splash runs in its own window on its own thread (SplashWindow), so it keeps animating while the message thread
// is busy loading. That thread only composites: every image here is a software image and all text is pre-rendered
// on the message thread (fonts and Direct2D images stay off the splash thread).
class Splash : public juce::Component
{
public:
    Splash()
    {
        setSize (640, 360);
        setOpaque (true);
        start = juce::Time::getMillisecondCounterHiRes();
    }
    ~Splash() override { window.reset(); }   // joins the splash thread before anything it reads goes away

    void open()
    {
        float scale = 1.0f;
        if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            scale = (float) d->scale * juce::Desktop::getInstance().getGlobalScaleFactor();
        buildLayers (scale);
        {
            const juce::ScopedLock sl (lock);
            stepImg = textImage (step, stepFont(), stepColour(), stepBox(), scale);
            stepScale = scale;
        }
        window = std::make_unique<SplashWindow> (getWidth(), getHeight(), scale,
                                                 [this, scale] (juce::Graphics& g, juce::uint8& alpha) { return renderFrame (g, alpha, scale); },
                                                 [this] { skipRequested = true; });
        window->open();
    }

    // message thread
    void setStep (const juce::String& s)
    {
        const juce::ScopedLock sl (lock);
        step = s;
        ++steps;
        if (stepScale > 0.0f) stepImg = textImage (step, stepFont(), stepColour(), stepBox(), stepScale);
        stepTimes.add (juce::String (elapsed(), 2) + " s  " + s);
    }
    void setReady()
    {
        const juce::ScopedLock sl (lock);
        ready = true;
        readyAt = elapsed();
        step = "Ready";
        steps = totalSteps;
        if (stepScale > 0.0f) stepImg = textImage (step, stepFont(), stepColour(), stepBox(), stepScale);
        stepTimes.add (juce::String (readyAt, 2) + " s  Ready");
    }
    juce::StringArray loadTimes() const { const juce::ScopedLock sl (lock); return stepTimes; }
    juce::String frameStats() const { return juce::String (framesDrawn.load()) + " frames in " + juce::String (elapsed(), 2) + " s, longest gap " + juce::String (maxFrameGapMs.load(), 1) + " ms"; }

    void requestSkip() { skipRequested = true; }   // tests: same as a click
    std::function<void()> onDone;      // posted to the message thread once the splash has faded out
    std::function<void()> onPowerOn;   // optional quiet tick (off by default; the app decides), posted too
    double forcedTime = -1.0;          // snapshots
    static constexpr int totalSteps = 5;

    // snapshots (and any message-thread paint): same frame, drawn here
    void paint (juce::Graphics& g) override
    {
        const float scale = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
        buildLayers (scale);
        {
            const juce::ScopedLock sl (lock);
            if (std::abs (stepScale - scale) > 0.01f) { stepImg = textImage (step, stepFont(), stepColour(), stepBox(), scale); stepScale = scale; }
        }
        drawFrame (g, (float) (forcedTime >= 0.0 ? forcedTime : elapsed()), scale);
    }

private:
    // splash thread: timing (power-on tick, ready, skip, fade-out), then the frame
    bool renderFrame (juce::Graphics& g, juce::uint8& alpha, float scale)
    {
        const double e = elapsed();
        if (lastFrameAt > 0.0) maxFrameGapMs = juce::jmax (maxFrameGapMs.load(), (e - lastFrameAt) * 1000.0);
        lastFrameAt = e;
        ++framesDrawn;
        if (! tickDone && e > 0.9) { tickDone = true; if (onPowerOn) juce::MessageManager::callAsync (onPowerOn); }
        bool isReady = false;
        double readyTime = 0.0;
        {
            const juce::ScopedLock sl (lock);
            isReady = ready;
            readyTime = readyAt;
        }
        float a = 1.0f;
        if (isReady)
        {
            if (skipRequested) return finish();
            // ~2.2 s in total, and a beat after loading finished
            if (fadeStart <= 0.0 && e > juce::jmax (2.2, readyTime + 0.3)) fadeStart = e;
            if (fadeStart > 0.0)
            {
                a = juce::jlimit (0.0f, 1.0f, 1.0f - (float) ((e - fadeStart) / 0.25));
                if (e - fadeStart > 0.25) return finish();
            }
        }
        drawFrame (g, (float) e, scale);
        alpha = (juce::uint8) juce::roundToInt (a * 255.0f);
        return true;
    }
    bool finish()
    {
        if (! done.exchange (true) && onDone) juce::MessageManager::callAsync (onDone);
        return false;
    }

    void drawFrame (juce::Graphics& g, const float t, const float scale)
    {
        using namespace juce;
        auto r = getLocalBounds().toFloat();
        auto ease = [] (float x) { x = jlimit (0.0f, 1.0f, x); return 1.0f - std::pow (1.0f - x, 3.0f); };
        auto back = [] (float x) { x = jlimit (0.0f, 1.0f, x); const float c1 = 1.5f, c3 = c1 + 1.0f; return 1.0f + c3 * std::pow (x - 1.0f, 3.0f) + c1 * std::pow (x - 1.0f, 2.0f); };

        // --- plate fades up from black
        g.fillAll (Colours::black);
        g.setOpacity (ease (t / 0.30f));
        g.drawImage (backdrop, r);
        g.setOpacity (1.0f);

        // a slow teal beam behind the emblem
        {
            const float ba = ease ((t - 0.2f) / 0.8f);
            g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.10f * ba), 140.0f, 150.0f, Colours::transparentBlack, 140.0f + 240.0f, 150.0f, true));
            g.fillRect (r.withTrimmedBottom (58.0f));
        }

        // --- emblem: pops in, bars sweep up from the bridge, then the tile powers on
        const float pop = back ((t - 0.08f) / 0.42f);
        const float es = 168.0f * (0.7f + 0.3f * pop);
        auto em = Rectangle<float> (es, es).withCentre ({ 140.0f, 150.0f });
        const float lit = ease ((t - 0.30f) / 0.60f);
        const float flash = t > 0.9f ? std::exp (-(t - 0.9f) / 0.18f) : 0.0f;   // power-on surge
        const float glow = jlimit (0.0f, 1.0f, (t - 0.85f) / 0.25f) * (0.55f + 0.12f * std::sin ((t - 1.0f) * 2.6f)) + 0.8f * flash;
        if (const float ea = jlimit (0.0f, 1.0f, (t - 0.08f) / 0.18f); ea > 0.0f)
        {
            // drawn into a software scratch image, then faded in (a transparency layer would be a Direct2D image)
            const auto area = Rectangle<float> (0.0f, 10.0f, 280.0f, 280.0f);   // centred on the emblem, halo included
            const int side = roundToInt (area.getWidth() * scale);
            if (emblemImg.getWidth() != side) emblemImg = Image (Image::ARGB, side, side, true, SoftwareImageType());
            else emblemImg.clear (emblemImg.getBounds());
            {
                Graphics eg (emblemImg);
                eg.addTransform (AffineTransform::translation (-area.getX(), -area.getY()).scaled (scale));
                Style::logoEmblem (eg, em, jlimit (0.0f, 1.0f, glow), lit);
            }
            g.setOpacity (ea);
            g.drawImage (emblemImg, area);
            g.setOpacity (1.0f);
        }
        if (flash > 0.01f)
        {
            g.setGradientFill (ColourGradient (Theme::accent.brighter (0.6f).withAlpha (0.35f * flash), em.getCentreX(), em.getCentreY(),
                                               Colours::transparentBlack, em.getCentreX() + es * 0.9f, em.getCentreY(), true));
            g.fillEllipse (em.expanded (es * 0.4f));
        }

        // --- wordmark: letters arrive one by one (rise + fade), then a chrome shine runs across
        const float x0 = 252.0f, wh = 62.0f;
        auto wm = Rectangle<float> ((float) wordImg.getWidth() / scale, wh).withPosition (x0, 92.0f);
        for (int i = 0; i < letters.size(); ++i)
        {
            const float la = ease ((t - (0.55f + 0.065f * (float) i)) / 0.26f);
            if (la <= 0.0f) continue;
            auto col = letters[i];
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (Rectangle<float> (wm.getX() + col.getStart(), wm.getY() - 12.0f, col.getLength(), wm.getHeight() + 24.0f).toNearestInt());
            g.setOpacity (la);
            g.drawImage (wordImg, wm.translated (0.0f, (1.0f - la) * 10.0f));
        }
        const float shine = (t - 1.15f) / 0.55f;
        if (shine > 0.0f && shine < 1.0f)
        {
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (wordMask, AffineTransform::scale (1.0f / scale).translated (wm.getX(), wm.getY()));
            const float x = wm.getX() - 60.0f + shine * (wm.getWidth() + 120.0f);
            ColourGradient cg (Colours::transparentWhite, x - 30.0f, wm.getY(), Colours::transparentWhite, x + 30.0f, wm.getBottom(), false);
            cg.addColour (0.5, Colours::white.withAlpha (0.7f));
            g.setGradientFill (cg);
            g.fillRect (wm);
        }
        // glowing rule that draws itself under the wordmark
        const float ruleW = (r.getWidth() - x0 - 40.0f) * ease ((t - 0.95f) / 0.45f);
        if (ruleW > 1.0f)
        {
            auto rule = Rectangle<float> (x0 + 2.0f, 164.0f, ruleW, 2.0f);
            g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.9f), rule.getX(), 0.0f, Theme::accent.withAlpha (0.0f), rule.getRight(), 0.0f, false));
            g.fillRect (rule);
            g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.25f), rule.getX(), 0.0f, Theme::accent.withAlpha (0.0f), rule.getRight(), 0.0f, false));
            g.fillRect (rule.expanded (0.0f, 3.0f));
        }
        {
            const float da = ease ((t - 1.05f) / 0.4f), ta = ease ((t - 1.2f) / 0.45f);
            // the caption lines are pre-rendered text (no fonts on the splash thread)
            g.setOpacity (da);
            g.drawImage (capsImg, capsBox());
            g.setOpacity (ta);
            g.drawImage (tagImg, tagBox().translated (0.0f, (1.0f - ta) * 4.0f));
            g.drawImage (descImg, descBox().translated (0.0f, (1.0f - ta) * 4.0f));
            g.setOpacity (1.0f);
        }

        // --- glass reflection: a soft diagonal band crossing the whole plate once
        {
            const float gs = (t - 1.35f) / 0.7f;
            if (gs > 0.0f && gs < 1.0f)
            {
                const float cx = -200.0f + gs * (r.getWidth() + 400.0f);
                ColourGradient cg (Colours::transparentWhite, cx - 90.0f, 0.0f, Colours::transparentWhite, cx + 30.0f, r.getHeight() * 0.6f, false);
                cg.addColour (0.5, Colours::white.withAlpha (0.07f * std::sin (gs * MathConstants<float>::pi)));
                g.setGradientFill (cg);
                g.fillRect (r.withTrimmedBottom (58.0f));
            }
        }

        // --- status bar: the real loading step + a VU meter that fills with it
        auto bar = Rectangle<float> (0.0f, r.getBottom() - 58.0f, r.getWidth(), 58.0f);
        auto well = Rectangle<float> (26.0f, bar.getY() + 10.0f, r.getWidth() - 52.0f, 20.0f);
        auto ws = well.reduced (8.0f, 0.0f);
        Image stepI;
        int stepsNow = 0;
        {
            const ScopedLock sl (lock);
            stepI = stepImg;
            stepsNow = steps;
        }
        const float target = (float) jlimit (0, totalSteps, stepsNow) / (float) totalSteps;
        const float fill = forcedTime >= 0.0 ? target : (vu += (target - vu) * 0.18f);
        auto meter = ws.removeFromRight (ws.getWidth() * 0.42f).reduced (0.0f, 6.0f);
        const int segs = 28;
        const float sw = meter.getWidth() / segs;
        const float sa = ease ((t - 0.1f) / 0.3f);
        for (int i = 0; i < segs; ++i)
        {
            const float pos = (float) (i + 1) / segs;
            const auto col = pos > 0.93f ? Theme::accent2 : Theme::accent;
            auto cell = Rectangle<float> (meter.getX() + i * sw + 0.6f, meter.getY(), sw - 1.2f, meter.getHeight());
            const float on = jlimit (0.0f, 1.0f, (fill - (float) i / segs) * segs);
            g.setColour (col.withAlpha (0.10f * sa));
            g.fillRect (cell);
            if (on > 0.0f)
            {
                g.setColour (col.withAlpha (0.25f * on * sa));
                g.fillRect (cell.expanded (0.8f));
                g.setGradientFill (ColourGradient (col.brighter (0.5f).withAlpha (on * sa), 0.0f, cell.getY(), col.withAlpha (on * sa), 0.0f, cell.getBottom(), false));
                g.fillRect (cell);
            }
        }
        g.setOpacity (sa);
        g.drawImage (stepI, stepBox());
        g.setOpacity (1.0f);
    }

    // the boxes the pre-rendered text sits in (same places the text used to be drawn)
    static constexpr float textX = 254.0f;
    juce::Rectangle<float> capsBox() const { return { textX, 174.0f, (float) getWidth() - textX + 2.0f, 16.0f }; }
    juce::Rectangle<float> tagBox() const  { return { textX, 200.0f, (float) getWidth() - textX + 2.0f, 18.0f }; }
    juce::Rectangle<float> descBox() const { return { textX, 220.0f, (float) getWidth() - textX + 2.0f, 16.0f }; }
    juce::Rectangle<float> stepBox() const
    {
        auto ws = juce::Rectangle<float> (26.0f, (float) getHeight() - 58.0f + 10.0f, (float) getWidth() - 52.0f, 20.0f).reduced (8.0f, 0.0f);
        ws.removeFromRight (ws.getWidth() * 0.42f);
        return ws.withTrimmedRight (10.0f);
    }
    static juce::Font stepFont() { return Style::font (11.0f, true); }
    static juce::Colour stepColour() { return Theme::accent.withAlpha (0.9f); }
    static juce::Image textImage (const juce::String& text, const juce::Font& f, juce::Colour c, juce::Rectangle<float> box, float scale)
    {
        juce::Image img (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (box.getWidth() * scale)), juce::jmax (1, juce::roundToInt (box.getHeight() * scale)), true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        g.setColour (c);
        g.setFont (f);
        g.drawText (text, juce::Rectangle<float> (box.getWidth(), box.getHeight()), juce::Justification::centredLeft, true);
        return img;
    }

    void buildLayers (float scale)
    {
        using namespace juce;
        if (backdrop.isValid() && std::abs (scale - builtScale) < 0.01f) return;
        builtScale = scale;
        auto r = getLocalBounds().toFloat();
        backdrop = Image (Image::RGB, roundToInt (r.getWidth() * scale), roundToInt (r.getHeight() * scale), true, SoftwareImageType());
        {
            Graphics g (backdrop);
            g.addTransform (AffineTransform::scale (scale));
            Style::brushed (g, r, Colour (0xff262a30));
            g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.06f), r.getX(), r.getY(), Colours::black.withAlpha (0.5f), r.getRight(), r.getBottom(), false));
            g.fillRect (r);
            g.setTiledImageFill (Style::noiseTile(), 0, 0, 0.35f);   // grain
            g.fillRect (r);
            {   // big faint emblem watermark on the right edge
                Graphics::ScopedSaveState ss (g);
                g.reduceClipRegion (r.toNearestInt());
                g.beginTransparencyLayer (0.035f);
                Style::logoEmblem (g, Rectangle<float> (300.0f, 300.0f).withCentre ({ r.getRight() - 40.0f, r.getCentreY() - 10.0f }), 0.0f, 1.0f);
                g.endTransparencyLayer();
            }
            // vignette
            g.setGradientFill (ColourGradient (Colours::transparentBlack, r.getCentreX(), r.getCentreY() - 20.0f,
                                               Colours::black.withAlpha (0.55f), r.getX() - 20.0f, r.getY() - 40.0f, true));
            g.fillRect (r);
            // bevelled frame
            g.setColour (Colours::black);
            g.drawRect (r, 1.0f);
            g.setColour (Colours::white.withAlpha (0.12f));
            g.drawLine (r.getX() + 1.0f, r.getY() + 1.5f, r.getRight() - 1.0f, r.getY() + 1.5f, 1.0f);
            Style::screws (g, r, 10.0f);
            // the status bar recess and its well
            auto bar = Rectangle<float> (0.0f, r.getBottom() - 58.0f, r.getWidth(), 58.0f);
            g.setGradientFill (ColourGradient (Colour (0xff1a1c20), 0.0f, bar.getY(), Colour (0xff111215), 0.0f, bar.getBottom(), false));
            g.fillRect (bar.reduced (1.0f, 0.0f).withTrimmedBottom (1.0f));
            g.setColour (Colours::black.withAlpha (0.8f)); g.drawHorizontalLine ((int) bar.getY(), 1.0f, r.getRight() - 1.0f);
            g.setColour (Colours::white.withAlpha (0.06f)); g.drawHorizontalLine ((int) bar.getY() + 1, 1.0f, r.getRight() - 1.0f);
            Style::well (g, Rectangle<float> (26.0f, bar.getY() + 10.0f, r.getWidth() - 52.0f, 20.0f), 3.0f);
            Style::engraved (g, "v" + JUCEApplication::getInstance()->getApplicationVersion(), Rectangle<int> (28, (int) r.getBottom() - 22, 120, 14), Justification::centredLeft, 10.0f, Theme::dim.withAlpha (0.8f));
            Style::engraved (g, "Developed by Cuppax", Rectangle<int> (0, (int) r.getBottom() - 22, (int) r.getWidth() - 28, 14), Justification::centredRight, 11.0f, Theme::text.withAlpha (0.75f));
        }
        // the wordmark, once, plus a mask for the shine and the letters' columns for the reveal
        const float wh = 62.0f, ww = std::ceil (Style::wordmarkWidth (wh)) + 6.0f;
        wordImg = Image (Image::ARGB, roundToInt (ww * scale), roundToInt (wh * scale), true, SoftwareImageType());
        {
            Graphics g (wordImg);
            g.addTransform (AffineTransform::scale (scale));
            Style::logoWordmark (g, { 0.0f, 0.0f, ww, wh }, 1.0f);
        }
        wordMask = wordImg;
        letters = Style::wordmarkLetters ({ 0.0f, 0.0f, ww, wh });

        // the three caption lines, pre-rendered
        Font caps (FontOptions ("Tahoma", 11.0f, Font::bold));
        caps.setExtraKerningFactor (0.22f);
        capsImg = textImage ("VOICE MIXER  /  SOUNDBOARD  /  STUDIO", caps, Theme::dim.brighter (0.25f), capsBox(), scale);
        tagImg = textImage ("A mixer + DAW for your voice on Discord", Style::font (13.5f, true), Theme::text.withAlpha (0.92f), tagBox(), scale);
        descImg = textImage ("Voicemeeter-style routing, FL-style workspace, one light app.", Style::font (11.5f), Theme::dim, descBox(), scale);
    }

    double elapsed() const { return (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0; }

    std::unique_ptr<SplashWindow> window;
    juce::Image backdrop, wordImg, wordMask, capsImg, tagImg, descImg;   // message thread builds, splash thread reads
    juce::Image emblemImg;                                               // splash thread's scratch
    juce::Array<juce::Range<float>> letters;
    float builtScale = 0.0f, vu = 0.0f;
    double start = 0.0, fadeStart = 0.0;

    juce::CriticalSection lock;          // guards step / stepImg / steps / ready / readyAt / stepTimes
    juce::String step { "Starting..." };
    juce::Image stepImg;
    float stepScale = 0.0f;
    int steps = 0;
    bool ready = false;
    double readyAt = 0.0;
    juce::StringArray stepTimes;

    std::atomic<bool> skipRequested { false }, done { false };
    bool tickDone = false;
    std::atomic<int> framesDrawn { 0 };
    std::atomic<double> maxFrameGapMs { 0.0 };
    double lastFrameAt = 0.0;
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
static int savedSkin()
{
    auto f = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("session.xml");
    if (auto x = juce::parseXML (f))
        if (auto* ui = x->getChildByName ("UI"))
            return ui->getIntAttribute ("skin", 0);
    return 0;
}
static bool introTickEnabled()
{
    auto f = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("session.xml");
    if (auto x = juce::parseXML (f))
        if (auto* ui = x->getChildByName ("UI"))
            return ui->getBoolAttribute ("introTick", false);
    return false;
}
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
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }   // CMakeLists.txt VERSION
    bool moreThanOneInstanceAllowed() override
    {
        // test modes run headless next to a normal running copy
        const auto cmd = getCommandLineParameters();
        // a second normal launch hands over to the running copy (JUCE messages it, anotherInstanceStarted brings the window
        // forward). We're the foreground process here, so let the running copy take the focus (ASFW_ANY).
        AllowSetForegroundWindow ((unsigned long) -1);
        return cmd.contains ("--scan-plugin") || cmd.contains ("--sandbox-ui") || cmd.contains ("--selftest") || cmd.contains ("--loadtest") || cmd.contains ("--devtest") || cmd.contains ("--snapshot") || cmd.contains ("--latencytest") || cmd.contains ("--make-icons") || cmd.contains ("--animtest") || cmd.contains ("--stresstest") || cmd.contains ("--crashtest") || cmd.contains ("--uifuzz") || cmd.contains ("--menutest") || cmd.contains ("--presettest")
            || cmd.contains ("--tone") || cmd.contains ("--apptest") || cmd.contains ("--extrastest") || cmd.contains ("--controltest") || cmd.contains ("--snapshot-guide") || cmd.contains ("--splashtest");
    }

    void initialise (const juce::String& cmd) override
    {
        // VoxDeck.exe --quit with no VoxDeck running (a running one got it through anotherInstanceStarted): nothing to do
        if (cmd.contains ("--quit")) { quit(); return; }
        if (cmd.contains ("--scan-plugin"))
        {
            // child process of the plugin scanner: describe one file, write the result, exit (a crash only ends this process)
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const int i = args.indexOf ("--scan-plugin");
            const juce::String path = args[i + 1];
            const juce::File out (args[i + 2]);
            // once the message loop runs (some plugins post messages while they load)
            juce::MessageManager::callAsync ([this, path, out]
            {
                setApplicationReturnValue (PluginManager::runScanChild (path, out));
                quit();
            });
            return;
        }
        {
            // crash dumps (test runs write theirs next to their log, never into the real folder)
            const bool test = moreThanOneInstanceAllowed();
            CrashHandler::install ("VoxDeck " + getApplicationVersion() + " built " + juce::String (__DATE__) + " " + juce::String (__TIME__),
                                   test ? juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("VoxDeck-test-crashes") : juce::File());
        }
        if (cmd.contains ("--crashtest"))
        {
            // --crashtest av|param|abort|terminate "<folder>": proves the dump handler works
            auto args = juce::StringArray::fromTokens (cmd, true);
            for (auto& a : args) a = a.unquoted();
            const auto kind = args[args.indexOf ("--crashtest") + 1];
            CrashHandler::install ("crashtest", juce::File (args[args.indexOf ("--crashtest") + 2]));
            if (kind == "param") { char buf[4]; strcpy_s (buf, 4, "too long for it"); }
            else if (kind == "abort") std::abort();
            else if (kind == "terminate") std::terminate();
            else { volatile int* p = nullptr; *p = 1; }
            quit();
            return;
        }
        if (cmd.contains ("--uifuzz"))
        {
            // --uifuzz "<log>" [seconds] [seed]: random valid actions on the real window. Silent devices, temp session.
            auto args = juce::StringArray::fromTokens (cmd, true);
            for (auto& a : args) a = a.unquoted();
            const int i = args.indexOf ("--uifuzz");
            fuzzLog = juce::File (args[i + 1]);
            fuzzSeconds = juce::jmax (10, args[i + 2].getIntValue() > 0 ? args[i + 2].getIntValue() : 600);
            fuzzRandom.setSeed (args[i + 3].getLargeIntValue() != 0 ? args[i + 3].getLargeIntValue() : juce::Time::currentTimeMillis());
            if (args.contains ("--only")) for (auto& k : juce::StringArray::fromTokens (args[args.indexOf ("--only") + 1], ",", "")) fuzzOnly.add (k.getIntValue());
            CrashHandler::install ("uifuzz", fuzzLog.getParentDirectory());
            Guide::dryRun = true;   // the wizard never opens / tests devices or touches the registry here
            fuzzLogger = std::make_unique<juce::FileLogger> (fuzzLog.withFileExtension ("assertions.txt"), "uifuzz assertions (debug builds log JUCE assertions here)");
            juce::Logger::setCurrentLogger (fuzzLogger.get());
            auto session = fuzzLog.withFileExtension ("session.xml");
            session.deleteFile();
            Engine::sessionOverride = session;
            Engine::safeOutputs = true;
            Engine::noInputs = true;
            MainComponent::headless = true;
            offscreen = std::make_unique<MainComponent>();
            offscreen->setSize (1280, 800);
            offscreen->setTopLeftPosition (40, 40);
            offscreen->addToDesktop (juce::ComponentPeer::windowAppearsOnTaskbar | juce::ComponentPeer::windowIsResizable);
            offscreen->setVisible (true);
            fuzzOut = std::make_unique<juce::FileOutputStream> (fuzzLog);
            if (fuzzOut->openedOk()) { fuzzOut->setPosition (0); fuzzOut->truncate(); }
            fuzzStart = juce::Time::getMillisecondCounterHiRes();
            juce::Timer::callAfterDelay (4000, [this] { fuzzStep (0); });
            return;
        }
        if (cmd.contains ("--menutest"))
        {
            // --menutest "<log>" [N]: a real desktop window (silent: no devices), every popup opened / dismissed N times
            auto args = juce::StringArray::fromTokens (cmd, true);
            for (auto& a : args) a = a.unquoted();
            menuLog = juce::File (args[args.indexOf ("--menutest") + 1]);
            menuSteps = juce::jmax (2, args[args.indexOf ("--menutest") + 2].getIntValue());
            if (menuSteps <= 2) menuSteps = 400;
            CrashHandler::install ("menutest", menuLog.getParentDirectory());
            auto session = menuLog.withFileExtension ("session.xml");
            session.deleteFile();
            Engine::sessionOverride = session;
            Engine::safeOutputs = true;
            Engine::noInputs = true;
            MainComponent::headless = true;
            offscreen = std::make_unique<MainComponent>();
            offscreen->setSize (1280, 800);
            offscreen->setTopLeftPosition (40, 40);
            offscreen->addToDesktop (juce::ComponentPeer::windowAppearsOnTaskbar);
            offscreen->setVisible (true);
            menuLog.replaceWithText ("menutest start\r\n");
            juce::Timer::callAfterDelay (3000, [this] { menuStep (0); });
            return;
        }
        if (! moreThanOneInstanceAllowed())
        {
            // belt and braces on top of JUCE's own check: a named mutex per user session. A second copy
            // (another exe name, a shortcut, a double click while loading) must never open the audio interface twice.
            static juce::InterProcessLock single ("VoxDeck-single-instance");
            if (! single.enter (0)) { quit(); return; }
        }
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
        if (cmd.contains ("--sandbox-ui"))
        {
            // the real window on screen, on a copy of a session, with no audio device opened (test the UI by hand
            // or with a remote mouse while the real VoxDeck keeps running): VoxDeck.exe --sandbox-ui <session.xml>
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            Engine::sessionOverride = juce::File (args[args.indexOf ("--sandbox-ui") + 1]);
            Engine::safeOutputs = true;
            Engine::noInputs = true;
            window = std::make_unique<Window> (true);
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
            Engine::noInputs = true;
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
        if (cmd.contains ("--snapshot-guide"))
        {
            // every setup wizard page + three tour steps, offscreen, throwaway session: --snapshot-guide <folder> [--size WxH]
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            Guide::runSnapshots (args, [this] { quit(); });
            return;
        }
        if (cmd.contains ("--splashtest"))
        {
            // the real threaded splash over a message thread that's blocked like a slow load (no audio, no session):
            // logs how many frames it drew and the longest gap between two
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const juce::File log (args[args.indexOf ("--splashtest") + 1]);
            const bool skipEarly = args.contains ("--skip");
            splash = std::make_unique<Splash>();
            splash->onDone = [this, log]
            {
                log.replaceWithText ("SPLASHTEST " + splash->frameStats() + "\r\n" + splash->loadTimes().joinIntoString ("\r\n") + "\r\n");
                splash.reset();
                quit();
            };
            splash->open();
            splash->setStep ("Starting...");
            juce::MessageManager::callAsync ([this, skipEarly]
            {
                for (auto* s : { "Loading session and plugins...", "Starting audio devices...", "Loading sounds...", "Building the workspace..." })
                {
                    splash->setStep (s);
                    juce::Thread::sleep (900);   // the message thread is stuck, like a plugin or ASIO open
                }
                if (skipEarly) splash->requestSkip();
                splash->setReady();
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
        if (cmd.contains ("--extrastest"))   // pad normalize, clip that, scenes, mic safety: no FL project, no plugins
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            for (auto& a : args) a = a.unquoted();
            setApplicationReturnValue (runExtrasTest (juce::File (args[args.indexOf ("--extrastest") + 1])));
            quit();
            return;
        }
        if (cmd.contains ("--tone") || cmd.contains ("--apptest"))   // AppCaptureTest.cpp: tone child / app capture test
        {
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            if (args.contains ("--tone"))
            {
                const int i = args.indexOf ("--tone");
                setApplicationReturnValue (AppCap::runToneProcess (args[i + 1], args[i + 2].getDoubleValue(), args[i + 3].getDoubleValue()));
            }
            else
            {
                const juce::File log (args[args.indexOf ("--apptest") + 1]);
                juce::StringArray lines;
                setApplicationReturnValue (runAppCaptureTest ([&] (const juce::String& s) { lines.add (s); log.replaceWithText (lines.joinIntoString ("\r\n")); }, log));
            }
            quit();
            return;
        }
        if (cmd.contains ("--controltest"))
        {
            // --controltest "<log>" [--serve <seconds>]: action registry, MIDI learn / dispatch, the local WebSocket API on loopback.
            // With --serve the API stays up for that long (and prints its token to the log) so integrations/streamdeck/test-client.js can drive it.
            auto args = juce::StringArray::fromTokens (cmd, true);
            args.trim(); args.removeEmptyStrings();
            for (auto& a : args) a = a.unquoted();
            const int i = args.indexOf ("--controltest");
            const int serve = args.contains ("--serve") ? args[args.indexOf ("--serve") + 1].getIntValue() : 0;
            setApplicationReturnValue (runControlTest (juce::File (args[i + 1]), serve));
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
            Engine::sessionOverride = log.withFileExtension ("session.xml");   // a test's Engine never autosaves over the real session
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
            Engine::noInputs = true;
            MainComponent::headless = true;
            if (args.contains ("--skin") && args[args.indexOf ("--skin") + 1] == "classic") Theme::setSkin (1);
            if (args.contains ("--import-fst"))   // --import-fst <file>: import an FL preset into the MIC chain (the library goes next to the snapshot, never to Documents)
                MicPresets::libraryOverride = snapshotFile.getSiblingFile ("preset-library");
            offscreen = std::make_unique<MainComponent>();
            if (args.contains ("--extras-demo")) { auto& sb = offscreen->engine.soundboard; sb.normOn = true; sb.refreshNormalize(); }   // analysis gets the whole run to make progress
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
                const bool showKeys = args.contains ("--shortcuts"), showToast = args.contains ("--toast"), extras = args.contains ("--extras-demo");
                juce::Timer::callAfterDelay (6500, [this, args, view, mixer, noBrowser, noFx, demo, showKeys, showToast, extras]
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
                    mc.setDeckOpen (mixer != "folded");
                    if (noBrowser) mc.setPanel (ToolbarComp::PanelBrowser, false);
                    juce::ignoreUnused (noFx);
                    // panes: playlist is always there; rack docks beside it, the Play Area drawer slides up from the bottom
                    // modes: --view arrange|playlist|board|rack|pads|playarea|all|mix|fx
                    if (view == "mix") mc.setMode (ToolbarComp::ModeMix);
                    else if (view == "fx") mc.setMode (ToolbarComp::ModeFx);
                    else if (view == "board" || view == "rack" || view == "pads" || view == "playarea") mc.setMode (ToolbarComp::ModeBoard);
                    else mc.setMode (ToolbarComp::ModeArrange);
                    if (view == "rack" || view == "board" || view == "all") { mc.getBoard().setRackView (true); mc.getBoard().demoPlaying(); }
                    else if (view == "pads") { mc.getBoard().setRackView (false); mc.getBoard().demoPlaying(); }
                    if (view == "playarea" || view == "all") mc.openPane (ToolbarComp::ViewPlayArea);
                    // workspace arrangement: --rack-pos right|left|below|above  --rack off  --playlist off
                    // playlist tools: --pl-tool select|pencil|paint|slice|delete|mute|slip|zoom  --pl-hover (the tool's hover look over a clip / the grid)
                    auto argOf = [&args] (const char* name) { return args.contains (name) ? args[args.indexOf (name) + 1] : juce::String(); };
                    if (const auto pos = argOf ("--rack-pos"); pos.isNotEmpty())
                        mc.setRackPos (pos == "left" ? MainComponent::RackLeft : pos == "below" ? MainComponent::RackBelow : pos == "above" ? MainComponent::RackAbove : MainComponent::RackRight);
                    if (argOf ("--rack") == "off") mc.setRackShown (false);
                    if (argOf ("--playlist") == "off") mc.setPlaylistShown (false);
                    auto& pl = mc.getPlaylist();
                    if (const auto t = argOf ("--pl-tool"); t.isNotEmpty())
                        for (int i = 0; i < PlaylistTools::NumTools; ++i)
                            if (PlaylistTools::name (i).equalsIgnoreCase (t)) pl.setTool (i);
                    mc.settleLayout();
                    if (args.contains ("--pl-hover"))
                    {
                        // clip tools: over the demo's second long clip (track 2), a little left of beat 6; pencil / paint: an empty spot on track 4
                        auto& arr = mc.engine.arrangement;
                        const Playlist::Clip* target = nullptr;
                        for (auto& c : arr.clips) if (c.track == 1) { target = &c; break; }
                        if (target == nullptr && ! arr.clips.empty()) target = &arr.clips.front();
                        if (target != nullptr)
                        {
                            const int t = pl.getTool();
                            auto p = pl.pointFor (5.8, target->track);
                            if (t == PlaylistTools::Pencil || t == PlaylistTools::Paint) p = pl.pointFor (9.2, 3);
                            pl.previewHover (p);
                        }
                    }
                    if (showKeys) mc.showShortcuts();
                    if (showToast) mc.tip ("demo-mic-coach", Tips::MicCoaching, "Speak into the side of the Yeti, not the top", 0, 60.0);
                    if (extras) mc.extrasDemo();   // NORMALIZE bar on, a coach chip, a "Clipped" toast, the MIC key pulsing, scenes + CLIP THAT set up
                });
            }
            if (cmd.contains ("--quickfx-demo"))   // QUICK FX: three effects on (the key lit, the MIC strip's QFX light); the panel -> <name>-quickfx-panel.png
                juce::Timer::callAfterDelay (6600, [this]
                {
                    auto& q = offscreen->engine.quick;
                    q.setAmount (QuickFx::Pitch, 5.0f); q.setOn (QuickFx::Pitch, true);
                    q.setOn (QuickFx::Echo, true);
                    q.setAmount (QuickFx::Behind, 0.7f); q.setOn (QuickFx::Behind, true);
                    q.keys[QuickFx::Echo] = Hotkey::parse ("117:1:0:0");   // Ctrl+F6, only in this throwaway session
                });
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
                if (args.contains ("--mashup-window"))
                {
                    // two synthetic songs (written next to the snapshot), the Mashup dialog drawn with their analysis
                    // done, then again mid-render: <name>-mashup.png, <name>-mashup-render.png
                    auto& arr = offscreen->engine.arrangement;
                    auto& fm = offscreen->engine.soundboard.formats;
                    const auto dir = snapshotFile.getSiblingFile ("mashup-demo");
                    const auto fa = dir.getChildFile ("Night Drive (120).wav"), fb = dir.getChildFile ("Lights Out (140).wav");
                    Mashup::writeWav (fa, Mashup::synthSong (120.0, 40.0, 44100.0, 0.0, 3.0, 5), 44100.0);
                    Mashup::writeWav (fb, Mashup::synthSong (140.0, 40.0, 44100.0, 0.2, 0.0, 6), 44100.0);
                    auto* ca = arr.addFile (fa, 8, 0.0, fm, juce::Colour (0xff3f8f6f));
                    const int ida = ca != nullptr ? ca->id : -1;
                    auto* cb = arr.addFile (fb, 9, 4.0, fm, juce::Colour (0xffc96a3d));
                    const int idb = cb != nullptr ? cb->id : -1;
                    offscreen->getPlaylist().changed();
                    for (int k = 0; k < 2; ++k)
                    {
                        auto mi = MashupUi::render (offscreen->getPlaylist(), offscreen->engine, ida, idb, k == 0 ? -1.0 : 0.42);
                        juce::FileOutputStream mos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + (k == 0 ? "-mashup.png" : "-mashup-render.png")));
                        if (mos.openedOk()) { mos.setPosition (0); mos.truncate(); juce::PNGImageFormat().writeImageToStream (mi, mos); }
                    }
                }
                if (args.contains ("--stems-panel"))   // the stem separator panel in each state: <snapshot>-stems-<n>.png
                    for (int s = 0; s < StemsUi::kPanelStates; ++s)
                    {
                        auto pi = StemsUi::renderPanel (s, offscreen->getLookAndFeel());
                        juce::FileOutputStream pos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-stems-" + juce::String (s) + ".png"));
                        if (pos.openedOk()) { pos.setPosition (0); pos.truncate(); juce::PNGImageFormat().writeImageToStream (pi, pos); }
                    }
                if (args.contains ("--quickfx-demo"))
                {
                    offscreen->extrasRefresh();   // the QUICK FX key + the MIC strip's QFX light (the frame timer barely runs offscreen)
                    auto qi = QuickFxPanel::render (offscreen->engine, offscreen->getLookAndFeel());
                    juce::FileOutputStream qos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-quickfx-panel.png"));
                    if (qos.openedOk()) { qos.setPosition (0); qos.truncate(); juce::PNGImageFormat().writeImageToStream (qi, qos); }
                }
                if (args.contains ("--extras-demo"))
                    for (int w = 0; w < 2; ++w)
                    {
                        auto pi = offscreen->renderExtrasPanel (w);
                        juce::FileOutputStream pos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + (w == 0 ? "-clip-panel.png" : "-scenes-panel.png")));
                        if (pos.openedOk()) { pos.setPosition (0); pos.truncate(); juce::PNGImageFormat().writeImageToStream (pi, pos); }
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
                if (args.contains ("--tipspage"))
                {
                    Tips::get().setCategory (Tips::RoutingWarnings, false);   // show the safety-off label too
                    Tips::get().dismiss ("demo-a"); Tips::get().dismiss ("demo-b");
                    auto ti = offscreen->renderTipsSettings (Tips::MicCoaching);
                    juce::FileOutputStream tos2 (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-tipspage.png"));
                    if (tos2.openedOk()) { tos2.setPosition (0); tos2.truncate(); juce::PNGImageFormat().writeImageToStream (ti, tos2); }
                }
                if (args.contains ("--midi-page"))
                {
                    // Settings > MIDI & remote control, with a few pretend devices and bindings (and the toolbar LED lit)
                    ControlUi::ControlSettingsComp::demo = true;
                    auto& mid = offscreen->engine.midi;
                    mid.setEnabledDevices ({ "Launchpad Mini MK3", "loopMIDI Port" });
                    mid.fbPlaying = 21; mid.fbOn = 5; mid.fbOff = 0; mid.feedback = true;
                    auto bind = [&mid] (const char* id, MidiControl::Binding::Kind k, int ch, int num, MidiControl::Binding::Mode mode = MidiControl::Binding::Absolute, const char* dev = "")
                    {
                        MidiControl::Binding b; b.actionId = id; b.kind = k; b.channel = ch; b.number = num; b.mode = mode; b.device = dev; b.fromDevice = dev;
                        mid.setBinding (b);
                    };
                    bind ("strip.mic.gain", MidiControl::Binding::CC, 1, 7);
                    bind ("strip.sounds.gain", MidiControl::Binding::CC, 1, 8);
                    bind ("bus.b1.gain", MidiControl::Binding::PitchBend, 1, 0);
                    bind ("duck.depth", MidiControl::Binding::CC, 1, 16, MidiControl::Binding::RelOffset);
                    bind ("mic.mute", MidiControl::Binding::Note, 1, 36, MidiControl::Binding::Absolute, "Launchpad Mini MK3");
                    bind ("mic.ptt", MidiControl::Binding::Note, 1, 37, MidiControl::Binding::Absolute, "Launchpad Mini MK3");
                    bind ("panic", MidiControl::Binding::Note, 1, 99, MidiControl::Binding::Absolute, "Launchpad Mini MK3");
                    bind ("pads.stopall", MidiControl::Binding::CC, 10, 64);
                    for (auto& p : offscreen->engine.soundboard.pads) { bind (("pad." + p.key + ".play").toRawUTF8(), MidiControl::Binding::Note, 1, 40 + p.uid, MidiControl::Binding::Absolute, "Launchpad Mini MK3"); if (p.uid >= 3) break; }
                    mid.handleMessage (juce::MidiMessage::controllerEvent (1, 7, 64));
                    offscreen->engine.remote.token = "9f3a6c1e5b7d42a8c0e1f4b6a2d93c71";
                    offscreen->engine.remote.port = 47899;   // not the real port: a running VoxDeck may own 47800
                    offscreen->engine.remote.setEnabled (true);
                    auto pi = offscreen->renderControlSettings();
                    juce::FileOutputStream pos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-midi.png"));
                    if (pos.openedOk()) { pos.setPosition (0); pos.truncate(); juce::PNGImageFormat().writeImageToStream (pi, pos); }
                    offscreen->engine.remote.setEnabled (false);
                }
                if (args.contains ("--about"))
                {
                    int fi = 0;
                    for (double bt : { 0.12, 0.25, 0.4, 0.6, 0.95, 1.35, 1.9, 2.3 })
                    {
                        auto ai = offscreen->renderAbout (bt, 0);
                        juce::FileOutputStream aos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-bird" + juce::String (fi++) + ".png"));
                        if (aos.openedOk()) { aos.setPosition (0); aos.truncate(); juce::PNGImageFormat().writeImageToStream (ai, aos); }
                    }
                }
                if (args.contains ("--about"))
                    for (int tab = 0; tab < 3; ++tab)
                    {
                        auto ai = offscreen->renderAbout (tab == 0 ? 1.1 : tab == 1 ? -1.0 : 2.3, tab);
                        juce::FileOutputStream aos (snapshotFile.getSiblingFile (snapshotFile.getFileNameWithoutExtension() + "-about" + juce::String (tab) + ".png"));
                        if (aos.openedOk()) { aos.setPosition (0); aos.truncate(); juce::PNGImageFormat().writeImageToStream (ai, aos); }
                    }
                if (args.contains ("--extras-demo")) offscreen->extrasRefresh();
                MainComponent::headlessLog.add ("ui frames: " + juce::String (offscreen->frameCount) + ", animator frames: " + juce::String (Animator::get().ticks) + (Animator::get().busy() ? " (still animating)" : " (settled)"));
                Animator::get().shutdown();
                const float shotScale = args.contains ("--scale") ? juce::jlimit (1.0f, 3.0f, args[args.indexOf ("--scale") + 1].getFloatValue()) : 1.0f;   // HiDPI check
                auto img = offscreen->createComponentSnapshot (offscreen->getLocalBounds(), true, shotScale);
                juce::FileOutputStream os (snapshotFile);
                if (os.openedOk()) { os.setPosition (0); os.truncate(); juce::PNGImageFormat().writeImageToStream (img, os); }
                snapshotFile.withFileExtension ("txt").replaceWithText (MainComponent::headlessLog.joinIntoString (juce::newLine) + juce::newLine + "STATUS " + offscreen->engine.statusText());
                offscreen.reset();
                quit();
            });
            return;
        }
        Theme::setSkin (savedSkin());   // before any component exists, so everything is built in the right colours
        {
            // crash recovery: a flag file lives while we run. Still there at startup = the last run didn't close cleanly.
            runFlag = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("running.flag");
            const auto last = runFlag.existsAsFile() ? runFlag.loadFileAsString().trim() : juce::String();
            const bool crashedStarting = last == "starting", crashedRunning = last == "running";
            const bool asked = cmd.contains ("--safe") || juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown();
            FxChain::safeStart = asked || crashedStarting;   // safe mode: switched-on plugins stay unloaded (and stay saved as on)
            MainComponent::startupNoticeId = crashedStarting ? "startup-crash-loading" : asked ? "startup-safe-mode" : "startup-crash-recovered";
            if (crashedStarting)
                MainComponent::startupNotice = "VoxDeck stopped while loading last time, so plugins are held back (safe mode). Switch them on one at a time.";
            else if (asked)
                MainComponent::startupNotice = "Safe mode: plugins weren't loaded. Switch one on to load it - they're still saved as on.";
            else if (crashedRunning)
                MainComponent::startupNotice = "VoxDeck didn't close properly last time - your setup was restored from the last save.";
            MainComponent::startupNoticeKind = 2;
            runFlag.getParentDirectory().createDirectory();
            runFlag.replaceWithText ("starting");
        }
        const bool minimized = cmd.contains ("--minimized");
        Guide::openWizardOnStart = cmd.contains ("--setup-wizard");   // the installer runs this; MainComponent's constructor opens it
        if (cmd.contains ("--fix-setup")) runFixWhenReady();          // the fixer exe: fix the setup once the window is up
        if (! minimized && introEnabled())
        {
            splash = std::make_unique<Splash>();
            splash->onDone = [this] { splash.reset(); showWindow(); };
            if (introTickEnabled()) splash->onPowerOn = [this] { if (auto* mc = main()) mc->playUiSound (0); };
            splash->open();
            MainComponent::loadStep = [this] (const juce::String& s) { if (splash != nullptr) splash->setStep (s); };
            splash->setStep ("Starting...");   // paints the splash right now
            juce::MessageManager::callAsync ([this]   // then load (audio starts in here); a posted message, not a timer callback
            {
                window = std::make_unique<Window> (false);
                tray = std::make_unique<Tray> (*this);
                markRunning();
                MainComponent::loadStep = nullptr;
                if (splash != nullptr)
                {
                    splash->setReady();
                    // how long each loading step took, for "the splash sat there for ages" reports
                    juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck").getChildFile ("startup.txt")
                        .replaceWithText (juce::Time::getCurrentTime().toISO8601 (true) + "\r\n" + splash->loadTimes().joinIntoString ("\r\n") + "\r\n");
                }
                else showWindow();
            });
            return;
        }
        window = std::make_unique<Window> (! minimized);
        tray = std::make_unique<Tray> (*this);
        markRunning();
        if (showWhenReady) showWindow();
    }
    juce::File runFlag;
    void markRunning()
    {
        if (runFlag != juce::File()) runFlag.replaceWithText ("running");
        // bounded footprint: dump / backup / log caps, and (only if the user switched it on) keep-under for Recordings
        Storage::housekeeping();
        if (auto* m = main()) if (Storage::settings().keepUnderOn) Storage::enforceKeepUnder (m->filesInUse());
        if (auto* mc = main())
            if (mc->engine.recoveredFromBackup)
            {
                MainComponent::startupNotice = "Your session file was damaged - VoxDeck restored the last good backup.";
                MainComponent::startupNoticeId = "startup-session-restored";
                MainComponent::startupNoticeKind = 2;
            }
    }
    std::unique_ptr<Splash> splash;
    std::unique_ptr<juce::Component> animProbe;
    struct AnimTicker : juce::Timer { AnimTicker() { startTimer (16); } void timerCallback() override { if (Animator::get().busy()) Animator::get().tick(); } };
    std::unique_ptr<AnimTicker> animTicker;
    juce::File snapshotFile, menuLog, fuzzLog;
    int fuzzSeconds = 600;
    double fuzzStart = 0.0;
    juce::Random fuzzRandom;
    juce::Array<int> fuzzOnly;
    std::unique_ptr<juce::FileOutputStream> fuzzOut;
    std::unique_ptr<juce::FileLogger> fuzzLogger;
    double memAt60 = 0.0, memPeak = 0.0;
    void fuzzWrite (const juce::String& s) { if (fuzzOut != nullptr) { fuzzOut->writeText (s + "\r\n", false, false, nullptr); fuzzOut->flush(); } }
    void fuzzStep (int i)
    {
        if (offscreen == nullptr) return;
        const double t = (juce::Time::getMillisecondCounterHiRes() - fuzzStart) / 1000.0;
        const double mb = (double) processPrivateBytes() / (1024.0 * 1024.0);
        memPeak = juce::jmax (memPeak, mb);
        if (memAt60 == 0.0 && t >= 60.0) memAt60 = mb;
        if (t >= fuzzSeconds)
        {
            juce::PopupMenu::dismissAllActiveMenus();
            const double growth = memAt60 > 0.0 ? mb - memAt60 : 0.0;
            fuzzWrite ("UIFUZZ DONE " + juce::String (i) + " actions in " + juce::String (t, 0) + " s; private memory " + juce::String (memAt60, 0) + " MB at 60 s -> "
                       + juce::String (mb, 0) + " MB at the end (peak " + juce::String (memPeak, 0) + "), growth " + juce::String (growth, 0) + " MB "
                       + (growth < 50.0 ? "ok" : "FAIL"));
            offscreen.reset();
            juce::Logger::setCurrentLogger (nullptr);
            fuzzOut.reset();
            setApplicationReturnValue (growth < 50.0 ? 0 : 2);
            quit();
            return;
        }
        const auto what = offscreen->fuzzStep (fuzzRandom, fuzzOnly);
        fuzzWrite (juce::String (i) + " " + juce::String (t, 1) + "s " + juce::String ((int) mb) + "MB: " + what);
        juce::Timer::callAfterDelay (25 + fuzzRandom.nextInt (60), [this, i] { fuzzStep (i + 1); });
    }
    int menuSteps = 400;
    void menuStep (int i)
    {
        if (offscreen == nullptr) return;
        if (i >= menuSteps)
        {
            juce::PopupMenu::dismissAllActiveMenus();
            menuLog.appendText ("MENUTEST DONE " + juce::String (i) + " steps\r\n");
            offscreen.reset();
            quit();
            return;
        }
        const auto what = offscreen->menuStressStep (i);
        if (i < 40 || i % 50 == 0) menuLog.appendText (juce::String (i) + ": " + what + "\r\n");
        juce::Timer::callAfterDelay ((i & 1) == 0 ? 120 : 40, [this, i] { menuStep (i + 1); });
    }
    std::unique_ptr<MainComponent> offscreen;
    void shutdown() override
    {
        splash.reset(); tray.reset(); offscreen.reset(); window.reset(); Animator::get().shutdown();
        if (runFlag != juce::File()) { runFlag.deleteFile(); Storage::clearTempOnExit(); }   // a clean exit
    }
    void systemRequestedQuit() override { quit(); }
    void anotherInstanceStarted (const juce::String& cmd) override
    {
        // VoxDeck.exe --quit (the "VoxDeck Fixer" exe, tools/fixer): save everything and quit, like the tray's Quit
        if (cmd.contains ("--quit")) { systemRequestedQuit(); return; }
        showWindow();
        if (cmd.contains ("--setup-wizard")) if (auto* mc = main()) Guide::openWizard (*mc);   // installer finished while VoxDeck was already running
        if (cmd.contains ("--fix-setup")) runFixWhenReady();
    }

    // --fix-setup: Menu > Fix my setup automatically, without asking (the fixer exe already did), once the main window
    // is up (session loaded, devices open) and the splash has gone
    void runFixWhenReady (int tries = 0)
    {
        if ((main() == nullptr || splash != nullptr || ! window->isVisible()) && tries < 120)
        {
            juce::Timer::callAfterDelay (250, [this, tries] { runFixWhenReady (tries + 1); });
            return;
        }
        showWindow();
        juce::Timer::callAfterDelay (600, [this] { if (auto* mc = main()) mc->runAutoFix (false); });
    }

    bool showWhenReady = false;
    void showWindow()
    {
        if (window == nullptr) { showWhenReady = true; return; }   // still loading: show it once it exists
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
            hookTitleBar();
        }
        // a double-click on the title-bar logo used to be Windows' "Close" (see WinFrame.cpp); re-hooked if the peer changes
        void hookTitleBar() { WinFrame::fixTitleBarDoubleClick (getWindowHandle(), [sp = juce::Component::SafePointer<Window> (this)] { if (sp != nullptr) sp->setFullScreen (! sp->isFullScreen()); }); }
        void activeWindowStatusChanged() override { DocumentWindow::activeWindowStatusChanged(); hookTitleBar(); }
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
