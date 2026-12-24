#!/usr/bin/env python3
"""The MotaviaWorks mark, name and ground (PsiLok's own artwork, 2026-12-05) -> runtime/mwlogo_data.h (mwlogo.c).

  python tools/make_mw_mark.py            from res/launcher: mw-mark.svg, mw-name.png, mw-ground.png

The mark is drawn as a block in space. Its artwork is that block seen from a tilt of 40 degrees, so the outline here is
the artwork's with that view undone: drawn at rest it is the artwork again, point for point. The face is cut into small
triangles, each corner with its place in the artwork's colour run (s, 0..1), so it can be turned and flown through.
The name comes as its twelve letters, apart, on one sheet (the sheet's PNG bytes). The ground is a few colours.
Needs Pillow, NumPy and SciPy.
"""
import io
import math
import re
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = Path(__file__).resolve().parent.parent
RES, OUT = ROOT / "res" / "launcher", ROOT / "runtime" / "mwlogo_data.h"
TILT, DIST, THICK = math.radians(40), 2400.0, 104.0
EDGE = 78.0                                     # the face's triangles: no side longer than this
CELL = 12                                       # the sheet's grid: it is halved, thirded or quartered for small windows


def contours(svg):
    out, cur = [], []
    for c, a in re.findall(r"([MLQZ])([^MLQZ]*)", re.search(r' d="([^"]+)"', svg).group(1)):
        v = [float(x) for x in re.findall(r"-?\d+\.?\d*", a)]
        if c == "M":
            cur = [(v[0], v[1])]
        elif c == "L":
            cur.append((v[0], v[1]))
        elif c == "Q":
            p = cur[-1]
            for k in (1, 2, 3, 4):
                q = k / 4
                cur.append(tuple((1 - q) ** 2 * p[i] + 2 * q * (1 - q) * v[i] + q * q * v[2 + i] for i in (0, 1)))
        else:
            z = [cur[0]]
            for p in cur[1:]:
                if math.dist(p, z[-1]) > .05:
                    z.append(p)
            if math.dist(z[0], z[-1]) < .05:
                z.pop()
            out.append(np.array(z))
    return out


def unview(p):                                  # the artwork's own view undone: the block's true shape
    p = np.atleast_2d(np.asarray(p, float))
    y = p[:, 1] - CY
    Y = y * DIST / (DIST * math.cos(TILT) + y * math.sin(TILT))
    return np.c_[(p[:, 0] - CX) * (DIST - Y * math.sin(TILT)) / DIST, Y]


def view(p):
    f = DIST / (DIST - p[:, 1] * math.sin(TILT))
    return np.c_[CX + p[:, 0] * f, CY + p[:, 1] * math.cos(TILT) * f]


def area(p):
    x, y = p[:, 0], p[:, 1]
    return .5 * float(np.sum(x * np.roll(y, -1) - np.roll(x, -1) * y))


def cross(a, b, c):
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


def ears(P, ring):                              # a simple polygon (indices into P, counter-clockwise) -> triangles
    ring, out = list(ring), []
    while len(ring) > 3:
        best = None
        for k in range(len(ring)):
            a, b, c = ring[k - 1], ring[k], ring[(k + 1) % len(ring)]
            if cross(P[a], P[b], P[c]) <= 1e-9:
                continue
            if any(cross(P[a], P[b], P[q]) >= -1e-9 and cross(P[b], P[c], P[q]) >= -1e-9 and cross(P[c], P[a], P[q]) >= -1e-9
                   for q in ring if q not in (a, b, c) and not any(math.dist(P[q], P[w]) < 1e-9 for w in (a, b, c))):
                continue
            s = [math.dist(P[a], P[b]), math.dist(P[b], P[c]), math.dist(P[c], P[a])]
            fat = cross(P[a], P[b], P[c]) / max(s) ** 2
            if best is None or fat > best[0]:
                best = (fat, k, (a, b, c))
        if best is None:                        # (only slivers left)
            k = min(range(len(ring)), key=lambda k: abs(cross(P[ring[k - 1]], P[ring[k]], P[ring[(k + 1) % len(ring)]])))
            ring.pop(k)
            continue
        out.append(best[2])
        ring.pop(best[1])
    out.append(tuple(ring))
    return out


