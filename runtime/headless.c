/*
 * Headless front end: run the game with no window, scripted input and PNG
 * screenshots. Used for testing (and by Claude to see what the port draws).
 *
 *   psiv_headless [options]
 *     --rom PATH         ROM (default rom/psiv.bin)
 *     --frames N         stop after N frames (default 600)
 *     --press F[-G]:KEYS:N[:EVERY]  hold KEYS from frame F for N frames; KEYS
 *                        from U D L R A B C S (S = Start); EVERY: again each
 *                        EVERY frames (up to frame G). Repeatable.
 *     --shot F:PATH      save frame F as a PNG. Repeatable. With --movie, F is a
 *                        logical frame.
 *     --movie FILE       input movie by logical frame (the frames where the game
 *                        reads the pad), so the same file drives BizHawk
 *                        (tools/bizhawk/movie.lua) identically. Lines:
 *                          L KEYS [N]    hold KEYS from logical frame L for N frames (default 1)
 *                          +D KEYS [N]   the same, D frames after the previous line's start
 *                        KEYS from U D L R A B C S, or - for none; # starts a comment
 *     --shot-every N:DIR with --movie or --replay: a PNG every N logical frames into DIR
 *     --shot-range F1-F2 limit --shot-every to these logical frames
 *     --depth L[:S]      battle depth at level L (0 off, 1 subtle, 2 strong); shots
 *                        of battle frames show it, composed at S x (default 2)
 *     --weather L[:KIND] battle weather (with --depth): 0 off, 1 light, 2 heavy; KIND
 *                        (rain, storm, snow, clouds, debris, clear) in every battle
 *     --weather-sound 0  the weather's rain and thunder silent
 *     --water S          the field's living water and swaying trees (fieldfx.h);
 *                        shots of the field show them, composed at S x
 *     --no-trees / --no-water   leave one of them out
 *     --diagonal         diagonal steps on the field with two directions held (walkto.h)
 *     --title-art        the port's IV and RECOMP on the title screen (titleart.h)
 *     --no-pan           battles: no camera pan to the one attacked (battleui.h)
 *     --field-menu       the field menu redrawn (fieldmenu.h; needs --text FONT)
 *     --cheat NAME[=V]   a cheat (cheats.h): hp, tp, nobattles, halfbattles, money,
 *                        meseta=2|4, exp=2|4, weak
 *     --arena N          the Boss Arena (arena.h): boss N (story order) with its story party, from a
 *                        save made for it (Continued with the usual presses unless --press is given);
 *                        stops when the fight is won or lost
 *     --arena-scan N:FILE  the same fight only staged: its picture recorded (arenapic.h) into FILE
 *     --translation FILE a translation pack (tools/translate): its dialogue (with --text FONT)
 *     --voices DIR       the party's battle voices from DIR/<name>_<moment>_<n>.wav (battlevox.h)
 *     --scene-voices DIR a voiced-scenes pack: DIR/scenes.txt and its clips (scenevox.h)
 *     --auto-text        auto-advance voiced scenes (scenevox.h)
 *     --font FILE        a face of the port's own in place of the game's letters (hdtext.h, a font mod);
 *                        repeatable, since the dialogue's 8 x 16 and the windows' 8 x 8 are two files
 *     --stances FILE     what each party member's standing block in battle is made of, as JSON
 *                        (spritemod.h; tools/sprites/stance_table.py makes the workshop's table from it)
 *     --story-panels DIR every story panel the ROM has (romart.h), as PNGs and a panels.json of their
 *                        sizes -- to hold the sprite workshop's own reading of them against the port's
 *     --attack-film FILE what each enemy shows as the battle goes, a line of JSON a frame: its body's
 *                        pose, what each cell of its block shows, and every sprite drawn from its
 *                        attack's art, placed against its block (spritemod.h; tools/sprites/attack_film.py
 *                        stages the battles and makes the table)
 *     --journal N        print the journal (journal.h) at logical frame N: the
 *                        story's step, the steps before it not reached, the jobs
 *     --layers F:PREFIX  frame F's layers as PNGs, plane A's tiles and the sprite
 *                        table as text (for working out what the game draws where)
 *     --sram FILE        battery save to load before power-on (8 KB, the odd
 *                        bytes of $200001-$203FFF, as saves/psiv.srm; or an
 *                        emulator's .srm: BizHawk, Gens, Kega Fusion)
 *     --sram-out FILE    write the battery save when the run ends
 *     --autosave-at F:FILE  the port's own save (autosave.h) made at logical
 *                        frame F, if the game could be saved then
 *     --autosave FILE    auto save on: each one it makes is written there
 *     --macros F         the ready-made macros (macros.h) the party could have at
 *                        logical frame F, printed; --macro-fill F[o]: all eight of
 *                        the game's set to them then (o: as if set by hand)
 *     --macro-put F:N[r|f][d]  ready-made macro N alone, as macro H (to compare: r
 *                        its turns the other way round, f those of the combination
 *                        first; d: those not in the combination guard)
 *     --macro-found all|BITS  these combinations found already (they are listed
 *                        once they have come off; each one that does is printed)
 *     --macro-keep FILE  macros that keep up with the party, remembered in FILE
 *     --macro-party F:IDS  the party made these (IDs, commas between) at logical
 *                        frame F, its macros as the game's own events leave them
 *     --where L,L,...    print the 68000 call chain at these logical frames
 *     --replay TRACE     replay a BizHawk reference trace (tools/bizhawk/record.lua):
 *                        its input and lag per logical frame, checking memory
 *                        hashes; stops at the first difference and dumps the
 *                        port's memory next to the trace
 *     --keep-going       with --replay: count differing frames instead of stopping
 *     --wav PATH         write the audio (stereo 16-bit, 53,267 Hz) to a WAV file
 *     --ymlog PATH       log every YM2612/PSG write ("sample chip reg value")
 *     --song ID          only the sound driver, no game (as the launcher's music,
 *                        frame.h): sound ID (hex) for --frames ticks, to --wav
 *     --music ID:F       jukebox: at frame F stop all sound, then request sound ID
 *                        (hex, e.g. 84) the way the game does, via Sound_Index ($FF500A)
 *     --algol            the music on Algol: the game's own instruments, clean (algol2.h)
 *     --proto-algol      ... on Proto Algol, the first, with instruments of its own (algol.h)
 *     --algol-bank ROM   with the instruments of a SNES game you own (snesbank.h)
 *     --custom-music DIR your own music files in place of the game's songs (music.h)
 *     --levels M:E:V     Settings > Sound's levels, percent: the music, the sound
 *                        effects, the voices (mixbus.h); default 100:100:100
 *     --fpview S        first-person dungeons (fpview.h); shots at S x
 *     --click F:X,Y[,R]  with --movie: a mouse click at logical frame F on frame
 *                        pixel (X, Y) -- click to walk (walkto.h), battle menus
 *                        (battleui.h); R: the right button; repeatable. Without
 *                        a movie, at frame F: the field menu's mouse
 *                        (fieldmenu.h; X, Y on the whole picture); ,U / ,D: a
 *                        turn of the wheel up / down
 *     --poke F[-G]:ADDR=VAL  testing: set RAM byte $FFADDR to VAL (both hex) before
 *                        the work after frame F (each frame to G); logical with
 *                        --movie; repeatable
 *     --teleport F:MAP:X:Y[:FACE[:ALIGN]]  testing (footage): at frame F go to field
 *                        map MAP, starting at X,Y (Map_Start_X/Y_Pos), as a map
 *                        transition does (hex after F); repeatable
 *     --dump-at N[-M]    dump raw RAM/VRAM/CRAM/VSRAM at logical frame N
 *                        (next to the trace, or build/bizhawk/port.*); with -M, at
 *                        every frame N..M, each to PREFIX.NNNNNN.*
 *     --dump-to PREFIX   ... to PREFIX.ram.bin etc. instead
 *     --rumble-log       print each rumble effect as it's detected (rumble.h)
 *     --bot SEED[:WALK[:N[:V]]]  play by itself (testbot.h): Continue from the
 *                        save, walk (WALK = LR, UD, RL or DU) until a battle,
 *                        fight N battles with planned commands, save in slot 1,
 *                        stop; V: board a vehicle first (1 Land Rover, 2 Ice
 *                        Digger, 3 Hydrofoil)
 *     --bot-movie FILE   write the bot's input as a movie (--movie, movie.lua)
 *     --preview-scene S  a settings preview's scene (clip.h), with the party of the Boss
 *                        Arena's tenth fight: battle (a rainy fight on Uzo's grass, Motavia:
 *                        for Depth, Fog, Camera, Weather, Effects, Strike zoom), opening (its
 *                        start), moves (a little later: Party moves), plant (a fight in the Bio-Plant: 3D
 *                        backdrops), menus (its first turn, with the menus), field (Uzo's coast:
 *                        Water, Trees, Smoothing, Widescreen ...), sea (the fight in the
 *                        Hydrofoil: Backdrops) or zio (the Arena's fight with Zio at Nurvus); the settings as given (--depth L:1 ...)
 *     --no-intro, --no-strike, --no-backdrops, --no-battle-ui
 *                        Settings > Battles' Opening, Strike zoom, Backdrops and Menus off
 *                        ... or the launcher's Menu transitions: walk (the party walking
 *                        Uzo's coast, on Motavia's world map; --walk-world 1 or 2: set down on
 *                        Dezolis or Rykros instead)
 *     --battle-cards     Settings > Battles' Party cards: Portrait (with --battle-ui)
 *     --moves            Settings > Battles' Party moves (with --depth and --battle-ui)
 *     --soft-shadows     Settings > Battles' Shadows: Soft
 *     --backdrops-3d     Settings > Battles' 3D backdrops
 *     --clip FILE        with --preview-scene: its clip recorded into FILE, then stop
 *     --map-pic LVL:W:H  with --preview-scene walk: instead, the world map round the walk's first
 *                        view (its middle in the picture's), W x H at level LVL (worldmap_render);
 *                        LVL:whole, the whole of it
 *     --nice             run at a low priority (the game makes its previews this way)
 *     --worldmap L:PREFIX[:MODE]  the world map (worldmap.h; MODE 1 explored, 2 all of it: the
 *                        default) kept each frame; at logical frame L its pictures -- PREFIX-world.png
 *                        (the whole world at 1/4), -near.png (round the party at 1/2), -full.png
 *                        (at full size) -- and the places it names
 *     --worldmap-go L:X:Y  at logical frame L the party sets out for map pixel (X, Y), as a click on
 *                        the map would send it (with --movie or --preview-scene: the pad is the walk's)
 *
 * Built into the game as well: `psiv --headless [options]` (main_sdl.c), so the
 * game can make its settings previews without a program of its own beside it.
 *
 * Prints game-mode changes and, at the end, a RAM checksum. Built with
 * PSIV_TRACE it also prints the hottest code blocks.
 */
#include "bus.h"
#include "diag.h"
#include "depth.h"
#include "hdtext.h"
#include "panels.h"
#include "autosave.h"
#include "macros.h"
#include "battleui.h"
#include "fieldmenu.h"
#include "algol.h"
#include "music.h"
#include "fpview.h"
#include "walkto.h"
#include "titleart.h"
#include "rewind.h"
#include "weather.h"
#include "fieldfx.h"
#include "battlevox.h"
#include "scenevox.h"
#include "journal.h"
#include "romart.h"
#include "enemyart.h"
#include "cheats.h"
#include "arena.h"
#include "arenapic.h"
#include "widemap.h"
#include "rumble.h"
#include "sfx.h"
#include "frame.h"
#include "m68k.h"
#include "uikit.h"
#include "cart.h"
#include "ipsimport.h"
#include "mixbus.h"
#include "sha256.h"
#include "sound.h"
#include "spritemod.h"
#include "testbot.h"
#include "translate.h"
#include "vdp.h"
#include "wave.h"
#include "clip.h"
#include "worldmap.h"

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32                        /* --nice (not windows.h: its macros) */
__declspec(dllimport) void *__stdcall GetCurrentProcess(void);
__declspec(dllimport) int __stdcall SetPriorityClass(void *process, unsigned long priority_class);
#define IDLE_PRIORITY_CLASS 0x40
#else
#include <unistd.h>
#endif

#ifdef PSIV_IN_APP                   /* in the game (headless_app.c): its own names for the front end's hooks */
#define main headless_main
#define platform_frame headless_platform_frame
#define platform_audio headless_platform_audio
#define platform_fatal headless_platform_fatal
#endif

#define GAME_MODE 0xEF00u

typedef struct { uint64_t frame, len, every, end; uint8_t keys; } Press;
typedef struct { uint64_t frame; const char *path; } Shot;
static Press presses[256];
static Shot shots[64];
static int npress, nshot;
static struct { uint64_t frame; int x, y, right, wheel; } clicks[64];   /* --click */
static int nclick;
static struct { uint64_t from, to; uint32_t addr; uint8_t val; } pokes[64];   /* --poke */
/* --teleport: a map change as a map transition makes one (DoMapTransitionData):
 * the map, where the party starts (Map_Start_X/Y_Pos, as the RAM holds them),
 * facing and alignment, then Game_Mode_Index 8 (load the field map) */
static struct { uint64_t frame; unsigned map, x, y, face, align; } teleports[16];
static int nteleport;
static int npoke;
static Press *movie;                 /* --movie: events by logical frame */
static int nmovie;
static uint64_t movie_end;           /* last logical frame the movie touches */
static uint64_t shot_every;
static const char *shot_dir;
/* --preview-scene / --clip: logical frames clip_from..clip_to, every clip_step, the top clip_h rows */
static uint64_t clip_from, clip_to, clip_step = 4;
static int clip_h;
static const char *clip_path;
/* --preview-scene walk: the launcher's Menu transitions (main_sdl.c) */
static int walk_scene;
#define WALK_FROM     1000             /* the walk: from here (the map of Motavia whole well before) */
#define WALK_FRAMES   80
/* the way they walk, "KEYS:FRAMES,..." from WALK_FROM - its first part's frames (so the line has formed behind the
 * leader when the clip starts): south down Uzo's sand spit, toward the viewer */
#define WALK_WAY      "D:40,D:120"
static int map_pic = -1, map_pic_w, map_pic_h;   /* --map-pic LVL:W:H: the map round the walk's first view, instead */
static int map_pic_whole;                        /* --map-pic LVL:whole: the whole of the map */
static int walk_world;                           /* --walk-world: the planet the walk is set down on (0-2) */
static int town_scene;                           /* --preview-scene town: Aiedo's whole map, for a new game's flight (tour.h) */
/* --worldmap, --worldmap-go */
static int wm_on, wm_go_x, wm_go_y;
static uint64_t wm_at, wm_go_at;
static char wm_prefix[400];
static double wm_worst;
static int trace_pad;                /* --trace-pad: print movie input and the game's joypad bytes */
static uint64_t frame_limit = 600;
static int music_id = -1;
static int song_only = -1;                 /* --song: the sound driver alone, this song */
static uint64_t music_frame;
static uint64_t test_fatal_frame;          /* --test-fatal: exercise the crash report */
static uint16_t last_mode = 0xFFFF;

