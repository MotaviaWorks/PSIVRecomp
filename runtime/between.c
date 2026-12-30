/*
 * Pictures between the game's: see between.h.
 */
#include "between.h"
#include "eight.h"

#include <stdlib.h>
#include <string.h>

#define NEAR 12                            /* game pixels: nothing on the field goes further in a frame (more: another map, another place) */

typedef struct {
    int16_t x, y, w, h;
    int16_t x0, y0, x1, y1;                /* all it draws on: more than that, if a mod's picture is larger */
    uint16_t attr;
    int16_t mx, my;                        /* the way it came */
    int seen;                              /* how many of its pixels are in the picture, or would be but for the map in front */
    uint8_t no, apart;                     /* apart: it did not go with the map */
} Sprite;
typedef struct {
    int ok, w, h, x0, ds, hs, vs, n, win;  /* win: a window (a text box) shows */
    Sprite s[80];
    uint8_t who[VDP_MAX_H][VDP_MAX_W];     /* whose pixel shows: 1 + the sprite table's entry; 0 the map */
} Kept;
static Kept kept[2];
static int turn;
static uint32_t sheet[BETWEEN_W * 4 * BETWEEN_H * 4];

const uint32_t *between_sheet(void) { return sheet; }
void between_forget(void) { kept[0].ok = kept[1].ok = 0; }

/* a mod's picture in the sprite's place */
static const VdpSpriteArt *art_of(const Sprite *s) { return vdp_sprite_art && vdp_sprite_art[s->no].px ? &vdp_sprite_art[s->no] : NULL; }

/* the sprites that show in this frame, and which pixels are theirs */
static void look(Kept *k, const VdpLine *lines, int w, int h) {
    uint64_t box = 0;
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        for (int x = 0; x < w; x += 8) {                      /* (the order of vdp_compose_line: what lies over a sprite) */
            uint64_t s = get8(l->sprite + x), some = some8(s), win = get8(l->win_in + x);
            box |= win & some8(get8(l->window + x));
            if (!some) { put8(k->who[y] + x, 0); continue; }
            uint64_t a = pick8(win, get8(l->window + x), get8(l->plane_a + x));
            uint64_t over = high8(get8(l->plane_b + x)) | (high8(a) & ~(get8(l->plane_a_under + x) & ~win));
            put8(k->who[y] + x, pick8(some & (high8(s) | ~over), get8(l->sprite_no + x) + EACH8, 0));
        }
    }
    k->win = box != 0;
    uint32_t base = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
    int link = 0;
    k->n = 0;
    do {
        const uint8_t *q = &vdp.vram[(base + (uint32_t)link * 8) & 0xFFFF], *c = &vdp.sat_cache[(uint32_t)link * 8 & 0x3FF];
        Sprite *s = &k->s[k->n++];
        *s = (Sprite){.x = (int16_t)(vdp_sprite_x((unsigned)(q[6] << 8 | q[7])) - vdp_view_x0), .y = (int16_t)(((c[0] << 8 | c[1]) & 0x3FF) - 128),
                      .w = (int16_t)(((c[2] >> 2 & 3) + 1) * 8), .h = (int16_t)(((c[2] & 3) + 1) * 8), .attr = (uint16_t)(q[4] << 8 | q[5]), .no = (uint8_t)link};
        const VdpSpriteArt *art = art_of(s);
        s->x0 = s->x; s->y0 = s->y; s->x1 = (int16_t)(s->x + s->w); s->y1 = (int16_t)(s->y + s->h);
        if (art && art->around) {
            int ax = art->x0 - vdp_view_x0, ay = art->y0;
            if (ax < s->x0) s->x0 = (int16_t)ax;
            if (ay < s->y0) s->y0 = (int16_t)ay;
            if (ax + art->w > s->x1) s->x1 = (int16_t)(ax + art->w);
            if (ay + art->h > s->y1) s->y1 = (int16_t)(ay + art->h);
        }
        for (int y = s->y0 < 0 ? 0 : s->y0; y < s->y1 && y < h; y++)
            for (int x = s->x0 < 0 ? 0 : s->x0; x < s->x1 && x < w; x++) s->seen += lines[y].sprite[x] && lines[y].sprite_no[x] == link;
        link = c[3] & 0x7F;
    } while (link && link < 80 && k->n < 80);
}

