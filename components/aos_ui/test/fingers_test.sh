#!/bin/sh
# Compiles the tracker out of aos_gesture.c, as it is, against a made-up chip.
set -e
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
awk '/^#define TRACK_HOLD_MS/{on=1} /^bool aos_gesture_multitouch/{on=0} on' "$here/../aos_gesture.c" > "$tmp/tracker.inc"
cc -std=c11 -Wall -Wextra -I"$tmp" "$here/fingers_test.c" -o "$tmp/fingers_test" -lm
"$tmp/fingers_test"
