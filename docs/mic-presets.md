# VoxDeck mic starter presets — engineering spec

Goal: friends pick their mic and get a **clear, natural, broadcast-quality voice for Discord** — intelligible, never harsh, never boomy, never "processed-sounding". No smiley-face EQ. Every move below is small, motivated by the specific mic's known behaviour, and finished by a per-user calibration.

## 1. Principles (apply to every preset)
1. **Fix at the source first.** The wizard coaches gain staging before any DSP: speech peaks around **-18 to -10 dBFS** at the interface, no clipping. Digital gain on a too-quiet signal only raises noise.
2. **Subtract before adding.** Clean up mud/boxiness/honk first; add presence/air only if the mic lacks it. Typical boosts ≤ +3 dB, typical cuts -1.5 to -4 dB, wide Qs (0.7–1.5) unless notching a resonance.
3. **Dynamics should be invisible.** Compression for consistency, not loudness: 2.5–4:1, 4–6 dB GR on normal speech, attack 8–20 ms (keep consonants), release 80–150 ms (or program-dependent).
4. **Sibilance is dynamic, not static.** Bright condensers get a de-esser (split-band, 5–9 kHz) instead of a static high cut, so "s" is tamed without dulling the voice.
5. **Room and noise:** expander (1:2–1:3, range -8 to -15 dB) over hard gates — no choppy word endings. Denoise only in "Noisy room" variants or for USB/room mics, at moderate amounts (voice artefacts are worse than a little noise).
6. **Output:** true-peak limiter at **-1.0 dBTP**, transparent (release ~100 ms). Target **-16 to -18 LUFS short-term** while speaking on B1 (Discord). Discord's own Krisp/echo cancel/AGC stay off.
7. **Zero added latency by default** (no lookahead on the A1 monitor path; denoise reports its 10 ms honestly).
8. **Level-matched A/B:** a "Compare" key toggles the chain with loudness-matched bypass so users judge tone, not volume.

### Chain order
`Input trim → HPF → (Denoise, noisy variants) → Expander → Subtractive EQ → Compressor → De-esser → Additive EQ (presence/air) → (Leveler, optional) → Limiter -1 dBTP`

### Variants per mic
- **Natural** — light touch: HPF, gentle EQ, 2.5:1 comp (~3 dB GR), light de-ess.
- **Broadcast** — radio/podcast polish: firmer comp (3.5–4:1, ~6 dB GR), a touch more presence and air, firmer de-ess, optional slow leveler.
- **Noisy room** — Natural + denoise (moderate), stronger expander, HPF raised ~20 Hz, slightly tighter low-mids.

