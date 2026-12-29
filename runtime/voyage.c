/*
 * The Landale's journeys: see voyage.h. (Goes on from filmspace.c, as that does from tour.c: their camera, balls, star,
 * sky and lines.)
 */
#include "voyage.h"
#include "filmspace.c"

/* ------------------------------------------------------------------ the ship
 * A model of it: lofts through rings, thin blades, round discs for its engines' light. One unit is one pixel of the
 * game's sprite of it from above: x to its right, y ahead, z up. It is drawn small -- a depth buffer three times as fine
 * as the game's pixels, then one colour a pixel, out of the few the game's own sprite of it has. */
enum { M_GREY, M_GOLD, M_RED, M_GLOW, M_NONE };
typedef struct { float p[3][3], n[3][3], s[3][2]; uint8_t mat, part, fin; } Tri;
#define TRIS 9000
static Tri *tri_;
static int ntri, npart;
static const uint32_t SHIP_GREY[7] = {0x242424, 0x484848, 0x6D6D6D, 0x919191, 0xB6B6B6, 0xDBDBDB, 0xFFFFFF};
static const uint32_t SHIP_GOLD[4] = {0x482400, 0x914800, 0xDA9148, 0xFFDA6D}, SHIP_RED[3] = {0x480000, 0x912400, 0xDA4824};
static const uint32_t SHIP_GLOW[5] = {0x004848, 0x006D6D, 0x00B6DA, 0x00FFFF, 0xFFFFFF};

static void tri_add(const float *a, const float *b, const float *c, const float *na, const float *nb, const float *nc,
                    const float *sa, const float *sb, const float *sc, int mat, int fin) {
    if (ntri >= TRIS) return;
    Tri *t = &tri_[ntri++];
    const float *P[3] = {a, b, c}, *N[3] = {na, nb, nc}, *S[3] = {sa, sb, sc};
    for (int i = 0; i < 3; i++) {
        memcpy(t->p[i], P[i], sizeof t->p[i]);
        memcpy(t->n[i], N[i], sizeof t->n[i]);
        memcpy(t->s[i], S[i], sizeof t->s[i]);
    }
    t->mat = (uint8_t)mat; t->part = (uint8_t)npart; t->fin = (uint8_t)fin;
}
typedef struct { float lo, hi; int mat; } Stripe;
typedef float Ring[6];                           /* y; its middle x, z; how wide, how far up, how far down */
#define LN 20
static void loft(const Ring *k, int n, float side, float power, int mat, const Stripe *str, int nstr) {
    enum { STEPS = 3, MOST = 12 * STEPS + 1 };
    static float g[MOST][6], P[MOST][LN + 1][3], N[MOST][LN + 1][3];
    int m = 0;
    npart++;
    for (int i = 0; i < n - 1; i++) {            /* (a Catmull-Rom curve through them) */
        const float *p0 = k[i ? i - 1 : 0], *p1 = k[i], *p2 = k[i + 1], *p3 = k[i + 2 < n ? i + 2 : n - 1];
        for (int e = 0; e < STEPS; e++, m++) {
            float t = (float)e / STEPS;
            for (int c = 0; c < 6; c++) g[m][c] = 0.5f * (2 * p1[c] + (p2[c] - p0[c]) * t + (2 * p0[c] - 5 * p1[c] + 4 * p2[c] - p3[c]) * t * t + (3 * p1[c] - p0[c] - 3 * p2[c] + p3[c]) * t * t * t);
        }
    }
    memcpy(g[m++], k[n - 1], sizeof g[0]);
    for (int i = 0; i < m; i++)
        for (int j = 0; j <= LN; j++) {
            float a = 2.0f * PI * (float)(j == LN ? 0 : j) / LN, c = cosf(a), s = sinf(a), e = 2.0f / power;
            float fc = copysignf(powf(fabsf(c), e), c), fs = copysignf(powf(fabsf(s), e), s);
            P[i][j][0] = g[i][1] * side + fmaxf(0.02f, g[i][3]) * fc; P[i][j][1] = g[i][0]; P[i][j][2] = g[i][2] + fmaxf(0.02f, s > 0 ? g[i][4] : g[i][5]) * fs;
        }
    float out = 0.0f;
    for (int i = 0; i < m; i++)
        for (int j = 0; j <= LN; j++) {
            const float *u0 = P[i ? i - 1 : 0][j], *u1 = P[i < m - 1 ? i + 1 : i][j], *v0 = P[i][j ? j - 1 : LN - 1], *v1 = P[i][j < LN ? j + 1 : 1];
            float du[3], dv[3], l = 0;
            for (int c = 0; c < 3; c++) { du[c] = u1[c] - u0[c]; dv[c] = v1[c] - v0[c]; }
            float *q = N[i][j];
            q[0] = dv[1] * du[2] - dv[2] * du[1]; q[1] = dv[2] * du[0] - dv[0] * du[2]; q[2] = dv[0] * du[1] - dv[1] * du[0];
            l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) + 1e-9f;
            for (int c = 0; c < 3; c++) q[c] /= l;
            out += (P[i][j][0] - g[i][1] * side) * q[0] + (P[i][j][2] - g[i][2]) * q[2];
        }
    if (out < 0.0f) for (int i = 0; i < m; i++) for (int j = 0; j <= LN; j++) for (int c = 0; c < 3; c++) N[i][j][c] = -N[i][j][c];
    for (int i = 0; i < m - 1; i++) {
        float mid = (g[i][0] + g[i + 1][0]) * 0.5f;
        int w = mat;
        for (int s = 0; s < nstr; s++) if (mid >= str[s].lo && mid < str[s].hi) w = str[s].mat;
        for (int j = 0; j < LN; j++) {
            float s0[2] = {g[i][0], (float)j / LN * 8.0f}, s1[2] = {g[i + 1][0], s0[1]}, s2[2] = {g[i + 1][0], (float)(j + 1) / LN * 8.0f}, s3[2] = {g[i][0], s2[1]};
            tri_add(P[i][j], P[i + 1][j], P[i + 1][j + 1], N[i][j], N[i + 1][j], N[i + 1][j + 1], s0, s1, s2, w, 0);
            tri_add(P[i][j], P[i + 1][j + 1], P[i][j + 1], N[i][j], N[i + 1][j + 1], N[i][j + 1], s0, s2, s3, w, 0);
        }
    }
}
static void disc(float y, float x, float z, float rx, float up, float down, float deep) {
    const float n[3] = {0, -1, 0}, s[2] = {0, 0}, s1[2] = {1, 0}, o[3] = {x, y + deep, z};
    npart++;
    for (int j = 0; j < 20; j++) {
        float e[2][3];
        for (int q = 0; q < 2; q++) {
            float a = 2.0f * PI * (float)((j + q) % 20) / 20.0f;
            e[q][0] = x + rx * cosf(a); e[q][1] = y; e[q][2] = z + (sinf(a) > 0 ? up : down) * sinf(a);
        }
        tri_add(o, e[0], e[1], n, n, n, s, s1, s1, M_GLOW, 0);
    }
}
/* a wing or a fin: from its root's front and back to a point, four-sided all along */
static void blade(V3 f, V3 b, V3 tip, float thick, V3 up, float gold) {
    enum { K = 8 };
    npart++;
    up = unit(up);
    for (int k = 0; k < K; k++) {
        V3 q[2][4];
        for (int e = 0; e < 2; e++) {
            float t = (float)(k + e) / K;
            V3 F_ = blend(f, tip, t), B_ = blend(b, tip, t), m = blend(F_, B_, 0.55f);
            q[e][0] = F_; q[e][1] = add(m, mul(up, thick * (1.0f - t))); q[e][2] = B_; q[e][3] = sub(m, mul(up, thick * (1.0f - t)));
        }
        for (int i = 0; i < 4; i++) {
            V3 a = q[0][i], b_ = q[1][i], c = q[1][(i + 1) & 3], d = q[0][(i + 1) & 3], n = cross(sub(b_, a), sub(d, a));
            if (len(n) < 1e-7f) n = cross(sub(c, a), sub(d, a));
            n = unit(n);
            if (dot(n, up) * (i < 2 ? 1.0f : -1.0f) < 0.0f) n = mul(n, -1.0f);
            float s0[2] = {(float)k / K * 9.0f, (float)i}, s1[2] = {(float)(k + 1) / K * 9.0f, (float)i}, s2[2] = {s1[0], (float)i + 0.9f}, s3[2] = {s0[0], s2[1]};
            int mat = ((float)k + 0.5f) / K > gold ? M_GOLD : M_GREY;
            tri_add(&a.x, &b_.x, &c.x, &n.x, &n.x, &n.x, s0, s1, s2, mat, 1);
            tri_add(&a.x, &c.x, &d.x, &n.x, &n.x, &n.x, s0, s2, s3, mat, 1);
        }
    }
}
#define LOFT(side, power, mat, str, nstr, ...) do { static const Ring q_[] = {__VA_ARGS__}; loft(q_, (int)(sizeof q_ / sizeof q_[0]), side, power, mat, str, nstr); } while (0)
static int ship_make(void) {
    if (!tri_ && !(tri_ = malloc(TRIS * sizeof *tri_))) return 0;
    ntri = npart = 0;
    static const Stripe NOSE[2] = {{28.6f, 31.0f, M_GOLD}, {15.4f, 15.9f, M_RED}}, LAMP = {2.0f, 4.4f, M_RED}, BRIDGE = {6.4f, 7.7f, M_GOLD}, HOUSE = {-18.3f, -17.2f, M_RED},
                        TALL = {-24.8f, -23.7f, M_GOLD}, LOWB = {-22.8f, -21.8f, M_GOLD}, MID = {-22.5f, -21.4f, M_GOLD};
    /* the needle of its nose, and the hull running back from it */
    LOFT(1, 2.2f, M_GREY, NOSE, 2, {30, 0, -.6f, .15f, .15f, .15f}, {28.4f, 0, -.6f, .75f, .6f, .6f}, {25, 0, -.5f, 1.55f, 1.1f, 1.2f}, {20, 0, -.3f, 2.5f, 1.7f, 2.0f},
         {15, 0, -.1f, 3.2f, 2.3f, 2.6f}, {11, 0, 0, 3.6f, 2.7f, 2.9f}, {6, 0, .1f, 4.0f, 3.1f, 3.2f}, {0, 0, .2f, 4.0f, 3.3f, 3.2f},
         {-5, 0, .2f, 3.6f, 3.2f, 3.0f}, {-12, 0, .2f, 3.2f, 3.0f, 2.8f}, {-19, 0, .2f, 2.9f, 2.6f, 2.6f}, {-21, 0, .2f, 2.6f, 2.3f, 2.3f});
    for (int e = 0; e < 2; e++) {                /* the shoulders behind it, their two lamps */
        float s = e ? 1.0f : -1.0f;
        LOFT(s, 2.0f, M_GREY, NULL, 0, {12.5f, 2.2f, .1f, .3f, .3f, .3f}, {10.5f, 3.6f, .1f, 2.0f, 1.8f, 1.9f}, {7, 4.3f, .1f, 3.2f, 2.6f, 2.6f}, {3.5f, 4.4f, .1f, 3.4f, 2.7f, 2.7f},
             {0, 4.2f, .1f, 2.8f, 2.4f, 2.4f}, {-3.5f, 3.9f, .1f, 2.0f, 1.9f, 1.9f}, {-5, 3.6f, .1f, 1.2f, 1.2f, 1.2f});
        LOFT(s, 2.0f, M_GOLD, &LAMP, 1, {6.2f, 4.9f, 2.3f, .3f, .3f, .3f}, {5.2f, 5.0f, 2.4f, 1.0f, .75f, .7f}, {3.8f, 5.0f, 2.4f, 1.1f, .8f, .8f}, {2.9f, 4.9f, 2.3f, .4f, .3f, .3f});
        LOFT(s, 2.0f, M_GOLD, NULL, 0, {11.4f, 5.4f, .1f, .25f, .25f, .25f}, {8.5f, 7.0f, .1f, .5f, .45f, .45f}, {5.5f, 7.6f, .1f, .55f, .5f, .5f}, {4.5f, 7.6f, .1f, .2f, .2f, .2f});
    }
    /* the bridge on top, and the spine behind it */
    LOFT(1, 2.0f, M_GREY, &BRIDGE, 1, {9, 0, 2.6f, .3f, .2f, .2f}, {7.2f, 0, 3.1f, 1.4f, 1.0f, .8f}, {4, 0, 3.6f, 1.9f, 1.7f, 1.2f}, {0, 0, 3.7f, 1.9f, 1.9f, 1.2f}, {-4, 0, 3.5f, 1.7f, 1.6f, 1.2f},
         {-9, 0, 3.2f, 1.3f, 1.1f, 1.0f}, {-15, 0, 2.8f, .7f, .6f, .6f});
    for (int e = 0; e < 2; e++) {
        float s = e ? 1.0f : -1.0f;
        /* the engines' two housings, wider to the rear, hung a little below; in each a tall bell and a low wide one */
        LOFT(s, 2.3f, M_GREY, &HOUSE, 1, {1.5f, 3.6f, -.4f, .4f, .4f, .4f}, {-.5f, 4.4f, -.5f, 1.7f, 1.6f, 1.6f}, {-4, 5.4f, -.5f, 3.0f, 2.6f, 2.6f}, {-9, 6.3f, -.4f, 4.2f, 3.5f, 3.3f},
             {-14, 6.9f, -.2f, 5.2f, 4.6f, 4.0f}, {-18, 7.2f, 0, 5.5f, 5.0f, 4.2f}, {-20.4f, 7.2f, 0, 5.2f, 4.9f, 4.0f});
        LOFT(s, 2.0f, M_GREY, &TALL, 1, {-17, 5.0f, .6f, 2.0f, 3.8f, 2.6f}, {-20.5f, 5.0f, .9f, 2.6f, 5.2f, 3.6f}, {-24.6f, 5.0f, 1.0f, 2.9f, 6.0f, 4.0f});
        disc(-24.2f, s * 5.0f, 1.0f, 2.55f, 5.5f, 3.6f, 0.5f);
        LOFT(s, 2.0f, M_GREY, &LOWB, 1, {-15, 8.6f, -1.6f, 2.8f, 2.3f, 2.1f}, {-19.5f, 9.6f, -1.9f, 4.0f, 2.8f, 2.5f}, {-22.8f, 10.2f, -2.1f, 4.5f, 3.0f, 2.7f});
        disc(-22.4f, s * 10.2f, -2.1f, 4.05f, 2.6f, 2.3f, 0.5f);
        /* wings: thin, a little swept, gold at their points; the fins over the housings and under them */
        blade(v3(s * 5.8f, -1, -.2f), v3(s * 6.2f, -6.5f, -.4f), v3(s * 18.5f, -4.6f, -.2f), 1.1f, v3(0, 0, 1), 0.78f);
        blade(v3(s * 7.5f, -13, 3.6f), v3(s * 7.9f, -20, 3.6f), v3(s * 13.6f, -22.5f, 11.5f), 1.1f, v3(s * .8f, 0, -.5f), 0.78f);
        blade(v3(s * 8.0f, -15, -2.8f), v3(s * 8.4f, -19.5f, -2.8f), v3(s * 11.5f, -23.0f, -7.0f), .5f, v3(s * .8f, 0, .5f), 0.65f);
    }
    LOFT(1, 2.0f, M_GREY, &MID, 1, {-18, 0, -1.2f, 1.3f, 1.2f, 1.2f}, {-22, 0, -1.3f, 1.5f, 1.3f, 1.3f});   /* the small bell between them, the tall fin */
    disc(-21.6f, 0, -1.3f, 1.2f, 1.05f, 1.05f, 0.3f);
    blade(v3(0, -5, 4.6f), v3(0, -12.5f, 3.9f), v3(0, -13.4f, 17.0f), 1.0f, v3(1, 0, 0), 0.78f);
    blade(v3(0, 4, -2.8f), v3(0, -2, -3.0f), v3(0, -3.5f, -7.0f), .45f, v3(1, 0, 0), 0.6f);
    return 1;
}

