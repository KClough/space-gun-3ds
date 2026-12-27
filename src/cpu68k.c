/* Two 68000s on one Musashi core (MIT, Karl Stenerud), by context switching, plus the dispatcher for the statically
 * recompiled code (build/gen/rc_*.c from tools/recomp68k.py). Adapted from LUCKYnWILD's Lucky & Wild Reloaded HD
 * (BSD-3-Clause, see third_party/LICENSE-LuckyWild.txt). Code that was not translated runs on the interpreter. */
#include "tz.h"
#include "m68k.h"
#include "m68kcpu.h"
#include "m68kops.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

u16 tz_m68k_read16(int cpu, u32 a);
u8  tz_m68k_read8(int cpu, u32 a);
void tz_m68k_write16(int cpu, u32 a, u16 d);
void tz_m68k_write8(int cpu, u32 a, u8 d);
void tz_irq_acked(int cpu, int level);
int  tz_irq_level(int cpu);
extern int m68ki_initial_cycles;

static int running = -1, loaded = -1;
#ifdef TZ_FAST_FETCH
const unsigned char *tz_fetch_base; unsigned tz_fetch_size;
#endif
static void ctx_switch(int cpu)
{
    if (loaded == cpu) return;
    if (loaded >= 0) m68k_get_context(g_tz->m68k_ctx[loaded]);
    m68k_set_context(g_tz->m68k_ctx[cpu]);
    loaded = cpu;
#ifdef TZ_FAST_FETCH
    if (g_tz->rom) { tz_fetch_base = cpu ? g_tz->rom->sub : g_tz->rom->main; tz_fetch_size = (cpu ? g_tz->rom->sub_size : g_tz->rom->main_size) & ~1u; } else tz_fetch_size = 0;
#endif
}
#define CUR (running < 0 ? loaded : running)
unsigned int m68k_read_memory_8(unsigned int a)  { return tz_m68k_read8(CUR, a); }
unsigned int m68k_read_memory_16(unsigned int a) { return tz_m68k_read16(CUR, a); }
unsigned int m68k_read_memory_32(unsigned int a) { int c = CUR; return ((u32)tz_m68k_read16(c, a) << 16) | tz_m68k_read16(c, a + 2); }
void m68k_write_memory_8(unsigned int a, unsigned int d)  { tz_m68k_write8(CUR, a, (u8)d); }
void m68k_write_memory_16(unsigned int a, unsigned int d) { tz_m68k_write16(CUR, a, (u16)d); }
void m68k_write_memory_32(unsigned int a, unsigned int d) { int c = CUR; tz_m68k_write16(c, a, (u16)(d >> 16)); tz_m68k_write16(c, a + 2, (u16)d); }
unsigned int m68k_read_disassembler_8(unsigned int a)  { return m68k_read_memory_8(a); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }

int tz_m68k_int_ack(int level)
{
    int c = CUR;
    tz_irq_acked(c, level);
    CPU_INT_LEVEL = (u32)tz_irq_level(c) << 8;
    return M68K_INT_ACK_AUTOVECTOR;
}
void tz_cpu68k_irq_changed(int cpu) { if (cpu == running) m68k_set_irq((unsigned)tz_irq_level(cpu)); }

void tz_cpu68k_init(void)
{
    static bool done;
    if (!done) { m68k_init(); m68k_set_cpu_type(M68K_CPU_TYPE_68000); done = true; }
    for (int i = 0; i < 2; i++) {
        if (!g_tz->m68k_ctx[i]) g_tz->m68k_ctx[i] = calloc(1, m68k_context_size());
        m68k_get_context(g_tz->m68k_ctx[i]);
    }
    loaded = -1;
}

void tz_cpu68k_reset(int cpu)
{
    int pr = running;
    ctx_switch(cpu); running = cpu;
    m68k_pulse_reset();
    running = pr;
    if (pr >= 0 && pr != cpu) ctx_switch(pr);
}

/* ---------------- recompiled code ---------------- */
int tz_recomp_enabled = 1;
u64 tz_recomp_interp_count[2];
static u8 *miss_seen[2];
static u32 miss_list[2][8192];
static int miss_n[2];
int tz_recomp_misses(int cpu, const u32 **list) { *list = miss_list[cpu]; return miss_n[cpu]; }

#ifdef TZ_RECOMP
/* made by tools/recomp68k.py for the game this program was built for */
extern int (*const tz_rc_main_chunks[])(void);
extern int (*const tz_rc_sub_chunks[])(void);
extern const u32 tz_rc_main_size, tz_rc_sub_size;
extern const int tz_rc_game;
#endif

