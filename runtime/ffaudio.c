/* See ffaudio.h. */
#include "ffaudio.h"

#include <string.h>

void ffaudio_clear(FfAudio *a) { memset(a, 0, sizeof *a); }

void ffaudio_rest(FfAudio *a) { a->deadline = 0; }

int ffaudio_frame(FfAudio *a, int fast_forward, uint64_t now_ns) {
    /* at the game's own speed the deadline only follows, so that fast forward
     * switched on and off again and again can't make sound frames any faster */
    if (!fast_forward || !a->deadline) {
        a->deadline = now_ns + FFAUDIO_FRAME_NS;
        return 1;
    }
    if (now_ns < a->deadline) return 0;
    if (now_ns - a->deadline > FFAUDIO_CATCHUP * FFAUDIO_FRAME_NS) a->deadline = now_ns;
    a->deadline += FFAUDIO_FRAME_NS;
    return 1;
}

/* SndPriorities: $80 for the songs and $FC-$FE, $7F for the effects, the
 * special effects and the fade ($FB). Below $81 is not a sound; $FF is past
 * the table and PlaySoundID does nothing with it. */
static int priority(uint8_t id) {
    if (id < 0x81 || id == 0xFF) return 0;
    return id <= 0xB4 || id >= 0xFC ? 0x80 : 0x7F;
}

uint8_t ffaudio_winner(const uint8_t queue[FFAUDIO_SLOTS]) {
    uint8_t id = 0;
    int best = 1;
    for (int i = 0; i < FFAUDIO_SLOTS; i++) {
        int p = priority(queue[i]);
        if (p >= best) { best = p; id = queue[i]; }
    }
    return id;
}

static void owe(FfPending *p, uint8_t id) {
    if (id == 0xFE) {                        /* StopAllSound */
        memset(p, 0, sizeof *p);
        p->stop_all = id;
    } else if (id <= 0xB4) {                 /* PlayMusic: ends the effects and any fade */
        p->music = id;
        p->fade = p->stop_sfx = p->stop_special = p->special = p->sfx = 0;
    } else if (id == 0xFB) {                 /* FadeOut: ends the effects */
        p->fade = id;
        p->stop_sfx = p->stop_special = p->special = p->sfx = 0;
    } else if (id == 0xFC) {
        p->stop_sfx = id;
        p->sfx = 0;
    } else if (id == 0xFD) {
        p->stop_special = id;
        p->special = 0;
    } else if (id >= 0xF8) {
        p->special = id;
    } else {
        p->sfx = id;
    }
}

static uint8_t pay(FfPending *p) {
    uint8_t *order[] = {&p->stop_all, &p->music, &p->fade, &p->stop_sfx, &p->stop_special, &p->special, &p->sfx};
    for (size_t i = 0; i < sizeof order / sizeof *order; i++)
        if (*order[i]) {
            uint8_t id = *order[i];
            *order[i] = 0;
            return id;
        }
    return 0;
}

int ffaudio_owes(const FfAudio *a) {
    const FfPending *p = &a->pending;
    return p->stop_all || p->music || p->fade || p->stop_sfx || p->stop_special || p->special || p->sfx;
}

void ffaudio_exchange(FfAudio *a, uint8_t queue[FFAUDIO_SLOTS], int sound_frame, int driver_reads) {
    if (sound_frame && !ffaudio_owes(a)) return;         /* the driver's own business, untouched */
    uint8_t id = ffaudio_winner(queue);
    memset(queue, 0, FFAUDIO_SLOTS);
    if (id) owe(&a->pending, id);
    if (sound_frame && driver_reads) queue[0] = pay(&a->pending);
}

size_t ffaudio_state_save(const FfAudio *a, uint8_t *out) {
    if (out) memcpy(out, &a->pending, sizeof a->pending);
    return sizeof a->pending;
}

size_t ffaudio_state_load(FfAudio *a, const uint8_t *in) {
    memcpy(&a->pending, in, sizeof a->pending);
    ffaudio_rest(a);
    return sizeof a->pending;
}
