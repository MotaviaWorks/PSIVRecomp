/*
 * The MotaviaWorks mark as a block, and the launcher's openings with it: see mwlogo.h.
 *
 * The block is the artwork's face (mwlogo_data.h, tools/make_mw_mark.py) with a thickness: turned, moved and seen in
 * perspective here, its sides sorted far to near, its face in small triangles that carry the artwork's colour run. At
 * rest it is the artwork. All of it goes to the renderer as triangles, a batch at a time; edges are smoothed by a line
 * a pixel wide that fades out, so no multisampling is asked of the card.
 */
#include "mwlogo.h"
#include "mwlogo_data.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265f
#define RAD(d) ((d) * (PI / 180.0f))
#define TILT RAD(40.0f)                          /* how far the artwork leans back */
#define REST 0.74f                               /* the mark's size in the openings (1: the artwork's) */
#define STAGE_W 1920.0f
#define STAGE_H 1080.0f

typedef struct { float x, y; } V2;
typedef struct { float x, y, z; } V3;
typedef SDL_FColor Col;

static float cl(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float c01(float v) { return cl(v, 0.0f, 1.0f); }
static float ss(float u) { u = c01(u); return u * u * (3.0f - 2.0f * u); }
static float eo(float u, float p) { return 1.0f - powf(1.0f - c01(u), p); }
static float mix(float a, float b, float u) { return a + (b - a) * u; }
static float back(float u, float k) { u = c01(u) - 1.0f; return 1.0f + (k + 1.0f) * u * u * u + k * u * u; }
static float frac(float v) { return v - floorf(v); }
static Col hx(uint32_t h, float a) {
    return (Col){(float)(h >> 16 & 255) / 255.0f, (float)(h >> 8 & 255) / 255.0f, (float)(h & 255) / 255.0f, a};
}
static Col cmix(Col a, Col b, float u) { return (Col){mix(a.r, b.r, u), mix(a.g, b.g, u), mix(a.b, b.b, u), mix(a.a, b.a, u)}; }
static float rnd(uint32_t i, uint32_t salt) {    /* 0..1, the same each time */
    uint32_t h = (i + 1u) * 0x9E3779B1u ^ (salt + 1u) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return (float)(h & 0xFFFFFF) / 16777216.0f;
}

/* ---------------------------------------------------------------- triangles, a batch at a time */
enum { MAXV = 12288, MAXI = 36864 };
static SDL_Vertex vtx[MAXV];
static int idx[MAXI], nv, ni;
static SDL_Renderer *R;
static SDL_Texture *tex;
static SDL_BlendMode mode;
static struct { float k, x, y; } T;              /* the stage to pixels */
static int out_w, out_h;

static void flush(void) {
    if (ni) {
        if (tex) SDL_SetTextureBlendMode(tex, mode);
        else SDL_SetRenderDrawBlendMode(R, mode);
        SDL_RenderGeometry(R, tex, vtx, nv, idx, ni);
    }
    nv = ni = 0;
}
static void use(SDL_Texture *t, SDL_BlendMode m) {
    if (t != tex || m != mode) flush();
    tex = t;
    mode = m;
}
static void room(int v, int i) { if (nv + v > MAXV || ni + i > MAXI) flush(); }
static int vert(float x, float y, Col c, float u, float v) {
    SDL_Vertex *p = &vtx[nv];
    p->position.x = x * T.k + T.x;
    p->position.y = y * T.k + T.y;
    p->color = c;
    p->tex_coord.x = u;
    p->tex_coord.y = v;
    return nv++;
}
static void tri(int a, int b, int c) { idx[ni++] = a; idx[ni++] = b; idx[ni++] = c; }
static void face4(int a, int b, int c, int d) { tri(a, b, c); tri(a, c, d); }
static void move(float x, float y) { T.x += x * T.k; T.y += y * T.k; }
static float left(void) { return -T.x / T.k; }
static float right(void) { return ((float)out_w - T.x) / T.k; }
static float top(void) { return -T.y / T.k; }
static float bottom(void) { return ((float)out_h - T.y) / T.k; }

static void rect(float x0, float y0, float x1, float y1, Col a, Col b) {   /* a at the top, b at the bottom */
    room(4, 6);
    int p = vert(x0, y0, a, 0, 0), q = vert(x1, y0, a, 0, 0), r = vert(x1, y1, b, 0, 0), s = vert(x0, y1, b, 0, 0);
    face4(p, q, r, s);
}
static void shade(float a) {                     /* black over it all */
    if (a <= 0.0f) return;
    use(NULL, SDL_BLENDMODE_BLEND);
    Col c = {0, 0, 0, c01(a)};
    rect(left(), top(), right(), bottom(), c, c);
}
/* the texture in use, whole, on a parallelogram: its middle, and from there to its right and to its lower edge */
static void sprite(float x, float y, float ax, float ay, float bx, float by, Col c) {
    room(4, 6);
    int p = vert(x - ax - bx, y - ay - by, c, 0, 0), q = vert(x + ax - bx, y + ay - by, c, 1, 0),
        r = vert(x + ax + bx, y + ay + by, c, 1, 1), s = vert(x - ax + bx, y - ay + by, c, 0, 1);
    face4(p, q, r, s);
}
/* a line w wide through n points, its edges smooth; a colour each (or one for all), and u where a texture is on */
static void line(const V2 *p, int n, int closed, float w, const Col *c, int each, const float *u) {
    float f = 1.0f / T.k, hw = w / 2.0f, a = 1.0f;
    if (hw < f / 2.0f) { a = hw / (f / 2.0f); hw = f / 2.0f; }
    room(4 * n, 18 * n);
    int base = nv;
    for (int i = 0; i < n; i++) {
        const V2 *o = &p[i], *b = &p[i ? i - 1 : closed ? n - 1 : 0], *e = &p[i < n - 1 ? i + 1 : closed ? 0 : n - 1];
        float ax = o->x - b->x, ay = o->y - b->y, bx = e->x - o->x, by = e->y - o->y, la = sqrtf(ax * ax + ay * ay), lb = sqrtf(bx * bx + by * by);
        if (la < 1e-5f) { ax = bx; ay = by; la = lb; }
        if (lb < 1e-5f) { bx = ax; by = ay; lb = la; }
        if (la < 1e-5f) { ax = bx = 1.0f; ay = by = 0.0f; la = lb = 1.0f; }
        ax /= la; ay /= la; bx /= lb; by /= lb;
        float mx = -(ay + by), my = ax + bx, l = sqrtf(mx * mx + my * my);
        if (l < 0.2f) { mx = -by; my = bx; l = 1.0f; }
        mx /= l; my /= l;
        float k = 1.0f / fmaxf(0.4f, mx * -by + my * bx);
        Col q = c[each ? i : 0], z = q;
        q.a *= a;
        z.a = 0.0f;
        float s = u ? u[i] : 0.0f;
        for (int e4 = 0; e4 < 4; e4++) {
            float d = (e4 == 0 ? -(hw + f / 2) : e4 == 1 ? -(hw - f / 2) : e4 == 2 ? hw - f / 2 : hw + f / 2) * k;
            vert(o->x + mx * d, o->y + my * d, e4 % 3 ? q : z, s, 0.5f);
        }
    }
    for (int i = 0; i < n - !closed; i++) {
        int a4 = base + 4 * i, b4 = base + 4 * ((i + 1) % n);
        for (int e4 = 0; e4 < 3; e4++) face4(a4 + e4, a4 + e4 + 1, b4 + e4 + 1, b4 + e4);
    }
}

/* ---------------------------------------------------------------- small pictures, made once */
static SDL_Texture *t_run, *t_gleam, *t_glow, *t_dot, *t_star;   /* the face's colours; its gleam; a glow, a dot, a twinkle */
static SDL_Texture *t_name, *t_ground;           /* the name's letters; the pink ground */
static float name_k;                             /* the letters' sheet is this much smaller than it came */

static SDL_Texture *picture(const uint32_t *px, int w, int h) {
    SDL_Texture *t = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t) return NULL;
    SDL_UpdateTexture(t, NULL, px, w * 4);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    return t;
}
static uint32_t argb(Col c) {
    return (uint32_t)(c01(c.a) * 255.0f + 0.5f) << 24 | (uint32_t)(c01(c.r) * 255.0f + 0.5f) << 16
         | (uint32_t)(c01(c.g) * 255.0f + 0.5f) << 8 | (uint32_t)(c01(c.b) * 255.0f + 0.5f);
}
static int pictures(void) {
    enum { N = 128 };
    static uint32_t px[N * N];
    if (t_run) return 1;
    for (int i = 0; i < 512; i++) {              /* two rows: a texture one high is not every card's friend */
        float s = (float)(i % 256) / 255.0f;
        int k = 0;
        while (k < (int)(sizeof MW_STOPS / sizeof MW_STOPS[0]) - 2 && s > MW_STOPS[k + 1][0]) k++;
        const float *a = MW_STOPS[k], *b = MW_STOPS[k + 1];
        float u = c01((s - a[0]) / (b[0] - a[0]));
        px[i] = argb((Col){mix(a[1], b[1], u), mix(a[2], b[2], u), mix(a[3], b[3], u), 1.0f});
    }
    t_run = picture(px, 256, 2);
    for (int i = 0; i < 512; i++) {              /* the gleam: 0.6 of the run to either side of its middle */
        float d = ((float)(i % 256) / 255.0f - 0.5f) * 1.2f;
        px[i] = argb((Col){1.0f, 0.97f, 0.87f, fminf(1.0f, 0.85f * expf(-d * d / 0.0025f) + 0.25f * expf(-d * d / 0.0289f))});
    }
    t_gleam = picture(px, 256, 2);
    for (int which = 0; which < 3; which++) {
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                float u = ((float)x + 0.5f) / N * 2.0f - 1.0f, v = ((float)y + 0.5f) / N * 2.0f - 1.0f, r = sqrtf(u * u + v * v), a;
                if (which == 0) a = r < 0.35f ? mix(1.0f, 0.45f, r / 0.35f) : mix(0.45f, 0.0f, c01((r - 0.35f) / 0.65f));
                else if (which == 1) a = c01((1.0f - r) * 2.2f);
                else a = c01((1.0f - (sqrtf(fabsf(u)) + sqrtf(fabsf(v)))) * 7.0f);
                px[y * N + x] = (uint32_t)(a * 255.0f + 0.5f) << 24 | 0xFFFFFF;
            }
        *(which == 0 ? &t_glow : which == 1 ? &t_dot : &t_star) = picture(px, N, N);
    }
    for (int i = 0; i < MW_GROUND_W * MW_GROUND_H; i++)
        px[i] = 0xFF000000u | (uint32_t)MW_GROUND[i * 3] << 16 | (uint32_t)MW_GROUND[i * 3 + 1] << 8 | MW_GROUND[i * 3 + 2];
    t_ground = picture(px, MW_GROUND_W, MW_GROUND_H);
    return t_run && t_gleam && t_glow && t_dot && t_star && t_ground;
}
/* the letters' sheet, brought down by whole steps to about the size they are drawn at (colours weighed by alpha) */
static void letters(float wide) {
    if (t_name) return;
    SDL_Surface *png = SDL_LoadPNG_IO(SDL_IOFromConstMem(MW_NAME_PNG, sizeof MW_NAME_PNG), true);
    SDL_Surface *c = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32) : NULL;
    if (png) SDL_DestroySurface(png);
    int k = c ? (int)cl(floorf(MW_NAME_W / fmaxf(wide, 1.0f)), 1.0f, 4.0f) : 1, w = c ? c->w / k : 0, h = c ? c->h / k : 0;
    uint32_t *px = w > 0 && h > 0 ? malloc((size_t)w * (size_t)h * 4) : NULL;
    if (px) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                unsigned r = 0, g = 0, b = 0, a = 0;
                for (int v = 0; v < k; v++)
                    for (int u = 0; u < k; u++) {
                        const uint8_t *s = (const uint8_t *)c->pixels + (size_t)(y * k + v) * (size_t)c->pitch + (size_t)(x * k + u) * 4;
                        r += s[0] * s[3]; g += s[1] * s[3]; b += s[2] * s[3]; a += s[3];
                    }
                px[y * w + x] = a ? (uint32_t)(a / (unsigned)(k * k)) << 24 | r / a << 16 | g / a << 8 | b / a : 0;
            }
        t_name = picture(px, w, h);
        name_k = (float)k;
        free(px);
    }
    if (c) SDL_DestroySurface(c);
}
void mwlogo_lost(void) {
    SDL_Texture **all[] = {&t_run, &t_gleam, &t_glow, &t_dot, &t_star, &t_ground, &t_name};
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        if (*all[i]) SDL_DestroyTexture(*all[i]);
        *all[i] = NULL;
    }
}

