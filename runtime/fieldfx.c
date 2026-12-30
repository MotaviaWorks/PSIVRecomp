/*
 * The field's living water: see fieldfx.h.
 *
 * fieldfx_prepare, once a frame, at the game's resolution:
 *   1. the walked layer's collision under the view, cell by cell (16 x 16):
 *      water (9), water all round, and beside water
 *   2. which colours are water: those drawn (by a background plane, or the
 *      backdrop) in the cells that are water all round, each at least 2% of
 *      them -- the game animates its water by changing tiles and colours, so
 *      this is found again every frame
 *   3. the mask: background pixels of those colours in cells at or beside
 *      water (a shore cell's sand and rock stay out), and each one's distance
 *      to the shore
 * fieldfx_draw:
 *   4. the water's colour with the game's dither smoothed away, spread a
 *      little past the shore so nothing samples the land
 *   5. the water worked out once per game pixel: waves (a height field of
 *      four crossing wave trains, swells to chop, in map coordinates so they
 *      stay with the map as the view scrolls) bend what lies under them and
 *      catch the light; faint caustics; deep water darker; foam washing along
 *      the shore
 *   6. that, interpolated smoothly up to the display's resolution (the waves
 *      are many pixels long, so nothing is lost), then the glints
 */
#include "fieldfx.h"
#include "eight.h"
#include "four.h"
#include "frame.h"
#include "walkto.h"
#include "m68k.h"
#include "scenevox.h"

#include "par.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int water_on = 1;
void fieldfx_set_water(int on) { water_on = on; }
int  fieldfx_water(void) { return water_on; }

