/* Taito Z video on the New 3DS (citro3d): the same chips as src/video.c, drawn by the GPU. BSD-3-Clause, see LICENSE.
 * The texture layout helpers, the quad/batch scheme and the stereo shader follow the Lucky & Wild port (BSD-3-Clause).
 *
 *   tile layers  one 512x512 texture each (BG0, BG1, text); a cell is redone when its map word, its colours or
 *                (text) its character changes. Drawn as one quad per run of non-empty cells per group of lines
 *                with the same scroll.
 *   road         the CPU makes each line's pens (src/video.c tz_road_line), one texture row and one quad a line
 *   sprites      one texture per sprite (tile, size, colour), one quad each
 * Priorities: every layer writes its priority as depth; sprites are tested against it and only write colour.
 * Stereo: every corner has a depth d, 0 = at the screen, 1 = infinitely far; the shader moves it by the eye's
 *   shift times d. A road line's d comes from its width (width ~ 1/z), a sprite takes the d of the road line its
 *   bottom edge stands on (Night Striker's flying things: from their zoom), the sky is far, text at the screen. */
#include "video_3ds.h"
#include "tz_shbin.h"
#include <3ds.h>
#include <citro3d.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

tzv_stats tzv;
u64 tzv_part[6];      /* colours+cells, road, layers, sprites, submit */
bool tzv_skip;
float tzv_slider, tzv_strength = 1;
int tzv_gear = -1;
bool tzv_wide;                         /* the 320-pixel picture stretched across the 400-pixel screen (SELECT) */
bool tzv_sight; float tzv_sight_x, tzv_sight_y;     /* Space Gun: our own sight (picture pixels as shown) when the game draws none */
bool tzv_game_sight;                   /* the game drew its own sight this picture */
#define SG (TZ_GAME == TZ_SPACEGUN)
static const int scn_dx = SG ? 20 : 16;    /* 16 + the TC0100SCN's x offset (4 on Space Gun) */
void (*tzv_dump)(const char *f, ...);

#define W TZ_VIS_W
#define H TZ_VIS_H
#define Y0 TZ_VIS_Y0

/* ---------------- textures: where texel (x, y) lives. Row 0 is stored last, so v runs downwards ---------------- */
static const u8 zx[8] = { 0, 1, 4, 5, 16, 17, 20, 21 }, zy[8] = { 0, 2, 8, 10, 32, 34, 40, 42 };
static inline u32 blockat(u32 bx, u32 by, u32 bw, u32 bh) { return ((bh - 1 - by) * bw + bx) * 64; }   /* in 8x8 blocks */
static u8 zc[64];
static void cell_order(void) { for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) zc[y * 8 + x] = zx[x] + zy[7 - y]; }
static inline u32 texel(int x, int y, int bw, int bh) { return blockat(x >> 3, y >> 3, bw, bh) + zc[(y & 7) * 8 + (x & 7)]; }

/* ---------------- colours: 4096 entries, xBGR555 -> RGBA5551; changes followed per group of 16 ---------------- */
static u16 pal16[0x1000], palcopy[0x1000];
static u64 changed[4]; static bool any_changed, all_colours = true;
static void take_palette(tz_machine *m)
{
    any_changed = false; memset(changed, 0, sizeof changed);
    for (int g = 0; g < 256; g++) {
        if (!all_colours && !memcmp(&palcopy[g * 16], &m->pal[g * 16], 32)) continue;
        memcpy(&palcopy[g * 16], &m->pal[g * 16], 32);
        for (int i = g * 16; i < g * 16 + 16; i++) { u16 c = m->pal[i]; if (SG) c = (u16)((c >> 10 & 31) | (c & 0x3e0) | (c & 31) << 10);    /* Space Gun: xRGB */
            pal16[i] = (u16)((c & 31) << 11 | ((c >> 5) & 31) << 6 | ((c >> 10) & 31) << 1 | 1); }
        changed[g >> 6] |= 1ull << (g & 63); any_changed = true;
    }
    all_colours = false;
}
static inline bool col_changed(int g) { return changed[g >> 6] >> (g & 63) & 1; }