def refine(P, T):                               # every side longer than EDGE is halved, in both its triangles
    P = [tuple(p) for p in P]
    while True:
        mid, new, done = {}, [], True

        def m(a, b):
            k = (min(a, b), max(a, b))
            if math.dist(P[a], P[b]) <= EDGE:
                return None
            if k not in mid:
                mid[k] = len(P)
                P.append(((P[a][0] + P[b][0]) / 2, (P[a][1] + P[b][1]) / 2))
            return mid[k]
        for a, b, c in T:
            ab, bc, ca = m(a, b), m(b, c), m(c, a)
            n = sum(x is not None for x in (ab, bc, ca))
            if not n:
                new.append((a, b, c))
                continue
            done = False
            while n < 3 and not (ab is not None and (n == 1 or bc is not None)):   # turn it: first side cut (and the second)
                a, b, c, ab, bc, ca = b, c, a, bc, ca, ab
            if n == 3:
                new += [(a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca)]
            elif n == 2:
                new += [(ab, b, bc)]
                new += [(a, ab, c), (ab, bc, c)] if math.dist(P[ab], P[c]) < math.dist(P[a], P[bc]) else [(a, ab, bc), (a, bc, c)]
            else:
                new += [(a, ab, c), (ab, b, c)]
        T = new
        if done:
            return np.array(P), T


svg = (RES / "mw-mark.svg").read_text()
CX, CY = 529.54, 276.4
flat = contours(svg)
C = [unview(c) for c in flat]
sign = 1 if area(C[0]) > 0 else -1
nrm = []
for i, c in enumerate(C):                       # each side's normal, out of the block
    e = np.roll(c, -1, 0) - c
    n = np.c_[e[:, 1], -e[:, 0]] * (1 if area(c) > 0 else -1) * (1 if i == 0 else -1)
    nrm.append(n / np.maximum(np.hypot(*n.T), 1e-6)[:, None])
n0, n1 = len(C[0]), len(C[1])
ALL = np.r_[C[0], C[1]]

outer = list(range(n0)) if area(C[0]) > 0 else list(range(n0))[::-1]                 # counter-clockwise ...
inner = [n0 + k for k in range(n1)] if area(C[1]) < 0 else [n0 + k for k in range(n1)][::-1]   # ... and the hole the other way


def clear(a, b):                                # nothing of the outlines between the two points
    for ring in (outer, inner):
        for k in range(len(ring)):
            p, q = ring[k - 1], ring[k]
            if len({a, b, p, q}) < 4:
                continue
            if cross(ALL[a], ALL[b], ALL[p]) * cross(ALL[a], ALL[b], ALL[q]) < 0 and cross(ALL[p], ALL[q], ALL[a]) * cross(ALL[p], ALL[q], ALL[b]) < 0:
                return False
    return True


pairs = sorted((math.dist(ALL[a], ALL[b]), a, b) for a in outer for b in inner)
_, a, b = next(x for x in pairs if clear(x[1], x[2]))
i, j = outer.index(a), inner.index(b)
tris = ears(ALL, outer[:i + 1] + inner[j:] + inner[:j + 1] + outer[i:])
hole = ears(ALL, inner[::-1])
FP, FT = refine(ALL, tris)
got = sum(cross(FP[p], FP[q], FP[r]) / 2 for p, q, r in FT)
want = abs(area(C[0])) - abs(area(C[1]))
got_hole = sum(cross(ALL[p], ALL[q], ALL[r]) / 2 for p, q, r in hole)
assert abs(got - want) < 1 and abs(got_hole - abs(area(C[1]))) < 1, (got, want, got_hole)

g = re.search(r'x1="([\d.]+)" y1="([\d.]+)" x2="([\d.]+)" y2="([\d.]+)"', svg)
G1, G2 = np.array([float(g[1]), float(g[2])]), np.array([float(g[3]), float(g[4])])
stops = re.findall(r'offset="([\d.]+)" stop-color="#([0-9A-F]{6})"', svg)


def run(p):
    return (view(p) - G1) @ (G2 - G1) / float((G2 - G1) @ (G2 - G1))


def pts(p):
    return ", ".join("{%.2ff, %.2ff}" % tuple(unview([p])[0]) for p in p)


# the letters: the orange's connected parts, by letter; the black round them goes to the nearest one's, and 3 pixels over
name = Image.open(RES / "mw-name.png").convert("RGBA")
px = np.asarray(name)
fill = (px[..., 3] > 128) & (px[..., :3].max(2) > 110)
lab, n = ndimage.label(fill)
parts = [k for k in range(1, n + 1) if (lab == k).sum() > 60]
box = dict(enumerate(ndimage.find_objects(lab), 1))
parts.sort(key=lambda k: (box[k][1].start + box[k][1].stop) / 2)
LETTERS = [3, 2, 1, 1, 2, 1, 1, 3, 2, 2, 2, 2]  # how many parts each has, left to right: M O T A V I A  W O R K S
assert len(parts) == sum(LETTERS), len(parts)
at, sets = 0, []
for c in LETTERS:
    sets.append(parts[at:at + c])
    at += c
