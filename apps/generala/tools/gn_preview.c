/*
 * Generala - the dice and the cloth, off the watch.
 *
 *     cc -O2 -I../main gn_preview.c ../main/gn_dice.c -lm -o /tmp/gn_preview
 *     /tmp/gn_preview out.ppm
 *
 * Draws the cloth with the tray, the six faces at rest with different turns,
 * a few dice in the air and a row in the tray, composited the way LVGL does,
 * and times the drawing. It is where the dice's look was tuned without the
 * simulator.
 */
#include "gn_dice.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define W   368
#define H   448
#define CW  120
#define CH  140
#define AX  52
#define AY  68

static uint16_t bg[W * H];
static uint8_t  out[W * H * 3];

static void blit(const uint32_t *c, int x, int y)
{
    for (int j = 0; j < CH; j++) {
        for (int i = 0; i < CW; i++) {
            int sx = x + i, sy = y + j;
            if (sx < 0 || sy < 0 || sx >= W || sy >= H) {
                continue;
            }
            uint32_t p = c[j * CW + i];
            int a = (int)(p >> 24);
            uint8_t *o = &out[(sy * W + sx) * 3];
            o[0] = (uint8_t)((((p >> 16) & 255) * a + o[0] * (255 - a)) / 255);
            o[1] = (uint8_t)((((p >> 8) & 255) * a + o[1] * (255 - a)) / 255);
            o[2] = (uint8_t)(((p & 255) * a + o[2] * (255 - a)) / 255);
        }
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "/tmp/gn_preview.ppm";
    gn_felt_draw(bg, W, H, 14, 262, W - 28, 84);
    for (int i = 0; i < W * H; i++) {
        uint16_t p = bg[i];
        out[i * 3 + 0] = (uint8_t)(((p >> 11) & 31) << 3);
        out[i * 3 + 1] = (uint8_t)(((p >> 5) & 63) << 2);
        out[i * 3 + 2] = (uint8_t)((p & 31) << 3);
    }
    uint32_t *cv = calloc(CW * CH, 4);
    const float s = 28.0f;
    clock_t t0 = clock();
    int draws = 0;

    /* the six faces at rest, turned a bit each */
    for (int v = 1; v <= 6; v++) {
        gn_mat3_t m;
        gn_mat_face_up(&m, v, (v - 1) * 0.35f);
        memset(cv, 0, CW * CH * 4);
        gn_die_draw(cv, CW, CH, AX, AY, s, &m, 0.0f, 2, 1.0f, 0, NULL);
        draws++;
        int x = 62 + ((v - 1) % 3) * 112, y = 80 + ((v - 1) / 3) * 92;
        blit(cv, x - AX, y - AY);
        if (gn_mat_top(&m) != v) {
            printf("top of %d reads %d\n", v, gn_mat_top(&m));
        }
    }
    /* tumbling ones, over the tray */
    for (int k = 0; k < 2; k++) {
        gn_mat3_t m, r;
        gn_mat_face_up(&m, 3 + k, 0.4f);
        gn_mat_turn(&r, &m, 0.6f, 0.48f, 0.64f, 0.9f + k * 0.7f);
        memset(cv, 0, CW * CH * 4);
        gn_die_draw(cv, CW, CH, AX, AY, s, &r, 20.0f + k * 15, 1, 1.0f, 0, NULL);
        draws++;
        blit(cv, 100 + k * 170 - AX, 250 - AY);
    }
    /* the tray */
    for (int i = 0; i < 5; i++) {
        gn_mat3_t m;
        gn_mat_face_up(&m, 5, 0.0f);
        memset(cv, 0, CW * CH * 4);
        gn_die_draw(cv, CW, CH, AX, AY, s, &m, 0.0f, 2, 1.0f, 0, NULL);
        blit(cv, 184 + (i - 2) * 66 - AX, 304 - AY);
    }
    printf("%.2f ms per die on this machine\n",
           1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC / (draws + 5));

    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(out, 1, sizeof out, f);
    fclose(f);
    free(cv);
    return 0;
}
