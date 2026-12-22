/* A small Z80 interpreter written for this project (BSD-3-Clause, see LICENSE). */
#ifndef TZ_Z80_H
#define TZ_Z80_H
#include <stdint.h>

typedef struct z80 {
    uint8_t a, f, b, c, d, e, h, l;
    uint8_t a2, f2, b2, c2, d2, e2, h2, l2;
    uint16_t ix, iy, sp, pc, wz;
    uint8_t i, r, im, iff1, iff2, halted;
    uint8_t ei_delay;            /* EI: interrupts are taken only after the next instruction */
    uint8_t irq_line;            /* level-triggered maskable interrupt */
    uint8_t nmi_pending;         /* edge */
    uint8_t irq_vector;          /* data bus value in IM 2 / IM 0 (RST 38 assumed for 0xff) */
    int32_t cycles;              /* cycles left in the current run */
    uint32_t changes;            /* counts writes (and reads with side effects) that changed something */
    uint16_t idle_pc;            /* the head of a waiting loop (0: none): see z80_run */
    uint32_t ext_ver;            /* the caller adds one whenever anything the Z80 can see from outside changed */
    /* waiting-loop state (z80.c) */
    uint64_t time;               /* cycles run since reset */
    uint8_t parked, snap_ok, snap_r, dr;
    uint32_t snap_changes, snap_ver, park_ver, period, phase;
    uint64_t snap_time;
    uint8_t snap_regs[32];
    uint16_t dead_hi;
    const uint8_t *rpage[256]; uint8_t *wpage[256];     /* plain memory by 256-byte page (NULL: through read/write) */
    uint8_t (*read)(uint16_t a);
    void (*write)(uint16_t a, uint8_t v);
    uint8_t (*in)(uint16_t port);
    void (*out)(uint16_t port, uint8_t v);
} z80;

void z80_reset(z80 *z);
/* runs until at least `cycles` cycles are used; returns the cycles used */
int z80_run(z80 *z, int cycles);
void z80_nmi(z80 *z);
int z80_unpark(z80 *z);
extern uint64_t z80_skipped;

#endif
