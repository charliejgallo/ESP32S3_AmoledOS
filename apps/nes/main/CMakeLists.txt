# nofrendo (core/nofrendo) and its adapter (core/) are NOT listed here: the
# .so takes every .c under main/ through project_so()'s GLOB_RECURSE. This
# list is the normal component build's, which only needs to compile the app.
# The include directories reach project_so() too (apps/common.cmake).
idf_component_register(
    SRCS "nes.c"
    INCLUDE_DIRS "." "core" "core/nofrendo" "core/nofrendo/nes"
    REQUIRES lvgl
)
# -O2 for the core and the frame loop is a #pragma (core/nes_rg_shim.h,
# na_run.c): the .so is compiled by elf_loader.cmake with -Os, and per-file
# options do not reach it.
