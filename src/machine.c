/* Taito Z boards: memory maps, interrupts, I/O chips. BSD-3-Clause, see LICENSE.
 * Behaviour follows MAME's taito_z.cpp and taitoio.cpp (BSD-3-Clause); see NOTICE.md. */
#include "tz.h"
#include <string.h>
#include <stdio.h>

tz_machine *g_tz;
static void (*line_cb)(tz_machine *m, int line);
void tz_set_line_callback(void (*cb)(tz_machine *m, int line)) { line_cb = cb; }

/* ---------------- interrupts ---------------- */
void tz_irq_acked(int cpu, int level) { g_tz->irq_lines[cpu] &= (u8)~(1 << level); }
int tz_irq_level(int cpu)
{
    u8 l = g_tz->irq_lines[cpu];
    for (int i = 7; i > 0; i--) if (l & (1 << i)) return i;
    return 0;
}
static void irq_set(tz_machine *m, int cpu, int level) { m->irq_lines[cpu] |= (u8)(1 << level); tz_cpu68k_irq_changed(cpu); }
static void irq_clear(tz_machine *m, int cpu, int level) { m->irq_lines[cpu] &= (u8)~(1 << level); tz_cpu68k_irq_changed(cpu); }

static void cpua_ctrl_w(tz_machine *m, u16 d, bool hi_only)
{
    if (hi_only) d >>= 8;
    m->cpua_ctrl = (u8)d;
    bool run = d & 1;
    if (run && !m->sub_running) tz_cpu68k_reset(1);
    m->sub_running = run;
}

/* ---------------- I/O ---------------- */
static u8 ioc_port_r(tz_machine *m, int port)
{
    switch (port) {
    case 0: return m->dswa;
    case 1: return m->dswb;
    case 2: return m->in0;
    case 3: return m->in1;
    case 4: return m->ioc_regs[4];
    case 7: return m->in2;
    }
    return 0xff;
}
static u8 chasehq_ioc_r(tz_machine *m)
{
    u16 steer = (u16)(0xff80 + m->steer);
    switch (m->ioc_port) {
    case 0x08: case 0x09: case 0x0a: case 0x0b: return 0xff;
    case 0x0c: return steer & 0xff;
    case 0x0d: return steer >> 8;
    }
    return ioc_port_r(m, m->ioc_port);
}
static u8 adc_r(tz_machine *m)
{
    if (m->game == TZ_SPACEGUN) irq_clear(m, 1, 5); else
    irq_clear(m, 0, 6);                /* reading the data clears the end-of-conversion flip-flop */
    return m->adc_value;
}
static void adc_start(tz_machine *m, int ch) { m->adc_channel = (s8)(ch & 7); m->adc_eoc_in = 2; }
static void adc_line(tz_machine *m)
{
    if (m->adc_eoc_in > 0 && --m->adc_eoc_in == 0) {
        if (m->game == TZ_SPACEGUN) { m->adc_value = m->adc_channel < 4 ? m->gun[m->adc_channel] : 0xff; irq_set(m, 1, 5); return; }
        switch (m->adc_channel) {
        case 0: m->adc_value = m->stick_x; break;
        case 1: m->adc_value = m->stick_y; break;
        default: m->adc_value = 0x80; break;           /* stick adjust "variable registers" */
        }
        irq_set(m, 0, 6);
    }
}

/* ---------------- palette ---------------- */
static void pcr_w(tz_machine *m, int off, u16 d)
{
    if (off == 0) m->pcr_addr = d & 0xfff;
    else if (off == 1) m->pal[m->pcr_addr] = d;
}

/* ---------------- 68000 memory ---------------- */
#define W(arr, a) (arr)[((a) >> 1) & (sizeof(arr) / 2 - 1)]
static inline u16 rom16(const u8 *p, u32 size, u32 a) { a &= ~1u; return a < size ? (u16)(p[a] << 8 | p[a + 1]) : 0xffff; }

