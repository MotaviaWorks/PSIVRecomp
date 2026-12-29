/*
 * The cartridge's short names, spelled out for Enhanced's menus: "Chargcnnon" is Charge Cannon, "Lthr-Cloth"
 * Leather Cloth (PsiLok, 2026-12-28). The Original picture keeps them as the game has them. They are found by what
 * the ROM in memory says, so a hack's own names stay the hack's.
 */
#ifndef PSIV_NAMES_H
#define PSIV_NAMES_H

#include <stddef.h>

/* an enemy's name, an attack's, a skill's, a combination's or an item's as the menus write it ("Dblslash"): the whole of
 * it, or NULL where it is whole already (and on any cartridge but the USA one) */
const char *names_full(const char *s);
/* a line of the game's with an item's name in it ("Lthr-Cloth is used!"), n bytes of room: the whole name in its place.
 * 1 if there was one to put */
int names_in_line(char *s, size_t n);

#endif
