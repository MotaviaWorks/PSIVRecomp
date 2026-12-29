/*
 * Sprites from a mod: see spritemod.h.
 */
#include "spritemod.h"
#include "cart.h"
#include "enemyart.h"
#include "m68k.h"
#include "vdp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_MODE    0xEF00
#define MODE_FIELD   0x0C
#define MODE_ENTER   0x08              /* a place being entered: its map loaded, its picture fading in */
#define OBJECTS      0xC000            /* the field's objects, $40 each; the first is the party's leader */
#define OBJ_SIZE     0x40
#define OBJ_COUNT    64
#define O_ID         0x00
#define O_FLAGS      0x02              /* bit 1: not shown; bit 5: mirrored */
#define O_FACING     0x06              /* 0 down, 4 up, 8 right, $C left */
#define O_SCRIPTS    0x08              /* a table of four animations, one a facing */
#define O_PIECES     0x0C              /* the frame's list of pieces, in the ROM */
#define O_FRAME      0x10              /* the animation's frame showing */
#define O_HOLD_LEFT  0x11              /* ticks of it still to come */
#define O_ART_TILE   0x16
#define O_ART_ROM    0x18              /* where its art is streamed from in the ROM; 0: it is all in video memory */
#define O_X          0x30
#define O_Y          0x34
#define MAX_FILES    512             /* (the editor can make 225: everyone it knows, each once) */

static unsigned r8(unsigned a) { return m68k_ram[a & 0xFFFF]; }
static unsigned r16(unsigned a) { return (unsigned)(m68k_ram[a & 0xFFFF] << 8 | m68k_ram[(a + 1) & 0xFFFF]); }
static uint32_t r32(unsigned a) { return (uint32_t)r16(a) << 16 | r16(a + 2); }
static unsigned rom8(uint32_t a) { return a < 0x400000 ? m68k_rom[a] : 0; }
static uint32_t rom32(uint32_t a) {
    return (uint32_t)rom8(a) << 24 | (uint32_t)rom8(a + 1) << 16 | (uint32_t)rom8(a + 2) << 8 | rom8(a + 3);
}

/* A file: "PSIVSPR2\n" "W H FRAMES MULT TARGET\n", then for each facing (down, up, right, left), each of
 * the game's FRAMES and each of its MULT in-between pictures, W x H bytes: 0 nothing, 1-15 a colour of the
 * sprite's own palette line, 255 the game's own pixel there (the sprite editor writes that for every pixel
 * left as the game has it, so a file holds only what was changed; it wants a picture the size of the
 * game's piece). TARGET is whose it is, a key as PSIV_SPRITEMOD_LOG lists them for whoever is
 * on screen: R and the address its art is streamed from in the ROM (the party: one address a member),
 * or A and a hash of the first tiles of its art in video memory (the townspeople: their table of
 * animations is one for all of them, so their art is what tells them apart).
 * A still is one picture and no more (FRAMES and MULT 1): B and a hash, a member standing in battle (below);
 * P or D and a party member's number, their portraits (spritemod_still); S and a story panel's number, the
 * panel (below -- its pixels say which of its two layers they are on). E and an enemy's number has a picture for
 * each of its poses (below); X, its number and a palette line, the tiles of its attack's art, 8 wide and 8 high
 * each, one under the other (fx_frame). V and the address of an animation in the ROM (the USA cartridge's), what the
 * game draws for one scene only: a picture for each of the animation's drawings, once each in the order they first
 * show, the size of the box round the pieces of them all (scene_frame). K and a party member's number, them whole at
 * an enemy, striking: a picture for each of STRIKES' drawings of them, STRIKE_W x STRIKE_H about their feet
 * (strikes_frame).
 * After the pictures a file may carry colours of its own (the workshop's colour wheel; spritemod.h): "COLOURS N\n",
 * N records of six bytes -- red, green, blue; the game's colour it goes by (its anchor, as the pictures count
 * colours); that colour's word as the game had it when the file was made, high byte first -- then the pictures again
 * with only those pixels: 32 + the colour's number where one is, anything else elsewhere. The pictures before have
 * the game's colour nearest it in its place, so a port that reads no further (0.8.0-beta) shows that. */
typedef struct {
    int w, h, frames, mult, res, ticks, rest, ncols;
    char kind;
    uint32_t target, drawn;
    uint8_t *px, *fine, *cells, *pxc, *fcells, *owncell;
    uint8_t *whole[2], *small[2];                     /* (K, made when first shown: as they are, and turned over) */
    SpritemodColour *cols;
} Art;
/* (px: the pictures at the game's size, in the game's colours, for its sprite drawing; fine: as the file has them,
 * res pixels to each of the game's and with its own colours in (32 + i), for spritemod_draw -- NULL where res is 1
 * and it has none; cells: an enemy's, cut into cells of 64 pixels; drawn: an enemy's, a bit for each pose with a
 * pixel of the file's own in it. With colours of its own (ncols of them, cols): pxc, a portrait's pictures at the
 * game's size with them in, where res is more than 1 (at res 1 that is fine); fcells, an enemy's cells with them in;
 * owncell, for pictures of whole cells, 1 for each cell with one of them in it) */
static Art arts[MAX_FILES];
static int narts;

/* A cell's finer picture, for spritemod_draw: where it starts in the file's own picture, how many of its
 * pixels go to each of the game's, that picture's row length, and the palette lines the cell is drawn in --
 * the layer in front (colours 1-15) and, for a panel, the one behind (17-31); the file's own colours, and own,
 * whether the cell has one of them in it (at res 1 that is all a cell is kept for); behind, that the picture is
 * plane B's alone, so what plane A shows there (the opening's narration) stays over it. */
typedef struct { const uint8_t *px; const SpritemodColour *cols; int res, stride, own, behind; uint8_t attr, attr_back; } FineCell;
static FineCell fine_cells[32 * 64];
static int fine_cells_any;

/* keep a cell's finer picture (a still's: its one picture), if the file has one, or colours of its own in it */
static void fine_cell(int at, const Art *a, int cx, int cy, uint8_t attr, uint8_t attr_back) {
    int own = a->owncell && a->owncell[cy * (a->w / 8) + cx];
    if (!a->fine || (a->res < 2 && !own)) return;
    int stride = a->w * a->res;
    fine_cells[at].px = a->fine + (size_t)(cy * 8 * a->res) * (size_t)stride + (size_t)(cx * 8 * a->res);
    fine_cells[at].cols = a->cols;
    fine_cells[at].res = a->res;
    fine_cells[at].stride = stride;
    fine_cells[at].own = own;
    fine_cells[at].attr = attr;
    fine_cells[at].attr_back = attr_back;
    fine_cells_any = 1;
}

/* An own colour follows the game's colour it goes by: where that is darker than it was, by the share of each of
 * its red, green and blue it has lost; where lighter, by the share of the way to white it has gone. A part the
 * anchor has none of goes as the others go darker, so a colour by a blue one still fades to black. */
uint32_t spritemod_colour_now(const SpritemodColour *c, uint32_t now) {
    if ((now & 0xFFFFFFu) == (c->was & 0xFFFFFFu)) return 0xFF000000u | (uint32_t)c->r << 16 | (uint32_t)c->g << 8 | c->b;
    int mine[3] = {c->r, c->g, c->b}, was[3], is[3], had = 0, kept = 0;
    for (int k = 0; k < 3; k++) {
        was[k] = (int)(c->was >> (16 - 8 * k) & 255);
        is[k] = (int)(now >> (16 - 8 * k) & 255);
        if (was[k] && is[k] <= was[k]) { had += was[k]; kept += is[k]; }
    }
    uint32_t out = 0xFF000000u;
    for (int k = 0; k < 3; k++) {
        int v = mine[k];
        if (is[k] > was[k]) v += (255 - v) * (is[k] - was[k]) / (255 - was[k]);
        else if (was[k]) v = v * is[k] / was[k];
        else if (had) v = v * kept / had;
        out |= (uint32_t)v << (16 - 8 * k);
    }
    return out;
}

/* own colour c (32 and up) of cols as it shows now: its anchor as the palette lines the piece is drawn in have it
 * (line: the line's first colour, 0, 16, 32 or 48; line_back, a panel's back layer's) */
static uint32_t own_colour(const SpritemodColour *cols, int c, int line, int line_back) {
    const SpritemodColour *k = &cols[c - 32];
    int a = k->anchor;
    uint32_t now = a >= 1 && a <= 15 ? vdp_color(line | a) : a >= 17 && a <= 31 ? vdp_color(line_back | (a - 16)) : k->was;
    return spritemod_colour_now(k, now);
}

/* the colour most of a res x res block of a finer picture has (rows of `row`); with none, the game's own (255) if
 * any of it is that, else nothing */
static uint8_t block_colour(const uint8_t *src, int res, size_t row) {
    uint8_t seen[16];
    int count[16], kinds = 0, best = -1, own = 0;
    for (int j = 0; j < res; j++)
        for (int i = 0; i < res; i++) {
            uint8_t v = src[(size_t)j * row + (size_t)i];
            if (v == 0xFF) { own = 1; continue; }
            if (!v || v == 16) continue;
            int k = 0;
            while (k < kinds && seen[k] != v) k++;
            if (k == kinds) { if (kinds == 16) continue; seen[kinds] = v; count[kinds++] = 0; }
            if (++count[k] > (best < 0 ? 0 : count[best])) best = k;
        }
    return best >= 0 ? seen[best] : own ? 0xFF : 0;
}

static VdpSpriteArt slots[80];
static struct { const uint8_t *px; const SpritemodColour *cols; int res; } fine_slots[80];   /* a piece's finer picture (or one with colours of its own) */
static SpritemodFigure figures[80];   /* one of the party at an enemy, by the sprite: px NULL where it is not of one */
static int figures_n;                 /* this frame has some */
static int fine_any;
static int depth_drew;                /* ... and depth.c is drawing the frame: the party's finer cells too, through its camera */
static int own_taken;                 /* this frame's own colours were taken to be drawn elsewhere (spritemod_own_take) */
static struct { int x, y, still; } was[OBJ_COUNT];
static int logging = -1;
static int want_stances;             /* learn the party's battle blocks with no mod loaded (spritemod_stance) */
static int want_film;                /* keep what each enemy shows, with no mod loaded (spritemod_enemy_now) */
static struct { int id, col, row, pose, strange, ncells, lo, alo, ntiles, natt, npool; int32_t cells[SPRITEMOD_CELLS_MAX]; } film_now[4];   /* (the four enemies) */
static unsigned generation;
static unsigned ticks_gone;                          /* the game's frames gone by: the clock a still's frames play to */

static int still_kind(char k) { return k == 'B' || k == 'P' || k == 'D' || k == 'E' || k == 'S' || k == 'X' || k == 'V' || k == 'K'; }

/* The party's drawings at an enemy, by member: where each is in the ROM (the USA cartridge's), in the order a file has
 * them. The picture they are drawn on is the same for all: STRIKE_W x STRIKE_H, the game's place for them (between
 * their feet) at STRIKE_X, STRIKE_Y in it. */
#define STRIKE_W 96
#define STRIKE_H 80
#define STRIKE_X 48
#define STRIKE_Y 74
#define STRIKES_MAX 16
static const struct { int who, n; uint32_t at[STRIKES_MAX]; } STRIKES[] = {
    /* Chaz: the sword raised, over the head, after the blow; a dagger drawn back, held up, thrust out; Earth: raised,
     * into the ground */
    {0, 8, {0x25F7D6, 0x25F7F4, 0x25F812, 0x25F830, 0x25F848, 0x25F860, 0x25F87E, 0x25F8A2}},
    {2, 3, {0x25F8E2, 0x25F8FA, 0x25F918}},                                        /* Hahn: a dagger, the same three */
    {3, 5, {0x25F976, 0x25F98E, 0x25F9A6, 0x25F9D0, 0x25F9FA}},                    /* Rune: the staff; his cape after it */
    /* Gryz: the axe raised, over the head, after the blow and his cloak settling; then a dagger, the same */
    {4, 10, {0x25FA74, 0x25FA92, 0x25FAAA, 0x25FAD4, 0x25FAFE, 0x25FB22, 0x25FB4C, 0x25FB6A, 0x25FB94, 0x25FBBE}},
    {5, 5, {0x25FC22, 0x25FC46, 0x25FC64, 0x25FC88, 0x25FCAC}},                    /* Rika: the claw */
    {8, 3, {0x25FCF6, 0x25FD0E, 0x25FD26}},                                        /* Raja: the staff */
    {10, 3, {0x25FD78, 0x25FD90, 0x25FDAE}},                                       /* Seth: a dagger */
};
#define STRIKERS (int)(sizeof STRIKES / sizeof STRIKES[0])
static int strikes_of(uint32_t who) {
    for (int i = 0; i < STRIKERS; i++) if (STRIKES[i].who == (int)who) return STRIKES[i].n;
    return 0;
}

/* The colours of its own a file carries after its pictures (above), into a->cols and a->ncols: the pictures with
 * them in (a new buffer of n bytes, `main`'s pixel wherever none is), or NULL when it has none, or they cannot be
 * read -- the game's nearest show then, as in a port that reads no further. */