/* ------------------------------------------------------------------ helpers */
#define TAB 4096
static union { float f[TAB]; uint32_t bits[TAB]; } sin_tab;
static int tab_ready;
static void tab_init(void) {
    for (int i = 0; i < TAB; i++) sin_tab.f[i] = sinf((float)i * (6.2831853f / TAB));
    tab_ready = 1;
}
static inline float fsin(float x) { return sin_tab.f[(int)(x * (TAB / 6.2831853f)) & (TAB - 1)]; }
/* the same for four at a time (four.h); at: a quarter turn further on is the cosine */
static inline F4 fsin_at4(F4 x, int at) {
    return f4_bits(i4_look(sin_tab.bits, i4_and(i4_add(f4_int(f4_mul(x, f4(TAB / 6.2831853f))), i4(at)), i4(TAB - 1))));
}
static inline F4 fsin4(F4 x) { return fsin_at4(x, 0); }
static inline F4 fcos4(F4 x) { return fsin_at4(x, TAB / 4); }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
/* smoothstep from e0, over 1/inv */
static inline float smooth(float e0, float inv, float x) {
    float t = clampf((x - e0) * inv, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline F4 clamp4(F4 v, float lo, float hi) { return f4_min(f4_max(v, f4(lo)), f4(hi)); }
static inline F4 smooth4(float e0, float inv, F4 x) {
    F4 t = clamp4(f4_mul(f4_sub(x, f4(e0)), f4(inv)), 0.0f, 1.0f);
    return f4_mul(f4_mul(t, t), f4_sub(f4(3.0f), f4_mul(f4(2.0f), t)));
}

/* ------------------------------------------------------------------ the frame's water */
#define GW 40                                    /* cells across the view, with a margin */
#define GH 24
#define DCAP 8.0f
static int ready, fw, fh, cam_x, cam_y, found;   /* cam: the map pixel at column 0, row 0 */
static float t_now;
static uint8_t mask[VDP_MAX_H][VDP_MAX_W], mask_any[VDP_MAX_H];   /* (and whether a row has any) */
/* to the nearest pixel that isn't water, capped; with a column more at each end that is as far as can be: the picture's
 * edges count as more water */
#define DFAR 1000.0f
static float dist_at[VDP_MAX_H][VDP_MAX_W + 8];
#define DIST(y) (dist_at[y] + 4)

int fieldfx_pixels(void) { return ready ? found : 0; }

/* What the game puts over the map -- a dialogue box, a portrait, a
 * cutscene's picture -- is drawn into plane A where the map would be. So a
 * plane A pixel whose tile (and flips) isn't the one the map has at that
 * spot is not the map: no water or trees there. The map: Map_Layout_FG
 * ($FFA000, a byte per 32x32 chunk; the planets keep a 32-row window of it)
 * and the Chunk_Table ($FF6000, 4x4 name-table words a chunk), kept from a
 * frame with no window open (a window saves the plane under it over the
 * table's start: $FFEC98 is the end of what it saved, $6040 = none). */
static uint8_t chunks[0x2000];
static int chunks_ok;
static uint64_t overlay_frame = (uint64_t)-1;
static uint8_t overlay[VDP_MAX_H][VDP_MAX_W];
static unsigned rb(unsigned a) { return m68k_ram[a & 0xFFFF]; }
static unsigned rw(unsigned a) { return rb(a) << 8 | rb(a + 1); }
/* the word the map has at each of the cells one row of a plane shows, over the mode's own width: worked out for the row's
 * first line, and good for all eight (the plane's scroll says which map pixel a plane pixel is) */
typedef struct { int x, n, cell; uint16_t map; } CellRun;     /* n columns from x on (of our picture); where in the plane */
static void find_overlays(const VdpLine *lines, int w, int h) {
    if (overlay_frame == frame_count) return;            /* once a frame, for both */
    overlay_frame = frame_count;
    if (rw(0xEC98) <= 0x6040) { memcpy(chunks, &m68k_ram[0x6000], sizeof chunks); chunks_ok = 1; }
    memset(overlay, 0, sizeof overlay);
    if (!chunks_ok) return;
    int world = (rw(0xEC28) & 0xFFFE) == 0;
    int xa = vdp_view_x0 < 0 ? -vdp_view_x0 : 0, xb = vdp_width() - vdp_view_x0;   /* (not the widescreen margins: the port's own, from the map) */
    if (xb > w) xb = w;
    /* plane A against the FG layout, plane B against the BG layout, each
     * by its own camera (a cutscene's picture can use both: figures on A,
     * its backdrop on B) */
    for (int plane = 0; plane < 2; plane++) {
        unsigned layout = plane ? 0xB000u : 0xA000u;
        int lw = (int)rb(plane ? 0xEC66 : 0xEC64) + 1, lh = (int)rb(plane ? 0xEC67 : 0xEC65) + 1;   /* in chunks */
        int cx = (int)rw(plane ? 0xEF9C : 0xEF94) + vdp_view_x0, cy = (int)rw(plane ? 0xEF98 : 0xEF90);
        int W = lw * 32, H = lh * 32, pwc, phc;
        vdp_plane_cells(&pwc, &phc);
        CellRun run[VDP_MAX_W / 8 * 2 + 4];
        int runs = 0, was_px = -1, was_py = -1;
        for (int y = 0; y < h; y++) {
            const VdpLine *l = &lines[y];
            int px, py;
            vdp_plane_xy(plane, xa + vdp_view_x0, y, &px, &py);
            /* (a scroll of its own every two cells: the row's number is not enough to know it by) */
            if (px != was_px || py >> 3 != was_py >> 3 || (vdp.reg[11] >> 2 & 1)) {
                runs = 0;
                for (int x = xa; x < xb;) {
                    int sx = x + vdp_view_x0;
                    if (x > xa) vdp_plane_xy(plane, sx, y, &px, &py);
                    /* the map pixel shown here. The camera in RAM is already the
                     * next frame's while the party walks (the VDP takes it at the
                     * next VInt), a step ahead of the picture; the game draws the
                     * map into the plane at the map's own coordinates, so the
                     * plane's scroll says where the picture really is (as
                     * widemap.c's map_xy) */
                    int dx = (px - (cx + x)) & (pwc * 8 - 1), dy = (py - (cy + y)) & (phc * 8 - 1);
                    if (dx >= pwc * 4) dx -= pwc * 8;
                    if (dy >= phc * 4) dy -= phc * 8;
                    int wx = (cx + x + dx) % W, wy = (cy + y + dy) % H;
                    if (wx < 0) wx += W;
                    if (wy < 0) wy += H;
                    unsigned row = (unsigned)wy >> 5;
                    if (world) row &= 0x1F;
                    unsigned c = rb(layout + row * (unsigned)lw + ((unsigned)wx >> 5));
                    unsigned ca = (c * 32 + (unsigned)(((wy >> 3) & 3) * 8 + ((wx >> 3) & 3) * 2)) & 0x1FFF;
                    int n = 8 - (px & 7);
                    if ((sx & 15) + n > 16) n = 16 - (sx & 15);
                    if (n > xb - x) n = xb - x;
                    run[runs++] = (CellRun){x, n, plane == 0 ? 0 : (py >> 3) << 8 | px >> 3, (uint16_t)((chunks[ca] << 8 | chunks[ca + 1]) & 0x1FFF)};
                    x += n;
                }
                vdp_plane_xy(plane, xa + vdp_view_x0, y, &px, &py);
                was_px = px;
            }
            was_py = py;
            for (int i = 0; i < runs; i++) {
                const CellRun *r = &run[i];
                if (plane == 1) {
                    uint16_t e = vdp_plane_entry(1, (r->cell & 255) * 8, (r->cell >> 8) * 8);
                    if (!(e & 0x7FF) || (e & 0x1FFF) == r->map) continue;
                    for (int x = r->x; x < r->x + r->n; x++) if (l->plane_b[x]) overlay[y][x] = 1;
                } else {
                    uint16_t e = l->plane_a_tile[r->x];
                    if (!vdp_plane_a_back && (!(e & 0x7FF) || (e & 0x1FFF) == r->map)) continue;
                    for (int x = r->x; x < r->x + r->n; x++) {        /* what plane A draws */
                        e = l->plane_a_tile[x];
                        if (l->plane_a[x] && !l->win_in[x] && (e & 0x7FF) && (e & 0x1FFF) != r->map) overlay[y][x] = 1;
                    }
                }
            }
        }
    }
}
static inline int over(int x, int y) { return overlay[y][x]; }

/* What each pixel shows, asked by all that follows and so worked out once: the colour that won it, as vdp_compose_line
 * decides that, and over the colour's six bits whose it is. And the same for those that show the map alone. */
#define SHOWN_HIGH  0x80                         /* a background plane's with priority; with the next one, a sprite's */
#define SHOWN_OTHER 0x40                         /* the window's or a sprite's, not the background's */
static uint8_t shown[VDP_MAX_H][VDP_MAX_W];
static uint8_t bgidx[VDP_MAX_H][VDP_MAX_W];      /* the map's colour there, 0xFF: a sprite, the window or an overlay */
static int looked;                               /* (done for this picture) */
static void look(const VdpLine *lines, int w, int h) {
    if (looked) return;
    looked = 1;
    find_overlays(lines, w, h);
    const uint64_t low = EACH8 * 0x3F;
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        for (int x = 0; x < w; x += 8) {                 /* (the arrays' rows are whole eights) */
            uint64_t win = get8(l->win_in + x), b = get8(l->plane_b + x), s = get8(l->sprite + x);
            uint64_t a = pick8(win, get8(l->window + x), get8(l->plane_a + x));
            uint64_t a_is = pick8(win, (a & low) | EACH8 * SHOWN_OTHER, a), s_is = (s & low) | EACH8 * (SHOWN_OTHER | SHOWN_HIGH);
            uint64_t c = pick8(some8(b), b, EACH8 * l->backdrop);
            c = pick8(some8(a), a_is, c);
            c = pick8(some8(s), s_is, c);
            c = pick8(high8(b), b, c);
            c = pick8(high8(a) & ~(get8(l->plane_a_under + x) & some8(s) & ~high8(s) & ~win), a_is, c);
            c = pick8(high8(s), s_is, c);
            put8(shown[y] + x, c);
            put8(bgidx[y] + x, pick8(~(c >> 6) & EACH8 & ~get8(overlay[y] + x), c & low, ~0ull));
        }
    }
}

/* The void sea: a cutscene's picture on black (the new game's panorama, a
 * story told in pictures) -- the black round it becomes a dark sea, the
 * water's waves, sheen, caustic light and glints with nothing under them.
 * A frame is such a scene when black covers a good part of it, the picture
 * (what isn't the map, see find_overlays) a part, and the map next to
 * nothing. The sea: black background that isn't the picture's own, and the
 * black bands a picture has along its outside (whole rows and columns of 8 x 8
 * blocks, so it never comes up inside one). Not in space, the flights between
 * the worlds (their song: GitHub issue 16). It follows the picture's palette
 * in and out, so the game's fades take it with them. */
#define SAVED_SOUND   0xECECu                    /* Saved_Sound_Index */
#define SONG_FLIGHT   0x9Bu                      /* Take Off Landeel */
static int void_mode;                            /* this frame's water is the void sea */
static float void_amt;                           /* how much of it shows, 0..1 */
static uint8_t void_black[VDP_MAX_H][VDP_MAX_W];
static inline int black_idx(uint8_t idx) { return (vdp.cram[idx & 0x3F] & 0x0EEE) == 0; }
static int void_prepare(int w, int h) {
    int black = 0, picture = 0, map = 0, bright = 0;
    uint8_t kind[256], light[64];                        /* by what is shown: 1 black, 2 a sprite or the window, 0 the background's */
    for (int i = 0; i < 64; i++) {
        uint16_t c = vdp.cram[i];
        int m = (c >> 1) & 7;
        if (((c >> 5) & 7) > m) m = (c >> 5) & 7;
        if (((c >> 9) & 7) > m) m = (c >> 9) & 7;
        light[i] = (uint8_t)m;
    }
    for (int i = 0; i < 256; i++) kind[i] = i < 0xC0 && black_idx((uint8_t)i) ? 1 : i & SHOWN_OTHER ? 2 : 0;
    int whole = 1;                                       /* (once there is this much of the map, it is no such scene: enough seen) */
    for (int y = 0; y < h && whole; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t s = shown[y][x], k = kind[s];
            if (k == 1) { black++; continue; }
            if (k == 2 || over(x, y)) {
                picture++;
                if (light[s & 0x3F] > bright) bright = light[s & 0x3F];
            } else map++;
        }
        whole = map * 50 <= w * h;
    }
    int n = w * h;
    int flight = rb(SAVED_SOUND) == SONG_FLIGHT;
    int scene = whole && !flight && black * 5 >= n && picture * 16 >= n && map * 50 <= n;
    if (flight) void_amt = 0.0f;
    float target = scene ? clampf((float)bright / 5.0f, 0.0f, 1.0f) : 0.0f;
    void_amt += (target - void_amt) * (target > void_amt ? 0.08f : 0.15f);
    if (void_amt < 0.01f && target == 0.0f) { void_amt = 0.0f; return 0; }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) void_black[y][x] = kind[shown[y][x]] == 1;
    if (!scene) {                                        /* going: what stays black, as it goes */
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) mask[y][x] = void_black[y][x] && !over(x, y);
        return 1;
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) mask[y][x] = void_black[y][x] && !over(x, y);
    /* the picture's own black, from its outside in: while the outermost row or column of it is all black */
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (over(x, y)) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    for (int going = 1; going && x1 >= x0 && y1 >= y0;) {
        going = 0;
        for (int side = 0; side < 4 && x1 >= x0 && y1 >= y0; side++) {
            int ax = x0, bx = x1, ay = y0, by = y1, all = 1;
            if (side == 0) by = ay + 7 < y1 ? ay + 7 : y1;
            if (side == 1) ay = by - 7 > y0 ? by - 7 : y0;
            if (side == 2) bx = ax + 7 < x1 ? ax + 7 : x1;
            if (side == 3) ax = bx - 7 > x0 ? bx - 7 : x0;
            for (int y = ay; y <= by && all; y++)
                for (int x = ax; x <= bx; x++) if (!void_black[y][x]) { all = 0; break; }
            if (!all) continue;
            for (int y = ay; y <= by; y++)
                for (int x = ax; x <= bx; x++) mask[y][x] = 1;
            if (side == 0) y0 = by + 1;
            if (side == 1) y1 = ay - 1;
            if (side == 2) x0 = bx + 1;
            if (side == 3) x1 = ax - 1;
            going = 1;
        }
    }
    return 1;
}

