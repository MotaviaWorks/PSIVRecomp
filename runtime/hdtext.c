/*
 * Modern text: see hdtext.h.
 */
#include "hdtext.h"
#include "m68k.h"
#include "cart.h"
#include "jp_text_data.h"
#include "romaddr_jp_only.h"
#include "eight.h"
#include "four.h"

#include "par.h"
#include "romart.h"
#include "spritemod.h"
#include "translate.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#ifdef _MSC_VER
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define WIN_FONT_A     0x680           /* window font: tile = $680 + code */
#define WIN_FONT_B     0x7BF           /* second copy (battle numbers): $7BF + code */
#define CANVAS_LO      0x580           /* dialogue canvas: tiles $580-$5FF */
#define CANVAS_HI      0x600
#define DIALOGUE_FONT  0x2A3542u       /* Art_DialogueFont (US ROM): 128 x 16 bytes, 8x16 1-bit */

static int enabled, loaded;
static stbtt_fontinfo font;
static unsigned char *font_data;
static float cap_units;                 /* height of 'H' in font units */
static stbtt_fontinfo font2;            /* a translation's own font: the characters the first has not */
static unsigned char *font2_data;
static float cap2_units;
static stbtt_fontinfo font3;            /* the Japanese cartridge's: a Japanese font the system has */
static unsigned char *font3_data;
static int font3_first = 1;             /* ... its letters before a translation's (not the menus' language's: hdtext_ui_cjk_font) */
static float cap3_units;
/* Text: Modern bold (hdtext_set_bold; PsiLok, 2026-12-05): while the game's text is drawn (bold_begin .. bold_end) the
 * headings' bold face stands in for the text's own -- bold_now, the text's kept in font_reg for the letters the bold
 * one lacks; with no bold face, the text's own letters are drawn wider (bold_fake) */
static int bold_want, bold_now, bold_fake, bold_depth;
static stbtt_fontinfo font_reg;
static float cap_reg;
static void bold_begin(void);
static void bold_end(void);

static uint32_t win_char[128];          /* general/tables/wincharset.asm, plus the status labels */
static uint32_t dlg_char[128];          /* script/charset.asm */
static uint8_t dlg_bitmap[128][16];
static int dlg_ready;

static void build_tables(void) {
    for (int c = 0; c < 26; c++) { win_char[1 + c] = 'A' + c; win_char[57 + c] = 'a' + c; }
    for (int c = 0; c < 10; c++) { win_char[27 + c] = '0' + c; win_char[37 + c] = '0' + c; }   /* thin, bold */
    win_char[0] = ' ';
    win_char[0x31] = '-'; win_char[0x32] = '!'; win_char[0x33] = '?'; win_char[0x34] = ':';
    win_char[0x53] = '.'; win_char[0x54] = 0x2019; win_char[0x55] = ','; win_char[0x56] = 0xB7;
    win_char[0x77] = '/'; win_char[0x78] = 'H'; win_char[0x79] = 'P'; win_char[0x7A] = 'T';
    for (int c = 0; c < 26; c++) { dlg_char[1 + c] = 'A' + c; dlg_char[27 + c] = 'a' + c; }
    for (int c = 0; c < 10; c++) dlg_char[64 + c] = '0' + c;
    dlg_char[0] = ' ';
    dlg_char[0x35] = '.'; dlg_char[0x36] = 0x2019; dlg_char[0x37] = ','; dlg_char[0x38] = 0xB7;
    dlg_char[0x39] = ':'; dlg_char[0x3A] = '!'; dlg_char[0x3B] = '?'; dlg_char[0x3C] = '-';
    dlg_char[0x3D] = 0x201C; dlg_char[0x3E] = 0x201D; dlg_char[0x3F] = '%';   /* << >> as quotes */
}

/* What a font says of a character, and of the room between two of them, kept: both are asked for each letter of every word
 * drawn or measured, and each answer is a search through the font's tables. (All on one thread, as the letters are.) */
#define SAID 2048
static struct CharSaid { const unsigned char *font; uint32_t cp; int glyph, adv, lsb; } char_said[SAID];
static struct { const unsigned char *font; uint32_t a, b; int kern; } pair_said[SAID];
static void said_forget(void) {              /* (a font let go: another may come to lie where it was) */
    memset(char_said, 0, sizeof char_said);
    memset(pair_said, 0, sizeof pair_said);
}
static const struct CharSaid *font_char(const stbtt_fontinfo *f, uint32_t cp) {
    const unsigned char *at = f->data + f->fontstart;
    struct CharSaid *c = &char_said[((cp * 2654435761u) >> 13 ^ (unsigned)((uintptr_t)at >> 6)) % SAID];
    if (c->font != at || c->cp != cp) {
        c->font = at;
        c->cp = cp;
        c->glyph = stbtt_FindGlyphIndex(f, (int)cp);
        stbtt_GetGlyphHMetrics(f, c->glyph, &c->adv, &c->lsb);
    }
    return c;
}
static int font_has(const stbtt_fontinfo *f, uint32_t cp) { return font_char(f, cp)->glyph; }
static int font_adv(const stbtt_fontinfo *f, uint32_t cp) { return font_char(f, cp)->adv; }
static int font_kern(const stbtt_fontinfo *f, uint32_t a, uint32_t b) {
    const unsigned char *at = f->data + f->fontstart;
    unsigned k = ((a * 2654435761u ^ b * 2246822519u) >> 12 ^ (unsigned)((uintptr_t)at >> 6)) % SAID;
    if (pair_said[k].font != at || pair_said[k].a != a || pair_said[k].b != b) {
        pair_said[k].font = at;
        pair_said[k].a = a;
        pair_said[k].b = b;
        pair_said[k].kern = stbtt_GetCodepointKernAdvance(f, (int)a, (int)b);
    }
    return pair_said[k].kern;
}

int hdtext_init_mem(void *data, size_t size) {
    build_tables();
    if (!data || size < 12) return 0;
    int offset = stbtt_GetFontOffsetForIndex(data, 0);
    if (offset < 0 || !stbtt_InitFont(&font, data, offset)) return 0;
    free(font_data);                    /* a font loaded before (the data is now the font's) */
    said_forget();
    font_data = data;
    int x0, y0, x1, y1;
    cap_units = stbtt_GetCodepointBox(&font, 'H', &x0, &y0, &x1, &y1) ? (float)(y1 - y0) : 700.0f;
    loaded = 1;
    return 1;
}

int hdtext_init(const char *path) {
    build_tables();
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "modern text: cannot open font %s\n", path); return 0; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = n > 0 ? malloc((size_t)n) : NULL;
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(data); return 0; }
    fclose(f);
    if (!hdtext_init_mem(data, (size_t)n)) {
        fprintf(stderr, "modern text: %s is not a TrueType/OpenType font\n", path);
        free(data);
        return 0;
    }
    return 1;
}

static int wide(uint32_t c);

/* the font a character is drawn with, and how tall a capital of it is: a Japanese letter from the Japanese font, if one
 * is loaded (all in one hand); else the first font, else a translation's */
static const stbtt_fontinfo *font_of(uint32_t cp, float *cap) {
    if (bold_now && !font_has(&font, cp) && font_has(&font_reg, cp)) { *cap = cap_reg; return &font_reg; }
    if (font3_data && font3_first && wide(cp) && font_has(&font3, cp)) { *cap = cap3_units; return &font3; }
    if (font2_data && !font_has(&font, cp) && font_has(&font2, cp)) { *cap = cap2_units; return &font2; }
    if (font3_data && !font_has(&font, cp) && font_has(&font3, cp)) { *cap = cap3_units; return &font3; }
    *cap = cap_units;
    return &font;
}

static void glyphs_forget(void);
int hdtext_second_font(void *data, size_t size) {
    stbtt_fontinfo f;
    int offset = data && size >= 12 ? stbtt_GetFontOffsetForIndex(data, 0) : -1, ok = offset >= 0 && stbtt_InitFont(&f, data, offset);
    glyphs_forget();
    free(font2_data);
    font2_data = NULL;
    if (!ok) { free(data); return 0; }
    font2 = f;
    font2_data = data;
    int x0, y0, x1, y1;
    cap2_units = stbtt_GetCodepointBox(&font2, 'H', &x0, &y0, &x1, &y1) && y1 > y0 ? (float)(y1 - y0) : 700.0f;
    return 1;
}

/* the Japanese cartridge's font (hdtext.h): the data is the font's from now on; NULL: none */
static int cjk_font(void *data, size_t size, int first) {
    stbtt_fontinfo f;
    int offset = data && size >= 12 ? stbtt_GetFontOffsetForIndex(data, 0) : -1, ok = offset >= 0 && stbtt_InitFont(&f, data, offset);
    /* (a Japanese font is one with the kana: the fonts folder beside the program, where a player's own goes, also holds
     * the port's Noto Sans in the packages, which has none and was taken for one -- the Japanese text came out as boxes;
     * the menus' Chinese: one with 中 will do) */
    ok = ok && (first ? stbtt_FindGlyphIndex(&f, 0x3042) && stbtt_FindGlyphIndex(&f, 0x30A2) : stbtt_FindGlyphIndex(&f, 0x4E2D) != 0);
    font3_first = first;
    glyphs_forget();
    free(font3_data);
    font3_data = NULL;
    if (!ok) { free(data); return 0; }
    font3 = f;
    font3_data = data;
    int x0, y0, x1, y1;
    cap3_units = stbtt_GetCodepointBox(&font3, 'H', &x0, &y0, &x1, &y1) && y1 > y0 ? (float)(y1 - y0) : 700.0f;
    return 1;
}
int hdtext_cjk_font(void *data, size_t size) { return cjk_font(data, size, 1); }
int hdtext_ui_cjk_font(void *data, size_t size) { return cjk_font(data, size, 0); }
int hdtext_has_cjk_font(void) { return font3_data != NULL; }

void hdtext_set_enabled(int on) { enabled = on && loaded; }
int hdtext_enabled(void) { return enabled; }

static void load_dialogue_font(void) {
    if (dlg_ready || !m68k_rom || m68k_rom_size < DIALOGUE_FONT + sizeof dlg_bitmap) return;
    memcpy(dlg_bitmap, m68k_rom + DIALOGUE_FONT, sizeof dlg_bitmap);
    dlg_ready = 1;
}

/* The Japanese cartridge's letters: 16 x 16, a 1-bit glyph of 32 bytes (the top-left tile's rows, the top-right's, the
 * bottom-left's, the bottom-right's), from its kana font (codes below $E0) or its kanji table (GetFontGraphics). On the
 * canvas each takes four tiles, t to t + 3 in that order. Matched by their bytes, as the USA font's are; jp_charset.txt
 * says which character each is. */
#define JP_GLYPHS (JP_KANA_COUNT + JP_KANJI_COUNT)
#define JP_SLOTS  4096
static uint8_t jp_glyph[JP_GLYPHS][32];
static uint16_t jp_slot[JP_SLOTS];      /* glyph + 1 by the hash of its bytes (0: empty) */
static const uint8_t *jp_rom;           /* the ROM they were read from (another cartridge: read again) */

static unsigned jp_hash(const uint8_t *g) {
    unsigned h = 2166136261u;
    for (int i = 0; i < 32; i++) h = (h ^ g[i]) * 16777619u;
    return h;
}

