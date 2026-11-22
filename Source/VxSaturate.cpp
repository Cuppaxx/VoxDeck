// VX Saturate: tape / tube / wavefold / bitcrush, optional 2x or 4x oversampling.
#include "VxUi.h"

using namespace juce;

namespace vx
{
class VxSaturate : public Processor
{
public:
    enum Mode { Tape = 0, Tube, Fold, Crush };
    static P::Layout layout()
    {
        P::Layout l;
        P::choice (l, "mode", "Mode", { "Tape", "Tube", "Fold", "Crush" }, 0);
        P::decibels (l, "drive", "Drive", 0.0f, 36.0f, 6.0f);
        P::percent (l, "bias", "Bias", 0.0f, -100.0f, 100.0f);
        P::percent (l, "tone", "Tone", 0.0f, -100.0f, 100.0f);
        P::number (l, "bits", "Bits", 2.0f, 16.0f, 8.0f, 1.0e9f, [] (float v) { return String (v, 1) + " bit"; }, "bit");
        P::number (l, "rate", "Downsample", 1.0f, 32.0f, 1.0f, 6.0f, [] (float v) { return v < 1.05f ? String ("Off") : String (CharPointer_UTF8 ("\xc3\xb7 ")) + String (v, 1); });
        P::choice (l, "oversampling", "Oversampling", { "Off", "2x", "4x" }, 0);
        P::toggle (l, "autogain", "Auto Gain", true);
        P::percent (l, "mix", "Mix", 100.0f);
        P::decibels (l, "output", "Output", -24.0f, 12.0f, 0.0f);
        return l;
    }
    VxSaturate() : Processor ("saturate", "VX Saturate", layout())
    {
        mode = raw ("mode"); drive = raw ("drive"); bias = raw ("bias"); tone = raw ("tone"); bits = raw ("bits"); rate = raw ("rate");
        os = raw ("oversampling"); autoG = raw ("autogain"); mix = raw ("mix"); out = raw ("output");
        presets = {
            { "Warm tape", { { "mode", Tape }, { "drive", 8 }, { "tone", -10 }, { "mix", 100 } } },
            { "Podcast warmth", { { "mode", Tube }, { "drive", 5 }, { "bias", 20 }, { "tone", -5 }, { "mix", 70 } } },
            { "Gritty tube", { { "mode", Tube }, { "drive", 18 }, { "bias", 35 }, { "oversampling", 1 }, { "mix", 85 } } },
            { "Radio fold", { { "mode", Fold }, { "drive", 10 }, { "tone", 20 }, { "oversampling", 2 }, { "mix", 60 } } },
            { "8-bit console", { { "mode", Crush }, { "drive", 0 }, { "bits", 6 }, { "rate", 6 }, { "mix", 100 } } },
            { "Lo-fi phone", { { "mode", Crush }, { "drive", 4 }, { "bits", 10 }, { "rate", 4 }, { "tone", 40 }, { "mix", 100 } } },
        };
    }
    AudioProcessorEditor* createEditor() override;

    ScopeTap<4096> scope;
    std::atomic<float> inPeak { 0.0f }, outPeak { 0.0f };

    static float shapeWith (float x, int m, float D, float b, float bitsV)
    {
        const float u = x * D;
        switch (m)
        {
            case Tape: return std::tanh (u + b * 0.5f) - std::tanh (b * 0.5f);
            case Tube:
            {
                auto f = [] (float v) { return v >= 0.0f ? 1.0f - std::exp (-v) : -(1.0f - std::exp (v * 1.6f)) / 1.6f; };
                return f (u + b * 0.6f) - f (b * 0.6f);
            }
            case Fold: return std::sin ((u + b * 0.5f) * MathConstants<float>::halfPi) - std::sin (b * 0.5f * MathConstants<float>::halfPi);
            default:
            {
                const float steps = std::exp2 (bitsV - 1.0f);
                return std::round (jlimit (-1.0f, 1.0f, u + b * 0.05f) * steps) / steps;
            }
        }
    }

private:
    std::atomic<float> *mode, *drive, *bias, *tone, *bits, *rate, *os, *autoG, *mix, *out;
    std::unique_ptr<dsp::Oversampling<float>> os2, os4;
    int curOs = -1, latency = 0;
    std::vector<float> dryDelay[2]; int dryW = 0;
    Smooth driveS, wetS, outS;
    float hold[2] {}; float holdCount = 0.0f;
    float dcX[2] {}, dcY[2] {};
    Svf lowS, highS; SvfState lowSt[2], highSt[2]; float lastTone = -999.0f;
    float lastKey = -1.0f;
    std::atomic<float> compGain { 1.0f };
    AudioBuffer<float> dryBuf;

