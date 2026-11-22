#!/usr/bin/env node
// Generates the Stream Deck key images / icons for the VoxDeck plugin: dark graphite hardware keys with an LED,
// in the style of VoxDeck's own UI. Plain Node, no dependencies:   node tools/make-icons.js
// The PNGs are committed, so you only need this to change the artwork.
'use strict';
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const OUT = path.join(__dirname, '..', 'com.cuppax.voxdeck.sdPlugin', 'images');

// ---------------------------------------------------------------- tiny PNG writer
const crcTable = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
function crc32(buf) { let c = 0xffffffff; for (let i = 0; i < buf.length; i++) c = crcTable[(c ^ buf[i]) & 0xff] ^ (c >>> 8); return (c ^ 0xffffffff) >>> 0; }
function chunk(type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(type), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td));
  return Buffer.concat([len, td, crc]);
}
function png(w, h, rgba) {
  const raw = Buffer.alloc((w * 4 + 1) * h);
  for (let y = 0; y < h; y++) { raw[y * (w * 4 + 1)] = 0; rgba.copy(raw, y * (w * 4 + 1) + 1, y * w * 4, (y + 1) * w * 4); }
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 6;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]);
}

// ---------------------------------------------------------------- a small software renderer (unit square, supersampled)
const hex = (s) => [parseInt(s.slice(1, 3), 16) / 255, parseInt(s.slice(3, 5), 16) / 255, parseInt(s.slice(5, 7), 16) / 255];
const C = {
  teal: hex('#27d3c3'), amber: hex('#ffae2a'), red: hex('#ff4b55'), green: hex('#6ee06a'), white: hex('#e4e7ec'), dim: hex('#8e95a3'),
  top: hex('#3d4148'), bottom: hex('#202328'), edge: hex('#0b0c0e'), well: hex('#0c0d0f'),
};
const mix = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];

class Canvas {
  constructor(size, ss = 4) { this.n = size * ss; this.size = size; this.ss = ss; this.px = new Float32Array(this.n * this.n * 4); }
  // fill every pixel where inside(x, y) (unit coordinates) is true; colour may be a function of (x, y)
  fill(inside, colour, alpha = 1) {
    const n = this.n;
    for (let j = 0; j < n; j++) {
      const y = (j + 0.5) / n;
      for (let i = 0; i < n; i++) {
        const x = (i + 0.5) / n;
        if (!inside(x, y)) continue;
        const c = typeof colour === 'function' ? colour(x, y) : colour;
        const a = alpha * (c[3] === undefined ? 1 : c[3]);
        const o = (j * n + i) * 4, pa = this.px[o + 3], oa = a + pa * (1 - a);
        for (let k = 0; k < 3; k++) this.px[o + k] = oa === 0 ? 0 : (c[k] * a + this.px[o + k] * pa * (1 - a)) / oa;
        this.px[o + 3] = oa;
      }
    }
  }
  toPng() {
    const { n, ss, size } = this, out = Buffer.alloc(size * size * 4);
    for (let j = 0; j < size; j++) for (let i = 0; i < size; i++) {
      let r = 0, g = 0, b = 0, a = 0;
      for (let dy = 0; dy < ss; dy++) for (let dx = 0; dx < ss; dx++) {
        const o = ((j * ss + dy) * n + i * ss + dx) * 4, pa = this.px[o + 3];
        r += this.px[o] * pa; g += this.px[o + 1] * pa; b += this.px[o + 2] * pa; a += pa;
      }
      const o2 = (j * size + i) * 4, cnt = ss * ss;
      out[o2 + 3] = Math.round(255 * a / cnt);
      if (a > 0) { out[o2] = Math.round(255 * r / a); out[o2 + 1] = Math.round(255 * g / a); out[o2 + 2] = Math.round(255 * b / a); }
    }
    return png(size, size, out);
  }
}

