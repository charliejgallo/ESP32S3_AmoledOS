idf_component_register(
    SRCS "solitario.c" "sl_view.c" "sl_ui.c" "sl_art.c" "sl_game.c" "sl_solve.c" "sl_seeds.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
