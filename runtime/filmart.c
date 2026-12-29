/*
 * The opening film's pictures from the game: see filmart.h.
 */
#include "filmart.h"
#include "m68k.h"
#include "romart.h"
#include "cart.h"
#include "enemyart.h"
#include "translate.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int x, y, w, h; const char *const *rows; } TitleArt;
#include "titleart_data.h"                           /* the port's IV and RECOMP beside the logo */

/* the title's art (ps4.asm: ArtNem_TitlePSTitle ...) */
#define LOGO_ART     0x1CC47Au
#define SUB_ART      0x1CCEAAu
#define LOGO_MAP     0x1D20F2u                       /* 17 x 13 cells, at cell 11, 3 */
#define SUB_MAP      0x1D2126u                       /* 29 x 3, at cell 5, 17 */
#define PAL_TITLE    0x1D29BCu
#define TITLE_BG_ART 0x1CD462u                       /* what is behind them (ArtNem_TitleBackground), in the palette's last line ... */
static const struct { uint32_t map; int x, cols; } TITLE_BG[3] = {   /* ... and its map, in three pieces of 28 rows side by side */
    {0x1D22CAu, 0, 6}, {0x1D223Eu, 6, 8}, {0x1D236Cu, 14, 26}};
#define PAL_CARDS    0x2F4994u                       /* four lines, a card each */
#define PAL_PEOPLE   0x730FCu                        /* the townspeople's line: the same sixteen colours end every map's palette */
#define PEOPLE_TILES 72                              /* a townsperson's art: nine drawings of eight tiles, as the party's */
#define FOE_COLOURS  0x27FFA2u                       /* eleven colours an enemy, its palette line's 3..13 (1 white, 2 black) */
#define WORDS_AT     0x2AAB9Cu                       /* the opening's words (ps4.asm: TitleText, TitleText2): lines ending in $FF,
                                                      * an empty one between paragraphs, in the title's own letter codes */
#define WORDS_END    0x2AAFB0u                       /* after the last of them */
#define WORDS_MAX    64
static const char WORDS_FONT[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.',####-##%0123456789";   /* (#: a code these lines never use) */
static const struct { const char *name; uint32_t art, map; int line, cols, rows; } CARDS[4] = {
    {"rune", 0x2F114Eu, 0x2F478Eu, 0, 40, 11}, {"rika", 0x2F1E6Eu, 0x2F481Cu, 1, 40, 11},
    {"wren", 0x2F2A9Eu, 0x2F4870u, 2, 14, 28}, {"chaz", 0x2F3AAEu, 0x2F48F6u, 3, 14, 28},
};
static const char *const WHO[11] = {"chaz", "alys", "hahn", "rune", "gryz", "rika", "demi", "wren", "raja", "kyra", "seth"};

typedef struct { double t; float x, y, light; } Key;
typedef struct { int w, h, n, left, right; uint8_t *px; Key *k; int nk; } Art;   /* n pictures, one after another */
static Art *arts;
static int narts;
typedef struct { double t0, t1; int first, last; } Say;   /* its words: which lines, from when to when */
static Say says[64];
static int nsays;
static char *words[WORDS_MAX];                     /* the opening's lines, read from the ROM once asked for */
static int nwords = -1;

/* Sega's Kosinski compression: the bytes it comes to, 0 if it doesn't */
static int kosinski(const uint8_t *s, uint32_t n, uint8_t *out, int max) {
    uint32_t p = 2;
    int o = 0, left = 16;
    if (n < 4) return 0;
    unsigned d = s[0] | (unsigned)s[1] << 8;
#define BIT(v) do { v = (int)(d & 1); d >>= 1; \
                    if (--left == 0) { if (p + 2 > n) return 0; d = s[p] | (unsigned)s[p + 1] << 8; p += 2; left = 16; } } while (0)
    while (p + 3 < n) {
        int b, c, count, off;
        BIT(b);
        if (b) {
            if (o >= max) return 0;
            out[o++] = s[p++];
            continue;
        }
        BIT(b);
        if (b) {
            unsigned lo = s[p], hi = s[p + 1];
            p += 2;
            off = (int)(0xE000u | (hi & 0xF8u) << 5 | lo) - 0x10000;
            count = (int)(hi & 7);
            if (count) count += 2;
            else {
                count = s[p++];
                if (count == 0) return o;
                if (count == 1) continue;
                count++;
            }
        } else {
            BIT(b);
            BIT(c);
            count = (b << 1 | c) + 2;
            off = (int)s[p++] - 0x100;
        }
        if (o + off < 0 || o + count > max) return 0;
        for (; count > 0; count--, o++) out[o] = out[o + off];
    }
#undef BIT
    return 0;
}

