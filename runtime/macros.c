/*
 * Macro templates: see macros.h.
 */
#include "macros.h"
#include "cart.h"
#include "m68k.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* RAM ($FFxxxx); see the disassembly's ps4.constants.asm */
#define GAME_MODE    0xEF00u          /* Game_Mode_Index: $C the field */
#define FIELD_ROUTINE 0xEC20u         /* 0 the party walks free, 4 the camp's menu, $C an event */
#define COMMAND_NOW  0x4146u          /* what the one whose turn it is does, and its ID: 1 to 5 as in a macro, 8 a combination */
#define FIGHTERS     0x4400u          /* $40 each, the party's five first; their routine at 2 ($11: Character_DoCombo) */
#define WINDOW_INDEX 0xEC90u          /* $E2: the macros' letters */
#define WINDOW_ROW   0xEC9Fu          /* Window_Option_Index_2: the letter under the cursor */
#define WINDOWS_OPEN 0xEC9Au
#define WINDOW_INIT  0xEC9Bu          /* Window_Init_Flag: bit 0 clear, the window on top is drawn anew */
#define MACRO_SET_UP 0xE306u          /* turns given so far, while one is being set up */
#define MACRO_BUSY   0xE325u          /* bit 0: ... and the next one is on its way */
#define PARTY_SLOTS  0xF40Au          /* five IDs, $FF: none */
#define INVENTORY    0xF410u
#define MONEY        0xF438u
#define MACRO_DATA   0xF444u
#define CHAR_STATS   0xF500u          /* $80 a character */

/* in a character's block. Each of strength, mental power, agility and dexterity is three bytes: their own, with what
 * they wear, and in battle; the powers are words, theirs with what they wear and in battle */
#define C_PROFESSION 0x06
#define C_EXP        0x0A
#define C_MAX_HP     0x10
#define C_TP         0x12
#define C_MAX_TP     0x14
#define C_STRENGTH   0x19
#define C_MENTAL     0x1C
#define C_AGILITY    0x1F
#define C_DEXTERITY  0x22
#define C_ATTACK     0x24
#define C_DEFENSE    0x28
#define C_MAGIC_DEF  0x2C
#define C_WORN       0x4C             /* right hand, left hand, head, body */
#define C_TECHS      0x52
#define C_SKILLS     0x62
#define C_USES       0x6A             /* two bytes a skill: uses left, and at the most */
#define AN_ANDROID   4                /* (ProfessionID_Android; ANDROID alone is the NDK's word) */

/* the ROM's tables */
#define TECH_DATA    RA(0x2A9BE8u)    /* 8 bytes from ID 1: effect, TP, who may be aimed at, power, -, element */
#define SKILL_DATA   RA(0x2A9D28u)    /* ... the same, but the stat it goes by (bit 7: a weapon is needed) for the TP */
#define ITEM_DATA    RA(0x2A8E28u)    /* 22 bytes from ID 1: effect, power, who ...; the kind at $A */
#define COMBO_SETUPS RA(0x28549Cu)    /* 14 lists: how many take part (bit 7: in this order), then who does what */

enum { CMD_NONE, CMD_ATTACK, CMD_TECH, CMD_SKILL, CMD_ITEM, CMD_DEFEND };

static unsigned r8(unsigned a) { return m68k_ram[a & 0xFFFF]; }
static unsigned r16(unsigned a) { return (unsigned)(m68k_ram[a & 0xFFFF] << 8 | m68k_ram[(a + 1) & 0xFFFF]); }
static int word(const uint8_t *p) { return p[0] << 8 | p[1]; }

/* ------------------------------------------------------------------ the party */
void macros_party_now(MacroParty *p) {
    memset(p, 0, sizeof *p);
    for (unsigned i = 0; i < 5; i++) {
        unsigned id = r8(PARTY_SLOTS + i);
        if (id > 10) continue;
        p->m[p->n].id = (uint8_t)id;
        memcpy(p->m[p->n].c, &m68k_ram[CHAR_STATS + id * 0x80u], 0x80);
        p->n++;
    }
    memcpy(p->items, &m68k_ram[INVENTORY], 40);
}
static int place_of(const MacroParty *p, int id) {
    for (int k = 0; k < p->n; k++) if (p->m[k].id == id) return k;
    return -1;
}
static int android(const MacroMember *m) { return word(m->c + C_PROFESSION) == AN_ANDROID; }

static int item_kind(int id) { return id > 0 && m68k_rom ? m68k_rom[ITEM_DATA + (uint32_t)(id - 1) * 22u + 0xA] : 0; }
/* what an Attack is to them: 0 nothing to attack with, 1 one enemy, 2 all of them (a slasher, a gun) -- as the game
 * looks: the right hand's, then the left's */
