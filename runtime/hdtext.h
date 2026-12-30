/*
 * Modern text (M7): the game's text redrawn with a TrueType font at the
 * output resolution.
 *
 * PSIV draws text two ways, both recognised here without touching the game:
 *   - windows, menus and battle windows: one 8x8 font tile per character,
 *     tile = $680 + code (a second copy at $7BF + code holds the battle
 *     numbers); a tile counts as text only if it uses just the font's two
 *     colours ($E background, $F letter), so map tiles are never mistaken
 *   - dialogue: a canvas of tiles $580-$5FF, 32 x 2 cells of 8x16, into which
 *     ParseText draws each character from Art_DialogueFont (an 8x16 1-bit
 *     bitmap per code, $F on $E); a cell is decoded back to its bitmap and
 *     looked up in that font, read from the ROM at startup
 * The text keeps the game's positions, colours and timing (the typewriter
 * effect, line breaks); words are laid out proportionally from where the
 * game put them, numbers stay one per cell so columns still line up.
 */
#ifndef PSIV_HDTEXT_H
#define PSIV_HDTEXT_H

#include <stddef.h>
#include <stdint.h>
#include "vdp.h"

int  hdtext_init(const char *font_path);    /* 1 if the font loaded */
/* the same from a font file already in memory (malloc'd: the text keeps it) */
int  hdtext_init_mem(void *data, size_t size);
/* a second font (malloc'd: the text keeps it), for the characters the first has not; NULL: none */
int  hdtext_second_font(void *data, size_t size);
/* the Japanese cartridge's: a Japanese font (malloc'd: the text keeps it) its letters are drawn with; NULL: none.
 * A font without the kana is refused (0) */
int  hdtext_cjk_font(void *data, size_t size);
int  hdtext_has_cjk_font(void);
/* ... or, on the other cartridge, the menus' language's (Chinese, Japanese): asked only for the characters the first
 * font and a translation's have not (one with 中 will do) */
int  hdtext_ui_cjk_font(void *data, size_t size);
/* Menu font: the game's own (main_sdl.c): the port's words -- hdtext_string, its width, the headings -- in the game's
 * dialogue font, read from the ROM (the USA cartridge's; NULL or another: the modern font stays) */
void hdtext_set_pixel(int on, const uint8_t *rom, size_t size);
/* a name or word of the Japanese cartridge's tables (its window font's codes, F0 / F1 voicing the next kana, ended by
 * $FE or $FF) as UTF-8: its length */
int  hdtext_jp_decode(const uint8_t *s, int max, char *out, int n);
/* Japanese field windows: a cell of the window font (including a mark above it), or the
 * first tile of a 16 x 16 dialogue glyph. Zero if not text. */
uint32_t hdtext_jp_window_char(int tile, int above, int left, int right, uint32_t *second);
uint32_t hdtext_jp_canvas_char(int tile);
void hdtext_set_enabled(int on);
int  hdtext_enabled(void);
/* the game's text (hdtext_draw, hdtext_translation) in the bold face -- the headings' (hdtext_heading_font); without
 * one, the text's own letters drawn wider. The port's own menus keep the text's font */
void hdtext_set_bold(int on);
/* the dialogue's letters roll in as the game types them: each up from under its line and out of nothing, in place a few
 * frames later (off: there at once, as the game's own). Timed by hdtext_captions_frame, once a game frame */
void hdtext_set_roll(int on);

/* A face of the port's own in place of the game's letters -- a font mod (*.psivfont in a mod's folder), read
 * where the modern text is off, so the game's own words keep their places and the look is the game's. A file:
 *
 *     PSIVFONT1
 *     8 16 128            width, height and how many glyphs (8 x 16: the dialogue; 8 x 8: the windows)
 *     <COUNT x HEIGHT bytes>   a row to a byte, 1 bit a pixel, the leftmost first
 *
 * The glyphs stand in the game's own order (Art_DialogueFont's codes, or the window font's), so a file is a
 * drop-in for the letters the game draws; nothing the game can read is changed, the letters are only drawn
 * another way. 1 if the file was read. */
