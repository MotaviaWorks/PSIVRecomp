/*
 * Battle depth: see depth.h.
 *
 * Layers, back to front, and what goes in them:
 *   background  plane B (and the backdrop colour)                follows the camera a little
 *   enemies     plane A low priority; plane A high priority with
 *               tiles $280-$67F (the damage numbers over enemies) follows it more
 *   action      low-priority sprites: a character mid-attack, its
 *               weapon and spell effects (drawn over the enemies)  moves with the enemies
 *   party       plane A high priority, tiles $180-$27F           follows it most (nearest)
 *   windows     plane A high priority, other tiles (frames, font,
 *               digits, status icons), the window plane, and
 *               high-priority sprites next to a window (menu cursors)  fixed
 *   pointer     other high-priority sprites (the cursor over an
 *               enemy)                                           moves with the enemies
 * The tile ranges are where GameMode_LoadBattle puts the party's and the
 * windows' graphics; they held across every battle in the recorded sessions.
 *
 * The camera drifts slowly; while a character acts (action sprites on
 * screen) it leans toward them and zooms in a little; a damage number
 * appearing gives a short shake. The party is scaled about its feet and
 * never moves vertically, so it stays planted on the status window; the
 * background is mirrored past its edges, which the camera can expose.
 */
#include "depth.h"
#include "eight.h"
#include "battleui.h"
#include "cart.h"
#include "four.h"
#include "frame.h"
#include "m68k.h"
#include "par.h"
#include "romart.h"
#include "scalex.h"
#include "scene3d.h"
#include "shadowfind.h"
#include "spritemod.h"
#include "uikit.h"
#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_MODE_INDEX 0xEF00u
#define MODE_BATTLE     0x14             /* GameMode_Battle */

#define TILE_PARTY_LO   0x180
#define TILE_PARTY_HI   0x280
#define TILE_UI_HI      0x680            /* $680-$7FF: window frames, font, digits */
#define PARTY_FEET_Y    168              /* top of the status window */
#define VEHICLE_INDEX   0xF43Cu          /* Vehicle_Index: 0 on foot */
#define TILE_DASH_LO    0x19B            /* a vehicle's dashboard: $19B-$27F ($196-$19A: its windows' frames) */
#define MAX_SCALE       4

#define F_BG    0.25f                    /* how far each layer follows the camera */
#define F_ENEMY 0.6f
#define F_PARTY 1.0f
/* the camera pan's turn: how far each layer drifts against the party's slide */
#define ORBIT_ENEMY 0.12f
#define ORBIT_BG    0.35f
#define ORBIT_FOG   0.25f

typedef struct {
    float drift_x, drift_y;              /* idle drift, pixels at the nearest layer */
    float zoom;                          /* extra zoom while someone acts */
    float pan;                           /* lean toward the action, 0..1 */
    float shake;                         /* hit shake, pixels */
} Params;

static const Params LEVEL_PARAMS[DEPTH_LEVELS] = {
    {0.0f, 0.0f, 0.0f,   0.0f,  0.0f},   /* off */
    {4.0f, 1.2f, 0.035f, 0.15f, 1.5f},   /* subtle */
    {9.0f, 2.5f, 0.08f,  0.30f, 3.5f},   /* strong */
};
static const char *NAMES[DEPTH_LEVELS] = {"off", "subtle", "strong"};

static int level;
static Params cur;                       /* eased toward LEVEL_PARAMS[level] */

/* fog: maximum opacity per level, eased like the camera parameters */
static const float FOG_ALPHA[FOG_LEVELS] = {0.0f, 0.42f, 0.68f};
static const char *FOG_NAMES[FOG_LEVELS] = {"off", "light", "heavy"};
#define F_FOG   0.8f                     /* the fog sheet sits between enemies and party */
static int fog_level = 1;
static float fog_cur;
static float fog_tint[3];                /* eased toward the background's colour */
static int fog_tint_valid;

void depth_set_fog(int l) { fog_level = l < 0 ? 0 : l >= FOG_LEVELS ? FOG_LEVELS - 1 : l; }
int depth_get_fog(void) { return fog_level; }
const char *depth_fog_name(int l) { return FOG_NAMES[l < 0 || l >= FOG_LEVELS ? 0 : l]; }

/* ------------------------------------------------------------------ effects */
static const float FX_STRENGTH[FX_LEVELS] = {0.0f, 0.6f, 1.0f};
static const char *FX_NAMES[FX_LEVELS] = {"off", "subtle", "full"};
static int fx_level = 1;
static float fx_cur;
void depth_set_fx(int l) { fx_level = l < 0 ? 0 : l >= FX_LEVELS ? FX_LEVELS - 1 : l; }
int depth_get_fx(void) { return fx_level; }
const char *depth_fx_name(int l) { return FX_NAMES[l < 0 || l >= FX_LEVELS ? 0 : l]; }

/* light from bright action sprites, on a 4x4-pixel grid, smoothed over frames */
#define GRID 4
#define GW (VDP_MAX_W / GRID)
#define GH (VDP_MAX_H / GRID)
static float light_grid[3][GH][GW];
static uint32_t light_px[VDP_MAX_H][VDP_MAX_W];           /* 0xRRGGBB, each up to 160 */
static float light_amount, light_cx, light_cy, light_rgb[3];   /* smoothed totals */
static int light_on;

typedef struct { float x, y, vx, vy, life, max_life, size; uint8_t r, g, b, kind; } Particle;
enum { P_SPARK, P_EMBER, P_TWINKLE, P_FLASH };
#define MAX_PARTICLES 600
static Particle parts[MAX_PARTICLES];
static int nparts;
static uint32_t rng = 0x9E3779B9u;
static float frand(void) {                                 /* xorshift: 0..1 */
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (float)(rng & 0xFFFFFF) / 16777216.0f;
}
static void spawn(int kind, float x, float y, float vx, float vy, float life, float size,
                  int r, int g, int b) {
    if (nparts >= MAX_PARTICLES) return;
    Particle *p = &parts[nparts++];
    p->x = x; p->y = y; p->vx = vx; p->vy = vy; p->life = p->max_life = life; p->size = size;
    p->r = (uint8_t)r; p->g = (uint8_t)g; p->b = (uint8_t)b; p->kind = (uint8_t)kind;
}

/* damage numbers on screen, grouped by column: where hits land */
#define MAX_HITS 8
static float hit_x[MAX_HITS], hit_y[MAX_HITS];
static int nhits;

/* tileable 256x256 value noise, 3 octaves, 0..255 */
#define NOISE 256
static uint8_t noise[NOISE][NOISE];
static uint32_t noise4[NOISE * NOISE];   /* the same for noise_four: a place, the one below it, and those two's neighbours, a byte each */
static int noise_ready;

static float hash01(int x, int y, int seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

static float value_noise(float x, float y, int period, int seed) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - (float)x0, fy = y - (float)y0;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    int x1 = x0 + 1, y1 = y0 + 1;
    x0 = ((x0 % period) + period) % period; x1 = ((x1 % period) + period) % period;
    y0 = ((y0 % period) + period) % period; y1 = ((y1 % period) + period) % period;
    float a = hash01(x0, y0, seed), b = hash01(x1, y0, seed), c = hash01(x0, y1, seed), d = hash01(x1, y1, seed);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

static void make_noise(void) {
    for (int y = 0; y < NOISE; y++)
        for (int x = 0; x < NOISE; x++) {
            float n = 0.55f * value_noise(x / 64.0f, y / 64.0f, 4, 1)
                    + 0.30f * value_noise(x / 32.0f, y / 32.0f, 8, 2)
                    + 0.15f * value_noise(x / 16.0f, y / 16.0f, 16, 3);
            noise[y][x] = (uint8_t)(fminf(1.0f, fmaxf(0.0f, n)) * 255.0f);
        }
    for (int y = 0; y < NOISE; y++)
        for (int x = 0; x < NOISE; x++) {
            int x1 = (x + 1) & (NOISE - 1), y1 = (y + 1) & (NOISE - 1);
            noise4[y * NOISE + x] = noise[y][x] | (uint32_t)noise[y1][x] << 8 | (uint32_t)noise[y][x1] << 16 | (uint32_t)noise[y1][x1] << 24;
        }
    noise_ready = 1;
}

/* the noise between its places at four points at once (zf_noise is the same for one). x comes in 128ths of a place, y
 * in 256ths, whole numbers, below 0 too; the answer has NOISE_FOUR_ONE for 1 */
#define NOISE_FOUR_ONE (255.0f * 128.0f * 256.0f)
static inline F4 noise_four(I4 x, I4 y) {
    I4 q = i4_look(noise4, i4_or(i4_and(y, i4(0xFF00)), i4_and(i4_shr(x, 7), i4(0xFF)))), low = i4(0x00FF00FF);
    I4 kx = i4_and(x, i4(127)), ky = i4_and(y, i4(255));
    kx = i4_add(i4_sub(i4_shl(kx, 16), kx), i4(128));         /* the two shares, 128 - k and k, as i4_pairs takes them */
    ky = i4_add(i4_sub(i4_shl(ky, 16), ky), i4(256));
    I4 here = i4_pairs(i4_and(q, low), kx), below = i4_pairs(i4_and(i4_shr(q, 8), low), kx);
    return f4_of(i4_pairs(i4_or(here, i4_shl(below, 16)), ky));
}
static float ramp;                       /* 0..1, eases the effect in at battle start */
/* An enemy's own pieces (see depth_compose: sprites in its colours, flush against its picture), remembered where
 * they were last known for one: the game draws a technique's flash over the enemy who casts it, and for those
 * frames the join does not show (Juza's Forceflash: the half of him drawn as sprites went dark and slid) */
#define OWN_SEEN 12
#define OWN_TTL  30                      /* frames a place is remembered after the piece was last seen in it */
static struct { int x0, y0, x1, y1, ttl; } own_seen[OWN_SEEN];
static float t;                          /* seconds of battle shown */
static float pan_x, pan_y, zoom_extra;   /* camera, eased */
static float shake_amp, shake_t;
static float pan_a;                      /* the camera pan (battleui_pan): pixels, eased */
static float step_k;                     /* ... or with the Camera off, the step: 0..1, eased */
#define STEP_UP   10.0f                  /* game pixels: the one stood there, up */
#define STEP_DOWN 14.0f                  /* the others, down */
/* the close-up this frame (the opening's, the strike's): every layer enlarged cl_z times more, the layers' point
 * (cl_x, cl_y_*) at their maps' centres; 1 and the centres themselves with none. For what is drawn over the picture
 * (the effects' sparks, the numbers by way of depth_to_screen) */
static float cl_z = 1.0f, cl_x, cl_y_en, cl_y_pa;
/* The strike (depth_set_strike; an experiment, PsiLok 2026-11-19: "when a member uses a technique that makes their
 * sprite approach the enemy, can the camera zoom in instantly on the attack then back"). The game draws one who
 * goes up to an enemy as sprites in that member's own tiles, there. While such sprites are in the picture the view
 * is close on them -- at once, no easing in; the place taken when they first appear and kept, so the view does not
 * follow their leap -- and it draws back over a tenth of a second when they have gone. */
#define STRIKE_ZOOM 1.5f
#define STRIKE_BACK 0.10f                /* s */
static int strike_on = 1, strike_gap, strike_span;
static float strike_k, strike_gx, strike_gy;
static float strike_z = STRIKE_ZOOM;     /* (less, for two figures at once: both in the view) */
static float strike_ox, strike_oy, strike_oz, strike_ok;   /* what it was on as the next one set off */
void depth_set_strike(int on) { strike_on = on != 0; }
/* The opening (depth_set_intro): a battle begins on a close-up of the enemies, in a flash, and the view draws
 * back to show the party, who come up from below as it does. The game has the party and its menu there within
 * half a second of the enemies; what the port draws over the battle fades in with the view, and the pad waits. */
#define INTRO_HOLD 0.55f                 /* s on the enemies */
#define INTRO_BACK 0.60f                 /* s drawing back */
#define INTRO_PARTY_TOP 120.0f           /* the party's heads, game y: below the picture's foot in the close-up */
enum { INTRO_WAIT, INTRO_RUN, INTRO_DONE };
static int intro_on = 1, intro_state = INTRO_DONE;
static float intro_t, intro_wait, intro_k, intro_zoom = 1.0f;
static float intro_gx, intro_gy, intro_qy;   /* the anchor: the enemies' feet (their middle, their foot); where it
                                              * is put in the close-up, view y */
static uint64_t intro_stamp;
/* Zio at Nurvus (event battle 6, the Arena's too) has an opening of its own: the fight starts with his Magic
 * Barrier, about two seconds of it before the game shows the party. The close-up stays on him for all of the
 * cast, pushing in slowly, and draws back when the party is in the picture. */
#define EVENT_BATTLE_INDEX 0xECFCu       /* Event_Battle_Index: the story battle's number, negative in the others */
#define EVENT_ZIO_NURVUS   6
#define INTRO_CAST_MOST    6.0f          /* s: no longer than this on a cast, whatever the game does */
static int intro_cast;
static float intro_cast_t, intro_push;
void depth_set_intro(int on) { intro_on = on != 0; }
float depth_intro(void) { return frame_logical - intro_stamp <= 3 ? intro_k : 0.0f; }
/* a transition still hides the battle (main_sdl.c: a random battle's way in): the close-up waits for it, keeping
 * INTRO_SEEN of its hold for when the picture can be seen */
#define INTRO_SEEN 0.25f
static int intro_cover;
void depth_intro_cover(int on) { intro_cover = on; }
int depth_intro_cast(void) { return frame_logical - intro_stamp <= 3 && intro_cast; }
static int last_popups;

void depth_set_level(int l) { level = l < 0 ? 0 : l >= DEPTH_LEVELS ? DEPTH_LEVELS - 1 : l; }
int depth_get_level(void) { return level; }
const char *depth_level_name(int l) { return NAMES[l < 0 || l >= DEPTH_LEVELS ? 0 : l]; }

/* the frame sorted into layers: palette index | priority, 0 = transparent */
enum { L_BG, L_ENEMY, L_ACTION, L_PARTY, L_UI, L_POINTER, NLAYERS };
static uint8_t layer[NLAYERS][VDP_MAX_H][VDP_MAX_W];
/* party pixels the port put back (battleui.c): the action sprites pass in front */
static uint8_t party_under[VDP_MAX_H][VDP_MAX_W];
/* Sprites on the party (a blow landing on someone, a glow in a caster's hand)
 * follow the party's camera instead of the enemies', or the camera's lean
 * would slide them off the one they are on. Sprites that touch make one
 * object, moved as one; one coming down on someone eases over to the party's
 * camera on the way. Here: those pixels, as 1 + object, and their colours. */
static uint8_t near_obj[VDP_MAX_H][VDP_MAX_W];
static uint8_t near_px[VDP_MAX_H][VDP_MAX_W];
/* what the output already shows in front: 0 nothing, 1 the party, 2 a party
 * picture put back (a low sprite passes in front), 3 a window or pointer */
static uint8_t front[VDP_MAX_H * MAX_SCALE][VDP_MAX_W * MAX_SCALE];
static int sprite_root(int *parent, int i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
}

static void ease(float *v, float target, float k) { *v += (target - *v) * k; }

/* a colour darkened (m/256 a channel) and brightened (+a) */
static inline uint32_t tinted(uint32_t s, int mr, int mg, int mb, int ar, int ag, int ab) {
    int r = ((int)(s >> 16 & 255) * mr >> 8) + ar, g = ((int)(s >> 8 & 255) * mg >> 8) + ag, b = ((int)(s & 255) * mb >> 8) + ab;
    return 0xFF000000u | (uint32_t)(r > 255 ? 255 : r) << 16 | (uint32_t)(g > 255 ? 255 : g) << 8 | (uint32_t)(b > 255 ? 255 : b);
}

/* output pixel -> source coordinate for a layer moved by the camera */
/* (zmul, csrc: the opening's close-up -- the layer enlarged that much more, with its point csrc at the view's
 * `center`; 1 and center otherwise) */
static void build_map(int16_t *map, int n, int scale, int size, float center, float factor,
                      float zoom, float cam, int mirror, float zmul, float csrc) {
    float s = (1.0f + factor * (zoom - 1.0f)) * zmul;
    for (int i = 0; i < n; i++) {
        float q = ((float)i + 0.5f) / (float)scale;
        int p = (int)floorf(csrc + (q - center) / s + factor * cam);
        if (mirror) {
            if (p < 0) p = -p - 1;
            if (p >= size) p = 2 * size - p - 1;
            if (p < 0) p = 0;
            if (p >= size) p = size - 1;
        } else if (p < 0 || p >= size) {
            p = -1;
        }
        map[i] = (int16_t)p;
    }
}

/* --------------------------------------------------------------- effect helpers */
/* Bright pixels of the action sprites (weapons, technique effects) are light
 * sources: summed on a coarse grid, blurred, smoothed over frames and spread
 * back to every pixel, so flames light the scene orange, and so on. */
static void fx_build_light(const uint32_t *pal, int w, int h, float strength) {
    static float acc[3][GH][GW], tmp[GH][GW];
    int gw = w / GRID, gh = h / GRID;
    memset(acc, 0, sizeof acc);
    float amount = 0, cx = 0, cy = 0, rgb[3] = {0, 0, 0};
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t c = layer[L_ACTION][y][x];
            if (!c) { if (!(x & 7) && !get8(&layer[L_ACTION][y][x])) x += 7; continue; }   /* (eight without any) */
            uint32_t col = pal[c & 0x3F];
            float r = (float)(col >> 16 & 255), g = (float)(col >> 8 & 255), b = (float)(col & 255);
            float mx = r > g ? r : g;                         /* (fmaxf is a slow call with some compilers) */
            if (b > mx) mx = b;
            if (mx < 170.0f) continue;
            float wgt = (mx - 150.0f) / 105.0f;
            wgt *= wgt;
            acc[0][y / GRID][x / GRID] += r * wgt;
            acc[1][y / GRID][x / GRID] += g * wgt;
            acc[2][y / GRID][x / GRID] += b * wgt;
            amount += wgt; cx += (float)x * wgt; cy += (float)y * wgt;
            rgb[0] += r * wgt; rgb[1] += g * wgt; rgb[2] += b * wgt;
        }
    /* box blur, radius 4 cells (16 px), twice each way */
    for (int ch = 0; ch < 3 && amount > 0; ch++)
        for (int pass = 0; pass < 2; pass++) {
            for (int y = 0; y < gh; y++)
                for (int x = 0; x < gw; x++) {
                    float s = 0;
                    for (int d = -4; d <= 4; d++) { int xx = x + d; if (xx >= 0 && xx < gw) s += acc[ch][y][xx]; }
                    tmp[y][x] = s / 9.0f;
                }
            for (int y = 0; y < gh; y++)
                for (int x = 0; x < gw; x++) {
                    float s = 0;
                    for (int d = -4; d <= 4; d++) { int yy = y + d; if (yy >= 0 && yy < gh) s += tmp[yy][x]; }
                    acc[ch][y][x] = s / 9.0f;
                }
        }
    float peak = 0;
    for (int ch = 0; ch < 3; ch++)
        for (int y = 0; y < gh; y++)
            for (int x = 0; x < gw; x++) {
                light_grid[ch][y][x] = light_grid[ch][y][x] * 0.55f + acc[ch][y][x] * 0.45f;
                if (light_grid[ch][y][x] > peak) peak = light_grid[ch][y][x];
            }
    if (peak < 1e-6f) memset(light_grid, 0, sizeof light_grid);   /* (else ever smaller, never 0: numbers a processor is very slow with) */
    light_amount = light_amount * 0.7f + amount * 0.3f;
    if (amount > 0) {
        light_cx = light_cx * 0.7f + cx / amount * 0.3f;
        light_cy = light_cy * 0.7f + cy / amount * 0.3f;
        for (int i = 0; i < 3; i++) light_rgb[i] = light_rgb[i] * 0.7f + rgb[i] / amount * 0.3f;
    }
    light_on = peak > 4.0f;
    if (!light_on) return;
    /* spread to pixels (bilinear); gain sets how strongly the scene is lit. The four pixels between two middles of the
     * grid's cells have the same corners */
    const F4 gain = f4(0.075f * strength), most = f4(160.0f);
    float fx4[4];
    for (int i = 0; i < 4; i++) { float gx = ((float)(i + GRID / 2) + 0.5f) / GRID - 0.5f; fx4[i] = gx - floorf(gx); }
    const F4 fx = f4_load(fx4);
    for (int y = 0; y < h; y++) {
        float gy = ((float)y + 0.5f) / GRID - 0.5f;
        int y0 = (int)floorf(gy), y1 = y0 + 1;
        const F4 fy = f4(gy - (float)y0);
        if (y0 < 0) y0 = 0;
        if (y1 >= gh) y1 = gh - 1;
        if (y0 >= gh) y0 = gh - 1;
        for (int k = -1; k * GRID + GRID / 2 < w; k++) {      /* the pixels from k * GRID + GRID / 2 on */
            int x0 = k < 0 ? 0 : k >= gw ? gw - 1 : k, x1 = k + 1 >= gw ? gw - 1 : k + 1, x = k * GRID + GRID / 2;
            I4 rgb = i4(0);
            for (int ch = 0; ch < 3; ch++) {
                const float *ga = light_grid[ch][y0], *gb = light_grid[ch][y1];
                F4 a = f4_add(f4(ga[x0]), f4_mul(f4(ga[x1] - ga[x0]), fx));
                F4 b = f4_add(f4(gb[x0]), f4_mul(f4(gb[x1] - gb[x0]), fx));
                F4 v = f4_mul(f4_add(a, f4_mul(f4_sub(b, a), fy)), gain);
                rgb = i4_or(i4_shl(rgb, 8), f4_int(f4_min(v, most)));
            }
            if (x >= 0 && x + 4 <= w) { i4_store(&light_px[y][x], rgb); continue; }
            uint32_t v[4];
            i4_store(v, rgb);
            for (int i = 0; i < 4; i++) if (x + i >= 0 && x + i < w) light_px[y][x + i] = v[i];
        }
    }
}

/* where hits land: each damage number is a small window above its target;
 * a new one (not there last frame) means a hit just landed below it */
static void fx_hits(const int *pop_cnt, const long *pop_ysum, int w, float strength) {
    float nx[MAX_HITS], ny[MAX_HITS];
    int n = 0;
    for (int x = 0; x < w && n < MAX_HITS;) {
        if (!pop_cnt[x]) { x++; continue; }
        long cnt = 0, xs = 0, ys = 0;
        int gap = 0, x0 = x;
        for (; x < w && gap <= 8; x++) {
            if (pop_cnt[x]) { cnt += pop_cnt[x]; xs += (long)x * pop_cnt[x]; ys += pop_ysum[x]; gap = 0; }
            else gap++;
        }
        (void)x0;
        if (cnt < 24) continue;
        nx[n] = (float)xs / (float)cnt;
        ny[n] = (float)ys / (float)cnt;
        n++;
    }
    for (int i = 0; i < n; i++) {
        int seen = 0;
        for (int j = 0; j < nhits; j++)
            if (fabsf(nx[i] - hit_x[j]) < 14.0f && fabsf(ny[i] - hit_y[j]) < 14.0f) seen = 1;
        if (seen) continue;
        float ix = nx[i], iy = ny[i] + 26.0f;                 /* the target, below its number */
        spawn(P_FLASH, ix, iy, 0, 0, 0.18f, 30.0f * (0.7f + 0.3f * strength), 255, 236, 200);
        int sparks = (int)(8.0f + 14.0f * strength);
        for (int k = 0; k < sparks; k++) {
            float ang = frand() * 6.2831853f, sp = 70.0f + frand() * 140.0f;
            spawn(P_SPARK, ix, iy, cosf(ang) * sp, sinf(ang) * sp - 50.0f, 0.25f + frand() * 0.3f,
                  0.9f + frand() * 0.6f, 255, 245, 190);
        }
    }
    nhits = n;
    memcpy(hit_x, nx, sizeof nx);
    memcpy(hit_y, ny, sizeof ny);
}

/* embers rise from warm light (fire), twinkles sparkle on cool bright light */
static void fx_spawn_from_light(int w, int h, const uint32_t *pal, float dt, float strength) {
    if (light_amount < 3.0f) return;
    int warm = light_rgb[0] > light_rgb[1] * 1.15f && light_rgb[0] > light_rgb[2] * 1.5f;
    float rate = fminf(90.0f, light_amount * 0.5f) * strength;       /* per second */
    static float carry;
    carry += rate * dt;
    while (carry >= 1.0f) {
        carry -= 1.0f;
        for (int tries = 0; tries < 12; tries++) {                    /* a random bright pixel */
            int x = (int)(light_cx + (frand() - 0.5f) * 80.0f), y = (int)(light_cy + (frand() - 0.5f) * 80.0f);
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            uint8_t c = layer[L_ACTION][y][x];
            if (!c) continue;
            uint32_t col = pal[c & 0x3F];
            if (((col >> 16 & 255) < 170) && ((col >> 8 & 255) < 170) && ((col & 255) < 170)) continue;
            if (warm)
                spawn(P_EMBER, (float)x, (float)y, (frand() - 0.5f) * 30.0f, -25.0f - frand() * 40.0f,
                      0.7f + frand() * 0.9f, 1.1f + frand() * 0.7f, 255, 150 + (int)(frand() * 70), 60);
            else
                spawn(P_TWINKLE, (float)x, (float)y, 0, 0, 0.25f + frand() * 0.2f, 1.2f + frand() * 0.8f,
                      (int)(col >> 16 & 255) / 2 + 128, (int)(col >> 8 & 255) / 2 + 128, (int)(col & 255) / 2 + 128);
            break;
        }
    }
}

static void fx_update(float dt) {
    int j = 0;
    for (int i = 0; i < nparts; i++) {
        Particle *p = &parts[i];
        p->life -= dt;
        if (p->life <= 0) continue;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        if (p->kind == P_SPARK) { p->vy += 320.0f * dt; p->vx *= 0.96f; }
        if (p->kind == P_EMBER) { p->vx += (frand() - 0.5f) * 60.0f * dt; p->vy *= 0.995f; }
        parts[j++] = *p;
    }
    nparts = j;
}

/* additive soft dot at output resolution, kept off the windows */
static void add_dot(uint32_t *out, int stride, int ow, int oh, int scale, float X, float Y, float R,
                    float r, float g, float b) {
    int x0 = (int)floorf(X - R), x1 = (int)ceilf(X + R), y0 = (int)floorf(Y - R), y1 = (int)ceilf(Y + R);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= ow) x1 = ow - 1;
    if (y1 >= oh) y1 = oh - 1;
    float inv = 1.0f / (R * R);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            if (layer[L_UI][y / scale][x / scale]) continue;
            float dx = (float)x + 0.5f - X, dy = (float)y + 0.5f - Y, d2 = (dx * dx + dy * dy) * inv;
            if (d2 >= 1.0f) continue;
            float a = (1.0f - d2) * (1.0f - d2);
            uint32_t c = out[(size_t)y * (size_t)stride + (size_t)x];
            int cr = (int)(c >> 16 & 255) + (int)(r * a), cg = (int)(c >> 8 & 255) + (int)(g * a),
                cb = (int)(c & 255) + (int)(b * a);
            out[(size_t)y * (size_t)stride + (size_t)x] = 0xFF000000u | (uint32_t)(cr > 255 ? 255 : cr) << 16 |
                                                          (uint32_t)(cg > 255 ? 255 : cg) << 8 |
                                                          (uint32_t)(cb > 255 ? 255 : cb);
        }
    }
}

/* particles, hit flashes and the lens flare, drawn over the composed frame */
static void fx_draw(uint32_t *out, int stride, int w, int h, int scale, float cam_x, float cam_y, float zoom,
                    float strength) {
    int ow = w * scale, oh = h * scale;
    float s = (1.0f + F_ENEMY * (zoom - 1.0f)) * cl_z, cxs = w / 2.0f, cys = h / 2.0f;
    for (int i = 0; i < nparts; i++) {
        const Particle *p = &parts[i];
        float qx = cxs + (p->x - cl_x - F_ENEMY * cam_x) * s, qy = cys + (p->y - cl_y_en - F_ENEMY * cam_y) * s;
        float age = 1.0f - p->life / p->max_life;            /* 0 new .. 1 gone */
        float X = qx * (float)scale, Y = qy * (float)scale;
        float a, R;
        switch (p->kind) {
        case P_FLASH:
            R = p->size * (0.35f + 0.65f * sqrtf(age)) * (float)scale;
            a = (1.0f - age) * 0.85f * strength;
            add_dot(out, stride, ow, oh, scale, X, Y, R, p->r * a, p->g * a, p->b * a);
            break;
        case P_SPARK:
            R = p->size * (float)scale;
            a = (1.0f - age) * strength;
            add_dot(out, stride, ow, oh, scale, X, Y, R + 0.6f * (float)scale, p->r * a, p->g * (1.0f - 0.4f * age) * a,
                    p->b * (1.0f - age) * a);
            break;
        case P_EMBER:
            R = p->size * (float)scale;
            a = sinf(age * 3.14159f) * (0.8f + 0.5f * frand()) * strength * 1.4f;   /* glow up, fade, flicker */
            add_dot(out, stride, ow, oh, scale, X, Y, R + 0.5f * (float)scale, p->r * a,
                    p->g * (1.0f - 0.5f * age) * a, p->b * a);
            break;
        default:   /* twinkle */
            R = p->size * (float)scale * (1.0f - age);
            a = (1.0f - age) * strength;
            add_dot(out, stride, ow, oh, scale, X, Y, R + 0.5f * (float)scale, p->r * a, p->g * a, p->b * a);
            break;
        }
    }
    /* lens flare when the effects are bright: faint ghosts mirrored through the screen centre. (There was a
     * horizontal streak through the light too: across an enemy casting, a bright line straight through its
     * picture, it read as the picture torn in two -- PsiLok saw it on Xe-A-Thoul, 2026-11-19. Gone.) */
    float flare = (light_amount - 40.0f) / 160.0f;
    if (flare <= 0.0f) return;
    if (flare > 1.0f) flare = 1.0f;
    flare *= strength * 0.8f;
    float lx = (cxs + (light_cx - cl_x - F_ENEMY * cam_x) * s) * (float)scale;
    float ly = (cys + (light_cy - cl_y_en - F_ENEMY * cam_y) * s) * (float)scale;
    float m = fmaxf(light_rgb[0], fmaxf(light_rgb[1], light_rgb[2]));
    float tr = m > 0 ? light_rgb[0] / m : 1, tg = m > 0 ? light_rgb[1] / m : 1, tb = m > 0 ? light_rgb[2] / m : 1;
    float ccx = (float)ow / 2.0f, ccy = (float)oh / 2.0f;
    static const float pos[3] = {0.55f, 1.25f, 1.7f}, rad[3] = {9.0f, 15.0f, 5.0f};
    for (int i = 0; i < 3; i++) {
        float gx = lx + (ccx - lx) * pos[i] * 2.0f, gy = ly + (ccy - ly) * pos[i] * 2.0f;
        float a = flare * 38.0f;
        add_dot(out, stride, ow, oh, scale, gx, gy, rad[i] * (float)scale, a * tr * 0.8f, a * tg, a * (0.5f + 0.5f * tb));
    }
}

/* the camera of the last composed frame, for overlays drawn over it */
static int cam_valid;
static float cam_last_x, cam_last_y, cam_last_zoom, cam_last_w, cam_last_h, cam_last_en;

void depth_to_screen(int party, float x, float y, float *ox, float *oy) {
    if (!cam_valid) { *ox = x; *oy = y; return; }
    float f = party ? F_PARTY : F_ENEMY, s = (1.0f + f * (cam_last_zoom - 1.0f)) * cl_z;
    float cx = cam_last_w / 2.0f, cy = party ? (float)PARTY_FEET_Y : cam_last_h / 2.0f;
    *ox = cx + (x - f * (party ? cam_last_x : cam_last_en) - cl_x) * s;                 /* (cl_*: a close-up) */
    *oy = cy + (y - (party ? 0.0f : f * cam_last_y) - (party ? cl_y_pa : cl_y_en)) * s;
}

/* source coordinate for every output column and row, per layer */
static int16_t col_bg[VDP_MAX_W * MAX_SCALE], col_en[VDP_MAX_W * MAX_SCALE], col_pa[VDP_MAX_W * MAX_SCALE];
static int16_t row_bg[VDP_MAX_H * MAX_SCALE], row_en[VDP_MAX_H * MAX_SCALE], row_pa[VDP_MAX_H * MAX_SCALE];
/* the fog's noise rows and columns, and how thick it is on each row */
static uint8_t fog_row1[VDP_MAX_H * MAX_SCALE], fog_row2[VDP_MAX_H * MAX_SCALE];
static uint8_t fog_col1[VDP_MAX_W * MAX_SCALE], fog_col2[VDP_MAX_W * MAX_SCALE];
static uint16_t fog_profile[VDP_MAX_H * MAX_SCALE];
static uint8_t mimg[VDP_MAX_H][VDP_MAX_W];                /* the camera pan: the others, whole, at their places */

/* Scale2x (depth_set_filter; scalex.h; GitHub issue 4). The filter rounds off the stair-steps of a
 * picture at the game's size, and there is no such picture of a battle: its layers are put together
 * at the display's scale, each through its own camera. So each layer goes through the filter first,
 * on its own (as palette numbers, 0 = nothing there: a sprite's outline is rounded against whatever
 * shows behind it), and the cameras read the enlarged layers. A layer is enlarged by the composing
 * scale itself, so at rest a pixel of the output is a pixel of the enlarged layer.
 *
 * The planes: the six layers, the sprites on the party (near_px) and the pan's picture of the others
 * (mimg), and one that stays empty, read in place of a layer with nothing on it. */
enum { FINE_NEAR = NLAYERS, FINE_MIMG, FINE_ZERO, NFINE };
#define FINE_W (VDP_MAX_W * MAX_SCALE)
#define FINE_H (VDP_MAX_H * MAX_SCALE)
static int fine_want;
static uint8_t *fine_buf;
void depth_set_filter(int on) { fine_want = on != 0; }
static uint8_t *fine_plane(int n) { return fine_buf + (size_t)n * FINE_W * FINE_H; }
static int fine_ready(void) {
    if (!fine_buf) fine_buf = calloc(NFINE, (size_t)FINE_W * FINE_H);
    return fine_buf != NULL;
}
/* a layer through the filter, f times its size (rows of w * f): where `only` is given, just its
 * pixels. The values kept are the colour (and, keep_hi, the sprite's priority) with bit 6 set, so
 * the same colour at two priorities is one colour to the filter and nothing opaque is 0 */
