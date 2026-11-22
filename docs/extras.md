# Extras round: pad normalize, Clip That, scenes, mic safety

New code lives in its own files; the existing files only got small hooks (listed at the end, for merging).

| Feature | Files | What runs where |
|---|---|---|
| Pad loudness normalize | `Normalize.h/.cpp` | A low-priority thread analyses each pad file once (BS.1770-4 integrated LUFS + 4x true peak, 180 s max). Results are cached in session.xml (`<Soundboard><LoudnessCache><T p size mtime l t/>`), keyed by path + size + modification time. The gain is `min(target - LUFS, -1 dBTP - truePeak)` (max +12 dB boost, -40 dB cut) and multiplies the pad's own volume (`Soundboard::effectiveGain`). Silent files and pads marked "Exclude from normalize" get 0 dB. |
| Clip That | `ClipThat.h/.cpp` | Two fixed stereo float rings (B1 and the friends strip) are written from the audio callback with a `memcpy` (try-lock only, never allocates, no extra latency: the block that went to B1 is the block that is buffered). The rings hold seconds + 2 s. `grab` copies the newest N seconds without locking; `save` writes `Clip <date time>.wav/.flac` (the recorder format) to Documents\VoxDeck\Recordings on a writer thread. Memory = (seconds + 2) x rate x 2 ch x 4 B per ring, x2 with a friends strip. |
| Scenes | `Scenes.h/.cpp` | `SceneManager` (in `Engine::scenes`) stores `<Scenes>` in session.xml (so also in a .voxdeck export). Recall applies routes, mutes, monitor, duck, voice preset and chain on/off at once and crossfades the faders over 200 ms (message-thread timer; the mixer itself ramps each block). Bus sends now ramp over one block in the audio callback (`routeSmooth`), so a route change never clicks. |
| Mic safety | `MicSafety.h/.cpp` | `MutedTalkDetector`, `LevelCoach` and `AutoLeveler` are small state machines driven by block sizes (tested without hardware). `MicSafety::feedMic` is called from the callback with the raw input peak and the post-chain peak; the UI polls atomics. AUTO-LEVEL measures the mic strip (post fader, K-weighted, voiced blocks only) and scales only the mic's send into B1. |
| UI | `ExtrasUi.h/.cpp` | CLIP THAT panel, SCENES panel, the coach chip, the MIC strip menu items, pad tooltip text. |
| Tests | `ExtrasTest.cpp` | `VoxDeck.exe --extrastest "<log>"` (also runs at the end of `--selftest`). |

## Where to find it

- **NORMALIZE** row under the pad search (BOARD, and the docked rack): toggle, target menu (-23 / -20 / -18 / -16 / -14 / -12 / custom), "analysed 212/449".
- Pad right-click: **Exclude from normalize**; pad tooltip: `-14.2 LUFS | true peak -0.8 dBTP | normalize -3.8 dB`.
- HARDWARE OUT, second key row: **CLIP 60s** (right-click: settings) and **SCENES** (shows the current scene name). The folded mixer bar has a CLIP key too.
- Menu: **Clip That settings...**, **Scenes...**.
- MIC strip (click the device name): **AUTO-LEVEL my voice on B1** and the **Mic safety** submenu.
- Global hotkeys: Ctrl+Shift+C (Clip That, changeable in its panel), one key per scene (SCENES panel > KEY). Assigning a key takes it away from anything else that had it (`Engine::stealHotkey`).

## Scene contents

Strip faders, mutes and bus keys; bus faders and mutes; monitor mode; AUTO-DUCK (on, depth, threshold, attack, release, targets); the mic's VOICE preset and which mic-chain slots are on (only while the chain still has the same slots); AUTO-LEVEL; and the soundboard group filter. It does not store device choices, plugin states or pads.

## Tuning knobs (all in code, `MicSafety.*`)

- Talking while muted: -38 dBFS raw peak for 400 ms (150 ms gaps allowed), one warning per 20 s, state lingers 1.5 s.
- Clip coach: input / post-chain peak >= -0.3 dBFS, events debounced to 300 ms; the same hint at most once a minute.
- Too quiet: B1 short-term LUFS < -30 while talking, for 8 s in total.
- AUTO-LEVEL: target -16 LUFS (voiced blocks, last ~3 s), +-9 dB, up 1.5 dB/s, down 4 dB/s, never pushes your peaks over -1.5 dBFS, gated on voice (noise floor + 12 dB, at least -50 LUFS).

## Existing files touched (hooks)

`Engine.h/.cpp` (members `clip`, `scenes`, `safety`; `routeSmooth`; `feedMic` after the mic chain; AUTO-LEVEL in the bus loop; `clip.push` after B1; hotkeys; session load/save of `<Clip>`, `<Scenes>`, `<Safety>`; `clipNow`, `stealHotkey`), `Soundboard.h/.cpp` (`Pad::excludeNorm`, normalizer, `effectiveGain`, cache in the session), `MainComponent.h/.cpp`, `FlUi.h/.cpp` (mini mixer CLIP key, CLIP badge), `Main.cpp` (`--extrastest`, `--extras-demo` for snapshots), `SelfTest.h/.cpp`, `CMakeLists.txt`, `README.md`.
