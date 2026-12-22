/* Mac host: plays a Taito Z game in a window (SDL2), or runs a script headless and writes pictures.
 *   tz <game> <zip> [options]
 *     --frames n        stop after n frames (headless)
 *     --shot a,b,c      write shot_<game>_<frame>.png at those frames (headless)
 *     --play            scripted input: coin, start, gas, steering (or stick and fire)
 *     --headless        no window, no sound
 *     --wav file        write the sound to a WAV file
 *     --hash            print a RAM hash every 60 frames
 *     --state-out f,n   save the machine after n frames (for the 3DS bench)
 */
#include "tz.h"
#include "input.h"
#include "miniz.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef TZ_SDL
#include <SDL.h>
#endif

extern u64 tz_recomp_interp_count[2];
int tz_recomp_misses(int cpu, const u32 **list);

static u32 frame_rgba[TZ_VIS_W * TZ_VIS_H];
static bool want_picture;
static void vblank_cb(tz_machine *m, int line) { if (line == -1 && want_picture) tz_video_render(m, frame_rgba, TZ_VIS_W); }   /* as MAME: when vblank starts */
static void write_png(const char *path, const u32 *rgba, int w, int h)
{
    size_t n = 0;
    void *png = tdefl_write_image_to_png_file_in_memory(rgba, w, h, 4, &n);
    FILE *f = fopen(path, "wb"); if (f && png) fwrite(png, 1, n, f); if (f) fclose(f);
    mz_free(png);
}
static u32 hash_ram(tz_machine *m)
{
    u32 h = 2166136261u;
    const u8 *p = (const u8 *)m->ram_a; for (size_t i = 0; i < sizeof m->ram_a; i++) h = (h ^ p[i]) * 16777619u;
    p = (const u8 *)m->share; for (size_t i = 0; i < sizeof m->share; i++) h = (h ^ p[i]) * 16777619u;
    p = (const u8 *)m->ram_b; for (size_t i = 0; i < sizeof m->ram_b; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static unsigned rng = 1234;
static unsigned rnd(void) { rng = rng * 1103515245 + 12345; return (rng >> 16) & 0x7fff; }
/* a simple player: coins and starts every so often, holds the gas, weaves */
void tz_script(tz_machine *m, tz_controls *c, int f)
{
    memset(c, 0, sizeof *c);
    int t = f % 3600;
    c->coin = t >= 600 && t < 606;
    c->start = t >= 700 && t < 706;
    if (f > 700) {
        c->gas = (f / 7) % 13 != 0;
        c->steer = (float)((int)(rnd() % 3) - 1) * 0.0f + ((f / 90) % 4 == 1 ? -0.6f : (f / 90) % 4 == 3 ? 0.6f : 0);
        c->turbo = (f % 600) == 300;
        c->low_gear = (f % 1200) < 200;
        c->fire = (f / 4) & 1;
        c->stick_x = (f / 120) % 3 == 0 ? -0.5f : (f / 120) % 3 == 1 ? 0.5f : 0;
        c->stick_y = (f / 200) % 2 ? 0.4f : -0.4f;
    }
    /* TZ_STEER=<s>: plain driving for checks: gas held, high gear, steering s from frame 2600 to 3200 */
    static const char *fixed; static int got; if (!got) { got = 1; fixed = getenv("TZ_STEER"); }
    if (fixed && f > 700) { c->gas = true; c->low_gear = false; c->turbo = false; c->fire = false; c->steer = f >= 2600 && f < 3200 ? (float)atof(fixed) + (getenv("TZ_JITTER") ? ((f & 1) ? 0.03f : -0.03f) : 0) : 0; if (getenv("TZ_BRAKE") && f >= 2650 && f < 2700) { c->brake = true; c->gas = false; } }
    /* Space Gun: the guns sweep the picture, the trigger is pulled in bursts, the bomb now and then */
    void tz_sg_script(tz_controls *c, int f); tz_sg_script(c, f);
    if (getenv("TZ_GUN")) { float gx, gy; if (sscanf(getenv("TZ_GUN"), "%f,%f", &gx, &gy) == 2) { c->gun_x[0] = gx; c->gun_y[0] = gy; } }
    { const char *e = getenv("TZ_PEDAL"); if (e) { int a = 0, b = 0; sscanf(e, "%d,%d", &a, &b); c->fire3 = f >= a && f < b; } }
    (void)m;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "tz <chasehq|nightstr|sci|spacegun> <zip> [--frames n] [--shot a,b] [--play] [--headless] [--wav f] [--hash]\n"); return 1; }
    int game = tz_game_from_name(argv[1]);
    if (game < 0) { fprintf(stderr, "unknown game %s\n", argv[1]); return 1; }
    int frames = 0, nshots = 0, shots[256]; bool play = false, headless = false, hash = false; const char *wav = NULL;
    const char *state_out = NULL; int state_at = -1;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) { char *s = argv[++i]; while (*s && nshots < 256) { shots[nshots++] = atoi(s); s = strchr(s, ','); if (!s) break; s++; } }
        else if (!strcmp(argv[i], "--play")) play = true;
        else if (!strcmp(argv[i], "--headless")) headless = true;
        else if (!strcmp(argv[i], "--hash")) hash = true;
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav = argv[++i];
        else if (!strcmp(argv[i], "--state-out") && i + 2 < argc) { state_out = argv[++i]; state_at = atoi(argv[++i]); }
    }
    static tz_roms r; char err[256];
    if (!tz_load_roms(&r, game, argv[2], err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
    tz_machine *m = calloc(1, sizeof *m);
    tz_machine_init(m, &r); tz_machine_reset(m); tz_set_line_callback(vblank_cb);
    tz_sound_set_rate(48000, 48000 / TZ_FPS);
    FILE *wf = NULL; long wn = 0;
    if (wav) { wf = fopen(wav, "wb"); u8 hdr[44] = { 0 }; fwrite(hdr, 1, 44, wf); }
    tz_controls c; memset(&c, 0, sizeof c);
#ifdef TZ_SDL
    SDL_Window *win = NULL; SDL_Renderer *ren = NULL; SDL_Texture *tex = NULL; SDL_AudioDeviceID aud = 0;
    if (!headless) {
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER);
        win = SDL_CreateWindow(tz_game_name(game), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 960, 720, SDL_WINDOW_RESIZABLE);
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        SDL_RenderSetLogicalSize(ren, 320 * 3, 240 * 3);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, 320, 240);
        SDL_AudioSpec want = { 0 }, have; want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024;
        aud = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0); if (aud) SDL_PauseAudioDevice(aud, 0);
    }