/* the distance to the shore: a sweep down and one back up, each pixel as far as its neighbours are and one more (or a
 * diagonal). A row from the one before it goes four at a time; along itself one by one, but only near a shore */
static void shore_distance(int w, int h) {
    const F4 one = f4(1.0f), diagonal = f4(1.41421356f), cap = f4(DCAP);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < h; i++) {
            int y = pass ? h - 1 - i : i;
            float *d = DIST(y);
            const float *o = i ? DIST(pass ? y + 1 : y - 1) : NULL;   /* the row before */
            if (!pass) {
                if (!mask_any[y]) memset(d, 0, (size_t)w * sizeof *d);
                else for (int x = 0; x < w; x++) d[x] = mask[y][x] ? DCAP : 0.0f;
                d[-1] = d[w] = DFAR;
            }
            if (!mask_any[y]) continue;
            for (int x = 0; o && x < w; x += 4) {
                F4 v = f4_min(f4_load(d + x), f4_add(f4_load(o + x), one));
                v = f4_min(v, f4_min(f4_add(f4_load(o + x - 1), diagonal), f4_add(f4_load(o + x + 1), diagonal)));
                f4_store(d + x, v);
            }
            d[w] = DFAR;
            float last = DFAR;
            for (int k = 0; k < w; k += 8) {                  /* (eight of them, from the end this sweep comes from) */
                int n = w - k < 8 ? w - k : 8, x = pass ? w - k - n : k;
                if (n == 8 && last >= DCAP - 1.0f) {          /* open water: nothing here is nearer by going along the row */
                    I4 far = i4_and(i4_same(i4_bits(f4_load(d + x)), i4_bits(cap)), i4_same(i4_bits(f4_load(d + x + 4)), i4_bits(cap)));
                    if (i4_which(far) == 15) { last = DCAP; continue; }
                }
                for (int j = 0; j < n; j++) {
                    float *v = &d[pass ? x + n - 1 - j : x + j];
                    if (last + 1.0f < *v) *v = last + 1.0f;
                    last = *v;
                }
            }
        }
}

static int water_prepare(const VdpLine *lines, int w, int h) {
    ready = 0;
    void_mode = 0;
    if (!water_on || w > VDP_MAX_W || h > VDP_MAX_H) return 0;
    int mw, mh, cx, cy;
    if (!walkto_field_map(&mw, &mh, &cx, &cy)) { void_amt = 0.0f; return 0; }
    if (!tab_ready) tab_init();
    cam_x = cx + vdp_view_x0;
    cam_y = cy;
    look(lines, w, h);
    int count = 0;
    if (void_prepare(w, h)) {
        void_mode = 1;
        cam_x = cam_y = 0;                               /* the sea stays put: no map moves under it */
        for (int y = 0; y < h; y++) {
            int n = 0;
            for (int x = 0; x < w; x++) n += mask[y][x];
            count += n;
            mask_any[y] = n != 0;
        }
        if (count < 64) return 0;
        goto shore;
    }

    /* 1. the cells */
    static uint8_t wet[GH][GW], inner[GH][GW], near[GH][GW];
    int gx0 = (cam_x >> 4) - 1, gy0 = (cam_y >> 4) - 1;
    int gc = ((cam_x + w - 1) >> 4) - gx0 + 2, gr = ((cam_y + h - 1) >> 4) - gy0 + 2;
    if (gc > GW || gr > GH) return 0;
    int any = 0;
    for (int r = 0; r < gr; r++)
        for (int c = 0; c < gc; c++) any |= wet[r][c] = walkto_cell_code(gx0 + c, gy0 + r) == 9;
    if (!any) return 0;
    for (int r = 0; r < gr; r++)
        for (int c = 0; c < gc; c++) {
            int all = wet[r][c], one = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int rr = r + dy, cc = c + dx;
                    int v = rr >= 0 && cc >= 0 && rr < gr && cc < gc && wet[rr][cc];
                    one |= v;
                    if (!dx || !dy) all &= v;
                }
            inner[r][c] = (uint8_t)all;
            near[r][c] = (uint8_t)one;
        }

    /* 2. the water's colours */
#define CELL_FROM(c) ((gx0 + (c)) * 16 - cam_x < 0 ? 0 : (gx0 + (c)) * 16 - cam_x)      /* the columns a cell has in the view */
#define CELL_TO(c)   ((gx0 + (c)) * 16 - cam_x + 16 > w ? w : (gx0 + (c)) * 16 - cam_x + 16)
    unsigned hist[256] = {0}, total = 0;
    for (int y = 0; y < h; y++) {
        int r = ((cam_y + y) >> 4) - gy0;
        for (int c = 0; c < gc; c++)
            if (inner[r][c]) for (int x = CELL_FROM(c); x < CELL_TO(c); x++) hist[bgidx[y][x]]++;
    }
    for (int i = 0; i < 64; i++) total += hist[i];
    if (total < 192) return 0;
    uint8_t is_water[256] = {0};
    for (int i = 0; i < 64; i++) is_water[i] = hist[i] * 50 >= total;

    /* 3. the mask and the distance to the shore */
    for (int y = 0; y < h; y++) {
        int r = ((cam_y + y) >> 4) - gy0, n = 0;
        memset(mask[y], 0, (size_t)w);
        for (int c = 0; c < gc; c++)
            if (near[r][c]) for (int x = CELL_FROM(c); x < CELL_TO(c); x++) n += mask[y][x] = is_water[bgidx[y][x]];
        count += n;
        mask_any[y] = n != 0;
    }
    if (count < 64) return 0;
shore:;
    shore_distance(w, h);
    t_now = (float)frame_count * (1.0f / 60.0f);
    found = count;
    fw = w;
    fh = h;
    ready = 1;
    return 1;
}

/* ------------------------------------------------------------------ drawing */
/* the waves: swells to chop, crossing (map pixels; a in pixels of height) */
typedef struct { float kx, ky, w, a, p; } Wave;
#define WAVE(dx, dy, len, speed, amp, ph) {6.2831853f / (len) * (dx), 6.2831853f / (len) * (dy), speed, amp, ph}
static const Wave WAVES[] = {
    WAVE(0.80f, 0.60f, 40.0f, 1.10f, 1.00f, 0.0f),
    WAVE(-0.55f, 0.84f, 25.0f, 1.50f, 0.62f, 1.3f),
    WAVE(0.20f, -0.98f, 15.0f, 2.00f, 0.36f, 2.1f),
    WAVE(0.96f, -0.28f, 9.0f, 2.60f, 0.20f, 4.0f),
};
#define NWAVES (int)(sizeof WAVES / sizeof WAVES[0])

static float col[VDP_MAX_H][VDP_MAX_W][4];       /* what lies under the water (step 4): red, green, blue, and nothing */
static uint32_t res[VDP_MAX_H][VDP_MAX_W];       /* the water, per game pixel (step 5), 0xRRGGBB */

/* 4. the water's colours averaged over 5 x 5 water pixels (the game's dither
 * becomes the smooth colour it stands for) with a little of its texture
 * kept, then spread two pixels past the edge */
