#!/bin/bash
# AmoledOS - Arduboy: the machine's tests, on the Mac. No watch, no simulator.
#
#   tools/test.sh [game.hex ...]
#
#  0. the cross against a panel that mixes up two fingers' heights;
#  1. random programs, the app's machine against P4OS's (ref/), instruction by
#     instruction and in slices: eight runs at a time, about ten seconds;
#  2. the test card (testcard.c), when there is an avr-gcc (Arduino's will do):
#     what the emulated processor computes against what the Mac does, and the
#     card run on both machines;
#  3. the games named, with random buttons, on both machines. None comes with
#     the repository.
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cc -O2 -w -o "$T/abtest" abtest.c ref/ref.c ../main/ab_avr.c || exit 1
bad=0; pids=()
cc -O2 -I../../../components/aos_ui/include -o "$T/cross" cross_test.c -lm && "$T/cross" || bad=1
for s in 1 2 3 4 5 6 7 8; do "$T/abtest" fuzz $s 500 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || bad=1; done

GCC=$(command -v avr-gcc || ls ~/Library/Arduino15/packages/arduino/tools/avr-gcc/*/bin/avr-gcc 2>/dev/null | tail -1)
if [ -n "$GCC" ]; then
    "$GCC" -mmcu=atmega32u4 -Os -Wall -o "$T/card.elf" testcard.c &&
        "${GCC%gcc}objcopy" -O ihex -R .eeprom "$T/card.elf" "$T/testcard.hex" || bad=1
    cc -O1 -fwrapv -o "$T/card" testcard.c && "$T/card" > "$T/mac.txt"
    "$T/abtest" uart "$T/testcard.hex" > "$T/avr.txt"
    if cmp -s "$T/mac.txt" "$T/avr.txt"; then echo "test card: the same sums as the Mac"; else echo "test card: DIFFERENT sums"; bad=1; fi
    "$T/abtest" game "$T/testcard.hex" 600 || bad=1
    [ -n "$KEEP_CARD" ] && cp "$T/testcard.hex" "$KEEP_CARD"
else
    echo "test card: SKIPPED, no avr-gcc"
fi
pids=()
for g in "$@"; do "$T/abtest" game "$g" 1500 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || bad=1; done
[ $bad = 0 ] && echo "all equal" || echo "THERE ARE DIFFERENCES"
exit $bad
