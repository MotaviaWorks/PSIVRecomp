/*
 * The opening, all of it in space: see legend.h. (Goes on from voyage.c, as that does from filmspace.c and tour.c.)
 */
#include "legend.h"
#include "voyage.c"

/* ------------------------------------------------------------------ the song's time */
#define BEAT 0.4285714f
#define FIRST 0.0246f                            /* (its first beat) */
static float beats(float t) { return (t - FIRST) / BEAT; }
static float since(float t, float every) { float b = beats(t) / every; return (b - floorf(b)) * every * BEAT; }   /* s: since the last beat (every 2: of two ...) */
static float hit(float t, float every, float fall) { return expf(-since(t, every) * fall); }
static Rgb mul3(Rgb a, float k) { return (Rgb){a.r * k, a.g * k, a.b * k}; }
static Rgb mixc(Rgb a, Rgb b, float u) { return (Rgb){mix(a.r, b.r, u), mix(a.g, b.g, u), mix(a.b, b.b, u)}; }

/* ------------------------------------------------------------------ clouds, many at once: dark ones and fire, the farthest first
 * One picture holds the three of them in three sizes. What is solid of one hides what is behind it; the rest is light. */
enum { PF = 6400 };
static struct { float x, y, r, z, gx, gy; SDL_FColor c; uint8_t k; } pf_[PF];
static struct { V3 at; float much; } pl_;        /* what lights them: where it is, and how much darker their other side */
static int npf;
static SDL_Texture *t_many;
static void pf_put(V3 at, float r, uint32_t k, Rgb c, float a, float solid) {
    float x, y, z;
    if (npf >= PF || a <= 0.006f || !project(at, &x, &y, &z) || z < 1.0f) return;
    float px = r * C.foc / z;
    a = fminf(1.0f, a) * ss(0.35f, 1.5f, z / r);   /* (one we go through) */
    if (a <= 0.006f || x + px < 0 || y + px < 0 || x - px > (float)C.w || y - px > (float)C.h) return;
    V3 d = unit(sub(pl_.at, at));
    float g = a * (1.0f - 0.45f * pl_.much * dot(d, C.f));   /* (and what is lit from behind is dark to us) */
    pf_[npf].gx = pl_.much * dot(d, C.r); pf_[npf].gy = -pl_.much * dot(d, C.u);
    pf_[npf].x = x; pf_[npf].y = y; pf_[npf].r = px; pf_[npf].z = z; pf_[npf].k = (uint8_t)(k % 24);
    pf_[npf++].c = (SDL_FColor){c.r * g, c.g * g, c.b * g, a * solid};
}
static int pf_far(const void *a, const void *b) { float x = pf_[*(const short *)a].z, y = pf_[*(const short *)b].z; return x < y ? 1 : x > y ? -1 : 0; }
static void pf_draw(void) {
    static short o[PF];
    static SDL_Vertex v[PF * 4];
    static int id[PF * 6];
    int n = 0, q = 0;
    for (int i = 0; i < npf; i++) o[i] = (short)i;
    qsort(o, (size_t)npf, sizeof *o, pf_far);
    for (int i = 0; i < npf; i++) {
        int e = o[i], im = pf_[e].k % 3, way_ = pf_[e].k / 3;
        float x = pf_[e].x, y = pf_[e].y, r = pf_[e].r, wide = 2.0f * r / (1.5f * S_());
        int f = wide > 90.0f ? 0 : wide > 44.0f ? 1 : 2;
        const float N = (float)(128 >> f), u0 = f ? 128.0f : 0.0f, v0 = (float)(im * 128 + (f == 2 ? 64 : 0));
        for (int c = 0; c < 4; c++) {
            float a = c & 1 ? 1.0f : 0.0f, b = c & 2 ? 1.0f : 0.0f, m, l = fmaxf(0.10f, 1.0f + pf_[e].gx * (a * 2.0f - 1.0f) + pf_[e].gy * (b * 2.0f - 1.0f));
            v[n + c].position.x = x + (a * 2.0f - 1.0f) * r; v[n + c].position.y = y + (b * 2.0f - 1.0f) * r;
            if (way_ & 1) a = 1.0f - a;
            if (way_ & 2) b = 1.0f - b;
            if (way_ & 4) { m = a; a = b; b = m; }
            v[n + c].tex_coord.x = (u0 + a * N) / 192.0f; v[n + c].tex_coord.y = (v0 + b * N) / 384.0f;
            v[n + c].color = (SDL_FColor){pf_[e].c.r * l, pf_[e].c.g * l, pf_[e].c.b * l, pf_[e].c.a};
        }
        id[q++] = n; id[q++] = n + 1; id[q++] = n + 3; id[q++] = n; id[q++] = n + 3; id[q++] = n + 2;
        n += 4;
    }
    SDL_SetTextureBlendMode(t_many, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    if (q) SDL_RenderGeometry(R, t_many, v, n, id, q);
    npf = 0; pl_.much = 0.0f;
}
static SDL_Texture *many_make(const SpacePics *s) {
    static uint32_t px[384 * 192];
    memset(px, 0, sizeof px);
    for (int i = 0; i < 3; i++)
        for (int f = 0; f < 3; f++) {
            const TourPic *q = &s->puff[i][f];
            int x0 = f ? 128 : 0, y0 = i * 128 + (f == 2 ? 64 : 0);
            if (!q->px || q->w != 128 >> f) return NULL;
            for (int y = 0; y < q->h; y++) for (int x = 0; x < q->w; x++) if (q->px[y * q->w + x] >> 24 > 127) px[(y + y0) * 192 + x + x0] = q->px[y * q->w + x] | 0xFF000000u;
        }
    return up_near(px, 192, 384);
}

/* a streak of light between two places, in with the lights (glow_quad's): w of the title's pixels to each side */
static void streak(V3 from, V3 to, float w, Rgb c, float a) {
    float x0, y0, z0, x1, y1, z1;
    if (a <= 0.004f || fn_ + 4 > FLAT_V || !project(from, &x0, &y0, &z0) || !project(to, &x1, &y1, &z1) || z0 < 0.5f || z1 < 0.5f) return;
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    w *= S_();
    if (l < 1e-3f) { dx = 1; dy = 0; } else { dx /= l; dy /= l; }
    int b = fn_;
    for (int e = 0; e < 4; e++) {
        SDL_Vertex *q = &fv[fn_++];
        float s = e & 1 ? 1.0f : -1.0f, h = e & 2 ? 1.0f : 0.0f;
        q->position.x = (h > 0.5f ? x1 + dx * w : x0 - dx * w) - dy * w * s; q->position.y = (h > 0.5f ? y1 + dy * w : y0 - dy * w) + dx * w * s;
        q->tex_coord.x = h; q->tex_coord.y = e & 1 ? 1.0f : 0.0f;
        q->color = (SDL_FColor){c.r, c.g, c.b, c01(a)};
    }
    fi[fk++] = b; fi[fk++] = b + 1; fi[fk++] = b + 3; fi[fk++] = b; fi[fk++] = b + 3; fi[fk++] = b + 2;
}
/* a line through places, soft to its sides: w of the screen's pixels to each */
static void ribbon(const V3 *p, const float *a, int n, float w, Rgb c) {
    float X0 = 0, Y0 = 0, x[2], y[2], z;
    int was = 0;
    if (fn_ + n * 2 > FLAT_V) return;
    for (int i = 0; i < n; i++) {
        int ok = project(p[i], &x[0], &y[0], &z) && z > 0.5f, j = i < n - 1 ? i + 1 : i;
        if (i == n - 1) { x[1] = 2 * x[0] - X0; y[1] = 2 * y[0] - Y0; } else ok &= project(p[j], &x[1], &y[1], &z) && z > 0.5f;
        float dx = x[1] - (was ? X0 : x[0]), dy = y[1] - (was ? Y0 : y[0]), l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-4f) { dx = 1; dy = 0; l = 1; }
        for (int e = 0; e < 2; e++) {
            SDL_Vertex *q = &fv[fn_++];
            float s = e ? 1.0f : -1.0f;
            q->position.x = x[0] - dy / l * w * s; q->position.y = y[0] + dx / l * w * s;
            q->tex_coord.x = 0.5f; q->tex_coord.y = e ? 1.0f : 0.0f;
            q->color = (SDL_FColor){c.r, c.g, c.b, c01(a[i])};
        }
        if (was && ok) { int b = fn_ - 4; fi[fk++] = b; fi[fk++] = b + 1; fi[fk++] = b + 3; fi[fk++] = b; fi[fk++] = b + 3; fi[fk++] = b + 2; }
        was = ok; X0 = x[0]; Y0 = y[0];
    }
}
static void light_at(V3 at, float r, Rgb c, float a) {   /* r of the title's pixels */
    float x, y, z;
    if (project(at, &x, &y, &z) && z > 0.5f) glow_quad(x, y, r * S_(), c, a);
}

/* the dark's colours, by how much of the star's light is on it */
static Rgb gloom(float v) {
    static const Rgb P[6] = {{0.012f, 0.004f, 0.034f}, {0.060f, 0.018f, 0.130f}, {0.180f, 0.050f, 0.270f}, {0.500f, 0.130f, 0.270f}, {0.980f, 0.440f, 0.160f}, {1.0f, 0.860f, 0.520f}};
    v = c01(v) * 4.999f;
    return mixc(P[(int)v], P[(int)v + 1], v - (float)(int)v);
}
/* ------------------------------------------------------------------ the struggle: the dark closing on the worlds, and the light
 * Algol where it always is; the worlds in a row from it; the dark a great jaw round them, coming from the right. */
