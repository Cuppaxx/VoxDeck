#include "VxUi.h"

using namespace juce;

namespace vx::ui
{
//==============================================================================
Colour gridColour (float s) { return Theme::accent.withSaturation (0.25f).withAlpha (0.10f * s); }

void glass (Graphics& g, Rectangle<float> r)
{
    Style::well (g, r, 5.0f);
    auto in = r.reduced (2.0f);
    // deep tinted glass: a little lighter in the middle, like a backlit display
    ColourGradient cg (Theme::vfd.brighter (0.25f), in.getCentreX(), in.getCentreY() - in.getHeight() * 0.2f,
                       Theme::vfd.darker (0.6f), in.getX(), in.getBottom(), true);
    g.setGradientFill (cg);
    g.fillRoundedRectangle (in, 3.0f);
}

void glassGlare (Graphics& g, Rectangle<float> r)
{
    auto in = r.reduced (2.0f);
    Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (in.toNearestInt());
    Path glare;
    glare.startNewSubPath (in.getX(), in.getY());
    glare.lineTo (in.getRight(), in.getY());
    glare.lineTo (in.getRight(), in.getY() + in.getHeight() * 0.10f);
    glare.quadraticTo (in.getCentreX(), in.getY() + in.getHeight() * 0.22f, in.getX(), in.getY() + in.getHeight() * 0.34f);
    glare.closeSubPath();
    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.045f), 0.0f, in.getY(), Colours::white.withAlpha (0.0f), 0.0f, in.getY() + in.getHeight() * 0.34f, false));
    g.fillPath (glare);
    g.setColour (Colours::black.withAlpha (0.5f));
    g.drawRoundedRectangle (in, 3.0f, 1.0f);
}

void readout (Graphics& g, Rectangle<float> r, const String& text, Colour c, float h)
{
    Style::well (g, r, 3.0f);
    g.setColour (Theme::vfd.withAlpha (0.85f));
    g.fillRoundedRectangle (r.reduced (1.5f), 2.0f);
    g.setFont (Style::display (h));
    g.setColour (c.withAlpha (0.25f));
    g.drawFittedText (text, r.toNearestInt().translated (0, 1), Justification::centred, 1, 0.7f);
    g.setColour (c.brighter (0.25f));
    g.drawFittedText (text, r.toNearestInt(), Justification::centred, 1, 0.7f);
}

void gridLabel (Graphics& g, const String& t, Rectangle<float> r, Justification j, float h)
{
    g.setFont (Style::font (h, true));
    g.setColour (Theme::accent.withSaturation (0.2f).withAlpha (0.45f));
    g.drawText (t, r, j, false);
}

float parseValue (const RangedAudioParameter& p, const String& textIn)
{
    auto t = textIn.trim().toLowerCase();
    double v = t.retainCharacters ("0123456789.-+").getDoubleValue();
    const auto label = p.getLabel().toLowerCase();
    if (label == "hz" && t.containsChar ('k')) v *= 1000.0;
    if (label == "ms" && t.endsWith ("s") && ! t.endsWith ("ms")) v *= 1000.0;
    if (auto* f = dynamic_cast<const AudioParameterFloat*> (&p)) return jlimit (f->range.start, f->range.end, (float) v);
    return (float) v;
}

//==============================================================================
Knob::Knob (APVTS& s, const String& pid, const String& cap, Colour a) : caption (cap), accent (a)
{
    param = s.getParameter (pid);
    jassert (param != nullptr);
    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
    slider.setColour (Slider::rotarySliderFillColourId, accent);
    slider.setMouseDragSensitivity (220);
    slider.setVelocityModeParameters (0.6, 1, 0.08, true, ModifierKeys::ctrlModifier);   // Ctrl-drag = fine
    att = std::make_unique<APVTS::SliderAttachment> (s, pid, slider);
    if (param != nullptr)
    {
        slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
        slider.setTooltip (param->getName (64) + "  (double-click: default, Ctrl-drag: fine, double-click the readout to type)");
        param->addListener (this);
    }
    addAndMakeVisible (slider);
}

Knob::~Knob() { if (param != nullptr) param->removeListener (this); }

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (roundToInt (15.0f * scale));
    readoutArea = r.removeFromBottom (roundToInt (19.0f * scale)).reduced (roundToInt (2.0f * scale), 0);
    r.removeFromBottom (roundToInt (2.0f * scale));
    slider.setBounds (r);
    if (typing) typing->setBounds (readoutArea);
}

