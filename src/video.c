/* Taito Z video, drawn on the CPU: TC0100SCN tile layers, TC0150ROD road, zooming sprites through the sprite map.
 * The reference picture for the 3DS renderer. BSD-3-Clause, see LICENSE. Behaviour follows MAME's tc0100scn.cpp,
 * tc0150rod.cpp and taito_z_v.cpp (BSD-3-Clause, Nicola Salmoria, David Graves); see NOTICE.md. */
#include "tz.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#define W TZ_VIS_W
#define H TZ_VIS_H
#define Y0 TZ_VIS_Y0
static u16 pix[H][W];        /* pens; bit 15 = nothing drawn */
static u8 pri[H][W];
static int scn_dx = 16;      /* 16 + the TC0100SCN x offset (4 on Space Gun) */

u32 tz_rgb(u16 c)
{
    u32 r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    r = r << 3 | r >> 2; g = g << 3 | g >> 2; b = b << 3 | b >> 2;
    return 0xff000000u | b << 16 | g << 8 | r;
}

/* ---------------- TC0100SCN ---------------- */
static inline int bg_pixel(tz_machine *m, int base, int tx, int ty)
{
    tx &= 511; ty &= 511;
    int ti = (ty >> 3) * 64 + (tx >> 3);
    u16 attr = m->scn_ram[base + ti * 2], code = m->scn_ram[base + ti * 2 + 1] & (m->rom->scn_size - 1);
    int x = tx & 7, y = ty & 7;
    if (attr & 0x4000) x ^= 7;
    if (attr & 0x8000) y ^= 7;
    int p = m->rom->scn[code * 64 + y * 8 + x];
    return p ? ((attr & 0xff) << 4 | p) : -(int)((attr & 0xff) << 4) - 1;      /* negative: transparent, pen 0 of the colour */
}
static void draw_bg(tz_machine *m, int layer, bool opaque, u8 prio)
{
    const u16 *ctrl = m->scn_ctrl;
    for (int sy = 0; sy < H; sy++) {
        int Y = sy + Y0;
        if (layer == 0) {
            int ty = Y - (s16)ctrl[3] - 8;
            int rs = (s16)m->scn_ram[0x6000 + ((Y - 8) & 0x1ff) % 256];
            int tx0 = -(s16)ctrl[0] - rs + scn_dx;
            for (int x = 0; x < W; x++) {
                int p = bg_pixel(m, 0, tx0 + x, ty);
                if (p >= 0 || opaque) { pix[sy][x] = (u16)(p >= 0 ? p : -p - 1); pri[sy][x] = prio; }
            }
        } else {
            int ty = Y - (s16)ctrl[4] - 8;
            int rs = (s16)m->scn_ram[0x6200 + ((Y - 8) & 0x1ff) % 256];
            int tx = (-(s16)ctrl[1] - rs + scn_dx) & 511;
            for (int x = 0; x < W; x++, tx = (tx + 1) & 511) {
                int col = (s16)m->scn_ram[0x7000 + ((tx & 0x3ff) >> 3)];
                int p = bg_pixel(m, 0x4000, tx, ty - col);
                if (p >= 0 || opaque) { pix[sy][x] = (u16)(p >= 0 ? p : -p - 1); pri[sy][x] = prio; }
            }
        }
    }
}
static void draw_text(tz_machine *m, u8 prio)
{
    const u16 *ctrl = m->scn_ctrl;
    for (int sy = 0; sy < H; sy++) {
        int ty = (sy + Y0 - (s16)ctrl[5] - 8) & 511;
        for (int x = 0; x < W; x++) {
            int tx = (x - (s16)ctrl[2] + scn_dx) & 511;
            u16 attr = m->scn_ram[0x2000 + (ty >> 3) * 64 + (tx >> 3)];
            int px = tx & 7, py = ty & 7;
            if (attr & 0x4000) px ^= 7;
            if (attr & 0x8000) py ^= 7;
            u16 w = m->scn_ram[0x3000 + (attr & 0xff) * 8 + py];
            int p = ((w >> (15 - px)) & 1) << 1 | ((w >> (7 - px)) & 1);
            if (p) { pix[sy][x] = (u16)(((attr >> 8) & 0x3f) << 4 | p); pri[sy][x] |= prio; }
        }
    }
}

