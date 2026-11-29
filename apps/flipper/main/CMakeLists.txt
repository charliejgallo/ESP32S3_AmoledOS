idf_component_register(
    SRCS "flipper.c" "fp_table.c" "fp_phys.c" "fp_game.c" "fp_draw.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the physics and the pixel loops is a #pragma in fp_phys.c and
# fp_draw.c: the .so is compiled by elf_loader.cmake with -Os, and per-file
# options do not reach it.