#else
    headless = true;
#endif
    clock_t t0 = clock();
    bool high_gear = false;
    for (int f = 0; !frames || f < frames; f++) {
#ifdef TZ_SDL
        if (!headless) {
            SDL_Event e; bool quit = false;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) quit = true;
                if (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.sym == SDLK_SPACE) high_gear = !high_gear;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) quit = true;
            }
            if (quit) break;
            const u8 *k = SDL_GetKeyboardState(NULL);
            memset(&c, 0, sizeof c);
            c.steer = k[SDL_SCANCODE_LEFT] ? -1 : k[SDL_SCANCODE_RIGHT] ? 1 : 0;
            c.stick_x = c.steer; c.stick_y = k[SDL_SCANCODE_UP] ? 1 : k[SDL_SCANCODE_DOWN] ? -1 : 0;
            c.gas = k[SDL_SCANCODE_Z] || (game != TZ_NIGHTSTR && k[SDL_SCANCODE_UP]); c.brake = k[SDL_SCANCODE_X] || (game != TZ_NIGHTSTR && k[SDL_SCANCODE_DOWN]);
            c.turbo = k[SDL_SCANCODE_C]; c.low_gear = !high_gear; c.fire = k[SDL_SCANCODE_Z]; c.fire2 = k[SDL_SCANCODE_X];
            c.start = k[SDL_SCANCODE_1]; c.coin = k[SDL_SCANCODE_5]; c.test = k[SDL_SCANCODE_F2];
            if (game == TZ_SPACEGUN) {          /* mouse = gun 1: left button trigger, right button bomb, middle the third button */
                int mx, my, ww, wh; u32 b = SDL_GetMouseState(&mx, &my); SDL_GetWindowSize(win, &ww, &wh);
                c.gun_x[0] = (float)mx / ww; c.gun_y[0] = (float)my / wh; c.gun_x[1] = c.gun_y[1] = 0.5f;
                c.fire = b & SDL_BUTTON_LMASK; c.fire2 = (b & SDL_BUTTON_RMASK) != 0; c.fire3 = (b & SDL_BUTTON_MMASK) != 0;
            }
        }
