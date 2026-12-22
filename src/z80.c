/* A small Z80 interpreter written for this project (BSD-3-Clause, see LICENSE).
 * Decodes by the x/y/z/p/q fields of the opcode. Documented instructions plus the commonly used undocumented ones
 * (IXH/IXL, SLL, DDCB register copies, the X/Y flag bits). Timing is per instruction. */
#include "z80.h"
#include <string.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

enum { FC = 1, FN = 2, FP = 4, FX = 8, FH = 16, FY = 32, FZ = 64, FS = 128 };
static uint8_t sz53p[256], sz53[256];
static int tables_ready;

static const uint8_t cyc_main[256] = {
     4,10, 7, 6, 4, 4, 7, 4, 4,11, 7, 6, 4, 4, 7, 4,  8,10, 7, 6, 4, 4, 7, 4,12,11, 7, 6, 4, 4, 7, 4,
     7,10,16, 6, 4, 4, 7, 4, 7,11,16, 6, 4, 4, 7, 4,  7,10,13, 6,11,11,10, 4, 7,11,13, 6, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,  4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,  7, 7, 7, 7, 7, 7, 4, 7, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,  4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,  4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     5,10,10,10,10,11, 7,11, 5,10,10, 0,10,17, 7,11,  5,10,10,11,10,11, 7,11, 5, 4,10,11,10, 0, 7,11,
     5,10,10,19,10,11, 7,11, 5, 4,10, 4,10, 0, 7,11,  5,10,10, 4,10,11, 7,11, 5, 6,10, 4,10, 0, 7,11,
};

static void init_tables(void)
{
    for (int i = 0; i < 256; i++) {
        uint8_t f = (i & 0x80) | (i & (FX | FY)) | (i ? 0 : FZ);
        sz53[i] = f;
        int p = i; p ^= p >> 4; p ^= p >> 2; p ^= p >> 1;
        sz53p[i] = f | ((p & 1) ? 0 : FP);
    }
    tables_ready = 1;
}

void z80_reset(z80 *z)
{
    if (!tables_ready) init_tables();
    z->pc = 0; z->i = z->r = 0; z->im = 0; z->iff1 = z->iff2 = 0; z->halted = 0; z->ei_delay = 0;
    z->sp = 0xffff; z->a = z->f = 0xff; z->nmi_pending = 0; z->irq_vector = 0xff;
    z->parked = z->snap_ok = 0;
}

void z80_nmi(z80 *z) { z->nmi_pending = 1; }

static inline uint8_t rd8(z80 *z, uint16_t a) { const uint8_t *p = z->rpage[a >> 8]; return p ? p[a & 255] : z->read(a); }
static inline void wr8(z80 *z, uint16_t a, uint8_t v) { uint8_t *p = z->wpage[a >> 8]; if (p) { if (p[a & 255] != v) { p[a & 255] = v; if ((uint16_t)(z->dead_hi - 1 - a) >= 256) z->changes++; } } else z->write(a, v); }
#define RD(a) rd8(z, (uint16_t)(a))
#define WR(a, v) wr8(z, (uint16_t)(a), (uint8_t)(v))
static inline uint8_t fetch(z80 *z) { return RD(z->pc++); }
static inline uint16_t fetch16(z80 *z) { uint8_t lo = fetch(z); return (uint16_t)(lo | fetch(z) << 8); }
static inline uint16_t rd16(z80 *z, uint16_t a) { return (uint16_t)(RD(a) | RD((uint16_t)(a + 1)) << 8); }
static inline void wr16(z80 *z, uint16_t a, uint16_t v) { WR(a, v & 0xff); WR((uint16_t)(a + 1), v >> 8); }
static inline void push(z80 *z, uint16_t v) { z->sp -= 2; wr16(z, z->sp, v); }
static inline uint16_t pop(z80 *z) { uint16_t v = rd16(z, z->sp); z->sp += 2; return v; }
#define BC ((uint16_t)(z->b << 8 | z->c))
#define DE ((uint16_t)(z->d << 8 | z->e))
#define HL ((uint16_t)(z->h << 8 | z->l))
#define SETBC(v) do { uint16_t _v = (v); z->b = _v >> 8; z->c = (uint8_t)_v; } while (0)
#define SETDE(v) do { uint16_t _v = (v); z->d = _v >> 8; z->e = (uint8_t)_v; } while (0)
#define SETHL(v) do { uint16_t _v = (v); z->h = _v >> 8; z->l = (uint8_t)_v; } while (0)