static int jp_ready(void) {
    if (psiv_cart != CART_JAPAN || !m68k_rom) return 0;
    if (jp_rom == m68k_rom) return 1;
    if (m68k_rom_size < JP_ART_KANJITABLE + JP_KANJI_COUNT * 32u || m68k_rom_size < JP_ART_DIALOGUEFONT + JP_KANA_COUNT * 32u) return 0;
    memcpy(jp_glyph, m68k_rom + JP_ART_DIALOGUEFONT, JP_KANA_COUNT * 32);
    memcpy(jp_glyph[JP_KANA_COUNT], m68k_rom + JP_ART_KANJITABLE, JP_KANJI_COUNT * 32);
    memset(jp_slot, 0, sizeof jp_slot);
    for (int i = 0; i < JP_GLYPHS; i++) {                       /* (the first of two the same keeps it: kana before kanji) */
        unsigned s = jp_hash(jp_glyph[i]) % JP_SLOTS;
        while (jp_slot[s] && memcmp(jp_glyph[jp_slot[s] - 1], jp_glyph[i], 32)) s = (s + 1) % JP_SLOTS;
        if (!jp_slot[s]) jp_slot[s] = (uint16_t)(i + 1);
    }
    jp_rom = m68k_rom;
    return 1;
}

/* the character a 16 x 16 cell shows (0: none the cartridge has, or one not known) */
static uint32_t jp_char(const uint8_t *g) {
    for (unsigned s = jp_hash(g) % JP_SLOTS; jp_slot[s]; s = (s + 1) % JP_SLOTS) {
        int i = jp_slot[s] - 1;
        if (memcmp(jp_glyph[i], g, 32)) continue;
        uint32_t c = i < JP_KANA_COUNT ? JP_KANA[i] : JP_KANJI[i - JP_KANA_COUNT];
        return c ? c : 0x3013;                                  /* (a kanji not read yet: the geta mark) */
    }
    return 0;
}

/* ------------------------------------------------------------------ finding text */
/* a tile drawn only in the font's two colours: rows as 1-bit bitmaps ($F = 1) */
static int font_rows(int tile, uint8_t *rows) {
    const uint8_t *p = &vdp.vram[(tile & 0x7FF) * 32];
    for (int r = 0; r < 8; r++) {
        uint8_t bits = 0;
        for (int b = 0; b < 4; b++) {
            uint8_t hi = p[r * 4 + b] >> 4, lo = p[r * 4 + b] & 15;
            if ((hi != 14 && hi != 15) || (lo != 14 && lo != 15)) return 0;
            bits = (uint8_t)(bits << 2 | (hi == 15) << 1 | (lo == 15));
        }
        rows[r] = bits;
    }
    return 1;
}

typedef struct { int x, y, w, h; uint32_t ch, ch2; uint8_t pal, code; } Cell;   /* ch2: a tile that holds two (ォー) */
#define MAX_CELLS 2048
static Cell cells[MAX_CELLS];
static int ncells;

/* a kana with its dakuten (mark 0x309B) or handakuten (0x309C): 0 if it takes none */
static uint32_t jp_voiced(uint32_t c, uint32_t mark) {
    uint32_t base = c >= 0x30A1 && c <= 0x30F6 ? c - 0x60 : c, kata = c - base;   /* (katakana as hiragana) */
    static const uint16_t VOICE[] = {0x304B, 0x304D, 0x304F, 0x3051, 0x3053, 0x3055, 0x3057, 0x3059, 0x305B, 0x305D,
                                     0x305F, 0x3061, 0x3064, 0x3066, 0x3068, 0x306F, 0x3072, 0x3075, 0x3078, 0x307B};
    if (mark == 0x309B && base == 0x3046) return kata ? 0x30F4 : 0x3094;      /* u: vu */
    for (int i = 0; i < (int)(sizeof VOICE / sizeof VOICE[0]); i++)
        if (VOICE[i] == base) {
            if (mark == 0x309B) return c + 1;
            if (mark == 0x309C && i >= 15) return c + 2;          /* ha hi fu he ho only */
            return 0;
        }
    return 0;
}

static int katakana(uint32_t c) { return (c >= 0x30A1 && c <= 0x30FA) || c == 0x30FC; }
static int put_utf8(char *o, uint32_t c);

/* A name or a word of the Japanese cartridge's tables (hdtext.h): the window font's codes, F0 / F1 before a kana for
 * its dakuten / handakuten, ended by $FE or $FF; as UTF-8. The window font's one he: katakana among katakana. */
int hdtext_jp_decode(const uint8_t *s, int max, char *out, int n) {
    uint32_t cp[64];
    int k = 0;
    uint32_t mark = 0;
    for (int i = 0; i < max && s[i] != 0xFE && s[i] != 0xFF && k < 64; i++) {
        if (s[i] == 0xF0) { mark = 0x309B; continue; }
        if (s[i] == 0xF1) { mark = 0x309C; continue; }
        uint32_t c = JP_WIN[s[i]] ? JP_WIN[s[i]] : 0x3013;
        if (mark) { uint32_t v = jp_voiced(c, mark); c = v ? v : c; mark = 0; }
        cp[k++] = c == 0x3000 ? ' ' : c;
        if (JP_WIN2[s[i]] && k < 64) cp[k++] = JP_WIN2[s[i]];   /* (a tile that holds two) */
    }
    for (int i = 0; i < k; i++)
        if ((cp[i] == 0x3078 || cp[i] == 0x3079 || cp[i] == 0x307A) &&
            ((i > 0 && katakana(cp[i - 1])) || (i + 1 < k && katakana(cp[i + 1]))))
            cp[i] += 0x60;
    while (k > 0 && cp[k - 1] == ' ') k--;
    int o = 0, a = 0;
    while (a < k && cp[a] == ' ') a++;
    for (int i = a; i < k && o + 4 < n; i++) o += put_utf8(out + o, cp[i]);
    if (n > 0) out[o < n ? o : n - 1] = 0;
    return o;
}

/* The Japanese windows set a voiced kana as the kana with its mark in the row above, in the same column: the two made
 * one (the mark's cell then a blank, its tile still covered). On a window's first line the mark is in the top border
 * itself, tiles $6F1 / $6F2 (the border with a dakuten / handakuten): the kana takes it, and the tile is painted over
 * with the plain border beside it (patches). The window font has one he for both kana: katakana where its neighbours
 * in the row are. */
#define BORDER_DAKUTEN    0x6F1
#define BORDER_HANDAKUTEN 0x6F2
#define BORDER_TOP        0x6EA
typedef struct { int x, y, from_x; } Patch;
static Patch patches[64];
static int npatches;

/* The second bank starts at code $80 on the Japanese cartridge. */
static int jp_window_code(int t) {
    return t >= WIN_FONT_A && t < WIN_FONT_A + 0x80 ? t - WIN_FONT_A : t >= 0x7C0 && t <= 0x7FF ? t - 0x740 : -1;
}

static uint32_t jp_window_letter(int t) {
    int code = jp_window_code(t);
    return code < 0 ? 0 : JP_WIN[code];
}

uint32_t hdtext_jp_window_char(int tile, int above, int left, int right, uint32_t *second) {
    int code = jp_window_code(tile);
    *second = 0;
    if (code < 0) return 0;
    uint32_t c = JP_WIN[code];
    /* The marks belong to the row below, including the two built into the top border. */
    if (!c || c == 0x3000 || c == 0x309B || c == 0x309C || tile == BORDER_DAKUTEN) return 0;
    uint32_t mark = above == BORDER_DAKUTEN ? 0x309B : above == BORDER_HANDAKUTEN ? 0x309C : jp_window_letter(above);
    if (mark == 0x309B || mark == 0x309C) {
        uint32_t v = jp_voiced(c, mark);
        if (v) c = v;
    }
    if (c >= 0x3078 && c <= 0x307A && (katakana(jp_window_letter(left)) || katakana(jp_window_letter(right)))) c += 0x60;
    *second = JP_WIN2[code];
    return c;
}

uint32_t hdtext_jp_canvas_char(int tile) {
    uint8_t rows[32];
    if (tile < CANVAS_LO || tile >= CANVAS_HI || ((tile - CANVAS_LO) & 3) || !jp_ready()) return 0;
    for (int i = 0; i < 4; i++)
        if (!font_rows(tile + i, rows + i * 8)) return 0;
    return jp_char(rows);
}

static void jp_window_marks(const VdpLine *lines, int w) {
    npatches = 0;
    for (int i = 0; i < ncells; i++) {                          /* a mark in the border above a first line's kana */
        Cell *c = &cells[i];
        if (c->h != 8 || c->y < 8 || !wide(c->ch)) continue;
        const VdpLine *up = &lines[c->y - 8];
        int above = up->plane_a_tile[c->x] & 0x7FF;
        if (above != BORDER_DAKUTEN && above != BORDER_HANDAKUTEN) continue;
        uint32_t v = jp_voiced(c->ch, above == BORDER_DAKUTEN ? 0x309B : 0x309C);
        if (!v) continue;
        c->ch = v;
        int from = c->x >= 8 && (up->plane_a_tile[c->x - 8] & 0x7FF) == BORDER_TOP ? c->x - 8
                 : c->x + 8 < w && (up->plane_a_tile[c->x + 8] & 0x7FF) == BORDER_TOP ? c->x + 8 : -1;
        if (from >= 0 && npatches < 64) { patches[npatches].x = c->x; patches[npatches].y = c->y - 8; patches[npatches++].from_x = from; }
    }
    for (int i = 0; i < ncells; i++) {
        Cell *m = &cells[i];
        if (m->h != 8 || (m->ch != 0x309B && m->ch != 0x309C)) continue;
        for (int k = i + 1; k < ncells && cells[k].y <= m->y + 8; k++)
            if (cells[k].y == m->y + 8 && cells[k].x == m->x && cells[k].h == 8) {
                uint32_t v = jp_voiced(cells[k].ch, m->ch);
                if (v) { cells[k].ch = v; m->ch = ' '; }
                break;
            }
    }
    for (int i = 0; i < ncells; i++) {
        uint32_t c = cells[i].ch;
        if (cells[i].h != 8 || (c != 0x3078 && c != 0x3079 && c != 0x307A)) continue;        /* he be pe */
        int left = i > 0 && cells[i - 1].y == cells[i].y && cells[i - 1].x == cells[i].x - 8 && katakana(cells[i - 1].ch);
        int right = i + 1 < ncells && cells[i + 1].y == cells[i].y && cells[i + 1].x == cells[i].x + 8 && katakana(cells[i + 1].ch);
        if (left || right) cells[i].ch = c + 0x60;
    }
}

static void find_cells(const VdpLine *lines, int w, int h) {
    ncells = 0;
    npatches = 0;
    if (!dlg_char[1]) build_tables();                     /* (a face of our own: the modern text may be off) */
    /* An edition draws its words itself, a picture of each in tiles of its own (its engine of variable-width
     * letters), where the game's fonts were: no tile there is a letter of them to be read. Its words stay as it
     * draws them */
    if (psiv_cart == CART_RT) return;
    load_dialogue_font();
    int jp = psiv_cart == CART_JAPAN;
    for (int y = 0; y < h; y++) {
        const VdpLine *l = &lines[y];
        for (int x = 0; x < w && ncells < MAX_CELLS; x++) {
            if (l->plane_a_txy[x] || l->win_in[x]) {              /* a tile's top-left pixel only (in most rows there is none) */
                if (!(x & 7) && some8(get8(l->plane_a_txy + x)) == EACH8) x += 7;
                continue;
            }
            uint16_t e = l->plane_a_tile[x];
            if (!(e & 0x8000) || (e & 0x1800)) continue;         /* text: high priority, not flipped */
            int t = e & 0x7FF;
            uint32_t ch = 0, ch2 = 0;
            int ch_h = 8, ch_w = 8, code = -1;
            uint8_t rows[32];
            if (jp && t >= CANVAS_LO && t < CANVAS_HI) {       /* the Japanese cartridge: its dialogue's 16 x 16 */
                if (y + 16 > h || x + 16 > w) continue;
                ch = hdtext_jp_canvas_char(t);
                ch_h = ch_w = 16;
            } else if (jp) {                                     /* ... and its windows: the window font's codes */
                int code = jp_window_code(t);
                if (code < 0 || !JP_WIN[code] || !font_rows(t, rows)) continue;
                ch = JP_WIN[code];
                ch2 = JP_WIN2[code];
            } else if (t >= CANVAS_LO && t < CANVAS_HI) {        /* dialogue: an 8x16 cell */
                if (((t - CANVAS_LO) & 1) || !dlg_ready || y + 16 > h) continue;
                if (!font_rows(t, rows) || !font_rows(t + 1, rows + 8)) continue;
                for (int c = 0; c < 128; c++)
                    if (!memcmp(dlg_bitmap[c], rows, 16)) { ch = dlg_char[c]; code = c; break; }
                ch_h = 16;
            } else {
                code = t >= WIN_FONT_A && t < WIN_FONT_A + 128 ? t - WIN_FONT_A
                     : t > WIN_FONT_B && t <= 0x7FF ? t - WIN_FONT_B : -1;
                if (code < 0 || !win_char[code] || !font_rows(t, rows)) continue;
                ch = win_char[code];
            }
            if (!ch) continue;
            Cell *c = &cells[ncells++];
            c->x = x; c->y = y; c->w = ch_w; c->h = ch_h; c->ch = ch; c->ch2 = ch2; c->pal = (uint8_t)(e >> 13 & 3);
            c->code = (uint8_t)(code < 0 ? 0xFF : code);
        }
    }
    if (jp) jp_window_marks(lines, w);
    else npatches = 0;
}

