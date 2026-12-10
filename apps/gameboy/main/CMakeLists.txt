# The core (core/, gnuboy and its adapter) is NOT listed here: the .so takes
# every .c under main/ through project_so()'s GLOB_RECURSE. This list is the
# normal component build's, which only needs to compile the app.
idf_component_register(
    SRCS "gameboy.c" "gb_pad.c" "gb_run.c"
    INCLUDE_DIRS "." "core"
    REQUIRES lvgl
)
# -O2 for gnuboy is a #pragma in each of its files: the .so is compiled by
# elf_loader.cmake with -Os, and per-file options do not reach it.
