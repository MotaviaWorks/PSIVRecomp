/*
 * Your own music: audio files in place of the game's songs (see music.h).
 *
 * The song playing is known from $FF5020, where PlayMusic leaves its voice
 * table's address (unique for all 52 songs; table MusicPtrs at ROM $D1C40);
 * a restart from the music tracks ($FF5040 + $30 n, bit 7) coming back on.
 * A song that loops in the game (all but Winners, $8B) plays its file again
 * from the start when the file ends with no loop of its own: the game's own
 * song, going on underneath, is not let through half way (GitHub issue 6).
 * Dungeon Arrange 2 is two of the game's songs -- $B1 as Ladea Tower and the
 * Air Castle are entered, $A7 from then on -- and a file for either plays
 * for both unless each has its own (issue 7).
 * The driver's fade-out (sound command $FB) counts $FF5004 down from 15,
 * one step every other tick, then stops everything; $FF5007 pauses it.
 */
#include "music.h"
#include "m68k.h"
#include "cart.h"
#include "sound.h"
#include "par.h"
#include "wave.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEVEL 0.85f                   /* a mastered file, about the game's music level (a gain in music.ini adjusts) */
#define WAVE_ID 0x100                 /* music.ini's "wave" lines: the file a Wave Mode run plays (no song's ID) */
#define CUE_LEAD 8.0                  /* s: a battle starting this close before its part lets the file reach it */

typedef struct {
    char path[600];
    int16_t *pcm;                     /* stereo frames */
    int frames, rate;
    int loop_start, loop_end;         /* frames; loop_end 0 = no loop */
    int start;                        /* where it begins: its first sound (or music.ini's) */
    int cue[WAVE_NODES];              /* Wave Mode: where each battle's part begins (frames; -1 none) */
    float gain;
    unsigned used;
} Track;
#define SONG_WINNERS 0x8B             /* the one song the game plays once */
#define CACHE 4                       /* the battle theme, the field's, a town's, and one more */
static Track cache[CACHE];
static unsigned use_count;
/* A file is read off the game's thread (par_async): tens of megabytes take
 * the best part of a second, and the sound queue holds 50 ms. Until it is
 * in, the song that asked for it waits in silence (the chips keep to the
 * effects, as while a file plays), then starts from its beginning. */
static struct {
    Track t;                          /* the file being read: the reader's until done */
    int busy, done, ok;
} loading;
static int pending;                   /* the song going waits for its file */
static char unreadable[600];          /* the last file that could not be read: not tried again */

static char folder[600];
static int enabled, fresh = 1;
static int song, music_on;
static Track *cur;                    /* playing, or NULL */
static double pos;
static float fade = 1.0f, ramp, ramp_to;
static int paused;
static unsigned fx_fm, fx_psg;
static int log_on = -1;
/* Wave Mode's own file: from a run's start to its end, in place of every song the game
 * starts on the way (the battles', the maps'), through the console starting over between maps */
static int wave_on;                   /* the run's file plays */
static unsigned wave_for, wave_none;  /* the run (wave_serial) it plays for; the run found to have no file */
static int wave_cued = -1;            /* the battle whose part has been looked for */
static double seek = -1.0;            /* a jump under way: the level down, there, up again */

static const char *const SONGS[0x34] = {
    "Tonoe de Pon", "Inn", "Motavia Village", "Motavia Town", "Organic Beat", "Dezolis Town 1", "Now on Sale",
    "Behind the Circuit", "Machine Center", "In the Cave", "Winners", "Field Motavia", "Land Master",
    "Requiem for Lutz", "Meet Them Head-On", "Ryucross Field", "Dungeon Arrange 1", "Fal", "Temple Ngangbius",
    "Thray", "Defeat at a Blow", "Cybernetic Carnival", "Terrible Sight", "Edge of Darkness", "Dezolis Field 1",
    "Tower", "Take Off Landeel", "Dezolis Town 2", "Dezolis Field 2", "A Happy Settlement", "Suspicion",
    "The King of Terrors", "The Age of Fables", "Abyss", "Enemy Appearance", "Her Last Breath", "Pain",
    "Jijy no Rag", "Dungeon Arrange 2 (cont.)", "The Black Blood", "Red Alert", "Laughter", "Mystery",
    "The End of the Millennium", "Explosion", "Staff Roll", "The Promising Future 1", "Pao Pao",
    "Dungeon Arrange 2", "The Promising Future 2", "Dezolis de Don", "Ooze",
};

