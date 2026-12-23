/* The shadow an enemy stands in, told from its picture: see shadowfind.h */
#include "shadowfind.h"
#include "vdp.h"

#include <string.h>

#define SS_W VDP_MAX_W                   /* the largest picture */
#define SS_H VDP_MAX_H
#define SS_COMPS 64
#define SS_BAND 18                       /* the highest a shadow reaches over its lowest row */
typedef struct { int x0, y0, x1, y1, n, black; } SsComp;
static uint16_t ss_lab[SS_H][SS_W];      /* which of the shapes each pixel is part of (from 1) */
static int ss_stack[SS_H * SS_W];

int shadow_find(const uint8_t *art, int stride, int w, int h, uint8_t *mask) {
#define SS_ART(y, x) art[(y) * stride + (x)]
    static SsComp c[SS_COMPS + 1];
    int n = 0, any = 0;
    memset(ss_lab, 0, sizeof ss_lab);
    for (int y = 0; y < h; y++) memset(mask + y * stride, 0, (size_t)w);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!SS_ART(y, x) || ss_lab[y][x] || n >= SS_COMPS) continue;
            SsComp *k = &c[++n];
            *k = (SsComp){x, y, x, y, 0, 0};
            int top = 0;
            ss_stack[top++] = y * SS_W + x;
            ss_lab[y][x] = (uint16_t)n;
            while (top) {
                int p = ss_stack[--top], py = p / SS_W, px = p % SS_W;
                k->n++; k->black += SS_ART(py, px) == 2;
                if (px < k->x0) k->x0 = px;
                if (px > k->x1) k->x1 = px;
                if (py > k->y1) k->y1 = py;
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++) {
                        int ny = py + j, nx = px + i;
                        if (ny < 0 || ny >= h || nx < 0 || nx >= w || ss_lab[ny][nx] || !SS_ART(ny, nx)) continue;
                        ss_lab[ny][nx] = (uint16_t)n;
                        ss_stack[top++] = ny * SS_W + nx;
                    }
            }
        }
    for (int i = 1; i <= n; i++) {
        SsComp *k = &c[i];
        int kh = k->y1 - k->y0 + 1, kw = k->x1 - k->x0 + 1;
        if (k->n >= 24 && k->black * 20 >= k->n * 19 && kh <= 22 && kw >= kh) {        /* one of its own, under a body */
            int under = 0;
            for (int j = 1; j <= n && !under; j++) {
                int a = c[j].x0 > k->x0 ? c[j].x0 : k->x0, b = c[j].x1 < k->x1 ? c[j].x1 : k->x1;
                under = j != i && c[j].n >= 60 && c[j].black * 20 < c[j].n * 19 && c[j].y0 < k->y0 && (b - a + 1) * 4 >= kw;
            }
            if (!under) continue;
            for (int y = k->y0; y <= k->y1; y++)
                for (int x = k->x0; x <= k->x1; x++) if (ss_lab[y][x] == i) { mask[y * stride + x] = 1; any = 1; }
            continue;
        }
        if (k->n < 120 || k->black * 10 > k->n * 8) continue; /* (a silhouette is no shadow) */
        /* joined to the body: the columns that are black from below and end in open air can only be shadow; they
         * say how high it reaches */
        int g = k->y1, yt = g + 1, top = 0, tops[SS_BAND + 1] = {0};
        for (int x = k->x0; x <= k->x1; x++) {
            int y = g, t = -1, len = 0;
            while (y > g - SS_BAND && y > k->y0 && !(ss_lab[y][x] == i)) y--;
            if (g - y > 8) continue;
            for (; y > g - SS_BAND && y > k->y0; y--) {
                if (ss_lab[y][x] == i) { if (SS_ART(y, x) != 2) { t = -1; break; } t = y; len++; }
                else if (ss_lab[y - 1][x] != i) break;            /* (a speckle's gap is one) */
            }
            if (y <= g - SS_BAND || y <= k->y0) t = -1;
            if (t >= 0 && len >= 2) tops[g - t]++;
        }
        for (int q = SS_BAND, m = 0; q > 0; q--) if ((m += tops[q]) >= 3) { yt = g - q; break; }
        int squat = 0;
        if (g - yt < 1) {                                     /* one that hides all but the near edge of it */
            int wide = 0;
            for (int x = k->x0; x <= k->x1; x++) {
                int y = g, r = 0;
                while (y > g - 6 && ss_lab[y][x] != i) y--;
                for (; r <= 12 && y > k->y0 && ss_lab[y][x] == i && SS_ART(y, x) == 2; y--) r++;
                wide += r >= 1 && r <= 12;
            }
            if (wide * 2 < kw || k->black * 2 > k->n) continue;   /* (a black robe down to the ground stays) */
            squat = 1; yt = g - 5;
        }
        int mid = (yt + g + 1) / 2;
#define SS_OWN(y, x) ((y) >= 0 && (y) < h && (x) >= 0 && (x) < w && ss_lab[y][x] == i)
#define SS_BLK(y, x) (SS_OWN(y, x) && SS_ART(y, x) == 2)
        /* what may be shadow: black in those rows, no thin line; under black that goes on up (a robe, a gap between
         * legs) only the nearer half */
#define SS_MAY(y, x) (SS_BLK(y, x) && (y) >= yt && (((y) >= mid && !squat) || !(SS_BLK(yt - 1, x) && SS_BLK(yt - 2, x) && SS_BLK(yt - 3, x) && (!squat || (SS_BLK(yt - 5, x) && SS_BLK(yt - 7, x))))))
#define SS_WIDE(y, x) ((SS_BLK(y, (x) - 1) && SS_BLK(y, (x) + 1)) || (SS_BLK(y, (x) + 1) && SS_BLK(y, (x) + 2)) || (SS_BLK(y, (x) - 1) && SS_BLK(y, (x) - 2)))
        for (int y = yt; y <= g; y++)
            for (int x = k->x0; x <= k->x1; x++) {
                if (!SS_MAY(y, x) || !SS_WIDE(y, x) || mask[y * stride + x]) continue;
                if (SS_OWN(y + 1, x) && SS_OWN(y, x - 1) && SS_OWN(y, x + 1)) continue;   /* (starts at the outline) */
                mask[y * stride + x] = 1;
                ss_stack[top++] = y * SS_W + x;
            }
        while (top) {
            int p = ss_stack[--top], py = p / SS_W, px = p % SS_W;
            any = 1;
            for (int q = 0; q < 4; q++) {
                int ny = py + (q == 0) - (q == 1), nx = px + (q == 2) - (q == 3);
                if (!SS_MAY(ny, nx) || !SS_WIDE(ny, nx) || mask[ny * stride + nx]) continue;
                mask[ny * stride + nx] = 1;
                ss_stack[top++] = ny * SS_W + nx;
            }
        }
        for (int pass = 0; pass < 2; pass++)                  /* its ragged rim */
            for (int y = yt - 1; y <= g; y++)
                for (int x = k->x0; x <= k->x1; x++) {
                    if (!SS_BLK(y, x) || mask[y * stride + x]) continue;
                    int near = 0, lit = 0;
                    for (int j = -1; j <= 1; j++)
                        for (int m = -1; m <= 1; m++) {
                            if (!SS_OWN(y + j, x + m)) continue;
                            near |= mask[(y + j) * stride + x + m] == 1;
                            lit += SS_ART(y + j, x + m) == 1;
                        }
                    if (near && !lit) mask[y * stride + x] = 1;
                }
        for (int y = yt - 1; y >= yt - 2; y--)                /* its top row, a line close under a leg: where that reaches out over open ground */
            for (int x = k->x0, len = 0, near = 0, out = 0, lit = 0; x <= k->x1 + 1; x++) {
                if (SS_BLK(y, x) && !mask[y * stride + x]) {
                    len++;
                    out += !SS_OWN(y + 1, x);
                    lit += SS_OWN(y + 1, x) && SS_ART(y + 1, x) == 1;
                    for (int m = -1; m <= 1; m++) near |= SS_OWN(y + 1, x + m) && mask[(y + 1) * stride + x + m];
                    continue;
                }
                if (len >= 6 && near && out * 4 >= len && lit * 4 <= len)
                    for (int q = x - len; q < x; q++) {
                        mask[y * stride + q] = 1;
                        if (SS_BLK(y + 1, q) && (q == x - len || SS_ART(y + 1, q - 1) != 1) && (q == x - 1 || SS_ART(y + 1, q + 1) != 1)) mask[(y + 1) * stride + q] = 1;
                    }
                len = near = out = lit = 0;
            }
    }
    if (any)                                                  /* the loose specks round one */
        for (int i = 1; i <= n; i++) {
            SsComp *k = &c[i];
            int near = 0;
            if (k->n >= 24 || k->black < k->n) continue;
            for (int y = k->y0 - 2; y <= k->y1 + 2 && !near; y++)
                for (int x = k->x0 - 2; x <= k->x1 + 2 && !near; x++) near = y >= 0 && y < h && x >= 0 && x < w && mask[y * stride + x];
            for (int y = k->y0; near && y <= k->y1; y++)
                for (int x = k->x0; x <= k->x1; x++) if (ss_lab[y][x] == i) mask[y * stride + x] = 1;
        }
#undef SS_ART
#undef SS_OWN
#undef SS_BLK
#undef SS_MAY
#undef SS_WIDE
    return any;
}
