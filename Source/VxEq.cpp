// VX EQ: 8-band parametric EQ over a live pre / post spectrum.
#include "VxUi.h"

using namespace juce;

namespace vx
{
namespace
{
constexpr int numBands = 8;
const StringArray typeNames { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch", "Band Pass", "Tilt" };
const StringArray slopeNames { "6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct" };
constexpr int slopeDb[] = { 6, 12, 18, 24, 36, 48 };
constexpr float defFreq[numBands] = { 80, 120, 300, 800, 2000, 4500, 9000, 16000 };
constexpr int defType[numBands] = { 3, 1, 0, 0, 0, 0, 2, 4 };

String bid (int b, const char* what) { return "b" + String (b + 1) + what; }

// Sections for one band; used by the audio thread and the display.
int designBand (Svf* out, int type, double sr, float f, float g, float q, int slopeIdx)
{
    switch ((FType) type)
    {
        case FType::LowCut:  return makeCut (out, false, sr, f, q, slopeDb[jlimit (0, 5, slopeIdx)]);
        case FType::HighCut: return makeCut (out, true, sr, f, q, slopeDb[jlimit (0, 5, slopeIdx)]);
        case FType::Tilt:
            out[0] = Svf::make (FType::LowShelf, sr, f, 0.5, -g * 0.5);
            out[1] = Svf::make (FType::HighShelf, sr, f, 0.5, g * 0.5);
            return 2;
        default:
            out[0] = Svf::make ((FType) type, sr, f, q, g);
            return 1;
    }
}

bool typeHasGain (int t) { return t == 0 || t == 1 || t == 2 || t == 7; }

P::Layout layout()
{
    P::Layout l;
    for (int b = 0; b < numBands; ++b)
    {
        const String n = "Band " + String (b + 1) + " ";
        P::toggle (l, bid (b, "on"), n + "On", false);
        P::choice (l, bid (b, "type"), n + "Type", typeNames, defType[b]);
        P::freq (l, bid (b, "freq"), n + "Freq", defFreq[b], 10.0f, 22000.0f);
        P::decibels (l, bid (b, "gain"), n + "Gain", -30.0f, 30.0f, 0.0f);
        P::number (l, bid (b, "q"), n + "Q", 0.1f, 18.0f, 1.0f, 1.0f, [] (float v) { return String (v, v < 10.0f ? 2 : 1); });
        P::choice (l, bid (b, "slope"), n + "Slope", slopeNames, 1);
    }
    P::decibels (l, "output", "Output", -24.0f, 24.0f, 0.0f);
    P::toggle (l, "autogain", "Auto Gain", false);
    return l;
}
}

class VxEq : public Processor
{
public:
    VxEq() : Processor ("eq", "VX EQ", layout())
    {
        for (int b = 0; b < numBands; ++b)
        {
            auto& r = refs[b];
            r.on = raw (bid (b, "on")); r.type = raw (bid (b, "type")); r.freq = raw (bid (b, "freq"));
            r.gain = raw (bid (b, "gain")); r.q = raw (bid (b, "q")); r.slope = raw (bid (b, "slope"));
        }
        outRaw = raw ("output"); autoRaw = raw ("autogain");
        apvts.state.setProperty ("analyzer", 2, nullptr);   // 0 off, 1 pre, 2 pre + post
        apvts.state.setProperty ("range", 12, nullptr);     // display range in dB
        auto on = [] (int b, int type, float f, float g, float q, int slope = 1) {
            return std::vector<std::pair<String, float>> { { bid (b, "on"), 1.0f }, { bid (b, "type"), (float) type }, { bid (b, "freq"), f },
                                                           { bid (b, "gain"), g }, { bid (b, "q"), q }, { bid (b, "slope"), (float) slope } };
        };
        auto join = [] (std::initializer_list<std::vector<std::pair<String, float>>> parts) {
            std::vector<std::pair<String, float>> v; for (auto& p : parts) v.insert (v.end(), p.begin(), p.end()); return v;
        };
        presets = {
            { "Clean slate", {} },
            { "Podcast warmth", join ({ on (0, 3, 75, 0, 0.71f, 3), on (1, 1, 180, 2.5f, 0.7f), on (2, 0, 380, -2.0f, 1.2f), on (4, 0, 3200, 1.5f, 0.9f), on (6, 2, 11000, 2.0f, 0.7f) }) },
            { "Discord clarity", join ({ on (0, 3, 100, 0, 0.71f, 3), on (2, 0, 250, -2.5f, 1.0f), on (4, 0, 2800, 3.0f, 0.8f), on (6, 2, 8000, 1.5f, 0.7f), on (7, 4, 15000, 0, 0.71f, 1) }) },
            { "De-harsh", join ({ on (3, 0, 2600, -2.5f, 2.2f), on (4, 0, 4800, -3.0f, 3.0f), on (5, 0, 7400, -2.0f, 2.5f) }) },
            { "Radio voice", join ({ on (0, 3, 320, 0, 0.9f, 3), on (3, 0, 1600, 4.0f, 0.9f), on (7, 4, 4200, 0, 0.9f, 3) }) },
            { "Tame boom", join ({ on (0, 3, 90, 0, 0.71f, 2), on (1, 0, 160, -3.5f, 1.4f), on (2, 0, 300, -1.5f, 1.0f) }) },
        };
    }

