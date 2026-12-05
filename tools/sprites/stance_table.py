"""How the party stands in battle, for the sprite workshop, from tools/sprites/stances.json.

The game draws a member at rest as a block of 6 x 6 plane A cells (48 x 48), built from a short run of tiles that
lies plain in the ROM. The port replaces that picture cell by cell wherever the block still stands as it was
learned, and a file for it is keyed by a hash of the picture (runtime/spritemod.c, the B keys).

stances.json holds, for each member (0 Chaz .. 10 Seth): the ROM address of their tiles and how many, the 36 cells
of the block (the tile less the first, with the Mega Drive's flip bits), and the key. Numbers only: no picture of
the game's is in it -- the workshop reads the tiles themselves from the player's own ROM and works the key out
again from what it builds, so a ROM whose art has been changed still gets the right key.

  python tools/sprites/stance_table.py                     writes the table in tools/sprites/index.html
  python tools/sprites/stance_table.py --measure DIR --rom ROM   makes stances.json from the measurements

The measurements are what `psiv_headless --stances FILE` writes while a battle is on screen; the Boss Arena stages
one for every party, so these five cover all eleven:

  for n in 1 5 8 11 17; do psiv_headless --rom ROM --arena $n --frames 1600 --stances DIR/st$n.json; done
"""
import argparse, binascii, json, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
NAMES = ['Chaz', 'Alys', 'Hahn', 'Rune', 'Gryz', 'Rika', 'Demi', 'Wren', 'Raja', 'Kyra', 'Seth']
PALETTE = 0x76A4                      # the party's palette line in battle: colours 1-15 (0 is nothing)


def fnv(b):
    h = 2166136261
    for x in b:
        h = ((h ^ x) * 16777619) & 0xFFFFFFFF
    return h


def picture(art, cells):
    """the 48 x 48 the block makes, as the game draws it and the port hashes it"""
    pic = bytearray(48 * 48)
    for i, e in enumerate(cells):
        tile = art[(e & 0x7FF) * 32:(e & 0x7FF) * 32 + 32]
        if len(tile) < 32:
            return None
        for y in range(8):
            for x in range(8):
                sx = 7 - x if e & 0x800 else x
                sy = 7 - y if e & 0x1000 else y
                b = tile[sy * 4 + (sx >> 1)]
                pic[(i // 6 * 8 + y) * 48 + i % 6 * 8 + x] = (b & 15) if sx & 1 else (b >> 4)
    return bytes(pic)


def measure(folder, rom_path):
    """the measurements into stances.json: where each member's tiles are in the ROM, and what is built from them"""
    rom = open(rom_path, 'rb').read()
    seen = {}
    for name in sorted(os.listdir(folder)):
        if not name.endswith('.json'):
            continue
        for who, v in json.load(open(os.path.join(folder, name))).items():
            seen.setdefault(int(who), v)
    out = []
    for who in sorted(seen):
        v = seen[who]
        block = binascii.unhexlify(v['bytes'])
        at = rom.find(block)
        if at < 0 or rom.find(block, at + 1) >= 0:
            raise SystemExit('%s: their tiles are %s in the ROM' % (NAMES[who], 'in it twice' if at >= 0 else 'not in it'))
        pic = picture(rom[at:at + v['tiles'] * 32], v['cells'])
        if pic != bytes(int(c, 16) for c in v['pic']):
            raise SystemExit('%s: the picture built from the ROM is not the one the game drew' % NAMES[who])
        if '%08X' % fnv(pic) != v['key']:
            raise SystemExit('%s: the key worked out is not the port\'s' % NAMES[who])
        out.append({'who': who, 'rom': at, 'tiles': v['tiles'], 'key': v['key'],
                    'cells': ''.join('%04X' % c for c in v['cells'])})
        print('%-5s %d tiles at %06X, key B%s' % (NAMES[who], v['tiles'], at, v['key']))
    with open(os.path.join(HERE, 'stances.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump({'palette': PALETTE, 'members': out}, f, indent=1)
        f.write('\n')
    print('wrote tools/sprites/stances.json (%d of the party)' % len(out))


def table():
    """the table in the workshop's page"""
    data = json.load(open(os.path.join(HERE, 'stances.json'), encoding='utf-8'))
    rows = ['{who:%d,rom:0x%06X,tiles:%d,key:0x%s,cells:"%s"}' % (m['who'], m['rom'], m['tiles'], m['key'], m['cells'])
            for m in data['members']]
    block = ('/* STANCES: made by tools/sprites/stance_table.py from tools/sprites/stances.json (see there); do not edit */\n'
             'const STANCE_PAL = 0x%04X;\n' % data['palette'] +
             'const STANCES = [\n  ' + ',\n  '.join(rows) + '];\n'
             '/* END STANCES */')
    page = os.path.join(HERE, 'index.html')
    text = open(page, encoding='utf-8', newline='').read()
    crlf = '\r\n' in text
    text = text.replace('\r\n', '\n')
    new, n = re.subn(r'/\* STANCES: .*?/\* END STANCES \*/', lambda m: block, text, flags=re.S)
    if n != 1:
        raise SystemExit('index.html: the STANCES block is not there (once)')
    with open(page, 'w', encoding='utf-8', newline='') as f:
        f.write(new.replace('\n', '\r\n') if crlf else new)
    print('index.html: %d of the party stand in battle' % len(rows))


ap = argparse.ArgumentParser()
ap.add_argument('--measure', help='a folder of psiv_headless --stances files')
ap.add_argument('--rom', help='the ROM they were measured from')
a = ap.parse_args()
if a.measure:
    if not a.rom:
        raise SystemExit('--measure wants --rom too')
    measure(a.measure, a.rom)
table()
