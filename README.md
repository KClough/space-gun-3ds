# Space Gun on the New 3DS (Taito Z), with stereo 3D

Taito's Space Gun (1990, MAME set `spacegun`) on the New Nintendo 3DS, with stereo 3D from the slider. This folder
started as a copy of the Taito Z port (Chase H.Q., Night Striker, S.C.I.; the notes on those follow below) and adds
the Space Gun board to it. Both 68000s are translated to C ahead of time; the picture is drawn by the 3DS GPU;
sound (YM2610 through ymfm) is mixed on the second core. New 3DS only.

**Holds no game code.** You need your own MAME set `spacegun.zip`. The translated build (`build/gen/`, and every
`.3dsx` built with it) holds the game's code: keep it to yourself. See `NOTICE.md`.

**Download:** the [Releases page](https://github.com/KClough/space-gun-3ds/releases) has `SpaceGun.cia` (HOME menu,
install with FBI) and `SpaceGun.3dsx` (Homebrew Launcher). GitHub builds both with `INTERP=1`: the 68000s run in the
Musashi interpreter instead of translated code, so the files hold none of the game's code and work with your own
`spacegun.zip` at `/3ds/spacegun/spacegun.zip`.

**Work in progress.** It runs on my New 3DS, but no game has been played from start to finish there. The
interpreter build (the download) runs great on my New 3DS too.

## What you need

