/* Controls to the games' input ports (MAME's taito_z.cpp input definitions). BSD-3-Clause. */
#include "input.h"

void tz_input_apply(tz_machine *m, const tz_controls *c)
{
    int st = (int)(0x80 + c->steer * 0x60);
    if (st < 0x20) st = 0x20; if (st > 0xe0) st = 0xe0;
    switch (m->game) {
    case TZ_CHASEHQ: case TZ_SCI: {
        bool coin_high = m->game == TZ_CHASEHQ;            /* Chase H.Q.'s coin inputs are active high */
        u8 in0 = 0xff, in1 = 0xff;
        if (coin_high) { in0 &= ~0x0c; if (c->coin) in0 |= 0x04; } else if (c->coin) in0 &= ~0x04;
        if (c->service) in0 &= ~0x10;
        if (c->brake) in0 &= ~0x20;
        if (m->game == TZ_SCI && c->fire) in0 &= ~0x02;
        if (c->turbo) in1 &= ~0x01;
        if (c->start) in1 &= ~0x08;
        if (!c->low_gear) in1 &= ~0x10;                 /* the shifter: a cleared bit is high gear */
        if (c->gas) in1 &= ~0x20;
        m->in0 = in0; m->in1 = in1; m->steer = (u8)st;
        break;
    }
    case TZ_SPACEGUN: {
        u8 in0 = 0xff, in2 = 0xff;
        if (c->fire3) in0 &= ~0x01;
        if (c->fire3_p2) in0 &= ~0x02;
        if (c->coin) in0 &= ~0x08;
        if (c->service) in0 &= ~0x10;
        if (c->start) in0 &= ~0x40;
        if (c->start2) in0 &= ~0x80;
        if (c->fire) in2 &= ~0x01;
        if (c->fire_p2) in2 &= ~0x02;
        if (c->fire2) in2 &= ~0x04;
        if (c->fire2_p2) in2 &= ~0x08;
        m->in0 = in0; m->in2 = in2;
        for (int p = 0; p < 2; p++) {           /* the ADC's full range spans the picture (GUN_X_REV: the X pot runs right to left) */
            float gx = c->gun_x[p], gy = c->gun_y[p];
            if (gx < 0) gx = 0; if (gx > 1) gx = 1; if (gy < 0) gy = 0; if (gy > 1) gy = 1;
            int x = (int)(gx * 255 + 0.5f), y = (int)(gy * 255 + 0.5f);
#ifndef GUN_X_REV
#define GUN_X_REV 1
#endif
            m->gun[p * 2] = (u8)(GUN_X_REV ? 255 - x : x); m->gun[p * 2 + 1] = (u8)y;
        }
        break;
    }
    case TZ_NIGHTSTR: {
        u8 in0 = 0xff, in2 = 0xff;
        if (c->coin) in0 &= ~0x20;
        if (c->service) in0 &= ~0x40;
        if (c->start) in2 &= ~0x01;
        if (c->fire) in2 &= ~0x40;
        if (c->fire2) in2 &= ~0x80;
        m->in0 = in0; m->in2 = in2;
        int x = (int)(0x80 + c->stick_x * 0x7f), y = (int)(0x80 - c->stick_y * 0x7f);   /* the Y axis is reversed */
        if (x < 0) x = 0; if (x > 255) x = 255; if (y < 0) y = 0; if (y > 255) y = 255;
        m->stick_x = (u8)x; m->stick_y = (u8)y;
        break;
    }
    }
    if (c->test) m->dswa &= ~0x04; else m->dswa |= 0x04;
}

/* Space Gun's part of the scripted play (Mac host --play and the 3DS test "play"): the gun sweeps the picture in
   steps of 1/255 (exact on both), the trigger in bursts, the bomb now and then */
void tz_sg_script(tz_controls *c, int f)
{
    int tx = f % 380, ty = f % 260; tx = tx < 190 ? tx : 380 - tx; ty = ty < 130 ? ty : 260 - ty;
    c->gun_x[0] = (26 + tx) / 255.0f; c->gun_y[0] = (38 + ty) / 255.0f; c->gun_x[1] = c->gun_y[1] = 128 / 255.0f;
    if (f > 700) c->fire2 = f % 1500 == 1000;
}
