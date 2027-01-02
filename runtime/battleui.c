/*
 * Modern battle menus: see battleui.h.
 */
#include "battleui.h"
#include "battledesc.h"
#include "bus.h"
#include "fpview.h"
#include "depth.h"
#include "four.h"
#include "frame.h"
#include "hdtext.h"
#include "m68k.h"
#include "macros.h"
#include "names.h"
#include "cart.h"
#include "uikit.h"
#include "spritemod.h"
#include "translate.h"
#include "vdp.h"
#include "par.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* RAM ($FFxxxx); see the disassembly's ps4.constants.asm */
#define GAME_MODE_INDEX  0xEF00u
#define MODE_BATTLE      5
#define VEHICLE_INDEX    0xF43Cu   /* 0 = on foot */
#define BATTLE_ROUTINE_2 0x4108u   /* command input and messages; bit 15 = still opening */
#define COMD_INPUT       0x4106u   /* the fighter whose command is being chosen */
#define COMMAND_DATA     0x410Au   /* per fighter, 4 bytes: command, ID, target (word) */
#define TECH_LIST        0x412Eu   /* 16 technique IDs, 4 a page; bit 7: not enough TP */
#define SKILL_LIST       0x4142u   /* 8 x (skill ID, uses left), 4 a page; bit 7: unusable */
#define ITEM_LIST        0x4152u   /* item IDs, equipment first, packed; 4 a page */
#define ITEM_SLOTS       44
#define MAIN_OPTION      0x41A0u   /* COMD / MACR / RUN */
#define COMD_INDEX       0x41A2u   /* per fighter (words): command cursor 0-4 */
#define ENEMY_INDEX      0x41ACu   /* the target among the enemies present */
#define TECH_INDEX       0x41AEu   /* per fighter: 0-15 */
#define CHAR_INDEX       0x41B8u   /* the target among the party */
#define SKILL_INDEX      0x41BAu   /* per fighter: 0-7 */
#define ITEM_INDEX       0x41C4u   /* per fighter: 0-43 */
#define FIGHTERS         0x4400u   /* $40 each, 5 party then enemies: +0 slot (0 = none), +4 stats */
#define CHAR_STATS       0xF500u
#define ENEMY_STATS      0x4200u   /* $80 each: +0 name (window charset) */
#define CLEAN_MAP        0x2540u   /* plane A rows 4-20 without windows, 40 cells a row */
#define CLEAN_ROW0       4
#define CLEAN_ROWS       17
/* ROM */
#define TECH_DATA        RA(0x2A9BE8u) /* TechniqueData: 8 bytes each; +1 TP cost, +2 target */
#define SKILL_DATA       RA(0x2A9D28u)

/* the window art: frame, cursor boxes, font, command icons */
#define T_CORNER  0x6E9
#define T_HORIZ   0x6EA
#define T_VERT    0x6F3
#define T_TEE     0x6F4
#define T_BOX     0x6E7          /* blue checkbox */
#define T_BOX_ON  0x6E8          /* red: the cursor */

/* a vehicle's battle: the cockpit's own window art (in the party's tiles), and
 * its SP readout, font tiles on the dashboard's left monitor (plane A row 19) */
#define V_CORNER  0x198
#define V_HORIZ   0x199
#define V_VERT    0x19A
#define V_BOX     0x196
#define V_BOX_ON  0x197
#define V_SP_ROW  19
#define V_SP_COL0 6
#define V_SP_COL1 11

static int enabled, active, vx0;
static int vehicle;                       /* Vehicle_Index while the menus are up: 0 = the party's battle */
static uint16_t override[64 * 32];
static uint8_t cell_flags[64 * 32];       /* see vdp_plane_a_flags */
static uint8_t shadow[0x10000];           /* the party's art as they stand, at its VRAM addresses */
static uint16_t back_cells[64 * 32];      /* see vdp_plane_a_back */
static uint8_t hidden[80];

static void edges_forget(void);
void battleui_set_enabled(int on) { enabled = on; edges_forget(); }
static int own_cards;             /* the party's windows in their portraits' colours */
void battleui_set_cards(int own_colour) { own_cards = own_colour != 0; }
int  battleui_enabled(void) { return enabled; }
int  battleui_active(void) { return active; }

static unsigned r8(unsigned a) { return ui_ram8(a); }
static unsigned r16(unsigned a) { return ui_ram16(a); }

/* window art, at either priority (the list checkboxes are low priority) */
static int ui_tile(uint16_t e) {
    int t = e & 0x7FF;
    return (t >= 0x15E && t <= 0x17F) || t >= 0x680;
}

/* ------------------------------------------------------------------ the game's windows */
typedef struct {
    int x, y, w, h;               /* cells, frame included */
    uint16_t ch2[26][40];         /* second character of a Japanese window tile */
    uint32_t ch[26][40];          /* interior, as Unicode; 0 = blank */
    uint8_t dim[26][40];          /* greyed (palette 2) */
    int cursor;                   /* interior row with the red checkbox, or -1 */
} Win;
#define MAX_WINS 8
static Win wins[MAX_WINS];
static int nwins;

/* cursor sprites taken out of the picture */
typedef struct { int x, y, down; } Pointer;
static Pointer pointers[8];
static int npointers;
/* where the game's cursor stood over each enemy (by fighter, 5-10) when last seen there: see the target's pointer */
static Pointer seen_ptr[11];
static uint8_t seen_ptr_ok[11];

static uint16_t nt(int r, int c) {
    uint32_t base = (uint32_t)(vdp.reg[2] & 0x38) << 10;
    uint32_t a = (base + ((uint32_t)(r & 31) * 64u + (uint32_t)(c & 63)) * 2u) & 0xFFFF;
    return (uint16_t)(vdp.vram[a] << 8 | vdp.vram[a + 1]);
}

static int is(uint16_t e, int tile, int flips) { return (e & 0x7FF) == tile && (e & 0x1800) == flips; }

/* The damage and healing numbers: a little window the game draws in plane A over whoever was struck or
 * healed (Fighter_OpenDamageWindow, Fighter_ShowDamage), from tiles of its own ($5E4-$5FF, high priority):
 * a corner each side and three figures, two cells tall; it opens and closes from the middle (1 cell, 3, 5).
 * Enemies' are in row 5, the party's in row 18, a vehicle's own at row 15. Left as they were they sat in
 * the enemies' layer: behind the party they were over, in the fog, under a vehicle's dashboard. So they are
 * read here, taken out of the picture and drawn with the menus (draw_popups), on top. */
#define POP_TILE0 0x5E4
#define POP_TILE1 0x5FF
typedef struct {
    int row, col, n;              /* its top row, first cell and width in cells now */
    int x;                        /* its left edge on screen, game pixels: the cell's, with plane A's scroll */
    int value, heal;              /* the number (-1: none shown yet), in the healing figures (yellow) */
    int party;                    /* over the party (or the vehicle): not an enemy's */
} Popup;
#define MAX_POPUPS 10
static Popup popups[MAX_POPUPS];
static int npopups;
static uint8_t pop_cell[64 * 32];         /* cells of the popups taken out */

static int popup_tile(uint16_t e) { int t = e & 0x7FF; return (e & 0x8000) && t >= POP_TILE0 && t <= POP_TILE1; }

/* plane A's horizontal scroll on line y (full screen, by cell or by line: as vdp.c reads it), -256..255:
 * the game slides the enemies with it (a vehicle's shot), and their numbers go with them */
static int plane_a_scroll(int y) {
    uint32_t hs = (uint32_t)(vdp.reg[13] & 0x3F) << 10;
    int hmode = vdp.reg[11] & 3;
    uint32_t hrow = hmode == 3 ? (uint32_t)y : hmode == 2 ? (uint32_t)(y & ~7) : 0;
    uint32_t ha = (hs + hrow * 4) & 0xFFFF;
    int v = (vdp.vram[ha] << 8 | vdp.vram[ha + 1]) & 0x1FF;
    return v >= 256 ? v - 512 : v;
}

/* a figure's top cell: 0-9, -1 a blank (no leading zeros), -2 anything else (the frame). The game's table
 * (ROM $25EC on): the damage figures' tops, then the healing ones'; a 9 is the 0's top mirrored */
static int popup_digit(uint16_t e, int *heal) {
    static const uint16_t HIT[9] = {0x5E6, 0x5E7, 0x5E9, 0x5EB, 0x5EC, 0x5EE, 0x5EF, 0x5F0, 0x5F2};
    static const uint16_t HEAL[9] = {0x5F3, 0x5F4, 0x5F6, 0x5F8, 0x5F9, 0x5FB, 0x5FC, 0x5FD, 0x5FF};
    int t = e & 0x7FF, mirrored = (e & 0x0800) != 0;
    if (t == 0x5E5) return -1;
    if (mirrored) {
        if (t == 0x5E6) return 9;
        if (t == 0x5F3) { *heal = 1; return 9; }
        return -2;
    }
    for (int i = 0; i < 9; i++) {
        if (t == HIT[i]) return i;
        if (t == HEAL[i]) { *heal = 1; return i; }
    }
    return -2;
}

static void read_popups(void) {
    npopups = 0;
    memset(pop_cell, 0, sizeof pop_cell);
    for (int r = 0; r < 27; r++)
        for (int c = 0; c < 40; c++) {
            if (!popup_tile(nt(r, c)) || (r > 0 && popup_tile(nt(r - 1, c))) || (c > 0 && popup_tile(nt(r, c - 1)))) continue;
            int n = 1;
            while (c + n < 40 && popup_tile(nt(r, c + n))) n++;
            if ((n != 1 && n != 3 && n != 5) || npopups >= MAX_POPUPS) continue;   /* not one as known: the game's own stays */
            int first = n == 5 ? 1 : 0, figures = n == 1 ? 0 : 3, value = 0, seen = 0, heal = 0, ok = 1;
            for (int i = 0; i < figures && ok; i++) {
                int d = popup_digit(nt(r, c + first + i), &heal);
                if (d == -2 || (d == -1 && seen)) ok = 0;
                else if (d >= 0) { value = value * 10 + d; seen = 1; }
            }
            if (!ok) continue;
            Popup *p = &popups[npopups++];
            p->row = r; p->col = c; p->n = n;
            p->x = c * 8 + plane_a_scroll(r * 8);
            p->value = seen ? value : -1;
            p->heal = heal;
            p->party = vehicle ? r >= 12 : r >= 14;
            for (int y = 0; y < 2; y++)
                for (int x = 0; x < n; x++) pop_cell[(r + y) * 64 + c + x] = 1;
        }
    {   /* PSIV_BUI_LOG=1: the numbers as they come and go */
        static int log_on = -1, last = -1;
        if (log_on < 0) { const char *v = getenv("PSIV_BUI_LOG"); log_on = v && *v == '1'; }
        int key = npopups;
        for (int i = 0; i < npopups; i++) key = key * 31 + popups[i].col * 64 + popups[i].n * 8 + popups[i].value;
        if (log_on && key != last)
            for (int i = 0; i < npopups; i++)
                printf("battleui: number %d%s at row %d col %d (x %d), %d cells, %s\n", popups[i].value,
                       popups[i].heal ? " (heal)" : "", popups[i].row, popups[i].col, popups[i].x, popups[i].n,
                       popups[i].party ? "party" : "enemy");
        last = key;
    }
}

int battleui_popup(int i, int *x, int *y, int *w, int *h) {
    if (!active || i < 0 || i >= npopups) return 0;
    *x = popups[i].x; *y = popups[i].row * 8; *w = popups[i].n * 8; *h = 16;
    return 1;
}

/* window art in a vehicle's battle: its frames and checkboxes, and the font
 * anywhere but the dashboard's SP readout */
static int veh_ui_tile(uint16_t e, int r, int c) {
    int t = e & 0x7FF;
    if (t >= V_BOX && t <= V_VERT) return 1;
    if (psiv_cart == CART_JAPAN && t >= 0x19B && t <= 0x19E) return 1;
    return t >= 0x680 && !(r == V_SP_ROW && c >= V_SP_COL0 && c <= V_SP_COL1);
}

/* The two palettes and the vehicle tileset have different border marks.
 * Map them to the pair understood by the Japanese window decoder. */
static int jp_border_mark(int tile) {
    int offset = tile - (vehicle ? 0x19B : 0x6EF);
    return (unsigned)offset < 4 ? 0x6F1 + (offset & 1) : 0;
}

static void read_windows(void) {
    int jp = psiv_cart == CART_JAPAN;
    /* (a vehicle's windows: the cockpit's frame, the same tile at each corner) */
    int corner = vehicle ? V_CORNER : T_CORNER, horiz = vehicle ? V_HORIZ : T_HORIZ, vert = vehicle ? V_VERT : T_VERT;
    int box_on = vehicle ? V_BOX_ON : T_BOX_ON;
    nwins = 0;
    for (int r = 0; r < 28 && nwins < MAX_WINS; r++)
        for (int c = 0; c < 40 && nwins < MAX_WINS; c++) {
            if (!is(nt(r, c), corner, 0)) continue;
            int c2 = c + 1, r2 = r + 1;
            while (c2 < 64) {
                int t = nt(r, c2) & 0x7FF;
                if (t != horiz && (vehicle || t != T_TEE) && !(jp && jp_border_mark(t))) break;
                c2++;
            }
            if (c2 >= 64 || (nt(r, c2) & 0x7FF) != corner || (!vehicle && !is(nt(r, c2), T_CORNER, 0x800))) continue;
            while (r2 < 32 && (nt(r2, c) & 0x7FF) == vert) r2++;
            if (r2 >= 32 || (nt(r2, c) & 0x7FF) != corner || (!vehicle && !is(nt(r2, c), T_CORNER, 0x1000))) continue;
            Win *w = &wins[nwins];
            w->x = c; w->y = r; w->w = c2 - c + 1; w->h = r2 - r + 1;
            w->cursor = -1;
            if (w->w < 3 || w->h < 3 || w->h - 2 > 26 || w->w - 2 > 40) continue;
            for (int y = 0; y < w->h - 2; y++)
                for (int x = 0; x < w->w - 2; x++) {
                    uint16_t e = nt(r + 1 + y, c + 1 + x);
                    int t = e & 0x7FF;
                    uint32_t cp = 0;
                    w->ch2[y][x] = 0;
                    if (t == box_on) w->cursor = y;
                    else if (jp) {
                        int above = nt(r + y, c + 1 + x) & 0x7FF;
                        int mark = y == 0 ? jp_border_mark(above) : 0;
                        uint32_t second;
                        cp = hdtext_jp_window_char(t, mark ? mark : above,
                                                   nt(r + 1 + y, c + x) & 0x7FF,
                                                   nt(r + 1 + y, c + 2 + x) & 0x7FF, &second);
                        w->ch2[y][x] = (uint16_t)second;
                    }
                    else if (t >= 0x680 && t < 0x700 && t != T_BOX) cp = hdtext_win_char(t - 0x680);
                    else if (t >= 0x7BF && t < 0x7BF + 0x40) cp = hdtext_win_char(t - 0x7BF);
                    w->ch[y][x] = cp == ' ' ? 0 : cp;
                    w->dim[y][x] = (uint8_t)((e >> 13 & 3) == 2);
                }
            nwins++;
        }
}

static void party_reset(void);
static void party_frame(void);
static int menu_of(int r2);
static int words_window(const Win *w, int menu);

void battleui_frame(void) {
    active = 0;
    vdp_plane_a_override = NULL;
    vdp_sprite_hidden = NULL;
    vdp_plane_a_flags = NULL;
    vdp_tile_shadow = NULL;
    vdp_plane_a_back = NULL;
    if (!enabled || !ui_ready()) { party_reset(); return; }
    if (r16(GAME_MODE_INDEX) / 4 != MODE_BATTLE) { party_reset(); return; }
    if (!(vdp.reg[1] & 0x40) || (vdp.reg[16] & 3) != 1) return;    /* display on, 64-cell planes */
    active = 1;
    vx0 = vdp_view_x0;
    vehicle = (int)r16(VEHICLE_INDEX);

    /* the game's windows as they are now, then out of the picture */
    read_windows();
    read_popups();
    for (int r = 0; r < 32; r++)
        for (int c = 0; c < 64; c++) {
            uint16_t e = nt(r, c), o = 0xFFFF;
            if (pop_cell[r * 64 + c] || (vehicle ? veh_ui_tile(e, r, c) : ui_tile(e))) {
                o = 0;
                if (r >= CLEAN_ROW0 && r < CLEAN_ROW0 + CLEAN_ROWS && c < 40) {
                    uint16_t k = (uint16_t)r16(CLEAN_MAP + (unsigned)(r - CLEAN_ROW0) * 0x50u + (unsigned)c * 2u);
                    if (!(vehicle ? veh_ui_tile(k, r, c) : ui_tile(k)) && !popup_tile(k)) o = k;
                }
            } else if (vehicle && r == V_SP_ROW && c >= V_SP_COL0 && c <= V_SP_COL1 && (e & 0x7FF) >= 0x680) {
                /* the SP readout: the monitor's blank glass in its place (the dashboard is mirror-symmetric
                 * and its right monitor is empty); the figures are drawn by battleui_draw */
                o = (uint16_t)(nt(r, 39 - c) ^ 0x0800);
            }
            override[r * 64 + c] = o;
        }
    /* An edition draws its words as pictures of them, which aren't read here (hdtext.c): its windows of words --
     * the enemies' names, the messages, the results -- stay as it draws them */
    if (psiv_cart == CART_RT) {
        int menu = menu_of((int)(r16(BATTLE_ROUTINE_2) & 0x7FFF));
        for (int i = 0; i < nwins; i++)
            if (words_window(&wins[i], menu))
                for (int y = 0; y < wins[i].h; y++)
                    for (int x = 0; x < wins[i].w; x++) override[((wins[i].y + y) & 31) * 64 + ((wins[i].x + x) & 63)] = 0xFFFF;
    }
    vdp_plane_a_override = override;
    if (vehicle) { npointers = 0; party_reset(); return; }          /* no party in the picture, no cursor sprites */
    memset(cell_flags, 0, sizeof cell_flags);
    vdp_plane_a_flags = cell_flags;
    vdp_tile_shadow = shadow;
    memset(back_cells, 0xFF, sizeof back_cells);
    vdp_plane_a_back = back_cells;

    /* cursor sprites: high priority, palette 3, the arrow tiles */
    memset(hidden, 0, sizeof hidden);
    npointers = 0;
    uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
    for (int i = 0; i < 80; i++) {
        const uint8_t *s = &vdp.vram[(sat + (uint32_t)i * 8) & 0xFFFF];
        uint16_t attr = (uint16_t)(s[4] << 8 | s[5]);
        int tile = attr & 0x7FF;
        if ((attr & 0xE000) == 0xE000 && tile >= 0x17C && tile <= 0x183) {
            hidden[i] = 1;
            int y = ((s[0] << 8 | s[1]) & 0x3FF) - 128, x = vdp_sprite_x((unsigned)(s[6] << 8 | s[7]));
            if (npointers < 8 && x > -16 && x < 336 && y > -16 && y < 240) {
                pointers[npointers].x = x;
                pointers[npointers].y = y;
                pointers[npointers].down = (attr & 0x1000) != 0;
                npointers++;
            }
        }
    }
    vdp_sprite_hidden = hidden;
    party_frame();
}

