/* Taito Z sound board: Z80, TC0140SYT latch, YM2610 (ymfm). BSD-3-Clause, see LICENSE.
 * TC0140SYT behaviour follows MAME's taitosnd.cpp (BSD-3-Clause, Philip Bennett); see NOTICE.md.
 * The Z80 and the YM2610's timers and status run on the main core, line by line, with the 68000s. Every write to the
 * YM2610 (and to the pan registers) is logged with its time; the mixer replays a frame's log and makes the samples, on
 * core 2 on the 3DS, one frame behind. */
#include "tz.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

static float fm_gain = 1.0f, ssg_gain = 0.6f;     /* Space Gun: MAME routes the FM/ADPCM outputs at 8.0, the SSG at 0.75 */
void tz_ym_init(const u8 *a, u32 an, const u8 *b, u32 bn);
void tz_ym_ctl_reset(void);
void tz_ym_mix_reset(void);
void tz_ym_ctl_write(int port, u8 d);
u8   tz_ym_ctl_read(int port);
int  tz_ym_ctl_irq(void);
void tz_ym_ctl_advance(s32 clocks);
int tz_ym_ctl_will_fire(s32 clocks);
void tz_ym_mix_write(int port, u8 d);
void tz_ym_mix_generate(s32 *l, s32 *r, s32 *ssg);

enum { PORT01_FULL = 1, PORT23_FULL = 2, PORT01_FULL_MASTER = 4, PORT23_FULL_MASTER = 8 };

/* ---------------- TC0140SYT ---------------- */
static int z80_debt;                  /* how far the Z80 ran past the end of its last step */
/* the Z80 may be parked in its waiting loop (z80.c): bring it up to date before the 68000 changes what it sees */
static void z80_sync(tz_machine *m) { if (m->zc.parked) z80_debt = z80_unpark(&m->zc); }
static void update_nmi(tz_machine *m) { if ((m->syt.status & (PORT01_FULL | PORT23_FULL)) && m->syt.nmi_enabled) m->zc.nmi_pending = 1; }
/* the Z80's NMI is edge triggered: raised again by a new command while the line is held */
void tz_syt_master_port_w(tz_machine *m, u8 d) { m->syt.mainmode = d & 15; }
void tz_syt_master_comm_w(tz_machine *m, u8 d)
{
    tz_syt *s = &m->syt; d &= 15;
    z80_sync(m);
    switch (s->mainmode) {
    case 0: s->slavedata[s->mainmode++] = d; break;
    case 1: s->slavedata[s->mainmode++] = d; s->status |= PORT01_FULL; update_nmi(m); break;
    case 2: s->slavedata[s->mainmode++] = d; break;
    case 3: s->slavedata[s->mainmode++] = d; s->status |= PORT23_FULL; update_nmi(m); break;
    case 4:
        if (d && !s->reset) { s->reset = 1; }
        else if (!d && s->reset) { s->reset = 0; z80_reset(&m->zc); m->zc.read = m->zc.read; }
        break;
    }
}
u8 tz_syt_master_r(tz_machine *m)
{
    tz_syt *s = &m->syt; u8 r = 0;
    if (s->mainmode == 1 || s->mainmode == 3) z80_sync(m);
    switch (s->mainmode) {
    case 0: r = s->masterdata[s->mainmode++]; break;
    case 1: r = s->masterdata[s->mainmode++]; s->status &= ~PORT01_FULL_MASTER; break;
    case 2: r = s->masterdata[s->mainmode++]; break;
    case 3: r = s->masterdata[s->mainmode++]; s->status &= ~PORT23_FULL_MASTER; break;
    case 4: r = s->status; break;
    }
    return r;
}
static void syt_slave_port_w(tz_machine *m, u8 d) { m->syt.submode = d & 15; }
static void syt_slave_comm_w(tz_machine *m, u8 d)
{
    tz_syt *s = &m->syt; d &= 15;
    switch (s->submode) {
    case 0: s->masterdata[s->submode++] = d; break;
    case 1: s->masterdata[s->submode++] = d; s->status |= PORT01_FULL_MASTER; break;
    case 2: s->masterdata[s->submode++] = d; break;
    case 3: s->masterdata[s->submode++] = d; s->status |= PORT23_FULL_MASTER; break;
    case 5: s->nmi_enabled = 0; break;
    case 6: s->nmi_enabled = 1; update_nmi(m); break;
    }
}
static u8 syt_slave_comm_r(tz_machine *m)
{
    tz_syt *s = &m->syt; u8 r = 0;
    switch (s->submode) {
    case 0: r = s->slavedata[s->submode++]; break;
    case 1: r = s->slavedata[s->submode++]; s->status &= ~PORT01_FULL; break;
    case 2: r = s->slavedata[s->submode++]; break;
    case 3: r = s->slavedata[s->submode++]; s->status &= ~PORT23_FULL; break;
    case 4: r = s->status; break;
    }
    return r;
}