/* ------------------------------------------------------------------ PNG (stored deflate, no zlib) */
static uint32_t crc_table[256];
static uint32_t crc32_update(uint32_t c, const uint8_t *p, size_t n) {
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            crc_table[i] = v;
        }
    c ^= 0xFFFFFFFFu;
    while (n--) c = crc_table[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n) {
    uint8_t hdr[8];
    be32(hdr, n);
    memcpy(hdr + 4, type, 4);
    fwrite(hdr, 1, 8, f);
    if (n) fwrite(data, 1, n, f);
    uint32_t c = crc32_update(0, hdr + 4, 4);
    c = crc32_update(c, data, n);
    be32(hdr, c);
    fwrite(hdr, 1, 4, f);
}
static void save_png_stride(const char *path, const uint32_t *px, int w, int h, int stride) {
    size_t raw_n = (size_t)h * (1 + (size_t)w * 3);
    uint8_t *raw = malloc(raw_n), *z = malloc(raw_n + raw_n / 65535 * 5 + 64);
    size_t o = 0;
    for (int y = 0; y < h; y++) {
        raw[o++] = 0;                                   /* filter: none */
        for (int x = 0; x < w; x++) {
            uint32_t c = px[(size_t)y * (size_t)stride + (size_t)x];
            raw[o++] = (uint8_t)(c >> 16); raw[o++] = (uint8_t)(c >> 8); raw[o++] = (uint8_t)c;
        }
    }
    size_t zn = 0;
    z[zn++] = 0x78; z[zn++] = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw_n; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    for (size_t pos = 0; pos < raw_n;) {
        size_t n = raw_n - pos > 65535 ? 65535 : raw_n - pos;
        z[zn++] = pos + n == raw_n;                     /* BFINAL, stored */
        z[zn++] = (uint8_t)n; z[zn++] = (uint8_t)(n >> 8);
        z[zn++] = (uint8_t)~n; z[zn++] = (uint8_t)(~n >> 8);
        memcpy(z + zn, raw + pos, n);
        zn += n; pos += n;
    }
    be32(z + zn, b << 16 | a); zn += 4;
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); free(raw); free(z); return; }
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)w); be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    fwrite(sig, 1, 8, f);
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, (uint32_t)zn);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw); free(z);
}
static void save_png(const char *path, const uint32_t *px, int w, int h) {
    save_png_stride(path, px, w, h, VDP_MAX_W);
}

/* --depth L[:S]: battle depth at level L; screenshots of battle frames show
 * it, composed at S times the game's resolution (default 2) */
static int depth_scale, depth_active, text_scale = 3, panels_on, out_w, fp_scale, water_scale;
static uint64_t shot_from, shot_to;              /* --shot-range F1-F2 */
static uint32_t depth_buf[VDP_MAX_W * 4 * VDP_MAX_H * 4];

/* ------------------------------------------------------------------ audio */
static FILE *wav;
static uint32_t wav_samples;
static int32_t audio_peak;

static void le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void wav_header(FILE *f, uint32_t samples) {
    uint8_t hdr[44] = {0};
    memcpy(hdr, "RIFF", 4);
    le32(hdr + 4, samples * 4 + 36);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    le32(hdr + 16, 16);
    hdr[20] = 1;                       /* PCM */
    hdr[22] = 2;                       /* stereo */
    le32(hdr + 24, SOUND_RATE);
    le32(hdr + 28, SOUND_RATE * 4);
    hdr[32] = 4;
    hdr[34] = 16;
    memcpy(hdr + 36, "data", 4);
    le32(hdr + 40, samples * 4);
    fseek(f, 0, SEEK_SET);
    fwrite(hdr, 1, 44, f);
    fseek(f, 0, SEEK_END);
}

void platform_audio(const int16_t *samples, int count) {
    for (int i = 0; i < count * 2; i++) {
        int32_t a = samples[i] < 0 ? -samples[i] : samples[i];
        if (a > audio_peak) audio_peak = a;
    }
    if (wav) {
        fwrite(samples, 4, (size_t)count, wav);           /* little-endian hosts */
        wav_samples += (uint32_t)count;
    }
}

/* ------------------------------------------------------------------ report */
void platform_fatal(const char *text) {
    fflush(stdout);
    printf("FATAL at port frame %llu: %s", (unsigned long long)frame_count, text);
    fflush(stdout);
    exit(1);
}

static const char *sram_out;           /* --sram-out */
static uint64_t autosave_at;           /* --autosave-at F:FILE: the port's own save (autosave.h) made at logical frame F */
static const char *autosave_path;
static const char *autosave_file;      /* --autosave FILE: auto save on, each one written there */
static uint64_t macros_at, macros_fill_at, macros_put_at;      /* --macros F, --macro-fill F, --macro-put F:N[r] */
static int macros_put_plan, macros_fill_own;
static const char *macros_put_how = "";
static struct { uint64_t at; const char *ids; } macro_party[16];   /* --macro-party F:IDS */
static int nmacro_party;
static const char *bot_movie;          /* --bot-movie: the bot's input, as a movie */

static const char *stances_out;          /* --stances FILE: the party's battle blocks (below) */
static const char *panels_dir;           /* --story-panels DIR: every story panel, as PNGs */
static FILE *film_out;                   /* --attack-film FILE */

/* --attack-film: one line a frame for each enemy on the screen: its number, where its block stands, the attack
 * pose it shows whole (-1: standing), how many of its cells are strange, and each sprite drawn from its attack's
 * art -- tile in that art, size (columns - 1 << 2 | rows - 1), palette line, flips (h | v << 1), priority, and
 * where it is against the block's top left corner, in pixels. Only frames with something to say: a sprite up,
 * or the body in an attack pose. */
static void film_frame(uint64_t f) {
    int mw = vdp_width(), h40 = mw == 320;
    uint32_t base = (uint32_t)(vdp.reg[5] & (h40 ? 0x7E : 0x7F)) << 9;
    int pw = 64 * 8, ph = 32 * 8;                               /* (the film is only of the 64 x 32 plane battles use) */
    for (int k = 0; k < 4; k++) {
        int id, col, row, pose, strange;
        if (!spritemod_enemy_now(k, &id, &col, &row, &pose, &strange)) continue;
        const EnemyArt *e = enemyart(id);
        if (!e) continue;
        unsigned fr = 0x4400u + (unsigned)(k + 5) * 0x40u;
        int alo = (int)((unsigned)(m68k_ram[fr + 0x10] << 8 | m68k_ram[fr + 0x11]) >> 5);
        int hs, vs;
        vdp_plane_scroll(0, col * 8, row * 8, &hs, &vs);
        int bx = (col * 8 + hs) & (pw - 1), by = (row * 8 - vs) & (ph - 1);   /* the block's top left on the screen */
        char line[8192];
        static char cells[SPRITEMOD_CELLS_MAX * 8];
        int32_t cc[SPRITEMOD_CELLS_MAX];
        int nc = spritemod_enemy_cells(k, cc), standing = 1;
        size_t cn = 0;
        for (int i = 0; i < nc && cn < sizeof cells - 16; i++) {    /* a token a cell: - nothing, ? strange, the pose, #tile of its art, %tile of its pieces' pool, &tile of its extra art, @tile of its attack's (with flips, and p + the palette line) */
            int c = cc[i];
            if (c == -1) cells[cn++] = '-';
            else if (c == -2) cells[cn++] = '?';
            else if (c & (SPRITEMOD_CELL_TILE | SPRITEMOD_CELL_ATT | SPRITEMOD_CELL_POOL | SPRITEMOD_CELL_EXTRA))
                cn += (size_t)snprintf(cells + cn, sizeof cells - cn, "%c%X%s%s%s",
                                       c & SPRITEMOD_CELL_ATT ? '@' : c & SPRITEMOD_CELL_POOL ? '%' : c & SPRITEMOD_CELL_EXTRA ? '&' : '#', (unsigned)(c & 0x7FF),
                                       c & 0x800 ? "h" : "", c & 0x1000 ? "v" : "", c & SPRITEMOD_CELL_ATT ? (const char *[]){"p0", "p1", "p2", "p3"}[c >> 13 & 3] : "");
            else cells[cn++] = c < 10 ? (char)('0' + c) : (char)('A' + c - 10);
            cells[cn++] = ' ';
            standing &= c == 0;
        }
        if (cn) cn--;
        cells[cn] = 0;
        int n = snprintf(line, sizeof line, "{\"f\":%llu,\"k\":%d,\"id\":%d,\"pose\":%d,\"strange\":%d,\"bx\":%d,\"by\":%d,\"cells\":\"%s\",\"sp\":[",
                         (unsigned long long)f, k, id, pose, strange, bx, by, standing ? "" : cells);
        int link = 0, guard = 0, any = 0;
        do {
            const uint8_t *s = &vdp.vram[(base + (uint32_t)link * 8) & 0xFFFF];
            const uint8_t *c = &vdp.sat_cache[((uint32_t)link * 8) & (h40 ? 0x3FF : 0x1FF)];
            int sy = ((c[0] << 8 | c[1]) & 0x3FF) - 128, sx = vdp_sprite_x((unsigned)(s[6] << 8 | s[7]));
            unsigned size = c[2] & 0xF;
            unsigned attr = (unsigned)(s[4] << 8 | s[5]);
            int tile = (int)(attr & 0x7FF), cnt = (int)(((size >> 2) + 1) * ((size & 3) + 1));
            int at = -1;                                     /* its first tile in the art (enemyart.h: its attack's, a move with others') */
            for (int t = 0; t < e->nsheet && at < 0; t++) if (enemyart_place(e, t, alo) == tile) at = t;
            if (at >= 0 && at + cnt <= e->nsheet) {
                int same = 1;
                for (int j = 0; j < cnt && same; j++)
                    same = !memcmp(&vdp.vram[((uint32_t)(tile + j) * 32u) & 0xFFFF], e->att + (size_t)(at + j) * 32, 32);
                if (same && n < (int)sizeof line - 80) {
                    n += snprintf(line + n, sizeof line - (size_t)n, "%s[%d,%u,%u,%u,%u,%d,%d]", any ? "," : "",
                                  at, size, attr >> 13 & 3, attr >> 11 & 3, attr >> 15 & 1, sx - bx, sy - by);
                    any = 1;
                }
            }
            link = c[3] & 0x7F;
        } while (link && ++guard < 80);
        if (!any && pose < 0 && standing) continue;
        int rlo = 0, rnt = 0, ralo = 0, rnatt = 0, rnpool = 0;
        spritemod_enemy_ranges(k, &rlo, &rnt, &ralo, &rnatt, &rnpool);
        int body = -1;                                       /* where its extra art is on the sheet, and the enemies' two palette lines */
        for (int m = 0; m < e->nmore; m++) if (e->more[m].place == ENEMYART_BODY) body = e->more[m].at;
        char pal[2][16 * 4 + 1];
        for (int i = 0; i < 32; i++) snprintf(pal[i / 16] + i % 16 * 4, 5, "%03X ", vdp.cram[16 + i] & 0xEEE);
        pal[0][63] = pal[1][63] = 0;
        fprintf(film_out, "%s],\"lo\":%d,\"tiles\":%d,\"alo\":%d,\"natt\":%d,\"npool\":%d,\"w\":%d,\"body\":%d,\"c1\":\"%s\",\"c2\":\"%s\"}\n",
                line, rlo, rnt, ralo, rnatt, rnpool, e->w, body, pal[0], pal[1]);
    }
}
static const char *faces[4];             /* --font FILE: faces in place of the game's letters */
static int nfaces;
static void write_stances(void);

/* --story-panels DIR: every story panel the ROM has, as the port reads them (romart_panel), for holding the sprite
 * workshop's own reading of them against this one */
static void write_panels(const char *dir) {
    char path[1024];
    snprintf(path, sizeof path, "%s/panels.json", dir);
    FILE *f = fopen(path, "w");
    if (!f) { fprintf(stderr, "--story-panels: cannot write into %s\n", dir); return; }
    int n = 0;
    fputs("{\n", f);
    for (int i = 0; i < 7 * 64; i++) {
        int w = 0, h = 0;
        uint8_t *rgba = romart_panel(i, &w, &h);
        if (!rgba) continue;
        if (n++) fputs(",\n", f);
        fprintf(f, "  \"%02X\": {\"w\": %d, \"h\": %d}", (unsigned)i, w, h);
        snprintf(path, sizeof path, "%s/panel_%02X.png", dir, (unsigned)i);
        uint32_t *px = malloc((size_t)w * (size_t)h * 4);
        if (px) {
            for (int p = 0; p < w * h; p++)       /* the PNG writer's own order */
                px[p] = (uint32_t)rgba[p * 4 + 2] | (uint32_t)rgba[p * 4 + 1] << 8 |
                        (uint32_t)rgba[p * 4] << 16 | 0xFF000000u;
            save_png_stride(path, px, w, h, w);
            free(px);
        }
        free(rgba);
    }
    fputs("\n}\n", f);
    fclose(f);
    printf("--story-panels: %d of them into %s\n", n, dir);
}

static void report(void) {
    if (stances_out) write_stances();
    if (film_out) { fclose(film_out); film_out = NULL; }
    if (bot_movie && testbot_on()) {
        FILE *mf = fopen(bot_movie, "w");
        if (mf) { testbot_movie(mf); fclose(mf); printf("wrote %s\n", bot_movie); }
    }
    if (sram_out) {
        FILE *sf = fopen(sram_out, "wb");
        if (sf) { fwrite(bus_sram, 1, sizeof bus_sram, sf); fclose(sf); printf("wrote %s\n", sram_out); }
    }
    uint32_t hash = 2166136261u;                       /* FNV-1a over work RAM */
    for (int i = 0; i < 0x10000; i++) hash = (hash ^ m68k_ram[i]) * 16777619u;
    printf("frames %llu, RAM FNV-1a %08X, audio peak %d\n", (unsigned long long)frame_count, hash, audio_peak);
    /* the game's own state, for comparing runs with the port's additions on
     * and off: without the sound driver's RAM ($5000-$55FF: the port's sound
     * effects take their requests out of its queue), the stack ($4800-$4FFF:
     * registers left there differ when widescreen keeps more sprites), the
     * sprite table and its counters ($FC00-$FE85, $EF18-$EF1B: widescreen's
     * margins) and VInt's copy of the VDP status ($EF22) */
    uint32_t game = 2166136261u;
    for (int i = 0; i < 0x10000; i++) {
        if ((i >= 0x4800 && i < 0x5600) || (i >= 0xFC00 && i < 0xFE86) || (i >= 0xEF18 && i < 0xEF1C)
            || (i >= 0xEF22 && i < 0xEF24))
            continue;
        game = (game ^ m68k_ram[i]) * 16777619u;
    }
    printf("game RAM FNV-1a %08X (without sound, stack and sprite table)\n", game);
    uint64_t limited, all;
    double deepest;
    mixbus_stats(&limited, &all, &deepest);
    if (limited)
        printf("mix bus: the limiter turned down %llu of %llu samples (%.2f%%), at most %.1f dB\n",
               (unsigned long long)limited, (unsigned long long)all, all ? 100.0 * (double)limited / (double)all : 0.0,
               deepest);
    if (wav) {
        wav_header(wav, wav_samples);
        fclose(wav);
        wav = NULL;
    }
}

static uint64_t hot_from;              /* --hot-from: count hot blocks from this logical frame */
static uint64_t where_at[16];          /* --where: print the 68000 call chain at these logical frames */
static int nwhere;

static void print_where(uint64_t at) {
    uint32_t calls[24];
    int n = diag_callstack(calls, 24);
    printf("logical %llu: waiting in", (unsigned long long)at);
    for (int i = 0; i < n; i++) {
        uint32_t off;
        const char *fn = diag_function_name(calls[i] - 2, &off);
        printf("%s $%06X %s+$%X", i ? " <-" : "", calls[i], fn, off + 2);
    }
    printf("\n");
}
/* --watch N:PC,PC,...: during the work leading up to logical frame N, print
 * the registers each time one of these instructions is about to run (trace
 * build only; tools/bizhawk/record.lua does the same with PSIV_WATCH) */
static uint32_t watch_pc[64];
static int watch_n;
static uint64_t watch_frame;

#ifdef PSIV_TRACE
static void watch_check(uint32_t pc);
#define HOT 4096
uint32_t m68k_trace_pc;
static uint32_t hot_pc[HOT];
static uint64_t hot_n[HOT], blocks;
static void reset_hot(void) { memset(hot_n, 0, sizeof hot_n); blocks = 0; }
void m68k_trace(uint32_t pc) {
    uint32_t slot = (pc >> 1) % HOT;
    m68k_trace_pc = pc;
    if (hot_pc[slot] != pc) { hot_pc[slot] = pc; hot_n[slot] = 0; }
    hot_n[slot]++;
    blocks++;
    if (watch_n) watch_check(pc);
}
static void report_hot(void) {
    printf("%llu blocks; hottest outside the sound driver ($D0000+):\n", (unsigned long long)blocks);
    for (int k = 0; k < 16; k++) {
        int best = -1;
        for (int i = 0; i < HOT; i++)
            if (hot_n[i] && hot_pc[i] < 0xD0000 && (best < 0 || hot_n[i] > hot_n[best])) best = i;
        if (best < 0) break;
        uint32_t off;
        const char *fn = diag_function_name(hot_pc[best], &off);
        printf("  $%06X  %-10llu %s+$%X\n", hot_pc[best], (unsigned long long)hot_n[best], fn, off);
        hot_n[best] = 0;
    }
}
#endif

