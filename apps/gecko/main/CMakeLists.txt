idf_component_register(
    SRCS "gecko.c" "gk_world.c" "gk_game.c" "gk_render.c" "gk_tex.c" "gk_hud.c" "gk_gfx.c" "gk_pak.c" "gk_art.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the pixel loops is a #pragma in each of those files: the .so is
# compiled by elf_loader.cmake with -Os, and per-file options do not reach it.
