"""What the enemies show when they attack, for the port and the sprite workshop, from tools/sprites/attacks.json.

attacks.json was measured in staged battles (each enemy alone, the party defending, about 18 rounds): an enemy by its
number in hex, with
  moves:   the poses its body takes when it acts that no standing pose has. A pose is the first standing pose with runs
           of tiles of its pieces' art copied over some of its block: [tile in the block, tile of the pieces' art, count].
  attacks: the order the game plays those poses in, an attack at a time: [pose, ticks].
  fx:      the sprites its attacks are drawn with, made of the tiles of its attack's art: [first tile, size, palette line]
           (size as the sprite table has it: (columns - 1) << 2 | (rows - 1)).
  colours: the palette lines those sprites are drawn in, as the attack set them: 16 colours each, 9-bit BGR in hex.
teams.json has the same (and the film) for the moves enemies only make together, taken in the game's own formations
(attack_film.py): its pieces go after those of the enemy's own attacks, so a sheet drawn on before keeps its places. A
piece that is no sprite but cells of the body: [first tile, columns, palette line, which tile each cell is, row by row].
Numbers only: no picture of the game's is in it. Both sides read the pictures themselves from the player's ROM.

  python tools/sprites/attack_table.py      writes runtime/enemymoves.h and the table in tools/sprites/index.html"""
import json, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
data = json.load(open(os.path.join(HERE, 'attacks.json')))

# the port: the moves only (the sprites need no table: whatever is drawn from the attack's art takes the mod's tiles)
words = []
for k in sorted(data, key=lambda s: int(s, 16)):
    moves = data[k].get('moves')
    if not moves: continue
    words += [int(k, 16), len(moves)]
    for pose in moves:
        words.append(len(pose))
        for slot, src, n in pose: words += [slot, src, n]
words.append(0xFFFF)
rows = [', '.join('%d' % w for w in words[i:i + 18]) for i in range(0, len(words), 18)]
header = '''/*
 * Made by tools/sprites/attack_table.py from tools/sprites/attacks.json: do not edit.
 *
 * The poses an enemy's body takes when it acts that no standing pose has, as measured in staged battles. For each
 * enemy: its number, how many poses; for each pose: how many runs; for each run: the tile in its block, the tile of its
 * pieces' art copied there, how many tiles. A pose is the first standing pose with those runs copied over it.
 * Ends with 0xFFFF.
 */
#ifndef PSIV_ENEMYMOVES_H
#define PSIV_ENEMYMOVES_H

#include <stdint.h>

static const uint16_t ENEMY_MOVES[] = {
    %s
};

#endif
''' % ',\n    '.join(rows)
with open(os.path.join(ROOT, 'runtime', 'enemymoves.h'), 'w', encoding='utf-8', newline='\n') as f:
    f.write(header)

# the workshop: all of it
moves = {int(k, 16): {'poses': v['moves'], 'attacks': v.get('attacks', [])} for k, v in data.items() if v.get('moves')}
fx = {int(k, 16): {'sprites': v['fx'], 'colours': {int(L): [int(c, 16) for c in cs] for L, cs in v['colours'].items()}}
      for k, v in data.items() if v.get('fx')}
# the attack film (tools/sprites/attack_film.py -> film.json): each enemy's attacks as the game plays them, in steps of
# [frames, pose, [[tile, size, line, flips, priority, x, y], ...]] -- the body's pose (-1 standing) and the sprites
# drawn from the attack's art, placed against the block's top left corner
film_path = os.path.join(HERE, 'film.json')
film = {int(k, 16): v for k, v in json.load(open(film_path)).items()} if os.path.exists(film_path) else {}
teams = {int(k, 16): v for k, v in json.load(open(os.path.join(HERE, 'teams.json'))).items()}
for i, t in teams.items():
    f = fx.setdefault(i, {'sprites': [], 'colours': {}})
    f['sprites'] = f['sprites'] + [p for p in t['fx'] if p not in f['sprites']]
    for L, cs in t['colours'].items(): f['colours'].setdefault(int(L), [int(c, 16) for c in cs])
    film[i] = film.get(i, []) + [t['film']]
fx, film = dict(sorted(fx.items())), dict(sorted(film.items()))
block = ('/* ATTACKS: made by tools/sprites/attack_table.py from tools/sprites/attacks.json (see there); do not edit */\n'
         'const FOE_MOVES = ' + json.dumps(moves, separators=(',', ':')) + ';\n'
         'const FOE_FX = ' + json.dumps(fx, separators=(',', ':')) + ';\n'
         'const FOE_FILM = ' + json.dumps(film, separators=(',', ':')) + ';\n'
         'const FOE_TEAM = ' + json.dumps({i: t['name'] for i, t in sorted(teams.items())}, separators=(',', ':')) + ';   /* (its last film is that) */\n'
         '/* END ATTACKS */')
page = os.path.join(HERE, 'index.html')
text = open(page, encoding='utf-8', newline='').read()
crlf = '\r\n' in text
text = text.replace('\r\n', '\n')
new, n = re.subn(r'/\* ATTACKS: .*?/\* END ATTACKS \*/', lambda m: block, text, flags=re.S)
if n != 1: raise SystemExit('index.html: the ATTACKS block is not there (once)')
with open(page, 'w', encoding='utf-8', newline='') as f:
    f.write(new.replace('\n', '\r\n') if crlf else new)
print('enemymoves.h: %d enemies with poses of their own when they act; index.html: %d with attack sprites' % (len(moves), len(fx)))