/* ---------------- quads ---------------- */
typedef struct { float x, y, z, u, v, d; } vert;
#define MAXQ 4000
static vert *vb[2], *vp; static int nq, slot; static u16 *ib;
enum { M_LAYER, M_OPAQUE, M_SPRITE, M_HUD };
typedef struct { C3D_Tex *tex; int first, count, mode; } batch;
static batch batches[1024]; static int nb;
static DVLB_s *dvlb; static shaderProgram_s prog; static int u_eye; static C3D_AttrInfo attr;
static int margin;      /* pixels drawn past the picture's sides, for the eyes' shift */

/* picture pixels -> the 400x240 screen, centred */
static void quad(C3D_Tex *t, int mode, float x0, float y0, float x1, float y1, int pri, float ua, float va, float ub, float vb_, float d0, float d1)
{
    if (nq >= MAXQ) { tzv.lost++; return; }
    if (!nb || batches[nb - 1].tex != t || batches[nb - 1].mode != mode) {
        if (nb == 1024) { tzv.lost++; return; }
        batches[nb++] = (batch){ t, nq, 0, mode };
    }
    batches[nb - 1].count++; if (mode != M_HUD) tzv.fill += (x1 - x0) * (y1 - y0) / (W * H);
    if (SG && mode != M_HUD) { float a = W - x1, b = W - x0; x0 = a; x1 = b; float q = ua; ua = ub; ub = q; }    /* Space Gun's picture is mirrored */
    if (tzv_wide) { x0 = x0 / 160 - 1; x1 = x1 / 160 - 1; } else { x0 = (x0 + 40) / 200 - 1; x1 = (x1 + 40) / 200 - 1; }
    y0 = 1 - y0 / 120; y1 = 1 - y1 / 120;
    float z = -(pri + 1) / 17.0f; vert *v = vp + nq++ * 4;
    v[0] = (vert){ x0, y0, z, ua, va, d0 }; v[1] = (vert){ x1, y0, z, ub, va, d0 };
    v[2] = (vert){ x0, y1, z, ua, vb_, d1 }; v[3] = (vert){ x1, y1, z, ub, vb_, d1 };
}