/* ------------------------------------------------------------------ reference replay */
static FILE *replay;
static const char *replay_path;
static uint64_t logical, dump_at, dump_until, mismatched_frames;
static uint64_t journal_at;              /* --journal N */

/* --stances FILE: what each party member's standing block in battle is made of (spritemod.h), for
 * tools/sprites/stance_table.py. The first time a member is seen standing whole is kept. */
static struct {
    int seen, tiles, base, attr;
    uint32_t key;
    uint16_t cells[36], pal[16];
    uint8_t pic[48 * 48], bytes[0x30 * 32];
} stances[11];

static void stances_frame(void) {
    for (int k = 0; k < 5; k++) {
        int who = -1, base = 0, tiles = 0, attr = 0;
        uint32_t key = 0;
        if (!spritemod_stance(k, &who, &key, &base, &tiles, &attr, NULL, NULL, NULL)) continue;
        if (who < 0 || who > 10 || stances[who].seen) continue;
        stances[who].seen = 1;
        stances[who].key = key;
        stances[who].base = base;
        stances[who].tiles = tiles;
        stances[who].attr = attr;
        spritemod_stance(k, NULL, NULL, NULL, NULL, NULL, stances[who].cells, stances[who].pic, stances[who].bytes);
        for (int i = 0; i < 16; i++) stances[who].pal[i] = vdp.cram[(attr >> 4 & 3) * 16 + i];
        printf("stance: %d stands: key B%X, %d tiles at %03X, palette line %d\n",
               who, (unsigned)key, tiles, (unsigned)base, attr >> 4 & 3);
    }
}

static void write_stances(void) {
    FILE *f = fopen(stances_out, "w");
    if (!f) { fprintf(stderr, "--stances: cannot write %s\n", stances_out); return; }
    int n = 0;
    fputs("{\n", f);
    for (int who = 0; who < 11; who++) {
        if (!stances[who].seen) continue;
        if (n++) fputs(",\n", f);
        fprintf(f, "  \"%d\": {\"key\": \"%08X\", \"base\": %d, \"tiles\": %d, \"attr\": %d,\n    \"cells\": [",
                who, (unsigned)stances[who].key, stances[who].base, stances[who].tiles, stances[who].attr);
        for (int i = 0; i < 36; i++) fprintf(f, "%s%u", i ? ", " : "", stances[who].cells[i]);
        fputs("],\n    \"pal\": [", f);
        for (int i = 0; i < 16; i++) fprintf(f, "%s%u", i ? ", " : "", stances[who].pal[i]);
        fputs("],\n    \"pic\": \"", f);
        for (int i = 0; i < 48 * 48; i++) fprintf(f, "%X", stances[who].pic[i] & 15);
        fputs("\",\n    \"bytes\": \"", f);
        for (int i = 0; i < stances[who].tiles * 32; i++) fprintf(f, "%02X", stances[who].bytes[i]);
        fputs("\"}", f);
    }
    fputs("\n}\n", f);
    fclose(f);
    printf("wrote %s (%d of the party)\n", stances_out, n);
}

/* the journal as it stands (journal.h), for checking its steps against saves */
static void print_journal(void) {
    int s = journal_story();
    const JournalStep *st = journal_step(s);
    printf("journal: step %d of %d: %s / %s\n", s, journal_steps(), st ? st->arc : "-", st ? st->title : "(no story yet)");
    if (st) printf("journal: next: %s\n", st->next);
    for (int i = 0; i < s; i++)
        if (!journal_reached(i)) printf("journal: not reached: %d %s\n", i, journal_step(i)->title);
    printf("journal: guild %s\n", journal_guild_known() ? "known" : "not known yet");
    for (int j = 0; j < journal_jobs(); j++) {
        JournalJob jb;
        journal_job(j, &jb);
        static const char *const STATE[] = {"unseen", "offered", "taken", "report back", "done"};
        printf("journal: job %d %s: %s%s%s\n", j, jb.name, STATE[jb.state], jb.state == JOB_TAKEN ? ": " : "",
               jb.state == JOB_TAKEN && jb.next ? jb.next : "");
    }
}

static uint64_t rewind_keep_at, rewind_back_at;   /* --rewind-test S:R */
static int rewind_back_done;

/* --rumble-log: each effect with the logical frame it came on */
static void rumble_print(const char *line) {
    printf("logical %llu: rumble: %s\n", (unsigned long long)logical, line);
}

#ifdef PSIV_TRACE
static void watch_check(uint32_t pc) {
    if (logical != watch_frame) return;
    for (int i = 0; i < watch_n; i++) {
        if (watch_pc[i] != pc) continue;
        printf("watch %llu $%06X", (unsigned long long)logical, pc);
        for (int r = 0; r < 8; r++) printf(" d%d=%08X", r, D(r));
        for (int r = 0; r < 7; r++) printf(" a%d=%08X", r, A(r));
        printf(" sp=%08X\n", A(7));
        return;
    }
}
#endif
static int keep_going;

/* memory regions serialized the way BizHawk's domains present them */
static void region_bytes(int r, uint8_t *buf, size_t *len) {
    switch (r) {
    case 0: memcpy(buf, m68k_ram, 0x10000); *len = 0x10000; break;
    case 1: memcpy(buf, vdp.vram, 0x10000); *len = 0x10000; break;
    case 2:
        for (int i = 0; i < 64; i++) { buf[i * 2] = (uint8_t)(vdp.cram[i] >> 8); buf[i * 2 + 1] = (uint8_t)vdp.cram[i]; }
        *len = 128;
        break;
    case 3:
        for (int i = 0; i < 40; i++) { buf[i * 2] = (uint8_t)(vdp.vsram[i] >> 8); buf[i * 2 + 1] = (uint8_t)vdp.vsram[i]; }
        *len = 80;
        break;
    }
}

static void dump_state(const char *prefix) {
    static const char *names[4] = {"ram", "vram", "cram", "vsram"};
    static uint8_t buf[0x10000];
    char path[512];
    for (int r = 0; r < 4; r++) {
        size_t n;
        region_bytes(r, buf, &n);
        snprintf(path, sizeof path, "%s.%s.bin", prefix, names[r]);
        FILE *f = fopen(path, "wb");
        if (f) { fwrite(buf, 1, n, f); fclose(f); }
    }
    snprintf(path, sizeof path, "%s.regs.bin", prefix);       /* VDP registers, for analysis only */
    FILE *rf = fopen(path, "wb");
    if (rf) { fwrite(vdp.reg, 1, sizeof vdp.reg, rf); fwrite(vdp.sat_cache, 1, sizeof vdp.sat_cache, rf); fclose(rf); }
    printf("dumped %s.{ram,vram,cram,vsram,regs}.bin\n", prefix);
}

static const char *dump_to;            /* --dump-to: where --dump-at writes without a trace */

static void dump_prefix(char *out, size_t n, const char *tag) {
    if (dump_to) {
        snprintf(out, n, "%s", dump_to);
    } else if (replay_path) {
        const char *dot = strrchr(replay_path, '.');
        size_t base = dot ? (size_t)(dot - replay_path) : strlen(replay_path);
        snprintf(out, n, "%.*s.%s", (int)base, replay_path, tag);
    } else {
        snprintf(out, n, "build/bizhawk/%s", tag);
    }
}

#define SOUND_LO 0x5000u          /* sound driver RAM, compared as a soft check */
#define SOUND_HI 0x5600u
/* VDP_Status_Reg: VInt's raw copy of the status word. The game only tests its
 * vblank bit; the collision bit depends on how an emulator treats off-screen
 * sprite pixels, so both sides leave the word out of the hash */
#define STATUS_LO 0xEF22u
#define STATUS_HI 0xEF24u
/* the stack's 4 KB block also holds game variables up to Vehicle_Stats
 * ($4700-$47FF); from here up to sp is dead stack. Trace v5 hashes the
 * variables and the live stack ("a+b"); v4 hashed only from sp up */
#define STACK_DEAD_LO 0x4800u
#define TRACE_LINE 16384
static char cur_line[TRACE_LINE];
static int have_cur, cur_lag_delivered, trace_version = 4;
static uint64_t sound_mismatches, first_sound_mismatch, hv_mismatches;

static int read_line(void) {
    do {
        if (!fgets(cur_line, sizeof cur_line, replay)) return 0;
        const char *v = strstr(cur_line, "# psiv reference trace v");
        if (v) trace_version = atoi(v + 24);
    } while (cur_line[0] == '#');
    return 1;
}

/* trace v5: "hv:1A2B,3C4D" (or "hv:-") lists the beam-counter values the game
 * read during the work leading up to that frame; give them to the VDP before
 * that work starts */
static void feed_hv(const char *line) {
    const char *p = strstr(line, "hv:");
    static uint16_t v[1024];
    int n = 0;
    if (!p) { vdp_hv_feed(v, 0); return; }
    for (p += 3; *p && *p != '-' && n < 1024; ) {
        char *end;
        unsigned long x = strtoul(p, &end, 16);
        if (end == p) break;
        v[n++] = (uint16_t)x;
        p = *end == ',' ? end + 1 : end;
    }
    int off = vdp_hv_feed(v, n);
    if (off && hv_mismatches++ < 3)
        printf("logical frame %llu: the port read %d %s beam-counter value%s than the reference\n",
               (unsigned long long)logical, off < 0 ? -off : off, off < 0 ? "more" : "fewer",
               (off == 1 || off == -1) ? "" : "s");
}

/* returns 0 when the trace has ended */
static int replay_step(void) {
    char line[TRACE_LINE], *tok[48];
    int nt = 0;
    if (!have_cur) {
        if (!read_line()) return 0;
        have_cur = 1;
        cur_lag_delivered = 0;
        feed_hv(cur_line);
    }
    memcpy(line, cur_line, sizeof line);
    for (char *t = strtok(line, " |\r\n"); t && nt < 48; t = strtok(NULL, " |\r\n")) tok[nt++] = t;
    if (nt < 39) { fprintf(stderr, "bad trace line at logical frame %llu (need trace v4)\n", (unsigned long long)logical); exit(2); }
    uint64_t n = strtoull(tok[0], NULL, 10);
    int lag = atoi(tok[1]);
    uint32_t sp = (uint32_t)strtoul(tok[3], NULL, 16);
    char **hashes = tok + 4;
    if (n != logical) { fprintf(stderr, "trace out of step: %llu vs %llu\n", (unsigned long long)n, (unsigned long long)logical); exit(2); }

    /* normally this frame's lag VInts already ran right after the previous
     * VInt (scheduled below); only the first line has nowhere earlier to go */
    if (!cur_lag_delivered)
        for (int i = 0; i < lag; i++) frame_lag_vint();
    bus_pad[0] = (uint8_t)atoi(tok[2]);

    /* look ahead: the next frame's lag runs at the start of its main-code work */
    char hashes_copy[34][40], sound_want[17];
    for (int i = 0; i < 34; i++) snprintf(hashes_copy[i], sizeof hashes_copy[i], "%s", hashes[i]);
    strncpy(sound_want, hashes[34], 16);
    sound_want[16] = 0;
    have_cur = read_line();
    if (have_cur) {
        char peek[TRACE_LINE], *t1, *t2;
        memcpy(peek, cur_line, sizeof peek);
        feed_hv(cur_line);
        t1 = strtok(peek, " |\r\n");
        t2 = t1 ? strtok(NULL, " |\r\n") : NULL;
        frame_pending_lag = t2 ? atoi(t2) : 0;
        cur_lag_delivered = 1;
    }

    static uint8_t buf[0x10000];
    static const char *names[4] = {"RAM", "VRAM", "CRAM", "VSRAM"};
    int bad = 0;
    char got[40];
    if ((A(7) & 0xFFFF) != sp) {
        printf("logical frame %llu (port frame %llu): MISMATCH\n  stack pointer  port $%04X  reference $%04X\n",
               (unsigned long long)logical, (unsigned long long)frame_count, A(7) & 0xFFFF, sp);
        bad = 1;
    }
    for (int r = 0; r < 4; r++) {
        size_t len;
        region_bytes(r, buf, &len);
        int blocks = r < 2 ? 16 : 1;
        for (int b = 0; b < blocks; b++) {
            const char *want = hashes_copy[r == 0 ? b : r == 1 ? 16 + b : r == 2 ? 32 : 33];
            size_t bl = blocks == 16 ? 0x1000 : len;
            size_t lo = (size_t)b * bl, hi = lo + bl;
            if (r == 0 && lo == SOUND_LO) lo = SOUND_HI;         /* sound driver: soft check below */
            if (r == 0 && sp > lo && sp < hi && trace_version < 5) lo = sp;   /* v4: live stack only */
            if (r == 0 && sp > lo && sp < hi) {                  /* variables + live stack */
                size_t var_hi = sp < STACK_DEAD_LO ? sp : STACK_DEAD_LO;
                char vars[17], live[17];
                sha256_hex16(buf + lo, var_hi - lo, vars);
                sha256_hex16(buf + sp, hi - sp, live);
                snprintf(got, sizeof got, "%s+%s", vars, live);
            } else if (r == 0 && lo <= STATUS_LO && hi >= STATUS_HI) {  /* skip VDP_Status_Reg */
                char a[17], b[17];
                sha256_hex16(buf + lo, STATUS_LO - lo, a);
                sha256_hex16(buf + STATUS_HI, hi - STATUS_HI, b);
                snprintf(got, sizeof got, "%s+%s", a, b);
            } else {
                sha256_hex16(buf + lo, hi - lo, got);
            }
            if (strcmp(got, want)) {
                int quiet = keep_going && mismatched_frames >= 3;
                if (!bad && !quiet) printf("logical frame %llu (port frame %llu): MISMATCH\n",
                                           (unsigned long long)logical, (unsigned long long)frame_count);
                if (!quiet) {
                    printf("  %s", names[r]);
                    if (blocks == 16) printf(" $%04X-$%04X", b * 0x1000, b * 0x1000 + 0xFFF);
                    printf("  port %s  reference %s\n", got, want);
                }
                bad = 1;
            }
        }
    }
    sha256_hex16(m68k_ram + SOUND_LO, SOUND_HI - SOUND_LO, got);
    if (strcmp(got, sound_want)) {
        if (!sound_mismatches) first_sound_mismatch = logical;
        sound_mismatches++;
    }
    if (bad && keep_going) {
        mismatched_frames++;
        return 1;
    }
    if (bad) {
        char prefix[512], tag[64];
        snprintf(tag, sizeof tag, "port%llu", (unsigned long long)logical);
        dump_prefix(prefix, sizeof prefix, tag);
        dump_state(prefix);
        printf("re-record with PSIV_DUMP_AT = %llu for the reference side\n", (unsigned long long)logical);
        exit(1);
    }
    return 1;
}

/* --layers F:PREFIX: frame F's layers as separate PNGs (magenta = transparent;
 * dark grey = outside the window), a map of which layer each pixel shows, and
 * the sprite table as text. F is a logical frame with --movie or --replay. */
typedef struct { uint64_t frame; const char *prefix; } LayerDump;
static LayerDump layer_dumps[16];
static int nlayer_dumps;

/* --ramlog ADDR[.b|.w|.l],...: print these RAM values (hex, $FFxxxx) on each
 * logical frame where one of them changes */
static const char *arena_pic_out_path = "arena.bin";   /* --arena-scan's file */
static uint32_t ramlog_addr[32], ramlog_last[32];
static char ramlog_size[32];
static int ramlog_n, ramlog_primed;

static uint32_t ramlog_read(int i) {
    uint32_t a = ramlog_addr[i] & 0xFFFF;
    const uint8_t *r = m68k_ram;
    switch (ramlog_size[i]) {
    case 'b': return r[a];
    case 'l': return (uint32_t)r[a] << 24 | r[a + 1] << 16 | r[a + 2] << 8 | r[a + 3];
    default:  return (uint32_t)(r[a] << 8 | r[a + 1]);
    }
}

