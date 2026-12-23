/*
 * Sound: the Z80 (running the game's own DAC driver), YM2612 and PSG.
 *
 * Time base: Z80 cycles. NTSC master clock 53.693175 MHz; Z80 = /15
 * (3,579,545 Hz); YM2612 = /7 with one sample per 144 clocks (53,267 Hz);
 * PSG = Z80 / 16. One frame (59.922751 Hz) is ~59,736.6 Z80 cycles.
 *
 * The 68000 runs "instantly" in this port, so the Z80 is advanced in two
 * places: by sound_end_frame() for the rest of each frame, and by a few cycles
 * whenever the 68000 releases the Z80 bus -- the 68000 sound driver's StopZ80
 * releases and retries while the Z80 flags it is busy ($A01FFD bit 7), and on
 * hardware the Z80 runs during those retries.
 */
#include "sound.h"
#include "algol.h"
#include "algol2.h"
#include "mixbus.h"
#include "music.h"
#include "sfx.h"
#include "m68k.h"
#include "cart.h"
#include "ym2612.h"

#include "z80.h"                 /* implementation compiled in z80_impl.c */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define Z80_CLOCK       3579545.0
#define FRAME_CYCLES    (Z80_CLOCK / 59.922751)
#define CYCLES_PER_SAMPLE (Z80_CLOCK / SOUND_RATE)      /* ~67.2 */
#define PSG_PER_SAMPLE  (Z80_CLOCK / 16.0 / SOUND_RATE)  /* ~4.2 */
#define RELEASE_CYCLES  32                               /* Z80 time per 68000 bus release */
#define VINT_IRQ_CYCLES 171                              /* Z80 INT held at vertical blank */
#define MAX_SAMPLES     2048

static z80_t z80;
static uint64_t pins;
static uint8_t z80_ram[0x2000];
static int busreq, reset_held = 1;
static uint32_t bank;                  /* 9-bit bank register: 68000 address bits 15-23 */

static double frame_pos;               /* Z80 cycles run so far this frame */
static double sample_phase;            /* Z80 cycles toward the next output sample */
static double psg_phase;
static int irq_cycles;
static float buffer[MAX_SAMPLES * 2];  /* the chips' scale (16-bit), unclipped */
static int nsamples;
static uint64_t total_samples;
static FILE *write_log;

/* ------------------------------------------------------------------ PSG (SN76489 in the VDP) */
static struct {
    uint16_t period[4];                /* tone 0-2; [3] unused */
    int16_t  count[4];
    uint8_t  out[4];
    uint8_t  vol[4];                   /* attenuation, 15 = off */
    uint8_t  noise;                    /* noise control */
    uint16_t lfsr;
    uint8_t  latch;
} psg;
static int16_t psg_volume[16];

static void psg_init(void) {
    memset(&psg, 0, sizeof psg);
    for (int i = 0; i < 4; i++) { psg.vol[i] = 15; psg.count[i] = 1; }
    psg.lfsr = 0x8000;
    for (int i = 0; i < 15; i++) psg_volume[i] = (int16_t)(2600.0 * pow(10.0, -0.1 * i));   /* 2 dB steps */
    psg_volume[15] = 0;
}

/* Log lines: "sample chip reg value tick" ("sample psg value tick" for the
 * PSG). chip is ym0/ym1/psg for the 68000's writes and zym0/zym1/zpsg for the
 * Z80's; tick counts runs of the 68000 sound driver (psiv_sound_tick). */
static uint64_t sound_ticks;

/* the channels the driver's sound-effect tracks hold ($FF5220: nine tracks of
 * $30 bytes, flags bit 7 = playing, then the channel), read as algol.c and
 * music.c read them: on the original chips, the effects for Settings > Sound
 * (mixbus.h); the rest is the music */
static unsigned fx_fm, fx_psg;

/* Which effect a track plays: PlaySFX leaves the effect's voice table at the track's +$20, and each
 * effect has its own (the effect's data in the ROM, its first word the way to its voices). The
 * driver's table of tables is at $D1A60; its fourth entry is SFXPtrs, one pointer an effect from
 * $B5. Not found (another ROM): no IDs, and every effect gets the plain polish. */
