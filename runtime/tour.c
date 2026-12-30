/*
 * The new game's flight (tour.h). A small camera in space over SDL's triangles: a ball is a mesh over the part of it
 * that the eye can see, its picture laid on from one spot outward (a point of the map m pixels from the spot sits
 * m * pi / D round the ball, as in Continue's globe), each texture kept in a few sizes that give way to one another
 * as the ground nears. No shaders, no depth: what is far is drawn first.
 */
#include "tour.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265f
typedef struct { float x, y, z; } V3;
typedef struct { float r, g, b; } Rgb;

static V3 v3(float x, float y, float z) { return (V3){x, y, z}; }
static V3 add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 mul(V3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static float len(V3 a) { return sqrtf(dot(a, a)); }
static V3 unit(V3 a) { float l = len(a); return l > 1e-9f ? mul(a, 1.0f / l) : v3(0, 0, 1); }
static V3 blend(V3 a, V3 b, float u) { return add(mul(a, 1.0f - u), mul(b, u)); }
static float c01(float v) { return v > 0.0f ? v < 1.0f ? v : 1.0f : 0.0f; }   /* (0 for what is no number: colours are looked up by it) */
static float mix(float a, float b, float u) { return a + (b - a) * u; }
static float ss(float a, float b, float v) { v = c01((v - a) / (b - a)); return v * v * (3.0f - 2.0f * v); }
static float ss5(float u) { u = c01(u); return u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f); }

/* ------------------------------------------------------------------ noise, that goes round */
static uint32_t hash2(int x, int y, uint32_t s) {
    uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u ^ s * 0xCB1AB31Fu;
    h ^= h >> 13; h *= 0x5BD1E995u; h ^= h >> 15;
    return h;
}
static float rnd(uint32_t i, uint32_t s) { return (float)(hash2((int)i, 77, s) & 0xFFFFFF) / 16777216.0f; }
static const float DIR[16][2] = {{1, 0}, {.924f, .383f}, {.707f, .707f}, {.383f, .924f}, {0, 1}, {-.383f, .924f}, {-.707f, .707f}, {-.924f, .383f},
                                 {-1, 0}, {-.924f, -.383f}, {-.707f, -.707f}, {-.383f, -.924f}, {0, -1}, {.383f, -.924f}, {.707f, -.707f}, {.924f, -.383f}};
static float corner(int x, int y, int per, uint32_t s, float fx, float fy) {
    x %= per; if (x < 0) x += per;
    y %= per; if (y < 0) y += per;
    const float *d = DIR[hash2(x, y, s) & 15];
    return d[0] * fx + d[1] * fy;
}
static float perlin(float x, float y, int per, uint32_t s) {   /* about -0.7 .. 0.7 */
    int X = (int)floorf(x), Y = (int)floorf(y);
    float fx = x - (float)X, fy = y - (float)Y;
    float u = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f), v = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
    float a = corner(X, Y, per, s, fx, fy), b = corner(X + 1, Y, per, s, fx - 1.0f, fy);
    float c = corner(X, Y + 1, per, s, fx, fy - 1.0f), d = corner(X + 1, Y + 1, per, s, fx - 1.0f, fy - 1.0f);
    a += (b - a) * u; c += (d - c) * u;
    return a + (c - a) * v;
}
static float fbm(float x, float y, int per, int oct, uint32_t s) {
    float a = 0.0f, w = 1.0f;
    for (int i = 0; i < oct; i++) { a += perlin(x, y, per, s + (uint32_t)i * 101u) * w; x *= 2.0f; y *= 2.0f; per *= 2; w *= 0.5f; }
    return a;
}

/* ------------------------------------------------------------------ the pictures it makes itself */
static int pic(TourPic *p, int w, int h) { p->w = w; p->h = h; p->px = malloc((size_t)w * (size_t)h * 4); return p->px != NULL; }
static uint32_t argb(float r, float g, float b, float a) {
    return (uint32_t)(c01(a) * 255.0f + 0.5f) << 24 | (uint32_t)(c01(r) * 255.0f + 0.5f) << 16 | (uint32_t)(c01(g) * 255.0f + 0.5f) << 8 | (uint32_t)(c01(b) * 255.0f + 0.5f);
}
/* an n-th of it each way; what is clear counts for as little as it shows */
static int shrink(TourPic *d, const TourPic *s, int n) {
    int w = s->w / n, h = s->h / n;
    if (!pic(d, w, h)) return 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned a = 0, r = 0, g = 0, b = 0;
            for (int j = 0; j < n; j++) {
                const uint32_t *q = &s->px[(size_t)(y * n + j) * (size_t)s->w + (size_t)(x * n)];
                for (int i = 0; i < n; i++) {
                    unsigned c = q[i], al = c >> 24;
                    a += al; r += (c >> 16 & 255) * al; g += (c >> 8 & 255) * al; b += (c & 255) * al;
                }
            }
            unsigned k = a ? a : 1;
            d->px[(size_t)y * (size_t)w + (size_t)x] = (a / (unsigned)(n * n)) << 24 | (r / k) << 16 | (g / k) << 8 | (b / k);
        }
    return 1;
}
static int shrink565(TourPic *d, const uint16_t *s, int sw, int sh, int n) {
    int w = sw / n, h = sh / n;
    if (!pic(d, w, h)) return 0;
    unsigned all = (unsigned)(n * n);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned r = 0, g = 0, b = 0;
            for (int j = 0; j < n; j++) {
                const uint16_t *q = &s[(size_t)(y * n + j) * (size_t)sw + (size_t)(x * n)];
                for (int i = 0; i < n; i++) { unsigned c = q[i]; r += c >> 11; g += c >> 5 & 63; b += c & 31; }
            }
            d->px[(size_t)y * (size_t)w + (size_t)x] = 0xFF000000u | (r * 255 / (31 * all)) << 16 | (g * 255 / (63 * all)) << 8 | (b * 255 / (31 * all));
        }
    return 1;
}
/* Motavia's seas: where its map is a deep blue (they shine back at the sun) */
static int seas(TourPic *d, const TourPic *s) {
    if (!pic(d, s->w, s->h)) return 0;
    for (int i = 0; i < s->w * s->h; i++) {
        int r = s->px[i] >> 16 & 255, g = s->px[i] >> 8 & 255, b = s->px[i] & 255;
        float a = c01((float)(b - (r > g ? r : g) - 12) / 40.0f);
        d->px[i] = argb(1.0f, 1.0f, 1.0f, a);
    }
    return 1;
}
#define CLOUD_N 1024
static int clouds(TourPic *d, float lo, float hi, float most, uint32_t s) {
    if (!pic(d, CLOUD_N, CLOUD_N)) return 0;
    for (int y = 0; y < CLOUD_N; y++)
        for (int x = 0; x < CLOUD_N; x++) {
            float u = (float)x / CLOUD_N, v = (float)y / CLOUD_N;
            float ax = u * 3.0f, ay = v * 4.0f;                 /* (drawn out along the winds) */
            (void)ay;
            float px = u * 4.0f, py = v * 4.0f;
            float wx = fbm(px, py, 4, 3, s + 1), wy = fbm(px + 1.7f, py + 2.3f, 4, 3, s + 2);
            float c = fbm(px + 1.3f * wx, py + 0.9f * wy, 4, 6, s + 3);
            float e = fbm(ax * 4.0f / 3.0f * 3.0f + 2.0f * wy, v * 12.0f + 2.0f * wx, 12, 3, s + 4);
            float n = 0.5f + 0.62f * c + 0.16f * e;
            float a = ss(lo, hi, n);
            float l = 0.93f + 0.07f * ss(lo, hi + 0.12f, n) - 0.03f * e;
            d->px[y * CLOUD_N + x] = argb(l, l, l * 1.01f, a * most);
        }
    return 1;
}
#define FIRE_N 768
static Rgb heat(float v) {                                      /* red embers to yellow-white */
    static const Rgb C[6] = {{0.36f, 0.04f, 0.00f}, {0.74f, 0.16f, 0.01f}, {0.97f, 0.36f, 0.03f}, {1.00f, 0.60f, 0.12f}, {1.00f, 0.82f, 0.36f}, {1.00f, 0.96f, 0.78f}};
    v = c01(v) * 4.999f;
    int i = (int)v;
    float f = v - (float)i;
    return (Rgb){mix(C[i].r, C[i + 1].r, f), mix(C[i].g, C[i + 1].g, f), mix(C[i].b, C[i + 1].b, f)};
}
static int fires(TourPic *a, TourPic *b) {
    if (!pic(a, FIRE_N, FIRE_N) || !pic(b, FIRE_N, FIRE_N)) return 0;
    for (int y = 0; y < FIRE_N; y++)
        for (int x = 0; x < FIRE_N; x++) {
            float u = (float)x / FIRE_N, v = (float)y / FIRE_N;
            float wx = fbm(u * 6.0f, v * 6.0f, 6, 4, 11), wy = fbm(u * 6.0f, v * 6.0f, 6, 4, 23);
            float big = fbm(u * 6.0f + 1.4f * wx, v * 6.0f + 1.4f * wy, 6, 5, 31);
            float fine = fbm(u * 40.0f + 3.0f * wx, v * 40.0f + 3.0f * wy, 40, 2, 47);
            float vein = 1.0f - fabsf(fbm(u * 10.0f + 1.6f * wy, v * 10.0f + 1.6f * wx, 10, 4, 53)) * 2.2f;
            Rgb c = heat(0.52f + 0.50f * big + 0.24f * fine + 0.10f * (vein - 0.5f));
            a->px[y * FIRE_N + x] = argb(c.r, c.g, c.b, 1.0f);
            float w = c01(vein); w = w * w * w * w * c01(0.6f + 1.2f * big);   /* the second: bright threads alone */
            b->px[y * FIRE_N + x] = argb(1.0f, 0.86f, 0.52f, w * 0.75f);
        }
    return 1;
}
/* the sky round about: the title screen's deep blue, a band of it across; 0 at its edges, so it goes round */
#define SKY_W 1024
#define SKY_H 512
static float noise3(V3 p, uint32_t s) {                         /* three slices of the flat one: enough for a haze */
    return (perlin(p.x + 31.0f, p.y + 17.0f, 4096, s) + perlin(p.y + 53.0f, p.z + 71.0f, 4096, s + 5) + perlin(p.z + 97.0f, p.x + 13.0f, 4096, s + 9)) * 0.62f;
}
static float fbm3(V3 p, int oct, uint32_t s) {
    float a = 0.0f, w = 1.0f;
    for (int i = 0; i < oct; i++) { a += noise3(p, s + (uint32_t)i * 31u) * w; p = mul(p, 2.03f); w *= 0.52f; }
    return a;
}
static V3 BAND;                                                 /* the band's pole */
static int sky(TourPic *d) {
    BAND = unit(v3(0.52f, 0.80f, 0.30f));
    if (!pic(d, SKY_W, SKY_H)) return 0;
    for (int y = 0; y < SKY_H; y++)
        for (int x = 0; x < SKY_W; x++) {
            float az = ((float)x + 0.5f) / SKY_W * 2.0f * PI, el = PI * (0.5f - ((float)y + 0.5f) / SKY_H);
            V3 n = v3(cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az));
            float w = fbm3(mul(n, 1.7f), 4, 5), off = dot(n, BAND) + 0.22f * w;
            float band = expf(-off * off / 0.085f), f = 0.5f + 0.75f * fbm3(add(mul(n, 3.1f), v3(w, w, 0)), 5, 91);
            float lane = ss(0.42f, 0.70f, 0.5f + 0.8f * fbm3(add(mul(n, 4.3f), v3(0, 2.0f * w, 0)), 4, 173)) * expf(-off * off / 0.02f);
            float k = band * c01(f) * (1.0f - 0.72f * lane) + 0.05f * c01(0.5f + w);
            float g = ((float)(hash2(x, y, 3) & 255) / 255.0f - 0.5f) / 255.0f * 1.6f;   /* (a grain: no steps in the dark) */
            float t = c01(0.5f + 0.9f * fbm3(mul(n, 1.3f), 3, 211));   /* bluer here, more violet there */
            d->px[y * SKY_W + x] = argb(k * mix(0.05f, 0.17f, t) + g, k * mix(0.13f, 0.08f, t) + g, k * mix(0.46f, 0.40f, t) + g, 1.0f);
        }
    return 1;
}
#define PUFF_N 256
static int puff(TourPic *d, uint32_t s) {
    if (!pic(d, PUFF_N, PUFF_N)) return 0;
    for (int y = 0; y < PUFF_N; y++)
        for (int x = 0; x < PUFF_N; x++) {
            float u = ((float)x + 0.5f) / PUFF_N * 2.0f - 1.0f, v = ((float)y + 0.5f) / PUFF_N * 2.0f - 1.0f, r = sqrtf(u * u + v * v);
            float n = fbm(u * 2.2f + 8.0f, v * 2.2f + 8.0f, 4096, 5, s), m = fbm(u * 2.2f + 8.35f, v * 2.2f + 8.45f, 4096, 4, s);
            float a = ss(0.02f, 0.62f, (1.0f - r) * 1.15f + 0.62f * n - 0.10f) * ss(1.0f, 0.72f, r);
            float l = 0.955f + 0.20f * (n - m);                 /* lit from the upper left */
            d->px[y * PUFF_N + x] = argb(l * 0.99f, l, fminf(1.0f, l * 1.03f), a);
        }
    return 1;
}

