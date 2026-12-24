/*
 * Sprites from a mod: the characters walking on the field (the party and the townspeople), stills (the
 * party's portraits, see spritemod_still), the party standing in battle, the story's panels (the manga
 * illustrations of its cutscenes, keyed S and the panel's number in hex), and the enemies (enemyart.h: a file
 * has a picture for each pose, keyed E and the enemy's number in hex, E00 .. E99), and what the game draws for
 * one scene only (Alys's punch in Tonoe: a file has a picture for each drawing, keyed V and the animation's address),
 * and the party striking (whole figures at an enemy: a picture for each drawing, keyed K and who, K0 Chaz).
 *
 * The game goes on exactly as it does: it moves its party, steps its two walking frames and
 * builds its sprites. The port only draws other pictures where the leader's pieces are, and
 * may draw more of them: a mod with 2 or 4 times the frames has its in-between frames shown
 * inside the time the game holds each of its own, so the walk takes as long as before.
 * Nothing the game can read is changed (its sprite collision flag is still worked out from
 * its own pixels: vdp.c).
 *
 * A file is for one kind of character: the one whose table of walking animations (in the ROM)
 * it names. Every object on the field with that table is shown with the file's pictures: the
 * leader, the followers, or all the townspeople of a kind.
 *
 * Enhanced only. The files are those of the mods that are on (main_sdl.c: mods_apply), or what
 * PSIV_SPRITEMOD=FILE[;FILE...] names. The sprite workshop (tools/sprites) writes them, and
 * tools/spritemod_proof.py placeholder ones. PSIV_SPRITEMOD_LOG=1 lists who is on the screen
 * and each one's table.
 */
#ifndef PSIV_SPRITEMOD_H
#define PSIV_SPRITEMOD_H

#include <stdint.h>

/* paths: the sprite files with a ; between them, or NULL / "" for none. How many loaded. */
#define SPRITEMOD_LIST 65536                        /* room for that list */
int  spritemod_set_file(const char *paths);
/* once a frame, before the picture is drawn */
void spritemod_frame(void);
/* just before a VInt that sends the game's sprites and their art to the VDP (frame.c): who stands how in that
 * picture, for the next spritemod_frame */
void spritemod_vint(void);
/* A mod's finer sprites (more pixels than the game's own, 2 or 4 to each along a side) and its own colours
 * (below). The game's sprite drawing carries them at its own size, and in the game's colours nearest; over the
 * picture as it is put together for the screen, their detail is drawn where it is enlarged, and their own colours
 * at any size. spritemod_fine: this frame has some. spritemod_draw: `lines` the frame's w x h lines, `out` the
 * picture at ds times the game's size, `stride` its row length. */
struct VdpLine;
#define SPRITEMOD_COLOURS_MAX 223                     /* (32 to 254: 255 is the game's own pixel) */
typedef struct { uint8_t r, g, b, anchor; uint32_t was; } SpritemodColour;
int  spritemod_fine(void);
void spritemod_draw(const void *lines, int w, int h, uint32_t *out, int stride, int ds);
/* For a picture put together from the frame's layers apart, each through a camera of its own (the battle's depth,
 * depth.c), which draws the own colours itself where each layer goes: this frame's own colours at the game's size,
 * worked out from its lines -- planes[0] plane A's, planes[1] the sprites', rows of VDP_MAX_W, each pixel the
 * layer's code there (as VdpLine has it) << 24 | the colour as 0xRRGGBB, 0 where there is none. spritemod_draw
 * leaves those be this frame (a finer picture's detail it still draws). 0, and planes untouched, when the frame
 * has none. */
int  spritemod_own_take(const void *lines, int w, int h, const uint32_t **planes);
/* One of the party at an enemy as a mod draws them, whole, for depth.c, which shows that figure through a camera and
 * on its way there: the picture that sprite `no` of the game's is a part of this frame, or NULL. px: w x h of the
 * game's pixels with res to each along a side, every one a colour of palette line `line` >> 4 (1-15), 32 + i one of
 * `cols`, or 0 nothing (the game's own pixels are filled in, a left hand's blow is already turned over); small: the
 * same at the game's size, in the game's colours. x0, y0: where it is, as sprites' places are counted. px stands
 * until spritemod_generation changes. */
typedef struct { const uint8_t *px, *small; const SpritemodColour *cols; int w, h, res, ncols, line, x0, y0; } SpritemodFigure;
const SpritemodFigure *spritemod_figure(int no);
/* ... and fighter k (0-4) standing in the row, as a mod draws them: NULL when none does. x0, y0: where their block is,
 * or was last, on plane A. *kept: the port's kept copy of their tiles (vdp_tile_shadow) is this very picture.
 * spritemod_stand_cell: whose standing picture (1-5) plane A's cell (row x 64 + column) shows this frame; 0: nobody's */
const SpritemodFigure *spritemod_stand(int k, int *kept);
int  spritemod_stand_cell(int cell);

