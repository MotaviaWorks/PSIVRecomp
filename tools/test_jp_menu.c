/* From the repository root with GCC, no ROM required:
 * gcc -std=c11 -O1 -fwhole-program -Ithird_party/stb tools/test_jp_menu.c -lm -o menu-test
 */
#include <assert.h>
#define put_utf8 hd_put_utf8
#define numeric hd_numeric
#include "../runtime/hdtext.c"
#undef numeric
#undef put_utf8
#include "../runtime/fieldmenu.c"


Vdp vdp;
int psiv_cart = CART_JAPAN;
const uint16_t *vdp_plane_a_override;
const uint8_t *vdp_sprite_hidden;
static uint8_t ram[65536], rom[0x300000];
const uint8_t *m68k_rom = rom;
uint32_t m68k_rom_size = sizeof rom;
unsigned ui_ram8(unsigned a) { return ram[a]; }
unsigned ui_ram16(unsigned a) { return ram[a] * 256u + ram[a+1]; }
uint32_t ui_ram32(unsigned a) { return ui_ram16(a) * 65536u + ui_ram16(a+2); }
unsigned ui_rom8(uint32_t a) { return rom[a]; }
uint32_t ui_rom32(uint32_t a) { return (uint32_t)rom[a+2] * 256 + rom[a+3]; }
uint32_t cart_usa(uint32_t a) { return a; }
int ui_ready(void) { return 1; }

static void word(unsigned a, unsigned v) { ram[a] = v >> 8; ram[a+1] = v; }

int main(void) {
    uint32_t second;
    assert(hdtext_jp_window_char(0x690, 0x6F1, 0, 0, &second) == 0x3060);
    assert(hdtext_jp_window_char(0x69A, 0x7EF, 0, 0, &second) == 0x3071);
    assert(hdtext_jp_window_char(0x6FB, 0, 0, 0, &second) == 0x30A9 && second == 0x30FC);
    assert(!hdtext_jp_window_char(0x680, 0, 0, 0, &second) && !second);
    assert(!hdtext_jp_window_char(0x800, 0, 0, 0, &second));
    assert(!hdtext_jp_canvas_char(0x581));

    /* Shared kana depend on their neighbors. A mark can sit on the border. */
    assert(hdtext_jp_window_char(0x69D, 0, 0, 0, &second) == 0x3078);
    assert(hdtext_jp_window_char(0x69D, 0, 0x6B2, 0, &second) == 0x30D8);
    assert(hdtext_jp_window_char(0x69D, 0x6F2, 0, 0x6B2, &second) == 0x30DA);
    assert(!hdtext_jp_window_char(0x7EE, 0, 0, 0, &second));
    assert(!hdtext_jp_window_char(0x7BF, 0, 0, 0, &second));
    assert(!hdtext_jp_canvas_char(0x57F) && !hdtext_jp_canvas_char(0x600));

    /* One framed window, reading the same stack and plane as a real frame. */
    rom[JP_ART_DIALOGUEFONT + 32] = 0x80;
    fieldmenu_set_enabled(1);
    vdp.reg[1] = 0x40;
    vdp.reg[16] = 1;
    memset(vdp.vram, 0xEE, sizeof vdp.vram);
    word(GAME_MODE_INDEX, 12);
    word(WIN_GROUP, WINGROUP_MENU >> 16);
    word(WIN_GROUP + 2, WINGROUP_MENU);
    ram[WINDOWS_OPENED] = 1;
    word(WIN_STACK, 0x6040);
    rom[WINGROUP_MENU] = 21;
    rom[WINGROUP_MENU + 1] = 4;
    unsigned row = PLANE_A_BUFFER + 130;
    const unsigned items[] = {0x6B2,0x6B3,0x6C4,0x6D1,0x6AD,0x6A3,0x6FE,0x693,0x695,0x682,0x7F1};
    const unsigned talk[] = {0x68F,0x683,0x690,0x6AE};
    for (int i=0; i<11; i++) word(row+2*i, items[i]);
    for (int i=0; i<4; i++) word(row+256+2*i, talk[i]);
    word(row+132, 0x7EE);
    fieldmenu_frame();
    assert(fieldmenu_active());
    char buf[128];
    row_text(wins, 0, buf, sizeof buf);
    assert(!strcmp(buf, u8"アイテムをもってない！"));
    row_text(wins, 2, buf, sizeof buf);
    assert(!strcmp(buf, u8"そうだん"));
    /* Single-member Talk heading from the in-game capture. */
    const unsigned mumble[] = {0x69B, 0x694, 0x6A8, 0x68A, 0x694};
    for (int i=0; i<5; i++) word(row+256+2*i, mumble[i]);
    word(row+132, 0);
    word(row+134, 0x7EE);
    fieldmenu_frame();
    row_text(wins, 2, buf, sizeof buf);
    assert(!strcmp(buf, u8"ひとりごと"));

    /* A two-character tile must not emit a partial UTF-8 sequence. */
    word(row+256, 0x6FB);
    fieldmenu_frame();
    row_text(wins, 2, buf, 7);
    assert(!strcmp(buf, u8"ォー"));
    row_text(wins, 2, buf, 6);
    assert(!strcmp(buf, u8"ォ"));

    word(row, 0x580);
    word(row+2, 0x581);
    word(row+128, 0x582);
    word(row+130, 0x583);
    vdp.vram[0x580*32] = 0x12;
    fieldmenu_frame();
    assert(wins[0].pic[1][1] && wins[0].pic[2][2]);
    /* A synthetic 16 x 16 glyph with a single dot. */

    vdp.vram[0x580*32] = 0xFE;
    fieldmenu_frame();
    assert(wins[0].ch[0][0] == 0x3042 && wins[0].tall[0][0]);
    assert(!wins[0].pic[1][1] && !wins[0].pic[2][2]);
    /* Only the leading quadrant contributes text. */
    assert(put_cell(buf, 0, 3, wins, 0, 0) == 3);
    assert(!memcmp(buf, u8"あ", 3));
    assert(!wins[0].ch[0][1] && !wins[0].ch[1][0] && !wins[0].ch[1][1]);

    /* An interrupted tile sequence or a flipped quadrant is still art. */
    word(row+130, 0x584);
    fieldmenu_frame();
    assert(wins[0].pic[1][1] && !wins[0].tall[0][0]);
    word(row+130, 0x583 | 0x1000);
    fieldmenu_frame();
    assert(wins[0].pic[1][1] && !wins[0].tall[0][0]);
    word(row+130, 0x583);
    word(row+2, 0x581 | 0x0800);
    fieldmenu_frame();
    assert(wins[0].pic[1][1] && !wins[0].tall[0][0]);
    word(row+2, 0x581);
    word(PLANE_A_BUFFER, 0x590);
    fieldmenu_frame();
    assert(!wins[0].framed && wins[0].pic[1][1]);
    word(PLANE_A_BUFFER, 0);
    word(row, 0x6B2);
    psiv_cart = CART_USA;
    fieldmenu_frame();
    assert(wins[0].ch[0][0] == '!');
    psiv_cart = CART_RT;
    fieldmenu_frame();
    assert(!wins[0].ch[0][0]);
    puts("Japanese menu tests passed");
}
