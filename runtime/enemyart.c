/*
 * The enemies' pictures from the player's ROM: see enemyart.h.
 */
#include "enemyart.h"
#include "enemymoves.h"
#include "m68k.h"
#include "cart.h"
#include "romart.h"

#include <stdlib.h>
#include <string.h>

#define RECORDS  RA(0x27F3AEu)    /* 20 bytes an enemy: how many tiles its attack's art has; where that art, its pieces' art and
                               * the rest of its standing art (all Nemesis) and its Enigma map are; half its width and its
                               * height in cells */
#define PIECES   RA(0x10FCEu)     /* EnemySpriteMappingsOffs: a word an enemy, to a list of its pieces */
#define MAX_TILES 1024
#define MAX_CELLS 1024

static unsigned r8(uint32_t a) { return a < m68k_rom_size ? m68k_rom[a] : 0; }
static unsigned r16(uint32_t a) { return r8(a) << 8 | r8(a + 1); }
static uint32_t r32(uint32_t a) { return (uint32_t)r16(a) << 16 | r16(a + 2); }

/* its poses when it acts, in ENEMY_MOVES: its entry there, or NULL */
static const uint16_t *moves_of(int id) {
    const uint16_t *m = ENEMY_MOVES;
    while (*m != 0xFFFF) {
        if (m[0] == id) return m;
        int poses = m[1];
        m += 2;
        for (int p = 0; p < poses; p++) m += 1 + 3 * m[0];
    }
    return NULL;
}