/* an arc of fire laid out straight: threads along it, soft at its sides; it goes round along */
#define ARC_W 512
#define ARC_H 64
static int arc(TourPic *d) {
    if (!pic(d, ARC_W, ARC_H)) return 0;
    for (int y = 0; y < ARC_H; y++)
        for (int x = 0; x < ARC_W; x++) {
            float u = (float)x / ARC_W, v = ((float)y + 0.5f) / ARC_H * 2.0f - 1.0f;
            float w = perlin(u * 3.0f, v * 0.8f + 9.0f, 3, 61), c = v + 0.42f * w;
            float r0 = 1.0f - fabsf(perlin(u * 2.0f, c * 4.0f + 20.0f, 2, 67)) * 3.4f, r1 = 1.0f - fabsf(perlin(u * 4.0f, c * 9.0f + 60.0f, 4, 71)) * 3.0f;
            float body = c01(0.5f + 1.1f * perlin(u * 5.0f, v * 1.5f + 40.0f, 5, 73));
            r0 = c01(r0); r1 = c01(r1);
            float a = expf(-c * c * 3.2f) * (0.16f + 0.62f * r0 * r0 * (0.4f + 0.6f * body) + 0.42f * r1 * r1 * body) * ss(1.0f, 0.55f, fabsf(v));
            d->px[y * ARC_W + x] = argb(1.0f, 1.0f, 1.0f, a);
        }
    return 1;
}

/* ------------------------------------------------------------------ the camera and its triangles */
static SDL_Renderer *R;
static struct { V3 p, r, u, f; float foc, cx, cy; int w, h; } C;
#define NEAR 0.02f

static void face(V3 f, V3 up) {
    C.f = unit(f);
    C.r = unit(cross(up, C.f));
    C.u = cross(C.f, C.r);
}
static int project(V3 w, float *x, float *y, float *z) {
    V3 d = sub(w, C.p);
    *z = dot(d, C.f);
    if (*z < NEAR) { *x = *y = 0.0f; return 0; }
    *x = C.cx + dot(d, C.r) * C.foc / *z;
    *y = C.cy - dot(d, C.u) * C.foc / *z;
    return 1;
}

#define NR 60
#define NS 120
#define MAXV ((NR + 1) * (NS + 1))
static SDL_Vertex vx[MAXV];
static int ix[NR * NS * 6], nx;
typedef struct { V3 n; float z, x, y, mu, edge; int ok; } Pt;   /* mu: how squarely it faces the eye; edge: 0 at the ball's very edge */
static Pt pt[MAXV];
static int nr, ns;
static struct { V3 o, a, b, c; float r, d, most; } cap;         /* the ball: its middle, the way to the eye, two across; how far
                                                                  * round it can be seen */
static void look_mode(SDL_BlendMode m) { SDL_SetRenderDrawBlendMode(R, m); }
static void draw(SDL_Texture *t, SDL_BlendMode m, int n) {
    if (!nx) return;
    if (t) SDL_SetTextureBlendMode(t, m);
    look_mode(m);
    SDL_RenderGeometry(R, t, vx, n, ix, nx);
}
/* the part of a ball the eye sees; 0: none of it is in the picture */
static int cap_make(V3 o, float r) {
    V3 d = sub(C.p, o);
    cap.o = o; cap.r = r; cap.d = len(d);
    if (cap.d <= r * 1.0005f) return 0;
    cap.a = mul(d, 1.0f / cap.d);
    V3 side = fabsf(cap.a.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0);
    cap.b = unit(cross(side, cap.a));
    cap.c = cross(cap.a, cap.b);
    cap.most = acosf(r / cap.d);
    float x, y, z, wide = asinf(r / cap.d);
    if (acosf(c01(-dot(cap.a, C.f) * 0.5f + 0.5f) * 2.0f - 1.0f) > wide + 1.15f) return 0;   /* (behind us) */
    float px = project(o, &x, &y, &z) ? r * C.foc / z : 1e6f;
    nr = (int)fminf(NR, fmaxf(10.0f, px / 7.0f));
    ns = (int)fminf(NS, fmaxf(28.0f, px / 3.0f));
    int n = 0;
    float round = r / sqrtf(cap.d * cap.d - r * r) * C.foc, soft = cap.most, lo = 0.0f;   /* the ring a pixel and a half inside its edge: */
    for (int k = 0; k < 22; k++) {                              /* (so the edge is no staircase) */
        float al = (lo + soft) * 0.5f;
        if (sinf(al) * r / (cap.d - r * cosf(al)) * C.foc < round - 1.5f) lo = al; else soft = al;
    }
    for (int i = 0; i <= nr; i++) {
        float s = (float)i / (float)(nr - 1), al = i == nr ? cap.most : 0.5f * (lo * s + asinf(s * sinf(lo))), sa = sinf(al), ca = cosf(al);
        for (int j = 0; j <= ns; j++) {
            float th = 2.0f * PI * (float)(j == ns ? 0 : j) / (float)ns;
            Pt *q = &pt[n++];
            q->n = add(mul(cap.a, ca), mul(add(mul(cap.b, cosf(th)), mul(cap.c, sinf(th))), sa));
            V3 w = add(o, mul(q->n, r));
            q->ok = project(w, &q->x, &q->y, &q->z);
            q->mu = c01(dot(q->n, unit(sub(C.p, w))));
            q->edge = i == nr ? 0.0f : 1.0f;
        }
    }
    nx = 0;
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < ns; j++) {
            int p = i * (ns + 1) + j, q = p + ns + 1;
            if (!pt[p].ok || !pt[p + 1].ok || !pt[q].ok || !pt[q + 1].ok) continue;
            ix[nx++] = p; ix[nx++] = q; ix[nx++] = q + 1;
            ix[nx++] = p; ix[nx++] = q + 1; ix[nx++] = p + 1;
        }
    for (int i = 0; i < n; i++) { vx[i].position.x = pt[i].x; vx[i].position.y = pt[i].y; }
    return n;
}