    AudioProcessorEditor* createEditor() override;

    // display helpers (message thread)
    int sectionsFor (int b, Svf* out) const
    {
        const auto& r = refs[b];
        return designBand (out, (int) r.type->load(), sampleRate, r.freq->load(), r.gain->load(), r.q->load(), (int) r.slope->load());
    }
    bool bandOn (int b) const { return refs[b].on->load() > 0.5f; }
    float autoGainDb() const { return autoShown.load(); }

    ScopeTap<8192> preTap, postTap;
    std::atomic<float> outPeak { 0.0f };

private:
    struct Refs { std::atomic<float> *on, *type, *freq, *gain, *q, *slope; };
    struct Band
    {
        int type = -1, slope = -1;
        Smooth lf, g, q, amt;
        Svf sec[4]; int n = 0;
        SvfState st[2][4];
        bool live = false;
        float lastLf = -1, lastG = -999, lastQ = -1;
        void reset() { for (auto& c : st) for (auto& s : c) s.reset(); }
    };
    Refs refs[numBands];
    std::atomic<float>* outRaw = nullptr, *autoRaw = nullptr;
    Band bands[numBands];
    Smooth outGain;
    float autoDb = 0.0f, autoKey = 1.0e9f;
    std::atomic<float> autoShown { 0.0f };
    static constexpr int sub = 32;

    void prepare() override
    {
        for (int b = 0; b < numBands; ++b)
        {
            auto& bd = bands[b];
            const auto& r = refs[b];
            bd.type = (int) r.type->load(); bd.slope = (int) r.slope->load();
            bd.lf.setTime (30.0f, sampleRate / sub); bd.g.setTime (30.0f, sampleRate / sub);
            bd.q.setTime (30.0f, sampleRate / sub); bd.amt.setTime (12.0f, sampleRate / sub);
            bd.lf.reset (std::log2 (r.freq->load())); bd.g.reset (r.gain->load()); bd.q.reset (r.q->load());
            bd.amt.reset (r.on->load() > 0.5f ? 1.0f : 0.0f);
            bd.live = false; bd.lastLf = -1; bd.reset();
        }
        outGain.setTime (25.0f, sampleRate);
        outGain.reset (dbToGain (outRaw->load()));
        autoKey = 1.0e9f;
    }

    void onReset() override { for (auto& b : bands) b.reset(); }

    float computeAutoGain()
    {
        // average dB change of the curve over the voice range (100 Hz - 8 kHz, log-spaced), inverted
        double sum = 0.0; int cnt = 0;
        Svf s[4];
        for (int i = 0; i < 24; ++i)
        {
            const double f = 100.0 * std::pow (80.0, i / 23.0);
            double db = 0.0;
            for (int b = 0; b < numBands; ++b)
            {
                if (refs[b].on->load() < 0.5f) continue;
                const int n = sectionsFor (b, s);
                std::complex<double> h = 1.0;
                for (int k = 0; k < n; ++k) h *= s[k].response (f, sampleRate);
                db += 20.0 * std::log10 (jmax (1.0e-6, std::abs (h)));
            }
            sum += db; ++cnt;
        }
        return (float) jlimit (-18.0, 18.0, -sum / cnt);
    }