// shapes (unit coordinates)
const rrect = (cx, cy, w, h, r) => (x, y) => { const dx = Math.abs(x - cx) - (w / 2 - r), dy = Math.abs(y - cy) - (h / 2 - r); return Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) <= r; };
const circle = (cx, cy, r) => (x, y) => (x - cx) ** 2 + (y - cy) ** 2 <= r * r;
const ring = (cx, cy, r, t, a0 = 0, a1 = Math.PI * 2) => (x, y) => {
  const d = Math.hypot(x - cx, y - cy); if (Math.abs(d - r) > t / 2) return false;
  let a = Math.atan2(y - cy, x - cx); if (a < 0) a += Math.PI * 2; return a >= a0 && a <= a1;
};
const line = (x0, y0, x1, y1, t) => (x, y) => {
  const dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy; let u = ((x - x0) * dx + (y - y0) * dy) / l2; u = Math.max(0, Math.min(1, u));
  return Math.hypot(x - (x0 + u * dx), y - (y0 + u * dy)) <= t / 2;
};
const tri = (ax, ay, bx, by, cx, cy) => (x, y) => {
  const d1 = (x - bx) * (ay - by) - (ax - bx) * (y - by), d2 = (x - cx) * (by - cy) - (bx - cx) * (y - cy), d3 = (x - ax) * (cy - ay) - (cx - ax) * (y - ay);
  return !((d1 < 0 || d2 < 0 || d3 < 0) && (d1 > 0 || d2 > 0 || d3 > 0));
};
const octagon = (cx, cy, r) => (x, y) => { const a = Math.abs(x - cx), b = Math.abs(y - cy); return a <= r && b <= r && a + b <= r * 1.414 * 1.0; };

// the key: graphite tile, bevel, optional LED in the corner
function keyBase(cv, ledColour, ledOn = true) {
  cv.fill(rrect(0.5, 0.5, 1.0, 1.0, 0.16), C.edge);
  cv.fill(rrect(0.5, 0.5, 0.96, 0.96, 0.14), (x, y) => mix(C.top, C.bottom, y));
  cv.fill(rrect(0.5, 0.5, 0.96, 0.96, 0.14), (x, y) => (y < 0.07 ? [1, 1, 1, 0.16] : [0, 0, 0, 0]));             // top bevel highlight
  cv.fill((x, y) => rrect(0.5, 0.5, 0.96, 0.96, 0.14)(x, y) && !rrect(0.5, 0.5, 0.90, 0.90, 0.12)(x, y), [0, 0, 0, 0.35]);   // inner groove
  // faint grain
  cv.fill(rrect(0.5, 0.5, 0.9, 0.9, 0.12), (x, y) => { const v = Math.sin(x * 900) * Math.sin(y * 310); return [1, 1, 1, v > 0.6 ? 0.03 : 0]; });
  if (ledColour) {
    cv.fill(circle(0.84, 0.16, 0.075), C.well);
    if (ledOn) {
      cv.fill(circle(0.84, 0.16, 0.12), [...ledColour, 0.18]);
      cv.fill(circle(0.84, 0.16, 0.055), (x, y) => mix(ledColour.map((v) => Math.min(1, v + 0.35)), ledColour, Math.min(1, Math.hypot(x - 0.84, y - 0.16) / 0.055)));
    } else cv.fill(circle(0.84, 0.16, 0.05), [...ledColour, 0.25]);
  }
}
const glow = (cv, shape, colour, strength = 0.22) => cv.fill(shape, [...colour, strength]);