static u16 rd16_chasehq_a(tz_machine *m, u32 a)
{
    if (a < 0x80000) return rom16(m->rom->main, m->rom->main_size, a);
    switch (a >> 16) {
    case 0x10:
        if (a >= 0x108000 && a < 0x10c000) return W(m->share, a - 0x108000);
        return W(m->ram_a, a - 0x100000);
    case 0x40:
        if (a < 0x400002) return chasehq_ioc_r(m);
        if (a < 0x400004) { m->watchdog = 0; return 0; }
        return 0xffff;
    case 0x82:
        if (a == 0x820002) return tz_syt_master_r(m);
        return 0;
    case 0xa0: return (a & 7) == 2 ? m->pal[m->pcr_addr] : 0xff;
    case 0xc0: return W(m->scn_ram, a - 0xc00000);
    case 0xc2: return m->scn_ctrl[(a >> 1) & 7];
    case 0xd0: return a < 0xd00800 ? W(m->spriteram, a - 0xd00000) : 0;
    case 0xe0:
        if (a < 0xe00400) { u32 o = (a - 0xe00000) >> 1; if (o == 0) return (u16)(m->frame * 37 & 0xff); if (o == 0x101) return 0x55; }
        return 0;
    }
    return 0;
}
static void wr16_chasehq_a(tz_machine *m, u32 a, u16 d, u16 mask)
{
    switch (a >> 16) {
    case 0x10:
        if (a >= 0x108000 && a < 0x10c000) { u16 *p = &W(m->share, a - 0x108000); *p = (*p & ~mask) | (d & mask); return; }
        { u16 *p = &W(m->ram_a, a - 0x100000); *p = (*p & ~mask) | (d & mask); return; }
    case 0x40:
        if (a < 0x400002) { if (mask & 0xff) { if (m->ioc_port < 8) m->ioc_regs[m->ioc_port] = (u8)d; } return; }
        if (a < 0x400004) { if (mask & 0xff) m->ioc_port = (u8)d; return; }
        return;
    case 0x80: if (a < 0x800002) cpua_ctrl_w(m, d, mask == 0xff00); return;
    case 0x82:
        if (!(mask & 0xff)) return;
        if (a == 0x820000) tz_syt_master_port_w(m, (u8)d);
        else if (a == 0x820002) tz_syt_master_comm_w(m, (u8)d);
        return;
    case 0xa0: if (a < 0xa00008) pcr_w(m, (a >> 1) & 3, d); return;
    case 0xc0: { u16 *p = &W(m->scn_ram, a - 0xc00000); *p = (*p & ~mask) | (d & mask); return; }
    case 0xc2: { u16 *p = &m->scn_ctrl[(a >> 1) & 7]; *p = (*p & ~mask) | (d & mask); return; }
    case 0xd0: if (a < 0xd00800) { u16 *p = &W(m->spriteram, a - 0xd00000); *p = (*p & ~mask) | (d & mask); } return;
    }
}

static u16 rd16_nightstr_a(tz_machine *m, u32 a)
{
    if (a < 0x80000) return rom16(m->rom->main, m->rom->main_size, a);
    switch (a >> 16) {
    case 0x10: return W(m->ram_a, a - 0x100000);
    case 0x11: return a < 0x114000 ? W(m->share, a - 0x110000) : 0;
    case 0x40: if (a < 0x400010) return ioc_port_r(m, (a >> 1) & 7) | 0xff00; return 0xffff;
    case 0x82: if (a == 0x820002) return tz_syt_master_r(m); return 0;
    case 0xa0: return (a & 7) == 2 ? m->pal[m->pcr_addr] : 0xff;
    case 0xc0: return W(m->scn_ram, a - 0xc00000);
    case 0xc2: return m->scn_ctrl[(a >> 1) & 7];
    case 0xd0: return a < 0xd00800 ? W(m->spriteram, a - 0xd00000) : 0;
    case 0xe4: if (a < 0xe40010) return adc_r(m); return 0;
    }
    return 0;
}
static void wr16_nightstr_a(tz_machine *m, u32 a, u16 d, u16 mask)
{
    switch (a >> 16) {
    case 0x10: { u16 *p = &W(m->ram_a, a - 0x100000); *p = (*p & ~mask) | (d & mask); return; }
    case 0x11: if (a < 0x114000) { u16 *p = &W(m->share, a - 0x110000); *p = (*p & ~mask) | (d & mask); } return;
    case 0x40: if (a < 0x400010 && (mask & 0xff)) m->ioc_regs[(a >> 1) & 7] = (u8)d; return;
    case 0x80: if (a < 0x800002) cpua_ctrl_w(m, d, mask == 0xff00); return;
    case 0x82:
        if (!(mask & 0xff)) return;
        if (a == 0x820000) tz_syt_master_port_w(m, (u8)d);
        else if (a == 0x820002) tz_syt_master_comm_w(m, (u8)d);
        return;
    case 0xa0: if (a < 0xa00008) pcr_w(m, (a >> 1) & 3, d); return;
    case 0xc0: { u16 *p = &W(m->scn_ram, a - 0xc00000); *p = (*p & ~mask) | (d & mask); return; }
    case 0xc2: { u16 *p = &m->scn_ctrl[(a >> 1) & 7]; *p = (*p & ~mask) | (d & mask); return; }
    case 0xd0: if (a < 0xd00800) { u16 *p = &W(m->spriteram, a - 0xd00000); *p = (*p & ~mask) | (d & mask); } return;
    case 0xe4: if (a < 0xe40010) adc_start(m, (a >> 1) & 7); return;
    }
}

