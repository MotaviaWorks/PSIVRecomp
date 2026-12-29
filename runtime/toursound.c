/*
 * What the new game's flight sounds like (PsiLok, 2026-12-26: "maybe no music, and just ambience"): Algol's roar as we
 * go over it, the empty dark, a cold thread of air where Dezolis hangs, Motavia's winds as we come down into them, its
 * clouds, and Aiedo, the water in its canals and a few birds, until Chaz's door shuts them out. All of it is made here,
 * by arithmetic, from where the camera is at each moment (tour_hear), before the flight begins: bands of noise that
 * stir and stray, each on its own, and one room round them.
 */
#include "tour.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265f
#define SR TOUR_RATE
#define TURN 120                                 /* so many samples at a time: then everything moves on a little */

static float c01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static float mix(float a, float b, float u) { return a + (b - a) * u; }
static float ss(float a, float b, float v) { v = c01((v - a) / (b - a)); return v * v * (3.0f - 2.0f * v); }
static float db(float v) { return powf(10.0f, v / 20.0f); }

/* ------------------------------------------------------------------ noise, and what stirs */
static float roll(uint32_t *s) {                 /* -1 .. 1 */
    *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5;
    return (float)(int32_t)*s * (1.0f / 2147483648.0f);
}
static float roll01(uint32_t *s) { return roll(s) * 0.5f + 0.5f; }
typedef struct { uint32_t s; float b[6]; } Pink;               /* as loud in every octave (Paul Kellet's filter) */
static float pink(Pink *p) {
    float w = roll(&p->s), *b = p->b;
    b[0] = 0.99886f * b[0] + w * 0.0555179f; b[1] = 0.99332f * b[1] + w * 0.0750759f; b[2] = 0.96900f * b[2] + w * 0.1538520f;
    b[3] = 0.86650f * b[3] + w * 0.3104856f; b[4] = 0.55000f * b[4] + w * 0.5329522f;
    float o = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + w * 0.5362f;
    b[5] = w * 0.115926f;
    return o;
}
static float peg(int i, uint32_t s) {
    uint32_t h = (uint32_t)i * 0x8DA6B343u ^ s * 0xCB1AB31Fu;
    h ^= h >> 13; h *= 0x5BD1E995u; h ^= h >> 15;
    return (float)(h & 0xFFFFFF) / 8388608.0f - 1.0f;
}
static float wander(float t, uint32_t s) {       /* -1 .. 1: somewhere else each time t goes on by one */
    int i = (int)floorf(t);
    float f = t - (float)i, a = peg(i, s), b = peg(i + 1, s);
    return a + (b - a) * f * f * (3.0f - 2.0f * f);
}

/* ------------------------------------------------------------------ a filter that may move (Zavalishin's) */
typedef struct { float s1, s2, a1, a2, a3, k; } Filter;
static void tune(Filter *f, float hz, float q) {
    float g = tanf(PI * fminf(fmaxf(hz, 12.0f), SR * 0.42f) / SR);
    f->k = 1.0f / q;
    f->a1 = 1.0f / (1.0f + g * (g + f->k)); f->a2 = g * f->a1; f->a3 = g * f->a2;
}
static float turn(Filter *f, float x, float *low) {            /* what is round its middle; *low: what is below */
    float v3 = x - f->s2, v1 = f->a1 * f->s1 + f->a2 * v3, v2 = f->s2 + f->a2 * f->s1 + f->a3 * v3;
    f->s1 = 2.0f * v1 - f->s1; f->s2 = 2.0f * v2 - f->s2;
    if (low) *low = v2;
    return f->k * v1;
}

/* ------------------------------------------------------------------ the winds */
/* a band of noise: its middle (Hz), how narrow, how loud (dB), how often it stirs (a second) and how deep (dB), where it is (-1 left, 1
 * right), how far it strays from there, how far up and down (octaves) */