// ---------------------------------------------------------------- glyphs
function glyphMic(cv, colour, dim) {
  cv.fill(rrect(0.5, 0.38, 0.2, 0.36, 0.1), (x, y) => mix(colour.map((v) => Math.min(1, v + 0.2)), colour, (y - 0.2) / 0.36));
  cv.fill(ring(0.5, 0.42, 0.17, 0.04, 0, Math.PI), colour);
  cv.fill(rrect(0.5, 0.67, 0.04, 0.1, 0.01), colour);
  cv.fill(rrect(0.5, 0.74, 0.22, 0.04, 0.02), colour);
  for (let i = 0; i < 4; i++) cv.fill(rrect(0.5, 0.27 + i * 0.07, 0.12, 0.008, 0.004), [0, 0, 0, 0.35]);   // grille
  if (dim) glow(cv, circle(0.5, 0.45, 0.4), colour, 0.05);
}
function glyphGrid(cv, lit, colour, playing) {
  // a 3 x 3 pad grid with the middle one lit and a play triangle
  for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) {
    const cx = 0.27 + c * 0.23, cy = 0.31 + r * 0.23, mid = r === 1 && c === 1;
    cv.fill(rrect(cx, cy, 0.19, 0.19, 0.04), mid && lit ? colour : playing ? mix(C.bottom, colour, 0.35) : [0.17, 0.19, 0.22]);
    if (mid && lit) glow(cv, rrect(cx, cy, 0.3, 0.3, 0.08), colour, 0.2);
  }
  cv.fill(tri(0.44, 0.40, 0.44, 0.60, 0.60, 0.50), lit ? C.edge : [0.4, 0.43, 0.48]);
}
function glyphStop(cv, colour) {
  for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) if (!(r === 1 && c === 1)) cv.fill(rrect(0.27 + c * 0.23, 0.31 + r * 0.23, 0.19, 0.19, 0.04), [0.17, 0.19, 0.22]);
  glow(cv, rrect(0.5, 0.54, 0.46, 0.46, 0.08), colour, 0.2);
  cv.fill(rrect(0.5, 0.54, 0.34, 0.34, 0.05), (x, y) => mix(colour.map((v) => Math.min(1, v + 0.2)), colour, (y - 0.37) / 0.34));
}
function glyphWaves(cv, colour) {
  for (const s of [-1, 1]) for (let i = 0; i < 2; i++) cv.fill(ring(0.5 + s * 0.0, 0.42, 0.28 + i * 0.09, 0.03, s > 0 ? -0.9 + Math.PI * 2 : Math.PI - 0.9, s > 0 ? Math.PI * 2 : Math.PI + 0.9), [...colour, 0.9 - i * 0.35]);
}
function glyphRoute(cv, on, colour) {
  cv.fill(circle(0.24, 0.52, 0.085), on ? colour : [0.3, 0.33, 0.38]);
  cv.fill(circle(0.76, 0.52, 0.085), on ? colour : [0.3, 0.33, 0.38]);
  if (on) { cv.fill(line(0.3, 0.52, 0.7, 0.52, 0.05), colour); glow(cv, line(0.3, 0.52, 0.7, 0.52, 0.14), colour, 0.18); }
  else { cv.fill(line(0.31, 0.52, 0.45, 0.52, 0.045), [0.3, 0.33, 0.38]); cv.fill(line(0.55, 0.52, 0.69, 0.52, 0.045), [0.3, 0.33, 0.38]); cv.fill(line(0.45, 0.52, 0.55, 0.38, 0.045), [0.3, 0.33, 0.38]); }
  cv.fill(rrect(0.5, 0.78, 0.4, 0.05, 0.02), [0.17, 0.19, 0.22]);
  cv.fill(rrect(on ? 0.62 : 0.38, 0.78, 0.16, 0.05, 0.02), on ? colour : C.dim);
}
function glyphScene(cv, colour) {
  const cols = [C.teal, C.amber, C.green, [0.55, 0.45, 0.88]];
  for (let r = 0; r < 2; r++) for (let c = 0; c < 2; c++) {
    const i = r * 2 + c, cx = 0.35 + c * 0.3, cy = 0.4 + r * 0.27;
    cv.fill(rrect(cx, cy, 0.25, 0.22, 0.04), i === 0 ? cols[0] : mix(C.bottom, cols[i], 0.45));
  }
  cv.fill(rrect(0.5, 0.17, 0.56, 0.07, 0.02), [0.3, 0.33, 0.38]);
}
function glyphPanic(cv) {
  cv.fill(octagon(0.5, 0.5, 0.34), (x, y) => mix(C.red.map((v) => Math.min(1, v + 0.1)), C.red.map((v) => v * 0.7), (y - 0.16) / 0.68));
  glow(cv, octagon(0.5, 0.5, 0.42), C.red, 0.16);
  cv.fill(rrect(0.5, 0.42, 0.075, 0.26, 0.03), C.white);
  cv.fill(circle(0.5, 0.67, 0.045), C.white);
}

function key(draw, ledColour, ledOn) { const make = (size) => { const cv = new Canvas(size); keyBase(cv, ledColour, ledOn); draw(cv); return cv.toPng(); }; return make; }

// ---------------------------------------------------------------- outputs
const files = {};
const add = (name, make) => { files[name + '.png'] = make(72); files[name + '@2x.png'] = make(144); };

// key images (72 / 144)
add('keys/pad', key((cv) => glyphGrid(cv, true, C.teal, false), C.teal, false));
add('keys/pad-playing', key((cv) => glyphGrid(cv, true, C.green, true), C.green, true));
add('keys/stopall', key((cv) => glyphStop(cv, C.amber), C.amber, false));
add('keys/mic-live', key((cv) => glyphMic(cv, C.green), C.green, true));
add('keys/mic-muted', key((cv) => { glyphMic(cv, [0.55, 0.3, 0.33], true); cv.fill(line(0.24, 0.2, 0.76, 0.8, 0.07), C.red); glow(cv, line(0.24, 0.2, 0.76, 0.8, 0.16), C.red, 0.2); }, C.red, true));
add('keys/ptt', key((cv) => { glyphMic(cv, C.teal); glyphWaves(cv, C.teal); }, C.teal, false));
add('keys/ptt-live', key((cv) => { glyphMic(cv, C.green); glyphWaves(cv, C.green); }, C.green, true));
add('keys/route-off', key((cv) => glyphRoute(cv, false), C.dim, false));
add('keys/route-on', key((cv) => glyphRoute(cv, true, C.amber), C.amber, true));
add('keys/scene', key((cv) => glyphScene(cv), C.teal, false));
add('keys/panic', key((cv) => glyphPanic(cv), C.red, true));