static u16 rd16_sci_a(tz_machine *m, u32 a)
{
    if (a < 0x80000) return rom16(m->rom->main, m->rom->main_size, a);
    switch (a >> 16) {
    case 0x10:
        if (a >= 0x108000 && a < 0x10c000) return W(m->share, a - 0x108000);
        return W(m->ram_a, a - 0x100000);
    case 0x20:
        if (a < 0x200010) return ioc_port_r(m, (a >> 1) & 7) | 0xff00;
        if (a < 0x200020) { u16 steer = (u16)(0xff80 + m->steer); int o = (a - 0x200010) >> 1; return o == 4 ? (steer & 0xff) : o == 5 ? steer >> 8 : 0xff; }
        return 0xffff;
    case 0x42: if (a == 0x420002) return tz_syt_master_r(m); return 0;
    case 0x80: return a < 0x802000 ? m->pal[(a >> 1) & 0xfff] : 0;
    case 0xa0: return W(m->scn_ram, a - 0xa00000);
    case 0xa2: return m->scn_ctrl[(a >> 1) & 7];
    case 0xc0:
        if (a < 0xc04000) return W(m->spriteram, a - 0xc00000);
        if ((a & ~1u) == 0xc08000) return (u16)(m->sci_spriteframe << 8);
        return 0;
    }
    return 0;
}
static void wr16_sci_a(tz_machine *m, u32 a, u16 d, u16 mask)
{
    switch (a >> 16) {
    case 0x10:
        if (a >= 0x108000 && a < 0x10c000) { u16 *p = &W(m->share, a - 0x108000); *p = (*p & ~mask) | (d & mask); return; }
        { u16 *p = &W(m->ram_a, a - 0x100000); *p = (*p & ~mask) | (d & mask); return; }
    case 0x20: if (a < 0x200010 && (mask & 0xff)) m->ioc_regs[(a >> 1) & 7] = (u8)d; return;
    case 0x40: if (a < 0x400002) cpua_ctrl_w(m, d, mask == 0xff00); return;
    case 0x42:
        if (!(mask & 0xff)) return;
        if (a == 0x420000) tz_syt_master_port_w(m, (u8)d);
        else if (a == 0x420002) tz_syt_master_comm_w(m, (u8)d);
        return;
    case 0x80: if (a < 0x802000) { u16 *p = &m->pal[(a >> 1) & 0xfff]; *p = (*p & ~mask) | (d & mask); } return;
    case 0xa0: { u16 *p = &W(m->scn_ram, a - 0xa00000); *p = (*p & ~mask) | (d & mask); return; }
    case 0xa2: { u16 *p = &m->scn_ctrl[(a >> 1) & 7]; *p = (*p & ~mask) | (d & mask); return; }
    case 0xc0:
        if (a < 0xc04000) { u16 *p = &W(m->spriteram, a - 0xc00000); *p = (*p & ~mask) | (d & mask); return; }
        if ((a & ~1u) == 0xc08000 && (mask & 0xff00)) m->sci_spriteframe = (u8)(d >> 8);
        return;
    }
}

