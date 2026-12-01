<p align="center">
  <img src="docs/media/banner.png" alt="VoxDeck: a mixer + DAW for your voice on Discord" width="100%">
</p>

<p align="center">
  <a href="https://github.com/Cuppaxx/VoxDeck/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/Cuppaxx/VoxDeck?style=for-the-badge&label=download&color=2bb5a3&labelColor=1f2227"></a>
  <img alt="Windows 10 / 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-3a4252?style=for-the-badge&logo=windows&logoColor=white&labelColor=1f2227">
  <img alt="C++17 / JUCE 8" src="https://img.shields.io/badge/C%2B%2B17-JUCE%208-c96a3d?style=for-the-badge&logo=cplusplus&logoColor=white&labelColor=1f2227">
  <a href="LICENSE"><img alt="License: AGPL v3" src="https://img.shields.io/badge/license-AGPL--3.0-6b5b95?style=for-the-badge&labelColor=1f2227"></a>
  <img alt="VST2 / VST3 / ASIO" src="https://img.shields.io/badge/VST2%20%C2%B7%20VST3%20%C2%B7%20ASIO-f2a33a?style=for-the-badge&labelColor=1f2227">
</p>

<p align="center">
  <b>One light app for live voice:</b> Voicemeeter-style routing, an FL-style workspace,<br>
  your real VST plugins, a soundboard and 12 built-in voice effects, all in one place.
</p>

<p align="center">
  <a href="https://github.com/Cuppaxx/VoxDeck/releases/latest"><b>⬇&nbsp; Download VoxDeck-Setup.exe</b></a>
  &nbsp;·&nbsp; <a href="#quick-start">Quick start</a>
  &nbsp;·&nbsp; <a href="#features">Features</a>
  &nbsp;·&nbsp; <a href="docs/MANUAL.md">Manual</a>
</p>

<br>

<p align="center">
  <img src="docs/media/showcase.png" alt="VoxDeck with the VX EQ, VX Comp and QUICK FX windows open" width="100%">
</p>

<p align="center"><sub>Screenshots show a demo session: the spectrum, loudness and latency numbers are sample values, not measurements.</sub></p>

## Why VoxDeck

Running Voicemeeter and FL Studio side by side just to sound good on Discord means two apps fighting over your devices, two sets of latency and a lot of RAM. VoxDeck does both jobs in one window:

- **Route like Voicemeeter.** Hardware and virtual inputs, four buses (**A1 / A2** = what you hear, **B1** = your Discord mic, **B2** = a clean mic for games and the browser), click-to-route keys, mute, and per-app capture with no virtual device needed.
- **Sound like your FL chain.** VoxDeck imports your FL Studio project: the VST / VST3 plugins on your mixer inserts with their saved settings, the mixer levels, and your sample channels as soundboard pads. FL's own plugins can't run outside FL, so they [come in as placeholders](docs/fl-native-plugins.md).
- **Play like a DAW.** A playlist, channel rack, Play Area keyboard, recording, CLIP THAT (save the last 30, 60 or 120 s), stem separation and a mashup tool.
- **Stay live-safe.** Plugins are scanned out of process. If VoxDeck crashes while loading, the next start holds your plugins back so you can switch them on one at a time. Nothing is downloaded without your OK. If you hear pops while gaming, *Gaming / safe* trades some delay for a bigger buffer.

## Features

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/media/mix.png" alt="Mixer with the B1 spectrum and loudness meter"><br>
      <b>Mixer.</b> MIC, AUX and three APP strips (a device, chosen apps, or everything else), SOUNDS, and the A1 / A2 / B1 / B2 master section. Live B1 spectrum and LUFS meter.
    </td>
    <td width="50%" valign="top">
      <img src="docs/media/arrange.png" alt="FL-style workspace with playlist and channel rack"><br>
      <b>FL-style workspace.</b> A playlist with select, pencil, paint, slice, mute and slip tools, a channel rack, a file browser and a Play Area. Everything plays straight into your Discord mic.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/media/pads.png" alt="Soundboard pads"><br>
      <b>Soundboard.</b> Backlit hardware-style pads with hotkeys, groups, loop and play modes, per-sound volume, loudness normalize, and Stream Deck / MIDI control.
    </td>
    <td width="50%" valign="top">
      <img src="docs/media/fx.png" alt="Mic and Sounds FX chains"><br>
      <b>FX chains.</b> Separate MIC and SOUNDS inserts that take your own VST2 / VST3 plugins (32-bit through a bridge) and VoxDeck's own effects. Low-latency mode, dry / wet and presets.
    </td>
  </tr>
