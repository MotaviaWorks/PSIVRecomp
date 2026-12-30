/*
 * VDP implementation. DMA completes instantly: the game never relies on
 * observing a transfer in progress (it waits on nothing but VInt_Flag).
 */
#include "vdp.h"
#include "eight.h"
#include "frame.h"
#include "m68k.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Vdp vdp;
int vdp_view_x0 = 0, vdp_view_w = 320;
static int vdp_debug;                 /* PSIV_DEBUG_VDP=1: log register changes to stderr */

void vdp_reset(void) {
    const char *d = getenv("PSIV_DEBUG_VDP");
    vdp_debug = d && *d == '1';
    memset(&vdp, 0, sizeof vdp);
    vdp.reg[12] = 0x81;          /* H40 until the game says otherwise */
    vdp.reg[15] = 2;
}

int vdp_height(void) { return (vdp.reg[1] & 0x08) ? 240 : 224; }
int vdp_hint_enabled(void) { return (vdp.reg[0] & 0x10) != 0; }
int vdp_vint_enabled(void) { return (vdp.reg[1] & 0x20) != 0; }

/* ------------------------------------------------------------------ memory writes */
/* sprite table: 640 bytes on a 1 KB boundary in H40, 512 on 512 in H32 */
static uint16_t sat_base_mask(void) { return (vdp.reg[12] & 0x81) ? 0xFC00 : 0xFE00; }
static uint16_t sat_addr_mask(void) { return (vdp.reg[12] & 0x81) ? 0x03FF : 0x01FF; }
static uint16_t sat_base(void) { return (uint16_t)((vdp.reg[5] << 9) & sat_base_mask()); }

static void vram_byte(uint16_t a, uint8_t v) {
    vdp.vram[a] = v;
    if ((a & sat_base_mask()) == sat_base()) vdp.sat_cache[a & sat_addr_mask()] = v;
}

static void vram_write(uint16_t a, uint16_t v) {
    /* a word write lands on the even address; odd addresses swap the bytes */
    if (a & 1) v = (uint16_t)(v << 8 | v >> 8);
    a &= 0xFFFE;
    vram_byte(a, (uint8_t)(v >> 8));
    vram_byte((uint16_t)(a + 1), (uint8_t)v);
}

static void target_write(uint16_t v) {
    switch (vdp.code & 0x0F) {
    case 0x1: vram_write(vdp.addr, v); break;
    case 0x3: vdp.cram[(vdp.addr >> 1) & 0x3F] = v & 0x0EEE; break;
    /* VSRAM keeps the full word as written (Genesis Plus GX does too); only
     * the low 10 bits matter when drawing */
    case 0x5: if ((vdp.addr >> 1) < 40) vdp.vsram[vdp.addr >> 1] = v; break;
    default: break;              /* writes in a read mode are ignored */
    }
    vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]);
}

/* ------------------------------------------------------------------ DMA */
static uint32_t dma_length(void) {
    uint32_t n = (uint32_t)vdp.reg[20] << 8 | vdp.reg[19];
    return n ? n : 0x10000;
}

static void dma_68k(void) {
    uint32_t src = ((uint32_t)(vdp.reg[23] & 0x7F) << 17 | (uint32_t)vdp.reg[22] << 9 | (uint32_t)vdp.reg[21] << 1);
    uint32_t n = dma_length();
    for (uint32_t i = 0; i < n; i++) {
        target_write(rd16(src));
        /* the source wraps within a 128 KB window */
        src = (src & 0xFE0000) | ((src + 2) & 0x1FFFF);
    }
    vdp.reg[19] = vdp.reg[20] = 0;
    vdp.reg[21] = (uint8_t)(src >> 1);
    vdp.reg[22] = (uint8_t)(src >> 9);
}