/* a picture laid on a ball from one spot outward */
typedef struct { V3 up, east, north; float sx, sy, k; int w, h, fold; } Laid;   /* the spot's way out of the ball; map pixels a radian */
static void laid_at(const Laid *l, V3 n, float *u, float *v) {
    float c = dot(n, l->up), e = dot(n, l->east), m = dot(n, l->north), s = sqrtf(e * e + m * m), a = atan2f(s, c);
    float k = s > 1e-6f ? a / s * l->k : l->k;
    *u = (l->sx + e * k) / (float)l->w;
    float y = (l->sy - m * k) / (float)l->h;
    if (l->fold) { y = fabsf(y); y -= 2.0f * floorf(y * 0.5f); if (y > 1.0f) y = 2.0f - y; }   /* (a map that ends north and south: back again) */
    *v = y;
}

/* it, in the sizes there are of it (q: how many of them down a pixel of it is one of the screen's): one is there whole while
 * its pixels are no smaller than the screen's, gone half a size further */
static void laid_draw(const Laid *l, SDL_Texture *const *tex, int levels, int n, const float *q, const SDL_FColor *col, SDL_BlendMode m) {
    static float a[MAXV];
    for (int i = 0; i < n; i++) laid_at(l, pt[i].n, &vx[i].tex_coord.x, &vx[i].tex_coord.y);
    float most = -9.0f, least = 9.0f;
    for (int i = 0; i < n; i++) if (pt[i].ok) { most = fmaxf(most, q[i]); least = fminf(least, q[i]); }
    int from = (int)ceilf(most - 0.5f), to = (int)floorf(least + 0.5f);
    if (from > levels - 1) from = levels - 1;
    if (from < 0) from = 0;
    if (to < 0) to = 0;
    if (to > from) to = from;
    for (int L = from; L >= to; L--) {
        if (!tex[L]) continue;
        int any = 0;
        for (int i = 0; i < n; i++) {
            a[i] = L == from ? 1.0f : c01(((float)L + 0.5f - q[i]) / 0.5f);
            any |= a[i] > 0.0f && pt[i].ok;
            vx[i].color = col[i];
            vx[i].color.a *= a[i] * pt[i].edge;
        }
        if (any) draw(tex[L], m, n);
    }
}

/* ------------------------------------------------------------------ what is up there */
static SDL_Texture *t_world[2][6], *t_sea, *t_cloud[2][3], *t_fire[2], *t_sky, *t_puff[3], *t_town[2], *t_glow, *t_arc;
static int world_w[2], world_h[2], town_w, town_h;

/* a soft spot of light */
static void spot(float x, float y, float r, Rgb c, float a) {
    if (a <= 0.0f || x + r < 0 || y + r < 0 || x - r > (float)C.w || y - r > (float)C.h) return;
    SDL_FRect d = {x - r, y - r, r * 2.0f, r * 2.0f};
    SDL_SetTextureBlendMode(t_glow, SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(t_glow, c.r, c.g, c.b);
    SDL_SetTextureAlphaModFloat(t_glow, a);
    SDL_RenderTexture(R, t_glow, NULL, &d);
}

static void heavens(float a) {
    static SDL_Vertex v[33 * 65];
    static int id[32 * 64 * 6];
    static float zz[33 * 65];
    int n = 0, k = 0;
    for (int i = 0; i <= 32; i++)
        for (int j = 0; j <= 64; j++) {
            float az = (float)j / 64.0f * 2.0f * PI, el = PI * (0.5f - (float)i / 32.0f);
            V3 d = v3(cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az));
            float z = dot(d, C.f);
            zz[n] = z;
            v[n].position.x = C.cx + dot(d, C.r) * C.foc / fmaxf(z, 0.05f);
            v[n].position.y = C.cy - dot(d, C.u) * C.foc / fmaxf(z, 0.05f);
            v[n].tex_coord.x = (float)j / 64.0f;
            v[n].tex_coord.y = (float)i / 32.0f;
            v[n].color = (SDL_FColor){a, a, a, 1.0f};
            n++;
        }
    for (int i = 0; i < 32; i++)
        for (int j = 0; j < 64; j++) {
            int p = i * 65 + j, q = p + 65;
            if (zz[p] < 0.2f || zz[p + 1] < 0.2f || zz[q] < 0.2f || zz[q + 1] < 0.2f) continue;
            id[k++] = p; id[k++] = q; id[k++] = q + 1; id[k++] = p; id[k++] = q + 1; id[k++] = p + 1;
        }
    SDL_SetTextureBlendMode(t_sky, SDL_BLENDMODE_NONE);
    if (k) SDL_RenderGeometry(R, t_sky, v, n, id, k);
}

