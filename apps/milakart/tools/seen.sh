#!/bin/bash
# Works out what is seen from each stretch and writes main/kt_seen.c; with
# --check it only says whether the one there is still good. To run after any
# change of the land, the circuits, the props' models or the levels of detail.
set -e
cd "$(dirname "$0")/.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cc -O2 -std=gnu11 -ffp-contract=off -I main -I ../../components/aos_ui/include -o "$T/seen" tools/seen.c main/kt_render.c main/kt_tex.c \
    main/kt_track.c main/kt_mesh.c main/kt_models.c main/kt_mem.c main/kt_theme.c -lm
"$T/seen" > "$T/kt_seen.c"
if [ "$1" = --check ]; then
    cmp -s "$T/kt_seen.c" main/kt_seen.c && echo "kt_seen.c is good" || { echo "kt_seen.c is OLD: run tools/seen.sh"; exit 1; }
else
    mv "$T/kt_seen.c" main/kt_seen.c
    ls -l main/kt_seen.c
fi