static void palette(uint32_t at, uint8_t pal[16][3]) {
    for (int i = 0; i < 16; i++) {                   /* ----bbb-ggg-rrr- */
        unsigned c = (unsigned)(m68k_rom[at + (uint32_t)i * 2] << 8 | m68k_rom[at + (uint32_t)i * 2 + 1]);
        pal[i][0] = (uint8_t)((c >> 1 & 7) * 255 / 7);
        pal[i][1] = (uint8_t)((c >> 5 & 7) * 255 / 7);
        pal[i][2] = (uint8_t)((c >> 9 & 7) * 255 / 7);
    }
}

/* cells of a map onto a picture w wide, the first at (x0, y0); the map's words count from `base` */
static void cells_draw(uint8_t *px, int w, int x0, int y0, const uint16_t *cell, int cols, int rows, unsigned base,
                       const uint8_t *tiles, int have, uint8_t pal[16][3]) {
    for (int i = 0; i < cols * rows; i++) {
        unsigned e = cell[i];
        int t = (int)(e & 0x7FF) - (int)base;
        if (t < 0 || t >= have) continue;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                int sx = e & 0x0800 ? 7 - x : x, sy = e & 0x1000 ? 7 - y : y;
                uint8_t b = tiles[t * 32 + sy * 4 + sx / 2];
                int v = sx & 1 ? b & 15 : b >> 4;
                uint8_t *o = &px[((y0 + i / cols * 8 + y) * w + x0 + i % cols * 8 + x) * 4];
                if (!v) continue;
                o[0] = pal[v][0]; o[1] = pal[v][1]; o[2] = pal[v][2]; o[3] = 255;
            }
    }
}

#define TILES 1024
static uint8_t tiles[TILES * 32];
static uint16_t cell[40 * 28];

/* the title's picture on a screen of 320 x 224, clear round it: the game's logo and the line under it, from the
 * cartridge playing, and the port's own beside them (own: 1 its IV, 2 its RECOMP, 3 both) */