// action-list icons (20 / 40): white glyphs on transparent
function flat(draw) { return (size) => { const cv = new Canvas(size); draw(cv); return cv.toPng(); }; }
const W = [0.9, 0.92, 0.95];
const addIcon = (name, draw) => { files[name + '.png'] = flat(draw)(20); files[name + '@2x.png'] = flat(draw)(40); };
addIcon('actions/pad', (cv) => { for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) cv.fill(rrect(0.2 + c * 0.3, 0.2 + r * 0.3, 0.24, 0.24, 0.05), W); });
addIcon('actions/stopall', (cv) => cv.fill(rrect(0.5, 0.5, 0.62, 0.62, 0.08), W));
addIcon('actions/micmute', (cv) => { cv.fill(rrect(0.5, 0.35, 0.3, 0.46, 0.15), W); cv.fill(ring(0.5, 0.42, 0.25, 0.07, 0, Math.PI), W); cv.fill(rrect(0.5, 0.82, 0.3, 0.07, 0.02), W); cv.fill(rrect(0.5, 0.72, 0.07, 0.14, 0.01), W); });
addIcon('actions/ptt', (cv) => { cv.fill(rrect(0.5, 0.35, 0.26, 0.42, 0.13), W); cv.fill(ring(0.5, 0.42, 0.22, 0.06, 0, Math.PI), W); cv.fill(rrect(0.5, 0.82, 0.26, 0.07, 0.02), W); cv.fill(ring(0.5, 0.4, 0.42, 0.05, -0.8 + Math.PI * 2, Math.PI * 2), W); cv.fill(ring(0.5, 0.4, 0.42, 0.05, Math.PI - 0.8, Math.PI + 0.8), W); });
addIcon('actions/route', (cv) => { cv.fill(circle(0.18, 0.5, 0.13), W); cv.fill(circle(0.82, 0.5, 0.13), W); cv.fill(line(0.25, 0.5, 0.75, 0.5, 0.08), W); });
addIcon('actions/scene', (cv) => { for (let r = 0; r < 2; r++) for (let c = 0; c < 2; c++) cv.fill(rrect(0.3 + c * 0.4, 0.38 + r * 0.34, 0.34, 0.28, 0.05), W); cv.fill(rrect(0.5, 0.1, 0.74, 0.09, 0.03), W); });
addIcon('actions/panic', (cv) => { cv.fill(octagon(0.5, 0.5, 0.46), W); cv.fill(rrect(0.5, 0.42, 0.1, 0.32, 0.03), [0, 0, 0]); cv.fill(circle(0.5, 0.72, 0.06), [0, 0, 0]); });
// category icon (28 / 56) and plugin icon (256 / 512): the VoxDeck "V" of LED bars on a graphite tile
function logo(cv) {
  cv.fill(rrect(0.5, 0.5, 0.96, 0.96, 0.2), C.edge);
  cv.fill(rrect(0.5, 0.5, 0.92, 0.92, 0.18), (x, y) => mix(C.top, C.bottom, y));
  cv.fill(rrect(0.5, 0.5, 0.92, 0.92, 0.18), (x, y) => (y < 0.05 ? [1, 1, 1, 0.18] : [0, 0, 0, 0]));
  const cols = [C.teal, C.teal, C.amber, C.amber];
  for (let i = 0; i < 5; i++) {
    const x = 0.2 + i * 0.15, top = 0.22 + Math.abs(i - 2) * -0.0 + (i === 2 ? 0.36 : i === 1 || i === 3 ? 0.18 : 0.0), colr = i < 2 ? C.teal : i === 2 ? C.white : C.amber;
    cv.fill(rrect(x, (top + 0.78) / 2, 0.095, 0.78 - top, 0.03), (xx, yy) => mix(colr.map((v) => Math.min(1, v + 0.25)), colr.map((v) => v * 0.7), (yy - top) / (0.78 - top)));
  }
  void cols;
}
files['category.png'] = (() => { const cv = new Canvas(28); logo(cv); return cv.toPng(); })();
files['category@2x.png'] = (() => { const cv = new Canvas(56); logo(cv); return cv.toPng(); })();
files['plugin.png'] = (() => { const cv = new Canvas(256, 2); logo(cv); return cv.toPng(); })();
files['plugin@2x.png'] = (() => { const cv = new Canvas(512, 2); logo(cv); return cv.toPng(); })();

for (const [name, data] of Object.entries(files)) {
  const f = path.join(OUT, name);
  fs.mkdirSync(path.dirname(f), { recursive: true });
  fs.writeFileSync(f, data);
}
console.log('wrote ' + Object.keys(files).length + ' images to ' + OUT);