typedef struct { const uint32_t *pixels; int stride; } ColourRows;
static inline uint64_t channels(uint32_t p) {            /* red, green, blue and a one, 16 bits each: 25 of them can be added up */
    return (uint64_t)(p >> 16 & 255) | (uint64_t)(p >> 8 & 255) << 16 | (uint64_t)(p & 255) << 32 | 1ull << 48;
}
static void colour_rows(void *ctx, int y0, int y1) {
    const ColourRows *q = ctx;
    uint64_t sum[5][VDP_MAX_W];                          /* five rows' own sums, each over five of their pixels; by y % 5 */
    float part[26];                                      /* (how much one of n is) */
    for (int n = 1; n < 26; n++) part[n] = 0.78f / (float)n;
    const F4 texture = f4(0.22f);
    for (int y = y0 - 4; y < y1; y++) {
        int in = y + 2;                                  /* the row that comes into the five */
        if (in >= 0) {
            uint64_t *to = sum[in % 5], s5 = 0;
            if (in >= fh || !mask_any[in]) memset(to, 0, (size_t)fw * sizeof *to);
            else {
                const uint8_t *m = mask[in];
                const uint32_t *p = q->pixels + (size_t)in * (size_t)q->stride;
                for (int x = 0; x < 2 && x < fw; x++) if (m[x]) s5 += channels(p[x]);
                for (int x = 0; x < fw; x++) {
                    if (x + 2 < fw && m[x + 2]) s5 += channels(p[x + 2]);
                    if (x - 3 >= 0 && m[x - 3]) s5 -= channels(p[x - 3]);
                    to[x] = s5;
                }
            }
        }
        if (y < y0 || !mask_any[y]) continue;
        const uint32_t *p = q->pixels + (size_t)y * (size_t)q->stride;
        for (int x = 0; x < fw; x++) {
            if (!mask[y][x]) continue;
            uint64_t s = sum[y % 5][x] + sum[(y + 1) % 5][x] + sum[(y + 2) % 5][x];
            if (y >= 1) s += sum[(y + 4) % 5][x];
            if (y >= 2) s += sum[(y + 3) % 5][x];
            f4_store(col[y][x], f4_add(f4_mul(f4_of(i4_words(s)), f4(part[s >> 48])), f4_mul(f4_of(i4_words(channels(p[x]))), texture)));
        }
    }
}
static void water_colour(const uint32_t *pixels, int src_stride) {
    static uint8_t have_at[VDP_MAX_H + 2][VDP_MAX_W + 16], next_at[VDP_MAX_H + 2][VDP_MAX_W + 16];   /* (nothing all round the picture) */
#define HAVE(y) (have_at[(y) + 1] + 8)
    static const int8_t DX[8] = {-1, 0, 1, -1, 1, -1, 0, 1}, DY[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    ColourRows q = {pixels, src_stride};
    par_rows(colour_rows, &q, fh);
    memset(have_at, 0, sizeof have_at);
    for (int y = 0; y < fh; y++) if (mask_any[y]) memcpy(HAVE(y), mask[y], (size_t)fw);
    for (int ring = 0; ring < 2; ring++) {
        memcpy(next_at, have_at, sizeof next_at);
        for (int y = 0; y < fh; y++) {
            const uint8_t *up = HAVE(y - 1), *at = HAVE(y), *down = HAVE(y + 1);
            for (int x8 = 0; x8 < fw; x8 += 8) {
                uint64_t round = get8(up + x8) | get8(at + x8) | get8(down + x8);     /* those with one beside them ... */
                round |= get8(up + x8 - 1) | get8(at + x8 - 1) | get8(down + x8 - 1) | get8(up + x8 + 1) | get8(at + x8 + 1) | get8(down + x8 + 1);
                round &= ~get8(at + x8);                                              /* ... that are none themselves */
                for (int x = x8; round; x++, round >>= 8) {
                    if (!(round & 1)) continue;
                    if (x >= fw) break;
                    F4 s = f4(0.0f);
                    int n = 0;
                    for (int k = 0; k < 8; k++) {
                        int xx = x + DX[k], yy = y + DY[k];
                        if (!HAVE(yy)[xx]) continue;
                        s = f4_add(s, f4_load(col[yy][xx]));
                        n++;
                    }
                    f4_store(col[y][x], f4_div(s, f4((float)n)));
                    next_at[y + 1][x + 8] = 1;
                }
            }
        }
        memcpy(have_at, next_at, sizeof have_at);
    }
#undef HAVE
}

/* the waves' slope and the caustics' wave, every second map pixel (they are
 * 9 to 40 pixels long): interpolated for each pixel */
#define FW (VDP_MAX_W / 2 + 4)
#define FH (VDP_MAX_H / 2 + 2)
static float f_gx[FH][FW], f_gy[FH][FW], f_cv[FH][FW];
static uint8_t f_need[FH][FW];
static void wave_rows(void *ctx, int j0, int j1) {
    (void)ctx;
    float t = t_now;
    for (int j = j0; j < j1; j++)
        for (int i = 0; i < FW; i += 4) {
            uint32_t need;
            memcpy(&need, &f_need[j][i], 4);
            if (!need) continue;
            const float at[4] = {(float)(cam_x + 2 * i), (float)(cam_x + 2 * i + 2), (float)(cam_x + 2 * i + 4), (float)(cam_x + 2 * i + 6)};
            F4 X = f4_load(at), Y = f4((float)(cam_y + 2 * j)), gx = f4(0.0f), gy = f4(0.0f);
            for (int k = 0; k < NWAVES; k++) {
                const Wave *wv = &WAVES[k];
                F4 a = f4_add(f4_sub(f4_add(f4_mul(f4(wv->kx), X), f4_mul(f4(wv->ky), Y)), f4(wv->w * t)), f4(wv->p));
                F4 c = f4_mul(fcos4(a), f4(wv->a));
                gx = f4_add(gx, f4_mul(c, f4(wv->kx)));
                gy = f4_add(gy, f4_mul(c, f4(wv->ky)));
            }
            F4 ca = fsin4(f4_add(f4_add(f4_mul(f4(0.27f), X), f4(0.6f * t)), f4_mul(f4(1.2f), fsin4(f4_sub(f4_mul(f4(0.16f), Y), f4(0.35f * t))))));
            F4 cb = fsin4(f4_add(f4_sub(f4_mul(f4(0.24f), Y), f4(0.5f * t)), f4_mul(f4(1.1f), fsin4(f4_add(f4_mul(f4(0.15f), X), f4(0.4f * t))))));
            F4 cc = fsin4(f4_add(f4_mul(f4(0.17f), f4_add(X, Y)), f4(0.3f * t)));
            f4_store(&f_gx[j][i], gx);
            f4_store(&f_gy[j][i], gy);
            f4_store(&f_cv[j][i], f4_mul(f4_add(f4_add(ca, cb), cc), f4(1.0f / 3.0f)));
        }
}
static void wave_fields(void) {
    memset(f_need, 0, sizeof f_need);
    for (int y = 0; y < fh; y++) {
        if (!mask_any[y]) continue;
        uint8_t *a = f_need[y >> 1], *b = f_need[(y >> 1) + 1], before = 0;
        for (int i = 0; i <= (fw + 1) >> 1; i++) {       /* a pixel needs the points at both sides of it, here and below */
            uint8_t m = i * 2 < fw ? mask[y][i * 2] | (i * 2 + 1 < fw && mask[y][i * 2 + 1]) : 0;
            a[i] |= m | before;
            b[i] |= m | before;
            before = m;
        }
    }
    par_rows(wave_rows, NULL, FH);
}

/* 5. the game's pixels of water, each at its centre, four at a time (from x on, a multiple of 4; any that are not water
 * are worked out with the rest, and never looked at) */
static void water_four(int x, int y) {
    const float LX = -0.6f, LY = -0.8f;                  /* the light: from the top left */
    const F4 one = f4(1.0f);
    const float column[4] = {(float)x, (float)(x + 1), (float)(x + 2), (float)(x + 3)}, map_x[4] = {(float)(cam_x + x), (float)(cam_x + x + 1), (float)(cam_x + x + 2), (float)(cam_x + x + 3)};
    static const float ODD[4] = {0.25f, 0.75f, 0.25f, 0.75f};
    float t = t_now;
    int i = x >> 1, j = y >> 1;
    F4 fx = f4_load(ODD), fy = f4(((float)(y & 1) + 0.5f) * 0.5f), nx = f4_sub(one, fx), ny = f4_sub(one, fy);
    F4 w00 = f4_mul(nx, ny), w10 = f4_mul(fx, ny), w01 = f4_mul(nx, fy), w11 = f4_mul(fx, fy);
#define FIELD(f) f4_add(f4_add(f4_add(f4_mul(f4_twice(&f[j][i]), w00), f4_mul(f4_twice(&f[j][i + 1]), w10)), f4_mul(f4_twice(&f[j + 1][i]), w01)), f4_mul(f4_twice(&f[j + 1][i + 1]), w11))
    F4 gx = FIELD(f_gx), gy = FIELD(f_gy), cv = FIELD(f_cv);
#undef FIELD
    F4 d = f4_load(DIST(y) + x);
    /* what lies under the water, bent along the waves' slope */
    F4 su = f4_sub(f4_load(column), f4_mul(gx, f4(1.3f))), sv = f4_sub(f4((float)y), f4_mul(gy, f4(1.3f)));
    I4 sx = i4_sub(f4_int(f4_add(su, f4(64.0f))), i4(64)), sy = i4_sub(f4_int(f4_add(sv, f4(64.0f))), i4(64));   /* floor, without a call */
    F4 ax = f4_sub(su, f4_of(sx)), ay = f4_sub(sv, f4_of(sy));
#define INSIDE(s, a, most) do { \
        I4 lo = i4_less(s, i4(0)), hi = i4_less(i4(most), s); \
        s = i4_pick(lo, i4(0), i4_pick(hi, i4(most), s)); \
        a = f4_bits(i4_pick(lo, i4(0), i4_pick(hi, i4_bits(one), i4_bits(a)))); \
    } while (0)
    INSIDE(sx, ax, fw - 2);
    INSIDE(sy, ay, fh - 2);
#undef INSIDE
    int32_t cx[4], cy[4];
    i4_store(cx, sx);
    i4_store(cy, sy);
    F4 na = f4_sub(one, ax), nb = f4_sub(one, ay), b00 = f4_mul(na, nb), b10 = f4_mul(ax, nb), b01 = f4_mul(na, ay), b11 = f4_mul(ax, ay), rgb[3];
    F4 p[4][4];
    for (int k = 0; k < 4; k++) {
        const float *c = col[cy[k]][cx[k]], *e = col[cy[k] + 1][cx[k]];
        p[0][k] = f4_load(c); p[1][k] = f4_load(c + 4); p[2][k] = f4_load(e); p[3][k] = f4_load(e + 4);
    }
    for (int k = 0; k < 4; k++) f4_turn(&p[k][0], &p[k][1], &p[k][2], &p[k][3]);
    for (int k = 0; k < 3; k++) rgb[k] = f4_add(f4_add(f4_add(f4_mul(p[0][k], b00), f4_mul(p[1][k], b10)), f4_mul(p[2][k], b01)), f4_mul(p[3][k], b11));
    F4 r = rgb[0], g = rgb[1], b = rgb[2];
    /* the light it catches fades with the water itself (the game's fades to
     * black); the void sea has no water under it, and its own fade */
    F4 lit = void_mode ? one : clamp4(f4_mul(f4_add(f4_add(r, g), b), f4(1.0f / 120.0f)), 0.0f, 1.0f);
    F4 deep = smooth4(2.0f, 1.0f / 7.0f, d);             /* deep water a little darker */
    r = f4_mul(r, f4_sub(one, f4_mul(f4(0.09f), deep)));
    g = f4_mul(g, f4_sub(one, f4_mul(f4(0.05f), deep)));
    b = f4_mul(b, f4_sub(one, f4_mul(f4(0.01f), deep)));
    /* the waves lit: faces toward the light brighter, away darker, and a
     * sheen where they catch it */
    F4 sl = f4_mul(f4_add(f4_mul(gx, f4(LX)), f4_mul(gy, f4(LY))), f4(1.6f));
    F4 shade = f4_add(f4(1.04f), f4_mul(f4(0.36f), clamp4(sl, -1.0f, 1.0f)));
    r = f4_mul(r, shade); g = f4_mul(g, shade); b = f4_mul(b, shade);
#define TOWARD(c, to, k) c = f4_add(c, f4_mul(f4_sub(f4(to), c), k))
    F4 spec = clamp4(f4_mul(f4_sub(sl, f4(0.2f)), f4(1.5f)), 0.0f, 1.0f);
    spec = f4_mul(f4_mul(f4_mul(f4_mul(spec, spec), f4_sub(f4(3.0f), f4_mul(f4(2.0f), spec))), f4(0.55f)), lit);
    TOWARD(r, 225.0f, spec); TOWARD(g, 240.0f, spec); TOWARD(b, 255.0f, spec);
    /* caustic light, faint, where three slower waves cross */
    F4 k = f4_sub(one, f4_abs(cv));
    k = f4_mul(k, k); k = f4_mul(k, k); k = f4_mul(k, k);
    k = f4_mul(k, f4_mul(f4_mul(f4(0.14f), smooth4(1.0f, 1.0f / 3.0f, d)), lit));
    r = f4_add(r, f4_mul(k, f4(170.0f))); g = f4_add(g, f4_mul(k, f4(215.0f))); b = f4_add(b, f4_mul(k, f4(240.0f)));
    I4 shore = f4_less(d, f4(2.4f));
    if (i4_which(shore)) {                               /* foam along the shore, washing in and out */
        F4 X = f4_add(f4_load(map_x), f4(0.5f)), Y = f4((float)(cam_y + y) + 0.5f);
        F4 wash = fsin4(f4_add(f4_add(f4_mul(f4(0.21f), X), f4_mul(f4(0.17f), Y)), f4(0.6f * t)));
        wash = fsin4(f4_add(f4_sub(f4(t * 2.0f), f4_mul(d, f4(2.6f))), f4_mul(f4(0.9f), wash)));
        F4 f = f4_mul(f4_sub(one, smooth4(0.4f, 0.5f, d)), f4_add(f4(0.5f), f4_mul(f4(0.5f), wash)));
        f = f4_mul(f, void_mode ? f4(0.16f) : f4_mul(f4(0.42f), lit));   /* the void: a faint glow round the picture */
        f = f4_bits(i4_and(shore, i4_bits(f)));
        TOWARD(r, 232.0f, f); TOWARD(g, 242.0f, f); TOWARD(b, 248.0f, f);
    }
#undef TOWARD
    if (void_mode) { F4 v = f4(void_amt); r = f4_mul(r, v); g = f4_mul(g, v); b = f4_mul(b, v); }
    I4 out = i4_or(i4_or(i4_shl(f4_int(clamp4(r, 0.0f, 255.0f)), 16), i4_shl(f4_int(clamp4(g, 0.0f, 255.0f)), 8)), f4_int(clamp4(b, 0.0f, 255.0f)));
    i4_store(&res[y][x], out);
}

