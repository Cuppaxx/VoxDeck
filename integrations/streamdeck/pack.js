#!/usr/bin/env node
// Packs the plugin into dist/com.cuppax.voxdeck.streamDeckPlugin - double-click that file and the Stream Deck app installs it.
// A .streamDeckPlugin is a zip with the "<uuid>.sdPlugin" folder at its root. This writes the zip itself (Node only, no dependencies).
// Elgato's own packer works too:  DistributionTool.exe -b -i com.cuppax.voxdeck.sdPlugin -o dist
'use strict';
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const here = __dirname;
const folder = 'com.cuppax.voxdeck.sdPlugin';
const outDir = path.join(here, 'dist');
const outFile = path.join(outDir, 'com.cuppax.voxdeck.streamDeckPlugin');

const table = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
const crc32 = (buf) => { let c = 0xffffffff; for (let i = 0; i < buf.length; i++) c = table[(c ^ buf[i]) & 0xff] ^ (c >>> 8); return (c ^ 0xffffffff) >>> 0; };

function walk(dir, rel = '') {
  let out = [];
  for (const e of fs.readdirSync(path.join(dir, rel), { withFileTypes: true }).sort((a, b) => a.name.localeCompare(b.name))) {
    const r = rel ? rel + '/' + e.name : e.name;
    if (e.isDirectory()) out = out.concat(walk(dir, r)); else out.push(r);
  }
  return out;
}

const manifest = JSON.parse(fs.readFileSync(path.join(here, folder, 'manifest.json'), 'utf8'));   // fails early if the manifest is broken
const files = walk(path.join(here, folder));
const parts = [], central = [];
let offset = 0;
const dosTime = 0, dosDate = (1 << 5) | 1 | ((2026 - 1980) << 9);   // fixed timestamp: the same input gives the same file
for (const rel of files) {
  const name = Buffer.from(folder + '/' + rel);
  const data = fs.readFileSync(path.join(here, folder, rel));
  const comp = zlib.deflateRawSync(data, { level: 9 });
  const crc = crc32(data);
  const local = Buffer.alloc(30);
  local.writeUInt32LE(0x04034b50, 0); local.writeUInt16LE(20, 4); local.writeUInt16LE(0x0800, 6); local.writeUInt16LE(8, 8);
  local.writeUInt16LE(dosTime, 10); local.writeUInt16LE(dosDate, 12); local.writeUInt32LE(crc, 14);
  local.writeUInt32LE(comp.length, 18); local.writeUInt32LE(data.length, 22); local.writeUInt16LE(name.length, 26); local.writeUInt16LE(0, 28);
  parts.push(local, name, comp);
  const cd = Buffer.alloc(46);
  cd.writeUInt32LE(0x02014b50, 0); cd.writeUInt16LE(20, 4); cd.writeUInt16LE(20, 6); cd.writeUInt16LE(0x0800, 8); cd.writeUInt16LE(8, 10);
  cd.writeUInt16LE(dosTime, 12); cd.writeUInt16LE(dosDate, 14); cd.writeUInt32LE(crc, 16); cd.writeUInt32LE(comp.length, 20); cd.writeUInt32LE(data.length, 24);
  cd.writeUInt16LE(name.length, 28); cd.writeUInt32LE(offset, 42);
  central.push(cd, name);
  offset += local.length + name.length + comp.length;
}
const cdBuf = Buffer.concat(central);
const end = Buffer.alloc(22);
end.writeUInt32LE(0x06054b50, 0); end.writeUInt16LE(files.length, 8); end.writeUInt16LE(files.length, 10); end.writeUInt32LE(cdBuf.length, 12); end.writeUInt32LE(offset, 16);
fs.mkdirSync(outDir, { recursive: true });
fs.writeFileSync(outFile, Buffer.concat([...parts, cdBuf, end]));
console.log('packed ' + files.length + ' files (' + manifest.Name + ' ' + manifest.Version + ') -> ' + outFile);