static int make(int id, EnemyArt *e) {
    static uint8_t rest[MAX_TILES * 32], pool[MAX_TILES * 32], fx[MAX_TILES * 32];
    uint32_t rec = RECORDS + 20u * (unsigned)id, at_pool = r32(rec + 6), at_rest = r32(rec + 10), at_map = r32(rec + 14), at_fx = r32(rec + 2);
    if (!m68k_rom || at_pool < 0x200000 || at_rest < 0x200000 || at_map < 0x200000 ||
        at_pool >= m68k_rom_size || at_rest >= m68k_rom_size || at_map >= m68k_rom_size) return 0;
    e->w = (int)r8(rec + 18) * 2;
    e->h = (int)r8(rec + 19);
    if (e->w < 1 || e->w > 64 || e->h < 1 || e->h > 28 || e->w * e->h > MAX_CELLS) return 0;

    uint16_t *map = malloc((size_t)(e->w * e->h) * sizeof *map);
    if (!map) return 0;
    memset(rest, 0, sizeof rest);
    memset(pool, 0, sizeof pool);
    int n = romart_enigma(m68k_rom + at_map, m68k_rom_size - at_map, 0, map, e->w * e->h);
    int have_rest = romart_nemesis(m68k_rom + at_rest, m68k_rom_size - at_rest, rest, sizeof rest) / 32;
    int have_pool = romart_nemesis(m68k_rom + at_pool, m68k_rom_size - at_pool, pool, sizeof pool) / 32;
    if (n < e->w * e->h || have_rest < 1) { free(map); return 0; }

    /* the pieces: where each goes in the block, how many tiles, and the frames of its animation */
    struct { int dst, cnt, n; uint8_t frame[ENEMYART_POSES]; } piece[16];
    uint32_t p = PIECES + (uint32_t)(int32_t)(int16_t)r16(PIECES + 2u * (unsigned)id);
    int pieces = (int)r16(p) + 1, total = have_rest, bad = pieces > 16;
    e->idle = 1;
    for (int i = 0; i < pieces && !bad; i++) {
        uint32_t s = p + 2 + 6u * (unsigned)i, script = r32(r32(s + 2) & 0x7FFFFFFFu);
        unsigned k = r8(script);
        piece[i].dst = (int)r8(s);
        piece[i].cnt = (int)r8(s + 1);
        piece[i].n = (int)(k & 0x7F);
        uint32_t first = k & 0x80 ? script + 1 + (k & 0x7F) : script + 2;      /* a time for each frame, or one for all */
        if (piece[i].n < 1 || piece[i].n > ENEMYART_POSES) { bad = 1; break; }
        for (int f = 0; f < piece[i].n; f++) piece[i].frame[f] = (uint8_t)r8(first + (unsigned)f);
        if (piece[i].n > e->idle) e->idle = piece[i].n;
        total += piece[i].cnt;
    }
    for (int i = 0; i < e->w * e->h && !bad; i++) {
        int t = map[i] & 0x7FF;
        if (t >= total) bad = 1;
        map[i] &= 0x1FFF;
    }
    const uint16_t *mv = moves_of(id);
    int acting = mv ? (int)mv[1] : 0;
    if (e->idle + acting > ENEMYART_POSES) acting = ENEMYART_POSES - e->idle;
    e->poses = e->idle + acting;
    uint8_t *art = !bad && total <= MAX_TILES ? calloc((size_t)e->poses * 2, (size_t)total * 32) : NULL;
    if (!art) { free(map); return 0; }
    for (int q = 0; q < e->idle; q++) {
        uint8_t *to = art + (size_t)q * (size_t)total * 32;
        memcpy(to, rest, (size_t)(have_rest < total ? have_rest : total) * 32);
        for (int i = 0; i < pieces; i++)
            for (int t = 0; t < piece[i].cnt; t++) {
                int from = piece[i].frame[q % piece[i].n] + t, at = piece[i].dst + t;
                if (at < total && from < have_pool) memcpy(to + (size_t)at * 32, pool + (size_t)from * 32, 32);
            }
    }
    /* acting: the first standing pose, with runs of its pieces' art copied over some of its tiles */
    const uint16_t *run = mv ? mv + 2 : NULL;
    for (int q = e->idle; q < e->poses; q++) {
        uint8_t *to = art + (size_t)q * (size_t)total * 32;
        memcpy(to, art, (size_t)total * 32);
        int runs = *run++;
        for (int r = 0; r < runs; r++, run += 3)
            for (int t = 0; t < (int)run[2]; t++)
                if ((int)run[0] + t < total && (int)run[1] + t < have_pool)
                    memcpy(to + (size_t)(run[0] + t) * 32, pool + (size_t)(run[1] + t) * 32, 32);
    }
    size_t all = (size_t)e->poses * (size_t)total * 32;
    for (size_t i = 0; i < all; i++) {
        int hi = art[i] >> 4, lo = art[i] & 15;
        art[all + i] = (uint8_t)((hi == 0 || hi == 2 ? hi : 1) << 4 | (lo == 0 || lo == 2 ? lo : 1));
    }
    /* the pieces' pool, for the attack film: a cell the game points at one of its frames is told by content */
    e->npool = 0;
    e->pool = NULL;
    if (have_pool > 0) {
        uint8_t *keep = malloc((size_t)have_pool * 32);
        if (keep) { memcpy(keep, pool, (size_t)have_pool * 32); e->npool = have_pool; e->pool = keep; }
    }
    /* the extra art a few enemies load after their tiles, for the attack's body: the game's own table ($7D7C) */
    static const struct { int id; uint32_t at; } EXTRA[] = {{0x0E, 0x2109A0u}, {0x0F, 0x2109A0u}, {0x10, 0x2109A0u}, {0x27, 0x208C02u},
                                                             {0x28, 0x208C02u}, {0x33, 0x206E96u}, {0x34, 0x206E96u}, {0x35, 0x206E96u}};
    e->nextra = 0;
    e->extra = NULL;
    for (size_t x = 0; x < sizeof EXTRA / sizeof EXTRA[0]; x++) {
        if (EXTRA[x].id != id || EXTRA[x].at >= m68k_rom_size) continue;
        static uint8_t xb[MAX_TILES * 32];
        int nx = romart_nemesis(m68k_rom + EXTRA[x].at, m68k_rom_size - EXTRA[x].at, xb, sizeof xb) / 32;
        uint8_t *keep = nx > 0 ? malloc((size_t)nx * 32) : NULL;
        if (keep) { memcpy(keep, xb, (size_t)nx * 32); e->nextra = nx; e->extra = keep; }
    }
    /* the art of its attacks (sprites): a mod's X file redraws it. And after it, on the same files, what it is drawn with
     * in a move it makes with others: the C-Ray Tube open for Charge Cannon (its sides, the beam, then its middle), and
     * the shape the slugs run into as they merge (at $A000), whose last is the Meta Slug's */
    static const struct { int id; uint32_t at; int place; } MORE[] = {
        {0x28, 0x208F46u, ENEMYART_BEHIND}, {0x28, 0x209122u, ENEMYART_BEHIND}, {0x28, 0x208C02u, ENEMYART_BODY},
        {0x22, 0x209766u, 0x500}, {0x24, 0x209766u, 0x500}};
    e->natt = e->nsheet = e->nmore = 0;
    e->att = NULL;
    if (at_fx >= 0x200000 && at_fx < m68k_rom_size) {
        int natt = romart_nemesis(m68k_rom + at_fx, m68k_rom_size - at_fx, fx, sizeof fx) / 32, all = natt;
        for (size_t x = 0; x < sizeof MORE / sizeof MORE[0] && natt > 0; x++) {
            uint32_t at = MORE[x].id == id ? RA(MORE[x].at) : 0;
            if (at < 0x200000 || at >= m68k_rom_size) continue;
            int more = romart_nemesis(m68k_rom + at, m68k_rom_size - at, fx + (size_t)all * 32, (int)sizeof fx - all * 32) / 32;
            if (more < 1) continue;
            e->more[e->nmore++] = (EnemyArtMore){all, more, MORE[x].place};
            all += more;
        }
        uint8_t *att = natt > 0 ? malloc((size_t)all * 32) : NULL;
        if (att) { memcpy(att, fx, (size_t)all * 32); e->natt = natt; e->nsheet = all; e->att = att; }
    }
    e->tiles = total;
    e->map = map;
    e->art = art;
    return 1;
}

int enemyart_place(const EnemyArt *e, int t, int alo) {
    int place = ENEMYART_BEHIND, from = 0;
    for (int i = 0; i < e->nmore && t >= e->more[i].at; i++) { place = e->more[i].place; from = e->more[i].at; }
    return place == ENEMYART_BODY ? -1 : (place == ENEMYART_BEHIND ? alo + t : place + t - from) & 0x7FF;
}

const EnemyArt *enemyart(int id) {
    static EnemyArt all[ENEMYART_IDS];
    static int8_t tried[ENEMYART_IDS];                   /* 0 not yet, 1 there, -1 not to be had */
    if (id < 0 || id >= ENEMYART_IDS || !m68k_rom) return NULL;
    if (!tried[id]) tried[id] = make(id, &all[id]) ? 1 : -1;
    return tried[id] > 0 ? &all[id] : NULL;
}