void Knob::paint (Graphics& g)
{
    // the caption shrinks to fit narrow knob rows (engraved small caps with extra letter spacing)
    const auto cap = caption.toUpperCase();
    float fs = 10.0f * scale;
    const float tw = GlyphArrangement::getStringWidth (Style::display (fs), cap) * 1.12f;
    if (tw > (float) getWidth() - 2.0f) fs = jmax (7.0f * scale, fs * ((float) getWidth() - 2.0f) / tw);
    Style::engraved (g, cap, getLocalBounds().removeFromTop (roundToInt (15.0f * scale)), Justification::centred, fs, Theme::dim.brighter (0.25f));
    if (param != nullptr && typing == nullptr)
        readout (g, readoutArea.toFloat(), param->getCurrentValueAsText(), accent, 11.0f * scale);
}

void Knob::mouseDoubleClick (const MouseEvent& e)
{
    if (param == nullptr || ! readoutArea.contains (e.getPosition())) return;
    typing = std::make_unique<TextEditor>();
    typing->setJustification (Justification::centred);
    typing->setFont (Style::display (12.0f * scale));
    typing->setText (param->getCurrentValueAsText(), false);
    typing->selectAll();
    addAndMakeVisible (*typing);
    typing->setBounds (readoutArea);
    typing->grabKeyboardFocus();
    auto finish = [this] (bool apply)
    {
        if (typing == nullptr) return;
        if (apply)
        {
            const float v = parseValue (*param, typing->getText());
            param->beginChangeGesture(); param->setValueNotifyingHost (param->convertTo0to1 (v)); param->endChangeGesture();
        }
        auto* t = typing.release();
        MessageManager::callAsync ([t] { delete t; });
        repaint();
    };
    typing->onReturnKey = [finish] { finish (true); };
    typing->onEscapeKey = [finish] { finish (false); };
    typing->onFocusLost = [finish] { finish (true); };
}

//==============================================================================
Key::Key (APVTS& s, const String& pid, const String& text, Colour lit) : TextButton (text)
{
    setClickingTogglesState (true);
    setColour (TextButton::buttonOnColourId, lit);
    att = std::make_unique<APVTS::ButtonAttachment> (s, pid, *this);
    if (auto* p = s.getParameter (pid)) setTooltip (p->getName (64));
}

//==============================================================================
Segments::Segments (APVTS& s, const String& pid, StringArray labels, Colour lit)
{
    param = s.getParameter (pid);
    jassert (param != nullptr);
    if (labels.isEmpty())
        if (auto* c = dynamic_cast<AudioParameterChoice*> (param)) labels = c->choices;
    for (int i = 0; i < labels.size(); ++i)
    {
        auto* b = keys.add (new TextButton (labels[i]));
        b->setColour (TextButton::buttonOnColourId, lit);
        b->setClickingTogglesState (false);
        b->onClick = [this, i] { if (att) att->setValueAsCompleteGesture ((float) i); };
        addAndMakeVisible (b);
    }
    att = std::make_unique<ParameterAttachment> (*param, [this] (float v) { current = roundToInt (v); refresh(); if (onChange) onChange (current); });
    att->sendInitialUpdate();
}

void Segments::refresh()
{
    for (int i = 0; i < keys.size(); ++i) keys[i]->setToggleState (i == current, dontSendNotification);
}

void Segments::resized()
{
    const int n = keys.size();
    if (n == 0) return;
    auto r = getLocalBounds();
    for (int i = 0; i < n; ++i)
    {
        auto* k = keys[i];
        if (vertical)
        {
            const int h = r.getHeight() / (n - i);
            k->setBounds (r.removeFromTop (h));
        }
        else
        {
            const int w = r.getWidth() / (n - i);
            k->setBounds (r.removeFromLeft (w));
            k->setConnectedEdges ((i > 0 ? Button::ConnectedOnLeft : 0) | (i < n - 1 ? Button::ConnectedOnRight : 0));
        }
    }
}

//==============================================================================
ChoiceKey::ChoiceKey (APVTS& s, const String& pid, const String& pre) : prefix (pre)
{
    param = s.getParameter (pid);
    jassert (param != nullptr);
    setTooltip (param->getName (64));
    att = std::make_unique<ParameterAttachment> (*param, [this] (float) { setButtonText (prefix + param->getCurrentValueAsText() + "  " + String (CharPointer_UTF8 ("\xe2\x96\xbe"))); });
    att->sendInitialUpdate();
    onClick = [this]
    {
        auto* c = dynamic_cast<AudioParameterChoice*> (param);
        if (c == nullptr) return;
        PopupMenu m;
        for (int i = 0; i < c->choices.size(); ++i) m.addItem (i + 1, c->choices[i], true, i == c->getIndex());
        Component::SafePointer<ChoiceKey> sp (this);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this), [sp] (int r)
        {
            if (sp != nullptr && r > 0) sp->att->setValueAsCompleteGesture ((float) (r - 1));
        });
    };
}