static void ramlog_frame(uint64_t when) {
    int changed = !ramlog_primed;
    uint32_t v[32];
    for (int i = 0; i < ramlog_n; i++) {
        v[i] = ramlog_read(i);
        if (v[i] != ramlog_last[i]) changed = 1;
    }
    ramlog_primed = 1;
    if (!changed) return;
    printf("ram %llu:", (unsigned long long)when);
    for (int i = 0; i < ramlog_n; i++) {
        int w = ramlog_size[i] == 'b' ? 2 : ramlog_size[i] == 'l' ? 8 : 4;
        printf(" %04X=%0*X%s", ramlog_addr[i] & 0xFFFF, w, v[i], v[i] != ramlog_last[i] ? "*" : "");
        ramlog_last[i] = v[i];
    }
    printf("\n");
}

static void dump_layers(const char *prefix, uint64_t when, int w, int h) {
    static uint32_t img[VDP_MAX_W * VDP_MAX_H];
    static const char *names[5] = {"b", "a", "w", "s", "top"};
    char path[600];
    for (int layer = 0; layer < 5; layer++) {
        for (int y = 0; y < h; y++) {
            const VdpLine *l = &frame_lines[y];
            for (int x = 0; x < w; x++) {
                uint8_t b = l->plane_b[x], a = l->win_in[x] ? l->window[x] : l->plane_a[x], s = l->sprite[x];
                uint32_t c;
                switch (layer) {
                case 0: c = vdp_color((b ? b : l->backdrop) & 0x3F); break;
                case 1: c = l->plane_a[x] ? vdp_color(l->plane_a[x] & 0x3F) : 0xFFFF00FFu; break;
                case 2: c = !l->win_in[x] ? 0xFF202020u : l->window[x] ? vdp_color(l->window[x] & 0x3F) : 0xFFFF00FFu; break;
                case 3: c = s ? vdp_color(s & 0x3F) : 0xFFFF00FFu; break;
                default: {
                    /* which layer shows: blue B, green A, yellow window, red sprite; bright = high priority */
                    c = 0xFF000000u;
                    int win = l->win_in[x];
                    if (b && !(b & 0x80)) c = 0xFF000080u;
                    if (a && !(a & 0x80)) c = win ? 0xFF808000u : 0xFF008000u;
                    if (s && !(s & 0x80)) c = 0xFF800000u;
                    if (b & 0x80) c = 0xFF4040FFu;
                    if (a & 0x80) c = win ? 0xFFFFFF40u : 0xFF40FF40u;
                    if (s & 0x80) c = 0xFFFF4040u;
                }
                }
                img[y * VDP_MAX_W + x] = c;
            }
        }
        snprintf(path, sizeof path, "%s.%s.png", prefix, names[layer]);
        save_png(path, img, w, h);
    }
    snprintf(path, sizeof path, "%s.c.png", prefix);
    save_png(path, frame_pixels, w, h);
    /* plane A's tiles per screen cell (sampled mid-cell): tile number, * = high priority */
    snprintf(path, sizeof path, "%s.plane_a.txt", prefix);
    FILE *t = fopen(path, "w");
    if (!t) return;
    for (int cy = 0; cy < h / 8; cy++) {
        for (int cx = 0; cx < w / 8; cx++) {
            uint16_t e = frame_lines[cy * 8 + 4].plane_a_tile[cx * 8 + 4];
            if (e & 0x7FF) fprintf(t, "%03X%c", e & 0x7FF, e & 0x8000 ? '*' : ' ');
            else fprintf(t, "  . ");
        }
        fprintf(t, "\n");
    }
    fclose(t);
    /* the sprite table, in link order, with the pixels each one put on screen */
    snprintf(path, sizeof path, "%s.sprites.txt", prefix);
    t = fopen(path, "w");
    if (!t) return;
    int h40 = w == 320;
    uint32_t base = (uint32_t)(vdp.reg[5] & (h40 ? 0x7E : 0x7F)) << 9;
    fprintf(t, "# idx  x    y   size  tile  pal pri hf vf  pixels   (sprite table at VRAM $%04X)\n", base);
    int link = 0, count = 0;
    do {
        const uint8_t *s = &vdp.vram[(base + (uint32_t)link * 8) & 0xFFFF];
        const uint8_t *c = &vdp.sat_cache[((uint32_t)link * 8) & (h40 ? 0x3FF : 0x1FF)];
        int sy = ((c[0] << 8 | c[1]) & 0x3FF) - 128, sx = vdp_sprite_x((unsigned)(s[6] << 8 | s[7]));
        int vs = (c[2] & 3) + 1, hs = (c[2] >> 2 & 3) + 1;
        uint16_t attr = (uint16_t)(s[4] << 8 | s[5]);
        long px = 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (frame_lines[y].sprite[x] && frame_lines[y].sprite_no[x] == link) px++;
        fprintf(t, "%4d %4d %4d  %dx%d  $%03X  %d   %d   %d  %d  %6ld\n", link, sx, sy, hs, vs,
                attr & 0x7FF, attr >> 13 & 3, attr >> 15, attr >> 11 & 1, attr >> 12 & 1, px);
        link = c[3] & 0x7F;
    } while (link && ++count < 80);
    fprintf(t, "# planes: A at $%04X, B at $%04X, window at $%04X; size %dx%d cells; "
               "scroll mode H%d V%d; window reg17 %02X reg18 %02X\n",
            (vdp.reg[2] & 0x38) << 10, (vdp.reg[4] & 7) << 13, (vdp.reg[3] & 0x3C) << 10,
            (vdp.reg[16] & 3) == 1 ? 64 : (vdp.reg[16] & 3) == 3 ? 128 : 32,
            (vdp.reg[16] >> 4 & 3) == 1 ? 64 : (vdp.reg[16] >> 4 & 3) == 3 ? 128 : 32,
            vdp.reg[11] & 3, vdp.reg[11] >> 2 & 1, vdp.reg[17], vdp.reg[18]);
    fclose(t);
    printf("layers of %llu: %s.{b,a,w,s,top,c}.png, %s.{plane_a,sprites}.txt\n",
           (unsigned long long)when, prefix, prefix);
}

/* ------------------------------------------------------------------ the launcher's scene (--preview-scene walk) */
static void clip_done(int ok, const char *why) {
    if (!ok) {
        fprintf(stderr, "--clip: %s\n", why);
        exit(1);
    }
    int n = clip_rec_frames();
    if (!clip_rec_save(clip_path)) {
        fprintf(stderr, "--clip: could not write %s\n", clip_path);
        exit(1);
    }
    printf("clip: %s, %d frames (%s)\n", clip_path, n, why);
    report();
    exit(0);
}

/* --map-pic: the map of the world the party walks, centred on the middle of the view as it is now (the walk's first
 * picture), going on round its edges: lvl 0 a map pixel a pixel, lvl 2 a quarter (worldmap_render). One picture. */
static void map_picture(void) {
    if (!worldmap_ready()) clip_done(0, "the map isn't whole yet");
    unsigned bg = m68k_ram[0xEC24];
    int camx = m68k_ram[bg ? 0xEF9C : 0xEF94] << 8 | m68k_ram[(bg ? 0xEF9C : 0xEF94) + 1];
    int camy = m68k_ram[bg ? 0xEF98 : 0xEF90] << 8 | m68k_ram[(bg ? 0xEF98 : 0xEF90) + 1];
    /* the view's middle (the camera: its 320 x 224's top left; the picture sits 2 pixels higher than it says -- measured,
     * the walk's first picture against this one: its land the same, pixel for pixel) */
    int cx = camx + 160, cy = camy + 110;
    int w = map_pic_w, h = map_pic_h, W, H;
    worldmap_size(&W, &H);
    if (map_pic_whole) { w = W >> map_pic; h = H >> map_pic; }
    if (w < 1 || h < 1) clip_done(0, "no map");
    uint32_t *buf = malloc((size_t)w * (size_t)h * 4);
    if (!buf || !clip_rec_begin(w, h, 1)) clip_done(0, "out of memory");
    int ox = map_pic_whole ? 0 : map_pic ? (cx >> map_pic) - w / 2 : cx - w / 2;
    int oy = map_pic_whole ? 0 : map_pic ? (cy >> map_pic) - h / 2 : cy - h / 2;
    worldmap_render(buf, w, w, h, ox, oy, map_pic, 1, map_pic_whole ? 0 : 3);
    clip_rec_frame(buf, w);
    free(buf);
    printf("map: %s %dx%d, view middle %d,%d (camera %d,%d), level %d\n", worldmap_name(), W, H, cx, cy, camx, camy, map_pic);
    clip_done(1, "the map");
}

/* --preview-scene town: the map the party is on, whole: its two planes' layouts, its chunk table and its tiles as the
 * game holds them (worldmap.c has more on these), mixed as the VDP mixes them; nobody in its streets. One picture. */
static void town_picture(void) {
    const uint8_t *r = m68k_ram;
    int w = r[0xEC64] + 1, h = r[0xEC65] + 1, wb = r[0xEC66] + 1, hb = r[0xEC67] + 1, W = w * 32, H = h * 32;
    int alt = r[0xEC4F] != 0;                              /* BG_Alternate_Color_Flag */
    if (w > 128 || h > 128 || w * h > 0x1000 || wb * hb > 0x1000) clip_done(0, "no map");
    uint32_t *buf = malloc((size_t)W * (size_t)H * 4), pal[64], back = vdp_color(vdp.reg[7] & 63);
    if (!buf || !clip_rec_begin(W, H, 1)) clip_done(0, "out of memory");
    for (int i = 0; i < 64; i++) pal[i] = vdp_color(i);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t px[2] = {0, 0};                        /* plane A's and plane B's: a colour, $80 with priority */
            for (int k = 0; k < 2; k++) {
                int lw = k ? wb : w, lh = k ? hb : h, cx = x / 32, cy = y / 32;
                if (cx >= lw || cy >= lh) continue;
                unsigned c = r[(k ? 0xB000 : 0xA000) + cy * lw + cx], at = 0x6000 + c * 32 + (unsigned)((y / 8 & 3) * 8 + (x / 8 & 3) * 2);
                unsigned word = (unsigned)(r[at] << 8 | r[at + 1]) & (k && alt ? 0x1FFF : 0xBFFF);
                int tx = word & 0x800 ? 7 - (x & 7) : x & 7, ty = word & 0x1000 ? 7 - (y & 7) : y & 7;
                unsigned nib = vdp.vram[(word & 0x7FF) * 32 + (unsigned)(ty * 4 + (tx >> 1))] >> (tx & 1 ? 0 : 4) & 15;
                if (nib) px[k] = (uint8_t)((word >> 13 & 3) << 4 | nib | (word & 0x8000 ? 0x80 : 0));
            }
            uint8_t p = px[0] & 0x80 ? px[0] : px[1] & 0x80 ? px[1] : px[0] ? px[0] : px[1];
            buf[(size_t)y * (size_t)W + (size_t)x] = p ? pal[p & 63] : back;
        }
    clip_rec_frame(buf, W);
    free(buf);
    printf("map: $%02X, %dx%d\n", r[0xEC29], W, H);
    clip_done(1, "the town");
}

/* ---- testing the macros (macros.h) */
static void print_turns(const MacroParty *p, const uint8_t *t) {
    for (int i = 0; i < 5 && t[4 * i + 1]; i++) {
        const uint8_t *e = t + 4 * i;
        const char *what = e[1] == 1 ? "Attack" : e[1] == 5 ? "Defend" : e[1] == 2 ? ui_tech_name(e[2]) : e[1] == 3 ? ui_skill_name(e[2])
                         : ui_item_name(e[2]);
        printf("%s%s %s", i ? ", " : "", UI_CHAR_NAMES[e[0]], what);
    }
    printf("   (%d now, %d at the most)\n", macros_rounds(p, t, 0), macros_rounds(p, t, 1));
}
static void print_macros(const char *head) {
    MacroParty p;
    uint8_t set[MACROS_SIZE], plans[MACROS_N];
    macros_party_now(&p);
    macros_now(set, plans);
    printf("%s\n", head);
    for (int s = 0; s < MACROS_N; s++) {
        const uint8_t *t = set + s * MACRO_LEN;
        int broken = 0, turns = 0;                  /* one that is set holds the whole party, once each, from the top down */
        for (int i = 0; i < 5; i++) {
            int here = 0;
            if (!t[4 * i + 1]) continue;
            for (int k = 0; k < p.n; k++) here |= p.m[k].id == t[4 * i];
            for (int j = 0; j < i; j++) if (!t[4 * j + 1] || t[4 * j] == t[4 * i]) broken = 1;
            broken |= !here;
            turns++;
        }
        if (turns && turns != p.n) broken = 1;
        printf("  %c [%s] ", 'A' + s, macros_name(plans[s]));
        if (!turns) { printf("empty\n"); continue; }
        if (broken) printf("BROKEN! ");
        print_turns(&p, t);
    }
}
/* a round's order as the game has just set it (Battle_OrderTurns): each fighter's number (6 and up: an enemy), their
 * roll and, in brackets, their speed; "macro": the one chosen */