/* ------------------------------------------------------------------ WAV */
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* 16-bit PCM, what most files are: each sample's value looked up. (The
 * sum below, a sample at a time, took a second for a four-minute song with
 * the Windows C library's lrintf; the table holds the same results.) */
static int16_t pcm16[65536];
static void pcm16_table(void) {
    static int made;
    if (made) return;
    for (int x = -32768; x < 32768; x++) {
        float v = (float)x / 32768.0f;
        v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
        pcm16[(uint16_t)x] = (int16_t)lrintf(v * 32767.0f);
    }
    made = 1;
}

static int wav_load(const char *path, Track *t) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = size > 44 && size < 1024L * 1024 * 1024 ? malloc((size_t)size) : NULL;
    if (!b || fread(b, 1, (size_t)size, f) != (size_t)size) { free(b); fclose(f); return 0; }
    fclose(f);
    int ok = 0, fmt = 0, ch = 0, bits = 0, rate = 0, ls = -1, le = 0;
    const uint8_t *data = NULL;
    uint32_t dlen = 0;
    if (!memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WAVE", 4)) {
        for (long o = 12; o + 8 <= size;) {
            uint32_t n = le32(b + o + 4);
            const uint8_t *c = b + o + 8;
            if (o + 8 + (long)n > size) n = (uint32_t)(size - o - 8);
            if (!memcmp(b + o, "fmt ", 4) && n >= 16) {
                fmt = le16(c);
                ch = le16(c + 2);
                rate = (int)le32(c + 4);
                bits = le16(c + 14);
                if (fmt == 0xFFFE && n >= 26) fmt = le16(c + 24);   /* extensible: the subformat */
            } else if (!memcmp(b + o, "data", 4)) {
                data = c;
                dlen = n;
            } else if (!memcmp(b + o, "smpl", 4) && n >= 60 && le32(c + 28) > 0) {
                ls = (int)le32(c + 36 + 8);                    /* the first loop: start, end (inclusive) */
                le = (int)le32(c + 36 + 12) + 1;
            }
            o += 8 + n + (n & 1);
        }
    }
    int bps = bits / 8;
    if (data && ch >= 1 && ch <= 8 && rate >= 8000 && rate <= 192000 && bps >= 1 && bps <= 4
        && (fmt == 1 || (fmt == 3 && bits == 32))) {
        int frames = (int)(dlen / (uint32_t)(bps * ch));
        t->pcm = malloc(sizeof(int16_t) * 2 * (size_t)(frames > 0 ? frames : 1));
        if (t->pcm && fmt == 1 && bps == 2) {
            pcm16_table();
            size_t step = (size_t)ch * 2, right = ch > 1 ? 2 : 0;
            const uint8_t *s = data;
            for (int i = 0; i < frames; i++, s += step) {
                t->pcm[(size_t)i * 2] = pcm16[le16(s)];
                t->pcm[(size_t)i * 2 + 1] = pcm16[le16(s + right)];
            }
        } else if (t->pcm) {
            for (int i = 0; i < frames; i++)
                for (int k = 0; k < 2; k++) {
                    const uint8_t *s = data + ((size_t)i * (size_t)ch + (size_t)(k < ch ? k : 0)) * (size_t)bps;
                    float v;
                    if (fmt == 3) { float x; memcpy(&x, s, 4); v = x; }
                    else if (bps == 1) v = ((float)s[0] - 128.0f) / 128.0f;
                    else if (bps == 2) v = (float)(int16_t)le16(s) / 32768.0f;
                    else if (bps == 3) v = (float)((int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24) >> 8) / 8388608.0f;
                    else v = (float)(int32_t)le32(s) / 2147483648.0f;
                    v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
                    t->pcm[(size_t)i * 2 + (size_t)k] = (int16_t)lrintf(v * 32767.0f);
                }
        }
        if (t->pcm) {
            t->frames = frames;
            t->rate = rate;
            t->loop_start = ls >= 0 && ls < le && le <= frames ? ls : 0;
            t->loop_end = ls >= 0 && ls < le && le <= frames ? le : 0;
            ok = 1;
        }
    }
    free(b);
    return ok;
}

