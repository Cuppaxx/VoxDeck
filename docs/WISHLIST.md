# VoxDeck feature wishlist

A running list of ideas. **Not** a to-do list: items get built only when they fit the existing architecture and someone picks them up.
Status: ✅ exists · 🛠 in development · 🟡 partly there · 💡 future idea

Last reviewed: 2026-11-22

| Feature | Status | Where it lives / notes |
|---|---|---|
| Live autotune / pitch correction | 🛠 | Today: Auto-Tune via your own plugins (Auto-Tune Pro VST3; Evo via the 32-bit bridge). A built-in **VX Tune** is part of the bundled plugin suite (in development). |
| Formant shifting / advanced voice changing | 🟡 → 🛠 | VOICE presets (Chipmunk, Demon), Play Area pitch, EffectorLite VOX mode. A dedicated **VX Voice** (formant + pitch) is in the bundled suite. |
| Radio / telephone / robot presets | ✅ | MIC strip → VOICE: Studio / Radio / Phone / Robot / Demon / Chipmunk. |
| Vintage microphone presets | 💡 | Natural fit for VOICE presets once the bundled EQ/saturation exist (ribbon, broadcast dynamic, 50s crystal). |
| Soundboard with keyboard mapping | ✅ | Per-pad global hotkeys (work in-game), Ctrl+wheel volume, Alt+click half volume. |
| Hold-to-play and toggle-to-play | ✅ | Pad modes: Toggle / Restart / Overlap / Hold. |
| Randomized sound playback | 💡 | Suggest: a "random pad from this group" pad and hotkey. Small add on top of groups. |
| Sample slicing and trimming | 🟡 | Play Area region trim; Playlist split, chop, trim and fades; clip settings. Slicing pads into new pads is a future idea. |
| Multiple simultaneous samples | ✅ | Overlap mode, polyphonic pads, Playlist. |
| Custom soundboard pages and categories | 🟡 | Groups plus filter exist. Pages (tabbed banks, FL/MPC style) are a future idea. |
| Multi-track audio recording | 🟡 | REC writes takes onto Playlist tracks (Mic / Sounds / Mic+Sounds / B1 / Play Area). One source per take today. |
| Separate recording of individual mixer channels | 💡 | Suggest: "Record stems" (each strip to its own file and track) on the existing recorder. |
| Drum machine / step sequencer | 💡 | PAT mode exists without steps. A step row in the Channel Rack (FL-style) would build on the rack + transport. |
| MIDI input and basic piano roll | 🟡 | Typing keyboard + on-screen piano in the Play Area. MIDI controllers and a piano roll are future ideas. |
| Audio ducking when speaking | 🛠 | Auto-duck (mic sidechain → chosen strips): premium round. |
| Push-to-talk independent of Discord | 🛠 | Mic-mute hotkey exists. Push-to-talk / push-to-mute: premium round. |
| Visual audio routing matrix | 🟡 | The A1/A2/B1/B2 keys per strip are the matrix. A dedicated grid view is a future idea. |
| Drag-and-drop audio routing | 💡 | Could sit on the routing-matrix view. |
| Automatic audio device recovery | 🛠 | Hot-plug / device-loss reconnect: "any interface" work in the premium round. |
| Audio feedback loop detection | 🟡 | Warns when an app strip captures the same device as A1. General loop detection is a future idea. |
| Per-application audio capture | 🛠 | App-capture channels (parallel branch `app-capture`). |
| Macro knobs controlling several FX parameters | 💡 | Suggest: 4 macro knobs on the MIC strip mapped to any plugin parameters. Pairs well with the bundled suite. |
| Live waveform and spectrum visualizers | ✅ | B1 spectrum + LUFS, pad visualizers (redesign in progress), Playlist and Play Area waveforms. |
| Quick switching between complete audio profiles | 🟡 → 🛠 | Mic presets library + FL .fst import (branch `fst-presets`), settings export/import (premium round). A one-click "profile" switcher is a future idea. |
| Community sharing of soundboards and FX presets | 💡 | Needs a server. A local first step: export/import a soundboard or preset pack as one file to share manually. |
| Simplified "Discord Studio" mode | 💡 | Complements Classic skin + setup wizard: one screen with the mic, a few pads, mute and push-to-talk. |
| Portable mode | 💡 | Settings next to the exe when a `portable.flag` file exists. Small. |
| Crash recovery and automatic saving | 🛠 | Autosave on change exists. Crash dumps (hotfix) and session restore after a crash (premium round) are in progress. |
| **Bundled VoxDeck plugin suite** (Joe) | 🛠 | Own polished FX for people without VSTs, inspired by FabFilter workflows, in VoxDeck's look: separate parallel session. |
| **Easy VST finder** (Joe) | 🛠 | Folder manager + background scanner + searchable plugin browser: same session as the suite. |

## Approved additions (2026-11-22), in development
| Feature | Status | Branch / owner |
|---|---|---|
| Pad loudness normalize (LUFS, per-pad exclude) | 🛠 | `extras` |
| "Clip that" replay buffer (last 30–120 s → Recordings) | 🛠 | `extras` |
| Scenes / profiles with hotkeys | 🛠 | `extras` |
| Mic safety helpers (talking while muted, level coach, auto-level) | 🛠 | `extras` |
| MIDI controllers + MIDI learn | 🛠 | `control-surfaces` |
| Stream Deck plugin + local control API (loopback only) | 🛠 | `control-surfaces` |
| VX Denoise (RNNoise) | 🛠 | `fx-suite` |
| App volume mixer | 🛠 | `app-capture` |

Later, for a wider release: auto-update, OBS integration (scenes, ON AIR), shareable sound/preset packs, VoxDeck-signed virtual devices (needs a code-signing certificate), optional VoxDeck Virtual ASIO for running a DAW alongside.

## Suggestions that build on what exists
- **Random pad / round-robin** on pad groups: tiny, fun for soundboards.
- **Record stems**: per-strip files from the existing recorder.
- **Macro knobs** on the MIC strip once the bundled suite exists (one knob = "more radio", for example).
- **Profile switcher** = mic preset + routing + soundboard page in one click (builds on presets + export/import).
- **Discord Studio mode**: a minimal skin for friends who only want mic FX + a few sounds.
