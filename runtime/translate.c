/*
 * A translation's dialogue: see translate.h.
 */
#include "translate.h"
#include "m68k.h"
#include "cart.h"
#include "jp_words.h"

#include <stdint.h>
#include "translate_data.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ the pack */
typedef struct { uint64_t id; char *text; } Entry;           /* id: bank << 12 | line; a ROM address, with a top bit; a hash of the port's, with another */
#define ROM_TEXT  0x80000000u
#define PORT_TEXT ((uint64_t)1 << 40)
static Entry *entries;
static int nentries;
static char language[64];

static int by_id(const void *a, const void *b) {
    uint64_t x = ((const Entry *)a)->id, y = ((const Entry *)b)->id;
    return x < y ? -1 : x > y;
}

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* [D07.01A], [T2AC0DE] or [P8BA9331D], alone on its line: its id, or 0 */
static uint64_t heading(const char *s, size_t n) {
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) n--;
    if (n == 9 && s[0] == '[' && s[1] == 'D' && s[4] == '.' && s[8] == ']') {
        int a = hex(s[2]), b = hex(s[3]), x = hex(s[5]), y = hex(s[6]), z = hex(s[7]);
        if (a < 0 || a > 9 || b < 0 || b > 9 || x < 0 || y < 0 || z < 0) return 0;
        return (uint32_t)(a * 10 + b) << 12 | (uint32_t)(x << 8 | y << 4 | z);
    }
    if (n == 9 && s[0] == '[' && s[1] == 'T' && s[8] == ']') {
        uint32_t v = 0;
        for (int i = 2; i < 8; i++) {
            int d = hex(s[i]);
            if (d < 0) return 0;
            v = v << 4 | (uint32_t)d;
        }
        return v | ROM_TEXT;
    }
    if (n == 11 && s[0] == '[' && s[1] == 'P' && s[10] == ']') {
        uint32_t v = 0;
        for (int i = 2; i < 10; i++) {
            int d = hex(s[i]);
            if (d < 0) return 0;
            v = v << 4 | (uint32_t)d;
        }
        return v | PORT_TEXT;
    }
    return 0;
}

/* each line of the pack's text in turn */
static const char *line_of(const char **p, const char *end, size_t *n) {
    if (*p >= end) return NULL;
    const char *s = *p, *e = memchr(s, '\n', (size_t)(end - s));
    *n = (size_t)((e ? e : end) - s);
    *p = e ? e + 1 : end;
    return s;
}

static size_t bom(const char *t, size_t n) { return n >= 3 && !memcmp(t, "\xEF\xBB\xBF", 3) ? 3 : 0; }

int translate_is_pack(const char *text, size_t len, char *lang, size_t ln, int *lines) {
    static const char MARK[] = "# PSIV Recomp translation pack";
    const char *p = text + bom(text, len), *end = text + len, *s;
    size_t n;
    int count = 0, marked = 0;
    if (lang && ln) lang[0] = 0;
    while ((s = line_of(&p, end, &n))) {
        if (heading(s, n)) { count++; continue; }
        if (count) continue;
        while (n && s[n - 1] == '\r') n--;
        if (n >= sizeof MARK - 1 && !memcmp(s, MARK, sizeof MARK - 1)) marked = 1;
        if (n > 8 && !memcmp(s, "language", 8) && lang && ln) {
            const char *v = memchr(s, '=', n);
            if (!v) continue;
            v++;
            while (v < s + n && (*v == ' ' || *v == '\t')) v++;
            size_t k = (size_t)(s + n - v);
            if (k >= ln) {
                k = ln - 1;
                while (k && ((unsigned char)v[k] & 0xC0) == 0x80) k--;
            }
            memcpy(lang, v, k);
            lang[k] = 0;
        }
    }
    if (lines) *lines = count;
    return marked || count > 0;
}

static void forget(void);
static void words_forget(void);
static char tried[256];

int translate_load(const char *pack, size_t len) {
    for (int i = 0; i < nentries; i++) free(entries[i].text);
    free(entries);
    entries = NULL;
    nentries = 0;
    language[0] = 0;
    words_forget();
    forget();
    tried[0] = 0;
    if (!pack) return 0;
    int count = 0;
    translate_is_pack(pack, len, language, sizeof language, &count);
    if (!count || !(entries = calloc((size_t)count, sizeof *entries))) return 0;
    const char *p = pack + bom(pack, len), *end = pack + len, *from = NULL;
    uint64_t id = 0;
    for (;;) {
        size_t n = 0;
        const char *s = line_of(&p, end, &n);
        uint64_t h = s ? heading(s, n) : 0;
        if (id && (h || !s)) {                               /* the one before is whole: its words, no \r, no blank lines about them */
            const char *e = s ? s : end;
            char *t = malloc((size_t)(e - from) + 1);
            if (t) {
                size_t k = 0;
                for (const char *c = from; c < e; c++) {
                    if (*c == '#' && (c == from || c[-1] == '\n')) {   /* (a note: a line that begins with #) */
                        while (c < e && *c != '\n') c++;
                        if (c >= e) break;
                        continue;
                    }
                    if (*c != '\r') t[k++] = *c;
                }
                while (k && (t[k - 1] == '\n' || t[k - 1] == ' ')) k--;
                t[k] = 0;
                size_t lead = strspn(t, "\n");
                memmove(t, t + lead, k - lead + 1);
                if (t[0] && nentries < count) {
                    entries[nentries].id = id;
                    entries[nentries++].text = t;
                } else free(t);
            }
            id = 0;
        }
        if (!s) break;
        if (h) { id = h; from = p; }
    }
    qsort(entries, (size_t)nentries, sizeof *entries, by_id);
    return nentries;
}

int translate_lines(void) { return nentries; }
const char *translate_language(void) { return language; }

