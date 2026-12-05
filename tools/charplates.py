"""Reference plates of the party, out of the player's own ROM, for making 3D figures of them.

An image-to-3D service (3DAI Studio, Meshy, Tripo and the rest) wants a clean, centred subject on a plain
background, and does better with several views of it. The game has them: each of the party is drawn facing the
camera, away and to the side on the field, standing from behind in battle, and large on the Status page.

  python tools/charplates.py OUT_DIR [--rom rom/psiv.bin] [--size 1024] [--only chaz,rika]

Writes OUT_DIR/<name>/front.png, back.png, side.png (the field sprite, 16 x 32), battle.png (48 x 48) and
face.png (the Status picture, 80 x 80) -- each the pixels enlarged whole, centred on a square of SIZE with
nothing behind them; OUT_DIR/<name>/sheet.png, all five on one labelled sheet (one file to hand a service
that draws a clean illustration from a reference); and a contact sheet OUT_DIR/plates.png. Nothing of the game's ships with the port: these
are made from the ROM in front of you, for your own use.
"""
import argparse, json, os

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
NAMES = ['Chaz', 'Alys', 'Hahn', 'Rune', 'Gryz', 'Rika', 'Demi', 'Wren', 'Raja', 'Kyra', 'Seth']
FIELD_ART, FIELD_STEP = 0x290000, 0x900      # nine drawings of eight tiles: 0-2 facing us, 3-5 to the side, 6-8 away
FIELD_PAL = 0x9F2FC                          # the party's palette line on the field
BATTLE_PAL = 0x76A4                          # ... and in battle: colours 1-15 (0 is nothing)
PROFILE_ART, PROFILE_MAP, PROFILE_FIRST = 0x5D548, 0x5D574, 0x580   # the Status page's picture: 10 x 10 cells


def r32(rom, a):
    return rom[a] << 24 | rom[a + 1] << 16 | rom[a + 2] << 8 | rom[a + 3]


def palette(rom, at, first_clear=True):
    """sixteen colours as RGBA; the Mega Drive's 0000BBB0GGG0RRR0"""
    out = []
    for i in range(16):
        v = rom[at + i * 2] << 8 | rom[at + i * 2 + 1]
        out.append(((v >> 1 & 7) * 36, (v >> 5 & 7) * 36, (v >> 9 & 7) * 36, 0 if i == 0 and first_clear else 255))
    return out


def nemesis(rom, at, max_tiles=512):
    """Sega's Nemesis: 8x8 tiles, four bits a pixel (the sprite workshop's own reading, in Python)"""
    head = rom[at] << 8 | rom[at + 1]
    tiles, xor = head & 0x7FFF, head >> 15
    if not tiles or tiles > max_tiles:
        return None
    p, colour, table = at + 2, 0, {}
    b = rom[p]
    p += 1
    while b != 0xFF:
        if b & 0x80:
            colour = b & 15
            b = rom[p]
            p += 1
        length, count, code = b & 15, (b >> 4 & 7) + 1, rom[p]
        p += 1
        if not length or length > 8:
            return None
        table[length << 8 | code] = count << 4 | colour
        b = rom[p]
        p += 1
    out = bytearray(tiles * 32)
    total, n, bit, code, length = tiles * 64, 0, 0, 0, 0

    def take():
        nonlocal p, bit
        v = rom[p] >> (7 - bit) & 1
        bit += 1
        if bit == 8:
            bit, p = 0, p + 1
        return v

    def put(c, k):
        nonlocal n
        while k > 0 and n < total:
            out[n >> 1] |= c if n & 1 else c << 4
            k, n = k - 1, n + 1

    while n < total:
        code = code << 1 | take()
        length += 1
        if length == 6 and code == 0x3F:              # written out: three bits of count, four of colour
            v = 0
            for _ in range(7):
                v = v << 1 | take()
            put(v & 15, (v >> 4) + 1)
            code = length = 0
            continue
        e = table.get(length << 8 | code)
        if e is not None:
            put(e & 15, e >> 4)
            code = length = 0
        elif length > 8:
            return None
    if xor:
        for i in range(4, len(out)):
            out[i] ^= out[i - 4]
    return bytes(out)