static int logo_paint(uint8_t *px, int own_which) {
    uint8_t pal[16][3];
    uint32_t art = RA(LOGO_ART), map = RA(LOGO_MAP), sart = RA(SUB_ART), smap = RA(SUB_MAP), pl = RA(PAL_TITLE);
    if (!art || !map || !sart || !smap || !pl || art >= m68k_rom_size || map >= m68k_rom_size || sart >= m68k_rom_size
        || smap >= m68k_rom_size || pl + 32 > m68k_rom_size) return 0;
    palette(pl, pal);
    int have = romart_nemesis(m68k_rom + art, m68k_rom_size - art, tiles, sizeof tiles) / 32;
    if (have < 1 || romart_enigma(m68k_rom + map, m68k_rom_size - map, 0x10, cell, 17 * 13) < 17 * 13) return 0;
    cells_draw(px, 320, 88, 24, cell, 17, 13, 0x10, tiles, have, pal);
    have = romart_nemesis(m68k_rom + sart, m68k_rom_size - sart, tiles, sizeof tiles) / 32;
    if (have < 1 || romart_enigma(m68k_rom + smap, m68k_rom_size - smap, 0, cell, 29 * 3) < 29 * 3) return 0;
    cells_draw(px, 320, 40, 136, cell, 29, 3, 0, tiles, have, pal);
    const TitleArt *own[2] = {&TITLE_IV, &TITLE_RECOMP};
    for (int k = 0; k < 2; k++) {
        if (!(own_which >> k & 1)) continue;
        for (int y = 0; y < own[k]->h; y++)
            for (int x = 0; x < own[k]->w; x++) {
                char ch = own[k]->rows[y][x];
                int c = ch <= '9' ? ch - '0' : ch - 'A' + 10;
                if (!c) continue;
                uint8_t *o = &px[((own[k]->y + y) * 320 + own[k]->x + x) * 4];
                memcpy(o, pal[c], 3);
                o[3] = 255;
            }
    }
    return 1;
}
int filmart_title(uint32_t *bg, uint32_t *words) {
    uint8_t pal[16][3], *px = calloc(320 * 224, 4);
    uint32_t art = RA(TITLE_BG_ART), pl = RA(PAL_TITLE);
    int have = 0, ok = px && art && pl && art < m68k_rom_size && pl + 128 <= m68k_rom_size;
    if (ok) {
        palette(pl + 96, pal);
        have = romart_nemesis(m68k_rom + art, m68k_rom_size - art, tiles, sizeof tiles) / 32;
        ok = have > 0;
    }
    for (int i = 0; i < 3 && ok; i++) {
        uint32_t map = RA(TITLE_BG[i].map);
        int n = TITLE_BG[i].cols * 28;
        ok = map && map < m68k_rom_size && romart_enigma(m68k_rom + map, m68k_rom_size - map, 0, cell, n) >= n;
        if (ok) cells_draw(px, 320, TITLE_BG[i].x * 8, 0, cell, TITLE_BG[i].cols, 28, 0, tiles, have, pal);
    }
    for (int k = 0; k < 2 && ok; k++) {              /* (nothing drawn there: black) */
        uint32_t *to = k ? words : bg;
        if (k) { memset(px, 0, 320 * 224 * 4); ok = logo_paint(px, 3); }
        for (int i = 0; i < 320 * 224; i++) {
            const uint8_t *p = px + i * 4;
            to[i] = p[3] || !k ? 0xFF000000u | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2] : 0;
        }
    }
    free(px);
    return ok;
}

static int logo_make(Art *a) {
    a->w = 320; a->h = 224; a->n = 1;
    if (!(a->px = calloc(320 * 224, 4))) return 0;
    return logo_paint(a->px, 3);
}

uint8_t *filmart_logo(int own, int *w, int *h) {
    if (!m68k_rom || m68k_rom_size < 0x2F5000u) return NULL;
    uint8_t *all = calloc(320 * 224, 4);
    if (!all) return NULL;
    int x0 = 320, y0 = 224, x1 = -1, y1 = -1;
    if (logo_paint(all, own))
        for (int y = 0; y < 224; y++)
            for (int x = 0; x < 320; x++)
                if (all[(y * 320 + x) * 4 + 3]) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
    if (x1 < 0) { free(all); return NULL; }
    int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
    uint8_t *px = malloc((size_t)cw * (size_t)ch * 4);
    if (px) {
        for (int y = 0; y < ch; y++) memcpy(px + (size_t)y * (size_t)cw * 4, all + ((y0 + y) * 320 + x0) * 4, (size_t)cw * 4);
        *w = cw;
        *h = ch;
    }
    free(all);
    return px;
}

static int card_make(Art *a, int c) {
    uint8_t pal[16][3];
    a->w = CARDS[c].cols * 8; a->h = CARDS[c].rows * 8; a->n = 1;
    if (!(a->px = calloc((size_t)(a->w * a->h), 4))) return 0;
    uint32_t art = RA(CARDS[c].art), map = RA(CARDS[c].map), pl = RA(PAL_CARDS);   /* (the cartridge playing's) */
    if (!art || !map || !pl || art >= m68k_rom_size || map >= m68k_rom_size || pl + 128 > m68k_rom_size) return 0;
    palette(pl + (uint32_t)CARDS[c].line * 32, pal);
    int n = CARDS[c].cols * CARDS[c].rows;
    int have = kosinski(m68k_rom + art, m68k_rom_size - art, tiles, sizeof tiles) / 32;
    if (have < 1 || romart_enigma(m68k_rom + map, m68k_rom_size - map, 0, cell, n) < n) return 0;
    cells_draw(a->px, a->w, 0, 0, cell, CARDS[c].cols, CARDS[c].rows, 0, tiles, have, pal);
    for (int i = 0; i < a->w * a->h; i++) a->px[i * 4 + 3] = 255;      /* (nothing drawn: black) */
    return 1;
}