#define SHIP_W 400                               /* the most of it there is ever to draw, in the game's pixels */
#define SHIP_H 300
#define SF 3                                     /* (each three times as fine, to begin with) */
static SDL_Texture *t_ship;
static struct { float z[SHIP_H * SF][SHIP_W * SF]; uint16_t t[SHIP_H * SF][SHIP_W * SF]; float b[SHIP_H * SF][SHIP_W * SF][2]; } *zb;
typedef struct { V3 at, ahead, up; float roll, size, glow, dark; V3 sun; } Ship;   /* where; which way its nose points; leaning; its engines; how much of the light is gone */
static void ship_ways(const Ship *s, V3 *r, V3 *f, V3 *u) {
    *f = unit(s->ahead);
    V3 r0 = unit(cross(s->up, *f)), u0 = cross(*f, r0);
    *r = sub(mul(r0, cosf(s->roll)), mul(u0, sinf(s->roll)));
    *u = add(mul(r0, sinf(s->roll)), mul(u0, cosf(s->roll)));
}
static V3 ship_at(const Ship *s, float x, float y, float z) {   /* a place on it, out there */
    V3 r, f, u;
    ship_ways(s, &r, &f, &u);
    return add(s->at, mul(add(add(mul(r, x), mul(f, y)), mul(u, z)), s->size));
}
static float ramp_at(float v, int n, int x, int y) {
    static const float B2[2][2] = {{-0.375f, 0.125f}, {0.375f, -0.125f}};
    float i = floorf(v * (float)n + B2[y & 1][x & 1] * 0.34f);
    return i < 0 ? 0 : i > (float)(n - 1) ? (float)(n - 1) : i;
}
static void ship(const Ship *s) {
    float S = S_();
    V3 r, f, u;
    if (!zb || !t_ship) return;
    ship_ways(s, &r, &f, &u);
    /* its axes as the eye has them: right, away, up */
    const V3 ax[3] = {v3(dot(r, C.r), dot(r, C.f), dot(r, C.u)), v3(dot(f, C.r), dot(f, C.f), dot(f, C.u)), v3(dot(u, C.r), dot(u, C.f), dot(u, C.u))};
    V3 d = sub(s->at, C.p), o = v3(dot(d, C.r), dot(d, C.f), dot(d, C.u)), L = unit(s->sun);
    L = v3(dot(L, C.r), dot(L, C.f), dot(L, C.u));
    float k = C.foc / S * SF, cx = C.cx / S, cy = C.cy / S, wide = 34.0f * s->size;
    if (o.y < 4.0f * s->size) return;
    /* the piece of the picture it is in, in the game's pixels */
    float far = wide / fmaxf(o.y - wide * 0.5f, 3.0f) * C.foc / S, mx = cx + o.x / o.y * C.foc / S, my = cy - o.z / o.y * C.foc / S;
    int W_ = (int)ceilf((float)C.w / S), H_ = (int)ceilf((float)C.h / S);
    int x0 = (int)floorf(mx - far), y0 = (int)floorf(my - far), x1 = (int)ceilf(mx + far), y1 = (int)ceilf(my + far);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W_) x1 = W_;
    if (y1 > H_) y1 = H_;
    if (x1 - x0 > SHIP_W) { x0 = (x0 + x1 - SHIP_W) / 2; x1 = x0 + SHIP_W; }
    if (y1 - y0 > SHIP_H) { y0 = (y0 + y1 - SHIP_H) / 2; y1 = y0 + SHIP_H; }
    int w = x1 - x0, h = y1 - y0;
    if (w < 1 || h < 1) return;
    for (int y = 0; y < h * SF; y++) for (int x = 0; x < w * SF; x++) zb->z[y][x] = 1e9f;
    float ox = (cx - (float)x0) * SF, oy = (cy - (float)y0) * SF;
    for (int i = 0; i < ntri; i++) {
        const Tri *t = &tri_[i];
        float X[3], Y[3], q[3];
        int ok = 1;
        for (int c = 0; c < 3; c++) {
            const float *p = t->p[c];
            float vx_ = o.x + (ax[0].x * p[0] + ax[1].x * p[1] + ax[2].x * p[2]) * s->size, vy = o.y + (ax[0].y * p[0] + ax[1].y * p[1] + ax[2].y * p[2]) * s->size;
            float vz = o.z + (ax[0].z * p[0] + ax[1].z * p[1] + ax[2].z * p[2]) * s->size;
            if (vy < 1.5f * s->size) { ok = 0; break; }
            q[c] = 1.0f / vy; X[c] = ox + vx_ * q[c] * k; Y[c] = oy - vz * q[c] * k;
        }
        if (!ok) continue;
        int tx0 = (int)floorf(fminf(X[0], fminf(X[1], X[2]))), tx1 = (int)ceilf(fmaxf(X[0], fmaxf(X[1], X[2]))), ty0 = (int)floorf(fminf(Y[0], fminf(Y[1], Y[2]))), ty1 = (int)ceilf(fmaxf(Y[0], fmaxf(Y[1], Y[2])));
        if (tx0 < 0) tx0 = 0;
        if (ty0 < 0) ty0 = 0;
        if (tx1 > w * SF) tx1 = w * SF;
        if (ty1 > h * SF) ty1 = h * SF;
        float det = (Y[1] - Y[2]) * (X[0] - X[2]) + (X[2] - X[1]) * (Y[0] - Y[2]);
        if (tx0 >= tx1 || ty0 >= ty1 || fabsf(det) < 1e-9f) continue;
        det = 1.0f / det;
        float ax_ = (Y[1] - Y[2]) * det, bx = (Y[2] - Y[0]) * det;
        for (int y = ty0; y < ty1; y++) {
            float yy = (float)y + 0.5f - Y[2], xx = (float)tx0 + 0.5f - X[2];
            float a = ((Y[1] - Y[2]) * xx + (X[2] - X[1]) * yy) * det, b = ((Y[2] - Y[0]) * xx + (X[0] - X[2]) * yy) * det;
            for (int x = tx0; x < tx1; x++, a += ax_, b += bx) {
                float c = 1.0f - a - b;
                if (a < 0.0f || b < 0.0f || c < 0.0f) continue;
                float z = 1.0f / (a * q[0] + b * q[1] + c * q[2]);
                if (z >= zb->z[y][x]) continue;
                zb->z[y][x] = z; zb->t[y][x] = (uint16_t)i; zb->b[y][x][0] = a * q[0] * z; zb->b[y][x][1] = b * q[1] * z;
            }
        }
    }
    /* each of the game's pixels: what most of it shows, in the light that has */
    static uint32_t out[SHIP_H][SHIP_W];
    static float zm[SHIP_H][SHIP_W], lm[SHIP_H][SHIP_W];
    static uint8_t mm[SHIP_H][SHIP_W], pm[SHIP_H][SHIP_W];
    V3 hv = unit(sub(L, v3(0, 1, 0)));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float lum[SF * SF], cnt[5] = {0};
            uint8_t mt[SF * SF], pt_[SF * SF];
            int any = 0;
            for (int e = 0; e < SF * SF; e++) {
                int yy = y * SF + e / SF, xx = x * SF + e % SF;
                mt[e] = M_NONE;
                if (zb->z[yy][xx] > 1e8f) continue;
                const Tri *t = &tri_[zb->t[yy][xx]];
                float a = zb->b[yy][xx][0], b = zb->b[yy][xx][1], c = 1.0f - a - b, m[3];
                for (int g = 0; g < 3; g++) m[g] = t->n[0][g] * a + t->n[1][g] * b + t->n[2][g] * c;
                V3 n = unit(add(add(mul(ax[0], m[0]), mul(ax[1], m[1])), mul(ax[2], m[2])));
                float st = t->s[0][0] * a + t->s[1][0] * b + t->s[2][0] * c, sv = t->s[0][1] * a + t->s[1][1] * b + t->s[2][1] * c;
                float dif = fmaxf(0.0f, dot(n, L)), sp = fmaxf(0.0f, dot(n, hv)), spec = sp * sp * sp; spec *= spec; spec *= spec * spec;
                float rim = fmaxf(0.0f, 1.0f + n.y), fill = fmaxf(0.0f, 0.25f * n.x - 0.62f * n.y + 0.74f * n.z);
                float metal = 0.5f + 0.5f * sinf(n.z * 7.5f + n.x * 3.1f + (float)t->part * 1.3f);   /* (the streaks polished metal shows) */
                float l = 0.11f + 0.52f * powf(dif, 1.1f) + 0.26f * fill + 0.6f * spec + (n.z > -0.2f ? 0.12f * rim * rim * rim : 0.0f);
                l = l * (0.74f + 0.42f * metal) + (metal > 0.93f && fill > 0.25f ? 0.16f : 0.0f);
                if (t->mat == M_GOLD || t->fin) l = fmaxf(l, 0.42f + 0.5f * dif);
                /* plates: no two quite the same grey, and lines between them */
                float pi_ = floorf(st / 3.1f), qj = sv * 1.5f + 0.37f * pi_, tone = sinf(pi_ * 12.9898f + floorf(qj) * 78.233f + (float)t->part * 37.7f) * 43758.5453f;
                tone -= floorf(tone);
                l *= 0.88f + 0.24f * tone;
                if (t->mat == M_GREY && (st / 3.1f - pi_ < 0.07f || qj - floorf(qj) < 0.07f)) l *= 0.62f;
                lum[e] = t->mat == M_GLOW ? st : l * (1.0f - s->dark); mt[e] = t->mat; pt_[e] = t->part; any++;
                cnt[t->mat] += t->mat == M_GLOW ? 1.2f : t->mat == M_GOLD ? 1.15f : 1.0f;
            }
            mm[y][x] = M_NONE; pm[y][x] = 0; zm[y][x] = 1e9f;
            if ((float)any < 0.45f * SF * SF) continue;
            int best = 0;
            for (int g = 1; g < 4; g++) if (cnt[g] > cnt[best]) best = g;
            float l = 0, z = 0; int nn = 0, p = 0;
            for (int e = SF * SF - 1; e >= 0; e--) if (mt[e] == best) { l += lum[e]; z += zb->z[y * SF + e / SF][x * SF + e % SF]; nn++; p = pt_[e]; }
            mm[y][x] = (uint8_t)best; pm[y][x] = (uint8_t)p; zm[y][x] = z / (float)nn; lm[y][x] = l / (float)nn;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int m = mm[y][x], X = x + x0, Y = y + y0;
            if (m == M_NONE) { out[y][x] = 0; continue; }
            float l = fmaxf(0.0f, fminf(1.2f, lm[y][x]));
            uint32_t c;
            if (m == M_GLOW) {
                static const float B2[2][2] = {{-0.06f, 0.02f}, {0.06f, -0.02f}};
                float q = l + B2[Y & 1][X & 1];  /* (l: how far out from its middle) */
                int v = q > 0.90f ? 1 : q > 0.76f ? 2 : q > 0.34f * (s->glow - 0.6f) ? 3 : 4;
                if (s->glow < 0.35f && v > 1) v = 1;
                c = s->glow < 0.05f ? SHIP_GREY[0] : SHIP_GLOW[v];
            } else {
                c = m == M_GOLD ? SHIP_GOLD[(int)ramp_at(l * 1.15f + 0.1f * (1.0f - s->dark), 4, X, Y)] : m == M_RED ? SHIP_RED[(int)ramp_at(l * 1.1f + 0.15f * (1.0f - s->dark), 3, X, Y)] : SHIP_GREY[(int)ramp_at(l * 1.02f, 7, X, Y)];
                int edge = 0;                    /* a dark line where one part stands before another, on the farther */
                static const int D[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (int e = 0; e < 4; e++) {
                    int xx = x + D[e][0], yy = y + D[e][1];
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h || mm[yy][xx] == M_NONE) continue;
                    edge |= pm[yy][xx] != pm[y][x] && zm[y][x] - zm[yy][xx] > 1.0f * s->size;
                }
                if (edge) c = (uint32_t)((float)(c >> 16 & 255) * 0.35f) / 36 * 36 << 16 | (uint32_t)((float)(c >> 8 & 255) * 0.35f) / 36 * 36 << 8 | (uint32_t)((float)(c & 255) * 0.35f) / 36 * 36;
            }
            out[y][x] = 0xFF000000u | c;
        }
    SDL_Rect up = {0, 0, w, h};
    SDL_UpdateTexture(t_ship, &up, out, SHIP_W * 4);
    SDL_FRect from = {0, 0, (float)w, (float)h}, to = {(float)x0 * S, (float)y0 * S, (float)w * S, (float)h * S};
    SDL_SetTextureBlendMode(t_ship, SDL_BLENDMODE_BLEND);
    SDL_RenderTexture(R, t_ship, &from, &to);
}
/* its engines' fire, and the light about them: before it is drawn (seen from ahead) or after (from behind) */
static const float BELL[5][5] = {{-5.0f, -24.6f, 1.6f, 2.6f, 4.6f}, {5.0f, -24.6f, 1.6f, 2.6f, 4.6f}, {-10.2f, -22.8f, -2.1f, 4.0f, 2.5f}, {10.2f, -22.8f, -2.1f, 4.0f, 2.5f}, {0.0f, -22.0f, -1.3f, 1.2f, 1.1f}};
static void ship_fire(const Ship *s, float long_, float a, float t, int over) {   /* over: what of it lies between us and the ship */
    V3 r, f, u;
    ship_ways(s, &r, &f, &u);
    float x, y, z, rear = ss(0.35f, 0.85f, dot(f, unit(sub(s->at, C.p))));
    a *= over ? rear : 1.0f - 0.8f * rear;
    if (a <= 0.003f) return;
    for (int b = 0; b < 5; b++) {
        float flick = 0.86f + 0.14f * sinf(t * 61.0f + (float)b * 2.4f) * sinf(t * 37.0f + (float)b), ln = long_ * flick * (b == 4 ? 0.4f : 1.0f);
        for (int i = 0; i < 12; i++) {
            float q = (float)i / 11.0f, w = (BELL[b][3] + BELL[b][4]) * 0.5f * (1.0f - 0.80f * q);
            if (!project(ship_at(s, BELL[b][0], BELL[b][1] - ln * q, BELL[b][2]), &x, &y, &z)) continue;
            float px = w * s->size * C.foc / z;
            spot(x, y, px * 1.5f, (Rgb){mix(0.55f, 0.05f, q), mix(1.0f, 0.55f, q), 1.0f}, a * 0.50f * powf(1.0f - q, 1.3f));
        }
        if (project(ship_at(s, BELL[b][0], BELL[b][1] - 0.6f, BELL[b][2]), &x, &y, &z)) {
            float px = (BELL[b][3] + BELL[b][4]) * 0.5f * s->size * C.foc / z, back = c01(0.35f - dot(f, unit(sub(s->at, C.p))) * -0.65f);
            spot(x, y, px * 3.2f, (Rgb){0.10f, 0.75f, 1.0f}, a * 0.30f * back);
        }
    }
}