static void print_order(uint64_t logical) {
    static uint8_t was[36];
    const uint8_t *o = &m68k_ram[0xEFB0];
    if (m68k_ram[0xEF01] != 0x14 || !memcmp(was, o, 36)) return;
    memcpy(was, o, 36);
    if (!o[1]) return;
    printf("order %llu:", (unsigned long long)logical);
    for (int i = 0; i < 9 && o[4 * i + 1]; i++) {
        const uint8_t *f = &m68k_ram[0x4400 + 0x40 * (o[4 * i + 1] - 1)];
        unsigned at = f[6] << 8 | f[7];
        int id = at >= 0xF500 && at < 0xF500 + 11 * 0x80 ? (int)(at - 0xF500) / 0x80 : -1;
        printf(" %s%d=%d(%d)", id >= 0 ? UI_CHAR_NAMES[id] : "e", o[4 * i + 1], o[4 * i + 2] << 8 | o[4 * i + 3], m68k_ram[(at + 0x20) & 0xFFFF]);
    }
    printf("; macro %d\n", m68k_ram[0x41A1] == 1 ? m68k_ram[0x41D7] + 1 : 0);
}
static void macros_step(uint64_t logical) {
    char head[80];
    if (macros_put_at) print_order(logical);
    if (macros_at && logical == macros_at) {
        MacroParty p;
        uint8_t plans[MP_END], set[MACROS_SIZE], from[MACROS_N], t[MACRO_LEN];
        macros_party_now(&p);
        printf("party:");
        for (int k = 0; k < p.n; k++) {
            const uint8_t *c = p.m[k].c;
            printf(" %s L%d (str %d men %d agi %d atk %d TP %d)", UI_CHAR_NAMES[p.m[k].id], c[9], c[0x19], c[0x1C], c[0x1F],
                   c[0x24] << 8 | c[0x25], c[0x14] << 8 | c[0x15]);
        }
        printf("\n");
        int n = macros_list(&p, plans, MP_END);
        for (int i = 0; i < n; i++) {
            macros_make(&p, plans[i], t);
            printf("  %-18s ", macros_name(plans[i]));
            if (plans[i] >= MP_COMBO) printf("%2d%% ", macros_often(&p, plans[i]));
            print_turns(&p, t);
        }
        n = macros_fill(&p, set, from);
        printf("the set:");
        for (int i = 0; i < n; i++) printf(" %c %s%s", 'A' + i, macros_name(from[i]), i + 1 < n ? "," : "\n");
        print_macros("the game's:");
    }
    if (macros_fill_at && logical == macros_fill_at) {
        MacroParty p;
        uint8_t set[MACROS_SIZE], from[MACROS_N];
        macros_party_now(&p);
        macros_fill(&p, set, from);
        macros_write(set, macros_fill_own ? NULL : from);
        print_macros("filled:");
    }
    if (macros_put_at && logical == macros_put_at) {
        MacroParty p;
        uint8_t t[MACRO_LEN], r[MACRO_LEN] = {0};
        macros_party_now(&p);
        if (macros_make(&p, macros_put_plan, t)) {
            int in = macros_in_combo(&p, macros_put_plan), n = 0;
            for (int pass = 0; pass < 2; pass++)
                for (int i = 0; i < p.n; i++) {
                    const uint8_t *e = t + 4 * (strchr(macros_put_how, 'r') ? p.n - 1 - i : i);
                    if ((strchr(macros_put_how, 'f') ? !(in >> e[0] & 1) : 0) != pass) continue;
                    memcpy(r + 4 * n, e, 4);
                    if (strchr(macros_put_how, 'd') && !(in >> e[0] & 1)) { r[4 * n + 1] = 5; r[4 * n + 2] = 0; }
                    n++;
                }
            macros_put(7, r, 0);
            printf("H: %s %s, %d%% on paper: ", macros_name(macros_put_plan), macros_put_how, macros_often(&p, macros_put_plan));
            print_turns(&p, r);
        } else printf("H: %s: not with this party\n", macros_name(macros_put_plan));
    }
    for (int i = 0; i < nmacro_party; i++) {        /* as the game does it (loc_63B3A, Event_AddMacro), a member at a time */
        if (macro_party[i].at != logical) continue;
        int want[5], n = 0;
        for (const char *s = macro_party[i].ids; *s && n < 5; ) { want[n++] = atoi(s); while (*s && *s != ',') s++; if (*s) s++; }
        uint8_t *slots = &m68k_ram[0xF40A], *data = &m68k_ram[0xF444];
        for (int k = 0; k < 5; k++) {               /* those who leave */
            int stays = slots[k] == 0xFF;
            for (int j = 0; j < n; j++) stays |= slots[k] == want[j];
            if (stays) continue;
            for (int s = 0; s < 8; s++) {
                uint8_t *m = data + s * 20;
                for (int t = 0; m[1] && t < 5; t++)
                    if (m[4 * t] == slots[k] && m[4 * t + 1]) { memmove(m + 4 * t, m + 4 * t + 4, (size_t)(16 - 4 * t)); memset(m + 16, 0, 4); break; }
            }
        }
        for (int j = 0; j < n; j++) {               /* those who join */
            int here = 0;
            for (int k = 0; k < 5; k++) here |= slots[k] == want[j];
            if (here) continue;
            for (int s = 0; s < 8; s++) {
                uint8_t *m = data + s * 20;
                for (int t = 0; m[1] && t < 5; t++)
                    if (!m[4 * t + 1]) { m[4 * t] = (uint8_t)want[j]; m[4 * t + 1] = 1; m[4 * t + 2] = m[4 * t + 3] = 0; break; }
            }
        }
        for (int k = 0; k < 5; k++) slots[k] = k < n ? (uint8_t)want[k] : 0xFF;
        snprintf(head, sizeof head, "%llu: the party is now %s", (unsigned long long)logical, macro_party[i].ids);
        printf("%s\n", head);
    }
    if (macros_frame()) {
        snprintf(head, sizeof head, "%llu: the macros kept up:", (unsigned long long)logical);
        print_macros(head);
    }
    unsigned came = macros_found_news();
    for (int c = 0; c < MACROS_COMBOS; c++)
        if (came >> c & 1) printf("%llu: %s found, %d of %d\n", (unsigned long long)logical, macros_name(MP_COMBO + c), macros_found_count(), MACROS_COMBOS);
}

