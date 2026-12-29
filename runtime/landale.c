#include "landale.h"
#include "cart.h"
#include "diag.h"
#include "m68k.h"
#include "romart.h"
#include "vdp.h"

#include <string.h>

#define FIELD_MAP     0xEC28u                    /* Field_Map_Index */
#define WORLD         0xF400u                    /* World_Index */
#define CHART_MASK    0xED42u                    /* the worlds that can be chosen: bit 7 Motavia, 6 Dezolis ... 2 the Air Castle */
#define CHART_LIST    0xED43u                    /* ... as the window lists them (where we are is left out) */
#define CHART_COUNT   0xED40u
#define CURSOR        0xEC9Eu                    /* Window_Option_Index */
#define FLAGS         0xF100u                    /* Event_Flags: the highest bit of a byte first */
#define FLAG_RYKROS   0xD0
#define FLAG_STORM    0x80                       /* EventFlag_Snowstorm: from there on it is the Landale */
#define PALETTE       0xFB00u                    /* Palette_Table_Buffer; and what a fade-in is on its way to */
#define PALETTE_TO    0xFB80u

/* Where the game waits, by what its waiting returns to (USA addresses; RA gives the same place in the other cartridges) */
enum { S_NONE, S_LOAD, S_OPEN, S_CURSOR, S_CHOSEN, S_CHART_OUT, S_CANCEL, S_CANCEL_OUT,
       S_RISE_IN, S_RISE, S_WHITE, S_RISE_OUT, S_SPACE_IN, S_SPACE, S_SPACE_OUT, S_LAND_IN, S_PAN, S_OVER, S_LAND, S_LAND_OUT, S_CALL };
static const struct { uint32_t usa; int st; } SITES[] = {
    {0x63D44, S_CURSOR}, {0x63DDC, S_CHOSEN}, {0x63DF4, S_CHOSEN}, {0x63E00, S_CHOSEN}, {0x63E0C, S_CHOSEN}, {0x63E12, S_CHART_OUT},
    {0x63E72, S_CANCEL}, {0x63E7E, S_CANCEL}, {0x63E8A, S_CANCEL}, {0x63E90, S_CANCEL_OUT},
    {0x645DC, S_RISE_IN}, {0x646CA, S_RISE}, {0x64724, S_WHITE}, {0x64732, S_RISE_OUT},        /* from the two spaceports */
    {0x648FE, S_RISE_IN}, {0x64992, S_RISE}, {0x649A8, S_RISE_OUT},                            /* from anywhere else */
    {0x64C94, S_SPACE_IN}, {0x64CD6, S_SPACE},
    {0x647BE, S_LAND_IN}, {0x647DA, S_PAN}, {0x647FA, S_OVER}, {0x64826, S_LAND}, {0x64840, S_LAND_OUT},
    {0x64A34, S_LAND_IN}, {0x64A50, S_PAN}, {0x64A70, S_OVER}, {0x64A9C, S_LAND}, {0x64AB6, S_LAND_OUT},
    {0x64760, S_CALL}, {0x649D6, S_CALL},                                                      /* who calls the flight: a journey, */
    {0x77230, S_CALL}, {0x77B6E, S_CALL}, {0x77E08, S_CALL}, {0x78B16, S_CALL}};               /* or the story */
#define NSITES (int)(sizeof SITES / sizeof SITES[0])
#define FADE_IN  16                              /* pictures Pal_FadeIn takes, PalFadeOut_ClrSpriteTbl */
#define FADE_OUT 14

/* the story's own flights: the scene each is in, from its start to the flight's call (above) */
static const uint32_t SCENES[4] = {0x771D2, 0x77A68, 0x77DC6, 0x78A7C};   /* Cutscene_DarkForce1Defeated, _LashiecDefeated, _GumbiousBishop, _Reunion */
static uint32_t scene_at[4];
static int in_scene;
static uint32_t site_at[NSITES], range[4];       /* the travel code: its start, the chart free to choose on, faded out, the end (in the cartridge playing) */
static int site_cart = -1;
static Landale now;
static int was, k, last;                         /* the step before, how many pictures of this one, the count it began at */