def from_tiles(tiles, cols, rows, pal, order='columns', cells=None, first=0):
    """a picture from 8x8 tiles: down the columns (a field sprite) or by a map of cells"""
    im = Image.new('RGBA', (cols * 8, rows * 8), (0, 0, 0, 0))
    px = im.load()
    for i in range(cols * rows):
        if cells is None:                              # a field sprite: its tiles go down the columns
            t, flip_x, flip_y = i, 0, 0
            cx, cy = ((i // rows) * 8, (i % rows) * 8) if order == 'columns' else ((i % cols) * 8, (i // cols) * 8)
        else:
            e = cells[i]
            t, flip_x, flip_y = (e & 0x7FF) - first, e & 0x800, e & 0x1000
            cx, cy = (i % cols) * 8, (i // cols) * 8
        if t < 0 or (t + 1) * 32 > len(tiles):
            continue
        for y in range(8):
            for x in range(8):
                sx, sy = (7 - x if flip_x else x), (7 - y if flip_y else y)
                b = tiles[t * 32 + sy * 4 + (sx >> 1)]
                px[cx + x, cy + y] = pal[(b & 15) if sx & 1 else (b >> 4)]
    return im


def field(rom, who, drawing, pal):
    """one of the nine drawings of a member walking: 16 x 32, two columns of four tiles"""
    at = FIELD_ART + who * FIELD_STEP + drawing * 8 * 32
    return from_tiles(rom[at:at + 8 * 32], 2, 4, pal)


def battle(rom, st, pal):
    """how they stand in battle: 48 x 48 of cells over a run of tiles (tools/sprites/stances.json)"""
    cells = [int(st['cells'][i * 4:i * 4 + 4], 16) for i in range(36)]
    return from_tiles(rom[st['rom']:st['rom'] + st['tiles'] * 32], 6, 6, pal, cells=cells)


def profile(rom, who, pal):
    """the Status page's picture: 80 x 80, Nemesis art under a map of 10 x 10 cells"""
    tiles = nemesis(rom, r32(rom, PROFILE_ART + who * 4))
    if not tiles:
        return None
    at = r32(rom, PROFILE_MAP + who * 4)
    cells = [rom[at + i * 2] << 8 | rom[at + i * 2 + 1] for i in range(100)]
    return from_tiles(tiles, 10, 10, pal, cells=cells, first=PROFILE_FIRST)


def plate(im, size):
    """the pixels enlarged whole, centred, nothing behind them"""
    k = max(1, int(min(size * 0.82 / im.width, size * 0.86 / im.height)))
    big = im.resize((im.width * k, im.height * k), Image.NEAREST)
    out = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    out.paste(big, ((size - big.width) // 2, (size - big.height) // 2), big)
    return out


def reference_sheet(name, views):
    """the five views on one sheet, each named: the one picture a service needs to know the character by"""
    from PIL import ImageDraw, ImageFont
    by = dict(views)
    try:
        font = ImageFont.truetype(os.path.join(ROOT, 'res', 'fonts', 'NotoSans-Regular.ttf'), 26)
    except OSError:
        font = ImageFont.load_default()
    parts = [(w, by[w], k, label) for w, k, label in (
        ('face', 8, 'face'), ('battle', 8, 'back, in battle'), ('front', 10, 'front'), ('back', 10, 'back'),
        ('side', 10, 'side')) if w in by]
    gap, top = 36, 64
    width = gap + sum(im.width * k + gap for _, im, k, _ in parts)
    height = top + max(im.height * k for _, im, k, _ in parts) + gap
    sheet = Image.new('RGB', (width, height), (0x8A, 0x8F, 0x9C))
    d = ImageDraw.Draw(sheet)
    x = gap
    for _, im, k, label in parts:
        big = im.resize((im.width * k, im.height * k), Image.NEAREST)
        sheet.paste(big, (x, top + (height - top - gap - big.height) // 2), big)
        d.text((x, 18), label, font=font, fill=(0x14, 0x1A, 0x33))
        x += big.width + gap
    return sheet


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--rom', default=os.path.join(ROOT, 'rom', 'psiv.bin'))
    ap.add_argument('--size', type=int, default=1024)
    ap.add_argument('--only', default='')
    a = ap.parse_args()
    rom = open(a.rom, 'rb').read()
    field_pal, battle_pal = palette(rom, FIELD_PAL), palette(rom, BATTLE_PAL - 2)
    battle_pal[0] = (0, 0, 0, 0)
    stances = {}
    try:
        for m in json.load(open(os.path.join(HERE, 'sprites', 'stances.json'), encoding='utf-8'))['members']:
            stances[m['who']] = m
    except (OSError, ValueError):
        print('(no tools/sprites/stances.json: leaving the battle plates out)')
    want = [n.strip().lower() for n in a.only.split(',') if n.strip()]
    shots, made = [], 0
    for who, name in enumerate(NAMES):
        if want and name.lower() not in want:
            continue
        folder = os.path.join(a.out, name.lower())
        os.makedirs(folder, exist_ok=True)
        views = [('front', field(rom, who, 0, field_pal)), ('back', field(rom, who, 6, field_pal)),
                 ('side', field(rom, who, 3, field_pal))]
        if who in stances:
            views.append(('battle', battle(rom, stances[who], battle_pal)))
        face = profile(rom, who, field_pal)
        if face:
            views.append(('face', face))
        for what, im in views:
            plate(im, a.size).save(os.path.join(folder, what + '.png'))
            made += 1
        reference_sheet(name, views).save(os.path.join(folder, 'sheet.png'))
        shots.append((name, views))
    if shots:
        cols = max(len(v) for _, v in shots)
        cell = 140
        sheet = Image.new('RGB', (cols * cell, len(shots) * cell), (0x0B, 0x13, 0x38))
        for r, (_, views) in enumerate(shots):
            for c, (_, im) in enumerate(views):
                k = max(1, int(min((cell - 16) / im.width, (cell - 16) / im.height)))
                big = im.resize((im.width * k, im.height * k), Image.NEAREST)
                sheet.paste(big, (c * cell + (cell - big.width) // 2, r * cell + (cell - big.height) // 2), big)
        sheet.save(os.path.join(a.out, 'plates.png'))
    print('wrote %d plates for %d of the party into %s' % (made, len(shots), a.out))


main()
