#!/bin/zsh
# components/aos_hal/aos_spiffs_gc.c on the Mac, over the IDF's own SPIFFS.
set -e
D=${0:a:h}; R=$D/../..; I=${IDF_PATH:-$HOME/esp/esp-idf}/components/spiffs; O=$(mktemp -d)
# the linker's --wrap, done with names: the Mac's has none
F=(-O2 -g -fsanitize=address,undefined -fno-sanitize=alignment -w -include $D/shim/esp_log.h -I$D/shim -I$I/include -I$I/spiffs/src)
for v in real wrap; do
    cc $F -Dspiffs_gc_check=__real_spiffs_gc_check -c $I/spiffs/src/spiffs_gc.c -o $O/gc.o
    cc $F -Dspiffs_gc_check=__${v}_spiffs_gc_check $I/spiffs/src/spiffs_{cache,check,hydrogen,nucleus}.c $O/gc.o \
       $R/components/aos_hal/aos_spiffs_gc.c $D/test.c -o $O/$v
done
for s in 1 2 3 4 5 6; do $O/wrap $s 1 & $O/wrap $s 0 & done
$O/real 1 0 & $O/real 3 0 &
wait
