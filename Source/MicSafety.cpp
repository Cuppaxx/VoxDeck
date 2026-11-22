#include "MicSafety.h"

bool MutedTalkDetector::process (float peak, int n, double sr, bool muted)
{
    const double ms = 1000.0 * n / juce::jmax (8000.0, sr);
    cool = juce::jmax (0.0, cool - ms);
    if (! muted) { accum = gap = 0.0; activeLeft = juce::jmax (0.0, activeLeft - ms); return false; }
    const bool loud = peak > juce::Decibels::decibelsToGain (thresholdDb);
    if (loud) { accum += ms; gap = 0.0; }
    else { gap += ms; if (gap > gapMs) accum = 0.0; }
    bool fire = false;
    if (accum >= sustainMs)
    {
        activeLeft = holdMs;
        if (cool <= 0.0) { fire = true; cool = cooldownSec * 1000.0; }
    }
    else activeLeft = juce::jmax (0.0, activeLeft - ms);
    return fire;
}

//==============================================================================
void AutoLeveler::prepare (double sampleRate)
{
    sr = sampleRate;
    for (auto& k : kw) k.prepare (sr);
    blockLen = juce::jmax (64, (int) (sr * 0.1));
    reset();
}

void AutoLeveler::reset()
{
    for (auto& k : kw) k.reset();
    fill = 0; sum = 0.0; blockPeak = 0.0f; floorDb = -70.0; peakHoldDb = -100.0f;
    ringCount = ringPos = 0;
    dbNow = 0.0; gainDbNow = 0.0f; voicedLufs = -70.0f;
}

float AutoLeveler::process (const float* l, const float* r, int n)
{
    const bool enabled = on.load();
    for (int i = 0; i < n; ++i)
    {
        const float a = kw[0].process (l[i]), b = kw[1].process (r[i]);
        sum += (double) a * a + (double) b * b;
        blockPeak = juce::jmax (blockPeak, std::abs (l[i]), std::abs (r[i]));
        if (++fill < blockLen) continue;

        // one 100 ms block
        const double ms = sum / blockLen;
        const double lufs = ms > 1.0e-10 ? -0.691 + 10.0 * std::log10 (ms) : -100.0;
        const float pkDb = juce::Decibels::gainToDecibels (blockPeak, -100.0f);
        fill = 0; sum = 0.0; blockPeak = 0.0f;
        peakHoldDb = juce::jmax (pkDb, peakHoldDb - 0.5f);   // ~5 dB/s fall
        if (lufs < floorDb) floorDb = lufs; else floorDb = juce::jmin (-45.0, floorDb + 0.05);   // noise floor: drops fast, rises slowly
        const bool voiced = lufs > juce::jmax (-50.0, floorDb + 12.0);
        if (voiced)
        {
            voicedRing[ringPos] = ms;
            ringPos = (ringPos + 1) % 30;
            ringCount = juce::jmin (30, ringCount + 1);   // ~3 s of voiced material
        }
        if (ringCount >= 5)
        {
            double m = 0.0;
            for (int k = 0; k < ringCount; ++k) m += voicedRing[k];
            m /= ringCount;
            voicedLufs = (float) (-0.691 + 10.0 * std::log10 (juce::jmax (1.0e-12, m)));
        }
        const double maxG = juce::jmax (0.0f, maxGainDb.load());
        double desired = 0.0;
        bool move = false;
        if (enabled && voiced && ringCount >= 5)   // only while you speak: silence and noise never pull the gain up
        {
            desired = juce::jlimit (-maxG, maxG, (double) targetLufs.load() - (double) voicedLufs.load());
            desired = juce::jmin (desired, juce::jmax (-maxG, -1.5 - (double) peakHoldDb));   // never push your peaks over -1.5 dBFS
            move = true;
        }
        else if (! enabled) { desired = 0.0; move = true; }   // switched off: glide back to unity
        if (move)
        {
            if (desired > dbNow) dbNow += juce::jmin (0.15, desired - dbNow);        // up: 1.5 dB/s
            else                 dbNow -= juce::jmin (0.40, dbNow - desired);        // down: 4 dB/s
        }
        dbNow = juce::jlimit (-maxG, maxG, dbNow);
        gainDbNow = (float) dbNow;
    }
    return juce::Decibels::decibelsToGain ((float) dbNow);
}

//==============================================================================
void LevelCoach::reset()
{
    lastMs = -1.0; quietAccum = 0.0;
    for (auto& v : lastShown) v = 0.0;
    for (auto& v : shownOnce) v = false;
    seenRaw = seenChain = 0;
}