## 2. Calibration (makes presets fit the user, not just the mic)
"Quick calibrate" in the wizard and the MIC preset menu, ~10 s:
1. **3 s silence** → measure noise floor → expander threshold = noise floor + 6–8 dB; if noise floor > -50 dBFS suggest the Noisy-room variant.
2. **7 s reading a sentence** (shown on screen, with sibilants and plosives: "She sells six cheap speakers to Peter's busy podcast studio.") →
   - check input peaks; warn if < -24 dBFS (raise interface gain) or ≥ -1 dBFS (lower it),
   - set compressor threshold so median GR ≈ 4 dB (Natural) / 6 dB (Broadcast),
   - set de-esser threshold from the 5–9 kHz band's energy on sibilants (≈ 3–6 dB reduction on "s"),
   - set makeup so B1 short-term ≈ -17 LUFS,
   - detect strong proximity boom (energy 100–250 Hz well above the mic's norm) → add up to -2 dB extra low-mid cut.
3. Show a before/after with level-matched playback of their own 7 s clip.

## 3. Per-mic starting points
Values are starting points; calibration then adjusts thresholds/makeup. EQ notation: freq / gain / Q.

### Dynamics
| Mic | What it does | HPF | Subtractive | Additive | Dynamics notes |
|---|---|---|---|---|---|
| **Shure SM7B** | Smooth, dark, flat; strong proximity effect; very low output (needs ~60 dB clean gain or an inline booster) | 70 Hz 18 dB/oct | 250 Hz -2 / Q1.0 (close-mic mud) | 4.5 kHz +2.5 / Q0.9; high shelf 10 kHz +2 | Comp 3:1, 12 ms / 120 ms; de-ess light (6.5 kHz, ≤ -4 dB). Wizard: note mic's bass-rolloff/presence switches (presets assume both flat) and gain-booster advice. |
| **Shure SM58 / Beta 58A** | Built-in presence peak ~5 kHz, rolls off above ~10 kHz; boomy up close | 90 Hz 18 dB/oct | 220 Hz -2.5 / Q1.0 | high shelf 11 kHz +2.5 (restore air); no extra presence | Comp 3:1; de-ess light. |
| **Shure MV7 / MV7+ / MV7X** | Broadcast dynamic, already presence-tuned; often used in untreated rooms | 80 Hz | 300 Hz -2 / Q1.0 | 5 kHz +1 / Q1.0; shelf 10 kHz +1.5 | Comp 3:1; Natural adds light denoise for USB use. |
| **Shure SM57** (some use it) | Mid-forward, presence peak, thin highs | 100 Hz | 1 kHz -1.5 / Q1.2 (nasal) | shelf 9 kHz +2.5 | Comp 3:1. |
| **Sennheiser MD 421** | Presence-forward dynamic; has a 5-position bass control | 80 Hz (or mic switch "M") | 250 Hz -2 / Q1.0 | shelf 10 kHz +1.5 | Comp 3:1; de-ess light. |
| **Sennheiser e835 / e845 / e945** | Handheld dynamics, presence lift ~4–6 kHz | 90 Hz | 220 Hz -2 / Q1.0 | shelf 11 kHz +2 | As SM58. |
| **Rode PodMic / Procaster** | Dark broadcast dynamics | 80 Hz | 300 Hz -2 / Q1.0 | 5 kHz +2 / Q0.9; shelf 10 kHz +2.5 | Comp 3:1. |
| **Electro-Voice RE20 / RE320** | Flat, controlled proximity, slightly dark | 70 Hz | 300 Hz -1.5 / Q1.0 | shelf 10 kHz +2 | Comp 3:1. |
| **Generic dynamic** | — | 80 Hz | 250 Hz -2 / Q1.0 | 4.5 kHz +1.5; shelf 10 kHz +2 | Comp 3:1. |

### Condensers (XLR)
| Mic | What it does | HPF | Subtractive | Additive | Dynamics notes |
|---|---|---|---|---|---|
| **Neumann TLM 103** | Very low self-noise, open, clear presence rise above ~5 kHz; hears the room | 75 Hz | 300 Hz -1.5 / Q1.0 (room box); 3.2 kHz -1 / Q2.0 only if calibration finds harshness | none by default (already bright) | Comp 2.5:1 (Natural) / 3.5:1; **de-ess medium** 6–8 kHz; expander for room. |
| **Neumann TLM 102** | Bright, forward presence bump ~6 kHz | 80 Hz | 320 Hz -1.5 / Q1.0 | none | Comp 3:1; de-ess medium-firm 6 kHz. |
| **Neumann TLM 107 / TLM 49 / U 87** | Smoother/warmer top (49), very neutral (107/U 87) | 70 Hz | 300 Hz -1.5 / Q1.0 | 49: shelf 10 kHz +1.5; others none | Comp 3:1; de-ess medium. |
| **Lewitt LCT 440 PURE / LCT 240 PRO** | Clean, fairly bright LDC; hears the room | 80 Hz | 350 Hz -1.5 / Q1.0 | 150 Hz +1 low shelf (body) if voice is thin | Comp 3:1; de-ess medium 7 kHz. |
| **Lewitt LCT 640 TS / LCT 540 S** | Very neutral, detailed | 70 Hz | 300 Hz -1.5 / Q1.0 | none | Comp 2.5–3:1; de-ess light-medium. |
| **Audio-Technica AT2020** | Bright 5–10 kHz lift, a little thin; picks up room | 80 Hz | 3.5 kHz -1.5 / Q1.5 only if harsh | low shelf 150 Hz +1.5 (body) | Comp 3:1; **de-ess firm** 6.5 kHz; expander. |
| **Audio-Technica AT4040 / AT2035** | Smoother than AT2020, still bright-ish | 80 Hz | 300 Hz -1.5 / Q1.0 | none | Comp 3:1; de-ess medium. |
| **Sennheiser MK 4 / MK 8** | Neutral-bright LDC | 80 Hz | 300 Hz -1.5 / Q1.0 | none | Comp 3:1; de-ess medium 7 kHz. |
| **Rode NT1 / NT1-A** | Very quiet, bright top (NT1-A especially) | 80 Hz | 300 Hz -1.5 / Q1.0 | none | Comp 3:1; de-ess medium-firm. |
| **Generic condenser** | — | 80 Hz | 300 Hz -1.5 / Q1.0 | none | Comp 3:1; de-ess medium; expander. |

### USB mics
| Mic | What it does | HPF | Subtractive | Additive | Dynamics notes |
|---|---|---|---|---|---|
| **Blue / Logitech Yeti (cardioid)** | Side-address condenser; boxy/honky mids, hears keyboard and room | 100 Hz | 450 Hz -3 / Q1.2; 1 kHz -1.5 / Q2.0 | 4 kHz +1.5 / Q1.0; shelf 11 kHz +1.5 | Denoise light (medium in Noisy room); expander firm; comp 3:1; de-ess medium. Wizard tip: speak into the **side**, gain ~⅓, cardioid mode. |
| **Yeti X / Yeti Nano** | Similar, a touch tighter | 100 Hz | 400 Hz -2.5 / Q1.2 | 4 kHz +1 ; shelf 11 kHz +1.5 | As Yeti. |
| **HyperX QuadCast / QuadCast S / SoloCast** | Side-address condenser, a little boomy/boxy, sensitive to desk thumps | 90 Hz | 280 Hz -2.5 / Q1.0 | 5 kHz +1.5 / Q1.0; shelf 10 kHz +1 | Denoise light; expander; comp 3:1; de-ess medium. Tip: use the shock mount, cardioid. |
| **Audio-Technica AT2020USB+ / AT2020USB-X** | As AT2020 | 80 Hz | 3.5 kHz -1.5 / Q1.5 if harsh | low shelf 150 Hz +1.5 | Comp 3:1; de-ess firm. |
| **Rode NT-USB / NT-USB+ / PodMic USB** | NT-USB bright condenser; PodMic USB dark dynamic | 80 Hz | NT-USB: 320 Hz -1.5; PodMic USB: 300 Hz -2 | PodMic USB: 5 kHz +2, shelf 10 kHz +2 | As family. |
| **Sennheiser Profile USB** | Clean USB condenser, slightly bright | 90 Hz | 350 Hz -1.5 / Q1.0 | none | Comp 3:1; de-ess medium. |
| **Elgato Wave:3 / Wave:1** | Condenser, mid-forward | 90 Hz | 500 Hz -2 / Q1.2 | shelf 10 kHz +1.5 | Comp 3:1; de-ess medium. |
| **Shure MV7 (USB)** | see Dynamics | | | | |
| **Generic USB condenser** | — | 100 Hz | 400 Hz -2.5 / Q1.2 | shelf 10 kHz +1.5 | Denoise light; expander; comp 3:1; de-ess medium. |
| **Gaming headset / earbuds mic** | Narrow-band, thin, nasal, often noisy | 120 Hz | 2.5 kHz -2 / Q1.5 (nasal) | low shelf 200 Hz +2 (body) | Denoise medium; expander firm; comp 3.5:1; limiter. Honest note: helps a lot but won't sound like a studio mic. |

## 4. Quality gate (must pass before shipping a preset)
- Selftest renders: pink noise and a sine sweep through each preset → frequency-response plot stored in `docs/mic-presets/` and checked: no boost > +3.5 dB anywhere, no response change > 6 dB between 300 Hz and 6 kHz, no resonant peaks.
- A speech-like test signal (and, where available, a royalty-free/CC0 spoken-word clip vendored for tests) → output LUFS within -18 … -15, true peak ≤ -1.0 dBTP, GR median 3–7 dB, no clipping, no denormals.
- Gate/expander doesn't chop: a decaying test tone shows no hard on/off steps.
- Every preset has a one-line description and its variants; presets ship as `.voxpreset` files in the library under "Starter: <Brand> <Model>".
- Final human ear check: the user (and the friend with the TLM) A/B on their own voices with level-matched Compare; tweak and freeze.

## 5. Implementation notes and corrections (branch claude/fx-suite-807199)

Where the shipped presets differ from the text above, and why. Code: `Source/MicStarters.*`, the gate: `--selftest micpresets "<folder>"` (results and plots in `docs/mic-presets/`).

**Corrections**
- **Denoise latency is 30 ms, not 10 ms.** RNNoise 0.2 applies its gains one frame late (look-ahead), on top of the 10 ms framing, so a frame comes back after two frames plus buffering (1440 samples at 48 kHz, measured and reported). The A1 monitor tap sits before the first slot with latency, so you never hear yourself late; Discord gets the 30 ms. That's why denoise stays limited to Noisy room and the USB / room-mic rows.
- **Limiter: 1.5 ms lookahead + 4x true-peak detection, sample ceiling -1.3 dBFS.** With zero lookahead, instant gain changes made inter-sample overs of up to +3 dBTP on the test voice. Lookahead (B1 only, since the A1 monitor taps before it) plus a 4x windowed-sinc peak detector (8 samples) plus a 0.3 dB margin give a measured <= -1.0 dBTP on every preset. Principle 7 ("zero added latency") still holds for what you hear; Discord gets +1.7 ms.
- **An inaudible 18 kHz high cut (12 dB/oct) in Trim + HPF.** Nothing in a voice above 18 kHz matters for Discord (its voice codec drops it anyway), and removing near-Nyquist energy is what lets the limiter hold the true peak instead of guessing.
- **Low-mid (proximity) norms are per family, from the long-term average speech spectrum**: 100-250 Hz sits about 5-6 dB under 250 Hz-2 kHz far-field, and close-mic proximity effect raises it. Norms: close dynamics -3 dB, RE20/RE320 (Variable-D, little proximity effect) -4, large condensers at 15-20 cm -5, AT2020 family (thin) -6, USB -4, headsets -10. Calibration adds the extra cut when the voice is more than 3 dB over the norm.
- **HyperX QuadCast / QuadCast S / SoloCast** take sound from the front (logo side). The tip says so, and adds "not the top": the top is the tap-to-mute pad, which people talk into by mistake.
- **Shure MV7**: the extra tip is to switch off Auto Level and the built-in EQ / limiter in the MOTIV app (over USB), otherwise two compressors fight. **Rode PodMic USB**: switch off the APHEX processing in RODE Central / UNIFY for the same reason. **RE20 / RE320**: bass roll-off off, flat (vocal) curve, not the kick-drum curve.

**How the variant rules are applied** (the table gives one ratio per mic)
- Compressor: Natural = table - 0.5 (never under 2.5:1), Broadcast = table + 0.5 (at most 4:1), Noisy room = Natural. Attack table +3 ms (Natural) / -2 ms (Broadcast), release +20 / -20 ms. RMS detection, 6 dB knee, sidechain HPF 100 Hz.
- Calibration's GR target: 4.5 dB (Natural, Noisy room) and 6 dB (Broadcast). With exactly 4 dB, a heavily denoised headset landed at 2.8 dB on unseen speech (outside the 3-7 dB gate); 4.5 is still "about 4" and inaudible.
- De-esser strength (light 1 ... firm 4): range = 2.5 + 1.4 x strength dB (light about 4 dB, medium 5.3, firm 8). Natural = table - 0.5 step, Broadcast = +1 step. Calibration aims the 95th percentile of its reduction at 3 + 0.75 x strength dB.
- Expander: 1:2 (Natural, Broadcast), 1:2.5 (Noisy room), +0.5 for the "expander firm" rows. Range 10 dB / 14 dB, +3 for firm (at most 15). Hysteresis 3 dB, hold 60 ms, release 220 ms, sidechain HPF 120 Hz. Threshold = 7 dB over the floor the expander actually sees (after denoise), and at least 15 dB under the speech level.
- Denoise: light = 45 %, medium = 70 %, Noisy room raises it one step (strong = 85 %). Breaths kept at 40 %.
- Broadcast "optional slow leveler": a VX Comp (1.5:1, 60 / 900 ms) that is in the chain but switched off.
- "Only if harsh / thin" bands (TLM 103 3.2 kHz, AT2020 3.5 kHz, LCT 440 body shelf) start off; calibration switches them on when 2.5-5 kHz is 4 dB over the family norm, or the low-mids are 4 dB under it.
- Loudness makeup is on the Presence EQ's output (after the de-esser, so the de-ess calibration doesn't move), and the input trim (only when the mic is too quiet, at most +12 dB) on the first EQ.

**Library format**: the fst-presets branch's `.voxpreset` (`<VoxPreset version="1" name="Starter: Shure SM7B - Natural" ...><MicChain><Slot kind="vx.eq" ...><State>`), plus `starter`, `mic`, `variant`, `description`, `tip` attributes. File names can't hold ":", so the files are `Starter - Shure SM7B - Natural.voxpreset`. `MicStarters::installStarters(dir)` writes all 90; they're also committed in `Resources/mic-starters`.

**APIs for the wizard** (`MicStarters.h`, `MicStartersUi.h`): `mics()`, `findMic("sm7b")`, `build / apply (chain, mic, variant)`, `Recorder` (captures the MIC chain's dry input), `calibrate (chain, silence, speech, rate, variant)` -> `Calibration` (measurements, advice, settings, level-matched before / after clips), `applyCalibration`, `compareFor (chain).setBypassed()`, `showCalibrate (...)` (the dialog), `toVoxPreset / installStarters`, `integratedLufs / shortTermLufsMedian / truePeakDb`.
