/*
 * Music at its own speed through fast forward (issue #24). While fast forward
 * is held the game runs unthrottled, but the sound driver and the sound chips
 * run at 59.92 frames a second of wall clock. A frame is either a "sound
 * frame" (the driver ticks, a frame of audio is made) or not. On the others
 * the game's requests are taken out of the driver's queue and kept here, to be
 * handed over on later sound frames, so that no frame's writes overwrite
 * another's. They are not all played: requests close together coalesce (see
 * FfPending), and of several songs or effects only the last is heard.
 *
 * No SDL, no ROM, the hold gate its only state: tools/test_ff_audio.c tests
 * this file.
 */
#ifndef PSIV_FFAUDIO_H
#define PSIV_FFAUDIO_H

#include <stddef.h>
#include <stdint.h>

#define FFAUDIO_FRAME_NS 16688154ull    /* 1 / 59.922751 Hz */
#define FFAUDIO_CATCHUP  4              /* frames late before the deadline starts over */
#define FFAUDIO_SLOTS    4              /* Sound_Index and the 3 queue slots after it */

/* What the driver is still owed. It plays one sound a tick (PlaySoundID), so
 * these go out one at a time, in the order of the fields. A later request
 * drops those it would have cut off in the driver: a song or a stop cancels
 * what came before it, a fade cancels the effects. Of the effects, the last
 * one asked for is kept (as DoSoundQueue's last slot wins). */
typedef struct {
    uint8_t stop_all;     /* $FE */
    uint8_t music;        /* $81-$B4 */
    uint8_t fade;         /* $FB */
    uint8_t stop_sfx;     /* $FC */
    uint8_t stop_special; /* $FD */
    uint8_t special;      /* $F8-$FA */
    uint8_t sfx;          /* $B5-$F7 */
} FfPending;

typedef struct {
    uint64_t deadline;    /* when the next sound frame is due; 0: at once */
    FfPending pending;
} FfAudio;

/* Start over: the console was reset. */
void ffaudio_clear(FfAudio *a);
/* The time starts over (pause, menu, a state put back): no catching up. What
 * is owed to the driver stays. */
void ffaudio_rest(FfAudio *a);

/* Once a frame: 1 if it is a sound frame. With fast forward off every frame
 * is one. */
int ffaudio_frame(FfAudio *a, int fast_forward, uint64_t now_ns);

/* The sound DoSoundQueue (ps4.sound_driver.asm) would take from the four
 * slots, or 0 if it would take none. */
uint8_t ffaudio_winner(const uint8_t queue[FFAUDIO_SLOTS]);

/* What the driver's next tick does with its queue. */
typedef enum {
    FFAUDIO_WAITS,   /* leaves it: no VInt, or the music is paused */
    FFAUDIO_READS,
    FFAUDIO_WIPES    /* clears it unread: a fade's last tick (StopAllSound) */
} FfDriver;

/* Before a VInt, with the queue at $FF500A. `sound_frame`: the driver is to
 * run. With nothing owed, a sound frame's queue is left as it is -- except in
 * fast forward before a wipe, where the game's requests are taken first. */
void ffaudio_exchange(FfAudio *a, uint8_t queue[FFAUDIO_SLOTS], int sound_frame, int fast_forward,
                      FfDriver driver);

/* The driver's RAM from $FF5000, as far as is read here. */
#define FFAUDIO_FADE   0x04   /* steps of the fade left; 0: none */
#define FFAUDIO_WAIT   0x06   /* ticks to the fade's next step */
#define FFAUDIO_PAUSED 0x07
#define FFAUDIO_QUEUE  0x0A

/* A frame's VInt: the queue exchanged, then `interrupt` run with the driver
 * held unless this is a sound frame. `fires`: the VInt will be taken. */
void ffaudio_vint(FfAudio *a, uint8_t *driver_ram, int sound_frame, int fast_forward, int fires,
                  void (*interrupt)(void));
/* 1 while ffaudio_vint holds the driver (psiv_sound_tick returns 0) */
int ffaudio_held(void);

int ffaudio_owes(const FfAudio *a);

/* rewind.c: what is owed belongs to the moment kept (out NULL: the size);
 * load returns the bytes it took and starts the time over */
size_t ffaudio_state_save(const FfAudio *a, uint8_t *out);
size_t ffaudio_state_load(FfAudio *a, const uint8_t *in);

#endif
