#!/bin/sh
# Compiles the faces' index out of aos_dynapp.c, as it is, over a folder of the Mac.
set -e
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
awk '/^#define FACE_FILE_MAX/{on=1} /^static void \*face_open/{on=0}
     /^#define FACES_IDX  /{on=1} /^\/\* No index \(the first boot/{on=0} on' "$here/../aos_dynapp.c" > "$tmp/idx.inc"
mkdir "$tmp/faces"
cc -std=gnu11 -Wall -Wextra -DAOS_FACES_DIR="\"$tmp/faces\"" -I"$tmp" "$here/faces_idx_test.c" -o "$tmp/faces_idx_test"
"$tmp/faces_idx_test"