static int weapon(const MacroMember *m) {
    for (int h = 0; h < 2; h++) {
        int k = item_kind(m->c[C_WORN + h]);
        if (k >= 1 && k <= 4) return k == 2 || k == 4 ? 2 : 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ what one can do */
typedef struct { int cmd, id, effect, target, worth, cost, rounds; } Art;   /* rounds: how often, at their fullest */

/* the stat a skill goes by (the game's list of them) */
static int stat(const MacroMember *m, int which) {
    static const uint8_t AT[8] = {0, C_STRENGTH, C_MENTAL, C_AGILITY, C_DEXTERITY, C_ATTACK, C_DEFENSE, C_MAGIC_DEF};
    which &= 7;
    return !which ? 0 : which < 5 ? m->c[AT[which]] : word(m->c + AT[which]);
}
/* One technique or skill, if it is of use in a battle. `worth`: what it does on the average, the enemy's defense left
 * out -- the game adds the stat and the power, whether it hurts (Battle_CalculateDamage) or heals (Battle_CalcHealing) */
static int art_of(const MacroMember *m, int cmd, int slot, Art *a) {
    int id = m->c[(cmd == CMD_TECH ? C_TECHS : C_SKILLS) + slot];
    if (!id || !m68k_rom) return 0;
    const uint8_t *d = m68k_rom + (cmd == CMD_TECH ? TECH_DATA : SKILL_DATA) + (uint32_t)(id - 1) * 8u;
    if (!(d[2] & 0x10)) return 0;                                          /* (the camp's only: Hinas, Ryuka) */
    a->cmd = cmd;
    a->id = id;
    a->effect = d[0];
    a->target = d[2] & 15;
    if (cmd == CMD_TECH) {
        a->worth = m->c[C_MENTAL] + d[3];
        a->cost = d[1];
        a->rounds = d[1] ? word(m->c + C_MAX_TP) / d[1] : 99;
    } else {
        if ((d[1] & 0x80) && !weapon(m)) return 0;
        a->worth = stat(m, d[1] & 0x7F) + d[3];
        a->cost = 0;
        a->rounds = m->c[C_USES + 2 * slot + 1];
    }
    return a->rounds > 0;
}
static int arts_of(const MacroMember *m, Art *a) {                         /* room for 24 */
    int n = 0;
    for (int j = 0; j < 16; j++) n += art_of(m, CMD_TECH, j, &a[n]);
    for (int j = 0; j < 8; j++) n += art_of(m, CMD_SKILL, j, &a[n]);
    return n;
}
static Art attack_of(const MacroMember *m) {                               /* (unarmed: they guard) */
    Art a = {CMD_ATTACK, 0, 1, 1, word(m->c + C_ATTACK), 0, 99};
    int w = weapon(m);
    if (!w) a.cmd = CMD_DEFEND, a.worth = 0;
    a.target = w == 2 ? 2 : 1;
    return a;
}

int macros_can(const MacroParty *p, int k, int cmd, int id) {
    if (k < 0 || k >= p->n) return 0;
    const MacroMember *m = &p->m[k];
    if (cmd == CMD_ATTACK || cmd == CMD_DEFEND) return 1;
    if (!id) return 0;
    if (cmd == CMD_TECH) { for (int j = 0; j < 16; j++) if (m->c[C_TECHS + j] == id) return 1; return 0; }
    if (cmd == CMD_SKILL) { for (int j = 0; j < 8; j++) if (m->c[C_SKILLS + j] == id) return 1; return 0; }
    if (cmd == CMD_ITEM) {
        for (int j = 0; j < 4; j++) if (m->c[C_WORN + j] == id) return 1;
        for (int j = 0; j < 40; j++) if (p->items[j] == id) return 1;
    }
    return 0;
}

int macros_rounds(const MacroParty *p, const uint8_t *turns, int full) {
    int least = 99;
    for (int t = 0; t < 5; t++) {
        const uint8_t *e = turns + 4 * t;
        int k = place_of(p, e[0]), r = 99;
        if (!e[1] || k < 0) continue;
        const uint8_t *c = p->m[k].c;
        if (e[1] == CMD_TECH && m68k_rom) {
            int cost = m68k_rom[TECH_DATA + (uint32_t)(e[2] - 1) * 8u + 1];
            if (cost) r = word(c + (full ? C_MAX_TP : C_TP)) / cost;
        } else if (e[1] == CMD_SKILL) {
            for (int j = 0; j < 8; j++) if (c[C_SKILLS + j] == e[2]) r = c[C_USES + 2 * j + (full != 0)];
        }
        if (r < least) least = r;
    }
    return least;
}

/* ------------------------------------------------------------------ ready-made macros */
/* The order they act in. The game lets everyone act by their speed, with luck in it, then goes down the macro and
 * brings each one who would have acted before the one above them back to right behind (Battle_OrderTurns): fastest
 * first holds no one up. */
static int speed(const MacroParty *p, int k) { return p->m[k].c[C_AGILITY]; }
typedef struct { int k; Art a; int first; } Move;                          /* first: those acting before the rest */
static void lay_out(const MacroParty *p, Move *mv, int n, uint8_t *turns) {
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0; j--) {
            Move *x = &mv[j - 1], *y = &mv[j];
            if (x->first > y->first || (x->first == y->first && speed(p, x->k) >= speed(p, y->k))) break;
            Move t = *x; *x = *y; *y = t;
        }
    memset(turns, 0, MACRO_LEN);
    for (int i = 0; i < n && i < 5; i++) {
        uint8_t *e = turns + 4 * i;
        e[0] = p->m[mv[i].k].id;
        e[1] = (uint8_t)mv[i].a.cmd;
        e[2] = (uint8_t)mv[i].a.id;
    }
}
/* of two ways to hurt or heal: the better, one that can't be kept up counting for less */
static int better(int worth_a, const Art *a, int worth_b, const Art *b, int rounds) {
    int fa = a->rounds >= rounds, fb = b->rounds >= rounds;
    if (fa != fb) return fa;
    return worth_a != worth_b ? worth_a > worth_b : a->cost < b->cost;
}

enum { AIM_ALL, AIM_ONE, AIM_FREE };
/* their best blow: against a group of enemies, against one, or without TP */
static Art best_blow(const MacroMember *m, int aim) {
    Art a[24], best = attack_of(m);
    int n = arts_of(m, a), top = best.worth;
    for (int i = 0; i < n; i++)
        if (a[i].effect == 1 && a[i].target == 1 && a[i].worth > top) top = a[i].worth;
    int guard = top * 3 / 10;                        /* (a defense to get through: small blows on many count for little) */
    #define BLOW(x) (((x).worth > guard ? (x).worth - guard : 0) * (aim != AIM_ONE && (x).target == 2 ? 5 : 2) - 2 * (x).cost)
    int w = BLOW(best);
    for (int i = 0; i < n; i++) {
        if (a[i].effect != 1 || (a[i].target != 1 && a[i].target != 2)) continue;
        if (aim == AIM_FREE && a[i].cmd == CMD_TECH) continue;
        if (a[i].rounds < 3 && best.rounds >= 3 && best.cmd != CMD_DEFEND) continue;   /* (gone after a round or two) */
        int v = BLOW(a[i]);
        if (v > w) { best = a[i]; w = v; }
    }
    #undef BLOW
    return best;
}
static int make_blows(const MacroParty *p, int aim, uint8_t *turns) {
    Move mv[5];
    int all = 0;
    for (int k = 0; k < p->n; k++) {
        mv[k] = (Move){k, best_blow(&p->m[k], aim), 0};
        all |= mv[k].a.target == 2;
    }
    lay_out(p, mv, p->n, turns);
    return all || aim != AIM_ALL;                    /* (no one here can: it would only be "one enemy" again) */
}

/* healing: the whole party's before one's (in a macro the game itself picks whoever is hurt the most) */
static int best_heal(const MacroParty *p, int k, Art *out) {
    Art a[24];
    int n = arts_of(&p->m[k], a), found = 0, w = 0, humans = 0, hp = 0;
    for (int i = 0; i < p->n; i++) { humans += !android(&p->m[i]); hp += word(p->m[i].c + C_MAX_HP); }
    hp = p->n ? hp / p->n : 1;
    for (int i = 0; i < n; i++) {
        int many;
        if (a[i].effect != 0x12 && a[i].effect != 0x17) continue;
        switch (a[i].target) {
        case 5: many = humans; break;
        case 9: many = p->n; break;
        case 4: case 8: many = humans ? 1 : 0; break;
        case 3: many = 1; break;
        default: many = 0; break;
        }
        int v = (a[i].worth < hp ? a[i].worth : hp) * many;
        if (v <= 0) continue;
        if (!found || better(v, &a[i], w, out, 2)) { *out = a[i]; w = v; found = 1; }
    }
    return found;
}
static int make_heal(const MacroParty *p, int revive, uint8_t *turns) {
    Move mv[5];
    int healers = 0, who = -1, up_worth = 0;
    Art up = {0};
    if (revive)                                      /* one brings the fallen back: who can do it best, then who heals least else */
        for (int k = 0; k < p->n; k++) {
            Art a[24], h;
            int n = arts_of(&p->m[k], a), heals = best_heal(p, k, &h) ? h.worth : 0;
            for (int i = 0; i < n; i++) {
                if ((a[i].effect != 0x15 && a[i].effect != 0x16) || a[i].target != 4) continue;
                int v = (a[i].effect == 0x16 ? 5000 : 4000) - heals * 4 + speed(p, k);
                if (who < 0 || better(v, &a[i], up_worth, &up, 2)) { up = a[i]; who = k; up_worth = v; }
            }
        }
    if (revive && who < 0) return 0;
    for (int k = 0; k < p->n; k++) {
        Art h;
        if (k == who) { mv[k] = (Move){k, up, 2}; continue; }              /* first: the others can heal who gets up */
        if (best_heal(p, k, &h)) { mv[k] = (Move){k, h, 1}; healers++; }
        else mv[k] = (Move){k, attack_of(&p->m[k]), 0};
    }
    if (!revive && !healers) return 0;
    lay_out(p, mv, p->n, turns);
    return 1;
}

/* Raising the party, weakening the enemies: a different thing each. None of them adds to itself (each sets the stat
 * from its plain value), so two of the same would be a turn lost: of all the ways to share them out, the one that does
 * the most. */
static int raise_weight(const Art *a) {
    int all = a->target == 9 || a->target == 5 || a->target == 2;
    switch (a->effect) {
    case 0x0A: return all ? 100 : 40;                /* defense */
    case 0x0C: return all ? 90 : 35;                 /* agility */
    case 0x0B: return all ? 80 : 30;                 /* defense against techniques */
    case 0x09: return a->target == 3 ? 45 : 70;      /* attack: another's, or one's own */
    case 0x0D: return 50;                            /* fire, ice ... */
    case 0x26: return 30;                            /* dexterity */
    case 0x2B: return 120;
    default: return 0;
    }
}
static int weaken_weight(const Art *a) {
    int all = a->target == 2;
    switch (a->effect) {
    case 0x03: return all ? 100 : 50;                /* attack */
    case 0x04: return all ? 95 : 45;                 /* defense */
    case 0x07: return all ? 80 : 40;                 /* they lose their turns */
    case 0x06: return all ? 70 : 35;                 /* agility */
    case 0x08: return all ? 60 : 30;                 /* no techniques */
    default: return 0;
    }
}
typedef struct { const MacroParty *p; int (*weight)(const Art *); Art a[5][24]; int n[5], at[5], best_at[5], best; } Share;
static void share_out(Share *s, int k, int worth) {
    if (k >= s->p->n || k >= 5) {
        if (worth > s->best) { s->best = worth; memcpy(s->best_at, s->at, sizeof s->at); }
        return;
    }
    s->at[k] = -1;                                   /* (they attack) */
    share_out(s, k + 1, worth);
    for (int i = 0; i < s->n[k]; i++) {
        const Art *a = &s->a[k][i];
        int w = s->weight(a) * 100, same = 0;
        for (int j = 0; j < k && !same; j++)
            if (s->at[j] >= 0) {
                const Art *b = &s->a[j][s->at[j]];
                same = b->effect == a->effect && (a->target == 3) == (b->target == 3);
            }
        if (same) continue;
        s->at[k] = i;
        share_out(s, k + 1, worth + w - a->cost * 10 + (a->rounds >= 3 ? 60 : 0) + (s->weight == weaken_weight ? a->worth / 8 : 0));
    }
    s->at[k] = -1;
}
static int make_shared(const MacroParty *p, int (*weight)(const Art *), uint8_t *turns) {
    static Share s;
    memset(&s, 0, sizeof s);
    s.p = p;
    s.weight = weight;
    for (int k = 0; k < p->n; k++) {
        Art a[24];
        int n = arts_of(&p->m[k], a);
        for (int i = 0; i < n; i++) if (weight(&a[i])) s.a[k][s.n[k]++] = a[i];
    }
    share_out(&s, 0, 0);
    if (s.best <= 0) return 0;
    Move mv[5];
    for (int k = 0; k < p->n; k++)                   /* first those who do it, then the rest, who gain by it */
        mv[k] = s.best_at[k] >= 0 ? (Move){k, s.a[k][s.best_at[k]], 1} : (Move){k, attack_of(&p->m[k]), 0};
    lay_out(p, mv, p->n, turns);
    return 1;
}

static int make_guard(const MacroParty *p, uint8_t *turns) {
    Move mv[5];
    for (int k = 0; k < p->n; k++) mv[k] = (Move){k, {CMD_DEFEND, 0, 0, 0, 0, 0, 99}, 0};
    lay_out(p, mv, p->n, turns);
    return 1;
}

/* ------------------------------------------------------------------ combinations */
/* The game looks for them as the members act: 14 lists of who does what, any order or a set one, and they have to act
 * straight after each other -- another's turn between them, and nothing comes of it. Its damage adds up their stats
 * and their arts' powers (loc_2864), so the stronger of two ways makes the stronger combination.
 *
 * A macro makes one likely, not sure, and the order in it matters. Everyone is given a place by their speed and luck;
 * then, down the macro, one who stands BEFORE the one above them is brought back to right behind (Battle_OrderTurns).
 * One who stands after stays there, enemies between them or not. So a slow one first and faster ones behind come
 * straight after each other; the other way round it is left to luck. Which order is best for this party is worked out
 * by trying them all on the same few hundred rounds.
 *
 * And the enemies have to be there still: with the other three attacking first, Grand Cross came off in one ordinary
 * fight of ten, the rest were over before it (counted in the game, 2026-12-25); with its two first, in ten of ten. So
 * the others come after it. Only where someone in front makes it a good deal likelier (Shooting Star: Wren is faster
 * than Rune, who has to be second) does one go before it -- and guards. */
#define ROUNDS 192
#define FOES   3                                     /* as fast as the party on the average: they come between the most */
typedef struct { int n; uint8_t at[ROUNDS][5 + FOES]; } Turns;   /* each round's order before the macro: 0-4 the party, then them */
static void turns_roll(const MacroParty *p, Turns *t) {
    int v[5 + FOES], top = 2, sum = 0;
    uint32_t r = 0x2545F491u;
    t->n = p->n + FOES;
    for (int k = 0; k < p->n; k++) {
        v[k] = speed(p, k);
        sum += v[k];
        if (v[k] > top) top = v[k];
    }
    for (int k = p->n; k < t->n; k++) v[k] = sum / p->n;
    for (int i = 0; i < ROUNDS; i++) {
        int roll[5 + FOES];
        for (int k = 0; k < t->n; k++) {
            r ^= r << 13; r ^= r >> 17; r ^= r << 5;
            roll[k] = v[k] * 256 + (int)(r >> 8) % (top * 128);
            int j = k;
            for (; j > 0 && roll[t->at[i][j - 1]] < roll[k]; j--) t->at[i][j] = t->at[i][j - 1];
            t->at[i][j] = (uint8_t)k;
        }
    }
}
/* how good this order is: how often turns from..from+n-1 come straight after each other, less a turn lost for each one
 * who guards before them, less a little for everyone having to wait. (`often`: just the first, of 100) */
static double order_worth(const Turns *t, const int *who, int party, int from, int n, int ordered, int *often) {
    int came = 0, waited = 0;
    for (int i = 0; i < ROUNDS; i++) {
        uint8_t o[5 + FOES];
        int at[5];
        memcpy(o, t->at[i], sizeof o);
        for (int k = 0; k + 1 < party; k++) {
            int a = 0, b = 0;
            while (o[a] != who[k]) a++;
            while (o[b] != who[k + 1]) b++;
            if (a < b) continue;
            memmove(o + b, o + b + 1, (size_t)(a - b));
            o[a] = (uint8_t)who[k + 1];
        }
        for (int k = 0; k < party; k++) { at[k] = 0; while (o[at[k]] != who[k]) at[k]++; waited += at[k]; }
        int lo = 99, hi = -1, in_order = 1;
        for (int k = from; k < from + n; k++) {
            if (at[k] < lo) lo = at[k];
            if (at[k] > hi) hi = at[k];
            if (k > from && at[k] < at[k - 1]) in_order = 0;
        }
        came += hi - lo == n - 1 && (in_order || !ordered);
    }
    if (often) *often = came * 100 / ROUNDS;
    return (double)came / ROUNDS - 0.08 * from - 0.025 * (double)waited / (ROUNDS * party);
}
typedef struct { int n, ordered, who[4]; Art a[4]; double worth; } Combo;

static int knows(const MacroMember *m, int code, Art *a) {  /* code: a technique's ID, or a skill's with bit 7 */
    int cmd = code & 0x80 ? CMD_SKILL : CMD_TECH, base = cmd == CMD_TECH ? C_TECHS : C_SKILLS, slots = cmd == CMD_TECH ? 16 : 8;
    for (int j = 0; j < slots; j++)
        if (m->c[base + j] == (code & 0x7F)) return art_of(m, cmd, j, a);
    return 0;
}
/* every way this party can do it: the one worth the most */
static void combo_try(const MacroParty *p, const uint8_t *way, int n, int ordered, int deals, Combo *cur, int at, Combo *best) {
    if (at < n && at < 4) {
        for (int k = 0; k < p->n; k++) {
            int used = 0;
            for (int j = 0; j < at; j++) used |= cur->who[j] == k;
            if (used || !knows(&p->m[k], way[at], &cur->a[at])) continue;
            cur->who[at] = k;
            combo_try(p, way, n, ordered, deals, cur, at + 1, best);
        }
        return;
    }
    Combo c = *cur;
    int worth = 0, rounds = 99;
    c.n = n;
    c.ordered = ordered;
    for (int i = 0; i < n; i++) {
        worth += c.a[i].worth;
        if (c.a[i].rounds < rounds) rounds = c.a[i].rounds;
    }
    c.worth = deals ? (double)worth : 100.0;         /* (the ones that kill outright go by chance, not by power) */
    for (int i = 1; i < n; i++) {                    /* of two who could take part, whoever leaves the slower to go first */
        int d = speed(p, c.who[i]) - speed(p, c.who[i - 1]);
        if (!ordered && d < 0) d = -d;
        c.worth *= 1.0 + 0.004 * (d > 25 ? 25 : d < -25 ? -25 : d);
    }
    if (rounds < 2) c.worth *= 0.7;
    if (c.worth > best->worth) *best = c;
}
static int combo_best(const MacroParty *p, int which, Combo *best) {
    memset(best, 0, sizeof *best);
    if (!m68k_rom || !COMBO_SETUPS) return 0;
    const uint8_t *t = m68k_rom + COMBO_SETUPS;
    for (int c = 0; c < 14; c++) {
        int n = t[0] & 0x7F, ordered = t[0] >> 7;
        if (n < 2 || n > 4) return 0;                /* (not the table) */
        int deals = c < 8 || c == 13;                /* (the other five kill outright, or don't) */
        for (t++; *t != 0xFF; t += n) {
            Combo cur;
            if (c == which) { memset(&cur, 0, sizeof cur); combo_try(p, t, n, ordered, deals, &cur, 0, best); }
        }
        t++;
        if (c == which) break;
    }
    return best->worth > 0.0;
}
/* the next order of a few, as in a dictionary; 0: that was the last */
static int next_order(int *v, int n) {
    int i = n - 2, j = n - 1;
    while (i >= 0 && v[i] >= v[i + 1]) i--;
    if (i < 0) return 0;
    while (v[j] <= v[i]) j--;
    int t = v[i]; v[i] = v[j]; v[j] = t;
    for (i++, j = n - 1; i < j; i++, j--) { t = v[i]; v[i] = v[j]; v[j] = t; }
    return 1;
}
static int make_combo(const MacroParty *p, int which, uint8_t *turns, int *often) {
    static Turns t;
    Combo c;
    int rest[5], nr = 0, best[5] = {0}, best_from = 0;
    double top = -9.0;
    if (!combo_best(p, which, &c)) return 0;
    for (int k = 0; k < p->n; k++) {
        int in = 0;
        for (int i = 0; i < c.n; i++) in |= c.who[i] == k;
        if (!in) rest[nr++] = k;
    }
    turns_roll(p, &t);
    int mine[4] = {0, 1, 2, 3};                      /* those of the combination, any order or the set one, and the rest */
    do {                                             /* before and after them */
        int others[5];
        for (int i = 0; i < nr; i++) others[i] = i;
        do {
            for (int from = 0; from <= nr; from++) {
                int who[5], n = 0;
                for (int i = 0; i < from; i++) who[n++] = rest[others[i]];
                for (int i = 0; i < c.n; i++) who[n++] = c.who[mine[i]];
                for (int i = from; i < nr; i++) who[n++] = rest[others[i]];
                double w = order_worth(&t, who, n, from, c.n, c.ordered, NULL);
                if (w > top) { top = w; best_from = from; memcpy(best, who, sizeof best); }
            }
        } while (next_order(others, nr));
    } while (!c.ordered && next_order(mine, c.n));
    if (often) order_worth(&t, best, p->n, best_from, c.n, c.ordered, often);
    memset(turns, 0, MACRO_LEN);
    for (int i = 0; i < p->n; i++) {
        Art a = attack_of(&p->m[best[i]]);           /* the others attack; before it, they guard */
        if (i < best_from) a.cmd = CMD_DEFEND;
        for (int j = 0; j < c.n; j++) if (c.who[j] == best[i]) a = c.a[j];
        turns[4 * i] = p->m[best[i]].id;
        turns[4 * i + 1] = (uint8_t)a.cmd;
        turns[4 * i + 2] = (uint8_t)a.id;
    }
    return 1;
}
int macros_often(const MacroParty *p, int plan) {
    uint8_t t[MACRO_LEN];
    int often = 0;
    return plan >= MP_COMBO && plan < MP_END && make_combo(p, plan - MP_COMBO, t, &often) ? often : -1;
}
int macros_in_combo(const MacroParty *p, int plan) {
    Combo c;
    int in = 0;
    if (plan < MP_COMBO || plan >= MP_END || !combo_best(p, plan - MP_COMBO, &c)) return 0;
    for (int i = 0; i < c.n; i++) in |= 1 << p->m[c.who[i]].id;
    return in;
}

/* ------------------------------------------------------------------ the combinations found */
/* They are the player's to discover (PsiLok, 2026-12-25: "combinations should be discovered"), as the game has them: it
 * tells of none. So a ready-made one is only listed once it has come off. */
static unsigned found, news;                         /* bit n: the n-th; news: not told yet */
static int unwritten;                                /* one is not in the file (its folder isn't there yet) */
static int write_file(int slot, const char *mine);

int macros_found(int plan) { return plan >= MP_COMBO && plan < MP_END && (found >> (plan - MP_COMBO) & 1); }
int macros_found_count(void) {
    int n = 0;
    for (int c = 0; c < MACROS_COMBOS; c++) n += found >> c & 1;
    return n;
}
unsigned macros_found_news(void) { unsigned v = news; news = 0; return v; }
void macros_find(int plan) {
    if (plan < MP_COMBO || plan >= MP_END || macros_found(plan)) return;
    found |= 1u << (plan - MP_COMBO);
    news |= 1u << (plan - MP_COMBO);
    unwritten = !write_file(-1, NULL);               /* (at once: a battle lost after it, a rewind -- they know it all the same) */
}
/* One comes off: at its first one's turn the game finds the others right behind, and has them act as one (loc_27DFA8). */
static void watch_combos(void) {
    unsigned n = r8(COMMAND_NOW + 1);
    if (r8(COMMAND_NOW) != 8 || n < 1 || n > MACROS_COMBOS || r16(GAME_MODE) / 4 != 5 || macros_found(MP_COMBO + (int)n - 1)) return;
    for (unsigned f = 0; f < 5; f++)
        if ((r16(FIGHTERS + f * 0x40u + 2) & 0x7FFF) == 0x11) { macros_find(MP_COMBO + (int)n - 1); return; }
}

/* ------------------------------------------------------------------ the list, the set */
const char *macros_name(int plan) {
    static const char *const N[MP_END] = {
        "Your own", "Everyone attacks", "Hit all enemies", "Hit one enemy", "Without TP", "Heal", "Revive and heal", "Raise the party",
        "Weaken the enemies", "Everyone guards",
        "Paladin Blow", "Fire Storm", "Blizzard", "Conduct Thunder", "Grand Cross", "Silent Wave", "Shooting Star", "Tri-Blaster",
        "Holocaust", "Black Hole", "Circuit Breaker", "Purify Light", "Lethal Image", "Destruction"};
    return plan > 0 && plan < MP_END ? N[plan] : N[0];
}
const char *macros_about(int plan) {
    static const char *const T[MP_COMBO] = {
        "",
        "Everyone attacks with what they carry. Costs nothing.",
        "Each one's best against a group of enemies.",
        "Each one's strongest blow on a single enemy, for a boss.",
        "Skills and plain attacks only: no one spends TP.",
        "Everyone who can heal does, whoever is hurt most first.",
        "One brings back whoever has fallen, the others heal.",
        "Defense, speed, strength: a different one each.",
        "Slower, weaker, silenced: a different one each.",
        "Everyone guards for the round."};
    if (plan >= MP_COMBO && plan < MP_END) return "A combination: it comes off when no enemy acts between them.";
    return plan > 0 && plan < MP_COMBO ? T[plan] : T[0];
}

int macros_make(const MacroParty *p, int plan, uint8_t *turns) {
    memset(turns, 0, MACRO_LEN);
    if (p->n < 1) return 0;
    switch (plan) {
    case MP_ATTACK: {
        Move mv[5];
        for (int k = 0; k < p->n; k++) mv[k] = (Move){k, attack_of(&p->m[k]), 0};
        lay_out(p, mv, p->n, turns);
        return 1;
    }
    case MP_ALL: return make_blows(p, AIM_ALL, turns);
    case MP_ONE: return make_blows(p, AIM_ONE, turns);
    case MP_SKILLS: return make_blows(p, AIM_FREE, turns);
    case MP_HEAL: return make_heal(p, 0, turns);
    case MP_REVIVE: return make_heal(p, 1, turns);
    case MP_RAISE: return make_shared(p, raise_weight, turns);
    case MP_WEAKEN: return make_shared(p, weaken_weight, turns);
    case MP_GUARD: return make_guard(p, turns);
    default: return plan >= MP_COMBO && plan < MP_END ? make_combo(p, plan - MP_COMBO, turns, NULL) : 0;
    }
}

int macros_list(const MacroParty *p, uint8_t *plans, int cap) {
    static const uint8_t FIRST[] = {MP_ATTACK, MP_ALL, MP_ONE, MP_SKILLS, MP_HEAL, MP_REVIVE, MP_RAISE, MP_WEAKEN, MP_GUARD};
    uint8_t made[MP_END][MACRO_LEN];
    int n = 0;
    for (size_t i = 0; i < sizeof FIRST; i++) {
        if (n >= cap || !macros_make(p, FIRST[i], made[n])) continue;
        int twice = 0;                               /* (the same turns as one before it, as with a party that knows little) */
        for (int j = 0; j < n; j++) twice |= !memcmp(made[j], made[n], MACRO_LEN);
        if (!twice) plans[n++] = FIRST[i];
    }
    double worth[MACROS_COMBOS];                     /* then the combinations found, the strongest first */
    int from = n;
    for (int c = 0; c < MACROS_COMBOS && n < cap; c++) {
        Combo b;
        if (!macros_found(MP_COMBO + c) || !combo_best(p, c, &b)) continue;
        int j = n++;
        for (; j > from && worth[j - from - 1] < b.worth; j--) { worth[j - from] = worth[j - from - 1]; plans[j] = plans[j - 1]; }
        worth[j - from] = b.worth;
        plans[j] = (uint8_t)(MP_COMBO + c);
    }
    return n;
}

static int take(const uint8_t *can, int n, uint8_t *plans, int k, int plan) {   /* the next letter is this, if it can be and isn't yet */
    int there = 0;
    for (int i = 0; i < n; i++) there |= can[i] == plan;
    for (int i = 0; i < k; i++) if (plans[i] == plan) there = 0;
    if (!there || k >= MACROS_N) return 0;
    plans[k] = (uint8_t)plan;
    return 1;
}
int macros_fill(const MacroParty *p, uint8_t *set, uint8_t *plans) {
    static const uint8_t ORDER[] = {MP_ATTACK, MP_ALL, MP_ONE, MP_HEAL, MP_RAISE};
    uint8_t can[MP_END];
    int n = macros_list(p, can, MP_END), k = 0, combos = 0;
    memset(set, 0, MACROS_SIZE);
    memset(plans, 0, MACROS_N);
    #define TAKE(x) (k += take(can, n, plans, k, (x)))
    for (size_t i = 0; i < sizeof ORDER; i++) TAKE(ORDER[i]);
    for (int i = 0; i < n && combos < 2; i++) if (can[i] >= MP_COMBO) { TAKE(can[i]); combos++; }
    TAKE(MP_REVIVE);
    for (int i = 0; i < n; i++) if (can[i] >= MP_COMBO) TAKE(can[i]);
    TAKE(MP_SKILLS);
    TAKE(MP_WEAKEN);
    TAKE(MP_GUARD);
    #undef TAKE
    for (int i = 0; i < k; i++) macros_make(p, plans[i], set + i * MACRO_LEN);
    return k;
}

/* ------------------------------------------------------------------ the game's macros */
/* what the port knows of them: what each was made from, and as it was written then (once the turns differ, it is the
 * player's own); what each character last did in each, in the party or away; and the order they all stood in */
static struct {
    uint8_t plan[MACROS_N], made[MACROS_N][MACRO_LEN];
    uint8_t cmd[MACROS_N][11], id[MACROS_N][11];
    uint8_t line[MACROS_N][11], lines[MACROS_N];
    uint8_t seen[MACROS_SIZE], party[5];             /* the game's, as last seen */
} mem;
static int known;                                    /* ... of the game being played */
static uint8_t waits[MACROS_N];                      /* its plan can't be done by this party: other turns, till it can be again */
static int apart;                                    /* macros and party didn't agree a moment ago: an event is at it */
static int moved;                                    /* another moment of the game: a rewind (macros_moment) */
static int keep, suspended;
static char file[1200];

static uint8_t *slot_at(int s) { return &m68k_ram[MACRO_DATA + (unsigned)s * MACRO_LEN]; }
static int empty(const uint8_t *turns) { return !turns[1]; }

static void party_ids(uint8_t *ids) { for (unsigned i = 0; i < 5; i++) { unsigned v = r8(PARTY_SLOTS + i); ids[i] = (uint8_t)(v > 10 ? 0xFF : v); } }
static int in_ids(const uint8_t *ids, int id) { for (int i = 0; i < 5; i++) if (ids[i] == id) return 1; return 0; }
static int same_ids(const uint8_t *a, const uint8_t *b) {
    for (int i = 0; i < 5; i++)
        if ((a[i] != 0xFF && !in_ids(b, a[i])) || (b[i] != 0xFF && !in_ids(a, b[i]))) return 0;
    return 1;
}
/* a macro that is set holds these, once each, from the top down */
static int holds(const uint8_t *turns, const uint8_t *ids) {
    int n = 0, m = 0, t = 0;
    for (int i = 0; i < 5; i++) n += ids[i] != 0xFF;
    for (; t < 5 && turns[4 * t + 1]; t++) {
        if (turns[4 * t] > 10 || !in_ids(ids, turns[4 * t])) return 0;
        for (int j = 0; j < t; j++) if (turns[4 * j] == turns[4 * t]) return 0;
        m++;
    }
    for (; t < 5; t++) if (turns[4 * t + 1]) return 0;
    return m == n;
}
static int all_hold(const uint8_t *ids) {
    for (int s = 0; s < MACROS_N; s++) if (!empty(slot_at(s)) && !holds(slot_at(s), ids)) return 0;
    return 1;
}
int macros_settled(void) {
    uint8_t ids[5];
    int n = 0;
    party_ids(ids);
    for (int i = 0; i < 5; i++) n += ids[i] != 0xFF;
    if (n < 2) return 0;
    for (int s = 0; s < MACROS_N; s++)
        for (const uint8_t *e = slot_at(s), *end = e + MACRO_LEN; e < end; e += 4)
            if (e[1] && !in_ids(ids, e[0])) return 0;
    return 1;
}
/* turns made to hold the party: those of others left out, what one can't do an Attack, whoever is missing at the end */
static void make_hold(const MacroParty *p, const uint8_t *in, uint8_t *out) {
    uint8_t t[MACRO_LEN] = {0};
    int n = 0, used[5] = {0};
    if (!empty(in)) {
        for (int i = 0; i < 5; i++) {
            const uint8_t *e = in + 4 * i;
            int k = place_of(p, e[0]);
            if (!e[1] || k < 0 || used[k]) continue;
            int ok = e[1] <= CMD_DEFEND && macros_can(p, k, e[1], e[2]);
            used[k] = 1;
            t[4 * n] = e[0];
            t[4 * n + 1] = ok ? e[1] : CMD_ATTACK;
            t[4 * n + 2] = ok && e[1] != CMD_ATTACK && e[1] != CMD_DEFEND ? e[2] : 0;
            n++;
        }
        for (int k = 0; k < p->n; k++) if (!used[k]) { t[4 * n] = p->m[k].id; t[4 * n + 1] = CMD_ATTACK; n++; }
    }
    memcpy(out, t, MACRO_LEN);
}

/* the turns of macro s, noted: what each does, and where they stand -- those away keep their place behind whoever they
 * stood behind */
static void note(int s, const uint8_t *turns) {
    uint8_t was[11], now[5];
    int nw = mem.lines[s], n = 0, k = 0;
    if (empty(turns)) {                              /* emptied: nothing to come back to */
        mem.lines[s] = 0;
        memset(mem.cmd[s], 0, 11);
        return;
    }
    for (; n < 5 && turns[4 * n + 1]; n++) {
        int id = turns[4 * n];
        if (id > 10) return;
        now[n] = (uint8_t)id;
        mem.cmd[s][id] = turns[4 * n + 1];
        mem.id[s][id] = turns[4 * n + 2];
    }
    memcpy(was, mem.line[s], sizeof was);
    unsigned here = 0;
    for (int t = 0; t < n; t++) here |= 1u << now[t];
    #define HERE(x) (here >> (x) & 1)
    #define PUT(x) do { if (k < 11) mem.line[s][k++] = (x); } while (0)
    for (int i = 0; i < nw && !HERE(was[i]); i++) PUT(was[i]);
    for (int t = 0; t < n; t++) {
        PUT(now[t]);
        int i = 0;
        while (i < nw && was[i] != now[t]) i++;
        for (i++; i < nw && !HERE(was[i]); i++) PUT(was[i]);
    }
    #undef PUT
    #undef HERE
    mem.lines[s] = (uint8_t)k;
}
static void note_all(void) {
    for (int s = 0; s < MACROS_N; s++) {
        const uint8_t *t = slot_at(s);
        note(s, t);
        if (mem.plan[s] && memcmp(mem.made[s], t, MACRO_LEN)) {   /* changed by hand: the player's own now -- unless it is */
            MacroParty p;                                          /* what the plan makes for them (after a rewind) */
            uint8_t made[MACRO_LEN];
            macros_party_now(&p);
            if (macros_make(&p, mem.plan[s], made) && !memcmp(made, t, MACRO_LEN)) memcpy(mem.made[s], t, MACRO_LEN);
            else mem.plan[s] = 0;
        }
        if (empty(t)) mem.plan[s] = 0;
    }
    memcpy(mem.seen, slot_at(0), MACROS_SIZE);
    party_ids(mem.party);
}

int macros_window_up(void) {
    return r16(GAME_MODE) == 0x0C && r8(WINDOWS_OPEN) && r16(WINDOW_INDEX) == 0xE2 && !r16(MACRO_SET_UP)
        && !(r8(MACRO_BUSY) & 1);
}
int macros_window_letter(void) { return (int)(r8(WINDOW_ROW) & 7); }

static void put_turns(int s, const uint8_t *turns, int plan) {
    memcpy(slot_at(s), turns, MACRO_LEN);
    waits[s] = 0;
    mem.plan[s] = (uint8_t)(empty(turns) ? 0 : plan);
    memcpy(mem.made[s], turns, MACRO_LEN);
}
static void redraw(void) { if (macros_window_up()) m68k_ram[WINDOW_INIT] &= 0xFE; }

static void know(void);
void macros_now(uint8_t *set, uint8_t *plans) {
    know();
    note_all();
    if (set) memcpy(set, slot_at(0), MACROS_SIZE);
    if (plans) memcpy(plans, mem.plan, MACROS_N);
}
const char *macros_label(int s) {
    if (suspended || !known || s < 0 || s >= MACROS_N || !mem.plan[s] || waits[s] || empty(slot_at(s))) return NULL;
    return memcmp(mem.made[s], slot_at(s), MACRO_LEN) ? NULL : macros_name(mem.plan[s]);
}
void macros_put(int s, const uint8_t *turns, int plan) {
    MacroParty p;
    uint8_t t[MACRO_LEN];
    if (s < 0 || s >= MACROS_N) return;
    macros_party_now(&p);
    if (!p.n) return;
    know();
    make_hold(&p, turns, t);
    put_turns(s, t, plan);
    note_all();
    redraw();
}
void macros_write(const uint8_t *set, const uint8_t *plans) {
    for (int s = 0; s < MACROS_N; s++) macros_put(s, set + s * MACRO_LEN, plans ? plans[s] : 0);
}

/* ------------------------------------------------------------------ keeping up with the party */
/* the file: a line a save -- its slot, a key of what it holds, and all of `mem` but the game's own macros -- and one for
 * the combinations found */
#define LINES_MAX 32
static uint64_t key_now(void) {
    uint64_t h = 1469598103934665603ull;
    #define EAT(a, n) for (unsigned i_ = 0; i_ < (unsigned)(n); i_++) h = (h ^ m68k_ram[((a) + i_) & 0xFFFF]) * 1099511628211ull
    EAT(MACRO_DATA, MACROS_SIZE);
    EAT(PARTY_SLOTS, 5);
    EAT(INVENTORY, 40);
    EAT(MONEY, 4);
    for (unsigned c = 0; c < 11; c++) EAT(CHAR_STATS + c * 0x80u + C_EXP, 4);
    #undef EAT
    return h;
}
#define PACKED (MACROS_N + MACROS_SIZE + MACROS_N * 11 * 3 + MACROS_N)
static void pack(uint8_t *b) {
    memcpy(b, mem.plan, MACROS_N); b += MACROS_N;
    memcpy(b, mem.made, MACROS_SIZE); b += MACROS_SIZE;
    memcpy(b, mem.cmd, MACROS_N * 11); b += MACROS_N * 11;
    memcpy(b, mem.id, MACROS_N * 11); b += MACROS_N * 11;
    memcpy(b, mem.line, MACROS_N * 11); b += MACROS_N * 11;
    memcpy(b, mem.lines, MACROS_N);
}
static int unpack(const uint8_t *b) {
    const uint8_t *plan = b, *lines = b + PACKED - MACROS_N, *line = lines - MACROS_N * 11, *cmd = b + MACROS_N + MACROS_SIZE;
    for (int i = 0; i < MACROS_N; i++) if (plan[i] >= MP_END || lines[i] > 11) return 0;
    for (int i = 0; i < MACROS_N * 11; i++) if (line[i] > 10 || cmd[i] > CMD_DEFEND) return 0;
    memcpy(mem.plan, b, MACROS_N); b += MACROS_N;
    memcpy(mem.made, b, MACROS_SIZE); b += MACROS_SIZE;
    memcpy(mem.cmd, b, MACROS_N * 11); b += MACROS_N * 11;
    memcpy(mem.id, b, MACROS_N * 11); b += MACROS_N * 11;
    memcpy(mem.line, b, MACROS_N * 11);
    memcpy(mem.lines, lines, MACROS_N);
    return 1;
}
static int read_line(const char *l, int *slot, unsigned long long *key, uint8_t *b) {   /* "save SLOT KEY HEX" */
    int at = 0;
    if (sscanf(l, "save %d %16llx %n", slot, key, &at) != 2 || !at) return 0;
    l += at;
    for (int i = 0; i < PACKED; i++) {
        unsigned v;
        if (sscanf(l + 2 * i, "%2x", &v) != 1) return 0;
        if (b) b[i] = (uint8_t)v;
    }
    return 1;
}
static unsigned read_found(const char *l) {          /* "found BITS" */
    unsigned v;
    return sscanf(l, "found %4x", &v) == 1 ? v & ((1u << MACROS_COMBOS) - 1) : 0;
}
static int recall(void) {                            /* the save just loaded, if the port saw it made */
    static char l[2 * PACKED + 80];
    uint8_t b[PACKED];
    unsigned long long key, now = key_now();
    int found = 0, slot;
    FILE *f = *file ? fopen(file, "r") : NULL;
    if (!f) return 0;
    while (fgets(l, sizeof l, f)) if (read_line(l, &slot, &key, b) && key == now) found = unpack(b);
    fclose(f);
    return found;
}
void macros_set_file(const char *path) {
    char l[80];
    if (!path) path = "";
    if (!strcmp(path, file)) return;                 /* (asked again whenever a setting changes) */
    snprintf(file, sizeof file, "%s", path);
    found = news = 0;                                /* another cartridge's, another save's */
    FILE *f = *file ? fopen(file, "r") : NULL;
    if (!f) return;
    while (fgets(l, sizeof l, f)) found |= read_found(l);   /* (the long lines come in pieces, none of which begins so) */
    fclose(f);
}

/* the file made anew: its lines but this slot's (-1: every one), then this slot's own (NULL: none); 1 if it was */
static int write_file(int slot, const char *mine) {
    static char old[LINES_MAX][2 * PACKED + 80], l[2 * PACKED + 80];
    unsigned long long key;
    int n = 0, at;
    if (!*file) return 0;
    FILE *f = fopen(file, "r");
    if (f) {
        while (fgets(l, sizeof l, f)) {
            found |= read_found(l);
            if (n < LINES_MAX && read_line(l, &at, &key, NULL) && at != slot) memcpy(old[n++], l, sizeof l);
        }
        fclose(f);
    }
    char tmp[1210];
    snprintf(tmp, sizeof tmp, "%s.new", file);
    f = fopen(tmp, "w");
    if (!f) return 0;
    fprintf(f, "; What the macros were made from, and everyone's turn in them, for each save; the combinations found (runtime/macros.h)\n");
    if (found) fprintf(f, "found %04x\n", found);
    for (int i = 0; i < n; i++) fputs(old[i], f);
    if (mine) fputs(mine, f);
    if (fclose(f)) { remove(tmp); return 0; }
    remove(file);
    return !rename(tmp, file);
}

void macros_saved(int slot) {
    static char l[2 * PACKED + 80];
    int tagged = 0, at;
    if (suspended || !*file || r16(GAME_MODE) != 0x0C) return;
    know();
    note_all();
    for (int s = 0; s < MACROS_N; s++) tagged |= mem.plan[s];
    if (!keep && !tagged) {                          /* (nothing of the port's in them) */
        if (unwritten) unwritten = !write_file(-1, NULL);
        return;
    }
    uint8_t b[PACKED];
    pack(b);
    at = snprintf(l, sizeof l, "save %d %016llx ", slot, (unsigned long long)key_now());
    for (int i = 0; i < PACKED; i++) at += snprintf(l + at, sizeof l - (size_t)at, "%02x", b[i]);
    snprintf(l + at, sizeof l - (size_t)at, "\n");
    if (write_file(slot, l)) unwritten = 0;
}

/* The game has these macros and this party now: known from here on. */
static void know(void) {
    if (known) return;
    known = 1;
    if (!recall()) memset(&mem, 0, sizeof mem);
    note_all();
    MacroParty p;
    macros_party_now(&p);
    for (int s = 0; s < MACROS_N; s++) {
        uint8_t t[MACRO_LEN];
        waits[s] = (uint8_t)(mem.plan[s] && !macros_make(&p, mem.plan[s], t));
    }
}

/* Did the game itself do this: some taken out, those who came -- or came back -- put at the end with an Attack? (If
 * not, it is another moment: a save loaded.) */
static int as_the_game_does(const uint8_t *was, const uint8_t *now) {
    int j = 0;
    if (empty(was)) return empty(now);
    for (int i = 0; i < 5 && was[4 * i + 1] && j < 5; i++)
        if (!memcmp(was + 4 * i, now + 4 * j, 3)) j++;           /* (one who isn't here: taken out) */
    for (; j < 5; j++) if (now[4 * j + 1] && (now[4 * j + 1] != CMD_ATTACK || now[4 * j + 2])) return 0;
    return 1;
}

/* the party has changed: each macro for the new one */
static int follow(const uint8_t *ids) {
    MacroParty p;
    int wrote = 0;
    macros_party_now(&p);
    for (int s = 0; s < MACROS_N; s++) {
        const uint8_t *now = slot_at(s);
        uint8_t t[MACRO_LEN] = {0};
        int plan = mem.plan[s], cant = 0;
        if (empty(now)) continue;
        if (plan && !macros_make(&p, plan, t)) { cant = 1; memset(t, 0, sizeof t); }   /* (not with these: everyone's last turns, till it can be again) */
        if (empty(t)) {
            int n = 0;
            for (int i = 0; i < mem.lines[s]; i++) {                     /* everyone the turn and the place they had */
                int id = mem.line[s][i];
                if (!in_ids(ids, id) || n >= 5) continue;
                t[4 * n] = (uint8_t)id;
                t[4 * n + 1] = mem.cmd[s][id] ? mem.cmd[s][id] : CMD_ATTACK;
                t[4 * n + 2] = mem.cmd[s][id] ? mem.id[s][id] : 0;
                n++;
            }
            for (int j = 0; j < 5 && n < 5; j++) {                       /* the new ones, as the game puts them */
                int have = 0;
                if (!now[4 * j + 1]) break;
                for (int i = 0; i < n; i++) have |= t[4 * i] == now[4 * j];
                if (!have) memcpy(t + 4 * n++, now + 4 * j, 4);
            }
        }
        make_hold(&p, t, t);
        if (!holds(t, ids)) continue;                                    /* (never: but the game would hang on it) */
        if (memcmp(t, now, MACRO_LEN)) wrote = 1;
        put_turns(s, t, plan);
        waits[s] = (uint8_t)cant;
    }
    note_all();
    return wrote;
}
/* Twice in the story Chaz walks alone, the macros still holding everyone (Event_AngerTowerTop, the way to Elsydeon). One
 * the player sets there holds only him, and the game leaves it so when the others are back: the next time someone goes,
 * it looks for a turn that isn't there and stops (loc_63B3A's ErrorTrap). So the others are put in, as when they join. */
static int mend(const uint8_t *ids) {
    MacroParty p;
    int wrote = 0;
    know();
    macros_party_now(&p);
    for (int s = 0; s < MACROS_N; s++) {
        uint8_t t[MACRO_LEN];
        if (empty(slot_at(s)) || holds(slot_at(s), ids)) continue;
        make_hold(&p, slot_at(s), t);
        if (!holds(t, ids)) continue;
        put_turns(s, t, 0);
        wrote = 1;
    }
    apart = moved = 0;
    note_all();
    return wrote;
}

void macros_set_keep(int on) { keep = on != 0; }
void macros_suspend(int s) { suspended = s != 0; }
void macros_moment(void) { moved = 1; }

int macros_frame(void) {
    watch_combos();                                  /* (in the Boss Arena and Wave Mode too) */
    if (suspended) return 0;
    unsigned mode = r16(GAME_MODE);
    if (mode < 8) { known = apart = moved = 0; return 0; }       /* the logo, the title: another save may be loaded */
    if (mode == 0x0C && !keep && !known) know();                 /* (their names, all the same) */
    if (!keep || mode != 0x0C) return 0;                         /* a battle, a scene: they are only touched on the field */
    if (known && !apart && !moved && !memcmp(mem.seen, slot_at(0), MACROS_SIZE)) {
        uint8_t now[5];
        party_ids(now);
        if (!memcmp(now, mem.party, 5)) return 0;                /* as they were (nearly always) */
    }
    uint8_t ids[5];
    party_ids(ids);
    if (ids[0] == 0xFF && ids[1] == 0xFF) return 0;
    if (!all_hold(ids)) {                                        /* one taken out, the other not in yet: the event goes on; */
        if (!r16(FIELD_ROUTINE) && macros_settled()) return mend(ids);   /* the party split up: it will be back; or, free to */
        apart = 1;                                               /* walk, someone is missing for good. (In the camp's menu */
        return 0;                                                /* the player may be halfway through setting one up.) */
    }
    int event = apart, back = moved;
    apart = moved = 0;
    if (!known) { know(); return 0; }
    if (event && same_ids(ids, mem.party) && !memcmp(mem.seen, slot_at(0), MACROS_SIZE)) return 0;   /* (together again) */
    if (back || (same_ids(ids, mem.party) && (!event || r16(FIELD_ROUTINE) == 4))) { note_all(); return 0; }
                                                                 /* (rewound; set by hand, in the camp; another order) */
    for (int s = 0; s < MACROS_N; s++)
        if (!as_the_game_does(mem.seen + s * MACRO_LEN, slot_at(s))) { note_all(); return 0; }
    return follow(ids);
}