static const uint8_t *fine_make(int plane, uint8_t (*src)[VDP_MAX_W], uint8_t (*only)[VDP_MAX_W], int keep_hi,
                                int w, int h, int f) {
    static uint8_t norm[VDP_MAX_H][VDP_MAX_W];
    uint8_t keep = keep_hi ? 0xBF : 0x3F, any = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t c = only && !only[y][x] ? 0 : src[y][x];
            norm[y][x] = c ? (uint8_t)((c & keep) | 0x40) : 0;
            any |= norm[y][x];
        }
    if (!any) return fine_plane(FINE_ZERO);
    scalex_upscale8(&norm[0][0], VDP_MAX_W, w, h, fine_plane(plane), w * f, f);
    return fine_plane(plane);
}
/* the maps into the enlarged layers (build_map's, f times as fine), and the game-size maps made
 * from them, so the two never disagree about which game pixel an output pixel shows */
static int16_t colf_bg[VDP_MAX_W * MAX_SCALE], colf_en[VDP_MAX_W * MAX_SCALE], colf_pa[VDP_MAX_W * MAX_SCALE];
static int16_t rowf_bg[VDP_MAX_H * MAX_SCALE], rowf_en[VDP_MAX_H * MAX_SCALE], rowf_pa[VDP_MAX_H * MAX_SCALE];
static void build_map_fine(int16_t *fine, int16_t *map, int n, int scale, int f, int size, float center,
                           float factor, float zoom, float cam, int mirror, float zmul, float csrc) {
    float s = (1.0f + factor * (zoom - 1.0f)) * zmul;
    int fsize = size * f;
    for (int i = 0; i < n; i++) {
        float q = ((float)i + 0.5f) / (float)scale;
        int p = (int)floorf((csrc + (q - center) / s + factor * cam) * (float)f);
        if (mirror) {
            if (p < 0) p = -p - 1;
            if (p >= fsize) p = 2 * fsize - p - 1;
            if (p < 0) p = 0;
            if (p >= fsize) p = fsize - 1;
        } else if (p < 0 || p >= fsize) {
            p = -1;
        }
        fine[i] = (int16_t)p;
        map[i] = (int16_t)(p < 0 ? -1 : p / f);
    }
}

/* The picture's main pass, a row of the output at a time: for each pixel the
 * nearest thing there, through each layer's own camera. What a row shows
 * depends only on the source rows its layers fall on and on its fog, so a
 * row with the same ones as the row above (most rows, the picture being
 * several times the game's size) is a copy of it. Rows are drawn in pieces
 * on several cores (par.h): a piece writes only its own rows.
 *
 * The layers are read through pointers and maps of their own: the game's
 * layers and the game-size maps, or, with Scale2x, the enlarged layers and
 * the fine maps. What stays at the game's size either way (which party
 * pixels were put back, the light) is read through the game-size maps. */
typedef struct {
    uint32_t *out;
    int out_stride, scale, ow;
    const uint32_t *pal, *tpal;
    int panning, t_out, a_out, lit, fog_on, tint_r, tint_g, tint_b;
    int t_dy, a_dy, oh;                              /* the step (Camera off): the one stood there up, the others
                                                      * down (output pixels), the others in front; the rows */
    const uint8_t *L[NLAYERS], *mi;                  /* the layers and the pan's picture, rows of ls */
    int ls, ui_div;                                  /* (ui_div: output pixels to a pixel of the windows' layer) */
    const int16_t *cu;                               /* the windows' column at each of the output's */
    const int16_t *cb, *ce, *cp, *rb, *re, *rp;      /* the maps into them */
    const uint32_t *own_a, *own_s;                   /* a mod's own colours at the game's size, plane A's and the sprites'
                                                      * (spritemod_own_take); NULL: none */
    int moves;                                       /* the party's moves are on: mv_off says which row a pixel of theirs is from */
    const uint32_t *own_m;                           /* ... and those of the others the port puts back (mimg) */
    int stands;                                      /* someone standing, finer in a mod than the game's (st_find) */
    int figs;                                        /* one of the party striking, finer in a mod than the game's (fig_find) */
    int w, h;                                                 /* the picture's size (soft shadows) */
    const int16_t *fu, *fe, *fp;                              /* first_columns of the windows' map, the enemies', the party's */
} Rows;
static int8_t mv_off[2][VDP_MAX_H][VDP_MAX_W];   /* how many rows further up it comes from (mv_shift): the layer's; mimg's */
static int8_t mv_rowoff[5][VDP_MAX_H];           /* ... by whose it is, and the row */

/* One of the party at an enemy as a mod draws them (spritemod_figure): what each number of its picture is as a colour
 * this frame, under the storm's light as the palette is */
#define FIG_LUTS 16
static struct { const SpritemodColour *cols; int line; uint32_t c[256]; } fig_luts[FIG_LUTS];
static int fig_luts_n;
static const uint32_t *fig_pal, *fig_tpal;               /* (the palette, and under that light: depth_compose) */
static int bd_tint, bd_tm[3], bd_ta[3];
static const uint32_t *fig_lut(const SpritemodFigure *g) {
    for (int i = 0; i < fig_luts_n; i++) if (fig_luts[i].cols == g->cols && fig_luts[i].line == g->line) return fig_luts[i].c;
    int at = fig_luts_n < FIG_LUTS ? fig_luts_n++ : FIG_LUTS - 1;
    uint32_t *c = fig_luts[at].c;
    fig_luts[at].cols = g->cols;
    fig_luts[at].line = g->line;
    for (int i = 0; i < 256; i++) c[i] = fig_tpal[g->line | (i & 15)];
    for (int i = 0; i < g->ncols && i < SPRITEMOD_COLOURS_MAX; i++) {
        uint32_t v = spritemod_colour_now(&g->cols[i], fig_pal[g->line | (g->cols[i].anchor & 15)]);
        c[32 + i] = bd_tint ? tinted(v, bd_tm[0], bd_tm[1], bd_tm[2], bd_ta[0], bd_ta[1], bd_ta[2]) : v;
    }
    return c;
}
/* ... and, with more than one pixel to each of the game's, where in the picture of the enemies' layer they are: which of
 * fig_up + 1, and the output's columns and rows in quarters of a game pixel */
static uint8_t fig_at[VDP_MAX_H][VDP_MAX_W];
static struct { const uint8_t *px; const uint32_t *lut; int x0, y0, w, h, res; } fig_up[FIG_LUTS];
static int16_t fig_cx[VDP_MAX_W * MAX_SCALE], fig_cy[VDP_MAX_H * MAX_SCALE];
static int fig_find(const VdpLine *lines, int w, int h) {
    int n = 0, any = 0;
    uint8_t of[128];
    memset(of, 0, sizeof of);
    for (int i = 0; i < 80; i++) {
        const SpritemodFigure *g = spritemod_figure(i);
        if (!g || g->res < 2) continue;
        int k = 0;
        while (k < n && (fig_up[k].px != g->px || fig_up[k].x0 != g->x0 - vdp_view_x0 || fig_up[k].y0 != g->y0)) k++;
        if (k == FIG_LUTS) continue;
        if (k == n) {
            fig_up[n].px = g->px; fig_up[n].lut = fig_lut(g); fig_up[n].res = g->res; fig_up[n].w = g->w * g->res; fig_up[n].h = g->h * g->res;
            fig_up[n].x0 = g->x0 - vdp_view_x0; fig_up[n].y0 = g->y0;
            n++;
        }
        of[i] = (uint8_t)(k + 1);
    }
    if (!n) return 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t s = lines[y].sprite[x];
            fig_at[y][x] = s && layer[L_ACTION][y][x] == s ? of[lines[y].sprite_no[x] & 127] : 0;
            any |= fig_at[y][x];
        }
    return any;
}
/* figure k's pixel at the output's X, Y: its colour in *to; 0: nothing there */
/* The party in their row as a mod draws them (spritemod_stand). Their cells are in the party's layer at the game's size
 * already. What is done here: the others, whom the port puts back while the view turns to one of them (mimg), get the
 * mod's picture in place of the game's; and where a mod has more than one pixel to each of the game's, the picture is
 * read as the mod has it, through the party's camera. x0, y0: the picture's corner on the screen, game pixels */
static struct { const SpritemodFigure *g; const uint32_t *lut; int x0, y0, under, back; } st_up[5];
static uint8_t st_at[2][VDP_MAX_H][VDP_MAX_W];           /* whose finer picture is there (1-5): the layer's; mimg's */
static int16_t st_cx[VDP_MAX_W * MAX_SCALE], st_cy[VDP_MAX_H * MAX_SCALE];   /* the output's, quarters of a game pixel */
static uint32_t st_own[VDP_MAX_H * VDP_MAX_W];           /* mimg's: a mod's own colours at the game's size, as own_or reads them */

static void st_begin(void) {
    for (int k = 0; k < 5; k++) {
        int kept = 0, px, py;
        const SpritemodFigure *g = spritemod_stand(k, &kept);
        st_up[k].g = g;
        st_up[k].under = 0;
        st_up[k].back = kept;
        if (!g) continue;
        vdp_plane_xy(0, vdp_view_x0, 128, &px, &py);          /* (their row: a plane moves as one there) */
        st_up[k].x0 = ((g->x0 - px + 64) & 511) - 64;
        st_up[k].y0 = ((g->y0 - py + 128) & 255);
    }
}
/* the picture of the others: each the port puts back, as the mod has them. Returns the plane of own colours, or NULL */
static const uint32_t *st_back(uint8_t img[VDP_MAX_H][VDP_MAX_W], uint8_t whose[VDP_MAX_H][VDP_MAX_W], int w, int h) {
    int seen[6] = {0}, own = 0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) seen[whose[y][x]] = 1;
    for (int k = 0; k < 5; k++) {
        const SpritemodFigure *g = st_up[k].g;
        if (!seen[k + 1]) st_up[k].back = 0;
        if (!g || !st_up[k].back) continue;
        for (int y = 0; y < g->h; y++)
            for (int x = 0; x < g->w; x++) {
                int X = st_up[k].x0 + x, Y = st_up[k].y0 + y, v = g->small[y * g->w + x], c;
                if (X < 0 || Y < 0 || X >= w || Y >= h || (whose[Y][X] && whose[Y][X] != k + 1)) continue;
                img[Y][X] = v ? (uint8_t)(0x80 | g->line | v) : 0;
                whose[Y][X] = v ? (uint8_t)(k + 1) : 0;
                if (!g->ncols || g->res > 1) continue;
                if (!own) { own = 1; memset(st_own, 0, sizeof st_own); }
                c = g->px[y * g->w + x];
                if (c >= 32 && c - 32 < g->ncols)
                    st_own[(size_t)Y * VDP_MAX_W + (size_t)X] = (uint32_t)img[Y][X] << 24
                        | (spritemod_colour_now(&g->cols[c - 32], vdp_color(g->line | (g->cols[c - 32].anchor & 15))) & 0xFFFFFFu);
            }
    }
    return own ? st_own : NULL;
}
/* where the finer ones are, now all have been moved; gone: bit k, not at their place. 0: none */
static int st_find(const VdpLine *lines, int w, int h, int panning, int pan_m, unsigned gone) {
    int any = 0;
    memset(st_at, 0, sizeof st_at);
    for (int k = 0; k < 5; k++) {
        const SpritemodFigure *g = st_up[k].g;
        if (!g || g->res < 2 || (gone >> k & 1)) continue;
        st_up[k].lut = fig_lut(g);
        int under = 0, all = 0;
        for (int Y = st_up[k].y0 - 8; Y < st_up[k].y0 + g->h + 8; Y++) {
            if (Y < 0 || Y >= h) continue;
            int y = Y - mv_rowoff[k][Y];
            if (y < st_up[k].y0 || y >= st_up[k].y0 + g->h || y < 0 || y >= h) continue;
            for (int x = st_up[k].x0; x < st_up[k].x0 + g->w; x++) {
                int cx = x - st_up[k].x0, cy = y - st_up[k].y0;
                if (x < 0 || x >= w) continue;
                if (panning && st_up[k].back) { st_at[1][Y][x] = (uint8_t)(k + 1); any = 1; continue; }
                if ((panning && k != pan_m) || lines[y].win_in[x]
                    || spritemod_stand_cell(((g->y0 + cy) >> 3 & 31) * 64 + ((g->x0 + cx) >> 3 & 63)) != k + 1) continue;
                st_at[0][Y][x] = (uint8_t)(k + 1);
                if (layer[L_PARTY][Y][x]) { all++; under += party_under[Y][x] != 0; }
                any = 1;
            }
        }
        st_up[k].under = under * 2 > all;
    }
    return any;
}
/* the party's pixel at the output's X, Y (of the layer, m 0, or of mimg, 1), c the number it has at the game's size.
 * Returns c; or, where a finer picture is, nothing (0), or a number with the colour in *to and *k whose it is (less than 0:
 * the picture at the game's size has nothing there) */
static inline int st_pixel(int m, int X, int Y, int c, uint32_t *to, int *k) {
    int x = st_cx[X], y = st_cy[Y], i, v;
    if (x < 0 || y < 0 || !(i = st_at[m][y >> 2][x >> 2])) return c;
    const SpritemodFigure *g = st_up[i - 1].g;
    x = ((x - st_up[i - 1].x0 * 4) * g->res) >> 2;
    y = ((y - (st_up[i - 1].y0 + mv_rowoff[i - 1][y >> 2]) * 4) * g->res) >> 2;
    if (x < 0 || y < 0 || x >= g->w * g->res || y >= g->h * g->res || !(v = g->px[y * g->w * g->res + x])) return 0;
    *to = st_up[i - 1].lut[v];
    *k = c ? i : -i;
    return c ? c : 1;
}

static inline int fig_pixel(int k, int X, int Y, uint32_t *to) {
    int res = fig_up[k].res, x = (fig_cx[X] * res >> 2) - fig_up[k].x0 * res, y = (fig_cy[Y] * res >> 2) - fig_up[k].y0 * res, c;
    if (x < 0 || y < 0 || x >= fig_up[k].w || y >= fig_up[k].h || !(c = fig_up[k].px[(size_t)y * (size_t)fig_up[k].w + (size_t)x])) return 0;
    *to = fig_up[k].lut[c];
    return 1;
}

/* the storm's light this frame (weather.c), for what the port draws of a stage itself: on, each channel's share
 * of 256, what is added */
static int bd_tm[3] = {256, 256, 256};                   /* (bd_tint, bd_ta: above) */

/* Zio's stage (depth_set_backdrops). The game's own is a band of blue cloud 320 wide and 112 high: black bars at
 * the sides in widescreen, and a black notch under it that shows whenever the party's windows are away. The
 * port's: a floor of fog to every edge of the view, seen in perspective under a black sky, welling up at Zio's
 * feet and flowing out from them (a noise carried outward in two phases that take turns, so it never jumps), a
 * bank of it standing against the sky at the horizon. Made each frame at twice the game's size in the stage's own
 * space, and shown through the enemies' camera, so Zio's feet stay where they are in it; it takes the game's
 * fades from the game's own picture (how bright and how white its cloud is). */
#define ZF_RES     2
#define ZF_MX      32                    /* the stage beyond the view, game pixels a side (the camera's drift, its turn) */
#define ZF_MY      8
#define ZF_W       ((VDP_MAX_W + 2 * ZF_MX) * ZF_RES)
#define ZF_H       ((VDP_MAX_H + 2 * ZF_MY) * ZF_RES)
#define ZF_HORIZON 60                    /* game y */
#define ZF_FLOOR   ((ZF_HORIZON + ZF_MY) * ZF_RES)      /* ... and its row in the buffer: the floor's furthest */
#define ZF_FEET    119.0f                /* the foot of his picture */
#define ZF_HEEL    115.0f                /* his heels: where the fog flows out from, and how near he stands */
#define ZF_Z0      (2400.0f / (ZF_HEEL - ZF_HORIZON + 6.0f))
#define ZF_CYCLE   2.6f                  /* s: a phase of the flow */
#define ZF_LEN     26.0f                 /* how far it carries the fog, floor units */
#define ZF_WISP_TOP 124.0f               /* how far above his feet the wisps reach, game pixels */
#define ZF_HIGH    15.0f                 /* a billow's height at most, game pixels at his feet (more nearer, less further) */
static uint32_t zf_buf[ZF_H][ZF_W];
static uint8_t zf_base[ZF_H][ZF_W];                     /* how near the fog at a pixel stands: its foot's game row + 1 (0: none) */
static uint8_t zf_feet[VDP_MAX_H][VDP_MAX_W];           /* the feet of what the game drew at a pixel, game row: fog that stands
                                                         * nearer goes over it (the enemies: his; a sprite: its object's) */
static int16_t zf_col[VDP_MAX_W * MAX_SCALE], zf_row[VDP_MAX_H * MAX_SCALE];
static int zf_want = 1, zf_on;
void depth_set_backdrops(int on) { zf_want = on != 0; }
/* x0 to x1 - 1: the columns the camera shows, 16 at a time (what is beside them is not drawn); wisp: how far the wisps are
 * up, 0..1 */
typedef struct { float t, cx, dim, white; int bh, x0, x1; float wisp; } ZfGen;
static float zf_wisp;

static inline float zf_noise(float x, float y) {
    float fx = floorf(x), fy = floorf(y), ax = x - fx, ay = y - fy;
    int x0 = (int)fx & (NOISE - 1), y0 = (int)fy & (NOISE - 1), x1 = (x0 + 1) & (NOISE - 1), y1 = (y0 + 1) & (NOISE - 1);
    float a = (float)noise[y0][x0] + ((float)noise[y0][x1] - (float)noise[y0][x0]) * ax;
    float b = (float)noise[y1][x0] + ((float)noise[y1][x1] - (float)noise[y1][x0]) * ax;
    return (a + (b - a) * ay) * (1.0f / 255.0f);
}

static inline uint32_t zf_color(float v, const ZfGen *g) {
    static const float RAMP[5][4] = {{0.00f, 0, 0, 0}, {0.14f, 3, 8, 46}, {0.42f, 12, 44, 170}, {0.70f, 64, 132, 238},
                                     {1.00f, 218, 236, 255}};
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    int i = v < RAMP[1][0] ? 0 : v < RAMP[2][0] ? 1 : v < RAMP[3][0] ? 2 : 3;
    float k = (v - RAMP[i][0]) / (RAMP[i + 1][0] - RAMP[i][0]);
    float cr = (RAMP[i][1] + (RAMP[i + 1][1] - RAMP[i][1]) * k) * g->dim;
    float cg = (RAMP[i][2] + (RAMP[i + 1][2] - RAMP[i][2]) * k) * g->dim;
    float cb = (RAMP[i][3] + (RAMP[i + 1][3] - RAMP[i][3]) * k) * g->dim;
    cr += (255.0f - cr) * g->white; cg += (255.0f - cg) * g->white; cb += (255.0f - cb) * g->white;
    return 0xFF000000u | (uint32_t)cr << 16 | (uint32_t)cg << 8 | (uint32_t)cb;
}

/* It is a sum of noises at some 400,000 points a frame, whatever size the port's picture is composed at, so nothing the
 * app does for a slow machine makes it any smaller (detail_watch in main_sdl.c): it has to be cheap. The points are
 * taken four at a time (four.h), and what many of them share is worked out once a frame, here: the colours by their
 * light, how high the bank's tongues stand, and what is the same all along a row of the floor. */
#define ZF_SHADES 1024                   /* the light's steps, to 1.0 (the brightest billows are a little past it) */
static uint32_t zf_shade[ZF_SHADES + ZF_SHADES / 4];
static float zf_tongue[2][ZF_W + ZF_FLOOR];             /* 1 / their height, every quarter of a game pixel (even ones, odd ones) */
static struct { float fz, side, high, amb; int32_t far; } zf_line[ZF_H - ZF_FLOOR];
static void zf_ready(const ZfGen *g) {
    for (int i = 0; i < ZF_SHADES + ZF_SHADES / 4; i++) zf_shade[i] = zf_color(((float)i + 0.5f) / ZF_SHADES, g);
    /* (tongues of it, tall and short, leaning and drifting; thin at their tips) */
    for (int i = g->x0 * 2; i < g->x1 * 2 + ZF_FLOOR; i++) {
        float lean = ((float)i + 0.5f) * 0.25f - ZF_MX - g->cx;
        zf_tongue[i & 1][i >> 1] = 1.0f / (5.0f + 22.0f * zf_noise(lean * 0.5f + g->t * 2.4f + 300.0f, 40.0f + g->t * 1.0f)
                                                + 14.0f * zf_noise(lean * 2.3f - g->t * 6.0f, 90.0f + g->t * 2.2f));
    }
    for (int by = ZF_FLOOR; by < g->bh; by++) {
        float d = ((float)by + 0.5f) / ZF_RES - ZF_MY - ZF_HORIZON, zf = 2400.0f / (d + 6.0f);
        int i = by - ZF_FLOOR;
        zf_line[i].fz = ZF_Z0 - zf;                           /* how far off, floor units (his heels: 0) */
        zf_line[i].side = zf * (1.0f / 60.0f);                /* a game pixel, floor units */
        zf_line[i].high = ZF_HIGH * (d + 6.0f) * (ZF_RES / 65.0f);     /* a billow at most, rows */
        zf_line[i].amb = 0.22f + 0.10f / (1.0f + d * 0.07f);
        zf_line[i].far = (int32_t)(((ZF_Z0 - zf) * 2.6f + 140.0f) * 256.0f);
    }
}

/* first, a row at a time, the sky and the bank against it */
static void zf_rows(void *ctx, int y0, int y1) {
    static const float FIRST[4] = {0.0f, 1.0f, 2.0f, 3.0f};
    const ZfGen *g = ctx;
    for (int by = y0; by < y1; by++) {
        float gy = ((float)by + 0.5f) / ZF_RES - ZF_MY, above = ZF_HORIZON - gy;
        uint32_t *dst = zf_buf[by];
        memset(&zf_base[by][g->x0], 0, (size_t)(g->x1 - g->x0));
        if (by >= ZF_FLOOR) continue;                         /* the floor: zf_cols */
        if (above > 44.0f) {                                  /* the sky */
            for (int bx = g->x0; bx < g->x1; bx++) dst[bx] = zf_shade[0];
            continue;
        }
        /* the bank's top against it, and its glow */
        const float *tongue = &zf_tongue[(ZF_FLOOR - by) & 1][(ZF_FLOOR - by) >> 1];
        F4 glow = f4(0.09f / (1.0f + above * 0.25f));
        I4 ny = i4((int32_t)((above * 3.4f + g->t * 3.0f) * 256.0f));
        for (int bx = g->x0; bx < g->x1; bx += 4) {
            F4 gx = f4_add(f4_mul(f4_load(FIRST), f4(1.0f / ZF_RES)), f4(((float)bx + 0.5f) / ZF_RES - ZF_MX - g->cx));
            F4 k = f4_max(f4(0.0f), f4_sub(f4(1.0f), f4_mul(f4(above), f4_load(&tongue[bx]))));
            F4 n = noise_four(f4_int(f4_mul(f4_sub(f4_mul(gx, f4(2.6f)), f4(g->t * 7.0f)), f4(128.0f))), ny);
            /* glow + k (0.70 (0.35 + 0.65 k) + (n - 0.5) 0.7) */
            F4 v = f4_add(f4_mul(k, f4(0.70f * 0.65f)), f4_add(f4_mul(n, f4(0.7f / NOISE_FOUR_ONE)), f4(0.70f * 0.35f - 0.35f)));
            v = f4_max(f4(0.0f), f4_min(f4(1.0f), f4_add(glow, f4_mul(k, v))));
            i4_store(&dst[bx], i4_look(zf_shade, f4_int(f4_mul(v, f4(ZF_SHADES)))));
        }
    }
}

/* then the floor, sixteen columns at a time, from the nearest row back. At each point of it stands a billow: how high is
 * the flow's noise, carried outward from his heels, and with that goes the light there. It stands up from its point
 * (taller the nearer) and shows where nothing nearer does -- dark at its foot, pale to white at its top. So on the way
 * back only the tops that show are marked, each in its row; then, from the furthest one down, a pixel shows the billow
 * whose top was passed last. Each pixel keeps how near its billow stands (zf_base), so he stands in it: zf_over. */
#define ZF_BAND 16
/* see-through at their tops: where a nearer billow's edge (row y) stands against a further one, the two blend over a few
 * pixels, the nearer the more, downward */
static inline void zf_edge(int y, int bx) {
    uint32_t back = zf_buf[y - 1][bx];
    for (int j = 0; j < 3 && zf_base[y + j][bx] == zf_base[y][bx]; j++) {
        uint32_t c = zf_buf[y + j][bx], a = j == 0 ? 150 : j == 1 ? 95 : 45;       /* the further one's share */
        zf_buf[y + j][bx] = 0xFF000000u | ((((back >> 16 & 255) * a + (c >> 16 & 255) * (255 - a)) / 255) << 16)
                          | ((((back >> 8 & 255) * a + (c >> 8 & 255) * (255 - a)) / 255) << 8)
                          | (((back & 255) * a + (c & 255) * (255 - a)) / 255);
    }
}

static void zf_cols(void *ctx, int x0, int x1) {
    const ZfGen *g = ctx;
    float ph1 = fmodf(g->t / ZF_CYCLE, 1.0f), ph2 = fmodf(ph1 + 0.5f, 1.0f);
    float w1 = 1.0f - fabsf(2.0f * ph1 - 1.0f), w2 = 1.0f - w1, wn = 1.0f / sqrtf(w1 * w1 + w2 * w2);
    F4 a1 = f4(ph1 * ZF_LEN), a2 = f4(ph2 * ZF_LEN), k1 = f4(1.9f * wn * w1 / NOISE_FOUR_ONE), k2 = f4(1.9f * wn * w2 / NOISE_FOUR_ONE);
    F4 rest = f4(0.48f - 1.9f * wn * 0.725f - 0.35f), finer = f4(2.7f), beside = f4(11.0f * 128.0f), less = f4(0.45f);
    F4 last = f4(ZF_SHADES + ZF_SHADES / 4 - 1);              /* (the light where nobody stands means nothing: kept in the table) */
    float light[(ZF_H - ZF_FLOOR) * ZF_BAND * 2];             /* a billow's light at its foot; how it grows up to its top */
    int32_t tops[ZF_H + 1][ZF_BAND];                          /* whose top is in this row, + 1 (in the one past the last: does not show) */
    for (x0 += g->x0, x1 += g->x0; x0 < x1; x0 += ZF_BAND) {
        F4 gx[ZF_BAND / 4];
        I4 up[ZF_BAND / 4];                                   /* the highest row that anything nearer reaches */
        for (int i = 0; i < ZF_BAND / 4; i++) {
            float at[4];
            for (int j = 0; j < 4; j++) at[j] = ((float)(x0 + i * 4 + j) + 0.5f) / ZF_RES - ZF_MX - g->cx;
            gx[i] = f4_load(at);
            up[i] = i4(g->bh);
        }
        memset(tops, 0, (size_t)(g->bh + 1) * sizeof tops[0]);
        for (int row = g->bh - ZF_FLOOR - 1; row >= 0; row--) {
            float fz = zf_line[row].fz;
            F4 side = f4(zf_line[row].side), px = f4(3.0f * 128.0f), pz = f4(fz * 9.0f * 256.0f);
            for (int i = 0; i < ZF_BAND / 4; i++) {
                /* the point, and where the flow has it from in each of its two phases */
                F4 fx = f4_mul(gx[i], side), r2 = f4_add(f4_mul(fx, fx), f4(fz * fz));
                F4 inv = f4_div(f4(1.0f), f4_add(f4_sqrt(r2), f4(0.001f)));
                F4 s1 = f4_sub(f4(1.0f), f4_mul(a1, inv)), s2 = f4_sub(f4(1.0f), f4_mul(a2, inv));
                F4 p1x = f4_mul(f4_mul(fx, px), s1), p1z = f4_mul(pz, s1);
                F4 p2x = f4_add(f4_mul(f4_mul(fx, px), s2), f4(97.0f * 128.0f)), p2z = f4_add(f4_mul(pz, s2), f4(31.0f * 256.0f));
                F4 n1 = f4_add(noise_four(f4_int(p1x), f4_int(p1z)),
                               f4_mul(less, noise_four(f4_int(f4_add(f4_mul(p1x, finer), beside)), f4_int(f4_mul(p1z, finer)))));
                F4 n2 = f4_add(noise_four(f4_int(p2x), f4_int(p2z)),
                               f4_mul(less, noise_four(f4_int(f4_add(f4_mul(p2x, finer), beside)), f4_int(f4_mul(p2z, finer)))));
                F4 big = noise_four(f4_int(f4_mul(f4_add(f4_mul(fx, f4(0.9f)), f4(g->t * 1.1f)), f4(128.0f))), i4(zf_line[row].far));
                /* 0.48 + 1.9 ((n1 - 0.725) w1 + (n2 - 0.725) w2) wn + 0.7 (big - 0.5) */
                F4 hh = f4_add(f4_add(rest, f4_mul(big, f4(0.7f / NOISE_FOUR_ONE))), f4_add(f4_mul(k1, n1), f4_mul(k2, n2)));
                hh = f4_min(f4(1.0f), f4_max(f4(0.0f), hh));
                hh = f4_mul(f4_mul(hh, hh), f4_sub(f4(3.0f), f4_add(hh, hh)));
                F4 tall = f4_mul(hh, f4(zf_line[row].high));
                I4 top = i4_sub(i4(row + ZF_FLOOR), f4_int(tall)), shows = i4_less(top, up[i]);
                /* its light, k rows up: amb + hh (0.10 + 0.56 (k / tall)^2) */
                F4 amb = f4_add(f4(zf_line[row].amb), f4_div(f4(0.20f), f4_add(f4(1.0f), f4_mul(r2, f4(0.02f)))));
                int me = row * ZF_BAND + i * 4, at[4];
                f4_store2(&light[me * 2], f4_mul(f4_add(amb, f4_mul(hh, f4(0.10f))), f4(ZF_SHADES)),
                          f4_div(f4_mul(hh, f4(0.56f * ZF_SHADES)), f4_max(f4(0.25f), f4_mul(tall, tall))));
                i4_store(at, i4_pick(shows, top, i4(g->bh)));
                for (int j = 0; j < 4; j++) tops[at[j]][i * 4 + j] = me + j + 1;
                up[i] = i4_pick(shows, top, up[i]);
            }
        }
        for (int i = 0; i < ZF_BAND / 4; i++) {
            I4 who = i4(0), was = i4(0);
            int edges = 0;                                    /* nearer billows' tops against further ones: 4 bits a row, this one's lowest */
            for (int y = ZF_FLOOR - 3; y < g->bh; y++) {      /* (the furthest reach up over the bank a little: two rows) */
                I4 now = i4_load(&tops[y][i * 4]);
                who = i4_pick(i4_same(now, i4(0)), who, now);
                I4 nobody = i4_same(who, i4(0)), at = i4_sub(who, i4(1));
                if (y < ZF_FLOOR) at = i4_pick(nobody, i4(0), at);      /* (from there on every column has one) */
                I4 row = i4_shr(at, 4), base = i4_add(i4_shr(row, 1), i4(ZF_FLOOR / ZF_RES - ZF_MY + 1));     /* (16 to a row: ZF_BAND; 2 rows to the game's: ZF_RES) */
                F4 k = f4_of(i4_add(row, i4(ZF_FLOOR - y))), foot, rise;
                f4_look2(light, at, &foot, &rise);
                I4 c = i4_look(zf_shade, f4_int(f4_min(f4_add(foot, f4_mul(rise, f4_mul(k, k))), last)));
                if (y < ZF_FLOOR) {
                    c = i4_pick(nobody, i4_load(&zf_buf[y][x0 + i * 4]), c);
                    base = i4_pick(nobody, i4(0), base);
                }
                i4_store(&zf_buf[y][x0 + i * 4], c);
                i4_store_bytes(&zf_base[y][x0 + i * 4], base);
                edges = (edges << 4 | (y > ZF_FLOOR ? i4_which(i4_less(i4_add(was, i4(2)), base)) : 0)) & 0xFFF;
                was = base;
                for (int j = 0, due = edges >> 8; due; j++, due >>= 1) if (due & 1) zf_edge(y - 2, x0 + i * 4 + j);
            }
        }
    }
}

/* last, the wisps: dark smoke streaming up off him into the sky, a paler blue close round him, as the story's
 * picture of him has it. Tongues of the noise drawn out upward and rising, thick round his body and ragged at their
 * tips, swaying a little; behind him (he is drawn over them) and behind the fog that stands nearer than he does.
 * They come with Nightmare: rising from him as the great face appears in the sky, there while it is, sinking
 * back when it goes (g->wisp). */
