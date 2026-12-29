/*
 * The cartridge's short names, spelled out for Enhanced's menus: "Chargcnnon" is Charge Cannon, "Sat.Minion" a
 * Satellite Minion (PsiLok, 2026-12-28). The Original picture keeps them as the game has them. They are found by what
 * the ROM in memory says, so a hack's own names stay the hack's.
 */
#ifndef PSIV_NAMES_H
#define PSIV_NAMES_H

/* an enemy's name, an attack's, a skill's or a combination's as the menus write it ("Dblslash"): the whole of it, or
 * NULL where it is whole already (and on any cartridge but the USA one) */
const char *names_full(const char *s);

#endif