- A New 3DS, New 3DS XL or New 2DS XL with custom firmware and the Homebrew Launcher. It hasn't been tested on an original 3DS.
- `/3ds/dspfirm.cdc` on the SD card (dumped with DSP1), for sound.
- Your own MAME ROM set (`spacegun.zip`).
- To build: [devkitPro](https://devkitpro.org) with a modern devkitARM (GCC 13 or later), libctru, citro3d and picasso,
  plus `python3` and `cc`. Only tried on a Mac.

## The board, compared with Chase H.Q.
- No Z80: the sub 68000 drives the YM2610 itself (0xc00000) and the pan registers (0xc20000). No road chip.
- 64 KB shared RAM; inputs through a TC0510NIO; a 93C46 EEPROM (16-bit) holds settings and high scores.
- Two light guns through an ADC0809 (end of conversion = sub CPU level 5). The X pot runs right to left.
- 191 sprites of 4x8 chunks of 16x8 (64x64 at full size, 7-bit zoom each way); the first in the list is on top.
- Colours are xRGB555; the TC0100SCN has an x offset of 4; the picture is mirrored (MAME's ORIENTATION_FLIP_X).
- The FM/ADPCM outputs are amplified 8x on the board (MAME's routes): the sound level matches MAME's.

## Stereo 3D
- Everything in the corridor is a sprite. Their zoom is 1/z: zoom 64 (the arcade's nearest) at the screen, smaller
  farther. Walls are drawn as narrow strips, so a sprite's depth comes from the larger of its two zooms.
- The grey backdrop (bottom tile layer) is far; the control panel (the other layer) and the text at the screen.
- The game's sight (colours f8-ff) and our own sight are at the screen.

## Controls (Space Gun)
| | |
|---|---|
| Touch screen | drag to move the sight (relative, like a mouse); holding the stylus fires |
| C-Stick or Circle Pad | move the sight |
| A | fire |
| L, R, ZL, ZR or B | bomb |
| X | the cabinet's pedal |
| START | coin, then start |
| SELECT | picture: pixel-exact (320 wide) or full width (400) |
| Y | holding the stylus fires: on / off |
| Left / Right | touch speed |
| Up / Down | 3D depth (20-200 %) |
| START + SELECT | quit |

The game shows its own sight only with a power-up (DIP "Always have gunsight power up" is off, as in MAME's
defaults). When it shows none, we draw a green ring where the gun points.

On the SD card: `/3ds/spacegun.3dsx` and `/3ds/spacegun/spacegun.zip`. The game's EEPROM is kept in
`/3ds/spacegun/spacegun-eeprom.bin`, our settings in `spacegun-depth.txt` (depth, touch speed, picture, hold to fire).

## Checks (Space Gun, 2026-12-21)
- Mac host vs MAME 0.288 (`tools/mame_ref.sh spacegun <frames>`): attract frames 0.00 % different where the demo is in
  step (300, 900, 1200, 4500-6000); elsewhere the demo runs a frame or two apart (the same 68000 timing detail as
  the other Taito Z games).
- Translated code vs interpreter: identical RAM hashes over a scripted 57120-frame session (attract, games for one and
  two players, test mode), 0 instructions interpreted. With the waiting-loop skips (both CPUs count D0 up to a
  constant; `src/idle.c` runs those loops with Musashi's own flag arithmetic): identical.
- Azahar vs Mac: RAM hash identical every 300 frames to frame 3000 of the scripted play; pictures the same except
  the GPU's sampling of zoomed sprites.
- Speed in Azahar at 160 % CPU clock (the console yardstick): 167-207 % in 2D, 157-205 % in 3D; the game 6-8 ms,
  the picture 2-3 ms a frame, sound 4.5-7 ms on core 2. Filled area 1-3 screens a picture on average.
- The interpreter build (`INTERP=1`, 2026-12-25): same RAM hashes as the translated code every 300 frames;
  127-155 % in 3D in Azahar at 160 %.

## Building the download yourself

```
INTERP=1 n3ds/build.sh spacegun   # -> n3ds/out/spacegun-interp.3dsx: no ROM needed, no game code inside
CHECK=1 ...                       # null and misaligned accesses trap (Azahar allows both, the console does not)
cia/build.sh spacegun             # n3ds/out/spacegun-interp.elf -> spacegun.cia (needs makerom)
```

`.github/workflows/3ds.yml` builds both on every push and publishes them for a `v*` tag.

---

# Taito Z on the New 3DS: Chase H.Q., Night Striker, S.C.I.

Three Taito Z arcade games (1988–89) on the New Nintendo 3DS, with stereo 3D from the slider. The games'
68000 code is translated to C ahead of time (a static recompiler adapted from the Lucky & Wild port), the
sound Z80 runs on its own small interpreter with ymfm for the YM2610, and the picture is drawn by the 3DS GPU
(citro3d): the two tile layers and the text layer as textured quads, the road one texture row a line, each
sprite one quad. Sound is mixed on the second CPU core. New 3DS only.

**Holds no game data.** You need your own MAME sets `chasehq.zip`, `nightstr.zip`, `sci.zip`. Everything built
from them (`build/gen/`, `n3ds/out/`, every `.3dsx`) holds the game's code: keep it to yourself. See `NOTICE.md`.

## Stereo 3D

- The road: each line at the depth its width gives (1/z): the near road at the screen, the horizon far.
- Sprites take the depth of the road line their bottom edge stands on. Night Striker's flying things take it
  from their zoom (bigger = nearer); what stands on the ground still uses the road.
- The sky and the scenery layers are far; the score, timer and other text at the screen. The gauges that are
  sprites (tachometer, distance or turbo meter, S.C.I.'s boost icon) are put at the screen too.
- Chase H.Q. and S.C.I.: D-pad up / down sets the depth (20–200 %).

## Controls

| | Chase H.Q. | S.C.I. | Night Striker |
|---|---|---|---|
| Circle Pad (or D-pad left/right) | steer | steer | fly (the analog stick; D-pad too) |
| A or ZR | gas | gas | fire |
| B or ZL | brake | brake | fire 2 |
| L | gear low/high (lever drawn right of the picture) | gear | fire 2 |
| R | turbo | turbo | fire |
| X / Y | turbo | gun | – |
| START | coin, then start | | |
| SELECT | coin | | |
| START + SELECT | quit | | |

The lever icon beside Chase H.Q.'s picture is our own drawing: the cabinet's shift lever, which MAME shows
from its artwork.

## Building

Mac, for the reference and the translated code:

```
./build_mac.sh <game> interp                     # plain interpreter, window or --headless runs
./build_mac.sh <game> trace && build/tz-trace-<game> <game> roms/<game>.zip build/gen/<game> 1 build/gen/<game>/hash_interp.txt
python3 tools/recomp68k.py <game> build/gen/<game>
./build_mac.sh <game> check && build/tz-check-<game> <game> roms/<game>.zip build/gen/<game> 1 out.txt   # must equal hash_interp.txt
```

3DS (devkitPro with a modern devkitARM, libctru, citro3d, picasso):

```
n3ds/build.sh <game>          # -> n3ds/out/<game>.3dsx (makes the translated code first if missing)
```

On the SD card: `/3ds/<game>.3dsx`, and the ROM set at `/3ds/taitoz/<game>.zip`.

## Checks

- **Pictures vs MAME** (`tools/mame_ref.sh <game> <frames>`, then `tools/cmp.py`): Chase H.Q. 0.67 % (only MAME's
  lever artwork), Night Striker and S.C.I. equal except for attract-mode timing drift of a frame or two
  (68000 instruction timing detail) and the zoom sampling of some sprites.
- **Translated code vs interpreter**: identical RAM hashes over a scripted 15-minute session per game (attract,
  several games, test mode), every instruction translated (0 interpreted).
- **Waiting loops skipped** (68000 polling loops; the Z80 sound driver's main loop, parked until something it
  can see changes): identical hashes and sound with and without the skip.
- **3DS vs Mac**: same pictures except the sprites' zoom sampling (the GPU scales each sprite as one quad).
- **Speed in Azahar** at 160 % CPU clock (the yardstick the Lucky & Wild port used for the console):
  Chase H.Q. 110–129 %, Night Striker 101–126 %, S.C.I. ~97–104 %, stereo on a little less.
  `bench/run-azahar.sh <tag> <game> "play prof frames 3000"` (`CLOCK=160` before it) writes
  `<game>-log.txt` with the time of each part.

Test words for `<game>-test.txt` next to the zip: `frames <n>`, `shot <n>` (`.ppm`, `r` = right eye),
`play` (scripted coin, start and driving), `prof`, `pace`, `skip <n>`, `stereo <percent>`, `flip <n>`.
