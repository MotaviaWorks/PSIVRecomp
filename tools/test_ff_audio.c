/* From the repository root with GCC, no ROM required:
 * gcc -std=c11 -Wall -Wextra -Werror -O2 tools/test_ff_audio.c -o ff-audio-test && ./ff-audio-test
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../runtime/ffaudio.c"

#define F FFAUDIO_FRAME_NS
#define MS 1000000ull

/* one game frame as frame.c runs it: what the driver would take, or 0 */
static uint8_t frame(FfAudio *a, int ff, uint64_t now, uint8_t s0, uint8_t s1, uint8_t s2, uint8_t s3, int *sounded) {
    uint8_t q[4] = {s0, s1, s2, s3};
    int sound = ffaudio_frame(a, ff, now);
    ffaudio_exchange(a, q, sound, ff, FFAUDIO_READS);
    if (sounded) *sounded = sound;
    return sound ? ffaudio_winner(q) : 0;
}

/* a skipped frame's request, or a sound frame's delivery, without the clock */
static uint8_t step(FfAudio *a, int sound, uint8_t id) {
    uint8_t q[4] = {id, 0, 0, 0};
    ffaudio_exchange(a, q, sound, 1, FFAUDIO_READS);
    return sound ? ffaudio_winner(q) : (assert(!q[0] && !q[1] && !q[2] && !q[3]), 0);
}

/* what is owed, in the order the driver gets it */
static void expect(FfAudio *a, const uint8_t *want, int n) {
    for (int i = 0; i < n; i++) {
        uint8_t got = step(a, 1, 0);
        if (got != want[i]) fprintf(stderr, "delivery %d: got %02X, want %02X\n", i, got, want[i]);
        assert(got == want[i]);
    }
    assert(!ffaudio_owes(a));
}
#define EXPECT(a, ...) do { const uint8_t w_[] = {__VA_ARGS__}; expect((a), w_, (int)sizeof w_); } while (0)
#define SKIP(a, ...) do { const uint8_t s_[] = {__VA_ARGS__}; \
    for (size_t i_ = 0; i_ < sizeof s_; i_++) step((a), 0, s_[i_]); } while (0)

/* DoSoundQueue as written (sound/ps4.sound_driver.asm), with SndPriorities:
 * $81-$B4 $80, $B5-$FB $7F, $FC-$FE $80 (the ROMs' bytes, both) */
static uint8_t asm_queue(const uint8_t in[4], uint8_t current) {
    uint8_t table[128];
    memset(table, 0x7F, sizeof table);
    memset(table, 0x80, 0x34);
    memset(table + (0xFC - 0x81), 0x80, 3);
    table[0xFF - 0x81] = 0x05;
    uint8_t d3 = current, chosen = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t id = in[i];
        if (id < 0x81) continue;
        uint8_t d2 = table[(id - 0x81) & 0x7F];
        if (d2 < d3) continue;
        d3 = d2;
        chosen = id;
    }
    return chosen == 0xFF ? 0 : chosen;      /* (PlaySoundID: nothing) */
}

static void test_winner(void) {
    /* every pair of bytes, and a spread of fours, against the original's rule;
     * the current priority ($FF5000) is 0, or $7F after an effect */
    for (int x = 0; x < 256; x++)
        for (int y = 0; y < 256; y++) {
            uint8_t q[4] = {(uint8_t)x, (uint8_t)y, 0, 0};
            assert(ffaudio_winner(q) == asm_queue(q, 0));
            assert(ffaudio_winner(q) == asm_queue(q, 0x7F));
        }
    uint32_t r = 1;
    for (int n = 0; n < 200000; n++) {
        uint8_t q[4];
        for (int i = 0; i < 4; i++) { r = r * 1103515245u + 12345u; q[i] = (uint8_t)(r >> 16); }
        assert(ffaudio_winner(q) == asm_queue(q, 0x7F));
    }
}

