#include "Style.h"

using namespace juce;

namespace Theme
{
    struct Palette { uint32 bg, bg2, panel, panel2, well, line, text, dim, vfd; };
    static constexpr Palette studio  { 0xff17181b, 0xff1e2024, 0xff2a2d32, 0xff353940, 0xff0c0d0f, 0xff3c4048, 0xffe4e7ec, 0xff8e95a3, 0xff071210 };
    static constexpr Palette classicP { 0xff19202a, 0xff212a35, 0xff2a3542, 0xff384656, 0xff0d1218, 0xff465669, 0xffe2e8ef, 0xff8b9bb0, 0xff07111a };

    ColourMap setSkin (int s)
    {
        s = jlimit (0, 1, s);
        const auto& from = skin == 1 ? classicP : studio;
        const auto& to = s == 1 ? classicP : studio;
        skin = s;
        Colour* slots[] = { &bg, &bg2, &panel, &panel2, &well, &line, &text, &dim, &vfd };
        const uint32* a = &from.bg;
        const uint32* b = &to.bg;
        ColourMap map;
        for (int i = 0; i < 9; ++i)
        {
            *slots[i] = Colour (b[i]);
            if (a[i] != b[i]) map.push_back ({ a[i], b[i] });
        }
        return map;
    }

    Colour tone (Colour c)
    {
        if (skin != 1 || c.getSaturation() > 0.18f) return c;
        return Colour::fromHSV (0.585f, 0.22f, jmin (1.0f, c.getBrightness() * 1.05f), c.getFloatAlpha());
    }

    void remapColours (Component& comp, const ColourMap& map)
    {
        if (map.empty()) return;
        auto& props = comp.getProperties();
        std::vector<std::pair<Identifier, int>> changes;
        for (auto& nv : props)
            if (nv.name.toString().startsWith ("jcclr_") && nv.value.isInt())
            {
                const auto v = (uint32) (int) nv.value;
                for (auto& m : map)
                    if (m.first == v) { changes.push_back ({ nv.name, (int) m.second }); break; }
            }
        for (auto& ch : changes) props.set (ch.first, ch.second);
        if (! changes.empty()) comp.repaint();
        for (auto* child : comp.getChildren()) remapColours (*child, map);
    }
}

namespace Style
{
static bool hasFace (const char* name)
{
    static const auto names = Font::findAllTypefaceNames();
    return names.contains (name);
}

Font font (float height, bool bold)
{
    static const String face = hasFace ("Tahoma") ? "Tahoma" : "Segoe UI";
    return Font (FontOptions (face, height, bold ? Font::bold : Font::plain));
}

Font display (float height)
{
    static const bool bahn = hasFace ("Bahnschrift");
    Font f = bahn ? Font (FontOptions ("Bahnschrift", height * 1.08f, Font::bold)) : Font (FontOptions ("Tahoma", height, Font::bold));
    f.setExtraKerningFactor (bahn ? 0.06f : 0.03f);
    return f;
}

//==============================================================================
static Image makeNoiseTile (const ImageType& type)
{
    Image im (Image::ARGB, 128, 128, true, type);
    Random rnd (0x5eed);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x)
        {
            const float v = rnd.nextFloat();
            im.setPixelAt (x, y, v > 0.5f ? Colours::white.withAlpha ((v - 0.5f) * 0.09f) : Colours::black.withAlpha ((0.5f - v) * 0.14f));
        }
    return im;
}

const Image& noiseTile()
{
    // off the message thread (the splash thread) it hands out a software copy: native images there would be Direct2D
    if (! MessageManager::existsAndIsCurrentThread())
    {
        static const Image soft = makeNoiseTile (SoftwareImageType());
        return soft;
    }
    static const Image img = makeNoiseTile (NativeImageType());
    return img;
}

