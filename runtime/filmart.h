/*
 * The opening film's pictures from the game (main_sdl.c plays the film): the pack holds none of them. Its cue list
 * (opening.cues) names a few -- the title's logo, the four cards of the title's character roll, the party's field
 * sprites, the townspeople, an enemy -- and where each stands when; they are taken from the player's own ROM and drawn over
 * the film's frame.
 *
 *   art NAME [l|r|lr]     logo; rune, wren, rika, chaz; WHO:walk:right|left (l, r: its edge run on to the picture's);
 *                         people:ADDRESS:walk|stand:WAY: a townsperson, by where its art is in the ROM (hex);
 *                         enemy:ID[:POSE]: an enemy as it stands in battle, by the game's number (hex), in its own colours
 *   k SECONDS X Y LIGHT   where its top left corner is and how light (100 as it is, 0 black, 500 white); in
 *                         between, in between. It is there from its first line's time to its last's.
 *   say FROM TO FIRST LAST  the opening's own words -- the ROM's lines FIRST..LAST, as the game lists them, 0 the
 *                         first -- on the screen from FROM to TO seconds (main_sdl.c draws them under the picture,
 *                         through a translation if one is on)
 */
#ifndef PSIV_FILMART_H
#define PSIV_FILMART_H

#include <stddef.h>
#include <stdint.h>

int  filmart_load(const char *cues);                /* the list's text (the ROM set): how many pictures it draws */
int  filmart_active(double t);                      /* any at time t */
void filmart_draw(uint32_t *argb, int w, int h, double t);
float filmart_caption(double t, char *out, size_t n);   /* its words at t, and how strong, 0..1 (fading at each end) */
int   filmart_sayings(int *lines);                   /* how many times it has words, and how many lines the ROM has */
int   filmart_saying(int i, double *t0, double *t1, int *first);   /* the i'th: from when to when, its first line (0: no such) */
void filmart_free(void);
/* one of the title's four cards (rune, wren, rika, chaz) on its own, from the ROM set: RGBA, *w by *h, opaque
 * (the launcher's opening slides them in); NULL if it can't be made. free() it. */
uint8_t *filmart_card(const char *name, int *w, int *h);
/* the title's logo and the line under it, from the cartridge playing, cut to its edges and clear round it; own: the
 * port's own beside it, as on its title screen (1 its IV, 2 its RECOMP, 3 both): the same (the launcher's logo) */
uint8_t *filmart_logo(int own, int *w, int *h);
/* the title screen as the game shows it, 320 x 224, 0xAARRGGBB: its background (the two worlds) into bg; into words its
 * logo, the line under it and the port's own beside them, 0 round them. 0: it can't be made (filmspace.h flies up to it) */
int      filmart_title(uint32_t *bg, uint32_t *words);
/* an enemy as it stands in battle (its first pose, its own colours; clear round it), by the game's number: the same */
uint8_t *filmart_enemy(int id, int *w, int *h);
/* ... one of its standing poses (0 the first; see enemyart.h), and how many it has (0: no such enemy) */
uint8_t *filmart_enemy_pose(int id, int pose, int *w, int *h);
int      filmart_enemy_poses(int id);
/* a battle's background, by the game's number (0: Motavia's desert): the same, but opaque, 512 x 192 */
uint8_t *filmart_battle_bg(int bg, int *w, int *h);

#endif