static int flag(int n) { return m68k_ram[FLAGS + (unsigned)(n >> 3)] >> (7 - (n & 7)) & 1; }
static unsigned word(unsigned a) { return (unsigned)m68k_ram[a] << 8 | m68k_ram[a + 1]; }

static int world_of(unsigned map) {              /* the world whose own map that is: its surface, or the space round it */
    return map <= 2 ? (int)map : map == 0x18C ? 3 : map == 0x18F ? 4 : map == 0x1A0 ? 5 : -1;
}
static int place_of(unsigned map) {              /* where a journey starts and ends there */
    return map == 0xBF ? 0 : map == 0xD4 ? 1 : map == 0xF0 ? 2 : map == 0x18D ? 3 : map == 0x190 ? 4 : map == 0x171 ? 5 : -1;
}

/* the innermost place of the travel code that is being waited for; *at: where on the stack that is said */
static int site(uint32_t *at, int *story) {
    uint32_t top = diag_stack_top & 0xFFFFFF, a = (A(7) & 0xFFFFFF) + 52;   /* (VInt_Prepare's own: thirteen registers) */
    int in = S_NONE;
    in_scene = 0;
    if (a < 0xFF0000 || a > top) return S_NONE;
    for (; a + 4 <= top; a += 2) {
        uint32_t v = rd32(a);
        if (v < range[0] || v >= 0x100000) continue;
        for (int i = 0; i < 4; i++) if (scene_at[i] && v > scene_at[i] && v <= site_at[NSITES - 4 + i]) in_scene = 1;
        for (int i = 0; i < NSITES; i++)
            if (v == site_at[i]) { *at = a; *story = i >= NSITES - 4; return SITES[i].st; }
        if (v < range[3] && in == S_NONE) in = v <= range[1] ? S_OPEN : v < range[2] ? S_CHOSEN : S_LOAD;   /* (chosen: the words of it, letter by letter) */
    }
    return in;
}