static void zf_wisps(void *ctx, int y0, int y1) {
    const ZfGen *g = ctx;
    for (int by = y0; by < y1; by++) {
        float gy = ((float)by + 0.5f) / ZF_RES - ZF_MY, up = ZF_FEET - gy;        /* above his feet */
        float reach = 46.0f + (ZF_WISP_TOP - 46.0f) * g->wisp;                    /* (their tips climb as they come) */
        if (up < 0.0f || up > reach) continue;
        float rise = up > reach - 46.0f ? (reach - up) * (1.0f / 46.0f) : 1.0f;   /* thinning upward */
        rise *= g->wisp < 0.5f ? g->wisp * 2.0f : 1.0f;
        if (up < 8.0f) rise *= up * (1.0f / 8.0f);
        float sway = 5.0f * sinf(g->t * 0.9f + up * 0.045f) * (up * (1.0f / ZF_WISP_TOP));
        int b0 = (int)((g->cx - 78.0f + ZF_MX) * ZF_RES), b1 = (int)((g->cx + 78.0f + ZF_MX) * ZF_RES);
        if (b0 < g->x0) b0 = g->x0;
        if (b1 > g->x1) b1 = g->x1;
        for (int bx = b0; bx < b1; bx++) {
            if (zf_base[by][bx] >= (int)ZF_HEEL + 2) continue;                    /* fog nearer than he is */
            float gx = ((float)bx + 0.5f) / ZF_RES - ZF_MX - g->cx - sway, ax = fabsf(gx);
            /* (a flame's outline: widest at his shoulders' height, drawn in toward its tip; strongest down its
             * middle, where he hides it, so what shows is its ragged sides and the tongues above his head) */
            float half = (up < 30.0f ? 34.0f + up * 0.33f : 44.0f) * (1.0f - 0.62f * up * (1.0f / ZF_WISP_TOP));
            float side = 1.0f - (ax / half) * (ax / half);
            if (side <= 0.0f) continue;
            float body = side * rise;
            float n = zf_noise(gx * 7.0f + 400.0f, (up - g->t * 34.0f) * 2.2f)
                    + 0.5f * zf_noise(gx * 17.0f, (up - g->t * 52.0f) * 5.0f + 70.0f);
            float k = body * 2.1f - (1.5f - n) * 0.92f;
            if (k <= 0.0f) continue;
            if (k > 1.0f) k = 1.0f;
            float near_him = ax < 30.0f && up < 66.0f ? (1.0f - ax * (1.0f / 30.0f)) * (1.0f - up * (1.0f / 66.0f)) : 0.0f;
            uint32_t wc = zf_color(0.20f + 0.20f * k + 0.24f * near_him * k, g), bc = zf_buf[by][bx];
            /* (smoke against the sky; over the pale fog only a shade of it) */
            float most = gy > ZF_HORIZON + 22.0f ? 180.0f : gy > ZF_HORIZON - 14.0f ? 180.0f + (ZF_HORIZON + 22.0f - gy) * (60.0f / 36.0f) : 240.0f;
            uint32_t a = (uint32_t)(k * 1.5f >= 1.0f ? most : k * 1.5f * most);
            zf_buf[by][bx] = 0xFF000000u | ((((wc >> 16 & 255) * a + (bc >> 16 & 255) * (255 - a)) / 255) << 16)
                           | ((((wc >> 8 & 255) * a + (bc >> 8 & 255) * (255 - a)) / 255) << 8)
                           | (((wc & 255) * a + (bc & 255) * (255 - a)) / 255);
        }
    }
}

/* a pixel of the enemies' side (output X, Y; `feet`: zf_feet where it comes from) under the fog that stands nearer
 * than its feet: seen through it, faintly at the fog's top and less and less the deeper it stands in */
static inline uint32_t zf_over(uint32_t col, int X, int Y, int feet) {
    int br = zf_row[Y], bc = zf_col[X], lim = feet + 2;
    if (zf_base[br][bc] < lim) return col;
    int deep = 0;                                         /* rows of that fog over this pixel */
    while (deep < 14 && br - deep - 1 >= 0 && zf_base[br - deep - 1][bc] >= lim) deep++;
    uint32_t fc = zf_buf[br][bc], fa = (uint32_t)(60 + deep * 11);     /* (see-through: 60 at its top to 214 well in) */
    if (bd_tint) fc = tinted(fc, bd_tm[0], bd_tm[1], bd_tm[2], bd_ta[0], bd_ta[1], bd_ta[2]);
    if (fa >= 255) return fc;
    return 0xFF000000u | ((((fc >> 16 & 255) * fa + (col >> 16 & 255) * (255 - fa)) / 255) << 16)
         | ((((fc >> 8 & 255) * fa + (col >> 8 & 255) * (255 - fa)) / 255) << 8)
         | (((fc & 255) * fa + (col & 255) * (255 - fa)) / 255);
}

/* is this Zio's stage (the game's own background: nothing above the cloud, cloud across the middle, nothing in
 * the notch below it), and how far has the game faded it (to black, to white)? */
static int zf_stage(const VdpLine *lines, int w, int h, float *dim, float *white) {
    int ev = m68k_ram[EVENT_BATTLE_INDEX], cx = w / 2;
    if (!zf_want || (ev != 4 && ev != EVENT_ZIO_NURVUS) || h < 200) return 0;
    /* (the sky and the notch are one black of the background's own, the same palette entry: told by the entry, not
     * the colour, so the game's fades make no difference; the cloud's art has that black in it here and there) */
    int black = lines[20].plane_b[cx], sky = 0, cloud = 0, notch = 0, cols = 0;
    for (int x = cx - 120; x <= cx + 120; x += 4, cols++) {
        sky += lines[20].plane_b[x] != black || lines[40].plane_b[x] != black;
        cloud += (lines[100].plane_b[x] != black) + (lines[140].plane_b[x] != black);
        notch += x > cx - 90 && x < cx + 90 && lines[180].plane_b[x] != black;
    }
    if (sky || notch || cloud < cols) return 0;                  /* (cloud: half of the two rows at least) */
    long r = 0, g = 0, b = 0, n = 0;
    for (int y = 72; y <= 160; y += 8)
        for (int x = cx - 120; x <= cx + 120; x += 8) {
            uint32_t c = vdp_color(lines[y].plane_b[x] & 0x3F);
            r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; n++;
        }
    float ar = (float)r / (float)n, ab = (float)b / (float)n;                 /* (in full light: 66, 112, 209) */
    *white = ar > 70.0f ? fminf(1.0f, (ar - 66.0f) / 189.0f) : 0.0f;
    *dim = *white > 0.0f ? 1.0f : fminf(1.0f, ab / 209.0f);
    return 1;
}

/* The Hydrofoil's sea (depth_set_backdrops, as Zio's stage; PsiLok, 2026-11-20: "Build a ocean battle background
 * for Hydrofoil battles"). The game gives a battle in the Hydrofoil the backdrop of the place it is over: open sea
 * under clouds, or a desert's mountains, or a beach. The port's is always the open sea, to every edge of the view:
 * a sky paling to the horizon, clouds drifting across it, the sun low on the right; the sea in perspective, its
 * waves coming on toward the cockpit as the Hydrofoil runs, the sun's glitter on them. Made in Zio's stage's buffer
 * (zf_buf: the same size, seen through the same camera), so the enemies stand where the game put them, the horizon
 * where its own sea meets its sky. It takes the game's fades from the palette: how far the colours shown are from
 * the ones the game fades between (most of them: a few are cycled, a flash takes some). */
#define OC_HORIZON 90.0f                 /* game y */
#define OC_RUN     2.5f                  /* the sea's run toward the cockpit, sea units a second */
#define OC_SUN_DX  74.0f                 /* the sun: right of the middle, above the horizon (game pixels) */
#define OC_SUN_UP  24.0f
#define PAL_SHOWN  0xFB00u               /* Palette_Table_Buffer: the colours shown */
#define PAL_SOURCE 0xFB80u               /* Palette_Table_Buffer_2: the ones the game fades from and to */
static int oc_on;
typedef struct { float t, cx, dim, white; int x0, x1; } OcGen;       /* (x0, x1: as ZfGen's) */

static int oc_cmp(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}
static void oc_fade(float *dim, float *white) {
    float d[64], wv[64];
    int n = 0;
    for (int i = 0; i < 64; i++) {
        unsigned c = (unsigned)(m68k_ram[PAL_SHOWN + i * 2] << 8 | m68k_ram[PAL_SHOWN + i * 2 + 1]);
        unsigned g = (unsigned)(m68k_ram[PAL_SOURCE + i * 2] << 8 | m68k_ram[PAL_SOURCE + i * 2 + 1]);
        int lc = (int)((c >> 1 & 7) + (c >> 5 & 7) + (c >> 9 & 7)), lg = (int)((g >> 1 & 7) + (g >> 5 & 7) + (g >> 9 & 7));
        if (lg < 3) continue;                        /* (black: tells nothing) */
        d[n] = lc >= lg ? 1.0f : (float)lc / (float)lg;
        wv[n] = lc > lg && lg < 21 ? (float)(lc - lg) / (float)(21 - lg) : 0.0f;
        n++;
    }
    if (!n) { *dim = 1.0f; *white = 0.0f; return; }
    qsort(d, (size_t)n, sizeof *d, oc_cmp);
    qsort(wv, (size_t)n, sizeof *wv, oc_cmp);
    *dim = d[n / 2];
    *white = wv[n / 2];
}

static inline float oc_mix(float a, float b, float k) { return a + (b - a) * k; }
static inline float oc_clamp(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static inline float oc_smooth(float e0, float e1, float v) {
    float k = oc_clamp((v - e0) / (e1 - e0));
    return k * k * (3.0f - 2.0f * k);
}
static inline F4 oc_mix4(F4 a, F4 b, F4 k) { return f4_add(a, f4_mul(f4_sub(b, a), k)); }
static inline F4 oc_clamp4(F4 v) { return f4_min(f4(1.0f), f4_max(f4(0.0f), v)); }
static inline F4 oc_smooth4(float e0, float e1, F4 v) {
    F4 k = oc_clamp4(f4_mul(f4_sub(v, f4(e0)), f4(1.0f / (e1 - e0))));
    return f4_mul(f4_mul(k, k), f4_sub(f4(3.0f), f4_add(k, k)));
}
static inline I4 oc_part(F4 c, const OcGen *q) {
    c = f4_mul(c, f4(q->dim));
    c = oc_mix4(c, f4(255.0f), f4(q->white));
    return f4_int(f4_min(f4(255.0f), f4_max(f4(0.0f), c)));
}
static inline void oc_put(uint32_t *dst, F4 r, F4 g, F4 b, const OcGen *q) {
    i4_store(dst, i4_or(i4_or(i4((int32_t)0xFF000000u), i4_shl(oc_part(r, q), 16)), i4_or(i4_shl(oc_part(g, q), 8), oc_part(b, q))));
}

/* the noise along a row y of it, at n places from x on, dx apart: `much` of it added to v[] */
static void oc_wave(float *v, int n, float x, float dx, float y, float much) {
    static const float FIRST[4] = {0.0f, 1.0f, 2.0f, 3.0f};
    F4 at = f4_mul(f4_add(f4(x), f4_mul(f4_load(FIRST), f4(dx))), f4(128.0f)), on = f4(dx * 4.0f * 128.0f), k = f4(much / NOISE_FOUR_ONE);
    I4 line = i4((int32_t)((y - floorf(y * (1.0f / NOISE)) * NOISE) * 256.0f));     /* (in a long fight the sea runs far) */
    for (int i = 0; i < n; i += 4, at = f4_add(at, on)) f4_store(&v[i], f4_add(f4_load(&v[i]), f4_mul(noise_four(f4_int(at), line), k)));
}
/* v[] has the value at every fourth of n columns, and at the one after them: now it has every column's */
static void oc_between(float *v, int n) {
    static const float PART[4] = {0.0f, 0.25f, 0.5f, 0.75f};
    for (int i = n / 4 - 1; i >= 0; i--) f4_store(&v[i * 4], f4_add(f4(v[i]), f4_mul(f4(v[i + 1] - v[i]), f4_load(PART))));
}

/* (four points at a time, as Zio's fog; and what hardly changes from a column to the next is worked out at every fourth) */
static void oc_rows(void *ctx, int y0, int y1) {
    static const float FIRST[4] = {0.0f, 1.0f, 2.0f, 3.0f};
    const OcGen *q = ctx;
    int n = q->x1 - q->x0;
    float t = q->t, sunx = q->cx + OC_SUN_DX, suny = OC_HORIZON - OC_SUN_UP;
    float left = ((float)q->x0 + 0.5f) / ZF_RES - ZF_MX;       /* the first column, game pixels */
    F4 along = f4_add(f4(left), f4_mul(f4_load(FIRST), f4(1.0f / ZF_RES)));
    float here[ZF_W + 4], next[ZF_W + 4], fine[ZF_W + 4];
    for (int by = y0; by < y1; by++) {
        float gy = ((float)by + 0.5f) / ZF_RES - ZF_MY;
        uint32_t *dst = &zf_buf[by][q->x0];
        memset(&zf_base[by][q->x0], 0, (size_t)n);
        memset(here, 0, sizeof here);
        memset(next, 0, sizeof next);
        if (gy < OC_HORIZON) {                       /* the sky */
            float up = OC_HORIZON - gy;              /* above the horizon */
            float k = powf(oc_clamp(gy / OC_HORIZON), 1.7f);
            F4 sr = f4(oc_mix(46.0f, 196.0f, k)), sg = f4(oc_mix(98.0f, 222.0f, k)), sb = f4(oc_mix(184.0f, 240.0f, k));
            float v = 140.0f - up * 0.9f + 1040.0f / (up + 14.0f);       /* (rows bunch toward the horizon) */
            float va = 140.0f - (up + 3.0f) * 0.9f + 1040.0f / (up + 17.0f);   /* ... a little higher up */
            float squash = 0.55f + 14.0f / (up + 14.0f);                  /* and further off, smaller */
            float u = (left - q->cx) * 0.42f * squash + q->cx * 0.42f + t * 1.4f, du = 0.42f * squash * (4.0f / ZF_RES);
            int m = n / 4 + 1;
            oc_wave(here, m, u, du, v, 0.62f);
            oc_wave(here, m, u * 2.3f + 31.0f, du * 2.3f, v * 2.3f, 0.28f);
            oc_wave(here, m, u * 5.1f + 77.0f, du * 5.1f, v * 5.1f, 0.10f);
            oc_wave(next, m, u, du, va, 0.62f);
            oc_wave(next, m, u * 2.3f + 31.0f, du * 2.3f, va * 2.3f, 0.28f);
            oc_wave(next, m, u * 5.1f + 77.0f, du * 5.1f, va * 5.1f, 0.10f);
            oc_between(here, n);
            oc_between(next, n);
            F4 low = f4(oc_smooth(2.0f, 16.0f, up)), dy2 = f4((gy - suny) * 1.15f * ((gy - suny) * 1.15f));
            for (int i = 0; i < n; i += 4) {
                F4 c = f4_load(&here[i]), cov = f4_mul(oc_smooth4(0.50f, 0.66f, c), low);
                F4 lit = oc_clamp4(f4_add(f4(0.62f), f4_mul(f4_sub(c, f4_load(&next[i])), f4(3.0f))));      /* tops lit, undersides grey */
                F4 r = oc_mix4(sr, oc_mix4(f4(150.0f), f4(255.0f), lit), cov), g = oc_mix4(sg, oc_mix4(f4(160.0f), f4(252.0f), lit), cov),
                   b = oc_mix4(sb, oc_mix4(f4(186.0f), f4(246.0f), lit), cov);
                F4 dx = f4_sub(f4_add(along, f4((float)i / ZF_RES)), f4(sunx)), d = f4_sqrt(f4_add(f4_mul(dx, dx), dy2));
                F4 glow = f4_add(f4_mul(f4(0.85f), f4_exp(f4_mul(d, f4(-1.0f / 9.0f)))), f4_mul(f4(0.30f), f4_exp(f4_mul(d, f4(-1.0f / 46.0f)))));
                glow = f4_max(glow, f4_min(f4(1.6f), f4_mul(f4_sub(f4(5.5f), d), f4(10000.0f))));      /* its disc: 5.5 across to its edge */
                glow = f4_mul(glow, f4_sub(f4(1.0f), f4_mul(f4(0.7f), cov)));
                F4 most = oc_clamp4(glow);
                oc_put(&dst[i], oc_mix4(r, f4(255.0f), most), oc_mix4(g, f4(246.0f), most), oc_mix4(b, f4(214.0f), oc_clamp4(f4_mul(glow, f4(0.9f)))), q);
            }
        } else {                                     /* the sea */
            float dy = gy - OC_HORIZON + 0.7f, z = 240.0f / dy;          /* how far off, sea units */
            float haze = expf(-dy / 6.0f), detail = oc_smooth(1.5f, 12.0f, dy);
            float spread = 5.0f + dy * 0.55f;                              /* the sun's path widens toward us */
            float sx = (left - q->cx) * z * (1.0f / 70.0f), dx = z * (1.0f / 70.0f / ZF_RES), sz = z + t * OC_RUN;
            int wide = dx * 19.0f < 1.0f, m = wide ? n / 4 + 1 : n;        /* (the near waves are) */
            if (wide) dx *= 4.0f;
            memset(fine, 0, sizeof fine);
            oc_wave(here, m, sx * 3.0f, dx * 3.0f, sz * 16.0f, 0.6f);                   /* the water's height here ... */
            oc_wave(here, m, sx * 7.5f + 50.0f, dx * 7.5f, sz * 40.0f - t * 9.0f, 0.3f);
            oc_wave(next, m, sx * 3.0f, dx * 3.0f, (sz + 0.06f) * 16.0f, 0.6f);         /* ... a little further off ... */
            oc_wave(next, m, sx * 7.5f + 50.0f, dx * 7.5f, (sz + 0.06f) * 40.0f - t * 9.0f, 0.3f);
            oc_wave(fine, m, sx * 19.0f + 90.0f, dx * 19.0f, sz * 95.0f + t * 17.0f, 1.0f);    /* ... and the ripples on it */
            if (wide) { oc_between(here, n); oc_between(next, n); oc_between(fine, n); }
            F4 much = f4(1.6f * detail), line = f4(dy < 1.4f ? 0.5f : 0.0f);
            for (int i = 0; i < n; i += 4) {
                F4 w = f4_load(&here[i]), w3 = f4_load(&fine[i]);
                F4 hgt = f4_add(f4(0.5f), f4_mul(f4_sub(f4_add(w, f4_mul(w3, f4(0.1f))), f4(0.5f)), much));
                F4 face = oc_clamp4(f4_add(f4(0.5f), f4_mul(f4_mul(f4_sub(w, f4_load(&next[i])), much), f4(4.0f))));     /* facing us: lit */
                F4 r = oc_mix4(f4(10.0f), f4(34.0f), face), g = oc_mix4(f4(48.0f), f4(104.0f), face), b = oc_mix4(f4(104.0f), f4(168.0f), face);
                F4 foam = f4_mul(oc_smooth4(0.70f, 0.82f, hgt), f4(detail * 0.75f));                /* the crests */
                r = oc_mix4(r, f4(214.0f), foam); g = oc_mix4(g, f4(232.0f), foam); b = oc_mix4(b, f4(242.0f), foam);
                F4 lat = f4_mul(f4_sub(f4_add(along, f4((float)i / ZF_RES)), f4(sunx)), f4(1.0f / spread));
                F4 path = f4_exp(f4_mul(f4_mul(lat, lat), f4(-1.0f)));
                F4 spark = f4_max(f4(0.25f), oc_clamp4(f4_mul(f4_sub(w3, f4(0.62f)), f4(10000.0f))));       /* (past 0.62: 1) */
                F4 glint = f4_mul(f4_mul(path, spark), oc_smooth4(0.45f, 0.75f, face)), most = f4_mul(glint, f4(0.85f));
                r = oc_mix4(r, f4(255.0f), most); g = oc_mix4(g, f4(240.0f), most); b = oc_mix4(b, f4(200.0f), f4_mul(glint, f4(0.7f)));
                r = oc_mix4(r, f4(176.0f), f4(haze)); g = oc_mix4(g, f4(206.0f), f4(haze)); b = oc_mix4(b, f4(230.0f), f4(haze));   /* the far haze */
                r = oc_mix4(r, f4(236.0f), line); g = oc_mix4(g, f4(244.0f), line); b = oc_mix4(b, f4(248.0f), line);
                oc_put(&dst[i], r, g, b, q);
            }
        }
    }
}

/* Profound Darkness's backdrop (depth_set_backdrops, as the others; PsiLok, 2026-11-21: "Lets build on Profound
 * darkness's backdrop ... Go with the tunnel, slow motion, all three forms"). The game's is a flat sheet of diamond
 * rings in waves, star specks over it, its colours turned through the fight by the palette, ending in a dark band
 * above the party's feet. The port's is those rings as a tunnel, to every edge of the view and down behind the
 * party: diamonds about a point behind the boss, their edges zigzagged, further apart the nearer they come, flowing
 * slowly outward; the specks stay, coming and going. Its colours are the game's own, read each frame from the entries its
 * sheet is drawn in (dark to bright), so the palette's turns, fades and flashes all come through. Made in Zio's
 * stage's buffer and seen through the same camera (oc_on, as the Hydrofoil's sea). */
#define EVENT_PROFOUND 0x1A
#define PD_CY      76.0f                 /* the tunnel's far end: behind the boss's middle, game y */
#define PD_FLOW    0.11f                 /* rings a second that pass a point (slow) */
static int pd_on, pd_line;               /* (pd_line: the palette line the game's sheet of rings is drawn in) */
static uint8_t pd_keep[VDP_MAX_H][VDP_MAX_W];   /* the plane's pixels that are the boss itself: they stay */
static int pd_div = 1;                           /* (Scale2x: the layers' rows and columns to a game pixel) */
typedef struct { float t, cx; int x0, x1, nramp, nstar; uint32_t ramp[8], star[4]; } PdGen;

/* the colours of the game's sheet now: its common entries from dark to bright (the rings), its rare ones (the specks) */
static void pd_colours(PdGen *g, const uint32_t *pal, int w, int h) {
    /* (the boss's lower half is drawn in the same plane, in its own colours: the sheet's line is the one the
     * view's two sides are in, and only that line's pixels are the sheet) */
    int lines4[4] = {0}, count[64] = {0}, total = 0;
    for (int y = 4; y < h / 2; y += 2)
        for (int x = 0; x < 48; x += 2) {
            int a = layer[L_BG][y][x], b = layer[L_BG][y][w - 1 - x];
            if (a) lines4[a >> 4 & 3]++;
            if (b) lines4[b >> 4 & 3]++;
        }
    pd_line = 0;
    for (int i = 1; i < 4; i++) if (lines4[i] > lines4[pd_line]) pd_line = i;
    for (int y = 4; y < h * 2 / 3; y += 2)
        for (int x = 0; x < w; x += 2) {
            int c = layer[L_BG][y][x];
            if (c && (c >> 4 & 3) == pd_line) { count[c & 0x3F]++; total++; }
        }
    /* the boss in the plane: in each row, from its first pixel that has a colour to its last (the black inside it
     * is its own; the black band beside and under it is the sheet's end, and gives way to the tunnel) */
    for (int y = 0; y < h; y++) {
        int x0 = w, x1 = -1;
        for (int x = 0; x < w; x++) {
            int c = layer[L_BG][y][x];
            if (c && (c >> 4 & 3) != pd_line && (pal[c & 0x3F] & 0xF0F0F0u)) { if (x < x0) x0 = x; x1 = x; }
        }
        for (int x = 0; x < w; x++) {
            int c = layer[L_BG][y][x];
            pd_keep[y][x] = (uint8_t)(c && (c >> 4 & 3) != pd_line && x >= x0 && x <= x1);
        }
    }
    int idx[64], n = 0, rare[64], nr = 0;
    for (int i = 0; i < 64; i++) {
        if (count[i] * 40 >= total) idx[n++] = i;
        else if (count[i] * 2000 >= total) rare[nr++] = i;
    }
#define PD_LUM(c) ((int)((c) >> 16 & 255) * 3 + (int)((c) >> 8 & 255) * 6 + (int)((c) & 255))
    for (int i = 1; i < n; i++)                               /* by brightness (a handful: insertion) */
        for (int j = i; j > 0 && PD_LUM(pal[idx[j]]) < PD_LUM(pal[idx[j - 1]]); j--) { int k = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = k; }
    for (int i = 1; i < nr; i++)                              /* the specks: the brightest of the rare ones first */
        for (int j = i; j > 0 && PD_LUM(pal[rare[j]]) > PD_LUM(pal[rare[j - 1]]); j--) { int k = rare[j]; rare[j] = rare[j - 1]; rare[j - 1] = k; }
    g->nramp = 0;
    for (int i = 0; i < n && g->nramp < 8; i++) g->ramp[g->nramp++] = pal[idx[n > 8 ? i * n / 8 : i]];
    if (!g->nramp) g->ramp[g->nramp++] = 0xFF000000u;
    g->nstar = 0;
    for (int i = 0; i < nr && g->nstar < 4; i++) g->star[g->nstar++] = pal[rare[i]];
#undef PD_LUM
}

static inline float pd_tri(float v) { v -= floorf(v); return v < 0.5f ? v * 2.0f : 2.0f - v * 2.0f; }
static inline uint32_t pd_hash(int a, int b) {
    uint32_t v = (uint32_t)a * 0x9E3779B1u ^ (uint32_t)b * 0x85EBCA77u;
    v ^= v >> 15; v *= 0x2C1B3C6Du; v ^= v >> 12;
    return v;
}

static void pd_rows(void *ctx, int y0, int y1) {
    const PdGen *g = ctx;
    for (int by = y0; by < y1; by++) {
        int py = by / ZF_RES;                                 /* a game pixel at a time: the game's own grain */
        float dy = ((float)py + 0.5f - ZF_MY - PD_CY) * 1.3f;
        uint32_t *dst = zf_buf[by];
        memset(&zf_base[by][g->x0], 0, (size_t)(g->x1 - g->x0));
        if (by % ZF_RES && by > y0) {                         /* (its second row is its first) */
            memcpy(&dst[g->x0], &zf_buf[by - 1][g->x0], (size_t)(g->x1 - g->x0) * sizeof *dst);
            continue;
        }
        for (int px = g->x0 / ZF_RES; px < g->x1 / ZF_RES; px++) {
            float dx = (float)px + 0.5f - ZF_MX - g->cx, ax = fabsf(dx), ay = fabsf(dy);
            float d = ax + ay + 3.0f * pd_tri((ax - ay) * (1.0f / 22.0f));     /* a diamond, its edge in zigzags */
            float z = logf(1.0f + d * (1.0f / 9.0f));                           /* further apart the nearer they come */
            float ph = z * 2.6f - g->t * PD_FLOW;
            float v = pd_tri(ph);                                               /* dark, up to bright, back to dark */
            v = v * v * (3.0f - 2.0f * v);
            float fs = v * (float)(g->nramp - 1);
            int i0 = (int)fs;
            if (i0 > g->nramp - 2) i0 = g->nramp - 2 < 0 ? 0 : g->nramp - 2;
            float fr = fs - (float)i0;
            static const float BAYER[2][2] = {{0.2f, 0.7f}, {0.95f, 0.45f}};    /* the two shades checkered between */
            uint32_t c = g->ramp[g->nramp > 1 && fr > BAYER[py & 1][px & 1] ? i0 + 1 : i0];
            if (g->nstar) {                                 /* the specks: a game pixel each, coming and going slowly */
                uint32_t hv = pd_hash(px, py);
                if ((hv & 1023) < 9) {
                    float tw = (float)(hv >> 10 & 255) * (1.0f / 255.0f) + g->t * (0.05f + (float)(hv >> 18 & 3) * 0.02f);
                    if (tw - floorf(tw) < 0.8f) c = g->star[(hv >> 20) % (uint32_t)g->nstar];
                }
            }
            for (int i = 0; i < ZF_RES; i++) dst[px * ZF_RES + i] = c;
        }
    }
}

/* A layer's colour at its game pixel (u, v), whose code is c: a mod's own colour there, if it has one and the code is
 * the one it was worked out for (Scale2x's enlarged layers take a neighbour's code at an edge; the colour alone is
 * compared, for they keep no priority), under the storm's
 * light as the palette is; else the palette's */
static inline uint32_t own_or(const uint32_t *own, int v, int u, uint8_t c, const uint32_t *tpal) {
    uint32_t o;
    if (!own || (((o = own[(size_t)v * VDP_MAX_W + (size_t)u]) >> 24 ^ c) & 0x3F)) return tpal[c & 0x3F];
    o |= 0xFF000000u;
    return bd_tint ? tinted(o, bd_tm[0], bd_tm[1], bd_tm[2], bd_ta[0], bd_ta[1], bd_ta[2]) : o;
}

/* ------------------------------------------------------------------ 3D backdrops
 * (depth_set_backdrops_3d; PsiLok, 2026-12-21: "3D backgrounds inspired by the backdrops in the game", then "game-sized
 * pixels".) The places are scene3d.h's. Each layer follows the battle's camera by its own amount; the ground by a
 * different one in every row, as ground does, so that it stays under the enemies' feet (their row moves as they do).
 * Its colours take the fades and flashes the game gives its own background (that palette against the one in the ROM),
 * and its lamps are the two colours the game blinks. */
#define ROM_BG_ART RA(0x6ED4u)           /* BattleBGArtPtrs, by background: its art, map and palette */
static int s3_want;
static int s3_bg = -1;                   /* this battle's background, from the frame the game has drawn it; -1 before */
static const Scene3D *s3;                /* this frame's place; NULL: the game's own background is drawn */
static uint32_t s3_pal[256];
static int16_t s3_col[SCENE3D_LAYERS][VDP_MAX_W * MAX_SCALE], s3_row[SCENE3D_LAYERS][VDP_MAX_H * MAX_SCALE];
static float s3_x0[VDP_MAX_H * MAX_SCALE], s3_dx[VDP_MAX_H * MAX_SCALE];   /* the ground, by output row: the column
                                          * of its picture at output column 0, and how far on each one more is */
static uint8_t s3_vis[VDP_MAX_H * MAX_SCALE][SCENE3D_LAYERS + 1];   /* an output row: how many layers can be seen in it,
                                                                     * and which, the nearest first */

/* the colours for this frame: each channel as far from the ROM's background colours as the game has taken its own */
static void s3_colours(int bg, const uint32_t *pal) {
    uint32_t at = ROM_BG_ART, src = at ? ui_rom32(at + (unsigned)bg * 12 + 8) : 0;
    int have[3] = {0}, full[3] = {0}, room[3] = {0}, over[3] = {0};
    for (int i = 3; src && i <= 8; i++) {                     /* (the steady ones: walls and floor) */
        unsigned c = ui_rom16(src + (unsigned)(i - 1) * 2);
        uint32_t g = pal[i];                                  /* (what is on screen: some flashes never pass through the
                                                               * game's own tables) */
        for (int k = 0; k < 3; k++) {
            int a = ((int)(g >> (16 - 8 * k) & 255) * 7 + 127) / 255, b = (int)(c >> (1 + 4 * k) & 7);
            have[k] += a < b ? a : b; full[k] += b; over[k] += a > b ? a - b : 0; room[k] += 7 - b;
        }
    }
    /* (a background without a black among its thirteen colours has colour 0 for one, which most flashes leave alone:
     * Rykros' night. There the dark colours stay with it, the darker the more) */
    int night = src != 0;
    for (int i = 0; night && i < 13; i++) night = (ui_rom16(src + (unsigned)i * 2) & 0xEEE) != 0;
    for (int i = 1; i <= s3->colours; i++) {
        int v[3], l = s3->rgb[i][0] + s3->rgb[i][1] + s3->rgb[i][2], part = night && l < 240 ? l * l / 225 : 256;
        for (int k = 0; k < 3; k++) {
            int x = full[k] ? s3->rgb[i][k] * have[k] / full[k] : s3->rgb[i][k], zero = (int)(pal[0] >> (16 - 8 * k) & 255);
            v[k] = x + (room[k] ? (255 - x) * over[k] * part / (room[k] * 256) : 0) + (255 - x) * zero * (256 - part) / (255 * 256);
        }
        s3_pal[i] = 0xFF000000u | (uint32_t)v[0] << 16 | (uint32_t)v[1] << 8 | (uint32_t)v[2];
    }
    s3_pal[0] = 0xFF000000u;                                  /* (nothing there) */
    s3_pal[SCENE3D_LAMP] = pal[13]; s3_pal[SCENE3D_LAMP + 1] = pal[12];
}

/* does the plane behind hold this battle's background? As one starts the game sends it two rows a frame, the rest blank.
 * And two combinations put something else there for a while (Black Hole its sky; Holocaust the enemies' ghosts, on
 * nothing): that is what is to be seen then */
static int s3_drawn(int bg) {
    static uint16_t map[64 * 24];                             /* (every background's: 24 rows of the plane) */
    static int cells, have = -1;
    if (bg != have) {
        uint32_t at = ROM_BG_ART, src = at ? ui_rom32(at + (unsigned)bg * 12 + 4) : 0;
        cells = src && src < m68k_rom_size ? romart_enigma(m68k_rom + src, m68k_rom_size - src, 0, map, 64 * 24) : 0;
        have = bg;
    }
    int own = 0, other = 0;
    for (int i = 0; i < cells; i++) {
        uint16_t e = vdp_plane_entry(1, i % 64 * 8, i / 64 * 8);
        if (e && e == map[i]) own++;
        else if (e) other++;
    }
    return own > other;
}

/* how far the ground's row y follows: its furthest one, the enemies' feet, the party's */
static float s3_follow(const Scene3DLayer *q, float y) {
    float first = (float)q->first;
    if (y <= first) return q->f;
    if (y <= 119.0f) return q->f + (F_ENEMY - q->f) * (y - first) / (119.0f - first);
    return F_ENEMY + (F_PARTY - F_ENEMY) * (y - 119.0f) / 49.0f;
}

/* what every output row and column shows of each layer (iz, icx, icy: a close-up, as for the other layers) */
static void s3_maps(int ow, int oh, int scale, int w, int h, float zoom, float cam_x, float cam_y, float pan, float iz, float icx, float icy) {
#define S3_ORBIT(f) (ORBIT_BG + (ORBIT_ENEMY - ORBIT_BG) * ((f) - F_BG) / (F_ENEMY - F_BG))
    for (int l = 0; l < s3->layers; l++) {
        const Scene3DLayer *q = &s3->layer[l];
        for (int Y = 0; Y < oh; Y++) {
            float p = ((float)Y + 0.5f) / (float)scale - (float)h / 2.0f, f = q->ground ? F_ENEMY : q->f, y = 0.0f;
            for (int k = 0; k < (q->ground ? 4 : 1); k++) {   /* (the ground: the row says how far it follows, and that
                                                               * which row it is: a few rounds of the two) */
                if (k) f = s3_follow(q, y);
                y = icy + p / ((1.0f + f * (zoom - 1.0f)) * iz) + f * cam_y;
            }
            int v = (int)floorf(y) - q->top;
            v = v < 0 ? 0 : v >= q->h ? q->h - 1 : v;
            s3_row[l][Y] = (int16_t)v;
            if (q->ground) {                                  /* (by the row's number: the same row is the same picture) */
                f = s3_follow(q, (float)(v + q->top) + 0.5f);
                float s = (1.0f + f * (zoom - 1.0f)) * iz;
                s3_dx[Y] = 1.0f / (s * (float)scale);
                s3_x0[Y] = icx + (0.5f / (float)scale - (float)w / 2.0f) / s + f * cam_x + S3_ORBIT(f) * pan + (float)(q->w - w) / 2.0f;
            }
        }
        if (q->ground) continue;
        float s = (1.0f + q->f * (zoom - 1.0f)) * iz;
        for (int X = 0; X < ow; X++) {
            int u = (int)floorf(icx + (((float)X + 0.5f) / (float)scale - (float)w / 2.0f) / s + q->f * cam_x + S3_ORBIT(q->f) * pan + (float)(q->w - w) / 2.0f);
            s3_col[l][X] = (int16_t)(u < 0 ? 0 : u >= q->w ? q->w - 1 : u);
        }
    }
#undef S3_ORBIT
    for (int Y = 0; Y < oh; Y++) {
        uint8_t *v = s3_vis[Y];
        v[0] = 0;
        for (int l = s3->layers - 1; l >= 0; l--) {
            int k = s3->layer[l].row[s3_row[l][Y]];
            if (k) v[++v[0]] = (uint8_t)l;
            if (k == 2) break;
        }
    }
}

static int s3_same_row(int Y) {                              /* the same as the output row above? */
    const uint8_t *v = s3_vis[Y], *o = s3_vis[Y - 1];
    if (v[0] != o[0]) return 0;
    for (int i = 1; i <= v[0]; i++) if (v[i] != o[i] || s3_row[v[i]][Y] != s3_row[v[i]][Y - 1]) return 0;
    return 1;
}

/* ------------------------------------------------------------------ the enemies on the ground
 * Their picture, for the two below: plane A's low-priority cells (not a damage number), and the parts of them the game
 * draws as sprites. Each pixel's code, 0 where there is none; which are such sprites; and where one is a mod's own
 * colour, that decides how dark it is, not the game's colour nearest it. */
static uint8_t en_px[VDP_MAX_H][VDP_MAX_W];
static int en_kept;                      /* (something of them is remembered: en_forget) */
static const uint32_t *en_own_a, *en_own_s;
static int en_aged;                      /* a frame of the game's has gone by since the last picture (none does in a pause) */
static uint32_t en_dark[2];              /* the palette's numbers as bits, by the colours the game fades from (a flash
                                          * changes no shape): 0-31, 32-63 */
static void en_forget(void);
static void en_picture(const VdpLine *lines, int w, int h, int *parent, const uint8_t *kind, const uint32_t *own_a, const uint32_t *own_s) {
    static int wide;
    if (w != wide) en_forget();                               /* (widescreen switched on or off: what is remembered lies elsewhere now) */
    wide = w;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t c = layer[L_ENEMY][y][x], a;
            if (!c || c & 0x80) c = (a = layer[L_ACTION][y][x]) != 0 && kind[sprite_root(parent, lines[y].sprite_no[x] & 127)] ? a : 0;
            en_px[y][x] = c;
        }
    static uint64_t at;
    en_aged = frame_logical != at;
    at = frame_logical;
    en_own_a = own_a;
    en_own_s = own_s;
    en_kept = 1;
}
/* a mod's own colour at (x, y), or 0 */
static inline uint32_t en_mods(int y, int x) {
    uint8_t c = en_px[y][x];
    const uint32_t *own = c == layer[L_ENEMY][y][x] ? en_own_a : en_own_s;
    uint32_t o = own ? own[(size_t)y * VDP_MAX_W + (size_t)x] : 0;
    return o && !((o >> 24 ^ c) & 0x3F) ? o : 0;
}
/* the numbers of the colours no brighter than `most` (of 7) in any channel */
static void en_darks(unsigned most) {
    en_dark[0] = en_dark[1] = 0;
    for (int i = 0; i < 64; i++) {
        unsigned v = (unsigned)(m68k_ram[PAL_SOURCE + i * 2] << 8 | m68k_ram[PAL_SOURCE + i * 2 + 1]);
        if ((v >> 1 & 7) <= most && (v >> 5 & 7) <= most && (v >> 9 & 7) <= most) en_dark[i >> 5] |= 1u << (i & 31);
    }
}
static inline int en_is_dark(int y, int x, unsigned most) {
    uint32_t o = en_mods(y, x);
    if (o) return (o >> 16 & 255) <= most * 36 + 18 && (o >> 8 & 255) <= most * 36 + 18 && (o & 255) <= most * 36 + 18;
    unsigned c = en_px[y][x] & 0x3Fu;
    return (int)(en_dark[c >> 5] >> (c & 31) & 1);
}