static void glow(float x, float y, float r, Col c, int add, float flat) {
    if (c.a <= 0.002f || x + r < left() || x - r > right() || y + r * flat < top() || y - r * flat > bottom()) return;
    use(t_glow, add ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
    sprite(x, y, r, 0, 0, r * flat, c);
}
static void twinkle(float x, float y, float r, float a) {
    if (a <= 0.0f || r <= 0.0f) return;
    glow(x, y, r * 0.9f, (Col){0.8f, 0.9f, 1.0f, a * 0.6f}, 1, 1.0f);
    use(t_star, SDL_BLENDMODE_BLEND);
    sprite(x, y, r, 0, 0, r, (Col){1, 1, 1, c01(a)});
}
static void puff(float t, float t0, float x, float y, int n, float spread, Col c, uint32_t salt, float life, float r) {
    float v = (t - t0) / life, e = eo(v, 3.0f);
    if (v <= 0.0f || v >= 1.0f) return;
    for (int k = 0; k < n; k++) {
        float d = rnd((uint32_t)k, salt) * 2.0f - 1.0f;
        Col q = c;
        q.a *= powf(1.0f - v, 1.3f) * mix(0.5f, 1.0f, rnd((uint32_t)k, salt + 1));
        glow(x + d * spread * e, y - mix(5.0f, 60.0f, rnd((uint32_t)k, salt + 2)) * e, r * (0.6f + rnd((uint32_t)k, salt + 3) + 1.1f * e), q, 0, 1.0f);
    }
}

/* ---------------------------------------------------------------- the block */
typedef struct { float cx, cy, k, R[3][3]; V3 o; V2 piv; } Pose;   /* where, how large, how it is turned; moved in space; round what */

static void turn(float m[3][3], float pitch, float spin, float roll) {   /* spun on its face, leant back, rolled as we see it */
    float cp = cosf(pitch), sp = sinf(pitch), cs = cosf(spin), sn = sinf(spin), cr = cosf(roll), sr = sinf(roll);
    float a[3][3] = {{cs, -sn, 0}, {cp * sn, cp * cs, sp}, {-sp * sn, -sp * cs, cp}};
    for (int j = 0; j < 3; j++) {
        m[0][j] = cr * a[0][j] - sr * a[1][j];
        m[1][j] = sr * a[0][j] + cr * a[1][j];
        m[2][j] = a[2][j];
    }
}
static Pose pose(float cx, float cy, float pitch, float spin, float roll) {
    Pose p = {.cx = cx, .cy = cy, .k = REST};
    turn(p.R, pitch, spin, roll);
    return p;
}
static V3 cam(const Pose *s, float x, float y, float z) {
    x -= s->piv.x;
    y -= s->piv.y;
    V3 q = {s->R[0][0] * x + s->R[0][1] * y + s->R[0][2] * z + s->o.x, s->R[1][0] * x + s->R[1][1] * y + s->R[1][2] * z + s->o.y,
            s->R[2][0] * x + s->R[2][1] * y + s->R[2][2] * z + s->o.z + MW_DIST};
    if (q.z < 30.0f) q.z = 30.0f;
    return q;
}
static V2 scr(const Pose *s, V3 q) { float f = s->k * MW_DIST / q.z; return (V2){s->cx + q.x * f, s->cy + q.y * f}; }
static V2 pt(const Pose *s, const float p[2], float z) { return scr(s, cam(s, p[0], p[1], z)); }
static float near_by(const Pose *s, const float p[2]) { return MW_DIST / cam(s, p[0], p[1], 0.0f).z; }   /* how much larger things are there */

typedef struct { float z, r, g, b; V2 p[4]; } Wall;
static int wall_order(const void *a, const void *b) {
    float d = ((const Wall *)b)->z - ((const Wall *)a)->z;
    return d > 0.0f ? 1 : d < 0.0f ? -1 : 0;
}
/* gleam: where a light crosses the face just now (its colour run's 0..1; outside: none). menu: seen through the opening */
static void mark(const Pose *po, float gleam, SDL_Texture *menu, float menu_a, float bounce) {
    static const float LX = -0.3498f, LY = -0.7197f, LZ = -0.5997f;   /* the light: from the upper left, before it */
    static const float BOUNCE[3] = {0.85f, 0.22f, 0.42f};
    static V3 fc[MW_N0 + MW_N1], bc[MW_N0 + MW_N1];
    static V2 f[MW_N0 + MW_N1], b[MW_N0 + MW_N1], q[MW_FACE_N];
    static Wall w[MW_N0 + MW_N1];
    int nw = 0;
    for (int i = 0; i < MW_N0 + MW_N1; i++) {
        fc[i] = cam(po, MW_AT[i][0], MW_AT[i][1], 0.0f);
        bc[i] = cam(po, MW_AT[i][0], MW_AT[i][1], MW_THICK);
        f[i] = scr(po, fc[i]);
        b[i] = scr(po, bc[i]);
    }
    float ar = 0.0f;
    for (int i = 0; i < MW_N0; i++) { const V2 *p = &f[i], *n = &f[(i + 1) % MW_N0]; ar += p->x * n->y - n->x * p->y; }
    int front = ar * MW_SIGN > 0.0f;
    if (menu && menu_a > 0.0f) {                 /* what is behind the opening: the menu, where it will be */
        use(menu, SDL_BLENDMODE_BLEND);
        room(MW_N0 + MW_N1, MW_HOLE_T * 3);
        int at = nv;
        for (int i = 0; i < MW_N0 + MW_N1; i++) {
            int v = vert(f[i].x, f[i].y, (Col){1, 1, 1, menu_a}, 0, 0);
            vtx[v].tex_coord.x = vtx[v].position.x / (float)out_w;
            vtx[v].tex_coord.y = vtx[v].position.y / (float)out_h;
        }
        for (int i = 0; i < MW_HOLE_T; i++) tri(at + MW_HOLE_IX[i * 3], at + MW_HOLE_IX[i * 3 + 1], at + MW_HOLE_IX[i * 3 + 2]);
    }
    for (int i = 0; i < MW_N0 + MW_N1; i++) {    /* its sides, those turned our way, the farthest first */
        int j = i < MW_N0 ? (i + 1) % MW_N0 : MW_N0 + (i + 1 - MW_N0) % MW_N1;
        const float *n = MW_OUT[i];
        float nx = po->R[0][0] * n[0] + po->R[0][1] * n[1], ny = po->R[1][0] * n[0] + po->R[1][1] * n[1], nz = po->R[2][0] * n[0] + po->R[2][1] * n[1];
        float mx = (fc[i].x + fc[j].x + bc[i].x + bc[j].x) / 4, my = (fc[i].y + fc[j].y + bc[i].y + bc[j].y) / 4, mz = (fc[i].z + fc[j].z + bc[i].z + bc[j].z) / 4;
        if (nx * mx + ny * my + nz * mz >= 0.0f) continue;
        float l = 0.18f + 0.82f * fmaxf(0.0f, nx * LX + ny * LY + nz * LZ), d = fmaxf(0.0f, ny) * bounce;
        Col c = cmix(hx(0x101F45, 1), hx(0x4A5F92, 1), l);
        w[nw++] = (Wall){mz, c.r + d * BOUNCE[0], c.g + d * BOUNCE[1], c.b + d * BOUNCE[2], {f[i], f[j], b[j], b[i]}};
    }
    qsort(w, (size_t)nw, sizeof w[0], wall_order);
    use(NULL, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < nw; i++) {
        Col c = {w[i].r, w[i].g, w[i].b, 1.0f};
        room(4, 6);
        int p = vert(w[i].p[0].x, w[i].p[0].y, c, 0, 0);
        for (int k = 1; k < 4; k++) vert(w[i].p[k].x, w[i].p[k].y, c, 0, 0);
        face4(p, p + 1, p + 2, p + 3);
        line(w[i].p, 4, 1, 0.9f / T.k, &c, 0, NULL);
    }
    /* the face (from behind, the other one, plain) */
    float face = -(po->R[0][2] * LX + po->R[1][2] * LY + po->R[2][2] * LZ), rest = -(LY * sinf(TILT) + LZ * cosf(TILT));
    float lum = cl(0.62f + 0.38f * fmaxf(0.0f, face) / rest, menu_a > 0.0f ? 1.0f : 0.5f, 1.12f);
    Col c = front ? (Col){lum, lum, lum, 1.0f} : hx(0x1B2C57, 1.0f);
    for (int i = 0; i < MW_FACE_N; i++) q[i] = scr(po, cam(po, MW_FACE[i][0], MW_FACE[i][1], front ? 0.0f : MW_THICK));
    use(front ? t_run : NULL, SDL_BLENDMODE_BLEND);
    for (int pass = 0; pass < (front && gleam > -0.25f && gleam < 1.25f ? 2 : 1); pass++) {
        if (pass) { use(t_gleam, SDL_BLENDMODE_BLEND); c = (Col){1, 1, 1, 1}; }
        room(MW_FACE_N, MW_FACE_T * 3);
        int at = nv;
        for (int i = 0; i < MW_FACE_N; i++) vert(q[i].x, q[i].y, c, c01(pass ? (MW_FACE[i][2] - gleam) / 1.2f + 0.5f : MW_FACE[i][2]), 0.5f);
        for (int i = 0; i < MW_FACE_T; i++) tri(at + MW_FACE_IX[i * 3], at + MW_FACE_IX[i * 3 + 1], at + MW_FACE_IX[i * 3 + 2]);
        if (pass) break;
        line(front ? f : b, MW_N0, 1, 1.0f / T.k, &c, 0, front ? MW_RUN : NULL);
        line((front ? f : b) + MW_N0, MW_N1, 1, 1.0f / T.k, &c, 0, front ? MW_RUN + MW_N0 : NULL);
    }
    if (front) {                                 /* a light along its edges, as in the artwork */
        static const float MID[2] = {0.0f, 0.0f};
        Col e = {1.0f, 0.84f, 0.58f, 0.5f};
        float wide = 1.5f * po->k / REST * near_by(po, MID);
        use(NULL, SDL_BLENDMODE_BLEND);
        line(f, MW_N0, 1, wide, &e, 0, NULL);
        line(f + MW_N0, MW_N1, 1, wide, &e, 0, NULL);
    }
}
/* the way out, the same for all three: the block turns to face us and we go through the M, into the menu */
static Pose leave(const Pose *po, float v) {
    float w = ss(v / 0.45f), e = powf(c01(v), 1.5f), d = MW_DIST * powf(88.0f / MW_DIST, e);
    Pose q = pose(po->cx, 0.0f, mix(TILT, 0.0f, ss(v / 0.6f)), 0.0f, 0.0f);
    q.o.z = d - MW_DIST;
    q.piv = (V2){MW_EYE[0] * w, MW_EYE[1] * w};
    q.cy = mix(mix(po->cy, po->cy - (MW_CY - 200.0f) * po->k, w), 540.0f, ss((v - 0.2f) / 0.6f));
    return q;
}

/* ---------------------------------------------------------------- the birds, the name */
static MwlogoArt A;
static void bird(float x, float y, float face, float t, float ang, float sx, float sy, float k, float a, float hz, float piv) {
    if (!A.birds) return;
    int cycle = A.birds > 1 ? 2 * A.birds - 2 : 1, n = (int)(t * hz) % cycle;
    if (n < 0) n = 0;
    if (n >= A.birds) n = cycle - n;             /* its standing poses, to and fro */
    use(A.bird[n], SDL_BLENDMODE_BLEND);
    float ca = cosf(ang), sa = sinf(ang), x0 = (A.bird_w / 2 - A.foot_x) * -face * sx * k - piv, y0 = (A.bird_h / 2 - A.foot_y) * sy * k;
    float ax = A.bird_w / 2 * -face * sx * k, by = A.bird_h / 2 * sy * k;
    sprite(x + piv + x0 * ca - y0 * sa, y + x0 * sa + y0 * ca, ax * ca, ax * sa, -by * sa, by * ca, (Col){1, 1, 1, a});
}
#define NAME_W 950.0f                            /* the name's width on the stage */
static void name_draw(float t, const float *at, float a, const float *dx) {   /* its letters hop up into place one by one (dx: beside it, still) */
    if (!t_name || a <= 0.0f) return;
    float k = NAME_W / MW_NAME_W, tw, th;
    SDL_GetTextureSize(t_name, &tw, &th);
    use(t_name, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < 12; i++) {
        const short *l = MW_LETTER[i];
        float u = c01((t - at[i]) / 0.30f), e = back(u, 2.2f);
        if (u <= 0.0f) continue;
        float x0 = STAGE_W / 2 - NAME_W / 2 + (float)l[4] * k + (dx ? dx[i] : 0.0f), y0 = MWLOGO_NAME_Y - MW_NAME_H * k / 2 + (float)l[5] * k + 44.0f * (1.0f - e);
        float u0 = (float)l[0] / name_k / tw, v0 = (float)l[1] / name_k / th, u1 = (float)(l[0] + l[2]) / name_k / tw, v1 = (float)(l[1] + l[3]) / name_k / th;
        Col c = {1, 1, 1, c01(u / 0.4f) * a};
        room(4, 6);
        int p = vert(x0, y0, c, u0, v0), q = vert(x0 + (float)l[2] * k, y0, c, u1, v0),
            r = vert(x0 + (float)l[2] * k, y0 + (float)l[3] * k, c, u1, v1), s = vert(x0, y0 + (float)l[3] * k, c, u0, v1);
        face4(p, q, r, s);
    }
}
static void shake(float t, float t0, float amp, float dur) {
    float v = (t - t0) / dur, k = amp * (1.0f - v) * (1.0f - v);
    if (v >= 0.0f && v <= 1.0f) move(k * sinf(61.0f * (t - t0) + 1.0f), k * sinf(83.0f * (t - t0)));
}
/* ---------------------------------------------------------------- 1: dug up */
/* its place: the game's own Motavia desert, as its battles show it (MwlogoArt.desert), a pixel of it as large as one of
 * the birds'. Its ground comes nearer row by row, as ground does. */
#define PIXEL 5.0f                               /* a game pixel on the stage */
#define LAND_Y 199.0f                            /* its first row's top */
#define LAND_FAR 86.0f                           /* the row its ground would end in, were it not for the hills */
#define LAND_HILLS 104.0f                        /* from this one on it is all ground */
#define LAND_FOOT 121.0f                         /* the mark's: about where a battle's enemies stand */
#define D_PECK1 1.50f                            /* the left bird pecks: sand flies */
#define D_PECK2 1.86f                            /* ... and again: a tip of the mark comes up, with a glint */
#define D_PECK3 2.24f                            /* the right one: the other tip */
#define D_HOP0  2.52f                            /* both up onto the tips */
#define D_HOP1  2.86f
#define D_UP0   3.00f                            /* it rises out of the dune with them */
#define D_UP1   4.30f
#define D_NAME  4.95f
#define D_OUT   6.85f
static float crest(float x, float bump) {        /* the near dune's edge; bump: the sand it lifts */
    float a = (x - 960.0f) / 620.0f, b = (x - 960.0f) / 330.0f;
    return 804.0f + 22.0f * (1.0f - expf(-a * a)) + 5.0f * sinf(x / 170.0f) - bump * expf(-b * b);
}
static void dug_lift(float t, float *h, float *r) {   /* how far its tips stand out of the sand, and its lean */
    *h = t < D_PECK2 ? 0.0f : t < D_PECK3 ? 22.0f * back((t - D_PECK2) / 0.12f, 1.7f) : 22.0f + 16.0f * back((t - D_PECK3) / 0.12f, 1.7f);
    *r = t < D_PECK2 ? 0.0f : t < D_PECK3 ? RAD(6.5f) * back((t - D_PECK2) / 0.12f, 1.7f)
       : t < D_PECK3 + 0.2f ? RAD(6.5f) * (1.0f - back((t - D_PECK3) / 0.14f, 1.7f)) : 0.0f;
    if (t >= D_HOP1 && t < D_UP0) *h -= 7.0f * sinf(PI * (t - D_HOP1) / (D_UP0 - D_HOP1));
    if (t >= D_UP0) {
        float u = c01((t - D_UP0) / (D_UP1 - D_UP0));
        *h = mix(38.0f, 448.0f, ss(u));
        *r = RAD(1.5f) * sinf(21.0f * t) * (1.0f - u) * fminf(1.0f, u * 6.0f);
        if (t > D_UP1) *h = 448.0f + 20.0f * expf(-8.0f * (t - D_UP1)) * sinf(20.0f * (t - D_UP1));
    }
}
static Pose dug_pose(float t) {
    float u = (t - 3.55f) / 0.85f, h, r, pit = u < 1.0f ? mix(RAD(15.0f), TILT, ss(u)) : TILT - RAD(4.0f) * expf(-6.0f * (t - 4.4f)) * sinf(17.0f * (t - 4.4f));
    dug_lift(t, &h, &r);
    Pose q = pose(960.0f, 0.0f, pit, 0.0f, 0.0f), p = pose(960.0f, 0.0f, pit, 0.0f, r);
    p.cy = 804.0f - h - pt(&q, MW_PEAK[0], 0.0f).y;
    return p;
}
static void land_quad(float x0, float y0, float x1, float y1, float u0, float u1, float v0, float v1, float a0, float a1) {   /* u, v: its pixels */
    float w = 1.0f / A.desert_w, h = 1.0f / A.desert_h;
    Col a = {1, 1, 1, a0}, b = {1, 1, 1, a1};
    room(4, 6);
    int p = vert(x0, y0, a, u0 * w, v0 * h), q = vert(x1, y0, a, u1 * w, v0 * h), r = vert(x1, y1, b, u1 * w, v1 * h), s = vert(x0, y1, b, u0 * w, v1 * h);
    face4(p, q, r, s);
}
static void land_use(void) {
    use(A.desert, SDL_BLENDMODE_BLEND);
    flush();
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_CLAMP);   /* (it goes round) */
}
static float land_row(float row, float *aside) {  /* the picture's row there; past its last (a tall window): its last ones again, to and fro */
    enum { AGAIN = 16 };
    int over = (int)(row - A.desert_h), n = over / AGAIN, k = over % AGAIN;
    *aside = row < A.desert_h ? 0.0f : 97.0f * (float)(n + 1);
    return row < A.desert_h ? row : A.desert_h - 1.0f - (float)(n & 1 ? AGAIN - 1 - k : k);
}
/* how it is seen now, from land_see(): near: how much larger the mark is than at rest; foot: where that stands */
static struct { float far, a, g; } see;
static void land_see(float near, float foot) {
    float q = LAND_FOOT - LAND_FAR;
    see.far = LAND_Y + PIXEL * LAND_FAR;
    see.a = (1.0f - 1.0f / near) / q;
    see.g = (foot - see.far) / (PIXEL * q * near);
}
static float land_k(float row) { return PIXEL / fmaxf(0.02f, 1.0f - see.a * (row - LAND_FAR)); }   /* how large a pixel of it is there */
static float land_y(float row) { return see.far + see.g * (row - LAND_FAR) * land_k(row); }        /* where a row begins */
static void land(float from) {                   /* from: the first row drawn (0: all of it) */
    float half = fmaxf(960.0f - left(), right() - 960.0f) + 1.0f, mid = A.desert_w / 2.0f;
    float y = land_y(fmaxf(from, LAND_HILLS)), k = land_k(LAND_HILLS), head = y - LAND_HILLS * k;
    land_use();
    if (from <= 0.0f) {                          /* the sky, on up from its first row, and the hills */
        if (head > top()) land_quad(960.0f - half, top() - 1.0f, 960.0f + half, head, 0.5f, 0.5f, 0.5f, 0.5f, 1, 1);
        for (float row = 0.0f; row < LAND_HILLS; row += 4.0f)   /* (in strips: SDL's software renderer loses larger ones) */
            land_quad(960.0f - half, head + row * k, 960.0f + half, head + (row + 4.0f) * k, mid - half / k, mid + half / k, row, row + 4.0f, 1, 1);
    }
    for (float row = fmaxf(from, LAND_HILLS); y < bottom() && row < 4000.0f; row += 1.0f) {
        float m = land_k(row + 0.5f), u, v = land_row(row, &u), y1 = see.a * (row + 1.0f - LAND_FAR) < 0.98f ? land_y(row + 1.0f) : bottom() + 1.0f;
        land_quad(960.0f - half, y, 960.0f + half, y1, mid + u - half / m, mid + u + half / m, v, v + 1.0f, 1, 1);
        y = y1;
    }
    flush();
}
static float grid(float v) { return floorf(v / PIXEL + 0.5f) * PIXEL; }
/* the sand before the mark, down from where it comes out: the land again, over it, along a line that is not straight */
#define LIP 126.0f                               /* the row this ends in; below it: land(), from there */
static void lip(float bump, float end) {         /* end: where that row is now */
    enum { SIDE = 126 };
    land_use();
    for (int c = -SIDE; c < SIDE; c++) {
        float x = 960.0f + PIXEL * (float)c, u = A.desert_w / 2.0f + (float)c;
        float y = LAND_Y + grid(crest(x + PIXEL / 2, bump) - LAND_Y) + (rnd((uint32_t)(c + SIDE), 71) > 0.62f ? PIXEL : 0.0f);
        land_quad(x, y, x + PIXEL, end, u, u + 1.0f, (y - LAND_Y) / PIXEL, LIP, 1, 1);
    }
    flush();
}
static void speck(float x, float y, uint32_t i, float a) {   /* a pixel of sand in the air, of a colour the ground has */
    float u = floorf(rnd(i, 21) * A.desert_w) + 0.5f, v = floorf(mix(118.0f, 186.0f, rnd(i, 22))) + 0.5f;
    x = grid(x);
    y = grid(y);
    land_quad(x, y, x + PIXEL, y + PIXEL, u, u, v, v, a, a);
}
/* The shadows of the mark and the birds, to the right behind them, row by row in the ground's own pixels: a height above
 * the ground lies SH_FLAT of itself further back and SH_LEAN of itself further right. */
