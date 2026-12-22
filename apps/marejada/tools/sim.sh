#!/bin/sh
# Builds tools/sim.c (with AddressSanitizer: ASAN=1) and runs it from the app's folder.
cd "$(dirname "$0")/.." || exit 1
OUT=${TMPDIR:-/tmp}/mj_sim${ASAN:+_asan}
SRC="tools/sim.c main/mj_game.c main/mj_mem.c main/mj_model.c main/mj_pak.c main/mj_ras.c main/mj_sea.c main/mj_view.c main/mj_world.c"
if [ ! -x "$OUT" ] || [ -n "$(find main tools/sim.c -newer "$OUT" -name '*.[ch]' | head -1)" ]; then
    cc -O2 -g -Wall -Wextra -Wdouble-promotion ${ASAN:+-fsanitize=address,undefined} -o "$OUT" $SRC -lm || exit 1
fi
[ $# -gt 0 ] || exit 0
exec "$OUT" "$@"
