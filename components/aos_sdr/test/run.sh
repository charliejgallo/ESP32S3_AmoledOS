#!/bin/sh
# SDR - checks the FFT on the computer, under ASan and UBSan.
set -e
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/sdr_test_fft.$$"
trap 'rm -rf "$OUT" "$OUT.dSYM"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined \
   -fno-sanitize-recover=all ../sdr_fft.c test_fft.c -lm -o "$OUT"
"$OUT"