/* the glints: a soft point with a short cross, its shape made once per scale */
static void glints(uint32_t *out, int stride, int ds) {
    enum { KR = 8 };
    static float kern[2 * KR + 1][2 * KR + 1];
    static int kern_ds;
    if (kern_ds != ds) {
        float rad = 1.6f * (float)ds;
        for (int y = -KR; y <= KR; y++)
            for (int x = -KR; x <= KR; x++) {
                float r2 = (float)(x * x + y * y) / (rad * rad);
                float a = expf(-r2 * 4.0f);
                if (abs(x) == 0 || abs(y) == 0) a += expf(-sqrtf(r2) * 2.2f) * 0.6f;
                kern[y + KR][x + KR] = clampf(a * 0.85f, 0, 1);
            }
        kern_ds = ds;
    }
    int R = (int)ceilf(1.6f * (float)ds) + 1;
    if (R > KR) R = KR;
    const int G = 9;                                     /* one possible glint per 9 x 9 map pixels */
    int gx0 = (cam_x >> 0) / G - 1, gy0 = cam_y / G - 1;
    int gx1 = (cam_x + fw) / G + 1, gy1 = (cam_y + fh) / G + 1;
    for (int gy = gy0; gy <= gy1; gy++)
        for (int gx = gx0; gx <= gx1; gx++) {
            uint32_t hsh = (uint32_t)gx * 73856093u ^ (uint32_t)gy * 19349663u;
            hsh ^= hsh >> 13; hsh *= 0x5bd1e995u; hsh ^= hsh >> 15;
            float phase = (float)(hsh & 1023) * (6.2831853f / 1024.0f);
            float speed = 0.7f + (float)((hsh >> 10) & 63) * (1.0f / 64.0f);
            float b = fsin(t_now * speed + phase);
            if (b < 0.965f) continue;
            int px = gx * G + (int)((hsh >> 16) & 7) - cam_x, py = gy * G + (int)((hsh >> 19) & 7) - cam_y;
            if (px < 1 || py < 1 || px >= fw - 1 || py >= fh - 1 || !mask[py][px] || DIST(py)[px] < 2.5f) continue;
            const float *u = col[py][px];                /* fading with the water, or the void's own fade */
            float k = (b - 0.965f) * (1.0f / 0.035f) *
                      (void_mode ? void_amt : clampf((u[0] + u[1] + u[2]) * (1.0f / 120.0f), 0.0f, 1.0f));
            if (k <= 0.0f) continue;
            int cx = px * ds + ds / 2, cy = py * ds + ds / 2;
            for (int y = -R; y <= R; y++) {
                if (cy + y < 0 || cy + y >= fh * ds) continue;
                uint32_t *row = out + (size_t)(cy + y) * stride;
                for (int x = -R; x <= R; x++) {
                    if (cx + x < 0 || cx + x >= fw * ds) continue;
                    float a = kern[y + KR][x + KR] * k;
                    if (a <= 0.01f) continue;
                    uint32_t p = row[cx + x];
                    float rr = (float)((p >> 16) & 255), gg = (float)((p >> 8) & 255), bb = (float)(p & 255);
                    rr += (255 - rr) * a; gg += (255 - gg) * a; bb += (255 - bb) * a;
                    row[cx + x] = 0xFF000000u | (uint32_t)rr << 16 | (uint32_t)gg << 8 | (uint32_t)bb;
                }
            }
        }
}

