/*
 * Drawing for the port's own UI (the widescreen side panels, the modern
 * battle menus): shapes, portraits and TrueType text into an 0xAARRGGBB
 * buffer at the output resolution, plus the game's names and portraits read
 * from the player's ROM and RAM (nothing of the game ships with the port).
 */
#ifndef PSIV_UIKIT_H
#define PSIV_UIKIT_H

#include <stdint.h>

typedef struct { uint32_t *px; int stride, x0, y0, x1, y1; } UiCanvas;   /* buffer + clip box */
typedef struct { int w, h; uint8_t *rgba; } UiImage;

/* colours are 0xRRGGBB; alpha 0-255 */
void  ui_blend(uint32_t *dst, uint32_t rgb, int alpha);
/* on: draw into a transparent buffer (cleared to 0) for an overlay -- shapes
 * and text keep straight alpha; off (the default): over an opaque image */
void  ui_set_straight_alpha(int on);
/* pixels drawn into a canvas by hand (ui_blend, or straight): hdtext_track's note of what was drawn */
void  ui_touched(const UiCanvas *cv, int x0, int y0, int x1, int y1);
void  ui_round_rect(const UiCanvas *cv, float x0, float y0, float x1, float y1, float r, uint32_t rgb, int alpha);
/* a vertical gradient from top to bottom colour */
void  ui_round_rect_v(const UiCanvas *cv, float x0, float y0, float x1, float y1, float r,
                      uint32_t top, uint32_t bottom, int alpha);
/* the outline of a rounded rectangle, w pixels wide, inside the box */
void  ui_round_frame(const UiCanvas *cv, float x0, float y0, float x1, float y1, float r, float w,
                     uint32_t rgb, int alpha);
/* A window of the port's own menus, in the manner of the game's: a dark
 * edge, a pale frame and a deep blue inside. `unit` = output pixels per game
 * pixel (the frame is two and a half of them wide). */
void  ui_frame_window(const UiCanvas *cv, float x0, float y0, float x1, float y1, float unit);
/* ... at an alpha (the battle menus follow the game's fades) */
void  ui_frame_window_a(const UiCanvas *cv, float x0, float y0, float x1, float y1, float unit, int alpha);
/* an image (nearest neighbour: pixel art) into a rounded square; dim = grey and dark */
void  ui_image(const UiCanvas *cv, const UiImage *im, float x0, float y0, float size, int dim, int alpha);
/* an image as it is, at a size (nearest neighbour, no rounding: a sprite), its top left at x0, y0 */
void  ui_sprite(const UiCanvas *cv, const UiImage *im, float x0, float y0, float w, float h, int alpha);
/* ... and how its pixels are enlarged, as the Smoothing setting has the game's picture: 0 sharp
 * blocks, 1 blended (Soft), 2 through Scale2x / Scale3x (scalex.h) */
void  ui_set_image_look(int look);
int   ui_image_look(void);
/* a coverage mask (mw x mh bytes, 0-255) in one colour, scaled smoothly into the box */
void  ui_mask(const UiCanvas *cv, const uint8_t *mask, int mw, int mh, float x0, float y0, float x1, float y1,
              uint32_t rgb, int alpha);
/* a bar: dark track, `frac` of it filled */
void  ui_bar(const UiCanvas *cv, float x0, float y0, float x1, float h, float frac, uint32_t rgb, int alpha);
/* a small triangle pointing down (dir 0), up (1), right (2) or left (3) */
void  ui_triangle(const UiCanvas *cv, float cx, float cy, float size, int dir, uint32_t rgb, int alpha);

