#!/usr/bin/env bash
# n3ds/build.sh <chasehq|nightstr|sci|spacegun>   builds n3ds/out/<game>.3dsx
# The game's code is translated first on this computer (needs your MAME set in roms/<game>.zip):
#   ./build_mac.sh <game> trace && build/tz-trace-<game> <game> roms/<game>.zip build/gen/<game>
#   python3 tools/recomp68k.py <game> build/gen/<game>
# This script does both when build/gen/<game>/rc_main.c is missing.
# INTERP=1 n3ds/build.sh <game>  builds n3ds/out/<game>-interp.3dsx without that step: the 68000s run in the Musashi
#   interpreter instead, so no ROM is needed and the output holds none of the game's code (the CI release build).
# CHECK=1 also makes null and misaligned accesses trap (Azahar lets both through, the console does not).
# devkitPro with devkitARM (a modern one: GCC 13 or later), libctru, citro3d and picasso: $DEVKITPRO, else /opt/devkitpro
# Never share the outputs of the translated build: they hold the game's code.
set -euo pipefail
G="${1:-chasehq}"
case $G in spacegun) GID=TZ_SPACEGUN; TITLE="Space Gun";; chasehq) GID=TZ_CHASEHQ; TITLE="Chase H.Q.";; nightstr) GID=TZ_NIGHTSTR; TITLE="Night Striker";; sci) GID=TZ_SCI; TITLE="S.C.I.";; *) echo "unknown game $G"; exit 1;; esac
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
ARM="$DEVKITPRO/devkitARM"; [ -d "$DEVKITPRO/devkitARM-r16-backup" ] && ARM="$DEVKITPRO/devkitARM-r16-backup"
export PATH="$ARM/bin:$DEVKITPRO/tools/bin:$PATH"
if [ "${INTERP:-0}" = 1 ]; then RCFLAG="-DTZ_FAST_FETCH"; RCSRC=""; OUTN="$G-interp"
else RCFLAG="-DTZ_RECOMP"; RCSRC="build/gen/$G/rc_main.c build/gen/$G/rc_sub.c"; OUTN="$G"; fi
[ "${CHECK:-0}" = 1 ] && OUTN="$OUTN-check"
B="$(cd "$(dirname "$0")" && pwd -P)"; S="$(dirname "$B")"; O="$B/out/obj-$OUTN"; mkdir -p "$O"; cd "$S"
if [ -n "$RCSRC" ] && [ ! -f build/gen/$G/rc_main.c ]; then
    [ -f roms/$G.zip ] || { echo "first time: put your $G.zip in roms/"; exit 1; }
    mkdir -p build/gen/$G; M=third_party/musashi
    [ -f build/rcinfo.so ] || cc -O1 -shared -fPIC -w -I$M tools/rcinfo.c $M/{m68kcpu,m68kops,m68kdasm}.c $M/softfloat/softfloat.c -o build/rcinfo.so
    ./build_mac.sh $G trace >/dev/null && build/tz-trace-$G $G roms/$G.zip build/gen/$G
    python3 tools/recomp68k.py $G build/gen/$G
fi
picasso -o "$O/tz.shbin" n3ds/tz.v.pica
(cd "$O" && cp tz.shbin tz_shbin && bin2s -H tz_shbin.h tz_shbin > tz_shbin.s)
A="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -mword-relocations -ffunction-sections -fdata-sections -D__3DS__ $RCFLAG -DTZ_IDLE_SKIP -DTZ_GAME=$GID -I$DEVKITPRO/libctru/include"
[ "${CHECK:-0}" = 1 ] && A="$A -fsanitize=null,alignment -fsanitize-undefined-trap-on-error"
INC="-Isrc -In3ds -I$O -Ithird_party/musashi -Ithird_party/miniz -Ithird_party/ymfm/src"
HDR=$(ls -t src/*.h n3ds/*.h | head -1)      # the newest header: everything is made again after a header changes
cat > "$O/cc.sh" <<X
o="$O/\$(echo \$1 | tr / _).o"; [ "\$o" -nt "\$1" ] && [ "\$o" -nt "$HDR" ] && exit 0
case \$1 in *.cpp) arm-none-eabi-g++ -std=gnu++17 $A -O2 -w $INC -c \$1 -o \$o;; *) arm-none-eabi-gcc -std=gnu11 $A -O2 -w -Werror=implicit-function-declaration $INC -c \$1 -o \$o;; esac || { rm -f \$o; echo FAILED \$1; exit 1; }
X
printf '%s\n' "$O/tz_shbin.s" $RCSRC src/{machine,cpu68k,z80,roms,sound,video,input,idle,gear_icon}.c third_party/musashi/{m68kcpu,m68kops}.c third_party/musashi/softfloat/softfloat.c third_party/miniz/{miniz,miniz_tdef,miniz_tinfl,miniz_zip}.c third_party/ymfm/src/{ymfm_opn,ymfm_adpcm,ymfm_ssg,ymfm_misc}.cpp src/ym2610_glue.cpp n3ds/main.c n3ds/video_3ds.c | xargs -P"${JOBS:-8}" -n1 sh "$O/cc.sh"
arm-none-eabi-g++ -specs=3dsx.specs -march=armv6k -mfloat-abi=hard -mtp=soft -Wl,--gc-sections "$O"/*.o -L"$DEVKITPRO/libctru/lib" -lcitro3d -lctru -lm -o "$B/out/$OUTN.elf"
if [ -f cia/$G/icon.smdh ]; then cp cia/$G/icon.smdh "$B/out/$OUTN.smdh"     # the CIA's HOME menu name and icon
else smdhtool --create "$TITLE" "Taito Z, stereo 3D" "Taito" "$DEVKITPRO/libctru/default_icon.png" "$B/out/$OUTN.smdh" >/dev/null 2>&1 || true; fi
3dsxtool "$B/out/$OUTN.elf" "$B/out/$OUTN.3dsx" $([ -f "$B/out/$OUTN.smdh" ] && echo --smdh="$B/out/$OUTN.smdh"); echo "built $B/out/$OUTN.3dsx"