/* a cell of the dialogue canvas (its upper tile): the character drawn in it */
int hdtext_canvas_char(int tile, uint32_t *cp) {
    uint8_t rows[16];
    if (!dlg_char[1]) build_tables();
    load_dialogue_font();
    if (!dlg_ready || tile < CANVAS_LO || tile + 1 >= CANVAS_HI || ((tile - CANVAS_LO) & 1)) return 0;
    if (!font_rows(tile, rows) || !font_rows(tile + 1, rows + 8)) return 0;
    for (int c = 0; c < 128; c++)
        if (!memcmp(dlg_bitmap[c], rows, 16)) { *cp = dlg_char[c]; return 1; }
    return 0;
}

/* the dialogue on screen, as letters and digits only, lower case, in
 * reading order (for scenevox.c: which page of the script this is) */
int hdtext_dialogue_key(const VdpLine *lines, int w, int h, char *out, int n) {
    if (!dlg_char[1]) build_tables();                       /* the modern text may be off (no font) */
    find_cells(lines, w, h);
    int k = 0;
    for (int i = 0; i < ncells && k < n - 1; i++) {             /* cells come out row by row, left to right */
            const Cell *c = &cells[i];
            if (c->h != 16) continue;
            uint32_t ch = c->ch;
            if (ch >= 'A' && ch <= 'Z') ch += 32;
            if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) out[k++] = (char)ch;
        }
    out[k] = 0;
    return k;
}

/* The dialogue's portrait: 6 x 6 tiles from $55C in plane A (TextAction's portrait: the art to $55C, the cells
 * in order). Where one of the party's is up, the game's larger picture of them -- the Status page's 80 x 80,
 * the same face drawn finer -- goes over it, in the same 48 x 48 and in the colours loaded now (PsiLok,
 * 2026-11-22: "We could use those higher quality sprites for dialogue"). Anyone else's portrait (the game has
 * no larger one of them), and Alys's wounded one, stay the game's. */
#define FACE_TILE 0x55C
static int find_portrait(const VdpLine *lines, int w, int h, int *px, int *py) {
    for (int y = 0; y + 48 <= h; y += 1) {
        const VdpLine *l = &lines[y];
        for (int x = 0; x + 48 <= w; x++) {
            if (l->plane_a_txy[x] || l->win_in[x] || (l->plane_a_tile[x] & 0x7FF) != FACE_TILE) continue;
            if ((lines[y + 40].plane_a_tile[x + 40] & 0x7FF) != FACE_TILE + 35 || lines[y + 40].win_in[x + 40]) continue;
            *px = x;
            *py = y;
            return 1;
        }
    }
    return 0;
}

static int face_who(const VdpLine *lines, int w, int h, int *px, int *py) {
    if (!find_portrait(lines, w, h, px, py)) return -1;
    return romart_portrait_who(&vdp.vram[FACE_TILE * 32]);
}

static void draw_face(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int S) {
    static uint8_t *index[11][8];                        /* (a mod's picture may have up to 8 frames that play) */
    static int8_t ready[11][8];
    static unsigned made;
    int fx, fy, who = face_who(lines, w, h, &fx, &fy);
    if (who < 0) return;
    if (made != spritemod_generation()) { made = spritemod_generation(); memset(ready, 0, sizeof ready); }   /* a mod may have its own */
    int fr = spritemod_still_now('P', who);
    if (fr < 0 || fr > 7) fr = 0;
    if (!ready[who][fr]) {
        if (!index[who][fr]) index[who][fr] = malloc(ROMART_PROFILE * ROMART_PROFILE);
        ready[who][fr] = index[who][fr] && romart_profile_index(who, fr, index[who][fr]) ? 1 : -1;
    }
    if (ready[who][fr] < 0) return;
    const uint8_t *src = index[who][fr];
    int P = ROMART_PROFILE;                              /* the picture's side: the game's 80, or a mod's finer one */
    const uint8_t *fine = romart_profile_fine(who, fr, &P);
    if (fine) src = fine; else P = ROMART_PROFILE;
    float rgb[256][3] = {{0}};
    for (int i = 0; i < 16; i++) {                       /* palette line 2, as it stands */
        uint32_t c = vdp_color(32 + i);
        rgb[i][0] = (float)(c >> 16 & 255); rgb[i][1] = (float)(c >> 8 & 255); rgb[i][2] = (float)(c & 255);
    }
    int ncols = 0;
    const SpritemodColour *cols = spritemod_still_colours('P', who, &ncols);
    for (int i = 0; i < ncols; i++) {                    /* a mod's own colours (32 and up), as their anchors stand */
        uint32_t c = spritemod_colour_now(&cols[i], vdp_color(32 + (cols[i].anchor & 15)));
        rgb[32 + i][0] = (float)(c >> 16 & 255); rgb[32 + i][1] = (float)(c >> 8 & 255); rgb[32 + i][2] = (float)(c & 255);
    }
    int n = 48 * S;
    float k = (float)n / (float)P;                       /* output pixels to one of the picture's */
    for (int y = 0; y < n; y++) {
        const VdpLine *l = &lines[fy + y / S];
        uint32_t *o = out + (size_t)(fy * S + y) * (size_t)stride + (size_t)(fx * S);
        float fv = ((float)y + 0.5f) / k - 0.5f;
        int v0 = (int)floorf(fv);
        float tv = (fv - (float)v0 - 0.5f) * k + 0.5f;
        tv = tv < 0.0f ? 0.0f : tv > 1.0f ? 1.0f : tv;
        int va = v0 < 0 ? 0 : v0, vb = v0 + 1 >= P ? P - 1 : v0 + 1;
        for (int x = 0; x < n; x++) {
            if (l->sprite[fx + x / S] & 0x80) continue;                  /* (a sprite in front of it stays there) */
            float fu = ((float)x + 0.5f) / k - 0.5f;
            int u0 = (int)floorf(fu);
            float tu = (fu - (float)u0 - 0.5f) * k + 0.5f;               /* even pixels: only their edges shared */
            tu = tu < 0.0f ? 0.0f : tu > 1.0f ? 1.0f : tu;
            int ua = u0 < 0 ? 0 : u0, ub = u0 + 1 >= P ? P - 1 : u0 + 1;
            const float *c00 = rgb[src[va * P + ua]], *c10 = rgb[src[va * P + ub]];
            const float *c01 = rgb[src[vb * P + ua]], *c11 = rgb[src[vb * P + ub]];
            float w00 = (1.0f - tu) * (1.0f - tv), w10 = tu * (1.0f - tv), w01 = (1.0f - tu) * tv, w11 = tu * tv;
            int r = (int)(c00[0] * w00 + c10[0] * w10 + c01[0] * w01 + c11[0] * w11 + 0.5f);
            int g = (int)(c00[1] * w00 + c10[1] * w10 + c01[1] * w01 + c11[1] * w11 + 0.5f);
            int b = (int)(c00[2] * w00 + c10[2] * w10 + c01[2] * w01 + c11[2] * w11 + 0.5f);
            o[x] = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
        }
    }
}

/* ------------------------------------------------------------------ captions
 * The words the game sets straight over a picture (RunText2: the opening's, the ones over a few scenes, the name of
 * where a flight goes, the credits): 32 letters of the dialogue's font in a row of plane A, each two tiles one under
 * the other, the tiles in order, colour $F on nothing. Modern text leaves them the game's. Where a translation has
 * words for one (translate.h), its cells are left out of the picture and the words are drawn in its place, in its
 * colour as it stands, so they come and go as the game has it. */
#define CAPTIONS  24
#define CAP_CELLS 32
typedef struct { uint16_t entry; int r, c, from, to, mid; char words[256]; } Caption;   /* columns from..to - 1 of the 32 */
static Caption captions[CAPTIONS];
static int ncaptions;
static VdpCellArt cap_art[64 * 32];

/* tiles t and t + 1 as a letter of the font (or a blank); 0: they are none */
static int caption_char(int t, uint32_t *ch) {
    const uint8_t *p = &vdp.vram[t * 32];
    uint8_t rows[16];
    for (int r = 0; r < 16; r++) {
        uint8_t bits = 0;
        for (int b = 0; b < 4; b++) {
            uint8_t hi = p[r * 4 + b] >> 4, lo = p[r * 4 + b] & 15;
            if ((hi && hi != 15) || (lo && lo != 15)) return 0;
            bits = (uint8_t)(bits << 2 | (hi == 15) << 1 | (lo == 15));
        }
        rows[r] = bits;
    }
    for (int c = 0; c < 128; c++)
        if (!memcmp(dlg_bitmap[c], rows, 16)) { *ch = dlg_char[c]; return *ch != 0; }
    return 0;
}

static int put_utf8(char *o, uint32_t c);
static uint16_t cell_entry(int r, int c) { return vdp_plane_entry(0, (c & 63) * 8, (r & 31) * 8); }