typedef struct { float hz, q, loud, rate, deep, at, wide, bend; } Band;
static const Band STAR_[] = {
    {44, 0.9f, 1, 0.9f, 6, 0, 0.10f, 0.10f},      {76, 0.9f, 0, 1.3f, 8, -0.5f, 0.20f, 0.15f},  {84, 0.9f, 0, 1.1f, 8, 0.5f, 0.20f, 0.15f},
    {140, 1.0f, -1, 1.7f, 10, -0.9f, 0.3f, 0.2f}, {155, 1.0f, -1, 2.0f, 10, 0.9f, 0.3f, 0.2f},  {250, 1.0f, -3, 2.4f, 11, 1.0f, 0.4f, 0.2f},
    {290, 1.0f, -3, 2.1f, 11, -1.0f, 0.4f, 0.2f}, {520, 0.9f, -7, 3.1f, 12, -1.0f, 0.4f, 0.2f}, {460, 0.9f, -7, 3.6f, 12, 1.0f, 0.4f, 0.2f},
    {860, 0.8f, -12, 4.3f, 12, -1.0f, 0.4f, 0.2f}, {940, 0.8f, -12, 4.7f, 12, 1.0f, 0.4f, 0.2f}, {1800, 0.7f, -19, 5.5f, 11, -1.0f, 0.4f, 0.2f},
    {1650, 0.7f, -19, 5.1f, 11, 1.0f, 0.4f, 0.2f}};
static const Band VOID_[] = {                                  /* (hollow: one deep tone and what rings in it, breathed rather than played) */
    {55, 14, 0, 0.21f, 7, -0.5f, 0.2f, 0},        {55.2f, 14, 0, 0.17f, 7, 0.5f, 0.2f, 0},      {82.4f, 26, -2, 0.23f, 9, -1.0f, 0.2f, 0},
    {82.7f, 26, -2, 0.19f, 9, 1.0f, 0.2f, 0},     {110.4f, 34, 0, 0.27f, 10, -1.0f, 0.2f, 0},   {110, 34, 0, 0.22f, 10, 1.0f, 0.2f, 0},
    {164.8f, 40, -4, 0.31f, 12, -1.0f, 0.2f, 0},  {165.4f, 40, -4, 0.25f, 12, 1.0f, 0.2f, 0},   {221, 44, -3, 0.29f, 13, -1.0f, 0.2f, 0},
    {220, 44, -3, 0.34f, 13, 1.0f, 0.2f, 0},      {330, 46, -8, 0.33f, 14, -1.0f, 0.2f, 0},     {331, 46, -8, 0.37f, 14, 1.0f, 0.2f, 0},
    {440, 48, -9, 0.41f, 15, -0.9f, 0.4f, 0},     {441, 48, -9, 0.36f, 15, 0.9f, 0.4f, 0},      {661, 50, -15, 0.38f, 16, 0.8f, 0.4f, 0},
    {880, 52, -18, 0.43f, 16, -0.8f, 0.4f, 0},    {190, 0.6f, -8, 0.5f, 5, -1.0f, 0.2f, 0.2f},  {230, 0.6f, -8, 0.6f, 5, 1.0f, 0.2f, 0.2f}};
static const Band ICE_[] = {
    {1150, 11, 0, 0.45f, 12, 0, 0.30f, 0.30f},    {1720, 13, -3, 0.60f, 14, 0, 0.35f, 0.30f},   {2600, 12, -8, 0.75f, 15, 0, 0.35f, 0.25f}};
static const Band AIR_[] = {
    {75, 0.8f, -6, 0.6f, 5, -0.8f, 0.2f, 0.2f},   {90, 0.8f, -6, 0.7f, 5, 0.8f, 0.2f, 0.2f},    {210, 0.9f, -8, 0.8f, 7, -1.0f, 0.3f, 0.3f},
    {240, 0.9f, -8, 0.9f, 7, 1.0f, 0.3f, 0.3f},   {520, 1.5f, -1, 0.7f, 8, -1.0f, 0.3f, 0.35f}, {470, 1.5f, -1, 0.8f, 8, 1.0f, 0.3f, 0.35f},
    {760, 2.0f, -3, 0.9f, 10, -1.0f, 0.4f, 0.35f}, {830, 2.0f, -3, 1.0f, 10, 1.0f, 0.4f, 0.35f}, {1200, 1.2f, -13, 1.2f, 9, -1.0f, 0.5f, 0.3f},
    {1100, 1.2f, -13, 1.1f, 9, 1.0f, 0.5f, 0.3f}, {640, 13, -9, 0.5f, 16, -0.4f, 0.5f, 0.45f},  {905, 15, -13, 0.6f, 18, 0.4f, 0.5f, 0.45f}};   /* (the last two: where it whistles) */
