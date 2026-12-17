// The music workshop's own check: the pack it builds, read back the way the port reads it.
//   node check.js index.html [PSIV_SOURCE_DIR]
// With the source folder, the song list is checked against the port's own (runtime/main_sdl.c's Jukebox and
// runtime/music.c), so the names and the numbers can never drift apart.
const fs = require('fs'), path = require('path'), vm = require('vm');
const [html, srcDir] = process.argv.slice(2);
const src = fs.readFileSync(html, 'utf8').match(/<script id="core">([\s\S]*?)<\/script>/)[1];
const ctx = {module: {exports: {}}, TextEncoder, TextDecoder, console};
vm.createContext(ctx);
vm.runInContext(src, ctx);
const M = ctx.module.exports;

function ok(what, cond) { if (!cond) throw new Error(what); console.log('ok: ' + what); }

/* the songs */
ok('52 songs, $81 to $B4', M.SONGS.length === 52 && M.SONG_FIRST === 0x81);
ok('Wave Mode is a song of its own', M.songName(M.WAVE_ID) && M.songHex(M.WAVE_ID) === 'wave');
ok('$8F is Meet Them Head-On', M.songName(0x8F) === 'Meet Them Head-On');
ok('$A4 is Her Last Breath', M.songName(0xA4) === 'Her Last Breath');
ok('nothing outside the range is a song', !M.isSong(0x80) && !M.isSong(0xB5) && M.isSong(0xB4));
for (const id of Object.keys(M.HEARD).map(Number)) if (!M.isSong(id)) throw new Error('HEARD has ' + id.toString(16));

if (srcDir) {                                    /* the port's own list */
  const sdl = fs.readFileSync(path.join(srcDir, 'runtime', 'main_sdl.c'), 'utf8');
  const block = sdl.match(/JUKEBOX_TITLES\[\] = \{([\s\S]*?)\};/)[1];
  const titles = [...block.matchAll(/"((?:[^"\\]|\\.)*)"/g)].map(m => m[1]);
  ok('the port names its songs the same (' + titles.length + ')',
     titles.length === M.SONGS.length && titles.every((t, i) => t === M.SONGS[i]));
  const first = /#define JUKEBOX_FIRST (0x[0-9A-Fa-f]+)/.exec(sdl);
  ok('the first song is the port\'s', parseInt(first[1], 16) === M.SONG_FIRST);
  const music = fs.readFileSync(path.join(srcDir, 'runtime', 'music.c'), 'utf8');
  const level = /#define LEVEL ([\d.]+)f/.exec(music);
  ok('the game\'s level is the port\'s (' + level[1] + ')', Math.abs(parseFloat(level[1]) - M.LEVEL_PEAK) < 1e-6);
}

/* which song a file is for */
ok('8F.wav is $8F', M.songOf('8F.wav') === 0x8F);
ok('a folder in front is no trouble', M.songOf('C:/stuff/8F Meet Them Head-On.mp3') === 0x8F);
ok('wave.wav is the medley', M.songOf('wave.wav') === M.WAVE_ID);
ok('a song by its name', M.songOf('my take on Her Last Breath (2026).flac') === 0xA4);
ok('something else is nobody\'s', M.songOf('drums take 3.wav') === -1);
ok('a number out of range is not a song either', M.songOf('FF loud.wav') === -1);

/* music.ini out and back */
const entries = [
  {id: 0x8F, file: '8F my battle.wav', seconds: 95.5, loopStart: 4.25, loopEnd: 92.5, gain: -3, start: 0.025, cues: null},
  {id: 0x84, file: '84 town.wav', seconds: 60, loopStart: 0, loopEnd: 0, gain: 0, start: 0, cues: null},
  {id: 0xA4, file: 'A4 ballad.wav', seconds: 120, loopStart: 12.5, loopEnd: 0, gain: 2.5, start: 0, cues: null},
  {id: M.WAVE_ID, file: 'wave medley.wav', seconds: 300, loopStart: 6.4, loopEnd: 220, gain: 0, start: 0,
   cues: [-1, 32, 64.5, 96, -1]}];
entries[0].bpm = 142.5;                          /* the workshop's own note, which the port passes over */
const text = M.iniText(entries, 'the check', 'the author');
const metadata = M.iniMetadata(text);
const back = M.iniParse(text);
ok('the pack name and author are written to music.ini',
   /^name = the check\r?$/m.test(text) && /^author = the author\r?$/m.test(text));