#define STARS 3400
static struct { V3 d; float m; Rgb c; } star[STARS];
static void stars_make(void) {
    static const Rgb T[5] = {{0.70f, 0.80f, 1.0f}, {0.86f, 0.91f, 1.0f}, {1.0f, 1.0f, 1.0f}, {1.0f, 0.93f, 0.78f}, {1.0f, 0.80f, 0.60f}};
    for (uint32_t i = 0; i < STARS; i++) {
        V3 d;
        for (uint32_t k = 0;; k++) {                            /* (more of them along the band) */
            float z = rnd(i * 7 + k * 131071u, 1) * 2.0f - 1.0f, a = rnd(i * 7 + k * 131071u, 2) * 2.0f * PI, s = sqrtf(1.0f - z * z);
            d = v3(s * cosf(a), z, s * sinf(a));
            float off = dot(d, BAND);
            if (rnd(i * 7 + k * 131071u, 3) < 0.30f + 0.70f * expf(-off * off / 0.05f) || k > 20) break;
        }
        star[i].d = d;
        star[i].m = powf(rnd(i, 4), 7.0f);                      /* a few bright ones, many faint */
        star[i].c = T[hash2((int)i, 5, 9) % 5];
    }
}
static void stars(float a) {
    static SDL_Vertex v[STARS * 4];
    static int id[STARS * 6];
    int n = 0, k = 0;
    float px = (float)C.h / 1080.0f;
    if (px < 0.55f) px = 0.55f;
    for (int i = 0; i < STARS; i++) {
        float z = dot(star[i].d, C.f);
        if (z < 0.3f) continue;
        float x = C.cx + dot(star[i].d, C.r) * C.foc / z, y = C.cy - dot(star[i].d, C.u) * C.foc / z;
        if (x < -9 || y < -9 || x > (float)C.w + 9 || y > (float)C.h + 9) continue;
        float r = (1.7f + 4.6f * star[i].m) * px, b = (0.30f + 0.70f * star[i].m + 0.22f * rnd((uint32_t)i, 6)) * a;
        for (int c = 0; c < 4; c++) {
            SDL_Vertex *q = &v[n + c];
            q->position.x = x + (c & 1 ? r : -r);
            q->position.y = y + (c & 2 ? r : -r);
            q->tex_coord.x = c & 1 ? 1.0f : 0.0f;
            q->tex_coord.y = c & 2 ? 1.0f : 0.0f;
            q->color = (SDL_FColor){star[i].c.r, star[i].c.g, star[i].c.b, fminf(1.0f, b)};
        }
        id[k++] = n; id[k++] = n + 1; id[k++] = n + 3; id[k++] = n; id[k++] = n + 3; id[k++] = n + 2;
        n += 4;
    }
    SDL_SetTextureBlendMode(t_glow, SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(t_glow, 1, 1, 1);
    SDL_SetTextureAlphaModFloat(t_glow, 1);
    if (k) SDL_RenderGeometry(R, t_glow, v, n, id, k);
}

/* a skirt of light round a ball's edge: from `in` of its radius to `out`, going by the power p; how(j) its strength there */
#define SKIRT 9
static void skirt(float in, float out, float p, Rgb c, const float *how, float a, SDL_BlendMode m) {
    static SDL_Vertex v[(NS * 2 + 1) * (SKIRT + 1)];
    static int id[NS * 2 * SKIRT * 6];
    static int ok[(NS * 2 + 1) * (SKIRT + 1)];
    int n = 0, k = 0, seg = NS * 2;
    float cm = cosf(cap.most), sm = sinf(cap.most);
    for (int j = 0; j <= seg; j++) {
        float th = 2.0f * PI * (float)(j == seg ? 0 : j) / (float)seg;
        V3 w = add(mul(cap.b, cosf(th)), mul(cap.c, sinf(th)));
        for (int i = 0; i <= SKIRT; i++) {
            float s = (float)i / SKIRT, e = in + (out - in) * s * s, f = i == 0 ? 1.0f : powf(1.0f - s, p);
            float z;
            V3 at = add(cap.o, mul(add(mul(cap.a, cm), mul(w, sm)), cap.r * e));
            ok[n] = project(at, &v[n].position.x, &v[n].position.y, &z);
            v[n].tex_coord.x = v[n].tex_coord.y = 0.0f;
            float g = f * how[j % seg] * a;
            if (e < 1.0f) g *= ss(in - 0.0001f, 1.0f, e);
            v[n].color = (SDL_FColor){c.r, c.g, c.b, c01(g)};
            n++;
        }
    }
    for (int j = 0; j < seg; j++)
        for (int i = 0; i < SKIRT; i++) {
            int p0 = j * (SKIRT + 1) + i, q = p0 + SKIRT + 1;
            if (!ok[p0] || !ok[p0 + 1] || !ok[q] || !ok[q + 1]) continue;
            id[k++] = p0; id[k++] = p0 + 1; id[k++] = q + 1; id[k++] = p0; id[k++] = q + 1; id[k++] = q;
        }
    look_mode(m);
    if (k) SDL_RenderGeometry(R, NULL, v, n, id, k);
}

/* ---- Algol */
#define SUN_R 60.0f
/* an arc of fire: its feet in the star at two spots, standing `high` over it; three sheets of threads, one in the
 * other, that run along it */
static void loop(V3 foot0, V3 foot1, float high, float lean, float wide, float t, float a, uint32_t salt, int pass) {
    enum { N = 48, SHEETS = 4 };
    static SDL_Vertex v[(N + 1) * 2];
    static int id[N * 6];
    float apart = acosf(c01(dot(foot0, foot1) * 0.5f + 0.5f) * 2.0f - 1.0f), sn = sinf(apart);
    V3 over = unit(cross(sub(foot1, foot0), add(foot0, foot1)));
    for (int k = 0; k < SHEETS; k++) {
        static const float H[SHEETS] = {1.0f, 1.0f, 0.85f, 1.12f}, WD[SHEETS] = {2.1f, 1.0f, 0.70f, 0.85f}, BR[SHEETS] = {0.20f, 1.0f, 0.85f, 0.55f};   /* (the first: their glow) */
        float h = high * H[k], w = wide * WD[k], br = BR[k];
        float X[N + 1], Y[N + 1], Z[N + 1], past[N + 1], stand[N + 1];   /* past: over the star's horizon, to our side; stand: out of it */
        int ok[N + 1];
        for (int i = 0; i <= N; i++) {
            float u = (float)i / N, s = fmaxf(0.0f, sinf(PI * u)), g = 0.5f - 0.5f * cosf(PI * u);
            V3 p = add(mul(foot0, sinf((1.0f - g) * apart) / sn), mul(foot1, sinf(g * apart) / sn));   /* (straight up at its feet) */
            p = add(mul(p, SUN_R * (0.960f + h * powf(s, 0.80f))), mul(over, SUN_R * h * s * (lean + 0.05f * sinf(5.0f * u + t * 0.7f + (float)salt))));
            ok[i] = project(p, &X[i], &Y[i], &Z[i]);
            past[i] = dot(p, cap.a) / SUN_R - SUN_R / cap.d;
            stand[i] = len(p) / SUN_R;
        }
        int n = 0, q = 0;
        float run = rnd(salt, 3 + (uint32_t)k) + t * (0.10f + 0.05f * (float)k) * (salt & 1 ? 1.0f : -1.0f);
        for (int i = 0; i <= N; i++) {
            int i0 = i ? i - 1 : 0, i1 = i < N ? i + 1 : N;
            float dx = X[i1] - X[i0], dy = Y[i1] - Y[i0], l = sqrtf(dx * dx + dy * dy), u = (float)i / N, s = sinf(PI * u);
            if (l < 1e-3f) { dx = 1; dy = 0; l = 1; }
            float hw = ok[i] ? w * (0.55f + 0.45f * s) * SUN_R * C.foc / fmaxf(Z[i], 0.5f) : 0.0f;
            float near = ss(5.0f, 26.0f, Z[i]);                 /* (not in our face) */
            float foot = 1.0f - ss(-0.04f, 0.10f, past[i]) * (1.0f - ss(0.995f, 1.10f, stand[i]));   /* a foot this side comes out of the fire softly, */
            if (past[i] > 0.0f) foot *= ss(0.990f, 1.005f, stand[i]);   /* one on the far side goes down behind its edge */
            for (int e = 0; e < 2; e++) {
                SDL_Vertex *p = &v[n++];
                p->position.x = X[i] + (e ? -dy : dy) / l * hw;
                p->position.y = Y[i] + (e ? dx : -dx) / l * hw;
                p->tex_coord.x = k ? u * (0.40f + apart * 0.35f) + run : 0.5f;
                p->tex_coord.y = e ? 0.99f : 0.01f;
                p->color = (SDL_FColor){1.0f, mix(0.66f, 0.40f, s), mix(0.22f, 0.10f, s), c01(a * br * near * foot)};
            }
            if (i && ok[i] && ok[i - 1] && (past[i] + past[i - 1] > 0.0f) == pass) {
                int b = n - 4;
                id[q++] = b; id[q++] = b + 1; id[q++] = b + 3; id[q++] = b; id[q++] = b + 3; id[q++] = b + 2;
            }
        }
        SDL_Texture *tx = k ? t_arc : t_glow;
        SDL_SetTextureBlendMode(tx, SDL_BLENDMODE_ADD);
        SDL_SetTextureColorModFloat(tx, 1, 1, 1);
        SDL_SetTextureAlphaModFloat(tx, 1);
        if (q) SDL_RenderGeometry(R, tx, v, n, id, q);
    }
}

static V3 round_sun(float across, float ahead) {                /* a spot of the star: degrees to the side of its top, and before it */
    float a = across * PI / 180.0f, b = ahead * PI / 180.0f;
    return v3(sinf(a) * cosf(b), cosf(a) * cosf(b), sinf(b));
}
static void algol(float t) {
    static SDL_FColor col[MAXV];
    static float q[MAXV], how[NS * 2];
    V3 o = v3(0, 0, 0);
    int n = cap_make(o, SUN_R);
    if (!n) return;
    float x, y, z, d = cap.d, big = project(o, &x, &y, &z) ? SUN_R * C.foc / sqrtf(fmaxf(1.0f, d * d - SUN_R * SUN_R)) : 0.0f;
    if (big > 0.0f && z > 0.0f) {                               /* its glare over the sky */
        float far = ss(1.0f, 2.2f, d / SUN_R);
        spot(x, y, big * 5.2f, (Rgb){1.0f, 0.34f, 0.08f}, 0.34f * far);
        spot(x, y, big * 2.5f, (Rgb){1.0f, 0.52f, 0.16f}, 0.55f * far);
    }
    for (int j = 0; j < NS * 2; j++) {                          /* its crown: rays that shift */
        float th = 2.0f * PI * (float)j / (NS * 2), c = cosf(th), s = sinf(th);
        float r0 = 0.5f + 0.9f * fbm(c * 2.6f + 40.0f, s * 2.6f + 40.0f + t * 0.10f, 4096, 4, 7);
        float r1 = 0.5f + 1.0f * fbm(c * 9.0f + 80.0f + t * 0.16f, s * 9.0f + 80.0f, 4096, 3, 19);
        how[j] = c01(0.25f + 0.75f * r0 * (0.55f + 0.45f * r1));
    }
    skirt(0.97f, 1.95f, 2.6f, (Rgb){1.0f, 0.36f, 0.07f}, how, 0.62f, SDL_BLENDMODE_ADD);
    skirt(0.97f, 1.34f, 2.2f, (Rgb){1.0f, 0.60f, 0.20f}, how, 0.85f, SDL_BLENDMODE_ADD);
    skirt(0.98f, 1.07f, 1.8f, (Rgb){1.0f, 0.70f, 0.30f}, how, 0.70f, SDL_BLENDMODE_ADD);
    static const float LOOPS[][7] = {   /* its feet, degrees (across, ahead) twice; how high; its lean; how thick */
        {-30, -2, 18, 10, 0.34f, 0.10f, 0.095f}, {-80, -2, -56, 4, 0.17f, 0.1f, 0.050f}, {48, 6, 74, -6, 0.22f, -0.1f, 0.060f},
        {-34, 36, -12, 50, 0.17f, 0.2f, 0.050f}, {104, 0, 124, 2, 0.15f, 0.1f, 0.045f}, {12, 46, 34, 38, 0.15f, 0.2f, 0.045f},
        {-20, -46, -4, -54, 0.09f, 0.4f, 0.034f}, {-128, 0, -108, 0, 0.16f, 0.1f, 0.045f}};
    /* (what is past its horizon first, then its face, then what is before it) */
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < sizeof LOOPS / sizeof LOOPS[0]; i++)
            loop(round_sun(LOOPS[i][0], LOOPS[i][1]), round_sun(LOOPS[i][2], LOOPS[i][3]), LOOPS[i][4], LOOPS[i][5], LOOPS[i][6], t, 0.95f,
                 400u + (uint32_t)i * 9u, pass);
        if (pass) break;
        Laid l = {v3(0, 0.6f, -0.8f), {0, 0, 0}, {0, 0, 0}, 0, 0, 768.0f / 0.62f, FIRE_N, FIRE_N, 0};
        l.up = unit(l.up);
        l.east = v3(1, 0, 0);
        l.north = cross(l.up, l.east);
        for (int i = 0; i < n; i++) {
            float m = pt[i].mu, e = powf(1.0f - m, 3.0f);
            q[i] = 0.0f;
            col[i] = (SDL_FColor){1.0f, 0.60f + 0.40f * powf(m, 0.6f), 0.30f + 0.70f * powf(m, 0.8f), 1.0f};
            (void)e;
        }
        l.sx = t * 9.0f; l.sy = t * 5.0f;
        laid_draw(&l, &t_fire[0], 1, n, q, col, SDL_BLENDMODE_BLEND);
        for (int i = 0; i < n; i++) col[i] = (SDL_FColor){1.0f, 0.95f, 0.85f, 0.75f};
        l.k *= 0.61f; l.sx = 210.0f - t * 13.0f; l.sy = 90.0f + t * 8.0f;
        laid_draw(&l, &t_fire[1], 1, n, q, col, SDL_BLENDMODE_ADD);
        l.k *= 3.3f; l.sx = 40.0f + t * 22.0f; l.sy = 300.0f - t * 11.0f;
        for (int i = 0; i < n; i++) col[i].a = 0.32f;
        laid_draw(&l, &t_fire[1], 1, n, q, col, SDL_BLENDMODE_ADD);
        for (int i = 0; i < n; i++) {                           /* its edge, brighter and redder: the depth of its air */
            float e = powf(1.0f - pt[i].mu, 2.4f);
            vx[i].color = (SDL_FColor){1.0f, 0.55f, 0.16f, 0.80f * e * pt[i].edge};
        }
        draw(NULL, SDL_BLENDMODE_BLEND, n);
    }
}