static const Band CLOUD_[] = {
    {70, 0.7f, -1, 1.1f, 5, -0.8f, 0.2f, 0.2f},   {85, 0.7f, -1, 1.3f, 5, 0.8f, 0.2f, 0.2f},    {170, 0.8f, -1, 1.6f, 7, -1.0f, 0.3f, 0.3f},
    {190, 0.8f, -1, 1.8f, 7, 1.0f, 0.3f, 0.3f},   {370, 0.9f, -2, 2.1f, 8, -1.0f, 0.3f, 0.3f},  {330, 0.9f, -2, 2.3f, 8, 1.0f, 0.3f, 0.3f},
    {640, 0.9f, -6, 2.6f, 9, -1.0f, 0.4f, 0.3f},  {720, 0.9f, -6, 2.8f, 9, 1.0f, 0.4f, 0.3f},   {1350, 0.8f, -14, 3.1f, 8, -1.0f, 0.4f, 0.3f},
    {1250, 0.8f, -14, 3.3f, 8, 1.0f, 0.4f, 0.3f}};
static const Band WATER_[] = {
    {380, 0.8f, -4, 3.1f, 4, -0.9f, 0.2f, 0.2f},  {430, 0.8f, -4, 3.5f, 4, 0.9f, 0.2f, 0.2f},   {1050, 0.8f, -1, 4.2f, 4, -0.9f, 0.2f, 0.2f},
    {900, 0.8f, -1, 4.7f, 4, 0.9f, 0.2f, 0.2f},   {2100, 0.8f, -3, 5.6f, 4, -0.9f, 0.2f, 0.2f}, {2500, 0.8f, -3, 6.1f, 4, 0.9f, 0.2f, 0.2f},
    {4800, 0.7f, -9, 7.0f, 4, -0.9f, 0.2f, 0.2f}, {4400, 0.7f, -9, 7.4f, 4, 0.9f, 0.2f, 0.2f}};
enum { STAR, VOID, ICE, AIR, CLOUD, WATER, SETS };
#define SET(b) {b, (int)(sizeof b / sizeof b[0])}
static const struct { const Band *b; int n; } SET_[SETS] = {SET(STAR_), SET(VOID_), SET(ICE_), SET(AIR_), SET(CLOUD_), SET(WATER_)};
static const float EVEN[SETS] = {0.55f, 0.60f, 1.2f, 0.80f, 0.60f, 1.0f};            /* (each brought to the same loudness) */
static const float GUST[SETS][2] = {{1.15f, 2.6f}, {0.30f, 1.5f}, {0.55f, 5.0f}, {0.62f, 5.5f}, {1.05f, 3.2f}, {1.5f, 1.2f}};   /* they come and go as one, too: how often, dB */
static const float ROOM[SETS] = {0.10f, 0.55f, 0.80f, 0.16f, 0.12f, 0.10f};   /* how much of each goes round the room */
typedef struct { Filter f; float l, r; } Voice;
typedef struct { Voice v[18]; Pink n[2]; Filter lid[4]; float g; } Choir;

/* ------------------------------------------------------------------ the room: eight ways round it, each into all the others */
static const int WAY[8] = {1433, 1601, 1867, 2053, 2251, 2399, 2617, 2797};
static const int BIT[4] = {241, 557, 199, 467};
typedef struct { float b[8][2800], lp[8], keep[8], a[4][560]; int i[8], j[4]; } Room;
static float scatter(Room *m, int k, float x) {
    float *q = &m->a[k][m->j[k]], y = *q - 0.62f * x;
    *q = x + 0.62f * y;
    if (++m->j[k] >= BIT[k]) m->j[k] = 0;
    return y;
}
static void room(Room *m, float l, float r, float *ol, float *or) {
    float s = 0.0f, y[8];
    l = scatter(m, 1, scatter(m, 0, l)); r = scatter(m, 3, scatter(m, 2, r));
    for (int k = 0; k < 8; k++) { m->lp[k] += 0.42f * (m->b[k][m->i[k]] - m->lp[k]); s += y[k] = m->lp[k]; }
    s *= 0.25f;
    for (int k = 0; k < 8; k++) {
        m->b[k][m->i[k]] = (k & 1 ? r : l) + (y[k] - s) * m->keep[k];
        if (++m->i[k] >= WAY[k]) m->i[k] = 0;
    }
    *ol = 0.5f * (y[0] - y[2] + y[4] - y[6]);
    *or = 0.5f * (y[1] - y[3] + y[5] - y[7]);
}