/* ------------------------------------------------------------------ soft shadows
 * (depth_set_soft_shadows; PsiLok, 2026-12-21: "could the shadows be transparent and diffused/blurred from the enemy
 * sprites?") The game draws a shadow in solid black, in the enemies' picture. It is told from the rest of that picture
 * by its shape (shadowfind.h), lifted out, blurred, and laid over whatever ground is behind.
 *
 * The game wipes a dying enemy out from the ground up, in strips, and a shadow in strips has no shape to know it by. So
 * where one was is remembered: what is black there is still shadow, and what has gone fades out; and where a picture
 * only loses pixels, and gains none, it is being wiped, and nothing new in it is taken for a shadow. */
#define SH_DEEP 150                      /* of 256: how dark its middle is */
#define SH_RX 3                          /* the blur: wider than high, as the ground is seen */
#define SH_RY 1
#define SH_KEEP 60                       /* frames a place is remembered */
#define SH_NEAR 24                       /* columns: about half an enemy */
enum { SH_ENEMY = 1, SH_MAN };
static int sh_want, sh_on, sh_y0, sh_y1, sh_x0, sh_x1;        /* sh_on: this frame has some, in these rows and columns */
static uint8_t sh_mask[VDP_MAX_H][VDP_MAX_W];                 /* what is lifted out: SH_ENEMY from the enemies' picture, SH_MAN from the striker's */
static uint8_t sh_a[VDP_MAX_H][VDP_MAX_W];                    /* the shadow itself: how dark, of 256 */
static uint32_t sh_dark;                                      /* its colour now (black, but in a fade) */
static float sh_v[VDP_MAX_H * MAX_SCALE];                     /* the output's rows in the enemies' picture; its columns: the one
                                                               * left of it (-1: no shadow there), and how far on, of 256 */
static struct { int16_t x, f; } sh_col[VDP_MAX_W * MAX_SCALE];
static uint8_t sh_seen[VDP_MAX_H][VDP_MAX_W], sh_fade[VDP_MAX_H][VDP_MAX_W];   /* where one was: frames left; what is left to be seen of it */
static uint8_t sh_was[VDP_MAX_H][VDP_MAX_W], sh_wipe[VDP_MAX_W];   /* the picture before; the columns where it is being wiped out, frames */
static uint8_t sh_idx;                                        /* the number of their colour */
static uint8_t sh_man[VDP_MAX_H][VDP_MAX_W];                  /* the rows at the feet of the one who strikes, when the game itself draws them */
static int sh_man_on;

/* each pixel's average with its neighbours, twice over: along the rows, then down the columns */
static void sh_blur(int w) {
    static uint8_t tmp[VDP_MAX_H][VDP_MAX_W];
    for (int pass = 0; pass < 2; pass++) {
        for (int y = sh_y0; y <= sh_y1; y++) {
            int sum = 0;
            for (int x = -SH_RX; x < w; x++) {
                if (x + SH_RX < w) sum += sh_a[y][x + SH_RX];
                if (x - SH_RX - 1 >= 0) sum -= sh_a[y][x - SH_RX - 1];
                if (x >= 0) tmp[y][x] = (uint8_t)(sum / (2 * SH_RX + 1));
            }
        }
        for (int y = sh_y0; y <= sh_y1; y++)
            for (int x = 0; x < w; x++) {
                int sum = 0;
                for (int j = -SH_RY; j <= SH_RY; j++) if (y + j >= sh_y0 && y + j <= sh_y1) sum += tmp[y + j][x];
                sh_a[y][x] = (uint8_t)(sum / (2 * SH_RY + 1));
            }
    }
}

/* Dark Force, each time, and the Profound Darkness: their black is their own, down to the ground */
static int sh_last_bosses(void) {
    int ev = m68k_ram[EVENT_BATTLE_INDEX];
    return ev == 0x09 || ev == 0x11 || ev == 0x12 || ev == EVENT_PROFOUND;
}

/* this frame's (en_picture's already there). arriving: the enemies slide into their places, and nothing is remembered */
static void sh_find(int w, int h, const uint32_t *tpal, int arriving) {
    static uint8_t art[VDP_MAX_H][VDP_MAX_W], found[VDP_MAX_H][VDP_MAX_W];
    en_darks(0);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) art[y][x] = (uint8_t)(!en_px[y][x] ? 0 : en_is_dark(y, x, 0) ? 2 : 1);
    if (arriving) { memset(sh_seen, 0, sizeof sh_seen); memset(sh_fade, 0, sizeof sh_fade); memset(sh_wipe, 0, sizeof sh_wipe); }
    if (memcmp(sh_was, art, sizeof art)) {                    /* (most frames it is the same picture) */
        int lost[VDP_MAX_W + 1] = {0}, more[VDP_MAX_W + 1] = {0};   /* pixels gone, and come, up to each column */
        shadow_find(&art[0][0], VDP_MAX_W, w, h, &found[0][0]);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                lost[x + 1] += sh_was[y][x] && !art[y][x];
                more[x + 1] += art[y][x] && art[y][x] != sh_was[y][x];
            }
        for (int x = 0; x < w; x++) { lost[x + 1] += lost[x]; more[x + 1] += more[x]; }
        for (int x = 0; x < w; x++) {
            int a = x < SH_NEAR ? 0 : x - SH_NEAR, b = x + SH_NEAR + 1 > w ? w : x + SH_NEAR + 1;
            if (more[b] > more[a]) sh_wipe[x] = 0;
            else if (lost[b] > lost[a] && !arriving) sh_wipe[x] = 10;
            else if (sh_wipe[x]) sh_wipe[x] -= (uint8_t)en_aged;
        }
        memcpy(sh_was, art, sizeof art);
    } else
        for (int x = 0; x < w; x++) if (sh_wipe[x]) sh_wipe[x] -= (uint8_t)en_aged;
    sh_on = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t *n = &sh_seen[y][x], *q = &sh_mask[y][x];
            *q = found[y][x] && (!sh_wipe[x] || *n);
            if (*q) *n = SH_KEEP;
            else if (*n) { *n -= (uint8_t)en_aged; *q = art[y][x] == 2; }
            if (*q) { sh_fade[y][x] = SH_DEEP; sh_idx = en_px[y][x] & 0x3F; }
            else if (en_aged) sh_fade[y][x] = (uint8_t)(sh_fade[y][x] * 225 >> 8);
            sh_on |= sh_fade[y][x];
        }
    sh_dark = tpal[sh_idx];
    for (int y = 0; sh_man_on && y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t c = layer[L_ACTION][y][x];
            if (!sh_man[y][x] || !c || sh_mask[y][x] || !(en_dark[c >> 5 & 1] >> (c & 31) & 1)) continue;
            sh_mask[y][x] = SH_MAN;
            sh_on = 1;
            sh_dark = tpal[c & 0x3F];
        }
    if (!sh_on) return;
    sh_y0 = h; sh_x0 = w; sh_y1 = sh_x1 = -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            sh_a[y][x] = sh_mask[y][x] ? SH_DEEP : sh_fade[y][x];
            if (!sh_a[y][x]) continue;
            if (y < sh_y0) sh_y0 = y;
            sh_y1 = y;
            if (x < sh_x0) sh_x0 = x;
            if (x > sh_x1) sh_x1 = x;
        }
    sh_y0 = sh_y0 > 2 * SH_RY + 1 ? sh_y0 - 2 * SH_RY - 1 : 0;
    sh_y1 = sh_y1 + 2 * SH_RY + 1 < h ? sh_y1 + 2 * SH_RY + 1 : h - 1;
    sh_x0 = sh_x0 > 2 * SH_RX ? sh_x0 - 2 * SH_RX : 0;
    sh_x1 = sh_x1 + 2 * SH_RX < w ? sh_x1 + 2 * SH_RX : w - 1;
    sh_blur(w);
}

/* ... and out of the picture (once the ground has mirrored the rest of it) */
static void sh_lift(int w) {
    for (int y = sh_y0; y <= sh_y1; y++)
        for (int x = 0; x < w; x++) {
            if (!sh_mask[y][x]) continue;
            uint8_t e = layer[L_ENEMY][y][x];
            layer[sh_mask[y][x] == SH_ENEMY && e && !(e & 0x80) ? L_ENEMY : L_ACTION][y][x] = 0;
        }
}

static int sh_row(int Y) { return sh_on && sh_v[Y] > (float)sh_y0 - 1.0f && sh_v[Y] < (float)sh_y1 + 1.0f; }
/* the shadows in one output row: the two rows of theirs it lies between, and how far from the one to the other (of 256).
 * 0: none there */
typedef struct { const uint8_t *a, *b; int f; } ShRow;
static int sh_row_at(int Y, int h, ShRow *r) {
    static const uint8_t NONE[VDP_MAX_W];
    float v = sh_v[Y];
    int y = (int)floorf(v);
    if (y < 0 || y + 1 >= h) return 0;
    r->a = y < sh_y0 || y > sh_y1 ? NONE : sh_a[y];
    r->b = y + 1 < sh_y0 || y + 1 > sh_y1 ? NONE : sh_a[y + 1];
    r->f = (int)((v - (float)y) * 256.0f);
    return 1;
}
/* the ground's colour f at output column X of it, under the shadow there */
static inline uint32_t sh_under(uint32_t f, int X, const ShRow *s) {
    int x = sh_col[X].x, k = sh_col[X].f, a;
    if (x < 0 || !(a = ((s->a[x] * (256 - k) + s->a[x + 1] * k) * (256 - s->f) + (s->b[x] * (256 - k) + s->b[x + 1] * k) * s->f) >> 16)) return f;
    int r = (int)(f >> 16 & 255), g = (int)(f >> 8 & 255), b = (int)(f & 255);
    r += (((int)(sh_dark >> 16 & 255) - r) * a) >> 8; g += (((int)(sh_dark >> 8 & 255) - g) * a) >> 8; b += (((int)(sh_dark & 255) - b) * a) >> 8;
    return 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

/* ------------------------------------------------------------------ a glossy ground
 * (PsiLok, 2026-12-21: "could the enemy sprites reflect from the ground?") The enemies in it, when a 3D backdrop's
 * ground mirrors. Each is turned over at the ground it stands on: the row of its feet, or, for one in the air, of its
 * shadow (a flat dark shape apart from it). Made at the game's size and seen through the enemies' camera; softer, and
 * fainter, the further down. A jump keeps the ground it left. */
#define S3_COMPS 48
#define S3_SLOTS 16
#define S3_HOLD  45
#define S3_FLIP  0.86f                   /* its height there against its own: the ground is seen from above */
typedef struct { int x0, y0, x1, y1, n, dark, feet, shadow, ground; } S3Comp;
static struct { int x0, x1, ground, shadow, ttl, off; } s3_slot[S3_SLOTS];
static uint32_t s3_refl[VDP_MAX_H][VDP_MAX_W];               /* how much, of 255 (the high byte), and its colour */
static int s3_mirror;                                        /* how much the ground mirrors, of 255 */
static int s3_white = 256;                                   /* (0: the whole place is flashed white) */

static int s3_over(int a0, int a1, int b0, int b1) {         /* two stretches: half of the shorter one shared? */
    int lo = a0 > b0 ? a0 : b0, hi = a1 < b1 ? a1 : b1, wa = a1 - a0 + 1, wb = b1 - b0 + 1;
    return (hi - lo + 1) * 2 >= (wa < wb ? wa : wb);
}

/* arriving: the enemies slide into their places (else one's feet may be off the ground for S3_HOLD frames before the
 * ground is taken to be under them there) */
static void s3_reflect(int w, int h, const uint32_t *tpal, const uint32_t *pal, int arriving) {
    static uint8_t label[VDP_MAX_H][VDP_MAX_W];
    static int stack[VDP_MAX_H * VDP_MAX_W];
    static S3Comp c[S3_COMPS + 1];
    int n = 0, hold = arriving ? 0 : S3_HOLD;
    s3_mirror = s3->mirror;
    for (int i = 0; i < S3_SLOTS; i++) if (s3_slot[i].ttl > 0) s3_slot[i].ttl -= en_aged;
    en_darks(1);
    memset(label, 0, sizeof label);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (label[y][x] || !en_px[y][x] || n >= S3_COMPS) continue;
            S3Comp *k = &c[++n];
            int lit[VDP_MAX_H] = {0};                         /* its rows' bright pixels: its feet are not its shadow */
            int top = 0;
            *k = (S3Comp){x, y, x, y, 0, 0, 0, 0, 0};
            label[y][x] = (uint8_t)n;
            stack[top++] = y * VDP_MAX_W + x;
            while (top) {
                int p = stack[--top], py = p / VDP_MAX_W, px = p % VDP_MAX_W, d = en_is_dark(py, px, 1);
                k->n++; k->dark += d; lit[py] += !d;
                if (px < k->x0) k->x0 = px;
                if (px > k->x1) k->x1 = px;
                if (py > k->y1) k->y1 = py;
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++) {
                        int ny = py + j, nx = px + i;
                        if (ny < 0 || ny >= h || nx < 0 || nx >= w || label[ny][nx] || !en_px[ny][nx]) continue;
                        label[ny][nx] = (uint8_t)n;
                        stack[top++] = ny * VDP_MAX_W + nx;
                    }
            }
            k->feet = k->y1;
            for (int r = k->y1; r > k->y1 - 14 && r >= k->y0; r--) if (lit[r] >= 2) { k->feet = r; break; }
        }
    for (int i = 1; i <= n; i++) {                            /* which of them are shadows */
        S3Comp *k = &c[i];
        int kh = k->y1 - k->y0 + 1;
        if (k->n < 40 || k->dark * 20 < k->n * 19 || kh > 22 || k->x1 - k->x0 < kh) continue;
        for (int j = 1; j <= n; j++)
            if (j != i && c[j].n > k->n && c[j].y1 <= k->y1 && s3_over(k->x0, k->x1, c[j].x0, c[j].x1)) { k->shadow = 1; break; }
    }
    memset(s3_refl, 0, sizeof s3_refl);
    int white = 0;                                            /* the whole place flashed white: nothing to see in it */
    for (int i = 3; i <= 8; i++) white += (int)(pal[i] >> 8 & 255);
    s3_white = white = white / 6 > 200 ? 0 : 256;
    for (int i = 1; i <= n; i++) {
        S3Comp *k = &c[i];
        if (k->shadow) continue;
        int g = k->feet, gf = k->feet, sh = 0, x0 = k->x0, x1 = k->x1;
        for (int j = 1; j <= n; j++) {
            if (j == i || !s3_over(k->x0, k->x1, c[j].x0, c[j].x1)) continue;
            if (c[j].shadow) { g = (c[j].y0 + c[j].y1) / 2; sh = 1; continue; }
            if (c[j].feet > gf) gf = c[j].feet;               /* (a part of the same one, lower down) */
        }
        if (!sh) g = gf;
        int at = -1, old = 0;
        for (int j = 0; j < S3_SLOTS; j++) {
            if (s3_slot[j].ttl > 0 && s3_over(x0, x1, s3_slot[j].x0, s3_slot[j].x1)) { at = j; break; }
            if (s3_slot[j].ttl < s3_slot[old].ttl) old = j;
        }
        if (at < 0) { at = old; s3_slot[at].x0 = x0; s3_slot[at].x1 = x1; s3_slot[at].ground = g; s3_slot[at].shadow = sh; s3_slot[at].off = 0; }
        else if (sh || g > s3_slot[at].ground) { s3_slot[at].ground = g; s3_slot[at].shadow = sh; s3_slot[at].off = 0; }
        else if (g < s3_slot[at].ground - 1 && !s3_slot[at].shadow && (s3_slot[at].off += en_aged) > hold) { s3_slot[at].ground = g; s3_slot[at].off = 0; }
        else if (g >= s3_slot[at].ground - 1) s3_slot[at].off = 0;
        s3_slot[at].ttl = 30;
        k->ground = s3_slot[at].ground;
        /* (in the air: half as far under the ground as over it, or those in front would hide it) */
        float air = k->ground > gf ? (float)(k->ground - gf) * 0.5f : 0.0f;
        for (int y = k->ground + 1; y < h; y++) {
            float d = (float)(y - k->ground);
            int sy = (int)floorf((float)gf + 0.5f - (d - air) / S3_FLIP), soft = d > 12.0f ? 2 : 1;
            if (sy + soft < k->y0) break;
            int a = (int)((float)s3_mirror * (1.0f - d / 110.0f));
            int wob = d > 8.0f ? (y * 5 >> 1 & 3) == 1 ? 1 : (y * 5 >> 1 & 3) == 3 ? -1 : 0 : 0;
            if (a < 24) a = 24;
            a = a * white >> 8;
            for (int x = x0 - 1; x <= x1 + 1; x++) {
                int cr = 0, cg = 0, cb = 0, m = 0, sx = x + wob;
                if (x < 0 || x >= w || sx < 0 || sx >= w) continue;
                for (int t = -soft; t <= soft; t++) {
                    int yy = sy + t;
                    if (yy < 0 || yy >= h || label[yy][sx] != i || (sh_on && sh_mask[yy][sx])) continue;
                    uint8_t p = en_px[yy][sx];
                    uint32_t v = own_or(p == layer[L_ENEMY][yy][sx] ? en_own_a : en_own_s, yy, sx, p, tpal);
                    cr += (int)(v >> 16 & 255); cg += (int)(v >> 8 & 255); cb += (int)(v & 255); m++;
                }
                if (m) s3_refl[y][x] = (uint32_t)(a * m / (2 * soft + 1)) << 24 | (uint32_t)(cr / m) << 16 | (uint32_t)(cg / m) << 8 | (uint32_t)(cb / m);
            }
        }
    }
}

/* what is remembered of the enemies on the ground from one frame to the next, forgotten: another battle, or another
 * moment of this one (a rewind) */
static void en_forget(void) {
    if (!en_kept) return;
    en_kept = 0;
    memset(sh_seen, 0, sizeof sh_seen);
    memset(sh_fade, 0, sizeof sh_fade);
    memset(sh_was, 0, sizeof sh_was);
    memset(sh_wipe, 0, sizeof sh_wipe);
    memset(s3_slot, 0, sizeof s3_slot);
}
void depth_set_soft_shadows(int on) {
    if ((on != 0) != sh_want) en_forget();
    sh_want = on != 0;
}
void depth_set_backdrops_3d(int on) { s3_want = on != 0; }

