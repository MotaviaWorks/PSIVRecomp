/*
 * A fan translation's patch, read into a translation pack (ipsimport.h).
 */
#include "ipsimport.h"
#include "romart.h"
#include "ipsimport_data.h"
#include "ipsimport_ru.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROM_CAP          0x800000u          /* a patch may grow the ROM: up to 8 MB */
#define US_DIALOGUE_FONT 0x2A3542u          /* Art_DialogueFont (USA): 128 x 16 bytes, each 8 x 16, 1 bit */
#define US_WINDOW_FONT   0x2A303Au          /* ArtNem_Font (USA): Nemesis; its tile k is the window code k + 1 */
#define BANK_MAX         0x6000             /* a dialogue bank, unpacked (the game's room for it is $4000) */
#define WIN_TILES        87

static uint32_t r32(const uint8_t *r, uint32_t size, uint32_t a) {
    return a + 4 <= size ? (uint32_t)r[a] << 24 | (uint32_t)r[a + 1] << 16 | (uint32_t)r[a + 2] << 8 | r[a + 3] : 0;
}

/* ------------------------------------------------------------------ the patch */
static int ips_apply(const uint8_t *p, size_t n, uint8_t *rom, uint32_t *size, char *err, size_t errn) {
    if (n < 8 || memcmp(p, "PATCH", 5)) { snprintf(err, errn, "This isn't an IPS patch (it doesn't begin with PATCH)."); return 0; }
    size_t i = 5;
    while (i + 3 <= n) {
        if (!memcmp(p + i, "EOF", 3) && (i + 3 == n || i + 6 == n)) {
            if (i + 6 == n) {                                   /* (a size to cut the ROM to) */
                uint32_t cut = (uint32_t)p[i + 3] << 16 | (uint32_t)p[i + 4] << 8 | p[i + 5];
                if (cut && cut < *size) *size = cut;
            }
            return 1;
        }
        uint32_t off = (uint32_t)p[i] << 16 | (uint32_t)p[i + 1] << 8 | p[i + 2];
        i += 3;
        if (i + 2 > n) break;
        uint32_t len = (uint32_t)p[i] << 8 | p[i + 1];
        i += 2;
        if (len) {
            if (i + len > n) break;
            if (off + len > ROM_CAP) { snprintf(err, errn, "The patch writes past 8 MB: it isn't for this game."); return 0; }
            memcpy(rom + off, p + i, len);
            i += len;
            if (off + len > *size) *size = off + len;
        } else {                                                /* a run of one byte */
            if (i + 3 > n) break;
            uint32_t run = (uint32_t)p[i] << 8 | p[i + 1];
            if (off + run > ROM_CAP) { snprintf(err, errn, "The patch writes past 8 MB: it isn't for this game."); return 0; }
            memset(rom + off, p[i + 2], run);
            i += 3;
            if (off + run > *size) *size = off + run;
        }
    }
    snprintf(err, errn, "The patch is cut short (it has no end mark): the file may be damaged.");
    return 0;
}

/* A .bps patch (beat): the patched ROM made from the original, which its checksum must be -- the USA ROM's. Every
 * read and write is checked against the three sizes (the file is the player's download). */
static uint32_t crc32_of(const uint8_t *d, size_t n) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ d[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static int bps_number(const uint8_t *p, size_t end, size_t *i, uint64_t *v) {
    uint64_t data = 0, shift = 1;
    while (*i < end) {
        uint8_t x = p[(*i)++];
        data += (uint64_t)(x & 0x7F) * shift;
        if (x & 0x80) { *v = data; return 1; }
        shift <<= 7;
        data += shift;
        if (shift > ((uint64_t)1 << 56)) return 0;
    }
    return 0;
}

static uint32_t le32_at(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int bps_apply(const uint8_t *p, size_t n, const uint8_t *src, uint32_t src_size, uint8_t *out, uint32_t *size,
                     char *err, size_t errn) {
    const char *damaged = "The patch is damaged or cut short: download it again.";
    if (n < 4 + 3 + 12 || memcmp(p, "BPS1", 4)) { snprintf(err, errn, "This isn't a BPS patch."); return 0; }
    if (crc32_of(p, n - 4) != le32_at(p + n - 4)) { snprintf(err, errn, "%s", damaged); return 0; }
    size_t i = 4, end = n - 12;
    uint64_t ssize, tsize, msize;
    if (!bps_number(p, end, &i, &ssize) || !bps_number(p, end, &i, &tsize) || !bps_number(p, end, &i, &msize) ||
        msize > end - i) { snprintf(err, errn, "%s", damaged); return 0; }
    i += (size_t)msize;                              /* (its metadata) */
    if (ssize != src_size || crc32_of(src, src_size) != le32_at(p + end)) {
        snprintf(err, errn, "This patch is for another ROM than your Phantasy Star IV (USA): its checksum isn't your "
                 "copy's. It may be for the Japanese original, or for a ROM with a header.");
        return 0;
    }
    if (tsize > ROM_CAP || tsize < 0x200) { snprintf(err, errn, "The patch makes a ROM over 8 MB: it isn't for this game."); return 0; }
    uint64_t op = 0, sro = 0, tro = 0;
    while (i < end) {
        uint64_t d, len, off;
        if (!bps_number(p, end, &i, &d)) { snprintf(err, errn, "%s", damaged); return 0; }
        len = (d >> 2) + 1;
        if (op + len > tsize) { snprintf(err, errn, "%s", damaged); return 0; }
        switch (d & 3) {
        case 0:                                          /* the original's bytes, where they are */
            if (op + len > ssize) { snprintf(err, errn, "%s", damaged); return 0; }
            memcpy(out + op, src + op, (size_t)len);
            break;
        case 1:                                          /* new bytes */
            if (len > end - i) { snprintf(err, errn, "%s", damaged); return 0; }
            memcpy(out + op, p + i, (size_t)len);
            i += (size_t)len;
            break;
        case 2:                                          /* the original's bytes from elsewhere */
            if (!bps_number(p, end, &i, &off)) { snprintf(err, errn, "%s", damaged); return 0; }
            if (off & 1) { if ((off >> 1) > sro) { snprintf(err, errn, "%s", damaged); return 0; } sro -= off >> 1; }
            else sro += off >> 1;
            if (sro + len > ssize) { snprintf(err, errn, "%s", damaged); return 0; }
            memcpy(out + op, src + sro, (size_t)len);
            sro += len;
            break;
        default:                                         /* bytes already made, again */
            if (!bps_number(p, end, &i, &off)) { snprintf(err, errn, "%s", damaged); return 0; }
            if (off & 1) { if ((off >> 1) > tro) { snprintf(err, errn, "%s", damaged); return 0; } tro -= off >> 1; }
            else tro += off >> 1;
            for (uint64_t k = 0; k < len; k++) {
                if (tro >= op + k) { snprintf(err, errn, "%s", damaged); return 0; }
                out[op + k] = out[tro++];
            }
            break;
        }
        op += len;
    }
    if (op != tsize || crc32_of(out, (size_t)tsize) != le32_at(p + end + 4)) {
        snprintf(err, errn, "The patch didn't apply cleanly (what it made isn't what it should be): download it again.");
        return 0;
    }
    *size = (uint32_t)tsize;
    return 1;
}

/* ------------------------------------------------------------------ Kosinski, the banks' packing */
typedef struct { const uint8_t *r; uint32_t size, pos; unsigned desc, bits; int bad; } Kos;
static unsigned kbyte(Kos *q) { if (q->pos >= q->size) { q->bad = 1; return 0; } return q->r[q->pos++]; }
static int kbit(Kos *q) {
    int b = (int)(q->desc & 1);
    q->desc >>= 1;
    if (!--q->bits) { q->desc = kbyte(q); q->desc |= kbyte(q) << 8; q->bits = 16; }
    return b;
}

/* the bytes the stream at `at` unpacks to; -1 if it isn't one (runs off the ROM, or past `max`) */
static uint32_t kos_end;                            /* where the last stream kosinski() read through ended */

static int kosinski(const uint8_t *r, uint32_t size, uint32_t at, uint8_t *out, int max) {
    Kos q = {r, size, at, 0, 16, 0};
    q.desc = kbyte(&q);
    q.desc |= kbyte(&q) << 8;
    int n = 0;
    while (!q.bad) {
        int off, count;
        if (kbit(&q)) {
            if (n >= max) return -1;
            out[n++] = (uint8_t)kbyte(&q);
            continue;
        }
        if (kbit(&q)) {
            unsigned lo = kbyte(&q), hi = kbyte(&q);
            off = (int)((hi & 0xF8) << 5 | lo) - 0x2000;
            count = (int)(hi & 7);
            if (count) count += 2;
            else {
                count = (int)kbyte(&q);
                if (!count) { kos_end = q.pos; return n; }      /* the end */
                if (count == 1) continue;
                count++;
            }
        } else {
            count = kbit(&q) << 1;
            count = (count | kbit(&q)) + 2;
            off = (int)kbyte(&q) - 0x100;
        }
        if (n + off < 0 || n + count > max) return -1;
        for (; count > 0; count--, n++) out[n] = out[n + off];
    }
    return -1;
}

/* ------------------------------------------------------------------ the pack's text */
typedef struct { char *s; size_t n, cap; } Buf;
static void put(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t cap = (b->cap ? b->cap * 2 : 65536) + n;
        char *t = realloc(b->s, cap);
        if (!t) return;
        b->s = t;
        b->cap = cap;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
static void puts_(Buf *b, const char *s) { put(b, s, strlen(s)); }
static void put_cp(Buf *b, uint32_t c) {
    char o[4];
    int k;
    if (c < 0x80) { o[0] = (char)c; k = 1; }
    else if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); k = 2; }
    else { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); k = 3; }
    put(b, o, (size_t)k);
}
static void putf(Buf *b, const char *fmt, ...) {
    char t[512];
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    if (k > 0) put(b, t, (size_t)(k < (int)sizeof t ? k : (int)sizeof t - 1));
}

/* ------------------------------------------------------------------ letters a patch drew
 * A glyph as rows of 8 pixels, the left one bit 7. A letter a patch added (or drew over another) is read as one of the
 * original letters with a mark above it (or a cedilla below), or as an upside-down ? or !. */
static int bits8(unsigned v) { int k = 0; for (; v; v &= v - 1) k++; return k; }

typedef struct { int h, lower_top; const uint8_t *g; const uint16_t *ch; int count; } Font;   /* g: count x h rows */

static const uint8_t *glyph_of(const Font *f, int c) { return f->g + (size_t)c * (size_t)f->h; }

static int rows_span(const uint8_t *g, int h, int *top, int *bottom) {
    *top = -1;
    *bottom = -1;
    for (int y = 0; y < h; y++)
        if (g[y]) { if (*top < 0) *top = y; *bottom = y; }
    return *top >= 0;
}