static void dma_fill(uint16_t v) {
    uint32_t n = dma_length();
    vram_write(vdp.addr, v);
    vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]);
    for (uint32_t i = 0; i < n; i++) {
        vram_byte((uint16_t)(vdp.addr ^ 1), (uint8_t)(v >> 8));
        vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]);
    }
    vdp.reg[19] = vdp.reg[20] = 0;
}

static void dma_copy(void) {
    uint16_t src = (uint16_t)(vdp.reg[22] << 8 | vdp.reg[21]);
    uint32_t n = dma_length();
    for (uint32_t i = 0; i < n; i++) {
        vram_byte((uint16_t)(vdp.addr ^ 1), vdp.vram[src ^ 1]);
        src++;
        vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]);
    }
    vdp.reg[19] = vdp.reg[20] = 0;
    vdp.reg[21] = (uint8_t)src;
    vdp.reg[22] = (uint8_t)(src >> 8);
}

/* ------------------------------------------------------------------ ports */
void vdp_write_data(uint16_t v) {
    vdp.pending = 0;
    if (vdp.fill_pending) {
        vdp.fill_pending = 0;
        dma_fill(v);
        return;
    }
    target_write(v);
}

void vdp_write_control(uint16_t v) {
    if (vdp.pending) {
        vdp.pending = 0;
        vdp.addr = (uint16_t)((vdp.addr & 0x3FFF) | (v & 3) << 14);
        vdp.code = (uint8_t)((vdp.code & 0x03) | (v >> 2 & 0x3C));
        if ((vdp.code & 0x20) && (vdp.reg[1] & 0x10)) {          /* DMA requested and enabled */
            switch (vdp.reg[23] >> 6) {
            case 0: case 1: dma_68k(); break;
            case 2: vdp.fill_pending = 1; break;
            case 3: dma_copy(); break;
            }
        }
        return;
    }
    if ((v & 0xC000) == 0x8000) {                                 /* register write */
        int r = v >> 8 & 0x1F;
        if (vdp_debug && r < 24 && vdp.reg[r] != (uint8_t)v)
            fprintf(stderr, "vdp: frame %llu line %d%s: reg %d %02X -> %02X\n", (unsigned long long)frame_count,
                    vdp.line, vdp.in_vblank ? " (vblank)" : "", r, vdp.reg[r], v & 0xFF);
        if (r < 24) vdp.reg[r] = (uint8_t)v;
        vdp.code = 0;
        return;
    }
    vdp.pending = 1;
    vdp.addr = (uint16_t)((vdp.addr & 0xC000) | (v & 0x3FFF));
    vdp.code = (uint8_t)((vdp.code & 0x3C) | v >> 14);
}

uint16_t vdp_read_data(void) {
    uint16_t v = 0;
    vdp.pending = 0;
    switch (vdp.code & 0x0F) {
    case 0x0: v = (uint16_t)(vdp.vram[vdp.addr & 0xFFFE] << 8 | vdp.vram[(vdp.addr & 0xFFFE) + 1]); break;
    case 0x8: v = vdp.cram[(vdp.addr >> 1) & 0x3F]; break;
    case 0x4: v = (vdp.addr >> 1) < 40 ? vdp.vsram[vdp.addr >> 1] : 0; break;
    }
    vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]);
    return v;
}

uint16_t vdp_read_status(void) {
    /* Bits 15-10 are open bus: whatever the 68000 last prefetched. The one read
     * the game keeps (VInt: move.w (a6),($EF22).w) sees its own address word,
     * $EF22, so $EC00. The VInt-pending bit (7) is already cleared by then:
     * taking the interrupt acknowledges it. Bit 9 = FIFO empty. */
    uint16_t s = 0xEC00 | 0x0200 | vdp.sprite_status;
    vdp.pending = 0;
    vdp.sprite_status = 0;                        /* collision/overflow clear when read */
    if (vdp.in_vblank) s |= 0x0008;
    else if (vdp.status_toggle ^= 1) s |= 0x0008; /* main code polling: let wait loops finish */
    return s;
}

static uint16_t hv_queue[1024];
static int hv_count, hv_pos, hv_extra;

