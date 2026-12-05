// The voice booth's own check: its pages against the voice pack's index.
//   node check.js index.html ROM voices/scenes/scenes.txt
// Every page key the pack names must be one of the booth's pages, and the speaker in each clip's file name
// (line_NN_<who>.wav) the booth's role for that page. Also the sound and zip helpers, round trip.
const fs = require('fs'), vm = require('vm');
const [html, romPath, idxPath] = process.argv.slice(2);
const src = fs.readFileSync(html, 'utf8').match(/<script id="core">([\s\S]*?)<\/script>/)[1];
const ctx = {module: {exports: {}}, TextEncoder, TextDecoder, DecompressionStream, Response, console};
vm.createContext(ctx);
vm.runInContext(src, ctx);
const B = ctx.module.exports;

const rom = B.plainRom(new Uint8Array(fs.readFileSync(romPath)));
if (!rom) throw new Error('not the ROM');
const t0 = Date.now();
const {lines, cues} = B.allCues(rom);
console.log(`${lines.length} lines, ${cues.length} cues in ${Date.now() - t0} ms`);
const byKey = new Map();
for (const c of cues) if (c.kind !== 'battle') for (const p of c.pages) { if (!byKey.has(p.key)) byKey.set(p.key, []); byKey.get(p.key).push(c); }
const roles = new Map();
for (const c of cues) roles.set(c.role, (roles.get(c.role) || 0) + (c.kind === 'battle' ? 0 : 1));
console.log('cues per role:', [...roles.entries()].sort((a, b) => b[1] - a[1]).map(([k, n]) => k + ' ' + n).join(', '));
console.log('narration:', cues.filter(c => c.kind === 'narration').map(c => c.id.slice(2) + ' "' + c.pages[0].text.replace(/\n/g, ' / ').slice(0, 50) + '"').join('\n  '));

const rows = fs.readFileSync(idxPath, 'utf8').split('\n').filter(r => r.trim() && !r.startsWith('#')).map(r => r.replace(/\r$/, '').split('\t'));
let missing = 0, who_bad = 0, total = 0, cueKeys = 0, cueMatch = 0;
const WHO = {principal: 'the-principal', villager: 'crowd'};
for (const [file, key] of rows) {
  if (key.startsWith('@')) { if (!cues.some(c => c.kind === 'narration' && c.key === key)) { console.log('no narration cue for', key); missing++; } continue; }
  total++;
  const hits = byKey.get(key);
  if (!hits) { missing++; if (missing <= 12) console.log('MISSING', file, key); continue; }
  const m = /_([a-z]+)\.wav$/.exec(file);
  if (m && file !== '-') {
    cueKeys++;
    const who = WHO[m[1]] || m[1];
    if (hits.some(c => c.role === who)) cueMatch++;
    else { who_bad++; if (who_bad <= 12) console.log('WHO', file, key, '->', hits.map(c => c.role + ' ' + c.id).join(' | ')); }
  }
}
console.log(`pack pages ${total}: ${missing} missing; clips ${cueKeys}: ${cueMatch} speakers agree, ${who_bad} differ`);
/* the pack's clip spans against the booth's cues: how many clips start where a cue starts */
let starts = 0, clipStarts = 0;
for (const [file, key] of rows) if (file !== '-' && !key.startsWith('@')) { clipStarts++; if ((byKey.get(key) || []).some(c => c.pages[0].key === key)) starts++; }
console.log(`pack clips ${clipStarts}: ${starts} start at a booth cue's first page`);

/* the speakers' faces, out of the ROM */
let faceOk = 0; const faceBad = [];
for (let id = 1; id <= B.FACES; id++) {
  const px = B.portraitPixels(rom, id);
  if (px && px.length === B.FACE_SIZE * B.FACE_SIZE && px.some(v => v)) faceOk++; else faceBad.push(id);
}
console.log(`portraits ${faceOk} of ${B.FACES} read` + (faceBad.length ? ', not read: ' + faceBad.join(', ') : ''));
if (B.portraitPixels(rom, 0) || B.portraitPixels(rom, B.FACES + 1)) throw new Error('a portrait outside the table');
console.log('palette', B.paletteAt(rom, B.FACE_PALETTE).slice(0, 5).map(c => c.join('/')).join('  '));
const roleFaces = new Map();
for (const c of cues) if (c.portrait && !roleFaces.has(c.role)) roleFaces.set(c.role, c.portrait);
const noFace = [...new Set(cues.map(c => c.role))].filter(r => !roleFaces.has(r));
console.log(`roles with a face: ${roleFaces.size}; without: ${noFace.join(', ')}`);