/* ------------------------------------------------------------------ which file */
static int ini_lookup(int id, char *file, size_t n, double *loop_a, double *loop_b, float *gain_db, double *start,
                      double *cue) {
    char path[700];
    snprintf(path, sizeof path, "%s/music.ini", folder);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[700];
    int named = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';') continue;
        unsigned h;
        int used;
        if (!strncmp(p, "wave", 4) && (p[4] == ' ' || p[4] == '\t' || p[4] == '=')) { h = WAVE_ID; used = 4; }
        else if (sscanf(p, "%x%n", &h, &used) != 1) continue;
        if ((int)h != id) continue;
        p += used;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '=') {                                        /* 8F = some file.wav */
            p++;
            while (*p == ' ' || *p == '\t') p++;
            size_t l = strlen(p);
            while (l && (p[l - 1] == '\n' || p[l - 1] == '\r' || p[l - 1] == ' ' || p[l - 1] == '\t')) p[--l] = 0;
            snprintf(file, n, "%s", p);
            named = 1;
        } else if (!strncmp(p, "loop", 4)) {
            double a = -1.0, b = -1.0;
            if (sscanf(p + 4, "%lf %lf", &a, &b) >= 1) { *loop_a = a; *loop_b = b; }
        } else if (!strncmp(p, "start", 5)) {
            double a;
            if (sscanf(p + 5, "%lf", &a) == 1) *start = a;
        } else if (!strncmp(p, "gain", 4)) {
            float g;
            if (sscanf(p + 4, "%f", &g) == 1) *gain_db = g;
        } else if (!strncmp(p, "cue", 3)) {                     /* wave cue 2 32.0: battle 2's part */
            int k;
            double a;
            if (sscanf(p + 3, "%d %lf", &k, &a) == 2 && k >= 1 && k <= WAVE_NODES) cue[k - 1] = a;
        }
    }
    fclose(f);
    return named;
}

static void load_job(void *ctx) {
    (void)ctx;
    loading.ok = wav_load(loading.t.path, &loading.t);
}

/* the file read: into the cache, in place of the one unused the longest
 * (never the one playing) */
static void load_finish(void) {
    loading.busy = 0;
    if (!loading.ok) {
        if (log_on > 0) printf("music: %s is not a WAV the port reads (PCM or float)\n", loading.t.path);
        snprintf(unreadable, sizeof unreadable, "%s", loading.t.path);
        free(loading.t.pcm);
        memset(&loading.t, 0, sizeof loading.t);
        return;
    }
    Track *t = NULL;
    for (int i = 0; i < CACHE; i++)
        if (&cache[i] != cur && (!t || cache[i].used < t->used)) t = &cache[i];
    free(t->pcm);
    *t = loading.t;
    memset(&loading.t, 0, sizeof loading.t);
}

