#pragma once
#include "VxCore.h"
#include "Style.h"

// Editor kit for the VX suite: a machined faceplate with a brushed header (VX badge, preset key, A/B compare),
// big knobs with engraved captions and LCD readouts (double-click the readout to type a value), segmented keys
// for modes, LED meters and recessed VFD-glass displays. Everything scales with the window.
namespace vx::ui
{
using APVTS = juce::AudioProcessorValueTreeState;

// ---- materials
void glass (juce::Graphics&, juce::Rectangle<float>);                       // recessed display glass with a faint glare
void glassGlare (juce::Graphics&, juce::Rectangle<float>);                  // draw last, over the display contents
void readout (juce::Graphics&, juce::Rectangle<float>, const juce::String&, juce::Colour, float fontH);
void gridLabel (juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Justification, float h);
juce::Colour gridColour (float strength = 1.0f);
float parseValue (const juce::RangedAudioParameter&, const juce::String& text);   // "1.2k", "350 ms", "-6", "2s"
// equal-width row of components
inline void layoutRow (juce::Rectangle<int> r, std::initializer_list<juce::Component*> cs, int gap = 0)
{
    const int n = (int) cs.size();
    if (n == 0) return;
    const int w = (r.getWidth() - gap * (n - 1)) / n;
    for (auto* c : cs) { if (c != nullptr) c->setBounds (r.removeFromLeft (w)); r.removeFromLeft (gap); }
}

// Static transfer curve (input dB -> output dB) with the live input level riding on it.
class TransferView : public juce::Component
{
public:
    void paint (juce::Graphics&) override;
    std::function<float (float)> curve;   // dB in -> dB out
    float levelIn = -100.0f, lo = -60.0f, hi = 0.0f, scale = 1.0f;
    juce::String caption;
};

// ---- controls
class Knob : public juce::Component, private juce::AudioProcessorParameter::Listener, private juce::AsyncUpdater
{
public:
    Knob (APVTS&, const juce::String& paramId, const juce::String& caption, juce::Colour accent = Theme::accent);
    ~Knob() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;   // on the readout: type a value
    juce::Slider slider;
    juce::String caption;
    juce::Colour accent;
    float scale = 1.0f;
private:
    void parameterValueChanged (int, float) override { triggerAsyncUpdate(); }
    void parameterGestureChanged (int, bool) override {}
    void handleAsyncUpdate() override { repaint(); }
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<APVTS::SliderAttachment> att;
    std::unique_ptr<juce::TextEditor> typing;
    juce::Rectangle<int> readoutArea;
};

// A backlit LED key for a bool parameter.
class Key : public juce::TextButton
{
public:
    Key (APVTS&, const juce::String& paramId, const juce::String& text, juce::Colour lit = Theme::accent);
private:
    std::unique_ptr<APVTS::ButtonAttachment> att;
};

// A row of connected keys for a choice parameter (TAPE | TUBE | FOLD | CRUSH).
class Segments : public juce::Component
{
public:
    Segments (APVTS&, const juce::String& paramId, juce::StringArray labels = {}, juce::Colour lit = Theme::accent);
    void resized() override;
    void refresh();
    juce::OwnedArray<juce::TextButton> keys;
    std::function<void (int)> onChange;
    bool vertical = false;
private:
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
    int current = 0;
};

// A key showing a choice parameter's value; click for a menu of all choices.
class ChoiceKey : public juce::TextButton
{
public:
    ChoiceKey (APVTS&, const juce::String& paramId, const juce::String& prefix = {});
    juce::String prefix;
private:
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
};

// Segmented LED meter: Level (dBFS, bottom up, teal -> amber -> red) or GainReduction (top down, amber).
class Meter : public juce::Component
{
public:
    enum Mode { Level, GainReduction };
    explicit Meter (Mode m = Level) : mode (m) {}
    void set (float db);              // level dBFS, or reduction in dB (positive)
    void paint (juce::Graphics&) override;
    Mode mode;
    float range = 60.0f;              // Level: -range..+6 ; GR: 0..range
    juce::String caption;
private:
    float shown = -100.0f, peak = -100.0f; int peakHold = 0;
};

//==============================================================================
// Base editor. Subclasses lay out their body and paint their displays; tick() runs at ~30 Hz.
class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    Editor (Processor&, int defaultW, int defaultH);
    ~Editor() override;
    void paint (juce::Graphics&) final;
    void resized() final;
    float sc() const { return scaleFactor; }
    void pump() { tick(); }   // one display update now (snapshots / tests)

protected:
    virtual void layoutBody (juce::Rectangle<int>) = 0;
    virtual void paintBody (juce::Graphics&) {}
    virtual void tick() {}
    // a titled sub-panel of the faceplate (engraved legend, thin frame)
    void section (juce::Graphics&, juce::Rectangle<int>, const juce::String& title) const;
    void addKnob (Knob&);
    void finishSetup();   // last line of every subclass constructor: sizes the editor and lays it out
    Processor& vxp;
    const int baseW, baseH;

private:
    void timerCallback() override;
    void showPresetMenu();
    void refreshHeader();
    float scaleFactor = 1.0f;
    bool ready = false;   // no layout until the subclass exists (JUCE resizes from inside setResizeLimits)
    juce::Rectangle<int> header;
    juce::TextButton presetKey, aKey { "A" }, bKey { "B" }, copyKey { juce::CharPointer_UTF8 ("A\xe2\x86\x92" "B") };
    juce::Array<Knob*> knobList;
    float cpuShown = 0.0f;
    int lastPreset = -2;
    int slowTick = 0;
};