#define SH_FLAT 0.15f
#define SH_LEAN 0.50f
#define SH_FOOT 812.0f                           /* the ground under the mark */
typedef struct { float x, y, ang, k, hz, piv, sq, base; } Perch;   /* a bird just now; base: the ground under it */
typedef struct { float a, b; } Span;
static int by_a(const void *a, const void *b) {
    float d = ((const Span *)a)->a - ((const Span *)b)->a;
    return d < 0.0f ? -1 : d > 0.0f;
}
static int across(const V2 *p, int n, float y, Span *x, int m, int max) {   /* where an outline is crossed at a height */
    for (int i = 0, j = n - 1; i < n; j = i++)
        if ((p[i].y > y) != (p[j].y > y) && m < max) x[m++].a = p[j].x + (y - p[j].y) / (p[i].y - p[j].y) * (p[i].x - p[j].x);
    return m;
}
static void cast(const Pose *po, const Perch *b) {   /* po: the mark (NULL: not out yet) */
    enum { MAX = 32 };
    static V2 f[2][MW_N0 + MW_N1];
    const Col c = {0.10f, 0.09f, 0.16f, 0.36f};
    for (int i = 0; po && i < MW_N0 + MW_N1; i++) { f[0][i] = pt(po, MW_AT[i], 0.0f); f[1][i] = pt(po, MW_AT[i], MW_THICK); }
    use(NULL, SDL_BLENDMODE_BLEND);
    for (float row = LAND_HILLS; row < 128.0f; row += 1.0f) {
        Span x[MAX], sp[MAX + 2];
        int n = 0;
        float at = LAND_Y + PIXEL * (row + 0.5f), h = (SH_FOOT - at) / SH_FLAT, k = land_k(row + 0.5f), y0 = land_y(row), y1 = land_y(row + 1.0f);
        for (int q = 0; q < 2 && po && h > 0.0f; q++) {
            int m = across(f[q], MW_N0, SH_FOOT - h, x, 0, MAX / 2);
            m = across(f[q] + MW_N0, MW_N1, SH_FOOT - h, x, m, MAX / 2);
            qsort(x, (size_t)m, sizeof *x, by_a);
            for (int i = 0; i + 1 < m; i += 2) sp[n++] = (Span){x[i].a + SH_LEAN * h, x[i + 1].a + SH_LEAN * h};
        }
        for (int i = 0; i < 2; i++) {            /* a bird: round */
            float hb = (b[i].base - at) / SH_FLAT, d = (hb - (b[i].base - b[i].y) - 55.0f) / 58.0f;
            if (hb <= 0.0f || fabsf(d) >= 1.0f) continue;
            float w = 66.0f * sqrtf(1.0f - d * d);
            sp[n++] = (Span){b[i].x - w + SH_LEAN * hb, b[i].x + w + SH_LEAN * hb};
        }
        qsort(sp, (size_t)n, sizeof *sp, by_a);
        for (int i = 0; i < n;) {                /* what overlaps: once */
            float a = sp[i].a, e = sp[i].b;
            for (i++; i < n && sp[i].a <= e; i++) e = fmaxf(e, sp[i].b);
            a = 960.0f + floorf((a - 960.0f) / PIXEL + 0.5f) * k;
            e = 960.0f + floorf((e - 960.0f) / PIXEL + 0.5f) * k;
            if (e > a) rect(a, y0, e, y1, c, c);
        }
    }
}
/* dust, as such machines drew it: pixels of one colour, fewer toward its edge and as it goes */
static void dust(float t, float t0, float x, float y, int n, float spread, uint32_t salt, float life) {
    static const float ORDER[4][4] = {{0.03f, 0.53f, 0.16f, 0.66f}, {0.78f, 0.28f, 0.91f, 0.41f}, {0.22f, 0.72f, 0.09f, 0.59f}, {0.97f, 0.47f, 0.84f, 0.34f}};
    float v = (t - t0) / life, e = eo(v, 3.0f);
    if (v <= 0.0f || v >= 1.0f) return;
    Col c = hx(0xEDEACB, 0.92f);
    use(NULL, SDL_BLENDMODE_BLEND);
    for (uint32_t k = 0; k < (uint32_t)n; k++) {
        float cx = grid(x + (rnd(k, salt) * 2.0f - 1.0f) * spread * e), cy = grid(y - mix(4.0f, 46.0f, rnd(k, salt + 1)) * e), r = mix(3.0f, 8.0f, rnd(k, salt + 2)) * (0.45f + 0.55f * e);
        int m = (int)r + 1;
        for (int j = -m; j <= m; j++)
            for (int i = -m; i <= m; i++) {
                float d = ((float)(i * i) + 2.2f * (float)(j * j)) / (r * r), px = cx + PIXEL * (float)i, py = cy + PIXEL * (float)j;
                if (d >= 1.0f || (1.0f - d) * 1.5f * (1.0f - v) < ORDER[(int)(py / PIXEL) & 3][(int)(px / PIXEL) & 3]) continue;
                rect(px, py, px + PIXEL, py + PIXEL, c, c);
            }
    }
}
static void kick(float t, float t0, float x, float y, int n, float wide, float high, uint32_t salt) {   /* sand thrown up */
    float d = t - t0;
    if (d <= 0.0f || d > 1.0f) return;
    land_use();
    for (uint32_t k = 0; k < (uint32_t)n; k++) {
        float vy = -high * mix(0.25f, 1.0f, rnd(k, salt)), py = y + vy * d + 750.0f * d * d;
        if (py > y + 4.0f * rnd(k, salt + 1)) continue;
        speck(x + (rnd(k, salt + 2) - 0.5f) * 30.0f + (rnd(k, salt + 3) * 2.0f - 1.0f) * wide * d, py, k + salt * 131u, 1.0f);
    }
    flush();
}
#define GRAINS 1100
static struct { float born, x, y, vx, vy; } grain[GRAINS];
static void dug_sand(void) {                     /* where each grain leaves the block: its upper edges, as they come out */
    int e[MW_N0 + MW_N1], n = 0;
    float len[MW_N0 + MW_N1], sum = 0.0f;
    for (int i = 0; i < MW_N0 + MW_N1; i++) {
        int j = i < MW_N0 ? (i + 1) % MW_N0 : MW_N0 + (i + 1 - MW_N0) % MW_N1;
        float l = hypotf(MW_AT[j][0] - MW_AT[i][0], MW_AT[j][1] - MW_AT[i][1]);
        if (MW_OUT[i][1] < -0.25f && l > 20.0f) { e[n] = i; len[n] = l; sum += l; n++; }
    }
    for (uint32_t k = 0; k < GRAINS; k++) {
        float w = rnd(k, 11) * sum;
        int q = 0;
        while (q < n - 1 && w > len[q]) w -= len[q++];
        int i = e[q], j = i < MW_N0 ? (i + 1) % MW_N0 : MW_N0 + (i + 1 - MW_N0) % MW_N1;
        float p[2] = {mix(MW_AT[i][0], MW_AT[j][0], w / len[q]), mix(MW_AT[i][1], MW_AT[j][1], w / len[q])};
        grain[k].born = mix(3.0f, 4.75f, rnd(k, 12));
        Pose po = dug_pose(grain[k].born);
        V2 s = pt(&po, p, 0.0f);
        float g = crest(s.x, 0.0f);
        int low = s.y > g;                       /* (still under the sand: it spurts out where it comes up) */
        grain[k].x = s.x;
        grain[k].y = fminf(s.y, g);
        grain[k].vx = mix(-70, 70, rnd(k, 13)) * (low ? 2.0f : 1.0f);
        grain[k].vy = mix(-160, 30, rnd(k, 14)) * (low ? 2.4f : 1.0f);
    }
}
static Perch dug_bird(int i, float t, const Pose *po) {
    float f = i ? -1.0f : 1.0f, stand = 960.0f - f * 312.0f, d;
    Perch b = {.k = PIXEL, .hz = 6.0f, .sq = 1.0f, .base = SH_FOOT};
    V2 pk = pt(po, MW_PEAK[i], 0.0f);
    if (t < 1.30f) {                             /* in from the edges */
        float u = c01((t - 0.25f - 0.10f * i) / 0.95f), e = u * (1.7f - 0.7f * u), from = i ? fmaxf(right() + 130.0f, 2090.0f) : fminf(left() - 130.0f, -170.0f);
        b.x = mix(from, stand, e);
        b.base = crest(b.x, 0.0f) + 6.0f;
        b.y = b.base - 26.0f * fabsf(sinf(u * PI * 5.0f));
        b.ang = f * 0.10f * sinf(u * PI * 10.0f);
        b.hz = 11.0f;
    } else if (t < D_HOP0 + 0.05f * i) {
        static const float PK[3] = {D_PECK1, D_PECK2, D_PECK3};
        b.x = stand;
        b.y = b.base = crest(stand, 0.0f) + 6.0f;
        for (int n = 0; n < 3; n++) {
            if ((n == 2) == i) {                 /* its pecks: a lunge each, over its front foot */
                d = (t - PK[n] + 0.09f) / 0.24f;
                if (d >= 0.0f && d < 1.0f) { float l = sinf(PI * d); b.x += f * 52.0f * l; b.ang = f * 0.46f * l; b.piv = f * 66.0f; }
            }
            if (n == 1 + i) {                    /* startled by what came up: a hop */
                d = (t - PK[n] - 0.17f) / 0.26f;
                if (d >= 0.0f && d < 1.0f) b.y -= 30.0f * sinf(PI * d);
            }
        }
        if (i && t > D_PECK2 + 0.1f && t < D_PECK3 - 0.09f) b.ang = -0.14f * f * sinf(PI * (t - D_PECK2 - 0.1f) / 0.19f);
    } else if (t < D_HOP1 + 0.05f * i) {
        float u = (t - D_HOP0 - 0.05f * i) / (D_HOP1 - D_HOP0), on = crest(stand, 0.0f) + 6.0f;
        b.x = mix(stand, pk.x, u);
        b.y = mix(on, pk.y + 10.0f, u) - 480.0f * u * (1.0f - u);
        b.base = mix(on, SH_FOOT, u);
        b.ang = f * 0.2f * sinf(PI * u);
    } else {                                     /* riding it up; tossed as it stops */
        b.x = pk.x;
        b.y = pk.y + 10.0f;
        b.hz = t > 3.0f && t < 4.6f ? 13.0f : 5.0f;
        if (t < 4.35f) b.ang = 0.15f * sinf(17.0f * t + 2.0f * i) * c01((t - 2.95f) * 3.0f);
        d = (t - 4.31f - 0.03f * i) / 0.42f;
        if (d >= 0.0f && d < 1.0f) { b.y -= 420.0f * d * (1.0f - d); b.ang = f * 0.28f * sinf(2.0f * PI * d); }
        b.k = PIXEL * near_by(po, MW_PEAK[i]);
    }
    d = (t - 4.73f - 0.03f * i) / 0.2f;
    if (d >= 0.0f && d < 1.0f) b.sq = 1.0f - 0.16f * sinf(PI * d);
    return b;
}
static float dug_draw(float t, SDL_Texture *menu) {
    float v = (t - D_OUT) / MWLOGO_FLIGHT;
    Pose rest = dug_pose(fminf(t, D_OUT)), po = v > 0.0f ? leave(&rest, v) : rest;
    float pv[2] = {po.piv.x, po.piv.y}, z = v > 0.0f ? near_by(&po, pv) : 1.0f;
    if (t > 2.98f && t < 4.4f) { float k = 5.5f * fminf(1.0f, (t - 2.98f) * 4.0f); move(k * sinf(73.0f * t), k * sinf(97.0f * t + 1.0f)); }
    shake(t, D_UP1, 15.0f, 0.5f);
    float tk = T.k, tx = T.x, ty = T.y;
    land_see(z, po.cy + (LAND_Y + PIXEL * LAND_FOOT - rest.cy) * z);
    land(0.0f);
    Perch b[2] = {dug_bird(0, fminf(t, D_OUT), &rest), dug_bird(1, fminf(t, D_OUT), &rest)};
    cast(t >= D_PECK2 ? &rest : NULL, b);
    if (t >= D_PECK2) mark(&po, t < 5.6f ? -0.3f + 2.0f * (t - 4.62f) : -0.3f + 2.0f * (t - 6.0f), v > 0.0f ? menu : NULL, ss(v / 0.4f), 0.05f);
    float bump = 26.0f * ss((t - 3.0f) / 0.5f) * (1.0f - 0.55f * ss((t - 4.2f) / 0.8f));
    if (t >= D_PECK2 && v < 0.62f) {
        float end = land_y(LIP);
        land(LIP);
        if (v > 0.0f) { move(po.cx - 960.0f * z, po.cy - rest.cy * z); T.k *= z; }
        lip(bump, (end - po.cy) / z + rest.cy);
        T.k = tk; T.x = tx; T.y = ty;
    }
    kick(t, D_PECK1, 812, 806, 9, 150, 330, 100);
    kick(t, D_PECK2, 808, 806, 14, 190, 400, 200);
    kick(t, D_PECK3, 1112, 806, 14, 190, 400, 300);
    if (t > D_UP0 && v <= 0.0f) {                /* it runs off the block as that comes up */
        land_use();
        for (uint32_t k = 0; k < GRAINS; k++) {
            float d = t - grain[k].born, y = grain[k].y + grain[k].vy * d + 900.0f * d * d;
            if (d < 0.0f || d > 1.1f || y > crest(grain[k].x, 0.0f) + 6.0f) continue;
            speck(grain[k].x + grain[k].vx * d, y, k, 1.0f);
        }
        flush();
    }
    kick(t, D_UP1, 585, 812, 40, 420, 420, 400);
    kick(t, D_UP1, 1335, 812, 40, 420, 420, 500);
    dust(t, D_UP1, 585, 812, 13, 260, 600, 1.1f);
    dust(t, D_UP1, 1335, 812, 13, 260, 700, 1.1f);
    dust(t, D_PECK2, 806, 806, 3, 60, 800, 0.5f);
    dust(t, D_PECK3, 1114, 806, 3, 60, 900, 0.5f);
    for (int i = 0; i < 2 && v < 1.0f; i++) {    /* the two birds */
        if (v > 0.0f) b[i] = dug_bird(i, t, &po);
        bird(b[i].x, b[i].y, i ? -1.0f : 1.0f, t + 0.21f * i, b[i].ang, 2.0f - b[i].sq, b[i].sq, b[i].k, 1.0f, b[i].hz, b[i].piv);
    }
    for (int i = 0; i < 2; i++) {                /* the glints on the tips */
        float d = (t - (i ? D_PECK3 : D_PECK2)) / 0.45f;
        V2 w = pt(&po, MW_PEAK[i], 0.0f);
        if (d > 0.0f && d < 1.0f) twinkle(w.x, w.y + 4.0f, 92.0f * sinf(PI * powf(d, 0.55f)), 1.0f - d * d);
    }
    float at[12], a = 1.0f - ss(v / 0.25f);
    for (int i = 0; i < 12; i++) at[i] = D_NAME + 0.045f * i;
    name_draw(t, at, a, NULL);
    shade(1.0f - ss(t / 0.45f));
    return ss((t - D_NAME - 0.55f) / 0.5f) * a;
}

