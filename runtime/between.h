/*
 * Pictures between the game's, for a display that is faster than the game (video.between; an experiment, off by default).
 *
 * As the party walks, the game moves the map by two of its pixels a frame, 60 times a second. A display that refreshes 120,
 * 144 or 240 times a second shows each of those steps for two or four refreshes, and the eye, which follows the map as it
 * glides by, sees it twice or four times over, two pixels apart. With pictures in between, the map has been moved on by the
 * right part of its step at each refresh.
 *
 * Nothing is guessed and the game knows nothing of it. The last step's two ends are known, the frame before and the frame
 * itself: a picture between them is the frame's own, moved back along the map's way by the part that is still to go. What
 * did not go with the map (the party, who stay in the middle of the picture, and people on their way) is put back over it,
 * each moved back along a way of its own; what the map's picture lacks there, a strip as wide as the step beside each of
 * them and at the picture's edge, was all to be seen a frame ago, and is taken from that frame. All the way at its end, the
 * picture is exactly the frame's own.
 *
 * Only where the field simply scrolls (both planes together): anything else (battles, a map changing, a window opening) is
 * shown as the game draws it, frame by frame.
 *
 * This part works out what goes where, and cuts out the pieces; main_sdl.c draws the pictures, at the right moments.
 */
#ifndef PSIV_BETWEEN_H
#define PSIV_BETWEEN_H

#include "vdp.h"

#include <stdint.h>

#define BETWEEN_W 512                      /* the sheet the pieces are cut out onto, in game pixels (at `ds` times that) */
#define BETWEEN_H 192
#define BETWEEN_MOST 96

/* all in game pixels. (mx, my): the way it came since the frame before */
typedef struct { int16_t sx, sy, w, h;     /* on the sheet */
                 int16_t x, y;             /* in the picture, as the frame has it */
                 int16_t mx, my; } BetweenPiece;
typedef struct {
    int mx, my;                            /* the map's own way */
    int n;                                 /* (-1 with an answer of 0: too many to fit) */
    BetweenPiece piece[BETWEEN_MOST];      /* over the picture, in this order */
    int used_w, used_h, strip_w;           /* of the sheet: pieces from its left, strips of the edge from BETWEEN_STRIP on */
} Between;
#define BETWEEN_STRIP 440

/* A frame is composed: `now`, w x h game pixels at ds pixels each; `was` is the frame before, composed the same way (NULL:
 * there is none). 1: something moved, and it can be shown in between (b is filled in, the pieces are on the sheet).
 * To be called for every frame that is shown; between_forget when one is not to be looked at. */
int  between_frame(const VdpLine *lines, int w, int h, const uint32_t *now, const uint32_t *was, int stride, int ds, Between *b);
void between_forget(void);
const uint32_t *between_sheet(void);       /* BETWEEN_W * ds pixels a row */

#endif
