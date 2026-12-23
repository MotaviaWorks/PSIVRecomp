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
    ffaudio_exchange(a, q, sound, 1);
    if (sounded) *sounded = sound;
    return sound ? ffaudio_winner(q) : 0;
}

/* a skipped frame's request, or a sound frame's delivery, without the clock */
static uint8_t step(FfAudio *a, int sound, uint8_t id) {
    uint8_t q[4] = {id, 0, 0, 0};
    ffaudio_exchange(a, q, sound, 1);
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

static void test_merge(void) {
    FfAudio a;
    ffaudio_clear(&a);

    /* nothing owed: a sound frame's queue is the driver's, all four slots */
    uint8_t q[4] = {0x85, 0xC0, 0, 0xFB}, was[4];
    memcpy(was, q, 4);
    ffaudio_exchange(&a, q, 1, 1);
    assert(!memcmp(q, was, 4) && !ffaudio_owes(&a));

    /* a song is not lost to the effects after it; they follow it */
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
    ffaudio_exchange(&a, q, 0, 1);
    q[0] = 0xFB;
    ffaudio_exchange(&a, q, 0, 1);
    for (int i = 0; i < 1000; i++) {
        uint8_t four[4] = {0xC0, 0xC1, 0xF8, (uint8_t)(0xC2 + i % 3)};
        ffaudio_exchange(&a, four, 0, 1);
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
    ffaudio_exchange(&a, q, 1, 0);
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

int main(void) {
    test_winner();
    test_pacing();
    test_toggle();
    test_merge();
    test_overflow();
    test_exit_and_pause();
    test_rewind();
    puts("test_ff_audio: ok");
    return 0;
}