/* ---------------- Space Gun ---------------- */
/* 93C46 serial EEPROM in 16-bit mode (64 words), as MAME's eeprom_serial_93cxx: 1 start bit, 2 command bits, 6 address bits */
enum { EE_RESET, EE_START, EE_CMD, EE_READ, EE_DATA, EE_DONE };
static void ee_event(tz_machine *m, int ev)        /* ev: 0 cs rising, 1 cs falling, 2 clk rising, 3 clk falling */
{
    if (ev == 1) { m->ee_state = EE_RESET; return; }
    switch (m->ee_state) {
    case EE_RESET: if (ev == 0) m->ee_state = EE_START; break;
    case EE_START: if (ev == 2 && m->ee_di) { m->ee_accum = 0; m->ee_bits = 0; m->ee_state = EE_CMD; } break;
    case EE_CMD:
        if (ev != 2) break;
        m->ee_accum = m->ee_accum << 1 | m->ee_di;
        if (++m->ee_bits < 8) break;
        m->ee_bits = 0; m->ee_addr = m->ee_accum & 63;
        switch ((m->ee_accum >> 6) & 3) {
        case 2: m->ee_shift = 0; m->ee_state = EE_READ; break;                                  /* READ */
        case 1: m->ee_shift = 0; m->ee_state = EE_DATA; break;                                  /* WRITE */
        case 3: if (m->ee_locked) { m->ee_state = EE_RESET; break; } m->ee[m->ee_addr] = 0xffff; m->ee_dirty = 1; m->ee_state = EE_DONE; break;   /* ERASE */
        default:
            switch ((m->ee_accum >> 4) & 3) {
            case 0: m->ee_locked = 1; m->ee_state = EE_RESET; break;                            /* EWDS */
            case 3: m->ee_locked = 0; m->ee_state = EE_RESET; break;                            /* EWEN */
            case 1: m->ee_shift = 0; m->ee_addr = -1; m->ee_state = EE_DATA; break;            /* WRAL */
            case 2: if (!m->ee_locked) { for (int i = 0; i < 64; i++) m->ee[i] = 0xffff; m->ee_dirty = 1; } m->ee_state = EE_DONE; break;   /* ERAL */
            }
        }
        break;
    case EE_READ:
        if (ev != 2) break;
        { int b = m->ee_bits++;
          if (b % 16 == 0) m->ee_shift = (u32)m->ee[(m->ee_addr + b / 16) & 63] << 16;
          else m->ee_shift = m->ee_shift << 1 | 1; }
        break;
    case EE_DATA:
        if (ev != 2) break;
        m->ee_shift = m->ee_shift << 1 | m->ee_di;
        if (++m->ee_bits < 16) break;
        if (!m->ee_locked) {
            if (m->ee_addr < 0) for (int i = 0; i < 64; i++) m->ee[i] = (u16)m->ee_shift;
            else m->ee[m->ee_addr] = (u16)m->ee_shift;
            m->ee_dirty = 1;
        }
        m->ee_state = EE_DONE; break;
    }
}
static int ee_do(tz_machine *m) { return m->ee_state == EE_READ ? (m->ee_shift >> 31) & 1 : 1; }
static void ee_write(tz_machine *m, u8 d)
{
    int cs = (d >> 4) & 1, clk = (d >> 5) & 1, di = (d >> 6) & 1;
    m->ee_di = (u8)di;                                  /* MAME writes CS, then CLK, then DI (EEPROMOUT bit order) */
    if (cs != m->ee_cs) { m->ee_cs = (u8)cs; ee_event(m, cs ? 0 : 1); }
    if (clk != m->ee_clk) { m->ee_clk = (u8)clk; ee_event(m, clk ? 2 : 3); }
}
static u8 nio_r(tz_machine *m, int port)
{
    switch (port) {
    case 0: return m->dswa;
    case 1: return m->dswb;
    case 2: return m->in0;
    case 3: return (u8)(ee_do(m) << 7);
    case 4: return m->nio_regs[4];
    case 7: return m->in2;
    }
    return 0;
}
static void nio_w(tz_machine *m, int port, u8 d)
{
    m->nio_regs[port] = d;
    if (port == 0) m->watchdog = 0;
    else if (port == 3) ee_write(m, d);
}
static u16 rd16_spacegun_a(tz_machine *m, u32 a)
{
    if (a < 0x80000) return rom16(m->rom->main, m->rom->main_size, a);
    switch (a >> 16) {
    case 0x30: return a >= 0x30c000 ? W(m->ram_a, a - 0x30c000) : 0;
    case 0x31: return W(m->share, a - 0x310000);
    case 0x50: return a < 0x500600 ? W(m->spriteram, a - 0x500000) : 0;
    case 0x90: return W(m->scn_ram, a - 0x900000);
    case 0x92: return a < 0x920010 ? m->scn_ctrl[(a >> 1) & 7] : 0;
    case 0xb0: return (a & 7) == 2 ? m->pal[m->pcr_addr] : 0;
    }
    return 0;
}
static void wr16_spacegun_a(tz_machine *m, u32 a, u16 d, u16 mask)
{
    u16 *p = NULL;
    switch (a >> 16) {
    case 0x30: if (a >= 0x30c000) p = &W(m->ram_a, a - 0x30c000); break;
    case 0x31: p = &W(m->share, a - 0x310000); break;
    case 0x50: if (a < 0x500600) p = &W(m->spriteram, a - 0x500000); break;
    case 0x90: p = &W(m->scn_ram, a - 0x900000); break;
    case 0x92: if (a < 0x920010) p = &m->scn_ctrl[(a >> 1) & 7]; break;
    case 0xb0: if (a < 0xb00008) pcr_w(m, (a >> 1) & 3, d); return;
    }
    if (p) *p = (*p & ~mask) | (d & mask);
}
static u16 rd16_spacegun_b(tz_machine *m, u32 a)
{
    switch (a >> 16) {
    case 0x20: return a >= 0x20c000 ? W(m->ram_b, a - 0x20c000) : 0;
    case 0x21: return W(m->share, a - 0x210000);
    case 0x80: return a < 0x800010 ? (u16)(0xff00 | nio_r(m, (a >> 1) & 7)) : 0;     /* (8-bit chip on a 16-bit bus) */
    case 0xc0: return a < 0xc00008 ? (u16)(0xff00 | tz_sound_ym_r(m, (a >> 1) & 3)) : 0;
    case 0xf0: return a < 0xf00010 ? (u16)(0xff00 | adc_r(m)) : 0;
    }
    return 0;
}
static void wr16_spacegun_b(tz_machine *m, u32 a, u16 d, u16 mask)
{
    u16 *p = NULL;
    switch (a >> 16) {
    case 0x20: if (a >= 0x20c000) p = &W(m->ram_b, a - 0x20c000); break;
    case 0x21: p = &W(m->share, a - 0x210000); break;
    case 0x80: if (a < 0x800010) nio_w(m, (a >> 1) & 7, (mask & 0xff) ? (u8)d : (u8)(d >> 8)); return;   /* cswidth 16: either half */
    case 0xc0: if (a < 0xc00008 && (mask & 0xff)) tz_sound_ym_w(m, (a >> 1) & 3, (u8)d); return;
    case 0xc2: if (a < 0xc20008 && (mask & 0xff)) tz_sound_pan_w(m, (a >> 1) & 3, (u8)d); return;
    case 0xe0: if (a < 0xe00002) m->recoil = (u8)(d & 3); return;
    case 0xf0: if (a < 0xf00010 && (mask & 0xff)) adc_start(m, (a >> 1) & 7); return;
    }
    if (p) *p = (*p & ~mask) | (d & mask);
}

