/* Coverage tracer and checker: runs a scripted session (attract, several games, test mode) and
 *   trace build:  records every executed instruction address on both 68000s -> <dir>/trace_main.bin, trace_sub.bin,
 *                 and writes the program images <dir>/prog_main.bin, prog_sub.bin for tools/recomp68k.py
 *   other builds: prints a per-frame hash line to a file, to compare the recompiled build with the interpreter,
 *                 and lists addresses the recompiled code did not cover
 * usage: tz-trace <game> <zip> <dir> [scale] [hashfile] [nointerp-recomp-off] */
#include "tz.h"
#include "input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static tz_roms roms; static tz_machine *m; static tz_controls c;
static int game;
#ifdef TZ_TRACE
extern u8 *tz_trace_hit[2]; extern u32 *tz_trace_count[2]; uint32_t *tz_z80_count;
static void hist(const char *name, const u32 *c, int n, int shift)
{
    u64 tot = 0; for (int i = 0; i < n; i++) tot += c[i];
    printf("%s: %llu instructions; top:\n", name, (unsigned long long)tot);
    static u32 best[24]; static int bi[24]; memset(best, 0, sizeof best);
    for (int i = 0; i < n; i++) { if (c[i] <= best[23]) continue; int k = 23; while (k > 0 && best[k - 1] < c[i]) { best[k] = best[k - 1]; bi[k] = bi[k - 1]; k--; } best[k] = c[i]; bi[k] = i; }
    for (int k = 0; k < 24 && best[k]; k++) printf("  %06x %5.2f%%\n", bi[k] << shift, 100.0 * best[k] / tot);
}
#else
extern int tz_recomp_enabled; extern u64 tz_recomp_interp_count[2];
int tz_recomp_misses(int cpu, const u32 **list);
#endif
static FILE *hf; static long fno;
static u64 fnv(u64 h, const void *p, size_t n) { const u8 *b = p; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } return h; }
static void hash_frame(void)
{
    if (!hf) return;
    u64 h = 1469598103934665603ull;
    h = fnv(h, m->ram_a, sizeof m->ram_a); h = fnv(h, m->ram_b, sizeof m->ram_b); h = fnv(h, m->share, sizeof m->share);
    h = fnv(h, m->spriteram, sizeof m->spriteram); h = fnv(h, m->scn_ram, sizeof m->scn_ram); h = fnv(h, m->rod_ram, sizeof m->rod_ram);
    fprintf(hf, "%ld %016llx %06x %06x\n", fno, (unsigned long long)h, tz_cpu68k_pc(0), tz_cpu68k_pc(1));
}
static unsigned rng = 12345;
static unsigned rnd(void) { rng = rng * 1103515245 + 12345; return (rng >> 16) & 0x7fff; }
static void run(int n) { for (int i = 0; i < n; i++) { tz_input_apply(m, &c); tz_run_frame(m); fno++; hash_frame(); } }
static void tap(bool *b, int hold) { *b = true; run(hold); *b = false; run(10); }
static void play(int frames)
{
    for (int f = 0; f < frames; f++) {
        if (f % 20 == 0) {
            c.gas = rnd() % 10 < 8; c.brake = rnd() % 12 == 0;
            c.steer = (float)((int)(rnd() % 5) - 2) * 0.5f;
            c.stick_x = (float)((int)(rnd() % 5) - 2) * 0.5f; c.stick_y = (float)((int)(rnd() % 5) - 2) * 0.5f;
            if (rnd() % 8 == 0) c.low_gear = !c.low_gear;
            c.turbo = rnd() % 15 == 0;
        }
        c.fire = (f % 10) < 4; c.fire2 = rnd() % 40 == 0;
        c.gun_x[0] = 0.5f + c.stick_x * 0.9f + (f % 20) * 0.004f; c.gun_y[0] = 0.5f + c.stick_y * 0.8f;
        c.gun_x[1] = 1.0f - c.gun_x[0]; c.gun_y[1] = c.gun_y[0];
        c.fire_p2 = (f % 14) < 5; c.fire2_p2 = rnd() % 60 == 0; c.fire3 = rnd() % 90 == 0; c.fire3_p2 = rnd() % 90 == 0;
        if (f % 3600 == 900) { tap(&c.coin, 4); tap(&c.start2, 4); }
        if (f % 1800 == 0) { tap(&c.coin, 4); tap(&c.coin, 4); tap(&c.start, 4); }
        run(1);
    }
    c.gas = c.brake = c.turbo = c.fire = c.fire2 = c.fire_p2 = c.fire2_p2 = c.fire3 = c.fire3_p2 = false; c.steer = c.stick_x = c.stick_y = 0;
}
static void save(const char *dir, const char *name, const void *p, size_t n)
{
    char path[512]; snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb"); if (f) { fwrite(p, 1, n, f); fclose(f); }
}
int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "tz-trace <game> <zip> <dir> [scale] [hashfile] [interp]\n"); return 1; }
    game = tz_game_from_name(argv[1]);
    int scale = argc > 4 ? atoi(argv[4]) : 1;
    if (argc > 5 && strcmp(argv[5], "-")) hf = fopen(argv[5], "w");