/* ---------------------------------------------------------------- 2: flown in */
#define F_FLY   0.30f                            /* it comes past us ... */
#define F_BRAKE 1.80f                            /* ... and stops short; the birds go on */
#define F_NAME  3.35f
#define F_OUT   5.25f
static float flown_far(float t) { return t < F_BRAKE ? t * 1.6f : F_BRAKE * 1.6f + 0.30f * (1.0f - expf(-(t - F_BRAKE) * 5.0f)); }
static Pose flown_pose(float t) {
    float u = c01((t - F_FLY) / (F_BRAKE - F_FLY)), e = 1.0f - powf(1.0f - u, 2.1f), d = 150.0f * powf(MW_DIST / 150.0f, e);
    float oy = 560.0f * powf(1.0f - e, 1.25f), pit = mix(RAD(80.0f), RAD(62.0f), u), roll = RAD(13.0f) * sinf(5.2f * (t - F_FLY)) * powf(1.0f - u, 0.7f);
    if (t >= F_BRAKE) {
        float x = t - F_BRAKE;
        d = MW_DIST * (1.0f + 0.30f * expf(-3.4f * x) * sinf(7.5f * x));
        pit = TILT + (RAD(62.0f) - TILT) * expf(-7.0f * x) * cosf(9.0f * x);
        roll = RAD(3.0f) * expf(-4.0f * x) * sinf(13.0f * x);
        oy = -36.0f * expf(-4.0f * x) * sinf(8.0f * x);
    }
    Pose p = pose(960.0f, 500.0f, pit, 0.0f, roll);
    p.o = (V3){0.0f, oy, d - MW_DIST};
    return p;
}
/* Motavia: the map laid on a ball from its middle outward (it goes round both ways, so it has no edge), lit from the
 * upper left -- as the save's dive has it (main_sdl.c, globe_draw) */