/* ---------------- TC0150ROD ---------------- */
/* one road (A or B) into a line buffer of pens with priority in bits 12-14, 0x8000 = transparent; position p is at index sw - 1 - p */
static void road_one(tz_machine *m, const u16 *e, u16 *line, int pri_body, int pri_l, int pri_r, bool draw, bool roadb, int margin)
{
    const int sw = W + 2 * margin, x_offs = 0xa7 - margin, palette_offs = 0xc0;
    u16 clipr = e[0], clipl = e[1], body = e[2];
    int palr = (clipr & 0x1000) >> 11, pall = (clipl & 0x1000) >> 11;
    int xoffset = body & 0x7ff, palb = (body & 0x1800) >> 11, colbank = (e[3] & 0xf000) >> 10, tile = e[3] & 0x3ff;
    const u8 *px = m->rom->road_px + ((u32)tile << 11);
    int center = 0x5ff - ((-xoffset + x_offs) & 0x7ff);
    int left = center - (clipl & 0x3ff), right = center + 1 + (clipr & 0x3ff);
    int begin = left + 1 < 0 ? 0 : left + 1, end = right > sw ? sw : right;
    int right_over = 0, left_over = 0;
    if (right < 0) { right_over = -right; right = 0; }
    if (left >= sw) { left_over = left - sw + 1; left = sw - 1; }
    bool bg_only = center > sw - 2 + 512;
    /* body */
    u16 color = (u16)((palette_offs + colbank + palb) << 4 | 4);
    int xi = (-xoffset + x_offs + begin) & 0x7ff;
    if ((!roadb || xi > 0x3ff) && draw && tile && begin < end) {
        u16 *o = line + sw - 1 - begin, pr = (u16)(pri_body << 12 | color);
        for (int i = begin; i < end; i++, o--, xi = (xi + 1) & 0x7ff) *o = (u16)(pr + px[xi]);
    }
    /* left edge */
    color = (u16)((palette_offs + colbank + pall) << 4 | 4);
    bool opaque = clipl & 0x8000;
    if (bg_only) {
        if (opaque && (draw || !roadb)) for (int i = 0; i < sw; i++) line[i] = color;
    } else if (left >= 0 && left < sw && draw) {
        xi = (511 - left_over) & 0x7ff;
        u16 *o = line + sw - 1 - left, pr = (u16)(pri_l << 12 | color);
        for (int i = left; i >= 0; i--, o++) {
            int p = px[xi];
            if (p) *o = (u16)(pr + p); else if (opaque) *o = color;
            xi--; if (roadb) { if (xi < 0) break; } else xi &= 0x7ff;
        }
    }
    /* right edge */
    color = (u16)((palette_offs + colbank + palr) << 4 | 4); opaque = clipr & 0x8000;
    if (right < sw && right >= 0 && draw) {
        xi = (512 + right_over) & 0x7ff;
        u16 *o = line + sw - 1 - right, pr = (u16)(pri_r << 12 | color);
        for (int i = right; i < sw; i++, o--) {
            int p = px[xi];
            if (p) *o = (u16)(pr + p); else if (opaque) *o = color;
            xi++; if (roadb) { if (xi > 0x3ff) break; } else xi &= 0x7ff;
        }
    }
}
/* road line sy of the picture: out[x + margin] for x = -margin .. W + margin - 1 gets a pen, or 0x8000 where there
   is no road. Returns 0 for a line without road, else 1 above the switch line (priority low), 2 below (high). */