/* A mod's stills: pictures with no walk. kind 'P': the Status page's picture of a party member (80 x 80, the
 * face the port shows large); 'D': the dialogue's portrait of them (48 x 48). who: 0 Chaz .. 10 Seth (the file's
 * key is the letter and that number, in hex: P0 .. PA). A still may have up to 8 frames that play (a blink, the
 * eyes, the hair): frame 0 rests, the others follow, as the file says (spritemod_still_now picks).
 * spritemod_still returns frame `frame` at the game's size (0 nothing, 1-15 a colour of the party's palette
 * line, 255 the game's own pixel there), or NULL when no mod has it. *res and *fine (either may be NULL): its
 * pixels to each of the game's along a side, and the frame as the file has it -- (side res) squared, with its own
 * colours in (32 and up) -- where it is finer than the game's or has colours of its own; otherwise 1 and NULL. */
const uint8_t *spritemod_still(char kind, int who, int frame, int *res, const uint8_t **fine);
int spritemod_still_frames(char kind, int who);      /* how many frames a mod's still has; 0: no mod has one */
int spritemod_still_now(char kind, int who);         /* the frame of it to show now (0 with none, or one frame) */
/* a number that changes whenever the mods' files are set again: what was made from them is then out of date */
unsigned spritemod_generation(void);

/* A mod's own colours (the sprite workshop's colour wheel): colours beyond the game's, which a file carries after
 * its pictures (spritemod.c). A picture's pixel 32 + i is the file's own colour i: r, g, b; anchor, the game's
 * colour it goes by (1-15, or 17-31 for a story panel's back layer, as the pictures count them), and was, that
 * colour as the game had it when the file was made (0xFFRRGGBB). Where the game fades or flashes that colour, the
 * own colour follows it (spritemod_colour_now), so it fades with the rest. A port that knows nothing of them
 * (0.8.0-beta) shows the game's colour nearest each, which the pictures carry in its place.
 * spritemod_still_colours: a still's (kind and who as spritemod_still), *count of them; NULL when it has none.
 * spritemod_still_coloured: frame `frame` of the still at the game's size with its own colours in (32 and up; the
 * rest as spritemod_still has it), or NULL when it has none. */
const SpritemodColour *spritemod_still_colours(char kind, int who, int *count);
const uint8_t *spritemod_still_coloured(char kind, int who, int frame);
/* own colour c as it shows while its anchor shows as `now` (0xFFRRGGBB, as vdp_color gives it) */
uint32_t spritemod_colour_now(const SpritemodColour *c, uint32_t now);

/* What a party member's standing block in battle is made of, for the table the sprite workshop draws them
 * from (tools/sprites/stance_table.py, headless.c's --stances). Fighter k (0-4): *who the member
 * (0 Chaz .. 10 Seth, -1 unknown), *key the key a file for them carries (B and this in hex), *base their
 * first tile in video memory, *tiles how many of them the block uses, *attr its palette line (bits 4-5)
 * and priority (bit 7); cells the 36 cells of the block (the tile less the base, with the flip bits);
 * pic the 48 x 48 picture (0-15); bytes the tiles themselves (tiles x 32). Any may be NULL.
 * 0 when that fighter has none learned. */
int spritemod_stance(int k, int *who, uint32_t *key, int *base, int *tiles, int *attr,
                     uint16_t *cells, uint8_t *pic, uint8_t *bytes);
/* learn the stances even with no mod loaded (for the measuring above) */
void spritemod_want_stances(int on);

/* The attack film (headless.c's --attack-film, for tools/sprites/attack_film.py): what enemy fighter k (0-3)
 * shows this frame. *id its number; *col, *row where its block stands (plane A's cells); *pose the attack pose
 * its block shows whole (enemyart.h's numbering: idle .. poses-1), or -1 when it stands, or when its pieces are
 * out of step; *strange how many of its cells hold what no pose has. 0 when no enemy is there. */
int spritemod_enemy_now(int k, int *id, int *col, int *row, int *pose, int *strange);
/* ... and what each cell of its block shows, w x h of them, row by row: -1 a tile of neither art (nothing,
 * as a rule), -2 its own tile holding what no pose has, 0 .. 63 its own tile as that pose has it (a standing
 * pose is 0), SPRITEMOD_CELL_TILE | t another tile t of its art, or SPRITEMOD_CELL_ATT | t tile t of its
 * attack's art -- each with the entry's flips (bit 11 across, bit 12 down) and palette line (bits 13-14).
 * How many cells; 0 when no enemy is there. */
#define SPRITEMOD_CELLS_MAX 2048
#define SPRITEMOD_CELL_TILE 0x10000
#define SPRITEMOD_CELL_ATT  0x20000
#define SPRITEMOD_CELL_POOL 0x40000   /* a tile of the pieces' pool, told by what it holds */
#define SPRITEMOD_CELL_EXTRA 0x80000  /* a tile of the extra art a few enemies load after their own (enemyart.h) */
int spritemod_enemy_cells(int k, int32_t *cells);
/* where its arts are in video memory: its own (first tile, count), its attack's, and the pool's size */
int spritemod_enemy_ranges(int k, int *lo, int *ntiles, int *alo, int *natt, int *npool);
void spritemod_want_film(int on);

#endif