static uint8_t *own_colours(Art *a, FILE *f, const uint8_t *main, size_t n, const char *path) {
    char line[24];
    int count = 0;
    if (!fgets(line, sizeof line, f)) return NULL;                    /* (none: the file ends with its pictures) */
    if (sscanf(line, "COLOURS %d", &count) != 1 || count < 1 || count > SPRITEMOD_COLOURS_MAX || !strchr(line, '\n')) {
        fprintf(stderr, "spritemod: %s: something after the pictures that is not colours: left out\n", path);
        return NULL;
    }
    uint8_t rec[SPRITEMOD_COLOURS_MAX * 6];
    SpritemodColour *cols = malloc((size_t)count * sizeof *cols);
    uint8_t *raw = malloc(n);
    if (!cols || !raw || fread(rec, 6, (size_t)count, f) != (size_t)count || fread(raw, 1, n, f) != n) {
        fprintf(stderr, "spritemod: %s: its own colours cannot be read: the game's nearest show\n", path);
        free(cols);
        free(raw);
        return NULL;
    }
    for (int i = 0; i < count; i++) {
        const uint8_t *r = &rec[i * 6];
        unsigned w = (unsigned)(r[4] << 8 | r[5]);                     /* ----bbb-ggg-rrr-, as vdp_color reads it */
        cols[i].r = r[0];
        cols[i].g = r[1];
        cols[i].b = r[2];
        cols[i].anchor = r[3];
        cols[i].was = 0xFF000000u | ((w >> 1 & 7) * 255 / 7) << 16 | ((w >> 5 & 7) * 255 / 7) << 8 | (w >> 9 & 7) * 255 / 7;
    }
    for (size_t i = 0; i < n; i++) raw[i] = raw[i] >= 32 && raw[i] < 32 + count ? raw[i] : main[i];
    a->cols = cols;
    a->ncols = count;
    return raw;
}

static int load(Art *a, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "spritemod: cannot open %s\n", path); return 0; }
    char magic[16] = {0};
    char key[16] = {0};
    int res = 1;
    memset(a, 0, sizeof *a);
    /* "PSIVSPR3" has one number more, RES: the pictures have RES pixels to each of the game's, along a side
     * (1, 2 or 4), so each is (W RES) x (H RES). "PSIVSPR2" is RES 1. */
    int ok = fgets(magic, sizeof magic, f) != NULL;
    /* "PSIVSPR4" (a still with frames) has two more after the key, TICKS and REST: each frame shows for TICKS
     * of the game's frames, and the first for REST if that is longer (a blink: a long rest, then the rest of the
     * frames quickly). */
    if (ok && !strncmp(magic, "PSIVSPR4", 8))
        ok = fscanf(f, "%d %d %d %d %d %15s %d %d", &a->w, &a->h, &a->frames, &a->mult, &res, key, &a->ticks, &a->rest) == 8
             && (key[0] == 'P' || key[0] == 'D') && a->ticks >= 1 && a->ticks <= 600 && a->rest >= 0 && a->rest <= 3600;
    else if (ok && !strncmp(magic, "PSIVSPR3", 8))
        ok = fscanf(f, "%d %d %d %d %d %15s", &a->w, &a->h, &a->frames, &a->mult, &res, key) == 6;
    else if (ok && !strncmp(magic, "PSIVSPR2", 8))
        ok = fscanf(f, "%d %d %d %d %15s", &a->w, &a->h, &a->frames, &a->mult, key) == 5;
    else ok = 0;
    ok = ok && fgetc(f) == '\n' && (key[0] == 'R' || key[0] == 'A' || still_kind(key[0]))
          && a->w > 0 && a->w <= (key[0] == 'E' || key[0] == 'S' ? 512 : 96)
          && a->h > 0 && a->h <= (key[0] == 'E' || key[0] == 'S' ? 224 : key[0] == 'X' ? 8192 : 96)
          && a->frames > 0 && a->frames <= (key[0] == 'E' ? ENEMYART_POSES : key[0] == 'K' ? STRIKES_MAX : 8)
          && a->mult > 0 && a->mult <= 8 && (res == 1 || res == 2 || res == 4);
    if (ok && key[0] == 'P') ok = a->w == 80 && a->h == 80 && a->mult == 1;
    if (ok && key[0] == 'D') ok = a->w == 48 && a->h == 48 && a->mult == 1;
    /* (standing in battle: the block is plane A's cells, which are drawn at the game's own pixels) */
    if (ok && key[0] == 'B') ok = a->w == 48 && a->h == 48 && a->frames == 1 && a->mult == 1;
    /* (a story panel: cells too, and whole cells. Its size is held against the ROM's where it is drawn) */
    if (ok && key[0] == 'S') ok = !(a->w & 7) && !(a->h & 7) && a->frames == 1 && a->mult == 1;
    /* (an enemy: at the game's pixels. Its size and poses are held against the ROM's where it is drawn: the mods
     * may be read before the ROM is) */
    if (ok && key[0] == 'E') ok = !(a->w & 7) && !(a->h & 7) && a->mult == 1 && res == 1;
    if (ok && key[0] == 'V') ok = !(a->w & 7) && !(a->h & 7) && a->mult == 1;   /* (held against the ROM's where it is drawn) */
    if (ok && key[0] == 'K') ok = a->w == STRIKE_W && a->h == STRIKE_H && a->mult == 1 && a->frames == strikes_of((uint32_t)strtoul(key + 1, NULL, 16));
    if (ok && key[0] == 'X') ok = a->w == 8 && !(a->h & 7) && a->frames == 1 && a->mult == 1 && res == 1;
    if (ok) {
        size_t pics = (still_kind(key[0]) ? 1u : 4u) * (size_t)a->frames * (size_t)a->mult, small = (size_t)a->w * (size_t)a->h;
        size_t big = small * (size_t)res * (size_t)res;
        uint8_t *fine = malloc(pics * big), *raw = NULL;
        ok = fine && fread(fine, 1, pics * big, f) == pics * big;
        for (size_t i = 0; ok && i < pics * big; i++)      /* (32-254 are no colour of the game's: as its low bits say) */
            if (fine[i] >= 32 && fine[i] != 0xFF) fine[i] &= 31;
        if (ok) raw = own_colours(a, f, fine, pics * big, path);   /* its own colours, if it has some */
        if (ok && res > 1) {
            /* Finer pictures: the game's sprite drawing carries them at its own size, a block of RES x RES
             * as one pixel -- the colour most of what is drawn in it has; with nothing drawn, the game's own
             * if any of it is the game's own; nothing only if all of it is nothing. So the game's pixel is
             * the sprite's wherever the fine picture has anything, and spritemod_draw puts the detail back. */
            a->px = malloc(pics * small);
            ok = a->px != NULL;
            if (ok && raw && (key[0] == 'P' || key[0] == 'D')) ok = (a->pxc = malloc(pics * small)) != NULL;
            size_t row = (size_t)a->w * (size_t)res;
            for (size_t p = 0; ok && p < pics; p++)
                for (int y = 0; y < a->h; y++)
                    for (int x = 0; x < a->w; x++) {
                        size_t at = p * big + (size_t)(y * res) * row + (size_t)(x * res);
                        a->px[p * small + (size_t)(y * a->w + x)] = block_colour(fine + at, res, row);
                        if (a->pxc) a->pxc[p * small + (size_t)(y * a->w + x)] = block_colour(raw + at, res, row);   /* (a portrait's, with its own colours) */
                    }
            if (raw) { free(fine); fine = raw; raw = NULL; }  /* (the detail as the file has it, its own colours in) */
            a->fine = fine;
            a->res = res;
        } else { a->px = fine; a->fine = raw; a->res = 1; }   /* (at the game's size the file's picture is kept for its own colours) */
        if (ok && key[0] == 'E') {
            size_t cw = (size_t)a->w / 8, cells = cw * ((size_t)a->h / 8);
            a->cells = malloc(pics * cells * 64 * 2);    /* (the second half: as they flash when struck) */
            ok = a->cells != NULL;
            for (size_t q = 0; ok && q < pics; q++)
                for (size_t i = 0; i < cells; i++)
                    for (size_t y = 0; y < 8; y++)
                        memcpy(&a->cells[(q * cells + i) * 64 + y * 8], &a->px[q * small + (i / cw * 8 + y) * (size_t)a->w + i % cw * 8], 8);
            for (size_t i = 0; ok && i < pics * cells * 64; i++) {
                uint8_t v = a->cells[i];
                a->cells[pics * cells * 64 + i] = v == 0xFF || v == 0 || v == 2 ? v : 1;
                if (v != 0xFF) a->drawn |= 1u << (i / (cells * 64));
            }
            if (ok && a->ncols) {                         /* the same with its own colours in (none as it flashes, struck) */
                a->fcells = malloc(pics * cells * 64);
                ok = a->fcells != NULL;
                for (size_t q = 0; ok && q < pics; q++)
                    for (size_t i = 0; i < cells; i++)
                        for (size_t y = 0; y < 8; y++)
                            memcpy(&a->fcells[(q * cells + i) * 64 + y * 8], &a->fine[q * small + (i / cw * 8 + y) * (size_t)a->w + i % cw * 8], 8);
            }
        }
        if (ok && a->ncols && !(a->w & 7) && !(a->h & 7)) {   /* a picture of whole cells: which have its own colours in */
            size_t cw = (size_t)a->w / 8, cells = cw * ((size_t)a->h / 8), row = (size_t)a->w * (size_t)a->res, side = 8 * (size_t)a->res;
            a->owncell = calloc(pics * cells, 1);
            ok = a->owncell != NULL;
            for (size_t p = 0; ok && p < pics; p++)
                for (size_t i = 0; i < big; i++) {
                    uint8_t v = a->fine[p * big + i];
                    if (v >= 32 && v != 0xFF) a->owncell[p * cells + i / row / side * cw + i % row / side] = 1;
                }
        }
    }
    fclose(f);
    if (!ok) {
        fprintf(stderr, "spritemod: %s is not a sprite file of this port\n", path);
        free(a->px);
        free(a->fine);
        free(a->cells);
        free(a->pxc);
        free(a->fcells);
        free(a->owncell);
        free(a->cols);
        memset(a, 0, sizeof *a);
        return 0;
    }
    a->kind = key[0];
    a->target = (uint32_t)strtoul(key + 1, NULL, 16);
    fprintf(stderr, "spritemod: %s: for %c%X, %d x %d, %d frames a facing, each drawn %d times over", path,
            a->kind, (unsigned)a->target, a->w, a->h, a->frames, a->mult);
    if (a->ncols) fprintf(stderr, ", %d colour%s of its own", a->ncols, a->ncols == 1 ? "" : "s");
    fputc('\n', stderr);
    return 1;
}

int spritemod_set_file(const char *paths) {
    for (int i = 0; i < narts; i++) {
        free(arts[i].px); free(arts[i].fine); free(arts[i].cells);
        free(arts[i].pxc); free(arts[i].fcells); free(arts[i].owncell); free(arts[i].cols);
        for (int k = 0; k < 2; k++) { free(arts[i].whole[k]); free(arts[i].small[k]); arts[i].whole[k] = arts[i].small[k] = NULL; }
    }
    figures_n = 0;
    vdp_plane_a_art = NULL;
    vdp_tile_art = NULL;
    narts = 0;
    generation++;
    vdp_sprite_art = NULL;
    memset(was, 0, sizeof was);
    if (!paths || !*paths) return 0;
    static char buf[SPRITEMOD_LIST];
    snprintf(buf, sizeof buf, "%s", paths);
    for (char *p = buf; p && *p && narts < MAX_FILES;) {       /* several files: a ; between them */
        char *end = strchr(p, ';');
        if (end) *end = 0;
        if (*p && load(&arts[narts], p)) narts++;
        p = end ? end + 1 : NULL;
    }
    return narts;
}

unsigned spritemod_generation(void) { return generation; }

static const Art *still_art(char kind, int who) {
    for (int i = 0; i < narts; i++)
        if (arts[i].kind == kind && (int)arts[i].target == who && arts[i].px) return &arts[i];
    return NULL;
}

const uint8_t *spritemod_still(char kind, int who, int frame, int *res, const uint8_t **fine) {
    const Art *a = still_art(kind, who);
    if (res) *res = 1;
    if (fine) *fine = NULL;
    if (!a || frame < 0 || frame >= a->frames) return NULL;
    size_t small = (size_t)a->w * (size_t)a->h;
    if (res) *res = a->res;
    if (fine && a->fine) *fine = a->fine + (size_t)frame * small * (size_t)a->res * (size_t)a->res;
    return a->px + (size_t)frame * small;
}

int spritemod_still_frames(char kind, int who) {
    const Art *a = still_art(kind, who);
    return a ? a->frames : 0;
}

const SpritemodColour *spritemod_still_colours(char kind, int who, int *count) {
    const Art *a = still_art(kind, who);
    if (count) *count = a ? a->ncols : 0;
    return a && a->ncols ? a->cols : NULL;
}

