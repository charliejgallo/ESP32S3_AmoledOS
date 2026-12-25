idf_component_register(
    SRCS "milakart.c" "kt_game.c" "kt_hud.c" "kt_link.c" "kt_mem.c" "kt_menu.c" "kt_mesh.c" "kt_models.c" "kt_net.c" "kt_render.c" "kt_save.c"
         "kt_seen.c" "kt_snd.c" "kt_tex.c" "kt_text.c" "kt_theme.c" "kt_track.c" "kt_world.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
