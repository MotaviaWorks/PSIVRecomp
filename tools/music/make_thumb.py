"""The music workshop's picture for a forum post: the game's own window, with a song's wave in it and the loop
marked the way the workshop marks it. Nothing from the game's art.

    python make_thumb.py OUT.png [SONG.wav LOOP_START LOOP_END]

With no song it draws one of its own, so the picture can be made anywhere. The one on the forum is the music
pack's own Meet Them Head-On, with the loop its music.ini gives:

    python make_thumb.py music-workshop.png "Meet Them Head On PSIV 2.wav" 19.76 212.08

1200x675, which is what Discord shows a forum post in. Needs Pillow and NumPy.
"""
import math
import sys
import wave

import numpy as np
from PIL import Image, ImageDraw, ImageFont

W, H = 1200, 675                                  # what Discord shows: 16:9
S = 2                                             # drawn twice the size, then brought down

NAVY = (0x00, 0x24, 0x6D)                         # the port's own window, as the icons draw it
NAVY_TOP = (0x00, 0x2C, 0x84)
NAVY_FOOT = (0x00, 0x18, 0x4E)
BEVEL_DARK = (0x6D, 0x6D, 0x6D)
BEVEL_LIGHT = (0xB6, 0xB6, 0xB6)
GROUND = (0x06, 0x09, 0x1C)
GOLD = (0xFF, 0xDA, 0x48)
PALE = (0xFF, 0xFF, 0xB6)
WAVE = (0xCE, 0xDA, 0xFF)
WAVE_DIM = (0x6B, 0x7D, 0xC4)                         # the workshop's blue theme: --wave
FIELD = (0x0A, 0x16, 0x44)
RULE = (0x4A, 0x58, 0x94)
SOFT = (0xB9, 0xC6, 0xEE)
HEAD = (0x9D, 0xF0, 0xC4)                         # --good: the playhead

FONT_B = r'C:\Windows\Fonts\NotoSans-Bold.ttf'    # the port's own face
FONT_R = r'C:\Windows\Fonts\NotoSans-Regular.ttf'


def font(path, size):
    return ImageFont.truetype(path, size * S)


def px(*v):
    return [x * S for x in v]


def tracked(d, x, y, s, f, fill, track=0):
    for ch in s:
        d.text((x, y), ch, font=f, fill=fill)
        x += d.textlength(ch, font=f) + track * S
    return x


def peaks(path, cols):
    """the top and bottom of the wave in every column, as the workshop draws them"""
    w = wave.open(path)
    n, ch = w.getnframes(), w.getnchannels()
    a = np.frombuffer(w.readframes(n), dtype='<i2').astype(np.float32) / 32768.0
    if ch > 1:
        a = a.reshape(-1, ch).mean(axis=1)
    edge = np.linspace(0, len(a), cols + 1).astype(np.int64)
    lo = np.empty(cols, np.float32)
    hi = np.empty(cols, np.float32)
    rms = np.empty(cols, np.float32)
    for i in range(cols):
        part = a[edge[i]:edge[i + 1]]
        if len(part) == 0:
            lo[i] = hi[i] = rms[i] = 0.0
        else:
            lo[i], hi[i] = part.min(), part.max()
            rms[i] = math.sqrt(float(np.mean(part * part)))
    return lo, hi, rms, len(a) / float(w.getframerate())


def made_up(cols):
    """a wave of the picture's own, for when there is no file to read"""
    t = np.linspace(0, 1, cols)
    env = 0.25 + 0.55 * np.abs(np.sin(t * math.pi * 3.1)) ** 0.7 + 0.2 * (t > 0.08)
    env *= 0.6 + 0.4 * np.abs(np.sin(t * math.pi * 23))
    env = np.clip(env, 0, 0.98)
    return -env, env, env * 0.55, 215.0