//==============================================================================
void Meter::set (float db)
{
    if (mode == Level)
    {
        shown = db > shown ? db : jmax (db, shown - 1.6f);
        if (db >= peak) { peak = db; peakHold = 45; }
        else if (--peakHold < 0) peak = jmax (db, peak - 0.8f);
    }
    else
    {
        shown = db > shown ? db : shown + (db - shown) * 0.35f;
        if (db >= peak) { peak = db; peakHold = 45; }
        else if (--peakHold < 0) peak = jmax (db, peak - 0.5f);
    }
    repaint();
}

void Meter::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    if (caption.isNotEmpty())
    {
        Style::engraved (g, caption, r.removeFromTop (13.0f).toNearestInt(), Justification::centred, 9.0f, Theme::dim);
        r.removeFromTop (2.0f);
    }
    Style::well (g, r, 3.0f);
    auto in = r.reduced (3.0f);
    const int segs = jmax (8, (int) (in.getHeight() / 5.0f));
    const float sh = in.getHeight() / (float) segs;
    auto litFrac = [&] (float db)
    {
        return mode == Level ? jlimit (0.0f, 1.0f, (db + range) / (range + 6.0f)) : jlimit (0.0f, 1.0f, db / range);
    };
    const float lf = litFrac (shown), pf = litFrac (peak);
    for (int i = 0; i < segs; ++i)
    {
        const float frac = (i + 0.5f) / (float) segs;   // 0 = first lit segment
        Rectangle<float> seg;
        if (mode == Level) seg = { in.getX(), in.getBottom() - (i + 1) * sh + 0.8f, in.getWidth(), sh - 1.6f };
        else seg = { in.getX(), in.getY() + i * sh + 0.8f, in.getWidth(), sh - 1.6f };
        Colour c = Theme::accent;
        if (mode == Level)
        {
            const float db = -range + frac * (range + 6.0f);
            c = db > 0.0f ? Theme::danger : db > -6.0f ? Theme::accent2 : Theme::accent;
        }
        else c = Theme::accent2;
        const bool on = frac <= lf;
        const bool pk = std::abs (frac - pf) < 0.5f / (float) segs && pf > 0.0f;
        g.setColour (on || pk ? c : c.withAlpha (0.08f));
        g.fillRect (seg);
        if (on) { g.setColour (Colours::white.withAlpha (0.18f)); g.fillRect (seg.withHeight (seg.getHeight() * 0.4f)); }
    }
}

//==============================================================================
Editor::Editor (Processor& p, int w, int h) : AudioProcessorEditor (p), vxp (p), baseW (w), baseH (h)
{
    presetKey.setTooltip ("Factory presets, reset, copy / paste settings");
    presetKey.onClick = [this] { showPresetMenu(); };
    for (auto* k : { &aKey, &bKey })
    {
        k->setClickingTogglesState (false);
        k->setColour (TextButton::buttonOnColourId, Theme::accent2);
    }
    aKey.setTooltip ("Compare: setting A");
    bKey.setTooltip ("Compare: setting B (starts as a copy of A)");
    copyKey.setTooltip ("Copy the current setting to the other compare slot");
    aKey.onClick = [this] { vxp.switchAB (0); refreshHeader(); };
    bKey.onClick = [this] { if (vxp.activeAB() == 0) vxp.copyAB(); vxp.switchAB (1); refreshHeader(); };
    copyKey.onClick = [this] { vxp.copyAB(); };
    aKey.setConnectedEdges (Button::ConnectedOnRight);
    bKey.setConnectedEdges (Button::ConnectedOnLeft | Button::ConnectedOnRight);
    copyKey.setConnectedEdges (Button::ConnectedOnLeft);
    for (auto* k : { &presetKey, &aKey, &bKey, &copyKey }) addAndMakeVisible (k);
    setResizable (true, true);
    setResizeLimits (roundToInt (w * 0.8f), roundToInt (h * 0.8f), roundToInt (w * 1.9f), roundToInt (h * 1.9f));
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) w / (double) h);
    refreshHeader();
    startTimerHz (30);
}

Editor::~Editor() { stopTimer(); }

void Editor::finishSetup()
{
    ready = true;
    setSize (baseW, baseH);
    resized();
}

void Editor::addKnob (Knob& k) { knobList.add (&k); addAndMakeVisible (k); }