/* ---------------- tile layers ---------------- */
typedef struct { C3D_Tex tex; u32 key[4096]; u8 used[4096]; bool dirty; } layer;
static layer lay[3];            /* BG0, BG1, text */
static u16 chars[0x800];        /* the text layer's character RAM as last seen */
static void decode_bg(tz_machine *m, layer *L, int i, u16 attr, u16 code)
{
    const u16 *pal = &pal16[(attr & 0xff) << 4]; const u8 *src = &m->rom->scn[(u32)code * 64];
    u16 *o = (u16 *)L->tex.data + blockat(i & 63, i >> 6, 64, 64);
    int fx = attr & 0x4000 ? 7 : 0, fy = attr & 0x8000 ? 7 : 0; u8 used = 0;
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
        u8 p = src[(y ^ fy) * 8 + (x ^ fx)]; used |= p;
        u16 c = pal[p]; o[zc[y * 8 + x]] = p ? c : (u16)(c & ~1);       /* pen 0 keeps its colour for the opaque layer */
    }
    L->used[i] = used != 0; L->dirty = true; tzv.cells++;
}
static void update_bg(tz_machine *m, int n)
{
    layer *L = &lay[n]; const u16 *ram = m->scn_ram + (n ? 0x4000 : 0); u32 mask = m->rom->scn_size - 1;
    for (int i = 0; i < 4096; i++) {
        u16 attr = ram[i * 2], code = ram[i * 2 + 1] & mask; u32 k = (u32)attr << 16 | code;
        if (k != L->key[i] || col_changed(attr & 0xff)) { L->key[i] = k; decode_bg(m, L, i, attr, code); }
    }
}
static void update_text(tz_machine *m)
{
    layer *L = &lay[2]; static u8 ch_changed[256];
    for (int c = 0; c < 256; c++) { ch_changed[c] = memcmp(&chars[c * 8], &m->scn_ram[0x3000 + c * 8], 16) != 0; if (ch_changed[c]) memcpy(&chars[c * 8], &m->scn_ram[0x3000 + c * 8], 16); }
    for (int i = 0; i < 4096; i++) {
        u16 attr = m->scn_ram[0x2000 + i]; int ch = attr & 0xff, col = (attr >> 8) & 0x3f;
        if (attr == L->key[i] && !ch_changed[ch] && !col_changed(col)) continue;
        L->key[i] = attr;
        const u16 *pal = &pal16[col << 4]; u16 *o = (u16 *)L->tex.data + blockat(i & 63, i >> 6, 64, 64);
        int fx = attr & 0x4000 ? 7 : 0, fy = attr & 0x8000 ? 7 : 0; u8 used = 0;
        for (int y = 0; y < 8; y++) { u16 w = chars[ch * 8 + (y ^ fy)];
            for (int x = 0; x < 8; x++) { int px = x ^ fx, p = ((w >> (15 - px)) & 1) << 1 | ((w >> (7 - px)) & 1); used |= p; o[zc[y * 8 + x]] = p ? pal[p] : 0; } }
        L->used[i] = used != 0; L->dirty = true; tzv.cells++;
    }
}
/* lines sy0..sy1-1 show texel row ty0.. (one row of cells) from texel column tx0 at x = 0 */
static void layer_rows(layer *L, int mode, int pri, int sy0, int sy1, int tx0, int ty0, float d, bool all)
{
    int r = (ty0 & 511) >> 3, x = -margin, end = W + margin, run0 = 0; bool in = false;
    while (x < end) {
        int tx = tx0 + x, xe = x + 8 - (tx & 7); if (xe > end) xe = end;
        bool on = all || L->used[r * 64 + ((tx & 511) >> 3)];
        if (on && !in) { run0 = x; in = true; }
        if (!on && in) { quad(&L->tex, mode, run0, sy0, x, sy1, pri, (tx0 + run0) / 512.0f, (ty0 & 511) / 512.0f, (tx0 + x) / 512.0f, ((ty0 & 511) + sy1 - sy0) / 512.0f, d, d); in = false; }
        x = xe;
    }
    if (in) quad(&L->tex, mode, run0, sy0, end, sy1, pri, (tx0 + run0) / 512.0f, (ty0 & 511) / 512.0f, (tx0 + end) / 512.0f, ((ty0 & 511) + sy1 - sy0) / 512.0f, d, d);
}
static void draw_layer(tz_machine *m, int n, int mode, int pri, float d)
{
    const u16 *c = m->scn_ctrl; int g0 = 0, gtx = 0, gty = 0;
    for (int sy = 0; sy <= H; sy++) {
        int tx = 0, ty = 0;
        if (sy < H) {
            int Y = sy + Y0;
            if (n == 2) { tx = -(s16)c[2] + scn_dx; ty = Y - (s16)c[5] - 8; }
            else { int rs = (s16)m->scn_ram[(n ? 0x6200 : 0x6000) + ((Y - 8) & 0x1ff) % 256]; tx = -(s16)c[n] - rs + scn_dx; ty = Y - (s16)c[3 + n] - 8; }
            tx &= 511; ty &= 511;
        }
        if (sy == H || sy == 0 || tx != gtx || ty != ((gty + sy - g0) & 511) || (ty & 7) == 0) {
            if (sy > 0) layer_rows(&lay[n], mode, pri, g0, sy, gtx, gty, d, mode == M_OPAQUE);
            g0 = sy; gtx = tx; gty = ty;
        }
    }
}