#define L_STRUGGLE F_FLARE
#define L_BLAZE 6.882f                           /* the song's fifth bar: the light has it */
enum { JAW = 34, JAW_P = 54 };
static const V3 S_AT[3] = {{152.0f, -34.0f, -70.0f}, {262.0f, 34.0f, -20.0f}, {368.0f, -22.0f, 50.0f}};
static float jaw_r(int j) { float q = (float)j / (JAW - 1) * 2.0f - 1.0f; return (66.0f + 44.0f * rnd((uint32_t)j, 2101)) * (1.0f - 0.42f * q * q); }
static V3 jaw_at(int j, float w) {               /* w: s from L_STRUGGLE */
    float q = (float)j / (JAW - 1) * 2.0f - 1.0f, grip = ss(0.2f, 5.6f, w), back = ss(5.1f, 7.6f, w);
    float th = q * mix(78.0f, 142.0f, grip) * PI / 180.0f, r = mix(455.0f, 232.0f, grip) + 90.0f * back;
    r *= 1.0f + 0.07f * sinf(w * 0.9f + (float)j * 1.7f) + 0.10f * (rnd((uint32_t)j, 2103) - 0.5f);
    float z = (j % 3 == 0 ? -96.0f : j % 3 == 1 ? 60.0f : 190.0f) + 60.0f * (rnd((uint32_t)j, 2105) - 0.5f);
    return v3(292.0f + r * cosf(th), 0.80f * r * sinf(th) + 8.0f, z);
}
static float bolt_(float t, int e) {             /* lightning on the beat (e 0) and off it (1) */
    float s = since(t + (e ? BEAT * 0.5f : 0.0f), 1.0f);
    return expf(-s * 11.0f) * (s < 0.05f || s > 0.085f ? 1.0f : 0.25f) + 0.55f * expf(-fabsf(s - 0.17f) * 26.0f);
}
static int bolt_in(float t, int e) { return (int)(hash2((int)floorf(beats(t + (e ? BEAT * 0.5f : 0.0f))), e, 2111) % (JAW - 4)) + 2; }
static void jagged(V3 a, V3 b, uint32_t salt, float w, Rgb c, float al) {
    V3 p[15];
    float how[15], l = len(sub(b, a));
    for (int i = 0; i < 15; i++) {
        float q = (float)i / 14.0f, off = (i == 0 || i == 14) ? 0.0f : l * 0.075f;
        p[i] = add(blend(a, b, q), v3(off * (rnd(salt * 16 + (uint32_t)i, 2121) * 2.0f - 1.0f), off * (rnd(salt * 16 + (uint32_t)i, 2122) * 2.0f - 1.0f), off * (rnd(salt * 16 + (uint32_t)i, 2123) * 2.0f - 1.0f)));
        how[i] = al * (0.55f + 0.45f * rnd(salt * 16 + (uint32_t)i, 2124));
    }
    line3(p, how, 15, w * S_(), c);
}
static float blaze_r(float w) { w -= L_BLAZE - L_STRUGGLE; return w <= 0.0f ? 0.0f : SUN_R + 980.0f * (1.0f - expf(-1.15f * w)); }   /* how far the light has come */
static void struggle_shot(float t) {
    float w = t - L_STRUGGLE, wb = t - L_BLAZE, grip = ss(0.2f, 5.6f, w), lit = wb < 0.0f ? 1.0f - 0.45f * grip : 1.0f + 0.9f * expf(-1.6f * wb);
    V3 eye = v3(mix(30.0f, 150.0f, ss(0.0f, 8.6f, w)), mix(86.0f, 26.0f, ss(0.0f, 7.0f, w)), mix(-610.0f, -505.0f, ss(0.0f, 5.2f, w)) - 60.0f * ss(5.1f, 8.6f, w));
    look_at(eye, v3(mix(175.0f, 205.0f, ss(0.0f, 6.0f, w)), 6.0f, 0.0f), mix(-4.0f, 5.0f, ss(0.0f, 8.6f, w)));
    if (wb > 0.0f) shake(t, 0.022f * expf(-wb * 2.2f)); else shake(t, 0.0035f * grip * hit(t, 1.0f, 7.0f));
    dome(0.80f, 205.0f, 14.0f); stars(0.9f);
    star_fire(t * 1.4f + 2.0f, 1);
    float x, y, z;
    if (project(v3(0, 0, 0), &x, &y, &z)) {      /* its light over it all */
        float px = SUN_R * C.foc / z;
        spot(x, y, px * 6.5f, (Rgb){1.0f, 0.50f, 0.16f}, 0.30f * lit);
        if (wb > 0.0f) { spot(x, y, px * (5.0f + 4.0f * c01(wb)), (Rgb){1.0f, 0.86f, 0.56f}, 0.95f * expf(-0.8f * wb)); }
    }
    /* the worlds between them */
    for (int i = 2; i >= 0; i--) {
        V3 sun = mul(S_AT[i], -1.0f);
        Globe g = i == 0 ? g_parma(S_AT[i], 19.0f, sun, t) : i == 1 ? g_motavia(S_AT[i], 18.0f, sun, t) : g_dezolis(S_AT[i], 17.0f, sun, t);
        g.day = fminf(1.5f, 1.05f * lit * (1.0f - 0.55f * grip * (wb < 0.0f ? 1.0f : expf(-3.0f * wb))));
        globe(&g);
    }
    /* the dark: great lobes of cloud, each lit from the star's side, and from inside as it lightens */
    V3 mid_[JAW], fl[2] = {jaw_at(bolt_in(t, 0), w), jaw_at(bolt_in(t, 1), w)};
    float I[2] = {bolt_(t, 0) * (0.6f + 0.6f * grip), bolt_(t, 1) * (0.35f + 0.6f * grip)}, ring = blaze_r(w);
    if (wb > 0.15f) I[0] = I[1] = 0.0f;
    for (int j = 0; j < JAW; j++) mid_[j] = jaw_at(j, w);
    pl_.at = v3(0, 0, 0); pl_.much = 0.62f;
    for (int j = 0; j < JAW; j++) {
        float r = jaw_r(j) * (0.80f + 0.25f * grip);
        V3 to = unit(mul(mid_[j], -1.0f)), ax = any_way((uint32_t)j, 2131);
        for (int e = 0; e < JAW_P; e++) {
            uint32_t k = (uint32_t)(j * 64 + e);
            V3 d = spin(any_way(k, 2141), ax, w * (0.10f + 0.16f * rnd(k, 2143)));
            float out = 0.35f + 0.72f * sqrtf(rnd(k, 2144)), pr = r * (0.34f + 0.30f * rnd(k, 2145));
            V3 at = add(mid_[j], mul(v3(d.x, d.y * 0.86f, d.z), r * out));
            float face_ = fmaxf(0.0f, 0.5f + 0.5f * dot(d, to)), far = len(at), fall = 1.0f / (1.0f + far * far / (380.0f * 380.0f)), hue = rnd(k, 2146);
            Rgb c = gloom(0.05f + 0.15f * out * (0.5f + 0.5f * d.y) + 1.12f * powf(face_, 2.6f) * ss(0.35f, 1.0f, out) * fall * fminf(lit, 1.15f) + 0.02f * (hue - 0.5f));
            for (int q = 0; q < 2; q++) if (I[q] > 0.01f) { V3 o = sub(at, fl[q]); float m = I[q] * expf(-dot(o, o) / (118.0f * 118.0f)) * (1.25f - 0.6f * out); c.r += 0.62f * m; c.g += 0.42f * m; c.b += 1.05f * m; }
            float a = 0.97f, solid = 1.0f;
            if (ring > far) {                    /* the light has reached it: it burns, and is gone */
                float in = -logf(fmaxf(0.02f, 1.0f - (far - SUN_R) / 980.0f)) / 1.15f, age = fmaxf(0.0f, wb - in) * (0.8f + 0.7f * rnd(k, 2147)), h = expf(-2.6f * age);
                static const Rgb HOT[5] = {{1.0f, 0.97f, 0.84f}, {1.0f, 0.70f, 0.26f}, {0.86f, 0.26f, 0.10f}, {0.34f, 0.07f, 0.14f}, {0.09f, 0.025f, 0.10f}};
                float q = age < 0.10f ? age / 0.10f : age < 0.24f ? 1.0f + (age - 0.10f) / 0.14f : age < 0.42f ? 2.0f + (age - 0.24f) / 0.18f : 3.0f + c01((age - 0.42f) / 0.30f);
                q = fminf(q, 3.999f);
                c = mul3(mixc(HOT[(int)q], HOT[(int)q + 1], q - (float)(int)q), 0.80f + 0.20f * hue);
                if (age > 0.24f) { c.r += 0.34f * powf(face_, 3.0f) * ss(0.4f, 1.0f, out); c.g += 0.12f * powf(face_, 3.0f) * ss(0.4f, 1.0f, out); }   /* (its edge still glows) */
                at = add(at, mul(unit(at), 95.0f * age));
                pr *= fmaxf(0.05f, 1.05f - 0.70f * age * (0.7f + 0.6f * hue)); a = 0.97f * (1.0f - ss(0.30f, 0.72f + 0.36f * hue, age)); solid = 0.94f - 0.5f * h;
            }
            pf_put(at, pr, k * 7u, c, a, solid);
        }
    }
    pf_draw();
    for (int q = 0; q < 2; q++) if (I[q] > 0.12f) {   /* the lightning itself */
        int j = bolt_in(t, q);
        uint32_t s = (uint32_t)floorf(beats(t) * 2.0f) * 4u + (uint32_t)q;
        V3 a = add(mid_[j], mul(any_way(s, 2151), jaw_r(j) * 0.9f)), b = add(mid_[j + (j & 1 ? 2 : -2)], mul(any_way(s, 2153), jaw_r(j) * 0.6f));
        jagged(a, b, s, 0.55f, (Rgb){0.90f, 0.82f, 1.0f}, fminf(1.0f, I[q] * 1.5f));
        jagged(blend(a, b, 0.42f), add(blend(a, b, 0.6f), mul(any_way(s, 2157), 90.0f)), s + 2u, 0.35f, (Rgb){0.80f, 0.70f, 1.0f}, fminf(1.0f, I[q] * 0.9f));
        flat_draw(NULL, SDL_BLENDMODE_ADD);
    }
    /* what the light sends against it, on the beats */
    int now = (int)floorf(beats(t));
    for (int b = now - 2; b <= now; b++) {
        float s = t - (FIRST + (float)b * BEAT), at_ = (float)b * BEAT + FIRST;
        if (at_ < L_STRUGGLE + 0.8f || at_ > L_BLAZE - 0.3f) continue;
        for (int e = 0; e < 2; e++) {
            int j = (int)(hash2(b, e, 2163) % JAW);
            V3 to = sub(mid_[j], mul(unit(mid_[j]), jaw_r(j) * 0.8f)), from = mul(unit(to), SUN_R * 1.02f);
            float s1 = s - 0.10f * (float)e, h = c01(s1 / 0.26f), tail = c01((s1 - 0.13f) / 0.26f), x1, y1, z1;
            if (s1 <= 0.0f) continue;
            if (tail < 1.0f) {
                streak(blend(from, to, tail), blend(from, to, h), 2.6f, (Rgb){1.0f, 0.50f, 0.16f}, 0.55f);
                streak(blend(from, to, tail), blend(from, to, h), 0.9f, (Rgb){1.0f, 0.95f, 0.76f}, 1.0f);
            }
            if (s1 > 0.24f && project(to, &x1, &y1, &z1)) {
                float g = expf(-(s1 - 0.24f) * 6.5f), px = C.foc / z1;
                glow_quad(x1, y1, px * (46.0f + 40.0f * (1.0f - g)), (Rgb){1.0f, 0.52f, 0.18f}, 0.75f * g);
                glow_quad(x1, y1, px * 20.0f, (Rgb){1.0f, 0.95f, 0.80f}, g);
            }
        }
        flat_draw(t_glow, SDL_BLENDMODE_ADD);
    }
    if (wb > 0.0f && wb < 2.6f) {                /* what is left of it, blown away */
        for (uint32_t i = 0; i < 260; i++) {
            V3 at = mid_[i % JAW], d = unit(add(unit(at), mul(any_way(i, 2171), 0.5f)));
            float far = len(at), in = -logf(fmaxf(0.02f, 1.0f - (far - SUN_R) / 980.0f)) / 1.15f, age = wb - in - 0.25f * rnd(i, 2173);
            if (age <= 0.0f || age > 1.5f) continue;
            at = add(add(at, mul(any_way(i, 2175), jaw_r((int)(i % JAW)))), mul(d, 260.0f * (1.0f - expf(-1.4f * age))));
            streak(sub(at, mul(d, 26.0f * expf(-1.4f * age) + 2.0f)), at, 0.8f, age < 0.4f ? (Rgb){1.0f, 0.82f, 0.46f} : (Rgb){1.0f, 0.42f, 0.16f}, 1.0f - age / 1.5f);
        }
        flat_draw(t_glow, SDL_BLENDMODE_ADD);
    }
    if (wb > 0.0f && ring < 960.0f) {            /* the light going out from it */
        V3 X = unit(v3(1.0f, 0.10f, 0.05f)), Y = unit(v3(-0.05f, 0.30f, 0.95f));
        float ra = expf(-1.0f * wb);
        const float r_[6] = {ring * 0.55f, ring * 0.78f, ring * 0.92f, ring * 0.975f, ring, ring * 1.012f}, a_[6] = {0.0f, 0.10f * ra, 0.30f * ra, 0.70f * ra, ra, 0.0f};
        static const Rgb C_[6] = {{1.0f, 0.40f, 0.10f}, {1.0f, 0.46f, 0.14f}, {1.0f, 0.62f, 0.26f}, {1.0f, 0.84f, 0.52f}, {1.0f, 0.97f, 0.84f}, {1.0f, 0.97f, 0.84f}};
        wave(v3(0, 0, 0), X, Y, r_, a_, C_, 6);
        flat_draw(NULL, SDL_BLENDMODE_ADD);
    }
    white(1.0f - ss(0.0f, 0.55f, w));
    if (wb > -0.05f) white(wb < 0.0f ? 0.8f * (1.0f + wb / 0.05f) : 0.8f * (1.0f - ss(0.0f, 0.55f, wb)));
    white(ss(F_SEAL - 0.85f, F_SEAL, t));
}

/* ------------------------------------------------------------------ the vanquished, sent up to the heavens; and the seal closed on them */
static void cast_shot(float t) {
    float u = (t - F_SEAL) * 6.05f / (F_WORLDS - F_SEAL), up = ss(0.0f, 1.0f, (u - 1.0f) / 3.0f), close = ss(0.0f, 1.0f, (u - 4.2f) / 0.8f);
    float pitch = mix(-17.0f, 19.0f, up) * PI / 180.0f, yaw = mix(-3.0f, 2.0f, c01(u / 6.0f)) * PI / 180.0f;
    C.p = v3(0, 0, 0);
    face(v3(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch)), v3(0.02f - 0.02f * up, 1, 0));
    dome(0.30f + 0.55f * up, 214.0f, 12.0f); stars(0.55f + 0.4f * up);
    float el = 26.0f * PI / 180.0f, D = mix(150.0f, 106.0f, ss(2.0f, 5.0f, u));
    V3 o = v3(0, D * sinf(el), D * cosf(el)), base = v3(0.0f, -46.0f, 112.0f);
    /* the world it goes up from: its edge, dawn along it */
    {
        const float RW = 420.0f;
        Globe g = g_parma(v3(0.0f, -RW - 74.0f, 20.0f), RW, unit(v3(-0.55f, 0.02f, 0.83f)), t * 0.5f);
        g.k *= 3.0f; g.ck *= 3.0f; g.day = 0.9f; g.up = v3(0.1f, 0.92f, 0.38f);
        globe(&g);
    }
    /* light rising with it */
    float x, y, z, col = ss(0.0f, 0.9f, u) * (1.0f - ss(4.6f, 5.2f, u));
    for (int i = 0; i < 34; i++) {
        float q = (float)i / 33.0f, lead = ss(0.0f, 1.0f, (u * 0.42f - q) * 5.0f + 1.0f);
        if (!project(blend(base, o, q), &x, &y, &z)) continue;
        spot(x, y, mix(34.0f, 20.0f, q) * C.foc / z, (Rgb){0.80f, 0.44f, 0.40f}, 0.075f * col * lead);
        spot(x, y, mix(13.0f, 8.0f, q) * C.foc / z, (Rgb){1.0f, 0.82f, 0.62f}, 0.120f * col * lead);
    }
    float a = ss(0.0f, 1.0f, (u - 2.3f) / 1.5f), m[4];
    for (int k = 0; k < 4; k++) m[k] = ss((float)(k + 1) / 5.0f - 0.05f, (float)(k + 1) / 5.0f + 0.05f, a);
    float size = 40.0f * (1.0f - 0.20f * close), in = ss(1.6f, 4.8f, u);
    if (in > 0.0f) {                             /* what is in it already */
        band(o, v3(1, 0, 0), v3(0, 0, 1), 0.0f, size * 0.50f * in, 0, 2.0f * PI, (Rgb){0.020f, 0.0f, 0.045f}, 0.92f * in);
        flat_draw(NULL, SDL_BLENDMODE_BLEND);
    }
    seal(o, v3(1, 0, 0), v3(0, 0, 1), size, u, a, 1.0f, m);
    /* the dark: a whirl of it over the world, drawn up and in */
    enum { N = 2600 };
    pl_.at = add(base, v3(0.0f, 30.0f, 6.0f)); pl_.much = 0.60f;
    for (uint32_t i = 0; i < N; i++) {
        float far = powf(rnd(i, 2201), 0.70f), r0 = 5.0f + 88.0f * far, wide = rnd(i, 2202) + rnd(i, 2203) - 1.0f, e = rnd(i, 2208);
        V3 p[2]; float s = 0.0f, h = 0.0f, r = 0.0f;
        for (int k = 0; k < 2; k++) {            /* (where it was a moment ago; where it is) */
            float v = u - (k ? 0.0f : 0.055f);
            s = c01((v + 0.30f - 1.95f * far - 0.35f * rnd(i, 2207)) / 2.75f);
            float in_ = 1.0f - ss(0.0f, 0.80f, s), th;
            h = powf(s, 2.1f); r = 1.2f + (r0 - 1.2f) * powf(in_, 1.25f);
            th = (float)(i % 3) * 2.0f * PI / 3.0f + 2.1f * logf(r0) + 0.62f * wide + 0.80f * v + 9.0f * powf(s, 1.3f);
            p[k] = add(blend(base, o, h), v3(r * cosf(th) + 2.6f * sinf(h * 7.0f - v * 2.6f) * ss(0.0f, 0.15f, h) * (1.0f - h), (1.0f - s) * (1.0f + 5.0f * (1.0f - far)) * (e - 0.4f) * 1.2f, r * sinf(th)));
        }
        if (s >= 1.0f) continue;
        float near_ = expf(-r / 15.0f), thin = mix(1.0f, 0.20f, ss(0.03f, 0.40f, h)), lit = ss(0.0f, 0.5f, u) * ss(1.0f, 0.93f, s) * (0.35f + 0.65f * rnd(i, 2206)) * thin;
        Rgb c = mixc(mixc((Rgb){0.36f, 0.20f, 0.95f}, (Rgb){0.80f, 0.26f, 0.80f}, e), (Rgb){1.0f, 0.66f, 0.50f}, 0.62f * near_ * thin);
        streak(p[0], p[1], 0.85f, c, 0.85f * lit);
        light_at(p[1], 1.0f + 0.9f * e, mixc(c, (Rgb){1, 1, 1}, 0.45f), lit);
        if (e > 0.72f) light_at(p[1], 6.0f, c, 0.16f * lit);
        if (i < 1100 && h > 0.04f) pf_put(p[1], mix(3.4f, 2.0f, ss(0.1f, 0.9f, s)) * (0.6f + 0.7f * rnd(i, 2205)), i * 5u, gloom(0.06f + 0.10f * e + 0.10f * h), ss(0.04f, 0.16f, h) * ss(0.0f, 0.06f, 1.0f - s) * 0.92f, 1.0f);
    }
    pf_draw();
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
    for (uint32_t i = 0; i < 220; i++) {         /* and sparks */
        float s = (u * 0.42f + rnd(i, 2211)) - floorf(u * 0.42f + rnd(i, 2211)), th = rnd(i, 2212) * 2.0f * PI + 6.0f * s + u, wide = mix(40.0f, 7.0f, powf(s, 0.6f)) * (0.85f + 0.3f * rnd(i, 2213));
        V3 at = add(blend(base, o, s), v3(wide * cosf(th), 0, wide * sinf(th) * 0.8f)), was = add(blend(base, o, s - 0.02f), v3(wide * cosf(th - 0.10f), 0, wide * sinf(th - 0.10f) * 0.8f));
        streak(was, at, 0.8f, (Rgb){1.0f, 0.80f, 0.46f}, 0.85f * col * ss(0.0f, 0.1f, s) * ss(1.0f, 0.9f, s) * (0.3f + 0.7f * rnd(i, 2214)));
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
    float f = expf(-(u - 4.95f) * 3.0f * (u - 4.95f) * 3.0f);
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
    white(1.0f - ss(0.0f, 0.9f, u));
    black(ss(0.0f, 1.0f, (u - 5.5f) / 0.55f));
}

