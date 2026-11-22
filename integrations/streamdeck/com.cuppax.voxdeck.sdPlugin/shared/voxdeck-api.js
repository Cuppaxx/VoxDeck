/* VoxDeck local control API client (WebSocket on 127.0.0.1). Used by the plugin and by the property inspector.
 * Plain browser JavaScript, no dependencies. See docs/control-api.md in the VoxDeck repo for the protocol.
 *
 *   const vd = new VoxDeckClient({ port: 47800, token: '...' });
 *   vd.onStatus = (state, detail) => ...;        // 'connecting' | 'connected' | 'bad-token' | 'offline'
 *   vd.onChanges = (changes) => ...;             // { 'mic.mute': 1, 'pad.3.play': 0, ... }
 *   vd.connect();
 *   await vd.set('mic.mute', 1);  await vd.trigger('panic');  const list = await vd.list();
 */
(function (root) {
  'use strict';
  class VoxDeckClient {
    constructor(opts) {
      this.port = (opts && opts.port) || 47800;
      this.token = (opts && opts.token) || '';
      this.state = 'offline';
      this.ws = null;
      this.nextReq = 1;
      this.pending = new Map();
      this.subscribeIds = null;      // array of ids / 'prefix.*' patterns, or null = nothing
      this.reconnectMs = 1000;
      this.timer = null;
      this.wantOpen = false;
      this.cache = {};               // last known value of every action we've heard about
      this.onStatus = null; this.onChanges = null; this.onActionsChanged = null;
    }

    configure(port, token) {
      port = parseInt(port, 10) || 47800;
      if (port === this.port && token === this.token && this.wantOpen) return;
      this.port = port; this.token = token || '';
      if (this.wantOpen) this.reconnect();
    }

    connect() { this.wantOpen = true; this._open(); }
    close() { this.wantOpen = false; clearTimeout(this.timer); this._drop(); this._setState('offline'); }
    reconnect() { this._drop(); clearTimeout(this.timer); if (this.wantOpen) this._open(); }
    get connected() { return this.state === 'connected'; }

    _setState(s, detail) { if (s !== this.state || detail) { this.state = s; if (this.onStatus) this.onStatus(s, detail); } }
    _drop() {
      if (this.ws) { const w = this.ws; this.ws = null; w.onopen = w.onmessage = w.onclose = w.onerror = null; try { w.close(); } catch (e) { /* already gone */ } }
      for (const [, p] of this.pending) p.reject(new Error('disconnected'));
      this.pending.clear();
    }

    _open() {
      if (this.ws || !this.token) { if (!this.token) this._setState('offline', 'no token'); return; }
      this._setState('connecting');
      let ws;
      try { ws = new WebSocket('ws://127.0.0.1:' + this.port); } catch (e) { this._retry(); return; }
      this.ws = ws;
      ws.onmessage = (ev) => this._onMessage(ev.data);
      ws.onerror = () => { /* onclose follows */ };
      ws.onclose = () => { const had = this.ws === ws; this.ws = null; if (had) { this._drop(); this._retry(); } };
      ws.onopen = () => {
        this._send({ op: 'auth', token: this.token }, true).then(() => {
          this.reconnectMs = 1000;
          this._setState('connected');
          if (this.subscribeIds) this._subscribe();
        }).catch((e) => {
          if (e && e.message === 'bad token') { this.wantOpen = false; this._setState('bad-token'); }
        });
      };
    }

    _retry() {
      if (!this.wantOpen) return;
      if (this.state !== 'bad-token') this._setState('offline');
      clearTimeout(this.timer);
      this.timer = setTimeout(() => this._open(), this.reconnectMs);
      this.reconnectMs = Math.min(this.reconnectMs * 2, 10000);
    }

    _onMessage(data) {
      let m; try { m = JSON.parse(data); } catch (e) { return; }
      if (m.req !== undefined && this.pending.has(m.req)) {
        const p = this.pending.get(m.req); this.pending.delete(m.req);
        if (m.ok) p.resolve(m); else p.reject(new Error(m.error || 'failed'));
        return;
      }
      if (m.op === 'event' && m.changes) { Object.assign(this.cache, m.changes); if (this.onChanges) this.onChanges(m.changes); }
      else if (m.op === 'actions-changed' && this.onActionsChanged) this.onActionsChanged();
    }

    _send(obj, noQueue) {
      return new Promise((resolve, reject) => {
        if (!this.ws || this.ws.readyState !== 1) { reject(new Error('not connected')); return; }
        if (!noQueue && this.state !== 'connected') { reject(new Error('not connected')); return; }
        obj.req = this.nextReq++;
        this.pending.set(obj.req, { resolve, reject });
        try { this.ws.send(JSON.stringify(obj)); } catch (e) { this.pending.delete(obj.req); reject(e); }
        setTimeout(() => { if (this.pending.has(obj.req)) { this.pending.delete(obj.req); reject(new Error('timeout')); } }, 5000);
      });
    }

    list(group) { return this._send(group ? { op: 'list', group } : { op: 'list' }).then((m) => m.actions); }
    get(ids) { return this._send({ op: 'get', ids }).then((m) => m.values); }
    set(id, value) { return this._send({ op: 'set', id, value }); }
    setNormalized(id, n) { return this._send({ op: 'set', id, normalized: n }); }
    trigger(id) { return this._send({ op: 'trigger', id }); }

    // ids: exact ids or 'prefix.*'. Sends the current values first, then every change.
    subscribe(ids) { this.subscribeIds = ids.slice(); if (this.connected) return this._subscribe(); return Promise.resolve(); }
    _subscribe() { return this._send({ op: 'subscribe', ids: this.subscribeIds, state: true, levels: false }).catch(() => {}); }
  }

  if (typeof module !== 'undefined' && module.exports) module.exports = VoxDeckClient; else root.VoxDeckClient = VoxDeckClient;
})(typeof self !== 'undefined' ? self : this);