static int nearer(int a, int b) { return a < b ? a : b; }
/* the same sprite a frame ago: as big, of the same colours, near by; of several the one with the same picture's place in the
 * chip's memory, then the one that went the least, or most nearly with the map */
static const Sprite *before(const Kept *was, const Sprite *s, int mx, int my) {
    const Sprite *best = NULL;
    int least = 1 << 20;
    for (int i = 0; i < was->n; i++) {
        const Sprite *q = &was->s[i];
        int dx = s->x - q->x, dy = s->y - q->y;
        if (q->w != s->w || q->h != s->h || (q->attr ^ s->attr) & 0xE000 || abs(dx) > NEAR || abs(dy) > NEAR) continue;
        int d = nearer(abs(dx) + abs(dy), abs(dx - mx) + abs(dy - my)) + (q->attr != s->attr ? 1000 : 0);
        if (d < least) { least = d; best = q; }
    }
    return best;
}

/* a place on the sheet for w x h pixels and one more all round; 0: it is full */
static int shelf_x, shelf_y, shelf_h;
static int place(int w, int h, int *sx, int *sy) {
    if (shelf_x + w + 2 > BETWEEN_STRIP) { shelf_x = 0; shelf_y += shelf_h; shelf_h = 0; }
    if (w + 2 > BETWEEN_STRIP || shelf_y + h + 2 > BETWEEN_H) return 0;
    *sx = shelf_x + 1;
    *sy = shelf_y + 1;
    shelf_x += w + 2;
    if (h + 2 > shelf_h) shelf_h = h + 2;
    return 1;
}

/* a pixel of the game's for the sheet: the composed picture's, a plain colour, or nothing. (What is nothing is 0 all through:
 * the pieces are drawn with their colours multiplied by how much of them is there, so where the graphics card mixes
 * neighbours, at a scale that is not whole, no colour of the outside comes in.) */
static void put(int sx, int sy, const uint32_t *from, int stride, int x, int y, int ds) {
    for (int r = 0; r < ds; r++) {
        const uint32_t *p = from + (size_t)(y * ds + r) * (size_t)stride + x * ds;
        uint32_t *o = sheet + (size_t)(sy * ds + r) * (size_t)(BETWEEN_W * ds) + sx * ds;
        for (int i = 0; i < ds; i++) o[i] = p[i] | 0xFF000000u;
    }
}
static void put_plain(int sx, int sy, int ds, uint32_t color) {
    for (int r = 0; r < ds; r++) {
        uint32_t *o = sheet + (size_t)(sy * ds + r) * (size_t)(BETWEEN_W * ds) + sx * ds;
        for (int i = 0; i < ds; i++) o[i] = color;
    }
}
static uint32_t full(uint32_t color) { return color | 0xFF000000u; }

typedef struct {
    const VdpLine *lines;
    const Kept *k, *was;
    const uint32_t *now, *old;             /* this frame and the one before, composed */
    int stride, w, h, ds, mx, my;
    const Sprite *apart[128];              /* by `who`: a figure that did not go with the map */
    uint8_t order[128], old_apart[128];    /* its place in the table (the first is in front); the same figures a frame ago */
} Cut;
static uint8_t by_now[VDP_MAX_H][VDP_MAX_W], by_was[VDP_MAX_H][VDP_MAX_W];     /* such a figure is there, or right beside */