//==============================================================================
// Log-frequency axis helper for displays.
struct FreqAxis
{
    juce::Rectangle<float> r;
    float lo = 20.0f, hi = 20000.0f;
    float x (float f) const { return r.getX() + r.getWidth() * std::log (juce::jmax (1.0f, f) / lo) / std::log (hi / lo); }
    float f (float px) const { return lo * std::pow (hi / lo, (px - r.getX()) / r.getWidth()); }
    void drawGrid (juce::Graphics&, float dbLo, float dbHi, float dbStep, float labelH, bool dbLabels = true) const;
    float y (float db, float dbLo, float dbHi) const { return juce::jmap (db, dbLo, dbHi, r.getBottom(), r.getY()); }
};

// Real-time spectrum from a ScopeTap: Hann-windowed FFT, a +3 dB/oct display tilt, fast rise / slow fall.
class Spectrum
{
public:
    static constexpr int order = 12, size = 1 << order, points = 320;
    explicit Spectrum (double sampleRate = 48000.0) : sr (sampleRate) {}
    template <int N> void update (const ScopeTap<N>& tap) { tap.latest (time.data(), size); analyse(); }
    juce::Path path (const FreqAxis&, float dbLo, float dbHi, bool closed) const;
    double sr;
    float fall = 0.82f;
    float levelAt (float freq) const;
private:
    void analyse();
    juce::dsp::FFT fft { order };
    std::array<float, size> time {};
    std::array<float, size * 2> work {};
    std::array<float, points> db {};
    bool first = true;
};

// Scrolling level / gain-reduction history (newest on the right). Pull points in with feed().
class HistoryView : public juce::Component
{
public:
    HistoryView();
    void feed (HistoryFifo&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    float dbLo = -60.0f, dbHi = 6.0f, grRange = 24.0f;
    juce::RangedAudioParameter* threshold = nullptr;   // draggable threshold line (optional)
    juce::String thresholdName { "THRESHOLD" };
    juce::RangedAudioParameter* threshold2 = nullptr;  // second line (gate hysteresis: close level), display only
    float threshold2Offset = 0.0f;
    bool showGr = true, showOut = true;
    juce::String flagName;                              // e.g. "CLOSED", "S"
    juce::Colour flagColour = Theme::danger;
    bool flagWhenZero = false;                          // shade where flag == 0 (gate: closed)
    juce::String caption;
    float scale = 1.0f;
private:
    float yFor (float db) const;
    std::vector<HistoryPoint> ring;
    int head = 0;
    bool dragging = false, hoverLine = false;
};
}
