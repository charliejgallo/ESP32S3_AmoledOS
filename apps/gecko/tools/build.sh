#!/bin/sh
# The test bench on the Mac: /tmp/gkb (see gk_bench.c)
cd "$(dirname "$0")"
M=../main
cc -O2 -g -Wall -Wextra -Wno-unused-parameter -DGK_HARNESS -I$M -o /tmp/gkb gk_bench.c \
   $M/gk_world.c $M/gk_game.c $M/gk_render.c $M/gk_tex.c $M/gk_gfx.c $M/gk_pak.c $M/gk_art.c -lm