static void planet(float x, float y, float r, float t) {
    enum { NR = 24, NS = 72 };
    glow(x - r * 0.12f, y - r * 0.10f, r * 1.28f, hx(0xFF9A5A, 0.20f), 1, 1.0f);
    for (int pass = 0; pass < 2; pass++) {       /* the ground; the air at its edge */
        use(pass ? NULL : A.world, SDL_BLENDMODE_BLEND);
        flush();
        if (!pass) SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP);
        room((NR + 2) * (NS + 1), (NR + 1) * NS * 6);
        int at = nv;
        for (int i = 0; i <= NR + 1; i++) {
            int rim = i > NR;                    /* (once more, a pixel out and clear: its edge smooth) */
            float a = PI / 2.0f * (float)(rim ? NR : i) / NR, sa = sinf(a), ca = cosf(a), m = a / PI;
            for (int j = 0; j <= NS; j++) {
                float th = 2.0f * PI * (float)j / NS, c = cosf(th), s = sinf(th);
                float l = c01(-0.62f * sa * c - 0.45f * sa * s + 0.64f * ca), g = 0.05f + 1.05f * powf(l, 0.8f), e = c01((sa - 0.86f) / 0.14f);
                float air = e * e * c01(l * 1.6f + 0.1f) * 0.55f;
                Col q = pass ? (Col){1.0f, 0.667f, 0.431f, air} : (Col){g, g, g, 1.0f};
                if (rim) q.a = 0.0f;
                float rr = r * sa + (rim ? 1.0f / T.k : 0.0f);
                vert(x + rr * c, y + rr * s, q, 0.40f + m * c + 0.004f * t, 0.55f + m * s);
                if (i && j) { int v4 = at + i * (NS + 1) + j; face4(v4 - 1, v4, v4 - NS - 1, v4 - NS - 2); }
            }
        }
        flush();
        SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);
    }
}
static float flown_draw(float t, SDL_Texture *menu) {
    float v = (t - F_OUT) / MWLOGO_FLIGHT, b = F_BRAKE, x0 = left() - 50.0f, x1 = right() + 50.0f, y0 = top() - 50.0f, y1 = bottom() + 50.0f;
    use(NULL, SDL_BLENDMODE_BLEND);
    rect(x0, y0, x1, y1, (Col){0.035f, 0.07f, 0.25f, 1.0f}, (Col){0.0f, 0.01f, 0.06f, 1.0f});
    shake(t, b, 16.0f, 0.6f);
    float s0 = flown_far(t - 1.0f / 60.0f), s1 = flown_far(t), spd = (s1 - s0) * 60.0f;
    use(t_dot, SDL_BLENDMODE_BLEND);
    for (uint32_t i = 0; i < 420; i++) {         /* the stars going by, streaks while it is fast */
        float an = (rnd(i, 21) * 2.0f - 1.0f) * PI, r = mix(0.06f, 1.2f, rnd(i, 22)), d = 1.0f - frac(rnd(i, 23) + s1 * 0.55f);
        float q = 1.0f / fmaxf(0.03f, d), q0 = 1.0f / fmaxf(0.03f, d + 0.028f * spd + 0.0005f), cx = 520.0f * r * cosf(an), cy = 520.0f * r * sinf(an);
        float ax = 960.0f + cx * q, ay = 440.0f + cy * q, bx = 960.0f + cx * q0, by = 440.0f + cy * q0;
        if (bx < x0 || bx > x1 || by < y0 || by > y1) continue;
        float hx2 = (ax - bx) / 2, hy = (ay - by) / 2, l = hypotf(hx2, hy), w = fminf(3.4f, 0.9f + 0.22f * q) * 0.95f;
        float ux = l > 0.01f ? hx2 / l : 1.0f, uy = l > 0.01f ? hy / l : 0.0f;
        sprite((ax + bx) / 2, (ay + by) / 2, ux * (l + w), uy * (l + w), -uy * w, ux * w,
               (Col){0.85f, 0.91f, 1.0f, mix(0.5f, 1.0f, rnd(i, 24)) * fminf(1.0f, (1.0f - d) * 3.0f)});
    }
    planet(1500.0f, 330.0f, 300.0f * (1.0f + 0.10f * fminf(1.4f, s1 / 2.9f) + (v > 0.0f ? 0.3f * v * v : 0.0f)), t);
    Pose rest = pose(960.0f, 500.0f, TILT, 0.0f, 0.0f), po = v > 0.0f ? leave(&rest, v) : flown_pose(t);
    float th = t < b - 0.06f ? 1.0f : expf(-9.0f * (t - b + 0.06f));
    if (t > F_FLY) {
        if (th > 0.02f)                          /* its engines, at its feet */
            for (int i = 0; i < 2; i++)
                for (int k = 12; k >= 0; k--) {
                    float l = 420.0f * (float)k / 12.0f * th * (0.85f + 0.15f * sinf(90.0f * t + (float)i)), w = 1.0f - (float)k / 13.0f;
                    float at[2] = {MW_FOOT[i][0], MW_FOOT[i][1] + 14.0f + l};
                    V2 p = pt(&po, at, MW_THICK / 2);
                    glow(p.x, p.y, fminf(520.0f, 78.0f * near_by(&po, at) * (0.35f + 0.65f * w)),
                         (Col){mix(0.25f, 0.95f, w * w), mix(0.45f, 0.97f, w), 1.0f, 0.42f * th * (0.35f + 0.65f * w)}, 1, 1.0f);
                }
        mark(&po, t < 4.0f ? -0.3f + 2.0f * (t - 3.0f) : -0.3f + 2.0f * (t - 4.5f), v > 0.0f ? menu : NULL, ss(v / 0.4f), 0.05f);
        float w = (t - b + 0.05f) / 0.40f;
        for (int i = 0; i < 2 && w > 0.0f && w < 1.0f; i++) {   /* the brakes: a burst from its two tips */
            V2 q = pt(&po, MW_PEAK[i], 0.0f);
            glow(q.x, q.y - 10.0f, 60.0f + 190.0f * eo(w, 3.0f), (Col){0.75f, 0.9f, 1.0f, 0.85f * powf(1.0f - w, 1.5f)}, 1, 1.0f);
        }
        for (int i = 0; i < 2; i++) {            /* the birds, holding on; then not */
            static const float GONE[2][2] = {{640, 215}, {905, 120}};
            float f = i ? -1.0f : 1.0f, seat[2] = {MW_FOOT[i][0] * 0.93f, MW_FOOT[i][1] * 0.80f}, t1 = b + 0.03f + 0.07f * i, u = (t - t1) / 0.80f;
            if (u < 0.0f) {
                V2 p = pt(&po, seat, 0.0f);
                bird(p.x, p.y + 6.0f, f, t + 0.2f * i, 0.16f * sinf(23.0f * t + 2.0f * i) - 0.28f * f, 1, 1, fminf(60.0f, 4.6f * near_by(&po, seat)), 1, 13, 0);
            } else if (u < 1.0f) {
                Pose from = flown_pose(t1);
                V2 p = pt(&from, seat, 0.0f);
                float e = eo(u, 1.7f), n = 1.0f - e, mx = mix(p.x, GONE[i][0], 0.35f), my = -120.0f, k = 4.6f * powf(1.0f - u, 1.25f) + 0.16f, a = f * (2.2f + 13.0f * u);
                float x = n * n * p.x + 2 * e * n * mx + e * e * GONE[i][0], y = n * n * p.y + 2 * e * n * my + e * e * GONE[i][1];
                bird(x - 20.0f * k * sinf(a), y + 20.0f * k * cosf(a), f, t, a, 1, 1, k, 1, 13, 0);   /* (tumbling about its middle) */
            } else {
                float q = (t - t1 - 0.80f) / 0.42f;
                if (q < 1.0f) twinkle(GONE[i][0], GONE[i][1], 74.0f * sinf(PI * powf(c01(q), 0.6f)), 1.0f - q * q * q);
            }
        }
    }
    float at[12], a = 1.0f - ss(v / 0.25f);
    for (int i = 0; i < 12; i++) at[i] = F_NAME + 0.045f * i;
    name_draw(t, at, a, NULL);
    shade(1.0f - ss(t / 0.3f));
    return ss((t - F_NAME - 0.55f) / 0.5f) * a;
}