void Editor::refreshHeader()
{
    const int cp = vxp.currentPreset;
    presetKey.setButtonText ((isPositiveAndBelow (cp, (int) vxp.presets.size()) ? vxp.presets[(size_t) cp].name : String ("Default")) + "  " + String (CharPointer_UTF8 ("\xe2\x96\xbe")));
    aKey.setToggleState (vxp.activeAB() == 0, dontSendNotification);
    bKey.setToggleState (vxp.activeAB() == 1, dontSendNotification);
    lastPreset = cp;
}

void Editor::showPresetMenu()
{
    PopupMenu m;
    m.addSectionHeader (vxp.getName() + " presets");
    for (int i = 0; i < (int) vxp.presets.size(); ++i) m.addItem (i + 1, vxp.presets[(size_t) i].name, true, i == vxp.currentPreset);
    m.addSeparator();
    m.addItem (1000, "Reset to default");
    m.addItem (1001, "Copy settings");
    m.addItem (1002, "Paste settings");
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&presetKey), [sp = Component::SafePointer<Editor> (this)] (int r)
    {
        if (sp == nullptr || r == 0) return;
        auto& p = sp->vxp;
        if (r >= 1 && r <= (int) p.presets.size()) p.applyPreset (r - 1);
        else if (r == 1000) p.resetToDefaults();
        else if (r == 1001)
        {
            MemoryBlock mb; p.getStateInformation (mb);
            if (auto x = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize())) SystemClipboard::copyTextToClipboard (x->toString());
        }
        else if (r == 1002)
        {
            if (auto x = parseXML (SystemClipboard::getTextFromClipboard()))
                if (x->getStringAttribute ("vx") == p.vxId())
                {
                    MemoryBlock mb; AudioProcessor::copyXmlToBinary (*x, mb);
                    p.setStateInformation (mb.getData(), (int) mb.getSize());
                }
        }
        sp->refreshHeader();
        sp->repaint();
    });
}

void Editor::timerCallback()
{
    // slower when VoxDeck isn't in front (nothing animates behind another app)
    if (! Process::isForegroundProcess() && (++slowTick % 6) != 0) return;
    if (lastPreset != vxp.currentPreset) refreshHeader();
    const float c = vxp.cpu.exchange (0.0f);
    cpuShown = c > cpuShown ? c : cpuShown * 0.97f;
    tick();
    repaint (header);
}

void Editor::resized()
{
    if (! ready) return;
    scaleFactor = jlimit (0.6f, 2.2f, jmin ((float) getWidth() / (float) baseW, (float) getHeight() / (float) baseH));
    const float s = scaleFactor;
    auto r = getLocalBounds();
    header = r.removeFromTop (roundToInt (42.0f * s));
    auto hr = header.reduced (roundToInt (10.0f * s), roundToInt (8.0f * s));
    copyKey.setBounds (hr.removeFromRight (roundToInt (38.0f * s)));
    bKey.setBounds (hr.removeFromRight (roundToInt (26.0f * s)));
    aKey.setBounds (hr.removeFromRight (roundToInt (26.0f * s)));
    hr.removeFromRight (roundToInt (8.0f * s));
    presetKey.setBounds (hr.removeFromRight (roundToInt (190.0f * s)));
    for (auto* k : knobList) { k->scale = s; }
    layoutBody (r.reduced (roundToInt (10.0f * s), roundToInt (8.0f * s)));
    for (auto* k : knobList) k->resized();
}