static const char *entry(uint64_t id) {
    int lo = 0, hi = nentries - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (entries[mid].id == id) return entries[mid].text;
        if (entries[mid].id < id) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

/* The port's own words in the cartridge's language, built in: on the Japanese cartridge its Japanese
 * (tools/translate/port-words-ja.txt, jp_words.h), asked where no pack has the word. Read the first time they're
 * wanted on that cartridge. */
static Entry *own;
static int nown, own_cart = -1;

static void own_ready(void) {
    if (own_cart == psiv_cart) return;
    own_cart = psiv_cart;
    for (int i = 0; i < nown; i++) free(own[i].text);
    free(own);
    own = NULL;
    nown = 0;
    if (psiv_cart != CART_JAPAN) return;
    int cap = 0;
    for (const char *c = JP_WORDS; (c = strstr(c, "\n[P")) != NULL; c++) cap++;
    if (!cap || !(own = calloc((size_t)cap, sizeof *own))) return;
    for (const char *c = JP_WORDS; (c = strstr(c, "\n[P")) != NULL && nown < cap;) {
        char *e;
        unsigned long long v = strtoull(c + 3, &e, 16);
        c = e;
        if (*e != ']') continue;
        const char *from = e + 1 + (e[1] == '\n'), *to = strstr(from, "\n[");
        if (!to) to = from + strlen(from);
        while (to > from && (to[-1] == '\n' || to[-1] == ' ')) to--;
        char *text = malloc((size_t)(to - from) + 1);
        if (!text) break;
        memcpy(text, from, (size_t)(to - from));
        text[to - from] = 0;
        own[nown].id = (uint64_t)v | PORT_TEXT;
        own[nown++].text = text;
    }
    qsort(own, (size_t)nown, sizeof *own, by_id);
}

/* the player's language for the port's own words (translate.h): asked before the cartridge's */
static Entry *ui;
static int nui, ui_japanese;                                 /* ui_japanese: its language is Japanese */

int translate_ui_load(const char *text, size_t len) {
    for (int i = 0; i < nui; i++) free(ui[i].text);
    free(ui);
    ui = NULL;
    nui = 0;
    if (!text) return 0;
    int cap = 0;
    char lang[64];
    translate_is_pack(text, len, lang, sizeof lang, &cap);
    ui_japanese = !strcmp(lang, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E");   /* (日本語) */
    if (!cap || !(ui = calloc((size_t)cap, sizeof *ui))) return 0;
    const char *p = text + bom(text, len), *end = text + len, *s;
    size_t n;
    uint64_t id = 0;
    char *t = NULL;
    size_t k = 0;
    for (;;) {
        s = line_of(&p, end, &n);
        uint64_t h = s ? heading(s, n) : 0;
        if (id && (h || !s)) {                               /* the one before is whole */
            while (k && (t[k - 1] == '\n' || t[k - 1] == ' ')) k--;
            if (t && k && nui < cap) {
                t[k] = 0;
                char *fit = realloc(t, k + 1);               /* (it was given room for the rest of the file) */
                ui[nui].id = id;
                ui[nui++].text = fit ? fit : t;
            } else free(t);
            t = NULL;
            id = 0;
        }
        if (!s) break;
        if (h) {
            id = (h & PORT_TEXT) ? h : 0;                    /* (P lines only) */
            k = 0;
            t = id ? malloc((size_t)(end - p) + 1) : NULL;
            if (!t) id = 0;
            continue;
        }
        if (!id) continue;
        while (n && s[n - 1] == '\r') n--;
        if (n && s[0] == '#') continue;                      /* (a note: the English, for whoever translates) */
        if (!k && !n) continue;                              /* (no blank lines before the words) */
        if (k) t[k++] = '\n';
        memcpy(t + k, s, n);
        k += n;
    }
    free(t);
    qsort(ui, (size_t)nui, sizeof *ui, by_id);
    return nui;
}

static const char *ui_entry(uint64_t id) {
    int lo = 0, hi = nui - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (ui[mid].id == id) return ui[mid].text;
        if (ui[mid].id < id) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static const char *own_entry(uint64_t id) {
    const char *t = psiv_cart == CART_JAPAN && ui_japanese ? NULL : ui_entry(id);   /* (Japanese on the Japanese cartridge:
                                                                                     * its own words first, in its letters) */
    if (t) return t;
    own_ready();
    int lo = 0, hi = nown - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (own[mid].id == id) return own[mid].text;
        if (own[mid].id < id) lo = mid + 1;
        else hi = mid - 1;
    }
    return psiv_cart == CART_JAPAN && ui_japanese ? ui_entry(id) : NULL;
}

/* ------------------------------------------------------------------ the game's text */
#define BANKS 43
#define TREES 0x3000                                         /* Dialogue_Trees */
#define TREES_MAX 0x4000
static const uint32_t BANK_AT[BANKS] = {                     /* DialogueTree1 .. 43 (USA), Kosinski-packed */
    0x1DF600, 0x1E0190, 0x1E0BA0, 0x1E1980, 0x1E2680, 0x1E32A0, 0x1E3F40, 0x1E4E20, 0x1E5740, 0x1E6380, 0x1E6FE0,
    0x1E7D50, 0x1E89E0, 0x1E99F0, 0x1EA8C0, 0x1EB1A0, 0x1EBA90, 0x1EC870, 0x1ED360, 0x1EDCA0, 0x1EE9B0, 0x1EF130,
    0x1EFA80, 0x1F0620, 0x1F10C0, 0x1F1AD0, 0x1F2400, 0x1F2DF0, 0x1F3A90, 0x1F4570, 0x1F4F70, 0x1F5A70, 0x1F6320,
    0x1F7190, 0x1F81B0, 0x1F9020, 0x1F9580, 0x1FA480, 0x1FAAC0, 0x1FB610, 0x1FC3B0, 0x1FC920, 0x1FD7A0};

static uint8_t rom(uint32_t a) { return a < m68k_rom_size ? m68k_rom[a] : 0xFF; }

typedef struct { uint32_t pos; unsigned desc; int bits; } Kos;
static int kos_bit(Kos *q) {
    int b = (int)(q->desc & 1);
    q->desc >>= 1;
    if (!--q->bits) {
        q->desc = rom(q->pos) | (unsigned)rom(q->pos + 1) << 8;
        q->bits = 16;
        q->pos += 2;
    }
    return b;
}

static int kosinski(uint32_t at, uint8_t *out, int max) {
    Kos q = {at + 2, rom(at) | (unsigned)rom(at + 1) << 8, 16};
    int n = 0;
    while (q.pos < m68k_rom_size) {
        int off, count;
        if (kos_bit(&q)) {
            if (n >= max) return n;
            out[n++] = rom(q.pos++);
            continue;
        }
        if (kos_bit(&q)) {
            int lo = rom(q.pos), hi = rom(q.pos + 1);
            q.pos += 2;
            off = ((hi & 0xF8) << 5 | lo) - 0x2000;
            count = hi & 7;
            if (count) count += 2;
            else {
                count = rom(q.pos++);
                if (!count) return n;
                if (count == 1) continue;
                count++;
            }
        } else {
            count = kos_bit(&q) << 1;
            count = (count | kos_bit(&q)) + 2;
            off = (int)rom(q.pos++) - 0x100;
        }
        if (n + off < 0) return 0;
        for (; count > 0; count--, n++) {
            if (n >= max) return n;
            out[n] = out[n + off];
        }
    }
    return 0;
}

/* a letter or a digit (lower case) of the dialogue's characters; 0 for the others */
static char letter(int code) {
    code &= 0x7F;
    if (code >= 1 && code <= 26) return (char)('a' + code - 1);
    if (code >= 27 && code <= 52) return (char)('a' + code - 27);
    if (code >= 64 && code <= 73) return (char)('0' + code - 64);
    return 0;
}

/* One filling of the box: from the byte it starts at to the one that ends it. `part`: how many marks (a page's
 * end, a cut, a choice ...) of its line stand before it, which is the piece of the translation it shows; `sub`
 * of `subs`: a piece the game itself breaks over more than one box (at its 64th letter) */
typedef struct { int start, end, line, part, sub, subs, total; } Box;

/* the bytes a code takes after it (as tools/translate counts them) */
static int arguments(const uint8_t *b, int i, int n, int code, int two) {
    switch (code) {
    case 0xF2: {
        int act = i < n ? b[i] : 0;
        return 1 + (act == 0 ? 2 : act == 3 || act == 4 || act == 0xB ? 1 : 0);
    }
    case 0xF4: return two ? 2 : 1;
    case 0xF5: case 0xF6: case 0xFA: return 2;
    case 0xF9: return 1;
    default: return 0;
    }
}

typedef struct { Box *out; int max, count, start, line, part, total; } Filling;
static void box_end(Filling *f, int at) {
    if (f->count < f->max) {
        Box *q = &f->out[f->count++];
        q->start = f->start;
        q->end = at;
        q->line = f->line;
        q->part = f->part;
        q->sub = 0;
        q->subs = 1;
        q->total = f->total;
    }
    f->total = 0;
}

/* one line, from byte `i`, into its boxes, as RunText fills them. *next: the byte after its $FF */
static int boxes_of(const uint8_t *b, int n, int i, int line, int two, Box *out, int max, int *next) {
    Filling f = {out, max, 0, i, line, 0, 0};
    int col = 0, row = 0, done = 0;
    while (i < n && !done) {
        int c = b[i++];
        if (c < 0xF0) {
            if (c >= 0xE0 && i < n) i++;
            f.total++;
            col = (col + 1) & 31;
            if (col || (i < n && b[i] == 0xF5)) continue;
            row++;
            if (i < n && b[i] == 0xFC) i++;
            if (row & 1) continue;
            box_end(&f, i);                                  /* the box is full: the arrow */
            col = row = 0;
            if (i < n && b[i] == 0xFF) { i++; done = 1; }
            else if (i < n && (b[i] == 0xFD || b[i] == 0xF7)) { i++; f.part++; }
            f.start = i;
            continue;
        }
        int at = i - 1;
        switch (c) {
        case 0xFF:
            box_end(&f, at);
            done = 1;
            break;
        case 0xFC:
            col = 0;
            row++;
            break;
        case 0xFD:
            box_end(&f, at);
            col = row = 0;
            f.part++;
            if (i < n && b[i] == 0xFF) { i++; done = 1; }
            else if (i < n && (b[i] == 0xFD || b[i] == 0xF7)) { i++; f.part++; }
            f.start = i;
            break;
        case 0xF0: case 0xF1: case 0xF3: case 0xF5: case 0xF7: case 0xF8: case 0xFB: case 0xFE:
            box_end(&f, at);
            col = row = 0;
            i += arguments(b, i, n, c, two);
            f.part++;
            f.start = i;
            break;
        default:
            i += arguments(b, i, n, c, two);
        }
    }
    if (!done && f.total) box_end(&f, i);
    for (int a = 0; a < f.count;) {                          /* the boxes of one piece */
        int e = a + 1, full = 0, k = 0;
        while (e < f.count && out[e].part == out[a].part) e++;
        for (int j = a; j < e; j++) full += out[j].total > 0;
        for (int j = a; j < e; j++) {
            out[j].subs = full ? full : 1;
            out[j].sub = k < out[j].subs ? k : out[j].subs - 1;
            k += out[j].total > 0;
        }
        a = e;
    }
    *next = i;
    return f.count;
}

typedef struct { uint8_t *bytes; int n; Box *box; int nbox; } Bank;
static Bank bank[BANKS];
static int two_bytes(int k) { return k + 1 == 31 || k + 1 == 32; }   /* (the camp's Talk: a portrait's place with it) */

static void banks_ready(void) {
    static uint32_t made_for;
    if (made_for && made_for == m68k_rom_size) return;
    made_for = m68k_rom_size;
    static uint8_t tmp[0x4000];
    static Box box[4096];
    for (int k = 0; k < BANKS; k++) {
        Bank *q = &bank[k];
        free(q->bytes);
        free(q->box);
        memset(q, 0, sizeof *q);
        int n = kosinski(BANK_AT[k], tmp, (int)sizeof tmp), nb = 0, line = 0;
        for (int i = 0; i < n && nb < 4000; line++) {
            int next;
            nb += boxes_of(tmp, n, i, line, two_bytes(k), box + nb, 4096 - nb, &next);
            i = next;
        }
        q->bytes = n > 0 ? malloc((size_t)n) : NULL;
        q->box = malloc((size_t)(nb ? nb : 1) * sizeof *box);
        if (!q->bytes || !q->box) continue;
        memcpy(q->bytes, tmp, (size_t)n);
        memcpy(q->box, box, (size_t)nb * sizeof *box);
        q->n = n;
        q->nbox = nb;
    }
}

/* the bank in RAM: the one whose bytes stand round byte `at`. Not all of them need to: the game changes a few itself
 * (a portrait's number, for someone who has left the party), and what lies behind the text may be used otherwise */
static int bank_now(int at) {
    int best = -1, least = 9;
    for (int k = 0; k < BANKS; k++) {
        const Bank *q = &bank[k];
        int from = at > 256 ? at - 256 : 0, to = at + 64 < q->n ? at + 64 : q->n, off = 0;
        if (at >= q->n || to - from < 16 || to > TREES_MAX) continue;
        for (int i = from; i < to && off < least; i++) off += m68k_ram[TREES + i] != q->bytes[i];
        if (off < least) { least = off; best = k; }
    }
    return best;
}

/* the letters from byte a to byte e; *chars: how many characters that is */
static int letters(const uint8_t *b, int n, int a, int e, int two, char *out, int max, int *chars) {
    int k = 0, c = 0;
    for (int i = a; i < e && i < n;) {
        int v = b[i++];
        if (v >= 0xF0) { i += arguments(b, i, n, v, two); continue; }
        if (v >= 0xE0 && i < n) v = b[i++];
        c++;
        char l = letter(v);
        if (l && k < max - 1) out[k++] = l;
    }
    out[k] = 0;
    if (chars) *chars = c;
    return k;
}

static void typed_now(uint32_t p);

/* ------------------------------------------------------------------ the piece of a translation a box shows */
#define PIECES 128                                           /* (the longest scene has 98) */
static int starts(const char *s, const char *end, const char *with) {
    size_t n = strlen(with);
    return (size_t)(end - s) >= n && !memcmp(s, with, n);
}

/* the translation's words cut at its marks, the codes out of them */
static int pieces_of(const char *t, char *buf, size_t max, char **piece) {
    const char *end = t + strlen(t);
    size_t k = 0;
    int n = 0;
    piece[n++] = buf;
    while (t < end && k + 2 < max) {
        const char *e = *t == '{' ? memchr(t, '}', (size_t)(end - t)) : NULL;
        if (!e) { buf[k++] = *t++; continue; }
        int mark = starts(t, end, "{page}") || starts(t, end, "{cut}");
        if (!mark && e - t >= 3 && hex(t[1]) >= 0 && hex(t[2]) >= 0) {
            int c = hex(t[1]) * 16 + hex(t[2]);
            mark = c == 0xF0 || c == 0xF1 || c == 0xF3 || c == 0xF5 || c == 0xF8 || c == 0xFB || c == 0xFE;
        }
        t = e + 1;
        if (mark && n < PIECES) { buf[k++] = 0; piece[n++] = buf + k; }
    }
    buf[k] = 0;
    for (int i = 0; i < n; i++) {                            /* no blank lines or spaces round a piece */
        char *s = piece[i];
        while (*s == '\n' || *s == ' ') s++;
        for (char *e = s + strlen(s); e > s && (e[-1] == '\n' || e[-1] == ' ');) *--e = 0;
        piece[i] = s;
    }
    while (n > 1 && !piece[n - 1][0]) n--;
    return n;
}

static int utf8_count(const char *s) {
    int n = 0;
    for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

/* the words for box `at` of a line's boxes; 0: none */
static int words_for(const char *t, const Box *first, int count, int at, char *out, size_t max) {
    static char buf[16384];
    char *piece[PIECES];
    int nt = pieces_of(t, buf, sizeof buf, piece), ng = 1, a, e;
    const Box *q = &first[at];
    for (int i = 0; i < count; i++)                          /* the game's pieces */
        if (first[i].total && first[i].part + 1 > ng) ng = first[i].part + 1;
    if (nt == ng) { a = q->part; e = a + 1; }
    else if (nt > ng) {                                      /* more than the game has: shared out among its boxes */
        a = q->part * nt / ng;
        e = (q->part + 1) * nt / ng;
    } else {                                                 /* fewer: the last one stays */
        a = q->part < nt ? q->part : nt - 1;
        e = a + 1;
    }
    size_t k = 0;
    out[0] = 0;
    for (int i = a; i < e && i < nt; i++) {
        size_t l = strlen(piece[i]);
        if (!l || k + l + 2 > max) continue;
        if (k) out[k++] = '\n';
        memcpy(out + k, piece[i], l + 1);
        k += l;
    }
    if (q->subs > 1) {                                       /* a piece the game breaks over boxes of its own: its lines shared out */
        int lines = 1, l = 0;
        for (const char *c = out; *c; c++) lines += *c == '\n';
        int from = q->sub * lines / q->subs, to = (q->sub + 1) * lines / q->subs;
        char *w = out;
        for (char *c = out; *c; c++) {
            int here = l;
            l += *c == '\n';
            if (here >= from && here < to) *w++ = *c;
        }
        *w = 0;
        if (w > out && w[-1] == '\n') w[-1] = 0;
    }
    return out[0] != 0;
}

/* ------------------------------------------------------------------ what is on the screen */
#define RUNTEXT_LO  0x06A090u                                /* RunText .. the end of its codes */
#define RUNTEXT_HI  0x06A7A8u
#define RUNTEXT3_LO 0x06AD00u                                /* RunText3 (it turns its own pages) */
#define RUNTEXT3_HI 0x06B000u
#define WINTEXT_LO  0x069A64u                                /* LoadWindowTiles (a window's text, typed) */
#define WINTEXT_HI  0x069B0Au
#define AFTER_VINT  0x041688u                                /* DMAPlane_A_VInt, after VInt_Prepare */

static char said[4096];                                      /* the box's words */
static int up, typed;                                        /* a box is up; its characters typed */
static int typing;                                           /* the game is in the middle of typing a text */
/* the line it types, from its place (0) and from one and two letters before it: the letters that stand before it in the
 * game's text, last first, and the letters and blanks still to come */
static struct { char back[40], rest[64]; } typed_line[3];
static char last_key[256];                                   /* the game's letters in that box, as last seen */
static uint32_t last_id;

static char tried[256];                                      /* a box looked for by its letters */

static void forget(void) {
    up = typed = 0;
    last_key[0] = said[0] = 0;
    last_id = 0;
}

int translate_showing(void) { return up && nentries > 0; }
const char *translate_text(void) { return said; }
int translate_shown(void) { return typed; }

/* a byte of the game's text (it puts some together in RAM first) */
static int text_byte(uint32_t a) { return a < m68k_rom_size ? m68k_rom[a] : a >= 0xFF0000u ? m68k_ram[a & 0xFFFF] : 0xFF; }

static void read_line(uint32_t a, int window, int i) {
    int n = 0, k = 0, v;
    for (uint32_t b = a; k < (int)sizeof typed_line[i].back - 1 && (v = text_byte(b - 1)) < 0xF0 && a - b < 60; b--) {
        char l = window ? WINDOW_LETTER[v] : letter(v);
        if (l) typed_line[i].back[k++] = l;
    }
    typed_line[i].back[k] = 0;
    for (uint32_t b = a; n < (int)sizeof typed_line[i].rest - 1 && (v = text_byte(b)) < 0xF0; b++) {
        char l = window ? WINDOW_LETTER[v] : letter(v);
        typed_line[i].rest[n++] = l ? l : v ? '.' : ' ';
    }
    typed_line[i].rest[n] = 0;
}

/* RunText's place in its text, while it waits for a frame; 0 when it is not it that waits (then `typing` says whether a
 * window's text is being typed) */
static uint32_t text_at(void) {
    static uint32_t was;
    static int still;
    typing = 0;
    memset(typed_line, 0, sizeof typed_line);
    uint32_t sp = A(7) & 0xFFFFFF;                           /* VInt_Prepare: d0-d7, a0-a4, the return, the caller's */
    if (sp < 0xFF0000 || sp + 60 > 0xFFFFFF) return 0;
    if (rd32(sp + 52) != AFTER_VINT) return 0;
    uint32_t r = rd32(sp + 56);
    int window = r > WINTEXT_LO && r < WINTEXT_HI;
    uint32_t place = rd32(sp + 32) & 0xFFFFFF;
    if (!window && !((r > RUNTEXT_LO && r < RUNTEXT_HI) || (r > RUNTEXT3_LO && r < RUNTEXT3_HI))) return 0;
    still = place == was ? still + 1 : 0;                    /* (half a second in one place: it waits for a button) */
    was = place;
    typing = still < 30;
    if (typing)
        for (int i = 0; i < 3; i++) read_line(place - (uint32_t)i, window, i);
    if (!window) return place;
    typed_now(place);
    return 0;
}

static int log_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *v = getenv("PSIV_TRANSLATE_LOG");
        on = v && *v == '1';
    }
    return on;
}

/* box `at` of its line's boxes, with the game's text read up to byte p: shown, if the screen agrees */
static int show(const uint8_t *b, int n, const Box *first, int count, int at, int p, int two, const char *t, uint32_t id,
                const char *key) {
    const Box *q = &first[at];
    char now[256], all[256];
    int chars, k = letters(b, n, q->start, p < q->end ? p : q->end, two, now, (int)sizeof now, &chars);
    int seen = (int)strlen(key), was = last_id == id;
    /* (the letter typed in this frame may not be in the picture yet) */
    if (seen > k || seen < k - 2 || memcmp(now, key, (size_t)seen)) {
        if (letters(b, n, q->start, q->end, two, all, (int)sizeof all, NULL) != seen || strcmp(all, key)) return 0;
        chars = q->total;                                    /* the whole of it */
    }
    if (!was) {
        up = t && words_for(t, first, count, at, said, sizeof said);
        if (log_on())
            printf("translate: %08X box %d of %d (%d characters): %s\n", id, at + 1, count, q->total,
                   up ? said : t ? "(nothing for it)" : "(not in the pack)");
    }
    if (up) {
        int full = utf8_count(said);
        typed = chars >= q->total ? full : chars * full / q->total;
    }
    last_id = id;
    snprintf(last_key, sizeof last_key, "%s", key);
    return 1;
}

void translate_frame(const char *key) {
    if (!nentries) return;
    banks_ready();
    uint32_t p = text_at();
    int k = p >= 0xFF0000u + TREES && p < 0xFF0000u + TREES + TREES_MAX ? bank_now((int)(p - 0xFF0000u - TREES)) : -1;
    if (k >= 0) {
        const Bank *q = &bank[k];
        int at = (int)(p - 0xFF0000u - TREES);
        for (int i = 0; i < q->nbox; i++) {
            if (at < q->box[i].start || at > q->box[i].end + 2) continue;      /* (+ 2: past the mark that ends it) */
            int f = i, e = i + 1;
            while (f > 0 && q->box[f - 1].line == q->box[i].line) f--;
            while (e < q->nbox && q->box[e].line == q->box[i].line) e++;
            uint32_t id = (uint32_t)(k + 1) << 12 | (uint32_t)q->box[i].line;
            if (show(q->bytes, q->n, q->box + f, e - f, i - f, at, two_bytes(k), entry(id), id | (uint32_t)(i - f + 1) << 20, key)) return;
        }
    } else if (p && p < m68k_rom_size) {                     /* a short text, straight from the ROM */
        typed_now(p);
        int lo = 0, hi = nentries - 1, best = -1;            /* the pack's last one that starts at or before p */
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            if (entries[mid].id <= (uint64_t)(p | ROM_TEXT)) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        for (int j = best; j >= 0 && j > best - 2; j--) {    /* (or the one before it: at a text's end the place is the next one's start) */
            if (!(entries[j].id & ROM_TEXT) || (entries[j].id & PORT_TEXT)) break;
            uint32_t a = (uint32_t)entries[j].id & ~ROM_TEXT;
            if (p - a >= 400) break;
            Box box[16];
            int next, n = m68k_rom_size - a < 600 ? (int)(m68k_rom_size - a) : 600, at = (int)(p - a);
            int c = boxes_of(m68k_rom + a, n, 0, 0, 0, box, 16, &next);
            for (int i = 0; i < c; i++)
                if (at >= box[i].start && at <= box[i].end + 2
                    && show(m68k_rom + a, n, box, c, i, at, 0, entries[j].text, (uint32_t)entries[j].id ^ (uint32_t)i << 26, key)) return;
        }
    }
    /* not typing: the box stays as it was while its letters do (the game waits for a button, or asks yes or no) */
    if (*key && !strcmp(key, last_key)) return;
    size_t l = strlen(last_key);
    if (*key && up && l && strlen(key) <= l + 2 && !strncmp(key, last_key, l)) {   /* (its last letter came into the picture late) */
        typed = utf8_count(said);
        snprintf(last_key, sizeof last_key, "%s", key);
        return;
    }
    if (up || l) forget();
    /* a box that is simply there (the pack was read again, a rewind): by its letters, if the map has one such */
    if (strlen(key) < 6) tried[0] = 0;
    else if (strcmp(key, tried) && !p) {
        int b = bank_now(0), found = -1, other = 0;
        char all[256];
        snprintf(tried, sizeof tried, "%s", key);
        for (int i = 0; b >= 0 && i < bank[b].nbox; i++) {
            const Box *x = &bank[b].box[i];
            if (x->total < (int)strlen(key)) continue;
            letters(bank[b].bytes, bank[b].n, x->start, x->end, two_bytes(b), all, (int)sizeof all, NULL);
            if (!strcmp(all, key)) { other += found >= 0; found = i; }
        }
        if (found >= 0 && !other) {
            const Box *x = bank[b].box;
            int f = found, e = found + 1;
            while (f > 0 && x[f - 1].line == x[found].line) f--;
            while (e < bank[b].nbox && x[e].line == x[found].line) e++;
            uint32_t id = (uint32_t)(b + 1) << 12 | (uint32_t)x[found].line;
            show(bank[b].bytes, bank[b].n, x + f, e - f, found - f, x[found].end, two_bytes(b), entry(id),
                 id | (uint32_t)(found - f + 1) << 20, key);
        }
    }
}

/* ------------------------------------------------------------------ names, messages and the port's own words */
typedef struct { char *key, *text; int entry, row, next, after; } Word;   /* key: the English letters and digits, lower case; after: its message's next line */
#define BUCKETS 2048
static Word *word;
static int nwords, words_max, words_made, bucket[BUCKETS];
static int last_entry, last_row;                             /* the line of a message shown last (its next one is the likelier) */
#define RECENT 4
static int recent[RECENT];                                   /* the messages the game typed last (SHORT_TEXTS' index + 1), the latest first */
static char next_key[96];                                    /* the line under the one asked for */

static void words_forget(void) {
    for (int i = 0; i < nwords; i++) { free(word[i].key); free(word[i].text); }
    nwords = 0;
    words_made = 0;
    last_entry = -1;
    memset(recent, 0, sizeof recent);
    next_key[0] = 0;
}

static uint32_t fnv(const char *s) {
    uint32_t h = 0x811C9DC5u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 0x01000193u;
    return h;
}

static char *copy_of(const char *s, size_t n) {
    char *d = malloc(n + 1);
    if (d) { memcpy(d, s, n); d[n] = 0; }
    return d;
}

static int word_add(const char *key, const char *text, size_t n, int e, int row) {
    while (n && (*text == ' ' || *text == '\n')) { text++; n--; }
    while (n && (text[n - 1] == ' ' || text[n - 1] == '\n')) n--;
    if (strlen(key) < 2 || !n) return -1;
    if (nwords == words_max) {
        Word *w = realloc(word, (size_t)(words_max + 1024) * sizeof *w);
        if (!w) return -1;
        word = w;
        words_max += 1024;
    }
    Word *w = &word[nwords];
    w->key = copy_of(key, strlen(key));
    w->text = copy_of(text, n);
    if (!w->key || !w->text) { free(w->key); free(w->text); return -1; }
    for (char *c = w->text; *c; c++) if (*c == '\n') *c = ' ';
    w->entry = e;
    w->row = row;
    w->after = -1;
    int *at = &bucket[fnv(key) % BUCKETS];
    while (*at >= 0) at = &word[*at].next;                   /* (the first of two that read the same comes first) */
    w->next = -1;
    *at = nwords++;
    return nwords - 1;
}

/* the pack's words for each name and message of the ROM's it has, under their English */
static void words_ready(void) {
    if (words_made) return;
    words_made = 1;
    for (int i = 0; i < BUCKETS; i++) bucket[i] = -1;
    for (int i = 0; i < N_SHORT_TEXTS; i++) {
        const ShortText *q = &SHORT_TEXTS[i];
        const char *t = entry(q->at | ROM_TEXT), *line[3] = {NULL, NULL, NULL};
        if (!t) continue;
        char key[3][48], all[144];
        uint32_t at = q->at;
        int rows = 0, n = 0;
        all[0] = 0;
        for (; rows < 3 && q->len[rows]; rows++) {
            int k = 0;
            for (int j = 0; j < q->len[rows]; j++) {
                int v = rom(at + (uint32_t)j);
                char l = q->dialogue ? letter(v) : WINDOW_LETTER[v];
                if (l && k < 47) key[rows][k++] = l;
            }
            key[rows][k] = 0;
            strcat(all, key[rows]);
            at += q->len[rows] + 1u;
        }
        for (const char *c = t; c && n < 3; n++) {           /* the translation's lines */
            line[n] = c;
            c = strchr(c, '\n');
            if (c) c++;
        }
        int have = n;
        if (rows == 1) word_add(all, t, strlen(t), i, 0);
        else {
            word_add(all, t, strlen(t), i, 0);
            for (int r = 0, before = -1, w; r < rows; r++, before = w) {
                if (have >= rows) {                          /* a line for each of the game's (the last takes what is over) */
                    const char *e = r + 1 < rows ? strchr(line[r], '\n') : line[r] + strlen(line[r]);
                    w = word_add(key[r], line[r], (size_t)(e - line[r]), i, r);
                } else {                                     /* fewer: its words shared out, as the game's lines are long */
                    size_t len = strlen(t), from = r ? len * strlen(key[0]) / (strlen(all) ? strlen(all) : 1) : 0, to = len;
                    if (!r) to = len * strlen(key[0]) / (strlen(all) ? strlen(all) : 1);
                    while (from && from < len && t[from - 1] != ' ') from++;
                    while (to < len && to && t[to - 1] != ' ') to++;
                    w = word_add(key[r], t + from, to - from, i, r);
                }
                if (w >= 0 && before >= 0) word[before].after = w;
            }
        }
    }
}

/* the game is typing the ROM's text at p: which message that is */
static void typed_now(uint32_t p) {
    static int at;                                           /* (the one it was last time: mostly the same) */
    for (int i = -1; i < N_SHORT_TEXTS; i++) {
        int k = i < 0 ? at : i;
        const ShortText *q = &SHORT_TEXTS[k];
        uint32_t end = q->at;
        for (int r = 0; r < 3 && q->len[r]; r++) end += q->len[r] + 1u;
        if (p < q->at || p >= end) continue;
        at = k;
        if (recent[0] == k + 1) return;
        memmove(recent + 1, recent, sizeof recent - sizeof recent[0]);
        recent[0] = k + 1;
        return;
    }
}

/* s's letters and digits, lower case; 0 if it has others than the game's (words already translated) */
static int key_of(const char *s, size_t n, char *out, size_t max) {
    size_t k = 0;
    out[0] = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) { if (k + 1 >= max) { out[0] = 0; return 0; } out[k++] = (char)c; }
        else if (c >= 0x80) {
            if (c == 0xE2 && i + 2 < n) i += 2;              /* (a typographic quote or dash) */
            else if (c == 0xC2 && i + 1 < n) i += 1;
            else { out[0] = 0; return 0; }
        }
    }
    out[k] = 0;
    return k >= 2;
}