uint8_t *filmart_card(const char *name, int *w, int *h) {
    if (!m68k_rom || m68k_rom_size < 0x2F5000u || !name) return NULL;
    for (int c = 0; c < 4; c++) {
        if (strcmp(name, CARDS[c].name)) continue;
        Art a;
        memset(&a, 0, sizeof a);
        if (!card_make(&a, c)) { free(a.px); return NULL; }
        if (w) *w = a.w;
        if (h) *h = a.h;
        return a.px;
    }
    return NULL;
}

static int walk_make(Art *a, const char *name) {
    static const int STEP[4] = {3, 4, 3, 5};
    int who = -1, left = strstr(name, ":left") != NULL;
    size_t n = strcspn(name, ":"), one = ROMART_FIELD_W * ROMART_FIELD_H * 4;
    for (int i = 0; i < 11; i++)
        if (strlen(WHO[i]) == n && !strncmp(WHO[i], name, n)) who = i;
    if (who < 0) return 0;
    a->w = ROMART_FIELD_W; a->h = ROMART_FIELD_H; a->n = 4;
    if (!(a->px = calloc(4, one))) return 0;
    for (int i = 0; i < 4; i++)
        if (!romart_field_sprite(who, STEP[i], !left, a->px + one * (size_t)i)) return 0;
    return 1;
}

/* One of the townspeople, "people:ADDRESS:walk|stand:WAY": ADDRESS (hex) is where its art is in the ROM, Nemesis-packed
 * (the game names its people's art map by map; the sprite workshop lists them the same way). Walking, the game's
 * four steps; standing, the one drawing that faces WAY. */
static int people_make(Art *a, const char *name) {
    static const int STEP[4] = {3, 4, 3, 5};
    unsigned at = 0;
    char mode[8] = "", way[8] = "";
    if (sscanf(name, "people:%x:%7[a-z]:%7[a-z]", &at, mode, way) != 3) return 0;
    if (at < 0x200 || at + 4 > m68k_rom_size || ((m68k_rom[at] & 0x7F) << 8 | m68k_rom[at + 1]) != PEOPLE_TILES) return 0;
    if (romart_nemesis(m68k_rom + at, m68k_rom_size - at, tiles, sizeof tiles) < PEOPLE_TILES * 32) return 0;
    uint8_t pal[16][3];
    palette(PAL_PEOPLE, pal);
    int walk = !strcmp(mode, "walk"), flip = !strcmp(way, "right");
    int still = !strcmp(way, "down") ? 0 : !strcmp(way, "up") ? 6 : 3;
    size_t one = ROMART_FIELD_W * ROMART_FIELD_H * 4;
    a->w = ROMART_FIELD_W; a->h = ROMART_FIELD_H; a->n = walk ? 4 : 1;
    if (!(a->px = calloc((size_t)a->n, one))) return 0;
    for (int i = 0; i < a->n; i++) {
        int f = walk ? STEP[i] : still;
        uint8_t *out = a->px + one * (size_t)i;
        for (int t = 0; t < 8; t++)                  /* two columns of four tiles */
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    uint8_t b = tiles[(f * 8 + t) * 32 + y * 4 + x / 2];
                    int v = x & 1 ? b & 15 : b >> 4, X = t / 4 * 8 + x;
                    if (flip) X = ROMART_FIELD_W - 1 - X;
                    uint8_t *o = &out[((t % 4 * 8 + y) * ROMART_FIELD_W + X) * 4];
                    o[0] = pal[v][0]; o[1] = pal[v][1]; o[2] = pal[v][2]; o[3] = v ? 255 : 0;
                }
    }
    return 1;
}