#define SFX_FIRST 0xB5
#define SFX_COUNT 0x43
static uint32_t sfx_voices[SFX_COUNT];
static int sfx_voices_read;
static void sfx_voices_table(void) {
    sfx_voices_read = 1;
    uint32_t at = RA(0xD1A6Cu);                   /* (the same table, elsewhere, in the Japanese cartridge) */
    if (!m68k_rom || !at || m68k_rom_size < at + 4) return;
    const uint8_t *r = m68k_rom;
    uint32_t tbl = (uint32_t)r[at] << 24 | (uint32_t)r[at + 1] << 16 | (uint32_t)r[at + 2] << 8 | r[at + 3];
    if (tbl + SFX_COUNT * 4 > m68k_rom_size) return;
    for (int i = 0; i < SFX_COUNT; i++) {
        const uint8_t *e = r + tbl + i * 4;
        uint32_t base = (uint32_t)e[0] << 24 | (uint32_t)e[1] << 16 | (uint32_t)e[2] << 8 | e[3];
        if (base + 2 > m68k_rom_size) { memset(sfx_voices, 0, sizeof sfx_voices); return; }
        sfx_voices[i] = base + (uint32_t)(r[base] << 8 | r[base + 1]);
    }
}

static uint8_t track_effect(unsigned a) {
    uint32_t v = (uint32_t)m68k_ram[a + 0x21] << 16 | (uint32_t)m68k_ram[a + 0x22] << 8 | m68k_ram[a + 0x23];
    for (int i = 0; i < SFX_COUNT; i++)
        if (sfx_voices[i] && sfx_voices[i] == v) return (uint8_t)(SFX_FIRST + i);
    return 0xFF;
}

/* the game's own effects on Algol (Settings > Sound > Sound effects > Algol; sfx.h, algol2.h) */
static int effects_on_algol(void) { return sfx_algol(); }

static void effect_channels(void) {
    static int told;
    unsigned fm = 0, psg = 0;
    uint8_t fm_id[6] = {0}, psg_id[4] = {0};
    int on = effects_on_algol();
    if (on && !sfx_voices_read) sfx_voices_table();
    for (int i = 0; i < 9; i++) {
        unsigned a = 0x5220u + (unsigned)i * 0x30u;
        uint8_t flags = m68k_ram[a], chn = m68k_ram[a + 1];
        if (!(flags & 0x80)) continue;
        if (chn & 0x80) {
            psg |= 1u << (chn >> 5 & 3);
            if (on) psg_id[chn >> 5 & 3] = track_effect(a);
        } else if ((chn & 3) < 3) {
            int c = (chn & 3) + 3 * (chn >> 2 & 1);
            fm |= 1u << c;
            if (on) fm_id[c] = track_effect(a);
        }
    }
    fx_fm = fm;
    fx_psg = psg;
    if (on || told) algol2_fx_tracks(fm_id, psg_id);     /* (once more when switched off: the channels are the song's again) */
    told = on;
}

static int driver_held;
void sound_driver_hold(int on) { driver_held = on; }

int psiv_sound_tick(void) {
    if (driver_held) return 0;
    sound_ticks++;
    if (algol_enabled()) algol_driver_tick();
    music_tick();
    effect_channels();
    return 1;
}

static void psg_write(uint8_t v, int from_z80) {
    if (write_log)
        fprintf(write_log, "%llu %spsg %02X %llu\n", (unsigned long long)(total_samples + (uint64_t)nsamples),
                from_z80 ? "z" : "", v, (unsigned long long)sound_ticks);
    algol_psg_write(v);
    if (v & 0x80) {
        psg.latch = (v >> 4) & 7;
        int ch = psg.latch >> 1;
        if (psg.latch & 1) psg.vol[ch] = v & 0x0F;
        else if (ch < 3) psg.period[ch] = (uint16_t)((psg.period[ch] & 0x3F0) | (v & 0x0F));
        else { psg.noise = v & 7; psg.lfsr = 0x8000; }
    } else {
        int ch = psg.latch >> 1;
        if (psg.latch & 1) psg.vol[ch] = v & 0x0F;
        else if (ch < 3) psg.period[ch] = (uint16_t)((psg.period[ch] & 0x0F) | (v & 0x3F) << 4);
        else { psg.noise = v & 7; psg.lfsr = 0x8000; }
    }
}

void sound_psg_write(uint8_t v) { psg_write(v, 0); }