const uint8_t *spritemod_still_coloured(char kind, int who, int frame) {
    const Art *a = still_art(kind, who);
    if (!a || !a->ncols || frame < 0 || frame >= a->frames) return NULL;
    const uint8_t *p = a->res > 1 ? a->pxc : a->fine;
    return p ? p + (size_t)frame * (size_t)a->w * (size_t)a->h : NULL;
}

/* frame 0 for `rest` of the game's frames (or `ticks`, if that is longer), then each of the others for `ticks`,
 * round and round; each member a little out of step with the others, so they do not all blink together */
int spritemod_still_now(char kind, int who) {
    const Art *a = still_art(kind, who);
    if (!a || a->frames < 2) return 0;
    unsigned each = a->ticks > 0 ? (unsigned)a->ticks : 6u, first = (unsigned)a->rest > each ? (unsigned)a->rest : each;
    unsigned t = (ticks_gone + (unsigned)who * 37u) % (first + (unsigned)(a->frames - 1) * each);
    return t < first ? 0 : 1 + (int)((t - first) / each);
}

/* ---- the story's panels (the manga illustrations of its cutscenes). The game decompresses a panel's art into
 * video memory and writes its cells to plane A (the layer in front) and plane B (the one behind), at
 * Panel_X_Pos, Panel_Y_Pos; Panel_Index says which panel it is and Panel_Num how many are up, since they stack.
 * A file for one (S and its number in hex) holds a picture of the same size: 0 nothing, 1-15 a colour of the
 * front layer's palette line, 17-31 one of the back layer's, 255 the game's own pixel. It is put back as cell
 * art on both planes -- plane A where the picture is a front colour, plane B where it is a back one -- in the
 * cells that still show the panel's own tiles: another panel, or a speaker's portrait, may stand over part of it. (romart.c reads the same panels out of the ROM for the port's
 * own pages; tools/sprites draws them from the ROM the same way.) */
#define PANEL_INDEX   0xED00u          /* the newest panel's number */
#define PANEL_NUM     0xED02u          /* how many are up */
#define PANEL_DEST    0xED10u          /* its record, as Panel_Create copies it: the tile its art went to */
#define PANEL_ART     0xED12u          /* and that art's address: it says how many tiles it has */
#define PANEL_COLS    0xED16u
#define PANEL_ROWS    0xED17u
#define PANEL_X       0xED18u
#define PANEL_Y       0xED19u
#define PANELS_UP     8                /* panels at once: more than the game ever puts up */
#define PANEL_CELLS   (32 * 64)

static struct { int index, x, y, cols, rows; unsigned dest, tiles; } panels[PANELS_UP];
static int panels_n, said_panel = -1;
static VdpCellArt panel_a[PANEL_CELLS], panel_b[PANEL_CELLS];
static uint8_t panel_px_a[PANEL_CELLS][64], panel_px_b[PANEL_CELLS][64];

/* What an earlier picture left in these goes first, or it would show through a later one */
static void panels_clear(void) {
    memset(panel_a, 0, sizeof panel_a);
    memset(panel_b, 0, sizeof panel_b);
}

/* The picture a new game sets out on: Alys and Chaz over the valley, "AW 2284 ...". It is no panel: the event
 * itself writes it to plane B, 40 x 16 cells from row 5, all in one palette line, and the narration to plane A
 * over it (Event_GameStart). So its file is S200, a number past the panels' (they end at 1BF), 320 x 128 in the
 * colours 1-15. It is told by its cells, a hash of them, so it is found in any cartridge that has it as it is. */
#define OPENING_ART   0x200u
#define OPENING_COLS  40
#define OPENING_ROWS  16
#define OPENING_ROW   5
#define OPENING_CELL  0x2010u          /* its first cell, a plain one: most frames are told by it alone */
#define OPENING_HASH  0x9E949C35u

static int opening_frame(void) {
    static int said;
    const Art *a = NULL;
    for (int k = 0; k < narts && !a; k++)
        if (arts[k].kind == 'S' && arts[k].target == OPENING_ART && arts[k].w == OPENING_COLS * 8 && arts[k].h == OPENING_ROWS * 8) a = &arts[k];
    if (!a || vdp_plane_entry(1, 0, OPENING_ROW * 8) != OPENING_CELL) return 0;
    uint32_t hash = 0x811C9DC5u;
    for (int cy = 0; cy < OPENING_ROWS; cy++)
        for (int cx = 0; cx < OPENING_COLS; cx++) {
            uint16_t e = vdp_plane_entry(1, cx * 8, (OPENING_ROW + cy) * 8);
            hash = (hash ^ (e >> 8)) * 0x01000193u;
            hash = (hash ^ (e & 0xFF)) * 0x01000193u;
        }
    if (hash != OPENING_HASH) return 0;
    panels_clear();
    for (int cy = 0; cy < OPENING_ROWS; cy++)
        for (int cx = 0; cx < OPENING_COLS; cx++) {
            int at = (OPENING_ROW + cy) * 64 + cx;
            for (int p = 0; p < 64; p++) {
                uint8_t v = a->px[(size_t)(cy * 8 + p / 8) * (size_t)a->w + (size_t)(cx * 8 + p % 8)];
                panel_px_b[at][p] = v == 0xFF ? 0xFF : (uint8_t)(v & 15);
            }
            panel_b[at].px = panel_px_b[at];
            panel_b[at].attr = (uint8_t)((OPENING_CELL >> 13 & 3) << 4);
            fine_cell(at, a, cx, cy, panel_b[at].attr, panel_b[at].attr);
            fine_cells[at].behind = 1;
        }
    vdp_plane_b_art = panel_b;
    if (logging && !said) { said = 1; fprintf(stderr, "spritemod: the opening's picture: replaced\n"); }
    return 1;
}

/* is tile t, in the cell at column c, row r, panel i's? (not one of a later panel's, should their art overlap) */
static int panel_owns(int i, unsigned t, int c, int r) {
    if (t < panels[i].dest || t >= panels[i].dest + panels[i].tiles) return 0;
    for (int j = i + 1; j < panels_n && j < PANELS_UP; j++)
        if (panels[j].index >= 0 && c >= panels[j].x && c < panels[j].x + panels[j].cols && r >= panels[j].y &&
            r < panels[j].y + panels[j].rows && t >= panels[j].dest && t < panels[j].dest + panels[j].tiles) return 0;
    return 1;
}

static void panels_frame(void) {
    if (opening_frame()) return;
    int num = (int)r8(PANEL_NUM);
    if (num < 0 || num > PANELS_UP) num = 0;
    if (num < panels_n) panels_n = num;                        /* some taken down */
    if (num > panels_n) {                                      /* a new one: the record is the newest's */
        for (int i = panels_n; i < num && i < PANELS_UP; i++) panels[i].index = -1;   /* not seen being made */
        if (num - 1 < PANELS_UP) {
            panels[num - 1].index = (int)r16(PANEL_INDEX);
            panels[num - 1].dest = r16(PANEL_DEST);
            panels[num - 1].cols = (int)r8(PANEL_COLS);
            panels[num - 1].rows = (int)r8(PANEL_ROWS);
            uint32_t art = r32(PANEL_ART);
            panels[num - 1].tiles = (rom8(art) << 8 | rom8(art + 1)) & 0x7FFFu;   /* (Nemesis: its first word) */
            panels[num - 1].x = (int)r8(PANEL_X);
            panels[num - 1].y = (int)r8(PANEL_Y);
            if (logging)
                fprintf(stderr, "spritemod: panel %02X is up: %d x %d cells at column %d row %d, art at %03X\n",
                        (unsigned)panels[num - 1].index, panels[num - 1].cols, panels[num - 1].rows,
                        panels[num - 1].x, panels[num - 1].y, panels[num - 1].dest);
        }
        panels_n = num;
    }
    if (!panels_n || !narts) return;
    int drew = 0;
    for (int i = 0; i < panels_n && i < PANELS_UP; i++) {
        if (panels[i].index < 0) continue;
        int cols = panels[i].cols, rows = panels[i].rows;
        if (cols < 1 || rows < 1 || cols > 40 || rows > 28) continue;
        const Art *a = NULL;
        for (int k = 0; k < narts && !a; k++)
            if (arts[k].kind == 'S' && arts[k].target == (uint32_t)panels[i].index &&
                arts[k].w == cols * 8 && arts[k].h == rows * 8) a = &arts[k];
        if (!a) continue;
        for (int cy = 0; cy < rows; cy++)
            for (int cx = 0; cx < cols; cx++) {
                int r = panels[i].y + cy, c = panels[i].x + cx;
                if (r < 0 || r >= 32 || c < 0 || c >= 64) continue;
                int at = r * 64 + c;
                uint16_t ea = vdp_plane_entry(0, c * 8, r * 8), eb = vdp_plane_entry(1, c * 8, r * 8);
                if (!panel_owns(i, ea & 0x7FFu, c, r)) continue;       /* something else stands here now */
                int back_too = panel_owns(i, eb & 0x7FFu, c, r);       /* (95 of the panels have no layer behind) */
                if (!drew) panels_clear();
                for (int p = 0; p < 64; p++) {
                    uint8_t v = a->px[(size_t)(cy * 8 + p / 8) * (size_t)a->w + (size_t)(cx * 8 + p % 8)];
                    panel_px_a[at][p] = v == 0xFF ? 0xFF : v < 16 ? v : 0;
                    panel_px_b[at][p] = v == 0xFF ? 0xFF : v < 16 ? (uint8_t)(v || !back_too ? 0xFF : 0) : (uint8_t)(v - 16);
                }
                panel_a[at].px = panel_px_a[at];
                panel_a[at].attr = (uint8_t)((ea >> 13 & 3) << 4 | (ea & 0x8000 ? 0x80 : 0));
                panel_b[at].px = panel_px_b[at];
                panel_b[at].attr = (uint8_t)((eb >> 13 & 3) << 4 | (eb & 0x8000 ? 0x80 : 0));
                fine_cell(at, a, cx, cy, panel_a[at].attr, panel_b[at].attr);
                drew = 1;
            }
        if (logging && said_panel != panels[i].index) {
            said_panel = panels[i].index;
            fprintf(stderr, "spritemod: panel %02X: replaced\n", (unsigned)panels[i].index);
        }
    }
    if (drew) { vdp_plane_a_art = panel_a; vdp_plane_b_art = panel_b; }
}

/* ---- battles: the party standing
 * At rest a member is no sprite: the game draws them as cells of plane A, a block of 6 x 6 (rows 15-20), from a
 * handful of tiles reused and mirrored; and with the modern battle menus the port redraws them from a kept copy
 * of those tiles (battleui.c: vdp_plane_a_override, vdp_plane_a_flags, vdp_tile_shadow). So their picture is
 * replaced by cell. For each member the standing layout is learned when the whole block shows (which tile and
 * which way round in each of the 36 cells), with a key: a hash of the 48 x 48 picture the block makes. A file
 * for that key (B...) gives another 48 x 48 picture; it goes wherever cells still show that layout from those
 * tiles. When the game puts an attack's frames into the tiles, the hash of the tiles no longer matches and the
 * game's own show. */
#define FIGHTERS 0x4400                /* $40 each, the party's five first: +0 in use, +$C x + 128, +$E their art in video memory */
#define B_ROW0   15
#define B_CELLS  36
#define B_TILES_MAX 0x30               /* the run of tiles a block can be built from */
typedef struct {
    int base, tiles;                   /* their first tile, and how many the layout uses */
    uint16_t cell[B_CELLS];            /* the layout: each cell's tile less the base, with its flip bits */
    uint8_t attr;
    uint32_t key, set;                 /* the picture's hash; the hash of the tiles' bytes it was made from */
    const Art *art;
    int home, kept;                    /* the column their block is at (or was), -1; vdp_tile_shadow has these tiles */
    int who;                           /* the member standing there (0 Chaz .. 10 Seth), -1 unknown */
    uint8_t pic[48 * 48];              /* the picture the block makes, as it was learned */
    uint8_t bytes[B_TILES_MAX * 32];   /* and the tiles it was made from */
} Stance;
static Stance stance[5];
static VdpCellArt cell_art[32 * 64];
static uint8_t cell_px[5][B_CELLS][64];

/* a cell of plane A as it will be drawn: its entry, and the video memory its tile is read from */
static uint16_t cell_now(int r, int c, const uint8_t **src) {
    int i = (r & 31) * 64 + (c & 63);
    uint32_t nt = (uint32_t)(vdp.reg[2] & 0x38) << 10, a = (nt + (uint32_t)i * 2u) & 0xFFFF;
    uint16_t e = (uint16_t)(vdp.vram[a] << 8 | vdp.vram[a + 1]);
    *src = vdp.vram;
    if (vdp_plane_a_override && vdp_plane_a_override[i] != 0xFFFF) {
        e = vdp_plane_a_override[i];
        if (vdp_plane_a_flags && (vdp_plane_a_flags[i] & 2) && vdp_tile_shadow) *src = vdp_tile_shadow;
    }
    return e;
}
static uint32_t bytes_hash(const uint8_t *p, int n) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