void Editor::paint (Graphics& g)
{
    if (! ready) return;
    const float s = scaleFactor;
    auto b = getLocalBounds().toFloat();
    g.fillAll (Theme::bg);
    Style::surface (g, b, 4.0f, Theme::panel, false);
    // header: brushed bar, VX badge, engraved name
    auto h = header.toFloat();
    Style::brushed (g, h.reduced (1.0f, 1.0f).withTrimmedBottom (0.0f));
    g.setColour (Colours::black.withAlpha (0.8f));
    g.drawHorizontalLine ((int) h.getBottom() - 1, h.getX(), h.getRight());
    g.setColour (Colours::white.withAlpha (0.06f));
    g.drawHorizontalLine ((int) h.getBottom(), h.getX(), h.getRight());

    auto hr = h.reduced (10.0f * s, 7.0f * s);
    auto badge = hr.removeFromLeft (hr.getHeight() * 1.25f);
    Style::shadow (g, badge, 3.0f, 3.0f, 0.5f);
    g.setGradientFill (ColourGradient (Colour (0xff23272d), badge.getX(), badge.getY(), Colour (0xff0b0c0e), badge.getX(), badge.getBottom(), false));
    g.fillRoundedRectangle (badge, 3.0f);
    g.setColour (Colours::black);
    g.drawRoundedRectangle (badge, 3.0f, 1.0f);
    g.setColour (Colours::white.withAlpha (0.12f));
    g.drawHorizontalLine ((int) badge.getY() + 1, badge.getX() + 2.0f, badge.getRight() - 2.0f);
    g.setFont (Style::display (14.0f * s));
    g.setColour (Theme::accent.withAlpha (0.35f));
    g.drawText ("VX", badge.translated (0.0f, 0.5f), Justification::centred);
    g.setColour (Theme::accent.brighter (0.3f));
    g.drawText ("VX", badge, Justification::centred);
    hr.removeFromLeft (9.0f * s);
    const auto name = vxp.getName().fromFirstOccurrenceOf ("VX ", false, false).toUpperCase();
    auto f = Style::display (19.0f * s);
    f.setExtraKerningFactor (0.12f);
    g.setFont (f);
    const float nameW = GlyphArrangement::getStringWidth (f, name) + 4.0f;
    auto nameR = hr.removeFromLeft (nameW);
    g.setColour (Colours::black.withAlpha (0.7f));
    g.drawText (name, nameR.translated (0.0f, -1.0f), Justification::centredLeft);
    g.setColour (Theme::text);
    g.drawText (name, nameR, Justification::centredLeft);
    hr.removeFromLeft (10.0f * s);
    Style::engraved (g, "VOXDECK FX", hr.removeFromLeft (90.0f * s).toNearestInt(), Justification::centredLeft, 9.5f * s, Theme::dim);
    // CPU readout, left of the preset key
    auto cpuR = Rectangle<float> ((float) presetKey.getX() - 74.0f * s, hr.getY(), 66.0f * s, hr.getHeight());
    if (cpuR.getX() > hr.getX())
    {
        Style::led (g, cpuR.removeFromLeft (8.0f * s).withSizeKeepingCentre (7.0f * s, 7.0f * s), cpuShown > 0.5f ? Theme::danger : Theme::good, 0.9f);
        g.setColour (Theme::dim);
        g.setFont (Style::font (10.0f * s, true));
        g.drawText ("CPU " + String (cpuShown * 100.0f, cpuShown < 0.1f ? 1 : 0) + "%", cpuR.withTrimmedLeft (4.0f * s), Justification::centredLeft);
    }
    if (! Theme::classic())
    {
        Style::screw (g, { b.getX() + 7.0f, b.getBottom() - 7.0f }, 3.0f * jmin (1.3f, s), 0.5f);
        Style::screw (g, { b.getRight() - 7.0f, b.getBottom() - 7.0f }, 3.0f * jmin (1.3f, s), 2.1f);
    }
    paintBody (g);
}

void Editor::section (Graphics& g, Rectangle<int> r, const String& title) const
{
    const float s = scaleFactor;
    auto rf = r.toFloat();
    g.setColour (Colours::black.withAlpha (0.35f));
    g.drawRoundedRectangle (rf.translated (0.0f, 1.0f), 4.0f, 1.0f);
    g.setColour (Colours::white.withAlpha (0.06f));
    g.drawRoundedRectangle (rf, 4.0f, 1.0f);
    if (title.isNotEmpty())
    {
        auto f = Style::display (9.5f * s);
        const float tw = GlyphArrangement::getStringWidth (f, title) * 1.12f + 12.0f * s;
        auto tr = Rectangle<float> (rf.getX() + 10.0f * s, rf.getY() - 6.0f * s, tw, 12.0f * s);
        g.setColour (Theme::tone (Theme::panel));
        g.fillRect (tr);
        Style::engraved (g, title, tr.toNearestInt(), Justification::centred, 9.5f * s, Theme::dim.brighter (0.15f));
    }
}

