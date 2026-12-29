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
  python tools/sprites/attack_film.py stage-teams ROM SAVE HEADLESS OUTDIR      record the moves they make together
  python tools/sprites/attack_film.py teams OUTDIR                              -> tools/sprites/teams.json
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
# The moves enemies only make together, each staged as a formation of the game's own has them: its name, how the
# formation begins, and who stands where (the enemy, its place; + $80: in the second palette line). Then whose film is
# taken from it: the enemy, which of those standing it is, which one's art it is drawn with (the mines fly as sprites
# of the ball's), from which tile of it to which, and whether only what is nearest to it (two of a kind, apart).
TEAMS = [
    ('Charge Cannon', '2A 00 00 00 03 02 05', [(0x2A, 0x89), (0x28, 0x14), (0x2A, 0x9F)],
     [(0x28, 1, 1, 0, 999, False), (0x2A, 0, 0, 0, 999, True)]),
    ('Detonation', '28 00 08 8B 03 02 05', [(0x32, 0x09), (0x2D, 0x94), (0x32, 0x1F)],
     [(0x2D, 1, 1, 0, 9, False), (0x32, 0, 1, 9, 999, True)]),
    ('Detonation', '28 00 08 8B 03 02 05', [(0x2C, 0x09), (0x2D, 0x94), (0x2C, 0x1F)], [(0x2C, 0, 1, 9, 999, True)]),
    ('Combine', '30 2A 00 00 02 01 02', [(0x17, 0x09), (0x19, 0x14)], [(0x17, 0, 0, 0, 999, False), (0x19, 1, 1, 0, 999, False)]),
    ('Fusion', '19 00 00 00 02 03 00', [(0x22, 0x8E), (0x22, 0x9A)],   # (the last of it: the Meta Slug they are)
     [(0x22, 0, 0, 0, 999, False), (0x24, 0, 0, 0, 999, False)]),
]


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
    """one enemy alone"""
    stage_form(rom, save, exe, outdir, 'e%02X' % i, bytes([0, 0xFE, 0, 0, 1, 1, 0, i, 0x14]))


def stage_form(rom, save, exe, outdir, name, form):
    """a formation, defended against for FRAMES frames; the film into OUTDIR/NAME.jsonl"""
    form = (form + b'\xff' * 16)[:16] + b'\xff'
    patched = bytearray(rom)
    packed = kosinski(form)
    patched[BOSS_FORMATION:BOSS_FORMATION + len(packed)] = packed
    rp = os.path.join(outdir, name + '.bin')
    with open(rp, 'wb') as f:
        f.write(patched)
    film = os.path.join(outdir, name + '.jsonl')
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
        print('%s rounds %d film lines %d' % (name, rounds, lines), flush=True)
    finally:
        os.remove(rp)


def stage(rom_path, save, exe, outdir, ids):
    rom = open(rom_path, 'rb').read()
    os.makedirs(outdir, exist_ok=True)
    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(lambda i: stage_one(rom, save, exe, outdir, i), ids))


def stage_teams(rom_path, save, exe, outdir):
    rom = open(rom_path, 'rb').read()
    os.makedirs(outdir, exist_ok=True)
    forms = [bytes.fromhex(t[1]) + bytes(sum(t[2], ())) for t in TEAMS]
    with ThreadPoolExecutor(max_workers=5) as pool:
        list(pool.map(lambda n: stage_form(rom, save, exe, outdir, 't%d' % n, forms[n]), range(len(TEAMS))))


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


def thin(steps):
    """steps where only the places differ, none under 3 frames: pieces gliding, told in fewer"""
    out = []
    for s in steps:
        what = lambda x: (x[1], [sp[:5] for sp in x[2]], x[3:])
        if out and out[-1][0] < 3 and what(out[-1]) == what(s):
            out[-1] = [out[-1][0] + s[0]] + s[1:]
        else:
            out.append(s)
    return out


def fewer(steps, times=3):
    """a flicker (the same few steps round and round) no more than `times` round"""
    out, i = [], 0
    while i < len(steps):
        for p in (2, 3, 4):
            n = 1
            while all(i + n * p + q < len(steps) and steps[i + n * p + q][1:] == steps[i + q][1:] for q in range(p)):
                n += 1
            if n > times:
                out += steps[i:i + times * p]
                i += n * p
                break
        else:
            out.append(steps[i])
            i += 1
    return out