/* ---- battles: the enemies
 * An enemy is a block of plane A's cells over its own tiles (enemyart.h). Where the block shows, each cell is looked
 * up by what its tile holds now: the pose whose whole block that is, else, the pieces being out of step with each
 * other, the first pose with that cell (or that cell as it flashes, struck). An acting pose is its own only where its
 * part moves (the rest of its cells are a standing pose's), so a whole block is only ever a standing pose. If any tile
 * holds something else (a death, or an acting pose the file has no picture for: one it leaves all the game's own, or a
 * file made before those were known, with the standing poses only) the game's own picture shows, all of it, so a
 * redraw and the game's are never mixed. */
#define ENEMY_FIRST 5                  /* the fighters: five of the party, then up to four enemies */
#define ENEMY_LAST  8

static int enemy_cell_is(const EnemyArt *e, int i, int lo, uint16_t w) {
    return (w & 0x7FF) == (unsigned)((e->map[i] & 0x7FF) + lo) && (w & 0x1800) == (e->map[i] & 0x1800);
}

/* the extra art a move with others points cells of an enemy's block at, where an X file has it too; or NULL */
static const EnemyArtMore *body_art(const EnemyArt *e) {
    for (int i = 0; e && narts && i < e->nmore; i++) if (e->more[i].place == ENEMYART_BODY) return &e->more[i];
    return NULL;
}
static int body_cells(int K, int id, const EnemyArt *e, int lo, int row, int col);

static int enemies_frame(void) {
    static int last[ENEMY_LAST + 1][4];                  /* (for the log: what was said of each) */
    int any = 0;
    for (int k = ENEMY_FIRST; k <= ENEMY_LAST; k++) {
        unsigned f = FIGHTERS + (unsigned)k * 0x40;
        int id = r16(f) ? (int)r16(f + 0x12) : -1, lo = (int)(r16(f + 0x0E) >> 5);
        const EnemyArt *e = enemyart(id);
        const Art *a = NULL;
        for (int i = 0; i < narts && !a; i++)
            if (arts[i].kind == 'E' && (int)arts[i].target == id && arts[i].cells && e && arts[i].w == e->w * 8 && arts[i].h == e->h * 8 &&
                (arts[i].frames == e->poses || arts[i].frames == e->idle)) a = &arts[i];
        film_now[k - ENEMY_FIRST].id = -1;
        if (!e || (!a && !logging && !want_film && !body_art(e))) { last[k][0] = -1; continue; }
        int cells = e->w * e->h, n = 0, col = ((int)r16(f + 0x0C) - 128) / 8 - e->w / 2, row = 15 - e->h;
        const uint8_t *src;
        for (int i = 0; i < cells; i++) n += enemy_cell_is(e, i, lo, cell_now(row + i / e->w, col + i % e->w, &src));
        if (n < cells / 4 && a) {                        /* not where it stands at rest: wherever most of it shows */
            int most = n;
            for (int r = 0; r < 32; r++)
                for (int c = 0; c < 64; c++) {
                    int m = 0;
                    for (int i = 0; i < cells; i++) {
                        m += enemy_cell_is(e, i, lo, cell_now(r + i / e->w, c + i % e->w, &src));
                        if (i == 2 * e->w && !m) break;
                    }
                    if (m > most) { most = m; row = r; col = c; }
                }
            n = most;
        }
        int strange = 0, whole = -1, have = a ? a->frames : e->poses;   /* the poses with a picture */
        static uint8_t fits[ENEMYART_POSES * 2];         /* (the poses, then the same flashing) */
        static int8_t first[1024];
        memset(fits, 1, sizeof fits);
        for (int i = 0; i < cells && n; i++) {
            uint16_t w = cell_now(row + i / e->w, col + i % e->w, &src);
            first[i] = -1;
            if (!enemy_cell_is(e, i, lo, w)) continue;
            const uint8_t *tile = &src[((uint32_t)(w & 0x7FF) * 32u) & 0xFFFF];
            for (int q = 0; q < e->poses * 2; q++) {
                int pq = q % e->poses;
                if (pq >= have || (a && pq >= e->idle && !(a->drawn >> pq & 1))) { fits[q] = 0; continue; }
                if (!memcmp(tile, e->art + ((size_t)q * (size_t)e->tiles + (size_t)(e->map[i] & 0x7FF)) * 32, 32)) {
                    if (first[i] < 0) first[i] = (int8_t)q;
                } else fits[q] = 0;
            }
            strange += first[i] < 0;
        }
        for (int q = 0; q < e->poses * 2 && whole < 0 && n; q++) if (fits[q] && q % e->poses < e->idle) whole = q;
        if (want_film) {                                 /* for the film: the attack pose the block shows whole, if one */
            int acting = -1, alo = (int)(r16(f + 0x10) >> 5);
            for (int q = 0; q < e->poses * 2 && acting < 0 && n; q++) if (fits[q] && q % e->poses >= e->idle) acting = q % e->poses;
            film_now[k - ENEMY_FIRST].id = id;
            film_now[k - ENEMY_FIRST].col = col;
            film_now[k - ENEMY_FIRST].row = row;
            film_now[k - ENEMY_FIRST].pose = n ? acting : -1;
            film_now[k - ENEMY_FIRST].strange = strange;
            film_now[k - ENEMY_FIRST].lo = lo; film_now[k - ENEMY_FIRST].alo = alo; film_now[k - ENEMY_FIRST].ntiles = e->tiles;
            film_now[k - ENEMY_FIRST].natt = e->natt; film_now[k - ENEMY_FIRST].npool = e->npool;
            film_now[k - ENEMY_FIRST].ncells = cells < SPRITEMOD_CELLS_MAX ? cells : SPRITEMOD_CELLS_MAX;
            for (int i = 0; i < film_now[k - ENEMY_FIRST].ncells; i++) {
                const uint8_t *src;
                uint16_t w = cell_now(row + i / e->w, col + i % e->w, &src);
                int q = first[i] < 0 ? -2 : first[i] % e->poses;   /* (a standing pose is 0: the pieces' own clock is not the film's) */
                int t = (int)(w & 0x7FF) - lo, ta = (int)(w & 0x7FF) - alo;   /* the tile the cell points at: in its art, or its attack's */
                int bits = (int)(w >> 11 & 0xF) << 11;              /* the entry's flips and palette line, as they are */
                int tx = t - e->tiles;                               /* the extra art sits right after its own */
                int code = !n ? -1
                    : enemy_cell_is(e, i, lo, w) ? (q < 0 ? -2 : q < e->idle ? 0 : q)
                    : t >= 0 && t < e->tiles ? (SPRITEMOD_CELL_TILE | bits | t)
                    : tx >= 0 && tx < e->nextra ? (SPRITEMOD_CELL_EXTRA | bits | tx)
                    : ta >= 0 && ta < e->natt ? (SPRITEMOD_CELL_ATT | bits | ta) : -1;
                if (code == -1 && n && e->pool) {                       /* a frame of the pieces' pool: told by content */
                    const uint8_t *bytes = &src[((uint32_t)(w & 0x7FF) * 32u) & 0xFFFF];
                    for (int p = 0; p < e->npool && code == -1; p++)
                        if (!memcmp(bytes, e->pool + (size_t)p * 32, 32)) code = SPRITEMOD_CELL_POOL | bits | p;
                }
                film_now[k - ENEMY_FIRST].cells[i] = code;
            }
        }
        if (logging && (last[k][0] != id || last[k][1] != n || last[k][2] != strange)) {
            fprintf(stderr, "spritemod: battle: enemy %d is E%02X (%d x %d cells, %d poses, %d of them acting): %d of %d cells at column %d row %d, %d of them strange, pose %d%s\n",
                    k - ENEMY_FIRST, (unsigned)id, e->w, e->h, e->poses, e->poses - e->idle, n, cells, col, row, strange, whole, a && n && !strange ? ": replaced" : "");
            last[k][0] = id; last[k][1] = n; last[k][2] = strange;
        }
        if (n) any |= body_cells(k - ENEMY_FIRST, id, e, lo, row, col);
        if (!a || !n || strange) continue;
        for (int i = 0; i < cells; i++) {
            int r = row + i / e->w, c = col + i % e->w;
            uint16_t w = cell_now(r, c, &src);
            if (first[i] < 0 || !enemy_cell_is(e, i, lo, w)) continue;
            VdpCellArt *ca = &cell_art[(r & 31) * 64 + (c & 63)];
            int q = whole >= 0 ? whole : first[i];                 /* (the file's: its poses, then the same flashing) */
            ca->px = a->cells + ((size_t)(q < e->poses ? q : a->frames + q - e->poses) * (size_t)cells + (size_t)i) * 64;
            ca->attr = (uint8_t)((w >> 13 & 3) << 4 | (w & 0x8000 ? 0x80 : 0));
            any = 1;
            if (a->fcells && a->owncell && q < e->poses && a->owncell[(size_t)q * (size_t)cells + (size_t)i]) {
                FineCell *fc = &fine_cells[(r & 31) * 64 + (c & 63)];    /* its own colours, over the game's nearest (not as it flashes) */
                fc->px = a->fcells + ((size_t)q * (size_t)cells + (size_t)i) * 64;
                fc->cols = a->cols;
                fc->res = 1;
                fc->stride = 8;
                fc->own = 1;
                fc->attr = fc->attr_back = ca->attr;
                fine_cells_any = 1;
            }
        }
    }
    return any;
}

/* ---- battles: what the enemies' attacks are drawn with
 * Sprites made of the tiles of the enemy's attack's art, in video memory from the fighter's +$10 (enemyart.h). A mod's
 * X files for that enemy (one a palette line: the workshop shows the sprites drawn in each line apart) redraw those
 * tiles: wherever a sprite is drawn from one that still holds the art as the ROM has it, its pixels are the mod's
 * (vdp_tile_art). A tile the game has loaded something else into stays its own. The files go on with the tiles of what
 * the enemy is drawn with in a move it makes with others (enemyart.h: `more`), which the game loads as the move starts. */
static const uint8_t *tile_art[2048];
static uint8_t fx_px[ENEMY_LAST - ENEMY_FIRST + 1][1024][64];
static int fx_made[ENEMY_LAST - ENEMY_FIRST + 1] = {-1, -1, -1, -1};   /* whose tiles fx_px holds: id << 8 | files, or -1 */
static int fx_mines[ENEMY_LAST - ENEMY_FIRST + 1];                     /* and the mines whose files are with them, or 0 */
static unsigned fx_gen;
/* the files' own colours on those tiles: 32 + a number of fx_cols (each file's after those of the files before it),
 * 0 where none is; fx_own, 1 for a tile with any. tile_fine and tile_cols: the same by the tile in video memory, for
 * spritemod_draw */
static uint8_t fx_fine[ENEMY_LAST - ENEMY_FIRST + 1][1024][64], fx_own[ENEMY_LAST - ENEMY_FIRST + 1][1024];
static SpritemodColour fx_cols[ENEMY_LAST - ENEMY_FIRST + 1][SPRITEMOD_COLOURS_MAX];
static const uint8_t *tile_fine[2048];
static const SpritemodColour *tile_cols[2048];
static int tile_fine_any;

/* The mines have a redraw of their own when they fly: in Detonation the game hides them and draws them as sprites, from
 * the Command Ball's copy of the attack's art they share. So their files are the ball's too, its own over them. Which
 * mines stand with it, while they do (then as it was) */
static int mines_with(int K, int id) {
    if (id != 0x2D) return 0;
    for (int k = ENEMY_FIRST; k <= ENEMY_LAST; k++) {
        unsigned f = FIGHTERS + (unsigned)k * 0x40;
        int m = r16(f) ? (int)r16(f + 0x12) : 0;
        if (m == 0x2C || m == 0x32) return m;
    }
    return fx_made[K] >> 8 == id ? fx_mines[K] : 0;
}

/* the tiles of enemy `of`'s files, onto fighter K's: a pixel is the game's own unless one of them has it */
static void fx_add(int K, int of, int n, int *files, int *ncols) {
    for (int i = 0; i < narts; i++) {
        const Art *a = &arts[i];
        if (a->kind != 'X' || (int)(a->target >> 4) != of) continue;
        /* its own colours, numbered after the files' before it (beyond the room there is: the game's nearest) */
        int base = a->ncols && a->fine && *ncols + a->ncols <= SPRITEMOD_COLOURS_MAX ? *ncols : -1;
        if (base >= 0) { memcpy(&fx_cols[K][base], a->cols, (size_t)a->ncols * sizeof *a->cols); *ncols += a->ncols; }
        for (int t = 0; t < n && t < a->h / 8; t++)
            for (int p = 0; p < 64; p++) {
                uint8_t v = a->px[t * 64 + p], c = base >= 0 ? a->fine[t * 64 + p] : 0;
                if (v == 0xFF) continue;
                fx_px[K][t][p] = v;
                fx_fine[K][t][p] = c >= 32 && c != 0xFF ? (uint8_t)(c + base) : 0;
                fx_own[K][t] |= fx_fine[K][t][p] != 0;
            }
        ++*files;
    }
}

