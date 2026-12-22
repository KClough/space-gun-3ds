/* ROM loading from MAME sets (chasehq.zip, nightstr.zip, sci.zip) and graphics decoding. BSD-3-Clause.
 * File names and layouts as in MAME's taito_z.cpp ROM definitions. */
#include "tz.h"
#include "miniz.h"
#include "miniz_zip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    const char *name;
    const char *main[4];          /* even 0, odd 0, even 0x40000, odd 0x40000; 0x20000 each */
    const char *sub[2]; u32 sub_half;
    const char *z80; u32 z80_size;
    const char *scn;
    const char *spra[4], *sprb[4];
    const char *road, *smap;
    const char *adpcma[3]; int nadpcma;
    const char *adpcmb;
    u32 spr_size;                 /* each sprite ROM (0 = 0x80000) */
    const char *eeprom;
} gamedef;

static const gamedef games[TZ_NGAMES] = {
    { "chasehq", { "b52-130.36", "b52-136.29", "b52-131.37", "b52-129.30" }, { "b52-132.39", "b52-133.55" }, 0x10000,
      "b52-137.51", 0x10000, "b52-29.27", { "b52-34.5", "b52-35.7", "b52-36.9", "b52-37.11" }, { "b52-30.4", "b52-31.6", "b52-32.8", "b52-33.10" },
      "b52-28.4", "b52-38.34", { "b52-115.71", "b52-114.72", "b52-113.73" }, 3, "b52-116.70" },
    { "nightstr", { "b91-45.bin", "b91-44.bin", "b91-43.bin", "b91-47.bin" }, { "b91-39.bin", "b91-40.bin" }, 0x20000,
      "b91-41.bin", 0x20000, "b91-11.bin", { "b91-04.bin", "b91-03.bin", "b91-02.bin", "b91-01.bin" }, { "b91-08.bin", "b91-07.bin", "b91-06.bin", "b91-05.bin" },
      "b91-10.bin", "b91-09.bin", { "b91-13.bin", "b91-12.bin" }, 2, "b91-14.bin" },
    { "sci", { "c09-37.43", "c09-38.40", "c09-42.38", "c09-39.41" }, { "c09-33.6", "c09-32.5" }, 0x10000,
      "c09-34.31", 0x20000, "c09-05.16", { "c09-04.52", "c09-02.54", "c09-03.53", "c09-01.55" }, { 0 },
      "c09-07.15", "c09-06.37", { "c09-14.42", "c09-13.43", "c09-12.44" }, 3, "c09-15.29" },
    /* Space Gun (World): no Z80 (the sub 68000 drives the YM2610), no road chip */
    { "spacegun", { "c57-18.62", "c57-20.74", "c57-17.59", "c57-22.73" }, { "c57-15+.27", "c57-16+.29" }, 0x20000,
      NULL, 0, "c57-06.52", { "c57-01.25", "c57-02.24", "c57-03.12", "c57-04.11" }, { 0 },
      NULL, "c57-05.36", { "c57-07.76" }, 1, "c57-08.75", 0x100000, "93c46.ic93" },
};

const char *tz_game_name(int g) { return g >= 0 && g < TZ_NGAMES ? games[g].name : "?"; }
int tz_game_from_name(const char *n) { for (int i = 0; i < TZ_NGAMES; i++) if (!strcasecmp(n, games[i].name)) return i; return -1; }

static void *zget(mz_zip_archive *z, const char *name, size_t want, char *err, size_t errn)
{
    int n = (int)mz_zip_reader_get_num_files(z);
    for (int i = 0; i < n; i++) {
        char fn[256]; mz_zip_reader_get_filename(z, i, fn, sizeof fn);
        if (strchr(fn, '/')) continue;                          /* clones' files live in sub-folders */
        if (strcasecmp(fn, name)) continue;
        size_t sz = 0; void *p = mz_zip_reader_extract_to_heap(z, i, &sz, 0);
        if (!p) { snprintf(err, errn, "could not unpack %s", name); return NULL; }
        if (want && sz != want) { snprintf(err, errn, "%s: %u bytes, expected %u", name, (unsigned)sz, (unsigned)want); free(p); return NULL; }
        return p;
    }
    snprintf(err, errn, "%s is missing from the zip", name);
    return NULL;
}

/* 4 ROMs of `size` bytes, each holding one bit plane as little-endian 16-bit rows: row r, pixel x = bit (15 - x) of that word */
static u8 *decode_sprites(u8 *planes[4], u32 size, u32 *rows_out)
{
    u32 rows = size / 2;
    u8 *o = malloc((size_t)rows * 16);
    if (!o) return NULL;
    for (u32 r = 0; r < rows; r++) {
        u16 w[4];
        for (int p = 0; p < 4; p++) w[p] = (u16)(planes[p][r * 2] | planes[p][r * 2 + 1] << 8);
        for (int x = 0; x < 16; x++) {
            int b = 15 - x;
            o[r * 16 + x] = (u8)(((w[0] >> b) & 1) << 3 | ((w[1] >> b) & 1) << 2 | ((w[2] >> b) & 1) << 1 | ((w[3] >> b) & 1));
        }
    }
    *rows_out = rows;
    return o;
}