static void test_pacing(void) {
    FfAudio a;
    ffaudio_clear(&a);
    /* not fast forward: every frame, however close together */
    for (int i = 0; i < 100; i++) assert(ffaudio_frame(&a, 0, 1000 * MS + (uint64_t)i * MS));

    /* 10 s of frames 2 ms apart: a sound frame each F, no more */
    ffaudio_clear(&a);
    int n = 0;
    uint64_t last = 0, t0 = 5000 * MS;
    for (uint64_t t = t0; t < t0 + 10000 * MS; t += 2 * MS)
        if (ffaudio_frame(&a, 1, t)) {
            if (last) assert(t - last >= F - 2 * MS && t - last <= F + 2 * MS);
            last = t;
            n++;
        }
    assert(n == 600);                            /* ceil(10 s * 59.92) */

    /* frames slower than 60 a second: each is a sound frame */
    ffaudio_clear(&a);
    for (int i = 0; i < 100; i++) assert(ffaudio_frame(&a, 1, t0 + (uint64_t)i * 20 * MS));

    /* a long stall: one sound frame, then the pace again, no burst */
    ffaudio_clear(&a);
    assert(ffaudio_frame(&a, 1, t0));
    uint64_t late = t0 + 2000 * MS;
    assert(ffaudio_frame(&a, 1, late));
    for (int i = 1; i < 16; i++) assert(!ffaudio_frame(&a, 1, late + (uint64_t)i * MS));
    assert(ffaudio_frame(&a, 1, late + F));

    /* a short stall is made up, at most FFAUDIO_CATCHUP + 1 frames */
    ffaudio_clear(&a);
    assert(ffaudio_frame(&a, 1, t0));
    late = t0 + F + FFAUDIO_CATCHUP * F;
    n = 0;
    while (ffaudio_frame(&a, 1, late)) n++;
    assert(n == FFAUDIO_CATCHUP + 1);

    /* pause, menu, rewind: the time starts over, no catching up */
    ffaudio_clear(&a);
    assert(ffaudio_frame(&a, 1, t0));
    ffaudio_rest(&a);
    late = t0 + 3 * F;                           /* (within what would be made up) */
    assert(ffaudio_frame(&a, 1, late));
    assert(!ffaudio_frame(&a, 1, late + MS));
}

/* fast forward on and off and on: fast frames never add sound frames */
static void test_toggle(void) {
    FfAudio a;
    ffaudio_clear(&a);
    uint64_t t = 1000 * MS;
    int sound;
    frame(&a, 0, t, 0, 0, 0, 0, &sound);
    assert(sound);
    for (int i = 0; i < 1000; i++) {             /* 1 ms of fast forward after each normal frame */
        frame(&a, 1, t + MS, 0, 0, 0, 0, &sound);
        assert(!sound);
        t += F;
        frame(&a, 0, t, 0, 0, 0, 0, &sound);
        assert(sound);
    }
    /* many toggles within one frame's time: at most the one sound frame due */
    int n = 0;
    for (int i = 1; i <= 16; i++) {
        frame(&a, 1, t + (uint64_t)i * MS, 0, 0, 0, 0, &sound);
        n += sound;
    }
    assert(!n);
}

/* main_sdl.c's pacing around the VInt: a normal frame waits (SDL_DelayPrecise)
 * until a frame after the last one, a fast one does not wait and moves the
 * pacing to now. `stamp_first`: the time handed to ffaudio is the one from
 * before the wait (as the first version of the port did), else after it. Fast
 * forward is `on` frames of every `on + off`. */
static void paced_toggle(int on, int off, int jitter, int stamp_first) {
    FfAudio a;
    ffaudio_clear(&a);
    const uint64_t start = 1000 * MS, length = 20000 * MS;
    uint64_t t = start, next = start, last = start, second[64] = {0};
    uint32_t r = 1;
    long sounds = 0;
    for (long i = 0; t - start < length; i++) {
        r = r * 1103515245u + 12345u;
        t += 3 * MS + (jitter ? (r >> 16) % 1000 * (MS / 1000) : 0);     /* the frame's work */
        int ff = i % (on + off) < on;
        uint64_t stamp = t;
        if (ff) next = t;
        else {
            next += F;
            if (next > t) t = next;                                      /* the wait */
            else if (t - next > 4 * F) next = t;
        }
        if (!stamp_first) stamp = t;
        if (!ffaudio_frame(&a, ff, stamp)) continue;
        sounds++;
        assert(t - last <= 2 * F + 8 * MS);      /* never long enough to starve the device */
        last = t;
        /* no second of real time holds more than a second of sound and a little */
        assert(!second[sounds % 64] || t - second[sounds % 64] >= 1000 * MS);
        second[sounds % 64] = t;
    }
    double rate = (double)sounds * (double)F / (double)(t - start);
    if (rate < 0.99 || rate > 1.01) fprintf(stderr, "on %d off %d jitter %d stamp_first %d: %.3fx\n", on, off, jitter, stamp_first, rate);
    assert(rate >= 0.99 && rate <= 1.01);
}