    void process (float* const* ch, int numCh, int n) override
    {
        preTap.push (ch[0], numCh > 1 ? ch[1] : nullptr, n);
        // auto gain: recompute only when the curve changed
        float key = 0.0f;
        for (int b = 0; b < numBands; ++b)
        {
            const auto& r = refs[b];
            key += (r.on->load() * 3.1f + r.type->load() * 1.7f + std::log2 (r.freq->load()) * 0.93f + r.gain->load() * 0.37f + r.q->load() * 0.71f + r.slope->load() * 1.3f) * (float) (b + 1);
        }
        const bool autoOn = autoRaw->load() > 0.5f;
        if (autoOn && key != autoKey) { autoDb = computeAutoGain(); autoKey = key; }
        autoShown.store (autoOn ? autoDb : 0.0f);
        outGain.target = dbToGain (outRaw->load() + (autoOn ? autoDb : 0.0f));

        for (int start = 0; start < n; start += sub)
        {
            const int len = jmin (sub, n - start);
            for (int b = 0; b < numBands; ++b)
            {
                auto& bd = bands[b];
                const auto& r = refs[b];
                const int wantType = (int) r.type->load(), wantSlope = (int) r.slope->load();
                const bool wantOn = r.on->load() > 0.5f;
                const bool structural = wantType != bd.type || wantSlope != bd.slope;
                bd.amt.target = (wantOn && ! structural) ? 1.0f : 0.0f;
                const float a0 = bd.amt.cur;
                const float a1 = bd.amt.next();
                if (structural && a1 < 1.0e-3f)
                {
                    // faded out: switch the filter structure, then fade back in
                    bd.type = wantType; bd.slope = wantSlope; bd.reset(); bd.lastLf = -1;
                    bd.amt.cur = 0.0f;
                }
                if (a0 < 1.0e-4f && a1 < 1.0e-4f) { if (bd.live) { bd.reset(); bd.live = false; } continue; }
                bd.lf.target = std::log2 (jlimit (10.0f, 22000.0f, r.freq->load()));
                bd.g.target = r.gain->load(); bd.q.target = r.q->load();
                const float lf = bd.lf.next(), g = bd.g.next(), q = bd.q.next();
                if (! bd.live || lf != bd.lastLf || g != bd.lastG || q != bd.lastQ)
                {
                    bd.n = designBand (bd.sec, bd.type, sampleRate, std::exp2 (lf), g, q, bd.slope);
                    bd.lastLf = lf; bd.lastG = g; bd.lastQ = q;
                }
                bd.live = true;
                const float da = (a1 - a0) / (float) len;
                for (int c = 0; c < numCh; ++c)
                {
                    float* d = ch[c] + start;
                    auto* st = bd.st[c];
                    float a = a0;
                    for (int i = 0; i < len; ++i)
                    {
                        const float x = d[i];
                        float y = x;
                        for (int k = 0; k < bd.n; ++k) y = st[k].run (bd.sec[k], y);
                        a += da;
                        d[i] = x + a * (y - x);
                    }
                }
            }
        }
        float pk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float gg = outGain.next();
            for (int c = 0; c < numCh; ++c) { ch[c][i] *= gg; pk = std::max (pk, std::abs (ch[c][i])); }
        }
        if (pk > outPeak.load()) outPeak.store (pk);
        postTap.push (ch[0], numCh > 1 ? ch[1] : nullptr, n);
    }
    friend class VxEqEditor;
};

//==============================================================================
class EqDisplay : public Component, public SettableTooltipClient
{
public:
    EqDisplay (VxEq& p) : eq (p), pre (p.sampleRate), post (p.sampleRate) { pre.fall = 0.88f; post.fall = 0.85f; }
    std::function<void (int)> onSelect;
    int selected = 0, hover = -1;
    float scale = 1.0f;

    float range() const { return (float) (int) eq.apvts.state.getProperty ("range", 12); }
    ui::FreqAxis axis() const { ui::FreqAxis a; a.r = getLocalBounds().toFloat().reduced (3.0f); return a; }

    Point<float> nodePos (int b) const
    {
        auto ax = axis();
        const float f = eq.value (bid (b, "freq"));
        const int t = (int) eq.value (bid (b, "type"));
        float yy = ax.r.getCentreY();
        if (typeHasGain (t)) yy = ax.y (eq.value (bid (b, "gain")) * (t == 7 ? 0.5f : 1.0f), -range(), range());
        else if (t == 3 || t == 4) yy = ax.y (totalAt (f), -range(), range());
        return { ax.x (f), yy };
    }

    float bandDb (int b, float f) const
    {
        Svf s[4];
        const int n = eq.sectionsFor (b, s);
        std::complex<double> h = 1.0;
        for (int k = 0; k < n; ++k) h *= s[k].response (f, eq.sampleRate);
        return (float) (20.0 * std::log10 (jmax (1.0e-6, std::abs (h))));
    }
    float totalAt (float f) const
    {
        float d = 0.0f;
        for (int b = 0; b < numBands; ++b) if (eq.bandOn (b)) d += bandDb (b, f);
        return d;
    }