static void beside(uint8_t out[VDP_MAX_H][VDP_MAX_W], const Kept *k, const uint8_t *flag) {
    static uint8_t is[VDP_MAX_H + 2][VDP_MAX_W + 24];         /* (with a border) */
    int w8 = (k->w + 7) & ~7;
    for (int y = 0; y < k->h; y++) {
        uint8_t *o = is[y + 1] + 8;
        for (int x = 0; x < w8; x += 8) {
            const uint8_t *who = k->who[y] + x;
            if (!get8(who)) { put8(o + x, 0); continue; }
            for (int i = 0; i < 8; i++) o[x + i] = flag[who[i]];
        }
        put8(o + w8, 0);
    }
    memset(is[k->h + 1], 0, sizeof is[0]);
    for (int y = 0; y < k->h; y++)
        for (int x = 0; x < w8; x += 8) {
            uint64_t v = 0;
            for (int j = 0; j < 3; j++) { const uint8_t *q = is[y + j] + 8 + x; v |= get8(q - 1) | get8(q) | get8(q + 1); }
            put8(out[y] + x, v);
        }
}

/* The map at x, y, onto the sheet, without the figures: as this frame has it, or the one before, wherever none is on it nor
 * right beside it (smoothing mixes neighbours); if there is no such place, where at least none is on it; else, between
 * figures that were over it both times, as the game's tiles are. */
static void put_map(const Cut *c, int sx, int sy, int x, int y) {
    int ox = x - c->mx, oy = y - c->my, in = ox >= 0 && oy >= 0 && ox < c->w && oy < c->h;
    if (by_now[y][x]) {
        if (in && !by_was[oy][ox]) { put(sx, sy, c->old, c->stride, ox, oy, c->ds); return; }
        if (c->apart[c->k->who[y][x]]) {
            uint8_t shown, under;
            if (in && !c->old_apart[c->was->who[oy][ox]]) { put(sx, sy, c->old, c->stride, ox, oy, c->ds); return; }
            vdp_line_codes(&c->lines[y], x, &shown, &under);
            put_plain(sx, sy, c->ds, full(vdp_color(under & 63)));
            return;
        }
    }
    put(sx, sy, c->now, c->stride, x, y, c->ds);
}

/* the map in front of the figures there (a roof, an arch they walk under)? */
static int in_front(const VdpLine *l, int x) {
    int win = l->win_in[x], a = win ? l->window[x] : l->plane_a[x];
    return l->plane_b[x] & 0x80 || (a & 0x80 && (win || !l->plane_a_under[x]));
}
/* what went with the map, in front of that sprite: a roof, or someone who stands there */
static int covers(const Cut *c, const Sprite *s, int x, int y) {
    int who = c->k->who[y][x];
    if (who) return !c->apart[who] && c->order[who] < c->order[s->no + 1];
    return !(s->attr & 0x8000) && in_front(&c->lines[y], x);
}

/* the sprite's own pixel there, whatever is in front of it: a colour's number, 0: none */
static int own(const Sprite *s, int x, int y) {
    int px = x - s->x, py = y - s->y, v;
    const VdpSpriteArt *art = art_of(s);
    if ((px < 0 || py < 0 || px >= s->w || py >= s->h) && !(art && art->around)) return 0;
    if (art) {
        px = x + vdp_view_x0 - art->x0;
        py = y - art->y0;
        v = px < 0 || py < 0 || px >= art->w || py >= art->h ? 0 : art->px[py * art->w + px] & 15;
    } else {
        if (s->attr & 0x0800) px = s->w - 1 - px;
        if (s->attr & 0x1000) py = s->h - 1 - py;
        v = vdp.vram[(((s->attr & 0x7FF) + (px >> 3) * (s->h >> 3) + (py >> 3)) * 32 + (py & 7) * 4 + ((px & 7) >> 1)) & 0xFFFF];
        v = px & 1 ? v & 15 : v >> 4;
    }
    return v ? (s->attr >> 9 & 0x30) | v : 0;
}

/* What a sprite that went a way of its own needs, each a piece of its own, with what is right beside it:
 *   HOLE    the map behind it, which comes out from under it as the map's picture moves
 *   FIGURE  the sprite, with what is hidden of it; and its neighbours' edge, if they go the same way (a figure is made of
 *           several sprites: no seam between them)
 *   COVER   what is in front of it, or comes to be on the way: over the figure again */