int tz_road_raw(tz_machine *m, int sy, int margin, const u16 **a, const u16 **b)
{
    const u16 *ram = m->rod_ram;
    int ctrl = ram[0xfff], sw = W + 2 * margin;
    int a_base = -4 + ((ctrl & 0x300) << 2), b_base = -4 + ((ctrl & 0xc00) << 0);
    int switch_line = (ctrl & 0xff) + 1;
    static u16 la[W + 128], lb[W + 128];
    int y = sy + Y0;
    const u16 *ea = &ram[(a_base + y * 4) & 0xfff], *eb = &ram[(b_base + y * 4) & 0xfff];
    bool drawa = ea[0] || ea[1], drawb = (eb[0] || eb[1]) && (ctrl & 0x800);
    if (!drawa && !drawb) return 0;
    for (int i = 0; i < sw; i++) la[i] = 0x8000;
    if (drawb) for (int i = 0; i < sw; i++) lb[i] = 0x8000;
    int p[6] = { 1, 1, 2, 3, 3, 4 };    /* l-edge a, r-edge a, body a, l-edge b, r-edge b, body b */
    if (ea[2] & 0x2000) p[2] += 2;
    if (eb[2] & 0x2000) p[2] += 1;
    if (ea[1] & 0x2000) p[3] -= 1;
    if (eb[1] & 0x2000) p[3] -= 2;
    if (ea[0] & 0x2000) p[4] -= 1;
    if (eb[0] & 0x2000) p[4] -= 2;
    if (p[4] == 0) p[4]++;
    road_one(m, ea, la, p[2], p[0], p[1], drawa, false, margin);
    if (drawb) road_one(m, eb, lb, p[5], p[3], p[4], drawb, true, margin);     /* (B draws nothing when not drawn) */
    *a = la; *b = drawb ? lb : NULL;
    return y > switch_line ? 2 : 1;
}
/* One road straight to colours, as road_one draws it in pens. pr (may be NULL): what was drawn at each position, as
   priority + 1 (0: nothing). [lo, hi) grows by what is drawn. */
#define PUT(o, c, P) do { *(o) = (c); if (pr) pr[(o) - out] = (u8)((P) + 1); } while (0)
static void road_one_rgba(tz_machine *m, const u16 *e, u16 *out, u8 *pr, int pri_body, int pri_l, int pri_r, bool draw, bool roadb, int margin, const u16 *pal, int *lo, int *hi)
{
    const int sw = W + 2 * margin, x_offs = 0xa7 - margin, palette_offs = 0xc0;
    u16 clipr = e[0], clipl = e[1], body = e[2];
    int palr = (clipr & 0x1000) >> 11, pall = (clipl & 0x1000) >> 11;
    int xoffset = body & 0x7ff, palb = (body & 0x1800) >> 11, colbank = (e[3] & 0xf000) >> 10, tile = e[3] & 0x3ff;
    const u8 *px = m->rom->road_px + ((u32)tile << 11);
    int center = 0x5ff - ((-xoffset + x_offs) & 0x7ff);
    int left = center - (clipl & 0x3ff), right = center + 1 + (clipr & 0x3ff);
    int begin = left + 1 < 0 ? 0 : left + 1, end = right > sw ? sw : right;
    int right_over = 0, left_over = 0;
    if (right < 0) { right_over = -right; right = 0; }
    if (left >= sw) { left_over = left - sw + 1; left = sw - 1; }
    bool bg_only = center > sw - 2 + 512;
    /* body */
    const u16 *pc = pal + ((palette_offs + colbank + palb) << 4 | 4);
    int xi = (-xoffset + x_offs + begin) & 0x7ff;
    if ((!roadb || xi > 0x3ff) && draw && tile && begin < end) {
        u16 *o = out + sw - 1 - begin;
        if (!pr) for (int i = begin; i < end; i++, o--, xi = (xi + 1) & 0x7ff) *o = pc[px[xi]];
        else for (int i = begin; i < end; i++, o--, xi = (xi + 1) & 0x7ff) PUT(o, pc[px[xi]], pri_body);
        if (sw - end < *lo) *lo = sw - end; if (sw - begin > *hi) *hi = sw - begin;
    }
    /* left edge */
    pc = pal + ((palette_offs + colbank + pall) << 4 | 4);
    bool opaque = clipl & 0x8000;
    if (bg_only) {
        if (opaque && (draw || !roadb)) { for (int i = 0; i < sw; i++) PUT(out + i, pc[0], 0); *lo = 0; *hi = sw; }
    } else if (left >= 0 && left < sw && draw) {
        xi = (511 - left_over) & 0x7ff;
        u16 *o = out + sw - 1 - left;
        for (int i = left; i >= 0; i--, o++) {
            int p = px[xi];
            if (p) PUT(o, pc[p], pri_l); else if (opaque) PUT(o, pc[0], 0);
            xi--; if (roadb) { if (xi < 0) break; } else xi &= 0x7ff;
        }
        if (sw - 1 - left < *lo) *lo = sw - 1 - left; *hi = sw;
    }
    /* right edge */
    pc = pal + ((palette_offs + colbank + palr) << 4 | 4); opaque = clipr & 0x8000;
    if (right < sw && right >= 0 && draw) {
        xi = (512 + right_over) & 0x7ff;
        u16 *o = out + sw - 1 - right;
        for (int i = right; i < sw; i++, o--) {
            int p = px[xi];
            if (p) PUT(o, pc[p], pri_r); else if (opaque) PUT(o, pc[0], 0);
            xi++; if (roadb) { if (xi > 0x3ff) break; } else xi &= 0x7ff;
        }
        *lo = 0; if (sw - right > *hi) *hi = sw - right;
    }
}
#undef PUT
/* Both roads straight to colours: for a renderer with no use for pens (the 3DS). pal: a colour per pen, never 0;
   out: 0 where nothing is drawn. Returns as tz_road_raw; [*x0, *x1) holds everything drawn (and maybe some 0).
   Same picture as tz_road_line. */