/* the mark above a letter (its pixels in rows 0 .. top-1 of g): ´ ` ^ ¨ ~ (0x301 0x300 0x302 0x308 0x303), or 0 */
static uint32_t mark_above(const uint8_t *g, int top) {
    int r0 = -1, r1 = -1, w = 0;
    for (int y = 0; y < top; y++)
        if (g[y]) { if (r0 < 0) r0 = y; r1 = y; }
    if (r0 < 0) return 0;
    unsigned all = 0;
    for (int y = r0; y <= r1; y++) all |= g[y];
    int x0 = 0, x1 = 7;
    while (x0 < 8 && !(all >> (7 - x0) & 1)) x0++;
    while (x1 >= 0 && !(all >> (7 - x1) & 1)) x1--;
    w = x1 - x0 + 1;
    /* two dots side by side: a diaeresis */
    int runs = 0;
    for (int x = 0, in = 0; x < 8; x++) {
        int on = all >> (7 - x) & 1;
        if (on && !in) runs++;
        in = on;
    }
    int gap_top = 0, gap_bottom = 0;                         /* a row with a gap in it */
    for (int x = 0, in = 0, k = 0; x < 8; x++) { int on = g[r0] >> (7 - x) & 1; if (on && !in) k++; in = on; gap_top = k > 1; }
    for (int x = 0, in = 0, k = 0; x < 8; x++) { int on = g[r1] >> (7 - x) & 1; if (on && !in) k++; in = on; gap_bottom = k > 1; }
    if (runs == 2 && r1 - r0 <= 2) {
        int connected = 0;                                   /* (two runs in the rows' union: dots, unless joined) */
        for (int y = r0; y <= r1; y++) if (bits8(g[y]) >= w) connected = 1;
        if (!connected) return 0x308;
    }
    if (gap_bottom && !gap_top && r1 > r0) return 0x302;    /* ^ */
    /* where each row's pixels sit, top and bottom: leaning right as it rises is an acute */
    float c_top = 0, c_bot = 0;
    int n_top = 0, n_bot = 0;
    for (int x = 0; x < 8; x++) {
        if (g[r0] >> (7 - x) & 1) { c_top += (float)x; n_top++; }
        if (g[r1] >> (7 - x) & 1) { c_bot += (float)x; n_bot++; }
    }
    c_top /= (float)n_top;
    c_bot /= (float)n_bot;
    if (w >= 4 && r1 - r0 <= 1) return 0x303;                /* a wave (or a bar) two rows high at most: a tilde */
    if (c_top > c_bot + 0.4f) return 0x301;
    if (c_top < c_bot - 0.4f) return 0x300;
    if (w >= 3) return 0x303;
    return 0;
}

static uint32_t compose(uint32_t base, uint32_t mark) {
    static const struct { char b; uint16_t m, out; } T[] = {
        {'a', 0x301, 0xE1}, {'e', 0x301, 0xE9}, {'i', 0x301, 0xED}, {'o', 0x301, 0xF3}, {'u', 0x301, 0xFA}, {'y', 0x301, 0xFD},
        {'A', 0x301, 0xC1}, {'E', 0x301, 0xC9}, {'I', 0x301, 0xCD}, {'O', 0x301, 0xD3}, {'U', 0x301, 0xDA}, {'Y', 0x301, 0xDD},
        {'a', 0x300, 0xE0}, {'e', 0x300, 0xE8}, {'i', 0x300, 0xEC}, {'o', 0x300, 0xF2}, {'u', 0x300, 0xF9},
        {'A', 0x300, 0xC0}, {'E', 0x300, 0xC8}, {'I', 0x300, 0xCC}, {'O', 0x300, 0xD2}, {'U', 0x300, 0xD9},
        {'a', 0x302, 0xE2}, {'e', 0x302, 0xEA}, {'i', 0x302, 0xEE}, {'o', 0x302, 0xF4}, {'u', 0x302, 0xFB},
        {'A', 0x302, 0xC2}, {'E', 0x302, 0xCA}, {'I', 0x302, 0xCE}, {'O', 0x302, 0xD4}, {'U', 0x302, 0xDB},
        {'a', 0x308, 0xE4}, {'e', 0x308, 0xEB}, {'i', 0x308, 0xEF}, {'o', 0x308, 0xF6}, {'u', 0x308, 0xFC}, {'y', 0x308, 0xFF},
        {'A', 0x308, 0xC4}, {'E', 0x308, 0xCB}, {'I', 0x308, 0xCF}, {'O', 0x308, 0xD6}, {'U', 0x308, 0xDC},
        {'a', 0x303, 0xE3}, {'o', 0x303, 0xF5}, {'n', 0x303, 0xF1}, {'A', 0x303, 0xC3}, {'O', 0x303, 0xD5}, {'N', 0x303, 0xD1},
        {'c', 0x327, 0xE7}, {'C', 0x327, 0xC7},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if ((uint32_t)T[i].b == base && T[i].m == mark) return T[i].out;
    return 0;
}

static int same_turned(const uint8_t *g, const uint8_t *ref, int h) {   /* g is ref upside down (turned 180), give or take */
    for (int dy = -2; dy <= 2; dy++) {
        int diff = 0;
        for (int y = 0; y < h; y++) {
            int sy = h - 1 - y + dy;
            unsigned r = sy >= 0 && sy < h ? ref[sy] : 0, rev = 0;
            for (int x = 0; x < 8; x++) if (r >> x & 1) rev |= 1u << (7 - x);
            diff += bits8((unsigned)g[y] ^ rev);
        }
        if (diff <= 3) return 1;
    }
    return 0;
}

static uint32_t punctuation(const Font *orig, const uint8_t *g);

/* what a glyph the patch drew is: a letter of the original font (moved), one of them with a mark, ¿ ¡, a mark of
 * punctuation redrawn; 0: unknown */
static uint32_t identify(const Font *orig, const uint8_t *g) {
    int h = orig->h;
    int any = 0;
    for (int y = 0; y < h; y++) any |= g[y];
    if (!any) return ' ';
    for (int c = 0; c < orig->count; c++)                     /* a letter moved to another code */
        if (orig->ch[c] && !memcmp(glyph_of(orig, c), g, (size_t)h)) return orig->ch[c];
    for (int c = 0; c < orig->count; c++) {                   /* ¿ ¡ */
        if (orig->ch[c] == '?' && same_turned(g, glyph_of(orig, c), h)) return 0xBF;
        if (orig->ch[c] == '!' && same_turned(g, glyph_of(orig, c), h)) return 0xA1;
    }
    uint32_t best = 0;
    int best_score = 99;
    for (int c = 0; c < orig->count; c++) {                   /* a letter with a mark */
        uint32_t base = orig->ch[c];
        if (!((base >= 'a' && base <= 'z') || (base >= 'A' && base <= 'Z'))) continue;
        const uint8_t *b = glyph_of(orig, c);
        int lower = base >= 'a' && base <= 'z';
        for (int dy = -1; dy <= 2; dy++) {
            uint8_t s[16] = {0};
            for (int y = 0; y < h; y++) {
                int sy = y - dy;
                if (sy < 0 || sy >= h) continue;
                if (lower && sy < orig->lower_top) continue;     /* (i, j: their dot is where the mark goes) */
                s[y] = b[sy];
            }
            int top, bottom;
            if (!rows_span(s, h, &top, &bottom)) continue;
            int miss = 0, stray = 0;
            for (int y = top; y <= bottom; y++) {
                miss += bits8((unsigned)s[y] & ~(unsigned)g[y] & 0xFF);
                stray += bits8((unsigned)g[y] & ~(unsigned)s[y] & 0xFF);
            }
            if (miss > 1 || stray > 1) continue;
            uint32_t mark = mark_above(g, top), out = 0;
            int below = 0;
            for (int y = bottom + 1; y < h; y++) below |= g[y];
            if (below && !mark && (base == 'c' || base == 'C')) out = compose(base, 0x327);
            else if (mark && !below) out = compose(base, mark);
            else if (!mark && !below) out = base;               /* the letter itself, a little moved */
            int score = miss + stray + (dy ? 1 : 0);
            if (out && score < best_score) { best = out; best_score = score; }
        }
    }
    return best ? best : punctuation(orig, g);
}

/* ------------------------------------------------------------------ punctuation a patch redrew
 * Translators often redraw the game's punctuation while making room for accents: a hyphen a row lower, a colon moved,
 * the quote marks swapped for brackets, new quote marks at codes of their own. Such a glyph is read by its shape. */
typedef struct { int x0, y0, x1, y1, n, wide_top, wide_bottom; } Piece;

static int ink(const uint8_t *g, int h, int x, int y) { return x >= 0 && x < 8 && y >= 0 && y < h && (g[y] >> (7 - x) & 1); }

/* the glyph's pieces of ink (touching, corners too): their boxes; -1 if more than max */
static int pieces_of(const uint8_t *g, int h, Piece *p, int max) {
    uint8_t seen[16] = {0};
    int k = 0, sx[128], sy[128];
    for (int y = 0; y < h; y++)
        for (int x = 0; x < 8; x++) {
            if (!ink(g, h, x, y) || (seen[y] >> (7 - x) & 1)) continue;
            if (k == max) return -1;
            Piece *q = &p[k++];
            q->x0 = q->x1 = x; q->y0 = q->y1 = y; q->n = 0;
            int top = 0;
            sx[top] = x; sy[top++] = y;
            seen[y] |= (uint8_t)(1u << (7 - x));
            while (top) {
                int cx = sx[--top], cy = sy[top];
                q->n++;
                if (cx < q->x0) q->x0 = cx;
                if (cx > q->x1) q->x1 = cx;
                if (cy < q->y0) q->y0 = cy;
                if (cy > q->y1) q->y1 = cy;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = cx + dx, ny = cy + dy;
                        if (!ink(g, h, nx, ny) || (seen[ny] >> (7 - nx) & 1) || top >= 128) continue;
                        seen[ny] |= (uint8_t)(1u << (7 - nx));
                        sx[top] = nx; sy[top++] = ny;
                    }
            }
        }
    for (int i = 0; i < k; i++) {                    /* where each piece is thickest: its first and last rows of 2+ */
        Piece *q = &p[i];
        q->wide_top = q->wide_bottom = -1;
        for (int y = q->y0; y <= q->y1; y++) {
            int w = 0;
            for (int x = q->x0; x <= q->x1; x++) w += ink(g, h, x, y);
            if (w >= 2) { if (q->wide_top < 0) q->wide_top = y; q->wide_bottom = y; }
        }
    }
    return k;
}