//==============================================================================
void FreqAxis::drawGrid (Graphics& g, float dbLo, float dbHi, float dbStep, float labelH, bool dbLabels) const
{
    const float fr[] = { 20, 30, 40, 50, 60, 70, 80, 90, 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 20000 };
    for (float f0 : fr)
    {
        const bool major = f0 == 100 || f0 == 1000 || f0 == 10000;
        g.setColour (gridColour (major ? 1.6f : 0.7f));
        g.drawVerticalLine (roundToInt (x (f0)), r.getY(), r.getBottom());
    }
    const std::pair<float, const char*> labels[] = { { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" }, { 1000, "1k" }, { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" } };
    for (auto& [f0, t] : labels)
        gridLabel (g, t, { x (f0) + 3.0f, r.getBottom() - labelH - 3.0f, 40.0f, labelH }, Justification::centredLeft, labelH * 0.85f);
    for (float d = std::ceil (dbLo / dbStep) * dbStep; d <= dbHi + 0.01f; d += dbStep)
    {
        const float yy = y (d, dbLo, dbHi);
        g.setColour (gridColour (std::abs (d) < 0.01f ? 2.2f : 0.9f));
        g.drawHorizontalLine (roundToInt (yy), r.getX(), r.getRight());
        if (dbLabels && yy > r.getY() + 4.0f && yy < r.getBottom() - labelH - 4.0f)
            gridLabel (g, (d > 0 ? "+" : "") + String ((int) d), { r.getRight() - 34.0f, yy - labelH * 0.5f - 1.0f, 30.0f, labelH }, Justification::centredRight, labelH * 0.85f);
    }
}

//==============================================================================
void Spectrum::analyse()
{
    const int half = size / 2;
    for (int i = 0; i < size; ++i)
    {
        const float w = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) (size - 1));
        work[(size_t) i] = time[(size_t) i] * w;
    }
    std::fill (work.begin() + size, work.end(), 0.0f);
    fft.performFrequencyOnlyForwardTransform (work.data(), true);
    const float norm = 4.0f / (float) size;
    for (int p = 0; p < points; ++p)
    {
        const float f0 = 20.0f * std::pow (1000.0f, (float) p / (float) (points - 1));
        const float f1 = 20.0f * std::pow (1000.0f, (float) (p + 1) / (float) (points - 1));
        const float b0 = f0 * (float) size / (float) sr, b1 = f1 * (float) size / (float) sr;
        float mag = 0.0f;
        if (b1 - b0 < 1.0f)
        {
            const int i0 = jlimit (0, half - 1, (int) b0);
            const float t = b0 - (float) i0;
            mag = work[(size_t) i0] * (1.0f - t) + work[(size_t) jmin (half - 1, i0 + 1)] * t;
        }
        else
            for (int i = (int) b0; i <= jmin (half - 1, (int) b1); ++i) mag = jmax (mag, work[(size_t) i]);
        const float d = 20.0f * std::log10 (jmax (1.0e-7f, mag * norm)) + 3.0f * std::log2 (f0 / 1000.0f);
        auto& cur = db[(size_t) p];
        if (first) cur = d;
        else cur = d > cur ? cur + (d - cur) * 0.7f : cur + (d - cur) * (1.0f - fall);
    }
    first = false;
}

float Spectrum::levelAt (float f) const
{
    const float p = jlimit (0.0f, (float) (points - 1), std::log (jmax (20.0f, f) / 20.0f) / std::log (1000.0f) * (float) (points - 1));
    const int i = (int) p;
    const float t = p - (float) i;
    return db[(size_t) i] * (1.0f - t) + db[(size_t) jmin (points - 1, i + 1)] * t;
}

Path Spectrum::path (const FreqAxis& ax, float dbLo, float dbHi, bool closed) const
{
    Path p;
    bool started = false;
    for (int i = 0; i < points; ++i)
    {
        const float f0 = 20.0f * std::pow (1000.0f, (float) i / (float) (points - 1));
        if (f0 > sr * 0.5) break;
        const float xx = ax.x (f0);
        const float yy = jlimit (ax.r.getY(), ax.r.getBottom(), ax.y (db[(size_t) i], dbLo, dbHi));
        if (! started) { if (closed) { p.startNewSubPath (xx, ax.r.getBottom()); p.lineTo (xx, yy); } else p.startNewSubPath (xx, yy); started = true; }
        else p.lineTo (xx, yy);
    }
    if (closed && started) { p.lineTo (p.getCurrentPosition().x, ax.r.getBottom()); p.closeSubPath(); }
    return p;
}

