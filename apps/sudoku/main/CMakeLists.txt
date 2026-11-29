idf_component_register(
    SRCS "sudoku.c" "sd_core.c" "sd_gen.c" "sd_game.c" "sd_save.c" "sd_draw.c" "sd_ui.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