static int is_letter_or_digit(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

/* where a stroke's ink sits in row y: its middle, in eighths of a pixel; -1: none */
static int middle_of_row(const uint8_t *g, int h, int y) {
    int s = 0, n = 0;
    for (int x = 0; x < 8; x++) if (ink(g, h, x, y)) { s += x; n++; }
    return n ? s * 8 / n : -1;
}

static uint32_t punctuation(const Font *orig, const uint8_t *g) {
    int h = orig->h;
    /* one of the game's own marks, only moved (up to 2 rows, a pixel sideways) */
    for (int c = 0; c < orig->count; c++) {
        uint32_t ch = orig->ch[c];
        if (!ch || ch == ' ' || is_letter_or_digit(ch)) continue;
        const uint8_t *ref = glyph_of(orig, c);
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int diff = 0, any = 0;
                for (int y = 0; y < h && diff <= 1; y++) {
                    int sy = y - dy;
                    unsigned r = sy >= 0 && sy < h ? ref[sy] : 0;
                    r = dx > 0 ? r >> dx : (r << -dx) & 0xFF;
                    any |= (int)r;
                    diff += bits8((unsigned)g[y] ^ r);
                }
                if (any && diff <= 1) return ch;
            }
    }
    Piece p[4];
    int n = pieces_of(g, h, p, 4);
    if (n == 1) {
        int w = p[0].x1 - p[0].x0 + 1, hh = p[0].y1 - p[0].y0 + 1;
        if (hh <= 2 && w >= 3 && p[0].y0 >= h / 4 && p[0].y1 <= h * 3 / 4) return '-';
        if (hh >= h / 2 && w <= 3) {                         /* a tall thin stroke, bowed: a bracket */
            int t = middle_of_row(g, h, p[0].y0), m = middle_of_row(g, h, (p[0].y0 + p[0].y1) / 2), b = middle_of_row(g, h, p[0].y1);
            if (t > m && b > m) return '(';
            if (t < m && b < m) return ')';
        }
        if (p[0].y1 < h / 2 && w <= 3 && hh <= h / 3) {       /* a tick high up: a single quote */
            if (p[0].wide_top >= 0 && p[0].wide_top > p[0].y0) return 0x2018;
            return 0x2019;
        }
    }
    if (n == 2) {
        int w0 = p[0].x1 - p[0].x0 + 1, w1 = p[1].x1 - p[1].x0 + 1;
        int h0 = p[0].y1 - p[0].y0 + 1, h1 = p[1].y1 - p[1].y0 + 1;
        int side_by_side = p[0].y0 <= p[1].y1 && p[1].y0 <= p[0].y1;
        if (!side_by_side && w0 <= 3 && w1 <= 3 && h0 <= 3 && h1 <= 3 && p[0].x0 <= p[1].x1 && p[1].x0 <= p[0].x1)
            return ':';
        if (side_by_side && p[0].y1 < h / 2 && p[1].y1 < h / 2 && w0 <= 3 && w1 <= 3) {   /* two ticks high up: quotes */
            int low = 0, high = 0;                           /* their thick part low (a 6) or high (a 9) */
            for (int i = 0; i < 2; i++) {
                if (p[i].wide_top < 0) continue;
                if (p[i].wide_bottom == p[i].y1 && p[i].wide_top > p[i].y0) low++;
                else if (p[i].wide_top == p[i].y0 && p[i].wide_bottom < p[i].y1) high++;
            }
            if (low > high) return 0x201C;
            if (high > low) return 0x201D;
            return '"';
        }
    }
    return 0;
}

/* where the patch keeps the dialogue font: the game's pointer to it, unless the patch moved the code that holds it
 * (a translation rebuilt from a disassembly): then wherever most of the game's letters are, as the game drew them */
static uint32_t font_score(const uint8_t *r, uint32_t size, uint32_t at, const uint8_t *orig) {
    if (at < 0x200 || at + 128 * 16 > size) return 0;
    uint32_t s = 0;
    for (int c = 0; c < 128; c++) {
        const uint8_t *a = orig + c * 16;
        int any = 0;
        for (int y = 0; y < 16; y++) any |= a[y];
        if (any && !memcmp(a, r + at + (uint32_t)c * 16, 16)) s++;
    }
    return s;
}

static uint32_t find_dialogue_font(const uint8_t *r, uint32_t size, const uint8_t *orig, uint32_t hint) {
    uint32_t best = hint, best_score = font_score(r, size, hint, orig);
    if (best_score >= 60) return best;
    static const int anchors[] = {1, 13, 23, 0x1B, 0x27, 0x31, 0x40, 0x45};    /* A M W a m w 0 5 */
    for (size_t k = 0; k < sizeof anchors / sizeof anchors[0]; k++) {
        const uint8_t *a = orig + anchors[k] * 16;
        uint32_t off = (uint32_t)anchors[k] * 16;
        for (uint32_t i = off; i + 16 <= size; i++) {
            if (r[i] != a[0] || memcmp(r + i, a, 16)) continue;
            uint32_t s = font_score(r, size, i - off, orig);
            if (s > best_score) { best = i - off; best_score = s; }
        }
        if (best_score >= 60) break;
    }
    return best_score >= 24 ? best : hint;
}

/* the code's own letter, redrawn (a cleaner k, a rounder g): close to the game's glyph, a pixel's shift at most */
static int redrawn(const Font *orig, int c, const uint8_t *g) {
    uint32_t ch = orig->ch[c];
    if (!ch || ch == ' ') return 0;
    const uint8_t *ref = glyph_of(orig, c);
    int h = orig->h, n = 0, t0, b0, t1, b1;
    for (int y = 0; y < h; y++) n += bits8(ref[y]);
    if (!rows_span(ref, h, &t0, &b0) || !rows_span(g, h, &t1, &b1)) return 0;
    if (abs(t0 - t1) > 1 || abs(b0 - b1) > 1) return 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int diff = 0;
            for (int y = 0; y < h; y++) {
                int sy = y - dy;
                unsigned r = sy >= 0 && sy < h ? ref[sy] : 0;
                r = dx > 0 ? r >> dx : (r << -dx) & 0xFF;
                diff += bits8((unsigned)g[y] ^ r);
            }
            if (diff * 5 <= n * 2) return 1;
        }
    return 0;
}

/* a font's letters as the patch has them: each code's character (the original's where its glyph is the same) */
static void read_letters(const Font *orig, const uint8_t *patched_glyphs, uint16_t *out, IpsReport *rep, int mark_new) {
    for (int c = 0; c < orig->count; c++) {
        const uint8_t *g = patched_glyphs + (size_t)c * (size_t)orig->h;
        if (!memcmp(g, glyph_of(orig, c), (size_t)orig->h)) { out[c] = orig->ch[c]; continue; }
        uint32_t ch = identify(orig, g);
        if (!ch && redrawn(orig, c, g)) ch = orig->ch[c];   /* the same letter, drawn a little differently */
        out[c] = (uint16_t)ch;
        if (mark_new && ch && ch != ' ' && ch != orig->ch[c] && ch >= 0x80) {       /* (a new letter: tell it once) */
            char u[8];
            int k = 0;
            if (ch < 0x800) { u[k++] = (char)(0xC0 | ch >> 6); u[k++] = (char)(0x80 | (ch & 63)); }
            else { u[k++] = (char)(0xE0 | ch >> 12); u[k++] = (char)(0x80 | (ch >> 6 & 63)); u[k++] = (char)(0x80 | (ch & 63)); }
            u[k] = 0;
            if (!strstr(rep->letters, u) && strlen(rep->letters) + (size_t)k + 2 < sizeof rep->letters) {
                if (rep->letters[0]) strcat(rep->letters, " ");
                strcat(rep->letters, u);
            }
        }
    }
}

/* the window font's tiles as 8 x 8 one-bit rows (ink: any colour but the background's 0) */
static int window_font(const uint8_t *r, uint32_t size, uint32_t at, uint8_t *out) {
    static uint8_t tiles[WIN_TILES * 32 + 64];
    if (at < 0x200 || at >= size) return 0;
    int n = romart_nemesis(r + at, size - at, tiles, (int)sizeof tiles) / 32;
    if (n < WIN_TILES) return 0;
    for (int t = 0; t < WIN_TILES; t++)
        for (int y = 0; y < 8; y++) {
            unsigned row = 0;
            for (int x = 0; x < 8; x++) {
                uint8_t b = tiles[t * 32 + y * 4 + x / 2], v = x & 1 ? b & 15 : b >> 4;
                if (v) row |= 1u << (7 - x);
            }
            out[t * 8 + y] = (uint8_t)row;
        }
    return 1;
}

/* ------------------------------------------------------------------ the dialogue */
/* the bytes a code takes after it (as tools/translate counts them) */
static int arguments(const uint8_t *b, int i, int n, int code, int two) {
    switch (code) {
    case 0xF2: { int act = i < n ? b[i] : 0; return 1 + (act == 0 ? 2 : act == 3 || act == 4 || act == 0xB ? 1 : 0); }
    case 0xF4: return two ? 2 : 1;
    case 0xF5: case 0xF6: case 0xFA: return 2;
    case 0xF9: return 1;
    default: return 0;
    }
}

/* the line from b[at] as the pack has it (tools/translate's line_text): letters, a new line for $FC, {page} and {cut}
 * on lines of their own, a tag for every other code. Returns the index past its $FF; *words: any letter in it */
static int line_text(const uint8_t *b, int n, int at, int two, const uint16_t *chars, Buf *out, int *words, int *unknown,
                     IpsReport *rep) {
    int i = at;
    *words = 0;
    Buf t = {0};
    while (i < n && b[i] != 0xFF) {
        int c = b[i++];
        if (c < 0xF0) {
            int g = c;
            if (c >= 0xE0 && i < n) g = b[i++];                  /* (an escape: the next byte is the letter) */
            uint32_t ch = chars[g & 0x7F];
            if (!ch) {
                (*unknown)++;
                char code[8];
                snprintf(code, sizeof code, "%02X ", g & 0x7F);
                if (!strstr(rep->unknown_codes, code) && strlen(rep->unknown_codes) + 4 < sizeof rep->unknown_codes)
                    strcat(rep->unknown_codes, code);
                ch = '?';
            }
            if (ch != ' ' && ch != '.' && ch != ',' && ch != '\'' && ch != '-' && ch != '!' && ch != '?' && ch != ':') *words = 1;
            put_cp(&t, ch);
            continue;
        }
        int k = arguments(b, i, n, c, two);
        if (c == 0xFC) puts_(&t, "\n");
        else if (c == 0xFD) puts_(&t, "\n{page}\n");
        else if (c == 0xF7) puts_(&t, "\n{cut}\n");
        else {
            putf(&t, "{%02X", c);
            for (int j = 0; j < k && i + j < n; j++) putf(&t, "%s%02X", j ? "," : ":", b[i + j]);
            puts_(&t, "}");
        }
        i += k;
    }
    /* tidy as line_text does: no blank lines about {page} / {cut}, none at the ends */
    char *s = t.s ? t.s : (char *)"";
    size_t len = strlen(s), a = 0;
    while (a < len && s[a] == '\n') a++;
    while (len > a && s[len - 1] == '\n') len--;
    for (size_t p = a; p < len; p++) {
        if (s[p] == '\n' && p + 1 < len && s[p + 1] == '\n') continue;   /* (one new line where there are two) */
        put(out, s + p, 1);
    }
    free(t.s);
    return i < n ? i + 1 : n;
}

/* a bank's lines (each ended by $FF) and the letters in them the character set doesn't know */
static void bank_shape(const uint8_t *b, int n, int two, const uint16_t *chars, int *lines, int *unknown, int *letters) {
    *lines = *unknown = *letters = 0;
    for (int i = 0; i < n;) {
        int c = b[i++];
        if (c == 0xFF) { (*lines)++; continue; }
        if (c < 0xF0) {
            int g = c >= 0xE0 && i < n ? b[i++] : c;
            if (chars[g & 0x7F]) (*letters)++;
            else (*unknown)++;
            continue;
        }
        i += arguments(b, i, n, c, two);
    }
}

