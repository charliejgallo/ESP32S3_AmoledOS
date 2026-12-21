idf_component_register(
    SRCS "espectros.c" "es_orient.c" "es_game.c" "es_draw.c" "es_audio.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the pixel loops is a #pragma in es_draw.c: the .so is compiled by
# elf_loader.cmake with -Os, and per-file options do not reach it.