/* ---------------- road: one texture row a line ---------------- */
static C3D_Tex roadtex; static float road_d[H]; static int road_pri[H], road_x0[H], road_x1[H];
static void make_road(tz_machine *m, bool stereo)
{
    /* depth from width (width ~ 1/z), each line against the nearest line of its part of the road. A run of lines
       that narrows going down is a tunnel's ceiling (near at the top): it goes against its own widest line; the
       floor (widening going down) against the widest floor line. */
    int wmax = 0, widths[H], ref[H];
    for (int sy = 0; sy < H; sy++) widths[sy] = tz_road_width(m, sy);
    for (int a = 0; a < H; ) {
        if (!widths[a]) { ref[a++] = 0; continue; }
        int b = a; while (b < H && widths[b]) b++;
        bool ceiling = b - a >= 8 && widths[a] > widths[b - 1] + 4;
        int mx = 0; for (int k = a; k < b; k++) if (widths[k] > mx) mx = widths[k];
        for (int k = a; k < b; k++) ref[k] = ceiling ? mx : -1;
        if (!ceiling && mx > wmax) wmax = mx;
        a = b;
    }
    for (int sy = 0; sy < H; sy++) {
        static u16 lin[512 + 8]; int n = W + 2 * margin, x0, x1;
        int r0 = ref[sy] < 0 ? wmax : ref[sy];
        float s = r0 && widths[sy] ? (float)widths[sy] / r0 : 0; road_d[sy] = stereo ? (s >= 1 ? 0 : s <= 0 ? 1 : 1 - s) : 0;
        int r = tz_road_rgba(m, sy, margin, pal16, lin, &x0, &x1); road_x0[sy] = road_x1[sy] = 0;
        u16 *o = (u16 *)roadtex.data + blockat(0, sy >> 3, 64, 32) + zy[7 - (sy & 7)];
        road_pri[sy] = r; if (!r) continue;
        for (int i = n; i < ((n + 7) & ~7); i++) lin[i] = 0;
        for (int x = 0; x < n; x += 8, o += 64) { const u16 *l = lin + x; o[0] = l[0]; o[1] = l[1]; o[4] = l[2]; o[5] = l[3]; o[16] = l[4]; o[17] = l[5]; o[20] = l[6]; o[21] = l[7]; }
        road_x0[sy] = x0 - margin; road_x1[sy] = x1 - margin; tzv.roadlines++;
    }
}
static void draw_road(void)
{
    for (int sy = 0; sy < H; sy++) if (road_pri[sy] && road_x1[sy] > road_x0[sy]) {
        float v = sy / 256.0f, u0 = (road_x0[sy] + margin) / 512.0f, u1 = (road_x1[sy] + margin) / 512.0f;
        quad(&roadtex, M_LAYER, road_x0[sy], sy, road_x1[sy], sy + 1, road_pri[sy], u0, v, u1, v + 1 / 256.0f, road_d[sy], road_d[sy]);
    }
}
/* the depth of what stands on screen line y: the road line there, else (above the road) far */
static float stand_d(int y)
{
    if (y >= H) y = H - 1; if (y < 0) return 1;
    for (int k = y; k >= 0 && k > y - 24; k--) if (road_pri[k]) return road_d[k];
    for (int k = y; k < H && k < y + 24; k++) if (road_pri[k]) return road_d[k];
    return 1;
}

