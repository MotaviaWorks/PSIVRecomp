/*
 * The opening, all of it in space (PsiLok, 2026-12-27: "remove all the 2d animation and just use the space to tell the
 * story that is given before and after the title screen using the 3D planets"): the struggle of ancient times and the
 * seal closed on it, the four worlds, the ages going by, the title; the Algo system and its brilliant days, Mother Brain
 * and its end, Parma's, the lights going out, a thousand years, the lights coming back -- and what stirs.
 *
 * Goes on from voyage.c, and so from filmspace.c and tour.c: the same camera, worlds, star, sky, seal and rocks. The
 * worlds' maps and the title screen are from the player's ROM; the rest is made here, by arithmetic. Nothing of the game
 * is in these files.
 */
#ifndef PSIV_LEGEND_H
#define PSIV_LEGEND_H
#include "voyage.h"

#define LEGEND_LONG 123.8                        /* s: as long as its song */
int  legend_make(SpacePics *s, const TourPics *p);   /* once space_make's three parts are done: where its cities are (any thread) */
int  legend_begin(SDL_Renderer *r, const TourPics *p, SpacePics *s);   /* in place of space_begin. 0: it can't be shown */
void legend_done(void);
int  legend_cut(double was, double now);         /* one of its scenes begins between these two (seconds) */
void legend_draw(const SDL_FRect *at, double t); /* its picture t seconds in, there in the window */
#endif