/* fighter K's files' tiles together, made when it is another enemy than before: how many files there are */
static int fx_make(int K, int id, const EnemyArt *e) {
    int mines = mines_with(K, id);
    if (fx_gen != generation) { fx_gen = generation; for (int k = 0; k <= ENEMY_LAST - ENEMY_FIRST; k++) fx_made[k] = -1; }
    if (fx_made[K] < 0 || fx_made[K] >> 8 != id || fx_mines[K] != mines) {
        int n = e->nsheet < 1024 ? e->nsheet : 1024, files = 0, ncols = 0;
        memset(fx_px[K], 0xFF, sizeof fx_px[K]);
        memset(fx_fine[K], 0, sizeof fx_fine[K]);
        memset(fx_own[K], 0, sizeof fx_own[K]);
        if (mines) fx_add(K, mines, n, &files, &ncols);
        fx_add(K, id, n, &files, &ncols);
        fx_made[K] = id << 8 | (files > 255 ? 255 : files);
        fx_mines[K] = mines;
    }
    return fx_made[K] & 0xFF;
}

/* tile t of an enemy's sheet is what video memory has at tile vt */
static int fx_there(const EnemyArt *e, int t, int vt) { return !memcmp(&vdp.vram[(uint32_t)vt * 32u], e->att + (size_t)t * 32, 32); }

/* what a move with others draws it with is loaded: a tile of it that is not blank is there (a blank one always looks so) */
static int fx_loaded(const EnemyArt *e, const EnemyArtMore *m, int lo) {
    static const uint8_t blank[32];
    for (int t = m->at; t < m->at + m->n; t++)
        if (memcmp(e->att + (size_t)t * 32, blank, 32) && fx_there(e, t, enemyart_place(e, t, lo))) return 1;
    return 0;
}

static void fx_frame(void) {
    int any = 0;
    for (int t = 0; t < 2048; t++) { tile_art[t] = NULL; tile_fine[t] = NULL; }
    tile_fine_any = 0;
    for (int k = ENEMY_FIRST; k <= ENEMY_LAST; k++) {
        unsigned f = FIGHTERS + (unsigned)k * 0x40;
        int K = k - ENEMY_FIRST, id = r16(f) ? (int)r16(f + 0x12) : -1;
        const EnemyArt *e = id >= 0 ? enemyart(id) : NULL;
        if (!e || !e->natt || !fx_make(K, id, e)) continue;
        int n = e->nsheet < 1024 ? e->nsheet : 1024, lo = (int)(r16(f + 0x10) >> 5), set = 0, more = 0, here = 1;
        for (int t = 0; t < n; t++) {
            if (more < e->nmore && t == e->more[more].at) {              /* from here on, what a move with others loads */
                here = e->more[more].place != ENEMYART_BODY && fx_loaded(e, &e->more[more], lo);
                more++;
            }
            int vt = here ? enemyart_place(e, t, lo) : -1;
            if (vt < 0 || !fx_there(e, t, vt)) continue;                 /* holds something else now */
            tile_art[vt] = fx_px[K][t];
            if (fx_own[K][t]) { tile_fine[vt] = fx_fine[K][t]; tile_cols[vt] = fx_cols[K]; tile_fine_any = 1; }
            set++;
        }
        any |= set > 0;
        static int said[ENEMY_LAST - ENEMY_FIRST + 1] = {-1, -1, -1, -1};
        if (logging && set != said[K]) {
            fprintf(stderr, "spritemod: battle: enemy %d is E%02X: %d of the %d tiles of its attack's art redrawn\n", K, (unsigned)id, set, n);
            said[K] = set;
        }
    }
    if (any) vdp_tile_art = tile_art;
}

/* The cells of an enemy's block that a move with others points at its extra art, as its X files have those tiles: the
 * C-Ray Tube standing open for Charge Cannon. (The rest of the block is blank then; its sides are sprites.) */
static int body_cells(int K, int id, const EnemyArt *e, int lo, int row, int col) {
    static uint8_t px[ENEMY_LAST - ENEMY_FIRST + 1][128][64], fine[ENEMY_LAST - ENEMY_FIRST + 1][128][64];
    const EnemyArtMore *m = body_art(e);
    int used = 0;
    if (!m || !fx_make(K, id, e)) return 0;
    for (int i = 0; i < e->w * e->h && used < 128; i++) {
        const uint8_t *src;
        int r = row + i / e->w, c = col + i % e->w;
        uint16_t w = cell_now(r, c, &src);
        int x = (int)(w & 0x7FF) - lo - e->tiles, t = m->at + x;
        if (x < 0 || x >= m->n || t >= 1024 || memcmp(&src[((uint32_t)(w & 0x7FF) * 32u) & 0xFFFF], e->att + (size_t)t * 32, 32)) continue;
        for (int p = 0; p < 64; p++) {                    /* (a cell's picture is as it shows: the entry's flips done) */
            int from = (w & 0x1000 ? 7 - p / 8 : p / 8) * 8 + (w & 0x0800 ? 7 - p % 8 : p % 8);
            px[K][used][p] = fx_px[K][t][from];
            fine[K][used][p] = fx_fine[K][t][from];
        }
        VdpCellArt *ca = &cell_art[(r & 31) * 64 + (c & 63)];
        ca->px = px[K][used];
        ca->attr = (uint8_t)((w >> 13 & 3) << 4 | (w & 0x8000 ? 0x80 : 0));
        if (fx_own[K][t]) {                               /* its own colours, over the game's nearest */
            FineCell *fc = &fine_cells[(r & 31) * 64 + (c & 63)];
            fc->px = fine[K][used];
            fc->cols = fx_cols[K];
            fc->res = 1;
            fc->stride = 8;
            fc->own = 1;
            fc->attr = fc->attr_back = ca->attr;
            fine_cells_any = 1;
        }
        used++;
    }
    return used > 0;
}

/* the file's picture of each whole, the game's own pixels filled in (stand_make): as the file has it, and at the
 * game's size in the game's colours; whose cells plane A's are */
static uint8_t stand_px[5][48 * 4 * 48 * 4], stand_small[5][48 * 48], stand_cells[32 * 64];
static SpritemodFigure stand_figs[5];
static void stand_make(int k, const Art *a, const uint8_t *pic) {
    int res = a->fine ? a->res : 1, row = 48 * res;
    const uint8_t *src = a->fine ? a->fine : a->px;
    for (int i = 0; i < row * row; i++) {
        uint8_t v = src[i];
        stand_px[k][i] = v == 0xFF ? pic[i / row / res * 48 + i % row / res] : v < 32 ? v & 15 : v;
    }
    for (int i = 0; i < 48 * 48; i++) stand_small[k][i] = a->px[i] == 0xFF ? pic[i] : a->px[i] & 15;
    stand_figs[k] = (SpritemodFigure){stand_px[k], stand_small[k], a->cols, 48, 48, res, a->ncols, 0, 0, 0};
}
const SpritemodFigure *spritemod_stand(int k, int *kept) {
    if (k < 0 || k > 4 || !narts || !stance[k].tiles || !stance[k].art || stance[k].home < 0) return NULL;
    *kept = stance[k].kept;
    stand_figs[k].line = stance[k].attr & 0x30;
    stand_figs[k].x0 = stance[k].home * 8;
    stand_figs[k].y0 = B_ROW0 * 8;
    return &stand_figs[k];
}
int spritemod_stand_cell(int cell) { return cell >= 0 && cell < 32 * 64 && narts ? stand_cells[cell] : 0; }

static void strikes_frame(void);
static void battle_frame(void) {
    static unsigned made;
    if (made != generation) { made = generation; memset(stance, 0, sizeof stance); }   /* other mods: learn them again */
    vdp_plane_a_art = NULL;
    if (!narts && !logging && !want_stances && !want_film) return;
    int bases[5], any = 0;
    for (int k = 0; k < 5; k++) bases[k] = r16(FIGHTERS + (unsigned)k * 0x40) ? (int)(r16(FIGHTERS + (unsigned)k * 0x40 + 0x0E) >> 5) : -1;
    memset(cell_art, 0, sizeof cell_art);
    for (int k = 0; k < 5; k++) {
        Stance *st = &stance[k];
        int lo = bases[k], hi = lo + 0x30;
        st->kept = 0;
        if (lo < 0) { st->tiles = 0; continue; }
        for (int j = 0; j < 5; j++) if (bases[j] > lo && bases[j] < hi) hi = bases[j];
        if (st->base != lo) { st->tiles = 0; st->base = lo; }
        /* where a block of theirs stands whole: six cells of their tiles along its foot (row 20), and nothing
         * but their tiles in the 36 */
        int col = -1;
        for (int c = 0; c + 6 <= 64 && col < 0; c++) {
            int ok = 1;
            const uint8_t *src;
            for (int i = 0; i < 6 && ok; i++) { int t = cell_now(B_ROW0 + 5, c + i, &src) & 0x7FF; ok = t > lo && t < hi; }
            for (int i = 0; i < B_CELLS && ok; i++) { int t = cell_now(B_ROW0 + i / 6, c + i % 6, &src) & 0x7FF; ok = t >= lo && t < hi; }
            if (ok) col = c;
        }
        if (col >= 0) {                                   /* learn it (again): the layout, the picture's hash */
            uint8_t pic[48 * 48];
            const uint8_t *from = vdp.vram;
            int most = 0;
            for (int i = 0; i < B_CELLS; i++) {
                const uint8_t *src;
                uint16_t e = cell_now(B_ROW0 + i / 6, col + i % 6, &src);
                int t = (e & 0x7FF) - lo;
                st->cell[i] = (uint16_t)(t | (e & 0x1800));
                if (t) { st->attr = (uint8_t)((e >> 13 & 3) << 4 | (e & 0x8000 ? 0x80 : 0)); from = src; }
                if (t + 1 > most) most = t + 1;
                const uint8_t *tile = &src[((uint32_t)(e & 0x7FF) * 32u) & 0xFFFF];
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 8; x++) {
                        int tx = e & 0x0800 ? 7 - x : x, ty = e & 0x1000 ? 7 - y : y;
                        uint8_t b = tile[ty * 4 + (tx >> 1)];
                        pic[(i / 6 * 8 + y) * 48 + i % 6 * 8 + x] = tx & 1 ? b & 15 : b >> 4;
                    }
            }
            uint32_t key = bytes_hash(pic, sizeof pic), set = bytes_hash(&from[((uint32_t)lo * 32u) & 0xFFFF], most * 32);
            if (want_stances) {                           /* keep what the block is made of, for --stances */
                uint32_t stats = r32(FIGHTERS + (unsigned)k * 0x40 + 4) & 0xFFFFu;
                st->who = stats >= 0xF500u && stats < 0xF500u + 11 * 0x80u && !((stats - 0xF500u) % 0x80u)
                          ? (int)((stats - 0xF500u) / 0x80u) : -1;
                memcpy(st->pic, pic, sizeof st->pic);
                memcpy(st->bytes, &from[((uint32_t)lo * 32u) & 0xFFFF],
                       (size_t)(most < B_TILES_MAX ? most : B_TILES_MAX) * 32u);
            }
            if (key != st->key || !st->tiles) {
                st->art = NULL;
                for (int a = 0; a < narts && !st->art; a++)
                    if (arts[a].kind == 'B' && arts[a].target == key && arts[a].w == 48 && arts[a].h == 48) st->art = &arts[a];
                if (st->art)                              /* their picture, cut into the block's cells */
                    for (int i = 0; i < B_CELLS; i++)
                        for (int p = 0; p < 64; p++) cell_px[k][i][p] = st->art->px[(i / 6 * 8 + p / 8) * 48 + i % 6 * 8 + p % 8];
                if (st->art) stand_make(k, st->art, pic);
                st->home = col;
                if (logging)
                    fprintf(stderr, "spritemod: battle: fighter %d stands at column %d: key B%X (48 x 48 from %d tiles at %03X, palette line %d)%s\n",
                            k, col, (unsigned)key, most, (unsigned)lo, st->attr >> 4 & 3, st->art ? ": replaced" : "");
            }
            st->key = key;
            st->set = set;
            st->tiles = most;
        }
        if (!st->tiles || !st->art) continue;
        /* wherever cells show that layout from those tiles (their own, or the port's kept copy), the picture */
        int vram_ok = bytes_hash(&vdp.vram[((uint32_t)lo * 32u) & 0xFFFF], st->tiles * 32) == st->set;
        int shadow_ok = vdp_tile_shadow && bytes_hash(&vdp_tile_shadow[((uint32_t)lo * 32u) & 0xFFFF], st->tiles * 32) == st->set;
        st->kept = shadow_ok;
        if (!vram_ok && !shadow_ok) continue;
        int best = -1, most = 0;
        for (int c = 0; c + 6 <= 64; c++) {
            int n = 0;
            for (int i = 0; i < B_CELLS; i++) {
                const uint8_t *src;
                uint16_t e = cell_now(B_ROW0 + i / 6, c + i % 6, &src);
                if ((st->cell[i] & 0x7FF) && (uint16_t)(((e & 0x7FF) - lo) | (e & 0x1800)) == st->cell[i] && (src == vdp.vram ? vram_ok : shadow_ok)) n++;
            }
            if (n > most) { most = n; best = c; }
        }
        if (most < 4) continue;
        st->home = best;
        for (int i = 0; i < B_CELLS; i++) {
            const uint8_t *src;
            int r = B_ROW0 + i / 6, c = best + i % 6;
            uint16_t e = cell_now(r, c, &src);
            if ((uint16_t)(((e & 0x7FF) - lo) | (e & 0x1800)) != st->cell[i] || !(src == vdp.vram ? vram_ok : shadow_ok)) continue;
            cell_art[(r & 31) * 64 + (c & 63)].px = cell_px[k][i];
            cell_art[(r & 31) * 64 + (c & 63)].attr = st->attr;
            fine_cell((r & 31) * 64 + (c & 63), st->art, i % 6, i / 6, st->attr, st->attr);
            stand_cells[(r & 31) * 64 + (c & 63)] = (uint8_t)(k + 1);
            any = 1;
        }
    }
    any |= enemies_frame();
    if (any) vdp_plane_a_art = cell_art;
    fx_frame();
    strikes_frame();
}