static void burning(const Ship *s, float long_, float a, float t) {
    ship_fire(s, long_, a, t, 0);
    ship(s);
    ship_fire(s, long_, a, t, 1);
}

/* ------------------------------------------------------------------ where everything is
 * The game's own chart is a drawing of circles seen from a little over the plane they lie in: measured on it, the two
 * great orbits are seen from 17.4 degrees over their plane, leaning by 29.9; the belt is a ring in a plane of its own; and the
 * fourth world's way is a parabola. So each is put back where it must be to look so from there. */
#define KU 9.0f                                  /* our units to one of the chart's pixels (Algol: 60) */
#define SUN_X 112.0f                             /* Algol, on the chart */
#define SUN_Y 105.0f
#define BALL 40.0f                               /* a world, as large as it is drawn here */
#define SKY_AZ 0.0f                              /* how the sky lies: its Milky Way runs down across the flight, as the game's does */
#define SKY_EL -22.0f
static struct { V3 r, u, f; } CH;                /* the chart's camera, as the plane of the orbits has it (y: out of that plane) */
static V3 ring_o[3], ring_x[3], ring_y[3]; static float ring_r[3];   /* Motavia's way round, Dezolis's, the belt */
static V3 at_[VWORLDS];                          /* the worlds */
#define COMET 96
static V3 comet[COMET], comet_up;                /* Rykros' way, and the way out of its plane */

static V3 chart_on(float x, float y, V3 o, V3 n) {   /* what is at x, y of the chart, in the plane through o square to n */
    V3 p = add(mul(CH.r, (x - SUN_X) * KU), mul(CH.u, (SUN_Y - y) * KU));
    return add(p, mul(CH.f, dot(sub(o, p), n) / dot(CH.f, n)));
}
static void ring_from(int i, float cx, float cy, float a, V3 n) {
    V3 o = v3(0, 0, 0);
    ring_o[i] = chart_on(cx, cy, o, n);
    ring_r[i] = a * KU;
    ring_x[i] = unit(cross(n, fabsf(n.x) < 0.9f ? v3(1, 0, 0) : v3(0, 0, 1)));
    ring_y[i] = cross(n, ring_x[i]);
}
static void voyage_places(void) {
    const float el = 17.4f * PI / 180.0f, lean = 29.9f * PI / 180.0f, ce = cosf(el), se = sinf(el), cl = cosf(lean), sl = sinf(lean);
    /* X: along the orbits' long side on the chart, Y out of their plane, Z away: how each lies across, up and into it */
    V3 X = v3(cl, -sl, 0), Y = v3(sl * ce, cl * ce, -se), Z = cross(X, Y);
    CH.r = v3(X.x, Y.x, Z.x); CH.u = v3(X.y, Y.y, Z.y); CH.f = v3(X.z, Y.z, Z.z);
    V3 up = v3(0, 1, 0), o = v3(0, 0, 0);
    ring_from(0, 113.2f, 106.9f, 62.9f, up);
    ring_from(1, 112.0f, 108.7f, 87.7f, up);
    V3 bn = v3(-0.848f * 0.784f, 0.530f * 0.784f, -0.620f);   /* (the belt's plane: across, up, away) */
    bn = unit(add(add(mul(CH.r, bn.x), mul(CH.u, bn.y)), mul(CH.f, bn.z)));
    ring_from(2, 119.5f, 94.9f, 28.5f, bn);
    static const struct { int w, ring; float x, y; } ON[4] = {{VW_MOTAVIA, 0, 140.1f, 139.1f}, {VW_ZELAN, 0, 80.8f, 72.5f}, {VW_DEZOLIS, 1, 52.0f, 60.1f}, {VW_KURAN, 1, 59.6f, 104.3f}};
    for (int i = 0; i < 4; i++) {                /* (on their ways exactly) */
        V3 p = sub(chart_on(ON[i].x, ON[i].y, o, up), ring_o[ON[i].ring]);
        at_[ON[i].w] = add(ring_o[ON[i].ring], mul(unit(p), ring_r[ON[i].ring]));
    }
    V3 rn = v3(0.20f, 0.63f, -0.75f);            /* (Rykros' plane: a third of the way over, from theirs) */
    rn = unit(add(add(mul(CH.r, rn.x), mul(CH.u, rn.y)), mul(CH.f, rn.z)));
    at_[VW_RYKROS] = chart_on(101.0f, 48.0f, o, rn);
    comet_up = rn;
    at_[VW_CASTLE] = add(ring_o[2], mul(unit(sub(chart_on(127.0f, 100.0f, ring_o[2], bn), ring_o[2])), ring_r[2]));
    /* its way: along the parabola measured on the chart, from past its upper edge round Algol and out again */
    static const float A = 0.00085602f, B = 0.00091978f, D = 0.00051675f, E = -0.02930511f, F = 0.02989277f;
    float al = sqrtf(A), be = sqrtf(D), l = sqrtf(al * al + be * be);   /* (al x + be y)^2 + E x + F y = 1; its axis lies along (be, -al) */
    (void)B;
    for (int i = 0; i < COMET; i++) {
        float s = -84.0f + 176.0f * (float)i / (COMET - 1);   /* across the axis */
        float ex = al / l, ey = be / l, fx = be / l, fy = -al / l;   /* across it; along it */
        float v = (1.0f - (s * l) * (s * l) - (E * ex + F * ey) * s) / (E * fx + F * fy);
        comet[i] = chart_on(SUN_X + ex * s + fx * v, SUN_Y + ey * s + fy * v, o, rn);
    }
}

/* ------------------------------------------------------------------ its worlds, wherever they stand */
static SDL_Texture *t_vmap[3][6], *t_near[3][2], *t_air[3], *t_orb, *t_sat[3], *t_small[2];
static int sat_w[3], sat_h[3], orb_w, orb_h;
/* a picture standing there, upright to us, `wide` of our units across */
static void board(SDL_Texture *t, V3 at, float wide, float asp, float lum, float a) {
    float x, y, z;
    if (!t || a <= 0.0f || !project(at, &x, &y, &z)) return;
    float w = wide * C.foc / z * 0.5f, h = w * asp;
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureColorModFloat(t, lum, lum, lum);
    SDL_SetTextureAlphaModFloat(t, a);
    SDL_FRect d = {x - w, y - h, w * 2.0f, h * 2.0f};
    SDL_RenderTexture(R, t, NULL, &d);
}
/* Rykros: the game's own picture of it from space, on the half of a ball that faces us */
static void orb(V3 o, float r, float turn, float day) {
    int n = cap_make(o, r);
    static float how[NS * 2];
    if (!n) return;
    V3 a = spin(cap.a, C.u, turn), e = unit(cross(C.u, mul(a, -1.0f))), up = cross(mul(a, -1.0f), e);
    for (int i = 0; i < n; i++) {
        float x = dot(pt[i].n, e), y = dot(pt[i].n, up);
        vx[i].tex_coord.x = 0.5f + 0.475f * x; vx[i].tex_coord.y = 0.5f - 0.475f * y;
        vx[i].color = (SDL_FColor){day, day, day, pt[i].edge};
    }
    draw(t_orb, SDL_BLENDMODE_BLEND, n);
    for (int j = 0; j < NS * 2; j++) how[j] = 0.75f * day;
    skirt(0.985f, 1.035f, 1.4f, (Rgb){0.60f, 1.0f, 0.82f}, how, 0.35f, SDL_BLENDMODE_BLEND);
    skirt(0.985f, 1.120f, 2.3f, (Rgb){0.20f, 0.95f, 0.70f}, how, 0.45f, SDL_BLENDMODE_ADD);
}
/* any of them; sun: the way its light comes from; how: how much of it there is */
static void a_world(int w, V3 at, float r, V3 sun, float t, float how) {
    if (w == VW_RYKROS) orb(at, r, 0.5f * sinf(t * 0.21f), how);
    else if (w >= VW_ZELAN) board(t_sat[w - VW_ZELAN], at, r * (w == VW_CASTLE ? 3.5f : 2.3f), (float)sat_h[w - VW_ZELAN] / (float)sat_w[w - VW_ZELAN], how, 1.0f);
    else {
        Globe g = w == VW_MOTAVIA ? g_motavia(at, r, sun, t) : g_dezolis(at, r, sun, t);
        V3 e = unit(sub(C.p, at));               /* (the picture has no other side: it is laid on from the side we see, and rolls as we go round) */
        g.up = e; g.turned = w == VW_MOTAVIA ? 14.0f : -17.0f;
        g.sx -= g.k * atan2f(e.x, e.z); g.sy -= g.k * asinf(e.y);
        g.map = t_vmap[w]; g.levels = 6; g.day = how;
        globe(&g);
    }
}
static V3 lit_from(V3 at) {                      /* the light on it: from Algol's side of the picture, and a little from ours (what we see of it is lit) */
    V3 s = unit(sub(v3(0, 0, 0), at));
    V3 flat = sub(s, mul(C.f, dot(s, C.f)));
    return unit(add(mul(unit(flat), 0.86f), mul(C.f, -0.52f)));
}
static void small_star(float t) {                /* Algol, from far off */
    SDL_Texture *was[2] = {t_fire[0], t_fire[1]};
    t_fire[0] = t_small[0]; t_fire[1] = t_small[1];
    algol(t);
    t_fire[0] = was[0]; t_fire[1] = was[1];
}

/* ------------------------------------------------------------------ the star chart
 * It opens where the game's own chart was drawn from; then the view goes round Algol to whichever world the cursor is on,
 * that world before us, Algol and the others beyond it. */
