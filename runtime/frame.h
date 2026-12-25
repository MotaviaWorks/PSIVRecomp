#ifndef PSIV_FRAME_H
#define PSIV_FRAME_H

#include <stddef.h>
#include <stdint.h>
#include "vdp.h"

/* The finished frame, 0xAARRGGBB, VDP_MAX_W pixels per row. */
extern uint32_t frame_pixels[VDP_MAX_W * VDP_MAX_H];
extern uint64_t frame_count;
/* Frames that ended with the game's VInt (logical frames, as movies and
 * reference traces count them), up to and including the one being shown. */
extern uint64_t frame_logical;
/* The same frame as separate layers, line by line (for enhancements that
 * recompose it, and for layer dumps). Valid inside platform_frame. */
extern VdpLine frame_lines[VDP_MAX_H];

/* Widescreen: pixels drawn beyond each side of the 320-pixel view where the
 * game allows it (field, battles); 0 = off. platform_frame then gets the
 * wider frame (width 320 + 2 * margin). Set by the front end. */
extern int frame_wide_margin;
/* 0 = with widescreen on, exploration keeps its 320 view (the margins are
 * side panels, drawn by the front end); battles stay wide */
extern int frame_wide_field;

/* Called once per frame after rendering, before the game's VInt runs: show
 * the frame, read input into bus_pad[], pace to 60 Hz. Implemented by the
 * front end (main_sdl.c, headless.c). */
void platform_frame(const uint32_t *pixels, int width, int height);

/* One frame of audio: interleaved stereo int16 at SOUND_RATE (sound.h). */
void platform_audio(const int16_t *samples, int count);

/* Render a frame and deliver HInt/VInt. Called from the WaitForVInt hook. */
void frame_run(void);

/* True if this frame ends with the game's VInt actually running (a logical
 * frame, in reference-trace terms). Valid inside platform_frame. */
int frame_vint_will_fire(void);

/* Run one VInt as the original does while the game is still busy: VInt_Flag
 * clear, so only the sound driver runs. Used to replay recorded lag. */
void frame_lag_vint(void);

/* The game's sound driver on its own, with the game not running (the
 * launcher's music): after bus_init, frame_song_start sets the driver up as
 * the game's first instructions do and asks it for a song (its ID, as the
 * game's Sound_Index takes it); frame_song_tick then runs one of its ticks
 * and hands the frame's sound to platform_audio -- 59.92 of them a second.
 * frame_song_request asks the running driver for another sound (a sound
 * effect over the song: the launcher's own). bus_init again before the game
 * itself is started. */
void frame_song_start(int id);
void frame_song_request(int id);
void frame_song_tick(void);

/* Fast forward with the music at its own speed (ffaudio.h). The front end says,
 * in each platform_frame, whether fast forward is running and what time it is;
 * a front end that never says runs the sound every frame. */
void frame_set_fast_forward(int on, uint64_t now_ns);
/* the sound stopped for a while (pause, menu): no catching up */
void frame_sound_rest(void);
/* rewind.c: the sound requests not yet handed to the driver */
size_t frame_sound_state_save(uint8_t *out);
size_t frame_sound_state_load(const uint8_t *in);

/* Lag VInts to run right after this frame's VInt (reference replay only). */
extern int frame_pending_lag;

#endif
