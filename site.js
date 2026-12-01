// VoxDeck site. Everything here is decoration: the page reads fine without it. No audio, no network, no storage.
(() => {
  'use strict';
  const $ = (s, r = document) => r.querySelector(s), $$ = (s, r = document) => [...r.querySelectorAll(s)];
  const reduced = matchMedia('(prefers-reduced-motion: reduce)');
  document.documentElement.classList.add('js');

  // ---- routing console
  const strips = $$('.strip').map(el => ({
    el, id: el.dataset.strip, name: $('.s-name', el).textContent,
    fader: $('input[type=range]', el), out: $('output', el), mute: $('[data-mute]', el), bar: $('.meter i', el),
    bus: Object.fromEntries($$('[data-bus]', el).map(i => [i.dataset.bus, i])), level: 0
  }));
  const gain = s => s.mute.checked || +s.fader.value <= -40 ? 0 : 10 ** (+s.fader.value / 20);
  const sent = bus => strips.filter(s => gain(s) > 0 && s.bus[bus].checked);
  const hint = $('#hint'), idle = hint.textContent;

  function route() {
    for (const b of ['A1', 'B1', 'B2']) {
      const list = sent(b).map(s => s.name).join(', ') || 'Nothing', dd = $('#out' + b);
      if (dd.textContent !== list) dd.textContent = list;
    }
    const on = (id, b) => sent(b).some(s => s.id === id);
    const msg = on('discord', 'B1') ? 'Discord is on B1: your friends would hear themselves.'
      : on('game', 'B2') ? 'Game is on B2: the game would hear itself.'
      : !sent('B1').some(s => s.id === 'mic') ? 'Mic is off B1: Discord can\'t hear you.'
      : on('mic', 'A1') ? 'Mic is on A1: you hear yourself in your headphones.'
      : on('music', 'B1') ? 'Music is on B1: your friends hear it too.'
      : on('game', 'B1') ? 'Game is on B1: your friends hear it too.' : idle;
    hint.textContent = msg;
    hint.classList.toggle('warn', /would hear|can't/.test(msg));
  }
  function label(s) {
    const v = +s.fader.value, t = v <= -40 ? 'off' : (v > 0 ? '+' : '') + v.toFixed(1) + ' dB';
    s.out.textContent = t;
    s.fader.setAttribute('aria-valuetext', t);
    s.fader.style.setProperty('--p', (v + 40) / 52);
  }
  for (const s of strips) {
    s.fader.addEventListener('input', () => { label(s); route(); still(); });
    s.fader.addEventListener('dblclick', () => { s.fader.value = 0; label(s); route(); still(); });
    s.el.addEventListener('change', () => { route(); still(); });
    label(s);
  }

  // made-up signals, so the meters have something to show
  const shape = {
    mic: f => Math.exp(-(((f - .3) / .2) ** 2)) + .55 * Math.exp(-(((f - .62) / .12) ** 2)),
    game: f => Math.exp(-(((f - .1) / .16) ** 2)) + .3,
    discord: f => Math.exp(-(((f - .36) / .18) ** 2)),
    music: f => .95 - .55 * f,
    sounds: f => Math.exp(-(((f - .55) / .24) ** 2))
  };
  const env = {
    mic: t => Math.max(0, Math.sin(t * 1.1) + .45) * (.55 + .45 * Math.abs(Math.sin(t * 8.3))),
    game: t => .35 + .4 * Math.abs(Math.sin(t * .7) * Math.sin(t * 2.9)),
    discord: t => Math.max(0, Math.sin(t * 1.1 + 2.8) + .3) * (.5 + .5 * Math.abs(Math.sin(t * 7.1))),
    music: t => .45 + .4 * Math.exp(-((t * 2.2) % 1) * 4),
    sounds: t => Math.max(0, Math.sin(t * .55 + 1) - .35) * (.7 + .3 * Math.sin(t * 11))
  };
  const cv = $('#spectrum'), cx = cv.getContext('2d'), BARS = 44, ROWS = 18;
  const bins = new Float32Array(BARS), peaks = new Float32Array(BARS);

  function frame(t) {
    for (const s of strips) {
      const l = Math.min(1.1, env[s.id](t) * .85 * gain(s));
      s.level += (l - s.level) * (l > s.level ? .6 : .18);
      s.bar.style.setProperty('--l', (1 - Math.min(1, s.level)).toFixed(3));
    }
    const on = sent('B1');
    const w = cv.width, h = cv.height, bw = w / BARS, rh = h / ROWS;
    cx.clearRect(0, 0, w, h);
    for (let i = 0; i < BARS; i++) {
      const f = i / (BARS - 1);
      let v = 0;
      for (const s of on) v += s.level * shape[s.id](f) * (.75 + .25 * Math.sin(t * 9 + i * 1.7) * Math.cos(t * 5 - i * 2.3));
      v = Math.min(1, v * .85);
      bins[i] += (v - bins[i]) * (v > bins[i] ? .7 : .22);
      peaks[i] = Math.max(bins[i], peaks[i] - .012);
      const lit = Math.round(bins[i] * ROWS), pk = Math.round(peaks[i] * ROWS);
      for (let r = 0; r < ROWS; r++) {
        const hot = r > ROWS * .88, warm = r > ROWS * .68;
        if (r < lit) cx.fillStyle = hot ? '#ff4b55' : warm ? '#f2a33a' : '#27d3c3';
        else if (r === pk && pk > 0) cx.fillStyle = '#f2a33a';
        else cx.fillStyle = 'rgba(39,211,195,.07)';
        cx.fillRect(i * bw + 1, h - (r + 1) * rh + 1, bw - 2.5, rh - 2);
      }
    }
  }
  let raf = 0, last = 0, seen = true, held = reduced.matches;
  const loop = now => {
    raf = 0;
    if (now - last > 30) { last = now; frame(now / 1000); }
    run();
  };
  const run = () => { if (!raf && seen && !held && !document.hidden) raf = requestAnimationFrame(loop); };
  const still = () => { if (held) for (let i = 0; i < 30; i++) frame(1.4); };   // held: jump to a settled picture
  const hold = $('#hold');
  const setHold = h => { held = h; hold.setAttribute('aria-pressed', h); hold.classList.toggle('lit-amber', h); h ? still() : run(); };
  hold.addEventListener('click', () => setHold(!held));
  reduced.addEventListener('change', e => setHold(e.matches));
  document.addEventListener('visibilitychange', run);
  new IntersectionObserver(e => { seen = e[0].isIntersecting; run(); }).observe($('#console'));
  route();
  setHold(held);

  // ---- pads: light up for a while, like a playing sound. Silent.
  const playing = new Map(), count = $('#playing');
  const tell = () => { count.textContent = playing.size + ' playing'; };
  function stop(p) {
    clearTimeout(playing.get(p));
    playing.delete(p);
    p.classList.remove('on');
    p.setAttribute('aria-pressed', 'false');
    tell();
  }
  for (const p of $$('.pad')) p.addEventListener('click', () => {
    if (playing.has(p)) return stop(p);
    const s = +p.dataset.s, loops = !!$('em', p);
    p.style.setProperty('--dur', s + 's');
    p.classList.add('on');
    p.setAttribute('aria-pressed', 'true');
    playing.set(p, loops ? 0 : setTimeout(() => stop(p), s * 1000));
    tell();
  });
  $('#stopall').addEventListener('click', () => [...playing.keys()].forEach(stop));

  // ---- toolbar tab for the section on screen
  const tabs = new Map($$('.tabs a').map(a => [a.hash.slice(1), a]));
  const io = new IntersectionObserver(es => {
    for (const e of es) if (e.isIntersecting) {
      tabs.forEach(a => a.removeAttribute('aria-current'));
      const a = e.target.id === 'vx' ? tabs.get('fx') : tabs.get(e.target.id);
      if (!a) continue;   // above the first section: no tab lit
      a.setAttribute('aria-current', 'true');
      const nav = a.parentElement;
      if (nav.scrollWidth > nav.clientWidth) nav.scrollLeft = a.offsetLeft - nav.offsetLeft - 60;
    }
  }, { rootMargin: '-45% 0px -50% 0px' });
  for (const el of $$('main > section')) io.observe(el);
})();
