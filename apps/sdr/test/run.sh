#!/bin/sh
# SDR - builds and runs the classifier's tests on the Mac, under ASan and UBSan.
#   apps/sdr/test/run.sh [fuzz iterations, 100000 by default]
set -e
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/sdr_test_classify.$$"
trap 'rm -rf "$OUT" "$OUT.dSYM"' EXIT
cc -std=c11 -Wall -Wextra -Werror -g -O1 -fno-omit-frame-pointer \
   -fsanitize=address,undefined -fno-sanitize-recover=all -I../main \
   ../main/classify.c ../../ble/main/bl_decode.c ../../ble/main/bl_names.c ../../ble/main/bl_crypt.c \
   test_classify.c -lm -o "$OUT"
"$OUT" "$@"