    void update()
    {
        const int mode = (int) eq.apvts.state.getProperty ("analyzer", 2);
        if (mode >= 1) pre.update (eq.preTap);
        if (mode >= 2) post.update (eq.postTap);
        repaint();
    }

    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto ax = axis();
        const float rg = range(), lh = 10.0f * scale;
        ax.drawGrid (g, -rg, rg, rg <= 6 ? 1.0f : rg <= 12 ? 3.0f : 6.0f, lh);
        const int mode = (int) eq.apvts.state.getProperty ("analyzer", 2);
        {
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (ax.r.toNearestInt());
            // spectrum: its own scale (-90..+6 dBFS over the full height)
            if (mode >= 1)
            {
                auto p = pre.path (ax, -90.0f, 6.0f, true);
                g.setColour (Colour (0xff8ea3b5).withAlpha (mode >= 2 ? 0.10f : 0.18f));
                g.fillPath (p);
            }
            if (mode >= 2)
            {
                auto p = post.path (ax, -90.0f, 6.0f, true);
                g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.22f), 0.0f, ax.r.getY(), Theme::accent.withAlpha (0.03f), 0.0f, ax.r.getBottom(), false));
                g.fillPath (p);
                g.setColour (Theme::accent.withAlpha (0.35f));
                g.strokePath (post.path (ax, -90.0f, 6.0f, false), PathStrokeType (1.0f));
            }
            // per-band fill for the selected / hovered band, then the total curve
            const int step = 2;
            for (int b : { selected, hover })
            {
                if (b < 0 || ! eq.bandOn (b)) continue;
                Path fill; const float y0 = ax.y (0.0f, -rg, rg);
                fill.startNewSubPath (ax.r.getX(), y0);
                for (float x = ax.r.getX(); x <= ax.r.getRight(); x += step) fill.lineTo (x, jlimit (ax.r.getY() - 2.0f, ax.r.getBottom() + 2.0f, ax.y (bandDb (b, ax.f (x)), -rg, rg)));
                fill.lineTo (ax.r.getRight(), y0); fill.closeSubPath();
                g.setColour ((b == selected ? Theme::accent2 : Theme::text).withAlpha (b == selected ? 0.16f : 0.07f));
                g.fillPath (fill);
            }
            Path curve;
            for (float x = ax.r.getX(); x <= ax.r.getRight(); x += step)
            {
                const float yy = jlimit (ax.r.getY() - 2.0f, ax.r.getBottom() + 2.0f, ax.y (totalAt (ax.f (x)), -rg, rg));
                if (x == ax.r.getX()) curve.startNewSubPath (x, yy); else curve.lineTo (x, yy);
            }
            g.setColour (Theme::accent.withAlpha (0.18f));
            g.strokePath (curve, PathStrokeType (6.0f * scale, PathStrokeType::curved, PathStrokeType::rounded));
            g.setColour (Colour (0xffd9fbf6));
            g.strokePath (curve, PathStrokeType (1.9f * scale, PathStrokeType::curved, PathStrokeType::rounded));
        }
        // nodes: glossy LED discs with the band number; amber ring on the selected one
        for (int b = 0; b < numBands; ++b)
        {
            if (! eq.bandOn (b)) continue;
            const auto p = nodePos (b);
            const float rad = 8.0f * scale * (b == hover ? 1.15f : 1.0f);
            auto r = Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (p);
            const auto col = b == selected ? Theme::accent2 : Theme::accent;
            g.setColour (col.withAlpha (0.25f)); g.fillEllipse (r.expanded (4.0f * scale));
            g.setGradientFill (ColourGradient (col.brighter (0.5f), r.getCentreX(), r.getY() + rad * 0.5f, col.darker (0.5f), r.getX(), r.getBottom(), true));
            g.fillEllipse (r);
            g.setColour (Colours::black.withAlpha (0.85f)); g.drawEllipse (r, 1.0f);
            g.setColour (Colours::white.withAlpha (0.35f)); g.fillEllipse (r.reduced (rad * 0.5f, rad * 0.62f).translated (0.0f, -rad * 0.38f));
            g.setColour (Theme::ink);
            g.setFont (Style::display (10.5f * scale));
            g.drawText (String (b + 1), r, Justification::centred);
        }
        // hover read-out
        const int info = dragging >= 0 ? dragging : hover;
        if (info >= 0 && eq.bandOn (info))
        {
            const int t = (int) eq.value (bid (info, "type"));
            String s = String (info + 1) + "  " + typeNames[t].toUpperCase() + "   " + P::hz (eq.value (bid (info, "freq")));
            if (typeHasGain (t)) s << "   " << P::db (eq.value (bid (info, "gain")));
            if (t == 3 || t == 4) s << "   " << slopeNames[(int) eq.value (bid (info, "slope"))];
            else if (t != 7) s << "   Q " << String (eq.value (bid (info, "q")), 2);
            g.setFont (Style::font (11.0f * scale, true));
            const float tw = GlyphArrangement::getStringWidth (g.getCurrentFont(), s) + 16.0f;
            const auto p = nodePos (info);
            auto box = Rectangle<float> (tw, 18.0f * scale).withCentre ({ p.x, p.y - 22.0f * scale });
            box = box.constrainedWithin (ax.r.reduced (2.0f));
            g.setColour (Colours::black.withAlpha (0.75f)); g.fillRoundedRectangle (box, 3.0f);
            g.setColour (Theme::accent2.withAlpha (0.6f)); g.drawRoundedRectangle (box, 3.0f, 1.0f);
            g.setColour (Theme::text); g.drawText (s, box, Justification::centred);
        }
        if (getNumActive() == 0)
        {
            g.setColour (Theme::dim.withAlpha (0.8f));
            g.setFont (Style::font (12.5f * scale, true));
            g.drawText ("Double-click to add a band", ax.r.withTrimmedTop (ax.r.getHeight() * 0.15f).withHeight (20.0f * scale), Justification::centred);
        }
        ui::glassGlare (g, full);
    }

    int getNumActive() const { int k = 0; for (int b = 0; b < numBands; ++b) k += eq.bandOn (b) ? 1 : 0; return k; }

    int nodeAt (Point<float> p) const
    {
        int best = -1; float bd = 14.0f * scale;
        for (int b = 0; b < numBands; ++b)
            if (eq.bandOn (b)) { const float d = nodePos (b).getDistanceFrom (p); if (d < bd) { bd = d; best = b; } }
        return best;
    }

    void mouseMove (const MouseEvent& e) override
    {
        const int h = nodeAt (e.position);
        if (h != hover) { hover = h; repaint(); }
        setMouseCursor (h >= 0 ? MouseCursor::DraggingHandCursor : MouseCursor::CrosshairCursor);
    }
    void mouseExit (const MouseEvent&) override { hover = -1; repaint(); }

    void mouseDown (const MouseEvent& e) override
    {
        const int b = nodeAt (e.position);
        if (b < 0) return;
        select (b);
        if (e.mods.isPopupMenu()) { bandMenu (b); return; }
        dragging = b;
        startF = eq.value (bid (b, "freq")); startG = eq.value (bid (b, "gain"));
        for (auto* id : { "freq", "gain" }) if (auto* p = eq.apvts.getParameter (bid (b, id))) p->beginChangeGesture();
    }
    void mouseDrag (const MouseEvent& e) override
    {
        if (dragging < 0) return;
        auto ax = axis();
        const float fine = e.mods.isShiftDown() ? 0.15f : 1.0f;
        const auto d = e.position - e.mouseDownPosition;
        const float f = startF * std::pow (ax.hi / ax.lo, d.x * fine / ax.r.getWidth());
        const float g = startG - d.y * fine * (2.0f * range()) / ax.r.getHeight() * ((int) eq.value (bid (dragging, "type")) == 7 ? 2.0f : 1.0f);
        set (bid (dragging, "freq"), jlimit (10.0f, 22000.0f, f), false);
        if (typeHasGain ((int) eq.value (bid (dragging, "type")))) set (bid (dragging, "gain"), jlimit (-30.0f, 30.0f, g), false);
        repaint();
    }
    void mouseUp (const MouseEvent&) override
    {
        if (dragging >= 0) for (auto* id : { "freq", "gain" }) if (auto* p = eq.apvts.getParameter (bid (dragging, id))) p->endChangeGesture();
        dragging = -1;
    }
    void mouseDoubleClick (const MouseEvent& e) override
    {
        const int b = nodeAt (e.position);
        if (b >= 0) { set (bid (b, "on"), 0.0f, true); hover = -1; repaint(); return; }
        // add a band where you clicked: cuts at the extremes, a bell in between
        for (int k = 0; k < numBands; ++k)
        {
            if (eq.bandOn (k)) continue;
            auto ax = axis();
            const float f = jlimit (10.0f, 22000.0f, ax.f (e.position.x));
            const float g = jlimit (-30.0f, 30.0f, jmap (e.position.y, ax.r.getBottom(), ax.r.getY(), -range(), range()));
            const int type = f < 45.0f ? 3 : f > 14000.0f ? 4 : 0;
            set (bid (k, "type"), (float) type, true);
            set (bid (k, "freq"), f, true);
            set (bid (k, "gain"), type == 0 ? g : 0.0f, true);
            set (bid (k, "q"), type == 0 ? 1.0f : 0.71f, true);
            set (bid (k, "on"), 1.0f, true);
            select (k);
            return;
        }
    }
    void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
    {
        int b = nodeAt (e.position);
        if (b < 0) b = selected;
        if (b < 0 || ! eq.bandOn (b)) return;
        const int t = (int) eq.value (bid (b, "type"));
        if (t == 3 || t == 4)
        {
            const int s = jlimit (0, 5, (int) eq.value (bid (b, "slope")) + (w.deltaY > 0 ? 1 : -1));
            set (bid (b, "slope"), (float) s, true);
        }
        else
        {
            const float q = eq.value (bid (b, "q")) * std::pow (2.0f, w.deltaY * (e.mods.isShiftDown() ? 0.4f : 1.6f));
            set (bid (b, "q"), jlimit (0.1f, 18.0f, q), true);
        }
        repaint();
    }

    void bandMenu (int b)
    {
        PopupMenu m, types;
        const int cur = (int) eq.value (bid (b, "type"));
        for (int i = 0; i < typeNames.size(); ++i) types.addItem (10 + i, typeNames[i], true, i == cur);
        m.addSectionHeader ("Band " + String (b + 1));
        m.addSubMenu ("Type", types);
        m.addItem (1, "Reset gain to 0 dB");
        m.addItem (2, "Remove band");
        m.showMenuAsync (PopupMenu::Options(), [this, b] (int r)
        {
            if (r == 1) set (bid (b, "gain"), 0.0f, true);
            else if (r == 2) set (bid (b, "on"), 0.0f, true);
            else if (r >= 10) set (bid (b, "type"), (float) (r - 10), true);
            repaint();
        });
    }

