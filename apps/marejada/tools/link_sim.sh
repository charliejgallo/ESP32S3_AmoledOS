#!/bin/sh
# Builds tools/link_sim.c (with AddressSanitizer: ASAN=1) and runs it from the app's folder.
cd "$(dirname "$0")/.." || exit 1
OUT=${TMPDIR:-/tmp}/mj_link_sim${ASAN:+_asan}
SRC="tools/link_sim.c main/mj_net.c main/mj_game.c main/mj_mem.c main/mj_model.c main/mj_pak.c main/mj_ras.c main/mj_sea.c main/mj_view.c main/mj_world.c"
if [ ! -x "$OUT" ] || [ -n "$(find main tools/link_sim.c -newer "$OUT" -name '*.[ch]' | head -1)" ]; then
    cc -O2 -g -Wall -Wextra ${ASAN:+-fsanitize=address,undefined} -o "$OUT" $SRC -lm || exit 1
fi
[ $# -gt 0 ] || exit 0
exec "$OUT" "$@"
