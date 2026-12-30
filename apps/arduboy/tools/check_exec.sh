#!/bin/bash
# AmoledOS - Arduboy: may exec() (main/ab_avr.c) run from a copy? Looks at the
# compiled app: nothing in exec() may be relative to where the code is but its
# own jumps. So: no calls, and literals (l32r) only in the part that fills the
# handlers' table, which runs from the original.
#
#   tools/check_exec.sh [ab_avr.o]      after ./tools/build_apps.sh arduboy
#
# It reads the object the .so was linked from: the .so itself has no names.
set -e
cd "$(dirname "$0")/../../.."
so=${1:-$(find apps/arduboy/build/so_objs -name "*ab_avr*.o*" 2>/dev/null | head -1)}
od=$(ls -t ~/.espressif/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin/xtensa-esp32s3-elf-objdump | head -1)
[ -f "$so" ] || { echo "no compiled app"; exit 2; }
"$od" -d "$so" | awk -v so="$so" '
    /^[0-9a-f]+ <exec>:/     { on = 1; next }
    /^[0-9a-f]+ <exec_end>:/ { on = 0 }
    /^[0-9a-f]+ <.*>:/       { if (on) on = 0 }
    !on { next }
    { n++ }
    # the table is done when the function first returns to its end: the first
    # unconditional jump
    $3 == "j" && !table { table = 1; next }
    $3 ~ /^call/ { print "a call: " $0; bad = 1 }
    $3 == "l32r" && table { print "a literal: " $0; bad = 1 }
    $3 == "l32r" && !table { lit++ }
    END {
        if (!n) { print "exec() not found in " so; exit 2 }
        printf "%s: exec() has %d instructions, %d literals in the table part: %s\n", "ab_avr", n, lit, bad ? "CANNOT be copied" : "can be copied"
        exit bad
    }'