int vdp_hv_feed(const uint16_t *values, int n) {
    int off = hv_extra ? -hv_extra : hv_count - hv_pos;
    if (n > (int)(sizeof hv_queue / sizeof hv_queue[0])) n = (int)(sizeof hv_queue / sizeof hv_queue[0]);
    for (int i = 0; i < n; i++) hv_queue[i] = values[i];
    hv_count = n;
    hv_pos = hv_extra = 0;
    return off;
}

uint16_t vdp_read_hv(void) {
    if (hv_pos < hv_count) return hv_queue[hv_pos++];
    if (hv_count) hv_extra++;
    int v = vdp.in_vblank ? 0xE0 : vdp.line;
    return (uint16_t)((v & 0xFF) << 8);
}

/* ------------------------------------------------------------------ rendering */
uint32_t vdp_color(int index) {
    uint16_t c = vdp.cram[index & 63];
    uint32_t r = c >> 1 & 7, g = c >> 5 & 7, b = c >> 9 & 7;
    r = r * 255 / 7; g = g * 255 / 7; b = b * 255 / 7;
    return 0xFF000000u | r << 16 | g << 8 | b;
}

const uint16_t *vdp_plane_a_override;
const uint8_t *vdp_sprite_hidden;
const VdpSpriteArt *vdp_sprite_art;
const uint8_t *const *vdp_tile_art;
const VdpCellArt *vdp_plane_a_art;
const VdpCellArt *vdp_plane_b_art;
const uint8_t *vdp_plane_a_flags;
const uint8_t *vdp_tile_shadow;
const uint16_t *vdp_plane_a_back;
int (*vdp_margin_entry)(int plane, int x, int y, int px, int py);

static int plane_cells(int bits) {
    return bits == 0 ? 32 : bits == 1 ? 64 : bits == 3 ? 128 : 32;
}

static uint32_t plane_base(int plane) {
    return plane == 0 ? (uint32_t)(vdp.reg[2] & 0x38) << 10 : (uint32_t)(vdp.reg[4] & 7) << 13;
}

int vdp_plane_cells(int *wcells, int *hcells) {
    *wcells = plane_cells(vdp.reg[16] & 3);
    *hcells = plane_cells(vdp.reg[16] >> 4 & 3);
    return (int)plane_base(0);
}

/* the horizontal scroll of a plane on line y: full screen, per 8-line cell, or per line */
static int plane_hscroll(int plane, int y) {
    uint32_t hs = (uint32_t)(vdp.reg[13] & 0x3F) << 10;
    int hmode = vdp.reg[11] & 3;
    uint32_t hrow = hmode == 3 ? (uint32_t)y : hmode == 2 ? (uint32_t)(y & ~7) : 0;
    uint32_t ha = (hs + hrow * 4 + (uint32_t)plane * 2) & 0xFFFF;
    return (vdp.vram[ha] << 8 | vdp.vram[ha + 1]) & 0x3FF;
}

/* the vertical scroll of a plane at screen x: full screen, or per 2-cell column */
static int plane_vscroll(int plane, int x, int mode_w) {
    int col = 0;
    if (vdp.reg[11] >> 2 & 1) col = x < 0 ? 0 : x >= mode_w ? mode_w / 16 - 1 : x / 16;
    return vdp.vsram[(col * 2 + plane) % 40] & 0x3FF;
}

void vdp_plane_scroll(int plane, int x, int y, int *hs, int *vs) {
    *hs = plane_hscroll(plane, y);
    *vs = plane_vscroll(plane, x, vdp_width());
}

void vdp_plane_xy(int plane, int x, int y, int *px, int *py) {
    int pw = plane_cells(vdp.reg[16] & 3) * 8, ph = plane_cells(vdp.reg[16] >> 4 & 3) * 8;
    *px = (x - plane_hscroll(plane, y)) & (pw - 1);
    *py = (y + plane_vscroll(plane, x, vdp_width())) & (ph - 1);
}

