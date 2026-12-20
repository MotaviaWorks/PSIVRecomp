/*
 * A fan translation's patch, read into a translation pack.
 *
 * Fan translations of Phantasy Star IV come as patches (.ips, or .bps) for the USA ROM; the port can't run a patched ROM (its
 * program is the USA cartridge's own, translated), but it shows a translation pack's words in the game's place. This
 * applies a patch to a copy of the player's own ROM, in memory, and reads its words the way the game would: the dialogue
 * banks wherever the patch put them (through every pointer the game has to them), the names and messages, and the
 * letters a patch added to the fonts (an e with an accent, an n with a tilde, the upside-down ? and !), each read as
 * the letter it is drawn to be. What it can't read (a patch that stores its text another way) it says.
 *
 * A patch for the Japanese cartridge has its words in that cartridge's places: the Russian translation's are known, and
 * go into the same pack, for the USA game (ipsimport_ru.h). Others of that kind are told apart and refused.
 *
 * The pack holds the patch's translators' words: the launcher marks it as the player's own, not to be shared without
 * them.
 */
#ifndef PSIV_IPSIMPORT_H
#define PSIV_IPSIMPORT_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int lines, lines_changed;           /* the dialogue's lines with words, and those the patch changed */
    int banks_moved, banks_unread;      /* banks the patch put elsewhere; banks it can't read (their numbers: unread) */
    int banks_raw;                      /* banks it keeps unpacked (read straight from the ROM, as the game then does) */
    int banks_found;                    /* banks found past their lost pointers, right after the bank before them */
    int japanese;                       /* the patch was made for the Japanese cartridge */
    int lines_laid;                     /* lines with other pages than the game's, laid out in the game's boxes */
    int shorts_unread;                  /* names and messages not taken: what the patch has there isn't words */
    int font_code_changed;              /* it changes how the game draws its letters (GetFontGraphics) */
    char unread[64];
    int shorts, shorts_changed;         /* names and messages, and those the patch changed */
    char letters[160];                  /* the letters the patch added, as UTF-8 ("é ñ ¿ ...") */
    int unknown;                        /* letters (codes) it couldn't tell, each shown as ? */
    char unknown_codes[96];
    uint32_t patched_size;              /* the ROM's size with the patch */
} IpsReport;

/* rom: the USA ROM (verified). The pack (malloc'd, UTF-8, the tools/translate format) in *pack; the language line from
 * `language`, the patch's name in its heading. 0 on failure (why in err); else the number of entries. */
int ipsimport_make(const uint8_t *rom, uint32_t rom_size, const uint8_t *patch, size_t patch_len, const char *language,
                   const char *patch_name, char **pack, size_t *pack_len, IpsReport *rep, char *err, size_t errn);

/* a patch (IPS) made for the Japanese cartridge, not the USA one: 1 */
int ipsimport_for_japanese(const uint8_t *patch, size_t patch_len);

/* The patched ROM itself: the patch applied to the USA ROM (rom), into out (room for out_cap bytes: 8 MB is enough).
 * Its size in *size; 0 on failure (why in err) */
int ipsimport_apply(const uint8_t *rom, uint32_t rom_size, const uint8_t *patch, size_t patch_len, uint8_t *out,
                    uint32_t out_cap, uint32_t *size, char *err, size_t errn);

/* the report as a few lines for a person */
void ipsimport_describe(const IpsReport *rep, char *out, size_t n);

#endif