static Track *track_of(int id, int *wait) {
    *wait = 0;
    char file[600] = {0}, path[1300];
    double la = -1.0, lb = -1.0, st = -1.0, cue[WAVE_NODES];
    float gdb = 0.0f;
    for (int k = 0; k < WAVE_NODES; k++) cue[k] = -1.0;
    if (!ini_lookup(id, file, sizeof file, &la, &lb, &gdb, &st, cue)) {
        if (id == WAVE_ID) snprintf(file, sizeof file, "wave.wav");
        else snprintf(file, sizeof file, "%02X.wav", id);
    }
    if (file[0] == '/' || file[0] == '\\' || (file[0] && file[1] == ':')) snprintf(path, sizeof path, "%s", file);
    else snprintf(path, sizeof path, "%s/%s", folder, file);
    Track *t = NULL;
    for (int i = 0; i < CACHE; i++) if (cache[i].pcm && !strcmp(cache[i].path, path)) t = &cache[i];
    if (!t) {
        FILE *f = fopen(path, "rb");
        if (!f) return NULL;
        fclose(f);
        char key[600];                                          /* as a track keeps its path */
        snprintf(key, sizeof key, "%s", path);
        if (!strcmp(key, unreadable)) return NULL;
        *wait = 1;
        if (loading.busy) return NULL;                          /* one read at a time: this one after it */
        memset(&loading.t, 0, sizeof loading.t);
        snprintf(loading.t.path, sizeof loading.t.path, "%s", path);
        loading.busy = 1;
        loading.ok = 0;
        par_async(load_job, NULL, &loading.done);
        if (!par_async_done(&loading.done)) return NULL;
        load_finish();                                          /* read at once (no worker: the tools) */
        *wait = 0;
        for (int i = 0; i < CACHE; i++) if (cache[i].pcm && !strcmp(cache[i].path, path)) t = &cache[i];
        if (!t) return NULL;
    }
    /* music.ini's loop and gain win over the file's own */
    if (la >= 0.0) {
        int a = (int)lround(la * t->rate), b2 = lb > la ? (int)lround(lb * t->rate) : t->frames;
        if (a < t->frames && b2 <= t->frames && a < b2) { t->loop_start = a; t->loop_end = b2; }
    }
    t->gain = powf(10.0f, gdb / 20.0f);
    /* the start: music.ini's, or the first sound (an export's or an encoder's
     * silence in front would hold up the battle) */
    t->start = 0;
    if (st >= 0.0) t->start = (int)lround(st * t->rate);
    else while (t->start < t->frames && abs(t->pcm[(size_t)t->start * 2]) < 33 && abs(t->pcm[(size_t)t->start * 2 + 1]) < 33) t->start++;
    if (t->start >= t->frames) t->start = 0;
    for (int k = 0; k < WAVE_NODES; k++) {
        int c = cue[k] >= 0.0 ? (int)lround(cue[k] * t->rate) : -1;
        t->cue[k] = c < t->frames ? c : -1;
    }
    t->used = ++use_count;
    return t;
}

/* The song's track, ready to play; or NULL: with *wait set, its file is
 * being read (ask again when no read is going), otherwise it has none. */
static Track *track_for(int id, int *wait) {
    Track *t = track_of(id, wait);
    if (!t && !*wait && (id == 0xA7 || id == 0xB1)) t = track_of(id == 0xA7 ? 0xB1 : 0xA7, wait);   /* Dungeon Arrange 2's other half */
    return t;
}

/* ------------------------------------------------------------------ following the game */
static uint32_t song_vt[0x34];

static void song_tables(void) {
    static int done;
    if (done || !m68k_rom) return;
    done = 1;
    for (int i = 0; i < 0x34; i++) {
        uint32_t p = RA(0xD1C40u) + (uint32_t)i * 4u;
        if (p + 4 > m68k_rom_size) return;
        uint32_t hdr = ((uint32_t)m68k_rom[p + 1] << 16 | (uint32_t)m68k_rom[p + 2] << 8 | m68k_rom[p + 3]);
        if (hdr + 2 > m68k_rom_size) continue;
        song_vt[i] = hdr + (uint32_t)(m68k_rom[hdr] << 8 | m68k_rom[hdr + 1]);
    }
}

void music_set_folder(const char *dir) {
    int on = dir && *dir;
    if (on && strcmp(dir, folder)) {                         /* another folder: its files */
        cur = NULL;
        wave_on = 0;
        wave_none = 0;
        for (int i = 0; i < CACHE; i++) { free(cache[i].pcm); memset(&cache[i], 0, sizeof cache[i]); }
    }
    snprintf(folder, sizeof folder, "%s", on ? dir : "");
    if (on && !enabled) fresh = 1;                           /* a song already going keeps the game's */
    enabled = on;
    if (!on) { cur = NULL; pending = 0; wave_on = 0; wave_none = 0; }
}

void music_reset(void) {
    if (!wave_on) cur = NULL;                                /* (a run's file plays on: the console starts over between maps) */
    pending = 0;
    song = music_on = 0;
    fresh = 1;
    fx_fm = fx_psg = 0;
}

