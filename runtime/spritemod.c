/*
 * Sprites from a mod: see spritemod.h.
 */
#include "spritemod.h"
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
#define O_FACING     0x06              /* 0 down, 4 up, 8 right, $C left */
#define O_SCRIPTS    0x08              /* a table of four animations, one a facing */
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
 * P or D and a party member's number, their portraits (spritemod_still). E and an enemy's number has a picture for
 * each of its poses (below); X, its number and a palette line, the tiles of its attack's art, 8 wide and 8 high
 * each, one under the other (fx_frame). */
typedef struct { int w, h, frames, mult, res, ticks, rest; char kind; uint32_t target, drawn; uint8_t *px, *fine, *cells; } Art;
/* (px: the pictures at the game's size, for its sprite drawing; fine: as the file has them, res pixels to
 * each of the game's, for spritemod_draw; NULL where res is 1; cells: an enemy's, cut into cells of 64 pixels;
 * drawn: an enemy's, a bit for each pose with a pixel of the file's own in it) */
static Art arts[MAX_FILES];
static int narts;
static VdpSpriteArt slots[80];
static struct { const uint8_t *px; int res; } fine_slots[80];       /* the finer picture of a piece's, if it has one */
static int fine_any;
static struct { int x, y, still; } was[OBJ_COUNT];
static int logging = -1;
static unsigned generation;
static unsigned ticks_gone;                          /* the game's frames gone by: the clock a still's frames play to */

static int still_kind(char k) { return k == 'B' || k == 'P' || k == 'D' || k == 'E' || k == 'X'; }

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
          && a->w > 0 && a->w <= (key[0] == 'E' ? 512 : 96) && a->h > 0 && a->h <= (key[0] == 'E' ? 224 : key[0] == 'X' ? 8192 : 96)
          && a->frames > 0 && a->frames <= (key[0] == 'E' ? ENEMYART_POSES : 8)
          && a->mult > 0 && a->mult <= 8 && (res == 1 || res == 2 || res == 4);
    if (ok && key[0] == 'P') ok = a->w == 80 && a->h == 80 && a->mult == 1;
    if (ok && key[0] == 'D') ok = a->w == 48 && a->h == 48 && a->mult == 1;
    /* (an enemy: at the game's pixels. Its size and poses are held against the ROM's where it is drawn: the mods
     * may be read before the ROM is) */
    if (ok && key[0] == 'E') ok = !(a->w & 7) && !(a->h & 7) && a->mult == 1 && res == 1;
    if (ok && key[0] == 'X') ok = a->w == 8 && !(a->h & 7) && a->frames == 1 && a->mult == 1 && res == 1;
    if (ok) {
        size_t pics = (still_kind(key[0]) ? 1u : 4u) * (size_t)a->frames * (size_t)a->mult, small = (size_t)a->w * (size_t)a->h;
        size_t big = small * (size_t)res * (size_t)res;
        uint8_t *fine = malloc(pics * big);
        ok = fine && fread(fine, 1, pics * big, f) == pics * big;
        if (ok && res > 1) {
            /* Finer pictures: the game's sprite drawing carries them at its own size, a block of RES x RES
             * as one pixel -- the colour most of what is drawn in it has; with nothing drawn, the game's own
             * if any of it is the game's own; nothing only if all of it is nothing. So the game's pixel is
             * the sprite's wherever the fine picture has anything, and spritemod_draw puts the detail back. */
            a->px = malloc(pics * small);
            ok = a->px != NULL;
            for (size_t p = 0; ok && p < pics; p++)
                for (int y = 0; y < a->h; y++)
                    for (int x = 0; x < a->w; x++) {
                        int count[16] = {0}, best = 0, most = 0, own = 0;
                        for (int j = 0; j < res; j++)
                            for (int i = 0; i < res; i++) {
                                int v = fine[p * big + (size_t)((y * res + j) * a->w * res + x * res + i)];
                                if (v == 0xFF) own = 1;
                                else if ((v & 15) && ++count[v & 15] > most) { most = count[v & 15]; best = v & 15; }
                            }
                        a->px[p * small + (size_t)(y * a->w + x)] = (uint8_t)(best ? best : own ? 0xFF : 0);
                    }
            a->fine = fine;
            a->res = res;
        } else { a->px = fine; a->res = 1; }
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
        }
    }
    fclose(f);
    if (!ok) {
        fprintf(stderr, "spritemod: %s is not a sprite file of this port\n", path);
        free(a->px);
        free(a->fine);
        free(a->cells);
        a->px = a->fine = a->cells = NULL;
        return 0;
    }
    a->kind = key[0];
    a->target = (uint32_t)strtoul(key + 1, NULL, 16);
    fprintf(stderr, "spritemod: %s: for %c%X, %d x %d, %d frames a facing, each drawn %d times over\n", path,
            a->kind, (unsigned)a->target, a->w, a->h, a->frames, a->mult);
    return 1;
}