/* The water's two heavy passes, the game's rows in pieces on several cores
 * (par.h): each row's water pixels (step 5), and each row up to the
 * display (step 6). A piece writes only its own rows. */
static uint8_t lent[VDP_MAX_H][VDP_MAX_W];
typedef struct {
    uint32_t *out;
    int w, h, stride, ds;
    int wt[4], side[4];                                  /* per sub-pixel: the neighbour's weight (of 256), which way */
} WaterRows;

static void water_pixel_rows(void *ctx, int y0, int y1) {
    const WaterRows *q = ctx;
    for (int y = y0; y < y1; y++)
        for (int x = 0; mask_any[y] && x < q->w; x += 4) {
            uint32_t m;
            memcpy(&m, &mask[y][x], 4);
            if (m) water_four(x, y);
        }
}

/* two pixels' colours mixed by weights of 256, all three channels in one go: each with 16 bits of room, red and blue in
 * the lower half, green in the upper */
#define ROOM 0x000000FF00FF00FFull
static inline uint64_t roomy(uint32_t c) { return (c & 0xFF00FFu) | (uint64_t)(c & 0x00FF00u) << 24; }

static void water_up_rows(void *ctx, int y0, int y1) {
    const WaterRows *q = ctx;
    uint32_t *out = q->out;
    int w = q->w, h = q->h, stride = q->stride, ds = q->ds;
    const int *wt = q->wt, *side = q->side;
    uint64_t col_v[VDP_MAX_W];
    uint8_t is[VDP_MAX_W];                               /* (water, or lent by it) */
    for (int y = y0; y < y1; y++) {
        if (!mask_any[y]) continue;
        for (int x = 0; x < w; x += 8) put8(is + x, get8(mask[y] + x) | get8(lent[y] + x));
        for (int j = 0; j < ds; j++) {
            int ny = y + side[j], in = ny >= 0 && ny < h;
            unsigned ay = (unsigned)wt[j];
            for (int x = 0; x < w; x++) {
                if (!is[x]) continue;
                uint64_t a = roomy(res[y][x]);
                uint64_t b = in && (mask[ny][x] | lent[ny][x]) ? roomy(res[ny][x]) : a;
                col_v[x] = (a * (256 - ay) + b * ay) >> 8 & ROOM;
            }
            uint32_t *dst = out + (size_t)(y * ds + j) * stride;
            for (int x = 0; x < w; x++) {
                if (!mask[y][x]) continue;
                uint64_t a = col_v[x], next[2] = {x > 0 && is[x - 1] ? col_v[x - 1] : a, x + 1 < w && is[x + 1] ? col_v[x + 1] : a};
                for (int i = 0; i < ds; i++) {
                    uint64_t v = (a * (unsigned)(256 - wt[i]) + next[side[i] > 0] * (unsigned)wt[i]) >> 8 & ROOM;
                    dst[x * ds + i] = 0xFF000000u | (uint32_t)(v | v >> 24);
                }
            }
        }
    }
}

static void water_draw(const uint32_t *pixels, int src_stride, int w, int h, uint32_t *out, int stride, int ds) {
    if (!ready || w != fw || h != fh || ds < 1 || ds > 4 || w < 2 || h < 2) return;
    water_colour(pixels, src_stride);
    wave_fields();
    WaterRows q = {out, w, h, stride, ds, {0, 0, 0, 0}, {0, 0, 0, 0}};
    par_rows(water_pixel_rows, &q, h);
    /* 6. up to the display: each screen pixel of water blended from the four
     * game pixels round it, three channels to a multiply -- down the column
     * first, then along the row. A neighbour that isn't water lends the
     * average of the water beside it. */
    static const uint8_t DRY[VDP_MAX_W];
    for (int y = 0; y < h; y++) {
        const uint8_t *up = y > 0 ? mask[y - 1] : DRY, *down = y + 1 < h ? mask[y + 1] : DRY;
        memset(lent[y], 0, (size_t)w);
        if (!mask_any[y] && !(y > 0 && mask_any[y - 1]) && !(y + 1 < h && mask_any[y + 1])) continue;
        for (int x8 = 0; x8 < w; x8 += 8) {
            uint64_t m = get8(mask[y] + x8), round = m << 8 | m >> 8 | get8(up + x8) | get8(down + x8);
            if (x8 > 0) round |= mask[y][x8 - 1];
            if (x8 + 8 < w) round |= (uint64_t)mask[y][x8 + 8] << 56;
            round &= ~m;
            for (int x = x8; round && x < w; x++, round >>= 8) {
                if (!(round & 1)) continue;
                unsigned s4[4] = {0, 0, 0, 0};
                for (int k = 0; k < 4; k++) {
                    int xx = x + (k == 0 ? -1 : k == 1 ? 1 : 0), yy = y + (k == 2 ? -1 : k == 3 ? 1 : 0);
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h || !mask[yy][xx]) continue;
                    uint32_t c = res[yy][xx];
                    s4[0] += c >> 16 & 255; s4[1] += c >> 8 & 255; s4[2] += c & 255; s4[3]++;
                }
                if (s4[3]) {
                    res[y][x] = (s4[0] / s4[3]) << 16 | (s4[1] / s4[3]) << 8 | (s4[2] / s4[3]);
                    lent[y][x] = 1;
                }
            }
        }
    }
    for (int k = 0; k < ds; k++) {
        float v = ((float)k + 0.5f) / (float)ds - 0.5f;
        q.wt[k] = (int)(fabsf(v) * 256.0f + 0.5f);
        q.side[k] = v < 0 ? -1 : 1;
    }
    par_rows(water_up_rows, &q, h);
    glints(out, stride, ds);
}

