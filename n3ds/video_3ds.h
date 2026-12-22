#ifndef TZ_VIDEO_3DS_H
#define TZ_VIDEO_3DS_H
#include "tz.h"
#include <stdio.h>
typedef struct { int quads, batches, sprites, built, cells, roadlines, lost, view; float fill; u64 decode, build, wait; } tzv_stats;
extern tzv_stats tzv;
void tzv_open(void);
void tzv_close(void);
void tzv_vblank(tz_machine *m);                    /* makes and sends the picture of the machine as it is now */
extern bool tzv_skip;                              /* do not draw the next picture */
extern float tzv_slider, tzv_strength;             /* 3D: 0-1 from the slider; how deep, 1 = 7 pixels an eye */
extern int tzv_gear;
extern bool tzv_wide, tzv_sight, tzv_game_sight; extern float tzv_sight_x, tzv_sight_y;   /* Space Gun: SELECT; our sight */                               /* Chase H.Q.'s lever beside the picture: -1 none, 0 high, 1 low */
extern void (*tzv_dump)(const char *f, ...);      /* list the next picture's sprites through this */
#endif