/* An enemy as it stands in battle, "enemy:ID[:POSE]": ID (hex) as the game numbers them (enemyart.h: the block of cells
 * the game builds it from), POSE one of its poses (0, the first standing one, unless given), in its own colours. */
static int enemy_make(Art *a, const char *name) {
    unsigned id = 0, pose = 0;
    if (sscanf(name, "enemy:%x:%u", &id, &pose) < 1 || id >= ENEMYART_IDS) return 0;
    const EnemyArt *e = enemyart((int)id);
    if (!e || !e->map || !e->art || e->tiles < 1) return 0;
    if ((int)pose >= e->poses) pose = 0;
    uint8_t pal[16][3];
    memset(pal, 0, sizeof pal);
    pal[1][0] = pal[1][1] = pal[1][2] = 255;
    for (int i = 0; i < 11; i++) {
        uint32_t at = RA(FOE_COLOURS) + 22u * id + 2u * (unsigned)i;
        unsigned c = at + 1 < m68k_rom_size ? (unsigned)(m68k_rom[at] << 8 | m68k_rom[at + 1]) : 0;
        pal[3 + i][0] = (uint8_t)((c >> 1 & 7) * 255 / 7);
        pal[3 + i][1] = (uint8_t)((c >> 5 & 7) * 255 / 7);
        pal[3 + i][2] = (uint8_t)((c >> 9 & 7) * 255 / 7);
    }
    a->w = e->w * 8; a->h = e->h * 8; a->n = 1;
    if (!(a->px = calloc((size_t)(a->w * a->h), 4))) return 0;
    cells_draw(a->px, a->w, 0, 0, e->map, e->w, e->h, 0, e->art + (size_t)pose * (size_t)e->tiles * 32, e->tiles, pal);
    return 1;
}

uint8_t *filmart_enemy_pose(int id, int pose, int *w, int *h) {
    char name[32];
    Art a;
    if (!m68k_rom || id < 0 || id >= ENEMYART_IDS || pose < 0) return NULL;
    snprintf(name, sizeof name, "enemy:%x:%u", (unsigned)id, (unsigned)pose);
    memset(&a, 0, sizeof a);
    if (!enemy_make(&a, name)) { free(a.px); return NULL; }
    if (w) *w = a.w;
    if (h) *h = a.h;
    return a.px;
}

uint8_t *filmart_enemy(int id, int *w, int *h) { return filmart_enemy_pose(id, 0, w, h); }

int filmart_enemy_poses(int id) {
    const EnemyArt *e = m68k_rom && id >= 0 && id < ENEMYART_IDS ? enemyart(id) : NULL;
    return e && e->map && e->art ? e->idle : 0;
}

/* a battle's background (BattleBGArtPtrs: its tiles, its map of the plane's 64 x 24 cells, thirteen colours from 1 on) */
#define BG_ART 0x6ED4u
#define BG_W 64
#define BG_H 24
uint8_t *filmart_battle_bg(int bg, int *w, int *h) {
    static uint16_t map[BG_W * BG_H];
    uint32_t at = RA(BG_ART), p[3];
    uint8_t pal[16][3];
    if (!m68k_rom || !at || bg < 0 || bg > 31 || at + (uint32_t)bg * 12 + 12 > m68k_rom_size) return NULL;
    for (int i = 0; i < 3; i++) {
        const uint8_t *o = m68k_rom + at + (uint32_t)bg * 12 + (uint32_t)i * 4;
        p[i] = (uint32_t)o[0] << 24 | (uint32_t)o[1] << 16 | (uint32_t)o[2] << 8 | o[3];
        if (p[i] < 0x200 || p[i] + 32 > m68k_rom_size) return NULL;
    }
    int have = romart_nemesis(m68k_rom + p[0], m68k_rom_size - p[0], tiles, sizeof tiles) / 32;
    if (have < 1 || romart_enigma(m68k_rom + p[1], m68k_rom_size - p[1], 0, map, BG_W * BG_H) < BG_W * BG_H) return NULL;
    memset(pal, 0, sizeof pal);
    palette(p[2] - 2, pal);
    pal[14][0] = pal[14][1] = pal[14][2] = pal[15][0] = pal[15][1] = pal[15][2] = 0;
    uint8_t *px = calloc((size_t)(BG_W * 8 * BG_H * 8), 4);
    if (!px) return NULL;
    for (size_t i = 3; i < (size_t)(BG_W * 8 * BG_H * 8) * 4; i += 4) px[i] = 255;   /* (its nothing is black) */
    cells_draw(px, BG_W * 8, 0, 0, map, BG_W, BG_H, 0, tiles, have, pal);
    if (w) *w = BG_W * 8;
    if (h) *h = BG_H * 8;
    return px;
}

