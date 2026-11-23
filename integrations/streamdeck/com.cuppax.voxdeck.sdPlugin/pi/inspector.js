/* Property inspector for the VoxDeck plugin. It talks to the Stream Deck app (settings) and to VoxDeck itself
 * (to fetch the list of pads and scenes). The token is kept in the plugin's global settings. */
'use strict';

let sd = null, myUUID = '', action = '', settings = {};
const $ = (id) => document.getElementById(id);
const vd = new VoxDeckClient({ port: 47800, token: '' });
let glob = { port: 47800, token: '' };

function connectElgatoStreamDeckSocket(inPort, inUUID, inRegisterEvent, inInfo, inActionInfo) {
  myUUID = inUUID;
  const info = JSON.parse(inActionInfo);
  action = (info.action || '').split('.').pop();
  settings = (info.payload && info.payload.settings) || {};
  for (const el of document.querySelectorAll('[data-for]')) el.hidden = !el.dataset.for.split(' ').includes(action);

  sd = new WebSocket('ws://127.0.0.1:' + inPort);
  sd.onopen = () => {
    sd.send(JSON.stringify({ event: inRegisterEvent, uuid: inUUID }));
    sd.send(JSON.stringify({ event: 'getGlobalSettings', context: inUUID }));
  };
  sd.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.event === 'didReceiveGlobalSettings') {
      glob = Object.assign({ port: 47800, token: '' }, (m.payload && m.payload.settings) || {});
      $('port').value = glob.port; $('token').value = glob.token;
      startClient();
    } else if (m.event === 'didReceiveSettings') { settings = m.payload.settings || {}; applySettings(); }
  };
  applySettings();
}
window.connectElgatoStreamDeckSocket = connectElgatoStreamDeckSocket;

const saveSettings = () => sd && sd.send(JSON.stringify({ event: 'setSettings', context: myUUID, payload: settings }));
const saveGlobal = () => sd && sd.send(JSON.stringify({ event: 'setGlobalSettings', context: myUUID, payload: glob }));

function applySettings() {
  if (settings.strip) $('stripSel').value = settings.strip;
  if (settings.bus) $('busSel').value = settings.bus;
  $('pttMode').value = settings.mode || 'talk';
  $('panicHold').checked = !!settings.hold;
  $('fxSel').value = settings.fx || 'echo';
  fillSelect($('padSel'), padOptions, settings.padId);
  fillSelect($('sceneSel'), sceneOptions, settings.sceneId);
}

// ---- connection
function setStatus(state, detail) {
  const s = $('status');
  const text = { connected: 'connected to VoxDeck', connecting: 'connecting...', 'bad-token': 'wrong token', offline: detail === 'no token' ? 'enter the token' : 'VoxDeck not reachable (is remote control on?)' }[state] || state;
  s.textContent = text; s.className = 'status ' + (state === 'connected' ? 'ok' : state === 'bad-token' ? 'bad' : 'off');
}

function startClient() {
  vd.onStatus = (state, detail) => { setStatus(state, detail); if (state === 'connected') loadLists(); };
  vd.configure(glob.port, glob.token);
  vd.connect();
}

$('connect').onclick = () => {
  glob = { port: parseInt($('port').value, 10) || 47800, token: $('token').value.trim() };
  saveGlobal();
  vd.close(); vd.configure(glob.port, glob.token); vd.connect();
};
$('show').onclick = () => { $('token').type = $('token').type === 'password' ? 'text' : 'password'; };

// ---- lists from VoxDeck
let padOptions = [], sceneOptions = [];
function fillSelect(sel, options, current) {
  sel.innerHTML = '';
  if (!options.length) { const o = document.createElement('option'); o.value = current || ''; o.textContent = current ? current + ' (not loaded)' : '(nothing found)'; sel.appendChild(o); return; }
  const none = document.createElement('option'); none.value = ''; none.textContent = '(choose)'; sel.appendChild(none);
  for (const o of options) { const e = document.createElement('option'); e.value = o.id; e.textContent = o.name; sel.appendChild(e); }
  sel.value = current || '';
}

async function loadLists() {
  try {
    const all = await vd.list();
    padOptions = all.filter((a) => /^pad\.[0-9a-z]+\.play$/.test(a.id)).map((a) => ({ id: a.id.replace(/\.play$/, ''), name: a.name }));
    sceneOptions = all.filter((a) => a.group === 'Scenes' && a.type === 'trigger').map((a) => ({ id: a.id, name: a.name }));
    fillSelect($('padSel'), padOptions, settings.padId);
    fillSelect($('sceneSel'), sceneOptions, settings.sceneId);
    if (!sceneOptions.length) { $('sceneSel').innerHTML = '<option value="">(this VoxDeck has no scenes)</option>'; }
  } catch (e) { /* offline: the selects keep what was saved */ }
}
$('padRefresh').onclick = loadLists;
$('sceneRefresh').onclick = loadLists;

// ---- settings changes
$('padSel').onchange = () => { const o = $('padSel').selectedOptions[0]; settings.padId = $('padSel').value; settings.padName = settings.padId ? o.textContent : ''; saveSettings(); };
$('sceneSel').onchange = () => { const o = $('sceneSel').selectedOptions[0]; settings.sceneId = $('sceneSel').value; settings.sceneName = settings.sceneId ? o.textContent : ''; saveSettings(); };
$('stripSel').onchange = () => { settings.strip = $('stripSel').value; saveSettings(); };
$('busSel').onchange = () => { settings.bus = $('busSel').value; saveSettings(); };
$('pttMode').onchange = () => { settings.mode = $('pttMode').value; saveSettings(); };
$('panicHold').onchange = () => { settings.hold = $('panicHold').checked; saveSettings(); };
$('fxSel').onchange = () => { settings.fx = $('fxSel').value; saveSettings(); };
// route keys need a value even if the user never touches the pickers
setTimeout(() => { if (action === 'route' && (!settings.strip || !settings.bus)) { settings.strip = settings.strip || $('stripSel').value; settings.bus = settings.bus || $('busSel').value; saveSettings(); } if (action === 'quickfx' && !settings.fx) { settings.fx = $('fxSel').value; saveSettings(); } }, 600);