#ifndef TZ_TRACE
    if (argc > 6) tz_recomp_enabled = 0;
#endif
    char err[256];
    if (!tz_load_roms(&roms, game, argv[2], err, sizeof err)) { puts(err); return 1; }
#ifdef TZ_TRACE
    tz_trace_hit[0] = calloc(1, 0x80000); tz_trace_hit[1] = calloc(1, 0x80000);
    if (getenv("TZ_HIST")) { tz_trace_count[0] = calloc(4, 0x40000); tz_trace_count[1] = calloc(4, 0x40000); tz_z80_count = calloc(4, 0x10000); }
    save(argv[3], "prog_main.bin", roms.main, roms.main_size);
    save(argv[3], "prog_sub.bin", roms.sub, roms.sub_size);
#endif
    m = calloc(1, sizeof *m);
    tz_machine_init(m, &roms); tz_machine_reset(m);
    tz_sound_set_rate(48000, 48000 / TZ_FPS);
    run(60 * 60 * 3 * scale);                              /* attract, several loops */
    printf("attract done\n"); fflush(stdout);
    play(60 * 60 * 8 * scale);                             /* games, with continues */
    printf("play done\n"); fflush(stdout);
    c.test = true; run(300);                               /* test mode: wander */
    for (int i = 0; i < 80; i++) {
        c.start = (i % 2) == 0; run(20); c.start = false;
        c.fire = c.gas = (i % 3) == 0; run(10); c.fire = c.gas = false;
        c.steer = c.stick_x = (i % 4) == 0 ? 1.0f : 0; c.brake = (i % 5) == 0; run(30); c.steer = c.stick_x = 0; c.brake = false;
        c.service = (i % 6) == 0; run(10); c.service = false;
        c.fire2 = (i % 4) == 1; c.fire3 = (i % 4) == 2; c.gun_x[0] = (i % 9) / 8.0f; c.gun_y[0] = (i % 7) / 6.0f; run(20); c.fire2 = c.fire3 = false;
        c.low_gear = (i % 7) == 0; run(10);
    }
    c.test = false; run(900);
    play(60 * 60 * 2 * scale);
    printf("test done, %ld frames\n", fno);
#ifdef TZ_TRACE
    if (tz_z80_count) { hist("main", tz_trace_count[0], 0x40000, 1); hist("sub", tz_trace_count[1], 0x40000, 1); hist("z80", tz_z80_count, 0x10000, 0); }
    const char *nm[2] = { "trace_main.bin", "trace_sub.bin" };
    for (int cpu = 0; cpu < 2; cpu++) {
        save(argv[3], nm[cpu], tz_trace_hit[cpu], 0x80000);
        int n = 0; for (int i = 0; i < 0x80000; i++) n += tz_trace_hit[cpu][i];
        printf("cpu%d: %d distinct instructions\n", cpu, n);
    }
#else
    printf("interpreted instructions: %llu %llu\n", (unsigned long long)tz_recomp_interp_count[0], (unsigned long long)tz_recomp_interp_count[1]);
    for (int cpu = 0; cpu < 2; cpu++) {
        const u32 *l; int n = tz_recomp_misses(cpu, &l);
        printf("cpu%d misses %d:", cpu, n); for (int i = 0; i < n && i < 40; i++) printf(" %06x", l[i]); puts("");
    }
#endif
    if (hf) fclose(hf);
    return 0;
}
