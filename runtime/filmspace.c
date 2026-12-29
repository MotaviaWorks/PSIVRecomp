/*
 * The opening film's space: see filmspace.h. (Goes on from tour.c: its camera, its balls, its star and sky.)
 */
#include "filmspace.h"
#include "tour.c"

/* ------------------------------------------------------------------ the title screen, as a place
 * Where the game's title was "taken from": with the picture's middle straight ahead and TF its focal length (its pixels),
 * the edge of its big world is a ball's to a quarter of a pixel. So its picture is laid back onto two balls and the
 * sky behind them, and a camera that comes to rest there sees the title screen, to the pixel. */
#define TF (1.18f * TITLE_H)
#define CANVAS 1024                              /* its picture and what is round it, one of its pixels each: from (-CX0, -CY0) */
#define CX0 352
#define CY0 300
static const V3 BIG_AT = {0.37061f, -0.70219f, 0.60792f}, SMALL_AT = {-0.25418f, 0.17598f, 0.95101f};   /* (made unit below) */
#define BIG_HALF 0.6624f                         /* rad: half of how wide each looks from there */
#define SMALL_HALF 0.1066f
#define BIG_R 60.0f
#define SMALL_R 12.0f
#define HALO 0.050f                              /* rad: its air, past its edge */
static V3 big_c, small_c, big_o, small_o, E1, E2;   /* ways to them, where they are; two across the way to the big one */
typedef struct { V3 d; Rgb c; } TStar;
static TStar tstar[400];
static int ntstar;
static SDL_Texture *t_csky, *t_cbig, *t_csmall, *t_title, *t_logo;

static V3 title_way(float x, float y) { return unit(v3(x - TITLE_W * 0.5f, TITLE_H * 0.5f - y, TF)); }   /* a point of its picture: which way that is */
static void title_px(V3 d, float *x, float *y) {
    float z = fmaxf(d.z, 0.02f);
    *x = TITLE_W * 0.5f + d.x * TF / z; *y = TITLE_H * 0.5f - d.y * TF / z;
}
static float angle(V3 a, V3 b) { return acosf(fmaxf(-1.0f, fminf(1.0f, dot(a, b)))); }
static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
static uint32_t rgb8(unsigned r, unsigned g, unsigned b) { return 0xFF000000u | r << 16 | g << 8 | b; }
static int sky_colour(uint32_t c) { c &= 0xFFFFFF; return c == 0 || c == 0x000024 || c == 0x00006D; }   /* (all the others up there are stars) */
static uint32_t sky_dither(float b, int x, int y) {
    float th = ((float)BAYER[y & 3][x & 3] + 0.5f) / 16.0f;
    if (b < 36.0f) return b / 36.0f > th ? rgb8(0, 0, 36) : rgb8(0, 0, 0);
    return (b - 36.0f) / 73.0f > th ? rgb8(0, 0, 109) : rgb8(0, 0, 36);
}
static float fold(float v, float a, float b) {   /* back and forth between them */
    float w = b - a;
    if (w <= 1e-5f) return a;
    v = fmodf(v - a, 2.0f * w);
    if (v < 0.0f) v += 2.0f * w;
    return a + (v > w ? 2.0f * w - v : v);
}

static void title_places(void) {
    big_c = unit(BIG_AT); small_c = unit(SMALL_AT);
    big_o = mul(big_c, BIG_R / sinf(BIG_HALF)); small_o = mul(small_c, SMALL_R / sinf(SMALL_HALF));
    E1 = unit(sub(v3(0, 1, 0), mul(big_c, big_c.y))); E2 = cross(big_c, E1);
}
static int title_make(SpacePics *s) {
    const uint32_t *bg = s->title;
    static uint8_t hole[TITLE_H][TITLE_W];
    static float fill[TITLE_H][TITLE_W];
    static uint32_t plain[TITLE_H][TITLE_W];
    title_places();
    for (int i = 0; i < 3; i++) if (!pic(&s->canvas[i], CANVAS, CANVAS)) return 0;
    uint32_t *canvas_sky = s->canvas[0].px, *canvas_big = s->canvas[1].px, *canvas_small = s->canvas[2].px;
    /* its sky without its worlds and its stars */
    ntstar = 0;
    for (int y = 0; y < TITLE_H; y++)
        for (int x = 0; x < TITLE_W; x++) {
            V3 d = title_way((float)x + 0.5f, (float)y + 0.5f);
            hole[y][x] = angle(d, small_c) < SMALL_HALF + 0.018f || angle(d, big_c) < BIG_HALF + HALO;
            uint32_t c = bg[y * TITLE_W + x];
            fill[y][x] = (float)(c & 255);
            if (!hole[y][x] && !sky_colour(c)) {
                if (ntstar < 400) tstar[ntstar++] = (TStar){d, {(float)(c >> 16 & 255) / 255.0f, (float)(c >> 8 & 255) / 255.0f, (float)(c & 255) / 255.0f}};
                fill[y][x] = -1.0f;
            }
        }
    for (int y = 0; y < TITLE_H; y++)                /* (what is behind a star: as what is about it) */
        for (int x = 0; x < TITLE_W; x++) {
            if (fill[y][x] >= 0.0f) continue;
            float sum = 0; int n = 0;
            for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++) {
                int X = x + i, Y = y + j;
                if (X < 0 || Y < 0 || X >= TITLE_W || Y >= TITLE_H || fill[Y][X] < 0.0f || !sky_colour(bg[Y * TITLE_W + X])) continue;
                sum += fill[Y][X]; n++;
            }
            fill[y][x] = n ? -2.0f - sum / (float)n : -2.0f;
        }
    for (int y = 0; y < TITLE_H; y++)
        for (int x = 0; x < TITLE_W; x++) {
            if (fill[y][x] <= -2.0f) { fill[y][x] = -2.0f - fill[y][x]; plain[y][x] = sky_dither(fill[y][x], x, y); }
            else plain[y][x] = bg[y * TITLE_W + x];
            if (hole[y][x]) fill[y][x] = 14.0f;
        }
    for (int k = 0; k < 500; k++)                    /* (behind a world: as smooth as it goes from side to side of it) */
        for (int y = 0; y < TITLE_H; y++)
            for (int x = k & 1; x < TITLE_W; x++) {
                if (!hole[y][x]) continue;
                float l = fill[y][x ? x - 1 : x], r = fill[y][x < TITLE_W - 1 ? x + 1 : x], u = fill[y ? y - 1 : y][x], d = fill[y < TITLE_H - 1 ? y + 1 : y][x];
                fill[y][x] = (l + r + u + d) * 0.25f;
            }
    for (int y = 0; y < TITLE_H; y++)
        for (int x = 0; x < TITLE_W; x++) if (hole[y][x]) plain[y][x] = sky_dither(fill[y][x] * 0.8f, x, y);
    for (int y = 0; y < CANVAS; y++)
        for (int x = 0; x < CANVAS; x++) {
            int X = (int)fold((float)(x - CX0) + 0.5f, 0.0f, TITLE_W), Y = (int)fold((float)(y - CY0) + 0.5f, 0.0f, TITLE_H);
            uint32_t c = plain[Y > TITLE_H - 1 ? TITLE_H - 1 : Y][X > TITLE_W - 1 ? TITLE_W - 1 : X];
            float qx = (float)(x - CX0), qy = (float)(y - CY0), off = fmaxf(fmaxf(-qx, qx - (TITLE_W - 1)), fmaxf(-qy, qy - (TITLE_H - 1)));
            if (off > 0.0f && (float)(hash2(x, y, 41) & 255) / 255.0f < ss(0.0f, 44.0f, off)) {
                V3 d = title_way(qx + 0.5f, qy + 0.5f);
                float w = fbm3(mul(d, 2.1f), 4, 705), v = fbm3(add(mul(d, 3.3f), v3(0.9f * w, 0.9f * w, 0)), 5, 719), l = fbm3(add(mul(d, 5.0f), v3(w, 0, w)), 5, 733);
                float b = 150.0f * (v + 0.22f + 0.35f * w) - 120.0f * ss(0.10f, 0.45f, l);
                c = sky_dither(fmaxf(0.0f, fminf(86.0f, b)), x, y);
            }
            canvas_sky[y * CANVAS + x] = c;
        }
    /* the small world: past its edge as at it */
    float sx, sy;
    title_px(small_c, &sx, &sy);
    for (int y = 0; y < CANVAS; y++)
        for (int x = 0; x < CANVAS; x++) {
            float dx = (float)(x - CX0) + 0.5f - sx, dy = (float)(y - CY0) + 0.5f - sy, l = sqrtf(dx * dx + dy * dy);
            V3 d = title_way(sx + dx, sy + dy);
            uint32_t c = 0;
            if (l < 60.0f) {
                float k = 1.0f;
                while (k > 0.5f && angle(title_way(sx + dx * k, sy + dy * k), small_c) > SMALL_HALF - 0.0095f) k -= 0.01f;
                int X = (int)floorf(sx + dx * k), Y = (int)floorf(sy + dy * k);
                c = bg[Y * TITLE_W + X];
                (void)d;
            }
            canvas_small[y * CANVAS + x] = c | 0xFF000000u;
        }
    /* the big one: round its edge and in from it, what is past the picture from what is in it, going into the night */
    enum { TURNS = 1024 };
    static float least[TURNS];
    float t0 = 9.0f, t1 = -9.0f;
    for (int i = 0; i < TURNS; i++) {
        float th = ((float)i + 0.5f) / TURNS * 2.0f * PI - PI;
        least[i] = 9.0f;
        for (float ro = BIG_HALF - 0.004f; ro > 0.02f; ro -= 0.002f) {
            float x, y;
            V3 d = add(mul(big_c, cosf(ro)), mul(add(mul(E1, cosf(th)), mul(E2, sinf(th))), sinf(ro)));
            if (d.z < 0.05f) break;
            title_px(d, &x, &y);
            if (x < 0.0f || y < 0.0f || x >= TITLE_W || y >= TITLE_H) break;
            least[i] = ro;
        }
        if (least[i] < BIG_HALF - 0.10f) { t0 = fminf(t0, th); t1 = fmaxf(t1, th); }
    }
    for (int y = 0; y < CANVAS; y++)
        for (int x = 0; x < CANVAS; x++) {
            int X = x - CX0, Y = y - CY0;
            uint32_t c = 0;
            V3 d = title_way((float)X + 0.5f, (float)Y + 0.5f);
            float ro = angle(d, big_c);
            if (X >= 0 && Y >= 0 && X < TITLE_W && Y < TITLE_H) c = ro < BIG_HALF + HALO ? bg[Y * TITLE_W + X] : 0;
            else if (ro < BIG_HALF + HALO + 0.02f) {
                float th = atan2f(dot(d, E2), dot(d, E1)), far = 0.0f;
                float past = fmaxf(0.0f, th - t1), before = fmaxf(0.0f, t0 - th);   /* (round it, beyond what there is) */
                th = fold(th, t0, t1);
                int i = (int)((th + PI) / (2.0f * PI) * TURNS);
                i = i < 0 ? 0 : i > TURNS - 1 ? TURNS - 1 : i;
                float lo = least[i] + 0.003f;
                if (ro < lo) { far = lo - ro; ro = fold(ro, lo, BIG_HALF - 0.02f); }
                V3 e = add(mul(big_c, cosf(ro)), mul(add(mul(E1, cosf(th)), mul(E2, sinf(th))), sinf(ro)));
                float px, py;
                title_px(e, &px, &py);
                int PX = px < 0 ? 0 : px > TITLE_W - 1 ? TITLE_W - 1 : (int)px, PY = py < 0 ? 0 : py > TITLE_H - 1 ? TITLE_H - 1 : (int)py;
                c = bg[PY * TITLE_W + PX];
                float in_ = BIG_HALF - angle(d, big_c);
                if (past > 0.0f) far = fmaxf(far, 0.40f * past * ss(0.02f, 0.14f, in_));   /* (to the right it goes into the night; its edge stays lit) */
                if (before > 0.0f) far = fmaxf(far, in_ - 0.10f - 0.02f * fbm(th * 9.0f + 7.0f, ro * 9.0f + 7.0f, 4096, 3, 91));
                if (far > 0.0f) {
                    static const uint32_t NIGHT[6] = {0xFF000000u, 0xFF000024u, 0xFF000048u, 0xFF00006Du, 0xFF122A92u, 0xFF2448B6u};
                    float k = expf(-far / 0.13f), l = (float)(c >> 16 & 255) * 0.25f + (float)(c >> 8 & 255) * 0.45f + (float)(c & 255) * 0.30f;
                    float v = k * l / 200.0f * 5.0f + 0.35f + 0.9f * k + 1.5f * fbm(cosf(th * 1.0f) * ro * 9.0f + 40.0f, sinf(th) * ro * 9.0f + 40.0f, 4096, 4, 611) * (0.35f + k);
                    v += (float)(hash2(X, Y, 17) & 255) / 255.0f - 0.5f;
                    int j = (int)floorf(v);
                    if ((float)(hash2(X, Y, 29) & 255) / 256.0f < ss(0.0f, 0.11f, far)) c = NIGHT[j < 0 ? 0 : j > 5 ? 5 : j];
                }
            }
            canvas_big[y * CANVAS + x] = c | 0xFF000000u;
        }
    return 1;
}
static void canvas_uv(V3 d, SDL_FPoint *p) {     /* which way it lies from where the title was taken: where that is on the canvases */
    float x, y;
    title_px(d, &x, &y);
    p->x = (x + CX0) / CANVAS; p->y = (y + CY0) / CANVAS;
}

/* the sky with the title's picture on it, a: how strong */
static void title_sky(float a) {
    enum { GX = 48, GY = 30 };
    static SDL_Vertex v[(GX + 1) * (GY + 1)];
    static int id[GX * GY * 6];
    if (a <= 0.0f) return;
    int n = 0, k = 0;
    static int ok[(GX + 1) * (GY + 1)];
    for (int j = 0; j <= GY; j++)
        for (int i = 0; i <= GX; i++) {
            float x = (float)C.w * (float)i / GX, y = (float)C.h * (float)j / GY;
            V3 d = unit(add(C.f, add(mul(C.r, (x - C.cx) / C.foc), mul(C.u, (C.cy - y) / C.foc))));
            v[n].position.x = x; v[n].position.y = y;
            ok[n] = d.z > 0.30f;
            canvas_uv(d, &v[n].tex_coord);
            float e = a * ss(0.32f, 0.55f, d.z);
            v[n].color = (SDL_FColor){1, 1, 1, e};
            n++;
        }
    for (int j = 0; j < GY; j++)
        for (int i = 0; i < GX; i++) {
            int p = j * (GX + 1) + i, q = p + GX + 1;
            if (!ok[p] || !ok[p + 1] || !ok[q] || !ok[q + 1]) continue;
            id[k++] = p; id[k++] = q; id[k++] = q + 1; id[k++] = p; id[k++] = q + 1; id[k++] = p + 1;
        }
    SDL_SetTextureBlendMode(t_csky, SDL_BLENDMODE_BLEND);
    if (k) SDL_RenderGeometry(R, t_csky, v, n, id, k);
}