int tz_road_rgba(tz_machine *m, int sy, int margin, const u16 *pal, u16 *out, int *x0, int *x1)
{
    const u16 *ram = m->rod_ram;
    int ctrl = ram[0xfff], sw = W + 2 * margin;
    int a_base = -4 + ((ctrl & 0x300) << 2), b_base = -4 + ((ctrl & 0xc00) << 0);
    int y = sy + Y0;
    const u16 *ea = &ram[(a_base + y * 4) & 0xfff], *eb = &ram[(b_base + y * 4) & 0xfff];
    bool drawa = ea[0] || ea[1], drawb = (eb[0] || eb[1]) && (ctrl & 0x800);
    *x0 = sw; *x1 = 0;
    if (!drawa && !drawb) return 0;
    memset(out, 0, sw * 2);
    int p[6] = { 1, 1, 2, 3, 3, 4 };    /* l-edge a, r-edge a, body a, l-edge b, r-edge b, body b */
    if (ea[2] & 0x2000) p[2] += 2;
    if (eb[2] & 0x2000) p[2] += 1;
    if (ea[1] & 0x2000) p[3] -= 1;
    if (eb[1] & 0x2000) p[3] -= 2;
    if (ea[0] & 0x2000) p[4] -= 1;
    if (eb[0] & 0x2000) p[4] -= 2;
    if (p[4] == 0) p[4]++;
    if (!drawb) { road_one_rgba(m, ea, out, NULL, p[2], p[0], p[1], true, false, margin, pal, x0, x1); return y > (ctrl & 0xff) + 1 ? 2 : 1; }
    static u8 pa[W + 128], pb[W + 128]; static u16 ob[W + 128];
    memset(pa, 0, sw); memset(pb, 0, sw);
    road_one_rgba(m, ea, out, pa, p[2], p[0], p[1], drawa, false, margin, pal, x0, x1);
    int lo = sw, hi = 0;
    road_one_rgba(m, eb, ob, pb, p[5], p[3], p[4], true, true, margin, pal, &lo, &hi);
    for (int i = lo; i < hi; i++) if (pb[i] && (!pa[i] || pb[i] > pa[i])) out[i] = ob[i];      /* B over A where higher */
    if (lo < *x0) *x0 = lo; if (hi > *x1) *x1 = hi;
    return y > (ctrl & 0xff) + 1 ? 2 : 1;
}
/* the two roads of a line made one: a pen, or 0x8000 for none */
static inline u16 road_merge(u16 a, u16 b)
{
    u16 v;
    if (a == 0x8000) v = b & 0x8fff;
    else if (b == 0x8000) v = a & 0x8fff;
    else v = ((b & 0x7000) > (a & 0x7000) ? b : a) & 0x8fff;
    return v < 0x7fff ? v : 0x8000;
}
u16 tz_road_merge(u16 a, u16 b) { return road_merge(a, b); }
int tz_road_line(tz_machine *m, int sy, u16 *out, int margin)
{
    const u16 *a, *b; int r = tz_road_raw(m, sy, margin, &a, &b), sw = W + 2 * margin;
    if (!r) return 0;
    for (int i = 0; i < sw; i++) out[i] = road_merge(a[i], b ? b[i] : 0x8000);
    return r;
}
/* how wide road A is on line sy (its clip distances), 0 if none: the 3DS takes 1/z from it */
int tz_road_width(tz_machine *m, int sy)
{
    const u16 *ram = m->rod_ram; int ctrl = ram[0xfff];
    const u16 *ea = &ram[(-4 + ((ctrl & 0x300) << 2) + (sy + Y0) * 4) & 0xfff];
    if (!(ea[0] || ea[1])) return 0;
    return (ea[0] & 0x3ff) + (ea[1] & 0x3ff);
}
static void draw_road(tz_machine *m, u8 low, u8 high)
{
    u16 line[W];
#ifndef __3DS__
    static long na, nb, nf; static int dbg = -1; if (dbg < 0) dbg = getenv("TZ_ROADSTAT") != NULL;
    static int test = -1; if (test < 0) test = getenv("TZ_ROADTEST") != NULL;
    if (test) { static u16 pal[0x1000]; static long bad, lines; for (int i = 0; i < 0x1000; i++) pal[i] = (u16)(i + 1);
        for (int mg = 0; mg <= 8; mg += 8) for (int sy = 0; sy < H; sy++) {
            u16 ref[W + 128], got[W + 128]; int x0, x1, r = tz_road_line(m, sy, ref, mg), g = tz_road_rgba(m, sy, mg, pal, got, &x0, &x1);
            lines++;
            if (r != g) { bad++; continue; }
            if (r) for (int i = 0; i < W + 2 * mg; i++) { u16 want = ref[i] == 0x8000 ? 0 : (u16)(ref[i] + 1); if (got[i] != want || (want && (i < x0 || i >= x1))) { bad++; break; } }
        }
        if (++nf % 100 == 0) printf("road rgba test: %ld bad of %ld lines\n", bad, lines); }
    static int bench = -1; if (bench < 0) bench = getenv("TZ_ROADBENCH") != NULL;
    if (bench) { static u16 pal[0x1000], out[W + 128]; static double ta, tb; static long la, lb; static int nb; for (int i = 0; i < 0x1000; i++) pal[i] = (u16)(i + 1);
        for (int sy = 0; sy < H; sy++) { const u16 *a, *b; int r = tz_road_raw(m, sy, 8, &a, &b); if (!r) continue; int x0, x1;
            clock_t t = clock(); for (int k = 0; k < 200; k++) tz_road_rgba(m, sy, 8, pal, out, &x0, &x1); double d = (double)(clock() - t) / CLOCKS_PER_SEC / 200;
            if (b) { tb += d; lb++; } else { ta += d; la++; } }
        if (++nb % 50 == 0) printf("road us/line: A only %.2f (%ld), with B %.2f (%ld)\n", la ? ta / la * 1e6 : 0, la, lb ? tb / lb * 1e6 : 0, lb); }
    if (dbg) { for (int sy = 0; sy < H; sy++) { const u16 *a, *b; int r = tz_road_raw(m, sy, 0, &a, &b); na += r != 0; nb += r && b; } if (++nf % 100 == 0) printf("road lines/frame %.1f, with B %.1f\n", na / (double)nf, nb / (double)nf); }
#endif
    for (int sy = 0; sy < H; sy++) {
        int r = tz_road_line(m, sy, line, 0); if (!r) continue;
        u8 pr = r == 2 ? high : low;
        for (int x = 0; x < W; x++) if (line[x] != 0x8000) { pix[sy][x] = line[x]; pri[sy][x] |= pr; }
    }
}

