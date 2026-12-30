/*
 * Eight bytes at a time.
 *
 * The layers of a picture (vdp.h's VdpLine) are a byte a pixel, a few hundred pixels a line, 224 lines, sixty times a
 * second. What is asked of them is the same everywhere: is there a pixel, is it a high-priority one, this one or that
 * one. Eight neighbours fit one 64-bit number, and plain sums on that number answer for all eight at once, on any
 * 64-bit processor and with any compiler. The leftmost is in the lowest byte.
 */
#ifndef PSIV_EIGHT_H
#define PSIV_EIGHT_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define EACH8 0x0101010101010101ull      /* EACH8 * v: the value v in all eight */

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define EIGHT_ORDER(v) __builtin_bswap64(v)
#else
#define EIGHT_ORDER(v) (v)
#endif
static inline uint64_t get8(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return EIGHT_ORDER(v); }
static inline void put8(uint8_t *p, uint64_t v) { v = EIGHT_ORDER(v); memcpy(p, &v, 8); }

static inline uint64_t turn8(uint64_t v) {                    /* the same eight from right to left */
#if defined(_MSC_VER)
    return _byteswap_uint64(v);
#else
    return __builtin_bswap64(v);
#endif
}
/* answers: 1 where it is so, 0 where it is not */
static inline uint64_t some8(uint64_t v) {                    /* not 0 */
    return (((v & EACH8 * 0x7F) + EACH8 * 0x7F) | v) >> 7 & EACH8;
}
static inline uint64_t high8(uint64_t v) { return v >> 7 & EACH8; }          /* its highest bit is set */
/* a where the answer is 1, b where it is 0 */
static inline uint64_t pick8(uint64_t ones, uint64_t a, uint64_t b) {
    uint64_t m = ones * 0xFF;
    return (a & m) | (b & ~m);
}

#endif
