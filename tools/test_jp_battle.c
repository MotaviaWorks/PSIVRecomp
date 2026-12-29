/* Run from the repository root. No ROM, SDL or game build required.
 * gcc -std=c11 -O1 -fwhole-program -Ithird_party/stb tools/test_jp_battle.c -lm -o battle-test
 */
#include <assert.h>
#include "../runtime/hdtext.c"
#include "../runtime/battleui.c"

Vdp vdp;
int psiv_cart = CART_JAPAN;

/* Populate a Plane A name table at $C000, including tile attributes. */
static void cell(int y, int x, unsigned entry) {
    unsigned a = 0xC000 + (y * 64 + x) * 2;
    vdp.vram[a] = entry >> 8;
    vdp.vram[a + 1] = entry;
}

static void frame(int width, int height) {
    memset(&vdp, 0, sizeof vdp);
    vdp.reg[2] = 0x30;
    int corner = vehicle ? V_CORNER : T_CORNER;
    cell(0, 0, corner);
    cell(0, width + 1, corner | (vehicle ? 0 : 0x800));
    cell(height + 1, 0, corner | (vehicle ? 0 : 0x1000));
    cell(height + 1, width + 1, corner | (vehicle ? 0 : 0x1800));
    for (int x = 1; x <= width; x++) {
        cell(0, x, vehicle ? V_HORIZ : T_HORIZ);
        cell(height + 1, x, vehicle ? V_HORIZ : T_HORIZ);
    }
    for (int y = 1; y <= height; y++) {
        cell(y, 0, vehicle ? V_VERT : T_VERT);
        cell(y, width + 1, vehicle ? V_VERT : T_VERT);
    }
}

static void victory(int rudy) {
    /* Leader's name plus the Japanese victory suffix. */
    unsigned tiles[] = {0x6D7,0x6B3,0x6D7,0x690,0x691,0x69A,0x680,0x690,0x690,
                              0x686,0x682,0x696,0x680,0x686,0x6FE,0x690,0x7F1};
    int cols = (int)(sizeof tiles / sizeof tiles[0]);
    frame(18, 3);
    if (rudy) {
        tiles[0] = 0x6D9;
        tiles[1] = 0x6C4;
        tiles[2] = 0x6DF;
        cell(0, 2, vehicle ? 0x19D : 0x6F1);
    }
    for (int i = 0; i < cols; i++) cell(1, i + 1, 0x8000 | tiles[i]);
    read_windows();
    assert(nwins == 1 && wins[0].cursor == -1);
    char line[RUN_BYTES];
    assert(!window_run(wins, 0, 0, cols - 1, line));
    assert(!strcmp(line, rudy ? u8"ルディたちは たたかいに かった！"
                              : u8"ライラたちは たたかいに かった！"));
}

static void marks(int offset) {
    frame(4, 2);
    int mark = (vehicle ? 0x19B : 0x6EF) + offset;
    cell(0, 1, 0x8000 | mark);
    cell(0, 4, 0x8000 | (mark + 1));
    cell(1, 1, 0x690);
    cell(1, 2, 0x7EF);
    cell(1, 3, 0x7EE);
    cell(1, 4, 0x69A);
    cell(2, 2, 0x69A);
    cell(2, 3, 0x686);
    read_windows();
    assert(nwins == 1);
    assert(wins[0].ch[0][0] == 0x3060 && wins[0].ch[0][3] == 0x3071);
    assert(!wins[0].ch[0][1] && !wins[0].ch[0][2]);
    assert(wins[0].ch[1][1] == 0x3071 && wins[0].ch[1][2] == 0x304C);
}

static void banks_and_cursor(void) {
    frame(40, 26);
    cell(1, 1, 0x7BF);
    cell(1, 2, 0x7C0);
    cell(1, 3, 0x7D9);
    cell(1, 4, 0x7DA);
    cell(1, 5, 0x7E3);
    cell(1, 6, 0x7E4);
    cell(1, 7, 0x7ED);
    cell(1, 8, 0x7FF);
    cell(2, 1, T_BOX);
    cell(2, 2, T_BOX_ON);
    cell(26, 39, 0x6B2);
    cell(26, 40, 0xC69D);
    read_windows();
    assert(nwins == 1 && wins[0].cursor == 1);
    const uint32_t expected[] = {0, 'A', 'Z', '0', '9', '0', '9', 0};
    assert(!memcmp(wins[0].ch[0], expected, sizeof expected));
    assert(!wins[0].ch[1][0] && !wins[0].ch[1][1]);
    assert(wins[0].ch[25][39] == 0x30D8 && wins[0].dim[25][39]);
    assert(!wins[0].dim[25][38]);
    cell(0, 41, 0);  /* incomplete frame */
    read_windows();
    assert(nwins == 0);
}

static void paired_tiles(void) {
    frame(40, 1);
    for (int i = 1; i <= 40; i++) cell(1, i, 0x6FB);
    read_windows();
    assert(nwins == 1);
    for (int i = 0; i < 40; i++) {
        assert(wins[0].ch[0][i] == 0x30A9);
        assert(wins[0].ch2[0][i] == 0x30FC);
    }
    char line[RUN_BYTES];
    assert(!window_run(wins, 0, 0, 39, line));
    assert(strlen(line) == 240);
    for (int i = 0; i < 40; i++) assert(!memcmp(line + i * 6, u8"ォー", 6));
    cell(1, 1, 0x680);
    cell(1, 2, T_BOX_ON);
    read_windows();
    assert(!wins[0].ch2[0][0] && !wins[0].ch2[0][1]);
}

static void legacy(int cart) {
    psiv_cart = cart;
    frame(4, 1);
    cell(1, 1, 0x681);
    cell(1, 2, 0x7C0);
    cell(1, 3, 0x6B2);
    cell(1, 4, T_BOX_ON);
    read_windows();
    assert(nwins == 1 && wins[0].cursor == 0);
    assert(wins[0].ch[0][0] == 'A' && wins[0].ch[0][1] == 'A');
    assert(!wins[0].ch2[0][2] && !wins[0].ch2[0][3]);
    assert(wins[0].ch[0][2] == '!' && !wins[0].ch[0][3]);
}

static void vehicle_tiles(void) {
    assert(veh_ui_tile(V_VERT, 0, 0));
    assert(!veh_ui_tile(0x19F, 0, 0));
    for (int t = 0x19B; t <= 0x19E; t++)
        assert(veh_ui_tile(0xC000 | t, 0, 0) == (psiv_cart == CART_JAPAN));
    assert(!veh_ui_tile(0x7DA, V_SP_ROW, V_SP_COL0));
    assert(veh_ui_tile(0x7DA, V_SP_ROW, V_SP_COL1 + 1));
}

int main(void) {
    assert(jp_run_cap(0, 144) == CAP);
    assert(jp_run_cap(120, 144) == CAP);
    assert(jp_run_cap(144, 144) == CAP);
    assert(fabsf(jp_run_cap(288, 144) - CAP / 2) < 0.001f);
    vehicle_tiles();
    victory(0);
    victory(1);
    marks(0);
    marks(2);
    vehicle = 1;
    victory(0);
    victory(1);
    marks(0);
    marks(2);
    vehicle = 0;
    banks_and_cursor();
    paired_tiles();
    legacy(CART_USA);
    vehicle_tiles();
    legacy(CART_RT);
    vehicle_tiles();
    puts("Japanese battle window tests passed");
}