const Image& brushedStrip()
{
    static Image img = []
    {
        const int w = 768, h = 96;
        Image im (Image::ARGB, w, h, false);
        Random rnd (0xb105);
        std::vector<float> row ((size_t) w);
        for (int y = 0; y < h; ++y)
        {
            // long horizontal streaks: smoothed noise along x, a slightly different base per row
            const float base = 0.5f + (rnd.nextFloat() - 0.5f) * 0.10f;
            float s = 0.0f;
            for (int x = 0; x < w; ++x) { s += (rnd.nextFloat() - 0.5f - s) * 0.08f; row[(size_t) x] = s; }
            for (int x = 0; x < w; ++x)
            {
                const float v = jlimit (0.0f, 1.0f, base + row[(size_t) x] * 0.9f + (rnd.nextFloat() - 0.5f) * 0.035f);
                im.setPixelAt (x, y, Colour::fromFloatRGBA (v, v, v, 1.0f));
            }
        }
        return im;
    }();
    return img;
}

//==============================================================================
static float tight (float radius) { return jmin (radius * 0.45f, 5.0f); }   // 2009 hardware: small radii

void shadow (Graphics& g, Rectangle<float> r, float radius, float size, float alpha)
{
    for (int i = 3; i >= 1; --i)
    {
        const float grow = size * (float) i / 3.0f;
        g.setColour (Colours::black.withAlpha (alpha * (0.18f + 0.12f * (float) (3 - i))));
        g.fillRoundedRectangle (r.expanded (grow * 0.5f).translated (0.0f, grow * 0.6f), tight (radius) + grow * 0.5f);
    }
}

void surface (Graphics& g, Rectangle<float> r, float radius, Colour base, bool withShadow)
{
    const bool cl = Theme::classic();
    base = Theme::tone (base);
    const float rad = cl ? jmin (radius * 0.3f, 3.0f) : tight (radius);
    if (withShadow) shadow (g, r, radius, cl ? 3.0f : 5.0f, cl ? 0.35f : 0.55f);
    g.setGradientFill (ColourGradient (base.brighter (cl ? 0.05f : 0.09f), 0.0f, r.getY(), base.darker (cl ? 0.12f : 0.22f), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, rad);
    // anodised grain (Studio only; Classic is flat paint)
    if (! cl) { g.setTiledImageFill (noiseTile(), 0, 0, 1.0f); g.fillRoundedRectangle (r, rad); }
    // bevel: bright top/left edge, dark bottom edge, black outline
    g.setColour (Colours::black.withAlpha (0.85f));
    g.drawRoundedRectangle (r, rad, 1.0f);
    auto in = r.reduced (1.0f);
    g.setColour (Colours::white.withAlpha (0.13f));
    g.drawHorizontalLine ((int) in.getY(), in.getX() + rad, in.getRight() - rad);
    g.setColour (Colours::white.withAlpha (0.05f));
    g.drawVerticalLine ((int) in.getX(), in.getY() + rad, in.getBottom() - rad);
    g.setColour (Colours::black.withAlpha (0.45f));
    g.drawHorizontalLine ((int) in.getBottom() - 1, in.getX() + rad, in.getRight() - rad);
}

void well (Graphics& g, Rectangle<float> r, float radius)
{
    const float rad = jmin (tight (radius), r.getHeight() * 0.5f);
    g.setColour (Theme::well);
    g.fillRoundedRectangle (r, rad);
    // inner shadow at the top, light catching the bottom lip
    g.setGradientFill (ColourGradient (Colours::black.withAlpha (0.75f), 0.0f, r.getY(), Colours::transparentBlack, 0.0f, r.getY() + jmin (7.0f, r.getHeight() * 0.5f), false));
    g.fillRoundedRectangle (r, rad);
    g.setColour (Colours::black);
    g.drawRoundedRectangle (r, rad, 1.0f);
    g.setColour (Colours::white.withAlpha (0.09f));
    g.drawHorizontalLine ((int) r.getBottom(), r.getX() + rad, r.getRight() - rad);
}

void glow (Graphics& g, Rectangle<float> r, float radius, Colour c, float strength)
{
    const float rad = tight (radius);
    for (int i = 1; i <= 3; ++i)
    {
        const float grow = 1.4f * (float) i;
        g.setColour (c.withAlpha (jlimit (0.0f, 1.0f, strength * (0.24f - 0.065f * (float) i))));
        g.drawRoundedRectangle (r.expanded (grow), rad + grow, 1.8f);
    }
}

void litFill (Graphics& g, Rectangle<float> r, float radius, Colour c)
{
    const float rad = jmin (radius, r.getHeight() * 0.5f);
    // lit body: hot centre, darker rim
    ColourGradient body (c.brighter (0.35f), r.getCentreX(), r.getY() + r.getHeight() * 0.35f, c.darker (0.35f), r.getX(), r.getBottom(), true);
    g.setGradientFill (body);
    g.fillRoundedRectangle (r, rad);
    // specular highlight on the upper half (glossy plastic)
    auto spec = r.reduced (2.0f, 1.5f).withHeight (r.getHeight() * 0.48f);
    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.55f), 0.0f, spec.getY(), Colours::white.withAlpha (0.04f), 0.0f, spec.getBottom(), false));
    g.fillRoundedRectangle (spec, jmax (1.0f, rad - 2.0f));
}

