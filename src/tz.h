/* Taito Z (Chase H.Q., Night Striker, S.C.I.) machine. BSD-3-Clause, see LICENSE.
 * Hardware behaviour follows MAME's taito_z, tc0100scn, tc0110pcr, tc0150rod, taitoio and taitosnd
 * (BSD-3-Clause, David Graves, Nicola Salmoria, Philip Bennett and others). See NOTICE.md. */
#ifndef TZ_H
#define TZ_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "z80.h"

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;

enum { TZ_CHASEHQ, TZ_NIGHTSTR, TZ_SCI, TZ_SPACEGUN, TZ_NGAMES };

#define TZ_LINES 262
#define TZ_VIS_W 320
#define TZ_VIS_H 240
#define TZ_VIS_Y0 16                 /* first visible line of the 262 */
#define TZ_VBLANK_LINE 256
#define TZ_PIXEL_CLOCK (26686000.0 / 4)
#define TZ_FPS (TZ_PIXEL_CLOCK / (424.0 * 262.0))     /* 60.055 Hz */
#define TZ_Z80_CLOCK 4000000.0
#define TZ_YM_CLOCK 8000000.0

typedef struct {
    int game;
    u8 *main;  u32 main_size;          /* 68000 programs, big-endian bytes */
    u8 *sub;   u32 sub_size;
    u8 *z80;   u32 z80_size;
    u8 *scn;   u32 scn_size;           /* TC0100SCN tiles, decoded: 64 bytes (one per pixel) a tile */
    u8 *scn_raw;                       /* (unused after decoding) */
    u8 *eeprom;                        /* Space Gun: the 93C46's factory contents, 128 bytes (big-endian words) */
    u8 *spr[2]; u32 spr_rows;          /* sprite rows, decoded: 16 pixels a row, one byte each (OBJ A, OBJ B) */
    u16 *road; u32 road_words;         /* TC0150ROD line graphics */
    u8 *road_px;                       /* the same, one byte a pixel: tile t, position x (0-0x7ff) at t << 11 | x */
    u16 *smap; u32 smap_words;         /* sprite map */
    u8 *adpcma; u32 adpcma_size;
    u8 *adpcmb; u32 adpcmb_size;
    u8 *scn_opaque;                    /* per 8x8 tile: 0 empty, 1 some, 2 solid */
    u8 *spr_opaque[2];                 /* per 16-pixel row of a chunk: bitmask of non-zero pixels? per chunk: 0 empty, 1 some, 2 solid */
} tz_roms;

typedef struct {
    u8 mainmode, submode, status, nmi_enabled;
    u8 slavedata[4], masterdata[4];
    u8 reset;                          /* sound CPU held in reset */
} tz_syt;

typedef struct tz_machine {
    const tz_roms *rom;
    int game;
    double m68k_clock;
    int m68k_cycles_line;              /* main CPUs' cycles a line, x 1 */
    int m68k_frac, m68k_acc;           /* fractional cycles per line, in 1/65536 */
    /* 68000 A */
    u16 ram_a[0x10000 / 2];            /* 0x100000-0x10ffff (chasehq/sci: 108000-10bfff is the shared block below) */
    u16 share[0x10000 / 2];            /* Space Gun shares 64 KB, the others 16 KB */
    u16 ram_b[0x4000 / 2];
    u16 scn_ram[0x10000 / 2];
    u16 scn_ctrl[8];
    u16 rod_ram[0x2000 / 2];
    u16 spriteram[0x4000 / 2];
    u16 pal[0x1000];                   /* TC0110PCR (or plain palette RAM on S.C.I.), xBGR 555 */
    u16 pcr_addr;
    u8 cpua_ctrl;
    u8 sci_spriteframe, sci_int6;
    /* I/O chips */
    u8 ioc_port, ioc_regs[8];
    u8 dswa, dswb, in0, in1, in2;
    u8 steer;                          /* 0x20..0xe0, 0x80 = centre */
    u8 stick_x, stick_y;               /* Night Striker: 0..0xff, 0x80 = centre */
    s8 adc_channel; s8 adc_eoc_in;     /* conversion in progress: lines left */
    u8 adc_value;
    /* Space Gun: TC0510NIO, two light guns through the ADC0809, 93C46 EEPROM (16-bit words) */
    u8 nio_regs[8];
    u8 gun[4];                         /* ADC channels 0-3: P1 x, P1 y, P2 x, P2 y */
    u8 recoil;
    u16 ee[64]; u8 ee_cs, ee_clk, ee_di, ee_state, ee_bits, ee_locked, ee_dirty; u32 ee_accum, ee_shift; int ee_addr;
    /* interrupts: bit n = level n pending (held until acknowledged) */
    u8 irq_lines[2];
    /* sound */
    z80 zc;
    u8 z80_ram[0x2000];
    u8 z80_bank;
    tz_syt syt;
    u8 pan[4];
    int z80_cycles_line_frac;          /* 4 MHz / line in 1/65536 */
    int z80_acc;
    /* misc */
    u32 frame;
    int line;
    bool sub_running;
    bool video_enabled;
    void *m68k_ctx[2];
    int cur_cpu;
    u32 watchdog;
} tz_machine;