int spritemod_set_file(const char *paths) {
    for (int i = 0; i < narts; i++) { free(arts[i].px); free(arts[i].fine); free(arts[i].cells); }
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

/* frame 0 for `rest` of the game's frames (or `ticks`, if that is longer), then each of the others for `ticks`,
 * round and round; each member a little out of step with the others, so they do not all blink together */
int spritemod_still_now(char kind, int who) {
    const Art *a = still_art(kind, who);
    if (!a || a->frames < 2) return 0;
    unsigned each = a->ticks > 0 ? (unsigned)a->ticks : 6u, first = (unsigned)a->rest > each ? (unsigned)a->rest : each;
    unsigned t = (ticks_gone + (unsigned)who * 37u) % (first + (unsigned)(a->frames - 1) * each);
    return t < first ? 0 : 1 + (int)((t - first) / each);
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
typedef struct {
    int base, tiles;                   /* their first tile, and how many the layout uses */
    uint16_t cell[B_CELLS];            /* the layout: each cell's tile less the base, with its flip bits */
    uint8_t attr;
    uint32_t key, set;                 /* the picture's hash; the hash of the tiles' bytes it was made from */
    const Art *art;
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
        if (!e || (!a && !logging)) { last[k][0] = -1; continue; }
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
        if (logging && (last[k][0] != id || last[k][1] != n || last[k][2] != strange)) {
            fprintf(stderr, "spritemod: battle: enemy %d is E%02X (%d x %d cells, %d poses, %d of them acting): %d of %d cells at column %d row %d, %d of them strange, pose %d%s\n",
                    k - ENEMY_FIRST, (unsigned)id, e->w, e->h, e->poses, e->poses - e->idle, n, cells, col, row, strange, whole, a && n && !strange ? ": replaced" : "");
            last[k][0] = id; last[k][1] = n; last[k][2] = strange;
        }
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
        }
    }
    return any;
}

/* ---- battles: what the enemies' attacks are drawn with
 * Sprites made of the tiles of the enemy's attack's art, in video memory from the fighter's +$10 (enemyart.h). A mod's
 * X files for that enemy (one a palette line: the workshop shows the sprites drawn in each line apart) redraw those
 * tiles: wherever a sprite is drawn from one that still holds the art as the ROM has it, its pixels are the mod's
 * (vdp_tile_art). A tile the game has loaded something else into stays its own. */
static const uint8_t *tile_art[2048];
static uint8_t fx_px[ENEMY_LAST - ENEMY_FIRST + 1][1024][64];
static int fx_made[ENEMY_LAST - ENEMY_FIRST + 1] = {-1, -1, -1, -1};   /* whose tiles fx_px holds: id << 8 | files, or -1 */
static unsigned fx_gen;

