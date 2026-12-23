/* aos_flip.h on the Mac:
 *   cc -Wall -Wextra -fsanitize=address,undefined -Icomponents/aos_hal tools/flip_harness.c -o /tmp/fl && /tmp/fl */
#include "aos_flip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 368
#define H 448
static uint16_t img[H][W], glass[H][W];
static int bad;
#define CHECK(what, ok) do { bool_ = (ok); bad += !bool_; if (!bool_) printf("BAD %s\n", what); } while (0)
static int bool_;

/* what the panel does with a window and its pixels */
static void panel(int x0, int y0, int x1, int y1, const uint16_t *p)
{
    CHECK("window inside and even", x0 >= 0 && y0 >= 0 && x1 <= W && y1 <= H && !(x0 & 1) && !(y0 & 1) && !(x1 & 1) && !(y1 & 1));
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) glass[y][x] = *p++;
}

int main(void)
{
    /* in place and by copy, every length, aligned and not */
    for (size_t n = 0; n < 70; n++) for (int off = 0; off < 2; off++) {
        uint32_t raw[40] = {0};
        uint16_t *a = (uint16_t *)raw + off, b[70], c[70];
        for (size_t i = 0; i < n; i++) a[i] = b[i] = (uint16_t)(i * 263 + 1);
        aos_flip_pixels(a, n);
        aos_flip_copy(c, b, n);
        for (size_t i = 0; i < n; i++) CHECK("reverse", a[i] == b[n - 1 - i] && c[i] == b[n - 1 - i]);
    }
    /* the whole screen in LVGL's strips, then random even areas on top */
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) img[y][x] = (uint16_t)(y * W + x);
    static uint32_t buf[W * H / 2];
    srand(7);
    for (int k = 0; k < 23 + 400; k++) {
        int x0 = 0, x1 = W, y0 = k * 20, y1 = y0 + 20 > H ? H : y0 + 20;
        if (k >= 23) {
            x0 = rand() % (W / 2) * 2; x1 = x0 + 2 + rand() % ((W - x0) / 2) * 2;
            y0 = rand() % (H / 2) * 2; y1 = y0 + 2 + rand() % ((H - y0) / 2) * 2;
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) img[y][x] = (uint16_t)rand();
        }
        uint16_t *p = (uint16_t *)buf;
        for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) *p++ = img[y][x];
        aos_flip_pixels(buf, (size_t)(x1 - x0) * (size_t)(y1 - y0));
        aos_flip_rect(W, H, &x0, &y0, &x1, &y1);
        panel(x0, y0, x1, y1, (uint16_t *)buf);
    }
    int off = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) off += glass[H - 1 - y][W - 1 - x] != img[y][x];
    CHECK("the glass upside down is the picture", off == 0);
    printf(bad ? "%d BAD\n" : "all ok\n", bad);
    return bad != 0;
}
