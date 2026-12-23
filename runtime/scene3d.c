/* 3D backdrops, unpacked: see scene3d.h */
#include "scene3d.h"
#include "backdrop_data.h"
#include "unzip.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static Scene3D place;
static uint8_t *bytes;                   /* its file, unpacked: the layers' pixels are read in it */
static int have = -1;                    /* the background asked for last */

static unsigned u16(const uint8_t *p) { return (unsigned)(p[0] | p[1] << 8); }

/* "PSBD"; how many colours, and r, g, b of each; how many layers, and each: w, h, top (16 bits), f (a float), first (16
 * bits), ground (8), its pixels. The low byte first (tools/make_backdrops.py) */
static int read_place(const uint8_t *p, size_t n) {
    const uint8_t *end = p + n;
    if (n < 6 || memcmp(p, "PSBD", 4)) return 0;
    place.colours = p[4];
    p += 5;
    if (end - p < place.colours * 3 + 1) return 0;
    memcpy(place.rgb[1], p, (size_t)place.colours * 3);
    p += place.colours * 3;
    int layers = *p++;
    place.mirror = 0;
    if (layers < 1 || layers > SCENE3D_LAYERS) return 0;
    for (int l = 0; l < layers; l++) {
        Scene3DLayer *q = &place.layer[l];
        if (end - p < 13) return 0;
        q->w = (int)u16(p);
        q->h = (int)u16(p + 2);
        q->top = (int16_t)u16(p + 4);
        uint32_t f = (uint32_t)u16(p + 6) | (uint32_t)u16(p + 8) << 16;
        memcpy(&q->f, &f, sizeof q->f);
        q->first = (int)u16(p + 10);
        q->ground = p[12];
        if (q->ground > 1) place.mirror = q->ground;
        p += 13;
        if (!q->w || !q->h || q->h > SCENE3D_ROWS || end - p < (ptrdiff_t)q->w * q->h) return 0;
        q->px = p;
        for (int y = 0; y < q->h; y++) {
            int k = 0;
            for (int x = 0; x < q->w; x++) k += *p++ != 0;
            q->row[y] = (uint8_t)(k == 0 ? 0 : k == q->w ? 2 : 1);
        }
    }
    place.layers = layers;
    return 1;
}

const Scene3D *scene3d_get(int bg) {
    if (bg != have) {
        have = bg;
        place.layers = 0;
        free(bytes);
        bytes = NULL;
        for (size_t i = 0; i < sizeof BACKDROPS / sizeof BACKDROPS[0]; i++) {
            if (BACKDROPS[i].bg != bg) continue;
            size_t n = BACKDROPS[i].size;
            bytes = malloc(n);
            if (bytes && unzip_inflate(BACKDROPS[i].data, BACKDROPS[i].packed, bytes, n) == n) read_place(bytes, n);
        }
    }
    return place.layers ? &place : NULL;
}