#endif
        if (play) tz_script(m, &c, f);
        tz_input_apply(m, &c);
        { bool sh = false; for (int i = 0; i < nshots; i++) sh |= shots[i] == f; want_picture = sh || !headless; }
        tz_run_frame(m);
        tz_mix_frame();
        static s16 sb[4096];
        int n;
        while ((n = tz_sound_pull(sb, 2048)) > 0) {
            if (wf) { fwrite(sb, 4, n, wf); wn += n; }
#ifdef TZ_SDL
            if (aud && !headless) { SDL_QueueAudio(aud, sb, n * 4); }
#endif
        }
        if (getenv("TZ_COLSCROLL")) { static int nz, nr; int a = 0, b = 0; for (int i = 0; i < 128; i++) a |= m->scn_ram[0x7000 + i]; for (int i = 0; i < 512; i++) b |= m->scn_ram[0x6200 + i]; nz += a != 0; nr += b != 0; if (f % 600 == 0) printf("frame %d: colscroll in %d frames, bg1 rowscroll in %d\n", f, nz, nr); }
        bool shot = false; for (int i = 0; i < nshots; i++) shot |= shots[i] == f;
        if (game != TZ_NIGHTSTR && game != TZ_SPACEGUN && (!headless || getenv("TZ_GEAR"))) {      /* the cabinet's lever, where MAME's artwork has it */
            static u32 icon[16 * 40]; tz_gear_icon(icon, c.low_gear);
            for (int y = 0; y < 40; y++) for (int x = 0; x < 16; x++) if (icon[y * 16 + x]) frame_rgba[(198 + y) * TZ_VIS_W + 302 + x] = icon[y * 16 + x];
        }
        if (shot && getenv("TZ_WIDTHS")) { printf("widths %d:", f); for (int sy = 0; sy < TZ_VIS_H; sy++) { const u16 *a, *b; int r = tz_road_raw(m, sy, 0, &a, &b); printf(" %d%s", tz_road_width(m, sy), r ? (b ? "b" : "") : "-"); } printf("\n"); }
        if (shot && getenv("TZ_PAL")) { int g = (int)strtol(getenv("TZ_PAL"), NULL, 16); printf("pal %d", f); for (int i = 0; i < 16; i++) printf(" %04x", m->pal[g * 16 + i]); printf("\n"); }
        if (shot && getenv("TZ_SPR") && game == TZ_SPACEGUN) for (int o = 0; o < 0x2fc; o += 4) { const u16 *q = &m->spriteram[o]; if (q[3] & 0x1fff) printf("spr %d %3d: tile %04x col %02x x %3d y %3d zx %3d zy %3d pri %d fx %d fy %d\n", f, o / 4, q[3] & 0x1fff, q[2] >> 8, q[1] & 0x1ff, q[0] & 0x1ff, (q[2] & 0x7f) + 1, (q[0] >> 9) + 1, q[1] >> 15, (q[1] >> 14) & 1, q[3] >> 15); }
        else if (shot && getenv("TZ_SPR")) for (int o = 0; o < 0x400; o += 4) if (m->spriteram[o + 3] & 0x7ff) printf("spr %d %3d: %04x %04x %04x %04x\n", f, o / 4, m->spriteram[o], m->spriteram[o + 1], m->spriteram[o + 2], m->spriteram[o + 3]);
        if (shot) { char p[128]; snprintf(p, sizeof p, "shot_%s_%d.png", tz_game_name(game), f); write_png(p, frame_rgba, TZ_VIS_W, TZ_VIS_H); }
        if (getenv("TZ_H3") && (f + 1) % 300 == 0) {     /* the 3DS log's hash (n3ds/main.c), after the same number of frames */
            u32 h = 2166136261u; const u32 *q = (const u32 *)m->ram_a; for (int i = 0; i < 0x4000; i++) h = (h ^ q[i]) * 16777619u; q = (const u32 *)m->ram_b; for (int i = 0; i < 0x1000; i++) h = (h ^ q[i]) * 16777619u;
            printf("h3 %d %08x\n", f + 1, h); }
        if (hash && f % 60 == 0) printf("%d %08x pc %06x %06x z80 %04x\n", f, hash_ram(m), tz_cpu68k_pc(0), tz_cpu68k_pc(1), m->zc.pc);
        if (getenv("TZ_DUMP") && f % 300 == 0) { tz_cpu68k_dump(0); tz_cpu68k_dump(1); printf("ctrl %02x sub %d irq %x %x syt mode %d st %x\n", m->cpua_ctrl, m->sub_running, m->irq_lines[0], m->irq_lines[1], m->syt.mainmode, m->syt.status); }
        if (state_out && f == state_at) { FILE *sf = fopen(state_out, "wb"); if (sf) { fwrite(m, 1, sizeof *m, sf); fclose(sf); } }
#ifdef TZ_SDL
        if (!headless) {
            SDL_UpdateTexture(tex, NULL, frame_rgba, TZ_VIS_W * 4);
            SDL_RenderClear(ren); SDL_RenderCopy(ren, tex, NULL, NULL); SDL_RenderPresent(ren);
            while (aud && SDL_GetQueuedAudioSize(aud) > 48000 / 10 * 4) SDL_Delay(1);
        }
#endif
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("z80 cycles skipped in waiting loops: %llu\n", (unsigned long long)z80_skipped);
    printf("%u frames in %.2f s (%.1f fps); interpreted %llu %llu\n", m->frame, secs, m->frame / secs,
           (unsigned long long)tz_recomp_interp_count[0], (unsigned long long)tz_recomp_interp_count[1]);
    if (wf) {
        u32 data = (u32)(wn * 4); u8 h[44] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0, 0x80,0xbb,0,0, 0,0xee,2,0, 4,0, 16,0, 'd','a','t','a' };
        u32 riff = data + 36; memcpy(h + 4, &riff, 4); memcpy(h + 40, &data, 4);
        fseek(wf, 0, SEEK_SET); fwrite(h, 1, 44, wf); fclose(wf);
    }
    return 0;
}