/* the ground at a pixel, with what is mirrored there */
static inline uint32_t s3_glossy(uint32_t f, uint32_t m) {
    int a = (int)(m >> 24), r = (int)(f >> 16 & 255), g = (int)(f >> 8 & 255), b = (int)(f & 255);
    r += ((int)(m >> 16 & 255) - r) * a / 255; g += ((int)(m >> 8 & 255) - g) * a / 255; b += ((int)(m & 255) - b) * a / 255;
    return 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

/* the place in one output row: the layers that can be seen in it, the nearest first -- each one's pixels there, and
 * which of them the output's columns show (the ground's: found from x0 and dx) */
typedef struct {
    int n, ground, gloss, w;             /* how many; which is the ground (-1: none), if it is glossy, how wide */
    const uint8_t *px[SCENE3D_LAYERS];
    const int16_t *col[SCENE3D_LAYERS];
    float x0, dx;
} S3Row;
static void s3_row_at(int Y, S3Row *r) {
    const uint8_t *v = s3_vis[Y];
    *r = (S3Row){.n = v[0], .ground = -1, .x0 = s3_x0[Y], .dx = s3_dx[Y]};
    for (int i = 0; i < r->n; i++) {
        const Scene3DLayer *q = &s3->layer[v[i + 1]];
        r->px[i] = q->px + (size_t)s3_row[v[i + 1]][Y] * (size_t)q->w;
        r->col[i] = s3_col[v[i + 1]];
        if (q->ground) { r->ground = i; r->gloss = q->ground > 1; r->w = q->w; }
    }
}
/* the nearest thing of it at output column X: its colour's number, and whether it is the ground. 0: nothing there */
static inline int s3_at(const S3Row *r, int X, int *ground) {
    for (int i = 0; i < r->n; i++) {
        int u, c;
        if (i == r->ground) { u = (int)(r->x0 + (float)X * r->dx); u = u < 0 ? 0 : u >= r->w ? r->w - 1 : u; }
        else u = r->col[i][X];
        if ((c = r->px[i][u]) != 0) { *ground = i == r->ground; return c; }
    }
    return 0;
}
/* ... the colour to draw; (ve, ue) the enemies' picture there, or -1 */
static inline uint32_t s3_pixel(const S3Row *r, int X, int ve, int ue) {
    int ground, c = s3_at(r, X, &ground);
    if (!c) return 0xFF000000u;
    uint32_t m = ground && r->gloss && ve >= 0 && ue >= 0 ? s3_refl[ve][ue] : 0;
    return m ? s3_glossy(s3_pal[c], m) : s3_pal[c];
}

/* Most of a layer is empty: the columns between which each of its rows has something (eights of them; the windows, the
 * pointer, the action, the enemies, the party, and the pan's picture of the others), and where the output shows them */
typedef struct { int16_t a, b; } Span;                       /* from a to b - 1; a == b: nothing */
enum { SPAN_MIMG = NLAYERS, NSPANS };
static Span spans[NSPANS][VDP_MAX_H];
static void spans_find(Span *to, uint8_t (*px)[VDP_MAX_W], int w, int h, int fine) {
    static const int NEAR = 2;                                /* (Scale2x takes a neighbour's pixel, at four times twice) */
    Span own[VDP_MAX_H];
    for (int y = 0; y < h; y++) {
        int a = 0, b = (w + 7) & ~7;
        while (a < b && !get8(px[y] + a)) a += 8;
        while (b > a && !get8(px[y] + b - 8)) b -= 8;
        to[y] = own[y] = a == b ? (Span){0, 0} : (Span){(int16_t)a, (int16_t)(b < w ? b : w)};
    }
    for (int y = 0; fine && y < h; y++) {
        int a = w, b = 0;
        for (int i = y < NEAR ? 0 : y - NEAR; i <= y + NEAR && i < h; i++) {
            if (own[i].a == own[i].b) continue;
            if (own[i].a < a) a = own[i].a;
            if (own[i].b > b) b = own[i].b;
        }
        to[y] = a >= b ? (Span){0, 0} : (Span){(int16_t)(a < NEAR ? 0 : a - NEAR), (int16_t)(b + NEAR > w ? w : b + NEAR)};
    }
}
/* for each column of a layer the first one of the output that shows it or one further right (one more at the end) */
static void first_columns(int16_t *from, const int16_t *map, int ow, int w) {
    int X = 0, end = ow;
    while (X < ow && map[X] < 0) X++;
    while (end > X && map[end - 1] < 0) end--;
    for (int u = 0; u <= w; u++) {
        while (X < end && map[X] < u) X++;
        from[u] = (int16_t)X;
    }
}

/* A row of the output, as it is put together: each part is made anew only when another row of its layer is shown */
#define OUT_W (VDP_MAX_W * MAX_SCALE)
typedef struct {
    uint32_t far[OUT_W];                                      /* the place behind everyone */
    uint32_t row[OUT_W + 8];                                  /* ... with all that is before it; what the fog and the light
                                                               * come over still without them: there, `open` is all ones */
    uint32_t open[OUT_W + 8];
    uint32_t dark[OUT_W + 8];                                 /* the same with this row's shadows on the ground */
    uint32_t glow[OUT_W + 8];                                 /* the light there */
    uint8_t n1[OUT_W + 8], n2[OUT_W + 8];                     /* the fog's two noises */
} RowParts;

static void row_far(const Rows *q, RowParts *r, int Y, int ve) {
    uint32_t *far = r->far;
    int ow = q->ow;
    if (zf_on || oc_on) {
        const uint32_t *px = zf_buf[zf_row[Y]];
        for (int X = 0; X < ow; X++) far[X] = px[zf_col[X]];
        for (int X = 0; bd_tint && X < ow; X++) far[X] = tinted(far[X], bd_tm[0], bd_tm[1], bd_tm[2], bd_ta[0], bd_ta[1], bd_ta[2]);
        return;
    }
    if (!s3) {
        const uint8_t *px = q->L[L_BG] + (size_t)q->rb[Y] * (size_t)q->ls;
        const int16_t *cb = q->cb;
        const uint32_t *tpal = q->tpal;
        for (int X = 0; X < ow; X++) far[X] = tpal[px[cb[X]] & 0x3F];
        return;
    }
    S3Row place;                                              /* a 3D backdrop: the furthest of its layers first */
    s3_row_at(Y, &place);
    if (!place.n) for (int X = 0; X < ow; X++) far[X] = 0xFF000000u;
    for (int i = place.n - 1; i >= 0; i--) {
        const uint8_t *px = place.px[i];
        const int16_t *col = place.col[i];
        int last = i == place.n - 1, c;
        if (i != place.ground) {
            if (last) for (int X = 0; X < ow; X++) far[X] = s3_pal[px[col[X]]];    /* (0: black) */
            else for (int X = 0; X < ow; X++) if ((c = px[col[X]]) != 0) far[X] = s3_pal[c];
            continue;
        }
        const uint32_t *m = place.gloss && ve >= 0 ? s3_refl[ve] : NULL;           /* what is mirrored in it */
        const F4 x0 = f4(place.x0), dx = f4(place.dx), four = f4(4.0f);
        const I4 most = i4(place.w - 1), none = i4(0);
        static const float FIRST[4] = {0.0f, 1.0f, 2.0f, 3.0f};
        F4 X4 = f4_load(FIRST);
        for (int X = 0; X < ow; X += 4, X4 = f4_add(X4, four)) {
            int32_t u[4];
            I4 v = f4_int(f4_add(x0, f4_mul(X4, dx)));
            v = i4_pick(i4_less(v, none), none, i4_pick(i4_less(most, v), most, v));
            i4_store(u, v);
            for (int k = 0; k < 4 && X + k < ow; k++) {
                if ((c = px[u[k]]) == 0) { if (last) far[X + k] = 0xFF000000u; continue; }
                uint32_t g = m && col_en[X + k] >= 0 ? m[col_en[X + k]] : 0;
                far[X + k] = g ? s3_glossy(s3_pal[c], g) : s3_pal[c];
            }
        }
    }
}

/* what stands before it, each kind over the ones before: the enemies, the action, the party, the windows, the pointer */
static void row_near(const Rows *q, RowParts *r, int Y, uint8_t *fr) {
    const uint32_t *pal = q->pal, *tpal = q->tpal;
    const int16_t *ce = q->ce, *cp = q->cp;
    int ls = q->ls, ow = q->ow, vu = Y / q->ui_div, ve = row_en[Y], vp = row_pa[Y], fe = q->re[Y], fp = q->rp[Y], gu = Y / q->scale;
    uint32_t *row = r->row, *open = r->open;
    int c, u;
    memcpy(row, r->far, (size_t)ow * sizeof *row);
    memset(open, 0xFF, (size_t)ow * sizeof *open);
    memset(fr, WX_FRONT_BG, (size_t)ow);
    /* what is behind the fog. (Profound Darkness: what the plane holds of the boss itself stays, and is seen through the
     * enemies' camera as the rest of the boss is, so its two halves never part) */
    const uint8_t *l_ac = ve >= 0 ? q->L[L_ACTION] + (size_t)fe * (size_t)ls : NULL;
    if (ve >= 0) {
        const uint8_t *l_en = q->L[L_ENEMY] + (size_t)fe * (size_t)ls, *own_bg = q->L[L_BG] + (size_t)fe * (size_t)ls;
#define BEHIND(X, colour) do { uint32_t one = colour; row[X] = zf_on ? zf_over(one, X, Y, zf_feet[ve][u]) : one; fr[X] = WX_FRONT_ENEMY; } while (0)   /* (Zio's stage: he stands in it) */
        for (int X = pd_on ? q->fe[0] : ow; X < q->fe[q->w]; X++)
            if ((u = col_en[X]) >= 0 && pd_keep[fe / pd_div][ce[X] / pd_div]) BEHIND(X, tpal[own_bg[ce[X]] & 0x3F]);
        Span s = spans[L_ENEMY][ve];
        for (int X = q->fe[s.a]; X < q->fe[s.b]; X++)
            if ((c = l_en[ce[X]]) != 0) { u = col_en[X]; BEHIND(X, own_or(q->own_a, ve, u, (uint8_t)c, tpal)); }
        s = spans[L_ACTION][ve];
        for (int X = q->fe[s.a]; X < q->fe[s.b]; X++) {
            int man = q->figs ? fig_at[ve][col_en[X]] : 0;    /* (a mod's finer picture of one who strikes) */
            uint32_t v;
            if (!man && !l_ac[ce[X]]) continue;
            u = col_en[X];
            if (man) { if (fig_pixel(man - 1, X, Y, &v)) BEHIND(X, v); continue; }
            BEHIND(X, own_or(q->own_s, ve, u, l_ac[ce[X]], tpal));
        }
#undef BEHIND
    }
    /* before it: the party. The step: the one stood there read from lower down (drawn higher), the others from higher up,
     * in front; the view turned: each of the two moved along */
    int step = q->t_dy || q->a_dy, st = q->stands, a = ow, b = 0;
    int YT = Y - q->t_dy, YO = Y - q->a_dy, vpt = vp, fpt = fp, vpo = vp, fpo = fp;
    if (step) {
        vpt = YT >= 0 && YT < q->oh ? row_pa[YT] : -1;
        fpt = YT >= 0 && YT < q->oh ? q->rp[YT] : 0;
        vpo = YO >= 0 && YO < q->oh ? row_pa[YO] : -1;
        fpo = YO >= 0 && YO < q->oh ? q->rp[YO] : 0;
    }
    int aside_t = step || !q->panning ? 0 : q->t_out, aside_o = step || !q->panning ? 0 : q->a_out;
    int others = step || q->panning;                          /* (they are in a picture of their own) */
    if (vpt >= 0) {
        Span s = spans[L_PARTY][vpt];
        if (s.a < s.b) { a = q->fp[s.a] + aside_t; b = q->fp[s.b] + aside_t; }
    }
    if (others && vpo >= 0) {
        Span s = spans[SPAN_MIMG][vpo];
        if (s.a < s.b) {
            int a2 = q->fp[s.a] + aside_o, b2 = q->fp[s.b] + aside_o;
            a = a2 < a ? a2 : a;
            b = b2 > b ? b2 : b;
        }
    }
    if (st) { a = 0; b = ow; }
    if (a < 0) a = 0;
    if (b > ow) b = ow;
    const uint8_t *l_pt = vpt >= 0 ? q->L[L_PARTY] + (size_t)fpt * (size_t)ls : NULL;
    const uint8_t *l_mo = vpo >= 0 ? q->mi + (size_t)fpo * (size_t)ls : NULL;
    for (int X = a; X < b; X++) {
        int pu = 0, pv = -1, pm = 0, sk = 0;                  /* whether put back (under action); its row; the others'; */
        uint32_t pc = 0;                                      /* (a finer picture's: whose, and its colour) */
        const uint32_t *po = q->own_a;
        c = 0;
        u = -1;
        if (step) {                                           /* the others in front, a step down; the one up */
            if (l_mo && (u = col_pa[X]) >= 0) {
                c = l_mo[cp[X]];
                if (st) c = st_pixel(1, X, YO, c, &pc, &sk);
                if (c) { pu = pm = 1; pv = vpo; po = q->own_m; }
            }
            if (!c && l_pt && (u = col_pa[X]) >= 0) {
                c = l_pt[cp[X]];
                if (st) c = st_pixel(0, X, YT, c, &pc, &sk);
                if (c) { pu = party_under[vpt][u]; pv = vpt; }
            }
        } else if (vp >= 0) {
            int XT = X - aside_t, XO = X - aside_o;
            if (XT >= 0 && XT < ow && (u = col_pa[XT]) >= 0) {
                c = l_pt[cp[XT]];
                if (st) c = st_pixel(0, XT, Y, c, &pc, &sk);
                if (c) { pu = party_under[vp][u]; pv = vp; }
            }
            if (others && !c && XO >= 0 && XO < ow && (u = col_pa[XO]) >= 0) {
                c = l_mo[cp[XO]];
                if (st) c = st_pixel(1, XO, Y, c, &pc, &sk);
                if (c) { pu = pm = 1; pv = vp; po = q->own_m; }
            }
        }
        if (!c) continue;
        if (sk < 0) pu |= st_up[-sk - 1].under;               /* (nothing there at the game's size: as most of theirs) */
        if (pu && ve >= 0 && col_en[X] >= 0 && l_ac[ce[X]]) continue;
        if (!sk) pc = po ? own_or(po, q->moves ? pv - mv_off[pm][pv][u] : pv, u, (uint8_t)c, tpal) : tpal[c & 0x3F];
        if (q->lit && ve >= 0 && col_en[X] >= 0) {            /* the party catches some of the light */
            uint32_t l = light_px[ve][col_en[X]];
            int cr = (int)(pc >> 16 & 255) + (int)(l >> 16) / 3, cg = (int)(pc >> 8 & 255) + (int)(l >> 8 & 255) / 3, cb3 = (int)(pc & 255) + (int)(l & 255) / 3;
            pc = 0xFF000000u | (uint32_t)(cr > 255 ? 255 : cr) << 16 | (uint32_t)(cg > 255 ? 255 : cg) << 8 | (uint32_t)(cb3 > 255 ? 255 : cb3);
        }
        row[X] = pc;
        open[X] = 0;
        fr[X] = pu ? WX_FRONT_PARTY_UNDER : WX_FRONT_PARTY;
    }
    /* ... the windows, and the cursor over an enemy */
    const uint8_t *l_ui = q->L[L_UI] + (size_t)vu * (size_t)ls;
    Span s = spans[L_UI][gu];
    for (int X = q->fu[s.a]; X < q->fu[s.b]; X++)
        if ((c = l_ui[q->cu[X]]) != 0) { row[X] = pal[c & 0x3F]; open[X] = 0; fr[X] = WX_FRONT_UI; }
    if (ve < 0) return;
    const uint8_t *l_po = q->L[L_POINTER] + (size_t)fe * (size_t)ls;
    s = spans[L_POINTER][ve];
    for (int X = q->fe[s.a]; X < q->fe[s.b]; X++)
        if ((c = l_po[ce[X]]) != 0) { row[X] = pal[c & 0x3F]; open[X] = 0; fr[X] = WX_FRONT_UI; }
}

/* the fog over what is behind it (prof: how thick it is in this row, of 256; tint: its colour), and the effects' light */
static void row_fog(uint32_t *dst, const uint32_t *src, const RowParts *r, int ow, int prof, uint32_t tint, int lit) {
    const P4 to = p4(tint);
    const W8 thick = w8(prof), least = w8(80), five = w8(5), three = w8(3);
    for (int X = 0; X < ow; X += 8) {
        uint32_t end[8], *o = X + 8 <= ow ? dst + X : end;
        I4 m0 = i4_load(r->open + X), m1 = i4_load(r->open + X + 4);
        P4 a = p4_load(src + X), b = p4_load(src + X + 4);
        if (prof) {
            W8 d = w8_shr(w8_add(w8_mul(w8_bytes(r->n1 + X), five), w8_mul(w8_bytes(r->n2 + X), three)), 3);   /* 0..255 */
            d = w8_most(w8_shl(w8_less(d, least), 1), 255);                                                    /* contrast: wisps */
            d = w8_keep(w8_shr(w8_mul(d, thick), 8), m0, m1);
            a = p4_toward_lo(a, to, d);
            b = p4_toward_hi(b, to, d);
        }
        if (lit) {
            a = p4_add(a, p4_keep(p4_load(r->glow + X), m0));
            b = p4_add(b, p4_keep(p4_load(r->glow + X + 4), m1));
        }
        p4_store(o, a);
        p4_store(o + 4, b);
        if (o == end) memcpy(dst + X, end, (size_t)(ow - X) * sizeof *dst);
    }
}

static void compose_rows(void *ctx, int y0, int y1) {
    const Rows *q = ctx;
    int ow = q->ow, step = q->t_dy || q->a_dy, was1 = -1, was2 = -1, glow_of = -2, shaded = 0;
    int far_en = s3 && s3->mirror;                            /* (what is behind everyone mirrors the enemies) */
    uint32_t tint = 0xFF000000u | (uint32_t)q->tint_r << 16 | (uint32_t)q->tint_g << 8 | (uint32_t)q->tint_b;
    RowParts r;
    memset(r.open + ow, 0, 8 * sizeof *r.open);               /* (past the row's end: nothing) */
    memset(r.glow + ow, 0, 8 * sizeof *r.glow);
    memset(r.row + ow, 0, 8 * sizeof *r.row);
    memset(r.dark + ow, 0, 8 * sizeof *r.dark);
    memset(r.n1 + ow, 0, 8);
    memset(r.n2 + ow, 0, 8);
    for (int Y = y0; Y < y1; Y++) {
        int ve = row_en[Y], prof = q->fog_on ? fog_profile[Y] : 0, shade = sh_row(Y);
        uint32_t *dst = q->out + (size_t)Y * (size_t)q->out_stride;
        const uint32_t *src = r.row;
        ShRow shadow;
        int first = Y == y0, same_en = !first && q->re[Y] == q->re[Y - 1];
        int same_far = !first && (zf_on || oc_on ? zf_row[Y] == zf_row[Y - 1] : s3 ? s3_same_row(Y) && (!far_en || same_en) : q->rb[Y] == q->rb[Y - 1]);
        int same = same_far && same_en && !step && Y / q->ui_div == (Y - 1) / q->ui_div && q->rp[Y] == q->rp[Y - 1]
            && (!zf_on || zf_row[Y] == zf_row[Y - 1]) && (!q->figs || fig_cy[Y] == fig_cy[Y - 1]) && (!q->stands || st_cy[Y] == st_cy[Y - 1]);
        int same_fog = !prof || (fog_row1[Y] == was1 && fog_row2[Y] == was2);
        if (same && same_fog && prof == (q->fog_on ? fog_profile[Y - 1] : 0) && !shade && !shaded) {
            memcpy(dst, dst - q->out_stride, (size_t)ow * sizeof *dst);      /* the row above, again */
            memcpy(front[Y], front[Y - 1], (size_t)ow);
            continue;
        }
        if (!same_far) row_far(q, &r, Y, ve);
        if (!same) row_near(q, &r, Y, front[Y]);
        else memcpy(front[Y], front[Y - 1], (size_t)ow);
        shaded = shade;
        if (shade && sh_row_at(Y, q->h, &shadow)) {           /* (the ground's: not on who stands there) */
            memcpy(r.dark, r.row, (size_t)ow * sizeof *r.dark);
            for (int X = 0; X < ow; X++) if (front[Y][X] == WX_FRONT_BG) r.dark[X] = sh_under(r.row[X], X, &shadow);
            src = r.dark;
        }
        if (prof && fog_row1[Y] != was1) {
            const uint8_t *n = noise[was1 = fog_row1[Y]];
            for (int X = 0; X < ow; X++) r.n1[X] = n[fog_col1[X]];
        }
        if (prof && fog_row2[Y] != was2) {
            const uint8_t *n = noise[was2 = fog_row2[Y]];
            for (int X = 0; X < ow; X++) r.n2[X] = n[fog_col2[X]];
        }
        int lit = q->lit && ve >= 0;
        if (lit && ve != glow_of) {
            const uint32_t *l = light_px[glow_of = ve];
            for (int X = 0; X < ow; X++) r.glow[X] = col_en[X] >= 0 ? l[col_en[X]] : 0;
        }
        if (prof || lit) row_fog(dst, src, &r, ow, prof, tint, lit);
        else memcpy(dst, src, (size_t)ow * sizeof *dst);
    }
}

/* ------------------------------------------------------------------ the party's moves
 * (depth_set_moves; PsiLok 2026-12-21: "more frames of animation like jumping back into position after physical
 * attack".) The game takes a fighter out of their place and draws them at the enemy as sprites in their own tiles: a
 * few drawings, held still; then they are back. Here that figure is lifted out of the picture and drawn by the port
 * instead, from those same drawings, on its way there and home and leaning into the blow, all inside the time the game
 * takes anyway. What the game does itself (when, to whom, the slash) is as it was.
 *
 * Each goes in their own way (PsiLok, 2026-12-22). Most leap there and hop back. Rika is quick: there in five frames,
 * images of her strung out behind, and before each blow she parts into several of herself, as her Illusion does, who
 * close into her as it lands. Rune goes as he leaves a dungeon: he breaks up into light where he stands and is there.
 * And everyone standing breathes. */
enum { MV_HOP, MV_DASH, MV_WARP };
/* frames: the way there (the view comes in with it), until they are home, until the last of it is over; and the
 * seconds the view takes to draw back */
static const struct { int in, home, out; float back; } MV_TIME[3] = {
    {9, 19, 19, 0.30f}, {5, 9, 14, 0.22f}, {9, 12, 12, 0.24f}
};
#define MV_LAND 10                       /* frames: landing */
#define MV_HOME_K 1.35f                  /* a figure's size at their place against its size at the enemy: the
                                          * pictures of the party in line are nearer, and so larger */
#define MV_FIGS 4                        /* figures at once: Disrupt and Airslash draw more than one */
#define MV_W 128
#define MV_H 128
#define MV_FOOT 112                      /* a figure's ground in its picture; its middle is MV_W / 2 */
typedef struct {
    uint8_t ix[MV_H][MV_W];              /* the palette's numbers, bit 6 set: 0 is nothing there */
    int any, x0, x1, y0, y1, mid;        /* the box of what is; the middle of its weight, across */
    uint32_t sum;                        /* tells one drawing from another */
    SpritemodFigure art;                 /* a mod's picture of it (px NULL: the game's), its corner at ax, ay in this one */
    int ax, ay;
} MvPose;
typedef struct {
    MvPose first, now, last;             /* the drawing they came in, the one now, the one they leave in */
    float ax, ay;                        /* their feet at the enemy, view pixels */
    float sx, sy, sc, su;                /* where they were last drawn (output pixels; size; off the ground) */
    uint64_t seen;                       /* the frame the game last drew them */
} MvFig;
typedef struct {                         /* one of the party, away from their place */
    MvFig fig[MV_FIGS];
    int n;                               /* how many of them are drawn there */
    int k, way, stage;                   /* whose; how they go; 0 none, 1 at the enemy, 2 on the way back */
    uint64_t t0, pt0;                    /* the frame this stage began, this drawing */
    int f, pose_f, pose_n;               /* frames in this stage (from 1), in this drawing (from 0); drawings so far */
    float q0, r;                         /* where the way there began (1: their place); where they are on it now */
    int next, blows, quiet;              /* frames until their next blow lands (MV_NONE: none coming); blows so far;
                                          * frames since the game last drew them */
    uint64_t blow_t, last_t;             /* the frame the last blow landed; the last frame seen here */
    float part;                          /* Rika's images: how far parted, 0..1 */
    int lit;                             /* Rune's sparks, thrown: 1 at the one end, 2 at the other */
} MvGo;
static int moves_on;
static MvGo mv_go[2], *mv = mv_go;       /* the one acting; the other: the one before, still on the way home */
static uint8_t mv_body[128];             /* the sprites that are a figure, this frame: which + 1 */
static uint64_t mv_land[5];              /* the frame each landed (0: not landing) */
static struct { int x0, y0, x1, y1, ok, who; } mv_home[5];   /* each one's picture at their place, view pixels; whose it is */
static MvPose mv_stood[5];               /* ... and the picture itself (of those who need it) */
static uint32_t mv_dyed[5][MV_H][MV_W];  /* ... and a mod's own colours in it, as spritemod_own_take gives them */
static uint8_t mv_dyes[5], mv_fresh[5];  /* (it has some; the picture was taken this frame) */
static uint8_t mv_own[VDP_MAX_H][VDP_MAX_W], mv_mown[VDP_MAX_H][VDP_MAX_W], mv_tmp[VDP_MAX_H][VDP_MAX_W];

static uint64_t mv_back;                 /* the frame the game was put back to an earlier moment (a rewind); 0: it was not */

void depth_set_moves(int on) { moves_on = on != 0; }
static void mv_reset(void) {
    for (int i = 0; i < 2; i++) { mv_go[i].k = -1; mv_go[i].stage = mv_go[i].f = mv_go[i].n = mv_go[i].quiet = 0; }
    memset(mv_land, 0, sizeof mv_land);
    memset(mv_home, 0, sizeof mv_home);
    memset(mv_body, 0, sizeof mv_body);
    memset(mv_off, 0, sizeof mv_off);
}
void depth_rewound(void) { mv_reset(); mv_back = frame_logical; en_forget(); s3_bg = -1; }
static int mv_way_of(int k) {
    int id = battleui_member(k);
    return id == 5 ? MV_DASH : id == 3 ? MV_WARP : MV_HOP;
}
static float mv_smooth(float p) { p = p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p; return p * p * (3.0f - 2.0f * p); }

/* the box of a picture's pixels, and a number for telling two apart */
static void mv_measure(MvPose *o) {
    long n = 0, across = 0;
    o->any = 0; o->sum = 2166136261u;
    o->x0 = MV_W; o->x1 = -1; o->y0 = MV_H; o->y1 = -1;
    for (int y = 0; y < MV_H; y++)
        for (int x = 0; x < MV_W; x++) {
            int c = o->ix[y][x];
            if (!c) continue;
            o->any = 1;
            n++;
            across += x;
            if (x < o->x0) o->x0 = x;
            if (x > o->x1) o->x1 = x;
            if (y < o->y0) o->y0 = y;
            o->y1 = y;
            o->sum = (o->sum ^ (uint32_t)(y << 15 | x << 8 | c)) * 16777619u;
        }
    o->mid = n ? (int)(across / n) : MV_W / 2;
}

/* figure `fig`'s sprites put together from video memory: whole, whatever slash is over them */
static void mv_capture(MvPose *o, int fig, int ax, int ay) {
    uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
    int order[80], n = 0, link = 0;
    memset(o->ix, 0, sizeof o->ix);
    o->art.px = NULL;
    do { if (link < 80) order[n++] = link; link = vdp.sat_cache[(link * 8 + 3) & 0x3FF] & 0x7F; } while (link && n < 80);
    while (n--) {                                             /* the first in the list is in front: drawn last */
        int id = order[n];
        if (mv_body[id] != fig + 1) continue;
        const SpritemodFigure *g = spritemod_figure(id);
        if (g) {                                              /* a mod's: the whole of it at once, for all its pieces */
            if (o->art.px == g->px) continue;
            o->art = *g;
            o->ax = g->x0 - vdp_view_x0 - ax + MV_W / 2;
            o->ay = g->y0 - ay + MV_FOOT;
            for (int y = 0; y < g->h; y++)
                for (int x = 0; x < g->w; x++) {
                    int v = g->small[y * g->w + x], px = o->ax + x, py = o->ay + y;
                    if (v && px >= 0 && px < MV_W && py >= 0 && py < MV_H) o->ix[py][px] = (uint8_t)(0x40 | g->line | v);
                }
            continue;
        }
        const uint8_t *s = &vdp.vram[(sat + (uint32_t)id * 8) & 0xFFFF], *c = &vdp.sat_cache[(id * 8) & 0x3FF];
        int y0 = ((c[0] << 8 | c[1]) & 0x3FF) - 128, x0 = vdp_sprite_x((unsigned)(s[6] << 8 | s[7])) - vdp_view_x0;
        int cw = (c[2] >> 2 & 3) + 1, ch = (c[2] & 3) + 1, a = s[4] << 8 | s[5];
        for (int y = 0; y < ch * 8; y++)
            for (int x = 0; x < cw * 8; x++) {
                int tx = a & 0x800 ? cw * 8 - 1 - x : x, ty = a & 0x1000 ? ch * 8 - 1 - y : y;
                int tile = (a & 0x7FF) + (tx >> 3) * ch + (ty >> 3);
                uint8_t b = vdp.vram[(tile * 32 + (ty & 7) * 4 + ((tx & 7) >> 1)) & 0xFFFF];
                int v = tx & 1 ? b & 15 : b >> 4, px = x0 + x - ax + MV_W / 2, py = y0 + y - ay + MV_FOOT;
                if (v && px >= 0 && px < MV_W && py >= 0 && py < MV_H) o->ix[py][px] = (uint8_t)(0x40 | (a >> 13 & 3) << 4 | v);
            }
    }
    mv_measure(o);
}

/* The acting one's sprites (mv_body), sorted into figures: pieces that all but touch are one, a small piece goes with
 * the figure beside it. Returns how many figures, left to right, and their boxes */
static int mv_sort(const int *x0, const int *y0, const int *x1, const int *y1, int box[MV_FIGS][4]) {
    int root[128], b[128][4], big[MV_FIGS], n = 0;
    for (int i = 0; i < 128; i++) { root[i] = i; b[i][0] = x0[i]; b[i][1] = y0[i]; b[i][2] = x1[i]; b[i][3] = y1[i]; }
    for (int more = 1; more;) {
        more = 0;
        for (int i = 0; i < 128; i++) {
            if (!mv_body[i] || root[i] != i) continue;
            for (int j = i + 1; j < 128; j++) {
                if (!mv_body[j] || root[j] != j) continue;
                if (b[i][0] > b[j][2] + 5 || b[j][0] > b[i][2] + 5 || b[i][1] > b[j][3] + 5 || b[j][1] > b[i][3] + 5) continue;
                for (int k = 0; k < 128; k++) if (root[k] == j) root[k] = i;
                if (b[j][0] < b[i][0]) b[i][0] = b[j][0];
                if (b[j][1] < b[i][1]) b[i][1] = b[j][1];
                if (b[j][2] > b[i][2]) b[i][2] = b[j][2];
                if (b[j][3] > b[i][3]) b[i][3] = b[j][3];
                more = 1;
            }
        }
    }
    for (int i = 0; i < 128; i++) {
        if (!mv_body[i] || root[i] != i || b[i][2] - b[i][0] < 12 || b[i][3] - b[i][1] < 24) continue;
        int at = n < MV_FIGS ? n++ : -1;
        if (at < 0) break;
        for (; at > 0 && b[big[at - 1]][0] > b[i][0]; at--) big[at] = big[at - 1];
        big[at] = i;
    }
    if (!n) return 0;
    for (int k = 0; k < n; k++) memcpy(box[k], b[big[k]], sizeof box[k]);
    for (int i = 0; i < 128; i++) {
        if (!mv_body[i]) continue;
        int best = 0, bd = 1 << 20;
        for (int k = 0; k < n; k++) {
            int d = root[i] == big[k] ? -1 : abs((x0[i] + x1[i]) / 2 - (box[k][0] + box[k][2]) / 2);
            if (d < bd) { bd = d; best = k; }
        }
        mv_body[i] = (uint8_t)(best + 1);
    }
    return n;
}

/* The game's battle objects: $40 of them, of $40 bytes. A blow with a hand weapon is one that waits its frames out
 * (+$1C) and then shows the slash (bit 15 of its first word set) */
#define BATTLE_OBJECTS  0xD000u
#define OBJ_SLASH       0x4A8
#define SKILL_ILLUSION  0x031C           /* (the command in use, $FFFF4146: 3 a skill, then which) */
#define SKILL_ELIMINAT  0x0315
#define SKILL_ELIMINAT2 0x0330
#define MV_NONE 999
static int mv_next_blow(void) {
    int best = MV_NONE;
    for (unsigned a = BATTLE_OBJECTS; a < BATTLE_OBJECTS + 0x1000u; a += 0x40) {
        unsigned id = (unsigned)m68k_ram[a] << 8 | m68k_ram[a + 1];
        if ((id & 0x7FFC) != OBJ_SLASH) continue;
        int left = id & 0x8000 ? 0 : (int16_t)(m68k_ram[a + 0x1C] << 8 | m68k_ram[a + 0x1D]);
        if (left < best) best = left < 0 ? 0 : left;
    }
    return best;
}

/* on the way home, and there */
static void mv_homeward(MvGo *g) {
    if (g->stage != 2) return;
    if (g->f == MV_TIME[g->way].home && !mv_land[g->k] && g->way != MV_WARP) mv_land[g->k] = frame_logical;
    if (g->f > MV_TIME[g->way].out) { g->stage = 0; g->k = -1; }
}
static void mv_leave(MvGo *g) {
    for (int i = 0; i < g->n; i++) { g->fig[i].last = g->fig[i].now; g->fig[i].sc = 0.0f; }
    g->stage = 2; g->t0 = frame_logical; g->f = 1; g->lit = 0;
}

/* a frame of whoever acts: n figures of theirs at an enemy (0: none), box: where */
static void mv_step(int n, int box[MV_FIGS][4], int actor) {
    int ability = m68k_ram[0x4146] << 8 | m68k_ram[0x4147];
    /* Eliminat: the game has her flicker into being there, seen one frame in four or five. Else a frame's absence is a
     * flicker (Disrupt), more is that they have left */
    int patience = ability == SKILL_ELIMINAT || ability == SKILL_ELIMINAT2 ? 5 : 1;
    if (ability == SKILL_ILLUSION) n = 0;                     /* (images of her in the middle of the field: the game's own) */
    for (int i = 0; i < 2; i++) {
        MvGo *g = &mv_go[i];
        if (!g->stage) continue;
        g->f = (int)(frame_logical - g->t0) + 1;
        if (frame_logical < g->t0 || g->f > 3000) { g->stage = 0; g->k = -1; }   /* (rewound past it) */
    }
    static uint64_t was;                                      /* (a frame drawn again, under the menu, is not another) */
    mv->quiet = n ? 0 : mv->quiet + (frame_logical != was);
    was = frame_logical;
    int gone = mv->quiet > patience;
    if (n && (mv->stage != 1 || actor != mv->k)) {            /* someone new at an enemy (or there again) */
        if (mv->stage && actor != mv->k) {                    /* the one before is still on the way home: let them */
            if (mv->stage == 1) mv_leave(mv);
            mv = &mv_go[mv == mv_go];
            if (mv->k != actor) mv->stage = 0;
        }
        mv->q0 = mv->stage == 2 && actor == mv->k ? mv->r : 1.0f;     /* (called back on the way home: from there) */
        mv->k = actor; mv->way = mv_way_of(actor); mv->stage = 1;
        mv->t0 = mv->pt0 = frame_logical;
        if (mv_back && frame_logical - mv_back < 8) mv->t0 -= 16;      /* (rewound to them there already) */
        mv->f = (int)(frame_logical - mv->t0) + 1;
        mv->n = mv->pose_n = mv->pose_f = mv->lit = mv->blows = 0;
        mv->next = MV_NONE;
        mv->last_t = frame_logical;
        mv->part = 0.0f;
        mv_land[mv->k] = 0;
    } else if (!n && mv->stage == 1 && gone) mv_leave(mv);    /* done there */
    for (int i = 0; i < 2; i++) mv_homeward(&mv_go[i]);
    if (mv->stage != 1) return;
    int next = mv_next_blow();                                /* (one that misses is gone the frame it would show) */
    if ((next == 0 && mv->next != 0) || (next == MV_NONE && mv->next > 0 && mv->next <= 2)) { mv->blows++; mv->blow_t = frame_logical; }
    mv->next = next;
    /* Rika's images: apart as she comes and as she draws back, into her with the blow */
    float df = (float)(frame_logical - mv->last_t);
    mv->last_t = frame_logical;
    int apart = mv->blows ? mv->next > 3 && mv->next < MV_NONE : mv->f >= 3 && mv->next > 3;
    mv->part = apart ? 1.0f - (1.0f - mv->part) * expf(-df / 2.2f) : mv->part * expf(-df / 2.4f);
    if (!n) return;
    uint8_t slot[MV_FIGS], taken[MV_FIGS] = {0}, as[128];     /* each figure is the one that was there before */
    for (int g = 0; g < n; g++) {
        float cx = (float)(box[g][0] + box[g][2] + 1) / 2.0f, bd = 48.0f;
        int at = -1;
        for (int i = 0; i < mv->n; i++)
            if (!taken[i] && fabsf(mv->fig[i].ax - cx) < bd) { bd = fabsf(mv->fig[i].ax - cx); at = i; }
        if (at < 0) {
            if (mv->n >= MV_FIGS) { slot[g] = 255; continue; }
            at = mv->n++;
            mv->fig[at].ax = floorf(cx);
            mv->fig[at].ay = (float)(box[g][3] + 1);
            mv->fig[at].sc = 0.0f;
            mv->fig[at].first.any = mv->fig[at].now.any = 0;
        }
        slot[g] = (uint8_t)at;
        taken[at] = 1;
        mv->fig[at].seen = frame_logical;
    }
    for (int i = 0; i < 128; i++) as[i] = mv_body[i] && slot[mv_body[i] - 1] != 255 ? (uint8_t)(slot[mv_body[i] - 1] + 1) : 0;
    memcpy(mv_body, as, sizeof mv_body);
    for (int i = 0; i < mv->n; i++) {
        MvFig *f = &mv->fig[i];
        if (!taken[i]) continue;
        uint32_t before = f->now.any ? f->now.sum : 0;
        mv_capture(&f->now, i, (int)f->ax, (int)f->ay);
        if (!f->first.any) f->first = f->now;
        if (i == 0 && f->now.sum != before) { mv->pose_n++; mv->pt0 = frame_logical; }
    }
    mv->pose_f = (int)(frame_logical - mv->pt0);
}
static float mv_since_blow(void) { return mv->blows ? (float)(frame_logical - mv->blow_t) : -1.0f; }
static int mv_away(int k) {                                  /* not to be seen at their place */
    for (int i = 0; i < 2; i++) {
        const MvGo *g = &mv_go[i];
        if (g->k == k && (g->stage == 1 || (g->stage == 2 && g->f < MV_TIME[g->way].home))) return 1;
    }
    return 0;
}

/* one of the party moved within their picture's place: the head by `hd` rows (down), the shoulders by `bd`, the rest
 * by `all`. own says whose each pixel is */
static void mv_shift(uint8_t l[VDP_MAX_H][VDP_MAX_W], uint8_t own[VDP_MAX_H][VDP_MAX_W], int m, int k, int hd, int bd, int all, int w, int h) {
    int x0 = mv_home[k].x0, x1 = mv_home[k].x1, y0 = mv_home[k].y0 - 6, y1 = mv_home[k].y1, hh = y1 - mv_home[k].y0 + 1;
    int neck = mv_home[k].y0 + hh * 42 / 100, waist = mv_home[k].y0 + hh * 78 / 100;
    if (!mv_home[k].ok || (!hd && !bd && !all)) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= w) x1 = w - 1;
    if (y0 < 0) y0 = 0;
    if (y1 >= h) y1 = h - 1;
    for (int y = y0; y <= y1; y++) memcpy(&mv_tmp[y][x0], &l[y][x0], (size_t)(x1 - x0 + 1));
    for (int y = y0; y <= y1; y++) {
        int off = all + (y < neck + all ? hd : y < waist + all ? bd : 0), v = y - off;
        mv_rowoff[k][y] = (int8_t)off;
        for (int x = x0; x <= x1; x++) {
            uint8_t c = v >= y0 && v <= y1 && own[v][x] == k + 1 ? mv_tmp[v][x] : 0;
            if (c) { l[y][x] = c; mv_off[m][y][x] = (int8_t)off; if (!own[y][x]) party_under[y][x] = 1; }
            else if (own[y][x] == k + 1) l[y][x] = 0;
        }
    }
}

/* the picture sorted, the camera about to be set: who is away, and the ones standing (pan_m: the one stood under an
 * enemy) */
static void mv_party(const VdpLine *lines, int pan_m, int panning, int w, int h) {
    memset(mv_own, 0, sizeof mv_own);
    memset(mv_off, 0, sizeof mv_off);
    memset(mv_rowoff, 0, sizeof mv_rowoff);
    memset(mv_fresh, 0, sizeof mv_fresh);
    int bx0[5], bx1[5], by0[5], by1[5], n[5] = {0};
    for (int k = 0; k < 5; k++) { bx0[k] = by0[k] = 1 << 20; bx1[k] = by1[k] = -1; }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if (!layer[L_PARTY][y][x]) continue;
            int k = battleui_tile_member(lines[y].plane_a_tile[x] & 0x7FF);
            if (k < 0 || k > 4) continue;
            mv_own[y][x] = (uint8_t)(k + 1);
            n[k]++;
            if (x < bx0[k]) bx0[k] = x;
            if (x > bx1[k]) bx1[k] = x;
            if (y < by0[k]) by0[k] = y;
            if (y > by1[k]) by1[k] = y;
        }
    for (int k = 0; k < 5; k++) if (mv_home[k].who != battleui_member(k)) mv_home[k].ok = mv_stood[k].any = 0;   /* (someone else now) */
    if (!panning)
        for (int k = 0; k < 5; k++) {
            if (n[k] <= 200) continue;
            mv_home[k].x0 = bx0[k]; mv_home[k].x1 = bx1[k]; mv_home[k].y0 = by0[k]; mv_home[k].y1 = by1[k];
            mv_home[k].ok = 1;
            mv_home[k].who = battleui_member(k);
            if (mv_way_of(k) == MV_HOP) continue;
            MvPose *o = &mv_stood[k];                         /* as they stand there, for when they are not */
            int mx = (bx0[k] + bx1[k] + 1) / 2;
            memset(o->ix, 0, sizeof o->ix);
            o->art.px = NULL;
            for (int y = by0[k]; y <= by1[k]; y++)
                for (int x = bx0[k]; x <= bx1[k]; x++) {
                    int px = x - mx + MV_W / 2, py = y - by1[k] - 1 + MV_FOOT;
                    if (mv_own[y][x] == k + 1 && px >= 0 && px < MV_W && py >= 0) o->ix[py][px] = (uint8_t)((layer[L_PARTY][y][x] & 0x3F) | 0x40);
                }
            mv_measure(o);
            mv_fresh[k] = 1;
            if (st_up[k].g && st_up[k].g->res > 1) {          /* (finer in a mod: that) */
                o->art = *st_up[k].g;
                o->ax = st_up[k].x0 - mx + MV_W / 2;
                o->ay = st_up[k].y0 - by1[k] - 1 + MV_FOOT;
            }
        }
    static const int GIVE[MV_LAND + 1] = {0, 5, 6, 5, 3, 2, 1, 0, -1, -1, 0};      /* landing: rows down */
    for (int k = 0; k < 5; k++) {
        if (mv_away(k)) {                                     /* not in their place too */
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    if (mv_own[y][x] == k + 1) { layer[L_PARTY][y][x] = 0; party_under[y][x] = 0; }
                    if (panning && mv_mown[y][x] == k + 1) mimg[y][x] = 0;
                }
            continue;
        }
        if (k == pan_m) continue;
        int all = 0, hd, bd;
        if (mv_land[k]) {
            uint64_t f = frame_logical - mv_land[k] + 1;
            if (frame_logical < mv_land[k] || f > MV_LAND) mv_land[k] = 0;
            else all = GIVE[f];
        }
        float ph = t * 6.2831853f / 2.7f + (float)k * 1.9f;   /* breath: the shoulders sink a row, the head after them */
        bd = sinf(ph) > 0.25f;
        hd = sinf(ph - 0.45f) > 0.25f;
        mv_shift(layer[L_PARTY], mv_own, 0, k, hd, bd, all, w, h);
        if (panning) mv_shift(mimg, mv_mown, 1, k, hd, bd, all, w, h);
    }
}

/* a mod's own colours (own: plane A's, spritemod_own_take's; NULL: it has none) kept with the pictures mv_party took */
static void mv_dye(const uint32_t *own) {
    for (int k = 0; k < 5; k++) {
        if (!mv_fresh[k]) continue;
        mv_dyes[k] = own != NULL;
        if (!own) continue;
        int mx = (mv_home[k].x0 + mv_home[k].x1 + 1) / 2;
        memset(mv_dyed[k], 0, sizeof mv_dyed[k]);
        for (int y = mv_home[k].y0; y <= mv_home[k].y1; y++)
            for (int x = mv_home[k].x0; x <= mv_home[k].x1; x++) {
                int px = x - mx + MV_W / 2, py = y - mv_home[k].y1 - 1 + MV_FOOT;
                if (mv_own[y][x] == k + 1 && px >= 0 && px < MV_W && py >= 0) mv_dyed[k][py][px] = own[(size_t)y * VDP_MAX_W + (size_t)x];
            }
    }
}

/* With Scale2x (depth_set_filter) a figure goes through the filter as the layers do. A drawing is held for several
 * frames, and seen in several places at once: the last few are kept */
