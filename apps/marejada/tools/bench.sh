#!/bin/sh
# Builds the bench (with AddressSanitizer: ASAN=1) and runs it from the app's folder.
cd "$(dirname "$0")/.." || exit 1
OUT=${TMPDIR:-/tmp}/mj_bench${ASAN:+_asan}
SRC="tools/bench.c $(ls main/mj_*.c | grep -v -e mj_ui -e mj_audio -e mj_link)"
if [ ! -x "$OUT" ] || [ -n "$(find main tools/bench.c -newer "$OUT" -name '*.[ch]' | head -1)" ]; then
    cc -O2 -g -Wall -Wextra -Wdouble-promotion ${ASAN:+-fsanitize=address,undefined} -o "$OUT" $SRC -lm || exit 1
fi
exec "$OUT" "$@"
