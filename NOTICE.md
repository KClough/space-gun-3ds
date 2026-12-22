# Credits and licences

This project stands on other people's work. Please keep these notices with any copy.

| Part | From | Licence |
|---|---|---|
| Static 68000 recompiler (`tools/recomp68k.py`), the generated code's runtime (`src/cpu68k.c`), and the 3DS vertex shader (`n3ds/tz.v.pica`) | Adapted from the Lucky & Wild port by LUCKYnWILD | BSD-3-Clause: `third_party/LICENSE-LuckyWild.txt` |
| 68000 CPU semantics (`third_party/musashi`): template for each recompiled instruction, and the fallback interpreter | Musashi by Karl Stenerud | MIT: `third_party/musashi/LICENSE.txt` (SoftFloat: `third_party/musashi/softfloat/`) |
| YM2610 FM, SSG and ADPCM sound chip (`third_party/ymfm`) | ymfm by Aaron Giles | BSD-3-Clause: `third_party/ymfm/LICENSE` |
| Zip reading and PNG writing (`third_party/miniz`) | miniz by Rich Geldreich and others | MIT: `third_party/miniz/LICENSE` |
| Taito Z hardware behaviour (TC0100SCN tile layers, TC0150ROD road, TC0110PCR palette, sprite format and sprite map, TC0140SYT sound comms, memory maps, ROM file names and layouts; for Space Gun also the TC0510NIO, the 93C46 serial EEPROM (`eepromser.cpp`) and the ADC0809 (`adc0808.cpp`)) | MAME (`taito_z.cpp`, `taito_z_v.cpp`, `tc0100scn.cpp`, `tc0150rod.cpp`, `tc0140syt.cpp`; Nicola Salmoria, David Graves and others), used as the reference for the code in `src/` and for the comparison pictures | MAME's licence (BSD-3-Clause / GPL-2.0+ project). No MAME source is included here: the code was written for this project from its behaviour |
| Z80 sound CPU core, Taito Z machine, CPU renderer, citro3d renderer with stereo, gear-lever icon, test tools | Written for this project | BSD-3-Clause: `LICENSE` |

devkitPro (devkitARM, libctru, citro3d, picasso), SDL2 and MAME (for the reference pictures) are
tools used to build or check this project; they are not part of it.

## Not included, on purpose

This project holds **no game data**: no ROMs, no code or data made from them. Everything made
from a ROM set stays on the machine that made it and must never be shared:

- `build/gen/<game>/` (the translated game code, traces, program dumps),
- `n3ds/out/` and every `.3dsx`, `.elf` or Mac program built with that code,
- `ref/`, `ref2/`, `run/`, `bench/home-*` (pictures, sounds and logs of the games).

To use it you need your own legally obtained MAME sets `chasehq.zip`, `nightstr.zip` and `sci.zip`.

Chase H.Q., Night Striker and S.C.I. belong to Taito (Square Enix). This project is unofficial and has
no connection with Taito, with LUCKYnWILD or with MAME.