void spritemod_want_stances(int on) { want_stances = on != 0; }
void spritemod_want_film(int on) { want_film = on != 0; }

int spritemod_enemy_ranges(int k, int *lo, int *ntiles, int *alo, int *natt, int *npool) {
    if (k < 0 || k > ENEMY_LAST - ENEMY_FIRST || film_now[k].id < 0) return 0;
    *lo = film_now[k].lo; *ntiles = film_now[k].ntiles; *alo = film_now[k].alo; *natt = film_now[k].natt; *npool = film_now[k].npool;
    return 1;
}

int spritemod_enemy_cells(int k, int32_t *cells) {
    if (k < 0 || k > ENEMY_LAST - ENEMY_FIRST || film_now[k].id < 0) return 0;
    memcpy(cells, film_now[k].cells, (size_t)film_now[k].ncells * sizeof cells[0]);
    return film_now[k].ncells;
}

int spritemod_enemy_now(int k, int *id, int *col, int *row, int *pose, int *strange) {
    if (k < 0 || k > ENEMY_LAST - ENEMY_FIRST || film_now[k].id < 0) return 0;
    if (id) *id = film_now[k].id;
    if (col) *col = film_now[k].col;
    if (row) *row = film_now[k].row;
    if (pose) *pose = film_now[k].pose;
    if (strange) *strange = film_now[k].strange;
    return 1;
}

int spritemod_stance(int k, int *who, uint32_t *key, int *base, int *tiles, int *attr,
                     uint16_t *cells, uint8_t *pic, uint8_t *bytes) {
    if (k < 0 || k >= 5 || !stance[k].tiles) return 0;
    const Stance *st = &stance[k];
    if (who) *who = st->who;
    if (key) *key = st->key;
    if (base) *base = st->base;
    if (tiles) *tiles = st->tiles;
    if (attr) *attr = st->attr;
    if (cells) memcpy(cells, st->cell, sizeof st->cell);
    if (pic) memcpy(pic, st->pic, sizeof st->pic);
    if (bytes) memcpy(bytes, st->bytes, (size_t)(st->tiles < B_TILES_MAX ? st->tiles : B_TILES_MAX) * 32u);
    return 1;
}

/* The objects as they were when the picture on the screen was made. The game steps its people, writes its sprite
 * table and queues their next frame's art in RAM; the table and the art reach the VDP together in the VInt after.
 * So what is drawn now is the objects as that VInt found them, and the ones in RAM are a step ahead: the mod's
 * next picture was shown for one frame over the game's last one, and wherever the file leaves the game's own pixel
 * (255) the wrong part of the game's sprite showed through, at every step (Maxim's Heng and Yi, 2026-12-21). */
static uint8_t objects[OBJ_SIZE * OBJ_COUNT];

/* (the same of a battle's: what strikes, throws, burns) */
#define BATTLE_OBJECTS 0xD000
static uint8_t battle_objects[OBJ_SIZE * OBJ_COUNT];

void spritemod_vint(void) {
    memcpy(objects, &m68k_ram[OBJECTS], sizeof objects);
    memcpy(battle_objects, &m68k_ram[BATTLE_OBJECTS], sizeof battle_objects);
}

static unsigned o8(unsigned a) { return objects[a - OBJECTS]; }
static unsigned o16(unsigned a) { return o8(a) << 8 | o8(a + 1); }
static uint32_t o32(unsigned a) { return (uint32_t)o16(a) << 16 | o16(a + 2); }

/* ---- the scenes' own drawings
 * For a moment of the story the game now and then has a drawing of its own: Alys punching Grandfather Dorin, with
 * Alys as they walk hidden meanwhile. It is an object like the others, but its animation is no walk: a list of
 * drawings, each a list of pieces about the object's place. A file is for one animation, by its address, and has the
 * drawings of it in the order they first show; which of them is up, the object says (O_PIECES). */
typedef struct { int x, y, w, h, tile, pal, owner, far; } Sprite;    /* the sprite table, as the game left it */
static int sprites_now(Sprite *sp, int *entry) {
    int nsp = 0;
    uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
    for (int link = 0, count = 0; count < 80; count++) {
        const uint8_t *s = &vdp.vram[(sat + (uint32_t)link * 8u) & 0xFFFF];
        entry[nsp] = link;
        sp[nsp].y = ((s[0] << 8 | s[1]) & 0x3FF) - 128;
        sp[nsp].x = vdp_sprite_x((unsigned)(s[6] << 8 | s[7]));
        sp[nsp].h = ((s[2] & 3) + 1) * 8;
        sp[nsp].w = ((s[2] >> 2 & 3) + 1) * 8;
        sp[nsp].tile = (s[4] << 8 | s[5]) & 0x7FF;
        sp[nsp].pal = s[4] >> 5 & 3;
        sp[nsp].owner = -1;
        sp[nsp].far = 1 << 30;
        nsp++;
        link = s[3] & 0x7F;
        if (!link) break;
    }
    return nsp;
}

/* the drawings of an animation (its script's address, in the cartridge playing), once each in the order they first
 * show, and the box round the pieces of them all, about the object's place. How many; 0: that is no animation */
static int scene_drawings(uint32_t script, uint32_t *draw, int most, int *bx, int *by, int *bw, int *bh) {
    int n = (int)(rom8(script) & 0x7F), count = 0, x0 = 999, y0 = 999, x1 = -999, y1 = -999;
    uint32_t at = script + ((rom8(script) & 0x80) ? (uint32_t)((n + 2) & ~1) : 2u);   /* (a time for each step, or one for all) */
    if (!script || n < 1) return 0;
    for (int i = 0; i < n; i++) {
        uint32_t d = rom32(at + (uint32_t)i * 4u);
        int k = 0;
        while (k < count && draw[k] != d) k++;
        if (k < count) continue;
        if (count == most || (d & 1) || d >= 0x400000) return 0;
        draw[count++] = d;
        for (int p = 0; p <= (int)rom8(d); p++) {                      /* Y, size, tile (2), X, X mirrored */
            uint32_t q = d + 2u + (uint32_t)p * 6u;
            int y = (int8_t)rom8(q), x = (int8_t)rom8(q + 4), s = (int)rom8(q + 1);
            if (x < x0) x0 = x;
            if (y < y0) y0 = y;
            if (x + ((s >> 2 & 3) + 1) * 8 > x1) x1 = x + ((s >> 2 & 3) + 1) * 8;
            if (y + ((s & 3) + 1) * 8 > y1) y1 = y + ((s & 3) + 1) * 8;
        }
    }
    *bx = x0; *by = y0; *bw = x1 - x0; *bh = y1 - y0;
    return count;
}

/* the files' pictures onto the pieces of the drawings that are up: how many */
static int scene_frame(const Sprite *sp, const int *entry, int nsp) {
    static uint32_t said[OBJ_COUNT];
    int shown = 0, wanted = 0;
    for (int k = 0; k < narts && !wanted; k++) wanted = arts[k].kind == 'V';
    if (!wanted) return 0;
    for (int i = 0; i < OBJ_COUNT; i++) {
        unsigned o = OBJECTS + (unsigned)i * OBJ_SIZE;
        if (!o16(o + O_ID) || (o8(o + O_FLAGS) & 0x22)) continue;     /* (none of them is ever mirrored) */
        uint32_t script = rom32(o32(o + O_SCRIPTS) + (uint32_t)(o16(o + O_FACING) & 0x3C)), usa = script, draw[8];
        const Art *a = NULL;
        if (psiv_cart && script < 0x400000) usa = cart_usa(script);
        for (int k = 0; k < narts && !a && usa; k++)
            if (arts[k].kind == 'V' && arts[k].target == usa) a = &arts[k];
        if (!a) continue;
        int bx = 0, by = 0, bw = 0, bh = 0, n = scene_drawings(script, draw, 8, &bx, &by, &bw, &bh), d = 0;
        uint32_t now = o32(o + O_PIECES);
        while (d < n && draw[d] != now) d++;
        if (d == n || n != a->frames || bw != a->w || bh != a->h) {
            if (said[i] != usa) fprintf(stderr, "spritemod: V%X: the game's is %d drawings of %d x %d%s\n", (unsigned)usa, n, bw, bh, d == n && n ? ", none of them up" : "");
            said[i] = usa;
            continue;
        }
        if (logging && said[i] != now) {
            said[i] = now;
            fprintf(stderr, "spritemod: object %d: V%X, drawing %d of %d: replaced\n", i, (unsigned)usa, d + 1, n);
        }
        const uint8_t *px = a->px + (size_t)d * (size_t)(a->w * a->h);
        int last = -1;
        for (int p = 0; p <= (int)rom8(now); p++) {
            uint32_t q = now + 2u + (uint32_t)p * 6u;
            int tile = (int)((o16(o + O_ART_TILE) + (rom8(q + 2) << 8 | rom8(q + 3))) & 0x7FF), s = (int)rom8(q + 1);
            for (int k = 0; k < nsp; k++) {
                if (sp[k].tile != tile || sp[k].w != ((s >> 2 & 3) + 1) * 8 || sp[k].h != ((s & 3) + 1) * 8) continue;
                VdpSpriteArt *v = &slots[entry[k]];
                v->px = px;
                v->x0 = (int16_t)(sp[k].x - (int8_t)rom8(q + 4) + bx);
                v->y0 = (int16_t)(sp[k].y - (int8_t)rom8(q) + by);
                v->w = (int16_t)a->w;
                v->h = (int16_t)a->h;
                if (a->fine) {
                    fine_slots[entry[k]].px = a->fine + (size_t)(px - a->px) * (size_t)(a->res * a->res);
                    fine_slots[entry[k]].cols = a->cols;
                    fine_slots[entry[k]].res = a->res;
                    fine_any = 1;
                }
                if (k > last) last = k;
                break;
            }
        }
        if (last >= 0) { slots[entry[last]].around = 1; shown++; }     /* (the last drawn: the rest of the picture with it) */
    }
    return shown;
}

/* ---- battles: the party striking
 * To strike, one of the party leaves their place: the game takes their block of cells away and has an object at the
 * enemy show them whole, as sprites -- a list of drawings, each held some frames; its art goes over their own tiles as
 * it changes. Which drawing is up the object says (O_PIECES: its pieces, four bytes on from where the drawing starts,
 * with where its art is). Bit 7 of its flags: a blow with the left hand, every piece turned over about the object's
 * place. The weapon's slash is another object, with art of its own, and stays the game's. */

/* a drawing as the ROM has it, on the picture's canvas */
static void strike_rom(uint32_t at, uint8_t *px) {
    uint32_t art = rom32(at);
    memset(px, 0, STRIKE_W * STRIKE_H);
    for (int p = (int)rom8(at + 4); p >= 0; p--) {            /* (the first in front: last) */
        uint32_t q = at + 5u + (uint32_t)p * 6u;
        int y0 = (int8_t)rom8(q) + STRIKE_Y, x0 = (int8_t)rom8(q + 4) + STRIKE_X, s = (int)rom8(q + 1);
        int cw = (s >> 2 & 3) + 1, ch = (s & 3) + 1, e = (int)(rom8(q + 2) << 8 | rom8(q + 3));
        for (int y = 0; y < ch * 8; y++)
            for (int x = 0; x < cw * 8; x++) {
                int tx = e & 0x800 ? cw * 8 - 1 - x : x, ty = e & 0x1000 ? ch * 8 - 1 - y : y;
                unsigned b = rom8(art + (uint32_t)((e & 0x7FF) + (tx >> 3) * ch + (ty >> 3)) * 32u + (uint32_t)((ty & 7) * 4 + ((tx & 7) >> 1)));
                unsigned v = tx & 1 ? b & 15 : b >> 4;
                if (v && x0 + x >= 0 && x0 + x < STRIKE_W && y0 + y >= 0 && y0 + y < STRIKE_H) px[(y0 + y) * STRIKE_W + x0 + x] = (uint8_t)v;
            }
    }
}
/* a file's pictures whole: the game's own pixels where it leaves them, and all of it turned over too. 0: no room */
static int strike_make(Art *a, const uint32_t *at) {
    if (a->whole[0]) return 1;
    size_t W = STRIKE_W, small = W * STRIKE_H, res = (size_t)a->res, row = W * res, big = small * res * res, pics = (size_t)a->frames;
    static uint8_t rom[STRIKE_W * STRIKE_H];
    for (int k = 0; k < 2; k++) {
        a->whole[k] = malloc(pics * big);
        a->small[k] = malloc(pics * small);
    }
    if (!a->whole[0] || !a->whole[1] || !a->small[0] || !a->small[1]) {
        for (int k = 0; k < 2; k++) { free(a->whole[k]); free(a->small[k]); a->whole[k] = a->small[k] = NULL; }
        return 0;
    }
    const uint8_t *src = a->fine ? a->fine : a->px;
    for (size_t d = 0; d < pics; d++) {
        strike_rom(at[d], rom);
        for (size_t i = 0; i < big; i++) {
            size_t y = i / row, x = i % row;
            uint8_t v = src[d * big + i];
            if (v == 0xFF) v = rom[y / res * W + x / res];
            else if (v < 32) v &= 15;
            a->whole[0][d * big + i] = v;
            a->whole[1][d * big + y * row + row - 1 - x] = v;
        }
        for (size_t i = 0; i < small; i++) {
            uint8_t v = a->px[d * small + i];
            v = v == 0xFF ? rom[i] : v & 15;
            a->small[0][d * small + i] = v;
            a->small[1][d * small + i / W * W + W - 1 - i % W] = v;
        }
    }
    return 1;
}
static unsigned b8(unsigned a) { return battle_objects[a & (OBJ_SIZE * OBJ_COUNT - 1)]; }
static unsigned b16(unsigned a) { return b8(a) << 8 | b8(a + 1); }