/* ---------------------------------------------------------------- 3: tipped over */
/* MOTAVIA, then WORKS (PsiLok): the M is a W upside down. It comes down, goes over and is up again on the bars of the
 * launcher's own song (Her Last Breath: 1.806 s each, one of them 0.456 s in). */
#define O_FALL  0.036f
#define O_LAND  0.456f                           /* it drops in: an M ... */
#define O_MOTAV 0.80f                            /* ... "MOTAVIA" */
#define O_WALK0 0.75f
#define O_WALK1 1.65f
#define O_LOOK0 1.75f                            /* the birds' heads to one side, then the other */
#define O_LOOK1 2.45f
#define O_BACK1 2.76f                            /* the right one goes a few steps back ... */
#define O_RUN   2.84f
#define O_HOP0  2.92f                            /* (the left one is up on it in time) */
#define O_HOP1  3.30f
#define O_TIP0  3.26f                            /* ... and runs at it: over it goes, a W ... */
#define O_TIP1  4.067f
#define O_WORKS 4.20f                            /* ... "WORKS" */
#define O_ON0   5.11f                            /* on its two points it can't stay: over once more, the M again */
#define O_ON1   5.873f
#define O_OUT   6.95f
#define O_FLOOR 806.0f
#define O_HIT   1408.0f                          /* where the right one meets its foot ... */
#define O_KICK  3.41f                            /* ... and when that kicks it out of the picture */
static float over_go(float u) { return u < 1.0f ? u * u * (1.55f - 0.55f * u) : 1.0f; }   /* falling over: slowly, then not */
static float over_spin(float t) {                /* how far round it is */
    float d = t - O_LAND;
    if (t < O_LAND) return 0.0f;
    if (t < O_TIP0) return RAD(2.4f) * expf(-5.0f * d) * sinf(15.0f * d);
    if (t < O_TIP1) { d = (t - O_TIP0) / (O_TIP1 - O_TIP0); return -PI * (0.18f * d + 0.82f * over_go(d)); }   /* (pushed: it starts at once) */
    if (t < O_ON0) {                             /* it rocks on its points, and leans back a little before it goes */
        d = t - O_TIP1;
        return -PI - RAD(5.0f) * expf(-3.6f * d) * sinf(12.5f * d) + RAD(2.6f) * sinf(PI * c01((t - O_ON0 + 0.26f) / 0.26f));
    }
    if (t < O_ON1) return -PI - PI * over_go((t - O_ON0) / (O_ON1 - O_ON0));
    d = t - O_ON1;
    return -RAD(4.2f) * expf(-6.0f * d) * sinf(15.0f * d);
}
static Pose over_pose(float t) {
    Pose p = pose(960.0f, 0.0f, TILT, over_spin(t), 0.0f);
    float low = -1e9f, d = c01((t - O_FALL) / (O_LAND - O_FALL));
    for (int i = 0; i < MW_N0; i++) low = fmaxf(low, fmaxf(pt(&p, MW_AT[i], 0.0f).y, pt(&p, MW_AT[i], MW_THICK).y));
    p.cy = O_FLOOR - low - (t >= O_LAND ? 0.0f : 1050.0f * (1.0f - d * d));   /* (its lowest corner on the floor, however it lies) */
    return p;
}
static float over_top(const V2 *f, float x) {    /* the block's upper edge there; 1e9: it isn't there */
    float y = 1e9f;
    for (int i = 0; i < MW_N0; i++) {
        const V2 *a = &f[i], *b = &f[(i + 1) % MW_N0];
        if ((a->x - x) * (b->x - x) <= 0.0f && a->x != b->x) y = fminf(y, a->y + (b->y - a->y) * (x - a->x) / (b->x - a->x));
    }
    return y;
}
#define RIDE_N 500                               /* the rider's height, from 3 s on, every 1/120 s, smoothed */
static float ride[RIDE_N];
static float rider_x(float t) { return mix(800.0f, 960.0f, ss((t - O_HOP1) / (O_TIP1 - O_HOP1))); }
static int over_goes(float t) { return t < O_TIP1 || (t > O_ON0 && t < O_ON1); }
static void over_ride(void) {
    static float raw[RIDE_N];
    for (int k = 0; k < RIDE_N; k++) {
        float t = 3.0f + (float)k / 120.0f, x = rider_x(t), y = 1e9f;
        Pose p = over_pose(t);
        V2 f[MW_N0];
        for (int i = 0; i < MW_N0; i++) f[i] = pt(&p, MW_AT[i], 0.0f);
        if (over_goes(t)) for (int d = -2; d <= 2; d++) y = fminf(y, over_top(f, x + 23.0f * (float)d));
        else y = over_top(f, 960.0f);
        raw[k] = y < 1e8f ? y : k ? raw[k - 1] : 500.0f;
    }
    for (int k = 0; k < RIDE_N; k++) {
        float s = 0.0f, w = 0.0f;
        for (int d = -7; d <= 7; d++) {
            int i = k + d < 0 ? 0 : k + d >= RIDE_N ? RIDE_N - 1 : k + d;
            float h = 0.5f + 0.5f * cosf(PI * (float)d / 7.5f);
            s += raw[i] * h;
            w += h;
        }
        ride[k] = s / w;
    }
}
static float rider_y(float t) {
    float k = cl((t - 3.0f) * 120.0f, 0.0f, RIDE_N - 1.01f);
    int i = (int)k;
    return mix(ride[i], ride[i + 1], k - (float)i);
}
static float over_draw(float t, SDL_Texture *menu) {
    enum { N = 96 };
    float v = (t - O_OUT) / MWLOGO_FLIGHT, x0 = left(), x1 = right(), y0 = top(), y1 = bottom();
    use(NULL, SDL_BLENDMODE_BLEND);
    rect(x0, y0, x1, y1, (Col){0, 0, 0, 1}, (Col){0, 0, 0, 1});
    if (t > O_LAND) {                            /* the ground's colours, out in a ring from where it lands */
        float far = hypotf(fmaxf(960.0f - x0, x1 - 960.0f), fmaxf(O_FLOOR - y0, y1 - O_FLOOR)) + 30.0f, r = far * eo((t - O_LAND) / 0.55f, 2.2f);
        V2 p[N];
        use(t_ground, SDL_BLENDMODE_BLEND);
        if (r < far - 1.0f) {
            room(N + 1, N * 3);
            int at = vert(960.0f, O_FLOOR, (Col){1, 1, 1, 1}, (960.0f - x0) / (x1 - x0), (O_FLOOR - y0) / (y1 - y0));
            for (int i = 0; i < N; i++) {
                p[i] = (V2){960.0f + r * cosf(2.0f * PI * (float)i / N), O_FLOOR + r * sinf(2.0f * PI * (float)i / N)};
                vert(p[i].x, p[i].y, (Col){1, 1, 1, 1}, (p[i].x - x0) / (x1 - x0), (p[i].y - y0) / (y1 - y0));
                tri(at, at + 1 + i, at + 1 + (i + 1) % N);
            }
            use(NULL, SDL_BLENDMODE_BLEND);
            line(p, N, 1, 10.0f, &(Col){1.0f, 0.85f, 0.7f, 0.8f * (1.0f - r / far)}, 0, NULL);
        } else {
            sprite((x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, 0, 0, (y1 - y0) / 2, (Col){1, 1, 1, 1});
        }
    }
    shake(t, O_LAND, 22.0f, 0.5f);
    shake(t, O_TIP1, 20.0f, 0.5f);
    shake(t, O_ON1, 20.0f, 0.5f);
    Pose rest = over_pose(fminf(t, O_OUT)), po = v > 0.0f ? leave(&rest, v) : rest;
    float pv[2] = {po.piv.x, po.piv.y}, z = v > 0.0f ? near_by(&po, pv) : 1.0f;
    if (t > O_FALL && v < 0.3f) {                /* its shadow on the floor, under what touches it */
        float lo = 1e9f, hi = -1e9f, low = -1e9f;
        for (int i = 0; i < MW_N0; i++) {
            V2 p = pt(&po, MW_AT[i], MW_THICK);
            low = fmaxf(low, p.y);
            if (p.y > O_FLOOR - 60.0f) { lo = fminf(lo, p.x); hi = fmaxf(hi, p.x); }
        }
        if (lo > hi) { lo = 800.0f; hi = 1120.0f; }
        float near = c01(1.0f - (O_FLOOR - low) / 500.0f);
        glow((lo + hi) / 2, O_FLOOR + 4.0f, fmaxf(120.0f, (hi - lo) * 0.72f), (Col){0.05f, 0.0f, 0.12f, 0.75f * near * near}, 0, 0.10f);
    }
    if (t > O_FALL) mark(&po, -0.3f + 2.0f * (t - O_ON1 - 0.20f), v > 0.0f ? menu : NULL, ss(v / 0.4f), 0.12f);
    puff(t, O_LAND, 960, O_FLOOR + 6, 18, 520, (Col){1.0f, 0.72f, 0.72f, 0.26f}, 600, 1.0f, 55);
    puff(t, O_TIP1, 960, O_FLOOR + 6, 18, 520, (Col){1.0f, 0.72f, 0.72f, 0.26f}, 700, 1.0f, 55);
    puff(t, O_ON1, 960, O_FLOOR + 6, 18, 520, (Col){1.0f, 0.72f, 0.72f, 0.26f}, 650, 1.0f, 55);
    for (int i = 0; i < 2 && t >= O_WALK0; i++) {
        float f = i ? -1.0f : 1.0f, stand = 960.0f - f * 590.0f, x = stand, y = O_FLOOR + 8.0f, ang = 0.0f, hz = 6.0f, k = 5.0f, tt = t + 0.21f * i;
        if (t < O_WALK1) {
            float u = c01((t - O_WALK0 - 0.08f * i) / (O_WALK1 - O_WALK0 - 0.08f)), e = u * (1.7f - 0.7f * u);
            x = mix(i ? fmaxf(right() + 130.0f, 2070.0f) : fminf(left() - 130.0f, -150.0f), stand, e);
            y -= 26.0f * fabsf(sinf(u * PI * 4.0f));
            ang = f * 0.10f * sinf(u * PI * 8.0f);
            hz = 11.0f;
        } else if (t < O_LOOK1) {                /* what is it? */
            float d = t - O_LOOK0 - 0.06f * i;
            ang = f * (0.34f * ss(d / 0.10f) * (1.0f - ss((d - 0.28f) / 0.10f)) - 0.30f * ss((d - 0.34f) / 0.10f) * (1.0f - ss((d - 0.60f) / 0.10f)));
        }
        if (!i && t >= O_HOP0) {
            float u = c01((t - O_HOP0) / (O_HOP1 - O_HOP0)), on = fmaxf(t, O_HOP1), rx = rider_x(on), ry = rider_y(on) + 8.0f;
            if (v > 0.0f) { V2 q = pt(&po, MW_DIP, 0.0f); rx = q.x; ry = q.y + 8.0f; k = 5.0f * z; }
            if (u < 1.0f) {
                x = mix(stand, rx, u);
                y = mix(O_FLOOR + 8.0f, ry, u) - 550.0f * u * (1.0f - u);
                ang = 0.25f * sinf(PI * u);
            } else {                             /* running along the top of it as it goes; in its middle while it stands */
                x = rx;
                y = ry;
                if (over_goes(t)) { hz = 18.0f; ang = 0.10f + 0.10f * sinf(40.0f * t); }
                else if (t < O_ON0) ang = 0.16f * expf(-2.4f * (t - O_TIP1)) * sinf(12.5f * (t - O_TIP1));
                float d = (t - O_ON1) / 0.36f, h = (t - O_TIP1) / 0.26f;
                if (d >= 0.0f && d < 1.0f) y -= 360.0f * d * (1.0f - d);
                if (h >= 0.0f && h < 1.0f) y -= 170.0f * h * (1.0f - h);
            }
        }
        if (i && t >= O_LOOK1) {
            float d = t - O_KICK;
            if (d >= 0.0f) {                     /* its foot comes up and takes the bird along */
                float a = 11.0f * d;
                if (d < 2.0f) bird(O_HIT + 1050.0f * d - 100.0f * sinf(a), O_FLOOR - 92.0f - 1350.0f * d + 1100.0f * d * d + 100.0f * cosf(a), f, tt, a, 1, 1, k, 1, 14, 0);
                continue;
            }
            float b = c01((t - O_LOOK1) / (O_BACK1 - O_LOOK1)), r = c01((t - O_RUN) / (O_TIP0 - O_RUN));
            x = mix(stand + 100.0f * ss(b), O_HIT, r * r * (1.6f - 0.6f * r));
            y -= 20.0f * fabsf(sinf(b * PI * 2.0f)) + (r < 1.0f ? 16.0f * fabsf(sinf(r * PI * 3.0f)) : 0.0f);
            hz = 18.0f;
            ang = f * (r > 0.0f ? 0.30f * ss(r / 0.3f) : -0.12f * sinf(PI * b));
            if (r >= 1.0f) {                     /* up against it */
                float q = c01((t - O_TIP0) / (O_KICK - O_TIP0));
                bird(x, y, f, tt, ang * (1.0f - q), mix(0.80f, 1.0f, q), mix(1.10f, 1.0f, q), k, 1, 6, 0);
                continue;
            }
        }
        bird(x, y, f, tt, ang, 1, 1, k, 1, hz, 0);
    }
    /* "MOTAVIA" under the middle of its M; the W's landing knocks it aside, and "WORKS" has its place */
    float at[12], dx[12] = {0}, a = 1.0f - ss(v / 0.25f), mid = MW_NAME_W / 2 - (float)(MW_LETTER[0][4] + MW_LETTER[6][4] + MW_LETTER[6][2]) / 2;
    for (int i = 0; i < 12; i++) {
        at[i] = i < 7 ? O_MOTAV + 0.045f * i : O_WORKS + 0.05f * (i - 7);
        if (i < 7) dx[i] = mid * NAME_W / MW_NAME_W * (1.0f - back((t - O_TIP1 - 0.012f * i) / 0.30f, 1.3f));
    }
    name_draw(t, at, a, dx);
    return ss((t - O_WORKS - 0.70f) / 0.5f) * a;
}

/* ---------------------------------------------------------------- the openings */
typedef struct { float t; int id; } Cue;         /* the game's own sounds, by its numbers */
#define LETTERS(t0, gap, n) {t0, 0xF2}, {(t0) + (gap), 0xF2}, {(t0) + 2 * (gap), 0xF2}, {(t0) + 3 * (gap), 0xF2}, {(t0) + 4 * (gap), 0xF2}
static const Cue DUG[] = {{1.46f, 0xE8}, {1.82f, 0xE8}, {1.88f, 0xC4}, {2.20f, 0xE8}, {2.26f, 0xC4}, {2.86f, 0xB8}, {3.00f, 0xDD}, {4.28f, 0xC0},
    LETTERS(4.95f, 0.045f, 5), LETTERS(5.175f, 0.045f, 5), {5.40f, 0xF2}, {5.445f, 0xF2}, {6.90f, 0xDE}, {99, 0}};
static const Cue FLOWN[] = {{0.30f, 0xE3}, {1.78f, 0xE5}, {1.88f, 0xEF}, {2.63f, 0xC4}, {2.72f, 0xC4},
    LETTERS(3.35f, 0.045f, 5), LETTERS(3.575f, 0.045f, 5), {3.80f, 0xF2}, {3.845f, 0xF2}, {5.30f, 0xDE}, {99, 0}};
static const Cue OVER[] = {{0.44f, 0xC0}, LETTERS(0.80f, 0.045f, 5), {1.025f, 0xF2}, {1.07f, 0xF2}, {1.82f, 0xF3}, {2.15f, 0xF3}, {2.94f, 0xB8}, {3.26f, 0xB5}, {3.41f, 0xEF}, {4.05f, 0xC0},
    LETTERS(4.20f, 0.05f, 5), {5.11f, 0xB5}, {5.855f, 0xC0}, {7.00f, 0xDE}, {99, 0}};
static const struct { float (*draw)(float, SDL_Texture *); float out; const Cue *cue; } SHOW[MWLOGO_OPENINGS] = {
    {dug_draw, D_OUT, DUG}, {flown_draw, F_OUT, FLOWN}, {over_draw, O_OUT, OVER}};
static int now, cue_at;

static void stage(int ow, int oh) {
    out_w = ow;
    out_h = oh;
    T.k = fminf((float)oh / STAGE_H, (float)ow / MWLOGO_NARROW);
    T.x = (float)ow / 2.0f - STAGE_W / 2 * T.k;
    T.y = (float)oh / 2.0f - STAGE_H / 2 * T.k;
}
static void start(SDL_Renderer *r) {
    R = r;
    nv = ni = 0;
    tex = NULL;
    mode = SDL_BLENDMODE_BLEND;
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);
}
static void finish(void) {
    flush();
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
}

