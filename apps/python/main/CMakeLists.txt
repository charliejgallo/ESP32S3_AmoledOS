# The interpreter's sources are not listed: the .so takes them by
# project_so()'s GLOB_RECURSE. This list is the ordinary component build's,
# which only needs to compile the app.
idf_component_register(
    SRCS "py_app.c" "py_script.c" "py_rt.c" "py_embed.c" "py_term.c" "py_kbd.c" "py_pixel.c"
         "py_samples.c" "py_mono_16.c" "py_mono_20.c" "mod_aos.c" "mod_card.c" "mod_sys.c"
    INCLUDE_DIRS "." "upy"
    REQUIRES lvgl
)