/* Everything about a pixel but its colour (whose tile it is, that tile's palette line, its place in the plane) is the same
 * for all of its tile's row: worked out once for those eight (eight.h), a line is a fifth of the work. */
/* a row (ty) of the 8 x 8 tile a name-table word names, its pixels in `vram`: colour 1-15 with the word's palette line << 4
 * and its priority ($80), 0 where the tile has none; the word's flips done */
static inline uint64_t tile_row(const uint8_t *vram, uint16_t entry, int ty) {
    if (entry & 0x1000) ty = 7 - ty;
    const uint8_t *t = &vram[(uint32_t)(entry & 0x07FF) * 32 + (uint32_t)ty * 4];
    uint64_t v = (uint32_t)t[0] | (uint32_t)t[1] << 8 | (uint32_t)t[2] << 16 | (uint32_t)t[3] << 24;
    v = (v | v << 16) & 0x0000FFFF0000FFFFull;                /* a byte in every two ... */
    v = (v | v << 8) & 0x00FF00FF00FF00FFull;
    v = (v >> 4 & 0x000F000F000F000Full) | (v & 0x000F000F000F000Full) << 8;   /* ... its two pixels, a byte each */
    if (entry & 0x0800) v = turn8(v);
    return v | some8(v) * (uint64_t)((entry >> 13 & 3) << 4 | (entry >> 8 & 0x80));
}

static uint16_t nt_entry(uint32_t base, int cx, int cy, int wcells) {
    uint32_t a = (base + ((uint32_t)cy * (uint32_t)wcells + (uint32_t)cx) * 2) & 0xFFFF;
    return (uint16_t)(vdp.vram[a] << 8 | vdp.vram[a + 1]);
}

uint16_t vdp_plane_entry(int plane, int px, int py) {
    int wcells = plane_cells(vdp.reg[16] & 3);
    return nt_entry(plane_base(plane), px >> 3, py >> 3, wcells);
}

/* n (1-8) of eight into a line of ours; the eight bytes whole where there is room for them (what is over is under the
 * next tile's, or past the line's end) */
static inline void lay8(uint8_t *line, int at, int n, uint64_t v) {
    if (at + 8 <= VDP_MAX_W) put8(line + at, v);
    else for (int k = 0; k < n; k++) line[at + k] = (uint8_t)(v >> (k * 8));
}
static inline void lay8_words(uint16_t *line, int at, int n, uint16_t v) {
    if (at + 8 <= VDP_MAX_W) n = 8;
    for (int k = 0; k < n; k++) line[at + k] = v;
}

/* each renderer draws screen columns x0 .. x0+width-1 into out[0..width-1];
 * mode_w is the mode's own width (320 or 256): widescreen draws beyond it */
