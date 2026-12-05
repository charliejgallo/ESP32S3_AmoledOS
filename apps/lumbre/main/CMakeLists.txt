idf_component_register(
    SRCS "lumbre.c" "lmb_data.c" "lmb_gen.c" "lmb_fov.c" "lmb_game.c" "lmb_render.c"
         "lmb_ui.c" "lmb_input.c" "lmb_snd.c" "lmb_save.c" "lmb_pack.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