void brushed (Graphics& g, Rectangle<float> r, Colour tint)
{
    if (Theme::classic())
    {
        tint = Theme::tone (tint);
        g.setGradientFill (ColourGradient (tint.brighter (0.08f), 0.0f, r.getY(), tint.darker (0.2f), 0.0f, r.getBottom(), false));
        g.fillRect (r);
        return;
    }
    g.setGradientFill (ColourGradient (tint.brighter (0.15f), 0.0f, r.getY(), tint.darker (0.3f), 0.0f, r.getBottom(), false));
    g.fillRect (r);
    g.setOpacity (0.22f);
    g.drawImage (brushedStrip(), r, RectanglePlacement::stretchToFit);
    g.setOpacity (1.0f);
}

void screw (Graphics& g, Point<float> c, float rad, float angle)
{
    auto r = Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c);
    g.setColour (Colours::black.withAlpha (0.6f));
    g.fillEllipse (r.translated (0.0f, 0.8f).expanded (0.8f));
    g.setGradientFill (ColourGradient (Colour (0xffc9ced6), r.getX(), r.getY(), Colour (0xff4a4f57), r.getRight(), r.getBottom(), false));
    g.fillEllipse (r);
    g.setColour (Colours::black.withAlpha (0.55f));
    g.drawEllipse (r, 0.8f);
    const float dx = std::cos (angle) * rad * 0.72f, dy = std::sin (angle) * rad * 0.72f;
    g.setColour (Colour (0xff22252a));
    g.drawLine (c.x - dx, c.y - dy, c.x + dx, c.y + dy, 1.4f);
    g.setColour (Colours::white.withAlpha (0.35f));
    g.drawLine (c.x - dx + 0.6f, c.y - dy + 0.8f, c.x + dx + 0.6f, c.y + dy + 0.8f, 0.6f);
}

void screws (Graphics& g, Rectangle<float> p, float inset)
{
    if (Theme::classic()) return;   // no hardware screws on the flat skin
    screw (g, { p.getX() + inset, p.getY() + inset }, 3.2f, 0.4f);
    screw (g, { p.getRight() - inset, p.getY() + inset }, 3.2f, 1.3f);
    screw (g, { p.getX() + inset, p.getBottom() - inset }, 3.2f, 2.2f);
    screw (g, { p.getRight() - inset, p.getBottom() - inset }, 3.2f, 0.9f);
}

void engraved (Graphics& g, const String& t, Rectangle<int> r, Justification j, float size, Colour c)
{
    auto f = display (size);
    f.setExtraKerningFactor (0.10f);   // small caps with a little air, like silk-screened panel legends
    g.setFont (f);
    g.setColour (Colours::white.withAlpha (0.07f));
    g.drawText (t, r.translated (0, 1), j, true);
    g.setColour (Colours::black.withAlpha (0.7f));
    g.drawText (t, r.translated (0, -1), j, true);
    g.setColour (c);
    g.drawText (t, r, j, true);
}