void music_wave_stop(void) {
    if (!wave_on) return;
    wave_on = 0;
    seek = -1.0;
    if (cur) ramp_to = 0.0f;
    if (log_on > 0) printf("music: wave: the run is over at %.3f s\n", cur ? pos / cur->rate : -1.0);
}

/* A Wave Mode run under way: its file from the start (asked for once a run: none, and the
 * game's songs play as ever); at each battle's start, to that battle's part if music.ini
 * names one -- unless the file is in it already, or about to reach it. */
static void wave_tick(void) {
    int ws = wave_state();
    if (ws != WAVE_LOADING && ws != WAVE_WALKING && ws != WAVE_FIGHTING && ws != WAVE_RELOAD) {
        music_wave_stop();
        return;
    }
    unsigned run = wave_serial();
    if (run == wave_none) return;
    if (!wave_on || wave_for != run) {
        int wait;
        Track *t = track_for(WAVE_ID, &wait);
        if (!t) {
            if (!wait) { wave_none = run; wave_on = 0; }
            return;
        }
        wave_on = 1;
        wave_for = run;
        wave_cued = -1;
        seek = -1.0;
        cur = t;
        pos = (double)t->start;
        ramp = 0.0f;
        ramp_to = 1.0f;
        if (log_on > 0) printf("music: wave: run %u -> %s\n", run, t->path);
    }
    if (ws == WAVE_FIGHTING && wave_cued != wave_node() && cur) {
        wave_cued = wave_node();
        int c = wave_cued < WAVE_NODES ? cur->cue[wave_cued] : -1;
        int next = cur->loop_end > 0 ? cur->loop_end : cur->frames;
        for (int k = 0; k < WAVE_NODES; k++) if (cur->cue[k] > c && cur->cue[k] < next) next = cur->cue[k];
        int jump = c >= 0 && (pos < (double)c - CUE_LEAD * cur->rate || pos >= (double)next);
        if (jump) seek = (double)c;
        if (log_on > 0)
            printf("music: wave: battle %d at %.3f s%s\n", wave_cued + 1, pos / cur->rate,
                   jump ? " -> its part" : c >= 0 ? " (in its part, or about to be)" : "");
    }
}

void music_tick(void) {
    if (!enabled) return;
    if (log_on < 0) { const char *v = getenv("PSIV_MUSIC_LOG"); log_on = v ? atoi(v) : 0; }
    song_tables();
    uint32_t vt = (uint32_t)m68k_ram[0x5021] << 16 | (uint32_t)m68k_ram[0x5022] << 8 | m68k_ram[0x5023];
    int now_song = 0;
    for (int i = 0; i < 0x34; i++) if (song_vt[i] && song_vt[i] == vt) { now_song = 0x81 + i; break; }
    int playing = 0;
    for (int i = 0; i < 10; i++) if (m68k_ram[0x5040u + (unsigned)i * 0x30u] & 0x80) playing = 1;
    if (loading.busy && par_async_done(&loading.done)) load_finish();   /* a file has been read */
    wave_tick();
    if (wave_on) {                                           /* the run's file: the game's songs pass by unheard */
        fresh = 0;
        song = now_song;
        pending = 0;
    } else if (fresh) {
        fresh = 0;
        song = now_song;
        pending = 0;
    } else if (now_song != song || (playing && !music_on)) {   /* a song (re)starts */
        song = now_song;
        Track *t = song && playing ? track_for(song, &pending) : NULL;
        if (!(song && playing)) pending = 0;
        if (log_on > 0 && song)
            printf("music: song %02X %s%s%s%s\n", song, SONGS[song - 0x81], t ? " -> " : "", t ? t->path : "",
                   pending ? " (reading its file)" : "");
        cur = t;
        pos = t ? (double)t->start : 0.0;
        fade = 1.0f;
        ramp = 0.0f;
        ramp_to = 1.0f;
    }
    if (pending && !loading.busy) {                          /* the waiting song's file: in, or its turn to be read */
        Track *t = song && playing ? track_for(song, &pending) : NULL;
        if (!(song && playing)) pending = 0;
        if (t) {
            if (log_on > 0) printf("music: song %02X -> %s\n", song, t->path);
            cur = t;
            pos = (double)t->start;
            fade = 1.0f;
            ramp = 0.0f;
            ramp_to = 1.0f;
        }
    }
    if (!playing) pending = 0;
    if (cur && !playing && !wave_on) ramp_to = 0.0f;         /* the game stopped its music */
    music_on = playing;
    /* the game's fade-out: 15 steps, about 1.5 dB each */
    int fo = m68k_ram[0x5004];
    fade = !wave_on && fo && fo <= 15 ? powf(10.0f, -1.5f * (float)(15 - fo) / 20.0f) : 1.0f;   /* (a run's file plays */
    paused = !wave_on && m68k_ram[0x5007] != 0;                                                 /* through both) */
    /* the channels the sound-effect tracks hold */
    unsigned fm = 0, psg = 0;
    for (int i = 0; i < 9; i++) {
        unsigned a = 0x5220u + (unsigned)i * 0x30u;
        uint8_t flags = m68k_ram[a], chn = m68k_ram[a + 1];
        if (!(flags & 0x80)) continue;
        if (chn & 0x80) psg |= 1u << (chn >> 5 & 3);
        else if ((chn & 3) < 3) fm |= 1u << ((chn & 3) + 3 * (chn >> 2 & 1));
    }
    fx_fm = fm;
    fx_psg = psg;
}

