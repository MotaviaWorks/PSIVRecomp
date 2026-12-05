/*
 * An enemy in battle, as the game keeps it in the ROM: a block of w x h cells of plane A over a run of tiles, some
 * of which the game changes to animate it (its pieces, each with its own frames and timing); and the art its
 * attacks are drawn with (sprites).
 *
 * The game's enemies have 1 to 18 frames a piece, up to eight pieces, each on its own clock. For a redraw
 * that is too many pictures, so here an enemy has `poses`: first the standing ones, as many as its longest piece
 * has frames, pose p showing every piece at its frame p (a shorter piece goes round again). Every frame of every
 * piece is in some pose, so whatever the game shows standing, each cell of it is a cell of a pose. Then the poses
 * its body takes when it acts (a gun firing, a claw raised: other tiles of its pieces' art the attack copies into the
 * block), as measured in staged battles (enemymoves.h). Struck, an enemy flashes: every colour but 2 (its black
 * lines) becomes 1 (white), in a copy of its tiles the game swaps in and out.
 */
#ifndef PSIV_ENEMYART_H
#define PSIV_ENEMYART_H

#include <stdint.h>

#define ENEMYART_IDS   0x9A
#define ENEMYART_POSES 32

typedef struct {
    int w, h;                 /* cells */
    int tiles;                /* of its block in video memory (from the fighter's +$E) */
    int poses;                /* all of them: standing, then acting */
    int idle;                 /* how many of them are standing poses */
    const uint16_t *map;      /* w x h name-table words: the tile in the block, and the flips */
    const uint8_t *art;       /* poses x tiles x 32 bytes; then the same again as they flash when struck */
    int natt;                 /* the tiles of its attack's art (in video memory from the fighter's +$10) */
    const uint8_t *att;       /* natt x 32 bytes, as the ROM has them */
    int npool;                /* the pieces' pool: the frames their tiles are copied from (the attack film) */
    const uint8_t *pool;      /* npool x 32 bytes, as the ROM has them */
    int nextra;               /* a few enemies' extra art for the attack's body, loaded right after their tiles */
    const uint8_t *extra;     /* nextra x 32 bytes, as the ROM has them; the game's table at $7D7C says who */
} EnemyArt;

/* NULL: no such enemy, or not one drawn this way */
const EnemyArt *enemyart(int id);

#endif
