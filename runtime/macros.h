/*
 * Macro templates (Enhanced): ready-made macros for whoever is in the party,
 * and macros that keep up with it.
 *
 * The game has eight macros of up to five turns (Macro_Data, $FFF444: who,
 * what they do, with which technique, skill or item). Each one that is set
 * always holds the whole party, and the game keeps it so in the plainest way:
 * when someone leaves, their turn is taken out of all eight; when someone
 * joins, a plain Attack is put at the end of all eight. The story changes the
 * party some twenty times, so a set made with care comes apart again and again
 * (PsiLok, 2026-12-25: "a template menu based on the roster and it's skill so
 * players can quickly manage their macros since they like to reset everytime
 * the roster changes").
 *
 * Two things here:
 *
 * -- Ready-made macros, worked out for the party as it stands: from what each
 *    one knows, their strength and TP, by the ROM's own tables (nothing of the
 *    game's is kept here). Everyone attacks; all enemies; one enemy; healing;
 *    raising the party; weakening the enemies ... and each of the game's
 *    combinations the party can do now, its members in the order that makes it
 *    likeliest to come off. The combinations are the player's to discover: one
 *    is only there once it has come off in a battle.
 *
 * -- Macros that keep up (macros_frame): the port remembers what each one did
 *    in each macro, so whoever comes back takes their old turn again; and a
 *    ready-made macro is made anew for the new party. Only the game's own
 *    macros are ever written, only on the field, and always so that each one
 *    set holds the whole party, once each, as the game needs it.
 */
#ifndef PSIV_MACROS_H
#define PSIV_MACROS_H

#include <stdint.h>

#define MACROS_N     8
#define MACRO_LEN    20               /* 5 turns: who, command (1 attack, 2 technique, 3 skill, 4 item, 5 defend), its ID, 0 */
#define MACROS_SIZE  (MACROS_N * MACRO_LEN)

typedef struct { uint8_t id, c[0x80]; } MacroMember;                    /* 0 Chaz .. 10 Seth; their block as the game keeps it */
typedef struct { int n; MacroMember m[5]; uint8_t items[40]; } MacroParty;

/* what a macro is made from */
enum {
    MP_OWN,                           /* the player's own */
    MP_ATTACK, MP_ALL, MP_ONE, MP_SKILLS, MP_HEAL, MP_REVIVE, MP_RAISE, MP_WEAKEN, MP_GUARD,
    MP_COMBO,                         /* + 0 .. 13: the game's combinations, in its order */
    MP_END = MP_COMBO + 14
};
const char *macros_name(int plan);    /* "Everyone attacks", "Grand Cross" */
const char *macros_about(int plan);   /* one line on it */

/* the party on the field, from the game's memory */
void macros_party_now(MacroParty *p);

/* the turns (MACRO_LEN bytes) of a plan for this party; 0: it can't be done by them */
int  macros_make(const MacroParty *p, int plan, uint8_t *turns);
/* the plans this party can do, in the order they are listed; returns how many */
int  macros_list(const MacroParty *p, uint8_t *plans, int cap);
/* a whole set: `plans` gets what each of the eight is made from (0: none left for it, its turns empty); returns how many */
int  macros_fill(const MacroParty *p, uint8_t *set, uint8_t *plans);
/* how many times over it can be played: with the TP and uses they have now, or (full) at their most; 99: as often as you like */
int  macros_rounds(const MacroParty *p, const uint8_t *turns, int full);
/* a combination's: how often of 100 it comes off, about (-1: not one); and who takes part (bit n: character n) */
int  macros_often(const MacroParty *p, int plan);
int  macros_in_combo(const MacroParty *p, int plan);
/* can this one do that (their techniques, skills, what they wear and the party carries)? */
int  macros_can(const MacroParty *p, int k, int cmd, int id);

/* The combinations found: one is in macros_list and macros_fill only once it has come off, in any battle there is (the Boss
 * Arena's and Wave Mode's too: macros_frame looks), and stays from then on. What the player knows, so of no save. */
#define MACROS_COMBOS 14
int  macros_found(int plan);          /* that one? */
int  macros_found_count(void);
unsigned macros_found_news(void);     /* those found since it was last asked: bit n the n-th (MP_COMBO + n) */
void macros_find(int plan);           /* found now, as when it comes off */

/* The game's macros as they stand, and what each was made from. */
void macros_now(uint8_t *set, uint8_t *plans);
/* the name of a ready-made macro, for as long as the letter holds it ("Grand Cross"); NULL: the player's own, or empty, or
 * one this party can't do (it is made again once they can) */
const char *macros_label(int slot);
/* The game's macros written: all eight, or one. Turns that don't hold this party, once each, are made to first; an
 * empty macro stays empty. With the letters' window up, the game draws it again. */
void macros_write(const uint8_t *set, const uint8_t *plans);
void macros_put(int slot, const uint8_t *turns, int plan);
/* can they be written now? Not while Chaz walks alone and the macros still hold the others, as twice in the story: the
 * game puts the party back without a look at them, and what was written then would lack everyone else */
int  macros_settled(void);
/* the game's Macros screen is up, its letters under the cursor: the time to write them; and the letter it is on */
int  macros_window_up(void);
int  macros_window_letter(void);

/* Keeping up with the party. macros_frame, once a frame after the game's: 1 when it wrote macros because the party
 * changed. Off, or suspended (the Boss Arena, Wave Mode), it touches nothing. macros_moment: the game was just
 * taken to another moment (a rewind): what it finds there is as it should be. */
void macros_set_keep(int on);
void macros_suspend(int s);
void macros_moment(void);
int  macros_frame(void);
/* The memory of it goes with each save, in a file beside them (never in the save), a line a slot, and a line for the
 * combinations found: where it is, and a save made now (slot: 0 to 11 the player's, 12 the auto save) */
void macros_set_file(const char *path);
void macros_saved(int slot);

#endif