/* ---------------- write log ---------------- */
#define LOGMAX 16384
static tz_ymw logs[2][LOGMAX]; static int nlog[2]; static int filling;       /* logs[filling] is written by the Z80 */
static volatile int ready = -1;                                              /* the log the mixer takes next */
static u32 zt, z80_sig;                                                               /* Z80 cycle in the frame */
static u32 frame_no;
static void logw(u8 port, u8 d) {
#ifndef __3DS__
    { static FILE *f; static int init; if (!init) { init = 1; const char *e = getenv("TZ_YMLOG"); if (e) f = fopen(e, "w"); }
      if (f) fprintf(f, "%u %u %u %02x pc %04x\n", frame_no, zt, port, d, g_tz->zc.pc); }
#endif
 if (nlog[filling] < LOGMAX) logs[filling][nlog[filling]++] = (tz_ymw){ zt, port, d }; }

/* ---------------- Z80 memory ---------------- */
static void map_pages(tz_machine *m)
{
    z80 *z = &m->zc;
    for (int p = 0; p < 256; p++) { z->rpage[p] = NULL; z->wpage[p] = NULL; }
    for (int p = 0; p < 0x40; p++) if ((u32)p * 256 + 256 <= m->rom->z80_size) z->rpage[p] = m->rom->z80 + p * 256;
    for (int p = 0; p < 0x40; p++) { u32 o = ((u32)m->z80_bank * 0x4000 + p * 256) % m->rom->z80_size; if (o + 256 <= m->rom->z80_size) z->rpage[0x40 + p] = m->rom->z80 + o; }
    for (int p = 0; p < 0x20; p++) z->rpage[0xc0 + p] = z->wpage[0xc0 + p] = m->z80_ram + p * 256;
}
static u8 zrd(u16 a)
{
    tz_machine *m = g_tz;
    if (a < 0x4000) return a < m->rom->z80_size ? m->rom->z80[a] : 0xff;
    if (a < 0x8000) { u32 o = (u32)m->z80_bank * 0x4000 + (a - 0x4000); return m->rom->z80[o % m->rom->z80_size]; }
    if (a >= 0xc000 && a < 0xe000) return m->z80_ram[a - 0xc000];
    if (a >= 0xe000 && a <= 0xe003) return tz_ym_ctl_read(a & 3);
    if (a == 0xe201) { if (m->syt.submode < 4) m->zc.changes++; return syt_slave_comm_r(m); }
    return 0xff;
}
static void zwr_do(tz_machine *m, u16 a, u8 d);
static void zwr(u16 a, u8 d)          /* (the Z80's idle skip needs to know whether a write changed anything) */
{
    tz_machine *m = g_tz;
    if (a >= 0xe000 && a <= 0xe003) { m->zc.changes++; zwr_do(m, a, d); return; }
    tz_syt before = m->syt; u8 bank = m->z80_bank, pan[4]; memcpy(pan, m->pan, 4);
    zwr_do(m, a, d);
    if (bank != m->z80_bank || memcmp(&before, &m->syt, sizeof before) || memcmp(pan, m->pan, 4)) m->zc.changes++;
}
static void zwr_do(tz_machine *m, u16 a, u8 d)
{
    if (a >= 0xc000 && a < 0xe000) { m->z80_ram[a - 0xc000] = d; return; }
    if (a >= 0xe000 && a <= 0xe003) { tz_ym_ctl_write(a & 3, d); logw((u8)(a & 3), d); return; }
    if (a == 0xe200) { syt_slave_port_w(m, d); return; }
    if (a == 0xe201) { syt_slave_comm_w(m, d); return; }
    if (a >= 0xe400 && a <= 0xe403) { m->pan[a & 3] = d; logw((u8)(4 + (a & 3)), d); return; }
    if (a == 0xf200) { m->z80_bank = d & 7; map_pages(m); return; }
}
static u8 zin(u16 p) { (void)p; return 0xff; }
static void zout(u16 p, u8 d) { (void)p; (void)d; }