static void psg_clock(void) {
    for (int ch = 0; ch < 3; ch++) {
        if (--psg.count[ch] <= 0) {
            psg.count[ch] = (int16_t)(psg.period[ch] ? psg.period[ch] : 1);
            psg.out[ch] ^= 1;
            if (psg.period[ch] <= 1) psg.out[ch] = 1;      /* period 0/1: held high (used for samples) */
        }
    }
    if (--psg.count[3] <= 0) {
        static const int16_t rate[3] = {0x10, 0x20, 0x40};
        psg.count[3] = (psg.noise & 3) == 3 ? (int16_t)(psg.period[2] ? psg.period[2] : 1) : rate[psg.noise & 3];
        psg.out[3] ^= 1;
        if (psg.out[3]) {                                  /* shift on each rising edge */
            unsigned fb = (psg.noise & 4) ? ((psg.lfsr ^ (psg.lfsr >> 3)) & 1)   /* white: taps 0 and 3 */
                                          : (psg.lfsr & 1);                       /* periodic */
            psg.lfsr = (uint16_t)((psg.lfsr >> 1) | (fb << 15));
        }
    }
}

/* the channels in `mask` (bit 3 = noise) */
static int32_t psg_level(unsigned mask) {
    int32_t s = 0;
    for (int ch = 0; ch < 3; ch++)
        if (mask >> ch & 1) s += psg.out[ch] ? psg_volume[psg.vol[ch]] : -psg_volume[psg.vol[ch]];
    if (mask >> 3 & 1) s += (psg.lfsr & 1) ? psg_volume[psg.vol[3]] : -psg_volume[psg.vol[3]];
    return s;
}

/* ------------------------------------------------------------------ Z80 bus */
static uint8_t z80_mem_read(uint16_t a) {
    if (a < 0x4000) return z80_ram[a & 0x1FFF];
    if (a < 0x6000) return ym_read_status();
    if (a >= 0x8000) return rd8(bank << 15 | (a & 0x7FFF));   /* 32 KB window into 68000 space */
    return 0xFF;
}

static void ym_logged_write(int port, uint8_t v, int from_z80) {
    static uint8_t addr[2];                /* one chip: the address latch is shared by both CPUs */
    if (!(port & 1)) addr[port >> 1] = v;
    else {
        if (write_log)
            fprintf(write_log, "%llu %sym%d %02X %02X %llu\n", (unsigned long long)(total_samples + (uint64_t)nsamples),
                    from_z80 ? "z" : "", port >> 1, addr[port >> 1], v, (unsigned long long)sound_ticks);
        if (addr[port >> 1] != 0x2A) algol_ym_write(port >> 1, addr[port >> 1], v);   /* Algol tracks the registers */
    }
    ym_write(port, v);
}

static void z80_mem_write(uint16_t a, uint8_t v) {
    if (a < 0x4000) { z80_ram[a & 0x1FFF] = v; return; }
    if (a < 0x6000) { ym_logged_write(a & 3, v, 1); return; }
    if (a < 0x6100) { bank = (bank >> 1 | (uint32_t)(v & 1) << 8) & 0x1FF; return; }
    if (a == 0x7F11) { psg_write(v, 1); return; }
    if (a >= 0x8000) wr8(bank << 15 | (a & 0x7FFF), v);
}

static void z80_step(void) {
    if (irq_cycles > 0) { pins |= Z80_INT; irq_cycles--; } else pins &= ~Z80_INT;
    pins = z80_tick(&z80, pins);
    if (pins & Z80_MREQ) {
        uint16_t a = Z80_GET_ADDR(pins);
        /* Z80_SET_DATA expands to a braced block: keep the braces */
        if (pins & Z80_RD) {
            Z80_SET_DATA(pins, z80_mem_read(a));
        } else if (pins & Z80_WR) {
            z80_mem_write(a, Z80_GET_DATA(pins));
        }
    } else if (pins & Z80_IORQ) {
        if ((pins & Z80_M1) || (pins & Z80_RD)) {           /* no I/O devices; IM1 */
            Z80_SET_DATA(pins, 0xFF);
        }
    }
}