/* UTF-8 text, capitals `cap` pixels tall; return the width */
float ui_text(const UiCanvas *cv, float x, float baseline, float cap, const char *s, uint32_t rgb, int alpha);
float ui_text_right(const UiCanvas *cv, float x_right, float baseline, float cap, const char *s, uint32_t rgb, int alpha);
float ui_text_center(const UiCanvas *cv, float x_mid, float baseline, float cap, const char *s, uint32_t rgb, int alpha);
float ui_text_width(const char *s, float cap);
/* ... as a heading: bold capitals, spaced a little (hdtext_heading) */
float ui_heading(const UiCanvas *cv, float x, float baseline, float cap, const char *s, uint32_t rgb, int alpha);
float ui_heading_width(const char *s, float cap);
/* word-wrapped into lines of at most `width`; returns the number of lines drawn */
int   ui_text_wrap(const UiCanvas *cv, float x, float baseline, float width, float line_h, int max_lines,
                   float cap, const char *s, uint32_t rgb, int alpha);
int   ui_text_fit(const char *s, float width, float cap);      /* how many bytes of s fit on a line */
int   ui_text_lines(float width, float cap, const char *s);   /* the lines it takes, wrapped so */
int   ui_ready(void);                    /* the font is loaded */

/* the game's data */
/* The pad's buttons as the game has them laid out (its own Buttons page): the one that goes back; the one that talks,
 * and chooses; and both that choose in a menu (the other opens the camp menu in the field) */
uint8_t ui_back_pad(void);
uint8_t ui_ok_pad(void);
uint8_t ui_ok_pads(void);
/* Chaz .. Seth, by character ID: the names of the cartridge playing (the Japanese one's: ルディ, ライラ ...; an
 * edition's: Rudy, Lyla ...) */
const char *const *ui_char_names(void);
#define UI_CHAR_NAMES (ui_char_names())
int   ui_portraits_init(void);           /* the dialogue portraits from the ROM; returns how many */
const UiImage *ui_portrait(int id);      /* NULL when unavailable */
const UiImage *ui_profile(int id);       /* the Status page's larger picture of them (80 x 80), from the ROM; NULL when unavailable */
/* the picture of them for a box `side` output pixels across: the larger one where it shows more than the
 * small one holds (PsiLok, 2026-11-22: "We could use those higher quality sprites for dialogue, battle, and
 * the save menu"), else the dialogue's. ui_image draws the larger one evenly at any size. */
const UiImage *ui_face(int id, float side);
#define UI_FACE_FINE 64.0f               /* (from this many output pixels across) */
/* one of the game's story panels (romart_panel), kept once read; NULL when there is none */
const UiImage *ui_story_panel(int index);
/* a picture, whole, in the box at (x0, y0), w x h output pixels, at its top left: a whole number of output
 * pixels to each of its own where it fits, made smaller evenly (averaged) where it does not; *dw, *dh: the
 * size it was drawn at (either may be NULL) */
void ui_picture(const UiCanvas *cv, const UiImage *im, float x0, float y0, float w, float h, int alpha, float *dw, float *dh);
const char *ui_item_name(int id);        /* from the ROM, title case, in full ("Hunter Knife": names.h); "" if none */
const char *ui_item_rom_name(int id);    /* ... as the ROM has it ("Hunt-Knife") */
const char *ui_tech_name(int id);        /* techniques, 1-based ("Foi") */
const char *ui_skill_name(int id);       /* skills 1-54 ("Crosscut") */
const char *ui_in_full(const char *name); /* a name as ui_decode_name has it, as the menus say it: a translation's word for
                                         * it, or the whole of one the cartridge has cut short ("Sat.Minion": names.h) */
/* a place's name by its number in the game's table of them (PlaceNames: 0 Piata, 1 Mile ...): an edition's own,
 * else `usa` (the port's own name for it) */
const char *ui_place_name(int k, const char *usa);
/* a name in the window charset (ROM or RAM bytes, ended by $FE/$FF), title-cased (an edition's: as it is) */
void  ui_decode_name(const uint8_t *src, int max, char *out, int out_size);

unsigned ui_ram8(unsigned addr);         /* $FFxxxx work RAM */
unsigned ui_ram16(unsigned addr);
uint32_t ui_ram32(unsigned addr);
unsigned ui_rom8(uint32_t addr);
unsigned ui_rom16(uint32_t addr);
uint32_t ui_rom32(uint32_t addr);

#endif