/* ---- ALU ---- */
static inline void add8(z80 *z, uint8_t v, int carry)
{
    int c = carry ? (z->f & FC) : 0, r = z->a + v + c;
    z->f = (uint8_t)(sz53[r & 0xff] | ((z->a ^ v ^ r) & FH) | (((z->a ^ ~v) & (z->a ^ r) & 0x80) ? FP : 0) | (r > 0xff ? FC : 0));
    z->a = (uint8_t)r;
}
static inline uint8_t sub8f(z80 *z, uint8_t v, int carry)
{
    int c = carry ? (z->f & FC) : 0, r = z->a - v - c;
    z->f = (uint8_t)(sz53[r & 0xff] | FN | ((z->a ^ v ^ r) & FH) | (((z->a ^ v) & (z->a ^ r) & 0x80) ? FP : 0) | (r < 0 ? FC : 0));
    return (uint8_t)r;
}
static inline void alu(z80 *z, int op, uint8_t v)
{
    switch (op) {
    case 0: add8(z, v, 0); break;
    case 1: add8(z, v, 1); break;
    case 2: z->a = sub8f(z, v, 0); break;
    case 3: z->a = sub8f(z, v, 1); break;
    case 4: z->a &= v; z->f = sz53p[z->a] | FH; break;
    case 5: z->a ^= v; z->f = sz53p[z->a]; break;
    case 6: z->a |= v; z->f = sz53p[z->a]; break;
    case 7: sub8f(z, v, 0); z->f = (z->f & ~(FX | FY)) | (v & (FX | FY)); break;
    }
}
static inline uint8_t inc8(z80 *z, uint8_t v)
{
    uint8_t r = v + 1;
    z->f = (z->f & FC) | sz53[r] | ((v & 0xf) == 0xf ? FH : 0) | (v == 0x7f ? FP : 0);
    return r;
}
static inline uint8_t dec8(z80 *z, uint8_t v)
{
    uint8_t r = v - 1;
    z->f = (z->f & FC) | sz53[r] | FN | ((v & 0xf) == 0 ? FH : 0) | (v == 0x80 ? FP : 0);
    return r;
}
static inline uint16_t add16(z80 *z, uint16_t a, uint16_t b)
{
    uint32_t r = (uint32_t)a + b;
    z->f = (z->f & (FS | FZ | FP)) | (((a ^ b ^ r) >> 8) & FH) | ((r >> 8) & (FX | FY)) | (r > 0xffff ? FC : 0);
    z->wz = a + 1;
    return (uint16_t)r;
}
static inline void adc16(z80 *z, uint16_t v)
{
    uint16_t a = HL; uint32_t r = (uint32_t)a + v + (z->f & FC);
    z->f = (uint8_t)((((a ^ v ^ r) >> 8) & FH) | (r > 0xffff ? FC : 0) | ((r >> 8) & (FS | FX | FY)) | ((r & 0xffff) ? 0 : FZ) |
                     (((a ^ ~v) & (a ^ r) & 0x8000) ? FP : 0));
    z->wz = a + 1; SETHL(r);
}
static inline void sbc16(z80 *z, uint16_t v)
{
    uint16_t a = HL; int32_t r = (int32_t)a - v - (z->f & FC);
    z->f = (uint8_t)((((a ^ v ^ r) >> 8) & FH) | (r < 0 ? FC : 0) | FN | ((r >> 8) & (FS | FX | FY)) | ((r & 0xffff) ? 0 : FZ) |
                     (((a ^ v) & (a ^ r) & 0x8000) ? FP : 0));
    z->wz = a + 1; SETHL(r);
}
static inline uint8_t rot(z80 *z, int op, uint8_t v)
{
    uint8_t r, c;
    switch (op) {
    case 0: c = v >> 7; r = (uint8_t)(v << 1 | c); break;                     /* RLC */
    case 1: c = v & 1; r = (uint8_t)(v >> 1 | c << 7); break;                 /* RRC */
    case 2: c = v >> 7; r = (uint8_t)(v << 1 | (z->f & FC)); break;           /* RL */
    case 3: c = v & 1; r = (uint8_t)(v >> 1 | (z->f & FC) << 7); break;       /* RR */
    case 4: c = v >> 7; r = (uint8_t)(v << 1); break;                         /* SLA */
    case 5: c = v & 1; r = (uint8_t)((v >> 1) | (v & 0x80)); break;           /* SRA */
    case 6: c = v >> 7; r = (uint8_t)(v << 1 | 1); break;                     /* SLL */
    default: c = v & 1; r = v >> 1; break;                                     /* SRL */
    }
    z->f = sz53p[r] | c;
    return r;
}
static inline int cond(z80 *z, int y)
{
    switch (y) {
    case 0: return !(z->f & FZ); case 1: return z->f & FZ; case 2: return !(z->f & FC); case 3: return z->f & FC;
    case 4: return !(z->f & FP); case 5: return z->f & FP; case 6: return !(z->f & FS); default: return z->f & FS;
    }
}