/* the opening's words, as the game lists them: 0 the first line of the title's story, on through the prologue */
static void words_read(void) {
    uint32_t at = RA(WORDS_AT), stop = RA(WORDS_END);
    nwords = 0;
    if (stop > m68k_rom_size) stop = m68k_rom_size;
    while (nwords < WORDS_MAX && at < stop) {
        uint32_t end = at;
        while (end < stop && m68k_rom[end] != 0xFF) end++;
        while (at < end && m68k_rom[at] == 0) at++;     /* (a space to begin or end with: none) */
        uint32_t last = end;
        while (last > at && m68k_rom[last - 1] == 0) last--;
        if (last > at) {                             /* a line (an empty one is a paragraph's end) */
            size_t n = last - at;
            char *s = malloc(n + 1);
            if (!s) break;
            for (size_t i = 0; i < n; i++) {
                unsigned char ch = m68k_rom[at + i];
                s[i] = ch < sizeof WORDS_FONT - 1 ? WORDS_FONT[ch] : '?';
            }
            s[n] = 0;
            words[nwords++] = s;
        }
        at = end + 1;
    }
}

int filmart_sayings(int *lines) {
    if (nwords < 0) words_read();
    if (lines) *lines = nwords;
    return nsays;
}

int filmart_saying(int i, double *t0, double *t1, int *first) {
    if (i < 0 || i >= nsays) return 0;
    *t0 = says[i].t0; *t1 = says[i].t1; *first = says[i].first;
    return 1;
}

/* (the words come and go over 0.7 s each way) */
float filmart_caption(double t, char *out, size_t n) {
    if (!out || !n) return 0.0f;
    out[0] = 0;
    if (nwords < 0) words_read();
    for (int i = 0; i < nsays; i++) {
        const Say *s = &says[i];
        if (t < s->t0 || t >= s->t1) continue;
        size_t o = 0;
        for (int k = s->first; k <= s->last && k < nwords; k++) {
            char tr[256];
            const char *w = translate_whole(words[k], tr, sizeof tr) ? tr : words[k];
            int m = snprintf(out + o, n - o, "%s%s", o ? " " : "", w);
            if (m < 0 || (size_t)m >= n - o) break;
            o += (size_t)m;
        }
        double in = (t - s->t0) / 0.7, left = (s->t1 - t) / 0.7;
        float a = (float)(in < left ? in : left);
        return a > 1.0f ? 1.0f : a < 0.0f ? 0.0f : a;
    }
    return 0.0f;
}

void filmart_free(void) {
    for (int i = 0; i < narts; i++) { free(arts[i].px); free(arts[i].k); }
    for (int i = 0; i < nwords; i++) free(words[i]);
    nwords = -1;
    nsays = 0;
    free(arts);
    arts = NULL;
    narts = 0;
}