/* ================================================================== trees
 * Trees that move in the breeze. Their crowns are what the game draws with
 * priority (the party passes behind them) and their trunks stand on solid
 * cells; both are drawn over the ground's own colours. So, per pixel: a
 * background pixel on a priority tile or a solid cell, greenish, in a colour
 * the walkable ground doesn't use, is foliage. Joined (8 ways) they make
 * each tree; its lowest pixel is where it stands. Drawn at the display's
 * resolution: each crown leans with the wind, more the higher it is (the
 * trunk's foot never moves), each tree on its own phase from where it
 * stands; light flickers through the leaves. Where a crown leans away from
 * where it was, the ground beside it shows through. */
static int trees_on = 1, tready, tw_, th_, tcam_x, tcam_y;
void fieldfx_set_trees(int on) { trees_on = on; }
int  fieldfx_trees(void) { return trees_on; }

#define TMAXC 96                                  /* trees in view at most */
typedef struct { int x0, y0, x1, y1, n; float base, x_mid; } Tree;
static Tree trees[TMAXC];
static int ntrees;
static uint8_t tid[VDP_MAX_H][VDP_MAX_W];         /* the tree a pixel belongs to (1-based), 0 none */

static int greenish(int idx) {
    uint32_t c = vdp_color(idx);
    int r = (int)(c >> 16 & 255), g = (int)(c >> 8 & 255), b = (int)(c & 255);
    return g > r + 12 && g > b + 12;
}

static int trees_prepare(const VdpLine *lines, int w, int h) {
    tready = 0;
    ntrees = 0;
    if (!trees_on || w > VDP_MAX_W || h > VDP_MAX_H) return 0;
    int mw, mh, cx, cy;
    if (!walkto_field_map(&mw, &mh, &cx, &cy)) return 0;
    if (!tab_ready) tab_init();
    tcam_x = cx + vdp_view_x0;
    look(lines, w, h);
    t_now = (float)frame_count * (1.0f / 60.0f);
    tcam_y = cy;
    /* the cells: solid or not */
    static uint8_t solidc[GH][GW];
    int gx0 = (tcam_x >> 4) - 1, gy0 = (tcam_y >> 4) - 1;
    int gc = ((tcam_x + w - 1) >> 4) - gx0 + 2, gr = ((tcam_y + h - 1) >> 4) - gy0 + 2;
    if (gc > GW || gr > GH) return 0;
    for (int r = 0; r < gr; r++)
        for (int c = 0; c < gc; c++) solidc[r][c] = walkto_cell_code(gx0 + c, gy0 + r) == 8;
    /* the ground's colours: background pixels on walkable cells, without priority */
#undef CELL_FROM
#undef CELL_TO
#define CELL_FROM(c) ((gx0 + (c)) * 16 - tcam_x < 0 ? 0 : (gx0 + (c)) * 16 - tcam_x)
#define CELL_TO(c)   ((gx0 + (c)) * 16 - tcam_x + 16 > w ? w : (gx0 + (c)) * 16 - tcam_x + 16)
    unsigned hist[256] = {0}, total = 0;
    for (int y = 0; y < h; y++) {
        int r = ((tcam_y + y) >> 4) - gy0;
        for (int c = 0; c < gc; c++)
            if (!solidc[r][c]) for (int x = CELL_FROM(c); x < CELL_TO(c); x++) hist[shown[y][x]]++;
    }
    for (int i = 0; i < 64; i++) total += hist[i];
    /* foliage, and each tree: a crown (priority) in any green; on a solid cell, a green the ground doesn't use */
    uint8_t leaf[2][256] = {{0}, {0}};                   /* by what is shown: on an open cell, on a solid one */
    int greens = 0;
    for (int i = 0; i < 64; i++) {
        int green = greenish(i), ground = total && hist[i] * 50 >= total;
        leaf[0][SHOWN_HIGH | i] = leaf[1][SHOWN_HIGH | i] = (uint8_t)green;
        leaf[1][i] = green && !ground;
        greens |= green;
    }
    memset(tid, 0, sizeof tid);
    if (!greens) return 0;
    static uint8_t cand[VDP_MAX_H][VDP_MAX_W];
    for (int y = 0; y < h; y++) {
        int r = ((tcam_y + y) >> 4) - gy0;
        for (int c = 0; c < gc; c++) {
            const uint8_t *is = leaf[solidc[r][c]];
            for (int x = CELL_FROM(c); x < CELL_TO(c); x++) cand[y][x] = is[shown[y][x]] & !overlay[y][x];
        }
    }
    static int32_t stack[VDP_MAX_H * VDP_MAX_W];
    for (int y0 = 0; y0 < h; y0++)
        for (int x0 = 0; x0 < w; x0++) {
            if (!cand[y0][x0] || tid[y0][x0]) continue;
            if (ntrees >= TMAXC) break;
            Tree *T = &trees[ntrees];
            int id = ntrees + 1, sp = 0;
            T->x0 = T->x1 = x0; T->y0 = T->y1 = y0; T->n = 0;
            stack[sp++] = y0 * VDP_MAX_W + x0;
            tid[y0][x0] = (uint8_t)id;
            while (sp) {
                int i = stack[--sp], x = i % VDP_MAX_W, y = i / VDP_MAX_W;
                T->n++;
                if (x < T->x0) T->x0 = x;
                if (x > T->x1) T->x1 = x;
                if (y < T->y0) T->y0 = y;
                if (y > T->y1) T->y1 = y;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h || !cand[yy][xx] || tid[yy][xx]) continue;
                        tid[yy][xx] = (uint8_t)id;
                        stack[sp++] = yy * VDP_MAX_W + xx;
                    }
            }
            /* a tree: big enough, and taller than about a third of its width
             * (a hedge or a field of tall grass is long and low) */
            int tw = T->x1 - T->x0 + 1, th = T->y1 - T->y0 + 1;
            if (T->n < 24 || th < 10 || th * 3 < tw) {
                for (int y = T->y0; y <= T->y1; y++)
                    for (int x = T->x0; x <= T->x1; x++)
                        if (tid[y][x] == id) tid[y][x] = 0xFF;          /* seen, not a tree */
                continue;
            }
            T->base = (float)T->y1 + 1.0f;
            T->x_mid = (float)(tcam_x + (T->x0 + T->x1) / 2);
            ntrees++;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (tid[y][x] == 0xFF) tid[y][x] = 0;
    tw_ = w;
    th_ = h;
    tready = ntrees > 0;
    return tready;
}

/* how far a tree leans at height y (game pixels, + = right): what of it is the same all the way up, and the rest */
typedef struct { float wind, gust; } Breeze;
static Breeze breeze(const Tree *T, float t) {
    float X = T->x_mid;
    float wind = 0.62f * fsin(t * 1.15f + X * 0.021f) + 0.28f * fsin(t * 2.7f + X * 0.083f + 1.3f)
               + 0.10f * fsin(t * 5.3f + X * 0.19f);
    float gust = 0.6f + 0.4f * fsin(t * 0.23f + X * 0.004f);   /* the breeze rises and falls */
    return (Breeze){(0.5f + 1.5f * gust) * wind, 0.4f + 0.6f * gust};
}
static float lean(const Tree *T, Breeze z, float y, float t) {
    float hgt = T->base - (float)T->y0;
    float k = clampf((T->base - y) / hgt, 0, 1);
    k = k * sqrtf(k);                                    /* more at the tips */
    float X = T->x_mid;
    /* and the leaves rustle: a quick flutter that differs up the crown */
    float flutter = 0.32f * fsin(t * 7.3f + y * 0.85f + X * 0.37f) + 0.18f * fsin(t * 11.1f - y * 1.3f + X * 0.11f);
    return (z.wind + flutter * z.gust) * k;
}

/* The display's rows in pieces on several cores (par.h). Each piece draws all the trees, the ones in front last, but
 * only its own rows of them. */
