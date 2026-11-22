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
