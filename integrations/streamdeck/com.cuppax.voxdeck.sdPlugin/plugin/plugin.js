/* VoxDeck Stream Deck plugin (Elgato SDK, HTML flavour: plain JavaScript, no build step).
 * Talks to VoxDeck's local control API (WebSocket on 127.0.0.1) - see ../shared/voxdeck-api.js.
 *
 * Actions (manifest UUID suffix):  pad, stopall, micmute, ptt, route, scene, quickfx, panic
 * Settings per key (set in the property inspector):
 *   pad:   { padId }                    route: { strip, bus }          scene: { sceneId }
 *   ptt:   { mode: 'talk' | 'mute' }    panic: { hold: true | false }
 *   quickfx: { fx: 'echo' | 'reverb' | 'pitch' | 'pan' | 'behind' | 'alloff' }
 * Global settings (shared by all keys):  { port, token }
 */
'use strict';

const UUID = 'com.cuppax.voxdeck.';
const vd = new VoxDeckClient({ port: 47800, token: '' });

let sd = null;            // the Stream Deck websocket
let pluginUUID = '';
const keys = new Map();   // context -> { action, settings }
let actionInfo = {};      // id -> { momentary } from the last list()

// ------------------------------------------------------------------ Stream Deck side
function connectElgatoStreamDeckSocket(inPort, inPluginUUID, inRegisterEvent) {
  pluginUUID = inPluginUUID;
  sd = new WebSocket('ws://127.0.0.1:' + inPort);
  sd.onopen = () => {
    send({ event: inRegisterEvent, uuid: inPluginUUID });
    send({ event: 'getGlobalSettings', context: inPluginUUID });
  };
  sd.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    switch (m.event) {
      case 'didReceiveGlobalSettings': applyGlobal((m.payload && m.payload.settings) || {}); break;
      case 'willAppear':
        keys.set(m.context, { action: m.action, settings: (m.payload && m.payload.settings) || {} });
        refreshKey(m.context); resubscribe(); break;
      case 'willDisappear': keys.delete(m.context); resubscribe(); break;
      case 'didReceiveSettings':
        if (keys.has(m.context)) { keys.get(m.context).settings = m.payload.settings || {}; refreshKey(m.context); resubscribe(); }
        break;
      case 'keyDown': onKey(m.context, true); break;
      case 'keyUp': onKey(m.context, false); break;
      case 'sendToPlugin': break;   // the inspector talks to VoxDeck itself
    }
  };
  sd.onclose = () => { vd.close(); };
}
window.connectElgatoStreamDeckSocket = connectElgatoStreamDeckSocket;

function send(obj) { if (sd && sd.readyState === 1) sd.send(JSON.stringify(obj)); }
const setState = (ctx, state) => send({ event: 'setState', context: ctx, payload: { state } });
const setTitle = (ctx, title) => send({ event: 'setTitle', context: ctx, payload: { title, target: 0 } });
const alertKey = (ctx) => send({ event: 'showAlert', context: ctx });

function applyGlobal(g) {
  vd.configure(g.port || 47800, g.token || '');
  if (!vd.wantOpen && vd.token) vd.connect(); else if (!vd.token) vd.close();
}

// ------------------------------------------------------------------ which VoxDeck action a key is bound to
function actionIdFor(k) {
  const a = k.action.slice(UUID.length), s = k.settings || {};
  switch (a) {
    case 'pad': return s.padId ? s.padId + '.play' : null;
    case 'stopall': return 'pads.stopall';
    case 'micmute': return 'mic.mute';
    case 'ptt': return s.mode === 'mute' ? 'mic.ptm' : 'mic.ptt';
    case 'route': return s.strip && s.bus ? 'strip.' + s.strip + '.route.' + s.bus : null;
    case 'scene': return s.sceneId || null;
    case 'quickfx': return s.fx === 'alloff' ? 'mic.quick.alloff' : 'mic.quick.' + (s.fx || 'echo');
    case 'panic': return 'panic';
  }
  return null;
}

function resubscribe() {
  const ids = new Set();
  for (const k of keys.values()) { const id = actionIdFor(k); if (id) ids.add(id); }
  vd.subscribe([...ids]);
}

// paint a key from the last known state
function refreshKey(ctx) {
  const k = keys.get(ctx); if (!k) return;
  const a = k.action.slice(UUID.length), id = actionIdFor(k);
  if (a === 'pad') setTitle(ctx, k.settings.padName || '');
  if (a === 'scene') setTitle(ctx, k.settings.sceneName || '');
  if (a === 'quickfx') setTitle(ctx, (k.settings.fx === 'alloff' ? 'FX OFF' : (k.settings.fx || 'echo').toUpperCase()));
  if (id && id in vd.cache) setState(ctx, stateFor(a, vd.cache[id]));
}

function stateFor(a, v) {
  const on = v >= 0.5;
  if (a === 'micmute') return on ? 1 : 0;      // 0 = live (green), 1 = muted (red)
  if (a === 'ptt') return on ? 1 : 0;          // 1 = talking
  if (a === 'route') return on ? 1 : 0;
  if (a === 'pad') return on ? 1 : 0;          // 1 = playing
  if (a === 'quickfx') return on ? 1 : 0;      // 1 = that effect is on (ALL OFF: any is on)
  return 0;
}

vd.onChanges = (changes) => {
  for (const [ctx, k] of keys) {
    const id = actionIdFor(k);
    if (id && id in changes) setState(ctx, stateFor(k.action.slice(UUID.length), changes[id]));
  }
};
vd.onStatus = (state) => {
  if (state === 'connected') { for (const ctx of keys.keys()) refreshKey(ctx); vd.list().then((l) => { actionInfo = {}; for (const a of l) actionInfo[a.id] = a; }).catch(() => {}); }
};
vd.onActionsChanged = () => { vd.list().then((l) => { actionInfo = {}; for (const a of l) actionInfo[a.id] = a; }).catch(() => {}); };

// ------------------------------------------------------------------ key presses
const holdTimers = new Map();

function onKey(ctx, down) {
  const k = keys.get(ctx); if (!k) return;
  const a = k.action.slice(UUID.length), s = k.settings || {}, id = actionIdFor(k);
  if (!id) { if (down) alertKey(ctx); return; }
  const fail = () => alertKey(ctx);

  if (a === 'ptt') {
    // hold to talk: the first press also switches PTT mode on (mic closed unless a key is held)
    if (down && s.mode !== 'mute') vd.set('mic.ptt.mode', 1).catch(() => {});
    vd.set(id, down ? 1 : 0).catch(fail);
    return;
  }
  if (a === 'panic' && s.hold) {   // "hold 1 s" so a stray press can't mute everything
    if (down) holdTimers.set(ctx, setTimeout(() => { holdTimers.delete(ctx); vd.trigger(id).catch(fail); }, 1000));
    else if (holdTimers.has(ctx)) { clearTimeout(holdTimers.get(ctx)); holdTimers.delete(ctx); }
    return;
  }
  if (a === 'pad') {
    const info = actionInfo[id];
    if (down) vd.set(id, 1).catch(fail);
    else if (info && info.momentary) vd.set(id, 0).catch(() => {});   // Hold-mode pads play while the key is held
    return;
  }
  if (!down) return;
  vd.trigger(id).catch(fail);
}