/* advance everything by n Z80 cycles */
static void advance(double n) {
    int run_z80 = !reset_held && !busreq;
    double end = frame_pos + n;
    while (frame_pos + 1 <= end) {
        if (run_z80) z80_step();
        frame_pos += 1;
        sample_phase += 1;
        if (sample_phase >= CYCLES_PER_SAMPLE) {
            sample_phase -= CYCLES_PER_SAMPLE;
            int32_t l, r, p = 0;
            int ticks = 0;
            static int solo_read;
            static unsigned solo = 0xFFF;                  /* PSIV_CHANNELS: see algol.c */
            if (!solo_read) { const char *e = getenv("PSIV_CHANNELS"); if (e && *e) solo = (unsigned)strtoul(e, NULL, 16); solo_read = 1; }
            int custom = music_active();                   /* your own file plays the music (music.h) */
            int xfx = effects_on_algol();                  /* the effects' channels are Algol's, not the chips' */
            unsigned psg_mask = custom ? music_fx_psg() : algol_enabled() ? algol_psg_effects() : (solo >> 6 & 0xF);
            if (xfx && (custom || algol_enabled())) psg_mask = 0;
            /* Settings > Sound: the music and the effects at their own levels
             * (mixbus.h). Your file and Algol are music apart from the chips;
             * on the original chips the channels the effects hold are split
             * from the song's. All at 1: the sum exactly as it always was */
            float gm = mixbus_music(), ge = mixbus_effects();
            int split = !custom && !algol_enabled() && (gm != 1.0f || ge != 1.0f || xfx) && (solo & 0x43F) == 0x43F;
            int32_t pf = 0;
            for (psg_phase += PSG_PER_SAMPLE; psg_phase >= 1; psg_phase -= 1, ticks++) {
                psg_clock();
                if (split) {
                    p += psg_level(psg_mask & ~fx_psg);
                    pf += psg_level(psg_mask & fx_psg);
                } else {
                    p += psg_level(psg_mask);
                }
            }
            if (ticks) { p /= ticks; pf /= ticks; }
            /* master gain: the loudest song peaks near 11,500 raw; x2.25 puts it
             * around -2 dBFS with headroom for effects over music. Summed in
             * float, unclipped: the mix bus (mixbus.c) makes the 16-bit output */
            float fl, fr;
            if (custom) {
                /* your file in place of the song; the chips play the effects */
                float ml, mr;
                ym_generate_mask(&l, &r, music_fx_fm());
                music_render(&ml, &mr);
                if (xfx) {                                  /* ... or Algol does (the chip still runs: its timers) */
                    float el, er;
                    algol2_render_split(NULL, NULL, &el, &er, music_fx_fm(), music_fx_psg(), 0, 1);
                    fl = el * ge + ml * gm;
                    fr = er * ge + mr * gm;
                } else {
                    fl = (float)((l + p) * 9 / 4) * ge + ml * gm;
                    fr = (float)((r + p) * 9 / 4) * ge + mr * gm;
                }
            } else if (algol_enabled()) {
                /* the music on Algol; the original chips only for the
                 * channels a sound effect holds */
                float ml, mr;
                ym_generate_mask(&l, &r, algol_fm_effects());
                if (xfx) {                                  /* ... or Algol plays those too, in a mix of their own */
                    float el, er;
                    if (algol_version() == 2) {
                        algol2_render_split(&ml, &mr, &el, &er, algol_fm_effects(), algol_psg_effects(), 1, 1);
                    } else {
                        algol_render(&ml, &mr);
                        algol2_render_split(NULL, NULL, &el, &er, algol_fm_effects(), algol_psg_effects(), 0, 1);
                    }
                    fl = el * ge + ml * gm;
                    fr = er * ge + mr * gm;
                } else {
                    algol_render(&ml, &mr);
                    fl = (float)((l + p) * 9 / 4) * ge + ml * gm;
                    fr = (float)((r + p) * 9 / 4) * ge + mr * gm;
                }
            } else if (split) {
                /* the song's channels and the effects', each at its level */
                int32_t lf, rf;
                ym_generate_split(&l, &r, &lf, &rf, fx_fm);
                if (xfx) {                                  /* the song on the chips; the effects' channels on Algol */
                    float el, er;
                    algol2_render_split(NULL, NULL, &el, &er, fx_fm, fx_psg, 0, 1);
                    fl = (float)((l + p) * 9 / 4) * gm + el * ge;
                    fr = (float)((r + p) * 9 / 4) * gm + er * ge;
                } else {
                    fl = (float)((l + p) * 9 / 4) * gm + (float)((lf + pf) * 9 / 4) * ge;
                    fr = (float)((r + p) * 9 / 4) * gm + (float)((rf + pf) * 9 / 4) * ge;
                }
            } else {
                if ((solo & 0x43F) != 0x43F)
                    ym_generate_mask(&l, &r, (solo & 0x1F) | ((solo >> 5 | solo >> 10) & 1) << 5);   /* tuning: some channels */
                else
                    ym_generate(&l, &r);
                fl = (float)((l + p) * 9 / 4);                   /* whole numbers, exact in float */
                fr = (float)((r + p) * 9 / 4);
            }
            if (nsamples < MAX_SAMPLES) {
                buffer[nsamples * 2] = fl;
                buffer[nsamples * 2 + 1] = fr;
                nsamples++;
            }
        }
    }
}

/* ------------------------------------------------------------------ rewind */
#define STATE_FIELDS(F) F(z80) F(pins) F(z80_ram) F(busreq) F(reset_held) F(bank) F(frame_pos) \
    F(sample_phase) F(psg_phase) F(irq_cycles) F(nsamples) F(total_samples) F(psg) F(sound_ticks)