static void fx_frame(void) {
    int any = 0;
    if (fx_gen != generation) { fx_gen = generation; for (int k = 0; k <= ENEMY_LAST - ENEMY_FIRST; k++) fx_made[k] = -1; }
    for (int t = 0; t < 2048; t++) tile_art[t] = NULL;
    for (int k = ENEMY_FIRST; k <= ENEMY_LAST; k++) {
        unsigned f = FIGHTERS + (unsigned)k * 0x40;
        int K = k - ENEMY_FIRST, id = r16(f) ? (int)r16(f + 0x12) : -1, files = 0;
        const EnemyArt *e = id >= 0 ? enemyart(id) : NULL;
        if (!e || !e->natt) continue;
        int n = e->natt < 1024 ? e->natt : 1024;
        if (fx_made[K] < 0 || fx_made[K] >> 8 != id) {   /* its files' tiles together: a pixel the game's own unless one has it */
            memset(fx_px[K], 0xFF, sizeof fx_px[K]);
            for (int i = 0; i < narts; i++) {
                const Art *a = &arts[i];
                if (a->kind != 'X' || (int)(a->target >> 4) != id) continue;
                for (int t = 0; t < n && t < a->h / 8; t++)
                    for (int p = 0; p < 64; p++)
                        if (a->px[t * 64 + p] != 0xFF) fx_px[K][t][p] = a->px[t * 64 + p];
                files++;
            }
            fx_made[K] = id << 8 | (files > 255 ? 255 : files);
        }
        if (!(fx_made[K] & 0xFF)) continue;
        int lo = (int)(r16(f + 0x10) >> 5), set = 0;
        for (int t = 0; t < n; t++) {
            int vt = (lo + t) & 0x7FF;
            if (memcmp(&vdp.vram[(uint32_t)vt * 32u], e->att + (size_t)t * 32, 32)) continue;   /* holds something else now */
            tile_art[vt] = fx_px[K][t];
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

static void battle_frame(void) {
    static unsigned made;
    if (made != generation) { made = generation; memset(stance, 0, sizeof stance); }   /* other mods: learn them again */
    vdp_plane_a_art = NULL;
    if (!narts && !logging) return;
    int bases[5], any = 0;
    for (int k = 0; k < 5; k++) bases[k] = r16(FIGHTERS + (unsigned)k * 0x40) ? (int)(r16(FIGHTERS + (unsigned)k * 0x40 + 0x0E) >> 5) : -1;
    memset(cell_art, 0, sizeof cell_art);
    for (int k = 0; k < 5; k++) {
        Stance *st = &stance[k];
        int lo = bases[k], hi = lo + 0x30;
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
            if (key != st->key || !st->tiles) {
                st->art = NULL;
                for (int a = 0; a < narts && !st->art; a++)
                    if (arts[a].kind == 'B' && arts[a].target == key && arts[a].w == 48 && arts[a].h == 48) st->art = &arts[a];
                if (st->art)                              /* their picture, cut into the block's cells */
                    for (int i = 0; i < B_CELLS; i++)
                        for (int p = 0; p < 64; p++) cell_px[k][i][p] = st->art->px[(i / 6 * 8 + p / 8) * 48 + i % 6 * 8 + p % 8];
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
        for (int i = 0; i < B_CELLS; i++) {
            const uint8_t *src;
            int r = B_ROW0 + i / 6, c = best + i % 6;
            uint16_t e = cell_now(r, c, &src);
            if ((uint16_t)(((e & 0x7FF) - lo) | (e & 0x1800)) != st->cell[i] || !(src == vdp.vram ? vram_ok : shadow_ok)) continue;
            cell_art[(r & 31) * 64 + (c & 63)].px = cell_px[k][i];
            cell_art[(r & 31) * 64 + (c & 63)].attr = st->attr;
            any = 1;
        }
    }
    any |= enemies_frame();
    if (any) vdp_plane_a_art = cell_art;
    fx_frame();
}

void spritemod_frame(void) {
    ticks_gone++;
    vdp_sprite_art = NULL;
    vdp_plane_a_art = NULL;
    vdp_tile_art = NULL;
    fine_any = 0;
    if (logging < 0) logging = getenv("PSIV_SPRITEMOD_LOG") != NULL;
    if ((int)r16(GAME_MODE) / 4 == 5) { battle_frame(); return; }
    memset(stance, 0, sizeof stance);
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
    struct { int x, y, w, h, tile, pal, owner, far; } sp[80];
    int nsp = 0, entry[80];
    uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
    for (int link = 0, count = 0; count < 80; count++) {
        const uint8_t *s = &vdp.vram[(sat + (uint32_t)link * 8u) & 0xFFFF];
        entry[nsp] = link;
        sp[nsp].y = ((s[0] << 8 | s[1]) & 0x3FF) - 128;
        sp[nsp].x = ((s[6] << 8 | s[7]) & 0x1FF) - 128;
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

    /* the objects with art: their tiles (from each one's art tile up to the next one's) */
    int tile0[OBJ_COUNT], tile1[OBJ_COUNT];
    for (int i = 0; i < OBJ_COUNT; i++) {
        unsigned o = OBJECTS + (unsigned)i * OBJ_SIZE;
        tile0[i] = r16(o + O_ID) ? (int)(r16(o + O_ART_TILE) & 0x7FF) : -1;
    }
    for (int i = 0; i < OBJ_COUNT; i++) {
        tile1[i] = tile0[i] + 0x40;
        for (int k = 0; k < OBJ_COUNT; k++)
            if (tile0[k] > tile0[i] && tile0[k] < tile1[i]) tile1[i] = tile0[k];
    }
    /* Where an object's pieces stand on the screen: the leader's own piece gives the step from the map's
     * coordinates to the screen's (it has tiles of its own). Without it (a scene with no leader) nothing
     * is replaced. */
    int lx = 9999, ly = 9999;
    for (int k = 0; k < nsp; k++)
        if (tile0[0] >= 0 && sp[k].tile >= tile0[0] && sp[k].tile < tile1[0] && sp[k].y > -64 && sp[k].y < 240) {
            if (sp[k].x < lx) lx = sp[k].x;
            if (sp[k].y < ly) ly = sp[k].y;
        }
    static int lost = -1;
    if (logging && lost != (lx == 9999)) {
        lost = lx == 9999;
        fprintf(stderr, "spritemod: tick %ld: the leader's piece %s (id %X, art tile %X, %d pieces in the table)\n", tick,
                lost ? "not found: the game's own" : "found", r16(OBJECTS + O_ID), (unsigned)(tile0[0] < 0 ? 0xFFF : tile0[0]), nsp);
    }
    if (lx == 9999) return;
    int dx = lx - (int)(int16_t)r16(OBJECTS + O_X), dy = ly - (int)(int16_t)r16(OBJECTS + O_Y);
    /* each piece to the nearest object that has its tiles (two townspeople of a kind share theirs) */
    for (int i = 0; i < OBJ_COUNT; i++) {
        if (tile0[i] < 0) continue;
        unsigned o = OBJECTS + (unsigned)i * OBJ_SIZE;
        int ex = (int)(int16_t)r16(o + O_X) + dx, ey = (int)(int16_t)r16(o + O_Y) + dy;
        for (int k = 0; k < nsp; k++) {
            if (sp[k].tile < tile0[i] || sp[k].tile >= tile1[i]) continue;
            int ax = sp[k].x - ex, ay = sp[k].y - ey;
            if (ax < -16 || ax > 16 || ay < -16 || ay > 48) continue;
            int far = ax * ax + ay * ay;
            if (far < sp[k].far) { sp[k].far = far; sp[k].owner = i; }
        }
    }

    memset(slots, 0, sizeof slots);
    memset(fine_slots, 0, sizeof fine_slots);
    int any = 0;
    static uint32_t logged[OBJ_COUNT];
    for (int i = 0; i < OBJ_COUNT; i++) {
        if (tile0[i] < 0) continue;
        unsigned o = OBJECTS + (unsigned)i * OBJ_SIZE;
        uint32_t table = r32(o + O_SCRIPTS);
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
        uint32_t key = r32(o + O_ART_ROM);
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
        int x = (int)r16(o + O_X), y = (int)r16(o + O_Y);
        was[i].still = (x == was[i].x && y == was[i].y) ? was[i].still + 1 : 0;
        was[i].x = x;
        was[i].y = y;
        if (!a || !n || bx1 - bx0 < 16 || by1 - by0 < 24) continue;   /* (a person's size: not a small thing on the same tiles) */
        int facing = (int)(r16(o + O_FACING) >> 2 & 3);
        int frame = (int)r8(o + O_FRAME), left = (int)(int8_t)r8(o + O_HOLD_LEFT);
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
                if (a->fine) {
                    fine_slots[entry[k]].px = a->fine + (size_t)(px - a->px) * (size_t)(a->res * a->res);
                    fine_slots[entry[k]].res = a->res;
                    fine_any = 1;
                }
            }
    }
    if (any) vdp_sprite_art = slots;
}

int spritemod_fine(void) { return fine_any && vdp_sprite_art != NULL; }

/* The finer sprites' detail, over the enlarged picture. A game pixel at a time, where one of their pieces is
 * the layer the line shows (not where the game puts a roof or a tree in front): each of its ds x ds output
 * pixels takes the fine picture's pixel there -- a colour of the piece's palette line; "the game's own",
 * which is the game's pixel for the whole block; or nothing, which is what the line shows with no sprite.
 * The colours are looked up as the frame ends, so the game's fades carry over. */
void spritemod_draw(const void *lines_, int w, int h, uint32_t *out, int stride, int ds) {
    const VdpLine *lines = lines_;
    if (!spritemod_fine() || ds < 1) return;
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
            int res = fine_slots[me].res, fw = v->w * res;
            int ax = (x + vdp_view_x0 - v->x0) * res, ay = (y - v->y0) * res;
            if (ax < 0 || ay < 0 || ax >= fw || ay >= v->h * res) continue;
            uint32_t below = vdp_color(under & 0x3F), own = l->sprite_own[x] ? vdp_color(l->sprite_own[x] & 0x3F) : below;
            uint32_t *row = out + (size_t)(y * ds) * (size_t)stride + (size_t)(x * ds);
            for (int j = 0; j < ds; j++, row += stride) {
                const uint8_t *src = fine_slots[me].px + (size_t)(ay + (j * 2 + 1) * res / (ds * 2)) * (size_t)fw + (size_t)ax;
                for (int i = 0; i < ds; i++) {
                    uint8_t c = src[(i * 2 + 1) * res / (ds * 2)];
                    row[i] = c == 0xFF ? own : (c & 15) ? vdp_color((s & 0x30) | (c & 15)) : below;
                }
            }
        }
    }
}