/* one of its worlds, wherever we are: 0 the small, 1 the big */
static void title_world(int which, float a) {
    static SDL_Vertex v[(NS * 2 + 1) * 7];
    static int id[NS * 2 * 6 * 6], ok[(NS * 2 + 1) * 7];
    V3 o = which ? big_o : small_o;
    float r = which ? BIG_R : SMALL_R;
    SDL_Texture *t = which ? t_cbig : t_csmall;
    int n = cap_make(o, r);
    if (!n) return;
    if (which) {                                 /* its air, past its edge */
        int m = 0, k = 0, seg = NS * 2;
        float cm = cosf(cap.most), sm = sinf(cap.most), round = asinf(fminf(1.0f, cap.r / cap.d));
        V3 up0 = mul(big_c, -1.0f), on0 = unit(sub(v3(0, 0, 1), mul(up0, up0.z))), side0 = cross(up0, on0);
        V3 side_ = unit(cross(cap.a, on0)), on_ = cross(side_, cap.a);
        for (int j = 0; j <= seg; j++) {
            float th = 2.0f * PI * (float)(j == seg ? 0 : j) / (float)seg;
            V3 w = add(mul(cap.a, cm), mul(add(mul(cap.b, cosf(th)), mul(cap.c, sinf(th))), sm)), out = unit(sub(w, mul(cap.a, dot(w, cap.a))));
            float ph = atan2f(dot(out, side_), dot(out, on_));   /* round which way of the title's: as far from ahead */
            V3 e = add(mul(on0, cosf(ph)), mul(side0, sinf(ph)));
            for (int i = 0; i <= 6; i++) {
                float s = (float)i / 6.0f, ro = i ? round + HALO * s : round - 3.0f / C.foc, z;   /* (from the eye: that much wider) */
                V3 d = add(mul(cap.a, -cosf(ro)), mul(out, sinf(ro)));
                ok[m] = project(add(C.p, mul(d, cap.d)), &v[m].position.x, &v[m].position.y, &z);
                V3 g = add(mul(big_c, cosf(BIG_HALF + HALO * s)), mul(e, sinf(BIG_HALF + HALO * s)));
                canvas_uv(g, &v[m].tex_coord);
                v[m].color = (SDL_FColor){1, 1, 1, a * (i == 0 ? 1.0f : ss(1.0f, 0.55f, s))};
                m++;
            }
        }
        for (int j = 0; j < seg; j++)
            for (int i = 0; i < 6; i++) {
                int p = j * 7 + i, q = p + 7;
                if (!ok[p] || !ok[p + 1] || !ok[q] || !ok[q + 1]) continue;
                id[k++] = p; id[k++] = p + 1; id[k++] = q + 1; id[k++] = p; id[k++] = q + 1; id[k++] = q;
            }
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        look_mode(SDL_BLENDMODE_BLEND);
        if (k) SDL_RenderGeometry(R, t, v, m, id, k);
    }
    V3 home = unit(mul(o, -1.0f));
    float brim = r / len(o) + 0.05f;
    for (int i = 0; i < n; i++) {
        V3 q = pt[i].n;
        float m = dot(q, home);
        if (m < brim) {                          /* (past its edge as seen from there) */
            V3 flat = unit(sub(q, mul(home, m)));
            m = fminf(1.0f, 2.0f * brim - m);
            q = add(mul(home, m), mul(flat, sqrtf(1.0f - m * m)));
        }
        canvas_uv(unit(add(o, mul(q, r))), &vx[i].tex_coord);
        vx[i].color = (SDL_FColor){1, 1, 1, a * pt[i].edge};
    }
    draw(t, SDL_BLENDMODE_BLEND, n);
}

/* ------------------------------------------------------------------ stars, and the ways they go round */
#define TRAILS 1300
#define ROUND 520                                /* (of them, about the pole) */
static struct { V3 d; float m; } tr[TRAILS];
static void trails_make(V3 pole) {
    V3 a1 = unit(cross(fabsf(pole.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0), pole)), a2 = cross(pole, a1);
    for (uint32_t i = 0; i < TRAILS; i++) {
        if (i < ROUND) {
            float q = (6.0f + 400.0f * rnd(i, 511)) / (270.0f * 1.18f), w = rnd(i, 512) * 2.0f * PI;
            tr[i].d = unit(add(pole, mul(add(mul(a1, cosf(w)), mul(a2, sinf(w))), q)));
            tr[i].m = rnd(i, 513);
            continue;
        }
        float z = rnd(i, 501) * 2.0f - 1.0f, a = rnd(i, 502) * 2.0f * PI, s = sqrtf(1.0f - z * z);
        tr[i].d = v3(s * cosf(a), z, s * sinf(a));
        tr[i].m = rnd(i, 503);
    }
}
/* those of the title and as many again, turned `back` about the pole, each drawn along the last `arc` of its way; own:
 * how much there is of those that are not the title's */
static void trails(V3 pole, float back, float arc, float a, float own, float round_) {
    enum { MOST = 14 };
    static SDL_Vertex v[(TRAILS + 400) * (MOST + 1) * 2];
    static int id[(TRAILS + 400) * MOST * 6];
    int n = 0, k = 0, seg = (int)ceilf(arc / 0.045f);
    float px = C.foc / TF;                       /* one of the title's pixels */
    if (seg < 1) seg = 1;
    if (seg > MOST) seg = MOST;
    for (int i = 0; i < ntstar + TRAILS; i++) {
        int mine = i >= ntstar;
        V3 d0 = mine ? tr[i - ntstar].d : tstar[i].d;
        float m = mine ? tr[i - ntstar].m : 0.72f, b = a * 1.25f * (mine ? own * (m > 0.86f ? 1.0f : m > 0.45f ? 0.62f : 0.36f) : 0.95f);
        if (mine && i - ntstar < ROUND) b *= round_;
        Rgb c = mine ? (m > 0.86f ? (Rgb){1, 1, 1} : m > 0.45f ? (Rgb){0.62f, 0.68f, 1.0f} : (Rgb){0.45f, 0.45f, 0.80f}) : tstar[i].c;
        if (b <= 0.01f) continue;
        float X[MOST + 1], Y[MOST + 1];
        int good = 1;
        for (int j = 0; j <= seg && good; j++) {
            V3 d = spin(d0, pole, back + arc * (float)j / (float)seg);
            float z = dot(d, C.f);
            if (z < 0.25f) { good = 0; break; }
            X[j] = C.cx + dot(d, C.r) * C.foc / z; Y[j] = C.cy - dot(d, C.u) * C.foc / z;
        }
        if (!good || X[0] < -60 || Y[0] < -60 || X[0] > (float)C.w + 60 || Y[0] > (float)C.h + 60) continue;
        float w = px * (0.62f + 0.22f * (m > 0.86f));
        float l = 0.0f;
        for (int j = 1; j <= seg; j++) l += sqrtf((X[j] - X[j - 1]) * (X[j] - X[j - 1]) + (Y[j] - Y[j - 1]) * (Y[j] - Y[j - 1]));
        for (int j = 0; j <= seg; j++) {
            int j0 = j ? j - 1 : 0, j1 = j < seg ? j + 1 : seg;
            float dx = X[j1] - X[j0], dy = Y[j1] - Y[j0], dl = sqrtf(dx * dx + dy * dy);
            if (dl < 1e-3f) { dx = 1; dy = 0; dl = 1; }
            dx /= dl; dy /= dl;
            float ex = j == 0 ? -w : j == seg ? w : 0.0f, f = l > 2.0f * w ? 1.0f - 0.80f * (float)j / (float)seg : 1.0f;
            for (int e = 0; e < 2; e++) {
                SDL_Vertex *q = &v[n++];
                q->position.x = X[j] + dx * ex + (e ? -dy : dy) * w;
                q->position.y = Y[j] + dy * ex + (e ? dx : -dx) * w;
                q->tex_coord.x = j == 0 ? 0.25f : j == seg ? 0.75f : 0.5f;
                q->tex_coord.y = e ? 0.75f : 0.25f;
                q->color = (SDL_FColor){c.r, c.g, c.b, c01(b * f)};
            }
            if (j) { int p = n - 4; id[k++] = p; id[k++] = p + 1; id[k++] = p + 3; id[k++] = p; id[k++] = p + 3; id[k++] = p + 2; }
        }
    }
    SDL_SetTextureBlendMode(t_glow, SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(t_glow, 1, 1, 1);
    SDL_SetTextureAlphaModFloat(t_glow, 1);
    if (k) SDL_RenderGeometry(R, t_glow, v, n, id, k);
}

/* ------------------------------------------------------------------ the film's shots */
#define F_AGES  24.025f                          /* the ruins, the ages going over them */
#define F_LIFT  30.300f                          /* ... and up, off the world */
#define F_TITLE 34.311f                          /* the title */
#define F_DARK  45.861f
#define F_SLIDE 46.255f                          /* (the first of the cards after it is on its way in) */
#define F_CARDS 46.311f

/* From the ruins to where the title was taken: straight up over the world they stand on, its edge always a little
 * under the middle; it comes to lean as the title's does. */
static V3 lift_pole;
static float lift_alt;
static void lift(float t) {
    static const float LOW_ = 0.22f;
    float u = c01((t - F_LIFT) / (F_TITLE - F_LIFT)), top = BIG_R / sinf(BIG_HALF) - BIG_R;
    float s = u < 1.0f ? ss5(powf(u, 0.92f)) : 1.0f;
    float a = LOW_ * expf(logf(top / LOW_) * s), beta = 14.0f * PI / 180.0f * (1.0f - s);
    V3 up = mul(big_c, -1.0f), ahead = unit(sub(v3(0, 0, 1), mul(up, up.z)));
    V3 n = add(mul(up, cosf(beta)), mul(ahead, -sinf(beta))), h = add(mul(ahead, cosf(beta)), mul(up, sinf(beta)));
    float rest = acosf(dot(v3(0, 0, 1), big_c)) - BIG_HALF, first = atanf(59.0f / 270.0f / 1.18f);   /* the edge that far under the middle: there, and at the ruins */
    float nadir = asinf(BIG_R / (BIG_R + a)) + mix(first, rest, ss(0.1f, 1.0f, s));
    V3 f = add(mul(n, -cosf(nadir)), mul(h, sinf(nadir))), u0 = unit(sub(n, mul(f, dot(n, f)))), r0 = cross(u0, f);
    float lean = atan2f(-up.x, up.y) * ss(0.25f, 1.0f, s);   /* (the title's: its up is not the world's) */
    C.p = add(big_o, mul(n, BIG_R + a));
    face(f, add(mul(u0, cosf(lean)), mul(r0, sinf(lean))));
    lift_alt = a;
}

static float ages_at(float t) { t -= F_AGES; return t < 6.4f ? t * 3.3f / 6.4f : 3.3f + (t - 6.4f) * 2.5f / (F_TITLE - F_AGES - 6.4f); }   /* (the film's own clock in it) */
static Rgb dusk(float v) {
    static const Rgb P[7] = {{0, 0, .024f}, {.024f, .024f, .141f}, {.071f, .094f, .282f}, {.188f, .188f, .427f}, {.427f, .282f, .498f}, {.714f, .427f, .498f}, {1, .714f, .522f}};
    v = c01(v) * 5.999f;
    int i = (int)v;
    float f = v - (float)i;
    return (Rgb){mix(P[i].r, P[i + 1].r, f), mix(P[i].g, P[i + 1].g, f), mix(P[i].b, P[i + 1].b, f)};
}
/* the light low in the sky, over the world's edge */
static void low_light(float lum, float a, float high) {
    enum { GX = 40, GY = 14 };
    static SDL_Vertex v[(GX + 1) * (GY + 1)];
    static int id[GX * GY * 6];
    if (a <= 0.0f) return;
    int n = 0, k = 0;
    V3 up = unit(sub(C.p, big_o));
    float edge = asinf(BIG_R / (BIG_R + lift_alt)) - PI * 0.5f;
    for (int j = 0; j <= GY; j++)
        for (int i = 0; i <= GX; i++) {
            float x = (float)C.w * (float)i / GX, y = (float)C.h * (float)j / GY;
            V3 d = unit(add(C.f, add(mul(C.r, (x - C.cx) / C.foc), mul(C.u, (C.cy - y) / C.foc))));
            float e = asinf(dot(d, up)) - edge, g = powf(c01(1.0f - e / high), 1.5f) * 0.55f * (0.5f + lum);
            Rgb c = dusk(g);
            v[n].position.x = x; v[n].position.y = y;
            v[n].color = (SDL_FColor){c.r, c.g, c.b, a * c01(g * 6.0f)};
            n++;
        }
    for (int j = 0; j < GY; j++)
        for (int i = 0; i < GX; i++) {
            int p = j * (GX + 1) + i, q = p + GX + 1;
            id[k++] = p; id[k++] = q; id[k++] = q + 1; id[k++] = p; id[k++] = q + 1; id[k++] = p + 1;
        }
    look_mode(SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(R, NULL, v, n, id, k);
}

static void even(SDL_Texture *t, const SDL_FRect *to) {   /* (what is clear in it: 0, 0, 0, 0) */
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    SDL_RenderTexture(R, t, NULL, to);
}

static void white(float a) {
    if (a <= 0.0f) return;
    look_mode(SDL_BLENDMODE_ADD);
    SDL_SetRenderDrawColorFloat(R, 1, 1, 1, c01(a));
    SDL_RenderFillRect(R, NULL);
}

static void ages_shot(float t, SDL_Texture *film) {
    float a = ages_at(t), day = fminf(a, 3.3f) * 6.5f / 3.3f, ph = day - floorf(day), lum = a < 3.3f ? fmaxf(0.0f, sinf(ph * 2.0f * PI)) : 0.0f;
    float arc = 0.5f * ss(0.0f, 0.7f, a) * (1.0f - ss(2.9f, 4.1f, a)) + 0.004f;
    /* how far they have still to go round, to be where the title has them */
    float left = 0.0f;
    for (float q = t; q < F_TITLE; q += 0.02f) left += 0.387f * (1.0f - ss(29.6f, 32.6f, q)) * 0.02f;
    lift(t);
    float rise = ss(F_LIFT + 0.5f, F_LIFT + 2.6f, t);
    low_light(0.0f, 0.0f, 1.0f);
    title_sky(rise * 0.999f);
    float S = C.foc / TF;
    trails(lift_pole, -left, arc, 1.0f - 0.75f * lum, 1.0f - ss(F_TITLE - 1.6f, F_TITLE - 0.1f, t), 1.0f - ss(F_LIFT + 0.8f, F_LIFT + 2.0f, t));
    low_light(lum, 1.0f - ss(0.6f, 6.0f, lift_alt), 0.62f / (1.0f + lift_alt * 0.5f));
    if (a < 3.3f && ph < 0.5f) {                 /* the day's sun, over */
        float w = PI * ph * 2.0f, k = (float)C.h / 270.0f, x = C.cx + (-220.0f * cosf(w)) * k, y = C.cy + (150.0f - 120.0f * sinf(w) + 34.0f - 135.0f) * k;
        spot(x, y, 60.0f * k, (Rgb){0.85f, 0.45f, 0.35f}, 0.55f);
        spot(x, y, 26.0f * k, (Rgb){1.0f, 0.75f, 0.5f}, 0.9f);
        spot(x, y, 14.0f * k, (Rgb){1, 1, 0.95f}, 1.0f);
        spot(x, y, 11.0f * k, (Rgb){1, 1, 0.95f}, 1.0f);
    }
    if (t > F_LIFT) { title_world(0, 1.0f); title_world(1, 1.0f); }
    (void)S;
    if (film) {                                  /* the ground they stand on, left below */
        float k = (float)C.h / 270.0f, down = atanf(fmaxf(0.0f, lift_alt - 0.22f) / 1.1f);
        SDL_FRect d = {C.cx - 240.0f * k, (float)C.h * 0.5f - 135.0f * k + C.foc * tanf(fminf(down, 1.4f)), 480.0f * k, 270.0f * k};
        if (d.y < (float)C.h) even(film, &d);
    }
    black(1.0f - ss(0.0f, 0.5f, t - F_AGES));
}

static void bars(float k) {                      /* the film's bands above and below: how much of them */
    if (k <= 0.0f) return;
    float h = (float)C.h * 34.0f / 270.0f * k;
    look_mode(SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(R, 0, 0, 0, 255);
    SDL_FRect a = {0, 0, (float)C.w, h}, b = {0, (float)C.h - h, (float)C.w, h};
    SDL_RenderFillRect(R, &a); SDL_RenderFillRect(R, &b);
}

static void title_shot(float t) {
    float S = C.foc / TF, on = t - F_TITLE;
    SDL_FRect d = {C.cx - TITLE_W * 0.5f * S, C.cy - TITLE_H * 0.5f * S, TITLE_W * S, TITLE_H * S};
    lift(F_TITLE);
    title_sky(1.0f);
    trails(lift_pole, 0.0f, 0.004f, 1.0f, 0.0f, 0.0f);
    title_world(0, 1.0f);
    title_world(1, 1.0f);
    even(t_title, &d);
    even(t_logo, &d);
    float li = c01(on / 0.45f);
    if (li < 1.0f) {                             /* it comes out of the light */
        SDL_SetTextureBlendMode(t_logo, SDL_BLENDMODE_ADD_PREMULTIPLIED);
        SDL_SetTextureColorModFloat(t_logo, 1.0f - li, 1.0f - li, 1.0f - li);
        for (int i = 0; i < 2; i++) SDL_RenderTexture(R, t_logo, NULL, &d);
        SDL_SetTextureColorModFloat(t_logo, 1.0f, 1.0f, 1.0f);
    }
    white(0.80f * (1.0f - ss(0.0f, 0.5f, on)));
    black(ss(F_DARK, F_SLIDE - 0.01f, t));
}

/* ================================================================== the film's other places */
#define F_SEAL   10.311f                         /* the vanquished sent up into the sky, and the seal closed on them */
#define F_WORLDS 17.168f                         /* four bells, four torches */
#define F_ALGO   48.025f                         /* the system; on to its first world */
#define F_DAY    53.168f                         /* ... down through its clouds */
#define F_PARMA  73.739f                         /* its end */
#define F_BURST  75.453f
#define F_BELT   78.882f                         /* what was left of it */
#define F_LAST   85.739f                         /* the lights going out */
#define F_FIRE   91.100f                         /* ... down to a fire */
#define F_SANDS  94.311f
#define F_DAWN   97.739f
#define F_GATE  111.454f                         /* the town at night, the seal over it */
#define F_STIR  116.596f

/* ------------------------------------------------------------------ a way through places: when, where, looking at what, leaning */
typedef float WKey[8];
#define WAY_MOST 16
typedef struct { const WKey *k; int n; float bend[8][WAY_MOST]; } Way;
static void way_bends(Way *w, const WKey *k, int n) {
    w->k = k; w->n = n;
    for (int c = 1; c < 8; c++) {
        float u[WAY_MOST], *m = w->bend[c];
        m[0] = u[0] = 0.0f;
        for (int i = 1; i < n - 1; i++) {
            float h0 = k[i][0] - k[i - 1][0], h1 = k[i + 1][0] - k[i][0], g = h0 / (h0 + h1), p = g * m[i - 1] + 2.0f;
            m[i] = (g - 1.0f) / p;
            u[i] = (6.0f * ((k[i + 1][c] - k[i][c]) / h1 - (k[i][c] - k[i - 1][c]) / h0) / (h0 + h1) - g * u[i - 1]) / p;
        }
        m[n - 1] = 0.0f;
        for (int i = n - 2; i >= 0; i--) m[i] = m[i] * m[i + 1] + u[i];
    }
}
static float way_key(const Way *w, int c, float t) {
    int i = 0;
    while (i < w->n - 2 && t >= w->k[i + 1][0]) i++;
    float h = w->k[i + 1][0] - w->k[i][0], b = c01((t - w->k[i][0]) / h), a = 1.0f - b;
    return a * w->k[i][c] + b * w->k[i + 1][c] + ((a * a * a - a) * w->bend[c][i] + (b * b * b - b) * w->bend[c][i + 1]) * h * h / 6.0f;
}
static void look_at(V3 p, V3 at, float lean) {
    V3 f = unit(sub(at, p)), r = unit(cross(v3(0, 1, 0), f)), u = cross(f, r);
    C.p = p;
    lean *= PI / 180.0f;
    face(f, add(mul(u, cosf(lean)), mul(r, sinf(lean))));
}
static void go(const Way *w, float t) {
    look_at(v3(way_key(w, 1, t), way_key(w, 2, t), way_key(w, 3, t)), v3(way_key(w, 4, t), way_key(w, 5, t), way_key(w, 6, t)), way_key(w, 7, t));
}
static float S_(void) { return C.foc / TF; }     /* one of the title's pixels, on this screen */

/* ------------------------------------------------------------------ pictures in the game's colours: eight steps of each, by grains */
static uint32_t nine(float r, float g, float b, int x, int y) {   /* 0..1 each */
    float d = ((float)BAYER[y & 3][x & 3] + 0.5f) / 16.0f - 0.5f;
    int R_ = (int)floorf(c01(r) * 7.0f + 0.5f + d * 0.9f), G_ = (int)floorf(c01(g) * 7.0f + 0.5f + d * 0.9f), B_ = (int)floorf(c01(b) * 7.0f + 0.5f + d * 0.9f);
    R_ = R_ < 0 ? 0 : R_ > 7 ? 7 : R_; G_ = G_ < 0 ? 0 : G_ > 7 ? 7 : G_; B_ = B_ < 0 ? 0 : B_ > 7 ? 7 : B_;
    return rgb8((unsigned)R_ * 255 / 7, (unsigned)G_ * 255 / 7, (unsigned)B_ * 255 / 7);
}
static uint32_t step(const uint32_t *c, int n, float v, int x, int y) {   /* one of n colours, v 0..1 */
    int i = (int)floorf(v * (float)n + (((float)BAYER[y & 3][x & 3] + 0.5f) / 16.0f - 0.5f) * 0.95f);
    return c[i < 0 ? 0 : i > n - 1 ? n - 1 : i];
}
static SDL_Texture *t_pix[2][4], *t_parma[3], *t_pcloud[3], *t_neb, *t_crack[3], *t_rock, *t_live[4], *t_fpx[2][2], *t_pp[3][3];
static SDL_Texture *up_near(const uint32_t *px, int w, int h);

static int parma_make(TourPic *d, TourPic *c, int n) {
    static const uint32_t SEA[4] = {0xFF00246Du, 0xFF004891u, 0xFF246DB6u, 0xFF4891B6u}, LAND[5] = {0xFF244824u, 0xFF246D24u, 0xFF489148u, 0xFF91B66Du, 0xFFB6B691u};
    if (!pic(d, n, n) || !pic(c, n, n)) return 0;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float u = ((float)x + 0.5f) / (float)n, v = ((float)y + 0.5f) / (float)n;
            float wx = fbm(u * 6.0f, v * 6.0f, 6, 3, 801), wy = fbm(u * 6.0f + 2.7f, v * 6.0f + 1.3f, 6, 3, 802);
            float h = fbm(u * 6.0f + 0.7f * wx, v * 6.0f + 0.7f * wy, 6, 7, 811), m = fbm(u * 12.0f, v * 12.0f, 12, 5, 821);
            d->px[y * n + x] = h > 0.03f ? step(LAND, 5, 0.14f + 1.5f * (h - 0.03f) + 0.62f * m + 0.18f, x, y) : step(SEA, 4, 0.92f + 2.6f * (h - 0.03f) + 0.2f * m, x, y);
            float cx = fbm(u * 5.0f + 1.6f * wy, v * 5.0f + 0.9f * wx, 5, 6, 831), e = fbm(u * 10.0f + 2.0f * wx, v * 30.0f, 10, 2, 841);
            float a = ss(0.02f, 0.34f, cx + 0.10f * e), th = ((float)BAYER[y & 3][x & 3] + 0.5f) / 16.0f;
            c->px[y * n + x] = a <= th ? 0x00FFFFFFu : a > 0.72f + 0.25f * (th - 0.5f) ? 0xFFFFFFFFu : 0xFFB6DAFFu;
        }
    return 1;
}
static int crack_make(TourPic *d, int n, float wide) {
    if (!pic(d, n, n)) return 0;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float u = ((float)x + 0.5f) / (float)n, v = ((float)y + 0.5f) / (float)n;
            float wx = fbm(u * 9.0f, v * 9.0f, 9, 4, 861), wy = fbm(u * 9.0f + 4.7f, v * 9.0f + 1.9f, 9, 4, 862);
            float w = fabsf(fbm(u * 7.0f + 0.5f * wx, v * 7.0f + 0.5f * wy, 7, 3, 871)), k = fabsf(fbm(u * 16.0f + 0.5f * wy, v * 16.0f + 0.5f * wx, 16, 2, 877)) * 1.6f + 0.02f;
            w = fminf(w, k);
            d->px[y * n + x] = w < wide * 0.35f ? 0xFFFFFFDAu : w < wide * 0.7f ? 0xFFFFB648u : w < wide ? 0xFFDA4800u : 0x00DA4800u;
        }
    return 1;
}
static int neb_make(TourPic *d) {                /* a sky like the title's, all round: its blues, and a violet here and there */
    static const uint32_t BLUE[4] = {0xFF000000u, 0xFF000024u, 0xFF00006Du, 0xFF242491u}, VIOLET[4] = {0xFF000000u, 0xFF120024u, 0xFF2A0052u, 0xFF552A7Fu};
    const int w = 1664, h = 832;                 /* (its pixels: the title's) */
    const V3 band_ = unit(v3(0.52f, 0.80f, 0.30f));   /* (the flight's) */
    if (!pic(d, w, h)) return 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float az = ((float)x + 0.5f) / (float)w * 2.0f * PI, el = PI * (0.5f - ((float)y + 0.5f) / (float)h);
            V3 n = v3(cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az));
            float q = fbm3(mul(n, 1.7f), 3, 5), off = dot(n, band_) + 0.30f * q;
            float band = expf(-off * off / 0.150f), k = 0.0f;
            if (band > 0.02f) {
                float f = 0.5f + 0.90f * fbm3(add(mul(n, 3.1f), v3(q, q, 0)), 5, 91), lane = ss(0.46f, 0.70f, 0.5f + 0.9f * fbm3(add(mul(n, 4.3f), v3(0, 2.0f * q, 0)), 4, 173)) * expf(-off * off / 0.05f);
                f = 0.72f * c01(f) + 0.55f * fbm3(add(mul(n, 9.0f), v3(0, 0, 3.0f * q)), 3, 97);
                k = band * c01(f) * (1.0f - 0.80f * lane) * 0.98f;
            }
            k += 0.15f * c01(0.40f + 1.3f * q);
            float tint = 0.5f + 1.2f * fbm3(mul(n, 1.5f), 2, 211);
            d->px[y * w + x] = step((float)(hash2(x, y, 7) & 255) / 256.0f < ss(0.38f, 0.66f, tint) ? VIOLET : BLUE, 4, k, x, y);
        }
    return 1;
}
static int rock_make(TourPic *d) {
    const int n = 128;
    if (!pic(d, n, n)) return 0;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float v = 0.72f + 0.80f * fbm((float)x / 16.0f, (float)y / 16.0f, 8, 5, 901) - 0.30f * ss(0.20f, 0.42f, fbm((float)x / 8.0f, (float)y / 8.0f, 16, 2, 907));
            v = floorf(c01(v) * 5.0f + (((float)BAYER[y & 3][x & 3] + 0.5f) / 16.0f - 0.5f) * 0.9f + 0.5f) / 5.0f;
            d->px[y * n + x] = argb(v, v * 0.98f, v * 0.96f, 1.0f);
        }
    return 1;
}