static int typed_lately(int e) {
    for (int i = 0; i < RECENT; i++) if (recent[i] == e + 1) return 1;
    return 0;
}

static const char *look(const char *key) {
    const Word *best = NULL;
    int rank = 0;
    for (int i = bucket[fnv(key) % BUCKETS]; i >= 0; i = word[i].next) {
        const Word *w = &word[i];
        if (strcmp(w->key, key)) continue;
        int next = w->entry == last_entry && w->row == last_row + 1;
        if (w->row && !next && strlen(key) < 5) continue;    /* (a message's second line that is one short word, "the": only after its first) */
        int under = next_key[0] && w->after >= 0 && !strcmp(word[w->after].key, next_key);
        int r = next ? 5 : under ? 4 : typed_lately(w->entry) ? 3 : !w->row ? 2 : 1;   /* (a line of its own before another's second) */
        if (r > rank) { best = w; rank = r; }                /* (else the first of them) */
    }
    if (!best) return NULL;
    last_entry = best->entry;
    last_row = best->row;
    return best->text;
}

const char *translate_word(const char *s) {
    char key[96];
    if (!s || !*s) return NULL;
    if (!nentries) return own_entry(fnv(s) | PORT_TEXT);      /* (the cartridge's own language, if not English) */
    const char *t = entry(fnv(s) | PORT_TEXT);
    if (!t) t = ui_entry(fnv(s) | PORT_TEXT);              /* (the player's language, before a guess from the pack's words) */
    if (t) return t;
    words_ready();
    t = nwords && key_of(s, strlen(s), key, sizeof key) ? look(key) : NULL;
    return t ? t : own_entry(fnv(s) | PORT_TEXT);
}