const Landale *landale_watch(void) {
    if (site_cart != psiv_cart) {
        site_cart = psiv_cart;
        for (int i = 0; i < NSITES; i++) site_at[i] = RA(SITES[i].usa);
        for (int i = 0; i < 4; i++) scene_at[i] = RA(SCENES[i]);
        range[0] = RA(0x63BC4);
        range[1] = RA(0x63D20);
        range[2] = RA(0x63E12);
        range[3] = RA(0x64CFA);
        was = S_NONE;
    }
    uint32_t at = 0;
    int story = 0, st = range[0] && word(0xEF00) == 0x0C ? site(&at, &story) : S_NONE;
    if (st == S_CALL) st = was == S_SPACE || was == S_SPACE_IN || was == S_SPACE_OUT ? S_SPACE_OUT : S_LOAD;   /* (its fade-out is jumped to) */
    if (st == S_NONE) {
        if (was != S_NONE) memset(&now, 0, sizeof now);
        was = st;
        return &now;
    }
    if (st != was) { k = 0; last = now.f; } else k++;
    int first = was < S_OPEN || was > S_CANCEL_OUT;  /* (of the chart) */
    was = st;
    now.small_ = !flag(FLAG_STORM);
    now.lit = 1.0f;
    if (st >= S_OPEN && st <= S_CANCEL_OUT) {
        unsigned mask = m68k_ram[CHART_MASK], n = word(CHART_COUNT), c = m68k_ram[CURSOR];
        if (first) { memset(&now, 0, sizeof now); now.small_ = !flag(FLAG_STORM); }
        else now.f++;
        now.part = LANDALE_CHART;
        now.from = m68k_ram[WORLD] < 6 ? m68k_ram[WORLD] : -1;
        now.to = n && n <= 6 && c < n && m68k_ram[CHART_LIST + c] < 6 ? m68k_ram[CHART_LIST + c] : -1;
        /* (what the game's chart covers up until the story knows of it) */
        now.shown = 0x0B | (mask & 0x20 && flag(FLAG_RYKROS) ? 0x04 : 0) | (mask & 0x08 ? 0x10 : 0) | (mask & 0x04 ? 0x20 : 0);
        if (st == S_CHOSEN || st == S_CHART_OUT) now.chosen++;
        else now.chosen = 0;
        now.lit = st == S_CHART_OUT || st == S_CANCEL_OUT ? 1.0f - (float)(k + 1) / FADE_OUT : now.f < 12 ? (float)(now.f + 1) / 12.0f : 1.0f;
        if (now.lit < 0.0f) now.lit = 0.0f;
        return &now;
    }
    now.shown = 0;
    now.chosen = 0;
    now.to = m68k_ram[WORLD] < 6 ? m68k_ram[WORLD] : -1;
    if (st == S_LOAD) { now.part = LANDALE_DARK; now.lit = 0.0f; now.f = 0; return &now; }
    if (st <= S_RISE_OUT) {
        now.part = LANDALE_RISE;
        now.from = world_of(word(FIELD_MAP));
        if (st == S_RISE_IN) { now.f = k - FADE_IN; now.lit = (float)(k + 1) / FADE_IN; }
        else if (st == S_RISE) now.f = (int)(rd32(A(7)) & 0xFFFF);              /* d0 */
        else if (st == S_WHITE) now.f = 419 + 59 - (int)(rd32(at + 8) & 0xFFFF);   /* d7, kept over the call */
        else { now.f = last + k + 1; now.lit = 1.0f - (float)(k + 1) / FADE_OUT; }
    } else if (st <= S_SPACE_OUT) {
        now.part = LANDALE_SPACE;
        if (st == S_SPACE_IN) {
            now.story = 0;
            now.f = k - FADE_IN;
            now.lit = (float)(k + 1) / FADE_IN;
            for (uint32_t a = at + 4, top = diag_stack_top & 0xFFFFFF; a + 4 <= top; a += 2)   /* who called it */
                for (int i = NSITES - 4; i < NSITES; i++) if (rd32(a) == site_at[i]) now.story = 1;
            now.from = now.story ? -1 : world_of(word(FIELD_MAP));
        } else if (st == S_SPACE) now.f = 0x12B - (int)(rd32(at + 4) & 0xFFFF);                  /* d0, kept over the call */
        else { now.f = last + k + 1; now.lit = 1.0f - (float)(k + 1) / FADE_OUT; }
    } else {
        now.part = LANDALE_LAND;
        now.from = -1;
        if (st == S_LAND_IN) { now.f = k; now.lit = (float)(k + 1) / FADE_IN; }
        else if (st == S_PAN) now.f = FADE_IN + 128 - (int)(rd32(at - 4) & 0x1FF) / 2;            /* d7, kept over the wait: the lines still to go */
        else if (st == S_OVER) now.f = FADE_IN + 128;
        else if (st == S_LAND) now.f = FADE_IN + 129 + (int)((0x20000 - (int32_t)rd32((A(7) & 0xFFFFFF) + 8)) / 0x200);   /* d2: how fast it still goes */
        else { now.f = last + k + 1; now.lit = 1.0f - (float)(k + 1) / FADE_OUT; }
    }
    if (now.lit < 0.0f) now.lit = 0.0f;
    if (now.lit > 1.0f) now.lit = 1.0f;
    return &now;
}

const Landale *landale_now(void) { return &now; }

int landale_near(void) {
    if (word(0xEF00) != 0x0C) return 0;
    return place_of(word(FIELD_MAP)) >= 0 || now.part != LANDALE_NONE || in_scene;
}

static uint32_t colour(unsigned c) {             /* (as vdp_color) */
    return 0xFF000000u | (c >> 1 & 7) * 255 / 7 << 16 | (c >> 5 & 7) * 255 / 7 << 8 | (c >> 9 & 7) * 255 / 7;
}

