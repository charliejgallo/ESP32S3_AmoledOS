idf_component_register(
    SRCS "arduboy.c" "ab_avr.c" "ab_files.c" "ab_pad.c" "ab_run.c" "ab_tinfl.c" "ab_zip.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the machine is a #pragma in ab_avr.c: the .so is compiled by
# elf_loader.cmake with -Os, and per-file options do not reach it.