static int z80_line_frac, z80_acc;
void tz_sound_init(tz_machine *m)
{
    tz_ym_init(m->rom->adpcma, m->rom->adpcma_size, m->rom->adpcmb, m->rom->adpcmb_size);
    if (m->game == TZ_SPACEGUN) { fm_gain = 8.0f; ssg_gain = 0.75f; }
    double per_line = TZ_Z80_CLOCK / (TZ_FPS * TZ_LINES);
    z80_line_frac = (int)(per_line * 65536);
}
void tz_sound_reset(tz_machine *m)
{
    memset(&m->zc, 0, sizeof m->zc);
    m->zc.read = zrd; m->zc.write = zwr; m->zc.in = zin; m->zc.out = zout;
    z80_reset(&m->zc);
    memset(&m->syt, 0, sizeof m->syt);
    m->z80_bank = 0; m->pan[0] = m->pan[1] = m->pan[2] = m->pan[3] = 0xff; map_pages(m);
    m->zc.idle_pc = m->game == TZ_CHASEHQ ? 0x2a8 : m->game == TZ_NIGHTSTR ? 0x1ba : m->game == TZ_SCI ? 0x1b4 : 0;     /* the sound driver's main loop (DI; CALL 0068) */
#ifndef __3DS__
    if (getenv("TZ_NOZIDLE")) m->zc.idle_pc = 0;          /* checking that the skip changes nothing */
#endif
    tz_ym_ctl_reset();
    nlog[0] = nlog[1] = 0; zt = 0; z80_acc = 0; z80_debt = 0; z80_sig = 0;
    logw(0xff, 0);                       /* the mixer resets its chip too */
    if (!m->rom->z80) m->syt.reset = 1;  /* Space Gun: no Z80; the YM2610 runs on its own, written by the sub 68000 */
}
/* Space Gun: the sub 68000 at 0xc00000 (YM2610) and 0xc20000 (pan). The log's time is the line's, in Z80 cycles (4 MHz). */
void tz_sound_ym_w(tz_machine *m, int port, u8 d) { (void)m; tz_ym_ctl_write(port & 3, d); logw((u8)(port & 3), d); }
u8 tz_sound_ym_r(tz_machine *m, int port) { (void)m; return tz_ym_ctl_read(port & 3); }
void tz_sound_pan_w(tz_machine *m, int ch, u8 d) { m->pan[ch & 3] = d; logw((u8)(4 + (ch & 3)), d); }

void tz_sound_run_line(tz_machine *m)
{
    z80_acc += z80_line_frac;
    int cyc = z80_acc >> 16; z80_acc &= 0xffff;
    /* 4 steps a line: the timers' IRQ is seen within 16 us */
    for (int s = 0; s < 4; s++) {
        int c = cyc / 4 + (s < (cyc & 3));
        if (m->syt.reset) { zt += c; tz_ym_ctl_advance(c * 2); continue; }
        m->zc.irq_line = (u8)tz_ym_ctl_irq();
        /* what the Z80 can see from outside: when it changes, a parked waiting loop must wake (z80.c) */
        u32 sig = (u32)m->zc.irq_line | (u32)m->zc.nmi_pending << 1 | (u32)tz_ym_ctl_read(0) << 8 | (u32)m->syt.status << 16 | (u32)m->syt.submode << 24 | (u32)m->syt.nmi_enabled << 28;
        for (int i = 0; i < 4; i++) sig = sig * 31 + m->syt.masterdata[i] * 7 + m->syt.slavedata[i];
        if (sig != z80_sig) { z80_sig = sig; m->zc.ext_ver++; }
        int want = c - z80_debt;           /* the Z80 stops at an instruction's end: the overrun is taken from the next step */
        if (want > 0) z80_debt = z80_run(&m->zc, want) - want; else z80_debt = -want;
        zt += c;
        if (m->zc.parked && tz_ym_ctl_will_fire(c * 2)) z80_sync(m);      /* (a timer flag or IRQ is coming) */
        tz_ym_ctl_advance(c * 2);          /* the YM2610 runs at twice the Z80's clock */
    }
}