/* ---------------- sprites ---------------- */
typedef struct { int x, y, w, h, pri, cols, rows, ch, bank, col; u32 map, key; bool fx, fy; float d; } sprite;
static sprite spr[1024]; static int nspr;
typedef struct { bool on; C3D_Tex tex; u32 key, used_at; int bytes; } sprtex;
#define SPRTEX 384
#define SPRBYTES (10 * 1024 * 1024)
static sprtex st[SPRTEX]; static int sprbytes; static u32 picture;
static int pot(int n) { int p = 8; while (p < n) p *= 2; return p; }
static void collect_sprites(tz_machine *m)
{
    const u16 *ram = m->spriteram; nspr = 0;
    if (SG) {          /* first in the list on top; 4x8 chunks of 16x8; zoom 1-128 both ways, top-left anchored */
        tzv_game_sight = false;
        for (int offs = 0; offs < 0x300 - 4; offs += 4) {
            u16 d0 = ram[offs], d1 = ram[offs + 1], d2 = ram[offs + 2], d3 = ram[offs + 3];
            int tile = d3 & 0x1fff; if (!tile) continue;
            sprite *s = &spr[nspr];
            int zoomy = (d0 >> 9) + 1, y = (d0 & 0x1ff) + 4, zoomx = (d2 & 0x7f) + 1, x = d1 & 0x1ff;
            if (x > 0x140) x -= 0x200; if (y > 0x140) y -= 0x200;
            s->x = x; s->y = y - Y0; s->w = zoomx; s->h = zoomy; s->pri = d1 >> 15 ? 1 : 3; s->cols = 4; s->rows = 8; s->ch = 8; s->bank = 0;
            s->map = (u32)tile << 5; s->fx = (d1 >> 14) & 1; s->fy = d3 >> 15; s->col = d2 >> 8;
            s->key = (u32)tile << 8 | (u32)s->col;
            if (s->x < W + margin && s->x + s->w > -margin && s->y < H && s->y + s->h > 0) { nspr++; if (s->col >= 0xf8) tzv_game_sight = true; }
        }
        return;
    }
    if (m->game == TZ_SCI) {
        int start = 0x800 - (m->sci_spriteframe & 1) * 0x800;
        for (int offs = start + 0x800 - 4; offs >= start; offs -= 4) {
            u16 d0 = ram[offs], d1 = ram[offs + 1], d2 = ram[offs + 2], d3 = ram[offs + 3];
            int tile = d3 & 0x1fff; if (!tile) continue;
            sprite *s = &spr[nspr];
            int zoomy = ((d0 & 0x7e00) >> 9) + 1, y = d0 & 0x1ff, zoomx = (d1 & 0x3f) + 1, x = d2 & 0x1ff;
            y += 6 + 64 - zoomy; if (x > 0x140) x -= 0x200; if (y > 0x140) y -= 0x200;
            s->x = x; s->y = y - Y0; s->w = zoomx; s->h = zoomy; s->pri = d1 >> 15 ? 1 : 3; s->cols = 4; s->rows = 8; s->ch = 8; s->bank = 0;
            s->map = (u32)tile << 5; s->fy = d2 >> 15; s->fx = (d2 >> 14) & 1;
            s->key = (u32)tile << 8 | ((d1 >> 7) & 0xff) | 3u << 30;
            if (s->x < W + margin && s->x + s->w > -margin && s->y < H && s->y + s->h > 0) nspr++;
        }
        return;
    }
    for (int offs = 0x400 - 4; offs >= 0; offs -= 4) {
        u16 d0 = ram[offs], d1 = ram[offs + 1], d2 = ram[offs + 2], d3 = ram[offs + 3];
        int tile = d3 & 0x7ff; if (!tile) continue;
        sprite *s = &spr[nspr];
        int zoomy = (d0 >> 9) + 1, y = d0 & 0x1ff, zoomx = (d1 & 0x7f) + 1, x = d2 & 0x1ff;
        y += 7 + 128 - zoomy; if (x > 0x140) x -= 0x200; if (y > 0x140) y -= 0x200;
        int type = (zoomx - 1) & 0x40 ? 0 : (zoomx - 1) & 0x20 ? 1 : 2;
        s->cols = 8 >> type; s->rows = 8; s->ch = 16; s->bank = type ? 1 : 0;
        s->map = type == 0 ? (u32)tile << 6 : type == 1 ? ((u32)tile << 5) + 0x20000 : ((u32)tile << 4) + 0x30000;
        s->x = x; s->y = y - Y0; s->w = zoomx; s->h = zoomy; s->pri = d1 >> 15 ? 1 : 3;
        s->fy = d2 >> 15; s->fx = (d2 >> 14) & 1; s->key = (u32)tile << 8 | ((d1 >> 7) & 0xff) | (u32)type << 30;
        if (s->x < W + margin && s->x + s->w > -margin && s->y < H && s->y + s->h > 0) nspr++;
    }
}
static void decode_sprite(tz_machine *m, sprtex *t, const sprite *s)
{
    const int bw = t->tex.width / 8, bh = t->tex.height / 8; const u16 *pal = &pal16[(s->key & 0xff) << 4];
    const u8 *gfx = m->rom->spr[s->bank]; u32 rows = m->rom->spr_rows;
    for (int c = 0; c < s->cols * s->rows; c++) {
        int cx = c % s->cols, cy = c / s->cols;
        u16 code = m->rom->smap[(s->map + c) & (m->rom->smap_words - 1)];
        for (int y = 0; y < s->ch; y++) {
            const u8 *src = code == 0xffff ? NULL : gfx + (size_t)(((u32)code * s->ch + y) % rows) * 16;
            int ty = cy * s->ch + y;
            for (int x = 0; x < 16; x++) { u8 p = src ? src[x] : 0; ((u16 *)t->tex.data)[texel(cx * 16 + x, ty, bw, bh)] = p ? pal[p] : 0; }
        }
    }
    C3D_TexFlush(&t->tex);
}
static bool drop_oldest(void)
{
    int o = -1; for (int i = 0; i < SPRTEX; i++) if (st[i].on && st[i].used_at != picture && (o < 0 || st[i].used_at < st[o].used_at)) o = i;
    if (o < 0) return false;
    C3D_TexDelete(&st[o].tex); st[o].on = false; sprbytes -= st[o].bytes; return true;
}
static sprtex *sprite_texture(tz_machine *m, const sprite *s)
{
    int freeat = -1; sprtex *t = NULL;
    for (int k = 0, i = s->key % SPRTEX; k < SPRTEX; k++, i = (i + 1) % SPRTEX) { if (st[i].on && st[i].key == s->key) { t = &st[i]; break; } if (!st[i].on && freeat < 0) freeat = i; }
    if (t) { if (col_changed(s->key & 0xff)) { decode_sprite(m, t, s); tzv.built++; } t->used_at = picture; return t; }
    if (freeat < 0) { if (!drop_oldest()) { tzv.lost++; return NULL; } for (freeat = 0; st[freeat].on; freeat++) ; }
    t = &st[freeat]; int w = pot(s->cols * 16), h = pot(s->rows * s->ch); t->bytes = w * h * 2;
    while (sprbytes + t->bytes > SPRBYTES || !C3D_TexInit(&t->tex, w, h, GPU_RGBA5551)) if (!drop_oldest()) { tzv.lost++; return NULL; }
    C3D_TexSetFilter(&t->tex, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    t->on = true; t->key = s->key; sprbytes += t->bytes; tzv.built++;
    decode_sprite(m, t, s); t->used_at = picture;
    return t;
}
static void sprite_depths(tz_machine *m, bool stereo)
{
    for (int i = 0; i < nspr; i++) {
        sprite *s = &spr[i]; s->d = 0;
        if (!stereo) continue;
        if (SG) {      /* zoom 64 = the arcade's nearest (the screen); smaller = farther (1/z). Walls are strips: the larger zoom. The sight (colours f8-ff) at the screen */
            int z = s->w > s->h ? s->w : s->h;
            s->d = s->col >= 0xf8 || z >= 64 ? 0 : 1 - z / 64.0f;
            continue;
        }
        if (m->game == TZ_NIGHTSTR) {           /* flying: nearer the bigger; what stands on the ground: its road line */
            float z = s->w / (s->cols * 16.0f); s->d = z >= 1 ? 0 : 1 - z;
            float g = stand_d(s->y + s->h - 1); if (g < s->d && s->y + s->h > H - 8) s->d = g;
        } else {
            s->d = stand_d(s->y + s->h - 1);
            /* the gauges (tachometer at the top, distance or turbo meter at the right edge, boost icon bottom left) are unscaled sprites: HUD */
            bool unscaled = s->w == s->cols * 16 && s->h == s->rows * s->ch;
            if (unscaled && (s->y + s->h <= 48 || s->x >= 288 || (s->x <= 16 && s->y + s->h >= 200))) s->d = 0;
            if (s->x >= 288 && s->w <= 32 && s->h >= 64) s->d = 0;            /* (Chase H.Q.'s meter is drawn a little scaled) */
        }
    }
}
static void draw_sprites(tz_machine *m)
{
    /* the arcade draws from the end of the list and the first drawn wins: here the last drawn wins, so start
       from the front; each sprite only writes colour, tested against the layers' priorities */
    for (int i = nspr - 1; i >= 0; i--) {
        const sprite *s = &spr[i]; sprtex *t = sprite_texture(m, s); if (!t) continue;
        float ua = 0, ub = s->cols * 16.0f / t->tex.width, va = 0, vb_ = s->rows * (float)s->ch / t->tex.height;
        if (s->fx) { float q = ua; ua = ub; ub = q; } if (s->fy) { float q = va; va = vb_; vb_ = q; }
        quad(&t->tex, M_SPRITE, s->x, s->y, s->x + s->w, s->y + s->h, s->pri, ua, va, ub, vb_, s->d, s->d); tzv.sprites++;
    }
    if (tzv_dump) for (int i = 0; i < nspr; i++) tzv_dump("  spr %08lx x %d y %d w %d h %d pri %d d %.2f\n", (unsigned long)spr[i].key, spr[i].x, spr[i].y, spr[i].w, spr[i].h, spr[i].pri, spr[i].d);
}

/* ---------------- the gear lever beside the picture ---------------- */
static C3D_Tex geartex[2];
static void make_gear(void)
{
    static u32 icon[16 * 40];
    for (int g = 0; g < 2; g++) {
        C3D_TexInit(&geartex[g], 16, 64, GPU_RGBA5551); C3D_TexSetFilter(&geartex[g], GPU_NEAREST, GPU_NEAREST);
        memset(geartex[g].data, 0, 16 * 64 * 2); tz_gear_icon(icon, g == 1);
        for (int y = 0; y < 40; y++) for (int x = 0; x < 16; x++) {
            u32 c = icon[y * 16 + x]; u16 v = 0;
            if (c >> 24) v = (u16)(((c & 0xff) >> 3) << 11 | ((c >> 8 & 0xff) >> 3) << 6 | ((c >> 16 & 0xff) >> 3) << 1 | 1);
            ((u16 *)geartex[g].data)[texel(x, y, 2, 8)] = v;
        }
        C3D_TexFlush(&geartex[g]);
    }
}

/* ---------------- Space Gun: our sight, a ring with a dot, 32x32 ---------------- */
static C3D_Tex sighttex;
static void make_sight(void)
{
    C3D_TexInit(&sighttex, 32, 32, GPU_RGBA5551); C3D_TexSetFilter(&sighttex, GPU_NEAREST, GPU_NEAREST); memset(sighttex.data, 0, 32 * 32 * 2);
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
        float dx = x - 15.5f, dy = y - 15.5f, r = sqrtf(dx * dx + dy * dy); u16 v = 0;
        if ((r > 9 && r < 12.5f) || r < 2) v = r > 11.2f || (r > 9 && r < 10.3f) ? 0x0001 : (u16)(4 << 11 | 31 << 6 | 8 << 1 | 1);   /* green with a black edge */
        if (r >= 12.5f && r < 13.5f) v = 0x0001;
        ((u16 *)sighttex.data)[texel(x, y, 4, 4)] = v;
    }
    C3D_TexFlush(&sighttex);
}