    void prepare() override
    {
        os2 = std::make_unique<dsp::Oversampling<float>> (2, 1, dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
        os4 = std::make_unique<dsp::Oversampling<float>> (2, 2, dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
        os2->initProcessing ((size_t) maxBlock); os4->initProcessing ((size_t) maxBlock);
        for (auto& d : dryDelay) d.assign (64, 0.0f);
        dryBuf.setSize (2, maxBlock);
        curOs = -1; lastTone = -999.0f; lastKey = -1.0f;
        driveS.setTime (30.0f, sampleRate); driveS.reset (dbToGain (drive->load()));
        wetS.setTime (20.0f, sampleRate); wetS.reset (mix->load() * 0.01f);
        outS.setTime (20.0f, sampleRate); outS.reset (dbToGain (out->load()));
        onReset();
    }
    void onReset() override
    {
        if (os2) os2->reset();
        if (os4) os4->reset();
        for (auto& d : dryDelay) std::fill (d.begin(), d.end(), 0.0f);
        std::memset (dcX, 0, sizeof (dcX)); std::memset (dcY, 0, sizeof (dcY));
        for (auto& s : lowSt) s.reset();
        for (auto& s : highSt) s.reset();
    }

    float measureComp (int m, float D, float b, float bitsV) const
    {
        // keep a -12 dBFS sine at about the same RMS level
        double si = 0.0, so = 0.0;
        for (int i = 0; i < 64; ++i)
        {
            const float x = 0.25f * std::sin (MathConstants<float>::twoPi * (float) i / 64.0f);
            const float y = shapeWith (x, m, D, b, bitsV);
            si += x * x; so += y * y;
        }
        return so < 1.0e-12 ? 1.0f : (float) jlimit (0.05, 4.0, std::sqrt (si / so));
    }

    void process (float* const* ch, int numCh, int n) override
    {
        const int osIdx = jlimit (0, 2, (int) os->load());
        if (osIdx != curOs)
        {
            curOs = osIdx;
            latency = osIdx == 0 ? 0 : roundToInt (osIdx == 1 ? os2->getLatencyInSamples() : os4->getLatencyInSamples());
            latency = jmin (latency, 63);
            setLatencySamples (latency);
            onReset();
        }
        const int m = (int) mode->load();
        const float b = bias->load() * 0.01f, bv = bits->load();
        const float key = (float) m * 1000.0f + drive->load() * 7.0f + b * 3.0f + bv;
        if (key != lastKey) { compGain.store (measureComp (m, dbToGain (drive->load()), b, bv)); lastKey = key; }
        const float tn = tone->load();
        if (tn != lastTone)
        {
            lastTone = tn;
            const double db = tn * 0.06;   // +-6 dB tilt around 1.2 kHz
            lowS = Svf::make (FType::LowShelf, sampleRate, 1200.0, 0.5, -db);
            highS = Svf::make (FType::HighShelf, sampleRate, 1200.0, 0.5, db);
        }
        driveS.target = dbToGain (drive->load());
        wetS.target = mix->load() * 0.01f;
        outS.target = dbToGain (out->load()) * (autoG->load() > 0.5f ? compGain.load() : 1.0f);

        // keep the dry signal (delayed by the oversampling latency so the mix lines up)
        float inPk = 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            auto* d = dryBuf.getWritePointer (c);
            for (int i = 0; i < n; ++i)
            {
                const float x = ch[c][i];
                inPk = std::max (inPk, std::abs (x));
                if (latency > 0)
                {
                    auto& dl = dryDelay[c];
                    dl[(size_t) ((dryW + i) & 63)] = x;
                    d[i] = dl[(size_t) ((dryW + i - latency) & 63)];
                }
                else d[i] = x;
            }
        }
        dryW = (dryW + n) & 63;

        // shaper (oversampled if asked)
        const float D0 = driveS.cur;
        const float D1 = [&] { float v = 0; for (int i = 0; i < n; ++i) v = driveS.next(); return v; }();
        dsp::AudioBlock<float> block (ch, (size_t) numCh, (size_t) n);
        auto shapeBlock = [&] (dsp::AudioBlock<float>& blk)
        {
            const int len = (int) blk.getNumSamples();
            const float dd = (D1 - D0) / (float) jmax (1, len);
            for (size_t c = 0; c < blk.getNumChannels(); ++c)
            {
                auto* p = blk.getChannelPointer (c);
                float D = D0;
                for (int i = 0; i < len; ++i) { D += dd; p[i] = shapeWith (p[i], m, D, b, bv); }
            }
        };
        if (m == Crush)
        {
            // sample-and-hold downsampling (no oversampling: the aliasing is the point)
            const float r = rate->load();
            for (int i = 0; i < n; ++i)
            {
                holdCount += 1.0f;
                const bool take = holdCount >= r;
                if (take) holdCount -= r;
                for (int c = 0; c < numCh; ++c)
                {
                    if (take || r < 1.05f) hold[c] = ch[c][i];
                    ch[c][i] = hold[c];
                }
            }
            shapeBlock (block);
        }
        else if (osIdx == 0) shapeBlock (block);
        else
        {
            auto& o = osIdx == 1 ? *os2 : *os4;
            auto up = o.processSamplesUp (block);
            shapeBlock (up);
            o.processSamplesDown (block);
        }

        // DC blocker (bias / tube make DC), tone tilt, output, mix
        const bool dc = b != 0.0f || m == Tube;
        const float R = 1.0f - (float) (MathConstants<double>::twoPi * 8.0 / sampleRate);
        float outPk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float w = wetS.next(), og = outS.next();
            for (int c = 0; c < numCh; ++c)
            {
                float y = ch[c][i];
                if (dc) { const float v = y - dcX[c] + R * dcY[c]; dcX[c] = y; dcY[c] = v; y = v; }
                if (tn != 0.0f) y = highSt[c].run (highS, lowSt[c].run (lowS, y));
                y *= og;
                const float d = dryBuf.getSample (c, i);
                y = w >= 0.9999f ? y : d + (y - d) * w;
                ch[c][i] = y;
                outPk = std::max (outPk, std::abs (y));
            }
        }
        scope.push (ch[0], numCh > 1 ? ch[1] : nullptr, n);
        if (inPk > inPeak.load()) inPeak.store (inPk);
        if (outPk > outPeak.load()) outPeak.store (outPk);
    }
};

//==============================================================================
class ShapeView : public Component
{
public:
    ShapeView (VxSaturate& p) : sat (p) {}
    float scale = 1.0f, level = 0.0f;
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = full.reduced (10.0f * scale);
        auto X = [&] (float x) { return jmap (x, -1.0f, 1.0f, r.getX(), r.getRight()); };
        auto Y = [&] (float y) { return jmap (y, -1.2f, 1.2f, r.getBottom(), r.getY()); };
        for (float v : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
        {
            g.setColour (ui::gridColour (v == 0.0f ? 2.0f : 0.9f));
            g.drawVerticalLine (roundToInt (X (v)), r.getY(), r.getBottom());
            g.drawHorizontalLine (roundToInt (Y (v)), r.getX(), r.getRight());
        }
        g.setColour (ui::gridColour (1.8f)); g.drawLine (X (-1), Y (-1), X (1), Y (1), 1.0f);
        // the input's current peak range
        if (level > 0.001f)
        {
            const float l = jmin (1.0f, level);
            g.setColour (Theme::accent2.withAlpha (0.08f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (X (-l), r.getY(), X (l), r.getBottom()));
        }
        Path p;
        const int m = (int) sat.value ("mode");
        const int steps = m == VxSaturate::Crush ? 600 : 240;
        const float D = dbToGain (sat.value ("drive")), b = sat.value ("bias") * 0.01f, bits = sat.value ("bits");
        const float comp = sat.value ("autogain") > 0.5f ? 1.0f / jmax (1.0e-3f, std::abs (VxSaturate::shapeWith (0.99f, m, D, b, bits))) : 1.0f;
        for (int i = 0; i <= steps; ++i)
        {
            const float x = -1.0f + 2.0f * (float) i / (float) steps;
            const float y = jlimit (-1.2f, 1.2f, VxSaturate::shapeWith (x, m, D, b, bits) * jmin (1.0f, comp));
            if (i == 0) p.startNewSubPath (X (x), Y (y)); else p.lineTo (X (x), Y (y));
        }
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.toNearestInt());
        g.setColour (Theme::accent.withAlpha (0.2f)); g.strokePath (p, PathStrokeType (6.0f * scale));
        g.setColour (Theme::accent.brighter (0.3f)); g.strokePath (p, PathStrokeType (2.0f * scale));
        ui::gridLabel (g, "TRANSFER  in " + String (CharPointer_UTF8 ("\xe2\x86\x92")) + " out", { r.getX() + 2.0f, r.getY() + 1.0f, 200.0f, 12.0f * scale }, Justification::centredLeft, 10.0f * scale);
        ui::glassGlare (g, full);
    }
private:
    VxSaturate& sat;
};

class ScopeView : public Component
{
public:
    ScopeView (VxSaturate& p) : sat (p) {}
    float scale = 1.0f;
    void paint (Graphics& g) override
    {
        auto full = getLocalBounds().toFloat();
        ui::glass (g, full);
        auto r = full.reduced (8.0f * scale);
        for (float v : { -0.5f, 0.0f, 0.5f })
        {
            g.setColour (ui::gridColour (v == 0.0f ? 2.0f : 0.9f));
            g.drawHorizontalLine (roundToInt (r.getCentreY() - v * r.getHeight()), r.getX(), r.getRight());
        }
        float buf[4096];
        sat.scope.latest (buf, 4096);
        // trigger on a rising zero crossing so the picture stands still
        const int show = jmin (1600, (int) (sat.sampleRate * 0.025));
        int start = 4096 - show - 1;
        for (int i = 4096 - show - 2; i > 4096 - show - 1200 && i > 1; --i)
            if (buf[i - 1] < 0.0f && buf[i] >= 0.0f) { start = i; break; }
        Path p;
        for (int i = 0; i < show; ++i)
        {
            const float x = r.getX() + r.getWidth() * (float) i / (float) (show - 1);
            const float y = r.getCentreY() - jlimit (-1.1f, 1.1f, buf[start + i]) * r.getHeight() * 0.48f;
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.toNearestInt());
        g.setColour (Theme::accent2.withAlpha (0.2f)); g.strokePath (p, PathStrokeType (4.0f * scale));
        g.setColour (Theme::accent2.brighter (0.2f)); g.strokePath (p, PathStrokeType (1.3f * scale));
        ui::gridLabel (g, "OUTPUT", { r.getX() + 2.0f, r.getY() + 1.0f, 200.0f, 12.0f * scale }, Justification::centredLeft, 10.0f * scale);
        ui::glassGlare (g, full);
    }
private:
    VxSaturate& sat;
};

class VxSaturateEditor : public ui::Editor
{
public:
    VxSaturateEditor (VxSaturate& p) : Editor (p, 860, 520), sat (p), shape (p), scope (p),
        mode (p.apvts, "mode", { "TAPE", "TUBE", "FOLD", "CRUSH" }), osKeys (p.apvts, "oversampling", { "1x", "2x", "4x" }, Theme::accent2),
        autoG (p.apvts, "autogain", "AUTO GAIN"), drive (p.apvts, "drive", "Drive", Theme::accent2), bias (p.apvts, "bias", "Bias"),
        tone (p.apvts, "tone", "Tone"), bits (p.apvts, "bits", "Bits"), rate (p.apvts, "rate", "Downsample"), mix (p.apvts, "mix", "Mix"),
        out (p.apvts, "output", "Output")
    {
        for (auto* k : osKeys.keys) k->setTooltip ("Oversampling: less aliasing on heavy drive (adds a little latency)");
        inM.caption = "IN"; outM.caption = "OUT";
        addAndMakeVisible (shape); addAndMakeVisible (scope); addAndMakeVisible (mode); addAndMakeVisible (osKeys); addAndMakeVisible (autoG);
        addAndMakeVisible (inM); addAndMakeVisible (outM);
        for (auto* k : { &drive, &bias, &tone, &bits, &rate, &mix, &out }) addKnob (*k);
        setSize (baseW, baseH);
    }
    void layoutBody (Rectangle<int> r) override
    {
        const float s = sc();
        shape.scale = scope.scale = s;
        auto knobs = r.removeFromBottom (roundToInt (122.0f * s));
        r.removeFromBottom (roundToInt (12.0f * s));
        outM.setBounds (r.removeFromRight (roundToInt (22.0f * s)));
        r.removeFromRight (roundToInt (4.0f * s));
        inM.setBounds (r.removeFromRight (roundToInt (22.0f * s)));
        r.removeFromRight (roundToInt (8.0f * s));
        auto top = r.removeFromTop (roundToInt (26.0f * s));
        mode.setBounds (top.removeFromLeft (roundToInt (320.0f * s)));
        autoG.setBounds (top.removeFromRight (roundToInt (100.0f * s)));
        top.removeFromRight (roundToInt (10.0f * s));
        osKeys.setBounds (top.removeFromRight (roundToInt (120.0f * s)));
        osLabel = top.removeFromRight (roundToInt (110.0f * s));
        r.removeFromTop (roundToInt (8.0f * s));
        shape.setBounds (r.removeFromLeft (r.getHeight()));
        r.removeFromLeft (roundToInt (8.0f * s));
        scope.setBounds (r);
        knobPanel = knobs;
        ui::layoutRow (knobs.reduced (roundToInt (8.0f * s), roundToInt (12.0f * s)), { &drive, &bias, &tone, &bits, &rate, &mix, &out }, roundToInt (4.0f * s));
    }
    void paintBody (Graphics& g) override
    {
        section (g, knobPanel, "SATURATION");
        Style::engraved (g, "OVERSAMPLING", osLabel, Justification::centredRight, 9.5f * sc(), Theme::dim);
    }
    void tick() override
    {
        const bool crush = (int) sat.value ("mode") == VxSaturate::Crush;
        bits.setAlpha (crush ? 1.0f : 0.35f); rate.setAlpha (crush ? 1.0f : 0.35f);
        osKeys.setAlpha (crush ? 0.35f : 1.0f);
        const float ip = sat.inPeak.exchange (0.0f);
        shape.level = jmax (ip, shape.level * 0.9f);
        inM.set (gainToDb (ip)); outM.set (gainToDb (sat.outPeak.exchange (0.0f)));
        shape.repaint(); scope.repaint();
    }
private:
    VxSaturate& sat;
    ShapeView shape; ScopeView scope;
    ui::Segments mode, osKeys; ui::Key autoG;
    ui::Knob drive, bias, tone, bits, rate, mix, out;
    ui::Meter inM, outM;
    Rectangle<int> knobPanel, osLabel;
};

AudioProcessorEditor* VxSaturate::createEditor() { return new VxSaturateEditor (*this); }
std::unique_ptr<Processor> makeSaturate() { return std::make_unique<VxSaturate>(); }
}