static uint32_t text_clock;
void hdtext_captions_frame(void) {
    text_clock++;                        /* (the dialogue's letters roll in by it) */
    static const uint8_t nothing[64];
    int wc, hc, hidden = 0;
    ncaptions = 0;
    if (vdp_plane_a_art == cap_art) vdp_plane_a_art = NULL;
    if (!enabled || !translate_lines() || vdp_plane_a_art || !(vdp.reg[1] & 0x40)) return;
    vdp_plane_cells(&wc, &hc);
    load_dialogue_font();
    if (wc != 64 || hc != 32 || !dlg_ready) return;
    for (int r = 0; r < 32; r++)
        for (int c = 0; c < 64; c++) {
            uint16_t e = cell_entry(r, c);
            int t = e & 0x7FF, i, letters = 0, was = ncaptions, known = 1, parts = 0;
            if ((e & 0x1800) || !t || t + 2 * CAP_CELLS > CANVAS_HI) continue;
            if (cell_entry(r + 1, c) != e + 1 || cell_entry(r, c + 1) != e + 2) continue;
            for (i = 1; i < CAP_CELLS; i++)
                if (cell_entry(r, c + i) != e + 2 * i || cell_entry(r + 1, c + i) != e + 2 * i + 1) break;
            if (i < CAP_CELLS) continue;
            uint32_t ch[CAP_CELLS];
            for (i = 0; i < CAP_CELLS && caption_char(t + 2 * i, &ch[i]); i++) letters += ch[i] != ' ';
            if (i < CAP_CELLS || letters < 2) continue;
            for (i = 0; i < CAP_CELLS && known;) {               /* its words, parted where two blanks are */
                while (i < CAP_CELLS && ch[i] == ' ') i++;
                if (i >= CAP_CELLS) break;
                int end = i, n = 0;
                for (int j = i, gap = 0; j < CAP_CELLS && gap < 2; j++) {
                    if (ch[j] == ' ') gap++;
                    else { gap = 0; end = j + 1; }
                }
                char s[CAP_CELLS * 3 + 1];
                for (int j = i; j < end; j++) n += put_utf8(s + n, ch[j]);
                s[n] = 0;
                const char *words = translate_caption(s);
                if (!words || ncaptions == CAPTIONS) known = 0;
                else {
                    Caption *q = &captions[ncaptions++];
                    q->entry = e;
                    q->r = r;
                    q->c = c;
                    q->from = i;
                    q->to = end;
                    q->mid = !parts++ && i > 1 && abs(i - (CAP_CELLS - end)) < 4;   /* (set in the middle of the row by its blanks) */
                    snprintf(q->words, sizeof q->words, "%s", words);
                }
                i = end;
            }
            if (!known || ncaptions == was) { ncaptions = was; continue; }
            if (!hidden++) memset(cap_art, 0, sizeof cap_art);
            for (i = 0; i < 2 * CAP_CELLS; i++) cap_art[((r + (i & 1)) & 31) * 64 + ((c + i / 2) & 63)].px = nothing;
        }
    if (hidden) vdp_plane_a_art = cap_art;
}

/* where a caption's first cell is in the picture (it may be partly off it); 0: none of it is */
static int caption_at(int w, int h, const Caption *q, int *x0, int *y0) {
    int px, py;
    vdp_plane_xy(0, 0, 0, &px, &py);
    *x0 = (q->c * 8 - px) & 511;
    *y0 = (q->r * 8 - py) & 255;
    if (*x0 >= 512 - CAP_CELLS * 8) *x0 -= 512;
    if (*y0 > 256 - 16) *y0 -= 256;
    *x0 -= vdp_view_x0;
    return *x0 < w && *y0 < h;
}

/* ---- a face of our own in place of the game's letters (hdtext.h: a font mod) */
#define FACE_GLYPHS 128
static uint8_t *face_dlg, *face_win;     /* 128 x 16 and 128 x 8 bytes, a row to a byte */

void hdtext_face_clear(void) {
    free(face_dlg);
    free(face_win);
    face_dlg = face_win = NULL;
}

int hdtext_face_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char magic[16] = {0};
    int fw = 0, fh = 0, count = 0, ok = fgets(magic, sizeof magic, f) != NULL && !strncmp(magic, "PSIVFONT1", 9);
    ok = ok && fscanf(f, "%d %d %d", &fw, &fh, &count) == 3 && fgetc(f) == '\n'
         && fw == 8 && (fh == 8 || fh == 16) && count == FACE_GLYPHS;
    uint8_t *px = ok ? malloc((size_t)count * (size_t)fh) : NULL;
    ok = px && fread(px, 1, (size_t)count * (size_t)fh, f) == (size_t)count * (size_t)fh;
    fclose(f);
    if (!ok) { free(px); return 0; }
    uint8_t **slot = fh == 16 ? &face_dlg : &face_win;
    free(*slot);
    *slot = px;
    return 1;
}

int hdtext_face_on(void) { return (face_dlg || face_win) && !enabled; }
int hdtext_showing(void) { return enabled || hdtext_face_on(); }

/* The game's letters in the face's shapes: where the game put them, in the colours it drew them ($F the letter
 * on $E), and never over a sprite the game drew on top. */
static void draw_letters(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int S) {
    find_cells(lines, w, h);
    for (int i = 0; i < ncells; i++) {
        const Cell *c = &cells[i];
        const uint8_t *g = c->code == 0xFF || c->w != 8 ? NULL
                         : c->h == 16 ? (face_dlg ? face_dlg + (size_t)c->code * 16 : NULL)
                         : c->h == 8 ? (face_win ? face_win + (size_t)c->code * 8 : NULL) : NULL;
        if (!g) continue;
        uint32_t fg = vdp_color(c->pal * 16 + 15), bg = vdp_color(c->pal * 16 + 14);
        for (int y = 0; y < c->h && c->y + y < h; y++)
            for (int x = 0; x < 8 && c->x + x < w; x++) {
                if (lines[c->y + y].sprite[c->x + x] & 0x80) continue;     /* something of the game's on top */
                uint32_t col = (g[y] >> (7 - x) & 1) ? fg : bg;
                for (int yy = 0; yy < S; yy++)
                    for (int xx = 0; xx < S; xx++)
                        out[(size_t)((c->y + y) * S + yy) * (size_t)stride + (size_t)((c->x + x) * S + xx)] = col;
            }
    }
}

int hdtext_has_text(const VdpLine *lines, int w, int h) {
    if (hdtext_face_on()) { find_cells(lines, w, h); return ncells > 0; }
    if (!enabled) return 0;
    if (ncaptions) return 1;
    find_cells(lines, w, h);
    for (int i = 0; i < ncells; i++)
        if (cells[i].ch != ' ' && cells[i].ch != 0x3000) return 1;
    int fx, fy;
    return face_who(lines, w, h, &fx, &fy) >= 0;         /* (a portrait up before its first letter) */
}

/* ------------------------------------------------------------------ glyphs */
typedef struct { uint32_t cp; int key; unsigned char *bmp; int w, h, xoff, yoff; } Glyph;
#define GLYPHS 2048
static Glyph glyphs[GLYPHS];
static int nglyphs;

static void glyphs_forget(void) {
    said_forget();
    for (int k = 0; k < GLYPHS; k++) { stbtt_FreeBitmap(glyphs[k].bmp, NULL); glyphs[k].bmp = NULL; }
    nglyphs = 0;
}

static const Glyph *glyph(uint32_t cp, float scale) {
    int key = (int)lrintf(scale * 1000000.0f) ^ (bold_now ? 0x20000000 : bold_fake ? 0x10000000 : 0);
    unsigned slot = (cp * 2654435761u ^ (unsigned)key) % GLYPHS;
    for (int i = 0; i < GLYPHS; i++, slot = (slot + 1) % GLYPHS) {
        Glyph *g = &glyphs[slot];
        if (g->bmp && g->cp == cp && g->key == key) return g;
        if (!g->bmp) {
            if (nglyphs > GLYPHS * 3 / 4) {                       /* full: start over */
                glyphs_forget();
                return glyph(cp, scale);
            }
            float cap;
            const stbtt_fontinfo *f = font_of(cp, &cap);
            float sc = scale * cap_units / cap;              /* (as tall as the first font's) */
            g->bmp = stbtt_GetCodepointBitmap(f, sc, sc, (int)cp, &g->w, &g->h, &g->xoff, &g->yoff);
            if (g->bmp && bold_fake && g->w > 0 && g->h > 0) {    /* no bold face: each row spread to the right */
                int d = (int)lrintf(scale * cap_units * 0.07f);
                if (d < 1) d = 1;
                unsigned char *wide = (unsigned char *)malloc((size_t)(g->w + d) * (size_t)g->h);
                if (wide) {
                    for (int y = 0; y < g->h; y++)
                        for (int x = 0; x < g->w + d; x++) {
                            unsigned char m = 0;
                            for (int k = 0; k <= d; k++)
                                if (x - k >= 0 && x - k < g->w && g->bmp[y * g->w + x - k] > m) m = g->bmp[y * g->w + x - k];
                            wide[y * (g->w + d) + x] = m;
                        }
                    stbtt_FreeBitmap(g->bmp, NULL);
                    g->bmp = wide;
                    g->w += d;
                }
            }
            if (!g->bmp) g->bmp = (unsigned char *)calloc(1, 1);  /* blank (space) */
            g->cp = cp; g->key = key;
            nglyphs++;
            return g;
        }
    }
    return NULL;
}

/* Straight alpha (the port's own overlays, drawn into a transparent buffer):
 * colour c at opacity a (0-255) over d, keeping d's own opacity in mind */
static int straight_alpha;
void hdtext_set_straight_alpha(int on) { straight_alpha = on; }

