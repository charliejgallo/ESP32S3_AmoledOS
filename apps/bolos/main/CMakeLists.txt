idf_component_register(
    SRCS "bolos.c" "bo_play.c" "bo_draw.c" "bo_phys.c" "bo_game.c" "bo_swing.c" "bo_synth.c" "bo_audio.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the physics and the pixel loops is a #pragma in bo_phys.c and
# bo_draw.c: the .so is compiled by elf_loader.cmake with -Os, and per-file
# options do not reach it.