static inline void render_plane(int y, int plane, uint8_t *out, VdpLine *l, int x0, int width, int mode_w) {
    int wcells = plane_cells(vdp.reg[16] & 3), hcells = plane_cells(vdp.reg[16] >> 4 & 3);
    uint32_t base = plane_base(plane);
    int hscroll = plane_hscroll(plane, y);
    int pw = wcells * 8, ph = hcells * 8;
    int columns = vdp.reg[11] >> 2 & 1;                       /* (every two cells with a vertical scroll of their own) */
    int vscroll = plane_vscroll(plane, 0, mode_w);
    const VdpCellArt *art = plane == 0 ? vdp_plane_a_art : vdp_plane_b_art;
    for (int i = 0, n; i < width; i += n) {                   /* a tile at a time: n of its columns, from the one at i */
        int x = x0 + i, px = (x - hscroll) & (pw - 1), margin = (unsigned)x >= (unsigned)mode_w;
        n = 8 - (px & 7);
        if (x < 0) { if (x + n > 0) n = -x; }                 /* (not across the edges of the mode's own picture) */
        else if (x < mode_w && x + n > mode_w) n = mode_w - x;
        if (columns) {
            vscroll = plane_vscroll(plane, x, mode_w);
            if (!margin && (x & 15) + n > 16) n = 16 - (x & 15);
        }
        if (n > width - i) n = width - i;
        int py = (y + vscroll) & (ph - 1), row = py & 7, drop = (px & 7) * 8;
        int cell = (py >> 3) * 64 + (px >> 3), known = wcells == 64 && py < 256;   /* (one of the 64 x 32 a hook knows) */
        uint64_t txy = (0x0706050403020100ull + EACH8 * (uint64_t)(row << 3)) >> drop;
        uint16_t e = nt_entry(base, px >> 3, py >> 3, wcells);
        if (margin && vdp_margin_entry) {                     /* widescreen margins (widemap.c) */
            int m = vdp_margin_entry(plane, x, y, px, py);
            if (m == -2) {
                lay8(out, i, n, 0);
                if (plane == 0) {
                    lay8_words(l->plane_a_tile, i, n, 0);
                    lay8(l->plane_a_txy, i, n, txy);
                    lay8(l->plane_a_under, i, n, 0);
                    lay8_words(l->plane_a_cell, i, n, 0xFFFF);
                }
                continue;
            }
            if (m >= 0) e = (uint16_t)m;
        }
        const uint8_t *src = vdp.vram;
        uint64_t below = 0, behind = 0;
        uint16_t back = 0xFFFF;
        if (plane == 0 && vdp_plane_a_override && known) {
            uint16_t o = vdp_plane_a_override[cell];
            if (o != 0xFFFF) {
                e = o;
                if (vdp_plane_a_flags) {
                    if (vdp_plane_a_flags[cell] & 1) below = EACH8;
                    if ((vdp_plane_a_flags[cell] & 2) && vdp_tile_shadow) src = vdp_tile_shadow;
                }
            }
            if (vdp_plane_a_back && vdp_tile_shadow) back = vdp_plane_a_back[cell];
        }
        uint64_t v = tile_row(src, e, row) >> drop;
        if (back != 0xFFFF) {                                 /* someone behind (or in front of a low cell) */
            uint64_t p = tile_row(vdp_tile_shadow, back, row) >> drop;
            behind = some8(p);
            if (!((back & 0x8000) && !(e & 0x8000))) behind &= ~some8(v);
            v = pick8(behind, p, v);
            below |= behind;
        }
        if (art && known && art[cell].px) {                   /* a mod's picture for this cell */
            const VdpCellArt *ca = &art[cell];
            for (int k = 0; k < n; k++) {
                uint8_t c = ca->px[row * 8 + (px & 7) + k];
                if (c != 0xFF) v = (v & ~(0xFFull << (k * 8))) | (uint64_t)((c & 15) ? (c & 15) | ca->attr : 0) << (k * 8);
            }
        }
        lay8(out, i, n, v);
        if (plane == 0) {
            lay8_words(l->plane_a_tile, i, n, e);
            for (int k = 0; behind && k < n; k++) if (behind >> (k * 8) & 1) l->plane_a_tile[i + k] = back;
            lay8(l->plane_a_txy, i, n, txy);
            lay8(l->plane_a_under, i, n, below);
            lay8_words(l->plane_a_cell, i, n, known ? (uint16_t)cell : 0xFFFF);
        }
    }
}