/* ------------------------------------------------------------------ what is heard one by one, in the town */
static void put(float *e, int n, int i, float v, float side) {
    if (i < 0 || i >= n) return;
    float a = (c01(side * 0.5f + 0.5f)) * 0.5f * PI;
    e[2 * i] += v * cosf(a); e[2 * i + 1] += v * sinf(a);
}
/* one note of a bird: from hz, bowed up by `up` of itself in the middle, sliding down by `down`; len seconds */
static void note(float *e, int n, float at, float len, float hz, float up, float down, float loud, float side, float edge) {
    int from = (int)(at * SR), c = (int)(len * SR);
    float ph = 0.0f;
    for (int i = 0; i < c; i++) {
        float u = (float)i / (float)c, f = hz * (1.0f + up * 4.0f * u * (1.0f - u) - down * u);
        ph += 2.0f * PI * f / SR;
        put(e, n, from + i, loud * powf(sinf(PI * u), edge) * (sinf(ph) + 0.07f * sinf(2.0f * ph + 0.4f)), side);
    }
}
static void birds(float *e, int n) {             /* (seconds from where the town opens) */
    static const struct { float at, side, loud; int kind, notes; } B[] = {
        {0.10f, 0.70f, -9, 1, 10}, {0.62f, -0.55f, 0, 0, 5}, {1.20f, -0.80f, -3, 2, 3}, {1.52f, 0.62f, -7, 0, 4},
        {2.10f, -0.20f, -4, 0, 3}, {2.55f, 0.80f, -10, 1, 9}, {3.02f, -0.60f, 1, 0, 6}};
    for (size_t i = 0; i < sizeof B / sizeof B[0]; i++) {
        uint32_t s = 90001u + 7919u * (uint32_t)i;
        for (int k = 0; k < 4; k++) roll(&s);
        float t = B[i].at, a = db(B[i].loud), own = 1.0f + 0.10f * roll(&s);
        for (int k = 0; k < B[i].notes; k++) {
            float r = roll(&s), q = roll(&s), v = a * (0.72f + 0.28f * roll01(&s));
            if (B[i].kind == 0) {                /* a sparrow: short, up and over */
                float len = 0.052f + 0.012f * r;
                note(e, n, t, len, 3250.0f * own * (1.0f + 0.05f * q), 0.26f + 0.05f * r, 0.12f, v, B[i].side, 1.4f);
                t += len + 0.080f + 0.030f * (q + 1.0f);
            } else if (B[i].kind == 1) {         /* a trill, going down */
                note(e, n, t, 0.042f, (4700.0f - 70.0f * (float)k) * own, 0.05f, 0.16f, v * sinf(PI * ((float)k + 0.7f) / ((float)B[i].notes + 0.4f)), B[i].side, 1.2f);
                t += 0.061f + 0.003f * r;
            } else {                             /* a dove, a long way off */
                static const float L[3] = {0.17f, 0.42f, 0.34f}, H[3] = {452, 520, 468}, V[3] = {0.6f, 1.0f, 0.7f};
                note(e, n, t, L[k % 3], H[k % 3] * own, 0.045f, 0.03f, a * V[k % 3] * 0.26f, B[i].side, 0.9f);
                t += L[k % 3] + 0.065f;
            }
        }
    }
}
/* running water is mostly bubbles: each rings for a moment, the small ones higher and shorter, and rises as it goes (van den Doel's) */
static void bubbles(float *e, int n) {
    uint32_t s = 5150717u;
    for (float t = 0.0f; t < (float)n / SR; t += -logf(fmaxf(1e-6f, roll01(&s))) / 210.0f) {
        float hz = 330.0f * expf(2.1f * powf(roll01(&s), 0.8f)), fall = 0.043f * hz + 0.0014f * powf(hz, 1.5f);
        float big = roll01(&s), a = big * big * big * powf(330.0f / hz, 0.45f), up = roll01(&s) < 0.4f ? 0.10f * fall * roll01(&s) : 0.0f, side = roll(&s) * 0.75f, ph = 0.0f;
        int from = (int)(t * SR), c = (int)(5.0f / fall * SR);
        for (int i = 0; i < c && from + i < n; i++) {
            float u = (float)i / SR;
            ph += 2.0f * PI * hz * (1.0f + up * u) / SR;
            put(e, n, from + i, a * sinf(ph) * expf(-fall * u) * fminf(1.0f, (float)i / 24.0f), side);
        }
    }
}

