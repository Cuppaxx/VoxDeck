#include "MicStarters.h"
#include "VxCore.h"

using namespace juce;

namespace MicStarters
{
String variantName (Variant v)
{
    switch (v)
    {
        case Variant::Broadcast: return "Broadcast";
        case Variant::NoisyRoom: return "Noisy room";
        default: return "Natural";
    }
}

//==============================================================================
// The table (docs/mic-presets.md section 3). Deviations from the spec are marked "spec:".
namespace
{
Band bell (float f, float g, float q, bool cond = false) { return { f, g, q, 0, cond }; }
Band lowShelf (float f, float g, bool cond = false) { return { f, g, 0.7f, 1, cond }; }
Band highShelf (float f, float g) { return { f, g, 0.7f, 2, false }; }

constexpr float light = 1.0f, lightMedium = 1.5f, medium = 2.0f, mediumFirm = 3.0f, firm = 4.0f;

std::vector<Mic> makeTable()
{
    using F = Family;
    std::vector<Mic> t;
    auto add = [&] (Mic m) { t.push_back (std::move (m)); };
    const String sm7bTip = "Very low output: it needs about 60 dB of clean gain, or an inline booster (Cloudlifter, FetHead). Set both switches on the back "
                           "(bass roll-off, presence boost) to flat - the preset assumes flat. Talk into the end, 3-8 cm from the windscreen.";
    // ---- dynamics
    add ({ "Shure", "SM7B", "Smooth, dark, flat; strong proximity effect; very low output", F::Dynamic, 70, 18,
           { bell (250, -2.0f, 1.0f) }, { bell (4500, 2.5f, 0.9f), highShelf (10000, 2.0f) }, 3.0f, 12, 120, light, 6500, 0, 0, sm7bTip, -3.0f });
    add ({ "Shure", "SM58 / Beta 58A", "Presence peak around 5 kHz, rolls off above ~10 kHz; boomy up close", F::Dynamic, 90, 18,
           { bell (220, -2.5f, 1.0f) }, { highShelf (11000, 2.5f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "Talk into the top of the grille (not across it), 5-10 cm away. Closer gets boomy (proximity effect).", -3.0f });
    add ({ "Shure", "MV7 / MV7+ / MV7X", "Broadcast dynamic, already presence-tuned; often used in untreated rooms", F::Dynamic, 80, 12,
           { bell (300, -2.0f, 1.0f) }, { bell (5000, 1.0f, 1.0f), highShelf (10000, 1.5f) }, 3.0f, 12, 120, light, 6500, 1, 0,
           "End-address: talk into the end, 5-10 cm. Over USB, switch off Auto Level and the built-in EQ / limiter in the MOTIV app so they don't fight these settings.", -3.0f });
    add ({ "Shure", "SM57", "Mid-forward with a presence peak, thin highs", F::Dynamic, 100, 12,
           { bell (1000, -1.5f, 1.2f) }, { highShelf (9000, 2.5f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "Talk into the end, 5 cm or so, slightly off-axis to soften plosives.", -3.0f });
    add ({ "Sennheiser", "MD 421", "Presence-forward dynamic with a 5-position bass control", F::Dynamic, 80, 12,
           { bell (250, -2.0f, 1.0f) }, { highShelf (10000, 1.5f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "Set the bass switch to M (full range); the HPF here does the low-cut. Talk into the end, 5-10 cm.", -3.0f });
    add ({ "Sennheiser", "e835 / e845 / e945", "Handheld dynamics with a presence lift around 4-6 kHz", F::Dynamic, 90, 12,
           { bell (220, -2.0f, 1.0f) }, { highShelf (11000, 2.0f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "Talk into the top of the grille, 5-10 cm. The e945 is supercardioid: aim its back slightly away from your speakers.", -3.0f });
    add ({ "Rode", "PodMic / Procaster", "Dark broadcast dynamics", F::Dynamic, 80, 12,
           { bell (300, -2.0f, 1.0f) }, { bell (5000, 2.0f, 0.9f), highShelf (10000, 2.5f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "Low output: give it plenty of interface gain (about 60 dB). Talk into the end, close (3-8 cm).", -3.0f });
    add ({ "Electro-Voice", "RE20 / RE320", "Flat with controlled proximity effect, slightly dark", F::Dynamic, 70, 12,
           { bell (300, -1.5f, 1.0f) }, { highShelf (10000, 2.0f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "End-address. RE20: bass roll-off switch off. RE320: use the flat (vocal) curve, not the kick-drum curve.", -4.0f });
    add ({ "Generic", "dynamic mic", "Any dynamic mic (cardioid, end- or top-address)", F::Dynamic, 80, 12,
           { bell (250, -2.0f, 1.0f) }, { bell (4500, 1.5f, 1.0f), highShelf (10000, 2.0f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "Close up (5-10 cm), straight on. Peaks around -12 dBFS on the input meter.", -3.0f });
    // ---- condensers (XLR)
    const String ldcTip = "Speak into the front (logo side), 15-20 cm, with a pop filter. Condensers hear the room: soft furnishings behind you help more than any setting.";
    add ({ "Neumann", "TLM 103", "Very low self-noise, open, clear presence rise above ~5 kHz; hears the room", F::Condenser, 75, 12,
           { bell (300, -1.5f, 1.0f), bell (3200, -1.0f, 2.0f, true) }, {}, 3.0f, 12, 120, medium, 7000, 0, 0, ldcTip, -5.0f });
    add ({ "Neumann", "TLM 102", "Bright, forward presence bump around 6 kHz", F::Condenser, 80, 12,
           { bell (320, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, mediumFirm, 6000, 0, 0, ldcTip, -5.0f });
    add ({ "Neumann", "TLM 107 / U 87", "Very neutral large-diaphragm condensers", F::Condenser, 70, 12,
           { bell (300, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, medium, 7000, 0, 0, ldcTip, -5.0f });
    add ({ "Neumann", "TLM 49", "Smoother, warmer top than the TLM 103", F::Condenser, 70, 12,
           { bell (300, -1.5f, 1.0f) }, { highShelf (10000, 1.5f) }, 3.0f, 12, 120, medium, 7000, 0, 0, ldcTip, -5.0f });
    add ({ "Lewitt", "LCT 440 PURE / LCT 240 PRO", "Clean, fairly bright LDCs; hear the room", F::Condenser, 80, 12,
           { bell (350, -1.5f, 1.0f) }, { lowShelf (150, 1.0f, true) }, 3.0f, 12, 120, medium, 7000, 0, 0, ldcTip, -5.0f });
    add ({ "Lewitt", "LCT 640 TS / LCT 540 S", "Very neutral and detailed", F::Condenser, 70, 12,
           { bell (300, -1.5f, 1.0f) }, {}, 2.75f, 12, 120, lightMedium, 7000, 0, 0, ldcTip, -5.0f });
    add ({ "Audio-Technica", "AT2020", "Bright 5-10 kHz lift, a little thin; picks up the room", F::Condenser, 80, 12,
           { bell (3500, -1.5f, 1.5f, true) }, { lowShelf (150, 1.5f) }, 3.0f, 12, 120, firm, 6500, 0, 0,
           "15 cm with a pop filter, front (logo side) towards you, back towards your keyboard and speakers.", -6.0f });
    add ({ "Audio-Technica", "AT4040 / AT2035", "Smoother than the AT2020, still bright-ish", F::Condenser, 80, 12,
           { bell (300, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, medium, 6500, 0, 0, ldcTip, -5.0f });
    add ({ "Sennheiser", "MK 4 / MK 8", "Neutral-bright large-diaphragm condensers", F::Condenser, 80, 12,
           { bell (300, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, medium, 7000, 0, 0, ldcTip, -5.0f });
    add ({ "Rode", "NT1 / NT1-A", "Very quiet, bright top (the NT1-A especially)", F::Condenser, 80, 12,
           { bell (300, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, mediumFirm, 6500, 0, 0, ldcTip, -5.0f });
    add ({ "Generic", "condenser mic", "Any XLR condenser (cardioid)", F::Condenser, 80, 12,
           { bell (300, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, medium, 6500, 0, 0, ldcTip, -5.0f });
    // ---- USB
    add ({ "Blue / Logitech", "Yeti", "Side-address condenser; boxy, honky mids; hears keyboard and room", F::Usb, 100, 12,
           { bell (450, -3.0f, 1.2f), bell (1000, -1.5f, 2.0f) }, { bell (4000, 1.5f, 1.0f), highShelf (11000, 1.5f) }, 3.0f, 12, 120, medium, 6500, 1, 1,
           "Speak into the side with the logo (not the top), 10-15 cm. Cardioid mode (the heart symbol), gain knob about a third of the way, Windows input level 100%.", -4.0f });
    add ({ "Blue / Logitech", "Yeti X / Yeti Nano", "Like the Yeti, a touch tighter", F::Usb, 100, 12,
           { bell (400, -2.5f, 1.2f) }, { bell (4000, 1.0f, 1.0f), highShelf (11000, 1.5f) }, 3.0f, 12, 120, medium, 6500, 1, 1,
           "Speak into the side with the logo (not the top), 10-15 cm, cardioid mode, gain about a third.", -4.0f });
    add ({ "HyperX", "QuadCast / QuadCast S / SoloCast", "Side-address condensers, a little boomy / boxy, sensitive to desk thumps", F::Usb, 90, 12,
           { bell (280, -2.5f, 1.0f) }, { bell (5000, 1.5f, 1.0f), highShelf (10000, 1.0f) }, 3.0f, 12, 120, medium, 6500, 1, 0,
           "Speak into the front (the HyperX logo side), not the top: the top is the tap-to-mute pad. Use the shock mount and cardioid mode.", -4.0f });
    add ({ "Audio-Technica", "AT2020USB+ / AT2020USB-X", "USB versions of the AT2020: bright, a little thin", F::Usb, 80, 12,
           { bell (3500, -1.5f, 1.5f, true) }, { lowShelf (150, 1.5f) }, 3.0f, 12, 120, firm, 6500, 0, 0,
           "15 cm with a pop filter, front towards you. Leave the mic's mix knob towards the mic side if you monitor through the headphone jack.", -6.0f });
    add ({ "Rode", "NT-USB / NT-USB+", "Bright USB condenser", F::Usb, 80, 12,
           { bell (320, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, medium, 6500, 0, 0,
           "Front (logo side) towards you, 15-20 cm, with the included pop filter.", -4.0f });
    add ({ "Rode", "PodMic USB", "Dark broadcast dynamic over USB", F::Usb, 80, 12,
           { bell (300, -2.0f, 1.0f) }, { bell (5000, 2.0f, 0.9f), highShelf (10000, 2.0f) }, 3.0f, 12, 120, light, 6500, 0, 0,
           "Talk into the end, close (3-8 cm). In RODE Central / UNIFY switch off the APHEX processing so it isn't doubled.", -3.0f });
    add ({ "Sennheiser", "Profile USB", "Clean USB condenser, slightly bright", F::Usb, 90, 12,
           { bell (350, -1.5f, 1.0f) }, {}, 3.0f, 12, 120, medium, 6500, 0, 0,
           "Front towards you, 15 cm. Use the desk stand's tilt to point it at your mouth, away from the keyboard.", -4.0f });
    add ({ "Elgato", "Wave:3 / Wave:1", "Condensers, mid-forward", F::Usb, 90, 12,
           { bell (500, -2.0f, 1.2f) }, { highShelf (10000, 1.5f) }, 3.0f, 12, 120, medium, 6500, 0, 0,
           "10-15 cm. In Wave Link, leave the mic's own effects off so they aren't stacked on these.", -4.0f });
    add ({ "Generic", "USB condenser", "Any USB condenser", F::Usb, 100, 12,
           { bell (400, -2.5f, 1.2f) }, { highShelf (10000, 1.5f) }, 3.0f, 12, 120, medium, 6500, 1, 0,
           "10-15 cm, front towards you, back towards the keyboard. Windows input level 100%, mic gain so the loudest words reach about -12 dBFS.", -4.0f });
    add ({ "Generic", "gaming headset / earbuds", "Narrow-band, thin, nasal, often noisy. Helps a lot, but it won't sound like a studio mic.", F::Headset, 120, 12,
           { bell (2500, -2.0f, 1.5f) }, { lowShelf (200, 2.0f) }, 3.5f, 12, 120, light, 6500, 2, 1,
           "Boom about two fingers from the corner of your mouth (not in front: that's where the breath noise is). Windows input level around 80-100%.", -10.0f });
    return t;
}
}

const std::vector<Mic>& mics()
{
    static const std::vector<Mic> t = makeTable();
    return t;
}

int findMic (const String& q)
{
    const auto key = q.toLowerCase().removeCharacters (" -_/.+:");
    if (key.isEmpty()) return -1;
    const auto& t = mics();
    for (int i = 0; i < (int) t.size(); ++i)
        if ((t[(size_t) i].brand + t[(size_t) i].model).toLowerCase().removeCharacters (" -_/.+:") == key) return i;
    for (int i = 0; i < (int) t.size(); ++i)
    {
        auto models = StringArray::fromTokens (t[(size_t) i].model, "/", "");
        for (auto& m : models)
            if (m.toLowerCase().removeCharacters (" -_/.+:") == key || key.endsWith (m.toLowerCase().removeCharacters (" -_/.+:"))) return i;
    }
    for (int i = 0; i < (int) t.size(); ++i)
        if ((t[(size_t) i].brand + t[(size_t) i].model).toLowerCase().removeCharacters (" -_/.+:").contains (key)) return i;
    return -1;
}

//==============================================================================
// Variant rules (docs/mic-presets.md section 1)
namespace
{
struct Plan
{
    float hpf; int slopeIdx;
    std::vector<Band> sub, add;
    float ratio, attack, release, compThr, grTarget;
    float deEssStrength, deEssFreq, deEssRange, deEssTarget;
    float denoiseAmount;   // 0 = no denoise slot
    float expRatio, expRange;
    bool leveler;
};

int slopeIndex (int db) { return db >= 48 ? 5 : db >= 36 ? 4 : db >= 24 ? 3 : db >= 18 ? 2 : db >= 12 ? 1 : 0; }

Plan plan (const Mic& m, Variant v)
{
    Plan p;
    const bool noisy = v == Variant::NoisyRoom, broad = v == Variant::Broadcast;
    p.hpf = m.hpf + (noisy ? 20.0f : 0.0f);
    p.slopeIdx = slopeIndex (m.hpfSlope);
    p.sub = m.subtractive;
    if (noisy)
    {
        // "slightly tighter low-mids": the low-mid cut gets 1 dB deeper (or a gentle one appears)
        bool done = false;
        for (auto& b : p.sub) if (! b.conditional && b.type == 0 && b.freq < 600.0f && b.gain < 0.0f) { b.gain -= 1.0f; done = true; break; }
        if (! done) p.sub.push_back (bell (250, -1.0f, 1.0f));
    }
    p.add = m.additive;
    if (broad) for (auto& b : p.add) if (! b.conditional && b.gain > 0.0f && b.freq >= 3000.0f) b.gain = jmin (3.0f, b.gain + 0.5f);   // a touch more presence / air
    p.ratio = broad ? jmin (4.0f, m.ratio + 0.5f) : jmax (2.5f, m.ratio - 0.5f);
    p.attack = broad ? m.attack - 2.0f : m.attack + 3.0f;
    p.release = broad ? m.release - 20.0f : m.release + 20.0f;
    p.grTarget = broad ? 6.0f : 4.5f;
    p.compThr = broad ? -28.0f : -24.0f;
    p.deEssStrength = m.deEss <= 0.0f ? 0.0f : broad ? jmin (4.0f, m.deEss + 1.0f) : jmax (1.0f, m.deEss - 0.5f);
    p.deEssFreq = m.deEssFreq;
    p.deEssRange = 2.5f + 1.4f * p.deEssStrength;                  // light ~4 dB, medium ~5.3, firm ~8
    p.deEssTarget = jmin (p.deEssRange - 0.5f, 3.0f + 0.75f * p.deEssStrength);
    const int dn = noisy ? jmax (2, m.denoise + 1) : m.denoise;
    p.denoiseAmount = dn <= 0 ? 0.0f : dn == 1 ? 45.0f : dn == 2 ? 70.0f : 85.0f;
    p.expRatio = (noisy ? 2.5f : 2.0f) + (m.expander > 0 ? 0.5f : 0.0f);
    p.expRange = jmin (15.0f, (noisy ? 14.0f : 10.0f) + (m.expander > 0 ? 3.0f : 0.0f));
    p.leveler = broad;
    return p;
}

vx::Processor* vxOf (const std::shared_ptr<FxSlot>& s) { return s != nullptr ? dynamic_cast<vx::Processor*> (s->proc.get()) : nullptr; }

void setBand (vx::Processor& eq, int idx, const Band& b, bool on)
{
    const String k = "b" + String (idx + 1);
    eq.setValue (k + "type", (float) b.type);
    eq.setValue (k + "freq", b.freq);
    eq.setValue (k + "gain", b.gain);
    eq.setValue (k + "q", b.q);
    eq.setValue (k + "on", on ? 1.0f : 0.0f);
}

// fixed band layout, so calibration can find its bands again
constexpr int condSubBand = 4, boomBand = 5, condAddBand = 4;
}

std::vector<std::shared_ptr<FxSlot>> build (FxChain& chain, int micIndex, Variant v)
{
    std::vector<std::shared_ptr<FxSlot>> out;
    if (! isPositiveAndBelow (micIndex, (int) mics().size())) return out;
    const auto& m = mics()[(size_t) micIndex];
    const auto p = plan (m, v);
    auto make = [&] (const String& id, const String& name) -> vx::Processor*
    {
        auto s = chain.makeVxSlot (id);
        if (s == nullptr) return nullptr;
        s->name = name;
        out.push_back (s);
        return vxOf (s);
    };
    // 1. input trim + high-pass
    if (auto* eq = make ("eq", "VX EQ - Trim + HPF (" + m.brand + " " + m.model + ")"))
    {
        setBand (*eq, 0, { p.hpf, 0.0f, 0.71f, 3, false }, true);
        eq->setValue ("b1slope", (float) p.slopeIdx);
        // inaudible top cut: nothing useful for a voice lives above 18 kHz (Discord's codec drops it anyway), and keeping
        // it out lets the limiter hold -1 dBTP without guessing at near-Nyquist peaks
        setBand (*eq, 1, { 18000.0f, 0.0f, 0.71f, 4, false }, true);
        eq->setValue ("b2slope", 1.0f);
    }
    // 2. denoise (noisy rooms, USB / room mics)
    if (p.denoiseAmount > 0.0f)
        if (auto* d = make ("denoise", "VX Denoise"))
        {
            d->setValue ("amount", p.denoiseAmount);
            d->setValue ("vadgate", 0.0f);
            d->setValue ("breaths", 40.0f);
        }
    // 3. expander (never a hard gate)
    if (auto* g = make ("gate", "VX Gate - Expander"))
    {
        g->setValue ("threshold", -55.0f);
        g->setValue ("ratio", p.expRatio);
        g->setValue ("range", p.expRange);
        g->setValue ("hysteresis", 3.0f);
        g->setValue ("attack", 2.0f);
        g->setValue ("hold", 60.0f);
        g->setValue ("release", 220.0f);
        g->setValue ("schpf", 120.0f);
    }
    // 4. subtractive EQ
    if (auto* eq = make ("eq", "VX EQ - Clean-up"))
    {
        int idx = 0;
        for (auto& b : p.sub)
        {
            if (b.conditional) setBand (*eq, condSubBand, b, false);
            else if (idx < condSubBand) setBand (*eq, idx++, b, true);
        }
        setBand (*eq, boomBand, bell (180, 0.0f, 1.0f), false);   // proximity-boom cut, set by calibration
    }
    // 5. compressor (consistency, not loudness)
    if (auto* c = make ("comp", "VX Comp - Compressor"))
    {
        c->setValue ("threshold", p.compThr);
        c->setValue ("ratio", p.ratio);
        c->setValue ("knee", 6.0f);
        c->setValue ("attack", p.attack);
        c->setValue ("release", p.release);
        c->setValue ("makeup", 0.0f);
        c->setValue ("schpf", 100.0f);
        c->setValue ("detect", 1.0f);   // RMS: smoother on speech
    }
    // 6. de-esser (split band, dynamic)
    if (p.deEssStrength > 0.0f)
        if (auto* d = make ("deess", "VX De-Ess"))
        {
            d->setValue ("freq", p.deEssFreq);
            d->setValue ("threshold", -30.0f);
            d->setValue ("range", p.deEssRange);
            d->setValue ("mode", 0.0f);
            d->setValue ("release", 60.0f);
        }
    // 7. additive EQ (presence / air / body) + loudness makeup on its output
    if (auto* eq = make ("eq", "VX EQ - Presence"))
    {
        int idx = 0;
        for (auto& b : p.add)
        {
            if (b.conditional) setBand (*eq, condAddBand, b, false);
            else if (idx < condAddBand) setBand (*eq, idx++, b, true);
        }
        eq->setValue ("output", 6.0f);   // calibration sets the real makeup (B1 at about -17 LUFS)
    }
    // 8. leveler (Broadcast, optional: off)
    if (p.leveler)
        if (auto* c = make ("comp", "VX Comp - Leveler (optional)"))
        {
            c->setValue ("threshold", -26.0f);
            c->setValue ("ratio", 1.5f);
            c->setValue ("knee", 12.0f);
            c->setValue ("attack", 60.0f);
            c->setValue ("release", 900.0f);
            c->setValue ("detect", 1.0f);
            out.back()->enabled = false;
        }
    // 9. true-peak limiter at -1 dBTP, transparent
    if (auto* l = make ("limit", "VX Limit - Ceiling -1 dBTP"))
    {
        l->setValue ("ceiling", -1.3f);   // sample ceiling a hair under -1: the output then measures <= -1.0 dBTP (BS.1770 meter)
        l->setValue ("release", 100.0f);
        l->setValue ("lookahead", 1.5f);   // B1 only: the A1 monitor is tapped before the first slot with latency, so it stays at zero
        l->setValue ("truepeak", 1.0f);
        l->setValue ("gain", 0.0f);
    }
    for (auto& s : out) if (auto* vp = vxOf (s)) vp->currentPreset = -1;
    return out;
}

std::unique_ptr<XmlElement> apply (FxChain& chain, int micIndex, Variant v)
{
    auto before = chain.toXml ("MicChain");
    auto slots = build (chain, micIndex, v);
    if (slots.empty()) return before;
    chain.clear();
    for (auto& s : slots) chain.add (s);
    return before;
}

std::unique_ptr<XmlElement> toVoxPreset (int micIndex, Variant v)
{
    if (! isPositiveAndBelow (micIndex, (int) mics().size())) return nullptr;
    FxChain tmp;
    tmp.prepare (48000.0, 512);
    for (auto& s : build (tmp, micIndex, v)) tmp.add (s);
    const auto& m = mics()[(size_t) micIndex];
    auto x = std::make_unique<XmlElement> ("VoxPreset");
    x->setAttribute ("version", 1);
    x->setAttribute ("name", m.presetName (v));
    x->setAttribute ("app", "VoxDeck");
    x->setAttribute ("created", "2026-11-22T00:00:00");   // fixed: regenerating gives identical files
    x->setAttribute ("starter", 1);
    x->setAttribute ("mic", m.id());
    x->setAttribute ("variant", variantName (v));
    x->setAttribute ("description", m.character);
    x->setAttribute ("tip", m.tip);
    x->addChildElement (tmp.toXml ("MicChain").release());
    return x;
}

int installStarters (const File& dir, bool overwrite)
{
    dir.createDirectory();
    int n = 0;
    for (int i = 0; i < (int) mics().size(); ++i)
        for (auto v : { Variant::Natural, Variant::Broadcast, Variant::NoisyRoom })
        {
            const auto& m = mics()[(size_t) i];
            const auto f = dir.getChildFile (File::createLegalFileName ("Starter - " + m.brand.replace ("/", "-") + " " + m.model.replace (" / ", ", ").replace ("/", "-")
                                                                        + " - " + variantName (v)) + ".voxpreset");
            if (f.existsAsFile() && ! overwrite) continue;
            if (auto x = toVoxPreset (i, v)) if (x->writeTo (f)) ++n;
        }
    return n;
}

//==============================================================================
// Loudness (ITU-R BS.1770 / EBU R128), true peak
namespace
{
struct KWeight
{
    vx::Svf shelf, hp;
    vx::SvfState s[2][2];
    explicit KWeight (double sr)
    {
        shelf = vx::Svf::make (vx::FType::HighShelf, sr, 1681.974, 0.7072, 3.99984);
        hp = vx::Svf::make (vx::FType::LowCut, sr, 38.1355, 0.5003, 0.0);
    }
    float run (int c, float x) { return s[c][1].run (hp, s[c][0].run (shelf, x)); }
};

// mean-square of the K-weighted signal in 100 ms steps
std::vector<double> kBlocks (const AudioBuffer<float>& b, double sr)
{
    KWeight k (sr);
    const int step = (int) (0.1 * sr), nCh = jmin (2, b.getNumChannels());
    std::vector<double> out;
    double acc = 0.0; int cnt = 0;
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        for (int c = 0; c < nCh; ++c) { const float y = k.run (c, b.getSample (c, i)); acc += (double) y * y; }
        if (++cnt == step) { out.push_back (acc / step); acc = 0.0; cnt = 0; }
    }
    return out;
}

double toLufs (double ms) { return -0.691 + 10.0 * std::log10 (jmax (1.0e-15, ms)); }
}

float integratedLufs (const AudioBuffer<float>& b, double sr)
{
    const auto blocks = kBlocks (b, sr);
    std::vector<double> m;   // 400 ms windows, 75 % overlap
    for (size_t i = 3; i < blocks.size(); ++i) m.push_back ((blocks[i] + blocks[i - 1] + blocks[i - 2] + blocks[i - 3]) * 0.25);
    double sum = 0; int n = 0;
    for (auto v : m) if (toLufs (v) > -70.0) { sum += v; ++n; }
    if (n == 0) return -100.0f;
    const double rel = toLufs (sum / n) - 10.0;
    sum = 0; n = 0;
    for (auto v : m) if (toLufs (v) > -70.0 && toLufs (v) > rel) { sum += v; ++n; }
    return n == 0 ? -100.0f : (float) toLufs (sum / n);
}

float shortTermLufsMedian (const AudioBuffer<float>& b, double sr, float gate)
{
    const auto blocks = kBlocks (b, sr);
    std::vector<float> st;
    for (size_t i = 29; i < blocks.size(); ++i)
    {
        double s = 0; for (size_t k = i - 29; k <= i; ++k) s += blocks[k];
        const float l = (float) toLufs (s / 30.0);
        if (l > gate) st.push_back (l);
    }
    if (st.empty()) return -100.0f;
    std::sort (st.begin(), st.end());
    return st[st.size() / 2];
}

float truePeakDb (const AudioBuffer<float>& b, double)
{
    const int nCh = jmin (2, b.getNumChannels());
    dsp::Oversampling<float> os ((size_t) nCh, 2, dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, false);
    const int blk = 1024;
    os.initProcessing ((size_t) blk);
    AudioBuffer<float> tmp (nCh, blk);
    float pk = 0.0f;
    for (int s = 0; s < b.getNumSamples(); s += blk)
    {
        const int n = jmin (blk, b.getNumSamples() - s);
        tmp.clear();
        for (int c = 0; c < nCh; ++c) tmp.copyFrom (c, 0, b, c, s, n);
        dsp::AudioBlock<float> block (tmp.getArrayOfWritePointers(), (size_t) nCh, (size_t) n);
        auto up = os.processSamplesUp (block);
        for (size_t c = 0; c < up.getNumChannels(); ++c)
            for (size_t i = 0; i < up.getNumSamples(); ++i) pk = jmax (pk, std::abs (up.getSample ((int) c, (int) i)));
    }
    return vx::gainToDb (pk);
}

//==============================================================================
// Compare + recorder: one observer per chain
namespace
{
class Hook : public FxChain::Observer, public Compare
{
public:
    explicit Hook (FxChain& c) : chain (c), dry (2, 16384), kd (48000.0), kw (48000.0) {}
    void setBypassed (bool b) override { bypass = b; }
    bool isBypassed() const override { return bypass.load(); }
    float matchGainDb() const override { return gainDb.load(); }

    void chainInput (AudioBuffer<float>& io, int n) override
    {
        if (auto* r = rec.load()) r->push (io, n);
        if (n > dry.getNumSamples()) { haveDry = false; return; }
        for (int c = 0; c < 2; ++c) dry.copyFrom (c, 0, io, c, 0, n);
        haveDry = true;
        dryMs = blockMs (kd, io, n);
    }
    void chainOutput (AudioBuffer<float>& io, int n) override
    {
        const double wetMs = blockMs (kw, io, n);
        // follow both loudnesses while someone is talking (dry above about -50 LUFS)
        if (toLufs (dryMs) > -50.0)
        {
            const double a = std::exp (-(double) n / (3.0 * chain.getSampleRate()));
            avgDry = avgDry * a + dryMs * (1.0 - a);
            avgWet = avgWet * a + wetMs * (1.0 - a);
            if (avgDry > 1.0e-12) gainDb.store ((float) jlimit (-24.0, 24.0, 10.0 * std::log10 (jmax (1.0e-15, avgWet) / avgDry)));
        }
        const float target = bypass.load() ? 1.0f : 0.0f;
        if (! haveDry || (fade == 0.0f && target == 0.0f)) return;
        const float step = 1.0f / (float) jmax (1.0, 0.03 * chain.getSampleRate());
        const float g = vx::dbToGain (gainDb.load());
        for (int i = 0; i < n; ++i)
        {
            fade = target > fade ? jmin (target, fade + step) : jmax (target, fade - step);
            for (int c = 0; c < 2; ++c)
                io.setSample (c, i, io.getSample (c, i) * (1.0f - fade) + dry.getSample (c, i) * g * fade);
        }
    }
    std::atomic<Recorder*> rec { nullptr };

private:
    double blockMs (KWeight& k, const AudioBuffer<float>& b, int n)
    {
        double s = 0.0;
        for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) { const float y = k.run (c, b.getSample (c, i)); s += (double) y * y; }
        return s / jmax (1, n);
    }
    FxChain& chain;
    AudioBuffer<float> dry;
    bool haveDry = false;
    KWeight kd, kw;
    double dryMs = 0.0, avgDry = 0.0, avgWet = 0.0;
    std::atomic<float> gainDb { 0.0f };
    std::atomic<bool> bypass { false };
    float fade = 0.0f;
};

Hook& hookFor (FxChain& c)
{
    static std::map<FxChain*, std::unique_ptr<Hook>> hooks;
    auto& h = hooks[&c];
    if (h == nullptr)
    {
        h = std::make_unique<Hook> (c);
        c.observer = h.get();
    }
    return *h;
}
}

Compare& compareFor (FxChain& c) { return hookFor (c); }

void Recorder::start (FxChain& c, double sr, double seconds)
{
    stop();
    sampleRate = sr;
    target = (int) (sr * seconds);
    buf.setSize (2, target + 1, false, true, false);
    buf.clear();
    written = 0;
    chain = &c;
    hookFor (c).rec = this;
}

void Recorder::stop()
{
    if (chain != nullptr) hookFor (*chain).rec = nullptr;
    chain = nullptr;
}

void Recorder::push (const AudioBuffer<float>& b, int n)
{
    const int w = written.load();
    const int k = jmin (n, target - w);
    if (k <= 0) return;
    for (int c = 0; c < 2; ++c) buf.copyFrom (c, w, b, jmin (c, b.getNumChannels() - 1), 0, k);
    float p = 0.0f;
    for (int i = 0; i < k; ++i) p = jmax (p, std::abs (b.getSample (0, i)));
    if (p > peak.load()) peak.store (p);
    written.store (w + k);
}

AudioBuffer<float> Recorder::take (int from, int num) const
{
    from = jlimit (0, jmax (0, written.load()), from);
    num = jlimit (0, written.load() - from, num);
    AudioBuffer<float> out (2, jmax (1, num));
    out.clear();
    for (int c = 0; c < 2; ++c) if (num > 0) out.copyFrom (c, 0, buf, c, from, num);
    return out;
}

//==============================================================================
// Calibration
namespace
{
struct Roles { int trim = -1, denoise = -1, gate = -1, cleanup = -1, comp = -1, deess = -1, presence = -1, limit = -1; };

Roles findRoles (FxChain& ch)
{
    Roles r;
    std::vector<int> eqs;
    for (int i = 0; i < ch.size(); ++i)
    {
        auto s = ch.get (i);
        if (s == nullptr || s->proc == nullptr) continue;
        const auto k = s->kind;
        if (k == "vx.eq") eqs.push_back (i);
        else if (k == "vx.denoise" && r.denoise < 0) r.denoise = i;
        else if (k == "vx.gate" && r.gate < 0) r.gate = i;
        else if (k == "vx.comp" && r.comp < 0 && ! s->name.containsIgnoreCase ("Leveler")) r.comp = i;
        else if (k == "vx.deess" && r.deess < 0) r.deess = i;
        else if (k == "vx.limit") r.limit = i;
    }
    for (int i : eqs)
    {
        const auto n = ch.get (i)->name;
        if (n.containsIgnoreCase ("Trim")) r.trim = i;
        else if (n.containsIgnoreCase ("Clean")) r.cleanup = i;
        else if (n.containsIgnoreCase ("Presence")) r.presence = i;
    }
    if (r.trim < 0 && ! eqs.empty()) r.trim = eqs.front();
    if (r.presence < 0 && eqs.size() > 1) r.presence = eqs.back();
    return r;
}

vx::Processor* at (FxChain& ch, int i) { return i >= 0 ? vxOf (ch.get (i)) : nullptr; }

AudioBuffer<float> stereo (const AudioBuffer<float>& b)
{
    AudioBuffer<float> o (2, b.getNumSamples());
    for (int c = 0; c < 2; ++c) o.copyFrom (c, 0, b, jmin (c, b.getNumChannels() - 1), 0, b.getNumSamples());
    return o;
}

// Runs slots [from, to) of the chain over `b` in place (fresh state), collecting a processor's history points.
void render (FxChain& ch, int from, int to, AudioBuffer<float>& b, double sr, vx::Processor* watch = nullptr, std::vector<vx::HistoryPoint>* points = nullptr)
{
    const int bs = 512;
    std::vector<AudioProcessor*> procs;
    for (int i = jmax (0, from); i < jmin (to, ch.size()); ++i)
    {
        auto s = ch.get (i);
        if (s == nullptr || s->proc == nullptr || ! s->enabled.load()) continue;
        s->proc->prepareToPlay (sr, bs);
        procs.push_back (s->proc.get());
    }
    if (watch != nullptr && watch->historyFifo() != nullptr) { vx::HistoryPoint tmp[256]; while (watch->historyFifo()->pull (tmp, 256) > 0) {} }
    MidiBuffer m;
    AudioBuffer<float> blk (2, bs);
    for (int s = 0; s < b.getNumSamples(); s += bs)
    {
        const int n = jmin (bs, b.getNumSamples() - s);
        AudioBuffer<float> v (blk.getArrayOfWritePointers(), 2, n);
        for (int c = 0; c < 2; ++c) v.copyFrom (c, 0, b, c, s, n);
        for (auto* p : procs) p->processBlock (v, m);
        for (int c = 0; c < 2; ++c) b.copyFrom (c, s, v, c, 0, n);
        if (watch != nullptr && points != nullptr && watch->historyFifo() != nullptr)
        {
            vx::HistoryPoint tmp[256]; int k;
            while ((k = watch->historyFifo()->pull (tmp, 256)) > 0) points->insert (points->end(), tmp, tmp + k);
        }
    }
}

float percentile (std::vector<float> v, float p)
{
    if (v.empty()) return 0.0f;
    std::sort (v.begin(), v.end());
    return v[(size_t) jlimit (0, (int) v.size() - 1, (int) std::round (p * (float) (v.size() - 1)))];
}

// RMS of 50 ms windows (dBFS), for the noise floor
std::vector<float> windowRms (const AudioBuffer<float>& b, double sr)
{
    std::vector<float> out;
    const int w = (int) (0.05 * sr);
    for (int s = 0; s + w <= b.getNumSamples(); s += w)
    {
        double e = 0; for (int i = s; i < s + w; ++i) e += (double) b.getSample (0, i) * b.getSample (0, i);
        out.push_back (vx::gainToDb ((float) std::sqrt (e / w)));
    }
    return out;
}

// average spectrum band energies while talking: 100-250 / 250-2k / 2.5-5k (dB, relative)
void bandBalance (const AudioBuffer<float>& b, double sr, float floorDb, float& lowMid, float& harsh)
{
    dsp::FFT fft (11);
    const int N = 2048;
    std::vector<float> w ((size_t) N * 2);
    double e1 = 0, e2 = 0, e3 = 0;
    for (int s = 0; s + N <= b.getNumSamples(); s += N / 2)
    {
        double e = 0; for (int i = 0; i < N; ++i) e += (double) b.getSample (0, s + i) * b.getSample (0, s + i);
        if (vx::gainToDb ((float) std::sqrt (e / N)) < floorDb + 15.0f) continue;   // only frames with speech
        std::fill (w.begin(), w.end(), 0.0f);
        for (int i = 0; i < N; ++i) w[(size_t) i] = b.getSample (0, s + i) * (0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * i / (N - 1)));
        fft.performFrequencyOnlyForwardTransform (w.data());
        for (int k = 1; k < N / 2; ++k)
        {
            const double f = k * sr / N, p = (double) w[(size_t) k] * w[(size_t) k];
            if (f >= 100 && f < 250) e1 += p; else if (f >= 250 && f < 2000) e2 += p; else if (f >= 2500 && f < 5000) e3 += p;
        }
    }
    lowMid = (float) (10.0 * std::log10 ((e1 + 1e-12) / (e2 + 1e-12)));
    harsh = (float) (10.0 * std::log10 ((e3 + 1e-12) / (e2 + 1e-12)));
}

float familyHarshNorm (Family f) { return f == Family::Headset ? -6.0f : -13.0f; }

Variant guessVariant (FxChain& ch, const Roles& r)
{
    if (r.denoise >= 0) return Variant::NoisyRoom;
    for (int i = 0; i < ch.size(); ++i) if (auto s = ch.get (i)) if (s->name.containsIgnoreCase ("Leveler")) return Variant::Broadcast;
    return Variant::Natural;
}
}

Calibration calibrate (FxChain& live, const AudioBuffer<float>& silenceIn, const AudioBuffer<float>& speechIn, double sr, Variant variant)
{
    Calibration cal;
    auto silence = stereo (silenceIn), speech = stereo (speechIn);
    if (silence.getNumSamples() < (int) (0.5 * sr) || speech.getNumSamples() < (int) (1.0 * sr)) { cal.report.add ("Recording too short."); return cal; }

    // ---- what came in
    auto win = windowRms (silence, sr);
    cal.noiseFloorDb = percentile (win, 0.3f);
    cal.speechPeakDb = vx::gainToDb (jmax (speech.getMagnitude (0, 0, speech.getNumSamples()), speech.getMagnitude (1, 0, speech.getNumSamples())));
    cal.suggestNoisyRoom = cal.noiseFloorDb > -50.0f;
    if (cal.speechPeakDb < -24.0f)
    {
        cal.gainAdvice = "Your voice peaks at " + String (cal.speechPeakDb, 1) + " dBFS: turn the mic / interface gain up until the loudest words reach about -12 dBFS.";
        cal.trimDb = jmin (12.0f, -18.0f - cal.speechPeakDb);
    }
    else if (cal.speechPeakDb >= -1.0f)
        cal.gainAdvice = "Your voice reaches " + String (cal.speechPeakDb, 1) + " dBFS (clipping): turn the mic / interface gain down until the loudest words sit around -12 dBFS.";

    // which mic is this? (the starter names its first slot "VX EQ - Trim + HPF (Brand Model)"), for the boom / harshness norms
    float lowMidNorm = -5.0f; Family fam = Family::Condenser;
    if (live.size() > 0 && live.get (0) != nullptr)
        for (auto& m : mics())
            if (live.get (0)->name.contains ("(" + m.brand + " " + m.model + ")")) { lowMidNorm = m.lowMidNorm; fam = m.family; }
    bandBalance (speech, sr, cal.noiseFloorDb, cal.lowMidExcessDb, cal.harshExcessDb);
    cal.lowMidExcessDb -= lowMidNorm;
    cal.harshExcessDb -= familyHarshNorm (fam);
    if (cal.lowMidExcessDb > 3.0f) cal.extraLowMidCutDb = jlimit (0.0f, 2.0f, 0.5f + (cal.lowMidExcessDb - 3.0f) * 0.5f);
    cal.harshCut = cal.harshExcessDb > 4.0f;

    // ---- an offline copy of the chain to try settings on
    FxChain ch;
    ch.prepare (sr, 512);
    if (auto x = live.toXml ("MicChain")) ch.fromXml (*x);
    const auto r = findRoles (ch);
    if (variant == Variant::Natural) variant = guessVariant (ch, r);
    const float grTarget = variant == Variant::Broadcast ? 6.0f : 4.5f;   // spec: ~4 / ~6 dB (4.5 keeps unseen speech inside 3-7)

    if (auto* t = at (ch, r.trim)) t->setValue ("output", cal.trimDb);
    if (auto* c = at (ch, r.cleanup))
    {
        c->setValue ("b" + String (boomBand + 1) + "gain", -cal.extraLowMidCutDb);
        c->setValue ("b" + String (boomBand + 1) + "on", cal.extraLowMidCutDb > 0.05f ? 1.0f : 0.0f);
        if (cal.harshCut && c->value ("b" + String (condSubBand + 1) + "gain") < 0.0f) c->setValue ("b" + String (condSubBand + 1) + "on", 1.0f);
    }
    if (auto* p = at (ch, r.presence))
        if (cal.lowMidExcessDb < -4.0f && p->value ("b" + String (condAddBand + 1) + "gain") > 0.0f) p->setValue ("b" + String (condAddBand + 1) + "on", 1.0f);   // thin voice: add body

    // the clip: silence, then speech
    AudioBuffer<float> clip (2, silence.getNumSamples() + speech.getNumSamples());
    for (int c = 0; c < 2; ++c) { clip.copyFrom (c, 0, silence, c, 0, silence.getNumSamples()); clip.copyFrom (c, silence.getNumSamples(), speech, c, 0, speech.getNumSamples()); }
    const int speechStart = silence.getNumSamples();

    // ---- expander: threshold 7 dB over the floor the expander actually sees (after trim / HPF / denoise)
    const int gateIdx = r.gate >= 0 ? r.gate : 0;
    AudioBuffer<float> pre (clip);
    render (ch, 0, gateIdx, pre, sr);
    {
        AudioBuffer<float> quiet (2, speechStart);
        for (int c = 0; c < 2; ++c) quiet.copyFrom (c, 0, pre, c, 0, speechStart);
        const float postFloor = percentile (windowRms (quiet, sr), 0.3f);
        AudioBuffer<float> talk (2, clip.getNumSamples() - speechStart);
        for (int c = 0; c < 2; ++c) talk.copyFrom (c, 0, pre, c, speechStart, talk.getNumSamples());
        const float speechLevel = percentile (windowRms (talk, sr), 0.6f);
        cal.expanderThreshold = jlimit (-80.0f, -25.0f, jmin (postFloor + 7.0f, speechLevel - 15.0f));
        if (auto* g = at (ch, r.gate)) g->setValue ("threshold", cal.expanderThreshold);
    }

    // ---- compressor: median gain reduction while talking = target
    const int compIdx = r.comp >= 0 ? r.comp : ch.size();
    AudioBuffer<float> toComp (clip);
    render (ch, 0, compIdx, toComp, sr);
    auto speechPoints = [&] (const std::vector<vx::HistoryPoint>& pts, float minIn)
    {
        std::vector<float> gr;
        const size_t first = (size_t) (speechStart / (sr * 0.005));
        for (size_t i = first; i < pts.size(); ++i) if (pts[i].in > minIn) gr.push_back (pts[i].gr);
        return gr;
    };
    float speechLvl = -30.0f;
    {
        AudioBuffer<float> talk (2, toComp.getNumSamples() - speechStart);
        for (int c = 0; c < 2; ++c) talk.copyFrom (c, 0, toComp, c, speechStart, talk.getNumSamples());
        speechLvl = percentile (windowRms (talk, sr), 0.5f);
    }
    if (auto* c = at (ch, r.comp))
    {
        float lo = -60.0f, hi = 0.0f;
        for (int it = 0; it < 14; ++it)
        {
            const float mid = 0.5f * (lo + hi);
            c->setValue ("threshold", mid);
            AudioBuffer<float> t (toComp);
            std::vector<vx::HistoryPoint> pts;
            render (ch, compIdx, compIdx + 1, t, sr, c, &pts);
            const float med = percentile (speechPoints (pts, speechLvl - 12.0f), 0.5f);
            if (med > grTarget) lo = mid; else hi = mid;   // too much reduction -> raise the threshold
        }
        cal.compThreshold = 0.5f * (lo + hi);
        c->setValue ("threshold", cal.compThreshold);
    }

    // ---- de-esser: about 3-6 dB on the "s" sounds (90th percentile of its reduction while talking)
    const int deIdx = r.deess >= 0 ? r.deess : compIdx + 1;
    AudioBuffer<float> toDe (toComp);
    render (ch, compIdx, deIdx, toDe, sr);
    if (auto* d = at (ch, r.deess))
    {
        const float range = d->value ("range");
        const float target = jmin (range - 0.5f, 3.0f + 0.75f * jmax (1.0f, (range - 2.5f) / 1.4f));
        float lo = -60.0f, hi = 0.0f;
        for (int it = 0; it < 14; ++it)
        {
            const float mid = 0.5f * (lo + hi);
            d->setValue ("threshold", mid);
            AudioBuffer<float> t (toDe);
            std::vector<vx::HistoryPoint> pts;
            render (ch, deIdx, deIdx + 1, t, sr, d, &pts);
            std::vector<float> gr;
            for (size_t i = (size_t) (speechStart / (sr * 0.005)); i < pts.size(); ++i) gr.push_back (pts[i].gr);
            const float p90 = percentile (gr, 0.95f);
            if (p90 > target) lo = mid; else hi = mid;
        }
        cal.deEssThreshold = 0.5f * (lo + hi);
        d->setValue ("threshold", cal.deEssThreshold);
    }

    // ---- loudness: makeup on the presence EQ so B1 sits at about -17 LUFS (short-term, while talking)
    const int tailFrom = deIdx + (r.deess >= 0 ? 1 : 0);
    AudioBuffer<float> toTail (toDe);
    render (ch, deIdx, tailFrom, toTail, sr);
    auto* mk = at (ch, r.presence);
    auto* compP = at (ch, r.comp);
    float makeup = mk != nullptr ? mk->value ("output") : compP != nullptr ? compP->value ("makeup") : 0.0f;
    AudioBuffer<float> outBuf;
    for (int it = 0; it < 4; ++it)
    {
        if (mk != nullptr) mk->setValue ("output", makeup); else if (compP != nullptr) compP->setValue ("makeup", makeup);
        outBuf = toTail;
        render (ch, mk != nullptr ? tailFrom : compIdx, ch.size(), outBuf, sr);
        if (mk == nullptr && compP != nullptr) { outBuf = toComp; render (ch, compIdx, ch.size(), outBuf, sr); }
        AudioBuffer<float> talk (2, outBuf.getNumSamples() - speechStart);
        for (int c = 0; c < 2; ++c) talk.copyFrom (c, 0, outBuf, c, speechStart, talk.getNumSamples());
        const float l = shortTermLufsMedian (talk, sr, -45.0f);
        if (l < -90.0f) break;
        makeup = jlimit (-12.0f, 24.0f, makeup + (-17.0f - l));
    }
    if (mk != nullptr) mk->setValue ("output", makeup); else if (compP != nullptr) compP->setValue ("makeup", makeup);
    cal.makeupDb = makeup;

    // ---- the result on their clip
    AudioBuffer<float> after (clip);
    std::vector<vx::HistoryPoint> compPts, dePts;
    render (ch, 0, ch.size(), after, sr);
    {
        AudioBuffer<float> t (toComp);
        if (auto* c = at (ch, r.comp)) { render (ch, compIdx, compIdx + 1, t, sr, c, &compPts); cal.compGrMedianDb = percentile (speechPoints (compPts, speechLvl - 12.0f), 0.5f); }
        AudioBuffer<float> t2 (toDe);
        if (auto* d = at (ch, r.deess))
        {
            render (ch, deIdx, deIdx + 1, t2, sr, d, &dePts);
            std::vector<float> gr; for (size_t i = (size_t) (speechStart / (sr * 0.005)); i < dePts.size(); ++i) gr.push_back (dePts[i].gr);
            cal.deEssGrDb = percentile (gr, 0.95f);
        }
    }
    const int lat = [&] { int l = 0; for (int i = 0; i < ch.size(); ++i) if (auto s = ch.get (i)) if (s->proc && s->enabled.load()) l += s->proc->getLatencySamples(); return l; }();
    cal.after.setSize (2, speech.getNumSamples());
    cal.after.clear();
    for (int c = 0; c < 2; ++c) cal.after.copyFrom (c, 0, after, c, jmin (after.getNumSamples() - 1, speechStart + lat), jmin (speech.getNumSamples(), after.getNumSamples() - speechStart - lat));
    cal.outLufs = shortTermLufsMedian (cal.after, sr, -45.0f);
    cal.outTruePeakDb = truePeakDb (cal.after, sr);
    // before: their raw clip, level-matched to the processed one (so the comparison is about tone)
    cal.before = speech;
    const float lb = integratedLufs (cal.before, sr), la = integratedLufs (cal.after, sr);
    if (lb > -90.0f && la > -90.0f) cal.before.applyGain (vx::dbToGain (jlimit (-30.0f, 30.0f, la - lb)));
    if (cal.before.getMagnitude (0, 0, cal.before.getNumSamples()) > 0.89f) cal.before.applyGain (0.89f / cal.before.getMagnitude (0, 0, cal.before.getNumSamples()));
    cal.ok = true;

    auto& R = cal.report;
    R.add ("Noise floor: " + String (cal.noiseFloorDb, 1) + " dBFS" + (cal.suggestNoisyRoom ? "  - noisy: the Noisy room variant will help" : ""));
    R.add (cal.gainAdvice.isNotEmpty() ? cal.gainAdvice : "Your loudest words: " + String (cal.speechPeakDb, 1) + " dBFS (good)");
    if (cal.trimDb > 0.0f) R.add ("Input trim +" + String (cal.trimDb, 1) + " dB until the gain is fixed");
    R.add ("Expander threshold " + String (cal.expanderThreshold, 1) + " dB");
    R.add ("Compressor threshold " + String (cal.compThreshold, 1) + " dB  (about " + String (cal.compGrMedianDb, 1) + " dB of smoothing while you talk)");
    if (r.deess >= 0) R.add ("De-esser threshold " + String (cal.deEssThreshold, 1) + " dB  (about " + String (cal.deEssGrDb, 1) + " dB off the S sounds)");
    if (cal.extraLowMidCutDb > 0.0f) R.add ("Proximity boom: extra -" + String (cal.extraLowMidCutDb, 1) + " dB at 180 Hz");
    if (cal.harshCut) R.add ("A little harsh at 2.5-5 kHz: gentle cut switched on");
    R.add ("Level to Discord: " + String (cal.outLufs, 1) + " LUFS (target -17), peaks " + String (cal.outTruePeakDb, 1) + " dBTP");
    return cal;
}

void applyCalibration (FxChain& chain, const Calibration& cal)
{
    if (! cal.ok) return;
    const auto r = findRoles (chain);
    if (auto* t = at (chain, r.trim)) t->setValue ("output", cal.trimDb);
    if (auto* g = at (chain, r.gate)) g->setValue ("threshold", cal.expanderThreshold);
    if (auto* c = at (chain, r.cleanup))
    {
        c->setValue ("b" + String (boomBand + 1) + "gain", -cal.extraLowMidCutDb);
        c->setValue ("b" + String (boomBand + 1) + "on", cal.extraLowMidCutDb > 0.05f ? 1.0f : 0.0f);
        if (cal.harshCut && c->value ("b" + String (condSubBand + 1) + "gain") < 0.0f) c->setValue ("b" + String (condSubBand + 1) + "on", 1.0f);
    }
    if (auto* p = at (chain, r.presence))
    {
        if (cal.lowMidExcessDb < -4.0f && p->value ("b" + String (condAddBand + 1) + "gain") > 0.0f) p->setValue ("b" + String (condAddBand + 1) + "on", 1.0f);
        p->setValue ("output", cal.makeupDb);
    }
    else if (auto* c = at (chain, r.comp)) c->setValue ("makeup", cal.makeupDb);
    if (auto* c = at (chain, r.comp)) c->setValue ("threshold", cal.compThreshold);
    if (auto* d = at (chain, r.deess)) d->setValue ("threshold", cal.deEssThreshold);
    for (int i = 0; i < chain.size(); ++i) if (auto s = chain.get (i)) { s->stateDirty = true; }
    FxSlot::anyStateChanged = true;
}
}