/* ---------------- the screen: one eye (2D) or two, 400x240 each ---------------- */
static C3D_RenderTarget *targets[2]; static int view = -1; static float shift;
static void set_view(int v)
{
    if (v == view) return;
    C3D_FrameSync(); for (int e = 0; e < 2; e++) if (targets[e]) { C3D_RenderTargetDelete(targets[e]); targets[e] = NULL; }
    gfxSet3D(v != 0);
    for (int e = 0; e < (v ? 2 : 1); e++) {
        targets[e] = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH16); if (!targets[e]) { tzv.lost++; continue; }
        C3D_RenderTargetSetOutput(targets[e], GFX_TOP, e ? GFX_RIGHT : GFX_LEFT, GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    }
    view = v; tzv.view = v;
}
static void submit(void)
{
    C3D_BindProgram(&prog); C3D_SetAttrInfo(&attr);
    C3D_BufInfo *bi = C3D_GetBufInfo(); BufInfo_Init(bi); BufInfo_Add(bi, vb[slot], sizeof(vert), 2, 0x10);
    C3D_CullFace(GPU_CULL_NONE);
    for (int i = 0; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));
    C3D_TexEnvSrc(C3D_GetTexEnv(0), C3D_Both, GPU_TEXTURE0, 0, 0); C3D_TexEnvFunc(C3D_GetTexEnv(0), C3D_Both, GPU_REPLACE);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    for (int e = 0; e < 2; e++) if (targets[e]) {
        C3D_RenderTargetClear(targets[e], C3D_CLEAR_ALL, 0x000000ff, 0); C3D_FrameDrawOn(targets[e]);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_eye, view ? (e ? shift : -shift) / 200 : 0, 0, 0, 0); int mode = -1;
        for (int i = 0; i < nb; i++) {
            const batch *b = &batches[i];
            if (b->mode != mode) {
                mode = b->mode;
                if (mode == M_HUD || tzv_wide) C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0); else C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 40, 240, 360);   /* the picture's sides */
                C3D_AlphaTest(mode != M_OPAQUE, GPU_GREATER, 0x7f);
                C3D_DepthTest(mode != M_HUD, GPU_GEQUAL, mode == M_SPRITE || mode == M_HUD ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
            }
            C3D_TexBind(0, b->tex);
            C3D_DrawElements(GPU_TRIANGLES, b->count * 6, C3D_UNSIGNED_SHORT, ib + b->first * 6);
        }
    }
}