void led (Graphics& g, Rectangle<float> r, Colour c, float level)
{
    level = jlimit (0.0f, 1.0f, level);
    if (level > 0.01f)
    {
        g.setColour (c.withAlpha (0.25f * level));
        g.fillEllipse (r.expanded (r.getWidth() * 0.45f));
    }
    const auto on = c.interpolatedWith (c.darker (0.85f), 1.0f - level);
    g.setGradientFill (ColourGradient (on.brighter (0.6f * level + 0.1f), r.getCentreX(), r.getY() + r.getHeight() * 0.35f, on.darker (0.4f), r.getX(), r.getBottom(), true));
    g.fillEllipse (r);
    g.setColour (Colours::black.withAlpha (0.8f));
    g.drawEllipse (r, 1.0f);
    g.setColour (Colours::white.withAlpha (0.35f));
    g.fillEllipse (r.reduced (r.getWidth() * 0.28f).withHeight (r.getHeight() * 0.22f).translated (0.0f, -r.getHeight() * 0.12f));
}

//==============================================================================
// Seven segments: a top, b top-right, c bottom-right, d bottom, e bottom-left, f top-left, g middle
static int segMask (juce_wchar ch)
{
    switch (ch)
    {
        case '0': return 0b0111111; case '1': return 0b0000110; case '2': return 0b1011011; case '3': return 0b1001111;
        case '4': return 0b1100110; case '5': return 0b1101101; case '6': return 0b1111101; case '7': return 0b0000111;
        case '8': return 0b1111111; case '9': return 0b1101111; case '-': return 0b1000000;
        default:  return 0;
    }
}

static void drawDigit (Graphics& g, Rectangle<float> cell, int mask, Colour on, Colour ghost)
{
    const float w = cell.getWidth(), h = cell.getHeight(), t = jmax (1.5f, h * 0.11f), sk = h * 0.09f;
    auto P = [&] (float x, float y) { return Point<float> (cell.getX() + x * w + (0.5f - y) * sk, cell.getY() + y * h); };
    auto seg = [&] (int bit, Point<float> a, Point<float> b, bool horizontal)
    {
        Path p;
        const float ht = t * 0.5f;
        if (horizontal)
        {
            p.startNewSubPath (a.x + ht, a.y); p.lineTo (a.x + t, a.y - ht); p.lineTo (b.x - t, b.y - ht);
            p.lineTo (b.x - ht, b.y); p.lineTo (b.x - t, b.y + ht); p.lineTo (a.x + t, a.y + ht);
        }
        else
        {
            p.startNewSubPath (a.x, a.y + ht); p.lineTo (a.x + ht, a.y + t); p.lineTo (b.x + ht, b.y - t);
            p.lineTo (b.x, b.y - ht); p.lineTo (b.x - ht, b.y - t); p.lineTo (a.x - ht, a.y + t);
        }
        p.closeSubPath();
        const bool lit = (mask >> bit) & 1;
        if (lit) { g.setColour (on.withAlpha (0.28f)); g.strokePath (p, PathStrokeType (t * 0.9f)); }
        g.setColour (lit ? on : ghost);
        g.fillPath (p);
    };
    const float x0 = 0.12f, x1 = 0.88f;
    seg (0, P (x0, 0.06f), P (x1, 0.06f), true);
    seg (1, P (x1, 0.06f), P (x1, 0.5f), false);
    seg (2, P (x1, 0.5f), P (x1, 0.94f), false);
    seg (3, P (x0, 0.94f), P (x1, 0.94f), true);
    seg (4, P (x0, 0.5f), P (x0, 0.94f), false);
    seg (5, P (x0, 0.06f), P (x0, 0.5f), false);
    seg (6, P (x0, 0.5f), P (x1, 0.5f), true);
}