/* sub CPU: ROM, RAM, shared RAM, road RAM */
static u16 rd16_b(tz_machine *m, u32 a)
{
    if (a < m->rom->sub_size) return rom16(m->rom->sub, m->rom->sub_size, a);
    switch (m->game) {
    case TZ_SPACEGUN: return rd16_spacegun_b(m, a);
    case TZ_CHASEHQ:
        if (a >= 0x100000 && a < 0x104000) return W(m->ram_b, a - 0x100000);
        if (a >= 0x108000 && a < 0x10c000) return W(m->share, a - 0x108000);
        if (a >= 0x800000 && a < 0x802000) return W(m->rod_ram, a - 0x800000);
        break;
    case TZ_NIGHTSTR:
        if (a >= 0x100000 && a < 0x104000) return W(m->ram_b, a - 0x100000);
        if (a >= 0x104000 && a < 0x108000) return W(m->share, a - 0x104000);
        if (a >= 0x800000 && a < 0x802000) return W(m->rod_ram, a - 0x800000);
        break;
    case TZ_SCI:
        if (a >= 0x200000 && a < 0x204000) return W(m->ram_b, a - 0x200000);
        if (a >= 0x208000 && a < 0x20c000) return W(m->share, a - 0x208000);
        if (a >= 0xa00000 && a < 0xa02000) return W(m->rod_ram, a - 0xa00000);
        break;
    }
    return 0;
}
static void wr16_b(tz_machine *m, u32 a, u16 d, u16 mask)
{
    u16 *p = NULL;
    switch (m->game) {
    case TZ_SPACEGUN: wr16_spacegun_b(m, a, d, mask); return;
    case TZ_CHASEHQ:
        if (a >= 0x100000 && a < 0x104000) p = &W(m->ram_b, a - 0x100000);
        else if (a >= 0x108000 && a < 0x10c000) p = &W(m->share, a - 0x108000);
        else if (a >= 0x800000 && a < 0x802000) p = &W(m->rod_ram, a - 0x800000);
        break;
    case TZ_NIGHTSTR:
        if (a >= 0x100000 && a < 0x104000) p = &W(m->ram_b, a - 0x100000);
        else if (a >= 0x104000 && a < 0x108000) p = &W(m->share, a - 0x104000);
        else if (a >= 0x800000 && a < 0x802000) p = &W(m->rod_ram, a - 0x800000);
        else if (a >= 0x200000 && a < 0x200002) { cpua_ctrl_w(m, d, mask == 0xff00); return; }
        break;
    case TZ_SCI:
        if (a >= 0x200000 && a < 0x204000) p = &W(m->ram_b, a - 0x200000);
        else if (a >= 0x208000 && a < 0x20c000) p = &W(m->share, a - 0x208000);
        else if (a >= 0xa00000 && a < 0xa02000) p = &W(m->rod_ram, a - 0xa00000);
        break;
    }
    if (p) *p = (*p & ~mask) | (d & mask);
}