extern tz_machine *g_tz;

/* roms.c */
bool tz_load_roms(tz_roms *r, int game, const char *zip_path, char *err, size_t errn);
const char *tz_game_name(int game);
int tz_game_from_name(const char *n);

/* machine.c */
void tz_machine_init(tz_machine *m, const tz_roms *r);
void tz_machine_reset(tz_machine *m);
void tz_run_frame(tz_machine *m);
void tz_set_line_callback(void (*cb)(tz_machine *m, int line));
void tz_sound_ym_w(tz_machine *m, int port, u8 d);         /* Space Gun: the sub 68000 writes the YM2610 itself */
u8 tz_sound_ym_r(tz_machine *m, int port);
void tz_sound_pan_w(tz_machine *m, int ch, u8 d);

/* cpu68k.c */
void tz_cpu68k_init(void);
void tz_cpu68k_reset(int cpu);
int  tz_cpu68k_run(int cpu, int cycles);
void tz_cpu68k_irq_changed(int cpu);
u32  tz_cpu68k_pc(int cpu);
void tz_cpu68k_dump(int cpu);

/* sound.c: the YM2610 is driven from a log of register writes made by the Z80 (on the main core). */
typedef struct { u32 at; u8 port, data; } tz_ymw;     /* at: Z80 cycle in the frame */
void tz_sound_init(tz_machine *m);
void tz_sound_reset(tz_machine *m);
void tz_sound_run_line(tz_machine *m);                  /* Z80 + timers for one line */
void tz_sound_frame_end(tz_machine *m);                 /* hands the frame's writes to the mixer */
void tz_mix_frame(void);                                /* the mixer: makes one frame of samples (core 2 on the 3DS) */
int  tz_sound_pull(s16 *out, int max);                  /* stereo samples at TZ_OUT_RATE */
void tz_sound_set_rate(double out_rate, double frame_samples);
u8   tz_syt_master_r(tz_machine *m);
void tz_syt_master_port_w(tz_machine *m, u8 d);
void tz_syt_master_comm_w(tz_machine *m, u8 d);

/* video.c (plain CPU renderer, for the Mac host and for checking pictures) */
void tz_video_render(tz_machine *m, u32 *out, int pitch);   /* 320x240 RGBA8 (0xAABBGGRR as little-endian bytes RGBA) */
u32 tz_rgb(u16 c);
int tz_road_line(tz_machine *m, int sy, u16 *out, int margin);   /* see video.c */
int tz_road_raw(tz_machine *m, int sy, int margin, const u16 **a, const u16 **b);
u16 tz_road_merge(u16 a, u16 b);
int tz_road_rgba(tz_machine *m, int sy, int margin, const u16 *pal, u16 *out, int *x0, int *x1);
int tz_road_width(tz_machine *m, int sy);
void tz_gear_icon(u32 *rgba16x40, bool low);   /* gear_icon.c */

#endif