int landale_world(int w, uint32_t *px, int *pw, int *ph) {
    static const struct { uint32_t art, map, pal; } W[6] = {   /* FieldObj_World's art (Nemesis), its sprites, its colours */
        {0x1D9E2A, 0x5152C, 0x1DE1D8}, {0x1DA374, 0x5155E, 0x1DE1F8}, {0x1DA870, 0x51590, 0x1DE218},
        {0x1DAABE, 0x51506, 0x1DE198}, {0x1DAABE, 0x51506, 0x1DE1B8}, {0x1DAD6E, 0x515B0, 0x1DE238}};
    static uint8_t t[0x2000];
    if (w < 0 || w > 5 || !m68k_rom) return 0;
    uint32_t art = RA(W[w].art), map = RA(W[w].map), pal = RA(W[w].pal);
    if (!art || !map || !pal || art >= m68k_rom_size || pal + 32 > m68k_rom_size || map + 2 > m68k_rom_size) return 0;
    int got = romart_nemesis(m68k_rom + art, m68k_rom_size - art, t, (int)sizeof t), n = m68k_rom[map] + 1;
    if (got <= 0 || map + 2 + 6u * (unsigned)n > m68k_rom_size) return 0;
    const uint8_t *m = m68k_rom + map + 2;
    int x0 = 999, y0 = 999, x1 = -999, y1 = -999;
    for (int i = 0; i < n; i++) {
        int y = (int8_t)m[i * 6], x = (int8_t)m[i * 6 + 4], cw = (m[i * 6 + 1] >> 2 & 3) + 1, ch = (m[i * 6 + 1] & 3) + 1;
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x + cw * 8 > x1) x1 = x + cw * 8;
        if (y + ch * 8 > y1) y1 = y + ch * 8;
    }
    if (x1 <= x0 || y1 <= y0 || (x1 - x0) * (y1 - y0) > LANDALE_WORLD) return 0;
    *pw = x1 - x0;
    *ph = y1 - y0;
    memset(px, 0, (size_t)(*pw * *ph) * 4);
    for (int i = n - 1; i >= 0; i--) {           /* (the first of them is the nearest) */
        int y = (int8_t)m[i * 6] - y0, x = (int8_t)m[i * 6 + 4] - x0, cw = (m[i * 6 + 1] >> 2 & 3) + 1, ch = (m[i * 6 + 1] & 3) + 1;
        int a = m[i * 6 + 2] << 8 | m[i * 6 + 3], fx = a >> 11 & 1, fy = a >> 12 & 1;
        for (int py = 0; py < ch * 8; py++)
            for (int qx = 0; qx < cw * 8; qx++) {
                int sx = fx ? cw * 8 - 1 - qx : qx, sy = fy ? ch * 8 - 1 - py : py;
                int at = ((a & 0x7FF) + sx / 8 * ch + sy / 8) * 32 + (sy & 7) * 4 + (sx & 7) / 2;
                int c = at < got ? (sx & 1 ? t[at] & 15 : t[at] >> 4) : 0;
                if (c) px[(y + py) * *pw + x + qx] = colour((unsigned)m68k_rom[pal + 2u * (unsigned)c] << 8 | m68k_rom[pal + 2u * (unsigned)c + 1]);
            }
    }
    return 1;
}

int landale_pad(int w, uint32_t *px) {
    static const struct { int flag, chunk; } P[2] = {{0x66, 0x3F}, {0x82, 0x2C}};   /* EventFlag_MotaSpaceport, _DezoSpaceport: the piece of the map it puts there */
    if (w < 0 || w > 1 || !flag(P[w].flag)) return 0;
    unsigned pal = was == S_RISE_IN || was == S_LAND_IN ? PALETTE_TO : PALETTE;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            unsigned c = word(0x6000u + (unsigned)(P[w].chunk * 32 + y / 8 * 8 + x / 8 * 2));
            int sx = c & 0x800 ? 7 - (x & 7) : x & 7, sy = c & 0x1000 ? 7 - (y & 7) : y & 7;
            uint8_t b = vdp.vram[((c & 0x7FF) * 32 + (unsigned)(sy * 4 + sx / 2)) & 0xFFFF];
            unsigned i = sx & 1 ? b & 15u : b >> 4;
            px[y * 32 + x] = colour(word(pal + ((c >> 13 & 1) * 16 + i) * 2));   /* (bit 14 is the map's own: not a colour) */
        }
    return 1;
}