/* ------------------------------------------------------------------ battle state */
enum { M_NONE, M_MAIN, M_COMMAND, M_TECH, M_SKILL, M_ITEM, M_TARGET_ENEMY, M_TARGET_ALLY, M_VEH_MAIN, M_VEH_WEAPON,
       M_MACRO };                 /* (the Macro option's letters: the game's own window redrawn, for the mouse only) */
#define MACRO_INDEX 0x41D6u       /* Battle_Macro_Index: the letter under the cursor, 0-7 (Battle_MacroWindows, $30) */

static int menu_of(int r2) {
    switch (r2) {
    case 0x33: case 0x34: case 0x35: return M_VEH_MAIN;       /* a vehicle: ATTAC / OPTIN / RUN */
    case 0x36: case 0x37: case 0x38: return M_VEH_WEAPON;     /* its two special weapons ("optins") */
    case 0x01: case 0x02: case 0x03: return M_MAIN;
    case 0x04: case 0x05: case 0x06: case 0x0A: case 0x09: case 0x12: case 0x18: return M_COMMAND;
    case 0x07: case 0x08: case 0x0B: case 0x0E: case 0x0F: return M_TECH;
    case 0x10: case 0x11: case 0x13: case 0x14: case 0x15: return M_SKILL;
    case 0x16: case 0x17: case 0x19: case 0x1A: case 0x1B: return M_ITEM;
    case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F:   /* the item pages */
    case 0x40: case 0x41: case 0x42: case 0x43: return M_ITEM;                       /* being built */
    case 0x0C: return M_TARGET_ENEMY;
    case 0x0D: return M_TARGET_ALLY;
    default: return M_NONE;
    }
}

/* a window of the game's that is drawn again from its letters (draw_window): the enemies' names, a message, the
 * results. Not the status bar (the party's cards instead), nor with a menu up its windows (drawn from the state) */
static int words_window(const Win *w, int menu) {
    if (!vehicle && w->y >= 20 && w->w >= 30) return 0;
    return menu == M_NONE || w->y < 4;
}

/* the character a fighter is (party fighters 0-4), or -1 */
static int fighter_char(int k) {
    if (k < 0 || k > 4 || !r16(FIGHTERS + (unsigned)k * 0x40)) return -1;
    uint32_t stats = ui_ram32(FIGHTERS + (unsigned)k * 0x40 + 4) & 0xFFFF;
    if (stats < CHAR_STATS || stats >= CHAR_STATS + 11 * 0x80 || (stats - CHAR_STATS) % 0x80) return -1;
    return (int)((stats - CHAR_STATS) / 0x80);
}

/* the n-th fighter present from `first`, as an index (or -1) */
static int nth_fighter(int first, int last, int n) {
    for (int k = first; k <= last; k++)
        if (r16(FIGHTERS + (unsigned)k * 0x40) && n-- == 0) return k;
    return -1;
}

/* ------------------------------------------------------------------ the party in the picture */
/* PSIV shows the whole party only at the main menu (and for techniques on all
 * of them): while commands are chosen it shows only the member choosing (its
 * command window over part of them); while the battle plays out, only the
 * one acting (often as a sprite at the enemy instead) or the one an enemy
 * attacks, stood in front of that enemy. The port keeps everyone standing in
 * their place: each member's name-table cells and the tiles they use are
 * kept while they stand at the main menu (and while they choose), and drawn
 * back into plane A wherever the game leaves a member out -- from the port's
 * copy of the tiles (the game reuses an attacker's VRAM for its attack
 * sprites) and behind low-priority sprites (so the game's attacks and
 * effects still pass in front). Members the game draws itself are left to it,
 * where it stands them (one acting or attacked, under the enemy), with
 * whoever's place that is showing behind them; the one acting stays out of
 * their place while action sprites are on screen; the dead stay out. */
#define PARTY_ROW0 4
#define PARTY_ROWS 17                       /* rows 4-20: the battle area above the status window */
#define CURRENT_ACTOR 0x4142u               /* during the actions: fighter + 1 (shares RAM with the skill list) */
typedef struct {
    int valid, base, col0, x;               /* art (first tile); their place: first column, centre (game x) */
    uint16_t cell[PARTY_ROWS][6];           /* name-table entries; 0 = not theirs */
} Member;
static Member members[5];
static int home_x[5];                       /* each one's place (fighter +$C) as they stand at the menus */
/* ... and the game's own table of those places, by fighter (ROM $9A62: centre,
 * left, right, far left, far right), whatever the party's size */
static const int LINE_X[5] = {0x120, 0xF0, 0x150, 0xC0, 0x180};
static int standing;                        /* members on screen at the last main menu */
static int restore;                         /* the members drawn back this frame */
static int shown;                           /* the members in the picture this frame (theirs or the game's) */

/* their aura (see below): how strong, gold (0) or cyan (1); motes rising */
static float aura_level[5], aura_mix[5];
typedef struct { float x, y, vy, life, max_life, size, phase; } Mote;
#define MAX_MOTES 40
static Mote motes[MAX_MOTES];
static int nmotes;
static float mote_due;

/* (at either priority: the game draws one an enemy's technique lands on at low priority while its
 * effect passes over them, and they are still there) */
static int party_tile(uint16_t e) { int t = e & 0x7FF; return t >= 0x180 && t < 0x280; }

/* The camera pan (battleui_pan, drawn by depth.c): while the battle plays
 * out, the one the game stands away from their place (attacked, or a caster
 * or archer, under an enemy) and how far; whose each party tile is; and
 * everyone else's picture as kept, at their places, to slide along. */
static int pan_on = 1, pan_member = -1, pan_dx;
static uint8_t tile_owner[0x800];                 /* member + 1, by tile */
static uint16_t pan_cells[32 * 64];               /* the others' kept cells, at their places */
static uint8_t pan_owner[32 * 64];                /* member + 1 */
void battleui_set_pan(int on) { pan_on = on; }
int  battleui_pan_enabled(void) { return pan_on; }

/* rewind: the party as kept (the members' cells and their tiles' copy go
 * with the game's state) */
#define PARTY_FIELDS(F) F(members) F(home_x) F(standing) F(restore) F(shown) F(aura_level) F(aura_mix) F(shadow)
size_t battleui_state_save(uint8_t *out) {
    size_t n = 0;
#define SAVE(x) if (out) memcpy(out + n, &(x), sizeof(x)); n += sizeof(x);
    PARTY_FIELDS(SAVE)
#undef SAVE
    return n;
}

size_t battleui_state_load(const uint8_t *in) {
    size_t n = 0;
#define LOAD(x) memcpy(&(x), in + n, sizeof(x)); n += sizeof(x);
    PARTY_FIELDS(LOAD)
#undef LOAD
    nmotes = 0;
    return n;
}

/* command input: anything but the main menu and the battle playing out */
static int choosing(int menu) { return menu != M_NONE && menu != M_MAIN; }

static void party_reset(void) {
    memset(members, 0, sizeof members);
    memset(home_x, 0, sizeof home_x);
    standing = restore = shown = 0;
    memset(seen_ptr_ok, 0, sizeof seen_ptr_ok);
    memset(tile_owner, 0, sizeof tile_owner);
    memset(aura_level, 0, sizeof aura_level);
    nmotes = 0;
    mote_due = 0;
}

/* the game's low-priority sprites on screen: a character mid-action, its
 * weapon, a technique's effect (the menu cursors are high priority) */
static int low_sprites(void) {
    uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
    int link = 0, count = 0, n = 0;
    do {
        const uint8_t *s = &vdp.vram[(sat + (uint32_t)link * 8) & 0xFFFF];
        const uint8_t *c = &vdp.sat_cache[((uint32_t)link * 8) & 0x3FF];
        int sy = ((c[0] << 8 | c[1]) & 0x3FF) - 128, sx = vdp_sprite_x((unsigned)(s[6] << 8 | s[7]));
        if (!(s[4] & 0x80) && sx > -32 && sx < 352 && sy > -32 && sy < 224) n++;
        link = c[3] & 0x7F;
    } while (link && ++count < 80);
    return n;
}

/* Where the game draws a member when not in the columns of their x: an
 * archer (Kyra's throw) or a caster is drawn in the middle of the line with
 * the x left as it was. Their tiles, wherever they are, matched against the
 * picture kept at the menus (an action's frames go into the member's own
 * VRAM, under the same name-table entries); -1 if not found. */
static int find_member(const Member *m, int lo, int hi) {
    if (!m->valid) return -1;
    for (int r = 0; r < PARTY_ROWS; r++)
        for (int col = 0; col < 64; col++) {
            uint16_t e = nt(PARTY_ROW0 + r, col);
            int t = e & 0x7FF;
            if (!party_tile(e) || t < lo || t >= hi) continue;
            for (int c = 0; c < 6; c++)
                if (m->cell[r][c] && (m->cell[r][c] & 0x7FF) == t) return col - c;
        }
    return -1;
}

/* a cell as the game has it under its windows and numbers (its copy without them, in override by now) */
static uint16_t nt_under(int r, int c) {
    uint16_t e = nt(r, c);
    int i = (r & 31) * 64 + (c & 63);
    return ui_tile(e) || pop_cell[i] ? override[i] : e;
}

static void party_frame(void) {
    int r2 = (int)(r16(BATTLE_ROUTINE_2) & 0x7FFF), menu = menu_of(r2);
    int results = (r2 >= 0x1E && r2 <= 0x26) || (r2 >= 0x2D && r2 <= 0x2F);
    /* their cells and tiles are kept while they stand at the main menu or choose */
    int keep = menu == M_MAIN || choosing(menu);
    int bases[5], alive = 0;
    for (int k = 0; k < 5; k++) {
        int id = fighter_char(k);
        bases[k] = id >= 0 ? (int)(r16(FIGHTERS + (unsigned)k * 0x40 + 0x0E) >> 5) : -1;
        if (id >= 0 && r16(CHAR_STATS + (unsigned)id * 0x80 + 0x0E) && !(r8(CHAR_STATS + (unsigned)id * 0x80 + 0x16) & 0x44))
            alive |= 1 << k;                         /* HP left, not dead (bit 2; bit 6 for androids) */
    }
    int present = 0, moved = 0, now_col[5] = {0};
    memset(tile_owner, 0, sizeof tile_owner);
    for (int k = 0; k < 5; k++) {
        Member *m = &members[k];
        if (bases[k] < 0) { m->valid = 0; continue; }
        /* where the game has them now; their home is m->col0 */
        int x = (int)r16(FIGHTERS + (unsigned)k * 0x40 + 0x0C) - 128, col0 = (x - 24) >> 3;
        int lo = bases[k], hi = lo + 0x30;          /* their tiles: up to the next member's */
        for (int j = 0; j < 5; j++) if (bases[j] > lo && bases[j] < hi) hi = bases[j];
        for (int t = lo; t < hi && t < 0x800; t++) tile_owner[t] = (uint8_t)(k + 1);
        if (m->valid && (m->base != lo || (keep && m->col0 != col0))) m->valid = 0;
        uint16_t now[PARTY_ROWS][6];
        int any = 0;
        for (int pass = 0; pass < 2 && !any; pass++) {
            if (pass) {                               /* not there: drawn elsewhere? */
                if (keep || (col0 = find_member(m, lo, hi)) < 0) break;
            }
            for (int r = 0; r < PARTY_ROWS; r++)
                for (int c = 0; c < 6; c++) {
                    /* (mid-action a window may be over them: "Atk Pow is Up!" over the one who cried) */
                    uint16_t e = keep ? nt(PARTY_ROW0 + r, col0 + c) : nt_under(PARTY_ROW0 + r, col0 + c);
                    int t = e & 0x7FF;
                    now[r][c] = e;
                    if (party_tile(e) && t >= lo && t < hi) any = 1;
                }
        }
        if (!any) continue;
        present |= 1 << k;
        now_col[k] = col0;
        if (m->valid && col0 != m->col0) moved |= 1 << k;   /* stood in front of the action */
        if (!keep) continue;                          /* mid-action they may be in another pose */
        for (int r = 0; r < PARTY_ROWS; r++)          /* cells under a window keep what they had */
            for (int c = 0; c < 6; c++) {
                uint16_t e = now[r][c];
                int t = e & 0x7FF;
                if (party_tile(e) && t >= lo && t < hi) {
                    m->cell[r][c] = e;
                    memcpy(&shadow[t * 32], &vdp.vram[t * 32], 32);
                } else if (!m->valid || !ui_tile(e)) m->cell[r][c] = 0;
            }
        m->valid = 1; m->base = lo; m->col0 = col0; m->x = x;
        home_x[k] = x + 128;
    }
    if (menu == M_MAIN) standing = present;
    else if (!keep) standing |= present & alive;     /* e.g. revived, and drawn by the game */
    /* while the party acts, the one acting is out of their place while their
     * sprites (or their technique's) are on screen */
    int out = 0;
    if (!keep && !results) {
        unsigned a = r16(CURRENT_ACTOR);
        if (a >= 1 && a <= 5 && low_sprites()) out = 1 << (a - 1);
    }
    restore = standing & alive & ~out;
    if (!keep) restore &= ~present;                   /* the ones the game draws are its own */
    shown = restore | present;
    /* the pan: the first one the game stood away from their place (the Camera off too: depth.c steps them
     * forward instead of turning to them) */
    pan_member = -1;
    pan_dx = 0;
    if (!keep && !results)
        for (int k = 0; k < 5; k++)
            if ((moved >> k & 1) && members[k].valid) { pan_member = k; pan_dx = (now_col[k] - members[k].col0) * 8; break; }
    /* a blow that fells the one stood there makes them blink, in the picture one frame in two: still
     * stood there in between, or the view turns back and forth with it */
    static int hold_member = -1, hold_dx, hold_left;
    if (pan_member >= 0) { hold_member = pan_member; hold_dx = pan_dx; hold_left = 6; }
    else if (hold_member >= 0 && hold_left > 0 && !keep && !results && members[hold_member].valid
             && !((present | alive) >> hold_member & 1)) {
        hold_left--;
        pan_member = hold_member;
        pan_dx = hold_dx;
    } else hold_member = -1;
    memset(pan_owner, 0, sizeof pan_owner);
    for (int k = 0; k < 5; k++) {
        const Member *m = &members[k];
        if (k == pan_member || !(shown >> k & 1) || !m->valid) continue;
        for (int r = 0; r < PARTY_ROWS; r++)
            for (int c = 0; c < 6; c++) {
                int row = PARTY_ROW0 + r, col = m->col0 + c;
                if (!m->cell[r][c] || col < 0 || col >= 64) continue;
                pan_cells[row * 64 + col] = m->cell[r][c];
                pan_owner[row * 64 + col] = (uint8_t)(k + 1);
            }
    }
    {   /* PSIV_BUI_LOG=1: the party on screen as the battle state changes */
        static int log_on = -1, last = -1;
        if (log_on < 0) { const char *v = getenv("PSIV_BUI_LOG"); log_on = v && *v == '1'; }
        int key = r2 << 24 | ((int)r16(COMD_INPUT) & 15) << 20 | moved << 15 | present << 10 | restore << 5
                | ((int)r16(CURRENT_ACTOR) & 31);
        if (log_on && key != last)
            printf("battleui: L%llu routine %02X fighter %u actor %04X present %02X moved %02X standing %02X restore %02X"
                   " pan %d %d\n", (unsigned long long)frame_logical, r2, r16(COMD_INPUT), r16(CURRENT_ACTOR), present,
                   moved, standing, restore, pan_member, pan_dx);
        last = key;
    }
    /* The game stands one acting (a caster, an archer) or one an enemy
     * attacks under that enemy, often in another member's place, and plays
     * the action there: what they cast reaches from their hands to the
     * enemy, a lunge or a bolt lands on them. That stays as the game draws it
     * (moving any of it apart from the rest is what broke sprites up); the
     * rest keep their places, and one whose place the game drew someone in
     * shows behind them, pixel by pixel (back_cells). */
    for (int k = 0; k < 5; k++) {
        const Member *m = &members[k];
        if (!(restore >> k & 1) || !m->valid) continue;
        for (int r = 0; r < PARTY_ROWS; r++)
            for (int c = 0; c < 6; c++) {
                uint16_t e = m->cell[r][c];
                int row = PARTY_ROW0 + r, col = m->col0 + c;
                if (!e || col < 0 || col >= 64) continue;
                uint16_t cur = nt(row, col);
                int under = ui_tile(cur) || pop_cell[row * 64 + col];
                /* mid-action, under a window or a number of the game's: what the game has there (its
                 * copy without windows, in override already), someone it stood here, is still its own
                 * (or Gryz lost his body to Chaz's, in whose place he stood, while "Atk Pow is Up!"
                 * was over him) */
                if (under && !keep) { cur = override[row * 64 + col]; under = 0; }
                if ((cur & 0x7FF) && !under) {
                    /* behind what the game drew there (vdp.h: or over it, if that is at low priority;
                     * but never over one of the party the game drew that way) */
                    back_cells[row * 64 + col] = !(cur & 0x8000) && tile_owner[cur & 0x7FF] ? (uint16_t)(e & 0x7FFF) : e;
                    continue;
                }
                override[row * 64 + col] = e;
                cell_flags[row * 64 + col] = 3;               /* behind low sprites, from the copy */
            }
    }
}

static const char *const COMMANDS[5] = {"Attack", "Technique", "Skill", "Item", "Defend"};
static const char *const COMMAND_HELP[5] = {
    "Strike an enemy with your weapon.",
    "Use a technique. Costs TP.",
    "Use a skill. Its uses come back with rest.",
    "Use something from the pack, or what you wear.",
    "Brace, and take less damage this turn.",
};
static const uint32_t COMMAND_COLOR[6] = {0xB8C4E8, 0xFFA77A, 0x8FD3FF, 0xFFD27A, 0x9BE89B, 0xC8C8FF};