#define MV_KEPT 16
static struct { uint8_t *px; uint32_t sum, used; int f; } mv_kept[MV_KEPT];
static int mv_f = 1;                     /* pixels of an enlarged picture to one of the game's; 1: the game's own */
static const uint8_t *mv_enlarged(const MvPose *o) {
    static uint32_t now;
    uint32_t sum = o->sum;
    const uint8_t *from = &o->ix[0][0];
    if (o->art.px) {                                          /* (a mod's, at the game's size: its own numbers) */
        static uint8_t raw[MV_H][MV_W];
        memset(raw, 0, sizeof raw);
        for (int y = 0; y < o->art.h; y++)
            for (int x = 0; x < o->art.w; x++)
                if (o->ax + x >= 0 && o->ax + x < MV_W && o->ay + y >= 0 && o->ay + y < MV_H) raw[o->ay + y][o->ax + x] = o->art.px[y * o->art.w + x];
        from = &raw[0][0];
        sum = (sum ^ (uint32_t)((uintptr_t)o->art.px >> 4)) * 16777619u ^ spritemod_generation();
    }
    int at = 0, x0 = o->x0 > 0 ? o->x0 - 1 : 0, y0 = o->y0 > 0 ? o->y0 - 1 : 0;
    int x1 = o->x1 < MV_W - 1 ? o->x1 + 1 : MV_W - 1, y1 = o->y1 < MV_H - 1 ? o->y1 + 1 : MV_H - 1;
    if (!o->any) return NULL;
    now++;
    for (int i = 0; i < MV_KEPT; i++) {
        if (mv_kept[i].px && mv_kept[i].f == mv_f && mv_kept[i].sum == sum) { mv_kept[i].used = now; return mv_kept[i].px; }
        if (mv_kept[i].used < mv_kept[at].used) at = i;
    }
    if (!mv_kept[at].px && !(mv_kept[at].px = malloc((size_t)(MV_W * MAX_SCALE) * (MV_H * MAX_SCALE)))) return NULL;
    mv_kept[at].sum = sum; mv_kept[at].f = mv_f; mv_kept[at].used = now;
    scalex_upscale8(from + y0 * MV_W + x0, MV_W, x1 - x0 + 1, y1 - y0 + 1,
                    mv_kept[at].px + (size_t)(y0 * mv_f) * (size_t)(MV_W * mv_f) + (size_t)(x0 * mv_f), MV_W * mv_f, mv_f);
    return mv_kept[at].px;
}

/* What is drawn of the figures this frame, in order: pictures, shadows on the ground, Rune's light. A row of the
 * output at a time, on several cores (par.h) */
enum { MV_PIC, MV_SHADOW, MV_LIGHT };
typedef struct {
    int kind;
    const uint8_t *px;                   /* the picture, f pixels to one of the game's */
    const uint32_t *own;                 /* a mod's own colours in it, at the game's size; NULL: none */
    const uint32_t *lut;                 /* a mod's picture: the colour of each of its numbers; NULL: the game's */
    int ox, oy, pw, ph;                  /* where px starts in the pose's picture and its size, its own pixels */
    int f, x0, x1, y0, y1, mid;          /* its box, game pixels; the column that is at X */
    float X, Y, sc;                      /* its feet, output pixels; output pixels to one of the game's */
    float lean, sx, sy;                  /* pixels of its own to the right at a man's height; stretched */
    float cut;                           /* Rune's way: 0 whole .. 1 gone */
    int alpha, white;                    /* of 256; ... toward the light's colour */
    int air, under;                      /* off the ground, without the shadow in its drawing; under the game's slash */
    int feet;                            /* Zio's stage: how far down it stands in the fog, or -1 */
    float rx, ry, a;                     /* a shadow's half width and height, the light's; how strong */
    int ya, yb;                          /* the rows it is on */
    float up;                            /* how far off the ground, output pixels */
} MvItem;
#define MV_ITEMS 64
static MvItem mv_item[MV_ITEMS];
static int mv_items;
typedef struct { const Rows *r; int ya, dark[64]; } MvCtx;
static const int MV_GLOW[3] = {188, 236, 255};               /* Rune's light */

static MvItem *mv_put(const MvPose *o, float X, float Y, float sc, int alpha) {
    static MvItem none;
    MvItem *m = mv_items < MV_ITEMS ? &mv_item[mv_items++] : &none;
    memset(m, 0, sizeof *m);
    m->kind = MV_PIC;
    m->f = 1;
    m->X = X; m->Y = Y; m->sc = sc; m->sx = m->sy = 1.0f;
    m->alpha = alpha > 256 ? 256 : alpha;
    m->mid = MV_W / 2;
    m->feet = -1;
    m->air = sh_want;
    if (o) {
        const uint8_t *big = mv_f > 1 && !(o->art.px && o->art.res > 1) ? mv_enlarged(o) : NULL;
        m->px = big ? big : &o->ix[0][0];
        if (big) m->f = mv_f;
        if (o->art.px) {
            m->lut = fig_lut(&o->art);
            if (!big) {                     /* (finer than the game's: as the mod has it) */
                m->px = o->art.px;
                m->f = o->art.res;
                m->ox = o->ax * m->f; m->oy = o->ay * m->f;
                m->pw = o->art.w * m->f; m->ph = o->art.h * m->f;
            }
        }
        if (!m->pw) { m->pw = MV_W * m->f; m->ph = MV_H * m->f; }
        m->x0 = o->x0; m->x1 = o->x1; m->y0 = o->y0; m->y1 = o->y1;
        if (o->art.px && o->art.res > 1) {                    /* (its edge may be a part of a game pixel further out) */
            m->x0 -= m->x0 > 0; m->x1 += m->x1 < MV_W - 1; m->y0 -= m->y0 > 0; m->y1 += m->y1 < MV_H - 1;
        }
        if (!o->any) m->alpha = 0;
    }
    return m;
}
/* ... member k as they stand at their place */
static MvItem *mv_put_stood(int k, float X, float Y, float sc, int alpha) {
    MvItem *m = mv_put(&mv_stood[k], X, Y, sc, alpha);
    if (mv_dyes[k]) m->own = &mv_dyed[k][0][0];
    m->air = 0;
    return m;
}
/* ... coming apart (0 whole .. 1 gone), about its own middle */
static void mv_cut(MvItem *m, const MvPose *o, float cut) {
    if (cut <= 0.0f) return;
    m->cut = cut;
    m->X += (float)(o->mid - MV_W / 2) * m->sc * m->sx;
    m->mid = o->mid;
}
static void mv_shadow(float X, float Y, float rx, float ry, float a) {
    MvItem *m = mv_put(NULL, X, Y, 1.0f, 256);
    m->kind = MV_SHADOW; m->rx = rx; m->ry = ry; m->a = a;
}
/* with soft shadows: the one under someone who stands at (x, y), view pixels, sc their size */
static void mv_stand(float x, float y, float sc, float S, float a) {
    if (sh_want && a > 0.02f) mv_shadow(x * S, (y - 2.0f * sc) * S, 21.0f * sc * S, 4.6f * sc * S, 0.58f * a);
}
static void mv_light(float X, float Y, float rx, float tall, float a) {
    MvItem *m = mv_put(NULL, X, Y, 1.0f, 256);
    m->kind = MV_LIGHT; m->rx = rx; m->ry = tall; m->a = a;
}

/* the number at column i, row j of the pose's picture, its own pixels; 0: nothing there */
static inline int mv_number(const MvItem *m, int i, int j) {
    i -= m->ox; j -= m->oy;
    return i < 0 || j < 0 || i >= m->pw || j >= m->ph ? 0 : m->px[(size_t)j * (size_t)m->pw + (size_t)i];
}
static inline uint32_t mv_mix(uint32_t a, uint32_t b, uint32_t k) {   /* a, k of 256 toward b */
    uint32_t rb = (((a & 0xFF00FF) * (256 - k) + (b & 0xFF00FF) * k) >> 8) & 0xFF00FF;
    uint32_t g = (((a & 0xFF00) * (256 - k) + (b & 0xFF00) * k) >> 8) & 0xFF00;
    return 0xFF000000u | rb | g;
}

static void mv_pic_row(const MvItem *m, const MvCtx *q, uint32_t *d, const uint8_t *fr, int Y) {
    const Rows *R = q->r;
    float r = (m->Y - (float)Y - 0.5f) / (m->sc * m->sy);     /* game pixels up from its ground */
    int rr = (int)floorf(r), j = MV_FOOT * m->f - 1 - (int)floorf(r * (float)m->f), al = m->alpha;
    if (j < m->y0 * m->f || j >= (m->y1 + 1) * m->f || al <= 0) return;
    float off = roundf(m->lean * (float)rr / 50.0f) * m->sc * m->sx, wide = m->sc * m->sx;
    if (m->cut > 0.0f) {                                      /* in slices: drawn out to the one side and the other */
        float u = (float)((uint32_t)(rr + 64) * 2654435761u >> 24) / 255.0f;
        if (u * 0.75f + 0.25f < m->cut) return;               /* (this one gone already) */
        off += (rr >> 1 & 1 ? 1.0f : -1.0f) * m->cut * m->cut * (12.0f + 30.0f * u) * m->sc;
        wide *= 1.0f + 1.4f * m->cut;
    }
    float X0 = m->X + off;                                    /* the picture's column `mid` is there */
    int xa = (int)ceilf(X0 + (float)(m->x0 - m->mid) * wide - 0.5f), xb = (int)ceilf(X0 + (float)(m->x1 + 1 - m->mid) * wide - 0.5f);
    if (xa < 0) xa = 0;
    if (xb > R->ow) xb = R->ow;
    if (xa >= xb) return;
    if (j < m->oy || j >= m->oy + m->ph) return;
    const uint8_t *px = m->px + (size_t)(j - m->oy) * (size_t)m->pw;
    int32_t u = (int32_t)((((float)xa + 0.5f - X0) / wide + (float)m->mid) * (float)m->f * 65536.0f);
    int32_t du = (int32_t)((float)m->f / wide * 65536.0f), most = m->pw;
    const uint32_t *own = m->own ? m->own + (size_t)(j / m->f) * MV_W : NULL;
    const uint8_t *act = m->under && row_en[Y] >= 0 ? R->L[L_ACTION] + (size_t)R->re[Y] * (size_t)R->ls : NULL;
    uint32_t glow = 0xFF000000u | (uint32_t)MV_GLOW[0] << 16 | (uint32_t)MV_GLOW[1] << 8 | (uint32_t)MV_GLOW[2];
    int thin = m->air && rr < 5;
    for (int X = xa; X < xb; X++, u += du) {
        int i = (u >> 16) - m->ox, c;
        if (i < 0 || i >= most || !(c = px[i]) || (fr[X] >= WX_FRONT_PARTY && fr[X] <= WX_FRONT_UI)) continue;
        if (act && col_en[X] >= 0 && act[R->ce[X]]) continue;
        uint32_t p;
        if (m->lut) {
            p = m->lut[c];
            if (thin && (p >> 16 & 255) + (p >> 8 & 255) + (p & 255) < 90) continue;
        } else {
            c &= 0x3F;
            if (thin && q->dark[c]) continue;
            p = own ? own_or(own, 0, i / m->f, (uint8_t)c, R->tpal) : R->tpal[c];
        }
        if (m->white) p = mv_mix(p, glow, (uint32_t)m->white);
        if (m->feet >= 0) p = zf_over(p, X, Y, m->feet);
        d[X] = al < 256 ? mv_mix(d[X], p, (uint32_t)al) : p;
    }
}
static void mv_rows(void *ctx, int y0, int y1) {
    const MvCtx *q = ctx;
    int ow = q->r->ow;
    for (int Y = q->ya + y0; Y < q->ya + y1; Y++) {
        uint32_t *d = q->r->out + (size_t)Y * (size_t)q->r->out_stride;
        const uint8_t *fr = front[Y];
        for (int pass = 0; pass < 2; pass++) for (int i = 0; i < mv_items; i++) {     /* (the shadows under all of them) */
            const MvItem *m = &mv_item[i];
            if (Y < m->ya || Y >= m->yb || (m->kind == MV_SHADOW) == pass) continue;
            if (m->kind == MV_PIC) { mv_pic_row(m, q, d, fr, Y); continue; }
            float reach = m->kind == MV_LIGHT ? m->rx * 6.0f : m->rx;
            int xa = (int)(m->X - reach), xb = (int)(m->X + reach) + 1;
            if (xa < 0) xa = 0;
            if (xb > ow) xb = ow;
            if (m->kind == MV_SHADOW) {
                float v = ((float)Y - m->Y) / m->ry;
                for (int X = xa; X < xb; X++) {
                    float u = ((float)X - m->X) / m->rx, k = 1.0f - u * u - v * v;
                    if (k <= 0.0f || (fr[X] >= WX_FRONT_PARTY && fr[X] <= WX_FRONT_UI)) continue;
                    d[X] = mv_mix(d[X], 0xFF000000u, (uint32_t)(256.0f * m->a * (sh_want ? k * k * (3.0f - 2.0f * k) : fminf(1.0f, k * 2.5f))));
                }
                continue;
            }
            float up = (m->Y - (float)Y) / m->ry;             /* the light: a line of it, and what it throws around */
            float b = up < 0.0f ? fmaxf(0.0f, 1.0f + up * 9.0f) : up > 0.8f ? fmaxf(0.0f, 1.0f - (up - 0.8f) * 4.0f) : 1.0f;
            b *= m->a;
            if (b <= 0.004f) continue;
            for (int X = xa; X < xb; X++) {
                if (fr[X] >= WX_FRONT_PARTY && fr[X] <= WX_FRONT_UI) continue;
                float u = ((float)X + 0.5f - m->X) / m->rx, k = fmaxf(0.0f, 1.0f - u * u), k2 = 1.0f - u * u / 36.0f;
                float s = b * (k * k + 0.22f * k2 * k2);
                int cr = (int)(d[X] >> 16 & 255) + (int)((float)MV_GLOW[0] * s), cg = (int)(d[X] >> 8 & 255) + (int)((float)MV_GLOW[1] * s);
                int cb = (int)(d[X] & 255) + (int)((float)MV_GLOW[2] * s);
                d[X] = 0xFF000000u | (uint32_t)(cr > 255 ? 255 : cr) << 16 | (uint32_t)(cg > 255 ? 255 : cg) << 8 | (uint32_t)(cb > 255 ? 255 : cb);
            }
        }
    }
}

/* the two ends of figure i's way: its feet at the enemy and at its place, and its size at each (view pixels), and its
 * own picture's feet and size there */
typedef struct { float ex, ey, se, hx, hy, sh, px, py, ps; } MvEnds;
static void mv_ends(int i, float s_en, float s_pa, MvEnds *e) {
    const MvFig *g = &mv->fig[i];
    int ok = mv_home[mv->k].ok;
    float cx = ok ? (float)(mv_home[mv->k].x0 + mv_home[mv->k].x1 + 1) / 2.0f : g->ax, top = ok ? (float)mv_home[mv->k].y0 : 122.0f;
    depth_to_screen(0, g->ax, g->ay, &e->ex, &e->ey);
    depth_to_screen(1, cx, top + (float)(MV_FOOT - g->first.y0) * MV_HOME_K, &e->hx, &e->hy);
    e->se = s_en * cl_z;
    e->sh = s_pa * cl_z * MV_HOME_K;
    if (!ok) { e->px = e->hx; e->py = e->hy; e->ps = 0.0f; return; }
    depth_to_screen(1, (float)((mv_home[mv->k].x0 + mv_home[mv->k].x1 + 1) / 2), (float)(mv_home[mv->k].y1 + 1), &e->px, &e->py);
    e->ps = s_pa * cl_z;
}

/* at the enemy: back a little, then into the blow (c: frames in this drawing; `strikes`: it is not the first) */
static void mv_stance(int strikes, float c, float se, float *x, float *lean, float *sx, float *sy) {
    if (!strikes) {
        *lean = 3.0f * mv_smooth(c / 5.0f);
        *x += 2.0f * se * mv_smooth(c / 5.0f);
    } else {
        float g = (1.0f - expf(-(c + 1.0f) / 1.2f)) * expf(-c / 11.0f);
        *lean = -4.5f * g;
        *x -= 6.0f * se * g;
        *sy = 1.0f - 0.05f * g;
        *sx = 1.0f + 0.05f * g;
    }
}

/* most of them: a leap there, a hop home */
static void mv_hop(int i, const MvEnds *e, float S) {
    MvFig *g = &mv->fig[i];
    const MvPose *o = mv->stage == 1 ? &g->now : &g->last;
    int in = MV_TIME[MV_HOP].in, out = MV_TIME[MV_HOP].out, flying = 0;
    float x = e->ex, y = e->ey, sc = e->se, lean = 0.0f, sx = 1.0f, sy = 1.0f, up = 0.0f;
    if (mv->stage == 1 && mv->f <= in) {                        /* the leap there: quick off the ground */
        float p = (float)mv->f / (float)in, r = mv->q0 * (1.0f - p) * (1.0f - p);
        x = e->ex + (e->hx - e->ex) * r; y = e->ey + (e->hy - e->ey) * r; sc = e->se + (e->sh - e->se) * r;
        up = 4.0f * p * (1.0f - p) * 20.0f;
        lean = -5.0f * sinf(3.14159f * p);
        sy = p < 0.25f ? 0.92f : 1.0f + 0.09f * sinf(3.14159f * p);
        flying = 1;
        mv->r = r;
    } else if (mv->stage == 1) {
        mv_stance(mv->pose_n > 1, mv->pose_n > 1 ? (float)mv->pose_f : (float)(mv->f - in), e->se, &x, &lean, &sx, &sy);
        if (mv->pose_n <= 1) sy = 1.0f - 0.10f * expf(-(float)(mv->f - in) / 2.0f);
        mv->r = 0.0f;
    } else {                                                  /* home: a crouch, up and back, down */
        float p = (float)mv->f / (float)out, q = p < 0.12f ? 0.0f : (p - 0.12f) / 0.88f;
        float r = mv_smooth(q) * 0.5f + q * q * 0.5f;         /* up first, then back */
        x = e->ex + (e->hx - e->ex) * r; y = e->ey + (e->hy - e->ey) * r; sc = e->se + (e->sh - e->se) * r;
        up = 4.0f * q * (1.0f - q) * 40.0f;
        lean = p < 0.12f ? -2.0f : 5.0f * sinf(3.14159f * q);
        sy = p < 0.12f ? 0.88f : 1.0f + 0.07f * sinf(3.14159f * q);
        if (q > 0.3f && g->first.any) o = &g->first;          /* gathered up, in the air */
        flying = 1;
        mv->r = r;
    }
    MvItem *m;
    if (!flying) mv_stand(x, y, sc, S, 1.0f);
    if (flying) {
        mv_shadow(x * S, y * S, 14.0f * sc * S * (1.0f - up / 160.0f), 3.6f * sc * S, 0.5f * (1.0f - up / 110.0f));
        if (mv->f > 1 && g->sc > 0.0f) {                       /* where it was, faintly */
            m = mv_put(o, g->sx, g->sy, g->sc, 90);
            m->up = g->su;
            m->lean = lean; m->sx = sx; m->sy = sy; m->air = up > 1.5f || sh_want; m->under = mv->stage == 1;
        }
    } else if (mv->pose_n > 1 && mv->pose_f < 4) {
        m = mv_put(o, (x + 7.0f * e->se) * S, y * S, sc * S, 90);
        m->lean = lean * 0.4f; m->sx = sx; m->sy = sy; m->under = 1;
    }
    m = mv_put(o, x * S, (y - up) * S, sc * S, 256);
    m->up = up * S;
    m->lean = lean; m->sx = sx; m->sy = sy; m->air = up > 1.5f || sh_want; m->under = mv->stage == 1;
    if (!flying && zf_on) m->feet = (int)g->ay;
    g->sx = x * S; g->sy = (y - up) * S; g->sc = sc * S; g->su = up * S;
}

/* Rika */
static void mv_dash(int i, const MvEnds *e, float S) {
    static const int TRAIL[4] = {150, 108, 70, 38};
    MvFig *g = &mv->fig[i];
    int in = MV_TIME[MV_DASH].in, home = MV_TIME[MV_DASH].home;
    MvItem *m;
#define MV_AT(r) (e->ex + (e->hx - e->ex) * (r)) * S, (e->ey + (e->hy - e->ey) * (r)) * S, (e->se + (e->sh - e->se) * (r)) * S
    if (mv->stage == 1) {
        float p = fminf(1.0f, (float)mv->f / (float)in), r = mv->q0 * (1.0f - p);
        if (i == 0 && mv->q0 >= 1.0f && mv->f < 9 && e->ps > 0.0f && mv_stood[mv->k].any) {   /* still seen where she stood */
            m = mv_put_stood(mv->k, e->px * S, e->py * S, e->ps * S, 170 * (9 - mv->f) / 9);
            m->white = 24;
        }
        for (int j = 4; j >= 1; j--) {                        /* behind her, the way she came */
            float rj = mv->q0 * (1.0f - (float)mv->f / (float)in) + 0.13f * (float)j;
            if (rj <= 0.02f || rj >= mv->q0) continue;
            m = mv_put(&g->first, MV_AT(rj), TRAIL[j - 1]);
            m->lean = -6.0f; m->sy = 0.96f; m->under = 1;
        }
        float x = e->ex + (e->hx - e->ex) * r, y = e->ey + (e->hy - e->ey) * r, sc = e->se + (e->sh - e->se) * r;
        float lean = 0.0f, sx = 1.0f, sy = 1.0f, up = p < 1.0f ? 4.0f * p * (1.0f - p) * 5.0f : 0.0f;
        float since = mv_since_blow();
        int back = since < 0.0f || (mv->next > 0 && mv->next < MV_NONE);     /* drawing back: a blow to come */
        if (p < 1.0f) { lean = -8.0f * sinf(3.14159f * p); sy = 0.95f; }
        else {
            mv_stance(!back, !back ? since : mv->blows ? 14.0f - (float)mv->next : (float)(mv->f - in), e->se, &x, &lean, &sx, &sy);
        }
        mv_stand(x, y, sc, S, p < 1.0f ? 0.8f : 1.0f);
        if (mv->n == 1 && mv->part > 0.03f) {                   /* herself, several times over */
            /* a long wait with no blow of the weapon to come (Eliminat): they sway, in and out */
            float sway = !mv->blows && mv->next == MV_NONE && mv->f > 16 ? 1.0f - 0.24f * sinf((float)(mv->f - 16) * 0.17f) : 1.0f;
            for (int j = 3; j >= 0; j--) {
                static const float DX[4] = {-19.0f, 19.0f, -37.0f, 37.0f};
                static const int A[4] = {168, 168, 96, 96};
                float far = j > 1 ? 1.0f : 0.5f, dim = ((mv->f + j) >> 1 & 1) ? 0.72f : 1.0f;     /* (they waver) */
                mv_stand(x + DX[j] * sway * mv->part * sc, y - 5.0f * far * mv->part * sc, sc * (1.0f - 0.05f * far * mv->part), S, (float)A[j] / 256.0f * dim * fminf(1.0f, mv->part * 1.6f));
                m = mv_put(&g->now, (x + DX[j] * sway * mv->part * sc) * S, (y - up - 5.0f * far * mv->part * sc) * S, sc * (1.0f - 0.05f * far * mv->part) * S,
                           (int)((float)A[j] * dim * fminf(1.0f, mv->part * 1.6f)));
                m->lean = lean; m->sx = sx; m->sy = sy; m->under = 1; m->air = up > 1.5f || sh_want; m->up = up * S;
                if (zf_on && p >= 1.0f) m->feet = (int)g->ay;
            }
        }
        if (p >= 1.0f && !back && since < 4.0f) {
            m = mv_put(&g->now, (x + 7.0f * sc) * S, y * S, sc * S, 90);
            m->lean = lean * 0.4f; m->sx = sx; m->sy = sy; m->under = 1;
        }
        m = mv_put(&g->now, x * S, (y - up) * S, sc * S, mv->n > 1 && ((mv->f + 2 * i) >> 1 & 1) ? 200 : 256);   /* (one of several: they waver) */
        m->lean = lean; m->sx = sx; m->sy = sy; m->under = 1; m->air = up > 1.5f || sh_want; m->up = up * S;
        if (zf_on && p >= 1.0f) m->feet = (int)g->ay;
        mv->r = r;
        return;
    }
    float p = (float)mv->f / (float)home;                      /* home: straight back, the images after her */
    for (int j = 4; j >= 0; j--) {
        float q = p - 0.13f * (float)j, r = mv_smooth(q);
        if (q <= 0.0f || (j ? q >= 1.0f : p >= 1.0f)) continue;
        float hop = 4.0f * q * (1.0f - q) * 9.0f;
        if (!j) mv_shadow((e->ex + (e->hx - e->ex) * r) * S, (e->ey + (e->hy - e->ey) * r) * S, 14.0f * (e->se + (e->sh - e->se) * r) * S, 3.4f * (e->se + (e->sh - e->se) * r) * S, 0.42f);
        m = mv_put(&g->last, MV_AT(r), j ? TRAIL[j - 1] : 256);
        m->Y -= hop * S; m->up = hop * S;
        m->lean = 5.0f * sinf(3.14159f * q); m->sy = 0.96f; m->air = hop > 1.0f || sh_want;
    }
    mv->r = mv_smooth(p);
#undef MV_AT
}

/* Rune */
static void mv_warp(int i, const MvEnds *e, float S) {
    MvFig *g = &mv->fig[i];
    const MvPose *stood = &mv_stood[mv->k];
    int seen = e->ps > 0.0f && stood->any, f = mv->f + (mv->stage == 1 && mv->q0 < 0.5f ? 3 : 0);
    float tall = (float)(MV_FOOT - g->first.y0) * e->se, wide = 2.2f, since = mv_since_blow();
    MvItem *m;
    /* out of the one place in six frames, into the other from the fourth: whole at the ninth, bright a little longer */
    float gone = (float)f / 6.0f, come = 1.0f - (float)(f - 3) / 6.0f;
    float flare_out = f <= 7 ? sinf(3.14159f * (float)f / 8.0f) : 0.0f, flare_in = f >= 3 && f <= 11 ? sinf(3.14159f * (float)(f - 2) / 10.0f) : 0.0f;
    int white_out = (int)(256.0f * fminf(1.0f, gone * 2.2f));
    int white_in = come > 0.0f ? (int)(256.0f * fminf(1.0f, 0.55f + come)) : f < 15 ? 140 * (15 - f) / 6 : 0;
    if (mv->stage == 1) {
        if (i == 0 && seen && gone < 1.0f) {                  /* where he stood */
            m = mv_put_stood(mv->k, e->px * S, e->py * S, e->ps * S, 256);
            mv_cut(m, stood, gone); m->white = white_out;
        }
        if (i == 0 && seen && flare_out > 0.0f)
            mv_light((e->px + (float)(stood->mid - MV_W / 2) * e->ps) * S, e->py * S, wide * e->ps * S, (float)(MV_FOOT - stood->y0) * 1.25f * e->ps * S, 0.75f * flare_out);
        if (mv->blows) { come = 0.0f; white_in = 0; }
        if (come >= 1.0f) return;
        float x = e->ex, lean = 0.0f, sx = 1.0f, sy = 1.0f;
        if (come <= 0.0f) mv_stance(mv->blows > 0, mv->blows ? since : (float)(f - 9), e->se, &x, &lean, &sx, &sy);
        if (mv->blows && since < 4.0f) {
            m = mv_put(&g->now, (x + 7.0f * e->se) * S, e->ey * S, e->se * S, 90);
            m->lean = lean * 0.4f; m->sx = sx; m->sy = sy; m->under = 1;
        }
        mv_stand(x, e->ey, e->se, S, 1.0f - fmaxf(0.0f, come));
        m = mv_put(&g->now, x * S, e->ey * S, e->se * S, 256);
        m->lean = lean; m->sx = sx; m->sy = sy; m->under = 1; m->white = white_in > 256 ? 256 : white_in;
        mv_cut(m, &g->now, come);
        if (zf_on) m->feet = (int)g->ay;
        if (flare_in > 0.0f && !mv->blows) mv_light((e->ex + (float)(g->first.mid - MV_W / 2) * e->se) * S, e->ey * S, wide * e->se * S, tall * 1.2f * S, 0.75f * flare_in);
        mv->r = 0.0f;
        return;
    }
    if (gone < 1.0f) {
        mv_stand(e->ex, e->ey, e->se, S, 1.0f - gone);
        m = mv_put(&g->last, e->ex * S, e->ey * S, e->se * S, 256);
        mv_cut(m, &g->last, gone); m->white = white_out;
        if (zf_on) m->feet = (int)g->ay;
    }
    if (flare_out > 0.0f) mv_light((e->ex + (float)(g->last.mid - MV_W / 2) * e->se) * S, e->ey * S, wide * e->se * S, tall * 1.2f * S, 0.75f * flare_out);
    if (i == 0 && seen && come < 1.0f && f < MV_TIME[MV_WARP].home) {   /* (from then on the game's own picture of him) */
        m = mv_put_stood(mv->k, e->px * S, e->py * S, e->ps * S, 256);
        mv_cut(m, stood, come); m->white = f < 9 ? white_in : 140 * (MV_TIME[MV_WARP].home - f) / 4;
    }
    if (i == 0 && seen && flare_in > 0.0f)
        mv_light((e->px + (float)(stood->mid - MV_W / 2) * e->ps) * S, e->py * S, wide * e->ps * S, (float)(MV_FOOT - stood->y0) * 1.25f * e->ps * S, 0.75f * flare_in);
    mv->r = f < 5 ? 0.0f : 1.0f;
}

/* the one who strikes, in a 3D backdrop's glossy ground (s3_reflect has the enemies): each picture of them turned over
 * at the ground under it */
static MvPose s3_man[MV_FIGS];           /* them, when the game itself draws them (Party moves off): how many, and where */
static int s3_men;
static float s3_man_x[MV_FIGS], s3_man_y[MV_FIGS];
static void s3_mirror_row(const Rows *R, const MvItem *m, const S3Row *place, int Y) {
    if (m->kind != MV_PIC || m->alpha <= 0) return;
    float high = m->sc * m->sy, Y0 = m->Y + m->up, air = m->up * 0.5f / high;
    if (Y < (int)Y0) return;
    uint32_t glow = 0xFF000000u | (uint32_t)MV_GLOW[0] << 16 | (uint32_t)MV_GLOW[1] << 8 | (uint32_t)MV_GLOW[2];
    float d = ((float)Y + 0.5f - Y0) / high, wide = m->sc * m->sx;
    int gd = (int)d, r = (int)floorf((d - air) / S3_FLIP) + 2;            /* (+ 2: over the shadow drawn at the feet) */
    int soft = gd > 12 ? 2 : 1, wob = gd > 8 ? (gd * 5 >> 1 & 3) == 1 ? 1 : (gd * 5 >> 1 & 3) == 3 ? -1 : 0 : 0;
    if (r < 2 || r - soft > MV_FOOT - m->y0) return;
    int a = (int)((float)s3_mirror * (1.0f - d / 110.0f));
    if (a < 24) a = 24;
    a = a * m->alpha >> 8;
    float off = roundf(m->lean * (float)r / 50.0f) * wide;
    if (m->cut > 0.0f) {                                      /* (Rune's slices, as in mv_pic_row) */
        float u = (float)((uint32_t)(r + 64) * 2654435761u >> 24) / 255.0f;
        if (u * 0.75f + 0.25f < m->cut) return;
        off += (r >> 1 & 1 ? 1.0f : -1.0f) * m->cut * m->cut * (12.0f + 30.0f * u) * m->sc;
        wide *= 1.0f + 1.4f * m->cut;
    }
    float X0 = m->X + off;
    int xa = (int)(X0 + (float)(m->x0 - 2 - m->mid) * wide), xb = (int)(X0 + (float)(m->x1 + 3 - m->mid) * wide) + 1;
    if (xa < 0) xa = 0;
    if (xb > R->ow) xb = R->ow;
    uint32_t *dst = R->out + (size_t)Y * (size_t)R->out_stride;
    for (int X = xa; X < xb; X++) {
        int px = (int)floorf(((float)X + 0.5f - X0) / wide) + m->mid + wob, cr = 0, cg = 0, cb = 0, n = 0, c, ground;
        if (front[Y][X] != WX_FRONT_BG || px < 0 || px >= MV_W || !s3_at(place, X, &ground) || !ground) continue;
        for (int t = -soft; t <= soft; t++) {
            int py = MV_FOOT - 1 - r - t;
            if (py < 0 || py >= MV_FOOT - 2 || !(c = mv_number(m, px * m->f + m->f / 2, py * m->f + m->f / 2))) continue;
            uint32_t v = m->lut ? m->lut[c] : m->own ? own_or(m->own + (size_t)py * MV_W, 0, px, (uint8_t)(c & 0x3F), R->tpal) : R->tpal[c & 0x3F];
            if (m->white) v = mv_mix(v, glow, (uint32_t)m->white);
            cr += (int)(v >> 16 & 255); cg += (int)(v >> 8 & 255); cb += (int)(v & 255); n++;
        }
        if (n) dst[X] = s3_glossy(dst[X], (uint32_t)(a * n / (2 * soft + 1)) << 24 | (uint32_t)(cr / n) << 16 | (uint32_t)(cg / n) << 8 | (uint32_t)(cb / n));
    }
}
/* ... all of mv_item, in the rows from the first they are in */
static void s3_mirror_rows(void *ctx, int y0, int y1) {
    const MvCtx *q = ctx;
    for (int Y = q->ya + y0; Y < q->ya + y1; Y++) {
        S3Row place;
        s3_row_at(Y, &place);
        if (place.ground >= 0) for (int i = 0; i < mv_items; i++) s3_mirror_row(q->r, &mv_item[i], &place, Y);
    }
}
static void s3_mirror_items(const Rows *R) {
    static MvCtx q;
    q.r = R; q.ya = R->oh;
    if (!s3 || !s3_mirror || !s3_white) return;
    for (int i = 0; i < mv_items; i++) {
        int y = (int)(mv_item[i].Y + mv_item[i].up);
        if (mv_item[i].kind == MV_PIC && y < q.ya) q.ya = y < 0 ? 0 : y;
    }
    if (q.ya < R->oh) par_rows(s3_mirror_rows, &q, R->oh - q.ya);
}
/* ... those the game itself drew: s the enemies' size in output pixels */
static void s3_mirror_men(const Rows *R, float s) {
    mv_items = 0;
    mv_f = 1;
    for (int i = 0; i < s3_men; i++) {
        float x, y;
        depth_to_screen(0, s3_man_x[i], s3_man_y[i], &x, &y);
        mv_put(&s3_man[i], x * (float)R->scale, y * (float)R->scale, s, 256);
    }
    s3_mirror_items(R);
    mv_items = 0;
}

