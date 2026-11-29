idf_component_register(
    SRCS "asteroides.c" "ast_game.c" "ast_bot.c" "ast_gfx.c" "ast_font.c" "ast_scene.c" "ast_bg.c"
         "ast_input.c" "ast_menu.c" "ast_audio.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
