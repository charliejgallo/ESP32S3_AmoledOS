#!/bin/bash
# Builds tools/link_sim.c and runs it: tools/link_sim.sh <circuit> <loss %> <delay ms>
# or, without arguments, all four circuits over four radios.
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cc -O2 -std=gnu11 -Wall -Wextra ${SAN:+-fsanitize=$SAN -g} -I main -I ../../components/aos_ui/include -o "$T/link_sim" tools/link_sim.c main/kt_{render,tex,track,world,seen,mesh,models,mem,theme,game,net}.c -lm
if [ $# -gt 0 ]; then "$T/link_sim" "$@"; exit; fi
BAD=0
for w in 0 1 2 3; do for r in "0 0" "10 40" "30 120" "50 200"; do "$T/link_sim" $w $r || BAD=1; done; done
exit $BAD
