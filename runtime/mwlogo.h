/*
 * The MotaviaWorks mark (PsiLok's own, 2026-12-05) as a block in space, and the launcher's three openings with it
 * (PsiLok, 2026-12-23: "The current one has a charming animation when launching the game. what could [we] do with the
 * new logo?" -- of three sketches: "I like them all!"). Drawn live, in shapes: nothing of the game is in here -- the
 * Rappies, Motavia's desert and its map come from the player's ROM (main_sdl.c, scene_open).
 */
#ifndef PSIV_MWLOGO_H
#define PSIV_MWLOGO_H

#include <SDL3/SDL.h>

enum { MWLOGO_DUG,                               /* two Rappies dig it out of Motavia's sand */
       MWLOGO_FLOWN,                             /* it flies in over Motavia, the birds riding on it; it brakes, they don't */
       MWLOGO_OVER,                              /* it lands, an M; a bird tips it over, a W; and over again */
       MWLOGO_OPENINGS };

typedef struct {
    SDL_Texture *bird[8];                        /* the Rappy's standing poses, facing left (birds 0: none, the mark alone) */
    int birds;
    float bird_w, bird_h, foot_x, foot_y;        /* a picture's size and where it stands on it, in the game's pixels */
    SDL_Texture *world;                          /* Motavia's map, whole: MWLOGO_FLOWN needs it */
    SDL_Texture *desert;                         /* a battle's background, its desert: MWLOGO_DUG needs it ... */
    float desert_w, desert_h;                    /* ... its size in the game's pixels */
} MwlogoArt;

int   mwlogo_begin(SDL_Renderer *r, int which, const MwlogoArt *art, int ow, int oh);   /* 0: it can't be shown */
float mwlogo_out(void);                          /* s: from here on it flies through the M into the menu ... */
float mwlogo_over(void);                         /* ... and is through */
/* its picture t seconds in; menu: the launcher's, seen through the M from mwlogo_out on. Returns how strong the
 * credit's lines are just now (0..1), which the launcher writes itself, round the name (MWLOGO_NAME_Y) */
float mwlogo_draw(int ow, int oh, float t, SDL_Texture *menu);
int   mwlogo_sound(float t);                     /* the next of its sounds due by now (the game's number), each once; 0 none */
void  mwlogo_done(void);

void  mwlogo_mark(SDL_Renderer *r, float cx, float cy, float w);   /* the mark at rest, w pixels wide, its face's middle there */
void  mwlogo_lost(void);                         /* the renderer's textures are gone: made again when next wanted */

/* the openings' stage is 1920 x 1080, scaled to the window's height (a narrow window: MWLOGO_NARROW of its width) */
#define MWLOGO_NARROW 1420.0f
#define MWLOGO_NAME_Y 915.0f                     /* the name's middle */
#define MWLOGO_FLIGHT 0.95f                      /* s: through the M */

#endif