uint32_t hdtext_over(uint32_t d, uint32_t c, int a) {
    int da = (int)(d >> 24);
    if (a >= 255 || da == 0) return (uint32_t)(a > 255 ? 255 : a) << 24 | (c & 0xFFFFFF);
    if (da == 255) {                                              /* (the same, both sides through 255) */
        unsigned A = (unsigned)a, B = 255u - A;
        return 0xFF000000u | ((c >> 16 & 255) * A + (d >> 16 & 255) * B) / 255u << 16
               | ((c >> 8 & 255) * A + (d >> 8 & 255) * B) / 255u << 8 | ((c & 255) * A + (d & 255) * B) / 255u;
    }
    int oa = a * 255 + da * (255 - a);                            /* the result's opacity, x255 */
    int wd = da * (255 - a);
    int r = ((int)(c >> 16 & 255) * a * 255 + (int)(d >> 16 & 255) * wd) / oa;
    int g = ((int)(c >> 8 & 255) * a * 255 + (int)(d >> 8 & 255) * wd) / oa;
    int b = ((int)(c & 255) * a * 255 + (int)(d & 255) * wd) / oa;
    return (uint32_t)(oa / 255) << 24 | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

/* The tiles of an overlay that are drawn into (hdtext_track; the shapes tell of theirs too: uikit.c) */
static struct { const uint32_t *px; size_t w, h; uint8_t *tiles; } into;
void hdtext_track(const uint32_t *px, int w, int h, uint8_t *tiles) {
    into.px = tiles ? px : NULL;
    into.w = (size_t)w;
    into.h = (size_t)h;
    into.tiles = tiles;
}
void hdtext_touched(const uint32_t *px, int stride, int x0, int y0, int x1, int y1) {
    if (!into.px || x1 <= x0 || y1 <= y0) return;
    uintptr_t at = (uintptr_t)(px + (ptrdiff_t)y0 * stride + x0), base = (uintptr_t)into.px;    /* (a canvas may begin some way in) */
    if (at < base || at >= base + into.w * into.h * 4) return;     /* (another picture) */
    size_t off = (at - base) / 4, X = off % into.w, Y = off / into.w, row = (into.w + TRACK_W - 1) / TRACK_W;
    size_t X1 = X + (size_t)(x1 - x0) - 1, Y1 = Y + (size_t)(y1 - y0) - 1;
    if (X1 >= into.w) X1 = into.w - 1;
    if (Y1 >= into.h) Y1 = into.h - 1;
    for (size_t r = Y / TRACK_H; r <= Y1 / TRACK_H; r++) memset(into.tiles + r * row + X / TRACK_W, 1, X1 / TRACK_W - X / TRACK_W + 1);
}

/* glyph alpha over the image in the text colour, kept inside the clip box
 * and off pixels a high-priority sprite covers (cursors over menus) */
static int behind;                           /* a caption's letters: 1 behind the window, 2 behind plane B's front cells too */
static void blit(const VdpLine *lines, int h, uint32_t *out, int stride, int scale, const Glyph *g, float pen_x,
                 float base_y, uint32_t fg, int cx0, int cy0, int cx1, int cy1) {
    int ox = (int)lrintf(pen_x) + g->xoff, oy = (int)lrintf(base_y) + g->yoff;
    int fr = (int)(fg >> 16 & 255), fgc = (int)(fg >> 8 & 255), fb = (int)(fg & 255);
    int fa = fg >> 24 ? (int)(fg >> 24) : 255;                   /* top byte: opacity (0 = opaque) */
    if (cx0 < 0) cx0 = 0;                                        /* (the clip box may reach past the picture's edge) */
    if (cy0 < 0) cy0 = 0;
    if (!lines) hdtext_touched(out, stride, ox < cx0 ? cx0 : ox, oy < cy0 ? cy0 : oy, ox + g->w > cx1 ? cx1 : ox + g->w, oy + g->h > cy1 ? cy1 : oy + g->h);
    for (int y = 0; y < g->h; y++) {
        int Y = oy + y;
        if (Y < cy0 || Y >= cy1 || (lines && Y / scale >= h)) continue;
        const VdpLine *l = lines ? &lines[Y / scale] : NULL;
        int Xa = ox < cx0 ? cx0 : ox, Xb = ox + g->w > cx1 ? cx1 : ox + g->w, whole = !straight_alpha && !behind;
        for (int x = Xa / scale; l && whole && x * scale < Xb; x++) whole = !(l->sprite[x] & 0x80);
        if (whole) {                                             /* (nothing before it in this row, nearly always) */
            if (Xb > Xa) row_cover(&out[(size_t)Y * (size_t)stride + (size_t)Xa], &g->bmp[y * g->w + Xa - ox], Xb - Xa, fg & 0xFFFFFF, fa);
            continue;
        }
        for (int x = 0; x < g->w; x++) {
            int X = ox + x, a = g->bmp[y * g->w + x] * fa / 255;
            if (!a || X < cx0 || X >= cx1 || (l && (l->sprite[X / scale] & 0x80))) continue;
            if (behind && l && (l->win_in[X / scale] || (behind == 2 && (l->plane_b[X / scale] & 0x80)))) continue;
            uint32_t *d = &out[(size_t)Y * (size_t)stride + (size_t)X];
            if (straight_alpha) { *d = hdtext_over(*d, fg, a); continue; }
            int r = (int)(*d >> 16 & 255), gg = (int)(*d >> 8 & 255), b = (int)(*d & 255);
            r += (fr - r) * a / 255; gg += (fgc - gg) * a / 255; b += (fb - b) * a / 255;
            *d = 0xFF000000u | (uint32_t)r << 16 | (uint32_t)gg << 8 | (uint32_t)b;
        }
    }
}

static int numeric(uint32_t c) { return (c >= '0' && c <= '9') || c == ' ' || c == ':' || c == '/' || c == '-'; }
static int digit(uint32_t c) { return c >= '0' && c <= '9'; }

/* cells a..b-1 as a number: laid out naturally and right-aligned to its last
 * cell, as the game aligns numbers, so columns still line up */
static void draw_cells(const VdpLine *lines, int h, uint32_t *out, int stride, int S, int a, int b, float sc,
                       float base_y, uint32_t fg, int rx0, int ry0, int rx1, int clip_y1) {
    while (b > a && cells[b - 1].ch == ' ') b--;
    while (a < b && cells[a].ch == ' ') a++;
    if (b <= a) return;
    float width = 0;
    for (int k = a; k < b; k++) {
        int adv;
        adv = font_adv(&font, cells[k].ch);
        width += (float)adv * sc;
    }
    float pen = (float)((cells[b - 1].x + 8) * S) - 0.5f * (float)S - width;
    for (int k = a; k < b; k++) {
        int adv;
        adv = font_adv(&font, cells[k].ch);
        if (cells[k].ch != ' ') {
            const Glyph *g = glyph(cells[k].ch, sc);
            if (g) blit(lines, h, out, stride, S, g, pen, base_y, fg, rx0, ry0, rx1, clip_y1);
        }
        pen += (float)adv * sc;
    }
}

/* The dialogue's letters rolling in (hdtext_set_roll; PsiLok, 2026-12-05: "could the text possibly animate better and
 * the game text rolls in the dialogue box?"): a letter the game has just typed comes up from under its line and out
 * of nothing, in place ROLL_FRAMES frames later. By cell, as the game's own typing fills them: when each took the
 * letter it holds (a cell not drawn the frame before starts again). The clock: a tick a game frame
 * (hdtext_captions_frame). */
#define ROLL_FRAMES 9u
#define ROLL_RISE   0.60f               /* how far it comes up: this much of a capital's height */
#define ROLL_COLS   96
#define ROLL_ROWS   40
static int roll_on;
static struct { uint32_t ch, born, last; } roll_cell[ROLL_ROWS][ROLL_COLS];
void hdtext_set_roll(int on) { roll_on = on; }
/* how far in a dialogue cell's letter is: just typed, a little over 0; 1 in place */
static float roll_of(const Cell *c) {
    unsigned cx = (unsigned)c->x / 8u, cy = (unsigned)c->y / 8u;
    if (!roll_on || c->x < 0 || c->y < 0 || cx >= ROLL_COLS || cy >= ROLL_ROWS) return 1.0f;
    uint32_t *ch = &roll_cell[cy][cx].ch, *born = &roll_cell[cy][cx].born, *last = &roll_cell[cy][cx].last;
    if (*ch != c->ch || text_clock - *last > 1u) { *ch = c->ch; *born = text_clock; }
    *last = text_clock;
    uint32_t age = text_clock - *born + 1u;
    return age >= ROLL_FRAMES ? 1.0f : (float)age / (float)ROLL_FRAMES;
}

/* cells a..b-1 as text flowing from the first one, set closer only where it would pass x1 (0: the end of its own cells).
 * The dialogue's has its whole line: held to its own cells a word of wide letters ("Hmmph,") had them touching, and
 * the letters shifted as each one more was typed */
static void draw_words(const VdpLine *lines, int h, uint32_t *out, int stride, int S, int a, int b, int x1, float sc,
                       float base_y, uint32_t fg, int ry0, int clip_y1) {
    while (b > a && cells[b - 1].ch == ' ') b--;                 /* trailing spaces don't count */
    if (b <= a) return;
    int x0 = cells[a].x * S;
    if (!x1) x1 = (cells[b - 1].x + 8) * S;
    float width = 0;
    for (int k = a; k < b; k++) {
        int adv;
        adv = font_adv(&font, cells[k].ch);
        width += (float)adv * sc;
        if (k + 1 < b) width += (float)font_kern(&font, cells[k].ch, cells[k + 1].ch) * sc;
    }
    float room = (float)(x1 - x0) - 0.5f * (float)S;
    float squeeze = width > room && width > 0 ? room / width : 1.0f;
    float pen = (float)x0 + 0.5f * (float)S;
    for (int k = a; k < b; k++) {
        int adv;
        adv = font_adv(&font, cells[k].ch);
        if (cells[k].ch != ' ') {
            const Glyph *g = glyph(cells[k].ch, sc);
            float u = cells[k].h == 16 ? roll_of(&cells[k]) : 1.0f;       /* (the dialogue's: rolling in) */
            if (g && u < 1.0f) {
                float e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u), al = u * 1.5f;
                uint32_t dim = (fg & 0xFFFFFFu) | (uint32_t)(al >= 1.0f ? 255 : 1 + (int)(al * 254.0f)) << 24;
                blit(lines, h, out, stride, S, g, pen, base_y + (1.0f - e) * ROLL_RISE * sc * cap_units, dim, x0 - S, ry0, x1 + S, clip_y1);
            } else if (g) blit(lines, h, out, stride, S, g, pen, base_y, fg, x0 - S, ry0, x1 + S, clip_y1);
        }
        float step = (float)adv * sc;
        if (k + 1 < b) step += (float)font_kern(&font, cells[k].ch, cells[k + 1].ch) * sc;
        pen += step * squeeze;
    }
}

/* ------------------------------------------------------------------ a translation's words (translate.h) */
static uint32_t next_codepoint(const char **p);
static float advance(uint32_t cp, float sc);

/* cells a..b-1 of the Japanese cartridge's dialogue: each letter in its own 16 x 16 cell, in the middle of it, as the
 * game sets them */
static void draw_cjk(const VdpLine *lines, int h, uint32_t *out, int stride, int S, int a, int b, float sc,
                     float base_y, uint32_t fg, int ry0, int clip_y1) {
    for (int k = a; k < b; k++) {
        uint32_t cp = cells[k].ch;
        if (cp == ' ' || cp == 0x3000) continue;
        float x0 = (float)(cells[k].x * S), room = (float)(cells[k].w * S);
        if (cells[k].ch2) {                                     /* two in one cell (ォー): each in half of it, smaller */
            for (int q = 0; q < 2; q++) {
                uint32_t c2 = q ? cells[k].ch2 : cp;
                const Glyph *g2 = glyph(c2, sc * 0.6f);
                if (g2) blit(lines, h, out, stride, S, g2, x0 + room * (float)q / 2.0f + (room / 2.0f - advance(c2, sc * 0.6f)) / 2.0f,
                             base_y, fg, cells[k].x * S - S, ry0, (cells[k].x + cells[k].w) * S + S, clip_y1);
            }
            continue;
        }
        const Glyph *g = glyph(cp, sc);
        if (!g) continue;
        float pen = x0 + (room - advance(cp, sc)) / 2.0f;
        blit(lines, h, out, stride, S, g, pen, base_y, fg, cells[k].x * S - S, ry0, (cells[k].x + cells[k].w) * S + S, clip_y1);
    }
}

static float advance(uint32_t cp, float sc) {                /* sc: the first font's, as glyph()'s */
    float cap;
    const stbtt_fontinfo *f = font_of(cp, &cap);
    int adv;
    adv = font_adv(f, cp);
    return (float)adv * sc * cap_units / cap;
}

/* may a line break after this character? (Chinese, Japanese, Korean: anywhere) */
static int wide(uint32_t c) { return (c >= 0x2E80 && c < 0xD7A4) || (c >= 0xF900 && c < 0xFB00) || (c >= 0xFF00 && c < 0xFFE0); }

#define TL_MAX 6
typedef struct { const char *s, *e; float width; } TLine;

/* the words broken into lines of at most `room`: how many (TL_MAX + 1: too many) */
static int tr_lines(const char *t, float room, float sc, TLine *l) {
    int n = 0;
    while (*t) {
        const char *end = strchr(t, '\n'), *s = t;
        if (!end) end = t + strlen(t);
        do {
            const char *c = s, *brk = NULL;
            float x = 0, at = 0;
            while (c < end) {
                const char *from = c;
                uint32_t cp = next_codepoint(&c);
                float a = advance(cp, sc);
                if (x + a > room && from > s && cp != ' ') { c = from; break; }
                x += a;
                if (cp == ' ') { brk = c; at = x - a; }
                else if (wide(cp)) { brk = c; at = x; }
            }
            if (c < end && brk) { c = brk; x = at; }
            if (n >= TL_MAX) return TL_MAX + 1;
            l[n].s = s;
            l[n].e = c;
            l[n++].width = x;
            s = c;
            while (s < end && *s == ' ') s++;
        } while (s < end);
        t = *end ? end + 1 : end;
    }
    return n;
}

static void translation_words(const VdpLine *lines, int h, uint32_t *out, int stride, int S, float x0, float y0, float x1, float y1,
                              float cap_px, float base1, float pitch, uint32_t fg);