static void test_toggle_paced(void) {
    static const int pattern[][2] = {{1, 1}, {2, 2}, {1, 9}, {5, 5}, {30, 30}, {0, 1}, {1, 0}};
    for (size_t i = 0; i < sizeof pattern / sizeof *pattern; i++)
        for (int jitter = 0; jitter < 2; jitter++)
            for (int stamp_first = 0; stamp_first < 2; stamp_first++)
                paced_toggle(pattern[i][0], pattern[i][1], jitter, stamp_first);
}

/* at the game's own speed the deadline stays within two frames of now */
static void test_deadline_bounds(void) {
    FfAudio a;
    ffaudio_clear(&a);
    uint64_t t = 1000 * MS;
    for (int i = 0; i < 100; i++) assert(ffaudio_frame(&a, 0, t + (uint64_t)i * MS));
    assert(a.deadline == t + 99 * MS + 2 * F);                  /* never further ahead */
    assert(ffaudio_frame(&a, 0, t + 1000 * MS) && a.deadline == t + 1000 * MS);       /* nor behind */
}

static void test_merge(void) {
    FfAudio a;
    ffaudio_clear(&a);

    /* nothing owed: a sound frame's queue is the driver's, all four slots */
    uint8_t q[4] = {0x85, 0xC0, 0, 0xFB}, was[4];
    memcpy(was, q, 4);
    ffaudio_exchange(&a, q, 1, 1, FFAUDIO_READS);
    assert(!memcmp(q, was, 4) && !ffaudio_owes(&a));

    /* a song outlasts the effects after it, and the last of them follows it */
    SKIP(&a, 0x85, 0xC0, 0xC1, 0xF2);
    EXPECT(&a, 0x85, 0xF2);
    /* effects before a song are cut off by it, as PlayMusic does */
    SKIP(&a, 0xC0, 0xF8, 0xFC, 0x86);
    EXPECT(&a, 0x86);
    /* the last song asked for: a map's, then the battle's, then the victory's */
    SKIP(&a, 0x85, 0x93, 0x8B);
    EXPECT(&a, 0x8B);
    /* a song, then the fade: both, in that order */
    SKIP(&a, 0x93, 0xFB);
    EXPECT(&a, 0x93, 0xFB);
    /* a fade, then a song: the song ends the fade */
    SKIP(&a, 0xFB, 0x93);
    EXPECT(&a, 0x93);
    /* a fade cuts the effects before it, not the ones after */
    SKIP(&a, 0xC0, 0xFB);
    EXPECT(&a, 0xFB);
    SKIP(&a, 0xFB, 0xC0);
    EXPECT(&a, 0xFB, 0xC0);
    /* stop all, $FE: everything before it goes */
    SKIP(&a, 0x85, 0xFB, 0xF9, 0xC0, 0xFE);
    EXPECT(&a, 0xFE);
    /* and a song asked after it still starts from the stop (a music pack's file starts over) */
    SKIP(&a, 0xFE, 0x85);
    EXPECT(&a, 0xFE, 0x85);
    /* $FC and $FD cut their own kind only; the special effects */
    SKIP(&a, 0xF8, 0xC0, 0xFC);
    EXPECT(&a, 0xFC, 0xF8);
    SKIP(&a, 0xF9, 0xC0, 0xFD);
    EXPECT(&a, 0xFD, 0xC0);
    SKIP(&a, 0xFC, 0xC0, 0xF8, 0xFA);
    EXPECT(&a, 0xFC, 0xFA, 0xC0);
    /* 0 and $01-$80 are no sound (DoSoundQueue), $FF plays nothing */
    SKIP(&a, 0x00, 0x01, 0x80, 0xFF);
    assert(!ffaudio_owes(&a));
    /* one frame's four slots are DoSoundQueue's: the song over fade and effect */
    frame(&a, 1, 1000 * MS, 0, 0, 0, 0, NULL);
    frame(&a, 1, 1001 * MS, 0x85, 0xFB, 0xC0, 0, NULL);
    EXPECT(&a, 0x85);
}

