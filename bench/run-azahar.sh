#!/usr/bin/env bash
# bench/run-azahar.sh <tag> <game> "<test.txt words>"   own Azahar (separate HOME, frame limit off); log in the HOME's sdmc/3ds/<dir>/ (spacegun/ or taitoz/)
# An empty test string runs the game normally (frame limit on). Stop it with: kill -9 $(cat bench/home-<tag>/pid)
set -euo pipefail
TAG=$1 G=$2 T=${3:-}; B="$(cd "$(dirname "$0")" && pwd)"; R="$(dirname "$B")"; H="$B/home-$TAG"; A="$H/Library/Application Support/Azahar"; SD="$A/sdmc/3ds"; D=taitoz; [ "$G" = spacegun ] && D=spacegun
mkdir -p "$A/config" "$SD/$D"
for p in $(pgrep -f "MacOS/azahar $SD/" || true); do kill -9 "$p"; done      # this HOME's earlier run (Azahar ignores TERM)
if [ -n "$T" ]; then L='s/^frame_limit=.*/frame_limit=0/;s/^frame_limit\\default=.*/frame_limit\\default=false/'; else L='s/^frame_limit=.*/frame_limit=100/'; fi
sed -e "$L" -e "s/^cpu_clock_percentage=.*/cpu_clock_percentage=${CLOCK:-100}/;s/^cpu_clock_percentage\\\\default=.*/cpu_clock_percentage\\\\default=false/" "$HOME/Library/Application Support/Azahar/config/qt-config.ini" > "$A/config/qt-config.ini"
cp "$R/n3ds/out/$G.3dsx" "$SD/"; [ -f "$SD/$D/$G.zip" ] || cp "$R/roms/$G.zip" "$SD/$D/"
rm -f "$SD/$D/$G-log.txt" "$SD/$D/$G-shot"*.ppm; if [ -n "$T" ]; then echo "$T" > "$SD/$D/$G-test.txt"; else rm -f "$SD/$D/$G-test.txt"; fi
open -n -g -a /Applications/Azahar.app --env HOME="$H" --env CFFIXED_USER_HOME="$H" --args "$SD/$G.3dsx"
for _ in $(seq 20); do p=$(pgrep -f "MacOS/azahar $SD/$G.3dsx" || true); [ -n "$p" ] && { echo "$p" > "$H/pid"; echo "$TAG pid $p"; exit 0; }; sleep 0.5; done; echo "no pid"; exit 1