void platform_frame(const uint32_t *pixels, int width, int height) {
    uint64_t f = frame_count;
    if (frame_vint_will_fire()) {
        logical++;
#ifdef PSIV_TRACE
        if (hot_from && logical == hot_from) reset_hot();
#endif
        for (int i = 0; i < nwhere; i++)
            if (where_at[i] == logical) print_where(logical);
        if (ramlog_n) ramlog_frame(logical);
        {
            static int arena_was = ARENA_OFF;
            int as = arena_state();
            if (as != arena_was) {
                static const char *const AS[] = {"off", "loading", "fighting", "won", "lost", "capturing", "captured"};
                printf("arena %llu: %s\n", (unsigned long long)logical, AS[as]);
                arena_was = as;
                if (as == ARENA_CAPTURED) {
                    uint8_t *pk;
                    size_t pn;
                    if (arenapic_capture_pack(&pk, &pn)) {
                        FILE *pf = fopen(arena_pic_out_path, "wb");
                        if (pf) { fwrite(pk, 1, pn, pf); fclose(pf); }
                        printf("arena picture: %s, %u bytes\n", arena_pic_out_path, (unsigned)pn);
                        free(pk);
                    }
                    report();
                    exit(0);
                }
                if (as == ARENA_WON || as == ARENA_LOST) {
                    report();
                    exit(as == ARENA_WON ? 0 : 3);
                }
            }
        }
        if (stances_out) stances_frame();
        if (film_out) film_frame(logical);
        if (journal_at && logical == journal_at) print_journal();
        macros_step(logical);
        if ((autosave_at && logical == autosave_at) || autosave_file) {
            static uint8_t made[AUTOSAVE_SIZE];
            int forced = autosave_at && logical == autosave_at;
            int ok = forced ? autosave_compose(made) : autosave_frame(made);
            const char *to = forced ? autosave_path : autosave_file;
            if (ok) {
                FILE *af = fopen(to, "wb");
                if (af) { fwrite(made, 1, sizeof made, af); fclose(af); macros_saved(12); }
                printf("auto save at logical %llu: %s\n", (unsigned long long)logical, to);
            } else if (forced) {
                printf("auto save at logical %llu: the game cannot be saved at this moment\n", (unsigned long long)logical);
            }
        }
        if (dump_at && logical >= dump_at && logical <= (dump_until ? dump_until : dump_at)) {
            char prefix[512];
            dump_prefix(prefix, sizeof prefix, "port");
            if (dump_until) {                       /* a range: one set per frame */
                size_t n = strlen(prefix);
                snprintf(prefix + n, sizeof prefix - n, ".%06llu", (unsigned long long)logical);
            }
            dump_state(prefix);
        }
        if (replay && !replay_step()) {
            if (sound_mismatches)
                printf("sound driver RAM differed on %llu logical frames (first: %llu); "
                       "lag timing; the driver itself is checked by tools/soundcheck.py --bizhawk\n",
                       (unsigned long long)sound_mismatches, (unsigned long long)first_sound_mismatch);
            if (hv_mismatches)
                printf("beam-counter reads differed in number on %llu frames\n",
                       (unsigned long long)hv_mismatches);
            if (mismatched_frames)
                printf("trace ended: %llu of %llu logical frames differ\n",
                       (unsigned long long)mismatched_frames, (unsigned long long)(logical - 1));
            else
                printf("trace ended: all %llu logical frames match\n", (unsigned long long)(logical - 1));
            report();
            exit(0);
        }
    }
    uint16_t mode = (uint16_t)(m68k_ram[GAME_MODE] << 8 | m68k_ram[GAME_MODE + 1]);
    if (mode != last_mode) {
        printf("frame %llu: game mode %u\n", (unsigned long long)f, mode / 4);
        last_mode = mode;
    }
    /* with a movie or a replay, screenshots and input are by logical frame */
    int bylogical = movie || replay || testbot_on();
    uint64_t when = bylogical ? logical : f;
    int fresh = (!movie && !testbot_on()) || frame_vint_will_fire();   /* a logical frame only counts once */
    /* battle depth and modern text: shots show what the player sees */
    int hs = depth_scale ? depth_scale : fp_scale ? fp_scale : water_scale ? water_scale : text_scale;
    if (fresh) {
        int pm = panels_on && frame_wide_margin > 0 && width == 320 && panels_field() ? frame_wide_margin : 0;
        int hires = 0;
        out_w = width + 2 * pm;
        if (pm) {                                          /* side panels around the 320 view */
            uint32_t *mid = depth_buf + (size_t)pm * (size_t)hs;
            hdtext_upscale(pixels, VDP_MAX_W, width, height, mid, out_w * hs, hs);
            if (water_scale && fieldfx_prepare(frame_lines, width, height))
                fieldfx_draw(pixels, VDP_MAX_W, width, height, mid, out_w * hs, hs);
            if (spritemod_fine()) spritemod_draw(frame_lines, width, height, mid, out_w * hs, hs);
            if (hdtext_showing() && hdtext_has_text(frame_lines, width, height))
                hdtext_draw(frame_lines, width, height, mid, out_w * hs, hs);
            panels_draw(depth_buf, out_w * hs, hs, pm, width, height);
            hires = 1;
        } else {
            hires = fpview_compose(frame_lines, pixels, width, height, depth_buf, width * hs, hs)
                    || (depth_scale ? depth_compose(frame_lines, width, height, depth_buf, width * hs, hs) : 0);
            if (!hires && water_scale && fieldfx_prepare(frame_lines, width, height)) {   /* living water */
                hdtext_upscale(pixels, VDP_MAX_W, width, height, depth_buf, width * hs, hs);
                fieldfx_draw(pixels, VDP_MAX_W, width, height, depth_buf, width * hs, hs);
                hires = 1;
            }
            if (spritemod_fine()) {                        /* a mod's finer pictures, over the game's */
                if (!hires) hdtext_upscale(pixels, VDP_MAX_W, width, height, depth_buf, width * hs, hs);
                spritemod_draw(frame_lines, width, height, depth_buf, width * hs, hs);
                hires = 1;
            }
            if (hdtext_showing() && hdtext_has_text(frame_lines, width, height)) {
                if (!hires) hdtext_upscale(pixels, VDP_MAX_W, width, height, depth_buf, width * hs, hs);
                hdtext_draw(frame_lines, width, height, depth_buf, width * hs, hs);
                hires = 1;
            }
            if (battleui_active()) {                       /* modern battle menus */
                if (!hires) hdtext_upscale(pixels, VDP_MAX_W, width, height, depth_buf, width * hs, hs);
                battleui_draw(depth_buf, width * hs, hs, width, height);
                hires = 1;
            }
        }
        if (fieldmenu_active()) {                          /* the field menu, redrawn: over the whole picture */
            if (!hires) hdtext_upscale(pixels, VDP_MAX_W, width, height, depth_buf, out_w * hs, hs);
            fieldmenu_draw(depth_buf, out_w * hs, hs, out_w, height);
            hires = 1;
        }
        depth_active = hires;
    }
    int sw = depth_active ? out_w * hs : width, sh = depth_active ? height * hs : height;
    for (int i = 0; i < nshot && fresh; i++)
        if (shots[i].frame == when) {
            if (depth_active) save_png_stride(shots[i].path, depth_buf, sw, sh, sw);
            else save_png(shots[i].path, pixels, width, height);
            printf("%s %llu: saved %s (%dx%d)\n", bylogical ? "logical" : "frame",
                   (unsigned long long)when, shots[i].path, sw, sh);
        }
    for (int i = 0; i < nlayer_dumps; i++) {
        if (layer_dumps[i].frame == when && frame_vint_will_fire())
            dump_layers(layer_dumps[i].prefix, when, width, height);
    }
    if (bylogical && shot_every && fresh && logical % shot_every == 0
        && logical >= shot_from && (!shot_to || logical <= shot_to)) {
        char p[512];
        snprintf(p, sizeof p, "%s/%06llu.png", shot_dir, (unsigned long long)logical);
        if (depth_active) save_png_stride(p, depth_buf, sw, sh, sw);
        else save_png(p, pixels, width, height);
        if (water_scale && getenv("PSIV_SHOT_LOG")) printf("water: logical %llu, %d px, %d trees\n", (unsigned long long)logical, fieldfx_pixels(), fieldfx_tree_count());
        if (getenv("PSIV_SHOT_LOG"))                       /* where each shot falls in the frames and the sound */
            printf("shot: logical %llu frame %llu sample %u\n", (unsigned long long)logical, (unsigned long long)f,
                   (unsigned)wav_samples);
    }
    if (walk_scene && fresh) worldmap_frame();
    if (clip_path && bylogical && fresh && town_scene) {
        if (logical >= clip_from) town_picture();
    } else if (clip_path && bylogical && fresh && map_pic >= 0) {   /* (once the map is whole; a planet's can take a while) */
        if (logical >= clip_from && (worldmap_ready() || logical >= clip_from + 2400)) map_picture();
    } else if (clip_path && bylogical && fresh && logical >= clip_from && logical <= clip_to
        && (logical - clip_from) % clip_step == 0) {     /* --clip: a settings preview */
        int cw = sw, ch = clip_h && clip_h < sh ? clip_h : sh;
        if (clip_rec_frames() == 0 && !clip_rec_begin(cw, ch, (int)(60 / clip_step))) {
            fprintf(stderr, "--clip: out of memory\n");
            exit(1);
        }
        if (depth_active) clip_rec_frame(depth_buf, sw);
        else clip_rec_frame(pixels, VDP_MAX_W);
        if (logical + clip_step > clip_to) {
            int n = clip_rec_frames();
            if (!clip_rec_save(clip_path)) {
                fprintf(stderr, "--clip: could not write %s\n", clip_path);
                exit(1);
            }
            printf("clip: %s, %d frames of %dx%d\n", clip_path, n, cw, ch);
            report();
            exit(0);
        }
    }
    if (wm_on && fresh) {                                  /* --worldmap: kept as the game runs */
        clock_t t0 = clock();
        worldmap_frame();
        double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
        if (ms > wm_worst) wm_worst = ms;
        if (wm_go_at && logical == wm_go_at)
            printf("logical %llu: worldmap go %d,%d: %s\n", (unsigned long long)logical, wm_go_x, wm_go_y,
                   worldmap_go(wm_go_x, wm_go_y) ? "walking" : "no way");
        int was = worldmap_going(&(int){0}, &(int){0});
        worldmap_journey(0);
        if (wm_go_at && logical > wm_go_at && (logical % 120 == 0 || (was && !worldmap_going(&(int){0}, &(int){0})))) {
            int x = 0, y = 0, n = 0, a, b;
            worldmap_party(&x, &y);
            while (worldmap_route(n, &a, &b)) n++;
            printf("logical %llu: party at %d,%d (cell %d,%d); %s, %d cells to go\n", (unsigned long long)logical, x, y,
                   x >> 4, y >> 4, worldmap_going(&a, &b) ? "walking" : "not walking", n);
        }
        if (wm_at && logical == wm_at) {
            int W, H, x = 0, y = 0;
            worldmap_size(&W, &H);
            worldmap_party(&x, &y);
            printf("worldmap: %s, %dx%d, ready %d shown %d, party at %d,%d; the slowest frame %.2f ms\n", worldmap_name(), W, H,
                   worldmap_ready(), worldmap_shown(), x, y, wm_worst);
            WorldmapPlace pl[64];
            int np = worldmap_places(pl, 64);
            if (getenv("PSIV_WORLDMAP_CODES"))             /* the collision codes round each place */
                for (int i = 0; i < np; i++) {
                    printf("  %s (cell %d,%d):", pl[i].name, pl[i].x >> 4, pl[i].y >> 4);
                    for (int j = -4; j <= 4; j++) {
                        printf(" |");
                        for (int k = -4; k <= 4; k++) printf("%X", worldmap_cell_code((pl[i].x >> 4) + k, (pl[i].y >> 4) + j) & 15);
                    }
                    puts("");
                }
            for (int i = 0; i < np; i++) printf("  %s at %d,%d\n", pl[i].name, pl[i].x, pl[i].y);
            char p[512];
            int ww = W / 4 > 0 ? W / 4 : 1, hh = H / 4 > 0 ? H / 4 : 1;
            uint32_t *buf = malloc((size_t)(ww > 640 ? ww : 640) * (size_t)(hh > 360 ? hh : 360) * 4);
            t0 = clock();
            worldmap_render(buf, ww, ww, hh, 0, 0, 2, 1, 0);
            printf("  the whole world drawn in %.2f ms\n", (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC);
            snprintf(p, sizeof p, "%s-world.png", wm_prefix);
            save_png_stride(p, buf, ww, hh, ww);
            worldmap_render(buf, 640, 640, 360, x / 2 - 320, y / 2 - 180, 1, 1, 3);
            snprintf(p, sizeof p, "%s-near.png", wm_prefix);
            save_png_stride(p, buf, 640, 360, 640);
            t0 = clock();
            worldmap_render(buf, 640, 640, 360, x - 320, y - 180, 0, 1, 3);
            printf("  640x360 at full size drawn in %.2f ms\n", (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC);
            snprintf(p, sizeof p, "%s-full.png", wm_prefix);
            save_png_stride(p, buf, 640, 360, 640);
            worldmap_render(buf, 640, 640, 360, x - 106, y - 60, 0, 3, 3);
            snprintf(p, sizeof p, "%s-x3.png", wm_prefix);
            save_png_stride(p, buf, 640, 360, 640);
            free(buf);
        }
    }
    if ((movie || testbot_on()) && fresh) {
        uint8_t keys = 0;
        for (int i = 0; i < nmovie; i++)
            if (logical >= movie[i].frame && logical < movie[i].frame + movie[i].len) keys |= movie[i].keys;
        if (testbot_on()) {
            keys |= testbot_keys(logical);
            if (testbot_done()) {
                report();
                exit(0);
            }
        }
        if (trace_pad && (keys || bus_pad[0]))
            printf("logical %llu: pad %02X -> %02X; game Joypad_Held %02X Pressed %02X\n",
                   (unsigned long long)logical, bus_pad[0], keys, m68k_ram[0xEF02], m68k_ram[0xEF03]);
        for (int i = 0; i < nclick; i++)                   /* click to walk (walkto.h) */
            if (clicks[i].frame == logical) {
                int cx = -1, cy = -1, slot = -1, ok;
                if (fieldmenu_active() && clicks[i].wheel) { fieldmenu_wheel(clicks[i].wheel > 0); ok = 3; }
                else if (fieldmenu_active()) ok = fieldmenu_click((float)clicks[i].x, (float)clicks[i].y, clicks[i].right) ? 3 : 0;
                else if (battleui_active()) ok = battleui_click((float)clicks[i].x, (float)clicks[i].y, clicks[i].right) ? 3 : 0;
                else if (clicks[i].right) { ok = walkto_click_button(1) ? 2 : 0; walkto_cancel(); }
                else if (walkto_click_button(0)) ok = 2;   /* text up: C */
                else if (fpview_active() && fpview_pick((float)clicks[i].x, (float)clicks[i].y, width, height, &cx, &cy, &slot))
                    ok = walkto_go(cx, cy, slot);
                else ok = walkto_click_screen(clicks[i].x + vdp_view_x0, clicks[i].y);
                printf("logical %llu: click %d,%d (first person: cell %d,%d object %d): %s\n", (unsigned long long)logical,
                       clicks[i].x, clicks[i].y, cx, cy, slot,
                       ok == 3 ? "a battle menu pick" : ok == 2 ? "C (text up)" : ok ? "walking" : "nowhere to go");
            }
        bus_pad[0] = fieldmenu_pad(scenevox_pad(keys, battleui_pad(keys, walkto_pad(keys, keys))));
    }
    for (int i = 0; i < npoke && fresh; i++)               /* --poke: a RAM byte set before the next frame's work */
        if (when >= pokes[i].from && when <= pokes[i].to) {
            if (when == pokes[i].from)
                printf("%s %llu: poke %04X = %02X (was %02X)\n", bylogical ? "logical" : "frame", (unsigned long long)when,
                       pokes[i].addr, pokes[i].val, m68k_ram[pokes[i].addr]);
            m68k_ram[pokes[i].addr] = pokes[i].val;
        }
    for (int i = 0; i < nteleport && fresh; i++)           /* --teleport */
        if (when == teleports[i].frame) {
            unsigned w[6][2] = {{0xEC2A, (unsigned)(m68k_ram[0xEC28] << 8 | m68k_ram[0xEC29])},   /* Field_Map_Index_2 */
                                {0xEC28, teleports[i].map}, {0xEC48, teleports[i].x}, {0xEC4A, teleports[i].y},
                                {0xEC44, teleports[i].face}, {0xEC46, teleports[i].align}};
            for (int k = 0; k < 6; k++) {
                m68k_ram[w[k][0]] = (uint8_t)(w[k][1] >> 8);
                m68k_ram[w[k][0] + 1] = (uint8_t)w[k][1];
            }
            m68k_ram[0xEF00] = 0;                              /* Game_Mode_Index: load the field map */
            m68k_ram[0xEF01] = 8;
            if (walk_scene && teleports[i].map == 1)           /* (the walk on Dezolis: EventFlag_Snowstorm $80 set, or the
                                                                * party stops on the snow for a word on it) */
                m68k_ram[0xF100 + (0x80 >> 3)] |= 0x80 >> (0x80 & 7);
            printf("%s %llu: teleport to map %02X at %X,%X facing %X align %X\n", bylogical ? "logical" : "frame",
                   (unsigned long long)when, teleports[i].map, teleports[i].x, teleports[i].y, teleports[i].face,
                   teleports[i].align);
        }
    /* Sound_Index: a request only beats what is playing if its priority is at
     * least as high, so stop everything ($FE) first, then ask for the song */
    if (test_fatal_frame && f == test_fatal_frame) m68k_call(0x123456);
    if (music_id >= 0 && f == music_frame) m68k_ram[0x500A] = 0xFE;
    if (music_id >= 0 && f == music_frame + 2) m68k_ram[0x500A] = (uint8_t)music_id;
    if (!replay && !movie && !testbot_on()) {
        uint8_t keys = 0;
        for (int i = 0; i < npress; i++)
            if (f >= presses[i].frame && (!presses[i].end || f < presses[i].end) && (presses[i].every ? (f - presses[i].frame) % presses[i].every : f - presses[i].frame) < presses[i].len)
                keys |= presses[i].keys;
        for (int i = 0; i < nclick; i++)                   /* --click by frame: the field menu's mouse (fieldmenu.h) */
            if (clicks[i].frame == f && fieldmenu_active()) {
                if (clicks[i].wheel) fieldmenu_wheel(clicks[i].wheel > 0);
                else fieldmenu_click((float)clicks[i].x, (float)clicks[i].y, clicks[i].right);
            }
        bus_pad[0] = fieldmenu_pad(keys);
    }
    /* --rewind-test S:R: a state kept at S (with the input already set for
     * S+1), put back at R; the game must go on from S exactly as it did */
    if (fresh && rewind_keep_at && logical == rewind_keep_at && !rewind_back_done) {
        rewind_keep_now();
        printf("rewind: state kept at logical frame %llu (%u samples of sound so far)\n", (unsigned long long)logical,
               (unsigned)wav_samples);
    }
    if (fresh && rewind_back_at && logical == rewind_back_at && !rewind_back_done) {
        rewind_back_done = 1;
        printf("rewind: going back at %u samples of sound\n", (unsigned)wav_samples);
        if (!rewind_restore_frame(rewind_keep_at))
            printf("rewind: no state at logical frame %llu\n", (unsigned long long)rewind_keep_at);
    }
    if (f + 1 >= frame_limit) {
        report();
#ifdef PSIV_TRACE
        report_hot();
#endif
        exit(0);
    }
}

static uint8_t parse_keys(const char *s) {
    uint8_t k = 0;
    for (; *s && *s != ':'; s++) {
        switch (*s) {
        case 'U': k |= PAD_UP; break;    case 'D': k |= PAD_DOWN; break;
        case 'L': k |= PAD_LEFT; break;  case 'R': k |= PAD_RIGHT; break;
        case 'A': k |= PAD_A; break;     case 'B': k |= PAD_B; break;
        case 'C': k |= PAD_C; break;     case 'S': k |= PAD_START; break;
        }
    }
    return k;
}

static void movie_add(uint64_t at, const char *keys, uint64_t len) {
    static int cap;
    if (nmovie == cap) {
        cap = cap ? cap * 2 : 256;
        movie = realloc(movie, (size_t)cap * sizeof *movie);
    }
    Press *p = &movie[nmovie++];
    p->frame = at;
    p->keys = strcmp(keys, "-") ? parse_keys(keys) : 0;
    p->len = len;
    if (p->frame + p->len > movie_end) movie_end = p->frame + p->len;
}

/* --preview-scene: the Boss Arena's tenth fight's party (its save, Continued), taken to Uzo on
 * Motavia: a random battle on its grass, fought by pressing on (Attack), the window recorded
 * holding the camera turning to the one attacked, hits, and the rain's lightning; or a walk
 * along its coast, random battles off. 1, or 0 for a scene not known. */
/* (2026-11-19, more of them, PsiLok: "opening": the same battle from its start, the flash and the opening's close-up;
 * "menus": its first turn, the whole picture with the menus; "zio": the Arena's fight with Zio at Nurvus, his stage --
 * that one 2) */
/* (2026-12-22, Party moves: "moves": the same battle a little later, three of them going up to an enemy in turn; 3D
 * backdrops: "plant": a fight in the Bio-Plant, with the enemies Wave Mode has there) */
/* (2026-12-04, PsiLok: the launcher's Menu transitions, main_sdl.c -- "walk": the party walking Uzo's coast, and with
 * --map-pic the map of Motavia round that view, for Load game's dive down to them) */
static int preview_scene(const char *name) {
    static const struct { uint64_t f; const char *k; uint64_t n; } CONT[] = {{290, "S", 4}, {460, "S", 4}, {560, "C", 2}, {620, "C", 2}};
    int opening = !strcmp(name, "opening"), menus = !strcmp(name, "menus"), zio = !strcmp(name, "zio"), moves = !strcmp(name, "moves");
    int plant = !strcmp(name, "plant");
    walk_scene = !strcmp(name, "walk");
    town_scene = !strcmp(name, "town");
    int sea = !strcmp(name, "sea");                        /* the same battle, in the Hydrofoil off Uzo's shore: Backdrops
                                                           * (GitHub issue 27: Zio's gave a moment of the story away) */
    int battle = !strcmp(name, "battle") || opening || menus || sea || moves || plant;
    if (!battle && !zio && strcmp(name, "field") && !walk_scene && !town_scene) return 0;
    for (int k = 0; k < 4; k++) {                         /* Continue: by frame and by logical frame alike */
        presses[npress].frame = CONT[k].f;
        presses[npress].keys = parse_keys(CONT[k].k);
        presses[npress].len = CONT[k].n;
        npress++;
        movie_add(CONT[k].f, CONT[k].k, CONT[k].n);
    }
    if (zio) {                                            /* the Arena stages it; pressing on (Attack) */
        for (uint64_t f = 900; f <= 3000; f += 30) movie_add(f, "C", 2);
        clip_from = 1040;                                 /* his fog welling up, and Nightmare's face */
        clip_to = 1288;
        clip_h = 164;
        clip_step = 4;
        frame_limit = clip_to + 200;
        return 2;
    }
    if (town_scene) {                                     /* Aiedo, before Chaz's house: where a new game's first walk starts */
        teleports[nteleport].frame = 700;
        teleports[nteleport].map = 0x54;
        teleports[nteleport].x = 0x2C;
        teleports[nteleport].y = 0x48;
        teleports[nteleport].face = teleports[nteleport].align = 0;
        nteleport++;
        clip_from = clip_to = 900;                        /* (its tiles all there, its colours up) */
        frame_limit = clip_to + 200;
        return 1;
    }
    static const unsigned SPOTS[3][2] = {{0x1C, 0x16C}, {0x48, 0xA4}, {0x80, 0x82}};   /* Uzo's west shore; Ryuon's door; the
                                                                                          * Silence Temple's (--walk-world) */
    int ww = walk_scene ? walk_world : 0;
    teleports[nteleport].frame = 700;
    teleports[nteleport].map = (unsigned)ww;
    teleports[nteleport].x = battle ? 0x22 : SPOTS[ww][0];   /* Uzo: its grass; its west shore */
    teleports[nteleport].y = battle ? 0x170 : SPOTS[ww][1];
    teleports[nteleport].face = teleports[nteleport].align = 0;
    nteleport++;
    if (ww) {                                             /* World_Index: that planet */
        pokes[npoke].from = pokes[npoke].to = 700;
        pokes[npoke].addr = 0xF401;
        pokes[npoke].val = (uint8_t)ww;
        npoke++;
    }
    if (battle) {
        static const struct { uint32_t a; uint8_t v; } P[] = {{0xEC21, 0x14}, {0xECFC, 0xFF}, {0xECEE, 0x02}};
        for (int k = 0; k < 3; k++) {                     /* a random battle, as RunRandomBattles starts one */
            pokes[npoke].from = pokes[npoke].to = 760;
            pokes[npoke].addr = P[k].a;
            pokes[npoke].val = P[k].v;
            npoke++;
        }
        if (sea) {
            teleports[nteleport - 1].x = 0x14;
            for (int k = 0; k < 2; k++) {                 /* Vehicle_Index: 3 */
                pokes[npoke].from = pokes[npoke].to = 759;
                pokes[npoke].addr = 0xF43Cu + (unsigned)k;
                pokes[npoke].val = k ? 3 : 0;
                npoke++;
            }
        }
        if (plant) {                                      /* (the map, where on it, and the enemies: wave_data.h) */
            teleports[nteleport - 1].map = 0xA2;
            teleports[nteleport - 1].x = 512 / 8;
            teleports[nteleport - 1].y = 448 / 8;
            wave_force_formation(185);
        }
        for (uint64_t f = 900; f <= 3400; f += 18) movie_add(f, "C", 2);
        clip_from = opening ? 764 : menus ? 840 : moves ? 1200 : 1092;   /* (the battle starts at 784) */
        clip_to = opening ? 960 : menus ? 1104 : moves ? 1448 : 1340;
        clip_h = menus ? 0 : 164;                         /* the battle, above its menus; or with them */
    } else if (walk_scene) {
        pokes[npoke].from = 720;                          /* no random battles */
        pokes[npoke].to = 4000;
        pokes[npoke].addr = 0xECE7;
        pokes[npoke].val = 0;
        npoke++;
        worldmap_set_mode(2);                             /* the map kept as it goes (--map-pic) */
        clip_from = WALK_FROM;                            /* the map is whole by then; the walk starts there */
        clip_to = WALK_FROM + WALK_FRAMES;
        clip_h = 0;
        const char *way = WALK_WAY;
        uint64_t at = WALK_FROM - strtoull(strchr(way, ':') ? strchr(way, ':') + 1 : "0", NULL, 10);
        for (const char *s = way; *s;) {
            char k[8] = "";
            int n = (int)strcspn(s, ":");
            snprintf(k, sizeof k, "%.*s", n < 7 ? n : 7, s);
            uint64_t len = s[n] == ':' ? strtoull(s + n + 1, NULL, 10) : 0;
            movie_add(at, k, len);
            at += len;
            s += strcspn(s, ",");
            if (*s == ',') s++;
        }
        clip_step = 1;
        frame_limit = clip_to + 2600;                     /* (--map-pic may wait on the map) */
        return 1;
    } else {
        pokes[npoke].from = 720;                          /* Random_Battles_Flag: none */
        pokes[npoke].to = 1000;
        pokes[npoke].addr = 0xECE7;
        pokes[npoke].val = 0;
        npoke++;
        clip_from = 760;                                  /* the party stands still: only the water and the trees move */
        clip_to = 1008;                                   /* (PsiLok, 2026-11-19: no walking in these) */
        clip_h = 0;
    }
    clip_step = menus ? 6 : moves ? 2 : 4;   /* (the menus: made at twice the size, fewer frames; Rika is there in five) */
    frame_limit = clip_to + 200;
    return 1;
}

/* "L KEYS [N]" / "+D KEYS [N]" lines; KEYS "-" = nothing pressed */
static int load_movie(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return 0; }
    char line[256];
    uint64_t prev = 0;
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line, keys[32] = "";
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '#' || *s == '\n' || *s == '\r' || !*s) continue;
        int rel = *s == '+';
        if (rel) s++;
        unsigned long long at = 0, len = 1;
        if (sscanf(s, "%llu %31s %llu", &at, keys, &len) < 2) continue;
        if (nmovie == cap) {
            cap = cap ? cap * 2 : 256;
            movie = realloc(movie, (size_t)cap * sizeof *movie);
        }
        Press *p = &movie[nmovie++];
        p->frame = rel ? prev + at : at;
        p->keys = strcmp(keys, "-") ? parse_keys(keys) : 0;
        p->len = len;
        prev = p->frame;
        if (p->frame + p->len > movie_end) movie_end = p->frame + p->len;
    }
    fclose(f);
    printf("movie %s: %d events, last logical frame %llu\n", path, nmovie, (unsigned long long)movie_end);
    return 1;
}