enum { Q_AZ, Q_R, Q_EL, Q_SX, Q_SY, Q_ROLL, Q_FOC, QN };   /* where we are (round Algol, how far, how high over the plane); where Algol is on the game's picture; leaning; how long the lens is */
typedef struct { float q[QN]; } View;
static struct { View at; float v[QN]; int f, to, from, on; float seen[VWORLDS], push, ride; } ch;
#define MID_X 124.0f                             /* what is straight ahead: here on the game's picture (its windows are to the right and below) */
#define MID_Y 98.0f
static V3 pix_way(float x, float y, float foc) { return unit(v3((x - MID_X) / foc, (MID_Y - y) / foc, 1.0f)); }   /* a point of the picture: across, up, ahead */
static V3 turned(V3 v, V3 a, V3 b) {             /* v, turned the shortest way that takes a to b */
    V3 x = cross(a, b);
    float s = len(x), c = dot(a, b);
    if (s < 1e-6f) return v;
    x = mul(x, 1.0f / s);
    return add(add(mul(v, c), mul(cross(x, v), s)), mul(x, dot(x, v) * (1.0f - c)));
}
static V3 round_way(float az, float el) { return v3(cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az)); }
static void level(V3 f, V3 *r, V3 *u) { *r = unit(cross(v3(0, 1, 0), f)); *u = cross(f, *r); }
static void view_set(const View *w) {            /* the camera there */
    const float *q = w->q;
    float foc = TF * expf(q[Q_FOC]);
    C.foc = foc * ((float)C.foc / TF);           /* (C.foc is the plain lens as it comes) */
    C.p = mul(round_way(q[Q_AZ], q[Q_EL]), expf(q[Q_R]));
    V3 f = unit(mul(C.p, -1.0f)), r, u, s = pix_way(q[Q_SX], q[Q_SY], foc), z = v3(0, 0, 1);
    level(f, &r, &u);
    V3 r1 = add(mul(r, cosf(q[Q_ROLL])), mul(u, sinf(q[Q_ROLL]))), u1 = sub(mul(u, cosf(q[Q_ROLL])), mul(r, sinf(q[Q_ROLL])));
    V3 a = turned(v3(1, 0, 0), s, z), b = turned(v3(0, 1, 0), s, z), c = turned(z, s, z);
    C.r = add(add(mul(r1, a.x), mul(u1, a.y)), mul(f, a.z));
    C.u = add(add(mul(r1, b.x), mul(u1, b.y)), mul(f, b.z));
    C.f = add(add(mul(r1, c.x), mul(u1, c.y)), mul(f, c.z));
}
static float roll_of(V3 r, V3 u, V3 f, V3 p, V3 s) {   /* how a camera that has Algol at s leans, by view_set's reckoning */
    V3 z = v3(0, 0, 1), e = turned(v3(1, 0, 0), z, s), f0 = unit(mul(p, -1.0f)), r0, u0;
    V3 r1 = add(add(mul(r, e.x), mul(u, e.y)), mul(f, e.z));
    level(f0, &r0, &u0);
    return atan2f(dot(r1, u0), dot(r1, r0));
}
static View view_chart(void) {                   /* where the game's chart was drawn from (a longer lens: it is a flat drawing) */
    const float lens = 2.2f, d = TF * lens * KU;
    View w;
    V3 s = pix_way(SUN_X, SUN_Y, TF * lens), z = v3(0, 0, 1), r = CH.r, u = CH.u, f = CH.f;
    (void)z;
    V3 p = mul(add(add(mul(r, s.x), mul(u, s.y)), mul(f, s.z)), -d);
    w.q[Q_AZ] = atan2f(p.x, p.z); w.q[Q_R] = logf(d); w.q[Q_EL] = asinf(p.y / d); w.q[Q_SX] = SUN_X; w.q[Q_SY] = SUN_Y;
    w.q[Q_ROLL] = roll_of(r, u, f, p, s); w.q[Q_FOC] = logf(lens);
    return w;
}
/* before a world: it at wx, wy of the picture and big (its half) there; Algol at sx, sy; the plane it goes round in (up: out of it) seen from el over it */
static View view_of(int w, float wx, float wy, float big, float sx, float sy, float el, V3 up) {
    V3 W_ = at_[w], a = pix_way(wx, wy, TF), b = pix_way(sx, sy, TF);
    float d = BALL * TF / big, c = dot(a, b), R2 = dot(W_, W_), z = d * c + sqrtf(fmaxf(0.0f, d * d * c * c - d * d + R2));
    V3 to = unit(sub(mul(b, z), mul(a, d))), way_ = unit(mul(W_, -1.0f));   /* from it to Algol: as we see it, and out there */
    /* the way out of the plane, as we see it: square to that, and leaning to us by el */
    float tilt = dot(way_, up), se = sinf(el);   /* (its own height over the plane: Rykros) */
    float L2 = to.x * to.x + to.y * to.y, need = tilt + to.z * se;   /* to.n = tilt, n.z = -se */
    float bx = to.x * need / L2, by = to.y * need / L2, rest = 1.0f - se * se - bx * bx - by * by, l = sqrtf(L2);
    float k = rest > 0.0f ? sqrtf(rest) : 0.0f;
    V3 n0 = unit(v3(bx - to.y / l * k, by + to.x / l * k, -se)), n1 = unit(v3(bx + to.y / l * k, by - to.x / l * k, -se)), n = n0.y > n1.y ? n0 : n1;   /* (the way up is up) */
    /* two of its ways as seen and as they are: that is where the camera stands */
    V3 s0 = to, s1 = unit(sub(n, mul(to, dot(n, to)))), s2 = cross(s0, s1), w0 = way_, w1 = unit(sub(up, mul(way_, dot(up, way_)))), w2 = cross(w0, w1);
    V3 r = add(add(mul(w0, s0.x), mul(w1, s1.x)), mul(w2, s2.x)), u = add(add(mul(w0, s0.y), mul(w1, s1.y)), mul(w2, s2.y)), f = add(add(mul(w0, s0.z), mul(w1, s1.z)), mul(w2, s2.z));
    V3 p = sub(W_, mul(add(add(mul(r, a.x), mul(u, a.y)), mul(f, a.z)), d));
    View q;
    float pl = len(p);
    q.q[Q_AZ] = atan2f(p.x, p.z); q.q[Q_R] = logf(pl); q.q[Q_EL] = asinf(p.y / pl); q.q[Q_SX] = sx; q.q[Q_SY] = sy;
    q.q[Q_ROLL] = roll_of(r, u, f, p, b); q.q[Q_FOC] = 0.0f;
    return q;
}
static void spring(float *x, float *v, float to, float w) {   /* one sixtieth of a second nearer, without a jolt */
    const float dt = 1.0f / 60.0f;
    float d = *x - to, g = (*v + w * d) * dt, e = expf(-w * dt);
    *x = to + (d + g) * e;
    *v = (*v - w * g) * e;
}
#define CHART_HOLD 34                            /* pictures it stays as the game drew it */
static void chart_step(const Voyage *v) {
    View to;
    if (ch.f < CHART_HOLD || v->to < 0) to = view_chart();
    else {
        int big = v->to >= VW_ZELAN;
        float in = 1.0f + 0.30f * ch.push;
        to = view_of(v->to, 84.0f, big ? 104.0f : 106.0f, (big ? 27.0f : v->to == VW_RYKROS ? 27.0f : 31.0f) * in, 158.0f, 50.0f, (v->to == VW_RYKROS ? 24.0f : 15.0f) * PI / 180.0f, v->to == VW_RYKROS ? comet_up : v3(0, 1, 0));
    }
    float half = floorf((ch.at.q[Q_AZ] - to.q[Q_AZ]) / (2.0f * PI) + 0.5f);
    to.q[Q_AZ] += half * 2.0f * PI;              /* (the shorter way round) */
    half = floorf((ch.at.q[Q_ROLL] - to.q[Q_ROLL]) / (2.0f * PI) + 0.5f);
    to.q[Q_ROLL] += half * 2.0f * PI;
    for (int i = 0; i < QN; i++) spring(&ch.at.q[i], &ch.v[i], to.q[i], v->chosen ? 3.0f : 4.4f);
    for (int w = 0; w < VWORLDS; w++) ch.seen[w] += ((w == v->to && ch.f >= CHART_HOLD ? 1.0f : 0.0f) - ch.seen[w]) * 0.10f;
    if (v->chosen) { ch.push = fminf(1.0f, ch.push + 1.0f / 110.0f); ch.ride += 1.0f / 60.0f; }
    ch.f++;
}
static V3 course(V3 a, V3 b, float u) {          /* the way from one to another: bent aside where Algol is, and a little over the plane */
    V3 d = sub(b, a), p = add(a, mul(d, u)), q = add(a, mul(d, c01(-dot(a, d) / fmaxf(1.0f, dot(d, d)))));
    float near_ = len(q), hump = 4.0f * u * (1.0f - u), push = fmaxf(0.0f, 210.0f - near_);
    V3 way_ = near_ > 1.0f ? mul(q, 1.0f / near_) : unit(cross(d, v3(0, 1, 0)));
    return add(add(p, mul(way_, push * hump * (2.0f - hump))), v3(0, 34.0f * hump, 0));
}
static void dot_quad(float x, float y, float w, Rgb c, float a) {
    if (fn_ + 4 > FLAT_V || a <= 0.0f) return;
    int b = fn_;
    for (int e = 0; e < 4; e++) {
        SDL_Vertex *q = &fv[fn_++];
        q->position.x = x + (e & 1 ? w : -w); q->position.y = y + (e & 2 ? w : -w);
        q->tex_coord.x = q->tex_coord.y = 0;
        q->color = (SDL_FColor){c.r, c.g, c.b, c01(a)};
    }
    fi[fk++] = b; fi[fk++] = b + 1; fi[fk++] = b + 3; fi[fk++] = b; fi[fk++] = b + 3; fi[fk++] = b + 2;
}
static void orbit(int i, float t) {              /* a world's way round: brighter on our side, as the chart has it */
    static V3 p[200];
    static float a[200];
    const int n = 180;
    float far = len(sub(ring_o[i], C.p));
    (void)t;
    for (int k = 0; k < n; k++) {
        float th = 2.0f * PI * (float)k / (float)(n - 1);
        p[k] = add(ring_o[i], add(mul(ring_x[i], ring_r[i] * cosf(th)), mul(ring_y[i], ring_r[i] * sinf(th))));
        float d = (far - len(sub(p[k], C.p))) / ring_r[i];
        a[k] = 0.42f + 0.38f * ss(-0.8f, 0.8f, d);
    }
    line3(p, a, n, 0.40f * S_(), (Rgb){0.74f, 0.76f, 0.84f});
}
static void belt_dots(float t) {
    enum { N = 300 };
    for (uint32_t i = 0; i < N; i++) {
        float th = ((float)i + 0.7f * rnd(i, 1201)) / N * 2.0f * PI + t * 0.02f, r = ring_r[2] * (1.0f + 0.075f * (rnd(i, 1202) + rnd(i, 1203) - 1.0f)), up = 10.0f * (rnd(i, 1204) + rnd(i, 1205) - 1.0f), x, y, z;
        V3 n = cross(ring_x[2], ring_y[2]), q = add(add(ring_o[2], add(mul(ring_x[2], r * cosf(th)), mul(ring_y[2], r * sinf(th)))), mul(n, up));
        if (!project(q, &x, &y, &z)) continue;
        float m = rnd(i, 1206), w = fmaxf(0.42f * S_(), (1.0f + 3.4f * m * m) * C.foc / z);
        float v = 0.40f + 0.60f * rnd(i, 1207);
        dot_quad(x, y, w, (Rgb){0.86f * v, 0.86f * v, 0.46f * v}, 0.95f);
    }
}
static void chart_grid(float a) {                /* the chart's squares, laid out under it all */
    enum { L = 6, SEG = 24 };
    const float one = 24.0f * KU, most = one * L;
    static V3 p[SEG + 1];
    static float al[SEG + 1];
    for (int side = 0; side < 2; side++)
        for (int i = -L; i <= L; i++) {
            for (int k = 0; k <= SEG; k++) {
                float u = ((float)k / SEG * 2.0f - 1.0f) * most, w = (float)i * one;
                p[k] = side ? v3(u, -14.0f, w) : v3(w, -14.0f, u);
                al[k] = a * ss(1.0f, 0.55f, sqrtf(u * u + w * w) / most);
            }
            line3(p, al, SEG + 1, 0.34f * S_(), (Rgb){0.05f, 0.24f, 0.62f});
        }
}
static void ring_mark(V3 at, float r, float t, float a, int chosen) {   /* round the world the cursor is on */
    float x, y, z;
    if (a <= 0.01f || !project(at, &x, &y, &z)) return;
    float px = r * C.foc / z, w = 0.55f * S_();
    static V3 p[40];
    static float al[40];
    for (int q = 0; q < 4; q++) {
        float half = mix(0.52f, PI * 0.25f, chosen ? 1.0f : 0.0f), mid = PI * 0.25f + (float)q * PI * 0.5f + t * 0.35f;
        for (int k = 0; k < 24; k++) {
            float th = mid - half + 2.0f * half * (float)k / 23.0f;
            p[k] = add(at, mul(add(mul(C.r, cosf(th)), mul(C.u, sinf(th))), r));
            al[k] = a;
        }
        line3(p, al, 24, w, (Rgb){0.40f, 1.0f, 1.0f});
    }
    (void)px;
}
static void course_dots(const Voyage *v, float t, float opened, float sun_z, int near_) {
    enum { D = 46 };
    V3 a = at_[v->from], b = at_[v->to];
    for (int i = 0; i < D; i++) {
        float s = fmodf((float)i + t * (v->chosen ? 5.0f : 1.6f), (float)D) / D, e = s + 0.55f / D;
        V3 p[3] = {course(a, b, s), course(a, b, (s + e) * 0.5f), course(a, b, fminf(1.0f, e))};
        float k = opened * ch.seen[v->to] * (v->chosen ? 1.0f : 0.80f) * ss(0.03f, 0.10f, s) * ss(0.97f, 0.90f, e), al[3] = {k, k, k};
        if ((dot(sub(p[1], C.p), C.f) < sun_z) != near_) continue;
        line3(p, al, 3, (v->chosen ? 0.62f : 0.45f) * S_(), (Rgb){0.45f, 1.0f, 1.0f});
    }
    flat_draw(NULL, SDL_BLENDMODE_BLEND);
}
typedef struct { float d; int i; } Far;          /* how far off, and which */
static void far_first(Far *o, int j) {           /* the jth put in its place among those before it, the farthest first */
    for (; j > 0 && o[j].d > o[j - 1].d; j--) { Far q = o[j]; o[j] = o[j - 1]; o[j - 1] = q; }
}
static void chart_shot(const Voyage *v) {
    float t = (float)ch.f / 60.0f, plain = C.foc;
    view_set(&ch.at);
    float opened = ss((float)CHART_HOLD - 10.0f, (float)CHART_HOLD + 40.0f, (float)ch.f);
    dome(0.44f, 40.0f, 12.0f); stars(0.90f);
    chart_grid(0.40f);
    flat_draw(NULL, SDL_BLENDMODE_ADD);
    orbit(0, t); orbit(1, t);
    int ryk = v->shown >> VW_RYKROS & 1;
    if (ryk) {
        static float al[COMET];
        for (int i = 0; i < COMET; i++) al[i] = 0.95f * ss(0.0f, 8.0f, (float)i) * ss((float)COMET - 1.0f, (float)COMET - 9.0f, (float)i);
        line3(comet, al, COMET, 0.45f * S_(), (Rgb){1.0f, 0.30f, 0.06f});
    }
    flat_draw(NULL, SDL_BLENDMODE_BLEND);
    belt_dots(t);
    flat_draw(NULL, SDL_BLENDMODE_BLEND);
    /* from where we are to where the cursor is: what of the way lies beyond Algol now, the rest after it */
    int here = v->from >= 0 && v->from < VWORLDS && v->from != v->to;
    float sun_z = dot(sub(v3(0, 0, 0), C.p), C.f);
    if (here && v->to >= 0) course_dots(v, t, opened, sun_z, 0);
    /* the farthest first */
    Far o[VWORLDS + 2];
    int n = 0;
    for (int w = 0; w < VWORLDS; w++) if (v->shown >> w & 1) { o[n].d = dot(sub(at_[w], C.p), C.f); o[n++].i = w; }
    o[n].d = dot(sub(v3(0, 0, 0), C.p), C.f); o[n++].i = VWORLDS;
    for (int i = 1; i < n; i++) far_first(o, i);
    for (int i = 0; i < n; i++) {
        int w = o[i].i;
        if (w == VWORLDS) {
            small_star(t);
            if (here && v->to >= 0) course_dots(v, t, opened, sun_z, 1);
            continue;
        }
        float r = w >= VW_ZELAN ? BALL * 0.92f : BALL, mark = ch.seen[w] * opened;
        a_world(w, at_[w], r, lit_from(at_[w]), t, 1.0f);
        ring_mark(at_[w], BALL * (w == VW_CASTLE ? 1.95f : 1.42f), t, mark * (v->chosen ? 1.0f : 0.62f + 0.30f * sinf(t * 2.0f * PI * 1.9f)), v->chosen > 0);
        flat_draw(NULL, SDL_BLENDMODE_BLEND);
        if (here && w == v->from) {              /* we: beside it, our nose to where the cursor points */
            float go_ = ch.ride > 0.0f ? 0.07f * ch.ride * ch.ride : 0.0f;
            V3 a = at_[w], b = v->to >= 0 ? at_[v->to] : v3(0, 0, 0), p = course(a, b, 0.10f + go_), q = course(a, b, 0.12f + go_);
            Ship s = {add(p, v3(0, 8.0f, 0)), sub(q, p), v3(0, 1, 0), 0.0f, 2.3f, 1.1f, 0.0f, add(lit_from(p), v3(0, 0.6f, 0))};
            float x, y, z;
            if (project(s.at, &x, &y, &z)) {     /* (from far off: a light that comes and goes) */
                if (55.0f * s.size * C.foc / z > 13.0f * S_()) ship(&s);
                else spot(x, y, 3.2f * S_(), (Rgb){0.35f, 1.0f, 1.0f}, 0.55f + 0.45f * sinf(t * 2.0f * PI * 1.9f));
            }
        }
    }
    C.foc = plain;
}

