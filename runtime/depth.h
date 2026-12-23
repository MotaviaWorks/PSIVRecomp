/*
 * Battle depth (M7): battles redrawn as layers at different depths under a
 * slowly moving camera, composited at the output resolution.
 *
 * PSIV draws a battle on two planes: the background on plane B, everything
 * else as plane A tiles -- enemies at low priority, the party and the windows
 * at high priority -- plus sprites for cursors and for a character in the
 * middle of an action. depth.c sorts each pixel into a layer by plane,
 * priority and tile number, then draws the layers back to front, each moved
 * by the camera according to its depth: background least, party most,
 * windows not at all. Purely presentational: game state is never touched, so
 * the BizHawk comparisons are unaffected.
 *
 * Levels: 0 off, 1 subtle, 2 strong. Changes ease in and out.
 */
#ifndef PSIV_DEPTH_H
#define PSIV_DEPTH_H

#include <stdint.h>
#include "vdp.h"

#define DEPTH_LEVELS 3
#define FOG_LEVELS   3

void        depth_set_level(int level);
int         depth_get_level(void);
/* A battle's opening: it starts on a close-up of the enemies, in a flash, then the view draws back and the party
 * comes up into it (about a second). depth_intro: 1 while the close-up holds, down to 0 as the view draws back,
 * 0 with no opening going (what is drawn over the battle fades in by it, and the pad waits for it). */
void        depth_set_intro(int on);
float       depth_intro(void);
/* ... and 1 while an opening holds on an enemy's cast (Zio at Nurvus, his Magic Barrier): the cast's name, in the
 * window at the top, stays up through the close-up */
int         depth_intro_cast(void);
void        depth_intro_cover(int on);   /* a transition still hides the battle: the close-up waits for it */
/* Backdrops the port draws itself in place of the game's battle background, where it has one: Zio's stage (both
 * of his fights) as a sea of blue fog under a black sky, welling up at his feet and flowing out from them. */
void        depth_set_backdrops(int on);
/* 3D backdrops: places of the game rebuilt in 3D for the port, in layers and in its own size of pixel, in place of the
 * game's flat background where there is one (scene3d.h: the Bio-Plant, Dezolis, Rykros). A glossy ground mirrors who
 * stands on it. */
void        depth_set_backdrops_3d(int on);
/* The shadows enemies stand in, see-through and with a soft edge, whatever ground is behind (the game's are solid
 * black, in the enemies' own pictures: shadowfind.h tells them apart) */
void        depth_set_soft_shadows(int on);
/* The strike (an experiment): when one of the party goes up to an enemy to strike it, the view cuts in close on
 * them for as long as they are there, and back. */
void        depth_set_strike(int on);
/* The party's moves: one who goes up to an enemy to strike is seen going there and coming back, leaning into the blow
 * between (most leap and hop; Rika dashes, in several images of herself; Rune is gone from the one place and in the
 * other), and everyone standing breathes. Drawn by the port from the game's own pictures of them, inside the time the
 * game takes anyway: no turn is a frame longer. With the modern battle menus, which know whose picture is whose. */
void        depth_set_moves(int on);
/* The game was put back to an earlier moment (rewind.c): whoever is at an enemy then is there, and does not set off again */
void        depth_rewound(void);
const char *depth_level_name(int level);

/* Battle fog: drifting mist between the enemies and the party, tinted from
 * the battle background. 0 off, 1 light, 2 heavy. Works with any depth level
 * (with depth off it is the only change). */
void        depth_set_fog(int level);
int         depth_get_fog(void);
const char *depth_fog_name(int level);

/* Battle effects: the game's own attack and technique sprites light the
 * scene (fire glows orange...), sparks and a flash where hits land, embers
 * from fire, a lens flare at bright moments. 0 off, 1 subtle, 2 full. */
#define FX_LEVELS 3
void        depth_set_fx(int level);
int         depth_get_fx(void);
const char *depth_fx_name(int level);

/* Scale2x (Smoothing: Scale2x; scalex.h): on, each of a battle's layers goes through the filter
 * before the cameras put them together, so the composed picture has the same rounded stair-steps
 * as the rest of the game. Off (as it starts): the layers as the game drew them. */
void depth_set_filter(int on);

/* Call once per displayed frame, with that frame's layers. In a battle with
 * the effect on (or still easing out), composes the frame at `scale` times
 * the game's resolution into out (out_stride pixels per row, 0xAARRGGBB) and
 * returns 1. Otherwise returns 0: show the normal frame. */
int depth_compose(const VdpLine *lines, int w, int h, uint32_t *out, int out_stride, int scale);

/* where a point of the enemy layer (party = 0) or the party layer (party = 1)
 * appeared in the last composed frame, in game pixels of the view; the point
 * itself when the last frame was not composed */
void depth_to_screen(int party, float x, float y, float *ox, float *oy);

#endif