/* after the layers are together: the figures, at the enemy or on their way */
static void mv_figures(const Rows *r, float s_en, float s_pa) {
    static int was;
    float S = (float)r->scale;
    int oh = r->oh;
    MvGo *acting = mv;
    mv_items = 0;
    mv_f = r->ui_div == 1 ? r->scale : 1;                     /* (Scale2x: the layers enlarged by the scale) */
    if (r->scale != was)                                      /* the picture made larger or smaller: where they were last is no use */
        for (int i = 0; i < 2 * MV_FIGS; i++) mv_go[i / MV_FIGS].fig[i % MV_FIGS].sc = 0.0f;
    was = r->scale;
    for (int one = 1; one >= 0; one--) {                      /* (the one on the way home first: behind) */
        mv = one ? &mv_go[acting == mv_go] : acting;
        if (!mv->stage || mv->k < 0) continue;
        for (int i = 0; i < mv->n; i++) {
            MvEnds e;
            if (!(mv->stage == 1 ? mv->fig[i].now.any : mv->fig[i].last.any)) continue;
            mv_ends(i, s_en, s_pa, &e);
            (mv->way == MV_DASH ? mv_dash : mv->way == MV_WARP ? mv_warp : mv_hop)(i, &e, S);
            int at = mv->f <= 2 ? 1 : mv->f == 5 ? 2 : 0;           /* Rune's sparks, as he goes and as he comes */
            if (mv->way == MV_WARP && at && !(mv->lit & at) && fx_cur > 0.005f) {
                int here = (at == 1) == (mv->stage == 2);          /* at the enemy */
                float cx = here ? mv->fig[i].ax : (float)(mv_home[mv->k].x0 + mv_home[mv->k].x1 + 1) / 2.0f, foot = here ? mv->fig[i].ay : 168.0f;
                for (int j = 0; j < 12; j++)
                    spawn(P_TWINKLE, cx + (frand() - 0.5f) * 26.0f, foot - frand() * 58.0f, (frand() - 0.5f) * 24.0f, -30.0f - frand() * 70.0f,
                          0.25f + frand() * 0.35f, 1.0f + frand() * 1.1f, 150, 215, 255);
                if (i == mv->n - 1) mv->lit |= at;
            }
        }
    }
    mv = acting;
    if (!mv_items) return;
    static MvCtx q;
    int ya = oh, yb = 0;
    for (int i = 0; i < mv_items; i++) {
        MvItem *m = &mv_item[i];
        float a, b;
        if (m->kind == MV_PIC) {
            a = m->Y - (float)(MV_FOOT - m->y0) * m->sc * m->sy; b = m->Y + (float)(m->y1 + 1 - MV_FOOT) * m->sc * m->sy;
        } else if (m->kind == MV_SHADOW) { a = m->Y - m->ry; b = m->Y + m->ry; }
        else { a = m->Y - m->ry * 1.06f; b = m->Y + m->ry * 0.12f; }
        m->ya = (int)floorf(a) - 1; m->yb = (int)ceilf(b) + 1;
        if (m->ya < 0) m->ya = 0;
        if (m->yb > oh) m->yb = oh;
        if (m->ya < ya) ya = m->ya;
        if (m->yb > yb) yb = m->yb;
    }
    if (ya >= yb) return;
    s3_mirror_items(r);                                       /* (in the ground first) */
    q.r = r; q.ya = ya;
    for (int i = 0; i < 64; i++) q.dark[i] = (int)(r->tpal[i] >> 16 & 255) + (int)(r->tpal[i] >> 8 & 255) + (int)(r->tpal[i] & 255) < 90;
    par_rows(mv_rows, &q, yb - ya);
}

int depth_compose(const VdpLine *lines, int w, int h, uint32_t *out, int out_stride, int scale) {
    const float dt = (float)frame_passed / 59.92f;
    cam_valid = 0;
    uint16_t mode = (uint16_t)(m68k_ram[GAME_MODE_INDEX] << 8 | m68k_ram[GAME_MODE_INDEX + 1]);

    float k = 1.0f - expf(-dt / 0.3f);                    /* level changes ease over ~0.3 s */
    const Params *tp = &LEVEL_PARAMS[level];
    ease(&cur.drift_x, tp->drift_x, k);
    ease(&cur.drift_y, tp->drift_y, k);
    ease(&cur.zoom, tp->zoom, k);
    ease(&cur.pan, tp->pan, k);
    ease(&cur.shake, tp->shake, k);

    ease(&fog_cur, FOG_ALPHA[fog_level], k);
    ease(&fx_cur, FX_STRENGTH[fx_level], k);
    static unsigned mods;
    if (mods != spritemod_generation()) { mods = spritemod_generation(); mv_reset(); }   /* (other mods: the pictures kept are gone) */
    if (mode != MODE_BATTLE) {
        strike_k = 0.0f;
        strike_gap = 0;
        mv_reset();
        cl_z = 1.0f;
        intro_state = INTRO_WAIT;                             /* the next battle opens on its enemies */
        intro_t = intro_wait = intro_cast_t = intro_push = 0.0f;
        intro_k = 1.0f;
        intro_cast = 0;
        ramp = t = pan_x = pan_y = zoom_extra = shake_amp = pan_a = step_k = 0.0f;
        memset(own_seen, 0, sizeof own_seen);
        last_popups = 0;
        fog_tint_valid = 0;
        nparts = nhits = 0;
        light_amount = 0.0f;
        light_on = 0;
        memset(light_grid, 0, sizeof light_grid);
        en_forget();
        s3_bg = -1;
        weather_battle_end();
        return 0;
    }
    int wide = vdp_view_x0 < 0;                               /* widescreen: margins to fill */
    int wx = weather_active();                                /* rain, snow, clouds, debris (weather.c) */
    int moves = moves_on && battleui_active();                /* (the modern menus know whose picture is whose) */
    static int moved;
    if (moved && !moves) mv_reset();
    moved = moves;
    /* a vehicle's battle: no party; the art in the party's tiles is the cockpit's dashboard (and the
     * cockpit's own window frames, $196-$19A), which stays put like a window */
    int vehicle = (m68k_ram[VEHICLE_INDEX] << 8 | m68k_ram[VEHICLE_INDEX + 1]) != 0;
    int bg = s3_want && !vehicle && h >= 200 ? s3_bg >= 0 ? s3_bg : weather_battle_bg() : -1;
    const Scene3D *place = bg >= 0 ? scene3d_get(bg) : NULL;  /* (unpacked as the battle comes, before it is seen) */
    if (!wide && !wx && !moves && !sh_want && !place && level == 0 && cur.drift_x < 0.02f && cur.zoom < 0.0005f && fog_cur < 0.005f && fx_cur < 0.005f)
        return 0;                                             /* all eased out */
    if (!noise_ready) make_noise();
    if (scale > MAX_SCALE) scale = MAX_SCALE;
    if (scale < 1) scale = 1;
    ramp = fminf(1.0f, ramp + dt / 0.6f);
    t += dt;

    /* sort the frame into layers */
    static int sx0[128], sy0[128], sx1[128], sy1[128], near_ui[128], hi[128], on_party[128], sline[128];
    int en_lines = 0;                                         /* the palette lines the enemies' picture is drawn in */
    static int ptop_col[VDP_MAX_W];                           /* each column's highest party pixel */
    for (int i = 0; i < 128; i++) { sx0[i] = sy0[i] = 1 << 20; sx1[i] = sy1[i] = -1; hi[i] = on_party[i] = 0; }
    for (int x = 0; x < w; x++) ptop_col[x] = h;
    long act_n = 0, popups = 0;
    double act_x = 0, act_y = 0;
    static int pop_cnt[VDP_MAX_W];
    static long pop_ysum[VDP_MAX_W];
    memset(pop_cnt, 0, sizeof pop_cnt);
    memset(pop_ysum, 0, sizeof pop_ysum);
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        for (int n = 1; n < NLAYERS; n++) memset(layer[n][y], 0, (size_t)w);
        memset(party_under[y], 0, (size_t)w);
        for (int x = 0; x < w; x++) {
            if (!(x & 7) && x + 8 <= w && !get8(l->sprite + x)) {   /* eight with the background alone, or with the window: most are */
                uint64_t in = some8(get8(l->win_in + x)), over = in ? get8(l->window + x) : get8(l->plane_a + x);
                if (in == EACH8 || !(in | over)) {
                    uint64_t under = get8(l->plane_b + x);
                    put8(&layer[L_BG][y][x], pick8(some8(under), under, EACH8 * (uint8_t)(l->backdrop | 0x40)));
                    put8(&layer[L_UI][y][x], over);
                    x += 7;
                    continue;
                }
            }
            uint8_t b = l->plane_b[x], s = l->sprite[x];
            uint8_t a = l->win_in[x] ? l->window[x] : l->plane_a[x];
            uint16_t tile = l->plane_a_tile[x] & 0x7FF;
            layer[L_BG][y][x] = b ? b : (uint8_t)(l->backdrop | 0x40);   /* never transparent */
            if (a) {
                /* (one of the party at low priority: the game draws the one an enemy's technique lands
                 * on that way, for its effect to pass over them. Still the party's, under the action:
                 * with the enemies there were two of them, the other put back in their place) */
                int low_party = !(a & 0x80) && !vehicle && tile >= TILE_PARTY_LO && tile < TILE_PARTY_HI
                                && battleui_tile_member(tile) >= 0;
                if (l->win_in[x]) layer[L_UI][y][x] = a;
                else if (!(a & 0x80) && !low_party) {
                    layer[L_ENEMY][y][x] = a;
                    if (tile < TILE_UI_HI && !(tile >= 0x15E && tile < TILE_PARTY_LO))   /* (not a window's text) */
                        en_lines |= 1 << (a >> 4 & 3);
                }
                else if (vehicle && tile >= TILE_PARTY_LO && tile < TILE_PARTY_HI) layer[L_UI][y][x] = a;
                else if (tile >= TILE_PARTY_LO && tile < TILE_PARTY_HI) {
                    layer[L_PARTY][y][x] = a;
                    party_under[y][x] = low_party ? 1 : l->plane_a_under[x];
                    if (y < ptop_col[x]) ptop_col[x] = y;
                }
                else if (tile >= TILE_PARTY_HI && tile < TILE_UI_HI) {
                    layer[L_ENEMY][y][x] = a;                 /* a damage number */
                    popups++; pop_cnt[x]++; pop_ysum[x] += y;
                }
                else layer[L_UI][y][x] = a;
            }
            if (s) {
                int id = l->sprite_no[x] & 127;
                if (x < sx0[id]) sx0[id] = x;
                if (x > sx1[id]) sx1[id] = x;
                if (y < sy0[id]) sy0[id] = y;
                if (y > sy1[id]) sy1[id] = y;
                if (layer[L_PARTY][y][x]) on_party[id] = 1;
                sline[id] = s >> 4 & 3;
                if (!(s & 0x80)) {
                    layer[L_ACTION][y][x] = s;
                    act_n++; act_x += x; act_y += y;
                } else
                    hi[id] = 1;
            }
        }
    }
    /* the numbers the modern menus took out of the picture (battleui.h): counted as if they were there,
     * so a hit still sparks and shakes */
    for (int i = 0, px, py, pw, ph; battleui_popup(i, &px, &py, &pw, &ph); i++)
        for (int yy = 0; yy < ph; yy++)
            for (int xx = 0; xx < pw; xx++) {
                int vx = px + xx - vdp_view_x0, vy = py + yy;
                if (vx < 0 || vx >= w || vy < 0 || vy >= h) continue;
                popups++; pop_cnt[vx]++; pop_ysum[vx] += vy;
            }
    /* widescreen: battle backgrounds are drawn exactly 320 pixels wide, so
     * where a line's margins are empty, mirror the background into them */
    if (wide) {
        int m = -vdp_view_x0, right0 = m + (w - 2 * m);
        for (int y = 0; y < h; y++) {
            int empty = 0;
            for (int x = 0; x < m; x++) empty += lines[y].plane_b[x] == 0;
            for (int x = right0; x < w; x++) empty += lines[y].plane_b[x] == 0;
            if (empty * 10 < 2 * m * 9) continue;              /* the margins have art: keep it */
            for (int x = 0; x < m; x++) layer[L_BG][y][x] = layer[L_BG][y][2 * m - 1 - x];
            for (int x = right0; x < w; x++) layer[L_BG][y][x] = layer[L_BG][y][2 * right0 - 1 - x];
        }
    }
    /* and a vehicle's dashboard is 320 pixels wide too: mirrored into the margins, it spans the view (its
     * art is mirror-symmetric already). Only the dashboard's own tiles: not a window near the edge */
    if (wide && vehicle) {
        int m = -vdp_view_x0, right0 = m + (w - 2 * m);
        for (int y = 0; y < h; y++) {
            const VdpLine *l = &lines[y];
            for (int x = 0; x < m; x++) {
                int sx = 2 * m - 1 - x, tile = l->plane_a_tile[sx] & 0x7FF;
                if (!layer[L_UI][y][x] && layer[L_UI][y][sx] && tile >= TILE_DASH_LO && tile < TILE_PARTY_HI)
                    layer[L_UI][y][x] = layer[L_UI][y][sx];
            }
            for (int x = right0; x < w; x++) {
                int sx = 2 * right0 - 1 - x, tile = l->plane_a_tile[sx] & 0x7FF;
                if (!layer[L_UI][y][x] && layer[L_UI][y][sx] && tile >= TILE_DASH_LO && tile < TILE_PARTY_HI)
                    layer[L_UI][y][x] = layer[L_UI][y][sx];
            }
        }
    }

    /* The opening: wait for the enemies to be in the picture (the game brings the battle in from white, the
     * enemies sliding up into their places over a few frames), then hold on them, enlarged about their middle
     * until they fill most of the view, and draw back. No one to be seen within a second and a half: the view
     * draws back as it is. */
    float ik = 0.0f;
    if (!intro_on) intro_state = INTRO_DONE;
    /* (the game's own windows have low-priority cells too -- their text, with the Original menus -- which sort
     * with the enemies: out of the close-up, as the windows are, and not taken for an enemy) */
    if (intro_state == INTRO_WAIT || (intro_state == INTRO_RUN && intro_k > 0.4f))
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int tile = lines[y].plane_a_tile[x] & 0x7FF;
                if (layer[L_ENEMY][y][x] && !lines[y].win_in[x] && (tile >= TILE_UI_HI || (tile >= 0x15E && tile < TILE_PARTY_LO)))
                    layer[L_ENEMY][y][x] = 0;
            }
    if (intro_state == INTRO_WAIT || (intro_state == INTRO_RUN && intro_t < 0.30f)) {
        int x0 = w, x1 = -1, y0 = h, y1 = -1;
        long n = 0, lit_n = 0;
        uint8_t seen[64];                                     /* a colour that shows (some bosses come out of the dark) */
        for (int i = 0; i < 64; i++) {
            uint32_t c = vdp_color(i);
            seen[i] = (c >> 16 & 255) >= 56 || (c >> 8 & 255) >= 56 || (c & 255) >= 56;
        }
        /* (above the game's status window, rows 19 on, and not a row filled from side to side: plane A is
         * filled under that window, and that is no enemy) */
        for (int y = 0; y < 148 && y < h; y++) {
            int rx0 = w, rx1 = -1, rn = 0, rl = 0;
            for (int x = 0; x < w; x++)
                if (layer[L_ENEMY][y][x] || layer[L_ACTION][y][x]) {      /* (an enemy's own sprites too) */
                    uint8_t c = layer[L_ENEMY][y][x] ? layer[L_ENEMY][y][x] : layer[L_ACTION][y][x];
                    rn++;
                    rl += seen[c & 0x3F];
                    if (x < rx0) rx0 = x;
                    if (x > rx1) rx1 = x;
                }
            if (!rn || rn * 100 > w * 85) continue;
            n += rn;
            lit_n += rl;
            if (rx0 < x0) x0 = rx0;
            if (rx1 > x1) x1 = rx1;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        int found = n > 300 && lit_n > 150 && x1 - x0 >= 12 && y1 - y0 >= 12;
        /* the anchor is where they stand: the middle of them, at their feet. The close-up enlarges all of the
         * picture about that point (so the ground stays under them) and puts it low in the view, them above it */
        float zoom_to = 1.5f, gx_to = (float)w / 2.0f, gy_to = 119.0f, qy_to = (float)h * 0.72f;
        if (found) {
            float eh = (float)(y1 - y0 + 1);
            zoom_to = fminf((float)w * 0.72f / (float)(x1 - x0 + 1), (float)h * 0.70f / eh);
            zoom_to = zoom_to < 1.3f ? 1.3f : zoom_to > 1.9f ? 1.9f : zoom_to;
            gx_to = (float)(x0 + x1 + 1) / 2.0f;
            gy_to = (float)(y1 + 1);
            qy_to = (float)h * 0.54f + eh * zoom_to * 0.5f;
            qy_to = qy_to < (float)h * 0.62f ? (float)h * 0.62f : qy_to > (float)h * 0.82f ? (float)h * 0.82f : qy_to;
        }
        if (intro_state == INTRO_WAIT) {
            intro_wait += dt;
            intro_zoom = zoom_to; intro_gx = gx_to; intro_gy = gy_to; intro_qy = qy_to;
            if (found) { intro_state = INTRO_RUN; intro_t = 0.0f; }
            else if (intro_wait > 1.5f) { intro_state = INTRO_RUN; intro_t = INTRO_HOLD; }   /* no one to open on
                                                               * (an entrance the game stages in the dark): back */
        } else if (found) {                                   /* with them as they come to their places */
            ease(&intro_zoom, zoom_to, 0.3f);
            ease(&intro_gx, gx_to, 0.4f);
            ease(&intro_gy, gy_to, 0.4f);
            ease(&intro_qy, qy_to, 0.4f);
        }
    }
    if (intro_state == INTRO_RUN) {
        /* Zio at Nurvus: the hold lasts as long as the party is not in the picture (his cast), the view pushing
         * in a little all the while */
        long party_px = 0;
        for (int y = 0; y < h; y += 2)
            for (int x = 0; x < w; x += 2) party_px += layer[L_PARTY][y][x] != 0;
        intro_cast = !vehicle && m68k_ram[EVENT_BATTLE_INDEX] == EVENT_ZIO_NURVUS && party_px < 60
                     && intro_t < INTRO_HOLD && intro_cast_t < INTRO_CAST_MOST;
        if (intro_cast && intro_t + dt >= INTRO_HOLD) {
            intro_cast_t += dt;
            intro_push = fminf(0.12f, intro_push + 0.035f * dt);
        } else if (!(intro_cover && intro_t < INTRO_HOLD && intro_t + dt > INTRO_HOLD - INTRO_SEEN)) {
            intro_t += dt;
        }
        if (intro_t >= INTRO_HOLD + INTRO_BACK) { intro_state = INTRO_DONE; intro_cast = 0; }
    }
    if (intro_state != INTRO_DONE) {
        float u = (intro_t - INTRO_HOLD) / INTRO_BACK;
        u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
        ik = 1.0f - u * u * (3.0f - 2.0f * u);
    }
    intro_k = ik;
    intro_stamp = frame_logical;
    /* the close-up: one camera for the background, the enemies and the party (each layer's own drift apart),
     * the whole picture enlarged about the anchor (a little more at first: it eases off as it holds) and the
     * anchor put at the view's middle, low. Drawing back, the size and the anchor's place go home together, so
     * whatever stands on the ground stays on it. The party is below the picture's foot until then (a little
     * further down than the camera alone has them, where their heads would show); the game's own windows and
     * cursors wait for the view */
    float icreep = intro_state == INTRO_RUN && intro_t < INTRO_HOLD ? 0.05f * (1.0f - intro_t / INTRO_HOLD) : 0.0f;
    float iz = 1.0f + (intro_zoom * (1.0f + icreep + intro_push) - 1.0f) * ik;
    float iqx = intro_gx + ((float)w / 2.0f - intro_gx) * ik, iqy = intro_gy + (intro_qy - intro_gy) * ik;
    float icx = intro_gx - (iqx - (float)w / 2.0f) / iz;                 /* (every column map's centre is w / 2) */
    float icy_bg = intro_gy - (iqy - (float)h * 0.45f) / iz, icy_en = intro_gy - (iqy - (float)h / 2.0f) / iz;
    float idrop = (float)h + 6.0f - (intro_qy + (INTRO_PARTY_TOP - intro_gy) * intro_zoom);
    float icy_pa = intro_gy - (iqy - (float)PARTY_FEET_Y) / iz - (idrop > 0.0f ? idrop : 0.0f) * ik / iz;
    if (ik <= 0.0f) { iz = 1.0f; icx = (float)w / 2.0f; icy_bg = (float)h * 0.45f; icy_en = (float)h / 2.0f; icy_pa = (float)PARTY_FEET_Y; }
    if (ik > 0.4f && !vehicle) {
        memset(layer[L_UI], 0, sizeof layer[L_UI]);
        memset(layer[L_POINTER], 0, sizeof layer[L_POINTER]);
    }
    {   /* the strike: one of the party at an enemy -- the one acting, as low-priority sprites in their own tiles,
         * a figure's size, above where the party stands */
        int actor = m68k_ram[0x4142] << 8 | m68k_ram[0x4143], bx0 = w, bx1 = -1, by0 = h, by1 = -1;
        memset(mv_body, 0, sizeof mv_body);
        if ((strike_on || moves || sh_want || place) && ik <= 0.0f && !vehicle && actor >= 1 && actor <= 5) {
            uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
            for (int id = 0; id < 80; id++) {
                if (sx1[id] < 0 || hi[id]) continue;
                const uint8_t *sp = &vdp.vram[(sat + (uint32_t)id * 8) & 0xFFFF];
                if (battleui_tile_member((sp[4] << 8 | sp[5]) & 0x7FF) != actor - 1) continue;
                mv_body[id] = 1;
                if (sx0[id] < bx0) bx0 = sx0[id];
                if (sx1[id] > bx1) bx1 = sx1[id];
                if (sy0[id] < by0) by0 = sy0[id];
                if (sy1[id] > by1) by1 = sy1[id];
            }
        }
        int there = bx1 >= 0 && bx1 - bx0 >= 12 && by1 - by0 >= 24 && by1 < PARTY_FEET_Y - 20;
        int mirrored = place && place->mirror && !moves;      /* (Party moves off: the game's own figures, in a glossy ground) */
        int box[MV_FIGS][4], n = there && (moves || mirrored) ? mv_sort(sx0, sy0, sx1, sy1, box) : 0;
        sh_man_on = sh_want && !moves && there;               /* (... and the shadow they stand in) */
        for (int y = 0; sh_man_on && y < h; y++)
            for (int x = 0; x < w; x++) sh_man[y][x] = y > by1 - 5 && lines[y].sprite[x] && mv_body[lines[y].sprite_no[x] & 127];
        s3_men = mirrored ? n : 0;
        for (int i = 0; i < s3_men; i++) {
            s3_man_x[i] = (float)((box[i][0] + box[i][2] + 1) / 2);
            s3_man_y[i] = (float)(box[i][3] + 1);
            mv_capture(&s3_man[i], i, (int)s3_man_x[i], (int)s3_man_y[i]);
        }
        if (moves) {
            mv_step(n, box, actor - 1);
            if (n && mv->stage == 1)                           /* their own sprites: out of the picture */
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++)
                        if (layer[L_ACTION][y][x] && mv_body[lines[y].sprite_no[x] & 127]) layer[L_ACTION][y][x] = 0;
            static int log_on = -1;                           /* PSIV_MV_LOG=1: print who is where */
            if (log_on < 0) { const char *v = getenv("PSIV_MV_LOG"); log_on = v && *v == '1'; }
            if (log_on && (there || mv->stage)) {
                printf("mv L%llu actor %d char %d command %04X way %d stage %d f %d drawing %d/%d sum %08X figures %d next %d blows %d part %.2f",
                       (unsigned long long)frame_logical, actor, battleui_member(actor - 1), m68k_ram[0x4146] << 8 | m68k_ram[0x4147], mv->way, mv->stage, mv->f, mv->pose_n, mv->pose_f, mv->fig[0].now.sum, n, mv->next, mv->blows, mv->part);
                for (int i = 0; i < n; i++) printf(" [%d,%d-%d,%d]", box[i][0], box[i][1], box[i][2], box[i][3]);
                printf("\n");
            }
        }
        if (there) {
            float in = 1.0f;                                  /* the view comes in with them */
            int coming = moves && mv->stage == 1 && mv->f <= MV_TIME[mv->way].in;
            if (coming) in = mv->way == MV_WARP ? mv_smooth((float)(mv->f - 2) / 6.0f) : (float)mv->f / (float)MV_TIME[mv->way].in;
            if (coming && mv->f == 1) { strike_ox = strike_gx; strike_oy = strike_gy; strike_oz = strike_z; strike_ok = strike_k; }
            if (strike_k >= 1.0f && bx1 - bx0 > strike_span + 40) strike_k = 0.999f;   /* another of them beside: both */
            if (strike_k < 1.0f || coming) {                            /* cut in: on them as they are now */
                strike_gx = (float)(bx0 + bx1 + 1) / 2.0f;
                strike_gy = (float)(by1 + 1);
                if (strike_gy < 112.0f) strike_gy = 112.0f;   /* (caught mid-leap: the ground under them) */
                strike_span = bx1 - bx0;
                strike_z = fminf(STRIKE_ZOOM, fmaxf(1.0f, (float)w / ((float)strike_span + 56.0f)));
                if (coming && strike_ok > 0.0f) {             /* still close on the one before: over from there */
                    float s = mv_smooth(in);
                    strike_gx = strike_ox + (strike_gx - strike_ox) * s;
                    strike_gy = strike_oy + (strike_gy - strike_oy) * s;
                    strike_z = strike_oz + (strike_z - strike_oz) * s;
                }
            }
            strike_k = in > strike_k ? in : strike_k;
            strike_gap = 0;
        } else if (strike_k > 0.0f && ++strike_gap > (moves ? 1 : 3) && !(moves && mv->stage == 1)) {     /* gone (not a frame's flicker): back */
            strike_k -= dt / (moves ? MV_TIME[mv->way].back : STRIKE_BACK);
            if (strike_k < 0.0f) strike_k = 0.0f;
        }
        if (strike_on && strike_k > 0.0f && ik <= 0.0f) {
            float k = strike_k * strike_k * (3.0f - 2.0f * strike_k);
            float qx = (float)w / 2.0f, qy = (float)h * 0.64f;
            float lo = (float)w - ((float)w - strike_gx) * strike_z, hi_x = strike_gx * strike_z;   /* inside the picture */
            if (qx < lo) qx = lo;
            if (qx > hi_x) qx = hi_x;
            iz = 1.0f + (strike_z - 1.0f) * k;
            iqx = strike_gx + (qx - strike_gx) * k;
            iqy = strike_gy + (qy - strike_gy) * k;
            icx = strike_gx - (iqx - (float)w / 2.0f) / iz;
            icy_bg = strike_gy - (iqy - (float)h * 0.45f) / iz;
            icy_en = strike_gy - (iqy - (float)h / 2.0f) / iz;
            icy_pa = strike_gy - (iqy - (float)PARTY_FEET_Y) / iz;
        }
    }
    int closeup = ik > 0.0f || (strike_on && strike_k > 0.0f);
    cl_z = iz; cl_x = icx; cl_y_en = icy_en; cl_y_pa = icy_pa;

    /* The camera pan: while an enemy attacks someone (or someone casts),
     * the game stands them under the enemy, often over another member. The
     * view turns to face them instead: the one stood there glides from their
     * place to it, everyone else slides the same way as one row, drawn whole
     * from the pictures kept at the menus (battleui.c), so no one overlaps;
     * and back again after. */
    /* With the Camera off, the step instead (PsiLok, 2026-11-19: "have the attacking member step in front of the
     * sitting member, sitting member or party could scoot back (pan south) during the attack"): the one stood
     * there stays where the game put them but a step up, towards the enemies; everyone else a step down, back
     * towards the windows, and in front of them; so the one in whose place they stand is still seen. */
    int pan_m = -1, pan_to = 0;
    battleui_pan(&pan_m, &pan_to);
    int stepping = !battleui_pan_enabled();
    if (stepping) pan_to = 0;
    ease(&pan_a, (float)pan_to, 1.0f - expf(-dt / 0.14f));
    if (pan_m < 0 && fabsf(pan_a) < 0.3f) pan_a = 0.0f;
    ease(&step_k, stepping && pan_m >= 0 ? 1.0f : 0.0f, 1.0f - expf(-dt / 0.07f));
    if (pan_m < 0 && step_k < 0.02f) step_k = 0.0f;
    int panning = pan_m >= 0 || pan_a != 0.0f || step_k > 0.0f;
    int tx0 = 1 << 20, tx1 = -1, mx0 = 1 << 20, mx1 = -1;   /* columns: the one stood there; the others */
    const uint32_t *own_back = NULL;
    st_begin();
    if (panning) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (layer[L_PARTY][y][x]) {
                    if (battleui_tile_member(lines[y].plane_a_tile[x] & 0x7FF) != pan_m) {
                        layer[L_PARTY][y][x] = 0;
                        party_under[y][x] = 0;
                    } else {
                        if (x < tx0) tx0 = x;
                        if (x > tx1) tx1 = x;
                    }
                }
                int px, py, mm = -1;
                vdp_plane_xy(0, x + vdp_view_x0, y, &px, &py);
                mimg[y][x] = battleui_pan_pixel(px, py, &mm);
                mv_mown[y][x] = (uint8_t)(mimg[y][x] ? mm + 1 : 0);
                if (mimg[y][x]) {
                    if (x < mx0) mx0 = x;
                    if (x > mx1) mx1 = x;
                }
            }
        own_back = st_back(mimg, mv_mown, w, h);
    }
    if (moves && ik <= 0.0f && !vehicle) mv_party(lines, pan_m, panning, w, h);
    else memset(mv_rowoff, 0, sizeof mv_rowoff);
    int a_out = (int)lroundf(pan_a * (float)scale);                       /* the others' shift */
    int t_out = pan_m >= 0 ? (int)lroundf((pan_a - (float)pan_to) * (float)scale) : 0;   /* the one stood there */
    int t_dy = (int)lroundf(-STEP_UP * step_k) * scale, a_dy = (int)lroundf(STEP_DOWN * step_k) * scale;   /* the step */

    /* objects: sprites that touch, or all but touch (an enemy's lunge, a
     * claw, a technique's burst), so no picture is ever split between layers.
     * Not across an enemy's own colours, though: a sprite in a palette line the enemies' picture is drawn in
     * joins only others in that line. The game draws a part of an enemy as sprites in the enemy's colours, and
     * a technique's effect in the effects' own line: the effect that lands on someone touches the arms that
     * cast it, and as one object the arms went with it, to the party (Xe-A-Thoul again, PsiLok 2026-11-20) */
    static int parent[128], obj_ui[128], obj_party[128], ox0[128], oy0[128], ox1[128], oy1[128];
    static float obj_w[128];
    for (int i = 0; i < 128; i++) {
        parent[i] = i;
        obj_ui[i] = obj_party[i] = 0;
        obj_w[i] = 0.0f;
        ox0[i] = oy0[i] = 1 << 20;
        ox1[i] = oy1[i] = -1;
    }
    for (int i = 0; i < 128; i++) {
        if (sx1[i] < 0) continue;
        for (int j = i + 1; j < 128; j++)
            if (sx1[j] >= 0 && sx0[i] <= sx1[j] + 5 && sx0[j] <= sx1[i] + 5 && sy0[i] <= sy1[j] + 5 && sy0[j] <= sy1[i] + 5
                && (sline[i] == sline[j] || !((en_lines >> sline[i] | en_lines >> sline[j]) & 1))) {
                int a = sprite_root(parent, i), b = sprite_root(parent, j);
                if (a != b) parent[b] = a;
            }
    }
    /* high-priority sprites: menu cursors stay with their window, the
     * cursor over an enemy moves with the enemies */
    for (int id = 0; id < 128; id++) {
        near_ui[id] = 0;
        if (sx1[id] < 0) continue;
        int r = sprite_root(parent, id);
        if (sx0[id] < ox0[r]) ox0[r] = sx0[id];
        if (sy0[id] < oy0[r]) oy0[r] = sy0[id];
        if (sx1[id] > ox1[r]) ox1[r] = sx1[id];
        if (sy1[id] > oy1[r]) oy1[r] = sy1[id];
        if (on_party[id]) obj_party[r] = 1;
        if (!hi[id]) continue;
        for (int y = sy0[id] - 4; y <= sy1[id] + 4 && !near_ui[id]; y++)
            for (int x = sx0[id] - 4; x <= sx1[id] + 4; x++)
                if (y >= 0 && y < h && x >= 0 && x < w && layer[L_UI][y][x]) { near_ui[id] = 1; break; }
        if (near_ui[id]) obj_ui[r] = 1;
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t s = lines[y].sprite[x];
            if (s & 0x80) layer[obj_ui[sprite_root(parent, lines[y].sprite_no[x] & 127)] ? L_UI : L_POINTER][y][x] = s;
        }
    /* part of an enemy: some enemies cast or strike with a part of their own picture as sprites (a
     * robe's sides lifted with the arms), cut out of plane A and set against what is left of it. Such
     * an object lies along the enemy's picture and not over it (an effect on an enemy is drawn over
     * it): it stays with the enemies whoever stands below, or the enemy comes apart (Xe-A-Thoul's
     * Giwat, with the one it is cast on stood under it and the view turned).
     * And the surest sign of a part of an enemy: its colours. obj_seam and obj_own count the object's pixels
     * that lie against, and on, a pixel of the enemies' picture drawn in the same palette line (ENEMY_ART: low
     * priority, as that picture is; not a damage number) */