/* ---------------- mixer ---------------- */
#define YM_RATE (TZ_YM_CLOCK / 144.0)
#define RING 16384
static s16 ring[RING * 2]; static volatile int ring_w, ring_r;
static double out_rate = 48000, frame_out = 48000 / TZ_FPS, out_acc;
static double ym_acc;                    /* fractional YM samples per frame */
#define FIFO 8192
static float fl[FIFO], fr[FIFO]; static int fn; static double pos;
static u8 mpan[4] = { 0xff, 0xff, 0xff, 0xff };
static float vol = 1.0f;

void tz_sound_set_rate(double rate, double frame_samples) { out_rate = rate; frame_out = frame_samples; }
void tz_sound_frame_end(tz_machine *m)
{
    (void)m;
    ready = filling; filling ^= 1; nlog[filling] = 0; zt = 0; frame_no++;
}

static float ymbuf_l[2048], ymbuf_r[2048];
void tz_mix_frame(void)
{
    int k = ready; if (k < 0) return; ready = -1;
    /* YM samples for this frame */
    ym_acc += YM_RATE / TZ_FPS;
    int n = (int)ym_acc; ym_acc -= n; if (n > 2047) n = 2047;
    const tz_ymw *w = logs[k]; int nw = nlog[k], wi = 0;
    double z80_per_sample = TZ_Z80_CLOCK / YM_RATE;       /* 72 */
    for (int i = 0; i < n; i++) {
        u32 t = (u32)((i + 1) * z80_per_sample);
        while (wi < nw && w[wi].at < t) {
            const tz_ymw *e = &w[wi++];
            if (e->port == 0xff) tz_ym_mix_reset();
            else if (e->port < 4) tz_ym_mix_write(e->port, e->data);
            else mpan[e->port - 4] = e->data;
        }
        s32 l, r, s; tz_ym_mix_generate(&l, &r, &s);
        /* pan registers (volume filters): 0 = YM out 1 to right/rear, 1 = out 1 to left/front,
           2 = out 2 to right/rear, 3 = out 2 to left/front */
        const float k = fm_gain / 255.0f;
        ymbuf_l[i] = (l * mpan[1] + r * mpan[3]) * k + s * ssg_gain;
        ymbuf_r[i] = (l * mpan[0] + r * mpan[2]) * k + s * ssg_gain;
    }
    while (wi < nw) { const tz_ymw *e = &w[wi++]; if (e->port == 0xff) tz_ym_mix_reset(); else if (e->port < 4) tz_ym_mix_write(e->port, e->data); else mpan[e->port - 4] = e->data; }
    /* resample to the output rate: frame_out samples a frame, from a FIFO of YM samples */
    if (fn + n > FIFO) fn = 0;
    memcpy(fl + fn, ymbuf_l, n * sizeof(float)); memcpy(fr + fn, ymbuf_r, n * sizeof(float)); fn += n;
    out_acc += frame_out;
    int no = (int)out_acc; out_acc -= no;
    double step = (YM_RATE / TZ_FPS) / frame_out;
    for (int j = 0; j < no && pos + 1 < fn; j++, pos += step) {
        int i0 = (int)pos; float f = (float)(pos - i0);
        float L = (fl[i0] + (fl[i0 + 1] - fl[i0]) * f) * vol, R = (fr[i0] + (fr[i0 + 1] - fr[i0]) * f) * vol;
        int li = (int)L, ri = (int)R;
        if (li > 32767) li = 32767; if (li < -32768) li = -32768; if (ri > 32767) ri = 32767; if (ri < -32768) ri = -32768;
        int wpos = ring_w;
        if (((wpos + 1) % RING) != ring_r) { ring[wpos * 2] = (s16)li; ring[wpos * 2 + 1] = (s16)ri; ring_w = (wpos + 1) % RING; }
    }
    int drop = (int)pos; if (drop > fn) drop = fn;
    memmove(fl, fl + drop, (fn - drop) * sizeof(float)); memmove(fr, fr + drop, (fn - drop) * sizeof(float)); fn -= drop; pos -= drop;
    if (fn > 4 * 1024) { fn = 0; pos = 0; }          /* fell far behind: start again */
}

int tz_sound_pull(s16 *out, int max)
{
    int n = 0;
    while (n < max && ring_r != ring_w) { out[n * 2] = ring[ring_r * 2]; out[n * 2 + 1] = ring[ring_r * 2 + 1]; ring_r = (ring_r + 1) % RING; n++; }
    return n;
}