/* a bank kept unpacked (the game reads it straight from the ROM): its bytes up to its `lines`th end */
static int raw_bank(const uint8_t *r, uint32_t size, uint32_t at, int lines, uint8_t *out, int max) {
    int n = 0, seen = 0;
    while (at + (uint32_t)n < size && n < max && seen < lines) {
        out[n] = r[at + (uint32_t)n];
        if (out[n++] == 0xFF) seen++;
    }
    return seen == lines ? n : -1;
}

/* the address the game has for bank `k` (1-43): what most of its pointers say */
static uint32_t bank_address(const uint8_t *r, uint32_t size, int k) {
    uint32_t seen[64];
    int votes[64], ns = 0;
    for (int i = 0; i < IPS_DLG_SITES; i++) {
        if ((int)IPS_DLG_SITE[i][1] != k) continue;
        uint32_t v = r32(r, size, IPS_DLG_SITE[i][0]) & 0xFFFFFF;
        int j = 0;
        while (j < ns && seen[j] != v) j++;
        if (j == ns && ns < 64) { seen[ns] = v; votes[ns++] = 0; }
        if (j < 64) votes[j]++;
    }
    int best = -1;
    for (int j = 0; j < ns; j++) if (best < 0 || votes[j] > votes[best]) best = j;
    return best >= 0 ? seen[best] : 0;
}

/* ------------------------------------------------------------------ names and messages */
/* entry e's bytes in rom r: its parts (each ended by the byte after it), from `at` (the patched ROM's own place) */
static int short_bytes(const uint8_t *r, uint32_t size, uint32_t at, const IpsShort *e, int walk, uint8_t *out, int max, uint32_t *next) {
    int n = 0;
    uint32_t p = at;
    for (int part = 0; part < e->parts; part++) {
        int len = 0;
        if (!walk) len = e->len[part];
        else
            while (p + (uint32_t)len < size && len < 40 && r[p + len] != e->end && r[p + len] != 0xFC && r[p + len] != 0xFE
                   && r[p + len] != 0xFF) len++;
        if (p + (uint32_t)len >= size || n + len + 1 > max) return -1;
        memcpy(out + n, r + p, (size_t)len);
        n += len;
        p += (uint32_t)len;
        if (part + 1 < e->parts) out[n++] = 0xFC;                /* (the parts: one line each) */
        p++;                                                    /* (past the byte that ends the part) */
    }
    if (next) *next = p;
    return n;
}

static int decode_short(const uint8_t *b, int n, const uint16_t *chars, unsigned mask, Buf *out) {
    for (int i = 0; i < n; i++) {
        if (b[i] == 0xFC) { puts_(out, "\n"); continue; }
        uint32_t ch = chars[b[i] & mask];
        if (!ch) return 0;
        put_cp(out, ch);
    }
    return 1;
}

/* ------------------------------------------------------------------ a line laid out in the game's boxes
 * A translation that puts more words to a box than the game does (a text engine of its own, a smaller font) has
 * fewer pages, and the port shows a pack's pages in the game's boxes. So such a line is cut at its codes -- a
 * portrait, an action, a pause, a choice, a cut: the game's own, in the game's order -- and each piece's words are
 * shared out over the game's boxes for that piece: at a sentence's end, else a clause's, else between words. A line
 * with other codes than the game's is kept as it is. */
enum { TK_TEXT, TK_NL, TK_TAG, TK_PAGE, TK_HARD, TK_ANCHOR };   /* (a tag: a code let stand where it is) */
typedef struct { int kind; const char *s; int n; } Tok;
#define RL_TOKENS 768

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static int tokens_of(const char *s, Tok *t, int max) {
    int n = 0;
    const char *p = s;
    while (*p) {
        if (n >= max) return -1;
        if (*p == '\n') { t[n++] = (Tok){TK_NL, p, 1}; p++; continue; }
        const char *e = *p == '{' ? strchr(p, '}') : NULL;
        if (e) {
            int len = (int)(e - p + 1), kind = TK_TEXT;
            if (len == 6 && !memcmp(p, "{page}", 6)) kind = TK_PAGE;
            else if (len == 5 && !memcmp(p, "{cut}", 5)) kind = TK_HARD;
            else if (len >= 4 && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) {
                int c = hexv(p[1]) * 16 + hexv(p[2]);
                kind = c == 0xF0 || c == 0xF1 || c == 0xF3 || c == 0xF5 || c == 0xF8 || c == 0xFB || c == 0xFE ? TK_HARD : TK_ANCHOR;
            }
            t[n++] = (Tok){kind, p, len};
            p = e + 1;
            continue;
        }
        const char *q = p + 1;
        while (*q && *q != '\n' && *q != '{') q++;
        t[n++] = (Tok){TK_TEXT, p, (int)(q - p)};
        p = q;
    }
    return n;
}

static int blank(const char *s, int n) {
    for (int i = 0; i < n; i++) if (s[i] != ' ') return 0;
    return 1;
}

/* lengths cut into k groups in order, the biggest as small as it can be (least squares): the groups' sizes */
static void balanced(const int *len, int n, int k, int *sizes) {
    static double best[65][257];
    static short cut[65][257];
    if (k > 64) k = 64;
    if (n > 256) n = 256;
    double pre[257];
    pre[0] = 0;
    for (int i = 0; i < n; i++) pre[i + 1] = pre[i] + len[i];
    for (int g = 0; g <= k; g++)
        for (int i = 0; i <= n; i++) best[g][i] = 1e300;
    best[0][0] = 0;
    for (int g = 1; g <= k; g++)
        for (int i = g; i <= n; i++)
            for (int j = g - 1; j < i; j++) {
                double c = best[g - 1][j] + (pre[i] - pre[j]) * (pre[i] - pre[j]);
                if (c < best[g][i]) { best[g][i] = c; cut[g][i] = (short)j; }
            }
    for (int g = k, i = n; g > 0; g--) {
        int j = cut[g][i];
        sizes[g - 1] = i - j;
        i = j;
    }
}

typedef struct { const char *s; int n; } Span;

/* where a span may be cut nearest its middle: after a sentence's end, else a clause's, else between words; -1 */
static int cut_at(Span u) {
    int best = -1;
    for (int pass = 0; pass < 3 && best < 0; pass++)
        for (int i = 1; i + 1 < u.n; i++) {
            if (u.s[i] != ' ') continue;
            unsigned char c = (unsigned char)u.s[i - 1];
            int ok = pass == 2 || (pass == 0 ? c == '.' || c == '!' || c == '?' || c == '"' || c == '\'' || c == ')'
                                                     || (c == 0x9D && i >= 3)              /* (a closing ” or ’) */
                                             : c == ',' || c == ';' || c == ':');
            if (ok && (best < 0 || abs(i - u.n / 2) < abs(best - u.n / 2))) best = i;
        }
    return best;
}

/* a paragraph's units: its sentences, cut further (the longest first) until there are `want` of them or none can be */
static int units_of(Span para, int want, Span *u, int max) {
    int n = 0;
    const char *s = para.s, *e = para.s + para.n, *from = s;
    for (const char *c = s; c < e && n + 1 < max; c++) {       /* sentences */
        unsigned char ch = (unsigned char)*c;
        if (ch != '.' && ch != '!' && ch != '?') continue;
        const char *q = c + 1;
        while (q < e && (*q == '.' || *q == '!' || *q == '?' || *q == '"' || *q == '\'' || *q == ')')) q++;
        if (q + 2 < e && (unsigned char)q[0] == 0xE2 && (unsigned char)q[1] == 0x80) q += 3;   /* (” or ’) */
        if (q < e && *q == ' ') {
            u[n++] = (Span){from, (int)(q - from)};
            while (q < e && *q == ' ') q++;
            from = q;
            c = q - 1;
        }
    }
    if (from < e) u[n++] = (Span){from, (int)(e - from)};
    while (n < want && n < max) {
        int longest = -1, at = -1;
        for (int i = 0; i < n; i++) {
            int c = cut_at(u[i]);
            if (c > 0 && (longest < 0 || u[i].n > u[longest].n)) { longest = i; at = c; }
        }
        if (longest < 0) break;
        memmove(&u[longest + 2], &u[longest + 1], (size_t)(n - longest - 1) * sizeof *u);
        Span a = {u[longest].s, at}, b = {u[longest].s + at + 1, u[longest].n - at - 1};
        u[longest] = a;
        u[longest + 1] = b;
        n++;
    }
    return n;
}

static void put_spans(Buf *b, const Span *u, int n) {
    for (int i = 0; i < n; i++) {
        if (i) put(b, " ", 1);
        put(b, u[i].s, (size_t)u[i].n);
    }
}

/* one segment's pages (paragraphs) -> k boxes' words */
static void share(const Span *pages, int n, int k, Buf *out) {
    static Span u[256];
    int sizes[64], alloc[64];
    if (k <= 0 || n <= 0 || k > 64 || n > 64) return;
    if (k <= n) {                                        /* as many or fewer boxes: pages put together */
        int len[64];
        for (int i = 0; i < n; i++) len[i] = pages[i].n;
        balanced(len, n, k, sizes);
        for (int g = 0, i = 0; g < k; i += sizes[g], g++) put_spans(&out[g], pages + i, sizes[g]);
        return;
    }
    for (int i = 0; i < n; i++) alloc[i] = 1;            /* more boxes: each page its share of them, by its length */
    for (int extra = k - n; extra > 0; extra--) {
        int m = 0;
        for (int i = 1; i < n; i++) if (pages[i].n * alloc[m] > pages[m].n * alloc[i]) m = i;
        alloc[m]++;
    }
    for (int i = 0, g = 0; i < n; g += alloc[i], i++) {
        int nu = units_of(pages[i], alloc[i], u, 256);
        if (nu < alloc[i]) {                             /* (too short to cut so far: its last words again) */
            for (int j = 0; j < alloc[i]; j++) put_spans(&out[g + j], &u[j < nu ? j : nu - 1], 1);
            continue;
        }
        int len[256];
        for (int j = 0; j < nu; j++) len[j] = u[j].n;
        balanced(len, nu, alloc[i], sizes);
        for (int j = 0, at = 0; j < alloc[i]; at += sizes[j], j++) put_spans(&out[g + j], u + at, sizes[j]);
    }
}

/* the same for a translation of another cartridge's lines (loose): the segment's words taken together and cut into k
 * boxes as even as can be, at a page's or a sentence's end rather than a comma, there rather than between two words */