/* the sky all round, from its picture; az, el (degrees): which of it is where straight ahead (v3(0, 0, 1)) lies */
static V3 swung(V3 v, float az, float el) {
    float ce = cosf(el), se = sinf(el), ca = cosf(az), sa = sinf(az);
    v = v3(v.x, v.y * ce + v.z * se, v.z * ce - v.y * se);
    return v3(v.x * ca + v.z * sa, v.y, v.z * ca - v.x * sa);
}
static void dome(float a, float az, float el) {
    SDL_Texture *was = t_sky;
    V3 r = C.r, u = C.u, f = C.f;
    if (a <= 0.0f || !t_neb) return;
    az *= PI / 180.0f; el *= PI / 180.0f;
    C.r = swung(r, az, el); C.u = swung(u, az, el); C.f = swung(f, az, el);
    t_sky = t_neb;
    heavens(a);
    t_sky = was;
    C.r = r; C.u = u; C.f = f;
}

/* ------------------------------------------------------------------ worlds, in pixels that stay about the title's size */
typedef struct {
    V3 o; float r; V3 sun, up; float turned;     /* where, how large, where its light is, the spot its picture is laid on from */
    SDL_Texture *const *map; int levels, w, h, fold; float k, sx, sy;   /* its picture: sizes of it, the largest's; its pixels a radian; the spot there */
    SDL_Texture *const *cloud; int cn; float ck, cx, cy, ca;
    Rgb air, haze, night; float day, burn;       /* how much of its light there is; how much of it glows */
} Globe;
static float gq[MAXV], glit[MAXV];
static SDL_FColor gc[MAXV];
static Laid globe_laid(const Globe *g) {
    Laid l = {unit(g->up), {0, 0, 0}, {0, 0, 0}, g->sx, g->sy, g->k, g->w, g->h, g->fold};
    V3 n = unit(sub(fabsf(l.up.y) < 0.98f ? v3(0, 1, 0) : v3(0, 0, 1), mul(l.up, fabsf(l.up.y) < 0.98f ? l.up.y : l.up.z)));
    l.north = spin(n, l.up, g->turned * PI / 180.0f);
    l.east = cross(l.north, mul(l.up, -1.0f));
    return l;
}
static void globe_sizes(int n, float r, float k) {   /* which size of a picture has pixels of the title's */
    for (int i = 0; i < n; i++) gq[i] = -log2f(C.foc * r / k / fmaxf(pt[i].z, NEAR) * sqrtf(fmaxf(pt[i].mu, 0.10f)) / S_());
}
static void globe(const Globe *g) {
    static float how[NS * 2];
    int n = cap_make(g->o, g->r);
    if (!n) return;
    V3 sun = unit(g->sun);
    Laid l = globe_laid(g);
    for (int i = 0; i < n; i++) {
        float s = dot(pt[i].n, sun);
        glit[i] = ss(-0.10f, 0.55f, s) * (0.84f + 0.16f * c01(s)) * g->day;
        gc[i] = (SDL_FColor){fminf(1.0f, g->night.r + glit[i]), fminf(1.0f, g->night.g + glit[i] * 0.99f), fminf(1.0f, g->night.b + glit[i] * 0.97f), 1.0f};
    }
    globe_sizes(n, g->r, g->k);
    laid_draw(&l, g->map, g->levels, n, gq, gc, SDL_BLENDMODE_BLEND);
    if (g->cloud && g->ca > 0.0f) {
        Laid c = l;
        c.k = g->ck; c.w = c.h = 1024; c.fold = 0; c.sx = g->cx; c.sy = g->cy;
        globe_sizes(n, g->r, g->ck);
        for (int i = 0; i < n; i++) gc[i].a = g->ca * ss(0.0f, 0.22f, pt[i].mu);
        laid_draw(&c, g->cloud, g->cn, n, gq, gc, SDL_BLENDMODE_BLEND);
    }
    for (int i = 0; i < n; i++) {
        float e = powf(1.0f - pt[i].mu, 2.8f);
        vx[i].color = (SDL_FColor){g->haze.r, g->haze.g, g->haze.b, c01(0.75f * e * (0.03f + 0.97f * glit[i])) * pt[i].edge};
    }
    draw(NULL, SDL_BLENDMODE_BLEND, n);
    for (int j = 0; j < NS * 2; j++) {
        float th = 2.0f * PI * (float)j / (NS * 2);
        V3 at = add(mul(cap.a, cosf(cap.most)), mul(add(mul(cap.b, cosf(th)), mul(cap.c, sinf(th))), sinf(cap.most)));
        how[j] = (0.05f + 0.95f * ss(-0.30f, 0.45f, dot(at, sun))) * (0.15f + 0.85f * g->day);
    }
    skirt(0.985f, 1.035f, 1.4f, g->haze, how, 0.55f, SDL_BLENDMODE_BLEND);
    skirt(0.985f, 1.120f, 2.3f, g->air, how, 0.55f, SDL_BLENDMODE_ADD);
}
static Globe g_parma(V3 o, float r, V3 sun, float t) {
    return (Globe){o, r, sun, {-0.30f, 0.25f, -0.92f}, -12.0f, t_parma, 3, 1024, 1024, 0, 163.0f, 330.0f + t * 3.0f, 420.0f, t_pcloud, 3, 150.0f, 90.0f + t * 6.0f, 210.0f + t, 0.95f,
                   {0.36f, 0.66f, 1.0f}, {0.72f, 0.90f, 1.0f}, {0.015f, 0.025f, 0.055f}, 1.0f, 0.0f};
}
static Globe g_motavia(V3 o, float r, V3 sun, float t) {
    return (Globe){o, r, sun, {-0.40f, 0.20f, -0.89f}, 34.0f, t_pix[0], 4, 1024, 1024, 0, 1024.0f / PI, 576.0f * 0.25f + 500.0f + t * 2.0f, 960.0f * 0.25f + 300.0f, NULL, 0, 0, 0, 0, 0,
                   {1.0f, 0.70f, 0.42f}, {0.96f, 0.86f, 0.72f}, {0.02f, 0.02f, 0.045f}, 1.0f, 0.0f};
}
static Globe g_dezolis(V3 o, float r, V3 sun, float t) {
    return (Globe){o, r, sun, {-0.45f, 0.42f, -0.79f}, -20.0f, t_pix[1], 4, 1024, 512, 1, 512.0f / PI, 475.0f + t * 2.0f, 245.0f, NULL, 0, 0, 0, 0, 0,
                   {0.46f, 0.80f, 1.0f}, {0.80f, 0.94f, 1.0f}, {0.015f, 0.03f, 0.06f}, 1.0f, 0.0f};
}