size_t sound_state_save(uint8_t *out) {
    size_t n = 0;
#define SAVE(x) if (out) memcpy(out + n, &(x), sizeof(x)); n += sizeof(x);
    STATE_FIELDS(SAVE)
#undef SAVE
    size_t fill = (size_t)nsamples * 2 * sizeof(float);         /* this frame's samples so far */
    if (out) memcpy(out + n, buffer, fill);
    n += fill;
    uint32_t ym = (uint32_t)ym_state_save(NULL);
    if (out) memcpy(out + n, &ym, sizeof ym);
    n += sizeof ym;
    if (out) ym_state_save(out + n);
    return n + ym;
}

size_t sound_state_load(const uint8_t *in) {
    size_t n = 0;
#define LOAD(x) memcpy(&(x), in + n, sizeof(x)); n += sizeof(x);
    STATE_FIELDS(LOAD)
#undef LOAD
    if (nsamples < 0 || nsamples > MAX_SAMPLES) nsamples = 0;
    size_t fill = (size_t)nsamples * 2 * sizeof(float);
    memcpy(buffer, in + n, fill);
    n += fill;
    uint32_t ym;
    memcpy(&ym, in + n, sizeof ym);
    n += sizeof ym;
    ym_state_load(in + n, ym);
    return n + ym;
}

/* ------------------------------------------------------------------ 68000 side */
void sound_init(void) {
    memset(z80_ram, 0, sizeof z80_ram);
    pins = z80_init(&z80);
    busreq = 0;
    reset_held = 1;
    bank = 0;
    frame_pos = sample_phase = psg_phase = 0;
    nsamples = 0;
    ym_init();
    psg_init();
    algol_reset();
    music_reset();
}

uint8_t sound_68k_read(uint32_t a) {
    a &= 0xFFFF;
    if (a < 0x4000) return z80_ram[a & 0x1FFF];
    if (a < 0x6000) return ym_read_status();
    return 0xFF;
}

void sound_68k_write(uint32_t a, uint8_t v) {
    a &= 0xFFFF;
    if (a < 0x4000) {
        /* $1F00-$1F0F: the DAC driver's mailbox (sample, pitch, volume, pan) */
        if (write_log && (a & 0x1FF0) == 0x1F00)
            fprintf(write_log, "%llu zram %04X %02X %llu\n", (unsigned long long)(total_samples + (uint64_t)nsamples),
                    a & 0x1FFF, v, (unsigned long long)sound_ticks);
        z80_ram[a & 0x1FFF] = v;
        /* a drum: the sample number (its pitch, volume and pan are already in place) */
        if ((a & 0x1FFF) == 0x1F00 && v && v < 0x80 && algol_enabled())
            algol_dac_hit(v, z80_ram[0x1F02], (z80_ram[0x1F01] & 0x80) ? z80_ram[0x1F03] : 16, z80_ram[0x1F04]);
        else if ((a & 0x1FFF) == 0x1F00 && !v && algol_enabled())
            algol_dac_stop();                          /* a rest in the drum track: the sample stops */
        return;
    }
    if (a < 0x6000) { ym_logged_write(a & 3, v, 0); return; }
    if (a < 0x6100) { bank = (bank >> 1 | (uint32_t)(v & 1) << 8) & 0x1FF; return; }
}

uint16_t sound_busreq_read(void) {
    /* bit 0 clear = the 68000 has the bus (granted at once here) */
    return busreq && !reset_held ? 0x0000 : 0x0100;
}

void sound_busreq_write(uint16_t v) {
    int want = (v & 0x100) != 0;
    if (busreq && !want) {
        busreq = 0;
        advance(RELEASE_CYCLES);        /* the Z80 runs while the 68000 waits to retry */
    }
    busreq = want;
}

void sound_reset_write(uint16_t v) {
    int hold = !(v & 0x100);
    if (reset_held && !hold) pins = z80_reset(&z80);
    reset_held = hold;
}

int sound_end_frame(const float **out) {
    irq_cycles = VINT_IRQ_CYCLES;       /* the VDP raises the Z80 interrupt at vertical blank */
    if (frame_pos < FRAME_CYCLES) advance(FRAME_CYCLES - frame_pos);
    frame_pos -= FRAME_CYCLES;
    *out = buffer;
    int n = nsamples;
    total_samples += (uint64_t)n;
    nsamples = 0;
    return n;
}

void sound_set_log(FILE *f) { write_log = f; }