int music_active(void) { return enabled && (cur != NULL || pending); }
int music_enabled(void) { return enabled; }
unsigned music_fx_fm(void) { return fx_fm; }
unsigned music_fx_psg(void) { return fx_psg; }

/* a stereo frame of the file at position p (frames, interpolated) */
static void frame_at(const Track *t, double p, float *l, float *r) {
    int i = (int)p;
    if (i < 0) i = 0;
    if (i + 2 > t->frames) i = t->frames - 2;
    float f = (float)(p - (double)i);
    const int16_t *a = t->pcm + (size_t)i * 2, *b = a + 2;
    *l = (float)a[0] + ((float)b[0] - (float)a[0]) * f;
    *r = (float)a[1] + ((float)b[1] - (float)a[1]) * f;
}

#define LOOP_XFADE 0.015                  /* s: the end of a pass slides into the same point a pass earlier */

void music_render(float *left, float *right) {
    *left = *right = 0.0f;
    if (!cur || paused) return;
    Track *t = cur;
    double len = (double)(t->loop_end - t->loop_start);
    if (t->loop_end > 0 && pos >= (double)t->loop_end) pos -= len;
    if ((int)pos + 1 >= t->frames) {                           /* the end, no loop: again if the game's own goes on */
        if (wave_on || !song || song == SONG_WINNERS || ramp_to == 0.0f || t->frames < 2 * t->rate) { cur = NULL; return; }
        pos = (double)t->start;
        ramp = 0.0f;
    }
    float l, r;
    frame_at(t, pos, &l, &r);
    /* the loop's seam: a rendered loop's two sides seldom meet sample for
     * sample (a synth's free-running phase, a tail cut off), so the last
     * moments of each pass are blended into what plays a pass earlier --
     * where the jump lands -- and the jump makes no click */
    if (t->loop_end > 0) {
        double xf = LOOP_XFADE * t->rate, into = pos - ((double)t->loop_end - xf);
        if (into > 0.0 && pos - len >= 0.0) {
            float w = (float)(into / xf), l2, r2;
            frame_at(t, pos - len, &l2, &r2);
            l += (l2 - l) * w;
            r += (r2 - r) * w;
        }
    }
    if (seek >= 0.0) {                                       /* a jump (Wave Mode, to a battle's part): down, there, up */
        ramp_to = 0.0f;
        if (ramp < 0.02f) { pos = seek; seek = -1.0; ramp_to = 1.0f; }
    }
    ramp += (ramp_to - ramp) * (ramp_to > ramp ? 0.004f : 0.0012f);   /* a click-free start, a short fade at a stop */
    if (ramp_to == 0.0f && ramp < 0.0005f) { cur = NULL; return; }
    float g = t->gain * fade * ramp * LEVEL;
    *left = l * g;
    *right = r * g;
    pos += (double)t->rate / (double)SOUND_RATE;
}