void tzv_vblank(tz_machine *m)
{
    if (tzv_skip) return;
    shift = tzv_slider * tzv_strength * 7;                   /* pixels that an eye moves what is infinitely far */
    margin = tzv_slider > 0.02f ? (int)ceilf(shift) + 1 : 0;
    set_view(margin ? 1 : 0);
    u64 w0 = svcGetSystemTick(); C3D_FrameBegin(0); tzv.wait += svcGetSystemTick() - w0;    /* the GPU is done with every texture */
    u64 t = svcGetSystemTick();
    picture++; slot ^= 1; vp = vb[slot]; nq = nb = 0; tzv.fill = 0;
    tzv.sprites = tzv.built = tzv.cells = tzv.roadlines = 0;
    u64 q0 = svcGetSystemTick();
    take_palette(m);
    for (int i = 0; i < 3; i++) lay[i].dirty = false;
    update_bg(m, 0); update_bg(m, 1); update_text(m);
    for (int i = 0; i < 3; i++) if (lay[i].dirty) C3D_TexFlush(&lay[i].tex);
    u64 q1 = svcGetSystemTick(); tzv_part[0] += q1 - q0;
    if (!SG) { make_road(m, margin > 0); C3D_TexFlush(&roadtex); }
    u64 q2 = svcGetSystemTick(); tzv_part[1] += q2 - q1;
    int disable = m->scn_ctrl[6] & 0xf7, bottom = (m->scn_ctrl[6] & 8) >> 3;
    /* the sky and the far scenery are far; the text at the screen */
    /* (Space Gun: the bottom layer is the backdrop, far; the other is the control panel, at the screen. Priorities 0, 2, 4:
       its sprites of priority 1 go under the panel and over the backdrop, the others over both, under the text) */
    if (!(disable & (1 << bottom))) draw_layer(m, bottom, M_OPAQUE, 0, margin ? 1 : 0);
    if (!(disable & (1 << (bottom ^ 1)))) draw_layer(m, bottom ^ 1, M_LAYER, SG ? 2 : 1, margin && !SG ? 1 : 0);
    if (!SG) draw_road();
    if (!(disable & 4)) draw_layer(m, 2, M_LAYER, 4, 0);
    u64 q3 = svcGetSystemTick(); tzv_part[2] += q3 - q2;
    collect_sprites(m); sprite_depths(m, margin > 0); draw_sprites(m);
    tzv_part[3] += svcGetSystemTick() - q3;
    if (tzv_gear >= 0) quad(&geartex[tzv_gear], M_HUD, 332, 196, 348, 236, 15, 0, 0, 1, 40 / 64.0f, 0, 0);
    if (SG && tzv_sight && !tzv_game_sight) quad(&sighttex, M_HUD, tzv_sight_x - 16, tzv_sight_y - 16, tzv_sight_x + 16, tzv_sight_y + 16, 15, 0, 0, 1, 1, 0, 0);
    tzv.decode += svcGetSystemTick() - t; t = svcGetSystemTick();
    submit(); C3D_FrameEnd(0); tzv_part[4] += svcGetSystemTick() - t;
    tzv.build += svcGetSystemTick() - t; tzv.quads = nq; tzv.batches = nb;
}

