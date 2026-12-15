#include "MainComponent.h"
#include "Storage.h"
#include "Bridge.h"
#include "PluginManager.h"
#include "MicStartersUi.h"
#include "VxCore.h"
#include "Anim.h"
#include "VoiceFx.h"
#include "AppPicker.h"
#include "ControlUi.h"
#include "Updater.h"

using namespace juce;

static Font uiFont (float h, bool bold = false) { return Style::font (h, bold); }

//==============================================================================
VoxLookAndFeel::VoxLookAndFeel()
{
    setDefaultSansSerifTypefaceName ("Tahoma");
    refreshColours();
}

void VoxLookAndFeel::refreshColours()
{
    setColour (ResizableWindow::backgroundColourId, Theme::bg);
    setColour (TextButton::buttonColourId, Theme::panel2);
    setColour (TextButton::buttonOnColourId, Theme::accent);
    setColour (TextButton::textColourOffId, Theme::text);
    setColour (TextButton::textColourOnId, Theme::ink);
    setColour (Label::textColourId, Theme::text);
    setColour (ComboBox::backgroundColourId, Theme::well);
    setColour (ComboBox::outlineColourId, Theme::line);
    setColour (ComboBox::textColourId, Theme::text);
    setColour (ComboBox::arrowColourId, Theme::dim);
    setColour (PopupMenu::backgroundColourId, Theme::panel);
    setColour (PopupMenu::textColourId, Theme::text);
    setColour (PopupMenu::highlightedBackgroundColourId, Theme::accent.withAlpha (0.18f));
    setColour (PopupMenu::highlightedTextColourId, Theme::text);
    setColour (TextEditor::backgroundColourId, Theme::well);
    setColour (TextEditor::outlineColourId, Theme::line);
    setColour (TextEditor::focusedOutlineColourId, Theme::accent);
    setColour (TextEditor::textColourId, Theme::text);
    setColour (TextEditor::highlightColourId, Theme::accent.withAlpha (0.3f));
    setColour (CaretComponent::caretColourId, Theme::accent);
    setColour (Slider::thumbColourId, Theme::text);
    setColour (Slider::trackColourId, Theme::accent);
    setColour (Slider::backgroundColourId, Theme::line);
    setColour (Slider::rotarySliderFillColourId, Theme::accent);
    setColour (Slider::rotarySliderOutlineColourId, Theme::line);
    setColour (Slider::textBoxTextColourId, Theme::dim);
    setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    setColour (Slider::textBoxBackgroundColourId, Colours::transparentBlack);
    setColour (Slider::textBoxHighlightColourId, Theme::accent.withAlpha (0.3f));
    setColour (ToggleButton::textColourId, Theme::text);
    setColour (ToggleButton::tickColourId, Theme::ink);
    setColour (ToggleButton::tickDisabledColourId, Theme::dim);
    setColour (ScrollBar::thumbColourId, Theme::line.brighter (0.2f));
    setColour (AlertWindow::backgroundColourId, Theme::panel);
    setColour (AlertWindow::textColourId, Theme::text);
    setColour (AlertWindow::outlineColourId, Theme::line);
    setColour (TooltipWindow::backgroundColourId, Theme::panel2);
    setColour (TooltipWindow::textColourId, Theme::text);
    setColour (TooltipWindow::outlineColourId, Theme::line);
    setColour (ListBox::backgroundColourId, Theme::panel);
    setColour (DocumentWindow::backgroundColourId, Theme::bg);
}

// Buttons are 2009 hardware keys: a 1 px dark edge, a bevelled face with a soft top-to-bottom gradient, an inset when
// pressed, and a backlight glowing *inside* the key when it's on (the legend lights up, the key doesn't turn into a sweet).
// Buttons marked "tab" are flat tabs with a lit underline. Connected edges (transport group) share their borders.
void VoxLookAndFeel::drawButtonBackground (Graphics& g, Button& b, const Colour& bgc, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.5f, 2.0f);
    const float hov = Animator::get().value (b, "anHov", over ? 1.0f : 0.0f, 0.25f);
    const float on  = Animator::get().value (b, "anOn", b.getToggleState() ? 1.0f : 0.0f, 0.22f);
    const auto lit = b.findColour (TextButton::buttonOnColourId);

    if (b.getProperties()["tab"])
    {
        g.setGradientFill (ColourGradient (Theme::tone (Colour (0xff2e3238)).brighter (0.07f * hov + 0.05f * on), 0.0f, r.getY(),
                                           Theme::tone (Colour (0xff1e2025)), 0.0f, r.getBottom(), false));
        g.fillRect (r);
        g.setColour (Colours::black.withAlpha (0.75f));
        g.drawRect (r, 1.0f);
        g.setColour (Colours::white.withAlpha (0.07f));
        g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + 1.0f, r.getRight() - 1.0f);
        if (on > 0.001f)
        {
            auto line = Rectangle<float> (r.getX() + 3.0f, r.getBottom() - 3.5f, r.getWidth() - 6.0f, 2.5f);
            g.setGradientFill (ColourGradient (lit.withAlpha (0.0f), 0.0f, line.getY() - 10.0f, lit.withAlpha (0.22f * on), 0.0f, line.getY(), false));
            g.fillRect (line.withY (line.getY() - 10.0f).withHeight (10.0f));
            g.setColour (lit.withAlpha (on));
            g.fillRect (line);
        }
        return;
    }

    const bool cl = b.isConnectedOnLeft(), cr = b.isConnectedOnRight();
    if (cl) r.setLeft (r.getX() - 1.5f);
    if (cr) r.setRight (r.getRight() + 1.5f);
    const bool flat = Theme::classic();   // Classic: flat FL-style keys
    const float rad = flat ? 2.0f : 2.5f;
    auto rounded = [&] (Rectangle<float> rr, float rd)
    {
        Path p;
        p.addRoundedRectangle (rr.getX(), rr.getY(), rr.getWidth(), rr.getHeight(), rd, rd, ! cl, ! cr, ! cl, ! cr);
        return p;
    };
    // seat shadow + 1 px dark edge
    g.setColour (Colours::black.withAlpha (0.35f));
    g.fillPath (rounded (r.translated (0.0f, 1.0f), rad));
    g.setColour (Colours::black.withAlpha (0.92f));
    g.fillPath (rounded (r, rad));

    auto face = r.reduced (1.0f);
    auto c = Theme::tone (bgc).brighter (0.08f * hov);
    auto top = c.brighter (flat ? 0.07f : 0.20f), bot = c.darker (flat ? 0.12f : 0.32f);
    if (on > 0.001f)   // backlit: the face takes on a deep tint of the light behind it
    {
        top = top.interpolatedWith (lit.darker (0.9f), 0.7f * on);
        bot = bot.interpolatedWith (lit.darker (1.6f), 0.7f * on);
    }
    if (down) std::swap (top, bot);
    const auto facePath = rounded (face, rad - 0.8f);
    g.setGradientFill (ColourGradient (top, 0.0f, face.getY(), bot, 0.0f, face.getBottom(), false));
    g.fillPath (facePath);
    if (on > 0.001f)
    {
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (facePath);
        g.setGradientFill (ColourGradient (lit.withAlpha (0.42f * on), face.getCentreX(), face.getCentreY(),
                                           lit.withAlpha (0.0f), face.getCentreX() + face.getWidth() * 0.62f, face.getCentreY(), true));
        g.fillRect (face);
    }
    // bevel: light top edge, dark bottom edge (flipped when pressed)
    g.setColour (Colours::white.withAlpha (down ? 0.04f : 0.17f + 0.05f * hov));
    g.drawHorizontalLine ((int) face.getY(), face.getX() + (cl ? 0.0f : 1.5f), face.getRight() - (cr ? 0.0f : 1.5f));
    g.setColour (Colours::black.withAlpha (down ? 0.05f : 0.35f));
    g.drawHorizontalLine ((int) face.getBottom() - 1, face.getX() + 1.0f, face.getRight() - 1.0f);
    if (cl) { g.setColour (Colours::black.withAlpha (0.8f)); g.drawVerticalLine ((int) r.getX(), r.getY(), r.getBottom()); }
}
void VoxLookAndFeel::drawButtonText (Graphics& g, TextButton& b, bool, bool down)
{
    auto f = getTextButtonFont (b, b.getHeight());
    f.setExtraKerningFactor (0.03f);
    g.setFont (f);
    const bool on = b.getToggleState();
    const bool tab = b.getProperties()["tab"];
    const auto lit = b.findColour (TextButton::buttonOnColourId);
    auto c = on ? (tab ? Theme::text : lit.brighter (0.75f).interpolatedWith (Colours::white, 0.25f))
                : b.findColour (TextButton::textColourOffId).withMultipliedAlpha (tab ? 0.75f : 0.92f);
    if (! b.isEnabled()) c = c.withMultipliedAlpha (0.4f);
    auto area = b.getLocalBounds().reduced (5, 2).translated (0, down ? 1 : 0);
    if (tab) area = area.withTrimmedBottom (2);
    if (on && ! tab)
    {
        g.setColour (lit.withAlpha (0.45f));   // the legend glows a little, like a backlit key
        g.drawFittedText (b.getButtonText(), area.translated (0, 1), Justification::centred, 1, 0.75f);
    }
    else
    {
        g.setColour (Colours::black.withAlpha (0.8f));   // engraved
        g.drawFittedText (b.getButtonText(), area.translated (0, 1), Justification::centred, 1, 0.75f);
    }
    g.setColour (c);
    g.drawFittedText (b.getButtonText(), area, Justification::centred, 1, 0.75f);
}
// fader cap: machined block with three grip grooves and a coloured index line
static void faderCap (Graphics& g, Rectangle<float> cap, Colour index, bool horizontal)
{
    g.setColour (Colours::black.withAlpha (0.55f));
    g.fillRoundedRectangle (cap.translated (horizontal ? 1.5f : 0.0f, 2.5f).expanded (1.0f), 2.5f);
    ColourGradient metal (Colour (0xffe9edf2), cap.getX(), cap.getY(), Colour (0xff7c838e), horizontal ? cap.getRight() : cap.getX(), horizontal ? cap.getY() : cap.getBottom(), false);
    metal.addColour (0.5, Colour (0xffb7bec8));
    g.setGradientFill (metal);
    g.fillRoundedRectangle (cap, 2.0f);
    g.setColour (Colours::black.withAlpha (0.85f));
    g.drawRoundedRectangle (cap, 2.0f, 1.0f);
    for (int i = -1; i <= 1; ++i)
    {
        if (i == 0) continue;
        if (horizontal)
        {
            const float x = cap.getCentreX() + i * cap.getWidth() * 0.24f;
            g.setColour (Colours::black.withAlpha (0.45f)); g.drawVerticalLine ((int) x, cap.getY() + 3.0f, cap.getBottom() - 3.0f);
            g.setColour (Colours::white.withAlpha (0.55f)); g.drawVerticalLine ((int) x + 1, cap.getY() + 3.0f, cap.getBottom() - 3.0f);
        }
        else
        {
            const float y = cap.getCentreY() + i * cap.getHeight() * 0.26f;
            g.setColour (Colours::black.withAlpha (0.45f)); g.drawHorizontalLine ((int) y, cap.getX() + 3.0f, cap.getRight() - 3.0f);
            g.setColour (Colours::white.withAlpha (0.55f)); g.drawHorizontalLine ((int) y + 1, cap.getX() + 3.0f, cap.getRight() - 3.0f);
        }
    }
    g.setColour (index);
    if (horizontal) g.fillRect (cap.getCentreX() - 1.0f, cap.getY() + 2.0f, 2.0f, cap.getHeight() - 4.0f);
    else g.fillRect (cap.getX() + 2.0f, cap.getCentreY() - 1.0f, cap.getWidth() - 4.0f, 2.0f);
}

void VoxLookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                                       Slider::SliderStyle style, Slider& s)
{
    const auto accent = s.findColour (Slider::trackColourId);
    if (style == Slider::LinearVertical)
    {
        const float cx = x + w * 0.5f;
        // scale: engraved ticks with dB numbers on wide faders
        const bool labels = w >= 56;
        for (double v : { 12.0, 6.0, 0.0, -6.0, -12.0, -24.0, -40.0 })
        {
            const float ty = (float) s.getPositionOfValue (v);
            const bool zero = v == 0.0;
            g.setColour (zero ? Theme::text.withAlpha (0.7f) : Theme::dim.withAlpha (0.45f));
            g.drawHorizontalLine ((int) ty, cx - (zero ? 14.0f : 11.0f), cx - 6.0f);
            g.drawHorizontalLine ((int) ty, cx + 6.0f, cx + (zero ? 14.0f : 11.0f));
            if (labels)
            {
                g.setFont (Style::font (8.5f, true));
                g.drawText (String ((int) v), (int) cx + 15, (int) ty - 5, 22, 10, Justification::centredLeft, false);
            }
        }
        // slot
        Rectangle<float> slot (cx - 2.5f, (float) y, 5.0f, (float) h);
        Style::well (g, slot, 2.5f);
        g.setColour (accent.withAlpha (0.85f));
        g.fillRect (cx - 1.0f, pos, 2.0f, (float) (y + h) - pos);
        faderCap (g, Rectangle<float> (cx - 14.0f, pos - 9.0f, 28.0f, 18.0f), accent, false);
        return;
    }
    if (style == Slider::LinearHorizontal && s.getProperties()["fader"])
    {
        const float cy = y + h * 0.5f;
        Style::well (g, { (float) x, cy - 2.5f, (float) w, 5.0f }, 2.5f);
        g.setColour (accent.withAlpha (0.85f));
        g.fillRect ((float) x + 1.0f, cy - 1.0f, jmax (0.0f, pos - (float) x - 1.0f), 2.0f);
        const float zero = (float) s.getPositionOfValue (0.0);
        g.setColour (Theme::text.withAlpha (0.6f));
        g.drawVerticalLine ((int) zero, cy - 10.0f, cy - 5.0f);
        g.drawVerticalLine ((int) zero, cy + 5.0f, cy + 10.0f);
        faderCap (g, Rectangle<float> (pos - 8.0f, cy - 11.0f, 16.0f, 22.0f), accent, true);
        return;
    }
    if (style == Slider::LinearHorizontal || style == Slider::LinearBar)
    {
        const float cy = y + h * 0.5f;
        Style::well (g, { (float) x, cy - 2.5f, (float) w, 5.0f }, 2.5f);
        g.setColour (accent);
        g.fillRect ((float) x + 1.0f, cy - 1.0f, jmax (0.0f, pos - (float) x - 1.0f), 2.0f);
        Rectangle<float> knob (pos - 6.5f, cy - 6.5f, 13.0f, 13.0f);
        g.setColour (Colours::black.withAlpha (0.5f));
        g.fillEllipse (knob.translated (0.0f, 1.5f));
        g.setGradientFill (ColourGradient (Colour (0xffeef2f6), knob.getX(), knob.getY(), Colour (0xff6c737d), knob.getRight(), knob.getBottom(), false));
        g.fillEllipse (knob);
        g.setColour (Colours::black.withAlpha (0.8f));
        g.drawEllipse (knob, 1.0f);
        return;
    }
    LookAndFeel_V4::drawLinearSlider (g, x, y, w, h, pos, minPos, maxPos, style, s);
}

// Machined knob: tick scale, teal value arc, knurled skirt, brushed cap with a pointer line.
void VoxLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float start, float end, Slider& s)
{
    const auto accent = s.findColour (Slider::rotarySliderFillColourId);
    auto area = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
    const float size = jmin (area.getWidth(), area.getHeight());
    auto r = area.withSizeKeepingCentre (size, size);
    const auto c = r.getCentre();
    const float radius = size * 0.5f;
    const float angle = start + pos * (end - start);
    const bool small = size < 34.0f;

    // tick scale
    if (! small)
        for (int i = 0; i <= 10; ++i)
        {
            const float a = start + (end - start) * (float) i / 10.0f;
            const float r0 = radius * 0.86f, r1 = radius * (i % 5 == 0 ? 1.0f : 0.94f);
            g.setColour (Theme::dim.withAlpha (i % 5 == 0 ? 0.8f : 0.45f));
            g.drawLine (c.x + std::sin (a) * r0, c.y - std::cos (a) * r0, c.x + std::sin (a) * r1, c.y - std::cos (a) * r1, 1.0f);
        }
    // value arc (bipolar knobs light from the middle)
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float from = bipolar ? start + (float) s.valueToProportionOfLength (0.0) * (end - start) : start;
    const float arcR = radius * (small ? 0.92f : 0.80f);
    Path track; track.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, start, end, true);
    g.setColour (Colours::black.withAlpha (0.7f));
    g.strokePath (track, PathStrokeType (small ? 2.5f : 3.0f));
    if (std::abs (angle - from) > 0.01f)
    {
        Path val; val.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, jmin (from, angle), jmax (from, angle), true);
        g.setColour (accent.withAlpha (0.3f));
        g.strokePath (val, PathStrokeType (small ? 4.0f : 5.0f));
        g.setColour (accent);
        g.strokePath (val, PathStrokeType (small ? 2.0f : 2.4f));
    }

    // knurled skirt
    const float skirtR = radius * (small ? 0.72f : 0.66f);
    auto skirt = Rectangle<float> (skirtR * 2.0f, skirtR * 2.0f).withCentre (c);
    g.setColour (Colours::black.withAlpha (0.6f));
    g.fillEllipse (skirt.translated (0.0f, 1.8f).expanded (1.0f));
    g.setGradientFill (ColourGradient (Colour (0xff4b5059), skirt.getX(), skirt.getY(), Colour (0xff121417), skirt.getRight(), skirt.getBottom(), false));
    g.fillEllipse (skirt);
    const int knurls = small ? 16 : 28;
    for (int i = 0; i < knurls; ++i)
    {
        const float a = MathConstants<float>::twoPi * (float) i / (float) knurls;
        g.setColour (Colours::white.withAlpha (0.07f + 0.08f * std::max (0.0f, -std::cos (a + 0.8f))));
        g.drawLine (c.x + std::sin (a) * skirtR * 0.82f, c.y - std::cos (a) * skirtR * 0.82f, c.x + std::sin (a) * skirtR, c.y - std::cos (a) * skirtR, 1.0f);
    }
    // brushed cap
    const float capR = skirtR * 0.74f;
    auto cap = Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (c);
    g.setGradientFill (ColourGradient (Colour (0xffdfe4ea), c.x - capR * 0.5f, c.y - capR * 0.7f, Colour (0xff555b64), c.x + capR, c.y + capR, true));
    g.fillEllipse (cap);
    g.setColour (Colours::white.withAlpha (0.25f));
    g.drawEllipse (cap.reduced (capR * 0.35f), 0.6f);
    g.setColour (Colours::black.withAlpha (0.7f));
    g.drawEllipse (cap, 0.8f);
    g.drawEllipse (skirt, 1.0f);
    // pointer
    const Point<float> tip (c.x + std::sin (angle) * skirtR * 0.95f, c.y - std::cos (angle) * skirtR * 0.95f);
    const Point<float> base (c.x + std::sin (angle) * capR * 0.25f, c.y - std::cos (angle) * capR * 0.25f);
    g.setColour (Colours::black.withAlpha (0.6f));
    g.drawLine ({ base.translated (0.6f, 0.8f), tip.translated (0.6f, 0.8f) }, 2.2f);
    g.setColour (accent.brighter (0.3f));
    g.drawLine ({ base, tip }, small ? 1.8f : 2.2f);
}

// Toggle boxes are small LED buttons.
void VoxLookAndFeel::drawTickBox (Graphics& g, Component& comp, float x, float y, float w, float h, bool ticked, bool enabled, bool over, bool)
{
    Rectangle<float> r (x, y, w, h);
    r = r.withSizeKeepingCentre (jmin (w, h), jmin (w, h)).reduced (1.0f);
    const float on = Animator::get().value (comp, "anTick", ticked ? 1.0f : 0.0f, 0.25f);
    Style::well (g, r, 3.0f);
    auto lamp = r.reduced (r.getWidth() * 0.22f);
    Style::led (g, lamp, enabled ? Theme::accent : Theme::dim, on);
    if (over && ! ticked) { g.setColour (Theme::accent.withAlpha (0.35f)); g.drawRoundedRectangle (r, 3.0f, 1.0f); }
}

void VoxLookAndFeel::drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox& box)
{
    Rectangle<float> r (0.0f, 0.0f, (float) w, (float) h);
    Style::well (g, r.reduced (0.5f), 4.0f);
    if (box.hasKeyboardFocus (true)) { g.setColour (Theme::accent.withAlpha (0.6f)); g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f); }
    // arrow button section
    auto btn = r.removeFromRight (20.0f).reduced (2.0f);
    g.setGradientFill (ColourGradient (Theme::panel2.brighter (0.15f), 0.0f, btn.getY(), Theme::panel2.darker (0.3f), 0.0f, btn.getBottom(), false));
    g.fillRoundedRectangle (btn, 2.5f);
    Path tri;
    const float cx = btn.getCentreX(), cy = btn.getCentreY();
    tri.addTriangle (cx - 3.5f, cy - 1.5f, cx + 3.5f, cy - 1.5f, cx, cy + 2.5f);
    g.setColour (Theme::text.withAlpha (0.8f));
    g.fillPath (tri);
}

void VoxLookAndFeel::fillTextEditorBackground (Graphics& g, int w, int h, TextEditor&)
{
    Style::well (g, { 0.5f, 0.5f, (float) w - 1.0f, (float) h - 1.0f }, 4.0f);
}

void VoxLookAndFeel::drawTextEditorOutline (Graphics& g, int w, int h, TextEditor& te)
{
    if (te.hasKeyboardFocus (true) && ! te.isReadOnly())
    {
        g.setColour (Theme::accent.withAlpha (0.7f));
        g.drawRoundedRectangle (0.5f, 0.5f, (float) w - 1.0f, (float) h - 1.0f, 3.0f, 1.2f);
    }
}

void VoxLookAndFeel::drawScrollbar (Graphics& g, ScrollBar&, int x, int y, int w, int h, bool vertical, int thumbStart, int thumbSize, bool over, bool down)
{
    Style::well (g, Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (1.0f), 3.0f);
    Rectangle<float> thumb = vertical ? Rectangle<float> ((float) x, (float) thumbStart, (float) w, (float) thumbSize)
                                      : Rectangle<float> ((float) thumbStart, (float) y, (float) thumbSize, (float) h);
    thumb = thumb.reduced (2.0f);
    g.setGradientFill (ColourGradient (Theme::panel2.brighter (over || down ? 0.35f : 0.18f), thumb.getX(), thumb.getY(),
                                       Theme::panel2.darker (0.3f), vertical ? thumb.getRight() : thumb.getX(), vertical ? thumb.getY() : thumb.getBottom(), false));
    g.fillRoundedRectangle (thumb, 2.5f);
    g.setColour (Colours::black.withAlpha (0.8f));
    g.drawRoundedRectangle (thumb, 2.5f, 1.0f);
}

void VoxLookAndFeel::preparePopupMenuWindow (Component& menuWindow)
{
    // called once per menu / dropdown window, before it's on screen: start it transparent, the frame timer fades it in
    if (Animator::get().enabled) Animator::get().fadeIn (menuWindow, 130);
}

void VoxLookAndFeel::drawPopupMenuBackground (Graphics& g, int w, int h)
{
    // NEVER change a window's alpha from inside its own paint: with JUCE 8's Direct2D renderer that rebuilds the
    // window's render context mid-paint and the next draw call hits a dead object (pure virtual call -> abort ->
    // 0xc0000409, the "MENU crashes everything" bug). Menus fade from preparePopupMenuWindow, before they're shown.
    g.fillAll (Theme::panel.darker (0.15f));
    g.setTiledImageFill (Style::noiseTile(), 0, 0, 1.0f);
    g.fillAll();
    g.setColour (Colours::black);
    g.drawRect (0, 0, w, h, 1);
    g.setColour (Colours::white.withAlpha (0.08f));
    g.drawHorizontalLine (1, 1.0f, (float) w - 1.0f);
}

//==============================================================================
// LED ladder meter: fast attack, smooth release, falling peak-hold segment and a clip LED that latches ~2 s.
//==============================================================================
// Window frame
FrameButton::FrameButton (int t)
    : Button (t == 4 ? "close" : t == 1 ? "minimise" : t == 2 ? "maximise" : "tray"), type (t)
{
    setWantsKeyboardFocus (false);
    setTooltip (t == 4 ? "Close VoxDeck" : t == 1 ? "Minimise" : t == 2 ? "Maximise / restore (or double-click the title bar)"
                       : "Hide to the system tray (audio keeps running)");
}

std::optional<Component::WindowControlKind> Style::frameKeyAt (const DocumentWindow& w, Point<float> p)
{
    using K = Component::WindowControlKind;
    const std::pair<Button*, K> keys[] = { { w.getCloseButton(), K::close }, { w.getMaximiseButton(), K::maximise }, { w.getMinimiseButton(), K::minimise } };
    for (auto& [b, k] : keys)
        if (b != nullptr && b->isVisible() && b->getBounds().toFloat().contains (p)) return k;
    return std::nullopt;
}

void FrameButton::paintButton (Graphics& g, bool over, bool down)
{
    // the whole column is clickable, so the hover / press tint covers all of it
    if (over || down)
    {
        g.setColour ((type == 4 ? Colour (0xffc0303a) : Colours::white).withAlpha (down ? 0.16f : 0.08f));
        g.fillRect (getLocalBounds());
    }
    const int fx = (int) getProperties().getWithDefault ("faceX", 0);
    auto r = (faceH > 0 ? Rectangle<int> (fx, faceTop, getWidth() - faceRightPad - fx, faceH) : getLocalBounds()).toFloat().reduced (0.5f);
    const float rad = 2.0f;
    // dark outer edge, bevelled key face, pressed = inset
    g.setColour (Colours::black.withAlpha (0.85f));
    g.fillRoundedRectangle (r, rad);
    auto face = r.reduced (1.0f);
    auto top = Theme::tone (Colour (0xff4b5058)), bot = Theme::tone (Colour (0xff25282d));
    if (over && type == 4) { top = Colour (0xffa8333a); bot = Colour (0xff5e1a1f); }
    else if (over) { top = top.brighter (0.12f); bot = bot.brighter (0.08f); }
    if (down) std::swap (top, bot);
    g.setGradientFill (ColourGradient (top, 0.0f, face.getY(), bot, 0.0f, face.getBottom(), false));
    g.fillRoundedRectangle (face, rad - 0.5f);
    if (! down)
    {
        g.setColour (Colours::white.withAlpha (0.16f));
        g.drawHorizontalLine ((int) face.getY(), face.getX() + 2.0f, face.getRight() - 2.0f);
    }
    // glyph
    auto gl = face.withSizeKeepingCentre (10.0f, 10.0f).translated (0.0f, down ? 1.0f : 0.0f);
    const auto ink = Theme::text.withAlpha (isEnabled() ? 0.9f : 0.4f);
    g.setColour (ink);
    const float t = 1.6f;
    if (type == 1) g.fillRect (gl.getX(), gl.getBottom() - t - 1.0f, gl.getWidth(), t);
    else if (type == 2)
    {
        if (getToggleState())   // restore: two windows
        {
            g.drawRect (gl.withTrimmedLeft (3.0f).withTrimmedBottom (3.0f), 1.2f);
            auto front = gl.withTrimmedRight (3.0f).withTrimmedTop (3.0f);
            g.setColour (bot);
            g.fillRect (front);
            g.setColour (ink);
            g.drawRect (front, 1.2f);
            g.fillRect (front.withHeight (2.0f));
        }
        else
        {
            g.drawRect (gl, 1.2f);
            g.fillRect (gl.withHeight (2.4f));
        }
    }
    else if (type == 4)
    {
        g.drawLine (gl.getX(), gl.getY(), gl.getRight(), gl.getBottom(), t);
        g.drawLine (gl.getRight(), gl.getY(), gl.getX(), gl.getBottom(), t);
    }
    else   // tray: arrow down onto a tray line
    {
        Path a;
        a.addArrow ({ gl.getCentreX(), gl.getY(), gl.getCentreX(), gl.getBottom() - 2.5f }, t, 6.0f, 4.0f);
        g.fillPath (a);
        g.fillRect (gl.getX(), gl.getBottom() - 1.0f, gl.getWidth(), 1.4f);
    }
}

void VoxLookAndFeel::drawDocumentWindowTitleBar (DocumentWindow& win, Graphics& g, int w, int h, int, int titleSpaceW,
                                                 const Image*, bool)
{
    auto r = Rectangle<float> (0.0f, 0.0f, (float) w, (float) h);
    Style::brushed (g, r, Colour (0xff30343a));
    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.06f), 0.0f, 0.0f, Colours::black.withAlpha (0.28f), 0.0f, (float) h, false));
    g.fillRect (r);
    g.setColour (Colours::white.withAlpha (0.12f));
    g.drawHorizontalLine (0, 0.0f, (float) w);
    g.setColour (Colours::black.withAlpha (0.85f));
    g.drawHorizontalLine (h - 1, 0.0f, (float) w);
    const bool active = win.isActiveWindow();
    const float es = jmin (22.0f, (float) h - 6.0f);
    auto em = Rectangle<float> (8.0f, ((float) h - es) * 0.5f, es, es);
    Style::logoEmblem (g, em, 0.0f);
    const float x = em.getRight() + 8.0f;
    const auto name = win.getName();
    if (name == "VoxDeck")
    {
        const float wh = (float) h * 0.6f;
        Style::logoWordmark (g, { x, ((float) h - wh) * 0.5f, Style::wordmarkWidth (wh) + 4.0f, wh }, active ? 1.0f : 0.65f);
    }
    else
    {
        g.setColour (Theme::text.withAlpha (active ? 0.92f : 0.55f));
        g.setFont (Style::font (12.5f, true));
        g.drawText (name, Rectangle<float> (x, 0.0f, jmax (10.0f, (float) titleSpaceW - x), (float) h), Justification::centredLeft, true);
    }
}

Button* VoxLookAndFeel::createDocumentWindowButton (int buttonType)
{
    return new FrameButton (buttonType);
}

void VoxLookAndFeel::positionDocumentWindowButtons (DocumentWindow&, int titleBarX, int titleBarY, int titleBarW, int titleBarH,
                                                    Button* minimiseButton, Button* maximiseButton, Button* closeButton, bool)
{
    // Each key's clickable column runs from the window's top edge to the bottom of the title bar; the close key also
    // runs to the right edge, so the very corner pixel hits it when maximised. The bevelled key is drawn inside.
    const int bh = jmax (14, titleBarH - 9), bw = bh + 10, gap = 3;
    const int colTop = 0, colBottom = titleBarY + titleBarH - 1;
    const int faceY = titleBarY + (titleBarH - bh) / 2;
    int x = titleBarX + titleBarW - bw - 6;
    bool first = true;
    for (auto* b : { closeButton, maximiseButton, minimiseButton })
        if (b != nullptr)
        {
            const int right = first ? titleBarX + titleBarW + titleBarX : x + bw + gap / 2;   // close: to the window edge
            const int left = x - (gap - gap / 2);
            b->setBounds (left, colTop, right - left, colBottom - colTop);
            if (auto* fb = dynamic_cast<FrameButton*> (b))
            {
                fb->faceTop = faceY - colTop;
                fb->faceH = bh;
                fb->faceRightPad = (right - left) - bw - (x - left);
                fb->setPaintingIsUnclipped (false);
            }
            // the face starts (x - left) px in: shift it by drawing from that offset
            if (auto* fb = dynamic_cast<FrameButton*> (b)) fb->getProperties().set ("faceX", x - left);
            x -= bw + gap;
            first = false;
        }
}

void VoxLookAndFeel::drawResizableWindowBorder (Graphics& g, int w, int h, const BorderSize<int>& border, ResizableWindow&)
{
    auto r = Rectangle<int> (0, 0, w, h);
    g.setColour (Theme::tone (Colour (0xff202328)));
    g.fillRect (r.removeFromTop (border.getTop()));
    g.fillRect (r.removeFromBottom (border.getBottom()));
    g.fillRect (r.removeFromLeft (border.getLeft()));
    g.fillRect (r.removeFromRight (border.getRight()));
    g.setColour (Colours::black);
    g.drawRect (0, 0, w, h, 1);
    g.setColour (Colours::white.withAlpha (0.08f));
    g.drawRect (1, 1, w - 2, h - 2, 1);
}

//==============================================================================
// Rich tooltips in the 2009 look: smoked glass, a small-caps title, LED table rows, a dim footer.
// Markup, one item per line:  "# TITLE"   "@<g|a|r|d>|left|right"   "~dim line"   anything else = body text (wraps).
namespace RichTip
{
    struct Line { int kind = 0; char led = 'd'; String a, b; };   // 0 body, 1 title, 2 row, 3 dim

    static std::vector<Line> parse (const String& text)
    {
        std::vector<Line> out;
        for (auto& s : StringArray::fromLines (text))
        {
            Line l;
            if (s.startsWith ("# ")) { l.kind = 1; l.a = s.substring (2); }
            else if (s.startsWith ("@") && s.length() > 2)
            {
                l.kind = 2; l.led = (char) s[1];
                auto rest = s.substring (3);
                l.a = rest.upToFirstOccurrenceOf ("|", false, false);
                l.b = rest.fromFirstOccurrenceOf ("|", false, false);
            }
            else if (s.startsWith ("~")) { l.kind = 3; l.a = s.substring (1); }
            else l.a = s;
            out.push_back (l);
        }
        return out;
    }

    static constexpr int pad = 10, maxW = 320, rowH = 18;
    static Font bodyFont() { return Style::font (12.0f); }
    static Font titleFont() { auto f = Style::display (11.0f); f.setExtraKerningFactor (0.12f); return f; }

    static float textHeight (const String& s, const Font& f, float w)
    {
        AttributedString as;
        as.append (s, f, Colours::white);
        as.setWordWrap (AttributedString::byWord);
        TextLayout tl; tl.createLayout (as, w);
        return tl.getHeight();
    }

    static Point<int> measure (const String& text)
    {
        auto lines = parse (text);
        float w = 0.0f;
        for (auto& l : lines)
        {
            if (l.kind == 1) w = jmax (w, GlyphArrangement::getStringWidth (titleFont(), l.a.toUpperCase()));
            else if (l.kind == 2) w = jmax (w, 16.0f + GlyphArrangement::getStringWidth (Style::font (12.0f, true), l.a) + 24.0f + GlyphArrangement::getStringWidth (Style::font (12.0f, true), l.b));
            else w = jmax (w, jmin ((float) maxW - 2 * pad, GlyphArrangement::getStringWidth (bodyFont(), l.a)));
        }
        const float inner = jlimit (120.0f, (float) maxW - 2 * pad, std::ceil (w) + 2.0f);
        float h = 0.0f;
        for (auto& l : lines)
            h += l.kind == 1 ? 20.0f : l.kind == 2 ? (float) rowH : textHeight (l.a, bodyFont(), inner) + 3.0f;
        return { (int) inner + 2 * pad, (int) std::ceil (h) + 2 * pad - 2 };
    }

    static void paintPanel (Graphics& g, Rectangle<float> r)
    {
        // smoked glass with a 1 px bevel
        g.setGradientFill (ColourGradient (Theme::tone (Colour (0xf2202328)), 0.0f, r.getY(), Theme::tone (Colour (0xf20c0d10)), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Colours::white.withAlpha (0.10f));
        g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + 3.0f, r.getRight() - 3.0f);
        g.setColour (Colours::black);
        g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
        g.setColour (Theme::accent.withAlpha (0.18f));
        g.drawRoundedRectangle (r.reduced (1.5f), 2.5f, 1.0f);
    }

    static void paintContent (Graphics& g, const String& text, Rectangle<float> area)
    {
        auto r = area.reduced ((float) pad, (float) pad - 1.0f);
        for (auto& l : parse (text))
        {
            if (l.kind == 1)
            {
                auto t = r.removeFromTop (20.0f);
                g.setFont (titleFont());
                g.setColour (Theme::accent);
                g.drawText (l.a.toUpperCase(), t.withTrimmedBottom (4.0f), Justification::centredLeft, true);
                g.setColour (Colours::white.withAlpha (0.08f));
                g.drawHorizontalLine ((int) t.getBottom() - 3, t.getX(), t.getRight());
            }
            else if (l.kind == 2)
            {
                auto row = r.removeFromTop ((float) rowH);
                const auto col = l.led == 'g' ? Theme::good : l.led == 'a' ? Theme::accent2 : l.led == 'r' ? Theme::danger : Theme::dim;
                Style::led (g, row.removeFromLeft (12.0f).withSizeKeepingCentre (8.0f, 8.0f), col, l.led == 'd' ? 0.25f : 1.0f);
                row.removeFromLeft (6.0f);
                g.setFont (Style::font (12.0f, true));
                g.setColour (l.led == 'd' ? Theme::dim : Theme::text);
                g.drawText (l.b, row, Justification::centredRight, false);
                g.drawText (l.a, row.withTrimmedRight (GlyphArrangement::getStringWidth (g.getCurrentFont(), l.b) + 8.0f), Justification::centredLeft, true);
            }
            else
            {
                AttributedString as;
                as.append (l.a, bodyFont(), l.kind == 3 ? Theme::dim : Theme::text.withAlpha (0.92f));
                as.setWordWrap (AttributedString::byWord);
                TextLayout tl; tl.createLayout (as, r.getWidth());
                tl.draw (g, r.removeFromTop (tl.getHeight() + 3.0f));
            }
        }
    }
}

void VoxLookAndFeel::drawTooltip (Graphics& g, const String& text, int w, int h)
{
    // (no fade: changing a desktop window's alpha inside its own paint crashes the Direct2D renderer)
    auto r = Rectangle<float> (0.0f, 0.0f, (float) w, (float) h);
    RichTip::paintPanel (g, r);
    RichTip::paintContent (g, text, r);
}

Rectangle<int> VoxLookAndFeel::getTooltipBounds (const String& text, Point<int> screenPos, Rectangle<int> parentArea)
{
    const auto sz = RichTip::measure (text);
    // below-right of the pointer, flipped / clamped so it never leaves the screen
    int x = screenPos.x + 14, y = screenPos.y + 20;
    if (x + sz.x > parentArea.getRight()) x = screenPos.x - sz.x - 6;
    if (y + sz.y > parentArea.getBottom()) y = screenPos.y - sz.y - 8;
    return Rectangle<int> (x, y, sz.x, sz.y).constrainedWithin (parentArea);
}

void VoxLookAndFeel::drawCallOutBoxBackground (CallOutBox&, Graphics& g, const Path& path, Image&)
{
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillPath (path, AffineTransform::translation (0.0f, 2.0f));
    g.setGradientFill (ColourGradient (Theme::tone (Colour (0xf6202328)), 0.0f, path.getBounds().getY(), Theme::tone (Colour (0xf60c0d10)), 0.0f, path.getBounds().getBottom(), false));
    g.fillPath (path);
    g.setColour (Colours::black);
    g.strokePath (path, PathStrokeType (1.0f));
    g.setColour (Theme::accent.withAlpha (0.25f));
    g.strokePath (path, PathStrokeType (1.0f), AffineTransform::scale (0.995f, 0.995f, path.getBounds().getCentreX(), path.getBounds().getCentreY()));
}

namespace
{
    // the DROPOUTS table, pinned (click the DROPOUTS line): live counts + RESET
    class DropoutsPanel : public Component, private Timer
    {
    public:
        explicit DropoutsPanel (Engine& e) : engine (e)
        {
            reset.onClick = [this] { engine.resetGlitches(); update(); };
            reset.setTooltip ("Start counting from zero again");
            addAndMakeVisible (reset);
            update();
            startTimerHz (2);
        }
        void paint (Graphics& g) override { RichTip::paintContent (g, text, getLocalBounds().toFloat().withTrimmedBottom (34.0f)); }
        void resized() override { reset.setBounds (getLocalBounds().reduced (RichTip::pad).removeFromBottom (24).removeFromRight (80)); }
    private:
        void update()
        {
            text = engine.glitchTooltip();
            const auto sz = RichTip::measure (text);
            setSize (jmax (260, sz.x), sz.y + 34);
            repaint();
        }
        void timerCallback() override { if (! *engineAlive) { stopTimer(); return; } update(); }
        Engine& engine;
        std::shared_ptr<bool> engineAlive = engine.alive;
        TextButton reset { "RESET" };
        String text;
    };
}

void MeterComp::setLevels (float l, float r)
{
    dl = jmax (l, dl * 0.86f);
    dr = jmax (r, dr * 0.86f);
    if (jmax (l, r) >= jmax (holdL, holdR)) { holdL = l; holdR = r; holdTicks = 40; }
    else if (--holdTicks <= 0) { holdL *= 0.93f; holdR *= 0.93f; }
    if (jmax (l, r) >= 0.999f) clipTicks = 60;
    else if (clipTicks > 0) --clipTicks;

    auto seg = [] (float lin) { return roundToInt (jlimit (0.0f, 1.0f, (Decibels::gainToDecibels (lin, -60.0f) + 60.0f) / 66.0f) * 200.0f); };
    const int key = seg (dl) * 1000003 + seg (dr) * 1009 + seg (holdL) * 31 + seg (holdR) + (clipTicks > 0 ? 7 : 0);
    if (key != lastKey) { lastKey = key; repaint(); }
}

void MeterComp::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    Style::well (g, r, 2.5f);
    auto zone = [] (float frac)   // frac 0..1 of the -60..+6 dB scale
    {
        const float db = frac * 66.0f - 60.0f;
        if (db > -1.0f)  return Theme::danger;
        if (db > -9.0f)  return Theme::accent2;
        if (db > -20.0f) return Theme::warn;
        return Theme::good;
    };
    auto toFrac = [] (float lin) { return jlimit (0.0f, 1.0f, (Decibels::gainToDecibels (lin, -60.0f) + 60.0f) / 66.0f); };
    const bool clip = clipTicks > 0;

    if (horizontal)
    {
        auto in = r.reduced (3.0f, 1.5f);
        auto clipLed = in.removeFromRight (in.getHeight());
        in.removeFromRight (2.0f);
        const float segW = 3.0f, gapW = 1.0f;
        const int n = jmax (4, (int) ((in.getWidth() + gapW) / (segW + gapW)));
        const float rowH = (in.getHeight() - 1.0f) / 2.0f;
        for (int c = 0; c < 2; ++c)
        {
            const int lit = (int) std::round (toFrac (c == 0 ? dl : dr) * (float) n);
            const int hold = (int) std::round (toFrac (c == 0 ? holdL : holdR) * (float) n);
            const float y = in.getY() + (float) c * (rowH + 1.0f);
            for (int i = 0; i < n; ++i)
            {
                const auto col = zone (((float) i + 0.5f) / (float) n);
                g.setColour (i < lit ? col : (i == hold - 1 && hold > 1 ? col.brighter (0.3f) : col.withAlpha (0.07f)));
                g.fillRect (in.getX() + (float) i * (segW + gapW), y, segW, rowH);
            }
        }
        g.setColour (clip ? Theme::danger : Theme::danger.withAlpha (0.12f));
        g.fillRect (clipLed.reduced (0.5f));
        return;
    }
    auto inner = r.reduced (2.0f, 2.0f);
    auto clipLed = inner.removeFromTop (4.0f);
    inner.removeFromTop (2.0f);
    const float segH = 2.5f, gap = 1.0f;
    const int nSeg = jmax (4, (int) ((inner.getHeight() + gap) / (segH + gap)));
    const float bw = (inner.getWidth() - 2.0f) / 2.0f;
    for (int c = 0; c < 2; ++c)
    {
        const float x = inner.getX() + (float) c * (bw + 2.0f);
        const int lit = (int) std::round (toFrac (c == 0 ? dl : dr) * (float) nSeg);
        const int hold = (int) std::round (toFrac (c == 0 ? holdL : holdR) * (float) nSeg);
        for (int i = 0; i < nSeg; ++i)
        {
            const float yb = inner.getBottom() - (float) i * (segH + gap) - segH;
            const auto col = zone (((float) i + 0.5f) / (float) nSeg);
            Rectangle<float> s (x, yb, bw, segH);
            if (i < lit) { g.setColour (col.withAlpha (0.25f)); g.fillRect (s.expanded (0.8f, 0.4f)); g.setColour (col); }
            else if (i == hold - 1 && hold > 1) g.setColour (col.brighter (0.3f));
            else g.setColour (col.withAlpha (0.07f));
            g.fillRect (s);
        }
    }
    g.setColour (clip ? Theme::danger : Theme::danger.withAlpha (0.14f));
    g.fillRect (clipLed);
    if (clip) { g.setColour (Theme::danger.withAlpha (0.3f)); g.fillRect (clipLed.expanded (1.0f)); }
}

//==============================================================================
static void styleFader (Slider& f, bool horizontal = false)
{
    f.setSliderStyle (horizontal ? Slider::LinearHorizontal : Slider::LinearVertical);
    f.setRange (-60.0, 12.0, 0.1);
    f.setSkewFactorFromMidPoint (-12.0);
    f.setDoubleClickReturnValue (true, 0.0);
    f.getProperties().set ("fader", true);
    if (horizontal) f.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
    else f.setTextBoxStyle (Slider::TextBoxBelow, false, 56, 16);
    f.setTextValueSuffix (" dB");
    f.setNumDecimalPlacesToDisplay (1);
    f.setTooltip ("Double-click: back to 0 dB");
}

static String dbText (double v) { return v <= -59.9 ? String ("-inf") : (v > 0.05 ? "+" : "") + String (v, 1) + " dB"; }

// The recording-side name of a virtual cable, i.e. what Discord / a game should pick as its mic.
static String micSideOf (const String& playbackName)
{
    if (playbackName.containsIgnoreCase ("CABLE Input")) return "CABLE Output";
    if (playbackName.containsIgnoreCase ("Steam Streaming Microphone")) return "Steam Streaming Microphone";
    if (playbackName.containsIgnoreCase ("VoiceMeeter Input")) return "VoiceMeeter Output";
    return {};
}

//==============================================================================
void SourceButton::paintButton (Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat();
    if (boxed)
    {
        Style::well (g, r.reduced (0.5f), 8.0f);
        if (over || down) { g.setColour (Theme::accent.withAlpha (0.55f)); g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f); }
    }
    else if (over || down)
    {
        g.setColour (Colours::white.withAlpha (down ? 0.08f : 0.05f));
        g.fillRoundedRectangle (r.reduced (1.0f, 0.0f), 5.0f);
    }
    bool clickable = true, childClicks = true;
    getInterceptsMouseClicks (clickable, childClicks);
    auto tr = r.reduced (boxed ? 10.0f : 4.0f, 0.0f);
    if (clickable)
    {
        auto chev = tr.removeFromRight (10.0f);
        const float cx = chev.getCentreX(), cy = chev.getCentreY();
        Path p;
        p.startNewSubPath (cx - 3.5f, cy - 1.5f);
        p.lineTo (cx, cy + 2.0f);
        p.lineTo (cx + 3.5f, cy - 1.5f);
        g.setColour ((over ? Theme::accent : Theme::dim).withAlpha (0.9f));
        g.strokePath (p, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
        tr.removeFromRight (2.0f);
    }
    g.setFont (Style::font (fontSize, boxed));
    g.setColour (over && clickable ? colour.brighter (0.5f) : colour);
    g.drawFittedText (text, tr.toNearestInt(), boxed ? Justification::centredLeft : Justification::centred, 1, 0.6f);
}

//==============================================================================
StripComp::StripComp (Engine& e, int i, std::function<void (int)> onSelectFx, DevicesChanged changed)
    : engine (e), idx (i), devicesChanged (std::move (changed))
{
    auto& st = engine.strips[idx];
    title.setText (st.label, dontSendNotification);
    title.setFont (Style::display (14.0f));
    title.setJustificationType (Justification::centred);
    title.setMinimumHorizontalScale (0.7f);
    addAndMakeVisible (title);

    source.fontSize = 11.0f;
    source.onClick = [this] { showSourceMenu(); };
    if (idx == StripSounds) source.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (source);
    addAndMakeVisible (meter);

    styleFader (fader);
    fader.onValueChange = [this] { engine.strips[idx].gainDb = (float) fader.getValue(); engine.markDirty(); };
    addAndMakeVisible (fader);
    if (idx == StripMic)
    {
        // how loud YOU hear your own voice: only the copy going to your headphones, Discord / the game hear no change
        hear.setSliderStyle (Slider::LinearBar);
        hear.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        hear.setRange (-24.0, 24.0, 0.5);
        hear.setDoubleClickReturnValue (true, 0.0);
        hear.setMouseDragSensitivity (240);
        hear.setVelocityBasedMode (false);
        hear.setTooltip ("YOU IN HEADPHONES: how loud you hear your own voice. Only your headphones (A1) change - Discord and the game hear exactly the same. Drag, or double-click for 0 dB.");
        hear.setValue (engine.micHearDb.load(), dontSendNotification);
        hear.onValueChange = [this] { engine.micHearDb = (float) hear.getValue(); engine.markDirty(); };
        addAndMakeVisible (hear);
    }

    mute.setClickingTogglesState (true);
    mute.setColour (TextButton::buttonOnColourId, Theme::danger);
    mute.onClick = [this] { engine.strips[idx].mute = mute.getToggleState(); engine.markDirty(); };
    addAndMakeVisible (mute);

    for (int b = 0; b < NumBuses; ++b)
    {
        route[b].setButtonText (engine.buses[b].label);
        route[b].setClickingTogglesState (true);
        route[b].setColour (TextButton::buttonOnColourId, b < BusB1 ? Theme::accent : Theme::accent2);
        route[b].onClick = [this, b] { engine.strips[idx].route[b] = route[b].getToggleState(); engine.markDirty(); };
        addAndMakeVisible (route[b]);
    }
    if (idx == StripMic || idx == StripSounds)
    {
        fx.setTooltip ("Open this strip's effect chain");
        fx.onClick = [onSelectFx, this] { onSelectFx (idx); };
        addAndMakeVisible (fx);
    }
    if (idx == StripMic)
    {
        voice.setTooltip ("Voice presets: Studio, Radio, Phone, Robot, Demon... (built in, added to the end of the MIC chain)");
        voice.setColour (TextButton::buttonOnColourId, Theme::accent2);
        voice.onClick = [this] { showVoiceMenu(); };
        addAndMakeVisible (voice);
        // MONO / ST / L+R: which inputs the mic uses, one click away (a single mic in stereo = Discord hears one ear)
        chan.setColour (TextButton::buttonOnColourId, Theme::danger);   // lit only while one side is silent in stereo
        chan.onClick = [this] { showChannelMenu(); };
        addAndMakeVisible (chan);
        quickLight = std::make_unique<QuickFxLight> (engine);   // QUICK FX on: a small amber QFX light next to the name
        addChildComponent (*quickLight);
        quickLight->tick();
    }
    if (isAppStrip (idx))
    {
        // double-click the name to rename it (DESKTOP, DISCORD, SPOTIFY...)
        title.setEditable (false, true, false);
        title.setTooltip ("Double-click to rename");
        title.onTextChange = [this]
        {
            auto t = title.getText().trim().toUpperCase().substring (0, 12);
            if (t.isEmpty()) t = "APP " + String (idx - StripApp1 + 1);
            engine.devices.apps[idx - StripApp1].label = t;
            engine.strips[idx].label = t;
            title.setText (t, dontSendNotification);
            engine.markDirty();
        };
    }
    {   // right-click > Learn MIDI
        const String key = Actions::stripKey (idx);
        ControlUi::tag (fader, "strip." + key + ".gain");
        ControlUi::tag (mute, idx == StripMic ? String ("mic.mute") : "strip." + key + ".mute");
        for (int b = 0; b < NumBuses; ++b) ControlUi::tag (route[b], "strip." + key + ".route." + Actions::busKey (b));
    }
    refresh();
}

void StripComp::showSourceMenu()
{
    if (isAppStrip (idx))   // Device loopback / Apps... / Everything else (AppPicker.cpp)
    {
        AppPicker::showSourceMenu (engine, idx - StripApp1, source,
                                   [this] { refresh(); if (devicesChanged) devicesChanged(); }, [this] { title.showEditor(); });
        return;
    }
    auto& d = engine.devices;
    PopupMenu m;
    StringArray names;
    if (idx == StripMic || idx == StripAux)
    {
        names = engine.inputNames();
        m.addSectionHeader (idx == StripMic ? "Microphone (drives the mixer clock)" : "Aux input device");
        if (idx == StripAux) m.addItem (1, "Off", true, d.auxIn.isEmpty());
        for (int i = 0; i < names.size(); ++i)
            m.addItem (100 + i, names[i], true, names[i] == (idx == StripMic ? d.micIn : d.auxIn));
        if (idx == StripMic)
        {
            // any input of the interface, by the driver's own names (Apollo: Mic/Line 1-8, virtual, S/PDIF, ADAT...)
            const auto chNames = engine.inputChannelNames();
            auto label = [&chNames] (int i) { return i >= 0 && i < chNames.size() ? chNames[i] : "Input " + String (i + 1); };
            PopupMenu ch, first, second;
            for (int i = 0; i < chNames.size(); ++i) first.addItem (2000 + i, chNames[i], true, d.micInA == i);
            for (int i = 0; i < chNames.size(); ++i) second.addItem (3000 + i, chNames[i], true, d.micInB == i);
            ch.addItem (10, "Mono: " + label (d.micInA), true, d.micChannels == 0);
            ch.addItem (11, "Mono: " + label (d.micInB), true, d.micChannels == 1);
            ch.addItem (12, "Stereo: " + label (d.micInA) + " + " + label (d.micInB), true, d.micChannels == 2);
            ch.addItem (13, "Summed mono: " + label (d.micInA) + " + " + label (d.micInB), true, d.micChannels == 3);
            ch.addSeparator();
            ch.addSubMenu ("First channel", first);
            ch.addSubMenu ("Second channel (stereo / summed)", second);
            m.addSeparator();
            m.addSubMenu ("Mic channel  (" + (d.micChannels == 1 ? label (d.micInB) : label (d.micInA)) + (d.micChannels >= 2 ? " + " + label (d.micInB) : String()) + ")", ch);
            // what you hear of yourself on A1: the full chain, or skip the slots that add lookahead (B1/B2 always get everything)
            const auto L = engine.latency();
            const double fullA1 = engine.monitorMode.load() == 0 ? L.micToA1 : L.micToA1 + L.fxChain;
            const double fastA1 = fullA1 - L.fxChain;
            PopupMenu mon;
            mon.addItem (30, "Full FX chain   (" + String (fullA1, 1) + " ms)", true, engine.monitorMode.load() == 0);
            mon.addItem (31, "Zero-latency FX - skips lookahead slots   (" + String (fastA1, 1) + " ms)", true, engine.monitorMode.load() == 1);
            mon.addItem (32, "Dry - no FX   (" + String (fastA1, 1) + " ms)", true, engine.monitorMode.load() == 2);
            m.addSubMenu ("What you hear on A1 (Discord always gets the full chain)", mon);
            addSafetyMenu (m, engine);   // AUTO-LEVEL, talking-while-muted warning, level coach
        }
    }
    else if (isAppStrip (idx))
    {
        auto& a = d.apps[idx - StripApp1];
        names = engine.outputNames();
        m.addSectionHeader ("Capture everything played on...");
        m.addItem (1, "Off", true, ! a.on);
        m.addItem (2, "Windows default output", true, a.on && a.device.isEmpty());
        for (int i = 0; i < names.size(); ++i)
            m.addItem (100 + i, names[i], true, a.on && names[i] == a.device);
        m.addSeparator();
        m.addItem (3, "Rename...");
    }
    else return;

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&source), [this, names] (int r)
    {
        if (r == 0) return;
        auto& d = engine.devices;
        if (idx == StripMic && handleSafetyMenu (r, engine, [this] (const String& t, int k) { if (auto* mc = findParentComponentOfClass<MainComponent>()) mc->toast (t, k); })) return;
        if (idx == StripMic)
        {
            if (r >= 30 && r <= 32) { engine.monitorMode = r - 30; engine.monitorChosen = r != 30; engine.markDirty(); return; }
            if (r >= 10 && r < 14) d.micChannels = r - 10;
            // picking a second channel while mono: use it, still mono (stereo only when you pick Stereo - a single mic
            // in stereo comes out on one side only)
            else if (r >= 3000) { d.micInB = r - 3000; d.micInBName = {}; if (d.micChannels == 0) d.micChannels = 1; }
            else if (r >= 2000) { d.micInA = r - 2000; d.micInAName = {}; }
            else if (r >= 100 && r < 2000) d.micIn = names[r - 100];
        }
        else if (idx == StripAux)
        {
            d.auxIn = r == 1 ? String() : names[r - 100];
        }
        else
        {
            auto& a = d.apps[idx - StripApp1];
            if (r == 3) { title.showEditor(); return; }
            if (r == 1) a.on = false;
            else if (r == 2) { a.on = true; a.device = {}; }
            else { a.on = true; a.device = names[r - 100]; }
        }
        engine.applyDevices();
        if (devicesChanged) devicesChanged();
    });
}

// MIC strip: the MONO / ST / L+R key next to MUTE. The same four modes as the device line's "Mic channel" submenu,
// applied the same way (applyDevices: the second input opens / closes).
void StripComp::showChannelMenu()
{
    auto& d = engine.devices;
    const auto chNames = engine.inputChannelNames();
    auto label = [&chNames] (int i) { return i >= 0 && i < chNames.size() && chNames[i].isNotEmpty() ? chNames[i] : "Input " + String (i + 1); };
    const int side = engine.micOneSided();
    PopupMenu m;
    m.addSectionHeader ("Mic channel - most mics are mono");
    if (side >= 0)
    {
        PopupMenu::Item fix ("Fix: only " + String (side == 0 ? "the left" : "the right") + " side has your voice - use Mono (" + label (side == 0 ? d.micInA : d.micInB) + ")");
        fix.itemID = 20 + side;
        fix.colour = Theme::danger.brighter (0.3f);
        m.addItem (fix);
        m.addSeparator();
    }
    m.addItem (10, "Mono (" + label (d.micInA) + ")", true, d.micChannels == 0);
    m.addItem (11, "Mono (" + label (d.micInB) + ")", true, d.micChannels == 1);
    m.addItem (13, "Mono: sum of both inputs (" + label (d.micInA) + " + " + label (d.micInB) + ")", true, d.micChannels == 3);
    m.addItem (12, "Stereo (" + label (d.micInA) + " left, " + label (d.micInB) + " right)", true, d.micChannels == 2);
    m.addSeparator();
    m.addItem (90, "Most mics are mono: pick Mono so Discord hears you in both ears.", false, false);
    m.addItem (91, "Stereo is only for stereo sources (a stereo mic, a mixer, two mics).", false, false);
    m.addItem (92, "Other inputs: click the mic's name above > Mic channel.", false, false);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&chan), [this] (int r)
    {
        auto& dd = engine.devices;
        if (r == 20 || r == 21) engine.setMicMono (r - 20);
        else if (r >= 10 && r < 14) { if (dd.micChannels == r - 10) return; dd.micChannels = r - 10; }
        else return;
        engine.markDirty();
        engine.applyDevices();
        if (devicesChanged) devicesChanged();
        refresh();
    });
}

void StripComp::refreshChannelKey()
{
    if (idx != StripMic) return;
    const auto& d = engine.devices;
    const int side = d.micChannels == 2 ? engine.micOneSided() : -1;
    const int shown = d.micChannels * 10 + side;
    if (shown == chanShown) return;
    chanShown = shown;
    const auto chNames = engine.inputChannelNames();
    auto label = [&chNames] (int i) { return i >= 0 && i < chNames.size() && chNames[i].isNotEmpty() ? chNames[i] : "Input " + String (i + 1); };
    String text, tip;
    switch (d.micChannels)
    {
        case 1:  text = "MONO"; tip = "Mic: mono from " + label (d.micInB) + " - you're heard in both ears."; break;
        case 2:  text = side == 0 ? "L ONLY" : side == 1 ? "R ONLY" : "ST";
                 tip = side >= 0 ? "Only the " + String (side == 0 ? "left" : "right") + " side has your voice: Discord hears you in one ear. Click and pick the Fix (Mono)."
                                 : "Mic: stereo - " + label (d.micInA) + " left, " + label (d.micInB) + " right. Most mics are mono: pick Mono so Discord hears you in both ears.";
                 break;
        case 3:  text = "L+R"; tip = "Mic: mono, the sum of " + label (d.micInA) + " and " + label (d.micInB) + " - you're heard in both ears."; break;
        default: text = "MONO"; tip = "Mic: mono from " + label (d.micInA) + " - you're heard in both ears."; break;
    }
    chan.setButtonText (text);
    chan.setToggleState (side >= 0, dontSendNotification);   // red while one side is silent
    chan.setTooltip (tip + "\nClick to change: Mono (Input 1 or 2), sum of both, or stereo.");
    chan.setTitle ("Mic channel");
    chan.setDescription (tip);
}

void StripComp::showVoiceMenu()
{
    auto slot = engine.micChain.findKind ("voicefx");
    auto* vf = slot != nullptr ? dynamic_cast<VoiceFx*> (slot->proc.get()) : nullptr;
    const int cur = (vf != nullptr && slot->enabled.load()) ? vf->currentPreset() : -1;
    const auto names = VoiceFx::presetNames();
    PopupMenu m;
    m.addSectionHeader ("Voice preset");
    m.addItem (1, "Off (dry mic chain)", true, cur < 0);
    m.addSeparator();
    for (int i = 0; i < names.size(); ++i) m.addItem (10 + i, names[i], true, cur == i);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&voice), [this, names] (int r)
    {
        if (r == 0) return;
        auto s = engine.micChain.findKind ("voicefx");
        if (r == 1) { if (s != nullptr) s->enabled = false; }
        else
        {
            const int p = r - 10;
            if (s == nullptr) engine.micChain.add (engine.micChain.makeVoiceFxSlot (p));
            else if (auto* v = dynamic_cast<VoiceFx*> (s->proc.get()))
            {
                v->applyPreset (p);
                s->name = "Voice: " + names[p];
                s->enabled = true;
                if (engine.micChain.onChange) engine.micChain.onChange();
            }
        }
        engine.markDirty();
        refresh();
    });
}

void StripComp::HearBar::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (Colours::black.withAlpha (0.85f));
    g.fillRoundedRectangle (r, 3.0f);
    auto in = r.reduced (1.5f);
    g.setColour (Theme::tone (Colour (0xff15171a)));
    g.fillRoundedRectangle (in, 2.0f);
    // fill from the centre (0 dB) to the value: teal when louder, dim when quieter
    const double v = getValue();
    const float cx = in.getCentreX(), x = in.getX() + in.getWidth() * (float) valueToProportionOfLength (v);
    auto fill = Rectangle<float>::leftTopRightBottom (jmin (cx, x), in.getY(), jmax (cx, x), in.getBottom());
    g.setColour ((v >= 0.0 ? Theme::accent : Theme::dim).withAlpha (isMouseOverOrDragging() ? 0.55f : 0.4f));
    g.fillRect (fill);
    g.setColour (Colours::white.withAlpha (0.25f));
    g.drawVerticalLine ((int) cx, in.getY() + 1.0f, in.getBottom() - 1.0f);
    g.setColour (Theme::text.withAlpha (0.92f));
    g.setFont (Style::font (jmin (11.0f, r.getHeight() * 0.72f), true));
    const String val = std::abs (v) < 0.05 ? String ("0 dB") : (v > 0.0 ? "+" : "") + String (v, 1) + " dB";
    g.drawText ("YOU  " + val, getLocalBounds(), Justification::centred, false);
}

void StripComp::refresh()
{
    auto& st = engine.strips[idx];
    fader.setValue (st.gainDb.load(), dontSendNotification);
    if (hear.isVisible()) hear.setValue (engine.micHearDb.load(), dontSendNotification);
    mute.setToggleState (st.mute.load(), dontSendNotification);
    for (int b = 0; b < NumBuses; ++b)
    {
        route[b].setToggleState (st.route[b].load(), dontSendNotification);
        route[b].setTooltip ("Send " + st.label + " to " + engine.buses[b].label);
    }
    auto& d = engine.devices;
    String s, tip;
    switch (idx)
    {
        case StripMic:    s = d.micIn.isEmpty() ? "click to pick a mic" : d.micIn; tip = "Click to change the microphone"; break;
        case StripSounds: s = String ((int) engine.soundboard.pads.size()) + " sounds + play area"; tip = "Soundboard and Play Area"; break;
        case StripAux:    s = d.auxIn.isEmpty() ? "off - click to pick" : d.auxIn; tip = "Click to pick an input (e.g. Cam Link)"; break;
        default:
            if (isAppStrip (idx))
            {
                const auto& a = d.apps[idx - StripApp1];
                s = engine.appSourceLine (idx - StripApp1, &tip);
                title.setText (a.label, dontSendNotification);
            }
            break;
    }
    source.setText (s);
    source.setTooltip (tip + (s.length() > 20 ? "\n" + s : String()));
    source.colour = (s.startsWith ("off") || s.startsWith ("click")) ? Theme::dim.withAlpha (0.7f) : Theme::dim.brighter (0.25f);
    if (idx == StripMic)
    {
        int on = 0; for (int k = 0; k < engine.micChain.size(); ++k) if (engine.micChain.get (k)->enabled.load()) ++on;
        fx.setButtonText ("FX  " + String (on) + "/" + String (engine.micChain.size()));
        auto vs = engine.micChain.findKind ("voicefx");
        auto* vf = vs != nullptr ? dynamic_cast<VoiceFx*> (vs->proc.get()) : nullptr;
        const bool von = vf != nullptr && vs->enabled.load();
        voice.setToggleState (von, dontSendNotification);
        voice.setButtonText (von ? VoiceFx::presetNames()[vf->currentPreset()].toUpperCase() : String ("VOICE"));
        if (quickLight != nullptr) quickLight->tick();
        chanShown = -99;   // the device may have new channel names: redo the key's text and tooltip
        refreshChannelKey();
    }
    if (idx == StripSounds) fx.setButtonText ("FX  " + String (engine.soundsChain.size()));
    repaint();
}

void StripComp::tick()
{
    auto& m = engine.strips[idx].meter;
    meter.setLevels (m.l.exchange (0.0f), m.r.exchange (0.0f));
    if (mute.getToggleState() != engine.strips[idx].mute.load())
        mute.setToggleState (engine.strips[idx].mute.load(), dontSendNotification);
    if (quickLight != nullptr) quickLight->tick();
    if (idx == StripMic) refreshChannelKey();   // cheap unless the mode or the one-sided verdict changed
}

static Rectangle<float> panelRect (Component& c) { return c.getLocalBounds().toFloat().reduced (3.5f, 3.0f).withTrimmedBottom (3.0f); }

void StripComp::paint (Graphics& g)
{
    auto r = panelRect (*this);
    Style::surface (g, r, 12.0f);
    if (selected)
    {
        Style::glow (g, r, 12.0f, Theme::accent, 0.9f);
        g.setColour (Theme::accent.withAlpha (0.85f));
        g.drawRoundedRectangle (r, 12.0f, 1.3f);
    }
    // thin divider between the name block and the fader
    g.setColour (Colours::black.withAlpha (0.35f));
    g.drawHorizontalLine (source.getBottom() + 3, r.getX() + 10.0f, r.getRight() - 10.0f);
    g.setColour (Colours::white.withAlpha (0.04f));
    g.drawHorizontalLine (source.getBottom() + 4, r.getX() + 10.0f, r.getRight() - 10.0f);
}

void StripComp::resized()
{
    auto r = getLocalBounds().reduced (9, 8);
    const bool compact = getHeight() < 270;
    const int bh = compact ? 22 : 24;
    title.setBounds (r.removeFromTop (18));
    if (quickLight != nullptr) quickLight->setBounds (title.getBounds().removeFromRight (38).withSizeKeepingCentre (38, 15));
    source.setBounds (r.removeFromTop (17).expanded (3, 0));
    r.removeFromTop (6);
    if (fx.isVisible())
    {
        auto fr = r.removeFromBottom (bh);
        if (voice.isVisible()) { voice.setBounds (fr.removeFromRight (fr.getWidth() / 2)); fr.removeFromRight (2); }
        fx.setBounds (fr);
        r.removeFromBottom (1);
    }
    {
        auto mr = r.removeFromBottom (bh + 2);
        if (chan.isVisible())   // MIC: MUTE | MONO (42 px in Classic's narrow strips, up to 52 px in the default skin)
        {
            chan.setBounds (mr.removeFromRight (jlimit (42, 52, mr.getWidth() * 9 / 20)));
            mr.removeFromRight (2);
        }
        mute.setBounds (mr);
        r.removeFromBottom (1);
    }
    if (hear.isVisible()) { hear.setBounds (r.removeFromBottom (compact ? 16 : 18)); r.removeFromBottom (2); }
    auto row2 = r.removeFromBottom (bh);
    auto row1 = r.removeFromBottom (bh); r.removeFromBottom (3);
    const int hw = row1.getWidth() / 2;
    route[BusA1].setBounds (row1.removeFromLeft (hw)); route[BusA2].setBounds (row1);
    route[BusB1].setBounds (row2.removeFromLeft (hw)); route[BusB2].setBounds (row2);
    meter.setBounds (r.removeFromLeft (14).withTrimmedBottom (20).withTrimmedTop (2));
    fader.setBounds (r);
}

//==============================================================================
BusComp::BusComp (Engine& e, int i, DevicesChanged changed) : engine (e), idx (i), devicesChanged (std::move (changed))
{
    const auto c = idx < BusB1 ? Theme::accent : Theme::accent2;
    title.setText (engine.buses[idx].label, dontSendNotification);
    title.setFont (Style::display (21.0f));
    title.setJustificationType (Justification::centred);
    title.setColour (Label::textColourId, c);
    hint.setFont (uiFont (11.0f));
    hint.setColour (Label::textColourId, Theme::dim);
    hint.setJustificationType (Justification::centredRight);
    hint.setMinimumHorizontalScale (0.6f);
    value.setFont (uiFont (12.0f, true));
    value.setColour (Label::textColourId, Theme::text.withAlpha (0.85f));
    value.setJustificationType (Justification::centredRight);
    device.fontSize = 12.0f;
    device.colour = Theme::text.withAlpha (0.85f);
    device.onClick = [this] { showDeviceMenu(); };
    meter.horizontal = true;
    for (Component* k : { (Component*) &title, (Component*) &hint, (Component*) &value, (Component*) &device, (Component*) &meter })
        addAndMakeVisible (k);

    styleFader (fader, true);
    fader.setColour (Slider::trackColourId, c);
    fader.onValueChange = [this]
    {
        engine.buses[idx].gainDb = (float) fader.getValue();
        value.setText (dbText (fader.getValue()), dontSendNotification);
        engine.markDirty();
    };
    addAndMakeVisible (fader);
    mute.setClickingTogglesState (true);
    mute.setColour (TextButton::buttonOnColourId, Theme::danger);
    mute.onClick = [this] { engine.buses[idx].mute = mute.getToggleState(); engine.markDirty(); };
    addAndMakeVisible (mute);
    ControlUi::tag (fader, String ("bus.") + Actions::busKey (idx) + ".gain");
    ControlUi::tag (mute, String ("bus.") + Actions::busKey (idx) + ".mute");
    refresh();
}

void BusComp::showDeviceMenu()
{
    auto names = engine.outputNames();
    auto& d = engine.devices;
    String* target[] = { &d.a1Out, &d.a2Out, &d.b1Out, &d.b2Out };
    PopupMenu m;
    m.addSectionHeader (idx == BusB1 ? "B1 plays into (Discord's mic)" : idx == BusB2 ? "B2 plays into (games / Chrome mic)" : engine.buses[idx].label + " output device");
    m.addItem (1, "(none)", true, target[idx]->isEmpty());
    for (int i = 0; i < names.size(); ++i) m.addItem (100 + i, names[i], true, names[i] == *target[idx]);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&device), [this, names] (int r)
    {
        if (r == 0) return;
        auto& dd = engine.devices;
        String* t[] = { &dd.a1Out, &dd.a2Out, &dd.b1Out, &dd.b2Out };
        *t[idx] = r == 1 ? String() : names[r - 100];
        engine.applyDevices();
        if (devicesChanged) devicesChanged();
    });
}

void BusComp::refresh()
{
    fader.setValue (engine.buses[idx].gainDb.load(), dontSendNotification);
    value.setText (dbText (engine.buses[idx].gainDb.load()), dontSendNotification);
    mute.setToggleState (engine.buses[idx].mute.load(), dontSendNotification);
    auto& d = engine.devices;
    const String names[] = { d.a1Out, d.a2Out, d.b1Out, d.b2Out };
    const auto dev = names[idx];
    device.setText (dev.isEmpty() ? String ("not assigned - click to pick") : dev);
    device.colour = dev.isEmpty() ? Theme::dim : Theme::text.withAlpha (0.85f);
    const auto mic = micSideOf (dev);
    String h;
    if (idx == BusA1) h = "what you hear";
    else if (idx == BusA2) h = "second output";
    else if (idx == BusB1) h = "Discord mic: " + (mic.isNotEmpty() ? mic : String ("pick B1 device"));
    else h = "Game/Chrome mic: " + (mic.isNotEmpty() ? mic : String ("pick B2 device"));
    hint.setText (h, dontSendNotification);
    hint.setTooltip (idx >= BusB1 ? "In that app, choose \"" + (mic.isNotEmpty() ? mic : String ("the matching recording device")) + "\" as the microphone." : String());
    device.setTooltip ("Click to change the " + engine.buses[idx].label + " device");
}

void BusComp::tick()
{
    auto& m = engine.buses[idx].meter;
    meter.setLevels (m.l.exchange (0.0f), m.r.exchange (0.0f));
}

void BusComp::paint (Graphics& g)
{
    auto r = panelRect (*this);
    Style::surface (g, r, 12.0f, Theme::panel.brighter (0.03f));
    // coloured light down the left edge: teal for A (what you hear), amber for B (what others hear)
    const auto c = idx < BusB1 ? Theme::accent : Theme::accent2;
    auto bar = r.withWidth (3.0f).reduced (0.0f, 14.0f).translated (1.0f, 0.0f);
    g.setColour (c.withAlpha (0.25f));
    g.fillRoundedRectangle (bar.expanded (2.0f, 3.0f), 3.0f);
    g.setColour (c);
    g.fillRoundedRectangle (bar, 1.5f);
}

void BusComp::resized()
{
    const bool compact = getHeight() < 82;
    auto r = getLocalBounds().reduced (12, compact ? 7 : 9);
    title.setBounds (r.removeFromLeft (44));
    r.removeFromLeft (6);
    auto top = r.removeFromTop (18);
    hint.setBounds (top.removeFromRight (jmin (top.getWidth() / 2, 260)));
    device.setBounds (top);
    r.removeFromTop (compact ? 3 : 5);
    meter.setBounds (r.removeFromTop (compact ? 7 : 8));
    r.removeFromTop (compact ? 3 : 5);
    mute.setBounds (r.removeFromRight (64));
    r.removeFromRight (4);
    value.setBounds (r.removeFromRight (56));
    fader.setBounds (r);
}

//==============================================================================
// Which apps play on which device, for the routing check while the APPS mixer isn't running (it knows otherwise).
// Shared with the scan thread, so it outlives the panel.
struct HwOutComp::RoutingScan
{
    CriticalSection lock;
    std::vector<std::pair<String, StringArray>> apps;
    bool known = false;
    std::atomic<bool> busy { false };
    uint32 atMs = 0;   // message thread
};

HwOutComp::HwOutComp (Engine& e, DevicesChanged changed) : engine (e), devicesChanged (std::move (changed))
{
    for (auto* b : { &a1, &a2 })
    {
        b->boxed = true;
        b->fontSize = 12.5f;
        b->colour = Theme::text;
        addAndMakeVisible (b);
    }
    auto pick = [this] (int bus, SourceButton& btn)
    {
        auto names = engine.outputNames();
        auto& cur = bus == BusA1 ? engine.devices.a1Out : engine.devices.a2Out;
        PopupMenu m;
        m.addSectionHeader (String (bus == BusA1 ? "A1" : "A2") + " - hardware out");
        m.addItem (1, "(none)", true, cur.isEmpty());
        for (int i = 0; i < names.size(); ++i) m.addItem (100 + i, names[i], true, names[i] == cur);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&btn), [this, bus, names] (int r)
        {
            if (r == 0) return;
            (bus == BusA1 ? engine.devices.a1Out : engine.devices.a2Out) = r == 1 ? String() : names[r - 100];
            engine.applyDevices();
            if (devicesChanged) devicesChanged();
        });
    };
    a1.onClick = [this, pick]
    {
        if (engine.asioActive.load())
        {
            // A1 on any output pair of the interface (monitor outs, HP1 / HP2 virtual outs, outputs 3-4...)
            PopupMenu m;
            const auto outs = engine.outputChannelNames();
            m.addSectionHeader ("A1 on " + engine.devices.asioDriver + " (ASIO): which outputs?");
            for (int i = 0; i + 1 < outs.size(); i += 2)
                m.addItem (500 + i, outs[i] + " + " + outs[i + 1], true, engine.devices.outPair == i);
            m.addSeparator();
            m.addItem (1, "Driver / buffer: the DRIVER and BUFFER buttons below", false, false);
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&a1), [this] (int r)
            {
                if (r < 500) return;
                engine.devices.outPair = r - 500;
                engine.devices.outPairName = {};
                engine.applyDevices();
                if (devicesChanged) devicesChanged();
            });
            return;
        }
        pick (BusA1, a1);
    };
    a2.onClick = [this, pick] { pick (BusA2, a2); };

    for (auto* b : { &driver, &buffer })
    {
        b->boxed = true;
        b->fontSize = 11.5f;
        b->colour = Theme::text.withAlpha (0.85f);
        addAndMakeVisible (b);
    }
    driver.setTooltip ("Audio driver. Low Latency Mode = small Windows buffers. ASIO = your interface's own driver (lowest latency for mic + A1).");
    buffer.setTooltip ("Buffer size: smaller = less delay, more CPU. If you hear crackles, go one step up.");
    driver.onClick = [this] { showDriverMenu(); };
    buffer.onClick = [this] { showBufferMenu(); };

    micMute.setClickingTogglesState (true);
    micMute.setColour (TextButton::buttonOnColourId, Theme::danger);
    micMute.onClick = [this] { engine.strips[StripMic].mute = micMute.getToggleState(); engine.markDirty(); };
    stopAll.setColour (TextButton::buttonColourId, Theme::danger.darker (0.55f));
    stopAll.onClick = [this] { engine.soundboard.stopAll(); engine.lab.stopAll(); };
    for (auto* l : { &status, &latency })
    {
        l->setFont (uiFont (11.5f));
        l->setColour (Label::textColourId, Theme::dim);
        l->setJustificationType (Justification::centredLeft);
        l->setMinimumHorizontalScale (0.7f);
    }
    latency.setColour (Label::textColourId, Theme::accent.withAlpha (0.9f));
    latency.setTooltip ("Estimated delay from your mic to B1 (what Discord hears) and to A1 (what you hear), and how much the FX chain adds (lookahead).");
    for (Component* c : { (Component*) &micMute, (Component*) &stopAll, (Component*) &status, (Component*) &latency, (Component*) &spectrum, (Component*) &sound, (Component*) &drops, (Component*) &apps }) addAndMakeVisible (c);
    apps.setTooltip ("APP VOLUMES: every app with a Windows audio session, with its Windows volume, mute and level (same as the Volume Mixer)");
    apps.onClick = [this] { AppCap::openMixerPanel (engine.appMixer, [this] { engine.markDirty(); }, apps); };
    drops.setFont (uiFont (11.0f, true));
    drops.addMouseListener (this, false);
    drops.setMouseCursor (MouseCursor::PointingHandCursor);
    sound.setTooltip ("Sound settings: mic rumble filter / gate, bus tone, mono, crossfeed, limiter, sample rate, recording format");
    sound.onClick = [this] { if (onSoundSettings) onSoundSettings(); };
    duck.setColour (TextButton::buttonOnColourId, Theme::accent2);
    duck.setTooltip ("# AUTO-DUCK\nWhile you talk, the strips you pick get quieter (music, game, Discord...).\n~Click to set it up.");
    duck.onClick = [this] { if (onDuck) onDuck (duck); };
    addAndMakeVisible (duck);
    clipBtn.setTooltip ("# CLIP THAT\nSaves the last 30 / 60 / 120 s of what you and your friends hear (B1 + the Discord strip) to Recordings as \"Clip <date time>\".\n~Click or use the hotkey (Ctrl+Shift+C by default). Right-click for its settings.");
    clipBtn.onClick = [this] { if (onClip) onClip(); };
    clipBtn.addMouseListener (this, false);
    scenesBtn.setTooltip ("# SCENES\nSave the mixer as a scene (faders, bus keys, mutes, monitor, duck, voice preset...) and recall it with one click or a hotkey.");
    scenesBtn.onClick = [this] { if (onScenes) onScenes (scenesBtn); };
    addAndMakeVisible (clipBtn); addAndMakeVisible (scenesBtn);
    quickBtn.setColour (TextButton::buttonOnColourId, Theme::accent2);
    quickBtn.setTooltip ("# QUICK FX\nOne-tap effects on your voice: ECHO, REVERB, PITCH, PAN, BEHIND (someone behind you / far away).\n~Lit while any is on. Click to open; each one can have a global hotkey.");
    quickBtn.onClick = [this] { quickBtn.setToggleState (engine.quick.any(), dontSendNotification); QuickFxPanel::open (engine, quickBtn); };
    addAndMakeVisible (quickBtn);
    ControlUi::tag (micMute, "mic.mute");
    ControlUi::tag (stopAll, "pads.stopall");
    ControlUi::tag (duck, "duck.on");
    latency.addMouseListener (this, false);
    // ROUTING CHECK: hidden until something is routed wrong (tick() decides, once a second)
    routingScan = std::make_shared<RoutingScan>();
    routing.setFont (uiFont (11.0f, true));
    routing.setJustificationType (Justification::centredLeft);
    routing.setMinimumHorizontalScale (0.7f);
    routing.setColour (Label::textColourId, Theme::danger);
    routing.setMouseCursor (MouseCursor::PointingHandCursor);
    routing.addMouseListener (this, false);
    addChildComponent (routing);
    refresh();
}

void HwOutComp::showDriverMenu()
{
    auto& d = engine.devices;
    PopupMenu m;
    m.addSectionHeader ("Audio driver");
    const StringArray wasapi { "Windows Audio (Low Latency Mode)", "Windows Audio", "Windows Audio (Exclusive Mode)" };
    for (int i = 0; i < wasapi.size(); ++i) m.addItem (1 + i, wasapi[i], true, d.type == wasapi[i]);
    auto asio = Engine::asioDriverNames();
    PopupMenu asioMenu;
    for (int i = 0; i < asio.size(); ++i) asioMenu.addItem (100 + i, asio[i], true, d.type == "ASIO" && d.asioDriver == asio[i]);
    m.addSeparator();
    if (asio.isEmpty()) m.addItem (99, "ASIO (no drivers installed)", false);
    else m.addSubMenu ("ASIO  (mic in + A1 out on one driver)", asioMenu);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&driver), [this, wasapi, asio] (int r)
    {
        if (r == 0) return;
        auto& dd = engine.devices;
        if (r >= 100) { dd.type = "ASIO"; dd.asioDriver = asio[r - 100]; }
        else dd.type = wasapi[r - 1];
        engine.applyDevices();
        if (devicesChanged) devicesChanged();
    });
}

void HwOutComp::showBufferMenu()
{
    const double sr = jmax (1.0, engine.currentRate());
    Array<int> sizes;
    if (auto* dev = engine.deviceManager.getCurrentAudioDevice())
        for (auto s : dev->getAvailableBufferSizes()) if (s >= 32 && s <= 2048) sizes.addIfNotAlreadyThere (s);
    if (sizes.size() < 2) sizes = { 64, 128, 256, 480, 512, 1024 };
    PopupMenu m;
    m.addSectionHeader (engine.bufferLocked.load() ? "Buffer size: set by the driver" : "Buffer size (smaller = less delay)");
    if (engine.hasDriverPanel())
        m.addItem (4, "Open the driver's control panel...");
    if (engine.bufferLocked.load() || engine.rateLocked.load())
        m.addItem (5, "This interface sets its buffer / rate in its own panel (UA Console, Focusrite Control...)", false, false);
    m.addItem (3, "Find the lowest safe buffer...", onTuneBuffer != nullptr);
    m.addItem (2, "Gaming / safe  (more delay, no pops)", true, engine.devices.safeMode);
    m.addSeparator();
    m.addItem (1, "Device default", true, engine.devices.bufferSize == 0 && ! engine.devices.safeMode);
    for (int i = 0; i < sizes.size(); ++i)
        m.addItem (100 + i, String (sizes[i]) + " samples  (" + String (sizes[i] * 1000.0 / sr, 1) + " ms)", true, engine.devices.bufferSize == sizes[i]);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&buffer), [this, sizes] (int r)
    {
        if (r == 0) return;
        if (r == 3) { if (onTuneBuffer) onTuneBuffer(); return; }
        if (r == 4) { engine.showDriverPanel(); refresh(); if (devicesChanged) devicesChanged(); return; }
        if (r == 2)
        {
            // one click: a roomy buffer (512 with ASIO / 960 with WASAPI) and deeper bridges
            engine.devices.safeMode = true;
            engine.devices.bufferSize = engine.isAsio() ? 512 : 960;
        }
        else
        {
            engine.devices.safeMode = false;
            engine.devices.bufferSize = r == 1 ? 0 : sizes[r - 100];
        }
        engine.applyDevices();
        if (devicesChanged) devicesChanged();
    });
}

void HwOutComp::refresh()
{
    auto& d = engine.devices;
    if (engine.asioActive.load())
    {
        const auto outs = engine.outputChannelNames();
        const int p = d.outPair;
        a1.setText ("A1   " + d.asioDriver + "  (" + (p + 1 < outs.size() ? outs[p] + " + " + outs[p + 1] : "outputs " + String (p + 1) + "-" + String (p + 2)) + ")");
    }
    else a1.setText ("A1   " + (d.a1Out.isEmpty() ? String ("pick a device") : d.a1Out));
    a2.setText ("A2   " + (d.a2Out.isEmpty() ? String ("not used") : d.a2Out));
    a1.setTooltip ("A1 - what you hear. Click to change.");
    a2.setTooltip ("A2 - a second hardware output. Click to change.");
    String drv = d.type == "ASIO" ? "ASIO: " + d.asioDriver : d.type.replace ("Windows Audio", "WASAPI").replace ("(Low Latency Mode)", "low latency").replace ("(Exclusive Mode)", "exclusive");
    driver.setText ("DRIVER  " + drv);
    const int bs = engine.currentBlock();
    buffer.setText ("BUFFER  " + (bs > 0 ? String (bs) + "  (" + String (bs * 1000.0 / jmax (1.0, engine.currentRate()), 1) + " ms)" : String ("-"))
                    + (engine.bufferLocked.load() ? "  set by driver" : String()));
}

void HwOutComp::tick()
{
    const bool m = engine.strips[StripMic].mute.load();
    if (micMute.getToggleState() != m) micMute.setToggleState (m, dontSendNotification);
    {
        // push-to-talk / push-to-mute: the mic key says whether you're on air
        const bool ptt = engine.pttKey.isSet() || engine.ptmKey.isSet();
        String t = ! ptt || m ? String ("MIC MUTE") : engine.micGated.load() ? String ("OFF AIR (PTT)") : String ("ON AIR");
        // MIC SAFETY: talking while muted -> the key pulses red (works for the mic strip, B1 and push-to-talk)
        const bool tm = engine.safety.talkingMuted.load();
        if (tm)
        {
            const float ph = 0.5f + 0.5f * std::sin (Time::getMillisecondCounter() * 0.0105f);
            const auto c = Theme::danger.interpolatedWith (Colours::white, 0.4f * ph);
            micMute.setColour (TextButton::buttonOnColourId, c);
            micMute.setColour (TextButton::buttonColourId, c.darker (0.25f));
            t = micMute.getWidth() >= 110 ? "YOU'RE MUTED!" : "MUTED!";
        }
        else if (micPulse) { micMute.setColour (TextButton::buttonOnColourId, Theme::danger); micMute.removeColour (TextButton::buttonColourId); }
        micPulse = tm;
        if (micMute.getButtonText() != t) micMute.setButtonText (t);
        {
            const bool flash = Time::getMillisecondCounter() < clipFlashUntil;
            const String ct = engine.clip.on.load() ? "CLIP " + String (engine.clip.seconds.load()) + "s" : String ("CLIP OFF");
            if (clipBtn.getButtonText() != ct) clipBtn.setButtonText (ct);
            const auto cc = flash ? Theme::good : engine.clip.on.load() ? Theme::panel2 : Theme::panel2.darker (0.4f);
            if (clipBtn.findColour (TextButton::buttonColourId) != cc) clipBtn.setColour (TextButton::buttonColourId, cc);
            String sn = "SCENES";
            if (auto* sc = engine.scenes.find (engine.scenes.currentId)) sn = sc->name.toUpperCase().substring (0, 11);
            if (scenesBtn.getButtonText() != sn) scenesBtn.setButtonText (sn);
            // QUICK FX: lit while any effect is on; names the effect when it's just one
            const int qn = engine.quick.count();
            if (quickBtn.getToggleState() != (qn > 0)) quickBtn.setToggleState (qn > 0, dontSendNotification);
            String qt = "QUICK FX";
            if (qn == 1) { for (int f = 0; f < QuickFx::NumEffects; ++f) if (engine.quick.on[f].load()) qt << ": " << QuickFx::label (f); }
            else if (qn > 1) qt << ": " << qn << " ON";
            if (quickBtn.getButtonText() != qt) quickBtn.setButtonText (qt);
        }
        const bool dOn = engine.duck.on.load();
        if (duck.getToggleState() != dOn) duck.setToggleState (dOn, dontSendNotification);
        const float gr = engine.duck.nowDb.load();
        const String dt = dOn && gr < -0.5f ? "DUCK " + String (roundToInt (gr)) : String ("DUCK");
        if (duck.getButtonText() != dt) duck.setButtonText (dt);
    }
    ++tickCount;   // text only needs a few updates a second; the spectrum runs every tick
    if (spectrum.isVisible() && (spectrum.isShowing() || MainComponent::headless)) spectrum.tick();
    if (tickCount % 10 != 1) return;
    status.setText ("CPU " + String (roundToInt (engine.cpu() * 100.0f)) + "%   " + String (engine.currentRate() / 1000.0, 1) + " kHz / " + String (engine.currentBlock()), dontSendNotification);
    const auto L = engine.latency();
    {
        const int g = engine.glitchCount();
        drops.setText ("DROPOUTS  " + engine.glitchSummary(), dontSendNotification);
        drops.setTooltip (engine.glitchTooltip() + "\n~Click to pin this table (with RESET).");
        drops.setColour (Label::textColourId, g > 0 ? Theme::danger : Theme::dim);
    }
    {
        const double a1 = L.micToA1;
        latency.setColour (Label::textColourId, a1 < 10 ? Theme::good : a1 < 20 ? Theme::accent : a1 < 30 ? Theme::accent2 : Theme::danger);
        // what costs the most, and what to do about it
        String big; double bigMs = 0.0;
        auto consider = [&] (const String& what, double ms) { if (ms > bigMs) { bigMs = ms; big = what; } };
        consider ("the buffer (" + String (L.block, 1) + " ms per block)", L.block * 2.0);
        consider ("the audio driver / interface (" + String (L.driver, 1) + " ms)", L.driver);
        if (engine.monitorMode.load() == 0) consider ("plugin lookahead: " + L.worstPlugin + " (" + String (L.worstPluginMs, 1) + " ms)", L.worstPluginMs);
        auto led = [] (double ms) { return ms < 10 ? 'g' : ms < 20 ? 'g' : ms < 30 ? 'a' : 'r'; };
        String t = "# LATENCY\n";
        t << "@" << led (a1) << "|You hear yourself (A1)|" << String (a1, 1) << " ms\n";
        t << "@" << led (L.micToB1) << "|Discord hears you (B1)|" << String (L.micToB1, 1) << " ms\n";
        t << "@d|Buffer (per block)|" << String (L.block, 1) << " ms\n";
        t << "@d|Driver / interface|" << String (L.driver, 1) << " ms\n";
        if (L.bridgeB1 > 0.05) t << "@d|B1 bridge|" << String (L.bridgeB1, 1) << " ms\n";
        if (L.worstPluginMs > 0.05) t << "@d|Plugin lookahead (" << L.worstPlugin << ")|" << String (L.worstPluginMs, 1) << " ms\n";
        t << "~Biggest part: " << big << ".\n~Click for one-click fixes.";
        latency.setTooltip (t);
        latency.setMouseCursor (MouseCursor::PointingHandCursor);
    }
    latency.setText ("Mic > B1 " + String (L.micToB1, 1) + " ms   Mic > A1 " + String (L.micToA1, 1) + " ms   FX " + String (L.fxChain, 1) + " ms" + (L.estimated ? "   (estimated: the driver doesn't report its latency - MEASURE for the real number)" : ""), dontSendNotification);
    if (tickCount % 30 == 1) updateRouting (false);   // once a second
    if (tickCount % 60 == 1) refresh();
}

void HwOutComp::updateRouting (bool fresh)
{
    if (MainComponent::headless) return;   // snapshots / tests: no device scans, the layout stays as it was
    auto& d = engine.devices;
    const auto now = Time::getMillisecondCounter();
    // the device list (one WASAPI scan) every 15 s, or at once when the setup changed
    const String setup = d.type + "|" + d.asioDriver + "|" + d.a1Out + "|" + d.b1Out + "|" + d.b2Out;
    if (fresh || factsAtMs == 0 || setup != factsFor || now - factsAtMs > 15000)
    {
        facts = engine.routingFacts (false);
        factsAtMs = now;
        factsFor = setup;
    }
    // which apps play where: the APPS mixer's own list while it runs, else a scan off the message thread every 20 s
    facts.appDevices.clear();
    facts.appsKnown = false;
    if (engine.appMixer.isRunning() && engine.appMixer.revision() > 0)
    {
        for (auto& r : engine.appMixer.rows()) if (r.running) facts.appDevices.push_back ({ r.exe, r.devices });
        facts.appsKnown = true;
    }
    else if (auto sc = routingScan)
    {
        {
            const ScopedLock sl (sc->lock);
            if (sc->known) { facts.appDevices = sc->apps; facts.appsKnown = true; }
        }
        if (! sc->busy.load() && (sc->atMs == 0 || now - sc->atMs > 20000))
        {
            sc->busy = true;
            sc->atMs = now;
            Thread::launch ([sc]
            {
                std::vector<std::pair<String, StringArray>> v;
                for (auto& s : AppCap::listSessions()) v.push_back ({ s.exe, s.devices });
                const ScopedLock sl (sc->lock);
                sc->apps = std::move (v);
                sc->known = true;
                sc->busy = false;
            });
        }
    }
    problems = engine.routingProblems (facts);

    const bool any = ! problems.empty();
    if (any)
    {
        bool serious = false;
        for (auto& p : problems) serious = serious || p.serious;
        const String warn = String::fromUTF8 ("\xe2\x96\xb2  ");
        const auto& p0 = problems.front();
        routing.setText (problems.size() == 1 ? warn + p0.text + (p0.fixLabel.isNotEmpty() || p0.fix == Engine::RoutingProblem::FixPickA1 ? "  -  click to fix" : "  -  click for how")
                                              : warn + String ((int) problems.size()) + " ROUTING PROBLEMS  -  click to fix", dontSendNotification);
        routing.setColour (Label::textColourId, serious ? Theme::danger : Theme::accent2);
        String tip = "# ROUTING CHECK\n";
        for (auto& p : problems) tip << (p.serious ? "! " : "- ") << p.text << "\n";
        tip << "~Click for what's wrong and the one-click fixes.";
        routing.setTooltip (tip);
    }
    if (routing.isVisible() != any) { routing.setVisible (any); resized(); }
}

void HwOutComp::showRoutingMenu()
{
    updateRouting (true);
    if (problems.empty()) return;
    // the explanation as greyed lines under each problem (menus have no tooltips), then its fix
    auto wrapped = [] (const String& text)
    {
        StringArray lines;
        String line;
        for (auto& w : StringArray::fromTokens (text, " ", ""))
        {
            if (line.isNotEmpty() && line.length() + 1 + w.length() > 78) { lines.add (line); line = {}; }
            line << (line.isEmpty() ? "" : " ") << w;
        }
        if (line.isNotEmpty()) lines.add (line);
        return lines;
    };
    PopupMenu m;
    m.addSectionHeader (problems.size() == 1 ? String ("1 routing problem") : String ((int) problems.size()) + " routing problems");
    for (int i = 0; i < (int) problems.size(); ++i)
    {
        const auto& p = problems[(size_t) i];
        if (i > 0) m.addSeparator();
        m.addSectionHeader ((p.serious ? String::fromUTF8 ("\xe2\x96\xb2 ") : String()) + p.text);
        for (auto& l : wrapped (p.detail)) m.addItem (-100 - i, "    " + l, false);
        if (p.fixLabel.isNotEmpty()) m.addColouredItem (100 + i, "Fix: " + p.fixLabel, Theme::good);
        if (p.fix == Engine::RoutingProblem::FixPickA1) m.addItem (900, "Choose your headphones for A1...");
        if (p.fixLabel.isEmpty() && p.fix == Engine::RoutingProblem::FixNone) m.addItem (-200 - i, "    (VoxDeck can't change this one for you - see above)", false);
    }
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&routing), [this, list = problems] (int r)
    {
        using P = Engine::RoutingProblem;
        if (r == 900) { if (a1.onClick) a1.onClick(); return; }
        if (r < 100 || r >= 100 + (int) list.size()) return;
        const auto& p = list[(size_t) (r - 100)];
        if (p.fix == P::FixInstallCable) { URL ("https://vb-audio.com/Cable/").launchInDefaultBrowser(); return; }
        if (p.fix == P::FixSoundSettings) { Process::openDocument ("ms-settings:sound", {}); return; }
        bool needsApply = false;
        if (! engine.applyRoutingFix (p, needsApply))
        {
            if (p.fix == P::FixPickA1 && a1.onClick) a1.onClick();
            return;
        }
        if (needsApply) engine.applyDevices();
        if (devicesChanged) devicesChanged();
        refresh();
        updateRouting (true);
    });
}

void HwOutComp::mouseDown (const MouseEvent& e)
{
    if (e.eventComponent == &clipBtn) { if (e.mods.isPopupMenu() && onClipMenu) onClipMenu (clipBtn); return; }
    if (e.eventComponent == &drops)
    {
        CallOutBox::launchAsynchronously (std::make_unique<DropoutsPanel> (engine), drops.getScreenBounds(), nullptr);
        return;
    }
    if (e.eventComponent == &routing) { showRoutingMenu(); return; }
    if (e.eventComponent != &latency) return;
    const auto L = engine.latency();
    PopupMenu m;
    m.addSectionHeader ("Lower the delay");
    m.addItem (1, "Hear yourself through zero-latency FX (A1 " + String (engine.monitorMode.load() == 0 ? L.micToA1 - L.fxChain : L.micToA1, 1) + " ms)", engine.monitorMode.load() == 0 && L.fxChain > 0.05);
    m.addItem (2, "Low-latency plugin mode (lookahead off)", ! engine.micChain.isLowLatency());
    m.addItem (3, "Find the lowest safe buffer...", onTuneBuffer != nullptr);
    m.addItem (4, "Measure the real latency (loopback cable)...", onMeasureLatency != nullptr);
    m.addSeparator();
    m.addItem (5, "Gaming / safe buffer (more delay, no pops)", ! engine.devices.safeMode);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&latency), [this] (int r)
    {
        if (r == 1) { engine.monitorMode = 1; engine.monitorChosen = true; engine.markDirty(); }
        else if (r == 2) engine.micChain.setLowLatency (true);
        else if (r == 3 && onTuneBuffer) onTuneBuffer();
        else if (r == 4 && onMeasureLatency) onMeasureLatency();
        else if (r == 5) { engine.devices.safeMode = true; engine.devices.bufferSize = engine.isAsio() ? 512 : 960; engine.applyDevices(); if (devicesChanged) devicesChanged(); }
    });
}

void HwOutComp::paint (Graphics& g)
{
    Style::surface (g, panelRect (*this), 12.0f);
    g.setColour (Theme::dim);
    g.setFont (uiFont (11.5f, true));
    g.drawText ("HARDWARE OUT", getLocalBounds().reduced (16, 10).removeFromTop (16), Justification::centredLeft);
}

void HwOutComp::resized()
{
    auto r = getLocalBounds().reduced (14, 10);
    r.removeFromTop (20);
    a1.setBounds (r.removeFromTop (30)); r.removeFromTop (5);
    a2.setBounds (r.removeFromTop (30)); r.removeFromTop (5);
    auto drvRow = r.removeFromTop (28);
    buffer.setBounds (drvRow.removeFromRight (jmin (170, drvRow.getWidth() / 2 - 3)));
    drvRow.removeFromRight (6);
    driver.setBounds (drvRow);
    r.removeFromTop (8);
    latency.setBounds (r.removeFromBottom (16));
    drops.setBounds (r.removeFromBottom (16));
    status.setBounds (r.removeFromBottom (16));
    if (routing.isVisible()) routing.setBounds (r.removeFromBottom (16));   // ROUTING CHECK: only while there's a problem
    r.removeFromBottom (6);
    auto btnRow = r.removeFromTop (jmin (getHeight() < 300 ? 32 : 40, r.getHeight()));
    sound.setBounds (btnRow.removeFromRight (jmin (90, btnRow.getWidth() / 5)));
    btnRow.removeFromRight (4);
    apps.setBounds (btnRow.removeFromRight (jmin (60, btnRow.getWidth() / 6)));
    btnRow.removeFromRight (4);
    duck.setBounds (btnRow.removeFromRight (jmin (96, btnRow.getWidth() / 4)));
    btnRow.removeFromRight (6);
    micMute.setBounds (btnRow.removeFromLeft (btnRow.getWidth() / 2 - 3));
    btnRow.removeFromLeft (6);
    stopAll.setBounds (btnRow);
    {
        // second key row: CLIP THAT and SCENES (given priority over the spectrum when space is short)
        r.removeFromTop (4);
        auto row2 = r.removeFromTop (jmin (26, r.getHeight()));
        const bool room = row2.getHeight() >= 20;
        clipBtn.setVisible (room); scenesBtn.setVisible (room); quickBtn.setVisible (room);
        const int w3 = (row2.getWidth() - 12) / 3;
        clipBtn.setBounds (row2.removeFromLeft (w3));
        row2.removeFromLeft (6);
        quickBtn.setBounds (row2.removeFromLeft (w3));
        row2.removeFromLeft (6);
        scenesBtn.setBounds (row2);
    }
    r.removeFromTop (8);
    spectrum.setVisible (r.getHeight() >= 30);
    spectrum.setBounds (r);
}

//==============================================================================
void SpectrumComp::tick()
{
    engine.copyAnalysis (buf.data(), size);
    if (demo)
    {
        Random rnd (7);
        const double sr0 = jmax (8000.0, engine.currentRate());
        for (int i = 0; i < size; ++i)
        {
            float s = 0.0f;
            for (int hn = 1; hn < 40; ++hn)   // a 140 Hz voice with formant-ish bumps
            {
                const double f = 140.0 * hn;
                const float formant = 1.0f + 2.5f * std::exp (-std::pow ((float) ((f - 700.0) / 300.0), 2.0f)) + 1.6f * std::exp (-std::pow ((float) ((f - 2400.0) / 500.0), 2.0f));
                s += (float) std::sin (MathConstants<double>::twoPi * f * i / sr0) * 0.16f / (float) hn * formant;
            }
            buf[(size_t) i] = s + (rnd.nextFloat() - 0.5f) * 0.004f;
        }
    }    std::fill (buf.begin() + size, buf.end(), 0.0f);
    window.multiplyWithWindowingTable (buf.data(), (size_t) size);
    fft.performFrequencyOnlyForwardTransform (buf.data(), true);
    const double sr = jmax (8000.0, engine.currentRate());
    const float norm = (float) size * 0.25f;   // full-scale sine through a Hann window
    const bool calm = Animator::get().enabled == false;
    for (int b = 0; b < numBands; ++b)
    {
        const double f0 = 30.0 * std::pow (18000.0 / 30.0, (double) b / numBands);
        const double f1 = 30.0 * std::pow (18000.0 / 30.0, (double) (b + 1) / numBands);
        const int i0 = jlimit (1, size / 2 - 1, (int) std::floor (f0 / sr * size));
        const int i1 = jlimit (i0 + 1, size / 2, (int) std::ceil (f1 / sr * size));
        float mx = 0.0f;
        for (int i = i0; i < i1; ++i) mx = jmax (mx, buf[(size_t) i]);
        const float db = Decibels::gainToDecibels (mx / norm, -90.0f) + 4.5f * (float) std::log2 (jmax (1.0, (f0 + f1) * 0.5 / 1000.0) + 1.0); // gentle tilt so voice reads level
        const float target = jlimit (0.0f, 1.0f, (db + 78.0f) / 78.0f);
        // meter ballistics: fast attack, slow fall; peaks hold then drop
        bands[b] = target > bands[b] ? (calm ? target : bands[b] + (target - bands[b]) * 0.6f) : jmax (target, bands[b] - 0.022f);
        if (bands[b] >= peaks[b]) { peaks[b] = bands[b]; hold[b] = 24; }
        else if (--hold[b] < 0) peaks[b] = jmax (0.0f, peaks[b] - 0.012f);
    }
    lufsS = demo ? -15.8f : engine.lufsShort.load();
    lufsM = demo ? -13.9f : engine.lufsMomentary.load();
    repaint();
}

void SpectrumComp::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    // bezel + glass
    g.setColour (Colours::black);
    g.fillRoundedRectangle (r, 4.0f);
    auto glass = r.reduced (2.5f);
    g.setGradientFill (ColourGradient (Theme::vfd.brighter (0.12f), 0.0f, glass.getY(), Theme::vfd.darker (0.3f), 0.0f, glass.getBottom(), false));
    g.fillRoundedRectangle (glass, 3.0f);

    // loudness block on the right
    const bool wide = glass.getWidth() > 260.0f;
    auto meterArea = wide ? glass.removeFromRight (jmin (128.0f, glass.getWidth() * 0.34f)) : Rectangle<float>();
    auto plot = glass.reduced (8.0f, 6.0f);
    if (getHeight() >= 50) plot.removeFromBottom (11.0f);
    const float bw = plot.getWidth() / numBands;
    const int segs = jmax (6, (int) (plot.getHeight() / 4.0f));
    const float sh = plot.getHeight() / segs;
    for (int b = 0; b < numBands; ++b)
    {
        const float x = plot.getX() + b * bw;
        const int lit = roundToInt (bands[b] * segs);
        for (int s = 0; s < segs; ++s)
        {
            const float y = plot.getBottom() - (s + 1) * sh;
            const float frac = (float) s / segs;
            auto col = frac > 0.86f ? Theme::danger : frac > 0.66f ? Theme::accent2 : Theme::accent;
            g.setColour (s < lit ? col.withAlpha (0.92f) : col.withAlpha (0.06f));   // ghost segments, like a real VFD
            g.fillRect (x + 1.0f, y + 1.0f, bw - 2.0f, sh - 1.2f);
        }
        const float py = plot.getBottom() - peaks[b] * plot.getHeight();
        if (peaks[b] > 0.02f) { g.setColour (Theme::accent2); g.fillRect (x + 1.0f, py - 1.5f, bw - 2.0f, 1.5f); }
    }
    // frequency scale (only when there's room for it)
    const bool roomy = getHeight() >= 50;
    g.setFont (Style::font (9.0f, true));
    g.setColour (Theme::accent.withAlpha (0.45f));
    for (auto f : { 100.0, 1000.0, 10000.0 })
    {
        if (! roomy) break;
        const float x = plot.getX() + (float) (std::log (f / 30.0) / std::log (18000.0 / 30.0)) * plot.getWidth();
        g.drawText (f >= 1000.0 ? String ((int) (f / 1000.0)) + "k" : String ((int) f), (int) x - 15, (int) plot.getBottom() + 1, 30, 10, Justification::centred);
    }
    if (roomy) g.drawText ("B1 SPECTRUM", plot.toNearestInt().removeFromTop (10), Justification::topLeft);

    if (! meterArea.isEmpty())
    {
        auto m = meterArea.reduced (6.0f, 6.0f);
        g.setColour (Colours::black.withAlpha (0.45f));
        g.drawVerticalLine ((int) meterArea.getX(), meterArea.getY() + 4.0f, meterArea.getBottom() - 4.0f);
        g.setColour (Theme::accent.withAlpha (0.55f));
        g.drawText ("B1 LUFS-S", m.removeFromTop (11.0f).toNearestInt(), Justification::centredLeft);
        const bool hot = lufsS > -9.0f;
        auto digits = roomy ? m.removeFromTop (jmin (34.0f, m.getHeight() * 0.62f)) : m;
        Style::sevenSeg (g, lufsS <= -69.0f ? String ("--.-") : String (lufsS, 1), digits, hot ? Theme::danger : Theme::accent);
        if (! roomy) return;   // small: caption + digits only
        g.setColour (Theme::accent.withAlpha (0.55f));
        g.drawText ("M " + (lufsM <= -69.0f ? String ("--") : String (lufsM, 1)) + "   target -16", m.removeFromTop (12.0f).toNearestInt(), Justification::centredLeft);
        // short bar: -40..0 LUFS with a mark at -16 (a comfy level for voice chat)
        auto bar = m.removeFromTop (6.0f).withTrimmedTop (1.0f);
        g.setColour (Theme::accent.withAlpha (0.08f)); g.fillRect (bar);
        const float fr = jlimit (0.0f, 1.0f, (lufsS + 40.0f) / 40.0f);
        g.setColour (hot ? Theme::danger : Theme::accent); g.fillRect (bar.withWidth (bar.getWidth() * fr));
        g.setColour (Theme::accent2); g.fillRect (bar.getX() + bar.getWidth() * (24.0f / 40.0f) - 0.5f, bar.getY() - 2.0f, 1.5f, bar.getHeight() + 4.0f);
    }
    // glass reflection
    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.07f), 0.0f, r.getY(), Colours::transparentWhite, 0.0f, r.getCentreY(), false));
    g.fillRoundedRectangle (r.reduced (3.0f).withHeight (r.getHeight() * 0.45f), 3.0f);
}

//==============================================================================
ChainComp::Row::Row (ChainComp& o, int i) : owner (o), index (i)
{
    auto slot = owner.chain->get (index);
    power.setToggleState (slot->enabled.load(), dontSendNotification);
    power.setTooltip ("On / off");
    power.onClick = [this]
    {
        if (auto s = owner.chain->get (index))
        {
            if (power.getToggleState() && s->sleeping) MouseCursor::showWaitCursor();
            owner.chain->setPowered (s, power.getToggleState());   // off = unloaded (memory), on = loaded again
            MouseCursor::hideWaitCursor();
            power.setToggleState (s->enabled.load(), dontSendNotification);
            owner.engine.markDirty();
            repaint();
        }
    };
    // FL-style slot label; plugins that add delay (lookahead) say how much
    const int lat = slot->proc != nullptr ? slot->proc->getLatencySamples() : 0;
    const double sr = jmax (1.0, owner.engine.currentRate());
    String label = String (index + 1) + ".  " + slot->name;
    if (lat > 0) label << String::fromUTF8 ("   \xc2\xb7 ") << String (roundToInt (lat * 1000.0 / sr)) << " ms";
    label << Bridge::slotTag (*slot);   // [32-bit] / [sandbox] / crashed - click to reload
    name.setText (label, dontSendNotification);
    name.setFont (uiFont (14.0f, true));
    name.setMinimumHorizontalScale (0.7f);
    if (lat > 0)
        name.setTooltip ("Adds " + String (lat * 1000.0 / sr, 1) + " ms of delay (lookahead). Open the plugin and turn lookahead off if you want it snappier.");
    if (slot->sleeping)
    {
        name.setColour (Label::textColourId, Theme::dim);
        name.setTooltip ("Switched off and unloaded to save memory. Switch it on to load it again.");
    }
    else if (! slot->isLoaded())
    {
        name.setColour (Label::textColourId, Theme::danger);
        name.setTooltip (slot->loadError);
    }
    else if (Bridge::isCrashed (*slot))
    {
        name.setColour (Label::textColourId, Theme::danger);
        name.setTooltip ("This plugin's own process crashed - audio passes dry, VoxDeck is fine. Click to reload it with its last settings.");
    }
    name.addMouseListener (this, false);   // clicks on the name reach Row::mouseDown
    mix.setSliderStyle (Slider::LinearHorizontal);
    mix.setRange (0.0, 1.0, 0.01);
    mix.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
    mix.setValue (slot->mix.load(), dontSendNotification);
    mix.setTooltip ("Dry / wet mix");
    mix.setDoubleClickReturnValue (true, 1.0);
    mix.onValueChange = [this] { if (auto s = owner.chain->get (index)) { s->mix = (float) mix.getValue(); owner.engine.markDirty(); } };
    edit.onClick = [this] { owner.openEditor (index); };
    up.onClick   = [this] { owner.chain->move (index, index - 1); owner.rebuild(); };
    down.onClick = [this] { owner.chain->move (index, index + 1); owner.rebuild(); };
    del.setColour (TextButton::buttonColourId, Theme::panel2);
    del.onClick  = [this]
    {
        auto s = owner.chain->get (index);
        owner.closeWindowsFor (s.get());
        owner.chain->remove (index);
        owner.rebuild();
    };
    for (Component* c : { (Component*) &power, (Component*) &name, (Component*) &mix, (Component*) &edit, (Component*) &up, (Component*) &down, (Component*) &del })
        addAndMakeVisible (c);
    monTag.setColour (TextButton::buttonColourId, Theme::accent2.withAlpha (0.22f));
    monTag.setColour (TextButton::textColourOffId, Theme::accent2.brighter (0.3f));
    monTag.onClick = [this]
    {
        auto& e = owner.engine;
        const auto L = e.latency();
        PopupMenu m;
        m.addSectionHeader ("Your headphones skip this plugin");
        m.addItem (3, "Discord and the game hear the whole chain. Your headphones use the zero-latency monitor:", false, false);
        m.addItem (4, "it leaves out plugins that add delay, and everything after the first one.", false, false);
        m.addSeparator();
        m.addItem (1, "Hear the full chain in my headphones  (+" + String (L.fxChain, 0) + " ms on my voice)");
        m.addItem (2, "Keep zero-latency  (I hear myself instantly, without these plugins)", true, true);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&monTag), [sp = Component::SafePointer<ChainComp> (&owner)] (int r)
        {
            if (sp == nullptr || r != 1) return;
            sp->engine.monitorMode = 0;
            sp->engine.monitorChosen = false;
            sp->engine.markDirty();
            sp->updateMonitorTags();
        });
    };
    addChildComponent (monTag);
}

void ChainComp::updateMonitorTags()
{
    // zero-latency monitor: A1 is tapped before the first enabled slot that adds delay, so it and everything after it
    // are Discord-only. Say so on those rows (only for the mic chain, and only in that monitor mode).
    int first = -1;
    const bool zeroLat = chain == &engine.micChain && engine.monitorMode.load() == 1 && ! engine.micFxBypass.load();
    if (zeroLat)
        for (int i = 0; i < chain->size() && first < 0; ++i)
            if (auto s = chain->get (i)) if (s->enabled.load() && s->proc != nullptr && s->proc->getLatencySamples() > 0) first = i;
    for (auto* row : rows)
    {
        auto s = chain->get (row->index);
        const bool skipped = first >= 0 && s != nullptr && s->enabled.load() && row->index >= first;
        if (row->monTag.isVisible() != skipped)
        {
            row->monTag.setVisible (skipped);
            row->monTag.setTooltip (s != nullptr && s->proc != nullptr && s->proc->getLatencySamples() > 0
                                    ? "Adds delay, so your zero-latency headphone monitor leaves it out (and everything after it). Discord hears it. Click for options."
                                    : "Comes after a plugin that adds delay, so your zero-latency headphone monitor leaves it out. Discord hears it. Click for options.");
            row->resized();
        }
    }
}

void ChainComp::Row::paint (Graphics& g)
{
    auto s = owner.chain->get (index);
    auto r = getLocalBounds().toFloat().reduced (1.0f, 3.0f);
    const bool on = s && s->enabled.load();
    Style::surface (g, r, 9.0f, on ? Theme::panel2 : Theme::panel2.darker (0.3f), false);
    // CPU warning LED: amber over 35% of the block budget, red over 70% (that's when pops start under load)
    if (on && shownLoad > 0.35f)
    {
        auto led = Rectangle<float> (r.getRight() - 9.0f, r.getY() + 3.0f, 5.0f, 5.0f);
        Style::led (g, led, shownLoad > 0.7f ? Theme::danger : Theme::accent2, 1.0f);
    }
    if (on)
    {
        auto led = r.removeFromLeft (3.0f).reduced (0.0f, 6.0f).translated (4.0f, 0.0f);
        g.setColour (Theme::accent.withAlpha (0.3f));
        g.fillRoundedRectangle (led.expanded (2.0f), 2.5f);
        g.setColour (Theme::accent);
        g.fillRoundedRectangle (led, 1.5f);
    }
}

void ChainComp::Row::mouseDown (const MouseEvent& e)
{
    if (e.eventComponent != this && e.eventComponent != &name) return;
    if (auto s = owner.chain->get (index))
    {
        Component::SafePointer<ChainComp> safe (&owner);
        Bridge::handleSlotClick (*owner.chain, s, e, [safe] { MessageManager::callAsync ([safe] { if (safe != nullptr) { safe->engine.markDirty(); safe->rebuild(); } }); });
    }
}

void ChainComp::Row::resized()
{
    // FL insert slot: LED, name, mix, edit, move, remove - squeezes down for the narrow side panel
    auto r = getLocalBounds().reduced (6, 4);
    const bool narrow = getWidth() < 420;
    power.setBounds (r.removeFromLeft (24));
    del.setBounds (r.removeFromRight (narrow ? 20 : 26)); r.removeFromRight (narrow ? 1 : 2);
    down.setBounds (r.removeFromRight (narrow ? 19 : 24)); r.removeFromRight (narrow ? 0 : 1);
    up.setBounds (r.removeFromRight (narrow ? 19 : 24)); r.removeFromRight (narrow ? 2 : 3);
    edit.setBounds (r.removeFromRight (narrow ? 38 : 46)); r.removeFromRight (narrow ? 2 : 4);
    // narrow side panel: the mix is a small knob so the slot name gets the free width
    mix.setSliderStyle (narrow ? Slider::RotaryHorizontalVerticalDrag : Slider::LinearHorizontal);
    mix.setBounds (narrow ? r.removeFromRight (26).withSizeKeepingCentre (24, 24) : r.removeFromRight (70));
    if (monTag.isVisible())
    {
        r.removeFromRight (4);
        monTag.setButtonText (narrow ? "DISCORD" : "DISCORD ONLY");
        monTag.setBounds (r.removeFromRight (narrow ? 62 : 98).reduced (0, 2));
        r.removeFromRight (4);
    }
    name.setFont (uiFont (narrow ? 12.5f : 14.0f, true));
    name.setMinimumHorizontalScale (0.62f);
    name.setBounds (r);
}

ChainComp::ChainComp (Engine& e) : engine (e)
{
    {
        // + ADD PLUGIN: the searchable picker (scanned plugins, favourites first, VX effects too); + VOXDECK FX: the built-in suite
        Component::SafePointer<ChainComp> sp (this);
        auto addVx = [sp] (const String& id)
        {
            if (sp == nullptr || sp->chain == nullptr) return;
            if (auto s = sp->chain->makeVxSlot (id)) { sp->chain->add (s); sp->rebuild(); sp->openEditor (sp->chain->size() - 1); }
        };
        auto addDesc = [sp] (const PluginDescription& d)
        {
            if (sp == nullptr || sp->chain == nullptr) return;
            String err;
            auto slot = sp->chain->makePluginSlot (d, err);
            sp->chain->add (slot);
            sp->rebuild();
            sp->openEditor (sp->chain->size() - 1);
        };
        add.setTooltip ("Add a VST / VST3 plugin: type to search, favourites first. FIND PLUGINS... scans your folders.");
        add.onClick = [this, addDesc, addVx] { if (chain) showPluginPicker (add, addDesc, addVx); };
        addFx.setTooltip ("VoxDeck's own effects: EQ, compressor, gate, de-esser, limiter, reverb, echo, saturation, voice changer and tuner. No plugins needed.");
        addFx.onClick = [this, addVx, sp]
        {
            if (chain == nullptr) return;
            std::function<void (PopupMenu&)> extend;
            std::function<void (int)> other;
            if (chain == &engine.micChain)   // mic starter presets, Quick calibrate, level-matched Compare
            {
                extend = [this] (PopupMenu& m) { MicStarters::addMenuItems (m, engine.micChain); };
                other = [this, sp] (int r)
                {
                    MicStarters::handleMenuResult (r, engine.micChain, getTopLevelComponent(),
                                                   [this] (AudioBuffer<float> b, double rate) { engine.soundboard.previewSound (std::move (b), rate); },
                                                   [sp] { if (sp != nullptr) { sp->rebuild(); sp->engine.markDirty(); } });
                };
            }
            showVxMenu (addFx, addVx, [this] { if (chain) { chain->add (chain->makeEffectorSlot()); rebuild(); } }, extend, other);
        };
    }
    power.setClickingTogglesState (true);
    power.setToggleState (true, dontSendNotification);
    power.setColour (TextButton::buttonOnColourId, Theme::good.darker (0.15f));
    power.setTooltip ("Switch this insert on / off. Off = everything passes dry (handy for A/B comparisons).");
    power.onClick = [this] { bypassFlag() = ! power.getToggleState(); repaint(); };
    addAndMakeVisible (add); addAndMakeVisible (addFx); addAndMakeVisible (power);
    lowLat.setClickingTogglesState (true);
    lowLat.setColour (TextButton::buttonOnColourId, Theme::accent);
    lowLat.setTooltip ("Low-latency mode: switch off lookahead / oversampling in plugins that expose it (e.g. FabFilter Pro-DS / Pro-C / Pro-L). Switch it off again to restore your settings.");
    lowLat.onClick = [this]
    {
        if (chain == nullptr) return;
        const double sr = jmax (1.0, engine.currentRate());
        auto total = [this, sr] { double ms = 0; for (int i = 0; i < chain->size(); ++i) if (auto s = chain->get (i)) if (s->proc && s->enabled.load()) ms += s->proc->getLatencySamples() * 1000.0 / sr; return ms; };
        const double before = total();
        const int n = chain->setLowLatency (lowLat.getToggleState());
        // plugins report their new latency a moment later
        auto sp = Component::SafePointer<ChainComp> (this);
        Timer::callAfterDelay (400, [sp, before, n, total]
        {
            if (sp == nullptr) return;
            sp->flash = n == 0 ? String ("No plugin here exposes a lookahead setting")
                               : "FX delay " + String (before, 1) + " -> " + String (total(), 1) + " ms  (" + String (n) + " setting" + (n == 1 ? "" : "s") + ")";
            sp->flashUntil = Time::getMillisecondCounter() + 6000;
            sp->rebuild();
            sp->repaint();
        });
    };
    addAndMakeVisible (lowLat);
    closeAllBtn.setTooltip ("Close every open plugin window (Esc closes the focused one, EDIT again closes that one)");
    closeAllBtn.onClick = [this] { closeAllWindows(); };
    closeAllBtn.setEnabled (false);
    addAndMakeVisible (closeAllBtn);
    // FL mixer: pick which insert you're looking at
    for (auto* b : { &micSel, &soundsSel })
    {
        b->getProperties().set ("tab", true);
        b->setColour (TextButton::buttonOnColourId, Theme::accent);
        addAndMakeVisible (b);
    }
    micSel.setTooltip ("Insert: your mic's FX chain (the FL preset)");
    soundsSel.setTooltip ("Insert: FX for everything on the SOUNDS strip (pads, channel rack, playlist, Play Area). Pads can opt out with Bypass Sounds FX.");
    micSel.onClick = [this] { if (onSelectStrip) onSelectStrip (StripMic); };
    soundsSel.onClick = [this] { if (onSelectStrip) onSelectStrip (StripSounds); };
    view.setViewedComponent (&holder, false);
    view.setScrollBarsShown (true, false);
    addAndMakeVisible (view);
    initPresetsUi();
}

ChainComp::~ChainComp() { windows.clear(); }

void ChainComp::setChain (FxChain* c, const String& t)
{
    chain = c; title = t;
    power.setToggleState (! bypassFlag().load(), dontSendNotification);
    lowLat.setToggleState (c != nullptr && c->isLowLatency(), dontSendNotification);
    if (c == &engine.micChain) ControlUi::tag (lowLat, "mic.lowlat"); else ControlUi::untag (lowLat);
    inLvl = outLvl = 0.0f;
    micSel.setToggleState (c == &engine.micChain, dontSendNotification);
    soundsSel.setToggleState (c == &engine.soundsChain, dontSendNotification);
    presetsBtn.setVisible (c == &engine.micChain);   // mic presets only
    rebuild();
}

void ChainComp::syncToggles()   // INSERT ON / LOW LAT changed from outside (MIDI, remote API): no rebuild
{
    if (chain == nullptr) return;
    power.setToggleState (! bypassFlag().load(), dontSendNotification);
    lowLat.setToggleState (chain->isLowLatency(), dontSendNotification);
}

void ChainComp::rebuild()
{
    rows.clear();
    if (chain != nullptr)
        for (int i = 0; i < chain->size(); ++i)
            holder.addAndMakeVisible (rows.add (new Row (*this, i)));
    resized();
    repaint();
    if (auto* p = getParentComponent()) p->resized();
}

std::atomic<bool>& ChainComp::bypassFlag() { return chain == &engine.soundsChain ? engine.soundsFxBypass : engine.micFxBypass; }

void ChainComp::tick()
{
    if (chain == nullptr) return;
    if (bridgeGen != Bridge::statusGeneration()) { bridgeGen = Bridge::statusGeneration(); rebuild(); }   // a bridged plugin crashed / came back
    auto decay = [] (float cur, float v) { return v > cur ? v : cur * 0.82f; };
    inLvl = decay (inLvl, chain->inPeak.exchange (0.0f));
    if (loadTick % 16 == 0) updateMonitorTags();
    if (++loadTick % 8 == 0)
        for (auto* row : rows)
            if (auto s = chain->get (row->index))
            {
                const float l = s->load.exchange (0.0f);
                const float shown = l > row->shownLoad ? l : row->shownLoad * 0.8f;
                if ((shown > 0.35f) != (row->shownLoad > 0.35f) || (shown > 0.7f) != (row->shownLoad > 0.7f))
                {
                    row->setTooltip (shown > 0.35f ? "This plugin is using " + String (roundToInt (shown * 100.0f)) + "% of the audio block's time - heavy under load. Raise the buffer or use a lighter setting." : String());
                    row->repaint();
                }
                row->shownLoad = shown;
            }
    outLvl = decay (outLvl, chain->outPeak.exchange (0.0f));
    if (power.getToggleState() == bypassFlag().load()) power.setToggleState (! bypassFlag().load(), dontSendNotification);
    repaint (statusArea);
}

void ChainComp::paint (Graphics& g)
{
    Style::surface (g, panelRect (*this), 12.0f);
    if (chain != nullptr && ! statusArea.isEmpty())
    {
        // status line: is this insert doing anything, and what goes in / comes out
        auto s = statusArea.toFloat();
        Style::well (g, s, 4.0f);
        auto in = s.reduced (8.0f, 5.0f);
        const bool off = bypassFlag().load();
        const int active = chain->activeCount(), total = chain->size();
        const auto ledCol = off ? Theme::danger : active > 0 ? Theme::good : Theme::warn;
        Style::led (g, in.removeFromLeft (10.0f).withSizeKeepingCentre (9.0f, 9.0f), ledCol, 1.0f);
        in.removeFromLeft (7.0f);
        auto meters = in.removeFromRight (jmin (110.0f, in.getWidth() * 0.38f));
        String text = Time::getMillisecondCounter() < flashUntil ? flash : off ? String ("OFF - passes dry")
                    : active == 0 ? String ("ON - no slot switched on")
                    : "ON - " + String (active) + " of " + String (total) + " active";
        g.setColour (off ? Theme::danger.brighter (0.3f) : active > 0 ? Theme::text : Theme::warn);
        g.setFont (uiFont (11.5f, true));
        g.drawFittedText (text, in.toNearestInt(), Justification::centredLeft, 1, 0.8f);
        auto bar = [&] (Rectangle<float> r, const String& cap, float lvl)
        {
            g.setColour (Theme::dim);
            g.setFont (uiFont (9.5f, true));
            g.drawText (cap, r.removeFromLeft (24.0f), Justification::centredLeft);
            auto w = r.withSizeKeepingCentre (r.getWidth(), 6.0f);
            g.setColour (Colours::black.withAlpha (0.6f)); g.fillRect (w);
            const float db = Decibels::gainToDecibels (lvl, -60.0f);
            const float fr = jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            g.setColour (lvl > 0.98f ? Theme::danger : Theme::accent);
            g.fillRect (w.withWidth (w.getWidth() * fr));
        };
        bar (meters.removeFromTop (meters.getHeight() * 0.5f), "IN", inLvl);
        bar (meters, "OUT", outLvl);
    }
    g.setColour (Theme::text);
    g.setFont (uiFont (14.0f, true));
    g.drawText (title, getLocalBounds().reduced (14, 8).removeFromTop (22), Justification::centredLeft);
    paintPresetsOverlay (g);
    if (chain != nullptr && chain->size() == 0)
    {
        g.setColour (Theme::dim);
        g.setFont (uiFont (13.0f));
        g.drawFittedText ("No effects yet. Add a VST/VST3 plugin, or use IMPORT FL PROJECT to pull in your FL chain.",
                          getLocalBounds().reduced (24, 60), Justification::centredTop, 3);
    }
}

void ChainComp::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    auto top = r.removeFromTop (24);
    power.setBounds (top.removeFromRight (96));
    top.removeFromRight (4);
    lowLat.setBounds (top.removeFromRight (70));
    r.removeFromTop (4);
    auto sel = r.removeFromTop (26);
    micSel.setBounds (sel.removeFromLeft (64)); sel.removeFromLeft (2);
    soundsSel.setBounds (sel.removeFromLeft (84)); sel.removeFromLeft (6);
    presetsBtn.setBounds (sel.removeFromLeft (84)); sel.removeFromLeft (6);
    closeAllBtn.setBounds (sel.removeFromRight (jmin (130, sel.getWidth())));
    r.removeFromTop (6);
    statusArea = r.removeFromTop (34);
    r.removeFromTop (6);
    auto bottom = r.removeFromBottom (28);
    add.setBounds (bottom.removeFromLeft (bottom.getWidth() / 2 - 3));
    bottom.removeFromLeft (6);
    addFx.setBounds (bottom);
    r.removeFromBottom (6);
    view.setBounds (r);
    const int rowH = 36;
    holder.setSize (r.getWidth() - (rows.size() * rowH > r.getHeight() ? 10 : 0), rows.size() * rowH);
    for (int i = 0; i < rows.size(); ++i) rows[i]->setBounds (0, i * rowH, holder.getWidth(), rowH);
}

void ChainComp::closeWindowsFor (FxSlot* s)
{
    windows.erase (std::remove_if (windows.begin(), windows.end(), [s] (auto& w) { return w->slot.get() == s; }), windows.end());
    closeAllBtn.setEnabled (! windows.empty());
}

void ChainComp::closeAllWindows()
{
    if (! windows.empty()) engine.markDirty();
    windows.clear();
    closeAllBtn.setEnabled (false);
}

void ChainComp::openEditor (int index)
{
    auto s = chain->get (index);
    if (s == nullptr) return;
    // EDIT toggles: clicking it again closes the plugin's window
    for (auto& w : windows) if (w->slot == s) { closeWindowsFor (s.get()); engine.markDirty(); return; }
    if (! s->isLoaded())
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, s->name, "This plugin didn't load:\n" + s->loadError);
        return;
    }
    auto w = std::make_unique<PluginWindow> (s, getTopLevelComponent());
    w->onClose = [this] (PluginWindow* pw)
    {
        engine.markDirty();
        Component::SafePointer<ChainComp> safe (this);
        MessageManager::callAsync ([safe, pw]
        {
            if (safe == nullptr) return;
            auto& ws = safe->windows;
            ws.erase (std::remove_if (ws.begin(), ws.end(), [pw] (auto& x) { return x.get() == pw; }), ws.end());
            safe->closeAllBtn.setEnabled (! ws.empty());
        });
    };
    windows.push_back (std::move (w));
    closeAllBtn.setEnabled (true);
}

void ChainComp::showAddMenu()
{
    if (chain == nullptr) return;
    if (pluginFiles.isEmpty()) pluginFiles = PluginHost::get().findPluginFiles();

    PopupMenu m;
    std::map<String, PopupMenu> byVendor;
    for (int i = 0; i < pluginFiles.size(); ++i)
    {
        File f (pluginFiles[i]);
        auto parent = f.getParentDirectory().getFileName();
        if (parent.equalsIgnoreCase ("VST3") || parent.equalsIgnoreCase ("VstPlugins")) parent = "Other";
        byVendor[parent].addItem (i + 1, f.getFileNameWithoutExtension() + Bridge::menuTag (pluginFiles[i]));
    }
    for (auto& [vendor, sub] : byVendor) m.addSubMenu (vendor, sub);
    m.addSeparator();
    m.addItem (100000, "Browse for a plugin file...");

    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&add), [this] (int r)
    {
        auto addFromPath = [this] (const String& path)
        {
            auto descs = PluginHost::get().describe (path);
            if (descs.isEmpty())
            {
                AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Couldn't load", path + "\n\nNot a 64-bit VST/VST3 plugin, or it failed to open.");
                return;
            }
            auto finish = [this] (const PluginDescription& d)
            {
                String err;
                auto slot = chain->makePluginSlot (d, err);
                chain->add (slot);
                rebuild();
                openEditor (chain->size() - 1);
            };
            if (descs.size() == 1) { finish (descs[0]); return; }
            PopupMenu pick;
            for (int i = 0; i < descs.size(); ++i) pick.addItem (i + 1, descs[i].name);
            pick.showMenuAsync ({}, [descs, finish] (int k) { if (k > 0) finish (descs[k - 1]); });
        };

        if (r == 100000)
        {
            auto fc = std::make_shared<FileChooser> ("Choose a plugin", File ("C:\\Program Files\\Common Files\\VST3"), "*.vst3;*.dll");
            fc->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectDirectories,
                             [fc, addFromPath] (const FileChooser& c) { if (c.getResult() != File()) addFromPath (c.getResult().getFullPathName()); });
        }
        else if (r > 0)
        {
            addFromPath (pluginFiles[r - 1]);
        }
    });
}

//==============================================================================
void PadComp::makeRack()
{
    rack = true;
    auto* p = board.engine.soundboard.find (uid);
    if (p == nullptr) return;
    auto knob = [this] (std::unique_ptr<Slider>& s, double lo, double hi, double v, double def, const String& tip)
    {
        s = std::make_unique<Slider> (Slider::RotaryHorizontalVerticalDrag, Slider::NoTextBox);
        s->setRange (lo, hi, 0.0);
        s->setValue (v, dontSendNotification);
        s->setDoubleClickReturnValue (true, def);
        s->setTooltip (tip);
        s->setPopupDisplayEnabled (true, false, nullptr);
        addAndMakeVisible (*s);
    };
    knob (pan, -1.0, 1.0, p->pan, 0.0, "Pan (double-click to centre)");
    knob (vol, -40.0, 12.0, Decibels::gainToDecibels (p->gain, -60.0f), 0.0, "Volume (double-click for 0 dB)");
    vol->setTextValueSuffix (" dB");
    ControlUi::tag (*vol, "pad." + p->key + ".volume");
    pan->onValueChange = [this]
    {
        if (auto* pp = board.engine.soundboard.find (uid)) { pp->pan = (float) pan->getValue(); board.engine.soundboard.setLiveGain (uid); board.engine.markDirty(); }
    };
    vol->onValueChange = [this]
    {
        if (auto* pp = board.engine.soundboard.find (uid)) { pp->gain = Decibels::decibelsToGain ((float) vol->getValue(), -60.0f); board.engine.soundboard.setLiveGain (uid); board.engine.markDirty(); }
    };
    resized();
}

void PadComp::resized()
{
    if (! rack) return;
    auto r = getLocalBounds().reduced (4, 2);
    ledArea = r.removeFromLeft (18);
    r.removeFromLeft (4);
    if (pan) pan->setBounds (r.removeFromLeft (getHeight() - 2));
    if (vol) vol->setBounds (r.removeFromLeft (getHeight() - 2));
    r.removeFromLeft (4);
    fxArea = r.removeFromLeft (28);
    r.removeFromLeft (6);
    // docked beside the playlist the row is narrow: the channel button takes the free width (tags need room to show)
    const bool narrow = r.getWidth() < 420;
    nameArea = r.removeFromLeft (narrow ? r.getWidth() - 14 : jmin (300, r.getWidth() - 150));
}

// FL channel-rack row: mute LED, pan, volume, mixer insert number, channel name button, hotkey
// playing pads breathe a little (only when animations are on)
static float padPulse()
{
    if (! Animator::get().enabled) return 1.0f;
    return 0.78f + 0.22f * std::sin ((float) (Time::getMillisecondCounter() % 100000u) * 0.0075f);
}

void PadComp::paintRack (Graphics& g)
{
    auto* p = board.engine.soundboard.find (uid);
    if (p == nullptr) return;
    const bool playing = progress >= 0.0, hover = isMouseOver (true), missing = ! p->file.existsAsFile();
    auto row = getLocalBounds().toFloat().reduced (1.0f, 1.0f);
    g.setColour (hover ? Theme::panel2.brighter (0.06f) : Theme::panel2.darker (0.15f));
    g.fillRoundedRectangle (row, 5.0f);

    // mute LED (green = on)
    auto led = ledArea.toFloat().withSizeKeepingCentre (11.0f, 11.0f);
    if (! p->muted)
    {
        g.setColour (Theme::good.withAlpha (0.3f));
        g.fillEllipse (led.expanded (2.5f));
        g.setGradientFill (ColourGradient (Theme::good.brighter (0.5f), led.getX(), led.getY(), Theme::good.darker (0.3f), led.getRight(), led.getBottom(), false));
    }
    else g.setColour (Theme::line.brighter (0.1f));
    g.fillEllipse (led);
    g.setColour (Colours::black.withAlpha (0.6f));
    g.drawEllipse (led, 1.0f);

    // mixer insert number (FX chain if routed through it)
    auto fx = fxArea.toFloat().reduced (1.0f, 5.0f);
    Style::well (g, fx, 4.0f);
    g.setColour (! p->bypassFx ? Theme::accent2 : Theme::dim.withAlpha (0.6f));
    g.setFont (uiFont (11.0f, true));
    g.drawText (! p->bypassFx ? "FX" : "--", fx, Justification::centred);

    // channel button
    auto nb = nameArea.toFloat().reduced (0.0f, 3.0f);
    auto base = p->colour.withSaturation (jmin (0.6f, p->colour.getSaturation()));
    if (base.getBrightness() < 0.3f) base = base.brighter (0.4f);
    if (playing) base = base.brighter (0.35f);
    if (p->muted) base = base.withSaturation (0.0f).darker (0.4f);
    if (playing) Style::glow (g, nb, 4.0f, Theme::accent, 1.2f * padPulse());
    g.setGradientFill (ColourGradient (base.brighter (0.12f), 0.0f, nb.getY(), base.darker (0.35f), 0.0f, nb.getBottom(), false));
    g.fillRoundedRectangle (nb, 4.0f);
    const bool linked = board.highlightFile != File() && p->file == board.highlightFile;
    g.setColour (playing ? Theme::accent : linked ? Theme::accent2 : Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (nb, 4.0f, playing || linked ? 1.6f : 1.0f);
    if (playing)
    {
        auto bar = nb.reduced (3.0f, 2.0f).removeFromBottom (2.0f);
        g.setColour (Theme::accent);
        g.fillRect (bar.withWidth (bar.getWidth() * (float) progress));
    }
    {
        auto m = Rectangle<float> (nb.getRight() + 4.0f, nb.getY() + 1.0f, 5.0f, nb.getHeight() - 2.0f);
        g.setColour (Colours::black.withAlpha (0.6f));
        g.fillRect (m);
        const int cells = 6;
        const float db = Decibels::gainToDecibels (level, -48.0f);
        const int lit = roundToInt (jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f) * cells);
        const float ch = m.getHeight() / cells;
        for (int k = 0; k < cells; ++k)
        {
            const auto col = k == cells - 1 ? Theme::danger : k >= cells - 2 ? Theme::accent2 : Theme::good;
            g.setColour (k < lit ? col : col.withAlpha (0.12f));
            g.fillRect (m.getX() + 1.0f, m.getBottom() - (k + 1) * ch + 0.5f, m.getWidth() - 2.0f, ch - 1.0f);
        }
    }
    g.setColour (missing ? Theme::danger : Theme::text);
    g.setFont (uiFont (12.5f, true));
    g.drawText (missing ? p->name + "  (missing)" : p->name, nb.reduced (8.0f, 0.0f), Justification::centredLeft, true);

    // hotkey + mode tags
    auto rest = getLocalBounds().withLeft (nameArea.getRight() + 10).reduced (0, 4);
    g.setFont (uiFont (11.0f, true));
    if (p->hotkey.isSet()) { g.setColour (Theme::accent2); g.drawText (p->hotkey.toString(), rest.removeFromLeft (110), Justification::centredLeft); }
    String tags;
    if (p->loop) tags << "LOOP  ";
    if (p->mode == Pad::Restart) tags << "RESTART"; else if (p->mode == Pad::Overlap) tags << "OVERLAP"; else if (p->mode == Pad::Hold) tags << "HOLD";
    g.setColour (Theme::dim);
    g.drawText (tags, rest, Justification::centredLeft);
}

//==============================================================================
// Mini waveforms for idle pads: 40 peak buckets per file, read once in the background (only for pads that get drawn).
namespace
{
    class PadWaves
    {
    public:
        static PadWaves& get() { static PadWaves w; return w; }
        static constexpr int buckets = 40;

        // nullptr until it's ready; the first call queues the read
        const float* find (const File& f)
        {
            const ScopedLock sl (lock);
            auto key = f.getFullPathName();
            auto it = cache.find (key);
            if (it != cache.end()) return it->second.empty() ? nullptr : it->second.data();
            cache[key] = {};
            pool.addJob ([this, f, key]
            {
                AudioFormatManager fm;
                fm.registerBasicFormats();
                std::vector<float> peaks ((size_t) buckets, 0.0f);
                if (std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (f)); r != nullptr && r->lengthInSamples > 0)
                {
                    const auto len = jmin (r->lengthInSamples, (int64) (r->sampleRate * 60 * 12));   // first 12 minutes at most
                    const auto step = jmax ((int64) 1, len / buckets);
                    for (int i = 0; i < buckets; ++i)
                    {
                        float lo[2] {}, hi[2] {};
                        r->readMaxLevels ((int64) i * step, step, lo[0], hi[0], lo[1], hi[1]);
                        peaks[(size_t) i] = jmax (std::abs (lo[0]), hi[0], std::abs (lo[1]), hi[1]);
                    }
                    const float mx = *std::max_element (peaks.begin(), peaks.end());
                    if (mx > 0.0f) for (auto& p : peaks) p /= mx;
                }
                else peaks.assign ((size_t) buckets, 0.02f);
                {
                    const ScopedLock sl2 (lock);
                    cache[key] = std::move (peaks);
                }
                ++generation;
            });
            return nullptr;
        }
        std::atomic<int> generation { 0 };
        int requested() { const ScopedLock sl (lock); return (int) cache.size(); }

    private:
        PadWaves() = default;
        ~PadWaves() { pool.removeAllJobs (true, 4000); }
        CriticalSection lock;
        std::map<String, std::vector<float>> cache;
        ThreadPool pool { ThreadPoolOptions{}.withNumberOfThreads (1).withThreadName ("VoxDeck pad waves") };
    };
}

// selftest: the background mini-waveform reader produces a normalised shape for a real file
bool padWavesSelfCheck (const File& f, String& info)
{
    const float* w = PadWaves::get().find (f);
    for (int i = 0; i < 100 && w == nullptr; ++i) { Thread::sleep (50); w = PadWaves::get().find (f); }
    if (w == nullptr) { info = "not ready after 5 s"; return false; }
    float mx = 0.0f, mn = 1.0f;
    for (int i = 0; i < PadWaves::buckets; ++i) { mx = jmax (mx, w[i]); mn = jmin (mn, w[i]); }
    info = "peak " + String (mx, 2) + ", quietest bucket " + String (mn, 2);
    return std::abs (mx - 1.0f) < 0.01f && mn < mx;
}

void PadComp::pushLevel (float peak)
{
    // meter ballistics in dB: quick attack, slow release, so the pad breathes instead of flickering
    const float db = Decibels::gainToDecibels (peak, -60.0f);
    smoothDb += (db - smoothDb) * (db > smoothDb ? 0.55f : 0.10f);
    const float norm = jlimit (0.0f, 1.0f, (smoothDb + 48.0f) / 48.0f);
    std::memmove (vis, vis + 1, sizeof (float) * 15);
    vis[15] = norm;
    level = Decibels::decibelsToGain (smoothDb);
}

String PadComp::getTooltip()
{
    auto t = SettableTooltipClient::getTooltip();
    if (auto* p = board.engine.soundboard.find (uid)) t = t.replace ("\nClick: play", "\n" + padLoudnessText (board.engine.soundboard, *p) + "\nClick: play");
    return t;
}

void PadComp::flash()
{
    if (! Animator::get().enabled) return;
    getProperties().set ("flash", 1.0f);
    repaint();
}

// 2009 hardware drum pad: a rubber pad sitting in a recess, backlit in the pad's colour. A strip on top shows the
// hotkey and mode; the middle shows a mini waveform (idle) or live LED bars of the pad's own output (playing).
void PadComp::paint (Graphics& g)
{
    auto* p = board.engine.soundboard.find (uid);
    if (p == nullptr) return;
    if (rack) { paintRack (g); return; }

    const bool playing = progress >= 0.0;
    const bool missing = ! p->file.existsAsFile();
    const float hov = Animator::get().value (*this, "anHov", isMouseOver() ? 1.0f : 0.0f, 0.25f);
    const float fl = getProperties().contains ("flash") ? Animator::get().value (*this, "flash", 0.0f, 0.10f) : 0.0f;
    const float lv = vis[15];   // smoothed level 0..1
    const float light = jlimit (0.0f, 1.0f, (playing ? 0.42f + 0.5f * lv + 0.05f * padPulse() : 0.0f) + 0.75f * fl + 0.08f * hov);

    auto frame = getLocalBounds().toFloat().reduced (3.0f);
    Style::well (g, frame, 5.0f);                       // the recess
    auto pad = frame.reduced (3.0f);
    const float rad = 4.0f;

    auto tint = p->colour.withSaturation (jlimit (0.35f, 0.8f, p->colour.getSaturation() + 0.15f));
    if (tint.getBrightness() < 0.55f) tint = tint.withBrightness (0.6f);
    const Colour rubber = Theme::tone (Colour (0xff2a2d32));
    auto top = rubber.interpolatedWith (tint, 0.40f + 0.40f * light).brighter (0.06f);
    auto bot = rubber.interpolatedWith (tint.darker (0.8f), 0.32f + 0.35f * light).darker (0.2f);
    if (fl > 0.6f) std::swap (top, bot);   // pressed in for a moment
    g.setGradientFill (ColourGradient (top, 0.0f, pad.getY(), bot, 0.0f, pad.getBottom(), false));
    g.fillRoundedRectangle (pad, rad);
    // backlight shining through the rubber
    if (light > 0.01f)
    {
        g.setGradientFill (ColourGradient (tint.withAlpha (0.55f * light), pad.getCentreX(), pad.getCentreY(),
                                           tint.withAlpha (0.0f), pad.getCentreX() + pad.getWidth() * 0.62f, pad.getCentreY(), true));
        g.fillRoundedRectangle (pad, rad);
    }
    // rubber bevel and edge
    g.setColour (Colours::white.withAlpha (0.10f + 0.06f * hov));
    g.drawHorizontalLine ((int) pad.getY() + 1, pad.getX() + rad, pad.getRight() - rad);
    g.setColour (Colours::black.withAlpha (0.45f));
    g.drawHorizontalLine ((int) pad.getBottom() - 2, pad.getX() + rad, pad.getRight() - rad);
    g.setColour (missing ? Theme::danger.withAlpha (0.85f) : Colours::black.withAlpha (0.85f));
    g.drawRoundedRectangle (pad, rad, missing ? 1.4f : 1.0f);

    // top strip: hotkey + mode
    auto in = pad.reduced (6.0f, 4.0f);
    auto strip = in.removeFromTop (13.0f);
    g.setFont (uiFont (9.5f, true));
    if (p->hotkey.isSet()) { g.setColour (Theme::accent2); g.drawText (p->hotkey.toString(), strip, Justification::centredLeft, true); }
    String tags;
    if (p->bypassFx) tags << "NO FX ";
    if (p->loop) tags << "LOOP ";
    if (p->mode == Pad::Restart) tags << "RE"; else if (p->mode == Pad::Overlap) tags << "OVR"; else if (p->mode == Pad::Hold) tags << "HOLD";
    g.setColour (Colours::white.withAlpha (0.5f));
    g.drawText (tags.trim(), strip, Justification::centredRight, true);

    // name at the bottom
    const float nameH = jlimit (16.0f, 32.0f, pad.getHeight() * 0.3f);
    auto nameRect = in.removeFromBottom (nameH);
    const auto label = missing ? p->name + " (missing)" : p->name;
    g.setFont (uiFont (jlimit (10.5f, 13.0f, getWidth() / 11.0f), true));
    g.setColour (Colours::black.withAlpha (0.6f));
    g.drawFittedText (label, nameRect.toNearestInt().translated (0, 1), Justification::centred, 2, 0.8f);
    g.setColour (missing ? Theme::danger : Theme::text);
    g.drawFittedText (label, nameRect.toNearestInt(), Justification::centred, 2, 0.8f);

    // middle: visualizer
    auto viz = in.reduced (0.0f, 3.0f);
    if (viz.getHeight() > 8.0f)
    {
        if (playing)
        {
            // 16 soft bars scrolling the smoothed level, brighter towards the newest
            const int n = 16;
            const float bw = viz.getWidth() / n;
            const auto barCol = tint.brighter (1.0f).interpolatedWith (Colours::white, 0.35f);
            // a soft underglow behind the bars, following the level
            g.setGradientFill (ColourGradient (tint.brighter (0.6f).withAlpha (0.30f * vis[15]), viz.getCentreX(), viz.getBottom(),
                                               tint.withAlpha (0.0f), viz.getCentreX(), viz.getY() - viz.getHeight() * 0.3f, false));
            g.fillRect (viz);
            for (int i = 0; i < n; ++i)
            {
                const float v = vis[i];
                const float h = jmax (2.0f, v * viz.getHeight());
                auto bar = Rectangle<float> (viz.getX() + i * bw + bw * 0.18f, viz.getBottom() - h, bw * 0.64f, h);
                const float age = (float) i / (float) (n - 1);   // 0 oldest .. 1 newest
                g.setGradientFill (ColourGradient (barCol.withAlpha (0.55f + 0.45f * age), 0.0f, bar.getY(),
                                                   barCol.withAlpha (0.15f + 0.30f * age), 0.0f, bar.getBottom(), false));
                g.fillRoundedRectangle (bar, jmin (1.5f, bw * 0.3f));
                if (v > 0.8f) { g.setColour (Theme::accent2.withAlpha (0.9f * age)); g.fillRect (bar.withHeight (1.5f)); }   // hot tops go amber
            }
        }        else if (! missing)
        {
            if (auto* w = PadWaves::get().find (p->file))
            {
                const int n = PadWaves::buckets;
                const float bw = viz.getWidth() / n, mid = viz.getCentreY();
                g.setColour (Colours::white.withAlpha (0.16f + 0.08f * hov));
                for (int i = 0; i < n; ++i)
                {
                    const float h = jmax (1.0f, w[i] * viz.getHeight() * 0.5f);
                    g.fillRect (viz.getX() + i * bw + 0.5f, mid - h, jmax (1.0f, bw - 1.0f), h * 2.0f);
                }
            }
        }
    }

    if (playing)
    {
        // progress: a lit line running around the pad's edge, clockwise from the top centre
        auto er = pad.reduced (1.5f);
        Path outline; outline.addRoundedRectangle (er, rad);
        const float len = outline.getLength();
        const float upTo = jlimit (0.0f, 1.0f, (float) progress) * len;
        const float from = er.getWidth() * 0.5f - rad;   // JUCE's rounded rect path starts just after the top-left corner
        Path sweep;
        const int steps = jmax (8, (int) (upTo / 4.0f));
        for (int i = 0; i <= steps; ++i)
        {
            const auto pt = outline.getPointAlongPath (std::fmod (from + (float) i / (float) steps * upTo, len));
            if (i == 0) sweep.startNewSubPath (pt); else sweep.lineTo (pt);
        }
        g.setColour (tint.brighter (1.0f).withAlpha (0.35f));
        g.strokePath (sweep, PathStrokeType (4.0f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (tint.brighter (1.2f).interpolatedWith (Colours::white, 0.5f));
        g.strokePath (sweep, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
    }
    if (fl > 0.02f)
    {
        // trigger ripple: a ring that grows from the centre and fades
        const float t = 1.0f - fl;
        const float rr = (0.15f + 0.85f * t) * jmax (pad.getWidth(), pad.getHeight()) * 0.6f;
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (pad.toNearestInt());
        g.setColour (tint.brighter (0.9f).withAlpha (0.55f * fl));
        g.drawEllipse (Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (pad.getCentre()), 2.0f + 3.0f * fl);
    }

    // volume: a quiet strip on hover / after a wheel change, with the dB value
    const float db = Decibels::gainToDecibels (p->gain, -60.0f);
    const bool showVol = volumeShownUntil != 0 || (isMouseOver() && std::abs (db) > 0.5f);
    if (showVol)
    {
        auto vr = pad.reduced (6.0f).removeFromBottom (3.0f);
        const float pos = jlimit (0.0f, 1.0f, (db + 40.0f) / 52.0f);
        g.setColour (Colours::black.withAlpha (0.5f));
        g.fillRect (vr);
        g.setColour (db > 0.5f ? Theme::accent2 : Theme::text.withAlpha (0.85f));
        g.fillRect (vr.withWidth (vr.getWidth() * pos));
        if (volumeShownUntil != 0)
        {
            auto tag = pad.reduced (5.0f).removeFromTop (16.0f).removeFromRight (54.0f);
            g.setColour (Colours::black.withAlpha (0.75f));
            g.fillRoundedRectangle (tag, 2.5f);
            g.setColour (Theme::text);
            g.setFont (uiFont (11.0f, true));
            g.drawText ((db > 0 ? "+" : "") + String (roundToInt (db)) + " dB", tag, Justification::centred);
        }
    }
}

void PadComp::mouseDown (const MouseEvent& e)
{
    dragged = false;
    if (e.mods.isPopupMenu()) { board.padMenu (uid); return; }
    auto* p = board.engine.soundboard.find (uid);
    if (p == nullptr) return;
    if (rack && ledArea.contains (e.getPosition()))
    {
        p->muted = ! p->muted;          // FL mute LED
        if (p->muted) board.engine.soundboard.release (uid);
        board.engine.markDirty();
        repaint();
        return;
    }
    if (board.onPadSelected) board.onPadSelected (uid);   // selection link: playlist clips light up, the Play Area can follow
    // pads play on press; rack rows play on release so a drag to the playlist doesn't fire them (Hold always plays on press)
    if (! rack || p->mode == Pad::Hold)
    {
        board.engine.soundboard.trigger (uid, e.mods.isAltDown() ? 0.5f : 1.0f);   // Alt+click = quieter take
        board.tick();
    }
}

void PadComp::mouseDrag (const MouseEvent& e)
{
    if (dragged || e.mods.isPopupMenu() || e.getDistanceFromDragStart() < 8) return;
    if (rack && ledArea.contains (e.getMouseDownPosition())) return;
    if (auto* dc = DragAndDropContainer::findParentDragContainerFor (this))
    {
        dragged = true;
        Image img (Image::ARGB, 160, 26, true);
        {
            Graphics g (img);
            g.setColour (Theme::accent.withAlpha (0.85f));
            g.fillRoundedRectangle (0, 0, 160, 26, 5.0f);
            g.setColour (Theme::ink);
            g.setFont (uiFont (12.0f, true));
            if (auto* p = board.engine.soundboard.find (uid)) g.drawText (p->name, 6, 0, 150, 26, Justification::centredLeft, true);
        }
        dc->startDragging ("pad:" + String (uid), this, ScaledImage (img), true);
    }
}

void PadComp::mouseUp (const MouseEvent& e)
{
    if (e.mods.isPopupMenu() || dragged) { dragged = false; return; }
    if (auto* p = board.engine.soundboard.find (uid))
    {
        if (p->mode == Pad::Hold) board.engine.soundboard.release (uid);
        else if (rack && ! ledArea.contains (e.getMouseDownPosition()))
        {
            board.engine.soundboard.trigger (uid, e.mods.isAltDown() ? 0.5f : 1.0f);
            board.tick();
        }
    }
}

void PadComp::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    // Ctrl+wheel always sets the pad's volume; a plain wheel does too while the pad is playing
    // (turn a loud sound down live). Otherwise the wheel scrolls the board as usual.
    auto* p = board.engine.soundboard.find (uid);
    const bool adjust = p != nullptr && (e.mods.isCtrlDown() || progress >= 0.0);
    if (! adjust || std::abs (w.deltaY) < 1.0e-4f) { Component::mouseWheelMove (e, w); return; }

    const float stepDb = w.deltaY > 0 ? 1.0f : -1.0f;
    const float db = jlimit (-40.0f, 12.0f, std::round (Decibels::gainToDecibels (p->gain, -60.0f)) + stepDb);
    p->gain = Decibels::decibelsToGain (db, -60.0f);
    board.engine.soundboard.setLiveGain (uid);
    board.engine.markDirty();
    volumeShownUntil = Time::getMillisecondCounter() + 1400;
    repaint();
}

//==============================================================================
BoardComp::BoardComp (Engine& e) : engine (e)
{
    search.setTextToShowWhenEmpty ("Search sounds...", Theme::dim);
    search.onTextChange = [this] { rebuild(); };
    search.setFont (uiFont (14.0f));
    addAndMakeVisible (search);
    group.onChange = [this] { rebuild(); };
    addAndMakeVisible (group);
    size.setSliderStyle (Slider::LinearHorizontal);
    size.setRange (90.0, 240.0, 1.0);
    size.setValue (132.0);
    size.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
    size.setTooltip ("Pad size");
    size.onValueChange = [this] { relayout(); };
    addAndMakeVisible (size);
    stopAll.setVisible (false);   // STOP ALL lives on the mixer (HARDWARE OUT / folded mixer bar), not twice
    addBtn.onClick = [this]
    {
        chooser = std::make_unique<FileChooser> ("Add sounds", File::getSpecialLocation (File::userHomeDirectory).getChildFile ("Downloads"),
                                                 "*.mp3;*.wav;*.ogg;*.flac;*.m4a;*.aif;*.aiff;*.wma");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
                              [this] (const FileChooser& c)
                              {
                                  StringArray paths;
                                  for (auto& f : c.getResults()) paths.add (f.getFullPathName());
                                  addFiles (paths);
                              });
    };
    addAndMakeVisible (addBtn);
    count.setColour (Label::textColourId, Theme::dim);
    count.setFont (uiFont (12.0f));
    addAndMakeVisible (count);
    view.setViewedComponent (&grid, false);
    view.setScrollBarsShown (true, false);
    view.setScrollBarThickness (10);
    addAndMakeVisible (view);

    for (auto* b : { &rackBtn, &padsBtn })
    {
        b->getProperties().set ("tab", true);
        b->setColour (TextButton::buttonOnColourId, Theme::accent);
        addAndMakeVisible (b);
    }
    // PAD LOUDNESS NORMALIZE
    normBtn.setClickingTogglesState (true);
    normBtn.setToggleState (engine.soundboard.normOn.load(), dontSendNotification);
    normBtn.setColour (TextButton::buttonOnColourId, Theme::accent);
    normBtn.setTooltip ("# NORMALIZE\nEvens out the pads: each file is analysed once in the background (LUFS + true peak) and gets a gain toward the target, on top of its own volume. Never clips. Right-click a pad > Exclude from normalize for sounds that should stay loud.");
    normBtn.onClick = [this]
    {
        engine.soundboard.normOn = normBtn.getToggleState();
        engine.soundboard.refreshNormalize();
        engine.markDirty();
        updateNormBar (true);
    };
    normTargetBtn.setTooltip ("Target loudness for pads (-18 LUFS is a good default; Discord voices sit around -20 to -16).");
    normTargetBtn.onClick = [this]
    {
        PopupMenu m;
        m.addSectionHeader ("Normalize pads to...");
        const float cur = engine.soundboard.normTargetLufs.load();
        const std::pair<int, const char*> opts[] = { { -23, "-23 LUFS  (EBU broadcast, quiet)" }, { -20, "-20 LUFS" }, { -18, "-18 LUFS  (default)" }, { -16, "-16 LUFS  (as loud as a levelled voice)" },
                                                     { -14, "-14 LUFS  (streaming loud)" }, { -12, "-12 LUFS  (very loud)" } };
        for (auto& o : opts) m.addItem (100 - o.first, o.second, true, std::abs (cur - (float) o.first) < 0.05f);
        m.addSeparator();
        m.addItem (1, "Custom...");
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&normTargetBtn), [this] (int r)
        {
            if (r == 0) return;
            auto apply = [this] (double v)
            {
                engine.soundboard.normTargetLufs = (float) jlimit (-40.0, -6.0, v);
                engine.soundboard.refreshNormalize();
                engine.markDirty();
                updateNormBar (true);
            };
            if (r == 1)
            {
                auto* aw = new AlertWindow ("Normalize target", "Target loudness for pads, in LUFS (-40 to -6)", MessageBoxIconType::NoIcon);
                aw->addTextEditor ("v", String (engine.soundboard.normTargetLufs.load(), 1));
                aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
                aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                aw->enterModalState (true, ModalCallbackFunction::create ([aw, apply] (int res) { if (res == 1) apply (aw->getTextEditorContents ("v").getDoubleValue()); }), true);
            }
            else apply (100 - r);
        });
    };
    normInfo.setFont (uiFont (11.5f));
    normInfo.setColour (Label::textColourId, Theme::dim);
    normInfo.setMinimumHorizontalScale (0.7f);
    addAndMakeVisible (normBtn); addAndMakeVisible (normTargetBtn); addAndMakeVisible (normInfo);
    updateNormBar (true);
    rackBtn.setTooltip ("Channel rack rows, like FL (mute LED, pan, volume, name)");
    padsBtn.setTooltip ("Big pad grid");
    rackBtn.onClick = [this] { setRackView (true); };
    padsBtn.onClick = [this] { setRackView (false); };
    rackBtn.setToggleState (rackView, dontSendNotification);
    padsBtn.setToggleState (! rackView, dontSendNotification);
    size.setVisible (! rackView);

    // workspace keys, top right: where the rack sits next to the playlist, or bringing the playlist back
    plKey.setTooltip ("Show the playlist next to the rack (ARRANGE / F5)");
    swapKey.setTooltip ("Swap sides: the rack goes to the other side of the playlist");
    stackKey.setTooltip ("Stack the rack above / below the playlist, or put them side by side again");
    hideKey.setTooltip ("Hide the channel rack (BOARD / F6, or the RACK key on the playlist, brings it back)");
    plKey.onClick = [this] { if (onShowPlaylist) onShowPlaylist(); };
    swapKey.onClick = [this] { if (onSwapSide) onSwapSide(); };
    stackKey.onClick = [this] { if (onToggleStack) onToggleStack(); };
    hideKey.onClick = [this] { if (onHide) onHide(); };
    for (auto* k : { &plKey, &swapKey, &stackKey, &hideKey }) { k->setWantsKeyboardFocus (false); addAndMakeVisible (k); }
    setDockState (true, false);
}

void BoardComp::setDockState (bool playlistShown, bool stacked)
{
    dockWithPlaylist = playlistShown;
    plKey.setVisible (! playlistShown);
    swapKey.setVisible (playlistShown);
    stackKey.setVisible (playlistShown);
    swapKey.icon = stacked ? (int) IconKey::SwapV : (int) IconKey::Swap;
    stackKey.icon = stacked ? (int) IconKey::StackCols : (int) IconKey::StackRows;   // the key shows what it will do
    stackKey.setTooltip (stacked ? "Put the rack beside the playlist again" : "Stack the rack below the playlist (keeps the playlist full width)");
    swapKey.setTooltip (stacked ? "Swap: the rack goes above / below the playlist" : "Swap sides: the rack goes to the other side of the playlist");
    // first key of the group joins the next ones like the tool strip
    plKey.setConnectedEdges (Button::ConnectedOnRight);
    swapKey.setConnectedEdges (Button::ConnectedOnRight);
    stackKey.setConnectedEdges (Button::ConnectedOnLeft | Button::ConnectedOnRight);
    hideKey.setConnectedEdges (Button::ConnectedOnLeft);
    repaint();
    resized();
}

void BoardComp::setRackView (bool r)
{
    rackView = r;
    rackBtn.setToggleState (r, dontSendNotification);
    padsBtn.setToggleState (! r, dontSendNotification);
    size.setVisible (! r);
    rebuild();
}

void BoardComp::addFiles (const StringArray& paths)
{
    // A sound that already has a channel isn't added again: dragging a rack row, a playlist clip or a browser
    // entry back onto the rack used to make a second (third...) copy of the same pad. The existing one lights up.
    StringArray already;
    File lastExisting;
    int added = 0;
    for (auto& path : paths)
    {
        File f (path);
        if (! engine.soundboard.formats.findFormatForFileExtension (f.getFileExtension())) continue;
        if (auto* existing = engine.soundboard.findByFile (f))
        {
            already.addIfNotAlreadyThere (existing->name);
            lastExisting = existing->file;
            continue;
        }
        Pad p;
        p.name = f.getFileNameWithoutExtension();
        p.file = f;
        p.group = group.getSelectedId() > 3 ? group.getText() : String();
        engine.soundboard.addPad (p);
        ++added;
    }
    rebuild();
    lastSkipped = already;
    if (! already.isEmpty())
    {
        setHighlightFile (lastExisting);
        const String names = already.size() == 1 ? already[0] : String (already.size()) + " sounds";
        if (ControlUi::toast) ControlUi::toast ((added > 0 ? "Added " + String (added) + ", skipped " : String ("Already in the rack: ")) + names, 0);
    }
}

void BoardComp::filesDropped (const StringArray& files, int, int) { addFiles (files); }

bool BoardComp::isInterestedInDragSource (const SourceDetails& d)
{
    const auto s = d.description.toString();
    return s.startsWith ("file:") || s.startsWith ("clip:");
}

void BoardComp::itemDropped (const SourceDetails& d)
{
    dropHot = false;
    const auto s = d.description.toString();
    const auto path = s.startsWith ("clip:") ? s.fromFirstOccurrenceOf ("|", false, false) : s.fromFirstOccurrenceOf ("file:", false, false);
    if (File (path).existsAsFile()) addFiles ({ path });
    repaint();
}

void BoardComp::paintOverChildren (Graphics& g)
{
    if (! dropHot) return;
    g.setColour (Theme::accent.withAlpha (0.12f));
    g.fillRect (getLocalBounds());
    g.setColour (Theme::accent);
    g.drawRect (getLocalBounds(), 2);
}

void BoardComp::rebuild()
{
    // group list
    StringArray groups;
    for (auto& p : engine.soundboard.pads) if (p.group.isNotEmpty()) groups.addIfNotAlreadyThere (p.group);
    groups.sortNatural();
    const auto current = group.getText();
    group.clear (dontSendNotification);
    group.addItem ("All sounds", 1);
    group.addItem ("Playing", 2);
    group.addItem ("With hotkeys", 3);
    for (int i = 0; i < groups.size(); ++i) group.addItem (groups[i], 10 + i);
    int sel = 1;
    for (int i = 0; i < group.getNumItems(); ++i) if (group.getItemText (i) == current) sel = group.getItemId (i);
    group.setSelectedId (sel, dontSendNotification);

    const auto q = search.getText().trim();
    const int gid = group.getSelectedId();
    pads.clear();
    engine.soundboard.getPlaying (playing);
    for (auto& p : engine.soundboard.pads)
    {
        if (q.isNotEmpty() && ! p.name.containsIgnoreCase (q)) continue;
        if (gid == 2 && playing.count (p.uid) == 0) continue;
        if (gid == 3 && ! p.hotkey.isSet()) continue;
        if (gid >= 10 && p.group != group.getText()) continue;
        auto* pc = pads.add (new PadComp (*this, p.uid));
        pc->setTooltip (p.file.getFullPathName() + "\nClick: play   Alt+click: play at half volume   Right-click: hotkey, volume, mode...\n"
                        "Ctrl+wheel: volume (plain wheel works too while it's playing)   Drag: onto the playlist");
        if (rackView) pc->makeRack();
        grid.addAndMakeVisible (pc);
    }
    relayout();
}

void BoardComp::relayout()
{
    if (rackView)
    {
        const int rowH = 30, avail = view.getWidth() - 12;
        for (int i = 0; i < pads.size(); ++i) pads[i]->setBounds (0, i * (rowH + 2), jmax (1, avail), rowH);
        grid.setSize (jmax (1, avail), jmax (1, pads.size() * (rowH + 2)));
        return;
    }
    const int gap = 6;
    const int w = (int) size.getValue();
    const int h = (int) (w * 0.58);
    const int avail = view.getWidth() - 12;
    const int cols = jmax (1, (avail + gap) / (w + gap));
    const int pw = (avail - (cols - 1) * gap) / cols;
    for (int i = 0; i < pads.size(); ++i)
        pads[i]->setBounds ((i % cols) * (pw + gap), (i / cols) * (h + gap), pw, h);
    grid.setSize (jmax (1, avail), jmax (1, ((pads.size() + cols - 1) / cols) * (h + gap)));
}

String BoardComp::getFilterGroup() const
{
    const int id = group.getSelectedId();
    if (id <= 1) return {};
    if (id == 2) return "@playing";
    if (id == 3) return "@hotkeys";
    return group.getText();
}

void BoardComp::setFilterGroup (const String& g)
{
    int id = 1;
    if (g == "@playing") id = 2;
    else if (g == "@hotkeys") id = 3;
    else if (g.isNotEmpty())
        for (int i = 0; i < group.getNumItems(); ++i) if (group.getItemText (i) == g) id = group.getItemId (i);
    if (group.getSelectedId() == id) return;
    group.setSelectedId (id, dontSendNotification);
    rebuild();
}

void BoardComp::updateNormBar (bool force)
{
    auto& sb = engine.soundboard;
    if (normBtn.getToggleState() != sb.normOn.load()) normBtn.setToggleState (sb.normOn.load(), dontSendNotification);
    const auto tt = String (sb.normTargetLufs.load(), 0) + " LUFS";
    if (normTargetBtn.getButtonText() != tt) normTargetBtn.setButtonText (tt);
    const int gen = sb.normalizer.generation.load();
    if (! force && gen == normSeenGen && (++normTick % 10) != 0) return;
    normSeenGen = gen;
    int done = 0, total = 0;
    sb.normalizer.progress (done, total);
    int excluded = 0;
    for (auto& p : sb.pads) if (p.excludeNorm) ++excluded;
    String t;
    if (total == 0) t = sb.normOn.load() ? "no sounds to analyse" : "";
    else if (! sb.normOn.load() && done == 0) t = "off";
    else t = "analysed " + String (done) + "/" + String (total) + (excluded > 0 ? "   (" + String (excluded) + " excluded)" : String());
    const bool busy = sb.normOn.load() && sb.normalizer.busy();
    normInfo.setColour (Label::textColourId, busy ? Theme::accent : Theme::dim);
    if (normInfo.getText() != t) normInfo.setText (t, dontSendNotification);
}

void BoardComp::demoPlaying()
{
    Random rnd (3);
    int k = 0;
    for (auto* pc : pads)
    {
        if (k == 1 || k == 4 || k == 6)
        {
            pc->progress = 0.25 + 0.2 * k / 6.0;
            float s = 0.5f;
            for (auto& v : pc->vis) { s = jlimit (0.1f, 0.95f, s + (rnd.nextFloat() - 0.45f) * 0.25f); v = s; }
            pc->level = 0.5f;
        }
        if (++k > 8) break;
        pc->repaint();
    }
}

void BoardComp::tick()
{
    engine.soundboard.getPlaying (playing);
    engine.soundboard.getLevels (levels);
    const auto now = Time::getMillisecondCounter();
    // idle-pad mini waveforms arrive from a background thread: repaint the grid now and then while they do
    if (const int gen = PadWaves::get().generation.load(); gen != waveGen && ! rackView && now - lastWaveRepaint > 400)
    {
        waveGen = gen;
        lastWaveRepaint = now;
        grid.repaint();
    }
    for (auto* pc : pads)
    {
        auto it = playing.find (pc->uid);
        const double np = it == playing.end() ? -1.0 : it->second;
        if (np >= 0.0 && pc->progress < 0.0) pc->flash();   // started (click or hotkey): backlight flash
        if (std::abs (np - pc->progress) > 0.002 || (np < 0) != (pc->progress < 0))
        {
            pc->progress = np;
            pc->repaint();
        }
        auto lv = levels.find (pc->uid);
        if (lv != levels.end() || pc->level > 0.002f)
        {
            pc->pushLevel (lv != levels.end() ? lv->second : 0.0f);
            if (pc->isShowing() || MainComponent::headless) pc->repaint();
        }
        if (pc->volumeShownUntil != 0 && now > pc->volumeShownUntil)
        {
            pc->volumeShownUntil = 0;   // hide the dB bar
            pc->repaint();
        }
    }
    count.setText (String ((int) engine.soundboard.pads.size()) + " sounds  |  " + String ((int) playing.size()) + " playing", dontSendNotification);
    updateNormBar();
}

void BoardComp::paint (Graphics& g)
{
    Style::surface (g, panelRect (*this), 14.0f);
    if (engine.soundboard.pads.empty())
    {
        g.setColour (Theme::dim);
        g.setFont (uiFont (14.0f));
        g.drawFittedText ("Drag audio files here, click + ADD SOUNDS, or IMPORT FL PROJECT to bring in every sound from your FL project.",
                          getLocalBounds().reduced (40, 90), Justification::centredTop, 3);
    }
}

void BoardComp::resized()
{
    auto r = getLocalBounds().reduced (10, 8);
    auto top = r.removeFromTop (30);
    const bool narrow = getWidth() < 900, tight = getWidth() < 400;
    // workspace keys at the far right (same size as the playlist's), then + ADD SOUNDS
    {
        auto keys = top.reduced (0, 2);
        const int kw = 24;
        hideKey.setBounds (keys.removeFromRight (kw));
        if (dockWithPlaylist) { stackKey.setBounds (keys.removeFromRight (kw)); swapKey.setBounds (keys.removeFromRight (kw)); }
        else plKey.setBounds (keys.removeFromRight (kw));
        top.removeFromRight (kw * (dockWithPlaylist ? 3 : 2) + 8);
    }
    rackBtn.setBounds (top.removeFromLeft (tight ? 50 : 64)); top.removeFromLeft (2);
    padsBtn.setBounds (top.removeFromLeft (tight ? 50 : 64)); top.removeFromLeft (tight ? 6 : 10);
    addBtn.setButtonText (tight ? "+ ADD" : "+ ADD SOUNDS");
    addBtn.setBounds (top.removeFromRight (tight ? 62 : narrow ? 96 : 120)); top.removeFromRight (8);
    if (size.isVisible()) { size.setBounds (top.removeFromRight (80)); top.removeFromRight (8); }
    count.setVisible (! narrow);
    if (! narrow) { count.setBounds (top.removeFromRight (150)); top.removeFromRight (6); }
    // docked narrow: search and group only when there's real room for them
    group.setVisible (top.getWidth() >= 230);
    search.setVisible (top.getWidth() >= 96);
    if (group.isVisible()) { group.setBounds (top.removeFromRight (narrow ? 120 : 150)); top.removeFromRight (6); }
    search.setBounds (top);
    r.removeFromTop (4);
    {
        auto nb = r.removeFromTop (24);   // NORMALIZE row
        normBtn.setBounds (nb.removeFromLeft (100)); nb.removeFromLeft (4);
        normTargetBtn.setBounds (nb.removeFromLeft (84)); nb.removeFromLeft (10);
        normInfo.setVisible (nb.getWidth() >= 80);
        normInfo.setBounds (nb);
    }
    r.removeFromTop (6);
    view.setBounds (r);
    relayout();
}

void PadComp::syncFromEngine()
{
    auto* p = board.engine.soundboard.find (uid);
    if (p == nullptr) return;
    if (vol != nullptr && ! vol->isMouseButtonDown()) vol->setValue (Decibels::gainToDecibels (p->gain, -60.0f), dontSendNotification);
    if (pan != nullptr && ! pan->isMouseButtonDown()) pan->setValue (p->pan, dontSendNotification);
    repaint();
}

void BoardComp::syncPads() { for (auto* p : pads) p->syncFromEngine(); }

void BoardComp::padMenu (int uid)
{
    auto* p = engine.soundboard.find (uid);
    if (p == nullptr) return;
    PopupMenu m, mode, vol, col;
    m.addSectionHeader (p->name);
    m.addItem (2, p->hotkey.isSet() ? "Change hotkey (" + p->hotkey.toString() + ")..." : "Set hotkey...");
    m.addItem (3, "Clear hotkey", p->hotkey.isSet());
    mode.addItem (10, "Toggle (click again to stop)", true, p->mode == Pad::Toggle);
    mode.addItem (11, "Restart from the top", true, p->mode == Pad::Restart);
    mode.addItem (12, "Overlap (stack copies)", true, p->mode == Pad::Overlap);
    mode.addItem (13, "Hold (plays while held)", true, p->mode == Pad::Hold);
    m.addSubMenu ("Play mode", mode);
    const float dbs[] = { -24, -18, -12, -9, -6, -3, 0, 3, 6, 9, 12 };
    const float cur = Decibels::gainToDecibels (p->gain, -60.0f);
    for (int i = 0; i < 11; ++i) vol.addItem (20 + i, (dbs[i] > 0 ? "+" : "") + String ((int) dbs[i]) + " dB", true, std::abs (cur - dbs[i]) < 1.5f);
    m.addSubMenu ("Volume (now " + String (cur, 1) + " dB)", vol);
    m.addItem (40, "Bypass Sounds FX", true, p->bypassFx);
    m.addItem (90, "Exclude from normalize  (keeps its own loudness)", true, p->excludeNorm);
    m.addItem (91, padLoudnessText (engine.soundboard, *p), false);
    m.addItem (41, "Loop", true, p->loop);
    const uint32 palette[] = { 0xff3a4252, 0xffc53030, 0xffdd6b20, 0xffd69e2e, 0xff38a169, 0xff319795, 0xff3182ce, 0xff5a67d8, 0xff805ad5, 0xffd53f8c };
    const char* pnames[] = { "Slate", "Red", "Orange", "Yellow", "Green", "Teal", "Blue", "Indigo", "Purple", "Pink" };
    for (int i = 0; i < 10; ++i) col.addColouredItem (50 + i, pnames[i], Colour (palette[i]), true, p->colour == Colour (palette[i]));
    m.addSubMenu ("Colour", col);
    m.addItem (75, "Open in Play Area (pitch, reverse, FX...)", p->file.existsAsFile());
    m.addItem (76, "Add to the playlist at the playhead", p->file.existsAsFile() && onAddToPlaylist != nullptr);
    m.addItem (77, "Vocode to this  (VX Vocode on MIC)", p->file.existsAsFile() && onVocode != nullptr);
    m.addSeparator();
    m.addItem (60, "Rename...");
    m.addItem (61, "Move to group...");
    m.addSeparator();
    m.addItem (70, "Locate file...");
    m.addItem (71, "Show in Explorer", p->file.existsAsFile());
    {
        const String pid = "pad." + p->key;
        m.addSeparator();
        m.addItem (90, "Learn MIDI: play this pad");
        if (auto* mb = engine.midi.bindingFor (pid + ".play")) m.addItem (91, "Forget MIDI  (" + engine.midi.describe (*mb) + ")");
        m.addItem (92, "Learn MIDI: this pad's volume");
        if (auto* mb = engine.midi.bindingFor (pid + ".volume")) m.addItem (93, "Forget MIDI  (" + engine.midi.describe (*mb) + ")");
    }
    m.addItem (80, "Remove pad");

    m.showMenuAsync ({}, [this, uid, dbs, palette] (int r)
    {
        auto* p = engine.soundboard.find (uid);
        if (p == nullptr || r == 0) return;
        auto changed = [this] { engine.markDirty(); if (engine.soundboard.onChange) engine.soundboard.onChange(); rebuild(); };
        if (r == 2)
        {
            count.setText ("Press a key or combo for \"" + p->name + "\" (Esc cancels)...", dontSendNotification);
            engine.hotkeys.capture ([this, uid, changed] (Hotkey k)
            {
                if (auto* pad = engine.soundboard.find (uid))
                {
                    if (k.isSet())
                    {
                        for (auto& other : engine.soundboard.pads) if (other.hotkey == k) other.hotkey = {};
                        if (engine.micMuteKey == k) engine.micMuteKey = {};
                        if (engine.stopAllKey == k) engine.stopAllKey = {};
                        for (auto* other : { &engine.pttKey, &engine.ptmKey, &engine.panicKey }) if (*other == k) *other = {};
                        engine.stealHotkey (k);   // also the CLIP THAT key and scene keys
                        pad->hotkey = k;
                    }
                    changed();
                }
            });
        }
        else if (r == 3) { p->hotkey = {}; changed(); }
        else if (r >= 10 && r <= 13) { p->mode = r - 10; changed(); }
        else if (r >= 20 && r <= 30) { p->gain = Decibels::decibelsToGain (dbs[r - 20]); changed(); }
        else if (r == 40) { p->bypassFx = ! p->bypassFx; changed(); }
        else if (r == 90) { p->excludeNorm = ! p->excludeNorm; engine.soundboard.refreshNormalize(); engine.soundboard.setLiveGain (uid); changed(); }
        else if (r == 41) { p->loop = ! p->loop; changed(); }
        else if (r >= 50 && r < 60) { p->colour = Colour (palette[r - 50]); changed(); }
        else if (r == 60 || r == 61)
        {
            auto* aw = new AlertWindow (r == 60 ? "Rename sound" : "Move to group", "", MessageBoxIconType::NoIcon);
            aw->addTextEditor ("t", r == 60 ? p->name : p->group);
            aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
            aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
            aw->enterModalState (true, ModalCallbackFunction::create ([this, aw, uid, r, changed] (int res)
            {
                if (res == 1)
                    if (auto* pad = engine.soundboard.find (uid))
                    {
                        if (r == 60) pad->name = aw->getTextEditorContents ("t").trim();
                        else pad->group = aw->getTextEditorContents ("t").trim();
                        changed();
                    }
            }), true);
        }
        else if (r == 70)
        {
            chooser = std::make_unique<FileChooser> ("Locate " + p->name, p->file.getParentDirectory(), "*.mp3;*.wav;*.ogg;*.flac;*.m4a;*.aif;*.aiff;*.wma");
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this, uid, changed] (const FileChooser& c)
            {
                if (c.getResult() == File()) return;
                if (auto* pad = engine.soundboard.find (uid)) { pad->file = c.getResult(); if (pad->group == "Missing") pad->group = {}; engine.soundboard.markNormalizeDirty(); changed(); }
            });
        }
        else if (r == 71) p->file.revealToUser();
        else if (r == 75) { if (onOpenInPlayArea) onOpenInPlayArea (uid); }
        else if (r == 77) { if (onVocode) onVocode (p->file); }
        else if (r == 76) { if (onAddToPlaylist) onAddToPlaylist (uid); }
        else if (r >= 90 && r <= 93)
        {
            const String pid = "pad." + p->key;
            if (r == 90) ControlUi::startLearn (engine, pid + ".play");
            else if (r == 91) ControlUi::forget (engine, pid + ".play");
            else if (r == 92) ControlUi::startLearn (engine, pid + ".volume");
            else ControlUi::forget (engine, pid + ".volume");
        }
        else if (r == 80) { engine.soundboard.removePad (uid); rebuild(); }
    });
}

//==============================================================================
static const String kRunKey ("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\VoxDeck");
static bool startsWithWindows() { return WindowsRegistry::valueExists (kRunKey); }
static void setStartsWithWindows (bool on)
{
    if (on) WindowsRegistry::setValue (kRunKey, "\"" + File::getSpecialLocation (File::currentExecutableFile).getFullPathName() + "\" --minimized");
    else WindowsRegistry::deleteValue (kRunKey);
}

SettingsComp::SettingsComp (Engine& e) : engine (e)
{
    micMute = engine.micMuteKey; stopAll = engine.stopAllKey; ptt = engine.pttKey; ptm = engine.ptmKey; panicK = engine.panicKey;
    const char* names[] = { "Driver", "Microphone", "Mic channel", "B1  Discord mic out", "A1  headphones / speakers", "A2  second output",
                            "B2  game / browser mic out", "Aux input", "APP 1", "APP 2", "APP 3", "Buffer", "Mic mute hotkey", "Stop-all hotkey",
                            "Push-to-talk (hold)", "Push-to-mute (hold)", "Panic hotkey" };
    for (auto* n : names)
    {
        auto* l = labels.add (new Label ({}, n));
        l->setColour (Label::textColourId, Theme::dim);
        l->setFont (uiFont (13.0f));
        addAndMakeVisible (l);
    }
    for (auto* c : { &type, &mic, &micCh, &b1, &a1, &a2, &b2, &aux, &buffer }) addAndMakeVisible (c);
    for (int a = 0; a < NumApps; ++a)
    {
        appOn[a].setTooltip ("Capture this device");
        appLabel[a].setTooltip ("Name shown on the strip");
        appLabel[a].setInputRestrictions (12);
        appDev[a].setTooltip ("Playback device to capture. Point the app (game, Chrome...) at this device in Windows > Sound > App volume and device preferences.");
        addAndMakeVisible (appOn[a]); addAndMakeVisible (appLabel[a]); addAndMakeVisible (appDev[a]);
    }
    startup.setToggleState (startsWithWindows(), dontSendNotification);
    startup.onClick = [this] { setStartsWithWindows (startup.getToggleState()); };
    addAndMakeVisible (startup);
    auto keyBtn = [this] (TextButton& b, Hotkey& k)
    {
        b.setButtonText (k.isSet() ? k.toString() : "click, then press a key");
        b.onClick = [this, &b, &k]
        {
            b.setButtonText ("press a key... (Esc = none)");
            Component::SafePointer<SettingsComp> safe (this);
            engine.hotkeys.capture ([safe, &b, &k] (Hotkey nk)
            {
                if (safe == nullptr) return;   // settings window closed meanwhile
                k = nk;
                b.setButtonText (k.isSet() ? k.toString() : "click, then press a key");
            });
        };
        addAndMakeVisible (b);
    };
    keyBtn (micKey, micMute);
    keyBtn (stopKey, stopAll);
    keyBtn (pttBtn, ptt);
    keyBtn (ptmBtn, ptm);
    keyBtn (panicBtn, panicK);
    pttBtn.setTooltip ("Hold to talk: the mic is silent until you hold this key (works in games). Esc while picking = none.");
    ptmBtn.setTooltip ("Hold to mute: the mic goes silent while you hold this key.");
    panicBtn.setTooltip ("Stops every sound and preview and mutes the mic. Inside VoxDeck F12 always works.");
    applyBtn.setColour (TextButton::buttonColourId, Theme::accent.darker (0.3f));
    applyBtn.onClick = [this] { apply(); };
    addAndMakeVisible (applyBtn);
    info.setFont (uiFont (12.5f));
    info.setColour (Label::textColourId, Theme::dim);
    info.setJustificationType (Justification::topLeft);
    info.setText ("B1 = your Discord mic (CABLE Input; pick \"CABLE Output\" as the mic in Discord). "
                  "B2 = a clean mic for games / Chrome (e.g. \"Speakers (Steam Streaming Microphone)\"; the app then uses \"Microphone (Steam Streaming Microphone)\"). "
                  "That cable adds +30 dB, so B2 starts at -30 dB when you pick it.\n"
                  "APP strips: send a game or browser to its own playback device, capture it here, and route it to B1 but not B2, so nobody hears themselves. "
                  "The mic drives the clock, so pick it first. Close Voicemeeter so it doesn't grab the same devices.",
                  dontSendNotification);
    addAndMakeVisible (info);
    fill();
    setSize (680, 862);
}

void SettingsComp::fill()
{
    auto& d = engine.devices;
    auto ins = engine.inputNames();
    auto outs = engine.outputNames();
    auto setup = [] (ComboBox& c, const StringArray& items, const String& current, const String& noneText)
    {
        c.clear (dontSendNotification);
        c.addItem (noneText, 1);
        for (int i = 0; i < items.size(); ++i) c.addItem (items[i], i + 2);
        c.setSelectedId (1, dontSendNotification);
        for (int i = 0; i < items.size(); ++i) if (items[i] == current) c.setSelectedId (i + 2, dontSendNotification);
    };
    type.clear (dontSendNotification);
    auto tn = Engine::typeNames();
    for (int i = 0; i < tn.size(); ++i) type.addItem (tn[i], i + 1);
    type.setSelectedId (jmax (1, tn.indexOf (d.type) + 1), dontSendNotification);
    setup (mic, ins, d.micIn, "(none)");
    micCh.clear (dontSendNotification);
    micCh.addItemList ({ "Input 1 (mono)", "Input 2 (mono)", "Inputs 1+2 (stereo)", "Inputs 1+2 (summed mono)" }, 1);
    micCh.setSelectedId (d.micChannels + 1, dontSendNotification);
    setup (b1, outs, d.b1Out, "(none)");
    setup (a1, outs, d.a1Out, "(none)");
    setup (a2, outs, d.a2Out, "(none)");
    setup (b2, outs, d.b2Out, "(none)");
    setup (aux, ins, d.auxIn, "(none)");
    for (int a = 0; a < NumApps; ++a)
    {
        setup (appDev[a], outs, d.apps[a].device, "Windows default output");
        appOn[a].setToggleState (d.apps[a].on, dontSendNotification);
        appLabel[a].setText (d.apps[a].label, dontSendNotification);
    }
    buffer.clear (dontSendNotification);
    buffer.addItemList ({ "Device default", "128", "256", "480", "512", "1024" }, 1);
    const int bs[] = { 0, 128, 256, 480, 512, 1024 };
    buffer.setSelectedId (1, dontSendNotification);
    for (int i = 0; i < 6; ++i) if (bs[i] == d.bufferSize) buffer.setSelectedId (i + 1, dontSendNotification);
}

void SettingsComp::apply()
{
    auto& d = engine.devices;
    auto val = [] (ComboBox& c) { return c.getSelectedId() <= 1 ? String() : c.getText(); };
    d.type = type.getText();
    d.micIn = val (mic);
    d.micChannels = micCh.getSelectedId() - 1;
    d.b1Out = val (b1); d.a1Out = val (a1); d.a2Out = val (a2); d.b2Out = val (b2);
    d.auxIn = val (aux);
    for (int a = 0; a < NumApps; ++a)
    {
        d.apps[a].on = appOn[a].getToggleState();
        d.apps[a].device = val (appDev[a]);
        auto t = appLabel[a].getText().trim().toUpperCase();
        d.apps[a].label = t.isEmpty() ? "APP " + String (a + 1) : t;
        engine.strips[StripApp1 + a].label = d.apps[a].label;
    }
    const int bs[] = { 0, 128, 256, 480, 512, 1024 };
    d.bufferSize = bs[jlimit (0, 5, buffer.getSelectedId() - 1)];
    engine.micMuteKey = micMute;
    engine.stopAllKey = stopAll;
    engine.pttKey = ptt; engine.ptmKey = ptm; engine.panicKey = panicK;
    engine.rebuildHotkeys();

    auto echo = engine.echoWarnings();   // must run before applyDevices switches those routes off
    auto problems = engine.applyDevices();
    if (Tips::get().allowed (Tips::RoutingWarnings, "echo-route")) problems.addArray (echo);   // the routes themselves are still fixed
    const bool ok = problems.isEmpty();
    info.setText (ok ? "Devices applied: " + engine.statusText() + "\nB2 gain is now " + String (engine.buses[BusB2].gainDb.load(), 1) + " dB."
                     : problems.joinIntoString ("\n"), dontSendNotification);
    info.setColour (Label::textColourId, ok ? Theme::good : (echo.size() == problems.size() ? Theme::accent2 : Theme::danger));
    if (onApplied) onApplied();
}

void SettingsComp::paint (Graphics& g) { g.setGradientFill (ColourGradient (Theme::panel.brighter (0.03f), 0, 0, Theme::bg2, 0, (float) getHeight(), false)); g.fillAll(); }

void SettingsComp::resized()
{
    auto r = getLocalBounds().reduced (18);
    Component* fields[] = { &type, &mic, &micCh, &b1, &a1, &a2, &b2, &aux, nullptr, nullptr, nullptr, &buffer, &micKey, &stopKey, &pttBtn, &ptmBtn, &panicBtn };
    for (int i = 0; i < 17; ++i)
    {
        auto row = r.removeFromTop (30);
        labels[i]->setBounds (row.removeFromLeft (190));
        if (fields[i] != nullptr) fields[i]->setBounds (row.reduced (0, 2));
        else
        {
            const int a = i - 8;
            appOn[a].setBounds (row.removeFromLeft (28));
            appLabel[a].setBounds (row.removeFromLeft (100).reduced (0, 2));
            row.removeFromLeft (6);
            appDev[a].setBounds (row.reduced (0, 2));
        }
        r.removeFromTop (4);
    }
    startup.setBounds (r.removeFromTop (26).withTrimmedLeft (190));
    r.removeFromTop (6);
    applyBtn.setBounds (r.removeFromBottom (34).removeFromRight (140));
    info.setBounds (r);
}

//==============================================================================
// A thin grip between panes: drag to resize (the size is saved with the session).
class MainComponent::SplitBar : public Component
{
public:
    explicit SplitBar (bool vertical) : vertical (vertical) { setMouseCursor (vertical ? MouseCursor::LeftRightResizeCursor : MouseCursor::UpDownResizeCursor); setRepaintsOnMouseActivity (true); }
    std::function<void()> onStart;
    std::function<void (int delta)> onDrag;
    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        const bool hot = isMouseOverOrDragging();
        auto c = r.getCentre();
        g.setColour ((hot ? Theme::accent : Theme::dim).withAlpha (hot ? 0.9f : 0.5f));
        for (int i = -2; i <= 2; ++i)
            g.fillEllipse (vertical ? Rectangle<float> (c.x - 1.0f, c.y + i * 5.0f - 1.0f, 2.0f, 2.0f) : Rectangle<float> (c.x + i * 5.0f - 1.0f, c.y - 1.0f, 2.0f, 2.0f));
    }
    void mouseDown (const MouseEvent&) override { if (onStart) onStart(); }
    void mouseDrag (const MouseEvent& e) override { if (onDrag) onDrag (vertical ? e.getDistanceFromDragStartX() : e.getDistanceFromDragStartY()); }
private:
    bool vertical;
};

MainComponent::MainComponent()
{
    setLookAndFeel (&lnf);
    LookAndFeel::setDefaultLookAndFeel (&lnf);
    setWantsKeyboardFocus (true);

    // ---- FL-style toolbar
    addAndMakeVisible (toolbar);
    toolbar.onMenu = [this] { showMenu(); };
    toolbar.onPlay = [this] { togglePlay(); };
    toolbar.onStop = [this] { stopTransport(); };
    toolbar.onRecArm = [this] (bool on) { recArmed = on; if (on) toolbar.setHint ("REC armed - press PLAY to record (right-click REC to choose what)"); };
    toolbar.onMetroMenu = [this]
    {
        auto& mt = engine.metro;
        PopupMenu m, snd, vol;
        const auto names = Metronome::soundNames();
        for (int i = 0; i < names.size(); ++i) snd.addItem (100 + i, names[i], true, mt.sound.load() == i);
        for (int db : { -18, -12, -6, 0 }) vol.addItem (200 - db, String (db) + " dB", true, std::abs (mt.volumeDb.load() - (float) db) < 0.5f);
        m.addSectionHeader ("Metronome (only you hear it)");
        m.addSubMenu ("Sound", snd);
        m.addSubMenu ("Volume", vol);
        m.addItem (1, "Accent the downbeat", true, mt.accent.load());
        m.addItem (2, "Count-in 1 bar when recording", true, engine.metroCountIn.load());
        m.addItem (3, "Only while recording", true, engine.metroOnlyRec.load());
        m.showMenuAsync ({}, [this] (int r)
        {
            auto& mt2 = engine.metro;
            if (r >= 100 && r < 104) mt2.sound = r - 100;
            else if (r >= 200 && r <= 218) mt2.volumeDb = (float) (200 - r);
            else if (r == 1) mt2.accent = ! mt2.accent.load();
            else if (r == 2) engine.metroCountIn = ! engine.metroCountIn.load();
            else if (r == 3) engine.metroOnlyRec = ! engine.metroOnlyRec.load();
            else return;
            saveUiState();
            engine.markDirty();
        });
    };
    toolbar.onRecMenu = [this]
    {
        PopupMenu m;
        m.addSectionHeader ("REC records...");
        const char* names[] = { "Mic (with your FX)", "Sounds (pads, playlist, Play Area)", "Mic + Sounds", "Everything Discord hears (B1)", "Play Area performance (keys, stutters, tape stops)" };
        for (int i = 0; i < 5; ++i) m.addItem (i + 1, names[i], true, engine.recordSource.load() == i);
        m.addSeparator();
        m.addItem (10, "Open the Recordings folder");
        m.showMenuAsync ({}, [this] (int r)
        {
            if (r >= 1 && r <= 5) { engine.recordSource = r - 1; saveUiState(); engine.markDirty(); }
            else if (r == 10) Playlist::recordingsFolder().startAsProcess();
        });
    };
    toolbar.onMetronome = [this] (bool on) { engine.metronome = on; };
    playlist.onOpenInPlayArea = [this] (const File& f)
    {
        playArea.loadFile (f);
        playArea.setSourceClip (playlist.lastOpenedClip);   // SEND BACK can replace it
        playlist.lastOpenedClip = -1;
        openPane (ToolbarComp::ViewPlayArea);
    };
    // ---- workspace links: rack <-> playlist <-> Play Area
    playlist.onAddToRack = [this] (const File& f) { board.addFiles ({ f.getFullPathName() }); browser.refreshProject(); openPane (ToolbarComp::ViewRack); };
    playlist.onClipSelected = [this] (const File& f) { board.setHighlightFile (f); };
    board.onPadSelected = [this] (int uid)
    {
        auto* p = engine.soundboard.find (uid);
        if (p == nullptr) return;
        playlist.setHighlightFile (p->file);
        // the typing keyboard follows the selected channel (FL style) when asked to, or when nothing is loaded
        if (drawerOn && (playArea.followRack() || ! playArea.hasSample()) && p->file.existsAsFile()) playArea.loadFile (p->file);
    };
    board.onAddToPlaylist = [this] (int uid)
    {
        if (auto* p = engine.soundboard.find (uid))
        {
            openPane (ToolbarComp::ViewPlaylist);
            playlist.addFileAtPlayhead (p->file, p->colour.getBrightness() < 0.3f ? p->colour.brighter (0.6f) : p->colour);
        }
    };
    playArea.resolveDrop = [this] (const String& s) -> File
    {
        if (s.startsWith ("pad:")) if (auto* p = engine.soundboard.find (s.fromFirstOccurrenceOf ("pad:", false, false).getIntValue())) return p->file;
        return {};
    };
    playArea.onSendToPlaylist = [this] (const File& f, int clipId, bool replace)
    {
        auto& arr = engine.arrangement;
        openPane (ToolbarComp::ViewPlaylist);
        if (auto* c = clipId >= 0 ? arr.find (clipId) : nullptr)
        {
            playlist.pushUndo();
            if (replace)
            {
                // the edit has every Play Area effect baked in, so the clip plays it straight
                std::unique_ptr<AudioFormatReader> r (engine.soundboard.formats.createReaderFor (f));
                const double len = r != nullptr ? r->lengthInSamples / r->sampleRate : c->fileSeconds;
                c->file = f; c->name = f.getFileNameWithoutExtension();
                c->offsetSec = 0.0; c->fileSeconds = len; c->lengthBeats = jmax (0.05, len / arr.secondsPerBeat());
                c->pitchSemis = 0; c->pitchCents = 0.0f; c->reverse = c->normalize = c->loop = false;
            }
            else
            {
                const double at = c->startBeat;
                int t = c->track + 1;
                for (; t < (int) arr.tracks.size(); ++t)
                {
                    bool busy = false;
                    for (auto& o : arr.clips) if (o.track == t && o.startBeat < at + 1 && o.startBeat + o.lengthBeats > at) busy = true;
                    if (! busy) break;
                }
                arr.addFile (f, jmin (t, (int) arr.tracks.size() - 1), at, engine.soundboard.formats, c->colour.brighter (0.2f));
            }
            playlist.changed();
            return;
        }
        playlist.addFileAtPlayhead (f);
    };
    toolbar.onPatternMode = [this] (bool p) { engine.playlist.setPatternMode (p); };
    toolbar.onBpmChanged = [this] (double b) { setBpm (b); };
    toolbar.onView = [this] (int v) { if (v == ToolbarComp::ModeBoard) boardRack = true; setMode (v); };   // BOARD always brings the rack
    toolbar.onPanelToggle = [this] (int p)
    {
        setPanel (p, ! (p == ToolbarComp::PanelBrowser ? browserOn : drawerOn));
    };

    // ---- Voicemeeter mixer (top) + its folded version
    auto changed = [this] { refreshAll(); };
    for (int i = 0; i < NumStrips; ++i) addAndMakeVisible (strips.add (new StripComp (engine, i, [this] (int s) { selectFx (s); }, changed)));
    for (int i = 0; i < NumBuses; ++i) addAndMakeVisible (buses.add (new BusComp (engine, i, changed)));
    hwOut = std::make_unique<HwOutComp> (engine, changed);
    hwOut->onSoundSettings = [this] { openSoundSettings(); };
    hwOut->onDuck = [this] (Component& c) { openDuck (c); };
    hwOut->onClip = [this] { clipThat(); };
    hwOut->onClipMenu = [this] (Component& c) { openClipPanel (c); };
    hwOut->onScenes = [this] (Component& c) { openScenes (c); };
    miniMixer.onClip = [this] { clipThat(); };
    engine.onClipRequest = [this] { clipThat(); };
    engine.scenes.getBoardFilter = [this] { return board.getFilterGroup(); };
    engine.scenes.setBoardFilter = [this] (const String& g) { board.setFilterGroup (g); };
    engine.scenes.onRecalled = [this] (const Scene& sc) { refreshAll(); toast ("Scene: " + sc.name, 1); };
    coachChip.onFix = [this] (const CoachHint& h) { applyCoachFix (h); };
    engine.onPanic = [this] { panic(); };
    {   // external control: the transport lives here, so its actions are registered here; and the right-click "Learn MIDI" menu
        using namespace Actions;
        Action pl; pl.id = "transport.play"; pl.name = "Transport: play / pause"; pl.group = "Transport"; pl.kind = Kind::Trigger;
        pl.get = [this] { return engine.playlist.isPlaying() ? 1.0 : 0.0; };
        pl.set = [this] (double v) { if (v >= 0.5) togglePlay(); };
        Action st; st.id = "transport.stop"; st.name = "Transport: stop"; st.group = "Transport"; st.kind = Kind::Trigger;
        st.set = [this] (double v) { if (v >= 0.5) stopTransport(); };
        Action rc; rc.id = "transport.rec"; rc.name = "Transport: record arm"; rc.group = "Transport"; rc.kind = Kind::Toggle;
        rc.get = [this] { return toolbar.rec.getToggleState() ? 1.0 : 0.0; };
        rc.set = [this] (double v) { if (toolbar.rec.getToggleState() != (v >= 0.5)) toolbar.rec.triggerClick(); };
        engine.actions.add (pl); engine.actions.add (st); engine.actions.add (rc);
        ControlUi::tag (toolbar.play, "transport.play");
        ControlUi::tag (toolbar.stop, "transport.stop");
        ControlUi::toast = [this] (const String& t, int k) { toast (t, k); };
        learnListener = std::make_unique<ControlUi::LearnListener> (engine);
    }
    addChildComponent (toastComp);
    toastComp.onOpenTips = [this] (int cat) { openTipsSettings (cat); };
    tips.setMillisecondsBeforeTipAppears (Tips::get().tooltipDelayMs);
    Tips::get().onChange = [this]
    {
        tips.setMillisecondsBeforeTipAppears (Tips::get().tooltipDelayMs);
        if (! Tips::get().allowed (Tips::HoverTooltips)) tips.hideTip();
        engine.markDirty();
    };
    addChildComponent (coachChip);
    coachChip.onHideForGood = [] (const CoachHint& h) { Tips::get().dismiss ("coach:" + String ((int) h.kind)); };
    coachChip.onTips = [this] { openTipsSettings (Tips::MicCoaching); };
    MicStarters::showTip = [this] (const String& id, const String& text) { tip (id, Tips::MicCoaching, text, 0, 9.0); };
    addChildComponent (shortcuts);
    hwOut->onTuneBuffer = [this] { openBufferTuner(); };
    hwOut->onMeasureLatency = [this] { openLatencyMeter(); };
    addAndMakeVisible (*hwOut);
    addChildComponent (miniMixer);
    miniMixer.onExpand = [this] { setDeckOpen (true); };
    foldDeck.setTooltip ("Fold the mixer deck into a thin bar (MIX mode always shows it)");
    foldDeck.onClick = [this] { setDeckOpen (false); };
    addChildComponent (foldDeck);

    // ---- workspace: browser | playlist / rack / play area | mixer inserts
    addAndMakeVisible (browser);
    browser.onAddToRack = [this] (const File& f) { board.addFiles ({ f.getFullPathName() }); browser.refreshProject(); };
    addAndMakeVisible (playlist);
    addChildComponent (board);
    addChildComponent (playArea);
    addAndMakeVisible (chain);
    chain.onSelectStrip = [this] (int s) { selectFx (s); };
    addChildComponent (chain2);
    chain2.setFixed (true);
    rackSplit = std::make_unique<SplitBar> (true);
    drawerSplit = std::make_unique<SplitBar> (false);
    addChildComponent (*rackSplit);
    addChildComponent (*drawerSplit);
    rackSplitH = std::make_unique<SplitBar> (false);
    addChildComponent (*rackSplitH);
    rackSplit->onStart = [this] { rackSplit->getProperties().set ("w0", rackW); };
    rackSplit->onDrag = [this] (int d) { rackW = jlimit (280, 900, (int) rackSplit->getProperties()["w0"] + ((rackPos == RackLeft || rackPos == RackAbove) ? d : -d)); resized(); };
    rackSplitH->onStart = [this] { rackSplitH->getProperties().set ("h0", rackH); };
    rackSplitH->onDrag = [this] (int d) { rackH = jlimit (140, 900, (int) rackSplitH->getProperties()["h0"] + (rackPos == RackAbove ? d : -d)); resized(); };
    drawerSplit->onStart = [this] { drawerSplit->getProperties().set ("h0", drawerH); };
    drawerSplit->onDrag = [this] (int d) { drawerH = jlimit (200, 900, (int) drawerSplit->getProperties()["h0"] - d); resized(); };

    // rearranging the workspace from the panels' own header keys
    playlist.onHide = [this] { setPlaylistShown (false); };
    playlist.onToggleRack = [this] { setRackShown (! rackOn); };
    playlist.onHint = [this] (const String& s) { toolbar.setHint (s); };
    playlist.onTogglePlay = [this] { if (engine.playlist.isPlaying()) stopTransport(); else togglePlay(); };
    board.onShowPlaylist = [this] { setPlaylistShown (true); };
    board.onHide = [this] { setRackShown (false); };
    board.onSwapSide = [this] { setRackPos (rackPos == RackRight ? RackLeft : rackPos == RackLeft ? RackRight : rackPos == RackBelow ? RackAbove : RackBelow); };
    board.onToggleStack = [this] { setRackPos (rackPos == RackRight ? RackBelow : rackPos == RackLeft ? RackAbove : rackPos == RackBelow ? RackRight : RackLeft); };

    board.onOpenInPlayArea = [this] (int uid) { openPadInPlayArea (uid); };
    board.onVocode = [this] (const File& f) { vocodeTo (f); };
    playlist.onVocode = [this] (const File& f) { vocodeTo (f); };
    playArea.onPadAdded = [this] { board.rebuild(); browser.refreshProject(); };
    playArea.onRecordingSaved = [this] (const File& f) { browser.refreshRecordings(); toolbar.setHint ("Saved to Recordings: " + f.getFileName()); };
    Playlist::recordingsFolder();   // make sure it exists so it shows in the browser from the start

    engine.onHotkeyAction = [this] { for (auto* s : strips) s->refresh(); };
    engine.hotkeys.onCaptured = [this] (const Hotkey& k) { const auto w = k.navigationWarning(); if (w.isNotEmpty()) toast (w, 2, 9.0, true); };
    engine.soundboard.onChange = [this] { engine.markDirty(); engine.rebuildHotkeys(); strips[StripSounds]->refresh(); browser.refreshProject(); };
    auto chainChanged = [this] { engine.markDirty(); strips[StripMic]->refresh(); strips[StripSounds]->refresh(); };
    engine.micChain.onChange = chainChanged;
    engine.soundsChain.onChange = chainChanged;

    auto step = [] (const char* s) { if (loadStep) loadStep (s); };
    step ("Loading session and plugins...");
    const bool hadSession = engine.load();
    engine.scenes.ensureStarters();   // Gaming / Streaming / Music session, once
    step ("Starting audio devices...");
    auto problems = engine.applyDevices();
    fxStrip = StripMic;
    step ("Loading sounds...");
    chain.setChain (&engine.micChain, "MIC FX CHAIN");
    board.rebuild();
    step ("Building the workspace...");
    browser.refreshProject();
    playlist.changed();
    refreshAll();

    setSize (1440, 920);
    loadUiState();
    startTimerHz (30);

    installWizardHooks();
    const bool wizardShowing = Guide::attach (*this, hadSession);   // SetupWizard.cpp: first-run wizard (or --setup-wizard) + missing tooltips
    if (! hadSession)
    {
        if (! wizardShowing) MessageManager::callAsync ([this] { firstRunSetup(); });   // the wizard does this job when it's up
    }
    else if (! problems.isEmpty() && ! wizardShowing)
        MessageManager::callAsync ([this, problems] { showReport ("Audio device problems", problems); });
    startUpdateCheck();
}

// The setup wizard was written against stubs; these connect it to the real engine (any interface, per-app capture).
void MainComponent::installWizardHooks()
{
    AudioIfaceHooks::inputChannelNames = [] (Engine& e) { return e.inputChannelNames(); };
    AudioIfaceHooks::outputChannelNames = [] (Engine& e) { return e.outputChannelNames(); };
    AudioIfaceHooks::setMicChannels = [] (Engine& e, int first, bool stereo)
    {
        auto& d = e.devices;
        d.micInA = jmax (0, first); d.micInAName = {};
        d.micInB = d.micInA + 1;    d.micInBName = {};
        d.micChannels = stereo ? 2 : 0;
        e.applyDevices();
        return true;
    };
    AudioIfaceHooks::setA1Pair = [] (Engine& e, int first)
    {
        e.devices.outPair = jmax (0, first); e.devices.outPairName = {};
        e.applyDevices();
        return true;
    };
    // the mic's own raw input (before the chain): the channel(s) the mic currently uses
    AudioIfaceHooks::micPeak = [] (Engine& e, int, bool) { return Decibels::decibelsToGain (e.safety.rawPeakDb.load(), -100.0f); };
    AudioIfaceHooks::bufferLocked = [] (Engine& e) { return e.bufferLocked.load() || e.rateLocked.load(); };
    AudioIfaceHooks::showControlPanel = [] (Engine& e) { if (! e.hasDriverPanel()) return false; e.showDriverPanel(); return true; };

    AppSourceHooks::listApps = []
    {
        std::vector<AppSourceHooks::App> out;
        if (! AppCap::isSupported()) return out;
        for (auto& s : AppCap::listSessions())
        {
            if (s.pid == AppCap::selfPid()) continue;
            AppSourceHooks::App a;
            a.name = s.displayName.isNotEmpty() ? s.displayName : s.exe;
            a.exe = s.exe; a.device = s.devices.joinIntoString (", "); a.active = s.active;
            out.push_back (a);
        }
        return out;
    };
    AppSourceHooks::assignApp = [] (Engine& e, int app, const AppSourceHooks::App& a)
    {
        if (! AppCap::isSupported() || app < 0 || app >= NumApps) return false;
        e.devices.apps[app].targets = { AppCap::Target { a.exe, {} } };
        e.setAppSourceType (app, AppCap::SourceApps);
        e.applyDevices();
        return true;
    };
    AppSourceHooks::assignEverythingElse = [] (Engine& e, int app)
    {
        if (! AppCap::isSupported() || app < 0 || app >= NumApps) return false;
        e.setAppSourceType (app, AppCap::SourceEverything);
        e.applyDevices();
        return true;
    };
}

MainComponent::~MainComponent()
{
    Tips::get().onChange = nullptr;
    MicStarters::showTip = nullptr;
    toolWin.reset();
    soundWin.reset();
    learnListener.reset();
    ControlUi::toast = nullptr;
    stopTimer();
    if (engine.recorder.isRecording()) finishRecording();
    saveUiState();
    engine.saveAll();   // quit: every plugin's latest state, written right now
    setLookAndFeel (nullptr);
    LookAndFeel::setDefaultLookAndFeel (nullptr);
}

void MainComponent::firstRunSetup()
{
    auto& d = engine.devices;
    auto ins = engine.inputNames();
    auto outs = engine.outputNames();
    auto pick = [] (const StringArray& list, StringArray prefs) -> String
    {
        for (auto& p : prefs) for (auto& n : list) if (n.containsIgnoreCase (p)) return n;
        return {};
    };
    d.micIn = pick (ins, { "AudioBox", "Microphone (Realtek", "Microphone" });
    d.b1Out = pick (outs, { "CABLE Input" });
    d.a1Out = pick (outs, { "Speakers (3- AudioBox", "AudioBox", "Speakers (Realtek", "Speakers" });
    engine.applyDevices();
    refreshAll();

    auto flp = FlpImport::findDefaultProject();
    if (flp.existsAsFile())
    {
        FlpImport::Project P; String err;
        if (FlpImport::load (flp, P, err))
        {
            auto notes = engine.importFlp (P, true, true);
            notes.insert (0, "Imported from " + flp.getFullPathName());
            notes.insert (1, "");
            notes.add ("");
            notes.add ("Devices: mic = " + d.micIn + ",  B1 (virtual mic) = " + d.b1Out + ",  A1 = " + d.a1Out);
            notes.add ("In Discord / OBS, set your microphone to \"CABLE Output (VB-Audio Virtual Cable)\".");
            chain.setChain (&engine.micChain, "MIC FX CHAIN");
            board.rebuild();
            refreshAll();
            if (Tips::get().allowed (Tips::TourFirstRun, "welcome-report")) showReport ("Welcome to VoxDeck - your FL setup was imported", notes);
            return;
        }
    }
    if (Tips::get().allowed (Tips::TourFirstRun, "welcome-report"))
    showReport ("Welcome to VoxDeck", { "No FL SETTINGS project was found automatically.", "Use IMPORT FL PROJECT to choose one, and SETTINGS to pick devices." });
}

void MainComponent::showReport (const String& title, const StringArray& lines)
{
    if (headless) { headlessLog.add ("== " + title); headlessLog.addArray (lines); return; }
    auto* ed = new TextEditor();
    ed->setMultiLine (true);
    ed->setReadOnly (true);
    ed->setScrollbarsShown (true);
    ed->setFont (uiFont (14.0f));
    ed->setText (lines.joinIntoString ("\n"));
    ed->setSize (720, 460);
    DialogWindow::LaunchOptions o;
    o.content.setOwned (ed);
    o.dialogTitle = title;
    o.dialogBackgroundColour = Theme::panel;
    o.useNativeTitleBar = false;
    o.resizable = true;
    o.componentToCentreAround = this;
    o.launchAsync();
}

void MainComponent::importFlp (bool askForFile)
{
    auto run = [this] (const File& f)
    {
        FlpImport::Project P; String err;
        if (! FlpImport::load (f, P, err)) { AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "Import failed", err); return; }
        int sounds = 0; for (auto& s : P.samples) if (s.rawPath.isNotEmpty()) ++sounds;
        const bool hasChains = ! P.micChain.empty() || ! P.soundsChain.empty();
        const bool nothing = ! hasChains && sounds == 0;
        const auto why = FlpImport::explainFindings (P);   // where VoxDeck looked and why a part came out empty
        String msg;
        msg << f.getFileName() << "  (FL " << P.flVersion << ")\n\n"
            << "Mic chain: " << (int) P.micChain.size() << " plugin slots\n"
            << "Sounds FX: " << (int) P.soundsChain.size() << " slots\n"
            << "Sounds: " << sounds;
        if (! why.isEmpty()) msg << "\n\n" << why.joinIntoString ("\n");
        msg << (nothing ? "\n\nNothing to import, so VoxDeck is left as it is." : "\n\nThis replaces what's currently in VoxDeck.");
        auto* aw = new AlertWindow (nothing ? "Nothing to import from this FL project" : "Import FL project", msg,
                                    nothing || ! P.streamComplete ? MessageBoxIconType::WarningIcon : MessageBoxIconType::QuestionIcon);
        if (! nothing)
        {
            aw->addButton ("Everything", 1);
            if (hasChains) aw->addButton ("FX chains only", 2);   // an empty side would only wipe what's in VoxDeck now
            if (sounds > 0) aw->addButton ("Sounds only", 3);
        }
        aw->addButton (nothing ? "Close" : "Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create ([this, P, f] (int r)
        {
            if (r == 0) return;
            for (auto* w : { &chain }) w->setChain (nullptr, {});
            auto notes = engine.importFlp (P, r == 1 || r == 2, r == 1 || r == 3);
            notes.insert (0, "Imported from " + f.getFullPathName());
            notes.insert (1, "");
            chain.setChain (fxStrip == StripSounds ? &engine.soundsChain : &engine.micChain, fxStrip == StripSounds ? "SOUNDS FX CHAIN" : "MIC FX CHAIN");
            board.rebuild();
            refreshAll();
            showReport ("Import report", notes);
        }), true);
    };

    if (! askForFile) { auto f = FlpImport::findDefaultProject(); if (f.existsAsFile()) run (f); return; }
    auto def = FlpImport::findDefaultProject();
    chooser = std::make_unique<FileChooser> ("Choose your FL Studio project", def.existsAsFile() ? def : File::getSpecialLocation (File::userDocumentsDirectory), "*.flp");
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [run] (const FileChooser& c)
    {
        if (c.getResult().existsAsFile()) run (c.getResult());
    });
}

void MainComponent::openSettings (int tab)
{
    if (settingsWindow != nullptr)
    {
        if (auto* t = dynamic_cast<ControlUi::SettingsTabs*> (settingsWindow->getContentComponent())) t->showTab (tab);
        settingsWindow->toFront (true);
        return;
    }
    auto sc = std::make_unique<SettingsComp> (engine);
    sc->onApplied = [this] { refreshAll(); };
    DialogWindow::LaunchOptions o;
    o.content.setOwned (new ControlUi::SettingsTabs (std::move (sc), std::make_unique<ControlUi::ControlSettingsComp> (engine), tab));
    o.dialogTitle = "VoxDeck - Settings";
    o.dialogBackgroundColour = Theme::panel;
    o.useNativeTitleBar = false;
    o.resizable = false;
    o.componentToCentreAround = this;
    settingsWindow = o.launchAsync();
}

void MainComponent::selectFx (int s)
{
    fxStrip = s == StripSounds ? StripSounds : StripMic;
    chain.setChain (fxStrip == StripSounds ? &engine.soundsChain : &engine.micChain,
                    fxStrip == StripSounds ? "SOUNDS FX CHAIN" : "MIC FX CHAIN");
    for (int i = 0; i < strips.size(); ++i)
    {
        const bool sel = i == fxStrip;
        if (strips[i]->selected != sel) { strips[i]->selected = sel; strips[i]->repaint(); }
    }
    if (! fxOn) setMode (ToolbarComp::ModeFx);
}

void MainComponent::refreshAll()
{
    for (auto* s : strips) s->refresh();
    for (auto* b : buses) b->refresh();
    if (hwOut) hwOut->refresh();
}

//==============================================================================
// One workspace, four modes. The mixer deck sits above them (always open in MIX, foldable elsewhere); the
// browser is a sidebar shared by all modes; the Play Area is a drawer in BOARD and ARRANGE. See docs/ui-architecture.md.
void MainComponent::applyMode()
{
    mixerOn = mode == ToolbarComp::ModeMix || deckOpen;
    fxOn = mode == ToolbarComp::ModeMix || mode == ToolbarComp::ModeFx;
    // ARRANGE = the playlist (+ the rack beside it unless hidden); BOARD = the rack alone (or nothing: the Play Area takes the middle)
    const bool workspace = mode == ToolbarComp::ModeBoard || mode == ToolbarComp::ModeArrange;
    plOn = mode == ToolbarComp::ModeArrange;
    rackOn = (mode == ToolbarComp::ModeArrange && arrRack) || (mode == ToolbarComp::ModeBoard && boardRack);
    drawerOn = workspace && (drawerWanted || (! plOn && ! rackOn));
    syncWorkspaceKeys();
    if (! Animator::get().enabled) drawerShown = drawerOn ? 1.0f : 0.0f;
    // FX shows MIC and SOUNDS as two fixed panels; elsewhere one panel with the MIC / SOUNDS tabs
    if (mode == ToolbarComp::ModeFx)
    {
        if (! fxPanelsSet)
        {
            chain.setChain (&engine.micChain, "MIC FX CHAIN");
            chain2.setChain (&engine.soundsChain, "SOUNDS FX CHAIN");
            fxPanelsSet = true;
        }
        chain.setFixed (true);
    }
    else
    {
        if (fxPanelsSet) { chain2.setChain (nullptr, {}); fxPanelsSet = false; }
        chain.setFixed (false);
    }
    toolbar.setModeState (mode, browserOn, drawerOn);
    resized();
    repaint();
}

void MainComponent::setMode (int m)
{
    m = jlimit (0, (int) ToolbarComp::NumModes - 1, m);
    const bool changed = m != mode;
    // short window: leaving MIX folds the deck so the workspace gets the room (MIXER / F9 bring it back)
    if (changed && mode == ToolbarComp::ModeMix && m != ToolbarComp::ModeMix && deckOpen && getHeight() > 0 && getHeight() < 800 && ! headless)
    {
        deckOpen = false;
        tip ("deck-autofold", Tips::Toasts, "Mixer folded to give the workspace room - F9 or MIXER brings it back", 0, 4.0);
    }
    mode = m;
    applyMode();
    if (changed)
    {
        // the primary area of the new mode fades in; nothing else jumps
        Component* primary = mode == ToolbarComp::ModeArrange ? (Component*) &playlist : mode == ToolbarComp::ModeBoard ? (rackOn ? (Component*) &board : (Component*) &playArea) : (Component*) &chain;
        Animator::get().fadeIn (*primary, 170);
        if (mode == ToolbarComp::ModeMix) { for (auto* s : strips) Animator::get().fadeIn (*s, 200); for (auto* b : buses) Animator::get().fadeIn (*b, 200); }
    }
    if (mode == ToolbarComp::ModeArrange) playlist.grabKeyboardFocus();
    saveUiState();
}

void MainComponent::setDeckOpen (bool open)
{
    deckOpen = open;
    if (mode == ToolbarComp::ModeMix && ! open) mode = ToolbarComp::ModeArrange;   // folding the deck leaves MIX
    applyMode();
    if (mixerOn) { for (auto* s : strips) Animator::get().fadeIn (*s, 200); for (auto* b : buses) Animator::get().fadeIn (*b, 200); if (hwOut) Animator::get().fadeIn (*hwOut, 200); }
    else Animator::get().fadeIn (miniMixer, 160);
}

void MainComponent::syncWorkspaceKeys()
{
    playlist.setRackShown (rackOn);
    board.setDockState (plOn, rackStacked);
}

void MainComponent::setRackShown (bool on)
{
    if (mode == ToolbarComp::ModeArrange) arrRack = on;
    else if (mode == ToolbarComp::ModeBoard) boardRack = on;
    else { if (on) { boardRack = true; setMode (ToolbarComp::ModeBoard); } return; }
    applyMode();
    if (on) Animator::get().fadeIn (board, 160);
    if (! plOn && ! rackOn) toolbar.setHint ("Playlist and channel rack hidden: the Play Area has the room. ARRANGE (F5) / BOARD (F6) bring them back");
    saveUiState();
}

void MainComponent::setPlaylistShown (bool on)
{
    if (on)
    {
        if (mode == ToolbarComp::ModeBoard) arrRack = boardRack;   // the rack stays (or stays away) when the playlist comes back
        setMode (ToolbarComp::ModeArrange);
        return;
    }
    if (mode != ToolbarComp::ModeArrange) return;
    boardRack = arrRack;   // BOARD shows what was beside the playlist: the rack, or (rack hidden too) the Play Area
    setMode (ToolbarComp::ModeBoard);
    if (! rackOn) toolbar.setHint ("Playlist and channel rack hidden: the Play Area has the room. ARRANGE (F5) / BOARD (F6) bring them back");
}

void MainComponent::setRackPos (int p)
{
    rackPos = jlimit ((int) RackRight, (int) RackAbove, p);
    resized();
    syncWorkspaceKeys();
    if (rackPos >= RackBelow && ! rackStacked) toolbar.setHint ("Not enough height to stack the rack under the playlist here: it stays beside it until there's room");
    saveUiState();
}

void MainComponent::openPane (int v)
{
    // links between panes ("Open in Play Area", "Add to the playlist"...) make sure the target is showing
    if (v == ToolbarComp::ViewPlaylist) { if (mode != ToolbarComp::ModeArrange) setMode (ToolbarComp::ModeArrange); }
    else if (v == ToolbarComp::ViewRack)
    {
        if (rackOn) return;
        if (mode == ToolbarComp::ModeArrange) setRackShown (true);   // beside the playlist, not instead of it
        else { boardRack = true; setMode (ToolbarComp::ModeBoard); }
    }
    else if (v == ToolbarComp::ViewPlayArea)
    {
        if (mode != ToolbarComp::ModeBoard && mode != ToolbarComp::ModeArrange) mode = ToolbarComp::ModeBoard;
        drawerWanted = true;
        applyMode();
    }
}

void MainComponent::showView (int v)
{
    // kept for older callers: a "view" is now a mode (or the Play Area drawer)
    if (v == ToolbarComp::ViewPlayArea) { drawerWanted = ! drawerOn; if (mode != ToolbarComp::ModeBoard && mode != ToolbarComp::ModeArrange) mode = ToolbarComp::ModeBoard; applyMode(); }
    else setMode (v);
}

void MainComponent::setPanel (int p, bool on)
{
    if (p == ToolbarComp::PanelBrowser)
    {
        browserOn = on;
        applyMode();
        if (on) Animator::get().fadeIn (browser, 160);
    }
    else   // the Play Area drawer
    {
        drawerWanted = on;
        // the Play Area was holding the middle on its own: closing it brings the rack back rather than leaving nothing
        if (! on && ! plOn && ! rackOn && mode == ToolbarComp::ModeBoard) boardRack = true;
        applyMode();
    }
}
void MainComponent::vocodeTo (const File& f)
{
    if (! f.existsAsFile()) return;
    auto& mc = engine.micChain;
    auto slot = mc.findKind ("vx.vocode");
    if (slot == nullptr)
    {
        slot = mc.makeVxSlot ("vocode");
        if (slot == nullptr) return;
        mc.add (slot);
    }
    slot->enabled = true;
    if (slot->proc != nullptr) vx::vocodeLoadFile (*slot->proc, f);
    engine.markDirty();
    setMode (ToolbarComp::ModeFx);
    chain.setChain (&engine.micChain, "MIC FX CHAIN");
    chain.openEditorFor (slot);
    toolbar.setHint ("VX Vocode on MIC: talk, and your voice plays " + f.getFileNameWithoutExtension());
}

void ChainComp::openEditorFor (const std::shared_ptr<FxSlot>& s)
{
    if (chain == nullptr || s == nullptr) return;
    rebuild();
    for (auto& w : windows) if (w->slot == s) { w->toFront (true); return; }
    for (int i = 0; i < chain->size(); ++i) if (chain->get (i) == s) { openEditor (i); return; }
}

void MainComponent::openPadInPlayArea (int uid)
{
    if (auto* p = engine.soundboard.find (uid))
    {
        playArea.loadFile (p->file);
        openPane (ToolbarComp::ViewPlayArea);
    }
}

//==============================================================================
void MainComponent::togglePlay()
{
    auto& pl = engine.playlist;
    if (pl.isPlaying())
    {
        pl.pause();
        if (engine.recorder.isRecording()) finishRecording();
        return;
    }
    if (countingIn) { engine.countInBeats = 0; countingIn = false; toolbar.setHint ("Count-in cancelled"); return; }
    if (recArmed && engine.metroCountIn.load())
    {
        engine.countInDone = false;
        engine.countInSpb = jmax (8000.0, engine.currentRate()) * 60.0 / engine.arrangement.bpm;
        engine.countInBeats = engine.arrangement.beatsPerBar;
        countingIn = true;
        toolbar.setHint ("Count-in: 1 bar...");
        return;
    }
    startPlayback();
}

void MainComponent::startPlayback()
{
    auto& pl = engine.playlist;
    if (recArmed)
    {
        auto dir = Playlist::recordingsFolder();
        const char* prefixes[] = { "Mic take", "Sounds take", "Mic+Sounds take", "B1 take", "Play Area take" };
        auto f = dir.getNonexistentChildFile (Playlist::takeName (prefixes[jlimit (0, 4, engine.recordSource.load())]), engine.recorder.extension(), false);
        recStartBeat = pl.positionBeats();
        // the mic on its own is mono unless you picked a stereo pair: then the take is mono too (half the size)
        const bool micOnly = engine.recordSource.load() == 0;
        const int channels = micOnly && engine.devices.micChannels != 2 ? 1 : 2;
        // runaway protection: don't even start with under 1 GB free
        if (Storage::freeBytes (dir) < Storage::kStopBelow)
        {
            tip ("disk-full", Tips::RoutingWarnings, "Not recording: less than 1 GB free on " + dir.getVolumeLabel() + " (" + dir.getFullPathName().substring (0, 2) + ")", 3, 6.0);
            recArmed = false;
        }
        else if (! engine.recorder.start (f, engine.currentRate(), channels))
            toolbar.setHint ("Couldn't start recording to " + f.getFullPathName());
        else
            recSilenceWarned = recDiskWarned = false;
    }
    pl.play();
}

void MainComponent::stopTransport()
{
    if (engine.recorder.isRecording()) finishRecording();
    engine.playlist.stop();
    playlist.repaint();
}

void MainComponent::finishRecording()
{
    auto f = engine.recorder.stop();
    if (! f.existsAsFile()) return;
    // drop the take on the first track that's free where recording started
    auto& arr = engine.arrangement;
    int track = 0;
    for (; track < (int) arr.tracks.size(); ++track)
    {
        bool busy = false;
        for (auto& c : arr.clips) if (c.track == track && c.startBeat < recStartBeat + 4 && c.startBeat + c.lengthBeats > recStartBeat) busy = true;
        if (! busy) break;
    }
    arr.addFile (f, jmin (track, (int) arr.tracks.size() - 1), recStartBeat, engine.soundboard.formats, Theme::danger.darker (0.3f));
    playlist.changed();
    browser.refreshProject();
    browser.refreshRecordings();
    toolbar.setHint ("Saved to Recordings: " + f.getFileName() + "  (and dropped on the playlist)");
}

void MainComponent::setBpm (double b)
{
    // audio clips keep their real length, so their length in beats follows the tempo (like FL)
    auto& arr = engine.arrangement;
    const double ratio = b / arr.bpm;
    for (auto& c : arr.clips) c.lengthBeats *= ratio;
    const double pos = engine.playlist.positionBeats();
    arr.bpm = b;
    playlist.changed();
    engine.playlist.setPositionBeats (pos);
}

File MainComponent::fileForDragDescription (const String& s, Soundboard& sb)
{
    File f;
    if (s.startsWith ("file:")) f = File (s.fromFirstOccurrenceOf ("file:", false, false));
    else if (s.startsWith ("clip:")) f = File (s.fromFirstOccurrenceOf ("|", false, false));   // "clip:<id>|<path>"
    else if (s.startsWith ("pad:")) { if (auto* p = sb.find (s.fromFirstOccurrenceOf ("pad:", false, false).getIntValue())) f = p->file; }
    return f.existsAsFile() ? f : File();
}

bool MainComponent::shouldDropFilesWhenDraggedExternally (const DragAndDropTarget::SourceDetails& d, StringArray& files, bool& canMoveFiles)
{
    const auto f = fileForDragDescription (d.description.toString(), engine.soundboard);
    if (f == File()) return false;
    files.add (f.getFullPathName());
    canMoveFiles = false;   // always a copy: the recording stays in Recordings
    return true;
}

bool MainComponent::keyPressed (const KeyPress& k)
{
    if (engine.midi.isLearning() && k == KeyPress::escapeKey) { engine.midi.cancelLearn(); toast ("MIDI learn cancelled", 0); return true; }
    if (dynamic_cast<TextEditor*> (Component::getCurrentlyFocusedComponent()) != nullptr) return false;
    // Space stops a browser preview first (the transport is left alone), then plays / stops the playlist as usual
    if (k == KeyPress::spaceKey && engine.soundboard.previewing() != File()) { engine.soundboard.stopPreview(); return true; }
    if (k == KeyPress::spaceKey) { if (engine.playlist.isPlaying()) stopTransport(); else togglePlay(); return true; }
    if (k.getKeyCode() == KeyPress::F8Key && k.getModifiers().isAltDown()) { setPanel (ToolbarComp::PanelBrowser, ! browserOn); return true; }
    if (k == KeyPress::F5Key) { setMode (ToolbarComp::ModeArrange); return true; }
    if (k == KeyPress::F6Key) { boardRack = true; setMode (ToolbarComp::ModeBoard); return true; }
    if (k == KeyPress::F7Key) { showView (ToolbarComp::ViewPlayArea); return true; }
    if (k == KeyPress::F8Key) { setMode (ToolbarComp::ModeFx); return true; }
    if (k == KeyPress::F9Key) { setMode (mode == ToolbarComp::ModeMix ? ToolbarComp::ModeArrange : ToolbarComp::ModeMix); return true; }
    if (k == KeyPress ('s', ModifierKeys::ctrlModifier, 0)) { engine.save(); toast ("Saved", 1); return true; }
    if (k.getTextCharacter() == '?' || k == KeyPress::F1Key) { showShortcuts(); return true; }
    if (k == KeyPress::F12Key || k.getKeyCode() == 0x13 /* Pause */) { panic(); return true; }
    // playlist edit keys work even when the playlist doesn't have focus
    if (plOn && playlist.isVisible() && playlist.keyPressed (k)) return true;
    return false;
}

void MainComponent::showMenu()
{
    PopupMenu m;
    m.addSectionHeader ("VoxDeck");
    m.addItem (1, "Import FL project...");
    m.addItem (2, "Audio devices & hotkeys...");
    m.addItem (9, "Sound settings...");
    m.addItem (30, "Clip That (replay buffer) settings...");
    m.addItem (31, "Scenes...");
    m.addItem (17, "MIDI & remote control (Stream Deck)...");
    m.addItem (19, "Find plugins...  (plugin manager)");
    m.addSeparator();
    m.addItem (3, "Close all plugin windows");
    m.addItem (4, "Save now  (Ctrl+S)");
    m.addSeparator();
    m.addItem (5, "Keyboard shortcuts  (?)");
    m.addItem (14, "Panic: stop everything, mute mic  (F12)");
    m.addItem (40, "Run setup again...");
    {
        PopupMenu help;
        help.addItem (41, "Take the tour");
        help.addItem (42, "Open the setup guide");
        m.addSubMenu ("Help", help);
    }
    m.addSeparator();
    m.addItem (15, "Export settings...");
    m.addItem (16, "Import settings...");
    m.addSeparator();
    {
        PopupMenu skins;
        skins.addItem (21, "Studio  (graphite hardware)", true, ! Theme::classic());
        skins.addItem (22, "Classic  (Voicemeeter / FL style)", true, Theme::classic());
        m.addSubMenu ("Appearance", skins);
    }
    m.addItem (6, "Show intro on startup", true, engine.showIntro);
    m.addItem (12, "Intro tick sound (quiet, A1 only)", engine.showIntro, engine.introTick);
    m.addItem (13, "Playful sounds", true, engine.funSounds);
    m.addItem (18, "Tips & hints...");
    m.addItem (43, "Storage...  (disk space, clean up)");
    m.addItem (7, "Reduce animations", true, engine.reduceAnimations);
    m.addItem (46, "Accessibility...  (hear in one ear)", true, engine.ears.active());
    m.addItem (11, "Minimise to tray", true, engine.minimiseToTray);
    m.addItem (45, "Check for updates on startup", Updater::repo().isNotEmpty(), engine.updateCheck);
    m.addSeparator();
    m.addItem (44, updateFound.isNotEmpty() ? "Update to VoxDeck " + updateFound + "..." : String ("Check for updates..."), Updater::repo().isNotEmpty());
    m.addItem (48, "Fix my setup automatically...  (Discord, Voicemeeter, routing)");
    m.addItem (47, "Bug report / diagnostics...  (all settings, copy for support)");
    m.addItem (8, "About VoxDeck...");
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&toolbar.menuBtn), [this] (int r)
    {
        if (r == 1) importFlp (true);
        else if (r == 2) openSettings();
        else if (r == 3) closeAllPluginWindows();
        else if (r == 4) engine.save();
        else if (r == 6) { engine.showIntro = ! engine.showIntro; saveUiState(); engine.markDirty(); }
        else if (r == 7) { engine.reduceAnimations = ! engine.reduceAnimations; Animator::get().enabled = ! engine.reduceAnimations; saveUiState(); engine.markDirty(); repaint(); }
        else if (r == 8) showAbout();
        else if (r == 46) openAccessibility();
        else if (r == 47) openDiagnostics();
        else if (r == 48) runAutoFix();
        else if (r == 44) showUpdates();
        else if (r == 45) { engine.updateCheck = ! engine.updateCheck; saveUiState(); engine.markDirty(); }
        else if (r == 21 || r == 22) setSkin (r - 21);
        else if (r == 14) panic();
        else if (r == 18) openTipsSettings();
        else if (r == 43) openStorage();
        else if (r == 15) exportSettings();
        else if (r == 16) importSettings();
        else if (r == 9) openSoundSettings();
        else if (r == 30) openClipPanel (toolbar.menuBtn);
        else if (r == 31) openScenes (toolbar.menuBtn);
        else if (r == 17) openSettings (1);
        else if (r == 19) showPluginManager (getTopLevelComponent());
        else if (r == 12) { engine.introTick = ! engine.introTick; saveUiState(); engine.markDirty(); }
        else if (r == 13) { engine.funSounds = ! engine.funSounds; saveUiState(); engine.markDirty(); }
        else if (r == 11) { engine.minimiseToTray = ! engine.minimiseToTray; saveUiState(); engine.markDirty(); }
        else if (r == 5) showShortcuts();
        else if (r == 40) Guide::openWizard (*this);
        else if (r == 41) Guide::openTour (*this);
        else if (r == 42) Guide::openGuideFile();
    });
}

//==============================================================================
// Little synthesized interface sounds (played on the A1 preview bus only - never to Discord / B1 / B2).
namespace UiSounds
{
    // a two-note bird chirp: quick upward FM sweeps with a soft decay
    static AudioBuffer<float> chirp (double sr)
    {
        const int n = (int) (sr * 0.34);
        AudioBuffer<float> b (2, n);
        b.clear();
        double ph = 0.0, vib = 0.0;
        struct Note { double at, len, f0, f1; };
        for (auto note : { Note { 0.0, 0.075, 2500.0, 4300.0 }, Note { 0.11, 0.09, 2900.0, 5000.0 }, Note { 0.23, 0.06, 3600.0, 4400.0 } })
        {
            const int s0 = (int) (note.at * sr), len = (int) (note.len * sr);
            for (int i = 0; i < len && s0 + i < n; ++i)
            {
                const double x = (double) i / len;
                const double f = note.f0 + (note.f1 - note.f0) * std::sqrt (x);
                vib += MathConstants<double>::twoPi * 38.0 / sr;
                ph += MathConstants<double>::twoPi * f * (1.0 + 0.02 * std::sin (vib)) / sr;
                const double env = std::sin (MathConstants<double>::pi * std::pow (x, 0.35)) * (1.0 - 0.4 * x);
                const float v = (float) (0.16 * env * std::sin (ph));
                b.addSample (0, s0 + i, v);
                b.addSample (1, s0 + i, v);
            }
        }
        return b;
    }
    // the intro's power-on tick: a soft, short wooden click, very quiet
    static AudioBuffer<float> tick (double sr)
    {
        const int n = (int) (sr * 0.06);
        AudioBuffer<float> b (2, n);
        double ph = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            ph += MathConstants<double>::twoPi * 1450.0 / sr;
            const float atk = (float) jlimit (0.0, 1.0, t / 0.0006);
            const float v = (float) (0.05 * std::exp (-t / 0.010) * std::sin (ph)) * atk;
            b.setSample (0, i, v);
            b.setSample (1, i, v);
        }
        return b;
    }
}

void MainComponent::playUiSound (int which)
{
    const double sr = jmax (8000.0, engine.currentRate());
    engine.soundboard.previewSound (which == 0 ? UiSounds::tick (sr) : UiSounds::chirp (sr), sr);
}

//==============================================================================
// About: the logo, version and credits, then CREDITS / LICENCES / SYSTEM. And somewhere in here, a bird.
// (Click the orange LED at the tip of the emblem five times, or just type "bird".)
namespace
{
    // About > System and the bug report: version, PC, audio, routing and the ROUTING CHECK
    static String systemReport (Engine& engine)
    {
        String s;
        s << "VoxDeck " << JUCEApplication::getInstance()->getApplicationVersion() << "  (built " << __DATE__ << ")\n";
        s << SystemStats::getJUCEVersion() << "\n\n";
        s << "OS:      " << SystemStats::getOperatingSystemName() << (SystemStats::isOperatingSystem64Bit() ? " (64-bit)" : "") << "\n";
        s << "CPU:     " << SystemStats::getCpuModel().trim() << "  -  " << SystemStats::getNumCpus() << " threads\n";
        s << "RAM:     " << String (SystemStats::getMemorySizeInMegabytes() / 1024.0, 1) << " GB\n";
        if (auto* d = Desktop::getInstance().getDisplays().getPrimaryDisplay())
            s << "Display: " << d->totalArea.getWidth() << " x " << d->totalArea.getHeight() << " at " << roundToInt (d->scale * 100.0) << "% scaling\n";
        s << "\n";
        if (auto* d = engine.deviceManager.getCurrentAudioDevice())
        {
            s << "Audio:   " << d->getTypeName() << "  -  " << d->getName() << "\n";
            s << "         " << String (d->getCurrentSampleRate() / 1000.0, 1) << " kHz, " << d->getCurrentBufferSizeSamples() << " samples ("
              << String (d->getCurrentBufferSizeSamples() * 1000.0 / jmax (1.0, d->getCurrentSampleRate()), 1) << " ms)\n";
            const auto L = engine.latency();
            s << "         you hear yourself (A1) after " << String (L.micToA1, 1) << " ms, Discord (B1) after " << String (L.micToB1, 1) << " ms\n";
            s << "         delay parts: buffer " << String (L.block, 1) << " ms per block, driver " << String (L.driver, 1) << " ms, mic FX " << String (L.fxChain, 1) << " ms";
            if (L.bridgeB1 > 0.05) s << ", B1 bridge " << String (L.bridgeB1, 1) << " ms";
            if (L.worstPluginMs > 0.05) s << "\n         biggest plugin delay: " << L.worstPlugin << " (" << String (L.worstPluginMs, 1) << " ms)";
            if (L.estimated) s << "  (estimated)";
            s << "\n";
        }
        else s << "Audio:   no device open\n";
        s << "Dropouts this session: " << engine.glitchCount() << "\n";
        {
            // the routing, so support can see what goes where (and the ROUTING CHECK's verdict)
            const auto& dv = engine.devices;
            auto dev = [] (const String& n) { return n.isEmpty() ? String ("(none)") : n; };
            s << "\nRouting:  " << dv.type << "\n";
            s << "  Mic in:  " << dev (dv.micIn) << "\n";
            s << "  A1 out:  " << (engine.isAsio() ? dv.asioDriver + " (ASIO)" : dev (dv.a1Out)) << "   (what you hear)\n";
            s << "  A2 out:  " << dev (dv.a2Out) << "\n";
            s << "  B1 out:  " << dev (dv.b1Out) << "   (Discord's mic)\n";
            s << "  B2 out:  " << dev (dv.b2Out) << "\n";
            for (int st = 0; st < NumStrips; ++st)
            {
                String routes;
                for (int b = 0; b < NumBuses; ++b) if (engine.strips[st].route[b].load()) routes << engine.buses[b].label << " ";
                s << "  " << engine.strips[st].label.paddedRight (' ', 8) << " -> " << (routes.isEmpty() ? String ("(nothing)") : routes.trimEnd());
                if (isAppStrip (st)) s << "   [" << engine.appSourceLine (st - StripApp1) << "]";
                if (engine.strips[st].mute.load()) s << "  MUTED";
                s << "\n";
            }
            const auto f = engine.routingFacts (! MainComponent::headless);   // one device scan + one app scan, only when this text is made
            s << "  Windows default output: " << dev (f.defaultOut) << "\n";
            s << Engine::routingReport (engine.routingProblems (f));
        }
        return s;
    }
}

namespace
{
    class AboutComp : public Component, private Timer
    {
    public:
        AboutComp (Engine& e, std::function<void()> chirp) : engine (e), onChirp (std::move (chirp))
        {
            setSize (560, 470);
            setWantsKeyboardFocus (true);
            const char* names[] = { "CREDITS", "LICENCES", "SYSTEM" };
            for (int i = 0; i < 3; ++i)
            {
                auto& t = tabs[i];
                t.setButtonText (names[i]);
                t.setClickingTogglesState (true);
                t.setRadioGroupId (4411);
                t.onClick = [this, i] { if (tabs[i].getToggleState()) showTab (i); };
                addAndMakeVisible (t);
            }
            copy.setTooltip ("Copy the system info (handy for bug reports)");
            copy.onClick = [this] { SystemClipboard::copyTextToClipboard (systemText()); copy.setButtonText ("COPIED"); };
            addChildComponent (copy);
            text.setMultiLine (true, true);
            text.setReadOnly (true);
            text.setCaretVisible (false);
            text.setScrollbarsShown (true);
            text.setFont (Style::font (12.5f));
            text.setColour (TextEditor::backgroundColourId, Theme::tone (Colour (0xff111316)));
            text.setColour (TextEditor::outlineColourId, Colours::black);
            text.setColour (TextEditor::focusedOutlineColourId, Colours::black);
            text.setColour (TextEditor::textColourId, Theme::text.withAlpha (0.9f));
            text.setWantsKeyboardFocus (false);
            addAndMakeVisible (text);
            tabs[0].setToggleState (true, dontSendNotification);
            showTab (0);
            bird = ImageCache::getFromMemory (BinaryData::bird_png, BinaryData::bird_pngSize);
        }

        // snapshots: a frozen moment of the easter egg
        void freezeBird (double t) { birdT0 = 0.0; forced = t; }
        void selectTab (int i) { tabs[i].setToggleState (true, dontSendNotification); showTab (i); }

        void visibilityChanged() override
        {
            if (isShowing())
            {
                auto sp = SafePointer<AboutComp> (this);
                MessageManager::callAsync ([sp] { if (sp != nullptr) sp->grabKeyboardFocus(); });
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20, 0);
            r.removeFromTop (header);
            auto row = r.removeFromTop (28);
            for (auto& t : tabs) { t.setBounds (row.removeFromLeft (96)); row.removeFromLeft (4); }
            copy.setBounds (row.removeFromRight (80));
            r.removeFromTop (8);
            text.setBounds (r.withTrimmedBottom (18));
        }

        void paint (Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            Style::brushed (g, r, Colour (0xff2c3036));
            g.setGradientFill (ColourGradient (Colours::transparentBlack, r.getCentreX(), 120.0f, Colours::black.withAlpha (0.45f), r.getX(), r.getBottom(), true));
            g.fillRect (r);
            Style::screws (g, r, 10.0f);

            // emblem with its tip LED (the clickable one)
            auto em = emblemBox();
            Style::logoEmblem (g, em, 0.7f);
            const float led = ledFlash();
            if (led > 0.01f)
            {
                const auto c = tipPoint();
                g.setGradientFill (ColourGradient (Theme::accent2.withAlpha (0.8f * led), c.x, c.y, Theme::accent2.withAlpha (0.0f), c.x + 16.0f, c.y, true));
                g.fillEllipse (Rectangle<float> (32.0f, 32.0f).withCentre (c));
            }

            const float x0 = em.getRight() + 22.0f;
            const float wh = 46.0f;
            Style::logoWordmark (g, { x0, 34.0f, Style::wordmarkWidth (wh) + 4.0f, wh });
            g.setColour (Theme::text);
            g.setFont (Style::font (13.0f, true));
            g.drawText ("A mixer + DAW for your voice on Discord", Rectangle<float> (x0 + 2.0f, 88.0f, r.getRight() - x0, 18.0f), Justification::centredLeft);
            g.setColour (Theme::dim);
            g.setFont (Style::font (11.5f));
            g.drawText ("Voicemeeter-style routing, FL-style workspace, one light app.", Rectangle<float> (x0 + 2.0f, 106.0f, r.getRight() - x0, 16.0f), Justification::centredLeft);
            Style::engraved (g, "Version " + JUCEApplication::getInstance()->getApplicationVersion(), Rectangle<int> ((int) x0 + 2, 132, 200, 16), Justification::centredLeft, 11.5f, Theme::accent2);
            Style::engraved (g, "Developed by Cuppax", Rectangle<int> ((int) x0 + 2, 150, 260, 16), Justification::centredLeft, 12.0f, Theme::text.withAlpha (0.85f));
            // the shelf the tabs sit on
            g.setColour (Colours::black.withAlpha (0.6f));
            g.drawHorizontalLine (header - 8, 20.0f, r.getRight() - 20.0f);
            g.setColour (Colours::white.withAlpha (0.07f));
            g.drawHorizontalLine (header - 7, 20.0f, r.getRight() - 20.0f);
            g.setColour (Theme::dim.withAlpha (0.6f));
            g.setFont (Style::font (9.5f));
            g.drawText ("VST and ASIO are trademarks of Steinberg Media Technologies GmbH.", getLocalBounds().removeFromBottom (18).toFloat(), Justification::centred);
        }

        void paintOverChildren (Graphics& g) override { paintBird (g); }

        void mouseDown (const MouseEvent& e) override
        {
            if (e.position.getDistanceFrom (tipPoint()) > 14.0f) return;
            ledAt = Time::getMillisecondCounterHiRes();
            const auto now = Time::getMillisecondCounter();
            clicks = (now - lastClick < 900) ? clicks + 1 : 1;
            lastClick = now;
            if (clicks >= 5) { clicks = 0; summon(); }
            startTimerHz (60);
        }
        void mouseMove (const MouseEvent& e) override
        {
            setMouseCursor (e.position.getDistanceFrom (tipPoint()) <= 14.0f ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
        }
        bool keyPressed (const KeyPress& k) override
        {
            const auto c = k.getTextCharacter();
            if (! CharacterFunctions::isLetter (c)) return false;
            typed = (typed + String::charToString (c)).toLowerCase().getLastCharacters (4);
            if (typed == "bird") { typed.clear(); summon(); }
            return true;
        }

    private:
        static constexpr int header = 196;
        Rectangle<float> emblemBox() const { return { 32.0f, 30.0f, 128.0f, 128.0f }; }
        Point<float> tipPoint() const { auto em = emblemBox(); return { em.getCentreX(), em.getCentreY() + em.getHeight() * 0.25f }; }
        float ledFlash() const
        {
            if (ledAt <= 0.0) return 0.0f;
            return (float) jmax (0.0, 1.0 - (Time::getMillisecondCounterHiRes() - ledAt) / 300.0);
        }
        double birdTime() const { return forced >= 0.0 ? forced : (Time::getMillisecondCounterHiRes() - birdT0) / 1000.0; }

        void summon()
        {
            if (birdT0 > 0.0 && birdTime() < 3.8) return;   // one bird at a time
            birdT0 = Time::getMillisecondCounterHiRes();
            chirps = 0;
            startTimerHz (60);
        }

        void timerCallback() override
        {
            repaint();
            if (birdT0 > 0.0)
            {
                const double t = birdTime();
                if (chirps == 0 && t > 0.55) { ++chirps; if (onChirp) onChirp(); }
                if (chirps == 1 && t > 1.75) { ++chirps; if (onChirp) onChirp(); }
                if (t > 4.2) birdT0 = 0.0;
            }
            if (birdT0 <= 0.0 && ledFlash() <= 0.0f) stopTimer();
        }

        // pops out of the emblem's tip, lands on the shelf, hops, looks around, then waddles off to the right
        void paintBird (Graphics& g)
        {
            if (birdT0 <= 0.0 && forced < 0.0) return;
            if (! bird.isValid()) return;
            const float t = (float) birdTime();
            const float h = 70.0f, w = h * bird.getWidth() / (float) bird.getHeight();
            const float floorY = (float) header - 8.0f;
            const auto tip = tipPoint();
            const Point<float> land { 488.0f, floorY };   // the empty end of the shelf, right of the credits
            auto ease = [] (float x) { x = jlimit (0.0f, 1.0f, x); return 1.0f - std::pow (1.0f - x, 3.0f); };
            float x = land.x, y = floorY, sx = 1.0f, sy = 1.0f, rot = 0.0f, alpha = 1.0f;
            bool flip = false;
            auto squash = [&] (float since, float amount)   // a landing: squash, then a little overshoot
            {
                if (since < 0.0f || since > 0.22f) return;
                const float k = std::sin (since / 0.22f * MathConstants<float>::pi) * std::exp (-since * 6.0f);
                sy = 1.0f - amount * k; sx = 1.0f + amount * 0.8f * k;
            };
            if (t < 0.5f)
            {
                // out of the tip in an arc, growing as it comes
                const float lin = jlimit (0.0f, 1.0f, t / 0.5f);
                const float p = lin * lin * (3.0f - 2.0f * lin);   // smoothstep: it leaves the LED gently, then flies
                x = tip.x + (land.x - tip.x) * p;
                y = tip.y + (floorY - tip.y) * p - std::sin (p * MathConstants<float>::pi) * 78.0f;
                const float s = 0.15f + 0.85f * ease (lin * 1.4f);
                sx = s; sy = s * (1.0f + 0.15f * (1.0f - p));   // a bit stretched in flight
                rot = (1.0f - p) * -0.6f;
                alpha = jlimit (0.0f, 1.0f, t / 0.08f);
            }
            else if (t < 1.7f)
            {
                // two hops on the spot; looks back at the logo between them
                const float u = t - 0.5f;
                squash (u, 0.28f);
                for (float hopAt : { 0.35f, 0.85f })
                {
                    const float k = (u - hopAt) / 0.3f;
                    if (k > 0.0f && k < 1.0f) y = floorY - std::sin (k * MathConstants<float>::pi) * 18.0f;
                    squash (u - hopAt - 0.3f, 0.2f);
                }
                flip = u > 0.6f && u < 1.0f;
            }
            else
            {
                // waddle off: little hops with a side-to-side rock, picking up speed
                const float u = t - 1.7f;
                x = land.x + u * 90.0f + u * u * 30.0f;
                const float step = std::fmod (u, 0.24f) / 0.24f;
                y = floorY - std::sin (step * MathConstants<float>::pi) * 6.0f;
                rot = 0.12f * std::sin (u / 0.24f * MathConstants<float>::pi);
                if (step < 0.15f) { sy = 0.93f; sx = 1.05f; }
            }
            if (x - w > (float) getWidth()) return;
            // soft shadow on the shelf
            const float lift = jlimit (0.0f, 1.0f, (floorY - y) / 60.0f);
            g.setColour (Colours::black.withAlpha (0.35f * alpha * (1.0f - lift)));
            g.fillEllipse (Rectangle<float> (w * 0.6f * sx * (1.0f - 0.4f * lift), 6.0f).withCentre ({ x, floorY + 1.0f }));
            // the bird, anchored at its feet
            auto tr = AffineTransform::scale (w / (float) bird.getWidth(), h / (float) bird.getHeight())
                     .translated (-w * 0.5f, -h)
                     .scaled ((flip ? -1.0f : 1.0f) * sx, sy)
                     .rotated (rot)
                     .translated (x, y);
            g.setOpacity (alpha);
            g.drawImageTransformed (bird, tr);
            g.setOpacity (1.0f);
        }

        void showTab (int i)
        {
            copy.setVisible (i == 2);
            copy.setButtonText ("COPY");
            if (i == 0)
                text.setText ("VoxDeck " + JUCEApplication::getInstance()->getApplicationVersion() + "\n"
                              "Developed by Cuppax\n\n"
                              "Design, audio engine and interface: Cuppax\n"
                              "Built with the JUCE framework.\n"
                              "VST 2 hosting through FST (Free Studio Technology).\n"
                              "ASIO support through the Steinberg ASIO SDK.\n\n"
                              "Thanks to everyone who tested early builds live on Discord.\n");
            else if (i == 1)
                text.setText ("VoxDeck - (c) Cuppax. Free software under the GNU Affero General Public License v3.\n"
                              "  Source code and licence: https://github.com/Cuppaxx/VoxDeck (LICENSE)\n\n"
                              "Third-party components\n\n"
                              "JUCE 8 (Raw Material Software)\n"
                              "  Used under the AGPLv3 or the JUCE 8 licence. https://juce.com/legal/juce-8-licence/\n\n"
                              "FST - Free Studio Technology (IOhannes m zmoelnig)\n"
                              "  GNU General Public License v3. https://git.iem.at/zmoelnig/FST\n\n"
                              "Steinberg ASIO SDK 2.3.4\n"
                              "  Dual-licensed: Steinberg ASIO licence or GNU GPL v3.\n"
                              "  ASIO is a trademark and software of Steinberg Media Technologies GmbH.\n\n"
                              "RNNoise 0.2 (Jean-Marc Valin, Xiph.Org Foundation, Mozilla, Amazon) - used by VX Denoise\n"
                              "  BSD 3-Clause licence. https://github.com/xiph/rnnoise (libs/rnnoise/COPYING)\n\n"
                              "ONNX Runtime 1.30.0 (Microsoft) - runs the stem separator\n"
                              "  MIT licence. https://github.com/microsoft/onnxruntime (libs/onnxruntime/LICENSE, ThirdPartyNotices.txt)\n\n"
                              "HT-Demucs stem separation model (Meta AI Research; ONNX export by StemSplitio)\n"
                              "  MIT licence. Not bundled: downloaded on first use, only after you agree,\n"
                              "  from https://huggingface.co/StemSplitio/htdemucs-onnx\n\n"
                              "VST is a registered trademark of Steinberg Media Technologies GmbH.\n\n"
                              "Fonts\n"
                              "  VoxDeck draws with fonts that come with Windows (Bahnschrift, Tahoma, Segoe UI).\n"
                              "  No font files are bundled.\n\n"
                              "Full licence texts are included in the source distribution (libs/*/LICENSE*, libs/rnnoise/COPYING, libs/onnxruntime/ThirdPartyNotices.txt).\n");
            else
                text.setText (systemText());
        }

        String systemText() const { return systemReport (engine); }

        Engine& engine;
        std::function<void()> onChirp;
        TextButton tabs[3], copy { "COPY" };
        TextEditor text;
        Image bird;
        double birdT0 = 0.0, forced = -1.0, ledAt = 0.0;
        int clicks = 0, chirps = 0;
        uint32 lastClick = 0;
        String typed;
    };
}

//==============================================================================
// Sound settings: mic input conditioning, per-bus tone / mono / crossfeed / limiter, and quality options.
namespace
{
    class SoundSettingsComp : public Component
    {
    public:
        SoundSettingsComp (Engine& e, std::function<void()> devChanged) : engine (e), devicesChanged (std::move (devChanged))
        {
            auto& mp = engine.micPrep;
            toggle (rumble, "RUMBLE 80 Hz", mp.rumble.load(), [this] (bool on) { engine.micPrep.rumble = on; }, "High-pass at 80 Hz: removes desk thumps, hum and plosive rumble");
            toggle (dc, "DC BLOCK", mp.dcBlock.load(), [this] (bool on) { engine.micPrep.dcBlock = on; }, "Removes DC offset some interfaces add");
            toggle (invert, String::fromUTF8 ("POLARITY \xc3\x98"), mp.invert.load(), [this] (bool on) { engine.micPrep.invert = on; }, "Flip the mic's polarity");
            toggle (gate, "NOISE GATE", mp.gate.load(), [this] (bool on) { engine.micPrep.gate = on; }, "Mutes the mic between words (before the FX chain)");
            knob (gateThr, "THRESHOLD", -90.0, -10.0, 0.5, mp.gateDb.load(), [] (double v) { return String (v, 1) + " dB"; },
                  [this] (double v) { engine.micPrep.gateDb = (float) v; });

            for (int b = 0; b < NumBuses; ++b)
            {
                auto& t = busTabs[b];
                t.setButtonText (engine.buses[b].label);
                t.setClickingTogglesState (true);
                t.setRadioGroupId (771);
                t.setColour (TextButton::buttonOnColourId, b < BusB1 ? Theme::accent : Theme::accent2);
                t.onClick = [this, b] { if (busTabs[b].getToggleState()) selectBus (b); };
                addAndMakeVisible (t);
            }
            auto dB = [] (double v) { return (v > 0.05 ? "+" : "") + String (v, 1) + " dB"; };
            knob (low, "LOW 100", -12.0, 12.0, 0.1, 0.0, dB, [this] (double v) { bus().lowDb = (float) v; });
            knob (mid, "MID 1k", -12.0, 12.0, 0.1, 0.0, dB, [this] (double v) { bus().midDb = (float) v; });
            knob (high, "HIGH 8k", -12.0, 12.0, 0.1, 0.0, dB, [this] (double v) { bus().highDb = (float) v; });
            knob (bal, "BALANCE", -1.0, 1.0, 0.01, 0.0,
                  [] (double v) { return std::abs (v) < 0.005 ? String ("Centre") : String (roundToInt (std::abs (v) * 100.0)) + (v < 0 ? "% L" : "% R"); },
                  [this] (double v) { bus().balance = (float) v; });
            knob (ceil, "CEILING", -12.0, 0.0, 0.1, -1.0, [] (double v) { return String (v, 1) + " dB"; }, [this] (double v) { bus().ceilingDb = (float) v; });
            for (auto* s : { &low, &mid, &high, &bal }) s->setDoubleClickReturnValue (true, 0.0);
            ceil.setDoubleClickReturnValue (true, -1.0);
            toggle (mono, "MONO", false, [this] (bool on) { bus().mono = on; }, "Sum the bus to mono (check how your mix sounds on one speaker)");
            toggle (limiter, "LIMITER", false, [this] (bool on) { bus().limiter = on; }, "Lookahead peak limiter (1.5 ms): nothing on this bus goes over the ceiling");
            crossfeed.addItemList ({ "Crossfeed: off", "Crossfeed: light", "Crossfeed: strong" }, 1);
            crossfeed.setTooltip ("Headphones: blends a little of each side into the other ear, like speakers in a room. Less fatiguing for hard-panned music.");
            crossfeed.onChange = [this] { bus().crossfeed = crossfeed.getSelectedId() - 1; engine.markDirty(); };
            addAndMakeVisible (crossfeed);
            resetBus.onClick = [this]
            {
                auto& s = bus();
                s.lowDb = 0.0f; s.midDb = 0.0f; s.highDb = 0.0f; s.balance = 0.0f; s.mono = false; s.crossfeed = 0; s.limiter = false; s.ceilingDb = -1.0f;
                selectBus (sel);
                engine.markDirty();
            };
            addAndMakeVisible (resetBus);

            rate.addItemList ({ "44.1 kHz", "48 kHz", "88.2 kHz  (less delay per buffer, ~2x CPU)", "96 kHz  (half the delay per buffer, ~2x CPU)" }, 1);
            const double rates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
            for (int i = 0; i < 4; ++i) if (std::abs (engine.devices.sampleRate - rates[i]) < 1.0) rate.setSelectedId (i + 1, dontSendNotification);
            rate.setTooltip ("Sample rate for all devices. Discord and most games run at 48 kHz, so 48 kHz avoids extra resampling. ASIO drivers may override it.");
            rate.onChange = [this]
            {
                const double r[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
                const int i = rate.getSelectedId() - 1;
                if (i < 0 || std::abs (engine.devices.sampleRate - r[i]) < 1.0) return;
                engine.devices.sampleRate = r[i];
                engine.applyDevices();
                engine.markDirty();
                if (devicesChanged) devicesChanged();
                repaint();
            };
            resampler.addItemList ({ "Standard (Lagrange)", "High quality (windowed sinc)" }, 1);
            resampler.setSelectedId (engine.playlist.highQuality.load() ? 2 : 1, dontSendNotification);
            resampler.setTooltip ("How playlist clips are resampled when their rate or pitch differs from the device. Sinc is cleaner and uses a little more CPU.");
            resampler.onChange = [this] { engine.playlist.highQuality = resampler.getSelectedId() == 2; engine.markDirty(); };
            // FLAC (default), WAV 24-bit, OGG Vorbis; the older WAV 16 / 32-bit float only show when a session uses them
            {
                const int cur = engine.recorder.format.load();
                for (int f : { (int) Playlist::RecFlac24, (int) Playlist::RecWav24, (int) Playlist::RecOgg })
                    recFmt.addItem (Playlist::formatName (f), f + 1);
                if (cur == Playlist::RecWav16 || cur == Playlist::RecWav32f) recFmt.addItem (Playlist::formatName (cur), cur + 1);
                recFmt.setSelectedId (cur + 1, dontSendNotification);
            }
            recFmt.setTooltip ("# RECORDING FORMAT\nFor REC takes, pad recordings, Play Area renders and CLIP THAT.\n@g|FLAC 24-bit (lossless)|about 6 MB / min mono\n@d|WAV 24-bit|8.2 MB / min mono\n@d|OGG Vorbis 160 kbps|about 1.2 MB / min\n~Mono sources (your mic) are written mono.");
            recFmt.onChange = [this] { engine.recorder.format = recFmt.getSelectedId() - 1; engine.markDirty(); };
            for (auto* c : { &rate, &resampler, &recFmt }) addAndMakeVisible (c);

            busTabs[BusA1].setToggleState (true, dontSendNotification);
            selectBus (BusA1);
            setSize (600, 520);
        }

        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            auto r = getLocalBounds().toFloat().reduced (4.0f);
            Style::surface (g, r, 6.0f, Theme::panel, false);
            Style::screws (g, r, 8.0f);
            for (auto& s : sections)
            {
                Style::well (g, s.area.toFloat(), 5.0f);
                Style::engraved (g, s.title, s.area.withHeight (16).translated (10, -17), Justification::centredLeft, 10.5f, Theme::dim.brighter (0.2f));
            }
            for (auto& k : knobs)
            {
                auto b = k.s->getBounds();
                Style::engraved (g, k.caption, { b.getX() - 14, b.getY() - 16, b.getWidth() + 28, 14 }, Justification::centred, 9.5f);
                auto val = Rectangle<float> ((float) b.getX() - 8.0f, (float) b.getBottom() + 3.0f, (float) b.getWidth() + 16.0f, 16.0f);
                g.setColour (Theme::vfd); g.fillRoundedRectangle (val, 2.5f);
                g.setColour (Colours::black.withAlpha (0.6f)); g.drawRoundedRectangle (val, 2.5f, 1.0f);
                g.setColour (k.s->isEnabled() ? Theme::accent : Theme::dim);
                g.setFont (Style::font (10.5f, true));
                g.drawText (k.fmt (k.s->getValue()), val.toNearestInt(), Justification::centred);
            }
            g.setColour (Theme::dim);
            g.setFont (Style::font (10.5f));
            for (auto& l : comboLabels) g.drawText (l.text, l.area, Justification::centredLeft);
            g.drawFittedText ("Everything here starts off, so nothing changes until you switch it on. Changes are live and saved with the session.\n"
                              "Running now: " + String (engine.currentRate() / 1000.0, 1) + " kHz, " + String (engine.currentBlock()) + " samples per block, 32-bit float inside.",
                              note, Justification::centredLeft, 3);
        }

        void resized() override
        {
            sections.clear(); comboLabels.clear();
            auto r = getLocalBounds().reduced (18, 14);
            r.removeFromTop (18);
            // MIC INPUT
            auto mic = r.removeFromTop (96);
            sections.add ({ "MIC INPUT  (before the FX chain)", mic });
            {
                auto in = mic.reduced (12, 10);
                gateThr.setBounds (in.removeFromRight (70).withSizeKeepingCentre (48, 48).translated (0, 2));
                in.removeFromRight (8);
                auto row = in.withSizeKeepingCentre (in.getWidth(), 28);
                const int w = (row.getWidth() - 3 * 6) / 4;
                for (auto* b : { &rumble, &dc, &invert, &gate }) { b->setBounds (row.removeFromLeft (w)); row.removeFromLeft (6); }
            }
            r.removeFromTop (26);
            // OUTPUT BUS
            auto out = r.removeFromTop (186);
            sections.add ({ "OUTPUT BUS  (tone, mono, crossfeed, limiter)", out });
            {
                auto in = out.reduced (12, 10);
                auto tabs = in.removeFromTop (26);
                resetBus.setBounds (tabs.removeFromRight (90));
                tabs.removeFromRight (10);
                for (int b = 0; b < NumBuses; ++b) { busTabs[b].setBounds (tabs.removeFromLeft (56)); tabs.removeFromLeft (4); }
                in.removeFromTop (24);
                auto kr = in.removeFromTop (76);
                const int kw = kr.getWidth() / 5;
                int i = 0;
                for (auto* s : { &low, &mid, &high, &bal, &ceil })
                    s->setBounds (Rectangle<int> (kr.getX() + kw * i++, kr.getY(), kw, 52).withSizeKeepingCentre (50, 50));
                in.removeFromTop (6);
                auto tr = in.removeFromTop (28);
                mono.setBounds (tr.removeFromLeft (90)); tr.removeFromLeft (6);
                limiter.setBounds (tr.removeFromLeft (100)); tr.removeFromLeft (12);
                crossfeed.setBounds (tr.removeFromLeft (190));
            }
            r.removeFromTop (26);
            // QUALITY
            auto q = r.removeFromTop (104);
            sections.add ({ "QUALITY", q });
            {
                auto in = q.reduced (12, 8);
                auto line = [&] (ComboBox& cb, const String& label)
                {
                    auto row = in.removeFromTop (26);
                    comboLabels.add ({ label, row.removeFromLeft (150) });
                    cb.setBounds (row.removeFromLeft (260));
                    in.removeFromTop (4);
                };
                line (rate, "Sample rate");
                line (resampler, "Playlist resampling");
                line (recFmt, "Recording format");
            }
            r.removeFromTop (8);
            note = r;
        }

    private:
        BusSound& bus() { return engine.busSound[sel]; }

        void selectBus (int b)
        {
            sel = b;
            auto& s = bus();
            low.setValue (s.lowDb.load(), dontSendNotification);
            mid.setValue (s.midDb.load(), dontSendNotification);
            high.setValue (s.highDb.load(), dontSendNotification);
            bal.setValue (s.balance.load(), dontSendNotification);
            ceil.setValue (s.ceilingDb.load(), dontSendNotification);
            mono.setToggleState (s.mono.load(), dontSendNotification);
            limiter.setToggleState (s.limiter.load(), dontSendNotification);
            crossfeed.setSelectedId (s.crossfeed.load() + 1, dontSendNotification);
            busTabs[b].setToggleState (true, dontSendNotification);
            repaint();
        }

        struct KnobInfo { Slider* s; String caption; std::function<String (double)> fmt; };
        void knob (Slider& s, const String& cap, double lo, double hi, double step, double val,
                   std::function<String (double)> fmt, std::function<void (double)> apply)
        {
            s.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
            s.setRange (lo, hi, step);
            s.setValue (val, dontSendNotification);
            s.onValueChange = [this, &s, apply] { apply (s.getValue()); engine.markDirty(); repaint(); };
            addAndMakeVisible (s);
            knobs.push_back ({ &s, cap, std::move (fmt) });
        }
        void toggle (TextButton& b, const String& text, bool on, std::function<void (bool)> apply, const String& tip)
        {
            b.setButtonText (text);
            b.setClickingTogglesState (true);
            b.setToggleState (on, dontSendNotification);
            b.setColour (TextButton::buttonOnColourId, Theme::accent);
            b.setTooltip (tip);
            b.onClick = [this, &b, apply] { apply (b.getToggleState()); engine.markDirty(); };
            addAndMakeVisible (b);
        }

        Engine& engine;
        std::function<void()> devicesChanged;
        int sel = BusA1;
        TextButton rumble, dc, invert, gate, mono, limiter, resetBus { "RESET BUS" };
        TextButton busTabs[NumBuses];
        Slider gateThr, low, mid, high, bal, ceil;
        ComboBox crossfeed, rate, resampler, recFmt;
        std::vector<KnobInfo> knobs;
        struct Section { String title; Rectangle<int> area; };
        struct ComboLabel { String text; Rectangle<int> area; };
        Array<Section> sections;
        Array<ComboLabel> comboLabels;
        Rectangle<int> note;
    };

    class SoundWindow : public DocumentWindow
    {
    public:
        SoundWindow (Engine& e, Component& centreOn, std::function<void()> devChanged, std::function<void()> closed)
            : DocumentWindow ("Sound settings", Theme::bg, DocumentWindow::closeButton), onClosed (std::move (closed))
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (24);
            setContentOwned (new SoundSettingsComp (e, std::move (devChanged)), true);
            setResizable (false, false);
            centreAroundComponent (&centreOn, getWidth(), getHeight());
            setVisible (true);
            Animator::get().fadeIn (*this, 140);
        }
        void closeButtonPressed() override { if (onClosed) MessageManager::callAsync (onClosed); }
        WindowControlKind findControlAtPoint (Point<float> p) const override { if (auto k = Style::frameKeyAt (*this, p)) return *k; return DocumentWindow::findControlAtPoint (p); }
        bool keyPressed (const KeyPress& k) override
        {
            if (k == KeyPress::escapeKey) { closeButtonPressed(); return true; }
            return DocumentWindow::keyPressed (k);
        }
    private:
        std::function<void()> onClosed;
    };
}

//==============================================================================
namespace
{
    // a small framed tool window that closes itself through a callback
    class ToolWindow : public DocumentWindow
    {
    public:
        ToolWindow (const String& title, Component* content, Component& centreOn, std::function<void()> closed)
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
        WindowControlKind findControlAtPoint (Point<float> p) const override { if (auto k = Style::frameKeyAt (*this, p)) return *k; return DocumentWindow::findControlAtPoint (p); }
    private:
        std::function<void()> onClosed;
    };

    // Find the lowest safe buffer: runs the real device at each size for ~8 s under a synthetic CPU load,
    // counting dropouts, with B1/B2 muted the whole time. Picks the lowest clean size plus one step of headroom.
    class BufferTuner : public Component, private Timer
    {
    public:
        BufferTuner (Engine& e, std::function<void()> devChanged) : engine (e), devicesChanged (std::move (devChanged))
        {
            origBuffer = engine.devices.bufferSize; origSafe = engine.devices.safeMode;
            for (int b : { BusB1, BusB2, BusA2 }) origMute[b] = engine.buses[b].mute.load();
            Array<int> all;
            if (auto* d = engine.deviceManager.getCurrentAudioDevice())
                for (auto s : d->getAvailableBufferSizes()) if (s >= 64 && s <= 1024) all.addIfNotAlreadyThere (s);
            all.sort();
            // keep it short: the classic power-of-two steps the device offers (or up to 5 of whatever it has)
            for (int s : { 64, 128, 256, 512 }) if (all.contains (s)) sizes.add (s);
            if (sizes.size() < 2) { sizes.clear(); for (int i = 0; i < jmin (5, all.size()); ++i) sizes.add (all[i]); }
            go.onClick = [this] { if (running) cancel(); else begin(); };
            addAndMakeVisible (go);
            setSize (520, 300);
        }
        ~BufferTuner() override { if (running) cancel(); }
        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            auto r = getLocalBounds().reduced (18, 14);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("FIND THE LOWEST SAFE BUFFER", r.removeFromTop (22), Justification::centredLeft);
            g.setColour (Theme::accent2); g.setFont (Style::font (12.0f, true));
            g.drawFittedText ("B1 and B2 are muted while this runs - Discord and games hear nothing. It takes about "
                              + String (sizes.size() * 10) + " seconds and puts some load on the CPU on purpose.", r.removeFromTop (34), Justification::centredLeft, 2);
            r.removeFromTop (6);
            g.setFont (Style::font (12.5f, true));
            for (int i = 0; i < sizes.size(); ++i)
            {
                auto row = r.removeFromTop (22);
                const double ms = sizes[i] * 1000.0 / jmax (1.0, engine.currentRate());
                String state = i < results.size() ? (results[i] == 0 ? String ("clean") : String (results[i]) + " dropouts")
                             : (running && i == step ? String ("testing...") : String ("-"));
                g.setColour (i < results.size() ? (results[i] == 0 ? Theme::good : Theme::danger) : Theme::dim);
                g.drawText (String (sizes[i]) + " samples  (" + String (ms, 1) + " ms)", row.removeFromLeft (240), Justification::centredLeft);
                g.drawText (state, row, Justification::centredLeft);
            }
            r.removeFromTop (8);
            g.setColour (Theme::text);
            g.drawFittedText (verdict, r.removeFromTop (40), Justification::centredLeft, 2);
        }
        void resized() override { go.setBounds (getLocalBounds().reduced (18, 14).removeFromBottom (28).removeFromRight (140)); }

    private:
        void begin()
        {
            if (sizes.isEmpty()) { verdict = "This device doesn't offer buffer sizes to choose from."; repaint(); return; }
            running = true; step = -1; results.clear(); verdict = {};
            for (int b : { BusB1, BusB2, BusA2 }) engine.buses[b].mute = true;
            go.setButtonText ("CANCEL");
            next();
            startTimer (100);
        }
        void next()
        {
            stopBurn();
            if (++step >= sizes.size()) { finish(); return; }
            engine.devices.safeMode = false;
            engine.devices.bufferSize = sizes[step];
            engine.applyDevices();
            phaseStart = Time::getMillisecondCounter();
            measuring = false;
            repaint();
        }
        void timerCallback() override
        {
            const auto t = Time::getMillisecondCounter() - phaseStart;
            if (! measuring && t > 1500)
            {
                base = engine.glitchCount();
                startBurn();
                measuring = true;
            }
            else if (measuring && t > 9500)
            {
                results.add (engine.glitchCount() - base);
                next();
            }
        }
        void finish()
        {
            stopTimer();
            stopBurn();
            running = false;
            int clean = -1;
            for (int i = 0; i < results.size(); ++i) if (results[i] == 0) { clean = i; break; }
            if (clean >= 0)
            {
                const int pick = jmin (clean + 1, sizes.size() - 1);   // one step of headroom
                engine.devices.bufferSize = sizes[pick];
                verdict = "Lowest clean size: " + String (sizes[clean]) + ". Using " + String (sizes[pick]) + " (one step of headroom).";
            }
            else
            {
                engine.devices.bufferSize = sizes.getLast();
                engine.devices.safeMode = true;
                verdict = "Every size had dropouts under load - using " + String (sizes.getLast()) + " with Gaming / safe.";
            }
            engine.applyDevices();
            for (int b : { BusB1, BusB2, BusA2 }) engine.buses[b].mute = origMute[b];
            engine.markDirty();
            if (devicesChanged) devicesChanged();
            go.setButtonText ("RUN AGAIN");
            repaint();
        }
        void cancel()
        {
            stopTimer();
            stopBurn();
            running = false;
            engine.devices.bufferSize = origBuffer; engine.devices.safeMode = origSafe;
            engine.applyDevices();
            for (int b : { BusB1, BusB2, BusA2 }) engine.buses[b].mute = origMute[b];
            verdict = "Cancelled - back to your previous buffer.";
            go.setButtonText ("START");
            repaint();
        }
        void startBurn()
        {
            stopFlag = false;
            const unsigned n = jmax (1u, std::thread::hardware_concurrency() / 2);   // a busy game's worth of load
            for (unsigned i = 0; i < n; ++i)
                burners.emplace_back ([this, i] { volatile double x = 1.0 + i; while (! stopFlag.load (std::memory_order_relaxed)) for (int k = 0; k < 10000; ++k) x = std::sqrt (x * 1.0000001 + 0.5); });
        }
        void stopBurn() { stopFlag = true; for (auto& t : burners) t.join(); burners.clear(); }

        Engine& engine;
        std::function<void()> devicesChanged;
        TextButton go { "START" };
        Array<int> sizes, results;
        int step = -1, base = 0, origBuffer = 0;
        bool origSafe = false, running = false, measuring = false;
        bool origMute[NumBuses] {};
        uint32 phaseStart = 0;
        String verdict;
        std::vector<std::thread> burners;
        std::atomic<bool> stopFlag { false };
    };

    // Measure real latency with a loopback cable: a click goes out on A1 and is found on the interface input.
    class LatencyMeter : public Component, private Timer
    {
    public:
        explicit LatencyMeter (Engine& e) : engine (e)
        {
            go.onClick = [this] { if (! running) begin(); };
            addAndMakeVisible (go);
            setSize (520, 270);
        }
        ~LatencyMeter() override { stopTimer(); engine.rtPhase = 0; }
        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            auto r = getLocalBounds().reduced (18, 14);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("MEASURE REAL LATENCY", r.removeFromTop (22), Justification::centredLeft);
            g.setFont (Style::font (12.0f));
            g.setColour (Theme::dim);
            g.drawFittedText ("1. Plug a cable from your interface's output 1 (A1) into input 1 (your mic input).\n"
                              "2. Turn your headphones down: five short clicks play on A1.\n"
                              "Discord and games hear nothing while it runs (B1 / B2 are silent).", r.removeFromTop (64), Justification::topLeft, 4);
            r.removeFromTop (8);
            const auto L = engine.latency();
            g.setColour (Theme::text); g.setFont (Style::font (13.0f, true));
            g.drawText ("Calculated (driver + buffer): " + String (L.driver + L.block * 2.0, 1) + " ms", r.removeFromTop (20), Justification::centredLeft);
            g.setColour (measured > 0 ? Theme::good : Theme::dim);
            g.drawText (measured > 0 ? "Measured round trip: " + String (measured, 1) + " ms  (median of " + String (got.size()) + ")" : status, r.removeFromTop (20), Justification::centredLeft);
        }
        void resized() override { go.setBounds (getLocalBounds().reduced (18, 14).removeFromBottom (28).removeFromRight (140)); }
    private:
        void begin()
        {
            running = true; got.clear(); measured = -1.0; tries = 0;
            status = "Measuring...";
            engine.rtPhase = 1;
            startTimer (60);
            repaint();
        }
        void timerCallback() override
        {
            if (engine.rtPhase.load() != 0) return;
            const auto res = engine.rtResult.load();
            if (res > 0) got.add ((double) res * 1000.0 / jmax (1.0, engine.currentRate()));
            if (++tries < 5) { engine.rtPhase = 1; return; }
            stopTimer();
            running = false;
            if (got.isEmpty()) status = "No click came back - check the cable (output 1 -> input 1) and the input gain.";
            else { std::sort (got.begin(), got.end()); measured = got[got.size() / 2]; }
            repaint();
        }
        Engine& engine;
        TextButton go { "START" };
        bool running = false;
        int tries = 0;
        Array<double> got;
        double measured = -1.0;
        String status { "Not measured yet" };
    };
}

void MainComponent::openBufferTuner()
{
    auto sp = Component::SafePointer<MainComponent> (this);
    toolWin = std::make_unique<ToolWindow> ("Find the lowest safe buffer", new BufferTuner (engine, [sp] { if (sp != nullptr) sp->refreshAll(); }), *this,
                                            [sp] { if (sp != nullptr) sp->toolWin.reset(); });
}

void MainComponent::openLatencyMeter()
{
    auto sp = Component::SafePointer<MainComponent> (this);
    toolWin = std::make_unique<ToolWindow> ("Measure real latency", new LatencyMeter (engine), *this, [sp] { if (sp != nullptr) sp->toolWin.reset(); });
}

//==============================================================================
// Accessibility: for hearing in one ear. Moves everything you hear (A1 / A2) to one ear, or mono to both ears,
// plus a fine balance (EarMix in SoundFx.h). B1 / B2 - what Discord and games hear - are never changed.
// Live, and saved with the session.
namespace
{
    class AccessibilityComp : public Component
    {
    public:
        explicit AccessibilityComp (Engine& e) : engine (e)
        {
            const char* names[] = { "BOTH EARS  (normal)", "BOTH EARS, MONO", "LEFT EAR ONLY", "RIGHT EAR ONLY" };
            const char* tips[] = { "Stereo as usual (the balance below still works)",
                                   "Left and right mixed together, so each ear hears everything",
                                   "Everything you hear, mixed to mono, in your left ear. The right ear is silent.",
                                   "Everything you hear, mixed to mono, in your right ear. The left ear is silent." };
            for (int i = 0; i < 4; ++i)
            {
                auto& b = modes[i];
                b.setButtonText (names[i]);
                b.setTooltip (tips[i]);
                b.setClickingTogglesState (true);
                b.setRadioGroupId (4611);
                b.setColour (TextButton::buttonOnColourId, Theme::accent);
                b.onClick = [this, i] { if (modes[i].getToggleState()) { engine.ears.mode = i; engine.markDirty(); refresh(); } };
                addAndMakeVisible (b);
            }
            bal.setSliderStyle (Slider::LinearHorizontal);
            bal.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
            bal.setRange (-100.0, 100.0, 1.0);
            bal.setDoubleClickReturnValue (true, 0.0);
            bal.setValue (engine.ears.balance.load() * 100.0, dontSendNotification);
            bal.setTooltip ("Fine balance between your ears (double-click: centre). Leaning to one side also folds the stereo in, "
                            "so nothing panned to the quieter side gets lost.");
            bal.onValueChange = [this] { engine.ears.balance = (float) (bal.getValue() / 100.0); engine.markDirty(); repaint(); };
            addAndMakeVisible (bal);
            resetBtn.setTooltip ("Back to normal: both ears, stereo, centred");
            resetBtn.onClick = [this]
            {
                engine.ears.mode = EarMix::Stereo; engine.ears.balance = 0.0f;
                bal.setValue (0.0, dontSendNotification);
                engine.markDirty();
                refresh();
            };
            addAndMakeVisible (resetBtn);
            refresh();
            setSize (520, 350);
        }

        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            Style::surface (g, getLocalBounds().toFloat().reduced (4.0f), 6.0f, Theme::panel, false);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("ACCESSIBILITY", titleArea, Justification::centredLeft);
            g.setColour (Theme::text.withAlpha (0.85f)); g.setFont (Style::font (12.5f));
            g.drawFittedText ("For hearing in one ear: moves everything you hear (A1 / A2) to one ear. What Discord hears isn't changed.",
                              introArea, Justification::topLeft, 2);
            for (auto* w : { &modeWell, &balWell })
                Style::well (g, w->toFloat(), 5.0f);
            Style::engraved (g, "HEAR EVERYTHING IN", modeWell.withHeight (16).translated (10, -17), Justification::centredLeft, 10.5f, Theme::dim.brighter (0.2f));
            Style::engraved (g, "BALANCE  (fine)", balWell.withHeight (16).translated (10, -17), Justification::centredLeft, 10.5f, Theme::dim.brighter (0.2f));

            // the balance readout, VFD style like the Sound settings knobs
            const double v = bal.getValue();
            const auto val = valueArea.toFloat();
            g.setColour (Theme::vfd); g.fillRoundedRectangle (val, 2.5f);
            g.setColour (Colours::black.withAlpha (0.6f)); g.drawRoundedRectangle (val, 2.5f, 1.0f);
            g.setColour (bal.isEnabled() ? Theme::accent : Theme::dim);
            g.setFont (Style::font (11.0f, true));
            g.drawText (! bal.isEnabled() ? String ("-") : std::abs (v) < 0.5 ? String ("Centre") : String (roundToInt (std::abs (v))) + (v < 0 ? "% L" : "% R"),
                        valueArea, Justification::centred);
            g.setColour (Theme::dim); g.setFont (Style::font (10.5f, true));
            auto ends = balLabels;
            g.drawText ("L", ends.removeFromLeft (12), Justification::centredLeft);
            g.drawText ("R", ends.removeFromRight (12), Justification::centredRight);

            const int m = jlimit (0, 3, engine.ears.mode.load());
            const char* now[] = { "Now: stereo in both ears", "Now: mono in both ears", "Now: everything in your left ear", "Now: everything in your right ear" };
            g.setColour (engine.ears.active() ? Theme::accent : Theme::dim); g.setFont (Style::font (12.0f, true));
            g.drawText (now[m], nowArea, Justification::centredLeft);
            g.setColour (Theme::dim); g.setFont (Style::font (11.0f));
            g.drawFittedText ("Only what plays through VoxDeck's A1 / A2 moves. An app playing straight to your headphones (not through VoxDeck) "
                              "isn't changed: for that, turn on Windows' own mono audio (Settings > Accessibility / Ease of Access > Audio). "
                              "Changes are live and saved with your session.", noteArea, Justification::topLeft, 4);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (18, 14);
            titleArea = r.removeFromTop (24);
            resetBtn.setBounds (titleArea.removeFromRight (80).reduced (0, 1));
            introArea = r.removeFromTop (36);
            r.removeFromTop (22);
            modeWell = r.removeFromTop (78);
            {
                auto in = modeWell.reduced (12, 10);
                const int w = (in.getWidth() - 8) / 2;
                auto row1 = in.removeFromTop (26); in.removeFromTop (6);
                auto row2 = in.removeFromTop (26);
                modes[0].setBounds (row1.removeFromLeft (w)); modes[1].setBounds (row1.removeFromRight (w));
                modes[2].setBounds (row2.removeFromLeft (w)); modes[3].setBounds (row2.removeFromRight (w));
            }
            r.removeFromTop (24);
            balWell = r.removeFromTop (46);
            {
                auto in = balWell.reduced (12, 8);
                valueArea = in.removeFromRight (80).withSizeKeepingCentre (80, 18);
                in.removeFromRight (10);
                auto lbl = in.removeFromLeft (14); in.removeFromRight (14);
                balLabels = Rectangle<int> (lbl.getX(), in.getY(), in.getRight() + 14 - lbl.getX(), in.getHeight());
                bal.setBounds (in);
            }
            r.removeFromTop (8);
            nowArea = r.removeFromTop (20);
            noteArea = r;
        }

    private:
        void refresh()
        {
            const int m = jlimit (0, 3, engine.ears.mode.load());
            modes[m].setToggleState (true, dontSendNotification);
            bal.setEnabled (m == EarMix::Stereo || m == EarMix::Mono);   // one ear only: the balance has nothing to do
            repaint();
        }

        Engine& engine;
        TextButton modes[4], resetBtn { "NORMAL" };
        Slider bal;
        Rectangle<int> titleArea, introArea, modeWell, balWell, valueArea, balLabels, nowArea, noteArea;
    };
}

void MainComponent::openAccessibility()
{
    auto sp = Component::SafePointer<MainComponent> (this);
    toolWin = std::make_unique<ToolWindow> ("Accessibility", new AccessibilityComp (engine), *this, [sp] { if (sp != nullptr) sp->toolWin.reset(); });
}

//==============================================================================
// Bug report / diagnostics: everything support needs in one page (system, devices, routing + ROUTING CHECK, what
// Windows plays where, and every saved setting), with COPY / SAVE TO DESKTOP. The Windows user name is hidden in
// paths; plugin state blobs are shortened to their size.
namespace
{
    static String hideUser (String t)
    {
        const auto home = File::getSpecialLocation (File::userHomeDirectory).getFullPathName();
        if (home.length() > 3)
        {
            t = t.replace (home, "%USERPROFILE%", true);
            t = t.replace (home.replaceCharacter ('\\', '/'), "%USERPROFILE%", true);
        }
        return t;
    }

    static void tidySessionXml (XmlElement& x)
    {
        for (int i = x.getNumAttributes(); --i >= 0;)
        {
            const auto v = x.getAttributeValue (i);
            if (v.length() > 160) x.setAttribute (x.getAttributeName (i), "[" + String (v.length()) + " chars]");
        }
        for (auto* c : x.getChildIterator())
        {
            if (c->isTextElement())
            {
                if (c->getText().length() > 160) c->setText ("[" + String (c->getText().length()) + " chars]");
            }
            else tidySessionXml (*c);
        }
    }

    static String diagnosticsText (Engine& engine)
    {
        String s;
        s << "===== VOXDECK BUG REPORT =====\n"
          << "Made " << Time::getCurrentTime().toString (true, true, false, true) << "\n\n";
        s << "===== SYSTEM, AUDIO AND ROUTING =====\n" << systemReport (engine) << "\n";

        s << "===== AUDIO DEVICES WINDOWS HAS =====\n";
        s << "Playback (outputs):\n";
        for (auto& n : engine.outputNames()) s << "  " << n << "\n";
        s << "Recording (inputs):\n";
        for (auto& n : engine.inputNames()) s << "  " << n << "\n";
        s << "Per-app capture (Windows 10 2004+): " << (AppCap::isSupported() ? "yes" : "NO") << "\n\n";

        s << "===== APPS PLAYING SOUND, AND WHERE =====\n";
        {
            const auto f = engine.routingFacts (! MainComponent::headless);
            if (! f.appsKnown) s << "  (not read)\n";
            else if (f.appDevices.empty()) s << "  (no app has sound open)\n";
            for (size_t i = 0; i < f.appDevices.size(); ++i)
            {
                const auto& [exe, devs] = f.appDevices[i];
                const auto idle = i < f.appIdleDevices.size() ? f.appIdleDevices[i].second : StringArray();
                s << "  " << exe.paddedRight (' ', 24) << " -> " << (devs.isEmpty() ? String ("(nothing playing now)") : "PLAYING: " + devs.joinIntoString (", "));
                if (! idle.isEmpty()) s << "   | idle: " << idle.joinIntoString (", ");
                s << "\n";
            }
            s << "Voicemeeter running: " << (f.voicemeeter.isEmpty() ? String ("no") : f.voicemeeter.joinIntoString (", ")) << "\n";
        }
        s << "\n===== APP STRIPS =====\n";
        for (int a = 0; a < NumApps; ++a)
            s << "  " << engine.strips[StripApp1 + a].label.paddedRight (' ', 8) << " " << engine.appSourceLine (a)
              << "  |  " << engine.appStatus (a) << "\n";
        s << "\n===== EVERY SETTING (the saved session) =====\n";
        if (auto x = engine.buildSession())
        {
            tidySessionXml (*x);
            s << x->toString (XmlElement::TextFormat().withoutHeader());
        }
        else s << "  (couldn't build it)\n";
        s << "\nSession file: " << engine.sessionFile().getFullPathName() << "\n";
        return hideUser (s);
    }

    class DiagnosticsComp : public Component
    {
    public:
        explicit DiagnosticsComp (Engine& e) : engine (e)
        {
            text.setMultiLine (true, true);
            text.setReadOnly (true);
            text.setCaretVisible (false);
            text.setScrollbarsShown (true);
            text.setFont (Font (FontOptions ("Consolas", 12.5f, Font::plain)));
            text.setColour (TextEditor::backgroundColourId, Theme::tone (Colour (0xff111316)));
            text.setColour (TextEditor::outlineColourId, Colours::black);
            text.setColour (TextEditor::focusedOutlineColourId, Colours::black);
            text.setColour (TextEditor::textColourId, Theme::text.withAlpha (0.9f));
            addAndMakeVisible (text);

            copy.setTooltip ("Copy the whole report, then paste it to whoever is helping you (Discord, GitHub)");
            copy.onClick = [this] { SystemClipboard::copyTextToClipboard (report); copy.setButtonText ("COPIED"); };
            save.setTooltip ("Save the report as a .txt file on your desktop, to send as a file");
            save.onClick = [this]
            {
                auto f = File::getSpecialLocation (File::userDesktopDirectory)
                             .getNonexistentChildFile ("VoxDeck bug report " + Time::getCurrentTime().formatted ("%Y-%m-%d %H%M"), ".txt", false);
                const bool ok = f.replaceWithText (report);
                save.setButtonText (ok ? "SAVED" : "COULDN'T SAVE");
                if (ok) f.revealToUser();
            };
            issue.setTooltip ("Open VoxDeck's GitHub issues page in your browser (copy the report first and paste it in)");
            issue.onClick = [] { URL ("https://github.com/Cuppaxx/VoxDeck/issues/new").launchInDefaultBrowser(); };
            refreshBtn.setTooltip ("Read everything again");
            refreshBtn.onClick = [this] { refresh(); };
            for (auto* b : { &copy, &save, &issue, &refreshBtn }) addAndMakeVisible (b);
            setSize (820, 600);
            refresh();
        }

        void refresh()
        {
            report = diagnosticsText (engine);
            problems = (int) engine.routingProblems (engine.routingFacts (false)).size();
            text.setText (report, false);
            text.moveCaretToTop (false);
            copy.setButtonText ("COPY ALL");
            save.setButtonText ("SAVE TO DESKTOP");
            repaint();
        }

        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            Style::surface (g, getLocalBounds().toFloat().reduced (4.0f), 6.0f, Theme::panel, false);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("BUG REPORT / DIAGNOSTICS", titleArea, Justification::centredLeft);
            g.setFont (Style::font (12.5f));
            g.setColour (problems > 0 ? Theme::danger : Theme::good);
            g.drawText (problems > 0 ? String (problems) + " routing problem" + (problems > 1 ? "s" : "") + " found (listed under ROUTING CHECK)"
                                     : String ("Routing check: no problems found"), titleArea, Justification::centredRight);
            g.setColour (Theme::text.withAlpha (0.8f));
            g.drawFittedText ("Everything VoxDeck knows about your setup. COPY ALL or SAVE TO DESKTOP and send it to whoever helps you. "
                              "Your Windows user name is hidden; device and app names are included.", introArea, Justification::topLeft, 2);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16, 12);
            titleArea = r.removeFromTop (22);
            introArea = r.removeFromTop (34);
            auto bar = r.removeFromBottom (30);
            r.removeFromBottom (8);
            text.setBounds (r);
            copy.setBounds (bar.removeFromLeft (120)); bar.removeFromLeft (8);
            save.setBounds (bar.removeFromLeft (150)); bar.removeFromLeft (8);
            issue.setBounds (bar.removeFromLeft (170));
            refreshBtn.setBounds (bar.removeFromRight (100));
        }

    private:
        Engine& engine;
        TextEditor text;
        TextButton copy { "COPY ALL" }, save { "SAVE TO DESKTOP" }, issue { "REPORT ON GITHUB" }, refreshBtn { "REFRESH" };
        String report;
        int problems = 0;
        Rectangle<int> titleArea, introArea;
    };
}

String MainComponent::bugReportText (Engine& e) { return diagnosticsText (e); }

Image MainComponent::renderBugReport (Engine& e)
{
    DiagnosticsComp comp (e);
    comp.resized();
    return comp.createComponentSnapshot (comp.getLocalBounds());
}

void MainComponent::openDiagnostics()
{
    auto sp = Component::SafePointer<MainComponent> (this);
    toolWin = std::make_unique<ToolWindow> ("Bug report / diagnostics", new DiagnosticsComp (engine), *this, [sp] { if (sp != nullptr) sp->toolWin.reset(); });
}

//==============================================================================
// Fix my setup automatically (Engine::autoFixSetup, EngineFix.cpp): what VoxDeck changed, what's left for you
namespace
{
    class FixResultComp : public Component
    {
    public:
        FixResultComp (const Engine::FixReport& r, const File& backup, std::function<void()> close) : onClose (std::move (close))
        {
            String t;
            t << "VOXDECK CHANGED:\n";
            if (r.changed.isEmpty()) t << "  Nothing - VoxDeck's own routing was already right.\n";
            for (auto& c : r.changed) t << "  - " << c << "\n";
            t << "\nYOU STILL NEED TO:\n";
            if (r.youDo.isEmpty()) t << "  Nothing.\n";
            for (int i = 0; i < r.youDo.size(); ++i) t << "  " << (i + 1) << ". " << r.youDo[i] << "\n\n";
            if (backup != File())
                t << "\nYour settings from before are kept in " << backup.getFileName() << " (Menu > Import settings... brings them back).\n";
            report = t;
            count = r.changed.size();
            text.setMultiLine (true, true);
            text.setReadOnly (true);
            text.setCaretVisible (false);
            text.setScrollbarsShown (true);
            text.setFont (Font (FontOptions (13.0f)));
            text.setColour (TextEditor::backgroundColourId, Theme::tone (Colour (0xff111316)));
            text.setColour (TextEditor::outlineColourId, Colours::black);
            text.setColour (TextEditor::focusedOutlineColourId, Colours::black);
            text.setColour (TextEditor::textColourId, Theme::text.withAlpha (0.92f));
            text.setText (report, false);
            text.moveCaretToTop (false);
            addAndMakeVisible (text);
            sound.setTooltip ("Windows > Settings > System > Sound: pick your headphones under Output");
            sound.onClick = [] { Process::openDocument ("ms-settings:sound", {}); };
            sound.setVisible (r.soundSettings);
            addChildComponent (sound);
            copy.setTooltip ("Copy this list (to keep it, or to send it to whoever helps you)");
            copy.onClick = [this] { SystemClipboard::copyTextToClipboard (report); copy.setButtonText ("COPIED"); };
            ok.onClick = [this] { if (onClose) MessageManager::callAsync (onClose); };   // not from inside the click: it deletes us
            addAndMakeVisible (copy);
            addAndMakeVisible (ok);
            setSize (700, 520);
        }

        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            Style::surface (g, getLocalBounds().toFloat().reduced (4.0f), 6.0f, Theme::panel, false);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("FIX MY SETUP", titleArea, Justification::centredLeft);
            g.setFont (Style::font (12.5f));
            g.setColour (count > 0 ? Theme::good : Theme::text.withAlpha (0.8f));
            g.drawText (count > 0 ? String (count) + (count == 1 ? " change" : " changes") : String ("no changes needed"), titleArea, Justification::centredRight);
            g.setColour (Theme::text.withAlpha (0.8f));
            g.drawFittedText ("VoxDeck fixed what it can by itself. The rest is in Windows, Discord or Voicemeeter - VoxDeck can't change those for you.",
                              introArea, Justification::topLeft, 2);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16, 12);
            titleArea = r.removeFromTop (22);
            introArea = r.removeFromTop (34);
            auto bar = r.removeFromBottom (30);
            r.removeFromBottom (8);
            text.setBounds (r);
            if (sound.isVisible()) { sound.setBounds (bar.removeFromLeft (260)); bar.removeFromLeft (8); }
            copy.setBounds (bar.removeFromLeft (100));
            ok.setBounds (bar.removeFromRight (100));
        }

    private:
        std::function<void()> onClose;
        TextEditor text;
        TextButton sound { "OPEN WINDOWS SOUND SETTINGS" }, copy { "COPY" }, ok { "OK" };
        String report;
        int count = 0;
        Rectangle<int> titleArea, introArea;
    };
}

void MainComponent::runAutoFix (bool ask)
{
    auto sp = Component::SafePointer<MainComponent> (this);
    auto fix = [sp]
    {
        if (sp == nullptr) return;
        auto& mc = *sp;
        // the current setup, written now and kept next to the session (Storage keeps the newest 10 session.before-*.xml)
        mc.engine.saveAll();
        const auto sess = mc.engine.sessionFile();
        File backup;
        if (sess.existsAsFile())
        {
            backup = sess.getSiblingFile ("session.before-fix-" + Time::getCurrentTime().formatted ("%Y-%m-%d-%H%M%S") + ".xml");
            if (! sess.copyFileTo (backup)) backup = File();
        }
        const auto report = mc.engine.autoFixSetup (mc.engine.routingFacts (true));
        if (report.needsApply) mc.engine.applyDevices();
        mc.refreshAll();
        if (! report.changed.isEmpty()) mc.engine.save();
        mc.toolWin = std::make_unique<ToolWindow> ("Fix my setup", new FixResultComp (report, backup, [sp] { if (sp != nullptr) sp->toolWin.reset(); }), mc,
                                                   [sp] { if (sp != nullptr) sp->toolWin.reset(); });
    };
    if (! ask) { fix(); return; }
    AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Fix my setup automatically?",
        "This sets DESKTOP / DISCORD / SPOTIFY to per-app capture, fixes routing problems and makes your mic mono. "
        "Your plugins and sounds aren't touched. A backup of your settings is kept.",
        "FIX IT", "CANCEL", this,
        ModalCallbackFunction::create ([fix] (int ok) { if (ok != 0) fix(); }));
}

void MainComponent::openSoundSettings()
{
    if (soundWin != nullptr) { soundWin->toFront (true); return; }
    auto sp = Component::SafePointer<MainComponent> (this);
    soundWin = std::make_unique<SoundWindow> (engine, *this, [sp] { if (sp != nullptr) sp->refreshAll(); },
                                              [sp] { if (sp != nullptr) sp->soundWin.reset(); });
}

Image MainComponent::renderAbout (double birdTime, int tab)
{
    AboutComp comp (engine, nullptr);
    comp.setLookAndFeel (&lnf);
    comp.selectTab (tab);
    if (birdTime >= 0.0) comp.freezeBird (birdTime);
    comp.resized();
    auto img = comp.createComponentSnapshot (comp.getLocalBounds());
    comp.setLookAndFeel (nullptr);
    return img;
}

Image MainComponent::renderControlSettings()
{
    ControlUi::ControlSettingsComp comp (engine);
    comp.setLookAndFeel (&lnf);
    comp.resized();
    auto img = comp.createComponentSnapshot (comp.getLocalBounds());
    comp.setLookAndFeel (nullptr);
    return img;
}

Image MainComponent::renderSoundSettings()
{
    SoundSettingsComp comp (engine, nullptr);
    comp.setLookAndFeel (&lnf);
    comp.resized();
    auto img = comp.createComponentSnapshot (comp.getLocalBounds());
    comp.setLookAndFeel (nullptr);
    return img;
}

void MainComponent::setSkin (int s)
{
    if (s == Theme::skin) return;
    const auto map = Theme::setSkin (s);
    lnf.refreshColours();
    // colours components captured with setColour, here and in every open window
    Theme::remapColours (*this, map);
    for (int i = Desktop::getInstance().getNumComponents(); --i >= 0;)
        if (auto* c = Desktop::getInstance().getComponent (i))
        {
            Theme::remapColours (*c, map);
            c->sendLookAndFeelChange();
            c->repaint();
        }
    sendLookAndFeelChange();
    if (auto* top = getTopLevelComponent()) top->repaint();
    resized();
    repaint();
    saveUiState();
    engine.markDirty();
    toolbar.setHint (Theme::classic() ? "Classic look" : "Studio look");
}

void MainComponent::showUpdates (bool autoInstall)
{
    if (headless) return;
    DialogWindow::LaunchOptions o;
    auto sp = Component::SafePointer<MainComponent> (this);
    o.content.setOwned (new UpdateComp ([sp] { if (sp != nullptr) sp->engine.save(); }, autoInstall));
    o.dialogTitle = "VoxDeck updates";
    o.dialogBackgroundColour = Theme::bg;
    o.useNativeTitleBar = false;
    o.resizable = false;
    o.componentToCentreAround = this;
    o.launchAsync();
}

void MainComponent::startUpdateCheck()
{
    // a quiet look at GitHub a little after startup (at most every 6 h); only says something when there IS an update
    if (headless) return;
    Thread::launch ([] { Updater::cleanOldDownloads(); });   // the setup of an update that's now installed: ~46 MB in %TEMP%
    if (! engine.updateCheck || Updater::repo().isEmpty()) return;
    auto sp = Component::SafePointer<MainComponent> (this);
    Timer::callAfterDelay (25000, [sp]
    {
        if (sp == nullptr || headless || ! sp->engine.updateCheck) return;
        Updater::checkInBackground ([sp] (const Updater::Release& r)
        {
            if (sp == nullptr || ! r.ok || ! (r.version > Updater::current())) return;
            sp->updateFound = r.version.toString();
            // One click installs it: download, install, restart - no menu, no GitHub. (A dev copy builds instead, so just point to the menu.)
            if (Updater::isDeveloperCopy())
                sp->toast ("VoxDeck " + sp->updateFound + " is out: Menu > Update to VoxDeck " + sp->updateFound, 0, 8.0);
            else
                sp->toastAction ("VoxDeck " + sp->updateFound + " is ready - one click installs it", "INSTALL",
                                 [sp] { if (sp != nullptr) sp->showUpdates (true); }, 1, 30.0);
        });
    });
}

void MainComponent::showAbout()
{
    DialogWindow::LaunchOptions o;
    auto sp = Component::SafePointer<MainComponent> (this);
    o.content.setOwned (new AboutComp (engine, [sp] { if (sp != nullptr && sp->engine.funSounds) sp->playUiSound (1); }));
    o.dialogTitle = "About VoxDeck";
    o.dialogBackgroundColour = Theme::bg;
    o.useNativeTitleBar = false;
    o.resizable = false;
    o.componentToCentreAround = this;
    o.launchAsync();
}

//==============================================================================
void MainComponent::saveUiState()
{
    auto x = std::make_unique<XmlElement> ("UI");
    x->setAttribute ("view", centerView);
    x->setAttribute ("mode", mode);
    x->setAttribute ("deck", deckOpen);
    x->setAttribute ("drawer", drawerWanted);
    x->setAttribute ("panes", String (plOn ? "1" : "0") + (rackOn ? "1" : "0") + (drawerOn ? "1" : "0"));
    x->setAttribute ("rackW", rackW);
    x->setAttribute ("drawerH", drawerH);
    x->setAttribute ("arrRack", arrRack);
    x->setAttribute ("boardRack", boardRack);
    x->setAttribute ("rackPos", rackPos);
    x->setAttribute ("rackH", rackH);
    x->setAttribute ("browser", browserOn);
    x->setAttribute ("mixer", mixerOn);
    x->setAttribute ("fx", fxOn);
    x->setAttribute ("rack", board.rackView);
    x->setAttribute ("zoom", playlist.pxPerBeat);
    x->setAttribute ("trackH", playlist.trackH);
    x->setAttribute ("intro", engine.showIntro);
    x->setAttribute ("skin", Theme::skin);
    x->setAttribute ("introTick", engine.introTick);
    x->setAttribute ("funSounds", engine.funSounds);
    x->setAttribute ("reduceAnim", engine.reduceAnimations);
    x->setAttribute ("minToTray", engine.minimiseToTray);
    x->setAttribute ("updateCheck", engine.updateCheck);
    x->setAttribute ("recSrc", engine.recordSource.load());
    x->setAttribute ("metroSound", engine.metro.sound.load());
    x->setAttribute ("metroVol", (double) engine.metro.volumeDb.load());
    x->setAttribute ("metroAccent", engine.metro.accent.load());
    x->setAttribute ("metroCountIn", engine.metroCountIn.load());
    x->setAttribute ("metroOnlyRec", engine.metroOnlyRec.load());
    Guide::writeUiState (*x);   // wizardDone / tourDone
    engine.uiState = std::move (x);
}

void MainComponent::loadUiState()
{
    if (engine.uiState == nullptr)
    {
        // first run on a short screen: start with the mixer folded so the playlist has room
        if (auto* d = Desktop::getInstance().getDisplays().getPrimaryDisplay())
            mixerOn = d->userArea.getHeight() >= 900;
    }
    if (auto* x = engine.uiState.get())
    if (x->hasAttribute ("skin") && x->getIntAttribute ("skin") != Theme::skin)
    {
        const auto map = Theme::setSkin (x->getIntAttribute ("skin"));
        lnf.refreshColours();
        Theme::remapColours (*this, map);
    }
    if (auto* x = engine.uiState.get())
    {
        centerView = jlimit (0, 2, x->getIntAttribute ("view", centerView));
        const auto panes = x->getStringAttribute ("panes");
        if (panes.length() == 3) { plOn = panes[0] == '1'; rackOn = panes[1] == '1'; drawerOn = panes[2] == '1'; }
        else   // older sessions had one view at a time: keep the playlist and add what they were looking at
        {
            plOn = true;
            rackOn = centerView == ToolbarComp::ViewRack;
            drawerOn = centerView == ToolbarComp::ViewPlayArea;
        }
        rackW = jlimit (280, 900, x->getIntAttribute ("rackW", rackW));
        arrRack = x->getBoolAttribute ("arrRack", true);      // older sessions: the rack beside the playlist, as before
        boardRack = x->getBoolAttribute ("boardRack", true);
        rackPos = jlimit ((int) RackRight, (int) RackAbove, x->getIntAttribute ("rackPos", RackRight));
        rackH = jlimit (140, 900, x->getIntAttribute ("rackH", rackH));
        drawerH = jlimit (200, 900, x->getIntAttribute ("drawerH", drawerH));
        if (drawerH == 340) drawerH = 290;   // the old default: the compact Play Area needs less, the playlist gets it
        browserOn = x->getBoolAttribute ("browser", browserOn);
        mixerOn = x->getBoolAttribute ("mixer", mixerOn);
        fxOn = x->getBoolAttribute ("fx", fxOn);
        board.setRackView (x->getBoolAttribute ("rack", true));
        if (x->hasAttribute ("mode"))
        {
            mode = jlimit (0, (int) ToolbarComp::NumModes - 1, x->getIntAttribute ("mode", ToolbarComp::ModeArrange));
            deckOpen = x->getBoolAttribute ("deck", false);
            drawerWanted = x->getBoolAttribute ("drawer", false);
        }
        else   // from the pane layout of older builds
        {
            mode = (! plOn && (rackOn || drawerOn)) ? ToolbarComp::ModeBoard : ToolbarComp::ModeArrange;
            deckOpen = mixerOn;
            drawerWanted = drawerOn;
        }
        playlist.pxPerBeat = jlimit (2.0, 200.0, x->getDoubleAttribute ("zoom", playlist.pxPerBeat));
        playlist.trackH = jlimit (24, 120, x->getIntAttribute ("trackH", playlist.trackH));
        engine.showIntro = x->getBoolAttribute ("intro", true);
    engine.introTick = x->getBoolAttribute ("introTick", false);
    engine.funSounds = x->getBoolAttribute ("funSounds", true);
        engine.reduceAnimations = x->getBoolAttribute ("reduceAnim", false);
        engine.minimiseToTray = x->getBoolAttribute ("minToTray", false);
        engine.updateCheck = x->getBoolAttribute ("updateCheck", true);
        engine.recordSource = jlimit (0, 4, x->getIntAttribute ("recSrc", 0));
        engine.metro.sound = jlimit (0, Metronome::NumSounds - 1, x->getIntAttribute ("metroSound", 0));
        engine.metro.volumeDb = (float) jlimit (-30.0, 6.0, x->getDoubleAttribute ("metroVol", -6.0));
        engine.metro.accent = x->getBoolAttribute ("metroAccent", true);
        engine.metroCountIn = x->getBoolAttribute ("metroCountIn", false);
        engine.metroOnlyRec = x->getBoolAttribute ("metroOnlyRec", false);
    }
    Animator::get().enabled = ! engine.reduceAnimations;
    if (engine.uiState == nullptr) { mode = ToolbarComp::ModeMix; deckOpen = true; }   // first run: start on the mixer
    applyMode();
    drawerShown = drawerOn ? 1.0f : 0.0f;
    resized();
}

void MainComponent::updateHint()
{
    // FL-style hint bar: whatever is under the mouse explains itself
    auto* c = Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
    String hint;
    for (auto* p = c; p != nullptr && hint.isEmpty(); p = p->getParentComponent())
        if (auto* tc = dynamic_cast<TooltipClient*> (p)) hint = tc->getTooltip();
    if (c != nullptr && hint.isEmpty())
        if (auto* tv = c->findParentComponentOfClass<TreeView>())
            if (auto* item = tv->getItemAt (tv->getLocalPoint (nullptr, Desktop::getMousePosition()).y))
                hint = item->getTooltip();
    hint = hint.replaceCharacters ("\n", " ").replace ("  ", " ");
    if (hint != lastHint) { lastHint = hint; toolbar.setHint (hint); }
}

void MainComponent::timerCallback()
{
    ++frameCount;
    // hidden in the tray or minimised: the audio keeps going, but don't spend CPU on drawing
    if (countingIn && engine.countInDone.exchange (false)) { countingIn = false; startPlayback(); }
    extrasTick();   // mic safety events: also while hidden or behind a game
    if (! isShowing() && ! headless)
    {
        if (getTimerInterval() != 250) startTimer (250);
        Animator::get().finishAll();
        return;
    }
    // something else (a game) is in front: ~10 fps, and skip the eye candy so the game and the audio get the CPU
    if (const int dirty = engine.actions.takeUiDirty())   // MIDI / the remote API changed something: show it
    {
        if ((dirty & Actions::Registry::DirtyMixer) != 0) { refreshAll(); chain.syncToggles(); chain2.syncToggles(); }
        if ((dirty & Actions::Registry::DirtyPads) != 0) board.syncPads();
    }
    const bool background = ! headless && ! Process::isForegroundProcess();
    if (background != wasBackground) { wasBackground = background; RtThread::setMessageThreadBackground (background); }
    if (background)
    {
        if (getTimerInterval() != 100) startTimer (100);
        Animator::get().finishAll();
        toolbar.tick();
        if (mixerOn) { for (auto* s : strips) s->tick(); for (auto* b : buses) b->tick(); }
        else miniMixer.tick();
        if (playlist.isVisible()) playlist.tick();
        return;
    }
    toastComp.tick();
    storageTick();
    coachChip.tick();
    {
        // interfaces come and go (unplugged, driver restarted, rate changed in its own panel): say so, keep running
        static int seenRestarts = 0, seenReconnects = 0;
        static uint32 lostShownAt = 0;
        if (engine.deviceLost.load())
        {
            if (Time::getMillisecondCounter() - lostShownAt > 6000)
            {
                lostShownAt = Time::getMillisecondCounter();
                tip ("device-lost", Tips::RoutingWarnings, engine.lostDeviceName + " is gone - VoxDeck keeps running silent and reconnects when it's back", 3, 5.5);
            }
        }
        if (engine.deviceReconnects.load() != seenReconnects)
        {
            seenReconnects = engine.deviceReconnects.load();
            tip ("device-back", Tips::Toasts, engine.lostDeviceName + " is back", 1, 3.0);
            refreshAll();
        }
        if (engine.deviceRestarts.load() != seenRestarts)
        {
            seenRestarts = engine.deviceRestarts.load();
            tip ("driver-restart", Tips::Toasts, "The driver restarted the interface (" + engine.restartInfo + ") - VoxDeck followed", 0, 4.0);
            if (hwOut) hwOut->refresh();
        }
    }
    if (startupNotice.isNotEmpty() && frameCount > 20) { tip (startupNoticeId, Tips::TourFirstRun, startupNotice, startupNoticeKind, 8.0); startupNotice.clear(); }
    auto& anim = Animator::get();
    {
        const float target = drawerOn ? 1.0f : 0.0f;
        if (drawerShown != target)
        {
            drawerShown = anim.enabled ? drawerShown + (target - drawerShown) * 0.32f : target;
            if (std::abs (drawerShown - target) < 0.01f) drawerShown = target;
            resized();
        }
    }
    const bool animating = anim.busy() || drawerShown != (drawerOn ? 1.0f : 0.0f);
    if (animating) anim.tick();   // hover glows, fades: driven from this frame timer
    const bool padsPlaying = board.isVisible() && anim.enabled && engine.soundboard.numPlaying() > 0;
    const bool smooth = (playlist.isVisible() && engine.playlist.isPlaying() && anim.enabled) || animating || padsPlaying;
    const int interval = smooth ? 16 : 33;
    if (getTimerInterval() != interval) startTimer (interval);
    static int frame = 0;
    if (smooth && (++frame & 1) != 0) { if (playlist.isVisible()) playlist.tick(); if (padsPlaying) board.tick(); return; }   // odd frames: playhead, pads, animations

    toolbar.tick();
    if (mixerOn)
    {
        for (auto* s : strips) s->tick();
        for (auto* b : buses) b->tick();
        if (hwOut) hwOut->tick();
    }
    else miniMixer.tick();
    if (board.isVisible()) board.tick();
    if (playlist.isVisible()) playlist.tick();
    if (chain.isVisible()) chain.tick();
    if (chain2.isVisible()) chain2.tick();
    if (browser.isVisible()) browser.tick();
    static int n = 0;
    if (++n % 4 == 0) updateHint();
    if (n % 300 == 0) saveUiState();
}

void MainComponent::paint (Graphics& g)
{
    // deep background with a faint teal light falling from the top-left
    auto b = getLocalBounds().toFloat();
    g.setGradientFill (ColourGradient (Theme::bg2, 0.0f, 0.0f, Theme::bg, 0.0f, b.getBottom(), false));
    g.fillAll();
    g.setGradientFill (ColourGradient (Theme::accent.withAlpha (0.05f), 0.0f, 0.0f, Theme::accent.withAlpha (0.0f), b.getWidth() * 0.45f, b.getHeight() * 0.35f, true));
    g.fillRect (b);

    if (! mixerOn) return;
    // Voicemeeter-style section frames with small caps titles
    auto section = [&g] (Rectangle<int> area, const String& name)
    {
        if (area.isEmpty()) return;
        auto fr = area.toFloat();
        if (Theme::classic())
        {
            // Voicemeeter-style: a lighter steel frame with a title band
            g.setColour (Theme::bg2.brighter (0.05f));
            g.fillRoundedRectangle (fr, 5.0f);
            g.setColour (Theme::panel.withAlpha (0.9f));
            g.fillRoundedRectangle (fr.withHeight (19.0f), 5.0f);
            g.fillRect (fr.withTrimmedTop (10.0f).withHeight (9.0f));
            g.setColour (Theme::line.withAlpha (0.7f));
            g.drawRoundedRectangle (fr.reduced (0.5f), 5.0f, 1.0f);
        }
        else
        {
            g.setColour (Colours::black.withAlpha (0.28f));
            g.fillRoundedRectangle (fr, 14.0f);
            g.setColour (Colours::white.withAlpha (0.035f));
            g.drawRoundedRectangle (fr.reduced (0.5f), 14.0f, 1.0f);
        }
        g.setColour (Theme::dim);
        g.setFont (uiFont (11.0f, true));
        g.drawText (name, area.reduced (14, 5).removeFromTop (14), Justification::centredLeft);
    };
    section (hwInSection, "HARDWARE INPUT");
    section (virtInSection, "VIRTUAL INPUTS");
    section (masterSection, "MASTER SECTION");
}

void MainComponent::resized()
{
    if (shortcuts.isVisible()) shortcuts.setBounds (getLocalBounds());
    if (toastComp.isVisible()) toastComp.setCentrePosition (getWidth() / 2, getHeight() - 42);
    if (coachChip.isVisible()) coachChip.place();
    auto r = getLocalBounds();
    toolbar.setBounds (r.removeFromTop (46));
    r.reduce (8, 0);
    r.removeFromTop (6);

    for (auto* s : strips) s->setVisible (mixerOn);
    for (auto* b : buses) b->setVisible (mixerOn);
    hwOut->setVisible (mixerOn);
    miniMixer.setVisible (! mixerOn);

    if (mixerOn)
    {
        // ---- top row, Voicemeeter order: HARDWARE INPUT | VIRTUAL INPUTS | HARDWARE OUT
        // MIX gives the deck room to breathe; elsewhere it's compact above the workspace
        const bool mixMode = mode == ToolbarComp::ModeMix;
        auto topRow = r.removeFromTop (mixMode ? jlimit (262, 440, (int) ((getHeight() - 46) * 0.46f)) : jlimit (262, 330, (int) ((getHeight() - 46) * 0.34f)));
        const bool dense = Theme::classic();   // Classic: Voicemeeter-dense strips, the room goes to HARDWARE OUT
        const int pad = dense ? 4 : 6, titleH = 20, gap = dense ? 2 : 4, minOut = 250;
        const int stripsAvail = topRow.getWidth() - minOut - 10 - 10 - 4 * pad - 4 * gap;
        const int unit = dense ? jlimit (78, 108, stripsAvail / 6) : jlimit (88, 136, stripsAvail / 6);
        hwInSection = topRow.removeFromLeft (2 * unit + gap + 2 * pad);
        topRow.removeFromLeft (8);
        virtInSection = topRow.removeFromLeft (4 * unit + 3 * gap + 2 * pad);
        topRow.removeFromLeft (8);
        hwOut->setBounds (topRow);
        auto place = [&] (Rectangle<int> sec, std::initializer_list<int> ids)
        {
            auto in = sec.reduced (pad, 0).withTrimmedTop (titleH).withTrimmedBottom (pad - 2);
            for (int id : ids) { strips[id]->setBounds (in.removeFromLeft (unit)); in.removeFromLeft (gap); }
        };
        place (hwInSection, { StripMic, StripAux });
        place (virtInSection, { StripApp1, StripApp2, StripApp3, StripSounds });

        r.removeFromTop (6);
        masterSection = r.removeFromTop (getHeight() >= 860 ? 100 : 94);
        auto in = masterSection.reduced (pad, 0).withTrimmedTop (titleH - 2).withTrimmedBottom (pad - 2);
        const int bw = (in.getWidth() - 3 * gap) / NumBuses;
        for (int b = 0; b < NumBuses; ++b) { buses[b]->setBounds (in.removeFromLeft (bw)); in.removeFromLeft (gap); }
        foldDeck.setVisible (! mixMode);
        foldDeck.setBounds (masterSection.getRight() - 84, masterSection.getY() + 1, 78, 18);
    }
    else
    {
        hwInSection = virtInSection = masterSection = {};
        foldDeck.setVisible (false);
        miniMixer.setBounds (r.removeFromTop (36));
    }

    // ---- workspace
    r.removeFromTop (6);
    r.removeFromBottom (8);
    browser.setVisible (browserOn);
    chain.setVisible (fxOn);
    chain2.setVisible (false);
    if (browserOn) { browser.setBounds (r.removeFromLeft (jlimit (200, 280, getWidth() / 6))); r.removeFromLeft (4); }
    if (mode == ToolbarComp::ModeMix || mode == ToolbarComp::ModeFx)
    {
        // MIX: the inserts under the deck; FX: the inserts full size. One primary area, nothing else.
        const bool fxMode = mode == ToolbarComp::ModeFx;
        chain2.setVisible (fxMode);
        if (fxMode)
        {
            // both inserts full size, side by side
            chain2.setBounds (r.removeFromRight (r.getWidth() / 2 - 2));
            r.removeFromRight (4);
        }
        chain.setBounds (r);
        board.setVisible (false); playlist.setVisible (false); playArea.setVisible (false);
        rackSplit->setVisible (false); drawerSplit->setVisible (false); rackSplitH->setVisible (false);
        return;
    }

    // Play Area: a drawer along the bottom that slides open; on its own it takes the whole middle.
    // The panes above keep their minimum (the playlist: header, ruler and a track and a half) unless the drawer would
    // drop under its own 200 px, where its waveform stops being usable.
    const bool topPanes = plOn || rackOn;
    const int topMin = plOn ? (rackOn && rackPos >= RackBelow ? 300 : 150) : 140;
    const int drawerFull = topPanes ? jlimit (jmin (200, r.getHeight()), jmax (200, r.getHeight() - topMin), drawerH) : r.getHeight();
    const int dh = roundToInt (drawerFull * drawerShown);
    playArea.setVisible (dh > 6);
    drawerSplit->setVisible (dh > 6 && topPanes);
    if (dh > 6)
    {
        auto d = r.removeFromBottom (jmin (dh, r.getHeight()));
        if (topPanes) drawerSplit->setBounds (d.removeFromTop (7));
        playArea.setBounds (d.withHeight (jmax (d.getHeight(), drawerFull - (topPanes ? 7 : 0))).withBottomY (d.getBottom()));
    }
    // channel rack docked beside the playlist - right or left - or stacked above / below it (or alone)
    board.setVisible (rackOn);
    const int plMinH = 150, rackMinH = 140;
    const bool wantStack = rackPos == RackBelow || rackPos == RackAbove;
    const bool stacked = rackOn && plOn && wantStack && r.getHeight() >= plMinH + 7 + rackMinH;   // too short: side by side until there's room
    rackSplit->setVisible (rackOn && plOn && ! stacked);
    rackSplitH->setVisible (stacked);
    if (rackOn)
    {
        if (plOn && stacked)
        {
            const int rh = jlimit (rackMinH, jmax (rackMinH, r.getHeight() - 7 - plMinH), rackH);   // the playlist keeps its minimum
            const bool above = rackPos == RackAbove;
            board.setBounds (above ? r.removeFromTop (rh) : r.removeFromBottom (rh));
            rackSplitH->setBounds (above ? r.removeFromTop (7) : r.removeFromBottom (7));
        }
        else if (plOn)
        {
            const bool left = rackPos == RackLeft || rackPos == RackAbove;
            const int rw = jlimit (280, jmax (280, r.getWidth() - jmax (360, r.getWidth() / 2)), rackW);   // the playlist keeps room
            board.setBounds (left ? r.removeFromLeft (rw) : r.removeFromRight (rw));
            rackSplit->setBounds (left ? r.removeFromLeft (7) : r.removeFromRight (7));
        }
        else board.setBounds (r);
    }
    playlist.setVisible (plOn);
    if (plOn) playlist.setBounds (r);
    if (stacked != rackStacked) { rackStacked = stacked; board.setDockState (plOn, rackStacked); }
}

//==============================================================================
// Toasts: one consistent pill at the bottom centre for anything that just happened (saved, imported, panic...).
void ToastComp::show (const String& t, int k, double seconds, const String& tipId, int cat,
                      const String& actionLabel, std::function<void()> action)
{
    text = t; kind = k; hold = seconds; id = tipId; category = cat;
    actionText = actionLabel; onAction = std::move (action);
    shownAt = Time::getMillisecondCounterHiRes();
    setAlpha (1.0f);
    setVisible (true);
    toFront (false);
    if (auto* p = getParentComponent())
    {
        auto f = Style::font (12.5f, true);
        const int links = 2 * 58 + 12;   // HIDE  TIPS
        const int act = actionText.isNotEmpty() ? jmax (76, (int) GlyphArrangement::getStringWidth (Style::font (11.0f, true), actionText) + 26) + 8 : 0;
        const int w = jmin (p->getWidth() - 40, (int) GlyphArrangement::getStringWidth (f, text) + 64 + links + act);
        setBounds (Rectangle<int> (w, 34).withCentre ({ p->getWidth() / 2, p->getHeight() - 42 }));
    }
    if (Animator::get().enabled) Animator::get().fadeIn (*this, 140);
    repaint();
}

void ToastComp::tick()
{
    if (! isVisible()) return;
    const double age = (Time::getMillisecondCounterHiRes() - shownAt) / 1000.0;
    if (isMouseOver (true)) { shownAt = Time::getMillisecondCounterHiRes() - 400.0; setAlpha (1.0f); return; }   // reading / reaching for a link: hold it
    if (age > hold + 0.35) { setVisible (false); return; }
    if (age > hold) setAlpha ((float) jlimit (0.0, 1.0, 1.0 - (age - hold) / 0.35));
}

void ToastComp::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const auto col = kind == 1 ? Theme::good : kind == 2 ? Theme::accent2 : kind == 3 ? Theme::danger : Theme::accent;
    g.setColour (Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (r.translated (0.0f, 2.0f), r.getHeight() * 0.5f);
    g.setGradientFill (ColourGradient (Theme::tone (Colour (0xf4262a30)), 0.0f, r.getY(), Theme::tone (Colour (0xf4121417)), 0.0f, r.getBottom(), false));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (col.withAlpha (0.55f));
    g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.5f, 1.0f);
    Style::led (g, Rectangle<float> (9.0f, 9.0f).withCentre ({ r.getX() + 18.0f, r.getCentreY() }), col, 1.0f);
    // the two quiet links on the right: this tip's "Don't show again", and its category in Settings > Tips & hints
    auto lr = getLocalBounds().reduced (10, 8);
    tipsRect = lr.removeFromRight (58);
    lr.removeFromRight (4);
    hideRect = id.isNotEmpty() ? lr.removeFromRight (58) : Rectangle<int>();
    actionRect = Rectangle<int>();
    if (actionText.isNotEmpty())
    {
        lr.removeFromRight (6);
        actionRect = lr.removeFromRight (jmax (70, (int) GlyphArrangement::getStringWidth (Style::font (11.0f, true), actionText) + 24));
    }
    const auto mouse = getMouseXYRelative();
    auto link = [&] (Rectangle<int> b, const String& t)
    {
        if (b.isEmpty()) return;
        const bool hot = b.contains (mouse) && isMouseOver (true);
        g.setColour (Colours::white.withAlpha (hot ? 0.14f : 0.06f));
        g.fillRoundedRectangle (b.toFloat(), 3.0f);
        g.setColour (hot ? Theme::text : Theme::dim);
        g.setFont (Style::font (10.5f, true));
        g.drawText (t, b, Justification::centred);
    };
    link (hideRect, "HIDE THIS");
    link (tipsRect, "TIPS...");
    if (! actionRect.isEmpty())   // the bright action button (e.g. INSTALL)
    {
        const bool hot = actionRect.contains (mouse) && isMouseOver (true);
        const auto ac = kind == 1 ? Theme::good : Theme::accent;
        g.setColour (ac.withAlpha (hot ? 1.0f : 0.85f));
        g.fillRoundedRectangle (actionRect.toFloat(), 4.0f);
        g.setColour (Theme::ink);
        g.setFont (Style::font (11.0f, true));
        g.drawText (actionText, actionRect, Justification::centred);
    }
    const int rightEdge = ! actionRect.isEmpty() ? actionRect.getX()
                        : ! hideRect.isEmpty()   ? hideRect.getX()
                        :                          tipsRect.getX();
    g.setColour (Theme::text);
    g.setFont (Style::font (12.5f, true));
    g.drawText (text, r.withTrimmedLeft (32.0f).withRight ((float) rightEdge - 8.0f), Justification::centredLeft, true);
}

void ToastComp::mouseDown (const MouseEvent& e) { clickAt (e.getPosition()); }

bool ToastComp::clickAt (Point<int> p)
{
    if (! actionRect.isEmpty() && actionRect.contains (p)) { setVisible (false); if (onAction) onAction(); return true; }
    if (hideRect.contains (p)) { Tips::get().dismiss (id); setVisible (false); return true; }
    if (tipsRect.contains (p)) { setVisible (false); if (onOpenTips) onOpenTips (category); return true; }
    return false;
}

//==============================================================================
// Keyboard shortcuts: press ? or F1. Grouped, with key caps; any key or click closes it.
namespace
{
    struct ShortcutGroup { const char* title; std::vector<std::pair<String, String>> rows; };

    static std::vector<ShortcutGroup> shortcutGroups (Engine& e)
    {
        auto key = [] (const Hotkey& k) { return k.isSet() ? k.toString() : String ("(not set)"); };
        return {
            { "WORKSPACE", { { "F9", "MIX - the full mixer" }, { "F6", "BOARD - pads / channel rack" }, { "F5", "ARRANGE - playlist" },
                             { "F8", "FX - both insert chains" }, { "F7", "Play Area drawer" }, { "Alt+F8", "Browser on / off" } } },
            { "TRANSPORT", { { "Space", "Stop a preview, or play / stop the playlist" }, { "Ctrl+S", "Save now" } } },
            { "SAFETY", { { "F12", "PANIC: stop every sound, mute the mic" }, { "Pause", "PANIC (same)" } } },
            { "GLOBAL HOTKEYS  (work in games)", { { key (e.micMuteKey), "Mic mute" }, { key (e.stopAllKey), "Stop all sounds" },
                                                   { key (e.pttKey), "Push-to-talk (hold)" }, { key (e.ptmKey), "Push-to-mute (hold)" },
                                                   { key (e.panicKey), "Panic" }, { key (e.clip.key), "Clip That: save the last seconds" },
                                                   { "SCENES key", "Recall a scene (set the key per scene)" },
                                                   { "QUICK FX keys", "Echo / reverb / pitch / pan / behind on-off (set in the QUICK FX panel)" } } },
            { "PLAYLIST", { { "Ctrl+B", "Duplicate selection" }, { "Del", "Delete" }, { "Ctrl+Z / Ctrl+Y", "Undo / redo" },
                            { "Ctrl+A", "Select all" }, { "Ctrl+wheel", "Zoom" }, { "Alt+wheel", "Track height" },
                            { "Shift+drag edge", "Fade" }, { "Alt+drag", "No snap" }, { "Ctrl+drag", "Copy" } } },
            { "THIS HELP", { { "? / F1", "Show shortcuts" }, { "Esc", "Close" } } },
        };
    }

    static void keyCap (Graphics& g, Rectangle<float> r, const String& t)
    {
        g.setColour (Colours::black.withAlpha (0.8f));
        g.fillRoundedRectangle (r.translated (0.0f, 1.5f), 3.0f);
        g.setGradientFill (ColourGradient (Theme::panel2.brighter (0.18f), 0.0f, r.getY(), Theme::panel2.darker (0.3f), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Colours::white.withAlpha (0.16f));
        g.drawHorizontalLine ((int) r.getY() + 1, r.getX() + 3.0f, r.getRight() - 3.0f);
        g.setColour (Colours::black.withAlpha (0.9f));
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
        g.setColour (Theme::text);
        g.setFont (Style::font (11.0f, true));
        g.drawText (t, r, Justification::centred, true);
    }
}

void ShortcutOverlay::paint (Graphics& g)
{
    g.fillAll (Colours::black.withAlpha (0.62f));
    const auto groups = shortcutGroups (engine);
    auto panel = getLocalBounds().toFloat().withSizeKeepingCentre (jmin (860.0f, getWidth() - 40.0f), jmin (560.0f, getHeight() - 40.0f));
    Style::shadow (g, panel, 8.0f, 14.0f, 0.8f);
    Style::brushed (g, panel, Colour (0xff2a2e34));
    g.setColour (Colours::black);
    g.drawRect (panel, 1.0f);
    Style::screws (g, panel, 9.0f);
    auto in = panel.reduced (26.0f, 18.0f);
    Style::engraved (g, "KEYBOARD SHORTCUTS", in.removeFromTop (24.0f).toNearestInt(), Justification::centredLeft, 15.0f, Theme::text);
    g.setColour (Theme::dim);
    g.setFont (Style::font (11.5f));
    g.drawText ("Any key or click closes this.", in.removeFromTop (16.0f), Justification::centredLeft);
    in.removeFromTop (10.0f);

    // two columns, groups flow down
    const float colW = (in.getWidth() - 24.0f) * 0.5f;
    Rectangle<float> cols[2] = { in.withWidth (colW), in.withTrimmedLeft (colW + 24.0f) };
    int c = 0;
    for (auto& grp : groups)
    {
        const float need = 24.0f + grp.rows.size() * 24.0f + 8.0f;
        if (cols[c].getHeight() < need && c == 0) c = 1;
        auto& col = cols[c];
        auto head = col.removeFromTop (20.0f);
        g.setColour (Theme::accent);
        g.setFont (Style::display (11.5f));
        g.drawText (grp.title, head, Justification::centredLeft);
        g.setColour (Colours::white.withAlpha (0.07f));
        g.drawHorizontalLine ((int) head.getBottom(), head.getX(), head.getRight());
        col.removeFromTop (4.0f);
        for (auto& [k, what] : grp.rows)
        {
            auto row = col.removeFromTop (24.0f);
            const float kw = jmax (40.0f, GlyphArrangement::getStringWidth (Style::font (11.0f, true), k) + 16.0f);
            keyCap (g, row.removeFromLeft (jmax (120.0f, kw)).withWidth (kw).reduced (0.0f, 3.0f), k);
            g.setColour (Theme::text.withAlpha (0.9f));
            g.setFont (Style::font (12.0f));
            g.drawText (what, row.withTrimmedLeft (10.0f), Justification::centredLeft, true);
        }
        col.removeFromTop (8.0f);
    }
}

void ShortcutOverlay::close()
{
    setVisible (false);
    if (auto* p = getParentComponent()) p->grabKeyboardFocus();
}

//==============================================================================
// AUTO-DUCK panel (the DUCK key in HARDWARE OUT): while you talk, the chosen strips drop.
namespace
{
    class DuckPanel : public Component, private Timer
    {
    public:
        explicit DuckPanel (Engine& e) : engine (e)
        {
            auto& d = engine.duck;
            on.setClickingTogglesState (true);
            on.setToggleState (d.on.load(), dontSendNotification);
            on.setColour (TextButton::buttonOnColourId, Theme::accent);
            on.onClick = [this] { engine.duck.on = on.getToggleState(); engine.markDirty(); };
            addAndMakeVisible (on);
            slider (depth, "DEPTH", -30.0, -3.0, d.depthDb.load(), " dB", [this] (double v) { engine.duck.depthDb = (float) v; });
            slider (thr, "WHEN MIC IS OVER", -70.0, -10.0, d.thresholdDb.load(), " dB", [this] (double v) { engine.duck.thresholdDb = (float) v; });
            slider (att, "ATTACK", 2.0, 200.0, d.attackMs.load(), " ms", [this] (double v) { engine.duck.attackMs = (float) v; });
            slider (rel, "RELEASE", 50.0, 3000.0, d.releaseMs.load(), " ms", [this] (double v) { engine.duck.releaseMs = (float) v; });
            att.setSkewFactorFromMidPoint (30.0);
            rel.setSkewFactorFromMidPoint (500.0);
            for (int s = 1; s < NumStrips; ++s)
            {
                auto* t = targets.add (new TextButton (engine.strips[s].label));
                t->setClickingTogglesState (true);
                t->setToggleState (d.target[s].load(), dontSendNotification);
                t->setColour (TextButton::buttonOnColourId, Theme::accent2);
                t->onClick = [this, t, s] { engine.duck.target[s] = t->getToggleState(); engine.markDirty(); };
                addAndMakeVisible (t);
            }
            setSize (380, 262);
            startTimerHz (30);
        }
        void paint (Graphics& g) override
        {
            if (! *engineAlive) return;
            auto r = getLocalBounds().reduced (12);
            Style::engraved (g, "AUTO-DUCK", r.removeFromTop (20), Justification::centredLeft, 13.0f, Theme::text);
            g.setColour (Theme::dim);
            g.setFont (Style::font (11.0f));
            g.drawText ("While you talk, the strips you pick get quieter.", getLocalBounds().reduced (12).withTrimmedTop (20).removeFromTop (14), Justification::centredLeft);
            g.setFont (Style::font (10.5f, true));
            g.setColour (Theme::dim);
            for (auto& [s, name] : std::initializer_list<std::pair<Slider*, const char*>> { { &depth, "DEPTH" }, { &thr, "WHEN MIC IS OVER" }, { &att, "ATTACK" }, { &rel, "RELEASE" } })
                g.drawText (name, s->getBounds().translated (0, -13).withHeight (12), Justification::centredLeft);
            g.drawText ("DUCK THESE", targetsArea.translated (0, -14).withHeight (12), Justification::centredLeft);
            // live gain reduction
            auto m = grArea.toFloat();
            Style::well (g, m, 2.0f);
            const float gr = jlimit (0.0f, 1.0f, -engine.duck.nowDb.load() / 30.0f);
            g.setColour (Theme::accent2);
            g.fillRect (m.reduced (2.0f).withWidth ((m.getWidth() - 4.0f) * gr));
            g.setColour (Theme::text);
            g.setFont (Style::font (10.5f, true));
            g.drawText ("GR " + String (engine.duck.nowDb.load(), 1) + " dB", m.toNearestInt(), Justification::centred);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            auto top = r.removeFromTop (20);
            on.setBounds (top.removeFromRight (64).withHeight (22));
            r.removeFromTop (20);
            auto row = [&r] { r.removeFromTop (14); return r.removeFromTop (22); };
            auto a = row();
            depth.setBounds (a.removeFromLeft (a.getWidth() / 2 - 6)); a.removeFromLeft (12); thr.setBounds (a);
            auto b = row();
            att.setBounds (b.removeFromLeft (b.getWidth() / 2 - 6)); b.removeFromLeft (12); rel.setBounds (b);
            r.removeFromTop (16);
            targetsArea = r.removeFromTop (26);
            auto t = targetsArea;
            const int w = (t.getWidth() - (targets.size() - 1) * 4) / jmax (1, targets.size());
            for (auto* x : targets) { x->setBounds (t.removeFromLeft (w)); t.removeFromLeft (4); }
            r.removeFromTop (12);
            grArea = r.removeFromTop (18);
        }
    private:
        void slider (Slider& s, const char*, double lo, double hi, double v, const String& suffix, std::function<void (double)> fn)
        {
            s.setSliderStyle (Slider::LinearHorizontal);
            s.setTextBoxStyle (Slider::TextBoxRight, false, 58, 18);
            s.setRange (lo, hi, 0.5);
            s.setValue (v, dontSendNotification);
            s.setTextValueSuffix (suffix);
            s.onValueChange = [this, &s, fn] { fn (s.getValue()); engine.markDirty(); };
            addAndMakeVisible (s);
        }
        void timerCallback() override { if (! *engineAlive) { stopTimer(); return; } repaint (grArea); }
        Engine& engine;
        std::shared_ptr<bool> engineAlive = engine.alive;   // after engine: initialised from it
        TextButton on { "ON" };
        Slider depth, thr, att, rel;
        OwnedArray<TextButton> targets;
        Rectangle<int> targetsArea, grArea;
    };
}

//==============================================================================
// CLIP THAT / mic safety / scenes (see docs/extras.md)
void MainComponent::clipThat()
{
    auto& c = engine.clip;
    if (! c.on.load()) { toast ("CLIP THAT is off. Right-click the CLIP key to turn it on.", 2, 3.5); return; }
    c.format = engine.recorder.format.load();
    Component::SafePointer<MainComponent> sp (this);
    c.saveAsync (Playlist::recordingsFolder(), [sp] (File f, double secs)
    {
        if (sp == nullptr) return;
        if (! f.existsAsFile()) { sp->toast ("Nothing to clip yet: the buffer is still empty", 2, 3.5); return; }
        sp->toast ("Clipped " + String (roundToInt (secs)) + " s " + String (CharPointer_UTF8 ("\xe2\x86\x92")) + " Recordings", 1, 3.5);
        sp->browser.refreshRecordings();
        sp->toolbar.setHint ("Saved to Recordings: " + f.getFileName());
    });
    if (hwOut) hwOut->flashClip();
}

void MainComponent::openClipPanel (Component& from)
{
    CallOutBox::launchAsynchronously (std::make_unique<ClipPanel> (engine, [this] { clipThat(); }, [] { Playlist::recordingsFolder().startAsProcess(); }),
                                      from.getScreenBounds(), nullptr);
}

void MainComponent::openScenes (Component& from)
{
    CallOutBox::launchAsynchronously (std::make_unique<ScenesPanel> (engine, [this] { refreshAll(); }), from.getScreenBounds(), nullptr);
}

void MainComponent::extrasTick()
{
    auto& sf = engine.safety;
    if (const int me = sf.mutedEvents.load(); me != seenMutedEvents)
    {
        seenMutedEvents = me;
        tip ("muted-talking", Tips::MicSafety, "You're talking while muted", 2, 3.5);
        if (sf.mutedTone.load() && ! headless)
        {
            const double sr = jmax (8000.0, engine.currentRate());
            engine.soundboard.previewSound (makeMutedTone (sr), sr);   // A1 only: nobody else hears it
        }
    }
    LevelCoach::Inputs in;
    in.clipRawEvents = sf.clipRawEvents.load(); in.clipChainEvents = sf.clipChainEvents.load();
    in.b1ShortLufs = engine.lufsShort.load();
    in.talking = sf.talking.load();
    in.micMuted = engine.strips[StripMic].mute.load() || engine.micGated.load();
    in.autoLevelOn = sf.level.on.load();
    in.rawPeakDb = sf.rawPeakDb.load(); in.chainPeakDb = sf.chainPeakDb.load();
    const auto h = coach.update (Time::getMillisecondCounterHiRes(), in);
    if (h.kind != CoachHint::None && sf.coach.load() && Tips::get().allowed (Tips::MicCoaching, "coach:" + String ((int) h.kind)))
    {
        if (headless) headlessLog.add ("coach: " + h.text + " [" + h.fixLabel + "]");
        coachChip.show (h);
    }
}

void MainComponent::applyCoachFix (const CoachHint& h)
{
    auto& mic = engine.strips[StripMic];
    switch (h.fix)
    {
        case CoachHint::LowerMicFader: mic.gainDb = jlimit (-60.0f, 12.0f, mic.gainDb.load() - 3.0f); toast ("Mic fader " + String (mic.gainDb.load(), 1) + " dB", 1); break;
        case CoachHint::RaiseMicFader: mic.gainDb = jlimit (-60.0f, 12.0f, mic.gainDb.load() + 6.0f); toast ("Mic fader " + String (mic.gainDb.load(), 1) + " dB", 1); break;
        case CoachHint::AutoLevelOn:   engine.safety.level.on = true; toast ("AUTO-LEVEL on: your voice is levelled toward -16 LUFS on B1", 1); break;
        case CoachHint::OpenSoundSettings: if (! headless) Process::openDocument ("ms-settings:sound", {}); break;
        default: break;
    }
    engine.markDirty();
    refreshAll();
}

void MainComponent::extrasDemo()
{
    // snapshots: the new UI in its interesting states (nothing here touches a real device)
    engine.soundboard.normOn = true;
    engine.soundboard.normTargetLufs = -18.0f;
    engine.soundboard.refreshNormalize();
    board.updateNormBar (true);
    engine.scenes.ensureStarters();
    if (! engine.scenes.scenes.empty()) engine.scenes.currentId = engine.scenes.scenes.front().id;
    StringArray labels;
    for (int a = 0; a < NumApps; ++a) labels.add (engine.strips[StripApp1 + a].label);
    engine.clip.resolveFriends (labels, StripApp1);
    engine.clip.configure (48000.0);
    engine.strips[StripMic].mute = true;
    engine.safety.talkingMuted = true;
    CoachHint h;
    h.kind = CoachHint::TooQuiet; h.fix = CoachHint::AutoLevelOn;
    h.text = "You're quiet on Discord (-34 LUFS, aim for about -18 to -16).";
    h.fixLabel = "TURN ON AUTO-LEVEL";
    coachChip.show (h, 600.0);
    toast ("Clipped 60 s " + String (CharPointer_UTF8 ("\xe2\x86\x92")) + " Recordings", 1, 600.0);
    refreshAll();
    extrasRefresh();
}

void MainComponent::extrasRefresh()
{
    board.updateNormBar (true);
    if (hwOut) hwOut->tick();
    for (auto* s : strips) s->tick();   // the MIC strip's QUICK FX light
    miniMixer.tick();
    repaint();
}

Image MainComponent::renderExtrasPanel (int which)
{
    std::unique_ptr<Component> comp;
    if (which == 0) comp = std::make_unique<ClipPanel> (engine, nullptr, nullptr);
    else comp = std::make_unique<ScenesPanel> (engine, nullptr);
    comp->setLookAndFeel (&lnf);
    comp->resized();
    auto panel = comp->createComponentSnapshot (comp->getLocalBounds());
    comp->setLookAndFeel (nullptr);
    Image out (Image::ARGB, panel.getWidth(), panel.getHeight(), true);
    {
        Graphics g (out);
        g.fillAll (Theme::panel);
        g.drawImageAt (panel, 0, 0);
    }
    return out;
}

void MainComponent::toast (const String& text, int kind, double seconds, bool essential)
{
    if (! essential && ! Tips::get().allowed (Tips::Toasts)) return;
    if (headless) { headlessLog.add ("toast: " + text); }
    toastComp.show (text, kind, seconds, {}, Tips::Toasts);
}

void MainComponent::toastAction (const String& text, const String& actionLabel, std::function<void()> action, int kind, double seconds)
{
    if (headless) { headlessLog.add ("toast: " + text + " [" + actionLabel + "]"); return; }
    toastComp.show (text, kind, seconds, {}, Tips::Toasts, actionLabel, std::move (action));   // always shown: it's an action, not a tip
}

bool MainComponent::tip (const String& id, Tips::Category cat, const String& text, int kind, double seconds)
{
    if (! Tips::get().allowed (cat, id)) return false;
    if (headless) { headlessLog.add ("tip [" + id + "]: " + text); }
    toastComp.show (text, kind, seconds, id, cat);
    return true;
}

void MainComponent::showShortcuts()
{
    shortcuts.setBounds (getLocalBounds());
    shortcuts.setVisible (true);
    shortcuts.toFront (true);
    if (Animator::get().enabled) Animator::get().fadeIn (shortcuts, 160);
    shortcuts.grabKeyboardFocus();
}

void MainComponent::panic()
{
    stopTransport();
    engine.panic();
    refreshAll();
    toast ("PANIC - every sound stopped, mic muted", 3, 3.5);
}

void MainComponent::openDuck (Component& from)
{
    CallOutBox::launchAsynchronously (std::make_unique<DuckPanel> (engine), from.getScreenBounds(), nullptr);
}

void MainComponent::exportSettings()
{
    chooser = std::make_unique<FileChooser> ("Export VoxDeck settings", File::getSpecialLocation (File::userDocumentsDirectory)
                                             .getChildFile ("VoxDeck " + Time::getCurrentTime().formatted ("%Y-%m-%d") + ".voxdeck"), "*.voxdeck");
    auto sp = Component::SafePointer<MainComponent> (this);
    chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting, [sp] (const FileChooser& fc)
    {
        if (sp == nullptr || fc.getResult() == File()) return;
        auto f = fc.getResult().withFileExtension ("voxdeck");
        sp->saveUiState();
        for (auto* ch : { &sp->engine.micChain, &sp->engine.soundsChain })
            for (int i = 0; i < ch->size(); ++i) if (auto s = ch->get (i)) s->stateDirty = true;   // fresh plugin states
        FlBlobs::inlineAll = true;   // an export carries everything inside it
        auto x = sp->engine.buildSession();
        FlBlobs::inlineAll = false;
        x->setAttribute ("exported", Time::getCurrentTime().toISO8601 (true));
        x->setAttribute ("version", JUCEApplication::getInstance()->getApplicationVersion());
        if (auto* rem = x->getChildByName ("Remote")) { rem->removeAttribute ("token"); rem->setAttribute ("enabled", false); }   // the token is a password: never in a file you might share
        if (f.replaceWithText (x->toString())) sp->toast ("Settings exported to " + f.getFileName(), 1);
        else sp->toast ("Couldn't write " + f.getFullPathName(), 3, 5.0, true);
    });
}

void MainComponent::importSettings()
{
    chooser = std::make_unique<FileChooser> ("Import VoxDeck settings", File::getSpecialLocation (File::userDocumentsDirectory), "*.voxdeck;*.xml");
    auto sp = Component::SafePointer<MainComponent> (this);
    chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [sp] (const FileChooser& fc)
    {
        if (sp == nullptr || fc.getResult() == File()) return;
        const auto f = fc.getResult();
        std::shared_ptr<XmlElement> x (XmlDocument::parse (f).release());
        if (x == nullptr || ! x->hasTagName ("VoxDeck")) { sp->toast (f.getFileName() + " isn't a VoxDeck settings file", 3, 5.0, true); return; }
        AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, "Import settings?",
            "This replaces your devices, mixer, pads, plugins and layout with the ones in " + f.getFileName() + ".\n\n"
            "Your current setup is kept as session.before-import.xml next to the session, so nothing is lost.",
            "IMPORT", "CANCEL", sp.getComponent(),
            ModalCallbackFunction::create ([sp, x, f] (int ok)
            {
                if (sp == nullptr || ok == 0) return;
                auto& mc = *sp;
                mc.stopTransport();
                mc.closeAllPluginWindows();
                mc.engine.soundboard.stopAll();
                mc.engine.saveAll();   // the current setup, written now ...
                mc.engine.sessionFile().copyFileTo (mc.engine.sessionFile().getSiblingFile ("session.before-import.xml"));   // ... and kept
                mc.engine.deviceManager.closeAudioDevice();
                mc.engine.loadFrom (*x);
                mc.engine.applyDevices();
                mc.loadUiState();
                mc.refreshAll();
                mc.applyMode();
                mc.engine.save (true);
                mc.toast ("Imported " + f.getFileName(), 1);
            }));
    });
}

//==============================================================================
// --menutest: every popup in turn (main menu, every ComboBox, the HW OUT driver / buffer menus), opened and dismissed.
String MainComponent::menuStressStep (int step)
{
    if ((step & 1) == 1) { PopupMenu::dismissAllActiveMenus(); return "dismiss"; }
    // everything that pops up a menu in the current mode: ComboBoxes and the device / driver / buffer pickers
    Array<Component*> poppers;
    std::function<void (Component&)> collect = [&] (Component& c)
    {
        for (auto* ch : c.getChildren())
        {
            if (! ch->isShowing()) continue;
            if (auto* cb = dynamic_cast<ComboBox*> (ch)) { if (cb->getNumItems() > 0) poppers.add (cb); }
            else if (dynamic_cast<SourceButton*> (ch) != nullptr) poppers.add (ch);
            collect (*ch);
        }
    };
    collect (*this);
    if (toolWin != nullptr) collect (*toolWin);
    const int n = poppers.size() + 4;
    const int k = (step / 2) % n;
    if (k == 0) { toolbar.menuBtn.triggerClick(); return "menu key"; }
    if (k == 1) { showMenu(); return "main menu"; }
    if (k == 2) { setMode (((step / 2) / n) % ToolbarComp::NumModes); return "mode " + String (mode) + " (" + String (poppers.size()) + " poppers)"; }
    if (k == 3) { if (toolWin != nullptr) { toolWin.reset(); return "tips settings closed"; } openTipsSettings (Tips::MicSafety); return "tips settings"; }
    auto* p = poppers[k - 4];
    if (auto* cb = dynamic_cast<ComboBox*> (p)) { cb->showPopup(); return "combo " + cb->getText() + " (" + String (cb->getNumItems()) + " items)"; }
    if (auto* sb = dynamic_cast<SourceButton*> (p)) { sb->triggerClick(); return "picker " + sb->getName(); }
    return "?";
}
bool ChainComp::openFirstBuiltInEditor()
{
    if (chain == nullptr) return false;
    for (int i = 0; i < chain->size(); ++i)
        if (auto s = chain->get (i))
            if ((s->kind == "effector" || s->kind == "voicefx" || s->kind == "gain" || s->kind.startsWith ("vx.")) && s->isLoaded()) { openEditor (i); return true; }
    return false;
}

//==============================================================================
// --uifuzz: random but valid user actions on the real window (silent devices, temp session).
String MainComponent::fuzzStep (Random& r, const Array<int>& only)
{
    auto closeExtraWindows = [this]
    {
        int n = 0;
        for (int i = Desktop::getInstance().getNumComponents(); --i >= 0;)
            if (auto* c = Desktop::getInstance().getComponent (i))
            {
                if (c == this || c == getTopLevelComponent()) continue;
                if (c->isCurrentlyModal()) { c->exitModalState (0); ++n; }
                else if (auto* cb = dynamic_cast<CallOutBox*> (c)) { cb->dismiss(); ++n; }
                else if (auto* dw = dynamic_cast<DocumentWindow*> (c)) { dw->closeButtonPressed(); ++n; }
            }
        return n;
    };
    auto padFiles = [this]
    {
        Array<File> fs;
        for (auto& p : engine.soundboard.pads) if (p.file.existsAsFile() && p.file.getSize() < 3000000) fs.add (p.file);
        return fs;
    };
    auto& arr = engine.arrangement;
    switch (only.isEmpty() ? r.nextInt (39) : only[r.nextInt (only.size())])
    {
        case 38: openStorage(); return "storage page";
        case 32:
        {
            const int k = r.nextInt (3);
            if (k == 0) { clipThat(); return "clip that"; }
            if (k == 1) { openClipPanel (*this); return "clip panel"; }
            openScenes (*this); return "scenes panel";
        }
        case 33:
        {
            if (! engine.scenes.scenes.empty() && r.nextBool())
            {
                const auto& sc = engine.scenes.scenes[(size_t) r.nextInt ((int) engine.scenes.scenes.size())];
                engine.scenes.recall (sc.id);
                return "recall scene " + sc.name;
            }
            AppCap::openMixerPanel (engine.appMixer, [this] { engine.markDirty(); }, *this);
            return "apps mixer";
        }
        case 34:
        {
            // a VX effect on the MIC insert (at most a few), then its editor
            auto& ch = engine.micChain;
            const auto& cat = vx::catalogue();
            if (ch.size() < 16 && ! cat.empty())
                if (auto s = ch.makeVxSlot (cat[(size_t) r.nextInt ((int) cat.size())].id)) { ch.add (s); chain.rebuild(); }
            return chain.openFirstBuiltInEditor() ? String ("vx editor") : String ("vx added");
        }
        case 35: showPluginManager (getTopLevelComponent()); return "plugin manager";
        case 36:
        {
            const int k = r.nextInt (3);
            if (k == 0) { Guide::openWizard (*this); return "setup wizard"; }
            if (k == 1) { Guide::openTour (*this); return "tour"; }
            Guide::closeTour(); return "tour closed";
        }
        case 37:
        {
            auto& sb = engine.soundboard;
            sb.normOn = ! sb.normOn.load();
            sb.refreshNormalize();
            board.updateNormBar (true);
            return String ("normalize ") + (sb.normOn.load() ? "on" : "off");
        }
        case 30:
        {
            auto& t = Tips::get();
            const int k = r.nextInt (5);
            if (k == 0) { openTipsSettings (r.nextInt (Tips::NumCategories)); return "tips settings"; }
            if (k == 1) { t.setCategory ((Tips::Category) r.nextInt (Tips::NumCategories), r.nextBool()); return "tips category"; }
            if (k == 2) { t.setAll (r.nextBool()); return "tips master"; }
            if (k == 3) { t.tooltipDelayMs = 100 + r.nextInt (1200); if (t.onChange) t.onChange(); return "tooltip delay"; }
            t.resetDismissed(); return "tips reset";
        }
        case 31:
        {
            const auto id = "fuzz-tip-" + String (r.nextInt (6));
            if (r.nextInt (3) == 0) { Tips::get().dismiss (id); return "dismiss " + id; }
            return tip (id, (Tips::Category) r.nextInt (Tips::NumCategories), "Fuzz tip " + id, r.nextInt (4)) ? "tip shown" : "tip suppressed";
        }
        case 0: case 1: return "menu: " + menuStressStep (r.nextInt (60) * 2);
        case 2: PopupMenu::dismissAllActiveMenus(); return "dismiss menus";
        case 3: case 4: { const int m = r.nextInt ((int) ToolbarComp::NumModes); setMode (m); return "mode " + String (m); }
        case 5: setDeckOpen (! deckOpen); return String ("deck ") + (deckOpen ? "open" : "folded");
        case 6: setPanel (ToolbarComp::PanelBrowser, ! browserOn); return "browser";
        case 7: showView (ToolbarComp::ViewPlayArea); return "play area drawer";
        case 8: if (r.nextInt (6) == 0) { setSkin (1 - Theme::skin); return "skin " + String (Theme::skin); } return "skip";
        case 9:
        {
            auto* top = getTopLevelComponent();
            const int w = 900 + r.nextInt (1021), h = 600 + r.nextInt (481);
            top->setSize (w, h);
            return "resize " + String (w) + "x" + String (h);
        }
        case 10:
        {
            if (engine.soundboard.pads.empty()) return "no pads";
            if (r.nextInt (4) == 0) { engine.soundboard.stopAll(); return "stop all pads"; }
            const auto& p = engine.soundboard.pads[(size_t) r.nextInt ((int) engine.soundboard.pads.size())];
            engine.soundboard.trigger (p.uid);
            return "trigger pad " + p.name;
        }
        case 11: case 12:
        {
            auto fs = padFiles();
            if (fs.isEmpty()) return "no files";
            if (arr.clips.size() >= 60) { playlist.pushUndo(); arr.clips.erase (arr.clips.begin()); playlist.changed(); return "cap: delete clip"; }   // content-neutral: leaks, not content
            playlist.pushUndo();
            arr.addFile (fs[r.nextInt (fs.size())], r.nextInt (8), r.nextInt (64) * 0.25, engine.soundboard.formats, Colour (0xff4f7d8c));
            playlist.changed();
            return "add clip (" + String ((int) arr.clips.size()) + ")";
        }
        case 13:
        {
            if (arr.clips.empty()) return "no clips";
            playlist.pushUndo();
            arr.clips.erase (arr.clips.begin() + r.nextInt ((int) arr.clips.size()));
            playlist.changed();
            return "delete clip (" + String ((int) arr.clips.size()) + ")";
        }
        case 14:
        {
            if (arr.clips.empty()) return "no clips";
            playlist.pushUndo();
            auto& c = arr.clips[(size_t) r.nextInt ((int) arr.clips.size())];
            c.startBeat = jmax (0.0, c.startBeat + (r.nextInt (17) - 8) * 0.5);
            c.track = jlimit (0, 15, c.track + r.nextInt (3) - 1);
            playlist.changed();
            return "move clip";
        }
        case 15: if (r.nextBool()) { playlist.undo(); return "undo"; } playlist.redo(); return "redo";
        case 16:
        {
            const int k = r.nextInt (3);
            if (k == 0) { togglePlay(); return "play/stop"; }
            if (k == 1) { stopTransport(); return "stop"; }
            arr.loopOn = ! arr.loopOn; playlist.changed(); return "loop";
        }
        case 17:
        {
            const int s = r.nextInt (NumStrips);
            const int k = r.nextInt (3);
            if (k == 0) engine.strips[s].gainDb = (float) (r.nextInt (73) - 60);
            else if (k == 1) engine.strips[s].route[r.nextInt (NumBuses)] = r.nextBool();
            else engine.strips[s].mute = r.nextBool();
            for (auto* sc : strips) sc->refresh();
            return "strip " + String (s);
        }
        case 18:
        {
            const int b = r.nextInt (NumBuses);
            engine.buses[b].gainDb = (float) (r.nextInt (73) - 60);
            for (auto* bc : buses) bc->refresh();
            return "bus " + String (b);
        }
        case 19:
        {
            if (r.nextBool()) { engine.monitorMode = r.nextInt (3); return "monitor " + String (engine.monitorMode.load()); }
            engine.micChain.setLowLatency (! engine.micChain.isLowLatency()); chain.rebuild(); return "low lat";
        }
        case 20: if (shortcuts.isVisible()) { shortcuts.close(); return "shortcuts off"; } showShortcuts(); return "shortcuts";
        case 21: showAbout(); return "about";
        case 22: if (soundWin != nullptr) { soundWin.reset(); return "sound settings closed"; } openSoundSettings(); return "sound settings";
        case 23:
        {
            if (arr.clips.empty()) return "no clips";
            playlist.openClipSettings (arr.clips[(size_t) r.nextInt ((int) arr.clips.size())].id);
            return "clip settings";
        }
        case 24: return chain.openFirstBuiltInEditor() || chain2.openFirstBuiltInEditor() ? String ("built-in fx window") : String ("no built-in fx");
        case 25: case 26: return "closed " + String (closeExtraWindows()) + " windows";
        case 27: toast ("fuzz " + String (r.nextInt (1000)), r.nextInt (4)); return "toast";
        case 28:
        {
            if (engine.soundboard.pads.empty()) return "no pads";
            openPadInPlayArea (engine.soundboard.pads[(size_t) r.nextInt ((int) engine.soundboard.pads.size())].uid);
            return "open in play area";
        }
        default:
        {
            auto fs = padFiles();
            if (fs.isEmpty()) return "no files";
            const auto f = fs[r.nextInt (fs.size())].getFullPathName();
            if (playlist.isShowing() && r.nextBool())
            {
                playlist.filesDropped ({ f }, r.nextInt (jmax (1, playlist.getWidth())), r.nextInt (jmax (1, playlist.getHeight())));
                return "drop on playlist";
            }
            static size_t padsAtStart = engine.soundboard.pads.size();
            if (board.isShowing() && engine.soundboard.pads.size() < padsAtStart + 30) { board.filesDropped ({ f }, 10, 10); return "drop on board"; }
            openDuck (*this);
            return "duck panel";
        }
    }
}
//==============================================================================
// Settings > Tips & hints: one place for every tip in the app.
namespace
{
    class TipsComp : public Component
    {
    public:
        explicit TipsComp (int highlight) : hi (highlight)
        {
            auto& t = Tips::get();
            master.setButtonText ("Show tips");
            master.setToggleState (t.all, dontSendNotification);
            master.onClick = [this] { Tips::get().setAll (master.getToggleState()); refresh(); };
            addAndMakeVisible (master);
            for (int c = 0; c < Tips::NumCategories; ++c)
            {
                auto* b = cats.add (new ToggleButton (Tips::name ((Tips::Category) c)));
                b->setToggleState (t.on[c], dontSendNotification);
                b->setTooltip (Tips::description ((Tips::Category) c));
                b->onClick = [this, b, c] { Tips::get().setCategory ((Tips::Category) c, b->getToggleState()); refresh(); };
                addAndMakeVisible (b);
            }
            delay.addItemList ({ "Instant (0.1 s)", "Quick (0.3 s)", "Normal (0.6 s)", "Slow (1.2 s)" }, 1);
            const int ms[] = { 100, 300, 600, 1200 };
            int sel = 3;
            for (int i = 0; i < 4; ++i) if (std::abs (t.tooltipDelayMs - ms[i]) < std::abs (t.tooltipDelayMs - ms[sel - 1])) sel = i + 1;
            delay.setSelectedId (sel, dontSendNotification);
            delay.onChange = [this] { const int v[] = { 100, 300, 600, 1200 }; Tips::get().tooltipDelayMs = v[jlimit (0, 3, delay.getSelectedId() - 1)]; if (Tips::get().onChange) Tips::get().onChange(); };
            addAndMakeVisible (delay);
            reset.onClick = [this] { Tips::get().resetDismissed(); refresh(); };
            addAndMakeVisible (reset);
            setSize (560, 470);
            refresh();
        }
        void paint (Graphics& g) override
        {
            g.fillAll (Theme::bg);
            auto r = getLocalBounds().reduced (18, 14);
            g.setColour (Theme::text); g.setFont (Style::display (15.0f));
            g.drawText ("TIPS & HINTS", r.removeFromTop (22), Justification::centredLeft);
            g.setColour (Theme::dim); g.setFont (Style::font (11.5f));
            g.drawText ("Turning a tip off never turns its feature off: auto-level still levels, only its note is hidden.", r.removeFromTop (16), Justification::centredLeft);
            auto& t = Tips::get();
            for (int c = 0; c < Tips::NumCategories; ++c)
            {
                auto b = cats[c]->getBounds();
                auto d = Rectangle<int> (b.getX() + 24, b.getBottom() - 2, getWidth() - b.getX() - 40, 14);
                const bool safety = Tips::isSafety ((Tips::Category) c);
                if (c == hi) { g.setColour (Theme::accent.withAlpha (0.12f)); g.fillRoundedRectangle (b.getUnion (d).expanded (6, 3).toFloat(), 3.0f); }
                g.setColour (Theme::dim.withAlpha (safety || t.all ? 0.9f : 0.45f));
                g.setFont (Style::font (11.0f));
                g.drawText (Tips::description ((Tips::Category) c), d, Justification::centredLeft, true);
                if (safety)
                {
                    // safety warnings: their own switch, and impossible to miss when off
                    auto badge = Rectangle<int> (b.getRight() + 8, b.getY() + 4, t.on[c] ? 74 : 190, b.getHeight() - 8);
                    g.setColour ((t.on[c] ? Theme::accent2 : Theme::danger).withAlpha (0.2f));
                    g.fillRoundedRectangle (badge.toFloat(), 3.0f);
                    g.setColour (t.on[c] ? Theme::accent2 : Theme::danger);
                    g.setFont (Style::font (10.5f, true));
                    g.drawText (t.on[c] ? "SAFETY" : "SAFETY WARNING OFF - be careful", badge, Justification::centred);
                }
            }
            g.setColour (Theme::dim); g.setFont (Style::font (11.5f));
            g.drawText ("Hover delay", delay.getBounds().withX (delay.getX() - 96).withWidth (90), Justification::centredRight);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (18, 14);
            r.removeFromTop (44);
            master.setBounds (r.removeFromTop (26).removeFromLeft (200));
            r.removeFromTop (6);
            for (auto* b : cats) { b->setBounds (r.removeFromTop (24).removeFromLeft (200)); r.removeFromTop (20); }
            auto bottom = r.removeFromBottom (28);
            reset.setBounds (bottom.removeFromLeft (230));
            delay.setBounds (bottom.removeFromRight (170));
            // the tooltip delay sits with the Hover tooltips row
            if (auto* hov = cats[Tips::HoverTooltips]) delay.setBounds (getWidth() - 18 - 170, hov->getY(), 170, 24);
        }
    private:
        void refresh()
        {
            auto& t = Tips::get();
            for (int c = 0; c < Tips::NumCategories; ++c)
                cats[c]->setAlpha (t.all || Tips::isSafety ((Tips::Category) c) ? 1.0f : 0.5f);   // the master switch leaves safety alone
            delay.setEnabled (t.allowed (Tips::HoverTooltips));
            reset.setButtonText ("Reset dismissed tips (" + String (t.numDismissed()) + ")");
            reset.setEnabled (t.numDismissed() > 0);
            repaint();
        }
        int hi;
        ToggleButton master;
        OwnedArray<ToggleButton> cats;
        ComboBox delay;
        TextButton reset;
    };
}

void MainComponent::openTipsSettings (int highlightCategory)
{
    auto sp = Component::SafePointer<MainComponent> (this);
    toolWin = std::make_unique<ToolWindow> ("Tips & hints", new TipsComp (highlightCategory), *this, [sp] { if (sp != nullptr) sp->toolWin.reset(); });
}
Image MainComponent::renderTipsSettings (int highlightCategory)
{
    TipsComp comp (highlightCategory);
    comp.setLookAndFeel (&lnf);
    comp.resized();
    auto img = comp.createComponentSnapshot (comp.getLocalBounds());
    comp.setLookAndFeel (nullptr);
    return img;
}