int  hdtext_face_file(const char *path);
void hdtext_face_clear(void);
int  hdtext_face_on(void);        /* a face is loaded and the modern text is off: the game's letters are redrawn */
int  hdtext_showing(void);        /* the modern text, or a face: hdtext_draw has something to do */

/* does this frame show any text? */
int  hdtext_has_text(const VdpLine *lines, int w, int h);

/* draw the frame's text over an image of the frame at `scale` times the
 * game's resolution (out, out_stride pixels per row) */
void hdtext_draw(const VdpLine *lines, int w, int h, uint32_t *out, int out_stride, int scale);

/* the translation's words (translate.h) in the box x0..x1, y0..y1 of `out` (pixels): capitals `cap` tall in two
 * lines, the first one's baseline `base1`, `pitch` apart; smaller where there are more. `lines` and h: the frame's, for the sprites over
 * it, or NULL; S: output pixels to one of the game's */
void hdtext_translation(const VdpLine *lines, int h, uint32_t *out, int stride, int S, float x0, float y0, float x1, float y1,
                        float cap, float base1, float pitch, uint32_t fg);

/* once a frame before its lines are drawn: the captions a translation has words for (the rows the game sets straight
 * over a picture, RunText2) are left out of the picture; hdtext_draw puts the words there */
void hdtext_captions_frame(void);

/* text for the port's own UI (side panels): UTF-8 at (x, baseline) in output
 * pixels, capital letters cap_px tall, clipped to the box; returns the width */
int   hdtext_font_ready(void);
float hdtext_string(uint32_t *out, int stride, int clip_x0, int clip_y0, int clip_x1, int clip_y1,
                    float x, float baseline, float cap_px, const char *text, uint32_t color);
float hdtext_string_width(const char *text, float cap_px);
/* ... as a heading: capitals, in the heading font (a bold face, hdtext_heading_font) and spaced a little; without one
 * (or a letter it lacks), the text's own font made heavier */
int   hdtext_heading_font(void *data, size_t size);   /* the data is the font's from now on; 1 if it is one */
float hdtext_heading(uint32_t *out, int stride, int clip_x0, int clip_y0, int clip_x1, int clip_y1,
                     float x, float baseline, float cap_px, const char *text, uint32_t color);
float hdtext_heading_width(const char *text, float cap_px);
/* the window charset: code -> Unicode (0 = not a character); the color's top
 * byte, when not 0, is the text's opacity */
uint32_t hdtext_win_char(int code);

/* Drawing into a transparent buffer (an overlay with straight alpha) instead
 * of over an opaque image: on while drawing one, off again after. */
void     hdtext_set_straight_alpha(int on);
uint32_t hdtext_over(uint32_t dst, uint32_t rgb, int alpha);   /* rgb at alpha over dst, straight alpha */
/* From here on: tiles[] gets a 1 for each tile (TRACK_W x TRACK_H pixels, row by row) of the picture px (w x h) that is drawn
 * into, by the strings and headings here and by uikit's shapes and pictures; tiles NULL: no more. hdtext_touched tells of
 * pixels drawn by hand: x0..x1, y0..y1 of the canvas px (which may begin somewhere in that picture) */
#define TRACK_W 64
#define TRACK_H 16
void hdtext_track(const uint32_t *px, int w, int h, uint8_t *tiles);
void hdtext_touched(const uint32_t *px, int stride, int x0, int y0, int x1, int y1);

/* nearest-neighbour upscale of a frame (src_stride pixels per row) */
void hdtext_upscale(const uint32_t *src, int src_stride, int w, int h, uint32_t *out, int out_stride, int scale);

/* a cell of the dialogue canvas, by its upper tile ($580, $582 ...): 1 and
 * the character drawn in it (a blank: a space); 0 if the tiles hold
 * something else (a portrait is loaded there on some screens) */
int hdtext_canvas_char(int tile, uint32_t *cp);

/* the dialogue box's text as it stands, letters and digits only, lower
 * case (scenevox.c); its length */
int hdtext_dialogue_key(const VdpLine *lines, int w, int h, char *out, int n);

#endif
