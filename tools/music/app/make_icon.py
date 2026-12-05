"""The music workshop's icon: a note in the gold of the port's icon, on the navy window with the grey bevel of the
game's own dialogue windows (as tools/voice/app/make_icon.py draws the booth's). Nothing from the game's art.

    python make_icon.py music.ico
"""
import sys
from PIL import Image, ImageDraw

NAVY = (0x00, 0x24, 0x6D, 255)
BEVEL_DARK = (0x6D, 0x6D, 0x6D, 255)
BEVEL_LIGHT = (0xB6, 0xB6, 0xB6, 255)
GOLD = (0xFF, 0xDA, 0x48, 255)
PALE = (0xFF, 0xFF, 0xB6, 255)
SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def draw(size):
    s = 8                                      # drawn large, then brought down: smooth edges
    n = size * s
    im = Image.new('RGBA', (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    r = n * 0.16
    d.rounded_rectangle([0, 0, n - 1, n - 1], radius=r, fill=BEVEL_DARK)
    d.rounded_rectangle([n * 0.045, n * 0.045, n * 0.955, n * 0.955], radius=r * 0.8, fill=BEVEL_LIGHT)
    d.rounded_rectangle([n * 0.10, n * 0.10, n * 0.90, n * 0.90], radius=r * 0.6, fill=NAVY)
    # two notes beamed together, and the wave they stand on
    stem = max(2, int(n * 0.055))
    x1, x2 = n * 0.33, n * 0.66
    top, foot = n * 0.22, n * 0.60
    d.rectangle([x1 - stem / 2, top, x1 + stem / 2, foot], fill=GOLD)
    d.rectangle([x2 - stem / 2, top, x2 + stem / 2, foot], fill=GOLD)
    d.polygon([(x1 - stem / 2, top), (x2 + stem / 2, top - n * 0.04),
               (x2 + stem / 2, top + n * 0.10), (x1 - stem / 2, top + n * 0.14)], fill=GOLD)
    for x in (x1, x2):
        d.ellipse([x - n * 0.13, foot - n * 0.10, x + n * 0.05, foot + n * 0.07], fill=GOLD)
        d.ellipse([x - n * 0.095, foot - n * 0.068, x + n * 0.015, foot + n * 0.035], fill=NAVY)
    w = max(2, int(n * 0.035))
    y = n * 0.80
    pts = []
    for k in range(33):                        # a little waveform under them
        t = k / 32.0
        import math
        pts.append((n * (0.16 + 0.68 * t), y - math.sin(t * 6.283 * 2) * n * 0.055))
    d.line(pts, fill=PALE, width=w, joint='curve')
    return im.resize((size, size), Image.LANCZOS)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'music.ico'
    frames = [draw(z) for z in SIZES]
    frames[-1].save(out, format='ICO', sizes=[(z, z) for z in SIZES], append_images=frames[:-1])
    print('wrote ' + out)


main()
