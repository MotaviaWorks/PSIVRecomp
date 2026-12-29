/*
 * The Landale's journeys, as the game itself goes through them (loc_63BC4 to loc_64CFA): the star chart, the take-off, the
 * flight and the landing. This only looks -- where the game's own code waits for the next picture, what it counts there,
 * which world is left and which is gone to -- so that something can be drawn in their place that keeps its time exactly
 * (voyage.h). It changes nothing.
 */
#ifndef PSIV_LANDALE_H
#define PSIV_LANDALE_H
#include <stdint.h>

enum { LANDALE_NONE,                             /* none of it */
       LANDALE_DARK,                             /* between two of them: nothing on the screen */
       LANDALE_CHART, LANDALE_RISE, LANDALE_SPACE, LANDALE_LAND };
typedef struct {
    int part;
    int f;                                       /* pictures into it by the game's own count, 60 a second: from below 0, while the
                                                  * take-off or the flight fades in; the chart and the landing from 0 */
    int from, to;                                /* World_Index's worlds: 0 Motavia, 1 Dezolis, 2 Rykros, 3 Zelan, 4 Kuran, 5 the Air
                                                  * Castle; -1 not known. On the chart: where we are, and what the cursor is on */
    unsigned shown;                              /* the chart: bit w: that world is on it */
    int chosen;                                  /* the chart: pictures since the choice (0: not yet) */
    float lit;                                   /* the game's fades: 0 dark, 1 as it is */
    int small_;                                  /* the first ship, not the Landale yet */
    int story;                                   /* the flight alone, in a scene of the story */
} Landale;

/* once each picture of the game, where it waits for the next one */
const Landale *landale_watch(void);
const Landale *landale_now(void);                /* what that said last */
/* the party is where a journey starts, or a scene of the story that has one is on: what it needs can be made ready */
int landale_near(void);

/* The worlds as the game draws them from space, from the ROM: 0xAARRGGBB, clear round them, at most LANDALE_WORLD pixels;
 * 0: not there */
#define LANDALE_WORLD (112 * 72)
int landale_world(int w, uint32_t *px, int *pw, int *ph);
/* The spaceport the story has put on that world's map (0 Motavia, 1 Dezolis), as the game shows it: 32 x 32, 0xAARRGGBB. The
 * map must be the one that is up (the take-off, the landing), once it fades in; 0: there is none yet */
int landale_pad(int w, uint32_t *px);
#endif
