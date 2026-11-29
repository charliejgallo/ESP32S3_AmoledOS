/*
 * FLIPPER - the picture without LVGL: bakes the table and writes frames
 *
 *   cc -O2 -DFP_HARNESS -Iapps/flipper/main apps/flipper/tools/fp_preview.c \
 *      apps/flipper/main/fp_{table,phys,game,draw}.c -lm -o /tmp/fpv
 *   /tmp/fpv out_dir        -> table.ppm (the whole table), top.ppm, bottom.ppm
 *
 * No text (the masks come from LVGL in the app).
 */
#include "fp_draw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_ppm(const char *path, const uint16_t *be, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        const uint8_t *q = (const uint8_t *)&be[i];
        int v = (q[0] << 8) | q[1];
        uint8_t rgb[3] = { (uint8_t)(((v >> 11) & 31) * 255 / 31), (uint8_t)(((v >> 5) & 63) * 255 / 63),
                           (uint8_t)((v & 31) * 255 / 31) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    static fp_table_t t;
    static fp_game_t g;
    static fp_art_t a;
    fp_table_build(&t);
    if (!fp_game_init(&g, &t)) return 1;
    if (!fp_art_bake(&a, &t)) return 2;
    char p[512];
    snprintf(p, sizeof p, "%s/table.ppm", dir);
    write_ppm(p, a.bg, FP_W, FP_H);
    fp_game_new(&g);
    /* a moment of play: lamps lit, a ball on the left flipper, one on the ramp */
    g.top_lit[1] = 1;
    g.lane_lit[1] = 1;
    g.mult = 3;
    g.lock_lit = true;
    g.ph.down[OB_DROP1] = 1;
    g.ph.flip[1].ang = t.flip[1].up;
    g.ph.ball[0].state = BS_FREE;
    g.ph.ball[0].x = 150;
    g.ph.ball[0].y = 600;
    g.ph.ball[1].state = BS_RAMP;
    g.ph.ball[1].x = 175;
    g.ph.ball[1].y = 51;
    g.ph.ball[1].h = 46;
    g.ph.flash[OB_BUMP1] = 0.1f;
    static uint16_t fb[FP_SCR_W * FP_SCR_H];
    fp_view_t v = { 0, 0, 0, false, true };
    fp_render(&a, &g, &v, fb);
    snprintf(p, sizeof p, "%s/top.ppm", dir);
    write_ppm(p, fb, FP_SCR_W, FP_SCR_H);
    v.cam = FP_H - FP_SCR_H;
    fp_render(&a, &g, &v, fb);
    snprintf(p, sizeof p, "%s/bottom.ppm", dir);
    write_ppm(p, fb, FP_SCR_W, FP_SCR_H);
    fp_art_free(&a);
    fp_game_free(&g);
    return 0;
}