/* ---------------- sprites ---------------- */
static void zoom_chunk(tz_machine *m, int bank, u32 code, int rows, int color, bool fx, bool fy, int sx, int sy, int zw, int zh, u32 primask)
{
    if (zw <= 0 || zh <= 0) return;
    const u8 *src = m->rom->spr[bank] + (size_t)(code * rows % m->rom->spr_rows) * 16;
    int dx = (16 << 16) / zw, dy = (rows << 16) / zh;
    for (int j = 0; j < zh; j++) {
        int y = sy + j - Y0; if (y < 0 || y >= H) continue;
        int srow = (j * dy) >> 16; if (fy) srow = rows - 1 - srow;
        const u8 *s = src + srow * 16;
        for (int i = 0; i < zw; i++) {
            int x = sx + i; if (x < 0 || x >= W) continue;
            int scol = (i * dx) >> 16; if (fx) scol = 15 - scol;
            u8 p = s[scol]; if (!p) continue;
            if ((primask >> pri[y][x]) & 1) continue;
            pix[y][x] = (u16)(color << 4 | p); pri[y][x] = 31;
        }
    }
}
static void draw_sprites_chasehq(tz_machine *m, int y_offs)
{
    static const u32 primasks[2] = { 0xf0 | 1u << 31, 0xfc | 1u << 31 };
    const u16 *ram = m->spriteram;
    for (int offs = 0x400 - 4; offs >= 0; offs -= 4) {
        u16 d0 = ram[offs], d1 = ram[offs + 1], d2 = ram[offs + 2], d3 = ram[offs + 3];
        int tile = d3 & 0x7ff; if (!tile) continue;
        int zoomy = (d0 >> 9) + 1, y = d0 & 0x1ff, zoomx = (d1 & 0x7f) + 1, x = d2 & 0x1ff;
        int prio = d1 >> 15, color = (d1 >> 7) & 0xff; bool fy = d2 >> 15, fx = (d2 >> 14) & 1;
        y += y_offs + 128 - zoomy;
        if (x > 0x140) x -= 0x200;
        if (y > 0x140) y -= 0x200;
        int cols, bank; u32 map;
        if ((zoomx - 1) & 0x40) { cols = 8; bank = 0; map = (u32)tile << 6; }
        else if ((zoomx - 1) & 0x20) { cols = 4; bank = 1; map = ((u32)tile << 5) + 0x20000; }
        else { cols = 2; bank = 1; map = ((u32)tile << 4) + 0x30000; }
        for (int c = 0; c < cols * 8; c++) {
            int j = c / cols, k = c % cols;
            int px = fx ? cols - 1 - k : k, py = fy ? 7 - j : j;
            u16 code = m->rom->smap[(map + px + py * cols) & (m->rom->smap_words - 1)];
            if (code == 0xffff) continue;
            int cx = x + k * zoomx / cols, cy = y + j * zoomy / 8;
            int zx = x + (k + 1) * zoomx / cols - cx, zy = y + (j + 1) * zoomy / 8 - cy;
            zoom_chunk(m, bank, code, 16, color, fx, fy, cx, cy, zx, zy, primasks[prio]);
        }
    }
}
static void draw_sprites_sci(tz_machine *m, int y_offs)
{
    static const u32 primasks[2] = { 0xf0 | 1u << 31, 0xfc | 1u << 31 };
    const u16 *ram = m->spriteram;
    int start = 0x800 - (m->sci_spriteframe & 1) * 0x800;
    for (int offs = start + 0x800 - 4; offs >= start; offs -= 4) {
        u16 d0 = ram[offs], d1 = ram[offs + 1], d2 = ram[offs + 2], d3 = ram[offs + 3];
        int tile = d3 & 0x1fff; if (!tile) continue;
        int zoomy = ((d0 & 0x7e00) >> 9) + 1, y = d0 & 0x1ff, zoomx = (d1 & 0x3f) + 1, x = d2 & 0x1ff;
        int prio = d1 >> 15, color = (d1 >> 7) & 0xff; bool fy = d2 >> 15, fx = (d2 >> 14) & 1;
        y += y_offs + 64 - zoomy;
        if (x > 0x140) x -= 0x200;
        if (y > 0x140) y -= 0x200;
        u32 map = (u32)tile << 5;
        for (int c = 0; c < 32; c++) {
            int j = c / 4, k = c % 4;
            int px = fx ? 3 - k : k, py = fy ? 7 - j : j;
            u16 code = m->rom->smap[(map + px + py * 4) & (m->rom->smap_words - 1)];
            if (code == 0xffff) continue;
            int cx = x + k * zoomx / 4, cy = y + j * zoomy / 8;
            int zx = x + (k + 1) * zoomx / 4 - cx, zy = y + (j + 1) * zoomy / 8 - cy;
            zoom_chunk(m, 0, code, 8, color, fx, fy, cx, cy, zx, zy, primasks[prio]);
        }
    }
}