typedef struct { const uint32_t *pixels; uint32_t *out; int src_stride, stride, ds; } TreeRows;
static void tree_rows(void *ctx, int Y0, int Y1) {
    const TreeRows *q = ctx;
    int ds = q->ds;
    float t = t_now, inv = 1.0f / (float)ds;
    for (int k = 0; k < ntrees; k++) {
        const Tree *T = &trees[k];
        int id = k + 1;
        int xa = T->x0 - 3 < 0 ? 0 : T->x0 - 3, xb = T->x1 + 3 >= tw_ ? tw_ - 1 : T->x1 + 3;
        int Ya = T->y0 * ds > Y0 ? T->y0 * ds : Y0, Yb = T->y1 * ds + ds < Y1 ? T->y1 * ds + ds : Y1, flick_y = -1;
        float flick[VDP_MAX_W];                          /* the flicker of each of the row's leaves */
        uint32_t leaf[VDP_MAX_W];                        /* ... and its colour, at this height */
        if (Ya >= Yb) continue;
        Breeze z = breeze(T, t);
        for (int Y = Ya; Y < Yb; Y++) {
            float v = ((float)Y + 0.5f) * inv;
            int sy = (int)v;
            float dx = lean(T, z, v, t);
            const uint32_t *src = q->pixels + (size_t)sy * (size_t)q->src_stride;
            const uint8_t *whose = tid[sy];
            uint32_t *dst = q->out + (size_t)Y * (size_t)q->stride;
            /* light through the leaves: a slow flicker, by pixel */
            if (sy != flick_y) {
                flick_y = sy;
                for (int x = T->x0; x <= T->x1; x++)
                    if (whose[x] == id)
                        flick[x] = fsin(0.9f * (float)(tcam_x + x) + 0.7f * (float)(tcam_y + sy) + t * 2.6f
                                        + 0.8f * fsin(0.31f * (float)(tcam_x + x) - t * 1.4f));
            }
            float high = clampf((T->base - v) / (T->base - (float)T->y0), 0, 1);
            for (int x = T->x0; x <= T->x1; x++) {
                if (whose[x] != id) continue;
                uint32_t p = src[x];
                float m = 1.0f + 0.07f * flick[x] * high;
                uint32_t r = (uint32_t)clampf((float)(p >> 16 & 255) * m, 0, 255);
                uint32_t g = (uint32_t)clampf((float)(p >> 8 & 255) * m, 0, 255);
                uint32_t b = (uint32_t)clampf((float)(p & 255) * m, 0, 255);
                leaf[x] = 0xFF000000u | r << 16 | g << 8 | b;
            }
            for (int X = xa * ds; X <= xb * ds + ds - 1; X++) {
                float u = ((float)X + 0.5f) * inv;
                int sx = (int)(u - dx + 64.0f) - 64;
                if (sx >= 0 && sx < tw_ && whose[sx] == id) { dst[X] = leaf[sx]; continue; }
                int ox = (int)u;
                if (whose[ox] != id) continue;
                /* the crown leant away: the ground beside it, nearest first */
                for (int d = 1; d <= 4; d++) {
                    int l = ox - d, r = ox + d;
                    if (l >= 0 && !whose[l] && bgidx[sy][l] != 0xFF) { dst[X] = src[l]; break; }
                    if (r < tw_ && !whose[r] && bgidx[sy][r] != 0xFF) { dst[X] = src[r]; break; }
                }
            }
        }
    }
}

static void trees_draw(const uint32_t *pixels, int src_stride, uint32_t *out, int stride, int ds) {
    TreeRows q = {pixels, out, src_stride, stride, ds};
    par_rows(tree_rows, &q, th_ * ds);
}

/* ================================================================== a memory
 * A flashback (scenevox_memory): the scene -- not the boxes, portraits and
 * pictures over it, nor the menus -- turns to warm sepia, darkens toward
 * the edges, and a fine grain flickers over it, like an old film. */
static float mem_amt;
static int mem_ready, mem_w, mem_h;
static uint8_t mem_box[VDP_MAX_H][VDP_MAX_W];       /* 1: a box or window, left as it is */

static int memory_prepare(const VdpLine *lines, int w, int h) {
    mem_ready = 0;
    mem_amt = scenevox_memory();
    if (mem_amt < 0.004f || w > VDP_MAX_W || h > VDP_MAX_H) return 0;
    int mw, mh, cx, cy;
    if (!walkto_field_map(&mw, &mh, &cx, &cy)) return 0;
    find_overlays(lines, w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) mem_box[y][x] = overlay[y][x] || (lines[y].win_in[x] && lines[y].window[x]);
    mem_w = w;
    mem_h = h;
    mem_ready = 1;
    return 1;
}

typedef struct { uint32_t *out; int stride, ds; } MemoryRows;
static void memory_rows(void *ctx, int Y0, int Y1) {
    const MemoryRows *q = ctx;
    uint32_t *out = q->out;
    int stride = q->stride, ds = q->ds;
    float m = mem_amt;
    int ow = mem_w * ds, oh = mem_h * ds;
    float cxo = (float)ow * 0.5f, cyo = (float)oh * 0.5f, ir = 1.0f / ((float)oh * 0.62f);
    float flick = 1.0f + 0.025f * m * sinf((float)frame_count * 0.37f) * sinf((float)frame_count * 0.13f + 1.0f);
    uint32_t seed = (uint32_t)frame_count * 0x9E3779B1u;
    for (int Y = Y0; Y < Y1; Y++) {
        const uint8_t *box = mem_box[Y / ds];
        uint32_t *row = out + (size_t)Y * stride;
        float dy = ((float)Y - cyo) * ir;
        for (int X = 0; X < ow; X++) {
            if (box[X / ds]) continue;
            uint32_t p = row[X];
            float r = (float)(p >> 16 & 255), g = (float)(p >> 8 & 255), b = (float)(p & 255);
            float L = 0.30f * r + 0.59f * g + 0.11f * b;
            float sr = L * 1.08f + 18.0f, sg = L * 0.93f + 6.0f, sb = L * 0.72f - 4.0f;   /* sepia */
            float k = 0.78f * m;
            r += (sr - r) * k; g += (sg - g) * k; b += (sb - b) * k;
            float dx = ((float)X - cxo) * ir, d = sqrtf(dx * dx * 0.55f + dy * dy);   /* vignette */
            float v = clampf((d - 0.55f) * 1.6f, 0, 1);
            v = 1.0f - 0.62f * m * v * v * (3 - 2 * v);
            uint32_t hsh = ((uint32_t)X * 73856093u) ^ ((uint32_t)Y * 19349663u) ^ seed;    /* grain */
            hsh ^= hsh >> 15; hsh *= 0x2C1B3C6Du; hsh ^= hsh >> 12;
            float gr = ((float)(hsh & 255) - 127.5f) * 0.05f * m;
            float f = v * flick;
            r = r * f + gr; g = g * f + gr; b = b * f + gr;
            row[X] = 0xFF000000u | (uint32_t)clampf(r, 0, 255) << 16 | (uint32_t)clampf(g, 0, 255) << 8 | (uint32_t)clampf(b, 0, 255);
        }
    }
}

static void memory_draw(uint32_t *out, int stride, int ds) {
    MemoryRows q = {out, stride, ds};
    par_rows(memory_rows, &q, mem_h * ds);
}

/* ================================================================== all three */
int fieldfx_tree_count(void) { return tready ? ntrees : 0; }

int fieldfx_prepare(const VdpLine *lines, int w, int h) {
    looked = 0;
    int a = water_prepare(lines, w, h);
    int b = trees_prepare(lines, w, h);
    int c = memory_prepare(lines, w, h);
    return a || b || c;
}

void fieldfx_draw(const uint32_t *pixels, int src_stride, int w, int h, uint32_t *out, int stride, int ds) {
    if (ready) water_draw(pixels, src_stride, w, h, out, stride, ds);
    if (tready && w == tw_ && h == th_ && ds >= 1) trees_draw(pixels, src_stride, out, stride, ds);
    if (mem_ready && w == mem_w && h == mem_h && ds >= 1) memory_draw(out, stride, ds);
}