//==============================================================================
void TransferView::paint (Graphics& g)
{
    auto full = getLocalBounds().toFloat();
    glass (g, full);
    auto r = full.reduced (6.0f * scale);
    auto X = [&] (float db) { return jmap (db, lo, hi, r.getX(), r.getRight()); };
    auto Y = [&] (float db) { return jmap (db, lo, hi, r.getBottom(), r.getY()); };
    for (float d = lo; d <= hi + 0.01f; d += 12.0f)
    {
        g.setColour (gridColour (1.0f));
        g.drawVerticalLine (roundToInt (X (d)), r.getY(), r.getBottom());
        g.drawHorizontalLine (roundToInt (Y (d)), r.getX(), r.getRight());
    }
    g.setColour (gridColour (2.0f));
    g.drawLine (X (lo), Y (lo), X (hi), Y (hi), 1.0f);
    if (curve)
    {
        Path p;
        for (int i = 0; i <= 120; ++i)
        {
            const float d = lo + (hi - lo) * (float) i / 120.0f;
            const float o = jlimit (lo - 6.0f, hi + 6.0f, curve (d));
            if (i == 0) p.startNewSubPath (X (d), Y (o)); else p.lineTo (X (d), Y (o));
        }
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.toNearestInt());
        g.setColour (Theme::accent.withAlpha (0.2f));
        g.strokePath (p, PathStrokeType (5.0f * scale));
        g.setColour (Theme::accent.brighter (0.3f));
        g.strokePath (p, PathStrokeType (1.8f * scale));
        if (levelIn > lo)
        {
            const float li = jmin (hi, levelIn);
            auto dot = Rectangle<float> (9.0f * scale, 9.0f * scale).withCentre ({ X (li), Y (curve (li)) });
            Style::led (g, dot, Theme::accent2, 1.0f);
        }
    }
    if (caption.isNotEmpty()) gridLabel (g, caption, { r.getX() + 2.0f, r.getY() + 1.0f, r.getWidth(), 11.0f * scale }, Justification::centredLeft, 9.5f * scale);
    glassGlare (g, full);
}

//==============================================================================
HistoryView::HistoryView() : ring (2048) {}

void HistoryView::feed (HistoryFifo& f)
{
    HistoryPoint tmp[256];
    for (int guard = 0; guard < 8; ++guard)
    {
        const int n = f.pull (tmp, 256);
        for (int i = 0; i < n; ++i) { ring[(size_t) head] = tmp[i]; head = (head + 1) % (int) ring.size(); }
        if (n < 256) break;
    }
    repaint();
}

float HistoryView::yFor (float db) const
{
    auto r = getLocalBounds().toFloat().reduced (3.0f);
    return jmap (jlimit (dbLo, dbHi, db), dbLo, dbHi, r.getBottom(), r.getY());
}

