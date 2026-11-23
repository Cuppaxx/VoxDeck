# VoxDeck feature wishlist

A running list of ideas. **Not** a to-do list: items get built only when they fit the existing architecture and someone picks them up.
Status: ✅ exists · 🛠 in development · 🟡 partly there · 💡 future idea

Last reviewed: 2026-11-22 (after merging all eight branches into main)

| Feature | Status | Where it lives / notes |
|---|---|---|
| Live autotune / pitch correction | ✅ | **VX Tune** (bundled suite: key / scale / retune / humanize, pitch roll + tuner); Auto-Tune Pro VST3, or Evo through the 32-bit bridge. |
| Formant shifting / advanced voice changing | ✅ | **VX Voice** (pitch + formant XY pad), **VX Vocode**, plus the VOICE presets and Play Area pitch. |
| Radio / telephone / robot presets | ✅ | MIC strip → VOICE: Studio / Radio / Phone / Robot / Demon / Chipmunk. |
| One-tap live voice effects (echo, reverb, pitch, pan, "behind you") | ✅ | **QUICK FX** key in HARDWARE OUT: five toggles with one AMOUNT each, ALL OFF, global hotkeys, MIDI / Stream Deck actions (`mic.quick.*`), in scenes; stereo to B1. `--selftest quickfx`. |
| Vintage microphone presets | 🟡 | **Mic starter presets** cover 30 real mics (Natural / Broadcast / Noisy room) with calibration; *vintage* character presets (ribbon, crystal) are still an idea. |
| Soundboard with keyboard mapping | ✅ | Per-pad global hotkeys (work in-game), Ctrl+wheel volume, Alt+click half volume. |
| Hold-to-play and toggle-to-play | ✅ | Pad modes: Toggle / Restart / Overlap / Hold. |
| Randomized sound playback | 💡 | Suggest: a "random pad from this group" pad and hotkey. Small add on top of groups. |
| Sample slicing and trimming | 🟡 | Play Area region trim; Playlist split, chop, trim and fades, the **Slice** and **Slip** tools; clip settings. Slicing pads into new pads is a future idea. |
| Multiple simultaneous samples | ✅ | Overlap mode, polyphonic pads, Playlist. |
| FL-style playlist tools | ✅ | Tool strip in the playlist header: Select (E), Pencil (P), Paint (B), Slice (C), Delete (D), Mute (T), Slip (S), Zoom (Z); one undo step per stroke; `--selftest playlist-tools`. |
| Rearrangeable workspace | ✅ | Hide / show the playlist and the channel rack from their header keys (or ARRANGE / BOARD), rack left / right of the playlist or stacked above / below; saved with the session. Both hidden: the Play Area takes the middle. |
| Custom soundboard pages and categories | 🟡 | Groups plus filter exist. Pages (tabbed banks, FL/MPC style) are a future idea. |
| Multi-track audio recording | 🟡 | REC writes takes onto Playlist tracks (Mic / Sounds / Mic+Sounds / B1 / Play Area); CLIP THAT saves stems (you + friends). One source per REC take. |
| Separate recording of individual mixer channels | 💡 | Suggest: "Record stems" (each strip to its own file and track) on the existing recorder. |
| Drum machine / step sequencer | 💡 | PAT mode exists without steps. A step row in the Channel Rack (FL-style) would build on the rack + transport. |
| MIDI input and basic piano roll | 🟡 | ✅ MIDI controllers + MIDI learn (faders, mutes, pads, PTT, panic, LED feedback); Play Area keyboard. A piano roll is a future idea. |
| Audio ducking when speaking | ✅ | AUTO-DUCK: the DUCK key in HARDWARE OUT (depth, threshold, attack, release, which strips). |
| Push-to-talk independent of Discord | ✅ | Global push-to-talk / push-to-mute hotkeys (Settings); also from MIDI and the Stream Deck. |
| Visual audio routing matrix | 🟡 | The A1/A2/B1/B2 keys per strip are the matrix. A dedicated grid view is a future idea. |
| Drag-and-drop audio routing | 💡 | Could sit on the routing-matrix view. |
| Automatic audio device recovery | ✅ | The interface can vanish and come back: VoxDeck runs silent and reconnects by itself, and never falls back to another device. |
| Audio feedback loop detection | 🟡 | Warns when an app strip captures the same device as A1 (a Routing warning in Tips). General loop detection is a future idea. |
| Per-application audio capture | ✅ | APP strips capture a program, "everything else", or a device; APPS = per-app volume mixer. |
| Macro knobs controlling several FX parameters | 💡 | Suggest: 4 macro knobs on the MIC strip mapped to any plugin parameters. Pairs well with the bundled suite. |
| Live waveform and spectrum visualizers | ✅ | B1 spectrum + LUFS, redesigned pad visualizers, Playlist and Play Area waveforms, VX editors' analysers. |
| Quick switching between complete audio profiles | ✅ | Scenes (with hotkeys / MIDI / Stream Deck), mic preset library + FL .fst import, settings export / import (.voxdeck). |
| Community sharing of soundboards and FX presets | 💡 | Needs a server. A local first step: export/import a soundboard or preset pack as one file to share manually. |
| Simplified "Discord Studio" mode | 💡 | Complements the Classic skin + setup wizard: one screen with the mic, a few pads, mute and push-to-talk. |
| Portable mode | 💡 | Settings next to the exe when a `portable.flag` file exists. Small. |
| Crash recovery and automatic saving | ✅ | Autosave on change, session backup, crash dumps with stacks, safe-mode start after a crash while loading. |
| **Bundled VoxDeck plugin suite** (Joe) | ✅ | VX EQ / Comp / Gate / De-Ess / Limit / Verb / Echo / Saturate / Voice / Tune / Denoise / Vocode. |
| **Easy VST finder** (Joe) | ✅ | Plugin manager: folders, crash-safe background scanner, favourites, searchable "+ ADD PLUGIN" picker. |
| Mashup two songs by BPM (detect or type the tempo, beat-matched) | ✅ | Playlist: select 2 clips → right-click → **Mashup these 2...** Tempo + first-beat detection, pitch-keeping time-stretch, key shift, renders new files to Recordings on two tracks (undoable). `Source/Mashup.*`, `Source/MashupUi.*`, `--selftest mashup`. Next: stretch as a live clip mode, key detection. |
| Native FL Studio (Fruity) plugin hosting | 💡 | **Blocked: needs Image-Line's permission.** The FL plugin SDK is withdrawn and unlicensed; FL's own plugins are kept as "needs FL Studio" placeholders with their settings, so nothing is lost. |