/* ------------------------------------------------------------------ the flight
 * One picture of it all: the world we leave behind the ship as it comes to us, past us, and then from behind it what the
 * game has always shown here -- the world we go to, ahead and to the right, nearer and nearer. */
static const WKey FLY_WAY[] = {                  /* the ship at 0, its nose along z */
    {-0.3f,  25.0f, -11.5f, 162.0f,   2.0f,  3.0f,   0.0f,  -4.0f},
    {0.70f,  36.0f,  -8.0f,  92.0f,   1.0f,  2.0f,   0.0f,  -5.0f},
    {1.25f,  52.0f,  -1.0f,  34.0f,   0.0f,  1.0f,   0.0f,  -3.0f},
    {1.75f,  57.0f,   5.0f, -20.0f,   2.0f,  1.0f,  10.0f,   3.0f},
    {2.25f,  44.0f,   9.0f, -62.0f,   9.0f,  2.0f,  34.0f,   6.0f},
    {2.80f,  25.0f,   9.5f, -86.0f,  20.0f,  3.0f,  76.0f,   4.0f},
    {3.40f,  15.5f,   8.2f, -91.0f,  24.6f,  3.0f, 100.0f,   1.5f},
    {5.80f,  13.0f,   7.4f, -89.0f,  25.6f,  3.2f, 100.0f,   0.5f}};
static Way w_fly;
static void fly_shot(const Voyage *v) {
    float t = (float)v->f / 60.0f, plain = C.foc;
    C.cx += (160.0f - MID_X) * S_(); C.cy += (112.0f - MID_Y) * S_();   /* (nothing beside it here: the middle is the middle) */
    go(&w_fly, t);
    V3 sun = unit(v3(-0.78f, 0.34f, 0.10f));
    dome(1.0f, SKY_AZ, SKY_EL); stars(1.0f);
    float x, y, z = dot(sun, C.f);
    if (z > 0.2f) {                              /* Algol, far off */
        x = C.cx + dot(sun, C.r) * C.foc / z; y = C.cy - dot(sun, C.u) * C.foc / z;
        spot(x, y, 80.0f * S_(), (Rgb){0.90f, 0.42f, 0.16f}, 0.34f);
        spot(x, y, 24.0f * S_(), (Rgb){1.0f, 0.70f, 0.36f}, 0.85f);
        spot(x, y, 8.0f * S_(), (Rgb){1.0f, 0.97f, 0.88f}, 1.0f);
        spot(x, y, 5.0f * S_(), (Rgb){1.0f, 0.98f, 0.92f}, 1.0f);
    }
    float bank = -0.08f - 0.30f * ss(1.1f, 2.1f, t) * (1.0f - 0.72f * ss(2.5f, 3.6f, t)) + 0.03f * sinf(t * 1.3f), turn = 0.13f * ss(1.4f, 3.2f, t);
    Ship s = {v3(0, 0.8f * sinf(t * 1.7f), 0), v3(turn + 0.02f * sinf(t * 0.9f), 0.015f + 0.03f * ss(1.4f, 3.2f, t), 1.0f), v3(0, 1, 0), bank, 1.0f, (v->f & 2) ? 1.2f : 0.9f, 0.0f, v3(-0.62f, 0.66f, 0.05f)};
    /* the world we leave: straight behind, going from us */
    if (v->from >= 0) {
        float d = 1330.0f + 800.0f * t;
        V3 at = v3(-0.12f * d, 0.03f * d, -d);
        a_world(v->from, at, 400.0f, unit(v3(-0.62f, 0.36f, 0.62f)), t, 1.0f);
    }
    if (v->to >= 0) {                            /* the one we go to: nearer the later */
        float u = c01((t - 1.4f) / 3.9f), half = mix(9.0f, v->to == VW_RYKROS ? 24.0f : 30.0f, 1.0f - (1.0f - u) * (1.0f - u)) / TF, d = 4000.0f;
        V3 way_ = unit(v3(0.378f, 0.094f, 0.921f));
        a_world(v->to, mul(way_, d), d * sinf(half), unit(v3(-0.80f, 0.42f, -0.42f)), t, 1.0f);
    }
    /* what drifts by, that says how fast it goes */
    V3 keep = C.p, was;
    float run = 900.0f * t;
    go(&w_fly, fmaxf(0.0f, t - 1.0f / 40.0f));
    was = add(C.p, v3(0, 0, run - 900.0f / 40.0f));
    go(&w_fly, t);
    C.p = add(keep, v3(0, 0, run));
    specks(t, was, 0.55f);
    C.p = keep;
    burning(&s, 24.0f, 0.8f, t);
    C.foc = plain;
}

/* ------------------------------------------------------------------ over the land
 * The world's own map as ground, in the game's pixels: finer where it is near us. One unit is one pixel of the map, as it
 * is of the ship; the landing place is at 0, north is z. */
static const struct { float x, y; Rgb air[4], dust; float stars; } LAND[3] = {   /* where on its map; its sky from the horizon up; what blows about */
    {848.0f, 1456.0f, {{0.96f, 0.86f, 0.68f}, {0.62f, 0.78f, 0.94f}, {0.26f, 0.50f, 0.86f}, {0.06f, 0.17f, 0.48f}}, {0.95f, 0.80f, 0.56f}, 0.0f},
    {208.0f, 1168.0f, {{0.92f, 0.96f, 1.00f}, {0.66f, 0.84f, 0.98f}, {0.32f, 0.58f, 0.86f}, {0.08f, 0.22f, 0.50f}}, {0.97f, 0.99f, 1.00f}, 0.0f},
    {1040.0f, 1038.0f, {{0.62f, 0.94f, 0.82f}, {0.18f, 0.62f, 0.58f}, {0.03f, 0.26f, 0.32f}, {0.00f, 0.06f, 0.14f}}, {0.78f, 1.00f, 0.90f}, 0.8f}};