void sevenSeg (Graphics& g, const String& text, Rectangle<float> r, Colour on, bool ghost)
{
    const float h = r.getHeight(), cw = h * 0.56f, dw = h * 0.22f;
    const Colour ghostC = on.withAlpha (ghost ? 0.07f : 0.0f);
    float total = 0.0f;
    for (auto ch : text) total += (ch == '.' || ch == ':') ? dw : cw;
    float x = r.getRight() - total;   // right aligned, like a real display
    for (auto ch : text)
    {
        if (ch == '.' || ch == ':')
        {
            g.setColour (on);
            const float d = jmax (2.0f, h * 0.11f);
            if (ch == '.') g.fillEllipse (x + dw * 0.5f - d * 0.5f, r.getBottom() - d * 1.1f, d, d);
            else
            {
                g.fillEllipse (x + dw * 0.5f - d * 0.5f, r.getY() + h * 0.28f, d, d);
                g.fillEllipse (x + dw * 0.5f - d * 0.5f, r.getY() + h * 0.64f, d, d);
            }
            x += dw;
            continue;
        }
        drawDigit (g, { x, r.getY(), cw * 0.9f, h }, segMask (ch), on, ghostC);
        x += cw;
    }
}

//==============================================================================
// Logo: a chrome-ringed badge. A record with fine grooves, a VU scale arcing over the top with an amber needle,
// and a studio mic capsule (grille + teal band) standing in front. Pure vector, so it scales to any size.
// The emblem: a glossy gunmetal tile (2009 app-icon style) with a recessed glass screen.
// On it, LED meter bars hang from a chrome bridge, deepest in the middle, so together they draw a "V".
void logoEmblem (Graphics& g, Rectangle<float> box, float glowAmt, float lit)
{
    const float s = jmin (box.getWidth(), box.getHeight());
    if (s < 4.0f) return;
    auto b = Rectangle<float> (s, s).withCentre (box.getCentre());
    const bool small = s < 40.0f;
    const float rad = s * 0.23f;

    // soft teal halo
    if (glowAmt > 0.0f)
        for (int i = 1; i <= 5; ++i)
        {
            g.setColour (Theme::accent.withAlpha (0.045f * glowAmt * (float) i));
            g.fillRoundedRectangle (b.expanded (s * 0.022f * (6 - i)), rad + s * 0.022f * (6 - i));
        }
    if (! small)
    {
        g.setColour (Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (b.translated (0.0f, s * 0.025f).expanded (s * 0.01f), rad);
    }

    // chrome rim: light at the top edge, dark underneath
    {
        ColourGradient rim (Colour (0xfff1f4f7), 0.0f, b.getY(), Colour (0xff1d2025), 0.0f, b.getBottom(), false);
        rim.addColour (0.45, Colour (0xff8c939d));
        rim.addColour (0.55, Colour (0xff5a6069));
        g.setGradientFill (rim);
        g.fillRoundedRectangle (b, rad);
    }
    const float rimW = jmax (1.0f, s * 0.032f);
    auto body = b.reduced (rimW);
    const float radB = jmax (1.0f, rad - rimW);
    // gunmetal body
    {
        ColourGradient bg (Colour (0xff474d56), 0.0f, body.getY(), Colour (0xff15171b), 0.0f, body.getBottom(), false);
        bg.addColour (0.5, Colour (0xff2a2e34));
        g.setGradientFill (bg);
        g.fillRoundedRectangle (body, radB);
        if (! small)
        {
            Graphics::ScopedSaveState ss (g);
            Path clip; clip.addRoundedRectangle (body, radB);
            g.reduceClipRegion (clip);
            g.setTiledImageFill (noiseTile(), 0, 0, 0.5f);
            g.fillRect (body);
        }
    }

    // recessed glass screen
    auto scr = body.reduced (s * (small ? 0.07f : 0.085f));
    const float radS = radB * 0.62f;
    if (! small)
    {
        g.setColour (Colours::white.withAlpha (0.10f));                      // lit lower lip
        g.fillRoundedRectangle (scr.translated (0.0f, s * 0.012f).expanded (s * 0.006f), radS);
        g.setColour (Colours::black.withAlpha (0.9f));                       // dark upper lip
        g.fillRoundedRectangle (scr.translated (0.0f, -s * 0.008f).expanded (s * 0.006f), radS);
    }
    g.setGradientFill (ColourGradient (Colour (0xff0e1f1e), scr.getCentreX(), scr.getY() + scr.getHeight() * 0.35f,
                                       Colour (0xff020505), scr.getX(), scr.getBottom(), true));
    g.fillRoundedRectangle (scr, radS);

    // the V of meter bars
    const int n = small ? 5 : 9;
    auto area = scr.reduced (scr.getWidth() * (small ? 0.12f : 0.13f), scr.getHeight() * (small ? 0.14f : 0.13f));
    const float bridgeH = jmax (1.0f, s * (small ? 0.06f : 0.04f));
    auto bridge = area.removeFromTop (bridgeH);
    area.removeFromTop (jmax (1.0f, s * 0.025f));
    const float slot = area.getWidth() / n, bw = slot * (small ? 0.72f : 0.64f);
    const float c = (n - 1) * 0.5f;
    const float segH = s * 0.038f, gap = jmax (0.6f, s * 0.013f);
    const int segsMax = small ? 1 : jmax (3, (int) std::floor ((area.getHeight() + gap) / (segH + gap)));
    // every bar's depth, as a fraction of the whole height
    auto depthOf = [&] (int i) { return 0.28f + 0.72f * (1.0f - std::abs (i - c) / c); };

    for (int i = 0; i < n; ++i)
    {
        const float x = area.getX() + i * slot + (slot - bw) * 0.5f;
        const float d = depthOf (i);
        if (small) continue;   // small sizes draw a bold V stroke below instead
        const int segs = jmax (1, (int) std::round (segsMax * d));
        for (int k = 0; k < segs; ++k)
        {
            auto seg = Rectangle<float> (x, area.getY() + k * (segH + gap), bw, segH);
            const float frac = (float) k / (float) (segsMax - 1);              // depth on the whole scale
            const bool peak = k == segs - 1;                       // the peaks trace the V
            const bool isTip = peak && d > 0.95f;
            auto col = isTip ? Theme::accent2 : peak ? Theme::accent.brighter (0.45f) : Theme::accent.withMultipliedBrightness (0.62f);
            juce::ignoreUnused (frac);
            const float on = jlimit (0.0f, 1.0f, lit * (segsMax + 1) - (float) k);   // lights from the bridge down
            g.setColour (col.withAlpha (0.10f));                                     // ghost cell
            g.fillRect (seg);
            if (on > 0.0f)
            {
                g.setColour (col.withAlpha (0.28f * on));
                g.fillRect (seg.expanded (jmax (0.8f, s * 0.008f)));                 // bloom
                g.setGradientFill (ColourGradient (col.brighter (0.55f).withAlpha (on), 0.0f, seg.getY(), col.withAlpha (on), 0.0f, seg.getBottom(), false));
                g.fillRect (seg);
            }
        }
    }
    if (small)
    {
        // a bold, glowing V that still reads at 16 px
        Path v;
        const float inset = area.getWidth() * 0.06f;
        v.startNewSubPath (area.getX() + inset, area.getY());
        v.lineTo (area.getCentreX(), area.getBottom());
        v.lineTo (area.getRight() - inset, area.getY());
        const float w = jmax (1.6f, s * 0.13f);
        g.setColour (Theme::accent.withAlpha (0.35f));
        g.strokePath (v, PathStrokeType (w * 1.6f, PathStrokeType::mitered, PathStrokeType::square));
        g.setGradientFill (ColourGradient (Theme::accent.brighter (0.6f), 0.0f, area.getY(), Theme::accent, 0.0f, area.getBottom(), false));
        g.strokePath (v, PathStrokeType (w, PathStrokeType::mitered, PathStrokeType::square));
    }
    // chrome bridge the bars hang from
    g.setGradientFill (ColourGradient (Colour (0xfff4f6f8), 0.0f, bridge.getY(), Colour (0xff6d747d), 0.0f, bridge.getBottom(), false));
    g.fillRoundedRectangle (bridge, bridgeH * 0.5f);
    if (! small)
    {
        // two tiny screws at the bridge ends
        for (float bx : { bridge.getX() - s * 0.03f, bridge.getRight() + s * 0.03f })
        {
            g.setColour (Colour (0xff9aa1aa));
            g.fillEllipse (bx - s * 0.018f, bridge.getCentreY() - s * 0.018f, s * 0.036f, s * 0.036f);
            g.setColour (Colours::black.withAlpha (0.6f));
            g.drawLine (bx - s * 0.012f, bridge.getCentreY(), bx + s * 0.012f, bridge.getCentreY(), jmax (0.5f, s * 0.006f));
        }
        // glass reflection of the bars
        g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.06f), 0.0f, scr.getY(), Colours::transparentWhite, 0.0f, scr.getCentreY(), false));
        g.fillRoundedRectangle (scr.withHeight (scr.getHeight() * 0.5f), radS);
    }

    // classic gloss over the top half of the tile
    {
        Path gloss;
        auto top = body.withHeight (body.getHeight() * 0.52f);
        gloss.startNewSubPath (top.getX(), top.getBottom());
        gloss.lineTo (top.getX(), top.getY() + radB);
        gloss.quadraticTo (top.getX(), top.getY(), top.getX() + radB, top.getY());
        gloss.lineTo (top.getRight() - radB, top.getY());
        gloss.quadraticTo (top.getRight(), top.getY(), top.getRight(), top.getY() + radB);
        gloss.lineTo (top.getRight(), top.getBottom() - top.getHeight() * 0.12f);
        gloss.quadraticTo (top.getCentreX(), top.getBottom() - top.getHeight() * 0.38f, top.getX(), top.getBottom());
        gloss.closeSubPath();
        g.setGradientFill (ColourGradient (Colours::white.withAlpha (small ? 0.20f : 0.17f), 0.0f, top.getY(), Colours::white.withAlpha (0.015f), 0.0f, top.getBottom(), false));
        g.fillPath (gloss);
    }
    // crisp edges
    g.setColour (Colours::black.withAlpha (0.75f));
    g.drawRoundedRectangle (b.reduced (0.5f), rad, 1.0f);
    if (! small)
    {
        g.setColour (Colours::white.withAlpha (0.35f));
        g.drawLine (body.getX() + radB, body.getY() + 0.5f, body.getRight() - radB, body.getY() + 0.5f, 1.0f);
    }
}