private:
    void select (int b) { selected = b; if (onSelect) onSelect (b); repaint(); }
    void set (const String& id, float v, bool gesture)
    {
        if (auto* p = eq.apvts.getParameter (id))
        {
            if (gesture) p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (v));
            if (gesture) p->endChangeGesture();
        }
    }
    VxEq& eq;
    ui::Spectrum pre, post;
    int dragging = -1;
    float startF = 1000.0f, startG = 0.0f;
};

//==============================================================================
class VxEqEditor : public ui::Editor
{
public:
    VxEqEditor (VxEq& p) : Editor (p, 880, 560), eq (p), display (p)
    {
        addAndMakeVisible (display);
        display.onSelect = [this] (int b) { showBand (b); };
        for (int b = 0; b < numBands; ++b)
        {
            auto& u = bandUi[b];
            u.freq = std::make_unique<ui::Knob> (p.apvts, bid (b, "freq"), "Frequency");
            u.gain = std::make_unique<ui::Knob> (p.apvts, bid (b, "gain"), "Gain", Theme::accent2);
            u.q = std::make_unique<ui::Knob> (p.apvts, bid (b, "q"), "Q");
            u.type = std::make_unique<ui::ChoiceKey> (p.apvts, bid (b, "type"));
            u.slope = std::make_unique<ui::ChoiceKey> (p.apvts, bid (b, "slope"));
            u.on = std::make_unique<ui::Key> (p.apvts, bid (b, "on"), "ON", Theme::good);
            for (auto* k : { u.freq.get(), u.gain.get(), u.q.get() }) addKnob (*k);
            addChildComponent (*u.type); addChildComponent (*u.slope); addChildComponent (*u.on);
            auto& sel = bandKeys[b];
            sel.setButtonText (String (b + 1));
            sel.setColour (TextButton::buttonOnColourId, Theme::accent2);
            sel.setTooltip ("Band " + String (b + 1) + " (lit = on)");
            sel.onClick = [this, b] { display.selected = b; showBand (b); display.repaint(); };
            sel.setConnectedEdges ((b > 0 ? Button::ConnectedOnLeft : 0) | (b < numBands - 1 ? Button::ConnectedOnRight : 0));
            addAndMakeVisible (sel);
        }
        output = std::make_unique<ui::Knob> (p.apvts, "output", "Output");
        addKnob (*output);
        autoGain = std::make_unique<ui::Key> (p.apvts, "autogain", "AUTO GAIN", Theme::accent);
        autoGain->setTooltip ("Auto gain: keeps the loudness about the same while you boost or cut (so you judge tone, not volume)");
        addAndMakeVisible (*autoGain);
        for (int i = 0; i < 3; ++i)
        {
            auto& k = anKeys[i];
            k.setButtonText (i == 0 ? "OFF" : i == 1 ? "PRE" : "PRE+POST");
            k.setColour (TextButton::buttonOnColourId, Theme::accent);
            k.setConnectedEdges ((i > 0 ? Button::ConnectedOnLeft : 0) | (i < 2 ? Button::ConnectedOnRight : 0));
            k.onClick = [this, i] { eq.apvts.state.setProperty ("analyzer", i, nullptr); refreshKeys(); };
            addAndMakeVisible (k);
        }
        rangeKey.setTooltip ("Display range");
        rangeKey.onClick = [this]
        {
            const int r = (int) eq.apvts.state.getProperty ("range", 12);
            eq.apvts.state.setProperty ("range", r == 6 ? 12 : r == 12 ? 24 : r == 24 ? 30 : 6, nullptr);
            refreshKeys(); display.repaint();
        };
        addAndMakeVisible (rangeKey);
        meter.caption = "OUT";
        addAndMakeVisible (meter);
        // start on the first band that's on
        for (int b = 0; b < numBands; ++b) if (p.bandOn (b)) { display.selected = b; break; }
        showBand (display.selected);
        refreshKeys();
        finishSetup();
    }