int filmart_load(const char *s) {
    filmart_free();
    if (!m68k_rom || m68k_rom_size < 0x2F5000u) return 0;
    Art *a = NULL;                                   /* the one being read; NULL: its lines are passed over */
    while (*s) {
        char line[160], name[40] = "", ext[8] = "";
        size_t n = strcspn(s, "\r\n");
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line ? n : sizeof line - 1), s);
        s += n;
        while (*s == '\r' || *s == '\n') s++;
        Key k;
        Say sy;
        if (sscanf(line, "say %lf %lf %d %d", &sy.t0, &sy.t1, &sy.first, &sy.last) == 4) {
            if (nsays < (int)(sizeof says / sizeof says[0]) && sy.first >= 0 && sy.last >= sy.first && sy.t1 > sy.t0) says[nsays++] = sy;
            continue;
        }
        if (sscanf(line, "art %39s %7s", name, ext) >= 1) {
            if (narts >= 64) break;
            Art *all = realloc(arts, (size_t)(narts + 1) * sizeof *arts);
            if (!all) break;
            arts = all;
            a = &arts[narts++];
            memset(a, 0, sizeof *a);
            a->left = strchr(ext, 'l') != NULL;
            a->right = strchr(ext, 'r') != NULL;
            int ok = 0;
            if (!strcmp(name, "logo")) ok = logo_make(a);
            else if (!strncmp(name, "people:", 7)) ok = people_make(a, name);
            else if (!strncmp(name, "enemy:", 6)) ok = enemy_make(a, name);
            else if (strchr(name, ':')) ok = walk_make(a, name);
            else
                for (int c = 0; c < 4; c++)
                    if (!strcmp(name, CARDS[c].name)) ok = card_make(a, c);
            if (!ok) { free(a->px); narts--; a = NULL; }
        } else if (a && sscanf(line, "k %lf %f %f %f", &k.t, &k.x, &k.y, &k.light) == 4 && a->nk < 256) {
            Key *all = realloc(a->k, (size_t)(a->nk + 1) * sizeof *all);
            if (!all) break;
            a->k = all;
            a->k[a->nk++] = k;
        }
    }
    return narts;
}

static int on(const Art *a, double t) { return a->nk > 1 && t >= a->k[0].t && t < a->k[a->nk - 1].t; }

int filmart_active(double t) {
    for (int i = 0; i < narts; i++)
        if (on(&arts[i], t)) return 1;
    return 0;
}

void filmart_draw(uint32_t *argb, int w, int h, double t) {
    for (int i = 0; i < narts; i++) {
        const Art *a = &arts[i];
        if (!on(a, t)) continue;
        int j = 0;
        while (j < a->nk - 2 && t >= a->k[j + 1].t) j++;
        const Key *p = &a->k[j], *q = p + 1;
        float u = q->t > p->t ? (float)((t - p->t) / (q->t - p->t)) : 0.0f;
        int x0 = (int)lroundf(p->x + (q->x - p->x) * u), y0 = (int)lroundf(p->y + (q->y - p->y) * u);
        float l = p->light + (q->light - p->light) * u;
        int mul = (int)(fminf(fmaxf(l, 0.0f), 100.0f) * 2.56f), add = (int)(fminf(fmaxf((l - 100.0f) / 400.0f, 0.0f), 1.0f) * 256.0f);
        const uint8_t *px = a->px;
        if (a->n > 1) px += (size_t)((int)((t - a->k[0].t) * 7.0) % a->n) * (size_t)(a->w * a->h) * 4;
        int xa = a->left || x0 < 0 ? 0 : x0, xb = a->right || x0 + a->w > w ? w : x0 + a->w;
        for (int y = y0 < 0 ? 0 : y0; y < y0 + a->h && y < h; y++)
            for (int x = xa; x < xb; x++) {
                int sx = x - x0;
                if (sx < 0) sx = 0;
                if (sx >= a->w) sx = a->w - 1;
                const uint8_t *c = &px[((y - y0) * a->w + sx) * 4];
                if (c[3] < 128) continue;
                unsigned v[3];
                for (int b = 0; b < 3; b++) {
                    int z = c[b] * mul >> 8;
                    v[b] = (unsigned)(z + ((255 - z) * add >> 8));
                }
                argb[y * w + x] = 0xFF000000u | v[0] << 16 | v[1] << 8 | v[2];
            }
    }
}
