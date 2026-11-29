/* Which cartridge is playing (cart.h). */
#include "cart.h"
#include "m68k.h"
#include "sha256.h"
#include "romaddr_jp.h"
#ifdef PSIV_HAVE_RT
#include "romaddr_rt.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int psiv_cart = CART_USA;

static const struct { const char *name, *sha256; } CARTS[CART_COUNT] = {
    {"Phantasy Star IV (USA)", "511f35cc11f88316f8b8940e28ab298bd75a4da193672a80172884d6eb913b6a"},
    {"Phantasy Star: Sennenki no Owari ni (Japan)", "6d801976c03613156864b8436d3c37fdfb14b3895c2c3fccb24e458aa81d1106"},
    {"an edition", ""},                         /* (CART_RT: none in this build -- no hash to match, no program) */
};

/* the map from the USA cartridge's places to the playing one's (none on the USA one) */
static const uint32_t (*MAP)[4];
static int MAP_N;
static void use_map(int cart) {
    MAP = NULL;
    MAP_N = 0;
    if (cart == CART_JAPAN) { MAP = ROMADDR_JP; MAP_N = ROMADDR_JP_COUNT; }
#ifdef PSIV_HAVE_RT
    if (cart == CART_RT) { MAP = ROMADDR_RT; MAP_N = ROMADDR_RT_COUNT; }
#endif
}

int cart_identify(const uint8_t *rom, uint32_t size) {
    if (!rom || (size != 3u * 1024 * 1024 && size != 4u * 1024 * 1024)) return -1;   /* (an edition: 4 MB) */
    uint8_t digest[32];
    char hex[65];
    sha256(rom, size, digest);
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    for (int c = 0; c < CART_COUNT; c++)
        if (!strcmp(hex, CARTS[c].sha256)) return c;
    return -1;
}

int cart_available(int cart) { return m68k_has_program(cart); }

int cart_select(int cart) {
    if (cart < 0 || cart >= CART_COUNT || !m68k_use_program(cart)) return 0;
    psiv_cart = cart;
    use_map(cart);
    return 1;
}

const char *cart_name(int cart) { return cart >= 0 && cart < CART_COUNT ? CARTS[cart].name : "?"; }

/* the map: stretches in USA order, none overlapping */
static int stretch_of(uint32_t usa) {
    int lo = 0, hi = MAP_N - 1, best = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (MAP[mid][0] <= usa) { best = mid; lo = mid + 1; } else hi = mid - 1;
    }
    return best >= 0 && usa < MAP[best][1] ? best : -1;
}

static void missing(uint32_t usa) {
    static uint32_t told[64];
    static int n;
    for (int i = 0; i < n; i++)
        if (told[i] == usa) return;
    if (n < 64) told[n++] = usa;
    fprintf(stderr, "cart: the USA cartridge's $%06X has no place in the %s\n", (unsigned)usa, cart_name(psiv_cart));
}

uint32_t cart_addr(uint32_t usa) {
    if (psiv_cart == CART_USA) return usa;
    int k = stretch_of(usa & 0xFFFFFF);
    if (k < 0) { missing(usa & 0xFFFFFF); return 0; }
    return MAP[k][2] + ((usa & 0xFFFFFF) - MAP[k][0]);
}

int cart_same(uint32_t usa) {
    if (psiv_cart == CART_USA) return 1;
    int k = stretch_of(usa & 0xFFFFFF);
    return k >= 0 && MAP[k][3];
}

uint32_t cart_usa(uint32_t addr) {
    if (psiv_cart == CART_USA) return addr;
    static int *order, sorted = -1;                        /* the stretches by where they start in the other one */
    if (sorted != psiv_cart) {
        int *o = realloc(order, sizeof *o * (size_t)(MAP_N ? MAP_N : 1));
        if (!o) return 0;
        order = o;
        for (int i = 0; i < MAP_N; i++) order[i] = i;
        for (int i = 1; i < MAP_N; i++) {                       /* (nearly in order already: an insertion sort) */
            int v = order[i], j = i - 1;
            while (j >= 0 && MAP[order[j]][2] > MAP[v][2]) { order[j + 1] = order[j]; j--; }
            order[j + 1] = v;
        }
        sorted = psiv_cart;
    }
    addr &= 0xFFFFFF;
    int lo = 0, hi = MAP_N - 1, best = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (MAP[order[mid]][2] <= addr) { best = mid; lo = mid + 1; } else hi = mid - 1;
    }
    if (best < 0) return 0;
    const uint32_t *s = MAP[order[best]];
    uint32_t len = s[1] - s[0];
    return addr - s[2] < len ? s[0] + (addr - s[2]) : 0;
}