    void showBand (int b)
    {
        for (int k = 0; k < numBands; ++k)
        {
            auto& u = bandUi[k];
            const bool v = k == b;
            for (Component* c : { (Component*) u.freq.get(), (Component*) u.gain.get(), (Component*) u.q.get(), (Component*) u.type.get(), (Component*) u.on.get() })
                c->setVisible (v);
            u.slope->setVisible (false);
        }
        current = b;
        updateBandControls();
        resized();
    }

    void updateBandControls()
    {
        auto& u = bandUi[current];
        const int t = (int) eq.value (bid (current, "type"));
        u.slope->setVisible (t == 3 || t == 4);
        u.gain->setEnabled (typeHasGain (t));
        u.gain->setAlpha (typeHasGain (t) ? 1.0f : 0.35f);
        u.q->setEnabled (t != 7);
        u.q->setAlpha (t != 7 ? 1.0f : 0.35f);
        lastType = t;
    }

    void refreshKeys()
    {
        const int m = (int) eq.apvts.state.getProperty ("analyzer", 2);
        for (int i = 0; i < 3; ++i) anKeys[i].setToggleState (i == m, dontSendNotification);
        rangeKey.setButtonText (String (CharPointer_UTF8 ("\xc2\xb1")) + String ((int) eq.apvts.state.getProperty ("range", 12)) + " dB");
    }

    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        display.scale = s;
        auto top = r.removeFromTop (roundToInt (24.0f * s));
        auto an = top.removeFromRight (roundToInt (190.0f * s));
        const int aw = an.getWidth() / 4;
        anKeys[0].setBounds (an.removeFromLeft (aw)); anKeys[1].setBounds (an.removeFromLeft (aw)); anKeys[2].setBounds (an);
        top.removeFromRight (roundToInt (6.0f * s));
        rangeKey.setBounds (top.removeFromRight (roundToInt (64.0f * s)));
        auto bk = top.removeFromLeft (roundToInt (8 * 26.0f * s));
        for (int b = 0; b < numBands; ++b) bandKeys[b].setBounds (bk.removeFromLeft (roundToInt (26.0f * s)));
        r.removeFromTop (roundToInt (5.0f * s));
        auto strip = r.removeFromBottom (roundToInt (128.0f * s));
        r.removeFromBottom (roundToInt (10.0f * s));
        display.setBounds (r);