#define ENEMY_ART(e, line) ((e) && !((e) & 0x80) && ((e) >> 4 & 3) == (line))
    static int obj_edge[128], obj_over[128], obj_tot[128], obj_seam[128], obj_own[128];
    memset(obj_edge, 0, sizeof obj_edge);
    memset(obj_over, 0, sizeof obj_over);
    memset(obj_tot, 0, sizeof obj_tot);
    memset(obj_seam, 0, sizeof obj_seam);
    memset(obj_own, 0, sizeof obj_own);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t s = layer[L_ACTION][y][x];
            if (!s) continue;
            int r = sprite_root(parent, lines[y].sprite_no[x] & 127), line = s >> 4 & 3;
            obj_tot[r]++;
            if (layer[L_ENEMY][y][x]) {
                obj_over[r]++;
                obj_own[r] += ENEMY_ART(layer[L_ENEMY][y][x], line);
                continue;
            }
            /* beside it: the enemies' picture bare (obj_edge), or in this sprite's colours and not under this
             * object -- bare, or under another's sprite: a technique's effect passing over an enemy hid the
             * seam of the arms he held out, for a frame (obj_seam) */
            static const int nx[4] = {-1, 1, 0, 0}, ny[4] = {0, 0, -1, 1};
            int edge = 0, seam = 0;
            for (int k = 0; k < 4; k++) {
                int xx = x + nx[k], yy = y + ny[k];
                if (xx < 0 || xx >= w || yy < 0 || yy >= h || !layer[L_ENEMY][yy][xx]) continue;
                int bare = !layer[L_ACTION][yy][xx];
                edge |= bare;
                seam |= ENEMY_ART(layer[L_ENEMY][yy][xx], line)
                        && (bare || sprite_root(parent, lines[yy].sprite_no[xx] & 127) != r);
            }
            obj_edge[r] += edge;
            obj_seam[r] += seam;
        }
#undef ENEMY_ART
    /* on the party: over someone's picture, or coming down on them (all the
     * way by the time it reaches the top of their head) */
    int any_near = 0;
    static uint8_t obj_kind[128];                             /* (for the log: how an object was known for an enemy's) */
    memset(obj_kind, 0, sizeof obj_kind);
    for (int i = 0; i < OWN_SEEN; i++)
        if (own_seen[i].ttl > 0) own_seen[i].ttl--;
    for (int r = 0; r < 128; r++) {
        if (closeup) break;                                   /* (a close-up: one camera, no sprite goes over to
                                                               * the party's -- an enemy's own would leave it) */
        if (ox1[r] < 0 || sprite_root(parent, r) != r || obj_ui[r]) continue;
        /* an enemy's own: in its colours, flush against its picture (a part cut out of it, whatever else of the
         * enemy's is drawn with it: the light in Xe-A-Thoul's hands lay over him, and for that the robe's sides
         * he lifts went part of the way to the one stood below, sliding off him as the view turned). Its place
         * is remembered: there, in those colours, it is still the enemy's while the join is hidden */
        if (obj_seam[r] >= 16) {
            int at = -1, old = 0;
            for (int i = 0; i < OWN_SEEN; i++) {
                int ix = (ox1[r] < own_seen[i].x1 ? ox1[r] : own_seen[i].x1) - (ox0[r] > own_seen[i].x0 ? ox0[r] : own_seen[i].x0) + 1;
                int iy = (oy1[r] < own_seen[i].y1 ? oy1[r] : own_seen[i].y1) - (oy0[r] > own_seen[i].y0 ? oy0[r] : own_seen[i].y0) + 1;
                if (own_seen[i].ttl > 0 && ix > 0 && iy > 0
                    && (long)ix * iy * 2 >= (long)(own_seen[i].x1 - own_seen[i].x0 + 1) * (own_seen[i].y1 - own_seen[i].y0 + 1)) { at = i; break; }
                if (own_seen[i].ttl < own_seen[old].ttl) old = i;
            }
            if (at < 0) at = old;                             /* (a new place: in the oldest one's) */
            own_seen[at].x0 = ox0[r]; own_seen[at].y0 = oy0[r]; own_seen[at].x1 = ox1[r]; own_seen[at].y1 = oy1[r];
            own_seen[at].ttl = OWN_TTL;
            obj_kind[r] = 1;
            continue;
        }
        if (en_lines >> sline[r] & 1) {
            long area = (long)(ox1[r] - ox0[r] + 1) * (oy1[r] - oy0[r] + 1);
            for (int i = 0; i < OWN_SEEN && !obj_kind[r]; i++) {
                int ix = (ox1[r] < own_seen[i].x1 ? ox1[r] : own_seen[i].x1) - (ox0[r] > own_seen[i].x0 ? ox0[r] : own_seen[i].x0) + 1;
                int iy = (oy1[r] < own_seen[i].y1 ? oy1[r] : own_seen[i].y1) - (oy0[r] > own_seen[i].y0 ? oy0[r] : own_seen[i].y0) + 1;
                if (own_seen[i].ttl > 0 && ix > 0 && iy > 0 && (long)ix * iy * 2 >= area) {
                    own_seen[i].ttl = OWN_TTL;                /* (its place stays where it was known: one that leaves
                                                               * it, a fist thrown, is let go) */
                    obj_kind[r] = 2;
                }
            }
            if (obj_kind[r]) continue;
        }
        /* ... or, not on the party, in its colours and a good part of it on or against its picture (not a fist
         * on its way to someone, a corner of it still over the arm) */
        if (!obj_party[r] && obj_seam[r] + obj_own[r] >= 16 && (obj_seam[r] + obj_own[r]) * 4 >= obj_tot[r]) {
            obj_kind[r] = 3;
            continue;
        }
        if (obj_edge[r] >= 16 && obj_over[r] * 2 < obj_edge[r]) continue;
        /* ... or lies on it, most of it over the enemy's own picture and none of it on the party (Xe-A-Thoul
         * raising his arms: his shoulders and his robe's upper part drawn as sprites over the rest of him; handed
         * to the party's camera they slid off him, and came out of the fog) */
        if (!obj_party[r] && obj_over[r] >= 16 && obj_over[r] * 2 >= obj_tot[r]) continue;
        int top = h;
        for (int x = ox0[r] < 0 ? 0 : ox0[r]; x <= ox1[r] && x < w; x++)
            if (ptop_col[x] < top) top = ptop_col[x];
        if (top >= h) continue;                               /* no one below it */
        float wgt = obj_party[r] ? 1.0f : (float)(oy1[r] + 1 - (top - 16)) / 16.0f;
        obj_w[r] = wgt < 0.0f ? 0.0f : wgt > 1.0f ? 1.0f : wgt;
        any_near |= obj_w[r] > 0.0f;
    }
    {   /* PSIV_DEPTH_LOG=1: print each frame's objects of low-priority sprites (for sorting them) */
        static int log_on = -1;
        if (log_on < 0) { const char *v = getenv("PSIV_DEPTH_LOG"); log_on = v && *v == '1'; }
        if (log_on) {
            uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
            int elo = 0x7FF, ehi = 0;                         /* the enemies' own tiles in plane A */
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    int tile = lines[y].plane_a_tile[x] & 0x7FF;
                    if (!layer[L_ENEMY][y][x] || (layer[L_ENEMY][y][x] & 0x80) || lines[y].win_in[x]) continue;
                    if (tile < elo) elo = tile;
                    if (tile > ehi) ehi = tile;
                }
            for (int r = 0; r < 128; r++) {
                if (ox1[r] < 0 || sprite_root(parent, r) != r || !obj_tot[r]) continue;
                int tlo = 0x7FF, thi = 0, n = 0, pl = 0;
                for (int id = 0; id < 128; id++) {
                    if (sx1[id] < 0 || sprite_root(parent, id) != r) continue;
                    const uint8_t *sp = &vdp.vram[(sat + (uint32_t)id * 8) & 0xFFFF];
                    int tile = (sp[4] << 8 | sp[5]) & 0x7FF;
                    if (tile < tlo) tlo = tile;
                    if (tile > thi) thi = tile;
                    pl |= 1 << ((sp[4] >> 5) & 3);
                    n++;
                }
                printf("depth L%llu pan %d %.1f obj %d box %d,%d-%d,%d sprites %d tiles %03X-%03X pal %X tot %d over %d edge %d party %d w %.2f seam %d own %d kind %d enemy lines %X tiles %03X-%03X\n",
                       (unsigned long long)frame_logical, pan_m, pan_a, r, ox0[r], oy0[r], ox1[r], oy1[r], n, tlo, thi, pl,
                       obj_tot[r], obj_over[r], obj_edge[r], obj_party[r], obj_w[r], obj_seam[r], obj_own[r], obj_kind[r],
                       en_lines, elo, ehi);
            }
        }
    }

    /* the camera */
    const float two_pi = 6.2831853f;
    float e = ramp * ramp * (3.0f - 2.0f * ramp);
    float dx = cur.drift_x * sinf(two_pi * t / 9.0f);
    float dy = cur.drift_y * sinf(two_pi * t / 6.3f + 1.0f);
    float kc = 1.0f - expf(-dt / 0.35f);
    if (act_n > 40) {                                       /* someone is acting: lean in */
        ease(&pan_x, (float)(act_x / (double)act_n - w / 2.0) * cur.pan, kc);
        ease(&pan_y, (float)(act_y / (double)act_n - h / 2.0) * cur.pan * 0.5f, kc);
        ease(&zoom_extra, cur.zoom, kc);
    } else {
        ease(&pan_x, 0.0f, kc);
        ease(&pan_y, 0.0f, kc);
        ease(&zoom_extra, 0.0f, kc);
    }
    {   /* PSIV_FX_LOG=1: print battle events (for designing effects) */
        static int log_on = -1, last_act;
        if (log_on < 0) { const char *v = getenv("PSIV_FX_LOG"); log_on = v && *v == '1'; }
        int act_on = act_n > 40;
        if (log_on && ((popups > 0) != (last_popups > 0) || act_on != last_act)) {
            uint16_t actor = (uint16_t)(m68k_ram[0x4142] << 8 | m68k_ram[0x4143]);
            uint16_t target = (uint16_t)(m68k_ram[0x4144] << 8 | m68k_ram[0x4145]);
            uint16_t command = (uint16_t)(m68k_ram[0x4146] << 8 | m68k_ram[0x4147]);
            uint16_t routine = (uint16_t)(m68k_ram[0x4100] << 8 | m68k_ram[0x4101]);
            printf("fx t=%.2f L%llu %s%s actor %04X target %04X command %04X routine %04X act %ld at (%.0f,%.0f) popups %ld\n",
                   t, (unsigned long long)frame_logical, act_on != last_act ? (act_on ? "ACT+ " : "ACT- ") : "",
                   (popups > 0) != (last_popups > 0) ? (popups > 0 ? "HIT+ " : "HIT- ") : "",
                   actor, target, command, routine, act_n,
                   act_n ? act_x / (double)act_n : 0.0, act_n ? act_y / (double)act_n : 0.0, popups);
        }
        last_act = act_on;
    }
    if (popups > 0 && last_popups == 0) { shake_amp = cur.shake; shake_t = 0.0f; }
    last_popups = (int)popups;
    shake_t += dt;
    float sh = shake_amp * expf(-shake_t / 0.12f);
    float cam_x = (dx + pan_x + sh * sinf(shake_t * two_pi * 17.0f)) * e;
    float cam_y = (dy + pan_y + sh * 0.5f * cosf(shake_t * two_pi * 13.0f)) * e;
    float zoom = 1.0f + zoom_extra * e;
    /* the pan turns the view too: it swings round the one stood under the
     * enemy, so beyond them the enemies drift a little the other way and the
     * background further (the party's own camera is cam_x) */
    float cam_en = cam_x + ORBIT_ENEMY * pan_a / F_ENEMY;
    float cam_bg = cam_x + ORBIT_BG * pan_a / F_BG;
    float cam_fog = cam_x + ORBIT_FOG * pan_a / F_FOG;
    cam_valid = 1;
    cam_last_x = cam_x; cam_last_y = cam_y; cam_last_zoom = zoom; cam_last_en = cam_en;
    cam_last_w = (float)w; cam_last_h = (float)h;

    uint32_t pal[128];
    for (int i = 0; i < 64; i++) pal[i] = pal[i + 64] = vdp_color(i);

    /* effects: light from the action sprites, hits, particles */
    int fx_on = fx_cur > 0.005f;
    if (fx_on) {
        fx_build_light(pal, w, h, fx_cur);
        fx_hits(pop_cnt, pop_ysum, w, fx_cur);
        fx_spawn_from_light(w, h, pal, dt, fx_cur);
        fx_update(dt);
    } else {
        light_on = 0;
    }
    int lit = fx_on && light_on;

    /* source coordinate for every output column and row, per layer */
    int ow = w * scale, oh = h * scale;
    int fine = fine_want && scale >= 2 && fine_ready() ? scale : 0;   /* Scale2x: the layers enlarged this much */
    if (fine) {
        build_map_fine(colf_bg, col_bg, ow, scale, fine, w, w / 2.0f, F_BG, zoom, cam_bg, 1, iz, icx);
        build_map_fine(rowf_bg, row_bg, oh, scale, fine, h, h * 0.45f, F_BG, zoom, cam_y, 1, iz, icy_bg);
        build_map_fine(colf_en, col_en, ow, scale, fine, w, w / 2.0f, F_ENEMY, zoom, cam_en, 0, iz, icx);
        build_map_fine(rowf_en, row_en, oh, scale, fine, h, h / 2.0f, F_ENEMY, zoom, cam_y, 0, iz, icy_en);
        build_map_fine(colf_pa, col_pa, ow, scale, fine, w, w / 2.0f, F_PARTY, zoom, cam_x, 0, iz, icx);
        build_map_fine(rowf_pa, row_pa, oh, scale, fine, h, (float)PARTY_FEET_Y, F_PARTY, zoom, 0.0f, 0, iz, icy_pa);
    } else {
        build_map(col_bg, ow, scale, w, w / 2.0f, F_BG, zoom, cam_bg, 1, iz, icx);
        build_map(row_bg, oh, scale, h, h * 0.45f, F_BG, zoom, cam_y, 1, iz, icy_bg);
        build_map(col_en, ow, scale, w, w / 2.0f, F_ENEMY, zoom, cam_en, 0, iz, icx);
        build_map(row_en, oh, scale, h, h / 2.0f, F_ENEMY, zoom, cam_y, 0, iz, icy_en);
        build_map(col_pa, ow, scale, w, w / 2.0f, F_PARTY, zoom, cam_x, 0, iz, icx);
        build_map(row_pa, oh, scale, h, (float)PARTY_FEET_Y, F_PARTY, zoom, 0.0f, 0, iz, icy_pa);   /* (no vertical move but the opening's) */
    }

    {   /* Zio's stage: the fog made for this frame, and the way into it through the enemies' camera */
        float zdim = 1.0f, zwhite = 0.0f;
        int bh = (h + 2 * ZF_MY) * ZF_RES, bw = (w + 2 * ZF_MX) * ZF_RES, x0 = 0, x1 = 0;
        zf_on = !vehicle && zf_stage(lines, w, h, &zdim, &zwhite);
        oc_on = !zf_on && zf_want && h >= 200 && (m68k_ram[VEHICLE_INDEX] << 8 | m68k_ram[VEHICLE_INDEX + 1]) == 3;
        pd_on = !zf_on && !oc_on && !vehicle && zf_want && h >= 200 && m68k_ram[EVENT_BATTLE_INDEX] == EVENT_PROFOUND;
        if (!zf_on) zf_wisp = 0.0f;
        if (zf_on || oc_on || pd_on) {
            float s = (1.0f + F_ENEMY * (zoom - 1.0f)) * iz;
            for (int X = 0; X < ow; X++) {
                float q = ((float)X + 0.5f) / (float)scale, src = icx + (q - (float)w / 2.0f) / s + F_ENEMY * cam_en;
                int bx = (int)floorf((src + (float)ZF_MX) * ZF_RES);
                zf_col[X] = (int16_t)(bx < 0 ? 0 : bx >= bw ? bw - 1 : bx);
            }
            for (int Y = 0; Y < oh; Y++) {
                float q = ((float)Y + 0.5f) / (float)scale, src = icy_en + (q - (float)h / 2.0f) / s + F_ENEMY * cam_y;
                int by = (int)floorf((src + (float)ZF_MY) * ZF_RES);
                zf_row[Y] = (int16_t)(by < 0 ? 0 : by >= bh ? bh - 1 : by);
            }
            /* the columns that show, 16 at a time (and all of the view's where it gives the fog its tint: below) */
            x0 = zf_col[0];
            x1 = zf_col[ow - 1] + 1;
            if (!zf_on && x0 > ZF_MX * ZF_RES) x0 = ZF_MX * ZF_RES;
            if (!zf_on && x1 < (ZF_MX + w) * ZF_RES) x1 = (ZF_MX + w) * ZF_RES;
            x0 &= ~15;
            x1 = (x1 + 15) & ~15;
        }
        if (pd_on) {                                 /* Profound Darkness's tunnel (drawn and read as the sea is) */
            PdGen pg = {t, (float)w / 2.0f, x0, x1, 0, 0, {0}, {0}};
            pd_colours(&pg, pal, w, h);
            par_rows(pd_rows, &pg, bh);
            oc_on = 1;
        } else if (oc_on) {                          /* the Hydrofoil's sea */
            oc_fade(&zdim, &zwhite);
            OcGen og = {t, (float)w / 2.0f, zdim, zwhite, x0, x1};
            par_rows(oc_rows, &og, bh);
        }
        s3 = place && !zf_on && !oc_on && s3_drawn(bg) ? place : NULL;   /* a 3D backdrop, where the game's own would be */
        if (s3) s3_bg = bg;
        if (s3) {
            s3_colours(bg, pal);
            s3_maps(ow, oh, scale, w, h, zoom, cam_x, cam_y, pan_a, iz, icx, icy_en);
        }
        if (zf_on) {
            /* Nightmare's face: the enemies' picture in the sky over him, where nothing else of theirs is */
            long face = 0;
            for (int y = 0; y < 50; y += 2)
                for (int x = w / 2 - 60; x < w / 2 + 60; x += 2) face += layer[L_ENEMY][y][x] != 0;
            ease(&zf_wisp, face > 250 ? 1.0f : 0.0f, 1.0f - expf(-dt / (face > 250 ? 0.7f : 0.45f)));
            ZfGen g = {t, (float)w / 2.0f, zdim, zwhite, bh, x0, x1, zf_wisp};
            zf_ready(&g);
            par_rows(zf_rows, &g, bh);
            par_rows(zf_cols, &g, x1 - x0);
            if (zf_wisp > 0.02f) par_rows(zf_wisps, &g, bh);
            /* whose feet are where: the enemies' picture stands at his; a sprite at its object's foot (his own
             * while he casts, a fighter's who has run up to him), and no further off than he is */
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    int f = (int)ZF_HEEL;
                    if (lines[y].sprite[x]) {
                        int o = oy1[sprite_root(parent, lines[y].sprite_no[x] & 127)] + 1;
                        if (o > f) f = o > 250 ? 250 : o;
                    }
                    zf_feet[y][x] = (uint8_t)f;
                }
        }
    }

    /* fog: tinted from the background's average colour (eased, so flashes
     * don't make it flicker), densest along the floor, two drifting octaves */
    int fog_on = fog_cur > 0.005f;
    int tint_r = 0, tint_g = 0, tint_b = 0;
    long sr = 0, sg = 0, sb = 0, n = 0;                      /* the background's average colour */
    if (fog_on || wx) {
        for (int y = 0; y < h * 6 / 7; y += 4)
            for (int x = 0; x < w; x += 4) {
                uint32_t c = oc_on ? zf_buf[(y + ZF_MY) * ZF_RES][(x + ZF_MX) * ZF_RES]   /* (the Hydrofoil's sea) */
                                   : pal[layer[L_BG][y][x] & 0x3F];
                sr += c >> 16 & 255; sg += c >> 8 & 255; sb += c & 255; n++;
            }
        if (!n) n = 1;
    }
    if (fog_on) {
        float target[3] = {(float)sr / (float)n * 0.5f + 105.0f, (float)sg / (float)n * 0.5f + 105.0f,
                           (float)sb / (float)n * 0.5f + 112.0f};
        for (int i = 0; i < 3; i++) {
            if (!fog_tint_valid) fog_tint[i] = target[i];
            else ease(&fog_tint[i], target[i], 1.0f - expf(-dt / 0.5f));
        }
        fog_tint_valid = 1;
        tint_r = (int)fog_tint[0]; tint_g = (int)fog_tint[1]; tint_b = (int)fog_tint[2];
        float s_fog = 1.0f + F_FOG * (zoom - 1.0f);
        for (int X = 0; X < ow; X++) {
            float q = ((float)X + 0.5f) / (float)scale;
            float fx = w / 2.0f + (q - w / 2.0f) / s_fog + F_FOG * cam_fog;
            fog_col1[X] = (uint8_t)(int)floorf(fx * 0.8f + t * 5.0f);
            fog_col2[X] = (uint8_t)(int)floorf(fx * 1.6f - t * 9.0f + 97.0f);
        }
        for (int Y = 0; Y < oh; Y++) {
            float q = ((float)Y + 0.5f) / (float)scale;
            float fy = h / 2.0f + (q - h / 2.0f) / s_fog + F_FOG * cam_y;
            fog_row1[Y] = (uint8_t)(int)floorf(fy * 0.8f);
            fog_row2[Y] = (uint8_t)(int)floorf(fy * 1.6f + t * 2.0f + 41.0f);
            /* thickest along the floor (y ~120-175), gone where the background ends (~192) */
            float a = (q - 20.0f) / 100.0f, b = (195.0f - q) / 20.0f;
            a = a < 0 ? 0 : a > 1 ? 1 : a * a * (3 - 2 * a);
            b = b < 0 ? 0 : b > 1 ? 1 : b * b * (3 - 2 * b);
            a *= b;
            fog_profile[Y] = (uint16_t)(a * fog_cur * 256.0f);
        }
    }

    /* sprites on the party: out of the enemies' layers, each object to be
     * drawn where the party's camera puts it (eased, see obj_w) */
    static int obj_dx[128], obj_dy[128];
    float s_en = 1.0f + F_ENEMY * (zoom - 1.0f), s_pa = 1.0f + F_PARTY * (zoom - 1.0f);
    if (any_near) {
        for (int r = 0; r < 128; r++) {
            if (obj_w[r] <= 0.0f) continue;
            float ax = (float)(ox0[r] + ox1[r] + 1) / 2.0f, ay = (float)(oy0[r] + oy1[r] + 1) / 2.0f;
            float ex = w / 2.0f + (ax - F_ENEMY * cam_en - w / 2.0f) * s_en;
            float ey = h / 2.0f + (ay - F_ENEMY * cam_y - h / 2.0f) * s_en;
            float px = w / 2.0f + (ax - F_PARTY * cam_x - w / 2.0f) * s_pa;
            float py = (float)PARTY_FEET_Y + (ay - (float)PARTY_FEET_Y) * s_pa;
            obj_dx[r] = (int)lroundf((px - ex) * obj_w[r] * (float)scale);
            obj_dy[r] = (int)lroundf((py - ey) * obj_w[r] * (float)scale);
            if (panning) {                                    /* with the one it is on, as the view turns */
                int on_t = ox0[r] <= tx1 && ox1[r] >= tx0, on_m = ox0[r] <= mx1 && ox1[r] >= mx0;
                if (on_t) {
                    obj_dx[r] += (int)lroundf((float)t_out * obj_w[r]);
                    obj_dy[r] += (int)lroundf((float)t_dy * obj_w[r]);
                } else if (on_m) {
                    obj_dx[r] += (int)lroundf((float)a_out * obj_w[r]);
                    obj_dy[r] += (int)lroundf((float)a_dy * obj_w[r]);
                }
            }
        }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint8_t s = lines[y].sprite[x];
                near_obj[y][x] = 0;
                if (!s) continue;
                int r = sprite_root(parent, lines[y].sprite_no[x] & 127);
                if (obj_w[r] <= 0.0f || layer[(s & 0x80) ? L_POINTER : L_ACTION][y][x] != s) continue;
                near_obj[y][x] = (uint8_t)(r + 1);
                near_px[y][x] = s;
                layer[(s & 0x80) ? L_POINTER : L_ACTION][y][x] = 0;
            }
    }

    /* a storm's darker light and its lightning (weather.c), on all but the windows */
    int tmr = 256, tmg = 256, tmb = 256, tar = 0, tag = 0, tab = 0;
    int tint = wx && weather_tint(&tmr, &tmg, &tmb, &tar, &tag, &tab);
    uint32_t tpal[128];                                       /* the palette under that light */
    for (int i = 0; i < 128; i++) tpal[i] = tint ? tinted(pal[i], tmr, tmg, tmb, tar, tag, tab) : pal[i];
    if (tint && fog_on) {                                     /* the fog under it too */
        uint32_t fc = tinted(0xFF000000u | (uint32_t)tint_r << 16 | (uint32_t)tint_g << 8 | (uint32_t)tint_b,
                             tmr, tmg, tmb, tar, tag, tab);
        tint_r = (int)(fc >> 16 & 255); tint_g = (int)(fc >> 8 & 255); tint_b = (int)(fc & 255);
    }
    bd_tint = tint;                                           /* (Zio's fog under the storm's light too) */
    bd_tm[0] = tmr; bd_tm[1] = tmg; bd_tm[2] = tmb; bd_ta[0] = tar; bd_ta[1] = tag; bd_ta[2] = tab;
    if (s3 && tint) for (int i = 1; i < 256; i++) s3_pal[i] = tinted(s3_pal[i], tmr, tmg, tmb, tar, tag, tab);
    Rows rows = {out, out_stride, scale, ow, pal, tpal, panning, t_out, a_out, lit, fog_on, tint_r, tint_g, tint_b,
                 t_dy, a_dy, oh};
    const uint32_t *own_planes[2];                            /* a mod's own colours: each layer's through its camera */
    if (spritemod_own_take(lines, w, h, own_planes)) { rows.own_a = own_planes[0]; rows.own_s = own_planes[1]; }
    int shadows = sh_want && !sh_last_bosses();
    sh_on = 0;
    if (shadows || (s3 && s3->mirror)) {                      /* the enemies on the ground: their shadows, and them in it */
        en_picture(lines, w, h, parent, obj_kind, rows.own_a, rows.own_s);
        if (shadows) sh_find(w, h, tpal, ik > 0.0f);
        if (s3 && s3->mirror) s3_reflect(w, h, tpal, pal, ik > 0.0f);
    }
    fig_luts_n = 0;
    fig_pal = pal; fig_tpal = tpal;
    rows.own_m = own_back;
    rows.moves = moves && !vehicle;
    unsigned gone = 0;
    for (int k = 0; k < 5 && rows.moves; k++) if (mv_away(k)) gone |= 1u << k;
    if ((rows.stands = !vehicle && st_find(lines, w, h, panning, pan_m, gone)) != 0) {
        static int16_t none[VDP_MAX_W * MAX_SCALE];
        build_map_fine(st_cx, none, ow, scale, 4, w, w / 2.0f, F_PARTY, zoom, cam_x, 0, iz, icx);
        build_map_fine(st_cy, none, oh, scale, 4, h, (float)PARTY_FEET_Y, F_PARTY, zoom, 0.0f, 0, iz, icy_pa);
    }
    if (rows.moves) mv_dye(rows.own_a);
    if (sh_on) {
        sh_lift(w);
        float s = (1.0f + F_ENEMY * (zoom - 1.0f)) * iz;
        for (int X = 0; X < ow; X++) {
            float u = icx + (((float)X + 0.5f) / (float)scale - (float)w / 2.0f) / s + F_ENEMY * cam_en - 0.5f;
            int x = (int)floorf(u);
            sh_col[X].x = (int16_t)(x < 0 || x + 1 >= w || x + 1 < sh_x0 || x > sh_x1 ? -1 : x);
            sh_col[X].f = (int16_t)((u - (float)x) * 256.0f);
        }
        for (int Y = 0; Y < oh; Y++) sh_v[Y] = icy_en + (((float)Y + 0.5f) / (float)scale - (float)h / 2.0f) / s + F_ENEMY * cam_y - 0.5f;
    }
    if ((rows.figs = fig_find(lines, w, h)) != 0) {           /* (after the shadows are lifted out) */
        static int16_t none[VDP_MAX_W * MAX_SCALE];
        build_map_fine(fig_cx, none, ow, scale, 4, w, w / 2.0f, F_ENEMY, zoom, cam_en, 0, iz, icx);
        build_map_fine(fig_cy, none, oh, scale, 4, h, h / 2.0f, F_ENEMY, zoom, cam_y, 0, iz, icy_en);
    }
    const uint8_t *near_fine = NULL;                          /* (Scale2x: the sprites on the party, enlarged) */
    pd_div = fine ? fine : 1;
    if (fine) {                                               /* every layer through the filter, now they are sorted */
        for (int n = 0; n < NLAYERS; n++) rows.L[n] = fine_make(n, layer[n], NULL, 0, w, h, fine);
        rows.mi = panning ? fine_make(FINE_MIMG, mimg, NULL, 0, w, h, fine) : fine_plane(FINE_ZERO);
        if (any_near) near_fine = fine_make(FINE_NEAR, near_px, near_obj, 1, w, h, fine);
        rows.ls = w * fine;
        rows.ui_div = 1;
        rows.cb = colf_bg; rows.ce = colf_en; rows.cp = colf_pa;
        rows.rb = rowf_bg; rows.re = rowf_en; rows.rp = rowf_pa;
    } else {                                                  /* the game's own layers, as they are */
        for (int n = 0; n < NLAYERS; n++) rows.L[n] = &layer[n][0][0];
        rows.mi = &mimg[0][0];
        rows.ls = VDP_MAX_W;
        rows.ui_div = scale;
        rows.cb = col_bg; rows.ce = col_en; rows.cp = col_pa;
        rows.rb = row_bg; rows.re = row_en; rows.rp = row_pa;
    }
    static int16_t col_ui[VDP_MAX_W * MAX_SCALE];
    for (int X = 0; X < ow; X++) col_ui[X] = (int16_t)(X / rows.ui_div);
    rows.cu = col_ui;
    static int16_t from_ui[VDP_MAX_W + 1], from_en[VDP_MAX_W + 1], from_pa[VDP_MAX_W + 1];
    for (int n = 0; n < NLAYERS; n++) if (n != L_BG) spans_find(spans[n], layer[n], w, h, fine);
    if (panning || t_dy || a_dy) spans_find(spans[SPAN_MIMG], mimg, w, h, fine);
    for (int u = 0; u <= w; u++) from_ui[u] = (int16_t)(u * scale);
    first_columns(from_en, col_en, ow, w);
    first_columns(from_pa, col_pa, ow, w);
    rows.fu = from_ui; rows.fe = from_en; rows.fp = from_pa;
    rows.w = w; rows.h = h;
    par_rows(compose_rows, &rows, oh);
    if (moves && !vehicle) mv_figures(&rows, s_en, s_pa);
    else if (s3 && s3_men) s3_mirror_men(&rows, s_en * cl_z * (float)scale);
    /* the sprites on the party, each object through the enemies' camera and
     * moved to where the party's puts it: in front of the fog and what is
     * behind; a low-priority one behind the party (but over a picture the
     * port put back), a high-priority one over the party too */
    for (int r = 0; any_near && r < 128; r++) {
        if (obj_w[r] <= 0.0f) continue;
        int X0 = (int)floorf((w / 2.0f + ((float)ox0[r] - F_ENEMY * cam_en - w / 2.0f) * s_en) * (float)scale) + obj_dx[r] - scale;
        int X1 = (int)ceilf((w / 2.0f + ((float)ox1[r] + 1.0f - F_ENEMY * cam_en - w / 2.0f) * s_en) * (float)scale) + obj_dx[r] + scale;
        int Y0 = (int)floorf((h / 2.0f + ((float)oy0[r] - F_ENEMY * cam_y - h / 2.0f) * s_en) * (float)scale) + obj_dy[r] - scale;
        int Y1 = (int)ceilf((h / 2.0f + ((float)oy1[r] + 1.0f - F_ENEMY * cam_y - h / 2.0f) * s_en) * (float)scale) + obj_dy[r] + scale;
        if (X0 < 0) X0 = 0;
        if (Y0 < 0) Y0 = 0;
        if (X1 > ow) X1 = ow;
        if (Y1 > oh) Y1 = oh;
        for (int Y = Y0; Y < Y1; Y++) {
            int sy = Y - obj_dy[r], ve;
            if (sy < 0 || sy >= oh || (ve = row_en[sy]) < 0) continue;
            uint32_t *dst = out + (size_t)Y * (size_t)out_stride;
            for (int X = X0; X < X1; X++) {
                int sx = X - obj_dx[r], u;
                if (sx < 0 || sx >= ow || (u = col_en[sx]) < 0) continue;
                uint8_t c, f = front[Y][X];
                if (!near_fine) {
                    if (near_obj[ve][u] != r + 1) continue;
                    c = near_px[ve][u];
                } else {                                      /* Scale2x: the enlarged sprite's pixel here */
                    c = near_fine[(size_t)rowf_en[sy] * (size_t)ow + (size_t)colf_en[sx]];
                    if (!c) continue;                         /* (a corner the filter rounded away) */
                    int o = near_obj[ve][u];
                    if (o != r + 1) {                         /* ... or one it filled in: this object's if beside it */
                        if (o) continue;
                        if (!((u > 0 && near_obj[ve][u - 1] == r + 1) || (u < w - 1 && near_obj[ve][u + 1] == r + 1)
                              || (ve > 0 && near_obj[ve - 1][u] == r + 1) || (ve < h - 1 && near_obj[ve + 1][u] == r + 1)))
                            continue;
                    }
                }
                if ((c & 0x80) ? f == 3 : (f == 1 || f == 3)) continue;
                uint32_t col = own_or(rows.own_s, ve, u, c, tpal);
                dst[X] = zf_on ? zf_over(col, X, Y, zf_feet[ve][u]) : col;
                front[Y][X] = WX_FRONT_PARTY;                 /* with the party, for the weather */
            }
        }
    }
    if (wx) {                                                 /* the weather, at its three depths */
        WeatherFrame wf = {out, out_stride, &front[0][0], VDP_MAX_W * MAX_SCALE, w, h, scale,
                           cam_en, cam_y, zoom, dt, (int)(sr / n), (int)(sg / n), (int)(sb / n)};
        weather_draw(&wf);
    }
    if (fx_on) fx_draw(out, out_stride, w, h, scale, cam_en, cam_y, zoom, fx_cur);
    if (intro_state == INTRO_RUN && intro_t < 0.24f) {        /* the opening's flash, on the close-up as it appears */
        float f = 1.0f - intro_t / 0.24f;
        int a = (int)(200.0f * f * f);
        for (int Y = 0; Y < oh; Y++) {
            uint32_t *dst = out + (size_t)Y * (size_t)out_stride;
            for (int X = 0; X < ow; X++) {
                uint32_t c = dst[X];
                int r = (int)(c >> 16 & 255), g = (int)(c >> 8 & 255), b = (int)(c & 255);
                r += ((255 - r) * a) >> 8; g += ((255 - g) * a) >> 8; b += ((255 - b) * a) >> 8;
                dst[X] = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
            }
        }
    }
    return 1;
}
