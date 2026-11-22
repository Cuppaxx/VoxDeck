#!/usr/bin/env node
// Drives VoxDeck's local control API the way the Stream Deck plugin does - for testing without a Stream Deck.
// Node 22+ (uses the built-in WebSocket). No dependencies.
//
//   node test-client.js --token <token> [--port 47800] [--pad <pad id, e.g. pad.3>]
//
// It authenticates, lists the actions, subscribes, then presses "keys": mic mute (and back), push-to-talk (hold / release),
// a bus route (and back), a pad if there is one, and checks that the state events come back. It restores what it changed.
// Use it against a VoxDeck you don't mind blinking (the mic mute flips for a moment) or against `VoxDeck.exe --controltest <log> --serve 20`.
'use strict';

const args = process.argv.slice(2);
const opt = (name, def) => { const i = args.indexOf('--' + name); return i >= 0 ? args[i + 1] : def; };
const port = parseInt(opt('port', '47800'), 10);
const token = opt('token', '');
const wantPad = opt('pad', '');
if (!token) { console.error('usage: node test-client.js --token <token> [--port 47800] [--pad pad.3]'); process.exit(2); }

let failed = 0, passed = 0;
const check = (name, ok, detail) => { if (ok) { passed++; console.log('  ok    ' + name); } else { failed++; console.log('  FAIL  ' + name + (detail ? '   (' + detail + ')' : '')); } };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// a small client: request / reply by "req" id, events kept in a list
function open(p) {
  return new Promise((resolve, reject) => {
    const ws = new WebSocket('ws://127.0.0.1:' + p);
    const c = { ws, nextReq: 1, pending: new Map(), events: [], closed: false, hello: null, waiters: [] };
    ws.onmessage = (ev) => {
      const m = JSON.parse(ev.data);
      if (m.op === 'hello') { c.hello = m; return; }
      if (m.req !== undefined && c.pending.has(m.req)) { c.pending.get(m.req)(m); c.pending.delete(m.req); return; }
      c.events.push(m);
      c.waiters = c.waiters.filter((w) => !w(m));
    };
    ws.onclose = () => { c.closed = true; for (const [, f] of c.pending) f({ ok: false, error: 'closed' }); };
    ws.onopen = () => resolve(c);
    ws.onerror = () => reject(new Error('cannot connect to 127.0.0.1:' + p + ' - is "Allow Stream Deck / remote control" on?'));
  });
}
const rpc = (c, o) => new Promise((resolve) => { o.req = c.nextReq++; c.pending.set(o.req, resolve); c.ws.send(JSON.stringify(o)); setTimeout(() => resolve({ ok: false, error: 'timeout' }), 4000); });
// resolves when an event satisfies pred (looks at events already received first)
const waitEvent = (c, pred, ms = 2500) => new Promise((resolve) => {
  if (c.events.some(pred)) { resolve(true); return; }
  const t = setTimeout(() => resolve(false), ms);
  c.waiters.push((m) => { if (pred(m)) { clearTimeout(t); resolve(true); return true; } return false; });
});
const changed = (id, pred) => (m) => m.op === 'event' && m.changes && id in m.changes && pred(m.changes[id]);