static void test_overflow(void) {
    FfAudio a;
    ffaudio_clear(&a);
    ffaudio_frame(&a, 1, 1000 * MS);
    /* a song and a fade, then a thousand frames with all four slots full */
    uint8_t q[4] = {0x85};
    ffaudio_exchange(&a, q, 0, 1, FFAUDIO_READS);
    q[0] = 0xFB;
    ffaudio_exchange(&a, q, 0, 1, FFAUDIO_READS);
    for (int i = 0; i < 1000; i++) {
        uint8_t four[4] = {0xC0, 0xC1, 0xF8, (uint8_t)(0xC2 + i % 3)};
        ffaudio_exchange(&a, four, 0, 1, FFAUDIO_READS);
    }
    EXPECT(&a, 0x85, 0xFB, 0xC4 - 2 + 999 % 3);
}

static void test_exit_and_pause(void) {
    FfAudio a;
    ffaudio_clear(&a);
    uint64_t t = 1000 * MS;
    int sound;
    frame(&a, 1, t, 0, 0, 0, 0, NULL);
    assert(!frame(&a, 1, t + MS, 0x85, 0, 0, 0, &sound) && !sound);
    assert(!frame(&a, 1, t + 2 * MS, 0xFB, 0, 0, 0, &sound) && !sound);
    /* let go of fast forward: the first normal frame hands over, the next the rest, new requests with them */
    assert(frame(&a, 0, t + 3 * MS, 0, 0, 0, 0, &sound) == 0x85 && sound);
    assert(frame(&a, 0, t + 3 * MS + F, 0xC0, 0, 0, 0, NULL) == 0xFB);
    assert(frame(&a, 0, t + 3 * MS + 2 * F, 0, 0, 0, 0, NULL) == 0xC0);
    assert(!ffaudio_owes(&a));

    /* the driver can't read its queue (music paused): kept until it can */
    step(&a, 0, 0x8B);
    uint8_t q[4] = {0};
    ffaudio_exchange(&a, q, 1, 1, FFAUDIO_WAITS);
    assert(!q[0] && ffaudio_owes(&a));
    EXPECT(&a, 0x8B);

    /* reset of the console */
    step(&a, 0, 0x85);
    ffaudio_clear(&a);
    assert(!ffaudio_owes(&a) && !a.deadline);
}

static void test_rewind(void) {
    FfAudio a;
    ffaudio_clear(&a);
    frame(&a, 1, 1000 * MS, 0, 0, 0, 0, NULL);
    step(&a, 0, 0x85);
    size_t n = ffaudio_state_save(&a, NULL);
    uint8_t kept[sizeof(FfPending)];
    assert(n == sizeof kept && ffaudio_state_save(&a, kept) == n);
    step(&a, 0, 0xFE);                           /* a later moment */
    assert(ffaudio_state_load(&a, kept) == n);
    assert(!a.deadline);                         /* sound at once, no catching up */
    EXPECT(&a, 0x85);                            /* the kept moment's request, not the later stop */
}

/* The part of UpdateSound that matters to ffaudio_vint, behind the same gate as
 * psiv_sound_tick: pause, DoFadeOut (its last step StopAllSound, clearing the
 * driver's RAM), then DoSoundQueue. */
static uint8_t ram[0x360];
static int ticks;
static uint8_t played;

