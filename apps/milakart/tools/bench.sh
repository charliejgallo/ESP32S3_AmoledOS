#!/bin/bash
# Builds and runs tools/bench.c on the Mac.
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cc -O2 -std=gnu11 -Wall -Wextra ${SAN:+-fsanitize=$SAN -g} -I main -I ../../components/aos_ui/include -o "$T/bench" tools/bench.c main/kt_{render,tex,track,world,seen,mesh,models,mem,theme,game}.c -lm
"$T/bench" "$@"