</table>

### VX effects: built in, no plugins needed

Twelve effects made for live voice, each with live displays, factory presets and A/B compare. Most add no latency. The exceptions: Denoise (30 ms), Voice and Tune (22 ms, or 12 ms in low-latency mode), and Limit and Saturate when you switch on lookahead / true peak or oversampling.

<table>
  <tr>
    <td width="50%"><img src="docs/media/vx-eq.png" alt="VX EQ"><br><b>VX EQ</b>: 8-band parametric with a live spectrum</td>
    <td width="50%"><img src="docs/media/vx-comp.png" alt="VX Comp"><br><b>VX Comp</b>: knee, sidechain filter and a level / gain-reduction history</td>
  </tr>
  <tr>
    <td><img src="docs/media/vx-voice.png" alt="VX Voice"><br><b>VX Voice</b>: pitch and formant shift, independent of each other</td>
    <td><img src="docs/media/vx-vocode.png" alt="VX Vocode"><br><b>VX Vocode</b>: talk through a song, another strip (Spotify...) or a synth chord</td>
  </tr>
  <tr>
    <td><img src="docs/media/vx-gate.png" alt="VX Gate"><br><b>VX Gate</b>: gate / expander with hold, hysteresis and a sidechain filter</td>
    <td><img src="docs/media/vx-tune.png" alt="VX Tune"><br><b>VX Tune</b>: real-time pitch correction to a key and scale</td>
  </tr>
  <tr>
    <td><img src="docs/media/vx-verb.png" alt="VX Verb"><br><b>VX Verb</b>: room, hall and plate reverb</td>
    <td><img src="docs/media/vx-saturate.png" alt="VX Saturate"><br><b>VX Saturate</b>: tape, tube, wavefold and bitcrush</td>
  </tr>
</table>

Also included: **VX Denoise** (RNNoise), **VX De-Ess**, **VX Limit** (true peak) and **VX Echo**. There are **mic starter presets** for 26 mics and mic families plus 4 generic types (90 presets), with a 10-second calibration that sets the chain to your voice.

### And more

<img src="docs/media/quickfx.png" alt="QUICK FX panel" width="44%" align="right">

- **QUICK FX:** one-tap echo, reverb, pitch, pan and "behind you" on your voice, each on its own hotkey.
- **Scenes:** save the whole mixer and recall it with a crossfade (Gaming, Streaming, Music session...).
- **CLIP THAT:** a hotkey saves the last 30, 60 or 120 seconds of you and your friends (B1 + your Discord strip).
- **Recording:** the mic (with FX), sounds, both, or everything Discord hears, plus a metronome with count-in.
- **Stem separator:** split a song into drums, bass, other and vocals with HT-Demucs, on your own PC. The model is downloaded only when you agree.
- **App volumes:** the Windows volume mixer in a panel, with per-app pins.
- **Auto-duck:** music, the game or Discord drop while you talk.
- **Remote control:** MIDI learn, a [local WebSocket API](docs/control-api.md) and a [Stream Deck plugin](integrations/streamdeck/README.md).
- **Any interface:** ASIO or WASAPI low-latency, with a latency readout per path.
- **Two skins:** *Studio* (graphite hardware, shown here) and *Classic*.
- **Auto-updates** from GitHub Releases, SHA-256 checked.

<br clear="right">

## Quick start