static float land_w[3], land_h[3];               /* how large the maps are */
#define PIECE 1024
static int piece(TourPic *d, const VoyagePics *p, int w, int by) {   /* the map round the landing place, as it is (by: that many of its pixels to one) */
    if (!pic(d, PIECE, PIECE)) return 0;
    const uint16_t *m = p->world[w];
    int mw = p->ww[w], mh = p->wh[w], x0 = (int)LAND[w].x - PIECE * by / 2, y0 = (int)LAND[w].y - PIECE * by / 2;
    for (int y = 0; y < PIECE; y++)
        for (int x = 0; x < PIECE; x++) {
            uint32_t r = 0, g = 0, b = 0;
            for (int e = 0; e < by * by; e++) {
                uint16_t q = m[((y0 + y * by + e / by) % mh + mh) % mh * mw + ((x0 + x * by + e % by) % mw + mw) % mw];
                r += (uint32_t)(q >> 11) * 255 / 31; g += (uint32_t)(q >> 5 & 63) * 255 / 63; b += (uint32_t)(q & 31) * 255 / 31;
            }
            d->px[y * PIECE + x] = 0xFF000000u | r / (uint32_t)(by * by) << 16 | g / (uint32_t)(by * by) << 8 | b / (uint32_t)(by * by);
        }
    return 1;
}
#define AIR_W 64
#define AIR_H 448                                /* (its pixels: the game's, 0.22 degrees each) */
#define AIR_PX 0.0038f
static int air_make(TourPic *d, int w) {         /* its sky, from the horizon (the lowest row) up */
    static const float AT[4] = {0.0f, 0.13f, 0.42f, 1.15f};
    if (!pic(d, AIR_W, AIR_H)) return 0;
    for (int y = 0; y < AIR_H; y++)
        for (int x = 0; x < AIR_W; x++) {
            float e = ((float)(AIR_H - 1 - y) + 0.5f) * AIR_PX;
            int i = e < AT[1] ? 0 : e < AT[2] ? 1 : 2;
            float u = c01((e - AT[i]) / (AT[i + 1] - AT[i]));
            const Rgb *a = &LAND[w].air[i], *b = &LAND[w].air[i + 1];
            float c[3] = {mix(a->r, b->r, u), mix(a->g, b->g, u), mix(a->b, b->b, u)}, th = ((float)BAYER[y & 3][x & 3] + 0.5f) / 16.0f;
            for (int q = 0; q < 3; q++) c[q] = floorf(c[q] * 18.0f + th) / 18.0f;
            d->px[y * AIR_W + x] = argb(c[0], c[1], c[2], 1.0f);
        }
    return 1;
}
static int milky_make(TourPic *d) {              /* the film's sky, and the game's Milky Way through it: greys, in clumps */
    static const uint32_t GREY[6] = {0, 0xFF242424u, 0xFF494949u, 0xFF6D6D6Du, 0xFF929292u, 0xFFB6B6B6u};
    const V3 pole = unit(v3(0.52f, 0.80f, 0.30f));
    if (!neb_make(d)) return 0;
    for (int y = 0; y < d->h; y++)
        for (int x = 0; x < d->w; x++) {
            float az = ((float)x + 0.5f) / (float)d->w * 2.0f * PI, el = PI * (0.5f - ((float)y + 0.5f) / (float)d->h);
            V3 n = v3(cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az));
            float off = dot(n, pole);
            if (fabsf(off) > 0.24f) continue;
            float q = fbm3(mul(n, 2.3f), 3, 5);
            off += 0.055f * q;
            float wide = expf(-off * off / 0.0105f), core = expf(-off * off / 0.0011f);
            float clump = 0.5f + 1.05f * fbm3(mul(n, 7.0f), 4, 301), fine = 0.5f + 1.1f * fbm3(mul(n, 24.0f), 3, 307), lit_ = 0.5f + 0.9f * fbm3(mul(n, 2.6f), 2, 311);
            float k = wide * (0.10f + 0.44f * c01(clump)) * (0.35f + 0.95f * c01(fine)) + core * (0.10f + 0.80f * ss(0.35f, 0.75f, lit_)) * (0.45f + 0.75f * c01(clump));
            uint32_t c = step(GREY, 6, k * 0.92f, x, y);
            if (c) {
                uint32_t *o = &d->px[y * d->w + x], r = (*o >> 16 & 255) / 2 + (c >> 16 & 255), g = (*o >> 8 & 255) / 2 + (c >> 8 & 255), b = (*o & 255) / 2 + (c & 255);
                *o = 0xFF000000u | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
            }
        }
    return 1;
}
enum { LGX = 14, LGY = 132 };
static SDL_Vertex lv[(LGX + 1) * (LGY + 1)];
static int lid[LGX * LGY * 6], lok[(LGX + 1) * (LGY + 1)];
static struct { float x, z, want, far; } lq[(LGX + 1) * (LGY + 1)];
static int ground_mesh(void) {                   /* the lowest parts of the picture, as places on the ground */
    int n = 0, any = 0;
    for (int i = 0; i <= LGX; i++) {
        float sx = (float)C.w * (float)i / LGX, base = C.f.y * C.foc + C.r.y * (sx - C.cx) + C.u.y * C.cy;
        float hy = C.u.y > 0.02f ? base / C.u.y : -1e5f, e0 = fmaxf(0.5f, -hy), e1 = (float)C.h - hy;   /* the horizon there; how far under it the picture begins and ends */
        for (int j = 0; j <= LGY; j++, n++) {
            float v = (float)j / LGY, e = e1 <= e0 ? e0 : e1 / e0 > 1.5f ? e0 * powf(e1 / e0, v) : mix(e0, e1, v), sy = hy + e;
            V3 d = add(add(mul(C.f, C.foc), mul(C.r, sx - C.cx)), mul(C.u, C.cy - sy));
            lok[n] = 0;
            if (e1 <= e0 || d.y > -1e-4f * C.foc || C.p.y <= 0.0f) continue;
            float t = C.p.y / -d.y, far = t * len(d), z = t * C.foc;
            lok[n] = 1; any = 1;
            lv[n].position.x = sx; lv[n].position.y = sy;
            lq[n].x = C.p.x + d.x * t; lq[n].z = C.p.z + d.z * t; lq[n].far = far;
            lq[n].want = -log2f(C.foc / z * sqrtf(fmaxf(C.p.y / far, 0.05f)) / S_());
        }
    }
    return any;
}
static void ground(int w, float shade, float fog, float a) {
    int n = (LGX + 1) * (LGY + 1);
    if (!ground_mesh()) return;
    static float al[(LGX + 1) * (LGY + 1)];
    for (int l = 7; l >= 0; l--) {               /* the coarsest under it all, the finer over it where they are wanted */
        SDL_Texture *tx = l >= 2 ? t_vmap[w][l - 2] : t_near[w][l];
        float size = (float)PIECE * (l ? 2.0f : 1.0f);
        int k = 0;
        for (int i = 0; i < n; i++) {
            if (!lok[i]) continue;
            float q = l == 7 ? 1.0f : c01(((float)l + 1.0f - lq[i].want) / 0.45f);
            if (l < 2) {
                q *= ss(0.46f, 0.40f, fmaxf(fabsf(lq[i].x), fabsf(lq[i].z)) / size);
                lv[i].tex_coord.x = 0.5f + lq[i].x / size; lv[i].tex_coord.y = 0.5f - lq[i].z / size;
            } else { lv[i].tex_coord.x = (LAND[w].x + lq[i].x) / land_w[w]; lv[i].tex_coord.y = (LAND[w].y - lq[i].z) / land_h[w]; }
            al[i] = q;
            lv[i].color = (SDL_FColor){shade, shade, shade, q * a};
        }
        for (int i = 0; i < LGX; i++)
            for (int j = 0; j < LGY; j++) {
                int p = i * (LGY + 1) + j, q = p + LGY + 1;
                if (!lok[p] || !lok[p + 1] || !lok[q] || !lok[q + 1] || al[p] + al[p + 1] + al[q] + al[q + 1] <= 0.0f) continue;
                if (l && c01(((float)l - lq[p].want) / 0.45f) + c01(((float)l - lq[p + 1].want) / 0.45f) + c01(((float)l - lq[q].want) / 0.45f) + c01(((float)l - lq[q + 1].want) / 0.45f) >= 4.0f &&
                    (l > 2 || fmaxf(fabsf(lq[p].x), fabsf(lq[p].z)) < 0.36f * (float)PIECE * (l == 2 ? 2.0f : 1.0f))) continue;   /* (hidden by the next) */
                lid[k++] = p; lid[k++] = p + 1; lid[k++] = q + 1; lid[k++] = p; lid[k++] = q + 1; lid[k++] = q;
            }
        if (!k) continue;
        SDL_SetTextureBlendMode(tx, SDL_BLENDMODE_BLEND);
        SDL_RenderGeometry(R, tx, lv, n, lid, k);
    }
    int k = 0;                                   /* the air between */
    const Rgb *h = &LAND[w].air[0];
    for (int i = 0; i < n; i++) if (lok[i]) { float q = lq[i].far / fog; lv[i].color = (SDL_FColor){h->r, h->g, h->b, a * (1.0f - expf(-q * q))}; }
    for (int i = 0; i < LGX; i++)
        for (int j = 0; j < LGY; j++) {
            int p = i * (LGY + 1) + j, q = p + LGY + 1;
            if (!lok[p] || !lok[p + 1] || !lok[q] || !lok[q + 1] || lq[p].far < fog * 0.08f) continue;
            lid[k++] = p; lid[k++] = p + 1; lid[k++] = q + 1; lid[k++] = p; lid[k++] = q + 1; lid[k++] = q;
        }
    look_mode(SDL_BLENDMODE_BLEND);
    if (k) SDL_RenderGeometry(R, NULL, lv, n, lid, k);
}
static void air(int w, float a) {                /* its sky, over the horizon */
    enum { X = 24, Y = 24 };
    static SDL_Vertex v[(X + 1) * (Y + 1)];
    static int id[X * Y * 6];
    int n = 0, k = 0;
    if (a <= 0.0f) return;
    float mid = atan2f(C.f.x, C.f.z);
    for (int i = 0; i <= X; i++) {
        float sx = (float)C.w * (float)i / X, base = C.f.y * C.foc + C.r.y * (sx - C.cx) + C.u.y * C.cy, hy = fminf((float)C.h, C.u.y > 0.02f ? base / C.u.y + 1.0f : -1.0f);
        for (int j = 0; j <= Y; j++, n++) {
            float sy = hy * (float)j / Y;
            V3 d = unit(add(add(mul(C.f, C.foc), mul(C.r, sx - C.cx)), mul(C.u, C.cy - sy)));
            float az = atan2f(d.x, d.z) - mid;
            az -= 2.0f * PI * floorf(az / (2.0f * PI) + 0.5f);
            v[n].position.x = sx; v[n].position.y = sy;
            v[n].tex_coord.x = (mid + az) / (AIR_PX * AIR_W); v[n].tex_coord.y = 1.0f - c01(asinf(fmaxf(-1.0f, fminf(1.0f, d.y))) / (AIR_PX * AIR_H)) * 0.998f - 0.001f;
            v[n].color = (SDL_FColor){1, 1, 1, a};
            if (i < X && j < Y && hy > 0.0f) { int p = n, q = n + Y + 1; id[k++] = p; id[k++] = p + 1; id[k++] = q + 1; id[k++] = p; id[k++] = q + 1; id[k++] = q; }
        }
    }
    SDL_SetTextureBlendMode(t_air[w], SDL_BLENDMODE_BLEND);
    if (k) SDL_RenderGeometry(R, t_air[w], v, n, id, k);
}
/* a cloud out there: where, how large (our units) */
static void puff_at(int which, V3 at, float r, Rgb c, float a, SDL_BlendMode m) {
    float x, y, z;
    if (a > 0.004f && project(at, &x, &y, &z)) cloud(which, x, y, r * C.foc / z, c, a, m);
}
static void fair_clouds(float t, float a) {      /* a few of them standing over the land, far off */
    enum { N = 30 };
    static Far o[N];
    static V3 at[N];
    for (int i = 0; i < N; i++) {
        uint32_t u = (uint32_t)i;
        float th = 2.0f * PI * ((float)(i / 3) + 0.7f * rnd(u / 3, 1301)) / (float)(N / 3), far = 2300.0f + 2100.0f * rnd(u / 3, 1302);
        at[i] = v3(sinf(th) * far + 300.0f * (rnd(u, 1303) - 0.5f) + 9.0f * t, 330.0f + 170.0f * rnd(u / 3, 1304) + 60.0f * rnd(u, 1305), cosf(th) * far + 300.0f * (rnd(u, 1306) - 0.5f));
        o[i].i = i; o[i].d = len(sub(at[i], C.p));
        far_first(o, i);
    }
    for (int i = 0; i < N; i++) puff_at(o[i].i, at[o[i].i], 130.0f + 120.0f * rnd((uint32_t)o[i].i, 1307), (Rgb){1, 1, 1}, a * 0.92f, SDL_BLENDMODE_BLEND);
}
static void on_ground(float x0, float z0, float x1, float z1, float x2, float z2, Rgb c, float a) {
    float P[3][2] = {{x0, z0}, {x1, z1}, {x2, z2}};
    if (fn_ + 3 > FLAT_V) return;
    int b = fn_;
    for (int e = 0; e < 3; e++) {
        float x, y, z;
        if (!project(v3(P[e][0], 0.05f, P[e][1]), &x, &y, &z)) { fn_ = b; return; }
        SDL_Vertex *q = &fv[fn_++];
        q->position.x = x; q->position.y = y; q->tex_coord.x = q->tex_coord.y = 0; q->color = (SDL_FColor){c.r, c.g, c.b, a};
    }
    fi[fk++] = b; fi[fk++] = b + 1; fi[fk++] = b + 2;
}
static void ship_shadow(const Ship *s, float a) {   /* its shape, on the ground where the sun would put it */
    static const float P[14][2] = {{0, 30}, {3.2f, 14}, {7.6f, 5}, {5.8f, -1}, {18.5f, -4.6f}, {6.5f, -7}, {11, -15}, {14.5f, -23}, {0, -25}, {-14.5f, -23}, {-11, -15}, {-6.5f, -7}, {-18.5f, -4.6f}, {-5.8f, -1}};
    V3 L = unit(s->sun), r, f, u;
    if (a <= 0.0f || L.y < 0.15f) return;
    ship_ways(s, &r, &f, &u);
    float h = s->at.y, ox = s->at.x - L.x / L.y * h, oz = s->at.z - L.z / L.y * h, soft = 1.0f + h * 0.004f;
    for (int lay = 0; lay < 3; lay++) {          /* (softer at its edge, the higher the ship is) */
        float k = soft + (float)(lay - 1) * (0.05f + 0.0045f * h);
        for (int i = 0; i < 14; i++) {
            const float *p = P[i], *q = P[(i + 1) % 14];
            on_ground(ox, oz, ox + (r.x * p[0] + f.x * p[1]) * k, oz + (r.z * p[0] + f.z * p[1]) * k, ox + (r.x * q[0] + f.x * q[1]) * k, oz + (r.z * q[0] + f.z * q[1]) * k, (Rgb){0.02f, 0.01f, 0.05f}, a / 3.0f);
        }
    }
    flat_draw(NULL, SDL_BLENDMODE_BLEND);
}
static void dust(int w, V3 at, float t, float t0, float t1, float a) {   /* blown out over the ground from under it, from t0 to t1 */
    enum { N = 54 };
    Rgb c = LAND[w].dust;
    for (int i = 0; i < N; i++) {
        uint32_t u = (uint32_t)i;
        float born = t0 + (t1 - t0) * (float)i / N, life = 1.0f + 0.7f * rnd(u, 1401), q = (t - born) / life;
        if (q <= 0.0f || q >= 1.0f) continue;
        float th = 2.0f * PI * rnd(u, 1402), out = 8.0f + (46.0f + 38.0f * rnd(u, 1403)) * (1.0f - (1.0f - q) * (1.0f - q)), r = 3.5f + 11.0f * q;
        V3 p = v3(at.x + sinf(th) * out, 1.5f + r * 0.55f + 5.0f * q * rnd(u, 1404), at.z + cosf(th) * out - 6.0f);
        puff_at(i, p, r, c, a * ss(0.0f, 0.12f, q) * (1.0f - q) * 0.85f, SDL_BLENDMODE_BLEND);
    }
}
static void under_light(const Ship *s, float a) {   /* its engines' light on the ground */
    float x, y, z, k = a * ss(46.0f, 4.0f, s->at.y);
    if (k <= 0.0f || !project(v3(s->at.x, 0.5f, s->at.z - 30.0f), &x, &y, &z)) return;
    for (int i = 0; i < 3; i++) spot(x, y, (30.0f + 16.0f * (float)i) * C.foc / z, (Rgb){0.05f, 0.62f, 0.80f}, k * 0.26f);
}