## Approved additions (2026-11-22): all merged
| Feature | Status | Where |
|---|---|---|
| Pad loudness normalize (LUFS, per-pad exclude) | ✅ | BOARD → NORMALIZE |
| "Clip that" replay buffer (last 30–120 s → Recordings) | ✅ | CLIP key, Ctrl+Shift+C |
| Scenes / profiles with hotkeys | ✅ | SCENES key |
| Mic safety helpers (talking while muted, level coach, auto-level) | ✅ | MIC strip menu; notices go through Tips & hints |
| MIDI controllers + MIDI learn | ✅ | Right-click a control → Learn; Menu → MIDI & remote control |
| Stream Deck plugin + local control API (loopback only) | ✅ | `integrations/streamdeck`, `docs/control-api.md` |
| VX Denoise (RNNoise) | ✅ | + VOXDECK FX |
| Stem separator (HT-Demucs AI: drums / bass / other / vocals + instrumental) | ✅ | Right-click a playlist clip or a browser file → Separate stems... (`Source/Stems.cpp`, `StemsUi.cpp`); the 166 MB model downloads once, only after you agree |
| App volume mixer | ✅ | APPS key |
| Tips & hints switchboard | ✅ | Menu → Tips & hints |
| Any audio interface (Apollo, Focusrite, RME...) | ✅ | Mic channel by name, ASIO A1 pair, driver panel |

Later, for a wider release: auto-update, OBS integration (scenes, ON AIR), shareable sound/preset packs, VoxDeck-signed virtual devices (needs a code-signing certificate), optional VoxDeck Virtual ASIO for running a DAW alongside.

## Suggestions that build on what exists
- **Random pad / round-robin** on pad groups: tiny, fun for soundboards.
- **Record stems**: per-strip files from the existing recorder.
- **Macro knobs** on the MIC strip (one knob = "more radio", for example).
- **Discord Studio mode**: a minimal skin for friends who only want mic FX + a few sounds.