/* register access with the current index prefix: idx 0 = HL, 1 = IX, 2 = IY */
static inline uint8_t getr(z80 *z, int r, int idx)
{
    switch (r) {
    case 0: return z->b; case 1: return z->c; case 2: return z->d; case 3: return z->e;
    case 4: return idx == 0 ? z->h : idx == 1 ? z->ix >> 8 : z->iy >> 8;
    case 5: return idx == 0 ? z->l : idx == 1 ? (uint8_t)z->ix : (uint8_t)z->iy;
    case 7: return z->a;
    }
    return 0;
}
static inline void setr(z80 *z, int r, int idx, uint8_t v)
{
    switch (r) {
    case 0: z->b = v; break; case 1: z->c = v; break; case 2: z->d = v; break; case 3: z->e = v; break;
    case 4: if (idx == 0) z->h = v; else if (idx == 1) z->ix = (uint16_t)((z->ix & 0xff) | v << 8); else z->iy = (uint16_t)((z->iy & 0xff) | v << 8); break;
    case 5: if (idx == 0) z->l = v; else if (idx == 1) z->ix = (uint16_t)((z->ix & 0xff00) | v); else z->iy = (uint16_t)((z->iy & 0xff00) | v); break;
    case 7: z->a = v; break;
    }
}
static inline uint16_t getxx(z80 *z, int idx) { return idx == 0 ? HL : idx == 1 ? z->ix : z->iy; }
static inline void setxx(z80 *z, int idx, uint16_t v) { if (idx == 0) SETHL(v); else if (idx == 1) z->ix = v; else z->iy = v; }
static inline uint16_t getrp(z80 *z, int p, int idx)
{
    switch (p) { case 0: return BC; case 1: return DE; case 2: return getxx(z, idx); default: return z->sp; }
}
static inline void setrp(z80 *z, int p, int idx, uint16_t v)
{
    switch (p) { case 0: SETBC(v); break; case 1: SETDE(v); break; case 2: setxx(z, idx, v); break; default: z->sp = v; break; }
}
static inline uint16_t getrp2(z80 *z, int p, int idx)
{
    switch (p) { case 0: return BC; case 1: return DE; case 2: return getxx(z, idx); default: return (uint16_t)(z->a << 8 | z->f); }
}
static inline void setrp2(z80 *z, int p, int idx, uint16_t v)
{
    switch (p) { case 0: SETBC(v); break; case 1: SETDE(v); break; case 2: setxx(z, idx, v); break; default: z->a = v >> 8; z->f = (uint8_t)v; break; }
}

