VOXDECK - quick guide
=====================

VoxDeck is one app that does what Voicemeeter + an FL Studio mic preset do:
a mixer with buses, a VST/VST3 effect chain on your mic, and a soundboard.

WHAT YOU NEED
- VB-CABLE (free, vb-audio.com/Cable). This is your Discord mic.
- Voicemeeter can stay installed. You don't run it anymore, but its virtual
  devices (VoiceMeeter Input / Aux Input / VAIO3 Input) keep working, and
  VoxDeck uses them as its 3 channels: DESKTOP, DISCORD, SPOTIFY.
- Steam (optional): "Steam Streaming Microphone" becomes your clean game mic.

FIRST START
1. Quit Voicemeeter (right-click its tray icon > Exit). Turn off its
   "Run on Windows startup" so it doesn't come back.
2. In VoxDeck click the MIC strip's device name and pick your microphone.
   Pick your headphones/speakers for A1 (top right, HARDWARE OUT).
3. Windows Sound settings: default playback can stay "VoiceMeeter VAIO3
   Input" (or whatever channel your apps used before). Set the default
   recording device to "CABLE Output".
4. Discord: Settings > Voice & Video > Input Device = CABLE Output.
   Turn Noise Suppression and Echo Cancellation off, so your sounds aren't cut.
5. Games / Chrome mic: "Microphone (Steam Streaming Microphone)". It gets your
   voice + sounds but never the game's own audio, so people in game don't
   hear themselves.

HOW IT ROUTES (like Voicemeeter)
- Strips: MIC, AUX IN (hardware) and DESKTOP, DISCORD, SPOTIFY, SOUNDS (virtual).
- Buses: A1/A2 = what you hear. B1 = Discord mic (CABLE). B2 = game/Chrome mic.
- Light A1/A2/B1/B2 on a strip to send it there. Example: light B1 on DESKTOP
  to share game audio into Discord. Never put DISCORD on B1, or your friends
  hear themselves.

MIC EFFECTS
- MIC FX tab: + ADD PLUGIN lists your VST/VST3 plugins. Tick to turn a plugin
  on or off; EDIT opens it (X, Esc or EDIT again closes it).
- IMPORT FL PROJECT pulls the effect chain and every sound out of an FL
  Studio project, with the same plugin settings (you need the same plugins
  installed).

SOUNDBOARD
- Drag audio files in, or + ADD SOUNDS. Left-click plays, right-click for
  hotkey / volume / mode. Hotkeys work while you're in a game.
  Ctrl + mouse wheel on a pad = volume.

FL-STYLE WORKSPACE
- Space = play/stop. F5 Playlist, F6 Channel Rack, F9 folds the mixer,
  Alt+F8 Browser.
- Drag music or sounds from the BROWSER onto the PLAYLIST tracks. It plays to
  your mic like the soundboard. REC + PLAY records your mic onto a track.

LOWEST DELAY
- HARDWARE OUT > DRIVER: pick your audio interface's ASIO driver (if it has
  one) and BUFFER 128. Mic + headphones then run on ASIO; Discord/game mics
  are bridged automatically. Close FL Studio first (ASIO is exclusive).
- If you hear crackles, raise BUFFER to 256.
- The ms readout under HARDWARE OUT shows the actual delay.

TIPS
- Minimise = goes to the tray (uses almost no CPU). Right-click the tray icon
  for mute mic / stop sounds.
- Windows may show "Windows protected your PC" for the setup file because
  it isn't code-signed: More info > Run anyway.
- Uninstall: Windows Settings > Apps > VoxDeck.

VoxDeck is built with JUCE (AGPLv3) and the FST VST2 headers (GPLv3).
Its source code is included next to the program as VoxDeck-source.zip.