bool tz_load_roms(tz_roms *r, int game, const char *zip_path, char *err, size_t errn)
{
    memset(r, 0, sizeof *r);
    r->game = game;
    const gamedef *g = &games[game];
    mz_zip_archive z; memset(&z, 0, sizeof z);
    if (!mz_zip_reader_init_file(&z, zip_path, 0)) { snprintf(err, errn, "could not open %s", zip_path); return false; }
    bool ok = false;
    u8 *t[4] = { 0 };
#define GET(dst, name, size) if (!((dst) = zget(&z, (name), (size), err, errn))) goto out
    /* main program: two pairs of 128 KB even/odd ROMs */
    r->main_size = 0x80000; r->main = malloc(r->main_size);
    for (int pair = 0; pair < 2; pair++) {
        GET(t[0], g->main[pair * 2], 0x20000); GET(t[1], g->main[pair * 2 + 1], 0x20000);
        for (u32 i = 0; i < 0x20000; i++) { r->main[pair * 0x40000 + i * 2] = t[0][i]; r->main[pair * 0x40000 + i * 2 + 1] = t[1][i]; }
        free(t[0]); free(t[1]); t[0] = t[1] = NULL;
    }
    r->sub_size = g->sub_half * 2; r->sub = malloc(r->sub_size);
    GET(t[0], g->sub[0], g->sub_half); GET(t[1], g->sub[1], g->sub_half);
    for (u32 i = 0; i < g->sub_half; i++) { r->sub[i * 2] = t[0][i]; r->sub[i * 2 + 1] = t[1][i]; }
    free(t[0]); free(t[1]); t[0] = t[1] = NULL;
    if (g->z80) { GET(r->z80, g->z80, g->z80_size); r->z80_size = g->z80_size; }
    if (g->eeprom) GET(r->eeprom, g->eeprom, 128);
    /* TC0100SCN: 8x8 4bpp packed, the ROM's 16-bit words byte-swapped (MAME's LOAD16_WORD_SWAP) */
    {
        u8 *raw; GET(raw, g->scn, 0x80000);
        u32 tiles = 0x80000 / 32; r->scn_size = tiles;
        r->scn = malloc((size_t)tiles * 64); r->scn_opaque = malloc(tiles);
        for (u32 tl = 0; tl < tiles; tl++) {
            int n = 0;
            for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
                u32 byte = tl * 32 + y * 4 + (x >> 1);
                u8 b = raw[byte ^ 1];
                u8 p = (x & 1) ? (b & 15) : (b >> 4);
                r->scn[tl * 64 + y * 8 + x] = p; n += p != 0;
            }
            r->scn_opaque[tl] = n == 0 ? 0 : n == 64 ? 2 : 1;
        }
        free(raw);
    }
    for (int bank = 0; bank < 2; bank++) {
        const char *const *names = bank ? g->sprb : g->spra;
        if (!names[0]) continue;
        u32 ssz = g->spr_size ? g->spr_size : 0x80000;
        for (int p = 0; p < 4; p++) GET(t[p], names[p], ssz);
        r->spr[bank] = decode_sprites(t, ssz, &r->spr_rows);
        for (int p = 0; p < 4; p++) { free(t[p]); t[p] = NULL; }
        if (!r->spr[bank]) { snprintf(err, errn, "out of memory"); goto out; }
    }
    {
        u8 *raw;
        if (g->road) {
        GET(raw, g->road, 0x80000);
        r->road_words = 0x40000; r->road = malloc(0x80000);
        for (u32 i = 0; i < r->road_words; i++) r->road[i] = (u16)(raw[i * 2] | raw[i * 2 + 1] << 8);
        free(raw);
        r->road_px = malloc(r->road_words * 8);
        if (!r->road_px) { snprintf(err, errn, "out of memory"); goto out; }
        for (u32 i = 0; i < r->road_words; i++) { u16 w = r->road[i]; for (int x = 0; x < 8; x++) { int b = 7 - x; r->road_px[i * 8 + x] = (u8)(((w >> (b + 8)) & 1) * 2 + ((w >> b) & 1)); } }
        }
        GET(raw, g->smap, 0x80000);
        r->smap_words = 0x40000; r->smap = malloc(0x80000);
        for (u32 i = 0; i < r->smap_words; i++) r->smap[i] = (u16)(raw[i * 2] | raw[i * 2 + 1] << 8);
        free(raw);
    }
    r->adpcma_size = 0x80000 * g->nadpcma; r->adpcma = malloc(r->adpcma_size);
    for (int i = 0; i < g->nadpcma; i++) { u8 *p; GET(p, g->adpcma[i], 0x80000); memcpy(r->adpcma + i * 0x80000, p, 0x80000); free(p); }
    GET(r->adpcmb, g->adpcmb, 0x80000); r->adpcmb_size = 0x80000;
    ok = true;
out:
    for (int i = 0; i < 4; i++) free(t[i]);
    mz_zip_reader_end(&z);
    return ok;
#undef GET
}
