VOXDECK - quick guide
=====================

VoxDeck is one app that does what Voicemeeter + an FL Studio mic preset do:
a mixer with buses, an effect chain on your mic, a soundboard and a playlist.

START HERE
- The first time VoxDeck starts, its SETUP WIZARD walks you through your mic,
  headphones, the Discord mic, your app channels and the look. A short guided
  tour follows. Run them again: Menu > Run setup again / Help > Take the tour.
- The full reference is VoxDeck-Setup-Guide.html (Start menu: VoxDeck Setup
  Guide).

WHAT YOU NEED
- VB-CABLE (free) is your Discord mic. The wizard can download it from
  vb-audio.com for you (it asks first); VoxDeck never bundles it.
- Voicemeeter is NOT needed: the APP channels capture programs (Spotify, a
  game, Discord, "everything else") straight from Windows. Don't run
  Voicemeeter next to VoxDeck.
- Steam (optional): "Steam Streaming Microphone" becomes your clean game mic.

HOW IT ROUTES (like Voicemeeter)
- Strips: MIC, AUX IN, three APP channels, SOUNDS (soundboard + playlist).
- Buses: A1/A2 = what you hear. B1 = Discord mic (CABLE). B2 = game/Chrome mic.
- Light A1/A2/B1/B2 on a strip to send it there. Example: light B1 on the game's
  strip to share game audio into Discord. Never put DISCORD on B1, or your
  friends hear themselves.
- Modes along the top: MIX (F9), BOARD (F6), ARRANGE (F5), FX (F8). Press ? for
  every shortcut.

ANY AUDIO INTERFACE
- Apollo, Focusrite, RME...: pick the mic input by name (MIC strip > Mic
  channel), the headphone pair for A1 (click A1, ASIO), and if the interface
  sets its own buffer, BUFFER opens its control panel.

MIC EFFECTS
- + VOXDECK FX: VoxDeck's own EQ, compressor, gate, de-esser, limiter,
  denoise, saturation, reverb, echo, voice (pitch/formant), tune and vocoder.
- Mic starter presets for 30 mic models, with CALIBRATE (10 s) and COMPARE.
- QUICK FX (HARDWARE OUT): one tap for ECHO, REVERB, PITCH, PAN or BEHIND on
  your voice, live; everyone hears it. Each can have a hotkey; ALL OFF too.
- + ADD PLUGIN: finds your VST/VST3 plugins. 32-bit ones run through
  VoxDeckBridge32.exe automatically.
- IMPORT FL PROJECT / PRESETS: your FL chain and sounds. FL's own plugins come
  in as "needs FL Studio" slots that keep their settings.

PLAYLIST (ARRANGE, F5)
- Drag songs or sounds onto the tracks. Click or drag the ruler to move the
  playhead; Shift+drag the ruler to loop a part (double-click: loop the song).
- Tools (top of the playlist): Select E, Pencil P, Paint B, Slice C, Delete D,
  Mute T, Slip S, Zoom Z. Ctrl+Z undoes any of them.
- Hide / swap / stack the playlist and the channel rack with the small keys in
  their headers.
- MASHUP: select 2 clips, right-click > Mashup these 2. It finds each song's BPM
  (or type your own), stretches both to one tempo and lines up the beats.
- STEMS: right-click a clip or a song in the browser > Separate stems. Splits it
  into drums, bass, other and vocals on your PC (an AI model, downloaded once
  after you agree; the first split takes a moment and a lot of RAM).

HEARING YOURSELF
- Your headphones hear your mic through the whole effect chain, like Discord.
- The YOU bar on the MIC strip sets how loud YOU hear yourself; Discord and the
  game don't change.
- Plugins that add delay (lookahead) also add that delay to what you hear. LOW
  LAT switches lookahead off where a plugin allows it.

MORE
- CLIP (Ctrl+Shift+C): saves the last 30/60/120 s of you + your friends.
- SCENES: whole-mixer snapshots. DUCK: music gets quieter while you talk.
- Push-to-talk / push-to-mute / panic keys: Settings. F12 = panic.
- MIDI learn (right-click a control), Stream Deck plugin, local API (127.0.0.1).
- Menu > Tips & hints: switch any tip off.
- Menu > Storage: what VoxDeck uses on disk; clean-up goes to the Recycle Bin.
  Recordings are FLAC by default (about 3 MB a minute for your mic).

UPDATES
- VoxDeck looks for a new version on GitHub (github.com/Cuppaxx/VoxDeck) a little
  after it starts. When there is one: Menu > Update to VoxDeck x.y.z > UPDATE NOW.
  Your settings, sounds and presets stay. Menu > Check for updates on startup
  turns the check off.

GAME / CHROME MIC (Steam Streaming Microphone)
- If your voice sounds slow and deep there: Windows Sound settings > Recording >
  Steam Streaming Microphone > Properties > Advanced > pick "2 channel, 48000 Hz".
  Its two sides must match (Playback > Speakers (Steam Streaming Microphone) is
  2 channel, 48000 Hz). Restart the game / Chrome after changing it.

LOWEST DELAY
- HARDWARE OUT > DRIVER: your interface's ASIO driver, BUFFER 256 (or
  BUFFER > Find the lowest safe buffer). Crackles while gaming: Gaming / safe.

TIPS
- Minimise = goes to the tray (uses almost no CPU).
- Hold Shift while starting VoxDeck for safe mode (plugins held back).
- Windows may show "Windows protected your PC" for the setup file because
  it isn't code-signed: More info > Run anyway.
- Uninstall: Windows Settings > Apps > VoxDeck.

VoxDeck is free software under the GNU AGPL v3
(https://github.com/Cuppaxx/VoxDeck). It is built with JUCE (AGPLv3), the FST VST2 headers (GPLv3), the
Steinberg ASIO SDK (GPLv3) and RNNoise (BSD). Its source code is included next
to the program as VoxDeck-source.zip (see LICENSES.txt inside).
The stem separator runs on Microsoft ONNX Runtime 1.30.0 (MIT: onnxruntime.dll,
onnxruntime-LICENSE.txt, onnxruntime-ThirdPartyNotices.txt). Its HT-Demucs model
(MIT) isn't included: VoxDeck asks before downloading it (166 MB) from
huggingface.co/StemSplitio/htdemucs-onnx into %APPDATA%\VoxDeck\models.