static void strikes_frame(void) {
    static uint32_t said[OBJ_COUNT];
    int wanted = 0;
    figures_n = 0;
    for (int k = 0; k < narts && !wanted; k++) wanted = arts[k].kind == 'K';
    if (!wanted && !logging) return;
    Sprite sp[80];
    int entry[80], nsp = -1;
    for (int i = 0; i < OBJ_COUNT; i++) {
        unsigned o = (unsigned)i * OBJ_SIZE;
        uint32_t pieces = (uint32_t)b16(o + O_PIECES) << 16 | b16(o + O_PIECES + 2), at = pieces - 4u, usa;
        if (!b16(o + O_ID) || (b8(o + O_FLAGS) & 2) || pieces < 0x1000 || pieces >= 0x400000) { said[i] = 0; continue; }
        usa = psiv_cart ? cart_usa(at) : at;
        int m = -1, d = 0;
        for (int s = 0; s < STRIKERS && m < 0; s++)
            for (d = 0; d < STRIKES[s].n; d++) if (STRIKES[s].at[d] == usa) { m = s; break; }
        if (m < 0) continue;
        Art *a = NULL;
        for (int k = 0; k < narts && !a; k++) if (arts[k].kind == 'K' && arts[k].target == (uint32_t)STRIKES[m].who) a = &arts[k];
        int left = b8(o + O_FLAGS) >> 7, found = 0, last = -1;
        if (a) {
            uint32_t where[STRIKES_MAX];
            for (int k = 0; k < STRIKES[m].n; k++) where[k] = RA(STRIKES[m].at[k]);
            if (!strike_make(a, where)) a = NULL;
        }
        if (a) {
            if (nsp < 0) {
                nsp = sprites_now(sp, entry);
                memset(slots, 0, sizeof slots);
                memset(fine_slots, 0, sizeof fine_slots);
                memset(figures, 0, sizeof figures);
            }
            size_t small = STRIKE_W * STRIKE_H;
            int first = (int)(b16(o + 0x1E) >> 5), oy = (int)(int16_t)b16(o + 0x2E), ox = (int)(int16_t)b16(o + 0x2C), next = 0;
            for (int p = 0; p <= (int)rom8(pieces); p++) {
                uint32_t q = pieces + 1u + (uint32_t)p * 6u;
                int tile = (first + (int)((rom8(q + 2) << 8 | rom8(q + 3)) & 0x7FF)) & 0x7FF, s = (int)rom8(q + 1);
                int dx = (int8_t)rom8(q + (left ? 5 : 4)), dy = (int8_t)rom8(q);
                int x = vdp_sprite_x((unsigned)(ox + dx) & 0xFFFF), y = ((oy + dy) & 0x3FF) - 128;
                for (int k = next; k < nsp; k++) {
                    if (sp[k].tile != tile || sp[k].x != x || sp[k].y != y || sp[k].w != ((s >> 2 & 3) + 1) * 8 || sp[k].h != ((s & 3) + 1) * 8) continue;
                    int e = entry[k];
                    VdpSpriteArt *v = &slots[e];
                    v->px = a->small[left] + (size_t)d * small;
                    v->x0 = (int16_t)(x - dx - STRIKE_X);         /* (the place is the canvas's middle: turned over, the same) */
                    v->y0 = (int16_t)(y - dy - STRIKE_Y);
                    v->w = STRIKE_W;
                    v->h = STRIKE_H;
                    figures[e] = (SpritemodFigure){a->whole[left] + (size_t)d * small * (size_t)(a->res * a->res), v->px, a->cols,
                                                   STRIKE_W, STRIKE_H, a->res, a->ncols, sp[k].pal << 4, v->x0, v->y0};
                    if (a->fine) {
                        fine_slots[e].px = figures[e].px;
                        fine_slots[e].cols = a->cols;
                        fine_slots[e].res = a->res;
                        fine_any = 1;
                    }
                    found++;
                    last = k;
                    next = k + 1;                                 /* (they go into the table in order) */
                    break;
                }
            }
            if (last >= 0) { slots[entry[last]].around = 1; figures_n++; }
        }
        uint32_t say = usa * 4u + (uint32_t)left * 2u + (found > 0);
        if (logging && said[i] != say)
            fprintf(stderr, "spritemod: battle: tick %u: object %d: K%X, drawing %d of %d%s at %d, %d%s\n", ticks_gone, i, (unsigned)STRIKES[m].who, d + 1, STRIKES[m].n,
                    left ? " (left hand)" : "", (int)(int16_t)b16(o + 0x2C) - 128, (int)(int16_t)b16(o + 0x2E) - 128, found ? ": replaced" : a ? ": its pieces are not up" : "");
        said[i] = say;
    }
    if (figures_n) vdp_sprite_art = slots;
}

const SpritemodFigure *spritemod_figure(int no) {
    return figures_n && vdp_sprite_art && no >= 0 && no < 80 && figures[no].px ? &figures[no] : NULL;
}

void spritemod_frame(void) {
    ticks_gone++;
    figures_n = 0;
    vdp_sprite_art = NULL;
    vdp_plane_a_art = NULL;
    vdp_plane_b_art = NULL;
    vdp_tile_art = NULL;
    fine_any = 0;
    fine_cells_any = 0;
    tile_fine_any = 0;
    own_taken = depth_drew = 0;
    memset(fine_cells, 0, sizeof fine_cells);
    memset(stand_cells, 0, sizeof stand_cells);
    for (int k = 0; k < 4; k++) film_now[k].id = -1;    /* (the film: nothing seen yet this frame) */
    if (logging < 0) logging = getenv("PSIV_SPRITEMOD_LOG") != NULL;
    if ((int)r16(GAME_MODE) / 4 == 5) { battle_frame(); return; }
    memset(stance, 0, sizeof stance);
    panels_frame();                                  /* the story's panels, in whatever mode shows them */
    static int said = -1;
    static long tick;
    tick++;
    /* On the field, and as a place fades in: the game already shows its people then, and for those frames
     * they were the game's own (PsiLok: "the sprites start off with the og for a few frames then switch") */
    int mode = (int)r16(GAME_MODE);
    if (!narts || (mode != MODE_FIELD && mode != MODE_ENTER)) {
        if (logging && narts && said != mode) {
            said = mode;
            fprintf(stderr, "spritemod: tick %ld: not the field (game mode %X, routine %X): the game's own\n", tick, (unsigned)mode, r16(0xEC20));
        }
        return;
    }
    if (logging && said != mode) {
        if (mode == MODE_FIELD) {                        /* (the sprites' colours here, faded in: the party's line and the townspeople's) */
            fprintf(stderr, "spritemod: palette lines 2 and 3:");
            for (int i = 32; i < 64; i++) fprintf(stderr, "%s%04X", i == 48 ? " | " : " ", vdp.cram[i]);
            fputc('\n', stderr);
        }
        said = mode;
        fprintf(stderr, "spritemod: tick %ld: %s (routine %X)\n", tick, mode == MODE_FIELD ? "the field" : "a place fading in", r16(0xEC20));
    }

    /* the sprite table as the game left it */
    Sprite sp[80];
    int entry[80], nsp = sprites_now(sp, entry);

    memset(slots, 0, sizeof slots);
    memset(fine_slots, 0, sizeof fine_slots);
    int any = scene_frame(sp, entry, nsp) > 0;
    if (any) vdp_sprite_art = slots;

    /* the objects with art: their tiles (from each one's art tile up to the next one's) */
    int tile0[OBJ_COUNT], tile1[OBJ_COUNT];
    for (int i = 0; i < OBJ_COUNT; i++) {
        unsigned o = OBJECTS + (unsigned)i * OBJ_SIZE;
        tile0[i] = o16(o + O_ID) ? (int)(o16(o + O_ART_TILE) & 0x7FF) : -1;
    }
    for (int i = 0; i < OBJ_COUNT; i++) {
        tile1[i] = tile0[i] + 0x40;
        for (int k = 0; k < OBJ_COUNT; k++)
            if (tile0[k] > tile0[i] && tile0[k] < tile1[i]) tile1[i] = tile0[k];
    }
    /* Where an object's pieces stand on the screen: the leader's own piece gives the step from the map's
     * coordinates to the screen's (it has tiles of its own). While a scene has the leader hidden (Alys, as they
     * punch Dorin), the next of the party that shows gives it: they are drawn about their places alike. With none
     * of them (a scene with no party) nothing is replaced. */
    int lx = 9999, ly = 9999, lead = 0;
    for (int i = 0; i < 5 && lx == 9999; i++) {
        lead = i;
        if (tile0[i] < 0 || (i && !o32(OBJECTS + (unsigned)i * OBJ_SIZE + O_ART_ROM))) continue;
        for (int k = 0; k < nsp; k++)
            if (sp[k].tile >= tile0[i] && sp[k].tile < tile1[i] && sp[k].y > -64 && sp[k].y < 240) {
                if (sp[k].x < lx) lx = sp[k].x;
                if (sp[k].y < ly) ly = sp[k].y;
            }
    }
    static int lost = -1;
    if (logging && lost != (lx == 9999)) {
        lost = lx == 9999;
        fprintf(stderr, "spritemod: tick %ld: the leader's piece %s (id %X, art tile %X, %d pieces in the table)\n", tick,
                lost ? "not found: the game's own" : "found", o16(OBJECTS + O_ID), (unsigned)(tile0[0] < 0 ? 0xFFF : tile0[0]), nsp);
    }
    if (lx == 9999) return;
    unsigned lo = OBJECTS + (unsigned)lead * OBJ_SIZE;
    int dx = lx - (int)(int16_t)o16(lo + O_X), dy = ly - (int)(int16_t)o16(lo + O_Y);
    /* each piece to the nearest object that has its tiles (two townspeople of a kind share theirs) */
    for (int i = 0; i < OBJ_COUNT; i++) {
        if (tile0[i] < 0) continue;
        unsigned o = OBJECTS + (unsigned)i * OBJ_SIZE;
        int ex = (int)(int16_t)o16(o + O_X) + dx, ey = (int)(int16_t)o16(o + O_Y) + dy;
        for (int k = 0; k < nsp; k++) {
            if (sp[k].tile < tile0[i] || sp[k].tile >= tile1[i]) continue;
            int ax = sp[k].x - ex, ay = sp[k].y - ey;
            if (ax < -16 || ax > 16 || ay < -16 || ay > 48) continue;
            int far = ax * ax + ay * ay;
            if (far < sp[k].far) { sp[k].far = far; sp[k].owner = i; }
        }
    }

    static uint32_t logged[OBJ_COUNT];
    for (int i = 0; i < OBJ_COUNT; i++) {
        if (tile0[i] < 0) continue;
        unsigned o = OBJECTS + (unsigned)i * OBJ_SIZE;
        uint32_t table = o32(o + O_SCRIPTS);
        int bx0 = 9999, by0 = 9999, bx1 = -9999, by1 = -9999, n = 0, pal = 0;
        for (int k = 0; k < nsp; k++)
            if (sp[k].owner == i) {
                n++;
                pal = sp[k].pal;
                if (sp[k].x < bx0) bx0 = sp[k].x;
                if (sp[k].y < by0) by0 = sp[k].y;
                if (sp[k].x + sp[k].w > bx1) bx1 = sp[k].x + sp[k].w;
                if (sp[k].y + sp[k].h > by1) by1 = sp[k].y + sp[k].h;
            }
        /* whose art it is */
        char kind = 'R';
        uint32_t key = o32(o + O_ART_ROM);
        if (!key && n) {
            kind = 'A';
            key = 2166136261u;
            const uint8_t *t = &vdp.vram[((uint32_t)tile0[i] * 32u) & 0xFFFF];
            for (int b = 0; b < 16 * 32 && (uint32_t)tile0[i] * 32u + (uint32_t)b < 0x10000; b++) key = (key ^ t[b]) * 16777619u;
        }
        const Art *a = NULL;
        for (int k = 0; k < narts && !a; k++)
            if (arts[k].kind == kind && arts[k].target == key) a = &arts[k];
        if (logging && n && logged[i] != key + 1u) {            /* who is on the screen, once each */
            logged[i] = key + 1u;
            fprintf(stderr, "spritemod: object %d: key %c%X, %d pieces in %d x %d, palette line %d, tiles from %03X, animations %06X%s\n", i,
                    kind, (unsigned)key, n, bx1 - bx0, by1 - by0, pal, (unsigned)tile0[i], (unsigned)table, a ? ": replaced" : "");
        }
        /* standing, the game's count stands too: seen by the object not moving */
        int x = (int)o16(o + O_X), y = (int)o16(o + O_Y);
        was[i].still = (x == was[i].x && y == was[i].y) ? was[i].still + 1 : 0;
        was[i].x = x;
        was[i].y = y;
        if (!a || !n || bx1 - bx0 < 16 || by1 - by0 < 24) continue;   /* (a person's size: not a small thing on the same tiles) */
        int facing = (int)(o16(o + O_FACING) >> 2 & 3);
        int frame = (int)o8(o + O_FRAME), left = (int)(int8_t)o8(o + O_HOLD_LEFT);
        uint32_t script = rom32(table + (uint32_t)facing * 4u);
        int hold = (rom8(script) & 0x80) ? 7 : (int)rom8(script + 1);    /* (a list of its own holds: taken as 8 ticks) */
        int g = frame % a->frames, sub = 0;
        if (was[i].still < 2) {
            int gone = hold - left;
            if (gone < 0) gone = 0;
            if (gone > hold) gone = hold;
            sub = gone * a->mult / (hold + 1);
        }
        const uint8_t *px = a->px + ((size_t)(facing * a->frames + g) * (size_t)a->mult + (size_t)sub) * (size_t)(a->w * a->h);
        int16_t x0 = (int16_t)((bx0 + bx1) / 2 - a->w / 2), y0 = (int16_t)(by1 - a->h);   /* feet on the box's foot, centred */
        for (int k = 0; k < nsp; k++)
            if (sp[k].owner == i) {
                VdpSpriteArt *v = &slots[entry[k]];
                v->px = px;
                v->x0 = x0;
                v->y0 = y0;
                v->w = (int16_t)a->w;
                v->h = (int16_t)a->h;
                any = 1;
                if (a->fine) {                               /* (finer, or with colours of its own) */
                    fine_slots[entry[k]].px = a->fine + (size_t)(px - a->px) * (size_t)(a->res * a->res);
                    fine_slots[entry[k]].cols = a->cols;
                    fine_slots[entry[k]].res = a->res;
                    fine_any = 1;
                }
            }
    }
    if (any) vdp_sprite_art = slots;
}