/* ------------------------------------------------------------------ drawing helpers */
/* The look is the camp menu's (fieldmenu.c): its framed windows, its
 * colours, one size of text, a pale bar under the cursor's row. */
#define WHITE   0xFFFFFFu
#define SOFT    0xAEBEF0u         /* labels */
#define FAINT   0x7C8CCCu         /* what cannot be chosen */
#define NAVY    0x16287Au         /* text on the cursor's bar */
#define BAR     0xE8ECF8u         /* the cursor's row */
#define BAR_OFF 0x4868C8u         /* a choice made, the cursor elsewhere */
#define ILL     0xFF9E9Eu         /* down, poisoned, ... */
#define CAP     5.6f              /* capitals' height, game pixels */

static UiCanvas cv;
static float S;                   /* output pixels per game pixel */
static float cap_k = 1.0f;        /* a line made smaller to fit (text_snug): text()'s size, of CAP */
static float OX;                  /* game x 0 in the view, game pixels */
static float fade = 1.0f;         /* the game's own fades */

static float SX(float gx) { return (gx + OX) * S; }
static float SY(float gy) { return gy * S; }
static int AL(float a) { a *= fade; return a <= 0 ? 0 : a >= 255 ? 255 : (int)a; }

static void win(float x0, float y0, float x1, float y1, float alpha) {
    ui_frame_window_a(&cv, SX(x0), SY(y0), SX(x1), SY(y1), S, AL(255 * alpha));
}
/* the bar behind a row whose text sits on `base` */
static void bar(float x0, float x1, float base, uint32_t c, float alpha) {
    ui_round_rect(&cv, SX(x0), SY(base - 8.6f), SX(x1), SY(base + 3.2f), 1.5f * S, c, AL(255 * alpha));
}
/* on a window of another colour than blue: letters with a dark edge, so they read on any of them */
static int edged, metered;        /* metered: the party's windows, whose figures stand in their meters */
static uint32_t edge_rgb;
/* (the letters eight times, a little to each side. What they cover is worked out once and kept: a card's words and
 * figures stand still, and drawn afresh every frame they cost the Odin a millisecond of each) */
typedef struct { char s[40]; float X, Y, wide, cap; int x0, y0, w, h, room; uint8_t *cover; unsigned used; } Edge;
static Edge edges[32];
static void edges_forget(void) { for (int i = 0; i < 32; i++) edges[i].s[0] = 0; }
static Edge *edge_of(float X, float Y, const char *s) {
    static const float D[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-0.7f, -0.7f}, {0.7f, -0.7f}, {-0.7f, 0.7f}, {0.7f, 0.9f}};
    static unsigned clock;
    static uint32_t *px;
    static int px_room;
    float cap = CAP * cap_k * S, wide = ui_text_width(s, cap), e = fmaxf(1.0f, 0.42f * S);   /* (wide: another font or language) */
    Edge *k = &edges[0];
    clock++;
    for (int i = 0; i < 32; i++) {
        Edge *t = &edges[i];
        if (t->s[0] && t->X == X && t->Y == Y && t->cap == cap && t->wide == wide && !strcmp(t->s, s)) { t->used = clock; return t; }
        if (!t->s[0] ? k->s[0] : k->s[0] && t->used < k->used) k = t;
    }
    if (strlen(s) >= sizeof k->s || wide <= 0.0f) return NULL;
    k->s[0] = 0;
    k->x0 = (int)floorf(X - cap - e) & ~1;                    /* (even: a half rounds as it would where it is drawn) */
    k->y0 = (int)floorf(Y - 2.0f * cap - e) & ~1;
    k->w = (int)(wide + 2.0f * (cap + e)) + 4;
    k->h = (int)(3.0f * cap + 2.0f * e) + 4;
    int n = k->w * k->h;
    if (n > px_room) {
        uint32_t *p = realloc(px, (size_t)n * sizeof *px);
        if (!p) return NULL;
        px = p; px_room = n;
    }
    if (n > k->room) {
        uint8_t *p = realloc(k->cover, (size_t)n);
        if (!p) return NULL;
        k->cover = p; k->room = n;
    }
    for (int i = 0; i < n; i++) px[i] = 0xFF000000u;
    UiCanvas t = cv;
    t.px = px; t.stride = k->w; t.x0 = t.y0 = 0; t.x1 = k->w; t.y1 = k->h;
    for (int i = 0; i < 8; i++) ui_text(&t, X + D[i][0] * e - (float)k->x0, Y + D[i][1] * e - (float)k->y0, cap, s, 0xFFFFFF, 255);
    for (int i = 0; i < n; i++) k->cover[i] = (uint8_t)(px[i] & 255);
    snprintf(k->s, sizeof k->s, "%s", s);
    k->X = X; k->Y = Y; k->cap = cap; k->wide = wide; k->used = clock;
    return k;
}
static void text_edge(float X, float Y, const char *s, float alpha) {
    int al = AL(255 * alpha);
    const Edge *k = al > 0 && s[0] ? edge_of(X, Y, s) : NULL;
    if (!k) return;
    int xa = k->x0 < cv.x0 ? cv.x0 : k->x0, xb = k->x0 + k->w > cv.x1 ? cv.x1 : k->x0 + k->w;
    for (int y = k->y0 < cv.y0 ? cv.y0 : k->y0; y < k->y0 + k->h && y < cv.y1; y++) {
        const uint8_t *c = &k->cover[(size_t)(y - k->y0) * (size_t)k->w];
        uint32_t *row = &cv.px[(size_t)y * (size_t)cv.stride];
        if (xb > xa) row_cover(&row[xa], c + (xa - k->x0), xb - xa, edge_rgb, al);
    }
}
static float text(float gx, float base, const char *s, uint32_t c, float alpha) {
    if (edged) text_edge(SX(gx), SY(base), s, alpha);
    return ui_text(&cv, SX(gx), SY(base), CAP * cap_k * S, s, c, AL(255 * alpha)) / S;
}
static void text_right(float gx, float base, const char *s, uint32_t c, float alpha) {
    if (edged) text_edge(SX(gx) - ui_text_width(s, CAP * S), SY(base), s, alpha);
    ui_text_right(&cv, SX(gx), SY(base), CAP * S, s, c, AL(255 * alpha));
}
static void text_mid(float gx, float base, const char *s, uint32_t c, float alpha) {
    ui_text_center(&cv, SX(gx), SY(base), CAP * S, s, c, AL(255 * alpha));
}
static float width(const char *s) { return ui_text_width(s, CAP * S) / S; }
/* a line in the room it has: at the usual size, or smaller (down to three
 * quarters); 0 if it cannot be fitted */
static int text_fit(float gx, float base, float room, const char *s, uint32_t c, float alpha) {
    float w = width(s), cap = CAP;
    if (w > room) {
        cap = CAP * room / w;
        if (cap < CAP * 0.75f) return 0;
    }
    ui_text(&cv, SX(gx), SY(base), cap * S, s, c, AL(255 * alpha));
    return 1;
}
/* text cut off at x_right */
static void text_clip(float gx, float base, float x_right, const char *s, uint32_t c, float alpha) {
    int keep = cv.x1, lim = (int)SX(x_right);
    if (lim < cv.x1) cv.x1 = lim;
    if (cv.x1 > cv.x0) text(gx, base, s, c, alpha);
    cv.x1 = keep;
}

/* ... or made to end there: as much smaller as it takes, and cut off only where half the size won't do. (Most need a
 * tenth less at the most; "Flamesword" on a 4:3 screen's narrow card two fifths, a few of the Japanese items' names half) */
static void text_snug(float gx, float base, float x_right, const char *s, uint32_t c, float alpha) {
    float w = width(s), room = x_right - gx - 0.4f;           /* (a hair less: its last letter's edge) */
    cap_k = w > room ? fmaxf(room / w, 0.49f) : 1.0f;
    text_clip(gx, base, x_right, s, c, alpha);
    cap_k = 1.0f;
}

/* ... or, a name of more than one word that would come out much smaller ("Hyper Jammer" beside five in the party), on two
 * rows round `base`: parted where its longer row is shortest */
static void text_rows(float gx, float base, float x_right, const char *s, uint32_t c, float alpha) {
    float room = x_right - gx - 0.4f, w = width(s), least = w;
    char top[40];
    const char *part = NULL;
    if (w * 0.8f > room && strlen(s) < sizeof top)
        for (const char *q = s; (q = strchr(q + 1, ' ')) != NULL && q[1];) {
            snprintf(top, sizeof top, "%.*s", (int)(q - s), s);
            float a = width(top), b = width(q + 1), m = a > b ? a : b;
            if (m < least) { least = m; part = q; }
        }
    if (!part) { text_snug(gx, base, x_right, s, c, alpha); return; }
    snprintf(top, sizeof top, "%.*s", (int)(part - s), s);
    cap_k = fmaxf(fminf(room / least, 0.84f), 0.49f);
    text_clip(gx, base - 2.5f, x_right, top, c, alpha);
    text_clip(gx, base + 5.0f, x_right, part + 1, c, alpha);
    cap_k = 1.0f;
}

/* "AGILITY is UP!" -> "Agility is Up!": all-capital words in title case, the
 * way names read elsewhere in the port (HP, TP, LV and EXP stay) */
static void soften(char *s) {
    for (char *p = s; *p;) {
        char *q = p;
        int letters = 0, caps = 1;
        while (*q && *q != ' ' && *q != ':') {
            if (*q >= 'a' && *q <= 'z') caps = 0;
            if ((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z')) letters++;
            q++;
        }
        int keep = (q - p == 2 && (!strncmp(p, "HP", 2) || !strncmp(p, "TP", 2) || !strncmp(p, "LV", 2)))
                || (q - p == 3 && !strncmp(p, "EXP", 3));
        if (caps && letters >= 2 && !keep) {
            int first = 1;
            for (char *k = p; k < q; k++) {
                if (*k >= 'A' && *k <= 'Z') { if (!first) *k = (char)(*k - 'A' + 'a'); first = 0; }
                else if (*k == '-' || *k == '.') first = 1;
            }
        }
        p = *q ? q + 1 : q;
    }
}

static int utf8(uint32_t cp, char *o) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | cp >> 6); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    o[0] = (char)(0xE0 | cp >> 12); o[1] = (char)(0x80 | (cp >> 6 & 63)); o[2] = (char)(0x80 | (cp & 63));
    return 3;
}

/* The party's battle art is cut off at y 168, the top of the game's status
 * window, which hid the edge. The party's windows sit on a dock across the
 * whole view from just above that line, so the party stands behind it as in
 * the original, and a soft shadow above the dock lets them fade into it. */
#define DOCK_Y      165.0f
#define CARD_Y0     167.0f        /* a member's window, the battle playing out */
#define CARD_Y1     223.0f
/* while something is chosen the dock opens a bar for it under the party (so
 * no menu covers anyone) and the members' windows shorten to make room */
#define BAR_Y0      166.5f
#define BAR_Y1      184.0f
#define CARD_Y0_BAR 185.0f
static float strip_in;            /* 0..1, eased: the bar is up */
/* The members' pictures: the game's larger one of them where the window has the room (ui_face), the small
 * one where it has not -- while the command bar is up, on most screens. One dissolves into the other as the
 * windows grow and shrink (PsiLok, 2026-11-22: "could they dissolve to the higher quality portrait?"). */
static float face_mix = -1.0f;    /* 0..1, eased: how much of the larger picture shows (-1: not yet set) */
static int face_want;             /* where it is going: 1 the larger */

/* ------------------------------------------------------------------ the aura */
/* The member choosing glows: a soft light around their figure as it is in
 * the frame (after the depth camera), brightest at its outline, with motes
 * drifting up from it. Drawn before the dock and never over a party member's
 * own pixels, so it sits behind the party the way the party sits behind the
 * dock. An ally being targeted glows cyan the same way. */
#define AURA_PAD 12
#define AURA_W   (48 + 2 * AURA_PAD)
#define AURA_H   (PARTY_ROWS * 8 + 2 * AURA_PAD)
static uint32_t mote_rng = 0x2545F491u;
static float mrand(void) {                                     /* xorshift: 0..1 */
    mote_rng ^= mote_rng << 13; mote_rng ^= mote_rng >> 17; mote_rng ^= mote_rng << 5;
    return (float)(mote_rng & 0xFFFFFF) / 16777216.0f;
}

/* a box blur of radius r, in place (tmp: scratch of the same size; w at most AURA_W) */
static void box_blur(float *f, float *tmp, int w, int h, int r) {
    float inv = 1.0f / (float)(2 * r + 1);
    for (int y = 0; y < h; y++) {
        const float *s = f + y * w;
        float *d = tmp + y * w, acc = 0;
        for (int x = 0; x <= r && x < w; x++) acc += s[x];
        for (int x = 0; x < w; x++) {
            d[x] = acc * inv;
            if (x + r + 1 < w) acc += s[x + r + 1];
            if (x - r >= 0) acc -= s[x - r];
        }
    }
    float down[AURA_W] = {0};                          /* (the columns side by side) */
    for (int y = 0; y <= r && y < h; y++)
        for (int x = 0; x < w; x++) down[x] += tmp[y * w + x];
    for (int y = 0; y < h; y++) {
        float *d = f + y * w;
        for (int x = 0; x < w; x++) d[x] = down[x] * inv;
        if (y + r + 1 < h) for (int x = 0; x < w; x++) down[x] += tmp[(y + r + 1) * w + x];
        if (y - r >= 0) for (int x = 0; x < w; x++) down[x] -= tmp[(y - r) * w + x];
    }
}

static uint32_t mix_rgb(uint32_t a, uint32_t b, float t) {
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        float ca = (float)(a >> sh & 255), cb = (float)(b >> sh & 255);
        o |= (uint32_t)(ca + (cb - ca) * t + 0.5f) << sh;
    }
    return o;
}

static void add_light(uint32_t *p, uint32_t rgb, float a) {
    if (a <= 0.0f) return;
    int r = (int)(*p >> 16 & 255) + (int)((float)(rgb >> 16 & 255) * a);
    int g = (int)(*p >> 8 & 255) + (int)((float)(rgb >> 8 & 255) * a);
    int b = (int)(*p & 255) + (int)((float)(rgb & 255) * a);
    *p = 0xFF000000u | (uint32_t)(r > 255 ? 255 : r) << 16 | (uint32_t)(g > 255 ? 255 : g) << 8
       | (uint32_t)(b > 255 ? 255 : b);
}

/* where the party layer is in the output: output = (s * frame + b) * S (the
 * depth camera's last frame; s = 1, b = 0 without it) */
static void party_xform(float *s, float *bx, float *by) {
    float ex, ey;
    depth_to_screen(1, 0.0f, 0.0f, bx, by);
    depth_to_screen(1, 1.0f, 1.0f, &ex, &ey);
    *s = ex - *bx;
    if (*s < 0.5f || *s > 2.0f) { *s = 1.0f; *bx = *by = 0.0f; }
}

static int party_px(const VdpLine *l, int x) {
    uint8_t a = l->win_in[x] ? 0 : l->plane_a[x];
    return a && (a & 0x80) && party_tile(l->plane_a_tile[x]);
}

/* the aura's light on the picture, a row at a time (in pieces on several
 * cores, par.h): the halo and the rim, sampled from their blurred fields. A
 * row of a field is stretched to the picture's columns once; a pixel is then
 * a step from one such row toward the next */
#define AURA_ACROSS 640                                        /* (4 times the size, at the closest camera: 576) */
static float aura_glow[AURA_W * AURA_H], aura_rim[AURA_W * AURA_H];
static uint8_t aura_occ[AURA_W * AURA_H];
typedef struct {
    int X0, n, Y0, rw, rh, fy0;
    float s, by, a;
    uint32_t glow_rgb, rim_rgb;
    int16_t on[AURA_ACROSS], col[AURA_ACROSS];                 /* a picture's column: the field's it is on; the one before its middle ... */
    float frac[AURA_ACROSS];                                   /* ... and how far it is toward the next */
} AuraRows;

/* row y of a field across the picture (outside of the field: nothing) */
static void aura_across(const AuraRows *q, const float *f, int y, float *out) {
    float line[AURA_W + 4] = {0};
    if (y >= 0 && y < q->rh) memcpy(line + 2, f + y * q->rw, (size_t)q->rw * sizeof *line);
    for (int i = 0; i < q->n; i++) {
        float a = line[q->col[i] + 2], b = line[q->col[i] + 3];
        out[i] = a + (b - a) * q->frac[i];
    }
}

/* a light's colour, k of it, in each of four pixels */
static P4 light4(uint32_t rgb, F4 k) {
    I4 r = f4_int(f4_mul(f4((float)(rgb >> 16 & 255)), k)), g = f4_int(f4_mul(f4((float)(rgb >> 8 & 255)), k)), b = f4_int(f4_mul(f4((float)(rgb & 255)), k));
    return p4_of(i4_or(i4_or(i4_shl(r, 16), i4_shl(g, 8)), b));
}

