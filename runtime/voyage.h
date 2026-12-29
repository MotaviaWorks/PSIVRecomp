/*
 * The Landale's journeys in space (PsiLok, 2026-12-27: "Perhaps the Landale travel system could benefit from the 3D
 * graphics that we are using"): the star chart a world is chosen on, the take-off, the flight and the landing, each seen
 * in the space of the opening film. The game goes on under it as it always did -- its choices, its time, its music, its
 * words -- and this is only drawn where its flat pictures of them were.
 *
 * NOT IN THE GAME FOR NOW (PsiLok, 2026-12-28: "it needs more polish for a future version"): the journeys are the game's own
 * pictures. What is here stays because the opening film is drawn on top of it (legend.c goes on from voyage.c); the commit
 * that took the rest out -- landale.c, which read where the game is, and its place in main_sdl.c -- brings it back, reverted.
 *
 * Goes on from filmspace.c. The worlds are the game's own maps and pictures, from the player's ROM (the caller hands them
 * in); the ship is a model made here, by arithmetic. Nothing of the game is in these files.
 */
#ifndef PSIV_VOYAGE_H
#define PSIV_VOYAGE_H
#include "filmspace.h"

enum { VOY_NONE, VOY_CHART, VOY_RISE, VOY_SPACE, VOY_LAND };
enum { VW_MOTAVIA, VW_DEZOLIS, VW_RYKROS, VW_ZELAN, VW_KURAN, VW_CASTLE, VWORLDS };   /* (World_Index) */
typedef struct {
    int shot;                                    /* which of them */
    int f;                                       /* pictures into it, 60 a second, by the game's own count (below 0: it is still fading in) */
    int from, to;                                /* the world left and the one gone to; on the chart, where we are and what the cursor is on (-1: not known) */
    unsigned shown;                              /* the chart: bit w, that world is on it */
    int chosen;                                  /* ... since the choice (0: not yet) */
    float lit, white;                            /* the game's own fades: 1 and 0, as it is */
} Voyage;

typedef struct {                                 /* its pictures */
    const uint16_t *world[3];                    /* the caller's: Motavia's map, Dezolis's and Rykros', whole, RGB565 */
    int ww[3], wh[3];
    TourPic orb;                                 /* the caller's (malloc'd: kept): Rykros as the game draws it from space, clear round it */
    TourPic sat[3];                              /* ... Zelan, Kuran, the Air Castle */
    TourPic map[3][6], near_[3][2], air[3], neb, rock, fire[2][3], puff[3][3], arc;   /* made by voyage_make */
} VoyagePics;

int  voyage_make(VoyagePics *p);                 /* (a second's work; any thread). 0: no memory */
void voyage_free(VoyagePics *p);                 /* (not the maps; once begun they are not needed) */
int  voyage_begin(SDL_Renderer *r, const VoyagePics *p);   /* 0: it can't be shown */
void voyage_done(void);
/* what stands at a world's landing place just now (the game puts its spaceports on the maps as the story goes): 32 x 32 of
 * the map's pixels, 0xAARRGGBB; Motavia's or Dezolis's */
void voyage_pad(int w, const uint32_t *px);
/* one picture of it. pic: where the game's own 320 x 224 are in the window; all: where there is room for more round them */
void voyage_draw(const SDL_FRect *pic, const SDL_FRect *all, const Voyage *v);
#endif