/* ---- the planets */
typedef struct { V3 o; float r; V3 sun; V3 up, east, north; float sx, sy; Rgb air, haze, night, shade; float dim, dusk; } World;   /* (its clouds' shade on the ground, how strong; how red its evening) */
static World W[2];                                             /* Motavia, Dezolis */

static void world(int w, float t) {
    static SDL_FColor col[MAXV];
    static float q[MAXV], lit[MAXV], how[NS * 2];
    const World *p = &W[w];
    int n = cap_make(p->o, p->r);
    if (!n) return;
    float D = (float)(world_w[w] < world_h[w] ? world_w[w] : world_h[w]), K = D / PI, alt = cap.d - p->r;
    Laid l = {p->up, p->east, p->north, p->sx, p->sy, K, world_w[w], world_h[w], w == 1};
    for (int i = 0; i < n; i++) {
        float s = dot(pt[i].n, p->sun);
        lit[i] = ss(-0.10f, 0.62f, s) * (0.86f + 0.14f * c01(s));
        float k = C.foc * p->r / K / fmaxf(pt[i].z, NEAR) * sqrtf(fmaxf(pt[i].mu, 0.08f));   /* screen pixels to one of the map's */
        q[i] = -log2f(k);
        float warm = ss(0.45f, 0.0f, s) * p->dusk;                        /* the evening's edge: a little redder */
        col[i] = (SDL_FColor){p->night.r + lit[i], p->night.g + lit[i] * (1.0f - 0.16f * warm), p->night.b + lit[i] * (1.0f - 0.34f * warm), 1.0f};
        col[i].r = fminf(col[i].r, 1.0f); col[i].g = fminf(col[i].g, 1.0f); col[i].b = fminf(col[i].b, 1.0f);
    }
    SDL_SetTextureScaleMode(t_world[w][0], C.foc * p->r / K / fmaxf(alt, NEAR) > 1.6f ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
    laid_draw(&l, t_world[w], 6, n, q, col, SDL_BLENDMODE_BLEND);
    if (w == 0 && t_sea) {                                      /* the sun on its seas */
        int any = 0;
        for (int i = 0; i < n; i++) {
            V3 e = unit(sub(C.p, add(p->o, mul(pt[i].n, p->r)))), h = unit(add(e, p->sun));
            float g = powf(c01(dot(h, pt[i].n)), 26.0f) * lit[i];
            any |= g > 0.02f;
            col[i] = (SDL_FColor){1.0f, 0.93f, 0.78f, 0.62f * g};
        }
        SDL_Texture *one[1] = {t_sea};
        if (any) laid_draw(&l, one, 1, n, q, col, SDL_BLENDMODE_ADD);
    }
    /* its clouds: their shade on the ground, then themselves, a little over it */
    float high = 0.013f * p->r, low = ss(high * 1.15f, high * 6.0f, alt);   /* (gone by the time we are among them) */
    float kc = CLOUD_N / 1.25f;
    Laid lc = {p->up, p->east, p->north, 300.0f + t * 2.6f, 420.0f + t * 0.7f, kc, CLOUD_N, CLOUD_N, 0};
    if (low > 0.0f) {
        Laid sh = lc;
        V3 off = mul(sub(p->sun, mul(p->up, dot(p->sun, p->up))), 0.030f);
        sh.sx -= dot(off, p->east) * kc; sh.sy += dot(off, p->north) * kc;
        for (int i = 0; i < n; i++) {
            q[i] = -log2f(C.foc * p->r / kc / fmaxf(pt[i].z, NEAR) * sqrtf(fmaxf(pt[i].mu, 0.08f))) * 0.5f;
            col[i] = (SDL_FColor){p->shade.r, p->shade.g, p->shade.b, p->dim * low * lit[i]};
        }
        laid_draw(&sh, t_cloud[w], 3, n, q, col, SDL_BLENDMODE_BLEND);
    }
    for (int i = 0; i < n; i++) {                               /* the air over the ground: thicker towards the edge */
        float e = powf(1.0f - pt[i].mu, 2.6f), far = 0.05f;
        vx[i].color = (SDL_FColor){p->haze.r, p->haze.g, p->haze.b, c01((0.80f * e + far) * (0.04f + 0.96f * lit[i])) * pt[i].edge};
    }
    draw(NULL, SDL_BLENDMODE_BLEND, n);
    if (low > 0.0f) {
        n = cap_make(p->o, p->r + high);
        for (int i = 0; i < n; i++) {
            float s = dot(pt[i].n, p->sun), b = ss(-0.12f, 0.55f, s), warm = ss(0.40f, 0.0f, s) * p->dusk;
            float k = C.foc * p->r / kc / fmaxf(pt[i].z, NEAR) * sqrtf(fmaxf(pt[i].mu, 0.08f));
            q[i] = -log2f(k) * 0.5f;
            col[i] = (SDL_FColor){0.02f + 0.98f * b, 0.02f + 0.98f * b * (1.0f - 0.20f * warm), 0.04f + 0.96f * b * (1.0f - 0.38f * warm), low * ss(0.02f, 0.34f, pt[i].mu) * (0.70f + 0.30f * pt[i].mu)};
        }
        laid_draw(&lc, t_cloud[w], 3, n, q, col, SDL_BLENDMODE_BLEND);
    }
    if (!cap_make(p->o, p->r)) return;
    for (int j = 0; j < NS * 2; j++) {                          /* the air past its edge */
        float th = 2.0f * PI * (float)j / (NS * 2);
        V3 at = add(mul(cap.a, cosf(cap.most)), mul(add(mul(cap.b, cosf(th)), mul(cap.c, sinf(th))), sinf(cap.most)));
        how[j] = 0.03f + 0.97f * ss(-0.30f, 0.45f, dot(at, p->sun));
    }
    skirt(0.985f, 1.034f, 1.5f, p->haze, how, 0.62f, SDL_BLENDMODE_BLEND);
    skirt(0.985f, 1.090f, 2.3f, p->air, how, 0.50f, SDL_BLENDMODE_ADD);
}

/* specks adrift, that say how fast it goes: a box of them that goes on for ever */
static void specks(float t, V3 was, float a) {
    enum { N = 260 };
    const float B = 520.0f;
    if (a <= 0.0f) return;
    static SDL_Vertex v[N * 4];
    static int id[N * 6];
    int n = 0, k = 0;
    (void)t;
    V3 back = sub(was, C.p);
    float bl = len(back), most = 16.0f;
    if (bl > most) back = mul(back, most / bl);
    for (uint32_t i = 0; i < N; i++) {
        V3 d = sub(v3(rnd(i, 21) * B, rnd(i, 22) * B, rnd(i, 23) * B), C.p);
        d.x -= B * floorf(d.x / B + 0.5f); d.y -= B * floorf(d.y / B + 0.5f); d.z -= B * floorf(d.z / B + 0.5f);
        float x0, y0, z0, x1, y1, z1;
        if (!project(add(C.p, d), &x0, &y0, &z0) || z0 < 6.0f || !project(sub(add(C.p, d), back), &x1, &y1, &z1) || z1 < 4.0f) continue;
        float al = a * ss(B * 0.5f, B * 0.18f, z0) * ss(6.0f, 22.0f, z0) * (0.35f + 0.65f * rnd(i, 24));
        if (al <= 0.01f) continue;
        float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy), w = fmaxf(0.8f, 0.10f * C.foc / z0);
        if (l < 1e-3f) { dx = 1; dy = 0; l = 1e-3f; }
        float ux = dx / fmaxf(l, 1.0f), uy = dy / fmaxf(l, 1.0f), nl = sqrtf(ux * ux + uy * uy);
        if (nl < 1e-3f) { ux = 1; uy = 0; nl = 1; }
        ux /= nl; uy /= nl;
        float ex = ux * w, ey = uy * w;
        al *= fminf(1.0f, 6.0f * w / (l + 2.0f * w) + 0.25f);
        const float P[4][2] = {{x0 - ex + -uy * w, y0 - ey + ux * w}, {x0 - ex + uy * w, y0 - ey - ux * w}, {x1 + ex + -uy * w, y1 + ey + ux * w}, {x1 + ex + uy * w, y1 + ey - ux * w}};
        for (int c = 0; c < 4; c++) {
            v[n + c].position.x = P[c][0]; v[n + c].position.y = P[c][1];
            v[n + c].tex_coord.x = c & 2 ? 1.0f : 0.0f; v[n + c].tex_coord.y = c & 1 ? 1.0f : 0.0f;
            v[n + c].color = (SDL_FColor){0.80f, 0.88f, 1.0f, c01(al)};
        }
        id[k++] = n; id[k++] = n + 1; id[k++] = n + 3; id[k++] = n; id[k++] = n + 3; id[k++] = n + 2;
        n += 4;
    }
    SDL_SetTextureBlendMode(t_glow, SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(t_glow, 1, 1, 1);
    SDL_SetTextureAlphaModFloat(t_glow, 1);
    if (k) SDL_RenderGeometry(R, t_glow, v, n, id, k);
}

/* ------------------------------------------------------------------ the way */
/* Over Algol; the two planets stand there, in the order they go round it, Motavia near and Dezolis beyond; on to the
 * nearer, the other going down behind its edge; through its clouds; over Aiedo; and in at Chaz's door. */
#define T_TURN 8.70f                             /* s: from here on it is all Motavia's */
#define T_MIST 13.20f                            /* in the thick of its clouds: the planet above, the town below */
#define T_DOOR 16.60f                            /* in at the door */
#define T_END  18.10f
#define AIEDO_X 576.0f                           /* the town's middle on Motavia's map ... */
#define AIEDO_Y 960.0f
#define DOOR_X 360.0f                            /* ... and Chaz's door in the town */
#define DOOR_Y 594.0f

/* t; where; which way: degrees to the right of ahead, and up; leaning */
static const float KEY[][7] = {
    {0.00f, -34.0f,   32.0f, -302.0f,   5.2f,  -4.5f,  3.0f},
    {1.70f, -28.0f,   44.0f, -214.0f,   5.8f,  -8.5f,  3.0f},
    {3.20f, -18.0f,   64.0f, -120.0f,   5.5f, -15.0f,  2.0f},
    {4.20f, -10.0f,   74.0f,  -62.0f,   3.5f, -20.0f,  0.0f},
    {5.00f,  -5.5f,   78.0f,  -24.0f,   1.8f, -19.0f, -1.0f},
    {5.70f,  -2.0f,   77.0f,    8.0f,   0.8f, -15.5f, -2.0f},
    {6.40f,   3.0f,   62.0f,   70.0f,   0.0f, -13.5f, -3.0f},
    {7.10f,  10.0f,   29.0f,  172.0f,  -1.5f, -12.0f, -3.0f},
    {7.80f,  18.0f,  -12.0f,  282.0f,  -4.0f, -10.5f, -1.0f},
    {8.70f,  26.0f,  -52.0f,  388.0f,  -8.0f,  -9.0f,  3.0f},
    {9.90f,  30.0f,  -84.0f,  474.0f, -12.0f,  -7.5f,  6.0f},
};
#define KEYS (int)(sizeof KEY / sizeof KEY[0])
static float bend[7][KEYS];                      /* how it bends at each (a natural spline: no jolt anywhere) */
static void bends_make(void) {
    for (int c = 1; c < 7; c++) {
        float u[KEYS], *m = bend[c];
        m[0] = u[0] = 0.0f;
        for (int i = 1; i < KEYS - 1; i++) {
            float h0 = KEY[i][0] - KEY[i - 1][0], h1 = KEY[i + 1][0] - KEY[i][0], g = h0 / (h0 + h1), p = g * m[i - 1] + 2.0f;
            m[i] = (g - 1.0f) / p;
            u[i] = (6.0f * ((KEY[i + 1][c] - KEY[i][c]) / h1 - (KEY[i][c] - KEY[i - 1][c]) / h0) / (h0 + h1) - g * u[i - 1]) / p;
        }
        m[KEYS - 1] = 0.0f;
        for (int i = KEYS - 2; i >= 0; i--) m[i] = m[i] * m[i + 1] + u[i];
    }
}
static float key(int c, float t) {               /* the curve through them; straight on past the last */
    int i = 0;
    while (i < KEYS - 2 && t >= KEY[i + 1][0]) i++;
    float h = KEY[i + 1][0] - KEY[i][0], b = c01((t - KEY[i][0]) / h), a = 1.0f - b;
    return a * KEY[i][c] + b * KEY[i + 1][c] + ((a * a * a - a) * bend[c][i] + (b * b * b - b) * bend[c][i + 1]) * h * h / 6.0f;
}
static V3 key_at(float t) { return v3(key(1, t), key(2, t), key(3, t)); }
static V3 aim(float yaw, float pitch) {
    float a = yaw * PI / 180.0f, b = pitch * PI / 180.0f;
    return v3(sinf(a) * cosf(b), sinf(b), cosf(a) * cosf(b));
}
static float hermite(float a, float ma, float b, float mb, float h, float u) {
    float u2 = u * u, u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * a + (u3 - 2 * u2 + u) * h * ma + (-2 * u3 + 3 * u2) * b + (u3 - u2) * h * mb;
}

static V3 spin(V3 v, V3 axis, float a) {
    float c = cosf(a), s = sinf(a);
    return add(add(mul(v, c), mul(cross(axis, v), s)), mul(axis, dot(axis, v) * (1.0f - c)));
}
static void place(World *w, V3 o, float r, V3 sun, V3 up, float turned, float sx, float sy) {
    w->o = o; w->r = r; w->sun = unit(sun); w->up = unit(up); w->sx = sx; w->sy = sy;
    V3 n = unit(sub(v3(0, 1, 0), mul(w->up, w->up.y)));
    w->north = spin(n, w->up, turned * PI / 180.0f);
    w->east = cross(w->north, mul(w->up, -1.0f));
}

static struct { V3 p, v, dir; float ln, dln; } turn;           /* how it comes to T_TURN */
#define LOW 9.0f                                 /* its height over Motavia in the mist (the ball: 50) */
static void way_make(void) {
    const World *m = &W[0];
    bends_make();
    turn.p = key_at(T_TURN);
    turn.v = mul(sub(key_at(T_TURN + 0.01f), key_at(T_TURN - 0.01f)), 50.0f);
    V3 d = sub(turn.p, m->o);
    float l = len(d);
    turn.dir = mul(d, 1.0f / l);
    turn.ln = logf(l - m->r);
    turn.dln = dot(turn.v, turn.dir) / (l - m->r);
}
static void way(float t) {
    const World *m = &W[0];
    V3 up = v3(0, 1, 0);
    if (t < T_TURN) {
        C.p = key_at(t);
        V3 f = aim(key(4, t), key(5, t));
        float ro = key(6, t) * PI / 180.0f;
        V3 r = unit(cross(up, f)), u = cross(f, r);
        face(f, add(mul(u, cosf(ro)), mul(r, sinf(ro))));
        return;
    }
    /* down to Motavia: its height by the logarithm (as fast to the eye the whole way), round it from where it came
     * to over the town */
    float T = T_MIST - T_TURN, u = (t - T_TURN) / T, s = ss5(c01(u * 1.02f));
    float ln = hermite(turn.ln, turn.dln, logf(LOW), -0.62f, T, fminf(u, 1.0f)) - (u > 1.0f ? 0.62f * (t - T_MIST) : 0.0f);
    float ang = acosf(c01(dot(turn.dir, m->up) * 0.5f + 0.5f) * 2.0f - 1.0f), sn = sinf(ang);
    V3 dir = sn > 1e-4f ? add(mul(turn.dir, sinf((1.0f - s) * ang) / sn), mul(m->up, sinf(s * ang) / sn)) : m->up;
    C.p = add(m->o, mul(dir, m->r + expf(ln)));
    V3 f0 = aim(key(4, t), key(5, t)), at = add(m->o, mul(m->up, m->r * ss(0.10f, 0.70f, u)));   /* its middle, then the town */
    V3 f = unit(blend(f0, unit(sub(at, C.p)), ss(0.0f, 0.42f, u)));
    float ro = key(6, t) * PI / 180.0f * (1.0f - ss(0.2f, 0.8f, u));
    V3 r = unit(cross(up, f)), uu = cross(f, r);
    uu = add(mul(uu, cosf(ro)), mul(r, sinf(ro)));
    face(f, unit(blend(uu, m->north, ss(0.35f, 0.96f, u))));
}

/* everything in its place. Outward from Algol: Motavia, then Dezolis (Palma, the first, is gone; Rykros, the fourth, nobody knows of yet) */
static void worlds_make(void) {
    place(&W[0], v3(-52.0f, -124.0f, 610.0f), 50.0f, v3(-0.60f, 0.46f, -0.66f), v3(-0.46f, 0.20f, -0.86f), 34.0f, AIEDO_X, AIEDO_Y);
    W[0].air = (Rgb){1.0f, 0.74f, 0.46f}; W[0].haze = (Rgb){0.94f, 0.86f, 0.76f}; W[0].night = (Rgb){0.012f, 0.016f, 0.035f};
    W[0].shade = (Rgb){0.0f, 0.01f, 0.05f}; W[0].dim = 0.42f; W[0].dusk = 1.0f;
    place(&W[1], v3(136.0f, -108.0f, 1110.0f), 60.0f, v3(-0.66f, 0.56f, -0.50f), v3(-0.45f, 0.42f, -0.79f), -20.0f, 1900.0f, 980.0f);
    W[1].air = (Rgb){0.46f, 0.80f, 1.0f}; W[1].haze = (Rgb){0.80f, 0.94f, 1.0f}; W[1].night = (Rgb){0.010f, 0.020f, 0.045f};
    W[1].shade = (Rgb){0.10f, 0.24f, 0.44f}; W[1].dim = 0.34f; W[1].dusk = 0.15f;
    way_make();
}

/* ------------------------------------------------------------------ Aiedo, from above */
/* how much of its map is in the picture from top to bottom (its pixels), its middle, how far we lean back */
static void over_town(float t, float asp, float *h, float *cx, float *cy, float *tilt) {
    float u = (t - T_MIST) / (T_DOOR - T_MIST);
    float h0 = fminf(1000.0f, (float)town_w / asp * 0.97f), h1 = 24.0f / fmaxf(1.0f, asp) * 0.80f;
    float ln = hermite(logf(h0), -0.55f, logf(h1), -1.9f, T_DOOR - T_MIST, fminf(u, 1.0f)) - (u > 1.0f ? 1.9f * (t - T_DOOR) : 0.0f);
    float g = ss5(c01(u / 0.80f));
    *h = expf(ln);
    *cx = mix((float)town_w * 0.5f, DOOR_X, g); *cy = mix((float)town_h * 0.5f - 20.0f, DOOR_Y, g);
    *tilt = 24.0f * PI / 180.0f * ss(0.0f, 0.25f, u) * (1.0f - ss(0.42f, 0.86f, u));
}
static void aiedo(float t) {
    enum { GX = 48, GY = 48 };
    static SDL_Vertex v[(GX + 1) * (GY + 1)];
    static int id[GX * GY * 6], ok[(GX + 1) * (GY + 1)];
    static float zz[(GX + 1) * (GY + 1)];
    float h, cx, cy, tilt;
    over_town(t, (float)C.w / (float)C.h, &h, &cx, &cy, &tilt);
    float yaw = 0.0f;
    /* the town flat before us, x to the right, y down the map; the eye over it, leant back to the south */
    float dist = C.foc * h / (float)C.h;
    V3 q = v3(cx, -cy, 0);
    C.p = add(q, v3(dist * sinf(tilt) * sinf(yaw), -dist * sinf(tilt), dist * cosf(tilt)));
    V3 f = unit(sub(q, C.p));
    C.f = f;
    C.r = v3(1, 0, 0);
    C.u = cross(C.r, C.f);                                      /* (right-handed here: x right, y north, z up) */
    int n = 0, k = 0;
    for (int j = 0; j <= GY; j++)
        for (int i = 0; i <= GX; i++) {
            float mx = (float)town_w * (float)i / GX, my = (float)town_h * (float)j / GY;
            ok[n] = project(v3(mx, -my, 0), &v[n].position.x, &v[n].position.y, &zz[n]);
            v[n].tex_coord.x = (float)i / GX;
            v[n].tex_coord.y = (float)j / GY;
            n++;
        }
    for (int j = 0; j < GY; j++)
        for (int i = 0; i < GX; i++) {
            int p = j * (GX + 1) + i, s = p + GX + 1;
            if (!ok[p] || !ok[p + 1] || !ok[s] || !ok[s + 1]) continue;
            id[k++] = p; id[k++] = s; id[k++] = s + 1; id[k++] = p; id[k++] = s + 1; id[k++] = p + 1;
        }
    float px = (float)C.h / h;                                  /* a map pixel on the screen */
    for (int pass = 0; pass < 2; pass++) {
        float a = pass ? c01((px - 0.62f) / 0.25f) : 1.0f;
        if (a <= 0.0f || (!pass && px > 0.90f)) continue;
        for (int i = 0; i < n; i++) v[i].color = (SDL_FColor){1, 1, 1, a};
        SDL_Texture *tx = t_town[pass ? 0 : 1];
        SDL_SetTextureScaleMode(tx, pass && px >= 1.6f ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(tx, SDL_BLENDMODE_BLEND);
        if (k) SDL_RenderGeometry(R, tx, v, n, id, k);
    }
    float sh = 0.34f * (1.0f - ss(0.30f, 0.62f, (t - T_MIST) / (T_DOOR - T_MIST)));            /* the clouds' shade going over it */
    if (sh > 0.0f) {
        for (int i = 0; i < n; i++) {
            v[i].tex_coord.x = v[i].tex_coord.x * 0.42f + 0.13f + t * 0.012f;
            v[i].tex_coord.y = v[i].tex_coord.y * 0.42f + 0.30f + t * 0.004f;
            v[i].color = (SDL_FColor){0.0f, 0.02f, 0.10f, sh};
        }
        SDL_SetTextureBlendMode(t_cloud[0][1], SDL_BLENDMODE_BLEND);
        if (k) SDL_RenderGeometry(R, t_cloud[0][1], v, n, id, k);
    }
}

/* the clouds we go down through: each passes us in its turn */
static void mist(float t) {
    enum { N = 46 };
    static const float SPAN = 1.25f;                            /* s: how long one is in coming */
    float w = ss(T_MIST - 0.42f, T_MIST - 0.04f, t) * (1.0f - ss(T_MIST + 0.04f, T_MIST + 0.46f, t));   /* white all round, for a moment */
    if (w > 0.0f) {                                             /* (behind them: their shapes stay) */
        look_mode(SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColorFloat(R, 0.90f, 0.93f, 0.97f, w);
        SDL_RenderFillRect(R, NULL);
        for (uint32_t i = 0; i < 24; i++) {                     /* a bank of them, from side to side */
            float s = (t - T_MIST) * 0.34f + 1.0f, gx = ((float)(i % 6) + 0.5f) / 6.0f - 0.5f, gy = ((float)(i / 6) + 0.5f) / 4.0f - 0.5f;
            float x = C.cx + (gx + 0.10f * (rnd(i, 81) - 0.5f)) * 1.24f * (float)C.w * s, y = C.cy + (gy + 0.16f * (rnd(i, 82) - 0.5f)) * 1.20f * (float)C.h * s;
            float rr = (0.17f * (float)C.w + 0.16f * (float)C.h) * (0.85f + 0.4f * rnd(i, 83)) * s;
            SDL_Texture *p = t_puff[(i * 7 + i / 6) % 3];
            SDL_FRect d = {x - rr, y - rr, rr * 2.0f, rr * 2.0f};
            SDL_SetTextureBlendMode(p, SDL_BLENDMODE_BLEND);
            SDL_SetTextureAlphaModFloat(p, 0.80f * w);
            SDL_RenderTextureRotated(R, p, NULL, &d, (double)(rnd(i, 85) * 360.0f), NULL, SDL_FLIP_NONE);
        }
    }
    for (uint32_t i = 0; i < N; i++) {                      /* (the last to pass is the nearest: drawn last) */
        float at = T_MIST + 0.80f - 1.75f * ((float)i + 0.5f) / N, left = at - t;   /* when it passes us */
        if (left <= 0.0f || left > SPAN) continue;
        float z = left / SPAN, near = 0.16f / (z + 0.02f);
        float ox = (rnd(i, 61) * 2.0f - 1.0f) * 0.85f, oy = (rnd(i, 62) * 2.0f - 1.0f) * 0.60f;
        float push = 0.16f + 0.10f * rnd(i, 63);            /* (none right in the middle, or we would see only it) */
        float ol = sqrtf(ox * ox + oy * oy);
        if (ol < push) { ox *= push / fmaxf(ol, 0.01f); oy *= push / fmaxf(ol, 0.01f); }
        float x = C.cx + ox * near * (float)C.h * 1.7f, y = C.cy + oy * near * (float)C.h * 1.7f;
        float r = (0.30f + 0.26f * rnd(i, 64)) * near * (float)C.h * 1.5f;
        float a = ss(1.0f, 0.45f, z) * ss(0.0f, 0.10f, z) * 0.92f;
        if (x + r < 0 || y + r < 0 || x - r > (float)C.w || y - r > (float)C.h || a <= 0.0f) continue;
        SDL_Texture *p = t_puff[i % 3];
        SDL_SetTextureBlendMode(p, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaModFloat(p, a);
        SDL_FRect d = {x - r, y - r, r * 2.0f, r * 2.0f};
        SDL_RenderTextureRotated(R, p, NULL, &d, (double)(rnd(i, 65) * 360.0f), NULL, SDL_FLIP_NONE);
    }
}

/* ------------------------------------------------------------------ what there is to hear (toursound.c) */
#define PLOT 32
static float canal[48][48];                      /* how much of each plot of the town is water */
static void canals_make(const TourPics *p) {
    memset(canal, 0, sizeof canal);
    for (int y = 0; y < p->th && y < 48 * PLOT; y++)
        for (int x = 0; x < p->tw && x < 48 * PLOT; x++) {
            unsigned c = p->town[(size_t)y * (size_t)p->tw + (size_t)x];
            int r = (int)(c >> 11) * 255 / 31, g = (int)(c >> 5 & 63) * 255 / 63, b = (int)(c & 31) * 255 / 31;
            if (b - (r > g ? r : g) > 50) canal[y / PLOT][x / PLOT] += 1.0f / (PLOT * PLOT);
        }
}
void tour_hear(float t, TourHear *h) {
    memset(h, 0, sizeof *h);
    h->star = 99.0f; h->alt = 9999.0f;
    h->mist = ss(T_MIST - 1.5f, T_MIST - 0.05f, t) * (1.0f - ss(T_MIST + 0.05f, T_MIST + 1.0f, t));
    h->door = ss(T_DOOR - 0.60f, T_DOOR + 0.10f, t);
    h->gone = ss(T_DOOR + 0.05f, T_END - 0.10f, t);
    if (t < T_MIST) {
        way(t);
        V3 s = unit(mul(C.p, -1.0f)), i = sub(W[1].o, C.p), m = sub(W[0].o, C.p);
        float di = len(i), dm = len(m), ri = asinf(W[1].r / di), rm = asinf(fminf(1.0f, W[0].r / dm)), apart = acosf(c01(dot(i, m) / (di * dm) * 0.5f + 0.5f) * 2.0f - 1.0f);
        h->star = len(C.p) / SUN_R;
        h->star_side = dot(s, C.r); h->star_ahead = dot(s, C.f);
        h->alt = dm - W[0].r;
        h->ice = ss(3.9f, 5.8f, t) * fminf(1.0f, ri / 0.075f) * ss(rm - ri, rm + ri, apart);   /* (gone behind Motavia: not heard) */
        h->ice_side = dot(i, C.r) / di;
        return;
    }
    float top, cx, cy, tilt, all = 0.0f, side = 0.0f;
    over_town(t, 16.0f / 9.0f, &top, &cx, &cy, &tilt);
    for (int y = 0; y < 48; y++)
        for (int x = 0; x < 48; x++) {
            float dx = ((float)x + 0.5f) * PLOT - cx, dy = ((float)y + 0.5f) * PLOT - cy, d2 = dx * dx + dy * dy + 0.5f * top * top + 90.0f * 90.0f, w = canal[y][x] / d2;
            all += w; side += w * dx / sqrtf(d2);
        }
    h->alt = 1.0f;
    h->town = (t - T_MIST) / (T_DOOR - T_MIST);
    h->water = fminf(1.0f, sqrtf(all) * 60.0f);
    h->water_side = all > 0.0f ? side / all : 0.0f;
}

static void black(float a) {
    if (a <= 0.0f) return;
    look_mode(SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColorFloat(R, 0, 0, 0, c01(a));
    SDL_RenderFillRect(R, NULL);
}

float tour_length(void) { return T_END; }

void tour_draw(int ow, int oh, float t) {
    C.w = ow; C.h = oh;
    C.cx = (float)ow / 2.0f; C.cy = (float)oh / 2.0f;
    C.foc = fminf(1.18f * (float)oh, 0.90f * (float)ow);
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(R, 0, 0, 0, 255);
    SDL_RenderClear(R);
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP);
    if (t < T_MIST) {
        way(fmaxf(0.0f, t - 1.0f / 40.0f));
        V3 was = C.p;
        way(t);
        float by_sun = ss(8.0f, 2.2f, len(C.p) / SUN_R);        /* (its light drowns the stars) */
        heavens(1.0f - 0.45f * by_sun);
        stars(1.0f - 0.55f * by_sun);
        world(1, t);                                            /* (the farther first) */
        world(0, t);
        if (C.p.z < 400.0f) algol(t);
        specks(t, was, ss(5.7f, 6.7f, t) * (1.0f - ss(8.8f, 10.2f, t)) * 0.8f);
    } else aiedo(t);
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
    mist(t);
    black(1.0f - ss(0.0f, 1.1f, t));
    black(ss(T_DOOR - 0.62f, T_DOOR, t));
}

/* ------------------------------------------------------------------ begin and end */
int tour_make(TourPics *p) {
    town_w = p->tw; town_h = p->th;
    worlds_make();
    canals_make(p);
    for (int i = 0; i < 2; i++) {
        if (!shrink565(&p->small[i][0], p->world[i], p->ww[i], p->wh[i], 2)) return 0;
        for (int l = 1; l < 5; l++) if (!shrink(&p->small[i][l], &p->small[i][l - 1], 2)) return 0;
    }
    if (!shrink565(&p->half, p->town, p->tw, p->th, 2) || !seas(&p->sea, &p->small[0][1])) return 0;
    if (!clouds(&p->cloud[0][0], 0.50f, 0.84f, 0.94f, 1000) || !clouds(&p->cloud[1][0], 0.44f, 0.86f, 0.90f, 2000)) return 0;
    for (int i = 0; i < 2; i++)
        for (int l = 1; l < 3; l++) if (!shrink(&p->cloud[i][l], &p->cloud[i][l - 1], 4)) return 0;
    if (!fires(&p->fire[0], &p->fire[1]) || !sky(&p->sky) || !arc(&p->arc)) return 0;
    for (int i = 0; i < 3; i++) if (!puff(&p->puff[i], 300u + 77u * (uint32_t)i)) return 0;
    p->sound = tour_sound(&p->sounds);              /* (none: it flies in silence) */
    return 1;
}
void tour_free(TourPics *p) {
    TourPic *all[] = {&p->small[0][0], &p->small[0][1], &p->small[0][2], &p->small[0][3], &p->small[0][4],
                      &p->small[1][0], &p->small[1][1], &p->small[1][2], &p->small[1][3], &p->small[1][4], &p->sea,
                      &p->cloud[0][0], &p->cloud[0][1], &p->cloud[0][2], &p->cloud[1][0], &p->cloud[1][1], &p->cloud[1][2],
                      &p->fire[0], &p->fire[1], &p->sky, &p->puff[0], &p->puff[1], &p->puff[2], &p->half, &p->arc};
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) { free(all[i]->px); all[i]->px = NULL; }
    free(p->sound);
    p->sound = NULL;
}

static SDL_Texture *up32(const TourPic *p) {
    SDL_Texture *t = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, p->w, p->h);
    if (t) { SDL_UpdateTexture(t, NULL, p->px, p->w * 4); SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR); }
    return t;
}
static SDL_Texture *up16(const uint16_t *px, int w, int h) {
    SDL_Texture *t = SDL_CreateTexture(R, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) { SDL_UpdateTexture(t, NULL, px, w * 2); SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR); }
    return t;
}