enum { HOLE, FIGURE, COVER };
static int cut_sprite(const Cut *c, const Sprite *s, Between *b, int what) {
    int x0 = s->x0 - 1, y0 = s->y0 - 1, x1 = s->x1 + 1, y1 = s->y1 + 1, sx, sy, any = what != COVER;
    int px = what == FIGURE ? s->mx : c->mx, py = what == FIGURE ? s->my : c->my;
    if (what == COVER) {
        int dx = c->mx - s->mx, dy = c->my - s->my;
        if (dx < 0) x0 += dx; else x1 += dx;
        if (dy < 0) y0 += dy; else y1 += dy;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    if (x1 <= x0 || y1 <= y0) return 1;
    for (int y = y0; y < y1 && !any; y++) for (int x = x0; x < x1 && !any; x++) any = covers(c, s, x, y);
    if (!any) return 1;
    if (b->n >= BETWEEN_MOST || !place(x1 - x0, y1 - y0, &sx, &sy)) return 0;
    for (int y = y0 - 1; y <= y1; y++)
        for (int x = x0 - 1; x <= x1; x++) {
            int at_x = sx + x - x0, at_y = sy + y - y0, v;
            if (x >= x0 && y >= y0 && x < x1 && y < y1) {
                if (what != FIGURE) {
                    if (what == HOLE ? by_now[y][x] : covers(c, s, x, y)) { put_map(c, at_x, at_y, x, y); continue; }
                } else {
                    const VdpLine *l = &c->lines[y];
                    const Sprite *q = c->apart[c->k->who[y][x]];
                    if (q && q->mx == s->mx && q->my == s->my) { put(at_x, at_y, c->now, c->stride, x, y, c->ds); continue; }
                    if ((v = own(s, x, y)) && (l->sprite[x] || in_front(l, x))) { put_plain(at_x, at_y, c->ds, full(vdp_color((uint8_t)v))); continue; }
                }
            }
            put_plain(at_x, at_y, c->ds, 0);                  /* (an edge of nothing all round) */
        }
    b->piece[b->n++] = (BetweenPiece){(int16_t)(sx - 1), (int16_t)(sy - 1), (int16_t)(x1 - x0 + 2), (int16_t)(y1 - y0 + 2), (int16_t)(x0 - 1), (int16_t)(y0 - 1), (int16_t)px, (int16_t)py};
    return 1;
}

/* what has left the picture since the frame before, and is still to be seen at its edge: columns (rows) of that frame */
static int cut_strip(const Cut *c, Between *b, int x0, int y0, int w, int h, int sx, int sy) {
    if (b->n >= BETWEEN_MOST) return 0;
    for (int y = -1; y <= h; y++)
        for (int x = -1; x <= w; x++) {
            if (x >= 0 && y >= 0 && x < w && y < h) put(sx + 1 + x, sy + 1 + y, c->old, c->stride, x0 + x, y0 + y, c->ds);
            else put_plain(sx + 1 + x, sy + 1 + y, c->ds, 0);
        }
    b->piece[b->n++] = (BetweenPiece){(int16_t)sx, (int16_t)sy, (int16_t)(w + 2), (int16_t)(h + 2), (int16_t)(x0 - 1 + c->mx), (int16_t)(y0 - 1 + c->my), (int16_t)c->mx, (int16_t)c->my};
    return 1;
}

int between_frame(const VdpLine *lines, int w, int h, const uint32_t *now, const uint32_t *was_px, int stride, int ds, Between *b) {
    Kept *k = &kept[turn ^= 1], *was = &kept[turn ^ 1];
    int ha, va, hb, vb;
    vdp_plane_scroll(0, 0, 0, &ha, &va);
    vdp_plane_scroll(1, 0, 0, &hb, &vb);
    k->ok = 0;
    b->n = 0;
    if (vdp.reg[11] & 7 || vdp_width() != 320 || !(vdp.reg[1] & 0x40)) return 0;                  /* (each line, or column, a scroll of its own) */
    look(k, lines, w, h);
    k->w = w; k->h = h; k->x0 = vdp_view_x0; k->ds = ds;
    k->hs = ha << 16 | hb;
    k->vs = va << 16 | vb;
    k->ok = 1;
    if (!was_px || !was->ok || was->w != w || was->h != h || was->x0 != k->x0 || was->ds != ds) return 0;
    int mx = ((ha - (was->hs >> 16) + 512) & 1023) - 512, my = -(((va - (was->vs >> 16) + 512) & 1023) - 512);
    if (((hb - (was->hs & 0xFFFF) + 512) & 1023) - 512 != mx || -(((vb - (was->vs & 0xFFFF) + 512) & 1023) - 512) != my) return 0;
    if (abs(mx) > NEAR || abs(my) > NEAR || ((mx || my) && (k->win || was->win))) return 0;        /* (a window stays where it is) */
    b->mx = mx;
    b->my = my;
    Cut c = {lines, k, was, now, was_px, stride, w, h, ds, mx, my, {NULL}, {0}, {0}};
    uint8_t flag[128] = {0};
    int any = mx || my;
    for (int i = 0; i < was->n; i++) c.old_apart[was->s[i].no + 1] = 1;
    for (int i = 0; i < k->n; i++) {
        Sprite *s = &k->s[i];
        c.order[s->no + 1] = (uint8_t)i;
        if (!s->seen) continue;
        const Sprite *q = before(was, s, mx, my);
        s->mx = (int16_t)(q ? s->x - q->x : mx);
        s->my = (int16_t)(q ? s->y - q->y : my);
        s->apart = s->mx != mx || s->my != my;
        if (q && !s->apart) c.old_apart[q->no + 1] = 0;
        if (s->apart) { c.apart[s->no + 1] = s; flag[s->no + 1] = 1; }
        any |= s->apart;
    }
    if (!any) return 0;
    beside(by_now, k, flag);
    beside(by_was, was, c.old_apart);
    shelf_x = shelf_y = shelf_h = 0;
    b->strip_w = 0;
    /* the strips: one more pixel wide, over the map's picture beside them; in two halves */
    if (mx) {
        int n = abs(mx) + 1, half = h / 2;
        if (h - half + 3 > BETWEEN_H || 2 * (n + 2) > BETWEEN_W - BETWEEN_STRIP) return 0;
        cut_strip(&c, b, mx < 0 ? 0 : w - n, 0, n, half, BETWEEN_STRIP, 0);
        cut_strip(&c, b, mx < 0 ? 0 : w - n, half - 1, n, h - half + 1, BETWEEN_STRIP + n + 2, 0);
        b->strip_w = 2 * (n + 2);
    }
    if (my) {
        int n = abs(my) + 1, sx, sy, half = w / 2;
        for (int i = 0; i < 2; i++) {
            int x = i ? half - 1 : 0, l = i ? w - half + 1 : half;
            if (!place(l, n, &sx, &sy)) return 0;
            cut_strip(&c, b, x, my < 0 ? 0 : h - n, l, n, sx - 1, sy - 1);
        }
    }
    for (int what = HOLE; what <= FIGURE; what++)             /* the map behind them all; then from the back to the front each figure and what covers it */
        for (int i = k->n - 1; i >= 0; i--) {                 /* (the first in the table is in front) */
            const Sprite *s = &k->s[i];
            if (!s->seen || !s->apart) continue;
            if (!cut_sprite(&c, s, b, what) || (what == FIGURE && !cut_sprite(&c, s, b, COVER))) { b->n = -1; return 0; }
        }
    b->used_w = shelf_y ? BETWEEN_STRIP : shelf_x;
    b->used_h = shelf_y + shelf_h;
    return 1;
}