static void note_miss(int cpu, u32 pc)
{
    tz_recomp_interp_count[cpu]++;
    if (pc < 0x80000) {
        if (!miss_seen[cpu]) miss_seen[cpu] = calloc(1, 0x80000 / 2);
        if (miss_seen[cpu] && !miss_seen[cpu][pc >> 1]) { miss_seen[cpu][pc >> 1] = 1; if (miss_n[cpu] < 8192) miss_list[cpu][miss_n[cpu]++] = pc; }
    }
}

#ifdef TZ_TRACE
u8 *tz_trace_hit[2]; u32 *tz_trace_count[2];
void tz_trace_hook(unsigned pc) { int c = CUR; if (pc < 0x80000 && tz_trace_hit[c]) { tz_trace_hit[c][pc] = 1; if (tz_trace_count[c]) tz_trace_count[c][pc >> 1]++; } }
#endif

int tz_idle_skip(int cpu, int cycles);     /* idle.c: whole periods of known waiting loops */

static int execute(int cpu, int num_cycles)
{
#ifndef TZ_RECOMP
    (void)cpu;
#ifdef TZ_IDLE_SKIP
    if (RESET_CYCLES) { int rc = RESET_CYCLES; RESET_CYCLES = 0; num_cycles -= rc; if (num_cycles <= 0) return rc; }
    int left = num_cycles;
    if (!CPU_STOPPED && CPU_INT_LEVEL <= FLAG_INT_MASK) left = tz_idle_skip(cpu, num_cycles);
    if (left <= 0) return num_cycles;
    return (num_cycles - left) + m68k_execute(left);
#else
    return m68k_execute(num_cycles);
#endif
#else
    if (!tz_recomp_enabled || tz_rc_game != g_tz->game) return m68k_execute(num_cycles);
    int (*const *tab)(void) = cpu ? tz_rc_sub_chunks : tz_rc_main_chunks;
    u32 size = cpu ? tz_rc_sub_size : tz_rc_main_size;
    if (RESET_CYCLES) {
        int rc = RESET_CYCLES; RESET_CYCLES = 0;
        num_cycles -= rc;
        if (num_cycles <= 0) return rc;
    }
#ifdef TZ_IDLE_SKIP
    if (!CPU_STOPPED && CPU_INT_LEVEL <= FLAG_INT_MASK) num_cycles = tz_idle_skip(cpu, num_cycles);
#endif
    SET_CYCLES(num_cycles);
    m68ki_initial_cycles = num_cycles;
    m68ki_check_interrupts();
    if (!CPU_STOPPED) {
        do {
            uint pc = REG_PC;
            int (*fn)(void) = pc < size ? tab[pc >> 12] : NULL;
            int before = GET_CYCLES();
            if (fn) fn();
            if (!fn || (REG_PC == pc && GET_CYCLES() == before)) {
                note_miss(cpu, pc);
                REG_PPC = REG_PC;
                REG_IR = m68ki_read_imm_16();
                m68ki_instruction_jump_table[REG_IR]();
                USE_CYCLES(CYC_INSTRUCTION[REG_IR]);
            }
        } while (GET_CYCLES() > 0);
        REG_PPC = REG_PC;
    } else
        SET_CYCLES(0);
    return m68ki_initial_cycles - GET_CYCLES();
#endif
}

int tz_cpu68k_run(int cpu, int cycles)
{
    ctx_switch(cpu);
    running = cpu; g_tz->cur_cpu = cpu;
    m68k_set_irq((unsigned)tz_irq_level(cpu));
    int done = execute(cpu, cycles);
    running = -1;
    return done;
}

u32 tz_cpu68k_pc(int cpu) { ctx_switch(cpu); return m68k_get_reg(NULL, M68K_REG_PC); }

void tz_cpu68k_dump(int cpu)
{
    ctx_switch(cpu);
    printf("cpu%d PC=%06x SR=%04x stopped %x D:", cpu, m68k_get_reg(NULL, M68K_REG_PC), m68k_get_reg(NULL, M68K_REG_SR), CPU_STOPPED);
    for (int i = 0; i < 8; i++) printf(" %08x", m68k_get_reg(NULL, M68K_REG_D0 + i));
    printf("\n      A:");
    for (int i = 0; i < 8; i++) printf(" %08x", m68k_get_reg(NULL, M68K_REG_A0 + i));
    printf("\n");
}
u32 tz_cpu68k_reg(int cpu, int r) { ctx_switch(cpu); return m68k_get_reg(NULL, (m68k_register_t)r); }
