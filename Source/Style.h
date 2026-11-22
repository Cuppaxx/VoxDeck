#pragma once
#include <JuceHeader.h>

// VoxDeck look: late-2000s pro-audio hardware. Dark anodised graphite with a fine grain, crisp bevels,
// brushed-metal bars, machined knobs, glossy LEDs and VFD displays. Textures are rendered once and cached.
namespace Theme
{
    inline juce::Colour bg       { 0xff17181b };
    inline juce::Colour bg2      { 0xff1e2024 };
    inline juce::Colour panel    { 0xff2a2d32 };   // anodised graphite
    inline juce::Colour panel2   { 0xff353940 };   // raised controls
    inline juce::Colour well     { 0xff0c0d0f };   // recessed
    inline juce::Colour line     { 0xff3c4048 };
    inline juce::Colour text     { 0xffe4e7ec };
    inline juce::Colour dim      { 0xff8e95a3 };
    inline juce::Colour accent   { 0xff27d3c3 };   // teal LED (A buses, main accent)
    inline juce::Colour accent2  { 0xffffae2a };   // amber LED / VFD (B buses)
    inline juce::Colour danger   { 0xffff4b55 };
    inline juce::Colour good     { 0xff6ee06a };
    inline juce::Colour warn     { 0xfff2d34b };
    inline juce::Colour ink      { 0xff0b0c0e };   // text on lit buttons
    inline juce::Colour vfd      { 0xff071210 };   // display glass

    // Skins: 0 Studio (graphite hardware), 1 Classic (Voicemeeter-style blue-grey mixer, FL-style grey-blue workspace).
    // Only the neutrals change; the LED colours (teal / amber / red / green) are the same in both.
    inline int skin = 0;
    inline bool classic() { return skin == 1; }
    using ColourMap = std::vector<std::pair<juce::uint32, juce::uint32>>;
    ColourMap setSkin (int s);                              // returns old -> new for the neutrals that changed
    juce::Colour tone (juce::Colour);                       // Classic: a neutral grey becomes the skin's blue-grey (same brightness)
    void remapColours (juce::Component&, const ColourMap&); // fixes colours components captured with setColour, recursively
}

namespace Style
{
    juce::Font font (float height, bool bold = false);
    juce::Font display (float height);   // titles / headers: Bahnschrift (ships with Windows 10+), else Tahoma bold            // Tahoma - crisp classic UI font

    // ---- cached textures
    const juce::Image& noiseTile();      // fine grain for anodised panels
    const juce::Image& brushedStrip();   // horizontal brushed metal

    // ---- materials
    void shadow (juce::Graphics&, juce::Rectangle<float>, float radius, float size = 6.0f, float alpha = 0.5f);
    void surface (juce::Graphics&, juce::Rectangle<float>, float radius, juce::Colour base = Theme::panel, bool withShadow = true);
    void well (juce::Graphics&, juce::Rectangle<float>, float radius);
    void glow (juce::Graphics&, juce::Rectangle<float>, float radius, juce::Colour, float strength = 1.0f);
    void litFill (juce::Graphics&, juce::Rectangle<float>, float radius, juce::Colour);
    void brushed (juce::Graphics&, juce::Rectangle<float>, juce::Colour tint = juce::Colour (0xff3a3e45));
    void screw (juce::Graphics&, juce::Point<float> centre, float radius = 4.0f, float angle = 0.6f);
    void screws (juce::Graphics&, juce::Rectangle<float> panel, float inset = 7.0f);
    void engraved (juce::Graphics&, const juce::String&, juce::Rectangle<int>, juce::Justification, float size = 10.5f, juce::Colour = Theme::dim);
    void led (juce::Graphics&, juce::Rectangle<float>, juce::Colour, float level /*0..1*/);

    // ---- VFD / LCD seven-segment readout (digits, '.', ':', '-', ' ') with faint ghost segments
    void sevenSeg (juce::Graphics&, const juce::String& text, juce::Rectangle<float>, juce::Colour, bool ghost = true);

    // ---- identity
    void logoEmblem (juce::Graphics&, juce::Rectangle<float>, float glow = 0.0f, float lit = 1.0f);   // glossy tile, LED bars forming a V; lit = 0..1 for the intro
    void logoWordmark (juce::Graphics&, juce::Rectangle<float>, float alpha = 1.0f);
    juce::Image renderEmblem (int size);
    float wordmarkWidth (float height);   // to centre the wordmark
juce::Array<juce::Range<float>> wordmarkLetters (juce::Rectangle<float>);   // each letter's x span (for the intro's reveal)

    // Title-bar keys win over the resize border anywhere inside their (full-height) rectangle. Use it from findControlAtPoint.
    std::optional<juce::Component::WindowControlKind> frameKeyAt (const juce::DocumentWindow&, juce::Point<float>);
}