static void share_words(const Span *pages, int n, int k, Buf *out) {
    enum { WORDS = 400 };
    static Span w[WORDS];
    static float brk[WORDS + 1], best[65][WORDS + 1];
    static short cut[65][WORDS + 1];
    static int pre[WORDS + 1];
    int nw = 0;
    for (int i = 0; i < n; i++) {
        const char *c = pages[i].s, *e = c + pages[i].n;
        while (c < e && nw < WORDS) {
            while (c < e && *c == ' ') c++;
            const char *from = c;
            while (c < e && *c != ' ') c++;
            if (c == from) break;
            char last = c[-1];
            w[nw] = (Span){from, (int)(c - from)};
            brk[++nw] = last == '.' || last == '!' || last == '?' ? 0.0f : last == ',' || last == ';' || last == ':' ? 0.15f : 0.5f;
        }
        if (nw) brk[nw] = brk[nw] < 0.1f ? brk[nw] : 0.1f;
    }
    if (k <= 0 || !nw || k > 64) return;
    pre[0] = 0;
    for (int i = 0; i < nw; i++) {
        int len = 1;
        for (int b = 0; b < w[i].n; b++) len += ((unsigned char)w[i].s[b] & 0xC0) != 0x80;
        pre[i + 1] = pre[i] + len;
    }
    int m = k < nw ? k : nw, full = (pre[nw] + 8) / 16;     /* (a word or two a box reads badly: fewer boxes) */
    if (m > full) m = full > 1 ? full : 1;
    float even = (float)pre[nw] / (float)m;
    for (int g = 0; g <= m; g++)
        for (int i = 0; i <= nw; i++) best[g][i] = 1e30f;
    best[0][0] = 0.0f;
    for (int g = 1; g <= m; g++)
        for (int i = g; i <= nw; i++)
            for (int j = g - 1; j < i; j++) {
                float d = ((float)(pre[i] - pre[j]) - even) / even;
                float c = best[g - 1][j] + d * d + (i < nw ? brk[i] : 0.0f);
                if (c < best[g][i]) { best[g][i] = c; cut[g][i] = (short)j; }
            }
    for (int g = m, i = nw; g > 0; g--) {
        int j = cut[g][i];
        put_spans(&out[g - 1], w + j, i - j);
        i = j;
    }
    for (int g = m; g < k; g++) put(&out[g], out[m - 1].s, out[m - 1].n);   /* (few words for the boxes: the last again) */
}

/* The codes of two versions of a line paired up, as many as go in order (a portrait of another face for one of a face,
 * if need be). A code of the game's without one is no place to part the words at (a cut still ends a box); one of the
 * translation's is let go. Then a part of the line with words in only one of the two is joined to the one before. */
static void pair_codes(Tok *g, int ng, Tok *t, int nt, unsigned char *loose) {
    static int gi[RL_TOKENS], ti[RL_TOKENS], to[RL_TOKENS];
    static short score[RL_TOKENS + 1][RL_TOKENS + 1];
    int a = 0, b = 0;
    memset(loose, 0, RL_TOKENS);
    for (int i = 0; i < ng; i++) if (g[i].kind >= TK_HARD) gi[a++] = i;
    for (int i = 0; i < nt; i++) if (t[i].kind >= TK_HARD) ti[b++] = i;
    for (int i = a; i >= 0; i--)
        for (int j = b; j >= 0; j--) {
            if (i == a || j == b) { score[i][j] = 0; continue; }
            const Tok *x = &g[gi[i]], *y = &t[ti[j]];
            int same = x->n == y->n && !memcmp(x->s, y->s, (size_t)x->n) ? 5 : x->n > 3 && y->n > 3 && x->kind == y->kind
                       && !memcmp(x->s, "{F4", 3) && !memcmp(y->s, "{F4", 3) ? 2 : 0;
            int v = score[i + 1][j] > score[i][j + 1] ? score[i + 1][j] : score[i][j + 1];
            if (same && score[i + 1][j + 1] + same > v) v = score[i + 1][j + 1] + same;
            score[i][j] = (short)v;
        }
    for (int i = 0; i < a; i++) to[i] = -1;
    for (int i = 0, j = 0; i < a && j < b;) {
        if (score[i][j] == score[i + 1][j]) i++;
        else if (score[i][j] == score[i][j + 1]) j++;
        else to[i++] = j++;
    }
    for (int again = 1; again;) {
        again = 0;
        int gs = 0, ts = 0, before = -1;
        for (int i = 0; i <= a && !again; i++) {            /* each stretch between two pairs: words in both, or in none? */
            if (i < a && to[i] < 0) continue;
            int ge = i < a ? gi[i] : ng, te = i < a ? ti[to[i]] : nt, gw = 0, tw = 0;
            for (int q = gs; q < ge; q++) gw |= g[q].kind == TK_TEXT && !blank(g[q].s, g[q].n);
            for (int q = ts; q < te; q++) tw |= t[q].kind == TK_TEXT && !blank(t[q].s, t[q].n);
            if (gw != tw && (before >= 0 || i < a)) { to[before >= 0 ? before : i] = -1; again = 1; }
            before = i;
            gs = ge + 1;
            ts = te + 1;
        }
    }
    static unsigned char kept[RL_TOKENS];
    memset(kept, 0, sizeof kept);
    for (int i = 0; i < a; i++) {
        if (to[i] >= 0) kept[to[i]] = 1;
        else loose[gi[i]] = 1;
    }
    for (int j = 0; j < b; j++) {
        Tok *y = &t[ti[j]];
        if (!kept[j]) y->kind = y->kind == TK_HARD || !memcmp(y->s, "{F4", 3) ? TK_PAGE : TK_NL;
    }
}

/* the patch's line laid out in the game's boxes (malloc'd), or NULL to keep it as it is. other: the line is of another
 * cartridge's script, whose codes may not be the game's */
static char *relay(const char *game, const char *theirs, int other) {
    static Tok gt[RL_TOKENS], tt[RL_TOKENS];
    static unsigned char loose[RL_TOKENS];
    int ng = tokens_of(game, gt, RL_TOKENS), nt = tokens_of(theirs, tt, RL_TOKENS), unlike = 0;
    if (ng < 0 || nt < 0) return NULL;
    memset(loose, 0, sizeof loose);
    if (other) {
        int nh = 0, th = 0;
        for (int i = 0; i < nt; i++) th += tt[i].kind >= TK_HARD;
        pair_codes(gt, ng, tt, nt, loose);
        for (int i = 0; i < nt; i++) nh += tt[i].kind >= TK_HARD;
        unlike = nh != th;
        for (int i = 0; i < ng; i++)                     /* (a cut of the game's alone: its box ends there all the same) */
            if (loose[i]) { unlike = 1; gt[i].kind = gt[i].kind == TK_HARD ? TK_PAGE : TK_TAG; }
        for (int i = 0, j = 0; i < ng; i++) {            /* (a portrait of another face: the game's) */
            if (gt[i].kind < TK_HARD) continue;
            while (j < nt && tt[j].kind < TK_HARD) j++;
            if (j == nt) break;
            if (gt[i].n != tt[j].n || memcmp(gt[i].s, tt[j].s, (size_t)gt[i].n)) { tt[j].s = gt[i].s; tt[j].n = gt[i].n; unlike = 1; }
            j++;
        }
    }
    /* the same codes, in the same order */
    int gi = 0, ti = 0;
    for (;;) {
        while (gi < ng && gt[gi].kind < TK_HARD) gi++;
        while (ti < nt && tt[ti].kind < TK_HARD) ti++;
        if (gi == ng || ti == nt) break;
        if (gt[gi].n != tt[ti].n || memcmp(gt[gi].s, tt[ti].s, (size_t)gt[gi].n)) return NULL;
        gi++;
        ti++;
    }
    if (gi != ng || ti != nt) return NULL;
    int segs = 1;
    for (int i = 0; i < ng; i++) segs += gt[i].kind >= TK_HARD;
    if (segs > 256) return NULL;
    /* the game's: the pieces each segment has words in (first .. last), and the one it starts in */
    int *first = malloc((size_t)segs * sizeof *first), *last = malloc((size_t)segs * sizeof *last);
    int *start = malloc((size_t)segs * sizeof *start), *npages = calloc((size_t)segs, sizeof *npages);
    Span *pages = malloc(sizeof *pages * (size_t)(nt + segs + 1));
    int *page_seg = malloc(sizeof *page_seg * (size_t)(nt + segs + 1));
    char *flat = malloc(strlen(theirs) * 2 + 16);
    char *res = NULL;
    if (!first || !last || !start || !npages || !pages || !page_seg || !flat) goto out;
    for (int s = 0; s < segs; s++) first[s] = last[s] = -1;
    for (int i = 0, s = 0, p = 0; i < ng; i++) {
        if (i == 0) start[0] = 0;
        if (gt[i].kind == TK_TEXT && !blank(gt[i].s, gt[i].n)) { if (first[s] < 0) first[s] = p; last[s] = p; }
        else if (gt[i].kind == TK_PAGE) p++;
        else if (gt[i].kind >= TK_HARD) { p += gt[i].kind == TK_HARD; s++; start[s] = p; }
    }
    /* theirs: each segment's pages, a paragraph each (its lines put together) */
    int np = 0, fl = 0, s = 0, open = 0, layout = unlike;
    for (int i = 0; i <= nt; i++) {
        int kind = i < nt ? tt[i].kind : TK_HARD;
        if (kind == TK_TEXT) {
            const char *c = tt[i].s;
            int n = tt[i].n;
            while (n && *c == ' ') { c++; n--; }
            while (n && c[n - 1] == ' ') n--;
            if (!n) continue;
            if (!open) { pages[np] = (Span){flat + fl, 0}; page_seg[np] = s; open = 1; }
            else flat[fl++] = ' ';
            memcpy(flat + fl, c, (size_t)n);
            fl += n;
            pages[np].n = (int)(flat + fl - pages[np].s);
            continue;
        }
        if (kind == TK_NL || kind == TK_TAG) continue;
        if (open) { npages[s]++; np++; open = 0; }
        if (kind >= TK_HARD) s++;
    }
    for (int k = 0; k < segs; k++)                       /* other pages than the game's somewhere: laid out */
        if (npages[k] != (first[k] < 0 ? (npages[k] ? 1 : 0) : last[k] - first[k] + 1)) layout = 1;
    if (!layout) goto out;
    /* each segment's words shared out over its boxes */
    Buf *box = calloc((size_t)(nt + segs + 64), sizeof *box);
    int *box_at = malloc(sizeof *box_at * (size_t)(segs + 1));
    if (!box || !box_at) { free(box); free(box_at); goto out; }
    int nb = 0;
    for (int k = 0, pi = 0; k < segs; k++) {
        int a = first[k] < 0 ? start[k] : first[k], b = first[k] < 0 ? start[k] : last[k];
        int boxes = b - a + 1;
        box_at[k] = nb;
        if (nb + boxes > nt + segs + 64) boxes = 0;
        (other ? share_words : share)(pages + pi, npages[k], boxes > 0 ? boxes : 0, box + nb);
        nb += boxes > 0 ? boxes : 0;
        pi += npages[k];
    }
    box_at[segs] = nb;
    /* the game's codes and marks where the game has them, the words in its boxes */
    Buf o = {0};
    int seg = 0, piece = 0;
    for (int i = 0; i <= ng; i++) {
        int kind = i < ng ? gt[i].kind : -1;
        if (kind == TK_TEXT || kind == TK_NL) continue;
        if (kind == TK_TAG) { put(&o, gt[i].s, (size_t)gt[i].n); continue; }
        int a = first[seg] < 0 ? start[seg] : first[seg], j = box_at[seg] + piece - a;   /* (leaving a piece: its words) */
        if (piece >= a && j < box_at[seg + 1] && box[j].s && box[j].n) {
            put(&o, box[j].s, box[j].n);
            box[j].n = 0;
        }
        if (kind < 0) break;
        if (kind == TK_PAGE || (kind == TK_HARD && gt[i].n == 5)) put(&o, "\n", 1);
        put(&o, gt[i].s, (size_t)gt[i].n);
        if (kind == TK_PAGE || (kind == TK_HARD && gt[i].n == 5)) put(&o, "\n", 1);
        if (kind == TK_PAGE) piece++;
        else { piece += kind == TK_HARD; seg++; }
    }
    for (int k = 0; k < nb; k++) free(box[k].s);
    free(box);
    free(box_at);
    if (o.s) {                                           /* no blank lines round the marks */
        size_t w = 0;
        for (size_t r = 0; r < o.n; r++) {
            if (o.s[r] == '\n' && (w == 0 || o.s[w - 1] == '\n')) continue;
            o.s[w++] = o.s[r];
        }
        while (w && o.s[w - 1] == '\n') w--;
        o.s[w] = 0;
        res = o.s;
    }
out:
    free(first);
    free(last);
    free(start);
    free(npages);
    free(pages);
    free(page_seg);
    free(flat);
    return res;
}