static void clouds_by(float s, float first) {    /* through them, s seconds from the thick of it; none passes us before `first` */
    static const Rgb PALE = {1, 1, 1};
    enum { N = 44 };
    const float SPAN = 0.80f;
    float w = ss(-0.50f, -0.22f, s) * (1.0f - ss(0.06f, 0.50f, s));
    if (w > 0.0f) {
        look_mode(SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColorFloat(R, 0.86f, 0.93f, 1.0f, w);
        SDL_RenderFillRect(R, NULL);
        for (uint32_t i = 0; i < 24; i++) {
            float g = s * 0.42f + 1.0f, gx = ((float)(i % 6) + 0.5f) / 6.0f - 0.5f, gy = ((float)(i / 6) + 0.5f) / 4.0f - 0.5f;
            cloud((int)(i * 7 + i / 6), C.cx + (gx + 0.10f * (rnd(i, 81) - 0.5f)) * 1.24f * (float)C.w * g, C.cy + (gy + 0.16f * (rnd(i, 82) - 0.5f)) * 1.10f * (float)C.h * g,
                  (0.15f * (float)C.w + 0.13f * (float)C.h) * (0.85f + 0.4f * rnd(i, 83)) * g, PALE, 0.80f * w, SDL_BLENDMODE_BLEND);
        }
    }
    for (uint32_t i = 0; i < N; i++) {
        float at = 0.62f - 1.50f * ((float)i + 0.5f) / N, left = at - s;
        if (at < first || left <= 0.0f || left > SPAN) continue;
        float z = left / SPAN, near_ = 0.16f / (z + 0.02f), ox = (rnd(i, 61) * 2.0f - 1.0f) * 0.85f, oy = (rnd(i, 62) * 2.0f - 1.0f) * 0.52f;
        float push = 0.14f + 0.10f * rnd(i, 63), l = sqrtf(ox * ox + oy * oy);
        if (l < push) { ox *= push / fmaxf(l, 0.01f); oy *= push / fmaxf(l, 0.01f); }
        cloud((int)i, C.cx + ox * near_ * (float)C.h * 1.7f, C.cy + oy * near_ * (float)C.h * 1.7f, (0.28f + 0.24f * rnd(i, 64)) * near_ * (float)C.h * 1.4f, PALE, ss(1.0f, 0.55f, z) * ss(0.0f, 0.10f, z) * 0.95f, SDL_BLENDMODE_BLEND);
    }
}

/* the take-off: the game's ship leaps ahead 225 pictures in, with its sound; then it is through the clouds and over the world */
#define T_LEAP 3.75f
#define T_OUT 5.20f                              /* in the thick of the clouds */
static Ship climb(float t) {                     /* where it is then, and how it lies */
    float z = 0, h = 7.6f, p = 0, dt = 1.0f / 120.0f;
    for (float e = -0.2f; e < t; e += dt) {
        float b = e - T_LEAP, vz = 64.0f * fmaxf(0.0f, e - 1.9f), vh = 27.0f * ss(0.5f, 1.3f, e) * (1.0f - 0.45f * ss(2.0f, 3.0f, e));
        p = 0.10f * ss(1.5f, 3.2f, e);
        if (b > 0.0f) {
            float v = 118.0f + 1250.0f * fminf(b, 1.6f) * ss(0.0f, 0.25f, b);
            p = mix(0.10f, 0.62f, ss(0.05f, 0.95f, b));
            vz = v * cosf(p); vh = v * sinf(p);
        }
        z += vz * dt; h += vh * dt;
    }
    float b = t - T_LEAP;
    return (Ship){v3(0, h + 0.7f * sinf(t * 2.1f) * ss(0.8f, 1.6f, t), z), v3(0.0f, sinf(p), cosf(p)), v3(0, 1, 0), 0.05f * sinf(t * 1.7f) * ss(1.0f, 2.0f, t) - 0.16f * ss(0.2f, 0.8f, b), 1.0f,
                  0.5f * ss(-0.1f, 0.5f, t) + 0.5f * ss(0.5f, 1.2f, t) + 0.9f * ss(0.0f, 0.12f, b), 0.0f, v3(-0.55f, 0.72f, -0.30f)};
}
static const WKey RISE_WAY[] = {
    {-0.3f,  50.0f, 40.0f,  66.0f,   0.0f,  4.0f,   2.0f,   0.0f},
    {0.80f,  58.0f, 30.0f,  52.0f,   0.0f,  9.0f,   2.0f,   0.0f},
    {1.70f,  66.0f, 17.0f,   6.0f,   0.0f, 22.0f,   4.0f,   0.0f},
    {2.50f,  48.0f, 34.0f, -58.0f,   0.0f, 40.0f,  30.0f,   0.0f},
    {3.40f,  22.0f, 66.0f, -24.0f,   0.0f, 58.0f, 110.0f,   0.0f},
    {4.40f,  14.0f, 80.0f,  30.0f,   0.0f, 70.0f, 200.0f,   0.0f}};
static Way w_rise;
static void over_world(int w, float t, float up, V3 sun) {   /* the world under us, its edge before us */
    float R0 = 2600.0f;
    dome(0.9f, SKY_AZ, SKY_EL); stars(0.9f);
    Globe g;
    V3 o = v3(0, -R0 - up, 500.0f);
    if (w == VW_RYKROS) { orb(o, R0, 0.0f, 0.9f); return; }
    g = w == VW_MOTAVIA ? g_motavia(o, R0, sun, t) : g_dezolis(o, R0, sun, t);
    g.map = t_vmap[w]; g.levels = 6;
    g.up = unit(v3(0, 1, 0.25f)); g.turned = 0.0f;
    g.sx = LAND[w].x * 0.25f; g.sy = LAND[w].y * 0.25f - 60.0f - 14.0f * t;
    globe(&g);
}
static void station_rise(const Voyage *v);
static void station_land(const Voyage *v);
static void rise_shot(const Voyage *v) {
    float t = (float)v->f / 60.0f;
    int w = v->from;
    if (w < 0) w = VW_MOTAVIA;
    if (w > VW_RYKROS) { station_rise(v); return; }
    C.cx += (160.0f - MID_X) * S_(); C.cy += (112.0f - MID_Y) * S_();
    Ship s = climb(t);
    if (t < T_OUT - 0.08f) {
        float chase = ss(2.5f, 3.7f, t), b = t - T_LEAP;
        go(&w_rise, fmaxf(-0.3f, t));
        V3 p0 = C.p, f0 = C.f;
        float back = 96.0f + 150.0f * ss(0.0f, 0.55f, b) - 60.0f * ss(0.7f, 1.5f, b);
        V3 at = add(s.at, mul(unit(s.ahead), 26.0f)), p1 = add(add(s.at, mul(unit(v3(0, s.ahead.y * 0.45f, s.ahead.z)), -back)), v3(20.0f, 22.0f - 6.0f * ss(0.0f, 1.0f, b), 0));
        V3 p = blend(p0, p1, chase), f = unit(blend(f0, unit(sub(at, p)), chase));
        look_at(p, add(p, f), -2.0f * ss(0.0f, 0.8f, b));
        float up = ss(250.0f, 900.0f, C.p.y);
        if (LAND[w].stars > 0.0f || up > 0.0f) { dome(0.9f, SKY_AZ, SKY_EL); stars(1.0f); }
        air(w, 1.0f - 0.45f * up);
        if (LAND[w].stars > 0.0f) stars(LAND[w].stars * 0.8f);
        ground(w, 1.0f, 2300.0f, 1.0f);
        fair_clouds(t, 1.0f);
        ship_shadow(&s, 0.46f * ss(260.0f, 40.0f, s.at.y));
        under_light(&s, s.glow);
        float fire_ = 6.0f + 12.0f * ss(0.6f, 2.4f, t) + 46.0f * ss(0.0f, 0.10f, b) * (1.0f - 0.45f * ss(0.3f, 1.2f, b)), fa = 0.45f * ss(0.0f, 0.8f, t) + 0.5f * ss(0.0f, 0.1f, b);
        burning(&s, fire_, fa, t);
        dust(w, v3(0, 0, 0), t, 0.10f, 2.1f, 1.0f);
        if (b > 0.0f && b < 0.30f) {             /* the leap: a burst of light behind it */
            float x, y, z;
            if (project(ship_at(&s, 0, -26.0f, 0), &x, &y, &z)) spot(x, y, (30.0f + 260.0f * b) * C.foc / z, (Rgb){0.35f, 0.92f, 1.0f}, 0.9f * (1.0f - b / 0.30f));
        }
    } else {                                     /* over the world, and away from it */
        float e = t - T_OUT;
        V3 sun = unit(v3(-0.62f, 0.50f, 0.30f));
        look_at(v3(0, 0, 0), v3(0, -13.0f + 5.0f * e, 100.0f), -4.0f + 2.0f * e);
        over_world(w, t, 190.0f + 60.0f * e, sun);
        s.at = v3(-6.0f + 5.0f * e, -7.0f + 6.5f * e, 104.0f + 34.0f * e + 26.0f * e * e); s.ahead = unit(v3(0.10f, 0.20f, 1.0f)); s.roll = -0.16f + 0.05f * sinf(t * 1.6f); s.glow = 1.7f; s.sun = sun;
        burning(&s, 34.0f, 0.85f, t);
        V3 keep = C.p;
        C.p = v3(0, 0, 1500.0f * t); specks(t, v3(0, 0, 1500.0f * t - 40.0f), 0.5f); C.p = keep;
    }
    clouds_by(t - T_OUT, -0.42f);
}

/* the landing: out of the clouds behind it, down over the land to the landing place, and round it as it sets down */
#define T_DOWN 6.05f
static Ship come_down(float t) {
    float u = c01((t + 0.2f) / 4.1f), v = 1.0f - u, z = -1500.0f * powf(v, 2.3f), h = 36.0f + 400.0f * powf(v, 1.9f), q = ss5(c01((t - 3.6f) / (T_DOWN - 3.6f)));
    h = mix(h, 7.6f, q); z = mix(z, 0.0f, q);
    float p = -0.20f * (1.0f - ss(1.2f, 3.0f, t)) + 0.15f * ss(2.0f, 3.3f, t) * (1.0f - ss(4.3f, 5.6f, t));
    return (Ship){v3(26.0f * powf(v, 1.5f) * sinf(t * 1.5f), h + 0.6f * sinf(t * 2.3f) * (1.0f - q), z), v3(-0.05f * cosf(t * 1.5f) * v, sinf(p), cosf(p)), v3(0, 1, 0), -0.22f * cosf(t * 1.5f) * v * ss(0.0f, 0.4f, u) + 0.03f * sinf(t * 1.9f) * (1.0f - q), 1.0f,
                  (1.0f - 0.35f * ss(2.4f, 3.6f, t)) * (1.0f - ss(T_DOWN + 0.05f, T_DOWN + 0.45f, t)), 0.0f, v3(-0.55f, 0.72f, -0.30f)};
}
static const WKey LAND_WAY[] = {                 /* (the ship at 0) */
    {-0.3f,  -8.0f, 30.0f, -128.0f,  4.0f, -6.0f,  60.0f,   0.0f},
    {1.40f,  12.0f, 26.0f, -112.0f,  2.0f, -4.0f,  44.0f,  -2.0f},
    {2.80f,  42.0f, 26.0f,  -92.0f,  0.0f, -4.0f,  20.0f,  -2.0f},
    {3.90f,  80.0f, 24.0f,  -38.0f,  0.0f, -6.0f,   4.0f,   0.0f},
    {5.00f,  76.0f, 25.0f,   32.0f,  0.0f, -3.0f,   2.0f,   0.0f},
    {6.10f,  60.0f, 26.0f,   60.0f,  0.0f, -2.0f,   3.0f,   0.0f},
    {7.20f,  55.0f, 25.0f,   64.0f,  0.0f, -2.0f,   3.0f,   0.0f}};
static Way w_land;
static void land_shot(const Voyage *v) {
    float t = (float)v->f / 60.0f;
    int w = v->to;
    if (w < 0) w = VW_MOTAVIA;
    if (w > VW_RYKROS) { station_land(v); return; }
    C.cx += (160.0f - MID_X) * S_(); C.cy += (112.0f - MID_Y) * S_();
    Ship s = come_down(t);
    go(&w_land, fmaxf(-0.3f, t));
    C.p = add(C.p, s.at);
    if (C.p.y < 5.0f) C.p.y = 5.0f;
    float up = ss(300.0f, 900.0f, C.p.y);
    air(w, 1.0f);
    if (LAND[w].stars > 0.0f) stars(LAND[w].stars * 0.8f);
    ground(w, 1.0f, mix(2300.0f, 3600.0f, up), 1.0f);
    fair_clouds(t, 1.0f);
    ship_shadow(&s, 0.46f * ss(320.0f, 40.0f, s.at.y));
    under_light(&s, s.glow);
    float fire_ = mix(20.0f, 8.0f, ss(1.8f, 3.6f, t));
    burning(&s, fire_, 0.6f * c01(s.glow), t);
    dust(w, v3(0, 0, 0), t, 3.9f, 6.1f, 1.0f);
    clouds_by(t - 0.22f, -9.0f);
}

/* the satellites and the Air Castle: no ground; the game's own picture of each, standing in space, the ship beside it */
static void station(int w, V3 at, float wide) {
    int i = w - VW_ZELAN;
    board(t_sat[i], at, wide, (float)sat_h[i] / (float)sat_w[i], 1.0f, 1.0f);
}
static void station_rise(const Voyage *v) {
    float t = (float)v->f / 60.0f, b = t - T_LEAP, wide = v->from == VW_CASTLE ? 330.0f : 230.0f;
    C.cx += (160.0f - MID_X) * S_(); C.cy += (112.0f - MID_Y) * S_();
    float u = ss(-0.3f, 3.6f, t);
    V3 p = v3(mix(150.0f, 178.0f, u), mix(26.0f, 34.0f, u), mix(-420.0f, -330.0f, u));
    look_at(p, v3(mix(34.0f, 104.0f, u), 6.0f, 0), 1.5f);
    dome(1.0f, SKY_AZ, SKY_EL); stars(1.0f);
    station(v->from, v3(0, 0, 40.0f), wide);
    float out = ss5(c01((t - 0.3f) / 2.6f)), go_ = b > 0.0f ? 900.0f * b * b + 60.0f * b : 0.0f;
    Ship s = {v3(mix(74.0f, 142.0f, out) + 0.32f * go_, mix(4.0f, 14.0f, out) + 0.22f * go_, mix(20.0f, -60.0f, ss(0.0f, 0.6f, out)) + 60.0f * ss(0.6f, 1.0f, out) + go_), v3(mix(0.9f, 0.34f, ss(1.0f, 3.2f, t)), 0.12f, mix(-0.4f, 1.0f, ss(1.0f, 3.2f, t))), v3(0, 1, 0), -0.35f * ss(1.0f, 2.2f, t) * (1.0f - ss(2.4f, 3.6f, t)), 1.0f,
              0.4f + 0.6f * ss(0.4f, 1.4f, t) + 0.9f * ss(0.0f, 0.1f, b), 0.0f, v3(-0.62f, 0.66f, -0.25f)};
    burning(&s, 14.0f + 60.0f * ss(0.0f, 0.1f, b), 0.75f, t);
    C.p.z += 260.0f * t; specks(t, sub(C.p, v3(0, 0, 6.0f)), 0.5f); C.p = p;
}
static void station_land(const Voyage *v) {
    float t = (float)v->f / 60.0f, wide = v->to == VW_CASTLE ? 330.0f : 230.0f, u = c01((t + 0.2f) / 5.6f), far = powf(1.0f - u, 2.1f);
    C.cx += (160.0f - MID_X) * S_(); C.cy += (112.0f - MID_Y) * S_();
    V3 p = v3(mix(118.0f, 40.0f, far), mix(26.0f, 90.0f, far), -390.0f - 1700.0f * far);
    look_at(p, v3(mix(36.0f, 10.0f, far), mix(4.0f, 20.0f, far), 0), -1.5f * far);
    dome(1.0f, SKY_AZ, SKY_EL); stars(1.0f);
    station(v->to, v3(0, 0, 40.0f), wide);
    float in = ss5(c01((t - 3.2f) / 2.9f)), z = mix(-1700.0f * far - 250.0f, 14.0f, in);
    Ship s = {v3(mix(p.x - 26.0f, wide * 0.36f, ss(0.0f, 0.8f, in)), mix(p.y - 24.0f, 4.0f, in), z), v3(0.10f * (1.0f - in) + 0.35f * in * (1.0f - in), -0.06f * (1.0f - in), 1.0f), v3(0, 1, 0), 0.14f * sinf(t * 1.5f) * (1.0f - in) - 0.8f * in * (1.0f - in), 1.0f,
              (1.0f - 0.4f * in) * (1.0f - ss(6.1f, 6.5f, t)), 0.0f, v3(-0.62f, 0.66f, -0.25f)};
    burning(&s, mix(18.0f, 7.0f, in), 0.6f * c01(s.glow), t);
    V3 keep = C.p;
    specks(t, sub(C.p, v3(0, 0, 16.0f * far + 0.5f)), 0.5f); C.p = keep;
}

/* ------------------------------------------------------------------ */
void voyage_draw(const SDL_FRect *pic, const SDL_FRect *all, const Voyage *v) {
    SDL_Rect port = {(int)floorf(all->x), (int)floorf(all->y), (int)ceilf(all->w), (int)ceilf(all->h)};
    float S = pic->h / TITLE_H;
    Voyage kept = *v;
    if (v->shot == VOY_CHART && v->to >= 0 && !(v->shown >> v->to & 1)) kept.to = -1;   /* (not on the chart yet, as Rykros once: it stays whole, and gives nothing away) */
    v = &kept;
    if (v->shot == VOY_CHART) {                  /* (its camera goes on from picture to picture) */
        if (!ch.on || v->f < ch.f - 1 || v->f > ch.f + 240 || v->from != ch.from) {
            memset(&ch, 0, sizeof ch);
            ch.on = 1; ch.at = view_chart(); ch.from = v->from;
        }
        while (ch.f <= v->f) chart_step(v);
    } else ch.on = 0;
    SDL_SetRenderViewport(R, &port);
    C.w = port.w; C.h = port.h;
    C.cx = pic->x - (float)port.x + MID_X * pic->w / 320.0f; C.cy = pic->y - (float)port.y + MID_Y * S;
    C.foc = TF * S;
    look_mode(SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(R, 0, 0, 0, 255);
    SDL_RenderFillRect(R, NULL);
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP);
    if (v->shot == VOY_CHART) chart_shot(v);
    else if (v->shot == VOY_SPACE) fly_shot(v);
    else if (v->shot == VOY_RISE) rise_shot(v);
    else if (v->shot == VOY_LAND) land_shot(v);
    white(v->white);
    black(1.0f - v->lit);
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
    SDL_SetRenderViewport(R, NULL);
}

void voyage_pad(int w, const uint32_t *px) {     /* 32 x 32 of the map's pixels, 0xAARRGGBB */
    uint32_t half[16 * 16];
    if (w < 0 || w > VW_RYKROS || !t_near[w][0] || !t_near[w][1]) return;
    SDL_Rect at = {PIECE / 2 - 16, PIECE / 2 - 16, 32, 32}, ah = {PIECE / 2 - 8, PIECE / 2 - 8, 16, 16};
    for (int i = 0; i < 256; i++) half[i] = px[(i / 16 * 2 + ((i / 16 + i) & 1)) * 32 + i % 16 * 2 + (i & 1)];
    SDL_UpdateTexture(t_near[w][0], &at, px, 32 * 4);
    SDL_UpdateTexture(t_near[w][1], &ah, half, 16 * 4);
}
/* ------------------------------------------------------------------ begin and end */
int voyage_make(VoyagePics *p) {
    TourPic fire[2] = {{0}}, puffs[3] = {{0}};
    int ok = milky_make(&p->neb) && rock_make(&p->rock) && arc(&p->arc) && fires(&fire[0], &fire[1]);
    if (ok) rocks_make();
    for (int w = 0; w < 3 && ok; w++) ok = piece(&p->near_[w][0], p, w, 1) && piece(&p->near_[w][1], p, w, 2) && air_make(&p->air[w], w);
    for (int w = 0; w < 3 && ok; w++)
        for (int i = 0; i < 6 && ok; i++) {
            if (i < 4) ok = shrink565(&p->map[w][i], p->world[w], p->ww[w], p->wh[w], 4 << i);
            else ok = shrink(&p->map[w][i], &p->map[w][i - 1], 2);
        }
    for (int w = 0; w < 3 && ok; w++) { nine_all(&p->near_[w][1], 0); for (int i = 0; i < 6; i++) nine_all(&p->map[w][i], 0); }
    for (int i = 0; i < 2 && ok; i++)
        for (int f = 0; f < 3 && ok; f++) {      /* the star's fire: from far off, near, nearer */
            ok = shrink(&p->fire[i][f], &fire[i], f == 0 ? 32 : f == 1 ? 4 : 2);
            if (ok) nine_all(&p->fire[i][f], 1);
        }
    for (int i = 0; i < 3 && ok; i++) {
        ok = puff(&puffs[i], 300u + 77u * (uint32_t)i);
        for (int f = 0; f < 3 && ok; f++) {
            TourPic *q = &p->puff[i][f];
            if (!(ok = shrink(q, &puffs[i], 2 << f))) break;
            for (int k = 0; k < q->w * q->h; k++) {
                float a = (float)(q->px[k] >> 24) / 255.0f, th = ((float)BAYER[k / q->w & 3][k % q->w & 3] + 0.5f) / 16.0f;
                q->px[k] = (q->px[k] & 0xFFFFFFu) | (a > 0.12f + 0.62f * th ? 0xFF000000u : 0u);
            }
            nine_all(q, 1);
        }
    }
    for (int i = 0; i < 2; i++) free(fire[i].px);
    for (int i = 0; i < 3; i++) free(puffs[i].px);
    return ok && ship_make();
}
static SDL_Texture *t_fmid[2][2];
#define VUPS 64
static int vups(Up *u, const VoyagePics *s) {    /* which texture is which picture */
    int n = 0;
    VoyagePics *p = (VoyagePics *)(uintptr_t)s;
#define UP(tex, pic_) (u[n].t = &(tex), u[n++].p = p ? &(pic_) : NULL)
    for (int w = 0; w < 3; w++) {
        for (int i = 0; i < 6; i++) UP(t_vmap[w][i], p->map[w][i]);
        UP(t_near[w][0], p->near_[w][0]); UP(t_near[w][1], p->near_[w][1]); UP(t_air[w], p->air[w]);
    }
    for (int i = 0; i < 2; i++) { UP(t_small[i], p->fire[i][0]); UP(t_fmid[i][0], p->fire[i][1]); UP(t_fmid[i][1], p->fire[i][2]); }
    for (int i = 0; i < 3; i++) for (int f = 0; f < 3; f++) UP(t_pp[i][f], p->puff[i][f]);
    for (int i = 0; i < 3; i++) UP(t_sat[i], p->sat[i]);
    UP(t_orb, p->orb); UP(t_neb, p->neb); UP(t_rock, p->rock); UP(t_arc, p->arc);
#undef UP
    return n;
}
void voyage_free(VoyagePics *p) {
    Up u[VUPS];
    int n = vups(u, p);
    for (int i = 0; i < n; i++) { free(u[i].p->px); u[i].p->px = NULL; }
}
static V3 band_was;
static int band_kept;
int voyage_begin(SDL_Renderer *r, const VoyagePics *p) {
    Up u[VUPS];
    int n = vups(u, p), ok = 1;
    voyage_done();
    R = r;
    band_was = BAND;
    band_kept = 1;
    BAND = unit(v3(0.52f, 0.854f, 0.0f));        /* (the stars' crowd: along the sky's Milky Way, as SKY_EL lays it) */
    for (int i = 0; i < n; i++) ok &= (*u[i].t = up_near(u[i].p->px, u[i].p->w, u[i].p->h)) != NULL;
    for (int i = 0; i < 3; i++) { sat_w[i] = p->sat[i].w; sat_h[i] = p->sat[i].h; land_w[i] = (float)p->ww[i]; land_h[i] = (float)p->wh[i]; }
    orb_w = p->orb.w; orb_h = p->orb.h;
    static uint32_t glow[64 * 64];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float a = ((float)x - 31.5f) / 31.5f, b = ((float)y - 31.5f) / 31.5f, d = sqrtf(a * a + b * b);
            glow[y * 64 + x] = argb(1, 1, 1, d >= 1.0f ? 0.0f : (expf(-d * d * 5.0f) - expf(-5.0f)) / (1.0f - expf(-5.0f)));
        }
    TourPic g = {64, 64, glow};
    t_glow = up32(&g);
    if (t_arc) SDL_SetTextureScaleMode(t_arc, SDL_SCALEMODE_LINEAR);
    t_ship = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, SHIP_W, SHIP_H);
    if (t_ship) SDL_SetTextureScaleMode(t_ship, SDL_SCALEMODE_PIXELART);
    if (!zb) zb = malloc(sizeof *zb);
    if (!ok || !t_glow || !t_ship || !zb || !tri_) { voyage_done(); return 0; }
    stars_make();
    voyage_places();
    way_bends(&w_fly, FLY_WAY, (int)(sizeof FLY_WAY / sizeof FLY_WAY[0]));
    way_bends(&w_rise, RISE_WAY, (int)(sizeof RISE_WAY / sizeof RISE_WAY[0]));
    way_bends(&w_land, LAND_WAY, (int)(sizeof LAND_WAY / sizeof LAND_WAY[0]));
    ch.on = 0;
    return 1;
}
void voyage_done(void) {
    Up u[VUPS];
    int n = vups(u, NULL);
    for (int i = 0; i < n; i++) { if (*u[i].t) SDL_DestroyTexture(*u[i].t); *u[i].t = NULL; }
    if (t_glow) SDL_DestroyTexture(t_glow);
    if (t_ship) SDL_DestroyTexture(t_ship);
    t_glow = t_ship = NULL;
    if (band_kept) BAND = band_was;              /* (the film's stars crowd elsewhere) */
    band_kept = 0;
}