void hdtext_translation(const VdpLine *lines, int h, uint32_t *out, int stride, int S, float x0, float y0, float x1, float y1,
                        float cap_px, float base1, float pitch, uint32_t fg) {
    bold_begin();
    translation_words(lines, h, out, stride, S, x0, y0, x1, y1, cap_px, base1, pitch, fg);
    bold_end();
}
static void translation_words(const VdpLine *lines, int h, uint32_t *out, int stride, int S, float x0, float y0, float x1, float y1,
                              float cap_px, float base1, float pitch, uint32_t fg) {
    const char *t = translate_text();
    TLine l[TL_MAX];
    float room = x1 - x0, cap = cap_px;
    int n = 0, left = translate_shown();
    for (float k = 1.0f;; k -= 0.04f) {                      /* smaller only as far as it must: two lines, then three, then four */
        int fit = k > 0.70f ? 2 : k > 0.52f ? 3 : 4;
        cap = cap_px * k;
        n = tr_lines(t, room / 0.9f, cap / cap_units, l);    /* (a little over: set closer, not broken) */
        if (n > fit && k > 0.5f) continue;
        if (n > 2) {
            pitch = (y1 - y0) / (float)n;
            base1 = y0 + pitch * 0.80f;
        }
        break;
    }
    if (n > 4) n = 4;
    float sc = cap / cap_units;
    for (int i = 0; i < n && left > 0; i++) {
        float q = l[i].width > room ? room / l[i].width : 1.0f, pen = x0, base = base1 + pitch * (float)i;
        for (const char *c = l[i].s; c < l[i].e && left > 0; left--) {
            uint32_t cp = next_codepoint(&c);
            if (cp != ' ') {
                const Glyph *g = glyph(cp, sc);
                if (g) blit(lines, h, out, stride, S, g, pen, base, fg, (int)x0 - S, (int)y0 - S, (int)x1 + S, (int)y1 + S);
            }
            pen += advance(cp, sc) * q;
        }
        if (i + 1 < n) left -= (int)(l[i + 1].s > l[i].e);   /* (the line's end counts as one) */
    }
}

/* Cells a..b-1 of a window, where a translation has words for any of it: its columns (parted by two blanks) each from
 * where it stands, in the room up to the next; 0 if it has none. */
static int put_utf8(char *o, uint32_t c) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63));
    return 3;
}

static int draw_known(const VdpLine *lines, int h, uint32_t *out, int stride, int S, int a, int b, float sc, float base_y,
                      uint32_t fg, int ry0, int clip_y1) {
    struct { int from, to; char text[160]; int known; } part[12];
    int n = 0, known = 0;
    for (int i = a; i < b && n < 12;) {
        while (i < b && cells[i].ch == ' ') i++;
        if (i >= b) break;
        int e = i, k = 0;
        char s[200];
        for (int j = i, gap = 0; j < b && gap < 2; j++) {
            if (cells[j].ch == ' ') gap++;
            else { gap = 0; e = j + 1; }
        }
        for (int j = i; j < e && k < 190; j++) k += put_utf8(s + k, cells[j].ch);
        s[k] = 0;
        part[n].from = i;
        part[n].to = e;
        part[n].known = translate_phrase(s, part[n].text, sizeof part[n].text);
        known |= part[n].known;
        n++;
        i = e;
    }
    if (!known) return 0;
    for (int i = 0; i < n; i++) {
        int x0 = cells[part[i].from].x * S, end = i + 1 < n ? (cells[part[i + 1].from].x - 4) * S : (cells[b - 1].x + 8) * S;
        if (!part[i].known) {
            draw_words(lines, h, out, stride, S, part[i].from, part[i].to, cells[a].h == 16 ? end : 0, sc, base_y, fg, ry0, clip_y1);
            continue;
        }
        float room = (float)(end - x0) - 0.5f * (float)S, width = 0, k = 1.0f, q = 1.0f;
        for (const char *p = part[i].text; *p;) width += advance(next_codepoint(&p), sc);
        if (width > room) { k = room / width > 0.7f ? room / width : 0.7f; q = width * k > room ? room / (width * k) : 1.0f; }
        float pen = (float)x0 + 0.5f * (float)S;
        for (const char *p = part[i].text; *p;) {
            uint32_t cp = next_codepoint(&p);
            const Glyph *g = cp != ' ' ? glyph(cp, sc * k) : NULL;
            if (g) blit(lines, h, out, stride, S, g, pen, base_y, fg, x0 - S, ry0, end + S, clip_y1);
            pen += advance(cp, sc * k) * q;
        }
    }
    return 1;
}

static void draw_captions(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int S) {
    for (int i = 0; i < ncaptions; i++) {
        const Caption *q = &captions[i];
        int x0, y0;
        if (!caption_at(w, h, q, &x0, &y0)) continue;
        float sc = 10.0f * (float)S / cap_units, width = 0, k = 1.0f;
        float left = ((float)(x0 + q->from * 8) + 0.5f) * (float)S, right = (float)((x0 + CAP_CELLS * 8 < w ? x0 + CAP_CELLS * 8 : w) * S);
        for (int j = 0; j < ncaptions; j++)                      /* another part of the row begins before that */
            if (captions[j].r == q->r && captions[j].c == q->c && captions[j].from >= q->to && (float)((x0 + captions[j].from * 8 - 8) * S) < right)
                right = (float)((x0 + captions[j].from * 8 - 8) * S);
        if (q->mid) { left = (float)(x0 > 0 ? x0 * S : 0); }
        for (const char *p = q->words; *p;) width += advance(next_codepoint(&p), sc);
        if (width > right - left) k = (right - left) / width > 0.6f ? (right - left) / width : 0.6f;
        float pen = q->mid ? ((float)(x0 + (q->from + q->to) * 4) * (float)S) - width * k / 2 : left;
        float base = (float)(y0 + 13) * (float)S;
        uint32_t fg = vdp_color((q->entry >> 13 & 3) * 16 + 15);
        behind = q->entry & 0x8000 ? 1 : 2;                      /* (the opening's words come and go behind bars of plane B) */
        for (const char *p = q->words; *p;) {
            uint32_t cp = next_codepoint(&p);
            const Glyph *g = cp != ' ' && cp != 0x3000 ? glyph(cp, sc * k) : NULL;
            if (g) blit(lines, h, out, stride, S, g, pen, base, fg, 0, 0, w * S, h * S);
            pen += advance(cp, sc * k);
        }
        behind = 0;
    }
}

/* Cells i..j-1, a whole row of a window, where a translation has it as one message (a number may stand apart in it) */
static int draw_row(const VdpLine *lines, int h, uint32_t *out, int stride, int S, int i, int j, float sc, float base_y, uint32_t fg,
                    int ry0, int clip_y1) {
    char s[240], t[240];
    int n = 0, gap = 0, digits = 0, from = -1;
    for (int k = i; k < j && n < 230; k++) {
        if (cells[k].ch == ' ') { gap = n > 0; continue; }
        if (from < 0) from = k;
        if (gap) s[n++] = ' ';
        gap = 0;
        digits |= digit(cells[k].ch);
        n += put_utf8(s + n, cells[k].ch);
    }
    s[n] = 0;
    if (!digits || !translate_whole(s, t, sizeof t)) return 0;   /* (without a number its columns do: draw_known) */
    int x0 = cells[from].x * S, end = (cells[j - 1].x + 8) * S;
    float room = (float)(end - x0) - 0.5f * (float)S, width = 0, k = 1.0f;
    for (const char *p = t; *p;) width += advance(next_codepoint(&p), sc);
    if (width > room) k = room / width > 0.6f ? room / width : 0.6f;
    float pen = (float)x0 + 0.5f * (float)S;
    for (const char *p = t; *p;) {
        uint32_t cp = next_codepoint(&p);
        const Glyph *g = cp != ' ' ? glyph(cp, sc * k) : NULL;
        if (g) blit(lines, h, out, stride, S, g, pen, base_y, fg, x0 - S, ry0, end + S, clip_y1);
        pen += advance(cp, sc * k);
    }
    return 1;
}

static void frame_text(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int scale);
void hdtext_draw(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int scale) {
    bold_begin();
    frame_text(lines, w, h, out, stride, scale);
    bold_end();
}
static void frame_text(const VdpLine *lines, int w, int h, uint32_t *out, int stride, int scale) {
    if (!enabled) {
        if (hdtext_face_on()) draw_letters(lines, w, h, out, stride, scale);
        return;
    }
    int tr = translate_showing(), tx = 0, ty = 0, tpal = -1;
    draw_captions(lines, w, h, out, stride, scale);
    draw_face(lines, w, h, out, stride, scale);
    find_cells(lines, w, h);
    for (int k = 0; k < npatches; k++)                          /* the border's marks, now the kana's: plain border there */
        for (int y = 0; y < 8 * scale; y++)
            memcpy(&out[(size_t)(patches[k].y * scale + y) * (size_t)stride + (size_t)(patches[k].x * scale)],
                   &out[(size_t)(patches[k].y * scale + y) * (size_t)stride + (size_t)(patches[k].from_x * scale)],
                   (size_t)(8 * scale) * sizeof *out);
    int S = scale;
    /* cover the original letters (not where a sprite is on top): all of them before any word is drawn, since a word's
     * tails (g, y, p) reach into the line under it */
    for (int k = 0; k < ncells; k++) {
        uint32_t bg = vdp_color(cells[k].pal * 16 + 14);
        for (int y = cells[k].y; y < cells[k].y + cells[k].h && y < h; y++)
            for (int x = cells[k].x; x < cells[k].x + cells[k].w && x < w; x++) {
                if (lines[y].sprite[x] & 0x80) continue;
                for (int yy = 0; yy < S; yy++)
                    for (int xx = 0; xx < S; xx++) out[(size_t)(y * S + yy) * (size_t)stride + (size_t)(x * S + xx)] = bg;
            }
    }
    for (int i = 0; i < ncells;) {
        /* a run: same row, same height and colour, cell after cell */
        int j = i + 1;
        while (j < ncells && cells[j].y == cells[i].y && cells[j].h == cells[i].h && cells[j].pal == cells[i].pal
               && cells[j].x == cells[j - 1].x + cells[j - 1].w)
            j++;
        const Cell *c0 = &cells[i];
        uint32_t fg = vdp_color(c0->pal * 16 + 15);
        if (tr && c0->h == 16) {                             /* (the translation's words instead, below) */
            if (tpal < 0 || c0->y < ty || (c0->y == ty && c0->x < tx)) { tx = c0->x; ty = c0->y; }
            tpal = c0->pal;
        }
        int rx0 = c0->x * S, rx1 = (cells[j - 1].x + cells[j - 1].w) * S, ry0 = c0->y * S, ry1 = (c0->y + c0->h) * S;
        /* the original's proportions: 8x16 dialogue capitals are 10 tall on a
         * baseline at 13; 8x8 window capitals 7 tall on a baseline at 7 */
        float cap = c0->h == 16 ? 10.0f : 6.6f, base = c0->h == 16 ? 13.0f : 7.0f;
        if (c0->w == 16) { cap = 10.6f; base = 13.6f; }       /* the Japanese 16 x 16: a letter's em about 14.5 of the 16 */
        float sc_jp = 5.4f * (float)S / cap_units, base_jp = ((float)c0->y + 6.9f) * (float)S;   /* ... and 8 x 8: about 7.4 */
        float sc = cap * (float)S / cap_units;
        float base_y = ((float)c0->y + base) * (float)S;
        /* room beyond the cells: for the tails of g, y, p (a third of a pixel in the dialogue, a little over one in a window)
         * and a translation's accents on capitals (nearly two in a window) */
        int more = c0->h == 8 ? 2 * S : S, clip_y0 = ry0 - more, clip_y1 = ry1 + more;
        if (c0->w == 16) {
            draw_cjk(lines, h, out, stride, S, i, j, sc, base_y, fg, clip_y0, clip_y1);
            i = j;
            continue;
        }
        /* dialogue lines flow as one; in windows, digit groups keep their
         * cells (numbers are right-aligned in columns) and the text between
         * them flows from where it starts */
        if (translate_lines() && c0->h == 8 && draw_row(lines, h, out, stride, S, i, j, sc, base_y, fg, clip_y0, clip_y1)) { i = j; continue; }
        for (int a = i; a < j;) {
            int b = a + 1;
            if (c0->h == 8 && wide(cells[a].ch)) {             /* Japanese letters (and the blanks among them) */
                while (b < j && (wide(cells[b].ch) || cells[b].ch == ' ')) b++;
                draw_cjk(lines, h, out, stride, S, a, b, sc_jp, base_jp, fg, clip_y0, clip_y1);
                a = b;
                continue;
            }
            if (c0->h == 8)
                while (b < j && digit(cells[b].ch) == digit(cells[a].ch) && !wide(cells[b].ch)) b++;
            else
                b = j;
            int all_numeric = c0->h == 8;                       /* (a line of dialogue has no columns to keep) */
            for (int k = a; k < b; k++) all_numeric &= numeric(cells[k].ch);
            if (tr && c0->h == 16) ;
            else if (translate_lines() && draw_known(lines, h, out, stride, S, a, b, sc, base_y, fg, clip_y0, clip_y1)) ;
            else if (all_numeric) draw_cells(lines, h, out, stride, S, a, b, sc, base_y, fg, rx0, clip_y0, rx1, clip_y1);
            else draw_words(lines, h, out, stride, S, a, b, c0->h == 16 ? rx1 : 0, sc, base_y, fg, clip_y0, clip_y1);
            a = b;
        }
        i = j;
    }
    if (tpal >= 0)
        hdtext_translation(lines, h, out, stride, S, ((float)tx + 0.5f) * (float)S, (float)(ty * S), (float)((tx + 256) * S) - 0.5f * (float)S,
                           (float)((ty + 32) * S), 10.0f * (float)S, ((float)ty + 13.0f) * (float)S, 16.0f * (float)S, vdp_color(tpal * 16 + 15));
}