/* what the patch has where a name or a message was reads as words, not as other bytes read as letters */
static int reads_as_words(const char *t, const char *us) {
    const char *a = t, *b = t + strlen(t);
    while (a < b && (*a == ' ' || *a == '\n')) a++;
    while (b > a && (b[-1] == ' ' || b[-1] == '\n')) b--;
    int len = 0, letters = 0, other = 0, gap = 0, gaps = 0, us_len = 0, latin = 0, vowels = 0;
    for (const char *c = a; c < b; c++) {
        unsigned char ch = (unsigned char)*c;
        if ((ch & 0xC0) == 0x80) continue;           /* (the rest of a letter in UTF-8) */
        len++;
        if (ch == ' ') { if (++gap >= 3) gaps = 1; continue; }
        gap = 0;
        if (ch == '\n') continue;
        int az = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        if (ch >= 0x80 || az || (ch >= '0' && ch <= '9')) letters++;
        else other++;
        if (az) {
            latin++;
            vowels += strchr("aeiouyAEIOUY", ch) != NULL;
        } else if (ch >= 0xC0) vowels++;             /* (an accented letter, most often a vowel) */
    }
    for (const char *c = us; *c; c++) us_len += *c != ' ' && *c != '\n';
    if (len < 2 && us_len >= 2) return 0;
    if (gaps && !strstr(us, "   ")) return 0;
    if (latin >= 6 && vowels * 5 < latin) return 0;    /* (words have vowels; other bytes read as letters seldom do) */
    return letters * 10 >= (letters + other) * 6;
}

/* ------------------------------------------------------------------ patches for the Japanese cartridge
 * Some translations were made from the Japanese original, whose text is in other places and in other banks. The Russian
 * one is such a patch, and it is read here: its letters and where it keeps its words are known (ipsimport_ru.h), its
 * lines go by the same numbers as the USA cartridge's, and the patch itself holds all of them, so the Japanese ROM isn't
 * needed. (It is known by its letters, as it drew them: another version of it that moved its words reads as it can.) */
static void touched(const uint8_t *p, size_t n, const uint32_t *site, size_t step, int sites, uint8_t *hit) {
    size_t i = 5;
    memset(hit, 0, (size_t)sites);
    while (i + 5 <= n && memcmp(p + i, "EOF", 3)) {
        uint32_t off = (uint32_t)p[i] << 16 | (uint32_t)p[i + 1] << 8 | p[i + 2], len = (uint32_t)p[i + 3] << 8 | p[i + 4];
        i += 5;
        if (len) i += len;
        else {
            if (i + 3 > n) return;
            len = (uint32_t)p[i] << 8 | p[i + 1];
            i += 3;
        }
        for (int k = 0; k < sites; k++) {
            uint32_t at = site[(size_t)k * step];
            if (off < at + 4 && at < off + len) hit[k] = 1;
        }
    }
}

int ipsimport_for_japanese(const uint8_t *p, size_t n) {       /* an IPS that changes the Japanese cartridge's pointers to its script */
    static uint8_t us[IPS_DLG_SITES], jp[IPS_JP_SITES];
    if (n < 8 || memcmp(p, "PATCH", 5)) return 0;
    touched(p, n, &IPS_DLG_SITE[0][0], 2, IPS_DLG_SITES, us);
    touched(p, n, IPS_JP_SITE, 1, IPS_JP_SITES, jp);
    int u = 0, j = 0;
    for (int k = 0; k < IPS_DLG_SITES; k++) u += us[k];
    for (int k = 0; k < IPS_JP_SITES; k++) j += jp[k];
    return j * 2 > IPS_JP_SITES && u * 2 < IPS_DLG_SITES;
}

/* a message where the patch has it: letters, a new line for $FC, to its end. A mark before a letter in its windows
 * ($F0, $F1) makes a Й or a Ё of it */
static void russian_short(const uint8_t *r, uint32_t size, uint32_t at, int dialogue, Buf *out) {
    uint32_t mark = 0;
    for (int n = 0; n < 160 && at < size; n++) {
        int c = r[at++];
        if (c == 0xFC) { puts_(out, "\n"); continue; }
        if (dialogue) {
            if (c == 0xFF || c == 0xFD) break;               /* (a second box: the next message's) */
            if (c >= 0xF0) { at += (uint32_t)arguments(r, (int)at, (int)size, c, 0); continue; }
            if (c >= 0xE0) continue;                         /* (the letter after it in another colour) */
            if (c < 0x80 && IPS_RU_DLG_CHAR[c]) put_cp(out, IPS_RU_DLG_CHAR[c]);
            continue;
        }
        if (c == 0xF0 || c == 0xF1) { mark = 1; continue; }
        uint32_t ch = IPS_RU_WIN_CHAR[c];
        if (!ch) break;                                      /* (its end, a cursor's place, a line's end in a menu) */
        if (mark) ch = ch == 0x418 ? 0x419 : ch == 0x438 ? 0x439 : ch == 0x415 ? 0x401 : ch == 0x435 ? 0x451 : ch;
        mark = 0;
        put_cp(out, ch);
    }
    while (out->n && (out->s[out->n - 1] == ' ' || out->s[out->n - 1] == '\n')) out->s[--out->n] = 0;
}