/* Space Gun: 191 sprites of 4x8 16x8 chunks (64x64 at full size, 7-bit zoom), the first in the list on top; MAME's
   spacegun_draw_sprites_16x8 */
static void draw_sprites_spacegun(tz_machine *m, int y_offs)
{
    static const u32 primasks[2] = { 0xf0 | 1u << 31, 0xfc | 1u << 31 };
    const u16 *ram = m->spriteram;
    for (int offs = 0; offs < 0x300 - 4; offs += 4) {
        u16 d0 = ram[offs], d1 = ram[offs + 1], d2 = ram[offs + 2], d3 = ram[offs + 3];
        int tile = d3 & 0x1fff; if (!tile) continue;
        int zoomy = (d0 >> 9) + 1, y = d0 & 0x1ff, zoomx = (d2 & 0x7f) + 1, x = d1 & 0x1ff;
        int prio = d1 >> 15, color = d2 >> 8; bool fx = (d1 >> 14) & 1, fy = d3 >> 15;
        y += y_offs;
        if (x > 0x140) x -= 0x200;
        if (y > 0x140) y -= 0x200;
        u32 map = (u32)tile << 5;
        for (int c = 0; c < 32; c++) {
            int j = c / 4, k = c % 4;
            int px = fx ? 3 - k : k, py = fy ? 7 - j : j;
            u16 code = m->rom->smap[(map + px + py * 4) & (m->rom->smap_words - 1)];
            int cx = x + k * zoomx / 4, cy = y + j * zoomy / 8;
            int zx = x + (k + 1) * zoomx / 4 - cx, zy = y + (j + 1) * zoomy / 8 - cy;
            zoom_chunk(m, 0, code, 8, color, fx, fy, cx, cy, zx, zy, primasks[prio]);
        }
    }
}

