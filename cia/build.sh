#!/usr/bin/env bash
# cia/build.sh <game>   n3ds/out/<game>-interp.elf -> <game>.cia, with the HOME menu banner, icon and title ID in cia/<game>/.
# Build the ELF first with INTERP=1 n3ds/build.sh <game>. Needs makerom (github.com/3DSGuy/Project_CTR): MAKEROM=<path> if it is not on the PATH.
set -euo pipefail
G="${1:-spacegun}"; cd "$(dirname "$0")/.."
case $G in spacegun) TID=000400000F7E1800;; *) echo "no CIA set up for $G"; exit 1;; esac
"${MAKEROM:-makerom}" -f cia -o $G.cia -elf n3ds/out/$G-interp.elf -rsf cia/$G/$G.rsf -icon cia/$G/icon.smdh -banner cia/$G/banner.bnr -exefslogo -target t
perl cia/check.pl $G.cia cia/$G/banner.bnr cia/$G/icon.smdh $TID