(async () => {
  console.log('1. connection and auth');
  {
    const bad = await open(port);
    const r = await rpc(bad, { op: 'auth', token: 'not-the-token-' + Date.now() });
    check('a wrong token is rejected', r.ok === false);
    await sleep(500);
    check('...and the server hangs up', bad.closed);
    const noauth = await open(port);
    const r2 = await rpc(noauth, { op: 'list' });
    check('actions need auth first', r2.ok === false);
  }
  const c = await open(port);
  const auth = await rpc(c, { op: 'auth', token });
  check('auth with the real token', auth.ok === true, JSON.stringify(auth));
  if (!auth.ok) { console.log('\nstopping: cannot authenticate'); process.exit(1); }
  check('hello says which app', c.hello && c.hello.app === 'VoxDeck', JSON.stringify(c.hello));

  console.log('2. list');
  const list = (await rpc(c, { op: 'list' })).actions || [];
  const ids = new Set(list.map((a) => a.id));
  for (const id of ['mic.mute', 'mic.ptt', 'pads.stopall', 'panic', 'strip.mic.route.b1', 'strip.mic.gain']) check('has ' + id, ids.has(id));
  const pads = list.filter((a) => /^pad\.[0-9a-z]+\.play$/.test(a.id));
  console.log('   ' + list.length + ' actions, ' + pads.length + ' pads, scenes: ' + list.filter((a) => a.group === 'Scenes').length);

  console.log('3. subscribe');
  const sub = await rpc(c, { op: 'subscribe', ids: ['mic.mute', 'mic.ptt', 'strip.mic.route.b1', 'pad.*'], levels: false });
  check('subscribe', sub.ok === true);
  check('current state arrives first', await waitEvent(c, (m) => m.op === 'event' && m.changes && 'mic.mute' in m.changes));
  const startMute = (await rpc(c, { op: 'get', ids: ['mic.mute'] })).values['mic.mute'];

  console.log('4. mic mute key');
  c.events.length = 0;
  await rpc(c, { op: 'trigger', id: 'mic.mute' });
  check('pressing it flips the state (event)', await waitEvent(c, changed('mic.mute', (v) => v === (startMute ? 0 : 1))));
  c.events.length = 0;
  await rpc(c, { op: 'set', id: 'mic.mute', value: startMute });
  check('...and back', await waitEvent(c, changed('mic.mute', (v) => v === startMute)));

  console.log('5. push-to-talk key (hold)');
  const modeBefore = (await rpc(c, { op: 'get', ids: ['mic.ptt.mode'] })).values['mic.ptt.mode'] || 0;
  await rpc(c, { op: 'set', id: 'mic.ptt.mode', value: 1 });
  c.events.length = 0;
  await rpc(c, { op: 'set', id: 'mic.ptt', value: 1 });
  check('key down = held', await waitEvent(c, changed('mic.ptt', (v) => v === 1)));
  c.events.length = 0;
  await rpc(c, { op: 'set', id: 'mic.ptt', value: 0 });
  check('key up = released', await waitEvent(c, changed('mic.ptt', (v) => v === 0)));
  await rpc(c, { op: 'set', id: 'mic.ptt.mode', value: modeBefore });

  console.log('6. bus route key');
  const r0 = (await rpc(c, { op: 'get', ids: ['strip.mic.route.b1'] })).values['strip.mic.route.b1'];
  c.events.length = 0;
  await rpc(c, { op: 'trigger', id: 'strip.mic.route.b1' });
  check('toggles the route', await waitEvent(c, changed('strip.mic.route.b1', (v) => v === (r0 ? 0 : 1))));
  await rpc(c, { op: 'set', id: 'strip.mic.route.b1', value: r0 });

  console.log('7. pad key');
  const pad = wantPad ? pads.find((a) => a.id === wantPad + '.play') : pads[0];
  if (!pad) console.log('   (no pad to press: add a sound in VoxDeck, or pass --pad pad.<id>)');
  else {
    c.events.length = 0;
    const r = await rpc(c, { op: 'set', id: pad.id, value: 1 });
    check('press "' + pad.name + '"', r.ok === true, r.error);
    check('it reports playing', await waitEvent(c, changed(pad.id, (v) => v === 1), 1500) || (await rpc(c, { op: 'get', ids: [pad.id] })).values[pad.id] === 1);
    await rpc(c, { op: 'trigger', id: 'pads.stopall' });
    await sleep(300);
  }

  console.log('8. errors');
  check('unknown action', (await rpc(c, { op: 'set', id: 'nope', value: 1 })).ok === false);
  check('read-only meter', (await rpc(c, { op: 'set', id: 'level.strip.mic', value: 0 })).ok === false);
  check('unknown op', (await rpc(c, { op: 'dance' })).ok === false);

  c.ws.close();
  console.log('\n' + passed + ' passed, ' + failed + ' failed');
  process.exit(failed ? 1 : 0);
})().catch((e) => { console.error(String(e.message || e)); process.exit(2); });