static void render_window(int y, uint8_t *out, uint8_t *in_out, int x0, int width, int mode_w) {
    int h40 = mode_w == 320;
    uint32_t base = (uint32_t)(vdp.reg[3] & (h40 ? 0x3C : 0x3E)) << 10;
    int wcells = h40 ? 64 : 32;
    int hpos = (vdp.reg[17] & 0x1F) * 16, right = vdp.reg[17] & 0x80;
    int vpos = (vdp.reg[18] & 0x1F) * 8, down = vdp.reg[18] & 0x80;
    int line_in = down ? y >= vpos : y < vpos;
    int a = !line_in && right ? hpos : 0, b = line_in || right ? mode_w : hpos;   /* the columns it has */
    if (b > mode_w) b = mode_w;                               /* widescreen margins: never window */
    if (a < x0) a = x0;
    if (b > x0 + width) b = x0 + width;
    memset(in_out, 0, (size_t)width);
    memset(out, 0, (size_t)width);
    if (a >= b) return;
    memset(in_out + (a - x0), 1, (size_t)(b - a));
    for (int x = a, n; x < b; x += n) {
        uint64_t v = tile_row(vdp.vram, nt_entry(base, x >> 3, y >> 3, wcells), y & 7) >> ((x & 7) * 8);
        n = 8 - (x & 7) < b - x ? 8 - (x & 7) : b - x;
        if (n == 8) put8(out + (x - x0), v);
        else for (int k = 0; k < n; k++) out[x - x0 + k] = (uint8_t)(v >> (k * 8));
    }
}

/* Sprite pixels are tracked in a line buffer with a 32-pixel margin on each
 * side, like Genesis Plus GX's: two sprites overlapping just off-screen still
 * set the collision flag, and the game stores that flag (VDP_Status_Reg). */
#define SPRITE_MARGIN 32

/* what a mod's picture shows where the game's own pixel p would be: v, its pixel there (0xFF: the game's own) */
static uint8_t art_pixel(uint8_t v, uint8_t p, uint16_t attr) {
    if (v == 0xFF) return p;                                  /* (a file keeps only what was changed) */
    v &= 15;
    return v ? (uint8_t)(v | (attr >> 13 & 3) << 4 | (attr & 0x8000 ? 0x80 : 0)) : 0;
}