dist = [ndimage.distance_transform_edt(~np.isin(lab, s)) for s in sets]
sheet, cells, x, y, row = Image.new("RGBA", (1032, 3 * 192)), [], 0, 0, 0
for k, s in enumerate(sets):
    others = np.min([d for q, d in enumerate(dist) if q != k], 0)
    mine = (dist[k] <= others + 3) & (px[..., 3] > 0) & ~(fill & ~np.isin(lab, s))
    ys, xs = np.where(mine)
    x0, y0, x1, y1 = xs.min(), ys.min(), xs.max() + 1, ys.max() + 1
    im = px[y0:y1, x0:x1].copy()
    im[~mine[y0:y1, x0:x1]] = 0
    w, h = (-(-(x1 - x0 + 4) // CELL) * CELL, -(-(y1 - y0 + 4) // CELL) * CELL)
    if x + w > sheet.width:
        x, y, row = 0, y + row, 0
    sheet.paste(Image.fromarray(im), (x + 2, y + 2))
    cells.append((x, y, w, h, x0 - 2, y0 - 2))
    x, row = x + w, max(row, h)
sheet = sheet.crop((0, 0, sheet.width, y + row))
buf = io.BytesIO()
sheet.save(buf, "PNG", optimize=True)
png = buf.getvalue()

ground = np.asarray(Image.open(RES / "mw-ground.png").convert("RGB"))
L = ["/* Generated by tools/make_mw_mark.py from res/launcher/mw-*.{svg,png} (PsiLok's own artwork). */",
     f"#define MW_N0 {n0}                              /* the outline's points, then the opening's */",
     f"#define MW_N1 {n1}", f"#define MW_FACE_N {len(FP)}", f"#define MW_FACE_T {len(FT)}", f"#define MW_HOLE_T {len(hole)}",
     f"#define MW_SIGN {sign}.0f", f"#define MW_DIST {DIST:.1f}f", f"#define MW_THICK {THICK:.1f}f", f"#define MW_CY {CY:.1f}f", f"#define MW_WIDE {2 * CX:.2f}f"]


def table(decl, rows, per):
    L.append(decl + " = {")
    for q in range(0, len(rows), per):
        L.append("    " + ", ".join(rows[q:q + per]) + ",")
    L.append("};")


table("static const float MW_AT[MW_N0 + MW_N1][2]", ["{%.2ff, %.2ff}" % tuple(p) for p in ALL], 7)
table("static const float MW_OUT[MW_N0 + MW_N1][2]", ["{%.4ff, %.4ff}" % tuple(p) for p in np.r_[nrm[0], nrm[1]]], 7)
table("static const float MW_RUN[MW_N0 + MW_N1]", ["%.4ff" % s for s in run(ALL)], 14)
table("static const float MW_FACE[MW_FACE_N][3]", ["{%.2ff, %.2ff, %.4ff}" % (*p, s) for p, s in zip(FP, run(FP))], 5)
table("static const unsigned short MW_FACE_IX[MW_FACE_T * 3]", [str(v) for t in FT for v in t], 30)
table("static const unsigned short MW_HOLE_IX[MW_HOLE_T * 3]", [str(v) for t in hole for v in t], 30)
L.append("static const float MW_PEAK[2][2] = {%s}, MW_FOOT[2][2] = {%s}, MW_EYE[2] = %s, MW_DIP[2] = %s;"
         % (pts([(335.5, .5), (723.6, .5)]), pts([(52, 548), (1007, 548)]), pts([(529.54, 200)]), pts([(529.5, 82)])))
table("static const float MW_STOPS[%d][4]" % len(stops), ["{%sf, %.4ff, %.4ff, %.4ff}" % (o, *(int(h[q:q + 2], 16) / 255 for q in (0, 2, 4))) for o, h in stops], 3)
L.append(f"#define MW_NAME_W {name.width}.0f                       /* the name whole, in its picture's pixels */")
L.append(f"#define MW_NAME_H {name.height}.0f")
table("static const short MW_LETTER[12][6]", ["{%d, %d, %d, %d, %d, %d}" % c for c in cells], 4)
L[-1] += "                                        /* on the sheet: x, y, w, h; in the name: x, y */"
L += [f"#define MW_GROUND_W {ground.shape[1]}", f"#define MW_GROUND_H {ground.shape[0]}"]
table("static const unsigned char MW_GROUND[MW_GROUND_H * MW_GROUND_W * 3]", [str(v) for v in ground.reshape(-1)], 32)
table(f"static const unsigned char MW_NAME_PNG[{len(png)}]", [str(v) for v in png], 32)
OUT.write_text("\n".join(L) + "\n", newline="\n")
print(f"{OUT.name}: outline {n0}+{n1} points, face {len(FP)} points {len(FT)} triangles, sheet {sheet.size} {len(png)} bytes")