        // control strip: [band panel: ON, TYPE, SLOPE | FREQ GAIN Q]   [OUTPUT, AUTO GAIN, meter]
        strip.removeFromTop (roundToInt (8.0f * s));
        bandPanel = strip.removeFromLeft (roundToInt (strip.getWidth() * 0.66f));
        strip.removeFromLeft (roundToInt (10.0f * s));
        outPanel = strip;
        auto bp = bandPanel.reduced (roundToInt (12.0f * s), roundToInt (12.0f * s));
        auto keys = bp.removeFromLeft (roundToInt (124.0f * s));
        auto& u = bandUi[current];
        const int kh = roundToInt (24.0f * s);
        u.on->setBounds (keys.removeFromTop (kh).withWidth (roundToInt (54.0f * s)));
        keys.removeFromTop (roundToInt (6.0f * s));
        u.type->setBounds (keys.removeFromTop (kh));
        keys.removeFromTop (roundToInt (6.0f * s));
        u.slope->setBounds (keys.removeFromTop (kh));
        bp.removeFromLeft (roundToInt (10.0f * s));
        const int kw = bp.getWidth() / 3;
        u.freq->setBounds (bp.removeFromLeft (kw));
        u.gain->setBounds (bp.removeFromLeft (kw));
        u.q->setBounds (bp);
        auto op = outPanel.reduced (roundToInt (12.0f * s), roundToInt (10.0f * s));
        meter.setBounds (op.removeFromRight (roundToInt (22.0f * s)));
        op.removeFromRight (roundToInt (8.0f * s));
        auto ag = op.removeFromRight (roundToInt (92.0f * s));
        autoGain->setBounds (ag.withSizeKeepingCentre (ag.getWidth(), kh).translated (0, roundToInt (-8.0f * s)));
        autoRead = ag.withSizeKeepingCentre (ag.getWidth(), roundToInt (18.0f * s)).translated (0, roundToInt (20.0f * s));
        output->setBounds (op);
    }

    void paintBody (Graphics& g) override
    {
        section (g, bandPanel, "BAND " + String (current + 1));
        section (g, outPanel, "OUTPUT");
        for (int b = 0; b < numBands; ++b)
            if (bandKeys[b].getToggleState() != (b == current))
                bandKeys[b].setToggleState (b == current, dontSendNotification);
        if (eq.value ("autogain") > 0.5f)
            ui::readout (g, autoRead.toFloat(), P::db (eq.autoGainDb()), Theme::accent, 11.0f * sc());
    }

    void paintOverChildren (Graphics& g) override
    {
        // a small LED on each band key: lit when that band is on
        for (int b = 0; b < numBands; ++b)
        {
            auto r = bandKeys[b].getBounds().toFloat();
            Style::led (g, Rectangle<float> (r.getRight() - 7.0f * sc(), r.getY() + 4.0f * sc(), 4.0f * sc(), 4.0f * sc()), Theme::good, eq.bandOn (b) ? 1.0f : 0.0f);
        }
    }

    void tick() override
    {
        display.update();
        meter.set (gainToDb (eq.outPeak.exchange (0.0f)));
        if ((int) eq.value (bid (current, "type")) != lastType) { updateBandControls(); resized(); }
        repaint (outPanel);
        repaint (bandKeys[0].getBounds().getUnion (bandKeys[numBands - 1].getBounds()));
    }

