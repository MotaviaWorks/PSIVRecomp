"""The attack film: each enemy's attack as the game plays it, measured, for the sprite workshop to play assembled.

The game draws an attack as two things: the enemy's block of cells takes attack poses (tiles copied in; the
workshop's "acting" poses, attacks.json's `moves`), and separate sprites made of the attack's own art are placed by
the attack routine -- a claw on the body, a bolt flying to the party. This stages every enemy alone, the party
defending round after round, and has the port write what the enemy shows each frame (`psiv_headless --attack-film`:
the body's pose, and each sprite with its tile, size, palette line, flips and place against the block). From those
lines it keeps each distinct attack as steps: how many frames each lasted, the pose, the sprites, and what the
block's cells showed where that was not simply the standing body (a token a cell, packed as runs: '-' nothing
there, '?' its own tile with what no pose has, '#T' another tile T of the enemy's art the game pointed the cell at,
'%T' tile T of the pieces' pool, '&T' tile T of the extra art a few enemies load for the attack's body, '@T'
tile T of its attack's art -- with h / v for flips, and pN the palette line -- else the pose). Numbers only: the
pictures come from each player's own ROM.

  python tools/sprites/attack_film.py stage ROM SAVE HEADLESS OUTDIR [ID ...]   record (a scratch ROM a run, removed)
  python tools/sprites/attack_film.py table OUTDIR                              -> tools/sprites/film.json
  python tools/sprites/attack_table.py                                          -> the table in index.html

Staging follows the lab that measured attacks.json: a formation of the one enemy written over the game's boss
formation data (Kosinski-packed, at BOSS_FORMATION in the USA ROM), the field entered by the bot, a battle forced
by pokes, the party's HP held up by a cheat. SAVE is any battery save with a party. 9,000 frames give about
twenty rounds.
"""
import json, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
BOSS_FORMATION = 0x284F7C          # Battle_BossFormationData (USA)
ENEMIES = 0x9A
FRAMES = 9000


def kosinski(data):
    """the game's Kosinski packing, with every byte written out (no back references)"""
    out = bytearray()
    st = dict(pos=0, bits=0, n=0)

    def new():
        st.update(pos=len(out), bits=0, n=0)
        out.extend(b'\0\0')

    def flush():
        out[st['pos']] = st['bits'] & 255
        out[st['pos'] + 1] = st['bits'] >> 8

    def bit(b):
        st['bits'] |= b << st['n']
        st['n'] += 1
        if st['n'] == 16:
            flush()
            new()

    new()
    for b in data:
        bit(1)
        out.append(b)
    bit(0)
    bit(1)
    out.extend(b'\0\xF0\0')
    flush()
    return bytes(out)


def stage_one(rom, save, exe, outdir, i):
    """one enemy alone, defended against for FRAMES frames; the film into OUTDIR/eXX.jsonl"""
    form = bytes([0, 0xFE, 0, 0, 1, 1, 0, i, 0x14])
    form = (form + b'\xff' * 16)[:16] + b'\xff'
    patched = bytearray(rom)
    packed = kosinski(form)
    patched[BOSS_FORMATION:BOSS_FORMATION + len(packed)] = packed
    rp = os.path.join(outdir, 'e%02x.bin' % i)
    with open(rp, 'wb') as f:
        f.write(patched)
    film = os.path.join(outdir, 'e%02X.jsonl' % i)
    args = [exe, '--rom', rp, '--sram', save, '--frames', str(FRAMES), '--bot', '1:LR:1', '--cheat', 'hp',
            '--attack-film', film]
    for p in ('EC20=00', 'EC21=0C', 'ECA8=00', 'ECA9=00', 'EC27=08', 'ECFC=00'):
        args += ['--poke', '766:' + p]
    for c in range(11):                                   # max HP 9999 for everyone (the cheat keeps them there)
        args += ['--poke', '770:%X=27' % (0xF510 + 0x80 * c), '--poke', '770:%X=0F' % (0xF511 + 0x80 * c)]
    env = dict(os.environ, PSIV_BOT_PLAN='defend')
    try:
        t = subprocess.run(args, capture_output=True, text=True, env=env, timeout=1200)
        rounds = len(re.findall(r'^bot \d+: round', t.stdout, re.M))
        lines = sum(1 for _ in open(film)) if os.path.exists(film) else 0
        print('%02X rounds %d film lines %d' % (i, rounds, lines), flush=True)
    finally:
        os.remove(rp)