static u16 rd16(int cpu, u32 a)
{
    tz_machine *m = g_tz; a &= 0xffffff;
    if (cpu) return rd16_b(m, a);
    switch (m->game) {
    case TZ_CHASEHQ: return rd16_chasehq_a(m, a);
    case TZ_NIGHTSTR: return rd16_nightstr_a(m, a);
    case TZ_SPACEGUN: return rd16_spacegun_a(m, a);
    default: return rd16_sci_a(m, a);
    }
}
static void wr16(int cpu, u32 a, u16 d, u16 mask)
{
    tz_machine *m = g_tz; a &= 0xffffff;
    if (cpu) { wr16_b(m, a, d, mask); return; }
    switch (m->game) {
    case TZ_CHASEHQ: wr16_chasehq_a(m, a, d, mask); break;
    case TZ_NIGHTSTR: wr16_nightstr_a(m, a, d, mask); break;
    case TZ_SPACEGUN: wr16_spacegun_a(m, a, d, mask); break;
    default: wr16_sci_a(m, a, d, mask); break;
    }
}

/* fast paths for program ROM and work RAM, the bulk of all accesses */
u16 tz_m68k_read16(int cpu, u32 a)
{
    a &= 0xffffff;
    const tz_roms *r = g_tz->rom;
    if (cpu == 0) { if (a < r->main_size) return (u16)(r->main[a] << 8 | r->main[a + 1]); }
    else if (a < r->sub_size) return (u16)(r->sub[a] << 8 | r->sub[a + 1]);
    return rd16(cpu, a);
}
u8 tz_m68k_read8(int cpu, u32 a)
{
    a &= 0xffffff;
    const tz_roms *r = g_tz->rom;
    if (cpu == 0) { if (a < r->main_size) return r->main[a]; }
    else if (a < r->sub_size) return r->sub[a];
    u16 v = rd16(cpu, a & ~1u);
    return (a & 1) ? (u8)v : (u8)(v >> 8);
}
void tz_m68k_write16(int cpu, u32 a, u16 d) { wr16(cpu, a & ~1u, d, 0xffff); }
void tz_m68k_write8(int cpu, u32 a, u8 d)
{
    if (a & 1) wr16(cpu, a & ~1u, d, 0x00ff);
    else wr16(cpu, a & ~1u, (u16)(d << 8), 0xff00);
}