/* ------------------------------------------------------------------ all of it */
int16_t *tour_sound(int *frames) {
    int n = (int)(tour_length() * SR), town = 0;
    TourHear h;
    while (town < n && (tour_hear((float)town / SR, &h), h.town <= 0.0f)) town += TURN;
    int en = n - town;
    int16_t *out = malloc((size_t)n * 4);
    Choir *c = calloc(SETS, sizeof *c);
    Room *m = calloc(1, sizeof *m);
    float *bird = calloc((size_t)(en > 0 ? en : 1) * 2, sizeof(float)), *drop = calloc((size_t)(en > 0 ? en : 1) * 2, sizeof(float));
    *frames = 0;
    if (!out || !c || !m || !bird || !drop) { free(out); free(c); free(m); free(bird); free(drop); return NULL; }
    birds(bird, en);
    bubbles(drop, en);
    for (int i = 0; i < SETS; i++) for (int k = 0; k < 2; k++) c[i].n[k].s = 0x9E3779B9u * (uint32_t)(2 * i + k + 1);
    Filter shut[4];
    memset(shut, 0, sizeof shut);
    float gb = 0.0f, gd = 0.0f, all = 0.0f, hp[2] = {0, 0}, dl = 0.0f, dr = 1.0f;
    for (int at = 0; at < n; at += TURN) {
        float t = (float)at / SR, g[SETS], lid[SETS], side[SETS] = {0};
        tour_hear(t, &h);
        /* how loud each is here, and how high it reaches */
        float near = fminf(1.0f, 1.32f / h.star), up = c01((logf(270.0f) - logf(fmaxf(h.alt, 9.0f))) / (logf(270.0f) - logf(9.0f)));   /* up: how deep in Motavia's air */
        float in = ss(0.0f, 1.7f, t), quiet = 1.0f - ss(0.55f, 0.95f, up);
        g[STAR] = db(-16.0f) * powf(near, 1.15f) * in * (h.town > 0.0f ? 0.0f : 1.0f - ss(0.2f, 0.6f, up));
        lid[STAR] = mix(210.0f, 2600.0f, near * near) * (0.70f + 0.30f * c01(h.star_ahead + 0.6f));
        side[STAR] = 0.5f * h.star_side;
        g[VOID] = db(-30.0f) * ss(0.0f, 1.2f, t) * (1.0f - 0.55f * near * near) * quiet * (h.town > 0.0f ? 0.0f : 1.0f);
        lid[VOID] = 900.0f;
        g[ICE] = db(-40.0f) * h.ice;
        lid[ICE] = 5200.0f;
        side[ICE] = h.ice_side;
        g[AIR] = h.town > 0.0f ? db(mix(-20.0f, -30.0f, ss(0.0f, 0.55f, h.town))) : db(mix(-47.0f, -20.0f, up)) * ss(0.0f, 0.12f, up);
        lid[AIR] = 950.0f + 450.0f * up;
        g[CLOUD] = db(-15.5f) * h.mist;
        lid[CLOUD] = 1500.0f;
        g[WATER] = db(-34.0f) * h.water * ss(0.10f, 0.60f, h.town);
        lid[WATER] = 3600.0f;
        side[WATER] = 0.8f * h.water_side;
        float nb = db(-17.5f) * ss(0.05f, 0.35f, h.town), nd = db(-16.0f) * h.water * ss(0.10f, 0.60f, h.town), na = 1.0f - h.gone;
        for (int s = 0; s < SETS; s++) g[s] *= db(GUST[s][1] * (0.7f * wander(t * GUST[s][0], 501u + (uint32_t)s) + 0.45f * wander(t * GUST[s][0] * 2.7f, 601u + (uint32_t)s)));
        float p = side[WATER], nl = cosf((p * 0.5f + 0.5f) * 0.5f * PI) * 1.414f, nr = sinf((p * 0.5f + 0.5f) * 0.5f * PI) * 1.414f;
        for (int k = 0; k < 8; k++) m->keep[k] = powf(10.0f, -3.0f * (float)WAY[k] / (SR * mix(3.8f, 1.3f, ss(0.0f, 0.3f, h.town))));
        for (int k = 0; k < 4; k++) tune(&shut[k], 17000.0f * powf(380.0f / 17000.0f, h.door), k < 2 ? 0.54f : 1.0f);
        int e = at + TURN < n ? TURN : n - at;
        float L[TURN] = {0}, R_[TURN] = {0}, SL[TURN] = {0}, S_R[TURN] = {0};
        for (int s = 0; s < SETS; s++) {
            Choir *q = &c[s];
            if (g[s] <= 1e-6f && q->g <= 1e-6f) continue;
            float x[2][TURN], bl[TURN] = {0}, br[TURN] = {0};
            for (int i = 0; i < e; i++) { x[0][i] = pink(&q->n[0]); x[1][i] = pink(&q->n[1]); }
            for (int k = 0; k < SET_[s].n; k++) {
                const Band *b = &SET_[s].b[k];
                Voice *v = &q->v[k];
                uint32_t id = 1000u * (uint32_t)(s + 1) + 10u * (uint32_t)k;
                tune(&v->f, b->hz * powf(2.0f, b->bend * wander(t * b->rate * 0.8f, id + 1)), b->q);
                float a = db(b->loud - b->deep * (0.5f - 0.5f * wander(t * b->rate, id + 2))) * sqrtf(b->q) * EVEN[s];
                float w = c01((b->at + side[s] + b->wide * wander(t * (0.25f + 0.2f * b->rate), id + 3)) * 0.5f + 0.5f) * 0.5f * PI;
                float l1 = a * cosf(w), r1 = a * sinf(w), l0 = q->g > 1e-6f ? v->l : l1, r0 = q->g > 1e-6f ? v->r : r1;
                const float *y = x[k & 1];
                for (int i = 0; i < e; i++) {
                    float u = (float)(i + 1) / TURN, z = turn(&v->f, y[i], NULL);
                    bl[i] += z * mix(l0, l1, u); br[i] += z * mix(r0, r1, u);
                }
                v->l = l1; v->r = r1;
            }
            for (int k = 0; k < 4; k++) tune(&q->lid[k], lid[s], k < 2 ? 0.54f : 1.31f);
            for (int i = 0; i < e; i++) {
                float k = mix(q->g, g[s], (float)(i + 1) / TURN), l = bl[i], r = br[i];
                turn(&q->lid[0], l, &l); turn(&q->lid[2], l, &l); turn(&q->lid[1], r, &r); turn(&q->lid[3], r, &r);
                L[i] += l * k; R_[i] += r * k; SL[i] += l * k * ROOM[s]; S_R[i] += r * k * ROOM[s];
            }
            q->g = g[s];
        }
        for (int i = 0; i < e; i++) {
            float u = (float)(i + 1) / TURN, l = L[i], r = R_[i], wl, wr;
            int j = at + i - town;
            if (j >= 0 && j < en) {
                float kb = mix(gb, nb, u), kd = mix(gd, nd, u), dx = drop[2 * j] * kd * mix(dl, nl, u), dy = drop[2 * j + 1] * kd * mix(dr, nr, u);
                l += bird[2 * j] * kb + dx; r += bird[2 * j + 1] * kb + dy;
                SL[i] += bird[2 * j] * kb * 0.55f + dx * 0.15f; S_R[i] += bird[2 * j + 1] * kb * 0.55f + dy * 0.15f;
            }
            room(m, SL[i], S_R[i], &wl, &wr);
            l += wl; r += wr;
            turn(&shut[0], l, &l); turn(&shut[2], l, &l); turn(&shut[1], r, &r); turn(&shut[3], r, &r);
            float k = mix(all, na, u) * 1.6f, o[2] = {l * k, r * k};
            for (int z = 0; z < 2; z++) {
                hp[z] += (o[z] - hp[z]) * (2.0f * PI * 22.0f / SR);   /* (nothing too low to hear) */
                float v = o[z] - hp[z], q = fabsf(v);
                if (q > 0.6f) v = (v < 0 ? -1.0f : 1.0f) * (0.6f + 0.36f * tanhf((q - 0.6f) / 0.36f));
                out[2 * (at + i) + z] = (int16_t)(v * 32767.0f);
            }
        }
        gb = nb; gd = nd; all = na; dl = nl; dr = nr;
    }
    free(c); free(m); free(bird); free(drop);
    *frames = n;
    return out;
}
