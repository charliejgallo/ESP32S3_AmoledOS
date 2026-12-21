idf_component_register(
    SRCS "ritmo.c" "rt_song.c" "rt_songs.c" "rt_synth.c" "rt_draw.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl
)
# -O2 for the pixel and sample loops is a #pragma in rt_draw.c and rt_synth.c:
# the .so is compiled by elf_loader.cmake with -Os, and per-file options do
# not reach it.