static int make_russian(const uint8_t *rom, uint32_t rom_size, const uint8_t *patch, size_t patch_len, const char *patch_name,
                        char **pack, size_t *pack_len, IpsReport *rep, char *err, size_t errn) {
    uint8_t *r = malloc(ROM_CAP), *bank_us = malloc(BANK_MAX), *bank_p = malloc(BANK_MAX);
    uint16_t us_char[128];
    Buf o = {0};
    int entries = 0;
    if (!r || !bank_us || !bank_p) { snprintf(err, errn, "Out of memory."); goto done; }
    memset(r, 0xFF, ROM_CAP);
    for (int k = 0; k < 26; k++)                             /* (a patch writes only the bytes of a pointer that change) */
        for (int b = 0; b < 4; b++) r[IPS_JP_BANK[k][0] + (uint32_t)b] = (uint8_t)(IPS_JP_BANK[k][1] >> (24 - 8 * b));
    for (size_t k = 0; k < sizeof IPS_RU_SEED / sizeof IPS_RU_SEED[0]; k++) r[IPS_RU_SEED[k][0]] = (uint8_t)IPS_RU_SEED[k][1];
    uint32_t size = 0x300000, hash = 0x811C9DC5u;
    if (!ips_apply(patch, patch_len, r, &size, err, errn)) goto done;
    for (uint32_t i = 0; i < IPS_RU_FONT_BYTES; i++) hash = (hash ^ r[IPS_RU_FONT + i]) * 0x01000193u;
    if (hash != IPS_RU_FONT_HASH) {
        snprintf(err, errn, "This patch is for the Japanese cartridge, not the USA one, and the port can't read its letters. "
                 "Of the translations made for that cartridge, it reads the Russian one so far.");
        goto done;
    }
    rep->patched_size = size;
    rep->japanese = 1;
    for (int c = 0; c < 128; c++) us_char[c] = IPS_DLG_CHAR[c];
    puts_(&o, "# PSIV Recomp translation pack\n");
    putf(&o, "# Made by the launcher from the patch \"%s\" (for the Japanese cartridge) and your own ROM. The words are its\n", patch_name);
    puts_(&o, "# translators' work: keep them to yourself unless they agree to more.\n");
    puts_(&o, "format = 1\nlanguage = \xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9\n\n");   /* (Русский) */
    for (int k = 1; k <= 43; k++) {
        int two = k == 31 || k == 32, more = 0, lu, uu, xu, lp = 0, up = 0, xp = 0;
        uint32_t at_us = bank_address(rom, rom_size, k), at = r32(r, size, IPS_JP_BANK[IPS_JP_OF[k] - 1][0]) & 0xFFFFFF;
        int nu = at_us ? kosinski(rom, rom_size, at_us, bank_us, BANK_MAX) : -1;
        if (nu < 0) continue;
        bank_shape(bank_us, nu, two, us_char, &lu, &uu, &xu);
        for (size_t q = 0; q < sizeof IPS_JP_LATER / sizeof IPS_JP_LATER[0]; q++)
            if (k == IPS_JP_LATER[q][0] && more < IPS_JP_LATER[q][3]) more = IPS_JP_LATER[q][3];
        int np = raw_bank(r, size, at, lu + more, bank_p, BANK_MAX);
        for (int i = 0; i < np;) {                           /* (a letter drawn twice; stray marks about another) */
            int c = bank_p[i++];
            if (c >= 0xF0) { i += arguments(bank_p, i, np, c, two); continue; }
            if (c == 0xB5) bank_p[i - 1] = 0x11;
            else if (c == 0xAA && i + 1 < np && bank_p[i] == 0x55 && bank_p[i + 1] == 0xAA) {
                bank_p[i - 1] = IPS_RU_BIG_O;
                int gone = i + 2 < np && !bank_p[i + 2] ? 3 : 2;   /* (and the space after them) */
                memmove(bank_p + i, bank_p + i + gone, (size_t)(np - i - gone));
                np -= gone;
            } else if (c == 0xAA || c == 0xAB) { memmove(bank_p + i - 1, bank_p + i, (size_t)(np - i)); np--; i--; }
        }
        if (np > 0) bank_shape(bank_p, np, two, IPS_RU_DLG_CHAR, &lp, &up, &xp);
        if (np <= 0 || lp != lu + more || up * 10 > xp) {
            char t[8];
            snprintf(t, sizeof t, "%d ", k);
            if (strlen(rep->unread) + strlen(t) < sizeof rep->unread) strcat(rep->unread, t);
            rep->banks_unread++;
            continue;
        }
        rep->banks_raw++;
        static int at_line[1024];                            /* where each of its lines starts */
        int nl = 0;
        for (int i = 0, from = 1; i < np && nl < 1024;) {
            if (from) at_line[nl++] = i;
            int c = bank_p[i++];
            from = c == 0xFF;
            if (c >= 0xE0 && c < 0xF0) i++;
            else if (c >= 0xF0 && !from) i += arguments(bank_p, i, np, c, two);
        }
        Buf held = {0};                                      /* an answer that is the next line's in the game */
        for (int line = 0, iu = 0; iu < nu; line++) {
            Buf eu = {0}, ep = {0};
            int wu, wp = 0, unk = 0, unk_us = 0;
            IpsReport scratch;
            memset(&scratch, 0, sizeof scratch);
            iu = line_text(bank_us, nu, iu, two, us_char, &eu, &wu, &unk_us, &scratch);
            int theirs = line;
            for (size_t q = 0; q < sizeof IPS_JP_LATER / sizeof IPS_JP_LATER[0]; q++)
                if (k == IPS_JP_LATER[q][0] && line >= IPS_JP_LATER[q][1] && line <= IPS_JP_LATER[q][2]) theirs += IPS_JP_LATER[q][3];
            if (theirs < nl) line_text(bank_p, np, at_line[theirs], two, IPS_RU_DLG_CHAR, &ep, &wp, &unk, rep);
            if (held.s) {
                free(ep.s);
                ep = held;
                wp = 1;
                memset(&held, 0, sizeof held);
            }
            /* a question whose No goes on and whose Yes is the next line, where theirs has them the other way about: the
             * two answers change places */
            char *ask = ep.s ? strstr(ep.s, "{F5:00,01}") : NULL;
            if (ask && eu.s && strstr(eu.s, "{F5:01,00}") && theirs + 1 < nl) {
                Buf no = {0}, all = {0};
                int wn = 0, skip = 0;
                line_text(bank_p, np, at_line[theirs + 1], two, IPS_RU_DLG_CHAR, &no, &wn, &skip, &scratch);
                if (wn) {
                    puts_(&held, ask + 10 + strspn(ask + 10, "\n"));
                    *ask = 0;
                    puts_(&all, ep.s);
                    puts_(&all, "{F5:01,00}");
                    puts_(&all, no.s);
                    free(ep.s);
                    ep = all;
                }
                free(no.s);
            }
            const char *own = NULL;
            for (size_t q = 0; q < sizeof IPS_RU_LINE / sizeof IPS_RU_LINE[0]; q++)
                if (k == IPS_RU_LINE[q].bank && line == IPS_RU_LINE[q].line) own = IPS_RU_LINE[q].text;
            if (wu) rep->lines++;
            if (own) {
                putf(&o, "[D%02d.%03X]\n", k, line);
                puts_(&o, own);
                puts_(&o, "\n\n");
                rep->lines_changed++;
                entries++;
            } else if (wu && wp && ep.s) {
                char *laid = eu.s ? relay(eu.s, ep.s, 1) : NULL;
                if (laid) rep->lines_laid++;
                putf(&o, "[D%02d.%03X]\n", k, line);
                puts_(&o, laid ? laid : ep.s);
                puts_(&o, "\n\n");
                free(laid);
                rep->lines_changed++;
                rep->unknown += unk;
                entries++;
            }
            free(eu.s);
            free(ep.s);
        }
        free(held.s);
    }
    rep->shorts = IPS_SHORTS;
    for (int k = 0; k < IPS_RU_SHORTS; k++) {
        Buf t = {0};
        if (IPS_RU_SHORT[k].at) russian_short(r, size, IPS_RU_SHORT[k].at, IPS_RU_SHORT[k].how & 1, &t);
        else puts_(&t, "\xC2\xA0");                         /* (nothing on this line) */
        if (t.s && t.n) {
            putf(&o, "[T%06X]\n", (unsigned)IPS_RU_SHORT[k].usa);
            puts_(&o, t.s);
            puts_(&o, IPS_RU_SHORT[k].how & 2 ? "\xE3\x80\x80\xE3\x80\x80\n\n" : "\n\n");   /* (room for a number) */
            rep->shorts_changed++;
            entries++;
        }
        free(t.s);
    }
    for (size_t k = 0; k < sizeof IPS_RU_OWN / sizeof IPS_RU_OWN[0]; k++) {
        putf(&o, "[T%06X]\n%s\n\n", (unsigned)IPS_RU_OWN[k].usa, IPS_RU_OWN[k].text);
        entries++;
    }
    *pack = o.s;
    *pack_len = o.n;
    o.s = NULL;
done:
    free(o.s);
    free(r);
    free(bank_us);
    free(bank_p);
    return entries;
}

/* ------------------------------------------------------------------ the whole */
int ipsimport_apply(const uint8_t *rom, uint32_t rom_size, const uint8_t *patch, size_t patch_len, uint8_t *out,
                    uint32_t out_cap, uint32_t *size, char *err, size_t errn) {
    if (out_cap < ROM_CAP || rom_size > ROM_CAP) { snprintf(err, errn, "Out of memory."); return 0; }
    memset(out, 0xFF, ROM_CAP);
    memcpy(out, rom, rom_size);
    *size = rom_size;
    if (patch_len >= 4 && !memcmp(patch, "BPS1", 4)) return bps_apply(patch, patch_len, rom, rom_size, out, size, err, errn);
    return ips_apply(patch, patch_len, out, size, err, errn);
}