def team_film(lines, team, who):
    """an enemy's part in a move made together: {name, film, fx, colours}, as film.json and attacks.json have its own.
    The film is the time it takes the most pieces it is never drawn with alone."""
    enemy, me, other, lo, hi, near = who
    frames, there = {}, [e for e, _ in team[2]]
    there[me] = enemy
    for l in lines:
        if l.strip():
            d = json.loads(l)
            if d['id'] == there[d['k']]:                  # (not what they have become)
                frames.setdefault(d['f'], {})[d['k']] = d
    at = {}                                               # where each stands (all are in the film as they come in)
    for f in sorted(frames):
        for k, d in frames[f].items():
            at.setdefault(k, (d['bx'], d['by']))
    second = [bool(place & 0x80) for _, place in team[2]]
    kind = [k for k, (e, _) in enumerate(team[2]) if e == enemy]
    w = next(d['w'] for f in frames.values() for d in f.values() if d['id'] == enemy)   # (cells)
    out, cram = [], {}
    for f in sorted(frames):
        mine, art = frames[f].get(me), frames[f].get(other)
        d = dict(mine or {'f': f, 'k': me, 'id': enemy, 'pose': -1, 'cells': '', 'bx': at[me][0], 'by': at[me][1]}, sp=[])
        for tile, size, line, flips, prio, x, y in (art or {'sp': []})['sp']:
            middle = x + art['bx'] + ((size >> 2) + 1) * 4
            if not lo <= tile < hi or near and min(kind, key=lambda k: abs(middle - at[k][0] - w * 4)) != me:
                continue
            own = 1 if second[other] and line == 2 else line     # (its own colours are line 1, wherever it stands)
            d['sp'].append([tile, size, own, flips, prio, x + art['bx'] - d['bx'], y + art['by'] - d['by']])
            for own_, l in ((own, line), (1, 2 if second[me] else 1)):
                cram.setdefault(own_, {}).setdefault(art['c%d' % l], set()).add(f)
        if mine or d['sp']:
            out.append(json.dumps(d))
    alone = {(p[0], p[1]) for p in json.load(open(os.path.join(HERE, 'attacks.json'))).get('%02X' % enemy, {}).get('fx', [])}
    pieces = lambda a: [list(p) for p in dict.fromkeys(tuple(sp[:3]) for s in a for sp in s[2])]
    film = max(attacks_of(out), key=lambda a: sum((p[0], p[1]) not in alone for p in pieces(a)))
    if film[-1][0] > 30:                                  # (gone, or standing by, after its last piece)
        film[-1][0] = 30
    fx = pieces(film)
    body = next((d['body'] for f in frames.values() for k, d in f.items() if k == me), -1)
    cells = [c for s in film for c in [s[3] if len(s) > 3 else ''] if '&' in c]
    if body >= 0 and cells:                               # the extra art its cells are pointed at: a piece laid out as they are
        flat = [t for r in cells[0].split(' ') for t, _, n in [r.partition('*')] for _ in range(int(n or 1))]
        where = {(i // w, i % w): int(t[1:], 16) for i, t in enumerate(flat) if re.match(r'&[0-9A-F]+$', t)}
        rows, cols = sorted({r for r, _ in where}), sorted({c for _, c in where})
        fx.append([body, len(cols), 1, [where.get((r, c), -1) for r in range(rows[0], rows[-1] + 1) for c in range(cols[0], cols[-1] + 1)]])
    colours = {str(l): max(v, key=lambda c: len(v[c])).split(' ') for l, v in sorted(cram.items())}
    film, prev = fewer(thin(film)), None
    for s in film:                                        # cells the same as the step before: "=" (the page looks back)
        if len(s) > 3 and s[3] == prev:
            s[3] = '='
        else:
            prev = s[3] if len(s) > 3 else None
    return {'name': team[0], 'film': film, 'fx': fx, 'colours': colours}


def teams(outdir):
    out = {}
    for n, team in enumerate(TEAMS):
        lines = open(os.path.join(outdir, 't%d.jsonl' % n), encoding='utf-8').read().splitlines()
        for who in team[3]:
            t = out['%02X' % who[0]] = team_film(lines, team, who)
            print('%02X: %s, %d steps, %d frames, %d pieces' % (who[0], t['name'], len(t['film']), sum(s[0] for s in t['film']), len(t['fx'])))
    with open(os.path.join(HERE, 'teams.json'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('{\n' + ',\n'.join('"%s": %s' % (k, json.dumps(v, separators=(',', ':'))) for k, v in sorted(out.items())) + '\n}\n')


if __name__ == '__main__':
    if len(sys.argv) >= 6 and sys.argv[1] == 'stage':
        ids = [int(x, 16) for x in sys.argv[6:]] or list(range(ENEMIES))
        stage(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], ids)
    elif len(sys.argv) == 3 and sys.argv[1] == 'table':
        table(sys.argv[2])
    elif len(sys.argv) == 6 and sys.argv[1] == 'stage-teams':
        stage_teams(*sys.argv[2:])
    elif len(sys.argv) == 3 and sys.argv[1] == 'teams':
        teams(sys.argv[2])
    else:
        sys.exit(__doc__)