/* a block of ds x ds of the output, for one of the game's pixels */
static void fill_block(uint32_t *out, int stride, int x, int y, int ds, uint32_t colour) {
    uint32_t *row = out + (size_t)(y * ds) * (size_t)stride + (size_t)(x * ds);
    for (int j = 0; j < ds; j++, row += stride)
        for (int i = 0; i < ds; i++) row[i] = colour;
}

/* The same, for the kinds the game draws as cells of a plane (a story panel, a member standing in battle, an
 * enemy): a game pixel at a time, where the cell's own picture is the layer the line shows. A pixel of the finer
 * picture that is nothing, or the game's own, leaves what is already drawn -- so the coarser picture the
 * cell carries stands wherever the finer one says nothing in particular. Where nothing is enlarged (ds 1), or the
 * picture is no finer than the game's, only the file's own colours are drawn, over the game's nearest, which the
 * cell carries. */
static void draw_fine_cells(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int ds) {
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        for (int x = 0; x < w; x++) {
            int cell = l->plane_a_cell[x];
            if (cell >= 32 * 64 || !fine_cells[cell].px || l->win_in[x]) continue;
            const FineCell *f = &fine_cells[cell];
            int only_own = f->res < 2 || ds < 2;
            if (only_own && (!f->own || (own_taken && !f->behind))) continue;
            if (f->behind && l->plane_a[x]) continue;          /* (the narration, over it) */
            uint8_t shown, under;
            vdp_line_codes(l, x, &shown, &under);
            if (shown != under) continue;                      /* the game put something in front */
            int tx = l->plane_a_txy[x] & 7, ty = l->plane_a_txy[x] >> 3 & 7, la = f->attr & 0x30, lb = f->attr_back & 0x30;
            if (f->res < 2) {                                  /* the game's size: the pixel, if it is one of its own colours */
                uint8_t c = f->px[(size_t)ty * (size_t)f->stride + (size_t)tx];
                if (c >= 32 && c != 0xFF) fill_block(out, stride, x, y, ds, own_colour(f->cols, c, la, lb));
                continue;
            }
            uint32_t *row = out + (size_t)(y * ds) * (size_t)stride + (size_t)(x * ds);
            for (int j = 0; j < ds; j++, row += stride) {
                const uint8_t *src = f->px + (size_t)(ty * f->res + (j * 2 + 1) * f->res / (ds * 2)) * (size_t)f->stride
                                     + (size_t)(tx * f->res);
                for (int i = 0; i < ds; i++) {
                    uint8_t c = src[(i * 2 + 1) * f->res / (ds * 2)];
                    if (c >= 32 && c != 0xFF) row[i] = own_colour(f->cols, c, la, lb);
                    else if (only_own || !c || c == 0xFF || c == 16) continue;
                    else row[i] = c < 16 ? vdp_color(la | c) : vdp_color(lb | (c - 16));
                }
            }
        }
    }
}

/* An enemy's attack sprites (fx_frame): where a sprite's pixel comes from a tile a file gives one of its own colours
 * there, and the sprite is the layer the line shows, that colour over the game's nearest. */
static void draw_fine_tiles(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int ds) {
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        for (int x = 0; x < w; x++) {
            uint8_t s = l->sprite[x], shown, under;
            unsigned t = l->sprite_tile[x];
            if (!s || t >= 2048 || !tile_fine[t]) continue;
            uint8_t c = tile_fine[t][l->sprite_txy[x] & 63];
            if (c < 32) continue;
            vdp_line_codes(l, x, &shown, &under);
            if (shown != s) continue;                          /* behind something */
            fill_block(out, stride, x, y, ds, own_colour(tile_cols[t], c, s & 0x30, s & 0x30));
        }
    }
}

int spritemod_fine(void) {
    return (fine_any && vdp_sprite_art != NULL) || fine_cells_any || (tile_fine_any && vdp_tile_art != NULL);
}

static uint32_t own_px[2][VDP_MAX_H * VDP_MAX_W];     /* spritemod_own_take's: plane A's, the sprites' */

int spritemod_own_take(const void *lines_, int w, int h, const uint32_t **planes) {
    const VdpLine *lines = lines_;
    depth_drew = 1;
    int cells = 0, tiles = tile_fine_any && vdp_tile_art, men = figures_n && fine_any && vdp_sprite_art;
    for (int i = 0; i < 32 * 64 && fine_cells_any && !cells; i++) cells = fine_cells[i].px && fine_cells[i].own && !fine_cells[i].behind;
    if (!cells && !tiles && !men) return 0;
    if (w > VDP_MAX_W) w = VDP_MAX_W;
    if (h > VDP_MAX_H) h = VDP_MAX_H;
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        uint32_t *pa = &own_px[0][(size_t)y * VDP_MAX_W], *ps = &own_px[1][(size_t)y * VDP_MAX_W];
        for (int x = 0; x < w; x++) {
            pa[x] = ps[x] = 0;
            int cell = l->plane_a_cell[x];
            if (cells && cell < 32 * 64 && fine_cells[cell].own && !fine_cells[cell].behind && !l->win_in[x] && l->plane_a[x]) {
                const FineCell *f = &fine_cells[cell];
                int tx = l->plane_a_txy[x] & 7, ty = l->plane_a_txy[x] >> 3 & 7;
                /* the game's pixel: at res 1 the file's; finer, the colour most of its block has */
                uint8_t c = f->res < 2 ? f->px[(size_t)ty * (size_t)f->stride + (size_t)tx]
                          : block_colour(f->px + (size_t)(ty * f->res) * (size_t)f->stride + (size_t)(tx * f->res), f->res, (size_t)f->stride);
                if (c >= 32 && c != 0xFF)
                    pa[x] = (uint32_t)l->plane_a[x] << 24 | (own_colour(f->cols, c, f->attr & 0x30, f->attr_back & 0x30) & 0xFFFFFFu);
            }
            unsigned t = l->sprite_tile[x];
            const SpritemodFigure *g = men && l->sprite[x] ? spritemod_figure(l->sprite_no[x] & 0x7F) : NULL;
            if (g && g->ncols) {                              /* (one of the party striking; finer, as a cell above) */
                int ax = x + vdp_view_x0 - g->x0, ay = y - g->y0;
                size_t row = (size_t)(g->w * g->res);
                if (ax < 0 || ay < 0 || ax >= g->w || ay >= g->h) continue;
                uint8_t c = block_colour(g->px + (size_t)(ay * g->res) * row + (size_t)(ax * g->res), g->res, row);
                if (c >= 32 && c != 0xFF) ps[x] = (uint32_t)l->sprite[x] << 24 | (own_colour(g->cols, c, g->line, g->line) & 0xFFFFFFu);
                continue;
            }
            if (tiles && l->sprite[x] && t < 2048 && tile_fine[t]) {
                uint8_t c = tile_fine[t][l->sprite_txy[x] & 63];
                if (c >= 32) ps[x] = (uint32_t)l->sprite[x] << 24 | (own_colour(tile_cols[t], c, l->sprite[x] & 0x30, l->sprite[x] & 0x30) & 0xFFFFFFu);
            }
        }
    }
    own_taken = 1;
    planes[0] = own_px[0];
    planes[1] = own_px[1];
    return 1;
}

/* The finer sprites' detail, over the enlarged picture. A game pixel at a time, where one of their pieces is
 * the layer the line shows (not where the game puts a roof or a tree in front): each of its ds x ds output
 * pixels takes the fine picture's pixel there -- a colour of the piece's palette line; one of the file's own
 * colours; "the game's own", which is the game's pixel for the whole block; or nothing, which is what the line
 * shows with no sprite. A file at the game's size has only its own colours drawn so, over the game's nearest.
 * The colours are looked up as the frame ends, so the game's fades carry over (the own ones by their anchors). */
void spritemod_draw(const void *lines_, int w, int h, uint32_t *out, int stride, int ds) {
    const VdpLine *lines = lines_;
    if (!spritemod_fine() || ds < 1) return;
    int through = depth_drew;                          /* (the next picture of the same frame may be a flat one) */
    depth_drew = 0;
    if (fine_cells_any && !through) draw_fine_cells(lines, w, h, out, stride, ds);
    if (tile_fine_any && vdp_tile_art && !own_taken) draw_fine_tiles(lines, w, h, out, stride, ds);
    if (!fine_any || !vdp_sprite_art || (figures_n && own_taken)) return;   /* (a battle's camera: depth.c has drawn them) */
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        for (int x = 0; x < w; x++) {
            uint8_t s = l->sprite[x], shown, under;
            if (!s) continue;
            int me = l->sprite_no[x] & 0x7F;
            if (!fine_slots[me].px) continue;
            vdp_line_codes(l, x, &shown, &under);
            if (shown != s) continue;                               /* behind something: the game's picture stands */
            const VdpSpriteArt *v = &slots[me];
            const SpritemodColour *cols = fine_slots[me].cols;
            int res = fine_slots[me].res, fw = v->w * res;
            int ax = (x + vdp_view_x0 - v->x0) * res, ay = (y - v->y0) * res;
            if (ax < 0 || ay < 0 || ax >= fw || ay >= v->h * res) continue;
            if (res < 2) {                                          /* the game's size: only its own colours go over */
                uint8_t c = fine_slots[me].px[(size_t)ay * (size_t)fw + (size_t)ax];
                if (c >= 32 && c != 0xFF) fill_block(out, stride, x, y, ds, own_colour(cols, c, s & 0x30, s & 0x30));
                continue;
            }
            uint32_t below = vdp_color(under & 0x3F), own = l->sprite_own[x] ? vdp_color(l->sprite_own[x] & 0x3F) : below;
            uint32_t *row = out + (size_t)(y * ds) * (size_t)stride + (size_t)(x * ds);
            for (int j = 0; j < ds; j++, row += stride) {
                const uint8_t *src = fine_slots[me].px + (size_t)(ay + (j * 2 + 1) * res / (ds * 2)) * (size_t)fw + (size_t)ax;
                for (int i = 0; i < ds; i++) {
                    uint8_t c = src[(i * 2 + 1) * res / (ds * 2)];
                    row[i] = c == 0xFF ? own : c >= 32 ? own_colour(cols, c, s & 0x30, s & 0x30)
                           : (c & 15) ? vdp_color((s & 0x30) | (c & 15)) : below;
                }
            }
        }
    }
}