1. **Download** [`VoxDeck-Setup.exe`](https://github.com/Cuppaxx/VoxDeck/releases/latest) and run it. It installs per user and needs no admin.
   VoxDeck isn't code-signed yet, so Windows may say *"Windows protected your PC"*. Click **More info > Run anyway**.
2. **Install [VB-CABLE](https://vb-audio.com/Cable/)** (free) if you don't have it. It becomes your Discord mic. The setup wizard can download and install it for you, only if you agree.
3. **Start VoxDeck.** The wizard picks your mic, your headphones (A1) and **B1 = CABLE Input**. It can also import an FL Studio project (mic chain, sounds chain and samples): it looks for an `FL SETTINGS*.flp`, or you pick any .flp.
4. **In Discord** (or OBS, or anything else), set the microphone to **CABLE Output (VB-Audio Virtual Cable)**.
5. *Optional:* for a clean game or browser mic, set **B2** to *Speakers (Steam Streaming Microphone)* and pick *Microphone (Steam Streaming Microphone)* in the game. Set both sides to 2 channels, 48000 Hz in Windows Sound settings.

Close Voicemeeter and FL Studio while VoxDeck runs, so they don't fight over the same devices.

## Updates

VoxDeck checks this repo's releases a little after it starts (at most every 6 hours). When there's a newer version, **Menu > Update to VoxDeck x.y.z** shows the notes. **UPDATE NOW** downloads the setup, checks its SHA-256 against GitHub's, installs it and restarts VoxDeck. Your settings, sounds and presets stay. You can turn the check off with **Menu > Check for updates on startup**.

## Requirements

| | |
|---|---|
| **OS** | Windows 10 version 2004 (build 19041) or newer, or Windows 11, 64-bit |
| **Discord mic** | [VB-CABLE](https://vb-audio.com/Cable/) (free, installed separately) |
| **Audio** | Any WASAPI device. ASIO interfaces are supported. |
| **Plugins** | Optional: VST2 / VST3, 64-bit (32-bit through the included bridge) |
| **FL Studio** | Optional, only to import an existing project |

## Building from source

Needs **Visual Studio Build Tools 2022** (MSVC, CMake, Ninja). JUCE 8.0.4 and the other dependencies are in `libs/`.

```powershell
.\build.bat
```

The build lands in `build\VoxDeck_artefacts\Release\VoxDeck.exe`. `VoxDeck.exe --selftest ...` runs the test suites; they're listed in the [manual](docs/MANUAL.md#build).

**Publishing a release (maintainer):**
1. Bump `VERSION` in `CMakeLists.txt` (both places) and in `Source/VoxDeckVersion.rc`.
2. Run `build.bat` and commit.
3. Run:

```powershell
powershell -ExecutionPolicy Bypass -File installer\publish_release.ps1 -Notes "- what changed"
```

## Documentation

| | |
|---|---|
| [Manual](docs/MANUAL.md) | Every panel, key and setting, in detail |
| [Control API](docs/control-api.md) | MIDI actions and the local WebSocket API |
| [Stream Deck](integrations/streamdeck/README.md) | The Stream Deck plugin |
| [Mic presets](docs/mic-presets.md) | How the mic starter presets are built and tested |
| [Tips](docs/tips.md) · [Extras](docs/extras.md) · [UI architecture](docs/ui-architecture.md) | Smaller guides |

## Credits and licences

<img src="docs/media/about.png" alt="VoxDeck About box" width="320" align="right">

Designed and developed by **Cuppax**. VoxDeck is free software under the [GNU Affero General Public License v3](LICENSE): you can use, study, change and share it. If you share a modified version, including running it as a service, you must share its source under the same licence.

Built with [JUCE](https://juce.com) (AGPLv3 / commercial). It also uses:
- the Steinberg ASIO SDK (GPLv3 / Steinberg licence);
- [FST](https://git.iem.at/zmoelnig/FST) for VST 2 hosting;
- [RNNoise](https://github.com/xiph/rnnoise) (BSD 3-Clause);
- [ONNX Runtime](https://onnxruntime.ai) (MIT);
- the HT-Demucs model (Meta AI Research, MIT).

The full notices are in the [manual](docs/MANUAL.md) and in `libs/`.

VoxDeck is an independent project. It is not affiliated with VB-Audio (Voicemeeter, VB-CABLE), Image-Line (FL Studio), Discord, Valve or Elgato. VST and ASIO are trademarks of Steinberg Media Technologies GmbH.

<br clear="right">