// Wordmark: wide, technical caps. VOX is lit teal glass, DECK is polished chrome; both bevelled.
static Font wordFont (float h)
{
    static const bool haveBahn = Font::findAllTypefaceNames().contains ("Bahnschrift");
    Font f = haveBahn ? Font (FontOptions ("Bahnschrift", h * 0.92f, Font::bold)) : Font (FontOptions ("Tahoma", h * 0.86f, Font::bold));
    f.setExtraKerningFactor (haveBahn ? 0.10f : 0.06f);
    return f;
}

float wordmarkWidth (float h)
{
    const auto f = wordFont (h);
    return GlyphArrangement::getStringWidth (f, "VOX") + h * 0.10f + GlyphArrangement::getStringWidth (f, "DECK");
}

void logoWordmark (Graphics& g, Rectangle<float> r, float alpha)
{
    if (alpha <= 0.0f) return;
    const float h = r.getHeight();
    const auto f = wordFont (h);
    const float wv = GlyphArrangement::getStringWidth (f, "VOX");
    const float baseline = r.getY() + h * 0.5f + f.getAscent() * 0.5f - f.getDescent() * 0.15f;
    auto pathFor = [&] (const String& t, float x)
    {
        GlyphArrangement ga;
        ga.addLineOfText (f, t, x, baseline);
        Path p;
        ga.createPath (p);
        return p;
    };
    const Path vox = pathFor ("VOX", r.getX()), deck = pathFor ("DECK", r.getX() + wv + h * 0.10f);
    const auto bounds = vox.getBounds().getUnion (deck.getBounds());
    const float top = bounds.getY(), bot = bounds.getBottom();

    // Bahnschrift's variable weights don't always come through, so thicken the glyphs by stroking them
    const float wgt = h * 0.045f;
    const PathStrokeType thick (wgt, PathStrokeType::mitered, PathStrokeType::butt);
    const float dy = jmax (1.0f, h * 0.04f);
    // engraved drop shadow + a crisp dark edge
    g.setColour (Colours::black.withAlpha (0.8f * alpha));
    for (auto* p : { &vox, &deck })
    {
        g.strokePath (*p, PathStrokeType (wgt + h * 0.03f, PathStrokeType::mitered, PathStrokeType::butt), AffineTransform::translation (0.0f, dy));
        g.strokePath (*p, PathStrokeType (wgt + h * 0.03f, PathStrokeType::mitered, PathStrokeType::butt));
    }
    // VOX: teal glass, bright core with a darker waist, faint glow
    {
        ColourGradient cg (Theme::accent.brighter (0.9f).withAlpha (alpha), 0.0f, top, Theme::accent.darker (0.35f).withAlpha (alpha), 0.0f, bot, false);
        cg.addColour (0.48, Theme::accent.brighter (0.25f).withAlpha (alpha));
        cg.addColour (0.52, Theme::accent.withAlpha (alpha));
        g.setColour (Theme::accent.withAlpha (0.16f * alpha));
        g.strokePath (vox, PathStrokeType (wgt + h * 0.09f));
        g.setGradientFill (cg);
        g.strokePath (vox, thick);
        g.fillPath (vox);
    }
    // DECK: chrome with the classic horizon band
    {
        ColourGradient cg (Colour (0xffffffff).withAlpha (alpha), 0.0f, top, Colour (0xffd9dee4).withAlpha (alpha), 0.0f, bot, false);
        cg.addColour (0.46, Colour (0xffb7bec7).withAlpha (alpha));
        cg.addColour (0.50, Colour (0xff6c737c).withAlpha (alpha));
        cg.addColour (0.75, Colour (0xff9aa2ab).withAlpha (alpha));
        g.setGradientFill (cg);
        g.strokePath (deck, thick);
        g.fillPath (deck);
    }
}
Array<Range<float>> wordmarkLetters (Rectangle<float> r)
{
    const float h = r.getHeight();
    const auto f = wordFont (h);
    const float wv = GlyphArrangement::getStringWidth (f, "VOX");
    Array<Range<float>> out;
    auto add = [&] (const String& t, float x)
    {
        GlyphArrangement ga;
        ga.addLineOfText (f, t, x, r.getCentreY());
        for (int i = 0; i < ga.getNumGlyphs(); ++i)
        {
            auto b = ga.getBoundingBox (i, 1, true);
            out.add ({ b.getX() - h * 0.06f, b.getRight() + h * 0.06f });
        }
    };
    add ("VOX", r.getX());
    add ("DECK", r.getX() + wv + h * 0.10f);
    // touching letters share the seam between them so the reveal never doubles or drops a sliver
    for (int i = 1; i < out.size(); ++i)
        if (out[i].getStart() < out[i - 1].getEnd())
        {
            const float mid = (out[i].getStart() + out[i - 1].getEnd()) * 0.5f;
            out.getReference (i - 1).setEnd (mid);
            out.getReference (i).setStart (mid);
        }
    return out;
}

Image renderEmblem (int size)
{
    Image img (Image::ARGB, size, size, true);
    Graphics g (img);
    logoEmblem (g, Rectangle<float> ((float) size, (float) size).reduced (size * 0.02f), 0.0f);
    return img;
}
}