#define TOUR_TEXTURES {&t_world[0][0], &t_world[0][1], &t_world[0][2], &t_world[0][3], &t_world[0][4], &t_world[0][5], \
                       &t_world[1][0], &t_world[1][1], &t_world[1][2], &t_world[1][3], &t_world[1][4], &t_world[1][5], \
                       &t_cloud[0][0], &t_cloud[0][1], &t_cloud[0][2], &t_cloud[1][0], &t_cloud[1][1], &t_cloud[1][2], &t_fire[0], &t_fire[1], \
                       &t_sea, &t_sky, &t_puff[0], &t_puff[1], &t_puff[2], &t_town[0], &t_town[1], &t_glow, &t_arc}
int tour_begin(SDL_Renderer *r, const TourPics *p) {
    tour_done();
    R = r;
    for (int i = 0; i < 2; i++) {
        world_w[i] = p->ww[i]; world_h[i] = p->wh[i];
        t_world[i][0] = up16(p->world[i], p->ww[i], p->wh[i]);
        for (int l = 0; l < 5; l++) t_world[i][l + 1] = up32(&p->small[i][l]);
        for (int l = 0; l < 3; l++) t_cloud[i][l] = up32(&p->cloud[i][l]);
        t_fire[i] = up32(&p->fire[i]);
    }
    if (!t_world[1][0]) t_world[1][0] = t_world[1][1];
    town_w = p->tw; town_h = p->th;
    t_town[0] = up16(p->town, p->tw, p->th);
    t_town[1] = up32(&p->half);
    t_sea = up32(&p->sea);
    t_sky = up32(&p->sky);
    for (int i = 0; i < 3; i++) t_puff[i] = up32(&p->puff[i]);
    static uint32_t glow[64 * 64];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float u = ((float)x - 31.5f) / 31.5f, v = ((float)y - 31.5f) / 31.5f, d = sqrtf(u * u + v * v);
            float a = d >= 1.0f ? 0.0f : (expf(-d * d * 5.0f) - expf(-5.0f)) / (1.0f - expf(-5.0f));
            glow[y * 64 + x] = argb(1, 1, 1, a);
        }
    TourPic g = {64, 64, glow};
    t_glow = up32(&g);
    t_arc = up32(&p->arc);
    if (!t_world[0][0] || !t_world[0][1] || !t_world[1][1] || !t_town[0] || !t_sky || !t_glow || !t_arc || !t_fire[0]) { tour_done(); return 0; }
    /* each drawn once, a dot, before anything is seen: a driver brings a picture into the card's memory when it is first
     * drawn, and with a planet's map that took a whole picture's time in the middle of the flight */
    SDL_Texture **all[] = TOUR_TEXTURES;
    const SDL_FRect dot = {0, 0, 1, 1};
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) if (*all[i]) SDL_RenderTexture(R, *all[i], NULL, &dot);
    SDL_FlushRenderer(R);
    stars_make();
    return 1;
}
void tour_done(void) {
    if (t_world[1][0] == t_world[1][1]) t_world[1][0] = NULL;
    SDL_Texture **all[] = TOUR_TEXTURES;
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) { if (*all[i]) SDL_DestroyTexture(*all[i]); *all[i] = NULL; }
}