static int exec_cb(z80 *z, int idx)
{
    uint16_t addr = 0; uint8_t op, v; int cyc;
    if (idx) { addr = (uint16_t)(getxx(z, idx) + (int8_t)fetch(z)); z->wz = addr; op = fetch(z); }
    else op = fetch(z);
    int x = op >> 6, y = (op >> 3) & 7, r = op & 7;
    if (idx) { v = RD(addr); cyc = x == 1 ? 20 : 23; }
    else if (r == 6) { addr = HL; v = RD(addr); cyc = x == 1 ? 12 : 15; }
    else { v = getr(z, r, 0); cyc = 8; }
    switch (x) {
    case 0: v = rot(z, y, v); break;
    case 1: {
        uint8_t t = v & (1 << y);
        z->f = (z->f & FC) | FH | (t ? 0 : (FZ | FP)) | (t & FS);
        uint8_t xy = (idx || r == 6) ? (uint8_t)(z->wz >> 8) : v;
        z->f |= xy & (FX | FY);
        return cyc;
    }
    case 2: v &= (uint8_t)~(1 << y); break;
    case 3: v |= (uint8_t)(1 << y); break;
    }
    if (idx) { WR(addr, v); if (r != 6) setr(z, r, 0, v); }
    else if (r == 6) WR(addr, v);
    else setr(z, r, 0, v);
    return cyc;
}

static int exec_ed(z80 *z)
{
    uint8_t op = fetch(z); z->r++;
    int x = op >> 6, y = (op >> 3) & 7, zz = op & 7, p = y >> 1, q = y & 1;
    if (x == 1) {
        switch (zz) {
        case 0: { uint8_t v = z->in(BC); z->wz = BC + 1; if (y != 6) setr(z, y, 0, v); z->f = (z->f & FC) | sz53p[v]; return 12; }
        case 1: z->wz = BC + 1; z->out(BC, y == 6 ? 0 : getr(z, y, 0)); return 12;
        case 2: if (q) adc16(z, getrp(z, p, 0)); else sbc16(z, getrp(z, p, 0)); return 15;
        case 3: { uint16_t a = fetch16(z); if (q) setrp(z, p, 0, rd16(z, a)); else wr16(z, a, getrp(z, p, 0)); z->wz = a + 1; return 20; }
        case 4: { uint8_t a = z->a; z->a = 0; z->a = sub8f(z, a, 0); return 8; }
        case 5: z->pc = pop(z); z->wz = z->pc; z->iff1 = z->iff2; return 14;           /* RETN / RETI */
        case 6: z->im = (y & 3) == 0 || (y & 3) == 1 ? 0 : (y & 3) - 1; return 8;
        case 7:
            switch (y) {
            case 0: z->i = z->a; return 9;
            case 1: z->r = z->a; return 9;
            case 2: z->a = z->i; z->f = (z->f & FC) | sz53[z->a] | (z->iff2 ? FP : 0); return 9;
            case 3: z->a = z->r; z->f = (z->f & FC) | sz53[z->a] | (z->iff2 ? FP : 0); return 9;
            case 4: { uint8_t m = RD(HL); WR(HL, (uint8_t)(z->a << 4 | m >> 4)); z->a = (z->a & 0xf0) | (m & 0x0f); z->f = (z->f & FC) | sz53p[z->a]; z->wz = HL + 1; return 18; }   /* RRD */
            case 5: { uint8_t m = RD(HL); WR(HL, (uint8_t)(m << 4 | (z->a & 0x0f))); z->a = (z->a & 0xf0) | (m >> 4); z->f = (z->f & FC) | sz53p[z->a]; z->wz = HL + 1; return 18; } /* RLD */
            default: return 8;
            }
        }
    }
    if (x == 2 && zz <= 3 && y >= 4) {
        int dec = y & 1, rep = y & 2;
        switch (zz) {
        case 0: {                                              /* LDI/LDD/LDIR/LDDR */
            uint8_t v = RD(HL); WR(DE, v);
            SETHL(HL + (dec ? -1 : 1)); SETDE(DE + (dec ? -1 : 1)); SETBC(BC - 1);
            uint8_t n = v + z->a;
            z->f = (z->f & (FS | FZ | FC)) | (BC ? FP : 0) | (n & FX) | ((n << 4) & FY);
            if (rep && BC) { z->pc -= 2; z->wz = z->pc + 1; return 21; }
            return 16;
        }
        case 1: {                                              /* CPI/CPD/CPIR/CPDR */
            uint8_t v = RD(HL), r = z->a - v;
            int h = (z->a ^ v ^ r) & FH;
            SETHL(HL + (dec ? -1 : 1)); SETBC(BC - 1);
            uint8_t n = r - (h ? 1 : 0);
            z->f = (z->f & FC) | FN | (sz53[r] & (FS | FZ)) | h | (BC ? FP : 0) | (n & FX) | ((n << 4) & FY);
            z->wz += dec ? -1 : 1;
            if (rep && BC && r) { z->pc -= 2; z->wz = z->pc + 1; return 21; }
            return 16;
        }
        case 2: {                                              /* INI etc. */
            uint8_t v = z->in(BC); WR(HL, v); z->b--; SETHL(HL + (dec ? -1 : 1));
            z->f = sz53[z->b] | ((v & 0x80) ? FN : 0);
            if (rep && z->b) { z->pc -= 2; return 21; }
            return 16;
        }
        case 3: {                                              /* OUTI etc. */
            uint8_t v = RD(HL); z->b--; z->out(BC, v); SETHL(HL + (dec ? -1 : 1));
            z->f = sz53[z->b] | ((v & 0x80) ? FN : 0);
            if (rep && z->b) { z->pc -= 2; return 21; }
            return 16;
        }
        }
    }
    return 8;    /* NONI */
}