void HistoryView::paint (Graphics& g)
{
    auto full = getLocalBounds().toFloat();
    glass (g, full);
    auto r = full.reduced (3.0f);
    const float lh = 9.5f * scale;
    // dB grid
    for (float d : { 0.0f, -6.0f, -12.0f, -18.0f, -24.0f, -36.0f, -48.0f })
    {
        if (d < dbLo || d > dbHi) continue;
        const float yy = yFor (d);
        g.setColour (gridColour (d == 0.0f ? 2.2f : 1.0f));
        g.drawHorizontalLine (roundToInt (yy), r.getX(), r.getRight());
        gridLabel (g, String ((int) d), { r.getX() + 4.0f, yy - lh - 1.0f, 30.0f, lh }, Justification::centredLeft, lh * 0.9f);
    }
    const float step = jmax (1.0f, 1.0f * scale);
    const int visible = jmin ((int) ring.size() - 1, (int) (r.getWidth() / step));
    Path inP, outP, grP, grLine;
    inP.startNewSubPath (r.getRight(), r.getBottom());
    grP.startNewSubPath (r.getRight(), r.getY());
    const float grH = r.getHeight() * 0.45f;
    {
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.toNearestInt());
        for (int i = 0; i < visible; ++i)
        {
            const auto& p = ring[(size_t) ((head - 1 - i + (int) ring.size()) % (int) ring.size())];
            const float xx = r.getRight() - i * step;
            const bool flagged = flagWhenZero ? p.flag < 0.5f : p.flag > 0.5f;
            if (flagName.isNotEmpty() && flagged)
            {
                g.setColour (flagColour.withAlpha (0.06f));
                g.fillRect (xx - step, r.getY(), step, r.getHeight());
                g.setColour (flagColour.withAlpha (0.65f));
                g.fillRect (xx - step, r.getBottom() - 3.0f * scale, step, 3.0f * scale);
            }
            inP.lineTo (xx, yFor (p.in));
            if (i == 0) outP.startNewSubPath (xx, yFor (p.out)); else outP.lineTo (xx, yFor (p.out));
            const float gy = r.getY() + jlimit (0.0f, 1.0f, p.gr / grRange) * grH;
            grP.lineTo (xx, gy);
            if (i == 0) grLine.startNewSubPath (xx, gy); else grLine.lineTo (xx, gy);
        }
        const float leftX = r.getRight() - visible * step;
        inP.lineTo (leftX, r.getBottom()); inP.closeSubPath();
        grP.lineTo (leftX, r.getY()); grP.closeSubPath();
        g.setGradientFill (ColourGradient (Theme::accent.withSaturation (0.3f).withAlpha (0.30f), 0.0f, r.getY(), Theme::accent.withSaturation (0.3f).withAlpha (0.06f), 0.0f, r.getBottom(), false));
        g.fillPath (inP);
        if (showOut)
        {
            g.setColour (Theme::accent.withAlpha (0.25f));
            g.strokePath (outP, PathStrokeType (3.0f * scale));
            g.setColour (Theme::accent.brighter (0.2f));
            g.strokePath (outP, PathStrokeType (1.3f * scale));
        }
        if (showGr)
        {
            g.setColour (Theme::accent2.withAlpha (0.18f));
            g.fillPath (grP);
            g.setColour (Theme::accent2);
            g.strokePath (grLine, PathStrokeType (1.4f * scale));
        }
    }
    auto drawLine = [&] (float db, Colour c, const String& label, bool bold)
    {
        const float yy = yFor (db);
        Path dl; dl.startNewSubPath (r.getX(), yy); dl.lineTo (r.getRight(), yy);
        Path dashed; const float dash[] = { 6.0f * scale, 4.0f * scale };
        PathStrokeType (bold ? 1.6f : 1.0f).createDashedStroke (dashed, dl, dash, 2);
        g.setColour (c.withAlpha (bold ? 0.95f : 0.6f));
        g.fillPath (dashed);
        if (label.isNotEmpty())
        {
            g.setFont (Style::font (10.0f * scale, true));
            const float tw = GlyphArrangement::getStringWidth (g.getCurrentFont(), label) + 10.0f;
            auto lr = Rectangle<float> (r.getRight() - tw - 40.0f * scale, yy - 15.0f * scale, tw, 13.0f * scale);
            g.setColour (Theme::vfd.withAlpha (0.85f)); g.fillRoundedRectangle (lr, 2.0f);
            g.setColour (c); g.drawText (label, lr, Justification::centred);
        }
    };
    if (threshold2 != nullptr) drawLine (threshold2->convertFrom0to1 (threshold2->getValue()) + threshold2Offset, Theme::accent2.withAlpha (0.6f), {}, false);
    else if (threshold != nullptr && threshold2Offset != 0.0f)
        drawLine (threshold->convertFrom0to1 (threshold->getValue()) - threshold2Offset, Theme::accent2.withAlpha (0.6f), {}, false);
    if (threshold != nullptr)
        drawLine (threshold->convertFrom0to1 (threshold->getValue()), hoverLine || dragging ? Theme::accent2.brighter (0.4f) : Theme::accent2,
                  thresholdName + " " + threshold->getCurrentValueAsText(), true);
    if (showGr) gridLabel (g, "GR", { r.getRight() - 26.0f * scale, r.getY() + 2.0f, 22.0f * scale, lh }, Justification::centredRight, lh * 0.9f);
    if (caption.isNotEmpty()) gridLabel (g, caption, { r.getX() + 36.0f * scale, r.getY() + 3.0f, 300.0f, lh }, Justification::centredLeft, lh);
    if (flagName.isNotEmpty())
    {
        g.setColour (flagColour.withAlpha (0.8f));
        g.setFont (Style::font (9.0f * scale, true));
        g.drawText (flagName, Rectangle<float> (r.getX() + 4.0f, r.getBottom() - 16.0f * scale, 120.0f, 11.0f * scale), Justification::centredLeft);
    }
    glassGlare (g, full);
}

void HistoryView::mouseMove (const MouseEvent& e)
{
    const bool near = threshold != nullptr && std::abs (e.position.y - yFor (threshold->convertFrom0to1 (threshold->getValue()))) < 7.0f * scale;
    if (near != hoverLine) { hoverLine = near; setMouseCursor (near ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor); repaint(); }
}

void HistoryView::mouseDown (const MouseEvent& e)
{
    mouseMove (e);
    if (! hoverLine || threshold == nullptr) return;
    dragging = true;
    threshold->beginChangeGesture();
}

void HistoryView::mouseDrag (const MouseEvent& e)
{
    if (! dragging) return;
    auto r = getLocalBounds().toFloat().reduced (3.0f);
    const float db = jmap (e.position.y, r.getBottom(), r.getY(), dbLo, dbHi);
    threshold->setValueNotifyingHost (threshold->convertTo0to1 (db));
    repaint();
}

void HistoryView::mouseUp (const MouseEvent&)
{
    if (dragging && threshold != nullptr) threshold->endChangeGesture();
    dragging = false;
}
}