def stage(rom_path, save, exe, outdir, ids):
    rom = open(rom_path, 'rb').read()
    os.makedirs(outdir, exist_ok=True)
    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(lambda i: stage_one(rom, save, exe, outdir, i), ids))


def runs(cells):
    """a cell a token (a space between), packed: '0*40 -*30 #1Ch*2 0*38' -- a token, its run"""
    toks = cells.split(' ')
    out, i = [], 0
    while i < len(toks):
        j = i
        while j < len(toks) and toks[j] == toks[i]:
            j += 1
        out.append('%s*%d' % (toks[i], j - i) if j - i > 1 else toks[i])
        i = j
    return ' '.join(out)


def attacks_of(lines):
    """the film's lines (one enemy) cut into attacks: a run of frames with a sprite up or the body acting, each
    kept as steps [frames, pose, sprites] where nothing changed between frames"""
    frames = {}
    for l in lines:
        if not l.strip():
            continue
        d = json.loads(l)
        d['sp'] = [s for s in d['sp'] if s[6] + d['by'] > -32 and s[5] + d['bx'] > -32]   # (parked off the screen: not shown)
        frames[d['f']] = d
    out, cur = [], None
    for f in sorted(frames):
        d = frames[f]
        cells = d.get('cells', '')
        busy = bool(d['sp']) or d['pose'] >= 0 or any(c in cells for c in '-?#@%&')   # (the pieces' own clock is not an attack)
        if cur and f - cur['last'] > 8:                       # a gap: the attack ended
            out.append(cur['steps'])
            cur = None
        if not busy:
            continue
        key = (d['pose'], tuple(tuple(s) for s in d['sp']), d.get('cells', ''))
        if cur is None:
            cur = {'last': f, 'steps': [], 'key': None}
        if cur['key'] == key and f == cur['last'] + 1:
            cur['steps'][-1][0] += 1
        else:
            step = [1, d['pose'], [list(s) for s in d['sp']]]
            if d.get('cells'):
                step.append(runs(d['cells']))
            cur['steps'].append(step)
            cur['key'] = key
        cur['last'] = f
    if cur:
        out.append(cur['steps'])
    return out


def table(outdir):
    films = {}
    for name in sorted(os.listdir(outdir)):
        m = re.match(r'e([0-9A-F]{2})\.jsonl$', name)
        if not m:
            continue
        atts = attacks_of(open(os.path.join(outdir, name), encoding='utf-8'))
        atts = [a for a in atts if any(s[2] for s in a) and sum(s[0] for s in a) >= 6]   # with sprites, and not a flicker
        for a in atts:                                    # an attack is over within 400 frames; after that the enemy just stays as it is
            total = 0
            for i, s in enumerate(a):
                total += s[0]
                if total > 400:
                    del a[i + 1:]
                    break
        for a in atts:                                    # cells the same as the step before: "=" (the page looks back)
            prev = None
            for s in a:
                cells = s[3] if len(s) > 3 else ''
                if cells and cells == prev:
                    s[3] = '='
                else:
                    prev = cells
        if not atts:
            continue
        # the attacks seen, each once: the same sprites in the same order is the same attack (where they fly
        # depends on who was hit, so places are not compared); the first time of each is kept
        kinds, sigs = [], []
        for a in atts:                                    # the same attack: the same poses, sprites and blanks, whatever the timing
            sig = json.dumps([sorted({s[1] for s in a}), sorted({tuple(sp[:4]) for s in a for sp in s[2]}),
                              sorted({s[3] if len(s) > 3 else '' for s in a})])
            if sig not in sigs:
                sigs.append(sig)
                kinds.append(a)
        films[m.group(1)] = kinds[:4]
        print('%s: %d attacks seen, %d of them different; first %d steps, %d frames' % (
            m.group(1), len(atts), len(kinds), len(kinds[0]), sum(s[0] for s in kinds[0])))
    with open(os.path.join(HERE, 'film.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(films, f, separators=(',', ':'))
        f.write('\n')
    print('wrote tools/sprites/film.json: %d enemies' % len(films))


if __name__ == '__main__':
    if len(sys.argv) >= 6 and sys.argv[1] == 'stage':
        ids = [int(x, 16) for x in sys.argv[6:]] or list(range(ENEMIES))
        stage(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], ids)
    elif len(sys.argv) == 3 and sys.argv[1] == 'table':
        table(sys.argv[2])
    else:
        sys.exit(__doc__)