int mwlogo_begin(SDL_Renderer *r, int which, const MwlogoArt *art, int ow, int oh) {
    if (which < 0 || which >= MWLOGO_OPENINGS) return 0;
    A = *art;
    if ((which == MWLOGO_FLOWN && !A.world) || (which == MWLOGO_DUG && !A.desert)) return 0;
    R = r;
    stage(ow, oh);
    if (!pictures()) return 0;
    letters(NAME_W * T.k);
    if (which == MWLOGO_DUG) dug_sand();
    if (which == MWLOGO_OVER) over_ride();
    now = which;
    cue_at = 0;
    return 1;
}
float mwlogo_out(void) { return SHOW[now].out; }
float mwlogo_over(void) { return SHOW[now].out + MWLOGO_FLIGHT; }
float mwlogo_draw(int ow, int oh, float t, SDL_Texture *menu) {
    start(R);
    stage(ow, oh);
    float credit = SHOW[now].draw(t, menu);
    finish();
    return credit;
}
int mwlogo_sound(float t) {
    const Cue *c = &SHOW[now].cue[cue_at];
    if (t < c->t) return 0;
    cue_at++;
    return c->id;
}
void mwlogo_done(void) {
    memset(&A, 0, sizeof A);
    if (t_name) SDL_DestroyTexture(t_name);      /* (the rest is small, and the menu's corner has its use of it) */
    t_name = NULL;
}
void mwlogo_mark(SDL_Renderer *r, float cx, float cy, float w) {
    R = r;
    if (!pictures()) return;
    start(r);
    SDL_GetRenderOutputSize(r, &out_w, &out_h);
    T.k = 1.0f;
    T.x = T.y = 0.0f;
    Pose p = pose(cx, cy, TILT, 0.0f, 0.0f);
    p.k = w / MW_WIDE;
    mark(&p, -9.0f, NULL, 0.0f, 0.05f);
    finish();
}