/* ------------------------------------------------------------------ the years: the worlds going round, faster, till they are rings of light */
static const float YEAR_R[3] = {196.0f, 322.0f, 470.0f};
static float year_turn(float x, float long_, float *speed) {   /* how far the first has gone round x s in, and how fast */
    const float w0 = 0.9f, g = 6.2f / long_;
    float e = expf(g * x);
    *speed = w0 * e;
    return w0 * (e - 1.0f) / g;
}
static void years_shot(float t, float t0, float t1, int late) {   /* late: the first of them is no more (its belt) */
    float x = t - t0, L = t1 - t0, q = c01(x / L), speed, turn_ = year_turn(x, L, &speed);
    float el = mix(late ? 30.0f : 64.0f, late ? 58.0f : 20.0f, ss(0.0f, 1.0f, q)) * PI / 180.0f, az = (late ? 2.4f : -0.5f) + 0.55f * q, D = mix(1180.0f, late ? 1060.0f : 860.0f, ss(0.0f, 1.0f, q));
    look_at(v3(D * cosf(el) * sinf(az), D * sinf(el), -D * cosf(el) * cosf(az)), v3(0, late ? 0.0f : 20.0f * q, 0), mix(-8.0f, 6.0f, q));
    dome(0.62f, 206.0f, 14.0f);
    trails(v3(0, 1, 0), 0.05f * turn_, fminf(0.62f, 0.012f * speed), 0.95f, 1.0f, 1.0f);
    static const Rgb C_[3] = {{0.46f, 0.74f, 1.0f}, {1.0f, 0.66f, 0.32f}, {0.72f, 0.94f, 1.0f}};
    V3 X = v3(1, 0, 0), Z = v3(0, 0, 1), o = v3(0, 0, 0), at[3];
    float th[3], v[3];
    for (int i = 0; i < 3; i++) {
        float k = powf(YEAR_R[0] / YEAR_R[i], 1.5f);
        th[i] = turn_ * k + (float)i * 2.3f + (late ? 1.4f : 0.4f); v[i] = speed * k;
        at[i] = v3(YEAR_R[i] * cosf(th[i]), 0, YEAR_R[i] * sinf(th[i]));
    }
    for (int half = 0; half < 2; half++) {       /* (what is beyond the star; it; what is before it) */
        for (int i = 2; i >= 0; i--) {
            float arc_ = 0.10f + v[i] * 0.34f, full = ss(3.6f, 7.4f, arc_), near_ = len(sub(at[i], C.p)) < len(C.p) ? 1.0f : 0.0f;
            enum { NP = 200 };
            static V3 p[NP]; static float al[NP], wide[NP];
            if (arc_ > 2.0f * PI) arc_ = 2.0f * PI;
            if (late && i == 0) continue;
            for (int e = 0; e < NP; e++) {
                float f = (float)e / (NP - 1), h = th[i] - arc_ * (1.0f - f);
                p[e] = v3(YEAR_R[i] * cosf(h), 0, YEAR_R[i] * sinf(h));
                float nearer = len(C.p) - len(sub(p[e], C.p));
                al[e] = mix(f * f, 0.62f + 0.38f * f, full) * ss(-6.0f, 6.0f, half ? nearer : -nearer);
                wide[e] = al[e] * 0.42f;
            }
            ribbon(p, wide, NP, (6.0f + 7.0f * full) * S_(), C_[i]);
            ribbon(p, al, NP, (1.7f + 1.1f * full) * S_(), mixc(C_[i], (Rgb){1, 1, 1}, 0.45f));
            flat_draw(t_glow, SDL_BLENDMODE_ADD);
            if ((int)near_ == half) {
                float gone_ = ss(26.0f, 60.0f, v[i]);
                if (gone_ < 1.0f) {
                    V3 sun = mul(at[i], -1.0f);
                    Globe g = i == 0 ? g_parma(at[i], 17.0f, sun, t) : i == 1 ? g_motavia(at[i], 16.0f, sun, t) : g_dezolis(at[i], 15.0f, sun, t);
                    g.night = (Rgb){0.10f, 0.11f, 0.16f};
                    globe(&g);
                }
                light_at(at[i], 9.0f, C_[i], 0.55f); light_at(at[i], 3.0f, (Rgb){1, 1, 1}, gone_);
                flat_draw(t_glow, SDL_BLENDMODE_ADD);
            }
        }
        if (late) {                              /* the first world's way: what is left of it */
            for (uint32_t e = 0; e < 420; e++) {
                float h = ((float)e + rnd(e, 2301)) / 420.0f * 2.0f * PI + turn_ * 1.0f, r = YEAR_R[0] * (1.0f + 0.13f * (rnd(e, 2302) + rnd(e, 2303) - 1.0f)), l = v[0] * 0.030f, b = 0.35f + 0.65f * rnd(e, 2305);
                V3 p1 = v3(r * cosf(h), 9.0f * (rnd(e, 2304) - 0.5f), r * sinf(h)), p0 = v3(r * cosf(h - l), p1.y, r * sinf(h - l));
                if ((len(sub(p1, C.p)) < len(C.p)) == half) streak(l > 0.6f ? v3(r * cosf(h - 0.6f), p1.y, r * sinf(h - 0.6f)) : p0, p1, 0.75f, (Rgb){0.86f * b, 0.72f * b, 0.56f * b}, 0.85f);
            }
            flat_draw(t_glow, SDL_BLENDMODE_ADD);
        }
        if (!half) star_fire(t * 1.4f, 1);
    }
    (void)o; (void)X; (void)Z;
    black(1.0f - ss(0.0f, 0.45f, x));
}

/* ------------------------------------------------------------------ models: small ones, in the game's colours
 * Triangles, each lit at its corners; how much light there is picks one of eight colours along its material's row of a
 * little picture, pixel by pixel. They are drawn as small as the game would have (a pixel of the title's each), then as
 * large as the window is. */
enum { MT_GREY, MT_GOLD, MT_RED, MT_TEAL, MT_ALARM, MT_BLUE, MT_GLASS, MT_DEAD, MTS };
static const uint32_t RAMP[MTS][8] = {
    {0x000024, 0x242448, 0x484848, 0x6D6D6D, 0x919191, 0xB6B6B6, 0xDBDBDB, 0xFFFFFF},
    {0x240000, 0x482400, 0x6D4800, 0x916D24, 0xB69148, 0xDAB66D, 0xFFDA91, 0xFFFFDA},
    {0x240000, 0x480000, 0x6D0000, 0x912400, 0xB62424, 0xDA4824, 0xFF6D48, 0xFFB691},
    {0x004848, 0x006D6D, 0x009191, 0x00B6B6, 0x24DADA, 0x6DFFFF, 0xB6FFFF, 0xFFFFFF},
    {0x480000, 0x6D0000, 0x910000, 0xB60000, 0xDA2400, 0xFF4824, 0xFF916D, 0xFFFFDA},
    {0x000024, 0x000048, 0x24246D, 0x244891, 0x486DB6, 0x6D91DA, 0x91B6FF, 0xDADAFF},
    {0x002424, 0x004848, 0x00486D, 0x006D91, 0x2491B6, 0x6DB6DA, 0xB6FFFF, 0xFFFFFF},
    {0x000000, 0x000024, 0x242424, 0x242448, 0x484848, 0x48486D, 0x6D6D6D, 0x919191}};
typedef struct { V3 p[3], n[3]; uint8_t mat, part; } MTri;
typedef struct { V3 axis; float rate; } Turning;                          /* a part's own turning: about what, radians a second */
typedef struct { MTri *t; int n; Turning part[8]; V3 win[160]; uint8_t winp[160]; int nwin; } Model;   /* (and its windows: spots on it) */
enum { MODEL_T = 3600 };
static MTri m_room[3][MODEL_T];
static Model m_hub = {m_room[0], 0, {{{0, 1, 0}, 0}}, {{0, 0, 0}}, {0}, 0}, m_ark = {m_room[1], 0, {{{0, 1, 0}, 0}}, {{0, 0, 0}}, {0}, 0}, m_old = {m_room[2], 0, {{{0, 1, 0}, 0}}, {{0, 0, 0}}, {0}, 0};
static SDL_Texture *t_ramp, *t_low;
#define LOW_W 640
#define LOW_H 300

static void m_tri(Model *m, V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, int mat, int part) {
    if (m->n < MODEL_T) m->t[m->n++] = (MTri){{a, b, c}, {na, nb, nc}, (uint8_t)mat, (uint8_t)part};
}
static void m_quad(Model *m, V3 a, V3 b, V3 c, V3 d, V3 na, V3 nb, V3 nc, V3 nd, int mat, int part) { m_tri(m, a, b, c, na, nb, nc, mat, part); m_tri(m, a, c, d, na, nc, nd, mat, part); }
/* a box: its middle, half its sides */
static void m_box(Model *m, V3 o, V3 x, V3 y, V3 z, int mat, int part) {
    const V3 A[3] = {x, y, z};
    for (int i = 0; i < 3; i++)
        for (int e = 0; e < 2; e++) {
            V3 n = mul(A[i], e ? 1.0f : -1.0f), u = A[(i + 1) % 3], v = A[(i + 2) % 3], c = add(o, n), q = unit(n);
            m_quad(m, sub(sub(c, u), v), sub(add(c, u), v), add(add(c, u), v), add(sub(c, u), v), q, q, q, q, mat, part);
        }
}
/* turned on a lathe about axis: its outline (how far out, how far along) */
static void m_lathe(Model *m, V3 o, V3 axis, const float (*k)[2], int n, int seg, int mat, int part) {
    V3 a = unit(cross(fabsf(axis.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0), axis)), b = cross(axis, a);
    for (int i = 0; i < n - 1; i++) {
        float dr = k[i + 1][0] - k[i][0], dl = k[i + 1][1] - k[i][1], l = sqrtf(dr * dr + dl * dl) + 1e-6f;
        for (int j = 0; j < seg; j++) {
            float h0 = 2.0f * PI * (float)j / (float)seg, h1 = 2.0f * PI * (float)(j + 1) / (float)seg;
            V3 e0 = add(mul(a, cosf(h0)), mul(b, sinf(h0))), e1 = add(mul(a, cosf(h1)), mul(b, sinf(h1)));
            V3 n0 = add(mul(e0, dl / l), mul(axis, -dr / l)), n1 = add(mul(e1, dl / l), mul(axis, -dr / l));
            m_quad(m, add(o, add(mul(e0, k[i][0]), mul(axis, k[i][1]))), add(o, add(mul(e1, k[i][0]), mul(axis, k[i][1]))), add(o, add(mul(e1, k[i + 1][0]), mul(axis, k[i + 1][1]))), add(o, add(mul(e0, k[i + 1][0]), mul(axis, k[i + 1][1]))), n0, n1, n1, n0, mat, part);
        }
    }
}
/* a ring in the plane square to axis: how far out its middle is, half its width and height; every nth plate of another stuff */
static void m_ring(Model *m, V3 axis, float r, float w, float h, int seg, int mat, int each, int other, int part) {
    V3 a = unit(cross(fabsf(axis.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0), axis)), b = cross(axis, a);
    const float S[4][2] = {{w, h}, {-w, h}, {-w, -h}, {w, -h}};
    for (int j = 0; j < seg; j++)
        for (int e = 0; e < 4; e++) {
            V3 p[2][2], nn[2];
            for (int q = 0; q < 2; q++) {
                float th = 2.0f * PI * (float)(j + q) / (float)seg;
                V3 d = add(mul(a, cosf(th)), mul(b, sinf(th)));
                for (int c = 0; c < 2; c++) p[q][c] = add(mul(d, r + S[(e + c) & 3][0]), mul(axis, S[(e + c) & 3][1]));
                nn[q] = e == 0 ? axis : e == 1 ? mul(d, -1.0f) : e == 2 ? mul(axis, -1.0f) : d;
            }
            m_quad(m, p[0][0], p[0][1], p[1][1], p[1][0], nn[0], nn[0], nn[1], nn[1], each && j % each == 0 ? other : mat, part);
        }
}
static void m_window(Model *m, V3 at, int part) { if (m->nwin < 160) { m->win[m->nwin] = at; m->winp[m->nwin++] = (uint8_t)part; } }

/* what looked after all of it: a wheel, rings turning within rings, and a heart */
static void hub_make(void) {
    Model *m = &m_hub;
    const V3 Y = {0, 1, 0};
    m->n = m->nwin = 0;
    m_ring(m, Y, 20.0f, 1.5f, 1.7f, 60, MT_GREY, 5, MT_GOLD, 0);
    m_ring(m, Y, 20.0f, 2.1f, 0.45f, 60, MT_BLUE, 0, 0, 0);
    for (int i = 0; i < 6; i++) {
        float h = (float)i * PI / 3.0f;
        V3 d = v3(cosf(h), 0, sinf(h)), s = v3(-sinf(h), 0, cosf(h));
        m_box(m, mul(d, 15.4f), mul(d, 3.4f), v3(0, 0.42f, 0), mul(s, 0.55f), MT_GREY, 0);
        m_box(m, mul(d, 22.6f), mul(d, 1.5f), v3(0, 2.7f, 0), mul(s, 1.9f), MT_GREY, 0);
        m_box(m, mul(d, 22.9f), mul(d, 1.5f), v3(0, 0.5f, 0), mul(s, 2.2f), MT_GOLD, 0);
        m_box(m, mul(d, 25.6f), mul(d, 1.8f), v3(0, 0.22f, 0), mul(s, 0.22f), MT_GOLD, 0);
        for (int e = 0; e < 3; e++) { m_window(m, add(mul(d, 24.2f), add(mul(s, (float)(e - 1) * 1.1f), v3(0, 1.6f, 0))), 0); m_window(m, add(mul(d, 24.2f), add(mul(s, (float)(e - 1) * 1.1f), v3(0, -1.6f, 0))), 0); }
    }
    for (int i = 0; i < 84; i++) { float h = (float)i * 2.0f * PI / 84.0f; if (i % 14 > 1 && i % 14 < 13) m_window(m, v3(21.55f * cosf(h), i & 1 ? 0.95f : -0.95f, 21.55f * sinf(h)), 0); }
    m_ring(m, Y, 11.6f, 0.45f, 0.75f, 44, MT_GOLD, 11, MT_RED, 1);
    m_ring(m, unit(v3(1, 0.25f, 0)), 9.2f, 0.36f, 0.55f, 40, MT_GREY, 4, MT_BLUE, 2);
    m_ring(m, unit(v3(0, 0.3f, 1)), 7.6f, 0.32f, 0.45f, 36, MT_GOLD, 9, MT_GREY, 3);
    static const float SPIRE[9][2] = {{0.0f, 33.0f}, {0.30f, 27.0f}, {0.55f, 21.0f}, {1.6f, 20.4f}, {1.6f, 19.6f}, {0.8f, 19.0f}, {1.1f, 14.6f}, {2.3f, 13.6f}, {2.0f, 12.6f}};
    float down[9][2];
    for (int i = 0; i < 9; i++) { down[i][0] = SPIRE[i][0]; down[i][1] = SPIRE[i][1]; }
    m_lathe(m, v3(0, 0, 0), Y, down, 9, 10, MT_GREY, 4);
    m_lathe(m, v3(0, 0, 0), v3(0, -1, 0), down, 9, 10, MT_GREY, 4);
    for (int e = -1; e < 2; e += 2) for (int i = 0; i < 3; i++) { float h = (float)i * 2.0f * PI / 3.0f; m_box(m, v3(3.4f * cosf(h), 12.9f * (float)e, 3.4f * sinf(h)), v3(1.9f * cosf(h), 0, 1.9f * sinf(h)), v3(0, 0.25f, 0), v3(-0.35f * sinf(h), 0, 0.35f * cosf(h)), MT_GOLD, 4); }
    float ball[13][2];
    for (int i = 0; i < 13; i++) { float a = PI * (float)i / 12.0f; ball[i][0] = 5.0f * sinf(a); ball[i][1] = 5.0f * cosf(a); }
    m_lathe(m, v3(0, 0, 0), Y, ball, 13, 20, MT_TEAL, 5);
    m->part[0] = (Turning){{0, 1, 0}, 0.12f}; m->part[1] = (Turning){{0, 1, 0}, -0.45f}; m->part[2] = (Turning){{0.25f, 0, 0.97f}, 0.80f}; m->part[3] = (Turning){{0.96f, 0.28f, 0}, -1.05f};
    m->part[4] = (Turning){{0, 1, 0}, 0.12f}; m->part[5] = (Turning){{0, 1, 0}, 0.0f};
}
/* a ship that carries a town: domes along a spine, engines behind (y: ahead, z: up) */
static void ark_make(void) {
    Model *m = &m_ark;
    const V3 Y = {0, 1, 0}, Z = {0, 0, 1};
    m->n = m->nwin = 0;
    static const float HULL[10][2] = {{0.0f, 24.0f}, {0.9f, 22.0f}, {1.8f, 17.0f}, {2.3f, 10.0f}, {2.3f, -8.0f}, {3.2f, -11.0f}, {3.9f, -15.0f}, {3.7f, -19.0f}, {2.9f, -20.5f}, {2.2f, -20.5f}};
    m_lathe(m, v3(0, 0, 0), Y, HULL, 10, 12, MT_GREY, 0);
    static const float AT[3][2] = {{11.0f, 4.0f}, {1.6f, 5.2f}, {-8.2f, 4.2f}};
    for (int i = 0; i < 3; i++) {
        float r = AT[i][1], dome_[7][2];
        V3 o = v3(0, AT[i][0], 2.0f);
        const float dish[5][2] = {{0.8f, -2.2f}, {r * 0.75f, -1.1f}, {r * 1.10f, -0.2f}, {r * 1.14f, 0.35f}, {r * 0.98f, 0.55f}};
        m_lathe(m, o, Z, dish, 5, 18, MT_GOLD, 0);
        for (int e = 0; e < 7; e++) { float a = PI * 0.5f * (float)e / 6.0f; dome_[e][0] = r * 0.96f * cosf(a); dome_[e][1] = 0.5f + r * 0.86f * sinf(a); }
        m_lathe(m, o, Z, dome_, 7, 18, MT_GLASS, 0);
        for (int e = 0; e < 12; e++) { float h = (float)e * PI / 6.0f; m_window(m, add(o, v3(r * 1.12f * cosf(h), r * 1.12f * sinf(h), 0.1f)), 0); }
        for (int e = 0; e < 5; e++) m_window(m, add(o, v3(r * 0.5f * (rnd((uint32_t)(i * 8 + e), 2401) - 0.5f) * 1.6f, r * 0.5f * (rnd((uint32_t)(i * 8 + e), 2402) - 0.5f) * 1.6f, r * 0.80f)), 0);
    }
    for (int e = -1; e < 2; e += 2) {
        float s = (float)e;
        static const float POD[6][2] = {{0.0f, 5.5f}, {1.2f, 3.5f}, {1.7f, -1.0f}, {1.9f, -4.6f}, {1.5f, -5.2f}, {0.6f, -5.2f}};
        m_lathe(m, v3(s * 6.6f, -14.5f, -0.6f), Y, POD, 6, 10, MT_GREY, 0);
        m_box(m, v3(s * 4.6f, -14.0f, -0.4f), v3(2.0f, 0, 0), v3(0, 1.6f, 0), v3(0, 0, 0.3f), MT_GOLD, 0);
        m_box(m, v3(s * 2.9f, 5.8f, -1.2f), v3(0.35f, 0, 0), v3(0, 9.0f, 0), v3(0, 0, 0.6f), MT_RED, 0);
    }
    m_box(m, v3(0, -14.5f, 5.0f), v3(0.25f, 0, 0), v3(0, 2.4f, 0), v3(0, 0.6f, 1.9f), MT_GOLD, 0);
}
/* a thing left in the sky from those days: a drum, a dish, two wings of it (one is broken) */
static void old_make(void) {
    Model *m = &m_old;
    const V3 Y = {0, 1, 0};
    m->n = m->nwin = 0;
    static const float DRUM[8][2] = {{0.0f, 6.0f}, {1.5f, 5.8f}, {2.6f, 4.6f}, {2.9f, 2.0f}, {2.9f, -3.0f}, {2.2f, -4.4f}, {1.4f, -5.4f}, {0.0f, -5.6f}};
    m_lathe(m, v3(0, 0, 0), Y, DRUM, 8, 14, MT_DEAD, 0);
    m_ring(m, Y, 3.1f, 0.35f, 0.5f, 18, MT_DEAD, 3, MT_GOLD, 0);
    static const float DISH[4][2] = {{0.2f, 6.4f}, {2.2f, 7.0f}, {4.2f, 8.6f}, {5.0f, 10.2f}};
    m_lathe(m, v3(0, 0, 0), unit(v3(0.25f, 1, -0.35f)), DISH, 4, 16, MT_DEAD, 0);
    m_box(m, v3(0.4f, 10.0f, -0.6f), v3(0.12f, 0, 0), v3(0.6f, 2.4f, -0.8f), v3(0, 0, 0.12f), MT_GOLD, 0);
    for (int e = 0; e < 2; e++) {
        float s = e ? 1.0f : -1.0f;
        m_box(m, v3(s * 4.6f, 0.4f, 0), v3(1.9f, 0, 0), v3(0, 0.25f, 0), v3(0, 0, 0.25f), MT_DEAD, 0);
        int most = e ? 4 : 2;
        for (int i = 0; i < most; i++) {
            float sag = e ? 0.0f : 0.5f * (float)i;
            m_box(m, v3(s * (8.2f + 4.1f * (float)i), 0.4f - sag, sag * 0.5f), v3(1.85f, -s * 0.0f, 0), v3(0, 3.2f, 0.10f), v3(0, 0, 0.12f), i & 1 ? MT_BLUE : MT_DEAD, 0);
            m_box(m, v3(s * (8.2f + 4.1f * (float)i), 0.4f - sag, sag * 0.5f), v3(1.9f, 0, 0), v3(0, 0.12f, 0), v3(0, 0, 0.2f), MT_GOLD, 0);
        }
    }
}

