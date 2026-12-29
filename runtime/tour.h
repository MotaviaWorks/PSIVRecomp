/*
 * A new game's way in (PsiLok, 2026-12-26: "an intro when starting a new game after the cinematic ... a 3d tour
 * starting from the sun, reveal two planets Dezolis, and Motavia, then fly into motavia into the town the game starts
 * in, fade to black"; and of the first of it: "maybe no music, and just ambience. And isn't Dezolis furthest from the
 * sun besides rykros?"): one unbroken flight. Algol, over its fire; the two planets rise from behind it as they go round
 * it, Motavia near, Dezolis beyond; on to Motavia, while Dezolis goes down behind its edge; down through its clouds to
 * Aiedo, and in at the door of the house where Chaz sleeps. There the game begins, in the dark, with Alys calling him.
 *
 * The planets are the game's own world maps and Aiedo its own town, all from the player's ROM (main_sdl.c hands them
 * in); the star, the sky, the clouds and all that is heard are made here, by arithmetic. Nothing of the game is in these
 * files.
 */
#ifndef PSIV_TOUR_H
#define PSIV_TOUR_H

#include <SDL3/SDL.h>
#include <stdint.h>

typedef struct { int w, h; uint32_t *px; } TourPic;      /* 0xAARRGGBB */
typedef struct {
    const uint16_t *world[2];                    /* Motavia's map and Dezolis's, whole, RGB565 (the caller's) */
    int ww[2], wh[2];
    const uint16_t *town;                        /* Aiedo, whole, RGB565 */
    int tw, th;
    /* made by tour_make: */
    TourPic small[2][5], sea, cloud[2][3], fire[2], sky, puff[3], half, arc;
    int16_t *sound;                              /* what it sounds like: stereo, TOUR_RATE a second */
    int sounds;                                  /* (how many) */
} TourPics;

int   tour_make(TourPics *p);                    /* what it needs of its own, made (a moment's work; any thread). 0: no memory */
void  tour_free(TourPics *p);                    /* (not the maps) */

int   tour_begin(SDL_Renderer *r, const TourPics *p);   /* 0: it can't be shown */
void  tour_draw(int ow, int oh, float t);        /* its picture t seconds in, over the whole output */
float tour_length(void);
void  tour_done(void);

/* its sound (toursound.c), made from where the camera is */
#define TOUR_RATE 48000
typedef struct {
    float star, star_side, star_ahead;           /* Algol: how far off (its radii, from its middle), to which side, before us or behind */
    float alt;                                   /* our height over Motavia (its ball: 50) */
    float ice, ice_side;                         /* how much of Dezolis there is, and where */
    float mist;                                  /* 1: in the thick of the clouds */
    float town;                                  /* over Aiedo: 0 to 1, at its door */
    float water, water_side;                     /* its canals */
    float door, gone;                            /* the door closing on it all; and nothing left */
} TourHear;
void     tour_hear(float t, TourHear *h);
int16_t *tour_sound(int *frames);

#endif
