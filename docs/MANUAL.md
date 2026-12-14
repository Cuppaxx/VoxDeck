# VoxDeck manual

One app that replaces **Voicemeeter Potato + FL Studio** for live voice:
mixer/router, your FL mic chain (real VST/VST3 plugins), and a soundboard with
every sound from your FL project.

*VoxDeck: a mixer + DAW for your voice on Discord. A Voicemeeter + FL-style alternative.* Developed by Cuppax.

## Download and updates

Get **VoxDeck-Setup.exe** from the [latest release](https://github.com/Cuppaxx/VoxDeck/releases/latest) and run it
(per-user install, no admin; Windows may say "Windows protected your PC" because it isn't code-signed: More info > Run anyway).

VoxDeck checks this repo's releases a little after it starts (at most every 6 hours; Menu > Check for updates on startup
turns it off). When there's a newer version, **Menu > Update to VoxDeck x.y.z** shows the notes; **UPDATE NOW** downloads
the setup, checks its SHA-256 against GitHub's, installs it and restarts VoxDeck. Settings, sounds and presets stay.

Publishing a release (maintainer): bump `VERSION` in `CMakeLists.txt` (both) and `Source/VoxDeckVersion.rc`, run
`build.bat`, commit, then `powershell -ExecutionPolicy Bypass -File installer\publish_release.ps1 -Notes "- what changed"`.

## Run it

Double-click `VoxDeck.exe`. On first launch it:

1. finds your newest `FL SETTINGS*.flp` (Desktop or FL's Projects/Backup folder),
2. rebuilds the mic chain with the same plugins and settings, and the sounds FX chain,
3. turns every sample channel into a soundboard pad (it also searches Downloads/Desktop/Documents/Music for files that moved),
4. picks devices: mic = AudioBox, **B1 = CABLE Input**, A1 = AudioBox speakers.

Then in **Discord / OBS / games** set the microphone to **CABLE Output (VB-Audio Virtual Cable)**.

Close FL Studio and Voicemeeter while using it, so they don't fight over the same devices.

## Layout (laid out like Voicemeeter)

- **Top row:** **HARDWARE INPUT** (MIC with your FX chain, AUX IN), then **VIRTUAL INPUTS** (SOUNDS = soundboard + Play Area, and your 3 channels APP 1-3), then **HARDWARE OUT** on the right.
  - HARDWARE OUT has the A1 / A2 device pickers, a big MIC MUTE and STOP ALL SOUNDS.
- **Each strip:** the name (double-click to rename an APP strip) and the device under it.
  - Click the device to change it right there, like in Voicemeeter: mic, aux input, or the playback device an APP strip captures.
  - Below that: a vertical fader with a meter beside it, the **A1 A2 / B1 B2** buttons (teal = hear, amber = send), and MUTE.
- **MASTER SECTION:** A1 A2 B1 B2 in one row. Each has its device (click to change), a meter, a fader and MUTE.
  - B1 and B2 also say which mic the other app should pick, e.g. *Discord / Picklecord mic -> CABLE Output*, *Games / Chrome mic -> Microphone (Steam Streaming Microphone)*.
- **Bottom tabs:** SOUNDBOARD, PLAY AREA, MIC FX and SOUNDS FX. The FX button on the MIC / SOUNDS strip opens its chain.
- **Plugin windows:** EDIT opens a plugin over VoxDeck. Close it with its X, Esc, or by clicking EDIT again.
  - **CLOSE PLUGIN WINDOWS** (in the FX tab, and in the tray menu) closes them all.
### Strips and default routing

| Strip          | What it is                                                     | Default routing (new sessions) |
|----------------|----------------------------------------------------------------|--------------------------------|
| MIC            | your mic through the FX chain                                  | B1 + B2                        |
| SOUNDS         | the soundboard, channel rack, playlist and Play Area, all through the Sounds FX insert | A1 + B1 + B2              |
| DESKTOP / DISCORD / SPOTIFY (APP 1-3) | everything played on that channel's playback device (loopback) | A1                |
| AUX IN         | any extra input device                                         | A1                             |

Buses: **A1/A2** = what you hear (headphones/speakers). **B1** = your Discord mic (CABLE Input). **B2** = a clean mic for games and Chrome.
Click the A1/A2/B1/B2 pills on a strip to route it, the same way you would in Voicemeeter.

### APP strips = mix-minus ("the game shouldn't hear itself")

The classic way to split apps needs no special Windows feature: each app gets its own playback device and VoxDeck captures that device (for capturing the apps themselves, with no extra device, see *Apps and Everything else* below):

1. In Windows **Settings > Sound > App volume and device preferences**, set the game's output to e.g. *Speakers (Steam Streaming Speakers)* and Chrome's to e.g. *Realtek Digital Output*.
2. In VoxDeck **Settings**, set **APP 1** to that game device and **APP 2** to the browser device. Rename them by double-clicking a strip's name (GAME, CHROME, MUSIC...).
3. Route the APP strips to **A1** (so you hear them) and **B1** (so Discord hears them), but **not B2**. B2 is the mic the game / Chrome uses, so they never hear themselves.

Defaults (your 3 Voicemeeter channels): DESKTOP = *VoiceMeeter VAIO3 Input*, DISCORD = *VoiceMeeter Aux Input*, SPOTIFY = *VoiceMeeter Input*, each routed to A1 only. Those VB devices take audio even with Voicemeeter closed.
  - **No Voicemeeter installed** (Windows 10 2004 or newer): the strips capture the apps themselves instead: DESKTOP = *Everything else*, DISCORD = *Discord.exe*, SPOTIFY = *Spotify.exe*, with A1 off (the apps already play to your headphones) and nothing on B1 until you turn it on. Sessions saved by older versions are fixed the same way the next time VoxDeck starts.
  - On older Windows: Steam Streaming Speakers / Realtek Digital Output instead, or that channel turns off. A default strip never captures the whole Windows default output.
An empty device means "Windows default output". If an APP strip captures the same device as A1, its A1 route is switched off, because it would echo forever.

#### Apps and Everything else (no virtual device needed)

Click an APP strip's device line and pick what it captures:

- **Device loopback** (the default, and what every older session uses): everything played on one playback device, as above.
- **Apps...**: opens a picker of the programs that have an audio session right now, each with its icon, exe name, **full path** and a checkbox. The path is what tells Discord from Picklecord (both are `Discord.exe`). A pick made from the list matches that path (version folders like `app-1.0.9163` are ignored, so updates don't break it); a pick without a path matches any program with that exe name. Picked apps that aren't running stay listed and are captured again as soon as they start: VoxDeck checks the audio sessions on every active playback device about once a second, so a restarted app is back within ~1 s. One strip can take several apps and sums them.
- **Everything else**: every program with an audio session except VoxDeck itself, the apps ticked on the other strips, and anything that only plays on a device another strip captures. Use it as the catch-all next to a strip that holds your game.

This uses Windows 10's per-process loopback (build 19041 / version 2004 or newer, no driver). Each capture takes the app and the programs it starts (Chrome and Discord are many processes: one tree). The apps keep playing to your own speakers or headset exactly as before, so a strip in Apps / Everything else mode starts with **A1 off** (turning A1 on would play them twice); route it to **B1** for Discord. Switching a strip back to Device loopback turns A1 on again. Strips and picks are saved in `session.xml` as extra attributes on the `<App>` entries, so older sessions load unchanged.

**Pre- or post- the app's Windows volume?** Post. Measured on Windows 10 19045 with a test process playing a -12 dBFS tone: setting that app's volume to 25% in the Windows volume mixer (or via `ISimpleAudioVolume`) gave exactly x0.25 in VoxDeck's capture, and muting the app silenced it. So the per-app slider and mute in Windows' *Volume mixer* also change what VoxDeck hears (and what Discord gets); the device volume and the master volume don't matter. To send an app to Discord at full level while keeping it quiet in your headphones, use the strip fader and A1 fader instead of the Windows slider. Re-check with `VoxDeck.exe --apptest "<log.txt>"`, which prints the measurement.

#### APP VOLUMES (the APPS key in HARDWARE OUT)

**APPS** opens a panel with every program that has a Windows audio session: icon, name (Discord and Picklecord are told apart by path), a fader, **MUTE**, a live level meter and the playback device it plays to. The fader and mute *are* the program's volume in Windows' Volume Mixer (the same session volume), so a change made there shows up here within ~0.1 s, and the other way round. VoxDeck remembers nothing by default: Windows owns these volumes. **PIN** keeps one app's volume and mute: VoxDeck sets them again whenever that app starts (the pin follows the fader here; it doesn't fight changes you make in the Windows mixer). Pins are saved in `session.xml` (`<AppVolumes><Pin .../></AppVolumes>`, absent when nothing is pinned) and pinned apps that aren't running stay listed so they can be unpinned.

It is light: a worker thread reads the sessions at 10 Hz only while the panel is open (re-listing them once a second) and at 1 Hz only when something is pinned; with the panel closed and no pins there is no thread at all. Measured: an app's volume at 50% lowers what an Apps strip captures by exactly 6.02 dB (the capture is post-volume).

Tests: `--apptest` (also the last part of `--selftest`) starts tone processes into *Speakers (Steam Streaming Speakers)* (silent), captures them with an Apps source, checks the level and frequency, kills and restarts one to check it re-attaches, checks that Everything else leaves out a claimed app and VoxDeck, drives the APP VOLUMES mixer (50% = -6 dB, outside changes read back, a pin re-applied after a restart), checks the session.xml round trip and an old session, and writes snapshots of the picker and the mixer panel (`<log>-apppicker.png`, `<log>-appmixer.png`). It only ever attaches to processes it started itself.

**B2 via the Steam Streaming Microphone:** set B2 to *Speakers (Steam Streaming Microphone)* and pick *Microphone (Steam Streaming Microphone)* as the mic in the game / Chrome. That cable adds +30 dB, so B2 starts at **-30 dB** the first time you pick it.

### Light on resources

- **Minimise** sends VoxDeck to the system tray. Audio keeps running and the UI stops drawing.
  - Left-click the tray icon to bring the window back.
  - Right-click it for Show / Mute mic / Stop all sounds / Quit.
- Settings has **Start VoxDeck with Windows**, off by default. When on, VoxDeck starts straight into the tray.
- Meters and pads only repaint when something actually changes.

## Mic FX chain

The FX chain uses the same level staging as FL. Each FL mixer insert's fader is imported as a **Gain** stage right after that insert's effects:

- *Insert 1 fader (FL)*: +5.6 dB, before Pro-G, so the gate sees the same level as in FL.
- *Master fader (FL)*: +5.6 dB, at the end of the chain.
- The Sounds insert's fader is imported the same way, at +4.6 dB.

The fader curve is an approximation of FL's taper (80% = 0 dB, 100% = +5.6 dB). Click EDIT on a Gain stage to change it.

- Tick a slot to switch it on or off, use the slider for dry/wet, EDIT opens the plugin's own window.
- `+ ADD PLUGIN` opens a search box over your scanned VST2/VST3 plugins: type to filter, favourites first, then recently used, with VoxDeck's own effects included.
  - **FIND PLUGINS...** (in that box, or Menu > Find plugins...) opens the plugin manager: scan folders, add a folder, rescan, favourites, and a list of plugins that crashed or hung while being scanned.
  - Each file is opened in a separate `VoxDeck.exe --scan-plugin` process, so a bad plugin can't take VoxDeck down. RETRY tries it again.
  - Results are cached in `%APPDATA%\VoxDeck\plugins.xml`. 32-bit plugins are listed and tagged, but need the 32-bit bridge.
- `+ VOXDECK FX` adds VoxDeck's own effects, no plugins needed: **VX EQ, VX Comp, VX Gate, VX Denoise** (RNNoise noise suppression), **VX De-Ess, VX Limit, VX Verb, VX Echo, VX Saturate, VX Voice** (pitch / formant voice changer) and **VX Tune** (pitch correction), plus the FL-style Effector.
  - Each has its own window with live displays, factory presets and A/B compare.
  - Zero latency, except VX Denoise (30 ms), VX Voice / VX Tune (22 ms, or 12 ms in low-latency mode), and VX Limit / VX Saturate when lookahead / oversampling is on.
  - **VX Vocode**: talk through a song or sound file (drop an mp3 / wav / flac / ogg on it), another strip (SPOTIFY, DESKTOP, DISCORD, AUX, pads, the playlist, the Play Area: so you can vocode to whatever Spotify is playing) or a built-in synth (saw / supersaw / pulse / noise, a fixed chord or the Play Area keyboard, optionally in VX Tune's key).
    - 8-40 IIR bands, so zero latency. Attack / release, formant shift, consonants (the mic's own "s / t / k", or shaped noise), carrier flatten, carrier mix (0 = the song itself never reaches Discord), and DUCK SOURCE to turn the carrier strip down while vocoding.
    - A strip carrier is one audio block behind (the MIC chain runs first in each block); your voice isn't delayed.
    - Right-click a pad or a playlist clip > **Vocode to this** opens VX Vocode on MIC with that sound as the carrier.
- **Mic starter presets** (MIC insert, `+ VOXDECK FX` > Mic starter presets): a clear, natural Discord voice for 30 mics (Shure SM7B / SM58 / MV7 / SM57, Sennheiser, Neumann, Lewitt, Audio-Technica, Rode, Electro-Voice, Yeti, HyperX, Elgato, generic dynamic / condenser / USB / headset), each in Natural, Broadcast and Noisy room.
  - Built only from VX effects: Trim + HPF > (Denoise) > Expander > Clean-up EQ > Compressor > De-esser > Presence EQ > Limiter -1 dBTP.
  - **Quick calibrate (10 s)**: 3 s of quiet, then read one sentence. It sets the expander, compressor and de-esser to your voice, brings Discord to about -17 LUFS, catches proximity boom and harshness, and tells you if your input gain is too low or clipping. Play before / after (level-matched) on A1, then APPLY.
  - **Compare (level-matched)** bypasses the whole chain at matched loudness, so you judge tone, not volume.
  - The engineering spec is in [mic-presets.md](mic-presets.md); response plots and the quality-gate results for every preset are in [mic-presets/](mic-presets/). The presets also exist as `.voxpreset` files (`Resources/mic-starters`).
- `Bypass chain` lets you hear the raw mic for A/B comparisons.
- What came over from FL (insert 1 → master):
  - exact settings: Bertom Denoiser, Pro-G, Pro-DS, Fresh Air, Boogex, Volcano 2, Pro-R, codec, Little MicroShift, Little AlterBoy
  - **Effector** is FL-only, so VoxDeck has its own version with the same 12 modes. FL's Effector settings can't be read reliably, so it comes in **switched off** (Distort, 0% wet). Turn it on and set it by ear.
  - Auto-Tune Evo is 32-bit only, so it's swapped for Auto-Tune Pro (off, same as in FL). Set the key and retune speed yourself.
  - Edison, PanOMatic, Parametric EQ and Soundgoodizer are FL-only and were skipped (all were off except Edison, which just records).

## Soundboard

- Left-click a pad to play it (default: Toggle, so a second click stops it). Right-click for hotkey, volume, play mode, loop, colour, group, rename, locate missing file.
- **Per-sound volume:** **Ctrl + mouse wheel** over a pad changes its volume in 1 dB steps, from -40 to +12.
  - A plain wheel also works while the pad is playing, and it changes the sound you're hearing right away.
  - Otherwise a plain wheel scrolls the board.
  - A small bar and the dB value show on the pad.
- **Alt + click** plays a pad at half volume, for a quick quieter take.
- **Hotkeys are global**: they work while a game or Discord has focus.
  - Assigning a key: Esc cancels. A key that's already held (or that Windows thinks is stuck) is ignored until you let it go.
  - With NumLock off, or Shift held, the numpad sends arrows, End, Page Down... VoxDeck warns you when that kind of key gets assigned.
- Search box, group filter ("Playing", "With hotkeys", "Missing"), pad size slider, STOP ALL.
- Drag audio files onto the board to add them.
- Settings also has hotkeys for **Mic mute** and **Stop all sounds**.

In FL, most of your sounds went through the master insert, i.e. through the voice chain. In VoxDeck they stay clean unless the pad is marked FX.

## Play Area

The **PLAY AREA** tab (next to SOUNDBOARD) works like dropping a sample into an FL channel and messing with it.

- **Get a sound in:** right-click any pad and choose *Open in Play Area*, drag a file onto the panel, or click LOAD SOUND.
  - **GRAB MIC 10s** pulls in the last 10 seconds of your mic, with your voice FX.
  - **GRAB APPS 10s** pulls in the last 10 seconds of everything your APP strips captured (game, browser...).
  - **REC MIC** / **REC APPS** record until you click again (up to 60 s). Silence at both ends is trimmed off.
- **Pick a slice:** drag the orange handles on the waveform, or drag across the waveform to select. Double-click selects everything.
- **Play it:**
  - PLAY, STOP, LOOP and REVERSE work as you'd expect.
  - TAPE STOP slows everything down to a halt, like a record being stopped.
  - **TYPING KEYBOARD** plays the sound pitched across your keyboard, the same layout as FL: `Z S X D C V G B H N J M` is the low octave, `Q 2 W 3 E R 5 T 6 Y 7 U I 9 O 0 P` the high one, and `Q` is the original pitch. You can also click the piano. Pad hotkeys pause while this is on and VoxDeck is the focused window.
  - Notes stop when you let go, like FL. Turn on FULL LENGTH to make every note play to the end.
- **Play it as a melody:** drop a MIDI file (.mid / .midi) onto the panel, or click **MELODY** to pick one, and the loaded clip plays through that tune, each note repitched. The ▶/■ button plays or stops it, **LOOP MEL** repeats it, and **MELODY → PAD** bounces the whole melody (clip + all FX) to a WAV on the soundboard.
- **Mess it up:**
  - Knobs: Pitch, Speed (tape-style), Volume, Drive, Crush, Filter (left = low-pass, right = high-pass), Echo, Reverb, Wobble, Robot, Stutter. Double-click a knob to reset it.
  - Presets: CHIPMUNK, DEMON, EARRAPE, UNDERWATER, ROBOT, STUTTER, SLOW-MO, RESET FX.
- **Who hears it:** the Play Area plays through the SOUNDS strip, so it goes wherever Sounds is routed (A1 + B1 by default). Turn on **PREVIEW (ONLY ME)** to hear it on A1 only while you set it up.
- **SAVE AS PAD** renders the selection with all current effects to a WAV in `Documents\VoxDeck\Lab` and adds it to the soundboard in the "Lab" group.

## FL Studio-style workspace

VoxDeck is laid out like FL Studio and Voicemeeter in one window.

- **Toolbar (top):** menu, transport, PAT / SONG, a TEMPO display (drag up/down, double-click to type), SONG POS (click to switch bars / time), a CPU meter, a hint bar (whatever is under the mouse explains itself), and window buttons.
  - **Transport:** PLAY / STOP / REC.
  - **Window buttons:** PLAYLIST, CHANNEL RACK, PLAY AREA, then BROWSER, MIXER and FX.
- **Mixer:** the Voicemeeter section. **F9** (or MIXER) folds it into a thin bar with bus meters and MIC MUTE.
- **BROWSER (left, Alt+F8):** Current project (your sounds), Play Area saves, Recordings, Downloads, Desktop, Music, Documents and FL Studio's factory packs.
  - Click a file to **preview** it. Only you hear previews, on A1.
  - Double-click a file to add it to the channel rack.
  - Drag a file onto the playlist.
  - The search box finds files across those folders.
- **PLAYLIST (F5):** 12 tracks on a bar / beat timeline with waveforms.
  - **Clips:** drop files or rack channels onto a track. Drag a clip to move it, drag its edges to trim, and Ctrl+drag to copy.
  - **Clip settings (double-click a clip):** a floating channel-settings window with name and colour, volume and pan knobs, pitch (semitones) plus fine (cents), start offset, fade in / out with a curve (fast / linear / slow), and REVERSE, NORMALIZE, DECLICK, LOOP / FILL and MUTE. It also has OPEN IN PLAY AREA, DUPLICATE and DELETE. Changes are live and saved with the session.
    - Mode is **Resample**: pitch changes the playback speed, like FL's default. Time-stretch isn't available.
  - **Clip menu:** right-click a clip, or click the little ▾ at its top-left, for Rename, Colour, Split at cursor, Chop (bars / beats / 1/2 / 1/4), Mute, Fade presets, Reverse, Normalize, Open in Play Area, Duplicate and Delete. "Make unique" is greyed out because audio clips are already independent.
  - **Mashup (two clips by BPM):** select exactly 2 clips, right-click one, **Mashup these 2...**.
    - VoxDeck finds each song's tempo and first beat in the background (the first 90 s from the clip's start; results are cached per file) and shows how sure it is. Detection prefers 80-160 BPM, so a 174 BPM drum & bass track reads as 87: use **x2** / **/2**, **TAP** along (4+ taps), or drag / double-click the BPM display to type your own. **DETECTED** goes back to the found value.
    - **Target tempo:** song A's, song B's, the average, or your own (drag / type the target display).
    - **KEY** shifts each song's pitch in semitones without changing its speed; **LEVEL** sets the new clip's volume.
    - **ALIGN FIRST BEATS** lines the songs up so their first strong beats land together (on a bar line when **SET PROJECT TEMPO** sets the playlist BPM to the target).
    - **RENDER** time-stretches both clips' audio with the pitch kept (a phase vocoder with phase locking and drum-hit phase resets, written for VoxDeck) into new files in `Documents\VoxDeck\Recordings` (the REC format from Sound settings), then puts them on two free tracks from the first clip's position. It runs in the background with progress and CANCEL; **Ctrl+Z** undoes the placement. The original files are never changed.
    - About 30-45x real time: a 3-minute stereo song takes 4-7 s.
  - **Editing keys:** Shift+drag a clip edge draws a fade. Alt while dragging = no snap. Drag on empty space to rubber-band select (Shift / Ctrl adds), and moving one selected clip moves them all. **Ctrl+B** duplicates the selection, **Delete** removes it, **Ctrl+A** selects all, and **Ctrl+Z / Ctrl+Y** undo / redo (80 steps).
  - Clips show badges for what's switched on (+3st, REV, LOOP, NORM, MUTE) and draw their fade curves.
  - **Tracks:** each has a mute LED and a volume bar. Double-click a track name to rename it.
  - **Ruler:** drag on it to set a loop region; click it to move the playhead.
  - **Snap and zoom:** snap to bar, beat, 1/2, 1/4 or none. Ctrl+wheel zooms, Alt+wheel changes track height.
  - **Tools (FL-style, the key strip in the playlist header):** the letter keys switch tools while the playlist has the keyboard (never while you type somewhere, while the Play Area's typing keyboard is on, or when that letter is a bare pad / global hotkey). Esc goes back to Select. Every stroke is one undo step; right-click still opens the menus.
    - **Select (E):** what the playlist always did: select, move, trim, fades, Ctrl+drag copies.
    - **Pencil (P):** click empty grid to place a copy of the last clip you clicked (the brush) at the snapped spot; drag right to set its length. Clicking a clip picks it as the brush.
    - **Paint (B):** drag along a track to paint copies of the brush back to back (taken slots are skipped).
    - **Slice (C):** click a clip to cut it on the grid line under the mouse (a dashed line shows where); drag down to cut several tracks at once. Alt = no snap.
    - **Delete (D):** click a clip, or drag over clips, to delete them.
    - **Mute (T):** click a clip to mute / unmute it; drag to do the same to several.
    - **Slip (S):** drag inside a clip to slide the audio inside it; the clip itself stays put.
    - **Zoom (Z):** click to zoom in around that spot, right-click to zoom out.
  - **Playback:** **Space** plays and stops. STOP goes back to where you started; press it again to go to the start.
  - The playlist plays through the SOUNDS strip, so it follows the SOUNDS routing (A1 + B1 by default: you and Discord hear it).
  - Clips stream from disk; whole songs are never loaded into memory.
- **REC:** arm it, then press PLAY. Your mic (with its FX) is recorded to `Documents\VoxDeck\Recordings`, and the take lands on a free track in the playlist.
- **PAT / SONG:** SONG plays the whole arrangement. PAT loops the loop region (or the first 4 bars).
- **CHANNEL RACK (F6):** your sounds as FL channel rows: green mute LED, pan knob, volume knob, insert tag (FX = goes through the Sounds FX insert, -- = this pad is set to Bypass Sounds FX), and the channel button.
  - Click the channel button to play the sound, right-click it for its menu, and drag it to the playlist.
  - **PADS** switches back to the big pad grid.
- **FX (right):** the mixer inserts, MIC or SOUNDS, as an FL-style slot list: on/off LED, name, mix, EDIT, and move up/down.
  - **SOUNDS is one insert on the whole SOUNDS strip**, like an FL mixer track: every pad, the channel rack, the playlist and the Play Area go through it (Play Area previews don't). A pad can opt out via right-click > *Bypass Sounds FX*. Older sessions load with everything going through it.
  - The **INSERT ON** key switches the insert off (everything passes dry). The status line says whether it's doing anything (*ON - 3 of 8 active*, *ON - no slot switched on*, *OFF - passes dry*), with IN / OUT meters.
  - Slots that add delay show it, e.g. *Pro-DS · 15 ms*.
- Layout (view, panels, rack/pads, zoom) is saved with the session.

## Latency

- **Driver and buffer:** both are in **HARDWARE OUT**.
  - New sessions default to **Windows Audio (Low Latency Mode)**.
  - Pick **BUFFER** 128/256 if your device allows smaller buffers. Go one step up if you hear crackles.
- **ASIO:** DRIVER > ASIO > *AudioBox ASIO Driver*. The interface's own driver then carries the mic in **and A1 out** (outputs 1-2), so what you monitor is as short as the driver allows. B1 / B2 / A2 / AUX are bridged over WASAPI.
  - Not yet tested live on the AudioBox: it couldn't be opened while VoxDeck was running on it.
- **Bridges:** the bridges between devices (A1 in WASAPI mode, B1 in ASIO mode, the APP captures) now start small and only grow if they run dry. They shrink back after 8 s without a dropout, and a PI controller keeps the fill on target.
- **Readout:** HARDWARE OUT shows *Mic > B1*, *Mic > A1* and *FX* (plugin lookahead) in ms.
- **Measured** with `--latencytest` (click → device → loopback capture back into VoxDeck, on a silent virtual device):

| path | before | after |
|------|--------|-------|
| B1 (main device out) | 67.3 ms | 56.4 ms |
| A1 (bridged out)     | 105.0 ms | 78.7 ms |
| bridge target        | 30.3 ms | 22.0 ms |

  These numbers include the loopback capture's own buffering, so the real output paths are shorter. That test device only offers 10 ms periods; on a device that supports smaller periods, Low Latency Mode with a 128-sample buffer cuts more.
- **Your FX chain:** codec (65 ms, off), Pro-DS (15 ms lookahead) and Auto-Tune Pro (61 ms, off) are the ones that add delay. Turning Pro-DS lookahead off in the plugin saves 15 ms.

ASIO uses the Steinberg ASIO SDK 2.3.4 (`libs/asiosdk`, headers only). It is dual-licensed under the Steinberg ASIO licence or **GPLv3** (see `libs/asiosdk/common/LICENSE.txt`). VoxDeck itself is licensed under the GNU AGPL v3 (`LICENSE`), which can be combined with these GPLv3 parts. JUCE itself is AGPLv3 / commercial. VX Denoise uses RNNoise 0.2 (Xiph.Org, BSD 3-Clause, `libs/rnnoise/COPYING`), built from source as a static library. The stem separator uses ONNX Runtime 1.30.0 (Microsoft, MIT, `libs/onnxruntime/LICENSE` and `ThirdPartyNotices.txt`, shipped as its signed DLLs) and downloads the HT-Demucs model (Meta AI Research, MIT; the ONNX export by StemSplitio, MIT) only when you agree.
## Workspace (playlist + channel rack + Play Area together)

- The **Playlist** stays in the middle. The **Channel Rack** docks beside it (drag the grip to resize). The **Play Area** is a drawer that slides up from the bottom (also resizable).
- **Rearrange it from the panels' own header keys:** the playlist's rack key shows / hides the rack beside it and its × hides the playlist (the rack then has the room); the rack's ⇄ swaps it to the other side, ▤ stacks it below / above the playlist (or back beside it), and × hides it. With both hidden the Play Area takes the middle. ARRANGE (F5) / BOARD (F6) always bring them back, and the arrangement is saved with the session. Stacking needs some height: on a short window the rack stays beside the playlist until there's room.
- **F5 / F6 / F7** (or the PLAYLIST / CHANNEL RACK / PLAY AREA keys) switch each pane on and off. The layout is saved with the session.
- **Drag and drop between them.** Each target lights up and shows a drag ghost.
  - Browser files go to any of the three.
  - Rack channels go to the playlist or the Play Area.
  - Drag a playlist clip out of the playlist to load it into the Play Area, or to make it a rack channel.
  - The Play Area's ⋮⋮ handle drags the rendered result to the playlist or the rack.
- **Sends:**
  - Play Area: **ADD TO PLAYLIST** renders the sound and puts it at the playhead.
  - When the Play Area sound came from a playlist clip, that key becomes **SEND BACK ▾**: *Replace the clip* or *Add as a new clip*.
  - Rack row right-click: *Add to the playlist at the playhead*, *Open in Play Area*, *Show in Explorer*.
  - Playlist clip menu: *Open in Play Area*, *Add to the Channel Rack*.
- **Selection link:** selecting a rack channel outlines its clips in the playlist (amber dashes), and selecting a clip lights its channel in the rack.
  - With **FOLLOW RACK** on (or nothing loaded), the Play Area loads the selected channel, so the typing keyboard plays it, FL style.

## Recording

- Everything you record lands in **Documents\VoxDeck\Recordings**, in the format chosen in Sound settings:
  - toolbar REC takes;
  - Play Area REC MIC / REC APPS / GRAB;
  - SAVE AS PAD, and Play Area edits.
- The Browser's **Recordings** folder lists them newest first with a tag (MIC, APPS, PAD, EDIT, SOUNDS, MIX, B1, PLAY). It also includes the older Play Area saves in Documents\VoxDeck\Lab.
- Open folders refresh by themselves. Right-click a file or folder for **Show in Explorer**.
- **Click** a file to preview it (only you hear it). **Click it again**, or press **Space**, to stop. Space stops a preview before it touches the playlist.
- **Drag a file out of VoxDeck** onto Discord, a browser upload, Explorer or the desktop: it's copied there (the recording stays in Recordings). Pads and playlist clips drag out as their sound files too.
- **Crop:** right-click a file > *Crop...*. Drag the handles (or across the wave), double-click for everything, **PLAY** or Space to hear just the selection.
  - **SAVE AS NEW** writes `<name> (crop)` next to the original, in the same format (mp3 / m4a are written in your recording format).
  - **REPLACE ORIGINAL** swaps the crop in and moves the original to the Recycle Bin. It's off for a file a pad or the playlist uses, and on network, USB and CD drives (they have no Recycle Bin). If the new name is already taken (cropping `song.mp3` to FLAC next to a `song.flac`), the crop keeps its `(crop)` name.
  - Each cut gets a 5 ms fade, so it doesn't click.
- **REC:** right-click it to pick what it records: Mic (with FX) / Sounds / Mic + Sounds / Everything Discord hears (B1) / Play Area performance.
  - It blinks while armed. While recording, the SONG POS display turns into a red **REC m:ss** clock.
- **Metronome:** sample-accurate clicks on A1 only, with an accented downbeat. Right-click METRO to set:
  - the sound (Classic click, Woodblock, Hi-hat, Beep);
  - the volume, and whether the downbeat is accented;
  - **Count-in 1 bar** when recording, and **Only while recording**.
  - The key blinks in time.

## Stem separator

Splits a song into **drums, bass, other and vocals** (plus an **instrumental** = drums + bass + other) with HT-Demucs, an AI model by Meta AI Research (MIT licence), running on ONNX Runtime on your own PC.

- **Playlist:** right-click a clip > *Separate stems...*. When it's done, tick the stems you want and click *Put n stems on the playlist*: they go on new tracks right under the clip, lined up with it (same start, length, offset, pitch, fades, gain), and the original clip is muted. Ctrl+Z undoes it in one step. *Just save* keeps the files without touching the playlist.
- **Browser:** right-click an audio file > *Separate stems...*. The stems are saved, the Recordings folder refreshes and a toast tells you where. Untick the ones you don't want and click *Keep* (unticked files go to the Recycle Bin).
- Files: **Documents\VoxDeck\Recordings\Stems\\<song>\\**, 44.1 kHz stereo, in your recording format (Sound settings). A song you already separated (same file, size and date) opens instantly from there.
- The panel shows the progress, the time left and **CANCEL** (it stops even in the middle of a part and leaves nothing behind). One separation at a time; closing the panel cancels it.
- **The model isn't included.** The first time, VoxDeck asks: *Download the stem separation model (166 MB) from huggingface.co/StemSplitio/htdemucs-onnx?* Nothing is downloaded unless you click DOWNLOAD. It comes over HTTPS into a `.part` file, its SHA-256 is checked, and only then is it kept in `%APPDATA%\VoxDeck\models\htdemucs_fp16weights.onnx`. Your songs never leave the PC.
- **Two speeds**, picked in the panel before it starts:
  - **Gentle - live-safe** (the default, and again every time VoxDeck starts): 2 inference threads in Windows background mode (lowest CPU, disk and memory priority). Use it while you're on Discord.
  - **Fast - when not live:** half your logical cores (up to 4) at below-normal priority. Even then the big matrix maths competes with the audio engine for memory bandwidth and cache, so a busy live chain can go over its time budget now and then.
  - Inference threads sleep instead of spin-waiting. `--selftest stems` measures both against a simulated audio callback.
- **Memory:** the first separation prepares the model once (a few seconds, about 4.6 GB of RAM at the peak) and keeps the result next to it (`htdemucs_fp16weights.ort-1.30.0.opt.onnx`, ~345 MB). After that a separation loads in under a second and uses about 2.5 GB while it runs.
- WAV, FLAC, MP3 and OGG; any sample rate (resampled to 44.1 kHz); mono goes to both sides; songs up to 30 minutes.
- ONNX Runtime 1.30.0 (Microsoft, MIT) is in `libs/onnxruntime` and `onnxruntime.dll` + `onnxruntime_providers_shared.dll` sit next to VoxDeck.exe. The DLL is delay-loaded and loaded by full path from VoxDeck's folder (Windows has an older one of its own in System32), so VoxDeck still starts without it: *Separate stems...* then says it's unavailable.

## Latency

- **What you hear on A1** (MIC strip > click the device name > *What you hear on A1*):
  - *Full FX chain*.
  - *Zero-latency FX*: the default for new setups. Your monitor skips every slot from the first one that adds lookahead.
  - *Dry*.
  - Discord / games (B1 / B2) always get the full chain.
  - Each choice shows its delay in ms.
- **LOW LAT** (FX panel): switches off lookahead / oversampling on plugins that expose it (e.g. FabFilter Pro-DS / Pro-C / Pro-L). It keeps the original settings and puts them back when switched off. The status line shows the FX delay before -> after.
- **Latency readout** (HARDWARE OUT): green under 10 ms, teal under 20, amber under 30, red above.
  - Hover it to see what costs the most.
  - Click it for one-click fixes: zero-latency monitor, LOW LAT, find the lowest safe buffer, measure the real latency, Gaming / safe.
- **Find the lowest safe buffer** (also under BUFFER): runs your device at each size for ~8 s under a CPU load, with B1 / B2 muted. It then picks the lowest clean size plus one step of headroom.
- **Measure real latency:** with a cable from output 1 to input 1, five clicks go out on A1 and are timed coming back. Only you hear them; B1 / B2 stay silent.
- **88.2 / 96 kHz** (Sound settings): half the delay per buffer, at about twice the CPU.
- **Memory:** switched-off plugins are unloaded and keep their settings. They load again when you switch them on.
- **Saving:** only when something changed, about 3 s after the last change, written on a background thread.
## No pops while gaming

- **Real-time threads:**
  - Every audio thread registers with Windows MMCSS ("Pro Audio"): critical for the callbacks, high for the app-audio capture.
  - The app runs at above-normal priority.
  - App-audio capture is event-driven.
- **Real-time safety:** the audio path doesn't allocate, and never waits on a lock the UI could be holding.
- **Bridges between devices:**
  - They keep at least two blocks in hand.
  - After a dropout they stay deeper for a minute.
  - A dropout fades out and back in (a soft dip, not a click).
- **Toolbar readout:** shows **XRUN n** (device xruns plus bridge underruns); hover it for a per-device list.
- **BUFFER > Gaming / safe:** trades a little delay for headroom.
  - Stress test, 16 cores burning, 15 s: default settings went from 11 dropouts / 63 clicks to 4 dropouts / 0 clicks; Gaming / safe had 0 dropouts.
- **FX slots:** a slot that takes too much of the audio block's time gets an amber (>35%) or red (>70%) LED.
- **When another app is in front:** VoxDeck's UI drops to 10 fps and skips the spectrum, pad visualizers and animations.
- **Test it:** `VoxDeck.exe --stresstest "Speakers (Steam Streaming Speakers)" "<log>" [--seconds N] [--safe] [--asio 256|512] [--no-ui] [--no-rt]`.
  - `--asio N` simulates the ASIO main callback at N samples, with your FL mic chain and pads loaded, B1/B2 bridged, and the pad grid + spectrum painting at 60 fps.
  - `--no-rt` turns the thread priorities off, for comparison.
- **Results** (16 cores burning, 15-20 s):

  | Setup | Missed ASIO deadlines | Dropouts | Clicks |
  |---|---|---|---|
  | ASIO 256, priorities off | 419 | 468 | 41 |
  | ASIO 256 now | 0 (worst block 2.8 ms of 5.3) | 0 | 0 |
  | ASIO 512 now | 0 | 0 | 0 |
- **HARDWARE OUT** shows a **DROPOUTS** line per source: ASIO (the interface / processing), A1, B1, B2, APPS. So you can tell interface pops from bridge underruns.
## Voice presets, metronome and meters

- **VOICE** on the MIC strip: built-in presets **Studio, Radio, Phone, Robot, Demon, Chipmunk** (EQ, compressor, drive, bit-crush, ring-mod, pitch). They're added as one slot at the end of the MIC chain, where you can EDIT or bypass them. **Off** bypasses it.
- **TAP** sets the tempo from your taps. **METRO** clicks on every beat while the playlist plays, on A1 only (Discord never hears it).
- **B1 spectrum + loudness** (HARDWARE OUT panel): a VFD-style analyser of what Discord hears, plus short-term **LUFS** (K-weighted, 3 s) and momentary loudness. Aim for around -16 LUFS for voice chat.

## QUICK FX (one-tap effects on your voice)

The **QUICK FX** key in HARDWARE OUT (next to CLIP and SCENES) opens five big keys you can switch on mid-call, each with one AMOUNT:

| Key | What it does | AMOUNT |
|---|---|---|
| **ECHO** | a 300 ms echo | how loud the repeats are and how many (feedback 20-65 %) |
| **REVERB** | reverb, from a small room to a big hall | RT60 about 0.4 s .. 3.9 s |
| **PITCH** | pitch shift, -12 .. +12 semitones (quick picks -12 / -5 / +5 / +12) | semitones. Adds 12 ms of delay (22 ms for -2 st and lower) |
| **PAN** | moves your voice left / right (quick picks L / C / R) | -100 % left .. +100 % right (constant-power: the hard side is +3 dB) |
| **BEHIND** | sounds like you're behind the listener / further away: duller highs, rear-ear notches, a little room that differs left / right, a bit quieter | near .. far |

- They run on the MIC strip right after the mic FX chain and before the MIC fader, so **everyone** hears them: Discord (B1), the game mic (B2), recordings, CLIP THAT, and you in your headphones.
- Switching an effect, or moving its AMOUNT, never clicks (40 ms crossfades); ECHO and REVERB tails ring out after you switch them off. With everything off, the mic signal is untouched (bit-identical).
- **Stereo:** PAN and BEHIND are stereo all the way to B1 (VB-CABLE is 2-channel). Friends hear you move / come from behind when their Discord and headphones are stereo; on a mono speaker you just sound a little quieter / duller.
- **ALL OFF** switches them all off. Each key (and ALL OFF) can have a **global hotkey** that works in games (KEY next to it). They're in the action list too: MIDI learn (right-click a key), the local API and the Stream Deck plugin (**Quick FX** action) can switch them (`mic.quick.echo` ... `mic.quick.behind`, `mic.quick.<fx>.amount`, `mic.quick.alloff`).
- A small amber **QFX** light on the MIC strip shows when any is on (click it for the panel).
- Saved with the session and part of **scenes**. Mic presets never change them.
- `VoxDeck.exe --selftest quickfx <log>` measures all of it through the real mixer (timing, decay, RT60, pitch accuracy, pan levels, behind's spectrum and mono sum, no clicks, CPU).

## Sound settings

Open them with **SOUND** in the HARDWARE OUT panel or from the main menu. Everything starts off, so nothing changes until you switch it on. Changes are live and saved in the session.

- **Mic input (before the FX chain):** rumble filter (80 Hz, 12 dB/oct), DC blocker, polarity flip, and a noise gate with a threshold.
- **Each output bus (A1 / A2 / B1 / B2):**
  - 3-band tone: low shelf at 100 Hz, mid at 1 kHz, high shelf at 8 kHz (±12 dB).
  - Balance, and a mono sum.
  - Headphone **crossfeed** (light / strong).
  - **Limiter:** a lookahead peak limiter (1.5 ms) with a ceiling, so nothing on that bus goes over it.
  - RESET BUS sets the bus back to flat.
- **Quality:**
  - Sample rate: 44.1 / 48 / 88.2 / 96 kHz. 48 kHz matches Discord.
  - Playlist resampling: standard (Lagrange) or high quality (windowed sinc).
  - Recording format: WAV 16 / 24 / 32-bit float, or FLAC 24.
- Inside, the mixer runs in 32-bit float.

## Accessibility (hearing in one ear)

Main menu > **Accessibility...** moves everything you hear (A1 / A2, your headphones) to one ear. What Discord and games hear (B1 / B2) isn't changed. It's off by default; changes are live and saved in the session.

- **Hear everything in:** Both ears (normal), Both ears mono (left and right mixed together), Left ear only, or Right ear only. In one-ear mode, that ear gets the whole mix in mono, including sound that was panned to the other side, and the other ear is silent.
- **Balance (fine):** leans between your ears in the two both-ears modes. As it leans, it also folds the stereo in, so nothing panned to the quieter side is lost. All the way to one side is the same as that ear only.
- It works after each bus's fader and Sound settings, glides in over about 15 ms (no clicks), and is never louder than the original.
- Only sound that plays through VoxDeck's A1 / A2 moves. An app that plays straight to your headphones without going through VoxDeck isn't changed. For that, turn on Windows' own mono audio (Settings > Accessibility or Ease of Access > Audio).

## Window

- VoxDeck draws its own frame in the same style: a brushed title bar with the logo, and square keys for **to tray**, **minimise**, **maximise / restore** and **close**.
  - Double-click the title bar to maximise or restore.
  - Drag it to move the window, and resize from any edge or corner (minimum 1180 x 720).
  - Windows still does the hit-testing, so Aero Snap, Win+arrows and maximise-to-work-area keep working on every monitor.
- Minimise goes to the taskbar. The ⤓ key hides to the system tray instead, and Menu > **Minimise to tray** makes minimise do that.
- Plugin windows, Sound / clip / audio settings and dialogs use the same frame.
- The toolbar readout shows the audio **CPU** load and VoxDeck's **RAM** (private bytes), updated about twice a second. It pauses while minimised.

## Intro and animations

- A short intro (about 2 s) powers the logo on: the emblem's LED bars sweep up and the tile lights, the wordmark arrives letter by letter with a chrome shine, and a VU bar shows the real loading steps. Click or press any key to skip it. It only covers the window while sessions, plugins and devices load: audio starts right away.
- Menu > **Intro tick sound** adds a very quiet power-on tick (off by default; A1 only, never Discord).
- It never shows with `--minimized`.
- Menu > **Show intro on startup** turns it off.
- Panels fade in when you switch views or unfold the mixer, buttons and hover glows ease in and out, playing pads breathe, and the playhead runs at 60 fps while playing. Menu > **Reduce animations** turns all of that off.

## Any audio interface

VoxDeck isn't tied to one interface (AudioBox, Apollo, Focusrite, RME, MOTU...):

- **Mic on any input:** click the MIC strip's source > Mic channel. Pick any input channel, or a pair, by the driver's own names: an Apollo shows Mic/Line 1-8, virtual inputs, S/PDIF, ADAT.
  - Mono inputs are doubled to both sides; stereo mics are allowed.
  - **Only heard in one ear?** The key next to the MIC strip's MUTE shows MONO, ST (stereo) or L+R (both inputs summed); click it to switch. Most mics are mono: a single mic in stereo (an AudioBox Go's input 2 is the instrument jack) comes out on the left only, so the key turns red (L ONLY / R ONLY) after a few seconds of talking, and its menu's Fix switches to Mono.
  - The choice is kept by name, so it survives the driver renumbering its channels. When a name doesn't exist on another interface, the nearest channel is used.
- **ASIO A1 on any output pair:** click A1 in HARDWARE OUT. You can pick the monitor outs, the HP1 / HP2 virtual outs, outputs 3-4...
- **Drivers that decide for themselves:** many drivers fix the buffer or the sample rate in their own panel (UA Console, Focusrite Control...). VoxDeck then:
  - shows the real values with "set by driver";
  - offers BUFFER > Open the driver's control panel;
  - follows the driver live when it restarts or changes rate. A toast says what changed, and the bridges keep running.
- **Unplugged:** if the interface disappears, VoxDeck keeps running silent, says so, and reconnects when the interface comes back. It never falls back to some other device on its own, which might be a virtual cable to Discord.
- **Latency:** if a driver doesn't report its latency (or reports nonsense), the readout says "estimated". MEASURE gives the real number.
- **Any rate:** 44.1 / 48 / 88.2 / 96 / 192 kHz all work. Bridges to 48 kHz Windows devices low-pass first, so nothing above the band folds back.
- **UAD plugins** load like any VST3 when the UA software is running. If one fails (no UAD device, no licence, plugin moved), the slot says why in plain words.

## Safety and comfort

- **PANIC:** F12 or Pause inside VoxDeck (or a global key you pick in Settings) stops the playlist, every sound and preview, and mutes the mic.
- **Push-to-talk / push-to-mute:** pick a key in Settings and hold it, even inside a game. With push-to-talk set, the mic is silent until you hold the key. The mic key in HARDWARE OUT shows ON AIR or OFF AIR.
- **AUTO-DUCK** (the DUCK key in HARDWARE OUT): while you talk, the strips you pick (music, game, Discord...) drop by the depth you set. You set the threshold, attack and release, and a meter shows the reduction. The key shows the reduction live.
- **Talking while muted:** if the mic strip, B1 or push-to-talk is closed and you talk for more than 0.4 s, you get a toast and the MIC key pulses red (at most one toast every 20 s). Optional soft tone on A1 only: MIC strip menu > Mic safety.
- **Level coach:** a pill above the toast says when your mic clips (input or after the FX chain, -0.3 dBFS) or when you've been too quiet on Discord (B1 under -30 LUFS while you talk), with a one-click fix. Each hint shows at most once a minute.
- **AUTO-LEVEL** (MIC strip menu): a slow, transparent leveler on the mic's send to B1 toward -16 LUFS, at most +-9 dB, only while you speak. Off by default. A1 (what you hear) is untouched.
- **Clip That:** the CLIP key in HARDWARE OUT (or Ctrl+Shift+C anywhere, even in a game) saves the last 30 / 60 / 120 s of what you and your friends hear (B1 + the strip named DISCORD) as one stereo file, "Clip <date time>", in Recordings (CLIP badge in the Browser). Right-click CLIP for length, friends strip, stems, hotkey and the memory it uses (fixed, 46 MB for 60 s at 48 kHz).
- **Scenes:** the SCENES key saves the mixer (all faders and bus keys, mutes, monitor mode, AUTO-DUCK, mic voice preset / chain on-off, AUTO-LEVEL, soundboard group) and recalls it with a crossfade and optional per-scene hotkey. Starters: Gaming, Streaming, Music session. Stored in session.xml and in a .voxdeck export.
- **Pad loudness normalize** (NORMALIZE in the pad rack): pads are analysed once in the background (LUFS + true peak, cached by path / size / date) and get a gain to the target (-18 LUFS by default) on top of their own volume, never past -1 dBTP. Right-click a pad > Exclude from normalize; the tooltip shows its LUFS.
- **Keyboard shortcuts:** press **?** or **F1** for the overlay.
- **Toasts:** anything that just happened (saved, exported, panic) shows once at the bottom centre.
- **Tips & hints (Menu > Tips & hints...):**
  - Every tip, hint, coaching line and toast can be switched off.
  - There's a master switch, plus a switch per category: Tour & first-run, Mic coaching, Mic safety, Plugin notices, Routing warnings, Toasts and Hover tooltips. Hover tooltips also have a delay setting.
  - Each tip has its own HIDE THIS (don't show again) and a TIPS... link to its category. Reset dismissed tips brings them all back.
  - The safety warnings (talking while muted, feedback loops, a lost interface) stay on unless you switch them off themselves, and the page says so in red when they're off.
  - Switching a tip off never switches its feature off.
- **Safe mode:** hold **Shift** while VoxDeck starts (or run it with `--safe`). Plugins that were on stay unloaded, but they're still saved as on. Switch one on to load it.
- **Crash recovery:**
  - If VoxDeck didn't close properly, it tells you at the next start; your setup is the last autosave.
  - If it stopped while loading, it starts in safe mode once so a broken plugin can't loop.
  - If ``session.xml`` is damaged, the last good copy (``session.bak.xml``, at most a minute old) is loaded instead.
- **Export / import settings:** Menu > Export settings... writes everything (devices, mixer, pads, plugins with their states, layout, hotkeys) to a ``.voxdeck`` file. Import puts it back. Your current setup is kept as ``session.before-import.xml`` first.

## Storage (disk space)

VoxDeck keeps its disk use small and bounded:

- **Recordings are FLAC 24-bit by default.** That's lossless, about 3 MB a minute for your mic. Mono sources (your mic) are written mono.
  - Sound settings > Recording format also offers WAV 24-bit (about 8 MB a minute mono) and OGG Vorbis (about 0.3 MB a minute).
  - The format applies to REC takes, pad recordings, Play Area renders and CLIP THAT.
- **CLIP THAT lives in RAM only**, in 16-bit:
  - 30 s takes about 12 MB, 60 s about 23 MB, 120 s about 45 MB (with your Discord friends).
  - Nothing touches the disk until you press CLIP.
- **Runaway recording protection:**
  - A take stops after 2 hours, or after 10 minutes of silence (Settings > Storage changes both).
  - Under 5 GB free you get a warning; under 1 GB the take stops and its file is finished properly.
- **Plugin data:** big plugin data (FL's Edison keeps its recording: 2.9 MB) lives compressed in `%APPDATA%\VoxDeck\blobs` and is stored only once. `session.xml` just points at it, and the session stays around 150 KB. Data nothing uses any more is removed.
- **Menu > Storage...** shows what VoxDeck uses per category:
  - recordings, clips, Play Area renders, pad recordings;
  - plugin data, crash dumps, logs / backups, temp.
- **Open folder and clean up:**
  - Each category has OPEN FOLDER and CLEAN UP....
  - Clean-up only moves what you tick to the Recycle Bin. Recordings are never deleted for you.
- **Keep Recordings under X GB** is OFF by default. When on, it moves the oldest takes to the Recycle Bin, but never starred ones or ones a pad / the playlist uses.
- **Housekeeping:**
  - the newest 5 crash dumps;
  - the newest 10 `session.before-*.xml` backups;
  - logs rotated at 5 MB;
  - VoxDeck's temp scratch cleared when it closes.

## Bug report / diagnostics

Main menu > **Bug report / diagnostics...** shows everything VoxDeck knows about your setup on one page:
- version and PC, the audio driver and buffer, latency and dropouts;
- where every bus goes and every strip's routing and source, plus the **ROUTING CHECK** (the same problems HARDWARE OUT shows);
- every playback and recording device Windows has, and which app is playing to which device;
- every saved setting (the session, with plugin data shortened to its size).

**COPY ALL** puts it on the clipboard, **SAVE TO DESKTOP** writes a .txt file, and **REPORT ON GITHUB** opens the issues page. Your Windows user name is replaced with `%USERPROFILE%` in paths. Device and app names are included.

## Crashes
If VoxDeck ever crashes, it writes a minidump plus a short note (the reason and the stack) to `%APPDATA%\VoxDeck\crashes\`. Send those files along with a bug report.

## Files
- Session (devices, APP strips, routing, plugin states, pads, hotkeys): `%APPDATA%\VoxDeck\session.xml`, saved automatically. Sessions from older versions still load; the old DESKTOP strip becomes APP 3.
- Re-import any time with **IMPORT FL PROJECT** (everything / chains only / sounds only).

## Build

`build.bat` (needs VS Build Tools 2022, already installed). It builds in place and copies `VoxDeck.exe` to this folder. Close VoxDeck first, or the copy is skipped; the fresh build is always in `build\VoxDeck_artefacts\Release`.
If the project ever sits in a very long folder path, it builds through a short junction at `%LOCALAPPDATA%\VoxDeckSrc` instead, because MSVC fails on long paths.
JUCE 8.0.4 is in `libs/JUCE`. VST2 hosting uses the FST headers in `libs/FST`, patched so the speaker and event arrays match the SDK layout.

Icons: `VoxDeck.exe --make-icons "<project folder>"` renders the vector logo to `Resources\icon-*.png` (used for the exe icon via `ICON_BIG` / `ICON_SMALL`) and `installer\VoxDeck.ico` (16-256 px).

Test modes: `VoxDeck.exe --selftest "<flp>" "<log>"`, `--loadtest "<plugin>" "<log>"`, `--devtest "<output>|<mic>" "<log>"`, `--snapshot "<png>" [--view mix|board|arrange|fx|pads|playarea] [--mixer folded] [--demo] [--play-area] [--clip-window] [--size 1180x720] [--skin classic] [--scale 1.5] [--shortcuts] [--toast] [--about]` (snapshots open no audio devices at all), `--menutest "<log>" [N]` (every menu and dropdown opened and closed N times), `--uifuzz "<log>" [seconds] [seed]` (random but valid UI actions, checking for crashes and memory growth; Debug builds log JUCE assertions next to the log), `--crashtest av|param|abort|terminate "<folder>"` (proves the crash dumps work), `--snapshot-splash "<png>" [--at 1.3]`, `--snapshot-frame "<png>" [--size WxH | --workarea]`, `--animtest "<log>"`, `--selftest vx "<log>"` (VX effects DSP tests), `--selftest vxsnap "<folder>"` (every VX editor at two sizes, plus the plugin manager), `--selftest plugins "<log>"` (the scanner, with a crashing and a hanging fake), `--selftest micpresets "<folder>"` (the mic starter quality gate: response plots, loudness, true peak, gain reduction, expander, calibration, compare), `--latencytest "<output>[|<capture input>]" "<log>" [--type "<driver>"] [--buffer N]`, `--selftest stems "<log>"` (stem separator: runtime, model hash, resampler, separation quality on a mix with known sources, speed, RAM, a simulated audio callback while it runs, the 48 kHz file job, cache, cancel; the model comes from `VOXDECK_STEMS_MODEL` or the local copy, never downloaded), `--selftest stems-runtime "<log>"` (just the ONNX Runtime loading), `--snapshot "<png>" --stems-panel` (the stem panel in each state, `<png>-stems-0..5.png`). Test modes can run next to a normal running copy.

## Look

Two skins (Menu > Appearance), switchable live:

- **Studio:** graphite hardware, described below.
- **Classic:** a Voicemeeter-style blue-grey mixer with denser strips and titled section frames, plus an FL-style grey-blue workspace with flat keys. Only the neutrals change: the LED colours mean the same in both.

The Studio look is a classic 2009-era studio rack (think FL 9, Voicemeeter, NI hardware panels), drawn from scratch:

- **Surfaces:** brushed-graphite title bar and toolbar, anodised panels with fine grain, bevels, inset wells, and screws on the big panels.
- **Keys, not pills:** rectangular hardware keys with a 2.5 px corner, a 1 px dark edge, a bevel and a pressed-in state.
  - Lit keys glow from inside with a backlit legend (A / B routing keys, MUTE in red, LOOP, SONG); the key doesn't turn into a solid colour.
  - Transport and PAT / SONG are joined key groups that share their borders.
  - View and insert selectors are flat tabs with a lit underline.
- **Controls:** machined knurled knobs with tick scales, fader caps with grip lines, and LED meters with peak hold and a clip LED.
- **Displays:** VFD / LCD readouts drawn as seven-segment digits with dim ghost segments.
- **Pads:** hardware drum pads, original art. Each is a rubber pad in a recess, backlit in its colour, with a strip for the hotkey and mode.
  - Idle pads show a mini waveform, read once in the background.
  - Playing pads show 16 live LED bars of their own output and a progress sweep, plus a backlight flash when they start.
  - Channel Rack rows get a small level meter beside the channel button.
- **Fonts:** all Windows system fonts, so nothing is bundled or downloaded.
  - **Tahoma** for UI text, falling back to Segoe UI.
  - **Bahnschrift** (Windows 10+) for titles, strip / bus names, section legends and the wordmark, with spaced small caps for panel legends. Older Windows falls back to Tahoma bold.
  - LCD numbers use the built-in seven-segment renderer.
- **Palette:** graphite, teal (A buses, VOX) and amber (B buses, peaks).
- **Logo:** a glossy gunmetal tile with a recessed glass screen, where LED meter bars hanging from a chrome bridge draw a "V". The wordmark is lit-teal **VOX** and chrome **DECK**.
  - It's all vector, used in the title bar, splash, About box, tray and window / taskbar icon.
  - Small sizes switch to a bold V so it still reads at 16 px.
- **Layout:** labels shorten instead of clipping at 1180 x 720. The Play Area keys share the row, and the effect presets fold into a PRESETS menu when there's no room.

Textures are cached, and animations only run while something is moving. Shared styling lives in `Source/Style.h/.cpp` and the animator in `Source/Anim.h/.cpp`. The controls and window frame are in `VoxLookAndFeel` (MainComponent.cpp).