/* (the game's rows in pieces on several cores, par.h: each fills its own
 * rows of the output) */
typedef struct {
    const uint32_t *src;
    uint32_t *out;
    int src_stride, w, out_stride, scale;
} UpRows;

static void upscale_rows(void *ctx, int y0, int y1) {
    const UpRows *q = ctx;
    int w = q->w, scale = q->scale;
    for (int y = y0; y < y1; y++) {
        const uint32_t *s = q->src + (size_t)y * (size_t)q->src_stride;
        uint32_t *d = q->out + (size_t)y * (size_t)scale * (size_t)q->out_stride;
        for (int x = 0; x < w; x++)
            for (int k = 0; k < scale; k++) d[x * scale + k] = s[x];
        for (int k = 1; k < scale; k++)
            memcpy(d + (size_t)k * (size_t)q->out_stride, d, (size_t)(w * scale) * sizeof(uint32_t));
    }
}

void hdtext_upscale(const uint32_t *src, int src_stride, int w, int h, uint32_t *out, int out_stride, int scale) {
    UpRows q = {src, out, src_stride, w, out_stride, scale};
    par_rows(upscale_rows, &q, h);
}

/* ------------------------------------------------------------------ strings (panels) */
int hdtext_font_ready(void) { return loaded; }

uint32_t hdtext_win_char(int code) {
    if (!win_char[1]) build_tables();                       /* before the font loads */
    return code >= 0 && code < 128 ? win_char[code] : 0;
}

static uint32_t next_codepoint(const char **p) {
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t c = *s++;
    if (c >= 0xC0 && (*s & 0xC0) == 0x80) {                  /* 2- and 3-byte UTF-8 */
        if (c < 0xE0) { c = (c & 0x1F) << 6 | (*s++ & 0x3F); }
        else if (c < 0xF0 && (s[1] & 0xC0) == 0x80) { c = (c & 0x0F) << 12 | (uint32_t)(s[0] & 0x3F) << 6 | (s[1] & 0x3F); s += 2; }
        else if (c >= 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
            c = (c & 7) << 18 | (uint32_t)(s[0] & 0x3F) << 12 | (uint32_t)(s[1] & 0x3F) << 6 | (s[2] & 0x3F);
            s += 3;
        }
    }
    *p = (const char *)s;
    return c;
}

static float string_advance(uint32_t prev, uint32_t cp, float sc) {
    float cap, k = prev && font_of(prev, &cap) == &font && font_of(cp, &cap) == &font
                 ? (float)font_kern(&font, prev, cp) * sc : 0.0f;
    return k;
}

static float plain_width(const char *text, float cap_px) {
    float sc = cap_px / cap_units, w = 0;
    uint32_t prev = 0;
    for (const char *p = text; *p;) {
        uint32_t c = next_codepoint(&p);
        w += string_advance(prev, c, sc) + advance(c, sc);
        prev = c;
    }
    return w;
}

/* a translation's words in the text's place (translate.h), smaller where they are a good deal longer than it */
static const char *translated(const char *text, float *cap) {
    const char *t = translate_word(text);
    if (!t) return text;
    float w0 = plain_width(text, *cap), w1 = plain_width(t, *cap), room = w0 * 1.25f;
    float short_room = w0 + 3.5f * *cap < 9.0f * *cap ? w0 + 3.5f * *cap : 9.0f * *cap;
    if (short_room > room) room = short_room;
    if (w1 > room) *cap *= room / w1 > 0.66f ? room / w1 : 0.66f;
    return t;
}

static int px_on;
static int px_can(const char *text);
static float px_run(uint32_t *out, int stride, int cx0, int cy0, int cx1, int cy1, float x, float baseline,
                    float cap_px, const char *text, uint32_t color, int heading);
float hdtext_string_width(const char *text, float cap_px) {
    if (!loaded) return 0;
    text = translated(text, &cap_px);
    if (px_on && px_can(text)) return px_run(NULL, 0, 0, 0, 0, 0, 0.0f, 0.0f, cap_px, text, 0, 0);   /* (Menu font: the game's own) */
    return plain_width(text, cap_px);
}

float hdtext_string(uint32_t *out, int stride, int cx0, int cy0, int cx1, int cy1, float x, float baseline,
                    float cap_px, const char *text, uint32_t color) {
    if (!loaded) return 0;
    text = translated(text, &cap_px);
    if (px_on && px_can(text)) return px_run(out, stride, cx0, cy0, cx1, cy1, x, baseline, cap_px, text, color, 0);
    float sc = cap_px / cap_units, pen = x;
    uint32_t prev = 0;
    for (const char *p = text; *p;) {
        uint32_t c = next_codepoint(&p);
        pen += string_advance(prev, c, sc);
        if (c != ' ') {
            const Glyph *g = glyph(c, sc);
            if (g) blit(NULL, 0, out, stride, 1, g, pen, baseline, color, cx0, cy0, cx1, cy1);
        }
        pen += advance(c, sc);
        prev = c;
    }
    return pen - x;
}

/* ------------------------------------------------------------------ headings: a bold face, in capitals */
#define HEAD_TRACK 0.07f                /* the space between capitals, in capital heights */
#define HEAD_HEAVY 0.075f               /* without the bold face: the letters drawn this much wider, in capital heights */
static stbtt_fontinfo hfont;
static unsigned char *hfont_data;
static float hcap_units;
#define HGLYPHS 512
static Glyph hglyphs[HGLYPHS];
static int nhglyphs;

static void hglyphs_forget(void) {
    said_forget();
    for (int k = 0; k < HGLYPHS; k++) { stbtt_FreeBitmap(hglyphs[k].bmp, NULL); hglyphs[k].bmp = NULL; }
    nhglyphs = 0;
}

int hdtext_heading_font(void *data, size_t size) {
    stbtt_fontinfo f;
    int offset = data && size >= 12 ? stbtt_GetFontOffsetForIndex(data, 0) : -1, ok = offset >= 0 && stbtt_InitFont(&f, data, offset);
    hglyphs_forget();
    free(hfont_data);
    hfont_data = NULL;
    if (!ok) { free(data); return 0; }
    hfont = f;
    hfont_data = data;
    int x0, y0, x1, y1;
    hcap_units = stbtt_GetCodepointBox(&hfont, 'H', &x0, &y0, &x1, &y1) && y1 > y0 ? (float)(y1 - y0) : 700.0f;
    return 1;
}

void hdtext_set_bold(int on) { bold_want = on; }
static void bold_begin(void) {
    if (bold_depth++ || !bold_want || !loaded) return;
    if (hfont_data) {
        font_reg = font;
        cap_reg = cap_units;
        font = hfont;
        cap_units = hcap_units;
        bold_now = 1;
    } else bold_fake = 1;
}
static void bold_end(void) {
    if (--bold_depth) return;
    if (bold_now) { font = font_reg; cap_units = cap_reg; bold_now = 0; }
    bold_fake = 0;
}

static const Glyph *hglyph(uint32_t cp, float sc) {      /* sc: the heading font's own */
    int key = (int)lrintf(sc * 1000000.0f);
    unsigned slot = (cp * 2654435761u ^ (unsigned)key) % HGLYPHS;
    for (int i = 0; i < HGLYPHS; i++, slot = (slot + 1) % HGLYPHS) {
        Glyph *g = &hglyphs[slot];
        if (g->bmp && g->cp == cp && g->key == key) return g;
        if (!g->bmp) {
            if (nhglyphs > HGLYPHS * 3 / 4) { hglyphs_forget(); return hglyph(cp, sc); }
            g->bmp = stbtt_GetCodepointBitmap(&hfont, sc, sc, (int)cp, &g->w, &g->h, &g->xoff, &g->yoff);
            if (!g->bmp) g->bmp = (unsigned char *)calloc(1, 1);
            g->cp = cp; g->key = key;
            nhglyphs++;
            return g;
        }
    }
    return NULL;
}

/* a letter's capital (Latin, Greek, Cyrillic; others as they are) */
static uint32_t capital(uint32_t c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if (c >= 0x100 && c <= 0x17F && (c & 1) && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17F) return c - 1;
    return c;
}

/* ------------------------------------------------------------------ the game's own letters in the port's menus
 * Settings > Game > Menu font (players asked for the game's font in Enhanced, 2026-12-17): the port's own words --
 * hdtext_string, the headings -- drawn in the game's dialogue font from the ROM (8 x 16, a bit a pixel: the capitals
 * on rows 3..12, the small letters from row 7, upright strokes two pixels wide), every pixel of it a whole number of
 * screen pixels, the letters spaced by their ink as the modern font is. Some it lacks are drawn here in its manner
 * (/ ( ) + = < > [ ] _ x ... and the accented letters of the menus' languages: a mark over the game's own letter,
 * the Spanish marks upside down); the rest, from the modern font, at the same height. Words with letters of another
 * alphabet (Cyrillic, Japanese, Chinese) are in the modern font whole, not a mixture of the two. */
/* px_on (declared above): asked for, and the font read */
static uint8_t px_font[128][16];
static int px_top, px_base, px_xtop;                 /* A's first row and the row under it; x's first row */
#define PX_SLOTS 192
#define PX_MAXN 16
typedef struct { uint32_t cp; uint8_t rows[16]; int l, w; } PxCell;
static PxCell px_cells[PX_SLOTS];
static int px_ncells;
static Glyph px_glyphs[PX_SLOTS][PX_MAXN];