static void render_sprites(int y, VdpLine *l, int x0, int width, int mode_w) {
    uint8_t *out = l->sprite, *who = l->sprite_no;
    int h40 = mode_w == 320;
    uint32_t base = (uint32_t)(vdp.reg[5] & (h40 ? 0x7E : 0x7F)) << 9;
    int max_sprites = h40 ? 80 : 64, per_line = h40 ? 20 : 16, max_px = h40 ? 320 : 256;
    if (width > mode_w) {                         /* widescreen: a wider line holds more sprites */
        per_line = per_line * width / mode_w + 1;
        max_px = width + 2 * SPRITE_MARGIN;
    }
    int link = 0, count = 0, drawn = 0, pixels = 0, masked = 0, prev_on_line = 0;
    int mods = vdp_sprite_art || vdp_tile_art, whole = width + 2 * SPRITE_MARGIN;
    uint8_t seen_at[VDP_MAX_W + 2 * SPRITE_MARGIN + 16], *seen = seen_at + 8;   /* (the 8 more at each end: a tile that begins or ends there) */
    memset(seen_at, 0, (size_t)whole + 16);
    memset(out, 0, (size_t)width);
    do {
        int me = link;
        const VdpSpriteArt *art = vdp_sprite_art && vdp_sprite_art[me].px ? &vdp_sprite_art[me] : NULL;
        uint32_t a = (base + (uint32_t)link * 8) & 0xFFFF;
        const uint8_t *s = &vdp.vram[a];
        const uint8_t *c = &vdp.sat_cache[((uint32_t)link * 8) & sat_addr_mask()];   /* Y, size, link */
        int sy = ((c[0] << 8 | c[1]) & 0x3FF) - 128;
        int vs = (c[2] >> 0 & 3) + 1, hs = (c[2] >> 2 & 3) + 1;
        uint16_t attr = (uint16_t)(s[4] << 8 | s[5]);
        int sx = vdp_sprite_x((unsigned)(s[6] << 8 | s[7]));
        link = c[3] & 0x7F;
        if (y >= sy && y < sy + vs * 8) {
            if (++drawn > per_line) { vdp.sprite_status |= 0x40; break; }   /* per-line limit: overflow */
            if (sx == -128 && prev_on_line) masked = 1;       /* x=0 sprite masks the rest */
            prev_on_line = 1;
            int ty = y - sy;
            if (attr & 0x1000) ty = vs * 8 - 1 - ty;
            int have = hs * 8;                                /* its columns the line still has room for */
            if (have > max_px - pixels) { have = max_px - pixels; vdp.sprite_status |= 0x40; }
            pixels += have;
            for (int cx = 0; cx < have && !masked; cx += 8) {
                int at = sx + cx - x0 + SPRITE_MARGIN;        /* where these eight begin, in `seen` */
                if (at <= -8 || at >= whole) continue;
                /* sprite cells are stored column by column */
                uint16_t tile = (uint16_t)((attr & 0x07FF) + ((attr & 0x0800) ? hs - 1 - (cx >> 3) : cx >> 3) * vs + (ty >> 3));
                uint64_t v = tile_row(vdp.vram, (uint16_t)((attr & 0xE800) | (tile & 0x07FF)), ty & 7), there = ~0ull;
                if (at < 0) there <<= -at * 8;                /* (those past the margins, or past the room: not there) */
                if (at + 8 > whole) there &= ~0ull >> ((at + 8 - whole) * 8);
                if (cx + 8 > have) there &= ~0ull >> ((cx + 8 - have) * 8);
                uint64_t p = some8(v & there), before = get8(seen + at), first = p & ~before;
                if (p & before) vdp.sprite_status |= 0x20;    /* two opaque sprite pixels: collision */
                put8(seen + at, before | p);
                int i = at - SPRITE_MARGIN;                   /* ... and in the picture */
                if (mods) {
                    /* a mod's pictures are about: what the game can read (the collision flag) goes by its
                     * own pixels as ever; what is shown goes by the pictures, the first drawn in front */
                    const uint8_t *ta = !art && vdp_tile_art ? vdp_tile_art[tile & 0x07FF] : NULL;
                    for (int k = 0; k < 8; k++) {
                        if (i + k < 0 || i + k >= width || !(there >> (k * 8) & 1) || out[i + k]) continue;
                        int tx = (attr & 0x0800) ? 7 - k : k;
                        uint8_t own = (uint8_t)(v >> (k * 8)), q = own;
                        if (art) {
                            int ax = x0 + i + k - art->x0, ay = y - art->y0;
                            q = art_pixel(ax >= 0 && ax < art->w && ay >= 0 && ay < art->h ? art->px[ay * art->w + ax] : 0, own, attr);
                        } else if (ta) q = art_pixel(ta[(ty & 7) * 8 + tx], own, attr);
                        if (!q) continue;
                        out[i + k] = q;
                        who[i + k] = (uint8_t)me;
                        l->sprite_own[i + k] = own;
                        l->sprite_tile[i + k] = art ? 0xFFFF : (uint16_t)(tile & 0x07FF);   /* (a mod's own colours: spritemod_draw) */
                        l->sprite_txy[i + k] = (uint8_t)(tx | (ty & 7) << 3);
                    }
                } else if (first) {
                    if (i >= 0 && i + 8 <= width) {
                        put8(out + i, get8(out + i) | (v & first * 0xFF));
                        put8(who + i, pick8(first, EACH8 * (uint64_t)me, get8(who + i)));
                    } else
                        for (int k = 0; k < 8; k++)
                            if ((first >> (k * 8) & 1) && i + k >= 0 && i + k < width) { out[i + k] = (uint8_t)(v >> (k * 8)); who[i + k] = (uint8_t)me; }
                }
            }
        }
        if (art && art->around && y >= art->y0 && y < art->y0 + art->h)       /* a mod's picture past the game's pieces */
            for (int ax = 0; ax < art->w; ax++) {
                int x = art->x0 + ax;
                uint8_t v = art->px[(y - art->y0) * art->w + ax];
                if (v == 0xFF || !(v & 15) || x < x0 || x >= x0 + width || out[x - x0]) continue;
                out[x - x0] = art_pixel(v, 0, attr);
                who[x - x0] = (uint8_t)me;
                l->sprite_own[x - x0] = 0;
                l->sprite_tile[x - x0] = 0xFFFF;
                l->sprite_txy[x - x0] = 0;
            }
    } while (link && ++count < max_sprites);
}