CoachHint LevelCoach::update (double nowMs, const Inputs& in)
{
    CoachHint h;
    const double dt = lastMs < 0.0 ? 0.0 : juce::jlimit (0.0, 500.0, nowMs - lastMs);
    lastMs = nowMs;
    auto ready = [&] (int kind) { return ! shownOnce[kind] || nowMs - lastShown[kind] >= minRepeatMs; };
    auto emit = [&] (int kind, int fix, const juce::String& text, const juce::String& label)
    {
        h.kind = kind; h.fix = fix; h.text = text; h.fixLabel = label;
        lastShown[kind] = nowMs; shownOnce[kind] = true;
    };
    const bool newRaw = in.clipRawEvents != seenRaw, newChain = in.clipChainEvents != seenChain;
    seenRaw = in.clipRawEvents; seenChain = in.clipChainEvents;

    if (newRaw && ready (CoachHint::ClipInput))
    {
        emit (CoachHint::ClipInput, CoachHint::OpenSoundSettings,
              "Your mic input is clipping (" + juce::String (in.rawPeakDb, 1) + " dBFS). Turn the gain down on your interface or in Windows.", "SOUND SETTINGS");
        return h;
    }
    if (newChain && ready (CoachHint::ClipChain))
    {
        emit (CoachHint::ClipChain, CoachHint::LowerMicFader,
              "Your voice is too hot after the FX chain (" + juce::String (in.chainPeakDb, 1) + " dBFS).", "MIC FADER -3 dB");
        return h;
    }
    // too quiet: talking, but B1 stays under the threshold for a while
    if (in.talking && ! in.micMuted)
    {
        if (in.b1ShortLufs < quietLufs) quietAccum += dt; else quietAccum = 0.0;
    }
    if (quietAccum >= quietNeedMs && ready (CoachHint::TooQuiet))
    {
        quietAccum = 0.0;
        emit (CoachHint::TooQuiet, in.autoLevelOn ? CoachHint::RaiseMicFader : CoachHint::AutoLevelOn,
              "You're quiet on Discord (" + juce::String (juce::roundToInt (in.b1ShortLufs)) + " LUFS, aim for about -18 to -16).",
              in.autoLevelOn ? "MIC FADER +6 dB" : "TURN ON AUTO-LEVEL");
        return h;
    }
    return h;
}

//==============================================================================
void MicSafety::feedMic (float rawPeak, float chainPeak, int n, double sr, bool micClosed)
{
    const double ms = 1000.0 * n / juce::jmax (8000.0, sr);
    muted.thresholdDb = mutedThresholdDb.load();
    muted.cooldownSec = mutedCooldownSec.load();
    if (warnMuted.load())
    {
        if (muted.process (rawPeak, n, sr, micClosed)) ++mutedEvents;
        talkingMuted = muted.active();
    }
    else { muted.reset(); talkingMuted = false; }

    // is anyone talking (regardless of mute)? feeds the "too quiet" hint
    if (rawPeak > juce::Decibels::decibelsToGain (mutedThresholdDb.load())) talkLeft = 600.0;
    else talkLeft = juce::jmax (0.0, talkLeft - ms);
    talking = talkLeft > 0.0;

    // clip events (debounced: one per 300 ms, not one per block)
    clipRawCool = juce::jmax (0.0, clipRawCool - ms);
    clipChainCool = juce::jmax (0.0, clipChainCool - ms);
    const float lim = juce::Decibels::decibelsToGain (-0.3f);
    if (rawPeak >= lim && clipRawCool <= 0.0) { ++clipRawEvents; clipRawCool = 300.0; }
    if (chainPeak >= lim && clipChainCool <= 0.0) { ++clipChainEvents; clipChainCool = 300.0; }
    const float fall = (float) (ms * 0.003);   // ~3 dB/s peak display
    rawPeakDb = juce::jmax (juce::Decibels::gainToDecibels (rawPeak, -100.0f), rawPeakDb.load() - fall);
    chainPeakDb = juce::jmax (juce::Decibels::gainToDecibels (chainPeak, -100.0f), chainPeakDb.load() - fall);
}

std::unique_ptr<juce::XmlElement> MicSafety::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("Safety");
    x->setAttribute ("warnMuted", warnMuted.load());
    x->setAttribute ("coach", coach.load());
    x->setAttribute ("mutedTone", mutedTone.load());
    x->setAttribute ("autoLevel", level.on.load());
    x->setAttribute ("levelTarget", (double) level.targetLufs.load());
    x->setAttribute ("mutedThr", (double) mutedThresholdDb.load());
    return x;
}

void MicSafety::fromXml (const juce::XmlElement* x)
{
    if (x == nullptr) return;
    warnMuted = x->getBoolAttribute ("warnMuted", true);
    coach = x->getBoolAttribute ("coach", true);
    mutedTone = x->getBoolAttribute ("mutedTone", false);
    level.on = x->getBoolAttribute ("autoLevel", false);
    level.targetLufs = (float) juce::jlimit (-30.0, -8.0, x->getDoubleAttribute ("levelTarget", -16.0));
    mutedThresholdDb = (float) juce::jlimit (-70.0, -10.0, x->getDoubleAttribute ("mutedThr", -38.0));
}