/* the console's reset, on the game's own stack (game_run) */
static void game_reset(void) {
    m68k_call(rd32(4));
}

/* a rewind put an earlier state back: the movie and the shots go back with it */
static void rewound(uint64_t game_frame) {
    printf("rewind: back to logical frame %llu (from %llu)\n", (unsigned long long)game_frame,
           (unsigned long long)logical);
    logical = game_frame;
}

/* --scene-voices: a file's contents (malloc'd) */
static const char *scene_dir;
static void *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *d = malloc((size_t)n + 1);
    if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    *len = (size_t)n;
    return d;
}
static void *scene_clip(const char *name, size_t *len) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", scene_dir, name);
    return read_file(path, len);
}

int main(int argc, char **argv) {
    const char *rom_path = "rom/psiv.bin";
    const char *sram_in = NULL;
    const char *ips_patch = NULL, *ips_out = NULL;        /* --ips-import PATCH OUT: a fan translation's patch -> a pack */
    int arena_pick = -1, preview_party = 0;
    const char *arena_pic_out = NULL;
    for (int i = 1; i + 1 < argc; i++)                    /* (--walk-world first: --preview-scene walk sets the party down) */
        if (!strcmp(argv[i], "--walk-world")) walk_world = atoi(argv[i + 1]);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom_path = argv[++i];
        else if (!strcmp(argv[i], "--ips-import") && i + 2 < argc) { ips_patch = argv[++i]; ips_out = argv[++i]; }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frame_limit = strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--press") && i + 1 < argc && npress < 256) {
            char *s = argv[++i], *e;
            presses[npress].frame = strtoull(s, &e, 10);
            presses[npress].end = *e == '-' ? strtoull(e + 1, &e, 10) : 0;
            if (*e == ':') e++;
            presses[npress].keys = parse_keys(e);
            e = strchr(e, ':');
            presses[npress].len = e ? strtoull(e + 1, &e, 10) : 1;
            presses[npress].every = e && *e == ':' ? strtoull(e + 1, NULL, 10) : 0;
            npress++;
        } else if (!strcmp(argv[i], "--shot") && i + 1 < argc && nshot < 64) {
            char *s = argv[++i], *e;
            shots[nshot].frame = strtoull(s, &e, 10);
            shots[nshot].path = *e == ':' ? e + 1 : "shot.png";
            nshot++;
        } else if (!strcmp(argv[i], "--replay") && i + 1 < argc) {
            replay_path = argv[++i];
            replay = fopen(replay_path, "r");
            if (!replay) { fprintf(stderr, "cannot open %s\n", replay_path); return 1; }
            frame_limit = UINT64_MAX;
        } else if (!strcmp(argv[i], "--dump-at") && i + 1 < argc) {
            char *e;
            dump_at = strtoull(argv[++i], &e, 10);
            if (*e == '-') dump_until = strtoull(e + 1, NULL, 10);
        } else if (!strcmp(argv[i], "--dump-to") && i + 1 < argc) {
            dump_to = argv[++i];
        } else if (!strcmp(argv[i], "--keep-going")) {
            keep_going = 1;
        } else if (!strcmp(argv[i], "--movie") && i + 1 < argc) {
            if (!load_movie(argv[++i])) return 1;
        } else if (!strcmp(argv[i], "--bot") && i + 1 < argc) {
            char *s = argv[++i], *e, walk[3] = "LR";
            uint32_t seed = (uint32_t)strtoul(s, &e, 10);
            int battles = 0, vehicle = 0;
            if (*e == ':' && e[1] && e[2]) {
                walk[0] = e[1];
                walk[1] = e[2];
                e += 3;
            }
            if (*e == ':') battles = (int)strtol(e + 1, &e, 10);
            if (*e == ':') vehicle = atoi(e + 1);
            testbot_start(seed, walk, battles, vehicle);
        } else if (!strcmp(argv[i], "--preview-scene") && i + 1 < argc) {
            int s = preview_scene(argv[++i]);
            if (!s) { fprintf(stderr, "--preview-scene: battle, opening, menus, moves, sea, zio, field, walk or town\n"); return 2; }
            arena_pick = s == 2 ? 5 : walk_scene && walk_world == 1 ? 13 : 9;   /* (zio: the Arena's fight itself; a walk on
                                                            * Dezolis: a save past Garuberk's storm, which stops the party
                                                            * for a word each time it comes out on the snow) */
            preview_party = s != 2;
        } else if (!strcmp(argv[i], "--worldmap") && i + 1 < argc) {
            char *e;
            wm_at = strtoull(argv[++i], &e, 10);
            int n = 0;
            if (*e == ':') { e++; n = (int)strcspn(e, ":"); }
            snprintf(wm_prefix, sizeof wm_prefix, "%.*s", n, e);
            if (!n) snprintf(wm_prefix, sizeof wm_prefix, "worldmap");
            worldmap_set_mode(e[n] == ':' ? atoi(e + n + 1) : 2);
            wm_on = 1;
        } else if (!strcmp(argv[i], "--worldmap-go") && i + 1 < argc) {
            char *e;
            wm_go_at = strtoull(argv[++i], &e, 10);
            if (*e == ':') wm_go_x = (int)strtol(e + 1, &e, 10);
            if (*e == ':') wm_go_y = (int)strtol(e + 1, &e, 10);
        } else if (!strcmp(argv[i], "--clip") && i + 1 < argc) {
            clip_path = argv[++i];
        } else if (!strcmp(argv[i], "--map-pic") && i + 1 < argc) {   /* LVL:W:H */
            char *e;
            map_pic = (int)strtol(argv[++i], &e, 10);
            if (*e == ':' && !strcmp(e + 1, "whole")) { map_pic_whole = 1; map_pic_w = map_pic_h = 16; }
            else {
                if (*e == ':') map_pic_w = (int)strtol(e + 1, &e, 10);
                if (*e == ':') map_pic_h = (int)strtol(e + 1, &e, 10);
            }
            if (map_pic < 0 || map_pic > 4 || map_pic_w < 16 || map_pic_h < 16 || map_pic_w > 4096 || map_pic_h > 4096) {
                fprintf(stderr, "--map-pic LVL:W:H (LVL 0-4, 16-4096 pixels), or LVL:whole\n");
                return 2;
            }
        } else if (!strcmp(argv[i], "--walk-world") && i + 1 < argc) {
            walk_world = atoi(argv[++i]);
            if (walk_world < 0 || walk_world > 2) { fprintf(stderr, "--walk-world 0-2 (Motavia, Dezolis, Rykros)\n"); return 2; }
        } else if (!strcmp(argv[i], "--nice")) {
#ifdef _WIN32
            SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
#else
            if (nice(10) == -1) { /* (as it is, then) */ }
#endif
        } else if (!strcmp(argv[i], "--bot-movie") && i + 1 < argc) {
            bot_movie = argv[++i];
        } else if (!strcmp(argv[i], "--shot-every") && i + 1 < argc) {
            char *e;
            shot_every = strtoull(argv[++i], &e, 10);
            shot_dir = *e == ':' ? e + 1 : ".";
        } else if (!strcmp(argv[i], "--trace-pad")) {
            trace_pad = 1;
        } else if (!strcmp(argv[i], "--arena") && i + 1 < argc) {
            arena_pick = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--arena-scan") && i + 1 < argc) {   /* N:FILE: stage it, record its picture */
            char *e;
            arena_pick = (int)strtol(argv[++i], &e, 10);
            arena_pic_out = *e == ':' ? e + 1 : "arena.bin";
            arena_set_scan(1);
            arena_pic_out_path = arena_pic_out;
        } else if (!strcmp(argv[i], "--sram") && i + 1 < argc) {
            sram_in = argv[++i];
        } else if (!strcmp(argv[i], "--autosave-at") && i + 1 < argc) {
            char *e;
            autosave_at = strtoull(argv[++i], &e, 10);
            autosave_path = *e == ':' ? e + 1 : "autosave.srm";
        } else if (!strcmp(argv[i], "--autosave") && i + 1 < argc) {
            autosave_file = argv[++i];
            autosave_set_enabled(1);
        } else if (!strcmp(argv[i], "--macros") && i + 1 < argc) {
            macros_at = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--macro-fill") && i + 1 < argc) {
            char *e;
            macros_fill_at = strtoull(argv[++i], &e, 10);
            macros_fill_own = *e == 'o';
        } else if (!strcmp(argv[i], "--macro-put") && i + 1 < argc) {
            char *e;
            macros_put_at = strtoull(argv[++i], &e, 10);
            macros_put_plan = *e == ':' ? (int)strtol(e + 1, &e, 10) : MP_ATTACK;
            macros_put_how = e;
        } else if (!strcmp(argv[i], "--macro-found") && i + 1 < argc) {
            unsigned v = !strcmp(argv[++i], "all") ? ~0u : (unsigned)strtoul(argv[i], NULL, 16);
            for (int c = 0; c < MACROS_COMBOS; c++) if (v >> c & 1) macros_find(MP_COMBO + c);
            macros_found_news();
        } else if (!strcmp(argv[i], "--macro-keep") && i + 1 < argc) {
            macros_set_keep(1);
            macros_set_file(argv[++i]);
        } else if (!strcmp(argv[i], "--macro-party") && i + 1 < argc && nmacro_party < 16) {
            char *e;
            macro_party[nmacro_party].at = strtoull(argv[++i], &e, 10);
            macro_party[nmacro_party++].ids = *e == ':' ? e + 1 : "";
        } else if (!strcmp(argv[i], "--sram-out") && i + 1 < argc) {
            sram_out = argv[++i];
        } else if (!strcmp(argv[i], "--hot-from") && i + 1 < argc) {
            hot_from = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--where") && i + 1 < argc) {
            for (char *s = argv[++i]; *s && nwhere < 16; ) {   /* comma-separated logical frames */
                where_at[nwhere++] = strtoull(s, &s, 10);
                if (*s == ',') s++;
            }
        } else if (!strcmp(argv[i], "--depth") && i + 1 < argc) {
            char *e;
            depth_set_level((int)strtol(argv[++i], &e, 10));
            depth_scale = *e == ':' ? atoi(e + 1) : 2;
            if (depth_scale < 1) depth_scale = 1;
            if (depth_scale > 4) depth_scale = 4;
        } else if (!strcmp(argv[i], "--algol")) {
            algol_set_enabled(1);                          /* the music on Algol: the game's own instruments, clean */
            algol_set_version(2);
        } else if (!strcmp(argv[i], "--proto-algol")) {
            algol_set_enabled(1);                          /* ... on Proto Algol, the first */
            algol_set_version(1);
        } else if (!strcmp(argv[i], "--translation") && i + 1 < argc) {
            FILE *f = fopen(argv[++i], "rb");              /* a translation pack (translate.h) */
            long n = 0;
            if (f) { fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET); }
            char *d = n > 0 ? malloc((size_t)n) : NULL;
            size_t got = d ? fread(d, 1, (size_t)n, f) : 0;
            if (f) fclose(f);
            printf("translation: %d lines", translate_load(got ? d : NULL, got));
            printf(" (%s)\n", translate_language());
            free(d);
        } else if (!strcmp(argv[i], "--teleport") && i + 1 < argc && nteleport < 16) {
            char *e;                                       /* F:MAP:X:Y[:FACE[:ALIGN]], hex after F */
            teleports[nteleport].frame = strtoull(argv[++i], &e, 10);
            unsigned *v[5] = {&teleports[nteleport].map, &teleports[nteleport].x, &teleports[nteleport].y,
                              &teleports[nteleport].face, &teleports[nteleport].align};
            for (int k = 0; k < 5 && *e == ':'; k++) *v[k] = (unsigned)strtoul(e + 1, &e, 16);
            nteleport++;
        } else if (!strcmp(argv[i], "--poke") && i + 1 < argc && npoke < 64) {
            char *e;
            pokes[npoke].from = pokes[npoke].to = strtoull(argv[++i], &e, 10);
            if (*e == '-') pokes[npoke].to = strtoull(e + 1, &e, 10);
            if (*e == ':') pokes[npoke].addr = (uint32_t)strtoul(e + 1, &e, 16) & 0xFFFF;
            if (*e != '=') { fprintf(stderr, "--poke F[-G]:ADDR=VAL (hex)\n"); return 1; }
            pokes[npoke].val = (uint8_t)strtoul(e + 1, NULL, 16);
            npoke++;
        } else if (!strcmp(argv[i], "--click") && i + 1 < argc && nclick < 64) {
            char *e;
            clicks[nclick].frame = strtoull(argv[++i], &e, 10);
            if (*e == ':') clicks[nclick].x = (int)strtol(e + 1, &e, 10);
            if (*e == ',') clicks[nclick].y = (int)strtol(e + 1, &e, 10);
            clicks[nclick].right = *e == ',' && (e[1] == 'R' || e[1] == 'r');
            clicks[nclick].wheel = *e == ',' && (e[1] == 'D' || e[1] == 'd') ? 1 : *e == ',' && (e[1] == 'U' || e[1] == 'u') ? -1 : 0;
            nclick++;
        } else if (!strcmp(argv[i], "--fpview") && i + 1 < argc) {
            fpview_set_enabled(1);                         /* first-person dungeons (fpview.h) */
            fp_scale = atoi(argv[++i]);
            if (fp_scale < 1) fp_scale = 1;
            if (fp_scale > 4) fp_scale = 4;
        } else if (!strcmp(argv[i], "--voices") && i + 1 < argc) {
            const char *dir = argv[++i];                   /* the party's battle voices (battlevox.h) */
            for (int c = 0; c < VOX_CHARS; c++)
                for (int m = 0; m < VOX_MOMENTS; m++)
                    for (int k = 0; k < VOX_TAKES; k++) {
                        char path[1024];
                        snprintf(path, sizeof path, "%s/%s_%s_%d.wav", dir, battlevox_char_name(c), battlevox_moment_name(m), k + 1);
                        FILE *f = fopen(path, "rb");
                        if (!f) continue;
                        fseek(f, 0, SEEK_END);
                        long n = ftell(f);
                        fseek(f, 0, SEEK_SET);
                        uint8_t *buf = malloc((size_t)n);
                        if (buf && fread(buf, 1, (size_t)n, f) == (size_t)n) battlevox_add(c, m, k, buf, (size_t)n);
                        free(buf);
                        fclose(f);
                    }
            printf("voices: %d takes\n", battlevox_count());
        } else if (!strcmp(argv[i], "--auto-text")) {
            scenevox_set_auto(1);
        } else if (!strcmp(argv[i], "--font") && i + 1 < argc) {       /* a font mod's face */
            if (nfaces < (int)(sizeof faces / sizeof *faces)) faces[nfaces++] = argv[++i];
            else i++;
        } else if (!strcmp(argv[i], "--story-panels") && i + 1 < argc) {   /* every story panel, as PNGs (not
                                                       * --panels, the side panels: Widescreen's preview, 2026-12-04) */
            panels_dir = argv[++i];
        } else if (!strcmp(argv[i], "--attack-film") && i + 1 < argc) {  /* what each enemy shows, a line a frame */
            film_out = fopen(argv[++i], "w");
            if (!film_out) { fprintf(stderr, "--attack-film: cannot write %s\n", argv[i]); return 1; }
            spritemod_want_film(1);
        } else if (!strcmp(argv[i], "--stances") && i + 1 < argc) {    /* the party's battle blocks, measured */
            stances_out = argv[++i];
            spritemod_want_stances(1);
        } else if (!strcmp(argv[i], "--journal") && i + 1 < argc) {
            journal_at = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--scene-voices") && i + 1 < argc) {
            scene_dir = argv[++i];                         /* a voiced-scenes pack (scenevox.h) */
            char path[1024];
            snprintf(path, sizeof path, "%s/scenes.txt", scene_dir);
            size_t n = 0;
            void *d = read_file(path, &n);
            if (!d) { fprintf(stderr, "no %s\n", path); return 1; }
            printf("voiced scenes: %d pages\n", scenevox_load(d, n, scene_clip));
            free(d);
        } else if (!strcmp(argv[i], "--cheat") && i + 1 < argc) {
            const char *c = argv[++i], *eq = strchr(c, '=');      /* cheats.h */
            int v = eq ? atoi(eq + 1) : 1;
            size_t n = eq ? (size_t)(eq - c) : strlen(c);
            static const char *const NAMES[CHEATS] = {"hp", "tp", "nobattles", "money", "exp", "weak", "halfbattles", "meseta"};
            int k = -1;
            for (int j = 0; j < CHEATS; j++) if (strlen(NAMES[j]) == n && !strncmp(c, NAMES[j], n)) k = j;
            if (k < 0) { fprintf(stderr, "no cheat %s\n", c); return 2; }
            cheats_set(k, v);
        } else if (!strcmp(argv[i], "--no-pan")) {
            battleui_set_pan(0);
        } else if (!strcmp(argv[i], "--no-intro")) {
            depth_set_intro(0);                            /* Settings > Battles' Opening, Strike zoom, Backdrops off */
        } else if (!strcmp(argv[i], "--no-strike")) {
            depth_set_strike(0);
        } else if (!strcmp(argv[i], "--no-backdrops")) {
            depth_set_backdrops(0);
        } else if (!strcmp(argv[i], "--moves")) {
            depth_set_moves(1);                            /* Settings > Battles' Party moves (with --depth, --battle-ui) */
        } else if (!strcmp(argv[i], "--soft-shadows")) {
            depth_set_soft_shadows(1);
        } else if (!strcmp(argv[i], "--backdrops-3d")) {
            depth_set_backdrops_3d(1);
        } else if (!strcmp(argv[i], "--battle-cards")) {
            battleui_set_cards(1);
        } else if (!strcmp(argv[i], "--no-battle-ui")) {
            battleui_set_enabled(0);                       /* (after --battle-ui: the game's own windows) */
        } else if (!strcmp(argv[i], "--no-trees")) {
            fieldfx_set_trees(0);
        } else if (!strcmp(argv[i], "--no-water")) {
            fieldfx_set_water(0);
        } else if (!strcmp(argv[i], "--water") && i + 1 < argc) {
            water_scale = atoi(argv[++i]);                 /* the field's living water (fieldfx.h) */
            if (water_scale < 0) water_scale = 0;
            if (water_scale > 4) water_scale = 4;
        } else if (!strcmp(argv[i], "--custom-music") && i + 1 < argc) {
            music_set_folder(argv[++i]);                   /* your own music files (music.h) */
        } else if (!strcmp(argv[i], "--levels") && i + 1 < argc) {
            int m = 100, e = 100, v = 100;                 /* Settings > Sound's levels (mixbus.h) */
            if (sscanf(argv[++i], "%d:%d:%d", &m, &e, &v) != 3) {
                fprintf(stderr, "--levels MUSIC:EFFECTS:VOICES (percent, 0-100)\n");
                return 1;
            }
            mixbus_set_levels((float)m / 100.0f, (float)e / 100.0f, (float)v / 100.0f);
        } else if (!strcmp(argv[i], "--algol-bank") && i + 1 < argc) {
            const char *rom = argv[++i];                   /* a SNES game's instruments (snesbank.h) */
            if (!algol_set_bank(rom)) { fprintf(stderr, "no instrument bank in %s\n", rom); return 1; }
            printf("instrument bank: %s\n", algol_bank_name());
        } else if (!strcmp(argv[i], "--sfx-synth")) {
            int n = sfx_synth_load();                      /* the port's own sound effects */
            sfx_set_mode(SFX_MODERN);
            printf("sound effects: %d synthesized\n", n);
        } else if (!strcmp(argv[i], "--sfx-algol")) {
            sfx_set_algol(1);                              /* the game's own effects, on Algol's clean chip */
            printf("sound effects: on Algol\n");
        } else if (!strcmp(argv[i], "--sfx-dump") && i + 1 < argc) {
            const char *dir = argv[++i];                   /* every synthesized effect as a WAV */
            printf("sound effects: %d written to %s\n", sfx_synth_dump(dir), dir);
            return 0;
        } else if (!strcmp(argv[i], "--sfx") && i + 1 < argc) {
            int n = sfx_load(argv[++i]);                   /* your sound effects (DIR/sfx.ini); the rest the game's */
            sfx_set_mode(SFX_CUSTOM);
            printf("sound effects: %d replaced from %s\n", n, argv[i]);
        } else if (!strcmp(argv[i], "--sfx-library") && i + 1 < argc) {
            int n = sfx_library_load(argv[++i], NULL, NULL);   /* the modern sounds' library (DIR/XX_N.wav, sounds.ini) */
            sfx_set_mode(SFX_CUSTOM);
            printf("sound effects: %d in the library %s\n", n, argv[i]);
        } else if (!strcmp(argv[i], "--fx") && i + 1 < argc) {
            depth_set_fx(atoi(argv[++i]));                 /* battle effects level (with --depth) */
        } else if (!strcmp(argv[i], "--text") && i + 1 < argc) {
            char *font = argv[++i], *colon = strrchr(font, ':');   /* FONT[:SCALE] */
            if (colon && colon[1] && strchr("0123456789", colon[1]) && colon - font > 1) {
                text_scale = atoi(colon + 1);
                *colon = 0;
            }
            if (text_scale < 1) text_scale = 1;
            if (text_scale > 4) text_scale = 4;
            hdtext_set_enabled(hdtext_init(font));
        } else if (!strcmp(argv[i], "--cjk-font") && i + 1 < argc) {
            FILE *ff = fopen(argv[++i], "rb");             /* the Japanese cartridge's letters drawn with this font */
            long n = -1;
            if (ff && !fseek(ff, 0, SEEK_END)) n = ftell(ff);
            void *d = ff && n > 0 ? malloc((size_t)n) : NULL;
            if (d) { fseek(ff, 0, SEEK_SET); if (fread(d, 1, (size_t)n, ff) != (size_t)n) { free(d); d = NULL; } }
            if (ff) fclose(ff);
            if (!hdtext_cjk_font(d, d ? (size_t)n : 0)) fprintf(stderr, "--cjk-font: %s is not a font\n", argv[i]);
        } else if (!strcmp(argv[i], "--field-menu")) {
            fieldmenu_set_enabled(1);                      /* the field menu, redrawn (needs --text FONT) */
        } else if (!strcmp(argv[i], "--battle-ui")) {
            battleui_set_enabled(1);                       /* modern battle menus (needs --text FONT) */
        } else if (!strcmp(argv[i], "--no-group-items")) {
            battleui_set_group_items(0);                   /* items one row each, as the game lists them (the battle */
            fieldmenu_set_group_items(0);                  /* check's movies pick items by their row in that list) */
        } else if (!strcmp(argv[i], "--panels")) {
            panels_on = 1;                                 /* with --wide: side panels in exploration */
            frame_wide_field = 0;
        } else if (!strcmp(argv[i], "--wide") && i + 1 < argc) {
            frame_wide_margin = atoi(argv[++i]);           /* widescreen: pixels beyond each side */
        } else if (!strcmp(argv[i], "--song") && i + 1 < argc) {
            song_only = (int)strtol(argv[++i], NULL, 16);
        } else if (!strcmp(argv[i], "--title-art")) {
            titleart_set(1);                               /* the port's own art beside the logo */
        } else if (!strcmp(argv[i], "--diagonal")) {
            walkto_set_diagonal(1);                        /* two directions held: a diagonal step */
        } else if (!strcmp(argv[i], "--wide-plain")) {
            widemap_set_enabled(0);                        /* field margins straight from the planes */
        } else if (!strcmp(argv[i], "--wide-edge") && i + 1 < argc) {
            widemap_set_edge(atoi(argv[++i]));             /* beyond a map's edge: 0 backdrop, 1 edge repeated */
        } else if (!strcmp(argv[i], "--fog") && i + 1 < argc) {
            depth_set_fog(atoi(argv[++i]));                /* battle fog level (with --depth) */
        } else if (!strcmp(argv[i], "--weather") && i + 1 < argc) {
            char *e;                                       /* battle weather level[:KIND] (with --depth) */
            weather_set_level((int)strtol(argv[++i], &e, 10));
            if (*e == ':') {
                int k = weather_kind_by_name(e + 1);
                if (k < 0) { fprintf(stderr, "no weather \"%s\"\n", e + 1); return 2; }
                weather_force(k);
            }
        } else if (!strcmp(argv[i], "--rewind-test") && i + 1 < argc) {
            char *e;                                       /* S:R -- keep a state at S, put it back at R */
            rewind_keep_at = strtoull(argv[++i], &e, 10);
            rewind_back_at = *e == ':' ? strtoull(e + 1, NULL, 10) : 0;
        } else if (!strcmp(argv[i], "--weather-sound") && i + 1 < argc) {
            weather_set_sound(atoi(argv[++i]));            /* 0: the weather silent */
        } else if (!strcmp(argv[i], "--shot-range") && i + 1 < argc) {
            char *e;                                       /* F1-F2: limit --shot-every */
            shot_from = strtoull(argv[++i], &e, 10);
            shot_to = *e == '-' ? strtoull(e + 1, NULL, 10) : 0;
        } else if (!strcmp(argv[i], "--layers") && i + 1 < argc && nlayer_dumps < 16) {
            char *e;
            layer_dumps[nlayer_dumps].frame = strtoull(argv[++i], &e, 10);
            layer_dumps[nlayer_dumps].prefix = *e == ':' ? e + 1 : "layers";
            nlayer_dumps++;
        } else if (!strcmp(argv[i], "--ramlog") && i + 1 < argc) {
            for (char *s = argv[++i]; *s && ramlog_n < 32; ) {   /* hex ADDR[.b|.w|.l],... */
                ramlog_addr[ramlog_n] = (uint32_t)strtoul(s, &s, 16);
                ramlog_size[ramlog_n] = 'w';
                if (*s == '.' && s[1]) { ramlog_size[ramlog_n] = s[1]; s += 2; }
                ramlog_n++;
                if (*s == ',') s++; else break;
            }
        } else if (!strcmp(argv[i], "--watch") && i + 1 < argc) {
            char *s = argv[++i];                               /* N:PC,PC,... (hex PCs) */
            watch_frame = strtoull(s, &s, 10);
            if (*s == ':') s++;
            while (*s && watch_n < 64) {
                watch_pc[watch_n++] = (uint32_t)strtoul(s, &s, 16);
                if (*s == ',') s++; else break;
            }
#ifndef PSIV_TRACE
            fprintf(stderr, "--watch needs psiv_headless_trace\n");
#endif
        } else if (!strcmp(argv[i], "--test-fatal") && i + 1 < argc) {
            test_fatal_frame = strtoull(argv[++i], NULL, 10);
        } else if (!strcmp(argv[i], "--wav") && i + 1 < argc) {
            wav = fopen(argv[++i], "wb");
            if (wav) wav_header(wav, 0);
        } else if (!strcmp(argv[i], "--music") && i + 1 < argc) {
            char *e;
            music_id = (int)strtol(argv[++i], &e, 16);
            music_frame = *e == ':' ? strtoull(e + 1, NULL, 10) : 30;
        } else if (!strcmp(argv[i], "--ymlog") && i + 1 < argc) {
            FILE *lf = fopen(argv[++i], "w");
            if (lf) sound_set_log(lf);
        } else if (!strcmp(argv[i], "--rumble-log")) {
            rumble_set_log(rumble_print);
        } else {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        }
    }
    FILE *f = fopen(rom_path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", rom_path); return 1; }
    static uint8_t rom[0x400000];
    uint32_t n = (uint32_t)fread(rom, 1, sizeof rom, f);
    fclose(f);
    if (ips_patch) {                               /* the patch read into a pack, and no game */
        if (cart_identify(rom, n) != CART_USA) { fprintf(stderr, "--ips-import: the ROM must be the USA one\n"); return 1; }
        size_t plen = 0;
        uint8_t *patch = (uint8_t *)read_file(ips_patch, &plen);
        if (!patch) { fprintf(stderr, "cannot read %s\n", ips_patch); return 1; }
        char *pack = NULL, err[400], about[1200];
        size_t len = 0;
        IpsReport rep;
        const char *base = strrchr(ips_patch, '/') ? strrchr(ips_patch, '/') + 1 : ips_patch;
        int k = ipsimport_make(rom, n, patch, plen, "Patch", base, &pack, &len, &rep, err, sizeof err);
        free(patch);
        if (!k) { printf("ips: %s\n", err); return 1; }
        FILE *of = fopen(ips_out, "wb");
        if (!of || fwrite(pack, 1, len, of) != len) { fprintf(stderr, "cannot write %s\n", ips_out); return 1; }
        fclose(of);
        free(pack);
        ipsimport_describe(&rep, about, sizeof about);
        printf("ips: %d entries -> %s (%u bytes); the ROM with it: %u bytes; banks moved %d\nips: %s\n", k, ips_out,
               (unsigned)len, (unsigned)rep.patched_size, rep.banks_moved, about);
        return 0;
    }
    int which = cart_identify(rom, n);             /* (a ROM it doesn't know, as the lab's patched ones: as the USA one) */
    if (which < 0) which = CART_USA;
    if (!cart_select(which)) { fprintf(stderr, "this build has no program for %s\n", cart_name(which)); return 1; }
    if (which != CART_USA) printf("cartridge: %s\n", cart_name(which));
    bus_init(rom, n);
    if (panels_dir) { write_panels(panels_dir); return 0; }      /* the story panels, and no game */
    if (getenv("PSIV_SPRITEMOD")) spritemod_set_file(getenv("PSIV_SPRITEMOD"));   /* a mod's sprite files, as the app takes them */
    for (int i = 0; i < nfaces; i++)
        printf("font: %s%s\n", faces[i], hdtext_face_file(faces[i]) ? "" : " (not read)");
    if (panels_on || battleui_enabled()) printf("portraits: %d from the ROM\n", panels_init());
    if (sram_in) {
        FILE *sf = fopen(sram_in, "rb");
        if (!sf) { fprintf(stderr, "cannot open %s\n", sram_in); return 1; }
        static uint8_t buf[2 * BUS_SRAM_SIZE];
        size_t got = fread(buf, 1, sizeof buf, sf);
        fclose(sf);
        int format = bus_sram_import(buf, got);
        printf("loaded save %s (%u bytes, %s layout)\n", sram_in, (unsigned)got, bus_sram_format_name(format));
    }

    if (arena_pick >= 0) {                             /* the Boss Arena: the boss's own save, Continued */
        const ArenaBoss *ab = arena_boss(arena_pick);
        if (!ab) { fprintf(stderr, "--arena: 0 to %d\n", arena_count() - 1); return 2; }
        static uint8_t cart[ARENA_CART_SIZE];
        arena_make_cart(arena_pick, cart);
        bus_sram_import(cart, sizeof cart);
        if (!preview_party) arena_begin(arena_pick);   /* (a preview: its party only, never its fight) */
        printf("arena: %s (event battle $%02X), %d in the party\n", ab->name, ab->event, ab->n);
        static const struct { uint64_t f; const char *k; uint64_t n; } CONT[] = {{290, "S", 4}, {460, "S", 4}, {560, "C", 2}, {620, "C", 2}};
        if (!npress)
            for (int k = 0; k < 4; k++) {
                presses[npress].frame = CONT[k].f;
                presses[npress].keys = parse_keys(CONT[k].k);
                presses[npress].len = CONT[k].n;
                npress++;
            }
    }

    if (song_only >= 0) {                              /* the driver alone: no game, no picture */
        frame_song_start(song_only);
        for (uint64_t i = 0; i < frame_limit; i++) frame_song_tick();
        report();
        return 0;
    }
    m68k.s = 1;
    m68k.imask = 7;
    A(7) = rd32(0);
    diag_stack_top = A(7);
    rewind_on_restore = rewound;
    game_run(game_reset);                              /* on its own stack (rewind.h) */
    printf("reset handler returned (unexpected)\n");
    report();
    return 1;
}