int ipsimport_make(const uint8_t *rom, uint32_t rom_size, const uint8_t *patch, size_t patch_len, const char *language,
                   const char *patch_name, char **pack, size_t *pack_len, IpsReport *rep, char *err, size_t errn) {
    memset(rep, 0, sizeof *rep);
    *pack = NULL;
    *pack_len = 0;
    if (ipsimport_for_japanese(patch, patch_len)) return make_russian(rom, rom_size, patch, patch_len, patch_name, pack, pack_len, rep, err, errn);
    uint8_t *r = malloc(ROM_CAP);
    uint8_t *bank_us = malloc(BANK_MAX), *bank_p = malloc(BANK_MAX);
    uint16_t *dlg = calloc(128, sizeof *dlg), *win = calloc(256, sizeof *win), *dlg_p = calloc(128, sizeof *dlg_p);
    Buf o = {0};
    int entries = 0, ok = 0;
    if (!r || !bank_us || !bank_p || !dlg || !win || !dlg_p) { snprintf(err, errn, "Out of memory."); goto done; }
    memset(r, 0xFF, ROM_CAP);
    memcpy(r, rom, rom_size);
    uint32_t size = rom_size;
    if (patch_len >= 4 && !memcmp(patch, "BPS1", 4)) {
        if (!bps_apply(patch, patch_len, rom, rom_size, r, &size, err, errn)) goto done;
    } else if (!ips_apply(patch, patch_len, r, &size, err, errn)) goto done;
    rep->patched_size = size;
    if (size < 0x200 || (memcmp(r + 0x100, "SEGA", 4) && memcmp(r + 0x101, "SEGA", 4))) {
        snprintf(err, errn, "With the patch, this isn't a Mega Drive game any more: it may be for another game or another ROM.");
        goto done;
    }

    /* the letters: the original fonts, and the patch's */
    static uint8_t dlg_orig[128 * 16], dlg_new[128 * 16], win_orig[WIN_TILES * 8], win_new[WIN_TILES * 8];
    memcpy(dlg_orig, rom + US_DIALOGUE_FONT, sizeof dlg_orig);
    uint32_t font_at = find_dialogue_font(r, size, dlg_orig, r32(r, size, IPS_FONT_SITE) & 0xFFFFFF);
    if (font_at + sizeof dlg_new <= size) memcpy(dlg_new, r + font_at, sizeof dlg_new);
    else memcpy(dlg_new, dlg_orig, sizeof dlg_new);
    for (int c = 0; c < 128; c++) dlg[c] = IPS_DLG_CHAR[c];
    Font fd = {16, 16, dlg_orig, dlg, 128};
    for (int c = 0, t, b; c < 128; c++)                          /* the lower case's top row (a, e, o): marks go above it */
        if ((dlg[c] == 'a' || dlg[c] == 'e' || dlg[c] == 'o') && rows_span(dlg_orig + c * 16, 16, &t, &b) && t < fd.lower_top)
            fd.lower_top = t;
    read_letters(&fd, dlg_new, dlg_p, rep, 1);
    for (int c = 0; c < 256; c++) win[c] = IPS_WIN_CHAR[c];
    uint32_t wat = 0;
    for (int i = 0; i < IPS_WINFONT_SITES && !wat; i++) wat = r32(r, size, IPS_WINFONT_SITE[i]) & 0xFFFFFF;
    if (window_font(rom, rom_size, US_WINDOW_FONT, win_orig) && window_font(r, size, wat, win_new)) {
        uint16_t wc[WIN_TILES], wn[WIN_TILES];
        for (int t = 0; t < WIN_TILES; t++) wc[t] = IPS_WIN_CHAR[t + 1];
        Font fw = {8, 8, win_orig, wc, WIN_TILES};
        for (int t = 0, a, b; t < WIN_TILES; t++)
            if ((wc[t] == 'a' || wc[t] == 'e' || wc[t] == 'o') && rows_span(win_orig + t * 8, 8, &a, &b) && a < fw.lower_top) fw.lower_top = a;
        read_letters(&fw, win_new, wn, rep, 1);
        for (int t = 0; t < WIN_TILES; t++) win[t + 1] = wn[t];
    }

    /* GetFontGraphics, as the patch has it (but for the font's address in it): another way of drawing letters? */
    if (memcmp(r + IPS_FONT_CODE, rom + IPS_FONT_CODE, IPS_FONT_SITE - IPS_FONT_CODE)
        || memcmp(r + IPS_FONT_SITE + 4, rom + IPS_FONT_SITE + 4, IPS_FONT_CODE_END - IPS_FONT_SITE - 4))
        rep->font_code_changed = 1;

    puts_(&o, "# PSIV Recomp translation pack\n");
    putf(&o, "# Made by the launcher from the patch \"%s\" and your own ROM. The words are its translators' work: keep them to\n", patch_name);
    puts_(&o, "# yourself unless they agree to more.\n");
    puts_(&o, "format = 1\n");
    putf(&o, "language = %s\n\n", language && *language ? language : "Patch");

    /* the dialogue, bank by bank, wherever the patch put it */
    uint32_t walk_from = 0;                          /* where the bank before ended: the next one follows it */
    uint32_t bank_lo[44] = {0}, bank_hi[44] = {0};   /* where each bank read is, with the patch */
    for (int k = 1; k <= 43; k++) {
        uint32_t at_us = bank_address(rom, rom_size, k), at_p = bank_address(r, size, k);
        int two = k == 31 || k == 32;
        int nu = at_us ? kosinski(rom, rom_size, at_us, bank_us, BANK_MAX) : -1;
        int np = at_p ? kosinski(r, size, at_p, bank_p, BANK_MAX) : -1;
        uint32_t np_end = np >= 0 ? kos_end : 0, got_at = at_p;
        if (at_p != at_us) rep->banks_moved++;
        if (nu < 0) continue;
        /* packed as the game packs them, or kept as they are: the reading with the USA bank's number of lines and
         * the fewer letters it can't tell */
        int lu, uu, xu, lp = -1, up = 0, xp = 0;
        bank_shape(bank_us, nu, two, dlg, &lu, &uu, &xu);
        if (np >= 0) bank_shape(bank_p, np, two, dlg_p, &lp, &up, &xp);
        if (at_p && (np < 0 || lp != lu || up * 10 > xp)) {
            static uint8_t raw[BANK_MAX];
            int nr = raw_bank(r, size, at_p, lu, raw, BANK_MAX), lr, ur, xr;
            if (nr > 0) {
                bank_shape(raw, nr, two, dlg_p, &lr, &ur, &xr);
                if (lr == lu && ur * 10 <= xr && (np < 0 || lp != lu || ur < up)) {
                    memcpy(bank_p, raw, (size_t)nr);
                    np = nr;
                    np_end = at_p + (uint32_t)nr;
                    rep->banks_raw++;
                }
            }
        }
        if (np >= 0) {                                   /* not the game's lines: the script kept another way */
            int lf, uf, xf;
            bank_shape(bank_p, np, two, dlg_p, &lf, &uf, &xf);
            if (lf != lu) np = -1;
        }
        /* its pointers lost: right after the bank before (the next even place, up to 16 bytes on: a bank may be padded to
         * 16, as the game's are). Packed first, all the way, then kept unpacked: a packed bank read as it stands can pass
         * for one kept unpacked when most of its bytes happen to be letters */
        for (int pass = 0; pass < 2 && np < 0 && walk_from; pass++)
            for (int j = 0; j < 9 && np < 0; j++) {
                static uint8_t raw2[BANK_MAX];
                uint32_t at = ((walk_from + 1) & ~1u) + 2u * (uint32_t)j;
                int lw = -1, uw = 0, xw = 0;
                if (pass == 0) {
                    int nw = kosinski(r, size, at, bank_p, BANK_MAX);
                    if (nw < 0) continue;
                    bank_shape(bank_p, nw, two, dlg_p, &lw, &uw, &xw);
                    if (lw == lu && uw * 10 <= xw) { np = nw; np_end = kos_end; got_at = at; rep->banks_found++; }
                    continue;
                }
                int nr = raw_bank(r, size, at, lu, raw2, BANK_MAX);
                if (nr <= 0) continue;
                bank_shape(raw2, nr, two, dlg_p, &lw, &uw, &xw);
                if (lw == lu && uw * 10 <= xw) {
                    memcpy(bank_p, raw2, (size_t)nr);
                    np = nr;
                    np_end = at + (uint32_t)nr;
                    got_at = at;
                    rep->banks_found++;
                    rep->banks_raw++;
                }
            }
        walk_from = np >= 0 ? np_end : 0;
        if (np >= 0 && np_end > got_at) { bank_lo[k] = got_at; bank_hi[k] = np_end; }
        if (np < 0) {
            rep->banks_unread++;
            char t[8];
            snprintf(t, sizeof t, "%d ", k);
            if (strlen(rep->unread) + strlen(t) < sizeof rep->unread) strcat(rep->unread, t);
            continue;
        }
        int iu = 0, ip = 0;
        for (int line = 0; iu < nu; line++) {
            Buf eu = {0}, ep = {0};
            int wu, wp, unk = 0, unk_us = 0;
            int su = iu, sp = ip;
            IpsReport scratch;
            memset(&scratch, 0, sizeof scratch);
            iu = line_text(bank_us, nu, iu, two, dlg, &eu, &wu, &unk_us, &scratch);
            if (ip < np) ip = line_text(bank_p, np, ip, two, dlg_p, &ep, &wp, &unk, rep);
            else wp = 0;
            if (wu) rep->lines++;
            int changed = ip - sp != iu - su || memcmp(bank_us + su, bank_p + sp, (size_t)(iu - su));
            if (wu && wp && changed && ep.s) {
                char *laid = eu.s ? relay(eu.s, ep.s, 0) : NULL;
                if (laid) rep->lines_laid++;
                putf(&o, "[D%02d.%03X]\n", k, line);
                puts_(&o, laid ? laid : ep.s);
                free(laid);
                puts_(&o, "\n\n");
                rep->lines_changed++;
                rep->unknown += unk;
                entries++;
            }
            free(eu.s);
            free(ep.s);
        }
    }

    if (rep->banks_unread >= 40) {                   /* the script isn't where the game keeps it, nor packed its way */
        snprintf(err, errn, "This patch changes how the game keeps its text: its script is stored its own way (a text "
                 "engine of its own), so its words can't be read from it. This translation needs a pack made for PSIV "
                 "Recomp: ask its translators.");
        goto done;
    }

    /* the names and messages: each in its place; a list the game counts through, counted through. A list (or an entry)
     * is taken only if what the patch has there reads as words: a patch that moved the game's tables leaves other
     * things in their places */
    char **name_text = calloc(IPS_SHORTS, sizeof *name_text);
    unsigned char *wordy = calloc(IPS_SHORTS, 1);
    if (!name_text || !wordy) {
        free(name_text);
        free(wordy);
        snprintf(err, errn, "Out of memory.");
        goto done;
    }
    uint32_t run_at = 0;
    int run_now = -1;
    for (int i = 0; i < IPS_SHORTS; i++) {
        const IpsShort *e = &IPS_SHORT[i];
        int walk = (i + 1 < IPS_SHORTS && IPS_SHORT[i + 1].run == e->run) || (i > 0 && IPS_SHORT[i - 1].run == e->run);
        uint8_t bu[160], bp[160];
        int nu = short_bytes(rom, rom_size, e->at, e, 0, bu, (int)sizeof bu, NULL), np;
        if (walk) {
            if (run_now != e->run) { run_now = e->run; run_at = e->at; }
            np = short_bytes(r, size, run_at, e, 1, bp, (int)sizeof bp, &run_at);
        } else {
            np = short_bytes(r, size, e->at, e, 1, bp, (int)sizeof bp, NULL);
        }
        rep->shorts++;
        if (nu < 0 || np < 0 || (np == nu && !memcmp(bu, bp, (size_t)nu))) continue;
        Buf t = {0}, g = {0};
        if (decode_short(bp, np, e->charset ? dlg_p : win, e->charset ? 0x7Fu : 0xFFu, &t) && t.s && t.s[0]) {
            decode_short(bu, nu, e->charset ? dlg : win, e->charset ? 0x7Fu : 0xFFu, &g);
            name_text[i] = t.s;
            wordy[i] = (unsigned char)reads_as_words(t.s, g.s ? g.s : "");
        } else free(t.s);
        free(g.s);
    }
    for (int i = 0; i < IPS_SHORTS;) {               /* a list at a time: its entries taken if most read as words */
        int j = i, changed = 0, words = 0;
        while (j < IPS_SHORTS && IPS_SHORT[j].run == IPS_SHORT[i].run) {
            if (name_text[j]) { changed++; words += wordy[j]; }
            j++;
        }
        /* and only if it is still where the game has it: what comes just before it is as it was (a patch that
         * rewrote the place for other things -- its own script, its code -- leaves something else there) */
        uint32_t at = IPS_SHORT[i].at;
        int in_place = at > 0 && at - 1 < size && at - 1 < rom_size && r[at - 1] == rom[at - 1];
        for (int q = i; q < j && in_place; q++)      /* (nor inside the patch's script: its banks grew over it) */
            for (int b = 1; b <= 43; b++)
                if (bank_hi[b] && IPS_SHORT[q].at >= bank_lo[b] && IPS_SHORT[q].at < bank_hi[b]) in_place = 0;
        for (int q = i; q < j; q++) {
            if (!name_text[q]) continue;
            if (in_place && words * 2 >= changed && wordy[q]) {
                putf(&o, "[T%06X]\n", (unsigned)IPS_SHORT[q].at);
                puts_(&o, name_text[q]);
                puts_(&o, "\n\n");
                rep->shorts_changed++;
                entries++;
            } else rep->shorts_unread++;
            free(name_text[q]);
        }
        i = j;
    }
    free(name_text);
    free(wordy);
    if (!entries) {
        snprintf(err, errn, "The patch changes none of the game's words where the port can read them: it may not be a "
                 "translation, or it keeps its text another way.");
        goto done;
    }
    *pack = o.s;
    *pack_len = o.n;
    o.s = NULL;
    ok = entries;
done:
    free(o.s);
    free(r);
    free(bank_us);
    free(bank_p);
    free(dlg);
    free(win);
    free(dlg_p);
    return ok;
}

void ipsimport_describe(const IpsReport *rep, char *out, size_t n) {       /* a line a fact */
    char unread[sizeof rep->unread];
    snprintf(unread, sizeof unread, "%s", rep->unread);
    for (size_t l = strlen(unread); l && unread[l - 1] == ' ';) unread[--l] = 0;
    int k = snprintf(out, n, "Read from the patch: %d of the %d lines of dialogue, %d of the %d names and messages.",
                     rep->lines_changed, rep->lines, rep->shorts_changed, rep->shorts);
    if (k < 0 || (size_t)k >= n) return;
    if (rep->japanese)
        k += snprintf(out + k, n - (size_t)k, "\nThe patch is for the Japanese cartridge: its words are put in your USA game's places.");
    if ((size_t)k < n && rep->letters[0]) k += snprintf(out + k, n - (size_t)k, "\nLetters it adds: %s.", rep->letters);
    int one = rep->lines_laid == 1;
    if ((size_t)k < n && rep->lines_laid)
        k += snprintf(out + k, n - (size_t)k, "\n%d line%s more words to a box than the game: %s shared out over its "
                      "boxes.", rep->lines_laid, one ? " puts" : "s put", one ? "it's" : "they're");
    one = rep->shorts_unread == 1;
    if ((size_t)k < n && rep->shorts_unread)
        k += snprintf(out + k, n - (size_t)k, "\n%d %s where the game keeps %s: the game's own stay.", rep->shorts_unread,
                      one ? "name or message isn't" : "names and messages aren't", one ? "it" : "them");
    one = rep->banks_unread == 1;
    if ((size_t)k < n && rep->banks_unread)
        k += snprintf(out + k, n - (size_t)k, "\n%d dialogue bank%s couldn't be read (the patch keeps %s another way): %s.",
                      rep->banks_unread, one ? "" : "s", one ? "it" : "them", unread);
    if ((size_t)k < n && rep->font_code_changed)
        k += snprintf(out + k, n - (size_t)k, "\nIt changes how the game draws its letters: a few may be read wrong.");
    if ((size_t)k < n && rep->unknown)
        snprintf(out + k, n - (size_t)k, "\n%d letters it couldn't tell are shown as ? (codes %s).", rep->unknown, rep->unknown_codes);
}