static void update_sound(void) {
    played = 0;
    if (ffaudio_held()) return;
    ticks++;
    if (ram[FFAUDIO_PAUSED]) return;
    if (ram[FFAUDIO_FADE]) {
        if (ram[FFAUDIO_WAIT]) ram[FFAUDIO_WAIT]--;
        else if (!--ram[FFAUDIO_FADE]) memset(ram, 0, sizeof ram);
        else ram[FFAUDIO_WAIT] = 1;
    }
    played = ffaudio_winner(ram + FFAUDIO_QUEUE);
    memset(ram + FFAUDIO_QUEUE, 0, FFAUDIO_SLOTS);
}

/* a game frame's VInt, the game having just written `id` to Sound_Index */
static uint8_t vint(FfAudio *a, int sound, int ff, uint8_t id) {
    if (id) ram[FFAUDIO_QUEUE] = id;
    ffaudio_vint(a, ram, sound, ff, 1, update_sound);
    assert(!ffaudio_held());                     /* released after every VInt */
    return played;
}

static void fade_at(uint8_t steps, uint8_t wait) {
    memset(ram, 0, sizeof ram);
    ram[FFAUDIO_FADE] = steps;
    ram[FFAUDIO_WAIT] = wait;
}

static void test_hold_gate(void) {
    FfAudio a;
    ffaudio_clear(&a);
    fade_at(5, 1);
    ticks = 0;
    for (int i = 0; i < 10; i++) assert(!vint(&a, 0, 1, i ? 0 : 0x85));
    /* held: no tick, the fade where it was, the request out of the queue and owed */
    assert(!ticks && ram[FFAUDIO_FADE] == 5 && ram[FFAUDIO_WAIT] == 1);
    assert(!ram[FFAUDIO_QUEUE] && ffaudio_owes(&a));
    assert(vint(&a, 1, 1, 0) == 0x85 && ticks == 1 && !ffaudio_owes(&a));
    /* a VInt that is not taken: nothing paid into it */
    vint(&a, 0, 1, 0x86);
    ffaudio_vint(&a, ram, 1, 1, 0, update_sound);
    assert(ffaudio_owes(&a));
    assert(vint(&a, 1, 1, 0) == 0x86);
}

static void test_fade_last_tick(void) {
    FfAudio a;

    /* a request owed when the fade ends waits one tick, then plays */
    for (int ff = 0; ff < 2; ff++) {
        ffaudio_clear(&a);
        fade_at(1, 0);
        vint(&a, 0, 1, 0x85);
        assert(!vint(&a, 1, ff, 0) && ffaudio_owes(&a) && !ram[FFAUDIO_FADE]);
        assert(vint(&a, 1, ff, 0) == 0x85 && !ffaudio_owes(&a));
    }

    /* what the game writes on that very frame is taken too: a newer song wins */
    ffaudio_clear(&a);
    fade_at(1, 0);
    vint(&a, 0, 1, 0x85);
    assert(!vint(&a, 1, 1, 0x93));
    assert(vint(&a, 1, 1, 0) == 0x93 && !ffaudio_owes(&a));
    /* and an effect written then follows the owed song */
    ffaudio_clear(&a);
    fade_at(1, 0);
    vint(&a, 0, 1, 0x85);
    assert(!vint(&a, 1, 1, 0xC0));
    assert(vint(&a, 1, 1, 0) == 0x85);
    assert(vint(&a, 1, 1, 0) == 0xC0);

    /* nothing owed, fast forward: still taken before the wipe */
    ffaudio_clear(&a);
    fade_at(1, 0);
    assert(!vint(&a, 1, 1, 0x85) && ffaudio_owes(&a));
    assert(vint(&a, 1, 1, 0) == 0x85);
    /* nothing owed, the game's own speed: the console's behaviour, the request goes */
    ffaudio_clear(&a);
    fade_at(1, 0);
    assert(!vint(&a, 1, 0, 0x85) && !ffaudio_owes(&a));
    assert(!vint(&a, 1, 0, 0));

    /* a tick earlier it is not the last one: delivered as ever */
    ffaudio_clear(&a);
    fade_at(1, 1);
    vint(&a, 0, 1, 0x85);
    assert(vint(&a, 1, 1, 0) == 0x85);
    ffaudio_clear(&a);
    fade_at(2, 0);
    vint(&a, 0, 1, 0x85);
    assert(vint(&a, 1, 1, 0) == 0x85);

    /* paused on the last step: no fade, no wipe; owed until the music goes on */
    ffaudio_clear(&a);
    fade_at(1, 0);
    ram[FFAUDIO_PAUSED] = 1;
    vint(&a, 0, 1, 0x85);
    assert(!vint(&a, 1, 1, 0) && ffaudio_owes(&a) && ram[FFAUDIO_FADE] == 1);
    ram[FFAUDIO_PAUSED] = 0;
    assert(!vint(&a, 1, 1, 0) && ffaudio_owes(&a));      /* now the last step */
    assert(vint(&a, 1, 1, 0) == 0x85);
}