/* the characters either side of a join: of a script that puts no blanks between words (Chinese, Japanese)? */
static uint32_t char_at(const char *s) {
    const unsigned char *c = (const unsigned char *)s;
    if (c[0] < 0x80) return c[0];
    if (c[0] < 0xE0) return (uint32_t)(c[0] & 0x1F) << 6 | (c[1] & 0x3F);
    if (c[0] < 0xF0) return (uint32_t)(c[0] & 0x0F) << 12 | (uint32_t)(c[1] & 0x3F) << 6 | (c[2] & 0x3F);
    return 0x20000;
}
static int unspaced(uint32_t c) {
    return (c >= 0x2E80 && c < 0xA000) || (c >= 0xF900 && c < 0xFB00) || (c >= 0xFE30 && c < 0xFE50) || (c >= 0xFF00 && c < 0xFFE0) || c >= 0x20000;
}
static int letter_of(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int tight(const char *left, size_t k, const char *right) {
    if (k) do k--; while (k && ((unsigned char)left[k] & 0xC0) == 0x80);
    return unspaced(char_at(left + k)) || unspaced(char_at(right));
}

/* words t with a number in their gap (two blanks or more; U+3000 is one); 0: they have none */
static int number_in(const char *t, const char *num, int digits, char *out, size_t n) {
    for (const char *g = t; *g;) {
        const char *e = g;
        int blanks = 0;
        for (;; blanks++) {
            if (*e == ' ') e++;
            else if (!strncmp(e, "\xE3\x80\x80", 3)) e += 3;
            else break;
        }
        if (blanks < 2) { g = blanks ? e : g + 1; continue; }
        char number[16];
        snprintf(number, sizeof number, "%.*s", digits < 15 ? digits : 15, num);
        snprintf(out, n, "%.*s%s%s%s%s", (int)(g - t), t, tight(t, (size_t)(g - t), number) ? "" : " ", number,
                 tight(number, strlen(number), e) ? "" : " ", e);
        return 1;
    }
    return 0;
}

/* A line with a number in it where the game's text has a gap for one ("Strength is   UP" + 3): the pack's words for
 * the line without it, the number in the gap they have. 1 if so. */
static int with_number(const char *s, char *out, size_t n) {
    const char *num = NULL, *numend = NULL;
    for (const char *c = s; *c;) {
        while (*c == ' ') c++;
        const char *e = c;
        int digits = 1;
        while (*e && *e != ' ') { digits &= *e >= '0' && *e <= '9'; e++; }
        if (e > c && digits) {
            if (num) return 0;
            num = c;
            numend = e;
        }
        c = e;
    }
    char rest[160], key[96];
    if (!num || num == s || !*numend) return 0;
    snprintf(rest, sizeof rest, "%.*s%s", (int)(num - s), s, numend);
    if (!key_of(rest, strlen(rest), key, sizeof key)) return 0;
    for (int i = bucket[fnv(key) % BUCKETS]; i >= 0; i = word[i].next) {
        if (strcmp(word[i].key, key) || !number_in(word[i].text, num, (int)(numend - num), out, n)) continue;
        return 1;
    }
    return 0;
}

int translate_whole(const char *s, char *out, size_t n) {
    const char *t = translate_word(s);
    if (t) snprintf(out, n, "%s", t);
    return t || (nentries && nwords && with_number(s, out, n));
}

void translate_next_line(const char *s) { key_of(s ? s : "", s ? strlen(s) : 0, next_key, sizeof next_key); }

static int phrase(const char *s, char *out, size_t n);

/* s as a line the game is in the middle of typing -- it ends with what stands before its place in the text --: the
 * translation of the whole line, as much of it as is typed */
static int half_typed(const char *s, char *out, size_t n) {
    char key[128], full[256], before[256];
    if (!typing || next_key[0]) return 0;
    key_of(s, strlen(s), key, sizeof key);
    size_t len = strlen(key);
    for (int i = 0; len && i < 3; i++) {                     /* (its last letters may not be in the window yet) */
        const char *back = typed_line[i].back, *rest = typed_line[i].rest;
        size_t m = 0, left = 0;
        while (m < len && back[m] && back[m] == key[len - 1 - m]) m++;
        if (!m || (m < len && back[m])) continue;
        for (const char *c = rest; *c; c++) left += *c != ' ' && *c != '.';
        snprintf(full, sizeof full, "%s%s", s, rest);
        if (phrase(full, out, n) < 2) continue;
        int first = 0, all = utf8_count(out);
        if (m < len) {                                       /* what stood there before it (a name): whole */
            size_t k = 0, at = 0;
            while (s[at] && k < len - m) { k += letter_of(s[at]) || (s[at] >= '0' && s[at] <= '9'); at++; }
            char name[128];
            snprintf(name, sizeof name, "%.*s", (int)at, s);
            if (phrase(name, before, sizeof before)) first = utf8_count(before);
            if (first > all) first = all;
        }
        int chars = first + (int)(((size_t)(all - first) * m + m + left - 1) / (m + left));
        for (char *c = out; *c; c++)
            if (((unsigned char)*c & 0xC0) != 0x80 && !chars--) { *c = 0; break; }
        return 1;
    }
    return 0;
}

int translate_phrase(const char *s, char *out, size_t n) {
    int any = half_typed(s, out, n) || phrase(s, out, n);
    next_key[0] = 0;
    return any;
}

/* 2: all of it is known, 1: some, 0: none */
static int phrase(const char *s, char *out, size_t n) {
    const char *t = translate_word(s), *at[33], *upto[33];
    int words = 0, any = 0, other = 0;
    if (t) { snprintf(out, n, "%s", t); return 2; }
    if (!nentries) return 0;
    words_ready();
    if (!nwords) return 0;
    if (with_number(s, out, n)) return 2;
    for (const char *c = s; *c && words < 32;) {             /* its words; a colon ends one ("Chaz:Attack"), a single letter too ("A-Macro") */
        while (*c == ' ') c++;
        if (!*c) break;
        at[words] = c;
        while (*c && *c != ' ' && *c != ':' && !(*c == '-' && c == at[words] + 1)) c++;
        if (*c == ':') c++;
        upto[words++] = c;
    }
    size_t k = 0;
    for (int i = 0; i < words;) {
        int j = words, spaced = k && at[i] > s && at[i][-1] == ' ';
        char key[96];
        for (; j > i; j--) {                                 /* the most words from here that are known */
            t = key_of(at[i], (size_t)(upto[j - 1] - at[i]), key, sizeof key) ? look(key) : NULL;
            if (t) break;
        }
        const char *from = at[i], *to = upto[i];
        int colon = 0;
        if (j > i) {
            colon = upto[j - 1][-1] == ':' && *t && t[strlen(t) - 1] != ':';
            from = t;
            to = t + strlen(t);
            any = 1;
            i = j;
        } else {
            for (const char *c = at[i]; c < upto[i]; c++) other |= letter_of(*c);   /* (a number, a mark: the same in any language) */
            i++;
        }
        if (k + (size_t)(to - from) + 3 >= n) break;
        if (spaced && !tight(out, k, from)) out[k++] = ' ';
        memcpy(out + k, from, (size_t)(to - from));
        k += (size_t)(to - from);
        if (colon) out[k++] = ':';
    }
    out[k] = 0;
    return any && !other ? 2 : any;
}

const char *translate_caption(const char *s) {
    static char words[512];
    char key[96], all[256];
    const char *t = translate_word(s);
    if (t) return t;
    if (!nentries || !key_of(s, strlen(s), key, sizeof key)) return NULL;
    banks_ready();
    int b = bank_now(0);
    for (int i = 0; b >= 0 && i < bank[b].nbox; i++) {
        const Box *x = &bank[b].box[i];
        if (x->total < (int)strlen(key)) continue;
        letters(bank[b].bytes, bank[b].n, x->start, x->end, two_bytes(b), all, (int)sizeof all, NULL);
        if (strcmp(all, key)) continue;
        t = entry((uint32_t)(b + 1) << 12 | (uint32_t)x->line);
        if (!t || !words_for(t, x, 1, 0, words, sizeof words)) return NULL;
        for (char *c = words; *c; c++) if (*c == '\n') *c = ' ';
        return words;
    }
    return NULL;
}

/* the next conversion of a format: its length (at *p), 0 at the end */
static int conversion(const char **p) {
    while (**p) {
        if (**p != '%') { (*p)++; continue; }
        const char *c = *p + 1;
        if (*c == '%') { *p = c + 1; continue; }
        while (*c && strchr("-+ 0#.123456789lhz", *c)) c++;
        return *c ? (int)(c + 1 - *p) : 1;
    }
    return 0;
}

const char *translate_format(const char *fmt) {
    const char *t = nentries ? entry(fnv(fmt) | PORT_TEXT) : NULL;
    if (!t) t = own_entry(fnv(fmt) | PORT_TEXT);
    const char *a = fmt, *b = t;
    if (!t) return fmt;
    for (;;) {
        int x = conversion(&a), y = conversion(&b);
        if (!x && !y) return t;
        if (!x || !y || a[x - 1] != b[y - 1]) return fmt;          /* (one with other numbers or names in it: not taken) */
        if (a[x - 1] != 's' && (x != y || memcmp(a, b, (size_t)x))) return fmt;
        /* (a %s may be given a width or a precision: "%.0s" leaves out the English's plural "s" in a language without one) */
        a += x;
        b += y;
    }
}