void tzv_open(void)
{
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2);
    set_view(0);
    dvlb = DVLB_ParseFile((u32 *)tz_shbin, tz_shbin_size); shaderProgramInit(&prog); shaderProgramSetVsh(&prog, &dvlb->DVLE[0]);
    u_eye = shaderInstanceGetUniformLocation(prog.vertexShader, "eye");
    AttrInfo_Init(&attr); AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 3); AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 3);
    for (int i = 0; i < 2; i++) vb[i] = linearAlloc(MAXQ * 4 * sizeof(vert));
    ib = linearAlloc(MAXQ * 12);
    for (int i = 0; i < MAXQ; i++) { static const u8 q[6] = { 0, 2, 1, 1, 2, 3 }; for (int k = 0; k < 6; k++) ib[i * 6 + k] = i * 4 + q[k]; }
    cell_order();
    for (int i = 0; i < 3; i++) {
        C3D_TexInit(&lay[i].tex, 512, 512, GPU_RGBA5551); C3D_TexSetFilter(&lay[i].tex, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&lay[i].tex, GPU_REPEAT, GPU_REPEAT);
        memset(lay[i].key, 0xff, sizeof lay[i].key);
    }
    memset(chars, 0xff, sizeof chars);
    C3D_TexInit(&roadtex, 512, 256, GPU_RGBA5551); C3D_TexSetFilter(&roadtex, GPU_LINEAR, GPU_NEAREST);   /* linear: each road line moves by a fraction of a pixel in 3D; nearest made stepped edges. In 2D texel centres line up, so it is unchanged */ C3D_TexSetWrap(&roadtex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    make_gear(); make_sight();
}
void tzv_close(void) { C3D_Fini(); }      /* (no C3D_FrameSync: when HOME closes a suspended app no vblank comes, it would wait for ever) */
