/* Chase H.Q.'s gear lever, as a small picture: the cabinet has a real lever (low / high) beside the screen, so the
 * ports show where it is. Our own drawing. BSD-3-Clause, see LICENSE. */
#include "tz.h"

/* 16 x 40 RGBA8 (0xAABBGGRR), transparent around the plate */
void tz_gear_icon(u32 *o, bool low)
{
    static const char *const letters[2][5] = {
        { "X.X", "X.X", "XXX", "X.X", "X.X" },     /* H */
        { "X..", "X..", "X..", "X..", "XXX" },     /* L */
    };
    const u32 plate = 0xff3a3a3a, edge = 0xff8a8a8a, slot = 0xff101010, rod = 0xffc8c8c8, knob = 0xff2020d8, shine = 0xff9090ff, lit = 0xff40e0ff, dim = 0xff606060;
    for (int y = 0; y < 40; y++) for (int x = 0; x < 16; x++) {
        u32 c = 0;
        bool in = x >= 1 && x <= 14 && y >= 1 && y <= 38;
        bool corner = (x == 1 || x == 14) && (y == 1 || y == 38);
        if (in && !corner) c = (x == 1 || x == 14 || y == 1 || y == 38) ? edge : plate;
        if (x >= 7 && x <= 8 && y >= 10 && y <= 29) c = slot;                   /* the slot the lever moves in */
        o[y * 16 + x] = c;
    }
    for (int k = 0; k < 2; k++) {                                                 /* H at the top, L at the bottom */
        bool on = k ? low : !low; int y0 = k ? 32 : 3;
        for (int y = 0; y < 5; y++) for (int x = 0; x < 3; x++) if (letters[k][y][x] == 'X') o[(y0 + y) * 16 + 7 + x - 1] = on ? lit : dim;
    }
    int ky = low ? 25 : 14;                                                       /* the knob's middle */
    int ry0 = low ? 20 : ky, ry1 = low ? ky : 20;
    for (int y = ry0; y <= ry1; y++) for (int x = 7; x <= 8; x++) o[y * 16 + x] = rod;
    for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) {
        int d = x * x + y * y; if (d > 17) continue;
        int px = 8 + x, py = ky + y; if (px < 0 || px > 15) continue;
        o[py * 16 + px] = (x <= -1 && y <= -1 && d <= 5) ? shine : knob;
    }
}
