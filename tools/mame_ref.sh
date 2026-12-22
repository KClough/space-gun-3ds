#!/bin/sh
# tools/mame_ref.sh <game> <frame list a,b,c>: MAME reference pictures into ref/<game>_<n>.png.
# No window and no focus taken: SDL's dummy video driver, windowed mode, no video output.
G=$1 L=$2; cd "$(dirname "$0")/../ref" || exit 1
rm -rf nvram; SDL_VIDEODRIVER=dummy TZ_PRESS="$TZ_PRESS" TZ_GAME=$G TZ_SHOTS=$L mame "$G" -rompath ../roms -window -video none -sound none -nothrottle \
  -skip_gameinfo -snapshot_directory . -snapname '%g/%i' -autoboot_script ../tools/mame_shots.lua >/dev/null 2>&1