static int exec_one(z80 *z)
{
    int idx = 0, cyc = 0;
    uint8_t op;
    for (;;) {
        op = fetch(z); z->r = (uint8_t)((z->r & 0x80) | ((z->r + 1) & 0x7f));
        if (op == 0xdd) { idx = 1; cyc += 4; continue; }
        if (op == 0xfd) { idx = 2; cyc += 4; continue; }
        break;
    }
    if (op == 0xcb) return cyc + exec_cb(z, idx);
    if (op == 0xed) return cyc + exec_ed(z);
    cyc += cyc_main[op];
    int x = op >> 6, y = (op >> 3) & 7, zz = op & 7, p = y >> 1, q = y & 1;
    /* (HL) or (IX+d) operand */
#define MADDR() (idx ? (z->wz = (uint16_t)(getxx(z, idx) + (int8_t)fetch(z))) : HL)
    switch (x) {
    case 0:
        switch (zz) {
        case 0:
            switch (y) {
            case 0: break;
            case 1: { uint8_t t; t = z->a; z->a = z->a2; z->a2 = t; t = z->f; z->f = z->f2; z->f2 = t; break; }
            case 2: { int8_t d = (int8_t)fetch(z); if (--z->b) { z->pc += d; z->wz = z->pc; cyc += 5; } break; }
            case 3: { int8_t d = (int8_t)fetch(z); z->pc += d; z->wz = z->pc; break; }
            default: { int8_t d = (int8_t)fetch(z); if (cond(z, y - 4)) { z->pc += d; z->wz = z->pc; cyc += 5; } break; }
            }
            break;
        case 1:
            if (!q) setrp(z, p, idx, fetch16(z));
            else { setxx(z, idx, add16(z, getxx(z, idx), getrp(z, p, idx))); if (idx) cyc += 4; }
            break;
        case 2:
            switch (y) {
            case 0: WR(BC, z->a); z->wz = (uint16_t)(((BC + 1) & 0xff) | z->a << 8); break;
            case 1: z->a = RD(BC); z->wz = BC + 1; break;
            case 2: WR(DE, z->a); z->wz = (uint16_t)(((DE + 1) & 0xff) | z->a << 8); break;
            case 3: z->a = RD(DE); z->wz = DE + 1; break;
            case 4: { uint16_t a = fetch16(z); wr16(z, a, getxx(z, idx)); z->wz = a + 1; if (idx) cyc += 4; break; }
            case 5: { uint16_t a = fetch16(z); setxx(z, idx, rd16(z, a)); z->wz = a + 1; if (idx) cyc += 4; break; }
            case 6: { uint16_t a = fetch16(z); WR(a, z->a); z->wz = (uint16_t)(((a + 1) & 0xff) | z->a << 8); break; }
            case 7: { uint16_t a = fetch16(z); z->a = RD(a); z->wz = a + 1; break; }
            }
            break;
        case 3: { uint16_t v = getrp(z, p, idx); setrp(z, p, idx, q ? v - 1 : v + 1); if (idx && p == 2) cyc += 4; break; }
        case 4:
            if (y == 6) { uint16_t a = MADDR(); WR(a, inc8(z, RD(a))); if (idx) cyc += 12; }
            else setr(z, y, idx, inc8(z, getr(z, y, idx)));
            break;
        case 5:
            if (y == 6) { uint16_t a = MADDR(); WR(a, dec8(z, RD(a))); if (idx) cyc += 12; }
            else setr(z, y, idx, dec8(z, getr(z, y, idx)));
            break;
        case 6:
            if (y == 6) { uint16_t a = MADDR(); WR(a, fetch(z)); if (idx) cyc += 8; }
            else setr(z, y, idx, fetch(z));
            break;
        case 7:
            switch (y) {
            case 0: { uint8_t c = z->a >> 7; z->a = (uint8_t)(z->a << 1 | c); z->f = (z->f & (FS | FZ | FP)) | (z->a & (FX | FY)) | c; break; }
            case 1: { uint8_t c = z->a & 1; z->a = (uint8_t)(z->a >> 1 | c << 7); z->f = (z->f & (FS | FZ | FP)) | (z->a & (FX | FY)) | c; break; }
            case 2: { uint8_t c = z->a >> 7; z->a = (uint8_t)(z->a << 1 | (z->f & FC)); z->f = (z->f & (FS | FZ | FP)) | (z->a & (FX | FY)) | c; break; }
            case 3: { uint8_t c = z->a & 1; z->a = (uint8_t)(z->a >> 1 | (z->f & FC) << 7); z->f = (z->f & (FS | FZ | FP)) | (z->a & (FX | FY)) | c; break; }
            case 4: {                                                   /* DAA */
                uint8_t a = z->a, d = 0, c = z->f & FC;
                if ((z->f & FH) || (a & 0x0f) > 9) d |= 0x06;
                if (c || a > 0x99) { d |= 0x60; c = FC; }
                uint8_t r = (z->f & FN) ? a - d : a + d;
                z->f = (z->f & FN) | sz53p[r] | c | ((a ^ r) & FH);
                z->a = r; break;
            }
            case 5: z->a = ~z->a; z->f = (z->f & (FS | FZ | FP | FC)) | FH | FN | (z->a & (FX | FY)); break;
            case 6: z->f = (z->f & (FS | FZ | FP)) | FC | (z->a & (FX | FY)); break;
            case 7: z->f = (uint8_t)((z->f & (FS | FZ | FP)) | ((z->f & FC) ? FH : FC) | (z->a & (FX | FY))); break;
            }
            break;
        }
        break;
    case 1:
        if (op == 0x76) { z->halted = 1; z->pc--; break; }
        if (y == 6) { uint16_t a = MADDR(); WR(a, getr(z, zz, 0)); if (idx) cyc += 12; }
        else if (zz == 6) { uint16_t a = MADDR(); setr(z, y, 0, RD(a)); if (idx) cyc += 12; }
        else setr(z, y, idx, getr(z, zz, idx));
        break;
    case 2:
        if (zz == 6) { uint16_t a = MADDR(); alu(z, y, RD(a)); if (idx) cyc += 12; }
        else alu(z, y, getr(z, zz, idx));
        break;
    case 3:
        switch (zz) {
        case 0: if (cond(z, y)) { z->pc = pop(z); z->wz = z->pc; cyc += 6; } break;
        case 1:
            if (!q) { setrp2(z, p, idx, pop(z)); if (idx && p == 2) cyc += 4; }
            else switch (p) {
                case 0: z->pc = pop(z); z->wz = z->pc; break;
                case 1: { uint8_t t;
                    t = z->b; z->b = z->b2; z->b2 = t; t = z->c; z->c = z->c2; z->c2 = t;
                    t = z->d; z->d = z->d2; z->d2 = t; t = z->e; z->e = z->e2; z->e2 = t;
                    t = z->h; z->h = z->h2; z->h2 = t; t = z->l; z->l = z->l2; z->l2 = t; break; }
                case 2: z->pc = getxx(z, idx); break;
                case 3: z->sp = getxx(z, idx); break;
            }
            break;
        case 2: { uint16_t a = fetch16(z); z->wz = a; if (cond(z, y)) z->pc = a; break; }
        case 3:
            switch (y) {
            case 0: { uint16_t a = fetch16(z); z->pc = a; z->wz = a; break; }
            case 2: { uint8_t n = fetch(z); z->out((uint16_t)(z->a << 8 | n), z->a); break; }
            case 3: { uint8_t n = fetch(z); z->a = z->in((uint16_t)(z->a << 8 | n)); break; }
            case 4: { uint16_t v = rd16(z, z->sp); wr16(z, z->sp, getxx(z, idx)); setxx(z, idx, v); z->wz = v; if (idx) cyc += 4; break; }
            case 5: { uint16_t t = DE; SETDE(HL); SETHL(t); break; }
            case 6: z->iff1 = z->iff2 = 0; break;
            case 7: z->iff1 = z->iff2 = 1; z->ei_delay = 1; break;
            }
            break;
        case 4: { uint16_t a = fetch16(z); z->wz = a; if (cond(z, y)) { push(z, z->pc); z->pc = a; cyc += 7; } break; }
        case 5:
            if (!q) { push(z, getrp2(z, p, idx)); if (idx && p == 2) cyc += 4; }
            else if (p == 0) { uint16_t a = fetch16(z); push(z, z->pc); z->pc = a; z->wz = a; }
            break;
        case 6: alu(z, y, fetch(z)); break;
        case 7: push(z, z->pc); z->pc = (uint16_t)(y * 8); z->wz = z->pc; break;
        }
        break;
    }
#undef MADDR
    return cyc;
}

