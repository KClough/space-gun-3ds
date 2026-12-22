/* Skipping whole periods of the games' waiting loops: the CPU's state after the skip is what running them would
 * give (the loop's PC, nothing written), only the host's time is saved. Called with no interrupt about to be taken.
 * Returns the cycles still to run. BSD-3-Clause, see LICENSE. */
#include "tz.h"
#include "m68k.h"
#include "m68kcpu.h"
unsigned int m68k_read_memory_16(unsigned int address);
unsigned int m68k_read_memory_8(unsigned int address);
/* Space Gun's waiting loops count D0 up to a constant: addq.w #1,D0 (4) / cmp.w <target>,D0 (8) / bne back (10).
   Run here with Musashi's own flag arithmetic, instruction by instruction, as long as the CPU would also have gone on
   (cycles left after each) and the branch is taken; the CPU then does the rest. pcs: the three instructions. */
static int count_loop(int cycles, const u32 pcs[3], u32 target)
{
    u32 pc = REG_PC; int st = pc == pcs[0] ? 0 : pc == pcs[1] ? 1 : pc == pcs[2] ? 2 : -1;
    if (st < 0) return cycles;
    int r = cycles;
    uint *d0 = &REG_D[0];
    if (st == 0) {           /* whole taken passes at once (their flags are overwritten by the next addq), all but the last */
        u32 n = (target - MASK_OUT_ABOVE_16(*d0) - 1) & 0xffff, k = (u32)(r - 1) / 22;
        if (k > n) k = n;
        if (k >= 2) { *d0 = MASK_OUT_BELOW_16(*d0) | MASK_OUT_ABOVE_16(*d0 + k - 1); r -= 22 * (int)(k - 1); }
    }
    for (;;) {
        if (st == 0) {
            if (r - 4 <= 0) break; r -= 4;
            uint src = 1, dst = MASK_OUT_ABOVE_16(*d0), res = src + dst;
            FLAG_N = NFLAG_16(res); FLAG_V = VFLAG_ADD_16(src, dst, res); FLAG_X = FLAG_C = CFLAG_16(res); FLAG_Z = MASK_OUT_ABOVE_16(res);
            *d0 = MASK_OUT_BELOW_16(*d0) | FLAG_Z; st = 1;
        } else if (st == 1) {
            if (r - 8 <= 0) break; r -= 8;
            uint src = target, dst = MASK_OUT_ABOVE_16(*d0), res = dst - src;
            FLAG_N = NFLAG_16(res); FLAG_Z = MASK_OUT_ABOVE_16(res); FLAG_V = VFLAG_SUB_16(src, dst, res); FLAG_C = CFLAG_16(res);
            st = 2;
        } else {
            if (!COND_NE() || r - 10 <= 0) break;   /* the loop's end is left to the CPU */
            r -= 10; st = 0;
        }
    }
    REG_PC = pcs[st];
    return r;
}
int tz_idle_skip(int cpu, int cycles)
{
    if (g_tz->game == TZ_SPACEGUN) {
        static const u32 main_pcs[3] = { 0x9aa, 0x9ac, 0x9ae }, sub_pcs[3] = { 0x9b4, 0x9b6, 0x9ba };
        if (cpu == 0 && REG_A[1] == 0x7ff78) return count_loop(cycles, main_pcs, m68k_read_memory_16(0x7ff78));     /* cmp.w (A1),D0, A1 in ROM */
        if (cpu == 1) return count_loop(cycles, sub_pcs, 0x44);                                                        /* cmpi.w #$44,D0 */
        return cycles;
    }
    unsigned pc = m68k_get_reg(NULL, M68K_REG_PC);
    switch (g_tz->game) {
    case TZ_CHASEHQ:
        if (cpu == 0 && pc == 0x252) return cycles % 10;                                   /* bra * */
        if (cpu == 1 && !m68k_read_memory_16(0x100804)) {                                     /* tst.w $100804 (16) / beq (10) */
            if (pc == 0x4d8) return cycles % 26;
            if (pc == 0x4de && (m68k_get_reg(NULL, M68K_REG_SR) & 4)) return cycles <= 10 ? cycles : 10 + (cycles - 10) % 26;
        }
        break;
    case TZ_SCI:
        if (cpu == 0 && (pc == 0xffe || pc == 0x1002)) {                                       /* tst.b -$69be(a5) (12) / beq (10) */
            if (m68k_read_memory_8((m68k_get_reg(NULL, M68K_REG_A5) - 0x69be) & 0xffffff)) break;
            if (pc == 0xffe) return cycles % 22;
            if (m68k_get_reg(NULL, M68K_REG_SR) & 4) return cycles <= 10 ? cycles : 10 + (cycles - 10) % 22;
        }
        if (cpu == 1 && !m68k_read_memory_16(0x200804)) {                                     /* tst.w $200804 (16) / beq (10) */
            if (pc == 0x4d6) return cycles % 26;
            if (pc == 0x4dc && (m68k_get_reg(NULL, M68K_REG_SR) & 4)) return cycles <= 10 ? cycles : 10 + (cycles - 10) % 26;
        }
        break;
    }
    return cycles;
}