static void aura_rows(void *ctx, int r0, int r1) {
    const AuraRows *q = ctx;
    float rows[4][AURA_ACROSS] = {{0}}, *g0 = rows[0], *g1 = rows[1], *e0 = rows[2], *e1 = rows[3];   /* glow, rim: the row above, the row below */
    uint32_t bare[AURA_ACROSS] = {0};                          /* all ones where none of the party stands */
    int n = q->n, above = -1000, on = -1000;
    const F4 none = f4(0.0f), full = f4(1.0f), least = f4(0.002f), more = f4(2.4f), glow_k = f4(q->a * 0.6f), rim_k = f4(q->a * 0.4f);
    for (int Y = q->Y0 + r0; Y < q->Y0 + r1; Y++) {
        float ly = (((float)Y + 0.5f) / S - q->by) / q->s - (float)q->fy0;
        int iy = (int)floorf(ly), y0 = (int)floorf(ly - 0.5f);
        if (y0 != above) {
            if (y0 == above + 1) {
                float *t = g0; g0 = g1; g1 = t;
                t = e0; e0 = e1; e1 = t;
            } else {
                aura_across(q, aura_glow, y0, g0);
                aura_across(q, aura_rim, y0, e0);
            }
            aura_across(q, aura_glow, y0 + 1, g1);
            aura_across(q, aura_rim, y0 + 1, e1);
            above = y0;
        }
        if (iy != on) {
            const uint8_t *occ = iy >= 0 && iy < q->rh ? aura_occ + iy * q->rw : NULL;
            for (int i = 0; i < n; i++) bare[i] = occ && q->on[i] >= 0 && q->on[i] < q->rw && occ[q->on[i]] ? 0 : 0xFFFFFFFFu;
            on = iy;
        }
        const F4 down = f4(ly - 0.5f - (float)y0);
        uint32_t *row = cv.px + (size_t)Y * (size_t)cv.stride + (size_t)q->X0, tail[4] = {0};
        for (int i = 0; i < n; i += 4) {
            F4 g = f4_load(g0 + i), e = f4_load(e0 + i);
            g = f4_add(g, f4_mul(f4_sub(f4_load(g1 + i), g), down));
            e = f4_add(e, f4_mul(f4_sub(f4_load(e1 + i), e), down));
            I4 some = i4_and(i4_or(f4_less(least, g), f4_less(least, e)), i4_load(bare + i));
            if (!i4_which(some)) continue;
            g = f4_min(full, f4_mul(f4_max(g, none), more));
            e = f4_min(full, f4_mul(f4_max(e, none), more));
            P4 halo = p4_keep(light4(q->glow_rgb, f4_mul(f4_mul(glow_k, g), f4_sqrt(g))), some), edge = p4_keep(light4(q->rim_rgb, f4_mul(rim_k, e)), some);
            uint32_t *d = row + i;
            if (i + 4 > n) { memcpy(tail, d, (size_t)(n - i) * sizeof *d); d = tail; }
            p4_store(d, p4_or(p4_add(p4_add(p4_load(d), halo), edge), p4_keep(p4(0xFF000000u), some)));
            if (d == tail) memcpy(row + i, tail, (size_t)(n - i) * sizeof *d);
        }
    }
}

/* k: the fighter; glow / rim: the light's colours; strength 0..1; t: seconds */
static void draw_aura(int k, uint32_t glow_rgb, uint32_t rim_rgb, float strength, float t, int frame_w,
                      int frame_h, int with_motes) {
    const Member *m = &members[k];
    if (!m->valid || strength <= 0.003f) return;
    int r0 = PARTY_ROWS, r1 = -1;
    for (int r = 0; r < PARTY_ROWS; r++)
        for (int c = 0; c < 6; c++)
            if (m->cell[r][c]) { if (r < r0) r0 = r; r1 = r; }
    if (r1 < 0) return;
    /* their pixels, and everyone's (the light never covers the party) */
    static float tmp[AURA_W * AURA_H];
    float *glow = aura_glow, *rim = aura_rim;
    uint8_t *occ = aura_occ;
    int fx0 = m->col0 * 8 + (int)OX - AURA_PAD, fy0 = (PARTY_ROW0 + r0) * 8 - AURA_PAD;
    int rw = AURA_W, rh = (r1 - r0 + 1) * 8 + 2 * AURA_PAD;
    int any = 0;
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++) {
            int fx = fx0 + x, fy = fy0 + y, i = y * rw + x, p = 0;
            if (fx >= 0 && fy >= 0 && fx < frame_w && fy < frame_h) p = party_px(&frame_lines[fy], fx);
            occ[i] = (uint8_t)p;
            glow[i] = rim[i] = p && x >= AURA_PAD && x < AURA_PAD + 48 ? 1.0f : 0.0f;
            any |= p;
        }
    if (!any) return;
    for (int i = 0; i < 3; i++) box_blur(glow, tmp, rw, rh, 4);
    box_blur(rim, tmp, rw, rh, 1);
    /* the halo shimmers, a slow pattern flowing upward */
    float sway[AURA_W];
    for (int x = 0; x < rw; x++) sway[x] = 1.7f * sinf((float)x * 0.35f + t * 1.3f);
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++) glow[y * rw + x] *= 0.78f + 0.22f * sinf((float)y * 0.45f + t * 5.0f + sway[x]);

    float s, bx, by;
    party_xform(&s, &bx, &by);
    int X0 = (int)floorf(((float)fx0 * s + bx) * S), Y0 = (int)floorf(((float)fy0 * s + by) * S);
    int X1 = (int)ceilf(((float)(fx0 + rw) * s + bx) * S), Y1 = (int)ceilf(((float)(fy0 + rh) * s + by) * S);
    if (X0 < cv.x0) X0 = cv.x0;
    if (Y0 < cv.y0) Y0 = cv.y0;
    if (X1 > cv.x1) X1 = cv.x1;
    if (Y1 > cv.y1) Y1 = cv.y1;
    if (X1 > X0 + AURA_ACROSS) X1 = X0 + AURA_ACROSS;
    static AuraRows q;
    q.X0 = X0; q.n = X1 - X0; q.Y0 = Y0; q.rw = rw; q.rh = rh; q.fy0 = fy0;
    q.s = s; q.by = by; q.a = strength * fade;
    q.glow_rgb = glow_rgb; q.rim_rgb = rim_rgb;
    for (int i = 0; i < q.n; i++) {
        float lx = (((float)(X0 + i) + 0.5f) / S - bx) / s - (float)fx0, x = lx - 0.5f;
        int c = (int)floorf(x);
        q.on[i] = (int16_t)floorf(lx);
        q.col[i] = (int16_t)(c < -2 ? -2 : c > rw ? rw : c);
        q.frac[i] = x - (float)c;
    }
    if (q.n > 0) par_rows(aura_rows, &q, Y1 - Y0);

    if (!with_motes) return;
    /* motes: born just outside the figure (above the dock) */
    mote_due += 12.0f * strength / 60.0f * (float)frame_passed;
    while (mote_due >= 1.0f && nmotes < MAX_MOTES) {
        mote_due -= 1.0f;
        for (int tries = 0; tries < 24; tries++) {
            int x = AURA_PAD - 2 + (int)(mrand() * 52.0f), y = (int)(mrand() * (float)rh * 0.7f);
            if (fy0 + y > (int)DOCK_Y - 8) continue;
            int i = y * rw + x;
            if (x < 0 || x >= rw || occ[i] || rim[i] < 0.15f) continue;
            Mote *q = &motes[nmotes++];
            q->x = (float)(fx0 + x) + mrand();
            q->y = (float)(fy0 + y) + mrand();
            q->vy = -(14.0f + 10.0f * mrand());
            q->life = q->max_life = 1.2f + 0.8f * mrand();
            q->size = 0.8f + 0.6f * mrand();
            q->phase = mrand() * 6.2831853f;
            break;
        }
    }
    if (mote_due > 1.0f) mote_due = 1.0f;
}

/* the motes drift up and fade, whoever they came from */
static void draw_motes(uint32_t rgb) {
    const float dt = (float)frame_passed / 60.0f;
    float s, bx, by;
    party_xform(&s, &bx, &by);
    for (int i = 0; i < nmotes;) {
        Mote *q = &motes[i];
        q->life -= dt;
        if (q->life <= 0.0f) { motes[i] = motes[--nmotes]; continue; }
        q->y += q->vy * dt;
        q->phase += dt * 3.1f;
        float age = 1.0f - q->life / q->max_life;             /* 0 -> 1 */
        float alpha = (age < 0.2f ? age / 0.2f : 1.0f) * (1.0f - age) * fade;
        float mx = (q->x + 1.4f * sinf(q->phase)) * s + bx, my = q->y * s + by;
        float R = q->size * S * 1.6f;
        int x0 = (int)(mx * S - R), x1 = (int)(mx * S + R) + 1, y0 = (int)(my * S - R), y1 = (int)(my * S + R) + 1;
        for (int Y = y0 < cv.y0 ? cv.y0 : y0; Y < y1 && Y < cv.y1; Y++)
            for (int X = x0 < cv.x0 ? cv.x0 : x0; X < x1 && X < cv.x1; X++) {
                float dx = ((float)X + 0.5f - mx * S) / R, dy = ((float)Y + 0.5f - my * S) / R, d2 = dx * dx + dy * dy;
                if (d2 >= 1.0f) continue;
                float f = (1.0f - d2) * (1.0f - d2);
                add_light(&cv.px[(size_t)Y * (size_t)cv.stride + (size_t)X], rgb, alpha * f * 0.9f);
            }
        i++;
    }
}

/* ------------------------------------------------------------------ the party bar */
typedef struct { float x0, x1; int id; float stand; } Card;   /* stand: where they stand, game x */
static Card cards[5];
static int ncards;

/* the cards in the order the party stands, left to right, as the game's
 * status bar has them (the party slots can be in another order) */
static void card_layout(int view_w) {
    int ids[5], xs[5], n = 0;
    for (int k = 0; k < 5; k++) {
        int id = fighter_char(k);
        if (id < 0) continue;
        /* by their place in the line, left to right: where they stand at the
         * menus (the game moves the one in front of the action now and then,
         * never there), or before the first menu where they are. (Fighter
         * +$13 is not the place: it is the character's ID + 1.) Someone
         * down since before the battle is never drawn or placed (+$C stays
         * 0): their card keeps the place the game's table gives them, the
         * gap in the line, instead of going to the far left. */
        int x = home_x[k] ? home_x[k] : (int)r16(FIGHTERS + (unsigned)k * 0x40 + 0x0C), j = n++;
        if (!x) x = LINE_X[k];
        while (j > 0 && xs[j - 1] > x) { ids[j] = ids[j - 1]; xs[j] = xs[j - 1]; j--; }
        ids[j] = id;
        xs[j] = x;
    }
    float left = -OX + 4.0f, right = (float)view_w - OX - 4.0f, gap = 3.0f;
    float cw = (right - left - gap * (float)(n - 1)) / (float)(n ? n : 1);
    if (cw > 118.0f) cw = 118.0f;
    float total = (float)n * cw + (float)(n - 1) * gap, x = (left + right) / 2.0f - total / 2.0f;
    for (int k = 0; k < n; k++) {
        cards[k].x0 = x + (float)k * (cw + gap);
        cards[k].x1 = cards[k].x0 + cw;
        cards[k].id = ids[k];
        cards[k].stand = (float)xs[k] - 128.0f + 8.0f;
    }
    ncards = n;
}

static void command_tag(int fighter, char *out, size_t n, uint32_t *color) {
    unsigned cmd = r8(COMMAND_DATA + (unsigned)fighter * 4), id = r8(COMMAND_DATA + (unsigned)fighter * 4 + 1);
    out[0] = 0;
    *color = COMMAND_COLOR[0];
    if (cmd < 1 || cmd > 5) return;
    *color = COMMAND_COLOR[cmd];
    const char *s = cmd == 2 ? ui_tech_name((int)id & 0x7F) : cmd == 3 ? ui_skill_name((int)id & 0x7F)
                  : cmd == 4 ? ui_item_name((int)id) : NULL;
    snprintf(out, n, "%s", s && *s ? s : COMMANDS[cmd - 1]);
}

static void draw_dock(float a) {
    float x0 = SX(-OX), x1 = (float)cv.x1, top = SY(DOCK_Y);
    int rows = (int)(9.0f * S);
    for (int i = 0; i < rows; i++) {                         /* the shadow: 0 to ~60% just above the dock */
        float t = (float)(i + 1) / (float)rows;
        ui_round_rect(&cv, x0, top - (float)(rows - i), x1, top - (float)(rows - i) + 1.0f, 0, 0x04060E,
                      AL(150.0f * t * t * a));
    }
    ui_round_rect_v(&cv, x0, top, x1, (float)cv.y1, 0, 0x101A4E, 0x070B26, AL(250 * a));
    ui_round_rect(&cv, x0, top, x1, top + fmaxf(1.0f, 0.6f * S), 0, 0x8A93B8, AL(190 * a));
}

/* a portrait's side in `room` game pixels: a whole multiple of its 48 pixels
 * on the screen where one fits; 0 if too small to tell who it is */
static float portrait_side(float room) {
    float out = room * S;
    if (room < 18.0f) return 0.0f;
    return out >= 48.0f ? floorf(out / 48.0f) * 48.0f / S : room;
}

/* The colour behind a portrait, and how many of its pixels the frame drawn round it takes: found in the picture (a
 * mod may have its own). The colour: of those lying flat (3 x 3 alike) beside its edges, the commonest that is one. */
