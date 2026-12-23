/*
 * Which pixels of the enemies' picture in battle are the shadow they stand in. The game draws it in solid black: a flat
 * shape of its own under one in the air, and joined to the feet of one on the ground, where only its outline and its
 * place tell it from the black in the body. Tried on the 150 enemies of the game.
 */
#ifndef PSIV_SHADOWFIND_H
#define PSIV_SHADOWFIND_H

#include <stdint.h>

/* art: the enemies' picture, w x h, rows of `stride` (no larger than the VDP's: vdp.h): 0 nothing, 1 a colour, 2 black.
 * mask, laid out as art: 1 where it is shadow, 0 elsewhere. Whether there is any */
int shadow_find(const uint8_t *art, int stride, int w, int h, uint8_t *mask);

#endif