def mmss(t):
    return '%d:%04.1f' % (int(t // 60), t % 60)


def notes(d, base, x, y, h):
    """the mark from the workshop's icon: two notes beamed, over a little wave"""
    n = h
    stem = max(2, int(n * 0.085))
    x1, x2 = x + n * 0.20, x + n * 0.72
    top, foot = y + n * 0.02, y + n * 0.62
    d.rectangle([x1 - stem / 2, top, x1 + stem / 2, foot], fill=GOLD)
    d.rectangle([x2 - stem / 2, top, x2 + stem / 2, foot], fill=GOLD)
    d.polygon([(x1 - stem / 2, top), (x2 + stem / 2, top - n * 0.06),
               (x2 + stem / 2, top + n * 0.16), (x1 - stem / 2, top + n * 0.22)], fill=GOLD)
    head = Image.new('RGBA', (int(n * 0.6), int(n * 0.6)), (0, 0, 0, 0))
    hw, hh = head.size[0] * 0.78, head.size[1] * 0.56
    ImageDraw.Draw(head).ellipse([(head.size[0] - hw) / 2, (head.size[1] - hh) / 2,
                                  (head.size[0] + hw) / 2, (head.size[1] + hh) / 2], fill=GOLD + (255,))
    head = head.rotate(20, Image.BICUBIC)
    for cx in (x1, x2):
        d.im.paste(head.im, (0, 0)) if False else None
        base.alpha_composite(head, (int(cx - n * 0.30 - head.size[0] / 2 + n * 0.145),
                                    int(foot - head.size[1] / 2)))
    pts = []
    for k in range(41):
        f = k / 40.0
        pts.append((x + n * (0.02 + 0.96 * f), y + n * 0.95 - math.sin(f * 6.283 * 2) * n * 0.085))
    d.line(pts, fill=PALE, width=max(2, int(n * 0.055)), joint='curve')


def window(im, d):
    """the game's own dialogue window: grey bevel, navy inside"""
    r = 26 * S
    d.rounded_rectangle(px(0, 0, W - 1, H - 1), radius=r, fill=BEVEL_DARK)
    d.rounded_rectangle(px(7, 7, W - 8, H - 8), radius=r - 6 * S, fill=BEVEL_LIGHT)
    inner = px(18, 18, W - 19, H - 19)
    d.rounded_rectangle(inner, radius=r - 14 * S, fill=NAVY)
    grad = Image.new('RGB', (1, H * S))
    for y in range(H * S):
        f = y / float(H * S - 1)
        grad.putpixel((0, y), tuple(int(NAVY_TOP[c] + (NAVY_FOOT[c] - NAVY_TOP[c]) * f) for c in range(3)))
    mask = Image.new('L', (W * S, H * S), 0)
    ImageDraw.Draw(mask).rounded_rectangle(inner, radius=r - 14 * S, fill=255)
    im.paste(grad.resize((W * S, H * S)), (0, 0), mask)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'music-workshop.png'
    song = sys.argv[2] if len(sys.argv) > 2 else None
    a = float(sys.argv[3]) if len(sys.argv) > 3 else 19.76
    b = float(sys.argv[4]) if len(sys.argv) > 4 else 212.08

    im = Image.new('RGB', (W * S, H * S), GROUND)
    d = ImageDraw.Draw(im)
    window(im, d)
    d = ImageDraw.Draw(im)

    # ---- its name, and what it is for
    f_title = font(FONT_B, 58)
    f_sub = font(FONT_B, 27)
    tracked(d, 62 * S, 62 * S, 'MUSIC WORKSHOP', f_title, GOLD, track=2)
    d.text(px(64, 142), 'Put your own music in Phantasy Star IV', font=f_sub, fill=(255, 255, 255))
    mark = Image.new('RGBA', im.size, (0, 0, 0, 0))
    notes(ImageDraw.Draw(mark), mark, 1022 * S, 56 * S, 112 * S)
    im.paste(Image.alpha_composite(im.convert('RGBA'), mark).convert('RGB'), (0, 0))
    d = ImageDraw.Draw(im)

    # ---- the wave, and the loop as the workshop marks it
    panel = px(62, 236, W - 62, 516)
    d.rounded_rectangle(panel, radius=10 * S, fill=FIELD, outline=RULE, width=2 * S)
    x0, y0, x1, y1 = panel
    pad = 14 * S
    wx0, wx1 = x0 + pad, x1 - pad
    ruler = y0 + 30 * S
    mid = (ruler + y1) / 2.0
    half = (y1 - ruler) / 2.0 - 16 * S
    cols = int(wx1 - wx0)
    lo, hi, rms, secs = peaks(song, cols) if song else made_up(cols)
    loud = max(1e-3, float(max(hi.max(), -lo.min())))
    lo, hi, rms = lo / loud * 0.88, hi / loud * 0.88, rms / loud * 0.88

    ax = wx0 + (wx1 - wx0) * (a / secs)                      # where it loops back to
    bx = wx0 + (wx1 - wx0) * (b / secs)                      # where it loops from
    d.rectangle([ax, ruler, bx, y1 - 3 * S], fill=(0x14, 0x25, 0x62))   # the part that goes round

    d.line([wx0, ruler, wx1, ruler], fill=RULE, width=1 * S)
    f_tick = font(FONT_R, 13)
    step = 30.0 if secs <= 400 else 60.0                     # a ruler, as the workshop keeps one
    t = step
    while t < secs:
        tx = wx0 + (wx1 - wx0) * (t / secs)
        d.line([tx, ruler - 7 * S, tx, ruler], fill=RULE, width=1 * S)
        d.text((tx + 5 * S, ruler - 22 * S), '%d:%02d' % (int(t // 60), int(t % 60)),
               font=f_tick, fill=(0x6E, 0x7E, 0xBE))
        t += step

    for i in range(cols):
        x = wx0 + i
        top, bot = mid - hi[i] * half, mid - lo[i] * half
        if bot - top < S:
            bot = top + S
        d.line([x, top, x, bot], fill=WAVE_DIM, width=1)
    for i in range(cols):
        x = wx0 + i
        r = rms[i] * half * 1.15
        d.line([x, mid - r, x, mid + r], fill=WAVE, width=1)

    for x, tag in ((ax, '['), (bx, ']')):                    # the loop's own marks
        d.line([x, ruler, x, y1 - 3 * S], fill=GOLD, width=3 * S)
        w, h = 30 * S, 30 * S
        d.rounded_rectangle([x - w / 2, ruler + 2 * S, x + w / 2, ruler + 2 * S + h], radius=5 * S, fill=GOLD)
        d.text((x, ruler + 2 * S + h / 2), tag, font=font(FONT_B, 19), fill=NAVY, anchor='mm')

    hx = wx0 + (wx1 - wx0) * 0.58                            # the playhead
    d.line([hx, ruler, hx, y1 - 3 * S], fill=(0x07, 0x0E, 0x2E), width=6 * S)
    d.line([hx, ruler, hx, y1 - 3 * S], fill=HEAD, width=2 * S)
    d.polygon([(hx - 9 * S, ruler - 1 * S), (hx + 9 * S, ruler - 1 * S), (hx, ruler + 14 * S)], fill=HEAD)

    # ---- what is in it
    f_cap = font(FONT_B, 23)
    f_capr = font(FONT_R, 21)
    d.text(px(66, 530), '8F', font=f_cap, fill=GOLD)
    d.text(px(100, 530), 'Meet Them Head-On', font=f_cap, fill=SOFT)
    tail = 'loops back at %s to %s' % (mmss(b), mmss(a))
    d.text((W * S - 66 * S - d.textlength(tail, font=f_capr), 530 * S), tail, font=f_capr, fill=SOFT)

    f_foot = font(FONT_R, 21)
    d.text(px(64, 596), 'Find the loop by ear, match the game\u2019s level, export the pack.',
           font=f_foot, fill=(0x8E, 0x9E, 0xD6))
    who = 'PSIV Recomp'
    d.text((W * S - 64 * S - d.textlength(who, font=f_foot), 596 * S), who, font=f_foot, fill=(0x8E, 0x9E, 0xD6))

    im.resize((W, H), Image.LANCZOS).save(out)
    print('wrote ' + out)


main()
