/*
 * PAREJAS - the sprite sheet: every picture of every theme and its back, at
 * the card sizes of the four boards, into one PPM over the table colour.
 * Compiled with the simulator's LVGL headers and nothing else:
 *
 *   cc -O2 -DAOS_SIM -I apps/parejas/main -I components/aos_ui/include \
 *      -I sim -I sim/lvgl -DLV_CONF_INCLUDE_SIMPLE \
 *      apps/parejas/tools/pj_sheet.c apps/parejas/main/pj_draw.c \
 *      apps/parejas/main/pj_art.c -lm -o /tmp/pj_sheet
 *   /tmp/pj_sheet sheet.ppm && python3 tools/ppm2png.py sheet.ppm sheet.png
 */
#include "pj_art.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the one LVGL function the painter calls */
void lv_image_cache_drop(const void *src) { (void)src; }

static const int SIZES[4][2] = { { 74, 100 }, { 70, 78 }, { 60, 76 }, { 51, 61 } };

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : "pj_sheet.ppm";
    int cols = 17, pad = 6;
    int W = 0, H = 0;
    for (int s = 0; s < 4; s++) {
        int w = cols * (SIZES[s][0] + pad) + pad;
        if (w > W) W = w;
        H += PJ_THEMES * (SIZES[s][1] + pad) + pad * 2;
    }
    uint8_t *img = malloc((size_t)W * H * 3);
    for (int i = 0; i < W * H; i++) { img[i * 3] = 0x22; img[i * 3 + 1] = 0x22; img[i * 3 + 2] = 0x28; }
    int y = pad;
    for (int s = 0; s < 4; s++) {
        int cw = SIZES[s][0], ch = SIZES[s][1];
        pj_cv_t cv;
        pj_cv_init(&cv, cw, ch);
        for (int t = 0; t < PJ_THEMES; t++) {
            for (int k = 0; k < cols; k++) {
                pj_art_card(&cv, t, k == cols - 1 ? -1 : k);
                int x0 = pad + k * (cw + pad);
                for (int yy = 0; yy < ch; yy++) {
                    for (int xx = 0; xx < cw; xx++) {
                        const uint8_t *p = cv.px + (yy * cw + xx) * 4;
                        uint8_t *d = img + ((size_t)(y + yy) * W + x0 + xx) * 3;
                        for (int q = 0; q < 3; q++) d[q] = (uint8_t)((p[q] * p[3] + d[q] * (255 - p[3])) / 255);
                    }
                }
            }
            y += ch + pad;
        }
        y += pad;
        pj_cv_free(&cv);
    }
    FILE *f = fopen(out, "wb");
    if (!f) return 1;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img, 1, (size_t)W * H * 3, f);
    fclose(f);
    printf("%s: %dx%d\n", out, W, H);
    return 0;
}