private:
    struct BandUi { std::unique_ptr<ui::Knob> freq, gain, q; std::unique_ptr<ui::ChoiceKey> type, slope; std::unique_ptr<ui::Key> on; };
    VxEq& eq;
    EqDisplay display;
    BandUi bandUi[numBands];
    TextButton bandKeys[numBands];
    std::unique_ptr<ui::Knob> output;
    std::unique_ptr<ui::Key> autoGain;
    TextButton anKeys[3], rangeKey;
    ui::Meter meter;
    Rectangle<int> bandPanel, outPanel, autoRead;
    int current = 0, lastType = -1;
};

AudioProcessorEditor* VxEq::createEditor() { return new VxEqEditor (*this); }

double eqResponseDb (AudioProcessor& p, double f)
{
    auto* eq = dynamic_cast<VxEq*> (&p);
    if (eq == nullptr) return 0.0;
    double db = eq->value ("output");
    Svf s[4];
    for (int b = 0; b < numBands; ++b)
    {
        if (! eq->bandOn (b)) continue;
        const int n = eq->sectionsFor (b, s);
        std::complex<double> h = 1.0;
        for (int k = 0; k < n; ++k) h *= s[k].response (f, eq->sampleRate);
        db += 20.0 * std::log10 (jmax (1.0e-9, std::abs (h)));
    }
    return db;
}
std::unique_ptr<Processor> makeEq() { return std::make_unique<VxEq>(); }
}
