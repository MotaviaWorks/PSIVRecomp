/*
 * The opening film's space (PsiLok, 2026-12-26: "the intro cinematic be a hybrid of the 3D space and animations from
 * the cinematic opening. Right when the title appears, make the angle match the game's title screen"): what of the film
 * plays in space is flown through here, under the film's own pictures, which are clear where space shows through
 * (opening.over). All that is on the ground stays as it is drawn.
 *
 * As the title comes, the camera comes to rest where the game's own title screen was "taken" from: its background, from
 * the player's ROM, laid onto two balls and the sky behind them, and seen from there it is that picture, to the pixel.
 *
 * Goes on from tour.c (the new game's flight): the same camera, balls, star and sky, and the planets' maps from the
 * player's ROM. The rest is made here, by arithmetic. Nothing of the game is in these files.
 */
#ifndef PSIV_FILMSPACE_H
#define PSIV_FILMSPACE_H
#include "tour.h"

#define TITLE_W 320
#define TITLE_H 224
typedef struct {                                 /* its pictures */
    uint32_t title[TITLE_W * TITLE_H], logo[TITLE_W * TITLE_H];   /* 0xAARRGGBB, the caller's: the game's title screen without its words; and they (0 round them) */
    TourPic canvas[3], map[2][4], live[4], parma[3], pcloud[3], neb, crack[3], rock, fire[2][2], puff[3][3];
} SpacePics;

/* they, made: a second or two of work, in three parts -- 0 and 1 on any thread; 2 once the flight's pictures p are made
 * (tour_make), on that thread. 0: no memory */
int  space_make(SpacePics *s, const TourPics *p, int part);
void space_free(SpacePics *s);                   /* (all but the title: once begun they are not needed) */
int  space_begin(SDL_Renderer *r, const TourPics *p, SpacePics *s);   /* 0: it can't be shown */
void space_done(void);

int  space_shot(double t);                       /* is there any of it at t seconds of the film: 0 none; 1 it is before, behind or over the film's own picture; 2 behind its front one (opening.over) */
void space_draw(const SDL_FRect *at, double t, SDL_Texture *film);   /* it, with that picture (premultiplied; NULL: none), where the film is in the window */
#endif