static void px_forget(void) {
    for (int i = 0; i < PX_SLOTS; i++)
        for (int n = 0; n < PX_MAXN; n++) { free(px_glyphs[i][n].bmp); px_glyphs[i][n].bmp = NULL; }
    px_ncells = 0;
}
static int px_code(uint32_t cp) {
    if (cp == ' ') return 0;
    for (int c = 1; c < 128; c++) if (dlg_char[c] == cp) return c;
    return -1;
}
static void px_set(uint8_t *r, int x, int y) { if (x >= 0 && x < 8 && y >= 0 && y < 16) r[y] |= (uint8_t)(0x80 >> x); }
static void px_bounds(const uint8_t *r, int *l, int *w) {
    uint8_t all = 0;
    for (int y = 0; y < 16; y++) all |= r[y];
    int a = 8, b = -1;
    for (int x = 0; x < 8; x++) if (all & (0x80 >> x)) { if (x < a) a = x; b = x; }
    *l = b < 0 ? 0 : a;
    *w = b < 0 ? 0 : b - a + 1;
}
/* a mark over (or, the cedilla, under) the letter in r: 1 grave, 2 acute, 3 circumflex, 4 tilde, 5 diaeresis, 7 cedilla */
static void px_mark(uint8_t *r, int mark, int capital_letter) {
    static const char *const M[8][2] = {{0}, {"##..", ".##."}, {"..##", ".##."}, {".##.", "#..#"}, {".##.#", "#.##."},
                                        {"##.##", NULL}, {0}, {".##", "##."}};
    int l, w;
    px_bounds(r, &l, &w);
    const char *const *m = M[mark];
    if (!m[0]) return;
    int pw = (int)strlen(m[0]), x0 = l + (w - pw + 1) / 2;
    int y0 = mark == 7 ? px_base : (capital_letter ? px_top : px_xtop) - 3;
    if (mark == 5) y0++;                             /* (one row, the lower) */
    for (int k = 0; k < 2 && m[k]; k++)
        for (int x = 0; m[k][x]; x++) if (m[k][x] == '#') px_set(r, x0 + x, y0 + k);
}
/* the letter's rows, 1; 0: neither the game's font nor this has it */
static int px_rows(uint32_t cp, uint8_t *r) {
    memset(r, 0, 16);
    if (cp == '\'') cp = 0x2019;
    else if (cp == '"') cp = 0x201C;
    else if (cp == 0x2013 || cp == 0x2014) cp = '-';
    int c = px_code(cp);
    if (c >= 0) { memcpy(r, px_font[c], 16); return 1; }
    int t = px_top, b = px_base - 1;
    switch (cp) {
    case '/': for (int y = t; y <= b; y++) { int x = (b - y) * 5 / (b - t); px_set(r, x, y); px_set(r, x + 1, y); } return 1;
    case '(': px_set(r, 2, t); px_set(r, 3, t); px_set(r, 2, b); px_set(r, 3, b);
              for (int y = t + 1; y < b; y++) { px_set(r, 1, y); px_set(r, 2, y); } return 1;
    case ')': px_set(r, 0, t); px_set(r, 1, t); px_set(r, 0, b); px_set(r, 1, b);
              for (int y = t + 1; y < b; y++) { px_set(r, 1, y); px_set(r, 2, y); } return 1;
    case '[': case ']': {
        int s = cp == '[' ? 0 : 2;
        for (int y = t; y <= b; y++) { px_set(r, s, y); px_set(r, s + 1, y); }
        for (int x = 0; x < 4; x++) { px_set(r, x, t); px_set(r, x, b); }
        return 1;
    }
    case '+': for (int x = 0; x < 6; x++) px_set(r, x, px_xtop + 1);
              for (int y = px_xtop - 1; y <= px_xtop + 3; y++) { px_set(r, 2, y); px_set(r, 3, y); } return 1;
    case '=': for (int x = 0; x < 6; x++) { px_set(r, x, px_xtop); px_set(r, x, px_xtop + 3); } return 1;
    case '<': case '>':
        for (int k = 0; k < 7; k++) {
            int x = k < 3 ? 3 - k : k - 3;           /* 3 2 1 0 1 2 3 */
            if (cp == '>') x = 3 - x;
            px_set(r, x + 1, px_xtop - 2 + k); px_set(r, x + 2, px_xtop - 2 + k);
        }
        return 1;
    case '_': for (int x = 0; x < 7; x++) px_set(r, x, px_base); return 1;
    case 0xD7:                                       /* × */
        for (int k = 0; k < 5; k++) { px_set(r, k, px_xtop + k); px_set(r, k + 1, px_xtop + k); px_set(r, 4 - k, px_xtop + k); px_set(r, 5 - k, px_xtop + k); }
        return 1;
    case 0x2026: {                                   /* … : three of the full stop */
        int d = px_code('.'), l, w;
        if (d < 0) return 0;
        px_bounds(px_font[d], &l, &w);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < w; x++)
                if (px_font[d][y] & (0x80 >> (l + x))) for (int k = 0; k < 3; k++) px_set(r, k * (w + 1) + x, y);
        return 1;
    }
    case 0xA1: case 0xBF: {                          /* ¡ ¿: the ! and ? turned over, on the line */
        int s = px_code(cp == 0xA1 ? '!' : '?');
        if (s < 0) return 0;
        for (int y = t; y <= b; y++) r[t + b - y] = px_font[s][y];
        return 1;
    }
    }
    if (cp >= 0xC0 && cp <= 0xFF) {                  /* an accented letter: the game's letter with its mark */
        static const char BASE[] = "AAAAA..CEEEEIIII.NOOOOO..UUUUY.." "aaaaa..ceeeeiiii.nooooo..uuuuy.y";
        static const char MARK[] = "12345..712351235.412345..12352.." "12345..712351235.412345..12352.5";
        int i = (int)cp - 0xC0, base = BASE[i], mark = MARK[i] - '0';
        if (base == '.' || (c = px_code((uint32_t)base)) < 0) return 0;
        memcpy(r, px_font[c], 16);
        if (base == 'i') for (int y = 0; y < px_xtop; y++) r[y] = 0;   /* (its dot gives way to the mark) */
        px_mark(r, mark, base >= 'A' && base <= 'Z');
        return 1;
    }
    return 0;
}
static int px_find(uint32_t cp) {
    for (int i = 0; i < px_ncells; i++) if (px_cells[i].cp == cp) return i;
    if (px_ncells >= PX_SLOTS) return -1;
    PxCell *p = &px_cells[px_ncells];
    if (!px_rows(cp, p->rows)) return -1;
    p->cp = cp;
    px_bounds(p->rows, &p->l, &p->w);
    return px_ncells++;
}
static const Glyph *px_glyph(int i, int n) {
    Glyph *g = &px_glyphs[i][n - 1];
    if (g->bmp) return g;
    const PxCell *p = &px_cells[i];
    g->w = p->w * n;
    g->h = 16 * n;
    g->xoff = 0;
    g->yoff = -px_base * n;
    g->bmp = calloc((size_t)(g->w > 0 ? g->w : 1) * (size_t)g->h, 1);
    if (!g->bmp) return NULL;
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if (p->rows[y / n] & (0x80 >> (p->l + x / n))) g->bmp[y * g->w + x] = 255;
    return g;
}
static int px_scale(float cap_px) {
    int n = (int)floorf(cap_px / (float)(px_base - px_top) + 0.5f);
    return n < 1 ? 1 : n > PX_MAXN ? PX_MAXN : n;
}
/* no letter of an alphabet the game's font doesn't have */
static int px_can(const char *text) {
    for (const char *p = text; *p;) {
        uint32_t c = next_codepoint(&p);
        if ((c >= 0x370 && c < 0x2000) || (c >= 0x2E80 && c < 0xE000) || (c >= 0xF900 && c < 0xFFE0)) return 0;
    }
    return 1;
}
/* the words in the game's letters (out NULL: only measured); heading: in capitals, a pixel more between them */
static float px_run(uint32_t *out, int stride, int cx0, int cy0, int cx1, int cy1, float x, float baseline,
                    float cap_px, const char *text, uint32_t color, int heading) {
    int n = px_scale(cap_px);
    float sc = (float)((px_base - px_top) * n) / cap_units, pen = x;   /* (a letter it lacks: the modern one, as tall) */
    for (const char *p = text; *p;) {
        uint32_t c = next_codepoint(&p);
        if (heading) c = capital(c);
        int i = px_find(c);
        if (i >= 0) {
            const PxCell *cell = &px_cells[i];
            if (out && cell->w) {
                const Glyph *g = px_glyph(i, n);
                if (g) blit(NULL, 0, out, stride, 1, g, floorf(pen + 0.5f), baseline, color, cx0, cy0, cx1, cy1);
            }
            pen += (float)((cell->w ? cell->w + 1 : 4) * n);
        } else {
            if (out && c != ' ') {
                const Glyph *g = glyph(c, sc);
                if (g) blit(NULL, 0, out, stride, 1, g, pen, baseline, color, cx0, cy0, cx1, cy1);
            }
            pen += advance(c, sc);
        }
        if (heading && *p) pen += (float)n;
    }
    return pen - x;
}

void hdtext_set_pixel(int on, const uint8_t *rom, size_t size) {
    px_on = 0;
    if (!on || !rom || size < DIALOGUE_FONT + sizeof px_font) return;
    if (!dlg_char[1]) build_tables();
    memcpy(px_font, rom + DIALOGUE_FONT, sizeof px_font);
    px_forget();
    int l, w, A = px_code('A'), X = px_code('x');
    if (A < 0 || X < 0) return;
    px_top = -1;
    for (int y = 0; y < 16; y++) if (px_font[A][y]) { if (px_top < 0) px_top = y; px_base = y + 1; }
    for (px_xtop = 0; px_xtop < 16 && !px_font[X][px_xtop]; px_xtop++) {}
    px_bounds(px_font[A], &l, &w);
    if (px_top < 2 || px_base - px_top < 5 || w < 3) return;    /* (not a font there: another ROM) */
    px_on = 1;
}

/* all its letters in the heading font */
static int heading_whole(const char *text) {
    if (!hfont_data) return 0;
    for (const char *p = text; *p;) {
        uint32_t c = capital(next_codepoint(&p));
        if (c != ' ' && !font_has(&hfont, c)) return 0;
    }
    return 1;
}

static float heading_run(uint32_t *out, int stride, int cx0, int cy0, int cx1, int cy1, float x, float baseline,
                         float cap_px, const char *text, uint32_t color) {
    if (!loaded) return 0;
    text = translated(text, &cap_px);
    if (px_on && px_can(text)) return px_run(out, stride, cx0, cy0, cx1, cy1, x, baseline, cap_px, text, color, 1);
    float pen = x, track = HEAD_TRACK * cap_px;
    uint32_t prev = 0;
    if (heading_whole(text)) {
        float sc = cap_px / hcap_units;
        for (const char *p = text; *p;) {
            uint32_t c = capital(next_codepoint(&p));
            if (prev) pen += (float)font_kern(&hfont, prev, c) * sc + track;
            if (c != ' ' && out) {
                const Glyph *g = hglyph(c, sc);
                if (g) blit(NULL, 0, out, stride, 1, g, pen, baseline, color, cx0, cy0, cx1, cy1);
            }
            int adv;
            adv = font_adv(&hfont, c);
            pen += (float)adv * sc;
            prev = c;
        }
        return pen - x;
    }
    float sc = cap_px / cap_units, heavy = HEAD_HEAVY * cap_px;   /* the text's font, each letter drawn a little apart */
    int steps = heavy < 1.0f ? 2 : (int)ceilf(heavy * 2.0f) + 1;
    for (const char *p = text; *p;) {
        uint32_t c = capital(next_codepoint(&p));
        if (prev) pen += string_advance(prev, c, sc) + track;
        if (c != ' ' && out) {
            const Glyph *g = glyph(c, sc);
            for (int k = 0; g && k < steps; k++)
                blit(NULL, 0, out, stride, 1, g, pen + heavy * (float)k / (float)(steps - 1), baseline, color, cx0, cy0, cx1, cy1);
        }
        pen += advance(c, sc) + (c != ' ' ? heavy : 0.0f);
        prev = c;
    }
    return pen - x;
}

float hdtext_heading(uint32_t *out, int stride, int cx0, int cy0, int cx1, int cy1, float x, float baseline,
                     float cap_px, const char *text, uint32_t color) {
    return heading_run(out, stride, cx0, cy0, cx1, cy1, x, baseline, cap_px, text, color);
}

float hdtext_heading_width(const char *text, float cap_px) {
    return heading_run(NULL, 0, 0, 0, 0, 0, 0.0f, 0.0f, cap_px, text, 0);
}
