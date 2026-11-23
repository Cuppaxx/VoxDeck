# VoxDeck for Stream Deck

Keys for the [Elgato Stream Deck](https://www.elgato.com/stream-deck) that control VoxDeck: **Play pad** (pick from your sounds, lights up while it plays),
**Stop all sounds**, **Mic mute** (live green / muted red, follows VoxDeck), **Push-to-talk** (hold), **Toggle bus route** (e.g. game -> B1), **Scene recall**, **Quick FX** (echo / reverb / pitch / pan / behind on-off, or all off), **Panic**.

It is plain JavaScript (the Stream Deck SDK's HTML flavour, no build step) and talks to VoxDeck over a local WebSocket that only listens on `127.0.0.1`.
Needs Stream Deck software 6.4 or newer on Windows 10+.

> Written without a Stream Deck at hand: the protocol side is covered by `test-client.js` and VoxDeck's `--controltest`, but the keys themselves
> have not been tried on hardware. If a key misbehaves, the Stream Deck app's plugin log (`%APPDATA%\Elgato\StreamDeck\logs`) says why.

## Install

1. Build the plugin file (needs [Node.js](https://nodejs.org) 18 or newer, nothing else):

   ```powershell
   .\integrations\streamdeck\pack.ps1
   ```

   This writes `integrations\streamdeck\dist\com.cuppax.voxdeck.streamDeckPlugin`.
   (Elgato's own tool works too: `DistributionTool.exe -b -i com.cuppax.voxdeck.sdPlugin -o dist`.)
2. **Double-click** `com.cuppax.voxdeck.streamDeckPlugin`. The Stream Deck app installs it; a **VoxDeck** category appears in the action list.
   (Developing? Copy / link the `com.cuppax.voxdeck.sdPlugin` folder into `%APPDATA%\Elgato\StreamDeck\Plugins\` and restart the app.)
3. In VoxDeck: menu > **MIDI & remote control...** > tick **Allow Stream Deck / remote control**. Copy the **token** (COPY button).
4. In the Stream Deck app drag a VoxDeck action onto a key. At the bottom of its inspector, paste the token and press **Save & connect**
   (the port is 47800 unless you changed it). The token is stored once for every VoxDeck key.
5. Pick the pad / strip and bus / scene in the inspector. The pad and scene lists come from the running VoxDeck; press the refresh button after adding sounds.

The token stops other programs and web pages from controlling VoxDeck. Anybody who has it can mute your mic and play your sounds, so keep it private.
**NEW TOKEN** in VoxDeck replaces it (paste the new one into any VoxDeck key's inspector).

## The keys

| Key | Press | Shows |
|---|---|---|
| Play pad | plays the pad (a Hold-mode pad plays while the key is held) | lit green while the pad plays; the pad's name as the title |
| Stop all sounds | stops every pad | |
| Mic mute | toggles the mic mute | green = live, red = muted - also when you mute inside VoxDeck |
| Push-to-talk | hold to talk. The first press switches VoxDeck's PTT mode on (mic closed unless a PTT key is held). Or choose *Hold to mute* | lit while held |
| Toggle bus route | sends a strip to a bus (or takes it off) | amber = routed |
| Scene recall | recalls a scene (needs a VoxDeck build with scenes) | |
| Quick FX | switches one QUICK FX on your voice on / off (pick ECHO, REVERB, PITCH, PAN, BEHIND), or ALL OFF | lit = that effect is on (ALL OFF: any is on) |
| Panic | stops every sound, mutes the mic. Optionally "hold 1 second" | |

When VoxDeck isn't running (or remote control is off) keys flash the alert triangle when pressed, and the plugin keeps retrying in the background.

## Testing without a Stream Deck

`test-client.js` drives the API exactly like the plugin: auth (also a wrong token), list, subscribe, mic mute and back, push-to-talk hold / release,
a bus route, a pad, errors. Node 22 or newer (uses the built-in WebSocket).

```powershell
node integrations\streamdeck\test-client.js --token <token> [--port 47800] [--pad pad.3]
```

Against a throwaway instance instead of your real one (it serves a fake mixer on port 47801 for 30 seconds):

```powershell
VoxDeck.exe --controltest "$env:TEMP\ct.txt" --serve 30
node integrations\streamdeck\test-client.js --token test-token-0123456789abcdef0123 --port 47801
```

## Files

```
com.cuppax.voxdeck.sdPlugin/
  manifest.json            actions, states, icons
  plugin/                  index.html + plugin.js: the key logic
  pi/                      property inspector (token, pad / scene / strip pickers)
  shared/voxdeck-api.js    the WebSocket client (reconnects, subscribes)
  images/                  generated key images - run  node tools/make-icons.js  to regenerate
pack.js / pack.ps1         builds the .streamDeckPlugin
test-client.js             API test client
tools/make-icons.js        draws the key images (dark graphite keys with an LED, like VoxDeck itself)
```

The protocol is described in `docs/control-api.md`.