/* ------------------------------------------------------------------ flat things out there: gathered, then drawn at once */
#define FLAT_V 60000
static SDL_Vertex fv[FLAT_V];
static int fi[FLAT_V * 3], fn_, fk;
static void flat_draw(SDL_Texture *t, SDL_BlendMode m) {
    if (fk) {
        if (t) SDL_SetTextureBlendMode(t, m);
        look_mode(m);
        SDL_RenderGeometry(R, t, fv, fn_, fi, fk);
    }
    fn_ = fk = 0;
}
/* a line through places, w of the screen's pixels to each side, soft at its sides; a: how strong at each */
static void line3(const V3 *p, const float *a, int n, float w, Rgb c) {
    if (n < 2 || fn_ + n * 4 > FLAT_V) return;
    static float X[260], Y[260];
    static int ok[260];
    float z;
    for (int i = 0; i < n; i++) ok[i] = project(p[i], &X[i], &Y[i], &z) && z > 0.5f;
    int base = fn_;
    for (int i = 0; i < n; i++) {
        int i0 = i ? i - 1 : 0, i1 = i < n - 1 ? i + 1 : i;
        if (!ok[i0]) i0 = i;
        if (!ok[i1]) i1 = i;
        float dx = X[i1] - X[i0], dy = Y[i1] - Y[i0], l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-4f) { dx = 1; dy = 0; l = 1; }
        dx /= l; dy /= l;
        const float off[4] = {-w - 0.8f, -w + 0.2f, w - 0.2f, w + 0.8f};
        for (int e = 0; e < 4; e++) {
            SDL_Vertex *v = &fv[fn_++];
            v->position.x = X[i] - dy * off[e]; v->position.y = Y[i] + dx * off[e];
            v->tex_coord.x = v->tex_coord.y = 0;
            v->color = (SDL_FColor){c.r, c.g, c.b, e == 0 || e == 3 ? 0.0f : c01(a[i])};
        }
        if (i && ok[i] && ok[i - 1])
            for (int e = 0; e < 3; e++) {
                int q = base + (i - 1) * 4 + e, s = q + 4;
                fi[fk++] = q; fi[fk++] = s; fi[fk++] = s + 1; fi[fk++] = q; fi[fk++] = s + 1; fi[fk++] = q + 1;
            }
    }
}
/* a round of it: about o, in the plane of X and Y; before: that half of it on our side of o (1), the other (-1), all (0) */
static void round_line(V3 o, V3 X, V3 Y, float r, float a0, float a1, float w, Rgb c, float a, int before) {
    static V3 p[200];
    static float al[200];
    int n = (int)(fabsf(a1 - a0) / (2.0f * PI) * 150.0f) + 3;
    if (n > 200) n = 200;
    float far = len(sub(o, C.p));
    for (int i = 0; i < n; i++) {
        float th = a0 + (a1 - a0) * (float)i / (float)(n - 1);
        p[i] = add(o, add(mul(X, r * cosf(th)), mul(Y, r * sinf(th))));
        float d = far - len(sub(p[i], C.p));     /* > 0: nearer than its middle */
        al[i] = a * (before == 0 ? 1.0f : ss(-0.02f, 0.02f, (before > 0 ? d : -d) / r));
    }
    line3(p, al, n, w, c);
}
static void dotted(V3 o, V3 X, V3 Y, float r, float dash, float gap, float shift, float w, Rgb c, float a, int before) {
    float one = (dash + gap) / r;
    int n = (int)(2.0f * PI / one);
    one = 2.0f * PI / (float)n;
    for (int i = 0; i < n; i++) {
        float s = one * (float)i + shift, m = s + one * 0.5f * dash / (dash + gap);
        V3 q = sub(add(o, add(mul(X, r * cosf(m)), mul(Y, r * sinf(m)))), C.p);
        if (dot(q, C.f) < 1.0f) continue;
        float nearer = len(sub(o, C.p)) - len(q);
        if (before && (nearer > 0) != (before > 0)) continue;
        round_line(o, X, Y, r, s, s + one * dash / (dash + gap), w, c, a, 0);
    }
}
/* a band lying in the plane of X and Y, from r0 to r1, a0 to a1 */
static void band(V3 o, V3 X, V3 Y, float r0, float r1, float a0, float a1, Rgb c, float a) {
    int seg = (int)ceilf(fabsf(a1 - a0) / (2.0f * PI) * 150.0f), base = fn_;
    if (seg < 1) seg = 1;
    if (seg > 200) seg = 200;
    if (fn_ + (seg + 1) * 4 > FLAT_V) return;
    static int ok[201];
    for (int i = 0; i <= seg; i++) {
        float th = a0 + (a1 - a0) * (float)i / (float)seg, z;
        V3 d = add(mul(X, cosf(th)), mul(Y, sinf(th)));
        float zz = fmaxf(0.5f, dot(sub(add(o, mul(d, r0)), C.p), C.f)), soft = 0.9f * zz / C.foc, half = fmaxf((r1 - r0) * 0.5f, 0.35f * S_() * zz / C.foc), mid = (r0 + r1) * 0.5f;
        const float off[4] = {-half - soft, -half, half, half + soft};
        ok[i] = 1;
        for (int e = 0; e < 4; e++) {
            SDL_Vertex *v = &fv[fn_++];
            ok[i] &= project(add(o, mul(d, mid + off[e])), &v->position.x, &v->position.y, &z) && z > 0.3f;
            v->tex_coord.x = v->tex_coord.y = 0;
            v->color = (SDL_FColor){c.r, c.g, c.b, e == 0 || e == 3 ? 0.0f : c01(a)};
        }
        if (i && ok[i] && ok[i - 1])
            for (int e = 0; e < 3; e++) {
                int q = base + (i - 1) * 4 + e, s = q + 4;
                fi[fk++] = q; fi[fk++] = s; fi[fk++] = s + 1; fi[fk++] = q; fi[fk++] = s + 1; fi[fk++] = q + 1;
            }
    }
}
/* the seal: what keeps the dark shut in. u: its clock; drawn: how much of it there is yet; mark: its four lights */
static void seal(V3 o, V3 X, V3 Y, float r, float u, float drawn, float a, const float *mark) {
    static const Rgb PALE = {1.0f, 0.855f, 0.57f}, GOLD = {0.855f, 0.57f, 0.28f};
    float s0 = u * 0.5f, s1 = -u * 0.7f, all = 2.0f * PI * c01(drawn);
    if (a <= 0.0f || drawn <= 0.0f) return;
    band(o, X, Y, r * 0.980f, r * 1.0f, s0, s0 + all, PALE, a);
    band(o, X, Y, r * 0.852f, r * 0.866f, s1, s1 + all, GOLD, a);
    band(o, X, Y, r * 0.512f, r * 0.530f, s1, s1 + all, GOLD, a);
    for (int i = 0; i < 24; i++) {
        float th = (float)i * 2.0f * PI / 24.0f;
        if (th < all) band(o, X, Y, r * 0.888f, r * 0.965f, s0 + th, s0 + th + 0.075f, PALE, a * 0.95f);
    }
    flat_draw(NULL, SDL_BLENDMODE_BLEND);
    for (int k = 0; k < 4; k++) {
        float p = (float)k * PI * 0.5f - u * 0.35f, x, y, z, m = mark[k];
        if (!project(add(o, add(mul(X, cosf(p) * r * 0.70f), mul(Y, sinf(p) * r * 0.70f))), &x, &y, &z)) continue;
        float w = r * C.foc / z;
        spot(x, y, w * 0.20f, (Rgb){1.0f, 0.70f, 0.40f}, 0.55f * m * a);
        spot(x, y, w * 0.055f, (Rgb){1.0f, 0.97f, 0.90f}, 1.0f * m * a);
        spot(x, y, w * 0.040f, (Rgb){0.40f, 0.16f, 0.22f}, 0.6f * (1.0f - m) * a);
    }
}