/* the scene's own context: the drawn panels, and the song each cue is read against */
let panelOk = 0, panelPx = 0;
for (let id = 0; id < B.PANELS; id++) {
  const p = B.panelPixels(rom, id);
  if (!p) continue;
  if (p.w < 8 || p.h < 8 || p.w > 320 || p.h > 224 || p.rgba.length !== p.w * p.h * 4) throw new Error('panel ' + id.toString(16) + ' is ' + p.w + 'x' + p.h);
  panelOk++; panelPx += p.w * p.h;
}
console.log(`panels read ${panelOk} of ${B.PANELS} (${Math.round(panelPx / panelOk)} pixels each on average)`);
const place = B.placeMusic(rom);
const scene = cues.filter(c => c.kind === 'scene');
const withPanel = scene.filter(c => c.panel >= 0), setsSong = scene.filter(c => c.music);
const noSong = scene.filter(c => !c.music && !place.has(c.bank));
console.log(`the place's music: ${place.size} banks of ${B.WHERE.length}; cues with a picture up: ${withPanel.length}, `
          + `with a song of their own: ${setsSong.length}, with neither: ${noSong.length} (of ${scene.length})`);
for (const c of withPanel) if (!B.panelPixels(rom, c.panel)) throw new Error(c.id + ' wants panel ' + c.panel.toString(16) + ', which does not read');
for (const c of setsSong) if (!B.songName(c.music)) throw new Error(c.id + ' wants song ' + c.music.toString(16) + ', which has no name');
const piata = (place.get(1) || [])[0];
console.log('Piata is spoken over', B.songName(piata) || '(nothing)', '-- expect Motavia Town');
if (B.songName(piata) !== 'Motavia Town') throw new Error("the place's music is not lining up with its bank");
/* the booth's own table of them: every song in it must be one the ROM says is heard where that bank is spoken,
   and no bank with a place of its own may be missing from it */
for (let b = 1; b <= B.WHERE.length; b++) {
  const table = B.placeSongs(b), read = place.get(b) || [];
  for (const s of table) if (!read.includes(s)) throw new Error('bank ' + b + ' has ' + B.songName(s) + ' in the table, which the ROM does not put there');
  for (const s of read) if (!table.includes(s)) throw new Error('bank ' + b + ' misses ' + B.songName(s) + ', which the ROM says is heard there');
  if (read.length && !table.length) throw new Error('bank ' + b + ' is not in the table');
}
const chosen = [...Array(B.WHERE.length).keys()].map(i => B.placeSongs(i + 1)[0]).filter(Boolean);
console.log('the table: ' + chosen.length + ' banks have a place, ' + chosen.filter((s, i) => s !== (place.get(i + 1) || [])[0]).length
          + ' of them read against another song than the most mapped one');

/* sound helpers */
const rate = 48000, n = rate, data = new Float32Array(n);
for (let i = 0; i < n; i++) data[i] = i < rate * 0.2 || i > rate * 0.8 ? 0 : Math.sin(i / 20) * 0.5;
const wav = B.wavEncode(data, rate), back = B.wavDecode(wav);
if (!back || back.rate !== rate || back.data.length !== n || Math.abs(back.data[rate / 2] - data[rate / 2]) > 1e-3) throw new Error('wav round trip');
const tr = B.trimmed(back.data, rate);
console.log(`trim: ${n} -> ${tr.length} samples (${(tr.length / rate).toFixed(3)} s; expect about 0.78)`);
const lv = B.levelled(tr, 0.89);
let peak = 0; for (const v of lv) peak = Math.max(peak, Math.abs(v));
console.log('level peak', peak.toFixed(3));
const rs = B.resampledLinear(lv, rate, 24000);
console.log('resampled', rs.length, 'samples');
/* zip round trip, stored; and a deflated one from Python's zipfile if given */
const z = B.zipStore([{name: 'a/b.txt', bytes: new TextEncoder().encode('hello')}, {name: 'w.wav', bytes: wav}]);
const ents = B.zipEntries(z);
console.log('zip entries', ents.map(e => e.name + ':' + e.size).join(', '));
fs.writeFileSync('roundtrip.zip', z);