void vdp_render_line(int y, VdpLine *l) {
    int mw = vdp_width(), x0 = vdp_view_x0, w = vdp_view_w;
    l->backdrop = vdp.reg[7] & 0x3F;
    if (!(vdp.reg[1] & 0x40)) {                              /* display disabled */
        memset(l->plane_b, 0, (size_t)w);
        memset(l->plane_a, 0, (size_t)w);
        memset(l->plane_a_under, 0, (size_t)w);
        memset(l->window, 0, (size_t)w);
        memset(l->win_in, 0, (size_t)w);
        memset(l->sprite, 0, (size_t)w);
        return;
    }
    render_plane(y, 1, l->plane_b, l, x0, w, mw);
    render_plane(y, 0, l->plane_a, l, x0, w, mw);
    render_window(y, l->window, l->win_in, x0, w, mw);
    render_sprites(y, l, x0, w, mw);
    if (vdp_sprite_hidden)
        for (int i = 0; i < w; i++)
            if (l->sprite[i] && vdp_sprite_hidden[l->sprite_no[i] & 0x7F]) l->sprite[i] = 0;
}

/* (the order of vdp_compose_line below, for one column, with and without its sprite pixel) */
void vdp_line_codes(const VdpLine *l, int x, uint8_t *shown, uint8_t *under) {
    uint8_t b = l->plane_b[x], a = l->win_in[x] ? l->window[x] : l->plane_a[x], s = l->sprite[x];
    uint8_t c = l->backdrop, u = l->backdrop;
    if (b && !(b & 0x80)) c = u = b;
    if (a && !(a & 0x80)) c = u = a;
    if (s && !(s & 0x80)) c = s;
    if (b & 0x80) c = u = b;
    if (a & 0x80) {
        u = a;
        if (!(!l->win_in[x] && l->plane_a_under[x] && s && !(s & 0x80))) c = a;
    }
    if (s & 0x80) c = s;
    *shown = c;
    *under = u;
}

/* CRAM's colours as the screen has them (it seldom changes from one line to the next) */
static const uint32_t *line_colors(void) {
    static uint16_t from[64];
    static uint32_t rgb[64];
    if (!rgb[0] || memcmp(from, vdp.cram, sizeof from)) {
        memcpy(from, vdp.cram, sizeof from);
        for (int i = 0; i < 64; i++) rgb[i] = vdp_color(i);
    }
    return rgb;
}

void vdp_compose_line(const VdpLine *l, uint32_t *dst, int width) {
    const uint32_t *rgb = line_colors();
    for (int x = 0; x < width; x += 8) {                      /* (a line's arrays are whole eights) */
        uint64_t win = get8(l->win_in + x), b = get8(l->plane_b + x), s = get8(l->sprite + x);
        uint64_t a = pick8(win, get8(l->window + x), get8(l->plane_a + x));
        /* back to front: B low, A low, sprite low, B high, A high, sprite high */
        uint64_t c = pick8(some8(b), b, EACH8 * l->backdrop);
        c = pick8(some8(a), a, c);
        c = pick8(some8(s), s, c);
        c = pick8(high8(b), b, c);
        /* a picture put back by the port goes behind the game's low sprites */
        c = pick8(high8(a) & ~(get8(l->plane_a_under + x) & some8(s) & ~high8(s) & ~win), a, c);
        c = pick8(high8(s), s, c);
        if (x + 8 <= width) for (int k = 0; k < 8; k++) dst[x + k] = rgb[c >> (k * 8) & 0x3F];
        else for (int k = 0; x + k < width; k++) dst[x + k] = rgb[c >> (k * 8) & 0x3F];
    }
}
