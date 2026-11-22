# External control: MIDI, the local API, Stream Deck

VoxDeck can be driven from MIDI controllers and from other programs on the same PC (the Stream Deck plugin is one).
Everything goes through one list of **actions** (`Source/Actions.h`), so a thing you can control by MIDI you can also control
from the API, and the other way round.

## Actions

Each action has a stable id, a name, a group, a kind and a range.

| Kind | Meaning | Examples |
|---|---|---|
| `continuous` | a value in a range (dB) | `strip.mic.gain`, `bus.b1.gain`, `pad.3fa9c21e.volume`, `duck.depth` |
| `toggle` | on / off (`momentary` = meant to be held) | `mic.mute`, `strip.app1.route.b1`, `bus.a2.mute`, `duck.on`, `mic.lowlat`, `mic.ptt` (momentary), `mic.ptm` (momentary), `mic.ptt.mode` |
| `trigger` | fire and forget; the value (if any) says whether it is active | `pad.3fa9c21e.play` (1 while the pad plays), `pad.3fa9c21e.stop`, `pads.stopall`, `panic`, `transport.play`, `transport.stop` |
| `meter` | read-only level in dB | `level.strip.mic`, `level.bus.b1` |

Strip keys: `mic`, `sounds`, `app1`, `app2`, `app3`, `aux`. Bus keys: `a1`, `a2`, `b1`, `b2`.
Per strip: `strip.<s>.gain`, `strip.<s>.mute` (the mic's is `mic.mute`), `strip.<s>.route.<bus>`. Per bus: `bus.<b>.gain`, `bus.<b>.mute`.
`transport.rec` is a toggle (record arm). Pads are listed as `pad.<key>.play|stop|volume`; the key is a short id saved with each pad in the session, so it survives restarts and reordering and come and go with the soundboard.

Meters are the peaks since the window last drew them, so they read nothing useful while VoxDeck is hidden in the tray.

### Adding actions from another module

```cpp
engine.actions.add (action);                              // one fixed action
engine.actions.addProvider ([&] (std::vector<Actions::Action>& out) { ... });   // a list that changes: scenes, clips...
```

`get` / `set` always run on the message thread. The scenes module should register, with group `"Scenes"`:
`scene.<id>.recall` (trigger, name = the scene's name), `scene.next`, `scene.prev` (triggers). The Stream Deck plugin's
"Scene recall" key lists every trigger in the group `Scenes`.

## MIDI

Settings > MIDI & remote control (menu > "MIDI & remote control...", or the MIDI LED in the toolbar tooltip):

* tick the MIDI inputs to use (they are opened by name, so a re-plugged device keeps working);
* **right-click** a fader, knob, key or pad > **Learn MIDI**, then touch a control on the device. **Forget MIDI** removes it. Esc cancels a learn.
  Pads have it in their right-click menu (play, volume).
* or **+ BIND AN ACTION...** on the settings page to pick any action from the list (transport, panic, PTT...).

Bindings are saved in `session.xml` (`<Midi><Bind .../></Midi>`), device-agnostic unless "Only this device" is ticked in the options menu.

| Source | Does |
|---|---|
| CC, absolute | faders / knobs; **soft takeover**: the control is ignored until it crosses the current value (no jumps) |
| CC, relative | three encodings: 2's complement (1-63 up, 65-127 down), binary offset (64 = still), sign bit (bit 6 = down) |
| Pitch bend | 14-bit fader (Mackie style) |
| Note on / off | toggles flip on each press, or are *on while held*; triggers fire on note-on; Hold-mode pads and PTT follow the key |
| CC on a button | 64+ = pressed, flips a toggle or fires a trigger |

**LED feedback** (off by default, Settings > MIDI): state is sent back to the same device as note / CC so pad controllers light up and
motor faders follow. Presets for Launchpad colour velocities (Mk1 / S / Mini: green 60, red 15; Mk2 / Mini Mk3: green 21, red 5).

The toolbar's **MIDI** LED flashes on every message, blinks red while learning, and glows faintly when an input is open.

## Local control API

A WebSocket server, **127.0.0.1 only** (it never binds another address, and it refuses a `Host` header that isn't a loopback name).
Off until you tick **Allow Stream Deck / remote control** in Settings > MIDI & remote control. Default port **47800**.
A random **token** is shown there (Copy / New token). The token is never written into an exported `.voxdeck` file.

Every message is a JSON object with an `op`. Add `"req": <number>` to get the reply with the same `req`.

```
server -> {"op":"hello","app":"VoxDeck","api":1,"version":"1.1.0","authRequired":true}
client -> {"op":"auth","token":"<token>","req":1}              the first message, always
server -> {"op":"auth","ok":true,"api":1,"req":1}              a wrong token gets {"ok":false,"error":"bad token"} and the connection closes
client -> {"op":"list","req":2}                                [optional "group":"Pads"]
server -> {"op":"list","ok":true,"req":2,"actions":[{"id":"mic.mute","name":"Mic mute","group":"Mic","type":"toggle","min":0,"max":1,"unit":"","momentary":false,"readOnly":false}, ...]}
client -> {"op":"get","ids":["mic.mute","strip.mic.gain"],"req":3}   (no ids = everything that has a value)
server -> {"op":"get","ok":true,"values":{"mic.mute":0,"strip.mic.gain":-3.5},"req":3}
client -> {"op":"set","id":"strip.mic.gain","value":-6}        or "normalized":0.5 (0..1 along the fader), toggles: true / false / "toggle"
client -> {"op":"trigger","id":"pads.stopall"}                 a toggle flips, a trigger fires
server -> {"op":"set","ok":true,"id":"strip.mic.gain","value":-6}   or {"ok":false,"error":"unknown action x"}
client -> {"op":"subscribe","ids":["mic.mute","pad.*"],"levels":true}   ids optional (none = every non-meter action); "levels":true adds the meters
server -> {"op":"subscribe","ok":true}, then {"op":"event","changes":{"mic.mute":1,...}}   the full state first, then only changes, at most 10 times a second
server -> {"op":"levels","values":{"level.strip.mic":-14.2,...}}    only meters that moved by 0.5 dB or more
server -> {"op":"actions-changed"}                              pads / scenes came or went: list again
client -> {"op":"unsubscribe"}   {"op":"ping"} -> {"op":"pong"}
```

Hold-style keys (push-to-talk, a Hold-mode pad) send `set` with 1 on key down and 0 on key up.
Limits: 8 clients, 1 MB per message, an unauthenticated connection is dropped after 5 s.

`integrations/streamdeck/test-client.js` is a ready-made client; `VoxDeck.exe --controltest <log>` tests the registry, MIDI and the API.

### Push-to-talk from a controller

`mic.ptt.mode` = "the mic is closed unless a PTT key is held" (not saved, off at start). `mic.ptt` = the key is held. The Stream Deck key turns the
mode on the first time it is pressed. `mic.ptm` is push-to-mute and needs no mode.

## Hooks for other branches (merge notes)

Existing files touched, all small:

* `Engine.h/.cpp`: members `actions`, `midi`, `remote`; `sessionWriters` / `sessionReaders` (a module saves its own element in `session.xml`);
  `pttRemote` / `ptmRemote` in `updateMicGate()`; `midi.shutdown()` / `remote.stop()` at the top of `~Engine`.
* `MainComponent.h/.cpp`: tags controls with `ControlUi::tag(...)` (right-click Learn MIDI), registers the transport actions, refreshes the widgets when the
  registry changed something (`takeUiDirty()` in the frame timer), pad menu items 90-93, menu item 17, `openSettings (int tab)`, Esc cancels learn,
  the export strips the token.
* `FlUi.h/.cpp`: the MIDI LED + tooltip in the toolbar.
* `Main.cpp` / `SelfTest.h/.cpp`: `--controltest`, `--midi-page` snapshot, the checks also run at the end of `--selftest`.
* `CMakeLists.txt`: five new sources.
