/* aos_font_rle.c against LVGL's own plain bitmaps, glyph by glyph:
 *   python3 tools/gen_fonts.py --test
 * which generates both kinds of every size, compiles this and runs it. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "lvgl.h"

#define P(n) extern const lv_font_t f_plain_##n, f_rle_##n;
FONTS
#undef P
#define P(n) { n, &f_plain_##n, &f_rle_##n },
static const struct { int px; const lv_font_t *plain, *rle; } fonts[] = { FONTS };

static uint8_t mem[2][128 * 128 + 64];

static double draw_all(const lv_font_t *f, lv_draw_buf_t *buf, int times)
{
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int t = 0; t < times; t++) for (uint32_t c = 0x20; c < 0x100; c++) {
        lv_font_glyph_dsc_t g = { 0 };
        if (!lv_font_get_glyph_dsc(f, &g, c, 0)) continue;
        g.resolved_font->get_glyph_bitmap(&g, buf);
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    return ((b.tv_sec - a.tv_sec) * 1e6 + (b.tv_nsec - a.tv_nsec) / 1e3) / times;
}

int main(void)
{
    lv_init();
    int bad = 0;
    for (size_t i = 0; i < sizeof fonts / sizeof *fonts; i++) {
        int n = 0, wrong = 0;
        lv_draw_buf_t buf[2];
        for (uint32_t c = 0x20; c < 0x10000; c++) {
            lv_font_glyph_dsc_t a = { 0 }, b = { 0 };
            bool ha = lv_font_get_glyph_dsc(fonts[i].plain, &a, c, 0);
            bool hb = lv_font_get_glyph_dsc(fonts[i].rle, &b, c, 0);
            if (!ha && !hb) continue;
            n++;
            if (ha != hb || a.box_w != b.box_w || a.box_h != b.box_h || a.adv_w != b.adv_w ||
                a.ofs_x != b.ofs_x || a.ofs_y != b.ofs_y) { wrong++; continue; }
            if (!a.box_w || !a.box_h) continue;
            for (int k = 0; k < 2; k++) {
                memset(mem[k], 0xA5, sizeof mem[k]);       /* also catches writing past the end */
                lv_draw_buf_init(&buf[k], a.box_w, a.box_h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO,
                                 lv_draw_buf_align(mem[k], LV_COLOR_FORMAT_A8), sizeof mem[k] - 64);
            }
            fonts[i].plain->get_glyph_bitmap(&a, &buf[0]);
            fonts[i].rle->get_glyph_bitmap(&b, &buf[1]);
            if (memcmp(buf[0].data, buf[1].data, sizeof mem[0] - 64)) wrong++;
        }
        double tp = draw_all(fonts[i].plain, &buf[0], 400), tr = draw_all(fonts[i].rle, &buf[1], 400);
        printf("%2d px: %d glyphs, %d wrong; all of Latin-1: plain %.0f us, rle %.0f us\n",
               fonts[i].px, n, wrong, tp, tr);
        bad += wrong + (n < 200);
    }
    puts(bad ? "BAD" : "all ok");
    return bad != 0;
}