void tz_video_render(tz_machine *m, u32 *out, int pitch)
{
    if (m->game == TZ_SPACEGUN) {          /* no road; layers at priorities 1, 2, 4; the picture is mirrored (FLIP_X) */
        scn_dx = 20;
        int disable = m->scn_ctrl[6] & 0xf7, bottom = (m->scn_ctrl[6] & 8) >> 3;
#ifndef __3DS__
        { static int lm = -1; if (lm < 0) lm = getenv("TZ_LAYERS") ? (int)strtol(getenv("TZ_LAYERS"), NULL, 0) : 15;   /* debug: bottom, other, text, sprites */
          if (!(lm & 1)) disable |= 1 << bottom; if (!(lm & 2)) disable |= 1 << (bottom ^ 1); if (!(lm & 4)) disable |= 4; if (!(lm & 8)) disable |= 0x100; }
#endif
        memset(pix, 0, sizeof pix); memset(pri, 0, sizeof pri);
        if (!(disable & (1 << bottom))) draw_bg(m, bottom, true, 1);
        if (!(disable & (1 << (bottom ^ 1)))) draw_bg(m, bottom ^ 1, false, 2);
        if (!(disable & 4)) draw_text(m, 4);
        if (!(disable & 0x100)) draw_sprites_spacegun(m, 4);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { u16 c = m->pal[pix[y][x] & 0xfff]; out[y * pitch + (W - 1 - x)] = tz_rgb((u16)((c >> 10 & 31) | (c & 0x3e0) | (c & 31) << 10)); }   /* xRGB555 */
        return;
    }
    scn_dx = 16;
{
    int disable = m->scn_ctrl[6] & 0xf7, bottom = (m->scn_ctrl[6] & 8) >> 3;
    memset(pix, 0, sizeof pix); memset(pri, 0, sizeof pri);
    if (!(disable & (1 << bottom))) draw_bg(m, bottom, true, 0);
    if (!(disable & (1 << (bottom ^ 1)))) draw_bg(m, bottom ^ 1, false, 1);
    draw_road(m, 1, 2);
    if (!(disable & 4)) draw_text(m, 4);
    if (m->game == TZ_SCI) draw_sprites_sci(m, 6); else draw_sprites_chasehq(m, 7);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) out[y * pitch + x] = tz_rgb(m->pal[pix[y][x] & 0xfff]);
}
}