/* a torch: a small flame, wherever it stands; r its glow's size out there */
static void torch(V3 at, float r, float lit, float u, float salt) {
    float x, y, z;
    if (lit <= 0.0f || !project(at, &x, &y, &z) || z < 1.0f) return;
    float w = fmaxf(r * C.foc / z, 2.2f * S_()), f = 1.0f + 0.10f * sinf(u * 23.0f + salt * 2.1f) + 0.06f * sinf(u * 37.0f + salt), l = ss(0.0f, 1.0f, lit);
    spot(x, y, w * 2.6f * f, (Rgb){1.0f, 0.42f, 0.12f}, 0.34f * l);
    spot(x, y, w * 1.05f * f, (Rgb){1.0f, 0.58f, 0.20f}, 0.85f * l);
    SDL_SetTextureBlendMode(t_glow, SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(t_glow, 1.0f, 0.86f, 0.50f);
    SDL_SetTextureAlphaModFloat(t_glow, l);
    SDL_FRect d = {x - w * 0.30f + w * 0.05f * sinf(u * 17.0f + salt), y - w * 0.95f * f, w * 0.60f, w * 1.35f * f};
    SDL_RenderTexture(R, t_glow, NULL, &d);
    spot(x, y - w * 0.10f, w * 0.30f, (Rgb){1.0f, 0.98f, 0.86f}, l);
}

/* ------------------------------------------------------------------ the first picture: Algol, going from us to be the drawn sun */
/* a cloud, r of the screen's pixels: whichever of its sizes has pixels near the title's; upright always */
static void cloud(int which, float x, float y, float r, Rgb c, float a, SDL_BlendMode m) {
    if (a <= 0.0f || x + r < 0 || y + r < 0 || x - r > (float)C.w || y - r > (float)C.h) return;
    float n = 2.0f * r / (1.5f * S_());
    SDL_Texture *p = t_pp[which % 3][n > 90.0f ? 0 : n > 44.0f ? 1 : 2];
    SDL_SetTextureBlendMode(p, m);
    SDL_SetTextureColorModFloat(p, c.r, c.g, c.b);
    SDL_SetTextureAlphaModFloat(p, c01(a));
    SDL_FRect d = {x - r, y - r, r * 2.0f, r * 2.0f};
    SDL_RenderTextureRotated(R, p, NULL, &d, 0.0, NULL, (SDL_FlipMode)(which / 3 % 4));
}
/* the star, its fire in pixels (fine: 0 or 1) */
static void star_fire(float t, int fine) {
    SDL_Texture *was[2] = {t_fire[0], t_fire[1]};
    t_fire[0] = t_fpx[fine][0]; t_fire[1] = t_fpx[fine][1];
    algol(t);
    t_fire[0] = was[0]; t_fire[1] = was[1];
}
static void film_layer(SDL_Texture *film) {
    float k = (float)C.h / 270.0f;
    SDL_FRect d = {C.cx - 240.0f * k, (float)C.h * 0.5f - 135.0f * k, 480.0f * k, 270.0f * k};
    if (film) even(film, &d);
}
#define F_SUN 2.55f                              /* it is the drawn one from here on */
#define F_FLARE 1.739f                           /* on the song's second bar */
static void sun_shot(float t, SDL_Texture *film) {
    float k = 270.0f * 1.18f, S = (float)C.h / 270.0f, X = C.cx - 136.0f * S, Y = C.cy - 49.0f * S;   /* (the drawn one: 136 pixels left, 49 up) */
    if (t < F_FLARE) {
        float u = ss5(c01(t / (F_FLARE + 0.10f))), d = expf(mix(logf(84.0f), logf(700.0f), u));
        float yaw = atanf(136.0f / k) * u, pitch = atanf(49.0f / k) * u;
        V3 back = unit(v3(0.10f, 0.42f, -1.0f));
        C.p = mul(back, d);
        V3 f0 = mul(back, -1.0f), r0 = unit(cross(v3(0, 1, 0), f0)), u0 = cross(f0, r0);
        face(add(f0, add(mul(r0, tanf(yaw) + 0.26f * (1.0f - u)), mul(u0, -tanf(pitch) + 0.36f * (1.0f - u)))), u0);
        dome(0.85f, 200.0f, 24.0f); stars(0.8f);
        star_fire(t * 1.4f + 2.0f, 0);
        float x, y, z, fl = ss(F_FLARE - 0.62f, F_FLARE, t);
        if (fl > 0.0f && project(v3(0, 0, 0), &x, &y, &z)) {
            float r = SUN_R * C.foc / z;
            spot(x, y, r * (1.6f + 2.2f * fl), (Rgb){1.0f, 0.74f, 0.36f}, 0.9f * fl);
            spot(x, y, r * (1.0f + 1.6f * fl), (Rgb){1.0f, 0.96f, 0.86f}, fl);
        }
        black(1.0f - ss(0.0f, 0.55f, t));
        white(ss(F_FLARE - 0.07f, F_FLARE, t));
    } else {
        float a = 1.0f - ss(0.0f, 0.60f, t - F_FLARE);
        film_layer(film);
        spot(X, Y, (150.0f + 160.0f * (1.0f - a)) * S, (Rgb){1.0f, 0.80f, 0.46f}, a);
        spot(X, Y, 90.0f * S, (Rgb){1.0f, 0.97f, 0.90f}, a);
        white(1.0f - ss(0.0f, 0.36f, t - F_FLARE));
    }
}

/* ------------------------------------------------------------------ the seal closed over the vanquished (its ground and what goes up from it: the film's) */
static void seal_shot(float t, SDL_Texture *film) {
    float u = (t - F_SEAL) * 6.05f / (F_WORLDS - F_SEAL), up = ss(0.0f, 1.0f, (u - 1.4f) / 2.9f), close = ss(0.0f, 1.0f, (u - 4.2f) / 0.8f);
    float pitch = mix(3.0f, 19.0f, up) * PI / 180.0f;
    C.p = v3(0, 0, 0);
    face(v3(0, sinf(pitch), cosf(pitch)), v3(0, 1, 0));
    dome(0.25f + 0.60f * up, 214.0f, 12.0f); stars(0.45f + 0.5f * up);
    float el = 26.0f * PI / 180.0f, D = mix(150.0f, 106.0f, ss(2.0f, 5.0f, u));
    V3 o = v3(0, D * sinf(el), D * cosf(el));
    float a = ss(0.0f, 1.0f, (u - 2.5f) / 1.4f), m[4];
    for (int k = 0; k < 4; k++) m[k] = ss((float)(k + 1) / 5.0f - 0.05f, (float)(k + 1) / 5.0f + 0.05f, a);
    seal(o, v3(1, 0, 0), v3(0, 0, 1), 40.0f * (1.0f - 0.20f * close), u, a, 1.0f, m);
    film_layer(film);
    float f = expf(-(u - 4.95f) * 3.0f * (u - 4.95f) * 3.0f), x, y, z;
    if (f > 0.01f && project(o, &x, &y, &z)) {   /* it closes: a line of light from side to side */
        float w = 40.0f * C.foc / z;
        SDL_SetTextureBlendMode(t_glow, SDL_BLENDMODE_ADD);
        for (int i = 0; i < 3; i++) {
            static const float W_[3] = {4.6f, 2.0f, 5.5f}, H_[3] = {0.9f, 0.34f, 0.07f};
            static const Rgb C_[3] = {{0.9f, 0.48f, 0.20f}, {1.0f, 0.80f, 0.50f}, {1.0f, 0.95f, 0.85f}};
            SDL_SetTextureColorModFloat(t_glow, C_[i].r, C_[i].g, C_[i].b);
            SDL_SetTextureAlphaModFloat(t_glow, c01(f * (i == 0 ? 0.8f : 1.0f)));
            SDL_FRect d = {x - w * W_[i], y - w * H_[i], w * W_[i] * 2.0f, w * H_[i] * 2.0f};
            SDL_RenderTexture(R, t_glow, NULL, &d);
        }
    }
    if (u < 1.0f) {                              /* (out of the white the scene before went into) */
        look_mode(SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColorFloat(R, 1, 1, 1, 1.0f - ss(0.0f, 1.0f, u));
        SDL_RenderFillRect(R, NULL);
    }
    black(ss(0.0f, 1.0f, (u - 5.5f) / 0.55f));
}

/* ------------------------------------------------------------------ four bells, four torches */
static const float TOLL_[4] = {0.429f, 1.286f, 2.143f, 3.000f}, LIT_[4] = {3.429f, 3.857f, 4.286f, 4.714f};
static const V3 STANDS[4] = {{-44.0f, -11.0f, 104.0f}, {-2.0f, -7.0f, 160.0f}, {62.0f, -2.0f, 240.0f}, {172.0f, 10.0f, 350.0f}};   /* Parma, Motavia, Dezolis; and where nothing is to be seen */
static const float WIDE[3] = {20.0f, 17.0f, 16.0f};
static const WKey WORLDS_WAY[] = {
    {0.0f,   2.0f,  2.0f,  -4.0f,    4.0f, -2.0f, 150.0f,  0.0f},
    {2.0f,   3.0f,  2.0f,   3.0f,    8.0f, -2.0f, 156.0f, -0.5f},
    {3.9f,   5.0f,  2.2f,  12.0f,   16.0f, -1.6f, 168.0f, -1.5f},
    {4.9f,  26.0f,  3.6f,  56.0f,   74.0f,  1.0f, 236.0f, -4.0f},
    {5.8f,  84.0f,  6.0f, 170.0f,  150.0f,  8.0f, 330.0f, -5.0f},
    {6.9f, 146.0f,  8.4f, 286.0f,  172.0f, 10.6f, 350.0f,  0.0f}};
static Way w_worlds;
static void worlds_shot(float t) {
    static const Rgb PALE = {0.72f, 0.80f, 1.0f};
    float u = t - F_WORLDS;
    V3 sun = v3(-0.80f, 0.36f, -0.52f);
    go(&w_worlds, fmaxf(0.0f, u - 1.0f / 40.0f));
    V3 was = C.p;
    go(&w_worlds, u);
    dome(0.88f, 196.0f, 24.0f); stars(0.95f);
    float glint = u >= TOLL_[3] ? fmaxf(0.0f, 1.0f - (u - TOLL_[3]) / 1.5f) : 0.0f, joined = ss(0.0f, 1.0f, (u - LIT_[3] - 0.30f) / 0.9f);
    /* the way they all stand on, dotted */
    for (int i = 0; i < 132; i++) {
        float q = ((float)i + 0.5f * u) / 132.0f * 4.4f - 0.9f, q1 = fminf(q + 0.013f, 2.985f);
        if (q > 2.98f) continue;
        V3 p[2]; float a[2];
        for (int e = 0; e < 2; e++) {
            float v = e ? q1 : q; int k = v < 0.0f ? 0 : v > 2.0f ? 2 : (int)v;
            float f = v - (float)k;
            const V3 *A_ = &STANDS[k > 0 ? k - 1 : 0], *B_ = &STANDS[k], *C_ = &STANDS[k + 1], *D_ = &STANDS[k < 2 ? k + 2 : 3];
            V3 m0 = k > 0 ? mul(sub(*C_, *A_), 0.5f) : sub(*C_, *B_), m1 = k < 2 ? mul(sub(*D_, *B_), 0.5f) : sub(*C_, *B_);
            float f2 = f * f, f3 = f2 * f;
            p[e] = add(add(mul(*B_, 2 * f3 - 3 * f2 + 1), mul(m0, f3 - 2 * f2 + f)), add(mul(*C_, -2 * f3 + 3 * f2), mul(m1, f3 - f2)));
            if (v < 0.0f) p[e] = add(*B_, mul(m0, v));
            a[e] = 0.30f + 0.10f * c01(2.0f - v) + glint * 0.7f * expf(-(v - 3.0f) * (v - 3.0f) * 4.0f) + joined * 0.35f;
        }
        line3(p, a, 2, 0.34f * S_(), (Rgb){0.42f, 0.46f, 0.76f});
    }
    flat_draw(NULL, SDL_BLENDMODE_BLEND);
    V3 X = unit(v3(1.0f, 0.10f, 0.12f)), Y = unit(v3(-0.10f, 0.62f, 0.80f));
    for (int k = 3; k >= 0; k--) {               /* (the farthest first) */
        float r = k < 3 ? WIDE[k] : 9.0f, b = (u - TOLL_[k]) / 1.15f, reach = r * (k == 3 ? 7.0f : 4.6f - 0.3f * (float)k);
        float rr = r * 1.05f + (reach - r) * (1.0f - powf(1.0f - c01(b), 2.2f)), al = b > 0.0f && b < 1.0f ? powf(1.0f - b, 1.15f) : 0.0f, w = (0.55f + 1.35f * (1.0f - c01(b))) * S_();
        for (int e = 1; al > 0.0f && e < 3; e++) round_line(STANDS[k], X, Y, rr * (1.0f - 0.16f * (float)(e - 1)), 0, 2 * PI, w / (float)e, PALE, al / (float)(e * e), k < 3 ? -1 : 0);
        flat_draw(NULL, SDL_BLENDMODE_ADD);
        if (k < 3) {
            Globe g = k == 0 ? g_parma(STANDS[k], r, sun, t * 1.5f) : k == 1 ? g_motavia(STANDS[k], r, sun, t * 1.5f) : g_dezolis(STANDS[k], r, sun, t * 1.5f);
            float hit = expf(-((u - TOLL_[k] - 0.10f) / 0.20f) * ((u - TOLL_[k] - 0.10f) / 0.20f));
            g.day = 0.16f + 0.84f * ss(0.0f, 1.0f, (u - TOLL_[k]) / 0.55f) + 0.45f * hit;
            globe(&g);
            torch(add(STANDS[k], mul(unit(v3(0.62f, -0.34f, -0.70f)), r * 1.01f)), 2.6f, (u - LIT_[k]) / 0.45f, t, (float)k);
        } else torch(STANDS[3], 2.6f, (u - LIT_[3]) / 0.45f, t, 3.0f);
        for (int e = 1; al > 0.0f && k < 3 && e < 3; e++) round_line(STANDS[k], X, Y, rr * (1.0f - 0.16f * (float)(e - 1)), 0, 2 * PI, w / (float)e, PALE, al / (float)(e * e), 1);
        flat_draw(NULL, SDL_BLENDMODE_ADD);
    }
    specks(t, was, 0.7f * ss(4.2f, 5.2f, u));
    black(1.0f - ss(0.0f, 0.45f, u));
    black(ss(F_AGES - F_WORLDS - 0.40f, F_AGES - F_WORLDS, u));
}

/* ------------------------------------------------------------------ the Algo solar system, somewhere in space; and down to its first world */
static const V3 A_PARMA = {-48.0f, 0.0f, 225.0f}, A_MOTA = {150.0f, 0.0f, 330.0f}, A_DEZO = {-262.0f, 0.0f, 420.0f};
static const WKey ALGO_WAY[] = {
    {0.00f, -17.0f, 77.0f, -92.0f,   -8.0f, 50.0f, 225.0f, -3.0f},
    {0.80f,  -8.0f, 69.0f, -24.0f,   -8.0f, 34.0f, 225.0f,  0.0f},
    {1.20f,  -6.0f, 67.6f,   8.0f,  -10.0f, 26.0f, 225.0f,  1.5f},
    {1.90f,  -6.0f, 63.0f,  62.0f,  -18.0f, 12.0f, 225.0f,  4.0f},
    {2.90f, -18.0f, 43.0f, 118.0f,  -38.0f,  3.0f, 225.0f,  6.0f},
    {3.80f, -36.0f, 18.0f, 158.0f,  -48.0f,  0.0f, 225.0f,  3.5f},
    {4.50f, -45.0f,  6.0f, 180.0f,  -48.0f,  0.0f, 225.0f,  0.5f},
    {5.30f, -47.6f,  1.5f, 189.0f,  -48.0f,  0.0f, 225.0f,  0.0f}};
static Way w_algo;
static void through_clouds(float s) {            /* s: seconds from the thick of them */
    static const Rgb PALE = {1, 1, 1};
    enum { N = 44 };
    static const float SPAN = 0.80f;
    float w = ss(-0.62f, -0.26f, s) * (1.0f - ss(0.06f, 0.50f, s));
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
    for (uint32_t i = 0; i < N; i++) {           /* those that pass us, the nearest last */
        float at = 0.62f - 1.50f * ((float)i + 0.5f) / N, left = at - s;
        if (left <= 0.0f || left > SPAN) continue;
        float z = left / SPAN, near_ = 0.16f / (z + 0.02f), ox = (rnd(i, 61) * 2.0f - 1.0f) * 0.85f, oy = (rnd(i, 62) * 2.0f - 1.0f) * 0.52f;
        float push = 0.14f + 0.10f * rnd(i, 63), l = sqrtf(ox * ox + oy * oy);
        if (l < push) { ox *= push / fmaxf(l, 0.01f); oy *= push / fmaxf(l, 0.01f); }
        cloud((int)i, C.cx + ox * near_ * (float)C.h * 1.7f, C.cy + oy * near_ * (float)C.h * 1.7f, (0.28f + 0.24f * rnd(i, 64)) * near_ * (float)C.h * 1.4f, PALE, ss(1.0f, 0.55f, z) * ss(0.0f, 0.10f, z) * 0.95f, SDL_BLENDMODE_BLEND);
    }
}
static void algo_shot(float t, SDL_Texture *film) {
    float u = t - F_ALGO;
    if (t < F_DAY) {
        go(&w_algo, u);
        V3 X = v3(1, 0, 0), Z = v3(0, 0, 1), o = v3(0, 0, 0);
        float by = ss(8.0f, 2.2f, len(C.p) / SUN_R);
        dome(0.85f - 0.40f * by, 218.0f, 40.0f); stars(1.0f - 0.55f * by);
        const V3 *at[3] = {&A_DEZO, &A_MOTA, &A_PARMA};
        const float r[3] = {26.0f, 24.0f, 26.0f};
        for (int i = 0; i < 3; i++) dotted(o, X, Z, len(*at[i]), 9.0f, 6.0f, 0.02f * t, 0.42f * S_(), (Rgb){0.46f, 0.52f, 0.86f}, 0.60f * (1.0f - ss(3.4f, 4.6f, u)), 0);
        flat_draw(NULL, SDL_BLENDMODE_BLEND);
        for (int i = 0; i < 3; i++) {
            V3 sun = mul(*at[i], -1.0f);
            Globe g = i == 0 ? g_dezolis(*at[i], r[i], sun, t) : i == 1 ? g_motavia(*at[i], r[i], sun, t) : g_parma(*at[i], r[i], sun, t);
            globe(&g);
        }
        if (C.p.z < 110.0f) star_fire(t, 1);
        specks(t, sub(C.p, mul(C.f, 1.2f)), 0.6f * ss(1.6f, 2.6f, u) * (1.0f - ss(4.0f, 4.8f, u)));
        if (u < 0.34f) white(0.95f * (1.0f - ss(0.0f, 0.34f, u)));
    } else film_layer(film);
    through_clouds(t - F_DAY);
}
/* ------------------------------------------------------------------ rocks */
enum { RN = 8, RV = 6 * (RN + 1) * (RN + 1), RK = 7 };
static V3 rock_p[RK][RV], rock_n[RK][RV];
static V3 any_way(uint32_t i, uint32_t s) {
    float z = rnd(i, s) * 2.0f - 1.0f, a = rnd(i, s + 1) * 2.0f * PI, q = sqrtf(1.0f - z * z);
    return v3(q * cosf(a), z, q * sinf(a));
}
static V3 rock_at(uint32_t k, V3 d) {
    float h = 1.08f + 0.26f * fbm3(add(mul(d, 1.4f), v3((float)k * 3.1f, 0, 0)), 3, 931);
    for (uint32_t c = 0; c < 13; c++) {          /* (broken off along planes) */
        float q = dot(d, any_way(k * 40 + c, 921)), far = 0.62f + 0.34f * rnd(k * 40 + c, 927);
        if (q > 0.2f) h = fminf(h, far / q);
    }
    h *= 1.0f + 0.06f * fbm3(add(mul(d, 4.0f), v3(0, (float)k * 2.3f, 0)), 2, 937);
    return v3(d.x * h * (1.20f - 0.45f * rnd(k, 924)), d.y * h * (0.95f - 0.35f * rnd(k, 925)), d.z * h * 1.20f);
}
static void rocks_make(void) {
    for (uint32_t k = 0; k < RK; k++)
        for (int f = 0, n = 0; f < 6; f++)
            for (int i = 0; i <= RN; i++)
                for (int j = 0; j <= RN; j++, n++) {
                    float a = tanf(((float)i / RN * 2.0f - 1.0f) * PI * 0.25f), b = tanf(((float)j / RN * 2.0f - 1.0f) * PI * 0.25f), s = f & 1 ? -1.0f : 1.0f;
                    V3 d = unit(f < 2 ? v3(s, a, b) : f < 4 ? v3(b, s, a) : v3(a, b, s));
                    V3 e1 = mul(unit(cross(fabsf(d.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0), d)), 0.09f), e2 = cross(d, e1);
                    V3 m = unit(cross(sub(rock_at(k, unit(add(d, e1))), rock_at(k, unit(sub(d, e1)))), sub(rock_at(k, unit(add(d, e2))), rock_at(k, unit(sub(d, e2))))));
                    rock_p[k][n] = rock_at(k, d);
                    rock_n[k][n] = dot(m, d) < 0.0f ? mul(m, -1.0f) : m;
                }
}
typedef struct { V3 sun; Rgb lit, dark; V3 hot; Rgb fire; float near_; } Light;   /* from far off; and from a fire in their midst (near_: how far it reaches) */
static void rock(V3 o, float r, int k, V3 axis, float ang, float tu, const Light *l, float a) {
    float x, y, z;
    if (a <= 0.0f || !project(o, &x, &y, &z) || z < r * 1.4f + 0.4f) return;
    float px = r * C.foc / z, far = px * 1.4f;
    if (x + far < 0 || y + far < 0 || x - far > (float)C.w || y - far > (float)C.h) return;
    if (fn_ + RV + 4 > FLAT_V) flat_draw(t_rock, SDL_BLENDMODE_BLEND);
    V3 X = spin(v3(1, 0, 0), axis, ang), Y = spin(v3(0, 1, 0), axis, ang), Z = spin(v3(0, 0, 1), axis, ang);
    float fire = l->near_ > 0.0f ? expf(-len(sub(o, l->hot)) / l->near_) : 0.0f;
    V3 fw = unit(sub(l->hot, o));
    if (px < 1.3f * S_()) {                      /* (a speck of it) */
        float w = fmaxf(px, 0.45f * S_()), v = 0.35f + 0.5f * c01(0.5f + dot(X, l->sun));
        int b = fn_;
        for (int c = 0; c < 4; c++) {
            SDL_Vertex *q = &fv[fn_++];
            q->position.x = x + (c & 1 ? w : -w); q->position.y = y + (c & 2 ? w : -w);
            q->tex_coord.x = q->tex_coord.y = 0.37f;
            q->color = (SDL_FColor){l->dark.r + v * l->lit.r + fire * l->fire.r, l->dark.g + v * l->lit.g + fire * l->fire.g, l->dark.b + v * l->lit.b + fire * l->fire.b, a * c01(px / (0.45f * S_()))};
        }
        fi[fk++] = b; fi[fk++] = b + 1; fi[fk++] = b + 3; fi[fk++] = b; fi[fk++] = b + 3; fi[fk++] = b + 2;
        return;
    }
    static V3 w[RV];
    static int at[RV];
    int st = px < 6.0f * S_() ? 4 : px < 14.0f * S_() ? 2 : 1;
    for (int f = 0; f < 6; f++) {
        int o0 = f * (RN + 1) * (RN + 1);
        for (int i = 0; i <= RN; i += st)
            for (int j = 0; j <= RN; j += st) {
                int q = o0 + i * (RN + 1) + j;
                V3 p = rock_p[k][q], n = rock_n[k][q];
                w[q] = add(o, mul(add(add(mul(X, p.x), mul(Y, p.y)), mul(Z, p.z)), r));
                n = add(add(mul(X, n.x), mul(Y, n.y)), mul(Z, n.z));
                at[q] = fn_;
                SDL_Vertex *v = &fv[fn_++];
                float zz;
                project(w[q], &v->position.x, &v->position.y, &zz);
                v->tex_coord.x = (float)j / RN * tu + 0.37f * (float)f; v->tex_coord.y = (float)i / RN * tu + 0.21f * (float)f;
                float s = ss(-0.12f, 0.75f, dot(n, l->sun)), h = fire * ss(-0.45f, 0.70f, dot(n, fw));
                v->color = (SDL_FColor){fminf(1.6f, l->dark.r + s * l->lit.r + h * l->fire.r), fminf(1.6f, l->dark.g + s * l->lit.g + h * l->fire.g), fminf(1.6f, l->dark.b + s * l->lit.b + h * l->fire.b), a};
            }
        for (int i = 0; i < RN; i += st)
            for (int j = 0; j < RN; j += st) {
                int c[4] = {o0 + i * (RN + 1) + j, o0 + (i + st) * (RN + 1) + j, o0 + (i + st) * (RN + 1) + j + st, o0 + i * (RN + 1) + j + st};
                for (int e = 0; e < 2; e++) {
                    int A_ = c[0], B_ = c[1 + e], D_ = c[2 + e];
                    V3 m = cross(sub(w[B_], w[A_]), sub(w[D_], w[A_]));
                    if (dot(m, sub(w[A_], o)) + dot(m, sub(w[D_], o)) < 0.0f) m = mul(m, -1.0f);
                    if (dot(m, sub(C.p, w[A_])) <= 0.0f) continue;
                    fi[fk++] = at[A_]; fi[fk++] = at[B_]; fi[fk++] = at[D_];
                }
            }
    }
}

/* ------------------------------------------------------------------ the end of the first world (the ship before it: the film's) */
static const V3 P_AT = {59.0f, 9.0f, 168.0f};    /* (where the film has it: 112 of its pixels to the right, 17 up) */
#define P_R 26.0f
enum { BITS = 150 };
typedef struct { float d; int i; } Order;
static int farther(const void *a, const void *b) { float x = ((const Order *)a)->d, y = ((const Order *)b)->d; return x < y ? 1 : x > y ? -1 : 0; }
static void puffed(V3 at, float r, int which, Rgb c, float a, SDL_BlendMode m) {
    float x, y, z;
    if (a > 0.0f && project(at, &x, &y, &z) && z > 2.0f) cloud(which, x, y, r * C.foc / z, c, a, m);
}
/* a round of light in the plane of X and Y: how much of it at each of n radii */
static void wave(V3 o, V3 X, V3 Y, const float *r, const float *a, const Rgb *c, int n) {
    enum { SEG = 120 };
    static int ok[(SEG + 1) * 12];
    int base = fn_;
    if (fn_ + (SEG + 1) * n > FLAT_V || n > 12) return;
    for (int i = 0; i <= SEG; i++) {
        float th = 2.0f * PI * (float)(i == SEG ? 0 : i) / SEG, z;
        V3 d = add(mul(X, cosf(th)), mul(Y, sinf(th)));
        for (int e = 0; e < n; e++) {
            SDL_Vertex *v = &fv[fn_];
            ok[fn_ - base] = project(add(o, mul(d, r[e])), &v->position.x, &v->position.y, &z) && z > 1.0f;
            v->tex_coord.x = v->tex_coord.y = 0;
            v->color = (SDL_FColor){c[e].r, c[e].g, c[e].b, c01(a[e])};
            fn_++;
        }
    }
    for (int i = 0; i < SEG; i++)
        for (int e = 0; e < n - 1; e++) {
            int p = i * n + e, q = p + n;
            if (!ok[p] || !ok[p + 1] || !ok[q] || !ok[q + 1]) continue;
            fi[fk++] = base + p; fi[fk++] = base + q; fi[fk++] = base + q + 1; fi[fk++] = base + p; fi[fk++] = base + q + 1; fi[fk++] = base + p + 1;
        }
}
static void burst(float w) {
    static Order od[BITS];
    static V3 at[BITS];
    float out = 1.0f - expf(-1.5f * w), x, y, z;
    for (uint32_t i = 0; i < BITS; i++) {
        V3 d = any_way(i, 961);
        float s = rnd(i, 963), v = i < 16 ? 9.0f + 16.0f * s : 14.0f + 62.0f * s * s;
        if (i % 5 == 0) d = unit(add(d, v3(-0.25f, -0.05f, -0.9f)));   /* (some of it comes our way) */
        at[i] = add(P_AT, mul(d, P_R * (0.35f + 0.55f * rnd(i, 964)) + v * (1.0f - expf(-0.55f * w)) / 0.55f));
        od[i] = (Order){len(sub(at[i], C.p)), (int)i};
    }
    qsort(od, BITS, sizeof *od, farther);
    Light l = {unit(v3(-0.70f, 0.34f, -0.62f)), {0.42f, 0.36f, 0.34f}, {0.05f, 0.03f, 0.05f}, P_AT, {2.6f * expf(-0.45f * w), 1.15f * expf(-0.75f * w), 0.36f * expf(-1.0f * w)}, 46.0f + 40.0f * out};
    if (!project(P_AT, &x, &y, &z)) return;
    float px = P_R * C.foc / z, mid = len(sub(P_AT, C.p));
    spot(x, y, px * (4.0f + 9.0f * out), (Rgb){1.0f, 0.34f, 0.10f}, 0.85f * expf(-0.55f * w));
    spot(x, y, px * (2.4f + 4.0f * out), (Rgb){1.0f, 0.58f, 0.22f}, 0.90f * expf(-0.95f * w));
    /* what it throws off, out along a plane */
    V3 X = unit(v3(1.0f, 0.22f, 0.10f)), Y = unit(v3(-0.16f, 0.30f, 0.94f));
    float rr = P_R * (1.0f + 6.6f * (1.0f - expf(-1.05f * w))), ra = expf(-0.95f * w);
    for (int half = 0; half < 2; half++) {
        for (int i = 0; i < BITS; i++) {   /* (what is beyond it, then what is on our side) */
            if ((od[i].d > mid) != (half == 0)) continue;
            uint32_t k = (uint32_t)od[i].i;
            rock(at[k], k < 16 ? 3.2f + 5.2f * rnd(k, 966) : 0.35f + 1.9f * rnd(k, 966) * rnd(k, 967), (int)(k % RK), any_way(k, 968), w * (0.5f + 1.6f * rnd(k, 970)) + 6.0f * rnd(k, 971), k < 16 ? 0.30f : 0.10f, &l, 1.0f);
        }
        flat_draw(t_rock, SDL_BLENDMODE_BLEND);
        if (half == 0) {
            const float f = 1.0f + 0.9f * w;
            const float r_[6] = {rr * fmaxf(0.0f, 1.0f - 0.52f * f), rr * (1.0f - 0.30f * fminf(f, 2.6f)), rr * (1.0f - 0.10f * fminf(f, 2.6f)), rr * (1.0f - 0.03f * fminf(f, 2.6f)), rr, rr * 1.012f};
            const float a_[6] = {0.0f, 0.10f * ra, 0.34f * ra, 0.72f * ra, 1.0f * ra, 0.0f};
            static const Rgb C_[6] = {{1.0f, 0.30f, 0.08f}, {1.0f, 0.34f, 0.10f}, {1.0f, 0.46f, 0.16f}, {1.0f, 0.70f, 0.38f}, {1.0f, 0.92f, 0.74f}, {1.0f, 0.92f, 0.74f}};
            wave(P_AT, X, Y, r_, a_, C_, 6);
            flat_draw(NULL, SDL_BLENDMODE_ADD);
            for (uint32_t i = 0; i < 64; i++) {  /* the fire of it, in clouds */
                V3 d = any_way(i, 975);
                float s = rnd(i, 977), dist = P_R * (0.15f + 0.75f * s) * (1.0f + 2.7f * out), age = w * (0.75f + 0.6f * rnd(i, 978));
                Rgb c = age < 0.5f ? (Rgb){1.0f, mix(0.92f, 0.62f, age / 0.5f), mix(0.70f, 0.24f, age / 0.5f)} : (Rgb){mix(1.0f, 0.42f, c01((age - 0.5f) / 1.8f)), mix(0.62f, 0.10f, c01((age - 0.5f) / 1.5f)), mix(0.24f, 0.06f, c01((age - 0.5f) / 1.1f))};
                puffed(add(P_AT, mul(d, dist)), P_R * (0.55f + 0.55f * rnd(i, 979)) * (1.0f + 1.0f * out), (int)i, c, 0.62f * expf(-0.62f * age), SDL_BLENDMODE_ADD);
            }
            spot(x, y, px * (1.5f + 1.2f * out), (Rgb){1.0f, 0.93f, 0.78f}, fminf(1.0f, 1.5f * expf(-1.35f * w)));
        }
    }
}
static void shake(float t, float much) {         /* the eye itself, jolted */
    if (much <= 0.0f) return;
    float a = much * fbm(t * 11.0f, 3.3f, 4096, 2, 985), b = much * fbm(t * 11.0f, 9.7f, 4096, 2, 986);
    face(add(C.f, add(mul(C.r, a), mul(C.u, b))), C.u);
}
static void parma_shot(float t, SDL_Texture *film) {
    float u = t - F_PARMA, ub = F_BURST - F_PARMA, w = t - F_BURST, c = c01((u - 0.25f) / (ub - 0.25f));
    V3 sun = unit(v3(-0.70f, 0.34f, -0.62f));
    float back = w > 0.0f ? 15.0f * (1.0f - expf(-0.8f * w)) : 0.0f;
    C.p = v3(-5.0f + 2.0f * u, 0.6f * u, -4.0f + 4.0f * u - back);
    face(unit(v3(0.012f * u - 0.02f, 0.004f * u, 1.0f)), v3(0.05f - 0.02f * u, 1, 0));
    shake(t, w < 0.0f ? 0.020f * ss(0.45f, 1.0f, c) : 0.060f * expf(-w * 2.0f));
    dome(0.75f, 226.0f, 30.0f); stars(0.95f);
    if (w < 0.0f) {
        float x, y, z, k = c * c;
        if (project(P_AT, &x, &y, &z)) { float px = P_R * C.foc / z; spot(x, y, px * (1.7f + 1.4f * k), (Rgb){1.0f, 0.36f, 0.10f}, 0.75f * k); }
        Globe g = g_parma(P_AT, P_R, sun, t);
        globe(&g);
        int n = cap_make(g.o, g.r);
        Laid l = globe_laid(&g);
        l.k = 150.0f; l.w = l.h = 512; l.fold = 0;
        for (int e = 0; e < 3 && n; e++) {       /* it splits: thin, then wide */
            float a = ss(0.06f + 0.24f * (float)e, 0.26f + 0.24f * (float)e, c);
            if (a <= 0.0f) continue;
            for (int i = 0; i < n; i++) { gq[i] = 0.0f; gc[i] = (SDL_FColor){1, 1, 1, a}; }
            laid_draw(&l, &t_crack[e], 1, n, gq, gc, SDL_BLENDMODE_BLEND);
        }
        for (int i = 0; i < n; i++) vx[i].color = (SDL_FColor){1.0f, 0.42f + 0.4f * k * k, 0.12f + 0.5f * k * k * k, c01(0.62f * k * k * k + 0.30f * k * powf(1.0f - pt[i].mu, 2.0f)) * pt[i].edge};
        if (n) draw(NULL, SDL_BLENDMODE_ADD, n);
    } else burst(w);
    film_layer(film);
    if (w >= -0.06f) white(w < 0.0f ? 1.0f + w / 0.06f : 1.0f - ss(0.08f, 0.60f, w));
    black(ss(F_BELT - F_PARMA - 0.40f, F_BELT - F_PARMA, u));
}

/* ------------------------------------------------------------------ what was left of it; then the world below, and its lights going out */
#define L_R 60.0f                                /* (it: at the origin) */
#define L_REST 38.0f                             /* how high over it we stay */
#define L_CLOCK 1.6716f                          /* the film's own clock in this scene runs this much faster */
#define CRUISE 12.0f
enum { BELT = 230, CITIES = 240, LAMPS = 2200, WAYS_ = 560 };
static struct { V3 o, axis; float r, w, a0, tu; int k; } rk[BELT];
static struct { V3 n; float size, out, ph; int fire; } lamp[LAMPS];
static int nlamp, ncity, focus, nways, ways_[WAYS_][2];
static V3 belt_p, belt_f, belt_u, belt_r, l_sun, l_focus;
/* over a ball: over the spot n of it, looking the way `ahead`, its edge `edge` radians under the picture's middle */
static void over(V3 n, V3 ahead, float alt, float edge) {
    V3 h = unit(sub(ahead, mul(n, dot(ahead, n))));
    float nadir = asinf(L_R / (L_R + alt)) + edge;
    V3 f = add(mul(n, -cosf(nadir)), mul(h, sinf(nadir)));
    C.p = mul(n, L_R + alt);
    face(f, unit(sub(n, mul(f, dot(n, f)))));
}
/* turned, k of the way, to have `at` come to x, y (the film's pixels, from its middle) */
static void aim_at(V3 at, float x, float y, float k) {
    for (int i = 0; i < 2; i++) {
        V3 d = sub(at, C.p);
        float z = dot(d, C.f);
        if (z <= 0.0f || k <= 0.0f) return;
        float a = (atanf(dot(d, C.r) / z) - atanf(x / (270.0f * 1.18f))) * (i ? 1.0f : k), b = (atanf(dot(d, C.u) / z) - atanf(-y / (270.0f * 1.18f))) * (i ? 1.0f : k);
        if (i && k < 1.0f) return;               /* (once is near enough on the way) */
        face(unit(add(C.f, add(mul(C.r, tanf(a)), mul(C.u, tanf(b))))), C.u);
    }
}
static void last_way(float s) {                  /* s: seconds from F_LAST (before it: in the belt) */
    float down = ss(-0.2f, 1.9f, s), fall = ss5(c01((s - 3.70f) / (F_FIRE + 0.35f - F_LAST - 3.70f))), q = fmaxf(s, 0.0f);
    const float px = 1.0f / (270.0f * 1.18f);
    V3 top = unit(v3(-0.02f, 0.70f, -0.71f)), ahead = unit(v3(0.03f + 0.010f * q, 0, 1));
    float alt = L_REST * expf(logf(0.16f / L_REST) * fall), edge = mix(mix(27.0f * PI / 180.0f, -19.0f * px, down), 62.0f * px, ss(0.35f, 1.0f, fall));
    /* over the ground: from where we are to a little before the fire */
    V3 to = unit(sub(l_focus, mul(unit(sub(v3(0.03f, 0, 1), mul(l_focus, dot(v3(0.03f, 0, 1), l_focus)))), 2.4f / L_R)));
    float ang = angle(top, to), g = ss(0.0f, 0.93f, fall);
    V3 n = ang > 1e-4f ? spin(top, unit(cross(top, to)), ang * g) : top;
    /* (spin turns the other way for some: whichever comes nearer) */
    if (ang > 1e-4f && angle(spin(top, unit(cross(top, to)), ang), to) > 0.01f) n = spin(top, unit(cross(top, to)), -ang * g);
    over(n, ahead, alt, edge);
    V3 go_ = belt_f;
    if (s <= 0.0f) C.p = add(C.p, mul(go_, CRUISE * s));
    else C.p = add(C.p, mul(go_, CRUISE * (1.0f - expf(-2.0f * s)) / 2.0f * (1.0f - fall)));
    float yaw = (s < 0.0f ? s : 0.0f) * 0.9f * PI / 180.0f;
    V3 f = add(mul(C.f, cosf(yaw)), mul(C.r, sinf(yaw)));
    face(f, add(C.u, mul(C.r, 0.03f * (1.0f - down))));
    aim_at(mul(l_focus, L_R), 12.0f, 80.0f, ss(0.10f, 0.92f, fall));
}
static int is_sea(const TourPic *m, float u, float v) {
    int x = (int)((u - floorf(u)) * (float)m->w), y = (int)((v - floorf(v)) * (float)m->h);
    uint32_t c = m->px[(y > m->h - 1 ? m->h - 1 : y) * m->w + (x > m->w - 1 ? m->w - 1 : x)];
    return (int)(c & 255) > (int)(c >> 16 & 255) + 12;
}
static Globe g_last(float dry) {
    Globe g = g_motavia(v3(0, 0, 0), L_R, l_sun, 0.0f);
    g.up = v3(0.0f, 0.971f, -0.240f); g.turned = 0.0f; g.sx = 268.0f; g.sy = 552.0f;   /* (its western land) */
    g.night = (Rgb){0.085f, 0.095f, 0.180f};
    g.air = (Rgb){mix(0.30f, 0.90f, dry), mix(0.80f, 0.50f, dry), mix(0.80f, 0.26f, dry)};
    g.haze = (Rgb){mix(0.56f, 0.96f, dry), mix(0.94f, 0.72f, dry), mix(0.90f, 0.50f, dry)};
    return g;
}
static void last_make(const TourPic *map) {
    l_sun = unit(v3(-0.36f, 0.13f, 0.92f));
    belt_f = v3(0, 0, 1); l_focus = v3(0, 1, 0);
    last_way(0.0f);
    belt_f = C.f;
    last_way(0.0f);
    belt_p = C.p; belt_f = C.f; belt_u = C.u; belt_r = C.r;
    for (uint32_t i = 0; i < BELT; i++) {
        int big = i >= BELT - 34;
        float s = rnd(i, 991), z = big ? -30.0f + 210.0f * rnd(i, 992) : -88.0f + 430.0f * rnd(i, 992);
        float x = (rnd(i, 993) * 2.0f - 1.0f) * (42.0f + 0.62f * (z + 90.0f)), y = ((rnd(i, 994) + rnd(i, 995) + rnd(i, 996)) / 1.5f - 1.0f) * (15.0f + 0.13f * (z + 90.0f));
        float r = big ? 2.6f + 6.5f * s * s : 0.25f + 1.35f * s * s, l = sqrtf(x * x + y * y), need = r * 1.5f + 2.8f;
        if (z < 40.0f && l < need) { float g = need / fmaxf(l, 0.05f); x *= g; y *= g; }   /* (none in our way) */
        rk[i].o = add(belt_p, add(mul(belt_r, x), add(mul(belt_u, y), mul(belt_f, z))));
        rk[i].r = r; rk[i].k = (int)(i % RK); rk[i].axis = any_way(i, 997); rk[i].w = (0.12f + 0.42f * rnd(i, 999)) * (big ? 0.6f : 1.0f); rk[i].a0 = rnd(i, 1000) * 6.0f;
        rk[i].tu = fmaxf(0.08f, fminf(0.46f, r * 0.055f));
    }
    /* its cities: on the land we see from where we rest, on its night side */
    last_way(2.6f);
    Globe g = g_last(0.0f);
    Laid l = globe_laid(&g);
    float u, v, x, y, z;
    ncity = nlamp = 0;
    for (uint32_t i = 0; i < 60000 && ncity < CITIES; i++) {
        V3 n = any_way(i, 1011), p = mul(n, L_R);
        if (i > 59990) break;
        if (dot(n, unit(sub(C.p, p))) < 0.10f || dot(n, l_sun) > -0.05f || !project(p, &x, &y, &z) || x < -20.0f || x > (float)C.w + 20.0f || y > (float)C.h * 0.98f) continue;
        laid_at(&l, n, &u, &v);
        if (is_sea(map, u, v)) continue;
        int near_ = 0;
        for (int j = 0; j < ncity && !near_; j++) near_ = dot(n, lamp[j].n) > cosf(0.040f);
        if (near_) continue;
        lamp[ncity].n = n; lamp[ncity].size = rnd(i, 1013) < 0.28f ? 3.0f : 2.0f; lamp[ncity].ph = rnd(i, 1014); lamp[ncity].fire = 0; ncity++;
    }
    /* the one we go down to: where the film has it */
    V3 way_ = unit(add(C.f, add(mul(C.r, 12.0f / (270.0f * 1.18f)), mul(C.u, -46.0f / (270.0f * 1.18f)))));
    focus = 0;
    for (int j = 1; j < ncity; j++) if (dot(unit(sub(mul(lamp[j].n, L_R), C.p)), way_) > dot(unit(sub(mul(lamp[focus].n, L_R), C.p)), way_)) focus = j;
    if (ncity) l_focus = lamp[focus].n;
    /* when each goes out: from four places outward, steadily */
    Order o[CITIES];
    for (int j = 0; j < ncity; j++) {
        float d = 9.0f;
        for (uint32_t s = 0; s < 4; s++) d = fminf(d, angle(lamp[j].n, lamp[(uint32_t)(rnd(s, 1021) * (float)ncity)].n) * 3.4f + 0.35f * rnd(s, 1022));
        o[j] = (Order){-(d + 0.55f * lamp[j].ph) - (j == focus ? 9.0f : 0.0f), j};
    }
    qsort(o, (size_t)ncity, sizeof *o, farther);
    for (int e = 0; e < ncity; e++) lamp[o[e].i].out = 2.4f + 3.9f * powf((float)e / (float)(ncity > 1 ? ncity - 1 : 1), 1.1f);
    /* a few stay, as fires */
    int nf = 0;
    lamp[focus].fire = ncity > 0;
    for (int j = 0; j < ncity && nf < 11; j++) {
        int ok = j != focus;
        for (int q = 0; q < ncity && ok; q++) if (lamp[q].fire && angle(lamp[q].n, lamp[j].n) < 0.17f) ok = 0;
        if (ok) { lamp[j].fire = 1; nf++; }
    }
    nlamp = ncity;
    for (int j = 0; j < ncity; j++) {            /* the lesser lights about each */
        V3 a = unit(cross(lamp[j].n, v3(0.3f, 0.1f, 0.9f))), b = cross(lamp[j].n, a);
        int m = 3 + (int)(4.0f * rnd((uint32_t)j, 1031)) + (lamp[j].size > 2.5f ? 5 : 0);
        for (int q = 0; q < m && nlamp < LAMPS; q++) {
            uint32_t s = (uint32_t)(j * 16 + q);
            float th = rnd(s, 1032) * 2.0f * PI, d = (0.010f + 0.030f * rnd(s, 1033)) * (lamp[j].size > 2.5f ? 1.35f : 1.0f);
            V3 n = unit(add(lamp[j].n, add(mul(a, cosf(th) * d), mul(b, sinf(th) * d))));
            laid_at(&l, n, &u, &v);
            if (is_sea(map, u, v)) continue;
            lamp[nlamp].n = n; lamp[nlamp].size = 1.0f; lamp[nlamp].ph = rnd(s, 1034); lamp[nlamp].out = lamp[j].out - 0.9f * rnd(s, 1035); lamp[nlamp].fire = 0; nlamp++;
        }
    }
    nways = 0;
    for (int j = 0; j < ncity; j++) {            /* and the ways between them */
        int b1 = -1, b2 = -1; float d1 = 9, d2 = 9;
        for (int q = 0; q < ncity; q++) {
            if (q == j) continue;
            float d = angle(lamp[j].n, lamp[q].n);
            if (d < d1) { d2 = d1; b2 = b1; d1 = d; b1 = q; } else if (d < d2) { d2 = d; b2 = q; }
        }
        if (b1 >= 0 && d1 < 0.12f && nways < WAYS_) { ways_[nways][0] = j; ways_[nways++][1] = b1; }
        if (b2 >= 0 && d2 < 0.12f && nways < WAYS_) { ways_[nways][0] = j; ways_[nways++][1] = b2; }
    }
}
/* one light: a pixel of the title's, and its glow */
static void glow_quad(float x, float y, float r, Rgb c, float a) {
    if (fn_ + 4 > FLAT_V || a <= 0.0f) return;
    int b = fn_;
    for (int e = 0; e < 4; e++) {
        SDL_Vertex *q = &fv[fn_++];
        q->position.x = x + (e & 1 ? r : -r); q->position.y = y + (e & 2 ? r : -r);
        q->tex_coord.x = e & 1 ? 1.0f : 0.0f; q->tex_coord.y = e & 2 ? 1.0f : 0.0f;
        q->color = (SDL_FColor){c.r, c.g, c.b, c01(a)};
    }
    fi[fk++] = b; fi[fk++] = b + 1; fi[fk++] = b + 3; fi[fk++] = b; fi[fk++] = b + 3; fi[fk++] = b + 2;
}
static int sees(V3 n, float *x, float *y, float *z) {   /* a spot of the ball: is it on our side, and where */
    V3 p = mul(n, L_R * 1.0004f);
    return dot(n, sub(C.p, p)) > 0.0f && project(p, x, y, z);
}
static void lights(float c, float level) {       /* c: the film's clock */
    int q = (int)(c * 15.0f);
    float x, y, z, S = S_();
    for (int i = 0; i < nways; i++) {            /* (the ways: first to go) */
        int a = ways_[i][0], b = ways_[i][1];
        float left = fminf(lamp[a].out, lamp[b].out) - 0.5f - c;
        if (left <= 0.0f) continue;
        float d = angle(lamp[a].n, lamp[b].n);
        int n = (int)(d / 0.0075f) + 1;
        for (int k = 1; k < n; k++) {
            V3 m = unit(blend(lamp[a].n, lamp[b].n, (float)k / (float)n));
            if (sees(m, &x, &y, &z)) glow_quad(x, y, 0.95f * S, (Rgb){0.16f, 0.50f, 0.66f}, 0.85f * level * c01(left * 2.0f));
        }
    }
    for (int i = 0; i < nlamp; i++) {
        if (!sees(lamp[i].n, &x, &y, &z)) continue;
        int on = c < lamp[i].out && !(c > lamp[i].out - 0.55f && (q * 7 + i * 13) % 5 < 2);   /* (it flickers before it goes) */
        Rgb col = i % 4 ? (Rgb){0.57f, 0.93f, 1.0f} : (Rgb){1.0f, 0.93f, 0.70f};
        float s = lamp[i].size;
        if (on) {
            float b = s < 1.5f ? 0.55f + 0.45f * lamp[i].ph : 1.0f;
            if (s > 1.5f) glow_quad(x, y, (s > 2.5f ? 5.6f : 3.6f) * S, col, 0.42f * level);
            glow_quad(x, y, (s < 1.5f ? 1.15f : s > 2.5f ? 2.4f : 1.8f) * S, col, b * level);
            glow_quad(x, y, (s < 1.5f ? 0.8f : 1.4f) * S, (Rgb){1, 1, 1}, 0.8f * b * level);
        } else if (lamp[i].fire && c > lamp[i].out - 0.3f) {
            float k = ss(0.0f, 1.0f, (c - lamp[i].out + 0.3f) / 1.2f) * (0.80f + 0.20f * sinf(c * 9.0f + (float)i * 2.1f)) * (i == focus ? 1.0f : level);
            float near_ = i == focus ? fminf(9.0f, 1.0f + 6.0f / z) : 1.0f;
            glow_quad(x, y, 5.0f * S * near_, (Rgb){1.0f, 0.36f, 0.10f}, 0.55f * k);
            glow_quad(x, y, 2.0f * S * near_, (Rgb){1.0f, 0.66f, 0.26f}, k);
            glow_quad(x, y, 1.0f * S * near_, (Rgb){1.0f, 0.95f, 0.78f}, k);
        }
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
}
static void falling(float c) {                   /* what was in the sky over it, coming down */
    static const float F[3][3] = {{3.4f, 120.0f, 58.0f}, {4.5f, 330.0f, 50.0f}, {5.6f, 210.0f, 44.0f}};
    float k = (float)C.h / 270.0f;
    for (int i = 0; i < 3; i++) {
        float w = c - F[i][0];
        if (w < -3.0f || w > 1.5f) continue;
        float x = F[i][1], y = F[i][2];
        if (w < 0.0f) {
            x += w * 9.0f; y += w * 1.5f;
            float a = ss(-3.0f, -2.0f, w);
            glow_quad(C.cx + (x - 240.0f) * k, C.cy + (y + 34.0f - 135.0f) * k, 1.9f * k, (Rgb){0.72f, 0.80f, 0.88f}, a);
            if ((int)(c * 4.0f + (float)i) % 2 && w < -0.8f) glow_quad(C.cx + (x - 240.0f) * k, C.cy + (y + 34.0f - 135.0f) * k, 3.2f * k, (Rgb){0.33f, 1.0f, 0.86f}, 0.8f * a);
        } else {
            x += w * 46.0f + 30.0f * w * w; y += 26.0f * w * w + w * 8.0f;
            float a = 1.0f - w / 1.5f;
            for (int j = 0; j < 40; j++) {
                float f = (float)j / 40.0f;
                Rgb c_ = f < 0.15f ? (Rgb){1, 1, 0.86f} : (Rgb){1.0f, mix(0.66f, 0.16f, f), mix(0.26f, 0.08f, f)};
                glow_quad(C.cx + (x - f * 16.0f * (2.2f + 2.0f * w) - 240.0f) * k, C.cy + (y - f * 16.0f * (0.5f + 1.6f * w) - 101.0f) * k, (2.0f - 1.2f * f) * k, c_, a * (1.0f - f) * 0.9f);
            }
        }
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
}
static void last_shot(float t, SDL_Texture *film) {
    float s = t - F_LAST, c = s * L_CLOCK, x, y;
    last_way(s - 1.0f / 40.0f);
    V3 was = C.p;
    last_way(s);
    float near_ = ss(3.9f, 5.0f, s);
    dome(0.80f * (1.0f - 0.85f * near_), 206.0f, 4.0f); stars(0.95f);
    /* the sun of it, far off */
    V3 away = unit(add(belt_f, add(mul(belt_r, -180.0f / (270.0f * 1.18f)), mul(belt_u, 41.0f / (270.0f * 1.18f)))));
    float z = dot(away, C.f);
    if (z > 0.2f) {
        float k = (float)C.h / 270.0f, a = 1.0f - ss(1.0f, 2.2f, s);
        x = C.cx + dot(away, C.r) * C.foc / z; y = C.cy - dot(away, C.u) * C.foc / z;
        spot(x, y, 90.0f * k, (Rgb){0.80f, 0.42f, 0.22f}, 0.30f * a);
        spot(x, y, 26.0f * k, (Rgb){1.0f, 0.66f, 0.36f}, 0.75f * a);
        spot(x, y, 9.0f * k, (Rgb){1.0f, 0.97f, 0.88f}, a);
        spot(x, y, 6.0f * k, (Rgb){1.0f, 0.98f, 0.92f}, a);
    }
    if (s > -0.25f) {
        float dry = ss(0.0f, 1.0f, (c - 2.2f) / 4.4f);
        Globe g = g_last(dry);
        g.day = 1.0f - 0.7f * near_;
        g.night = (Rgb){g.night.r * (1.0f - 0.45f * near_), g.night.g * (1.0f - 0.5f * near_), g.night.b * (1.0f - 0.5f * near_)};
        globe(&g);
        if (dry < 1.0f) {                        /* green, till it dries */
            int n = cap_make(g.o, g.r);
            Laid l = globe_laid(&g);
            globe_sizes(n, g.r, g.k);
            for (int i = 0; i < n; i++) gc[i] = (SDL_FColor){fminf(1.0f, g.night.r + glit[i]), fminf(1.0f, g.night.g + glit[i]), fminf(1.0f, g.night.b + glit[i]), (1.0f - dry) * ss(0.0f, 0.10f, pt[i].mu)};
            if (n) laid_draw(&l, t_live, 4, n, gq, gc, SDL_BLENDMODE_BLEND);
        }
        lights(c, 1.0f - near_);
        falling(c);
    }
    /* the rocks */
    static Order od[BELT];
    float thin = ss(0.2f, 1.9f, s);
    if (thin < 1.0f) {
        Light l = {unit(add(mul(belt_r, -0.80f), add(mul(belt_u, 0.46f), mul(belt_f, -0.12f)))), {0.98f, 0.80f, 0.66f}, {0.055f, 0.045f, 0.075f}, {0, 0, 0}, {0, 0, 0}, 0.0f};
        for (int i = 0; i < BELT; i++) od[i] = (Order){dot(sub(rk[i].o, C.p), C.f), i};
        qsort(od, BELT, sizeof *od, farther);
        for (int e = 0; e < BELT; e++) {
            int i = od[e].i;
            float far = ss(330.0f, 190.0f, od[e].d);   /* (they come out of the dark) */
            rock(rk[i].o, rk[i].r, rk[i].k, rk[i].axis, rk[i].a0 + rk[i].w * (t - F_BELT), rk[i].tu, &l, (1.0f - thin) * far);
        }
        flat_draw(t_rock, SDL_BLENDMODE_BLEND);
        specks(t, was, 0.55f * (1.0f - thin));
    }
    film_layer(film);
    black(1.0f - ss(F_BELT - F_LAST, F_BELT - F_LAST + 0.5f, s));
}

/* ------------------------------------------------------------------ night on the town; far above it the seal, its four lights going out (the town: the film's) */
static void gate_shot(float t, SDL_Texture *film) {
    const float bar_ = 1.7143f, beat = 0.42857f;
    float u = t - F_GATE, T = F_STIR - F_GATE, lv = 0.85f * ss(0.0f, 1.0f, (u - 0.4f) / 1.4f), m[4];
    float pitch = mix(7.6f, 9.6f, ss(0.0f, T, u)) * PI / 180.0f, yaw = mix(-2.2f, 2.2f, u / T) * PI / 180.0f;
    C.p = v3(0, 0, 0);
    face(v3(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch)), v3(0, 1, 0));
    dome(0.80f, 208.0f, 22.0f); stars(0.95f);
    {                                            /* what light the night has, low over the houses */
        const float h = (float)C.h / 270.0f;
        SDL_Vertex v[4] = {{{0, 70.0f * h}, {0.0f, 0.0f, 0.05f, 0.0f}, {0, 0}}, {{(float)C.w, 70.0f * h}, {0.0f, 0.0f, 0.05f, 0.0f}, {0, 0}}, {{(float)C.w, 170.0f * h}, {0.20f, 0.165f, 0.33f, 0.95f}, {0, 0}}, {{0, 170.0f * h}, {0.20f, 0.165f, 0.33f, 0.95f}, {0, 0}}};
        const int id[6] = {0, 1, 2, 0, 2, 3};
        look_mode(SDL_BLENDMODE_BLEND);
        SDL_RenderGeometry(R, NULL, v, 4, id, 6);
    }
    for (int k = 0; k < 4; k++) m[k] = (u > 0.6f ? 1.0f - ss(0.0f, 1.0f, (u - (bar_ + beat * 2.0f * (float)k)) / 0.25f) : 1.0f) * fminf(1.0f, lv * 1.25f);
    float el = 17.4f * PI / 180.0f, D = 108.0f;
    V3 o = v3(0, D * sinf(el), D * cosf(el)), X = v3(1, 0, 0), Z = v3(0, 0, 1);
    float dk = ss(0.0f, 1.0f, (u - bar_) / (T - bar_));
    if (dk > 0.0f) {                             /* the dark in it, spreading */
        band(o, X, Z, 0.0f, 40.0f * (0.12f + 0.72f * dk), 0, 2.0f * PI, (Rgb){0.012f, 0.0f, 0.03f}, 0.55f + 0.45f * dk);
        flat_draw(NULL, SDL_BLENDMODE_BLEND);
    }
    seal(o, X, Z, 40.0f, u + 5.0f, 1.0f, lv, m);
    film_layer(film);
    black(1.0f - ss(0.0f, 0.5f, u));
}

/* ------------------------------------------------------------------ their pictures */
static void nine_all(TourPic *q, int keep) {     /* the whole of a picture in the game's colours; keep: how clear it is, as it is */
    for (int y = 0; y < q->h; y++)
        for (int x = 0; x < q->w; x++) {
            uint32_t *c = &q->px[y * q->w + x];
            *c = (nine((float)(*c >> 16 & 255) / 255.0f, (float)(*c >> 8 & 255) / 255.0f, (float)(*c & 255) / 255.0f, x, y) & 0xFFFFFFu) | (keep ? *c & 0xFF000000u : 0xFF000000u);
        }
}
static int made_up(SpacePics *s) {               /* the first world, its clouds and cracks; the sky; rocks */
    if (!parma_make(&s->parma[0], &s->pcloud[0], 1024) || !neb_make(&s->neb) || !rock_make(&s->rock)) return 0;
    for (int i = 0; i < 3; i++) if (!crack_make(&s->crack[i], 512, 0.018f + 0.024f * (float)i)) return 0;
    for (int i = 1; i < 3; i++) if (!shrink(&s->parma[i], &s->parma[i - 1], 2) || !shrink(&s->pcloud[i], &s->pcloud[i - 1], 2)) return 0;
    for (int i = 1; i < 3; i++) {
        nine_all(&s->parma[i], 0);
        for (int y = 0; y < s->pcloud[i].h; y++)
            for (int x = 0; x < s->pcloud[i].w; x++) {
                uint32_t *q = &s->pcloud[i].px[y * s->pcloud[i].w + x];
                *q = (*q >> 24) > (unsigned)(BAYER[y & 3][x & 3] * 16 + 8) ? 0xFFFFFFFFu : 0x00FFFFFFu;
            }
    }
    rocks_make();
    return 1;
}
static int from_the_game(SpacePics *s, const TourPics *p) {   /* its maps, in its colours again at each size; and the flight's fire and clouds so */
    for (int w = 0; w < 2; w++)
        for (int i = 0; i < 4; i++) {
            const int n = 4 << i;
            TourPic *m = &s->map[w][i], *l = &s->live[i];
            if (p->ww[w] / n < 32 || !shrink565(m, p->world[w], p->ww[w], p->wh[w], n)) return 0;
            if (w == 0) {                        /* (Motavia as it was: its sand green) */
                if (!pic(l, m->w, m->h)) return 0;
                for (int y = 0; y < m->h; y++)
                    for (int x = 0; x < m->w; x++) {
                        uint32_t c = m->px[y * m->w + x];
                        float r = (float)(c >> 16 & 255) / 255.0f, g = (float)(c >> 8 & 255) / 255.0f, b = (float)(c & 255) / 255.0f, v = 0.35f * r + 0.5f * g + 0.15f * b;
                        l->px[y * m->w + x] = b > r + 0.05f ? nine(r, g, b, x, y) : nine(v * 0.52f, v * 1.02f, v * 0.50f, x, y);
                    }
            }
            nine_all(m, 0);
        }
    for (int f = 0; f < 2; f++)                  /* the star's fire, two sizes */
        for (int i = 0; i < 2; i++) {
            if (!shrink(&s->fire[f][i], &p->fire[i], f ? 2 : 4)) return 0;
            nine_all(&s->fire[f][i], 1);
        }
    for (int i = 0; i < 3; i++)                  /* the clouds, three */
        for (int f = 0; f < 3; f++) {
            TourPic *q = &s->puff[i][f];
            if (!shrink(q, &p->puff[i], 2 << f)) return 0;
            for (int k = 0; k < q->w * q->h; k++) {
                float a = (float)(q->px[k] >> 24) / 255.0f, th = ((float)BAYER[k / q->w & 3][k % q->w & 3] + 0.5f) / 16.0f;
                q->px[k] = (q->px[k] & 0xFFFFFFu) | (a > 0.12f + 0.62f * th ? 0xFF000000u : 0u);
            }
            nine_all(q, 1);
        }
    way_bends(&w_worlds, WORLDS_WAY, (int)(sizeof WORLDS_WAY / sizeof WORLDS_WAY[0]));
    way_bends(&w_algo, ALGO_WAY, (int)(sizeof ALGO_WAY / sizeof ALGO_WAY[0]));
    C.w = 480; C.h = 270; C.cx = 240.0f; C.cy = 135.0f; C.foc = 270.0f * 1.18f;
    last_make(&s->map[0][0]);
    return 1;
}
int space_make(SpacePics *s, const TourPics *p, int part) {
    return part == 0 ? title_make(s) : part == 1 ? made_up(s) : from_the_game(s, p);
}
int space_shot(double t) {
    static const struct { float t0, t1; int what; } ON[] = {{0.0f, F_SUN, 1}, {F_SEAL, F_TITLE, 2}, {F_TITLE, F_SLIDE, 1}, {F_ALGO, F_DAY + 0.90f, 1}, {F_PARMA, F_FIRE + 0.10f, 2}, {F_GATE, F_STIR, 2}};
    for (size_t i = 0; i < sizeof ON / sizeof ON[0]; i++) if (t >= (double)ON[i].t0 && t < (double)ON[i].t1) return ON[i].what;
    return 0;
}
void space_draw(const SDL_FRect *at, double now, SDL_Texture *film) {
    float t = (float)now;
    SDL_Rect port = {(int)at->x, (int)at->y, (int)at->w, (int)at->h};
    SDL_SetRenderViewport(R, &port);
    C.w = port.w; C.h = port.h;
    C.cx = (float)C.w / 2.0f; C.cy = (float)C.h / 2.0f;
    C.foc = TF * fminf((float)C.h / TITLE_H, (float)C.w / TITLE_W);
    look_mode(SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(R, 0, 0, 0, 255);
    SDL_RenderFillRect(R, NULL);
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);
    if (t >= F_AGES && t < F_TITLE) { ages_shot(t, film); bars(1.0f - ss(F_LIFT + 0.6f, F_TITLE - 0.2f, t)); }
    else if (t >= F_TITLE && t < F_CARDS) title_shot(t);
    else {
        SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP);
        if (t < F_SEAL) sun_shot(t, film);
        else if (t < F_WORLDS) seal_shot(t, film);
        else if (t < F_AGES) worlds_shot(t);
        else if (t < F_PARMA) algo_shot(t, film);
        else if (t < F_BELT) parma_shot(t, film);
        else if (t < F_GATE) last_shot(t, film);
        else gate_shot(t, film);
        bars(1.0f);
    }
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
    SDL_SetRenderViewport(R, NULL);
}

static SDL_Texture *up_near(const uint32_t *px, int w, int h) {   /* (its pixels stay pixels, and only their edges are smoothed) */
    SDL_Texture *t = px ? SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h) : NULL;
    if (t) { SDL_UpdateTexture(t, NULL, px, w * 4); SDL_SetTextureScaleMode(t, SDL_SCALEMODE_PIXELART); }
    return t;
}
typedef struct { SDL_Texture **t; TourPic *p; } Up;
#define UPS 40
static int ups(Up *u, SpacePics *s) {            /* which texture is which picture (s NULL: only the textures) */
    int n = 0;
#define UP(tex, pic_) (u[n].t = &(tex), u[n++].p = s ? &(pic_) : NULL)
    UP(t_csky, s->canvas[0]); UP(t_cbig, s->canvas[1]); UP(t_csmall, s->canvas[2]);
    for (int i = 0; i < 4; i++) { UP(t_pix[0][i], s->map[0][i]); UP(t_pix[1][i], s->map[1][i]); UP(t_live[i], s->live[i]); }
    for (int i = 0; i < 3; i++) { UP(t_parma[i], s->parma[i]); UP(t_pcloud[i], s->pcloud[i]); UP(t_crack[i], s->crack[i]); }
    for (int i = 0; i < 3; i++) for (int f = 0; f < 3; f++) UP(t_pp[i][f], s->puff[i][f]);
    for (int f = 0; f < 2; f++) for (int i = 0; i < 2; i++) UP(t_fpx[f][i], s->fire[f][i]);
    UP(t_neb, s->neb); UP(t_rock, s->rock);
#undef UP
    return n;
}
void space_free(SpacePics *s) {
    Up u[UPS];
    int n = ups(u, s);
    for (int i = 0; i < n; i++) { free(u[i].p->px); u[i].p->px = NULL; }
}
int space_begin(SDL_Renderer *r, const TourPics *p, SpacePics *s) {
    Up u[UPS];
    if (!tour_begin(r, p)) return 0;
    int n = ups(u, s), ok = 1;
    for (int i = 0; i < n; i++) ok &= (*u[i].t = up_near(u[i].p->px, u[i].p->w, u[i].p->h)) != NULL;
    t_title = up_near(s->title, TITLE_W, TITLE_H); t_logo = up_near(s->logo, TITLE_W, TITLE_H);
    if (!ok || !t_title || !t_logo) { space_done(); return 0; }
    /* the pole the sky goes round: over the ruins, a little under the picture's middle */
    lift(F_AGES);
    lift_pole = unit(add(C.f, mul(C.u, -17.0f / 270.0f / 1.18f)));
    trails_make(lift_pole);
    return 1;
}
void space_done(void) {
    Up u[UPS];
    int n = ups(u, NULL);
    for (int i = 0; i < n; i++) { if (*u[i].t) SDL_DestroyTexture(*u[i].t); *u[i].t = NULL; }
    if (t_title) SDL_DestroyTexture(t_title);
    if (t_logo) SDL_DestroyTexture(t_logo);
    t_title = t_logo = NULL;
    tour_done();
}