/* Waiting loops. idle_pc is the head of the sound driver's main loop. When one pass from idle_pc back to it leaves
   the registers as they were, changed nothing (z->changes) and nothing outside changed (z->ext_ver), every further pass
   is the same until something outside changes: the Z80 is "parked" at the loop head and only the cycles are counted.
   When ext_ver moves, it is brought to exactly where it would be: whole passes are skipped (R too), the rest of the
   last pass is run. Nothing can tell the difference: in a pass nothing outside the Z80 changes. */
typedef struct { uint8_t r8[16]; uint16_t ix, iy, sp; uint8_t i, im, iff1, iff2; } z80_regs;
static inline void regs_of(const z80 *z, uint8_t *o)
{
    z80_regs s; memset(&s, 0, sizeof s);
    const uint8_t v[16] = { z->a, z->f, z->b, z->c, z->d, z->e, z->h, z->l, z->a2, z->f2, z->b2, z->c2, z->d2, z->e2, z->h2, z->l2 };
    memcpy(s.r8, v, 16); s.ix = z->ix; s.iy = z->iy; s.sp = z->sp; s.i = z->i; s.im = z->im; s.iff1 = z->iff1; s.iff2 = z->iff2;
    memset(o, 0, 32); memcpy(o, &s, sizeof s);
}
uint64_t z80_skipped;
static int run(z80 *z, int cycles, bool may_park)
{
    int used = 0;
    z->cycles = cycles;
    while (used < cycles) {
        if (may_park && z->pc == z->idle_pc && z->idle_pc && !z->ei_delay && !z->halted && !z->nmi_pending) {
            uint8_t now[32]; regs_of(z, now); uint64_t t = z->time + used;
#ifndef __3DS__
            { static int verify = -1; if (verify < 0) verify = getenv("TZ_ZVERIFY") != NULL;
              static int armed; static uint8_t vregs[32]; static uint32_t vch, vver, vper; static uint64_t vt; static uint8_t vr, vdr; static int reported;
              if (verify) {
                if (armed && z->ext_ver == vver) {
                    uint8_t er = (uint8_t)((vr + vdr) & 0x7f);
                    if ((memcmp(now, vregs, 32) || z->changes != vch || t - vt != vper || (z->r & 0x7f) != er) && reported < 10) {
                        reported++; fprintf(stderr, "ZVERIFY t=%llu: regs %d changes %u/%u period %llu/%u r %02x/%02x\n", (unsigned long long)t,
                            memcmp(now, vregs, 32) != 0, z->changes, vch, (unsigned long long)(t - vt), vper, z->r & 0x7f, er);
                        for (int k = 0; k < 32; k++) if (now[k] != vregs[k]) fprintf(stderr, "  reg byte %d %02x -> %02x\n", k, vregs[k], now[k]);
                    }
                    armed = 0;
                }
                if (z->snap_ok && z->changes == z->snap_changes && z->ext_ver == z->snap_ver && !memcmp(now, z->snap_regs, sizeof now) && t > z->snap_time) {
                    armed = 1; memcpy(vregs, now, 32); vch = z->changes; vver = z->ext_ver; vper = (uint32_t)(t - z->snap_time); vt = t; vr = z->r & 0x7f; vdr = (uint8_t)((z->r - z->snap_r) & 0x7f);
                }
                memcpy(z->snap_regs, now, sizeof now); z->snap_ok = 1; z->snap_changes = z->changes; z->snap_ver = z->ext_ver; z->snap_time = t; z->snap_r = z->r; z->dead_hi = z->sp;
                goto exec;
              } }
#endif
            if (z->snap_ok && z->changes == z->snap_changes && z->ext_ver == z->snap_ver && !memcmp(now, z->snap_regs, sizeof now) && t > z->snap_time) {
                z->period = (uint32_t)(t - z->snap_time); z->dr = (uint8_t)((z->r - z->snap_r) & 0x7f);
                z->parked = 1; z->park_ver = z->ext_ver; z->phase = (uint32_t)(cycles - used); z80_skipped += cycles - used;
                used = cycles; break;
            }
            z->dead_hi = z->sp;       /* below the loop head's SP: scratch, dead when the pass is back (256 bytes deep) */
            memcpy(z->snap_regs, now, sizeof now); z->snap_ok = 1; z->snap_changes = z->changes; z->snap_ver = z->ext_ver; z->snap_time = t; z->snap_r = z->r;
        }
#ifndef __3DS__
    exec:
#endif
        if (z->nmi_pending) {
            z->nmi_pending = 0;
            if (z->halted) { z->halted = 0; z->pc++; }
            z->iff1 = 0; push(z, z->pc); z->pc = 0x66; used += 11; continue;
        }
        if (z->irq_line && z->iff1 && !z->ei_delay) {
            if (z->halted) { z->halted = 0; z->pc++; }
            z->iff1 = z->iff2 = 0;
            push(z, z->pc);
            if (z->im == 2) { z->pc = rd16(z, (uint16_t)(z->i << 8 | (z->irq_vector & 0xfe))); used += 19; }
            else { z->pc = 0x38; used += 13; }
            z->wz = z->pc;
            continue;
        }
        z->ei_delay = 0;
        if (z->halted) {           /* HALT: burn the rest of the slice in steps of 4 */
            int n = (cycles - used + 3) / 4;
            z->r = (uint8_t)((z->r & 0x80) | ((z->r + n) & 0x7f));
            used += n * 4; break;
        }
#ifdef TZ_TRACE
        { extern uint32_t *tz_z80_count; if (tz_z80_count) tz_z80_count[z->pc]++; }
#endif
        used += exec_one(z);
    }
    z->time += used;
    return used;
}
/* brings a parked Z80 to where it really is now (the rest of the current pass is run); returns how far it went past
   "now" (the end of its last run). Call it BEFORE anything the Z80 can see changes: the passes ran with the old state. */
int z80_unpark(z80 *z)
{
    if (!z->parked) return 0;
    uint32_t passes = z->phase / z->period, rest = z->phase % z->period;
    z->r = (uint8_t)((z->r & 0x80) | ((z->r + passes * z->dr) & 0x7f));
    z->parked = 0; z->snap_ok = 0;
    z->time -= rest;                                  /* (run() adds them back) */
    return run(z, (int)rest, false) - (int)rest;
}
/* runs until at least `cycles` cycles are used (the caller carries the overrun); returns the cycles used */
int z80_run(z80 *z, int cycles)
{
    if (z->parked) {
        if (z->ext_ver == z->park_ver) { z->phase += cycles; z->time += cycles; z80_skipped += cycles; return cycles; }
        /* the caller missed a change: late, but still on the way */
        int over = z80_unpark(z);
        if (cycles - over <= 0) return over;
        return over + run(z, cycles - over, true);
    }
    return run(z, cycles, true);
}