typedef struct { V3 at, x, y, z; float size; V3 sun; float amb, dark, heart, alarm, boom, t; } Pose;
/* where the picture is small: everything between low_on and low_off is drawn a pixel of the title's to a pixel */
static struct { float foc, cx, cy; int w, h; SDL_Texture *to; int on; } low_;
static void low_on(void) {
    float S = S_();
    int w = (int)ceilf((float)C.w / S), h = (int)ceilf((float)C.h / S);
    low_.on = t_low && w <= LOW_W && h <= LOW_H;
    if (!low_.on) return;
    low_.foc = C.foc; low_.cx = C.cx; low_.cy = C.cy; low_.w = C.w; low_.h = C.h;
    low_.to = SDL_GetRenderTarget(R);
    SDL_SetRenderTarget(R, t_low);
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(R, 0, 0, 0, 0);
    SDL_RenderClear(R);
    C.foc /= S; C.cx /= S; C.cy /= S; C.w = w; C.h = h;
}
static void low_off(float a) {
    if (!low_.on) return;
    SDL_SetRenderTarget(R, low_.to);
    float w = (float)C.w, h = (float)C.h;
    C.foc = low_.foc; C.cx = low_.cx; C.cy = low_.cy; C.w = low_.w; C.h = low_.h;
    float S = S_();
    SDL_FRect from = {0, 0, w, h}, to = {0, 0, w * S, h * S};
    SDL_SetTextureBlendMode(t_low, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    SDL_SetTextureColorModFloat(t_low, a, a, a);
    SDL_SetTextureAlphaModFloat(t_low, a);
    SDL_RenderTexture(R, t_low, &from, &to);
}
static V3 posed(const Pose *o, V3 p) { return add(mul(o->x, p.x), add(mul(o->y, p.y), mul(o->z, p.z))); }
static V3 part_turn(const Model *m, int part, V3 p, float t) { const Turning *q = &m->part[part]; return q->rate != 0.0f ? spin(p, q->axis, q->rate * t) : p; }
static struct { float z; int i; } mo_[MODEL_T];
static int mo_far(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? 1 : x > y ? -1 : 0; }
static void model_draw(const Model *m, const Pose *o) {
    static SDL_Vertex v[MODEL_T * 3];
    static V3 P[MODEL_T][3];
    static float L[MODEL_T][3];
    V3 sun = unit(o->sun);
    int n = 0, k = 0;
    float x, y, z;
    if (!t_ramp || !project(o->at, &x, &y, &z) || z < o->size * 2.0f) return;
    for (int i = 0; i < m->n; i++) {
        const MTri *t = &m->t[i];
        if (o->boom > 0.0f && rnd((uint32_t)(i / 2), 2412) < 0.75f * ss(0.3f, 2.4f, o->boom)) continue;
        V3 off = v3(0, 0, 0), ax = v3(0, 1, 0), mid = mul(add(add(t->p[0], t->p[1]), t->p[2]), 1.0f / 3.0f);
        float roll = 0.0f;
        if (o->boom > 0.0f) {                    /* (blown apart: each piece its own way) */
            uint32_t q = (uint32_t)(i / 2);
            float s = 1.0f - expf(-0.9f * o->boom);
            V3 d = unit(add(unit(part_turn(m, t->part, mid, o->t)), mul(any_way(q, 2411), 0.55f)));
            off = mul(d, s * (10.0f + 44.0f * rnd(q, 2413))); ax = any_way(q, 2415); roll = o->boom * (0.8f + 3.6f * rnd(q, 2417));
        }
        V3 w[3], nn[3];
        for (int c = 0; c < 3; c++) {
            V3 p = t->p[c], a = t->n[c];
            if (roll != 0.0f) p = add(mid, mul(sub(p, mid), 1.0f - 0.62f * ss(0.0f, 1.6f, o->boom)));
            if (roll != 0.0f) { p = add(mid, spin(sub(p, mid), ax, roll)); a = spin(a, ax, roll); }
            p = add(part_turn(m, t->part, p, o->t), off); a = part_turn(m, t->part, a, o->t);
            w[c] = add(o->at, mul(posed(o, p), o->size)); nn[c] = posed(o, a);
        }
        V3 fn = cross(sub(w[1], w[0]), sub(w[2], w[0])), eye = sub(C.p, w[0]);
        if (o->boom <= 0.0f) { if (dot(nn[0], eye) + dot(nn[1], eye) + dot(nn[2], eye) < 0.0f) continue; }
        (void)fn;
        for (int c = 0; c < 3; c++) {
            V3 e = unit(sub(C.p, w[c]));
            float mu = c01(dot(nn[c], e)), dif = c01(dot(nn[c], sun)), h = c01(dot(nn[c], unit(add(sun, e)))), sp = h * h * h * h; sp *= sp;
            L[i][c] = t->mat == MT_TEAL || t->mat == MT_ALARM ? (0.18f + 0.82f * mu) * o->heart
                      : (o->amb * (0.62f + 0.38f * nn[c].y) + 0.50f * dif + 0.55f * sp * sp + 0.13f * (rnd((uint32_t)(i / 2), 2419) - 0.5f) + (t->mat == MT_GLASS ? 0.20f * (1.0f - mu) : 0.0f)) * (1.0f - o->dark);
            P[i][c] = w[c];
        }
        V3 g = mul(add(add(w[0], w[1]), w[2]), 1.0f / 3.0f);
        mo_[k].z = dot(sub(g, C.p), C.f); mo_[k++].i = i;
    }
    qsort(mo_, (size_t)k, sizeof mo_[0], mo_far);
    for (int e = 0; e < k; e++) {
        int i = mo_[e].i, ok = 1, mat = m->t[i].mat;
        if (mat == MT_TEAL && o->alarm > 0.5f) mat = MT_ALARM;
        for (int c = 0; c < 3; c++) {
            SDL_Vertex *q = &v[n + c];
            ok &= project(P[i][c], &q->position.x, &q->position.y, &z) && z > 0.5f;
            q->tex_coord.x = 0.5f / 8.0f + c01(L[i][c]) * 7.0f / 8.0f; q->tex_coord.y = ((float)mat + 0.5f) / (float)MTS;
            q->color = (SDL_FColor){1, 1, 1, 1};
        }
        if (ok) n += 3;
    }
    SDL_SetTextureBlendMode(t_ramp, SDL_BLENDMODE_BLEND);
    if (n) SDL_RenderGeometry(R, t_ramp, v, n, NULL, 0);
}
static V3 on_model(const Model *m, const Pose *o, V3 p, int part) { return add(o->at, mul(posed(o, part_turn(m, part, p, o->t)), o->size)); }
static void model_lamps(const Model *m, const Pose *o, Rgb c, float a, float t) {   /* its windows, those on our side */
    for (int i = 0; i < m->nwin && a > 0.0f; i++) {
        V3 p = on_model(m, o, m->win[i], m->winp[i]), out = unit(sub(p, o->at));
        if (dot(out, sub(C.p, p)) < 0.0f || rnd((uint32_t)i, 2421) < 0.18f) continue;
        light_at(p, 1.35f, c, a * (0.55f + 0.45f * rnd((uint32_t)i, 2423)) * (sinf(t * 3.0f + (float)i * 1.9f) > -0.96f ? 1.0f : 0.2f));
    }
}

/* ------------------------------------------------------------------ cities: a net of lights over a world's land */
enum { NET_C = 300, NET_L = 2300, NET_W = 700 };
typedef struct { struct { V3 n; float size, ph; short of; } l[NET_L]; short way[NET_W][2]; int nc, nl, nw; } Net;
static Net n_parma, n_mota, n_low;
static float on_[NET_L];                         /* how bright each is just now */
static int at_sea(const TourPic *m, const Laid *l, V3 n) { float u, v; laid_at(l, n, &u, &v); return is_sea(m, u, v); }
static void net_make(Net *q, const Laid *l, const TourPic *map, V3 mid, float wide, int want, float apart, uint32_t salt) {
    q->nc = q->nl = q->nw = 0;
    for (uint32_t i = 0; i < 40000 && q->nc < want; i++) {
        V3 n = any_way(i, salt);
        int ok = dot(n, mid) > cosf(wide) && !at_sea(map, l, n);
        for (int j = 0; j < q->nc && ok; j++) ok = dot(n, q->l[j].n) < cosf(apart);
        if (!ok) continue;
        q->l[q->nc].n = n; q->l[q->nc].size = rnd(i, salt + 2) < 0.25f ? 3.0f : 2.0f; q->l[q->nc].ph = rnd(i, salt + 3); q->l[q->nc].of = (short)q->nc; q->nc++;
    }
    q->nl = q->nc;
    for (int j = 0; j < q->nc; j++) {
        V3 a = unit(cross(q->l[j].n, v3(0.3f, 0.1f, 0.9f))), b = cross(q->l[j].n, a);
        int most = 3 + (int)(4.0f * rnd((uint32_t)j, salt + 4)) + (q->l[j].size > 2.5f ? 5 : 0);
        for (int e = 0; e < most && q->nl < NET_L; e++) {
            uint32_t s = (uint32_t)(j * 16 + e);
            float th = rnd(s, salt + 5) * 2.0f * PI, d = apart * (0.22f + 0.62f * rnd(s, salt + 6)) * (q->l[j].size > 2.5f ? 1.3f : 1.0f);
            V3 n = unit(add(q->l[j].n, add(mul(a, cosf(th) * d), mul(b, sinf(th) * d))));
            if (at_sea(map, l, n)) continue;
            q->l[q->nl].n = n; q->l[q->nl].size = 1.0f; q->l[q->nl].ph = rnd(s, salt + 7); q->l[q->nl].of = (short)j; q->nl++;
        }
    }
    for (int j = 0; j < q->nc; j++) {            /* the ways: to the three nearest */
        int done[3] = {-1, -1, -1};
        for (int e = 0; e < 3; e++) {
            int best = -1; float d = apart * 3.4f;
            for (int i = 0; i < q->nc; i++) {
                if (i == j || i == done[0] || i == done[1]) continue;
                float g = angle(q->l[j].n, q->l[i].n);
                if (g < d) { d = g; best = i; }
            }
            done[e] = best;
            if (best > j && q->nw < NET_W) { q->way[q->nw][0] = (short)j; q->way[q->nw++][1] = (short)best; }
        }
    }
}
/* it, on a ball: on_ says how bright each light is; roads: how much of the ways; red: gone wrong */
static void net_draw(const Net *q, V3 o, float r, float road, float t, float red, float size) {
    float x, y, z, S = S_() * size;
    static const Rgb TEAL_ = {0.10f, 0.62f, 0.74f}, PALE_ = {0.62f, 0.95f, 1.0f}, WARM = {1.0f, 0.86f, 0.55f}, BAD = {1.0f, 0.16f, 0.08f};
    for (int i = 0; i < q->nw && road > 0.0f; i++) {
        int a = q->way[i][0], b = q->way[i][1];
        float how = fminf(on_[a], on_[b]) * road;
        if (how <= 0.02f) continue;
        V3 mid = add(o, mul(q->l[a].n, r));
        if (dot(q->l[a].n, sub(C.p, mid)) < -0.05f * r || !project(mid, &x, &y, &z) || x < -200 || x > (float)C.w + 200 || y < -200 || y > (float)C.h + 200) continue;
        float d = angle(q->l[a].n, q->l[b].n) * r * C.foc / z / S;
        int n = (int)(d / 2.2f) + 1;
        if (n > 26) n = 26;
        float run = t * 0.55f + rnd((uint32_t)i, 2431); run -= floorf(run);
        for (int k = 1; k < n; k++) {
            float f = (float)k / (float)n, g = (i & 1 ? f : 1.0f - f) - run;
            V3 m = unit(blend(q->l[a].n, q->l[b].n, f)), p = add(o, mul(m, r * 1.0004f));
            if (dot(m, sub(C.p, p)) <= 0.0f || !project(p, &x, &y, &z)) continue;
            float car = expf(-g * g * 160.0f);
            glow_quad(x, y, (0.95f + 0.6f * car) * S, mixc(mixc(TEAL_, (Rgb){0.9f, 1.0f, 1.0f}, car), BAD, red), how * (0.50f + 0.5f * car));
        }
    }
    for (int i = 0; i < q->nl; i++) {
        if (on_[i] <= 0.02f) continue;
        V3 p = add(o, mul(q->l[i].n, r * 1.0004f));
        if (dot(q->l[i].n, sub(C.p, p)) <= 0.0f || !project(p, &x, &y, &z) || x < -20 || x > (float)C.w + 20 || y < -20 || y > (float)C.h + 20) continue;
        Rgb c = mixc(i % 3 ? PALE_ : WARM, BAD, red);
        float s = q->l[i].size, a = on_[i], b = s < 1.5f ? 0.50f + 0.50f * q->l[i].ph : 1.0f;
        if (s > 1.5f) glow_quad(x, y, (s > 2.5f ? 6.2f : 3.9f) * S, c, 0.40f * a);
        glow_quad(x, y, (s < 1.5f ? 1.15f : s > 2.5f ? 2.4f : 1.8f) * S, c, a * b);
        glow_quad(x, y, (s < 1.5f ? 0.8f : 1.3f) * S, (Rgb){1, 1, 1}, 0.8f * a * b * (1.0f - 0.7f * red));
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
}

/* and close to: the streets of those we pass over */
static void net_near(const Net *q, V3 o, float r, uint32_t salt) {
    float x, y, z, S = S_();
    for (int j = 0; j < q->nc; j++) {
        V3 n = q->l[j].n, p = add(o, mul(n, r));
        float d = len(sub(C.p, p)), a = on_[j] * (1.0f - ss(38.0f, 74.0f, d));
        if (a <= 0.02f || dot(n, sub(C.p, p)) <= 0.0f || !project(p, &x, &y, &z) || x < -160 || x > (float)C.w + 160 || y < -160 || y > (float)C.h + 160) continue;
        float h = rnd((uint32_t)j, salt) * PI, big = 0.026f * (q->l[j].size > 2.5f ? 1.5f : 0.7f + 0.5f * q->l[j].ph), s = S * fminf(1.35f, fmaxf(0.80f, 20.0f / z));
        V3 a0 = unit(cross(n, v3(0.3f, 0.1f, 0.9f))), b0 = cross(n, a0), a1 = add(mul(a0, cosf(h)), mul(b0, sinf(h))), b1 = cross(n, a1);
        int most = q->l[j].size > 2.5f ? 84 : 46;
        for (int e = 0; e < most; e++) {
            uint32_t k = (uint32_t)(j * 96 + e);
            float u = rnd(k, salt + 1) + rnd(k, salt + 2) - 1.0f, v = rnd(k, salt + 3) + rnd(k, salt + 4) - 1.0f;
            if (e & 1) u = floorf(u * 3.5f + 0.5f) / 3.5f; else v = floorf(v * 3.5f + 0.5f) / 3.5f;
            V3 m = add(o, mul(unit(add(n, add(mul(a1, u * big), mul(b1, v * big)))), r * 1.0004f));
            if (!project(m, &x, &y, &z)) continue;
            Rgb c = e % 5 == 0 ? (Rgb){0.40f, 0.92f, 1.0f} : e % 3 ? (Rgb){1.0f, 0.80f, 0.48f} : (Rgb){1.0f, 0.95f, 0.82f};
            glow_quad(x, y, 1.05f * s, c, a * (0.40f + 0.60f * rnd(k, salt + 5)));
        }
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
}

/* over a ball: over the spot n of it, looking the way `ahead`, its edge `edge` radians under the picture's middle */
static void over_ball(V3 o, float r, V3 n, V3 ahead, float alt, float edge, V3 *p, V3 *f) {
    V3 h = unit(sub(ahead, mul(n, dot(ahead, n))));
    float nadir = asinf(r / (r + alt)) + edge;
    *f = add(mul(n, -cosf(nadir)), mul(h, sinf(nadir)));
    *p = add(o, mul(n, r + alt));
}

/* ------------------------------------------------------------------ the brilliant days, and their end: one flight
 * Over the first world from its day into its night, all lights; up along the way the ships take, to what looks after it
 * all; round that, till it goes wrong. */
#define G_T0 53.168f
#define G_ALARM 65.168f
#define G_BANG 70.311f
#define G_END 73.739f
#define GP_R 90.0f
static const V3 GP_AT = {-190.0f, -70.0f, 210.0f}, GM_AT = {-330.0f, 6.0f, -30.0f}, GD_AT = {-520.0f, 60.0f, 330.0f}, G_SUN = {-0.52f, 0.30f, 0.80f};
#define GM_R 40.0f
#define GD_R 34.0f
static WKey G_KEY[WAY_MOST];
static Way w_golden;
static V3 g_low;                                 /* (the middle of what we fly over by night) */
static V3 g_n0, g_n1;                            /* over the first world: from here to here (the foot of the ways up) */
static V3 lane(int i, float q, float side);
static void golden_make(void) {
    static const float ORB[3][3] = {{0.0f, 0.0f, 15.0f}, {1.5f, 0.33f, 12.0f}, {3.0f, 0.67f, 12.5f}};   /* s; how far of the way; how high */
    static const float RIDE[3][4] = {{4.4f, 0.885f, 5.0f, -4.0f}, {5.4f, 0.63f, 5.5f, 3.0f}, {6.3f, 0.40f, 9.0f, 4.0f}};   /* s; how far out along the ships' way; beside it, over it */
    static const float RND[9][5] = {{7.6f, 38.0f, 101.0f, 33.0f, 3.0f}, {9.6f, 76.0f, 88.0f, 33.0f, 4.0f}, {11.8f, 116.0f, 78.0f, 29.0f, 2.0f}, {14.2f, 142.0f, 71.0f, 28.0f, -2.0f}, {17.1f, 158.0f, 63.0f, 25.0f, -3.0f},
                                    {17.7f, 160.0f, 84.0f, 28.0f, 2.0f}, {18.7f, 162.0f, 114.0f, 33.0f, 3.0f}, {20.0f, 163.0f, 128.0f, 34.0f, 1.0f}, {21.0f, 163.0f, 134.0f, 34.0f, 0.0f}};   /* s; round it from the first world's side; how far, how high; leaning */
    g_n0 = unit(v3(-0.55f, 0.80f, 0.05f)); g_n1 = unit(mul(GP_AT, -1.0f));
    V3 ax = unit(cross(g_n0, g_n1)), ep = unit(v3(GP_AT.x, 0, GP_AT.z)), eq = v3(ep.z, 0, -ep.x);
    float all = angle(g_n0, g_n1);
    if (angle(spin(g_n0, ax, all), g_n1) > 0.02f) all = -all;
    if (dot(eq, v3(1, 0, 0)) < 0.0f) eq = mul(eq, -1.0f);
    g_low = spin(g_n0, ax, all * 0.66f);
    int n = 0;
    for (int i = 0; i < 3; i++) {
        V3 p = add(GP_AT, mul(spin(g_n0, ax, all * ORB[i][1]), GP_R + ORB[i][2]));
        float k[8] = {ORB[i][0], p.x, p.y, p.z, 0, 0, 0, i == 0 ? 6.0f : i == 1 ? -2.0f : -5.0f};
        memcpy(G_KEY[n++], k, sizeof k);
    }
    for (int i = 0; i < 3; i++) {
        V3 at = lane(0, RIDE[i][1], 0.0f), on = unit(sub(lane(0, RIDE[i][1] - 0.02f, 0.0f), at)), s = unit(cross(v3(0, 1, 0), on)), p = add(at, add(mul(s, RIDE[i][2]), mul(cross(on, s), RIDE[i][3])));
        float k[8] = {RIDE[i][0], p.x, p.y, p.z, 0, 0, 0, i == 0 ? -7.0f : i == 1 ? -4.0f : 0.0f};
        memcpy(G_KEY[n++], k, sizeof k);
    }
    for (int i = 0; i < 9; i++) {
        float th = RND[i][1] * PI / 180.0f;
        V3 p = add(mul(add(mul(ep, cosf(th)), mul(eq, sinf(th))), RND[i][2]), v3(0, RND[i][3], 0));
        V3 to = i < 5 ? v3(0, i == 0 ? -4.0f : i == 4 ? -6.0f : -9.0f, 0) : mul(GP_AT, i == 5 ? 0.05f : i == 6 ? 0.24f : 0.40f);   /* (it stands a little high: the words go under it) */
        float k[8] = {RND[i][0], p.x, p.y, p.z, to.x, to.y, to.z, RND[i][4]};
        memcpy(G_KEY[n++], k, sizeof k);
    }
    way_bends(&w_golden, G_KEY, n);
}
static V3 golden_at(float s) { return v3(way_key(&w_golden, 1, s), way_key(&w_golden, 2, s), way_key(&w_golden, 3, s)); }
#define G_KEEP 2.0f                              /* s: from when it keeps its heading; from when to when its look goes up */
#define G_UP0 1.6f
#define G_UP1 5.2f
static void golden_go(float s) {                 /* over the first world looking ahead, then up to it, and at it from there */
    V3 p = golden_at(s), n = unit(sub(p, GP_AT)), to = v3(way_key(&w_golden, 4, s), way_key(&w_golden, 5, s), way_key(&w_golden, 6, s)), was, f0, f1 = unit(sub(to, p));
    float lean = way_key(&w_golden, 7, s) * PI / 180.0f, off = ss(G_UP0, G_UP1, s);
    float sc = fminf(s, G_KEEP);                 /* (going up, it keeps the way it was heading) */
    over_ball(GP_AT, GP_R, n, sub(golden_at(sc + 0.05f), golden_at(sc)), fmaxf(6.0f, len(sub(p, GP_AT)) - GP_R), -10.0f * PI / 180.0f, &was, &f0);
    /* (one even turn from the one look to the other: about the axis across both, the lean of "up" with it) */
    V3 ax = unit(cross(f0, f1)), side = cross(ax, f0);
    float all = atan2f(dot(f1, side), dot(f1, f0)), a = all * off;
    V3 f = unit(add(mul(f0, cosf(a)), mul(side, sinf(a))));
    V3 u0 = add(add(mul(ax, dot(n, ax)), mul(f0, dot(n, f0) * cosf(a) - dot(n, side) * sinf(a))), mul(side, dot(n, f0) * sinf(a) + dot(n, side) * cosf(a)));
    u0 = unit(sub(u0, mul(f, dot(u0, f))));
    V3 u1 = v3(0, 1, 0); u1 = unit(sub(u1, mul(f, dot(u1, f))));
    float roll = atan2f(dot(cross(u0, u1), f), dot(u0, u1)) * off;
    V3 w = cross(f, u0), up = add(mul(u0, cosf(roll)), mul(w, sinf(roll))), r = unit(cross(up, f)), u = cross(f, r);
    C.p = p;
    face(f, add(mul(u, cosf(lean)), mul(r, sinf(lean))));
}
/* the ways between the worlds and it: a bow each; q 0 at it, 1 at the world */
static V3 lane_foot(int i) { return i == 0 ? add(GP_AT, mul(g_n1, GP_R)) : i == 1 ? add(GM_AT, mul(unit(add(unit(mul(GM_AT, -1.0f)), v3(0.1f, 0.1f, -0.2f))), GM_R)) : add(GD_AT, mul(unit(mul(GD_AT, -1.0f)), GD_R)); }
static V3 lane(int i, float q, float side) {
    static const V3 BOW[3] = {{26.0f, 34.0f, 30.0f}, {10.0f, 40.0f, -46.0f}, {-20.0f, 66.0f, 40.0f}};
    V3 b = lane_foot(i), a = mul(unit(b), 21.0f), m = add(mul(add(a, b), 0.5f), BOW[i]), s = unit(cross(sub(b, a), v3(0, 1, 0)));
    V3 p = add(add(mul(a, (1 - q) * (1 - q)), mul(m, 2 * q * (1 - q))), mul(b, q * q));
    return add(p, mul(s, side * sinf(PI * c01(q))));
}
static Globe golden_world(int i, float t) {      /* (its land stays where it is: its cities stand on it) */
    Globe g = i == 0 ? g_parma(GP_AT, GP_R, G_SUN, 0.0f) : i == 1 ? g_motavia(GM_AT, GM_R, G_SUN, 0.0f) : g_dezolis(GD_AT, GD_R, G_SUN, 0.0f);
    if (i == 0) { g.k *= 3.0f; g.ck *= 3.0f; g.cx += t * 1.6f; g.ca = 0.55f; g.night = (Rgb){0.050f, 0.072f, 0.135f}; }
    if (i == 1) { g.air = (Rgb){0.30f, 0.80f, 0.80f}; g.haze = (Rgb){0.56f, 0.94f, 0.90f}; g.night = (Rgb){0.05f, 0.06f, 0.11f}; }
    return g;
}
/* one of the great ships there: its nose that way, its domes up */
static void ark_fly(V3 at, V3 ahead, V3 up, float size, V3 sun, float amb, float t) {
    float x, y, z, hot = 0.85f + 0.15f * sinf(t * 47.0f);
    Pose q = {at, v3(0, 0, 0), ahead, v3(0, 0, 0), size, sun, amb, 0.0f, 1.0f, 0.0f, -1.0f, t};
    q.x = unit(cross(ahead, up)); q.z = cross(q.x, ahead);
    if (!project(at, &x, &y, &z) || z < 16.0f * size) return;
    for (int e = 0; e < 3; e++) {                /* its engines, behind it */
        V3 p = add(at, mul(posed(&q, v3(e == 0 ? 0.0f : e == 1 ? -6.6f : 6.6f, e ? -20.0f : -21.0f, e ? -0.6f : 0.0f)), size));
        streak(sub(p, mul(ahead, (e ? 11.3f : 18.7f) * size * hot)), p, e ? 2.4f : 3.8f, (Rgb){0.20f, 0.66f, 1.0f}, 0.8f);
        light_at(p, (e ? 16.7f : 26.7f) * size, (Rgb){0.40f, 0.84f, 1.0f}, 0.7f);
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
    low_on(); model_draw(&m_ark, &q); low_off(1.0f);
    model_lamps(&m_ark, &q, (Rgb){1.0f, 0.90f, 0.62f}, 0.9f, t);
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
}
/* one that comes by us on the way up, and goes on to the second world (s: where it is then) */
#define G_PASS0 2.75f
#define G_PASS1 8.6f
static V3 pass_at(float s) {
    static const WKey K[6] = {{2.6f, -11.0f, -9.0f, 3.0f}, {3.2f, -7.8f, -5.0f, 15.0f}, {3.8f, -4.4f, -2.3f, 22.0f}, {4.4f, -0.6f, 0.4f, 34.0f}, {5.1f, 3.0f, 2.8f, 72.0f}, {6.2f, 6.0f, 5.0f, 150.0f}};
    static Way w;
    if (!w.n) way_bends(&w, K, 6);
    golden_go(s);
    float k = ss(4.7f, 6.6f, s);
    V3 a = add(C.p, add(add(mul(C.r, way_key(&w, 1, fminf(s, 6.2f))), mul(C.u, way_key(&w, 2, fminf(s, 6.2f)))), mul(C.f, way_key(&w, 3, fminf(s, 6.2f)))));
    return k > 0.0f ? blend(a, lane(1, 0.02f + 0.98f * ss(4.6f, 10.6f, s), 6.0f), k) : a;
}
static void golden_shot(float t) {
    float s = t - G_T0, wa = t - G_ALARM, wb = t - G_BANG, x, y, z;
    golden_go(fmaxf(0.0f, s - 1.0f / 40.0f));
    V3 was = C.p;
    golden_go(s);
    if (wb > 0.0f) shake(t, 0.050f * expf(-wb * 1.9f)); else if (wa > 0.0f) shake(t, 0.0045f * hit(t, 2.0f, 4.0f) * ss(0.0f, 4.0f, wa));
    dome(0.85f, 176.0f, 10.0f); stars(0.92f);
    float away = dot(unit(G_SUN), C.f);
    if (away > 0.2f) {                           /* the star, from far off */
        x = C.cx + dot(unit(G_SUN), C.r) / away * C.foc; y = C.cy - dot(unit(G_SUN), C.u) / away * C.foc;
        float S = S_();
        spot(x, y, 120.0f * S, (Rgb){1.0f, 0.52f, 0.22f}, 0.30f); spot(x, y, 34.0f * S, (Rgb){1.0f, 0.74f, 0.42f}, 0.75f); spot(x, y, 12.0f * S, (Rgb){1.0f, 0.97f, 0.88f}, 1.0f); spot(x, y, 8.0f * S, (Rgb){1, 1, 1}, 1.0f);
    }
    /* how it is with the lights: red pulses run out from it, then nothing does */
    float red = ss(0.0f, 0.5f, wa), pulse = hit(t, 2.0f, 2.2f), dead = wb < 0.0f ? -1.0f : wb * 250.0f;   /* (how far out it is dark) */
    float d_all[3];
    for (int i = 0; i < 3; i++) d_all[i] = len(sub(lane_foot(i), v3(0, 0, 0)));
    /* the worlds */
    for (int i = 2; i >= 0; i--) {
        V3 at = i == 0 ? GP_AT : i == 1 ? GM_AT : GD_AT;
        float r = i == 0 ? GP_R : i == 1 ? GM_R : GD_R;
        Globe g = golden_world(i, t);
        globe(&g);
        if (i == 1) {                            /* (green, in those days) */
            int n = cap_make(g.o, g.r);
            Laid l = globe_laid(&g);
            globe_sizes(n, g.r, g.k);
            for (int e = 0; e < n; e++) gc[e] = (SDL_FColor){fminf(1.0f, g.night.r + glit[e]), fminf(1.0f, g.night.g + glit[e]), fminf(1.0f, g.night.b + glit[e]), ss(0.0f, 0.10f, pt[e].mu)};
            if (n) laid_draw(&l, t_live, 4, n, gq, gc, SDL_BLENDMODE_BLEND);
        }
        if (i == 2) continue;
        const Net *q = i == 0 ? &n_parma : &n_mota;
        V3 sun = unit(G_SUN), foot = unit(sub(lane_foot(i), at));
        float out_ = wb < 0.0f ? -1.0f : (dead - d_all[i]) / 230.0f;   /* (the dark comes down the way, and spreads from its foot) */
        int beat8 = (int)(t * 14.0f);
        for (int e = 0; e < q->nl; e++) {
            float night = 1.0f - ss(-0.22f, 0.06f, dot(q->l[e].n, sun)), a = night;
            int of = q->l[e].of;
            if (wa > 0.0f && (hash2(beat8, of, 2441) & 255) < (uint32_t)(110.0f * ss(0.6f, 4.8f, wa))) a *= 0.25f;
            if (out_ > 0.0f) { float left = angle(q->l[of].n, foot) + 0.10f * q->l[of].ph - out_; a *= left < 0.0f ? 0.0f : left < 0.05f ? 1.6f : 1.0f; }
            on_[e] = a * (i == 0 ? 1.0f : 0.8f);
        }
        net_draw(q, at, r, 1.0f, t, i == 0 ? 0.85f * red * (0.35f + 0.65f * pulse) : 0.7f * red, i == 0 ? 1.0f : 0.72f);
        if (i == 0 && s < 6.4f) {                /* (more of it, while we are low over it) */
            for (int e = 0; e < n_low.nl; e++) on_[e] = (1.0f - ss(-0.24f, 0.02f, dot(n_low.l[e].n, sun))) * (1.0f - ss(4.8f, 6.4f, s));
            net_draw(&n_low, at, r, 0.8f, t, 0.0f, 0.85f);
            net_near(&n_low, at, r, 2561u);
        }
    }
    /* the ways, and what goes along them */
    static const Rgb TEAL_ = {0.12f, 0.66f, 0.80f}, BAD = {1.0f, 0.14f, 0.07f};
    for (int i = 0; i < 3; i++) {
        enum { NP = 90 };
        static V3 p[NP]; static float al[NP];
        for (int e = 0; e < NP; e++) {
            float q = (float)e / (NP - 1), at = q * d_all[i], run = beats(t) * 0.5f, f = q * d_all[i] / 210.0f - (run - floorf(run));
            f -= floorf(f);
            p[e] = lane(i, q, 0.0f);
            al[e] = (0.20f + 0.80f * expf(-(1.0f - f) * 9.0f) + 0.5f * expf(-f * 30.0f)) * (wb > 0.0f && at < dead ? 0.0f : 1.0f);
        }
        ribbon(p, al, NP, 2.6f * S_(), mixc(TEAL_, BAD, red));
        flat_draw(t_glow, SDL_BLENDMODE_ADD);
        for (uint32_t e = 0; e < 46; e++) {      /* ships */
            float dir = e & 1 ? 1.0f : -1.0f, v = (0.050f + 0.035f * rnd(e, 2451)) * 230.0f / d_all[i], q = rnd(e, 2452) + dir * v * s, hurt = wa > 0.0f && rnd(e, 2453) < 0.55f * ss(0.5f, 4.6f, wa) ? 1.0f : 0.0f;
            q -= floorf(q);
            float side = (rnd(e, 2454) - 0.5f) * 13.0f, dq = 2.6f / d_all[i] * dir;
            if (wb > 0.0f && q * d_all[i] < dead) continue;
            V3 a = lane(i, q, side), b = lane(i, c01(q - dq), side);
            float up = (rnd(e, 2455) - 0.5f) * 8.0f * sinf(PI * q);
            a.y += up; b.y += up;
            float al_ = ss(0.0f, 0.04f, q) * ss(1.0f, 0.96f, q);
            streak(b, a, 0.85f, hurt > 0.5f ? BAD : (Rgb){0.70f, 0.90f, 1.0f}, 0.9f * al_);
            light_at(a, 1.3f, (Rgb){1, 1, 1}, al_); light_at(b, 1.7f, hurt > 0.5f ? BAD : (Rgb){0.35f, 0.80f, 1.0f}, 0.8f * al_);
            if (hurt > 0.5f) {                   /* (some don't come through) */
                float n = t * 0.9f + rnd(e, 2456) * 3.0f, h = n - floorf(n);
                if (h < 0.35f && rnd((uint32_t)floorf(n) * 64u + e, 2457) < 0.25f) light_at(a, 9.0f * (0.4f + h * 2.0f), (Rgb){1.0f, 0.55f, 0.20f}, 1.0f - h / 0.35f);
            }
        }
        flat_draw(t_glow, SDL_BLENDMODE_ADD);
    }
    if (s > G_PASS0 && s < G_PASS1) {
        V3 b = pass_at(s + 0.12f), a = pass_at(s - 0.12f), at = pass_at(s);
        golden_go(s);
        ark_fly(at, unit(sub(b, a)), unit(blend(add(C.u, mul(C.r, 0.45f)), v3(0, 1, 0), ss(4.7f, 6.6f, s))), 0.23f, unit(add(G_SUN, v3(0.25f, 0.4f, -0.35f))), 0.36f, t);
    }
    /* it, whose heart beats with the song */
    float beat = hit(t, 1.0f, 5.0f), heart = wa < 0.0f ? 0.74f + 0.30f * beat : 0.62f + 0.55f * hit(t, 0.5f, 6.0f);
    Rgb glow = wa < 0.0f ? (Rgb){0.10f, 0.72f, 0.86f} : (Rgb){1.0f, 0.18f, 0.08f};
    V3 o = v3(0, 0, 0);
    if (project(o, &x, &y, &z) && z > 8.0f) {
        float px = C.foc / z;
        Pose q = {o, unit(v3(1.0f, 0.10f, 0.0f)), unit(v3(-0.10f, 1.0f, 0.16f)), v3(0, 0, 0), 1.0f, unit(add(G_SUN, v3(0.3f, 0.45f, -0.75f))), 0.30f, 0.0f, wb > 0.0f ? expf(-3.0f * wb) : heart, wa > 0.0f ? 1.0f : 0.0f, wb, s};
        q.z = unit(cross(q.x, q.y)); q.y = cross(q.z, q.x);
        if (wb < 0.0f) spot(x, y, px * 30.0f, glow, 0.36f * heart);
        low_on(); model_draw(&m_hub, &q); low_off(1.0f);
        if (wb < 0.0f) {
            model_lamps(&m_hub, &q, wa > 0.0f && since(t, 2.0f) < 0.43f ? (Rgb){1.0f, 0.24f, 0.12f} : (Rgb){0.76f, 0.96f, 1.0f}, 0.95f, t);
            flat_draw(t_glow, SDL_BLENDMODE_ADD);
            spot(x, y, px * (9.0f + 3.0f * beat), glow, 0.70f * heart); spot(x, y, px * 4.6f, (Rgb){0.90f, 1.0f, 1.0f}, 0.75f * heart);
            if (wa > 0.0f) {                     /* what it sends out now */
                float r = since(t, 2.0f) * 120.0f;
                V3 X = q.x, Y = q.z;
                round_line(o, X, Y, 6.0f + r, 0, 2 * PI, 1.0f * S_(), BAD, 0.8f * hit(t, 2.0f, 3.2f), 0);
                flat_draw(NULL, SDL_BLENDMODE_ADD);
            }
            float crack = ss(3.4f, 5.14f, wa);   /* ... and it comes apart from inside */
            for (uint32_t e = 0; e < 14 && crack > 0.0f; e++) {
                float f = t * 5.0f + rnd(e, 2461), h = f - floorf(f);
                if (rnd((uint32_t)floorf(f) * 32u + e, 2462) > crack) continue;
                V3 at = mul(any_way((uint32_t)floorf(f) * 32u + e, 2463), 6.0f + 17.0f * rnd((uint32_t)floorf(f) * 32u + e, 2465));
                at.y *= 0.3f;
                light_at(at, 11.0f * (0.5f + h), (Rgb){1.0f, 0.50f, 0.18f}, 1.0f - h); light_at(at, 4.0f, (Rgb){1.0f, 0.95f, 0.80f}, 1.0f - h);
            }
            flat_draw(t_glow, SDL_BLENDMODE_ADD);
        } else {
            float g = 1.0f - expf(-1.6f * wb);
            pl_.at = o; pl_.much = 0.50f;
            spot(x, y, px * (40.0f + 90.0f * g), (Rgb){1.0f, 0.36f, 0.12f}, 0.80f * expf(-1.1f * wb));
            for (uint32_t e = 0; e < 210; e++) {
                V3 d = any_way(e, 2471); d.y *= 0.7f;
                float v = rnd(e, 2473), age = wb * (0.8f + 0.7f * rnd(e, 2474));
                Rgb c = age < 0.55f ? mixc((Rgb){1.0f, 0.96f, 0.82f}, (Rgb){1.0f, 0.66f, 0.20f}, age / 0.55f) : age < 1.1f ? mixc((Rgb){1.0f, 0.66f, 0.20f}, (Rgb){0.66f, 0.16f, 0.09f}, (age - 0.55f) / 0.55f) : mixc((Rgb){0.66f, 0.16f, 0.09f}, (Rgb){0.10f, 0.03f, 0.08f}, c01((age - 1.1f) / 0.8f));
                pf_put(mul(d, (2.0f + 19.0f * v) * (0.4f + 1.6f * g)), (3.0f + 3.6f * rnd(e, 2475)) * (1.0f + 1.0f * g), e, c, 0.95f * (1.0f - ss(0.9f, 2.6f, age)), 0.80f);
            }
            pf_draw();
            float rr = 12.0f + 190.0f * (1.0f - expf(-1.2f * wb)), ra = expf(-1.3f * wb);
            const float r_[6] = {rr * 0.50f, rr * 0.76f, rr * 0.91f, rr * 0.97f, rr, rr * 1.015f}, a_[6] = {0.0f, 0.10f * ra, 0.32f * ra, 0.72f * ra, ra, 0.0f};
            static const Rgb C_[6] = {{1.0f, 0.24f, 0.08f}, {1.0f, 0.30f, 0.10f}, {1.0f, 0.48f, 0.20f}, {1.0f, 0.76f, 0.46f}, {1.0f, 0.95f, 0.82f}, {1.0f, 0.95f, 0.82f}};
            wave(o, q.x, q.z, r_, a_, C_, 6);
            flat_draw(NULL, SDL_BLENDMODE_ADD);
            spot(x, y, px * (16.0f + 20.0f * g), (Rgb){1.0f, 0.95f, 0.82f}, fminf(1.0f, 1.6f * expf(-2.2f * wb)));
        }
    }
    specks(t, was, 0.45f * ss(4.4f, 6.0f, s));
    if (wb > -0.05f) white(wb < 0.0f ? 1.0f + wb / 0.05f : 1.0f - ss(0.05f, 0.50f, wb));
    black(ss(G_END - G_T0 - 0.45f, G_END - G_T0, s));
}

/* ------------------------------------------------------------------ away from the title: past its small world, and what stands behind that */
static void leave_shot(float t) {
    float u = c01((t - F_DARK) / (F_ALGO - F_DARK)), go_ = powf(u, 2.1f), S;
    lift(F_TITLE);                               /* (from where the title was taken) */
    V3 f0 = C.f, u0 = C.u, r0 = C.r, side = unit(sub(r0, mul(small_c, dot(r0, small_c))));
    V3 star_ = mul(small_c, 900.0f), past = add(add(small_o, mul(side, SMALL_R * 1.42f)), mul(u0, 3.0f));
    C.p = add(mul(past, go_ * 0.93f), mul(f0, 0.0f));
    V3 to = unit(sub(star_, C.p));
    float turn_ = ss(0.05f, 0.85f, u);
    face(unit(blend(f0, to, turn_)), unit(add(u0, mul(r0, 0.10f * turn_))));
    S = C.foc / TF;
    title_sky(1.0f);
    trails(lift_pole, 0.0f, 0.004f, 1.0f, 0.0f, 0.0f);
    float x, y, z, open = ss(0.30f, 0.98f, u);
    if (project(star_, &x, &y, &z)) {            /* Algol, that it hid */
        float fl = 0.35f + 0.65f * open;
        spot(x, y, S * (26.0f + 150.0f * open), (Rgb){1.0f, 0.46f, 0.14f}, 0.75f * fl);
        spot(x, y, S * (12.0f + 60.0f * open), (Rgb){1.0f, 0.74f, 0.38f}, fl);
        spot(x, y, S * (6.0f + 22.0f * open), (Rgb){1.0f, 0.98f, 0.90f}, 1.0f);
    }
    title_world(0, 1.0f);
    title_world(1, 1.0f);
    if (project(star_, &x, &y, &z)) {            /* its light past the edge */
        float out = ss(0.42f, 0.80f, u);
        spot(x, y, S * (60.0f + 420.0f * out), (Rgb){1.0f, 0.62f, 0.30f}, 0.55f * out);
        spot(x, y, S * (20.0f + 200.0f * out * out), (Rgb){1.0f, 0.94f, 0.80f}, out);
        SDL_SetTextureBlendMode(t_glow, SDL_BLENDMODE_ADD);
        SDL_SetTextureColorModFloat(t_glow, 1.0f, 0.80f, 0.55f);
        SDL_SetTextureAlphaModFloat(t_glow, 0.8f * out);
        SDL_FRect d = {x - 420.0f * S * out, y - 3.5f * S, 840.0f * S * out, 7.0f * S};
        if (out > 0.0f) SDL_RenderTexture(R, t_glow, NULL, &d);
    }
    float near_ = 1.0f / fmaxf(0.05f, 1.0f - go_ * 0.93f * len(past) / 46.0f), a = 1.0f - ss(0.10f, 0.42f, u);
    if (a > 0.0f && near_ > 0.0f) {              /* its name: we go through it */
        SDL_FRect d = {C.cx - TITLE_W * 0.5f * S * near_, C.cy - TITLE_H * 0.5f * S * near_, TITLE_W * S * near_, TITLE_H * S * near_};
        SDL_SetTextureColorModFloat(t_logo, a, a, a);
        SDL_SetTextureAlphaModFloat(t_logo, a);
        even(t_logo, &d);
        SDL_SetTextureColorModFloat(t_logo, 1, 1, 1);
        SDL_SetTextureAlphaModFloat(t_logo, 1);
    }
    white(ss(0.86f, 1.0f, u));
}

/* ------------------------------------------------------------------ the Algo solar system: over its star, on to its first world */
static void system_shot(float t) {
    float u = t - F_ALGO;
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
}

/* ------------------------------------------------------------------ the first world's end: and those who got away */
static float burst_r(float w) { return w <= 0.0f ? 0.0f : P_R * (1.0f + 6.6f * (1.0f - expf(-1.05f * w))); }
static void fleet(float t) {
    float u = t - F_PARMA, w = t - F_BURST, rr = burst_r(w);
    for (uint32_t i = 0; i < 90; i++) {
        float tau = u + 2.2f - 4.4f * rnd(i, 2601);
        if (tau <= 0.0f) continue;
        V3 us = v3(-30.0f + 70.0f * (rnd(i, 2602) - 0.5f), 60.0f * (rnd(i, 2603) - 0.45f), -40.0f), way_ = unit(sub(us, P_AT));
        V3 n = unit(add(any_way(i, 2605), mul(way_, 1.1f))), d = unit(add(mul(n, 0.35f), way_));
        float v0 = 5.0f + 5.0f * rnd(i, 2607), v1 = 9.0f + 9.0f * rnd(i, 2608), far = P_R * 1.01f + v0 * tau + v1 * tau * tau;
        V3 at = add(add(P_AT, mul(n, P_R * 1.01f)), mul(d, far - P_R * 1.01f)), back = sub(at, mul(d, 1.2f + 0.10f * (v0 + 2.0f * v1 * tau)));
        float gap = rr - len(sub(at, P_AT)), a = ss(0.0f, 0.25f, tau);
        if (gap > 0.0f && w > 0.0f) {            /* (it has them) */
            if (gap < 26.0f) { light_at(at, 10.0f, (Rgb){1.0f, 0.60f, 0.26f}, 1.0f - gap / 26.0f); light_at(at, 4.0f, (Rgb){1.0f, 0.97f, 0.85f}, 1.0f - gap / 26.0f); }
            continue;
        }
        streak(back, at, 1.0f, (Rgb){0.30f, 0.72f, 1.0f}, 0.80f * a);
        light_at(at, 1.6f, (Rgb){0.95f, 1.0f, 1.0f}, a); light_at(at, 3.6f, (Rgb){0.36f, 0.78f, 1.0f}, 0.45f * a);
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
}
static void ark_shot(float t) {                  /* one of the great ships, close by us */
    float u = t - F_PARMA, w = t - F_BURST;
    V3 a = v3(24.0f, -9.0f, 96.0f), b = v3(-19.0f, -6.0f, 17.0f), at = blend(a, b, 0.10f * u + 0.150f * u + 0.010f * u * u);
    ark_fly(at, unit(sub(b, a)), unit(v3(0.34f, 0.94f, 0.0f)), 0.30f, unit(w < 0.0f ? v3(-0.70f, 0.34f, -0.62f) : blend(v3(-0.70f, 0.34f, -0.62f), unit(sub(P_AT, at)), fminf(0.9f, 2.0f * expf(-0.5f * w)))),
            w < 0.0f ? 0.36f : 0.36f + 0.25f * expf(-1.2f * w), t);
}
static void parma_end(float t) {
    float u = t - F_PARMA, w = t - F_BURST;
    parma_shot(t, NULL);
    float white_ = w >= -0.06f ? (w < 0.0f ? 1.0f + w / 0.06f : 1.0f - ss(0.08f, 0.60f, w)) : 0.0f;
    if (white_ > 0.98f) return;
    fleet(t);
    ark_shot(t);
    if (w >= -0.06f) white(0.8f * white_);
    black(1.0f - ss(0.0f, 0.35f, u));
    black(ss(F_BELT - F_PARMA - 0.40f, F_BELT - F_PARMA, u));
}

/* ------------------------------------------------------------------ what was left of it, and the lights below going out one after another */
static void ember_way(float s) {                 /* (last_way, but we stay up there) */
    float down = ss(-0.2f, 1.9f, s), q = fmaxf(s, 0.0f);
    V3 top = unit(v3(-0.02f, 0.70f, -0.71f)), ahead = unit(v3(0.03f + 0.010f * q, 0, 1)), n = spin(top, v3(1, 0, 0), -0.016f * q * ss(0.0f, 2.0f, q));
    if (dot(n, ahead) < dot(top, ahead)) n = spin(top, v3(1, 0, 0), 0.016f * q * ss(0.0f, 2.0f, q));
    over(n, ahead, L_REST * (1.0f - 0.22f * ss(1.0f, 8.6f, s)), mix(27.0f * PI / 180.0f, -19.0f / (270.0f * 1.18f), down));
    C.p = add(C.p, mul(belt_f, s <= 0.0f ? CRUISE * s : CRUISE * (1.0f - expf(-2.0f * s)) / 2.0f));
    float yaw = (s < 0.0f ? s : 0.0f) * 0.9f * PI / 180.0f;
    face(add(mul(C.f, cosf(yaw)), mul(C.r, sinf(yaw))), add(C.u, mul(C.r, 0.03f * (1.0f - down))));
}
static void ember_shot(float t) {
    float s = t - F_LAST, c = s < 0.0f ? s : 0.55f + s * 0.80f, x, y;
    ember_way(s - 1.0f / 40.0f);
    V3 was = C.p;
    ember_way(s);
    dome(0.80f, 206.0f, 4.0f); stars(0.95f);
    V3 away = unit(add(belt_f, add(mul(belt_r, -180.0f / (270.0f * 1.18f)), mul(belt_u, 41.0f / (270.0f * 1.18f)))));
    float z = dot(away, C.f);
    if (z > 0.2f) {
        float k = (float)C.h / 270.0f, a = 1.0f - 0.35f * ss(1.0f, 2.2f, s);
        x = C.cx + dot(away, C.r) * C.foc / z; y = C.cy - dot(away, C.u) * C.foc / z;
        spot(x, y, 90.0f * k, (Rgb){0.80f, 0.42f, 0.22f}, 0.30f * a); spot(x, y, 26.0f * k, (Rgb){1.0f, 0.66f, 0.36f}, 0.75f * a);
        spot(x, y, 9.0f * k, (Rgb){1.0f, 0.97f, 0.88f}, a); spot(x, y, 6.0f * k, (Rgb){1.0f, 0.98f, 0.92f}, a);
    }
    if (s > -0.25f) {
        float dry = ss(0.0f, 1.0f, (c - 2.2f) / 4.4f);
        Globe g = g_last(dry);
        globe(&g);
        if (dry < 1.0f) {
            int n = cap_make(g.o, g.r);
            Laid l = globe_laid(&g);
            globe_sizes(n, g.r, g.k);
            for (int i = 0; i < n; i++) gc[i] = (SDL_FColor){fminf(1.0f, g.night.r + glit[i]), fminf(1.0f, g.night.g + glit[i]), fminf(1.0f, g.night.b + glit[i]), (1.0f - dry) * ss(0.0f, 0.10f, pt[i].mu)};
            if (n) laid_draw(&l, t_live, 4, n, gq, gc, SDL_BLENDMODE_BLEND);
        }
        lights(c, 1.0f);
        falling(c);
    }
    static Order od[BELT];
    float thin = ss(0.2f, 1.9f, s);
    if (thin < 1.0f) {
        Light l = {unit(add(mul(belt_r, -0.80f), add(mul(belt_u, 0.46f), mul(belt_f, -0.12f)))), {0.98f, 0.80f, 0.66f}, {0.055f, 0.045f, 0.075f}, {0, 0, 0}, {0, 0, 0}, 0.0f};
        for (int i = 0; i < BELT; i++) od[i] = (Order){dot(sub(rk[i].o, C.p), C.f), i};
        qsort(od, BELT, sizeof *od, farther);
        for (int e = 0; e < BELT; e++) {
            int i = od[e].i;
            rock(rk[i].o, rk[i].r, rk[i].k, rk[i].axis, rk[i].a0 + rk[i].w * (t - F_BELT), rk[i].tu, &l, (1.0f - thin) * ss(330.0f, 190.0f, od[e].d));
        }
        flat_draw(t_rock, SDL_BLENDMODE_BLEND);
        specks(t, was, 0.55f * (1.0f - thin));
    }
    black(1.0f - ss(F_BELT - F_LAST, F_BELT - F_LAST + 0.5f, s));
    black(ss(F_SANDS - 0.55f, F_SANDS, t));
}

/* ------------------------------------------------------------------ morning: its towns, where they are on its map, light up one after another; then what was between them once */
#define DW_R 60.0f
#define D_KNOW 104.596f                          /* the old ways wake */
#define D_WAKE 108.025f                          /* and something in the sky does */
static const uint8_t TOWN_AT[13][2] = {{0x2E, 0x8E}, {0x3D, 0x65}, {0x63, 0x53}, {0x53, 0x9F}, {0x6D, 0x99}, {0x31, 0x53}, {0x24, 0x3C}, {0x51, 0x2B}, {0x0F, 0xB7}, {0x97, 0x59}, {0xB5, 0x67}, {0xC1, 0xB3}, {0xE1, 0x77}};   /* (cells of it, 256 across) */
static const uint8_t TOWN_WAY[14][2] = {{0, 1}, {0, 3}, {1, 2}, {3, 4}, {1, 5}, {5, 6}, {6, 7}, {2, 7}, {0, 8}, {2, 9}, {9, 10}, {4, 11}, {10, 12}, {11, 12}};
static V3 town_n[13];
static Globe dawn_world(V3 sun) {
    Globe g = g_motavia(v3(0, 0, 0), DW_R, sun, 0.0f);
    g.up = v3(0, 1, 0); g.turned = 0.0f; g.sx = 268.0f; g.sy = 400.0f;
    g.night = (Rgb){0.190f, 0.165f, 0.270f};
    return g;
}
static V3 off_map(const Laid *l, float mx, float my) {   /* laid_at, the other way */
    float dx = mx - l->sx, dy = l->sy - my, a = sqrtf(dx * dx + dy * dy) / l->k, d = fmaxf(1e-6f, sqrtf(dx * dx + dy * dy));
    return unit(add(mul(l->up, cosf(a)), mul(add(mul(l->east, dx / d), mul(l->north, dy / d)), sinf(a))));
}
static void dawn_make(void) {
    Globe g = dawn_world(v3(0, 0, 1));
    Laid l = globe_laid(&g);
    for (int i = 0; i < 13; i++) town_n[i] = off_map(&l, (float)TOWN_AT[i][0] * 4.0f, (float)TOWN_AT[i][1] * 4.0f);
}
static float town_on(int i) { return F_DAWN + 1.0f + BEAT * (float)(i < 9 ? i : 9 + (i - 9)) * 1.0f; }
static void dawn_way(float s, V3 *n) {
    float q = s / 13.7f, ph = mix(-0.62f, 0.06f, ss(-0.15f, 1.15f, q)), alt = mix(46.0f, 27.0f, ss(0.0f, 1.0f, q));
    V3 p, f;
    *n = unit(v3(mix(-0.10f, 0.10f, q), cosf(ph), sinf(ph)));
    over_ball(v3(0, 0, 0), DW_R, *n, v3(mix(-0.22f, 0.16f, q), 0, 1), alt, mix(-15.0f, -14.0f, q) * PI / 180.0f, &p, &f);
    C.p = p;
    V3 r = unit(cross(*n, f));
    face(f, add(cross(f, r), mul(r, mix(-0.07f, 0.05f, q))));
}
static void dawn_shot(float t) {
    float s = t - F_DAWN, x, y, z;
    V3 n;
    dawn_way(s, &n);
    V3 ahead = unit(sub(v3(0.30f, 0, 1), mul(n, dot(v3(0.30f, 0, 1), n))));
    float el = mix(-62.0f, -15.0f, ss(0.04f, 1.10f, s / 13.7f)) * PI / 180.0f;
    V3 sun = add(mul(ahead, cosf(el)), mul(n, sinf(el)));
    dome(0.80f, 200.0f, 10.0f); stars(0.9f);
    float to = dot(sun, C.f), dip = acosf(DW_R / len(C.p)), over_ = el + dip;   /* (how high it stands over the edge) */
    if (to > 0.15f) {
        float S = S_(), a = ss(-0.10f, 0.03f, over_);
        x = C.cx + dot(sun, C.r) / to * C.foc; y = C.cy - dot(sun, C.u) / to * C.foc;
        spot(x, y, 170.0f * S, (Rgb){1.0f, 0.42f, 0.16f}, 0.38f * ss(-0.30f, 0.05f, over_));
        spot(x, y, 44.0f * S, (Rgb){1.0f, 0.70f, 0.36f}, 0.8f * a); spot(x, y, 15.0f * S, (Rgb){1.0f, 0.96f, 0.84f}, a); spot(x, y, 10.0f * S, (Rgb){1, 1, 1}, a);
    }
    {                                            /* the third world, over there; lights on it too */
        V3 d = unit(add(C.f, add(mul(C.r, -0.62f), mul(C.u, 0.29f)))), at = add(C.p, mul(unit(add(d, mul(v3(0, 0, 0), 0))), 420.0f));
        static V3 kept; static float kept_s = -1.0f;
        if (kept_s < 0.0f || s < kept_s) { float q = s; V3 m; dawn_way(5.2f, &m); kept = add(C.p, mul(unit(add(C.f, add(mul(C.r, -0.50f), mul(C.u, 0.262f)))), 420.0f)); dawn_way(q, &n); }
        kept_s = s; at = kept;
        Globe g = g_dezolis(at, 13.0f, sun, t);
        g.night = (Rgb){0.10f, 0.13f, 0.20f};
        globe(&g);
        for (uint32_t i = 0; i < 7; i++) {
            V3 m = unit(add(unit(sub(C.p, at)), mul(any_way(i, 2701), 0.75f)));
            light_at(add(at, mul(m, 13.0f)), 1.5f, (Rgb){1.0f, 0.84f, 0.54f}, ss(0.0f, 0.4f, t - (102.0f + 0.4286f * (float)i)));
        }
        flat_draw(t_glow, SDL_BLENDMODE_ADD);
    }
    Globe g = dawn_world(sun);
    globe(&g);
    int cn = cap_make(g.o, g.r);                 /* the first light along the ground: red, then gold */
    for (int i = 0; i < cn; i++) {
        float h = dot(pt[i].n, sun), a = expf(-(h - 0.02f) * (h - 0.02f) / 0.012f), b = expf(-(h - 0.20f) * (h - 0.20f) / 0.030f);
        vx[i].color = (SDL_FColor){0.36f * a + 0.22f * b, 0.12f * a + 0.13f * b, 0.05f * a + 0.03f * b, pt[i].edge};
    }
    if (cn) draw(NULL, SDL_BLENDMODE_ADD, cn);
    /* the old ways between them, found again */
    static const Rgb TEAL_ = {0.12f, 0.80f, 0.92f};
    for (int i = 0; i < 14; i++) {
        float t0 = D_KNOW + BEAT * (1.0f + (float)i), grown = ss(0.0f, 1.3f, t - t0);
        if (grown <= 0.0f) continue;
        V3 a = town_n[TOWN_WAY[i][0]], b = town_n[TOWN_WAY[i][1]];
        int k = (int)(angle(a, b) / 0.010f) + 2;
        if (k > 90) k = 90;
        for (int e = 1; e < k; e++) {
            float f = (float)e / (float)k;
            if (f > grown) break;
            V3 m = unit(add(blend(a, b, f), mul(cross(a, b), 0.18f * sinf(f * PI) * (i & 1 ? 1.0f : -1.0f)))), p = mul(m, DW_R * 1.0006f);
            if (dot(m, sub(C.p, p)) <= 0.0f || !project(p, &x, &y, &z)) continue;
            float head = expf(-(grown - f) * (grown - f) * 900.0f) * (grown < 1.0f ? 1.0f : 0.0f), run = f - (t * 0.45f + (float)i * 0.37f); run -= floorf(run);
            float car = grown >= 1.0f ? expf(-(1.0f - run) * 26.0f) : 0.0f;
            glow_quad(x, y, (1.0f + 1.6f * head + 0.7f * car) * S_(), mixc(TEAL_, (Rgb){1, 1, 1}, fmaxf(head, 0.8f * car)), 0.55f + 0.45f * fmaxf(head, car));
        }
    }
    /* the towns: a hearth each, and its lamps */
    for (int i = 0; i < 13; i++) {
        float on = t - town_on(i), a = ss(0.0f, 0.5f, on), first = on > 0.0f ? expf(-on * 2.6f) : 0.0f, old = ss(0.0f, 0.8f, t - (D_KNOW + BEAT * (2.0f + (float)i)));
        if (a <= 0.0f) continue;
        V3 a1 = unit(cross(town_n[i], v3(0.3f, 0.1f, 0.9f))), b1 = cross(town_n[i], a1);
        for (uint32_t e = 0; e < 30; e++) {
            uint32_t k = e + (uint32_t)i * 32u;
            float th = rnd(k, 2711) * 2.0f * PI, d = e ? 0.006f + 0.050f * powf(rnd(k, 2713), 1.7f) : 0.0f, late = ss(0.0f, 0.4f, on - 0.09f * (float)e);
            V3 m = unit(add(town_n[i], add(mul(a1, cosf(th) * d), mul(b1, sinf(th) * d)))), p = mul(m, DW_R * 1.0006f);
            if (late <= 0.0f || dot(m, sub(C.p, p)) <= 0.0f || !project(p, &x, &y, &z)) continue;
            float day_ = ss(0.10f, 0.42f, dot(m, sun)), S = S_() * fminf(1.8f, fmaxf(0.8f, 62.0f / z)), fl = (0.88f + 0.12f * sinf(t * 7.0f + (float)k)) * (1.0f - 0.75f * day_);
            Rgb c = e % 4 == 3 && old > 0.0f ? mixc((Rgb){1.0f, 0.72f, 0.34f}, (Rgb){0.56f, 0.96f, 1.0f}, old) : (Rgb){1.0f, 0.72f, 0.34f};
            if (!e) { glow_quad(x, y, (9.0f + 16.0f * first) * S, c, (0.46f + 0.5f * first) * late * fl); glow_quad(x, y, 2.4f * S, (Rgb){1.0f, 0.86f, 0.52f}, late * fl); glow_quad(x, y, 1.3f * S, (Rgb){1.0f, 0.98f, 0.86f}, late * fl); }
            else { glow_quad(x, y, 1.15f * S, c, 0.85f * late * fl); glow_quad(x, y, 0.75f * S, (Rgb){1.0f, 0.95f, 0.80f}, 0.7f * late * fl); }
        }
    }
    flat_draw(t_glow, SDL_BLENDMODE_ADD);
    /* a thing left up here, that wakes */
    float so = t - 105.4f;
    if (so > 0.0f) {
        float q = so / 6.1f, wake = t - D_WAKE, lit = wake > 0.0f ? (wake < 0.55f ? (sinf(wake * 60.0f) > 0.2f ? 1.0f : 0.15f) : 1.0f) : 0.0f;
        V3 at = add(C.p, add(mul(C.f, 24.0f - 3.0f * q), add(mul(C.r, mix(24.0f, 5.5f, 1.0f - powf(1.0f - c01(q), 1.6f))), mul(C.u, mix(3.6f, 0.4f, q)))));
        Pose o = {at, v3(0, 0, 0), v3(0, 0, 0), v3(0, 0, 0), 0.30f, unit(add(mul(C.f, -0.55f), add(mul(C.u, 0.75f), mul(C.r, -0.50f)))), 0.34f, 0.0f, 1.0f, 0.0f, -1.0f, t};
        o.y = unit(add(mul(C.u, 0.80f), add(mul(C.r, -0.42f), mul(C.f, -0.30f - 0.10f * so))));
        o.x = unit(cross(o.y, unit(add(C.f, mul(C.r, 0.10f * so))))); o.z = cross(o.x, o.y);
        low_on(); model_draw(&m_old, &o); low_off(1.0f);
        V3 eye = on_model(&m_old, &o, v3(0.0f, 1.0f, -3.4f), 0), foot = mul(town_n[2], DW_R);
        if (lit > 0.0f) {
            static V3 p[24]; static float al[24];
            float down = ss(0.0f, 0.7f, wake - 0.55f);
            for (int e = 0; e < 24; e++) { float f = (float)e / 23.0f; p[e] = blend(eye, foot, f); al[e] = f <= down ? 0.55f * (0.65f + 0.35f * sinf(f * 40.0f - t * 16.0f)) : 0.0f; }
            if (down > 0.0f) ribbon(p, al, 24, 2.4f * S_(), TEAL_);
            light_at(eye, 13.0f, TEAL_, 0.55f * lit); light_at(eye, 4.0f, (Rgb){0.70f, 1.0f, 1.0f}, lit); light_at(eye, 2.2f, (Rgb){1, 1, 1}, lit);
            for (int e = 0; e < 6; e++) light_at(on_model(&m_old, &o, v3(3.0f * cosf((float)e), -1.4f, 3.0f * sinf((float)e)), 0), 1.4f, TEAL_, lit * 0.8f);
            flat_draw(t_glow, SDL_BLENDMODE_ADD);
        }
    }
    black(1.0f - ss(0.0f, 0.5f, s));
    black(ss(F_GATE - 0.45f, F_GATE, t));
}

/* ------------------------------------------------------------------ the threshold, long thought closed: its lights go out; and what is behind it stirs */
static void gate_end(float t) {
    float u = t - F_GATE, w = t - F_STIR, T = F_STIR - F_GATE, m[4], x, y, z;
    float D = mix(250.0f, 118.0f, ss(-0.1f, 1.05f, u / T)) - (w > 0.0f ? 14.0f * ss(0.0f, 6.0f, w) : 0.0f), heart = hit(t, 2.0f, 3.2f) + 0.6f * expf(-fabsf(since(t, 2.0f) - 0.30f) * 9.0f);
    C.p = v3(0, 0, 0);
    {
        float in = ss(-0.6f, 3.0f, w);
        face(v3(mix(mix(-0.05f, 0.03f, c01(u / 12.0f)), 4.0f / D, in), mix(mix(0.02f, 0.0f, c01(u / T)), 21.0f / D, in), 1.0f), v3(mix(0.10f, -0.05f, c01(u / 12.0f)), 1, 0));
    }
    if (w > 0.0f) shake(t, 0.0060f * heart * ss(0.0f, 3.0f, w) + 0.030f * expf(-w * 2.4f));
    dome(mix(0.70f, 0.30f, ss(0.0f, 3.5f, w)), 208.0f, 22.0f); stars(0.95f);
    V3 o = v3(4.0f, 9.0f, D), X = unit(v3(1.0f, 0.10f, 0.12f)), Y = unit(v3(-0.10f, 0.56f, 0.82f)), N = unit(cross(X, Y));
    for (int k = 0; k < 4; k++) m[k] = u > 0.6f ? 1.0f - ss(0.0f, 1.0f, (u - (1.7143f + BEAT * 2.0f * (float)k)) / 0.25f) : 1.0f;
    float dk = ss(0.0f, 1.0f, (u - 1.7143f) / (T - 1.7143f)), lv = 0.95f * ss(0.0f, 0.9f, u);
    if (dk > 0.0f) {
        band(o, X, Y, 0.0f, 40.0f * (0.12f + 0.78f * dk), 0, 2.0f * PI, (Rgb){0.012f, 0.0f, 0.03f}, 0.55f + 0.45f * dk);
        flat_draw(NULL, SDL_BLENDMODE_BLEND);
    }
    if (project(o, &x, &y, &z)) {                /* a glow in it, dull, that beats */
        float px = C.foc / z, q = ss(-1.4f, 1.6f, w);
        spot(x, y, px * (34.0f + 26.0f * q), (Rgb){0.70f, 0.05f, 0.05f}, (0.30f + 0.55f * heart) * q);
        spot(x, y, px * (15.0f + 12.0f * q), (Rgb){1.0f, 0.24f, 0.10f}, (0.20f + 0.65f * heart) * q);
    }
    if (w < 0.0f) seal(o, X, Y, 40.0f, u + 5.0f, 1.0f, lv, m);
    /* the dark, coming through */
    enum { N_ = 2700 };
    pl_.at = add(o, v3(0, 0, 10.0f)); pl_.much = 0.66f;
    float I = bolt_(t, 0) * ss(0.4f, 1.6f, w);
    V3 fl = add(o, mul(any_way((uint32_t)floorf(beats(t)), 2801), 34.0f));
    fl.z -= 20.0f;
    for (uint32_t i = 0; i < N_ && w > -0.4f; i++) {
        float born = 3.9f * powf(rnd(i, 2811), 0.8f) - 0.35f, age = w - born;
        if (age <= 0.0f) continue;
        float th = rnd(i, 2812) * 2.0f * PI, out = 4.0f + 30.0f * sqrtf(rnd(i, 2813)), g = 1.0f - expf(-0.55f * age), arm = 0.9f * age / (1.0f + 0.25f * age);
        float r = out * (0.30f + 2.9f * g), rise = (rnd(i, 2814) - 0.30f) * 62.0f * g + 5.0f * sinf(age * 1.3f + (float)i);
        r *= 1.0f + 0.045f * heart * ss(0.5f, 2.0f, w);
        V3 at = add(o, add(add(mul(X, r * cosf(th + arm)), mul(Y, r * sinf(th + arm))), mul(N, rise)));
        at.z -= 26.0f * g * rnd(i, 2815);
        float e = rnd(i, 2816), near_ = expf(-r / 26.0f), top = 0.5f + 0.5f * sinf(th + arm);
        Rgb c = gloom(0.06f + 0.13f * e * top + 0.06f * g);
        float lit = (0.95f * heart + 0.22f) * (near_ + 0.22f * expf(-r / 60.0f)) * (0.55f + 0.45f * e);
        c.r += lit; c.g += 0.10f * lit * heart; c.b += 0.06f * lit;
        if (I > 0.01f) { V3 d = sub(at, fl); float q = I * expf(-dot(d, d) / (34.0f * 34.0f)); c.r += 0.62f * q; c.g += 0.42f * q; c.b += 1.05f * q; }
        pf_put(at, (3.8f + 6.4f * rnd(i, 2817)) * (0.45f + 1.25f * g), i * 5u, c, ss(0.0f, 0.30f, age) * 0.97f, 1.0f);
    }
    pf_draw();
    if (w > 0.4f && project(o, &x, &y, &z)) {    /* its heart, through all of that */
        float px = C.foc / z, q = ss(0.4f, 2.2f, w);
        spot(x, y, px * (62.0f + 10.0f * heart), (Rgb){0.95f, 0.08f, 0.05f}, (0.10f + 0.42f * heart) * q);
        spot(x, y, px * (24.0f + 7.0f * heart), (Rgb){1.0f, 0.26f, 0.10f}, (0.06f + 0.50f * heart) * q);
        spot(x, y, px * (8.0f + 3.0f * heart), (Rgb){1.0f, 0.80f, 0.55f}, 0.55f * heart * q);
    }
    if (I > 0.12f) {
        uint32_t s = (uint32_t)floorf(beats(t) * 2.0f);
        jagged(fl, add(fl, mul(any_way(s, 2821), 44.0f)), s * 2u, 0.5f, (Rgb){0.90f, 0.82f, 1.0f}, fminf(1.0f, I * 1.4f));
        flat_draw(NULL, SDL_BLENDMODE_ADD);
    }
    if (w >= 0.0f && w < 4.5f) {                 /* the seal, broken: its pieces, thrown out */
        static const Rgb PALE = {1.0f, 0.855f, 0.57f}, GOLD = {0.855f, 0.57f, 0.28f};
        static const float RING[4][4] = {{0.980f, 1.0f, 0.5f, 10.0f}, {0.888f, 0.965f, 0.5f, 24.0f}, {0.852f, 0.866f, -0.7f, 7.0f}, {0.512f, 0.530f, -0.7f, 5.0f}};
        float g = 1.0f - expf(-0.7f * w);
        for (int r = 0; r < 4; r++)
            for (uint32_t i = 0; i < (uint32_t)RING[r][3]; i++) {
                uint32_t k = (uint32_t)r * 24u + i;
                float part = 2.0f * PI / RING[r][3], h = (float)i * part + (u + 5.0f) * RING[r][2], wide = r == 1 ? 0.075f : part * (0.80f + 0.16f * rnd(k, 2835)), sp = 16.0f + 50.0f * rnd(k, 2831), mid = h + wide * 0.5f;
                V3 d = add(mul(X, cosf(mid)), mul(Y, sinf(mid))), at = add(o, add(mul(d, sp * g), mul(N, (rnd(k, 2832) - 0.2f) * 60.0f * g))), ax = any_way(k, 2833);
                float tw = (0.4f + 1.4f * rnd(k, 2834)) * w * 0.7f, R1 = 40.0f * (RING[r][0] + RING[r][1]) * 0.5f, a = 1.0f - ss(1.1f + 1.6f * rnd(k, 2836), 2.0f + 1.9f * rnd(k, 2836), w), warm = expf(-0.9f * w);
                V3 c = add(at, mul(d, R1)), X1 = spin(X, ax, tw), Y1 = spin(Y, ax, tw), d1 = add(mul(X1, cosf(mid)), mul(Y1, sinf(mid)));
                Rgb col = mixc((Rgb){0.42f, 0.16f, 0.20f}, r < 2 ? PALE : GOLD, 0.25f + 0.75f * warm);
                band(sub(c, mul(d1, R1)), X1, Y1, 40.0f * RING[r][0], 40.0f * RING[r][1], h, h + wide, col, a);
            }
        flat_draw(NULL, SDL_BLENDMODE_BLEND);
        if (project(o, &x, &y, &z)) spot(x, y, C.foc / z * 70.0f, (Rgb){1.0f, 0.70f, 0.45f}, 0.9f * expf(-w * 3.2f));
    }
    black(1.0f - ss(0.0f, 0.55f, u));
    black(ss(121.6f, 123.3f, t));
}

/* ------------------------------------------------------------------ the whole of it */
int legend_make(SpacePics *s, const TourPics *p) {
    (void)p;
    golden_make(); dawn_make();
    Globe a = golden_world(0, 0.0f), b = golden_world(1, 0.0f);
    Laid la = globe_laid(&a), lb = globe_laid(&b);
    net_make(&n_parma, &la, &s->parma[0], unit(add(mul(g_n0, 0.35f), g_n1)), 1.25f, 290, 0.075f, 2501u);
    net_make(&n_low, &la, &s->parma[0], g_low, 0.72f, 230, 0.046f, 2541u);
    net_make(&n_mota, &lb, &s->map[0][0], unit(mul(GM_AT, -1.0f)), 1.35f, 120, 0.12f, 2521u);
    hub_make(); ark_make(); old_make();
    return 1;
}
int legend_begin(SDL_Renderer *r, const TourPics *p, SpacePics *s) {
    if (!space_begin(r, p, s)) return 0;
    t_many = many_make(s);
    static uint32_t ramp[MTS * 8];
    for (int i = 0; i < MTS * 8; i++) ramp[i] = 0xFF000000u | RAMP[i / 8][i % 8];
    t_ramp = up_near(ramp, 8, MTS);
    if (t_ramp) SDL_SetTextureScaleMode(t_ramp, SDL_SCALEMODE_NEAREST);
    t_low = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, LOW_W, LOW_H);
    if (t_low) SDL_SetTextureScaleMode(t_low, SDL_SCALEMODE_PIXELART);
    if (!t_many || !t_ramp) { legend_done(); return 0; }
    return 1;
}
void legend_done(void) {
    if (t_many) SDL_DestroyTexture(t_many);
    if (t_ramp) SDL_DestroyTexture(t_ramp);
    if (t_low) SDL_DestroyTexture(t_low);
    t_many = t_ramp = t_low = NULL;
    space_done();
}
int legend_cut(double was, double now) {
    static const float AT[] = {L_STRUGGLE, F_SEAL, F_WORLDS, F_AGES, F_LIFT, F_TITLE, F_ALGO, G_T0, G_END, F_BELT, F_SANDS, F_DAWN, F_GATE};
    for (int i = 0; i < (int)(sizeof AT / sizeof *AT); i++) if (was < AT[i] && now >= AT[i]) return 1;
    return 0;
}
void legend_draw(const SDL_FRect *at, double now) {
    float t = (float)now;
    SDL_Rect port = {(int)at->x, (int)at->y, (int)at->w, (int)at->h};
    SDL_SetRenderViewport(R, &port);
    C.w = port.w; C.h = port.h;
    C.cx = (float)C.w / 2.0f; C.cy = (float)C.h / 2.0f;
    C.foc = TF * fminf((float)C.h / TITLE_H, (float)C.w / TITLE_W);
    look_mode(SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(R, 0, 0, 0, 255);
    SDL_RenderFillRect(R, NULL);
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP);
    if (t < L_STRUGGLE) sun_shot(t, NULL);
    else if (t < F_SEAL) struggle_shot(t);
    else if (t < F_WORLDS) cast_shot(t);
    else if (t < F_AGES) worlds_shot(t);
    else if (t < F_LIFT) years_shot(t, F_AGES, F_LIFT, 0);
    else if (t < F_ALGO) {                       /* (its picture is not one that goes round) */
        SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);
        if (t < F_TITLE) ages_shot(fmaxf(t, F_LIFT + 0.001f), NULL);   /* (its ground is there from just after that on) */
        else if (t < F_DARK) title_shot(t);
        else leave_shot(t);
    }
    else if (t < G_T0) system_shot(t);
    else if (t < G_END) golden_shot(t);
    else if (t < F_BELT) parma_end(t);
    else if (t < F_SANDS) ember_shot(t);
    else if (t < F_DAWN) years_shot(t, F_SANDS, F_DAWN, 1);
    else if (t < F_GATE) dawn_shot(t);
    else gate_end(t);
    bars(t < F_LIFT ? 1.0f : t < F_TITLE ? 1.0f - ss(F_LIFT + 0.6f, F_TITLE - 0.2f, t) : t < F_DARK ? 0.0f : t < F_ALGO ? ss(F_DARK, F_DARK + 1.2f, t) : 1.0f);
    SDL_SetRenderTextureAddressMode(R, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
    SDL_SetRenderViewport(R, NULL);
}
