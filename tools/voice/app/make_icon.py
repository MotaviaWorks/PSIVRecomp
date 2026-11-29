"""The voice booth's icon: a microphone in the gold of the port's icon, on the navy window with the grey bevel of the
game's own dialogue windows (as tools/make_icon.py draws it). Nothing from the game's art.

    python make_icon.py booth.ico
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
    # the microphone: a capsule, its cradle, the stand and its foot
    cx = n / 2
    d.rounded_rectangle([cx - n * 0.14, n * 0.20, cx + n * 0.14, n * 0.56], radius=n * 0.14, fill=GOLD)
    d.rounded_rectangle([cx - n * 0.07, n * 0.25, cx - n * 0.035, n * 0.45], radius=n * 0.02, fill=PALE)
    w = max(2, int(n * 0.045))
    d.arc([cx - n * 0.23, n * 0.30, cx + n * 0.23, n * 0.70], start=0, end=180, fill=GOLD, width=w)
    d.line([cx, n * 0.70, cx, n * 0.80], fill=GOLD, width=w)
    d.line([cx - n * 0.14, n * 0.80, cx + n * 0.14, n * 0.80], fill=GOLD, width=w)
    return im.resize((size, size), Image.LANCZOS)


def main():
    out = sys.argv[1]
    frames = [draw(z) for z in SIZES]
    frames[-1].save(out, format='ICO', sizes=[(z, z) for z in SIZES], append_images=frames[:-1])
    frames[-1].save(out[:-4] + '-256.png')
    print('wrote', out)


if __name__ == '__main__':
    main()
