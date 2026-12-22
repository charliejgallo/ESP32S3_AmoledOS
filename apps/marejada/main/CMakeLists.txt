idf_component_register(
    SRCS "marejada.c" "mj_audio.c" "mj_fx.c" "mj_game.c" "mj_hud.c" "mj_link.c" "mj_mem.c" "mj_model.c" "mj_net.c" "mj_pak.c" "mj_ras.c"
         "mj_scene.c" "mj_sea.c" "mj_ui.c" "mj_view.c" "mj_world.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
