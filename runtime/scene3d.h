/*
 * 3D backdrops: places of the game's battles rebuilt in 3D for the port, modeled and rendered in Blender (the pictures:
 * res/backdrops, packed into the program by tools/make_backdrops.py). Nothing in them comes from the ROM. A place is a
 * few flat layers, the furthest first, one pixel to a pixel of the game's and in one palette; depth.c draws them where
 * the game has its own flat background, each layer through the battle's camera in its own measure.
 */
#ifndef PSIV_SCENE3D_H
#define PSIV_SCENE3D_H

#include <stdint.h>

#define SCENE3D_LAYERS 8
#define SCENE3D_ROWS   512               /* the most a layer has */
#define SCENE3D_LAMP   254               /* this number and the next: lamps, in the two colours the game blinks there */

typedef struct {
    int w, h, top;                       /* its size; the row of the battle's picture its first one lies at */
    float f;                             /* how far it follows the camera (the ground: its furthest row) */
    int ground;                          /* 0: it stands. The ground: 1, or, when it is glossy, how much it mirrors, of 255 */
    int first;                           /* the ground's furthest row, in the battle's picture */
    const uint8_t *px;                   /* w x h numbers of colours; 0: nothing there */
    uint8_t row[SCENE3D_ROWS];           /* each row: 0 nothing in it, 1 something, 2 all of it */
} Scene3DLayer;

typedef struct {
    int layers, colours;
    int mirror;                          /* how much its ground mirrors who stands there, of 255; 0: a dull one */
    Scene3DLayer layer[SCENE3D_LAYERS];
    uint8_t rgb[256][3];                 /* the colours, from number 1 */
} Scene3D;

/* the place that stands in for the game's battle background bg, unpacked (and kept until another is asked for); NULL:
 * the port has none for it */
const Scene3D *scene3d_get(int bg);

#endif