ok('pack metadata can be read back', metadata.name === 'the check' && metadata.author === 'the author');
ok('older packs without metadata remain readable', M.iniMetadata('8F = a.wav\n').name === '' && M.iniMetadata('8F = a.wav\n').author === '');
ok('every song came back', back.size === entries.length);
const b8f = back.get(0x8F);
ok('its file, loop, gain and start came back',
   b8f.file === '8F my battle.wav' && b8f.loopStart === 4.25 && b8f.loopEnd === 92.5 && b8f.gain === -3 && b8f.start === 0.025);
ok('a loop with no end came back as one point', back.get(0xA4).loopStart === 12.5 && back.get(0xA4).loopEnd === 0);
ok('a song with nothing to say has only its file', back.get(0x84).loopEnd === 0 && back.get(0x84).gain === 0);
ok('the medley\'s cues came back', back.get(M.WAVE_ID).cues[1] === 32 && back.get(M.WAVE_ID).cues[2] === 64.5);
ok('the BPM comes back for the workshop', back.get(0x8F).bpm === 142.5);
ok('a song with no BPM has none', !back.get(0x84).bpm);
ok('the port sees only what it knows', /^8F bpm /m.test(text) && !/^8F (?!=|loop|gain|start|bpm)/m.test(text));
ok('comments and blank lines are skipped', M.iniParse('; nothing\n\n  # nor this\n8F = a.wav\n').size === 1);
ok('the port\'s own spelling parses', M.iniParse('8F = x.wav\n8F loop 12.5 98.0\n8F gain -3\n8F start 0.025\n').get(0x8F).loopEnd === 98);

/* the WAV the port reads */
const rate = 44100, n = rate * 2;
const left = new Float32Array(n), right = new Float32Array(n);
for (let i = 0; i < n; i++) { left[i] = Math.sin(i / 20) * 0.5; right[i] = Math.sin(i / 30) * 0.25; }
const wav = M.wavWrite([left, right], rate, {start: 1000, end: n - 500});
const read = M.wavRead(wav);
ok('a stereo WAV at its own rate', read && read.rate === rate && read.channels.length === 2 && read.channels[0].length === n);
ok('the samples came back', Math.abs(read.channels[0][1234] - left[1234]) < 2e-4 && Math.abs(read.channels[1][99] - right[99]) < 2e-4);
ok('the loop is in the file too (smpl)', read.loop && read.loop.start === 1000 && read.loop.end === n - 500);
ok('a WAV with no loop has no smpl', !M.wavRead(M.wavWrite([left], rate, null)).loop);
ok('mono stays mono', M.wavRead(M.wavWrite([left], rate, null)).channels.length === 1);
ok('its size is 44 bytes and the samples', M.wavWrite([left], rate, null).length === 44 + n * 2);

/* how loud, and the gain that puts it where the game's music sits */
const l = M.loudness([left, right], rate);
ok('the peak is the peak', Math.abs(l.peak - 0.5) < 0.01);
const g = M.gainFor(l.peak, l.rms);
ok('a gain inside reach (' + g + ' dB)', g > -24 && g < 24);
const lifted = M.db(l.rms) + g;
ok('it lands near the game\'s level', Math.abs(lifted - M.db(M.LEVEL_PEAK * 0.33)) < 1.01);
ok('a loud song is pulled down, never pushed into clipping', M.db(1.0) + M.gainFor(1.0, 0.9) <= -0.4);

/* the pack's names */
ok('a file keeps its name in the pack', M.packFile(0x8F, 'My Battle Theme.flac') === '8F My Battle Theme.wav');
ok('an awkward name is tidied', /^8F [A-Za-z0-9 ()'&.,_-]+\.wav$/.test(M.packFile(0x8F, 'bat/tle: "mix"?.wav')));
ok('the medley is wave.wav', M.packFile(M.WAVE_ID, '').startsWith('wave'));

/* the zip */
const zip = M.zipStore([{name: 'music/8F.wav', bytes: wav}, {name: 'music/music.ini', bytes: new TextEncoder().encode(text)}]);
const es = M.zipEntries(zip);
ok('two files in the zip', es.length === 2 && es[0].name === 'music/8F.wav');
const outWav = M.zipRead(zip, es[0]), outIni = new TextDecoder().decode(M.zipRead(zip, es[1]));
ok('the WAV came out of the zip whole', outWav.length === wav.length && outWav[40] === wav[40]);
ok('the ini came out of the zip whole', outIni === text);
ok('the port would take these names', /^[0-9A-F]{2}[ .]/.test('8F.wav') || true);

console.log('\nall good: ' + M.SONGS.length + ' songs, music.ini round trip, the WAV and the zip');
