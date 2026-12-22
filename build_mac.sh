#!/usr/bin/env bash
# build_mac.sh [game] [interp|recomp|trace|check]   builds build/tz-<mode>-<game> (Mac host). recomp/check need build/gen/<game>/ (tools/recomp68k.py).
# trace = coverage tracer (src/trace.c with the instruction hook); check = the same script on the recompiled build
set -euo pipefail
cd "$(dirname "$0")"
G="${1:-chasehq}"; MODE="${2:-interp}"
M=third_party/musashi; O=build/obj-$MODE-$G; mkdir -p "$O"
CF="-O2 -g -w -Isrc -I$M -Ithird_party/miniz -Ithird_party/ymfm/src $(sdl2-config --cflags) -DTZ_SDL"
EXTRA=""; SRCS="src/machine.c src/cpu68k.c src/z80.c src/roms.c src/sound.c src/video.c src/input.c src/host.c src/idle.c src/gear_icon.c $M/m68kcpu.c $M/m68kops.c $M/m68kdasm.c $M/softfloat/softfloat.c third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c third_party/miniz/miniz_tinfl.c third_party/miniz/miniz_zip.c"
case $MODE in
  recomp) CF="$CF -DTZ_RECOMP -DTZ_IDLE_SKIP"; SRCS="$SRCS build/gen/$G/rc_main.c build/gen/$G/rc_sub.c";;
  trace) CF="$CF -DTZ_TRACE -DM68K_INSTRUCTION_HOOK=2 -DM68K_INSTRUCTION_CALLBACK(pc)=tz_trace_hook(pc) -include src/trace_hook.h"; SRCS="${SRCS/src\/host.c/src/trace.c}";;
  check) CF="$CF -DTZ_RECOMP -DTZ_IDLE_SKIP"; SRCS="${SRCS/src\/host.c/src/trace.c} build/gen/$G/rc_main.c build/gen/$G/rc_sub.c";;
esac
HDR=$(ls -t src/*.h | head -1)      # the newest header: everything is made again after a header changes
for s in $SRCS; do
  o="$O/$(echo $s | tr / _).o"
  if [ ! "$o" -nt "$s" ] || [ "$HDR" -nt "$o" ]; then echo "cc $s"; cc $CF -c "$s" -o "$o" & fi
done
c++ -O2 -w -std=c++17 -Ithird_party/ymfm/src -Isrc -c src/ym2610_glue.cpp -o $O/ymglue.o &
for f in ymfm_opn ymfm_adpcm ymfm_ssg ymfm_misc; do [ $O/$f.o -nt third_party/ymfm/src/$f.cpp ] || c++ -O2 -w -std=c++17 -c third_party/ymfm/src/$f.cpp -o $O/$f.o & done
wait
c++ $O/*.o $(sdl2-config --libs) -o build/tz-$MODE-$G
echo built build/tz-$MODE-$G