typedef struct { const uint8_t *src; unsigned gen; uint32_t rgb; int frame, found; } Backing;
static uint32_t px_rgb(const UiImage *im, int x, int y) {
    const uint8_t *p = &im->rgba[((size_t)y * (size_t)im->w + (size_t)x) * 4];
    return p[3] < 128 ? 0xFF000000u : (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}
static const Backing *backing(const UiImage *im, int id, int fine) {
    static Backing kept[2][11];
    Backing *k = &kept[fine][id];
    if (k->src == im->rgba && k->gen == spritemod_generation()) return k;
    int w = im->w, f = 0;
    for (; f < w / 8; f++) {                                  /* a ring with each side all of one colour is frame */
        int m = w / 2, e = w - 1 - f, same = 1;
        for (int i = f + 1; i < e && same; i++)
            same = px_rgb(im, i, f) == px_rgb(im, m, f) && px_rgb(im, i, e) == px_rgb(im, m, e)
                && px_rgb(im, f, i) == px_rgb(im, f, m) && px_rgb(im, e, i) == px_rgb(im, e, m);
        if (!same) break;
    }
    static struct { uint32_t c; int n; } seen[64];
    int ns = 0, best = -1, side = w / 4, step = w > 80 ? w / 80 : 1;
    for (int y = f + step; y < w * 3 / 4; y += step)
        for (int x = f + step; x < w - f - step; x += step) {
            if (x >= f + side && x < w - f - side && y >= f + side) continue;
            uint32_t c = px_rgb(im, x, y);
            int r = (int)(c >> 16 & 255), g = (int)(c >> 8 & 255), b = (int)(c & 255), flat = c <= 0xFFFFFFu;
            int hi = r > g ? r : g, lo = r < g ? r : g;
            if (b > hi) hi = b;
            if (b < lo) lo = b;
            if (hi - lo < 40) continue;                         /* (black, white, a grey: not a backing) */
            for (int j = -step; j <= step && flat; j += step)
                for (int i = -step; i <= step; i += step) if (px_rgb(im, x + i, y + j) != c) { flat = 0; break; }
            if (!flat) continue;
            int i = 0;
            while (i < ns && seen[i].c != c) i++;
            if (i == ns) { if (ns == 64) continue; seen[ns].c = c; seen[ns++].n = 0; }
            if (++seen[i].n, best < 0 || seen[i].n > seen[best].n) best = i;
        }
    k->src = im->rgba;
    k->gen = spritemod_generation();
    k->frame = f;
    k->found = best >= 0;
    k->rgb = best >= 0 ? seen[best].c : 0x223C9A;
    return k;
}

/* A portrait melted into its window, kept as it came out (solid, on one colour) for as long as it stands where it does:
 * five large ones drawn afresh every frame cost the Odin close to a millisecond. */
typedef struct { const uint8_t *src; unsigned gen; float x, y, side, scale; uint32_t card; int dead, look, x0, y0, x1, y1; } FaceKey;
static struct { FaceKey k; uint32_t *px; int room, full; unsigned used; } faces_kept[12];
static unsigned faces_clock;
static int face_kept(const FaceKey *k) {                      /* drawn from what was kept: 1 */
    for (int i = 0; i < 12; i++) {
        const FaceKey *o = &faces_kept[i].k;
        if (!faces_kept[i].full || o->src != k->src || o->gen != k->gen || o->x != k->x || o->y != k->y || o->side != k->side
            || o->scale != k->scale || o->card != k->card || o->dead != k->dead || o->look != k->look || o->x0 != k->x0
            || o->y0 != k->y0 || o->x1 != k->x1 || o->y1 != k->y1) continue;
        size_t w = (size_t)(k->x1 - k->x0);
        for (int y = k->y0; y < k->y1; y++)
            memcpy(&cv.px[(size_t)y * (size_t)cv.stride + (size_t)k->x0], &faces_kept[i].px[(size_t)(y - k->y0) * w], w * sizeof(uint32_t));
        faces_kept[i].used = ++faces_clock;
        return 1;
    }
    return 0;
}
static void face_keep(const FaceKey *k) {
    int at = 0, n = (k->x1 - k->x0) * (k->y1 - k->y0);
    for (int i = 1; i < 12; i++) if (faces_kept[i].used < faces_kept[at].used) at = i;
    faces_kept[at].full = 0;
    if (n > faces_kept[at].room) {
        uint32_t *p = realloc(faces_kept[at].px, (size_t)n * sizeof *p);
        if (!p) return;
        faces_kept[at].px = p; faces_kept[at].room = n;
    }
    size_t w = (size_t)(k->x1 - k->x0);
    for (int y = k->y0; y < k->y1; y++)
        memcpy(&faces_kept[at].px[(size_t)(y - k->y0) * w], &cv.px[(size_t)y * (size_t)cv.stride + (size_t)k->x0], w * sizeof(uint32_t));
    faces_kept[at].k = *k;
    faces_kept[at].full = 1;
    faces_kept[at].used = ++faces_clock;
}

static uint32_t shade(uint32_t c, float k) {
    return (uint32_t)((float)(c >> 16 & 255) * k) << 16 | (uint32_t)((float)(c >> 8 & 255) * k) << 8 | (uint32_t)((float)(c & 255) * k);
}

/* a window in one colour, in the same frame as the others */
static void win_in(float x0, float y0, float x1, float y1, uint32_t rgb, float a) {
    float X0 = SX(x0), Y0 = SY(y0), X1 = SX(x1), Y1 = SY(y1);
    ui_round_rect(&cv, X0, Y0, X1, Y1, 3.0f * S, 0x070B26, AL(255 * a));
    ui_round_rect(&cv, X0 + S, Y0 + S, X1 - S, Y1 - S, 2.2f * S, 0xDDE1EE, AL(255 * a));
    ui_round_rect(&cv, X0 + 2.0f * S, Y0 + 2.0f * S, X1 - 2.0f * S, Y1 - 2.0f * S, 1.4f * S, shade(rgb, 0.62f), AL(255 * a));
    ui_round_rect(&cv, X0 + 2.5f * S, Y0 + 2.5f * S, X1 - 2.5f * S, Y1 - 2.5f * S, 1.2f * S, rgb, AL(255 * a));
}

/* the window's colour over a picture's edges: whole on its frame, gone `deep` output pixels further in */
typedef struct { float x0, y0, x1, y1, deep; uint32_t rgb; int a; } Melt;
static void melt_rows(void *ctx, int from, int to) {
    const Melt *q = ctx;
    for (int i = from; i < to; i++) {
        int Y = (int)q->y0 + i;
        if (Y < cv.y0 || Y >= cv.y1) continue;
        float v = fminf((float)Y + 0.5f - q->y0, (q->y1 - (float)Y - 0.5f) * 1.6f) / (q->deep * 0.7f);
        v = v <= 0.0f ? 0.0f : v >= 1.0f ? 1.0f : v * v * (3.0f - 2.0f * v);
        for (int X = (int)q->x0 - 6; X < (int)(q->x1 + 1.0f); X++) {
            if (X < cv.x0 || X >= cv.x1) continue;
            float u = fminf(((float)X + 0.5f - q->x0) / 0.7f, q->x1 - (float)X - 0.5f) / q->deep;
            if (v >= 1.0f && u >= 1.0f) { X = (int)(q->x1 - q->deep); u = 1.0f; if (X >= cv.x1) break; continue; }
            u = u <= 0.0f ? 0.0f : u >= 1.0f ? 1.0f : u * u * (3.0f - 2.0f * u);
            ui_blend(&cv.px[(size_t)Y * (size_t)cv.stride + (size_t)X], q->rgb, (int)((float)q->a * (1.0f - u * v)));
        }
    }
}

/* HP or TP in a member's window: the label where there is room, the figures
 * from the right, a thin gauge under them */
static void card_gauge(float xl, float xr, float base, const char *label, const char *nums, float frac,
                       uint32_t numc, uint32_t barc, float a) {
    if (metered) {
        int was = edged;
        edged = 1;                                            /* (the figures in the meter, on whatever it has got to) */
        float t = SY(base - 6.2f), b = SY(base + 2.6f), l = SX(xl), r = SX(xr), e = fmaxf(1.0f, 0.5f * S), R = 2.2f * S;
        int keep = cv.x1, to = (int)(l + (r - l) * (frac < 0.0f ? 0.0f : frac > 1.0f ? 1.0f : frac) + 0.5f);
        ui_round_rect(&cv, l - e, t - e, r + e, b + e, R + e, edge_rgb, AL(255 * a));
        ui_round_rect(&cv, l, t, r, b, R, 0x10131C, AL(255 * a));
        if (frac > 0.0f && to < (int)l + 1) to = (int)l + 1;   /* (never empty while there is some) */
        if (to < cv.x1) cv.x1 = to;
        if (cv.x1 > cv.x0) ui_round_rect_v(&cv, l, t, r, b, R, barc, shade(barc, 0.72f), AL(255 * a));
        cv.x1 = keep;
        if (label) {
            text(xl + 2.4f, base + 0.9f, label, 0xEEF1FA, a);
            text_right(xr - 2.4f, base + 0.9f, nums, numc, a);
        } else text((xl + xr - width(nums)) / 2.0f, base + 0.9f, nums, numc, a);
        edged = was;
        return;
    }
    if (label) text(xl, base, label, SOFT, a);
    text_right(xr, base, nums, numc, a);
    ui_bar(&cv, SX(xl), SY(base + 1.7f), SX(xr), 1.8f * S, frac, barc, AL(255 * a));
}

/* The party's windows: each member's portrait, name, what they will do (or
 * how they are), HP and TP. Tall while the battle plays out; short, under
 * the bar, while something is chosen. */
static void draw_hud(int acting, int target_id, int show_commands, int frame, float a) {
    draw_dock(a);
    float y0 = CARD_Y0 + (CARD_Y0_BAR - CARD_Y0) * strip_in, y1 = CARD_Y1;
    /* while a member chooses (their window in gold), the others' windows go
     * faint: eased, a veil of the dock's dark over each (an ally being picked
     * stays clear) */
    static float faint[11];
    int focus = 0;
    if (acting >= 0)
        for (int k = 0; k < ncards; k++)
            if (cards[k].id == acting && !(r8(CHAR_STATS + (unsigned)acting * 0x80 + 0x16) & 0x44)) focus = 1;
    for (int k = 0; k < ncards; k++) {
        int id = cards[k].id;
        if (id < 0 || id >= 11) continue;
        float want = focus && id != acting && id != target_id ? 1.0f : 0.0f;
        faint[id] += (want - faint[id]) * 0.25f;
        if (fabsf(want - faint[id]) < 0.01f) faint[id] = want;
    }
    for (int k = 0; k < ncards; k++) {
        int id = cards[k].id;
        unsigned base = CHAR_STATS + (unsigned)id * 0x80;
        unsigned hp = r16(base + 0x0E), mhp = r16(base + 0x10), tp = r16(base + 0x12), mtp = r16(base + 0x14);
        unsigned status = r8(base + 0x16);
        int dead = (status & 0x44) != 0, me = id == acting && !dead, aimed = id == target_id;
        float x0 = cards[k].x0, x1 = cards[k].x1, cw = x1 - x0;
        /* the one choosing in gold, an ally being picked in cyan: as their auras */
        if (me || aimed) {
            float pulse = aimed ? 0.8f + 0.2f * sinf((float)frame * 0.25f) : 1.0f;
            ui_round_frame(&cv, SX(x0) - 1.3f * S, SY(y0) - 1.3f * S, SX(x1) + 1.3f * S, SY(y1) + 1.3f * S,
                           4.2f * S, 1.5f * S, aimed ? 0x7FE0FF : 0xF2C84B, AL(235 * pulse * a));
        }
        const Backing *bk = NULL;
        const UiImage *own = own_cards && ui_portrait(id) ? ui_profile(id) : NULL;   /* (the larger one shows more of it) */
        int big = own != NULL;
        uint32_t card = 0;
        if (own_cards && !own) own = ui_portrait(id);
        if (own && !(bk = backing(own, id, big))->found) bk = NULL;
        if (bk) {
            card = bk->rgb;
            if (dead) {                                       /* (as ui_image has a picture of one who is down) */
                float l = ((float)(card >> 16 & 255) * 0.3f + (float)(card >> 8 & 255) * 0.59f + (float)(card & 255) * 0.11f) * 0.55f;
                card = (uint32_t)l << 16 | (uint32_t)l << 8 | (uint32_t)l;
            }
            win_in(x0, y0, x1, y1, card, a);
            edge_rgb = shade(card, 0.16f);
        } else {
            win(x0, y0, x1, y1, a);
            edge_rgb = 0x070B26;
        }
        edged = bk != NULL;
        metered = 1;

        char hps[24], tps[24];
        snprintf(hps, sizeof hps, "%u/%u", hp, mhp);
        snprintf(tps, sizeof tps, "%u/%u", tp, mtp);
        float numw = width(mhp > 999 ? "9999/9999" : "999/999");
        /* the portrait: as large as the window's height and the figures' width leave */
        const UiImage *im = ui_portrait(id);
        float px = x0 + 4.0f, py = y0 + 4.0f, ps = 0.0f, widest = 0.0f;   /* (py: centred, below) */
        if (im) {
            float room_w = cw - 8.0f - 3.0f - numw;
            float tall = portrait_side(fminf(CARD_Y1 - CARD_Y0 - 8.0f, room_w));
            float brief = portrait_side(fminf(CARD_Y1 - CARD_Y0_BAR - 8.0f, room_w));
            for (int i = 0; i < 2 && !bk; i++) {              /* room round the figures in the meter, if that leaves them a picture */
                float *p = i ? &brief : &tall, less = *p > room_w - 3.0f ? portrait_side(room_w - 3.0f) : 0.0f;
                if (less > 0.0f) *p = less < 0.7f * *p ? room_w - 3.0f : less;   /* (half the picture for want of a pixel: no) */
            }
            if (bk) {                                         /* its frame left out, it fills the window's height */
                float k = 1.0f - 2.0f * (float)bk->frame / (float)own->w;
                room_w = (cw - 2.5f - 5.0f - numw - 6.0f) / k;
                tall = fminf((CARD_Y1 - CARD_Y0 - 5.0f) / k, room_w);
                brief = fminf((CARD_Y1 - CARD_Y0_BAR - 5.0f) / k, room_w);
                if (tall < 18.0f || brief < 18.0f) tall = brief = 0.0f;
            }
            ps = tall + (brief - tall) * strip_in;
            widest = tall;
            if (tall <= 0.0f || brief <= 0.0f) ps = widest = 0.0f;
            if (!bk) {                                        /* (one melted into its window is the larger picture always) */
                face_want = (strip_in > 0.5f ? brief : tall) * S >= UI_FACE_FINE;   /* (as large as it will come to rest) */
                if (face_mix < 0.0f) face_mix = (float)face_want;
            }
        }
        if (ps > 0.0f) {
            py = (y0 + y1 - ps) / 2.0f;
            if (bk) {
                float in = ps * (float)bk->frame / (float)own->w;
                px = x0 + 2.5f - in;
                py = y1 - 2.5f - ps + in;
            } else ui_round_rect(&cv, SX(px), SY(py), SX(px + ps), SY(py + ps), 1.2f * S, 0x0C1440, AL(255 * a));
            const UiImage *fine = ui_profile(id);
            float mix = !fine ? 0.0f : big && bk ? 1.0f : face_mix;
            int cy0 = cv.y0, cy1 = cv.y1, cx0 = cv.x0;
            if (bk) {                                         /* (its frame stays outside the window) */
                float in = ps * S * (float)bk->frame / (float)own->w;
                cv.x0 = (int)fmaxf((float)cx0, ceilf(SX(px) + in - 0.5f));
                cv.y0 = (int)fmaxf((float)cy0, ceilf(SY(py) + in - 0.5f));
                cv.y1 = (int)fminf((float)cy1, floorf(SY(py + ps) - in + 0.5f));
            }
            FaceKey fk = {own ? own->rgba : NULL, spritemod_generation(), SX(px), SY(py), ps, S, card, dead, ui_image_look(),
                          cv.x0, cv.y0, (int)(SX(px) + ps * S) + 3, cv.y1};
            if (fk.x1 > cv.x1) fk.x1 = cv.x1;
            int whole = bk && mix > 0.995f && AL(255 * a) == 255 && fk.x1 > fk.x0 && fk.y1 > fk.y0, kept = whole && face_kept(&fk);
            if (!kept && mix < 0.995f) ui_image(&cv, im, SX(px), SY(py), ps * S, dead, AL(255 * a));
            if (!kept && mix > 0.005f) ui_image(&cv, fine, SX(px), SY(py), ps * S, dead, AL(255 * a * (mix > 0.995f ? 1.0f : mix)));
            if (bk) {
                float in = ps * S * ((float)bk->frame + 0.5f) / (float)own->w, W = floorf(ps * S);
                float X0 = floorf(SX(px)), Y0 = floorf(SY(py));
                Melt q = {X0 + in, Y0 + in, X0 + W - in, Y0 + W - in, W * 0.17f, card, AL(255 * a)};
                if (!kept) {
                    ui_round_rect(&cv, q.x1 - 1.0f, Y0, X0 + W + 1.0f, Y0 + W, 0, card, q.a);     /* (nor on its right) */
                    melt_rows(&q, -6, (int)(W - 2.0f * in) + 8);         /* (and what is left of the frame round it) */
                    if (whole) face_keep(&fk);
                }
                cv.y0 = cy0; cv.y1 = cy1; cv.x0 = cx0;
            }
        }
        float tx = ps > 0.0f ? px + ps + (bk ? 1.5f : 3.5f) : x0 + 6.0f, tr = x1 - 6.0f;
        float name_base = y0 + 10.6f;
        const char *name = UI_CHAR_NAMES[id];
        text_snug(tx, name_base, tr, name, !dead ? WHITE : edged ? 0xC4C8D4 : FAINT, a);

        /* how they are, or what they will do: on a row of its own while the
         * window is tall; beside the name, if it fits, while it is short */
        char tag[32] = "";
        const char *brief_tag = NULL;
        uint32_t tc = ILL;
        if (dead) snprintf(tag, sizeof tag, "Down");
        else if (status & 0x01) { snprintf(tag, sizeof tag, "Poisoned"); brief_tag = "Psn"; }
        else if (status & 0x02) { snprintf(tag, sizeof tag, "Paralyzed"); brief_tag = "Par"; }
        else if (status & 0x28) { snprintf(tag, sizeof tag, "Asleep"); brief_tag = "Slp"; }
        if (!tag[0] && show_commands) {
            uint32_t unused;
            for (int f = 0; f < 5; f++)
                if (fighter_char(f) == id) command_tag(f, tag, sizeof tag, &unused);
            tc = edged ? 0xEEF1FA : SOFT;
        }
        if (tag[0]) {
            float room = tr - (tx + width(name) + 4.0f);
            if (strip_in < 0.5f) text_rows(tx, y0 + 21.6f, tr, tag, tc, a);   /* ("Crosscut" beside five in the party) */
            else if (width(tag) <= room) text_right(tr, name_base, tag, tc, a);
            else if (brief_tag && width(brief_tag) <= room) text_right(tr, name_base, brief_tag, tc, a);
        }

        /* HP and TP, from the window's foot, beside the portrait */
        float hb = y1 - 18.0f, tb = y1 - 7.4f;
        float frac = mhp ? (float)hp / (float)mhp : 0.0f;
        uint32_t hc = frac > 0.5f ? 0x6FD080 : frac > 0.25f ? 0xF2C84B : 0xF0524F;
        /* the labels, if there is room for them beside the portrait at its largest */
        float least = tr - (widest > 0.0f ? px + widest + 3.5f : x0 + 6.0f);
        int labels = least >= fmaxf(width(hps), mtp ? width(tps) : 0.0f) + 20.0f;
        uint32_t tpc = 0x3C78DC;                              /* (deep colours: white figures stand on them) */
        hc = frac > 0.5f ? 0x35A84C : frac > 0.25f ? 0xD79A1E : 0xE0403C;
        tr += 1.0f; hb += 0.6f; tb += 0.6f;
        card_gauge(tx, tr, hb, labels ? "HP" : NULL, hps, frac, frac > 0.25f ? WHITE : ILL, hc, a);
        if (mtp) card_gauge(tx, tr, tb, labels ? "TP" : NULL, tps, (float)tp / (float)mtp, WHITE, tpc, a);
        if (id >= 0 && id < 11 && faint[id] > 0.0f)
            ui_round_rect(&cv, SX(x0) - 0.5f * S, SY(y0) - 0.5f * S, SX(x1) + 0.5f * S, SY(y1) + 0.5f * S, 3.0f * S,
                          0x070B26, AL(150 * faint[id] * a));
    }
    edged = metered = 0;
}

/* ------------------------------------------------------------------ the mouse */
/* What a click can pick, where it was drawn this frame (frame pixels): a main
 * option, a command, a list entry or a page arrow, a target. A click is
 * played as the pad: the game's own cursor is walked to it a press at a time
 * (each press let go before the next: the menus act on new presses), then C. */
typedef struct { float x0, y0, x1, y1; int menu, index, confirm; } Hit;
/* a click (or a step through grouped items) played as the pad: see battleui_pad */
static struct {
    int on, menu, fighter, target;
    int hold, rest, presses, waited, ticks;
    uint8_t press, then;             /* then: the button pressed when it is there -- OK of an entry clicked, or what
                                      * the player pressed meanwhile; 0: none */
} drive;
/* The cursor the menus show: the game's own -- or, while the port is walking it somewhere for the mouse, where
 * it is going. (The walk is a press at a time, and to another column of a list by way of that column's top: shown
 * as it went, the highlight ran through rows the mouse was never on.) */
static int shown_cur(int menu, int fighter, int cur) {
    return drive.on && drive.menu == menu && (fighter < 0 || drive.fighter == fighter) ? drive.target : cur;
}
#define MAX_HITS 64
static Hit hits[MAX_HITS];
static int nhits;

static void hit_add(float x0, float y0, float x1, float y1, int menu, int index, int confirm) {
    if (nhits < MAX_HITS) {
        Hit *h = &hits[nhits++];
        h->x0 = x0 + OX; h->y0 = y0; h->x1 = x1 + OX; h->y1 = y1;
        h->menu = menu; h->index = index; h->confirm = confirm;
    }
}

/* ------------------------------------------------------------------ menus */
static float menu_alpha;          /* the open menu's (1: windows do not fade in) */
static float actor_sx = 160.0f;   /* where the character choosing stands on screen, game x */
static const char *list_line;     /* what the entry under the cursor of the list drawn this frame does */

/* The bar the dock opens under the party: what is being chosen, across, and
 * a line on the choice under the cursor -- the battle's three choices (the
 * game's own window is steered Up / Down: Left / Right here, see
 * battleui_pad); the member's five commands; with a list or a target open,
 * the command `chosen` and `line`: what the list's entry does, the target. */
static void draw_bar(int menu, int fighter, const char *chosen, const char *line, float alpha) {
    static const char *const MAIN[3] = {"Command", "Macro", "Run"};
    static const char *const MAIN_HELP[3] = {
        "Choose what each member does.", "Play back a plan you have saved.", "Try to get away.",
    };
    float lo = -OX + 4.0f, hi = (float)cv.x1 / S - OX - 4.0f, base = BAR_Y0 + 11.6f;
    /* it opens downward as the members' windows make room: cut off at its foot until then */
    float foot = BAR_Y0 + (BAR_Y1 - BAR_Y0) * strip_in;
    if (foot - BAR_Y0 < 6.0f) return;
    win(lo, BAR_Y0, hi, foot, alpha);
    int clip = cv.y1, lim = (int)SY(foot - 2.5f);
    if (lim < cv.y1) cv.y1 = lim;
    if (menu == M_NONE) { cv.y1 = clip; return; }            /* closing: empty */
    float x = lo + 4.0f;
    uint32_t lc = WHITE;
    if (chosen) {
        float w = width(chosen) + 10.0f;
        bar(x, x + w, base, BAR_OFF, alpha);
        text(x + 5.0f, base, chosen, WHITE, alpha);
        x += w;
    } else {
        int main_menu = menu == M_MAIN, n = main_menu ? 3 : 5;
        const char *const *names = main_menu ? MAIN : COMMANDS;
        int cur = main_menu ? (int)r16(MAIN_OPTION) % 3 : (int)r16(COMD_INDEX + (unsigned)fighter * 2) % 5;
        cur = main_menu ? shown_cur(M_MAIN, -1, cur) : shown_cur(M_COMMAND, fighter, cur);
        for (int i = 0; i < n; i++) {
            float w = width(names[i]) + 10.0f;
            hit_add(x, BAR_Y0, x + w, BAR_Y1, main_menu ? M_MAIN : M_COMMAND, i, 1);
            if (i == cur) bar(x, x + w, base, BAR, alpha);
            text(x + 5.0f, base, names[i], i == cur ? NAVY : WHITE, alpha);
            x += w;
        }
        if (!line) line = main_menu ? MAIN_HELP[cur] : COMMAND_HELP[cur];
        lc = SOFT;
    }
    if (line && *line) text_fit(x + 7.0f, base, hi - 7.0f - (x + 7.0f), line, lc, alpha);
    cv.y1 = clip;
}

/* where the party stands (game x, y), from the members in the picture this
 * frame, with a margin for the depth camera's drift: menus are placed by it
 * and stay put while the camera moves; 0 if none */
static float party_l, party_r, party_top;
static int party_span(void) {
    int any = 0;
    party_l = 1e9f; party_r = -1e9f; party_top = 1e9f;
    for (int k = 0; k < 5; k++) {
        const Member *m = &members[k];
        if (!m->valid || !(shown >> k & 1)) continue;
        for (int r = 0; r < PARTY_ROWS; r++)
            for (int c = 0; c < 6; c++) {
                if (!m->cell[r][c]) continue;
                party_l = fminf(party_l, (float)((m->col0 + c) * 8) - 3.0f);
                party_r = fmaxf(party_r, (float)((m->col0 + c) * 8 + 8) + 3.0f);
                party_top = fminf(party_top, (float)((PARTY_ROW0 + r) * 8) - 3.0f);
                any = 1;
            }
    }
    return any;
}

typedef struct { char name[64]; char cost[12]; int usable; const char *desc; } Entry;

/* a list in pages of four: the pages side by side, as many as fit. What the
 * entry under the cursor does goes to the bar (list_line). */
static const int *list_slot;     /* (grouped items) the game's slot each row shown stands for; NULL: the same */
#define SLOT(i) (list_slot ? list_slot[i] : (i))
static void draw_list(int menu, const char *title, const char *info, const Entry *e, int count, int cur, float alpha) {
    int pages = (count + 3) / 4;
    if (pages < 1) pages = 1;
    int cols = pages > 3 ? 3 : pages;
    int page = cur / 4, first = page - cols / 2;
    if (first > pages - cols) first = pages - cols;
    if (first < 0) first = 0;
    /* a column as wide as the longest entry needs, the window at least as wide as its heading */
    float colw = 52.0f, row = 11.4f;
    for (int i = 0; i < count; i++) {
        if (!e[i].name[0]) continue;
        float w = width(e[i].name) + (e[i].cost[0] ? width(e[i].cost) + 7.0f : 0.0f) + 11.0f;
        if (w > colw) colw = w;
    }
    if (colw > 86.0f) colw = 86.0f;
    int turns = pages > cols;                                 /* more pages than shown: arrows in the heading */
    float need = 16.0f + width(title) + (info && *info ? 8.0f + width(info) : 0.0f) + (turns ? 20.0f : 0.0f);
    if ((float)cols * colw + 8.0f < need) colw = (need - 8.0f) / (float)cols;
    float w = 8.0f + (float)cols * colw, h = 66.0f;
    float lo = -OX + 4.0f, hi = (float)(cv.x1 / S) - OX - 4.0f;
    /* beside the party where there is room, on the side of the member
     * choosing, so it covers no one; else above everyone's heads */
    float x0, y1;
    int have = party_span();
    float lx0 = party_l - 2.0f - w, rx0 = party_r + 2.0f, mid = (party_l + party_r) / 2.0f;
    /* the member in the middle: the side with more room */
    int near_left = actor_sx < mid - 4.0f || (actor_sx <= mid + 4.0f && lx0 - lo >= hi - (rx0 + w));
    int fit_l = have && lx0 >= lo, fit_r = have && rx0 + w <= hi;
    if (fit_l && (near_left || !fit_r)) { x0 = lx0; y1 = DOCK_Y - 3.0f; }
    else if (fit_r) { x0 = rx0; y1 = DOCK_Y - 3.0f; }
    else {
        x0 = actor_sx - w / 2.0f;
        y1 = (have ? party_top : 117.0f) - 1.0f;
        if (x0 < lo) x0 = lo;
        if (x0 + w > hi) x0 = hi - w;
    }
    float y0 = y1 - h, x1 = x0 + w, head = y0 + 12.4f, ix = x1 - 8.0f;
    win(x0, y0, x1, y1, alpha);
    text(x0 + 8.0f, head, title, SOFT, alpha);
    if (turns) {
        int before = first > 0, after = first + cols < pages;
        ui_triangle(&cv, SX(x1 - 17.0f), SY(head - 2.8f), 5.0f * S, 3, before ? WHITE : FAINT, AL(255 * alpha));
        ui_triangle(&cv, SX(x1 - 8.5f), SY(head - 2.8f), 5.0f * S, 2, after ? WHITE : FAINT, AL(255 * alpha));
        if (before) hit_add(x1 - 22.0f, y0 + 2.0f, x1 - 12.75f, y0 + 17.0f, menu, SLOT((first - 1) * 4), 0);
        if (after) hit_add(x1 - 12.75f, y0 + 2.0f, x1 - 2.0f, y0 + 17.0f, menu, SLOT((first + cols) * 4), 0);
        ix = x1 - 24.0f;
    }
    if (info && *info) text_right(ix, head, info, SOFT, alpha);
    for (int c = 0; c < cols; c++)
        for (int r = 0; r < 4; r++) {
            int i = (first + c) * 4 + r;
            float ex = x0 + 4.0f + (float)c * colw, base = y0 + 25.0f + (float)r * row;
            int on = i == cur;
            if (on) bar(ex, ex + colw, base, BAR, alpha);
            if (i >= count || !e[i].name[0]) continue;
            hit_add(ex, base - 8.6f, ex + colw, base + 2.8f, menu, SLOT(i), 1);
            text(ex + 5.0f, base, e[i].name, on ? NAVY : e[i].usable ? WHITE : FAINT, alpha);
            if (e[i].cost[0]) text_right(ex + colw - 5.0f, base, e[i].cost, on ? NAVY : e[i].usable ? SOFT : FAINT, alpha);
        }
    list_line = cur >= 0 && cur < count && e[cur].name[0] ? e[cur].desc : NULL;
}

static Entry entries[ITEM_SLOTS];

static void draw_techs(int fighter, int id, float alpha) {
    int n = 0;
    for (int i = 0; i < 16; i++) {
        unsigned b = r8(TECH_LIST + (unsigned)i), t = b & 0x7F;
        Entry *e = &entries[i];
        memset(e, 0, sizeof *e);
        if (!t || t > 40) continue;
        snprintf(e->name, sizeof e->name, "%s", ui_tech_name((int)t));
        snprintf(e->cost, sizeof e->cost, "%u", ui_rom8(TECH_DATA + (t - 1) * 8 + 1));
        e->usable = !(b & 0x80);
        e->desc = battledesc_tech((int)t);
        n = i + 1;
    }
    char info[32] = "";
    if (id >= 0) {
        unsigned base = CHAR_STATS + (unsigned)id * 0x80;
        snprintf(info, sizeof info, TRF("TP %u/%u"), r16(base + 0x12), r16(base + 0x14));
    }
    draw_list(M_TECH, "Techniques", info, entries, n, shown_cur(M_TECH, fighter, (int)r16(TECH_INDEX + (unsigned)fighter * 2) & 15), alpha);
}

static void draw_skills(int fighter, float alpha) {
    int n = 0;
    for (int i = 0; i < 8; i++) {
        unsigned b = r8(SKILL_LIST + (unsigned)i * 2), uses = r8(SKILL_LIST + (unsigned)i * 2 + 1), s = b & 0x7F;
        Entry *e = &entries[i];
        memset(e, 0, sizeof *e);
        if (!s || s > 54) continue;
        snprintf(e->name, sizeof e->name, "%s", ui_skill_name((int)s));
        snprintf(e->cost, sizeof e->cost, "\xC3\x97%u", uses);           /* x3 */
        e->usable = !(b & 0x80);
        e->desc = battledesc_skill((int)s);
        n = i + 1;
    }
    draw_list(M_SKILL, "Skills", "uses left", entries, n, shown_cur(M_SKILL, fighter, (int)r16(SKILL_INDEX + (unsigned)fighter * 2) & 7), alpha);
}

/* the row an arrow leads to in rows laid out in columns of `per`, each column a page as the game's own
 * lists have it: Up / Down wrap inside the column, Right / Left go to the next / previous column's top (and
 * do nothing past the ends) */
static int page_step(int row, int n, int per, uint8_t key) {
    if (n < 1) return 0;
    if (row < 0) row = 0;
    if (row >= n) row = n - 1;
    int top = row / per * per, len = n - top < per ? n - top : per;
    if (key & PAD_DOWN) return top + (row - top + 1) % len;
    if (key & PAD_UP) return top + (row - top - 1 + len) % len;
    if (key & PAD_RIGHT) return top + per < n ? top + per : row;
    if (key & PAD_LEFT) return top > 0 ? top - per : row;
    return row;
}

/* ---- the items grouped (GitHub issue 9): what the fighter wears a row each, the pack a row a kind */
static int group_items = 1;
void battleui_set_group_items(int on) { group_items = on != 0; }
typedef struct { int n, fighter, valid, slot[ITEM_SLOTS], count[ITEM_SLOTS]; } Groups;
static Groups groups;             /* the list as last drawn: the pad steps over its rows */
static int group_row(int slot) {  /* the row a slot of the game's list is shown in */
    unsigned it = slot >= 0 && slot < ITEM_SLOTS ? r8(ITEM_LIST + (unsigned)slot) : 0;
    for (int g = 0; g < groups.n; g++)
        if (groups.slot[g] == slot || (groups.count[g] > 1 && r8(ITEM_LIST + (unsigned)groups.slot[g]) == it && slot > groups.slot[g]))
            return g;
    return 0;
}

static void draw_items(int fighter, int id, float alpha) {
    int n = 0, equipped = 0;
    if (id >= 0)                                     /* the list starts with what they wear (stats +$4C) */
        for (int k = 0; k < 4; k++) equipped += r8(CHAR_STATS + (unsigned)id * 0x80 + 0x4C + (unsigned)k) != 0;
    for (int i = 0; i < ITEM_SLOTS; i++) {
        unsigned it = r8(ITEM_LIST + (unsigned)i);
        Entry *e = &entries[i];
        memset(e, 0, sizeof *e);
        if (!it) continue;
        snprintf(e->name, sizeof e->name, "%s", ui_item_name((int)it));
        e->usable = 1;
        e->desc = battledesc_item((int)it);
        if (!e->desc && i < equipped) e->desc = "Equipped.";
        n = i + 1;
    }
    int cur = shown_cur(M_ITEM, fighter, (int)r16(ITEM_INDEX + (unsigned)fighter * 2));
    groups.valid = 0;
    if (group_items) {
        /* the rows: each worn item on its own, then one a kind of the pack's (in the order it first holds them) */
        static Entry rows[ITEM_SLOTS];
        groups.n = 0;
        for (int i = 0; i < n; i++) {
            unsigned it = r8(ITEM_LIST + (unsigned)i);
            if (!it) continue;
            int g = groups.n;
            if (i >= equipped)
                for (int k = 0; k < groups.n; k++)
                    if (groups.slot[k] >= equipped && r8(ITEM_LIST + (unsigned)groups.slot[k]) == it) { g = k; break; }
            if (g == groups.n) { rows[g] = entries[i]; groups.slot[g] = i; groups.count[g] = 0; groups.n++; }
            groups.count[g]++;
        }
        for (int g = 0; g < groups.n; g++)
            if (groups.count[g] > 1) snprintf(rows[g].cost, sizeof rows[g].cost, "\xC3\x97%d", groups.count[g]);   /* x3 */
        groups.fighter = fighter;
        groups.valid = 1;
        int row = group_row(cur);                     /* (cur: where a walk is going, shown_cur) */
        char info[24];
        snprintf(info, sizeof info, TRF("column %d/%d"), row / 4 + 1, (groups.n + 3) / 4 > 0 ? (groups.n + 3) / 4 : 1);
        list_slot = groups.slot;
        draw_list(M_ITEM, "Items", info, rows, groups.n, row, alpha);
        list_slot = NULL;
        return;
    }
    char info[24];
    snprintf(info, sizeof info, TRF("column %d/%d"), cur / 4 + 1, (n + 3) / 4 > 0 ? (n + 3) / 4 : 1);
    draw_list(M_ITEM, "Items", info, entries, n, cur, alpha);
}

/* a chevron over what the game's cursor pointed at (or at `at`, where the mouse has sent it: see the caller), its
 * name in a window above */
static void draw_target(const char *label, int party, int frame, float alpha, const Pointer *at) {
    for (int i = 0; i < npointers; i++) {
        const Pointer *p = &pointers[i];
        if (!p->down) continue;
        if (at) p = at;
        float gx = (float)p->x + 8.0f, gy = (float)p->y + 10.0f, sx, sy;
        depth_to_screen(party, gx + OX, gy, &sx, &sy);
        sx -= OX;
        float bob = 1.5f * sinf((float)frame * 0.2f);
        ui_triangle(&cv, SX(sx), SY(sy + bob), 9.4f * S, 0, 0x070B26, AL(235 * alpha));
        ui_triangle(&cv, SX(sx), SY(sy + bob - 0.7f), 7.0f * S, 0, BAR, AL(255 * alpha));
        if (label && *label) {
            float lw = width(label) + 15.0f, ly = sy - 23.5f + bob;
            if (ly < 2.0f) ly = 2.0f;
            win(sx - lw / 2.0f, ly, sx + lw / 2.0f, ly + 16.0f, alpha);
            text_mid(sx, ly + 10.9f, label, WHITE, alpha);
        }
        break;
    }
}

/* the Macro option's letters are up: under the turns of the one the cursor is on, its name, if it is a ready-made one
 * (macros.h). turns_box: where draw_window has just put those turns (its left, right and foot; none this frame: foot 0) */
static float turns_box[3];
static void draw_macro_name(void) {
    float x0 = turns_box[0], x1 = turns_box[1], y0 = turns_box[2] + 3.0f;
    int up = turns_box[2] > 0.0f;
    turns_box[2] = 0.0f;
    const char *name = up ? macros_label((int)(r16(MACRO_INDEX) & 7)) : NULL;
    if (!name) return;
    win(x0, y0, x1, y0 + 16.0f, 1.0f);
    text(x0 + 7.0f, y0 + 10.9f, name, WHITE, 1.0f);
}

/* At most 40 cells, each holding up to two three-byte BMP characters. */
enum { RUN_BYTES = 40 * 6 + 1 };
static int window_run(const Win *w, int r, int s, int e, char buf[RUN_BYTES]) {
    int n = 0, digits = 1;
    for (int k = s; k <= e; k++) {
        uint32_t cp = w->ch[r][k] ? w->ch[r][k] : ' ';
        if (!(cp >= '0' && cp <= '9') && cp != '/' && cp != ' ') digits = 0;
        n += utf8(cp, buf + n);
        if (w->ch2[r][k]) n += utf8(w->ch2[r][k], buf + n);
    }
    buf[n] = 0;
    return digits;
}

/* A Japanese tile can carry two characters. Keep the whole run visible. */
static float jp_run_cap(float measured, float room) {
    return measured > room ? CAP * room / measured : CAP;
}

/* any other window: its text, read back from the tiles, in the same frame.
 * The game puts its messages during the battle (a technique's name,
 * "Victory!") where the party stood, as they were gone by then: one that
 * would cover them goes to the top of the screen, under the enemy names if
 * those are up, clear of the action */
static void draw_window(const Win *w, int names, float alpha) {
    float x0 = (float)w->x * 8.0f + 1.5f, y0 = (float)w->y * 8.0f + 1.5f;
    float x1 = (float)(w->x + w->w) * 8.0f - 1.5f, y1 = (float)(w->y + w->h) * 8.0f - 1.5f;
    float dy = 0.0f;
    if (w->y >= 4 && party_span() && x1 > party_l && x0 < party_r && y1 > party_top) {
        float top = 5.5f;
        for (int i = 0; i < nwins; i++) {
            const Win *o = &wins[i];
            if (o->y < 4 && (float)(o->x + o->w) * 8.0f > x0 && (float)o->x * 8.0f < x1)
                top = fmaxf(top, (float)(o->y + o->h) * 8.0f + 1.5f);
        }
        dy = top - y0;
    }
    y0 += dy;
    y1 += dy;
    win(x0, y0, x1, y1, alpha);
    /* the Macro option's letters, A to H down a narrow window: each one the mouse can pick */
    int choosing_macro = (r16(BATTLE_ROUTINE_2) & 0x7FFF) == 0x30, letters = choosing_macro && w->w <= 7 && w->h >= 10;
    if (choosing_macro && !letters && w->y >= 4 && w->w >= 16) turns_box[0] = x0, turns_box[1] = x1, turns_box[2] = y1;
    for (int r = 0; r < w->h - 2; r++) {
        float base = (float)(w->y + 1 + r) * 8.0f + 6.9f + dy;
        if (r == w->cursor) bar(x0 + 3.5f, x1 - 3.5f, base, BAR, alpha);
        if (letters) {
            uint32_t only = 0;
            int count = 0;
            for (int k = 0; k < w->w - 2; k++) if (w->ch[r][k]) { only = w->ch[r][k]; count++; }
            if (count == 1 && only >= 'A' && only <= 'H')
                hit_add(x0, base - 11.0f, x1, base + 5.0f, M_MACRO, (int)(only - 'A'), 1);
        }
        /* runs of text split at gaps of two cells or more; a run of digits
         * is right-aligned to its last cell so columns of numbers line up */
        int c = 0, cols = w->w - 2, from = -1, n_row = 0, blank = 0;
        int jp = psiv_cart == CART_JAPAN;
        char row[160], row_tr[160];
        for (int k = 0; !jp && k < cols && n_row < (int)sizeof row - 5; k++) {       /* (the row as one message in a translation's words) */
            if (!w->ch[r][k]) { blank = n_row > 0; continue; }
            if (from < 0) from = k;
            if (blank) row[n_row++] = ' ';
            blank = 0;
            n_row += utf8(w->ch[r][k], row + n_row);
        }
        row[n_row] = 0;
        if (n_row && translate_whole(row, row_tr, sizeof row_tr)) {
            text((float)(w->x + 1 + from) * 8.0f + 0.5f, base, row_tr, r == w->cursor ? NAVY : w->dim[r][from] ? FAINT : WHITE, alpha);
            continue;
        }
        while (c < cols) {
            while (c < cols && !w->ch[r][c]) c++;
            if (c >= cols) break;
            int s = c, gap = 0, e = c;
            while (c < cols && gap < 2) {
                if (w->ch[r][c]) { gap = 0; e = c; } else gap++;
                c++;
            }
            char buf[RUN_BYTES], known[RUN_BYTES];
            int digits = window_run(w, r, s, e, buf);
            if (!jp && (names || !digits)) soften(buf);
            const char *whole = digits ? NULL : names_full(buf);               /* (a name the cartridge has cut short) */
            if (!jp && !digits && translate_phrase(buf, known, sizeof known)) memcpy(buf, known, sizeof buf);   /* (a message's words in a translation's) */
            else if (whole) snprintf(buf, sizeof buf, "%s", whole);
            int longer = whole || (!digits && names_in_line(buf, sizeof buf));  /* (... or an item's in a message: "LTHR-CLOTH found!") */
            int next = c;                                    /* (a longer one goes as far as the next words of its row) */
            while (next < cols && !w->ch[r][next]) next++;
            float till = next < cols ? (float)(w->x + 1 + next) * 8.0f - 3.0f : x1 - 4.0f;
            uint32_t col = r == w->cursor ? NAVY : w->dim[r][s] ? FAINT : WHITE;
            float gx = (float)(w->x + 1 + s) * 8.0f;
            if (digits) text_right((float)(w->x + 2 + e) * 8.0f - 1.0f, base, buf, col, alpha);
            else if (jp) {
                float room = (float)(c - s) * 8.0f - 0.5f;
                float cap = jp_run_cap(width(buf), room);
                ui_text(&cv, SX(gx + 0.5f), SY(base), cap * S, buf, col, AL(255 * alpha));
            } else if (longer) text_snug(gx + 0.5f, base, till, buf, col, alpha);
            else text(gx + 0.5f, base, buf, col, alpha);
        }
    }
}

/* the targets a click can pick, as the game counts them: each enemy present
 * (a band round where it stands, the depth camera's drift included), or each
 * member of the party (their card, or a band round where they stand) */
static void band_hits(const float *xs, int n, float y0, float y1, int menu) {
    for (int i = 0; i < n; i++) {
        float l = -OX, r = (float)cv.x1 / S - OX;
        for (int j = 0; j < n; j++) {
            if (j == i) continue;
            float mid = (xs[i] + xs[j]) / 2.0f;
            if (xs[j] < xs[i] && mid > l) l = mid;
            if (xs[j] > xs[i] && mid < r) r = mid;
        }
        hit_add(l, y0, r, y1, menu, i, 1);
    }
}

static void target_hits(int menu) {
    float xs[6], sx, sy;
    int n = 0;
    if (menu == M_TARGET_ENEMY) {
        for (int f; n < 6 && (f = nth_fighter(5, 10, n)) >= 0; n++) {
            float gx = (float)r16(FIGHTERS + (unsigned)f * 0x40 + 0x0C) - 128.0f + 8.0f;
            depth_to_screen(0, gx + OX, 60.0f, &sx, &sy);
            xs[n] = sx - OX;
        }
        band_hits(xs, n, 0.0f, DOCK_Y, M_TARGET_ENEMY);
    } else if (menu == M_TARGET_ALLY) {
        float y0 = CARD_Y0 + (CARD_Y0_BAR - CARD_Y0) * strip_in, y1 = CARD_Y1;
        for (int k = 0; k < ncards; k++) {
            hit_add(cards[k].x0, y0, cards[k].x1, y1, M_TARGET_ALLY, k, 1);
            depth_to_screen(1, cards[k].stand + OX, 120.0f, &sx, &sy);
            xs[n++] = sx - OX;
        }
        band_hits(xs, n, 32.0f, DOCK_Y, M_TARGET_ALLY);
    }
}

/* ------------------------------------------------------------------ a vehicle's battle */
/* In the Land Rover, the Ice Digger or the Hydrofoil there is no party: the
 * cockpit's dashboard fills the foot of the picture (depth.c keeps it still
 * and spans the view with it), its left monitor shows the vehicle's SP, and
 * the game has two small menus: ATTAC / OPTIN / RUN, and the vehicle's two
 * "optins" (special weapons, a few uses each; all hit every enemy). Here the
 * monitor's readout is redrawn sharp, and the menus lie across a bar at the
 * foot of the dashboard, which is up only while something is chosen: the
 * vehicle and its SP, the three choices or the two weapons, and a line on
 * the one under the cursor; with more than one enemy, Attack then asks
 * which (the game's usual target picker, under the cockpit's crosshair). */
#define VBAR_Y0   204.5f
#define VBAR_Y1   221.5f
static float veh_in;              /* 0..1, eased: the bar is up */

static const char *const VEHICLE_NAMES[4] = {"", "Land Rover", "Ice Digger", "Hydrofoil"};
/* the weapons, by their bit in the vehicle's stats +$62 (VehicleSkillData's order) */
static const char *const WEAPON_NAMES[8] = {"Cluster", "Graviton", "Thunder Grid", "X-Burst", "Napalm", "", "N-Sphere", ""};
static const char *const WEAPON_HELP[8] = {
    "Physical damage to all enemies.",
    "Gravity damage to all enemies.",
    "Electric damage to all enemies.",
    "Energy damage to all enemies.",
    "Fire damage to all enemies.",
    "",
    "May destroy all enemies outright.",
    "",
};
/* Those names are this menu's own, for the USA cartridge's short ones (LAND-ROVER, GRAVITN). An edition has its
 * own in full, and they are what its script says: the vehicle's is its item's (Land Master), a weapon's from the
 * game's table of them (VehicleAttackNames: Cluster Bomb, Zelan Buster) */
#define VEH_WEAPON_NAMES RA(0x285630u)               /* 8, by the weapon's bit, each ended by $FF */
static const char *vehicle_name(int v) {
    v &= 3;
    if (psiv_cart == CART_RT && v && ui_item_name(0x95 + v)[0]) return ui_item_name(0x95 + v);
    return VEHICLE_NAMES[v];
}
static const char *weapon_name(int b) {
    static char own[8][32];
    static const uint8_t *read_from;
    if (psiv_cart != CART_RT || b < 0 || b > 7 || !WEAPON_NAMES[b][0]) return b >= 0 && b <= 7 ? WEAPON_NAMES[b] : "";
    if (read_from != m68k_rom) {
        uint32_t a = VEH_WEAPON_NAMES;
        for (int k = 0; k < 8; k++) {
            uint8_t raw[24];
            int n = 0;
            while (n < 23 && ui_rom8(a) != 0xFF) raw[n++] = (uint8_t)ui_rom8(a++);
            raw[n] = 0xFF;
            a++;
            ui_decode_name(raw, n + 1, own[k], (int)sizeof own[k]);
        }
        read_from = m68k_rom;
    }
    return own[b][0] ? own[b] : WEAPON_NAMES[b];
}

/* the vehicle's stats (fighter 0's), or 0 */
static unsigned veh_stats(void) {
    if (!r16(FIGHTERS)) return 0;
    return (unsigned)(ui_ram32(FIGHTERS + 4) & 0xFFFF);
}

/* its n-th weapon (0, 1): the bit, or -1 */
static int veh_weapon(unsigned stats, int n) {
    unsigned bits = r8(stats + 0x62);
    for (int b = 0; b < 8; b++)
        if (bits >> b & 1 && n-- == 0) return b;
    return -1;
}

static void draw_vehicle(int menu, int frame, float alpha) {
    static const char *const MAIN[3] = {"Attack", "Weapons", "Run"};
    static const char *const MAIN_HELP[3] = {
        "Fire the main gun.", "Use one of the vehicle's special weapons.", "Try to get away.",
    };
    (void)frame;
    unsigned stats = veh_stats();
    unsigned sp = stats ? r16(stats + 0x0E) : 0, msp = stats ? r16(stats + 0x10) : 0;
    if (sp & 0x8000) sp = 0;                         /* beaten: the game counts on below nothing (-34, or 65502) */
    float frac = msp ? (float)sp / (float)msp : 0.0f;
    uint32_t spc = frac > 0.5f ? 0x6FD080 : frac > 0.25f ? 0xF2C84B : 0xF0524F;
    char nums[24];

    /* the monitor's readout, where the game writes it (plane A row 19, columns 6-11) */
    if (stats) {
        float base = (float)V_SP_ROW * 8.0f + 6.9f;
        snprintf(nums, sizeof nums, "%u", sp);
        text((float)V_SP_COL0 * 8.0f + 1.0f, base, "SP", 0xD8FFF0, alpha);
        text_right((float)(V_SP_COL1 + 1) * 8.0f - 1.0f, base, nums, frac > 0.25f ? 0xFFFFFF : ILL, alpha);
    }

    /* other windows: enemy names, messages, results (the menus are drawn below; an edition's are its own) */
    for (int i = 0; i < nwins; i++) {
        const Win *w = &wins[i];
        if (!words_window(w, menu) || psiv_cart == CART_RT) continue;
        draw_window(w, w->y < 4, 1.0f);
    }

    /* the bar: up while something is chosen, sliding down behind the foot of the picture after */
    int up = menu != M_NONE && stats;
    veh_in += ((up ? 1.0f : 0.0f) - veh_in) * 0.22f;
    if (veh_in < 0.03f) return;
    float lo = -OX + 4.0f, hi = (float)cv.x1 / S - OX - 4.0f, dy = (1.0f - veh_in) * (VBAR_Y1 - VBAR_Y0 + 6.0f);
    float y0 = VBAR_Y0 + dy, y1 = VBAR_Y1 + dy, base = y0 + 11.4f;
    win(lo, y0, hi, y1, alpha);
    /* the vehicle and its SP: on a 4:3 picture the name is left out, and with the weapons up the SP
     * too (it is on the monitor), so the line on the weapon has room */
    int narrow = hi - lo < 350.0f, named = !narrow;
    float x = lo + 7.0f;
    if (named && menu == M_VEH_WEAPON) {
        /* (the weapons' names may be long -- an edition's Cluster Bomb, Napalm Missile: where the line on the
         * weapon would have no room with the vehicle's name there, the name gives way to it) */
        int cur = shown_cur(M_VEH_WEAPON, -1, (int)(r16(COMD_INDEX) & 0x7F) & 1);
        float need = x + width(vehicle_name(vehicle)) + 8.0f + width("SP") + 5.0f + width(msp > 999 ? "9999/9999" : "999/999") + 9.0f
                   + width(MAIN[1]) + 12.0f + 7.0f;
        for (int i = 0; i < 2; i++) {
            int b = veh_weapon(stats, i);
            if (b < 0 || !WEAPON_NAMES[b][0]) continue;
            unsigned uses = r8(stats + 0x6A + (unsigned)i * 2);
            need += width(weapon_name(b)) + 6.0f + width("\xC3\x97" "8") + 10.0f;
            if (i == cur) need += width(uses ? WEAPON_HELP[b] : "None left.") * 0.75f;   /* (text_fit's least) */
        }
        named = need <= hi - 7.0f;
    }
    if (named) x += text(x, base, vehicle_name(vehicle), WHITE, alpha) + 8.0f;
    if (!(narrow && menu == M_VEH_WEAPON)) {
        snprintf(nums, sizeof nums, "%u/%u", sp, msp);
        float gw = width("SP") + 5.0f + width(msp > 999 ? "9999/9999" : "999/999");
        card_gauge(x, x + gw, base, "SP", nums, frac, frac > 0.25f ? WHITE : ILL, spc, alpha);
        x += gw + 9.0f;
        ui_round_rect(&cv, SX(x - 4.5f), SY(y0 + 3.5f), SX(x - 4.5f) + fmaxf(1.0f, 0.5f * S), SY(y1 - 3.5f), 0, 0x8A93B8,
                      AL(120 * alpha));
    } else {
        x -= 3.0f;
    }
    const char *line = NULL;
    uint32_t lc = SOFT;
    if (menu == M_VEH_WEAPON) {
        float w = width(MAIN[1]) + 10.0f;
        bar(x, x + w, base, BAR_OFF, alpha);
        text(x + 5.0f, base, MAIN[1], WHITE, alpha);
        x += w + 2.0f;
        int cur = shown_cur(M_VEH_WEAPON, -1, (int)(r16(COMD_INDEX) & 0x7F) & 1);
        for (int i = 0; i < 2; i++) {
            int b = veh_weapon(stats, i);
            if (b < 0 || !WEAPON_NAMES[b][0]) continue;
            unsigned uses = r8(stats + 0x6A + (unsigned)i * 2);
            char cost[12];
            snprintf(cost, sizeof cost, "\xC3\x97%u", uses);                 /* x8 */
            float nw = width(weapon_name(b)), ew = nw + 6.0f + width(cost) + 10.0f;
            hit_add(x, y0, x + ew, y1, M_VEH_WEAPON, i, 1);
            if (i == cur) bar(x, x + ew, base, BAR, alpha);
            text(x + 5.0f, base, weapon_name(b), i == cur ? NAVY : uses ? WHITE : FAINT, alpha);
            text_right(x + ew - 5.0f, base, cost, i == cur ? NAVY : uses ? SOFT : FAINT, alpha);
            x += ew;
            if (i == cur) line = uses ? WEAPON_HELP[b] : "None left.";
        }
        lc = WHITE;
    } else if (menu == M_VEH_MAIN) {
        int cur = shown_cur(M_VEH_MAIN, -1, (int)r16(MAIN_OPTION) % 3);
        for (int i = 0; i < 3; i++) {
            float w = width(MAIN[i]) + 10.0f;
            hit_add(x, y0, x + w, y1, M_VEH_MAIN, i, 1);
            if (i == cur) bar(x, x + w, base, BAR, alpha);
            text(x + 5.0f, base, MAIN[i], i == cur ? NAVY : WHITE, alpha);
            x += w;
        }
        line = MAIN_HELP[cur];
    } else if (menu == M_TARGET_ENEMY) {                      /* Attack, with more than one enemy: which (the
                                                               * cockpit's own crosshair is on it) */
        float w = width(MAIN[0]) + 10.0f;
        bar(x, x + w, base, BAR_OFF, alpha);
        text(x + 5.0f, base, MAIN[0], WHITE, alpha);
        x += w;
        static char lbuf[64];
        char name[64] = "";
        int f = nth_fighter(5, 10, (int)r16(ENEMY_INDEX));
        if (f >= 0) {
            uint32_t st = ui_ram32(FIGHTERS + (unsigned)f * 0x40 + 4) & 0xFFFF;
            if (st >= ENEMY_STATS && st < ENEMY_STATS + 0x200) ui_decode_name(&m68k_ram[st], 14, name, (int)sizeof name);
        }
        if (name[0]) snprintf(lbuf, sizeof lbuf, TRF("On whom?  %s"), ui_in_full(name));
        else snprintf(lbuf, sizeof lbuf, "On whom?");
        line = lbuf;
        lc = WHITE;
        target_hits(menu);
    }
    if (line && *line) text_fit(x + 7.0f, base, hi - 7.0f - (x + 7.0f), line, lc, alpha);
}

/* ------------------------------------------------------------------ the frame */
static void draw_popups(void);

/* v on its way to goal, a part k of what is left each frame */
static float toward(float v, float goal, float k) {
    for (int i = 0; i < frame_passed; i++) v += (goal - v) * k;
    return v;
}

void battleui_draw(uint32_t *out, int out_stride, int scale, int view_w, int h) {
    static int frame, last_key = -1;
    nhits = 0;
    if (!active) return;
    frame += frame_passed;
    cv.px = out; cv.stride = out_stride; cv.x0 = 0; cv.y0 = 0; cv.x1 = view_w * scale; cv.y1 = h * scale;
    S = (float)scale;
    OX = (float)-vx0;
    /* follow the game's fades with the window palette: its text colour ($F,
     * white) dims in a fade to black; its background ($E, dark blue) turns
     * grey in the fade from white that opens a battle */
    uint16_t text_c = vdp.cram[63], back_c = vdp.cram[62];
    int hi = text_c >> 1 & 7, lo = back_c >> 1 & 7;
    if ((text_c >> 5 & 7) > hi) hi = text_c >> 5 & 7;
    if ((text_c >> 9 & 7) > hi) hi = text_c >> 9 & 7;
    if ((back_c >> 5 & 7) < lo) lo = back_c >> 5 & 7;
    if ((back_c >> 9 & 7) < lo) lo = back_c >> 9 & 7;
    fade = (float)hi / 7.0f * (1.0f - (float)lo / 7.0f);
    float fade_game = fade;
    {   /* the battle's opening: all of this comes in as the view draws back (sooner than the view ends) */
        float ik = depth_intro();
        fade *= 1.0f - ik * ik;
    }

    int r2 = (int)(r16(BATTLE_ROUTINE_2) & 0x7FFF), menu = menu_of(r2);
    if (vehicle) {                          /* no party: the cockpit's readout, its windows, its bar */
        draw_vehicle(menu == M_VEH_MAIN || menu == M_VEH_WEAPON || menu == M_TARGET_ENEMY ? menu : M_NONE, frame, 1.0f);
        draw_popups();
        return;
    }
    int fighter = (int)r16(COMD_INPUT), acting = menu != M_NONE ? fighter_char(fighter) : -1;
    if (fighter > 4) acting = -1;
    int key = menu * 8 + fighter;
    if (key != last_key) { menu_alpha = 0; last_key = key; }
    menu_alpha = 1.0f;                      /* a window is there or not, as in the camp menu */

    card_layout(view_w);
    int target_id = -1;
    if (menu == M_TARGET_ALLY) {            /* the game counts the party left to right, like the cards */
        int t = shown_cur(M_TARGET_ALLY, -1, (int)r16(CHAR_INDEX));
        if (t >= 0 && t < ncards) target_id = cards[t].id;
    }

    /* the party bar fades in once the game has set up the fighters */
    static float hud_in;
    hud_in = ncards ? fminf(1.0f, hud_in + 0.1f * (float)frame_passed) : 0.0f;

    /* the aura: gold on the member choosing, cyan on an ally being targeted
     * (not in a first-person battle: the party is not in the picture) */
    if (!fpview_in_battle()) {
        int actor_k = choosing(menu) && fighter < 5 && (restore >> fighter & 1) ? fighter : -1, target_k = -1;
        for (int k = 0; k < 5 && target_id >= 0; k++)
            if (fighter_char(k) == target_id && (restore >> k & 1)) target_k = k;
        float t = (float)frame / 60.0f;
        float gold_pulse = 0.84f + 0.16f * sinf(t * 6.2831853f / 1.6f);
        float cyan_pulse = 0.82f + 0.18f * sinf((float)frame * 0.25f);
        for (int k = 0; k < 5; k++) {
            /* while an ally is picked, the one choosing steps back a little */
            float goal = k == target_k ? 1.0f : k == actor_k ? (target_k >= 0 ? 0.45f : 1.0f) : 0.0f;
            aura_level[k] = toward(aura_level[k], goal, 0.16f);
            if (goal > 0.0f) aura_mix[k] = toward(aura_mix[k], k == target_k ? 1.0f : 0.0f, 0.25f);
            if (aura_level[k] < 0.004f) continue;
            float mx = aura_mix[k];
            uint32_t glow = mix_rgb(0xF0A040, 0x3FA8F0, mx), rim = mix_rgb(0xFFE08A, 0x9FEAFF, mx);
            float pulse = gold_pulse + (cyan_pulse - gold_pulse) * mx;
            draw_aura(k, glow, rim, aura_level[k] * pulse * hud_in, t, view_w, h, mx < 0.5f);
        }
        draw_motes(0xFFE08A);
    }

    /* the commands chosen this round, in the members' windows: not over the results */
    int tags = !((r2 >= 0x1E && r2 <= 0x26) || r2 == 0x2D || r2 == 0x2F);
    int bar_up = menu == M_MAIN || (acting >= 0 && choosing(menu));
    strip_in = toward(strip_in, bar_up ? 1.0f : 0.0f, 0.22f);
    if (face_mix >= 0.0f) face_mix = toward(face_mix, (float)face_want, 0.10f);   /* (about a third of a second) */
    if (ncards) draw_hud(menu == M_MAIN ? -1 : acting, target_id, tags, frame, hud_in);

    /* other windows: enemy names, messages, results (an edition's are its own, as it draws them) */
    for (int i = 0; i < nwins; i++) {
        const Win *w = &wins[i];
        if (!words_window(w, menu) || psiv_cart == CART_RT) continue;   /* (the status bar; a menu: drawn below) */
        float keep = fade;
        if (w->y < 4 && depth_intro_cast()) fade = fade_game;    /* (an opening held on a cast: its name stays up) */
        draw_window(w, w->y < 4, 1.0f);
        fade = keep;
    }
    draw_macro_name();

    /* the open list or the target; then the bar: the choices across it, or
     * the command chosen and a line on what the cursor is at */
    if (acting >= 0) actor_sx = (float)r16(FIGHTERS + (unsigned)fighter * 0x40 + 0x0C) - 128.0f;
    const char *chosen = NULL, *line = NULL;
    char cbuf[32] = "", lbuf[64];
    uint32_t unused;
    list_line = NULL;
    switch (menu) {
    case M_TECH:
        draw_techs(fighter, acting, menu_alpha);
        chosen = COMMANDS[1];
        line = list_line && *list_line ? list_line : "Choose a technique.";
        break;
    case M_SKILL:
        draw_skills(fighter, menu_alpha);
        chosen = COMMANDS[2];
        line = list_line && *list_line ? list_line : "Choose a skill.";
        break;
    case M_ITEM:
        draw_items(fighter, acting, menu_alpha);
        chosen = COMMANDS[3];
        line = list_line && *list_line ? list_line : "Choose an item.";
        break;
    case M_TARGET_ENEMY: case M_TARGET_ALLY: {
        char name[64] = "";
        if (menu == M_TARGET_ENEMY) {
            /* the one pointed at: the game's cursor -- or, while the port walks that to where the mouse is, the
             * one it is going to (the game's cursor steps from enemy to enemy on the way). The pointer is then
             * put where the game's stood over that enemy when last seen there; not seen yet, as far along from
             * where it is now as that enemy stands from this one. */
            static int last_ei = -1, steady;
            int ei = (int)r16(ENEMY_INDEX), si = shown_cur(M_TARGET_ENEMY, -1, ei);
            int fg = nth_fighter(5, 10, ei), f = nth_fighter(5, 10, si);
            const Pointer *gp = NULL, *at = NULL;
            Pointer guess;
            for (int i = 0; i < npointers && !gp; i++)
                if (pointers[i].down) gp = &pointers[i];
            steady = ei == last_ei ? steady + 1 : 0;
            last_ei = ei;
            if (gp && fg >= 5 && fg <= 10 && steady >= 3 && !(drive.on && drive.menu == M_TARGET_ENEMY)) {
                seen_ptr[fg] = *gp;                           /* (the game's cursor at rest over this one) */
                seen_ptr_ok[fg] = 1;
            }
            if (gp && f >= 5 && f <= 10 && f != fg) {
                if (seen_ptr_ok[f]) at = &seen_ptr[f];
                else if (fg >= 0) {
                    guess = *gp;
                    guess.x += (int)r16(FIGHTERS + (unsigned)f * 0x40 + 0x0C) - (int)r16(FIGHTERS + (unsigned)fg * 0x40 + 0x0C);
                    at = &guess;
                }
            }
            if (f >= 0) {
                uint32_t st = ui_ram32(FIGHTERS + (unsigned)f * 0x40 + 4) & 0xFFFF;
                if (st >= ENEMY_STATS && st < ENEMY_STATS + 0x200)
                    ui_decode_name(&m68k_ram[st], 14, name, (int)sizeof name);
            }
            draw_target(ui_in_full(name), 0, frame, menu_alpha, at);
        } else if (target_id >= 0) {
            snprintf(name, sizeof name, "%s", TR(UI_CHAR_NAMES[target_id]));
        }
        if (fighter < 5) command_tag(fighter, cbuf, sizeof cbuf, &unused);   /* the technique, skill or item by name */
        chosen = cbuf[0] ? cbuf : COMMANDS[0];
        if (name[0]) snprintf(lbuf, sizeof lbuf, TRF("On whom?  %s"), ui_in_full(name));
        else snprintf(lbuf, sizeof lbuf, "On whom?");
        line = lbuf;
        break;
    }
    default: break;
    }
    if (bar_up || strip_in > 0.05f) draw_bar(bar_up ? menu : M_NONE, fighter, chosen, line, hud_in);
    target_hits(menu);
    draw_popups();
}

/* the damage and healing numbers (read_popups), over everything: a small window where the game had its
 * own, moving with whoever it is over (the enemies' layer or the party's; a vehicle's own stays put),
 * the number in the menus' type -- white for damage, gold with a plus for healing. It opens and closes
 * with the game's (a third, three fifths, whole) */
static void draw_popups(void) {
    for (int i = 0; i < npopups; i++) {
        const Popup *p = &popups[i];
        float gx = (float)p->x + (float)p->n * 4.0f, gy = (float)p->row * 8.0f + 8.0f, sx = gx, sy = gy;
        if (!(vehicle && p->party)) {
            depth_to_screen(p->party, gx + OX, gy, &sx, &sy);
            sx -= OX;
        }
        char t[8] = "";
        if (p->value >= 0) snprintf(t, sizeof t, p->heal ? "+%d" : "%d", p->value);
        float cap = 7.4f, tw = t[0] ? ui_text_width(t, cap * S) / S : 0.0f;
        float half = fmaxf(19.0f, tw / 2.0f + 8.5f) * (float)p->n / 5.0f, hh = 9.5f;
        if (sy - hh < 1.0f) sy = 1.0f + hh;
        win(sx - half, sy - hh, sx + half, sy + hh, 1.0f);
        if (t[0] && p->n >= 3)
            ui_text_center(&cv, SX(sx), SY(sy + cap / 2.0f), cap * S, t, p->heal ? 0xFFD27Au : WHITE, AL(255));
    }
}

/* ------------------------------------------------------------------ clicks, as the pad */
static int pulse_b;

int battleui_click(float fx, float fy, int right) {
    if (!active) return 0;
    if (depth_intro() > 0.25f) return 1;                  /* the battle's opening: nothing to click yet */
    if (right) { drive.on = 0; pulse_b = 3; return 1; }   /* back */
    for (int i = nhits - 1; i >= 0; i--) {                 /* the last drawn is on top */
        const Hit *h = &hits[i];
        if (fx < h->x0 || fx >= h->x1 || fy < h->y0 || fy >= h->y1) continue;
        memset(&drive, 0, sizeof drive);
        drive.on = 1;
        drive.ticks = 1;
        drive.menu = h->menu;
        drive.fighter = (int)r16(COMD_INPUT);
        drive.target = h->index;
        drive.then = h->confirm ? ui_ok_pad() : 0;
        return 1;
    }
    return 0;
}

/* the mouse over an entry: the game's cursor walked there as a click's is, without the C -- so
 * the entry lights and its line shows, as with the pad. Not a page's arrow (resting on one would
 * turn pages), and never in place of a click's presses under way. */
int battleui_hover(float fx, float fy) {
    if (!active || pulse_b > 0 || (drive.on && drive.then)) return 0;
    for (int i = nhits - 1; i >= 0; i--) {
        const Hit *h = &hits[i];
        if (fx < h->x0 || fx >= h->x1 || fy < h->y0 || fy >= h->y1) continue;
        if (!h->confirm) return 0;
        if (drive.on && drive.menu == h->menu && drive.target == h->index) return 1;   /* on its way already */
        memset(&drive, 0, sizeof drive);
        drive.on = 1;
        drive.ticks = 1;
        drive.menu = h->menu;
        drive.fighter = (int)r16(COMD_INPUT);
        drive.target = h->index;
        return 1;
    }
    return 0;
}

/* the cursor of the menu being driven, and the press that moves it towards
 * the target (0: it's there) */
static uint8_t drive_step(void) {
    unsigned f = (unsigned)drive.fighter * 2;
    int t = drive.target, cur;
    switch (drive.menu) {
    case M_MAIN: case M_VEH_MAIN:                       /* up / down */
        cur = (int)r16(MAIN_OPTION) & 3;
        return cur < t ? PAD_DOWN : cur > t ? PAD_UP : 0;
    case M_VEH_WEAPON:                                  /* a vehicle's two weapons: up / down */
        cur = (int)r16(COMD_INDEX) & 1;
        return cur < t ? PAD_DOWN : cur > t ? PAD_UP : 0;
    case M_MACRO:                                       /* the letters: up / down */
        cur = (int)r16(MACRO_INDEX) & 7;
        return cur < t ? PAD_DOWN : cur > t ? PAD_UP : 0;
    case M_COMMAND:                                     /* left / right */
        cur = (int)r16(COMD_INDEX + f) % 5;
        return cur < t ? PAD_RIGHT : cur > t ? PAD_LEFT : 0;
    case M_TARGET_ENEMY: case M_TARGET_ALLY:
        cur = (int)r16(drive.menu == M_TARGET_ENEMY ? ENEMY_INDEX : CHAR_INDEX);
        return cur < t ? PAD_RIGHT : cur > t ? PAD_LEFT : 0;
    default:                                            /* the lists: pages of four */
        cur = (int)r16((drive.menu == M_TECH ? TECH_INDEX : drive.menu == M_SKILL ? SKILL_INDEX : ITEM_INDEX) + f);
        if (cur >> 2 != t >> 2) return cur >> 2 < t >> 2 ? PAD_RIGHT : PAD_LEFT;   /* another page: its top */
        return (cur & 3) < (t & 3) ? PAD_DOWN : (cur & 3) > (t & 3) ? PAD_UP : 0;
    }
}

int battleui_quiet_cursor(void) {
    if (!active || !drive.on) return 0;
    if (drive.ticks > 0) { drive.ticks--; return 0; }
    return 1;
}

/* the game opening a menu, closing it, or turning a page of a list: a button pressed now is not heard */
static int menu_busy(void) {
    unsigned r2 = r16(BATTLE_ROUTINE_2);
    if ((r2 & 0x8000) || (r2 >= 0x39 && r2 <= 0x43)) return 1;   /* still opening; the item pages being built */
    switch (r2) {
    case 0x07: case 0x0B: case 0x0E: case 0x0F:          /* the techniques: opening, closing, the pages either side */
    case 0x10: case 0x13: case 0x14: case 0x15:          /* the skills */
    case 0x16: case 0x19: case 0x1A: case 0x1B:          /* the items */
        return 1;
    default: return 0;
    }
}

uint8_t battleui_pad(uint8_t user, uint8_t pad) {
    static uint8_t was, kept;                            /* kept: pressed while the port was walking the cursor: kept from
                                                          * the game until it is let go */
    const uint8_t arrows = PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT, buttons = PAD_A | PAD_B | PAD_C, back = ui_back_pad();
    uint8_t fresh = user & (uint8_t)~was;
    was = user;
    kept &= user;
    user &= (uint8_t)~kept;
    pad &= (uint8_t)~kept;
    if (active && drive.on && drive.then) {              /* a choice on its way: the arrows wait for it */
        user &= (uint8_t)~arrows;
        pad &= (uint8_t)~arrows;
    }
    /* the battle's three choices lie across the bar: Left and Right move
     * among them as Up and Down do in the game's own window */
    int across = active && (pad & (PAD_LEFT | PAD_RIGHT)) ? menu_of((int)(r16(BATTLE_ROUTINE_2) & 0x7FFF)) : M_NONE;
    if (across == M_MAIN || across == M_VEH_MAIN || across == M_VEH_WEAPON)   /* (a vehicle's menus lie across its bar too) */
        pad = (uint8_t)((pad & ~(PAD_LEFT | PAD_RIGHT)) | (pad & PAD_LEFT ? PAD_UP : 0) | (pad & PAD_RIGHT ? PAD_DOWN : 0));
    if (pulse_b > 0) {                                  /* a right click: B */
        if (user) pulse_b = 0;
        else return --pulse_b > 0 ? back : 0;
    }
    /* grouped items: the arrows go as in the game's own pages of four (page_step); held, they repeat.
     * The game never sees them: its cursor is walked to the row's slot, nothing chosen */
    {
        static int held;
        int on_items = active && group_items && groups.valid && groups.n > 0
                       && menu_of((int)(r16(BATTLE_ROUTINE_2) & 0x7FFF)) == M_ITEM && (int)r16(COMD_INPUT) == groups.fighter;
        if (on_items && (user & arrows)) {
            held = (fresh & arrows) ? 0 : held + 1;
            if ((fresh & arrows) || (held >= 18 && held % 5 == 0)) {
                int from = drive.on && !drive.then && drive.menu == M_ITEM ? drive.target
                         : (int)r16(ITEM_INDEX + (unsigned)groups.fighter * 2);
                uint8_t key = user & PAD_DOWN ? PAD_DOWN : user & PAD_UP ? PAD_UP : user & PAD_RIGHT ? PAD_RIGHT : PAD_LEFT;
                int row = page_step(group_row(from), groups.n, 4, key);
                memset(&drive, 0, sizeof drive);
                drive.on = 1;
                drive.ticks = 1;
                drive.menu = M_ITEM;
                drive.fighter = groups.fighter;
                drive.target = groups.slot[row];
            }
            user &= (uint8_t)~arrows;
            pad &= (uint8_t)~arrows;
        }
    }
    if (!drive.on) return pad;
    int menu = (r16(BATTLE_ROUTINE_2) & 0x7FFF) == 0x30 ? M_MACRO : menu_of((int)(r16(BATTLE_ROUTINE_2) & 0x7FFF));
    int here = active && menu == drive.menu && (int)r16(COMD_INPUT) == drive.fighter;
    /* A button while the port walks the cursor: meant for the entry that is lit, and the game's cursor is on another
     * yet (its OK took that one: the Dimate lit, a Monomate used). OK is pressed when the walk is there; Back ends
     * the walk, and is pressed as soon as the game can hear it (as fieldmenu_pad) */
    if (here && (user & buttons) && !(drive.press & buttons)) {
        if (fresh & buttons) drive.then = fresh & back ? back : ui_ok_pad();
        kept |= user & buttons;
        user &= (uint8_t)~buttons;
        pad &= (uint8_t)~buttons;
    }
    if (user || !active) { drive.on = 0; return pad; }  /* the player takes over */
    if (drive.hold > 0) { drive.hold--; return drive.press; }
    if (drive.rest > 0) { drive.rest--; return 0; }     /* let go: the menus act on new presses */
    if (drive.press & buttons) {                        /* chosen */
        if (drive.press == back && here && ++drive.waited < 20) return 0;   /* (left: the list as shown, until it is closed) */
        drive.on = 0;
        return 0;
    }
    if (!here) {
        if (++drive.waited > 40) drive.on = 0;          /* a page turning, a window opening: wait */
        return 0;
    }
    uint8_t p = drive.then == back ? 0 : drive_step();   /* (leaving: no need to go on) */
    if (!p && menu_busy()) { if (++drive.waited > 40) drive.on = 0; return 0; }   /* there, the page still turning */
    drive.waited = 0;
    if (!p) {
        if (!drive.then) { drive.on = 0; return 0; }    /* a page arrow, the grouped items: just there */
        p = drive.then;
    }
    if (++drive.presses > 48) { drive.on = 0; return 0; }
    drive.press = p;
    drive.hold = 1;
    drive.rest = 2;
    return p;
}

/* ------------------------------------------------------------------ the camera pan */
int battleui_pan(int *member, int *dx) {
    if (!active || pan_member < 0) { *member = -1; *dx = 0; return 0; }
    *member = pan_member;
    *dx = pan_dx;
    return 1;
}

int battleui_member(int k) { return fighter_char(k); }

int battleui_tile_member(int tile) { return active ? (int)tile_owner[tile & 0x7FF] - 1 : -1; }

uint8_t battleui_pan_pixel(int px, int py, int *member) {
    int r = (py >> 3) & 31, c = (px >> 3) & 63, i = r * 64 + c;
    if (!active || !pan_owner[i]) return 0;
    uint16_t e = pan_cells[i];
    int tx = px & 7, ty = py & 7;
    if (e & 0x0800) tx = 7 - tx;
    if (e & 0x1000) ty = 7 - ty;
    uint8_t b = shadow[((unsigned)(e & 0x7FF) * 32 + (unsigned)ty * 4 + (unsigned)(tx >> 1)) & 0xFFFF];
    uint8_t v = (tx & 1) ? (b & 0x0F) : (b >> 4);
    if (!v) return 0;
    *member = pan_owner[i] - 1;
    return (uint8_t)((e >> 13 & 3) << 4 | v | 0x80);
}
