/*
 * Which cartridge is playing: Phantasy Star IV (USA), or the Japanese original (Phantasy Star: Sennenki no Owari ni).
 *
 * The port carries a recompiled program for each (tools/version.py) and runs the one that matches the ROM it is
 * given. The rest of the runtime names places in the ROM by their USA addresses (an item table, a portrait's art,
 * the routine a hook resumes in); RA() gives the same place in the cartridge playing. The two were assembled from
 * one source, so the same thing has the same label in both: tools/romaddr.py lines them up (runtime/romaddr_jp.h).
 */
#ifndef PSIV_CART_H
#define PSIV_CART_H

#include <stdint.h>

/* CART_RT: an edition -- a fan translation built from its own copy of the disassembly, played as its own program,
 * where a build carries one (this one carries none). It is the USA cartridge with its patch: the Mods page makes it */
enum { CART_USA = 0, CART_JAPAN = 1, CART_RT = 2, CART_COUNT };

extern int psiv_cart;                       /* the cartridge playing (CART_USA until one is selected) */

/* CART_USA, CART_JAPAN, or -1: not a ROM the port knows (another release, a hack, a translation) */
int cart_identify(const uint8_t *rom, uint32_t size);
/* runs that cartridge's program from now on; 0 if this build carries none for it */
int cart_select(int cart);
int cart_available(int cart);
const char *cart_name(int cart);            /* "Phantasy Star IV (USA)", ... */

/* the place in the cartridge playing of a place in the USA one: itself on the USA cartridge; on another, 0 if that
 * cartridge has nothing there (it differs: text, the fonts, code only one release has) */
uint32_t cart_addr(uint32_t usa);
/* and back: the USA address of a place in the cartridge playing (0: none) */
uint32_t cart_usa(uint32_t addr);
/* 1 if the bytes at a place are the same as at its USA counterpart (art, tables the releases share) */
int cart_same(uint32_t usa);

#define RA(usa) (psiv_cart ? cart_addr(usa) : (uint32_t)(usa))

#endif