/* empty pending state: pay() returns 0 and leaves nothing owed */
static void test_empty_pay(void) {
    FfAudio a;
    ffaudio_clear(&a);
    assert(pay(&a.pending) == 0 && !ffaudio_owes(&a));
}

/* A journey under fast forward, each change of music on its own skipped
 * frames: the field ($8C), a fade ($FB), the battle ($8F) with its effects,
 * the victory ($8B), a fade, the field again, the town ($84). Every song and
 * fade reaches the driver in order; an effect reaches it only when no song
 * or fade asked after it cuts it off. */
static void test_multi_track_transitions(void) {
    FfAudio a;
    ffaudio_clear(&a);
    uint64_t t = 1000 * MS;
    int sound;
    uint8_t got[32];
    int n = 0;
    const struct { uint64_t dt; uint8_t s0, s1; } seq[] = {
        {0,       0x8C, 0},                      /* FieldMotabia */
        {2 * MS,  0xB5, 0},                      /* an effect on the field */
        {4 * MS,  0xFB, 0},
        {17 * MS, 0, 0},
        {20 * MS, 0x8F, 0xB7},                   /* MeetThemHeadOn, an effect in the same frame */
        {24 * MS, 0xB6, 0},
        {35 * MS, 0, 0},
        {38 * MS, 0xB9, 0},                      /* the last effect of the battle */
        {52 * MS, 0, 0},
        {56 * MS, 0x8B, 0},                      /* Winners */
        {69 * MS, 0, 0},
        {73 * MS, 0xFB, 0},
        {86 * MS, 0, 0},
        {90 * MS, 0x8C, 0},
        {103 * MS, 0, 0},
        {106 * MS, 0xB5, 0},
        {109 * MS, 0x84, 0},                     /* into the town: MotabiaTown */
        {112 * MS, 0xBD, 0},
        {120 * MS, 0, 0},
        {137 * MS, 0, 0},
    };
    for (size_t i = 0; i < sizeof seq / sizeof *seq; i++) {
        uint8_t id = frame(&a, 1, t + seq[i].dt, seq[i].s0, seq[i].s1, 0, 0, &sound);
        if (sound && id) got[n++] = id;
    }
    const uint8_t want[] = {0x8C, 0xFB, 0x8F, 0xB9, 0x8B, 0xFB, 0x8C, 0x84, 0xBD};
    assert(n == (int)sizeof want && !memcmp(got, want, sizeof want));
    assert(!ffaudio_owes(&a));

    /* the same journey faster than a sound frame: only the last song, and the
     * effect asked after it */
    ffaudio_clear(&a);
    assert(frame(&a, 1, t, 0, 0, 0, 0, &sound) == 0 && sound);
    SKIP(&a, 0x8C, 0xFB, 0x8F, 0xB7, 0x8B, 0xFB, 0x8C, 0x84, 0xBC);
    EXPECT(&a, 0x84, 0xBC);
    /* songs, then a fade, then an effect: the last song, the fade, the effect */
    SKIP(&a, 0x8F, 0x8B, 0x84, 0xFB, 0xBA);
    EXPECT(&a, 0x84, 0xFB, 0xBA);
}

int main(void) {
    test_hold_gate();
    test_fade_last_tick();
    test_winner();
    test_pacing();
    test_toggle();
    test_toggle_paced();
    test_deadline_bounds();
    test_merge();
    test_overflow();
    test_exit_and_pause();
    test_rewind();
    test_empty_pay();
    test_multi_track_transitions();
    puts("test_ff_audio: ok");
    return 0;
}
