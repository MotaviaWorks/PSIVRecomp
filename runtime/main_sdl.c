/*
 * SDL3 front end: window, input, audio, 60 Hz pacing, battery saves,
 * settings, crash and hang reports.
 *
 *   psiv [--rom PATH] [--save FILE] [--play]
 *
 * It opens on the launcher -- Start game, Enhanced or Classic, Settings,
 * Quit -- unless --play: straight into the game.
 *
 * Files live in the "home" folder:
 *   - the folder holding the program, when it can be written to (the Windows
 *     zip, the Linux tarball: everything stays together)
 *   - otherwise your data folder: %APPDATA%\PSIV Recomp, ~/.local/share/
 *     psiv-recomp, ~/Library/Application Support/PSIV Recomp
 *   - Android: Android/data/com.psilok.psiv/files on the shared storage
 *     (reachable over USB, for logs, music and samples)
 *   - a development build in build/native-*: the project root
 * There:
 *   psiv.ini         settings (written with defaults on first run)
 *   rom/psiv.bin     the ROM. If missing, a dump dropped into the home
 *                    folder (or rom/) installs itself; otherwise a file
 *                    dialog asks for it. Either way it's checked (.smd or
 *                    raw, or either in a .zip: unzip.h) and kept here as a
 *                    raw copy
 *   saves/psiv.srm   battery save (the cartridge's 8 KB); --save FILE plays
 *                    another, an emulator's .srm too (BizHawk, Gens, Kega
 *                    Fusion: written back in its own layout)
 *   screenshots/     F12
 *   psiv-crash.txt   written if the game hits an error or stops responding
 *
 * Default keys: arrows = D-pad, Z/X/C = A/B/C, Enter = Start, Tab (hold) =
 * fast forward, F10 = pause, F11 = fullscreen, F12 = screenshot, Esc = quit.
 * Gamepads: D-pad or left stick; x/a/b (west/south/east) = A/B/C; start.
 * Mouse: click on the field to walk there (a person or a chest: walk up to
 * it and press C); right click stops. With text up, click = C, right = B.
 * Touch (touch.h): on-screen pad and buttons; a tap elsewhere is a click.
 * Android's Back button opens the system menu.
 * Rumble (rumble.h): on the gamepad, or a phone's vibration motor.
 */
#include "bus.h"
#include "depth.h"
#include "hdtext.h"
#include "smooth.h"
#include "scalex.h"
#include "panels.h"
#include "battleui.h"
#include "fieldmenu.h"
#include "spritemod.h"
#include "algol.h"
#include "music.h"
#include "fpview.h"
#include "walkto.h"
#include "worldmap.h"
#include "titleart.h"
#include "filmart.h"
#include "translate.h"
#include "perf.h"
#include "par.h"
#include "savepages.h"
#include "autosave.h"
#include "macros.h"
#include "arena.h"
#include "arenapic.h"
#include "wave.h"
#include "rewind.h"
#include "romart.h"
#include "weather.h"
#include "fieldfx.h"
#include "between.h"
#include "battlevox.h"
#include "scenevox.h"
#include "cheats.h"
#include "journal.h"
#include "mixbus.h"
#include "rumble.h"
#ifndef _WIN32
#include "icon.h"
#endif
#include "launcher_logo.h"
#include "mwlogo.h"                                  /* the MotaviaWorks mark (PsiLok's own), a block in space: the openings, the launcher's corner */
#include "tour.h"                                    /* a new game's flight, from Algol down to Aiedo */
#include "filmspace.h"                               /* the opening film's scenes in space */
#include "legend.h"                                  /* ... and the whole of it told there */
#include "sfx.h"
#include "diag.h"
#include "frame.h"
#include "m68k.h"
#include "cart.h"
#include "ipsimport.h"
#include "sha256.h"
#include "sound.h"
#include "touch.h"
#include "discord_mark.h"
#include "ui_lang_data.h"
#include "uikit.h"
#include "unzip.h"
#include "clip.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef PSIV_HAVE_CRT_GDV_MINI
#include "crt_gdv_mini_shader.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>                       /* _commit: the bytes on the disk, not only in the system's hands */
#else
#include <unistd.h>                   /* fsync, the same */
#endif
/* Android can't run the game's own program a second time (it is a library under SDL's activity), and SDL starts no
 * programs there: the headless front end is a program of its own among the app's libraries (lib/<abi>/libpsivmaker.so,
 * the one place an app may run a program from; tools/build_android.sh), started here by hand. It makes the planets'
 * maps for a save's dive (PsiLok, 2026-12-20: "The Odin isn't doing the special map transition when a continue is
 * started"). PSIV_MAKER_EXEC: the same way on Linux, with psiv_headless beside the game (to test it) */
#if defined(SDL_PLATFORM_ANDROID) || defined(PSIV_MAKER_EXEC)
#define MAKER_OWN 1
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/wait.h>
#else
#define MAKER_OWN 0
#endif

/* The launcher's lines made with numbers or names in them ("Page %d of %d", "Delete %s?"): their words in the player's
 * language too, where it has that line (translate_format takes one only with the same %d and %s, in the same order).
 * Every snprintf here comes through this; a path's, a setting's or a key's never has a translation, so stays as it is */
#include <stdarg.h>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
static int tr_snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, n, translate_format(fmt), ap);
    va_end(ap);
    return r;
}
#ifdef snprintf                       /* (macOS's stdio.h has it as a macro: the Mac build stopped here) */
#undef snprintf
#endif
#define snprintf(buf, n, ...) tr_snprintf(buf, n, __VA_ARGS__)
#ifdef SDL_snprintf
#undef SDL_snprintf
#endif
#define SDL_snprintf(buf, n, ...) tr_snprintf(buf, n, __VA_ARGS__)

#define NTSC_FRAME_NS 16688154ull     /* 1 / 59.922751 Hz */
#define HANG_SECONDS 8

#ifndef PSIV_VERSION                  /* set by CMake: version + commit */
#define PSIV_VERSION "dev"
#endif
#define APP_NAME "PSIV Recomp"
#if defined(SDL_PLATFORM_LINUX) && !defined(SDL_PLATFORM_ANDROID)
#define PREF_NAME "psiv-recomp"       /* ~/.local/share/psiv-recomp */
#else
#define PREF_NAME APP_NAME
#endif
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
#define MOBILE 1
#define INTEGER_SCALING_DEFAULT "0"   /* a phone or handheld: fill the screen */
#else
#define MOBILE 0
#define INTEGER_SCALING_DEFAULT "1"
#endif

/* the cartridges the recompiled code matches, raw: the USA one and the Japanese original (cart.c knows them) */
#define ROM_SIZE (3u * 1024 * 1024)
static int rom_cart;                       /* CART_USA / CART_JAPAN: the one read last (read_rom_named) */

static SDL_Window *window;
static SDL_Renderer *renderer;
#ifdef PSIV_HAVE_CRT_GDV_MINI
static SDL_GPUDevice *crt_gpu_device;
static SDL_GPUShader *crt_gpu_shader;
static SDL_GPURenderState *crt_gpu_state;
static int crt_gdv_mini_init(void);
static void crt_gdv_mini_quit(void);
static int crt_gdv_mini_begin(int source_w, int source_h, int original_w, int original_h, const SDL_FRect *dst, int force);
static void crt_gdv_mini_end(void);
#endif
static SDL_Texture *texture;
static int tex_w, tex_h;
static SDL_Gamepad *pad;
static SDL_AudioStream *audio;
static uint64_t last_sram_flush;
static void clock_restart(void);
static int paused;
static char home[1024];               /* written to: settings, ROM, saves, logs */
static char base_dir[1024];           /* shipped with the program, read-only: fonts (Android: the APK's assets) */
static char font_path[1100];          /* the modern text's font, as loaded (the settings' previews draw with it too) */

/* ------------------------------------------------------------------ paths */
static void path_in_home(char *out, size_t n, const char *rel) {
    snprintf(out, n, "%s%s", home, rel);
}

static int file_exists(const char *p) {
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
}

/* A file written whole or not at all: beside the old one, then over it.
 * A half-written save is the one thing a player cannot put right, so the
 * real file is left alone until the new one is on the disk. */
static int write_bytes(FILE *f, const void *data, size_t n) {   /* ... and on the disk before it is closed */
    int ok = fwrite(data, 1, n, f) == n && fflush(f) == 0;
#ifdef _WIN32
    if (ok) ok = _commit(_fileno(f)) == 0;
#else
    if (ok) ok = fsync(fileno(f)) == 0;
#endif
    if (fclose(f)) ok = 0;
    return ok;
}

static int write_whole(const char *path, const void *data, size_t n) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    if (f) {
        if (write_bytes(f, data, n)) {
            if (SDL_RenamePath(tmp, path)) return 1;
            SDL_Log("cannot put %s in place: %s", path, SDL_GetError());
        }
        remove(tmp);
        SDL_Log("cannot write %s: it is left as it was", path);
        return 0;
    }
    f = fopen(path, "wb");             /* the folder takes no new file: the old way, in place, or not at all */
    if (!f) { SDL_Log("cannot write %s", path); return 0; }
    if (write_bytes(f, data, n)) return 1;
    SDL_Log("cannot write %s", path);
    return 0;
}

#if !defined(SDL_PLATFORM_ANDROID)
static int dir_writable(const char *dir) {
    char probe[1100];
    snprintf(probe, sizeof probe, "%s.psiv-write-test", dir);
    FILE *f = fopen(probe, "wb");
    if (!f) return 0;
    fclose(f);
    remove(probe);
    return 1;
}
#endif

/* a voiced scene's clip, by name, from the home folder's voices/scenes -- or, while takes of your own are read, from
 * their folder (clip_dir) */
static char clip_dir[200] = "voices/scenes/";
static void *scene_clip(const char *name, size_t *len) {
    char path[1200], rel[600];
    snprintf(rel, sizeof rel, "%s%s", clip_dir, name);
    path_in_home(path, sizeof path, rel);
    size_t n = 0;
    void *d = SDL_LoadFile(path, &n);
    if (!d) return NULL;
    void *copy = malloc(n);                              /* the caller frees it with free() */
    if (copy) memcpy(copy, d, n);
    SDL_free(d);
    *len = n;
    return copy;
}

/* The party's battle voices (battlevox.h). They are not part of the game: they come with the optional voice
 * pack, which puts them in the home folder's voices/scenes/battle. Files of your own in the home folder's voices
 * folder come first; a folder of takes (voices/takes/<name>/battle, as the voice booth writes them) supplies a moment
 * whole, in place of the pack's; the voices an earlier version shipped beside the program still count. */
static int voice_file(int c, int m, int k, const char *path) {
    size_t n = 0;
    void *d = SDL_LoadFile(path, &n);
    if (!d) return 0;
    int ok = battlevox_add(c, m, k, d, n);
    SDL_free(d);
    return ok;
}

static void load_battle_voices(void) {
    char tdir[1100];
    int tcount = 0, yours = 0, own = 0;
    path_in_home(tdir, sizeof tdir, "voices/takes");
    char **tnames = SDL_GlobDirectory(tdir, "*", 0, &tcount);
    battlevox_clear();
    for (int c = 0; c < VOX_CHARS; c++)
        for (int m = 0; m < VOX_MOMENTS; m++) {
            const char *who = battlevox_char_name(c), *when = battlevox_moment_name(m), *takes = NULL;
            char path[1500];
            for (int i = 0; tnames && i < tcount && !takes; i++) {
                if (strpbrk(tnames[i], "/\\")) continue;
                snprintf(path, sizeof path, "%s/%s/battle/%s_%s_1.wav", tdir, tnames[i], who, when);
                if (file_exists(path)) takes = tnames[i];
            }
            for (int k = 0; k < VOX_TAKES; k++) {
                snprintf(path, sizeof path, "%svoices/%s_%s_%d.wav", home, who, when, k + 1);
                if (voice_file(c, m, k, path)) { yours++; continue; }
                if (takes) {
                    snprintf(path, sizeof path, "%s/%s/battle/%s_%s_%d.wav", tdir, takes, who, when, k + 1);
                    own += voice_file(c, m, k, path);
                    continue;                                        /* (the pack's stay out of this moment) */
                }
                snprintf(path, sizeof path, "%svoices/scenes/battle/%s_%s_%d.wav", home, who, when, k + 1);
                if (voice_file(c, m, k, path)) continue;
                snprintf(path, sizeof path, "%svoices/%s_%s_%d.wav", base_dir, who, when, k + 1);
                voice_file(c, m, k, path);
            }
        }
    SDL_free(tnames);
    SDL_Log("voices: %d takes (%d of yours%s)", battlevox_count(), yours, own ? ", with those of your takes" : "");
}

/* ------------------------------------------------------------------ the voice pack
 * The pack (scenevox.h) is a .zip of voices/scenes -- its index,
 * scenes.txt, the clips it names, and the party's battle voices in battle/ -- unpacked into the home folder: added
 * in Mods > Audio, or dropped into the home folder (installed
 * at the start; voices/scenes/pack.txt remembers the .zip, so it is unpacked
 * once). Only .wav and .txt files under the folder holding scenes.txt are
 * written, each name checked to stay inside voices/scenes. */
#define PACK_FILE_MAX (16u << 20)            /* the biggest file a pack may hold */

typedef struct { char prefix[300], base[300]; size_t plen; int files; char err[400]; } PackJob;

static int pack_file(const char *name, size_t nlen, const uint8_t *data, size_t size, void *ud) {
    PackJob *j = ud;
    if (nlen <= j->plen || SDL_strncasecmp(name, j->prefix, j->plen)) return 1;      /* not in the pack's folder */
    char rel[300];
    size_t rlen = nlen - j->plen;
    if (rlen >= sizeof rel) return 1;
    memcpy(rel, name + j->plen, rlen);
    rel[rlen] = 0;
    for (char *c = rel; *c; c++)
        if (*c == '\\') *c = '/';
    const char *dot = strrchr(rel, '.');
    if (rel[0] == '/' || strstr(rel, "..") || strchr(rel, ':') || !dot ||
        (SDL_strcasecmp(dot, ".wav") && SDL_strcasecmp(dot, ".txt")))
        return 1;                                                                    /* never outside voices/scenes */
    char sub[400], path[1400];
    snprintf(sub, sizeof sub, "%s%s", j->base, rel);
    path_in_home(path, sizeof path, sub);
    char *slash = strrchr(path, '/');
    if (slash) { *slash = 0; SDL_CreateDirectory(path); *slash = '/'; }
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(data, 1, size, f) == size;
    if (f && fclose(f)) ok = 0;
    if (!ok) { snprintf(j->err, sizeof j->err, "couldn't write %s", path); return 0; }
    j->files++;
    return 1;
}

/* Takes of your own: voices/takes/<name>/scenes.txt and the clips it names, as the voice booth (tools/voice) writes
 * them, each folder laid over the pack (scenevox_overlay). takes_stamp: the folders' indexes as they stand (their
 * names, times and sizes), to tell a change */
static Uint64 takes_known;
static Uint64 takes_stamp(void) {
    char dir[1100];
    int count = 0;
    Uint64 now = 1469598103934665603u;
    path_in_home(dir, sizeof dir, "voices/takes");
    char **names = SDL_GlobDirectory(dir, "*", 0, &count);
    for (int i = 0; names && i < count; i++) {
        char idx[1400];
        SDL_PathInfo info;
        if (strpbrk(names[i], "/\\")) continue;
        snprintf(idx, sizeof idx, "%s/%s/scenes.txt", dir, names[i]);
        if (!SDL_GetPathInfo(idx, &info)) continue;
        for (const char *c = names[i]; *c; c++) now = (now ^ (unsigned char)*c) * 1099511628211u;
        now = (now ^ (Uint64)info.modify_time) * 1099511628211u;
        now = (now ^ info.size) * 1099511628211u;
    }
    SDL_free(names);
    return now;
}

static int load_takes(void) {
    char dir[1100];
    int count = 0, pages = 0;
    path_in_home(dir, sizeof dir, "voices/takes");
    char **names = SDL_GlobDirectory(dir, "*", 0, &count);
    for (int i = 0; names && i < count; i++) {
        char idx[1400];
        size_t n = 0;
        if (strpbrk(names[i], "/\\")) continue;
        snprintf(idx, sizeof idx, "%s/%s/scenes.txt", dir, names[i]);
        void *d = SDL_LoadFile(idx, &n);
        if (!d) continue;
        snprintf(clip_dir, sizeof clip_dir, "voices/takes/%s/", names[i]);
        int k = scenevox_overlay(d, n, scene_clip);
        SDL_free(d);
        SDL_Log("takes: %s: %d pages", names[i], k);
        pages += k;
    }
    SDL_free(names);
    snprintf(clip_dir, sizeof clip_dir, "voices/scenes/");
    takes_known = takes_stamp();
    return pages;
}

/* the installed pack, loaded (again), and your takes over it: the pages voiced */
static int load_scene_pack(void) {
    char idx[1200];
    path_in_home(idx, sizeof idx, "voices/scenes/scenes.txt");
    size_t n = 0;
    void *d = SDL_LoadFile(idx, &n);
    scenevox_unload();
    snprintf(clip_dir, sizeof clip_dir, "voices/scenes/");
    int pages = d ? scenevox_load(d, n, scene_clip) : 0;
    SDL_free(d);
    int own = load_takes();
    if (pages || own) SDL_Log("voiced scenes: %d pages%s", scenevox_pages(), own ? " (with your takes)" : "");
    return scenevox_pages();
}

/* "voices/takes/<name>/scenes.txt" (the voice booth's .zip): the name, 1; else 0 */
static int takes_name(const char *index, char *who, size_t n) {
    const char *end = strrchr(index, '/');
    if (!end) return 0;
    const char *a = end;
    while (a > index && a[-1] != '/') a--;
    if (a - index < 6 || strncmp(a - 6, "takes/", 6)) return 0;
    size_t len = (size_t)(end - a);
    if (!len || len >= n) return 0;
    for (size_t i = 0; i < len; i++)
        if (!SDL_isalnum((unsigned char)a[i]) && a[i] != '-' && a[i] != '_') return 0;
    memcpy(who, a, len);
    who[len] = 0;
    return 1;
}

/* a voice pack's .zip (a path, or the Android picker's content URI) into
 * voices/scenes -- or a .zip of takes (voices/takes/<name>/scenes.txt, the voice booth's) into voices/takes/<name>,
 * the name into `who` if it is given -- then loaded: the pages voiced (1 for takes in battle alone); 0 if it failed,
 * -1 if it isn't a voice pack (the reason in err either way) */
static int voicepack_install(const char *path, char *err, size_t errn, char *who, size_t whon) {
    size_t n = 0;
    uint8_t *zip = SDL_LoadFile(path, &n);
    if (!zip) { snprintf(err, errn, "That file couldn't be read (%s).", SDL_GetError()); return 0; }
    char index[300], name[80] = "";
    if (who) who[0] = 0;
    if (!unzip_is_zip(zip, n) || (!unzip_find(zip, n, "scenes/scenes.txt", index, sizeof index) &&
                                  !unzip_find(zip, n, "scenes.txt", index, sizeof index))) {
        SDL_free(zip);
        snprintf(err, errn, "That isn't a voice pack: a voice pack is a .zip (or .7z) with voices/scenes/scenes.txt in it.");
        return -1;
    }
    PackJob *j = calloc(1, sizeof *j);
    uint8_t *buf = malloc(PACK_FILE_MAX);
    char zerr[300] = "";
    int r = -1;
    if (j && buf) {
        j->plen = strlen(index) - strlen("scenes.txt");
        memcpy(j->prefix, index, j->plen);
        snprintf(j->base, sizeof j->base, "voices/scenes/");
        if (takes_name(index, name, sizeof name)) snprintf(j->base, sizeof j->base, "voices/takes/%s/", name);
        r = unzip_each(zip, n, buf, PACK_FILE_MAX, pack_file, j, zerr, sizeof zerr);
    } else {
        snprintf(zerr, sizeof zerr, "out of memory");
    }
    SDL_free(zip);
    free(buf);
    if (r < 0 || !j || j->err[0]) {
        snprintf(err, errn, "The voice pack couldn't be installed: %s.", j && j->err[0] ? j->err : zerr);
        free(j);
        return 0;
    }
    SDL_Log("voice pack: %d files from %s%s%s", j->files, path, name[0] ? " into voices/takes/" : "", name);
    int files = j->files;
    free(j);
    if (who) snprintf(who, whon, "%s", name);
    load_battle_voices();                                 /* (the pack's, just unpacked) */
    int pages = load_scene_pack();
    if (pages <= 0 && name[0] && files > 0) return 1;     /* takes in battle alone */
    if (pages <= 0) { snprintf(err, errn, "The voice pack was unpacked, but its index names no pages."); return 0; }
    return pages;
}

/* a voice pack's .zip (or .7z) dropped into the home folder (or beside the program)
 * installs itself at the start, once: 1 if one did (and is loaded) */
static int quip_pending;                       /* a pack unpacked itself at the start: a quip in the launcher */
static int voicepack_nearby(void) {
    char dirs[2][1100], mark[1200], last[700] = "";
    int nd = 0;
    snprintf(dirs[nd++], sizeof dirs[0], "%s", home);
    if (base_dir[0] && strcmp(base_dir, home)) snprintf(dirs[nd++], sizeof dirs[0], "%s", base_dir);
    path_in_home(mark, sizeof mark, "voices/scenes/pack.txt");
    FILE *f = fopen(mark, "rb");
    if (f) { size_t k = fread(last, 1, sizeof last - 1, f); last[k] = 0; fclose(f); }
    for (int d = 0; d < nd; d++) {
        int count = 0;
        char **names = SDL_GlobDirectory(dirs[d], "*", SDL_GLOB_CASEINSENSITIVE, &count);
        if (!names) continue;
        for (int i = 0; i < count; i++) {
            const char *dot = strrchr(names[i], '.');
            if (!dot || (SDL_strcasecmp(dot, ".zip") && SDL_strcasecmp(dot, ".7z"))) continue;
            char path[1400], id[700], err[700];
            SDL_PathInfo info;
            snprintf(path, sizeof path, "%s%s", dirs[d], names[i]);
            if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE || info.size < 1024 ||
                info.size > ((Sint64)1 << 30))
                continue;
            snprintf(id, sizeof id, "%s %lld\n", names[i], (long long)info.size);
            if (!strcmp(id, last)) continue;                                 /* unpacked already */
            int pages = voicepack_install(path, err, sizeof err, NULL, 0);
            if (pages > 0) {
                f = fopen(mark, "wb");
                if (f) { fputs(id, f); fclose(f); }
                SDL_Log("voice pack: installed %s (%d pages)", path, pages);
                quip_pending = 1;
                SDL_free(names);
                return 1;
            }
            if (pages == 0) SDL_Log("voice pack: %s: %s", path, err);           /* (not a pack: quietly) */
        }
        SDL_free(names);
    }
    return 0;
}

/* a file of the sound library, for sfx_library_load (Android: a relative path reads the APK's assets) */
static void *sound_file_read(const char *path, long *size) {
    size_t n = 0;
    void *d = SDL_LoadFile(path, &n);
    *size = (long)n;
    return d;
}
static void sound_file_done(void *d) { SDL_free(d); }

/* the voices at the start: a voice pack's .zip just dropped in (unpacked, and loaded with its battle voices), or
 * what is installed -- the battle voices, and the scenes' index (voices/scenes/scenes.txt) */
static void load_voices(void) {
    if (voicepack_nearby()) return;
    load_battle_voices();
    load_scene_pack();
}

static void find_home(void) {
    const char *base = SDL_GetBasePath();
#if defined(SDL_PLATFORM_ANDROID)
    base_dir[0] = 0;                                     /* relative paths reach the APK's assets */
#else
    snprintf(base_dir, sizeof base_dir, "%s", base ? base : "");
#endif
    snprintf(home, sizeof home, "%s", base ? base : "./");
    /* development build: build/native-<config>/psiv.exe -> project root */
    char probe[1100];
    snprintf(probe, sizeof probe, "%s../../CMakeLists.txt", home);
    if (file_exists(probe)) {
        size_t len = strlen(home);
        snprintf(home + len, sizeof home - len, "../../");
        return;
    }
#if defined(SDL_PLATFORM_ANDROID)
    const char *ext = SDL_GetAndroidExternalStoragePath();   /* Android/data/<package>/files */
    if (ext) { snprintf(home, sizeof home, "%s/", ext); return; }
#else
    /* portable: everything next to the program, if that folder takes writes
     * (not inside a macOS app bundle) */
    if (base && !strstr(base, ".app/Contents/") && dir_writable(home)) return;
#endif
    char *pref = SDL_GetPrefPath("", PREF_NAME);
    if (pref) {
        snprintf(home, sizeof home, "%s", pref);
        SDL_free(pref);
    }
}

/* a message box -- or, testing with --no-dialogs, a line in the log. Its lines are broken between words: a message
 * box is as wide as its longest line */
#define MESSAGE_COLUMNS 72
static int no_dialogs;
static char *message_wrapped(const char *text) {
    char *w = malloc(strlen(text) * 2 + 16);
    if (!w) return NULL;
    size_t k = 0;
    int col = 0;
    for (const char *p = text; *p;) {
        if (*p == '\n') { w[k++] = *p++; col = 0; continue; }
        if (*p == ' ') {                             /* (none at the start of a line it breaks) */
            if (col) { w[k++] = ' '; col++; }
            p++;
            continue;
        }
        const char *e = p;
        int len = 0;
        while (*e && *e != ' ' && *e != '\n') { len += ((unsigned char)*e & 0xC0) != 0x80; e++; }
        if (col && col + len > MESSAGE_COLUMNS) {
            while (k && w[k - 1] == ' ') k--;
            w[k++] = '\n';
            col = 0;
        }
        memcpy(w + k, p, (size_t)(e - p));
        k += (size_t)(e - p);
        col += len;
        p = e;
    }
    w[k] = 0;
    return w;
}

static void message(SDL_MessageBoxFlags kind, const char *text, SDL_Window *parent) {
    SDL_Log("%s: %s", kind == SDL_MESSAGEBOX_ERROR ? "error" : kind == SDL_MESSAGEBOX_WARNING ? "warning" : "note", text);
    if (no_dialogs) return;
    char *w = message_wrapped(TR(text));             /* (in the player's language, where it has the message) */
    SDL_ShowSimpleMessageBox(kind, "Phantasy Star IV", w ? w : text, parent);
    free(w);
}

/* a question with two answers: 1 for `yes` (Keep it is the default, for Enter and Esc alike). Testing: --test-confirm */
static const char *test_confirm;
static int confirm(const char *text, const char *yes, SDL_Window *parent) {
    SDL_Log("ask: %s", text);
    if (test_confirm) return !strcmp(test_confirm, "yes");
    if (no_dialogs) return 0;
    char *w = message_wrapped(TR(text));
    const SDL_MessageBoxButtonData buttons[2] = {
        {0, 1, TR(yes)}, {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, TR("Keep it")}};
    const SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, parent, "Phantasy Star IV", w ? w : text, 2, buttons, NULL};
    int hit = 0;
    int ok = SDL_ShowMessageBox(&box, &hit) && hit == 1;
    free(w);
    return ok;
}

/* SDL_Log output goes to psiv.log in the home folder (the window has no console) */
static FILE *log_file;

static void SDLCALL log_to_file(void *ud, int category, SDL_LogPriority priority, const char *message) {
    (void)ud; (void)category; (void)priority;
    if (!log_file) return;
    fprintf(log_file, "%s\n", message);
    fflush(log_file);
}

static void open_log(void) {
    char p[1100];
    path_in_home(p, sizeof p, "psiv.log");
    log_file = fopen(p, "w");
    SDL_SetLogOutputFunction(log_to_file, NULL);
    SDL_Log("home: %s", home);
}

/* ------------------------------------------------------------------ settings */
typedef struct { const char *key; char value[300]; const char *comment; } Setting;   /* room for a path */
static Setting settings[] = {
    {"video.scale", "3", "window size at start, in multiples of the game's resolution"},
    {"saves.last", "0", "the save made last, 1 to 12 (0: none yet): the launcher's Continue goes to it"},
    {"game.cartridge", "usa", "the cartridge played when both are installed (rom/psiv.bin and rom/psiv-jp.bin): usa, or japan (the Japanese original, Phantasy Star: Sennenki no Owari ni); the launcher's Start game switches it"},
    {"arena.best", "", "the Boss Arena: each boss's quickest win in seconds, in story order (0: not beaten yet)"},
    {"saves.page", "1", "the page of saves in use, 1 to 4, three slots each: Left / Right in the game's Save window, and past the ends of its Continue and Erase windows, turn the page (Enhanced; Classic keeps to page 1)"},
    {"video.detail", "auto", "the port's own picture (battles, modern text and menus) is drawn at up to 4 times the game's size: auto = at 3 or 2 times on a machine that cannot draw it in a frame's time, so the game never slows down for it; full = always at the display's size"},
    {"video.fullscreen", "0", "1 = start fullscreen (F11 toggles)"},
    {"video.integer_scaling", INTEGER_SCALING_DEFAULT, "1 = whole-number scaling only (sharpest) in a window; 0 = fill the window. Fullscreen always fills the screen"},
    {"video.widescreen", "1", "widescreen (other screens keep their shape): 0 off, 1 natural (more map in exploration), 2 side panels with the party in exploration; battles are wide either way"},
    {"video.wide_shape", "16:9", "the widescreen's shape: 16:9; 16:10 for a Steam Deck, or another handheld, a tablet or a laptop with such a screen; 21:9 for an ultrawide monitor (more of the world on either side; with side panels, wider cards)"},
    {"video.aspect", "square", "square = square pixels; 4:3 = the console's TV shape (pixels a bit narrower)"},
    {"video.filter", "nearest", "nearest = sharp pixels; linear = smoothed; scale2x = the Scale2x / Scale3x filter: stair-steps rounded off, nothing blurred"},
    {"video.vsync", "on", "on (the default) = each picture waits for the display's refresh: it never tears, and on a display of 60, 120, 180 or 240 Hz each stays equally long (left off by itself on one slower than the game); off = the game keeps its own time, which on a 60 Hz display answers a button a hundredth of a second sooner"},
    {"video.between", "off", "an experiment, for a display that refreshes more often than the game's 60 times a second (120, 144, 240): on = as the party walks, the map glides at the display's own rate: pictures between the game's are drawn (V-Sync is then on, whatever video.vsync says); off = the game's own 60 a second"},
    {"audio.volume", "100", "0-200 percent: everything"},
    {"audio.launcher_song", "A4", "the song the launcher plays, by its ID ($81-$B4; A4 = Her Last Breath): chosen in Bonus Modes > Jukebox"},
    {"audio.launcher_music", "on", "the launcher plays its song (Her Last Breath, or the one chosen in the Jukebox) from your ROM (the game's own sound, before the game starts; or your own file for song A4 in the music folder): on / off -- the note at the launcher's top right, M or the pad's north button switch it"},
    {"audio.music", "100", "the music, 0-100 percent: the game's songs (either chip) or your own files"},
    {"audio.effects", "100", "sound effects, 0-100 percent: the game's or the port's or yours, and the battle weather"},
    {"audio.voices", "100", "voices, 0-100 percent: the party's in battle and the voiced scenes"},
    {"enhance.mode", "enhanced", "enhanced = the port's additions below are on; classic = the original game, unchanged (Esc menu > Settings)"},
    {"enhance.battle_depth", "1", "battles drawn as layers at different depths under a gently moving camera: 0 off, 1 subtle, 2 strong (F9 cycles)"},
    {"enhance.battle_fog", "1", "drifting mist between the enemies and the party in battles: 0 off, 1 light, 2 heavy (F8 cycles)"},
    {"enhance.autosave", "on", "auto save: the game saved for you as you go -- each time the party comes to another place, and every few minutes on the way -- in a save of its own (saves/psiv-auto.srm) that the launcher's Continue and Load game take; your own saves are never touched: on / off"},
    {"enhance.macro_keep", "on", "macros that follow the party: who comes back takes their old turn in each macro again, and a ready-made macro (the Macros screen's Templates) is made anew for whoever is there; off: the game's own way, a plain Attack at the end of every macro: on / off"},
    {"enhance.save_dungeons", "off", "the game's own Save, on its Start menu, works in dungeons too (it will not, "
     "as the game stands); the few places the game names outright -- the Academy's basement, Anger Tower's second "
     "floor, the Inner Sanctuary -- stay as they are: on / off"},
    {"enhance.menu_pause", "off", "the Esc menu holds the game: off = in the story the game goes on under the menu, its music with it (nothing you press reaches it, and a voiced scene waits on its page); on = the game and its sound stop while the menu is up. The Boss Arena and Wave Mode always stop: their fights are timed"},
    {"enhance.rewind", "on", "rewind: Backspace or the left shoulder fades to white and back to about ten seconds before; held half a second, it opens a menu of how far back, with a picture of each moment (a state kept every ten seconds, the last two minutes): on / off"},
    {"enhance.trees", "on", "trees on the field sway in the breeze, light flickering through their leaves: on / off"},
    {"enhance.water", "on", "the field's living water: ripples, light, glints and foam drawn over the sea, rivers and pools: on / off"},
    {"cheat.hp", "off", "cheat: everyone's HP kept full: on / off"},
    {"cheat.tp", "off", "cheat: everyone's TP kept full: on / off"},
    {"cheat.no_battles", "off", "cheat: no random battles (set battles still happen): on / off"},
    {"cheat.half_battles", "off", "cheat: half as many random battles (set battles still happen): on / off"},
    {"cheat.money", "off", "cheat: meseta kept at 999,999: on / off"},
    {"cheat.exp", "1", "cheat: experience from battles: 1 normal, 2 double, 4 quadruple"},
    {"cheat.meseta", "1", "cheat: meseta from battles: 1 normal, 2 double, 4 quadruple"},
    {"cheat.weak", "off", "cheat: enemies have 1 HP: on / off"},
    {"touch.size", "100", "the on-screen buttons' size, percent of the usual: 60 to 160"},
    {"touch.opacity", "100", "how strongly the on-screen buttons are drawn, percent of the usual: 0 (unseen, still working) to 250"},
    {"touch.layout", "", "where the on-screen buttons stand, as Settings > Controls > Arrange buttons left them: x,y of the d-pad, of A B C, of Start and of the menu button from their usual places, in thousandths of the screen's short side (empty: the usual places)"},
    {"enhance.voices", "on", "the party's voices in battle, from the optional voice pack once it is installed (or files of your own in the voices folder): shouts as they attack, grunts when hit, a breath as they cast: on / off"},
    {"enhance.scene_voices", "on", "the voiced story scenes, from the optional voice pack once it is installed: on / off"},
    {"enhance.battle_camera", "on", "when an enemy attacks someone, the view turns to face them: the party slides along instead of overlapping (needs battle depth); off: the one in the action steps forward, the rest step back: on / off"},
    {"enhance.battle_backdrops", "on", "backdrops the port draws itself in place of the game's battle background, where it has one (Zio's stage: a sea of blue fog flowing from his feet, to every edge of the view; the Hydrofoil's battles: the open sea and sky, wherever it is; the last battle: the game's rings as a slow tunnel; with battle depth, fog, effects or widescreen on): on / off"},
    {"enhance.battle_backdrops_3d", "off", "3D backdrops: places rebuilt in 3D for the port, in layers that move apart as the view does and in the game's own size of pixel, in place of the game's flat background where there is one (the Bio-Plant and the rooms that share its background, Dezolis, Rykros); a glossy floor mirrors who stands on it: on / off"},
    {"enhance.battle_transition", "original", "an experiment: how the field gives way to a random battle: original (the game's white bars), shatter (the picture breaks like glass), slash (three cuts, and it slides apart), swirl (it winds into its middle), rush (it streaks out from its middle); about 0.8 s, the game runs on under it"},
    {"enhance.battle_strike", "on", "an experiment: when one of the party goes up to an enemy to strike it, the view cuts in close on them for as long as they are there, and back (with the modern battle menus, and battle depth, fog, effects or widescreen on): on / off"},
    {"enhance.battle_moves", "off", "one of the party who goes up to an enemy to strike is seen going there and coming back, each in their own way, and everyone standing breathes; turns take no longer (with the modern battle menus): on / off"},
    {"enhance.battle_shadows", "original", "the shadows enemies stand in, and those of the party who go up to strike them: original (solid black, as the game draws them) / soft (see-through, with a soft edge)"},
    {"enhance.battle_intro", "on", "a battle opens on a close-up of the enemies, in a flash, then the view draws back to the party (about a second; with battle depth, fog, effects or widescreen on): on / off"},
    {"enhance.battle_weather", "1", "battle weather by place: rain and storms on Motavia's grass, beaches and sea, snow on Dezolis, mist clouds on Rykros, debris in space: 0 off, 1 light, 2 heavy"},
    {"enhance.battle_weather_sound", "on", "the rain and thunder heard with the battle weather: on / off"},
    {"enhance.text", "modern", "text: modern = redrawn with the font below at full resolution; bold = the same in a bold face (Segoe UI Bold on Windows, else the bundled Noto Sans Bold); original = the game's pixel font"},
    {"enhance.menu_font", "modern", "the port's own menus (the launcher, Settings, the battle and field menus, the party bar): modern = the modern font; game = the game's own letters, from your ROM (the USA cartridge), each pixel a whole number of screen pixels"},
    {"enhance.text_roll", "on", "modern text: the dialogue's letters roll in as the game types them (each up from under its line, fading in): on / off"},
    {"enhance.text_font", "", "TrueType/OpenType font file for modern text; empty = Segoe UI on Windows, else the bundled Noto Sans"},
    {"enhance.sfx", "original", "sound effects: what plays the game's own: original = the chip; algol = the chip remastered: clean, in stereo, with room around them"},
    {"enhance.sfx_modern", "on", "modern sounds: on = use the modern sounds that are available, in place of the game's (your own in sfx/sfx.ini first, then the library that comes with the game); the rest play as enhance.sfx says; off = the game's own for all"},
    {"enhance.music", "original", "music: original = the YM2612 and PSG; algol = the chip remastered: the game's own instruments and drums, clean, in stereo, with reverb; proto = Proto Algol, the first Algol: the songs on new instruments of its own, with its own drums"},
    {"enhance.click_walk", "on", "mouse: on = a click on the field walks the party there (a person or a chest: up to it, then C to talk or open); right click stops; with text up a click is C, a right click B; touch: a tap is a click; off = clicks and taps only work the system menu"},
    {"enhance.diagonal", "on", "diagonal walking: on = two directions held walk the party diagonally, a cell at a time (not through a wall's corner; doors, exits and people are still met straight on); off = the game's four directions"},
    {"mods.enabled", "", "the mods that are on: the names of their folders in mods/ (beside the saves), a ; between them; none = no mod. Enhanced only"},
    {"enhance.custom_music", "on", "music pack: on = audio files in the music folder play in place of the game's songs (music/8F.wav, or named in music/music.ini; see runtime/music.h); off = the game's"},
    {"enhance.battle_ui", "modern", "battle menus: modern = full names, descriptions and a party bar with portraits; original = the game's windows"},
    {"enhance.battle_cards", "blue", "the party's cards in the modern battle menus: blue, or portrait (each in the color behind their portrait, which fades into it)"},
    {"enhance.group_items", "on", "the modern menu's items: on = one row a kind of item, with how many (the pack is the game's as ever: 40 items, one a slot); off = one row each, as the game lists them"},
    {"enhance.field_menu", "modern", "the field menu: modern = the port's own, on the whole screen (the main menu and the equipment screen so far; the rest are still the game's windows); original = the game's windows"},
    {"enhance.battle_fx", "1", "attack and technique effects light the scene; sparks, flashes, embers, lens flares: 0 off, 1 subtle, 2 full"},
    {"keys.up", "Up", "keyboard keys use SDL key names (e.g. Up, Z, Return, Left Shift, Keypad 8); W, A, S and D move too, unless given another job here"},
    {"keys.down", "Down", ""},
    {"keys.left", "Left", ""},
    {"keys.right", "Right", ""},
    {"keys.a", "Z", ""},
    {"keys.b", "X", ""},
    {"keys.c", "C", ""},
    {"keys.start", "Return", ""},
    {"keys.fast_forward", "Tab", "hold to run unthrottled"},
    {"keys.rewind", "Backspace", "go back about ten seconds; held, the menu of how far back (enhance.rewind)"},
    {"keys.auto_text", "V", "turn auto-advance on or off: voiced scenes move on by themselves once each line is said"},
    {"keys.encounters", "E", "random battles off, or on again (the No random battles cheat; never in the Bonus Modes)"},
    {"keys.map", "M", "the world map, and away again (enhance.world_map)"},
    {"pad.a", "x", "gamepad buttons use SDL names: a (south), b (east), x (west), y (north), start, back, leftshoulder, rightshoulder"},
    {"pad.b", "a", ""},
    {"pad.c", "b", ""},
    {"pad.start", "start", ""},
    {"pad.fast_forward", "rightshoulder", ""},
    {"pad.rewind", "leftshoulder", ""},
    {"pad.auto_text", "y", ""},
    {"pad.encounters", "leftstick", "(leftstick = L3, the left stick pressed in)"},
    {"enhance.auto_text", "off", "auto-advance in voiced scenes (the north button or V turns it on and off): on / off"},
    {"enhance.world_map", "off", "a map of the planet you walk (Motavia, Dezolis, Rykros): off / explored (only where you have been) / all -- a small one in the corner, the whole map on its key (keys.map, pad.map) or a tap on the small one; click a place on it and the party walks there"},
    {"enhance.journal_notes", "on", "a note in the corner when the story moves on (the menu's Journal says what to do next): on / off"},
    {"enhance.menu_transitions", "dramatic", "the launcher's menus: plain, or dramatic (the default) -- it opens on a montage of the story's panels and a credit, and a save started (Continue, or one picked in Load game) dives down the map of its planet to the spot it was made at; drawn from your ROM, the planets' maps made once from it (previews/), any button skips them"},   /* (Dramatic by default: PsiLok, 2026-12-04) */
    {"pad.map", "rightstick", "(rightstick = R3, the right stick pressed in)"},
    {"pad.rumble", "normal", "rumble: off, light, normal, strong -- blows landing, critical hits, enemies destroyed, the field's doors and explosions; on the gamepad, or a phone's vibration motor"},
    {"ui.language", "", "the menus' language (empty: not chosen yet, English; the first start asks) -- the launcher's, its Settings', the game's own menus' (the flag at the launcher's top right, or L): en, es, pt-BR, fr, ja, zh, ru. A translation of the game in that language, installed in Mods, is switched on with it. A file of your own, lang/<code>.txt in this folder, takes the place of the one built in (tools/translate makes one)"},
    {"ui.particles", "off", "an experiment: lights flying across the launcher's sky, behind its menus -- off, motes (soft dust drifting), streaks (shooting stars), embers (sparks rising)"},
    {"enhance.save_dive", "globe", "a save's dive (Menu transitions: dramatic): globe = the planet comes up from under the screen as a ball turning under the stars, the save's spot marked on it, then the view falls on the spot and the ball opens out into the map; map = straight down the flat map, through clouds"},
    {"enhance.dive_music", "zone", "what sounds under a save's dive (Menu transitions: dramatic): zone = the music of the place the save was made in, rising from nothing as the planet comes up, and going on into the game; menu = the launcher's song, fading as the leader lands"},
    {"enhance.film_space", "on", "the opening film: on = the whole of it in space, flown through in 3D, on to the very view of the game's title screen, from your ROM's own maps and title, once the settings' previews have them; mixed = its scenes in space flown through, all that is on the ground as it is drawn (with the film's opening.over); off = the whole film as it is drawn (and without the maps or a graphics card)"},
    {"enhance.new_game_tour", "on", "a new game by way of the opening film (Menu transitions: dramatic): after it a flight, over the star Algol, on to Motavia with Dezolis beyond it, and down into Aiedo, where the game starts; drawn from your ROM's own maps, with no music, only what there is to hear (Effects volume); any button skips it: on / off"},
    {"ui.logo", "game", "the launcher's logo: game (the game's own, from the title screen of your ROM, with the port's IV and RECOMP beside it; the port's artwork until a ROM is installed), or art (the port's artwork always)"},
    {"ui.menu_sequence", "on", "the launcher's menu, when it appears: its words come in one after another, each fading in as it slides to its place: on / off"},
    {"ui.highlight", "bar", "the launcher's highlighted choice: bar (the gold bar), or glow, an experiment -- a framed box, its words alight, lights running round it and sparks leaving it"},
    {"ui.particle_angle", "", "... and the way they fly, in degrees: 0 to the right, 90 up, 180 to the left (empty: each kind's own)"},
};
#define NSETTINGS (int)(sizeof settings / sizeof settings[0])

static const char *setting(const char *key) {
    for (int i = 0; i < NSETTINGS; i++)
        if (!strcmp(settings[i].key, key)) return settings[i].value;
    return "";
}
static int setting_int(const char *key) { return atoi(setting(key)); }

static void trim(char *s) {
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    char *b = s;
    while (*b == ' ' || *b == '\t') b++;
    memmove(s, b, strlen(b) + 1);
}

static void write_settings(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "; Phantasy Star IV port settings. Delete this file to restore the defaults.\n");
    const char *section = "";
    for (int i = 0; i < NSETTINGS; i++) {
        const char *dot = strchr(settings[i].key, '.');
        if (strncmp(section, settings[i].key, (size_t)(dot - settings[i].key)) || !*section) {
            fprintf(f, "\n[%.*s]\n", (int)(dot - settings[i].key), settings[i].key);
            section = settings[i].key;
        }
        if (*settings[i].comment) fprintf(f, "; %s\n", settings[i].comment);
        fprintf(f, "%s = %s\n", dot + 1, settings[i].value);
    }
    fclose(f);
}

static char *settings_def[NSETTINGS];               /* each setting as it is before psiv.ini is read */
static const char *setting_default(const char *key) {
    for (int i = 0; i < NSETTINGS; i++) if (!strcmp(settings[i].key, key)) return settings_def[i] ? settings_def[i] : "";
    return "";
}

static void load_settings(void) {
    char path[1100], line[600], section[32] = "";
    int has_sfx_modern = 0, has_between = 0;
    for (int i = 0; i < NSETTINGS; i++) if (!settings_def[i]) settings_def[i] = SDL_strdup(settings[i].value);
    path_in_home(path, sizeof path, "psiv.ini");
    FILE *f = fopen(path, "r");
    if (!f) { write_settings(path); return; }
    while (fgets(line, sizeof line, f)) {
        trim(line);
        if (!line[0] || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            char *e = strchr(line, ']');
            if (e) { *e = 0; snprintf(section, sizeof section, "%s", line + 1); }
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char key[96], *val = eq + 1;
        trim(line);
        trim(val);
        snprintf(key, sizeof key, "%s.%s", section, line);
        if (!SDL_strcasecmp(key, "enhance.sfx_modern")) has_sfx_modern = 1;
        if (!SDL_strcasecmp(key, "video.between")) has_between = 1;
        for (int i = 0; i < NSETTINGS; i++)
            if (!SDL_strcasecmp(settings[i].key, key)) snprintf(settings[i].value, sizeof settings[i].value, "%s", val);
    }
    fclose(f);
    /* Sound effects was one setting (modern / custom / original) before it was two: a file from then
     * keeps what it had -- modern or custom is the modern sounds on, original is them off */
    for (int i = 0; i < NSETTINGS; i++) {
        if (strcmp(settings[i].key, "enhance.sfx")) continue;
        int was_modern = !SDL_strcasecmp(settings[i].value, "modern") || !SDL_strcasecmp(settings[i].value, "custom");
        if (was_modern) snprintf(settings[i].value, sizeof settings[i].value, "original");
        if (!has_sfx_modern)
            for (int k = 0; k < NSETTINGS; k++)
                if (!strcmp(settings[k].key, "enhance.sfx_modern"))
                    snprintf(settings[k].value, sizeof settings[k].value, "%s", was_modern ? "on" : "off");
    }
    /* V-Sync was off by default until the game took its pace from the display (0.9.4; video.between came with it). A file
     * from before says off because every setting was written down at the first start, not because anybody chose it: it is
     * turned on, this once. The file is written anew, so an off in it from here on is the player's own */
    if (!has_between) {
        for (int i = 0; i < NSETTINGS; i++) {
            if (strcmp(settings[i].key, "video.vsync") || !SDL_strcasecmp(settings[i].value, "on")) continue;
            snprintf(settings[i].value, sizeof settings[i].value, "on");
            SDL_Log("settings: from before V-Sync was on by default: turned on (Settings > Display has it)");
        }
        write_settings(path);
    }
}

/* key bindings resolved from the settings */
enum { IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT, IN_A, IN_B, IN_C, IN_START, IN_FF, IN_REWIND, IN_AUTO, IN_ENCOUNTERS, IN_MAP, IN_COUNT };
static const char *in_names[IN_COUNT] = {"up", "down", "left", "right", "a", "b", "c", "start", "fast_forward",
                                         "rewind", "auto_text", "encounters", "map"};
static SDL_Scancode key_of[IN_COUNT];
static SDL_GamepadButton pad_of[IN_COUNT];
/* WASD, beside the four direction keys, wherever those work -- each unless psiv.ini gives that
 * letter another job */
static SDL_Scancode wasd_of[4];
/* a key pressed is this one's (never, for one left without: a key SDL has no name for comes as the same "unknown") */
static int is_key(SDL_Scancode sc, int in) { return sc != SDL_SCANCODE_UNKNOWN && sc == key_of[in]; }
static int dir_key(SDL_Scancode sc, int in) { return is_key(sc, in) || (sc != SDL_SCANCODE_UNKNOWN && sc == wasd_of[in]); }

static void resolve_bindings(void) {
    char k[64];
    for (int i = 0; i < IN_COUNT; i++) {
        snprintf(k, sizeof k, "keys.%s", in_names[i]);
        key_of[i] = SDL_GetScancodeFromName(setting(k));
        snprintf(k, sizeof k, "pad.%s", in_names[i]);
        pad_of[i] = *setting(k) ? SDL_GetGamepadButtonFromString(setting(k)) : SDL_GAMEPAD_BUTTON_INVALID;
    }
    static const SDL_Scancode WASD[4] = {SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D};
    for (int d = 0; d < 4; d++) {
        wasd_of[d] = WASD[d];
        for (int i = 0; i < IN_COUNT; i++) if (i != d && key_of[i] == WASD[d]) wasd_of[d] = SDL_SCANCODE_UNKNOWN;
    }
    pad_of[IN_UP] = SDL_GAMEPAD_BUTTON_DPAD_UP;
    pad_of[IN_DOWN] = SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    pad_of[IN_LEFT] = SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    pad_of[IN_RIGHT] = SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
}

static uint64_t test_ff_frame, test_ff_len;            /* --test-ff F:N: fast forward held N frames from F */
static int test_key_down(int in);                      /* --test-keys, below */

static int held(int in) {
    if (in == IN_FF && test_ff_len && frame_count >= test_ff_frame && frame_count < test_ff_frame + test_ff_len) return 1;
    if (test_key_down(in)) return 1;                   /* testing: scripted keys, as if held */
    const bool *k = SDL_GetKeyboardState(NULL);
    if (key_of[in] != SDL_SCANCODE_UNKNOWN && k[key_of[in]]) return 1;
    if (in <= IN_RIGHT && wasd_of[in] != SDL_SCANCODE_UNKNOWN && k[wasd_of[in]]) return 1;
    if (pad && pad_of[in] != SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(pad, pad_of[in])) return 1;
    if (pad && in <= IN_RIGHT) {
        const int dead = 12000;
        int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        if ((in == IN_UP && y < -dead) || (in == IN_DOWN && y > dead) ||
            (in == IN_LEFT && x < -dead) || (in == IN_RIGHT && x > dead)) return 1;
    }
    return 0;
}

static uint8_t read_input(void) {
    static const uint8_t bits[8] = {PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A, PAD_B, PAD_C, PAD_START};
    uint8_t b = 0;
    for (int i = 0; i < 8; i++)
        if (held(i)) b |= bits[i];
    return b;
}

/* ------------------------------------------------------------------ battery save */
static const char *save_arg;                /* --save FILE: this battery save instead of saves/psiv.srm */
static int sram_format = SRAM_PORT;         /* the file's own layout, kept when it's written back */

static int save_page;                       /* the page of saves in memory (savepages.h): 0 = the file itself */

/* each cartridge's saves are its own, as each cartridge has its own battery (and its own letters for the party's
 * names): the Japanese one's are saves/psiv-jp.srm and so on, an edition's (cart.h) saves/psiv-rt.srm */
static const char *save_base(void) {
    return psiv_cart == CART_JAPAN ? "saves/psiv-jp.srm" : psiv_cart == CART_RT ? "saves/psiv-rt.srm" : "saves/psiv.srm";
}

/* the save's file; a further page's: the same name with -2, -3 ... before its ending */
static void sram_path(char *out, size_t n) {
    char base[1100];
    if (save_arg) snprintf(base, sizeof base, "%s", save_arg);
    else path_in_home(base, sizeof base, save_base());
    if (!save_page) { snprintf(out, n, "%s", base); return; }
    char *dot = strrchr(base, '.');
    if (dot && (strchr(dot, '/') || strchr(dot, '\\'))) dot = NULL;    /* a dot in a folder's name */
    if (dot) snprintf(out, n, "%.*s-%d%s", (int)(dot - base), base, save_page + 1, dot);
    else snprintf(out, n, "%s-%d", base, save_page + 1);
}

/* The auto save (autosave.h): a file of its own beside the saves -- the same name with -auto before
 * its ending -- in the cartridge's layout, its one save in the first slot. The game's windows never
 * see it: to play on from it the launcher puts it in the cartridge's place for the moment the game
 * takes to load it (auto_loading), and the page of saves comes back after. */
#define AUTO_PAGE SAVEPAGES_MAX              /* as a page: one past the real ones */
static uint8_t auto_page[BUS_SRAM_SIZE];     /* as the launcher read it */
static int auto_ok;                          /* ... and it holds a save */
static int auto_loading;                     /* it is in the cartridge's place: nothing is written back */
static uint8_t auto_keep[BUS_SRAM_SIZE];     /* the page of saves meanwhile */
static uint64_t auto_note_until;             /* its note is shown until then (SDL_GetTicks) */
static void auto_path(char *out, size_t n) {
    char base[1100];
    if (save_arg) snprintf(base, sizeof base, "%s", save_arg);
    else path_in_home(base, sizeof base, save_base());
    char *dot = strrchr(base, '.');
    if (dot && (strchr(dot, '/') || strchr(dot, '\\'))) dot = NULL;
    if (dot) snprintf(out, n, "%.*s-auto%s", (int)(dot - base), base, dot);
    else snprintf(out, n, "%s-auto", base);
}

/* the save's file into memory: its size, 0 if there is none */
static size_t sram_read(void) {
    char p[1100];
    sram_path(p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    static uint8_t buf[2 * BUS_SRAM_SIZE];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    sram_format = bus_sram_import(buf, n);
    return n;
}

static void sram_load(void) {
    char p[1100];
    size_t n = sram_read();
    sram_path(p, sizeof p);
    if (n) SDL_Log("loaded %s (%u bytes, %s layout)", p, (unsigned)n, bus_sram_format_name(sram_format));
}

static void note_say(const char *msg, int ms);   /* a word over the game, for a moment (by the rewind's note) */

static int arena_mode;                     /* the Boss Arena: the cartridge holds a fight's save, never written */
static int wave_mode;                      /* ... and Wave Mode's runs (wave.h): such a session too */
static int arena_scanning, arena_scan_done, arena_scan_total;   /* its bosses' pictures being gathered, unseen */
static void sram_flush(void) {
    if (!bus_sram_dirty || auto_loading || arena_mode) return;
    char p[1100], dir[1100];
    if (!save_arg) {
        path_in_home(dir, sizeof dir, "saves");
        SDL_CreateDirectory(dir);
    }
    sram_path(p, sizeof p);
    static uint8_t buf[2 * BUS_SRAM_SIZE];
    size_t n = bus_sram_export(sram_format, buf);
    if (!write_whole(p, buf, n)) {           /* still dirty: the old save stands and the next second tries again */
        static uint64_t said;                /* ... so say so now and then, not once a second */
        uint64_t now = SDL_GetTicks();
        if (!said || now - said > 10000) {
            said = now ? now : 1;
            note_say("The save could not be written", 4000);
        }
        return;
    }
    bus_sram_dirty = 0;
}

/* Turn to another page of saves (savepages.h): the one in memory to its
 * file, that one's file into memory (a page not saved to yet: empty). */
static void save_setting_int(const char *key, int v);
static int page_go(int page) {
    sram_flush();
    if (bus_sram_dirty) return 0;                    /* not written: stay on this page */
    save_page = page;
    memset(bus_sram, 0, sizeof bus_sram);
    sram_format = SRAM_PORT;
    sram_load();
    bus_sram_dirty = 0;
    save_setting_int("saves.page", page + 1);
    return 1;
}

/* The launcher's Continue: the last save made, wherever it is in the twelve
 * slots (savepages.h tells the port of each save: saves.last). With no such
 * record -- saves from before this, or brought in from an emulator -- the
 * page written last, and on it the slot the game used last. Classic keeps
 * to the first page. The pages are read here, before the game has the
 * cartridge: nothing of this stays in memory. */
static int classic_mode(void);
static struct { int ok, page, slot, level; uint32_t meseta; } cont;
static int launch_continue;                /* Continue was chosen: the game goes straight to that save */
static int continuing_now;                 /* ... and is on its way there, unseen (savepages_continuing) */
static int dive_wait;                      /* a save's dive with the place's own music: 1 it waits, the game unseen and
                                            * unheard, till the save is loaded and asks for its song; 2 it plays (scene_play) */
static SDL_Texture *scene_hold;            /* Menu transitions: a save's dive's last picture, shown while it is (scene_start) */
static void scene_release(void);           /* ... let go as the game shows: in a flash, or dissolving into the place */
static void dive_watch(void);
static void scene_hold_draw(int ow, int oh);
static void scene_flash_draw(int ow, int oh);

/* (the pages as continue_find read them: the launcher's Load game lists what each slot holds) */
static uint8_t save_pages[SAVEPAGES_MAX][BUS_SRAM_SIZE];
#define pg save_pages

static void continue_find(void) {
    int64_t when[SAVEPAGES_MAX] = {0};
    int n = classic_mode() ? 1 : SAVEPAGES_MAX, keep = save_page;
    memset(&cont, 0, sizeof cont);
    memset(save_pages, 0, sizeof save_pages);
    for (int k = 0; k < n; k++) {
        save_page = k;
        memset(bus_sram, 0, sizeof bus_sram);
        if (sram_read()) {
            char path[1100];
            SDL_PathInfo info;
            sram_path(path, sizeof path);
            if (SDL_GetPathInfo(path, &info)) when[k] = (int64_t)info.modify_time;
        }
        memcpy(pg[k], bus_sram, sizeof bus_sram);
    }
    auto_ok = 0;                                     /* the auto save, if there is one (Enhanced) */
    memset(auto_page, 0, sizeof auto_page);
    if (!classic_mode()) {
        char path[1100];
        auto_path(path, sizeof path);
        FILE *f = fopen(path, "rb");
        if (f) {
            static uint8_t buf[2 * BUS_SRAM_SIZE];
            size_t got = fread(buf, 1, sizeof buf, f);
            fclose(f);
            memset(bus_sram, 0, sizeof bus_sram);
            bus_sram_import(buf, got);
            memcpy(auto_page, bus_sram, sizeof bus_sram);
            auto_ok = savepages_saved(auto_page, 0);
        }
    }
    save_page = keep;
    memset(bus_sram, 0, sizeof bus_sram);
    bus_sram_dirty = 0;
    sram_format = SRAM_PORT;
    int page = -1, slot = -1, last = setting_int("saves.last") - 1;
    if (last == AUTO_PAGE * 3 && auto_ok) {          /* the auto save was the last one made */
        page = AUTO_PAGE;
        slot = 0;
    } else if (last >= 0 && last / 3 < n && savepages_saved(pg[last / 3], last % 3)) {
        page = last / 3;
        slot = last % 3;
    } else {
        for (int k = 0; k < n; k++) {
            int sl = pg[k][0x13] & 3;                        /* the slot the game saved to or loaded last */
            if (!savepages_saved(pg[k], sl))
                for (sl = 0; sl < 3 && !savepages_saved(pg[k], sl); sl++) {}
            if (sl < 3 && (page < 0 || when[k] > when[page])) { page = k; slot = sl; }
        }
    }
    if (page < 0 && auto_ok) { page = AUTO_PAGE; slot = 0; }   /* no save but the auto save */
    if (page < 0) return;
    const uint8_t *d = page == AUTO_PAGE ? &auto_page[0x100]  /* the slot: Chaz's level and the party's meseta */
                     : &pg[page][0x100 + slot * 0xA00];
    cont.ok = 1;
    cont.page = page;
    cont.slot = slot;
    cont.level = d[0x409];
    cont.meseta = (uint32_t)d[0x338] << 24 | (uint32_t)d[0x339] << 16 | (uint32_t)d[0x33A] << 8 | d[0x33B];
}
#undef pg

/* what the port knows of the macros in each save (macros.h): a file beside them, saves/psiv-macros.txt */
static void macros_file_path(char *out, size_t n) {
    char base[1100];
    if (save_arg) snprintf(base, sizeof base, "%s", save_arg);
    else path_in_home(base, sizeof base, save_base());
    char *dot = strrchr(base, '.');
    if (dot && !strchr(dot, '/') && !strchr(dot, '\\')) *dot = 0;
    snprintf(out, n, "%s-macros.txt", base);
}
static void macros_note_save(int slot) {
    if (!save_arg) {
        char dir[1100];
        path_in_home(dir, sizeof dir, "saves");
        SDL_CreateDirectory(dir);
    }
    macros_saved(slot);
}
/* told of each save the game makes (savepages.h) */
static void page_saved(int page, int slot) {
    save_setting_int("saves.last", page * 3 + slot + 1);
    macros_note_save(page * 3 + slot);
}

/* an auto save, made (autosave.h): to its file, and the launcher's Continue now goes to it (saves.last
 * 13: one past the twelve) */
static void auto_write(const uint8_t *made) {
    char p[1100], dir[1100];
    if (!save_arg) {
        path_in_home(dir, sizeof dir, "saves");
        SDL_CreateDirectory(dir);
    }
    auto_path(p, sizeof p);
    if (!write_whole(p, made, AUTOSAVE_SIZE)) return;
    macros_note_save(12);
    if (setting_int("saves.last") != AUTO_PAGE * 3 + 1) save_setting_int("saves.last", AUTO_PAGE * 3 + 1);
    auto_note_until = SDL_GetTicks() + 2200;
}
/* the launcher's Continue or Load game took it: in the cartridge's place until the game has loaded it */
static void auto_swap_in(void) {
    memcpy(auto_keep, bus_sram, sizeof bus_sram);
    memcpy(bus_sram, auto_page, sizeof bus_sram);
    bus_sram_dirty = 0;
    auto_loading = 1;
}
static void auto_swap_out(void) {
    if (!auto_loading) return;
    memcpy(bus_sram, auto_keep, sizeof bus_sram);
    bus_sram_dirty = 0;
    auto_loading = 0;
    SDL_Log("auto save: loaded; page %d of the saves is back in the cartridge (its slots: %d %d %d)", save_page + 1,
            savepages_saved(bus_sram, 0), savepages_saved(bus_sram, 1), savepages_saved(bus_sram, 2));
}

/* the world map: what the party has explored (worldmap.h), kept beside the saves */
static const char *explored_file(void) {
    return psiv_cart == CART_JAPAN ? "saves/explored-jp.bin" : psiv_cart == CART_RT ? "saves/explored-rt.bin"
                                                                                  : "saves/explored.bin";
}
static void explored_load(void) {
    static uint8_t buf[WORLDMAP_FILE_SIZE];
    char path[1100];
    path_in_home(path, sizeof path, explored_file());
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    worldmap_explored_unpack(buf, n);
}
static void explored_store(void) {
    static uint8_t buf[WORLDMAP_FILE_SIZE];
    if (!worldmap_explored_dirty()) return;
    char path[1100];
    path_in_home(path, sizeof path, "saves");
    SDL_CreateDirectory(path);
    path_in_home(path, sizeof path, explored_file());
    worldmap_explored_pack(buf);
    write_whole(path, buf, sizeof buf);
}

static void quit(int code) {
    sram_flush();
    explored_store();
#ifdef PSIV_HAVE_CRT_GDV_MINI
    crt_gdv_mini_quit();
#endif
    SDL_Quit();
    exit(code);
}

/* Phones: the app can be sent to the background, and killed there, at any
 * moment. Save then (SDL calls this on the game's thread, at a frame
 * boundary), and tell the watchdog the pause is no hang. */
static volatile int backgrounded;
static void rumble_off(void);
static bool SDLCALL app_events(void *ud, SDL_Event *e) {
    (void)ud;
    switch (e->type) {
    case SDL_EVENT_TERMINATING:
    case SDL_EVENT_LOW_MEMORY:
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        backgrounded = e->type == SDL_EVENT_WILL_ENTER_BACKGROUND || backgrounded;
        sram_flush();
        explored_store();
        if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) rumble_off();
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        backgrounded = 0;
        clock_restart();                                 /* no catching up on the time away */
        break;
    default:
        break;
    }
    return true;
}

/* ------------------------------------------------------------------ crash and hang reports */
static void write_report(const char *kind, const char *text, char *path_out, size_t n) {
    path_in_home(path_out, n, "psiv-crash.txt");
    FILE *f = fopen(path_out, "w");
    if (!f) return;
    fprintf(f, "Phantasy Star IV port: %s\n%s %s on %s\nframe %llu\n\n%s\n", kind, APP_NAME, PSIV_VERSION,
            SDL_GetPlatform(), (unsigned long long)frame_count, text);
    fprintf(f, "\nPlease send this file along with what you were doing in the game.\n");
    fclose(f);
}

/* psiv --headless: the headless front end (headless_app.c) runs in place of the window */
#ifdef PSIV_NO_HEADLESS                              /* (Android: not built in) */
static int headless_main(int argc, char **argv) { (void)argc; (void)argv; return 2; }
static void headless_platform_frame(const uint32_t *pixels, int width, int height) { (void)pixels; (void)width; (void)height; }
static void headless_platform_audio(const int16_t *samples, int count) { (void)samples; (void)count; }
static void headless_platform_fatal(const char *text) { (void)text; }
#else
int headless_main(int argc, char **argv);
void headless_platform_frame(const uint32_t *pixels, int width, int height);
void headless_platform_audio(const int16_t *samples, int count);
void headless_platform_fatal(const char *text);
#endif
static int headless_mode;
static volatile int holding;                         /* the game held on purpose: the watchdog (below) leaves it alone */

void platform_fatal(const char *text) {
    if (headless_mode) { headless_platform_fatal(text); return; }
    holding = 1;                                     /* (no more frames, but no hang: while the message was up, the
                                                      * watchdog wrote its own report over this one) */
    char path[1100], msg[1400];
    write_report("fatal error", text, path, sizeof path);
    snprintf(msg, sizeof msg,
             "The game hit an error the port can't continue from.\n\nA report was saved to:\n%s\n\n%.400s",
             path, text);
    message(SDL_MESSAGEBOX_ERROR, msg, window);
    quit(1);
}

/* Watchdog: a frame normally arrives every 1/60 s. If none comes for
 * HANG_SECONDS while not paused, the game is stuck in a loop: report where.
 * The game held on purpose -- F10, or the system menu open (`holding`) -- is
 * no hang, and neither is the app in the background on a phone. */
static int SDLCALL watchdog(void *unused) {
    (void)unused;
    uint64_t last = frame_count, since = SDL_GetTicks();
    int reported = 0;
    for (;;) {
        SDL_Delay(500);
        uint64_t now_frames = *(volatile uint64_t *)&frame_count;
        if (now_frames != last || paused || holding || backgrounded) {
            last = now_frames;
            since = SDL_GetTicks();
            reported = 0;
            continue;
        }
        if (!reported && SDL_GetTicks() - since > HANG_SECONDS * 1000) {
            static char text[8192];
            char path[1100], msg[1400];
            uint32_t calls[1];
            uint32_t where = diag_callstack(calls, 1) ? calls[0] - 2 : 0;
            diag_report(text, sizeof text, "the game stopped producing frames (hang)", where, 0);
            write_report("hang", text, path, sizeof path);
            snprintf(msg, sizeof msg, "The game has stopped responding.\n\nA report was saved to:\n%s", path);
            message(SDL_MESSAGEBOX_WARNING, msg, NULL);
            reported = 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ ROM */
/* `name` is how the file is called in a message: a path, or "That file" for
 * the picker's answer (Android's is a content:// URI) */
static int read_rom_named(const char *path, const char *name, uint8_t *rom, uint32_t *size, char *err, size_t errn) {
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");      /* any path SDL opens: also Android's content:// */
    if (!io) { snprintf(err, errn, "%s can't be opened: %s", name, SDL_GetError()); return 0; }
    static uint8_t file[0x800000], unpacked[0x400200];
    size_t n = 0, got;
    while (n < sizeof file && (got = SDL_ReadIO(io, file + n, sizeof file - n)) > 0) n += got;
    SDL_CloseIO(io);
    const uint8_t *raw = file;
    int zipped = unzip_is_zip(file, n);
    if (zipped) {                                        /* most ROM sets are zipped (a .zip or a .7z): the ROM inside */
        char why[200];
        n = unzip_rom(file, n, unpacked, sizeof unpacked, why, sizeof why);
        if (!n) {
            snprintf(err, errn, "%s can't be used: %s.", name, why);
            SDL_Log("rom: %s: %s", path, why);
            return 0;
        }
        raw = unpacked;
    }
    int smd = n % 16384 == 512 && raw[8] == 0xAA && raw[9] == 0xBB;
    if ((smd ? n - 512 : n) > 0x400000) {               /* bigger than any cartridge: not this game */
        snprintf(err, errn, "%s is not a Phantasy Star IV cartridge this port can play (it's far too big).", name);
        return 0;
    }
    /* SMD copier dump: 512-byte header, 16 KB blocks of odd bytes then even bytes */
    if (smd) {
        size_t body = n - 512;
        for (size_t base = 0; base < body; base += 16384)
            for (size_t i = 0; i < 8192; i++) {
                rom[base + i * 2 + 1] = raw[512 + base + i];
                rom[base + i * 2] = raw[512 + base + 8192 + i];
            }
        n = body;
    } else {
        memcpy(rom, raw, n);
    }
    int which = cart_identify(rom, (uint32_t)n);
    if (which < 0) {
        uint8_t digest[32];
        char hex[65];
        sha256(rom, n, digest);
        for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
        snprintf(err, errn, "%s is not a Phantasy Star IV cartridge this port can play.\n\n"
                 "It needs one of two exact ROMs: Phantasy Star IV (USA), or the Japanese original, Phantasy Star: "
                 "Sennenki no Owari ni. A raw dump (.bin, .md, .gen) or an .smd. Other releases and modified (hacked "
                 "or translated) ROMs won't work.\n\n(%u bytes, SHA-256 %.16s...)",
                 name, (unsigned)n, hex);
        SDL_Log("rom: %s rejected (%s, %u bytes, sha256 %s)", path, smd ? "SMD" : "raw", (unsigned)n, hex);
        return 0;
    }
    if (!cart_available(which)) {
        snprintf(err, errn, "%s is %s, but this build of the port carries only the program for %s.", name,
                 cart_name(which), cart_name(CART_USA));
        SDL_Log("rom: %s is %s: not in this build", path, cart_name(which));
        return 0;
    }
    rom_cart = which;
    *size = (uint32_t)n;
    SDL_Log("rom: %s (%s%s, verified: %s)", path, zipped ? "zipped, " : "", smd ? "SMD, de-interleaved" : "raw",
            cart_name(which));
    return 1;
}

static int read_rom(const char *path, uint8_t *rom, uint32_t *size, char *err, size_t errn) {
    return read_rom_named(path, path, rom, size, err, errn);
}

/* where the installed copy of each cartridge is kept (an edition's: made by the Mods page, from the USA one) */
static const char *rom_installed(int cart) {
    return cart == CART_JAPAN ? "rom/psiv-jp.bin" : cart == CART_RT ? "rom/psiv-rt.bin" : "rom/psiv.bin";
}

/* Editions (cart.h): fan translations built from their own copy of the disassembly, whose program a build carries
 * (this one carries none: the table below has no row).
 * Each is made from the USA ROM by its patch, on the Mods page (Translations); a mod stands for it there (its mod.txt:
 * "edition = rt"), and while that mod is on, the edition plays in the USA cartridge's place, with saves of its own */
static const struct { int cart; const char *key, *name, *by, *folder; } EDITIONS[] = {
    {-1, "", "", "", ""},                      /* (none) */
};
static int edition_index(int cart) {
    for (int i = 0; i < (int)SDL_arraysize(EDITIONS); i++) if (EDITIONS[i].cart == cart) return i;
    return -1;
}

/* keep a raw copy as rom/psiv.bin (the Japanese cartridge: rom/psiv-jp.bin), so the next start needs nothing */
static void install_rom(const uint8_t *rom, uint32_t size) {
    char dir[1100], out[1100];
    path_in_home(dir, sizeof dir, "rom");
    SDL_CreateDirectory(dir);
    path_in_home(out, sizeof out, rom_installed(rom_cart));
    FILE *f = fopen(out, "wb");
    if (f && fwrite(rom, 1, size, f) == size) SDL_Log("rom: installed as %s", out);
    else SDL_Log("rom: cannot write %s; it will be asked for again next time", out);
    if (f) fclose(f);
}

/* first run: a dump dropped into the home folder (or rom/, or beside the
 * program) installs itself -- no dialog needed (handy on a Steam Deck) */
static int find_rom_nearby(uint8_t *rom, uint32_t *size, int want) {   /* want: that cartridge only (-1: either) */
    char dirs[3][1100];
    int nd = 0;
    snprintf(dirs[nd++], sizeof dirs[0], "%s", home);
    path_in_home(dirs[nd++], sizeof dirs[0], "rom/");
    if (base_dir[0] && strcmp(base_dir, home)) snprintf(dirs[nd++], sizeof dirs[0], "%s", base_dir);
    for (int d = 0; d < nd; d++) {
        int count = 0;
        char **names = SDL_GlobDirectory(dirs[d], "*", SDL_GLOB_CASEINSENSITIVE, &count);
        if (!names) continue;
        for (int i = 0; i < count; i++) {
            const char *dot = strrchr(names[i], '.');
            int zip = dot && (!SDL_strcasecmp(dot, ".zip") || !SDL_strcasecmp(dot, ".7z"));
            if (!dot || (!zip && SDL_strcasecmp(dot, ".bin") && SDL_strcasecmp(dot, ".md") && SDL_strcasecmp(dot, ".gen")
                         && SDL_strcasecmp(dot, ".smd") && SDL_strcasecmp(dot, ".68k")))
                continue;
            char path[1400], err[1500];
            SDL_PathInfo info;
            snprintf(path, sizeof path, "%s%s", dirs[d], names[i]);
            if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE ||
                (zip ? info.size > 0x800000 : info.size != ROM_SIZE && info.size != ROM_SIZE + 512))
                continue;
            if (read_rom(path, rom, size, err, sizeof err) && rom_cart != CART_RT && (want < 0 || rom_cart == want)) {
                SDL_free(names);
                SDL_Log("rom: found %s", path);
                return 1;
            }
        }
        SDL_free(names);
    }
    return 0;
}

static volatile int dialog_done;
static char dialog_path[1024], dialog_error[300];
static const char *test_pick;          /* testing: --test-pick FILE answers the file dialog */
static const char *test_patch;         /* testing: --test-add FILE answers the Mods page's Add a translation dialog */

static void SDLCALL on_pick(void *ud, const char *const *list, int filter) {
    (void)ud; (void)filter;
    if (!list) snprintf(dialog_error, sizeof dialog_error, "%s", SDL_GetError());   /* no picker could open */
    else if (list[0]) snprintf(dialog_path, sizeof dialog_path, "%s", list[0]);
    dialog_done = 1;
}

/* ask for the dump, check it, keep a raw copy as rom/psiv.bin (rom/psiv-jp.bin); want: that cartridge only (-1: either) */
static int welcome_rom_quiet;             /* the first start's screen has said what the ROM is: no box before the picker */
static int pick_rom(uint8_t *rom, uint32_t *size, int want) {
    char err[1500], intro[1600];
    if (want == CART_JAPAN)
        snprintf(intro, sizeof intro,
                 "Choose your copy of the Japanese original, Phantasy Star: Sennenki no Owari ni (.bin, .md, .gen or "
                 ".smd, or the .zip or .7z it came in). It's checked, then kept beside your other one, with saves of its own:\n"
                 "%srom/psiv-jp.bin", home);
    else if (want == CART_USA)
        snprintf(intro, sizeof intro,
                 "Choose your copy of Phantasy Star IV (USA) (.bin, .md, .gen or .smd, or the .zip or .7z it came in). It's "
                 "checked, then kept beside your other one, with saves of its own:\n%srom/psiv.bin", home);
    else
    snprintf(intro, sizeof intro,
             "Welcome! This port plays your own copy of Phantasy Star IV, the Mega Drive / Genesis cartridge "
             "(the USA one, or the Japanese original), and ships none of the game.\n\n"
             "Choose your ROM file next (.bin, .md, .gen or .smd, or the .zip or .7z it came in). It's checked, then "
             "kept here with your saves:\n%srom/psiv.bin\n\n"
             "You can also put the file in that folder before starting the game.", home);
    if (!welcome_rom_quiet) message(SDL_MESSAGEBOX_INFORMATION, intro, window);
    for (int tries = 0;; tries++) {
        dialog_done = 0;
        dialog_path[0] = dialog_error[0] = 0;
        if (test_pick || no_dialogs) {                       /* testing: the dialog's answer, once (or none) */
            if (!tries && test_pick) snprintf(dialog_path, sizeof dialog_path, "%s", test_pick);
            dialog_done = 1;
        } else {
#if defined(SDL_PLATFORM_ANDROID)
            SDL_ShowOpenFileDialog(on_pick, NULL, window, NULL, 0, NULL, false);   /* ROMs have no MIME type */
#else
            static const SDL_DialogFileFilter filters[] = {{"Mega Drive / Genesis ROM", "zip;smd;bin;md;gen;68k"},
                                                           {"All files", "*"}};
            SDL_ShowOpenFileDialog(on_pick, NULL, window, filters, 2, NULL, false);
#endif
        }
        while (!dialog_done) {
            SDL_Event e;
            while (SDL_PollEvent(&e))
                if (e.type == SDL_EVENT_QUIT) quit(0);
            SDL_Delay(10);
        }
        if (dialog_error[0]) {                               /* no picker on this system */
            snprintf(err, sizeof err, "A file picker couldn't open (%s).\n\nPut your ROM file in this folder and "
                     "start the game again:\n%s", dialog_error, home);
            message(SDL_MESSAGEBOX_ERROR, err, window);
            return 0;
        }
        if (!dialog_path[0]) return 0;                       /* cancelled */
        if (read_rom_named(dialog_path, "That file", rom, size, err, sizeof err)) {
            if (edition_index(rom_cart) >= 0)       /* (a patched ROM: the Mods page makes it, from the patch) */
                snprintf(err, sizeof err, "That file is %s: a patched ROM. Choose Phantasy Star IV (USA). Then add the "
                         "patch in Mods > Translations, and the port makes it.", cart_name(rom_cart));
            else if (want < 0 || rom_cart == want) break;
            else snprintf(err, sizeof err, "That file is %s. Choose %s.", cart_name(rom_cart),
                          want == CART_JAPAN ? "the Japanese original, Phantasy Star: Sennenki no Owari ni" : "Phantasy Star IV (USA)");
        }
        message(SDL_MESSAGEBOX_ERROR, err, window);
    }
    install_rom(rom, *size);
    return 1;
}


static void voice_quip(void);                  /* (with the launcher's sound, below) */
static char quip_line[200];                    /* the last quip: who and what */
static uint64_t quip_until;                    /* SDL_GetTicks: its words are shown until then */
static uint64_t quip_direct_until;             /* ... and its sound, put straight in the stream, lasts until then */

/* The ROM the game will run: looked for quietly at the start (the installed
 * copy, or a dump dropped in the folder), asked for when the game starts. */
static uint8_t rom_buf[0x400000];
static uint32_t rom_size;
static int rom_ready;                      /* verified and in rom_buf */
static char rom_problem[1500];             /* why the installed one (or --rom) can't be used */
static const char *rom_arg;                /* --rom PATH */

static void apply_enhancements(void);
/* the ROM in rom_buf is the one to play: its cartridge's program from now on, and what that cartridge has (the
 * Japanese one: its letters with a Japanese font; not yet what reads the English text) */
static void rom_take(void) {
    rom_ready = 1;
    rom_problem[0] = 0;
    cart_select(rom_cart);
    apply_enhancements();
}

static void mods_scan(void);
static int edition_on(void);
static void rom_look(void) {
    char path[1100];
    if (rom_arg) snprintf(path, sizeof path, "%s", rom_arg);
    else {
        /* the cartridge the setting names (or PSIV_CART), if installed; else whichever is. In the USA one's place, an
         * edition that is on in Mods */
        const char *want = getenv("PSIV_CART") ? getenv("PSIV_CART") : setting("game.cartridge");
        int jp = want && (!SDL_strcasecmp(want, "jp") || !SDL_strcasecmp(want, "japan"));
        mods_scan();
        int usa = edition_on();
        path_in_home(path, sizeof path, rom_installed(jp ? CART_JAPAN : usa));
        if (!file_exists(path)) path_in_home(path, sizeof path, rom_installed(jp ? usa : CART_JAPAN));
        if (!file_exists(path)) path_in_home(path, sizeof path, rom_installed(CART_USA));
    }
    if (read_rom(path, rom_buf, &rom_size, rom_problem, sizeof rom_problem)) { rom_take(); return; }
    if (!rom_arg && !file_exists(path)) rom_problem[0] = 0;          /* just not installed yet */
    if (!rom_arg && find_rom_nearby(rom_buf, &rom_size, -1)) {       /* dropped in the folder */
        install_rom(rom_buf, rom_size);
        rom_take();
    }
}

/* the game is about to start: 1 with a ROM -- what was wrong with the one
 * found, then the file dialog, if need be; 0 if none was chosen */
/* this build plays both cartridges and one is ready: the launcher's Start game switches between them */
static int rom_both(void) { return rom_ready && !rom_arg && cart_available(CART_JAPAN); }

/* the other cartridge is installed already */
static int rom_other_installed(void) {
    char path[1100];
    path_in_home(path, sizeof path, rom_installed(psiv_cart == CART_JAPAN ? edition_on() : CART_JAPAN));
    return file_exists(path);
}

static void continue_find(void);
static void save_setting_str(const char *key, const char *v);
/* play the other cartridge from now on: its ROM, its program, its saves. Not installed yet: a copy of it in the
 * folder (any name) is installed, or the file is asked for */
static void cart_switch(int to) {
    char path[1100], err[1500];
    if (to == CART_USA) to = edition_on();          /* (an edition that is on plays in the USA one's place) */
    if (to == psiv_cart || !rom_both() || !cart_available(to)) return;
    static uint8_t other[sizeof rom_buf];
    uint32_t other_size = 0;
    int keep_cart = rom_cart, got = 0;
    path_in_home(path, sizeof path, rom_installed(to));
    if (file_exists(path)) {
        got = read_rom(path, other, &other_size, err, sizeof err) && rom_cart == to;
        if (!got) SDL_Log("cartridge: %s is not %s", path, cart_name(to));
    }
    if (!got && find_rom_nearby(other, &other_size, to)) {
        install_rom(other, other_size);                       /* (as its own name: rom_cart is that cartridge) */
        got = 1;
    }
    if (!got) got = pick_rom(other, &other_size, to);
    if (!got) { rom_cart = keep_cart; return; }               /* (none chosen: this one stays) */
    memcpy(rom_buf, other, other_size);
    rom_size = other_size;
    rom_cart = to;
    rom_take();
    save_setting_str("game.cartridge", to == CART_JAPAN ? "japan" : "usa");
    continue_find();                                  /* that cartridge's saves */
    SDL_Log("cartridge: %s", cart_name(psiv_cart));
}

static int rom_ensure(void) {
    if (rom_ready) return 1;
    if (rom_problem[0]) message(SDL_MESSAGEBOX_ERROR, rom_problem, window);
    if (!pick_rom(rom_buf, &rom_size, -1)) return 0;
    rom_take();
    return 1;
}

/* ------------------------------------------------------------------ video */
static void screenshot_any(const uint32_t *pixels, int w, int h, int stride) {
    char dir[1100], path[1200];
    path_in_home(dir, sizeof dir, "screenshots");
    SDL_CreateDirectory(dir);
    snprintf(path, sizeof path, "%s/psiv_%06llu.bmp", dir, (unsigned long long)frame_count);
    SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ARGB8888, (void *)pixels, stride * 4);
    if (s) {
        SDL_SaveBMP(s, path);
        SDL_DestroySurface(s);
        SDL_Log("saved %s", path);
    }
}

/* testing hooks (see main) */
static uint64_t test_menu_frame, test_capture_frame;
static uint64_t test_map_frame;        /* --map F[:ZOOM:X:Y[:go]]: the world map opened at frame F (at that zoom step, that map pixel in
                                        * the middle; go: and the party sent there, as Enter does) */
static int test_map_zoom = -1, test_map_go;
static float test_map_x, test_map_y;
static int test_menu_settings, test_menu_journal, test_menu_page, test_menu_row;
static uint64_t test_macros_frame;                                    /* --macros F: Macro templates, open at frame F */
static uint64_t test_fast_until;                                      /* --test-fast F: no pacing before frame F */
static const char *test_menu_script;                                  /* --menu-script */
static uint64_t menu_script_passes;   /* its steps so far: the launcher's clock under a script (1/60 s a step), so
                                      * captures animate at the same pace however fast the shots are written */
static const char *test_shot;                                         /* its shot:FILE, taken at the next present */
/* For videos of the app. --record FILE: every picture it shows, raw (four bytes a pixel: blue, green, red, one
 * unused), one after another into FILE, their size in FILE.txt; written quickly enough for the app to keep its
 * real pace, so what it animates by the clock plays as it does for a player. --events LIST: steps as
 * --menu-script's (a key by SDL's name, click:X:Y, wheel:N, move:X:Y, pad:NAME; and quit), each with when:
 * pN:STEP at the Nth picture shown, fN:STEP at game frame N; taken in the order given. */
static const char *test_record_path, *test_events;
static FILE *test_record_file;
static uint64_t test_presents;
static void script_do(const char *tok);
static const char *test_capture_path;
static struct { uint64_t frame, len; uint8_t keys; } test_keys[4096]; /* --test-keys */
static int n_test_keys;

/* is this input one of the scripted keys this frame? so that whatever asks held() -- the world map's arrows, say --
 * sees them too, not only the byte the game reads */
static int test_key_down(int in) {
    static const uint8_t bits[8] = {PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A, PAD_B, PAD_C, PAD_START};
    if (!n_test_keys || in < 0 || in > 7) return 0;
    for (int i = 0; i < n_test_keys; i++)
        if (frame_count >= test_keys[i].frame && frame_count < test_keys[i].frame + test_keys[i].len &&
            (test_keys[i].keys & bits[in])) return 1;
    return 0;
}
static uint64_t test_rewind_frame;    /* --test-rewind F: a rewind asked for at frame F */
static uint64_t test_rewind_menu;     /* --test-rewind-menu F: the rewind button held at frame F (its menu) */
static int test_surprise;             /* --test-surprise: every battle starts as the party's surprise attack */

/* "Surprise Attack!": the game's word, at a battle's start, that the party has caught the enemies (they do not act
 * in the first round). It is a window the game keeps up for (battle speed + 1) x 12 frames, 36 as a rule: the very
 * frames of the opening's close-up, when the windows are out of the picture. So no one saw it (QueeQueg, on
 * 0.6.0-beta: a round played before working out why the enemies had stood still). While the opening runs, that
 * window's timer does not: the message has its own time once the view is back.
 * RAM, from the disassembly: Battle_Routine $FF4100, Battle_Routine_2 $FF4108 (bit 15: the window still opening),
 * $21 / $22 = Battle_SurpriseAttack / ...Msg, which counts $FFEE46 down from $FFEE66; Battle_Priority $FFEE45 (1:
 * the party's surprise attack, $FF: an ambush). */
static void battle_opening_message(void) {
    static int tested;
    if ((m68k_ram[0xEF00] << 8 | m68k_ram[0xEF01]) / 4 != 5) { tested = 0; return; }   /* (not in a battle) */
    /* testing: the game works out who has the first round and acts on it within one frame (the end of
     * GameMode_LoadBattle, then loc_52D6), so there is no setting Battle_Priority for it to find. Instead, what
     * loc_52D6 does when the party has it, done after it: it has just set routine 2, to wait 8 frames for $1C */
    if (test_surprise && !tested && !m68k_ram[0xEE45] && m68k_ram[0x4101] == 2 && m68k_ram[0x4103] == 0x1C
        && m68k_ram[0x4105] == 8 && !m68k_ram[0x4108] && !m68k_ram[0x4109]) {
        tested = 1;
        m68k_ram[0xEE45] = 1;
        m68k_ram[0x4101] = 0;
        m68k_ram[0x4109] = 0x21;
    }
    if (depth_intro() <= 0.02f) return;
    if (((m68k_ram[0x4108] << 8 | m68k_ram[0x4109]) & 0x7FFF) != 0x22) return;
    m68k_ram[0xEE46] = m68k_ram[0xEE66];
    m68k_ram[0xEE47] = m68k_ram[0xEE67];
}
static uint64_t test_click_frame;                                     /* --test-click */
static float test_click_x, test_click_y;
static uint64_t test_hover_frame;                                     /* --test-hover */
static uint64_t test_key_frame;                                       /* --test-key F:NAME */
static char test_key_name[32];
static float test_hover_x, test_hover_y;
static void quit(int code);

/* the system menu (below) draws over the frame while it's open */
static int menu_is_open(void);
static int menu_pauses;                    /* Settings > Game > This menu: the Esc menu holds the game (see menu_live) */
static void menu_draw(void);
static int map_open;                   /* the whole world map is up, over the game (which runs on) */
static void map_draw_mini(void);
static void map_draw_full(int ow, int oh);
static void map_textures_lost(void);
static float arena_card_alpha(void);
/* the Boss Arena's game unseen behind its card -- the party waiting on the field before a fight,
 * the field or the title after one: unheard, and the player's buttons not the game's */
static int arena_behind_card(void) {
    if (!arena_mode || arena_scanning) return 0;
    if (wave_mode) {                                 /* Wave Mode: loading, or a run over (its walks are seen) */
        int w = wave_state();
        return w == WAVE_LOADING || w == WAVE_RELOAD || w == WAVE_CLEARED || w == WAVE_LOST;
    }
    int s = arena_state();
    return arena_staging() || s == ARENA_WON || s == ARENA_LOST;
}
static void arena_card(int ow, int oh, float alpha);
static void wave_hud(int ow, int oh, float card);
static int classic_mode(void);

/* battle depth: the frame recomposed at a multiple of the game's resolution */
static SDL_Texture *depth_texture;
static int depth_tex_w, depth_tex_h, depth_shown;
/* The composed picture is up to six megabytes, and sending it to the graphics card is among the dearest things in a
 * frame (Direct3D makes itself a passing copy each time). As long as nothing scrolls, most of a picture is what it was
 * a frame ago: only the rows that changed are sent. So the picture is composed in two places by turns, and the other
 * one is what the card has */
static uint32_t depth_store[2][VDP_MAX_W * 4 * VDP_MAX_H * 4];
static uint32_t *depth_pixels = depth_store[0];
static const uint32_t *depth_on_card;                /* what depth_texture holds (NULL: not known) */

typedef struct { const uint32_t *now, *was; int w; uint8_t *changed; } SendRows;
static void send_rows(void *ctx, int r0, int r1) {
    const SendRows *q = ctx;
    for (int r = r0; r < r1; r++) q->changed[r] = memcmp(q->now + (size_t)r * (size_t)q->w, q->was + (size_t)r * (size_t)q->w, (size_t)q->w * 4) != 0;
}

/* depth_pixels (w x h) into depth_texture */
static void depth_send(int w, int h) {
    static uint8_t changed[VDP_MAX_H * 4];
    static unsigned turn;
    const uint32_t *was = depth_on_card;
    depth_on_card = depth_pixels;
    int whole = !was || (++turn & 63) == 0;              /* (all of it once a second even so) */
    if (!whole) {
        int seen = 0, same = 0;
        for (int r = 7; r < h; r += 32, seen++) same += !memcmp(depth_pixels + (size_t)r * (size_t)w, was + (size_t)r * (size_t)w, (size_t)w * 4);
        whole = same * 8 < seen;                         /* (it scrolls: no use in looking further) */
    }
    if (whole) { SDL_UpdateTexture(depth_texture, NULL, depth_pixels, w * 4); return; }
    SendRows q = {depth_pixels, was, w, changed};
    par_rows(send_rows, &q, h);
    for (int r = 0; r < h; r++) {
        if (!changed[r]) continue;
        int end = r + 1;                                 /* one piece as far as the next 24 rows without a change */
        for (int k = end; k < h && k < end + 24; k++) if (changed[k]) end = k + 1;
        SDL_Rect piece = {0, r, w, end - r};
        SDL_UpdateTexture(depth_texture, &piece, depth_pixels + (size_t)r * (size_t)w, w * 4);
        r = end;
    }
}

/* Smoothing (video.filter): how the game's picture is enlarged */
enum { LOOK_SHARP, LOOK_SOFT, LOOK_SCALEX };
static int picture_look(void) {
    const char *f = setting("video.filter");
    return !strcmp(f, "linear") ? LOOK_SOFT : !SDL_strcasecmp(f, "scale2x") ? LOOK_SCALEX : LOOK_SHARP;
}

/* (Scale2x's picture is made at a whole multiple of the game's size, up to four times: the graphics
 * card blends what is left to the window's size, which at a whole multiple is nothing) */
static SDL_ScaleMode scale_mode(void) {
    return picture_look() == LOOK_SHARP ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR;
}
#ifdef PSIV_HAVE_CRT_GDV_MINI
/* The HLSL cbuffer: three float4 sizes, followed by sixteen scalar parameters. */
typedef struct {
    float source_size[4];
    float original_size[4];
    float output_size[4];
    float dest_rect[4];
    float brightboost;
    float sat;
    float scanline;
    float beam_min;
    float beam_max;
    float h_sharp;
    float shadowMask;
    float masksize;
    float mcut;
    float maskDark;
    float maskLight;
    float CGWG;
    float warpX;
    float warpY;
    float gamma_out;
    float vignette;
} CRTGdvMiniUniforms;

static int crt_gdv_mini_init(void) {
    SDL_GPUShaderCreateInfo shader_info;
    SDL_GPURenderStateCreateInfo state_info;
    SDL_GPUShaderFormat format;

    crt_gpu_device = SDL_GetGPURendererDevice(renderer);
    if (!crt_gpu_device) {
        SDL_Log("CRT-GDV-Mini: GPU renderer unavailable (%s)", SDL_GetError());
        return 0;
    }
#ifdef PSIV_CRT_GDV_MINI_DXIL
    format = SDL_GPU_SHADERFORMAT_DXIL;
#else
    format = SDL_GPU_SHADERFORMAT_DXBC;
#endif
    if (!(SDL_GetGPUShaderFormats(crt_gpu_device) & format)) {
        SDL_Log("CRT-GDV-Mini: renderer does not support the compiled shader format");
        return 0;
    }

    SDL_zero(shader_info);
    shader_info.entrypoint = "main";
    shader_info.code = crt_gdv_mini_shader;
    shader_info.code_size = sizeof(crt_gdv_mini_shader);
    shader_info.format = format;
    shader_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    shader_info.num_samplers = 1;
    shader_info.num_uniform_buffers = 1;
    crt_gpu_shader = SDL_CreateGPUShader(crt_gpu_device, &shader_info);
    if (!crt_gpu_shader) {
        SDL_Log("CRT-GDV-Mini: could not create shader (%s)", SDL_GetError());
        return 0;
    }

    SDL_zero(state_info);
    state_info.fragment_shader = crt_gpu_shader;
    crt_gpu_state = SDL_CreateGPURenderState(renderer, &state_info);
    if (!crt_gpu_state) {
        SDL_Log("CRT-GDV-Mini: could not create render state (%s)", SDL_GetError());
        SDL_ReleaseGPUShader(crt_gpu_device, crt_gpu_shader);
        crt_gpu_shader = NULL;
        return 0;
    }
    SDL_Log("CRT-GDV-Mini: ready (%s)",
#ifdef PSIV_CRT_GDV_MINI_DXIL
            "DXIL"
#else
            "DXBC"
#endif
    );
    return 1;
}

static void crt_gdv_mini_quit(void) {
    if (crt_gpu_state) {
        SDL_SetGPURenderState(renderer, NULL);
        SDL_DestroyGPURenderState(crt_gpu_state);
    }
    if (crt_gpu_shader && crt_gpu_device) SDL_ReleaseGPUShader(crt_gpu_device, crt_gpu_shader);
    crt_gpu_state = NULL;
    crt_gpu_shader = NULL;
    crt_gpu_device = NULL;
}

static int crt_gdv_mini_begin(int source_w, int source_h, int original_w, int original_h, const SDL_FRect *dst, int force) {
    static int warned;
    CRTGdvMiniUniforms uniforms = {0};
    float sw = (float)source_w, sh = (float)source_h;

    if (!crt_gpu_state || (!force && SDL_strcasecmp(setting("video.filter"), "crt-gdv-mini"))) return 0;
    if (sw <= 0.0f || sh <= 0.0f || dst->w <= 0.0f || dst->h <= 0.0f) return 0;

    uniforms.source_size[0] = sw;
    uniforms.source_size[1] = sh;
    uniforms.source_size[2] = 1.0f / sw;
    uniforms.source_size[3] = 1.0f / sh;
    uniforms.original_size[0] = (float)original_w;
    uniforms.original_size[1] = (float)original_h;
    uniforms.original_size[2] = original_w > 0 ? 1.0f / (float)original_w : 0.0f;
    uniforms.original_size[3] = original_h > 0 ? 1.0f / (float)original_h : 0.0f;
    uniforms.output_size[0] = dst->w;
    uniforms.output_size[1] = dst->h;
    uniforms.output_size[2] = 1.0f / dst->w;
    uniforms.output_size[3] = 1.0f / dst->h;
    uniforms.dest_rect[0] = dst->x;
    uniforms.dest_rect[1] = dst->y;
    uniforms.dest_rect[2] = dst->w;
    uniforms.dest_rect[3] = dst->h;

    /* CRT-GDV-Mini's published defaults. Curvature and vignette start off. */
    uniforms.brightboost = 1.0f;
    uniforms.sat = 1.0f;
    uniforms.scanline = 8.0f;
    uniforms.beam_min = 1.35f;
    uniforms.beam_max = 1.05f;
    uniforms.h_sharp = 2.0f;
    uniforms.shadowMask = 0.0f;
    uniforms.masksize = 1.0f;
    uniforms.mcut = 0.2f;
    uniforms.maskDark = 0.5f;
    uniforms.maskLight = 1.5f;
    uniforms.CGWG = 0.3f;
    uniforms.warpX = 0.0f;
    uniforms.warpY = 0.0f;
    uniforms.gamma_out = 0.5f;
    uniforms.vignette = 0.0f;

    if (!SDL_SetGPURenderStateFragmentUniforms(crt_gpu_state, 0, &uniforms, (Uint32)sizeof(uniforms)) ||
        !SDL_SetGPURenderState(renderer, crt_gpu_state)) {
        if (!warned) {
            SDL_Log("CRT-GDV-Mini: could not activate shader (%s)", SDL_GetError());
            warned = 1;
        }
        return 0;
    }
    return 1;
}

static void crt_gdv_mini_end(void) {
    if (!SDL_SetGPURenderState(renderer, NULL))
        SDL_Log("CRT-GDV-Mini: could not clear render state (%s)", SDL_GetError());
}
#endif

/* the game's own frame at `ds` times its size at out, for the port to draw into and over: as
 * plain blocks, or through Scale2x / Scale3x (scalex.h) */
static void game_base(const uint32_t *pixels, int w, int h, uint32_t *out, int stride, int ds, int look) {
    if (look == LOOK_SCALEX) scalex_upscale(pixels, VDP_MAX_W, w, h, out, stride, ds);
    else hdtext_upscale(pixels, VDP_MAX_W, w, h, out, stride, ds);
}

/* ... and finished, in depth_pixels: Soft, as soft as the graphics card makes a frame it scales
 * itself (smooth.h) */
static void game_picture(const uint32_t *pixels, int w, int h, int stride, int ds, int look) {
    game_base(pixels, w, h, depth_pixels, stride, ds, look);
    if (look == LOOK_SOFT) smooth_soften(depth_pixels, stride, w * ds, h * ds, ds);
}

/* compose = 0 when re-showing the same frame (paused): the depth camera
 * doesn't advance and the last image is shown again */
static int panels_on;                  /* widescreen with side panels in exploration */
static int wide_1610(void) { return !strcmp(setting("video.wide_shape"), "16:10"); }
/* the side panels' room, pixels on either side: the widescreen's margins. 16:10's are too narrow for a card that can be
 * read, so they keep 16:9's there, and the picture is as wide as there while exploring */
static int wide_margin(void);
static int panels_margin(void) {
    return !wide_1610() ? wide_margin() : strcmp(setting("video.aspect"), "4:3") ? 40 : 52;
}

/* The window is the whole screen, or maximized. Its size is asked too: on gamescope (a Steam Deck's Gaming Mode) it is
 * made as large as the screen, and SDL never hears that it's fullscreen */
static int fills_screen(void) {
    if (SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED)) return 1;
    SDL_Rect b;
    int w, h;
    return SDL_GetWindowSize(window, &w, &h) && SDL_GetDisplayBounds(SDL_GetDisplayForWindow(window), &b) && w >= b.w && h >= b.h;
}

/* how wide a picture is, in its own lines: its pixels are square, or the 4:3 TV shape's (the mode's 320x224 pixels are
 * ~0.93 wide), whatever the picture's width */
static float picture_width(int w, int h, int mode_w) {
    float par = strcmp(setting("video.aspect"), "4:3") ? 1.0f : (4.0f / 3.0f) / ((float)mode_w / (float)h);
    return (float)w * par;
}

/* where the last picture went in the window (render coordinates), for clicks */
static SDL_FRect pic_dst;
static int pic_fw, pic_w, pic_h, pic_pm;

/* click to walk: a marker where the party is going */
static void draw_walk_marker(const SDL_FRect *dst, int fw, int pm, int w, int h) {
    float fx, fy;
    int wx, wy, sx, sy;
    if (!walkto_active() || worldmap_going(&wx, &wy)) return;   /* (a walk across the world: the map shows where to) */
    if (fpview_active()) {
        if (!walkto_target(&wx, &wy) || !fpview_project((float)wx, (float)wy, w, h, &fx, &fy)) return;
    } else {
        if (!walkto_target_screen(&sx, &sy)) return;
        fx = (float)(sx - vdp_view_x0);
        fy = (float)sy;
    }
    float kx = dst->w / (float)fw, ky = dst->h / (float)h;
    float X = dst->x + (fx + (float)pm) * kx, Y = dst->y + fy * ky;
    if (X < dst->x || Y < dst->y || X > dst->x + dst->w || Y > dst->y + dst->h) return;
    float r0 = (7.0f + 1.5f * sinf((float)frame_count * 0.2f)) * ky, line = ky > 1.5f ? ky * 0.6f : 1.0f;
    for (int k = 0; k < 3; k++) {                          /* a diamond, breathing: dark rim, gold, dark rim */
        float r = r0 - (float)(k - 1) * line;
        SDL_FPoint p[5] = {{X, Y - r}, {X + r, Y}, {X, Y + r}, {X - r, Y}, {X, Y - r}};
        if (k == 1) SDL_SetRenderDrawColor(renderer, 0xFF, 0xE0, 0x40, 255);
        else SDL_SetRenderDrawColor(renderer, 0x40, 0x28, 0x00, 255);
        SDL_RenderLines(renderer, p, 5);
    }
}

/* testing: --capture's picture (then the end), or a --menu-script shot:, of
 * what's about to be shown */
static void test_record(void) {
    test_presents++;
    while (test_events && *test_events) {                /* the steps whose time has come */
        char *e;
        uint64_t at = strtoull(test_events + 1, &e, 10);
        if (*e != ':' || (*test_events == 'f' ? frame_count : test_presents) < at) break;
        char tok[300];
        size_t n = strcspn(e + 1, ",");
        snprintf(tok, sizeof tok, "%.*s", (int)n, e + 1);
        test_events = e + 1 + n + (e[1 + n] == ',');
        script_do(tok);
    }
    if (!test_record_path) return;
    SDL_Surface *shot = SDL_RenderReadPixels(renderer, NULL);
    if (!shot) return;
    if (shot->format != SDL_PIXELFORMAT_XRGB8888 && shot->format != SDL_PIXELFORMAT_ARGB8888) {
        SDL_Surface *c = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_XRGB8888);
        SDL_DestroySurface(shot);
        if (!(shot = c)) return;
    }
    if (!test_record_file) {
        test_record_file = fopen(test_record_path, "wb");
        char note[1100];
        snprintf(note, sizeof note, "%s.txt", test_record_path);
        FILE *f = fopen(note, "w");
        if (f) { fprintf(f, "%d %d bgra 60\n", shot->w, shot->h); fclose(f); }
    }
    if (test_record_file)
        for (int y = 0; y < shot->h; y++)
            fwrite((const uint8_t *)shot->pixels + (size_t)y * (size_t)shot->pitch, 4, (size_t)shot->w, test_record_file);
    SDL_DestroySurface(shot);
}

static void test_shots(void) {
    test_record();
    if (!(test_capture_path && frame_count >= test_capture_frame) && !test_shot) return;
    const char *path = test_shot ? test_shot : test_capture_path;
    SDL_Surface *shot = SDL_RenderReadPixels(renderer, NULL);
    if (shot) { SDL_SaveBMP(shot, path); SDL_DestroySurface(shot); }
    SDL_Log("captured %s", path);
    if (!test_shot) quit(0);
    test_shot = NULL;
}

/* ------------------------------------------------------------------ rewind (rewind.h) */
static char rewind_msg[160];
static uint64_t rewind_msg_until;
static void note_say(const char *msg, int ms) {
    SDL_snprintf(rewind_msg, sizeof rewind_msg, "%s", msg);
    rewind_msg_until = SDL_GetTicks() + (uint64_t)ms;
}
static int journal_notes;             /* Settings > Game > Journal notes */

static void rewind_now(void) {
    if (arena_scanning) return;                      /* (the Boss Arena's gathering: nothing to go back to) */
    if (arena_mode) {                                /* the Boss Arena: no going back, every fight fought fair */
        SDL_snprintf(rewind_msg, sizeof rewind_msg, "No going back in the Boss Arena");
        rewind_msg_until = SDL_GetTicks() + 1800;
        return;
    }
    if (rewind_request()) return;
    SDL_snprintf(rewind_msg, sizeof rewind_msg, "%s",
                 rewind_enabled() ? "Nothing to go back to yet" : "Rewind is off (Settings, Game)");
    rewind_msg_until = SDL_GetTicks() + 1800;
}

/* The rewind menu (PsiLok, 2026-11-20: "Holding rewind bring a rewind menu giving the player the option how far
 * back they wish to go back with preview thumbnails"; a quick press still goes back ten seconds, as before). Each
 * state rewind.c keeps (every ten seconds, two minutes of them) gets a picture: the next frame shown, as shown
 * (battle depth, menus and all), made small. Held half a second, the rewind button opens a screen of them
 * (MENU_REWIND, the game held under it); one chosen goes back there by the usual fade. */
#define RW_HOLD_MS  450                  /* held this long: the menu, not a quick rewind */
#define RW_THUMB_W  320                  /* a picture's width, in pixels */
#define RW_THUMBS   16                   /* (rewind.c keeps 12) */
#define RW_COLS     4
static struct { uint64_t frame; int used; UiImage im; } rw_thumbs[RW_THUMBS];
static uint64_t rw_want;                 /* a state was kept at this game frame: its picture is wanted */
static int rw_wanted;
static uint64_t rw_hold_since;           /* the rewind button went down then (SDL ticks); 0: not held */
static int rw_hold_pad;                  /* ... and it was the gamepad's */
static uint64_t rw_pts[RW_THUMBS];       /* the menu: the states it offers, newest first */
static int rw_n;
static uint64_t rw_now;                  /* ... and the game frame it was opened at */

static void rw_on_keep(uint64_t frame) { rw_want = frame; rw_wanted = 1; }
static void rw_on_restore(uint64_t frame) { (void)frame; macros_moment(); }

/* the picture just composed (src: sw x sh, a row every stride pixels), small, for the state kept */
static void rw_thumb_take(const uint32_t *src, int sw, int sh, int stride) {
    rw_wanted = 0;
    if (!src || sw < 8 || sh < 8) return;
    int k = -1;
    for (int i = 0; i < RW_THUMBS && k < 0; i++) if (rw_thumbs[i].used && rw_thumbs[i].frame == rw_want) k = i;
    for (int i = 0; i < RW_THUMBS && k < 0; i++) if (!rw_thumbs[i].used) k = i;
    if (k < 0) {                                     /* the oldest goes */
        k = 0;
        for (int i = 1; i < RW_THUMBS; i++) if (rw_thumbs[i].frame < rw_thumbs[k].frame) k = i;
    }
    int tw = sw < RW_THUMB_W ? sw : RW_THUMB_W, th = (int)((int64_t)sh * tw / sw);
    UiImage *im = &rw_thumbs[k].im;
    if (im->w != tw || im->h != th || !im->rgba) {
        free(im->rgba);
        im->rgba = malloc((size_t)tw * (size_t)th * 4);
        if (!im->rgba) { rw_thumbs[k].used = 0; im->w = im->h = 0; return; }
        im->w = tw;
        im->h = th;
    }
    for (int y = 0; y < th; y++) {                   /* each pixel the average of (a few points of) its box */
        int y0 = y * sh / th, y1 = (y + 1) * sh / th;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < tw; x++) {
            int x0 = x * sw / tw, x1 = (x + 1) * sw / tw;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t r = 0, g = 0, b = 0, c = 0;
            for (int yy = y0; yy < y1; yy += 1 + (y1 - y0) / 4)
                for (int xx = x0; xx < x1; xx += 1 + (x1 - x0) / 4) {
                    uint32_t q = src[(size_t)yy * (size_t)stride + (size_t)xx];
                    r += q >> 16 & 255; g += q >> 8 & 255; b += q & 255; c++;
                }
            uint8_t *o = &im->rgba[((size_t)y * (size_t)tw + (size_t)x) * 4];
            o[0] = (uint8_t)(r / c); o[1] = (uint8_t)(g / c); o[2] = (uint8_t)(b / c); o[3] = 255;
        }
    }
    rw_thumbs[k].frame = rw_want;
    rw_thumbs[k].used = 1;
}

static const UiImage *rw_thumb(uint64_t frame) {
    for (int i = 0; i < RW_THUMBS; i++) if (rw_thumbs[i].used && rw_thumbs[i].frame == frame) return &rw_thumbs[i].im;
    return NULL;
}

/* auto-advance in voiced scenes (scenevox.h): on or off, remembered, and said */
static void save_setting_str(const char *key, const char *v);
static void toggle_auto_text(void) {
    int on = !scenevox_auto();
    scenevox_set_auto(on);
    save_setting_str("enhance.auto_text", on ? "on" : "off");
    SDL_snprintf(rewind_msg, sizeof rewind_msg, "Auto-advance: %s", on ? "on" : "off");
    rewind_msg_until = SDL_GetTicks() + 1800;
}

/* random battles off, or on again, at a press (L3, or its key): the No random battles cheat
 * (cheats.h), remembered, and said. Not in the Bonus Modes: their fights are fought fair. */
static void toggle_encounters(void) {
    if (arena_mode) {
        SDL_snprintf(rewind_msg, sizeof rewind_msg, "Not in the Bonus Modes");
        rewind_msg_until = SDL_GetTicks() + 1800;
        return;
    }
    int off = !cheats_get(CHEAT_NO_BATTLES);
    cheats_set(CHEAT_NO_BATTLES, off);
    save_setting_str("cheat.no_battles", off ? "on" : "off");
    SDL_snprintf(rewind_msg, sizeof rewind_msg, "Random battles: %s", off ? "off" : "on");
    rewind_msg_until = SDL_GetTicks() + 1800;
}

static char macro_note[160];                     /* on the macros (macros.h): they followed the party; a combination found */
static uint64_t macro_note_until;                /* ... is shown until then */
static int templates_note(char *out, size_t n);  /* (over the game's own Macros window: how to open the ready-made ones) */

/* A line over the game's picture: a note, Wave Mode's clock. SDL's 8x8 font, a few times over, as ever; it ends at U+00FF,
 * so a line with other letters (the menus in Russian, Japanese, Chinese) is in the menus' font: it was a row of boxes
 * until 2026-12-25. Each of those is a small texture, kept while it is shown */
#define NOTE_TEX 4
#define NOTE_CAP 6.6f                 /* a capital's height, in the 8x8 font's dots (its own: 7) */
typedef struct { char text[160]; float s; int w, h; uint64_t used; SDL_Texture *tex; } NoteTex;
static NoteTex note_tex[NOTE_TEX];

static void note_lost(void) {
    for (int k = 0; k < NOTE_TEX; k++) if (note_tex[k].tex) SDL_DestroyTexture(note_tex[k].tex);
    memset(note_tex, 0, sizeof note_tex);
}
static int note_past_8x8(const char *t) {
    for (; *t; t++) if ((unsigned char)*t >= 0xC4) return ui_ready();   /* (a letter past U+00FF starts so) */
    return 0;
}
static float note_width(const char *t, float s) {
    if (note_past_8x8(t)) return ui_text_width(t, NOTE_CAP * s);
    int n = 0;
    for (; *t; t++) n += ((unsigned char)*t & 0xC0) != 0x80;            /* its letters, not its bytes */
    return 8.0f * s * (float)n;
}
static void note_text(const char *t, float x, float y, float s, uint32_t rgb, Uint8 a) {
    const Uint8 r = (Uint8)(rgb >> 16), g = (Uint8)(rgb >> 8), b = (Uint8)rgb;
    if (!note_past_8x8(t)) {
        SDL_SetRenderScale(renderer, s, s);
        SDL_SetRenderDrawColor(renderer, r, g, b, a);
        SDL_RenderDebugText(renderer, x / s, y / s, t);
        SDL_SetRenderScale(renderer, 1.0f, 1.0f);
        return;
    }
    NoteTex *n = NULL, *old = note_tex;
    for (NoteTex *c = note_tex; c < note_tex + NOTE_TEX; c++) {
        if (c->tex && c->s == s && !strcmp(c->text, t)) n = c;
        if (c->used < old->used) old = c;
    }
    if (!n) {
        n = old;
        if (n->tex) SDL_DestroyTexture(n->tex);
        n->tex = NULL;
        n->w = (int)SDL_ceilf(note_width(t, s)) + 4;
        n->h = (int)SDL_ceilf(16.0f * s);
        uint32_t *px = calloc((size_t)n->w * (size_t)n->h, 4);
        if (!px) return;
        UiCanvas cv = {px, n->w, 0, 0, n->w, n->h};
        ui_set_straight_alpha(1);
        ui_text(&cv, 2.0f, 10.8f * s, NOTE_CAP * s, t, 0xFFFFFF, 255);
        ui_set_straight_alpha(0);
        n->tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, n->w, n->h);
        if (n->tex) {
            SDL_UpdateTexture(n->tex, NULL, px, n->w * 4);
            SDL_SetTextureBlendMode(n->tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(n->tex, SDL_SCALEMODE_NEAREST);
        }
        free(px);
        if (!n->tex) return;
        SDL_strlcpy(n->text, t, sizeof n->text);
        n->s = s;
    }
    n->used = SDL_GetTicks() + 1;
    SDL_SetTextureColorMod(n->tex, r, g, b);
    SDL_SetTextureAlphaMod(n->tex, a);
    SDL_FRect to = {SDL_floorf(x) - 2.0f, SDL_floorf(y - 4.0f * s), (float)n->w, (float)n->h};
    SDL_RenderTexture(renderer, n->tex, NULL, &to);
}
static float note_scale(int oh) { return SDL_max(1.0f, SDL_floorf((float)oh / 270.0f)); }
/* a note: the line in its box; left of the picture, or across its middle. A step smaller where it would run out of it */
static void note_draw(const char *t, int ow, int oh, int middle) {
    float s = note_scale(oh);
    while (s > 1.0f && note_width(t, s) + 28.0f * s > (float)ow) s -= 1.0f;
    float tw = note_width(t, s), x = middle ? ((float)ow - tw) / 2.0f : 14.0f * s, y = 12.0f * s;
    SDL_FRect bg = {x - 6.0f * s, y - 5.0f * s, tw + 12.0f * s, 18.0f * s};
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 12, 18, 40, 210);
    SDL_RenderFillRect(renderer, &bg);
    note_text(t, x, y, s, 0xFFE6A0, 255);
}

/* the fade to white over everything, and a note in the corner: how far it
 * went back, or why it didn't */
static void rewind_draw(int ow, int oh) {
    float wh = rewind_white();
    if (wh > 0.002f) {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, (Uint8)(wh * 255.0f + 0.5f));
        SDL_RenderFillRect(renderer, NULL);
    }
    char text[160] = "";
    int secs = rewind_note_seconds();
    if (secs) SDL_snprintf(text, sizeof text, "Back %d seconds", secs);
    else if (SDL_GetTicks() < rewind_msg_until) SDL_snprintf(text, sizeof text, "%s", rewind_msg);
    if (!*text && SDL_GetTicks() < auto_note_until) SDL_snprintf(text, sizeof text, "Auto-saved");   /* (autosave.h) */
    if (!*text && SDL_GetTicks() < macro_note_until) SDL_snprintf(text, sizeof text, "%s", macro_note);
    if (!*text) templates_note(text, sizeof text);
    if (*text) note_draw(text, ow, oh, 0);
}

/* Picture detail. The port's own picture is composed at about the display's
 * scale, up to 4 times the game's size: 1.6 million pixels a frame, more
 * than a small machine draws in a frame's time, and then the game itself
 * slows down. So the frames' work is watched: where it leaves no room in
 * the 16.7 ms a frame has, the picture is composed a step smaller (the
 * graphics card scales it up), down to twice the game's size; and a step
 * larger again only after ten seconds in which that would have fitted
 * easily. (video.detail = full: always at the display's scale.) */
#define DETAIL_MAX 4
#define DETAIL_MIN 2
static int detail_cap = DETAIL_MAX;   /* the largest scale to compose at */
static int detail_used;               /* the scale this frame was composed at; 0: not composed */

static void detail_watch(uint64_t work_ns) {
    static uint64_t sum;
    static int n, calm;
    int used = detail_used;
    detail_used = 0;
    if (!used || !strcmp(setting("video.detail"), "full")) {
        if (detail_cap != DETAIL_MAX && !strcmp(setting("video.detail"), "full")) detail_cap = DETAIL_MAX;
        sum = 0;
        n = calm = 0;
        return;
    }
    if (work_ns > 2 * NTSC_FRAME_NS) work_ns = 2 * NTSC_FRAME_NS;   /* one long stall is not a slow machine */
    sum += work_ns;
    if (++n < 30) return;                                /* half a second of composed frames */
    double ms = (double)sum / (double)n / 1e6;
    sum = 0;
    n = 0;
    if (ms > 15.0 && used > DETAIL_MIN) {                /* no room left: a step smaller */
        detail_cap = used - 1;
        calm = 0;
        SDL_Log("picture detail: %dx (frames were taking %.1f ms)", detail_cap, ms);
    } else if (detail_cap < DETAIL_MAX && used == detail_cap
               && ms * (double)((used + 1) * (used + 1)) / (double)(used * used) < 10.0) {
        if (++calm >= 20) {                              /* ten seconds of room to spare: a step larger */
            detail_cap++;
            calm = 0;
            SDL_Log("picture detail: %dx (frames are taking %.1f ms)", detail_cap, ms);
        }
    } else {
        calm = 0;
    }
}

/* which saves the game's window is showing, and how to see the others
 * (savepages.h): a line at the top, in the rewind note's style */
static void savepages_draw(int ow, int oh) {
    char text[80];
    if (!savepages_note(text, sizeof text)) return;
    if (fieldmenu_system_up()) return;                   /* the new System screen says which saves these are itself */
    note_draw(text, ow, oh, 1);
}

/* the Boss Arena's pictures being gathered (arenapic.h): a bar, and what's going on */
static void arena_scan_screen(void) {
    int ow, oh;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    SDL_SetRenderDrawColor(renderer, 6, 9, 26, 255);
    SDL_RenderClear(renderer);
    float s = fmaxf(1.0f, floorf((float)oh / 270.0f)), bw = (float)ow * 0.5f, bh = 6.0f * s;
    float bx = ((float)ow - bw) / 2.0f, by = (float)oh / 2.0f;
    float k = arena_scan_total ? (float)arena_scan_done / (float)arena_scan_total : 0.0f;
    SDL_FRect track = {bx, by, bw, bh}, fill = {bx, by, bw * k, bh};
    SDL_SetRenderDrawColor(renderer, 30, 42, 92, 255);
    SDL_RenderFillRect(renderer, &track);
    SDL_SetRenderDrawColor(renderer, 255, 214, 120, 255);
    SDL_RenderFillRect(renderer, &fill);
    char t[160];
    const char *what = TR("Boss Arena: gathering the bosses from your ROM");
    note_text(what, ((float)ow - note_width(what, s)) / 2.0f, by - 22.0f * s, s, 0xFFE08A, 255);
    SDL_snprintf(t, sizeof t, "%d of %d  -  once only, then kept", arena_scan_done, arena_scan_total);
    note_text(t, ((float)ow - note_width(t, s)) / 2.0f, by + bh + 12.0f * s, s, 0xBECCF0, 255);
    SDL_RenderPresent(renderer);
}

/* ------------------------------------------------------------------ the frame's clock */
/* The game's clock ticks 59.92 times a second (with V-Sync, as the display does: below). A tick begins with the player's
 * buttons; the game's own frame follows; then its picture is drawn, and shown. How long that takes changes from frame to
 * frame, three milliseconds on one map, nine as lightning strikes in a battle, and a scroll whose pictures come some
 * milliseconds early or late does not look smooth, however many there are a second. So a picture that is ready waits: each
 * is shown the same time after its tick, as long as the slowest of the last seconds needed (but for two: a rare long one
 * is late by itself, and does not make the others wait). */
#define SHOW_SPARE  300000ull                     /* ns: ready this long before it is shown */
#define SHOW_LATEST (frame_ns - 1200000ull)
#define SHOW_KEPT   256
static uint64_t frame_ns = NTSC_FRAME_NS;         /* a frame's length */
static uint64_t next_deadline;                    /* the last tick, and what the next is counted from */
static uint64_t tick_at;                          /* the same, for a frame that keeps the pace (0: one shown as soon as it is ready) */
static uint64_t work_start;                       /* when its work began: the end of the wait for the tick */
static uint64_t ready_at;                         /* when its picture was ready */
static uint64_t present_ns;                       /* how long the last picture took to show: with V-Sync, mostly the wait */
static int vsync_now;                             /* what the renderer was last told */
static int beat, beat_edge, beat_hurry;           /* (V-Sync's: beat_set) */
static int mid_on;                                /* this frame has pictures between it and the one before (video.between: below) */
static uint64_t mid_open;                         /* its own is not shown before this */
static void mid_show(void);
static uint64_t mid_refresh;                      /* how long the display's refresh is (0: it is no faster than the game, or V-Sync is off) */
static int mid_each;                              /* how many a frame has; 0: no whole number */
static int64_t beat_may;                          /* the clock may be moved by so much (beat_by) */
static int beat_loose;                            /* the display refreshes when a picture comes (G-Sync, FreeSync): there is no beat to keep */
static void beat_look(void);
static int beat_many(void) { return vsync_now && mid_refresh && mid_each > 1; }      /* a frame is two refreshes, three, four .. */

static unsigned show_n;                           /* pictures looked at */
static uint64_t show_after = 5000000ull;          /* how long after its tick each is shown */

static void show_wait(void) {
    static uint32_t need[SHOW_KEPT];
    ready_at = SDL_GetTicksNS();
    if (!tick_at || ready_at < tick_at || ready_at - tick_at > 1000000000ull) return;
    if (work_start && work_start < tick_at + 2000000ull) {                               /* (not one that began late) */
        need[show_n++ % SHOW_KEPT] = (uint32_t)(ready_at - tick_at + SHOW_SPARE);
        uint32_t top[3] = {0, 0, 0};
        for (unsigned i = 0; i < show_n && i < SHOW_KEPT; i++) {
            uint32_t v = need[i];
            if (v > top[0]) { top[2] = top[1]; top[1] = top[0]; top[0] = v; }
            else if (v > top[1]) { top[2] = top[1]; top[1] = v; }
            else if (v > top[2]) top[2] = v;
        }
        uint64_t goal = top[2] > SHOW_LATEST ? SHOW_LATEST : top[2], was = show_after;
        if (show_after < goal) show_after = goal - show_after > 500000ull ? show_after + 500000ull : goal;       /* later: in a few pictures */
        else show_after = show_after - goal > 10000ull ? show_after - 10000ull : goal;                      /* sooner: too slowly to be seen */
        if (beat_many()) next_deadline += was - show_after;      /* (its place between two refreshes stays the same: the tick moves) */
    }
    uint64_t at = tick_at + show_after;
    if (mid_on && mid_open > at) at = mid_open;
    if (at > ready_at) {
        perf_wait_begin();
        SDL_DelayPrecise(at - ready_at);
        perf_wait_end();
    }
}

/* the clock starts again, now (after a stop, or at a frame that keeps no pace) */
static void clock_restart(void) {
    next_deadline = SDL_GetTicksNS();
    beat_hurry = 300;
    beat_may = (int64_t)mid_refresh;
}

/* the wait for the next tick */
static void tick_wait(void) {
    uint64_t len = frame_ns;
    if (beat_edge) {                                     /* (a little faster than the display: see beat_follow) */
        len -= frame_ns / (beat_hurry > 0 ? 250 : 5000);
        if (beat_hurry > 0) beat_hurry--;
    }
    next_deadline += len;
    if (mid_on) mid_show();
    else beat_look();
    uint64_t now = SDL_GetTicksNS();
    if (next_deadline > now) SDL_DelayNS(next_deadline - now);   /* (some late: no harm, the picture is shown on time) */
    else if (now - next_deadline > 4 * frame_ns) clock_restart();        /* fell behind */
    tick_at = next_deadline;
    work_start = SDL_GetTicksNS();
}

/* V-Sync (video.vsync, GitHub issue 5). Without it the game shows each picture at its own time: on a display with no
 * compositor in between, part of one picture and part of the next can then show at once (tearing). With V-Sync on, each
 * waits for the display's refresh.
 *
 * A display that refreshes 60 times a second would then show one of the game's 59.92 pictures a second for two refreshes
 * every quarter of a minute, and hold those around it a refresh too long or too short as well, by chance. So with V-Sync
 * on, where the display's rate is nearly the game's, or twice it, or four times, the game keeps the display's beat: a frame
 * is one refresh long (or two, or four), a thousandth faster than the console, which nobody hears, and no picture stays
 * longer than another. (A display with a variable rate has no beat, it goes by the pictures: beat_by.)
 *
 * Two clocks that are to run alike drift apart all the same, by some millionths. Where the display holds back a picture
 * that comes before it has taken the one before (Direct3D 11, told to keep only one waiting), the game's clock runs a
 * little faster than the display's, comes to that edge, and is set back to it each time it is held up (beat_follow): then
 * a picture always waits for its refresh, and one that is late by less than a frame is not late on the display.
 *
 * Not while fast-forwarding or passing the title unseen (they would be held to the display's rate), not on a display
 * slower than the game (it would slow the game down, and its sound with it), and not while nobody sees the window: some
 * desktops take a picture of a hidden one only now and then, or never. */

static double display_hz(const SDL_DisplayMode *dm) {    /* how often it refreshes a second; 0: not known */
    return !dm ? 0 : dm->refresh_rate_numerator > 0 && dm->refresh_rate_denominator > 0
               ? (double)dm->refresh_rate_numerator / (double)dm->refresh_rate_denominator : (double)dm->refresh_rate;
}
/* a frame is so long now: each refreshes of the display (0: the console's own time). 1: it is news */
static int beat_is(uint64_t ns, int each) {
    const char *name = SDL_GetRendererName(renderer);
    int edge = each == 1 && name && !strcmp(name, "direct3d11");
    if (ns == frame_ns && edge == beat_edge && beat == (each == 1)) return 0;
    frame_ns = ns;
    beat = each == 1;
    beat_edge = edge;
    beat_hurry = 300;                                    /* (four seconds of a quicker way to the edge, from wherever it is) */
    if (show_after > SHOW_LATEST) show_after = SHOW_LATEST;
    return 1;
}
static void beat_set(const SDL_DisplayMode *dm) {
    const double game = 1e9 / (double)NTSC_FRAME_NS;
    double hz = display_hz(dm);
    int n = (int)(hz / game + 0.5);
    double each = n > 0 ? hz / n : 0;                    /* pictures a second, n refreshes each */
    int fits = each > game * 0.996 && each < game * 1.004, keep;    /* (the sound is stretched by a two-hundredth at most) */
    mid_refresh = hz > 62.0 && hz < 1000.0 ? (uint64_t)(1e9 / hz + 0.5) : 0;
    mid_each = fits ? n : 0;
    keep = fits && !(beat_loose && n > 1);
    static double told;
    if (beat_is(keep ? (uint64_t)(1e9 / each + 0.5) : NTSC_FRAME_NS, keep ? n : 0) && keep && (hz < told || hz > told)) {
        told = hz;
        SDL_Log("v-sync: the display refreshes %.3f times a second, %d for each picture", hz, n);
    }
}

/* a picture was shown: did the display hold it up? All of the last eight, by more than the least of the last some hundred:
 * they came too early, and the clock is set back by as much. (Where that does not help, it wasn't the display: showing one
 * takes that long now, on a graphics card that is busy, or saves power.) */
static void beat_follow(void) {
    static uint32_t last[8], least[2], tried;            /* tried: they took so long as the clock was set back the last time */
    static unsigned n, since;
    if (!beat || !vsync_now || !tick_at) { n = 0; return; }
    uint32_t v = present_ns > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)present_ns;
    if (!n) { least[0] = least[1] = 0xFFFFFFFFu; tried = 0; since = 8; }
    if (n % 256 == 0) { least[1] = least[0]; least[0] = 0xFFFFFFFFu; }
    if (v < least[0]) least[0] = v;
    last[n++ % 8] = v;
    if (since < 8) since++;
    if (n < 16 || since < 8) return;                     /* (eight more, before it is set again) */
    uint32_t usual = least[0] < least[1] ? least[0] : least[1], held_up = last[0];
    for (int i = 1; i < 8; i++) if (last[i] < held_up) held_up = last[i];
    if (held_up < usual + 300000u) { tried = 0; return; }
    if (tried && held_up + 300000u > tried) {
        least[0] = least[1] = held_up;
        tried = 0;
        return;
    }
    tried = held_up;
    since = 0;
    next_deadline += held_up - usual + (beat_edge ? 100000u : frame_ns / 2);    /* (a deeper queue: half a frame clear of it) */
    beat_hurry = 0;
}

static int classic_mode(void);
static int mid_wanted(void) { return !classic_mode() && !SDL_strcasecmp(setting("video.between"), "on"); }

static uint64_t beat_checked;                            /* when the display was last asked (0: ask) */
static void vsync_update(void) {
    static int slow = -1;
    int asked = !SDL_strcasecmp(setting("video.vsync"), "on"), between = mid_wanted();
    int want = (asked || between) && !held(IN_FF) && !continuing_now && dive_wait != 1 && !arena_scanning && frame_count >= test_fast_until &&
               !(SDL_GetWindowFlags(window) & (SDL_WINDOW_OCCLUDED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN));
    if (want) {
        uint64_t now = SDL_GetTicksNS();
        if (slow < 0 || !beat_checked || now - beat_checked > 2000000000ull) {     /* (the window may have moved to another display) */
            const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
            int was = slow;
            slow = dm && dm->refresh_rate > 1.0f && dm->refresh_rate < 59.0f;
            if (slow && was != 1)
                SDL_Log("v-sync: this display refreshes %.1f times a second, fewer than the game's 59.92: left off",
                        (double)dm->refresh_rate);
            if (!slow) beat_set(dm);
            else mid_refresh = 0;
            beat_checked = now;
        }
        if (slow || (!asked && !mid_refresh)) want = 0;      /* (only for the pictures between, and this display has no time for any) */
    }
    static int refused;                                      /* the renderer cannot: not asked again each frame */
    static int said;                                         /* the log has it (once each time the setting goes on) */
    if (!asked && !between) refused = said = 0;
    else if (refused) want = 0;
    if (want && want == vsync_now && !said) { SDL_Log("v-sync: on"); said = 1; }    /* (it was, for the launcher) */
    if (want == vsync_now) return;
    if (!SDL_SetRenderVSync(renderer, want ? 1 : 0) && want) {
        SDL_Log("v-sync: not available here (%s)", SDL_GetError());
        refused = 1;
        return;
    }
    vsync_now = want;
    if (!want) { beat_is(NTSC_FRAME_NS, 0); beat_checked = 0; mid_refresh = 0; }     /* the console's own time */
    if (want && !said) { SDL_Log("v-sync: on"); said = 1; }
}

/* What is drawn by the clock: the launcher, the openings, the film, the flights, a save's dive. A picture of theirs is of a
 * moment, not one of a count, so any number a second will do, and the right one is the display's own: one for each refresh (for
 * every second or third, where that would be more than anyone sees, or than this machine can draw), of a moment just as much
 * later than the last. Fewer, or as they come, and a planet's slow turn stutters; more, and they are drawn for nobody. V-Sync
 * is on for them whatever the setting: nobody is waiting for a button's answer here. */
#define SCENE_MOST 250                                   /* pictures a second, at most */
#ifdef __ANDROID__
#define LAUNCHER_MOST 62                                 /* (left standing there, it should not empty a battery) */
#else
#define LAUNCHER_MOST 150
#endif
static uint64_t scene_at;                                /* the moment of the picture being drawn (0: no scene is on, or not by this pace) */
static uint64_t scene_t0, scene_shown, scene_checked;
static int scene_most, scene_each = 1, scene_more, scene_late;    /* refreshes a picture beyond what scene_most asks: a slow machine; how often late, of late */
static uint64_t scene_need;                              /* the longest a picture took to draw since the display was asked */
static int scene_calm, scene_pause;                      /* looks at it since it was last too slow; how many before more pictures are tried */

static uint64_t scene_now(void) {
    return scene_at ? scene_at : SDL_GetTicksNS();
}
static void scene_beat(void) {
    double hz = display_hz(SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)));
    int known = hz >= 20.0 && hz < 1000.0;
    if (!known) hz = 60.0;
    int each = scene_each = (int)ceil(hz / scene_most - 0.02) + scene_more;
    static int refused;
    int want = known && !refused && !(SDL_GetWindowFlags(window) & (SDL_WINDOW_OCCLUDED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN));
    if (want != vsync_now) {
        if (SDL_SetRenderVSync(renderer, want) || !want) vsync_now = want;
        else { refused = 1; want = 0; }
    }
    beat_is((uint64_t)(1e9 * each / hz + 0.5), want ? each : 0);
    scene_checked = SDL_GetTicksNS();
}
/* one begins (or goes on, after another): so many pictures a second at most */
static void scene_begin(int most) {
    scene_most = most;
    scene_more = scene_late = scene_calm = 0;
    scene_pause = 1;
    scene_t0 = SDL_GetTicksNS();
    scene_shown = 0;
    scene_at = 0;
    if (test_record_path || test_menu_script) return;    /* (a video being recorded, a test's script: below) */
    scene_beat();
    show_n = 0;
    show_after = 0;
    clock_restart();
    tick_at = work_start = scene_at = next_deadline;
}
/* its picture is drawn: shown, when its turn comes */
static void scene_show(void) {
    SDL_FlushRenderer(renderer);
    if (scene_at) show_wait();
    uint64_t t = SDL_GetTicksNS();
    SDL_RenderPresent(renderer);
    present_ns = SDL_GetTicksNS() - t;
    if (scene_at) beat_follow();
}
/* the wait for the next one's moment */
static void scene_wait(int script_ms) {
    uint64_t now = SDL_GetTicksNS();
    scene_shown++;
    if (!scene_at) {
        if (!test_record_path) SDL_Delay(script_ms);     /* (a script's steps go by the pictures) */
        else if (scene_t0 + scene_shown * 1000000000ull / 60ull > now)    /* (a video: 60 a second) */
            SDL_DelayPrecise(scene_t0 + scene_shown * 1000000000ull / 60ull - now);
        return;
    }
    if (ready_at > work_start && ready_at - work_start > scene_need) scene_need = ready_at - work_start;
    if (now - scene_checked > 1000000000ull) {           /* once a second: the window may have moved to another display, or the pictures be quick again */
        if (scene_more > 0 && !scene_late && ++scene_calm >= scene_pause && scene_need * 4 / 3 < frame_ns * (uint64_t)(scene_each - 1) / (uint64_t)scene_each) {
            scene_more--;
            scene_calm = 0;
        }
        scene_need = 0;
        scene_beat();
    }
    /* more than this machine can draw: more than one in nine late, for a fifth of a second and longer */
    int ms = (int)(frame_ns / 100000);                   /* (tenths of one) */
    if (now > next_deadline + frame_ns + frame_ns / 4) scene_late += 8 * ms;
    else scene_late = scene_late > ms ? scene_late - ms : 0;
    if (scene_late > 16000 && frame_ns < 30000000ull) {
        scene_more++;
        scene_late = 0;
        if (scene_calm < 2 && scene_pause < 32) scene_pause *= 2;    /* (tried too early: later the next time) */
        scene_calm = 0;
        scene_beat();
        show_n = 0;
    }
    if (now > next_deadline + frame_ns + frame_ns / 2)   /* (moments that have gone by need no picture) */
        next_deadline += (now - next_deadline - frame_ns / 2) / frame_ns * frame_ns;
    tick_wait();
    scene_at = tick_at;
}
/* the game's clock again */
static void scene_end(void) {
    scene_at = 0;
    beat_is(NTSC_FRAME_NS, 0);
    beat_checked = 0;
    show_n = 0;
    show_after = 5000000ull;
    clock_restart();
    tick_at = 0;
}

/* ------------------------------------------------------------------ a random battle's way in (an experiment)
 * PsiLok, 2026-12-20: "I'd like to explore random battle encounter transitions". The game's own: white bars close
 * over the field in a quarter of a second while its colours rise to white, then the battle fades in from white
 * (FieldRoutine_Battle2). Here the field's last picture is kept as the game starts that (enc_watch), and for ENC_T
 * seconds it is what the player sees, coming apart over white in one of four ways; then the white lifts off the
 * battle, already fading in under it. The game runs on beneath, untouched. enhance.battle_transition. */
static SDL_Texture *enc_tex;                         /* the field as the battle struck, at the output's size */
static int enc_tw, enc_th;
static int enc_kind;                                 /* running: 1 shatter, 2 slash, 3 swirl, 4 rush; 0 none */
static int enc_grab;                                 /* (its picture to be taken at the next present) */
static uint64_t enc_f0;
static uint32_t enc_seed;
#define ENC_T 0.80f                                  /* the picture coming apart */
#define ENC_OUT 0.22f                                /* the white lifting */

static int enc_style(void) {
    const char *v = setting("enhance.battle_transition");
    if (classic_mode()) return 0;
    return !SDL_strcasecmp(v, "shatter") ? 1 : !SDL_strcasecmp(v, "slash") ? 2 : !SDL_strcasecmp(v, "swirl") ? 3
         : !SDL_strcasecmp(v, "rush") ? 4 : 0;
}
static float enc_rnd(uint32_t a, uint32_t b) {
    uint32_t h = enc_seed ^ (a * 0x9E3779B1u) ^ (b * 0x85EBCA77u);
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return (float)(h & 0xFFFFFF) / 16777216.0f;
}
static float enc_ss(float a, float b, float x) {
    x = (x - a) / (b - a);
    x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
    return x * x * (3.0f - 2.0f * x);
}
static void enc_vert(SDL_Vertex *v, float x, float y, float tx, float ty, float a) {
    v->position.x = x; v->position.y = y;
    v->tex_coord.x = tx; v->tex_coord.y = ty;
    v->color.r = v->color.g = v->color.b = 1.0f; v->color.a = a;
}

/* glass: the picture cracks from the middle outwards and its pieces fly off, turning, and fall */
#define ENC_NX 14
#define ENC_NY 8
static void enc_shatter(float u, float W, float H) {
    static SDL_FPoint g[(ENC_NY + 1) * (ENC_NX + 1)];
    static SDL_Vertex v[ENC_NX * ENC_NY * 6];
    for (int iy = 0; iy <= ENC_NY; iy++)
        for (int ix = 0; ix <= ENC_NX; ix++) {
            float fx = (float)ix / ENC_NX, fy = (float)iy / ENC_NY;
            if (ix > 0 && ix < ENC_NX) fx += (enc_rnd((uint32_t)ix, (uint32_t)iy * 2) - 0.5f) * 0.72f / ENC_NX;
            if (iy > 0 && iy < ENC_NY) fy += (enc_rnd((uint32_t)ix, (uint32_t)iy * 2 + 1) - 0.5f) * 0.72f / ENC_NY;
            g[iy * (ENC_NX + 1) + ix].x = fx * W;
            g[iy * (ENC_NX + 1) + ix].y = fy * H;
        }
    float fcx = W * 0.5f, fcy = H * 0.52f, far = sqrtf(W * W + H * H) * 0.5f;
    int n = 0;
    for (int iy = 0; iy < ENC_NY; iy++)
        for (int ix = 0; ix < ENC_NX; ix++) {
            const SDL_FPoint q[4] = {g[iy * (ENC_NX + 1) + ix], g[iy * (ENC_NX + 1) + ix + 1],
                                     g[(iy + 1) * (ENC_NX + 1) + ix + 1], g[(iy + 1) * (ENC_NX + 1) + ix]};
            uint32_t cell = (uint32_t)(iy * ENC_NX + ix);
            int flip = enc_rnd(cell, 900) < 0.5f;
            const int T[2][2][3] = {{{0, 1, 2}, {0, 2, 3}}, {{0, 1, 3}, {1, 2, 3}}};
            for (int k = 0; k < 2; k++) {
                uint32_t id = cell * 2 + (uint32_t)k + 5000;
                const int *t = T[flip][k];
                float cx = (q[t[0]].x + q[t[1]].x + q[t[2]].x) / 3.0f, cy = (q[t[0]].y + q[t[1]].y + q[t[2]].y) / 3.0f;
                float dx = cx - fcx, dy = cy - fcy, d = sqrtf(dx * dx + dy * dy);
                float wait = 0.34f * d / far + 0.07f * enc_rnd(id, 11);
                float s = (u - wait) / (1.0f - wait);
                s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
                float e = s * s;
                float ox = (dx / (d + 1.0f) + (enc_rnd(id, 12) - 0.5f) * 0.9f) * e * W * 0.80f;
                float oy = (dy / (d + 1.0f) + (enc_rnd(id, 13) - 0.5f) * 0.9f) * e * W * 0.80f + e * s * H * 0.55f;
                float ang = (enc_rnd(id, 14) - 0.5f) * 8.0f * e, ca = cosf(ang), sa = sinf(ang);
                float tip = cosf((enc_rnd(id, 15) - 0.5f) * 11.0f * e);      /* (turning over, edge on and back) */
                float sc = 1.0f - 0.45f * e, a = 1.0f - enc_ss(0.60f, 1.0f, s);
                for (int j = 0; j < 3; j++) {
                    float rx = (q[t[j]].x - cx) * sc * tip, ry = (q[t[j]].y - cy) * sc;
                    enc_vert(&v[n++], cx + rx * ca - ry * sa + ox, cy + rx * sa + ry * ca + oy, q[t[j]].x / W, q[t[j]].y / H, a);
                }
            }
        }
    SDL_RenderGeometry(renderer, enc_tex, v, n, NULL, 0);
}

/* blades: three cuts flash across, one after another, and the picture slides apart along them */
static void enc_slash(float u, float W, float H) {
    static const float L[3] = {0.34f, 0.50f, 0.82f}, R[3] = {0.14f, 0.58f, 0.66f};   /* each cut's height at the left
                                                                                       * edge and at the right */
    SDL_Vertex v[4 * 6];
    int n = 0;
    float s = u < 0.46f ? 0.0f : (u - 0.46f) / 0.54f, e = s * s * (0.4f + 0.6f * s);
    for (int j = 0; j < 4; j++) {
        float tl = j ? L[j - 1] : 0.0f, tr = j ? R[j - 1] : 0.0f, bl = j < 3 ? L[j] : 1.0f, br = j < 3 ? R[j] : 1.0f;
        int c = j < 3 ? j : 2;                                       /* the cut it slides along */
        float sx = W, sy = (R[c] - L[c]) * H, len = sqrtf(sx * sx + sy * sy), sign = j & 1 ? -1.0f : 1.0f;
        float ox = sign * e * 1.15f * W * sx / len, oy = sign * e * 1.15f * W * sy / len;
        for (int k = 0; k < 3; k++)                                 /* a cut made: its two sides a hair apart */
            oy += (j > k ? 1.0f : -1.0f) * H * 0.005f * enc_ss(0.09f + 0.13f * (float)k, 0.14f + 0.13f * (float)k, u);
        float a = 1.0f - enc_ss(0.70f, 1.0f, s);
        const float px[4] = {0.0f, 1.0f, 1.0f, 0.0f}, py[4] = {tl, tr, br, bl};
        const int Q[6] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; k++)
            enc_vert(&v[n++], px[Q[k]] * W + ox, py[Q[k]] * H + oy, px[Q[k]], py[Q[k]], a);
    }
    SDL_RenderGeometry(renderer, enc_tex, v, n, NULL, 0);
    for (int k = 0; k < 3; k++) {                                   /* the blades' light */
        float t = u - (0.04f + 0.13f * (float)k);
        if (t <= 0.0f || t > 0.34f) continue;
        float head = t / 0.07f > 1.0f ? 1.0f : t / 0.07f, glow = 1.0f - enc_ss(0.07f, 0.34f, t);
        float x0 = k & 1 ? W : 0.0f, y0 = (k & 1 ? R[k] : L[k]) * H, x1 = k & 1 ? 0.0f : W, y1 = (k & 1 ? L[k] : R[k]) * H;
        x1 = x0 + (x1 - x0) * head;
        y1 = y0 + (y1 - y0) * head;
        float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy) + 0.001f, nx = -dy / len, ny = dx / len;
        for (int pass = 0; pass < 2; pass++) {
            float th = H * (pass ? 0.012f : 0.050f) * (0.35f + 0.65f * glow), a = (pass ? 1.0f : 0.38f) * glow;
            SDL_Vertex b[6];
            const float bx[4] = {x0, x1 + nx * th, x1 - nx * th, x0}, by[4] = {y0, y1 + ny * th, y1 - ny * th, y0};
            const float mx = (x0 + x1) / 2.0f, my = (y0 + y1) / 2.0f;   /* a lens: thin at its ends, full in the middle */
            enc_vert(&b[0], bx[0], by[0], 0, 0, a); enc_vert(&b[1], mx + nx * th, my + ny * th, 0, 0, a);
            enc_vert(&b[2], mx - nx * th, my - ny * th, 0, 0, a); enc_vert(&b[3], x1, y1, 0, 0, a);
            enc_vert(&b[4], mx + nx * th, my + ny * th, 0, 0, a); enc_vert(&b[5], mx - nx * th, my - ny * th, 0, 0, a);
            (void)bx; (void)by;
            SDL_RenderGeometry(renderer, NULL, b, 6, NULL, 0);
        }
    }
}

/* a whirlpool: the picture winds round its middle, tighter and nearer, into the white */
#define ENC_SX 28
#define ENC_SY 16
static void enc_swirl(float u, float W, float H) {
    static SDL_Vertex v[(ENC_SY + 1) * (ENC_SX + 1)];
    static int ix[ENC_SX * ENC_SY * 6];
    float cx = W * 0.5f, cy = H * 0.5f, far = sqrtf(W * W + H * H) * 0.5f, e = u * u;
    float zoom = 1.0f + 1.5f * e * u, a = 1.0f - enc_ss(0.50f, 1.0f, u);
    for (int y = 0; y <= ENC_SY; y++)
        for (int x = 0; x <= ENC_SX; x++) {
            float fx = (float)x / ENC_SX, fy = (float)y / ENC_SY, dx = fx * W - cx, dy = fy * H - cy;
            float r = sqrtf(dx * dx + dy * dy) / far, k = 1.0f - r;
            float ang = e * (6.0f * k * k + 0.7f), ca = cosf(ang), sa = sinf(ang);
            enc_vert(&v[y * (ENC_SX + 1) + x], cx + (dx * ca - dy * sa) * zoom, cy + (dx * sa + dy * ca) * zoom, fx, fy, a);
        }
    int n = 0;
    for (int y = 0; y < ENC_SY; y++)
        for (int x = 0; x < ENC_SX; x++) {
            int p = y * (ENC_SX + 1) + x;
            ix[n++] = p; ix[n++] = p + 1; ix[n++] = p + ENC_SX + 2;
            ix[n++] = p; ix[n++] = p + ENC_SX + 2; ix[n++] = p + ENC_SX + 1;
        }
    SDL_RenderGeometry(renderer, enc_tex, v, (ENC_SY + 1) * (ENC_SX + 1), ix, n);
}

/* a rush: the picture streaks out from its middle, as if the party were flung into the fight */
static void enc_rush(float u, float W, float H) {
    float gone = 1.0f - enc_ss(0.52f, 1.0f, u), push = powf(u, 1.4f) * 2.6f;
    for (int i = 0; i <= 12; i++) {
        float sc = 1.0f + push * (float)i / 12.0f, a = i ? 0.20f * gone * (u < 0.06f ? u / 0.06f : 1.0f) : gone;
        SDL_FRect d = {W * 0.5f - W * sc * 0.5f, H * 0.5f - H * sc * 0.5f, W * sc, H * sc};
        SDL_SetTextureAlphaModFloat(enc_tex, a);
        SDL_RenderTexture(renderer, enc_tex, NULL, &d);
    }
    SDL_SetTextureAlphaModFloat(enc_tex, 1.0f);
}

/* over the game's picture (shown at dst; bd: the border's colour), under the port's own layers */
static void enc_draw(SDL_Texture *shown, const SDL_FRect *dst, int ow, int oh, uint32_t bd) {
    if (!enc_kind) return;
    if (enc_grab) {                                  /* the field's last picture, kept */
        enc_grab = 0;
        if (enc_tex && (enc_tw != ow || enc_th != oh)) { SDL_DestroyTexture(enc_tex); enc_tex = NULL; }
        if (!enc_tex) {
            enc_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, ow, oh);
            enc_tw = ow;
            enc_th = oh;
        }
        if (enc_tex) {
            SDL_SetTextureBlendMode(enc_tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(enc_tex, SDL_SCALEMODE_LINEAR);
            SDL_SetRenderTarget(renderer, enc_tex);
            SDL_SetRenderDrawColor(renderer, (Uint8)(bd >> 16), (Uint8)(bd >> 8), (Uint8)bd, 255);
            SDL_RenderClear(renderer);
            SDL_RenderTexture(renderer, shown, NULL, dst);
            SDL_SetRenderTarget(renderer, NULL);
        }
    }
    float t = (float)(frame_count - enc_f0) / 60.0f, u = t / ENC_T;
    if (!enc_tex || t > ENC_T + ENC_OUT) { enc_kind = 0; return; }
    float white = u < 1.0f ? (t / 0.10f > 1.0f ? 1.0f : t / 0.10f) : 1.0f - (t - ENC_T) / ENC_OUT;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColorFloat(renderer, 1.0f, 1.0f, 1.0f, white);
    SDL_RenderFillRect(renderer, NULL);
    if (u >= 1.0f) return;
    if (enc_kind == 1) enc_shatter(u, (float)ow, (float)oh);
    else if (enc_kind == 2) enc_slash(u, (float)ow, (float)oh);
    else if (enc_kind == 3) enc_swirl(u, (float)ow, (float)oh);
    else enc_rush(u, (float)ow, (float)oh);
}

/* each frame of the game: a random battle struck (the field's routine $14 just set, Battle_Type 2)? */
static void enc_watch(void) {
    static int was;
    unsigned mode = (unsigned)(m68k_ram[0xEF00] << 8 | m68k_ram[0xEF01]), rout = (unsigned)(m68k_ram[0xEC20] << 8 | m68k_ram[0xEC21]);
    int now = mode == 0x0C && rout == 0x14 && m68k_ram[0xECEE] == 2;
    if (now && !was && enc_style()) {
        enc_kind = enc_style();
        enc_grab = 1;
        enc_f0 = frame_count;
        enc_seed = (uint32_t)frame_count * 2654435761u + 12345u;
    }
    was = now;
    if (enc_kind && (float)(frame_count - enc_f0) / 60.0f > ENC_T + ENC_OUT + 0.1f) enc_kind = 0;   /* (never shown) */
    depth_intro_cover(enc_kind && (float)(frame_count - enc_f0) / 60.0f < ENC_T);   /* the battle's close-up waits */
    {   /* testing: PSIV_ENC_FORCE=F, a random battle struck at frame F, as RunRandomBattles strikes one */
        static long force = -2;
        if (force == -2) { const char *e = SDL_getenv("PSIV_ENC_FORCE"); force = e ? atol(e) : -1; }
        if (force >= 0 && frame_count >= (uint64_t)force && mode == 0x0C && rout == 0) {
            m68k_ram[0xEC20] = 0;
            m68k_ram[0xEC21] = 0x14;
            force = -1;
        }
    }
    if (SDL_getenv("PSIV_ENC_LOG")) {                /* (testing: when the game's own steps fall) */
        static unsigned lm = 0xFFFF, lr = 0xFFFF;
        if (mode != lm || rout != lr) SDL_Log("enc: frame %llu mode %02X routine %02X", (unsigned long long)frame_count, mode, rout);
        lm = mode; lr = rout;
    }
}

/* ------------------------------------------------------------------ pictures between the game's (video.between; between.h)
 * On a display that refreshes more often than the game draws, the map is moved on at each refresh while the party walks.
 * The frame's own picture is then drawn a part of its step short of its place, and more follow in the time that is otherwise
 * spent waiting for the next frame, one for each refresh: V-Sync is on, so each waits for one of its own. Where a frame is
 * a whole number of refreshes (120, 180, 240 a second) the steps are equal, and the last picture is the frame as it is;
 * elsewhere (144, 165) each has the map where it is at that refresh.
 *
 * When the display refreshes is found out by asking for more than it has: a second picture right behind the first is held
 * up till the first has gone on. A picture is given to the display right after a refresh, for the next one: never sooner,
 * so it is sure which one it goes on with. By the same the game's clock is moved until a frame's picture is ready a little
 * before a refresh. That leaves the frame's work, in which nothing can be shown, all the time there is: nearly two
 * refreshes, the one before having been given its picture as the work began. Where the work takes longer still, only every
 * second refresh has a picture of its own (or every third). */
static Between mid;                                      /* this frame's: what moved, and the pieces */
static SDL_Texture *mid_tex, *mid_shown;                 /* the pieces' sheet; the picture they belong to */
static int mid_ds, mid_tex_ds;                           /* a game pixel of theirs is so many */
static int mid_step;                                     /* refreshes a picture */
static uint64_t mid_first, mid_from;                     /* the refresh the frame's own picture is for; where the map's way from the last frame begins */
static uint64_t mid_seen, mid_handed;                    /* a moment the display refreshed (0: not known); when the frame's own picture was handed over */
static uint64_t mid_need;                                /* so long before a refresh a picture must be there to go on with it (mid_learn) */
static uint64_t mid_cost;                                /* handing a picture over takes so long by itself, with no wait for the display (mid_handing) */
#define MID_SPARE (mid_refresh / 5 < 800000 ? mid_refresh / 5 : 800000)      /* and so much earlier it should be */
#define MID_LEAD (mid_need + MID_SPARE)
#define MID_LEAST (mid_need + MID_SPARE / 2)             /* (nearer than this before a refresh, it is for the one after) */
#define MID_ROOM (mid_refresh / 8 < 500000 ? mid_refresh / 8 : 500000)       /* after a refresh, before the next one's picture is given */

/* can this frame have some? Only the field as the player walks it, with nothing over it */
static int mid_may(void) {
    return mid_wanted() && mid_refresh && vsync_now && tick_at && !arena_mode && !scene_hold && !enc_kind && !enc_grab && !map_open && !menu_is_open()
        && ui_ram16(0xEF00) == 0x0C && !fpview_active() && !battleui_active() && !fieldmenu_active()
#ifdef PSIV_HAVE_CRT_GDV_MINI
        && SDL_strcasecmp(setting("video.filter"), "crt-gdv-mini")      /* (its shader draws the picture whole) */
#endif
        && !test_record_path && !test_capture_path && !test_shot;
}

/* The frame's own picture was handed over in so long. The display never holds it up (it has taken the one before by then), so
 * that is what handing one over takes here: some hundredths of a millisecond, or a few whole ones with a slow driver. */
static void mid_handing(uint64_t took) {
    if (!mid_cost || took < mid_cost + 1000000) mid_cost = !mid_cost ? took : (mid_cost * 31 + took) / 32;
    else mid_cost += 1000000 / 32;                       /* (a rare long one says little) */
}

/* The frame's own picture went on `took` after it was given. How late is too late differs from system to system (a compositor
 * wants a picture some milliseconds ahead): where it is given a little sooner than was thought to be enough, and goes on with
 * the refresh after all the same, time and again, it takes more. (If more does not help, the display is just one behind.) */
static void mid_learn(uint64_t took) {
    static uint64_t of;
    static int missed, one_behind;
    uint64_t r = mid_refresh, lead = took % r;
    if (of != r || !mid_need) { of = r; mid_need = 400000; missed = one_behind = 0; return; }
    if (one_behind || lead < mid_need || lead > mid_need + 2 * MID_SPARE) return;
    if (took < r) { if (missed) missed--; return; }
    if (++missed < 3) return;
    missed = 0;
    mid_need += 400000;
    if (mid_need > r * 3 / 4) { mid_need = 400000; one_behind = 1; }
}

/* The display refreshed (at), and a frame's picture, given from `from` on, is to be there `lead` before that: the clock is set
 * by it (since: so many frames after the last time). 1: it was about right.
 *
 * A display with a variable rate refreshes when a picture comes: that is always right, and wherever the clock is set, the next
 * look finds the same. After two big moves that changed nothing it is taken for one, and the game keeps its own time
 * (beat_loose). A display with a beat goes past that time little by little: if what the looks find moves on and on, there is
 * one after all (a window and the whole screen may differ in that). */
static int64_t beat_near(int64_t t, int64_t r) {         /* t as a distance from the nearest refresh */
    t %= r;
    return t > r / 2 ? t - r : t < -r / 2 ? t + r : t;
}
static int beat_by(uint64_t at, uint64_t from, uint64_t lead, int since) {
    static int off;                                      /* how often in a row it was not */
    static int odd, said;                                /* how often it was not as on the kind of display it is taken for */
    static int64_t of, was, moved;                       /* what was found before, and how the clock was moved then */
    static int ago;                                      /* so many frames before (beat_loose) */
    const int64_t r = (int64_t)mid_refresh, most = since < 4 ? 50000 : 400000, is = (int64_t)((at - from) % mid_refresh);
    if (of != r) { of = r; beat_may = r; beat_loose = odd = 0; moved = 0; }      /* it may be moved by so much: a refresh at first, then a hair for each frame */
    else if ((beat_may += 50000 * (int64_t)since) > r) beat_may = r;
    int64_t by = beat_near(is - was, r);
    if (beat_loose) {
        int on = by > r / 6 || by < -r / 6;
        if ((ago += since) < 3600 && !on) return 1;      /* (a minute: whatever was before that was chance) */
        odd = on ? odd + 1 : 0;
        was = is;
        ago = 0;
        if (odd < 4) return 1;
        beat_loose = odd = 0;
        beat_checked = 0;                                /* (vsync_update asks the display again) */
        return 0;
    }
    if (moved > r / 5 || moved < -r / 5) odd = by < r / 10 && by > -r / 10 ? odd + 1 : 0;
    was = is;
    moved = 0;
    if (odd > 1) {
        if (!said) SDL_Log("v-sync: this display's rate goes by the game's pictures: it keeps its own time");
        said = 1;
        beat_loose = 1;
        beat_checked = 0;
        odd = ago = 0;
        return 1;
    }
    by = beat_near(is - (int64_t)lead, r);               /* (more than 0: it could be given too soon) */
    int near = by < r / 6 && by > -r / 6;
    if (near) {                                          /* a little at a time */
        off = 0;
        by /= since < 4 ? 8 : 2;
        by = by > most ? most : by < -most ? -most : by;
    } else if (++off < (since < 4 ? 3 : 2)) by = 0;      /* (once or twice: a wrong measure) */
    else off = 0;                                        /* at once: a frame's work has become longer */
    by = by > beat_may ? beat_may : by < -beat_may ? -beat_may : by;         /* (all in all the game's pace stays within 0.3 % of its own, whatever is measured) */
    beat_may -= by < 0 ? -by : by;
    next_deadline += (uint64_t)by;
    moved = by;
    return near;
}

/* the frame's own picture went on (at): when the display refreshes; and the clock is set by it */
static int mid_went_on(uint64_t at, int since) {
    static int astray;                                   /* how often in a row the display was not where it was thought to be */
    int64_t r = (int64_t)mid_refresh, by = mid_seen ? (int64_t)(at - mid_seen) % r : 0;
    if (by > r / 2) by -= r;
    if (by < -r / 2) by += r;
    if (!mid_seen || ((by > r / 8 || by < -r / 8) && ++astray > 4)) { mid_seen = at; astray = 0; }
    else if (by <= r / 8 && by >= -r / 8) { mid_seen = at - (uint64_t)(by - by / 4); astray = 0; }
    mid_learn(at - mid_handed);
    return !mid_each || beat_by(at, mid_from, MID_LEAD, since);
}

/* the frame is composed (px, a row `stride`, `ds` pixels for each of the game's; was: the one before, the same way): what moved? */
static void mid_frame(SDL_Texture *shown, const uint32_t *px, const uint32_t *was, int stride, int ds, int w, int h) {
    mid_on = between_frame(frame_lines, w, h, px, was, stride, ds, &mid);
    if (!mid_on) return;
    if (!mid_need) mid_learn(0);
    static int fewer;                                    /* (how long a smaller step has been enough) */
    int step = 1;                                        /* the last picture must be given before the next frame's work begins, and there must be time for all */
    const uint64_t busy = show_after + 1000000, last = show_after + mid_cost + MID_LEAD + MID_ROOM;
    while (step < mid_each && (mid_each % step || last > (uint64_t)(step + 1) * mid_refresh || busy + mid_cost * (uint64_t)(mid_each / step) > frame_ns)) step++;
    if (step >= mid_step || mid_step >= mid_each || ++fewer > 120) { mid_step = step; fewer = 0; }     /* (elsewhere, now and then one is left out) */
    if (mid_each ? mid_step >= mid_each : busy + mid_cost * (frame_ns / mid_refresh + 1) > frame_ns) { mid_on = 0; return; }
    if (!mid_tex || mid_tex_ds != ds) {
        if (mid_tex) SDL_DestroyTexture(mid_tex);
        mid_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, BETWEEN_W * ds, BETWEEN_H * ds);
        if (!mid_tex) { mid_on = 0; return; }
        SDL_SetTextureBlendMode(mid_tex, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
        mid_tex_ds = ds;
    }
    int row = BETWEEN_W * ds;
    if (mid.used_h) SDL_UpdateTexture(mid_tex, &(SDL_Rect){0, 0, mid.used_w * ds, mid.used_h * ds}, between_sheet(), row * 4);
    if (mid.strip_w) SDL_UpdateTexture(mid_tex, &(SDL_Rect){BETWEEN_STRIP * ds, 0, mid.strip_w * ds, BETWEEN_H * ds}, between_sheet() + BETWEEN_STRIP * ds, row * 4);
    mid_shown = shown;
    mid_ds = ds;
    mid_from = tick_at + show_after;                     /* (when it can be given) */
    uint64_t r = mid_refresh, at = mid_from + MID_LEAST;
    mid_first = !mid_seen ? mid_from + MID_LEAD : mid_seen > at ? mid_seen - (mid_seen - at) / r * r : mid_seen + ((at - mid_seen) / r + 1) * r;
    mid_open = mid_seen ? mid_first - r + MID_ROOM : 0;
}

/* how much of the way is still to go in the picture for the i-th refresh of the frame (0: its first) */
static float mid_left(int i) {
    i -= i % mid_step;
    float t = mid_each ? (float)(i + mid_step) / (float)mid_each : (float)((double)(int64_t)(mid_first + (uint64_t)i * mid_refresh - mid_from) / (double)frame_ns);
    return t >= 1.0f ? 0.0f : t <= 0.0f ? 1.0f : 1.0f - t;
}

/* the game's picture with that much of the way to go, over the picture as it is */
static SDL_FPoint mid_moved(float left, int mx, int my) {     /* (whole pixels of the display: every game pixel keeps its size) */
    return (SDL_FPoint){-roundf(left * (float)mx * pic_dst.w / (float)pic_fw), -roundf(left * (float)my * pic_dst.h / (float)pic_h)};
}
static void mid_draw(float left) {
    float kx = pic_dst.w / (float)pic_fw, ky = pic_dst.h / (float)pic_h, ds = (float)mid_ds;
    SDL_FRect field = {pic_dst.x + (float)pic_pm * kx, pic_dst.y, (float)pic_w * kx, pic_dst.h};      /* (side panels stay where they are) */
    int x0 = (int)lrintf(field.x), y0 = (int)lrintf(field.y);
    SDL_SetRenderClipRect(renderer, &(SDL_Rect){x0, y0, (int)lrintf(field.x + field.w) - x0, (int)lrintf(field.y + field.h) - y0});
    SDL_FPoint go = mid_moved(left, mid.mx, mid.my);
    if (go.x != 0 || go.y != 0) {
        SDL_FRect of = {(float)pic_pm * ds, 0, (float)pic_w * ds, (float)pic_h * ds}, to = {field.x + go.x, field.y + go.y, field.w, field.h};
        SDL_RenderTexture(renderer, mid_shown, &of, &to);
    }
    SDL_ScaleMode sm = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(mid_shown, &sm);
    SDL_SetTextureScaleMode(mid_tex, sm);
    for (int i = 0; i < mid.n; i++) {
        const BetweenPiece *p = &mid.piece[i];
        SDL_FPoint g = mid_moved(left, p->mx, p->my);
        SDL_FRect of = {(float)p->sx * ds, (float)p->sy * ds, (float)p->w * ds, (float)p->h * ds};
        SDL_FRect to = {field.x + (float)p->x * kx + g.x, field.y + (float)p->y * ky + g.y, (float)p->w * kx, (float)p->h * ky};
        SDL_RenderTexture(renderer, mid_tex, &of, &to);
    }
    SDL_SetRenderClipRect(renderer, NULL);
}

/* the picture as composed, and what goes over it */
static void picture_draw(SDL_Texture *shown, int ow, int oh, float left) {
    /* round a picture that doesn't fill the window: the backdrop colour, as a
     * TV's border shows it -- the SEGA screen's blue reaches the window's edges
     * and fades with it */
    uint32_t bd = vdp_color(vdp.reg[7] & 63);
    SDL_SetRenderDrawColor(renderer, (Uint8)(bd >> 16), (Uint8)(bd >> 8), (Uint8)bd, 255);
    SDL_RenderClear(renderer);
#ifdef PSIV_HAVE_CRT_GDV_MINI
    int crt_active = crt_gdv_mini_begin(depth_shown ? depth_tex_w : pic_w, depth_shown ? depth_tex_h : pic_h, pic_w, pic_h, &pic_dst, 0);
#endif
    SDL_RenderTexture(renderer, shown, NULL, &pic_dst);
#ifdef PSIV_HAVE_CRT_GDV_MINI
    if (crt_active) crt_gdv_mini_end();
#endif
    SDL_FRect dst = pic_dst;
    if (left > 0.0f) {
        mid_draw(left);
        SDL_FPoint go = mid_moved(left, mid.mx, mid.my);
        dst.x += go.x;                                   /* (the mark where a click sends the party: on the map) */
        dst.y += go.y;
    }
    draw_walk_marker(&dst, pic_fw, pic_pm, pic_w, pic_h);
    enc_draw(shown, &pic_dst, ow, oh, bd);               /* (a random battle's way in, over the game's own) */
    map_draw_mini();                                     /* the world map, small, in the corner */
    if (!touch_editing()) touch_draw(renderer, ow, oh);  /* the on-screen pad, when touch is in use (arranged: menu_draw) */
    float card = arena_card_alpha();                     /* the Boss Arena: no map, its card */
    if (card > 0.0f) arena_card(ow, oh, card);
    if (wave_mode) wave_hud(ow, oh, card);               /* Wave Mode: the battle and the clock */
    rewind_draw(ow, oh);                                 /* a rewind's fade to white, and its note */
    savepages_draw(ow, oh);                             /* which page of saves the game's window shows */
    if (map_open) map_draw_full(ow, oh);                 /* the whole world map */
    if (menu_is_open()) menu_draw();
    scene_hold_draw(ow, oh);                             /* (Menu transitions: a save's dive's last picture over the map's
                                                          * loading till the field is up; a place's, dissolving into it) */
    scene_flash_draw(ow, oh);                            /* (Menu transitions: the game out of a save's dive, in a flash) */
}

/* the time till the next frame begins (next_deadline): the rest of its pictures */
static void mid_show(void) {
    uint64_t r = mid_refresh;
    int ow, oh;
    mid_on = 0;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    for (int i = 1; mid_each ? i < mid_each : mid_first + (uint64_t)i * r <= mid_from + MID_LEAST + frame_ns; i++) {
        uint64_t on = mid_first + (uint64_t)i * r, from = on - r + MID_ROOM, now = SDL_GetTicksNS();       /* its refresh; the one before is over */
        if (i > 1) {
            if (i % mid_step || now + mid_need > on) continue;     /* (the same picture; too late for this one) */
            if (from > next_deadline + 300000) break;
            if (from > now) SDL_DelayNS(from - now);
        }
        picture_draw(mid_shown, ow, oh, mid_left(i));
        SDL_FlushRenderer(renderer);
        uint64_t t0 = SDL_GetTicksNS();
        SDL_RenderPresent(renderer);
        uint64_t t1 = SDL_GetTicksNS();
        if (i > 1 || t1 - t0 < mid_cost + mid_cost / 2 + 200000) continue;
        mid_went_on(t1, 1);                              /* held up: the frame's own picture went on just now */
    }
}

/* V-Sync on a display that refreshes two, three, four times a frame, and no pictures between. A frame's picture goes on with
 * the next refresh there, whenever it comes, and is never held up: so nobody knows when that is, and each time the two clocks
 * have drifted so far that a picture comes just as the display refreshes, for some seconds one stays a refresh too long and
 * another one too short. So now and then, in the time that is otherwise spent waiting, the same picture is given again: that
 * one is held up till the first has gone on (or, where two or three may wait, the next one is), and the clock is set by it, so
 * that a frame's picture comes half way between two refreshes, as far from either as can be.
 *
 * A compositor takes a picture for a refresh only if it is there some milliseconds before, and that moment may lie just half
 * way: then some go on with this refresh and some with the next. So at first, and every half a minute, it is tried a sixth of
 * a refresh sooner and a sixth later. If they do not go on with the same one, the clock is set half a refresh further. */
static SDL_Texture *look_shown;                          /* the frame's picture, where drawn again it is the same (present) */
static void beat_look(void) {
    enum { SOONER, LATER, THERE };
    static int wait, calm, blind, side, where, with;
    static uint64_t took;                                /* from being given to going on, the last time */
    SDL_Texture *shown = look_shown;
    look_shown = NULL;
    if (scene_at || !beat_many() || !tick_at) { wait = calm = blind = where = 0; return; }
    if (++wait < (blind >= 4 ? 60 << (blind - 4) : calm < 8 ? 4 : 60) || !shown) return;
    const uint64_t r = mid_refresh, from = tick_at + show_after, now = SDL_GetTicksNS();
    uint64_t lead = mid_cost + 200000 + (side ? r : r / 2);      /* (it is there once it is handed over) */
    if (mid_wanted()) lead = MID_LEAD;
    else if (where != THERE) lead += where == SOONER ? r / 6 : r - r / 6;
    lead %= r;
    if (mid_handed > from + 200000) return;              /* (a late one says nothing) */
    if ((calm ? from + took : now + r) + 2 * mid_cost + 1000000 > next_deadline + (calm ? 0 : 1500000)) return;      /* (no time for it) */
    int ow, oh, i, since = wait;
    uint64_t on = 0;
    wait = 0;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    for (i = 1; i < mid_each && !on; i++) {              /* (never as many as would keep the next frame's waiting) */
        picture_draw(shown, ow, oh, 0.0f);
        SDL_FlushRenderer(renderer);
        uint64_t t0 = SDL_GetTicksNS();
        SDL_RenderPresent(renderer);
        uint64_t t1 = SDL_GetTicksNS();
        if (t1 - t0 >= mid_cost + mid_cost / 2 + 200000) on = t1;
    }
    if (!on) {                                           /* not held up: the first had just gone on, and there was time for no more; or more may wait here than were given */
        calm = 0;
        if (blind < 8 && ++blind < 4 && blind % 2) next_deadline += r / 2;      /* (elsewhere it will be, if it is the first) */
        return;
    }
    blind = 0;
    took = on - mid_handed;
    if (mid_wanted()) {
        mid_from = from;
        calm = mid_went_on(on, since) ? calm + 1 : 0;
        return;
    }
    calm = beat_by(on, from, lead, since) ? calm + 1 : 0;
    if (where == THERE) {
        if (calm > 40) where = SOONER, calm = 0;
    } else if (calm > 3) {
        int k = (int)((took + (side ? r / 2 : 0)) / r);         /* how many refreshes went by without it */
        if (where == LATER && k != with) side = !side;
        with = k;
        where++;
        calm = 0;
    }
}

static void present(const uint32_t *pixels, int w, int h, int compose) {
    vsync_update();
    mid_on = 0;
    look_shown = NULL;
    if (arena_scanning) {                                /* (unseen: a bar now and then) */
        static unsigned skipped;
        if ((skipped++ & 15) == 0) arena_scan_screen();
        return;
    }
    if (continuing_now || dive_wait == 1) {              /* Continue: the title goes by unseen, in black */
        static unsigned skipped;
        if ((skipped++ & 7) == 0) {
            int cw, ch;
            SDL_GetRenderOutputSize(renderer, &cw, &ch);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            scene_hold_draw(cw, ch);                     /* (Menu transitions: the dive's last picture, till the game shows) */
            if (arena_mode) arena_card(cw, ch, 1.0f);    /* (the Boss Arena: its card already) */
            SDL_RenderPresent(renderer);
        }
        return;
    }
    int ow, oh;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    /* side panels: exploration keeps its 320 view, the margins show the party */
    int pm = !fpview_active() && panels_on && frame_wide_margin > 0 && w == 320 && panels_field() ? panels_margin() : 0;
    int fw = w + 2 * pm;                                 /* the picture's width in game pixels */
    float sw = picture_width(fw, h, vdp_width()), sh = (float)h;
    float s = fminf((float)ow / sw, (float)oh / sh);
    /* Whole-number scaling (the sharpest) in a window, which the port sizes in whole steps anyway. Fullscreen and a
     * maximized window fill the screen: floored, a 224-line picture on a 1080-line screen came out 896 lines tall
     * with black all round it (GitHub issue 20) */
    int whole = setting_int("video.integer_scaling") && !fills_screen();
    if (whole && s >= 1.0f) s = floorf(s + 0.004f);      /* (TV pixels: the window made for it may be a fraction of a pixel short) */
    int frac = s > 1.0f && s != floorf(s);               /* not a whole number of screen pixels a game pixel */
    SDL_FRect dst = {((float)ow - sw * s) / 2, ((float)oh - sh * s) / 2, sw * s, sh * s};
    /* 16:10 is 358.4 pixels by 224, and the picture 358: on a screen of that shape (1280x800) it goes right to the edges,
     * not most of a pixel short of them on either side */
    if (!whole && fw > 320 && wide_1610() && dst.w > 0.995f * (float)ow && dst.h > 0.995f * (float)oh)
        dst = (SDL_FRect){0, 0, (float)ow, (float)oh};
    pic_dst = dst;
    pic_fw = fw;
    pic_w = w;
    pic_h = h;
    pic_pm = pm;

    int between = compose && mid_may(), words = 0, ds_was = depth_shown ? depth_tex_w / pic_fw : 0;
    const uint32_t *was = depth_shown && fw * ds_was == depth_tex_w ? depth_on_card : NULL;    /* (the frame before, as composed) */
    perf_begin(PERF_COMPOSE);
    if (compose) {
        if (depth_pixels == depth_on_card) depth_pixels = depth_store[depth_pixels == depth_store[0]];
        int ds = (int)ceilf(s);                          /* compose at about the display scale */
        if (ds < 1) ds = 1;
        if (ds > detail_cap) ds = detail_cap;            /* (at most 4: see detail_watch) */
        /* A scale that is not a whole number (fullscreen on most screens: 4.82 on a 1080-line screen): the picture
         * composed near the screen's scale and drawn with linear filtering keeps every game pixel the same size,
         * where nearest-neighbour would make one in five a screen pixel taller than the rest. Only while the
         * composed picture is within half again of the screen's scale: further off, the filtering softens more
         * than the unevenness shows */
        int blend = frac && s < 1.5f * (float)ds;
        int stride = fw * ds;
        /* Smoothing. Soft: the game's picture (and the water or battle depth drawn into it) is softened
         * here as the graphics card softens a frame that is not composed (smooth.h). Scale2x: the game's
         * picture is enlarged through the filter (scalex.h), every frame, so none goes to the card at
         * the game's own size; a battle with depth is composed from its layers, each put through the
         * filter first (depth_set_filter).
         * The port's text, menus and panels go over either afterwards, crisp */
        int look = picture_look();
        int soft = look == LOOK_SOFT;
        if (pm) {                                        /* the game in the middle, panels around it */
            uint32_t *mid = depth_pixels + (size_t)pm * (size_t)ds;
            game_base(pixels, w, h, mid, stride, ds, look);
            if (fieldfx_prepare(frame_lines, w, h)) fieldfx_draw(pixels, VDP_MAX_W, w, h, mid, stride, ds);
            if (soft) smooth_soften(mid, stride, w * ds, h * ds, ds);
            if (spritemod_fine()) spritemod_draw(frame_lines, w, h, mid, stride, ds);   /* a mod's finer sprites: their detail */
            if (hdtext_showing() && hdtext_has_text(frame_lines, w, h)) { hdtext_draw(frame_lines, w, h, mid, stride, ds); words = 1; }
            panels_draw(depth_pixels, stride, ds, pm, w, h);
            depth_shown = 1;
        } else {
            depth_set_filter(look == LOOK_SCALEX);       /* (a battle's layers through Scale2x, each on its own) */
            depth_shown = fpview_compose(frame_lines, pixels, w, h, depth_pixels, stride, ds)   /* first-person dungeons */
                       || depth_compose(frame_lines, w, h, depth_pixels, stride, ds);
            if (!depth_shown && fieldfx_prepare(frame_lines, w, h)) {   /* the field's living water */
                game_base(pixels, w, h, depth_pixels, stride, ds, look);
                fieldfx_draw(pixels, VDP_MAX_W, w, h, depth_pixels, stride, ds);
                depth_shown = 1;
            }
            if (depth_shown && soft) smooth_soften(depth_pixels, stride, w * ds, h * ds, ds);
            if (!depth_shown && look == LOOK_SCALEX && ds > 1) {        /* Scale2x: a plain frame too */
                game_picture(pixels, w, h, stride, ds, look);
                depth_shown = 1;
            }
            if (spritemod_fine()) {                      /* a mod's finer sprites: their detail, over the game's picture */
                if (!depth_shown) game_picture(pixels, w, h, stride, ds, look);
                spritemod_draw(frame_lines, w, h, depth_pixels, stride, ds);
                depth_shown = 1;
            }
            /* modern text (not over a battle's opening: the game's windows are out of the close-up) */
            if (hdtext_showing() && depth_intro() <= 0.4f && hdtext_has_text(frame_lines, w, h)) {
                if (!depth_shown) game_picture(pixels, w, h, stride, ds, look);
                hdtext_draw(frame_lines, w, h, depth_pixels, stride, ds);
                depth_shown = words = 1;
            }
            if (battleui_active()) {                     /* modern battle menus */
                if (!depth_shown) game_picture(pixels, w, h, stride, ds, look);
                battleui_draw(depth_pixels, stride, ds, w, h);
                depth_shown = 1;
            }
        }
        if (fieldmenu_active()) {                        /* the field menu, redrawn: over the whole picture */
            if (!depth_shown) game_picture(pixels, w, h, stride, ds, look);
            fieldmenu_draw(depth_pixels, stride, ds, fw, h);
            depth_shown = 1;
        }
        if (blend && !depth_shown && look == LOOK_SHARP) {   /* nothing else composed it: for the even draw below */
            game_picture(pixels, w, h, stride, ds, look);
            depth_shown = 1;
        }
        if (depth_shown) {
            if (fw * ds != depth_tex_w || h * ds != depth_tex_h) {
                if (depth_texture) SDL_DestroyTexture(depth_texture);
                depth_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                                  fw * ds, h * ds);
                SDL_SetTextureScaleMode(depth_texture, scale_mode());
                depth_on_card = NULL;
                depth_tex_w = fw * ds;
                depth_tex_h = h * ds;
            }
            detail_used = ds;
            if (ds != ds_was) was = NULL;
            perf_end(PERF_COMPOSE);
            perf_begin(PERF_UPLOAD);
            depth_send(fw * ds, h * ds);
            perf_end(PERF_UPLOAD);
        }
    }
    if (!depth_shown) perf_end(PERF_COMPOSE);
    if (!depth_shown) {
        if (w != tex_w || h != tex_h) {
            if (texture) SDL_DestroyTexture(texture);
            texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
            SDL_SetTextureScaleMode(texture, scale_mode());
            tex_w = w;
            tex_h = h;
        }
        perf_begin(PERF_UPLOAD);
        SDL_UpdateTexture(texture, NULL, pixels, VDP_MAX_W * 4);
        perf_end(PERF_UPLOAD);
    }
    SDL_Texture *shown = depth_shown ? depth_texture : texture;
    /* (the composed picture, drawn at a scale that is not whole: linear, for even pixels -- see `blend`) */
    SDL_SetTextureScaleMode(shown, depth_shown && frac && s * (float)fw < 1.5f * (float)depth_tex_w
                                   ? SDL_SCALEMODE_LINEAR : scale_mode());
    {                                                    /* pictures between this frame and the last (between.h) */
        static uint32_t plain[VDP_MAX_W * VDP_MAX_H];    /* the last one, where it was not composed */
        static int plain_ok;
        perf_begin(PERF_COMPOSE);
        if (!between || words) between_forget();
        else if (depth_shown) {
            int ds = depth_tex_w / fw;
            mid_frame(shown, depth_pixels + (size_t)pm * (size_t)ds, was ? was + (size_t)pm * (size_t)ds : NULL, depth_tex_w, ds, w, h);
        } else mid_frame(shown, pixels, plain_ok ? plain : NULL, VDP_MAX_W, 1, w, h);
        plain_ok = between && !words && !depth_shown;
        if (plain_ok) memcpy(plain, pixels, (size_t)h * VDP_MAX_W * 4);
        perf_end(PERF_COMPOSE);
    }
    if (rw_wanted && compose) {                          /* a rewind state was kept: its picture (the rewind menu) */
        if (depth_shown) rw_thumb_take(depth_pixels, depth_tex_w, depth_tex_h, depth_tex_w);
        else rw_thumb_take(pixels, w, h, VDP_MAX_W);
    }
    perf_begin(PERF_PRESENT);
    picture_draw(shown, ow, oh, mid_on ? mid_left(0) : 0.0f);
    test_shots();
    SDL_FlushRenderer(renderer);                         /* (the graphics card can begin) */
    perf_end(PERF_PRESENT);
    show_wait();
    perf_begin(PERF_PRESENT);
    {
        uint64_t t0 = mid_handed = SDL_GetTicksNS();
        SDL_RenderPresent(renderer);
        present_ns = SDL_GetTicksNS() - t0;
        if (mid_refresh && tick_at) mid_handing(present_ns);
    }
    perf_end(PERF_PRESENT);
    if (arena_card_alpha() <= 0.0f && !scene_hold && !enc_kind && !enc_grab && !map_open && !menu_is_open() && !test_record_path && !test_capture_path && !test_shot)
        look_shown = shown;                              /* (beat_look) */
    beat_follow();
}

/* store a changed setting and save psiv.ini */
static void write_settings(const char *path);
static void save_setting_str(const char *key, const char *v) {
    for (int i = 0; i < NSETTINGS; i++)
        if (!strcmp(settings[i].key, key)) snprintf(settings[i].value, sizeof settings[i].value, "%s", v);
    char path[1100];
    path_in_home(path, sizeof path, "psiv.ini");
    write_settings(path);
}
static void save_setting_int(const char *key, int v) {
    for (int i = 0; i < NSETTINGS; i++)
        if (!strcmp(settings[i].key, key)) snprintf(settings[i].value, sizeof settings[i].value, "%d", v);
    char path[1100];
    path_in_home(path, sizeof path, "psiv.ini");
    write_settings(path);
}

static void show_enhancements(void) {
    char title[128];
    snprintf(title, sizeof title, "Phantasy Star IV - battle depth: %s, fog: %s",
             depth_level_name(depth_get_level()), depth_fog_name(depth_get_fog()));
    SDL_SetWindowTitle(window, title);
    SDL_Log("%s", title);
}

static int classic_hotkey(void) {
    if (!classic_mode()) return 0;
    SDL_SetWindowTitle(window, "Phantasy Star IV - Classic mode: additions are off (Esc > Settings > Mode)");
    return 1;
}

static void cycle_battle_depth(void) {
    if (classic_hotkey()) return;
    int l = (depth_get_level() + 1) % DEPTH_LEVELS;
    depth_set_level(l);
    save_setting_int("enhance.battle_depth", l);
    show_enhancements();
}

static void cycle_battle_fog(void) {
    if (classic_hotkey()) return;
    int l = (depth_get_fog() + 1) % FOG_LEVELS;
    depth_set_fog(l);
    save_setting_int("enhance.battle_fog", l);
    show_enhancements();
}

/* ------------------------------------------------------------------ system menu (Esc) */
/* An overlay drawn over the paused game: resume, settings, quit. Settings
 * apply at once and are saved to psiv.ini. Text uses SDL's built-in 8x8
 * font for now. */
static int classic_mode(void) { return !strcmp(setting("enhance.mode"), "classic"); }

/* widescreen margin for the current settings: 16:9 is 400 pixels wide with
 * square pixels, 424 with the 4:3 TV pixel shape; 16:10 is 358, or 384; 21:9
 * (64:27, the ultrawide monitors' 2560 x 1080 and 3440 x 1440 near enough) is
 * 532, or 568 */
static int wide_margin(void) {
    if (classic_mode() || !setting_int("video.widescreen")) return 0;
    int tv = !strcmp(setting("video.aspect"), "4:3");
    if (!strcmp(setting("video.wide_shape"), "21:9")) return tv ? 124 : 106;
    if (wide_1610()) return tv ? 32 : 19;
    return tv ? 52 : 40;
}

/* the widest picture the window shows, in game pixels */
static int widest_picture(void) {
    int m = wide_margin();
    return 320 + 2 * (m && setting_int("video.widescreen") == 2 ? panels_margin() : m);
}

/* keep the window's height and give it the frame's shape */
static void fit_window(void) {
    if (!window || fills_screen()) return;
    int ww, wh;
    SDL_GetWindowSize(window, &ww, &wh);
    float fw = picture_width(widest_picture(), 224, 320);
    SDL_SetWindowSize(window, (int)lrintf((float)wh * fw / 224.0f), wh);
}

/* what the enhancement settings mean right now (Classic turns them all off) */
static void apply_cheats(void) {
    cheats_set(CHEAT_HP, !SDL_strcasecmp(setting("cheat.hp"), "on"));
    cheats_set(CHEAT_TP, !SDL_strcasecmp(setting("cheat.tp"), "on"));
    cheats_set(CHEAT_NO_BATTLES, !SDL_strcasecmp(setting("cheat.no_battles"), "on"));
    cheats_set(CHEAT_MONEY, !SDL_strcasecmp(setting("cheat.money"), "on"));
    cheats_set(CHEAT_EXP, setting_int("cheat.exp"));
    cheats_set(CHEAT_HALF_BATTLES, !SDL_strcasecmp(setting("cheat.half_battles"), "on"));
    cheats_set(CHEAT_MESETA, setting_int("cheat.meseta"));
    cheats_set(CHEAT_WEAK, !SDL_strcasecmp(setting("cheat.weak"), "on"));
}

static void translation_find(const char *dir, char *file, size_t fn, char *font, size_t tn);
static void translation_set(const char *file, const char *font);
static int mods_apply(void);
static void load_cjk_font(void);
static void apply_enhancements(void) {
    /* The Japanese cartridge: the modern text and menus draw its letters (with a Japanese font the system has; the
     * port's own words in Japanese, translate.c); the story's voices (English, by the English pages), translations (of
     * the English), the journal's notes and what draws beside the English title wait */
    int jp = psiv_cart == CART_JAPAN;
    /* An edition (cart.h): its own words, names and title. The additions made for the USA cartridge's script wait
     * there (the scenes' voices, the journal's notes, the IV beside the title); the modern text leaves its words as
     * it draws them (hdtext.c), and the modern menus name things as it does (uikit.c) */
    int ed = psiv_cart == CART_RT;
    int plain = classic_mode();
    static float fitted = 320.0f;
    int m = wide_margin();
    frame_wide_margin = m;
    float wide_now = picture_width(widest_picture(), 224, 320);
    if (wide_now != fitted) { fitted = wide_now; fit_window(); }
    panels_on = m > 0 && setting_int("video.widescreen") == 2 && (!jp || hdtext_has_cjk_font());
    frame_wide_field = !panels_on;
    depth_set_level(plain ? 0 : setting_int("enhance.battle_depth"));
    depth_set_fog(plain ? 0 : setting_int("enhance.battle_fog"));
    depth_set_fx(plain ? 0 : setting_int("enhance.battle_fx"));
    weather_set_sound(SDL_strcasecmp(setting("enhance.battle_weather_sound"), "off") != 0);
    weather_set_level(plain ? 0 : setting_int("enhance.battle_weather"));
    fieldfx_set_water(!plain && SDL_strcasecmp(setting("enhance.water"), "off") != 0);
    fieldfx_set_trees(!plain && SDL_strcasecmp(setting("enhance.trees"), "off") != 0);
    rewind_set_enabled(!arena_mode && SDL_strcasecmp(setting("enhance.rewind"), "off") != 0);   /* (off in the Boss Arena) */
    autosave_set_enabled(!plain && !jp && SDL_strcasecmp(setting("enhance.autosave"), "off") != 0);
    /* the modern sounds where there is one (yours in sfx/sfx.ini first, then the port's); the rest are the
     * game's own, on the chip or on Algol */
    sfx_set_mode(!plain && SDL_strcasecmp(setting("enhance.sfx_modern"), "off") != 0 ? SFX_CUSTOM : SFX_ORIGINAL);
    sfx_set_algol(!plain && !SDL_strcasecmp(setting("enhance.sfx"), "algol"));
    load_cjk_font();                                /* (the Japanese cartridge's letters: a Japanese font) */
    hdtext_set_enabled(!plain && (!jp || hdtext_has_cjk_font()) && SDL_strcasecmp(setting("enhance.text"), "original") != 0);
    hdtext_set_bold(!SDL_strcasecmp(setting("enhance.text"), "bold"));   /* (Text: Modern bold) */
    hdtext_set_pixel(!plain && !SDL_strcasecmp(setting("enhance.menu_font"), "game"),   /* (Menu font: the game's own) */
                     rom_ready && psiv_cart == CART_USA ? rom_buf : NULL, rom_size);
    hdtext_set_roll(SDL_strcasecmp(setting("enhance.text_roll"), "off") != 0);
    battleui_set_enabled(!plain && (!jp || hdtext_has_cjk_font()) && SDL_strcasecmp(setting("enhance.battle_ui"), "original") != 0);
    battleui_set_cards(SDL_strcasecmp(setting("enhance.battle_cards"), "portrait") == 0);
    fieldmenu_set_enabled(!plain && (!jp || hdtext_has_cjk_font()) && SDL_strcasecmp(setting("enhance.field_menu"), "original") != 0);
    fieldmenu_set_group_items(SDL_strcasecmp(setting("enhance.group_items"), "off") != 0);
    battleui_set_group_items(SDL_strcasecmp(setting("enhance.group_items"), "off") != 0);
    battleui_set_pan(SDL_strcasecmp(setting("enhance.battle_camera"), "off") != 0);
    depth_set_intro(!plain && SDL_strcasecmp(setting("enhance.battle_intro"), "off") != 0);
    menu_pauses = !SDL_strcasecmp(setting("enhance.menu_pause"), "on");
    depth_set_strike(!plain && SDL_strcasecmp(setting("enhance.battle_strike"), "off") != 0);
    depth_set_moves(!plain && SDL_strcasecmp(setting("enhance.battle_moves"), "on") == 0);
    depth_set_backdrops(!plain && SDL_strcasecmp(setting("enhance.battle_backdrops"), "off") != 0);
    depth_set_backdrops_3d(!plain && SDL_strcasecmp(setting("enhance.battle_backdrops_3d"), "on") == 0);
    depth_set_soft_shadows(!plain && SDL_strcasecmp(setting("enhance.battle_shadows"), "soft") == 0);
    battlevox_set_enabled(!plain && SDL_strcasecmp(setting("enhance.voices"), "off") != 0);
    scenevox_set_auto(!SDL_strcasecmp(setting("enhance.auto_text"), "on"));
    journal_notes = !plain && !jp && !ed && SDL_strcasecmp(setting("enhance.journal_notes"), "off") != 0;
    scenevox_set_enabled(!plain && !jp && !ed && SDL_strcasecmp(setting("enhance.scene_voices"), "off") != 0);
    {   /* the music's chip: the original, Algol (the chip remastered), or Proto Algol (the first) */
        const char *mus = setting("enhance.music");
        int algol = !SDL_strcasecmp(mus, "algol") || !SDL_strcasecmp(mus, "algol2"), proto = !SDL_strcasecmp(mus, "proto");
        algol_set_version(algol ? 2 : 1);
        algol_set_enabled(!plain && (algol || proto));
    }
    /* first-person dungeons are paused (PsiLok, 2026-11-05: not yet a good way
     * to play): no setting, no menu entry; PSIV_FIRST_PERSON=1 brings the
     * view back for development */
    fpview_set_enabled(!plain && SDL_getenv("PSIV_FIRST_PERSON") && *SDL_getenv("PSIV_FIRST_PERSON") == '1');
    mods_apply();
    walkto_set_enabled(!plain && SDL_strcasecmp(setting("enhance.click_walk"), "off") != 0);
    walkto_set_diagonal(!plain && SDL_strcasecmp(setting("enhance.diagonal"), "off") != 0);
    {   /* the world map: off (where the party goes is noted all the same), what was explored, or all of it */
        const char *wm = setting("enhance.world_map");
        worldmap_set_mode(plain || arena_mode ? -1 : !SDL_strcasecmp(wm, "explored") ? 1 : !SDL_strcasecmp(wm, "all") ? 2 : 0);
    }
    titleart_set(!plain && !jp && !ed);    /* the port's IV and RECOMP beside the title's logo */
    savepages_set(plain || jp ? 1 : SAVEPAGES_MAX, page_go);   /* twelve save slots, in pages of three */
    savepages_on_save(page_saved);
    {   /* macros that follow the party (macros.h) */
        char mf[1200];
        macros_file_path(mf, sizeof mf);
        macros_set_file(mf);
        macros_set_keep(!plain && SDL_strcasecmp(setting("enhance.macro_keep"), "off") != 0);
    }
    /* your own music files (music.h), from the music folder */
    {
        char dir[1100];
        path_in_home(dir, sizeof dir, "music");
        music_set_folder(!plain && SDL_strcasecmp(setting("enhance.custom_music"), "off") ? dir : NULL);
    }
    /* the instrument bank (paused 2026-11-06: no setting; PSIV_MUSIC_BANK=ROM
     * brings it back for development): decoded from that ROM when it changes */
    static char bank_now[1100];
    const char *bank = SDL_getenv("PSIV_MUSIC_BANK") ? SDL_getenv("PSIV_MUSIC_BANK") : "";
    if (strcmp(bank, bank_now)) {
        char path[1100];
        if (!*bank || bank[0] == '/' || bank[0] == '\\' || bank[1] == ':') snprintf(path, sizeof path, "%s", bank);
        else path_in_home(path, sizeof path, bank);
        if (algol_set_bank(path)) SDL_Log("instruments: %s, from %s", algol_bank_name(), path);
        else if (*bank) SDL_Log("instruments: %s is not a game the port knows; Algol's own", path);
        snprintf(bank_now, sizeof bank_now, "%s", bank);
    }
}

static void apply_video(void) {
    ui_set_image_look(picture_look());                   /* the portraits the port draws itself, the same way */
    if (texture) SDL_SetTextureScaleMode(texture, scale_mode());
    if (depth_texture) SDL_SetTextureScaleMode(depth_texture, scale_mode());
    SDL_SetWindowFullscreen(window, setting_int("video.fullscreen") != 0);
}

static void apply_audio(void) {
    if (audio) SDL_SetAudioStreamGain(audio, (float)setting_int("audio.volume") / 100.0f);
    mixbus_set_levels((float)setting_int("audio.music") / 100.0f, (float)setting_int("audio.effects") / 100.0f,
                      (float)setting_int("audio.voices") / 100.0f);
}

static int rumble_setting(void) {
    const char *v = setting("pad.rumble");
    for (int i = 0; i < RUMBLE_LEVELS; i++)
        if (!SDL_strcasecmp(v, rumble_level_name(i))) return i;
    return *v >= '0' && *v <= '3' ? *v - '0' : 2;
}

/* the on-screen buttons (touch.h): their size, how strongly they're drawn, where they stand */
static void apply_touch(void) {
    touch_set_look(setting_int("touch.size"), setting_int("touch.opacity"));
    touch_set_layout(setting("touch.layout"));
}
static void touch_arrange(void) { touch_edit(1); }    /* Settings > Controls > Arrange buttons: drag them (touch.h) */
static const char *touch_arrange_shown(void) { return setting("touch.layout")[0] ? "Your own" : "Standard"; }
static void save_setting_str(const char *key, const char *v);
static void touch_arrange_end(void) {                 /* Done, Esc, Back: kept */
    char s[80];
    touch_layout_get(s, sizeof s);
    save_setting_str("touch.layout", s);
    touch_edit(0);
}

static void apply_transitions(void);              /* (Menu transitions: their scenes made, if not yet) */
static void apply_rumble(void) {                  /* changed in the menu: a taste of the new level */
    rumble_set_level(rumble_setting());
    rumble_test();
}

/* The settings, on five pages. Each says what it does under the list, so the
 * labels can stay short. */
typedef struct {
    const char *label;
    const char *key;                  /* the setting left / right changes */
    const char *values[4];            /* its values, and how they're shown */
    const char *names[4];
    int lo, hi, step;                 /* a number instead of a list */
    int enhancement;                  /* off (greyed) in Classic mode */
    const char *help;                 /* what it does */
    void (*apply)(void);
    void (*action)(void);             /* a row that does something when chosen (no setting) */
    const char *(*shown)(void);       /* ... and what it shows as its value */
} MenuItem;

static const MenuItem GAME_ITEMS[] = {
    {"Mode", "enhance.mode", {"enhanced", "classic"}, {"Enhanced", "Classic"}, 0, 0, 0, 0,
     "Classic turns every addition off: the original game, unchanged.", apply_enhancements},
    {"Text", "enhance.text", {"modern", "bold", "original"}, {"Modern", "Modern bold", "Original"}, 0, 0, 0, 1,
     "Dialogue and the game's windows in a modern font at full resolution, the same in bold, or the game's own "
     "pixel font.",
     apply_enhancements},
    {"Menu font", "enhance.menu_font", {"modern", "game"}, {"Modern", "The game's own"}, 0, 0, 0, 1,
     "The port's own menus -- this one, the battle and field menus, the party bar -- in the modern font, or in the "
     "game's own letters, read from your ROM.",
     apply_enhancements},
    {"Text roll-in", "enhance.text_roll", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,   /* (GitHub issue 29) */
     "Modern text: the dialogue's letters rise into place and fade in as they are typed. Off: they simply appear.",
     apply_enhancements},
    {"Menu", "enhance.field_menu", {"modern", "original"}, {"Modern", "Original"}, 0, 0, 0, 1,
     "The field menu on the whole screen (the main menu and equipment so far), or the game's own windows.",
     apply_enhancements},
    {"Group items", "enhance.group_items", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "In the modern menus (camp and battle), one row for each kind of item, with how many you carry. The pack "
     "itself is the game's: 40 items, one a slot.", apply_enhancements},
    {"Macros", "enhance.macro_keep", {"on", "off"}, {"Follow the party", "The game's way"}, 0, 0, 0, 1,
     "Whoever comes back to the party gets their old turn in each macro again, and ready-made macros are made anew for "
     "the new party. The game's way: a plain Attack at the end of every macro.", apply_enhancements},
    {"Auto save", "enhance.autosave", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "Saves for you as you go, each time you come to a new place: a save of its own, for the launcher's Continue "
     "and Load game. Your own saves are never touched.", apply_enhancements},
    {"Save in dungeons", "enhance.save_dungeons", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 1,
     "The game's own Save works underground too, but for a few places. Save with care: the game forbids this so a "
     "worn-out party isn't left with no way out.", NULL},
    {"Rewind", "enhance.rewind", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 0,
     "Backspace or the left shoulder goes back about ten seconds: a fade to white and back. Held, it opens a menu "
     "of how far back to go, with a picture of each moment.",
     apply_enhancements},
    {"This menu", "enhance.menu_pause", {"off", "on"}, {"Music plays on", "Pauses the game"}, 0, 0, 0, 0,
     "With this menu up the game goes on under it, its music with it; nothing you press reaches it. Or the game "
     "and its sound stop. The Boss Arena and Wave Mode always stop: their fights are timed.", apply_enhancements},
    {"Journal notes", "enhance.journal_notes", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "A note in the corner when the story moves on. The Journal, in this menu, says what to do next.",
     apply_enhancements},
    {"World map", "enhance.world_map", {"off", "explored", "all"}, {"Off", "Explored", "Everything"}, 0, 0, 0, 1,
     "A map of Motavia, Dezolis and Rykros as you walk them: a small one in the corner, the whole map on M, "
     "R3 or a tap on the small one. Explored shows only where you have been. Click a place and the party walks there.",
     apply_enhancements},
};
static MenuItem DISPLAY_ITEMS[] = {
#if !MOBILE   /* (a phone or a handheld is always the whole screen: PsiLok, 2026-12-05, "remove fullscreen setting from the
               * android version. its unnecessary") */
    {"Fullscreen", "video.fullscreen", {"0", "1"}, {"Off", "On"}, 0, 0, 0, 0,
     "Fill the screen. F11 switches it too.", apply_video},
#endif
    {"Widescreen", "video.widescreen", {"0", "1", "2"}, {"Off", "Natural", "Side panels"}, 0, 0, 0, 1,
     "Natural: more of the world on either side. Side panels: the party's cards in the margins while "
     "exploring. Battles are wide either way.", apply_enhancements},
    {"Wide shape", "video.wide_shape", {"16:9", "16:10", "21:9"}, {"16:9", "16:10", "21:9"}, 0, 0, 0, 1,
     "16:9 fits most screens. 16:10 fills a Steam Deck and many other handhelds and laptops. 21:9 is for an "
     "ultrawide monitor: still more of the world on either side, and wider battles.", apply_enhancements},
    {"Pixel shape", "video.aspect", {"square", "4:3"}, {"Square", "4:3 TV"}, 0, 0, 0, 0,
     "4:3 TV: the slightly narrow pixels the console showed on a television.", apply_enhancements},
    {"Smoothing", "video.filter", {"nearest", "linear", "scale2x"}, {"Off", "Soft", "Scale2x"}, 0, 0, 0, 0,
     "Off keeps every pixel sharp. Soft blends them where the picture is scaled. Scale2x smooths the "
     "whole picture, its edges, curves and outlines, and stays crisp, with no blur.", apply_video},
    {"V-Sync", "video.vsync", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 0,
     "On: each picture waits for the display, so it never tears. Off: the game keeps its own time.", NULL},
    /* (an experiment, 2026-12-30: pictures between the game's own, on a display faster than it -- between.h) */
    {"Map motion", "video.between", {"off", "on"}, {"Original", "Smooth"}, 0, 0, 0, 1,
     "Smooth: on a display faster than 60 Hz the map glides on between the game's own pictures as the party walks. "
     "An experiment.", NULL},
    {"Water", "enhance.water", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "The sea, rivers and pools come alive as you walk: ripples, moving light, glints and foam on the shore.",
     apply_enhancements},
    {"Trees", "enhance.trees", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "Trees sway in the breeze, more at their tops, with light flickering through the leaves.",
     apply_enhancements},
    /* (2026-12-04, PsiLok: "make navigating the menus more dramatic") */
    {"Menu transitions", "enhance.menu_transitions", {"plain", "dramatic"}, {"Plain", "Dramatic"}, 0, 0, 0, 1,
     "Dramatic: the launcher opens on a montage of the story, and a save you start dives down its planet's map to "
     "where it was made. Any button skips them.",
     apply_transitions},
    /* (an experiment, 2026-12-20, PsiLok: "fading particles flying in a direction") */
    {"Menu particles", "ui.particles", {"off", "motes", "streaks", "embers"}, {"Off", "Motes", "Streaks", "Embers"}, 0, 0, 0, 0,
     "Lights flying across the sky behind the launcher's menus: drifting motes, shooting streaks or rising embers. "
     "An experiment.", NULL},
    {"Menu highlight", "ui.highlight", {"bar", "glow"}, {"Gold bar", "Glowing box"}, 0, 0, 0, 0,
     "The launcher's highlighted choice: the gold bar, or a framed box with glowing words, lights running round it "
     "and sparks flying off. An experiment: the main menu only so far.", NULL},
    /* (Integer scaling taken out of the menu, 2026-11-19, PsiLok: "seems to be doing nothing" -- the window is
     * already sized in whole steps; video.integer_scaling stays in psiv.ini, as it was. Since 12-04 it applies in a
     * window only: fullscreen fills the screen, GitHub issue 20) */
};
/* Scene voices switched: on, with a pack installed, someone has a word to say */
static void apply_scene_voices(void) {
    apply_enhancements();
    if (SDL_strcasecmp(setting("enhance.scene_voices"), "off") && scenevox_pages() > 0) voice_quip();
}

static const MenuItem SOUND_ITEMS[] = {
    {"Volume", "audio.volume", {0}, {0}, 0, 200, 10, 0,
     "Everything together: the music, the sound effects and the voices.", apply_audio},
    {"Music volume", "audio.music", {0}, {0}, 0, 100, 5, 0,
     "The music on its own: the game's songs, on either chip, or your own files.", apply_audio},
    {"Effects volume", "audio.effects", {0}, {0}, 0, 100, 5, 0,
     "The sound effects on their own: the game's, the port's or yours, and the rain and thunder in battles.",
     apply_audio},
    {"Voice volume", "audio.voices", {0}, {0}, 0, 100, 5, 1,
     "The voices on their own: the party in battle, and the voiced scenes.", apply_audio},
    {"Music", "enhance.music", {"original", "algol", "proto"}, {"Original chip", "Algol", "Proto Algol"}, 0, 0, 0, 1,
     "Algol: the chip remastered, the game's own instruments and drums, clean and in stereo. Proto Algol: "
     "the first Algol, the same songs on new instruments of its own.",
     apply_enhancements},
    {"Battle voices", "enhance.voices", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "The party shout as they attack, grunt when hit, draw breath as they cast, once the voice pack is "
     "added (Mods > Audio). Your own go in the voices folder.",
     apply_enhancements},
    {"Scene voices", "enhance.scene_voices", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "The story scenes spoken aloud, once the voice pack is added (Mods > Audio). Off: the scenes are read, as ever.",
     apply_scene_voices},
    {"Music pack", "enhance.custom_music", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "A music pack (Mods > Audio adds one), or audio files of your own, in the music folder: they play in place of "
     "the game's songs.",
     apply_enhancements},
    {"Sound effects", "enhance.sfx", {"original", "algol"}, {"Original", "Algol"},
     0, 0, 0, 1, "What plays the game's own sound effects. Original: the chip. Algol: the chip remastered: clean, in "
     "stereo, with room around them.",
     apply_enhancements},
    {"Modern sounds", "enhance.sfx_modern", {"on", "off"}, {"On", "Off"},
     0, 0, 0, 1, "Use modern sounds that are available: a new sound in place of the game's, for the effects that "
     "have one (and your own, from the sfx folder). The rest play as chosen above.",
     apply_enhancements},
};
static const MenuItem BATTLE_ITEMS[] = {
    {"Menus", "enhance.battle_ui", {"modern", "original"}, {"Modern", "Original"}, 0, 0, 0, 1,
     "Full names, descriptions and a party bar with portraits, or the game's own windows.", apply_enhancements},
    {"Party cards", "enhance.battle_cards", {"blue", "portrait"}, {"Blue", "Portrait"}, 0, 0, 0, 1,
     "The party's cards in the modern battle menus. Blue: like the other windows. Portrait: each in the color behind "
     "their portrait, the picture fading into it.", apply_enhancements},
    {"Depth", "enhance.battle_depth", {"0", "1", "2"}, {"Off", "Subtle", "Strong"}, 0, 0, 0, 1,
     "Battles drawn as layers at different depths under a gently moving camera. F9 switches it too.",
     apply_enhancements},
    {"Fog", "enhance.battle_fog", {"0", "1", "2"}, {"Off", "Light", "Heavy"}, 0, 0, 0, 1,
     "Drifting mist between the enemies and the party. F8 switches it too.", apply_enhancements},
    {"Camera", "enhance.battle_camera", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "When an enemy attacks someone, the view turns to face them: the party slides along instead of overlapping. "
     "Off: the one in the action steps forward and the rest step back.",
     apply_enhancements},
    {"Opening", "enhance.battle_intro", {"on", "off"}, {"Close-up", "Plain"}, 0, 0, 0, 1,
     "A battle opens on a close-up of the enemies, in a flash, then the view draws back to the party.",
     apply_enhancements},
    {"Encounter", "enhance.battle_transition", {"original", "shatter", "slash", "swirl"}, {"Original", "Shatter", "Slash", "Swirl"}, 0, 0, 0, 1,
     "An experiment: how the field gives way to a random battle. The game's own white bars, or the picture breaking "
     "like glass, cut apart by three slashes, or winding into its middle.",
     apply_enhancements},
    {"Strike zoom", "enhance.battle_strike", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "An experiment: when one of the party goes up to an enemy to strike it, the view cuts in close on them, and back.",
     apply_enhancements},
    {"Party moves", "enhance.battle_moves", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 1,
     "Whoever goes up to an enemy to strike is seen going there and coming back, each in their own way, and everyone "
     "standing breathes. Turns take no longer. Needs the Modern menus.",
     apply_enhancements},
    {"Shadows", "enhance.battle_shadows", {"original", "soft"}, {"Original", "Soft"}, 0, 0, 0, 1,
     "The shadows under enemies and whoever goes up to strike them. Original: solid black, as the game draws them. "
     "Soft: see-through, with a soft edge.",
     apply_enhancements},
    {"Backdrops", "enhance.battle_backdrops", {"on", "off"}, {"New", "Original"}, 0, 0, 0, 1,
     "New backdrops, moving and drawn to every edge of the view, for a few special battles -- the ones at sea, for "
     "one. The game's own everywhere else.",
     apply_enhancements},
    {"3D backdrops", "enhance.battle_backdrops_3d", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 1,
     "Places rebuilt in 3D, in the game's own size of pixel. Near and far parts move apart with the view; a shiny "
     "floor mirrors who stands on it. So far: the Bio-Plant and rooms like it, Dezolis and Rykros.",
     apply_enhancements},
    {"Weather", "enhance.battle_weather", {"0", "1", "2"}, {"Off", "Light", "Heavy"}, 0, 0, 0, 1,
     "Rain and storms on Motavia, snow on Dezolis, mist clouds on Rykros, debris in space. Heavy: more of it.",
     apply_enhancements},
    {"Effects", "enhance.battle_fx", {"0", "1", "2"}, {"Off", "Subtle", "Full"}, 0, 0, 0, 1,
     "Attacks and techniques light the scene: sparks, flashes, embers and lens flares.", apply_enhancements},
};
static const MenuItem CONTROL_ITEMS[] = {
    {"Diagonal walking", "enhance.diagonal", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "Hold two directions to walk diagonally, a step at a time. Doors, exits and people are still met "
     "straight on.", apply_enhancements},
    {"Click to walk", "enhance.click_walk", {"on", "off"}, {"On", "Off"}, 0, 0, 0, 1,
     "Click or tap the field to walk there, or a person or a chest to talk or open it. Battle menus take "
     "clicks too.", apply_enhancements},
    {"Rumble", "pad.rumble", {"off", "light", "normal", "strong"}, {"Off", "Light", "Normal", "Strong"}, 0, 0, 0, 0,
     "Blows landing, critical hits, enemies destroyed and the field's big moments, on a gamepad or a "
     "phone's motor.", apply_rumble},
    {"Touch buttons: size", "touch.size", {0}, {0}, 60, 160, 10, 0,
     "How large the on-screen buttons are, on a touch screen. 100% is the usual size.", apply_touch},
    {"Touch buttons: opacity", "touch.opacity", {0}, {0}, 0, 250, 25, 0,
     "How strongly the on-screen buttons are drawn over the game. 100% is the usual; at 0% they can't be seen "
     "and still work.", apply_touch},
    {"Touch buttons: arrange", NULL, {0}, {0}, 0, 0, 0, 0,
     "Drag the d-pad, A B C, Start and the menu button to where your thumbs want them. Reset puts them back.",
     NULL, touch_arrange, touch_arrange_shown},
};

static void apply_cheats(void);
static const MenuItem CHEAT_ITEMS[] = {
    {"Infinite HP", "cheat.hp", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 0,
     "Everyone's HP stays full. (One blow bigger than all of someone's HP still fells them.)", apply_cheats},
    {"Infinite TP", "cheat.tp", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 0,
     "Everyone's TP stays full: techniques as often as you like.", apply_cheats},
    {"No random battles", "cheat.no_battles", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 0,
     "Walk anywhere without random battles. The story's own battles and bosses still happen.", apply_cheats},
    {"Half the random battles", "cheat.half_battles", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 0,   /* (GitHub issue 23) */
     "Random battles come half as often. The story's own battles and bosses still happen.", apply_cheats},
    {"Max meseta", "cheat.money", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 0,
     "Your meseta stays at 999,999: buy anything.", apply_cheats},
    {"Experience", "cheat.exp", {"1", "2", "4"}, {"Normal", "Double", "Quadruple"}, 0, 0, 0, 0,
     "More experience from every battle won.", apply_cheats},
    {"Meseta from battles", "cheat.meseta", {"1", "2", "4"}, {"Normal", "Double", "Quadruple"}, 0, 0, 0, 0,
     "More meseta from every battle won.", apply_cheats},
    {"Enemies at 1 HP", "cheat.weak", {"off", "on"}, {"Off", "On"}, 0, 0, 0, 0,
     "Every enemy falls to a single blow, bosses too.", apply_cheats},
};

/* a page has settings, or (items NULL) shows something else: draw fills it */
typedef struct { const char *name, *about; const MenuItem *items; int n; void (*draw)(float W, float H); } MenuPage;
#define PAGE(name, about, items) {name, about, items, (int)(sizeof items / sizeof items[0]), NULL}
static void draw_buttons_page(float W, float H);
static const MenuPage PAGES[] = {
    PAGE("Game", "Classic or Enhanced, and the text.", GAME_ITEMS),
    PAGE("Display", "Fullscreen, widescreen, and how the pixels are drawn.", DISPLAY_ITEMS),
    PAGE("Sound", "How loud the music, the sound effects and the voices are, and what plays them.", SOUND_ITEMS),
    PAGE("Battles", "The battle menus, and what's drawn over battles.", BATTLE_ITEMS),
    PAGE("Controls", "Walking, clicks and taps, rumble, and the on-screen buttons.", CONTROL_ITEMS),
    PAGE("Cheats", "Make the game easier. All off unless you turn them on.", CHEAT_ITEMS),
    {"Buttons", "What each button and key does, and yours to change.", NULL, 0, draw_buttons_page},
};
#define N_PAGES (int)(sizeof PAGES / sizeof PAGES[0])
#ifdef PSIV_HAVE_CRT_GDV_MINI
/* The CRT option is added only after shader and render-state creation succeeds. */
static void display_items_enable_crt_gdv_mini(void) {
    for (int i = 0; i < (int)(sizeof DISPLAY_ITEMS / sizeof DISPLAY_ITEMS[0]); i++) {
        if (!strcmp(DISPLAY_ITEMS[i].key, "video.filter")) {
            DISPLAY_ITEMS[i].values[3] = "crt-gdv-mini";
            DISPLAY_ITEMS[i].names[3] = "CRT-GDV-Mini";
            DISPLAY_ITEMS[i].help =
                "CRT-GDV-Mini adds scanlines, a phosphor mask and CRT-style horizontal blending. The port's menus stay sharp.";
            return;
        }
    }
}
#endif
#define MAX_ROWS 9                    /* rows a page shows at the usual spacing: the panel keeps its size */
#define TIGHT_ROWS 10                 /* a page of this many fits too, its rows a little closer */
#define SETTINGS_H 213.0f             /* the panel: the top, nine rows of 15, the help, the hints */
#define SETTINGS_W_MIN 330.0f         /* ... this wide at the least (the pages down its left, the rows beside them), */
#define SETTINGS_W_MAX 400.0f         /* ... or up to this where the window is wide */
#define SETTINGS_TOP 30.5f            /* the first row (the pages' list beside the rows: PsiLok, 2026-12-04) */
static float set_x0 = 10.0f;          /* where a page's own drawing starts (right of the pages' list) */
static int set_back;                  /* the keys on Back, under the pages' list (PsiLok, 2026-12-04: "Move the back button
                                       * under the buttons in a unique color") */
static const char *const MAIN_LABELS[] = {"Resume", "Go back 10 seconds", "Journal", "Settings", "Return to menu",
                                          "Quit game"};
enum { M_RESUME, M_REWIND, M_JOURNAL, M_SETTINGS, M_MENU, M_QUIT, N_MAIN };
static int quit_to_menu;                  /* the question is Return to menu's, not Quit's */
static int to_launcher;                   /* ... answered Yes: the launcher, between this frame and the next */
/* (in the Boss Arena, the Journal's place has the list of bosses: there's no story to follow) */
static const char *const *main_labels(void) {
    static const char *labels[N_MAIN];
    for (int i = 0; i < N_MAIN; i++) labels[i] = MAIN_LABELS[i];
    if (arena_mode) labels[M_JOURNAL] = "Bonus", labels[M_REWIND] = "Go back: off in the Arena";
    return labels;
}
static const char *const CLASSIC_NOTE = "Off in Classic mode. Set Mode to Enhanced, on the Game page, to use it.";
static const char *const EDITION_NOTE = "Off while an edition plays: it goes with the USA script's words and names, "
                                        "and theirs are their own. Switch it off in Mods > Translations to use this.";
/* what Text does in an edition: its words are its own pictures of them, which the modern text leaves be */
static const char *const EDITION_TEXT = "In their game: the party's finer portraits in dialogue. Their words stay as "
                                        "their game draws them, in its own letters.";

enum { MENU_CLOSED, MENU_MAIN, MENU_SETTINGS, MENU_QUIT, MENU_LAUNCHER, MENU_JOURNAL, MENU_LOAD, MENU_ARENA,
       MENU_ARENA_PREP, MENU_ARENA_TPL, MENU_WAVE, MENU_WAVE_SETUP, MENU_WAVE_RESULT, MENU_BONUS, MENU_JUKEBOX,
       MENU_REWIND, MENU_MODS, MENU_MODS_LIST, MENU_START, MENU_FILM, MENU_SCENE, MENU_WELCOME, MENU_MACROS };
static int scene_skip;                /* a Menu transition's scene (MENU_SCENE): a press cuts it to its flash */
static float scene_credit;            /* the launcher's opening: its credit's strength now, 0..1 (menu_layout draws it) */
static int scene_credit_named;        /* ... the opening shows the name itself (mwlogo.c): the lines go round it (2: on red,
                                       * white; 3: on sand, dark); 0: a plain line too */
static int scene_through;             /* the opening on its way into the menu, the launcher seen through the M: 1 its sky, logo
                                       * and mark, 2 its words too */
static int menu_screen, menu_sel;     /* in Settings, -1 = the page bar */
static int in_launcher;               /* the launcher is up: the game hasn't started */
static int launcher_go;               /* its Start game was chosen */
static const char *const LAUNCHER_LABELS[] = {"Continue", "Load game", "Start game", "Bonus", "Mods", "Settings", "Quit"};
/* the panel's rows, Continue to Quit; then the two switches under the logo (PsiLok, 2026-12-04: "a toggle switch for
 * USA/JAPAN under the Phantasy Star IV logo, followed by Mode toggle"): the cartridge (with both), the mode */
enum { L_CONTINUE, L_LOAD, L_START, L_ARENA, L_MODS, L_SETTINGS, L_QUIT, L_CART, L_MODE, N_LAUNCHER };
static int film_there(void);
static void film_press(void);
static int film_skip;                 /* the film: 1 it said how to skip, 2 skipped */
static uint64_t film_asked;           /* ... when (SDL_GetTicks) */
static int film_attract;              /* ... played by itself, the launcher left idle: any press ends it, back to the launcher */
static uint64_t input_at;             /* the last key, button, click, tap or mouse move (SDL_GetTicks): the launcher's idle */
static SDL_FRect film_dst;            /* where its picture is in the window (its bands above and below inside) */
static double film_now;               /* how far into it, seconds */
static int start_film;                /* Start game's choice: 0 the original title, 1 the opening film */
static int launch_new;                /* ... the film was chosen: a new game, its title passed unseen */
static int launch_has_continue(void);
static int launch_first(void) { return launch_has_continue() ? L_CONTINUE : L_START; }   /* Continue, Load game: only with a save */
static int launch_rows(void) { return L_QUIT + 1 - launch_first(); }
static int rom_both(void);
/* Up / Down: the rows, then the switches, round again */
static int launch_step(int sel, int dir) {
    int order[N_LAUNCHER], n = 0, at = 0;
    for (int i = launch_first(); i <= L_QUIT; i++) order[n++] = i;
    if (rom_both()) order[n++] = L_CART;
    order[n++] = L_MODE;
    for (int k = 0; k < n; k++) if (order[k] == sel) at = k;
    return order[(at + dir + n) % n];
}
/* Load game: the saves, a page of three at a time (the cartridge's three slots; Enhanced has four
 * pages), each with what it holds -- any of them can be played on, as Continue plays on the last.
 * menu_sel is the slot in the page; Left / Right (the shoulders, Tab, the tabs) turn the page, and
 * Up / Down go on past a page's ends. */
static int load_page;
static int load_pages(void) { return classic_mode() ? 1 : SAVEPAGES_MAX; }
/* (the auto save, if there is one, has a tab of its own after the pages: one card) */
static int load_tabs(void) { return load_pages() + (auto_ok && !classic_mode() ? 1 : 0); }
static int load_on_auto(void) { return load_page == load_pages(); }
static const uint8_t *load_cartridge(void) { return load_on_auto() ? auto_page : save_pages[load_page]; }
/* its two sounds, the game's own from the ROM (launcher_sfx, below): $F3 as the panel opens and
 * $CC, the healing techniques' sound, as a save is chosen (PsiLok's choice of them) */
#define LOAD_OPEN_SFX 0xF3
#define LOAD_PICK_SFX 0xCC
static void launcher_sfx(int id, int ms);
static int launcher_music;                 /* (defined with the launcher's music: its driver is running) */
/* The Jukebox (Bonus Modes): the game's 52 songs, $81-$B4, by the names the disassembly gives them.
 * One chosen plays in the launcher in place of its own song (launcher_music_run), by the game's own
 * driver -- or your own file for it from the music folder, as in the game (music.h). */
#define JUKEBOX_FIRST 0x81
static const char *const JUKEBOX_TITLES[] = {
    "Tonoe De Pon", "Inn", "Motavia Village", "Motavia Town", "Organic Beat", "Dezolis Town I", "Now on Sale",
    "Behind the Circuit", "Machine Center", "In the Cave", "Winners", "Field Motavia", "Land Master",
    "Requiem for Lutz", "Meet Them Head-On", "Ryucross Field", "Dungeon Arrange I", "Fal", "Temple Ngangbius",
    "Thray", "Defeat at a Blow", "Cybernetic Carnival", "Terrible Sight", "Edge of Darkness", "Dezolis Field I",
    "Tower", "Take Off! Landale", "Dezolis Town II", "Dezolis Field II", "A Happy Settlement", "Suspicion",
    "The King of Terrors", "The Age of Fables", "Abyss", "Enemy Appearance", "Her Last Breath", "Pain",
    "Jijy no Rag", "Dungeon Arrange II (2)", "The Black Blood", "Red Alert", "Laughter", "Mystery",
    "End of the Millennium", "Explosion", "Staff Roll", "The Promising Future I", "Pao Pao",
    "Dungeon Arrange II", "The Promising Future II", "Dezolis de Don", "Ooze"};
#define JUKEBOX_N (int)(sizeof JUKEBOX_TITLES / sizeof JUKEBOX_TITLES[0])
#define JUKEBOX_ROWS 8
static int jukebox_song;                   /* the song ID playing in the launcher by the Jukebox; 0: its own */
static const char *setting(const char *key);
/* the launcher's own song: Her Last Breath unless the Jukebox chose another (audio.launcher_song) */
static int launcher_song(void) {
    int id = (int)strtol(setting("audio.launcher_song"), NULL, 16);
    return id >= JUKEBOX_FIRST && id < JUKEBOX_FIRST + JUKEBOX_N ? id : 0xA4;
}
static int jukebox_top;                    /* the list's first row shown */
/* what plays it, for the Jukebox only (Settings are put back when it stops): the YM2612 and PSG as
 * the Mega Drive had them, Algol (the chip remastered), Proto Algol (the first), or your music pack -- the music folder's
 * files, the chip under any song without one */
enum { JB_CHIP, JB_ALGOL, JB_PROTO, JB_PACK, JB_N };
static const char *const JUKEBOX_SOURCES[JB_N] = {"Chip", "Algol", "Proto Algol", "Music pack"};
static int jukebox_src = -1;               /* -1: not chosen yet (from Settings, the first time) */
static uint8_t jukebox_file[64];           /* the song has a file in the music folder */
static int jukebox_files;                  /* how many */
static char jukebox_pack_name[256], jukebox_pack_author[256];  /* music.ini's pack metadata */
static uint64_t jukebox_marquee_started;          /* the current Music pack label's animation */
static int jukebox_applied = -1;           /* the source the sound is set to now (-1: Settings) */
static void load_enter(void) {
    if (rom_ready) {                                 /* the party's faces, from the ROM: it has to be in the
                                                      * machine (the music's driver put it there, if it runs) */
        if (!launcher_music) bus_init(rom_buf, rom_size);
        ui_portraits_init();
    }
    launcher_sfx(LOAD_OPEN_SFX, 350);
    load_page = cont.ok && cont.page == AUTO_PAGE && load_tabs() > load_pages() ? load_pages()
              : cont.ok && cont.page < load_pages() ? cont.page : 0;
    menu_sel = cont.ok ? cont.slot : 0;              /* on the save Continue would take */
    menu_screen = MENU_LOAD;
}
static void load_turn(int dir) {
    load_page = (load_page + dir + load_tabs()) % load_tabs();
    if (load_on_auto()) menu_sel = 0;                /* its one card */
}
/* the slot under the cursor is played on, if it holds a save: as Continue, with this one */
static void load_pick(void) {
    if (menu_sel < 0 || menu_sel > 2 || !savepages_saved(load_cartridge(), menu_sel)) return;
    const uint8_t *d = &load_cartridge()[0x100 + menu_sel * 0xA00];
    cont.ok = 1;
    cont.page = load_on_auto() ? AUTO_PAGE : load_page;
    cont.slot = menu_sel;
    cont.level = d[0x409];
    cont.meseta = (uint32_t)d[0x338] << 24 | (uint32_t)d[0x339] << 16 | (uint32_t)d[0x33A] << 8 | d[0x33B];
    menu_screen = MENU_LAUNCHER;                     /* (the launcher fades out as it does for Continue) */
    menu_sel = L_LOAD;
    launcher_go = 2;
    launcher_sfx(LOAD_PICK_SFX, 1200);               /* (the fade to black waits for it: it sounds whole) */
}
/* Boss Arena (arena.h): the game's boss fights in story order (all 27 but the first Zio, scripted to lose), each with the party the story has
 * there. A fight is played from a save made for it in memory -- the player's own saves are never
 * touched, nor written over while it lasts -- and when it's won or lost the list comes back, the
 * fight's time beside it. A fight chosen in the game starts the console over (rewind_restart). */
#define ARENA_ROWS 9
static int arena_scroll;
static int arena_result = -1, arena_result_boss = -1, arena_result_secs;   /* the last fight: ARENA_WON / LOST */
static int arena_go = -1;                        /* in the game: the fight to start, the menu closed */
static int launch_arena = -1;                    /* the launcher: the fight chosen */
static int arena_faces;                          /* the portraits are loaded */
static uint64_t menu_opened;                     /* (the menu's: when it opened, it fades in; 0 = at once) */
static void menu_close(void);
#define ARENA_MAX 64
static ArenaPic arena_pics[ARENA_MAX];
static int arena_pic_state[ARENA_MAX];           /* 0 not looked for yet, 1 loaded, -1 not gathered */
/* what the player keeps for boss i goes by its key (ArenaBoss.key), not its place in the list */
static int boss_key(int i) { const ArenaBoss *b = arena_boss(i); return b ? b->key : -1; }
static void arena_pic_path(int i, char *out, size_t n) {   /* in the player's folder: arena/NN.bin (NN: its key) */
    char dir[1100];
    path_in_home(dir, sizeof dir, "arena");
    snprintf(out, n, "%s/%02d.bin", dir, boss_key(i));
}
static void arena_pics_load(void) {
    for (int i = 0; i < arena_count() && i < ARENA_MAX; i++) {
        if (arena_pic_state[i]) continue;
        char path[1200];
        arena_pic_path(i, path, sizeof path);
        size_t n = 0;
        void *d = SDL_LoadFile(path, &n);
        arena_pic_state[i] = d && arenapic_unpack(d, n, &arena_pics[i]) ? 1 : -1;
        SDL_free(d);
    }
}
static int arena_pics_missing(void) {
    int m = 0;
    arena_pics_load();
    for (int i = 0; i < arena_count() && i < ARENA_MAX; i++) m += arena_pic_state[i] < 0;
    return m;
}
static int arena_next_missing(int from) {
    for (int i = from; i < arena_count() && i < ARENA_MAX; i++)
        if (arena_pic_state[i] < 0) return i;
    return -1;
}
/* the recording just made: to its file, and in the list at once */
static void arena_pic_store(int i) {
    uint8_t *pk;
    size_t pn;
    if (i < 0 || i >= ARENA_MAX || !arenapic_capture_pack(&pk, &pn)) return;
    char dir[1100], path[1200];
    path_in_home(dir, sizeof dir, "arena");
    SDL_CreateDirectory(dir);
    arena_pic_path(i, path, sizeof path);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(pk, 1, pn, f); fclose(f); }
    else SDL_Log("arena: cannot write %s", path);
    if (arena_pic_state[i] > 0) arenapic_free(&arena_pics[i]);
    arena_pic_state[i] = arenapic_unpack(pk, pn, &arena_pics[i]) ? 1 : -2;   /* (-2: tried; not again this time) */
    free(pk);
}

static int best_at(int key) {                   /* arena.best: a number a key */
    const char *s = setting("arena.best");
    if (key < 0) return 0;
    for (int k = 0; k < key && *s; k++) {
        s = strchr(s, ',');
        if (!s) return 0;
        s++;
    }
    return atoi(s);
}
static int arena_best(int i) { return best_at(boss_key(i)); }   /* seconds; 0: not beaten yet */
static void arena_set_best(int i, int secs) {
    char out[300];
    int o = 0, n = 0, key = boss_key(i);
    for (int b = 0; b < arena_count(); b++)
        if (boss_key(b) + 1 > n) n = boss_key(b) + 1;
    for (int k = 0; k < n && o < (int)sizeof out - 8; k++)
        o += snprintf(out + o, sizeof out - (size_t)o, "%s%d", k ? "," : "", k == key ? secs : best_at(k));
    save_setting_str("arena.best", out);
}
static void arena_keep_visible(void) {
    if (menu_sel < arena_scroll) arena_scroll = menu_sel;
    if (menu_sel >= arena_scroll + ARENA_ROWS) arena_scroll = menu_sel - ARENA_ROWS + 1;
}
static void arena_enter(void) {
    if (!arena_faces && rom_ready) {                 /* the party's faces, from the ROM (as Load game) */
        if (in_launcher && !launcher_music) bus_init(rom_buf, rom_size);
        arena_faces = ui_portraits_init() > 0;
    }
    if (in_launcher) launcher_sfx(LOAD_OPEN_SFX, 350);
    arena_pics_load();
    menu_sel = arena_result_boss >= 0 ? arena_result_boss : arena_current() >= 0 ? arena_current() : 0;
    arena_keep_visible();
    if (menu_screen == MENU_CLOSED) menu_opened = SDL_GetTicks();
    menu_screen = MENU_ARENA;
}
/* Macros for the arena's fights (arena.h: Macro_Data's 160 bytes): each boss keeps its own for a
 * rematch -- as last fought, so macros set in battle are kept too -- and eight templates hold sets
 * for any fight. In the player's folder: arena/macros.txt, a line each ("boss N HEX", "template N HEX"). */
#define TEMPLATES 8
static uint8_t boss_macros[ARENA_MAX][ARENA_MACROS], tpl_macros[TEMPLATES][ARENA_MACROS];
static int boss_macros_set[ARENA_MAX], tpl_set[TEMPLATES], macros_read;
static uint8_t prep_m[ARENA_MACROS];             /* the Prepare screen's: what the fight will have */
static int prep_boss = -1, prep_slot, prep_row = -1, prep_btn, prep_grab = -1, tpl_btn;
#define PREP_WAVE 1000                           /* prep_boss: Wave Mode's party, not a boss's */
static ArenaBoss wave_prep_src;                  /* (its party and items, as the run will have them) */
#define PREP_GAME 1001                           /* ... or the running game's, its own macros (Macro templates) */
static ArenaBoss game_src;                       /* (who they are and what they carry; what each can do: game_party) */
static MacroParty game_party;
static const ArenaBoss *prep_src(void) {
    return prep_boss == PREP_WAVE ? &wave_prep_src : prep_boss == PREP_GAME ? &game_src : arena_boss(prep_boss);
}
static uint64_t prep_note_until;
static char prep_note[200];
#define PICK_MOVE 0x7FFF                         /* the pick list's last entry: move this turn */
#define PICK_ROWS 9
static int prep_pick = -1, prep_pick_sel, prep_pick_top, prep_pick_n, prep_copy = -1;   /* the list: for that turn */
static int prep_pick_opt[100];
static void macros_path(char *out, size_t n) {
    char dir[1100];
    path_in_home(dir, sizeof dir, "arena");
    snprintf(out, n, "%s/macros.txt", dir);
}
static void macros_read_file(void) {
    if (macros_read) return;
    macros_read = 1;
    char path[1200];
    macros_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[600], kind[16], hex[400];
    int k;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%15s %d %399s", kind, &k, hex) != 3 || strlen(hex) != 2 * ARENA_MACROS) continue;
        uint8_t m[ARENA_MACROS];
        for (int i = 0; i < ARENA_MACROS; i++) { unsigned v; sscanf(hex + 2 * i, "%2x", &v); m[i] = (uint8_t)v; }
        if (!strcmp(kind, "boss") && k >= 0 && k < ARENA_MAX) { memcpy(boss_macros[k], m, ARENA_MACROS); boss_macros_set[k] = 1; }
        if (!strcmp(kind, "template") && k >= 1 && k <= TEMPLATES) { memcpy(tpl_macros[k - 1], m, ARENA_MACROS); tpl_set[k - 1] = 1; }
    }
    fclose(f);
}
static void macros_write_file(void) {
    char dir[1100], path[1200];
    path_in_home(dir, sizeof dir, "arena");
    SDL_CreateDirectory(dir);
    macros_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f) { SDL_Log("arena: cannot write %s", path); return; }
    fprintf(f, "; Boss Arena macros: each boss's as last fought, and the templates (8 macros x 5 turns x 4 bytes)\n");
    for (int k = 0; k < ARENA_MAX; k++)
        if (boss_macros_set[k]) {
            fprintf(f, "boss %d ", k);
            for (int i = 0; i < ARENA_MACROS; i++) fprintf(f, "%02X", boss_macros[k][i]);
            fprintf(f, "\n");
        }
    for (int k = 0; k < TEMPLATES; k++)
        if (tpl_set[k]) {
            fprintf(f, "template %d ", k + 1);
            for (int i = 0; i < ARENA_MACROS; i++) fprintf(f, "%02X", tpl_macros[k][i]);
            fprintf(f, "\n");
        }
    fclose(f);
}
static void boss_macros_keep(int i, const uint8_t *m) {   /* (kept by the boss's key) */
    int k = boss_key(i);
    if (k < 0 || k >= ARENA_MAX) return;
    macros_read_file();
    memcpy(boss_macros[k], m, ARENA_MACROS);
    boss_macros_set[k] = 1;
    macros_write_file();
}

/* what a party member can be told to do in a macro: attack, defend, their techniques and
 * skills, the items carried (each once); (command << 8 | ID) */
/* the ROM's tables of techniques, skills and items (see prep_describe) */
#define TECH_DATA  RA(0x2A9BE8u)
#define SKILL_DATA RA(0x2A9D28u)
#define ITEM_DATA  RA(0x2A8E12u)
/* one of the running game's party: what its own menu would offer them (from its memory; bit 4 of a technique's or a
 * skill's third byte: of use in a battle), what they wear and what the party carries */
static int game_options(int k, int *opt, int cap) {
    int n = 0;
    if (k < 0 || k >= game_party.n || !m68k_rom) return 0;
    const uint8_t *c = game_party.m[k].c;
    opt[n++] = 1 << 8;
    opt[n++] = 5 << 8;
    for (int j = 0; j < 16 && n < cap; j++)
        if (c[0x52 + j] && (m68k_rom[TECH_DATA + (uint32_t)(c[0x52 + j] - 1) * 8u + 2] & 0x10)) opt[n++] = 2 << 8 | c[0x52 + j];
    for (int j = 0; j < 8 && n < cap; j++)
        if (c[0x62 + j] && (m68k_rom[SKILL_DATA + (uint32_t)(c[0x62 + j] - 1) * 8u + 2] & 0x10)) opt[n++] = 3 << 8 | c[0x62 + j];
    for (int j = 0; j < 44 && n < cap; j++) {
        int it = j < 4 ? c[0x4C + j] : game_party.items[j - 4], dup = 0;
        if (!it || !m68k_rom[ITEM_DATA + (uint32_t)it * 22u + 7]) continue;
        for (int q = 0; q < n; q++) dup |= opt[q] == (4 << 8 | it);
        if (!dup) opt[n++] = 4 << 8 | it;
    }
    return n;
}
static int prep_options(const ArenaBoss *ab, int k, int *opt, int cap) {
    int n = 0;
    if (!ab || k < 0 || k >= ab->n) return 0;
    if (ab == &game_src) return game_options(k, opt, cap);
    opt[n++] = 1 << 8;
    opt[n++] = 5 << 8;
    uint8_t t[16], s[8];
    int nt, ns;
    arena_member_arts_of(&ab->party[k], t, &nt, s, &ns);
    for (int j = 0; j < nt && n < cap; j++) opt[n++] = 2 << 8 | t[j];
    for (int j = 0; j < ns && n < cap; j++) opt[n++] = 3 << 8 | s[j];
    for (int j = 0; j < 40 && n < cap; j++) {
        int it = ab->items[j], dup = 0;
        if (!it) continue;
        if (m68k_rom && !m68k_rom[ITEM_DATA + (uint32_t)it * 22u + 7]) continue;   /* (no use in battle: a vehicle, a key) */
        for (int q = 0; q < j; q++) dup |= ab->items[q] == it;
        if (!dup) opt[n++] = 4 << 8 | it;
    }
    return n;
}
/* What a choice is, from the ROM's own tables (TechniqueData, SkillData: 8 bytes each from ID 1,
 * effect, TP or the stat used, targets, power, -, element; the items: 22 bytes each from ID 0,
 * effect, power, targets): "Fire damage to one enemy, power 24" */
static const char *prep_target(int t, int item) {
    (void)item;                                      /* (the items' targets read as the techniques' do) */
    switch (t & 15) {
    case 1: return "one enemy";
    case 2: return "all enemies";
    case 3: return "the user";
    case 4: return "one human ally";
    case 5: return "all human allies";
    case 6: return "one android";
    case 7: return "all androids";
    case 8: return "one ally";
    case 9: return "the whole party";
    default: return "";
    }
}
/* (three with a blank after them: a technique and two skills of the game's have the same names, and were shown in the
 * element's words, in the menus' other languages, wherever they stand) */
static const char *prep_element(int e) {
    static const char *const E[15] = {"", "", "Energy", "Fire", "Gravity", "Ice", "Holy", "Lightning", "Holy-word",
                                      "Brose ", "Bio", "Psychic", "Mechanical", "Efess ", "Death "};
    return e > 0 && e < 15 ? E[e] : "";
}
static void prep_effect(int eff, int target, int power, int elem, int item, char *out, size_t n) {
    const char *t = TR(prep_target(target, item)), *e = TR(prep_element(elem));   /* (each piece in the menus' language) */
    int k = (int)strlen(e);
    while (k && e[k - 1] == ' ') k--;
    char pw[24] = "", el[64];
    snprintf(el, sizeof el, "%.*s", k, e);
    const char *sp = !k || (k >= 3 && (unsigned char)e[k - 3] >= 0xE3) ? "" : " ";   /* (none in Chinese and Japanese) */
    if (power && (eff == 1 || eff == 0x12)) snprintf(pw, sizeof pw, ", power %d", power);
    switch (eff) {
    case 0x01: snprintf(out, n, "%s%sdamage to %s%s", el, sp, t, pw); if (!*el && out[0] >= 'a' && out[0] <= 'z') out[0] -= 32; break;   /* (a capital, in any language that has one) */
    case 0x02: snprintf(out, n, "%s%sinstant death to %s", el, sp, t); if (!*el && out[0] >= 'a' && out[0] <= 'z') out[0] -= 32; break;
    case 0x03: snprintf(out, n, "Lowers the attack of %s", t); break;
    case 0x04: snprintf(out, n, "Lowers the defense of %s", t); break;
    case 0x06: snprintf(out, n, "Lowers the agility of %s", t); break;
    case 0x07: snprintf(out, n, "Puts %s to sleep", t); break;
    case 0x08: snprintf(out, n, "Seals the techniques of %s", t); break;
    case 0x09: snprintf(out, n, "Raises the attack of %s", t); break;
    case 0x0A: snprintf(out, n, "Raises the defense of %s", t); break;
    case 0x0B: snprintf(out, n, "Raises the technique defense of %s", t); break;
    case 0x0C: snprintf(out, n, "Raises the agility of %s", t); break;
    case 0x0D: snprintf(out, n, "Raises the elemental resistance of %s", t); break;
    case 0x0E: snprintf(out, n, "Wakes %s", t); break;
    case 0x12: snprintf(out, n, "Heals %s%s", t, pw); break;
    case 0x13: snprintf(out, n, "Cures poison: %s", t); break;
    case 0x14: snprintf(out, n, "Cures paralysis: %s", t); break;
    case 0x15: snprintf(out, n, "Revives %s", t); break;
    case 0x16: snprintf(out, n, "Fully heals %s", t); break;
    case 0x1B: snprintf(out, n, "Poisons %s", t); break;
    case 0x1C: snprintf(out, n, "Paralyzes %s", t); break;
    case 0x1D: snprintf(out, n, "Destroys an android: %s", t); break;
    case 0x21: snprintf(out, n, "Lowers the dexterity of %s", t); break;
    case 0x26: snprintf(out, n, "Raises the dexterity of %s", t); break;
    case 0x27: snprintf(out, n, "Undoes stat boosts and drops on %s", t); break;
    case 0x2B: snprintf(out, n, "Raises every stat of %s", t); break;
    default: snprintf(out, n, "Used on %s", t); break;
    }
}
/* what a macro turn's command does (cmd 1 attack, 2 tech, 3 skill, 4 item, 5 defend) */
static void prep_describe(int cmd, int id, char *out, size_t n) {
    const uint8_t *r = m68k_rom;
    out[0] = 0;
    if (cmd == 1) { snprintf(out, n, "A normal attack on one enemy"); return; }
    if (cmd == 5) { snprintf(out, n, "Guards for the round: less damage taken"); return; }
    if (!r || id <= 0) return;
    if (cmd == 2 || cmd == 3) {
        const uint8_t *d = r + (cmd == 2 ? TECH_DATA : SKILL_DATA) + (uint32_t)(id - 1) * 8u;
        prep_effect(d[0], d[2], d[3], d[5], 0, out, n);
        if (cmd == 3 && (d[1] & 0x80)) snprintf(out + strlen(out), n - strlen(out), "; needs a weapon");
    } else if (cmd == 4) {
        const uint8_t *d = r + ITEM_DATA + (uint32_t)id * 22u;
        prep_effect(d[0], d[2], d[1], 0, 1, out, n);
    }
}
/* what it costs member k: TP, a skill's uses, how many of the item the party carries */
static void prep_cost(const ArenaBoss *ab, int k, int cmd, int id, char *out, size_t n) {
    out[0] = 0;
    if (!ab || k < 0 || k >= ab->n || !m68k_rom) return;
    if (cmd == 2) snprintf(out, n, "%d TP", m68k_rom[TECH_DATA + (uint32_t)(id - 1) * 8u + 1]);
    else if (cmd == 3) {
        uint8_t c[0x80];
        if (ab == &game_src) memcpy(c, game_party.m[k].c, sizeof c);
        else arena_member_char(&ab->party[k], c);
        for (int j = 0; j < 8; j++)
            if (c[0x62 + j] == id) { snprintf(out, n, "%d use%s", c[0x6A + 2 * j], c[0x6A + 2 * j] == 1 ? "" : "s"); break; }
    } else if (cmd == 4) {
        int c = 0;
        for (int j = 0; j < 40; j++) c += ab->items[j] == id;
        if (!c && ab == &game_src) snprintf(out, n, "being worn");
        else snprintf(out, n, "x%d", c);
    }
}
static void prep_cmd_text(const uint8_t *e, char *out, size_t n);

static int party_index(const ArenaBoss *ab, int id) {
    for (int k = 0; ab && k < ab->n; k++) if (ab->party[k].id == id) return k;
    return -1;
}
static int macro_empty(const uint8_t *m, int slot) {
    for (int i = 0; i < 20; i++) if (m[slot * 20 + i]) return 0;
    return 1;
}
/* a set of macros made fit for this fight's party: each macro's turns for those in the party, in
 * its order, then any of the party it leaves out; what one can't do here becomes an attack */
static void macros_fit(const ArenaBoss *ab, const uint8_t *src, uint8_t *dst) {
    memset(dst, 0, ARENA_MACROS);
    if (!ab) return;
    for (int s = 0; s < 8; s++) {
        if (macro_empty(src, s)) continue;
        int used[5] = {0}, t = 0;
        uint8_t *d = dst + s * 20;
        for (int j = 0; j < 5; j++) {
            const uint8_t *e = src + s * 20 + 4 * j;
            int k = party_index(ab, e[0]);
            if (!e[1] || k < 0 || used[k]) continue;
            int opt[96], n = prep_options(ab, k, opt, 96), ok = 0, want = e[1] << 8 | e[2];
            for (int q = 0; q < n; q++) ok |= opt[q] == want || (e[1] == 1 && opt[q] == 1 << 8) || (e[1] == 5 && opt[q] == 5 << 8);
            used[k] = 1;
            d[4 * t] = e[0];
            d[4 * t + 1] = ok ? e[1] : 1;
            d[4 * t + 2] = ok && e[1] != 1 && e[1] != 5 ? e[2] : 0;
            t++;
        }
        for (int k = 0; k < ab->n && t < 5; k++)
            if (!used[k]) { d[4 * t] = ab->party[k].id; d[4 * t + 1] = 1; t++; }
    }
}
static void prep_enter(int boss) {
    macros_read_file();
    prep_boss = boss;
    int key = boss_key(boss);                       /* (Wave Mode's party: none) */
    if (key >= 0 && key < ARENA_MAX && boss_macros_set[key]) macros_fit(arena_boss(boss), boss_macros[key], prep_m);
    else arena_default_macros(boss, prep_m);
    prep_slot = 0;
    prep_row = arena_boss(boss) ? arena_boss(boss)->n : 0;   /* on Fight: one press to fight as before */
    prep_btn = 0;
    prep_grab = -1;
    prep_pick = prep_copy = -1;
    prep_note[0] = 0;
    menu_screen = MENU_ARENA_PREP;
}
static void arena_fight_chosen(void);
static void arena_pick(void) {
    if (menu_sel < 0 || menu_sel >= arena_count()) return;
    prep_enter(menu_sel);
}
/* the Prepare screen's Fight: the macros go with the fight, and are kept for a rematch */
static void arena_fight_chosen(void) {
    menu_sel = prep_boss;
    arena_set_macros(prep_m);
    boss_macros_keep(prep_boss, prep_m);
    if (in_launcher) {                               /* (the launcher fades out as it does for Continue) */
        launch_arena = prep_boss;
        menu_screen = MENU_LAUNCHER;
        menu_sel = L_ARENA;
        launcher_go = 3;
        launcher_sfx(LOAD_PICK_SFX, 1200);
    } else {
        arena_go = menu_sel;
        menu_close();
    }
}
static void prep_say(const char *s) {
    snprintf(prep_note, sizeof prep_note, "%s", s);
    prep_note_until = SDL_GetTicks() + 2200;
}
/* Left / Right on a turn: the next (or last) thing that member can do */
static void prep_cycle(int row, int dir) {
    const ArenaBoss *ab = prep_src();
    if (!ab || row < 0 || row >= ab->n) return;
    uint8_t *m = prep_m + prep_slot * 20;
    if (macro_empty(prep_m, prep_slot))              /* an empty macro: everyone attacks, to start from */
        for (int k = 0; k < ab->n; k++) { m[4 * k] = ab->party[k].id; m[4 * k + 1] = 1; }
    uint8_t *e = m + 4 * row;
    int k = party_index(ab, e[0]), opt[96], n = prep_options(ab, k, opt, 96), at = 0;
    if (n <= 0) return;
    int cur = e[1] << 8 | (e[1] == 1 || e[1] == 5 ? 0 : e[2]);
    for (int q = 0; q < n; q++) if (opt[q] == cur) at = q;
    at = (at + dir + n) % n;
    e[1] = (uint8_t)(opt[at] >> 8);
    e[2] = (uint8_t)(opt[at] & 0xFF);
}
static void prep_move(int up, int down) {
    const ArenaBoss *ab = prep_src();
    int n = ab ? ab->n : 0;
    if (prep_grab >= 0) {                            /* a turn picked up: it moves through the order */
        int to = prep_grab + (down ? 1 : up ? -1 : 0);
        if (to >= 0 && to < n && to != prep_grab) {
            uint8_t *m = prep_m + prep_slot * 20, t[4];
            memcpy(t, m + 4 * prep_grab, 4);
            memcpy(m + 4 * prep_grab, m + 4 * to, 4);
            memcpy(m + 4 * to, t, 4);
            prep_grab = prep_row = to;
        }
        return;
    }
    if (up) prep_row = prep_row <= -1 ? n : prep_row - 1;
    if (down) prep_row = prep_row >= n ? -1 : prep_row + 1;
}
static void wave_prep_done(void);
static void macro_menu_close(void);
static void macro_page_open(int i);
static void prep_ok(void) {
    const ArenaBoss *ab = prep_src();
    int n = ab ? ab->n : 0;
    if (prep_row == -1) {
        if (prep_copy >= 0) {                        /* Copy: here */
            char t[64];
            if (prep_copy == prep_slot) snprintf(t, sizeof t, "Pick another letter to copy %c to", 'A' + prep_copy);
            else {
                memcpy(prep_m + prep_slot * 20, prep_m + prep_copy * 20, 20);
                snprintf(t, sizeof t, "%c-Macro copied to %c", 'A' + prep_copy, 'A' + prep_slot);
                prep_copy = -1;
            }
            prep_say(t);
            return;
        }
        prep_row = 0;
        return;
    }
    if (prep_row < n) {
        if (prep_grab >= 0) { prep_grab = -1; return; }  /* a turn moved: put it down */
        if (macro_empty(prep_m, prep_slot)) prep_cycle(prep_row, 0);   /* (an empty macro: everyone attacks first) */
        const uint8_t *e = prep_m + prep_slot * 20 + 4 * prep_row;
        int k = party_index(ab, e[0]), cur = e[1] << 8 | (e[1] == 1 || e[1] == 5 ? 0 : e[2]);
        prep_pick_n = prep_options(ab, k, prep_pick_opt, 99);
        prep_pick_opt[prep_pick_n++] = PICK_MOVE;
        prep_pick_sel = 0;
        for (int q = 0; q < prep_pick_n; q++) if (prep_pick_opt[q] == cur) prep_pick_sel = q;
        prep_pick_top = prep_pick_sel >= PICK_ROWS ? prep_pick_sel - PICK_ROWS + 1 : 0;
        prep_pick = prep_row;
        return;
    }
    if (prep_btn == 0) {
        if (prep_boss == PREP_GAME) macro_menu_close();
        else if (prep_boss == PREP_WAVE) wave_prep_done();
        else arena_fight_chosen();
    }
    else if (prep_btn == 1 && prep_boss == PREP_GAME) macro_page_open(2);
    else if (prep_btn == 1) { menu_screen = MENU_ARENA_TPL; menu_sel = 0; tpl_btn = 0; }
    else if (prep_btn == 2) {                        /* Copy: this macro, then a letter for it */
        if (macro_empty(prep_m, prep_slot)) { prep_say("Nothing to copy: this macro is empty"); return; }
        prep_copy = prep_slot;
        prep_row = -1;
        prep_slot = (prep_slot + 1) % 8;
    }
    else { memset(prep_m + prep_slot * 20, 0, 20); prep_say("Macro cleared"); }
}
/* the pick list: a choice made (or the turn picked up to move) */
static void prep_pick_set(void) {
    if (prep_pick < 0 || prep_pick_sel < 0 || prep_pick_sel >= prep_pick_n) return;
    int v = prep_pick_opt[prep_pick_sel], row = prep_pick;
    prep_pick = -1;
    if (v == PICK_MOVE) { prep_grab = row; return; }
    uint8_t *e = prep_m + prep_slot * 20 + 4 * row;
    e[1] = (uint8_t)(v >> 8);
    e[2] = (uint8_t)(v & 0xFF);
}
static void prep_pick_move(int d) {
    if (prep_pick_n <= 0) return;
    if (d == 1 || d == -1) prep_pick_sel = (prep_pick_sel + d + prep_pick_n) % prep_pick_n;
    else prep_pick_sel = prep_pick_sel + d < 0 ? 0 : prep_pick_sel + d >= prep_pick_n ? prep_pick_n - 1 : prep_pick_sel + d;
    if (prep_pick_sel < prep_pick_top) prep_pick_top = prep_pick_sel;
    if (prep_pick_sel >= prep_pick_top + PICK_ROWS) prep_pick_top = prep_pick_sel - PICK_ROWS + 1;
}
static void tpl_ok(void) {
    int k = menu_sel;
    if (k < 0 || k >= TEMPLATES) return;
    if (tpl_btn == 0) {                              /* Load: into this fight's macros, made to fit */
        if (!tpl_set[k]) return;
        macros_fit(prep_src(), tpl_macros[k], prep_m);
        menu_screen = MENU_ARENA_PREP;
        snprintf(prep_note, sizeof prep_note, prep_boss == PREP_GAME ? "Set %d is in, made to fit your party" : "Template %d loaded", k + 1);
        prep_note_until = SDL_GetTicks() + 2200;
    } else {                                         /* Save: this fight's macros as the template */
        memcpy(tpl_macros[k], prep_m, ARENA_MACROS);
        tpl_set[k] = 1;
        macros_write_file();
        menu_screen = MENU_ARENA_PREP;
        snprintf(prep_note, sizeof prep_note, prep_boss == PREP_GAME ? "Saved as set %d" : "Saved as template %d", k + 1);
        prep_note_until = SDL_GetTicks() + 2200;
    }
}
static void arena_move(int d) {
    int n = arena_count();
    if (d == 1 || d == -1) menu_sel = (menu_sel + d + n) % n;
    else menu_sel = menu_sel + d < 0 ? 0 : menu_sel + d >= n ? n - 1 : menu_sel + d;
    arena_keep_visible();
}

/* ------------------------------------------------------------------ Wave Mode (wave.h): the menus' side */
/* The runs' list (Tab from the Boss Arena's), a run's party and macros, and how a run went.
 * Records: arena/waves.txt in the player's folder, a line a cleared run ("clear RUN FRAMES
 * IDS FELL WHEN"): the quickest of each run is shown. */
static int wave_sel_run, wave_picks[5], wave_npicks, wave_setup_btn = -1, wave_go, launch_wave = -1;
static uint8_t wave_m[ARENA_MACROS];
static int wave_m_for = -1;                      /* the run wave_m was set for (another run: everyone attacks) */
static int wave_result = -1, wave_result_run, wave_result_node, wave_result_best, wave_result_btn;
static uint32_t wave_result_frames;
static uint8_t wave_result_ids[5], wave_result_fell;
static int wave_result_n;
#define WAVE_RUNS_MAX 16
static uint32_t wave_best[WAVE_RUNS_MAX];        /* frames; 0 not cleared */
static uint8_t wave_best_ids[WAVE_RUNS_MAX][5], wave_best_n[WAVE_RUNS_MAX], wave_best_fell[WAVE_RUNS_MAX];
static int wave_records_read;

static void wave_time_text(uint32_t f, char *out, size_t n) {
    uint32_t s = f / 60, cs = (f % 60) * 100 / 60;
    snprintf(out, n, "%u:%02u.%02u", (unsigned)(s / 60), (unsigned)(s % 60), (unsigned)cs);
}
static void wave_records_path(char *out, size_t n) {
    char dir[1100];
    path_in_home(dir, sizeof dir, "arena");
    snprintf(out, n, "%s/waves.txt", dir);
}
static void wave_records_load(void) {
    if (wave_records_read) return;
    wave_records_read = 1;
    char path[1200], line[300], ids[32];
    wave_records_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    int r;
    unsigned fr, fell;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "clear %d %u %31s %u", &r, &fr, ids, &fell) != 4 || r < 0 || r >= WAVE_RUNS_MAX || !fr) continue;
        if (wave_best[r] && fr >= wave_best[r]) continue;
        wave_best[r] = fr;
        wave_best_fell[r] = (uint8_t)fell;
        int n = 0;
        for (int k = 0; ids[2 * k] && ids[2 * k + 1] && n < 5; k++) {
            unsigned v;
            if (sscanf(ids + 2 * k, "%2x", &v) == 1) wave_best_ids[r][n++] = (uint8_t)v;
        }
        wave_best_n[r] = (uint8_t)n;
    }
    fclose(f);
}
/* a cleared run: kept; 1 if it's the run's quickest */
static int wave_record_add(int r, uint32_t fr, const uint8_t *ids, int n, uint8_t fell) {
    wave_records_load();
    char dir[1100], path[1200];
    path_in_home(dir, sizeof dir, "arena");
    SDL_CreateDirectory(dir);
    wave_records_path(path, sizeof path);
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "clear %d %u ", r, (unsigned)fr);
        for (int k = 0; k < n; k++) fprintf(f, "%02X", ids[k]);
        fprintf(f, " %u %lld\n", (unsigned)fell, (long long)time(NULL));
        fclose(f);
    } else SDL_Log("wave: cannot write %s", path);
    if (r < 0 || r >= WAVE_RUNS_MAX || (wave_best[r] && fr >= wave_best[r])) return 0;
    wave_best[r] = fr;
    memcpy(wave_best_ids[r], ids, (size_t)n);
    wave_best_n[r] = (uint8_t)n;
    wave_best_fell[r] = fell;
    return 1;
}

static void wave_enter(void) {
    if (!arena_faces && rom_ready) {                 /* the faces, from the ROM (as the Boss Arena's) */
        if (in_launcher && !launcher_music) bus_init(rom_buf, rom_size);
        arena_faces = ui_portraits_init() > 0;
    }
    wave_records_load();
    if (menu_screen == MENU_CLOSED) menu_opened = SDL_GetTicks();
    menu_screen = MENU_WAVE;
    menu_sel = wave_sel_run >= 0 && wave_sel_run < wave_count() ? wave_sel_run : 0;
}
/* ------------------------------------------------------------------ a mod's translation (translate.h)
 * A pack (the .txt tools/translate exports) in a mod's folder, beside its mod.txt; with it, if the language needs
 * one, a font (.ttf, .otf, .ttc). While the game runs the pack is read again when its file changes, so a
 * translator sees a line as soon as it is exported. */
static char tr_path[1300], tr_font_path[1300];
static SDL_Time tr_time, tr_new_time;
static Uint64 tr_size, tr_new_size;

static void translation_find(const char *dir, char *file, size_t fn, char *font, size_t tn) {
    static const char *const FONTS[3] = {"*.ttf", "*.otf", "*.ttc"};
    int count = 0;
    char **t = SDL_GlobDirectory(dir, "*.txt", SDL_GLOB_CASEINSENSITIVE, &count);
    for (int i = 0; t && i < count; i++) {
        char path[1300];
        if (strpbrk(t[i], "/\\") || !SDL_strcasecmp(t[i], "mod.txt")) continue;
        snprintf(path, sizeof path, "%s/%s", dir, t[i]);
        size_t len = 0;
        char *d = SDL_LoadFile(path, &len);
        int is = d && translate_is_pack(d, len, NULL, 0, NULL);
        SDL_free(d);
        if (!is) continue;
        snprintf(file, fn, "%s", path);
        font[0] = 0;
        for (int k = 0; k < 3 && !font[0]; k++) {
            int n = 0;
            char **f = SDL_GlobDirectory(dir, FONTS[k], SDL_GLOB_CASEINSENSITIVE, &n);
            if (f && n > 0 && !strpbrk(f[0], "/\\")) snprintf(font, tn, "%s/%s", dir, f[0]);
            SDL_free(f);
        }
        break;
    }
    SDL_free(t);
}

static void translation_read(void) {
    size_t len = 0;
    char *d = tr_path[0] ? SDL_LoadFile(tr_path, &len) : NULL;
    SDL_PathInfo info;
    if (tr_path[0] && SDL_GetPathInfo(tr_path, &info)) { tr_time = tr_new_time = info.modify_time; tr_size = tr_new_size = info.size; }
    int n = translate_load(d, len);
    SDL_free(d);
    if (tr_path[0]) SDL_Log("translation: %d lines (%s) from %s", n, translate_language(), tr_path);
}

static void translation_set(const char *file, const char *font) {
    if (strcmp(font, tr_font_path)) {
        snprintf(tr_font_path, sizeof tr_font_path, "%s", font);
        size_t len = 0;
        void *d = font[0] ? SDL_LoadFile(font, &len) : NULL, *own = d ? malloc(len) : NULL;
        if (own) memcpy(own, d, len);
        SDL_free(d);
        int ok = hdtext_second_font(own, len);
        if (font[0]) SDL_Log("translation: font %s%s", font, ok ? "" : ": it can't be used");
    }
    if (strcmp(file, tr_path)) {
        snprintf(tr_path, sizeof tr_path, "%s", file);
        translation_read();
    }
}

/* twice a second: has the pack's file changed? (read once it has stayed the same for a look, so never half written) */
static void translation_watch(void) {
    if (!tr_path[0] || frame_count % 30) return;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(tr_path, &info) || !info.size) return;
    if (info.modify_time == tr_time && info.size == tr_size) return;
    if (info.modify_time != tr_new_time || info.size != tr_new_size) {
        tr_new_time = info.modify_time;
        tr_new_size = info.size;
        return;
    }
    translation_read();
    SDL_snprintf(rewind_msg, sizeof rewind_msg, "Translation read again: %d lines", translate_lines());
    rewind_msg_until = SDL_GetTicks() + 2600;
}

/* ------------------------------------------------------------------ the mods that are on
 * A mod is a folder in mods/ beside the saves; those named in mods.enabled are on. It can hold sprite files (.spr:
 * spritemod.h) and a translation. Never in Classic. (PSIV_SPRITEMOD=FILE[;FILE...] names sprite files directly, for
 * trying one out.) */
static struct { char dir[1100]; SDL_Time time; } mod_dirs[32];   /* the folders of those that are on, as last looked at */
static int n_mod_dirs;

static SDL_Time changed_at(const char *path, Uint64 *size) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) { if (size) *size = 0; return 0; }
    if (size) *size = info.size;
    return info.modify_time;
}

/* the sprite files of the mods that are on, read again if there are others of them, or one was saved anew; 1 if so */
static int mods_apply(void) {
    static char want[SPRITEMOD_LIST];
    static char fwant[2048];                           /* the mods' faces (hdtext.h: *.psivfont) */
    static Uint64 loaded;                              /* those read last, told by their names, times and sizes (0: none) */
    char tr_file[1300] = "", tr_font[1300] = "";       /* a translation's pack, and its font */
    size_t len = 0;
    Uint64 now = 0;
    want[0] = 0;
    fwant[0] = 0;
    size_t flen = 0;
    n_mod_dirs = 0;
    if (!classic_mode() && SDL_getenv("PSIV_SPRITEMOD")) snprintf(want, sizeof want, "%s", SDL_getenv("PSIV_SPRITEMOD"));
    else if (!classic_mode()) {
        char names[1024], dir[1100];
        snprintf(names, sizeof names, "%s", setting("mods.enabled"));
        for (char *name = names; name && *name;) {
            char *end = strchr(name, ';');
            if (end) *end = 0;
            if (*name && !strpbrk(name, "/\\:") && strcmp(name, "..")) {     /* (a folder's name, not a path) */
                char rel[400];
                int count = 0;
                snprintf(rel, sizeof rel, "mods/%s", name);
                path_in_home(dir, sizeof dir, rel);
                if (n_mod_dirs < (int)SDL_arraysize(mod_dirs)) {
                    snprintf(mod_dirs[n_mod_dirs].dir, sizeof mod_dirs[0].dir, "%s", dir);
                    mod_dirs[n_mod_dirs++].time = changed_at(dir, NULL);
                }
                char **files = SDL_GlobDirectory(dir, "*.spr", SDL_GLOB_CASEINSENSITIVE, &count);
                for (int i = 0; files && i < count && len + strlen(dir) + strlen(files[i]) + 3 < sizeof want; i++)
                    len += (size_t)snprintf(want + len, sizeof want - len, "%s/%s;", dir, files[i]);
                SDL_free(files);
                int nfonts = 0;
                char **faces = SDL_GlobDirectory(dir, "*.psivfont", SDL_GLOB_CASEINSENSITIVE, &nfonts);
                for (int i = 0; faces && i < nfonts && flen + strlen(dir) + strlen(faces[i]) + 3 < sizeof fwant; i++)
                    flen += (size_t)snprintf(fwant + flen, sizeof fwant - flen, "%s/%s;", dir, faces[i]);
                SDL_free(faces);
                if (!tr_file[0]) translation_find(dir, tr_file, sizeof tr_file, tr_font, sizeof tr_font);   /* (the first) */
            }
            name = end ? end + 1 : NULL;
        }
    }
    /* (a translation is of the USA cartridge's English text: not on the Japanese one yet, nor on an edition, which is a
     * translation itself; the sprites are the same in all three) */
    if (psiv_cart != CART_USA) tr_file[0] = tr_font[0] = 0;
    translation_set(tr_file, tr_font);
    if (want[0] || fwant[0]) now = 14695981039346656037u;
    for (int which = 0; which < 2; which++)
        for (const char *p = which ? fwant : want; *p;) {
            char path[1300];
            size_t n = strcspn(p, ";"), k = n < sizeof path - 1 ? n : sizeof path - 1;
            Uint64 part[2] = {0, 0};
            memcpy(path, p, k);
            path[k] = 0;
            part[0] = (Uint64)changed_at(path, &part[1]);
            for (size_t i = 0; i < k; i++) now = (now ^ (unsigned char)path[i]) * 1099511628211u;
            for (int i = 0; i < 2; i++) now = (now ^ part[i]) * 1099511628211u;
            p += n + (p[n] == ';');
        }
    if (now == loaded) return 0;
    loaded = now;
    spritemod_set_file(want);
    hdtext_face_clear();                               /* a mod's face, if any of them has one */
    for (const char *p = fwant; *p;) {
        char path[1300];
        size_t n = strcspn(p, ";"), k = n < sizeof path - 1 ? n : sizeof path - 1;
        memcpy(path, p, k);
        path[k] = 0;
        hdtext_face_file(path);
        p += n + (p[n] == ';');
    }
    return 1;
}

/* Save in dungeons (enhance.save_dungeons). The game's Start menu will not save while Dungeon_Teleport_Index
 * ($FFED51) is set -- WinSystem_Main tests it, then names five maps besides. That byte belongs to the map, not to
 * the save: every map load writes it again from the map's own header, so a save made underground comes back whole,
 * the escape teleport with it. While the Start menu is open the port lends the game a zero there, and puts the real
 * value back as the menu closes (not if the map changed meanwhile: the new map's own byte stands). The five maps
 * the game names stay blocked, which is what keeps the story's own traps shut. */
#define DUNGEON_INDEX   0xED51u      /* Dungeon_Teleport_Index: 0 = the party may save and teleport out */
#define GAME_MODE_NOW   0xEF00u      /* Game_Mode_Index: $C = the field */
#define WINDOWS_UP      0xEC9Au      /* how many of the game's windows are open */
#define WIN_GROUP_NOW   0xEC94u      /* long: the open windows' group table in the ROM */
#define WINGROUP_SYS    0x069400u    /* ... the Start menu's (the USA cartridge's address) */
#define FIELD_MAP_NOW   0xEC28u
static int dungeon_lent = -1;        /* the real index while the port lends a zero (-1: lending nothing) */
static unsigned dungeon_lent_map;

static void save_dungeons_watch(void) {
    int up = !classic_mode() && !SDL_strcasecmp(setting("enhance.save_dungeons"), "on")
          && ui_ram16(GAME_MODE_NOW) == 0x0C && ui_ram8(WINDOWS_UP) >= 1
          && cart_usa(ui_ram32(WIN_GROUP_NOW)) == WINGROUP_SYS;
    if (up && dungeon_lent < 0 && m68k_ram[DUNGEON_INDEX]) {
        dungeon_lent = m68k_ram[DUNGEON_INDEX];
        dungeon_lent_map = ui_ram16(FIELD_MAP_NOW);
        m68k_ram[DUNGEON_INDEX] = 0;
    } else if (!up && dungeon_lent >= 0) {
        if (!m68k_ram[DUNGEON_INDEX] && ui_ram16(FIELD_MAP_NOW) == dungeon_lent_map)
            m68k_ram[DUNGEON_INDEX] = (uint8_t)dungeon_lent;
        dungeon_lent = -1;
    }
}

/* twice a second: has the folder of a mod that is on changed (a file in it saved anew)? Read once it has stayed the
 * same for a look, so never half written: an artist sees a sprite as soon as it is saved */
static void mods_watch(void) {
    static int news;
    if (!n_mod_dirs || frame_count % 30 != 15) return;
    int again = 0;
    for (int k = 0; k < n_mod_dirs; k++) {
        SDL_Time t = changed_at(mod_dirs[k].dir, NULL);
        if (t != mod_dirs[k].time) { mod_dirs[k].time = t; again = 1; }
    }
    if (again) { news = 1; return; }
    if (!news) return;
    news = 0;
    if (mods_apply()) {
        SDL_snprintf(rewind_msg, sizeof rewind_msg, "The mod's sprites read again");
        rewind_msg_until = SDL_GetTicks() + 2600;
    }
}

/* twice a second: have your takes changed (the voice booth saved into voices/takes)? Read again once they have stood
 * still for a look, as the mods are: an actor hears a take as soon as it is saved */
static void takes_watch(void) {
    static Uint64 seen;
    static int news;
    if (frame_count % 30 != 0) return;
    Uint64 now = takes_stamp();
    if (now != takes_known && now != seen) { seen = now; news = 1; return; }
    if (!news || now != seen) return;
    news = 0;
    load_battle_voices();
    load_scene_pack();
    SDL_snprintf(rewind_msg, sizeof rewind_msg, "Your takes read again");
    rewind_msg_until = SDL_GetTicks() + 2600;
}

/* ------------------------------------------------------------------ Mods (the launcher's page)
 * A mod is a folder in mods/, beside the saves. A mod.txt in it may say what it is:
 *     name = ...      author = ...      about = ...   (a line on what it changes)
 * The page lists the folders and switches each on or off (psiv.ini's mods.enabled); a change is in force
 * at once. Enhanced only: Classic takes no mod. */
#define MODS_MAX 32
typedef struct {
    char folder[64], name[64], author[48], about[220], language[64];
    int sprites, faces, lines, sounds, type, on;     /* type: the section its mod.txt puts it in, or -1 */
    int edition;                                     /* the edition it stands for (its mod.txt: edition = rt), or 0 */
} ModInfo;
static ModInfo mod_list[MODS_MAX];
static int mod_count;

/* The page's four sections. A mod is in each one it has something for -- a translation pack, sprite files, a
 * face for the game's letters, sound files -- or in Misc if none of them; a mod.txt's
 * "type = translations / visuals / audio / misc" puts it in that one only */
enum { MC_TRANSLATIONS, MC_VISUALS, MC_AUDIO, MC_MISC, MOD_CATS };
static const char *const MOD_CAT_NAME[MOD_CATS] = {"Translations", "Visuals", "Audio", "Misc"};
static int mods_cat;                                 /* the section open */
static int mods_from_root;                           /* a mod being added with the Mods page's Install MOD: no section chosen */

static int mod_in(const ModInfo *m, int cat) {
    if (m->type >= 0) return m->type == cat;
    if (cat == MC_TRANSLATIONS) return m->lines > 0 || m->edition;
    if (cat == MC_VISUALS) return m->sprites > 0 || m->faces > 0;
    if (cat == MC_AUDIO) return m->sounds > 0;
    return !m->lines && !m->sprites && !m->faces && !m->sounds && !m->edition;
}

/* a translation: a pack's lines, or an edition. One at a time */
static int mod_translates(const ModInfo *m) { return m->lines > 0 || m->edition; }

static int mod_type_of(const char *v) {
    static const char *const NAMES[MOD_CATS][3] = {{"translations", "translation", "language"},
                                                   {"visuals", "sprites", "graphics"},
                                                   {"audio", "sound", "music"}, {"misc", "other", "others"}};
    for (int c = 0; c < MOD_CATS; c++)
        for (int i = 0; i < 3; i++) if (!SDL_strcasecmp(v, NAMES[c][i])) return c;
    return -1;
}

/* a section's rows: Audio's switches for the music pack and the voice pack first, then its mods, then the row that
 * adds one */
enum { ROW_MOD, ROW_MUSIC, ROW_BVOX, ROW_SVOX, ROW_ADD };
typedef struct { int kind, mod; } ModRow;
static ModRow mod_rows[MODS_MAX + 4];
static int mod_nrows;

static void mods_rows(void) {
    mod_nrows = 0;
    if (mods_cat == MC_AUDIO) {
        mod_rows[mod_nrows++] = (ModRow){ROW_MUSIC, -1};
        mod_rows[mod_nrows++] = (ModRow){ROW_BVOX, -1};
        mod_rows[mod_nrows++] = (ModRow){ROW_SVOX, -1};
    }
    for (int k = 0; k < mod_count; k++)
        if (mod_in(&mod_list[k], mods_cat)) mod_rows[mod_nrows++] = (ModRow){ROW_MOD, k};
    mod_rows[mod_nrows++] = (ModRow){ROW_ADD, -1};
}

static int mod_is_on(const char *folder) {
    char list[340], key[80];
    snprintf(list, sizeof list, ";%s;", setting("mods.enabled"));
    snprintf(key, sizeof key, ";%s;", folder);
    return strstr(list, key) != NULL;
}

static void mods_scan(void) {
    char dir[1100];
    int count = 0;
    mod_count = 0;
    path_in_home(dir, sizeof dir, "mods");
    char **names = SDL_GlobDirectory(dir, "*", 0, &count);
    for (int i = 0; names && i < count && mod_count < MODS_MAX; i++) {
        char path[1300], txt[1400];
        SDL_PathInfo info;
        if (strpbrk(names[i], "/\\;") || strlen(names[i]) >= sizeof mod_list[0].folder) continue;
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_DIRECTORY) continue;
        ModInfo *m = &mod_list[mod_count++];
        memset(m, 0, sizeof *m);
        snprintf(m->folder, sizeof m->folder, "%s", names[i]);
        snprintf(m->name, sizeof m->name, "%s", names[i]);
        int n = 0;
        char **spr = SDL_GlobDirectory(path, "*.spr", SDL_GLOB_CASEINSENSITIVE, &n);
        m->sprites = spr ? n : 0;
        SDL_free(spr);
        n = 0;
        char **fc = SDL_GlobDirectory(path, "*.psivfont", SDL_GLOB_CASEINSENSITIVE, &n);
        m->faces = fc ? n : 0;                       /* a face in place of the game's letters (hdtext.h) */
        SDL_free(fc);
        static const char *const SOUNDS[] = {"*.wav", "*.ogg", "*.mp3", "*.flac"};
        for (size_t g = 0; g < SDL_arraysize(SOUNDS); g++) {
            int c = 0;
            char **s = SDL_GlobDirectory(path, SOUNDS[g], SDL_GLOB_CASEINSENSITIVE, &c);
            m->sounds += s ? c : 0;
            SDL_free(s);
        }
        m->type = -1;
        char pack[1300] = "", font[1300] = "";
        translation_find(path, pack, sizeof pack, font, sizeof font);
        if (pack[0]) {
            size_t len = 0;
            char *d = SDL_LoadFile(pack, &len);
            if (d) translate_is_pack(d, len, m->language, sizeof m->language, &m->lines);
            SDL_free(d);
            if (m->language[0]) memcpy(m->name, m->language, sizeof m->name);
        }
        snprintf(txt, sizeof txt, "%s/mod.txt", path);
        FILE *f = fopen(txt, "r");
        if (f) {
            char line[400];
            while (fgets(line, sizeof line, f)) {
                char *eq = strchr(line, '=');
                if (!eq) continue;
                *eq = 0;
                char *k = line, *v = eq + 1;
                while (*k == ' ' || *k == '\t') k++;
                for (char *e = k + strlen(k); e > k && (e[-1] == ' ' || e[-1] == '\t');) *--e = 0;
                while (*v == ' ' || *v == '\t') v++;
                for (char *e = v + strlen(v); e > v && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ');) *--e = 0;
                if (!strcmp(k, "name") && *v) snprintf(m->name, sizeof m->name, "%s", v);
                else if (!strcmp(k, "author")) snprintf(m->author, sizeof m->author, "%s", v);
                else if (!strcmp(k, "about")) snprintf(m->about, sizeof m->about, "%s", v);
                else if (!strcmp(k, "type")) m->type = mod_type_of(v);
                else if (!strcmp(k, "edition"))
                    for (int e = 0; e < (int)SDL_arraysize(EDITIONS); e++)
                        if (EDITIONS[e].cart >= 0 && !SDL_strcasecmp(v, EDITIONS[e].key)) m->edition = EDITIONS[e].cart;
            }
            fclose(f);
        }
        m->on = mod_is_on(m->folder);
    }
    SDL_free(names);
    int first = -1, more = 0;                        /* one translation at a time: psiv.ini naming more keeps the first */
    for (int k = 0; k < mod_count; k++)
        if (mod_list[k].on && mod_translates(&mod_list[k])) {
            if (first < 0) first = k;
            else { mod_list[k].on = 0; more = 1; }
        }
    if (more) {
        SDL_Log("mods: more than one translation was on: %s stays, the others are off", mod_list[first].folder);
        char list[340] = "";
        size_t len = 0;
        for (int j = 0; j < mod_count; j++)
            if (mod_list[j].on && len + strlen(mod_list[j].folder) + 2 < sizeof list)
                len += (size_t)snprintf(list + len, sizeof list - len, "%s%s", len ? ";" : "", mod_list[j].folder);
        save_setting_str("mods.enabled", list);
    }
}

/* The cartridge played in the USA one's place: an edition on in Mods, with its ROM made and its program in this build;
 * else the USA one. (Mods are Enhanced only) */
static int edition_on(void) {
    if (classic_mode()) return CART_USA;
    for (int k = 0; k < mod_count; k++) {
        char path[1100];
        int e = mod_list[k].edition;
        if (!mod_list[k].on || !e || !cart_available(e)) continue;
        path_in_home(path, sizeof path, rom_installed(e));
        if (file_exists(path)) return e;
    }
    return CART_USA;
}

/* an edition switched on or off (or Classic chosen): the cartridge in the USA one's place, played from now on -- its
 * ROM, its program, its saves */
static void edition_follow(void) {
    if (!rom_ready || rom_arg || psiv_cart == CART_JAPAN) return;
    int want = edition_on();
    if (want == psiv_cart) return;
    static uint8_t other[sizeof rom_buf];
    char path[1100], err[1500];
    uint32_t other_size = 0;
    int keep = rom_cart;
    path_in_home(path, sizeof path, rom_installed(want));
    if (!read_rom(path, other, &other_size, err, sizeof err) || rom_cart != want) {
        rom_cart = keep;
        SDL_Log("cartridge: %s can't be played: %s", path, err);
        return;
    }
    memcpy(rom_buf, other, other_size);
    rom_size = other_size;
    rom_take();
    continue_find();                                  /* that cartridge's saves */
    SDL_Log("cartridge: %s", cart_name(psiv_cart));
}

/* the mods that are on, written to psiv.ini and in force at once */
static void mods_save(void) {
    for (int i = 0; i < NSETTINGS; i++) {
        if (strcmp(settings[i].key, "mods.enabled")) continue;
        size_t len = 0;
        settings[i].value[0] = 0;
        for (int j = 0; j < mod_count; j++)
            if (mod_list[j].on && len + strlen(mod_list[j].folder) + 2 < sizeof settings[i].value)
                len += (size_t)snprintf(settings[i].value + len, sizeof settings[i].value - len, "%s%s", len ? ";" : "",
                                        mod_list[j].folder);
    }
    char path[1100];
    path_in_home(path, sizeof path, "psiv.ini");
    write_settings(path);
    apply_enhancements();
    edition_follow();                                /* (an edition on, or not any more: its cartridge) */
}

/* mod k on; one translation at a time, so a translation switches off any other: the first of those, if any */
static const char *mods_switch_on(int k) {
    static char other[64];
    other[0] = 0;
    if (k < 0 || k >= mod_count) return NULL;
    mod_list[k].on = 1;
    for (int j = 0; j < mod_count && mod_translates(&mod_list[k]); j++)
        if (j != k && mod_list[j].on && mod_translates(&mod_list[j])) {
            mod_list[j].on = 0;
            if (!other[0]) snprintf(other, sizeof other, "%s", mod_list[j].name);
        }
    mods_save();
    return other[0] ? other : NULL;
}

/* a mod on or off: the setting written, and in force at once */
static void mods_toggle(int k) {
    if (k < 0 || k >= mod_count || classic_mode()) return;
    if (mod_list[k].on) {
        mod_list[k].on = 0;
        mods_save();
    } else mods_switch_on(k);
    if (in_launcher) launcher_sfx(LOAD_OPEN_SFX, 350);
}

static void mods_scan(void);

/* ------------------------------------------------------------------ the menus' language
 * The flag at the launcher's top right (PsiLok, 2026-12-17: "make the UI support different languages ... a flag in
 * the main menu next to the discord icon"): the launcher, Settings and the game's own menus in one of these, from
 * tools/translate/lang/<code>.txt built in (ui_lang_data.h) -- or the player's own lang/<code>.txt in the home folder.
 * Drafts until native speakers have read them. Picking one switches on an installed translation of the game in it. */
typedef struct { const char *code, *name, *words; } Lang;
static const Lang LANGS[] = {                        /* (name: its own, never translated; words: how a mod names it) */
    {"en", "English", "english eng"},
    {"es", "Espa\xC3\xB1ol", "spanish espanol espa\xC3\xB1ol castellano es esp spa"},
    {"pt-BR", "Portugu\xC3\xAAs (Brasil)", "portugu brasil brazil ptbr pt-br pt br"},
    {"fr", "Fran\xC3\xA7" "ais", "french francais fran\xC3\xA7" "ais fr fra fre"},
    {"ja", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", "japanese nihongo \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E ja jp jpn"},
    {"zh", "\xE4\xB8\xAD\xE6\x96\x87", "chinese \xE4\xB8\xAD\xE6\x96\x87 \xE7\xAE\x80\xE4\xBD\x93 \xE7\xB9\x81\xE9\xAB\x94 "
                                            "\xE6\xB1\x89\xE5\x8C\x96 \xE6\xBC\xA2\xE5\x8C\x96 zh cn chs cht"},
    {"ru", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9", "russian \xD1\x83\xD1\x81\xD1\x81\xD0\xBA ru rus"},   /* (the middle of its name: in either case) */
};
#define N_LANGS (int)SDL_arraysize(LANGS)
static int ui_lang;                                  /* the one in use, in LANGS */
static int ui_lang_lines;                            /* ... its lines (0: English, or none) */
static int lang_open, lang_sel;                      /* the launcher's list of languages is up; the one highlighted */
static void load_cjk_font(void);

static int lang_index(const char *code) {
    for (int k = 0; k < N_LANGS; k++) if (!SDL_strcasecmp(code, LANGS[k].code)) return k;
    if (!SDL_strncasecmp(code, "pt", 2)) return 2;   /* (pt, pt-PT: the Brazilian is the nearest) */
    if (!SDL_strncasecmp(code, "zh", 2)) return 5;
    return 0;
}

/* the setting's language in force: its lines read -- the player's own file, else the one built in */
static void ui_lang_use(int k) {
    ui_lang = k >= 0 && k < N_LANGS ? k : 0;
    ui_lang_lines = 0;
    translate_ui_load(NULL, 0);
    if (ui_lang) {
        char rel[64], path[1100];
        snprintf(rel, sizeof rel, "lang/%s.txt", LANGS[ui_lang].code);
        path_in_home(path, sizeof path, rel);
        size_t n = 0;
        char *own = SDL_LoadFile(path, &n);
        if (own) {
            ui_lang_lines = translate_ui_load(own, n);
            SDL_free(own);
            SDL_Log("menus: %s, %d lines from %s", LANGS[ui_lang].code, ui_lang_lines, path);
        }
        for (int i = 0; !ui_lang_lines && UI_LANG_DATA[i].code; i++)
            if (!strcmp(UI_LANG_DATA[i].code, LANGS[ui_lang].code)) {
                ui_lang_lines = translate_ui_load(UI_LANG_DATA[i].text, strlen(UI_LANG_DATA[i].text));
                SDL_Log("menus: %s, %d lines", LANGS[ui_lang].code, ui_lang_lines);
            }
    }
    load_cjk_font();                                 /* (Chinese or Japanese: a font with their letters) */
}
static void ui_lang_apply(void) { ui_lang_use(lang_index(setting("ui.language"))); }

/* the language a translation is in, from its name, its folder's, its pack's language line -- or, a patch made into one
 * ("language = Patch"), from its letters; -1 if it can't be told */
static int lang_word_in(const char *text, const char *word) {
    size_t n = strlen(word);
    if (n > 3) {                                     /* a word: anywhere in it, in either case */
        for (const char *p = text; *p; p++) if (!SDL_strncasecmp(p, word, n)) return 1;
        return 0;
    }
    for (const char *p = text; *p;) {                /* a code: a whole word of its own */
        while (*p && !SDL_isalnum((unsigned char)*p)) p++;
        const char *e = p;
        while (*e && SDL_isalnum((unsigned char)*e)) e++;
        if (e > p && (size_t)(e - p) == n && !SDL_strncasecmp(p, word, n)) return 1;
        p = e;
    }
    return 0;
}
static int mod_lang(const ModInfo *m) {
    if (m->edition) return 0;                        /* (the editions are English) */
    const char *names[3] = {m->language, m->name, m->folder};
    for (int codes = 0; codes < 2; codes++)          /* (the words first: "Traducci\xC3\xB3n en espa\xC3\xB1ol" is no English for its "en") */
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < N_LANGS; k++) {
                char words[200], *save = NULL;
                snprintf(words, sizeof words, "%s", LANGS[k].words);
                for (char *w = SDL_strtok_r(words, " ", &save); w; w = SDL_strtok_r(NULL, " ", &save))
                    if ((strlen(w) <= 3) == codes && lang_word_in(names[i], w)) return k;
            }
    char dir[1100], rel[200], pack[1300] = "", font[1300] = "";
    snprintf(rel, sizeof rel, "mods/%s", m->folder);
    path_in_home(dir, sizeof dir, rel);
    translation_find(dir, pack, sizeof pack, font, sizeof font);
    size_t len = 0;
    char *d = pack[0] ? SDL_LoadFile(pack, &len) : NULL;
    if (!d) return -1;
    int count[N_LANGS] = {0}, han = 0;               /* the letters only each of them has */
    for (const char *p = d; *p;) {
        uint32_t c = (unsigned char)*p;
        int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (n == 2 && p[1]) c = (c & 31) << 6 | ((unsigned char)p[1] & 63);
        else if (n == 3 && p[1] && p[2]) c = (c & 15) << 12 | ((unsigned char)p[1] & 63) << 6 | ((unsigned char)p[2] & 63);
        for (int i = 0; i < n && *p; i++) p++;
        if (c == 0xE3 || c == 0xF5 || c == 0xC3 || c == 0xD5) count[2]++;                  /* ã õ */
        else if (c == 0xF1 || c == 0xD1 || c == 0xBF || c == 0xA1) count[1]++;             /* ñ ¿ ¡ */
        else if (c == 0xE8 || c == 0xF9 || c == 0x153 || c == 0xFB || c == 0xEE || c == 0xEB || c == 0xEF) count[3]++;
        else if (c >= 0x3040 && c <= 0x30FF) count[4]++;                                   /* kana */
        else if (c >= 0x4E00 && c <= 0x9FFF) han++;
        else if (c >= 0x400 && c <= 0x4FF) count[6]++;                                     /* Cyrillic */
    }
    SDL_free(d);
    if (han > 40 && count[4] < han / 20) count[5] = han;
    int best = -1;
    for (int k = 1; k < N_LANGS; k++) if (count[k] > 20 && (best < 0 || count[k] > count[best])) best = k;
    return best;
}

/* the mods read again, and the language of each translation among them (kept: a patch's is told from its letters) */
static signed char mod_lang_of[MODS_MAX];
static void lang_mods_read(void) {
    mods_scan();
    for (int j = 0; j < mod_count; j++) mod_lang_of[j] = (signed char)(mod_translates(&mod_list[j]) ? mod_lang(&mod_list[j]) : -1);
}

/* the installed translation in language k (the one on, if it is one), or -1 */
static int lang_mod(int k) {
    int found = -1;
    for (int j = 0; j < mod_count; j++)
        if (mod_lang_of[j] == k && mod_translates(&mod_list[j]) && (found < 0 || mod_list[j].on)) found = j;
    return found;
}

/* language k picked: the menus in it, and the game too where a translation in it is installed (English: a translation
 * in another language switched off). Enhanced only, as all mods are */
static void ui_lang_pick(int k) {
    if (k < 0 || k >= N_LANGS) return;
    save_setting_str("ui.language", LANGS[k].code);
    ui_lang_apply();
    if (classic_mode()) return;
    lang_mods_read();
    if (k == 0) {
        int changed = 0;
        for (int j = 0; j < mod_count; j++)
            if (mod_list[j].on && mod_translates(&mod_list[j]) && mod_lang_of[j] > 0) { mod_list[j].on = 0; changed = 1; }
        if (changed) mods_save();
        return;
    }
    int j = lang_mod(k);
    if (j >= 0 && !mod_list[j].on) mods_switch_on(j);
}

/* the list of languages up (its highlight on the one in use), or away */
static void lang_list(int open) {
    lang_open = open;
    if (open) { lang_sel = ui_lang; lang_mods_read(); }
    load_cjk_font();                                 /* (their names: 日本語, 中文) */
}
static void lang_input(int up, int down, int ok, int back) {
    if (up) lang_sel = (lang_sel + N_LANGS - 1) % N_LANGS;
    if (down) lang_sel = (lang_sel + 1) % N_LANGS;
    if (ok) { ui_lang_pick(lang_sel); lang_list(0); launcher_sfx(LOAD_OPEN_SFX, 350); }
    else if (back) lang_list(0);
}

/* The first start -- no language chosen yet, no ROM installed -- opens on a screen of its own (PsiLok, 2026-12-17:
 * "open a Language selection screen for first timers, followed by installing the rom"): the languages first, the
 * screen itself in the one highlighted as it moves (the system's own highlighted to begin with); then, if no ROM was
 * found beside the program, what the ROM is and a button to choose it. Later: the launcher as before, its Start game
 * asking for the ROM. */
static int welcome_first;                            /* this start is the first (main, before the ROM is looked for) */
static int welcome_step;                             /* 1: the languages, 2: the ROM */
static int welcome_open;                             /* the ROM just chosen there: the launcher's opening, now it can be drawn */
static int system_lang(void) {                       /* the system's first language we have, in LANGS (0: none) */
    int n = 0, k = 0;
    SDL_Locale **l = SDL_GetPreferredLocales(&n);
    for (int i = 0; l && i < n && !k; i++)
        if (l[i] && l[i]->language)
            for (int j = 1; j < N_LANGS && !k; j++)
                if (!SDL_strncasecmp(l[i]->language, LANGS[j].code, 2)) k = j;
    SDL_free(l);
    return k;
}
static void welcome_done(void) {
    welcome_step = 0;
    menu_screen = MENU_LAUNCHER;
    continue_find();
    menu_sel = launch_first();
    load_cjk_font();                                 /* (the names of the languages no longer shown) */
    launcher_sfx(LOAD_OPEN_SFX, 350);
}
static void welcome_input(int up, int down, int ok, int back) {
    if (welcome_step == 1) {
        if (up) menu_sel = (menu_sel + N_LANGS - 1) % N_LANGS;
        if (down) menu_sel = (menu_sel + 1) % N_LANGS;
        if (ok && menu_sel >= 0 && menu_sel < N_LANGS) {
            ui_lang_pick(menu_sel);
            if (rom_ready) { welcome_done(); welcome_open = 1; }   /* (one beside the program, installed at the start) */
            else { welcome_step = 2; menu_sel = 0; }
        }
        return;
    }
    if (up || down) menu_sel = menu_sel == 0 ? 1 : 0;
    if (back || (ok && menu_sel == 2)) {             /* (2: the flag on the panel) back to the languages */
        welcome_step = 1;
        menu_sel = ui_lang;
        load_cjk_font();
        return;
    }
    if (!ok) return;
    if (menu_sel == 1) { welcome_done(); return; }   /* Later */
    welcome_rom_quiet = 1;                           /* Choose the ROM file: this screen has said what it is */
    int got = pick_rom(rom_buf, &rom_size, -1);
    welcome_rom_quiet = 0;
    if (got) { rom_take(); welcome_done(); welcome_open = 1; }
}

/* A folder's name in mods/ from any name: letters and digits in lower case, a '-' for anything else */
static void mods_slug(const char *s, char *slug, size_t n, const char *fallback) {
    size_t k = 0;
    for (const char *c = s; *c && k + 8 < n; c++) {
        unsigned char ch = (unsigned char)*c;
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) slug[k++] = (char)ch;
        else if (ch >= 'A' && ch <= 'Z') slug[k++] = (char)(ch - 'A' + 'a');
        else if (k && slug[k - 1] != '-') slug[k++] = '-';
    }
    while (k && slug[k - 1] == '-') k--;
    slug[k] = 0;
    if (!k) snprintf(slug, n, "%s", fallback);
}

/* the file's name without its folder; in `bare` without its ending too */
static const char *base_name(const char *path, char *bare, size_t n) {
    const char *base = path;
    for (const char *c = path; *c; c++) if (*c == '/' || *c == '\\') base = c + 1;
    snprintf(bare, n, "%s", base);
    char *dot = strrchr(bare, '.');
    if (dot && dot != bare) *dot = 0;
    return base;
}

/* the section page with mod k (the one open, or the first it is in), its row lit */
static void mods_show(int k) {
    if (k < 0 || k >= mod_count) return;
    if (!mod_in(&mod_list[k], mods_cat))
        for (int c = 0; c < MOD_CATS; c++)
            if (mod_in(&mod_list[k], c)) { mods_cat = c; break; }
    menu_screen = MENU_MODS_LIST;
    mods_rows();
    for (int i = 0; i < mod_nrows; i++)
        if (mod_rows[i].kind == ROW_MOD && mod_rows[i].mod == k) menu_sel = i;
}

/* which section a mod goes in, asked: Install MOD found nothing in it that says (PsiLok, 2026-12-04: "it will auto
 * categorize itself (if it can't, prompt the user where it should go)"). Misc if no answer */
static int mods_ask_section(const char *name) {
    char text[600];
    snprintf(text, sizeof text, "Where does %s go?\n\nIt holds nothing the launcher knows the section of (a translation, "
             "sprites, a face for the game's letters, sounds). Choose one; it can be moved later in its mod.txt (type = ...).", name);
    SDL_Log("ask: %s", text);
    if (no_dialogs || test_patch) return MC_MISC;
    char *w = message_wrapped(text);
    const SDL_MessageBoxButtonData buttons[MOD_CATS] = {
        {0, MC_TRANSLATIONS, "Translations"}, {0, MC_VISUALS, "Visuals"}, {0, MC_AUDIO, "Audio"},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, MC_MISC, "Misc"}};
    const SDL_MessageBoxData box = {SDL_MESSAGEBOX_INFORMATION, window, "Phantasy Star IV", w ? w : text, MOD_CATS, buttons, NULL};
    int hit = MC_MISC;
    if (!SDL_ShowMessageBox(&box, &hit) || hit < 0 || hit >= MOD_CATS) hit = MC_MISC;
    free(w);
    return hit;
}

/* a mod's section, written in its mod.txt ("type = ...") */
static void mods_set_type(const char *folder, int cat) {
    static const char *const KEY[MOD_CATS] = {"translations", "visuals", "audio", "misc"};
    char rel[200], path[1100];
    snprintf(rel, sizeof rel, "mods/%s/mod.txt", folder);
    path_in_home(path, sizeof path, rel);
    size_t n = 0;
    char *old = SDL_LoadFile(path, &n);
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "%stype = %s\n", old && n && old[n - 1] != '\n' ? "\n" : "", KEY[cat]);
        fclose(f);
    }
    SDL_free(old);
    SDL_Log("mods: %s goes in %s", folder, MOD_CAT_NAME[cat]);
}

/* A mod just put in mods/: switched on (any other translation off), shown and said so */
static void mods_added(const char *folder, const char *what, const char *more) {
    char msg[2400], extra[400] = "";
    mods_scan();
    int k = -1;
    for (int i = 0; i < mod_count; i++) if (!strcmp(mod_list[i].folder, folder)) k = i;
    if (k < 0) return;
    {   /* nothing in it says where it goes: asked (Install MOD), else the section it was added in */
        const ModInfo *m = &mod_list[k];
        if (m->type < 0 && !m->lines && !m->sprites && !m->faces && !m->sounds && !m->edition) {
            int cat = mods_from_root ? mods_ask_section(m->name) : mods_cat;
            if (cat != MC_MISC) {
                mods_set_type(folder, cat);
                mods_scan();
                for (int i = 0; i < mod_count; i++) if (!strcmp(mod_list[i].folder, folder)) k = i;
            }
        }
    }
    const char *other = mods_switch_on(k);
    mods_show(k);
    size_t e = 0;
    if (other) e += (size_t)snprintf(extra + e, sizeof extra - e, "\n\n%s is off now: one translation at a time.", other);
    if (classic_mode())
        e += (size_t)snprintf(extra + e, sizeof extra - e, "\n\nMods are off in Classic: set Mode to Enhanced to see it.");
    else if (mod_list[k].lines && !SDL_strcasecmp(setting("enhance.text"), "original"))
        e += (size_t)snprintf(extra + e, sizeof extra - e, "\n\nIt shows with Text: Modern (Settings).");
    if (mod_list[k].lines && psiv_cart != CART_USA && e < sizeof extra)
        snprintf(extra + e, sizeof extra - e, "\n\nIt's for the USA cartridge: switch Start game to USA to see it.");
    char size[80] = "";
    if (mod_list[k].lines)
        snprintf(size, sizeof size, ": %d line%s", mod_list[k].lines, mod_list[k].lines == 1 ? "" : "s");
    else if (mod_list[k].sprites)
        snprintf(size, sizeof size, ": %d sprite file%s", mod_list[k].sprites, mod_list[k].sprites == 1 ? "" : "s");
    else if (mod_list[k].faces)
        snprintf(size, sizeof size, ": %d face%s for the game's letters", mod_list[k].faces, mod_list[k].faces == 1 ? "" : "s");
    snprintf(msg, sizeof msg, "%s %s%s, in %s.%s%s", mod_list[k].name, what, size, MOD_CAT_NAME[mods_cat], more ? more : "", extra);
    SDL_Log("mods: %s %s (%s, %d lines)", folder, what, mod_list[k].language, mod_list[k].lines);
    message(SDL_MESSAGEBOX_INFORMATION, msg, window);
}

/* A patch that makes an edition: the ROM it makes kept (rom/psiv-rt.bin), and a mod in Translations standing for it,
 * switched on. 1 if it is one (made, or said why not); 0 if not -- its words are read into a pack, as any patch's */
static int mods_add_edition(const char *base, const uint8_t *us, uint32_t us_size, const void *patch, size_t plen) {
    char err[600], msg[1600], path[1100], dir[1100], rel[200], folder[64] = "";
    uint32_t made_size = 0;
    uint8_t *made = malloc(0x800000);
    int cart = -1;
    if (made && ipsimport_apply(us, us_size, patch, plen, made, 0x800000, &made_size, err, sizeof err))
        cart = cart_identify(made, made_size);
    int e = edition_index(cart);
    if (e < 0 || !cart_available(cart)) { free(made); return 0; }
    path_in_home(path, sizeof path, "rom");
    SDL_CreateDirectory(path);
    path_in_home(path, sizeof path, rom_installed(cart));
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(made, 1, made_size, f) == made_size;
    if (f && fclose(f)) ok = 0;
    free(made);
    if (!ok) {
        snprintf(msg, sizeof msg, "%s makes the %s, but it couldn't be written to:\n%s", base, EDITIONS[e].name, path);
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return 1;
    }
    mods_scan();                                     /* its mod: the one there for it already, or a folder of its own */
    for (int k = 0; k < mod_count && !folder[0]; k++)
        if (mod_list[k].edition == cart) snprintf(folder, sizeof folder, "%s", mod_list[k].folder);
    for (int i = 1; !folder[0]; i++) {
        char name[64];
        if (i == 1) snprintf(name, sizeof name, "%s", EDITIONS[e].folder);
        else snprintf(name, sizeof name, "%s-%d", EDITIONS[e].folder, i);
        snprintf(rel, sizeof rel, "mods/%s", name);
        path_in_home(dir, sizeof dir, rel);
        if (!file_exists(dir)) snprintf(folder, sizeof folder, "%s", name);
    }
    snprintf(rel, sizeof rel, "mods/%s", folder);
    path_in_home(dir, sizeof dir, rel);
    path_in_home(path, sizeof path, "mods");
    SDL_CreateDirectory(path);
    SDL_CreateDirectory(dir);
    snprintf(path, sizeof path, "%s/mod.txt", dir);
    f = fopen(path, "w");
    ok = f != NULL;
    if (f) {
        fprintf(f, "name = %s\nauthor = %s\nabout = Their whole game, made from %s: yours to play, not to share.\n"
                   "type = translations\nedition = %s\n", EDITIONS[e].name, EDITIONS[e].by, base, EDITIONS[e].key);
        if (fclose(f)) ok = 0;
    }
    if (!ok) {
        snprintf(msg, sizeof msg, "Its mod couldn't be written to %s.", dir);
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return 1;
    }
    SDL_Log("mods: %s makes %s: %s, its mod mods/%s", base, cart_name(cart), rom_installed(cart), folder);
    mods_added(folder, "is installed and on",
               "\n\nStart game plays it: their whole game, with its own saves. The port's additions work in it, "
               "with their names in the modern menus; their words keep their own letters, and the scene voices and "
               "journal notes, made for the USA script, stay off."
               "\n\nTheirs: yours to play, not to share.");
    return 1;
}

/* Add a translation patch: a fan translation's .ips for the USA ROM, read with the player's own ROM into a translation
 * pack in mods/ (ipsimport.h): its dialogue wherever the patch put it, its names and messages, the letters it added.
 * The pack is the patch's translators' work: it says so, and stays the player's. On once made. */
static void mods_add_patch(const char *picked, const void *patch, size_t plen) {
    static uint8_t us_buf[0x400000];
    const uint8_t *us = NULL;
    uint32_t us_size = 0;
    char path[1100], msg[2000];
    if (rom_ready && psiv_cart == CART_USA) { us = rom_buf; us_size = rom_size; }
    else {                                           /* (playing the Japanese cartridge: the USA one, read aside) */
        char err[1500];
        int keep = rom_cart;
        path_in_home(path, sizeof path, rom_installed(CART_USA));
        if (file_exists(path) && read_rom(path, us_buf, &us_size, err, sizeof err) && rom_cart == CART_USA) us = us_buf;
        rom_cart = keep;
    }
    if (!us) {
        message(SDL_MESSAGEBOX_INFORMATION, "Translation patches are made for Phantasy Star IV (USA). Install that ROM first: "
                "Start game asks for it (with both, its row switches between them).", window);
        return;
    }
    char name[64], slug[48];                         /* its name: the file's, without its folder and ending */
    const char *base = base_name(picked, name, sizeof name);
    if (mods_add_edition(base, us, us_size, patch, plen)) return;   /* (an edition: its whole game) */
    mods_slug(name, slug, sizeof slug, "patch");
    int jp = ipsimport_for_japanese(patch, plen);    /* (the Russian translation, whose file is called 0_.ips) */
    if (jp) {
        snprintf(name, sizeof name, "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9 \xD0\xBF\xD0\xB5\xD1\x80\xD0\xB5\xD0\xB2\xD0\xBE\xD0\xB4");
        snprintf(slug, sizeof slug, "russian");
    }
    char *pack = NULL, err[600];
    size_t pack_len = 0;
    IpsReport rep;
    int n = ipsimport_make(us, us_size, patch, plen, name, base, &pack, &pack_len, &rep, err, sizeof err);
    if (!n) {
        snprintf(msg, sizeof msg, "%s\n\n%s", base, err);
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return;
    }
    char dir[1100], rel[200], folder[64];
    for (int i = 1;; i++) {                          /* a folder of its own: name, name-2 ... */
        if (i == 1) snprintf(folder, sizeof folder, "%s", slug);
        else snprintf(folder, sizeof folder, "%s-%d", slug, i);
        snprintf(rel, sizeof rel, "mods/%s", folder);
        path_in_home(dir, sizeof dir, rel);
        if (!file_exists(dir)) break;
    }
    path_in_home(path, sizeof path, "mods");
    SDL_CreateDirectory(path);
    SDL_CreateDirectory(dir);
    snprintf(path, sizeof path, "%s/psiv-%s.txt", dir, slug);
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(pack, 1, pack_len, f) == pack_len;
    if (f) fclose(f);
    free(pack);
    snprintf(path, sizeof path, "%s/mod.txt", dir);
    f = ok ? fopen(path, "w") : NULL;
    if (f) {
        fprintf(f, "name = %s\nauthor = the patch's translators\nabout = Made from %s: theirs, yours to play, not to share.\n",
                name, base);
        fclose(f);
    }
    if (!ok || !f) {
        snprintf(msg, sizeof msg, "The pack couldn't be written to %s.", dir);
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return;
    }
    char about[1400];
    ipsimport_describe(&rep, about, sizeof about);
    snprintf(msg, sizeof msg, "\n\n%s\n\nIts translators' words: yours to play, not to share.", about);
    SDL_Log("mods: patch %s -> %s (%d entries): %s", base, dir, n, about);
    mods_added(folder, "is made from the patch and on", msg);
}

/* a file from a zip kept if it is one a mod uses: a pack, a font, sprites, its notes and licence */
static int mods_keeps(const char *name) {
    static const char *const KEEP[] = {".txt", ".ttf", ".otf", ".ttc", ".spr", ".md"};
    const char *dot = strrchr(name, '.');
    if (!dot) return 1;                              /* (LICENSE, NOTICE, README) */
    for (size_t i = 0; i < SDL_arraysize(KEEP); i++) if (!SDL_strcasecmp(dot, KEEP[i])) return 1;
    return 0;
}

typedef struct {
    char prefix[300], language[64], dir[1100];       /* the folder in the zip that holds the mod; where it goes */
    int found, depth, lines, files, failed;
} ZipMod;

/* the zip's mod nearest its top: the folder holding a translation pack (a .txt the translators' tools made), a
 * mod.txt or sprite files */
static int zip_find_pack(const char *name, size_t nlen, const uint8_t *data, size_t size, void *ud) {
    ZipMod *z = ud;
    char path[300], lang[64] = "";
    if (nlen >= sizeof path) return 1;
    memcpy(path, name, nlen);
    path[nlen] = 0;
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/'), *file = slash ? slash + 1 : path;
    if (!dot || (slash && dot < slash)) return 1;
    int lines = 0, depth = 0, mod_txt = !SDL_strcasecmp(file, "mod.txt");
    int pack = !mod_txt && !SDL_strcasecmp(dot, ".txt") && translate_is_pack((const char *)data, size, lang, sizeof lang, &lines)
               && lines > 0;
    if (!pack && !mod_txt && SDL_strcasecmp(dot, ".spr")) return 1;
    for (const char *c = path; *c; c++) depth += *c == '/';
    size_t keep = slash ? (size_t)(slash - path) + 1 : 0;
    if (!z->found || depth < z->depth) {
        z->found = 1;
        z->depth = depth;
        z->lines = 0;
        z->language[0] = 0;
        memcpy(z->prefix, path, keep);
        z->prefix[keep] = 0;
    }
    if (pack && !z->lines && keep == strlen(z->prefix) && !memcmp(path, z->prefix, keep)) {
        z->lines = lines;
        snprintf(z->language, sizeof z->language, "%s", lang);
    }
    return 1;
}

/* the files beside that pack, into the mod's folder (none from folders deeper in, none named with a path) */
static int zip_put(const char *name, size_t nlen, const uint8_t *data, size_t size, void *ud) {
    ZipMod *z = ud;
    size_t pl = strlen(z->prefix);
    char rest[200], out[1400];
    if (nlen <= pl || memcmp(name, z->prefix, pl) || nlen - pl >= sizeof rest) return 1;
    memcpy(rest, name + pl, nlen - pl);
    rest[nlen - pl] = 0;
    if (strpbrk(rest, "/\\:") || rest[0] == '.' || !mods_keeps(rest)) return 1;
    snprintf(out, sizeof out, "%s/%s", z->dir, rest);
    if (SDL_SaveFile(out, data, size)) z->files++;
    else z->failed++;
    return 1;
}

/* a folder in mods/ for a translation: `want`, or the one there already if it holds the same language (then 1: an
 * update), else want-2 ... */
static int mods_folder_for(const char *want, const char *language, char *folder, size_t fn, char *dir, size_t dn) {
    for (int i = 1;; i++) {
        char rel[200];
        if (i == 1) snprintf(folder, fn, "%s", want);
        else snprintf(folder, fn, "%s-%d", want, i);
        snprintf(rel, sizeof rel, "mods/%s", folder);
        path_in_home(dir, dn, rel);
        if (!file_exists(dir)) return 0;
        char pack[1300] = "", font[1300] = "", lang[64] = "";
        translation_find(dir, pack, sizeof pack, font, sizeof font);
        if (pack[0]) {
            size_t len = 0;
            char *d = SDL_LoadFile(pack, &len);
            if (d) translate_is_pack(d, len, lang, sizeof lang, NULL);
            SDL_free(d);
        }
        if (pack[0] ? !strcmp(lang, language) : !language[0]) return 1;      /* (the same mod: an update) */
    }
}

/* a fan translation's patch in a zip (.ips or .bps), nearest its top: its name, and the zip's biggest file (the room
 * to unpack any of them) */
typedef struct { char name[300]; int depth; size_t size, biggest; } ZipPatch;

static int zip_find_patch(const char *name, size_t nlen, size_t size, void *ud) {
    ZipPatch *z = ud;
    char path[300];
    if (size > z->biggest) z->biggest = size;
    if (nlen >= sizeof path) return 1;
    memcpy(path, name, nlen);
    path[nlen] = 0;
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    if (!dot || (slash && dot < slash) || (SDL_strcasecmp(dot, ".ips") && SDL_strcasecmp(dot, ".bps"))) return 1;
    int depth = 0;
    for (const char *c = path; *c; c++) depth += *c == '/';
    if (z->name[0] && depth >= z->depth) return 1;
    snprintf(z->name, sizeof z->name, "%s", path);
    z->depth = depth;
    z->size = size;
    return 1;
}

typedef struct { const char *want; uint8_t *data; size_t n; } ZipTake;

static int zip_take(const char *name, size_t nlen, const uint8_t *data, size_t size, void *ud) {
    ZipTake *k = ud;
    if (strlen(k->want) != nlen || memcmp(name, k->want, nlen)) return 1;
    k->data = malloc(size ? size : 1);
    if (k->data) {
        memcpy(k->data, data, size);
        k->n = size;
    }
    return 0;
}

/* the patch in a zip read into a mod (mods_add_patch): 1 if it had one */
static int mods_add_zipped_patch(const uint8_t *data, size_t n) {
    ZipPatch zp;
    memset(&zp, 0, sizeof zp);
    if (unzip_names(data, n, zip_find_patch, &zp) <= 0 || !zp.name[0] || zp.biggest > ((size_t)256 << 20)) return 0;
    uint8_t *buf = malloc(zp.biggest ? zp.biggest : 1);
    ZipTake take = {zp.name, NULL, 0};
    char err[300] = "";
    if (buf) unzip_each(data, n, buf, zp.biggest ? zp.biggest : 1, zip_take, &take, err, sizeof err);
    free(buf);
    if (!take.data) return 0;
    mods_add_patch(zp.name, take.data, take.n);
    free(take.data);
    return 1;
}

/* A mod the player downloaded: a .zip or .7z (a translation pack, with its font and licence beside it; a Sprite Workshop
 * mod; a fan translation's patch) or a translation pack alone */
static void mods_add_pack(const char *picked, const uint8_t *data, size_t n) {
    char bare[200], want[48], folder[64], msg[1600], err[300] = "";
    const char *base = base_name(picked, bare, sizeof bare);
    ZipMod z;
    memset(&z, 0, sizeof z);
    int zipped = unzip_is_zip(data, n);
    size_t cap = (size_t)64 << 20;
    uint8_t *buf = zipped ? malloc(cap) : NULL;
    if (zipped) {
        if (!buf || unzip_each(data, n, buf, cap, zip_find_pack, &z, err, sizeof err) < 0 || !z.found) {
            free(buf);
            if (mods_add_zipped_patch(data, n)) return;
            snprintf(msg, sizeof msg, "%s\n\n%s", base, err[0] ? err : "There's nothing in it the launcher can add: a "
                     "translation pack (a .txt made with the translators' tools), a fan translation's patch (.ips, .bps), "
                     "sprite files (.spr), a music pack or the voice pack.");
            message(SDL_MESSAGEBOX_ERROR, msg, window);
            return;
        }
    } else if (!translate_is_pack((const char *)data, n, z.language, sizeof z.language, &z.lines) || z.lines <= 0) {
        z.found = 0;
        snprintf(msg, sizeof msg, "%s\n\nThis isn't a translation: a pack (.txt, .zip or .7z) or a fan translation's patch (.ips, .bps).",
                 base);
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return;
    }
    char from[300], dir[1100];                       /* its folder: the one it has in the zip, else the file's name */
    snprintf(from, sizeof from, "%s", z.prefix);
    size_t fl = strlen(from);
    if (fl && from[fl - 1] == '/') from[--fl] = 0;
    const char *last = strrchr(from, '/');
    mods_slug(fl ? (last ? last + 1 : from) : bare, want, sizeof want, z.lines ? "translation" : "mod");
    path_in_home(dir, sizeof dir, "mods");
    SDL_CreateDirectory(dir);
    int update = mods_folder_for(want, z.language, folder, sizeof folder, z.dir, sizeof z.dir);
    SDL_CreateDirectory(z.dir);
    if (zipped) {
        unzip_each(data, n, buf, cap, zip_put, &z, err, sizeof err);
        free(buf);
    } else {
        char out[1400];
        snprintf(out, sizeof out, "%s/%s", z.dir, SDL_strcasecmp(base, "mod.txt") && mods_keeps(base) ? base : "pack.txt");
        if (SDL_SaveFile(out, data, n)) z.files++;
        else z.failed++;
    }
    if (z.failed || !z.files) {
        snprintf(msg, sizeof msg, "%s couldn't be put in %s (%s).", base, z.dir, SDL_GetError());
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return;
    }
    SDL_Log("mods: %s -> %s (%d file%s)", base, z.dir, z.files, z.files == 1 ? "" : "s");
    mods_added(folder, update ? "is updated and on" : "is in and on", NULL);
}

/* A music pack: a .zip of song files (8F.wav: a song's ID; or any name music.ini gives) and its music.ini (music.h),
 * unpacked into the music folder; files of the same name there are replaced */
typedef struct { char prefix[300], dir[1100]; int found, depth, files, failed; size_t biggest; } ZipMusic;

static int song_file(const char *file) {
    const char *dot = strrchr(file, '.');
    if (!dot || SDL_strcasecmp(dot, ".wav") || dot - file != 2) return 0;
    char *e;
    long id = strtol(file, &e, 16);
    return e == dot && id >= JUKEBOX_FIRST && id < JUKEBOX_FIRST + JUKEBOX_N;
}

static int zip_find_music(const char *name, size_t nlen, size_t size, void *ud) {
    ZipMusic *z = ud;
    char path[300];
    if (nlen >= sizeof path) return 1;
    memcpy(path, name, nlen);
    path[nlen] = 0;
    if (size > z->biggest) z->biggest = size;
    const char *slash = strrchr(path, '/'), *file = slash ? slash + 1 : path;
    if (SDL_strcasecmp(file, "music.ini") && !song_file(file)) return 1;
    int depth = 0;
    for (const char *c = path; *c; c++) depth += *c == '/';
    if (z->found && depth >= z->depth) return 1;
    z->found = 1;
    z->depth = depth;
    size_t keep = slash ? (size_t)(slash - path) + 1 : 0;
    memcpy(z->prefix, path, keep);
    z->prefix[keep] = 0;
    return 1;
}

static int zip_put_music(const char *name, size_t nlen, const uint8_t *data, size_t size, void *ud) {
    ZipMusic *z = ud;
    size_t pl = strlen(z->prefix);
    char rest[200], out[1400];
    if (nlen <= pl || memcmp(name, z->prefix, pl) || nlen - pl >= sizeof rest) return 1;
    memcpy(rest, name + pl, nlen - pl);
    rest[nlen - pl] = 0;
    const char *dot = strrchr(rest, '.');
    if (strpbrk(rest, "/\\:") || rest[0] == '.' || !dot) return 1;
    if (SDL_strcasecmp(dot, ".wav") && SDL_strcasecmp(dot, ".ini") && SDL_strcasecmp(dot, ".txt") && SDL_strcasecmp(dot, ".md"))
        return 1;
    snprintf(out, sizeof out, "%s/%s", z->dir, rest);
    if (SDL_SaveFile(out, data, size)) z->files++;
    else z->failed++;
    return 1;
}

static void jukebox_find_files(void);

/* the music pack in the zip, if it is one, into the music folder: 1 (msg says so), 0 (msg says why), -1: not one */
static int music_install(const char *picked, const uint8_t *data, size_t n, char *msg, size_t mn) {
    ZipMusic z;
    memset(&z, 0, sizeof z);
    if (unzip_names(data, n, zip_find_music, &z) < 0 || !z.found) return -1;
    char err[300] = "";
    size_t cap = z.biggest ? z.biggest : 1;
    if (cap > ((size_t)1 << 30)) {
        snprintf(msg, mn, "The music pack holds a file too big to unpack (over 1 GB).");
        return 0;
    }
    uint8_t *buf = malloc(cap);
    if (!buf) {
        snprintf(msg, mn, "There isn't the memory free to unpack the music pack.");
        return 0;
    }
    path_in_home(z.dir, sizeof z.dir, "music");
    SDL_CreateDirectory(z.dir);
    int r = unzip_each(data, n, buf, cap, zip_put_music, &z, err, sizeof err);
    free(buf);
    if (r < 0 || z.failed || !z.files) {
        snprintf(msg, mn, "The music pack couldn't be put in %s (%s).", z.dir, err[0] ? err : SDL_GetError());
        return 0;
    }
    save_setting_str("enhance.custom_music", "on");
    apply_enhancements();
    jukebox_find_files();
    SDL_Log("mods: music pack %s -> %s (%d files, %d songs)", picked, z.dir, z.files, jukebox_files);
    snprintf(msg, mn, "The music pack is in and on: %d of the game's songs play from it.%s", jukebox_files,
             classic_mode() ? "\n\nMods are off in Classic: set Mode to Enhanced to hear it." : "");
    return 1;
}

/* the takes in battle a folder of takes holds */
static int takes_battle_count(const char *who) {
    char rel[200], dir[1300];
    int count = 0;
    snprintf(rel, sizeof rel, "voices/takes/%s/battle", who);
    path_in_home(dir, sizeof dir, rel);
    char **f = SDL_GlobDirectory(dir, "*.wav", SDL_GLOB_CASEINSENSITIVE, &count);
    SDL_free(f);
    return f ? count : 0;
}

/* the voice pack (voicepack_install), its switches on, and said so; or a .zip of takes of your own */
static void mods_add_voices(const char *path) {
    char msg[1600], who[80] = "";
    int pages = voicepack_install(path, msg, sizeof msg, who, sizeof who);
    if (pages <= 0) {
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return;
    }
    save_setting_str("enhance.voices", "on");
    save_setting_str("enhance.scene_voices", "on");
    apply_enhancements();
    mods_cat = MC_AUDIO;
    menu_screen = MENU_MODS_LIST;
    mods_rows();
    menu_sel = 2;                                    /* (Scene voices) */
    if (who[0]) {
        int own = scenevox_own(), battle = takes_battle_count(who);
        snprintf(msg, sizeof msg, "Your takes are in (voices/takes/%s): %d page%s of the story in your voice, %d take%s in battle.\n\n"
                 "They play where you have a line, the voice pack's placeholders elsewhere. Scene voices and Battle voices, here, "
                 "switch them off and on.%s", who, own, own == 1 ? "" : "s", battle, battle == 1 ? "" : "s",
                 classic_mode() ? "\n\nMods are off in Classic: set Mode to Enhanced to hear them." : "");
        message(SDL_MESSAGEBOX_INFORMATION, msg, window);
        return;
    }
    snprintf(msg, sizeof msg, "The voice pack is in and on: %d page%s of the story voiced%s.\n\nBattle voices and Scene "
             "voices, here, switch them off and on.%s", pages, pages == 1 ? "" : "s",
             battlevox_count() > 0 ? ", and the party's voices in battle" : "",
             classic_mode() ? "\n\nMods are off in Classic: set Mode to Enhanced to hear them." : "");
    message(SDL_MESSAGEBOX_INFORMATION, msg, window);
    voice_quip();
}

/* The opening film (a download of its own since 0.9.1: opening.film, opening.cues, opening.wav, opening.over in a .zip) into the
 * opening folder, its files of the same name replaced: then Start game offers the Cinematic opening, and the launcher
 * plays it left idle. Its pictures hold none of the game's art: the logo, the cards, the people are drawn from your ROM */
typedef struct { char prefix[300], dir[1100]; int found, files, failed; size_t biggest; } ZipFilm;
static int zip_find_film(const char *name, size_t nlen, size_t size, void *ud) {
    ZipFilm *z = ud;
    char path[300];
    if (nlen >= sizeof path) return 1;
    memcpy(path, name, nlen);
    path[nlen] = 0;
    if (size > z->biggest) z->biggest = size;
    const char *slash = strrchr(path, '/'), *file = slash ? slash + 1 : path;
    if (z->found || SDL_strcasecmp(file, "opening.film")) return 1;
    z->found = 1;
    size_t keep = (size_t)(file - path);
    memcpy(z->prefix, path, keep);
    z->prefix[keep] = 0;
    return 1;
}
static int zip_put_film(const char *name, size_t nlen, const uint8_t *data, size_t size, void *ud) {
    ZipFilm *z = ud;
    size_t pl = strlen(z->prefix);
    char rest[200], out[1400];
    if (nlen <= pl || memcmp(name, z->prefix, pl) || nlen - pl >= sizeof rest) return 1;
    memcpy(rest, name + pl, nlen - pl);
    rest[nlen - pl] = 0;
    if (SDL_strcasecmp(rest, "opening.film") && SDL_strcasecmp(rest, "opening.cues") && SDL_strcasecmp(rest, "opening.wav") &&
        SDL_strcasecmp(rest, "opening.over") && SDL_strcasecmp(rest, "README.txt"))
        return 1;
    snprintf(out, sizeof out, "%s/%s", z->dir, rest);
    if (SDL_SaveFile(out, data, size)) z->files++;
    else z->failed++;
    return 1;
}
static int film_install(const char *picked, const uint8_t *data, size_t n, char *msg, size_t mn) {
    ZipFilm z;
    memset(&z, 0, sizeof z);
    if (unzip_names(data, n, zip_find_film, &z) < 0 || !z.found) return -1;
    if (z.biggest > ((size_t)1 << 30)) { snprintf(msg, mn, "The opening film holds a file too big to unpack (over 1 GB)."); return 0; }
    uint8_t *buf = malloc(z.biggest ? z.biggest : 1);
    if (!buf) { snprintf(msg, mn, "There isn't the memory free to unpack the opening film."); return 0; }
    char err[300] = "";
    path_in_home(z.dir, sizeof z.dir, "opening");
    SDL_CreateDirectory(z.dir);
    char over[1100];
    path_in_home(over, sizeof over, "opening/opening.over");
    if (file_exists(over)) SDL_RemovePath(over);     /* (the front pictures of the film before: this one brings its own, if it has any) */
    int r = unzip_each(data, n, buf, z.biggest ? z.biggest : 1, zip_put_film, &z, err, sizeof err);
    free(buf);
    if (r < 0 || z.failed || !film_there()) {
        snprintf(msg, mn, "The opening film couldn't be put in %s (%s).", z.dir, err[0] ? err : SDL_GetError());
        return 0;
    }
    SDL_Log("mods: opening film %s -> %s (%d files)", picked, z.dir, z.files);
    snprintf(msg, mn, "The opening film is in. Start game asks for the Original title or the Cinematic opening, and the "
             "title screen plays it when left alone for 30 seconds.%s",
             classic_mode() ? "\n\nMods are off in Classic: set Mode to Enhanced to see it." : "");
    return 1;
}

/* A section's last row: a mod from a file -- a translation (.zip, .txt) or a fan translation's patch (.ips), a
 * Sprite Workshop mod (.zip), the music pack, the voice pack or the opening film (.zip); any .zip may be a .7z (un7z.h). Whichever it
 * is, it goes where it belongs. */
static void mods_add(void) {
    char msg[1600];
    dialog_done = 0;
    dialog_path[0] = dialog_error[0] = 0;
    if (test_patch || no_dialogs) {
        if (test_patch) snprintf(dialog_path, sizeof dialog_path, "%s", test_patch);
        dialog_done = 1;
    } else {
#if defined(SDL_PLATFORM_ANDROID)
        SDL_ShowOpenFileDialog(on_pick, NULL, window, NULL, 0, NULL, false);
#else
        static const SDL_DialogFileFilter TR[] = {{"A translation (.zip, .7z, .txt, .ips, .bps)", "zip;7z;txt;ips;bps"}, {"All files", "*"}};
        static const SDL_DialogFileFilter SND[] = {{"A music pack or the voice pack (.zip, .7z)", "zip;7z"}, {"All files", "*"}};
        static const SDL_DialogFileFilter MOD[] = {{"A mod (.zip, .7z)", "zip;7z"}, {"All files", "*"}};
        static const SDL_DialogFileFilter ANY[] = {{"A mod (.zip, .7z, .txt, .ips, .bps)", "zip;7z;txt;ips;bps"}, {"All files", "*"}};
        SDL_ShowOpenFileDialog(on_pick, NULL, window, mods_from_root ? ANY : mods_cat == MC_TRANSLATIONS ? TR : mods_cat == MC_AUDIO ? SND : MOD,
                               2, NULL, false);
#endif
    }
    while (!dialog_done) {
        SDL_Event e;
        while (SDL_PollEvent(&e))
            if (e.type == SDL_EVENT_QUIT) quit(0);
        SDL_Delay(10);
    }
    if (dialog_error[0]) {
        snprintf(msg, sizeof msg, "A file picker couldn't open (%s).", dialog_error);
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return;
    }
    if (!dialog_path[0]) return;                     /* cancelled */
    size_t n = 0;
    uint8_t *data = SDL_LoadFile(dialog_path, &n);
    if (!data) {
        snprintf(msg, sizeof msg, "That file can't be read: %s", SDL_GetError());
        message(SDL_MESSAGEBOX_ERROR, msg, window);
        return;
    }
    const char *dot = strrchr(dialog_path, '.');
    char index[300];
    int zipped = unzip_is_zip(data, n), r;
    if ((n >= 5 && !memcmp(data, "PATCH", 5)) || (n >= 4 && !memcmp(data, "BPS1", 4)) ||
        (dot && (!SDL_strcasecmp(dot, ".ips") || !SDL_strcasecmp(dot, ".bps"))))
        mods_add_patch(dialog_path, data, n);
    else if (zipped && (unzip_find(data, n, "scenes/scenes.txt", index, sizeof index) ||
                        unzip_find(data, n, "scenes.txt", index, sizeof index)))
        mods_add_voices(dialog_path);
    else if (zipped && (r = film_install(dialog_path, data, n, msg, sizeof msg)) >= 0)
        message(r ? SDL_MESSAGEBOX_INFORMATION : SDL_MESSAGEBOX_ERROR, msg, window);
    else if (zipped && (r = music_install(dialog_path, data, n, msg, sizeof msg)) >= 0) {
        if (r) {
            mods_cat = MC_AUDIO;
            menu_screen = MENU_MODS_LIST;
            mods_rows();
            menu_sel = 0;                            /* (Music pack) */
        }
        message(r ? SDL_MESSAGEBOX_INFORMATION : SDL_MESSAGEBOX_ERROR, msg, window);
    } else mods_add_pack(dialog_path, data, n);
    SDL_free(data);
}

/* a section opened */
static void mods_open(int cat) {
    mods_cat = cat;
    if (takes_stamp() != takes_known) { load_battle_voices(); load_scene_pack(); }   /* (the booth saved meanwhile) */
    mods_scan();
    jukebox_find_files();
    menu_screen = MENU_MODS_LIST;
    menu_sel = 0;
    if (in_launcher) launcher_sfx(LOAD_OPEN_SFX, 350);
}

/* Audio's switches: Settings > Sound's own */
static void audio_toggle(const char *key, void (*apply)(void)) {
    if (classic_mode()) return;
    save_setting_str(key, SDL_strcasecmp(setting(key), "off") ? "off" : "on");
    apply();
    if (in_launcher) launcher_sfx(LOAD_OPEN_SFX, 350);
}

/* a folder and everything in it, gone: the number of things that couldn't be removed */
typedef struct { char names[256][260]; int n; } DirList;
static SDL_EnumerationResult list_entry(void *ud, const char *dirname, const char *fname) {
    DirList *l = ud;
    (void)dirname;
    if (l->n < 256 && strlen(fname) < sizeof l->names[0]) snprintf(l->names[l->n++], sizeof l->names[0], "%s", fname);
    return SDL_ENUM_CONTINUE;
}

static int remove_tree(const char *path, const char *keep) {
    DirList *l = calloc(1, sizeof *l);
    int failed = 0;
    if (!l) return 1;
    SDL_EnumerateDirectory(path, list_entry, l);
    for (int i = 0; i < l->n; i++) {
        char sub[1400];
        if (keep && !SDL_strcasecmp(l->names[i], keep)) continue;
        snprintf(sub, sizeof sub, "%s/%s", path, l->names[i]);
        SDL_PathInfo info;
        if (SDL_GetPathInfo(sub, &info) && info.type == SDL_PATHTYPE_DIRECTORY) failed += remove_tree(sub, NULL);
        else if (!SDL_RemovePath(sub)) failed++;
    }
    free(l);
    if (!keep && !SDL_RemovePath(path)) failed++;
    return failed;
}

/* Delete on a section's row, after asking: a mod's folder; on Audio, the voice pack's files or the music folder's
 * songs (files of the player's own voices stay, and the voice pack's mark, so a pack .zip left in the folder doesn't
 * unpack itself again) */
static void mods_delete(int i) {
    char msg[1600], path[1100];
    mods_rows();
    if (i < 0 || i >= mod_nrows) return;
    const ModRow *r = &mod_rows[i];
    if (r->kind == ROW_MOD) {
        const ModInfo *m = &mod_list[r->mod];
        char rel[200], folder[64];
        snprintf(folder, sizeof folder, "%s", m->folder);
        if (!folder[0] || strpbrk(folder, "/\\:") || !strcmp(folder, "..") || !strcmp(folder, ".")) return;
        snprintf(rel, sizeof rel, "mods/%s", folder);
        path_in_home(path, sizeof path, rel);
        int edition = m->edition;
        char made[1100] = "";
        if (edition) path_in_home(made, sizeof made, rom_installed(edition));
        if (edition)
            snprintf(msg, sizeof msg, "Delete %s?\n\nIts folder goes from the mods folder, and the game it made:\n%s\n%s\n\n"
                     "Its saves stay. It can't be undone.", m->name, path, made);
        else
            snprintf(msg, sizeof msg, "Delete %s?\n\nIts folder goes from the mods folder, with everything in it:\n%s\n\n"
                     "It can't be undone.", m->name, path);
        if (!confirm(msg, "Delete", window)) return;
        int was_on = m->on, failed = remove_tree(path, NULL);
        if (made[0] && file_exists(made) && !SDL_RemovePath(made)) failed++;
        mods_scan();
        if (was_on) mods_save();                     /* (off: no more in mods.enabled) */
        SDL_Log("mods: %s deleted (%d not removed)", folder, failed);
        if (failed) {
            snprintf(msg, sizeof msg, "Some of %s couldn't be removed (%d file%s): it may be open elsewhere.\n%s", folder,
                     failed, failed == 1 ? "" : "s", path);
            message(SDL_MESSAGEBOX_WARNING, msg, window);
        }
    } else if (r->kind == ROW_MUSIC) {
        if (!jukebox_files) return;
        path_in_home(path, sizeof path, "music");
        snprintf(msg, sizeof msg, "Delete the music pack?\n\nThe music folder's songs go (%d of the game's songs, and "
                 "music.ini):\n%s\n\nIt can't be undone.", jukebox_files, path);
        if (!confirm(msg, "Delete", window)) return;
        static const char *const KINDS[] = {"*.wav", "*.ini", "*.txt", "*.md"};
        for (size_t g = 0; g < SDL_arraysize(KINDS); g++) {
            int c = 0;
            char **f = SDL_GlobDirectory(path, KINDS[g], SDL_GLOB_CASEINSENSITIVE, &c);
            for (int j = 0; f && j < c; j++) {
                char one[1400];
                if (strpbrk(f[j], "/\\")) continue;
                snprintf(one, sizeof one, "%s/%s", path, f[j]);
                SDL_RemovePath(one);
            }
            SDL_free(f);
        }
        jukebox_find_files();
        apply_enhancements();
        SDL_Log("mods: the music pack deleted (%d songs left)", jukebox_files);
    } else if (r->kind == ROW_BVOX || r->kind == ROW_SVOX) {
        if (scenevox_pages() <= 0 && battlevox_count() <= 0) return;
        path_in_home(path, sizeof path, "voices/scenes");
        snprintf(msg, sizeof msg, "Delete the voice pack?\n\nIts files go: the story's voices and the party's in battle:\n"
                 "%s\n\nVoices and takes of your own (voices, voices/takes) stay. It can't be undone.", path);
        if (!confirm(msg, "Delete", window)) return;
        scenevox_unload();
        int failed = remove_tree(path, "pack.txt");
        load_battle_voices();
        load_scene_pack();
        apply_enhancements();
        SDL_Log("mods: the voice pack deleted (%d not removed)", failed);
    } else return;
    mods_rows();
    if (menu_sel >= mod_nrows) menu_sel = mod_nrows - 1;
    if (in_launcher) launcher_sfx(LOAD_OPEN_SFX, 350);
}

/* Enter (or a tap) on a section's row */
static void mods_row_ok(int i) {
    mods_rows();
    if (i < 0 || i >= mod_nrows) return;
    switch (mod_rows[i].kind) {
    case ROW_MOD: mods_toggle(mod_rows[i].mod); break;
    case ROW_MUSIC: audio_toggle("enhance.custom_music", apply_enhancements); break;
    case ROW_BVOX: audio_toggle("enhance.voices", apply_enhancements); break;
    case ROW_SVOX: audio_toggle("enhance.scene_voices", apply_scene_voices); break;
    default: mods_add(); break;
    }
}

/* the Mods page's Install MOD: any mod from a file, put where it belongs (mods_add) */
static void mods_install(void) {
    mods_from_root = 1;
    mods_add();
    mods_from_root = 0;
}

static void mods_enter(void) {
    char dir[1100];
    path_in_home(dir, sizeof dir, "mods");
    SDL_CreateDirectory(dir);                        /* (so it is there to put a mod into) */
    mods_open(mods_cat);                             /* (its sections on the rail; Install MOD at the top) */
}

/* Bonus: its pages on the rail -- the Boss Arena (Wave Mode's in a run), Wave Mode, the Jukebox */
static void bonus_open(int k);
static void bonus_enter(void) {
    if (!arena_faces && rom_ready) {                 /* (the faces: both lists show them) */
        if (in_launcher && !launcher_music) bus_init(rom_buf, rom_size);
        arena_faces = ui_portraits_init() > 0;
    }
    wave_records_load();
    if (menu_screen == MENU_CLOSED) menu_opened = SDL_GetTicks();
    if (in_launcher && wave_mode) launcher_sfx(LOAD_OPEN_SFX, 350);   /* (the Boss Arena's own plays it) */
    bonus_open(wave_mode ? 1 : 0);
}

/* the Jukebox: the list scrolled so the song under the cursor shows */
static void jukebox_scroll(int d) {
    jukebox_top += d;
    if (jukebox_top > JUKEBOX_N - JUKEBOX_ROWS) jukebox_top = JUKEBOX_N - JUKEBOX_ROWS;
    if (jukebox_top < 0) jukebox_top = 0;
}
static void jukebox_move(int d) {
    if (menu_sel < 0) { if (d > 0) menu_sel = 0; return; }   /* the switch, above the list */
    if (d < 0 && menu_sel == 0) { menu_sel = -1; return; }
    if (d == 1 || d == -1) menu_sel = (menu_sel + d + JUKEBOX_N) % JUKEBOX_N;
    else menu_sel = menu_sel + d < 0 ? 0 : menu_sel + d >= JUKEBOX_N ? JUKEBOX_N - 1 : menu_sel + d;
    if (menu_sel < jukebox_top) jukebox_top = menu_sel;
    if (menu_sel >= jukebox_top + JUKEBOX_ROWS) jukebox_top = menu_sel - JUKEBOX_ROWS + 1;
}
static void save_setting_str(const char *key, const char *v);
static void prep_say(const char *s);
/* the highlighted song as the launcher's own (L, the pad's Y, its button) */
static void jukebox_set_launcher(int i) {
    if (i < 0 || i >= JUKEBOX_N) return;
    char v[8], t[96];
    snprintf(v, sizeof v, "%02X", JUKEBOX_FIRST + i);
    save_setting_str("audio.launcher_song", v);
    snprintf(t, sizeof t, "The launcher now opens with %s", JUKEBOX_TITLES[i]);
    prep_say(t);
}
static void jukebox_pick(int i) {                    /* a song: it plays; the one playing: it stops */
    if (i < 0 || i >= JUKEBOX_N) return;
    jukebox_song = jukebox_song == JUKEBOX_FIRST + i ? 0 : JUKEBOX_FIRST + i;
}
/* Read a text property from music.ini, trimming surrounding whitespace. */
static int jukebox_ini_value(char *line, const char *key, char *value, size_t value_n) {
    char *p = line, *eq, *end;
    size_t key_n = strlen(key), len;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '#' || *p == ';' || !(eq = strchr(p, '='))) return 0;
    end = eq;
    while (end > p && (end[-1] == ' ' || end[-1] == '\t')) end--;
    if ((size_t)(end - p) != key_n || SDL_strncasecmp(p, key, key_n)) return 0;
    p = eq + 1;
    while (*p == ' ' || *p == '\t') p++;
    len = strlen(p);
    while (len && (p[len - 1] == '\n' || p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
    if (value_n) {
        size_t copy = len < value_n - 1 ? len : value_n - 1;
        memcpy(value, p, copy);
        value[copy] = 0;
    }
    return 1;
}

/* the songs your music folder has a file for: music.ini's "8F = file" lines, or 8F.wav (as music.c finds them) */
static void jukebox_find_files(void) {
    char dir[1100], path[1400], line[700];
    path_in_home(dir, sizeof dir, "music");
    char named[64][300];
    memset(named, 0, sizeof named);
    jukebox_pack_name[0] = jukebox_pack_author[0] = 0;
    snprintf(path, sizeof path, "%s/music.ini", dir);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        char *p = line;
        unsigned h;
        int used;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == ';') continue;
        if (jukebox_ini_value(p, "name", jukebox_pack_name, sizeof jukebox_pack_name) ||
            jukebox_ini_value(p, "author", jukebox_pack_author, sizeof jukebox_pack_author)) continue;
        if (sscanf(p, "%x%n", &h, &used) != 1 || h < JUKEBOX_FIRST || h >= JUKEBOX_FIRST + JUKEBOX_N) continue;
        p += used;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        size_t l = strlen(p);
        while (l && (p[l - 1] == '\n' || p[l - 1] == '\r' || p[l - 1] == ' ' || p[l - 1] == '\t')) p[--l] = 0;
        snprintf(named[h - JUKEBOX_FIRST], sizeof named[0], "%s", p);
    }
    if (f) fclose(f);
    jukebox_files = 0;
    for (int i = 0; i < JUKEBOX_N; i++) {
        const char *n = named[i];
        char own[16];
        if (!n[0]) { snprintf(own, sizeof own, "%02X.wav", JUKEBOX_FIRST + i); n = own; }
        if (n[0] == '/' || n[0] == '\\' || (n[0] && n[1] == ':')) snprintf(path, sizeof path, "%s", n);
        else snprintf(path, sizeof path, "%s/%s", dir, n);
        FILE *g = fopen(path, "rb");
        jukebox_file[i] = g != NULL;
        if (g) fclose(g);
        jukebox_files += jukebox_file[i];
    }
}
static int jukebox_pack_active(void) {
    return jukebox_files > 0 && music_enabled();
}
/* The author is optional; a name is required to identify a pack in the UI. */
static int jukebox_pack_label(char *out, size_t out_n) {
    if (!out_n) return 0;
    out[0] = 0;
    if (!jukebox_pack_name[0]) return 0;
    if (jukebox_pack_author[0])
        snprintf(out, out_n, "%s's %s", jukebox_pack_author, jukebox_pack_name);
    else
        snprintf(out, out_n, "%s", jukebox_pack_name);
    return out[0] != 0;
}
static void jukebox_source(int dir) {                /* the switch: the next source (the pack: if there are files) */
    int previous = jukebox_src;
    for (int k = 0; k < JB_N; k++) {
        jukebox_src = (jukebox_src + dir + JB_N) % JB_N;
        if (jukebox_src != JB_PACK || jukebox_files) break;
    }
    if (jukebox_src != previous) jukebox_marquee_started = SDL_GetTicks();
}
static void jukebox_enter(void) {
    jukebox_find_files();
    jukebox_marquee_started = SDL_GetTicks();
    if (jukebox_src < 0)                             /* the first time: as Settings have it */
        jukebox_src = jukebox_files && SDL_strcasecmp(setting("enhance.custom_music"), "off") ? JB_PACK
                    : !SDL_strcasecmp(setting("enhance.music"), "proto") ? JB_PROTO
                    : !SDL_strcasecmp(setting("enhance.music"), "algol") || !SDL_strcasecmp(setting("enhance.music"), "algol2")
                    ? JB_ALGOL : JB_CHIP;
    if (jukebox_src == JB_PACK && !jukebox_files) jukebox_src = JB_CHIP;
    menu_screen = MENU_JUKEBOX;
    menu_sel = jukebox_song ? jukebox_song - JUKEBOX_FIRST : 0;
    jukebox_top = menu_sel - JUKEBOX_ROWS / 2;
    jukebox_scroll(0);
}
/* Bonus Modes' cards: the Boss Arena, Wave Mode, the Jukebox (the launcher's: in the game, the game
 * holds its own sound driver, still while a menu is up) */
static void bonus_open(int k) {
    if (k == 0) arena_enter();
    else if (k == 1) wave_enter();
    else if (in_launcher) jukebox_enter();
}

/* the run's party as the Prepare screen and the run will have it */
static void wave_fill_src(void) {
    const WaveRun *w = wave_run(wave_sel_run);
    memset(&wave_prep_src, 0, sizeof wave_prep_src);
    if (!w) return;
    wave_prep_src.name = w->name;
    for (int k = 0; k < wave_npicks; k++) wave_prep_src.party[k] = w->roster[wave_picks[k]];
    wave_prep_src.n = (uint8_t)wave_npicks;
    memcpy(wave_prep_src.items, w->items, 40);
}
static void wave_default_macros(uint8_t *m) {    /* A: everyone attacks, in the party's order */
    memset(m, 0, ARENA_MACROS);
    for (int k = 0; k < wave_prep_src.n; k++) { m[4 * k] = wave_prep_src.party[k].id; m[4 * k + 1] = 1; }
}
static void wave_setup_enter(int r) {
    const WaveRun *w = wave_run(r);
    if (!w) return;
    if (r != wave_sel_run || wave_npicks == 0) {     /* another run: its first five, to start from */
        wave_npicks = 0;
        for (int k = 0; k < w->nroster && wave_npicks < 5; k++) wave_picks[wave_npicks++] = k;
    }
    wave_sel_run = r;
    wave_fill_src();
    if (wave_m_for != r) { wave_default_macros(wave_m); wave_m_for = r; }
    else { uint8_t t[ARENA_MACROS]; memcpy(t, wave_m, ARENA_MACROS); macros_fit(&wave_prep_src, t, wave_m); }
    menu_screen = MENU_WAVE_SETUP;
    menu_sel = w->nroster;                           /* on Start */
    wave_setup_btn = 1;
}
static void wave_prep_enter(void) {
    wave_fill_src();
    if (!wave_prep_src.n) return;
    macros_fit(&wave_prep_src, wave_m, prep_m);
    if (macro_empty(prep_m, 0) && macro_empty(prep_m, 1)) wave_default_macros(prep_m);
    prep_boss = PREP_WAVE;
    prep_pick = prep_copy = -1;
    prep_slot = 0;
    prep_row = wave_prep_src.n;
    prep_btn = 0;
    prep_grab = -1;
    prep_note[0] = 0;
    menu_screen = MENU_ARENA_PREP;
}
static void wave_prep_done(void) {                   /* the Prepare screen's Done (or back): the run's macros */
    memcpy(wave_m, prep_m, ARENA_MACROS);
    wave_m_for = wave_sel_run;
    prep_boss = -1;
    menu_screen = MENU_WAVE_SETUP;
    menu_sel = wave_run(wave_sel_run) ? wave_run(wave_sel_run)->nroster : 0;
    wave_setup_btn = 0;
}
static void wave_toggle(int k) {                     /* a member: picked (last in the order), or dropped */
    for (int j = 0; j < wave_npicks; j++)
        if (wave_picks[j] == k) {
            memmove(&wave_picks[j], &wave_picks[j + 1], (size_t)(wave_npicks - j - 1) * sizeof wave_picks[0]);
            wave_npicks--;
            wave_fill_src();
            return;
        }
    if (wave_npicks < 5) wave_picks[wave_npicks++] = k;
    else prep_say("Five is the most a party can have");
    wave_fill_src();
}
/* Start: the party and macros go with the run; from the launcher, as a Boss Arena fight goes */
static void wave_start_chosen(void) {
    if (!wave_npicks) { prep_say("Pick at least one"); return; }
    wave_fill_src();
    uint8_t m[ARENA_MACROS], picks[5];
    macros_fit(&wave_prep_src, wave_m, m);
    if (macro_empty(m, 0) && macro_empty(m, 1)) wave_default_macros(m);
    for (int k = 0; k < wave_npicks; k++) picks[k] = (uint8_t)wave_picks[k];
    wave_setup(wave_sel_run, picks, wave_npicks, m);
    if (in_launcher) {
        launch_wave = wave_sel_run;
        menu_screen = MENU_LAUNCHER;
        menu_sel = L_ARENA;
        launcher_go = 4;
        launcher_sfx(LOAD_PICK_SFX, 1200);
    } else {
        wave_go = 1;
        menu_close();
    }
}
static void wave_result_enter(void) {
    if (menu_screen == MENU_CLOSED) menu_opened = SDL_GetTicks();
    menu_screen = MENU_WAVE_RESULT;
    menu_sel = 0;
    wave_result_btn = 0;
}
static void wave_menu_input(int up, int down, int left, int right, int ok) {
    if (menu_screen == MENU_WAVE) {
        int n = wave_count();
        if (up) menu_sel = (menu_sel + n - 1) % n;
        if (down) menu_sel = (menu_sel + 1) % n;
        wave_sel_run = wave_sel_run < 0 ? 0 : wave_sel_run;
        if (ok) wave_setup_enter(menu_sel);
        return;
    }
    if (menu_screen == MENU_WAVE_RESULT) {
        if (left || right) wave_result_btn ^= 1;
        if (ok) {
            if (wave_result_btn == 0) wave_start_chosen();   /* the same run again: the same party and macros */
            else wave_enter();
        }
        return;
    }
    const WaveRun *w = wave_run(wave_sel_run);       /* MENU_WAVE_SETUP: the roster, two rows of five; the buttons */
    if (!w) return;
    int n = w->nroster;
    if (menu_sel < n) {
        int row = menu_sel / 5, col = menu_sel % 5;
        if (left && col > 0) menu_sel--;
        if (right && col < 4 && menu_sel + 1 < n) menu_sel++;
        if (up && row > 0) menu_sel -= 5;
        if (down) {
            if (menu_sel + 5 < n) menu_sel += 5;
            else { menu_sel = n; wave_setup_btn = wave_setup_btn < 0 ? 1 : wave_setup_btn; }
        }
        if (ok) wave_toggle(menu_sel);
    } else {
        if (left || right) wave_setup_btn ^= 1;
        if (up) menu_sel = n > 5 ? 5 : 0;
        if (ok) { if (wave_setup_btn == 0) wave_prep_enter(); else wave_start_chosen(); }
    }
}
static uint64_t wave_menu_sig(void) {
    uint64_t h = (uint64_t)(wave_sel_run + 1) * 31u + (uint64_t)(wave_npicks + 1) * 7u + (uint64_t)(wave_setup_btn + 2);
    for (int k = 0; k < wave_npicks; k++) h = h * 13u + (uint64_t)wave_picks[k] + 1u;
    h = h * 17u + (uint64_t)(wave_result + 2) * 5u + (uint64_t)wave_result_btn;
    h = h * 19u + (prep_note[0] && SDL_GetTicks() < prep_note_until ? 1u : 0u);
    for (int r = 0; r < WAVE_RUNS_MAX; r++) h = h * 23u + wave_best[r];
    return h;
}
/* the project's Discord server -- the launcher's Discord button, D: the invite
 * opens in the player's browser (or the Discord app, where it takes such links) */
#define DISCORD_URL "https://discord.gg/YmgWfQGJAr"
static void open_discord(void) {
    if (!SDL_OpenURL(DISCORD_URL)) SDL_Log("Discord: %s could not be opened: %s", DISCORD_URL, SDL_GetError());
}
/* the launcher's music on or off -- its note, M, the pad's north button: the
 * launcher's loop starts it, or fades it out (launcher_music_run) */
static void launcher_music_toggle(void) {
    save_setting_str("audio.launcher_music", SDL_strcasecmp(setting("audio.launcher_music"), "off") ? "off" : "on");
    jukebox_song = 0;                                /* (the note, M: the Jukebox's song stops too) */
}
#define MODE_ITEM (&GAME_ITEMS[0])    /* Classic / Enhanced */
static int menu_page;                 /* the settings page (kept while the game runs) */
static int menu_last_pad;             /* the last press was a gamepad's: the hints name its buttons */

static int item_values(const MenuItem *it) {
    int n = 0;
    while (n < 4 && it->values[n]) n++;
    return n;
}

static int arena_cheat_item(const MenuItem *it) {   /* the cheats and Rewind: off in the Boss Arena */
    return arena_mode && it->key && (!strncmp(it->key, "cheat.", 6) || !strcmp(it->key, "enhance.rewind"));
}
/* the additions made for the USA cartridge's script: off while an edition plays (apply_enhancements) */
static int edition_item(const MenuItem *it) {
    return psiv_cart == CART_RT && it->key
        && (!strcmp(it->key, "enhance.scene_voices") || !strcmp(it->key, "enhance.journal_notes"));
}
static int item_disabled(const MenuItem *it) {
    if (arena_cheat_item(it)) return 1;              /* the Boss Arena: no cheats (cheats_suspend) */
    return it->enhancement && (classic_mode() || edition_item(it));
}

static void item_value(const MenuItem *it, char *buf, size_t n) {
    if (it->shown) { snprintf(buf, n, "%s", it->shown()); return; }
    if (it->step) { snprintf(buf, n, "%d%%", setting_int(it->key)); return; }
    const char *v = setting(it->key);
    for (int i = 0; i < item_values(it); i++)
        if (!SDL_strcasecmp(v, it->values[i])) { snprintf(buf, n, "%s", it->names[i]); return; }
    snprintf(buf, n, "%s", v);
}

/* a number setting to v, kept in its range: saved and applied (when it changed) */
static void item_set(const MenuItem *it, int v) {
    if (!it->key || item_disabled(it)) return;
    v = v < it->lo ? it->lo : v > it->hi ? it->hi : v;
    for (int i = 0; i < NSETTINGS; i++) {
        if (strcmp(settings[i].key, it->key)) continue;
        if (atoi(settings[i].value) == v && settings[i].value[0]) return;
        snprintf(settings[i].value, sizeof settings[i].value, "%d", v);
    }
    char path[1100];
    path_in_home(path, sizeof path, "psiv.ini");
    write_settings(path);
    if (it->apply) it->apply();
}

static void item_change(const MenuItem *it, int dir) {
    if (it->action) {                                 /* chosen (OK, right, a click): it does its thing */
        if (dir > 0 && !item_disabled(it)) it->action();
        return;
    }
    if (!it->key || item_disabled(it)) return;
    if (it->step) {                                   /* a number: a step up or down */
        item_set(it, setting_int(it->key) + dir * it->step);
        return;
    }
    char path[1100];
    for (int i = 0; i < NSETTINGS; i++) {
        if (strcmp(settings[i].key, it->key)) continue;
        int n = item_values(it), cur = 0;
        for (int j = 0; j < n; j++)
            if (!SDL_strcasecmp(settings[i].value, it->values[j])) cur = j;
        cur = (cur + dir + n) % n;
        snprintf(settings[i].value, sizeof settings[i].value, "%s", it->values[cur]);
    }
    path_in_home(path, sizeof path, "psiv.ini");
    write_settings(path);
    if (it->apply) it->apply();
}

/* after the menu closes, the game sees no buttons until all are released, so
 * the key that closed it (Enter = Start) doesn't also reach the game */
static int input_hold;
static void menu_open(void) {
    if (arena_scanning) return;                      /* (the Boss Arena's gathering runs on, unseen) */
    menu_screen = MENU_MAIN;
    menu_sel = 0;
    menu_opened = SDL_GetTicks();
}
static void menu_close(void) {
    if (in_launcher) { menu_screen = MENU_LAUNCHER; return; }   /* it stays until Start game */
    menu_screen = MENU_CLOSED;
    input_hold = 1;
}
static int menu_is_open(void) { return menu_screen != MENU_CLOSED; }
/* The Esc menu over a running game (PsiLok, 2026-11-19: "could we have the game music continue in the ESC menu.
 * The game itself dosent have to be paused since there's no penalty for being AFK"): in the story the game goes on
 * under the menu -- its music, a battle's turn playing out, a walk on its way -- with nothing of the player's
 * reaching it, and a voiced scene's auto-advance waiting. Not in the Boss Arena or Wave Mode (timed), not with F10,
 * not in the launcher; Settings > Game > This menu has the old way. */
static int menu_live(void) {
    return menu_is_open() && !menu_pauses && !paused && !in_launcher && !arena_mode && !wave_mode && !arena_scanning
        && menu_screen != MENU_REWIND;               /* (the rewind menu holds it: what it shows stays the newest) */
}

static const MenuPage *page_now(void) { return &PAGES[menu_page]; }

/* ------------------------------------------------------------------ the Buttons page's changes */
/* Each key and button the player's to change (PsiLok, 2026-12-05: "make the buttons changeable/mappable to the player
 * in the settings"): pick one, then press the new key or button; one already doing something else swaps with it. The
 * rows that change, in the page's order -- menu_sel is one of them, or BR_RESET (Reset to defaults, the title's row) --
 * and bind_col the column: 0 the gamepad, 1 the keyboard. Move: four keys, one after another (the gamepad's D-pad and
 * left stick always move); Esc, the gamepad's Back and Guide, F10 to F12 keep their own jobs. The port's own actions
 * (fast forward, going back ...) can be left without one -- Del, or the menus' third button (pad_third) -- so that a
 * shoulder leaned on does nothing; the game's buttons can't, and never lose theirs to a swap with one that has none. */
enum { BR_MOVE, BR_C, BR_B, BR_A, BR_START, BR_FF, BR_REWIND, BR_AUTO, BR_ENC, BR_MAP, BR_N, BR_RESET = BR_N };
static const int BR_IN[BR_N] = {IN_UP, IN_C, IN_B, IN_A, IN_START, IN_FF, IN_REWIND, IN_AUTO, IN_ENCOUNTERS, IN_MAP};
static const char *const BR_WHAT[BR_N] = {"Move", "Talk, check, OK", "Cancel, back", "The game's menu", "Start",
                                          "Fast forward (hold)", "Go back 10 seconds", "Auto-advance voiced scenes",
                                          "Random battles off / on", "World map"};
static const char *const MOVE_WHAT[4] = {"Move up", "Move down", "Move left", "Move right"};   /* (whole, for the
                                                  * menus' languages: "Down" alone is also the fallen's state) */
#define BIND_WAIT_MS 8000u                       /* nothing pressed this long: left as it was */
#define BIND_NOTE_MS 4500u                       /* what changed, shown this long */
static int bind_col = 1;
static int bind_wait;                            /* waiting for the new one: 0 not, else 1 + the step (Move: up, down,
                                                  * left, right) */
static int bind_row;
static uint64_t bind_since, bind_note_at;
static char bind_note[160];

static int buttons_page(void) { return menu_screen == MENU_SETTINGS && page_now()->draw == draw_buttons_page; }
static int br_first(void) { return MOBILE ? BR_C : BR_MOVE; }
static int br_col(int row) { return MOBILE ? 0 : row == BR_MOVE ? 1 : bind_col; }   /* the column a row's highlight is in */
static int bind_in(void) { return bind_row == BR_MOVE ? IN_UP + bind_wait - 1 : BR_IN[bind_row]; }
static int can_be_none(int in) { return in >= IN_FF; }                /* the port's own */
static int br_can_clear(int row) { return row > BR_MOVE && row < BR_N && can_be_none(BR_IN[row]); }
static const char *in_what(int in) {
    if (in <= IN_RIGHT) return TR(MOVE_WHAT[in]);     /* (in the menus' language: it goes into a note) */
    for (int r = 1; r < BR_N; r++) if (BR_IN[r] == in) return TR(BR_WHAT[r]);
    return "";
}
static void bind_say(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(bind_note, sizeof bind_note, translate_format(fmt), ap);   /* (in the menus' language) */
    va_end(ap);
    bind_note_at = SDL_GetTicks();
}
static void bind_set(const char *key, const char *v) {
    for (int i = 0; i < NSETTINGS; i++)
        if (!strcmp(settings[i].key, key)) snprintf(settings[i].value, sizeof settings[i].value, "%s", v);
}
static void bind_save(void) {
    char path[1100];
    path_in_home(path, sizeof path, "psiv.ini");
    write_settings(path);
    resolve_bindings();
}
static const char *key_name(SDL_Scancode sc) {
    const char *s = SDL_GetScancodeName(sc);
    return !strcmp(s, "Return") ? "Enter" : s;
}
static const char *pad_label(SDL_GamepadButton b);
static void bind_start(int row) {
    bind_row = row;
    bind_wait = 1;
    bind_since = SDL_GetTicks();
    bind_note[0] = 0;
}
static void bind_stop(const char *why) {
    bind_wait = 0;
    bind_say("%s", why);
}
/* the new key for `in`: one that had it gets this one's old key, or none if there was none -- not one of the game's
 * buttons, which would be lost: that key stays where it is, and another is asked for (0) */
static int bind_key(int in, SDL_Scancode sc) {
    char k[64];
    SDL_Scancode old = key_of[in];
    int other = -1;
    for (int j = 0; j < IN_COUNT; j++) if (j != in && key_of[j] == sc) other = j;
    if (other >= 0 && old == SDL_SCANCODE_UNKNOWN && !can_be_none(other)) {
        bind_say("%s needs that key: another one.", in_what(other));
        return 0;
    }
    snprintf(k, sizeof k, "keys.%s", in_names[in]);
    bind_set(k, SDL_GetScancodeName(sc));
    if (other < 0) { bind_say("%s: %s", in_what(in), key_name(sc)); return 1; }
    snprintf(k, sizeof k, "keys.%s", in_names[other]);
    bind_set(k, old != SDL_SCANCODE_UNKNOWN ? SDL_GetScancodeName(old) : "");
    if (old != SDL_SCANCODE_UNKNOWN)
        bind_say("%s: %s. %s has %s now.", in_what(in), key_name(sc), in_what(other), key_name(old));
    else bind_say("%s: %s. %s has none now.", in_what(in), key_name(sc), in_what(other));
    return 1;
}
static int bind_button(int in, SDL_GamepadButton b) {
    char k[64];
    SDL_GamepadButton old = pad_of[in];
    int other = -1;
    for (int j = IN_A; j < IN_COUNT; j++) if (j != in && pad_of[j] == b) other = j;
    if (other >= 0 && old == SDL_GAMEPAD_BUTTON_INVALID && !can_be_none(other)) {
        bind_say("%s needs that button: another one.", in_what(other));
        return 0;
    }
    snprintf(k, sizeof k, "pad.%s", in_names[in]);
    bind_set(k, SDL_GetGamepadStringForButton(b));
    if (other < 0) { bind_say("%s: %s", in_what(in), pad_label(b)); return 1; }
    snprintf(k, sizeof k, "pad.%s", in_names[other]);
    const char *o = old != SDL_GAMEPAD_BUTTON_INVALID ? SDL_GetGamepadStringForButton(old) : NULL;
    bind_set(k, o ? o : "");
    char was[24];
    snprintf(was, sizeof was, "%s", pad_label(old));
    if (o) bind_say("%s: %s. %s has %s now.", in_what(in), pad_label(b), in_what(other), was);
    else bind_say("%s: %s. %s has none now.", in_what(in), pad_label(b), in_what(other));
    return 1;
}
/* the highlighted one left without: Del, or the gamepad's third button */
static void bind_clear(void) {
    if (!br_can_clear(menu_sel)) return;
    int in = BR_IN[menu_sel], keys = br_col(menu_sel) == 1;
    char k[64];
    if (keys) snprintf(k, sizeof k, "keys.%s", in_names[in]);
    else snprintf(k, sizeof k, "pad.%s", in_names[in]);
    bind_set(k, "");
    bind_save();
    if (keys) bind_say("%s: no key now.", in_what(in));
    else bind_say("%s: no button now.", in_what(in));
}
static void bind_reset(void) {
    char k[64];
    for (int i = 0; i < IN_COUNT; i++) {
        snprintf(k, sizeof k, "keys.%s", in_names[i]);
        bind_set(k, setting_default(k));
        snprintf(k, sizeof k, "pad.%s", in_names[i]);
        bind_set(k, setting_default(k));
    }
    bind_wait = 0;
    bind_save();
    bind_say("Every key and button is back as it was at first.");
}
/* an event while a new key or button is wanted: 1 if it was taken */
static int bind_event(const SDL_Event *e) {
    if (!bind_wait) return 0;
    if (!buttons_page()) { bind_wait = 0; return 0; }
    int keys = br_col(bind_row) == 1, in = bind_in();
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: {
        SDL_Scancode sc = e->key.scancode;
        if (e->key.repeat) return 1;
        if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_AC_BACK) { bind_stop("Left as it was."); return 1; }
        if (!keys) return 1;                         /* (a key while a button is wanted) */
        if (sc == SDL_SCANCODE_F10 || sc == SDL_SCANCODE_F11 || sc == SDL_SCANCODE_F12) {
            bind_say("F10, F11 and F12 keep their own jobs: another key.");
            return 1;
        }
        if (!*SDL_GetScancodeName(sc)) return 1;     /* (a key without a name: psiv.ini couldn't keep it) */
        if (!bind_key(in, sc)) { bind_since = SDL_GetTicks(); return 1; }
        if (bind_row == BR_MOVE && bind_wait < 4) { bind_wait++; bind_since = SDL_GetTicks(); }
        else bind_wait = 0;
        bind_save();
        return 1;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        SDL_GamepadButton b = (SDL_GamepadButton)e->gbutton.button;
        if (b == SDL_GAMEPAD_BUTTON_BACK || b == SDL_GAMEPAD_BUTTON_GUIDE) { bind_stop("Left as it was."); return 1; }
        if (keys) return 1;                          /* (a button while a key is wanted) */
        if (b == SDL_GAMEPAD_BUTTON_DPAD_UP || b == SDL_GAMEPAD_BUTTON_DPAD_DOWN || b == SDL_GAMEPAD_BUTTON_DPAD_LEFT
            || b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) {
            bind_say("The D-pad always moves: another button.");
            return 1;
        }
        if (!bind_button(in, b)) { bind_since = SDL_GetTicks(); return 1; }
        bind_wait = 0;
        bind_save();
        return 1;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_FINGER_DOWN:
        bind_stop("Left as it was.");
        return 1;
    }
    return 0;
}
/* for menu_signature: what the page shows of it (and nothing pressed for too long: left as it was) */
static uint64_t bind_sig(void) {
    if (menu_screen != MENU_SETTINGS) return 0;
    uint64_t now = SDL_GetTicks();
    if (bind_wait && now - bind_since > BIND_WAIT_MS) bind_stop("Nothing pressed: left as it was.");
    int note = bind_note[0] && now - bind_note_at < BIND_NOTE_MS;
    return 1 + (uint64_t)bind_wait + 8 * (uint64_t)bind_col + 16 * (uint64_t)bind_row + (note ? bind_note_at << 9 : 0);
}
/* the page's keys: Up / Down the rows (Reset to defaults above the first), Left / Right the column (Left from the
 * gamepad's: the pages), Enter or C a new one */
static void buttons_input(int up, int down, int left, int right, int ok) {
    if (menu_sel == BR_RESET) {
        if (ok) bind_reset();
        else if (down) menu_sel = br_first();
        else if (up || left) menu_sel = -1;
        return;
    }
    if (up) menu_sel = menu_sel <= br_first() ? BR_RESET : menu_sel - 1;
    else if (down) menu_sel = menu_sel >= BR_N - 1 ? br_first() : menu_sel + 1;
    else if (left) {
        if (!MOBILE && menu_sel != BR_MOVE && bind_col == 1) bind_col = 0;
        else menu_sel = -1;
    } else if (right) { if (!MOBILE) bind_col = 1; }
    else if (ok) bind_start(menu_sel);
}
/* A page with more settings than the panel shows scrolls: by the wheel (or its arrows, tapped),
 * and as the keys or the pad move the highlight past an edge. The mouse resting on a row only
 * highlights it -- the list never moves under the pointer. */
static int settings_top, settings_top_page = -1;
static int settings_rows(void) { return page_now()->n <= TIGHT_ROWS ? page_now()->n : MAX_ROWS; }
static void settings_keep_top(void) {             /* the highlighted row in view (the keys, the pad) */
    int n = page_now()->n, rows = settings_rows();
    if (settings_top_page != menu_page) { settings_top = 0; settings_top_page = menu_page; }
    if (menu_sel >= 0 && menu_sel < settings_top) settings_top = menu_sel;
    if (menu_sel >= settings_top + rows) settings_top = menu_sel - rows + 1;
    if (settings_top > n - rows) settings_top = n - rows;
    if (settings_top < 0) settings_top = 0;
}
static void settings_scroll(int d) {              /* the wheel, the arrows: the list; the highlight stays on it */
    int n = page_now()->n, rows = settings_rows();
    if (settings_top_page != menu_page) { settings_top = 0; settings_top_page = menu_page; }
    settings_top += d;
    if (settings_top > n - rows) settings_top = n - rows;
    if (settings_top < 0) settings_top = 0;
    if (menu_sel >= 0 && menu_sel < settings_top) menu_sel = settings_top;
    if (menu_sel >= settings_top + rows) menu_sel = settings_top + rows - 1;
}

/* into Settings: the page's first setting, or the page bar on a page without any */
static void settings_enter(void) {
    menu_screen = MENU_SETTINGS;
    set_back = 0;
    menu_sel = page_now()->n ? 0 : -1;
}

/* ------------------------------------------------------------------ the Journal */
/* journal.h: where the story is and what to do next (Now), what has happened
 * (Story so far), and the Hunters' Guild's jobs, once the guild is known.
 * A hint shows only when asked for, and stays shown for that step. */
enum { JT_NOW, JT_STORY, JT_GUILD };
static int j_tab;                     /* the page */
static int j_scroll;                  /* Story so far: the first entry shown (the newest is 0) */
static int j_more_below;              /* ... and there are more under the last one shown */
static int j_hint_step = -2;          /* the step whose hint is showing */
static int j_hint_job = -1;           /* the job whose hint is showing */

static int j_tabs(void) { return journal_guild_known() ? 3 : 2; }

/* the guild's jobs worth showing: offered, taken or done */
static int j_jobs(int *v) {
    int m = 0;
    JournalJob jb;
    for (int j = 0; j < journal_jobs() && m < 16; j++) {
        journal_job(j, &jb);
        if (jb.state != JOB_UNSEEN) v[m++] = j;
    }
    return m;
}

/* Story so far: the steps reached that say what happened, the newest first */
static int j_entries(int *v, int cap) {
    int m = 0;
    for (int i = journal_story(); i >= 0 && m < cap; i--) {
        const JournalStep *s = journal_step(i);
        if (s->done[0] && journal_reached(i)) v[m++] = i;
    }
    return m;
}

static void journal_enter(void) {
    menu_screen = MENU_JOURNAL;
    j_tab = JT_NOW;
    j_scroll = 0;
    menu_sel = 0;
}

static void journal_turn(int dir) {
    int n = j_tabs();
    j_tab = (j_tab + dir + n) % n;
    j_scroll = 0;
    menu_sel = 0;
}

static void journal_input(int up, int down, int left, int right, int ok) {
    if (j_tab >= j_tabs()) j_tab = JT_NOW;
    if (left || right) { journal_turn(right ? 1 : -1); return; }
    if (j_tab == JT_NOW) {
        int s = journal_story();
        if (ok && s >= 0) j_hint_step = j_hint_step == s ? -2 : s;
    } else if (j_tab == JT_STORY) {
        if (up && j_scroll > 0) j_scroll--;
        if (down && j_more_below) j_scroll++;
    } else {
        int v[16], m = j_jobs(v);
        if (!m) return;
        if (menu_sel >= m) menu_sel = m - 1;
        if (up) menu_sel = (menu_sel + m - 1) % m;
        if (down) menu_sel = (menu_sel + 1) % m;
        if (ok) j_hint_job = j_hint_job == v[menu_sel] ? -1 : v[menu_sel];
    }
}

/* Macro templates (below, with the drawing's own names) */
static int macro_page(void);
static int mt_pick;
static void mt_input(int up, int down, int left, int right, int ok);
/* the next or previous settings page or journal page (shoulder buttons, Tab, the page bar) */
static void menu_turn_page(int dir) {
    if (menu_screen == MENU_JOURNAL) { journal_turn(dir); return; }
    if (menu_screen == MENU_LOAD) { load_turn(dir); return; }
    if (menu_screen == MENU_ARENA || menu_screen == MENU_WAVE) {   /* Bonus' pages, round (the Jukebox: the launcher's) */
        int n = in_launcher ? 3 : 2;
        bonus_open(((menu_screen == MENU_WAVE) + dir + n) % n);
        return;
    }
    if (menu_screen == MENU_MODS_LIST) { mods_open((mods_cat + dir + MOD_CATS) % MOD_CATS); return; }
    if (menu_screen == MENU_JUKEBOX) { jukebox_source(dir); return; }   /* (Tab, the shoulders: what plays) */
    if (macro_page() >= 0) { macro_page_open((macro_page() + dir + 3) % 3); return; }
    if (menu_screen == MENU_ARENA_PREP) { prep_slot = (prep_slot + dir + 8) % 8; prep_grab = -1; return; }
    if (menu_screen != MENU_SETTINGS) return;
    menu_page = (menu_page + dir + N_PAGES) % N_PAGES;
    if (menu_sel >= page_now()->n) menu_sel = page_now()->n - 1;
}

/* the rewind button held: the menu of where to go back to (or, with nothing to show, what a press says) */
static void rewind_menu_open(void) {
    rw_hold_since = 0;
    if (arena_mode || arena_scanning || !rewind_enabled() || menu_is_open() || map_open) { rewind_now(); return; }
    rw_n = rewind_points(rw_pts, RW_THUMBS);
    if (!rw_n) { rewind_now(); return; }
    rw_now = rewind_game_frame();
    menu_open();
    menu_screen = MENU_REWIND;
    menu_sel = 0;
}
static void rewind_menu_go(void) {
    if (menu_sel < 0 || menu_sel >= rw_n) return;
    uint64_t f = rw_pts[menu_sel];
    menu_close();
    if (!rewind_go_to(f)) rewind_now();
}
/* the rewind button: down starts the hold; let go before RW_HOLD_MS, a quick rewind (platform_frame opens the
 * menu once it has been held that long) */
static void rewind_button(int down, int is_pad) {
    if (down) {
        if (!rw_hold_since) { rw_hold_since = SDL_GetTicks(); if (!rw_hold_since) rw_hold_since = 1; }
        rw_hold_pad = is_pad;
    } else if (rw_hold_since && rw_hold_pad == is_pad) {
        rw_hold_since = 0;
        rewind_now();
    }
}

/* Start game, with an opening film in the opening folder: the original title, or the film */
static void tour_prepare(int now);
static void start_enter(void) {
    launcher_sfx(LOAD_OPEN_SFX, 350);
    tour_prepare(1);                                 /* (what the film and the flight after it need, made while one is chosen) */
    menu_screen = MENU_START;
    menu_sel = start_film;
}
static void start_pick(int k) {
    start_film = k;
    launcher_go = k ? 5 : 1;
}

/* one key or button press while the menu is open */
static void menu_input(int up, int down, int left, int right, int ok, int back) {
    if (bind_wait) return;                           /* (a new key or button wanted: bind_event takes it) */
    if (menu_screen == MENU_FILM) { if (ok || back || (film_attract && (up || down || left || right))) film_press(); return; }
    if (menu_screen == MENU_SCENE) { if (up || down || left || right || ok || back) scene_skip = 1; return; }
    if (lang_open) { if (menu_screen == MENU_LAUNCHER) lang_input(up, down, ok, back); else lang_list(0); return; }
    if (menu_screen == MENU_WELCOME) { welcome_input(up, down, ok, back); return; }
    if (back) {
        if (menu_screen == MENU_LAUNCHER) menu_sel = L_QUIT;
        else if (menu_screen == MENU_MAIN) menu_close();
        else if (menu_screen == MENU_SETTINGS && in_launcher) { menu_screen = MENU_LAUNCHER; menu_sel = L_SETTINGS; }
        else if (menu_screen == MENU_LOAD) { menu_screen = MENU_LAUNCHER; menu_sel = L_LOAD; }
        else if (menu_screen == MENU_REWIND) menu_close();
        else if (menu_screen == MENU_MACROS && mt_pick) mt_pick = 0;
        else if (macro_page() == 0 || macro_page() == 2) macro_menu_close();
        else if (menu_screen == MENU_ARENA_TPL) menu_screen = MENU_ARENA_PREP;
        else if (menu_screen == MENU_ARENA_PREP && prep_pick >= 0) prep_pick = -1;
        else if (menu_screen == MENU_ARENA_PREP && prep_copy >= 0) { prep_slot = prep_copy; prep_copy = -1; prep_say("Copy cancelled"); }
        else if (menu_screen == MENU_ARENA_PREP && prep_grab >= 0) prep_grab = -1;
        else if (macro_page() == 1) macro_menu_close();
        else if (menu_screen == MENU_ARENA_PREP && prep_boss == PREP_WAVE) wave_prep_done();
        else if (menu_screen == MENU_ARENA_PREP) { menu_screen = MENU_ARENA; menu_sel = prep_boss; arena_keep_visible(); }
        else if (menu_screen == MENU_WAVE_SETUP) { menu_screen = MENU_WAVE; menu_sel = wave_sel_run; }
        else if (menu_screen == MENU_WAVE_RESULT) wave_enter();
        else if ((menu_screen == MENU_WAVE || menu_screen == MENU_ARENA || menu_screen == MENU_JUKEBOX) && in_launcher) {
            menu_screen = MENU_LAUNCHER;                 /* (Bonus' pages are on its rail: no page of them to go to) */
            menu_sel = L_ARENA;
        }
        else if (menu_screen == MENU_MODS_LIST || menu_screen == MENU_MODS) { menu_screen = MENU_LAUNCHER; menu_sel = L_MODS; }
        else if (menu_screen == MENU_START) { menu_screen = MENU_LAUNCHER; menu_sel = L_START; }
        else {                                       /* back to the main menu, on the line it came from */
            menu_sel = menu_screen == MENU_SETTINGS ? M_SETTINGS
                     : menu_screen == MENU_JOURNAL || menu_screen == MENU_BONUS || menu_screen == MENU_ARENA
                       || menu_screen == MENU_WAVE ? M_JOURNAL
                     : menu_screen == MENU_QUIT && quit_to_menu ? M_MENU : M_QUIT;
            menu_screen = MENU_MAIN;
        }
        return;
    }
    if (menu_screen == MENU_JOURNAL) {
        journal_input(up, down, left, right, ok);
        return;
    }
    if (menu_screen == MENU_REWIND) {                 /* newest first: Left / Right a step, Up / Down a row */
        if (left && menu_sel > 0) menu_sel--;
        if (right && menu_sel < rw_n - 1) menu_sel++;
        if (up && menu_sel >= RW_COLS) menu_sel -= RW_COLS;
        if (down && menu_sel + RW_COLS < rw_n) menu_sel += RW_COLS;
        if (ok) rewind_menu_go();
        return;
    }
    if (menu_screen == MENU_MACROS) { mt_input(up, down, left, right, ok); return; }
    if (menu_screen == MENU_ARENA_PREP) {             /* the macro bar, the turns, the buttons */
        const ArenaBoss *ab = prep_src();
        int n = ab ? ab->n : 0;
        if (prep_pick >= 0) {                        /* the pick list */
            if (up) prep_pick_move(-1);
            if (down) prep_pick_move(1);
            if (left) prep_pick_move(-PICK_ROWS);
            if (right) prep_pick_move(PICK_ROWS);
            if (ok) prep_pick_set();
            return;
        }
        if (prep_copy >= 0) {                        /* Copy: Left / Right a letter, Enter puts it there */
            if (left || right) prep_slot = (prep_slot + (right ? 1 : 7)) % 8;
            if (ok) prep_ok();
            return;
        }
        if (up || down) prep_move(up, down);
        if ((left || right) && prep_grab < 0) {
            if (prep_row == -1) prep_slot = (prep_slot + (right ? 1 : 7)) % 8;
            else if (prep_row < n) prep_cycle(prep_row, right ? 1 : -1);
            else prep_btn = (prep_btn + (right ? 1 : 3)) % 4;
        }
        if (ok) prep_ok();
        return;
    }
    if (menu_screen == MENU_ARENA_TPL) {              /* eight templates, each with Load and Save */
        if (up) menu_sel = (menu_sel + TEMPLATES - 1) % TEMPLATES;
        if (down) menu_sel = (menu_sel + 1) % TEMPLATES;
        if (left || right) tpl_btn ^= 1;
        if (ok) tpl_ok();
        return;
    }
    if (menu_screen == MENU_WAVE || menu_screen == MENU_WAVE_SETUP || menu_screen == MENU_WAVE_RESULT) {
        wave_menu_input(up, down, left, right, ok);
        return;
    }
    if (menu_screen == MENU_MODS_LIST) {              /* a section: Install MOD above its rows; a mod on or off, the last
                                                       * row adds one; Left / Right the next section */
        mods_rows();
        if (left || right) { mods_open((mods_cat + (right ? 1 : MOD_CATS - 1)) % MOD_CATS); return; }
        if (up) menu_sel = menu_sel <= -1 ? mod_nrows - 1 : menu_sel - 1;
        if (down) menu_sel = menu_sel >= mod_nrows - 1 ? -1 : menu_sel + 1;
        if (ok && menu_sel < 0) mods_install();
        else if (ok) mods_row_ok(menu_sel);
        return;
    }
    if (menu_screen == MENU_START) {                  /* how a new game opens */
        if (up || down) menu_sel = !menu_sel;
        if (ok) start_pick(menu_sel);
        return;
    }
    if (menu_screen == MENU_JUKEBOX) {                /* a song: play it, or stop it; the switch: what plays */
        if (up) jukebox_move(-1);
        if (down) jukebox_move(1);
        if (menu_sel < 0) { if (left || right) jukebox_source(right ? 1 : -1); if (ok) jukebox_source(1); return; }
        if (left) jukebox_move(-JUKEBOX_ROWS);
        if (right) jukebox_move(JUKEBOX_ROWS);
        if (ok) jukebox_pick(menu_sel);
        return;
    }
    if (menu_screen == MENU_ARENA) {                  /* the bosses: Left / Right a page at a time */
        if (up) arena_move(-1);
        if (down) arena_move(1);
        if (left) arena_move(-ARENA_ROWS);
        if (right) arena_move(ARENA_ROWS);
        if (ok) arena_pick();
        return;
    }
    if (menu_screen == MENU_LOAD) {                   /* three slots a page: past its ends, the next page */
        if (up) { if (menu_sel > 0) menu_sel--; else { load_turn(-1); menu_sel = load_on_auto() ? 0 : 2; } }
        if (down) { if (menu_sel < 2 && !load_on_auto()) menu_sel++; else { load_turn(1); menu_sel = 0; } }
        if (left) load_turn(-1);
        if (right) load_turn(1);
        if (ok) load_pick();
        return;
    }
    if (menu_screen == MENU_LAUNCHER) {
        if (up) menu_sel = launch_step(menu_sel, -1);
        if (down) menu_sel = launch_step(menu_sel, 1);
        if (menu_sel == L_CART && !rom_both()) menu_sel = L_MODE;
        if ((left || right) && menu_sel == L_MODE) { if (right != classic_mode()) item_change(MODE_ITEM, 1); }
        else if ((left || right) && menu_sel == L_CART) cart_switch(right ? CART_JAPAN : CART_USA);
        else if (left) menu_sel = rom_both() ? L_CART : L_MODE;   /* (a row: over to the switches, left of it) */
        if (ok) {
            if (menu_sel == L_START && film_there() && !classic_mode()) start_enter();
            else if (menu_sel == L_START) start_pick(0);
            else if (menu_sel == L_CONTINUE) launcher_go = 2;
            else if (menu_sel == L_LOAD) load_enter();
            else if (menu_sel == L_ARENA) bonus_enter();
            else if (menu_sel == L_MODS) mods_enter();
            else if (menu_sel == L_MODE) item_change(MODE_ITEM, 1);
            else if (menu_sel == L_CART) cart_switch(psiv_cart == CART_JAPAN ? CART_USA : CART_JAPAN);
            else if (menu_sel == L_SETTINGS) settings_enter();
            else quit(0);
        }
        return;
    }
    if (menu_screen == MENU_SETTINGS) {               /* the pages down the left (menu_sel -1), the page's rows beside them */
        int n = page_now()->n;
        if (menu_sel < 0 && set_back) {              /* on Back (Down from the last page): Enter leaves; Up the last page,
                                                      * Down round to the first */
            if (ok) { set_back = 0; menu_input(0, 0, 0, 0, 0, 1); }
            else if (up) set_back = 0;
            else if (down) { set_back = 0; menu_page = 0; }
            return;
        }
        if (menu_sel < 0) {                          /* on the pages: Up / Down turn them (Back after the last), Right or
                                                      * Enter goes in */
            if (down && menu_page == N_PAGES - 1) { set_back = 1; return; }
            if (up || down) menu_turn_page(down ? 1 : -1);
            if ((right || ok) && (page_now()->n || buttons_page())) menu_sel = page_now()->n ? 0 : br_first();
            return;
        }
        set_back = 0;
        if (buttons_page()) { buttons_input(up, down, left, right, ok); return; }
        if (up) menu_sel--;                          /* (from the first row: back to the pages) */
        if (down) menu_sel = menu_sel >= n - 1 ? 0 : menu_sel + 1;
        if (menu_sel >= 0 && (left || right)) item_change(&page_now()->items[menu_sel], right ? 1 : -1);
        if (menu_sel >= 0 && ok) item_change(&page_now()->items[menu_sel], 1);
        return;
    }
    int n = menu_screen == MENU_MAIN ? N_MAIN : 2;
    if (up) menu_sel = (menu_sel + n - 1) % n;
    if (down) menu_sel = (menu_sel + 1) % n;
    if (menu_screen == MENU_QUIT && (left || right)) menu_sel ^= 1;
    if (!ok) return;
    if (menu_screen == MENU_MAIN) {
        if (menu_sel == M_RESUME) menu_close();
        else if (menu_sel == M_REWIND) { menu_close(); rewind_now(); }
        else if (menu_sel == M_JOURNAL) { if (arena_mode) bonus_enter(); else journal_enter(); }
        else if (menu_sel == M_SETTINGS) settings_enter();
        else { quit_to_menu = menu_sel == M_MENU; menu_screen = MENU_QUIT; menu_sel = 1; }   /* default: No */
    } else {
        if (menu_sel == 0 && !quit_to_menu) quit(0);
        if (menu_sel == 0) { menu_close(); to_launcher = 1; return; }   /* (platform_frame: back_to_launcher) */
        menu_screen = MENU_MAIN;
        menu_sel = quit_to_menu ? M_MENU : M_QUIT;
    }
}

/* ------------------------------------------------------------------ the menus' look */
/* Drawn like the modern battle menus (uikit.h: rounded navy panels, a gold
 * highlight, the modern text's font) into a transparent texture that is only
 * redrawn when something on it changes; without a font, with SDL's own 8x8
 * one straight to the window. Sizes are in units of the 320x224 screen. */
#define C_PANEL_TOP 0x1B2756
#define C_PANEL_LOW 0x0C1230
#define C_RULE      0x6F8FE0
#define C_GOLD      0xFFE08A
#define C_GOLD_LOW  0xF0A83C
#define C_INK       0x1A1406                     /* text on the gold */
#define C_INK_SOFT  0x3A2A08
#define C_TEXT      0xFFFFFF
#define C_VALUE     0xD8E2FF
#define C_SOFT      0x9FB4E8
#define C_DIM       0x6F7FA8
#define C_HINT      0x8C9CC8

typedef struct { float x0, y0, x1, y1; int kind, index; } MenuHit;   /* render pixels */
enum { HIT_ROW, HIT_STEP_BACK, HIT_PAGE, HIT_BACK, HIT_MODE, HIT_CART, HIT_JTAB, HIT_JHINT, HIT_JUP, HIT_JDOWN, HIT_SLIDER,
       HIT_MUSIC, HIT_DISCORD, HIT_DELETE, HIT_RAIL, HIT_BIND, HIT_LANG };
/* ------------------------------------------------------------------ Macro templates */
/* The running game's macros, managed (PsiLok, 2026-12-25: "a template menu based on the roster and it's skill so players
 * can quickly manage their macros since they like to reset everytime the roster changes"): opened from the game's own
 * Macros screen (its Templates button; T; the menus' third button), over the running game. Three pages on a rail:
 * Ready-made, the macros worked out for the party as it stands (macros.h), each to be put in a letter, or all eight at
 * once; Your macros, the game's own as they are, changed here turn by turn (the Boss Arena's Prepare screen: PREP_GAME);
 * Saved sets, the eight templates the Bonus Modes have too. What is changed here is changed in the game at once. */
#define MT_ROWS 12                               /* rows of the list in view */
#define MT_FILL 0x80                             /* a row that is no plan: all eight letters filled */
#define MT_BACK 0x81                             /* ... or the macros put back as they were */
static uint8_t mt_list[MP_END + 2];              /* the rows: those two, then the plans this party can do */
static uint8_t mt_plan[MP_END], mt_turns[MP_END][MACRO_LEN];
static int mt_n, mt_nplans, mt_top, mt_sel;
static int mt_odds[MP_END], mt_rounds[MP_END][2], mt_who[MP_END];   /* a plan's: how often, for how many rounds, whose */
static uint8_t mt_can[MP_END];                   /* ... and can this party do it? */
static uint8_t mt_set[MACROS_SIZE], mt_set_plans[MACROS_N];         /* what filling them all puts there */
static uint8_t mt_now[MACROS_SIZE], mt_now_plans[MACROS_N];         /* the game's, as they are */
static uint8_t mt_old[MACROS_SIZE], mt_old_plans[MACROS_N], mt_old_ids[5];   /* ... and before the first change here */
static int mt_old_ok, mt_changed;
static int mt_pick, mt_letter;                   /* the letters have the keys: one for the highlighted plan; which */

static int templates_on(void) {                  /* they can be opened at all */
    return !in_launcher && !arena_mode && !wave_mode && !classic_mode() && macros_settled();
}
static int templates_ready(void) { return templates_on() && !paused && !menu_is_open() && !map_open && macros_window_up(); }
/* what opens them: T, where the player has given it no other job; a face button the game doesn't have */
static int templates_key(SDL_Scancode sc) {
    if (sc != SDL_SCANCODE_T) return 0;
    for (int i = 0; i < IN_COUNT; i++) if (is_key(sc, i)) return 0;
    return 1;
}
static SDL_GamepadButton templates_pad(void) {
    static const SDL_GamepadButton FACE[4] = {SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_SOUTH,
                                              SDL_GAMEPAD_BUTTON_EAST};
    for (int i = 0; i < 4; i++)
        if (FACE[i] != pad_of[IN_A] && FACE[i] != pad_of[IN_B] && FACE[i] != pad_of[IN_C] && FACE[i] != pad_of[IN_START]) return FACE[i];
    return SDL_GAMEPAD_BUTTON_INVALID;
}
static const char *pad_button_name(SDL_GamepadButton b);
static const char *templates_key_name(void) {    /* "": none to name (a touch screen, a key given away) */
    if (touch_visible()) return "";
    if (menu_last_pad && pad) return templates_pad() == SDL_GAMEPAD_BUTTON_INVALID ? "" : pad_button_name(templates_pad());
    return templates_key(SDL_SCANCODE_T) ? "T" : "";
}
/* the game's own windows have no button of the port's: a line in the corner says how */
static int templates_note(char *out, size_t n) {
    if (!templates_ready() || fieldmenu_active() || !*templates_key_name()) return 0;
    SDL_snprintf(out, n, "%s: ready-made macros", templates_key_name());
    return 1;
}

/* the page open: 0 Ready-made, 1 Your macros, 2 Saved sets; -1: another screen */
static int macro_page(void) {
    if (menu_screen == MENU_MACROS) return 0;
    if (prep_boss != PREP_GAME) return -1;
    return menu_screen == MENU_ARENA_PREP ? 1 : menu_screen == MENU_ARENA_TPL ? 2 : -1;
}
static void mt_keep_visible(void) {
    if (menu_sel < mt_top) mt_top = menu_sel;
    if (menu_sel >= mt_top + MT_ROWS) mt_top = menu_sel - MT_ROWS + 1;
    if (mt_top > mt_n - MT_ROWS) mt_top = mt_n - MT_ROWS;
    if (mt_top < 0) mt_top = 0;
}
/* the game's macros read, and the rows made again, the highlight staying on what it was on */
static void mt_refresh(void) {
    int on = menu_screen == MENU_MACROS && menu_sel >= 0 && menu_sel < mt_n ? mt_list[menu_sel] : -1, same = mt_old_ok;
    macros_now(mt_now, mt_now_plans);
    for (int k = 0; k < 5; k++) same &= mt_old_ids[k] == (k < game_party.n ? game_party.m[k].id : 0xFF);
    mt_n = 0;
    mt_list[mt_n++] = MT_FILL;
    if (same && memcmp(mt_old, mt_now, MACROS_SIZE)) mt_list[mt_n++] = MT_BACK;
    for (int i = 0; i < mt_nplans; i++) mt_list[mt_n++] = mt_plan[i];
    if (menu_screen != MENU_MACROS) return;
    menu_sel = 0;
    for (int i = 0; i < mt_n; i++) if (mt_list[i] == on) menu_sel = i;
    mt_keep_visible();
}
/* before the first change since they were opened: how they were, to be put back */
static void mt_keep_old(void) {
    if (mt_changed) return;
    mt_changed = mt_old_ok = 1;
    memcpy(mt_old, mt_now, MACROS_SIZE);
    memcpy(mt_old_plans, mt_now_plans, MACROS_N);
    for (int k = 0; k < 5; k++) mt_old_ids[k] = k < game_party.n ? game_party.m[k].id : 0xFF;
}
/* Your macros: what was changed there, changed in the game (each frame while it is open, and as it closes) */
static void game_prep_apply(void) {
    if (macro_page() < 1 || !memcmp(prep_m, mt_now, MACROS_SIZE)) return;
    mt_keep_old();
    for (int s = 0; s < MACROS_N; s++)
        if (memcmp(prep_m + s * MACRO_LEN, mt_now + s * MACRO_LEN, MACRO_LEN)) macros_put(s, prep_m + s * MACRO_LEN, MP_OWN);
    mt_refresh();
    memcpy(prep_m, mt_now, MACROS_SIZE);
}
static void macro_page_open(int i) {
    game_prep_apply();
    if (menu_screen == MENU_MACROS) mt_sel = menu_sel;
    prep_boss = PREP_GAME;
    prep_pick = prep_copy = prep_grab = -1;
    prep_note[0] = 0;
    mt_pick = 0;
    memcpy(prep_m, mt_now, MACROS_SIZE);
    if (i == 0) {
        menu_screen = MENU_MACROS;
        menu_sel = mt_sel < mt_n ? mt_sel : 0;
        mt_keep_visible();
    } else if (i == 1) {
        menu_screen = MENU_ARENA_PREP;
        prep_slot = mt_letter;
        prep_row = -1;                               /* on the letters */
        prep_btn = 0;
    } else {
        macros_read_file();
        menu_screen = MENU_ARENA_TPL;
        menu_sel = 0;
        tpl_btn = 0;
    }
}
static void macro_menu_open(void) {
    macros_party_now(&game_party);
    if (!game_party.n) return;
    memset(&game_src, 0, sizeof game_src);
    game_src.name = "Your macros";
    game_src.n = (uint8_t)game_party.n;
    for (int k = 0; k < game_party.n; k++) {
        game_src.party[k].id = game_party.m[k].id;
        game_src.party[k].level = game_party.m[k].c[9];
    }
    memcpy(game_src.items, game_party.items, 40);
    if (!arena_faces) arena_faces = ui_portraits_init() > 0;
    uint64_t t0 = SDL_GetTicksNS();                  /* everything this party can do, worked out once */
    mt_nplans = macros_list(&game_party, mt_plan, MP_END);
    for (int i = 0; i < mt_nplans; i++) {
        int v = mt_plan[i];
        macros_make(&game_party, v, mt_turns[v]);
        mt_odds[v] = macros_often(&game_party, v);
        mt_who[v] = macros_in_combo(&game_party, v);
        mt_rounds[v][0] = macros_rounds(&game_party, mt_turns[v], 0);
        mt_rounds[v][1] = macros_rounds(&game_party, mt_turns[v], 1);
    }
    memset(mt_can, 0, sizeof mt_can);
    for (int i = 0; i < mt_nplans; i++) mt_can[mt_plan[i]] = 1;
    for (int v = 1; v < MP_END; v++) {               /* (one with the same turns as another isn't in the list, nor a */
        uint8_t t[MACRO_LEN];                        /* combination that isn't found: a letter may hold it all the same) */
        if (!mt_can[v]) mt_can[v] = v < MP_COMBO ? (uint8_t)macros_make(&game_party, v, t) : macros_in_combo(&game_party, v) != 0;
    }
    macros_fill(&game_party, mt_set, mt_set_plans);
    SDL_Log("macro templates: %d ready-made for the %d in the party, %.1f ms", mt_nplans, game_party.n, (double)(SDL_GetTicksNS() - t0) / 1e6);
    mt_changed = 0;
    mt_letter = macros_window_letter();
    mt_top = mt_sel = 0;
    menu_opened = SDL_GetTicks();
    mt_refresh();
    macro_page_open(0);
}
static void macro_menu_close(void) {
    game_prep_apply();
    prep_boss = -1;
    menu_close();
}

/* a row's name, and what a letter holds, in a word or two */
static const char *mt_row_name(int v) {
    static char t[80];
    int last = 7;
    if (v == MT_BACK) return "Put mine back";
    if (v != MT_FILL) return macros_name(v);
    while (last > 0 && !mt_set_plans[last]) last--;
    snprintf(t, sizeof t, last > 0 ? "Fill %c to %c" : "Fill %c", 'A', 'A' + last);
    return t;
}
static const char *mt_holds(const uint8_t *set, const uint8_t *plans, int s) {
    return macro_empty(set, s) ? "Empty" : macros_name(mt_can[plans[s]] ? plans[s] : MP_OWN);   /* (one they can't do now: its name isn't it) */
}
static void mt_put(void) {                       /* the highlighted plan, in the letter chosen */
    int v = menu_sel >= 0 && menu_sel < mt_n ? mt_list[menu_sel] : MT_FILL;
    if (v >= MP_END) return;
    mt_keep_old();
    macros_put(mt_letter, mt_turns[v], v);
    snprintf(prep_note, sizeof prep_note, "%c is now %s", 'A' + mt_letter, TR(macros_name(v)));
    prep_note_until = SDL_GetTicks() + 2600;
    mt_pick = 0;
    mt_letter = (mt_letter + 1) % MACROS_N;      /* (the next one goes to the next letter, if they like) */
    mt_refresh();
}
static void mt_ok(void) {
    int v = menu_sel >= 0 && menu_sel < mt_n ? mt_list[menu_sel] : MT_FILL;
    if (mt_pick) { mt_put(); return; }
    if (v == MT_FILL) {
        mt_keep_old();
        for (int s = 0; s < MACROS_N; s++) if (mt_set_plans[s]) macros_put(s, mt_set + s * MACRO_LEN, mt_set_plans[s]);
        mt_refresh();
        prep_say("They are in. Put mine back undoes it.");
    } else if (v == MT_BACK) {
        macros_write(mt_old, mt_old_plans);
        mt_refresh();
        prep_say("Your macros are as they were");
    } else mt_pick = 1;
}
static void mt_scroll(int d) {
    mt_top += d;
    if (mt_top > mt_n - MT_ROWS) mt_top = mt_n - MT_ROWS;
    if (mt_top < 0) mt_top = 0;
}
static void mt_input(int up, int down, int left, int right, int ok) {
    if (mt_pick) {                                   /* a letter: any arrow */
        if (left || up) mt_letter = (mt_letter + MACROS_N - 1) % MACROS_N;
        if (right || down) mt_letter = (mt_letter + 1) % MACROS_N;
        if (ok) mt_ok();
        return;
    }
    if (up) menu_sel = (menu_sel + mt_n - 1) % mt_n;
    if (down) menu_sel = (menu_sel + 1) % mt_n;
    if (up || down) { mt_keep_visible(); prep_note[0] = 0; }      /* (what was said was about the row they were on) */
    if (ok || (right && mt_list[menu_sel] < MP_END)) mt_ok();
}
static void mt_tap(int kind, int ix) {
    if (kind == HIT_JUP || kind == HIT_JDOWN) { mt_scroll(kind == HIT_JUP ? -1 : 1); return; }
    if (kind == HIT_PAGE && ix >= 100 && ix < 100 + MACROS_N) {   /* a letter: the chosen plan goes there */
        mt_letter = ix - 100;
        if (mt_pick) mt_put();
        return;
    }
    menu_sel = ix >= 300 ? ix - 300 : ix;            /* a row (300 on: while a letter is awaited, another plan after all) */
    mt_pick = 0;
    prep_note[0] = 0;
    mt_ok();
}
static uint64_t mt_sig(void) {
    uint64_t h = 1469598103934665603ull;
    if (macro_page() < 0) return 0;
    for (int i = 0; i < MACROS_SIZE; i++) h = (h ^ mt_now[i]) * 1099511628211ull;
    for (int i = 0; i < MACROS_N; i++) h = (h ^ mt_now_plans[i]) * 1099511628211ull;
    h = (h ^ (uint64_t)mt_n) * 1099511628211ull;
    h = (h ^ (uint64_t)mt_top) * 1099511628211ull;
    h = (h ^ (uint64_t)mt_pick) * 1099511628211ull;
    return (h ^ (uint64_t)mt_letter) * 1099511628211ull;
}

/* the launcher fills the window: units of 1/224 of its height (narrow windows:
 * 1/300 of the width), its content in a 224-tall column in the middle; the
 * emblem (drawn under it, launcher_backdrop) is centred this far down */
#define LAUNCH_EMBLEM_Y 47.0f
static float launch_scale(int ow, int oh) { return fminf((float)oh / 224.0f, (float)ow / 300.0f); }
static MenuHit menu_hits[64];
static int n_menu_hits;
static SDL_FRect menu_panel;                     /* where the panel is, render pixels */
static SDL_Texture *emblem_tex, *halo_tex;       /* the launcher's emblem (emblem_make) */
static SDL_Texture *mote_tex;                    /* Menu particles: a round light, soft at its edge (mote_make) */
static int emblem_n;
static SDL_Texture *menu_tex;
/* The menus' picture is as large as their panel, in the launcher and under the film's words as the window. Most of it is
 * empty, and from one drawing to the next little of it changes: a word fades in, the highlight goes down a row. Cleared,
 * and sent to the graphics card, whole (twenty megabytes at 3440 x 1440) it held up the film at every fading word. So it is
 * drawn in two places by turns, each with a note of the tiles it was drawn into (hdtext_track): only those are cleared, and
 * compared with the other place's, which is what the card has; and what differs is sent, in a few pieces */
static uint32_t *menu_place[2];
static uint8_t *menu_tiles[2];
static uint32_t *menu_buf;                       /* the one drawn last */
static int menu_on_card;                         /* menu_tex holds it */
static int menu_tex_w, menu_tex_h;
static uint64_t menu_drawn;                      /* what the texture shows (menu_signature) */

static int m_ttf;                                /* drawing into menu_buf with the TrueType font */
static UiCanvas m_cv;
static float m_S, m_ox, m_oy;                    /* render pixels per unit; the panel's top left */
static int m_alpha = 255;                        /* m_text's: the film's words fade by it */
static float m_seq = 1.0f;                       /* m_box's and m_frame's, 0..1: the launcher's words coming in (seq_in) */

static float m_debug_scale(float cap) {          /* SDL's font: capitals 7 of its 8 pixels */
    float k = floorf(cap * m_S / 7.0f + 0.3f);
    return k < 1.0f ? 1.0f : k;
}
static void m_box(float x0, float y0, float x1, float y1, float r, uint32_t top, uint32_t bottom, int alpha) {
    if (m_seq < 1.0f) alpha = (int)((float)alpha * m_seq);
    if (m_ttf) {
        ui_round_rect_v(&m_cv, x0 * m_S, y0 * m_S, x1 * m_S, y1 * m_S, r * m_S, top, bottom, alpha);
        return;
    }
    SDL_SetRenderDrawColor(renderer, (Uint8)(top >> 16), (Uint8)(top >> 8), (Uint8)top, (Uint8)alpha);
    SDL_FRect f = {m_ox + x0 * m_S, m_oy + y0 * m_S, (x1 - x0) * m_S, (y1 - y0) * m_S};
    SDL_RenderFillRect(renderer, &f);
}
static void m_frame(float x0, float y0, float x1, float y1, float r, uint32_t c, int alpha) {
    if (m_seq < 1.0f) alpha = (int)((float)alpha * m_seq);
    if (m_ttf) {
        ui_round_frame(&m_cv, x0 * m_S, y0 * m_S, x1 * m_S, y1 * m_S, r * m_S, fmaxf(1.0f, 0.35f * m_S), c, alpha);
        return;
    }
    SDL_SetRenderDrawColor(renderer, (Uint8)(c >> 16), (Uint8)(c >> 8), (Uint8)c, (Uint8)alpha);
    SDL_FRect f = {m_ox + x0 * m_S, m_oy + y0 * m_S, (x1 - x0) * m_S, (y1 - y0) * m_S};
    SDL_RenderRect(renderer, &f);
}
/* The launcher's words coming in one after another when its menu appears (PsiLok, 2026-12-20: "When the menu appears,
 * have all the text sequence in"; ui.menu_sequence, on): each fades in and slides to its place, a little after the one
 * before. seq_in(step) sets the fade for what is drawn next and gives how far it still has to come, in units;
 * seq_end() puts things back. While it lasts the menu is drawn anew each frame (seq_sig, in menu_signature). */
#define SEQ_STEP 0.075f                          /* seconds from one to the next */
#define SEQ_TIME 0.32f                           /* ... and each takes this long */
static float seq_t0 = -100.0f;                   /* when the menu appeared (menu_time) */
static int seq_last;                             /* the last step drawn: when that one is in, it is over */
static float menu_time(void) {                   /* seconds; under a script its steps, so its pictures repeat */
    return test_menu_script ? (float)menu_script_passes / 60.0f : (float)SDL_GetTicks() / 1000.0f;
}
static float seq_in(int step) {
    float k = (menu_time() - seq_t0 - SEQ_STEP * (float)step) / SEQ_TIME;
    if (step > seq_last) seq_last = step;
    k = k <= 0.0f ? 0.0f : k >= 1.0f ? 1.0f : 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k);
    m_seq = k;
    m_alpha = (int)(255.0f * k);
    return (1.0f - k) * 12.0f;
}
static void seq_end(void) {
    m_seq = 1.0f;
    m_alpha = 255;
}
static uint64_t seq_sig(void) {
    float t = menu_time() - seq_t0;
    return t < SEQ_STEP * (float)seq_last + SEQ_TIME + 0.05f ? 1u + (uint64_t)(t * 240.0f + 2000.0f) : 0;
}
/* The launcher's words are written in English; each is drawn in the player's language (the flag beside the Discord
 * button: translate_ui_load), looked up whole as it is written -- here, before it is measured, so it keeps its size
 * (the launcher makes room for its words; the modern text's own look-up would shrink a longer one); m_wrap looks its
 * paragraph up before it breaks it into lines */
static float m_width(const char *s, float cap) {
    s = TR(s);
    if (m_ttf) return ui_text_width(s, cap * m_S) / m_S;
    return 8.0f * m_debug_scale(cap) * (float)strlen(s) / m_S;
}
/* at (x, baseline); align 0 left, 1 right of x, 2 centred on it */
static void m_text(float x, float base, float cap, const char *s, uint32_t c, int align) {
    s = TR(s);
    if (align) x -= m_width(s, cap) / (align == 1 ? 1.0f : 2.0f);
    if (m_ttf) {
        ui_text(&m_cv, x * m_S, base * m_S, cap * m_S, s, c, m_alpha);
        return;
    }
    float k = m_debug_scale(cap);
    SDL_SetRenderScale(renderer, k, k);
    SDL_SetRenderDrawColor(renderer, (Uint8)(c >> 16), (Uint8)(c >> 8), (Uint8)c, 255);
    SDL_RenderDebugText(renderer, (m_ox + x * m_S) / k, (m_oy + base * m_S) / k - 7.0f, s);
    SDL_SetRenderScale(renderer, 1, 1);
}
/* a heading (PsiLok, 2026-12-04: "BOLD and all Caps and trail an offset"): bold capitals, with copies of them stepping
 * off down and right behind in `trail` (0: none), fading; align as m_text's */
#define HEAD_STEPS 3
#define HEAD_TRAIL 0x8A5214                  /* a gold heading's copies */
#define HEAD_STEP  0.10f                         /* each copy this far on, in capital heights */
static float m_head_width(const char *s, float cap) {
    s = TR(s);
    if (m_ttf) return ui_heading_width(s, cap * m_S) / m_S;
    return m_width(s, cap);
}
static void m_head(float x, float base, float cap, const char *s, uint32_t c, uint32_t trail, int align) {
    s = TR(s);
    if (align) x -= m_head_width(s, cap) / (align == 1 ? 1.0f : 2.0f);
    if (!m_ttf) {                                /* (SDL's font: capitals, as they come) */
        char up[160];
        size_t i = 0;
        for (; s[i] && i + 1 < sizeof up; i++) up[i] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
        up[i] = 0;
        m_text(x, base, cap, up, c, 0);
        return;
    }
    float d = fmaxf(HEAD_STEP * cap, 0.45f / m_S);   /* (at least about half a pixel a step) */
    if (trail)
        for (int k = HEAD_STEPS; k >= 1; k--)
            ui_heading(&m_cv, (x + d * (float)k) * m_S, (base + d * (float)k) * m_S, cap * m_S, s, trail,
                       m_alpha * (HEAD_STEPS + 1 - k) / (HEAD_STEPS + 1) + (k == 1 ? m_alpha / 6 : 0));
    ui_heading(&m_cv, x * m_S, base * m_S, cap * m_S, s, c, m_alpha);
}
/* The highlighted choice (ui.highlight): the gold bar; or, an experiment (PsiLok, 2026-12-20: "the text be surrounded
 * in a bounding box with a particle effects and glowing text when highlighted"), a framed box with its words alight
 * -- drawn here once, with the rest -- and lights round it that move, drawn over the menu each frame (glow_draw). */
static struct { SDL_FRect box; float r, k; int on; } glow;   /* the box, in the window's pixels */
static int glow_style(void) { return m_ttf && !SDL_strcasecmp(setting("ui.highlight"), "glow"); }
/* the highlight behind a choice; 1: its words go in light (m_head_glow), not ink */
static int m_select(float x0, float y0, float x1, float y1, float r) {
    if (!glow_style()) {
        m_box(x0, y0, x1, y1, r, C_GOLD, C_GOLD_LOW, 255);
        return 0;
    }
    m_box(x0, y0, x1, y1, r, C_GOLD, C_GOLD_LOW, 46);
    m_frame(x0 - 1.0f, y0 - 1.0f, x1 + 1.0f, y1 + 1.0f, r + 1.0f, 0xFFA928, 42);   /* a little light outside it */
    m_frame(x0 - 0.5f, y0 - 0.5f, x1 + 0.5f, y1 + 0.5f, r + 0.5f, 0xFFA928, 96);
    m_frame(x0, y0, x1, y1, r, C_GOLD, 255);
    m_frame(x0 + 0.3f, y0 + 0.3f, x1 - 0.3f, y1 - 0.3f, r - 0.3f, C_GOLD, 255);
    glow.box = (SDL_FRect){m_ox + x0 * m_S, m_oy + y0 * m_S, (x1 - x0) * m_S, (y1 - y0) * m_S};
    glow.r = fminf(r, (y1 - y0) / 2.0f) * m_S;
    glow.k = m_seq;                                  /* (coming in with its words: seq_in) */
    glow.on = 1;
    return 1;
}
/* a heading alight: the words pale gold over copies of themselves spread round, fainter the further out */
static void m_head_glow(float x, float base, float cap, const char *s) {
    static const float DIR[8][2] = {{1, 0}, {0.7f, 0.7f}, {0, 1}, {-0.7f, 0.7f}, {-1, 0}, {-0.7f, -0.7f}, {0, -1}, {0.7f, -0.7f}};
    s = TR(s);
    for (int ring = 3; ring >= 1; ring--) {
        float d = fmaxf(0.09f * cap, 0.5f / m_S) * (float)ring;
        for (int k = 0; k < 8; k++)
            ui_heading(&m_cv, (x + DIR[k][0] * d) * m_S, (base + DIR[k][1] * d) * m_S, cap * m_S, s, 0xFFA928,
                       m_alpha * (ring == 1 ? 72 : ring == 2 ? 38 : 18) / 255);
    }
    ui_heading(&m_cv, x * m_S, base * m_S, cap * m_S, s, 0xFFF3D2, m_alpha);
}

/* word-wrapped to `width` from x, at most `lines` lines; centre: each line
 * centred in the width. The lines it took; c 0: only counted, not drawn. A line breaks at a blank, or between two
 * letters of a script that puts none between its words (Chinese, Japanese), but not before its closing marks */
static uint32_t m_cp(const char *s, int *len) {          /* the character at s (UTF-8), its bytes in *len */
    const unsigned char *u = (const unsigned char *)s;
    if (u[0] < 0x80 || !u[1]) { *len = 1; return u[0]; }
    if (u[0] < 0xE0) { *len = 2; return (uint32_t)(u[0] & 31) << 6 | (u[1] & 63); }
    if (u[0] < 0xF0 || !u[2]) { *len = u[2] ? 3 : 2; return (uint32_t)(u[0] & 15) << 12 | (uint32_t)(u[1] & 63) << 6 | (u[2] & 63); }
    *len = u[3] ? 4 : 3;
    return (uint32_t)(u[0] & 7) << 18 | (uint32_t)(u[1] & 63) << 12 | (uint32_t)(u[2] & 63) << 6 | (u[3] & 63);
}
static int m_wide(uint32_t c) { return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF); }
static int m_no_break_before(uint32_t c) {
    return c == 0x3001 || c == 0x3002 || c == 0xFF0C || c == 0xFF0E || c == 0xFF01 || c == 0xFF1F || c == 0xFF1A ||
           c == 0xFF09 || c == 0x300D || c == 0x300F || c == 0x30FC || c == 0x3063 || c == 0x30C3 || c == '.' || c == ',' ||
           c == '!' || c == '?' || c == ':' || c == ')';
}
static int m_wrap(float x, float base, float width, float line_h, int lines, float cap, const char *s, uint32_t c,
                  int centre) {
    char line[512];
    int drawn = 0;
    s = TR(s);
    while (*s && lines-- > 0) {
        while (*s == ' ') s++;
        int fit = 0, i = 0;
        for (;;) {                                   /* as many whole words as fit */
            int len;
            while (s[i] && s[i] != ' ') {            /* to the word's end: a blank, or a break between wide letters */
                uint32_t a = m_cp(s + i, &len), b;
                int blen;
                i += len;
                if (!s[i]) break;
                b = m_cp(s + i, &blen);
                if ((m_wide(a) || m_wide(b)) && b != ' ' && !m_no_break_before(b) && !(a < 0x80 && b < 0x80)) break;
            }
            if (i >= (int)sizeof line) break;
            memcpy(line, s, (size_t)i);
            line[i] = 0;
            if (fit && m_width(line, cap) > width) break;
            fit = i;
            if (!s[i]) break;
            if (s[i] == ' ') i++;
        }
        if (!fit) break;
        memcpy(line, s, (size_t)fit);
        line[fit] = 0;
        if (c) m_text(centre ? x + width / 2 : x, base, cap, line, c, centre ? 2 : 0);
        s += fit;
        base += line_h;
        drawn++;
    }
    return drawn;
}
static void m_arrow(float cx, float cy, float size, int dir, uint32_t c) {   /* dir 0 down, 1 up, 2 right, 3 left */
    if (m_ttf) ui_triangle(&m_cv, cx * m_S, cy * m_S, size * m_S, dir, c, 255);
    else m_text(cx, cy + size * 0.8f, size * 1.2f, dir == 3 ? "<" : ">", c, 2);
}
static void m_hit(float x0, float y0, float x1, float y1, int kind, int index) {
    if (n_menu_hits >= (int)(sizeof menu_hits / sizeof menu_hits[0])) return;
    MenuHit *h = &menu_hits[n_menu_hits++];
    h->x0 = m_ox + x0 * m_S;
    h->y0 = m_oy + y0 * m_S;
    h->x1 = m_ox + x1 * m_S;
    h->y1 = m_oy + y1 * m_S;
    h->kind = kind;
    h->index = index;
}

/* m_shift: from here on, x = 0 is dx units right (a whole number of pixels), for a page drawn beside the rail;
 * m_unshift puts it back */
typedef struct { UiCanvas cv; float ox; } MShift;
static MShift m_shift(float dx) {
    MShift was = {m_cv, m_ox};
    int px = (int)floorf(dx * m_S + 0.5f);
    if (m_ttf) { m_cv.px += px; m_cv.x0 -= px; m_cv.x1 -= px; }
    m_ox += (float)px;
    return was;
}
static void m_unshift(MShift was) { m_cv = was.cv; m_ox = was.ox; }

/* The rail (PsiLok, 2026-12-04, of Settings' pages down the left and Back under them: "move Back on the other screens
 * too, and repeat the same layout we made for settings for those menus"): a screen's pages down the left from
 * RAIL_TOP, the one open lit (gold while the keys are on the list, navy with a gold mark otherwise), and Back under them,
 * rose, apart from the gold and the navy. `dim`: a bit for each page not to be had here; tappable 0: the pages are only
 * shown (a screen inside one). Its width, for the page beside it */
#define RAIL_TOP   30.5f
#define RAIL_EXTRA 70.0f                         /* a railed screen's panel: this much wider than the 288 it was */
static void draw_back_pill(float x0, float x1, float b0, int focus) {
    float b1 = b0 + 13.0f, r = 6.5f, mid = (b0 + b1) / 2.0f;
    if (focus) m_box(x0 - 1.6f, b0 - 1.6f, x1 + 1.6f, b1 + 1.6f, r + 1.6f, C_GOLD, C_GOLD_LOW, 255);
    m_box(x0, b0, x1, b1, r, focus ? 0xE86A7E : 0xB8485C, focus ? 0xB83A52 : 0x7E2A3E, 255);
    if (!focus) m_frame(x0, b0, x1, b1, r, 0xF29AA8, 120);
    float lw = m_head_width("Back", 4.0f), lx = (x0 + x1) / 2.0f - (lw + 6.0f) / 2.0f;
    m_arrow(lx + 1.8f, mid, 3.4f, 3, 0xFFFFFF);
    m_head(lx + 6.0f, mid + 2.0f, 4.0f, "Back", 0xFFFFFF, 0, 0);
    m_hit(x0, b0, x1, b1, HIT_BACK, 0);
}
static float draw_rail(const char *const *names, int n, int open, int focus, int back_focus, int tappable, unsigned dim,
                       float bottom) {
    const float pad = 10.0f, cap = 4.0f;
    float side = 48.0f;
    for (int i = 0; i < n; i++) side = fmaxf(side, m_head_width(names[i], cap) + 16.0f);
    float y = RAIL_TOP, h = fminf(15.0f, (bottom - RAIL_TOP - 19.0f) / (float)n - 2.0f);
    for (int i = 0; i < n; i++, y += h + 2.0f) {
        int on = i == open, lit = on && focus, off = (int)(dim >> i & 1u);
        if (lit) m_box(pad, y, pad + side, y + h, h / 2, C_GOLD, C_GOLD_LOW, 255);
        else if (on) {
            m_box(pad, y, pad + side, y + h, h / 2, 0x3A4C8E, 0x2A3870, 255);
            m_box(pad + 2.2f, y + 3.5f, pad + 3.6f, y + h - 3.5f, 0.7f, C_GOLD, C_GOLD_LOW, 255);   /* a mark: open */
        }
        m_head(pad + 8.0f, y + h / 2 + cap / 2, cap, names[i], lit ? C_INK : on ? C_TEXT : off ? C_DIM : C_SOFT, 0, 0);
        if (tappable && !off) m_hit(pad, y, pad + side, y + h, HIT_RAIL, i);
    }
    draw_back_pill(pad, pad + side, y + 4.0f, back_focus);
    float x = pad + side + 7.0f;
    m_box(x - 3.75f, RAIL_TOP, x - 3.25f, bottom, 0, C_RULE, C_RULE, 60);   /* between */
    return side;
}

/* the gamepad's own names for its buttons, for the hints */
static const char *pad_button_name(SDL_GamepadButton b) {
    switch (pad ? SDL_GetGamepadButtonLabel(pad, b) : SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
    default: return b == pad_of[IN_B] ? "B" : b == pad_of[IN_C] ? "C" : pad_label(b);   /* (the Mega Drive's names) */
    }
}
/* the menus' third button (a mod deleted, a song made the launcher's, a button left without): the north one, or where
 * the player has given that to OK, back or Start, a face button that has none of them */
static SDL_GamepadButton pad_third(void) {
    static const SDL_GamepadButton FACE[4] = {SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_SOUTH,
                                              SDL_GAMEPAD_BUTTON_EAST};
    int i = 0;
    while (i < 3 && (FACE[i] == pad_of[IN_C] || FACE[i] == pad_of[IN_B] || FACE[i] == pad_of[IN_START])) i++;
    return FACE[i];
}
static const char *pad_shoulder_names(void) {
    switch (pad ? SDL_GetGamepadType(pad) : SDL_GAMEPAD_TYPE_UNKNOWN) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return MOBILE ? "L1 / R1" : "LB / RB";   /* handhelds pass for an Xbox pad */
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "L / R";
    default: return "L1 / R1";
    }
}

/* how to drive the menu with what's in use: touch, a gamepad, the keyboard */
static void menu_hint(char *out, size_t n) {
    const char *sep = m_ttf ? "   \xC2\xB7   " : "   ";
    int settings_screen = menu_screen == MENU_SETTINGS;
    if (menu_screen == MENU_REWIND) {
        int pad_in = menu_last_pad && pad;
        if (touch_visible()) snprintf(out, n, "Tap a picture to go back there%sTap outside to stay", sep);
        else if (pad_in) snprintf(out, n, "Choose%s%s go back there%s%s stay", sep, pad_button_name(pad_of[IN_C]), sep,
                                  pad_button_name(pad_of[IN_B]));
        else snprintf(out, n, "Arrows choose%sEnter go back there%sEsc stay", sep, sep);
        return;
    }
    if (menu_screen == MENU_JOURNAL) {                   /* the pages; scroll, choose, a hint */
        int pad_in = menu_last_pad && pad;
        char what[64];
        const char *ok_name = pad_in ? pad_button_name(pad_of[IN_C]) : "Enter";
        if (touch_visible()) snprintf(what, sizeof what, "%s", j_tab == JT_STORY ? "Tap the arrows to scroll" : "Tap the box for a hint");
        else if (j_tab == JT_STORY) snprintf(what, sizeof what, "Up / Down scroll");
        else if (j_tab == JT_GUILD) snprintf(what, sizeof what, "Up / Down choose, %s hint", ok_name);
        else snprintf(what, sizeof what, "%s hint", ok_name);
        if (touch_visible()) snprintf(out, n, "Tap a page's name%s%s%sTap outside to go back", sep, what, sep);
        else if (pad_in)
            snprintf(out, n, "%s page%s%s%s%s back", pad_shoulder_names(), sep, what, sep, pad_button_name(pad_of[IN_B]));
        else snprintf(out, n, "Left / Right page%s%s%sEsc back", sep, what, sep);
        return;
    }
    if (settings_screen && buttons_page() && (menu_sel >= 0 || bind_wait)) {   /* the Buttons page: a new one */
        int pad_in = menu_last_pad && pad;
        if (bind_wait) snprintf(out, n, br_col(bind_row) ? "Press the new key%sEsc leaves it as it was"
                                                         : "Press the new button%sBack leaves it as it was", sep);
        else if (touch_visible()) snprintf(out, n, "Tap a key or button to change it%sTap outside to go back", sep);
        else if (pad_in && br_can_clear(menu_sel))
            snprintf(out, n, "Choose%s%s change%s%s clear%s%s back", sep, pad_button_name(pad_of[IN_C]), sep,
                     pad_button_name(pad_third()), sep, pad_button_name(pad_of[IN_B]));
        else if (pad_in)
            snprintf(out, n, "Choose%s%s change%s%s back", sep, pad_button_name(pad_of[IN_C]), sep, pad_button_name(pad_of[IN_B]));
        else if (br_can_clear(menu_sel)) snprintf(out, n, "Arrows choose%sEnter change%sDel clear%sEsc back", sep, sep, sep);
        else snprintf(out, n, "Arrows choose%sEnter change%sEsc back", sep, sep);
        return;
    }
    if (settings_screen && !page_now()->n) {             /* a page to read: only the pages to turn */
        if (touch_visible()) snprintf(out, n, "Tap a page's name%sTap outside to go back", sep);
        else if (menu_last_pad && pad)
            snprintf(out, n, "Up / Down or %s page%s%s back", pad_shoulder_names(), sep, pad_button_name(pad_of[IN_B]));
        else snprintf(out, n, "Up / Down or Tab page%sEsc back", sep);
        return;
    }
    if (menu_screen == MENU_MACROS) {                    /* the ready-made macros */
        int pad_in = menu_last_pad && pad, all = menu_sel >= 0 && menu_sel < mt_n && mt_list[menu_sel] >= MP_END;
        const char *okn = pad_in ? pad_button_name(pad_of[IN_C]) : "Enter", *bk = pad_in ? pad_button_name(pad_of[IN_B]) : "Esc";
        if (touch_visible()) snprintf(out, n, "Tap a macro, then its letter%sTap outside to go back", sep);
        else if (mt_pick) snprintf(out, n, "Arrows a letter%s%s put it there%s%s not now", sep, okn, sep, bk);
        else snprintf(out, n, "Up / Down choose%s%s %s%s%s next page%s%s back", sep, okn, TR(all ? "do it" : "pick its letter"), sep,
                      pad_in ? pad_shoulder_names() : "Tab", sep, bk);
        return;
    }
    if (menu_screen == MENU_ARENA_PREP || menu_screen == MENU_ARENA_TPL) {
        int pad_in = menu_last_pad && pad;
        const char *okn = pad_in ? pad_button_name(pad_of[IN_C]) : "Enter", *bk = pad_in ? pad_button_name(pad_of[IN_B]) : "Esc";
        if (touch_visible()) snprintf(out, n, "Tap to choose and change%sTap outside to go back", sep);
        else if (menu_screen == MENU_ARENA_TPL)
            snprintf(out, n, macro_page() >= 0 ? "Up / Down a set%sLeft / Right Load or Save%s%s do it%s%s back"
                                               : "Up / Down a template%sLeft / Right Load or Save%s%s do it%s%s back", sep, sep, okn, sep, bk);
        else if (prep_pick >= 0) snprintf(out, n, "Up / Down choose%sLeft / Right a page%s%s set it%s%s back", sep, sep, okn, sep, bk);
        else if (prep_copy >= 0) snprintf(out, n, "Left / Right a letter%s%s copy it there%s%s cancel", sep, okn, sep, bk);
        else if (prep_grab >= 0) snprintf(out, n, "Up / Down move the turn%s%s put it down", sep, okn);
        else snprintf(out, n, macro_page() >= 0 ? "Left / Right change%s%s list all%s%s next page%s%s back"
                                                : "Left / Right change%s%s list all%s%s macro%s%s back", sep, okn, sep,
                      pad_in ? pad_shoulder_names() : "Tab", sep, bk);
        return;
    }
    if (menu_screen == MENU_ARENA) {
        if (touch_visible()) snprintf(out, n, "Tap a boss to fight it%sTap the arrows to scroll%sTap outside to go back", sep, sep);
        else if (menu_last_pad && pad)
            snprintf(out, n, "%s fight%sUp / Down choose%s%s next page%s%s back", pad_button_name(pad_of[IN_C]), sep, sep,
                     pad_shoulder_names(), sep, pad_button_name(pad_of[IN_B]));
        else snprintf(out, n, "Enter fight%sUp / Down choose%sLeft / Right page%sTab next page%sEsc back", sep, sep, sep, sep);
        return;
    }
    if (menu_screen == MENU_JUKEBOX) {
        if (touch_visible()) snprintf(out, n, "Tap a song to play or stop it%sTap outside to go back", sep);
        else if (menu_last_pad && pad)
            snprintf(out, n, "%s play / stop%s%s launcher song%sUp / Down choose%s%s back", pad_button_name(pad_of[IN_C]),
                     sep, pad_button_name(pad_third()), sep, sep, pad_button_name(pad_of[IN_B]));
        else if (menu_sel < 0) snprintf(out, n, "Left / Right what plays the songs%sDown the songs%sEsc back", sep, sep);
        else snprintf(out, n, "Enter play / stop%sL launcher song%sUp / Down choose%sTab what plays it%sEsc back",
                      sep, sep, sep, sep);
        return;
    }
    if (menu_screen == MENU_MODS_LIST) {
        if (touch_visible()) snprintf(out, n, "Tap a mod to switch it%sTap outside to go back", sep);
        else if (menu_last_pad && pad)
            snprintf(out, n, "%s on / off%s%s delete%s%s section%s%s back", pad_button_name(pad_of[IN_C]), sep,
                     pad_button_name(pad_third()), sep, pad_shoulder_names(), sep, pad_button_name(pad_of[IN_B]));
        else snprintf(out, n, "Enter on / off%sDel delete%sLeft / Right section%sEsc back", sep, sep, sep);
        return;
    }
    if (menu_screen == MENU_START) {
        if (touch_visible()) snprintf(out, n, "Tap one%sTap outside to go back", sep);
        else if (menu_last_pad && pad)
            snprintf(out, n, "%s open%sUp / Down choose%s%s back", pad_button_name(pad_of[IN_C]), sep, sep, pad_button_name(pad_of[IN_B]));
        else snprintf(out, n, "Enter open%sUp / Down choose%sEsc back", sep, sep);
        return;
    }
    if (menu_screen == MENU_WAVE || menu_screen == MENU_WAVE_SETUP || menu_screen == MENU_WAVE_RESULT) {
        int pad_in = menu_last_pad && pad;
        const char *okn = pad_in ? pad_button_name(pad_of[IN_C]) : "Enter", *bk = pad_in ? pad_button_name(pad_of[IN_B]) : "Esc";
        if (touch_visible()) snprintf(out, n, "Tap to choose%sTap outside to go back", sep);
        else if (menu_screen == MENU_WAVE)
            snprintf(out, n, "%s choose a run%sUp / Down%s%s next page%s%s back", okn, sep, sep,
                     pad_in ? pad_shoulder_names() : "Tab", sep, bk);
        else if (menu_screen == MENU_WAVE_SETUP)
            snprintf(out, n, "Arrows move%s%s pick or drop%s%s back", sep, okn, sep, bk);
        else snprintf(out, n, "Left / Right choose%s%s do it%s%s back", sep, okn, sep, bk);
        return;
    }
    if (menu_screen == MENU_LOAD) {
        const char *more = load_tabs() > 1 ? "more saves" : NULL;
        if (touch_visible()) snprintf(out, n, "Tap a save to play on from it%sTap outside to go back", sep);
        else if (menu_last_pad && pad)
            snprintf(out, n, "%s load%s%s%s%s%s back", pad_button_name(pad_of[IN_C]), sep, more ? "Left / Right " : "",
                     more ? more : "", more ? sep : "", pad_button_name(pad_of[IN_B]));
        else snprintf(out, n, "Enter load%s%s%s%sEsc back", sep, more ? "Left / Right " : "", more ? more : "", more ? sep : "");
        return;
    }
    if (menu_screen == MENU_LAUNCHER) {
        if (n) out[0] = 0;                           /* (none: the launcher names no keys) */
    } else if (touch_visible())
        snprintf(out, n, "%s%sTap outside to go back", settings_screen ? "Tap a setting to change it" : "Tap to choose", sep);
    else if (menu_last_pad && pad) {
        if (settings_screen && menu_sel < 0)
            snprintf(out, n, "Up / Down page%sRight open%s%s back", sep, sep, pad_button_name(pad_of[IN_B]));
        else if (settings_screen)
            snprintf(out, n, "Left / Right change%s%s page%s%s back", sep, pad_shoulder_names(), sep,
                     pad_button_name(pad_of[IN_B]));
        else
            snprintf(out, n, "%s choose%s%s back", pad_button_name(pad_of[IN_C]), sep, pad_button_name(pad_of[IN_B]));
    } else if (settings_screen && menu_sel < 0)
        snprintf(out, n, "Up / Down page%sRight open%sEsc back", sep, sep);
    else if (settings_screen)
        snprintf(out, n, "Left / Right change%sTab page%sEsc back", sep, sep);
    else
        snprintf(out, n, "Enter choose%sEsc back", sep);
}

/* Resume / Settings / Quit, and the quit question's answers */
static unsigned rows_off;                        /* rows drawn dim (bit i): the pause menu's Go back, in the Boss Arena */
/* the system menu's rows (and its question's), as the launcher's: bold capitals with their trail, the highlighted one
 * on gold; a rule before row `split` (none: -1) (PsiLok, 2026-12-05: "Lets clean up this menu") */
#define ROW_STEP 15.0f
#define ROW_SPLIT 6.0f                           /* the room the rule takes */
static float draw_rows(float W, const char *const *labels, int n, float y0, int split) {
    float a = y0;
    for (int i = 0; i < n; i++, a += ROW_STEP) {
        if (i == split) {
            m_box(14.0f, a + ROW_SPLIT / 2.0f - 1.25f, W - 14.0f, a + ROW_SPLIT / 2.0f - 0.75f, 0, C_RULE, C_RULE, 90);
            a += ROW_SPLIT;
        }
        float b = a + ROW_STEP - 2.0f;
        int sel = i == menu_sel, off = rows_off >> i & 1;
        if (sel) m_box(8.0f, a, W - 8.0f, b, 6.5f, C_GOLD, C_GOLD_LOW, 255);
        m_head(15.0f, a + 8.9f, 4.6f, labels[i], sel ? C_INK : off ? C_DIM : C_TEXT, sel ? 0xB0640E : off ? 0 : 0x4A68D8, 0);
        m_hit(8.0f, a, W - 8.0f, b, HIT_ROW, i);
    }
    return a;
}

/* A number setting (the volumes) is a slider: a bar filled to its value with a
 * knob there, then the value. Left / Right step it (held, they go on), a click
 * or a tap on the bar puts it there, and the mouse can drag it. */
#define SLIDER_W    110.0f
#define SLIDER_GRIP 4.0f                         /* its hit area reaches this far past the ends */
static int slider_drag = -1;                     /* the row whose knob the mouse is dragging */

static void draw_slider(const MenuItem *it, float x0, float x1, float mid, int sel, int off) {
    float f = (float)(setting_int(it->key) - it->lo) / (float)(it->hi - it->lo);
    f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    float x = x0 + (x1 - x0) * f, h = 1.3f, k = 2.9f;
    uint32_t track = off ? 0x3E4766 : sel ? 0xC9933A : 0x2C3A78;
    uint32_t fill_top = off ? C_DIM : sel ? C_INK_SOFT : 0xC4D3FF, fill_low = off ? C_DIM : sel ? C_INK : C_SOFT;
    uint32_t knob = off ? C_DIM : sel ? C_INK : C_TEXT;
    m_box(x0, mid - h, x1, mid + h, h, track, track, 255);
    if (x > x0 + 0.5f) m_box(x0, mid - h, x, mid + h, h, fill_top, fill_low, 255);
    if (it->lo < 100 && it->hi > 100) {          /* the overall volume: a mark at 100%, the game's own */
        float t = x0 + (x1 - x0) * (float)(100 - it->lo) / (float)(it->hi - it->lo);
        m_box(t - 0.35f, mid - 2.5f, t + 0.35f, mid + 2.5f, 0.0f, knob, knob, 150);
    }
    m_box(x - k, mid - k, x + k, mid + k, k, knob, knob, 255);
}

/* the slider under hit h, set from where the pointer is along it (render pixels) */
static void slider_to(const MenuHit *h, float rx) {
    const MenuItem *it = &page_now()->items[h->index];
    float grip = SLIDER_GRIP * m_S, x0 = h->x0 + grip, x1 = h->x1 - grip;
    float f = x1 > x0 ? (rx - x0) / (x1 - x0) : 0.0f;
    f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    item_set(it, it->lo + (int)lrintf(f * (float)(it->hi - it->lo) / (float)it->step) * it->step);
}

/* the mouse moved with its button held: the knob being dragged follows */
static void slider_drag_to(float rx) {
    if (menu_screen != MENU_SETTINGS) { slider_drag = -1; return; }
    for (int i = 0; i < n_menu_hits; i++)
        if (menu_hits[i].kind == HIT_SLIDER && menu_hits[i].index == slider_drag) {
            slider_to(&menu_hits[i], rx);
            return;
        }
}

/* a gamepad's Left / Right held on a slider goes on stepping, as a held key
 * does (the gamepad sends one press) */
static void menu_pad_repeat(void) {
    static uint64_t since, last;
    static int held;
    int dir = 0;
    if (pad && menu_screen == MENU_SETTINGS && menu_sel >= 0 && page_now()->n && page_now()->items[menu_sel].step) {
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) dir = -1;
        else if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) dir = 1;
    }
    uint64_t now = SDL_GetTicks();
    if (dir != held) { held = dir; since = last = now; return; }
    if (!dir || now - since < 400 || now - last < 60) return;
    last = now;
    item_change(&page_now()->items[menu_sel], dir);
}

/* ------------------------------------------------------------------ the settings' previews */
/* Settings > Display and Battles show what a setting does: a short clip with it off beside one
 * with it as chosen (clip.h). Made once from the player's ROM -- the port ships nothing of the
 * game -- by the game itself, windowless (psiv --headless --preview-scene), one clip at a time
 * in the background at a low priority, into the player's folder (previews/). Then kept. */
/* (text: the modern text and battle menus at that scale; 0 none) */
/* (launch: one of the launcher's Menu transitions' scenes, made only with those on) */
static int transitions_on(void);
typedef struct { const char *name, *scene, *args; int text, launch; } PreviewSpec;
static const PreviewSpec PREVIEWS[] = {
    /* the launcher's Menu transitions (2026-12-04; first since 12-26, for they take a few seconds and the settings' own
     * more than a minute: a first Continue or new game finds them made): the three planets' world maps, whole, for the
     * dive down to a save's spot as it starts (scene_start), and Aiedo's, for a new game's flight there (tour_play) */
    {"lmota", "walk", "--water 1 --wide 40 --walk-world 0 --map-pic 0:whole", 0, 1},
    {"ldezo", "walk", "--water 1 --wide 40 --walk-world 1 --map-pic 0:whole", 0, 1},
    {"laiedo", "town", "", 0, 1},
    {"lryk", "walk", "--water 1 --wide 40 --walk-world 2 --map-pic 0:whole", 0, 1},
    {"battle", "battle", "--depth 1:1 --fog 1 --fx 1 --weather 0", 1},   /* (the defaults; no rain but Weather's own) */
    {"depth0", "battle", "--depth 0:1 --fog 1 --fx 1 --weather 0", 1},
    {"depth2", "battle", "--depth 2:1 --fog 1 --fx 1 --weather 0", 1},
    {"fog0", "battle", "--depth 1:1 --fog 0 --fx 1 --weather 0", 1},
    {"fog2", "battle", "--depth 1:1 --fog 2 --fx 1 --weather 0", 1},
    {"fx0", "battle", "--depth 1:1 --fog 1 --fx 0 --weather 0", 1},
    {"fx2", "battle", "--depth 1:1 --fog 1 --fx 2 --weather 0", 1},
    {"camstep", "battle", "--depth 1:1 --fog 1 --fx 1 --weather 0 --no-pan", 1},   /* (was cam0: the Camera off
                                                                                   * now steps, 2026-11-19) */
    {"rain1", "battle", "--depth 1:1 --fog 1 --fx 1 --weather 1", 1},
    {"rain2", "battle", "--depth 1:1 --fog 1 --fx 1 --weather 2", 1},
    {"field", "field", "--water 1", 0},
    {"nowater", "field", "--water 1 --no-water", 0},
    {"notrees", "field", "--water 1 --no-trees", 0},
    /* (2026-11-19, PsiLok: a preview for every setting he named) */
    {"nostrike", "battle", "--depth 1:1 --fog 1 --fx 1 --weather 0 --no-strike", 1},
    {"opening", "opening", "--depth 1:1 --fog 1 --fx 1 --weather 0", 1},
    {"opening0", "opening", "--depth 1:1 --fog 1 --fx 1 --weather 0 --no-intro", 1},
    {"cards0", "menus", "--depth 1:2 --fog 1 --fx 1 --weather 0", 2},   /* (was menus: the figures now in the meters, 0.9.2) */
    {"menus0", "menus", "--depth 1:2 --fog 1 --fx 1 --weather 0 --no-battle-ui", 2},
    {"cards", "menus", "--depth 1:2 --fog 1 --fx 1 --weather 0 --battle-cards", 2},
    {"moves0", "moves", "--depth 1:1 --fog 1 --fx 1 --weather 0", 1},
    {"moves", "moves", "--depth 1:1 --fog 1 --fx 1 --weather 0 --moves", 1},
    {"softsh", "battle", "--depth 1:1 --fog 1 --fx 1 --weather 0 --soft-shadows", 1},
    {"plant0", "plant", "--depth 1:1 --fog 1 --fx 1 --weather 0", 1},
    {"plant", "plant", "--depth 1:1 --fog 1 --fx 1 --weather 0 --backdrops-3d", 1},
    {"sea", "sea", "--depth 1:1 --fog 1 --fx 1 --weather 0", 1},       /* (was Zio's stage: a spoiler, GitHub issue 27) */
    {"sea0", "sea", "--depth 1:1 --fog 1 --fx 1 --weather 0 --no-backdrops", 1},
    {"fieldw", "field", "--water 1 --wide 40", 0},
    {"fieldp", "field", "--water 1 --wide 40 --panels", 1},
    {"field10", "field", "--water 1 --wide 19", 0},       /* (the widescreen's other shapes: 16:10, 21:9) */
    {"field21", "field", "--water 1 --wide 106", 0},
};
#define N_PREVIEWS (int)(sizeof PREVIEWS / sizeof PREVIEWS[0])
#define PREVIEWS_VERSION "2"                         /* in the files' names: a new one makes them again */
/* each setting with a preview: the clip for each of its values, which value is off, and the one
 * shown beside Off while Off is chosen */
/* How a preview shows its clips. PK_CLIP: each fills its box (or the close-up). PK_FIT: each whole, at the box's
 * height, the box as wide as the widest (Widescreen). The rest draw the field as the game shows it now (Widescreen
 * as set) into a picture of their own: PK_TEAR the view panning, torn where V-Sync is off; PK_SCREEN a monitor,
 * the game in a window or filling it. */
enum { PK_CLIP, PK_FIT, PK_TEAR, PK_SCREEN };
typedef struct { const char *key; const char *clip[4]; int off, on, smooth; float cx, cy, cw; int kind; } PreviewOf;
/* (cx, cy, cw: a close-up, its centre and width as parts of the clip's; cw 0 = the whole clip) */
static const PreviewOf PREVIEW_OF[] = {
    {"video.filter", {"field", "field", "field", "field"}, 0, 1, 1},
    {"enhance.water", {"field", "nowater"}, 1, 0, 0},
    {"enhance.trees", {"field", "notrees"}, 1, 0, 0, 0.6625f, 0.57f, 0.4f},   /* close on the trees (PsiLok, 2026-11-19) */
    {"enhance.battle_depth", {"depth0", "battle", "depth2"}, 0, 1, 0},
    {"enhance.battle_fog", {"fog0", "battle", "fog2"}, 0, 1, 0},
    {"enhance.battle_camera", {"battle", "camstep"}, 1, 0, 0},
    {"enhance.battle_weather", {"battle", "rain1", "rain2"}, 0, 1, 0},
    {"enhance.battle_fx", {"fx0", "battle", "fx2"}, 0, 1, 0},
    /* (2026-11-19, PsiLok: "Menus, Opening, Strike Zoom, Backdrops, Widescreen, V-Sync, ... Fullscreen (a simple
     * image of two monitors)") */
    {"enhance.battle_ui", {"cards0", "menus0"}, 1, 0, 0},
    {"enhance.battle_cards", {"cards0", "cards"}, 0, 1, 0},
    {"enhance.battle_intro", {"opening", "opening0"}, 1, 0, 0},
    {"enhance.battle_strike", {"battle", "nostrike"}, 1, 0, 0},
    {"enhance.battle_moves", {"moves0", "moves"}, 0, 1, 0},
    {"enhance.battle_shadows", {"battle", "softsh"}, 0, 1, 0},
    {"enhance.battle_backdrops", {"sea", "sea0"}, 1, 0, 0},
    {"enhance.battle_backdrops_3d", {"plant0", "plant"}, 0, 1, 0},
    {"video.widescreen", {"field", "fieldw", "fieldp"}, 0, 1, 0, 0, 0, 0, PK_FIT},
    {"video.wide_shape", {"fieldw", "field10", "field21"}, 0, 1, 0, 0, 0, 0, PK_FIT},
    {"video.vsync", {"field", "field"}, 0, 1, 0, 0, 0, 0, PK_TEAR},
    {"video.fullscreen", {"field", "field"}, 0, 1, 0, 0, 0, 0, PK_SCREEN},
};
static SDL_AtomicInt previews_made;                  /* bumped as the maker finishes each */
static SDL_AtomicInt previews_busy;                  /* the maker at work */
static int previews_failed;                          /* (it gave up: the clip it couldn't make) */
static Clip prev_clip[N_PREVIEWS];
static int prev_state[N_PREVIEWS];                   /* 0 not looked for, 1 loaded, 2 being read, -1 not made yet */
static uint64_t prev_used[N_PREVIEWS];
static int prev_seen_made = -1;
static SDL_Texture *prev_tex[2];
static int prev_tex_w[2], prev_tex_h[2];

static void preview_path(int i, char *out, size_t n, int tmp) {
    char dir[1100];
    path_in_home(dir, sizeof dir, "previews");
    snprintf(out, n, "%s/v%s-%s.clip%s", dir, PREVIEWS_VERSION, PREVIEWS[i].name, tmp ? ".part" : "");
}
static int preview_index(const char *name) {
    for (int i = 0; i < N_PREVIEWS; i++)
        if (!strcmp(PREVIEWS[i].name, name)) return i;
    return -1;
}
static int maker_launch;                             /* the Menu transitions' scenes are wanted too (as the maker
                                                      * started: the setting, read on the main thread) */
/* (a phone or a handheld makes the planets' maps only: the settings' clips are not shown there) */
static int preview_wanted(int i) { return PREVIEWS[i].launch ? maker_launch : !MOBILE; }
static int previews_missing(void) {                  /* wanted, not made yet */
    int n = 0;
    char p[1200];
    for (int i = 0; i < N_PREVIEWS; i++) {
        preview_path(i, p, sizeof p, 0);
        n += preview_wanted(i) && !file_exists(p);
    }
    return n;
}

/* the program itself, to run windowless */
static void self_exe(char *out, size_t n) {
#if defined(SDL_PLATFORM_ANDROID)
    Dl_info at;                                      /* beside this library, where the system unpacked both */
    out[0] = 0;
    if (dladdr((void *)&previews_made, &at) && at.dli_fname && strchr(at.dli_fname, '/')) {
        snprintf(out, n, "%s", at.dli_fname);
        char *cut = strrchr(out, '/');
        snprintf(cut + 1, n - (size_t)(cut + 1 - out), "libpsivmaker.so");
    }
#elif defined(PSIV_MAKER_EXEC)
    snprintf(out, n, "%spsiv_headless", base_dir);
#elif defined(_WIN32)
    snprintf(out, n, "%spsiv.exe", base_dir);
#elif defined(SDL_PLATFORM_MACOS)
    if (strstr(base_dir, ".app/Contents/Resources")) snprintf(out, n, "%s../MacOS/psiv", base_dir);
    else snprintf(out, n, "%spsiv", base_dir);
#else
    snprintf(out, n, "%spsiv", base_dir);
#endif
}

#if MAKER_OWN
/* the maker's program run to its end, nothing going in or coming out: its exit code, -1 if it never started or was
 * stopped (between fork and exec only what a signal handler may call: other threads are at work here) */
static int maker_run(const char *const *args) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (!pid) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
        execv(args[0], (char *const *)args);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
#endif

static char maker_rom[1100], maker_font[1100], maker_exe[1100];
static int SDLCALL previews_maker(void *ud) {
    (void)ud;
    char dir[1100];
    path_in_home(dir, sizeof dir, "previews");
    SDL_CreateDirectory(dir);
    uint64_t t0 = SDL_GetTicks();
    int made = 0;
    for (int i = 0; i < N_PREVIEWS; i++) {
        char path[1200], part[1200], font[1200], argbuf[256];
        preview_path(i, path, sizeof path, 0);
        if (!preview_wanted(i) || file_exists(path)) continue;
        preview_path(i, part, sizeof part, 1);
        const char *args[40];
        int n = 0;
        args[n++] = maker_exe;
#if !MAKER_OWN                                       /* (the game's own program, windowless) */
        args[n++] = "--headless";
#endif
        args[n++] = "--nice";
        args[n++] = "--rom";
        args[n++] = maker_rom;
        args[n++] = "--preview-scene";
        args[n++] = PREVIEWS[i].scene;
        if (maker_font[0] && PREVIEWS[i].text) {     /* the modern battle menus, as the game shows them */
            snprintf(font, sizeof font, "%s:%d", maker_font, PREVIEWS[i].text);
            args[n++] = "--text";
            args[n++] = font;
            args[n++] = "--battle-ui";               /* (before its words: --no-battle-ui goes after) */
        }
        snprintf(argbuf, sizeof argbuf, "%s", PREVIEWS[i].args);
        for (char *t = argbuf; *t && n < 34;) {      /* its words */
            args[n++] = t;
            while (*t && *t != ' ') t++;
            if (*t) *t++ = 0;
        }
        args[n++] = "--clip";
        args[n++] = part;
        args[n] = NULL;
        int code = -1;
#if MAKER_OWN
        code = maker_run(args);
        int p = code != -1;
        if (!p) SDL_SetError("%s: %s", maker_exe, strerror(errno));
#else
        SDL_PropertiesID pr = SDL_CreateProperties();
        SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_Process *p = SDL_CreateProcessWithProperties(pr);
        SDL_DestroyProperties(pr);
        if (p) {
            SDL_WaitProcess(p, true, &code);
            SDL_DestroyProcess(p);
        }
#endif
        if (!p || code != 0 || !SDL_RenamePath(part, path)) {
            if (p) SDL_Log("previews: %s not made (the maker stopped with %d)", PREVIEWS[i].name, code);
            else SDL_Log("previews: %s not made (%s)", PREVIEWS[i].name, SDL_GetError());
            SDL_RemovePath(part);
            previews_failed = 1;
            break;
        }
        made++;
        SDL_AddAtomicInt(&previews_made, 1);
    }
    if (made) SDL_Log("previews: %d made from the ROM in %.1f s", made, (double)(SDL_GetTicks() - t0) / 1000.0);
    SDL_SetAtomicInt(&previews_busy, 0);
    return 0;
}

/* the clips not made yet: made now, in the background (Android: the planets' maps only, by the maker shipped beside
 * the game; other phones: none) */
static void previews_start(void) {
    maker_launch = !classic_mode();                  /* (the planets' maps and Aiedo's: a save's dive, a new game's flight and the
                                                      * opening film's space are made of them; a maker at work sees it too) */
    if ((MOBILE && !MAKER_OWN) || !rom_ready || previews_failed || SDL_GetAtomicInt(&previews_busy)) return;
    if (!previews_missing()) return;
    if (rom_arg) snprintf(maker_rom, sizeof maker_rom, "%s", rom_arg);
    else path_in_home(maker_rom, sizeof maker_rom, "rom/psiv.bin");
    if (!file_exists(maker_rom)) return;
    snprintf(maker_font, sizeof maker_font, "%s", font_path);
    self_exe(maker_exe, sizeof maker_exe);
    if (!file_exists(maker_exe)) { SDL_Log("previews: %s not found", maker_exe); previews_failed = 1; return; }
    SDL_SetAtomicInt(&previews_busy, 1);
    SDL_Thread *t = SDL_CreateThread(previews_maker, "psiv-previews", NULL);
    if (t) SDL_DetachThread(t);
    else SDL_SetAtomicInt(&previews_busy, 0);
}

/* a clip is unpacked beside the game: it takes three frames and more, and moving down the settings would falter */
typedef struct { char *path; Clip clip; uint64_t t0; int ok, done; } PreviewJob;
static PreviewJob prev_job[N_PREVIEWS];
static int prev_reading;                             /* how many are on their way */
static unsigned prev_arrived;                        /* bumped as each is there (the page is drawn again) */

static void preview_read(void *ctx) {
    PreviewJob *j = ctx;
    j->ok = clip_load(j->path, &j->clip);
}

static void previews_collect(void) {
    for (int k = 0; k < N_PREVIEWS && prev_reading; k++) {
        PreviewJob *j = &prev_job[k];
        if (prev_state[k] != 2 || !par_async_done(&j->done)) continue;
        prev_clip[k] = j->clip;
        prev_state[k] = j->ok ? 1 : -1;
        prev_used[k] = SDL_GetTicks();
        prev_reading--;
        prev_arrived++;
        if (j->ok) SDL_Log("previews: %s read in %.0f ms", PREVIEWS[k].name, (double)(SDL_GetTicksNS() - j->t0) / 1e6);
        SDL_free(j->path);
        j->path = NULL;
    }
}

/* on its way, or waiting for its turn? */
static int preview_coming(int i) { return i >= 0 && (prev_state[i] == 2 || (!prev_state[i] && prev_reading)); }

/* a clip, read when first shown (NULL: not there, or not yet); three kept at most */
static const Clip *preview_clip(int i) {
    int made = SDL_GetAtomicInt(&previews_made);
    if (made != prev_seen_made) {                    /* (new ones made: look again for those missing) */
        prev_seen_made = made;
        for (int k = 0; k < N_PREVIEWS; k++)
            if (prev_state[k] < 0) prev_state[k] = 0;
    }
    if (i < 0) return NULL;
    if (!prev_state[i] && prev_reading < 2) {
        int loaded = 0;
        for (int k = 0; k < N_PREVIEWS; k++) loaded += prev_state[k] == 1;
        while (loaded >= 3) {                        /* the one shown longest ago goes */
            int old = -1;
            for (int k = 0; k < N_PREVIEWS; k++)
                if (prev_state[k] == 1 && (old < 0 || prev_used[k] < prev_used[old])) old = k;
            clip_free(&prev_clip[old]);
            prev_state[old] = 0;
            loaded--;
        }
        char p[1200];
        preview_path(i, p, sizeof p, 0);
        PreviewJob *j = &prev_job[i];
        memset(j, 0, sizeof *j);
        if ((j->path = SDL_strdup(p)) != NULL) {
            j->t0 = SDL_GetTicksNS();
            prev_state[i] = 2;
            prev_reading++;
            par_async(preview_read, j, &j->done);
            previews_collect();                      /* (with no helper, it is there already) */
        }
    }
    prev_used[i] = SDL_GetTicks();
    return prev_state[i] == 1 ? &prev_clip[i] : NULL;
}

/* what the panel shows for the highlighted setting (draw_settings), drawn over it each frame
 * (previews_render): two clips, units */
static struct {
    int on;
    int clip[2];                                     /* PREVIEWS indices */
    float x[2], y, w, h;                             /* the boxes */
    float px[2], py[2], pw[2], ph[2];                /* where each clip goes (its box, or a picture in it) */
    int kind;                                        /* PK_ */
    int smooth;                                      /* Smoothing: both close up, the second blended (1) or
                                                      * through Scale3x (2) */
    float cx, cy, cw;                                /* a close-up (PreviewOf) */
    int tear[2];                                     /* PK_TEAR: this one torn (V-Sync off) */
} prev_show;

/* the game's picture as it is now (exploring: Widescreen and Pixel shape as set), in square pixels */
static void preview_game_size(float *gw, float *gh) {
    *gw = picture_width(widest_picture(), 224, 320);
    *gh = 224.0f;
}
/* ... and the clip that shows it, with Widescreen at ws, in the shape chosen */
static const char *preview_field(int ws) {
    return ws == 2 ? "fieldp" : !ws ? "field" : wide_1610() ? "field10" : strcmp(setting("video.wide_shape"), "21:9") ? "fieldw" : "field21";
}
/* the biggest rectangle shaped w:h = aspect in (x, y, w, h), centred: out[4] */
static void fit_rect(float x, float y, float w, float h, float aspect, float *out) {
    float fw = w, fh = w / aspect;
    if (fh > h) { fh = h; fw = h * aspect; }
    out[0] = x + (w - fw) / 2;
    out[1] = y + (h - fh) / 2;
    out[2] = fw;
    out[3] = fh;
}

static const PreviewOf *preview_of(const MenuItem *it) {
    for (size_t i = 0; it && it->key && i < sizeof PREVIEW_OF / sizeof PREVIEW_OF[0]; i++)
        if (!strcmp(PREVIEW_OF[i].key, it->key)) return &PREVIEW_OF[i];
    return NULL;
}
static int page_has_previews(const MenuPage *pg) {
    for (int i = 0; pg->items && i < pg->n; i++)
        if (preview_of(&pg->items[i])) return 1;
    return 0;
}
static uint64_t previews_sig(void) {                 /* for menu_signature: the clips made so far */
    previews_collect();
    return (uint64_t)prev_arrived << 32 | (uint64_t)((unsigned)SDL_GetAtomicInt(&previews_made) * 2u + (unsigned)SDL_GetAtomicInt(&previews_busy));
}

/* the preview area, x0..x1 from y0 (units): the highlighted setting off, and as chosen */
static void draw_previews(const MenuPage *pg, float x0, float x1, float y0, float y1) {
    prev_show.on = 0;
    const MenuItem *it = menu_sel >= 0 && menu_sel < pg->n ? &pg->items[menu_sel] : NULL;
    const PreviewOf *po = preview_of(it);
    m_text((x0 + x1) / 2, y0 + 5.0f, 3.6f, "Preview", C_SOFT, 2);
    float gap = 4.0f, w = (x1 - x0 - gap) / 2, top = y0 + 9.0f;
    if (!po) {                                       /* a setting with none (Pixel shape) */
        m_box(x0, top, x1, top + 44.0f, 4.0f, 0x141C42, 0x101634, 255);
        m_wrap(x0 + 6.0f, top + 20.0f, x1 - x0 - 12.0f, 7.0f, 4, 3.8f, "No preview for this one.", C_DIM, 1);
        return;
    }
    int nv = item_values(it), cur = 0;
    for (int k = 0; k < nv; k++)
        if (!SDL_strcasecmp(setting(it->key), it->values[k])) cur = k;
    int right = cur == po->off ? po->on : cur;       /* beside Off: what's chosen (or, Off chosen, the usual) */
    int kind = po->kind, drawn = kind >= PK_TEAR;    /* (drawn: the field as the game shows it now) */
    int a = preview_index(drawn ? preview_field(classic_mode() ? 0 : setting_int("video.widescreen")) : po->clip[po->off]);
    int b = drawn ? a : preview_index(strcmp(it->key, "video.widescreen") ? po->clip[right] : preview_field(right));
    const Clip *ca = preview_clip(a), *cb = preview_clip(b);
    float gw, gh;
    preview_game_size(&gw, &gh);
    static float shape = 164.0f / 320.0f;            /* the boxes' shape (the last ones', till these are read) */
    int coming = preview_coming(a) || preview_coming(b);
    if (ca || cb || !coming) shape = ca ? (float)ca->h / (float)ca->w : cb ? (float)cb->h / (float)cb->w : 164.0f / 320.0f;
    float ar = shape;
    if (kind == PK_FIT) ar = fminf(ar, cb ? (float)cb->h / (float)cb->w : 224.0f / 400.0f);   /* (as wide as the widest) */
    if (po->smooth) ar = 0.75f;                      /* (Smoothing: close up, 4:3) */
    if (kind == PK_SCREEN) ar = 0.68f;               /* a monitor on its stand */
    float h = w * ar;
    if (top + h + 10.0f > y1) h = y1 - top - 10.0f;
    for (int k = 0; k < 2; k++) {
        float bx = x0 + (float)k * (w + gap);
        int v = k ? right : po->off;
        int mine = v == cur, set = v != po->off;     /* (set: the setting on, in this one) */
        float p[4] = {bx, top, w, h};                /* where its clip goes */
        if (kind != PK_SCREEN) {
            m_box(bx - 0.6f, top - 0.6f, bx + w + 0.6f, top + h + 0.6f, 1.2f, 0x2A3870, 0x2A3870, 255);
            m_box(bx, top, bx + w, top + h, 0.8f, 0x080B1C, 0x080B1C, 255);
        }
        const Clip *cc = k ? cb : ca;
        if (kind == PK_FIT && cc) {                  /* whole, at the box's height */
            fit_rect(bx, top, w, h, (float)cc->w / (float)cc->h, p);
        } else if (kind == PK_SCREEN) {              /* a monitor: the game in a window on the desktop, or filling it */
            float base = top + h - 1.4f, m[4];
            fit_rect(bx + 1.0f, top + 0.5f, w - 2.0f, h - 6.0f, 16.0f / 9.0f, m);
            float cx = m[0] + m[2] / 2, mb = m[1] + m[3];
            m_box(cx - 2.6f, mb - 0.5f, cx + 2.6f, base, 0.6f, 0x3A4468, 0x262E4A, 255);           /* the stand */
            m_box(cx - 10.0f, base - 0.4f, cx + 10.0f, base + 1.2f, 0.8f, 0x4A5680, 0x2A3252, 255);
            m_box(m[0], m[1], m[0] + m[2], mb, 1.4f, 0x2E3656, 0x1A2038, 255);                    /* the bezel */
            float sx = m[0] + 1.0f, sy = m[1] + 1.0f, sw = m[2] - 2.0f, sh = m[3] - 2.0f;
            if (set) {
                m_box(sx, sy, sx + sw, sy + sh, 0.3f, 0x000000, 0x000000, 255);
                fit_rect(sx, sy, sw, sh, gw / gh, p);
            } else {
                m_box(sx, sy, sx + sw, sy + sh, 0.3f, 0x3A64B0, 0x1C3470, 255);                    /* the desktop */
                m_box(sx, sy + sh - 2.2f, sx + sw, sy + sh, 0.2f, 0x18203C, 0x18203C, 230);         /* its taskbar */
                float ww = sw * 0.6f, wh = ww * gh / gw, tb = 2.4f;
                float wx = sx + (sw - ww) / 2, wy = sy + (sh - 2.2f - wh - tb) / 2;
                m_box(wx - 0.4f, wy, wx + ww + 0.4f, wy + tb + wh + 0.4f, 0.6f, 0xDCE4F8, 0xB8C4E0, 255);   /* the window */
                for (int d = 0; d < 3; d++)
                    m_box(wx + ww - 1.6f - (float)d * 1.9f, wy + 0.8f, wx + ww - 0.6f - (float)d * 1.9f, wy + 1.8f,
                          0.3f, d ? 0x7A86A8 : 0xE06A5A, d ? 0x7A86A8 : 0xE06A5A, 255);
                p[0] = wx;
                p[1] = wy + tb;
                p[2] = ww;
                p[3] = wh;
            }
        }
        prev_show.px[k] = p[0];
        prev_show.py[k] = p[1];
        prev_show.pw[k] = p[2];
        prev_show.ph[k] = p[3];
        prev_show.tear[k] = kind == PK_TEAR && !set;
        m_text(bx + w / 2, top + h + 6.5f, 3.9f, it->names[v], mine ? C_GOLD : C_SOFT, 2);
    }
    if (ca && cb) {
        prev_show.on = 1;
        prev_show.clip[0] = a;
        prev_show.clip[1] = b;
        prev_show.x[0] = x0;
        prev_show.x[1] = x0 + w + gap;
        prev_show.y = top;
        prev_show.w = w;
        prev_show.h = h;
        prev_show.kind = kind;
        prev_show.smooth = !po->smooth ? 0 :
                           !SDL_strcasecmp(it->values[right], "crt-gdv-mini") ? 3 :
                           !SDL_strcasecmp(it->values[right], "scale2x") ? 2 : 1;
        prev_show.cx = po->cx;
        prev_show.cy = po->cy;
        prev_show.cw = po->cw;
    } else if (!coming) {                            /* not made yet */
        int wanted = 0;
        for (int i = 0; i < N_PREVIEWS; i++) wanted += preview_wanted(i);
        int made = wanted - previews_missing();
        char t[120];
        if (MOBILE) snprintf(t, sizeof t, "Previews aren't made on phones yet.");
        else if (previews_failed) snprintf(t, sizeof t, "The previews couldn't be made (psiv.log says why).");
        else if (!rom_ready) snprintf(t, sizeof t, "Made from your ROM once it's installed.");
        else snprintf(t, sizeof t, "Making the previews from your ROM: %d of %d", made, wanted);
        m_wrap(x0 + 4.0f, top + h / 2, x1 - x0 - 8.0f, 6.5f, 2, 3.7f, t, C_DIM, 1);
    }
}

/* Smoothing's preview with Scale2x chosen: the clip's frame through Scale3x, as a texture three
 * times its size (NULL: no room for it) */
static SDL_Texture *preview_scalex(const uint16_t *frame, int w, int h) {
    static SDL_Texture *tex;
    static int tw, th;
    static uint32_t *in, *out;
    if (!tex || tw != w || th != h) {
        if (tex) SDL_DestroyTexture(tex);
        free(in);
        free(out);
        in = malloc((size_t)w * (size_t)h * sizeof *in);
        out = malloc((size_t)w * (size_t)h * 9u * sizeof *out);
        tex = in && out ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w * 3, h * 3) : NULL;
        tw = w;
        th = h;
        if (!tex) return NULL;
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    }
    for (int i = 0; i < w * h; i++) {                    /* (the clips are kept in 16 bits) */
        uint32_t p = frame[i], r = p >> 11 & 31, g = p >> 5 & 63, b = p & 31;
        in[i] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
    }
    scalex_upscale(in, w, w, h, out, w * 3, 3);
    SDL_UpdateTexture(tex, NULL, out, w * 3 * 4);
    return tex;
}

/* over the menu, each frame: the clips at their frame now */
static void previews_render(void) {
    if (!prev_show.on || menu_screen != MENU_SETTINGS) return;
    const Clip *c[2] = {preview_clip(prev_show.clip[0]), preview_clip(prev_show.clip[1])};
    if (!c[0] || !c[1]) return;
    int fps = c[0]->fps > 0 ? c[0]->fps : 15, n = c[0]->n < c[1]->n ? c[0]->n : c[1]->n;
    int k = (int)((SDL_GetTicks() * (uint64_t)fps / 1000) % (uint64_t)n);
    for (int j = 0; j < 2; j++) {
        if (!prev_tex[j] || prev_tex_w[j] != c[j]->w || prev_tex_h[j] != c[j]->h) {
            if (prev_tex[j]) SDL_DestroyTexture(prev_tex[j]);
            prev_tex[j] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, c[j]->w, c[j]->h);
            prev_tex_w[j] = c[j]->w;
            prev_tex_h[j] = c[j]->h;
            if (!prev_tex[j]) return;
        }
        const uint16_t *frame = c[j]->px + (size_t)k * (size_t)c[j]->w * (size_t)c[j]->h;
        SDL_Texture *tex = prev_tex[j];
        int preview_crt = j && prev_show.smooth == 3;
        float up = 1.0f;                                 /* the texture's size, in the clip's pixels */
        if (j && prev_show.smooth == 2 && (tex = preview_scalex(frame, c[j]->w, c[j]->h)) != NULL) {
            up = 3.0f;
        } else {
            tex = prev_tex[j];
            SDL_UpdateTexture(tex, NULL, frame, c[j]->w * 2);
            SDL_SetTextureScaleMode(tex, prev_show.smooth && j && !preview_crt ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        }
        SDL_FRect dst = {m_ox + prev_show.px[j] * m_S, m_oy + prev_show.py[j] * m_S, prev_show.pw[j] * m_S,
                         prev_show.ph[j] * m_S};
        SDL_FRect src = {0, 0, (float)c[j]->w, (float)c[j]->h};
        if (up == 1.0f && !preview_crt && dst.w < src.w * 0.98f)         /* (made bigger than it's shown: the menus) */
            SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        if (prev_show.kind == PK_TEAR) {                 /* V-Sync: the view panning; off, torn */
            src.w = (float)c[j]->w * 0.64f;
            src.h = fminf(src.w * dst.h / dst.w, (float)c[j]->h);
            src.y = ((float)c[j]->h - src.h) / 2;
            float room = (float)c[j]->w - src.w, t = (float)(SDL_GetTicks() % 240000u) / 1000.0f;
            /* across and back at an even pace (1.8 s each way), so the tears show all the way */
            #define PAN_AT(T) (room * fmaxf(0.0f, 1.0f - fabsf(fmodf((T) / 1.8f, 2.0f) - 1.0f)))
            src.x = PAN_AT(t);
            if (prev_show.tear[j]) {                     /* torn twice, each part a picture behind the one above, the
                                                          * lines drifting (made plainer than a real tear, to be seen) */
                float cut[4] = {0.0f, 0.18f + 0.22f * (0.5f + 0.5f * sinf(t * 1.1f)),
                                0.58f + 0.22f * (0.5f + 0.5f * sinf(t * 0.8f + 2.0f)), 1.0f};
                for (int s = 0; s < 3; s++) {
                    SDL_FRect sp = src, dp = dst;
                    sp.x = PAN_AT(t - 0.12f * (float)s);
                    sp.y = src.y + src.h * cut[s];
                    sp.h = src.h * (cut[s + 1] - cut[s]);
                    dp.y = dst.y + dst.h * cut[s];
                    dp.h = dst.h * (cut[s + 1] - cut[s]);
                    SDL_RenderTexture(renderer, tex, &sp, &dp);
                }
                continue;
            }
            #undef PAN_AT
        } else if (prev_show.kind != PK_CLIP) {          /* the whole picture, where the panel put it */
        } else if (prev_show.smooth) {               /* close up on the party and the trees (the trees: PsiLok, 2026-11-19) */
            src.w = (float)c[j]->w * 0.3f;
            src.h = src.w * 0.75f;
            src.x = (float)c[j]->w * 0.62f - src.w * 0.5f;
            src.y = (float)c[j]->h * 0.56f - src.h * 0.5f;
        } else if (prev_show.cw > 0) {               /* a close-up, shaped as its box */
            src.w = (float)c[j]->w * prev_show.cw;
            src.h = src.w * dst.h / dst.w;
            src.x = (float)c[j]->w * prev_show.cx - src.w * 0.5f;
            src.y = (float)c[j]->h * prev_show.cy - src.h * 0.5f;
            if (src.y < 0) src.y = 0;
            if (src.y + src.h > (float)c[j]->h) src.y = (float)c[j]->h - src.h;
        } else if (dst.w / dst.h > src.w / src.h + 0.01f) {   /* (squeezed: the middle, whole height) */
            float sw = src.h * dst.w / dst.h;
            src.x = (src.w - sw) / 2;
            src.w = sw;
        } else if (dst.w / dst.h < src.w / src.h - 0.01f) {
            float sh = src.w * dst.h / dst.w;
            src.y = (src.h - sh) / 2;
            src.h = sh;
        }
        src.x *= up; src.y *= up; src.w *= up; src.h *= up;
#ifdef PSIV_HAVE_CRT_GDV_MINI
        int crt_active = preview_crt &&
                         crt_gdv_mini_begin(c[j]->w, c[j]->h, c[j]->w, c[j]->h, &dst, 1);
#endif
        SDL_RenderTexture(renderer, tex, &src, &dst);
#ifdef PSIV_HAVE_CRT_GDV_MINI
        if (crt_active) crt_gdv_mini_end();
#endif
    }
}

/* a setting's description, under the list: two lines, or three a little smaller when it takes them (a translation
 * runs longer than the English; GitHub issue 28). How many lines it took at which size: --test-help */
static void settings_help(float x, float rule, float width, const char *about) {
    if (m_wrap(x, 0, width, 8.6f, 3, 4.0f, about, 0, 0) <= 2) m_wrap(x, rule + 10.5f, width, 8.6f, 2, 4.0f, about, C_VALUE, 0);
    else m_wrap(x, rule + 9.5f, width, 6.9f, 3, 3.5f, about, C_VALUE, 0);
}
/* --test-help: every setting's description, in every language of the menus, measured; those cut short, said */
static int test_help;
static void settings_help_check(float width) {
    int small = 0, cut = 0, all = 0;
    for (int l = 0; l < N_LANGS; l++) {
        ui_lang_use(l);
        for (int p = 0; p < N_PAGES; p++)
            for (int i = 0; PAGES[p].items && i < PAGES[p].n; i++) {
                const char *h = PAGES[p].items[i].help;
                if (!h) continue;
                all++;
                if (m_wrap(0, 0, width, 8.6f, 3, 4.0f, h, 0, 0) <= 2) continue;
                small++;
                if (m_wrap(0, 0, width, 6.9f, 4, 3.5f, h, 0, 0) <= 3) continue;
                cut++;
                SDL_Log("help cut: language %d, %s", l, PAGES[p].items[i].label);
            }
    }
    SDL_Log("help: %d descriptions, %d in three smaller lines, %d cut (width %.1f)", all, small, cut, (double)width);
    test_help = 0;
}

static void draw_settings(float W, float H, const char *hint) {
    const float pad = 10.0f;
    const MenuPage *pg = page_now();
    m_head(pad + 2.0f, 17.0f, 6.0f, "Settings", C_GOLD, HEAD_TRAIL, 0);
    m_box(pad, 25.5f, W - pad, 26.0f, 0, C_RULE, C_RULE, 80);
    const float rule = H - 40.5f;
    {   /* the pages, down the left, and Back under them (draw_rail) */
        const char *names[N_PAGES];
        for (int i = 0; i < N_PAGES; i++) names[i] = PAGES[i].name;
        float side = draw_rail(names, N_PAGES, menu_page, menu_sel < 0 && !set_back, set_back && menu_sel < 0, 1, 0,
                               rule - 3.0f);
        set_x0 = pad + side + 7.0f;
    }
    if (pg->draw) {                                  /* a page without settings draws its own */
        pg->draw(W, H);
        m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
        return;
    }
    /* its settings, beside the pages: the label, the value; the highlighted one with arrows.
     * Nine rows fit, or ten a little closer together, so most pages show
     * whole; a longer one scrolls to keep the highlighted row in view, with
     * a mark where there are more above or below */
    const float x0 = set_x0, top = SETTINGS_TOP;
    int rows = settings_rows(), first = 0;
    float step = pg->n == TIGHT_ROWS ? 15.0f * MAX_ROWS / TIGHT_ROWS : 15.0f;
    /* a page with previews: its list on the left, the preview on the right */
    int previews = page_has_previews(pg);
    float xr = previews ? x0 + fminf(150.0f, (W - pad - x0) * 0.56f) : W - pad, xm = (x0 + xr) / 2;
    if (previews) draw_previews(pg, xr + 6.0f, W - pad, top - 1.5f, rule - 2.0f);
    else prev_show.on = 0;
    if (pg->n > rows) {
        settings_keep_top();
        first = settings_top;
        if (first > 0) {                                                          /* more above (pointing up) */
            m_arrow(xm, top - 1.7f, 3.0f, 1, C_SOFT);
            m_hit(xm - 12.0f, top - 5.5f, xm + 12.0f, top - 0.1f, HIT_JUP, 0);
        }
        if (first + rows < pg->n) {                                               /* more below */
            m_arrow(xm, rule - 1.9f, 3.0f, 0, C_SOFT);
            m_hit(xm - 12.0f, rule - 5.5f, xm + 12.0f, rule + 1.5f, HIT_JDOWN, 0);
        }
    }
    for (int i = first; i < pg->n && i < first + rows; i++) {
        const MenuItem *it = &pg->items[i];
        float a = top + step * (float)(i - first), b = a + step - 1.5f, mid = (a + b) / 2, base = mid + 2.75f;
        int sel = i == menu_sel, off = item_disabled(it);
        char v[64];
        item_value(it, v, sizeof v);
        if (sel) m_box(x0, a, xr, b, (b - a) / 2, off ? 0x56607E : C_GOLD, off ? 0x3E4766 : C_GOLD_LOW, 255);
        uint32_t lc = off ? (sel ? 0xC8D0E8 : C_DIM) : sel ? C_INK : C_TEXT;
        uint32_t vc = off ? (sel ? 0xC8D0E8 : C_DIM) : sel ? C_INK : C_VALUE;
        m_text(x0 + 8.0f, base, 4.6f, it->label, lc, 0);
        float vr = xr - 13.0f, vw = m_width(v, 4.6f);
        m_text(vr, base, 4.6f, v, vc, 1);
        if (it->step) {                              /* a number: its slider, the arrows round both */
            float sx1 = vr - m_width("200%", 4.6f) - 12.0f, sx0 = sx1 - SLIDER_W;
            draw_slider(it, sx0, sx1, mid, sel, off);
            if (sel && !off) {
                m_arrow(sx0 - 8.0f, mid, 4.0f, 3, C_INK_SOFT);
                m_arrow(vr + 6.5f, mid, 4.0f, 2, C_INK_SOFT);
            }
            m_hit(sx0 - SLIDER_GRIP, a, sx1 + SLIDER_GRIP, b, HIT_SLIDER, i);
        } else {
            if (sel && !off) {
                if (!it->action) m_arrow(vr - vw - 6.5f, mid, 4.0f, 3, C_INK_SOFT);
                m_arrow(vr + 6.5f, mid, 4.0f, 2, C_INK_SOFT);
            }
            if (!it->action)                         /* the value's left: a step back */
                m_hit(vr - vw - 14.0f, a, vr - vw * 0.5f, b, HIT_STEP_BACK, i);
        }
        m_hit(x0, a, xr, b, HIT_ROW, i);
    }
    /* what the highlighted one does */
    m_box(pad, rule, W - pad, rule + 0.5f, 0, C_RULE, C_RULE, 80);
    const char *about = menu_sel < 0 ? pg->about
                      : arena_cheat_item(&pg->items[menu_sel]) ? "Off in the Boss Arena: every fight is fought fair."
                      : item_disabled(&pg->items[menu_sel]) ? (classic_mode() ? CLASSIC_NOTE : EDITION_NOTE)
                      : psiv_cart == CART_RT && pg->items[menu_sel].key && !strcmp(pg->items[menu_sel].key, "enhance.text")
                      ? EDITION_TEXT : pg->items[menu_sel].help;
    if (quip_until > SDL_GetTicks() && pg->items == SOUND_ITEMS) about = quip_line;   /* a quip, while it sounds */
    settings_help(pad + 2.0f, rule, W - 2 * pad - 4.0f, about);
    if (test_help) settings_help_check(W - 2 * pad - 4.0f);
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* ------------------------------------------------------------------ the Buttons page */
/* A button by the name printed on this gamepad (with none connected: an Xbox
 * pad's). Handhelds pass for an Xbox pad but print L1 / R1 on their shoulders. */
static const char *pad_label(SDL_GamepadButton b) {
    SDL_GamepadType t = pad ? SDL_GetGamepadType(pad) : SDL_GAMEPAD_TYPE_STANDARD;
    int ps = t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5;
    int nin = t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
              t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
    int xbox = !MOBILE && (t == SDL_GAMEPAD_TYPE_XBOX360 || t == SDL_GAMEPAD_TYPE_XBOXONE);
    switch (b) {
    case SDL_GAMEPAD_BUTTON_INVALID: return m_ttf ? "\xE2\x80\x94" : "-";   /* none: a dash */
    case SDL_GAMEPAD_BUTTON_SOUTH:
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_NORTH:
        switch (pad ? SDL_GetGamepadButtonLabel(pad, b) : SDL_GetGamepadButtonLabelForType(t, b)) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
        case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
        case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
        case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
        default: break;
        }
        return b == SDL_GAMEPAD_BUTTON_SOUTH ? "South" : b == SDL_GAMEPAD_BUTTON_EAST ? "East"
             : b == SDL_GAMEPAD_BUTTON_WEST ? "West" : "North";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return nin ? "L" : xbox ? "LB" : "L1";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return nin ? "R" : xbox ? "RB" : "R1";
    case SDL_GAMEPAD_BUTTON_START: return ps ? "Options" : nin ? "+" : "Start";
    case SDL_GAMEPAD_BUTTON_BACK:
        return t == SDL_GAMEPAD_TYPE_PS5 ? "Create" : ps ? "Share" : nin ? "-"
             : xbox ? (t == SDL_GAMEPAD_TYPE_XBOXONE ? "View" : "Back") : "Select";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "L3";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "R3";
    default: {
        const char *s = SDL_GetGamepadStringForButton(b);              /* SDL's own name for the rest */
        return s ? s : "?";
    }
    }
}

/* a bound key by its name on the keyboard (Return is Enter on most) */
static void key_label(int in, char *out, size_t n) {
    const char *s = key_of[in] != SDL_SCANCODE_UNKNOWN ? SDL_GetScancodeName(key_of[in]) : "";
    if (!*s) s = m_ttf ? "\xE2\x80\x94" : "-";
    else if (!strcmp(s, "Return")) s = "Enter";
    snprintf(out, n, "%s", s);
}

/* what each button does: the game's buttons (the Mega Drive's A, B and C),
 * then the port's own; this gamepad's names, and the keyboard (on a phone or a
 * handheld, the on-screen pad) */
static void draw_buttons_page(float W, float H) {
    const float pad_x = set_x0, x_what = pad_x + 7.0f, cw = W - 10.0f - pad_x;
    const float x_pad = pad_x + fmaxf(104.0f, cw * 0.44f), x_other = x_pad + fmaxf(62.0f, cw * 0.24f);
    const float top = SETTINGS_TOP + 3.5f;           /* the columns' names; the rows under them */
    const char *dash = m_ttf ? "\xE2\x80\x94" : "-";
    const float rule = H - 40.5f;
    typedef struct { const char *what, *md, *gp; char other[48]; int br; } Row;   /* br: its BR_ row, -1 fixed */
    Row r[14];
    int n = 0;
    memset(r, 0, sizeof r);
    r[n] = (Row){"Move", NULL, "D-pad, left stick", "", BR_MOVE};
    if (MOBILE) snprintf(r[n].other, sizeof r[n].other, "On-screen pad");
    else if (key_of[IN_UP] == SDL_SCANCODE_UP && key_of[IN_DOWN] == SDL_SCANCODE_DOWN &&
             key_of[IN_LEFT] == SDL_SCANCODE_LEFT && key_of[IN_RIGHT] == SDL_SCANCODE_RIGHT)
        snprintf(r[n].other, sizeof r[n].other, wasd_of[0] && wasd_of[1] && wasd_of[2] && wasd_of[3] ? "Arrow keys, WASD" : "Arrow keys");
    else {
        char k[4][16];
        const int order[4] = {IN_UP, IN_LEFT, IN_DOWN, IN_RIGHT};             /* as W A S D */
        for (int i = 0; i < 4; i++) key_label(order[i], k[i], sizeof k[i]);
        snprintf(r[n].other, sizeof r[n].other, "%s %s %s %s", k[0], k[1], k[2], k[3]);
    }
    n++;
    static const char *const MD[BR_N] = {NULL, "C", "B", "A"};
    static const char *const TOUCH[BR_N] = {NULL, "C", "B", "A", "Start", NULL, "Two-finger tap (hold: menu)", NULL,
                                            "Settings, Cheats", "Tap the small map"};
    for (int br = BR_C; br < BR_N; br++, n++) {
        int in = BR_IN[br];
        r[n] = (Row){BR_WHAT[br], MD[br], pad_label(pad_of[in]), "", br};
        if (MOBILE) snprintf(r[n].other, sizeof r[n].other, "%s", TOUCH[br] ? TOUCH[br] : dash);
        else key_label(in, r[n].other, sizeof r[n].other);
    }
    r[n] = (Row){"This menu", NULL, pad_label(SDL_GAMEPAD_BUTTON_BACK), "", -1};
    snprintf(r[n++].other, sizeof r[0].other, "%s", MOBILE ? "Top-left button, Back" : "Esc");
    if (!MOBILE) {
        r[n] = (Row){"Pause, fullscreen, screenshot", NULL, dash, "", -1};
        snprintf(r[n++].other, sizeof r[0].other, "F10, F11, F12");
    }

    {   /* Reset to defaults, in the title's row */
        int sel = menu_sel == BR_RESET;
        float lw = m_head_width("Reset to defaults", 4.2f), x1 = W - 10.0f, x0 = x1 - lw - 14.0f, a = 7.0f, b = 20.0f;
        uint32_t ink = sel ? C_INK : C_GOLD;
        if (sel) m_box(x0, a, x1, b, 6.5f, C_GOLD, C_GOLD_LOW, 255);
        else { m_box(x0, a, x1, b, 6.5f, 0x2A3A7C, 0x1A2658, 240); m_frame(x0, a, x1, b, 6.5f, C_GOLD, 170); }
        m_head(x0 + 7.0f, (a + b) / 2.0f + 2.1f, 4.2f, "Reset to defaults", ink, 0, 0);
        m_hit(x0, a, x1, b, HIT_BIND, BR_RESET);
    }
    m_text(x_pad, top, 3.6f, "Gamepad", C_SOFT, 0);
    m_text(x_other, top, 3.6f, MOBILE ? "Touch" : "Keyboard", C_SOFT, 0);
    float step = fminf(11.0f, (rule - 4.0f - (top + 3.5f)) / (float)n);     /* as roomy as the panel allows */
    for (int i = 0; i < n; i++) {
        float a = top + 3.5f + step * (float)i, base = a + step / 2 + 2.5f;
        if (i & 1) m_box(pad_x, a, W - 10.0f, a + step, 3.0f, 0x26346A, 0x22305F, 110);
        int br = r[i].br, fixed = br < 0;
        m_text(x_what, base, 4.2f, r[i].what, fixed ? C_SOFT : C_TEXT, 0);
        if (r[i].md) {                               /* the game's own name for it: the Mega Drive's button */
            char md[16];
            snprintf(md, sizeof md, "(%s)", r[i].md);
            m_text(x_what + m_width(r[i].what, 4.2f) + 2.5f, base, 3.6f, md, C_DIM, 0);
        }
        /* its two cells: the gamepad's, the keyboard's -- each one to change where it can be (a click on it) */
        for (int col = 0; col < 2; col++) {
            const char *t = col ? r[i].other : r[i].gp;
            float c0 = (col ? x_other : x_pad) - 3.0f, c1 = col ? W - 12.0f : x_other - 5.0f;
            int can = !fixed && !(col == 0 && br == BR_MOVE) && !(col == 1 && MOBILE);
            int sel = can && menu_sel == br && br_col(br) == col, wait = sel && bind_wait;
            char want[40];
            if (wait) {                              /* waiting for the new one */
                if (br == BR_MOVE) {
                    static const char *const PRESS[4] = {"Press up", "Press down", "Press left", "Press right"};
                    snprintf(want, sizeof want, "%s", PRESS[bind_wait - 1]);
                }
                else snprintf(want, sizeof want, "%s", col ? "Press a key" : "Press a button");
                t = want;
                m_box(c0, a + 0.6f, c1, a + step - 0.6f, 2.5f, C_GOLD, C_GOLD_LOW, 255);
            } else if (sel) m_frame(c0, a + 0.6f, c1, a + step - 0.6f, 2.5f, C_GOLD, 255);
            float cap = 4.2f, tw = m_width(t, cap), room = c1 - c0 - 5.0f;
            if (tw > room) cap *= room / tw;         /* (a long one, in some languages: smaller, not into the next column) */
            m_text(c0 + 3.0f, base, cap, t, wait ? C_INK : fixed ? C_SOFT : col ? C_VALUE : C_GOLD, 0);
            if (can) m_hit(c0, a, c1, a + step, HIT_BIND, br * 2 + col);
        }
    }
    m_box(10.0f, rule, W - 10.0f, rule + 0.5f, 0, C_RULE, C_RULE, 80);
    if (bind_note[0] && SDL_GetTicks() - bind_note_at < BIND_NOTE_MS) {   /* what just changed */
        m_wrap(12.0f, rule + 8.5f, W - 24.0f, 7.2f, 3, 4.0f, bind_note, C_GOLD, 0);
        return;
    }
    m_wrap(12.0f, rule + 8.5f, W - 24.0f, 7.2f, 3, 3.7f,
           MOBILE ? "Pick a gamepad button and press the new one; one already doing something else swaps with it. "
                    "Tap the field to walk there; touch the screen to bring the on-screen pad back."
                  : "Pick a key or button (or click it), then press the new one; one already doing something else swaps "
                    "with it. Mouse: click the field to walk there, or a person to talk; a right click is Cancel.",
           C_VALUE, 0);
}

/* ------------------------------------------------------------------ the Journal's look */
static const char *const J_TAB_NAMES[3] = {"Now", "Story so far", "Hunters' Guild"};

/* Now: the part of the game, the step, what to do; the hint in a box below,
 * hidden until asked for */
static void draw_journal_now(float W, float pad) {
    int cur = journal_story();
    const JournalStep *s = journal_step(cur);
    float x = pad + 4.0f, width = W - 2 * pad - 8.0f;
    if (!s) {
        m_wrap(x, 45.0f, width, 8.6f, 3, 4.4f,
               "The journal fills in as the story goes on: start a new game, or continue one.", C_VALUE, 0);
        return;
    }
    float y = 38.5f;
    if (s->arc[0]) {
        char arc[40];
        size_t i = 0;
        for (; s->arc[i] && i < sizeof arc - 1; i++) arc[i] = (char)SDL_toupper((unsigned char)s->arc[i]);
        arc[i] = 0;
        m_text(x, y, 3.5f, arc, C_SOFT, 0);
        y += 11.0f;
    }
    m_text(x, y, 6.2f, s->title, C_GOLD, 0);
    y += 11.5f;
    y += 8.4f * (float)m_wrap(x, y, width, 8.4f, 3, 4.6f, s->next, C_TEXT, 0);
    float b0 = 110.0f, b1 = 152.0f;
    int room = (int)((b0 - 4.0f - y) / 7.2f) + 1;          /* what just happened, under it, as it fits */
    if (s->done[0] && room > 0) m_wrap(x, y + 2.0f, width, 7.2f, room > 2 ? 2 : room, 3.9f, s->done, C_SOFT, 0);
    if (!s->hint[0]) return;
    int shown = j_hint_step == cur;
    m_box(pad, b0, W - pad, b1, 6.0f, shown ? 0x22305F : 0x26346A, shown ? 0x1A2550 : 0x1E2A58, 235);
    m_frame(pad, b0, W - pad, b1, 6.0f, C_RULE, shown ? 90 : 140);
    if (shown) {
        m_text(x + 2.0f, b0 + 8.5f, 3.4f, "HINT", C_SOFT, 0);
        m_wrap(x + 2.0f, b0 + 17.0f, width - 4.0f, 7.4f, 4, 4.0f, s->hint, C_VALUE, 0);
    } else {
        m_text(W / 2, (b0 + b1) / 2 + 0.5f, 4.6f, "Show a hint", C_VALUE, 2);
        m_text(W / 2, (b0 + b1) / 2 + 8.5f, 3.4f, "Where to go and what to do, if you're stuck", C_DIM, 2);
    }
    m_hit(pad, b0, W - pad, b1, HIT_JHINT, 0);
}

/* Story so far: what happened, the newest first, scrolled an entry at a time */
static void draw_journal_story(float W, float pad) {
    int v[256], m = j_entries(v, 256);
    float x = pad + 4.0f, width = W - 2 * pad - 8.0f, y = 31.5f, bottom = 153.0f;
    j_more_below = 0;
    if (!m) {
        m_wrap(x, 45.0f, width, 8.6f, 3, 4.4f, "Nothing yet: the story is just beginning.", C_VALUE, 0);
        return;
    }
    if (j_scroll > m - 1) j_scroll = m - 1;
    int e = j_scroll;
    /* An entry's picture, beside its words: one of the game's own story panels from that part of the story
     * (JournalStep.panel), read from the ROM (PsiLok, 2026-11-22: "For story so far, could we use story panels
     * that were in those segments?" ... "Go with A"). Whole, in a box at the left; the words keep to its right,
     * those of an entry without a picture too, so the page reads down one edge. The fallback font's page is the
     * words alone. */
    const float PW = 58.0f, PH = 29.0f, PGAP = 5.0f;
    int pictures = m_ttf && rom_ready;
    for (; e < m; e++) {
        const JournalStep *s = journal_step(v[e]);
        const UiImage *pic = pictures && s->panel >= 0 ? ui_story_panel(s->panel) : NULL;
        float tx = pictures ? x + PW + PGAP : x, tw = pictures ? width - PW - PGAP : width;
        int lines = m_wrap(tx, 0, tw, 7.2f, 5, 3.9f, s->done, 0, 0);        /* counted, not drawn */
        float h = 9.0f + 7.2f * (float)lines + 3.4f;
        if (pic && h < PH + 4.0f) h = PH + 4.0f;
        if (y + h > bottom && e > j_scroll) break;
        if (pic) {                                       /* (centred across its box, from the entry's top) */
            float k = fminf(PW * m_S / (float)pic->w, PH * m_S / (float)pic->h), dw, dh;
            float pw = k >= 1.0f ? (float)(pic->w * (int)k) : (float)(int)((float)pic->w * k);
            float px0 = floorf((x + (PW - pw / m_S) / 2.0f) * m_S), py0 = floorf((y + 1.6f) * m_S);
            ui_picture(&m_cv, pic, px0, py0, PW * m_S, PH * m_S, 255, &dw, &dh);
            if (dw > 0.0f) ui_round_frame(&m_cv, px0 - 1.0f, py0 - 1.0f, px0 + dw + 1.0f, py0 + dh + 1.0f, 0.0f, 1.0f, 0x0A1030, 255);
        }
        m_text(tx, y + 6.2f, 4.3f, s->title, C_GOLD, 0);
        if (s->arc[0] && (e == j_scroll || strcmp(s->arc, journal_step(v[e - 1])->arc)))
            m_text(W - pad - 10.0f, y + 6.2f, 3.3f, s->arc, C_DIM, 1);      /* where the part of the game changes */
        m_wrap(tx, y + 6.2f + 8.0f, tw, 7.2f, 5, 3.9f, s->done, C_TEXT, 0);
        y += h;
    }
    j_more_below = e < m;
    float mid = (31.5f + bottom) / 2;
    if (j_scroll > 0) {
        m_arrow(W - pad - 4.0f, 32.5f, 2.8f, 1, C_SOFT);                    /* more above */
        m_hit(pad, 28.0f, W - pad, mid, HIT_JUP, 0);
    }
    if (j_more_below) {
        m_arrow(W - pad - 4.0f, 152.0f, 2.8f, 0, C_SOFT);                   /* more below */
        m_hit(pad, mid, W - pad, bottom + 2.0f, HIT_JDOWN, 0);
    }
}

static const char *job_state_name(int state) {
    return state == JOB_OFFERED ? "Offered" : state == JOB_TAKEN ? "Under way" : state == JOB_REPORT ? "Report back" : "Done";
}

/* the Hunters' Guild: its jobs, then the highlighted one -- what the client
 * wants, what to do now (or the hint), how to collect the fee */
static void draw_journal_guild(float W, float pad) {
    int v[16], m = j_jobs(v);
    float x = pad + 4.0f, width = W - 2 * pad - 8.0f;
    if (!m) {
        m_wrap(x, 45.0f, width, 8.6f, 3, 4.4f,
               "No jobs on the board yet. The Hunters' Guild in Aiedo posts new work as the story goes on.", C_VALUE, 0);
        return;
    }
    if (menu_sel >= m) menu_sel = m - 1;
    if (menu_sel < 0) menu_sel = 0;
    const float r0 = 31.0f, row = 8.6f;
    JournalJob jb;
    for (int i = 0; i < m; i++) {
        journal_job(v[i], &jb);
        float a = r0 + row * (float)i, b = a + row - 0.8f;
        int sel = i == menu_sel;
        if (sel) m_box(pad, a, W - pad, b, 3.9f, C_GOLD, C_GOLD_LOW, 255);
        m_text(x + 2.0f, a + 6.0f, 4.2f, jb.name, sel ? C_INK : C_TEXT, 0);
        uint32_t c = jb.state == JOB_DONE ? C_DIM : jb.state == JOB_OFFERED ? C_SOFT : C_GOLD;
        m_text(W - pad - 6.0f, a + 6.0f, 3.8f, job_state_name(jb.state), sel ? C_INK_SOFT : c, 1);
        m_hit(pad, a, W - pad, b, HIT_ROW, i);
    }
    float rule = r0 + row * 8.0f + 2.0f;                                  /* below room for all eight */
    m_box(pad, rule, W - pad, rule + 0.5f, 0, C_RULE, C_RULE, 80);
    journal_job(v[menu_sel], &jb);
    char text[400];
    int shown = j_hint_job == v[menu_sel] && jb.state == JOB_TAKEN && jb.hint && jb.hint[0];
    if (shown) snprintf(text, sizeof text, "Hint: %s", jb.hint);
    else snprintf(text, sizeof text, "%s", jb.state == JOB_REPORT ? jb.reward : jb.state == JOB_TAKEN && jb.next ? jb.next : jb.about);
    m_wrap(x, rule + 9.0f, width, 7.4f, 4, 3.9f, text, shown ? C_VALUE : C_TEXT, 0);
    m_hit(pad, rule, W - pad, 156.0f, HIT_JHINT, 0);
}

static void draw_journal(float W, float H, const char *hint) {   /* (beside its pages, on the rail: menu_layout) */
    const float pad = 10.0f;
    (void)H, (void)hint;
    if (j_tab == JT_NOW) draw_journal_now(W, pad);
    else if (j_tab == JT_STORY) draw_journal_story(W, pad);
    else draw_journal_guild(W, pad);
}

/* The launcher's logo: PsiLok's own artwork (launcher_logo.h, a PNG's bytes;
 * tools/make_launcher_logo.py). With it the launcher is two columns in a
 * window wider than it is tall -- the logo on the left with the port's name
 * under it, the choices on the right -- and in a tall one (a phone held
 * upright) the logo stands over the choices, where the star was. Without it
 * (it did not load) the star and the old column. */
static uint32_t *logo_px;                        /* as stored: 0xAARRGGBB, logo_sw x logo_sh */
static uint32_t *logo_art_px, *logo_rom_px;      /* ... PsiLok's artwork (logo_load), and the game's own logo (logo_pick) */
static int logo_art_w, logo_art_h;
static int logo_from;                            /* what logo_px is: 1 the artwork, 2 + the cartridge: its own logo */
static int logo_sw, logo_sh;                     /* 0: not loaded */
static SDL_Texture *logo_tex, *logo_glow_tex;    /* at the window's size, and its backlight (logo_make) */
static int logo_tw;                              /* the width they were made for */
static float logo_glow_x, logo_glow_y;           /* how far the backlight reaches past the logo, in logo widths and heights */

#define LAUNCH_PANEL_W 158.0f
/* The party of the save Continue takes (the auto save, as a rule), walking in place under the logo while
 * the launcher is up (PsiLok's idea, 2026-11-20; then only while Continue or Load game was lit, always since 12-05): their field sprites, from the ROM
 * (romart_field_sprite), facing down. Only beside the choices (a wide window), with the font. */
#define LAUNCH_PARTY_H 40.0f                     /* units the row takes under the logo's line */
#define LAUNCH_SWITCH_H 16.0f                    /* ... and the switches (the cartridge, the mode), over the party */
static UiImage launch_spr[11][5];                /* standing, a step, the other step; facing left, facing right */
static int launch_spr_tried;
static int launch_party_shown;                   /* the row was drawn last time (for menu_signature) */
/* the row's moment (PsiLok, 2026-12-05: "make the sprites in the title menu animate"): walking in place always, as the
 * game walks (standing, a step, standing, the other step, a sixth of a second each); every LAUNCH_GLANCE_EVERY ms one
 * of them, in turn, stops and turns to the one beside them for LAUNCH_GLANCE_FOR */
#define LAUNCH_STEP_MS      167u
#define LAUNCH_GLANCE_EVERY 4200u
#define LAUNCH_GLANCE_FOR   1500u
static int launch_glancer(int n, uint64_t now, int *look_right) {
    uint64_t k = now / LAUNCH_GLANCE_EVERY;
    if (n < 2 || now % LAUNCH_GLANCE_EVERY >= LAUNCH_GLANCE_FOR) return -1;
    static const int ORDER[5] = {0, 3, 1, 4, 2};     /* (round the row, not along it) */
    int who = ORDER[k % 5] % n;
    *look_right = who == 0 ? 1 : who == n - 1 ? 0 : (int)((k / 5) & 1);
    return who;
}
static uint64_t launch_party_sig(void) {
    if (menu_screen != MENU_LAUNCHER || !launch_party_shown) return 0;
    uint64_t now = SDL_GetTicks();
    int right = 0, who = launch_glancer(5, now, &right);
    return 1 + now / LAUNCH_STEP_MS % 4 + 4 * (uint64_t)(who + 1) + 32 * (uint64_t)right;
}
static int launch_party(int ids[5]) {
    if (!cont.ok || !rom_ready) return 0;
    const uint8_t *d = cont.page == AUTO_PAGE ? &auto_page[0x100] : &save_pages[cont.page][0x100 + cont.slot * 0xA00];
    int n = 0;
    for (int i = 0; i < 5; i++)
        if (d[0x30A + i] < 11) ids[n++] = d[0x30A + i];
    return n;
}
static int launch_sprites_ready(void) {
    if (!launch_spr_tried && rom_ready) {
        launch_spr_tried = 1;
        if (!m68k_rom) bus_init(rom_buf, rom_size);      /* (the launcher's music puts the ROM there; without it) */
        for (int c = 0; c < 11; c++)
            for (int f = 0; f < 5; f++) {
                uint8_t *px = malloc(ROMART_FIELD_W * ROMART_FIELD_H * 4);
                if (px && romart_field_sprite(c, f < 3 ? f : 3, f == 4, px)) {
                    launch_spr[c][f].w = ROMART_FIELD_W;
                    launch_spr[c][f].h = ROMART_FIELD_H;
                    launch_spr[c][f].rgba = px;
                } else free(px);
            }
    }
    return launch_spr[0][0].rgba != NULL;
}
typedef struct {
    int side;                                    /* the logo beside the choices */
    float logo_cx, logo_cy, logo_w, logo_h;      /* units; logo_w 0: the star */
    float title_y, menu_cx, menu_y0;
    float switch_y;                              /* the switches' middle */
} LaunchLayout;

static LaunchLayout launch_layout(float W, float H) {
    LaunchLayout L;
    float oy = (H - 224.0f) / 2.0f, aspect = logo_sw ? (float)logo_sw / (float)logo_sh : 1.0f;
    L.side = logo_sw && W >= H * 1.15f;
    if (L.side) {
        L.logo_w = fminf(fmaxf(W - LAUNCH_PANEL_W - 30.0f, 60.0f), 200.0f);
        L.logo_h = L.logo_w / aspect;
        float gap = (W - LAUNCH_PANEL_W - L.logo_w) / 3.0f;     /* the same at both edges and between */
        int ids[5];
        float block = L.logo_h + 13.0f + LAUNCH_SWITCH_H + (launch_party(ids) ? LAUNCH_PARTY_H : 0.0f);   /* the logo, its line,
                                                                                                    * the switches, the party */
        L.logo_cx = gap + L.logo_w / 2.0f;
        L.logo_cy = (H - block) / 2.0f + L.logo_h / 2.0f;
        L.title_y = L.logo_cy + L.logo_h / 2.0f + 11.0f;
        L.switch_y = L.title_y + 11.0f;
        L.menu_cx = W - gap - LAUNCH_PANEL_W / 2.0f;
        /* the panel level with the logo's lettering (its stars rise above it) */
        L.menu_y0 = L.logo_cy + 0.10f * L.logo_h - (6.0f + 16.0f * (float)launch_rows()) / 2.0f;
    } else {
        L.logo_w = logo_sw ? fminf(W - 40.0f, 150.0f) : 0.0f;
        L.logo_h = L.logo_w / aspect;
        L.logo_cx = L.menu_cx = W / 2.0f;
        L.logo_cy = logo_sw ? oy + 88.0f - L.logo_h / 2.0f : oy + LAUNCH_EMBLEM_Y;   /* the logo: down to just over its line */
        L.title_y = logo_sw ? oy + 100.0f : oy + 98.0f;
        L.switch_y = L.title_y + 11.0f;
        L.menu_y0 = L.switch_y + 11.0f;
    }
    return L;
}

/* the Start game row's words while an edition plays */
static const char *edition_about(void) {
    static char about[300];
    int e = edition_index(psiv_cart);
    snprintf(about, sizeof about, "%s's %s, on in Mods: their whole game, with its own saves.",
             e >= 0 ? EDITIONS[e].by : "Its translators", e >= 0 ? EDITIONS[e].name : cart_name(psiv_cart));
    return about;
}
/* The languages' flags, drawn here (no picture of them ships): round, as the Discord button and the music's are.
 * English: the American and the British, one on either side of a diagonal; Spanish: Mexico's; Portuguese: Brazil's;
 * then France's, Japan's, China's and Russia's (PsiLok, 2026-12-17 and 12-20). u, v: -1..1 across the circle, v downwards */
static int in_star(float u, float v, float cx, float cy, float R, float turn) {   /* a five-pointed star, a point at `turn` */
    float x = u - cx, y = v - cy, r = sqrtf(x * x + y * y);
    if (r > R) return 0;
    const float tau = 6.2831853f, step = tau / 5.0f, ri = R * 0.381966f;
    float a = atan2f(x, -y) - turn;
    a = fmodf(a, step);
    if (a < 0.0f) a += step;
    a = fabsf(a - step / 2.0f);                      /* from the nearest inner corner's direction: step/2 at a point */
    a = step / 2.0f - a;                             /* ... now 0 at a point, step/2 at an inner corner */
    float px = r * sinf(a), py = r * cosf(a), x1 = ri * sinf(step / 2.0f), y1 = ri * cosf(step / 2.0f);
    return (x1 - 0.0f) * (py - R) - (y1 - R) * (px - 0.0f) <= 0.0f;   /* the centre's side of the edge (0,R)-(x1,y1) */
}
static uint32_t flag_rgb(int k, float u, float v) {
    switch (k) {
    case 0:                                          /* the United States (top left) and the United Kingdom */
        if (fabsf(u + v) < 0.035f) return 0xFFFFFF;
        if (u + v < 0.0f) {
            if (u < -0.02f && v < 0.06f && u + v < -0.12f) {   /* the canton, its stars a grid of dots */
                float gx = fmodf(u + 2.0f, 0.2f) - 0.1f, gy = fmodf(v + 2.0f, 0.2f) - 0.1f;
                return gx * gx + gy * gy < 0.0016f ? 0xFFFFFF : 0x3C3B6E;
            }
            return ((int)floorf((v + 1.0f) * 6.5f) & 1) ? 0xFFFFFF : 0xB22234;
        } else {
            float lu = u - 0.33f, lv = v - 0.33f;
            if (fabsf(lu) < 0.075f || fabsf(lv) < 0.075f) return 0xC8102E;
            if (fabsf(lu) < 0.14f || fabsf(lv) < 0.14f) return 0xFFFFFF;
            if (fabsf(lu - lv) < 0.06f || fabsf(lu + lv) < 0.06f) return 0xC8102E;
            if (fabsf(lu - lv) < 0.15f || fabsf(lu + lv) < 0.15f) return 0xFFFFFF;
            return 0x012169;
        }
    case 1:                                          /* Mexico: green, white, red; the eagle on its cactus, small */
        if (u < -0.36f) return 0x006847;
        if (u > 0.36f) return 0xCE1126;
        if ((u * u) / 0.03f + ((v + 0.03f) * (v + 0.03f)) / 0.022f < 1.0f) return 0x8C5A2B;
        if (v > 0.1f && v < 0.22f && fabsf(u) < 0.2f - (v - 0.1f) * 0.6f) return 0x3E8A3A;
        return 0xFFFFFF;
    case 2: {                                        /* Brazil: the yellow diamond, the blue sphere and its band */
        float d = sqrtf(u * u + v * v);
        if (d < 0.4f) {
            float b = sqrtf((u + 0.35f) * (u + 0.35f) + (v - 1.25f) * (v - 1.25f));
            if (fabsf(b - 1.33f) < 0.05f) return 0xFFFFFF;
            if (b < 1.28f && ((fabsf(u - 0.1f) < 0.03f && fabsf(v - 0.2f) < 0.03f) || (fabsf(u + 0.15f) < 0.025f && fabsf(v - 0.12f) < 0.025f)))
                return 0xFFFFFF;
            return 0x002776;
        }
        if (fabsf(u) / 0.9f + fabsf(v) / 0.62f < 1.0f) return 0xFEDF00;
        return 0x009B3A;
    }
    case 3:                                          /* France */
        return u < -0.3333f ? 0x0055A4 : u > 0.3333f ? 0xEF4135 : 0xFFFFFF;
    case 4:                                          /* Japan */
        return u * u + v * v < 0.30f ? 0xBC002D : 0xFFFFFF;
    case 6:                                          /* Russia */
        return v < -0.3333f ? 0xFFFFFF : v > 0.3333f ? 0xD52B1E : 0x0039A6;
    default: {                                       /* China: the great star and four small, each turned to it */
        static const float SMALL[4][2] = {{-0.02f, -0.70f}, {0.18f, -0.48f}, {0.18f, -0.20f}, {-0.02f, 0.02f}};
        const float bx = -0.40f, by = -0.36f;
        if (in_star(u, v, bx, by, 0.30f, 0.0f)) return 0xFFDE00;
        for (int i = 0; i < 4; i++)
            if (in_star(u, v, SMALL[i][0], SMALL[i][1], 0.10f, atan2f(bx - SMALL[i][0], -(by - SMALL[i][1])))) return 0xFFDE00;
        return 0xDE2910;
    }
    }
}
/* language k's flag in a circle of radius r at (cx, cy), smoothed at its edges (4 x 4 samples a pixel) */
static void flag_badge(int k, float cx, float cy, float r) {
    if (!m_ttf) {                                    /* (SDL's font: its code) */
        m_box(cx - r, cy - r, cx + r, cy + r, r, C_PANEL_TOP, C_PANEL_LOW, 236);
        m_text(cx, cy + 2.0f, 4.0f, LANGS[k].code, C_TEXT, 2);
        return;
    }
    float X = cx * m_S, Y = cy * m_S, R = r * m_S;
    int x0 = (int)floorf(X - R), x1 = (int)ceilf(X + R), y0 = (int)floorf(Y - R), y1 = (int)ceilf(Y + R);
    static struct { int k; float X, Y, R; uint32_t *px; } kept[16];   /* as worked out before (a thousand sums a pixel's row) */
    static int next;
    int at = 0;
    while (at < 16 && !(kept[at].px && kept[at].k == k && kept[at].X == X && kept[at].Y == Y && kept[at].R == R)) at++;
    if (at == 16) {
        uint32_t *o = calloc((size_t)(x1 - x0) * (size_t)(y1 - y0), 4);
        if (!o) return;
        at = next;
        next = (next + 1) % 16;
        free(kept[at].px);
        kept[at].k = k; kept[at].X = X; kept[at].Y = Y; kept[at].R = R;
        kept[at].px = o;
        for (int py = y0; py < y1; py++)
            for (int px = x0; px < x1; px++, o++) {
                int n = 0, rr = 0, gg = 0, bb = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) {
                        float u = ((float)px + ((float)sx + 0.5f) / 4.0f - X) / R, v = ((float)py + ((float)sy + 0.5f) / 4.0f - Y) / R;
                        if (u * u + v * v > 1.0f) continue;
                        uint32_t c = flag_rgb(k, u, v);
                        rr += (int)(c >> 16 & 255); gg += (int)(c >> 8 & 255); bb += (int)(c & 255);
                        n++;
                    }
                if (n) *o = (uint32_t)(255 * n / 16) << 24 | (uint32_t)(rr / n) << 16 | (uint32_t)(gg / n) << 8 | (uint32_t)(bb / n);
            }
    }
    const uint32_t *o = kept[at].px;
    ui_touched(&m_cv, x0, y0, x1, y1);
    for (int py = y0; py < y1; py++)
        for (int px = x0; px < x1; px++, o++)
            if (*o >> 24 && px >= m_cv.x0 && px < m_cv.x1 && py >= m_cv.y0 && py < m_cv.y1)
                ui_blend(&m_cv.px[(size_t)py * (size_t)m_cv.stride + (size_t)px], *o & 0xFFFFFF, (int)(*o >> 24));
}

/* the list of languages, under the flag: each with its flag and its own name; the one in use marked; under them, what
 * the highlighted one does to the game (a translation of it installed, or the menus only) */
#define LANG_ROW 13.0f
static void draw_lang_list(float W) {
    float x1 = W - 6.0f, x0 = x1 - 96.0f, y0 = 27.0f, y1 = y0 + 4.0f + LANG_ROW * (float)N_LANGS + 26.0f;
    m_box(x0, y0, x1, y1, 6.0f, C_PANEL_TOP, C_PANEL_LOW, 246);
    m_frame(x0, y0, x1, y1, 6.0f, C_GOLD, 200);
    for (int k = 0; k < N_LANGS; k++) {
        float a = y0 + 2.0f + LANG_ROW * (float)k, b = a + LANG_ROW - 1.0f, mid = (a + b) / 2.0f;
        int sel = k == lang_sel;
        if (sel) m_box(x0 + 2.0f, a, x1 - 2.0f, b, 5.0f, C_GOLD, C_GOLD_LOW, 255);
        flag_badge(k, x0 + 9.5f, mid, 4.6f);
        m_frame(x0 + 4.9f, mid - 4.6f, x0 + 14.1f, mid + 4.6f, 4.6f, sel ? C_INK_SOFT : C_RULE, 160);
        m_text(x0 + 18.0f, mid + 2.1f, 4.4f, LANGS[k].name, sel ? C_INK : C_TEXT, 0);
        if (k == ui_lang) m_box(x1 - 9.0f, mid - 1.6f, x1 - 5.8f, mid + 1.6f, 1.6f, sel ? C_INK : C_GOLD, sel ? C_INK : C_GOLD, 255);
        m_hit(x0 + 2.0f, a, x1 - 2.0f, b, HIT_LANG, k);
    }
    const char *note;
    char t[200];
    int j = classic_mode() ? -1 : lang_mod(lang_sel);
    if (lang_sel == 0) note = "The menus in English. A translation of the game in another language is switched off.";
    else if (j >= 0) {                               /* (a patch made into a pack: its folder's name says more than "Patch") */
        snprintf(t, sizeof t, "The menus, and the game: %s.", SDL_strcasecmp(mod_list[j].name, "Patch") ? mod_list[j].name : mod_list[j].folder);
        note = t;
    }
    else note = "The menus only: no translation of the game in it is installed (Mods > Translations).";
    m_wrap(x0 + 4.0f, y0 + 4.0f + LANG_ROW * (float)N_LANGS + 6.0f, x1 - x0 - 8.0f, 5.6f, 3, 3.3f, note, C_VALUE, 0);
    if (lang_sel) m_text(x0 + 4.0f, y1 - 2.5f, 2.9f, "A draft: corrections welcome on Discord.", C_DIM, 0);
}

/* The first start's screen (welcome_input): a panel in the middle of the stars. 1: the languages, each with its flag
 * and its own name, in a column; 2: the ROM -- what it is, where it is kept, Choose the ROM file / Later, the flag of
 * the language chosen at the panel's corner (back to the languages) */
static void draw_welcome(float W, float H) {
    float cx = W / 2.0f;
    if (welcome_step == 1) {
        const float row = 17.0f, pw = 170.0f;
        float ph = 30.0f + row * (float)N_LANGS + 28.0f, x0 = cx - pw / 2.0f, x1 = cx + pw / 2.0f;
        float y0 = floorf((H - ph) / 2.0f), y1 = y0 + ph;
        m_box(x0, y0, x1, y1, 8.0f, C_PANEL_TOP, C_PANEL_LOW, 246);
        m_frame(x0, y0, x1, y1, 8.0f, C_RULE, 150);
        m_head(cx, y0 + 18.0f, 6.0f, "Choose your language", C_GOLD, 0, 2);
        for (int k = 0; k < N_LANGS; k++) {
            float a = y0 + 26.0f + row * (float)k, b = a + row - 2.0f, mid = (a + b) / 2.0f;
            int sel = k == menu_sel;
            if (sel) m_box(x0 + 8.0f, a, x1 - 8.0f, b, 7.5f, C_GOLD, C_GOLD_LOW, 255);
            flag_badge(k, x0 + 22.0f, mid, 6.0f);
            m_frame(x0 + 16.0f, mid - 6.0f, x0 + 28.0f, mid + 6.0f, 6.0f, sel ? C_INK_SOFT : C_RULE, 160);
            m_text(x0 + 35.0f, mid + 2.6f, 5.4f, LANGS[k].name, sel ? C_INK : C_TEXT, 0);
            m_hit(x0 + 8.0f, a, x1 - 8.0f, b, HIT_ROW, k);
        }
        float ny = y0 + 26.0f + row * (float)N_LANGS + 7.0f;
        m_wrap(x0 + 10.0f, ny, pw - 20.0f, 5.6f, 2, 3.5f, "You can change it later: the flag at the top of the main menu.", C_VALUE, 1);
        if (menu_sel > 0) m_text(cx, y1 - 4.0f, 3.0f, "A draft: corrections welcome on Discord.", C_DIM, 2);
        return;
    }
    const float pw = fminf(W - 24.0f, 250.0f);
    float x0 = cx - pw / 2.0f, x1 = cx + pw / 2.0f, ph = 130.0f, y0 = floorf((H - ph) / 2.0f), y1 = y0 + ph;
    m_box(x0, y0, x1, y1, 8.0f, C_PANEL_TOP, C_PANEL_LOW, 246);
    m_frame(x0, y0, x1, y1, 8.0f, C_RULE, 150);
    m_head(x0 + 12.0f, y0 + 18.0f, 6.0f, "Your copy of the game", C_GOLD, HEAD_TRAIL, 0);
    {   /* the language chosen: its flag, back to the languages */
        float bx = x1 - 16.0f, by = y0 + 14.0f, r = 7.0f;
        flag_badge(ui_lang, bx, by, r);
        m_frame(bx - r, by - r, bx + r, by + r, r, menu_sel == 2 ? C_GOLD : C_RULE, menu_sel == 2 ? 230 : 150);
        m_hit(bx - r - 1.5f, by - r - 1.5f, bx + r + 1.5f, by + r + 1.5f, HIT_ROW, 2);
    }
    float y = y0 + 34.0f;
    int n = m_wrap(x0 + 12.0f, y, pw - 24.0f, 6.4f, 4, 4.0f, "This port plays your own copy of Phantasy Star IV, the Mega Drive / Genesis "
                   "cartridge (the USA one, or the Japanese original), and ships none of the game.", C_VALUE, 0);
    y += 6.4f * (float)(n > 0 ? n : 1) + 4.0f;
    n = m_wrap(x0 + 12.0f, y, pw - 24.0f, 6.4f, 4, 4.0f, "Choose your ROM file: a .bin, .md, .gen or .smd file, or the .zip or .7z it "
               "came in. It's checked, then kept with your saves in:", C_VALUE, 0);
    y += 6.4f * (float)(n > 0 ? n : 1);
    {   /* where: the whole path, smaller if it is long */
        char where[1200];
        snprintf(where, sizeof where, "%s%s", home, rom_installed(CART_USA));
        float cap = 3.4f, w = m_width(where, cap);
        if (w > pw - 24.0f) cap *= (pw - 24.0f) / w;
        m_text(x0 + 12.0f, y + 1.0f, cap, where, C_SOFT, 0);
    }
    static const char *const BUTTONS[2] = {"Choose the ROM file", "Later"};
    for (int i = 0; i < 2; i++) {
        float a = y1 - 40.0f + 18.0f * (float)i, b = a + 15.0f, bx0 = x0 + 12.0f, bx1 = x1 - 12.0f;
        int sel = i == menu_sel;
        if (sel) m_box(bx0, a, bx1, b, 7.5f, C_GOLD, C_GOLD_LOW, 255);
        else { m_box(bx0, a, bx1, b, 7.5f, 0x2A3A7C, 0x1A2658, 240); m_frame(bx0, a, bx1, b, 7.5f, C_GOLD, 150); }
        m_head(cx, a + 10.2f, 4.6f, BUTTONS[i], sel ? C_INK : C_GOLD, 0, 2);
        m_hit(bx0, a, bx1, b, HIT_ROW, i);
    }
}


/* A two-way switch under the logo: a dark pill, the side in force lit gold; ringed in gold while the keys are on it.
 * Its width (draw 0: only measured) */
#define SWITCH_CAP 3.5f
static float launch_switch(float x0, float cy, const char *const lab[2], int on, int focus, int hit, int draw) {
    float sw[2], h = 11.0f, y0 = cy - h / 2.0f, y1 = cy + h / 2.0f, r = h / 2.0f;
    for (int k = 0; k < 2; k++) sw[k] = m_head_width(lab[k], SWITCH_CAP) + 12.0f;
    float x1 = x0 + sw[0] + sw[1];
    if (!draw) return x1 - x0;
    if (focus) m_box(x0 - 1.6f, y0 - 1.6f, x1 + 1.6f, y1 + 1.6f, r + 1.6f, C_GOLD, C_GOLD_LOW, 255);
    m_box(x0, y0, x1, y1, r, 0x0E1638, 0x070C24, 245);
    if (!focus) m_frame(x0, y0, x1, y1, r, C_RULE, 110);
    for (int k = 0; k < 2; k++) {
        float s0 = k ? x0 + sw[0] : x0, s1 = s0 + sw[k];
        if (k == on) m_box(s0 + 1.0f, y0 + 1.0f, s1 - 1.0f, y1 - 1.0f, r - 1.0f, C_GOLD, C_GOLD_LOW, 255);
        m_head((s0 + s1) / 2.0f, cy + SWITCH_CAP / 2.0f, SWITCH_CAP, lab[k], k == on ? C_INK : C_SOFT, 0, 2);
        m_hit(s0, y0 - 2.0f, s1, y1 + 2.0f, hit, k);
    }
    return x1 - x0;
}

/* the MotaviaWorks mark in the launcher's corner (mwlogo.c; launcher_backdrop draws it) */
#define LAUNCH_MARK_W 33.0f                      /* units wide */
#define LAUNCH_MARK_EDGE 6.0f                    /* ... this far in from the right and the bottom */

/* the party under the launcher's switches: whole screen pixels to a game pixel, so the art stays even; walking in place, one
 * now and then turning to the one beside them (launch_glancer) */
static SDL_Rect launch_party_at;                 /* the pixels they were drawn in */
static void draw_launch_party(const LaunchLayout *L) {
    static const int STEP[4] = {0, 1, 0, 2};
    int ids[5], n = L->side && m_ttf ? launch_party(ids) : 0;
    launch_party_shown = 0;
    if (!n || !launch_sprites_ready()) return;
    launch_party_shown = 1;
    float k = fmaxf(1.0f, floorf(m_S + 0.25f)) / m_S, sw = 16.0f * k, sh = 32.0f * k, gap = 22.0f;
    uint64_t now = SDL_GetTicks();
    int step = STEP[now / LAUNCH_STEP_MS % 4], right = 0, who = launch_glancer(n, now, &right);
    float feet = L->switch_y + 13.0f + sh, x = L->logo_cx - gap * (float)(n - 1) / 2.0f;
    float half = fmaxf(sw / 2.0f, 6.5f);
    launch_party_at.x = (int)floorf((x - half) * m_S) - 2;
    launch_party_at.y = (int)floorf((feet - sh) * m_S) - 2;
    launch_party_at.w = (int)ceilf((x + gap * (float)(n - 1) + half) * m_S) + 2 - launch_party_at.x;
    launch_party_at.h = (int)ceilf((feet + 1.4f) * m_S) + 2 - launch_party_at.y;
    for (int i = 0; i < n; i++, x += gap) {
        int f = i == who ? 3 + right : step;
        const UiImage *im = launch_spr[ids[i]][f].rgba ? &launch_spr[ids[i]][f] : &launch_spr[ids[i]][0];
        m_box(x - 6.5f, feet - 2.2f, x + 6.5f, feet + 1.4f, 1.8f, 0x000000, 0x000000, 70);   /* a shadow */
        ui_sprite(&m_cv, im, (x - sw / 2.0f) * m_S, (feet - sh) * m_S, sw * m_S, sh * m_S, 255);
    }
}

/* the launcher: the logo, a line under it, the two switches, the party; the choices, what the highlighted one means;
 * the version in a corner (PsiLok's mark in the other: launcher_backdrop). No keys named: the overhaul of 2026-12-04 */
static void draw_launcher(float W, float H, const char *hint) {
    (void)hint;
    LaunchLayout L = launch_layout(W, H);
    float cx = L.menu_cx;
    if (L.logo_w > 0.0f) {                           /* the logo is the title: one line under it */
        seq_in(1);
        m_text(L.logo_cx, L.title_y, 4.2f, "A native port of Phantasy Star IV", C_SOFT, 2);
        seq_end();
        draw_launch_party(&L);
    } else {                                         /* no logo (it did not load): the port's name under the star */
        m_text(L.logo_cx, L.title_y, 12.5f, "PSIV Recomp", C_GOLD, 2);
        seq_in(1);
        m_text(L.logo_cx, L.title_y + 10.5f, 4.2f, "A native port of Phantasy Star IV", C_SOFT, 2);
        seq_end();
    }
    int classic = classic_mode();
    {   /* the switches, side by side under the line: the cartridge (both installed), then the mode */
        static const char *const CARTS[2] = {"USA", "Japan"}, *const MODES[2] = {"Enhanced", "Classic"};
        int both = rom_both();
        float gap = 7.0f, w = launch_switch(0, 0, MODES, 0, 0, 0, 0) + (both ? launch_switch(0, 0, CARTS, 0, 0, 0, 0) + gap : 0.0f);
        float x = L.logo_cx - w / 2.0f, y = L.logo_w > 0.0f ? L.switch_y : L.title_y + 21.0f;
        seq_in(2);
        if (both)   /* (an edition: in the USA one's place) */
            x += launch_switch(x, y, CARTS, psiv_cart == CART_JAPAN, menu_sel == L_CART, HIT_CART, 1) + gap;
        launch_switch(x, y, MODES, classic, menu_sel == L_MODE, HIT_MODE, 1);
        seq_end();
    }

    float pw = LAUNCH_PANEL_W, x0 = cx - pw / 2.0f, x1 = cx + pw / 2.0f, y0 = L.menu_y0;
    float row = !L.side && launch_rows() > 6 ? 14.0f : 16.0f;   /* (seven rows under the logo: a little closer) */
    float rows = (float)launch_rows();
    m_box(x0, y0, x1, y0 + 6.0f + row * rows, 7.0f, C_PANEL_TOP, C_PANEL_LOW, 236);
    m_frame(x0, y0, x1, y0 + 6.0f + row * rows, 7.0f, C_RULE, 150);
    for (int i = launch_first(); i <= L_QUIT; i++) {
        float a = y0 + 3.0f + row * (float)(i - launch_first()), b = a + row - 2.0f;
        int sel = i == menu_sel;
        float in = seq_in(i - launch_first());       /* (one after another, each from a little to the right) */
        if (sel && m_select(x0 + 3.0f, a, x1 - 3.0f, b, 7.0f)) m_head_glow(x0 + 11.0f + in, a + 9.4f, 5.0f, LAUNCHER_LABELS[i]);
        else m_head(x0 + 11.0f + in, a + 9.4f, 5.0f, LAUNCHER_LABELS[i], sel ? C_INK : C_TEXT, sel ? 0xB0640E : 0x4A68D8, 0);
        seq_end();
        m_hit(x0 + 3.0f, a, x1 - 3.0f, b, HIT_ROW, i);
    }

    /* what the highlighted one means (Continue: nothing -- PsiLok, "No need for a description for continue") */
    const char *about =
        menu_sel == L_CONTINUE ? ""
        : menu_sel == L_LOAD ? "Choose which of your saves to play on."
        : menu_sel == L_MODS ? "Translations, sprites, music and voice packs: add them here, switch them on or off. Enhanced only."
        : menu_sel == L_ARENA ? "The Boss Arena and Wave Mode: the game's bosses again, or five battles in a row against the clock. Your saves are never touched."
        : menu_sel == L_START && psiv_cart == CART_RT && rom_ready ? edition_about()
        : menu_sel == L_START ? (rom_ready ? (psiv_cart == CART_JAPAN ? "The Japanese original, Phantasy Star: Sennenki no Owari ni, with its own saves."
                                                                       : "Your Phantasy Star IV (USA), checked and ready.")
                               : rom_problem[0] ? "The ROM that's installed can't be used: Start game says why, then asks for another."
                               : "Start game asks for your copy of Phantasy Star IV (USA, or the Japanese original): a .bin, .md, .gen or .smd file, or the .zip or .7z it came in.")
        : menu_sel == L_CART ? (rom_other_installed() || psiv_cart == CART_JAPAN
                                    ? "The cartridge you play: Phantasy Star IV (USA), or the Japanese original, Phantasy Star: Sennenki no Owari ni. Each has its own saves."
                                    : "The cartridge you play: Phantasy Star IV (USA), or the Japanese original, Phantasy Star: Sennenki no Owari ni. Japan asks for its ROM the first time.")
        : menu_sel == L_MODE ? (classic ? "Classic: the original game, unchanged. Every addition is off."
                                : "Enhanced: modern text and battle menus, widescreen, battle depth and effects, and the port's other additions.")
        : menu_sel == L_SETTINGS ? "The display, sound, battles and controls, and what each button does."
        : "Leave the game.";
    float ab = y0 + 6.0f + row * rows + 9.5f;
    seq_in((int)rows + 1);
    if (L.side) m_wrap(cx - pw / 2.0f, ab, pw, 7.6f, 3, 3.8f, about, C_VALUE, 1);   /* under the panel, as wide */
    else m_wrap(cx - 95.0f, ab, 190.0f, 7.6f, 2, 3.8f, about, C_VALUE, 1);
    seq_end();

    {   /* the music's switch: a pair of notes at the top right, struck through when it is off */
        int on = SDL_strcasecmp(setting("audio.launcher_music"), "off") != 0;
        float bx = W - 15.0f, by = 15.0f, r = 9.5f;
        uint32_t ink = on ? C_GOLD : C_DIM;
        m_box(bx - r, by - r, bx + r, by + r, r, C_PANEL_TOP, C_PANEL_LOW, 236);
        m_frame(bx - r, by - r, bx + r, by + r, r, on ? C_GOLD : C_RULE, on ? 190 : 130);
        m_box(bx - 5.8f, by + 1.6f, bx - 1.6f, by + 5.0f, 1.7f, ink, ink, 255);     /* the heads */
        m_box(bx + 0.8f, by + 1.6f, bx + 5.0f, by + 5.0f, 1.7f, ink, ink, 255);
        m_box(bx - 2.5f, by - 5.2f, bx - 1.6f, by + 3.4f, 0.0f, ink, ink, 255);     /* their stems */
        m_box(bx + 4.1f, by - 5.2f, bx + 5.0f, by + 3.4f, 0.0f, ink, ink, 255);
        m_box(bx - 2.5f, by - 5.4f, bx + 5.0f, by - 3.2f, 0.0f, ink, ink, 255);     /* and the beam */
        if (!on)
            for (int k = 0; k <= 26; k++) {
                float t = (float)k / 26.0f, x = bx - 6.0f + 12.0f * t, y = by + 6.0f - 12.0f * t;
                m_box(x - 0.85f, y - 0.85f, x + 0.85f, y + 0.85f, 0.85f, 0xF07882, 0xF07882, 255);
            }
        m_hit(bx - r - 1.5f, by - r - 1.5f, bx + r + 1.5f, by + r + 1.5f, HIT_MUSIC, 0);
    }
    {   /* the menus' language: its flag, beside the Discord button (L; a shoulder button) */
        float bx = W - 15.0f - 46.0f, by = 15.0f, r = 9.5f;
        flag_badge(ui_lang, bx, by, r);
        m_frame(bx - r, by - r, bx + r, by + r, r, lang_open ? C_GOLD : C_RULE, lang_open ? 220 : 150);
        m_hit(bx - r - 1.5f, by - r - 1.5f, bx + r + 1.5f, by + r + 1.5f, HIT_LANG, -1);
    }
    {   /* the Discord server: Discord's mark, white on its blue, beside the notes */
        float bx = W - 15.0f - 23.0f, by = 15.0f, r = 9.5f, k = 6.3f;
        m_box(bx - r, by - r, bx + r, by + r, r, 0x5865F2, 0x5865F2, 255);
        if (m_ttf)
            ui_mask(&m_cv, DISCORD_MARK, DISCORD_MARK_N, DISCORD_MARK_N, (bx - k) * m_S, (by - k + 0.2f) * m_S,
                    (bx + k) * m_S, (by + k + 0.2f) * m_S, 0xFFFFFF, 255);
        else m_text(bx, by + 2.5f, 5.0f, "D", 0xFFFFFF, 2);
        m_hit(bx - r - 1.5f, by - r - 1.5f, bx + r + 1.5f, by + r + 1.5f, HIT_DISCORD, 0);
    }

    {
        char footer[720];
        snprintf(footer, sizeof footer, "%s %s", APP_NAME, PSIV_VERSION);
        if (jukebox_pack_active()) {
            size_t used = strlen(footer);
            char pack_label[520];
            if (jukebox_pack_label(pack_label, sizeof pack_label))
                snprintf(footer + used, sizeof footer - used, " -- Active music pack: %s", pack_label);
            else
                snprintf(footer + used, sizeof footer - used, " -- Custom music pack active");
        }
        m_text(6.0f, H - 5.0f, 3.2f, footer, C_DIM, 0);
    }
    if (lang_open) draw_lang_list(W);
}

/* Load game: the page's three slots as cards -- the slot's number among them all, the party's faces
 * (from the ROM), the leader and their level, the world, the meseta -- and the pages' tabs */
#define LOAD_H 190.0f
static void draw_load(float W, float H, const char *hint) {
    static const char *const WORLDS[6] = {"Motavia", "Dezolis", "Rykros", "Zelan", "Kuran", "The Air Castle"};
    const float pad = 10.0f;
    int on_auto = load_on_auto();
    const uint8_t *cart = load_cartridge();
    char t[64];
    float top = 30.0f, gap = 3.0f, ch = (H - 16.0f - top - 2.0f * gap) / 3.0f;
    if (on_auto)                                     /* its one card, and what it is */
        m_wrap(pad + 4.0f, top + ch + gap + 14.0f, W - 2.0f * pad - 8.0f, 9.0f, 4, 4.3f,
               "The game saves here for you as you play: each time you come to a new place, and every few minutes "
               "on the way. It is one save, made over each time; your own saves are never touched. "
               "Settings > Game > Auto save turns it off.", C_SOFT, 0);
    for (int k = 0; k < (on_auto ? 1 : 3); k++) {
        float c0 = top + (float)k * (ch + gap), c1 = c0 + ch, mid = (c0 + c1) / 2.0f, x0 = pad, x1 = W - pad;
        int sel = k == menu_sel, saved = savepages_saved(cart, k);
        const uint8_t *d = &cart[0x100 + k * 0xA00];
        if (sel) m_box(x0, c0, x1, c1, 7.0f, C_GOLD, C_GOLD_LOW, 255);
        else m_box(x0, c0, x1, c1, 7.0f, 0x243470, 0x1A2658, 255);
        m_hit(x0, c0, x1, c1, HIT_ROW, k);
        snprintf(t, sizeof t, "%d", load_page * 3 + k + 1);
        if (on_auto) m_text(x0 + 14.0f, mid + 1.8f, 4.2f, "Auto", sel ? C_INK : C_SOFT, 2);
        else m_text(x0 + 13.0f, mid + 3.6f, 8.4f, t, sel ? C_INK : C_SOFT, 2);
        if (!saved) {
            m_text(x0 + 28.0f, mid + 2.2f, 5.0f, "Empty", sel ? C_INK_SOFT : C_DIM, 0);
            continue;
        }
        int ids[5], n = 0;
        for (int i = 0; i < 5; i++)
            if (d[0x30A + i] < 11) ids[n++] = d[0x30A + i];
        float ps = fminf(27.0f, ch - 12.0f), px = x0 + 28.0f;
        int faces = 0;
        for (int i = 0; i < n && m_ttf; i++) faces += ui_portrait(ids[i]) != NULL;
        if (faces) {
            for (int i = 0; i < n; i++) {
                const UiImage *im = ui_face(ids[i], ps * m_S);
                m_box(px, mid - ps / 2.0f, px + ps, mid + ps / 2.0f, 1.5f, 0x0C1440, 0x0C1440, 255);
                if (im) ui_image(&m_cv, im, px * m_S, (mid - ps / 2.0f) * m_S, ps * m_S, 0, 255);
                px += ps + 2.0f;
            }
            px = x0 + 28.0f + 5.0f * (ps + 2.0f) + 5.0f;
        }
        if (n) {
            m_text(px, mid - 1.6f, 5.2f, UI_CHAR_NAMES[ids[0]], sel ? C_INK : C_TEXT, 0);
            snprintf(t, sizeof t, "LV %u", (unsigned)(d[0x400 + ids[0] * 0x80 + 8] << 8 | d[0x400 + ids[0] * 0x80 + 9]));
            m_text(x1 - 10.0f, mid - 1.6f, 5.2f, t, sel ? C_INK : C_TEXT, 1);
        }
        m_text(px, mid + 9.4f, 4.4f, d[0x300] < 6 ? WORLDS[d[0x300]] : "", sel ? C_INK_SOFT : C_SOFT, 0);
        {   /* the meseta, its thousands apart */
            unsigned long v = (unsigned long)d[0x338] << 24 | (unsigned long)d[0x339] << 16 | (unsigned long)d[0x33A] << 8 | d[0x33B];
            char raw[16];
            int len = snprintf(raw, sizeof raw, "%lu", v), o = 0;
            for (int i = 0; i < len; i++) {
                if (i && (len - i) % 3 == 0) t[o++] = ',';
                t[o++] = raw[i];
            }
            snprintf(t + o, sizeof t - (size_t)o, " meseta");
        }
        m_text(x1 - 10.0f, mid + 9.4f, 4.4f, t, sel ? C_INK_SOFT : C_SOFT, 1);
    }
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* a boss's picture (arenapic.h) at its frame now, nearest-pixel, into units x0..x0+w, y0..y0+h */
static uint64_t arena_anim_t(void) { return SDL_GetTicks() * 60 / 1000; }
/* The part of a boss's picture that is shown (PsiLok, 2026-11-19: "lets make them cropped/zoomed in to eliminate
 * backdrop imperfections like Zio at Nervus and Profound Darkness"). Some stages do not fill the battle's picture:
 * Zio's has black above its cloud and a black notch under it (the party's windows cover that in the fight),
 * Profound Darkness's a black band along the foot. Rows that are black across their middle three quarters are left
 * off, top and bottom, then black columns at the sides; what is shown is the largest piece of the rest in the
 * picture's own shape, about its middle (so it comes out enlarged). A stage that fills its picture is shown whole. */
static void arena_pic_crop(const ArenaPic *pic, int *cx, int *cy, int *cw, int *ch) {
    static const uint8_t *seen[ARENA_MAX];
    static int box[ARENA_MAX][4];
    int i = (int)(pic - arena_pics), w = pic->w, h = pic->h;
    *cx = *cy = 0; *cw = w; *ch = h;
    if (i < 0 || i >= ARENA_MAX || !pic->px || !pic->nruns) return;
    if (seen[i] != pic->px) {
        int k = pic->run_frame[0];
        const uint8_t *src = pic->px + (size_t)k * (size_t)w * (size_t)h;
        const uint16_t *pal = pic->pal + k * 64;
        int y0 = 0, y1 = h, x0 = 0, x1 = w, m0 = w / 8, m1 = w - w / 8;
#define ROW_BLACK(y, n) do { n = 0; for (int x = m0; x < m1; x++) n += !(pal[src[(y) * w + x] & 63] & 0x0EEE); } while (0)
        for (int n; y0 < h; y0++) { ROW_BLACK(y0, n); if (n * 100 < (m1 - m0) * 98) break; }
        for (int n; y1 > y0; y1--) { ROW_BLACK(y1 - 1, n); if (n * 100 < (m1 - m0) * 98) break; }
#undef ROW_BLACK
        for (int side = 0; side < 2; side++)
            while (x1 > x0) {
                int x = side ? x1 - 1 : x0, n = 0;
                for (int y = y0; y < y1; y++) n += !(pal[src[y * w + x] & 63] & 0x0EEE);
                if (n * 100 < (y1 - y0) * 98) break;
                if (side) x1--; else x0++;
            }
        int bw = x1 - x0, bh = y1 - y0;
        if (bh < h / 3 || bw < w / 3) { x0 = y0 = 0; bw = w; bh = h; }     /* (next to nothing left: whole) */
        int pw = bh * w / h, ph = bh;                             /* the picture's shape inside it */
        if (pw > bw) { pw = bw; ph = bw * h / w; }
        box[i][0] = x0 + (bw - pw) / 2; box[i][1] = y0 + (bh - ph) / 2; box[i][2] = pw; box[i][3] = ph;
        seen[i] = pic->px;
    }
    *cx = box[i][0]; *cy = box[i][1]; *cw = box[i][2]; *ch = box[i][3];
}

static void draw_arena_pic(const ArenaPic *pic, float x0, float y0, float w, float h) {
    int k = arenapic_frame_at(pic, arena_anim_t());
    int cx, cy, cw, ch;
    arena_pic_crop(pic, &cx, &cy, &cw, &ch);
    const uint8_t *src = pic->px + (size_t)k * (size_t)pic->w * (size_t)pic->h;
    const uint16_t *pal = pic->pal + k * 64;
    uint32_t rgb[64];
    for (int c = 0; c < 64; c++) {
        unsigned v = pal[c];
        unsigned r = (v >> 1 & 7) * 36, g = (v >> 5 & 7) * 36, bl = (v >> 9 & 7) * 36;
        rgb[c] = r << 16 | g << 8 | bl;
    }
    int X0 = (int)(x0 * m_S), Y0 = (int)(y0 * m_S), X1 = (int)((x0 + w) * m_S), Y1 = (int)((y0 + h) * m_S);
    static int16_t from[8192];                           /* the picture's column in each of ours */
    int Xa = X0 < m_cv.x0 ? m_cv.x0 : X0, Xb = X1 > m_cv.x1 ? m_cv.x1 : X1;
    if (Xb > Xa + 8192) Xb = Xa + 8192;
    ui_touched(&m_cv, Xa, Y0, Xb, Y1);
    for (int X = Xa; X < Xb; X++) {
        int u = cx + (int)((float)(X - X0) * (float)cw / (float)(X1 - X0));
        from[X - Xa] = (int16_t)(u >= cx + cw ? cx + cw - 1 : u);
    }
    for (int Y = Y0; Y < Y1; Y++) {
        if (Y < m_cv.y0 || Y >= m_cv.y1) continue;
        int v = cy + (int)((float)(Y - Y0) * (float)ch / (float)(Y1 - Y0));
        if (v >= cy + ch) v = cy + ch - 1;
        const uint8_t *row = &src[v * pic->w];
        uint32_t *dst = &m_cv.px[(size_t)Y * (size_t)m_cv.stride];
        for (int X = Xa; X < Xb; X++) dst[X] = 0xFF000000u | rgb[row[from[X - Xa]]];
    }
}
/* The Boss Arena's card: over the game while a fight's save loads and the party waits on the field
 * (the map never shows), fading as the battle comes in; after a fight, under the list. The boss
 * (its picture moving), its number and music, the quickest win. */
#define CARD_HOLD 4                                  /* fight frames before the card starts to go */
#define CARD_FADE 24                                 /* ... and over how many it goes */
static int wave_card_t;                              /* Wave Mode: frames since its card started to go */
static float arena_card_alpha(void) {
    if (!arena_mode || arena_scanning) return 0.0f;
    if (wave_mode) {                                 /* over the loading and a run's end; going as the walk starts */
        int w = wave_state();
        if (w == WAVE_OFF) return 0.0f;
        if (w == WAVE_LOADING || w == WAVE_RELOAD || w == WAVE_CLEARED || w == WAVE_LOST) return 1.0f;
        return wave_card_t >= CARD_FADE ? 0.0f : 1.0f - (float)wave_card_t / (float)CARD_FADE;
    }
    int s = arena_state();
    if (s == ARENA_FIGHTING) {
        int f = arena_fight_frames() - CARD_HOLD;
        return f <= 0 ? 1.0f : f >= CARD_FADE ? 0.0f : 1.0f - (float)f / (float)CARD_FADE;
    }
    return s == ARENA_LOADING || s == ARENA_WON || s == ARENA_LOST ? 1.0f : 0.0f;
}
static void arena_card(int ow, int oh, float alpha) {
    static SDL_Texture *tex;
    static uint32_t *buf;
    static int tw, th, last_i = -2, last_k = -2, last_hint = -1;
    int i = wave_mode ? 1000 + wave_current() * 10 + wave_node() : arena_current();
    const ArenaBoss *b = wave_mode ? NULL : arena_boss(i);
    const WaveRun *wr = wave_mode ? wave_run(wave_current()) : NULL;
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    if (!ui_ready() || (!b && !wr)) {                /* no font (or no fight): a plain cover */
        SDL_SetRenderDrawColor(renderer, 6, 9, 26, (Uint8)(alpha * 255.0f));
        SDL_RenderFillRect(renderer, NULL);
        return;
    }
    if (!tex || ow != tw || oh != th) {
        if (tex) SDL_DestroyTexture(tex);
        free(buf);
        buf = malloc((size_t)ow * (size_t)oh * 4);
        tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, ow, oh);
        tw = ow;
        th = oh;
        last_i = -2;
        if (!tex || !buf) return;
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    }
    const ArenaPic *pic = !wr && i < ARENA_MAX && arena_pic_state[i] > 0 ? &arena_pics[i] : NULL;
    int k = pic ? arenapic_frame_at(pic, arena_anim_t()) : wr ? (int)(wave_time() / 6) : -1;
    int hint = wr ? wave_state() == WAVE_CLEARED || wave_state() == WAVE_LOST
                  : arena_state() == ARENA_WON || arena_state() == ARENA_LOST;
    if (i != last_i || k != last_k || hint != last_hint) {   /* drawn again only when it changes */
        last_i = i;
        last_k = k;
        last_hint = hint;
        float sS = m_S, sx = m_ox, sy = m_oy;        /* (the menu's own, put back after) */
        UiCanvas scv = m_cv;
        int sttf = m_ttf;
        m_S = fminf((float)ow / 320.0f, (float)oh / 224.0f);
        m_ox = m_oy = 0;
        m_ttf = 1;
        m_cv = (UiCanvas){buf, ow, 0, 0, ow, oh};
        ui_set_straight_alpha(1);
        ui_round_rect_v(&m_cv, 0, 0, (float)ow, (float)oh, 0, 0x101A44, 0x02040E, 255);
        float W = (float)ow / m_S, H = (float)oh / m_S, cx = W / 2.0f;
        if (wr) {                                    /* Wave Mode: the battle coming, where, and the time so far */
            int nn = wave_node() < WAVE_NODES ? wave_node() : WAVE_NODES - 1;
            const WaveNode *nd = &wr->node[nn];
            char t[160], tm[32];
            float y = H / 2.0f - 34.0f;
            snprintf(t, sizeof t, "WAVE MODE   \xC2\xB7   %s", wr->name);
            m_text(cx, y, 3.8f, t, C_SOFT, 2);
            if (hint) {                              /* the run over: how it ended, not a battle to come */
                int won = wave_state() == WAVE_CLEARED;
                m_text(cx, y + 18.0f, 10.0f, won ? "Run cleared" : "Run over", won ? 0xA8F0B4 : 0xF4A0A0, 2);
                if (won) snprintf(t, sizeof t, "All %d battles won", WAVE_NODES);
                else snprintf(t, sizeof t, "Defeated in battle %d, at %s", nn + 1, nd->place);
                m_text(cx, y + 31.0f, 5.0f, t, C_TEXT, 2);
            } else {
                snprintf(t, sizeof t, "Battle %d of %d", nn + 1, WAVE_NODES);
                m_text(cx, y + 18.0f, 10.0f, t, C_GOLD, 2);
                m_text(cx, y + 31.0f, 5.6f, nd->place, C_TEXT, 2);
                m_text(cx, y + 40.0f, 4.2f, nd->enemies, C_VALUE, 2);
            }
            uint8_t ids[5];
            int np = wave_party(ids);
            float fw = 16.0f, gap = 6.0f, px = cx - ((float)np * fw + (float)(np - 1) * gap) / 2.0f, fy = y + 48.0f;
            for (int q = 0; q < np; q++) {
                const UiImage *im = arena_faces && ids[q] < 11 ? ui_portrait(ids[q]) : NULL;
                m_box(px, fy, px + fw, fy + fw, 1.5f, 0x0C1440, 0x0C1440, 255);
                if (im) ui_image(&m_cv, im, px * m_S, fy * m_S, fw * m_S, 0, wave_fell() >> q & 1 ? 150 : 255);
                px += fw + gap;
            }
            if (wave_time()) {
                wave_time_text(wave_time(), tm, sizeof tm);
                snprintf(t, sizeof t, "Time in battle so far  %s", tm);
                m_text(cx, fy + fw + 10.0f, 4.0f, t, 0xA8F0B4, 2);
            }
            if (hint) m_text(cx, H - 8.0f, 3.6f, "Press any button for Wave Mode", C_HINT, 2);
            ui_set_straight_alpha(0);
            SDL_UpdateTexture(tex, NULL, buf, ow * 4);
            m_S = sS, m_ox = sx, m_oy = sy, m_cv = scv, m_ttf = sttf;
            SDL_SetTextureAlphaModFloat(tex, alpha);
            SDL_RenderTexture(renderer, tex, NULL, NULL);
            return;
        }
        float pw = 216.0f, ph = pic ? pw * (float)pic->h / (float)pic->w : 0.0f;
        float y = (H - (ph + 62.0f)) / 2.0f;     /* the whole stack, centred */
        char t[128];
        snprintf(t, sizeof t, "BOSS ARENA   \xC2\xB7   %d of %d", i + 1, arena_count());
        m_text(cx, y + 5.0f, 3.6f, t, C_SOFT, 2);
        m_text(cx, y + 19.0f, 8.4f, b->name, C_GOLD, 2);
        y += 27.0f;
        if (pic) {
            float x0 = cx - pw / 2.0f;
            m_box(x0 - 3.0f, y - 3.0f, x0 + pw + 3.0f, y + ph + 3.0f, 4.0f, C_PANEL_TOP, C_PANEL_LOW, 255);
            draw_arena_pic(pic, x0, y, pw, ph);
            m_frame(x0 - 3.0f, y - 3.0f, x0 + pw + 3.0f, y + ph + 3.0f, 4.0f, C_RULE, 140);
            y += ph + 3.0f;
        }
        m_text(cx, y + 13.0f, 4.4f, arena_music(i), C_VALUE, 2);
        int best = arena_best(i);
        if (best) snprintf(t, sizeof t, "Best %d:%02d", best / 60, best % 60);
        else snprintf(t, sizeof t, "Not beaten yet");
        m_text(cx, y + 23.0f, 3.8f, t, best ? 0xA8F0B4 : C_HINT, 2);
        if (hint) m_text(cx, H - 8.0f, 3.6f, "Press any button for the Boss Arena", C_HINT, 2);
        ui_set_straight_alpha(0);
        SDL_UpdateTexture(tex, NULL, buf, ow * 4);
        m_S = sS, m_ox = sx, m_oy = sy, m_cv = scv, m_ttf = sttf;
    }
    SDL_SetTextureAlphaModFloat(tex, alpha);
    SDL_RenderTexture(renderer, tex, NULL, NULL);
}

/* Wave Mode under way: which battle, and the time in battle so far, top centre */
static void wave_hud(int ow, int oh, float card) {
    int w = wave_state();
    if (card >= 0.99f || (w != WAVE_WALKING && w != WAVE_FIGHTING)) return;
    char t[64], tm[32];
    wave_time_text(wave_time(), tm, sizeof tm);
    snprintf(t, sizeof t, "BATTLE %d/%d  %s", wave_node() + 1, WAVE_NODES, tm);
    float s = note_scale(oh), tw = note_width(t, s), th = 8.0f * s;
    float x = ((float)ow - tw) / 2.0f, y = 4.0f * s;
    Uint8 a = (Uint8)((1.0f - card) * 255.0f);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_FRect bg = {x - 5.0f * s, y - 3.0f * s, tw + 10.0f * s, th + 6.0f * s};
    SDL_SetRenderDrawColor(renderer, 12, 18, 40, (Uint8)(a * 200 / 255));
    SDL_RenderFillRect(renderer, &bg);
    note_text(t, x, y, s, 0xFFE08A, a);
}

/* the picture shown now, for the menu's signature (it is drawn again when this changes) */
static uint64_t arena_anim_sig(void) {
    if (menu_screen != MENU_ARENA || menu_sel < 0 || menu_sel >= ARENA_MAX || arena_pic_state[menu_sel] <= 0) return 0;
    return (uint64_t)arenapic_frame_at(&arena_pics[menu_sel], arena_anim_t()) + 1;
}

/* Mods: each mod a card -- its name, who made it, what it holds and changes -- and whether it is on */
/* Mods: its four sections, each a card -- what is in it, and what is on */
/* A section of Mods: its rows -- Audio's switches, the mods, and the row that adds one */
static void draw_mods_list(float W, float H, const char *hint) {
    const float pad = 10.0f;
    char t[640];
    int classic = classic_mode(), here = 0;
    mods_rows();
    for (int i = 0; i < mod_nrows; i++) here += mod_rows[i].kind == ROW_MOD;
    {   /* Install MOD, in the title's row: a mod from a file, into its own section (asked, if nothing in it says) */
        int sel = menu_sel < 0;
        float lw = m_head_width("Install mod", 4.2f), x1 = W - pad, x0 = x1 - lw - 21.0f, a = 7.0f, b = 20.0f;
        float my = (a + b) / 2.0f, lx = x0 + 8.0f;
        uint32_t ink = sel ? C_INK : C_GOLD;
        if (sel) m_box(x0, a, x1, b, 6.5f, C_GOLD, C_GOLD_LOW, 255);
        else { m_box(x0, a, x1, b, 6.5f, 0x2A3A7C, 0x1A2658, 240); m_frame(x0, a, x1, b, 6.5f, C_GOLD, 170); }
        m_box(lx, my - 0.65f, lx + 5.0f, my + 0.65f, 0.4f, ink, ink, 255);          /* a plus */
        m_box(lx + 1.85f, my - 2.5f, lx + 3.15f, my + 2.5f, 0.4f, ink, ink, 255);
        m_head(lx + 8.0f, my + 2.1f, 4.2f, "Install mod", ink, 0, 0);
        m_hit(x0, a, x1, b, HIT_MODE, 0);
    }
    float y = 31.0f;
    if (!here && mods_cat != MC_AUDIO) {             /* none yet: what goes here */
        static const char *const NONE[MOD_CATS] = {
            "No translations yet. Add one with the row below.",
            "No sprites yet. Add a mod the Sprite Workshop made with the row below.", "",
            "Nothing else yet. A mod is also a folder you put in the mods folder, beside your saves:"};
        m_wrap(pad + 2.0f, 37.0f, W - 2.0f * pad - 4.0f, 6.0f, 2, 3.8f, NONE[mods_cat], C_VALUE, 0);
        y = 50.0f;
        if (mods_cat == MC_MISC) {
            char dir[1100];
            path_in_home(dir, sizeof dir, "mods");
            m_wrap(pad + 2.0f, 49.0f, W - 2.0f * pad - 4.0f, 5.6f, 2, 3.4f, dir, C_SOFT, 0);
            y = 62.0f;
        }
    }
    const float h = 31.0f;                           /* (four rows: Audio's three switches and its add row) */
    int rows = (int)((H - 17.0f - y) / (h + 4.0f));
    if (rows < 1) rows = 1;
    int first = menu_sel >= rows ? menu_sel - rows + 1 : 0;
    for (int i = first; i < mod_nrows && i < first + rows; i++) {
        const ModRow *r = &mod_rows[i];
        int sel = menu_sel == i;
        float a = y + (h + 4.0f) * (float)(i - first), b = a + h;
        if (r->kind == ROW_ADD) {                    /* the last row: one from a file */
            static const char *const ADD[MOD_CATS] = {"Add a translation", "Add sprites", "Add a music or voice pack",
                                                      "Add a mod"};
            static const char *const HOW[MOD_CATS] = {
                "Pick the file you downloaded: a translation pack (.zip, .7z, .txt) or a fan translation's patch (.ips, "
                ".bps, or the .zip or .7z it came in). It goes in here, switched on.",
                "Pick a mod's .zip (or .7z), as the Sprite Workshop exports it. It goes in here, switched on.",
                "Pick the pack's .zip or .7z: a music pack goes in the music folder, the voice pack in voices. Switched on.",
                "Pick a mod's .zip or .7z. It goes in the mods folder, switched on, and shows in the sections it belongs to."};
            if (sel) m_box(pad, a, W - pad, b, 8.0f, C_GOLD, C_GOLD_LOW, 255);
            else m_box(pad, a, W - pad, b, 8.0f, 0x1C2A5C, 0x152048, 255);
            m_text(pad + 10.0f, a + 12.5f, 6.0f, ADD[mods_cat], sel ? C_INK : C_TEXT, 0);
            m_wrap(pad + 10.0f, a + 20.0f, W - 2.0f * pad - 20.0f, 5.6f, 2, 3.6f, HOW[mods_cat], sel ? C_INK_SOFT : C_VALUE, 0);
            m_hit(pad, a, W - pad, b, HIT_ROW, i);
            continue;
        }
        const char *name, *about = NULL;
        int has = 1, on;
        if (r->kind == ROW_MOD) {
            const ModInfo *m = &mod_list[r->mod];
            int n = 0;
            name = m->name;
            on = m->on;
            about = m->about[0] ? m->about : NULL;
            if (m->author[0]) n = snprintf(t, sizeof t, "by %s", m->author);
            if (m->sprites)
                n += snprintf(t + n, sizeof t - (size_t)n, "%s%d sprite file%s", n ? "   " : "", m->sprites, m->sprites == 1 ? "" : "s");
            if (m->faces)
                n += snprintf(t + n, sizeof t - (size_t)n, "%s%d face%s for the game's letters%s", n ? "   " : "", m->faces,
                              m->faces == 1 ? "" : "s",
                              SDL_strcasecmp(setting("enhance.text"), "original") ? "   (needs Text: The game's own)" : "");
            if (m->lines)
                n += snprintf(t + n, sizeof t - (size_t)n, "%sa translation: %d line%s%s", n ? "   " : "", m->lines,
                              m->lines == 1 ? "" : "s",
                              !SDL_strcasecmp(setting("enhance.text"), "original") ? "   (needs Text: Modern)" : "");
            if (m->edition && n < (int)sizeof t)
                n += snprintf(t + n, sizeof t - (size_t)n, "%stheir whole game, with its own saves", n ? "   " : "");
            if (m->sounds && n < (int)sizeof t)
                n += snprintf(t + n, sizeof t - (size_t)n, "%s%d sound file%s", n ? "   " : "", m->sounds, m->sounds == 1 ? "" : "s");
            if (!n) snprintf(t, sizeof t, "nothing in it this version can use");
        } else if (r->kind == ROW_MUSIC) {
            name = "Music pack";
            has = jukebox_files > 0;
            on = SDL_strcasecmp(setting("enhance.custom_music"), "off") != 0;
            if (has && jukebox_pack_active()) {
                char pack_label[520];
                if (jukebox_pack_label(pack_label, sizeof pack_label))
                    snprintf(t, sizeof t, "Active: %s -- %d of the game's songs from the music folder",
                             pack_label, jukebox_files);
                else
                    snprintf(t, sizeof t, "%d of the game's songs from the music folder", jukebox_files);
            } else if (has) snprintf(t, sizeof t, "%d of the game's songs from the music folder", jukebox_files);
            else snprintf(t, sizeof t, "None in the music folder: add a pack with the last row");
            about = "A music pack, or files of your own, playing in place of the game's songs.";
        } else if (r->kind == ROW_BVOX) {
            name = "Battle voices";
            has = battlevox_count() > 0;
            on = SDL_strcasecmp(setting("enhance.voices"), "off") != 0;
            if (has) snprintf(t, sizeof t, "%d takes: the party's shouts, grunts and breaths", battlevox_count());
            else snprintf(t, sizeof t, "None yet: add the voice pack with the last row");
            about = "The party shout as they attack, grunt when hit, draw breath as they cast.";
        } else {
            name = "Scene voices";
            has = scenevox_pages() > 0;
            on = SDL_strcasecmp(setting("enhance.scene_voices"), "off") != 0;
            if (has && scenevox_own()) snprintf(t, sizeof t, "%d pages of the story voiced, %d of them in your own takes", scenevox_pages(), scenevox_own());
            else if (has) snprintf(t, sizeof t, "%d pages of the story voiced", scenevox_pages());
            else snprintf(t, sizeof t, "None yet: add the voice pack with the last row");
            about = "The story's scenes spoken aloud. Off: they're read, as ever.";
        }
        on = on && !classic;
        if (sel) m_box(pad, a, W - pad, b, 8.0f, C_GOLD, C_GOLD_LOW, 255);
        else m_box(pad, a, W - pad, b, 8.0f, 0x243470, 0x1A2658, 255);
        if (sel && has) {                            /* Delete, on the lit row */
            float x1 = W - pad - 7.0f, x0 = x1 - 22.0f, y0 = a + 18.5f, y1 = a + 26.5f;
            m_box(x0, y0, x1, y1, 4.0f, 0x6A2A1A, 0x5A2216, 255);
            m_text((x0 + x1) / 2.0f, y0 + 5.8f, 3.6f, "Delete", 0xFFE2D6, 2);
            m_hit(x0, y0, x1, y1, HIT_DELETE, i);
        }
        m_text(pad + 10.0f, a + 12.5f, 6.0f, name, sel ? C_INK : classic || !has ? C_DIM : C_GOLD, 0);
        m_text(W - pad - 10.0f, a + 12.5f, 5.2f, !has ? "None" : on ? "On" : "Off", sel ? C_INK : on && has ? 0xA8F0B4 : C_DIM, 1);
        m_text(pad + 10.0f, a + 20.0f, 3.6f, t, sel ? C_INK_SOFT : C_SOFT, 0);
        if (about) m_wrap(pad + 10.0f, a + 27.0f, W - 2.0f * pad - 20.0f - (sel && has ? 28.0f : 0.0f), 5.6f, 1, 3.6f, about,
                          sel ? C_INK_SOFT : C_VALUE, 0);   /* (clear of the Delete button) */
        m_hit(pad, a, W - pad, b, HIT_ROW, i);
    }
    if (mod_nrows > rows) {
        snprintf(t, sizeof t, "%d to %d of %d", first + 1, first + rows < mod_nrows ? first + rows : mod_nrows, mod_nrows);
        m_text(W - pad - 2.0f, H - 6.5f, 3.4f, t, C_DIM, 1);
    }
    if (classic) m_text(pad + 2.0f, H - 15.0f, 3.6f, "Mods are off in Classic. Set Mode to Enhanced to use them.", C_SOFT, 0);
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* Start game: how it opens, a card each */
static void draw_start(float W, float H, const char *hint) {
    const float pad = 10.0f;
    static const char *const NAME[2] = {"Original title", "Cinematic opening"};
    static const char *const ABOUT[2] = {
        "The game as it starts by itself: the title screen, its story and its own menu.",
        "The story told as a film. A new game begins as it ends."};
    m_head(pad + 2.0f, 17.0f, 6.0f, "Start game", C_GOLD, HEAD_TRAIL, 0);
    m_box(pad, 25.5f, W - pad, 26.0f, 0, C_RULE, C_RULE, 80);
    for (int k = 0; k < 2; k++) {
        int sel = menu_sel == k;
        float a = 34.0f + 45.0f * (float)k, b = a + 38.0f;
        if (sel) m_box(pad, a, W - pad, b, 8.0f, C_GOLD, C_GOLD_LOW, 255);
        else m_box(pad, a, W - pad, b, 8.0f, 0x243470, 0x1A2658, 255);
        m_text(pad + 10.0f, a + 14.0f, 6.4f, NAME[k], sel ? C_INK : C_GOLD, 0);
        m_wrap(pad + 10.0f, a + 24.0f, W - 2.0f * pad - 20.0f, 6.6f, 2, 3.8f, ABOUT[k], sel ? C_INK_SOFT : C_VALUE, 0);
        m_hit(pad, a, W - pad, b, HIT_ROW, k);
    }
    draw_back_pill(pad, pad + 62.0f, 34.0f + 45.0f * 2.0f, 0);    /* Back, under them (as the rail's) */
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* The Jukebox's three sources, as small pictures centred on (cx, cy), `s` units a step: the
 * Mega Drive's sound chip (a chip, its legs and its notch), Algol (a wave), Proto Algol (a saw), a music pack (a 1/4"
 * jack plug: the cable, the grip, the sleeve, the ring between, the tip). `bg` cuts the gaps. */
static void jb_icon(int kind, float cx, float cy, float s, uint32_t c, uint32_t bg) {
    if (kind == JB_CHIP) {
        float w = 7.0f * s, h = 4.6f * s;
        for (int k = 0; k < 4; k++) {
            float x = cx - w / 2.0f + ((float)k + 0.5f) * w / 4.0f;
            m_box(x - 0.45f * s, cy - h / 2.0f - 1.3f * s, x + 0.45f * s, cy + h / 2.0f + 1.3f * s, 0, c, c, 255);
        }
        m_box(cx - w / 2.0f, cy - h / 2.0f, cx + w / 2.0f, cy + h / 2.0f, 0.7f * s, c, c, 255);
        m_box(cx - w / 2.0f + 0.8f * s, cy - h / 2.0f + 0.8f * s, cx - w / 2.0f + 1.9f * s, cy - h / 2.0f + 1.9f * s,
              0.55f * s, bg, bg, 255);
    } else if (kind == JB_ALGOL) {                   /* a clean wave */
        for (int k = 0; k <= 36; k++) {
            float t = (float)k / 36.0f, x = cx - 4.6f * s + 9.2f * s * t, y = cy - 2.4f * s * sinf(t * 9.4247780f);
            m_box(x - 0.5f * s, y - 0.5f * s, x + 0.5f * s, y + 0.5f * s, 0.5f * s, c, c, 255);
        }
    } else if (kind == JB_PROTO) {                   /* a saw: the synth's */
        for (int k = 0; k <= 36; k++) {
            float t = (float)k / 36.0f, x = cx - 4.6f * s + 9.2f * s * t, ph = t * 2.0f - floorf(t * 2.0f);
            float y = cy + 2.4f * s * (1.0f - 2.0f * ph);
            m_box(x - 0.45f * s, y - 0.45f * s, x + 0.45f * s, y + 0.45f * s, 0.45f * s, c, c, 255);
        }
        m_box(cx - 0.45f * s, cy - 2.4f * s, cx + 0.45f * s, cy + 2.4f * s, 0.3f * s, c, c, 255);   /* (its edge) */
    } else {
        m_box(cx - 6.0f * s, cy - 0.45f * s, cx - 2.6f * s, cy + 0.45f * s, 0.3f * s, c, c, 255);   /* the cable */
        m_box(cx - 3.0f * s, cy - 1.5f * s, cx + 0.4f * s, cy + 1.5f * s, 0.9f * s, c, c, 255);    /* the grip */
        m_box(cx + 0.4f * s, cy - 0.85f * s, cx + 3.6f * s, cy + 0.85f * s, 0, c, c, 255);         /* the sleeve */
        m_box(cx + 3.6f * s, cy - 0.85f * s, cx + 4.3f * s, cy + 0.85f * s, 0, bg, bg, 255);       /* the ring */
        m_box(cx + 4.3f * s, cy - 0.75f * s, cx + 6.0f * s, cy + 0.75f * s, 0.75f * s, c, c, 255); /* the tip */
    }
}

/* The pack label sits below the source tabs, using the empty space to their right. */
static void jukebox_pack_label_bounds(float *x0, float *x1) {
    float x = 10.0f;
    for (int k = 0; k < JB_PACK; k++) x += 18.0f + m_width(JUKEBOX_SOURCES[k], 4.2f) + 12.0f;
    float w = 18.0f + m_width(JUKEBOX_SOURCES[JB_PACK], 4.2f) + 8.0f;
    *x0 = x + 2.0f;
    *x1 = x + w - 2.0f;
}

static float jukebox_pack_marquee_offset(float overflow) {
    const uint64_t pause_ms = 1000;
    const float speed = 14.0f;                    /* menu units per second */
    uint64_t travel_ms = (uint64_t)ceilf(overflow * 1000.0f / speed);
    uint64_t cycle = pause_ms * 2 + travel_ms;
    uint64_t phase = (SDL_GetTicks() - jukebox_marquee_started) % cycle;
    if (phase <= pause_ms) return 0.0f;
    if (phase >= pause_ms + travel_ms) return overflow;
    return overflow * (float)(phase - pause_ms) / (float)travel_ms;
}

/* Included in menu_signature so only the small, clipped label is redrawn while it moves. */
static uint64_t jukebox_pack_marquee_signature(void) {
    char label[520];
    float x0, x1;
    if (menu_screen != MENU_JUKEBOX || jukebox_src != JB_PACK || !jukebox_files ||
        !jukebox_pack_label(label, sizeof label)) return 0;
    jukebox_pack_label_bounds(&x0, &x1);
    float overflow = m_width(label, 2.6f) - (x1 - x0);
    if (overflow <= 0.0f) return 0;
    return 1u + (uint64_t)floorf(jukebox_pack_marquee_offset(overflow) * m_S);
}

static void jukebox_draw_pack_label(void) {
    char label[520];
    float x0, x1;
    const float cap = 2.6f, baseline = 47.2f;
    if (jukebox_src != JB_PACK || !jukebox_files || !jukebox_pack_label(label, sizeof label)) return;
    jukebox_pack_label_bounds(&x0, &x1);
    float view_w = x1 - x0, text_w = m_width(label, cap);
    if (view_w <= 0.0f) return;
    if (text_w <= view_w) {
        m_text((x0 + x1) * 0.5f, baseline, cap, label, C_SOFT, 2);
        return;
    }
    if (!m_ttf) {                                  /* the 8x8 fallback has no clipped text canvas */
        char short_label[520];
        size_t len = strlen(label);
        const char *dots = "...";
        float dots_w = m_width(dots, cap);
        while (len) {
            do { len--; } while (len && ((unsigned char)label[len] & 0xC0) == 0x80);
            memcpy(short_label, label, len);
            short_label[len] = 0;
            if (m_width(short_label, cap) + dots_w <= view_w) break;
        }
        if (len) {
            snprintf(short_label + len, sizeof short_label - len, "%s", dots);
            m_text((x0 + x1) * 0.5f, baseline, cap, short_label, C_SOFT, 2);
        }
        return;
    }

    UiCanvas clip = m_cv;
    int cx0 = (int)floorf(x0 * m_S), cx1 = (int)ceilf(x1 * m_S);
    int cy0 = (int)floorf(44.0f * m_S), cy1 = (int)ceilf(47.8f * m_S);
    if (clip.x0 < cx0) clip.x0 = cx0;
    if (clip.x1 > cx1) clip.x1 = cx1;
    if (clip.y0 < cy0) clip.y0 = cy0;
    if (clip.y1 > cy1) clip.y1 = cy1;
    float offset = jukebox_pack_marquee_offset(text_w - view_w);
    ui_text(&clip, (x0 - offset) * m_S, baseline * m_S, cap * m_S, label, C_SOFT, m_alpha);
}

/* the Jukebox: what plays (a switch of three), the songs down the list -- the one playing, and a plug
 * by each your music pack has -- and what plays at the foot */
static void draw_jukebox(float W, float H, const char *hint) {
    const float pad = 10.0f;
    char t[160];
    {   /* the switch */
        float y0 = 29.5f, y1 = 43.5f, x = pad, mid = (y0 + y1) / 2.0f;
        float sx0 = x;
        for (int k = 0; k < JB_N; k++) {
            float w = 18.0f + m_width(JUKEBOX_SOURCES[k], 4.2f) + 8.0f;
            int on = jukebox_src == k, off = k == JB_PACK && !jukebox_files;
            uint32_t top = on ? C_GOLD : 0x26346A, low = on ? C_GOLD_LOW : 0x18214A;
            m_box(x, y0, x + w, y1, 6.0f, top, low, 255);
            uint32_t ink = on ? C_INK : off ? C_DIM : C_TEXT;
            jb_icon(k, x + 10.0f, mid, 0.95f, ink, on ? C_GOLD_LOW : 0x1E2A5C);
            m_text(x + 18.0f, mid + 1.6f, 4.2f, JUKEBOX_SOURCES[k], ink, 0);
            m_hit(x, y0, x + w, y1, HIT_PAGE, k);
            x += w + 4.0f;
        }
        if (menu_sel < 0) m_frame(sx0 - 2.0f, y0 - 2.0f, x - 2.0f, y1 + 2.0f, 7.5f, C_GOLD, 230);
        if (jukebox_files) {                         /* how much of the game your pack has */
            snprintf(t, sizeof t, "%d", jukebox_files);
            m_text(W - pad - 2.0f, mid + 1.5f, 3.6f, t, C_SOFT, 1);
            jb_icon(JB_PACK, W - pad - 8.0f - m_width(t, 3.6f), mid, 0.62f, C_SOFT, 0x1A2658);
        }
        jukebox_draw_pack_label();
    }
    float top = 48.0f, row = 14.0f, x0 = pad, x1 = W - pad - 14.0f, bottom = top + row * JUKEBOX_ROWS - 2.0f;
    for (int r = 0; r < JUKEBOX_ROWS && jukebox_top + r < JUKEBOX_N; r++) {
        int i = jukebox_top + r, sel = i == menu_sel, on = jukebox_song == JUKEBOX_FIRST + i;
        float a = top + row * (float)r, b = a + row - 2.0f, mid = (a + b) / 2.0f;
        if (sel) m_box(x0, a, x1, b, 6.5f, C_GOLD, C_GOLD_LOW, 255);
        else if (on) m_box(x0, a, x1, b, 6.5f, 0x3A4C8E, 0x2A3870, 255);
        snprintf(t, sizeof t, "%d", i + 1);
        m_text(x0 + 15.0f, mid + 1.5f, 3.8f, t, sel ? C_INK_SOFT : C_DIM, 1);
        m_text(x0 + 21.0f, mid + 1.7f, 4.6f, JUKEBOX_TITLES[i], sel ? C_INK : on ? C_GOLD : C_TEXT, 0);
        if (on) m_text(x1 - 40.0f, mid + 1.5f, 3.8f, "Playing", sel ? C_INK_SOFT : 0xA8F0B4, 1);
        if (JUKEBOX_FIRST + i == launcher_song()) {      /* the launcher's song: a tag */
            float tw = m_width("Launcher", 3.2f) + 7.0f, tx1 = on ? x1 - 44.0f - m_width("Playing", 3.8f) : x1 - 40.0f;
            m_box(tx1 - tw, mid - 4.0f, tx1, mid + 4.0f, 4.0f, sel ? 0x8A5A10 : 0x6A4A12, sel ? 0x6A4008 : 0x4A3008, 255);
            m_text(tx1 - tw / 2.0f, mid + 1.4f, 3.2f, "Launcher", 0xFFE08A, 2);
        }
        if (jukebox_file[i])                         /* your music pack has it */
            jb_icon(JB_PACK, x1 - 29.0f, mid, 0.62f, sel ? C_INK_SOFT : jukebox_src == JB_PACK ? 0xA8F0B4 : C_SOFT,
                    sel ? C_GOLD_LOW : on ? 0x2A3870 : 0x1A2658);
        snprintf(t, sizeof t, "$%02X", JUKEBOX_FIRST + i);
        m_text(x1 - 8.0f, mid + 1.5f, 3.6f, t, sel ? C_INK_SOFT : C_DIM, 1);
        m_hit(x0, a, x1, b, HIT_ROW, i);
    }
    if (jukebox_top > 0) {                           /* more above, more below: arrows (for touch, too) */
        m_arrow(x1 + 7.0f, top + 5.0f, 3.2f, 1, C_SOFT);
        m_hit(x1 + 1.0f, top, x1 + 13.0f, top + 14.0f, HIT_JUP, 0);
    }
    if (jukebox_top + JUKEBOX_ROWS < JUKEBOX_N) {
        m_arrow(x1 + 7.0f, bottom - 5.0f, 3.2f, 0, C_SOFT);
        m_hit(x1 + 1.0f, bottom - 14.0f, x1 + 13.0f, bottom, HIT_JDOWN, 0);
    }
    if (jukebox_song) {
        int i = jukebox_song - JUKEBOX_FIRST;
        snprintf(t, sizeof t, "Playing: %s, %s", JUKEBOX_TITLES[i],
                 jukebox_src == JB_ALGOL ? "on Algol"
                 : jukebox_src == JB_PROTO ? "on Proto Algol"
                 : jukebox_src == JB_PACK && jukebox_file[i] ? "from your music pack"
                 : jukebox_src == JB_PACK ? "on the chip (no file for it in your pack)" : "on the chip");
    } else snprintf(t, sizeof t, "%s", SDL_strcasecmp(setting("audio.launcher_music"), "off")
                                     ? "Playing the launcher's own song: choose one to hear it instead"
                                     : "Choose a song to hear it");
    int noted = prep_note[0] && SDL_GetTicks() < prep_note_until;
    if (noted) snprintf(t, sizeof t, "%s", prep_note);
    m_text(pad + 2.0f, bottom + 9.0f, 3.9f, t, noted ? C_GOLD : jukebox_song ? 0xA8F0B4 : C_DIM, 0);
    if (menu_sel >= 0 && menu_sel < JUKEBOX_N) {     /* the highlighted song: the launcher's, at a press */
        int is = JUKEBOX_FIRST + menu_sel == launcher_song();
        const char *b = is ? "The launcher's song" : "Set as launcher song";
        float bw = m_width(b, 3.8f) + 12.0f, bx1 = W - pad - 2.0f, bx0 = bx1 - bw;
        m_box(bx0, bottom + 3.0f, bx1, bottom + 12.5f, 4.5f, is ? 0x4A3008 : 0x26346A, is ? 0x3A2406 : 0x18214A, 255);
        m_text((bx0 + bx1) / 2.0f, bottom + 9.4f, 3.8f, b, is ? 0xFFE08A : C_TEXT, 2);
        if (!is) m_hit(bx0, bottom + 2.0f, bx1, bottom + 13.5f, HIT_MODE, 0);
    }
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* Boss Arena: the bosses down the left (a mark by those beaten), the one under the cursor on the
 * right -- its music, the story's party with their faces and levels, the quickest win */
static void draw_arena(float W, float H, const char *hint) {
    const float pad = 10.0f;
    const char *dot = m_ttf ? "   \xC2\xB7   " : "  -  ";
    char t[128];
    int n = arena_count();
    if (arena_result >= 0 && arena_boss(arena_result_boss)) {   /* how the last fight went */
        const char *who = arena_boss(arena_result_boss)->name;
        if (arena_result == ARENA_WON)
            snprintf(t, sizeof t, "Won: %s in %d:%02d", who, arena_result_secs / 60, arena_result_secs % 60);
        else snprintf(t, sizeof t, "Defeated by %s", who);
        m_text(pad + 2.0f, 16.6f, 4.3f, t,
               arena_result == ARENA_WON ? 0xA8F0B4 : 0xF4A0A0, 0);
    }
    float top = 30.0f, row = 15.0f, lx0 = pad, lx1 = 126.0f, bottom = top + row * ARENA_ROWS - 2.0f;
    if (arena_scroll > n - ARENA_ROWS) arena_scroll = n > ARENA_ROWS ? n - ARENA_ROWS : 0;
    if (arena_scroll < 0) arena_scroll = 0;
    for (int r = 0; r < ARENA_ROWS && arena_scroll + r < n; r++) {
        int i = arena_scroll + r, sel = i == menu_sel;
        float a = top + row * (float)r, b = a + row - 2.0f, mid = (a + b) / 2.0f;
        if (sel) m_box(lx0, a, lx1, b, 6.5f, C_GOLD, C_GOLD_LOW, 255);
        snprintf(t, sizeof t, "%d", i + 1);
        m_text(lx0 + 13.0f, mid + 1.5f, 3.8f, t, sel ? C_INK_SOFT : C_DIM, 1);
        const char *name = arena_boss(i)->name;
        float sz = 4.6f;
        while (sz > 3.4f && m_width(name, sz) > lx1 - lx0 - 30.0f) sz -= 0.2f;
        m_text(lx0 + 17.0f, mid + 1.7f, sz, name, sel ? C_INK : C_TEXT, 0);
        if (arena_best(i) > 0) {                     /* beaten: a mark */
            uint32_t c = sel ? 0x2E7A3C : 0x7CDC8E;
            m_box(lx1 - 9.5f, mid - 2.0f, lx1 - 5.5f, mid + 2.0f, 2.0f, c, c, 255);
        }
        m_hit(lx0, a, lx1, b, HIT_ROW, i);
    }
    if (arena_scroll > 0) {                          /* more above, more below: arrows (for touch, too) */
        m_arrow(lx1 + 6.0f, top + 5.0f, 3.2f, 1, C_SOFT);
        m_hit(lx1 + 1.0f, top, lx1 + 11.0f, top + 14.0f, HIT_JUP, 0);
    }
    if (arena_scroll + ARENA_ROWS < n) {
        m_arrow(lx1 + 6.0f, bottom - 5.0f, 3.2f, 0, C_SOFT);
        m_hit(lx1 + 1.0f, bottom - 14.0f, lx1 + 11.0f, bottom, HIT_JDOWN, 0);
    }

    const ArenaBoss *b = arena_boss(menu_sel);
    float x0 = lx1 + 14.0f, x1 = W - pad;
    m_box(x0, top, x1, bottom, 7.0f, 0x243470, 0x1A2658, 255);
    if (!b) { m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0); return; }
    float sz = 6.0f;
    while (sz > 4.2f && m_width(b->name, sz) > x1 - x0 - 16.0f) sz -= 0.2f;
    m_text(x0 + 8.0f, top + 12.0f, sz, b->name, C_GOLD, 0);
    snprintf(t, sizeof t, "Boss %d of %d%s%s", menu_sel + 1, n, dot, arena_music(menu_sel));
    m_text(x0 + 8.0f, top + 20.5f, 3.6f, t, C_SOFT, 0);
    int best = arena_best(menu_sel);
    if (best > 0) {
        snprintf(t, sizeof t, "Best %d:%02d", best / 60, best % 60);
        m_text(x1 - 8.0f, top + 20.5f, 3.6f, t, 0xA8F0B4, 1);
    }
    {   /* the boss as its battle shows it, idling (arenapic.h) */
        float bx0 = x0 + 8.0f, bx1 = x1 - 8.0f, by0 = top + 24.5f, bh = 64.0f;
        const ArenaPic *pic = menu_sel < ARENA_MAX && arena_pic_state[menu_sel] > 0 ? &arena_pics[menu_sel] : NULL;
        if (pic && m_ttf) {
            float pw = fminf(bx1 - bx0, bh * (float)pic->w / (float)pic->h), ph = pw * (float)pic->h / (float)pic->w;
            float pxo = (bx0 + bx1 - pw) / 2.0f;
            draw_arena_pic(pic, pxo, by0, pw, ph);
            m_frame(pxo, by0, pxo + pw, by0 + ph, 1.0f, C_RULE, 110);
        } else {
            m_box(bx0, by0, bx1, by0 + bh, 3.0f, 0x0C1440, 0x0C1440, 255);
            m_wrap(bx0 + 6.0f, by0 + bh / 2.0f - 2.0f, bx1 - bx0 - 12.0f, 6.0f, 2, 3.5f,
                   in_launcher ? "Its picture is gathered from your ROM when you start your first fight here."
                               : "No picture yet.", C_DIM, 2);
        }
    }
    float fw = 18.0f, px = x0 + 8.0f, fy = top + 93.0f;
    for (int k = 0; k < b->n; k++) {
        int id = b->party[k].id;
        const UiImage *im = arena_faces && m_ttf ? ui_portrait(id) : NULL;
        m_box(px, fy, px + fw, fy + fw, 1.5f, 0x0C1440, 0x0C1440, 255);
        if (im) ui_image(&m_cv, im, px * m_S, fy * m_S, fw * m_S, 0, 255);
        m_text(px + fw / 2.0f, fy + fw + 5.5f, 3.4f, UI_CHAR_NAMES[id], C_TEXT, 2);
        snprintf(t, sizeof t, "LV %d", b->party[k].level);
        m_text(px + fw / 2.0f, fy + fw + 10.5f, 3.2f, t, C_VALUE, 2);
        px += fw + 7.0f;
    }
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* a macro turn's command, in words */
static void prep_cmd_text(const uint8_t *e, char *out, size_t n) {
    switch (e[1]) {
    case 1: snprintf(out, n, "Attack"); break;
    case 2: snprintf(out, n, "Tech: %s", ui_tech_name(e[2])); break;
    case 3: snprintf(out, n, "Skill: %s", ui_skill_name(e[2])); break;
    case 4: snprintf(out, n, "Item: %s", ui_item_name(e[2])); break;
    case 5: snprintf(out, n, "Defend"); break;
    default: snprintf(out, n, "-"); break;
    }
}

/* Prepare: the boss's macros A-H for this fight -- each turn who acts and what they do, in order */
static void draw_arena_prep(float W, float H, const char *hint) {
    const float pad = 10.0f;
    const ArenaBoss *ab = prep_src();
    char t[256];
    if (!ab) return;
    float sz = 6.0f;
    if (prep_boss != PREP_GAME) {                    /* (Macro templates: the rail says it) */
        snprintf(t, sizeof t, "%s", ab->name);
        while (sz > 4.4f && m_width(t, sz) > W - 120.0f) sz -= 0.2f;
        m_text(pad + 2.0f, 17.0f, sz, t, C_GOLD, 0);
        m_text(pad + 4.0f + m_width(t, sz) + 4.0f, 16.6f, 4.3f, "Macros", C_SOFT, 0);
    }
    /* the macro bar */
    float bx = pad, by0 = 30.0f, by1 = 42.0f, tw = 15.0f;
    for (int s = 0; s < 8; s++) {
        float x0 = bx + (tw + 3.0f) * (float)s, x1 = x0 + tw;
        int on = s == prep_slot, cur = on && prep_row == -1, empty = macro_empty(prep_m, s);
        if (cur) m_box(x0, by0, x1, by1, 4.5f, C_GOLD, C_GOLD_LOW, 255);
        else if (on) m_box(x0, by0, x1, by1, 4.5f, 0x3A4C8E, 0x2A3870, 255);
        else m_box(x0, by0, x1, by1, 4.5f, 0x1E2A5C, 0x18214A, 255);
        char L2[2] = {(char)('A' + s), 0};
        m_text((x0 + x1) / 2.0f, by0 + 8.6f, 4.8f, L2, cur ? C_INK : empty ? C_DIM : C_TEXT, 2);
        if (!empty) m_box((x0 + x1) / 2.0f - 1.2f, by1 + 1.2f, (x0 + x1) / 2.0f + 1.2f, by1 + 3.6f, 1.2f, 0x7CDC8E, 0x7CDC8E, 255);
        m_hit(x0, by0, x1, by1, HIT_ROW, 100 + s);
    }
    if (prep_boss == PREP_GAME) snprintf(t, sizeof t, "%c: %s", 'A' + prep_slot, TR(mt_holds(prep_m, mt_now_plans, prep_slot)));
    else snprintf(t, sizeof t, "%c-Macro%s", 'A' + prep_slot, macro_empty(prep_m, prep_slot) ? ": empty" : "");
    m_text(bx + (tw + 3.0f) * 8.0f + 6.0f, by0 + 8.4f, 4.2f, t, C_SOFT, 0);
    /* the turns */
    const uint8_t *m = prep_m + prep_slot * 20;
    int empty = macro_empty(prep_m, prep_slot);
    float ry = 48.0f, rh = 15.0f, cx0 = 120.0f, cx1 = W - pad;
    for (int r = 0; r < ab->n; r++) {
        float a = ry + rh * (float)r, b2 = a + rh - 2.0f, mid = (a + b2) / 2.0f;
        int sel = r == prep_row, grab = r == prep_grab;
        const uint8_t *e = m + 4 * r;
        int id = empty ? ab->party[r].id : e[0];
        if (grab) m_box(pad, a, W - pad, b2, 6.0f, 0x3A4C8E, 0x2A3870, 255);
        else if (sel) m_box(pad, a, W - pad, b2, 6.0f, C_GOLD, C_GOLD_LOW, 255);
        if (grab) m_frame(pad, a, W - pad, b2, 6.0f, C_GOLD, 220);
        snprintf(t, sizeof t, "%d", r + 1);
        m_text(pad + 9.0f, mid + 1.6f, 4.0f, t, sel && !grab ? C_INK_SOFT : C_DIM, 1);
        const UiImage *im = arena_faces && m_ttf && id < 11 ? ui_portrait(id) : NULL;
        float fs = 11.0f;
        m_box(pad + 13.0f, mid - fs / 2.0f, pad + 13.0f + fs, mid + fs / 2.0f, 1.2f, 0x0C1440, 0x0C1440, 255);
        if (im) ui_image(&m_cv, im, (pad + 13.0f) * m_S, (mid - fs / 2.0f) * m_S, fs * m_S, 0, 255);
        m_text(pad + 28.0f, mid + 1.8f, 4.6f, id < 11 ? UI_CHAR_NAMES[id] : "?", sel && !grab ? C_INK : C_TEXT, 0);
        char cost[24] = "";
        if (empty) snprintf(t, sizeof t, "-");
        else { prep_cmd_text(e, t, sizeof t); prep_cost(ab, party_index(ab, e[0]), e[1], e[2], cost, sizeof cost); }
        uint32_t ink = sel && !grab ? C_INK : C_VALUE;
        m_arrow(cx0 + 4.0f, mid, 3.0f, 3, sel && !grab ? C_INK_SOFT : C_DIM);
        m_arrow(cx1 - 6.0f, mid, 3.0f, 2, sel && !grab ? C_INK_SOFT : C_DIM);
        float csz = 4.4f;
        while (csz > 3.4f && m_width(t, csz) > cx1 - cx0 - 60.0f) csz -= 0.2f;
        m_text((cx0 + cx1) / 2.0f - 8.0f, mid + 1.6f, csz, t, ink, 2);
        if (cost[0]) m_text(cx1 - 12.0f, mid + 1.5f, 3.6f, cost, sel && !grab ? C_INK_SOFT : C_SOFT, 1);
        m_hit(pad, a, cx1, b2, HIT_ROW, 200 + r);    /* a click: the list of what they can do */
    }
    /* the buttons */
    const char *BTN[4] = {prep_boss == PREP_WAVE || prep_boss == PREP_GAME ? "Done" : "Fight",
                          prep_boss == PREP_GAME ? "Saved sets" : "Templates", "Copy", "Clear macro"};
    float y0 = ry + rh * 5.0f + 4.0f, y1 = y0 + 14.0f, x = pad;
    for (int k = 0; k < 4; k++) {
        float w = m_width(BTN[k], 4.8f) + 22.0f;
        int on = prep_row == ab->n && prep_btn == k;
        if (on) m_box(x, y0, x + w, y1, 7.0f, C_GOLD, C_GOLD_LOW, 255);
        else m_box(x, y0, x + w, y1, 7.0f, k == 0 ? 0x3A5CA8 : 0x26346A, k == 0 ? 0x2A4486 : 0x18214A, 255);
        m_text(x + w / 2.0f, y0 + 9.4f, 4.8f, BTN[k], on ? C_INK : C_TEXT, 2);
        m_hit(x, y0, x + w, y1, HIT_ROW, 400 + k);
        x += w + 5.0f;
    }
    char what[320] = "";
    if (prep_row >= 0 && prep_row < ab->n && !empty) {   /* the turn under the cursor: what it does */
        const uint8_t *e = m + 4 * prep_row;
        char nm[64], d[220];
        prep_cmd_text(e, nm, sizeof nm);
        prep_describe(e[1], e[2], d, sizeof d);
        snprintf(what, sizeof what, "%s: %s", nm, d);
    }
    int noted = prep_note[0] && SDL_GetTicks() < prep_note_until;
    const char *note = noted ? prep_note
        : prep_copy >= 0 ? "Copy: choose the letter to copy to"
        : what[0] ? what
        : prep_boss == PREP_GAME ? "What you change here is changed in the game right away."
        : prep_boss == PREP_WAVE ? "These macros are locked for the whole run once it starts."
        : "Kept for a rematch when you fight; macros set in battle are kept too.";
    float nsz = 3.8f;
    while (nsz > 3.0f && m_width(note, nsz) > W - 2.0f * pad - 4.0f) nsz -= 0.1f;
    m_text(pad + 2.0f, y1 + 11.0f, nsz, note, noted ? 0xA8F0B4 : prep_copy >= 0 ? C_GOLD : what[0] ? C_VALUE : C_DIM, 0);
    if (prep_pick >= 0 && prep_pick < ab->n) {       /* the pick list, over the turns */
        int k = party_index(ab, m[4 * prep_pick]);
        float lx0 = 112.0f, lx1 = W - pad, ly0 = 28.0f, rowh = 11.0f, ly1 = ly0 + 12.0f + rowh * PICK_ROWS + 16.0f;
        m_box(lx0 - 2.0f, ly0 - 2.0f, lx1 + 2.0f, ly1 + 2.0f, 7.0f, 0x05081C, 0x05081C, 150);
        m_box(lx0, ly0, lx1, ly1, 6.0f, 0x2A3A7C, 0x1C285C, 255);
        m_frame(lx0, ly0, lx1, ly1, 6.0f, C_GOLD, 200);
        snprintf(t, sizeof t, "%s's turn %d", k >= 0 ? UI_CHAR_NAMES[ab->party[k].id] : "?", prep_pick + 1);
        m_text(lx0 + 7.0f, ly0 + 8.0f, 4.2f, t, C_GOLD, 0);
        snprintf(t, sizeof t, "%d of %d", prep_pick_sel + 1, prep_pick_n);
        m_text(lx1 - 7.0f, ly0 + 8.0f, 3.4f, t, C_DIM, 1);
        for (int r = 0; r < PICK_ROWS && prep_pick_top + r < prep_pick_n; r++) {
            int q = prep_pick_top + r, v = prep_pick_opt[q], on = q == prep_pick_sel;
            float a = ly0 + 12.0f + rowh * (float)r, b2 = a + rowh - 1.0f, mid = (a + b2) / 2.0f;
            if (on) m_box(lx0 + 3.0f, a, lx1 - 3.0f, b2, 4.5f, C_GOLD, C_GOLD_LOW, 255);
            char nm[64] = "", cost[24] = "";
            if (v == PICK_MOVE) snprintf(nm, sizeof nm, "Move this turn up or down");
            else {
                uint8_t e2[4] = {0, (uint8_t)(v >> 8), (uint8_t)(v & 0xFF), 0};
                prep_cmd_text(e2, nm, sizeof nm);
                prep_cost(ab, k, v >> 8, v & 0xFF, cost, sizeof cost);
            }
            m_text(lx0 + 9.0f, mid + 1.5f, 4.0f, nm, on ? C_INK : v == PICK_MOVE ? C_SOFT : C_TEXT, 0);
            if (cost[0]) m_text(lx1 - 9.0f, mid + 1.5f, 3.6f, cost, on ? C_INK_SOFT : C_SOFT, 1);
            m_hit(lx0 + 3.0f, a, lx1 - 3.0f, b2, HIT_ROW, 600 + q);
        }
        float mx = (lx0 + lx1) / 2.0f;                 /* more above, more below: arrows on the centre line */
        if (prep_pick_top > 0) { m_arrow(mx, ly0 + 7.0f, 2.6f, 1, C_SOFT); m_hit(mx - 8.0f, ly0, mx + 8.0f, ly0 + 12.0f, HIT_ROW, 700); }
        if (prep_pick_top + PICK_ROWS < prep_pick_n) {
            m_arrow(mx, ly1 - 12.5f, 2.6f, 0, C_SOFT);
            m_hit(mx - 8.0f, ly1 - 16.0f, mx + 8.0f, ly1 - 9.0f, HIT_ROW, 701);
        }
        int v = prep_pick_opt[prep_pick_sel];
        if (v == PICK_MOVE) snprintf(t, sizeof t, "Then Up / Down moves it through the order");
        else prep_describe(v >> 8, v & 0xFF, t, sizeof t);
        float dsz = 3.6f;
        while (dsz > 2.8f && m_width(t, dsz) > lx1 - lx0 - 14.0f) dsz -= 0.1f;
        m_text(lx0 + 7.0f, ly1 - 5.0f, dsz, t, C_VALUE, 0);
    }
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* the templates: eight sets of macros kept for any fight, each with Load and Save */
static void draw_arena_tpl(float W, float H, const char *hint) {
    const float pad = 10.0f;
    char t[160];
    if (prep_boss != PREP_GAME) m_text(pad + 2.0f, 17.0f, 6.0f, "Macro templates", C_GOLD, 0);
    float ry = 30.0f, rh = 16.0f;
    for (int k = 0; k < TEMPLATES; k++) {
        float a = ry + rh * (float)k, b2 = a + rh - 2.0f, mid = (a + b2) / 2.0f;
        int sel = k == menu_sel;
        if (sel) m_box(pad, a, W - pad, b2, 6.0f, 0x3A4C8E, 0x2A3870, 255);
        snprintf(t, sizeof t, "%d", k + 1);
        m_text(pad + 9.0f, mid + 1.6f, 4.2f, t, C_DIM, 1);
        if (!tpl_set[k]) snprintf(t, sizeof t, "Empty");
        else {                                       /* which macros it has, and whose */
            int o = 0, seen[11] = {0};
            for (int s = 0; s < 8; s++) if (!macro_empty(tpl_macros[k], s)) o += snprintf(t + o, sizeof t - (size_t)o, "%c", 'A' + s);
            o += snprintf(t + o, sizeof t - (size_t)o, "   ");
            for (int s = 0; s < 8; s++)
                for (int j = 0; j < 5; j++) {
                    int id = tpl_macros[k][s * 20 + 4 * j];
                    if (tpl_macros[k][s * 20 + 4 * j + 1] && id < 11 && !seen[id] && o < (int)sizeof t - 12) {
                        seen[id] = 1;
                        o += snprintf(t + o, sizeof t - (size_t)o, "%s ", UI_CHAR_NAMES[id]);
                    }
                }
        }
        float tsz = 4.4f;
        while (tsz > 3.4f && m_width(t, tsz) > W - 2 * pad - 90.0f) tsz -= 0.2f;
        m_text(pad + 16.0f, mid + 1.6f, tsz, t, tpl_set[k] ? C_TEXT : C_DIM, 0);
        static const char *const B2[2] = {"Load", "Save"};
        float x1 = W - pad - 3.0f;
        for (int q = 1; q >= 0; q--) {
            float w = m_width(B2[q], 4.2f) + 14.0f, x0 = x1 - w;
            int on = sel && tpl_btn == q, can = q == 1 || tpl_set[k];
            if (on) m_box(x0, a + 1.5f, x1, b2 - 1.5f, 5.0f, C_GOLD, C_GOLD_LOW, 255);
            else m_box(x0, a + 1.5f, x1, b2 - 1.5f, 5.0f, 0x26346A, 0x18214A, 255);
            m_text((x0 + x1) / 2.0f, mid + 1.6f, 4.2f, B2[q], on ? C_INK : can ? C_TEXT : C_DIM, 2);
            m_hit(x0, a, x1, b2, HIT_ROW, 500 + k * 2 + q);
            x1 = x0 - 4.0f;
        }
    }
    if (prep_boss == PREP_GAME)                      /* (as wide as they come: two lines beside the rail) */
        m_text(pad + 2.0f, H - 22.0f, 3.5f, "The Boss Arena and Wave Mode have these too. What someone can't do now becomes an Attack.", C_SOFT, 0);
    else m_text(pad + 2.0f, H - 15.0f, 3.5f, "A template fits any fight: each turn is matched by character, and what one can't do there becomes an attack.", C_SOFT, 0);
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}


/* Macro templates' first page: the ready-made macros down the left; beside them who does what in the highlighted one,
 * and the letters it can go to */
static void draw_macro_ready(float W, float H, const char *hint) {
    const float pad = 10.0f, lx1 = 118.0f, rx0 = 128.0f, rx1 = W - pad, rh = 11.4f;
    char t[160];
    (void)hint;
    (void)H;
    if (menu_sel >= mt_n) menu_sel = mt_n - 1;
    if (menu_sel < 0) menu_sel = 0;
    int v = mt_list[menu_sel];
    /* the list */
    for (int i = 0; i < MT_ROWS && mt_top + i < mt_n; i++) {
        int q = mt_top + i, row = mt_list[q], on = q == menu_sel;
        float a = RAIL_TOP + rh * (float)i, b = a + rh - 1.4f, mid = (a + b) / 2.0f;
        if (on && !mt_pick) m_box(pad, a, lx1, b, 5.0f, C_GOLD, C_GOLD_LOW, 255);
        else if (on) { m_box(pad, a, lx1, b, 5.0f, 0x3A4C8E, 0x2A3870, 255); m_frame(pad, a, lx1, b, 5.0f, C_GOLD, 200); }
        else if (row >= MP_END) m_box(pad, a, lx1, b, 5.0f, 0x2C4486, 0x20346C, 255);   /* (all eight at once: apart) */
        if (row < MP_END && row >= MP_COMBO && i > 0 && mt_list[q - 1] < MP_COMBO)
            m_box(pad + 5.0f, a - 0.9f, lx1 - 5.0f, a - 0.5f, 0, C_RULE, C_RULE, 90);   /* the combinations, from here */
        uint32_t ink = on && !mt_pick ? C_INK : C_TEXT;
        m_text(pad + 7.0f, mid + 2.0f, 4.1f, mt_row_name(row), ink, 0);
        if (row < MP_END) {                          /* the letters that hold it now */
            int o = 0;
            for (int s = 0; s < MACROS_N; s++) if (mt_now_plans[s] == row && o < 8) t[o++] = (char)('A' + s);
            t[o] = 0;
            if (o) m_text(lx1 - 6.0f, mid + 1.9f, 3.6f, t, on && !mt_pick ? C_INK_SOFT : C_GOLD, 1);
        }
        m_hit(pad, a, lx1, b, mt_pick ? HIT_PAGE : HIT_ROW, mt_pick ? 300 + q : q);
    }
    if (mt_top > 0) {
        m_arrow(lx1 + 4.6f, RAIL_TOP + 4.0f, 3.0f, 1, C_SOFT);
        m_hit(lx1, RAIL_TOP - 2.0f, lx1 + 9.0f, RAIL_TOP + 14.0f, HIT_JUP, 0);
    }
    if (mt_top + MT_ROWS < mt_n) {
        float ly1 = RAIL_TOP + rh * MT_ROWS;
        m_arrow(lx1 + 4.6f, ly1 - 5.0f, 3.0f, 0, C_SOFT);
        m_hit(lx1, ly1 - 14.0f, lx1 + 9.0f, ly1 + 2.0f, HIT_JDOWN, 0);
    }
    /* under it: the combinations are the player's to discover (macros.h). How many they have; none yet: how they come here */
    float cy = RAIL_TOP + rh * (float)(mt_n < MT_ROWS ? mt_n : MT_ROWS) + 5.8f;
    int got = macros_found_count(), here = 0;
    for (int i = 0; i < mt_nplans; i++) here += mt_plan[i] >= MP_COMBO;
    if (!got) m_wrap(pad + 7.0f, cy, lx1 - pad - 12.0f, 4.8f, 2, 3.4f, "Combinations are listed here once they have come off in a battle.", C_HINT, 0);
    else {
        if (here == got) snprintf(t, sizeof t, "Combinations found: %d of 14", got);
        else snprintf(t, sizeof t, "Combinations found: %d of 14, %d for this party", got, here);
        m_text(pad + 7.0f, cy, 3.4f, t, C_HINT, 0);
    }
    /* what it is */
    const char *about = v == MT_FILL ? "A set for whoever is in the party now, all at once."
                      : v == MT_BACK ? "The macros as they were before you changed them here."
                      : v >= MP_COMBO && mt_turns[v][1] == 5   /* (someone guards in front of it) */
                      ? "A combination: it comes off when no enemy acts between them. Whoever goes first guards, so an enemy is left for it."
                      : macros_about(v);
    float sz = 5.0f;
    while (sz > 3.6f && m_head_width(mt_row_name(v), sz) > rx1 - rx0 - 4.0f) sz -= 0.2f;
    m_head(rx0, RAIL_TOP + 6.0f, sz, mt_row_name(v), C_GOLD, HEAD_TRAIL, 0);
    m_wrap(rx0, RAIL_TOP + 14.0f, rx1 - rx0, 5.2f, 2, 3.5f, about, C_VALUE, 0);
    int noted = prep_note[0] && SDL_GetTicks() < prep_note_until;
    if (v >= MP_END) {                               /* all eight: what each letter gets, and what it has */
        const uint8_t *set = v == MT_FILL ? mt_set : mt_old, *plans = v == MT_FILL ? mt_set_plans : mt_old_plans;
        m_text(rx1, 52.0f, 3.2f, v == MT_FILL ? "What it holds now" : "Now", C_DIM, 1);
        for (int s = 0; s < MACROS_N; s++) {
            float base = 62.0f + 11.6f * (float)s;
            int stays = v == MT_FILL && !plans[s];
            m_box(rx0, base - 6.6f, rx0 + 10.0f, base + 2.8f, 3.0f, stays ? 0x1E2A5C : 0x3A4C8E, stays ? 0x18214A : 0x2A3870, 255);
            snprintf(t, sizeof t, "%c", 'A' + s);
            m_text(rx0 + 5.0f, base, 4.2f, t, stays ? C_DIM : C_TEXT, 2);
            m_text(rx0 + 15.0f, base, 4.1f, stays ? "Stays as it is" : mt_holds(set, plans, s), stays ? C_DIM : C_TEXT, 0);
            int same = !memcmp(set + s * MACRO_LEN, mt_now + s * MACRO_LEN, MACRO_LEN);
            if (!stays) m_text(rx1, base, 3.4f, same ? "in already" : mt_holds(mt_now, mt_now_plans, s), same ? 0x7CDC8E : C_DIM, 1);
        }
        if (noted) m_text(rx0, 160.0f, 3.8f, prep_note, 0xA8F0B4, 0);
        return;
    }
    const uint8_t *turns = mt_turns[v];
    float ry = 51.5f, th = 13.2f;
    for (int r = 0; r < 5 && turns[4 * r + 1]; r++) {
        const uint8_t *e = turns + 4 * r;
        float a = ry + th * (float)r, mid = a + th / 2.0f, fs = 11.0f;
        int id = e[0], in = mt_who[v] >> id & 1;
        if (in) m_box(rx0 - 2.0f, a + 0.4f, rx1, a + th - 0.4f, 3.0f, 0x2C4486, 0x20346C, 255);   /* one of the combination */
        snprintf(t, sizeof t, "%d", r + 1);
        m_text(rx0 + 5.0f, mid + 1.5f, 3.6f, t, C_DIM, 1);
        const UiImage *im = arena_faces && m_ttf && id < 11 ? ui_portrait(id) : NULL;
        m_box(rx0 + 8.0f, mid - fs / 2.0f, rx0 + 8.0f + fs, mid + fs / 2.0f, 1.2f, 0x0C1440, 0x0C1440, 255);
        if (im) ui_image(&m_cv, im, (rx0 + 8.0f) * m_S, (mid - fs / 2.0f) * m_S, fs * m_S, 0, 255);
        m_text(rx0 + 23.0f, mid + 1.6f, 4.2f, id < 11 ? UI_CHAR_NAMES[id] : "?", C_TEXT, 0);
        char cost[24];
        prep_cmd_text(e, t, sizeof t);
        prep_cost(&game_src, party_index(&game_src, id), e[1], e[2], cost, sizeof cost);
        float csz = 4.1f, room = rx1 - rx0 - 60.0f - (cost[0] ? m_width(cost, 3.4f) + 4.0f : 0.0f);
        while (csz > 2.6f && m_width(t, csz) > room) csz -= 0.1f;
        m_text(rx0 + 56.0f, mid + 1.6f, csz, t, in ? C_GOLD : C_VALUE, 0);
        if (cost[0]) m_text(rx1 - 4.0f, mid + 1.5f, 3.4f, cost, C_SOFT, 1);
    }
    /* how long the TP lasts; how surely a combination comes off */
    int now = mt_rounds[v][0], full = mt_rounds[v][1];
    if (now >= 99) snprintf(t, sizeof t, "Costs nothing: as often as you like");
    else if (now <= 0) snprintf(t, sizeof t, "Not enough left for it now. Rested: %d round%s", full, full == 1 ? "" : "s");
    else if (now == full) snprintf(t, sizeof t, "Enough for %d round%s", now, now == 1 ? "" : "s");
    else snprintf(t, sizeof t, "Enough for %d round%s now, %d when rested", now, now == 1 ? "" : "s", full);
    m_text(rx0, 124.5f, 3.6f, t, now <= 0 ? 0xF29AA8 : C_SOFT, 0);
    if (mt_odds[v] >= 0) {
        snprintf(t, sizeof t, "Their turns line up about %d times in 100", mt_odds[v]);
        m_text(rx0, 131.0f, 3.6f, t, C_SOFT, 0);
    }
    /* the letters */
    const float by0 = 146.0f, by1 = 158.0f, tw = 15.4f, gap = (rx1 - rx0 - 8.0f * 15.4f) / 7.0f;
    if (noted) m_text(rx0, 141.5f, 3.8f, prep_note, 0xA8F0B4, 0);
    else {
        snprintf(t, sizeof t, mt_pick ? "Which letter? %c now: %s" : "%c now: %s", 'A' + mt_letter, TR(mt_holds(mt_now, mt_now_plans, mt_letter)));
        m_text(rx0, 141.5f, 3.8f, t, mt_pick ? C_GOLD : C_SOFT, 0);
    }
    for (int s = 0; s < MACROS_N; s++) {
        float x0 = rx0 + (tw + gap) * (float)s, x1 = x0 + tw;
        int on = s == mt_letter, empty = macro_empty(mt_now, s);
        if (on && mt_pick) m_box(x0, by0, x1, by1, 4.5f, C_GOLD, C_GOLD_LOW, 255);
        else if (on || mt_pick) m_box(x0, by0, x1, by1, 4.5f, 0x3A4C8E, 0x2A3870, 255);
        else m_box(x0, by0, x1, by1, 4.5f, 0x1E2A5C, 0x18214A, 255);
        snprintf(t, sizeof t, "%c", 'A' + s);
        m_text((x0 + x1) / 2.0f, by0 + 8.4f, 4.8f, t, on && mt_pick ? C_INK : empty && !mt_pick ? C_DIM : C_TEXT, 2);
        if (!empty) m_box((x0 + x1) / 2.0f - 1.2f, by1 + 1.2f, (x0 + x1) / 2.0f + 1.2f, by1 + 3.6f, 1.2f, 0x7CDC8E, 0x7CDC8E, 255);
        m_hit(x0, by0 - 2.0f, x1, by1 + 4.0f, HIT_PAGE, 100 + s);
    }
}


/* ------------------------------------------------------------------ Wave Mode's screens */
/* the run's kit, in words: "Monomate x6, Dimate x2, ..." */
static void wave_kit_text(const WaveRun *w, char *out, size_t n) {
    int o = 0, done[256] = {0};
    out[0] = 0;
    for (int j = 0; j < 40 && o < (int)n - 24; j++) {
        int it = w->items[j], c = 0;
        if (!it || done[it]) continue;
        done[it] = 1;
        for (int q = 0; q < 40; q++) c += w->items[q] == it;
        o += snprintf(out + o, n - (size_t)o, "%s%s x%d", o ? ", " : "", ui_item_name(it), c);
    }
}
static const char *wave_dot(void) { return m_ttf ? "   \xC2\xB7   " : "  -  "; }

static void draw_wave(float W, float H, const char *hint) {
    const float pad = 10.0f;
    char t[200];
    int n = wave_count();
    float top = 30.0f, row = 15.0f, lx0 = pad, lx1 = 126.0f, bottom = top + row * ARENA_ROWS - 2.0f;
    for (int i = 0; i < n; i++) {
        const WaveRun *w = wave_run(i);
        int sel = i == menu_sel;
        float a = top + row * (float)i, b = a + row - 2.0f, mid = (a + b) / 2.0f;
        if (sel) m_box(lx0, a, lx1, b, 6.5f, C_GOLD, C_GOLD_LOW, 255);
        m_text(lx0 + 6.0f, mid + 1.7f, 4.6f, w->name, sel ? C_INK : C_TEXT, 0);
        snprintf(t, sizeof t, "LV %d", w->level);
        m_text(lx1 - 13.0f, mid + 1.5f, 3.6f, t, sel ? C_INK_SOFT : C_DIM, 1);
        if (i < WAVE_RUNS_MAX && wave_best[i]) {     /* cleared: a mark */
            uint32_t c = sel ? 0x2E7A3C : 0x7CDC8E;
            m_box(lx1 - 9.5f, mid - 2.0f, lx1 - 5.5f, mid + 2.0f, 2.0f, c, c, 255);
        }
        m_hit(lx0, a, lx1, b, HIT_ROW, i);
    }
    m_wrap(lx0 + 4.0f, top + row * (float)n + 9.0f, lx1 - lx0 - 8.0f, 5.6f, 6, 3.4f,
           "Five battles in a row. The party and its macros stay the same for all five; after each win the "
           "party gets some HP and TP back, and anyone who fell gets up. The clock runs only in battle.", C_DIM, 0);
    const WaveRun *w = wave_run(menu_sel);
    float x0 = lx1 + 14.0f, x1 = W - pad;
    m_box(x0, top, x1, bottom, 7.0f, 0x243470, 0x1A2658, 255);
    if (!w) { m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0); return; }
    m_text(x0 + 8.0f, top + 12.0f, 6.0f, w->name, C_GOLD, 0);
    snprintf(t, sizeof t, "Level %d%s%d battles%s%d to pick from", w->level, wave_dot(), WAVE_NODES, wave_dot(), w->nroster);
    m_text(x0 + 8.0f, top + 20.5f, 3.6f, t, C_SOFT, 0);
    float y = top + 31.0f;
    for (int k = 0; k < WAVE_NODES; k++) {
        const WaveNode *nd = &w->node[k];
        snprintf(t, sizeof t, "%d", k + 1);
        m_text(x0 + 13.0f, y, 4.0f, t, C_GOLD, 1);
        m_text(x0 + 17.0f, y, 4.0f, nd->place, C_TEXT, 0);
        m_text(x0 + 17.0f, y + 5.6f, 3.4f, nd->enemies, C_VALUE, 0);
        y += 13.4f;
    }
    wave_kit_text(w, t, sizeof t);
    float ksz = 3.4f;
    char kit[220];
    snprintf(kit, sizeof kit, "Items: %s", t);
    while (ksz > 2.8f && m_width(kit, ksz) > x1 - x0 - 16.0f) ksz -= 0.1f;
    m_text(x0 + 8.0f, y + 1.5f, ksz, kit, C_SOFT, 0);
    if (menu_sel < WAVE_RUNS_MAX && wave_best[menu_sel]) {
        char tm[32];
        wave_time_text(wave_best[menu_sel], tm, sizeof tm);
        int o = snprintf(t, sizeof t, "Best %s%s", tm, wave_dot());
        for (int k = 0; k < wave_best_n[menu_sel]; k++)
            o += snprintf(t + o, sizeof t - (size_t)o, "%s%s", k ? " " : "", wave_best_ids[menu_sel][k] < 11 ? UI_CHAR_NAMES[wave_best_ids[menu_sel][k]] : "?");
        float bsz = 3.6f;
        while (bsz > 2.8f && m_width(t, bsz) > x1 - x0 - 16.0f) bsz -= 0.1f;
        m_text(x0 + 8.0f, bottom - 6.0f, bsz, t, 0xA8F0B4, 0);
    } else m_text(x0 + 8.0f, bottom - 6.0f, 3.6f, "Not cleared yet", C_DIM, 0);
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* a run's party: the roster in two rows of five (a number on each one picked: their place in the
 * order), then Macros and Start */
static void draw_wave_setup(float W, float H, const char *hint) {
    const float pad = 10.0f;
    const WaveRun *w = wave_run(wave_sel_run);
    char t[220];
    if (!w) return;
    m_text(pad + 2.0f, 17.0f, 6.0f, w->name, C_GOLD, 0);
    m_text(pad + 6.0f + m_width(w->name, 6.0f), 16.6f, 4.3f, "Party", C_SOFT, 0);
    float cw = (W - 2.0f * pad) / 5.0f, ch = 40.0f, gy = 30.0f;
    for (int k = 0; k < w->nroster; k++) {
        const ArenaMember *m = &w->roster[k];
        float a = pad + cw * (float)(k % 5), b = gy + (ch + 3.0f) * (float)(k / 5);
        int sel = menu_sel == k, order = -1;
        for (int j = 0; j < wave_npicks; j++) if (wave_picks[j] == k) order = j;
        if (sel) m_box(a + 1.0f, b, a + cw - 1.0f, b + ch, 6.0f, C_GOLD, C_GOLD_LOW, 255);
        else if (order >= 0) m_box(a + 1.0f, b, a + cw - 1.0f, b + ch, 6.0f, 0x3A4C8E, 0x2A3870, 255);
        else m_box(a + 1.0f, b, a + cw - 1.0f, b + ch, 6.0f, 0x1E2A5C, 0x18214A, 255);
        float fs = 18.0f, fx = a + (cw - fs) / 2.0f, fy = b + 3.0f;
        const UiImage *im = arena_faces && m_ttf && m->id < 11 ? ui_portrait(m->id) : NULL;
        m_box(fx, fy, fx + fs, fy + fs, 1.5f, 0x0C1440, 0x0C1440, 255);
        if (im) ui_image(&m_cv, im, fx * m_S, fy * m_S, fs * m_S, 0, order >= 0 || sel ? 255 : 150);
        m_text(a + cw / 2.0f, fy + fs + 6.5f, 4.0f, m->id < 11 ? UI_CHAR_NAMES[m->id] : "?", sel ? C_INK : C_TEXT, 2);
        snprintf(t, sizeof t, "LV %d", m->level);
        m_text(a + cw / 2.0f, fy + fs + 12.0f, 3.2f, t, sel ? C_INK_SOFT : C_VALUE, 2);
        if (order >= 0) {                            /* its place in the order */
            float bx = a + cw - 10.0f, by = b + 3.0f;
            m_box(bx, by, bx + 7.0f, by + 7.0f, 3.5f, 0x7CDC8E, 0x4CAC5E, 255);
            snprintf(t, sizeof t, "%d", order + 1);
            m_text(bx + 3.5f, by + 5.4f, 3.6f, t, 0x0C2A14, 2);
        }
        m_hit(a, b, a + cw, b + ch, HIT_ROW, k);
    }
    float y = gy + (ch + 3.0f) * 2.0f + 6.0f;
    int o = snprintf(t, sizeof t, "Party: ");
    if (!wave_npicks) snprintf(t + o, sizeof t - (size_t)o, "none yet (up to five)");
    for (int j = 0; j < wave_npicks; j++)
        o += snprintf(t + o, sizeof t - (size_t)o, "%s%s", j ? ", " : "", UI_CHAR_NAMES[w->roster[wave_picks[j]].id]);
    m_text(pad + 2.0f, y, 4.2f, t, wave_npicks ? C_TEXT : C_DIM, 0);
    {
        char kit[200];
        wave_kit_text(w, kit, sizeof kit);
        snprintf(t, sizeof t, "Items: %s", kit);
        float ksz = 3.5f;
        while (ksz > 2.8f && m_width(t, ksz) > W - 2.0f * pad) ksz -= 0.1f;
        m_text(pad + 2.0f, y + 7.5f, ksz, t, C_SOFT, 0);
    }
    static const char *const BTN[2] = {"Macros", "Start run"};
    float by0 = y + 12.5f, by1 = by0 + 14.0f, x = pad;
    for (int k = 0; k < 2; k++) {
        float bw = m_width(BTN[k], 4.8f) + 22.0f;
        int on = menu_sel >= w->nroster && wave_setup_btn == k;
        if (on) m_box(x, by0, x + bw, by1, 7.0f, C_GOLD, C_GOLD_LOW, 255);
        else m_box(x, by0, x + bw, by1, 7.0f, k == 1 ? 0x3A5CA8 : 0x26346A, k == 1 ? 0x2A4486 : 0x18214A, 255);
        m_text(x + bw / 2.0f, by0 + 9.4f, 4.8f, BTN[k], on ? C_INK : C_TEXT, 2);
        m_hit(x, by0, x + bw, by1, HIT_ROW, 100 + k);
        x += bw + 5.0f;
    }
    {   /* the macros set: which, in a word */
        uint8_t m[ARENA_MACROS];
        macros_fit(&wave_prep_src, wave_m, m);
        int o2 = snprintf(t, sizeof t, "Macros ");
        int any = 0;
        for (int s2 = 0; s2 < 8; s2++) if (!macro_empty(m, s2)) { o2 += snprintf(t + o2, sizeof t - (size_t)o2, "%c", 'A' + s2); any = 1; }
        if (!any) snprintf(t, sizeof t, "No macros: A will be everyone attacking");
        else snprintf(t + o2, sizeof t - (size_t)o2, " set");
        m_text(x + 4.0f, by0 + 9.0f, 3.6f, t, C_SOFT, 0);
    }
    const char *note = prep_note[0] && SDL_GetTicks() < prep_note_until ? prep_note
        : "Once the run starts, the party and its macros can't be changed.";
    m_text(pad + 2.0f, by1 + 8.5f, 3.6f, note, prep_note[0] && SDL_GetTicks() < prep_note_until ? 0xF4D08A : C_DIM, 0);
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* how the run went: cleared (the time; the quickest yet?) or lost (where), the party with who never fell */
static void draw_wave_result(float W, float H, const char *hint) {
    const float pad = 10.0f;
    const WaveRun *w = wave_run(wave_result_run);
    char t[200], tm[32];
    if (!w) return;
    int won = wave_result == WAVE_CLEARED;
    m_text(pad + 2.0f, 17.0f, 6.4f, won ? "Run cleared" : "Run over", won ? 0xA8F0B4 : 0xF4A0A0, 0);
    m_text(pad + 6.0f + m_width(won ? "Run cleared" : "Run over", 6.4f), 16.6f, 4.3f, w->name, C_SOFT, 0);
    wave_time_text(wave_result_frames, tm, sizeof tm);
    m_text(W / 2.0f, 50.0f, 11.0f, tm, C_GOLD, 2);
    if (won) {
        if (wave_result_best) snprintf(t, sizeof t, "Time in battle%sa new best", wave_dot());
        else {
            char bt[32];
            wave_time_text(wave_best[wave_result_run], bt, sizeof bt);
            snprintf(t, sizeof t, "Time in battle%sbest %s", wave_dot(), bt);
        }
    } else {
        const WaveNode *nd = &w->node[wave_result_node < WAVE_NODES ? wave_result_node : WAVE_NODES - 1];
        snprintf(t, sizeof t, "Defeated in battle %d of %d, at %s", wave_result_node + 1, WAVE_NODES, nd->place);
    }
    m_text(W / 2.0f, 61.0f, 4.2f, t, won && wave_result_best ? 0xA8F0B4 : C_SOFT, 2);
    float fw = 24.0f, gap = 14.0f, tot = (float)wave_result_n * fw + (float)(wave_result_n - 1) * gap, px = (W - tot) / 2.0f, fy = 74.0f;
    int flawless = 0;
    for (int k = 0; k < wave_result_n; k++) {
        int id = wave_result_ids[k], fell = wave_result_fell >> k & 1;
        const UiImage *im = arena_faces && m_ttf && id < 11 ? ui_portrait(id) : NULL;
        m_box(px, fy, px + fw, fy + fw, 2.0f, 0x0C1440, 0x0C1440, 255);
        if (im) ui_image(&m_cv, im, px * m_S, fy * m_S, fw * m_S, 0, fell ? 140 : 255);
        if (!fell && won) m_frame(px - 1.0f, fy - 1.0f, px + fw + 1.0f, fy + fw + 1.0f, 2.5f, 0x7CDC8E, 255);
        m_text(px + fw / 2.0f, fy + fw + 6.5f, 4.0f, id < 11 ? UI_CHAR_NAMES[id] : "?", C_TEXT, 2);
        m_text(px + fw / 2.0f, fy + fw + 12.5f, 3.4f, fell ? "Fell" : won ? "Flawless" : "Standing",
               fell ? C_DIM : won ? 0xA8F0B4 : C_VALUE, 2);
        flawless += !fell;
        px += fw + gap;
    }
    if (won) {
        snprintf(t, sizeof t, flawless == wave_result_n ? "Nobody fell: a flawless run" :
                 flawless ? "Flawless: those who never fell in the run" : "Everyone fell at least once");
        m_text(W / 2.0f, fy + fw + 24.0f, 3.6f, t, C_DIM, 2);
    }
    static const char *const BTN[2] = {"Run again", "Wave Mode"};
    float by0 = 146.0f, by1 = by0 + 14.0f, bw[2], x;
    for (int k = 0; k < 2; k++) bw[k] = m_width(BTN[k], 4.8f) + 22.0f;
    x = (W - bw[0] - bw[1] - 6.0f) / 2.0f;
    for (int k = 0; k < 2; k++) {
        int on = wave_result_btn == k;
        if (on) m_box(x, by0, x + bw[k], by1, 7.0f, C_GOLD, C_GOLD_LOW, 255);
        else m_box(x, by0, x + bw[k], by1, 7.0f, 0x26346A, 0x18214A, 255);
        m_text(x + bw[k] / 2.0f, by0 + 9.4f, 4.8f, BTN[k], on ? C_INK : C_TEXT, 2);
        m_hit(x, by0, x + bw[k], by1, HIT_ROW, 100 + k);
        x += bw[k] + 6.0f;
    }
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

static void wave_menu_tap(int kind, int index) {
    if (kind == HIT_PAGE) { if (index == 0) arena_enter(); else wave_enter(); return; }
    if (menu_screen == MENU_WAVE) { menu_sel = index; wave_setup_enter(index); return; }
    if (menu_screen == MENU_WAVE_RESULT) { wave_result_btn = index - 100; wave_menu_input(0, 0, 0, 0, 1); return; }
    const WaveRun *w = wave_run(wave_sel_run);
    if (!w) return;
    if (index < 100) { menu_sel = index; wave_toggle(index); }
    else { menu_sel = w->nroster; wave_setup_btn = index - 100; wave_menu_input(0, 0, 0, 0, 1); }
}

/* The rewind menu: the pictures, four a row, newest first, each with how long ago it was; the one chosen lit.
 * (W, its panel's width: the pictures' shape is the game's, wide or not, so the panel is as tall as it needs) */
#define RW_TOP  27.0f
#define RW_GAP  6.0f
#define RW_LBL  11.0f
static float rewind_cell_w(float W) { return (W - 24.0f - RW_GAP * (RW_COLS - 1)) / RW_COLS; }
static float rewind_cell_h(float W) {
    const UiImage *im = rw_n ? rw_thumb(rw_pts[0]) : NULL;
    return rewind_cell_w(W) * (im && im->w ? (float)im->h / (float)im->w : 0.5625f);
}
static float rewind_menu_h(float W) {
    int rows = (rw_n + RW_COLS - 1) / RW_COLS;
    if (rows < 1) rows = 1;
    return RW_TOP + (float)rows * (rewind_cell_h(W) + RW_LBL) + 16.0f;
}
static void rewind_ago(char *out, size_t n, uint64_t frame) {
    int secs = (int)((rw_now > frame ? rw_now - frame : 0) + 30) / 60;
    if (secs < 60) snprintf(out, n, "%d seconds ago", secs);
    else snprintf(out, n, "%d:%02d ago", secs / 60, secs % 60);
}
static void draw_rewind(float W, float H, const char *hint) {
    m_text(12.0f, 17.0f, 6.4f, "Go back", C_GOLD, 0);
    m_text(W - 12.0f, 17.0f, 4.0f, "How far? The game waits.", C_SOFT, 1);
    float cw = rewind_cell_w(W), chh = rewind_cell_h(W);
    for (int i = 0; i < rw_n; i++) {
        float x0 = 12.0f + (float)(i % RW_COLS) * (cw + RW_GAP), y0 = RW_TOP + (float)(i / RW_COLS) * (chh + RW_LBL);
        int sel = i == menu_sel;
        if (sel) m_box(x0 - 2.0f, y0 - 2.0f, x0 + cw + 2.0f, y0 + chh + RW_LBL - 1.0f, 3.5f, C_GOLD, C_GOLD_LOW, 255);
        const UiImage *im = rw_thumb(rw_pts[i]);
        if (im && m_ttf) ui_sprite(&m_cv, im, x0 * m_S, y0 * m_S, cw * m_S, chh * m_S, sel ? 255 : 200);
        else {
            m_box(x0, y0, x0 + cw, y0 + chh, 2.0f, 0x0C1440, 0x0C1440, 255);
            m_text(x0 + cw / 2.0f, y0 + chh / 2.0f + 2.0f, 5.0f, "?", C_DIM, 2);
        }
        char t[40];
        rewind_ago(t, sizeof t, rw_pts[i]);
        m_text(x0 + cw / 2.0f, y0 + chh + 7.4f, 3.8f, t, sel ? C_INK : C_SOFT, 2);
        m_hit(x0 - 2.0f, y0 - 2.0f, x0 + cw + 2.0f, y0 + chh + RW_LBL - 1.0f, HIT_ROW, i);
    }
    m_text(12.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* The film's words (filmart_caption: the game's own prologue, from the ROM, through a translation if one is on), over
 * the middle of its picture: bold, edged in black, two lines at most (three smaller ones when two will not hold
 * them), fading in and out. */
static void film_words(void) {
    char words[512];
    float a = filmart_caption(film_now, words, sizeof words);
    if (a <= 0.0f || !words[0] || film_dst.h <= 0.0f) return;
    float ph = film_dst.h * (202.0f / 270.0f) / m_S;                             /* the picture, in units */
    float mid = (film_dst.y + film_dst.h * (135.0f / 270.0f)) / m_S;             /* its middle */
    float x0 = film_dst.x / m_S + film_dst.w / m_S * 0.08f, w = film_dst.w / m_S * 0.84f;
    float cap = ph * 0.040f, lh = cap * 1.42f;
    int lines = m_wrap(x0, 0, w, lh, 9, cap, words, 0, 1);                        /* (counted only) */
    if (lines > 2) { cap *= 0.84f; lh = cap * 1.38f; lines = m_wrap(x0, 0, w, lh, 3, cap, words, 0, 1); }
    if (lines < 1) return;
    float base = mid - ((float)(lines - 1) * lh + cap) / 2.0f + cap;             /* the block centred on the middle */
    float d = fmaxf(1.0f / m_S, cap * 0.075f);                                   /* the edge: a pixel and a half at 1080 lines */
    static const float OX[9] = {-1, 1, 0, 0, -1, 1, -1, 1, 0.6f}, OY[9] = {0, 0, -1, 1, -1, -1, 1, 1, 1.6f};
    int was = m_alpha;
    m_alpha = (int)(a * 235.0f);
    for (int k = 0; k < 9; k++) m_wrap(x0 + OX[k] * d, base + OY[k] * d, w, lh, lines, cap, words, 0x0A0806, 1);
    m_alpha = (int)(a * 255.0f);
    m_wrap(x0, base, w, lh, lines, cap, words, 0xF6F2E8, 1);                      /* bold: the face twice, a hair apart */
    m_wrap(x0 + d * 0.55f, base, w, lh, lines, cap, words, 0xF6F2E8, 1);
    m_alpha = was;
}

/* Who made the game, by turns at the foot of the film's title, clear of its words and its worlds (PsiLok, 2026-12-27: "At the
 * title screen, I also would like to throw in a few credits like written by, English translation and originally
 * directed"): the names of its own staff roll, written out. It names no translator: PsiLok, 2026-12-28, "Sega of America" */
static const struct { float t0, t1; const char *what, *who[2]; } FILM_CREDITS[] = {
    {36.03f, 39.00f, "Originally directed by", {"Rieko Kodama", "Toru Yoshida"}},
    {39.36f, 42.30f, "Written by", {"Akinori Nishiyama", "Toru Yoshida"}},
    {42.66f, 45.60f, "English translation", {"Sega of America"}},
};
static int film_whole;                               /* the title fills the picture (as it is drawn it has the film's bars) */
static float film_credit(int *which) {               /* which of them it is time for, and how strong it is */
    for (int i = 0; i < (int)(sizeof FILM_CREDITS / sizeof *FILM_CREDITS); i++) {
        float t = (float)film_now, a = fminf(t - FILM_CREDITS[i].t0, FILM_CREDITS[i].t1 - t) / 0.55f;
        *which = i;
        if (a > 0.0f) return fminf(a, 1.0f);
    }
    return 0.0f;
}
static void film_edged(float x, float base, float cap, const char *s, uint32_t c, float a, int bold) {   /* as the film's words: a dark edge round them */
    static const float OX[9] = {-1, 1, 0, 0, -1, 1, -1, 1, 0.6f}, OY[9] = {0, 0, -1, 1, -1, -1, 1, 1, 1.6f};
    float d = fmaxf(1.0f / m_S, cap * 0.075f);
    int was = m_alpha;
    m_alpha = (int)(a * 235.0f);
    for (int k = 0; k < 9; k++) m_text(x + OX[k] * d, base + OY[k] * d, cap, s, 0x04060F, 0);
    m_alpha = (int)(a * 255.0f);
    m_text(x, base, cap, s, c, 0);
    if (bold) m_text(x + d * 0.55f, base, cap, s, c, 0);
    m_alpha = was;
}
static void film_credits(void) {
    int i;
    float a = film_credit(&i);
    if (a <= 0.0f || film_dst.h <= 0.0f) return;
    float h = film_dst.h / m_S, x = (film_dst.x + film_dst.w * 0.060f) / m_S, y = film_dst.y / m_S + h * (film_whole ? 0.835f : 0.742f);
    film_edged(x, y, h * 0.0215f, FILM_CREDITS[i].what, 0x8FDCD6, a, 0);
    for (int k = 0; k < 2 && FILM_CREDITS[i].who[k]; k++)
        film_edged(x, y + h * (0.050f + 0.046f * (float)k), h * 0.0300f, FILM_CREDITS[i].who[k], 0xF6F2E8, a, 1);
}

/* the film's words as they stand now, and whether the skip hint is up: the menu's picture is drawn again when
 * they change (menu_signature) */
static uint64_t film_sig(void) {
    if (menu_screen == MENU_SCENE) return (uint64_t)(scene_credit * 64.0f) + 7;   /* (the opening's credit, fading) */
    if (menu_screen != MENU_FILM) return 0;
    char words[512];
    float a = filmart_caption(film_now, words, sizeof words);
    int credit;
    float ca = film_credit(&credit);
    uint64_t h = (uint64_t)(a * 48.0f) + 1 + (film_skip == 1 && SDL_GetTicks() - film_asked < 4000 ? 1000u : 0u);
    if (ca > 0.0f) h += (uint64_t)(ca * 48.0f + 1.0f) * 4096u + (uint64_t)credit * 1048576u;
    for (const char *p = words; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
    return h;
}

/* a screen with a rail: its name over the pages, the rule, the pages and Back down the left (draw_rail), its page
 * beside them -- drawn as across a panel that wide (m_shift) -- and the hint along the foot */
typedef void (*MenuBody)(float W, float H, const char *hint);
static void draw_railed(float W, float H, const char *title, const char *const *names, int n, int open, int tappable,
                        unsigned dim, MenuBody body, const char *hint) {
    const float pad = 10.0f;
    m_head(pad + 2.0f, 17.0f, 6.0f, title, C_GOLD, HEAD_TRAIL, 0);
    m_box(pad, 25.5f, W - pad, 26.0f, 0, C_RULE, C_RULE, 80);
    float tx = draw_rail(names, n, open, 0, 0, tappable, dim, H - 18.0f) + 7.0f;
    MShift was = m_shift(tx);
    body(W - tx, H, "");
    m_unshift(was);
    m_text(pad + 2.0f, H - 6.5f, 3.4f, hint, C_HINT, 0);
}

/* Bonus: the page a screen is in (the Boss Arena, Wave Mode, the Jukebox), for its rail */
static int bonus_page(void) {
    if (menu_screen == MENU_JUKEBOX) return 2;
    if (menu_screen == MENU_WAVE || menu_screen == MENU_WAVE_SETUP || menu_screen == MENU_WAVE_RESULT) return 1;
    if ((menu_screen == MENU_ARENA_PREP || menu_screen == MENU_ARENA_TPL) && prep_boss == PREP_WAVE) return 1;
    return 0;
}

/* a page on a rail, tapped */
static void rail_pick(int i) {
    if (menu_screen == MENU_SETTINGS) { menu_page = i; menu_sel = page_now()->n ? 0 : -1; set_back = 0; }
    else if (menu_screen == MENU_JOURNAL) { j_tab = i; j_scroll = 0; menu_sel = 0; }
    else if (menu_screen == MENU_LOAD) load_page = i;
    else if (menu_screen == MENU_MODS_LIST) { if (i != mods_cat) mods_open(i); }
    else if (macro_page() >= 0) { if (i != macro_page()) macro_page_open(i); }
    else if (i != bonus_page()) bonus_open(i);
}

static void menu_layout(float W, float H) {
    char hint[400];
    menu_hint(hint, sizeof hint);
    if (menu_screen == MENU_LAUNCHER) {
        draw_launcher(W, H, hint);
        return;
    }
    if (menu_screen == MENU_WELCOME) {
        draw_welcome(W, H);
        return;
    }
    if (menu_screen == MENU_SCENE) {                 /* the launcher's opening: its credit, in the middle */
        if (scene_credit > 0.0f) {
            int was = m_alpha;
            m_alpha = (int)(scene_credit * 255.0f);
            float k = fminf(H / 1080.0f, W / MWLOGO_NARROW), name = H / 2.0f + (MWLOGO_NAME_Y - 540.0f) * k;   /* (its stage) */
            static const uint32_t SOFT[4] = {C_SOFT, C_SOFT, 0xFFFFFF, 0x1A2148}, SMALL[4] = {C_HINT, C_HINT, 0xFFDCE6, 0x2A315A};
            uint32_t soft = SOFT[scene_credit_named], small = SMALL[scene_credit_named];
            if (!scene_credit_named) name = H / 2.0f;
            m_text(W / 2.0f, scene_credit_named ? name - 53.0f * k : name - 11.0f, 4.8f, "a fan project by", soft, 2);
            if (!scene_credit_named) m_text(W / 2.0f, name + 5.5f, 10.0f, "MotaviaWorks", C_GOLD, 2);
            m_text(W / 2.0f, scene_credit_named ? name + 77.0f * k : name + 17.5f, 4.8f, "and fans", soft, 2);   /* (PsiLok, 12-04: a nod) */
            m_text(W / 2.0f, H - 8.0f, 3.4f, "Not affiliated with or endorsed by SEGA.", small, 2);   /* the small print */
            m_alpha = was;
        }
        return;
    }
    if (menu_screen == MENU_FILM) {                  /* the film's own: its words under the picture; how to skip it, above */
        film_words();
        film_credits();
        if (film_skip == 1 && SDL_GetTicks() - film_asked < 4000)
            m_text(W - 8.0f, fmaxf(6.0f, (film_dst.y + film_dst.h * (34.0f / 270.0f)) / m_S - 2.0f), 4.2f,
                   touch_visible() ? "Tap again to skip" : "Press again to skip", C_SOFT, 1);
        (void)H;
        return;
    }
    m_box(0, 0, W, H, 7.0f, C_PANEL_TOP, C_PANEL_LOW, 244);
    m_frame(0, 0, W, H, 7.0f, C_RULE, 150);
    static const char *const BONUS_PAGES[3] = {"Boss Arena", "Wave Mode", "Jukebox"};
    MenuBody bonus = menu_screen == MENU_ARENA_PREP ? draw_arena_prep : menu_screen == MENU_ARENA_TPL ? draw_arena_tpl
                   : menu_screen == MENU_ARENA ? draw_arena : menu_screen == MENU_WAVE ? draw_wave
                   : menu_screen == MENU_WAVE_SETUP ? draw_wave_setup : menu_screen == MENU_WAVE_RESULT ? draw_wave_result
                   : menu_screen == MENU_JUKEBOX ? draw_jukebox : NULL;
    static const char *const MACRO_PAGES[3] = {"Ready-made", "Your macros", "Saved sets"};
    if (macro_page() >= 0) {                         /* Macro templates, over the running game */
        MenuBody body = macro_page() == 0 ? draw_macro_ready : macro_page() == 1 ? draw_arena_prep : draw_arena_tpl;
        draw_railed(W, H, "Macro templates", MACRO_PAGES, 3, macro_page(), 1, 0u, body, hint);
    } else if (bonus) {                              /* Bonus: its three pages (the Jukebox: the launcher's); a screen
                                                      * inside one shows them, not to be tapped */
        int top = menu_screen == MENU_ARENA || menu_screen == MENU_WAVE || menu_screen == MENU_JUKEBOX;
        draw_railed(W, H, "Bonus", BONUS_PAGES, 3, bonus_page(), top, in_launcher ? 0u : 4u, bonus, hint);
    } else if (menu_screen == MENU_MODS_LIST) {      /* Mods: its sections */
        draw_railed(W, H, "Mods", MOD_CAT_NAME, MOD_CATS, mods_cat, 1, 0u, draw_mods_list, hint);
    } else if (menu_screen == MENU_START) {
        draw_start(W, H, hint);
    } else if (menu_screen == MENU_LOAD) {           /* Load game: its pages of saves, then the auto save */
        static char lbl[16][20];
        const char *names[16];
        int n = load_tabs() < 16 ? load_tabs() : 16;
        for (int i = 0; i < n; i++) {
            if (i == load_pages()) snprintf(lbl[i], sizeof lbl[i], "Auto save");
            else snprintf(lbl[i], sizeof lbl[i], "Saves %d-%d", i * 3 + 1, i * 3 + 3);
            names[i] = lbl[i];
        }
        draw_railed(W, H, "Load game", names, n, load_page, 1, 0u, draw_load, hint);
    } else if (menu_screen == MENU_SETTINGS) {
        draw_settings(W, H, hint);
    } else if (menu_screen == MENU_JOURNAL) {        /* the Journal: Now, Story so far, the Hunters' Guild */
        if (j_tab >= j_tabs()) j_tab = JT_NOW;
        draw_railed(W, H, "Journal", J_TAB_NAMES, j_tabs(), j_tab, 1, 0u, draw_journal, hint);
    } else if (menu_screen == MENU_REWIND) {
        draw_rewind(W, H, hint);
    } else if (menu_screen == MENU_MAIN) {
        /* the title (the game goes on under it, or not); the rows, leaving the game's two after a rule; no keys named
         * (as the launcher); the version, small, for bug reports */
        (void)hint;
        m_head(12.0f, 17.0f, 6.0f, menu_live() ? "Menu" : "Paused", C_GOLD, HEAD_TRAIL, 0);
        m_box(10.0f, 25.5f, W - 10.0f, 26.0f, 0, C_RULE, C_RULE, 80);
        rows_off = arena_mode ? 1u << M_REWIND : 0;
        draw_rows(W, main_labels(), N_MAIN, 30.0f, M_MENU);
        rows_off = 0;
        m_text(12.0f, H - 5.5f, 2.8f, APP_NAME " " PSIV_VERSION, C_DIM, 0);
    } else {
        static const char *const ANSWERS[2] = {"Yes, quit", "No, keep playing"};
        static const char *const TO_MENU[2] = {"Yes, to the menu", "No, keep playing"};
        (void)hint;
        m_head(12.0f, 17.0f, 6.0f, quit_to_menu ? "Return to the menu?" : "Quit the game?", C_GOLD, HEAD_TRAIL, 0);
        m_box(10.0f, 25.5f, W - 10.0f, 26.0f, 0, C_RULE, C_RULE, 80);
        float y = draw_rows(W, quit_to_menu ? TO_MENU : ANSWERS, 2, 30.0f, -1);
        m_wrap(12.0f, y + 6.0f, W - 24.0f, 7.0f, 2, 3.8f, "Anything since you last saved in the game is lost.", C_VALUE, 0);
    }
}

/* the Prepare screen's macros and its note, for the signature */
static uint64_t prep_sig(void) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < ARENA_MACROS; i++) h = (h ^ prep_m[i]) * 1099511628211ull;
    for (int k = 0; k < TEMPLATES; k++) h = (h ^ (uint64_t)tpl_set[k]) * 1099511628211ull;
    h ^= (uint64_t)(prep_note[0] && SDL_GetTicks() < prep_note_until);
    h = (h ^ (uint64_t)(prep_pick + 2)) * 1099511628211ull;
    h = (h ^ (uint64_t)prep_pick_sel) * 1099511628211ull;
    h = (h ^ (uint64_t)prep_pick_top) * 1099511628211ull;
    h = (h ^ (uint64_t)(prep_copy + 2)) * 1099511628211ull;
    return h;
}

/* what's on the panel: when this changes, it's drawn again */
#define MENU_PIECES 6                                /* (each has its price: Direct3D and Vulkan make a passing copy for it) */
typedef struct { const uint32_t *now, *was; const uint8_t *in, *in_was; uint8_t *changed; int w, h, cols; } MenuTiles;
static void menu_tile_rows(void *ctx, int a, int b) {
    const MenuTiles *q = ctx;
    for (int r = a; r < b; r++)
        for (int c = 0; c < q->cols; c++) {
            size_t i = (size_t)r * (size_t)q->cols + (size_t)c, n = (size_t)(q->w - c * TRACK_W < TRACK_W ? q->w - c * TRACK_W : TRACK_W) * 4;
            q->changed[i] = 0;
            for (int y = r * TRACK_H; (q->in[i] || q->in_was[i]) && !q->changed[i] && y < q->h && y < (r + 1) * TRACK_H; y++) {
                size_t at = (size_t)y * (size_t)q->w + (size_t)c * TRACK_W;
                q->changed[i] = memcmp(q->now + at, q->was + at, n) != 0;
            }
        }
}
static SDL_Rect rect_both(SDL_Rect a, SDL_Rect b) {
    SDL_Rect u;
    SDL_GetRectUnion(&a, &b, &u);
    return u;
}
/* menu_buf, the other place's picture before it (was), into menu_tex: the tiles that differ */
static void menu_send(const uint32_t *was, int w, int h) {
    int cols = (w + TRACK_W - 1) / TRACK_W, rows = (h + TRACK_H - 1) / TRACK_H, n = 0, which = menu_buf == menu_place[1];
    uint8_t *changed = menu_on_card ? malloc((size_t)cols * (size_t)rows) : NULL;
    if (!changed) {
        SDL_UpdateTexture(menu_tex, NULL, menu_buf, w * 4);
        menu_on_card = 1;
        return;
    }
    MenuTiles q = {menu_buf, was, menu_tiles[which], menu_tiles[!which], changed, w, h, cols};
    if (rows * cols > 400) par_rows(menu_tile_rows, &q, rows);
    else menu_tile_rows(&q, 0, rows);
    SDL_Rect p[40];                                  /* the pieces, in tiles: a row's runs, each joined to what is over it */
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            if (!changed[r * cols + c]) continue;
            int end = c + 1;
            for (int k = end; k < cols && k < end + 3; k++) if (changed[r * cols + k]) end = k + 1;
            SDL_Rect run = {c, r, end - c, 1};
            c = end;
            int at = -1;
            for (int i = 0; i < n; i++) {
                SDL_Rect u = rect_both(p[i], run);
                if (p[i].y + p[i].h >= r && u.w * u.h - p[i].w * p[i].h - run.w <= 12) { at = i; break; }
            }
            if (at < 0 && n < (int)SDL_arraysize(p)) p[n++] = run;
            else { if (at < 0) at = n - 1; p[at] = rect_both(p[at], run); }
        }
    while (n > MENU_PIECES) {                        /* too many: the two that lie best together are one */
        int bi = 0, bj = 1, least = 0x7FFFFFFF;
        for (int i = 0; i < n; i++)
            for (int j = i + 1; j < n; j++) {
                SDL_Rect u = rect_both(p[i], p[j]);
                int more = u.w * u.h - p[i].w * p[i].h - p[j].w * p[j].h;
                if (more < least) { least = more; bi = i; bj = j; }
            }
        p[bi] = rect_both(p[bi], p[bj]);
        p[bj] = p[--n];
    }
    for (int i = 0; i < n; i++) {
        SDL_Rect px = {p[i].x * TRACK_W, p[i].y * TRACK_H, p[i].w * TRACK_W, p[i].h * TRACK_H};
        if (px.x + px.w > w) px.w = w - px.x;
        if (px.y + px.h > h) px.h = h - px.y;
        SDL_UpdateTexture(menu_tex, &px, menu_buf + (size_t)px.y * (size_t)w + px.x, w * 4);
    }
    free(changed);
}
/* a new picture begins, all clear, in the other place: what was drawn there is cleared away */
static void menu_fresh(int w, int h) {
    int n = menu_buf == menu_place[0], cols = (w + TRACK_W - 1) / TRACK_W, rows = (h + TRACK_H - 1) / TRACK_H;
    uint8_t *in = menu_tiles[n];
    menu_buf = menu_place[n];
    for (int r = 0; r < rows; r++, in += cols)
        for (int c = 0; c < cols; c++) {
            if (!in[c]) continue;
            int end = c;
            while (end < cols && in[end]) in[end++] = 0;
            int x0 = c * TRACK_W, x1 = end * TRACK_W < w ? end * TRACK_W : w;
            for (int y = r * TRACK_H; y < h && y < (r + 1) * TRACK_H; y++) memset(menu_buf + (size_t)y * (size_t)w + x0, 0, (size_t)(x1 - x0) * 4);
            c = end;
        }
}

static uint64_t menu_signature(int ow, int oh) {
    uint64_t parts[] = {(uint64_t)menu_screen, (uint64_t)(menu_sel + 1), (uint64_t)menu_page, (uint64_t)ow,
                        (uint64_t)oh, (uint64_t)touch_visible(), (uint64_t)(menu_last_pad && pad),
                        pad ? (uint64_t)SDL_GetGamepadID(pad) : 0, (uint64_t)rom_ready, (uint64_t)(rom_problem[0] != 0),
                        (uint64_t)j_tab, (uint64_t)j_scroll, (uint64_t)(j_hint_step + 2), (uint64_t)(j_hint_job + 1),
                        journal_signature(), (uint64_t)scenevox_pages(), (uint64_t)load_page,
                        (uint64_t)arena_scroll, (uint64_t)(arena_result + 2), (uint64_t)(arena_result_boss + 2),
                        (uint64_t)arena_faces, (uint64_t)arena_mode, arena_anim_sig(),
                        (uint64_t)(menu_sel >= 0 && menu_sel < ARENA_MAX ? arena_pic_state[menu_sel] + 3 : 0),
                        (uint64_t)(prep_boss + 2), (uint64_t)prep_slot, (uint64_t)(prep_row + 2), (uint64_t)prep_btn,
                        (uint64_t)(prep_grab + 2), (uint64_t)tpl_btn, prep_sig(), wave_menu_sig(),
                        (uint64_t)jukebox_song, (uint64_t)jukebox_top, (uint64_t)in_launcher, (uint64_t)(jukebox_src + 2),
                        (uint64_t)jukebox_files, jukebox_pack_marquee_signature(), seq_sig(), (uint64_t)logo_from,
                        (uint64_t)settings_top, (uint64_t)launcher_song(), previews_sig(),
                        (uint64_t)rw_n, rw_n ? rw_pts[0] : 0, film_sig(), (uint64_t)set_back, (uint64_t)mods_cat,
                        bind_sig(), (uint64_t)lang_open, (uint64_t)lang_sel, (uint64_t)ui_lang_lines,
                        (uint64_t)welcome_step, (uint64_t)ui_lang, mt_sig()};
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) h = (h ^ parts[i]) * 1099511628211ull;
    for (int i = 0; i < NSETTINGS; i++)
        for (const char *p = settings[i].value; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
    return h;
}

static void glow_draw(float fade);
static uint64_t scene_flash_ns;
static void menu_draw(void) {
    int ow, oh;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    {   /* the launcher's menu appearing: its words come in one after another (seq_in), after a scene's flash */
        static int shown = -1;
        if (menu_screen != shown) {
            shown = menu_screen;
            if (menu_screen == MENU_LAUNCHER && SDL_strcasecmp(setting("ui.menu_sequence"), "off") != 0) {
                seq_t0 = menu_time() + (scene_flash_ns ? 0.20f : 0.0f);
                seq_last = 0;
            }
        }
    }
    if (touch_editing()) {                           /* the on-screen buttons being arranged: only them */
        touch_draw(renderer, ow, oh);
        return;
    }
    float fade = menu_opened ? fminf(1.0f, (float)(SDL_GetTicks() - menu_opened) / 140.0f) : 1.0f;
    int launcher_screen = menu_screen == MENU_LAUNCHER || menu_screen == MENU_FILM || menu_screen == MENU_SCENE
                          || menu_screen == MENU_WELCOME;
    if (!launcher_screen) {                          /* dim the game (or the launcher) behind */
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, (Uint8)(165.0f * fade));
        SDL_FRect all = {0, 0, (float)ow, (float)oh};
        SDL_RenderFillRect(renderer, &all);
    }

    float W, H;
    int tw, th;
    if (launcher_screen) {                           /* the whole window */
        m_S = launch_scale(ow, oh);
        W = (float)ow / m_S;
        H = (float)oh / m_S;
        tw = ow;
        th = oh;
        m_ox = m_oy = 0;
    } else {
        int settings = menu_screen == MENU_SETTINGS, load = menu_screen == MENU_LOAD || menu_screen == MENU_ARENA
                   || menu_screen == MENU_ARENA_PREP || menu_screen == MENU_ARENA_TPL || menu_screen == MENU_WAVE
                   || menu_screen == MENU_WAVE_SETUP || menu_screen == MENU_WAVE_RESULT || menu_screen == MENU_BONUS || menu_screen == MENU_MODS
                   || menu_screen == MENU_MODS_LIST
                   || menu_screen == MENU_JUKEBOX || menu_screen == MENU_START || menu_screen == MENU_MACROS;
        int big = settings || load || menu_screen == MENU_JOURNAL || menu_screen == MENU_REWIND;
        W = big ? 288.0f : menu_screen == MENU_QUIT ? 176.0f : 168.0f;
        H = settings ? SETTINGS_H : load ? LOAD_H : menu_screen == MENU_REWIND ? rewind_menu_h(W) : big ? 168.0f
          : menu_screen == MENU_QUIT ? 80.0f : 30.0f + ROW_STEP * N_MAIN + ROW_SPLIT + 10.0f;
        /* about the game's own scale, small enough that Settings (the
         * tallest) always fits; the other menus keep the same scale */
        m_S = fminf(fminf((float)ow / 320.0f, (float)oh / 224.0f),
                    fminf((float)ow * 0.95f / 288.0f, (float)oh * 0.94f / SETTINGS_H));
        if (settings) {                              /* Settings: wider where the window is (its previews bigger) */
            float room = (float)ow * 0.95f / m_S;
            if (room < SETTINGS_W_MIN) { m_S = (float)ow * 0.95f / SETTINGS_W_MIN; room = SETTINGS_W_MIN; }   /* (narrow: smaller) */
            W = room > SETTINGS_W_MAX ? SETTINGS_W_MAX : floorf(room);
        }
        if ((load && menu_screen != MENU_START) || menu_screen == MENU_JOURNAL) {   /* the rail's: its page as wide as before */
            W = 288.0f + RAIL_EXTRA;
            float room = (float)ow * 0.95f / m_S;
            if (room < W) m_S = (float)ow * 0.95f / W;
        }
        tw = (int)ceilf(W * m_S);
        th = (int)ceilf(H * m_S);
        m_ox = floorf(((float)ow - (float)tw) / 2);
        m_oy = floorf(((float)oh - (float)th) / 2);
    }
    menu_panel.x = m_ox;
    menu_panel.y = m_oy;
    menu_panel.w = (float)tw;
    menu_panel.h = (float)th;

    static int force_8x8 = -1;                       /* testing: PSIV_MENU_8X8=1 draws it as with no font */
    if (force_8x8 < 0) force_8x8 = SDL_getenv("PSIV_MENU_8X8") != NULL;
    m_ttf = ui_ready() && !force_8x8;
    if (m_ttf && (!menu_tex || tw != menu_tex_w || th != menu_tex_h)) {
        if (menu_tex) SDL_DestroyTexture(menu_tex);
        for (int i = 0; i < 2; i++) {
            free(menu_place[i]);
            free(menu_tiles[i]);
            menu_place[i] = calloc((size_t)tw * (size_t)th, 4);
            menu_tiles[i] = calloc((size_t)(tw / TRACK_W + 1) * (size_t)(th / TRACK_H + 1), 1);
        }
        menu_buf = menu_place[0] && menu_place[1] && menu_tiles[0] && menu_tiles[1] ? menu_place[0] : NULL;
        menu_on_card = 0;
        menu_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, tw, th);
        menu_tex_w = tw;
        menu_tex_h = th;
        menu_drawn = 0;
        if (menu_tex) {
            SDL_SetTextureBlendMode(menu_tex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(menu_tex, SDL_SCALEMODE_NEAREST);
        }
    }
    if (!m_ttf || !menu_tex || !menu_buf) {          /* no font: straight to the window, each frame */
        m_ttf = 0;
        n_menu_hits = 0;
        glow.on = 0;
        menu_layout(W, H);
        previews_render();
        return;
    }
    static uint64_t steps_drawn;
    uint64_t sig = menu_signature(ow, oh), steps = launch_party_sig();
    if (sig == menu_drawn && steps && steps != steps_drawn && m_seq >= 1.0f) {   /* the party's next step (six a second): them alone */
        SDL_Rect r = launch_party_at, all = {0, 0, tw, th};
        if (SDL_GetRectIntersection(&r, &all, &r)) {
            for (int y = r.y; y < r.y + r.h; y++) memset(menu_buf + (size_t)y * (size_t)tw + r.x, 0, (size_t)r.w * 4);
            LaunchLayout L = launch_layout(W, H);
            m_cv.px = menu_buf;
            m_cv.stride = tw;
            m_cv.x0 = r.x;
            m_cv.y0 = r.y;
            m_cv.x1 = r.x + r.w;
            m_cv.y1 = r.y + r.h;
            ui_set_straight_alpha(1);
            hdtext_track(menu_buf, tw, th, menu_tiles[menu_buf == menu_place[1]]);
            draw_launch_party(&L);
            hdtext_track(NULL, 0, 0, NULL);
            ui_set_straight_alpha(0);
            SDL_UpdateTexture(menu_tex, &r, menu_buf + (size_t)r.y * (size_t)tw + r.x, tw * 4);
        }
        steps_drawn = steps;
    }
    if (sig != menu_drawn) {
        const uint32_t *was = menu_buf;
        menu_fresh(tw, th);
        m_cv.px = menu_buf;
        m_cv.stride = tw;
        m_cv.x0 = m_cv.y0 = 0;
        m_cv.x1 = tw;
        m_cv.y1 = th;
        n_menu_hits = 0;
        glow.on = 0;
        ui_set_straight_alpha(1);
        hdtext_track(menu_buf, tw, th, menu_tiles[menu_buf == menu_place[1]]);
        menu_layout(W, H);
        hdtext_track(NULL, 0, 0, NULL);
        ui_set_straight_alpha(0);
        menu_send(was, tw, th);
        menu_drawn = sig;
        steps_drawn = launch_party_sig();
    }
    SDL_SetTextureAlphaModFloat(menu_tex, fade);
    SDL_FRect dst = {m_ox, m_oy, (float)tw, (float)th};
    SDL_RenderTexture(renderer, menu_tex, NULL, &dst);
    glow_draw(fade);                                 /* the glowing highlight's lights, moving */
    previews_render();                               /* the settings' previews, moving */
}

/* the mouse wheel over the menu: the lists that scroll (the Prepare screen's pick list, the
 * bosses), a row a notch; a trackpad's small steps add up */
static void menu_wheel(float y) {
    static float acc;
    acc += y;
    int steps = (int)acc;
    if (!steps) return;
    acc -= (float)steps;
    if (menu_screen == MENU_ARENA_PREP && prep_pick >= 0) {
        int most = prep_pick_n > PICK_ROWS ? prep_pick_n - PICK_ROWS : 0;
        prep_pick_top -= steps;                      /* (up: the list's top comes back) */
        if (prep_pick_top < 0) prep_pick_top = 0;
        if (prep_pick_top > most) prep_pick_top = most;
        if (prep_pick_sel < prep_pick_top) prep_pick_sel = prep_pick_top;   /* the choice stays in view */
        if (prep_pick_sel >= prep_pick_top + PICK_ROWS) prep_pick_sel = prep_pick_top + PICK_ROWS - 1;
    } else if (menu_screen == MENU_MACROS) {
        mt_scroll(-steps);
    } else if (menu_screen == MENU_JUKEBOX) {
        jukebox_scroll(-steps);
    } else if (menu_screen == MENU_SETTINGS && page_now()->n > settings_rows()) {
        settings_scroll(-steps);
    } else if (menu_screen == MENU_ARENA) {
        int most = arena_count() > ARENA_ROWS ? arena_count() - ARENA_ROWS : 0;
        arena_scroll -= steps;
        if (arena_scroll < 0) arena_scroll = 0;
        if (arena_scroll > most) arena_scroll = most;
    }
}

/* a tap or a click on the menu: what's under it; outside the panel, back */
static void menu_tap(float rx, float ry) {
    if (menu_screen == MENU_FILM) { film_press(); return; }
    if (menu_screen == MENU_SCENE) { scene_skip = 1; return; }
    if (lang_open) {                                 /* the list of languages: one picked; anywhere else, it goes */
        for (int i = 0; i < n_menu_hits; i++) {
            const MenuHit *h = &menu_hits[i];
            if (h->kind != HIT_LANG || rx < h->x0 || ry < h->y0 || rx >= h->x1 || ry >= h->y1 || h->index < 0) continue;
            lang_sel = h->index;
            lang_input(0, 0, 1, 0);
            return;
        }
        lang_list(0);
        return;
    }
    if (menu_screen == MENU_WELCOME) {               /* the first start's screen: a row, or the flag back */
        for (int i = n_menu_hits - 1; i >= 0; i--) {
            const MenuHit *h = &menu_hits[i];
            if (h->kind != HIT_ROW || rx < h->x0 || ry < h->y0 || rx >= h->x1 || ry >= h->y1) continue;
            menu_sel = h->index;
            welcome_input(0, 0, 1, 0);
            return;
        }
        return;
    }
    if (rx < menu_panel.x || ry < menu_panel.y || rx >= menu_panel.x + menu_panel.w || ry >= menu_panel.y + menu_panel.h) {
        menu_input(0, 0, 0, 0, 0, 1);
        return;
    }
    for (int i = 0; i < n_menu_hits; i++) {
        const MenuHit *h = &menu_hits[i];
        if (rx < h->x0 || ry < h->y0 || rx >= h->x1 || ry >= h->y1) continue;
        if (h->kind == HIT_BACK) {
            menu_input(0, 0, 0, 0, 0, 1);
        } else if (h->kind == HIT_RAIL) {           /* a page on the rail */
            rail_pick(h->index);
        } else if (h->kind == HIT_DELETE) {         /* Mods: the Delete button on a row */
            menu_sel = h->index;
            mods_delete(menu_sel);
        } else if (h->kind == HIT_MUSIC) {          /* the launcher's note */
            launcher_music_toggle();
        } else if (h->kind == HIT_DISCORD) {        /* and its Discord button */
            open_discord();
        } else if (h->kind == HIT_LANG) {           /* its flag: the list of languages */
            lang_list(1);
        } else if (menu_screen == MENU_JOURNAL) {   /* a page, the hint, the arrows, a job */
            if (h->kind == HIT_JTAB) { j_tab = h->index; j_scroll = 0; menu_sel = 0; }
            else if (h->kind == HIT_JHINT) journal_input(0, 0, 0, 0, 1);
            else if (h->kind == HIT_JUP) journal_input(1, 0, 0, 0, 0);
            else if (h->kind == HIT_JDOWN) journal_input(0, 1, 0, 0, 0);
            else if (h->kind == HIT_ROW) menu_sel = h->index;
        } else if (menu_screen == MENU_MACROS) {    /* a ready-made macro, a letter for it, the arrows */
            mt_tap(h->kind, h->index);
        } else if (menu_screen == MENU_ARENA_PREP) {   /* a macro, a turn (its left half back), a button */
            const ArenaBoss *ab = prep_src();
            int ix = h->index;
            if (prep_pick >= 0 && (ix < 600 || ix > 701)) prep_pick = -1;   /* (a tap outside the list: it closes) */
            else if (ix >= 100 && ix < 108) { prep_slot = ix - 100; prep_row = -1; prep_grab = -1; if (prep_copy >= 0) prep_ok(); }
            else if (ix >= 200 && ix < 205) { prep_row = ix - 200; prep_ok(); }
            else if (ix >= 400 && ix < 404 && ab) { prep_row = ab->n; prep_btn = ix - 400; prep_ok(); }
            else if (ix >= 600 && ix < 700 && prep_pick >= 0) { prep_pick_sel = ix - 600; prep_pick_set(); }
            else if (ix == 700 && prep_pick >= 0) prep_pick_move(-PICK_ROWS);
            else if (ix == 701 && prep_pick >= 0) prep_pick_move(PICK_ROWS);
        } else if (menu_screen == MENU_REWIND) {       /* a picture: back there */
            if (h->kind == HIT_ROW) { menu_sel = h->index; rewind_menu_go(); }
        } else if (menu_screen == MENU_ARENA_TPL) {    /* a template's Load or Save */
            if (h->index >= 500) { menu_sel = (h->index - 500) / 2; tpl_btn = (h->index - 500) % 2; tpl_ok(); }
        } else if (menu_screen == MENU_WAVE || menu_screen == MENU_WAVE_SETUP || menu_screen == MENU_WAVE_RESULT
                   || (menu_screen == MENU_ARENA && h->kind == HIT_PAGE)) {
            wave_menu_tap(h->kind, h->index);
        } else if (menu_screen == MENU_MODS_LIST) { /* Install MOD; a mod on or off; the last row adds one */
            if (h->kind == HIT_MODE) { menu_sel = -1; mods_install(); }
            else { menu_sel = h->index; mods_row_ok(menu_sel); }
        } else if (menu_screen == MENU_START) {     /* the title, or the film */
            menu_sel = h->index;
            start_pick(menu_sel);
        } else if (menu_screen == MENU_JUKEBOX && h->kind == HIT_MODE) {   /* the button: the highlighted song, the launcher's */
            jukebox_set_launcher(menu_sel);
        } else if (menu_screen == MENU_JUKEBOX) {   /* a song: play it, or stop it; the arrows scroll */
            if (h->kind == HIT_PAGE) { menu_sel = -1; if (h->index != JB_PACK || jukebox_files) jukebox_src = h->index; }
            else if (h->kind == HIT_ROW) { menu_sel = h->index; jukebox_pick(h->index); }
            else if (h->kind == HIT_JUP) jukebox_scroll(-1);
            else if (h->kind == HIT_JDOWN) jukebox_scroll(1);
        } else if (menu_screen == MENU_ARENA) {     /* a boss: fight it; the arrows scroll */
            if (h->kind == HIT_ROW) { menu_sel = h->index; arena_pick(); }
            else if (h->kind == HIT_JUP) { arena_scroll = arena_scroll > 0 ? arena_scroll - 1 : 0; }
            else if (h->kind == HIT_JDOWN) arena_scroll++;
        } else if (menu_screen == MENU_LOAD) {      /* a page's tab, or a save: play on from it */
            if (h->kind == HIT_PAGE) load_page = h->index;
            else if (h->kind == HIT_ROW) { menu_sel = h->index; load_pick(); }
        } else if (h->kind == HIT_BIND) {           /* the Buttons page: Reset to defaults, or a key or button to change */
            if (h->index == BR_RESET) { menu_sel = BR_RESET; bind_reset(); }
            else { menu_sel = h->index / 2; bind_col = h->index % 2; bind_start(menu_sel); }
        } else if (h->kind == HIT_CART) {           /* the cartridge's switch: that cartridge */
            menu_sel = L_CART;
            cart_switch(h->index);
        } else if (h->kind == HIT_MODE) {           /* the launcher's switch: that mode */
            menu_sel = L_MODE;
            if ((h->index == 1) != classic_mode()) item_change(MODE_ITEM, 1);
        } else if (h->kind == HIT_PAGE) {
            menu_page = h->index;
            menu_sel = page_now()->n ? 0 : -1;
        } else if (h->kind == HIT_SLIDER) {          /* a slider: its value where it was clicked; the mouse can drag on */
            menu_sel = h->index;
            slider_drag = h->index;
            slider_to(h, rx);
        } else if (menu_screen == MENU_SETTINGS && (h->kind == HIT_JUP || h->kind == HIT_JDOWN)) {
            settings_scroll(h->kind == HIT_JUP ? -1 : 1);   /* (a long page's arrows) */
        } else if (menu_screen == MENU_SETTINGS) {   /* a setting: a step on (or back, left of its value) */
            menu_sel = h->index;
            item_change(&page_now()->items[h->index], h->kind == HIT_STEP_BACK ? -1 : 1);
        } else {
            menu_sel = h->index;
            menu_input(0, 0, 0, 0, 1, 0);
        }
        return;
    }
}

/* the mouse over a line highlights it */
static void menu_hover(float rx, float ry) {
    for (int i = 0; i < n_menu_hits; i++) {
        const MenuHit *h = &menu_hits[i];
        if (lang_open) {                             /* (the list of languages: only its rows) */
            if (h->kind == HIT_LANG && h->index >= 0 && rx >= h->x0 && ry >= h->y0 && rx < h->x1 && ry < h->y1) lang_sel = h->index;
            continue;
        }
        if (h->kind == HIT_ROW && rx >= h->x0 && ry >= h->y0 && rx < h->x1 && ry < h->y1) {
            menu_sel = h->index;
            return;
        }
        if (menu_screen == MENU_MACROS && mt_pick && h->kind == HIT_PAGE && h->index >= 100 && h->index < 100 + MACROS_N
            && rx >= h->x0 && ry >= h->y0 && rx < h->x1 && ry < h->y1) {   /* (a letter awaited: the one under the mouse) */
            mt_letter = h->index - 100;
            return;
        }
        if (h->kind == HIT_BIND && !bind_wait && rx >= h->x0 && ry >= h->y0 && rx < h->x1 && ry < h->y1) {   /* (Buttons) */
            menu_sel = h->index == BR_RESET ? BR_RESET : h->index / 2;
            if (menu_sel != BR_RESET) bind_col = h->index % 2;
            return;
        }
    }
}

/* ------------------------------------------------------------------ rumble */
/* rumble.h says what to play; here it goes to the gamepad's two motors, or --
 * a phone, or a handheld whose controls can't rumble -- to the device's own
 * vibration motor, a pulse per effect. */
static SDL_Haptic *vibrator;
static Uint16 sent_lo, sent_hi;
static uint64_t sent_at;

static int pad_rumbles(void) {
    return pad && SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
}

static void rumble_output(void) {
    uint64_t now = SDL_GetTicks();
    float lo, hi;
    rumble_motors(now, &lo, &hi);
    if (pad && (pad_rumbles() || !vibrator)) {
#if MOBILE
        /* Android restarts the controller's vibrator on every change: fewer
         * steps, and a fading effect updated every 50 ms at most */
        const Uint16 mask = 0xF000;
        int soon = now - sent_at < 50;
#else
        const Uint16 mask = 0xFC00;                  /* 64 steps */
        int soon = 0;
#endif
        Uint16 l = (Uint16)(lo * 65535.0f) & mask, h = (Uint16)(hi * 65535.0f) & mask;
        if (l || h) {
            /* each call runs for its duration (a stall can't leave it on):
             * renewed while the effect lasts; a new blow goes out at once */
            int stronger = l > sent_lo || h > sent_hi;
            if ((l != sent_lo || h != sent_hi || now - sent_at >= 100) && (stronger || !soon)) {
                SDL_RumbleGamepad(pad, l, h, 200);
                sent_lo = l;
                sent_hi = h;
                sent_at = now;
            }
        } else if (sent_lo || sent_hi) {
            SDL_RumbleGamepad(pad, 0, 0, 0);
            sent_lo = sent_hi = 0;
        }
    } else if (vibrator) {
        float s;
        int ms;
        if (rumble_take_pulse(now, &s, &ms)) SDL_PlayHapticRumble(vibrator, s, (Uint32)ms);
    }
}

static void rumble_off(void) {                    /* paused, the menu, the background */
    rumble_stop();
    if (pad && (sent_lo || sent_hi)) SDL_RumbleGamepad(pad, 0, 0, 0);
    sent_lo = sent_hi = 0;
    if (vibrator) SDL_StopHapticRumble(vibrator);
}

/* testing: --test-rumble F attaches a virtual gamepad that logs what it's
 * asked to do, and plays the menu's sample at frame F */
static uint64_t test_rumble_frame;
static bool SDLCALL test_pad_rumble(void *ud, Uint16 lo, Uint16 hi) {
    (void)ud;
    SDL_Log("rumble: test pad %5u %5u at frame %llu", lo, hi, (unsigned long long)frame_count);
    return true;
}

/* ------------------------------------------------------------------ frame and audio */
/* Diagnostics for psiv.log. The game makes a frame of sound at a time and
 * SDL's stream holds it until the output device takes it. An underrun is the
 * device asking for sound the stream doesn't have yet: a gap, heard as a
 * click. Counted on SDL's audio thread while the game is playing (it pushed
 * sound within the last 250 ms: not paused, in a menu or loading). */
static SDL_AtomicInt audio_last_push_ms, audio_underruns, audio_missing, audio_starved;
/* (PSIV_AUDIO_LOG) the device's side: the sound it asked for, in the game's
 * bytes; the longest wait between two of its calls and how many came over
 * two and a half of its periods apart -- a device that asks late has played
 * a gap of its own */
static SDL_AtomicInt audio_taken, audio_call_gap_us, audio_calls_late;
static int audio_late_us = 25000;                       /* (set when the device opens) */
static void SDLCALL audio_requested(void *ud, SDL_AudioStream *s, int additional, int total) {
    (void)ud; (void)s;
    static uint64_t last;                                /* (the audio thread's own) */
    uint64_t t = SDL_GetTicksNS();
    if (last) {
        int us = (int)((t - last) / 1000);
        if (us > SDL_GetAtomicInt(&audio_call_gap_us)) SDL_SetAtomicInt(&audio_call_gap_us, us);
        if (us > audio_late_us) SDL_AddAtomicInt(&audio_calls_late, 1);
    }
    last = t;
    if (total > 0) SDL_AddAtomicInt(&audio_taken, total);
    if (additional <= 0) return;
    if ((int)SDL_GetTicks() - SDL_GetAtomicInt(&audio_last_push_ms) > 250) return;
    SDL_AddAtomicInt(&audio_underruns, 1);
    SDL_AddAtomicInt(&audio_missing, additional);
    SDL_SetAtomicInt(&audio_starved, 1);
}

/* The sound stops on purpose (a menu, the pause, the launcher's end): what
 * the device asks for meanwhile is not a gap, and the next push starts the
 * cushion afresh. */
static void audio_rest(void) { SDL_SetAtomicInt(&audio_last_push_ms, (int)SDL_GetTicks() - 1000); }

/* The queue: the game keeps audio_target bytes ahead of the device, a
 * cushion for a frame that runs late (set from the device's buffer when the
 * stream opens). The game's clock (the PC's timer) and the device's own
 * crystal never run at quite the same speed -- Desk's Focusrite drifts about
 * 0.02% -- so the queue would creep until it ran dry or grew too long. The
 * stream's playback speed is nudged to hold it at the target instead: at
 * most 0.5% (8 cents) when far off, in practice a few hundredths of a
 * percent, which no one can hear. */
static int audio_target = SOUND_RATE * 4 / 20;          /* bytes; 50 ms until the device says */
static double audio_level = -1.0;                       /* the queue before each push, smoothed */
static float audio_ratio = 1.0f;

static struct {
    int pushes, drops, primes, qmin, qmax;
    double qsum;
    float rmin, rmax;
    uint64_t since;
    int made;                                            /* bytes the game handed over */
    int push_gap_us, pushes_late, pushes_close;          /* between two pushes: the longest; over 25 ms; under 8 ms */
} astat;

/* a line in psiv.log every 30 s that had a gap, a drop or a refill
 * (PSIV_AUDIO_LOG=1: every 5 s, whatever happened) */
static void audio_report(void) {
    static int every_ms = -1;
    if (every_ms < 0) every_ms = SDL_getenv("PSIV_AUDIO_LOG") ? 5000 : 30000;
    uint64_t now = SDL_GetTicks();
    if (!astat.since) astat.since = now;
    if (now - astat.since < (uint64_t)every_ms) return;
    int under = SDL_SetAtomicInt(&audio_underruns, 0), missing = SDL_SetAtomicInt(&audio_missing, 0);
    int said = under || astat.drops || astat.primes > 1 || every_ms == 5000;
    if (said) {
        double ms = 1000.0 / (SOUND_RATE * 4.0);
        SDL_Log("audio: %d underruns (%.0f ms of sound missing), %d frames dropped, %d refills; queue %.0f / %.0f / "
                "%.0f ms (least / average / most; target %.0f); speed %+.3f%% to %+.3f%%; over %.0f s",
                under, missing * ms, astat.drops, astat.primes, astat.qmin * ms,
                astat.pushes ? astat.qsum / astat.pushes * ms : 0.0, astat.qmax * ms, audio_target * ms,
                (astat.rmin - 1.0f) * 100.0f, (astat.rmax - 1.0f) * 100.0f, (double)(now - astat.since) / 1000.0);
    }
    {
        int taken = SDL_SetAtomicInt(&audio_taken, 0), gap = SDL_SetAtomicInt(&audio_call_gap_us, 0);
        int late = SDL_SetAtomicInt(&audio_calls_late, 0);
        if (said) {                                      /* the two sides, with every line above */
            double ms = 1000.0 / (SOUND_RATE * 4.0);
            SDL_Log("audio: the game made %.0f ms of sound, the device took %.0f ms; pushes up to %.1f ms apart "
                    "(%d over 25 ms, %d under 8 ms); the device's calls up to %.1f ms apart (%d over %.0f ms)",
                    astat.made * ms, taken * ms, astat.push_gap_us / 1000.0, astat.pushes_late, astat.pushes_close,
                    gap / 1000.0, late, audio_late_us / 1000.0);
        }
    }
    memset(&astat, 0, sizeof astat);
    astat.since = now;
}

/* fill the queue up to the target with silence: when sound starts, after a
 * pause, a menu or a long stall, and after fast forward */
static void audio_prime(int queued) {
    static const int16_t silence[2 * 1024];
    int want = (audio_target - queued) & ~3;
    while (want > 0) {
        int b = want > (int)sizeof silence ? (int)sizeof silence : want;
        SDL_PutAudioStreamData(audio, silence, b);
        want -= b;
    }
    audio_level = audio_target;
    audio_ratio = 1.0f;
    SDL_SetAudioStreamFrequencyRatio(audio, 1.0f);
    astat.primes++;
}

void platform_audio(const int16_t *samples, int count) {
    if (headless_mode) { headless_platform_audio(samples, count); return; }
    if (!audio || count <= 0 || paused || continuing_now || dive_wait == 1 || arena_scanning) return;   /* (Continue's way in: unheard) */
    if (arena_behind_card()) return;                      /* (nor the field's music under the arena's card) */
    static int16_t faded[2 * 8192];
    float vol = rewind_volume();
    if (vol < 0.999f && count <= 8192) {                  /* a rewind fades the sound too */
        for (int i = 0; i < 2 * count; i++) faded[i] = (int16_t)((float)samples[i] * vol);
        samples = faded;
    }
    int queued = SDL_GetAudioStreamQueued(audio), bytes = count * 4;
    int now = (int)SDL_GetTicks();
    {   /* (PSIV_AUDIO_LOG) the game's side: how far apart its pushes come; at 2, each late one and each jump */
        static uint64_t last_ns;
        static int last_queued = -1, loud = -1;
        if (loud < 0) loud = SDL_getenv("PSIV_AUDIO_LOG") && SDL_atoi(SDL_getenv("PSIV_AUDIO_LOG")) >= 2;
        uint64_t t = SDL_GetTicksNS();
        int us = last_ns ? (int)((t - last_ns) / 1000) : 0;
        if (us < 250000) {
            if (us > astat.push_gap_us) astat.push_gap_us = us;
            if (us > 25000) astat.pushes_late++;
            if (last_ns && us < 8000) astat.pushes_close++;
            if (loud && (us > 25000 || (last_queued >= 0 && queued > last_queued + bytes)))
                SDL_Log("audio: frame %llu: push after %.1f ms; queue %d ms, was %d ms after the last push",
                        (unsigned long long)frame_count, us / 1000.0, queued * 1000 / (SOUND_RATE * 4),
                        last_queued * 1000 / (SOUND_RATE * 4));
        }
        last_ns = t;
        last_queued = queued + bytes;
        astat.made += bytes;
    }
    int idle = now - SDL_GetAtomicInt(&audio_last_push_ms) > 250;   /* the first sound, or after a pause or a menu */
    if (quip_direct_until) {                             /* a quip put straight in the stream: the game's sound */
        if ((uint64_t)now < quip_direct_until) {         /* does not wait behind what is left of it */
            SDL_ClearAudioStream(audio);
            queued = 0;
            idle = 1;
        }
        quip_direct_until = 0;
    }
    if (!astat.pushes || queued < astat.qmin) astat.qmin = queued;
    if (queued > astat.qmax) astat.qmax = queued;
    astat.qsum += queued;
    if (!astat.pushes || audio_ratio < astat.rmin) astat.rmin = audio_ratio;
    if (!astat.pushes || audio_ratio > astat.rmax) astat.rmax = audio_ratio;
    astat.pushes++;
    SDL_SetAtomicInt(&audio_last_push_ms, now);
    static int ff_until;                                 /* ms: fast forward was held until then, and a little */
    if (held(IN_FF)) {                                   /* fast forward: some of it, the delay bounded */
        ff_until = now + 500;
        if (queued > 2 * audio_target) astat.drops++;
        else SDL_PutAudioStreamData(audio, samples, bytes);
        audio_report();
        return;
    }
    static int verbose = -1;                             /* PSIV_AUDIO_LOG=2: each refill and clear */
    if (verbose < 0) verbose = SDL_getenv("PSIV_AUDIO_LOG") && SDL_atoi(SDL_getenv("PSIV_AUDIO_LOG")) >= 2;
    if (now < ff_until && queued > audio_target * 3 / 2) {   /* fast forward just ended: back to the cushion */
        if (verbose) SDL_Log("audio: cleared at %d ms queued (frame %llu)", queued * 1000 / (SOUND_RATE * 4),
                             (unsigned long long)frame_count);
        SDL_ClearAudioStream(audio);
        queued = 0;
        idle = 1;
        ff_until = 0;
    } else if (queued > 4 * audio_target) {             /* the device stopped taking sound: keep the delay bounded */
        astat.drops++;
        audio_report();
        return;
    }
    /* starting, or the device ran dry (a long stall): the gap happened
     * anyway; refill the cushion so it doesn't happen again and again */
    int starved = SDL_SetAtomicInt(&audio_starved, 0);
    if (idle || (starved && queued < bytes)) {
        if (verbose) SDL_Log("audio: refill at %d ms queued (frame %llu, %s)", queued * 1000 / (SOUND_RATE * 4),
                             (unsigned long long)frame_count, idle ? "idle" : "ran dry");
        audio_prime(queued);
        queued = audio_target;
    }
    SDL_PutAudioStreamData(audio, samples, bytes);
    /* hold the queue at the target: faster when it's long, slower when it's short */
    audio_level = audio_level < 0 ? queued : audio_level + (queued - audio_level) * 0.02;
    double e = (audio_level - audio_target) / audio_target;
    e = e > 1.0 ? 1.0 : e < -1.0 ? -1.0 : e;
    float ratio = (float)(1.0 + 0.005 * e);
    if (ratio != audio_ratio) {
        audio_ratio = ratio;
        SDL_SetAudioStreamFrequencyRatio(audio, ratio);
    }
    audio_report();
}

/* ------------------------------------------------------------------ the world map (worldmap.h) */
/* The small map sits in the picture's top right corner while the party walks a world. The whole
 * map takes the window; the game runs on under it (its music plays, a walk across the world goes
 * on), the player's keys and buttons going to the map: drag it or steer it, zoom by whole steps
 * (so its pixels stay sharp), click a place and the party walks there. Anything that takes the
 * field -- a battle, a window, an event -- puts it away. Both maps are drawn into a buffer at the
 * window's size (the whole map at half that or less on very large windows) and shown as a
 * texture, made again only when what they show changes; the party's ring on the whole map is a
 * small texture of its own, so it can breathe and move without the map being drawn again. */
static const struct { int lvl, mag; } MAP_ZOOMS[] = {{4, 1}, {3, 1}, {2, 1}, {1, 1}, {0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 6}, {0, 8}};
#define N_MAP_ZOOMS (int)(sizeof MAP_ZOOMS / sizeof MAP_ZOOMS[0])
static SDL_Texture *map_tex, *mini_tex, *ring_tex;
static uint32_t *map_buf, *mini_buf;
static int map_bw, map_bh, map_tw, map_th, mini_n, mini_tn;   /* the buffers; the textures' sizes */
static float map_cx, map_cy;                /* the view's middle, a map pixel */
static int map_zi;                          /* its zoom: a step of MAP_ZOOMS */
static int map_cursor;                      /* keys or a gamepad steer it: the cross below */
/* Where the cross points, a map pixel. It is not the middle of the view: a map that does not go round holds the
 * view's middle half a view away from its edges (map_clamp), and the top and bottom rows of Dezolis and Rykros
 * could then never be aimed at. The cross keeps to the map and to what is in view; the view follows it. */
static float map_tx, map_ty;
static uint64_t map_sig, mini_sig;
static SDL_FRect mini_rect;                 /* where the small map is (render pixels); w 0: not shown */
static char map_note[64];
static uint64_t map_note_until;
static SDL_FRect map_btn[4];                /* zoom out, zoom in, close, random battles: buffer pixels */
static int map_drag, map_dragged;
static float map_drag_x, map_drag_y;
static struct { SDL_FingerID id; float x, y; int used; } map_finger[2];
static float map_pinch;

static void map_textures_lost(void) {
    if (map_tex) SDL_DestroyTexture(map_tex);
    if (mini_tex) SDL_DestroyTexture(mini_tex);
    if (ring_tex) SDL_DestroyTexture(ring_tex);
    map_tex = mini_tex = ring_tex = NULL;
    map_tw = map_th = mini_tn = 0;
    map_sig = mini_sig = 0;
}

static float map_scale_of(int zi) { return MAP_ZOOMS[zi].lvl ? 1.0f / (float)(1 << MAP_ZOOMS[zi].lvl) : (float)MAP_ZOOMS[zi].mag; }

/* the steps that make sense: from the whole world in view to about the game's own size */
static void map_zoom_limits(int *lo, int *hi) {
    int W, H;
    worldmap_size(&W, &H);
    *lo = 0;                                             /* out: the closest step that still shows all of it */
    for (int i = N_MAP_ZOOMS - 1; i > 0; i--) {          /* (further out only shrinks it in the window) */
        float sc = map_scale_of(i);
        if ((float)W * sc <= (float)map_bw && (float)H * sc <= (float)map_bh) { *lo = i; break; }
    }
    *hi = N_MAP_ZOOMS - 1;
    while (*hi > *lo && map_scale_of(*hi) > (float)map_bh / 200.0f) (*hi)--;
}

/* a planet goes round: where the view is smaller than the world it shows on past the edges
 * (1: east and west, 2: north and south, as worldmap_render takes it) */
static int map_round(void) {
    int W, H;
    worldmap_size(&W, &H);
    float sc = map_scale_of(map_zi);
    return (worldmap_wraps() && (float)W * sc >= (float)map_bw ? 1 : 0)
         | (worldmap_wraps_y() && (float)H * sc >= (float)map_bh ? 2 : 0);
}

/* the shortest way from a to b on an axis that goes round (its length n) */
static float map_near(float a, float b, int round, float n) {
    float d = b - a;
    if (round && n > 0) {
        d = fmodf(d, n);
        if (d > n / 2) d -= n;
        else if (d < -n / 2) d += n;
    }
    return d;
}

/* the cross: on the map, and within the view as it now stands */
static void map_cross_fit(void) {
    int W, H;
    worldmap_size(&W, &H);
    if (W <= 0 || H <= 0) return;
    int rnd = map_round();
    float sc = map_scale_of(map_zi), hw = (float)map_bw / sc / 2, hh = (float)map_bh / sc / 2;
    float dx = map_near(map_cx, map_tx, rnd & 1, (float)W), dy = map_near(map_cy, map_ty, rnd & 2, (float)H);
    if (dx > hw) dx = hw;
    else if (dx < -hw) dx = -hw;
    if (dy > hh) dy = hh;
    else if (dy < -hh) dy = -hh;
    map_tx = map_cx + dx;
    map_ty = map_cy + dy;
    if (rnd & 1) {
        map_tx = fmodf(map_tx, (float)W);
        if (map_tx < 0) map_tx += (float)W;
    } else map_tx = map_tx < 0 ? 0 : map_tx > (float)W ? (float)W : map_tx;
    if (rnd & 2) {
        map_ty = fmodf(map_ty, (float)H);
        if (map_ty < 0) map_ty += (float)H;
    } else map_ty = map_ty < 0 ? 0 : map_ty > (float)H ? (float)H : map_ty;
}

/* the zoom within its steps; the middle on the world (round a planet), or so that the view stays on the
 * map -- in the middle of the window where the whole of it shows */
static void map_clamp(void) {
    int W, H, lo, hi;
    worldmap_size(&W, &H);
    map_zoom_limits(&lo, &hi);
    if (map_zi < lo) map_zi = lo;
    if (map_zi > hi) map_zi = hi;
    if (W <= 0 || H <= 0) return;
    int rnd = map_round();
    float sc = map_scale_of(map_zi), hw = (float)map_bw / sc / 2, hh = (float)map_bh / sc / 2;
    if (rnd & 1) {
        map_cx = fmodf(map_cx, (float)W);
        if (map_cx < 0) map_cx += (float)W;
    } else if (hw * 2 >= (float)W) map_cx = (float)W / 2;
    else map_cx = map_cx < hw ? hw : map_cx > (float)W - hw ? (float)W - hw : map_cx;
    if (rnd & 2) {
        map_cy = fmodf(map_cy, (float)H);
        if (map_cy < 0) map_cy += (float)H;
    } else if (hh * 2 >= (float)H) map_cy = (float)H / 2;
    else map_cy = map_cy < hh ? hh : map_cy > (float)H - hh ? (float)H - hh : map_cy;
    map_cross_fit();
}

/* the view: worldmap_render's origin for it */
static void map_view(int *ox, int *oy, int *lvl, int *mag) {
    *lvl = MAP_ZOOMS[map_zi].lvl;
    *mag = MAP_ZOOMS[map_zi].mag;
    if (*lvl) {
        *ox = ((int)floorf(map_cx) >> *lvl) - map_bw / 2;
        *oy = ((int)floorf(map_cy) >> *lvl) - map_bh / 2;
    } else {
        *ox = (int)floorf(map_cx) - map_bw / (2 * *mag);
        *oy = (int)floorf(map_cy) - map_bh / (2 * *mag);
    }
}
static void map_to_buf(float mx, float my, float *bx, float *by) {
    int ox, oy, lvl, mag;
    map_view(&ox, &oy, &lvl, &mag);
    int rnd = map_round(), W, H;                   /* (the copy of it nearest the view's middle) */
    worldmap_size(&W, &H);
    if (rnd & 1) mx += (float)W * roundf((map_cx - mx) / (float)W);
    if (rnd & 2) my += (float)H * roundf((map_cy - my) / (float)H);
    if (lvl) { *bx = mx / (float)(1 << lvl) - (float)ox; *by = my / (float)(1 << lvl) - (float)oy; }
    else { *bx = (mx - (float)ox) * (float)mag; *by = (my - (float)oy) * (float)mag; }
}
static void map_from_buf(float bx, float by, float *mx, float *my) {
    int ox, oy, lvl, mag;
    map_view(&ox, &oy, &lvl, &mag);
    if (lvl) { *mx = (bx + (float)ox) * (float)(1 << lvl); *my = (by + (float)oy) * (float)(1 << lvl); }
    else { *mx = (float)ox + bx / (float)mag; *my = (float)oy + by / (float)mag; }
}

/* the buffer for a window that size: the window's pixels, or 1/2, 1/3 ... of them where it is very large */
static int map_fit(int ow, int oh) {
    int k = 1;
    while ((ow / k) * (oh / k) > 2400000) k++;
    int bw = ow / k, bh = oh / k;
    if (bw < 64 || bh < 64) return 0;
    if (bw != map_bw || bh != map_bh || !map_buf) {
        free(map_buf);
        map_buf = malloc((size_t)bw * (size_t)bh * 4);
        map_bw = bw;
        map_bh = bh;
        map_sig = 0;
    }
    return map_buf != NULL;
}

static void map_say(const char *text) {
    SDL_snprintf(map_note, sizeof map_note, "%s", text);
    map_note_until = SDL_GetTicks() + 2200;
}

/* the whole map up, round the party; cursor: by a key or a button, so a cross to steer */
static void map_show(int cursor) {
    if (!worldmap_shown()) {
        SDL_snprintf(rewind_msg, sizeof rewind_msg, "%s", worldmap_mode() < 1 ? "World map: off (Settings, Game)" : "No map here");
        rewind_msg_until = SDL_GetTicks() + 1800;
        return;
    }
    int ow, oh, x = 0, y = 0, lo, hi;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    if (!map_fit(ow, oh)) return;
    worldmap_party(&x, &y);
    map_cx = map_tx = (float)x;
    map_cy = map_ty = (float)y;
    map_zoom_limits(&lo, &hi);
    map_zi = hi;
    while (map_zi > lo && map_scale_of(map_zi) > (float)map_bh / 1000.0f) map_zi--;
    map_clamp();
    map_cursor = cursor;
    map_drag = 0;
    map_finger[0].used = map_finger[1].used = 0;
    map_note[0] = 0;
    map_sig = 0;
    map_open = 1;
}
static void map_toggle(void) {
    if (map_open) map_open = 0;
    else map_show(1);
}

/* a step in or out, the map pixel under buffer pixel (bx, by) staying where it is */
static void map_zoom(int dir, float bx, float by) {
    int lo, hi;
    map_zoom_limits(&lo, &hi);
    int z = map_zi + dir;
    if (z < lo) z = lo;
    if (z > hi) z = hi;
    if (z == map_zi) return;
    float mx, my;
    map_from_buf(bx, by, &mx, &my);
    map_zi = z;
    map_cx = mx - (bx - (float)(map_bw / 2)) / map_scale_of(z);
    map_cy = my - (by - (float)(map_bh / 2)) / map_scale_of(z);
    map_clamp();
}

/* the party sets out for that map pixel, and the map goes */
static void map_walk(float mx, float my) {
    static const uint8_t VEH_ITEM[4] = {0, 0x96, 0x97, 0x98};          /* (the vehicles' item IDs, for their names) */
    int v = worldmap_riding();
    if (!worldmap_can_go()) { map_say("The party can't walk from here now"); return; }
    if (!worldmap_go((int)floorf(mx), (int)floorf(my))) {
        char t[64];
        if (v) SDL_snprintf(t, sizeof t, "No way there by %s", ui_item_name(VEH_ITEM[v]));
        map_say(v ? t : "No way there on foot");
        return;
    }
    map_open = 0;
    SDL_snprintf(rewind_msg, sizeof rewind_msg, v ? "Driving there" : "Walking there");
    rewind_msg_until = SDL_GetTicks() + 1600;
}

/* a click or a tap on the whole map, at render pixel (rx, ry) */
static void map_click(float rx, float ry, int ow, int oh) {
    if (ow <= 0 || oh <= 0) return;
    float bx = rx * (float)map_bw / (float)ow, by = ry * (float)map_bh / (float)oh, mx, my;
    for (int i = 0; i < 4; i++)
        if (map_btn[i].w > 0 && bx >= map_btn[i].x && by >= map_btn[i].y && bx < map_btn[i].x + map_btn[i].w && by < map_btn[i].y + map_btn[i].h) {
            if (i == 3) toggle_encounters();
            else if (i == 2) map_open = 0;
            else map_zoom(i ? 1 : -1, (float)(map_bw / 2), (float)(map_bh / 2));
            return;
        }
    map_from_buf(bx, by, &mx, &my);
    map_tx = mx;
    map_ty = my;
    map_cross_fit();
    map_walk(mx, my);
}

static void map_dot(const UiCanvas *cv, float x, float y, float r, uint32_t rgb, int alpha) {
    ui_round_rect(cv, x - r, y - r, x + r, y + r, r, rgb, alpha);
}

/* the whole map into its buffer: the view, the way being walked, the places' names, the party */
static void map_paint(int hint_kind) {
    int ox, oy, lvl, mag, x, y;
    map_view(&ox, &oy, &lvl, &mag);
    worldmap_render(map_buf, map_bw, map_bw, map_bh, ox, oy, lvl, mag, map_round());
    UiCanvas cv = {map_buf, map_bw, 0, 0, map_bw, map_bh};
    float u = (float)map_bh / 224.0f, sc = map_scale_of(map_zi), bx, by;
    int ttf = ui_ready();

    for (int i = 0; worldmap_route(i, &x, &y); i += 2) {              /* the way there: a dotted line */
        map_to_buf((float)x, (float)y, &bx, &by);
        if (bx < 0 || by < 0 || bx >= (float)map_bw || by >= (float)map_bh) continue;
        map_dot(&cv, bx, by, 0.9f * u, 0x101830, 200);
        map_dot(&cv, bx, by, 0.55f * u, 0xFFF0C0, 255);
    }

    WorldmapPlace pl[48];
    int np = worldmap_places(pl, 48), nr = 0;
    SDL_FRect used[48];
    float cap = (sc < 0.2f ? 2.9f : 3.4f) * u;
    for (int i = 0; i < np; i++) {                                    /* the places: a dot at the way in ... */
        map_to_buf((float)pl[i].x, (float)pl[i].y, &bx, &by);
        map_dot(&cv, bx, by, 1.5f * u, 0x101830, 255);
        map_dot(&cv, bx, by, 0.95f * u, 0xFFE08A, 255);
    }
    for (int i = 0; i < np && ttf; i++) {                             /* ... and the name under it, where there's room */
        map_to_buf((float)pl[i].x, (float)pl[i].y, &bx, &by);
        if (bx < -40.0f * u || by < -20.0f * u || bx >= (float)map_bw + 40.0f * u || by >= (float)map_bh + 20.0f * u) continue;
        float w = ui_text_width(pl[i].name, cap), base = by + 4.8f * u + cap + (sc > 1.0f ? 6.0f * sc : 0.0f);
        SDL_FRect r = {bx - w / 2 - 1.6f * u, base - cap - 1.3f * u, w + 3.2f * u, cap + 2.8f * u};
        int clash = 0;
        for (int k = 0; k < nr && !clash; k++)
            clash = r.x < used[k].x + used[k].w && used[k].x < r.x + r.w && r.y < used[k].y + used[k].h && used[k].y < r.y + r.h;
        if (clash) continue;
        used[nr++] = r;
        ui_round_rect(&cv, r.x, r.y, r.x + r.w, r.y + r.h, 1.6f * u, 0x0C1430, 185);
        ui_text(&cv, bx - w / 2, base, cap, pl[i].name, 0xFFF4D0, 255);
    }

    if (worldmap_going(&x, &y)) {                                     /* where the party is walking to */
        map_to_buf((float)x, (float)y, &bx, &by);
        ui_triangle(&cv, bx, by - 3.6f * u, 5.4f * u, 0, 0x101830, 255);
        ui_triangle(&cv, bx, by - 3.8f * u, 3.8f * u, 0, 0xFF6048, 255);
    }
    for (int i = 0; i < 4; i++) map_btn[i].w = 0;
    if (!ttf) return;
    {   /* the world's name */
        const char *name = worldmap_name();
        float w = ui_text_width(name, 5.2f * u);
        ui_round_rect(&cv, 4.0f * u, 4.0f * u, 12.0f * u + w, 16.0f * u, 2.2f * u, 0x0C1430, 205);
        ui_round_frame(&cv, 4.0f * u, 4.0f * u, 12.0f * u + w, 16.0f * u, 2.2f * u, 0.6f * u, 0x8C9CD8, 255);
        ui_text(&cv, 8.0f * u, 12.7f * u, 5.2f * u, name, 0xFFE08A, 255);
        /* beside it: random battles on or off (the No random battles cheat), and what switches them */
        char t[96], how[32];
        int off = cheats_get(CHEAT_NO_BATTLES);
        how[0] = 0;                                  /* (left without a key or a button: nothing named) */
        if (hint_kind == 2) SDL_snprintf(how, sizeof how, "tap");
        else if (hint_kind == 1 && pad_of[IN_ENCOUNTERS] != SDL_GAMEPAD_BUTTON_INVALID)
            SDL_snprintf(how, sizeof how, "%s", pad_button_name(pad_of[IN_ENCOUNTERS]));
        else if (hint_kind != 1 && key_of[IN_ENCOUNTERS] != SDL_SCANCODE_UNKNOWN) key_label(IN_ENCOUNTERS, how, sizeof how);
        SDL_snprintf(t, sizeof t, "Random battles: %s", off ? "Off" : "On");
        float cap = 3.4f * u, x0 = 15.0f * u + w, tw = ui_text_width(t, cap), hw = how[0] ? ui_text_width(how, 2.9f * u) + 3.0f * u : 0;
        float x1 = x0 + tw + hw + 7.0f * u;
        ui_round_rect(&cv, x0, 5.5f * u, x1, 14.5f * u, 2.0f * u, 0x0C1430, 205);
        ui_round_frame(&cv, x0, 5.5f * u, x1, 14.5f * u, 2.0f * u, 0.5f * u, off ? 0x58B878 : 0x8C9CD8, 255);
        ui_text(&cv, x0 + 3.5f * u, 11.7f * u, cap, t, off ? 0xA8F0B4 : 0xFFF4D0, 255);
        if (how[0]) ui_text(&cv, x0 + 3.5f * u + tw + 3.0f * u, 11.6f * u, 2.9f * u, how, 0x9CA8D8, 255);
        map_btn[3] = (SDL_FRect){x0, 5.5f * u, x1 - x0, 9.0f * u};
    }
    if (hint_kind != 1) {                                             /* a mouse or a finger: buttons to zoom, to close */
        static const char *const SIGN[3] = {"-", "+", "x"};
        float bs = 12.0f * u, gap = 2.5f * u, x0 = (float)map_bw - 4.0f * u - 3.0f * bs - 2.0f * gap;
        for (int i = 0; i < 3; i++) {
            float a = x0 + (bs + gap) * (float)i;
            map_btn[i] = (SDL_FRect){a, 4.0f * u, bs, bs};
            ui_round_rect(&cv, a, 4.0f * u, a + bs, 4.0f * u + bs, 2.2f * u, 0x0C1430, 205);
            ui_round_frame(&cv, a, 4.0f * u, a + bs, 4.0f * u + bs, 2.2f * u, 0.6f * u, 0x8C9CD8, 255);
            ui_text_center(&cv, a + bs / 2, 4.0f * u + bs / 2 + 2.4f * u, 5.6f * u, SIGN[i], 0xFFF4D0, 255);
        }
    }
    {   /* how to use it */
        char hint[400];
        if (hint_kind == 1)
            SDL_snprintf(hint, sizeof hint, "D-pad or stick: move      LB / RB: zoom      %s: walk there      %s: close",
                         pad_button_name(pad_of[IN_C]), pad_button_name(pad_of[IN_B]));
        else if (hint_kind == 2) SDL_snprintf(hint, sizeof hint, "Drag: move      Pinch: zoom      Tap a place: walk there");
        else SDL_snprintf(hint, sizeof hint, "Drag or arrows: move      Wheel or + / -: zoom      Click or Enter: walk there      M or Esc: close");
        float hc = 3.3f * u;
        if (ui_text_width(hint, hc) > (float)map_bw - 12.0f * u) hc *= ((float)map_bw - 12.0f * u) / ui_text_width(hint, hc);
        ui_round_rect(&cv, 0, (float)map_bh - 11.0f * u, (float)map_bw, (float)map_bh, 0, 0x0C1430, 200);
        ui_text_center(&cv, (float)(map_bw / 2), (float)map_bh - 4.0f * u, hc, hint, 0xD8E0FF, 255);
    }
    if (map_note[0] && SDL_GetTicks() < map_note_until) {
        float w = ui_text_width(map_note, 4.2f * u), mx = (float)(map_bw / 2), y0 = (float)map_bh - 30.0f * u;
        ui_round_rect(&cv, mx - w / 2 - 5.0f * u, y0, mx + w / 2 + 5.0f * u, y0 + 13.0f * u, 2.5f * u, 0x301418, 235);
        ui_text_center(&cv, mx, y0 + 8.7f * u, 4.2f * u, map_note, 0xFFE0C0, 255);
    }
    if (map_cursor) {                                                 /* steered: the cross, where it points */
        float mx, my;
        map_to_buf(map_tx, map_ty, &mx, &my);
        float a = 2.0f * u, b = 6.5f * u, t = 0.45f * u, o = 0.5f * u;
        float m = b + o + 0.5f;                                       /* whole, even at the map's own edge */
        if (mx < m) mx = m;
        else if (mx > (float)map_bw - m) mx = (float)map_bw - m;
        if (my < m) my = m;
        else if (my > (float)map_bh - m) my = (float)map_bh - m;
        for (int k = 0; k < 2; k++) {
            uint32_t c = k ? 0xFFFFFF : 0x101830;
            float e = k ? 0 : o;
            ui_round_rect(&cv, mx - b - e, my - t - e, mx - a + e, my + t + e, 0, c, 255);
            ui_round_rect(&cv, mx + a - e, my - t - e, mx + b + e, my + t + e, 0, c, 255);
            ui_round_rect(&cv, mx - t - e, my - b - e, mx + t + e, my - a + e, 0, c, 255);
            ui_round_rect(&cv, mx - t - e, my + a - e, mx + t + e, my + b + e, 0, c, 255);
        }
    }
}

static uint64_t map_hash(const int *v, int n) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < n; i++) h = (h ^ (uint64_t)(uint32_t)v[i]) * 1099511628211ull;
    return h | 1;
}

/* the party's ring: a dark rim, gold, dark, a white middle */
static void ring_make(void) {
    enum { N = 96 };
    static uint32_t buf[N * N];
    if (ring_tex) return;
    ring_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, N, N);
    if (!ring_tex) return;
    memset(buf, 0, sizeof buf);
    UiCanvas cv = {buf, N, 0, 0, N, N};
    float c = N / 2.0f, r = N / 2.0f - 1.0f;
    ui_set_straight_alpha(1);
    map_dot(&cv, c, c, r, 0x101830, 255);
    map_dot(&cv, c, c, r * 0.81f, 0xFFE040, 255);
    map_dot(&cv, c, c, r * 0.55f, 0x101830, 255);
    map_dot(&cv, c, c, r * 0.24f, 0xFFFFFF, 255);
    ui_set_straight_alpha(0);
    SDL_UpdateTexture(ring_tex, NULL, buf, N * 4);
    SDL_SetTextureBlendMode(ring_tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(ring_tex, SDL_SCALEMODE_LINEAR);
}

/* the whole map, over everything */
static void map_draw_full(int ow, int oh) {
    if (!worldmap_shown() || !map_fit(ow, oh)) { map_open = 0; return; }   /* (a battle, a window, an event: away) */
    map_clamp();
    int gx = 0, gy = 0, ox, oy, lvl, mag;
    int going = worldmap_going(&gx, &gy);
    int hint_kind = touch_visible() ? 2 : menu_last_pad && pad ? 1 : 0;
    map_view(&ox, &oy, &lvl, &mag);
    int v[] = {(int)worldmap_rev(), map_bw, map_bh, map_zi, ox, oy, map_cursor, (int)map_tx, (int)map_ty, hint_kind, going, gx, gy,
               map_note[0] && SDL_GetTicks() < map_note_until, ui_ready(), cheats_get(CHEAT_NO_BATTLES)};
    uint64_t sig = map_hash(v, (int)(sizeof v / sizeof v[0]));
    if (!map_tex || map_tw != map_bw || map_th != map_bh) {
        if (map_tex) SDL_DestroyTexture(map_tex);
        map_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, map_bw, map_bh);
        if (!map_tex) { map_open = 0; return; }
        SDL_SetTextureScaleMode(map_tex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(map_tex, SDL_BLENDMODE_NONE);
        map_tw = map_bw;
        map_th = map_bh;
        map_sig = 0;
    }
    if (sig != map_sig) {
        map_paint(hint_kind);
        SDL_UpdateTexture(map_tex, NULL, map_buf, map_bw * 4);
        map_sig = sig;
    }
    SDL_FRect all = {0, 0, (float)ow, (float)oh};
    SDL_RenderTexture(renderer, map_tex, NULL, &all);
    int px, py;
    ring_make();
    if (ring_tex && worldmap_party(&px, &py)) {          /* the party: a ring, breathing */
        float bx, by, u = (float)map_bh / 224.0f, k = (float)oh / (float)map_bh;
        map_to_buf((float)px, (float)py, &bx, &by);
        float r = (3.9f + 0.55f * sinf((float)SDL_GetTicks() * 0.006f)) * u * k;
        SDL_FRect d = {bx * (float)ow / (float)map_bw - r, by * k - r, 2 * r, 2 * r};
        SDL_RenderTexture(renderer, ring_tex, NULL, &d);
    }
}

/* the small map, in the top right corner of the game's view */
static void map_draw_mini(void) {
    mini_rect.w = 0;
    if (map_open || !worldmap_shown() || fieldmenu_active() || pic_dst.w <= 0 || pic_fw <= 0 || pic_h <= 0) return;
    float ky = pic_dst.h / (float)pic_h, kx = pic_dst.w / (float)pic_fw;
    int n = (int)(56.0f * ky + 0.5f);
    if (n < 48) n = 48;
    if (n > 448) n = 448;
    int lvl = 1, px = 0, py = 0, gx = 0, gy = 0, W, H;
    for (int l = 2; l <= 4; l++)
        if (abs((n << l) - 1000) < abs((n << lvl) - 1000)) lvl = l;
    if (!worldmap_party(&px, &py)) return;
    worldmap_size(&W, &H);
    int going = worldmap_going(&gx, &gy), phase = (int)(SDL_GetTicks() / 260 % 4);
    int v[] = {(int)worldmap_rev(), n, lvl, px >> lvl, py >> lvl, phase, going, gx, gy};
    uint64_t sig = map_hash(v, (int)(sizeof v / sizeof v[0]));
    if (n != mini_n || !mini_buf) {
        free(mini_buf);
        mini_buf = malloc((size_t)n * (size_t)n * 4);
        mini_n = n;
        mini_sig = 0;
        if (!mini_buf) return;
    }
    if (!mini_tex || mini_tn != n) {
        if (mini_tex) SDL_DestroyTexture(mini_tex);
        mini_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, n, n);
        if (!mini_tex) return;
        SDL_SetTextureScaleMode(mini_tex, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(mini_tex, SDL_BLENDMODE_BLEND);
        mini_tn = n;
        mini_sig = 0;
    }
    if (sig != mini_sig) {
        int ox = (px >> lvl) - n / 2, oy = (py >> lvl) - n / 2;
        worldmap_render(mini_buf, n, n, n, ox, oy, lvl, 1, 3);
        UiCanvas cv = {mini_buf, n, 0, 0, n, n};
        float u = (float)n / 56.0f, mid = (float)(n / 2);
        WorldmapPlace pl[48];
        int np = worldmap_places(pl, 48);
        for (int i = 0; i < np; i++) {                                /* the places: dots */
            int dx = pl[i].x - px, dy = pl[i].y - py;
            if (worldmap_wraps()) { if (dx > W / 2) dx -= W; else if (dx < -W / 2) dx += W; }
            if (worldmap_wraps_y()) { if (dy > H / 2) dy -= H; else if (dy < -H / 2) dy += H; }
            float bx = mid + (float)dx / (float)(1 << lvl), by = mid + (float)dy / (float)(1 << lvl);
            if (bx < 2 * u || by < 2 * u || bx > (float)n - 2 * u || by > (float)n - 2 * u) continue;
            map_dot(&cv, bx, by, 1.5f * u, 0x101830, 255);
            map_dot(&cv, bx, by, 0.9f * u, 0xFFE08A, 255);
        }
        if (going) {                                                  /* where the party is walking to: there, or at the edge that way */
            int dx = gx - px, dy = gy - py;
            if (worldmap_wraps()) { if (dx > W / 2) dx -= W; else if (dx < -W / 2) dx += W; }
            if (worldmap_wraps_y()) { if (dy > H / 2) dy -= H; else if (dy < -H / 2) dy += H; }
            float bx = (float)dx / (float)(1 << lvl), by = (float)dy / (float)(1 << lvl), lim = mid - 3.5f * u;
            float m = fmaxf(fabsf(bx), fabsf(by));
            if (m > lim) { bx *= lim / m; by *= lim / m; }
            map_dot(&cv, mid + bx, mid + by, 2.0f * u, 0x101830, 255);
            map_dot(&cv, mid + bx, mid + by, 1.3f * u, 0xFF6048, 255);
        }
        float r = (phase == 3 ? 1.9f : 1.5f + 0.2f * (float)phase) * u;   /* the party */
        map_dot(&cv, mid, mid, r + 0.8f * u, 0x101830, 255);
        map_dot(&cv, mid, mid, r, 0xFFE040, 255);
        ui_round_frame(&cv, 0, 0, (float)n, (float)n, 3.0f * u, 1.3f * u, 0x101830, 255);
        ui_round_frame(&cv, 0.8f * u, 0.8f * u, (float)n - 0.8f * u, (float)n - 0.8f * u, 2.4f * u, 0.7f * u, 0xC8D0F0, 255);
        int rr = (int)(3.0f * u);                                     /* the corners outside the frame: clear */
        for (int j = 0; j < rr; j++)
            for (int i = 0; i < rr; i++) {
                float dx = (float)(rr - i) - 0.5f, dy = (float)(rr - j) - 0.5f;
                if (dx * dx + dy * dy <= (float)(rr * rr)) continue;
                mini_buf[j * n + i] = mini_buf[j * n + (n - 1 - i)] = 0;
                mini_buf[(n - 1 - j) * n + i] = mini_buf[(n - 1 - j) * n + (n - 1 - i)] = 0;
            }
        SDL_UpdateTexture(mini_tex, NULL, mini_buf, n * 4);
        mini_sig = sig;
    }
    float x1 = pic_dst.x + (float)(pic_pm + pic_w) * kx - 5.0f * ky, y0 = pic_dst.y + 5.0f * ky;
    mini_rect = (SDL_FRect){floorf(x1 - (float)n), floorf(y0), (float)n, (float)n};
    SDL_SetTextureAlphaMod(mini_tex, 236);
    SDL_RenderTexture(renderer, mini_tex, NULL, &mini_rect);
}

/* held keys and the pad steer the whole map: about a screen a second */
static void map_tick(void) {
    int dx = held(IN_RIGHT) - held(IN_LEFT), dy = held(IN_DOWN) - held(IN_UP);
    if (!dx && !dy) return;
    map_cursor = 1;
    int W, H;
    worldmap_size(&W, &H);
    float step = (float)map_bh * 0.016f / map_scale_of(map_zi);
    map_tx += (float)dx * step;
    map_ty += (float)dy * step;
    /* the cross first, on the map; then the view, brought along once the cross is near its edge */
    int rnd = map_round();
    if (rnd & 1) { map_tx = fmodf(map_tx, (float)W); if (map_tx < 0) map_tx += (float)W; }
    else if (W > 0) map_tx = map_tx < 0 ? 0 : map_tx > (float)W ? (float)W : map_tx;
    if (rnd & 2) { map_ty = fmodf(map_ty, (float)H); if (map_ty < 0) map_ty += (float)H; }
    else if (H > 0) map_ty = map_ty < 0 ? 0 : map_ty > (float)H ? (float)H : map_ty;
    float sc = map_scale_of(map_zi), mx = (float)map_bw / sc / 2 * 0.7f, my = (float)map_bh / sc / 2 * 0.7f;
    float ax = map_near(map_cx, map_tx, rnd & 1, (float)W), ay = map_near(map_cy, map_ty, rnd & 2, (float)H);
    if (ax > mx) map_cx += ax - mx;
    else if (ax < -mx) map_cx += ax + mx;
    if (ay > my) map_cy += ay - my;
    else if (ay < -my) map_cy += ay + my;
    map_clamp();
}

/* An event while the whole map is up. 1: the map took it. */
static int map_event(const SDL_Event *e, int ow, int oh) {
    float rx, ry;
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: {
        SDL_Scancode sc = e->key.scancode;
        if (e->key.key == SDLK_F11 || e->key.key == SDLK_F12) return 0;
        touch_hide();
        menu_last_pad = 0;
        if (sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_BACKSPACE || sc == SDL_SCANCODE_AC_BACK || is_key(sc, IN_B)
            || is_key(sc, IN_MAP)) {
            if (!e->key.repeat) map_open = 0;
        } else if (is_key(sc, IN_ENCOUNTERS)) {          /* random battles off, or on again: here too */
            if (!e->key.repeat) toggle_encounters();
        } else if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER || sc == SDL_SCANCODE_SPACE || is_key(sc, IN_C)
                   || is_key(sc, IN_START)) {
            if (!e->key.repeat) map_walk(map_tx, map_ty);
        } else if (sc == SDL_SCANCODE_EQUALS || sc == SDL_SCANCODE_KP_PLUS || sc == SDL_SCANCODE_PAGEUP) {
            map_zoom(1, (float)(map_bw / 2), (float)(map_bh / 2));
        } else if (sc == SDL_SCANCODE_MINUS || sc == SDL_SCANCODE_KP_MINUS || sc == SDL_SCANCODE_PAGEDOWN) {
            map_zoom(-1, (float)(map_bw / 2), (float)(map_bh / 2));
        }
        return 1;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        float y = e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e->wheel.y : e->wheel.y;
        if (y == 0.0f || ow <= 0 || oh <= 0) return 1;
        SDL_RenderCoordinatesFromWindow(renderer, e->wheel.mouse_x, e->wheel.mouse_y, &rx, &ry);
        map_cursor = 0;
        map_zoom(y > 0 ? 1 : -1, rx * (float)map_bw / (float)ow, ry * (float)map_bh / (float)oh);
        return 1;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        menu_last_pad = 0;
        if (e->button.button == SDL_BUTTON_RIGHT) { map_open = 0; return 1; }
        if (e->button.button != SDL_BUTTON_LEFT) return 1;
        SDL_RenderCoordinatesFromWindow(renderer, e->button.x, e->button.y, &rx, &ry);
        map_drag = 1;
        map_dragged = 0;
        map_drag_x = rx;
        map_drag_y = ry;
        map_cursor = 0;
        return 1;
    case SDL_EVENT_MOUSE_MOTION:
        if (!map_drag || !(e->motion.state & SDL_BUTTON_LMASK) || ow <= 0) return 1;
        SDL_RenderCoordinatesFromWindow(renderer, e->motion.x, e->motion.y, &rx, &ry);
        if (!map_dragged && fabsf(rx - map_drag_x) + fabsf(ry - map_drag_y) < 5.0f) return 1;
        map_dragged = 1;
        map_cx -= (rx - map_drag_x) * (float)map_bw / (float)ow / map_scale_of(map_zi);
        map_cy -= (ry - map_drag_y) * (float)map_bh / (float)oh / map_scale_of(map_zi);
        map_drag_x = rx;
        map_drag_y = ry;
        map_clamp();
        return 1;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button != SDL_BUTTON_LEFT || !map_drag) return 1;
        map_drag = 0;
        SDL_RenderCoordinatesFromWindow(renderer, e->button.x, e->button.y, &rx, &ry);
        if (!map_dragged) map_click(rx, ry, ow, oh);
        return 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        SDL_GamepadButton b = (SDL_GamepadButton)e->gbutton.button;
        touch_hide();
        menu_last_pad = 1;
        map_cursor = 1;
        if (b == pad_of[IN_B] || b == pad_of[IN_MAP] || b == SDL_GAMEPAD_BUTTON_BACK || b == SDL_GAMEPAD_BUTTON_GUIDE) map_open = 0;
        else if (b == pad_of[IN_C] || b == pad_of[IN_START]) map_walk(map_tx, map_ty);
        else if (b == pad_of[IN_ENCOUNTERS]) toggle_encounters();
        else if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) map_zoom(-1, (float)(map_bw / 2), (float)(map_bh / 2));
        else if (b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) map_zoom(1, (float)(map_bw / 2), (float)(map_bh / 2));
        return 1;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return 1;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: {                    /* a finger drags it or taps a place; two pinch */
        float x = e->tfinger.x * (float)ow, y = e->tfinger.y * (float)oh;
        int k = -1, other;
        for (int i = 0; i < 2; i++)
            if (map_finger[i].used && map_finger[i].id == e->tfinger.fingerID) k = i;
        if (e->type == SDL_EVENT_FINGER_DOWN) {
            if (k < 0) k = !map_finger[0].used ? 0 : !map_finger[1].used ? 1 : -1;
            if (k < 0) return 1;
            other = map_finger[1 - k].used;
            map_finger[k].used = 1;
            map_finger[k].id = e->tfinger.fingerID;
            map_finger[k].x = x;
            map_finger[k].y = y;
            map_cursor = 0;
            map_dragged = other;                          /* (a second finger: no tap) */
            map_drag_x = x;
            map_drag_y = y;
            if (other) map_pinch = hypotf(map_finger[0].x - map_finger[1].x, map_finger[0].y - map_finger[1].y);
            return 1;
        }
        if (k < 0) {                                      /* not the map's finger: one that was down before it opened */
            float tx, ty;
            if (e->type != SDL_EVENT_FINGER_MOTION) touch_event(e, ow, oh, &tx, &ty);
            return 1;
        }
        other = map_finger[1 - k].used;
        if (e->type == SDL_EVENT_FINGER_MOTION) {
            if (other) {                                  /* a pinch: a step each time the fingers' distance grows or shrinks by a third */
                map_finger[k].x = x;
                map_finger[k].y = y;
                float d = hypotf(map_finger[0].x - map_finger[1].x, map_finger[0].y - map_finger[1].y);
                float mx = (map_finger[0].x + map_finger[1].x) / 2 * (float)map_bw / (float)ow;
                float my = (map_finger[0].y + map_finger[1].y) / 2 * (float)map_bh / (float)oh;
                if (map_pinch > 1.0f && d > map_pinch * 1.33f) { map_zoom(1, mx, my); map_pinch = d; }
                else if (d > 1.0f && d < map_pinch / 1.33f) { map_zoom(-1, mx, my); map_pinch = d; }
                map_dragged = 1;
                return 1;
            }
            if (!map_dragged && fabsf(x - map_drag_x) + fabsf(y - map_drag_y) < 12.0f) return 1;
            map_dragged = 1;
            map_cx -= (x - map_finger[k].x) * (float)map_bw / (float)ow / map_scale_of(map_zi);
            map_cy -= (y - map_finger[k].y) * (float)map_bh / (float)oh / map_scale_of(map_zi);
            map_finger[k].x = x;
            map_finger[k].y = y;
            map_clamp();
            return 1;
        }
        map_finger[k].used = 0;                           /* up */
        if (e->type == SDL_EVENT_FINGER_UP && !other && !map_dragged) map_click(x, y, ow, oh);
        return 1;
    }
    default:
        return 0;
    }
}

/* a click or a tap at (rx, ry) in render pixels: the system menu, the battle
 * menus, or a walk (walkto.h) */
static void click_at(float rx, float ry, int right) {
    if (menu_is_open()) {
        if (right) menu_input(0, 0, 0, 0, 0, 1);
        else menu_tap(rx, ry);
        return;
    }
    if (!right && !paused && mini_rect.w > 0 && rx >= mini_rect.x && ry >= mini_rect.y && rx < mini_rect.x + mini_rect.w
        && ry < mini_rect.y + mini_rect.h) {       /* the small world map: the whole one */
        map_show(0);
        return;
    }
    if (paused || !walkto_enabled() || pic_dst.w <= 0) return;
    float gx = (rx - pic_dst.x) / pic_dst.w * (float)pic_fw - (float)pic_pm;   /* the game's frame pixels */
    float gy = (ry - pic_dst.y) / pic_dst.h * (float)pic_h;
    if (fieldmenu_active()) {                      /* the field menu, a shop, a chest: pick, C, or back */
        fieldmenu_click(gx + (float)pic_pm, gy, right);
        return;
    }
    if (battleui_active()) {                       /* the battle menus: pick, or back */
        battleui_click(gx, gy, right);
        return;
    }
    if (right) {                                   /* stop walking; with text up, B */
        if (!walkto_active()) walkto_click_button(1);
        worldmap_stop();
        walkto_cancel();
        return;
    }
    if (walkto_click_button(0)) return;            /* text up: C, next */
    worldmap_stop();                               /* (a walk across the world: this click's instead) */
    if (gx < 0 || gy < 0 || gx >= (float)pic_w || gy >= (float)pic_h) return;   /* off the picture, or a panel */
    int cx, cy, slot;
    if (fpview_active()) {
        if (fpview_pick(gx, gy, pic_w, pic_h, &cx, &cy, &slot)) walkto_go(cx, cy, slot);
    } else walkto_click_screen((int)gx + vdp_view_x0, (int)gy);
}

static uint8_t touch_prev;                         /* the on-screen buttons last time, for the menu's presses */

static void handle_events(const uint32_t *pixels, int w, int h) {
    SDL_Event e;
    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    while (SDL_PollEvent(&e)) {
        switch (e.type) {                                /* someone there (the launcher's idle film waits on it) */
        case SDL_EVENT_KEY_DOWN: case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_MOTION: case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_FINGER_DOWN: case SDL_EVENT_TEXT_INPUT:
            input_at = SDL_GetTicks();
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (e.gaxis.value > 8000 || e.gaxis.value < -8000) input_at = SDL_GetTicks();
            break;
        default:
            break;
        }
        if (bind_event(&e)) continue;                    /* a new key or button for the Buttons page */
        if (map_open && !menu_is_open() && map_event(&e, ow, oh)) continue;   /* the world map takes them */
        if (touch_editing()) {                           /* the on-screen buttons being arranged: the mouse drags too */
            float rx, ry;
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                if (e.button.button == SDL_BUTTON_LEFT && e.button.which != SDL_TOUCH_MOUSEID) {
                    SDL_RenderCoordinatesFromWindow(renderer, e.button.x, e.button.y, &rx, &ry);
                    touch_edit_pointer(e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? 0 : 2, rx, ry, ow, oh);
                }
                continue;
            }
            if (e.type == SDL_EVENT_MOUSE_MOTION) {
                if (e.motion.which != SDL_TOUCH_MOUSEID) {
                    SDL_RenderCoordinatesFromWindow(renderer, e.motion.x, e.motion.y, &rx, &ry);
                    touch_edit_pointer(1, rx, ry, ow, oh);
                }
                continue;
            }
            if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {   /* any key or button: done */
                if (e.type != SDL_EVENT_KEY_DOWN || !e.key.repeat) touch_arrange_end();
                continue;
            }
        }
        switch (e.type) {
        case SDL_EVENT_QUIT:
            quit(0);
            break;
        case SDL_EVENT_KEY_DOWN: {
            SDL_Scancode sc = e.key.scancode;
            touch_hide();                                /* keys in use: the on-screen pad goes */
            menu_last_pad = 0;
            if (e.key.key == SDLK_F11 && !e.key.repeat) {   /* fullscreen, menus or not */
                int fs = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
                SDL_SetWindowFullscreen(window, fs);
                save_setting_int("video.fullscreen", fs);
                break;
            }
            if (menu_is_open()) {                        /* the menu takes the keyboard */
                if (in_launcher && menu_screen == MENU_LAUNCHER && sc == SDL_SCANCODE_M && !lang_open) {
                    if (!e.key.repeat) launcher_music_toggle();
                    break;
                }
                if (in_launcher && menu_screen == MENU_LAUNCHER && sc == SDL_SCANCODE_L) {   /* the list of languages */
                    if (!e.key.repeat) lang_list(!lang_open);
                    break;
                }
                if (menu_screen == MENU_MODS_LIST && sc == SDL_SCANCODE_DELETE) {   /* Mods: the row's mod, deleted */
                    if (!e.key.repeat) mods_delete(menu_sel);
                    break;
                }
                if (buttons_page() && sc == SDL_SCANCODE_DELETE) {   /* the Buttons page: the highlighted one left without */
                    if (!e.key.repeat) bind_clear();
                    break;
                }
                if (menu_screen == MENU_JUKEBOX && sc == SDL_SCANCODE_L) {   /* the highlighted song: the launcher's */
                    if (!e.key.repeat) jukebox_set_launcher(menu_sel);
                    break;
                }
                if (in_launcher && menu_screen == MENU_LAUNCHER && sc == SDL_SCANCODE_D && menu_sel != L_MODE && menu_sel != L_CART && !lang_open) {   /* (on a switch: Right) */
                    if (!e.key.repeat) open_discord();
                    break;
                }
                if (sc == SDL_SCANCODE_TAB || sc == SDL_SCANCODE_PAGEDOWN || sc == SDL_SCANCODE_PAGEUP) {
                    if (!e.key.repeat || sc != SDL_SCANCODE_TAB)    /* settings pages */
                        menu_turn_page(sc == SDL_SCANCODE_PAGEUP || (sc == SDL_SCANCODE_TAB && (e.key.mod & SDL_KMOD_SHIFT)) ? -1 : 1);
                    break;
                }
                int ok = sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER || sc == SDL_SCANCODE_SPACE
                         || is_key(sc, IN_C) || is_key(sc, IN_START);
                int back = sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_BACKSPACE || sc == SDL_SCANCODE_AC_BACK
                           || is_key(sc, IN_B);
                menu_input(sc == SDL_SCANCODE_UP || dir_key(sc, IN_UP), sc == SDL_SCANCODE_DOWN || dir_key(sc, IN_DOWN),
                           sc == SDL_SCANCODE_LEFT || dir_key(sc, IN_LEFT), sc == SDL_SCANCODE_RIGHT || dir_key(sc, IN_RIGHT),
                           ok && !e.key.repeat, back && !e.key.repeat);
                break;
            }
            if (e.key.repeat) break;
            if (e.key.key == SDLK_ESCAPE || e.key.key == SDLK_AC_BACK) { menu_open(); break; }   /* Android: Back */
            if (e.key.key == SDLK_F12) {
                if (depth_shown) screenshot_any(depth_pixels, depth_tex_w, depth_tex_h, depth_tex_w);
                else screenshot_any(pixels, w, h, VDP_MAX_W);
            }
            if (e.key.key == SDLK_F10) paused = !paused;
            if (is_key(sc, IN_REWIND) && !in_launcher) rewind_button(1, 0);
            if (is_key(sc, IN_AUTO) && !in_launcher) toggle_auto_text();
            if (is_key(sc, IN_ENCOUNTERS) && !in_launcher) toggle_encounters();
            if (is_key(sc, IN_MAP) && !in_launcher) map_toggle();
            if (templates_key(sc) && templates_ready()) macro_menu_open();   /* the Macros screen: the ready-made ones */
            if (e.key.key == SDLK_F9) cycle_battle_depth();
            if (e.key.key == SDLK_F8) cycle_battle_fog();
            break;
        }
        case SDL_EVENT_KEY_UP:                           /* the rewind button let go: a quick rewind, if it was quick */
            if (is_key(e.key.scancode, IN_REWIND)) rewind_button(0, 0);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if ((SDL_GamepadButton)e.gbutton.button == pad_of[IN_REWIND]) rewind_button(0, 1);
            break;
        case SDL_EVENT_MOUSE_WHEEL:                      /* the field menu: the cursor a row on, or back */
            if (!menu_is_open() && !paused && walkto_enabled() && fieldmenu_active() && e.wheel.y != 0.0f)
                fieldmenu_wheel(e.wheel.y < 0.0f);
            if (menu_is_open()) menu_wheel(e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            SDL_GamepadButton b = (SDL_GamepadButton)e.gbutton.button;
            touch_hide();                                /* a gamepad in use: the on-screen pad goes */
            menu_last_pad = 1;
            if (b == SDL_GAMEPAD_BUTTON_BACK || b == SDL_GAMEPAD_BUTTON_GUIDE) {   /* Select/Back opens it */
                if (in_launcher) menu_input(0, 0, 0, 0, 0, 1);
                else if (menu_is_open()) menu_close();
                else menu_open();
                break;
            }
            if (!menu_is_open()) {
                if (b == templates_pad() && templates_ready()) { macro_menu_open(); break; }   /* (the Macros screen's) */
                if (b == pad_of[IN_REWIND] && !in_launcher) rewind_button(1, 1);
                if (b == pad_of[IN_AUTO] && !in_launcher) toggle_auto_text();
                if (b == pad_of[IN_ENCOUNTERS] && !in_launcher) toggle_encounters();
                if (b == pad_of[IN_MAP] && !in_launcher) map_toggle();
                break;
            }
            if (menu_screen == MENU_MODS_LIST && b == pad_third()) {   /* Mods: the row's mod, deleted */
                mods_delete(menu_sel);
                break;
            }
            if (buttons_page() && b == pad_third()) {        /* the Buttons page: the highlighted one left without */
                bind_clear();
                break;
            }
            if (menu_screen == MENU_JUKEBOX && b == pad_third()) {   /* the highlighted song: the launcher's */
                jukebox_set_launcher(menu_sel);
                break;
            }
            if (in_launcher && menu_screen == MENU_LAUNCHER && b == pad_third() && !lang_open) {   /* the launcher's music */
                launcher_music_toggle();
                break;
            }
            if (in_launcher && menu_screen == MENU_LAUNCHER
                && (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) {   /* the languages */
                lang_list(!lang_open);
                break;
            }
            if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {   /* settings pages */
                menu_turn_page(b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER ? 1 : -1);
                break;
            }
            menu_input(b == SDL_GAMEPAD_BUTTON_DPAD_UP, b == SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                       b == SDL_GAMEPAD_BUTTON_DPAD_LEFT, b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
                       b == pad_of[IN_C] || b == pad_of[IN_START], b == pad_of[IN_B]);
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {                /* click to walk (walkto.h), the menus */
            if (e.button.button != SDL_BUTTON_LEFT && e.button.button != SDL_BUTTON_RIGHT) break;
            float rx, ry;
            menu_last_pad = 0;
            slider_drag = -1;                              /* a press on a slider starts a drag again */
            SDL_RenderCoordinatesFromWindow(renderer, e.button.x, e.button.y, &rx, &ry);
            click_at(rx, ry, e.button.button == SDL_BUTTON_RIGHT);
            break;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {              /* the left stick steers the menus too */
            static int stick[2];                           /* each axis: -1, 0 or 1, with some hysteresis */
            int axis = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? 0 : e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY ? 1 : -1;
            if (axis < 0) break;
            int v = e.gaxis.value, now = v > 20000 ? 1 : v < -20000 ? -1 : abs(v) < 12000 ? 0 : stick[axis];
            if (now == stick[axis]) break;
            stick[axis] = now;
            if (!now || !menu_is_open()) break;
            menu_last_pad = 1;
            if (axis == 0) menu_input(0, 0, now < 0, now > 0, 0, 0);
            else menu_input(now < 0, now > 0, 0, 0, 0, 0);
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:                       /* the menu: the line under the mouse; a knob dragged */
            if (menu_is_open() && e.motion.which != SDL_TOUCH_MOUSEID) {
                float rx, ry;
                SDL_RenderCoordinatesFromWindow(renderer, e.motion.x, e.motion.y, &rx, &ry);
                if (slider_drag >= 0 && (e.motion.state & SDL_BUTTON_LMASK)) slider_drag_to(rx);
                else menu_hover(rx, ry);
            } else if (!paused && walkto_enabled() && battleui_active() && pic_dst.w > 0
                       && e.motion.which != SDL_TOUCH_MOUSEID) {   /* the battle menus: the entry under the mouse */
                float rx, ry;
                SDL_RenderCoordinatesFromWindow(renderer, e.motion.x, e.motion.y, &rx, &ry);
                battleui_hover((rx - pic_dst.x) / pic_dst.w * (float)pic_fw - (float)pic_pm,
                               (ry - pic_dst.y) / pic_dst.h * (float)pic_h);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.button == SDL_BUTTON_LEFT) slider_drag = -1;
            break;
        case SDL_EVENT_RENDER_TARGETS_RESET:               /* (what the textures hold may be lost) */
            depth_on_card = NULL;
            menu_on_card = 0;
            menu_drawn = 0;
            break;
        case SDL_EVENT_RENDER_DEVICE_RESET:                /* every texture lost (phones): made again */
            if (menu_tex) SDL_DestroyTexture(menu_tex);
            if (texture) SDL_DestroyTexture(texture);
            if (depth_texture) SDL_DestroyTexture(depth_texture);
            if (mid_tex) SDL_DestroyTexture(mid_tex);
            if (emblem_tex) SDL_DestroyTexture(emblem_tex);
            if (halo_tex) SDL_DestroyTexture(halo_tex);
            if (logo_tex) SDL_DestroyTexture(logo_tex);
            if (logo_glow_tex) SDL_DestroyTexture(logo_glow_tex);
            if (mote_tex) SDL_DestroyTexture(mote_tex);
            menu_tex = texture = depth_texture = mid_tex = emblem_tex = halo_tex = logo_tex = logo_glow_tex = mote_tex = NULL;
            menu_tex_w = tex_w = depth_tex_w = emblem_n = logo_tw = 0;
            map_textures_lost();
            note_lost();
            mwlogo_lost();
            break;
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED: {                  /* the on-screen pad; a tap elsewhere clicks */
            float tx, ty;
            if (touch_event(&e, ow, oh, &tx, &ty)) click_at(tx, ty, 0);
            break;
        }
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!pad) {
                pad = SDL_OpenGamepad(e.gdevice.which);
                if (pad) SDL_Log("gamepad: %s (rumble: %s)", SDL_GetGamepadName(pad), pad_rumbles() ? "yes" : "no");
            }
            touch_hide();
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) { SDL_CloseGamepad(pad); pad = NULL; }
            break;
        }
    }
    if (touch_edit_take_done()) touch_arrange_end();     /* arranging them: Done */
    switch (touch_take_rewind()) {                       /* two fingers: the rewind button, tapped or held */
    case 1: if (!menu_is_open() && !map_open && !in_launcher) rewind_now(); break;
    case 2: if (!menu_is_open() && !map_open && !in_launcher) rewind_menu_open(); break;
    }
    /* the on-screen buttons: the menu key, and presses that steer the menu */
    if (touch_take_menu()) {
        if (menu_is_open()) menu_input(0, 0, 0, 0, 0, 1);
        else menu_open();
    }
    uint8_t tp = touch_pad(), pressed = tp & (uint8_t)~touch_prev;
    touch_prev = tp;
    if (menu_is_open() && pressed)
        menu_input(pressed & PAD_UP, pressed & PAD_DOWN, pressed & PAD_LEFT, pressed & PAD_RIGHT,
                   pressed & (PAD_C | PAD_START), pressed & PAD_B);
    if (menu_is_open()) menu_pad_repeat();
}

/* testing: --menu-script STEPS, one step per pass of the menu's loop: a key
 * by SDL name ("Down", "Tab", "Shift+Tab", "Return", "Escape"), click:X:Y and
 * move:X:Y (render pixels), wheel:N (notches, + up), pad:BUTTON (SDL's name, e.g. rightshoulder),
 * shot:FILE.bmp; then the program ends */
static void menu_script_step(void) {
    static const char *p;
    if (!p) p = test_menu_script;
    if (!*p) quit(0);
    menu_script_passes++;
    char tok[300];
    size_t n = strcspn(p, ",");
    snprintf(tok, sizeof tok, "%.*s", (int)n, p);
    p += n + (p[n] == ',');
    script_do(tok);
}

/* one step of a test script (--menu-script, --events) */
static void script_do(const char *tok) {
    static char shot_path[300];
    SDL_Event e;
    SDL_zero(e);
    float x, y;
    if (!strcmp(tok, "quit")) {
        quit(0);
    } else if (!strncmp(tok, "shot:", 5)) {
        snprintf(shot_path, sizeof shot_path, "%s", tok + 5);
        test_shot = shot_path;
    } else if (sscanf(tok, "click:%f:%f", &x, &y) == 2) {
        e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.down = true;
        e.button.windowID = SDL_GetWindowID(window);
        SDL_RenderCoordinatesToWindow(renderer, x, y, &e.button.x, &e.button.y);
        SDL_PushEvent(&e);
        if (map_open) {                              /* (the world map takes a click when the button comes up) */
            e.type = SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.down = false;
            SDL_PushEvent(&e);
        }
    } else if (sscanf(tok, "wheel:%f", &y) == 1) {      /* the mouse wheel, notches (+ up) */
        e.type = SDL_EVENT_MOUSE_WHEEL;
        e.wheel.windowID = SDL_GetWindowID(window);
        e.wheel.y = y;
        e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
        SDL_PushEvent(&e);
    } else if (sscanf(tok, "move:%f:%f", &x, &y) == 2) {
        e.type = SDL_EVENT_MOUSE_MOTION;
        e.motion.windowID = SDL_GetWindowID(window);
        SDL_RenderCoordinatesToWindow(renderer, x, y, &e.motion.x, &e.motion.y);
        SDL_PushEvent(&e);
    } else if (!strncmp(tok, "finger:", 7)) {          /* finger:N:down|move|up:X:Y (render pixels): a touch */
        int id = 0, ow = 0, oh = 0;
        char ph[8] = "";
        if (sscanf(tok + 7, "%d:%7[a-z]:%f:%f", &id, ph, &x, &y) == 4 && SDL_GetRenderOutputSize(renderer, &ow, &oh) && ow && oh) {
            e.type = ph[0] == 'd' ? SDL_EVENT_FINGER_DOWN : ph[0] == 'm' ? SDL_EVENT_FINGER_MOTION : SDL_EVENT_FINGER_UP;
            e.tfinger.touchID = 1;
            e.tfinger.fingerID = (SDL_FingerID)(id + 1);
            e.tfinger.x = x / (float)ow;
            e.tfinger.y = y / (float)oh;
            e.tfinger.windowID = SDL_GetWindowID(window);
            SDL_PushEvent(&e);
        }
    } else if (!strncmp(tok, "pad:", 4)) {             /* a gamepad button by SDL name (with --test-rumble's pad) */
        e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        e.gbutton.which = pad ? SDL_GetGamepadID(pad) : 0;
        e.gbutton.button = (Uint8)SDL_GetGamepadButtonFromString(tok + 4);
        e.gbutton.down = true;
        SDL_PushEvent(&e);
    } else if (!strncmp(tok, "up:", 3)) {               /* up:KEY: the key let go (the rewind button's tap) */
        e.type = SDL_EVENT_KEY_UP;
        e.key.scancode = SDL_GetScancodeFromName(tok + 3);
        e.key.key = SDL_GetKeyFromScancode(e.key.scancode, SDL_KMOD_NONE, false);
        e.key.windowID = SDL_GetWindowID(window);
        SDL_PushEvent(&e);
    } else {
        int shift = !strncmp(tok, "Shift+", 6);
        SDL_Scancode sc = SDL_GetScancodeFromName(shift ? tok + 6 : tok);
        e.type = SDL_EVENT_KEY_DOWN;
        e.key.scancode = sc;
        e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
        e.key.mod = shift ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
        e.key.down = true;
        e.key.windowID = SDL_GetWindowID(window);
        if (sc == SDL_SCANCODE_UNKNOWN) SDL_Log("menu script: no key %s", tok);
        else SDL_PushEvent(&e);
    }
}

/* the Boss Arena's fight: its save in the cartridge's place (in memory only), through the title
 * unseen, then the fight (arena.c) */
static void arena_load(int i) {
    static uint8_t cart[ARENA_CART_SIZE];
    arena_make_cart(i, cart);
    memset(bus_sram, 0, sizeof bus_sram);
    bus_sram_import(cart, sizeof cart);
    bus_sram_dirty = 0;
    savepages_continue(0);
    arena_begin(i);
    autosave_reset();
    SDL_Log("arena: %s", arena_boss(i) ? arena_boss(i)->name : "?");
}
/* each frame of an arena session: a fight won or lost brings the list back (its time noted); one
 * chosen there starts the console over from its first frame, with that fight's save */
static void arena_watch(void) {
    static int was = ARENA_OFF;
    int s = arena_state();
    if (s != was && s == ARENA_FIGHTING) SDL_Log("arena: the fight on at frame %llu", (unsigned long long)frame_count);
    if (s != was && (s == ARENA_WON || s == ARENA_LOST)) {
        int i = arena_current();
        arena_result = s;
        arena_result_boss = i;
        arena_result_secs = (arena_fight_frames() + 30) / 60;
        if (arena_result_secs < 1) arena_result_secs = 1;
        if (s == ARENA_WON && (arena_best(i) == 0 || arena_result_secs < arena_best(i))) arena_set_best(i, arena_result_secs);
        boss_macros_keep(i, arena_fight_macros());   /* (as last fought: set in battle too) */
        SDL_Log("arena: %s %s in %d s (frame %llu)", arena_boss(i) ? arena_boss(i)->name : "?",
                s == ARENA_WON ? "won" : "lost", arena_result_secs, (unsigned long long)frame_count);
        rumble_off();
        audio_rest();
        arena_enter();
    }
    was = s;
    if (arena_scanning) {
        if (s == ARENA_CAPTURED || s == ARENA_WON || s == ARENA_LOST) {
            int i = arena_current();
            if (s == ARENA_CAPTURED) arena_pic_store(i);
            else if (i >= 0 && i < ARENA_MAX) arena_pic_state[i] = -2;   /* (it didn't wait at its menu) */
            arena_scan_done++;
            int next = arena_next_missing(i + 1);
            rewind_restart();
            if (next >= 0) arena_load(next);
            else {                                   /* all gathered: the fight that was chosen */
                SDL_Log("arena: %d pictures gathered", arena_scan_done);
                arena_scanning = 0;
                arena_set_scan(0);
                arena_load(launch_arena);
            }
            was = ARENA_LOADING;
        }
        return;
    }
    if (arena_go >= 0 && !menu_is_open()) {
        int i = arena_go;
        arena_go = -1;
        wave_stop();                                 /* (from Wave Mode: the Boss Arena's again) */
        wave_mode = 0;
        arena_result = -1;
        rewind_restart();                            /* the console as it started, after this frame */
        arena_load(i);
        was = ARENA_LOADING;
    }
}

/* Wave Mode's run: its first node's save (made by wave_make_cart), Continued unseen */
static void wave_load_first(void) {
    static uint8_t cart[ARENA_CART_SIZE];
    if (!arena_faces && rom_ready) arena_faces = ui_portraits_init() > 0;   /* (for its card) */
    arena_begin(-1);                                 /* (no boss fight) */
    wave_mode = 1;
    wave_make_cart(cart);
    memset(bus_sram, 0, sizeof bus_sram);
    bus_sram_import(cart, sizeof cart);
    bus_sram_dirty = 0;
    savepages_continue(0);
    wave_begin();
    autosave_reset();
    wave_card_t = 0;
    wave_result = -1;
    SDL_Log("wave: %s", wave_run(wave_current()) ? wave_run(wave_current())->name : "?");
}
/* each frame of a Wave Mode session: the next map (the game as it is, saved at its door, Continued
 * after the console starts over), a run over (its record; how it went), a run chosen */
static void wave_watch(void) {
    static int was = WAVE_OFF;
    int s = wave_state();
    if (s != was && s == WAVE_FIGHTING)
        SDL_Log("wave: battle %d at frame %llu", wave_node() + 1, (unsigned long long)frame_count);
    if (s == WAVE_RELOAD) {
        static uint8_t cart[ARENA_CART_SIZE];
        wave_make_reload_cart(cart);                 /* (from RAM: before the console starts over) */
        rewind_restart();
        memset(bus_sram, 0, sizeof bus_sram);
        bus_sram_import(cart, sizeof cart);
        bus_sram_dirty = 0;
        savepages_continue(0);
        wave_begin();
        wave_card_t = 0;
        s = wave_state();
        SDL_Log("wave: on to %s", wave_run(wave_current())->node[wave_node()].place);
    }
    if (s != was && (s == WAVE_CLEARED || s == WAVE_LOST)) {
        wave_result = s;
        wave_result_run = wave_current();
        wave_result_node = wave_node();
        wave_result_frames = wave_time();
        wave_result_n = wave_party(wave_result_ids);
        wave_result_fell = wave_fell();
        wave_result_best = s == WAVE_CLEARED && wave_record_add(wave_result_run, wave_result_frames, wave_result_ids,
                                                                wave_result_n, wave_result_fell);
        SDL_Log("wave: %s %s, %u frames in battle, fell %02X", wave_run(wave_result_run)->name,
                s == WAVE_CLEARED ? "cleared" : "lost", (unsigned)wave_result_frames, wave_result_fell);
        rumble_off();
        audio_rest();
        wave_result_enter();
    }
    if (wave_staging()) wave_card_t = 0;
    else if (wave_card_t < 1000) wave_card_t++;
    was = s;
    if (wave_go && !menu_is_open()) {                /* a run chosen in the game: the console starts over */
        wave_go = 0;
        arena_result = -1;
        rewind_restart();
        wave_load_first();
        was = wave_state();
    }
}

static void back_to_launcher(void);

/* the game held, by F10 or by the menu: the window is kept alive here till it goes on. 1: the player went to the launcher
 * instead, and the console starts over */
static int held_here(const uint32_t *pixels, int w, int h) {
    if (menu_is_open()) game_prep_apply();               /* Your macros: a change there is the game's at once */
    if ((paused || menu_is_open()) && !menu_live()) {    /* the game holds: so do the rumble and the sound */
        rumble_off();
        audio_rest();
        while ((paused || menu_is_open()) && !menu_live()) {
            holding = 1;                                 /* (the watchdog knows it's on purpose) */
            present(pixels, w, h, 0);
            rumble_output();                             /* the Rumble setting's sample */
            tick_wait();
            handle_events(pixels, w, h);
            if (test_menu_script && menu_is_open()) menu_script_step();
        }
        work_start = 0;                                  /* a held frame is not a slow one (detail_watch) */
        perf_frame_start();
    }
    holding = 0;
    if (!to_launcher) return 0;
    back_to_launcher();                                  /* Return to menu: the launcher, then the console over */
    return 1;
}

/* the player's side of a frame, right before the game reads the buttons (its VInt comes next): what the window was told,
 * the menus, and what is held */
static void player_turn(const uint32_t *pixels, int w, int h) {
    handle_events(pixels, w, h);
    if (rw_hold_since && SDL_GetTicks() - rw_hold_since >= RW_HOLD_MS) rewind_menu_open();   /* held: the rewind menu */
    fieldmenu_set_templates(templates_on() ? templates_key_name() : NULL);   /* the Macros screen's Templates button */
    if (fieldmenu_templates_asked() && templates_ready()) macro_menu_open();
    if (held_here(pixels, w, h)) return;
    scenevox_wait(menu_live());
    if (menu_live() && test_menu_script) menu_script_step();   /* (testing: the menu's script, a step a frame) */
    if (map_open) {                                      /* the world map: the game runs on under it */
        map_tick();
        if (test_menu_script) menu_script_step();        /* (testing: the map's script, a step a frame) */
    }
    if (journal_notes && !arena_mode && journal_moved_on()) {           /* the story moved on: the journal has more */
        SDL_snprintf(rewind_msg, sizeof rewind_msg, "Journal updated");
        rewind_msg_until = SDL_GetTicks() + 2600;
    }
    save_dungeons_watch();
    if (test_rumble_frame && frame_count == test_rumble_frame) rumble_test();
    if (test_rewind_frame && frame_count == test_rewind_frame) rewind_now();   /* testing: Backspace then */
    if (test_rewind_menu && frame_count == test_rewind_menu) { rewind_menu_open(); menu_opened = 0; }   /* ... held */
    rumble_output();
    uint8_t user = read_input() | touch_pad();
    for (int i = 0; i < n_test_keys; i++)                /* testing: scripted keys */
        if (frame_count >= test_keys[i].frame && frame_count < test_keys[i].frame + test_keys[i].len) user |= test_keys[i].keys;
    if (depth_intro() > 0.25f) user = 0;                 /* a battle's opening: the menu is not in view yet */
    battle_opening_message();                            /* ... nor the game's "Surprise Attack!" */
    {   /* the Esc menu over the running game: what the player holds is the menu's, until it is let go after */
        static int menu_hold;
        if (menu_live()) { menu_hold = 1; user = 0; }
        else if (menu_hold) { if (user) user = 0; else menu_hold = 0; }
    }
    {   /* the world map is up: what the player holds is the map's, and stays so until it is let go */
        static int map_hold;
        if (map_open) { map_hold = 1; user = 0; }
        else if (map_hold) { if (user) user = 0; else map_hold = 0; }
    }
    uint8_t user_raw = user;
    if (wave_mode && wave_state() != WAVE_OFF && !wave_player_input()) user = 0;   /* a run walks by itself */
    if (test_click_frame && frame_count == test_click_frame && pic_dst.w > 0) {   /* testing: a click on frame pixel X,Y */
        SDL_Event c;
        SDL_zero(c);
        c.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        c.button.button = SDL_BUTTON_LEFT;
        c.button.down = true;
        c.button.windowID = SDL_GetWindowID(window);
        SDL_RenderCoordinatesToWindow(renderer, pic_dst.x + (test_click_x + (float)pic_pm) * pic_dst.w / (float)pic_fw,
                                      pic_dst.y + test_click_y * pic_dst.h / (float)pic_h, &c.button.x, &c.button.y);
        SDL_PushEvent(&c);
    }
    if (test_key_frame && frame_count == test_key_frame) {   /* testing: a key pressed (by SDL's name) */
        SDL_Event c;
        SDL_zero(c);
        c.type = SDL_EVENT_KEY_DOWN;
        c.key.scancode = SDL_GetScancodeFromName(test_key_name);
        c.key.key = SDL_GetKeyFromScancode(c.key.scancode, SDL_KMOD_NONE, false);
        c.key.down = true;
        c.key.windowID = SDL_GetWindowID(window);
        SDL_PushEvent(&c);
    }
    if (test_hover_frame && frame_count == test_hover_frame && pic_dst.w > 0) {   /* testing: the mouse moved there */
        SDL_Event c;
        SDL_zero(c);
        c.type = SDL_EVENT_MOUSE_MOTION;
        c.motion.windowID = SDL_GetWindowID(window);
        SDL_RenderCoordinatesToWindow(renderer, pic_dst.x + (test_hover_x + (float)pic_pm) * pic_dst.w / (float)pic_fw,
                                      pic_dst.y + test_hover_y * pic_dst.h / (float)pic_h, &c.motion.x, &c.motion.y);
        SDL_PushEvent(&c);
    }
    /* first person: the d-pad turns with the view; a click's walk, or its
     * presses in a battle menu, hold it while they run */
    {   /* the world map: kept as the game runs; a walk across it steps on */
        static int loaded = -1;                        /* (the cartridge whose explored map is in) */
        if (loaded != psiv_cart) { loaded = psiv_cart; explored_load(); }
        worldmap_frame();
        worldmap_journey(user);
    }
    bus_pad[0] = fieldmenu_pad(scenevox_pad(user, battleui_pad(user, walkto_pad(user, fpview_remap_pad(user)))));
    if (wave_mode && wave_state() == WAVE_WALKING) input_hold = 0;   /* (the walk's presses are no held button) */
    if (input_hold) {
        if (bus_pad[0]) bus_pad[0] = 0;
        else input_hold = 0;
    }
    macros_suspend(arena_mode || wave_mode);             /* (their parties are their own) */
    if (!continuing_now && macros_frame()) {             /* the party changed: so did they */
        SDL_snprintf(macro_note, sizeof macro_note, "Macros follow the party");
        macro_note_until = SDL_GetTicks() + 2600;
    }
    if (!continuing_now && ui_ram16(0xEF00) == 0x0C && !ui_ram16(0xEC20) && SDL_GetTicks() >= macro_note_until && templates_on()) {
        unsigned v = macros_found_news();                /* a combination came off for the first time: told once the party walks on */
        int n = 0, last = 0;
        for (int c = 0; c < MACROS_COMBOS; c++) if (v >> c & 1) { n++; last = c; }
        if (n == 1) SDL_snprintf(macro_note, sizeof macro_note, "%s is in the macro templates now", TR(macros_name(MP_COMBO + last)));
        else if (n) SDL_snprintf(macro_note, sizeof macro_note, "%d combinations are in the macro templates now", n);
        if (n) macro_note_until = SDL_GetTicks() + 4500;
    }
    if (continuing_now) {
        bus_pad[0] = savepages_pad();                    /* Start, to pass the title; nothing of the player's */
        input_hold = 1;                                  /* (a button still held when it ends isn't the game's) */
    } else if (arena_scanning || arena_behind_card()) {  /* the bosses wait at their menus, untouched;
                                                         * the party waits on the field, unseen */
        bus_pad[0] = 0;
        input_hold = 1;
        static int armed;                                /* a fight over and the list closed: a new press opens it */
        int over = wave_mode ? wave_state() == WAVE_CLEARED || wave_state() == WAVE_LOST
                             : arena_mode && (arena_state() == ARENA_WON || arena_state() == ARENA_LOST);
        if (!over || menu_is_open()) armed = 0;
        else if (!user_raw) armed = 1;                   /* (the press that closed it let go first) */
        else if (armed) { armed = 0; if (wave_mode) wave_result_enter(); else arena_enter(); }
    }
}

/* Is this frame's picture left out? The game, its sound and its answer to a button come first: where the machine cannot draw
 * every picture (picture detail at its lowest, and still more than a frame's time), it shows fewer, and nothing slows down.
 * Up to three in a row, and only once the game is a whole frame behind.
 * After a hitch the game catches up the same way. With V-Sync (or where showing a picture is slow by itself) it must: pictures
 * that wait for the display cannot be hurried, they would queue up there, and every later one would come that much later for
 * good. So there a picture is left out as soon as the game is behind by most of a frame. */
static int leave_out(void) {
    if (!tick_at || frame_passed > 3 || test_record_path || test_capture_path || test_shot || enc_grab) return 0;
    int waits = vsync_now || present_ns > 2000000ull;
    return work_start > tick_at + (waits ? frame_ns * 6 / 10 : frame_ns);
}

void platform_frame(const uint32_t *pixels, int w, int h) {
    if (headless_mode) { headless_platform_frame(pixels, w, h); return; }
    if (test_menu_frame && frame_count == test_menu_frame) {
        menu_open();
        menu_opened = 0;                                 /* no fade: a capture shows it at once */
        if (test_menu_journal) {
            journal_enter();
            j_tab = test_menu_page > 0 ? test_menu_page : 0;
        } else if (test_menu_settings) {
            menu_screen = MENU_SETTINGS;
            menu_page = test_menu_page >= 0 && test_menu_page < N_PAGES ? test_menu_page : 0;
            menu_sel = test_menu_row >= -1 && test_menu_row < page_now()->n ? test_menu_row : page_now()->n ? 0 : -1;
        }
    }
    if (test_map_frame && frame_count == test_map_frame && !map_open) {   /* testing: --map */
        map_show(1);
        if (map_open && test_map_zoom >= 0) {
            map_cursor = 1;                            /* testing: so a shot shows the cross */
            map_zi = test_map_zoom;
            map_cx = map_tx = test_map_x;
            map_cy = map_ty = test_map_y;
            map_clamp();
        }
        if (map_open && test_map_go) { map_walk(map_tx, map_ty); SDL_Log("map: %s", map_open ? map_note : "walking"); }
        test_map_frame = 0;
    }
    if (test_macros_frame && frame_count == test_macros_frame) { macro_menu_open(); menu_opened = 0; }   /* testing: --macros */
    if (held_here(pixels, w, h)) return;                 /* (one of those) */
    {   /* the launcher's Continue, on its way to the save */
        static uint64_t since, frames;
        int was = continuing_now;
        continuing_now = savepages_continuing();
        if (continuing_now && !was) { since = SDL_GetTicksNS(); frames = frame_count; }
        if (was && !continuing_now) {
            SDL_Log("continue: at the save after %llu frames, %.2f s", (unsigned long long)(frame_count - frames),
                    (double)(SDL_GetTicksNS() - since) / 1e9);
            auto_swap_out();                             /* (the auto save: the page of saves back in the cartridge) */
            autosave_reset();
        }
        if (dive_wait == 1) dive_watch();                /* the dive, as the save's place asks for its song */
        if (scene_hold && !continuing_now) {             /* the dive's picture gives way to the game, in a flash -- once
                                                          * the field is up (the title's window stays while the map loads) */
            static unsigned waited, lit;
            unsigned mode = (unsigned)(m68k_ram[0xEF00] << 8 | m68k_ram[0xEF01]);   /* Game_Mode_Index: $C the field */
            if (mode == 0x0C) lit++; else lit = 0;       /* (... and lit: the game fades it in from black) */
            if (lit > 28 || ++waited > 360) { scene_release(); waited = lit = 0; }
        }
    }
    enc_watch();                                         /* a random battle struck: its way in */
    if (arena_mode) arena_watch();                       /* the Boss Arena: a fight over, another chosen */
    if (arena_mode) wave_watch();                        /* Wave Mode: a map to load, a run over, one chosen */
    int drawn = !leave_out();
    if (drawn) present(pixels, w, h, 1);
    frame_passed = drawn ? 1 : frame_passed + 1;
    {   /* PSIV_PERF=1: where the frame's time went, about once a second */
        const char *line = perf_frame_done((m68k_ram[0xEF00] << 8 | m68k_ram[0xEF01]) / 4);
        if (line) SDL_Log("%s", line);
    }

    if (drawn) {
        if (work_start && !held(IN_FF) && ready_at > work_start)   /* too much to draw in a frame's time? */
            detail_watch(ready_at - work_start + (vsync_now ? 0 : present_ns));   /* (the wait for the display is not work) */
        else detail_used = 0;
    }
    /* the time till the next tick is nobody's: files are looked at and written now */
    uint64_t now = SDL_GetTicksNS();
    if (now - last_sram_flush > 1000000000ull) {
        sram_flush();
        last_sram_flush = now;
        {   /* what the world map has explored: now and then */
            static uint64_t last;
            if (now - last > 8000000000ull) { explored_store(); last = now; }
        }
    }
    translation_watch();
    mods_watch();
    takes_watch();
    if (!continuing_now && !auto_loading && !arena_mode) {   /* the auto save, when one is due and can be made */
        static uint8_t made[AUTOSAVE_SIZE];
        if (autosave_frame(made)) auto_write(made);
    }
    if (held(IN_FF) || continuing_now || dive_wait == 1 || arena_scanning || frame_count < test_fast_until) {
        clock_restart();                                 /* fast forward (or Continue's way in): no pace */
        tick_at = 0;
        work_start = SDL_GetTicksNS();
    } else tick_wait();
    perf_frame_start();
    player_turn(pixels, w, h);
}

/* ------------------------------------------------------------------ modern text's font */
static int try_font(const char *path) {
    size_t n = 0;
    void *d = SDL_LoadFile(path, &n);                    /* Android: relative paths read the APK's assets */
    if (!d) return 0;
    void *m = malloc(n);
    if (m) memcpy(m, d, n);
    SDL_free(d);
    if (m && hdtext_init_mem(m, n)) {
        SDL_Log("modern text: %s", path);
        snprintf(font_path, sizeof font_path, "%s", path);
        return 1;
    }
    free(m);
    return 0;
}

/* the setting's file; else Segoe UI on Windows; else the Noto Sans shipped
 * beside the program (fonts/, OFL); else a common system font */
static void load_font(void) {
    const char *want = setting("enhance.text_font");
    if (*want) {
        if (try_font(want)) return;
        SDL_Log("modern text: font %s not loaded; trying the defaults", want);
    }
    char bundled[1100];
    snprintf(bundled, sizeof bundled, "%sfonts/NotoSans-Regular.ttf", base_dir);
#ifdef _WIN32
    char winfont[300];
    snprintf(winfont, sizeof winfont, "%s/Fonts/segoeui.ttf", SDL_getenv("WINDIR") ? SDL_getenv("WINDIR") : "C:/Windows");
#endif
    const char *candidates[] = {
#ifdef _WIN32
        winfont,
#endif
        bundled,
#if defined(SDL_PLATFORM_ANDROID)
        "/system/fonts/Roboto-Regular.ttf",
#elif defined(SDL_PLATFORM_APPLE)
        "/System/Library/Fonts/Supplemental/Arial.ttf",
#else
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
#endif
    };
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0]; i++)
        if (try_font(candidates[i])) return;
    SDL_Log("modern text: no font found; text stays original");
}

/* The launcher's headings (its choices, the screens' names): a bold face to go with the text's -- Segoe UI Bold on
 * Windows; else the Noto Sans Bold shipped beside the program (fonts/, OFL); else a common system one. None: the
 * text's own font, made heavier (hdtext_heading) */
static void load_heading_font(void) {
    char bundled[1100];
    snprintf(bundled, sizeof bundled, "%sfonts/NotoSans-Bold.ttf", base_dir);
#ifdef _WIN32
    char winfont[300];
    snprintf(winfont, sizeof winfont, "%s/Fonts/segoeuib.ttf", SDL_getenv("WINDIR") ? SDL_getenv("WINDIR") : "C:/Windows");
#endif
    const char *candidates[] = {
#ifdef _WIN32
        winfont,
#endif
        bundled,
#if defined(SDL_PLATFORM_ANDROID)
        "/system/fonts/Roboto-Bold.ttf",
#elif defined(SDL_PLATFORM_APPLE)
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
#else
        "/usr/share/fonts/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/google-noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
#endif
    };
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0]; i++) {
        size_t n = 0;
        void *d = SDL_LoadFile(candidates[i], &n);
        if (!d) continue;
        void *m = malloc(n);
        if (m) memcpy(m, d, n);
        SDL_free(d);
        if (m && hdtext_heading_font(m, n)) {            /* (the data is the font's now, or freed) */
            SDL_Log("headings: %s", candidates[i]);
            return;
        }
    }
    SDL_Log("headings: no bold font found; the text's own, made heavier");
}

/* The Japanese cartridge's letters: a Japanese font the system has (the port ships none) -- or one of the player's own,
 * a .ttf / .otf / .ttc in the fonts folder of the port's home. Loaded only on that cartridge (on the other, a translation's
 * font keeps the say over its Chinese or Japanese letters). On the other: the menus' language's, when that is Chinese
 * or Japanese, or while the launcher's list of languages shows their names -- a font with them, asked only for the
 * letters the others haven't (hdtext_ui_cjk_font) */
static void load_cjk_font(void) {
    static int for_key = -1;
    int menus = ui_lang == 5 ? 2 : ui_lang == 4 ? 1 : lang_open || welcome_step == 1 ? 2 : 0;   /* 1 Japanese, 2 Chinese */
    int key = psiv_cart == CART_JAPAN ? 3 : menus;
    if (key == for_key) return;
    for_key = key;
    if (!key) { hdtext_cjk_font(NULL, 0); return; }
    char own[1100], path[1400];
    path_in_home(own, sizeof own, "fonts/");
    int count = 0;
    char **names = SDL_GlobDirectory(own, "*", SDL_GLOB_CASEINSENSITIVE, &count);
#ifdef _WIN32
    char win[6][300];
    const char *windir = SDL_getenv("WINDIR") ? SDL_getenv("WINDIR") : "C:/Windows";
    static const char *const JA_FIRST[6] = {"YuGothM.ttc", "meiryo.ttc", "YuGothR.ttc", "msgothic.ttc", "msyh.ttc", "simsun.ttc"};
    static const char *const ZH_FIRST[6] = {"msyh.ttc", "simsun.ttc", "YuGothM.ttc", "meiryo.ttc", "YuGothR.ttc", "msgothic.ttc"};
    for (int i = 0; i < 6; i++)                      /* (Yu Gothic, Meiryo, MS Gothic; Microsoft YaHei, SimSun) */
        snprintf(win[i], sizeof win[i], "%s/Fonts/%s", windir, (key == 2 ? ZH_FIRST : JA_FIRST)[i]);
#endif
    const char *system[] = {
#ifdef _WIN32
        win[0], win[1], win[2], win[3], win[4], win[5],
#elif defined(SDL_PLATFORM_ANDROID)
        "/system/fonts/NotoSansCJK-Regular.ttc",
        "/system/fonts/NotoSansSC-Regular.otf",
#elif defined(SDL_PLATFORM_APPLE)
        "/System/Library/Fonts/\xE3\x83\x92\xE3\x83\xA9\xE3\x82\xAE\xE3\x83\x8E\xE8\xA7\x92\xE3\x82\xB4\xE3\x82\xB7\xE3\x83\x83\xE3\x82\xAF W4.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/System/Library/Fonts/PingFang.ttc",
        "/Library/Fonts/Arial Unicode.ttf",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
#else
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Medium.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-DemiLight.ttc",
        "/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf",
        "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
#endif
    };
    int n_own = names ? count : 0;
    for (int i = 0; i < n_own + (int)(sizeof system / sizeof system[0]); i++) {
        if (i < n_own) {
            const char *dot = strrchr(names[i], '.');
            if (!dot || (SDL_strcasecmp(dot, ".ttf") && SDL_strcasecmp(dot, ".otf") && SDL_strcasecmp(dot, ".ttc"))) continue;
            snprintf(path, sizeof path, "%s%s", own, names[i]);
        } else snprintf(path, sizeof path, "%s", system[i - n_own]);
        size_t len = 0;
        void *d = SDL_LoadFile(path, &len), *m = d ? malloc(len) : NULL;
        if (m) memcpy(m, d, len);
        SDL_free(d);
        if (m && (key == 3 ? hdtext_cjk_font(m, len) : hdtext_ui_cjk_font(m, len))) {
            SDL_Log("modern text: the %s letters in %s", key == 3 ? "Japanese cartridge's" : key == 2 ? "menus' Chinese" : "menus' Japanese", path);
            SDL_free(names);
            return;
        }
    }
    SDL_free(names);
    if (key == 3)
        SDL_Log("modern text: no Japanese font found (put a .ttf, .otf or .ttc in %s): the Japanese text stays the game's", own);
    else SDL_Log("modern text: no Chinese or Japanese font found (put a .ttf, .otf or .ttc in %s): those letters can't be drawn", own);
}

/* ------------------------------------------------------------------ the launcher */
/* What the app opens on: Start game, the mode (Enhanced or Classic),
 * Settings, Quit -- over a slowly drifting field of stars, under the port's
 * emblem: the four-point star of its icon (tools/make_icon.py), drawn here at
 * full size from the same shape. The game starts only with Start game, and
 * only with a ROM: if none is installed yet, that's when it's asked for. */

/* the icon's star: |x/a|^p + |y/b|^p < 1, white at the heart to gold at the tips */
static void star_ramp(float t, float *r, float *g, float *b) {
    static const float T[5] = {0.00f, 0.12f, 0.32f, 0.60f, 1.00f};
    static const float C[5][3] = {{255, 255, 255}, {255, 255, 255}, {255, 255, 182}, {255, 218, 72}, {255, 182, 0}};
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    for (int i = 0; i < 4; i++)
        if (t <= T[i + 1]) {
            float k = (t - T[i]) / (T[i + 1] - T[i]);
            *r = C[i][0] + (C[i + 1][0] - C[i][0]) * k;
            *g = C[i][1] + (C[i + 1][1] - C[i][1]) * k;
            *b = C[i][2] + (C[i + 1][2] - C[i][2]) * k;
            return;
        }
}

#define EMBLEM_K    0.75f            /* the icon's star at this size in its square: room for the halo */
#define EMBLEM_SIDE 88.9f            /* the square, units: the star 56 tall */

/* the star and its two sparkles (supersampled), and a soft gold halo on its own so it can breathe */
static void emblem_make(int n) {
    if (n < 16) n = 16;
    if (emblem_tex && n == emblem_n) return;
    if (emblem_tex) SDL_DestroyTexture(emblem_tex);
    if (halo_tex) SDL_DestroyTexture(halo_tex);
    emblem_tex = halo_tex = NULL;
    emblem_n = n;
    uint32_t *px = malloc((size_t)n * (size_t)n * 4);
    if (!px) return;
    static const struct { float cx, cy, a, b, alpha; int lit; } STARS[3] = {
        {0.0f, 0.0f, 0.70f * EMBLEM_K, 0.84f * EMBLEM_K, 1.0f, 1},
        {0.50f * EMBLEM_K, -0.52f * EMBLEM_K, 0.16f * EMBLEM_K, 0.20f * EMBLEM_K, 0.95f, 0},
        {-0.52f * EMBLEM_K, 0.55f * EMBLEM_K, 0.11f * EMBLEM_K, 0.14f * EMBLEM_K, 0.80f, 0},
    };
    const int ss = 3;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float r = 0, g = 0, b = 0, w = 0;
            for (int sy = 0; sy < ss; sy++)
                for (int sx = 0; sx < ss; sx++) {
                    float u = ((float)x + ((float)sx + 0.5f) / (float)ss) / (float)n * 2.0f - 1.0f;
                    float v = ((float)y + ((float)sy + 0.5f) / (float)ss) / (float)n * 2.0f - 1.0f;
                    for (int k = 0; k < 3; k++) {
                        float du = (u - STARS[k].cx) / STARS[k].a, dv = (v - STARS[k].cy) / STARS[k].b;
                        if (fabsf(du) >= 1.0f || fabsf(dv) >= 1.0f) continue;
                        if (powf(fabsf(du), 0.46f) + powf(fabsf(dv), 0.46f) >= 1.0f) continue;
                        float cr = 255.0f, cg = 255.0f, cb = 218.0f;            /* the sparkles: pale gold */
                        if (STARS[k].lit) star_ramp(powf(hypotf(du, dv), 0.8f), &cr, &cg, &cb);
                        r += cr * STARS[k].alpha;
                        g += cg * STARS[k].alpha;
                        b += cb * STARS[k].alpha;
                        w += STARS[k].alpha;
                        break;
                    }
                }
            uint32_t out = 0;
            if (w > 0.0f)
                out = (uint32_t)(w / (float)(ss * ss) * 255.0f + 0.5f) << 24 | (uint32_t)(r / w) << 16 |
                      (uint32_t)(g / w) << 8 | (uint32_t)(b / w);
            px[(size_t)y * (size_t)n + (size_t)x] = out;
        }
    emblem_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, n, n);
    if (emblem_tex) {
        SDL_UpdateTexture(emblem_tex, NULL, px, n * 4);
        SDL_SetTextureBlendMode(emblem_tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(emblem_tex, SDL_SCALEMODE_LINEAR);
    }
    int hn = n / 4 < 32 ? 32 : n / 4;                /* the halo: a gaussian, small and smoothed up */
    const float sg = 0.36f, edge = expf(-1.0f / (2.0f * sg * sg));
    for (int y = 0; y < hn; y++)
        for (int x = 0; x < hn; x++) {
            float u = ((float)x + 0.5f) / (float)hn * 2.0f - 1.0f, v = ((float)y + 0.5f) / (float)hn * 2.0f - 1.0f;
            float d2 = u * u + v * v, h = d2 >= 1.0f ? 0.0f : (expf(-d2 / (2.0f * sg * sg)) - edge) / (1.0f - edge);
            px[(size_t)y * (size_t)hn + (size_t)x] = (uint32_t)(h * 0.42f * 255.0f + 0.5f) << 24 | 0xFFD45Au;
        }
    halo_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, hn, hn);
    if (halo_tex) {
        SDL_UpdateTexture(halo_tex, NULL, px, hn * 4);
        SDL_SetTextureBlendMode(halo_tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(halo_tex, SDL_SCALEMODE_LINEAR);
    }
    free(px);
}

/* the stars behind: twinkling, drifting slowly (the near ones faster); the
 * brightest with four small points, like the emblem's */
typedef struct { float x, y, size, drift, phase, rate; float r, g, b; } BgStar;
#define N_BG_STARS 240
static BgStar bg_stars[N_BG_STARS];

static void stars_init(void) {
    uint32_t s = 0x2545F491u;
    for (int i = 0; i < N_BG_STARS; i++) {
        BgStar *st = &bg_stars[i];
        float f[6];
        for (int k = 0; k < 6; k++) {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            f[k] = (float)(s & 0xFFFFFF) / 16777216.0f;
        }
        st->x = f[0];
        st->y = f[1];
        st->size = 0.25f + 1.0f * f[2] * f[2] * f[2];            /* mostly small */
        st->drift = 0.0012f + 0.004f * f[2];                       /* of the width, a second */
        st->phase = f[3] * 6.2831853f;
        st->rate = 0.5f + 1.8f * f[4];
        st->r = 1.0f; st->g = 1.0f; st->b = 1.0f;
        if (f[5] < 0.12f) { st->g = 0.89f; st->b = 0.63f; }       /* warm */
        else if (f[5] > 0.55f) { st->r = 0.75f; st->g = 0.82f; }   /* cool */
    }
}

static void quad(SDL_Vertex *v, int *ix, int *nv, int *ni, float x0, float y0, float x1, float y1, SDL_FColor c) {
    static const int Q[6] = {0, 1, 2, 0, 2, 3};
    const float xs[4] = {x0, x1, x1, x0}, ys[4] = {y0, y0, y1, y1};
    for (int k = 0; k < 4; k++) {
        v[*nv + k].position.x = xs[k];
        v[*nv + k].position.y = ys[k];
        v[*nv + k].color = c;
        v[*nv + k].tex_coord.x = v[*nv + k].tex_coord.y = 0.0f;
    }
    for (int k = 0; k < 6; k++) ix[*ni + k] = *nv + Q[k];
    *nv += 4;
    *ni += 6;
}

/* the logo's picture, once */
static void logo_load(void) {
    static int tried;
    if (tried) return;
    tried = 1;
    SDL_Surface *png = SDL_LoadPNG_IO(SDL_IOFromConstMem(LAUNCHER_LOGO_PNG, sizeof LAUNCHER_LOGO_PNG), true);
    SDL_Surface *c = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_ARGB8888) : NULL;
    if (png) SDL_DestroySurface(png);
    if (c && c->w > 0 && c->h > 0) logo_px = malloc((size_t)c->w * (size_t)c->h * 4);
    if (!logo_px) {
        SDL_Log("launcher: the logo did not load (%s): the star instead", SDL_GetError());
        if (c) SDL_DestroySurface(c);
        return;
    }
    for (int y = 0; y < c->h; y++)
        memcpy(logo_px + (size_t)y * (size_t)c->w, (const uint8_t *)c->pixels + (size_t)y * (size_t)c->pitch, (size_t)c->w * 4);
    logo_sw = logo_art_w = c->w;
    logo_sh = logo_art_h = c->h;
    logo_art_px = logo_px;
    logo_from = 1;
    SDL_DestroySurface(c);
}

static void blur_rows(float *f, float *tmp, int w, int h, int r) {      /* a box blur, across then down */
    float inv = 1.0f / (float)(2 * r + 1);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float a = 0;
            for (int k = -r; k <= r; k++) a += x + k >= 0 && x + k < w ? f[y * w + x + k] : 0.0f;
            tmp[y * w + x] = a * inv;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float a = 0;
            for (int k = -r; k <= r; k++) a += y + k >= 0 && y + k < h ? tmp[(y + k) * w + x] : 0.0f;
            f[y * w + x] = a * inv;
        }
}

/* The logo at w render pixels wide: each pixel the average of the stored ones
 * it covers, colours weighted by their alpha (so its edges keep no dark
 * fringe, and it is drawn premultiplied). And its backlight: the logo's own
 * shape, spread and softened, in warm gold -- its letters are black, and the
 * launcher's sky is nearly so. */
static void logo_make(int w) {
    if (!logo_px) return;
    if (w > logo_sw) w = logo_sw;                    /* a larger window: the graphics card scales it up */
    if (w < 16) w = 16;
    if (logo_tex && w == logo_tw) return;
    if (logo_tex) SDL_DestroyTexture(logo_tex);
    if (logo_glow_tex) SDL_DestroyTexture(logo_glow_tex);
    logo_tex = logo_glow_tex = NULL;
    logo_tw = w;
    int h = (int)((int64_t)w * logo_sh / logo_sw);
    if (h < 1) h = 1;
    uint32_t *px = malloc((size_t)w * (size_t)h * 4);
    if (!px) return;
    for (int y = 0; y < h; y++) {
        int y0 = (int)((int64_t)y * logo_sh / h), y1 = (int)((int64_t)(y + 1) * logo_sh / h);
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < w; x++) {
            int x0 = (int)((int64_t)x * logo_sw / w), x1 = (int)((int64_t)(x + 1) * logo_sw / w);
            if (x1 <= x0) x1 = x0 + 1;
            uint64_t a = 0, r = 0, g = 0, b = 0;
            for (int v = y0; v < y1; v++)
                for (int u = x0; u < x1; u++) {
                    uint32_t c = logo_px[(size_t)v * (size_t)logo_sw + (size_t)u];
                    uint32_t ca = c >> 24;
                    a += ca;
                    r += (c >> 16 & 255) * ca;
                    g += (c >> 8 & 255) * ca;
                    b += (c & 255) * ca;
                }
            uint64_t n = (uint64_t)(y1 - y0) * (uint64_t)(x1 - x0);
            px[(size_t)y * (size_t)w + (size_t)x] = (uint32_t)(a / n) << 24 | (uint32_t)(r / (n * 255)) << 16
                                                   | (uint32_t)(g / (n * 255)) << 8 | (uint32_t)(b / (n * 255));
        }
    }
    logo_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (logo_tex) {
        SDL_UpdateTexture(logo_tex, NULL, px, w * 4);
        SDL_SetTextureBlendMode(logo_tex, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
        SDL_SetTextureScaleMode(logo_tex, SDL_SCALEMODE_LINEAR);
    }
    /* the backlight, at a quarter of the size with room round it */
    int qw = w / 4 < 8 ? 8 : w / 4, qh = (int)((int64_t)qw * h / w), rad = qw / 44 < 1 ? 1 : qw / 44;
    if (qh < 1) qh = 1;
    int pad = rad * 4 + 2, gw = qw + 2 * pad, gh = qh + 2 * pad;
    float *f = calloc((size_t)gw * (size_t)gh * 2, sizeof *f);
    uint32_t *gp = malloc((size_t)gw * (size_t)gh * 4);
    if (f && gp) {
        for (int y = 0; y < qh; y++)
            for (int x = 0; x < qw; x++) {
                int sx = (int)((int64_t)x * w / qw), sy = (int)((int64_t)y * h / qh);
                f[(y + pad) * gw + x + pad] = (float)(px[(size_t)sy * (size_t)w + (size_t)sx] >> 24) / 255.0f;
            }
        for (int i = 0; i < 3; i++) blur_rows(f, f + (size_t)gw * (size_t)gh, gw, gh, rad);
        for (int i = 0; i < gw * gh; i++) {
            float a = fminf(1.0f, f[i] * 2.6f) * 0.8f;           /* spread a little past the shape, then soft */
            gp[i] = (uint32_t)(a * 255.0f) << 24 | (uint32_t)(a * 255.0f) << 16 | (uint32_t)(a * 226.0f) << 8
                  | (uint32_t)(a * 150.0f);
        }
        logo_glow_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, gw, gh);
        if (logo_glow_tex) {
            SDL_UpdateTexture(logo_glow_tex, NULL, gp, gw * 4);
            SDL_SetTextureBlendMode(logo_glow_tex, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
            SDL_SetTextureScaleMode(logo_glow_tex, SDL_SCALEMODE_LINEAR);
        }
        logo_glow_x = (float)pad / (float)qw;
        logo_glow_y = (float)pad / (float)qh;
    }
    free(f);
    free(gp);
    free(px);
}

/* a premultiplied texture at a strength 0..1 (its colours scaled with its alpha) */
static void draw_lit(SDL_Texture *t, const SDL_FRect *d, float k) {
    SDL_SetTextureColorModFloat(t, k, k, k);
    SDL_SetTextureAlphaModFloat(t, k);
    SDL_RenderTexture(renderer, t, NULL, d);
}

/* Menu particles (ui.particles): an experiment (PsiLok, 2026-12-20: "fading particles flying in a direction").
 * Lights over the stars, under the logo and the menus, each a soft round texture added to the sky: motes (dust
 * drifting), streaks (shooting stars), embers (sparks rising). Nothing is kept from one frame to the next: where
 * each one is follows from the time, as the stars do, so a script's pictures come out the same every run. */
static void mote_make(void) {
    enum { N = 48 };
    static uint32_t px[N * N];
    if (mote_tex) return;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float dx = ((float)x + 0.5f) / N * 2.0f - 1.0f, dy = ((float)y + 0.5f) / N * 2.0f - 1.0f;
            float a = fmaxf(0.0f, 1.0f - sqrtf(dx * dx + dy * dy));
            px[y * N + x] = (uint32_t)(powf(a, 2.2f) * 255.0f + 0.5f) << 24 | 0xFFFFFF;
        }
    mote_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, N, N);
    if (!mote_tex) return;
    SDL_UpdateTexture(mote_tex, NULL, px, N * 4);
    SDL_SetTextureBlendMode(mote_tex, SDL_BLENDMODE_ADD);
    SDL_SetTextureScaleMode(mote_tex, SDL_SCALEMODE_LINEAR);
}
/* a number 0..1 of particle i's life k (salt: which of its numbers) */
static float p_rand(uint32_t i, uint32_t k, uint32_t salt) {
    uint32_t h = (i + 1u) * 0x9E3779B1u ^ (k + 1u) * 0x85EBCA77u ^ (salt + 1u) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return (float)(h & 0xFFFFFF) / 16777216.0f;
}
/* the texture at (cx, cy), reaching (ax, ay) ahead and behind and (bx, by) to each side; u0..u1: the part of it,
 * behind to ahead (0.5, 0.5: its middle column, a line soft at its sides) */
static void p_sprite(SDL_Vertex *v, int *ix, int *nv, int *ni, float cx, float cy, float ax, float ay, float bx, float by,
                     SDL_FColor head, SDL_FColor tail, float u0, float u1) {
    static const int Q[6] = {0, 1, 2, 0, 2, 3};
    const float sa[4] = {-1, 1, 1, -1}, sb[4] = {-1, -1, 1, 1};
    for (int k = 0; k < 4; k++) {
        SDL_Vertex *p = &v[*nv + k];
        p->position.x = cx + sa[k] * ax + sb[k] * bx;
        p->position.y = cy + sa[k] * ay + sb[k] * by;
        p->color = sa[k] > 0 ? head : tail;
        p->tex_coord.x = sa[k] > 0 ? u1 : u0;
        p->tex_coord.y = sb[k] > 0 ? 1.0f : 0.0f;
    }
    for (int k = 0; k < 6; k++) ix[*ni + k] = *nv + Q[k];
    *nv += 4;
    *ni += 6;
}
static void particles_draw(int ow, int oh, float S, float t) {
    enum { P_MOTES = 1, P_STREAKS, P_EMBERS, MAX = 120 };
    static const float OWN[4] = {0.0f, 35.0f, 205.0f, 84.0f};   /* each kind's own direction, degrees (90: up) */
    static const SDL_FColor COOL[3] = {{1.0f, 0.84f, 0.46f, 1.0f}, {0.46f, 0.95f, 0.90f, 1.0f}, {0.76f, 0.86f, 1.0f, 1.0f}};
    static SDL_Vertex v[MAX * 8];
    static int ix[MAX * 12];
    const char *kind = setting("ui.particles"), *turn = setting("ui.particle_angle");
    int k = !SDL_strcasecmp(kind, "motes") ? P_MOTES : !SDL_strcasecmp(kind, "streaks") ? P_STREAKS
          : !SDL_strcasecmp(kind, "embers") ? P_EMBERS : 0;
    if (!k) return;
    mote_make();
    if (!mote_tex) return;
    float W = (float)ow / S, H = (float)oh / S;      /* the sky, in the launcher's units */
    float deg = *turn ? (float)SDL_atof(turn) : OWN[k];
    float dx = cosf(deg * 0.0174533f), dy = -sinf(deg * 0.0174533f), sx = -dy, sy = dx;   /* ahead, and to its side */
    float deep = (fabsf(dx) * W + fabsf(dy) * H) / 2.0f, wide = fabsf(sx) * W + fabsf(sy) * H;
    int n = k == P_MOTES ? 120 : k == P_STREAKS ? 14 : 90, nv = 0, ni = 0;
    for (int i = 0; i < n; i++) {
        uint32_t id = (uint32_t)i;
        float r1 = p_rand(id, 0, 1), life = k == P_MOTES ? 7.0f + 9.0f * r1 : k == P_STREAKS ? 3.0f + 5.0f * r1 : 4.0f + 5.0f * r1;
        float at = t / life + p_rand(id, 0, 2), u = at - floorf(at);
        uint32_t c = (uint32_t)floorf(at);
        float near = p_rand(id, c, 3), ph = p_rand(id, c, 4) * 6.2831853f, r5 = p_rand(id, c, 5), r6 = p_rand(id, c, 6);
        float x, y, a;
        SDL_FColor col;
        if (k == P_MOTES) {
            float go = (5.0f + 16.0f * near) * life * (u - 0.5f), sway = sinf(t * (0.4f + 0.8f * r5) + ph) * (1.5f + 3.0f * near);
            x = (r5 * 1.2f - 0.1f) * W + dx * go + sx * sway;
            y = (r6 * 1.2f - 0.1f) * H + dy * go + sy * sway;
            a = sinf(3.1415927f * u);
            a = a * a * (0.40f + 0.60f * near) * (0.75f + 0.25f * sinf(t * (1.0f + 2.0f * r6) + ph));
            col = COOL[(int)(p_rand(id, c, 7) * 2.999f)];
            col.a = a;
            float r = (2.0f + 5.0f * near * near) * S;
            p_sprite(v, ix, &nv, &ni, x * S, y * S, r, 0, 0, r, col, col, 0.0f, 1.0f);
        } else if (k == P_STREAKS) {
            float uu = u * life / (0.7f + 0.6f * r5);                  /* it flies for about a second of its life */
            if (uu >= 1.0f) continue;
            float go = (0.40f + 0.40f * r6) * W * (uu - 0.5f);
            x = (r5 * 0.9f + 0.05f) * W + dx * go;
            y = (r6 * 0.9f + 0.05f) * H + dy * go;
            a = fminf(1.0f, uu * 6.0f) * powf(1.0f - uu, 1.2f) * (0.60f + 0.40f * near);
            col = p_rand(id, c, 7) < 0.25f ? COOL[0] : COOL[2];
            col.a = a;
            SDL_FColor end = col;
            end.a = 0.0f;
            float tail = (28.0f + 44.0f * near) * fminf(1.0f, uu * 4.0f) * S / 2.0f, w = (1.3f + 1.5f * near) * S;
            p_sprite(v, ix, &nv, &ni, x * S - dx * tail, y * S - dy * tail, dx * tail, dy * tail, sx * w, sy * w, col, end, 0.5f, 0.5f);
            p_sprite(v, ix, &nv, &ni, x * S, y * S, w * 2.6f, 0, 0, w * 2.6f, col, col, 0.0f, 1.0f);
        } else {
            float rise = 1.0f - powf(1.0f - u, 1.6f), sway = sinf(t * (0.9f + 1.2f * r5) + ph) * (2.0f + 5.0f * near) * u;
            float go = (0.35f + 0.60f * r6) * 2.0f * deep * rise - deep - 4.0f;   /* from under the edge it leaves */
            x = W / 2.0f + sx * ((r5 - 0.5f) * wide + sway) + dx * go;
            y = H / 2.0f + sy * ((r5 - 0.5f) * wide + sway) + dy * go;
            a = fminf(1.0f, u * 8.0f) * powf(1.0f - u, 1.1f) * (0.60f + 0.40f * near)
              * (0.65f + 0.35f * sinf(t * (6.0f + 8.0f * r6) + ph));
            col = (SDL_FColor){1.0f, 0.52f + 0.32f * r6, 0.18f + 0.22f * r5, a};
            float r = (1.8f + 3.0f * near) * (1.0f - 0.5f * u) * S;
            p_sprite(v, ix, &nv, &ni, x * S, y * S, r, 0, 0, r, col, col, 0.0f, 1.0f);
        }
    }
    if (ni) SDL_RenderGeometry(renderer, mote_tex, v, nv, ix, ni);
}

/* The glowing highlight's moving part (m_select): a breath of light over the box, brighter for a moment when the
 * highlight lands on it; two lights running round its edge, each with a tail; and sparks leaving the edge the way
 * the Menu particles fly. As those, nothing is kept: all of it follows from the time. */
static void box_point(const SDL_FRect *b, float r, float s, float *x, float *y) {   /* s 0..1 round the edge, clockwise */
    float lh = b->w - 2.0f * r, lv = b->h - 2.0f * r, arc = 1.5707963f * r;
    float d = (s - floorf(s)) * (2.0f * (lh + lv) + 4.0f * arc);
    const float cx[4] = {b->x + b->w - r, b->x + b->w - r, b->x + r, b->x + r};
    const float cy[4] = {b->y + r, b->y + b->h - r, b->y + b->h - r, b->y + r};
    for (int k = 0; k < 4; k++) {
        float line = k & 1 ? lv : lh;
        if (d < line) {
            *x = k == 0 ? b->x + r + d : k == 1 ? b->x + b->w : k == 2 ? b->x + b->w - r - d : b->x;
            *y = k == 0 ? b->y : k == 1 ? b->y + r + d : k == 2 ? b->y + b->h : b->y + b->h - r - d;
            return;
        }
        d -= line;
        if (d < arc) {
            float a = 1.5707963f * (float)(k - 1) + d / r;
            *x = cx[k] + r * cosf(a);
            *y = cy[k] + r * sinf(a);
            return;
        }
        d -= arc;
    }
    *x = b->x + r;
    *y = b->y;
}
static void glow_draw(float fade) {
    enum { RUNNERS = 2, TAIL = 48, SPARKS = 64, MAX = 1 + RUNNERS * TAIL + SPARKS };
    static SDL_Vertex v[MAX * 4];
    static int ix[MAX * 6];
    static SDL_FRect was;
    static float since = -10.0f;
    if (!glow.on) return;
    fade *= glow.k;
    mote_make();
    if (!mote_tex) return;
    float t = test_menu_script ? (float)menu_script_passes / 60.0f : (float)SDL_GetTicks() / 1000.0f, S = m_S;
    const SDL_FRect *b = &glow.box;
    if (b->x != was.x || b->y != was.y || b->w != was.w) { was = *b; since = t; }
    float flash = fmaxf(0.0f, 1.0f - (t - since) / 0.40f);
    int nv = 0, ni = 0;
    const SDL_FColor gold = {1.0f, 0.80f, 0.36f, 1.0f}, pale = {1.0f, 0.96f, 0.82f, 1.0f}, teal = {0.50f, 0.95f, 0.90f, 1.0f};
    SDL_FColor c = gold;
    c.a = (0.13f + 0.07f * sinf(t * 2.2f) + 0.40f * flash * flash) * fade;      /* the breath */
    p_sprite(v, ix, &nv, &ni, b->x + b->w / 2.0f, b->y + b->h / 2.0f, b->w * 0.66f, 0, 0, b->h * 1.9f, c, c, 0.0f, 1.0f);
    for (int j = 0; j < RUNNERS; j++)                                           /* round the edge */
        for (int q = 0; q < TAIL; q++) {
            float x, y, k = 1.0f - (float)q / TAIL;
            box_point(b, glow.r, t / 3.4f + (float)j / RUNNERS - (float)q * 0.0028f, &x, &y);
            c = q < 4 ? pale : gold;
            c.a = k * k * 0.55f * fade;
            float r = (0.9f + 2.1f * k) * S;
            p_sprite(v, ix, &nv, &ni, x, y, r, 0, 0, r, c, c, 0.0f, 1.0f);
        }
    const char *turn = setting("ui.particle_angle");
    float deg = *turn ? (float)SDL_atof(turn) : 35.0f;
    for (int i = 0; i < SPARKS; i++) {                                          /* off the edge, and gone */
        uint32_t id = (uint32_t)i + 500u;
        float life = 0.9f + 1.3f * p_rand(id, 0, 1), at = t / life + p_rand(id, 0, 2), u = at - floorf(at);
        uint32_t n = (uint32_t)floorf(at);
        float x, y, a = (deg + (p_rand(id, n, 4) - 0.5f) * 70.0f) * 0.0174533f, far = (8.0f + 20.0f * p_rand(id, n, 5)) * S;
        float go = (1.0f - (1.0f - u) * (1.0f - u)) * far, pick = p_rand(id, n, 6);
        box_point(b, glow.r, p_rand(id, n, 3), &x, &y);
        c = pick < 0.6f ? gold : pick < 0.85f ? pale : teal;
        c.a = fminf(1.0f, u * 7.0f) * powf(1.0f - u, 1.2f) * (0.75f + 0.25f * p_rand(id, n, 7)) * fade;
        float r = (1.4f + 2.4f * p_rand(id, n, 8)) * (1.0f - 0.45f * u) * S;
        p_sprite(v, ix, &nv, &ni, x + cosf(a) * go, y - sinf(a) * go, r, 0, 0, r, c, c, 0.0f, 1.0f);
    }
    SDL_RenderGeometry(renderer, mote_tex, v, nv, ix, ni);
}

/* deep space, the stars, the logo where the layout has it (or the star emblem);
 * S render pixels per unit, t seconds; hide: another screen is over it (the
 * stars alone behind Settings: the logo would only show round its edges) */
static void launcher_backdrop(int ow, int oh, float S, float t, const LaunchLayout *L, int hide) {
    float ex = L->logo_cx * S, ey = L->logo_cy * S;
    static SDL_Vertex v[N_BG_STARS * 12];
    static int ix[N_BG_STARS * 18];
    int nv = 0, ni = 0;
    SDL_FColor top = {0.047f, 0.086f, 0.25f, 1.0f}, low = {0.008f, 0.012f, 0.047f, 1.0f};
    quad(v, ix, &nv, &ni, 0, 0, (float)ow, (float)oh, top);
    v[2].color = v[3].color = low;                    /* a navy sky, darker below */
    SDL_RenderGeometry(renderer, NULL, v, nv, ix, ni);
    nv = ni = 0;
    for (int i = 0; i < N_BG_STARS; i++) {
        const BgStar *st = &bg_stars[i];
        float x = st->x - t * st->drift;
        x = (x - floorf(x)) * (float)ow;
        float y = st->y * (float)oh, tw = 0.5f + 0.5f * sinf(t * st->rate + st->phase);
        float h = fmaxf(0.6f, st->size * S * 0.32f);
        SDL_FColor c = {st->r, st->g, st->b, (0.25f + 0.75f * tw) * (0.35f + 0.65f * fminf(1.0f, st->size))};
        quad(v, ix, &nv, &ni, x - h, y - h, x + h, y + h, c);
        if (st->size > 0.9f) {
            float L = h * 4.0f * (0.7f + 0.3f * tw), w = fmaxf(0.5f, h * 0.3f);
            c.a *= 0.55f;
            quad(v, ix, &nv, &ni, x - L, y - w, x + L, y + w, c);
            quad(v, ix, &nv, &ni, x - w, y - L, x + w, y + L, c);
        }
    }
    SDL_RenderGeometry(renderer, NULL, v, nv, ix, ni);
    particles_draw(ow, oh, S, t);
    if (hide) return;
    {   /* the MotaviaWorks mark, bottom right (PsiLok, 2026-12-04: "Place the MotaviaWorks logo at a proper corner") */
        float w = LAUNCH_MARK_W * S, e = LAUNCH_MARK_EDGE * S;
        mwlogo_mark(renderer, (float)ow - e - w / 2.0f, (float)oh - e - w * 0.325f, w);
    }
    if (L->logo_w > 0.0f) {
        float lw = L->logo_w * S, lh = L->logo_h * S, k = 1.0f;
        logo_make((int)ceilf(lw));
        if (logo_glow_tex) {                              /* the backlight, breathing a little */
            SDL_FRect d = {ex - lw / 2 - logo_glow_x * lw, ey - lh / 2 - logo_glow_y * lh,
                           lw * (1.0f + 2.0f * logo_glow_x), lh * (1.0f + 2.0f * logo_glow_y)};
            /* (the game's own logo is gold already: less of the light behind it than the artwork's black letters need) */
            draw_lit(logo_glow_tex, &d, k * (logo_from > 1 ? 0.55f : 1.0f) * (0.86f + 0.14f * sinf(t * 1.3f + 0.8f)));
        }
        if (logo_tex) {
            SDL_FRect d = {ex - lw / 2, ey - lh / 2, lw, lh};
            draw_lit(logo_tex, &d, k);
            return;
        }
    }
    float side = EMBLEM_SIDE * S;
    emblem_make((int)ceilf(side));
    if (halo_tex) {
        float hs = side * 1.9f;
        SDL_FRect d = {ex - hs / 2, ey - hs / 2, hs, hs};
        SDL_SetTextureAlphaModFloat(halo_tex, 0.75f + 0.25f * sinf(t * 1.3f + 0.8f));
        SDL_RenderTexture(renderer, halo_tex, NULL, &d);
    }
    if (emblem_tex) {
        float es = side * (1.0f + 0.015f * sinf(t * 1.3f));
        SDL_FRect d = {ex - es / 2, ey - es / 2, es, es};
        SDL_RenderTexture(renderer, emblem_tex, NULL, &d);
    }
}

/* Which logo the launcher shows (PsiLok, 2026-12-20: "I'd like to replace the current logo with that" -- the game's
 * own, from the title screen): the logo of the cartridge installed, read from the player's ROM, with the port's IV
 * and RECOMP beside it as on its title screen; PsiLok's artwork while there is no ROM, or if it can't be read, or
 * with ui.logo = art. The game's is kept eight times its size, each pixel a square, so it is made smaller for the
 * window as the artwork is and its pixels stay sharp. */
#define LOGO_ROM_UP 8
static void logo_pick(void) {
    static int failed;
    if (!logo_art_px) return;                        /* (no artwork: the star, as ever) */
    int want = rom_ready && SDL_strcasecmp(setting("ui.logo"), "art") ? 2 + psiv_cart : 1;
    if (want == failed) want = 1;
    if (want == logo_from) return;
    int w = 0, h = 0;
    if (want > 1 && (!m68k_rom || m68k_rom_size != rom_size))
        bus_init(rom_buf, rom_size);                 /* (the launcher's music puts the ROM there; without it) */
    uint8_t *px = want > 1 ? filmart_logo(3, &w, &h) : NULL;
    uint32_t *up = px ? malloc((size_t)w * (size_t)h * LOGO_ROM_UP * LOGO_ROM_UP * 4) : NULL;
    if (want > 1 && !up) {
        SDL_Log("launcher: the game's logo couldn't be read from the ROM: the port's artwork instead");
        free(px);
        failed = want;
        want = 1;
        if (want == logo_from) return;
    }
    free(logo_rom_px);
    logo_rom_px = up;
    if (up) {
        for (int y = 0; y < h * LOGO_ROM_UP; y++)
            for (int x = 0; x < w * LOGO_ROM_UP; x++) {
                const uint8_t *s = px + ((size_t)(y / LOGO_ROM_UP) * (size_t)w + (size_t)(x / LOGO_ROM_UP)) * 4;
                up[(size_t)y * (size_t)w * LOGO_ROM_UP + (size_t)x] = (uint32_t)s[3] << 24 | (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2];
            }
        free(px);
        logo_px = up;
        logo_sw = w * LOGO_ROM_UP;
        logo_sh = h * LOGO_ROM_UP;
    } else {
        logo_px = logo_art_px;
        logo_sw = logo_art_w;
        logo_sh = logo_art_h;
    }
    logo_from = want;
    logo_tw = 0;                                     /* (its textures: made again, logo_make) */
}

/* the launcher's picture, drawn (not shown); shade: black over it, 0..1 (the fades in and out) */
static uint64_t scene_flash_ns;            /* a Menu transition's flash: when it struck (SDL_GetTicksNS), 0 none */
#define SCENE_FLASH_MS 560.0f              /* ... the white, fading off the menu */
static void scene_flash_draw(int ow, int oh) {   /* a scene's flash, going: over the launcher; over the game's first frames */
    if (!scene_flash_ns) return;
    float k = (float)(SDL_GetTicksNS() - scene_flash_ns) / 1e6f / SCENE_FLASH_MS;
    if (k >= 1.0f) { scene_flash_ns = 0; return; }
    float a = (1.0f - k) * (1.0f - k);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, (Uint8)(a * 255.0f));
    SDL_FRect all = {0, 0, (float)ow, (float)oh};
    SDL_RenderFillRect(renderer, &all);
}
static void launcher_paint(uint64_t t0, float shade) {
    int ow, oh;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    logo_pick();
    float S = launch_scale(ow, oh);
    LaunchLayout L = launch_layout((float)ow / S, (float)oh / S);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    launcher_backdrop(ow, oh, S, test_menu_script ? (float)menu_script_passes / 60.0f : (float)(((double)scene_now() / 1e6 - (double)t0) / 1000.0),
                      &L, menu_screen != MENU_LAUNCHER && !scene_through);
    if (scene_through != 1) menu_draw();
    if (shade > 0.0f) {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, (Uint8)(fminf(shade, 1.0f) * 255.0f));
        SDL_FRect all = {0, 0, (float)ow, (float)oh};
        SDL_RenderFillRect(renderer, &all);
    }
    scene_flash_draw(ow, oh);
}
/* ... and shown */
static void launcher_present(uint64_t t0, float shade) {
    launcher_paint(t0, shade);
    test_shots();
    scene_show();
}

/* The launcher's music: "Her Last Breath" (the game's song $A4), played from
 * the ROM by the game's own sound driver while the game itself has not been
 * started (frame.h: frame_song_start, frame_song_tick). It needs the ROM, so
 * a first run with none installed is silent; your own file for that song, or
 * the Algol chip, plays it if Settings says so, as in the game. The driver
 * ticks by the clock, 59.92 times a second, whatever the launcher's own
 * pace. Before the game starts the machine is reset (bus_init) and the
 * processor's registers cleared, so it boots exactly as it always did. */
static int launcher_music;                 /* the driver is running */
static uint64_t launcher_tick_at;          /* when its next tick is due */

static float launcher_music_level = 1.0f;  /* down to 0 when it is switched off */
/* While it plays, twice the usual sound is kept queued: the launcher's own
 * picture can take most of the usual 50 ms to draw (pushes up to 47 ms
 * apart were logged on a fast PC), and here the delay is heard by no one. */
static int launcher_cushion;               /* the usual cushion, kept while it is doubled (0: it is not) */
static void launcher_music_fade(float k);
static void launcher_music_stop(void);
/* A sound effect of the launcher's own (Load game's two), from the ROM by the same driver: asked
 * for at the next run, over the song; with the music switched off the driver is started for the
 * effect alone and stopped again when it has sounded (`ms`: how long it lasts). */
static int launcher_sfx_pending;           /* the game's sound ID, 0: none */
static uint64_t launcher_sfx_until;        /* one is sounding until then (SDL_GetTicksNS) */
static int launcher_song_on;               /* the song has been asked of the running driver */
static void launcher_sfx(int id, int ms) {
    launcher_sfx_pending = id;
    launcher_sfx_until = SDL_GetTicksNS() + (uint64_t)ms * 1000000ull;
}

/* A quip from the party as the voiced scenes come on -- a pack just installed, or Scene voices switched on
 * (PsiLok's idea): one of the pack's own (scenevox_quip), its words shown under the settings while it
 * sounds. The game is held while a menu is up, and the launcher is silent without its music, so the sound
 * goes straight to the device; with the launcher's music playing, through the voices' mixer. */
static void voice_quip(void) {
    const char *who, *text;
    int frames = 0;
    if (classic_mode() || !SDL_strcasecmp(setting("enhance.scene_voices"), "off")) return;
    const int16_t *pcm = scenevox_quip(&who, &text, &frames);
    if (!pcm || frames <= 0) return;
    snprintf(quip_line, sizeof quip_line, "%s: \"%s\"", who, text);
    quip_until = SDL_GetTicks() + (uint64_t)frames * 1000 / SOUND_RATE + 1800;
    SDL_Log("quip: %s", quip_line);
    if (!audio) return;
    if (launcher_music) { scenevox_say(pcm, frames); return; }
    float g = scenevox_gain() * (float)setting_int("audio.voices") / 100.0f;
    int16_t *buf = malloc((size_t)frames * 4);
    if (!buf) return;
    for (int i = 0; i < frames * 2; i++) {
        float v = (float)pcm[i] * g;
        buf[i] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
    }
    SDL_PutAudioStreamData(audio, buf, frames * 4);
    free(buf);
    quip_direct_until = SDL_GetTicks() + (uint64_t)frames * 1000 / SOUND_RATE;
}

static int launcher_song_id;               /* the song asked of the driver */
/* the Jukebox's source to the sound (src -1: Settings' again); a change starts the song over, so it
 * starts clean on the other (the file starts with its song) */
static void jukebox_apply(int src) {
    if (src == jukebox_applied) return;
    jukebox_applied = src;
    if (src < 0) apply_enhancements();
    else {
        char dir[1100];
        path_in_home(dir, sizeof dir, "music");
        algol_set_version(src == JB_ALGOL ? 2 : 1);
        algol_set_enabled(src == JB_ALGOL || src == JB_PROTO);
        music_set_folder(src == JB_PACK ? dir : NULL);
    }
    if (launcher_music && launcher_song_id) frame_song_request(launcher_song_id);
}
static uint64_t launcher_run_at;           /* when it was last run */
static void launcher_music_go(uint64_t now);
static void launcher_music_run(void) {
    uint64_t now = SDL_GetTicksNS();
    launcher_music_go(now);
    launcher_run_at = now;
}
static void launcher_music_go(uint64_t now) {
    int wanted = SDL_strcasecmp(setting("audio.launcher_music"), "off") != 0 || jukebox_song;
    int song = jukebox_song ? jukebox_song : launcher_song();   /* (the Jukebox's, or the launcher's own) */
    jukebox_apply(jukebox_song ? jukebox_src : -1);
    int pending = launcher_sfx_pending;
    launcher_sfx_pending = 0;
    if (!launcher_music) {
        if (!rom_ready || !audio || (!wanted && !pending)) return;
        bus_init(rom_buf, rom_size);
        frame_song_start(wanted ? song : pending);   /* (the effect alone: the driver's first request) */
        if (!wanted) pending = 0;
        launcher_song_on = wanted;
        launcher_song_id = wanted ? song : 0;
        launcher_music = 1;
        launcher_tick_at = now;
        launcher_music_level = 1.0f;
        launcher_cushion = audio_target;
        audio_target *= 2;
    }
    if (pending) frame_song_request(pending);
    if (wanted && (!launcher_song_on || launcher_song_id != song)) {   /* switched on while the driver ran for an
                                                      * effect, or another song chosen in the Jukebox */
        frame_song_request(song);
        launcher_song_on = 1;
        launcher_song_id = song;
    }
    if (!wanted && !launcher_song_on && now < launcher_sfx_until) {
        /* the music is off and an effect is sounding: the driver runs on for it */
    } else if (!wanted) {                            /* switched off (its note, M): out over a quarter of a second */
        launcher_music_level -= fminf((float)(now - launcher_run_at) / 2.7e8f, 0.2f);
        if (launcher_music_level <= 0.0f || !launcher_song_on) { launcher_music_stop(); return; }
        launcher_music_fade(launcher_music_level);
    } else if (launcher_music_level < 1.0f) {        /* and on again before it had gone */
        launcher_music_level = 1.0f;
        launcher_music_fade(1.0f);
    }
    if (backgrounded || now > launcher_tick_at + 8 * NTSC_FRAME_NS) launcher_tick_at = now;   /* away, or a long stall: no catching up */
    for (int n = 0; now >= launcher_tick_at && n < 4; n++) {
        frame_song_tick();
        launcher_tick_at += NTSC_FRAME_NS;
    }
}

/* the sound's level as the launcher fades to black: 1 down to 0 */
static void launcher_music_fade(float k) {
    if (launcher_music && audio)
        SDL_SetAudioStreamGain(audio, (float)setting_int("audio.volume") / 100.0f * (k < 0.0f ? 0.0f : k));
}

static void launcher_music_stop(void) {
    jukebox_song = 0;
    jukebox_apply(-1);                               /* (Settings' sound for the game) */
    if (!launcher_music) return;
    launcher_music = 0;
    launcher_song_id = 0;
    if (launcher_cushion) { audio_target = launcher_cushion; launcher_cushion = 0; }
    if (audio) SDL_ClearAudioStream(audio);
    audio_rest();
    apply_audio();                                   /* the volume back */
    memset(&m68k, 0, sizeof m68k);                   /* the processor as it was: nothing has run */
}

static int launch_has_continue(void) { return cont.ok; }

/* ------------------------------------------------------------------ the opening film
 * An optional pack: opening/opening.film (a clip, clip.h: 480 x 270 at 15 pictures a second), opening.wav and
 * opening.cues (the game's pictures over it, from the ROM: filmart.h) in the player's folder. With one, Start game asks (MENU_START): the title as it is, or the film, which is played
 * here, before the console is switched on; then the title goes by unseen to a new game, as Continue's to a save.
 * Any button says how to skip it, and the same again does. */

static int film_there(void) {
    char p[1100];
    path_in_home(p, sizeof p, "opening/opening.film");
    return file_exists(p);
}

static void film_press(void) {
    uint64_t now = SDL_GetTicks();
    if (film_attract) { film_skip = 2; return; }       /* (nobody asked for it: one press and it goes) */
    if (now < film_asked) return;                      /* (the press that started it, still held) */
    film_skip = film_skip == 1 && now - film_asked < 4000 ? 2 : film_skip == 2 ? 2 : 1;
    film_asked = now;
}

static int film_legend(void) {                       /* all of it in space, nothing drawn (legend.h) */
    const char *how = setting("enhance.film_space");
    return SDL_strcasecmp(how, "off") && SDL_strcasecmp(how, "mixed");
}
static int film_space_there(void) {                  /* ... or its front pictures, clear where its space shows through (filmspace.h) */
    char p[1100];
    path_in_home(p, sizeof p, "opening/opening.over");
    return film_legend() || (SDL_strcasecmp(setting("enhance.film_space"), "off") && file_exists(p));
}
static int film_space(int wait_ms);
static void film_space_done(int legend) { if (legend) legend_done(); else space_done(); }
static void film_play(void) {
    char p[1100];
    ClipReader r, o = {0};
    path_in_home(p, sizeof p, "opening/opening.film");
    if (!clip_reader_open(p, &r)) { SDL_Log("opening film: %s can't be read", p); return; }
    menu_screen = MENU_FILM;
    menu_sel = 0;
    n_menu_hits = 0;                                   /* (a tap anywhere is a press) */
    menu_panel = (SDL_FRect){0, 0, 0, 0};
    film_skip = 0;
    film_asked = SDL_GetTicks() + 10000;
    /* its scenes in space: flown through, once what they need is made (a moment in the dark for it, if it has only been
     * begun: tour_prepare); until then as they are drawn in the film itself */
    int space = 0, passed = 0, legend = film_legend();
    if (legend) {                                      /* (the whole of it: a longer moment in the dark, if need be) */
        space = film_space(film_attract ? 6000 : 20000);
        if (space < 0) legend = 0;
    } else if (film_space_there()) {
        path_in_home(p, sizeof p, "opening/opening.over");
        if (clip_reader_open(p, &o) && o.w == r.w && o.h == r.h && o.n == r.n && o.fps == r.fps) space = film_space(film_attract ? 0 : 2500);
        else { clip_reader_close(&o); memset(&o, 0, sizeof o); space = -1; }
    } else space = -1;
    SDL_Texture *front = space < 0 || legend ? NULL : SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, r.w, r.h);
    SDL_Texture *tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, r.w, r.h), *big = NULL;
    uint32_t *pic = malloc((size_t)r.w * (size_t)r.h * 4);
    if (!tex || !pic) {
        if (tex) SDL_DestroyTexture(tex);
        if (front) SDL_DestroyTexture(front);
        free(pic);
        clip_reader_close(&r);
        if (o.px) clip_reader_close(&o);
        if (space > 0) film_space_done(legend);
        return;
    }
    if (front) SDL_SetTextureScaleMode(front, SDL_SCALEMODE_PIXELART);
    path_in_home(p, sizeof p, "opening/opening.cues");
    char *cues = SDL_LoadFile(p, NULL);                /* (ends with a 0) */
    bus_init(rom_buf, rom_size);                       /* (the ROM, if the launcher's music did not need it) */
    int arts = cues ? filmart_load(cues) : 0;
    SDL_free(cues);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    int big_k = 0;
    /* its sound, whole, in a stream of its own */
    SDL_AudioStream *snd = NULL;
    SDL_AudioSpec spec;
    Uint8 *wav = NULL;
    Uint32 wav_len = 0;
    path_in_home(p, sizeof p, "opening/opening.wav");
    if (SDL_LoadWAV(p, &spec, &wav, &wav_len) && (snd = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL)) != NULL) {
        SDL_PutAudioStreamData(snd, wav, (int)wav_len);
        SDL_FlushAudioStream(snd);
    }
    SDL_free(wav);
    float vol = (float)setting_int("audio.volume") / 100.0f;
    if (snd) { SDL_SetAudioStreamGain(snd, vol); SDL_ResumeAudioStreamDevice(snd); }
    /* Its words spoken (PsiLok, 2026-12-04: "with the voice pack turned on, have it speak the opening cinematic"): the
     * pack's narrator (dist/narrate.py) has the title's story and the prologue as passages cued by the game's counter;
     * here each starts as the film's words come to the passage's first line (the ROM's lines, as filmart lists them --
     * every passage begins where a saying does), in a stream of its own, the film's music down a little under it. */
    static const struct { int first; const char *cue; } FILM_VOICE[] = {
        {0, "@T:24"}, {2, "@T:72"}, {4, "@T:120"}, {6, "@T:168"}, {8, "@P:1"}, {10, "@P:4"}, {16, "@P:11"},
        {21, "@P:16"}, {26, "@P:22"}, {31, "@P:28"}, {32, "@P:30"}, {35, "@P:33"}, {39, "@P:38"}};
    SDL_AudioStream *voice = NULL;
    int said = 0, voiced = 0;                          /* the sayings passed; passages spoken */
    float duck = 1.0f;
    {
        double a, b;
        int first, any = 0;
        for (int i = 0; filmart_saying(i, &a, &b, &first) && !any; i++)
            for (size_t k = 0; k < sizeof FILM_VOICE / sizeof FILM_VOICE[0]; k++) {
                int n;
                if (FILM_VOICE[k].first == first && scenevox_cue_clip(FILM_VOICE[k].cue, &n)) any = 1;
            }
        const SDL_AudioSpec vs = {SDL_AUDIO_S16, 2, SOUND_RATE};
        if (any && (voice = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &vs, NULL, NULL)) != NULL) {
            SDL_SetAudioStreamGain(voice, vol * scenevox_gain());
            SDL_ResumeAudioStreamDevice(voice);
        }
    }
    film_asked = SDL_GetTicks() + 900;
    film_now = 0.0;
    scene_begin(SCENE_MOST);
    uint64_t t0 = scene_now(), leaving = 0, passes = 0;
    int word_lines = 0, sayings = filmart_sayings(&word_lines);
    SDL_Log("opening film: %d pictures, %.1f s, %d from the ROM, its words %d times (%d lines)", r.n, (double)r.n / r.fps, arts, sayings, word_lines);
    int over = 0, shown = 0;                           /* the last one shown had some of the game's on it; how often the window was drawn */
    double slow = 0.0;
    uint64_t was = t0;
    for (;;) {
        handle_events(NULL, 0, 0);
        if (test_menu_script) menu_script_step();
        if (film_skip == 2 && !leaving) leaving = SDL_GetTicksNS();
        if (!film_attract) tour_prepare(0);                /* (what comes after it, made ready meanwhile) */
        float out = leaving ? (float)(SDL_GetTicksNS() - leaving) / 4.0e8f : 0.0f;
        double before = film_now;
        double now = test_menu_script ? (double)passes++ / r.fps : (double)(int64_t)(scene_now() - t0) / 1e9;
        film_now = now;
        int at = (int)(now * r.fps + 1e-6);
        if (at >= r.n || out >= 1.0f) break;
        int read = 0, ok = 1;
        while (ok && r.k <= at) { ok = clip_reader_next(&r); read |= ok; }
        if (!ok) break;
        int out_there = 0;
        if (legend) {                                  /* (as it is drawn, till a scene of it begins and it is made by then) */
            if (!space && legend_cut(before, now) && (space = film_space(0)) < 0) legend = 0;
            out_there = space > 0 ? 2 : 0;
        } else if (space >= 0) {                       /* (between its scenes: is it made by now?) */
            if (!space && !space_shot(now)) space = film_space(0);
            out_there = space > 0 ? space_shot(now) : 0;
            int more = 0;
            while (o.k <= at && clip_reader_next(&o)) more = 1;
            if (more && front) {
                for (int i = 0; i < o.w * o.h; i++) {
                    uint32_t v = o.px[i], cr = v >> 11, cg = v >> 5 & 63, cb = v & 31;
                    pic[i] = v == 0xF81Fu ? 0 : 0xFF000000u | (cr << 3 | cr >> 2) << 16 | (cg << 2 | cg >> 4) << 8 | (cb << 3 | cb >> 2);   /* (0xF81F: clear) */
                }
                SDL_UpdateTexture(front, NULL, pic, o.w * 4);
            }
        }
        int art = filmart_active(now);
        if (out_there == 2) { passed |= read; read = art = 0; }   /* (the film's own picture isn't seen) */
        else { read |= passed; passed = 0; }
        if (read || art || (over && out_there != 2)) {
            for (int i = 0; i < r.w * r.h; i++) {
                uint32_t v = r.px[i], cr = v >> 11, cg = v >> 5 & 63, cb = v & 31;
                pic[i] = 0xFF000000u | (cr << 3 | cr >> 2) << 16 | (cg << 2 | cg >> 4) << 8 | (cb << 3 | cb >> 2);
            }
            if (art) filmart_draw(pic, r.w, r.h, now);
            SDL_UpdateTexture(tex, NULL, pic, r.w * 4);
            over = art;
        }
        if (voice) {                                   /* a passage's first line come: its voice */
            double a, b;
            int first;
            while (filmart_saying(said, &a, &b, &first) && now >= a) {
                said++;
                for (size_t k = 0; k < sizeof FILM_VOICE / sizeof FILM_VOICE[0]; k++) {
                    int n = 0;
                    const int16_t *pcm = FILM_VOICE[k].first == first ? scenevox_cue_clip(FILM_VOICE[k].cue, &n) : NULL;
                    if (pcm && !leaving && now < b) {
                        SDL_ClearAudioStream(voice);   /* (one before it, still going: this one now) */
                        SDL_PutAudioStreamData(voice, pcm, n * 4);
                        SDL_Log("opening film: the narrator, %s at %.1f s", FILM_VOICE[k].cue, now);
                        voiced++;
                    }
                }
            }
            float to = SDL_GetAudioStreamQueued(voice) > 0 ? 0.7f : 1.0f;   /* the music under the voice */
            duck += (to - duck) * (1.0f - expf((float)(before - now) * 9.0f));
            SDL_SetAudioStreamGain(voice, vol * scenevox_gain() * (1.0f - out));
        }
        if (snd) SDL_SetAudioStreamGain(snd, vol * duck * (1.0f - out));
        /* enlarged whole steps first, so that its pixels stay even at any size of window */
        int ow, oh;
        SDL_GetRenderOutputSize(renderer, &ow, &oh);
        float s = fminf((float)ow / (float)r.w, (float)oh / (float)r.h);
        SDL_FRect dst = {floorf(((float)ow - (float)r.w * s) / 2), floorf(((float)oh - (float)r.h * s) / 2), (float)r.w * s, (float)r.h * s};
        film_dst = dst;
        film_whole = out_there == 2;
        if (out_there) {                             /* its space, the drawn picture before it */
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_PIXELART);
            if (legend) legend_draw(&dst, now);
            else space_draw(&dst, now, out_there == 2 ? front : tex);
            SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
        }
        int k = (int)ceilf(s - 0.001f);
        if (k < 1) k = 1;
        if (k > 8) k = 8;
        if (!out_there && k != big_k) {
            if (big) SDL_DestroyTexture(big);
            big = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, r.w * k, r.h * k);
            if (big) SDL_SetTextureScaleMode(big, SDL_SCALEMODE_LINEAR);
            big_k = k;
        }
        if (!out_there) {
            if (big) {
                SDL_SetRenderTarget(renderer, big);
                SDL_RenderTexture(renderer, tex, NULL, NULL);
                SDL_SetRenderTarget(renderer, NULL);
            }
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            SDL_RenderTexture(renderer, big ? big : tex, NULL, &dst);
        }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        menu_draw();                                 /* its words, and how to skip it */
        if (out > 0.0f) {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, (Uint8)(fminf(out, 1.0f) * 255.0f));
            SDL_FRect all = {0, 0, (float)ow, (float)oh};
            SDL_RenderFillRect(renderer, &all);
        }
        test_shots();
        scene_show();
        scene_wait(4);
        uint64_t n = SDL_GetTicksNS();
        if (shown++ && (double)(n - was) / 1e6 > slow) slow = (double)(n - was) / 1e6;
        was = n;
    }
    SDL_Log("opening film: %s after %.1f s%s (shown %d times, the longest %.0f ms)", leaving ? "skipped" : "over", (double)(SDL_GetTicksNS() - t0) / 1e9,
            voice ? "" : " (no voice)", shown, slow);
    if (voice) SDL_Log("opening film: %d passages spoken by the voice pack's narrator", voiced);
    if (snd) SDL_DestroyAudioStream(snd);
    if (voice) SDL_DestroyAudioStream(voice);
    if (big) SDL_DestroyTexture(big);
    if (front) SDL_DestroyTexture(front);
    SDL_DestroyTexture(tex);
    free(pic);
    filmart_free();
    clip_reader_close(&r);
    if (o.px) clip_reader_close(&o);
    if (space > 0) film_space_done(legend);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);
}

/* ------------------------------------------------------------------ Menu transitions
 * An option (Settings > Display > Menu transitions: Dramatic; PsiLok's idea, 2026-12-04: "make navigating the menus
 * more dramatic"). The launcher opens on a montage of the game's own story panels and monsters shrinking away into
 * the black, out of which comes one of three openings with the MotaviaWorks mark, each in its turn, and "a fan project
 * by MotaviaWorks and fans" (and the small print, "Not affiliated with or endorsed by SEGA."), the launcher's own song
 * from its first note; then the view flies through the mark's M into the menu (scene_open, mwlogo.c; the montage PsiLok,
 * 12-04, in place of a first opening on a battle; the openings 12-23, in place of the gold name the Rappies rode).
 * A save started -- Continue, or one picked in Load game (PsiLok, 12-04: "I'd like to do that [as] a game continues or
 * loads from a save"; before that, Load game itself dived down Motavia to the party walking Uzo's sand spit) -- dives
 * down the map of the planet it was made on, from the planet whole to the spot it was made at, the party's leader
 * standing there (made in a town, a cave or a tower: at its door on the world map), through clouds on the way down,
 * and the game comes up out of a flash -- or, a save made in a place, dissolves in as its door draws nearer
 * (scene_start; PsiLok, 12-04: "maybe a dissolve, or possible through clouds"). The planets' maps are made from the player's ROM with the settings' previews, only once the
 * option is on (PREVIEWS: lmota, ldezo, lryk; headless.c --preview-scene walk --walk-world N --map-pic 0:whole);
 * until they are there, and for a save made in space (Zelan, Kuran, the Air Castle), a save starts as it always did.
 * Any button, click or tap cuts to the flash. */
#define START_IN   0.30f                   /* s: the planet comes up over the launcher */
#define START_DIVE 2.00f                   /* ... the dive ends (from the start) */
#define START_PAN  0.80f                   /* ... the planet's middle has given way to the spot by this much of it */
#define START_LAND 0.40f                   /* ... the leader comes up on the spot over the dive's last this */
#define START_HOLD 0.45f                   /* ... and stands there this long; then the game */
#define START_DISSOLVE 0.85f               /* s: a save made in a place: its door nearer and the place through it, from the
                                            * dive's last picture (one on the world map: a flash, the view the same) */
static int scene_open_done;                /* the opening: once a run */
static uint64_t open_lt0;                  /* the launcher's clock as the opening leaves it (its sky goes on from there) */

/* (Android too, since 12-04 -- PsiLok: "The odin dosent play the dramatic intro": the opening is drawn from the ROM
 * there as anywhere; the planets' maps can't be made there (no second program), so a save starts as it always did) */
static int transitions_on(void) {
    return !classic_mode() && !SDL_strcasecmp(setting("enhance.menu_transitions"), "dramatic");
}
static void apply_transitions(void) { previews_start(); }

static int transition_clip(const char *name, char *out, size_t n) {
    int i = preview_index(name);
    if (i < 0) return 0;
    preview_path(i, out, n, 0);
    return file_exists(out);
}
/* a clip's picture (tex, NEAREST) at dst with its pixels even at any size: enlarged whole steps first (into big, kept
 * between calls), then smoothly the rest of the way, as the opening film is */
typedef struct { SDL_Texture *big; int k; } Even;
static void draw_even(Even *e, SDL_Texture *tex, int w, int h, const SDL_FRect *dst, float alpha) {
    int k = (int)ceilf(fmaxf(dst->w / (float)w, dst->h / (float)h) - 0.001f);
    k = k < 1 ? 1 : k > 8 ? 8 : k;
    if (k != e->k) {
        if (e->big) SDL_DestroyTexture(e->big);
        e->big = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w * k, h * k);
        if (e->big) {
            SDL_SetTextureScaleMode(e->big, SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(e->big, SDL_BLENDMODE_BLEND);
        }
        e->k = k;
    }
    SDL_Texture *src = tex;
    if (e->big) {
        SDL_SetRenderTarget(renderer, e->big);
        SDL_SetTextureAlphaModFloat(tex, 1.0f);
        SDL_RenderTexture(renderer, tex, NULL, NULL);
        SDL_SetRenderTarget(renderer, NULL);
        src = e->big;
    }
    SDL_SetTextureAlphaModFloat(src, alpha);
    SDL_RenderTexture(renderer, src, NULL, dst);
}
static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static double scene_time(uint64_t t0, uint64_t *passes) {    /* s since t0 (a test's script: by its passes) */
    return test_menu_script ? (double)(*passes)++ / 60.0 : (double)(int64_t)(scene_now() - t0) / 1e9;
}

/* The opening (PsiLok, 12-04), three parts:
 * - the montage ("a 'marvel theatrical intro' paying homage of the comics"): the game's own story panels and a few of
 *   its monsters, drawn from the ROM, each blown up and out of focus somewhere on the screen, then shrinking away into
 *   the black as it comes sharp, ever more of them ever quicker; a new pick each time. Only the story's start (panels
 *   0x00-0x28: Motavia, up to Zio; PsiLok chose "early story only") and common monsters of that stretch;
 * - out of it, the mark: dug out of Motavia's sand, flown in, or tipped over (M, W, M), two Rappies with it each time, and
 *   the credit's lines (scene_credit, drawn by menu_layout);
 * - through the M into the menu, its words coming in as it nears. */
#define OPEN_BITS       19                         /* the montage: how many go by */
#define OPEN_BIT_FIRST  0.15f                      /* s: the first comes */
#define OPEN_BIT_GAP    0.34f                      /* ... the next this much later, each gap 0.87 of the last ... */
#define OPEN_BIT_GAP_MIN 0.075f                    /* ... down to this */
#define OPEN_BIT_LIFE   1.15f                      /* ... each there this long, from blown up to gone */
#define OPEN_AFTER_BITS 0.70f                      /* the mark's opening starts this long after the last bit's coming */
#define OPEN_CREDIT_IN  0.60f                      /* without the mark (it could not be made): a plain credit fades in over
                                                    * this, is there for as long and a half, and goes; then the flash */
#define OPEN_RAPPY       0x93                      /* the game's number of the bird */
#define OPEN_DESERT      0                         /* ... and of the battle background: Motavia's desert */
#define OPEN_BIRD_UP     8                         /* its pictures, this much enlarged: its pixels stay square however it turns */
#define OPEN_PAD        36                         /* room round a blurred picture for its edge to spread into */
#define BIT_BLURS       3                          /* a montage bit's blur: 2, 4, 8 of its pixels */
static const int OPEN_FOES[] = {0x0C, 0x0E, 0x0F, 0x10, 0x1E, 0x21, 0x22, 0x36, 0x38};   /* Igglanova, Locusta, Fanbite,
                                                    * Grasshound, Crawler, Blob, Zol Slug, Whistle, Sand Newt */
#define OPEN_PANEL_LAST 0x28                       /* the story's panels the montage may show: 0 to this, but ... */
static const int OPEN_PANEL_SKIP[] = {0x29};       /* (... not these: Alys hurt) */

/* three box blurs one way: a, b (W x H, four floats a pixel) and back, ending in b; r its reach */
static void open_box(float *a, float *b, int W, int H, int r, int across) {
    int n = across ? W : H, lines = across ? H : W;
    size_t step = across ? 4 : (size_t)W * 4, line = across ? (size_t)W * 4 : 4;
    float k = 1.0f / (float)(2 * r + 1);
    for (int pass = 0; pass < 3; pass++) {
        float *src = pass == 1 ? b : a, *dst = pass == 1 ? a : b;
        for (int l = 0; l < lines; l++) {
            const float *s = src + (size_t)l * line;
            float *d = dst + (size_t)l * line, sum[4] = {0};
            for (int i = 0; i <= r && i < n; i++)
                for (int q = 0; q < 4; q++) sum[q] += s[(size_t)i * step + q];
            for (int x = 0; x < n; x++) {
                for (int q = 0; q < 4; q++) d[(size_t)x * step + q] = sum[q] * k;
                int in = x + r + 1, out = x - r;
                for (int q = 0; q < 4; q++) {
                    if (in < n) sum[q] += s[(size_t)in * step + q];
                    if (out >= 0) sum[q] -= s[(size_t)out * step + q];
                }
            }
        }
    }
}

/* a picture (RGBA, w x h) blurred -- about a Gaussian of sigma of its pixels (three box blurs each way) -- spread into
 * `pad` of its pixels round it, as a texture; at half its size if `half` (one shown large: quicker, and it doesn't
 * show). opaque: its clear pixels as black. */
static SDL_Texture *open_blur(const uint8_t *rgba, int w, int h, float sigma, int pad, int half, int opaque) {
    int f = half ? 2 : 1, iw = (w + f - 1) / f, ih = (h + f - 1) / f, pd = pad / f, W = iw + 2 * pd, H = ih + 2 * pd;
    float sg = sigma / (float)f;
    int r = (int)floorf((sqrtf(4.0f * sg * sg + 1.0f) - 1.0f) / 2.0f + 0.5f);
    if (r < 1) r = 1;
    float *a = calloc((size_t)W * (size_t)H * 4, sizeof *a), *b = calloc((size_t)W * (size_t)H * 4, sizeof *b);
    uint8_t *out = malloc((size_t)W * (size_t)H * 4);
    SDL_Texture *t = NULL;
    if (a && b && out) {
        for (int y = 0; y < ih; y++)                 /* colours by their alpha, so an edge goes to clear, not black */
            for (int x = 0; x < iw; x++) {
                float v[4] = {0};
                for (int dy = 0; dy < f; dy++)
                    for (int dx = 0; dx < f; dx++) {
                        int X = x * f + dx, Y = y * f + dy;
                        if (X >= w || Y >= h) continue;
                        const uint8_t *c = &rgba[((size_t)Y * w + X) * 4];
                        float al = opaque ? 1.0f : (float)c[3] / 255.0f;
                        v[0] += c[0] * al; v[1] += c[1] * al; v[2] += c[2] * al; v[3] += al;
                    }
                float *d = &a[((size_t)(y + pd) * W + x + pd) * 4];
                for (int q = 0; q < 4; q++) d[q] = v[q] / (float)(f * f);
            }
        open_box(a, b, W, H, r, 1);
        open_box(b, a, W, H, r, 0);
        for (size_t i = 0, n = (size_t)W * (size_t)H; i < n; i++) {   /* (the passes end in a) */
            const float *v = &a[i * 4];
            uint8_t *o = &out[i * 4];
            float al = v[3] > 1e-4f ? v[3] : 1.0f;
            for (int q = 0; q < 3; q++) { float c = v[q] / al; o[q] = (uint8_t)(c >= 255.0f ? 255 : c <= 0.0f ? 0 : c + 0.5f); }
            o[3] = (uint8_t)(v[3] >= 1.0f ? 255 : v[3] <= 0.0f ? 0 : v[3] * 255.0f + 0.5f);
        }
        if ((t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, W, H)) != NULL) {
            SDL_UpdateTexture(t, NULL, out, W * 4);
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
        }
    }
    free(a); free(b); free(out);
    return t;
}

/* a picture drawn `at` steps out of focus (0 sharp, nb the most; between two, the two crossfaded) at d, A strong:
 * the sharp one by ev (pixels even) if given, else as it is; the blurred ones pad_px wider round */
static void open_focus_draw(SDL_Texture *sharp, Even *ev, int w, int h, SDL_Texture *const *blur, int nb,
                            const SDL_FRect *d, float pad_px, float at, float A) {
    int lo = (int)floorf(at);
    float frac = at - (float)lo;
    if (lo >= nb) { lo = nb; frac = 0.0f; }
    if (lo < 0) { lo = 0; frac = 0.0f; }
    for (int pass = 0; pass < 2; pass++) {
        int b = lo + pass;
        float a = pass ? A * frac : A;
        if (a <= 0.0f || b > nb) continue;
        if (b == 0) {
            if (ev) draw_even(ev, sharp, w, h, d, a);
            else { SDL_SetTextureAlphaModFloat(sharp, a); SDL_RenderTexture(renderer, sharp, NULL, d); }
        } else {
            SDL_SetTextureAlphaModFloat(blur[b - 1], a);
            SDL_RenderTexture(renderer, blur[b - 1], NULL,
                              &(SDL_FRect){d->x - pad_px, d->y - pad_px, d->w + 2.0f * pad_px, d->h + 2.0f * pad_px});
        }
    }
}

typedef struct { SDL_Texture *sharp, *blur[BIT_BLURS]; int w, h, panel; float t0, k0, ox, oy; } OpenBit;

/* the montage's pictures: a new pick each time (panels, now and then a monster), and when and where each comes */
static int open_bits_make(OpenBit *bits, float *last) {
    static uint64_t seed;
    seed ^= SDL_GetTicksNS() * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E5ull;
#define OPEN_RAND() (seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17, (float)(seed >> 40) / 16777216.0f)
    int panels[OPEN_PANEL_LAST + 1], np = 0, foes[sizeof OPEN_FOES / sizeof OPEN_FOES[0]], nf = 0, n = 0;
    for (int k = 0; k <= OPEN_PANEL_LAST; k++) {
        int skip = 0;
        for (size_t q = 0; q < sizeof OPEN_PANEL_SKIP / sizeof OPEN_PANEL_SKIP[0]; q++) skip |= OPEN_PANEL_SKIP[q] == k;
        if (!skip) panels[np++] = k;
    }
    for (size_t q = 0; q < sizeof OPEN_FOES / sizeof OPEN_FOES[0]; q++) foes[nf++] = OPEN_FOES[q];
    for (int k = np - 1; k > 0; k--) { int r = (int)(OPEN_RAND() * (float)(k + 1)) % (k + 1), x = panels[k]; panels[k] = panels[r]; panels[r] = x; }
    for (int k = nf - 1; k > 0; k--) { int r = (int)(OPEN_RAND() * (float)(k + 1)) % (k + 1), x = foes[k]; foes[k] = foes[r]; foes[r] = x; }
    float t = OPEN_BIT_FIRST, gap = OPEN_BIT_GAP;
    int pi = 0, fi = 0;
    for (int k = 0; k < OPEN_BITS; k++) {
        int foe = k % 4 == 2 && fi < nf;             /* (every fourth, a monster) */
        int w = 0, h = 0;
        uint8_t *px = NULL;
        while (!px && (foe ? fi < nf : pi < np)) px = foe ? filmart_enemy(foes[fi++], &w, &h) : romart_panel(panels[pi++], &w, &h);
        if (!px) continue;
        OpenBit *b = &bits[n];
        memset(b, 0, sizeof *b);
        b->w = w, b->h = h, b->panel = !foe;
        if (b->panel) for (int q = 0; q < w * h; q++) px[q * 4 + 3] = 255;   /* (a panel: the whole of it, black and all) */
        int ok = (b->sharp = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h)) != NULL;
        if (ok) {
            SDL_UpdateTexture(b->sharp, NULL, px, w * 4);
            SDL_SetTextureBlendMode(b->sharp, SDL_BLENDMODE_BLEND);
        }
        for (int q = 0; q < BIT_BLURS && ok; q++) ok = (b->blur[q] = open_blur(px, w, h, 2.0f * (float)(1 << q), OPEN_PAD, 1, b->panel)) != NULL;
        free(px);
        if (!ok) {
            if (b->sharp) SDL_DestroyTexture(b->sharp);
            for (int q = 0; q < BIT_BLURS; q++) if (b->blur[q]) SDL_DestroyTexture(b->blur[q]);
            continue;
        }
        b->t0 = t;
        b->k0 = 1.45f + 0.6f * OPEN_RAND();          /* how much larger than the screen holds it, at first */
        b->ox = (OPEN_RAND() * 2.0f - 1.0f) * 0.42f;   /* where, from the middle (of the window's width, height) */
        b->oy = (OPEN_RAND() * 2.0f - 1.0f) * 0.34f;
        *last = t;
        t += gap;
        gap = fmaxf(OPEN_BIT_GAP_MIN, gap * 0.87f);
        n++;
    }
#undef OPEN_RAND
    return n;
}

/* The save's spot: where on which planet. Made on the world map, where the leader stood (Saved_Char_X/Y_Pos: the
 * sprite's top left, in the map's pixels); made in a town, a house, a cave or a tower, at the place's door on the world
 * map -- the cell under its way in, where the game sets the party down on leaving (the ways in: each planet's
 * Map_Transition_Data_2; the field maps by id, MapID_Piata $10 ... MapID_GaruberkTower $19F; the Bio-Plant lies under
 * Birth Valley by Zema, Nurvus under Zio's Fort, the Soldier's Temple past the Island Cave, the Elsydeon's cave under
 * the Esper Mansion, the hangar in Tyler) */
typedef struct { uint16_t first, last; uint8_t world, x, y; } StartPlace;   /* field maps first..last: the planet, the way in's cell */
static const StartPlace START_PLACES[] = {
    {0x010, 0x01C, 0, 0x2C, 0x8B},   /* Piata, its academy */
    {0x01D, 0x023, 0, 0x3C, 0x63},   /* Mile */
    {0x024, 0x02C, 0, 0x62, 0x51},   /* Zema, Birth Valley */
    {0x02D, 0x02D, 0, 0x80, 0x78},   /* (the unused Valley Maze) */
    {0x039, 0x03F, 0, 0x6C, 0x97},   /* Krup */
    {0x040, 0x040, 0, 0x52, 0x9D},   /* Molcum */
    {0x041, 0x04A, 0, 0x96, 0x57},   /* Tonoe, its basement */
    {0x04B, 0x053, 0, 0x50, 0x29},   /* Nalya */
    {0x054, 0x067, 0, 0x22, 0x39},   /* Aiedo */
    {0x068, 0x072, 0, 0x30, 0x51},   /* Kadary */
    {0x073, 0x07A, 0, 0xB4, 0x65},   /* Monsen */
    {0x07B, 0x080, 0, 0xE0, 0x75},   /* Termi */
    {0x081, 0x081, 0, 0x24, 0x34},   /* the Passageway (its Aiedo end) */
    {0x082, 0x08B, 0, 0x38, 0x5D},   /* Zio's Fort */
    {0x08C, 0x091, 0, 0xCE, 0x8A},   /* Ladea Tower */
    {0x092, 0x09A, 0, 0x77, 0x9A},   /* the Island Cave, the Soldier's Temple past it */
    {0x09B, 0x0A1, 0, 0x80, 0x78},   /* the Valley Maze */
    {0x0A2, 0x0AD, 0, 0x62, 0x51},   /* the Bio-Plant */
    {0x0AE, 0x0B6, 0, 0x4A, 0x23},   /* the Wreckage */
    {0x0B7, 0x0B9, 0, 0x72, 0xB3},   /* the Machine Center */
    {0x0BA, 0x0BE, 0, 0xC4, 0x51},   /* the Plate System */
    {0x0BF, 0x0BF, 0, 0x34, 0x59},   /* Motavia's spaceport */
    {0x0C0, 0x0C3, 1, 0x7E, 0x0D},   /* the Climate Center */
    {0x0C4, 0x0C7, 1, 0x54, 0x5F},   /* the Weapon Plant */
    {0x0C8, 0x0CB, 0, 0xA2, 0x27},   /* Vahal Fort */
    {0x0CC, 0x0D3, 0, 0x38, 0x5D},   /* Nurvus */
    {0x0D4, 0x0D4, 1, 0x0C, 0x47},   /* Dezolis's spaceport */
    {0x0D5, 0x0D7, 0, 0x38, 0x5D},   /* Nurvus */
    {0x0D8, 0x0D8, 0, 0x80, 0x78},   /* the Valley Maze's two mouths */
    {0x0D9, 0x0D9, 0, 0x94, 0x5C},
    {0x0DA, 0x0DA, 0, 0x24, 0x34},   /* the Passageway's, by Aiedo and by Kadary */
    {0x0DB, 0x0DB, 0, 0x20, 0x48},
    {0x0E0, 0x0E5, 0, 0x0E, 0xB5},   /* Uzo */
    {0x0E6, 0x0EB, 0, 0xC0, 0xB1},   /* Torinco */
    {0x0EC, 0x0EC, 0, 0xB4, 0x65},   /* Monsen's cave */
    {0x0ED, 0x0ED, 0, 0xDA, 0xA8},   /* the Rappy's cave */
    {0x0F0, 0x0F1, 2, 0x40, 0x40},   /* the Silence Temple, Le Roof's room */
    {0x0F2, 0x0F6, 2, 0x20, 0x20},   /* the Strength Tower */
    {0x0F7, 0x0FB, 2, 0x60, 0x60},   /* the Courage Tower */
    {0x0FC, 0x0FE, 2, 0x22, 0x60},   /* the Anger Tower */
    {0x100, 0x108, 0, 0x37, 0x6F},   /* the Edge */
    {0x120, 0x125, 1, 0x0E, 0x43},   /* Tyler */
    {0x126, 0x12C, 1, 0x40, 0x1F},   /* Zosa */
    {0x12D, 0x134, 1, 0x92, 0x33},   /* Meese */
    {0x136, 0x143, 1, 0x78, 0x49},   /* Jut */
    {0x144, 0x14B, 1, 0x24, 0x51},   /* Ryuon */
    {0x14C, 0x14C, 1, 0x24, 0x5D},   /* Raja's temple */
    {0x14D, 0x157, 1, 0x7E, 0x2B},   /* Reshel */
    {0x158, 0x15C, 1, 0x22, 0x02},   /* Myst Vale */
    {0x15D, 0x15E, 1, 0xE6, 0x35},   /* the Elsydeon's cave */
    {0x15F, 0x15F, 1, 0x0E, 0x43},   /* the hangar */
    {0x160, 0x165, 1, 0x7C, 0x43},   /* Gumbious */
    {0x166, 0x16F, 1, 0xE6, 0x35},   /* the Esper Mansion, the Inner Sanctuary */
    {0x199, 0x19F, 1, 0xBA, 0x05},   /* Garuberk Tower */
};
#define N_START_PLACES ((int)(sizeof START_PLACES / sizeof START_PLACES[0]))

/* a save's slot (its $A00 bytes): 1 with the planet (0 Motavia, 1 Dezolis, 2 Rykros), the leader's sprite's top left in
 * its map's pixels, who leads (0-10) and whether it was made in a place (a town, a house, a cave, a tower) rather than
 * on the world map; 0: made in space (Zelan, Kuran, the Air Castle), or no telling */
static int save_place(const uint8_t *d, int *world, int *x, int *y, int *leader, int *place) {
    int map = d[0x304] << 8 | d[0x305];                                /* Saved_Field_Map_Index */
    *leader = d[0x30A] < 11 ? d[0x30A] : 0;                            /* Current_Party_Slots: the first */
    *place = map > 2;
    if (map <= 2) {                                                    /* the world map itself */
        *world = map;
        *x = d[0x306] << 8 | d[0x307];                                 /* Saved_Char_X_Pos, Saved_Char_Y_Pos */
        *y = d[0x308] << 8 | d[0x309];
        if (map < 2) { *x &= 4095; *y &= 4095; }
        return 1;
    }
    for (int i = 0; i < N_START_PLACES; i++)
        if (map >= START_PLACES[i].first && map <= START_PLACES[i].last) {
            *world = START_PLACES[i].world;
            *x = START_PLACES[i].x * 16;
            *y = (START_PLACES[i].y + 1) * 16;
            return 1;
        }
    return 0;
}

static int scene_hold_place;               /* the save was made in a place: the game dissolves in (else: a flash) */
static uint64_t scene_hold_fade;           /* ... since when (SDL_GetTicksNS), 0: not yet */
static void scene_hold_drop(void) {
    if (scene_hold) SDL_DestroyTexture(scene_hold);
    scene_hold = NULL;
    scene_hold_fade = 0;
}
static void scene_release(void) {
    if (!scene_hold) return;
    if (scene_hold_place) { if (!scene_hold_fade) scene_hold_fade = SDL_GetTicksNS(); }
    else { scene_hold_drop(); scene_flash_ns = SDL_GetTicksNS(); }
}
/* the held picture over the whole output; dissolving: fading off the game, its middle (the door) drawing nearer */
static void scene_hold_draw(int ow, int oh) {
    if (!scene_hold) return;
    float k = scene_hold_fade ? (float)(SDL_GetTicksNS() - scene_hold_fade) / 1e9f / START_DISSOLVE : 0.0f;
    if (k >= 1.0f) { scene_hold_drop(); return; }
    float e = k * k * (3.0f - 2.0f * k), z = expf(logf(2.4f) * e);
    SDL_FRect d = {(float)ow * (1.0f - z) / 2.0f, (float)oh * (1.0f - z) / 2.0f, (float)ow * z, (float)oh * z};
    SDL_SetTextureAlphaModFloat(scene_hold, 1.0f - e);
    SDL_RenderTexture(renderer, scene_hold, NULL, &d);
}

static float sstep(float a, float b, float x) {
    x = clamp01((x - a) / (b - a));
    return x * x * (3.0f - 2.0f * x);
}
/* clouds to dive through: a tile of them, soft, from a few octaves of lattice noise (new each time) */
#define CLOUD_PX 256
static SDL_Texture *cloud_make(void) {
    static uint32_t rnd = 0;
    if (!rnd) rnd = (uint32_t)SDL_GetTicksNS() | 1u;
    uint32_t *px = malloc(CLOUD_PX * CLOUD_PX * 4);
    float *n = calloc(CLOUD_PX * CLOUD_PX, sizeof *n);
    if (!px || !n) { free(px); free(n); return NULL; }
    float wsum = 0.0f;
    for (int oct = 0; oct < 4; oct++) {                /* lattices of 6, 12, 24, 48 cells across (the tile goes round) */
        int L = 6 << oct;
        float w = 1.0f / (float)(1 << oct), *lat = malloc((size_t)L * L * sizeof *lat);
        if (!lat) break;
        for (int i = 0; i < L * L; i++) {
            rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
            lat[i] = (float)(rnd & 0xFFFF) / 65535.0f;
        }
        for (int y = 0; y < CLOUD_PX; y++)
            for (int x = 0; x < CLOUD_PX; x++) {
                float fx = (float)x * L / CLOUD_PX, fy = (float)y * L / CLOUD_PX;
                int x0 = (int)fx, y0 = (int)fy, x1 = (x0 + 1) % L, y1 = (y0 + 1) % L;
                float tx = fx - x0, ty = fy - y0;
                tx = tx * tx * (3.0f - 2.0f * tx);
                ty = ty * ty * (3.0f - 2.0f * ty);
                float a = lat[y0 * L + x0] + (lat[y0 * L + x1] - lat[y0 * L + x0]) * tx;
                float b = lat[y1 * L + x0] + (lat[y1 * L + x1] - lat[y1 * L + x0]) * tx;
                n[y * CLOUD_PX + x] += (a + (b - a) * ty) * w;
            }
        wsum += w;
        free(lat);
    }
    for (int i = 0; i < CLOUD_PX * CLOUD_PX; i++) {
        float v = n[i] / wsum, a = sstep(0.47f, 0.66f, v), lum = 228.0f + 27.0f * sstep(0.55f, 0.80f, v);
        uint8_t l = (uint8_t)lum, hi = (uint8_t)fminf(255.0f, lum + 8.0f);
        px[i] = (uint32_t)l | (uint32_t)l << 8 | (uint32_t)hi << 16 | (uint32_t)(a * 255.0f) << 24;   /* RGBA32: R G B A */
    }
    SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, CLOUD_PX, CLOUD_PX);
    if (t) {
        SDL_UpdateTexture(t, NULL, px, CLOUD_PX * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    }
    free(px);
    free(n);
    return t;
}

typedef struct {
    SDL_Texture *far, *near, *spr, *cloud; /* the planet at a quarter; whole (NULL: too big for the card); the leader; clouds */
    int W, H, wrap_x, wrap_y;              /* the map's size in its pixels; it goes round (Motavia: both ways) */
    float sx, sy;                          /* the leader's top left on it */
    Even even;
    int world, globe;                      /* 0 Motavia, 1 Dezolis, 2 Rykros; the dive as a globe (globe_draw) */
    int ingame;                            /* shown over the game, at its save: out of black, no launcher under it */
} StartScene;

static void launcher_paint(uint64_t t0, float shade);
/* The dive as a globe (PsiLok, 2026-12-20: "When continue is selected, could the world pan up the screen as a
 * hemisphere then zoom in on the player?"): the planet comes up from under the screen as a lit ball turning under
 * the stars, the save's spot marked on it; then the view falls on the spot and the ball opens out flat into the map
 * at the game's own scale, where the leader lands as before. One mesh over the map's picture: a point of the map m
 * pixels from the one in the middle sits at the angle a = m * pi / D round the ball (D: the map across the half that
 * faces us), R * sin a from the middle on the screen -- and, as the view comes down, R * a: the flat map itself.
 * enhance.save_dive = globe (this) or map (the flat dive). */
#define GLOBE_RISE 1.30f                  /* s: the planet up from under the screen */
#define GLOBE_T    3.30f                  /* ... the dive's end (from the start) */
#define GLOBE_NR 36
#define GLOBE_NS 96
static float globe_ease(float u) { return u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f); }
static void globe_draw(StartScene *S, float t, uint64_t lt0, int ow, int oh, int hold) {
    static SDL_Vertex v[GLOBE_NR * (GLOBE_NS + 1) + 1], b[GLOBE_NR * (GLOBE_NS + 1) + 1], rim[(GLOBE_NS + 1) * 2];
    static int ix[GLOBE_NR * GLOBE_NS * 6], rix[GLOBE_NS * 6];
    const float PI = 3.14159265f;
    float cx = (float)ow / 2.0f, cy = (float)oh / 2.0f, D = (float)(S->W < S->H ? S->W : S->H);
    float s0 = fminf((float)ow / (float)S->W, (float)oh / (float)S->H) * 0.92f, s1 = fmaxf((float)oh / 224.0f, s0 * 2.0f);
    float R0 = 0.56f * (float)oh, R1 = s1 * D / PI;
    float ur = clamp01(t / GLOBE_RISE), er = 1.0f - (1.0f - ur) * (1.0f - ur) * (1.0f - ur);
    float z0 = GLOBE_RISE * 0.85f, uz = clamp01((t - z0) / (GLOBE_T - z0)), ez = globe_ease(uz);
    float R = expf(logf(R0) + (logf(R1) - logf(R0)) * ez), f = sstep(0.50f, 1.0f, uz);
    float tx = S->sx + 8.0f, ty = S->sy + 24.0f;      /* the leader's feet */
    float mcx = tx - 0.34f * D * (1.0f - globe_ease(clamp01(t / (GLOBE_T * 0.62f))));   /* the map's point in the ball's
                                                       * middle: turning to the spot, which rides above it at first */
    float mcy = ty + 0.22f * D * (1.0f - globe_ease(clamp01(uz / 0.55f)));
    float low = (float)oh + R0 * 1.04f, gy = low + ((float)oh * 0.95f - low) * er;
    gy += (cy - gy) * globe_ease(clamp01(uz / 0.60f));
    float gx = cx, k = PI * R / D;                    /* (k: screen pixels a map pixel, in the middle) */
    float edge = R * (1.0f + (PI / 2.0f - 1.0f) * f); /* the ball's edge on the screen */
    float fcx = fmaxf(gx, (float)ow - gx), fcy = fmaxf(gy, (float)oh - gy);
    if (hold || edge * edge > fcx * fcx + fcy * fcy) {   /* (it fills the view) */
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
    } else if (S->ingame) launcher_paint(lt0, 1.0f - clamp01(t / 0.45f));   /* (over the game: the sky out of black) */
    else if (t < 0.25f) {                            /* the launcher goes down ... */
        int was = menu_screen;
        menu_screen = MENU_LAUNCHER;
        launcher_paint(lt0, t / 0.25f);
        menu_screen = was;
    } else launcher_paint(lt0, 1.0f - clamp01((t - 0.25f) / 0.35f));   /* ... and its sky comes back alone */
    static const float CAP[3][3] = {{0.62f, 0.52f, 0.36f}, {0.86f, 0.92f, 0.97f}, {0.10f, 0.07f, 0.16f}};   /* past a map's
                                                       * edge where it doesn't go round: Dezolis's ice, Rykros's dark */
    static const float AIR[3][3] = {{1.0f, 0.78f, 0.50f}, {0.70f, 0.88f, 1.0f}, {0.78f, 0.58f, 1.0f}};
    const float *cap = CAP[S->world], *air = AIR[S->world];
    const float lx = -0.42f, ly = -0.50f, lz = 0.756f;   /* the sun: up and to the left, before the ball */
    int nv = 0;
    for (int i = 0; i <= GLOBE_NR; i++) {
        float a = PI / 2.0f * (float)i / GLOBE_NR, sa = sinf(a), ca = cosf(a);
        float rho = R * (sa + (a - sa) * f), m = a * D / PI;
        for (int j = 0; j <= (i ? GLOBE_NS : 0); j++) {
            float th = 2.0f * PI * (float)j / GLOBE_NS, c = cosf(th), s = sinf(th);
            float lit = sa * c * lx + sa * s * ly + ca * lz;
            float sh = fminf(1.0f, 0.16f + 1.05f * fmaxf(lit, 0.0f)) * (0.60f + 0.40f * ca);
            sh += (1.0f - sh) * f;
            float px = mcx + m * c, py = mcy + m * s, al = 1.0f;
            if (!S->wrap_x) al *= 1.0f - sstep(0.0f, 0.03f * D, fmaxf(-px, px - (float)S->W));
            if (!S->wrap_y) al *= 1.0f - sstep(0.0f, 0.03f * D, fmaxf(-py, py - (float)S->H));
            SDL_Vertex *o = &v[nv], *q = &b[nv];
            nv++;
            o->position.x = q->position.x = gx + rho * c;
            o->position.y = q->position.y = gy + rho * s;
            o->tex_coord.x = px / (float)S->W;
            o->tex_coord.y = py / (float)S->H;
            o->color.r = o->color.g = o->color.b = sh;
            o->color.a = al;
            q->tex_coord.x = q->tex_coord.y = 0.0f;
            q->color.r = cap[0] * sh * (1.0f - f); q->color.g = cap[1] * sh * (1.0f - f); q->color.b = cap[2] * sh * (1.0f - f);
            q->color.a = 1.0f;
        }
    }
    int ni = 0;
    for (int j = 0; j < GLOBE_NS; j++) { ix[ni++] = 0; ix[ni++] = 1 + j; ix[ni++] = 2 + j; }   /* the middle's fan */
    for (int i = 1; i < GLOBE_NR; i++)
        for (int j = 0; j < GLOBE_NS; j++) {
            int p = 1 + (i - 1) * (GLOBE_NS + 1) + j, q = p + GLOBE_NS + 1;
            ix[ni++] = p; ix[ni++] = q; ix[ni++] = q + 1;
            ix[ni++] = p; ix[ni++] = q + 1; ix[ni++] = p + 1;
        }
    if (f < 1.0f) {                                  /* its air: a glow round the edge */
        for (int j = 0; j <= GLOBE_NS; j++) {
            float th = 2.0f * PI * (float)j / GLOBE_NS, c = cosf(th), s = sinf(th);
            float lit = 0.45f + 0.55f * fmaxf(0.0f, c * lx + s * ly) / 0.653f;
            for (int o = 0; o < 2; o++) {
                SDL_Vertex *r = &rim[j * 2 + o];
                float e = edge * (o ? 1.085f : 0.985f);
                r->position.x = gx + e * c; r->position.y = gy + e * s;
                r->tex_coord.x = r->tex_coord.y = 0.0f;
                r->color.r = air[0]; r->color.g = air[1]; r->color.b = air[2];
                r->color.a = o ? 0.0f : 0.62f * lit * (1.0f - f);
            }
        }
        int rn = 0;
        for (int j = 0; j < GLOBE_NS; j++) {
            int p = j * 2;
            rix[rn++] = p; rix[rn++] = p + 1; rix[rn++] = p + 3;
            rix[rn++] = p; rix[rn++] = p + 3; rix[rn++] = p + 2;
        }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_RenderGeometry(renderer, NULL, rim, (GLOBE_NS + 1) * 2, rix, rn);
    }
    if (!S->wrap_x || !S->wrap_y) SDL_RenderGeometry(renderer, NULL, b, nv, ix, ni);
    SDL_SetRenderTextureAddressMode(renderer, S->wrap_x ? SDL_TEXTURE_ADDRESS_WRAP : SDL_TEXTURE_ADDRESS_CLAMP,
                                    S->wrap_y ? SDL_TEXTURE_ADDRESS_WRAP : SDL_TEXTURE_ADDRESS_CLAMP);
    float na = S->near ? clamp01((k - 0.30f) / 0.35f) : 0.0f;   /* the map whole, sharper, as it nears */
    SDL_SetTextureAlphaModFloat(S->far, 1.0f);
    if (na < 1.0f) SDL_RenderGeometry(renderer, S->far, v, nv, ix, ni);
    if (na > 0.0f) {
        for (int i = 0; i < nv; i++) v[i].color.a *= na;
        SDL_SetTextureAlphaModFloat(S->near, 1.0f);
        SDL_SetTextureScaleMode(S->near, k >= 1.5f ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
        SDL_RenderGeometry(renderer, S->near, v, nv, ix, ni);
    }
    SDL_SetRenderTextureAddressMode(renderer, SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_AUTO);
    {   /* the spot: two rings going out from it, while it is a ball */
        float dx = tx - mcx, dy = ty - mcy, m = sqrtf(dx * dx + dy * dy), a = m * PI / D;
        float show = sstep(0.45f, 0.80f, t) * (1.0f - sstep(0.35f, 0.75f, uz));
        if (show > 0.0f && a < PI / 2.0f) {
            float rho = R * (sinf(a) + (a - sinf(a)) * f), sx = gx + (m > 0.01f ? dx / m : 0.0f) * rho, sy = gy + (m > 0.01f ? dy / m : 0.0f) * rho;
            float squash = fmaxf(0.25f, cosf(a));     /* (lying on the ball: flatter towards its edge) */
            for (int n = 0; n < 2; n++) {
                float ph = t * 1.25f + (float)n * 0.5f;
                ph -= floorf(ph);
                float rr = (float)oh * (0.006f + 0.034f * ph), w = (float)oh * 0.0035f, al = show * (1.0f - ph) * 0.95f;
                SDL_Vertex r[25 * 2];
                int ri[24 * 6], rn = 0;
                for (int j = 0; j <= 24; j++) {
                    float th = 2.0f * PI * (float)j / 24.0f, c = cosf(th), s = sinf(th);
                    for (int o = 0; o < 2; o++) {
                        SDL_Vertex *q = &r[j * 2 + o];
                        float e = rr + (o ? w : -w);
                        /* (squashed along the line from the ball's middle) */
                        float ex = e * c, ey = e * s, ux = m > 0.01f ? dx / m : 0.0f, uy = m > 0.01f ? dy / m : 1.0f;
                        float along = ex * ux + ey * uy;
                        ex -= ux * along * (1.0f - squash); ey -= uy * along * (1.0f - squash);
                        q->position.x = sx + ex; q->position.y = sy + ey;
                        q->tex_coord.x = q->tex_coord.y = 0.0f;
                        q->color.r = 1.0f; q->color.g = 0.86f; q->color.b = 0.42f; q->color.a = al;
                    }
                }
                for (int j = 0; j < 24; j++) {
                    int p = j * 2;
                    ri[rn++] = p; ri[rn++] = p + 1; ri[rn++] = p + 3;
                    ri[rn++] = p; ri[rn++] = p + 3; ri[rn++] = p + 2;
                }
                SDL_RenderGeometry(renderer, NULL, r, 50, ri, rn);
            }
        }
    }
    float la = clamp01((t - (GLOBE_T - START_LAND)) / START_LAND);   /* the leader, on the spot */
    if (la > 0.0f && S->spr) {
        SDL_FRect d = {gx + (S->sx - mcx) * k, gy + (S->sy - mcy) * k, (float)ROMART_FIELD_W * k, (float)ROMART_FIELD_H * k};
        if (hold) {
            SDL_SetTextureAlphaModFloat(S->spr, la);
            SDL_RenderTexture(renderer, S->spr, NULL, &d);
        } else draw_even(&S->even, S->spr, ROMART_FIELD_W, ROMART_FIELD_H, &d, la);
    }
}


/* the dive at t seconds, over the whole output (hold: its last picture, for scene_hold) */
static void start_draw(StartScene *S, float t, uint64_t lt0, int ow, int oh, int hold) {
    if (S->globe) { globe_draw(S, t, lt0, ow, oh, hold); return; }
    float cx = (float)ow / 2.0f, cy = (float)oh / 2.0f;
    float s0 = fminf((float)ow / (float)S->W, (float)oh / (float)S->H) * 0.92f;   /* the planet whole, with a margin */
    float s1 = fmaxf((float)oh / 224.0f, s0 * 2.0f);  /* ... down to the game's own scale: a map pixel a game pixel */
    float u = clamp01(t / START_DIVE), e = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
    float v = clamp01(u / START_PAN), ep = v * v * v * (v * (v * 6.0f - 15.0f) + 10.0f);
    float s = expf(logf(s0) + (logf(s1) - logf(s0)) * e);
    float tx = S->sx + 8.0f, ty = S->sy + 24.0f;      /* the leader's feet: the dive's end */
    float mx = (float)S->W / 2.0f + (tx - (float)S->W / 2.0f) * ep;   /* the middle of the view: the planet's, then the spot */
    float my = (float)S->H / 2.0f + (ty - (float)S->H / 2.0f) * ep;
    float a_in = clamp01(t / START_IN);
    if (a_in < 1.0f && !S->ingame) {                 /* the launcher under it, going */
        int was = menu_screen;
        menu_screen = MENU_LAUNCHER;
        launcher_paint(lt0, 0.0f);
        menu_screen = was;
    } else {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
    }
    float ws = (float)S->W * s, hs = (float)S->H * s, x0 = cx - mx * s, y0 = cy - my * s;
    float na = S->near ? clamp01((s - 0.30f) / 0.35f) * a_in : 0.0f;   /* the map whole, sharper, as it nears */
    SDL_SetTextureAlphaModFloat(S->far, a_in);
    if (S->near) {
        SDL_SetTextureAlphaModFloat(S->near, na);
        SDL_SetTextureScaleMode(S->near, s >= 1.5f ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
    }
    for (int j = -S->wrap_y; j <= S->wrap_y; j++)    /* (a planet that goes round: its neighbours fill the sides) */
        for (int i = -S->wrap_x; i <= S->wrap_x; i++) {
            SDL_FRect d = {x0 + (float)i * ws, y0 + (float)j * hs, ws, hs};
            if (d.x >= (float)ow || d.y >= (float)oh || d.x + d.w <= 0.0f || d.y + d.h <= 0.0f) continue;
            SDL_RenderTexture(renderer, S->far, NULL, &d);
            if (na > 0.0f) SDL_RenderTexture(renderer, S->near, NULL, &d);
        }
    if (S->cloud) {                                  /* through the clouds: two layers, nearer the eye than the ground (so
                                                      * growing faster), each gone by as it fills the view */
        static const float K[2] = {2.1f, 3.4f}, OX[2] = {0.0f, 530.0f}, OY[2] = {0.0f, 310.0f};
        for (int L = 0; L < 2; L++) {
            float in0 = L ? 0.12f : 0.06f, out0 = L ? 0.56f : 0.46f;
            float ca = sstep(in0, in0 + 0.22f, u) * (1.0f - sstep(out0, out0 + 0.20f, u)) * a_in;
            if (ca <= 0.0f) continue;
            float sc = s * K[L], P = 1400.0f * sc;   /* a tile of clouds over 1400 of the map's units */
            float ox = cx - (mx + OX[L] + t * 26.0f) * sc, oy = cy - (my + OY[L] + t * 10.0f) * sc;
            int i0 = (int)floorf(-ox / P), i1 = (int)floorf(((float)ow - ox) / P);
            int j0 = (int)floorf(-oy / P), j1 = (int)floorf(((float)oh - oy) / P);
            SDL_SetTextureAlphaModFloat(S->cloud, ca);
            for (int j = j0; j <= j1; j++)
                for (int i = i0; i <= i1; i++) {
                    SDL_FRect d = {ox + (float)i * P, oy + (float)j * P, P, P};
                    SDL_RenderTexture(renderer, S->cloud, NULL, &d);
                }
        }
    }
    float la = clamp01((t - (START_DIVE - START_LAND)) / START_LAND);   /* the leader, on the spot */
    if (la > 0.0f && S->spr) {
        SDL_FRect d = {cx + (S->sx - mx) * s, cy + (S->sy - my) * s, (float)ROMART_FIELD_W * s, (float)ROMART_FIELD_H * s};
        if (hold) {                                  /* (into a texture: no render target of draw_even's) */
            SDL_SetTextureAlphaModFloat(S->spr, la);
            SDL_RenderTexture(renderer, S->spr, NULL, &d);
        } else draw_even(&S->even, S->spr, ROMART_FIELD_W, ROMART_FIELD_H, &d, la);
    }
}

static const char *const START_CLIPS[3] = {"lmota", "ldezo", "lryk"};
/* Continue, or a save picked in Load game: its dive. 1: shown, its last picture held (scene_hold) till the game shows
 * (2: it will be, over the game at its save: scene_start),
 * the launcher's picture gone under it; 0: the option off, the maps not made yet, the save made in space -- the
 * launcher goes down to black as ever */
static StartScene dive_S;                  /* the dive, ready (dive_textures) */
static int dive_world, dive_sx, dive_sy, dive_place;
static uint64_t dive_lt0;
static int dive_seen, dive_frames, dive_song;
/* a save's dive made ready, in three steps: what to show (dive_find), the planet's map read and made small for the
 * far view (dive_unpack: the slow one, a third of a second, and nothing of the renderer's in it -- with the place's
 * music it runs beside the launcher's fade and the game's way to the save), the textures (dive_textures) */
static struct { SDL_Thread *th; char path[1200]; Clip map; uint32_t *far; int leader; } dive_bg;
static int dive_find(void) {
    if (!transitions_on() || !rom_ready || !cont.ok) return 0;
    const uint8_t *d = cont.page == AUTO_PAGE ? &auto_page[0x100] : &save_pages[cont.page][0x100 + cont.slot * 0xA00];
    return save_place(d, &dive_world, &dive_sx, &dive_sy, &dive_bg.leader, &dive_place)
           && transition_clip(START_CLIPS[dive_world], dive_bg.path, sizeof dive_bg.path);
}
static int SDLCALL dive_unpack(void *unused) {
    (void)unused;
    Clip *map = &dive_bg.map;
    dive_bg.far = NULL;
    if (!clip_load(dive_bg.path, map) || map->n < 1 || map->w < 4 || map->h < 4) { clip_free(map); return 0; }
    int fw = map->w / 4, fh = map->h / 4;            /* the planet at a quarter: the far view, smooth as it shrinks */
    uint32_t *far = malloc((size_t)fw * (size_t)fh * 4);
    if (!far) { clip_free(map); return 0; }
    for (int j = 0; j < fh; j++)
        for (int i = 0; i < fw; i++) {
            unsigned r = 0, g = 0, b = 0;
            for (int v = 0; v < 4; v++)
                for (int u = 0; u < 4; u++) {
                    unsigned c = map->px[(size_t)(j * 4 + v) * (size_t)map->w + (size_t)(i * 4 + u)];
                    r += c >> 11;
                    g += c >> 5 & 63;
                    b += c & 31;
                }
            far[(size_t)j * (size_t)fw + (size_t)i] = 0xFF000000u | (r * 255 / 496) << 16 | (g * 255 / 1008) << 8 | (b * 255 / 496);
        }
    dive_bg.far = far;
    return 1;
}
static int dive_textures(int unpacked) {
    StartScene S = {0};
    Clip *map = &dive_bg.map;
    int world = dive_world, leader = dive_bg.leader;
    if (!unpacked) return 0;
    S.W = map->w;
    S.H = map->h;
    S.wrap_x = world < 2;                            /* Motavia and Dezolis go round; Motavia both ways */
    S.wrap_y = world == 0;
    S.world = world;
    S.globe = SDL_strcasecmp(setting("enhance.save_dive"), "map") != 0;
    S.sx = (float)dive_sx;
    S.sy = (float)dive_sy;
    S.far = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, map->w / 4, map->h / 4);
    if (S.far) SDL_UpdateTexture(S.far, NULL, dive_bg.far, map->w / 4 * 4);
    free(dive_bg.far);
    dive_bg.far = NULL;
    S.near = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STATIC, map->w, map->h);   /* (NULL: too big) */
    if (S.near) SDL_UpdateTexture(S.near, NULL, map->px, map->w * 2);
    clip_free(map);
    if (!S.far) {
        SDL_Log("menu transitions: the save's dive can't be shown");
        if (S.near) SDL_DestroyTexture(S.near);
        return 0;
    }
    SDL_SetTextureBlendMode(S.far, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(S.far, SDL_SCALEMODE_LINEAR);
    if (S.near) SDL_SetTextureBlendMode(S.near, SDL_BLENDMODE_BLEND);
    S.cloud = cloud_make();
    if (launch_sprites_ready() && launch_spr[leader][0].rgba) {   /* the leader, standing, facing down */
        S.spr = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, ROMART_FIELD_W, ROMART_FIELD_H);
        if (S.spr) {
            SDL_UpdateTexture(S.spr, NULL, launch_spr[leader][0].rgba, ROMART_FIELD_W * 4);
            SDL_SetTextureBlendMode(S.spr, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(S.spr, SDL_SCALEMODE_NEAREST);
        }
    }
    dive_S = S;
    return 1;
}

/* The dive with the music of the save's place (PsiLok, 2026-12-20: "when a continue is engaged, could it fade in the
 * music from the zone the player is in?"; enhance.dive_music = zone, the default): the launcher goes to black as
 * without a dive, the game goes through its title to the save unseen and unheard (dive_wait 1), and as the place
 * asks the driver for its song (dive_watch) the game is held there and the dive is shown over it, the game's sound
 * driver alone running on -- as when the game is too busy for a frame -- its sound rising from nothing. Then the
 * game goes on under the dive's last picture, the song with it: it never starts twice. */
static void dive_sound(float k) {
    static uint64_t at;
    uint64_t now = SDL_GetTicksNS();
    if (audio) SDL_SetAudioStreamGain(audio, (float)setting_int("audio.volume") / 100.0f * k);
    if (dive_wait != 2) { dive_wait = 2; at = now; }
    if (test_menu_script || backgrounded || now > at + 8 * NTSC_FRAME_NS) at = now;   /* (a test's script: a tick a pass) */
    for (int n = 0; now >= at && n < 4; n++) {
        M68KState keep = m68k;                       /* (the game's own registers, where it waits) */
        frame_song_tick();
        m68k = keep;
        at += NTSC_FRAME_NS;
    }
}

static void scene_play(void) {
    StartScene S = dive_S;
    int world = dive_world, sx = dive_sx, sy = dive_sy, place = dive_place, ow, oh;
    uint64_t lt0 = dive_lt0;
    int was = menu_screen, was_sel = menu_sel;
    menu_screen = MENU_SCENE;
    n_menu_hits = 0;
    scene_skip = 0;
    float end = (S.globe ? GLOBE_T : START_DIVE) + START_HOLD;
    scene_begin(SCENE_MOST);
    uint64_t t0 = scene_now(), passes = 0;
    for (;;) {
        handle_events(NULL, 0, 0);
        if (test_menu_script) menu_script_step();
        float t = (float)scene_time(t0, &passes);
        if (scene_skip || t >= end) break;
        if (S.ingame) dive_sound(sstep(0.10f, 2.10f, t));   /* the place's song comes up */
        else {
            launcher_music_fade(1.0f - clamp01((t - (end - 0.7f)) / 0.7f));   /* the music goes as the leader lands */
            launcher_music_run();
        }
        SDL_GetRenderOutputSize(renderer, &ow, &oh);
        start_draw(&S, t, lt0, ow, oh, 0);
        test_shots();
        scene_show();
        scene_wait(4);
    }
    SDL_Log("menu transitions: the save's dive %s after %.1f s (%s, %d,%d)", scene_skip ? "skipped" : "over",
            (double)(SDL_GetTicksNS() - t0) / 1e9, START_CLIPS[world], sx, sy);
    if (S.ingame) apply_audio();                     /* (the sound whole again, should a press have cut it short) */
    menu_screen = was;
    menu_sel = was_sel;
    scene_hold_drop();
    scene_flash_ns = 0;
    scene_hold_place = place;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);     /* its last picture, held till the game shows (present) */
    scene_hold = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, ow, oh);
    if (scene_hold) {
        SDL_SetTextureBlendMode(scene_hold, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(scene_hold, SDL_SCALEMODE_LINEAR);
        SDL_SetRenderTarget(renderer, scene_hold);
        start_draw(&S, end, lt0, ow, oh, 1);
        SDL_SetRenderTarget(renderer, NULL);
        SDL_RenderTexture(renderer, scene_hold, NULL, NULL);
        SDL_RenderPresent(renderer);
    } else scene_flash_ns = SDL_GetTicksNS();        /* (no room for it: the game out of the flash, from black) */
    if (S.even.big) SDL_DestroyTexture(S.even.big);
    SDL_DestroyTexture(S.far);
    if (S.near) SDL_DestroyTexture(S.near);
    if (S.spr) SDL_DestroyTexture(S.spr);
    if (S.cloud) SDL_DestroyTexture(S.cloud);
    memset(&dive_S, 0, sizeof dive_S);
}

/* the game on its way to the save, unseen (platform_frame, before the frame's interrupt takes the requests): a song
 * asked for once the save is loaded is the place's; with none in a while, or should Continue not have got there, the
 * dive is shown all the same, over what sounds */
static void dive_watch(void) {
    unsigned mode = (unsigned)(m68k_ram[0xEF00] << 8 | m68k_ram[0xEF01]);
    int song = 0;
    if (continuing_now) { dive_seen = 1; return; }
    dive_frames++;
    if (!dive_seen && dive_frames < 30) return;
    for (int i = 0; i < 4; i++) {                    /* Sound_Index and its queue: a song ($81-$B4) */
        uint8_t id = m68k_ram[0x500A + i];
        if (id >= 0x81 && id <= 0xB4) song = id;
    }
    if (!song && dive_frames < 180) return;
    dive_song = song;
    int unpacked = 0;
    uint64_t w0 = SDL_GetTicksNS();
    if (dive_bg.th) SDL_WaitThread(dive_bg.th, &unpacked);   /* (the map: read by now, or nearly) */
    dive_bg.th = NULL;
    SDL_Log("menu transitions: the dive over the game at its save (mode %02X, %d frames on, song %02X; %d ms more for its map)",
            mode, dive_frames, song, (int)((SDL_GetTicksNS() - w0) / 1000000ull));
    if (dive_textures(unpacked)) {
        dive_S.ingame = 1;
        scene_play();
        scene_end();
    }
    dive_wait = 0;
}

/* ------------------------------------------------------------------ the opening film's space, and a new game's flight after it
 * The film's scenes in space are flown through (filmspace.h; PsiLok, 2026-12-26: "the intro cinematic be a hybrid of the 3D
 * space and animations from the cinematic opening"), its drawn pictures before them. After the film (PsiLok, the same
 * day: "an intro when starting a new game after the cinematic. Could we have a 3d tour starting from the sun, reveal two
 * planets Dezolis, and Motavia, then fly into motavia into the town the game starts in, fade to black"; "no music, and
 * just ambience") comes a flight, tour.h: the game starts at Chaz's, in the dark, with Alys calling him, and it ends in
 * at his door.
 * Both are made of the planets' maps and Aiedo's (PREVIEWS: lmota, ldezo, laiedo) and the title screen, all from the ROM.
 * What they need is read and made on three threads, begun as Start game asks how to begin, or before the launcher's idle
 * film. Without the maps or a graphics card, or switched off, the film is as it was drawn, and the game starts as it
 * always did; so it does with Menu transitions plain. Any press cuts the flight short. */
static const char *const TOUR_CLIPS[3] = {"lmota", "ldezo", "laiedo"};
static struct {
    SDL_Thread *th[3];
    SDL_AtomicInt busy, parts, no_space, no_flight;  /* how many of them are at work; how many parts aren't made yet; what couldn't be */
    int on, space, legend;                           /* begun; the film's too; all of it in space */
    uint64_t t0;
    char path[3][1200];
    Clip map[3];
    TourPics p;
    SpacePics s;
} tour_bg;

static SDL_Thread *tour_letting;                      /* (it being let go) */
static int flight_on(void) { return transitions_on() && SDL_strcasecmp(setting("enhance.new_game_tour"), "off"); }
static int SDLCALL tour_unpack(void *which) {
    int part = (int)(intptr_t)which, ok = 1;
    TourPics *p = &tour_bg.p;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);   /* (the launcher, or the film, goes on) */
    if (part < 2) ok = space_make(&tour_bg.s, NULL, part);
    else {
        for (int i = 0; i < 3 && ok; i++) ok = clip_load(tour_bg.path[i], &tour_bg.map[i]) && tour_bg.map[i].n >= 1;
        for (int i = 0; i < 2 && ok; i++) { p->world[i] = tour_bg.map[i].px; p->ww[i] = tour_bg.map[i].w; p->wh[i] = tour_bg.map[i].h; }
        if (ok) {
            p->town = tour_bg.map[2].px;
            p->tw = tour_bg.map[2].w;
            p->th = tour_bg.map[2].h;
            ok = tour_make(p);
        }
        if (!ok) SDL_SetAtomicInt(&tour_bg.no_flight, 1);
        if (ok && tour_bg.space) ok = space_make(&tour_bg.s, p, 2);
    }
    if (!ok) SDL_SetAtomicInt(&tour_bg.no_space, 1);
    if (SDL_AddAtomicInt(&tour_bg.parts, -1) == 1 && tour_bg.legend && !SDL_GetAtomicInt(&tour_bg.no_space) && !legend_make(&tour_bg.s, p))
        SDL_SetAtomicInt(&tour_bg.no_space, 1);      /* (the last of the three) */
    SDL_AddAtomicInt(&tour_bg.busy, -1);
    return 0;
}
/* begun once the maps are there (a first start's are still being made); now: look this instant */
static void tour_prepare(int now) {
    static uint64_t next;
    if ((tour_bg.on && !tour_letting) || (!now && SDL_GetTicks() < next)) return;
    next = SDL_GetTicks() + 500;
    const char *by = SDL_GetRendererName(renderer);
    int space = film_space_there();
    if (!rom_ready || !film_there() || classic_mode() || (!space && !flight_on())) return;
    if (by && !strcmp(by, "software")) return;       /* (no graphics card: a handful of pictures a second) */
    if (tour_letting) { SDL_WaitThread(tour_letting, NULL); tour_letting = NULL; }
    for (int i = 0; i < 3; i++) if (!transition_clip(TOUR_CLIPS[i], tour_bg.path[i], sizeof tour_bg.path[i])) return;
    if (!m68k_rom) bus_init(rom_buf, rom_size);      /* (the launcher's music puts the ROM there; without it) */
    tour_bg.space = space && filmart_title(tour_bg.s.title, tour_bg.s.logo);
    tour_bg.legend = tour_bg.space && film_legend();
    tour_bg.on = 1;
    tour_bg.t0 = SDL_GetTicksNS();
    int first = tour_bg.space ? 0 : 2;
    SDL_SetAtomicInt(&tour_bg.no_space, !tour_bg.space);
    SDL_SetAtomicInt(&tour_bg.no_flight, 0);
    SDL_SetAtomicInt(&tour_bg.busy, 3 - first);
    SDL_SetAtomicInt(&tour_bg.parts, 3 - first);
    for (int i = first; i < 3; i++) {
        if ((tour_bg.th[i] = SDL_CreateThread(tour_unpack, "psiv-tour", (void *)(intptr_t)i)) != NULL) continue;
        SDL_SetAtomicInt(&tour_bg.no_space, 1);
        if (i == 2) SDL_SetAtomicInt(&tour_bg.no_flight, 1);
        SDL_AddAtomicInt(&tour_bg.busy, -1);
    }
}
/* till they are made: in the dark, at most that long */
static void tour_wait(int ms) {
    for (uint64_t w0 = SDL_GetTicks(); tour_bg.on && SDL_GetAtomicInt(&tour_bg.busy) && SDL_GetTicks() - w0 < (uint64_t)ms;) {
        handle_events(NULL, 0, 0);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_RenderPresent(renderer);
        SDL_Delay(8);
    }
}
static int SDLCALL tour_drop(void *unused) {         /* all of it let go, once the threads are through */
    (void)unused;
    for (int i = 0; i < 3; i++) {
        if (tour_bg.th[i]) SDL_WaitThread(tour_bg.th[i], NULL);
        tour_bg.th[i] = NULL;
    }
    tour_free(&tour_bg.p);
    space_free(&tour_bg.s);
    for (int i = 0; i < 3; i++) clip_free(&tour_bg.map[i]);
    memset(&tour_bg.p, 0, sizeof tour_bg.p);
    tour_bg.on = 0;
    return 0;
}
static void tour_let_go(void) {                      /* (begun, and then something else was chosen: meanwhile) */
    if (!tour_bg.on || tour_letting) return;
    if (!(tour_letting = SDL_CreateThread(tour_drop, "psiv-tour-drop", NULL))) tour_drop(NULL);
}
/* the film's space, up: 1; not made yet: 0 (wait_ms: how long to wait for it); it can't be: -1 */
static int film_space(int wait_ms) {
    tour_prepare(wait_ms > 0);
    for (uint64_t w0 = SDL_GetTicks(); film_skip != 2 && tour_bg.on && SDL_GetAtomicInt(&tour_bg.busy) && SDL_GetTicks() - w0 < (uint64_t)wait_ms;) tour_wait(40);   /* (passed over: no more of it) */
    if (!tour_bg.on || tour_letting || SDL_GetAtomicInt(&tour_bg.busy)) return 0;
    uint64_t t0 = SDL_GetTicksNS();
    int up = !SDL_GetAtomicInt(&tour_bg.no_space) && (tour_bg.legend ? legend_begin(renderer, &tour_bg.p, &tour_bg.s) : space_begin(renderer, &tour_bg.p, &tour_bg.s));
    SDL_Log("opening film: %s", !up ? "all of it as it is drawn (its space can't be made)" : tour_bg.legend ? "all of it in space" : "its scenes in space flown through");
    if (up) SDL_Log("opening film: ... ready %.1f s after it was begun, %.0f ms to hand over", (double)(t0 - tour_bg.t0) / 1e9, (double)(SDL_GetTicksNS() - t0) / 1e6);
    return up ? 1 : -1;
}
static void tour_play(void) {
    int ow, oh, shown = 0, up = 0;
    uint64_t w0 = SDL_GetTicksNS(), passes = 0;
    if (flight_on()) tour_prepare(1);
    if (!tour_bg.on || tour_letting || !flight_on()) {
        if (transitions_on()) SDL_Log("new game: no flight (its maps aren't made yet, there is no graphics card, or it is off)");
        tour_let_go();
        return;
    }
    menu_screen = MENU_SCENE;
    menu_sel = 0;
    n_menu_hits = 0;
    scene_skip = 0;
    tour_wait(60000);                                /* (the film skipped at once: a moment in the dark) */
    double waited = (double)(SDL_GetTicksNS() - w0) / 1e9, slow = 0.0;
    if (!SDL_GetAtomicInt(&tour_bg.no_flight) && !scene_skip) up = tour_begin(renderer, &tour_bg.p);
    if (up) {
        float t = 0.0f, left = -1.0f, end = tour_length();
        float vol = (float)setting_int("audio.volume") / 100.0f * (float)setting_int("audio.effects") / 100.0f;
        const SDL_AudioSpec as = {SDL_AUDIO_S16, 2, TOUR_RATE};
        SDL_AudioStream *snd = tour_bg.p.sound ? SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &as, NULL, NULL) : NULL;
        if (snd) {                                   /* (whole, in a stream of its own, as the film's) */
            SDL_PutAudioStreamData(snd, tour_bg.p.sound, tour_bg.p.sounds * 4);
            SDL_FlushAudioStream(snd);
            SDL_SetAudioStreamGain(snd, vol);
            SDL_ResumeAudioStreamDevice(snd);
        }
        scene_begin(SCENE_MOST);
        uint64_t t0 = scene_now(), was = t0;
        for (;;) {
            handle_events(NULL, 0, 0);
            if (test_menu_script) menu_script_step();
            t = (float)scene_time(t0, &passes);
            if (scene_skip && t < 0.35f) scene_skip = 0;   /* (the press that ended the film) */
            if (scene_skip && left < 0.0f) left = t;
            float out = left >= 0.0f ? clamp01((t - left) / 0.35f) : 0.0f;
            if (t >= end || out >= 1.0f) break;
            if (snd && out > 0.0f) SDL_SetAudioStreamGain(snd, vol * (1.0f - out));
            SDL_GetRenderOutputSize(renderer, &ow, &oh);
            tour_draw(ow, oh, t);
            if (out > 0.0f) {
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColorFloat(renderer, 0.0f, 0.0f, 0.0f, out);
                SDL_RenderFillRect(renderer, NULL);
            }
            test_shots();
            scene_show();
            shown++;
            scene_wait(4);
            uint64_t n = SDL_GetTicksNS();
            if (shown > 1 && (double)(n - was) / 1e6 > slow) slow = (double)(n - was) / 1e6;
            was = n;
        }
        SDL_Log("new game: the flight down to Aiedo %s after %.1f s (%d pictures, the longest %.0f ms; %.1f s waited for it)",
                left >= 0.0f ? "skipped" : "over", (double)(SDL_GetTicksNS() - t0) / 1e9, shown, slow, waited);
        if (snd) SDL_DestroyAudioStream(snd);
    } else SDL_Log("new game: the flight can't be shown (%s)", scene_skip ? "skipped" : SDL_GetError());
    tour_done();
    tour_drop(NULL);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);
}

static int scene_start(uint64_t lt0) {
    if (!dive_find()) return 0;
    dive_lt0 = lt0;
    if (SDL_strcasecmp(setting("enhance.dive_music"), "menu")) {   /* over the game, with its place's song: the map
                                                      * read meanwhile (the launcher sets dive_wait as it ends) */
        dive_seen = dive_frames = dive_song = 0;
        dive_bg.th = SDL_CreateThread(dive_unpack, "psiv-dive-map", NULL);
        if (dive_bg.th) return 2;
    }
    if (!dive_textures(dive_unpack(NULL))) return 0;
    scene_play();
    return 1;
}

/* the Rappy's standing poses, from the ROM, for the opening: each enlarged, its pixels sharp squares, a clear one round it */
static void open_birds(MwlogoArt *art) {
    enum { UP = OPEN_BIRD_UP };
    for (int p = 0, np = filmart_enemy_poses(OPEN_RAPPY); p < np && art->birds < 8; p++) {
        int w = 0, h = 0, low = 0;
        uint8_t *px = filmart_enemy_pose(OPEN_RAPPY, p, &w, &h);
        if (!px) break;
        int W = (w + 2) * UP, H = (h + 2) * UP;
        uint8_t *up = calloc((size_t)W * (size_t)H, 4);
        SDL_Texture *t = up ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, W, H) : NULL;
        if (t) {
            for (int y = 0; y < h * UP; y++)
                for (int x = 0; x < w * UP; x++) {
                    const uint8_t *c = &px[((size_t)(y / UP) * (size_t)w + (size_t)(x / UP)) * 4];
                    memcpy(up + ((size_t)(y + UP) * (size_t)W + (size_t)(x + UP)) * 4, c, 4);
                    if (c[3] && y / UP > low) low = y / UP;
                }
            SDL_UpdateTexture(t, NULL, up, W * 4);
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
            if (!art->birds) {
                art->bird_w = (float)(w + 2), art->bird_h = (float)(h + 2);
                art->foot_x = art->bird_w / 2.0f, art->foot_y = (float)(low + 2);
            }
            art->bird[art->birds++] = t;
        }
        free(up);
        free(px);
    }
}

/* a battle's background for it, enlarged, its pixels sharp squares */
static void open_land(MwlogoArt *art) {
    enum { UP = 4 };
    int w = 0, h = 0;
    uint8_t *px = filmart_battle_bg(OPEN_DESERT, &w, &h), *up = px ? malloc((size_t)(w * h) * UP * UP * 4) : NULL;
    SDL_Texture *t = up ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w * UP, h * UP) : NULL;
    if (t) {
        for (int y = 0; y < h * UP; y++)
            for (int x = 0; x < w * UP; x++) memcpy(up + ((size_t)y * (size_t)(w * UP) + (size_t)x) * 4, px + ((size_t)(y / UP) * (size_t)w + (size_t)(x / UP)) * 4, 4);
        SDL_UpdateTexture(t, NULL, up, w * UP * 4);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
        art->desert = t;
        art->desert_w = (float)w, art->desert_h = (float)h;
    }
    free(up);
    free(px);
}

/* which opening this time: each in turn, from one start to the next (the last one is noted in the previews' folder);
 * the one over Motavia only once the planet's map has been made (a first start hasn't one yet) */
static int test_opening = -1;                        /* testing: --opening N (1 to 3) */
static int open_turn(int planet) {
    char dir[1100], path[1200];
    path_in_home(dir, sizeof dir, "previews");
    snprintf(path, sizeof path, "%s/opening.txt", dir);
    int last = MWLOGO_OPENINGS - 1, n;
    FILE *f = fopen(path, "r");
    if (f) {
        if (fscanf(f, "%d", &n) == 1 && n >= 0 && n < MWLOGO_OPENINGS) last = n;
        fclose(f);
    }
    int which = test_opening >= 0 ? test_opening % MWLOGO_OPENINGS : (last + 1) % MWLOGO_OPENINGS;
    if (which == MWLOGO_FLOWN && !planet) which = (which + 1) % MWLOGO_OPENINGS;
    SDL_CreateDirectory(dir);
    if ((f = fopen(path, "w")) != NULL) {
        fprintf(f, "%d\n", which);
        fclose(f);
    }
    return which;
}

/* the opening, before the launcher's menu: once a run. 1 if it played: the menu then goes on from it (open_lt0: its
 * clock), or, cut short by a press, comes up out of the flash */
static int scene_open(void) {
    static const char *const NAMES[MWLOGO_OPENINGS] = {"dug up", "flown in", "tipped over"};
    if (scene_open_done || !transitions_on() || !rom_ready) return 0;
    scene_open_done = 1;
    if (!m68k_rom) bus_init(rom_buf, rom_size);      /* (the launcher's music puts the ROM there; without it) */
    uint64_t made = SDL_GetTicksNS();
    int ow, oh;
    SDL_GetRenderOutputSize(renderer, &ow, &oh);
    int which = open_turn(transition_clip("lmota", dive_bg.path, sizeof dive_bg.path));
    SDL_Thread *map = which == MWLOGO_FLOWN ? SDL_CreateThread(dive_unpack, "psiv-open-map", NULL) : NULL;   /* (read beside the rest) */
    OpenBit bits[OPEN_BITS];
    float last = 0.0f;
    int nbits = open_bits_make(bits, &last);
    MwlogoArt art = {0};
    open_birds(&art);
    if (which == MWLOGO_DUG) open_land(&art);
    if (map) {
        int ok = 0;
        SDL_WaitThread(map, &ok);
        if (ok) {
            int w = dive_bg.map.w / 4, h = dive_bg.map.h / 4;
            if ((art.world = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h)) != NULL) {
                SDL_UpdateTexture(art.world, NULL, dive_bg.far, w * 4);
                SDL_SetTextureScaleMode(art.world, SDL_SCALEMODE_LINEAR);
            }
            free(dive_bg.far);
            dive_bg.far = NULL;
            clip_free(&dive_bg.map);
        }
    }
    if ((which == MWLOGO_FLOWN && !art.world) || (which == MWLOGO_DUG && !art.desert)) which = MWLOGO_OVER;   /* (it needs neither) */
    int mark = mwlogo_begin(renderer, which, &art, ow, oh);
    if (!mark) SDL_Log("menu transitions: the mark can't be shown (%s): the credit alone", SDL_GetError());
    /* the launcher, as it will be seen through the M: drawn once now, so its pictures are made before they are needed */
    SDL_Texture *menu = mark ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, ow, oh) : NULL;
    int mow = ow, moh = oh, was = menu_screen;
    menu_screen = MENU_SCENE;
    if (menu) {
        SDL_SetTextureScaleMode(menu, SDL_SCALEMODE_LINEAR);
        SDL_SetRenderTarget(renderer, menu);
        scene_through = 1;
        launcher_paint(SDL_GetTicks(), 0.0f);
        scene_through = 0;
        SDL_SetRenderTarget(renderer, NULL);
    }
    float m0 = nbits ? last + OPEN_AFTER_BITS : 0.0f, end = m0 + (mark ? mwlogo_over() : 3.5f * OPEN_CREDIT_IN + 0.25f);
    SDL_Log("menu transitions: the opening (%s): its %d montage pictures and the mark made in %.2f s", NAMES[which], nbits,
            (double)(SDL_GetTicksNS() - made) / 1e9);
    n_menu_hits = 0;                                 /* (a tap anywhere is a press) */
    scene_skip = 0;
    scene_credit = 0.0f;
    scene_credit_named = !mark ? 0 : which == MWLOGO_OVER ? 2 : which == MWLOGO_DUG ? 3 : 1;
    scene_begin(SCENE_MOST);
    uint64_t t0 = scene_now(), passes = 0, lt0 = 0;
    int shown = 0;
    for (;;) {
        handle_events(NULL, 0, 0);
        if (test_menu_script) menu_script_step();
        float t = (float)scene_time(t0, &passes), m = t - m0;
        if (scene_skip || t >= end) break;
        launcher_music_run();
        SDL_GetRenderOutputSize(renderer, &ow, &oh);
        int words = 0;                               /* the menu's own words are coming in: the credit's are gone */
        if (menu && mark && m >= mwlogo_out()) {     /* flying in: the launcher as it is by now, to be seen through the M */
            if (!lt0) lt0 = SDL_GetTicks() - 1000;
            if (ow != mow || oh != moh) {
                SDL_DestroyTexture(menu);
                menu = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, ow, oh);
                if (menu) SDL_SetTextureScaleMode(menu, SDL_SCALEMODE_LINEAR);
                mow = ow, moh = oh;
            }
            words = m >= mwlogo_out() + 0.40f * MWLOGO_FLIGHT;
            if (menu) {
                SDL_SetRenderTarget(renderer, menu);
                scene_through = words ? 2 : 1;
                if (words) menu_screen = was;
                launcher_paint(lt0, 0.0f);
                menu_screen = MENU_SCENE;
                scene_through = 0;
                n_menu_hits = 0;
                SDL_SetRenderTarget(renderer, NULL);
            }
        }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (mark && m >= 0.0f) {
            scene_credit = mwlogo_draw(ow, oh, m, menu);
            /* (asked for early, so that it is heard with its picture: first the music queued before it plays, and the
             * device's own buffer, about half of that again; then the game's driver takes a moment to start it) */
            int id = mwlogo_sound(m + 0.06f + 1.5f * (float)audio_target / (4.0f * (float)SOUND_RATE));
            if (id) launcher_sfx(id, 1500);          /* (whole, with the launcher's music off too: the longest, $E3, lasts 1.34 s) */
        } else if (!mark && m >= 0.0f) scene_credit = sstep(0.0f, OPEN_CREDIT_IN, m) * (1.0f - sstep(2.5f * OPEN_CREDIT_IN, 3.5f * OPEN_CREDIT_IN, m));
        /* the montage: each from blown up to a speck, toward the middle; sharp by 30% of its time; going at the end */
        for (int i = 0; i < nbits; i++) {
            const OpenBit *b = &bits[i];
            float v = (t - b->t0) / OPEN_BIT_LIFE;
            if (v < 0.0f || v >= 1.0f) continue;
            float fit = fminf((float)ow / (float)b->w, (float)oh / (float)b->h) * (b->panel ? 0.80f : 0.60f);
            float k = expf(logf(b->k0) + (logf(0.10f) - logf(b->k0)) * powf(v, 0.70f));   /* (away, quickest at first) */
            float sc = fit * k, pull = 1.0f - 0.85f * v;
            float cx = (float)ow * (0.5f + b->ox * pull), cy = (float)oh * (0.5f + b->oy * pull);
            SDL_FRect d = {cx - (float)b->w * sc / 2.0f, cy - (float)b->h * sc / 2.0f, (float)b->w * sc, (float)b->h * sc};
            float f = 1.0f - clamp01(v / 0.30f), at = f * f * (float)BIT_BLURS;
            float A = clamp01((t - b->t0) / 0.10f) * (1.0f - clamp01((v - 0.55f) / 0.45f));
            SDL_SetTextureScaleMode(b->sharp, sc >= 1.5f ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
            open_focus_draw(b->sharp, NULL, b->w, b->h, b->blur, BIT_BLURS, &d, (float)OPEN_PAD * sc, at, A);
        }
        if (!words) menu_draw();                     /* the credit's lines */
        test_shots();
        scene_show();
        shown++;
        scene_wait(4);
    }
    int through = lt0 && menu && !scene_skip;
    SDL_Log("menu transitions: the opening %s after %.1f s (%d pictures)", scene_skip ? "skipped" : "over",
            (double)(SDL_GetTicksNS() - t0) / 1e9, shown);
    scene_credit = 0.0f;
    scene_flash_ns = through ? 0 : SDL_GetTicksNS();
    open_lt0 = through ? lt0 : SDL_GetTicks() - 1000;
    menu_screen = was;
    if (mark) mwlogo_done();
    if (menu) SDL_DestroyTexture(menu);
    if (art.world) SDL_DestroyTexture(art.world);
    if (art.desert) SDL_DestroyTexture(art.desert);
    for (int i = 0; i < art.birds; i++) SDL_DestroyTexture(art.bird[i]);
    for (int i = 0; i < nbits; i++) {
        SDL_DestroyTexture(bits[i].sharp);
        for (int q = 0; q < BIT_BLURS; q++) SDL_DestroyTexture(bits[i].blur[q]);
    }
    return 1;
}

/* The launcher left alone on its title (PsiLok, 2026-12-04: "make the opening cinematic automatically play at the
 * title screen after 30 seconds idle"): with the opening film in the opening folder, after LAUNCH_IDLE_MS with no key,
 * button, click, tap or mouse move -- the window in front, Enhanced, no Jukebox song chosen -- the picture and the
 * music go into black and the film plays; any press ends it, and the launcher comes back out of black where it was */
#define LAUNCH_IDLE_MS 30000
static void launcher_idle_film(uint64_t t0) {
    SDL_Log("launcher: idle %.0f s, the opening film", (double)(SDL_GetTicks() - input_at) / 1000.0);
    for (uint64_t f0 = SDL_GetTicks();;) {           /* into black, the music with it */
        float k = (float)(SDL_GetTicks() - f0) / 600.0f;
        if (k >= 1.0f) break;
        launcher_music_fade(1.0f - k);
        launcher_music_run();
        launcher_present(t0, k);
        scene_wait(12);
    }
    launcher_music_stop();
    int sel = menu_sel;
    film_attract = 1;
    film_play();
    film_attract = 0;
    menu_screen = MENU_LAUNCHER;
    menu_sel = sel;
    input_at = SDL_GetTicks();
}

/* until Start game or Continue is chosen with a ROM in hand (Quit ends the program) */
static void launcher(void) {
    in_launcher = 1;
    touch_suspend(1);                                /* no on-screen pad here: every touch a tap */
    menu_screen = MENU_LAUNCHER;
    int for_classic = classic_mode();
    continue_find();
    menu_sel = launch_first();                       /* Continue, when there is a save: one press to play on */
    if (welcome_first) {                             /* the first start: the language, then the ROM */
        welcome_first = 0;
        menu_screen = MENU_WELCOME;
        welcome_step = 1;
        menu_sel = system_lang();
        ui_lang_use(menu_sel);
    }
    menu_opened = 0;
    if (quip_pending) {                              /* a voice pack unpacked itself at the start: a word on it */
        quip_pending = 0;
        voice_quip();
    }
    stars_init();
    logo_load();
    uint64_t t0 = SDL_GetTicks();
    if (menu_screen == MENU_LAUNCHER && scene_open()) t0 = open_lt0;   /* Menu transitions: the opening first, the menu out of it (not out of black) */
    scene_begin(LAUNCHER_MOST);
    uint64_t back_at = 0;                            /* the idle film over: the launcher out of black from then */
    input_at = SDL_GetTicks();
    for (;;) {
        handle_events(NULL, 0, 0);
        if (classic_mode() != for_classic) {         /* the mode switched: Classic has the first page only */
            for_classic = classic_mode();
            edition_follow();                        /* (Classic takes no mod: no edition either) */
            continue_find();
            if ((menu_sel == L_CONTINUE || menu_sel == L_LOAD) && !cont.ok) menu_sel = L_START;
        }
        if (launcher_go) {
            int go = launcher_go;
            launcher_go = 0;
            if (rom_ensure()) {                      /* the ROM's there (or just chosen): off we go */
                launch_continue = go == 2 && cont.ok;
                launch_new = go == 5;                /* (5: a new game by way of the opening film) */
                if (go != 3) launch_arena = -1;      /* (3: a fight in the Boss Arena) */
                if (go != 4) launch_wave = -1;       /* (4: a run of Wave Mode) */
                break;
            }
        }
        if (welcome_open && menu_screen == MENU_LAUNCHER) {   /* the first start's ROM in: the opening it couldn't have */
            welcome_open = 0;
            if (scene_open()) t0 = open_lt0;
            scene_begin(LAUNCHER_MOST);
        }
        if (test_menu_script) menu_script_step();
        if (menu_screen == MENU_WELCOME && welcome_step == 1 && menu_sel >= 0 && menu_sel < N_LANGS && menu_sel != ui_lang)
            ui_lang_use(menu_sel);                   /* (the first start's languages: the screen in the one highlighted) */
        if (menu_screen != MENU_LAUNCHER || jukebox_song
            || (!test_menu_script && !(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)))
            input_at = SDL_GetTicks();               /* (idle only on the title itself, in front, no song chosen) */
        else if (SDL_GetTicks() - input_at >= LAUNCH_IDLE_MS - 8000 && SDL_GetTicks() - input_at < LAUNCH_IDLE_MS) tour_prepare(0);   /* (what the film flies through) */
        else if (SDL_GetTicks() - input_at >= LAUNCH_IDLE_MS && film_there() && rom_ready && !classic_mode()) {
            launcher_idle_film(t0);
            scene_begin(LAUNCHER_MOST);
            back_at = SDL_GetTicks();
            continue;
        }
        rumble_output();                             /* the Rumble setting's sample */
        float in = test_menu_script ? 1.0f : fminf(1.0f, (float)(SDL_GetTicks() - t0) / 450.0f);
        if (back_at) in = fminf(in, (float)(SDL_GetTicks() - back_at) / 450.0f);
        launcher_present(t0, 1.0f - in);             /* out of black (a test's shots: at once) */
        launcher_music_run();                        /* (after the picture: the first one takes a while to make) */
        scene_wait(12);
    }
    /* into black, then the game: a quarter of a second -- or, a save chosen in Load game, as long
     * as its sound lasts (the sound whole, then down with the music over the last quarter second); or, with Menu
     * transitions, the save's dive down its planet to its spot, the game out of its last picture (scene_start) */
    float out_ms = 260.0f;
    if (launcher_sfx_until > SDL_GetTicksNS())
        out_ms = fmaxf(out_ms, (float)(launcher_sfx_until - SDL_GetTicksNS()) / 1e6f + 60.0f);
    int dive = launch_continue ? scene_start(t0) : 0;
    if (dive == 1) out_ms = 0.0f;                    /* (2: the dive comes over the game, at its save) */
    for (uint64_t f0 = SDL_GetTicks(); out_ms > 0.0f && (!test_menu_script || out_ms > 260.0f);) {   /* (a test's script: at once, but for that sound) */
        float ms = (float)(SDL_GetTicks() - f0), k = ms / out_ms;
        if (k >= 1.0f) break;
        launcher_music_fade(fminf(1.0f, (out_ms - ms) / 260.0f));   /* the music goes with the picture */
        launcher_music_run();
        launcher_present(t0, k);
        scene_wait(12);
    }
    launcher_music_stop();
    if (dive == 2) dive_wait = 1;                    /* the game unseen and unheard till its save asks for its song */
    if (launch_new) {                                /* the opening film, the flight down to Aiedo, then the game's first scene */
        film_play();
        tour_play();
    } else tour_let_go();
    scene_end();
    touch_suspend(0);
    in_launcher = 0;
    menu_screen = MENU_CLOSED;
    input_hold = 1;                                  /* the button that started it isn't the game's */
}

/* ------------------------------------------------------------------ main */
/* the console's reset, on the game's own stack (game_run) */
static void game_reset(void) {
    m68k_call(rd32(4));
}

static void game_setup(void);
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--headless")) {   /* (the settings' previews are made this way) */
        headless_mode = 1;
        return headless_main(argc - 1, argv + 1);
    }
    int play_now = 0;
    rewind_on_keep = rw_on_keep;                         /* (each state's picture, for the rewind menu) */
    rewind_on_restore = rw_on_restore;                   /* (the macros are another moment's) */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom_arg = argv[++i];
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) save_arg = argv[++i];
        else if (!strcmp(argv[i], "--play")) play_now = 1;              /* no launcher: straight into the game */
        else if (!strcmp(argv[i], "--arena") && i + 1 < argc) {        /* no launcher: that Boss Arena fight (0-26) */
            launch_arena = atoi(argv[++i]);
            play_now = 1;
        } else if (!strcmp(argv[i], "--wave") && i + 1 < argc) {       /* no launcher: a Wave Mode run, R:PICK,PICK,..
                                                                         * (roster indices; macro A: everyone attacks) */
            char *e;
            int r = (int)strtol(argv[++i], &e, 10);
            uint8_t picks[5];
            int np = 0;
            while ((*e == ':' || *e == ',') && np < 5) picks[np++] = (uint8_t)strtol(e + 1, &e, 10);
            const WaveRun *wr = wave_run(r);
            if (wr) {
                uint8_t m[ARENA_MACROS] = {0};
                for (int k = 0; k < np; k++) { m[4 * k] = picks[k] < wr->nroster ? wr->roster[picks[k]].id : 0; m[4 * k + 1] = 1; }
                wave_setup(r, picks, np, m);
                wave_sel_run = r;
                wave_npicks = np;                      /* (the setup screen: this party, these macros) */
                for (int k = 0; k < np; k++) wave_picks[k] = picks[k];
                memcpy(wave_m, m, ARENA_MACROS);
                wave_m_for = r;
                launch_wave = r;
                play_now = 1;
            }
        }
        /* testing: --menu F[:settings[:PAGE[:ROW]]] opens the system menu at
         * frame F (Settings on that page, that row highlighted; -1 the page
         * bar; F:journal:PAGE the Journal on that page); --capture F:FILE.bmp saves the rendered window at frame F and
         * exits (run with SDL_VIDEO_DRIVER=offscreen to keep it off the screen);
         * --test-keys F:KEYS:N,... holds keys by frame; --test-click F:X,Y
         * clicks the frame's pixel (X, Y) through the window, as a mouse would */
        else if (!strcmp(argv[i], "--menu") && i + 1 < argc) {
            char *e;
            test_menu_frame = strtoull(argv[++i], &e, 10);
            test_menu_journal = *e == ':' && e[1] == 'j';            /* F:journal[:PAGE]: the Journal */
            test_menu_settings = *e == ':';
            const char *p = test_menu_settings ? strchr(e + 1, ':') : NULL;
            if (p) {
                test_menu_page = atoi(p + 1);
                p = strchr(p + 1, ':');
                if (p) test_menu_row = atoi(p + 1);
            }
        } else if (!strcmp(argv[i], "--map") && i + 1 < argc) {       /* testing: the world map, as --menu */
            char *e;
            test_map_frame = strtoull(argv[++i], &e, 10);
            if (*e == ':') {
                test_map_zoom = (int)strtol(e + 1, &e, 10);
                if (*e == ':') test_map_x = strtof(e + 1, &e);
                if (*e == ':') test_map_y = strtof(e + 1, &e);
                test_map_go = *e == ':';
            }
        } else if (!strcmp(argv[i], "--macros") && i + 1 < argc) {
            test_macros_frame = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--test-fast") && i + 1 < argc) {
            test_fast_until = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--menu-script") && i + 1 < argc) {   /* with --menu: see menu_script_step */
            test_menu_script = argv[++i];
        } else if (!strcmp(argv[i], "--record") && i + 1 < argc) {
            test_record_path = argv[++i];
        } else if (!strcmp(argv[i], "--events") && i + 1 < argc) {
            test_events = argv[++i];
        } else if (!strcmp(argv[i], "--capture") && i + 1 < argc) {
            char *e;
            test_capture_frame = strtoull(argv[++i], &e, 10);
            test_capture_path = *e == ':' ? e + 1 : "capture.bmp";
        } else if (!strcmp(argv[i], "--test-rewind") && i + 1 < argc) {
            test_rewind_frame = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--test-rewind-menu") && i + 1 < argc) {
            test_rewind_menu = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--test-keys") && i + 1 < argc) {
            /* F:KEYS:N,... -- keys held from frame F for N frames (UDLRABCS) */
            char *s = argv[++i];
            while (*s && n_test_keys < 4096) {
                char *e;
                test_keys[n_test_keys].frame = strtoull(s, &e, 10);
                uint8_t k = 0;
                if (*e == ':') e++;
                for (; *e && *e != ':' && *e != ','; e++)
                    k |= *e == 'U' ? PAD_UP : *e == 'D' ? PAD_DOWN : *e == 'L' ? PAD_LEFT : *e == 'R' ? PAD_RIGHT
                       : *e == 'A' ? PAD_A : *e == 'B' ? PAD_B : *e == 'C' ? PAD_C : *e == 'S' ? PAD_START : 0;
                test_keys[n_test_keys].keys = k;
                test_keys[n_test_keys].len = *e == ':' ? strtoull(e + 1, &e, 10) : 1;
                n_test_keys++;
                s = *e == ',' ? e + 1 : e;
            }
        } else if (!strcmp(argv[i], "--test-click") && i + 1 < argc) {
            /* F:X,Y -- a left click at frame F on the game's frame pixel (X, Y) */
            char *e;
            test_click_frame = strtoull(argv[++i], &e, 10);
            if (*e == ':') test_click_x = strtof(e + 1, &e);
            if (*e == ',') test_click_y = strtof(e + 1, &e);
        }
        else if (!strcmp(argv[i], "--test-key") && i + 1 < argc) {
            /* F:NAME -- the key (SDL's name: E, Backspace ...) pressed at frame F */
            char *e;
            test_key_frame = strtoull(argv[++i], &e, 10);
            if (*e == ':') snprintf(test_key_name, sizeof test_key_name, "%s", e + 1);
        }
        else if (!strcmp(argv[i], "--test-hover") && i + 1 < argc) {
            /* F:X,Y -- the mouse moved at frame F to the game's frame pixel (X, Y) */
            char *e;
            test_hover_frame = strtoull(argv[++i], &e, 10);
            if (*e == ':') test_hover_x = strtof(e + 1, &e);
            if (*e == ',') test_hover_y = strtof(e + 1, &e);
        }
        /* testing the first run: --test-pick FILE answers the file dialog;
         * --no-dialogs writes message boxes to the log instead */
        else if (!strcmp(argv[i], "--test-pick") && i + 1 < argc) test_pick = argv[++i];
        else if ((!strcmp(argv[i], "--test-add") || !strcmp(argv[i], "--test-patch")) && i + 1 < argc) test_patch = argv[++i];
        else if (!strcmp(argv[i], "--test-voice-pack") && i + 1 < argc) test_patch = argv[++i];   /* (Mods > Audio's dialog) */
        else if (!strcmp(argv[i], "--test-confirm") && i + 1 < argc) test_confirm = argv[++i];  /* yes / no: a question's answer */
        else if (!strcmp(argv[i], "--no-dialogs")) no_dialogs = 1;
        /* testing the rumble: --test-rumble F (see test_pad_rumble) */
        else if (!strcmp(argv[i], "--test-rumble") && i + 1 < argc) test_rumble_frame = strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--test-surprise")) test_surprise = 1;
        else if (!strcmp(argv[i], "--opening") && i + 1 < argc) test_opening = atoi(argv[++i]) - 1;   /* that one of the launcher's openings */
        else if (!strcmp(argv[i], "--test-help")) test_help = 1;       /* (settings_help_check, as Settings is drawn) */
        else if (!strcmp(argv[i], "--test-ff") && i + 1 < argc) {   /* F:N: fast forward held N frames from F */
            char *e;
            test_ff_frame = strtoull(argv[++i], &e, 10);
            test_ff_len = *e == ':' ? strtoull(e + 1, NULL, 10) : 60;
        }
    }

    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");        /* touches are handled as touches (touch.h) */
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");  /* Back opens the system menu */
    /* Linux: SDL looks for controllers through libusb as well as hidraw, and
     * each time a USB device comes or goes it reads every device's
     * descriptors there, on this thread: up to 0.7 s of standstill measured.
     * hidraw finds the controllers; libusb is only for a few adapters. (An
     * SDL_HIDAPI_LIBUSB in the environment still decides.) */
    SDL_SetHint(SDL_HINT_HIDAPI_LIBUSB, "0");
    SDL_SetAppMetadata(APP_NAME, PSIV_VERSION, "com.psilok.psiv");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        message(SDL_MESSAGEBOX_ERROR, SDL_GetError(), NULL);
        return 1;
    }
    SDL_AddEventWatch(app_events, NULL);
    find_home();
    open_log();
    SDL_Log("%s %s on %s", APP_NAME, PSIV_VERSION, SDL_GetPlatform());
    load_settings();
    jukebox_find_files();                       /* the music pack's name and author: also shown on the title screen */
    {
        /* the modern sounds: the library beside the program (or in the APK's assets), else a development
         * build's res/sounds; and yours (sfx/sfx.ini in the home folder), which come first */
        char dir[1100];
        snprintf(dir, sizeof dir, "%ssounds", base_dir);
        sfx_library_load(dir, sound_file_read, sound_file_done);
        snprintf(dir, sizeof dir, "%sres/sounds", home);
        sfx_library_load(dir, sound_file_read, sound_file_done);
        path_in_home(dir, sizeof dir, "sfx");
        SDL_Log("sound effects: %d in the library; %d of yours (%s/sfx.ini)", sfx_library_count(), sfx_load(dir), dir);
    }
    load_voices();
    load_font();
    load_heading_font();
    ui_lang_apply();                                     /* the menus' language (the launcher's flag) */
    {   /* PSIV_WEATHER=rain (storm, snow...): this weather in every battle, for testing (as headless --weather) */
        const char *wx = getenv("PSIV_WEATHER");
        if (wx && *wx && weather_kind_by_name(wx) >= 0) weather_force(weather_kind_by_name(wx));
    }
    apply_enhancements();
    ui_set_image_look(picture_look());                   /* (Smoothing, for the portraits the port draws) */
    apply_audio();                                       /* the levels (the volume once the sound is open) */
    apply_cheats();
    resolve_bindings();
    rumble_set_level(rumble_setting());
#if MOBILE
    /* the device's own vibration motor, for when the controls can't rumble */
    if (SDL_InitSubSystem(SDL_INIT_HAPTIC)) {
        int n = 0;
        SDL_HapticID *ids = SDL_GetHaptics(&n);
        if (ids && n > 0 && (vibrator = SDL_OpenHaptic(ids[0])) && !SDL_InitHapticRumble(vibrator)) {
            SDL_CloseHaptic(vibrator);
            vibrator = NULL;
        }
        SDL_free(ids);
    }
    SDL_Log("rumble: %s; vibration motor: %s", rumble_level_name(rumble_get_level()), vibrator ? "yes" : "no");
#else
    SDL_Log("rumble: %s", rumble_level_name(rumble_get_level()));
#endif
    if (test_rumble_frame) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "PSIV test pad";
        d.Rumble = test_pad_rumble;
        if (!SDL_AttachVirtualJoystick(&d)) SDL_Log("rumble: no test pad: %s", SDL_GetError());
    }

    int scale = setting_int("video.scale");
    if (scale < 1) scale = 1;
    SDL_WindowFlags wflags = SDL_WINDOW_RESIZABLE;
#if MOBILE
    wflags |= SDL_WINDOW_FULLSCREEN;                      /* the whole screen, system bars hidden */
#endif
    bool renderer_created = false;
    int first_w = (int)lrintf(picture_width(widest_picture(), 224, 320) * (float)scale);     /* (as fit_window sizes it) */

#ifdef PSIV_HAVE_CRT_GDV_MINI
    /* The compiled shader uses DXIL, so request its Direct3D 12 backend. */
    if (SDL_SetHint(SDL_HINT_GPU_DRIVER, "direct3d12") &&
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "gpu")) {
        renderer_created = SDL_CreateWindowAndRenderer(
            "Phantasy Star IV", first_w, 224 * scale,
            wflags, &window, &renderer);
    }
    SDL_ResetHint(SDL_HINT_RENDER_DRIVER);
    SDL_ResetHint(SDL_HINT_GPU_DRIVER);
#endif

    /* Keep the original renderer as a fallback. */
    if (!renderer_created &&
        !SDL_CreateWindowAndRenderer("Phantasy Star IV", first_w, 224 * scale,
                                     wflags, &window, &renderer)) {
        message(SDL_MESSAGEBOX_ERROR, SDL_GetError(), NULL);
        return 1;
    }

    int crt_gdv_mini_available = 0;
#ifdef PSIV_HAVE_CRT_GDV_MINI
    int renderer_is_gpu = SDL_GetGPURendererDevice(renderer) != NULL;
    crt_gdv_mini_available = crt_gdv_mini_init();
    if (renderer_is_gpu && !crt_gdv_mini_available) {
        SDL_Log("CRT-GDV-Mini: initialization failed; falling back to the original renderer");
        crt_gdv_mini_quit();
        SDL_HideWindow(window);
        SDL_DestroyRenderer(renderer);
        renderer = SDL_CreateRenderer(window, NULL);
        if (!renderer) {
            message(SDL_MESSAGEBOX_ERROR, SDL_GetError(), NULL);
            SDL_DestroyWindow(window);
            return 1;
        }
        SDL_ShowWindow(window);
    }
    if (crt_gdv_mini_available) display_items_enable_crt_gdv_mini();
#endif

    SDL_Log("render driver: %s", SDL_GetRendererName(renderer));
    SDL_GPUDevice *gpu = SDL_GetGPURendererDevice(renderer);
    SDL_Log("GPU device: %s", gpu ? "available" : "unavailable");
    if (gpu) {
        SDL_Log("Shader formats: 0x%x", SDL_GetGPUShaderFormats(gpu));
        SDL_Log("GPU driver: %s", SDL_GetGPUDeviceDriver(gpu));
    }
    /* Accept a saved CRT filter only after the GPU renderer, shader format,
     * shader and render state have all proved usable. Otherwise restore the
     * game's actual default rather than duplicating its current value here. */
    if (!crt_gdv_mini_available && !SDL_strcasecmp(setting("video.filter"), "crt-gdv-mini")) {
        save_setting_str("video.filter", setting_default("video.filter"));
        ui_set_image_look(picture_look());
    }
    touch_init(MOBILE && !SDL_HasGamepad());             /* a phone starts with the on-screen pad, a handheld without */
    apply_touch();
    SDL_SetRenderVSync(renderer, 0);                    /* paced to 59.92 Hz ourselves */
#ifndef _WIN32
    {                                                   /* the icon (Windows: the exe's own, res/psiv.rc) */
        SDL_Surface *icon = SDL_CreateSurfaceFrom(PSIV_ICON_SIZE, PSIV_ICON_SIZE, SDL_PIXELFORMAT_ARGB8888,
                                                  (void *)psiv_icon, PSIV_ICON_SIZE * 4);
        if (icon) { SDL_SetWindowIcon(window, icon); SDL_DestroySurface(icon); }
    }
#endif
    if (setting_int("video.fullscreen")) SDL_SetWindowFullscreen(window, true);

    /* The game's native rate; SDL's stream resamples to the output device.
     * On Windows the device is opened in its own format. Asked for 53267 Hz,
     * Windows takes the device at that rate and resamples itself (its 10 ms
     * period is then 532.67 frames, which SDL rounds to 533), and every few
     * minutes the device falls to taking less than real time, up to a tenth
     * less, for most of a minute: the queue fills and frames of sound have
     * to be thrown away, two or three a second -- the hitches heard on
     * Windows and nowhere else. Side by side on the same device for five
     * minutes: 142 frames thrown away that way, none this way (the device's
     * side is in psiv.log with PSIV_AUDIO_LOG=1).
     * PSIV_AUDIO_DEVICE=game opens it at the game's rate (as before, and as
     * the other systems still do); =own in its own format anywhere. */
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, SOUND_RATE};
    const char *how = SDL_getenv("PSIV_AUDIO_DEVICE");
#ifdef _WIN32
    int own_format = !(how && !SDL_strcmp(how, "game"));
#else
    int own_format = how && !SDL_strcmp(how, "own");
#endif
    SDL_AudioDeviceID out = own_format ? SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL) : 0;
    if (out) {
        SDL_AudioSpec own;
        audio = SDL_GetAudioDeviceFormat(out, &own, NULL) ? SDL_CreateAudioStream(&spec, &own) : NULL;
        if (!audio || !SDL_BindAudioStream(out, audio)) {
            if (audio) SDL_DestroyAudioStream(audio);
            audio = NULL;
            SDL_CloseAudioDevice(out);
        }
    }
    if (!audio) audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (audio) {
        SDL_SetAudioStreamGain(audio, (float)setting_int("audio.volume") / 100.0f);
        SDL_SetAudioStreamGetCallback(audio, audio_requested, NULL);
        SDL_AudioSpec dev;
        int dev_frames = 0;
        if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(audio), &dev, &dev_frames)) {
            /* the cushion: twice the device's buffer and a frame, 50 ms at least */
            double buf_ms = dev.freq > 0 ? 1000.0 * dev_frames / dev.freq : 10.0, want_ms = 2.0 * buf_ms + 17.0;
            if (want_ms < 50.0) want_ms = 50.0;
            audio_target = (int)(want_ms / 1000.0 * SOUND_RATE) * 4;
            audio_late_us = (int)(buf_ms * 2500.0);
            SDL_Log("audio: %s, %d Hz, %d channels, %d-frame buffer (%.1f ms); %.0f ms kept queued",
                    SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(audio)), dev.freq, dev.channels, dev_frames,
                    buf_ms, want_ms);
        }
        SDL_ResumeAudioStreamDevice(audio);
    } else {
        SDL_Log("no audio: %s", SDL_GetError());
    }

    /* the launcher first -- unless told to play at once (--play), or a test
     * drives the game from its first frame (--menu, --test-keys, --test-click,
     * --test-rumble, or --capture without a --menu-script for the launcher; --events drives the launcher
     * itself, its --test-keys being for the game after it) */
    {   /* the first start: no language chosen yet, no ROM installed (the launcher opens on its own screen) */
        char usa[1100], jp[1100];
        path_in_home(usa, sizeof usa, rom_installed(CART_USA));
        path_in_home(jp, sizeof jp, rom_installed(CART_JAPAN));
        welcome_first = !rom_arg && !setting("ui.language")[0] && !file_exists(usa) && !file_exists(jp);
    }
    rom_look();                                          /* the installed ROM, or one dropped in the folder */
    previews_start();                                    /* the settings' previews, if not made yet (in the background) */
    if (!play_now && !test_menu_frame && (!n_test_keys || test_events) && !test_click_frame && !test_rumble_frame &&
        (!test_capture_path || test_menu_script))
        launcher();                                      /* until Start game, with a ROM */
    else if (!rom_ensure())
        quit(0);

    bus_init(rom_buf, rom_size);
    previews_start();                                  /* (a ROM chosen just now: its previews) */
    game_setup();
    SDL_Log("side panels: %d portraits from the ROM", panels_init());
    clock_restart();
    par_sdl_start();                                   /* the picture's helper threads (par.h) */
    SDL_Log("drawing on %d thread%s", par_sdl_threads(), par_sdl_threads() == 1 ? "" : "s");
    {   /* PSIV_PERF=1: time each frame's parts into the log (perf.h) */
        const char *v = SDL_getenv("PSIV_PERF");
        perf_enable(v && *v == '1');
    }
    SDL_DetachThread(SDL_CreateThread(watchdog, "psiv-watchdog", NULL));

    m68k.s = 1;
    m68k.imask = 7;
    A(7) = rd32(0);
    diag_stack_top = A(7);
    game_run(game_reset);                              /* on its own stack (rewind.h); never returns */
    quit(1);
    return 1;
}

/* what the launcher chose, set up for the console's first frame: the Boss Arena's fight or Wave Mode's run
 * (their own saves), or the player's saves -- Continue's through the title to its save, unseen */
static void game_setup(void) {
    if (launch_arena >= 0 || launch_wave >= 0) {       /* the Boss Arena: the fight's own save, never the player's */
        arena_mode = 1;
        cheats_suspend(1);                             /* every fight fair, whatever Settings > Cheats says */
        rewind_set_enabled(0);                         /* and no going back in one (apply_enhancements keeps it so) */
        launch_continue = 0;
    }
    if (arena_mode && launch_wave >= 0) {
        wave_load_first();                             /* Wave Mode: its run (wave_setup by the menu or --wave) */
    } else if (arena_mode) {
        int first = arena_pics_missing() ? arena_next_missing(0) : -1;
        if (first >= 0) {                              /* the bosses' pictures first, once (arenapic.h) */
            arena_scanning = 1;
            arena_scan_done = 0;
            arena_scan_total = arena_pics_missing();
            arena_set_scan(1);
            SDL_Log("arena: gathering %d pictures", arena_scan_total);
            arena_load(first);
        } else arena_load(launch_arena);
    } else {
    if (launch_continue && !classic_mode() && cont.page != AUTO_PAGE)
        save_setting_int("saves.page", cont.page + 1);     /* Continue: its page (the auto save: the page last in use) */
    if (!classic_mode()) {                             /* the page of saves last in use */
        save_page = setting_int("saves.page") - 1;
        if (save_page < 0 || save_page >= SAVEPAGES_MAX) save_page = 0;
    }
    savepages_set_page(save_page);
    sram_load();
    if (launch_continue && cont.page == AUTO_PAGE) auto_swap_in();   /* the auto save: in the cartridge's place till loaded */
    if (launch_continue) savepages_continue(cont.slot);   /* through the title to that save, unseen */
    else if (launch_new) savepages_new_game();         /* ... or, the film seen, to a new game */
    launch_new = 0;
    autosave_reset();
    }
}

/* Return to menu (the pause menu), between two frames: the game's saves written as Quit writes them, the
 * session's own modes ended, the launcher; then what's chosen there from the console's first frame, as the
 * Boss Arena starts each fight (rewind_restart: the machine as it was, the player's saves read again) */
static void back_to_launcher(void) {
    to_launcher = 0;
    quit_to_menu = 0;
    rumble_off();
    audio_rest();
    if (audio) SDL_ClearAudioStream(audio);
    auto_swap_out();                                   /* (the auto save in the cartridge's place: the saves back) */
    sram_flush();
    explored_store();
    worldmap_stop();
    map_open = 0;
    paused = 0;
    savepages_continue(-1);                            /* (a Continue on its way: no more) */
    if (arena_mode) {                                  /* out of the Boss Arena or Wave Mode */
        wave_stop();
        wave_mode = 0;
        arena_begin(-1);
        arena_scanning = 0;
        arena_set_scan(0);
        arena_result = -1;
        arena_go = -1;
        arena_mode = 0;
        cheats_suspend(0);
    }
    SDL_Log("return to menu at frame %llu", (unsigned long long)frame_count);
    holding = 1;                                       /* (the watchdog: the launcher is no hang) */
    launcher();
    holding = 0;
    rewind_restart();                                  /* the console as it started, after this frame */
    game_setup();
    apply_enhancements();                              /* (Go back on again, out of the Arena; the launcher's Settings) */
    apply_cheats();
    clock_restart();
    work_start = 0;
}