/* ---------------- frame ---------------- */
void tz_machine_init(tz_machine *m, const tz_roms *r)
{
    memset(m, 0, sizeof *m);
    m->rom = r; m->game = r->game; g_tz = m;
    m->m68k_clock = m->game == TZ_SCI ? 16000000.0 : 12000000.0;
    double per_line = m->m68k_clock / (TZ_FPS * TZ_LINES);
    m->m68k_cycles_line = (int)per_line;
    m->m68k_frac = (int)((per_line - (int)per_line) * 65536);
    switch (m->game) {
    case TZ_CHASEHQ: m->dswa = 0xff; m->dswb = 0xff; m->in0 = 0xf3; m->in1 = 0xff; m->in2 = 0xff; break;
    case TZ_NIGHTSTR: m->dswa = 0xfe; m->dswb = 0xff; m->in0 = 0xff; m->in1 = 0xff; m->in2 = 0xff; break;
    case TZ_SCI: m->dswa = 0xfe; m->dswb = 0xff; m->in0 = 0xff; m->in1 = 0xff; m->in2 = 0xff; break;
    case TZ_SPACEGUN: m->dswa = 0xff; m->dswb = 0xff; m->in0 = 0xff; m->in1 = 0xff; m->in2 = 0xff; break;
    }
    m->gun[0] = m->gun[1] = m->gun[2] = m->gun[3] = 0x80;
    if (r->eeprom) for (int i = 0; i < 64; i++) m->ee[i] = (u16)(r->eeprom[i * 2] << 8 | r->eeprom[i * 2 + 1]);
    m->steer = 0x80; m->stick_x = m->stick_y = 0x80;
    tz_cpu68k_init();
    tz_sound_init(m);
}

void tz_machine_reset(tz_machine *m)
{
    g_tz = m;
    m->irq_lines[0] = m->irq_lines[1] = 0;
    m->cpua_ctrl = 0; m->sub_running = m->game == TZ_SPACEGUN;     /* Space Gun has no CPU control register: the sub runs from reset */
    tz_cpu68k_reset(0); tz_cpu68k_reset(1);
    m->ee_state = 0; m->ee_cs = m->ee_clk = m->ee_di = 0; m->ee_locked = 1; m->adc_eoc_in = 0;
    tz_sound_reset(m);
    m->frame = 0;
}

u64 (*tz_prof_clock)(void);        /* set to time the parts of a frame: [0] main 68000, [1] sub, [2] sound */
u64 tz_prof[4];
#define PROF(k, call) do { if (tz_prof_clock) { u64 t_ = tz_prof_clock(); call; tz_prof[k] += tz_prof_clock() - t_; } else call; } while (0)
void tz_run_frame(tz_machine *m)
{
    g_tz = m;
    for (int line = 0; line < TZ_LINES; line++) {
        m->line = line;
        if (line == TZ_VBLANK_LINE) {
            if (line_cb) line_cb(m, -1);            /* the picture is taken as vblank starts */
            irq_set(m, 0, 4);
            if (m->sub_running) irq_set(m, 1, 4);
            if (m->game == TZ_SCI) m->sci_int6 ^= 1;
        }
        /* S.C.I.: int6 on every other frame, about 200000 cycles after int4 (just before the next vblank) */
        if (m->game == TZ_SCI && m->sci_int6 && line == TZ_VBLANK_LINE - 1 && m->frame > 0) irq_set(m, 0, 6);
        if (line_cb && line < TZ_VBLANK_LINE) line_cb(m, line);
        m->m68k_acc += m->m68k_frac;
        int c = m->m68k_cycles_line + (m->m68k_acc >> 16); m->m68k_acc &= 0xffff;
        /* one slice a line each: the two 68000s talk through shared RAM; MAME syncs them at 3-6 kHz, this is 15.7 */
        PROF(0, tz_cpu68k_run(0, c)); if (m->sub_running) PROF(1, tz_cpu68k_run(1, c));
        if (m->game == TZ_NIGHTSTR || m->game == TZ_SPACEGUN) adc_line(m);
        PROF(2, tz_sound_run_line(m));
    }
    tz_sound_frame_end(m);
    m->frame++;
}
