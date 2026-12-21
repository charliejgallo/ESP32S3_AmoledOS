/*
 * AmoledOS - Adiviná quién soy: the screen the others read. See ad_draw.h.
 */
#include "ad_draw.h"

#include <stdlib.h>
#include <string.h>

#define SW 368
#define SH 448
#define MK_W 1152             /* a 30-letter word on one line at 48 px fits */
#define MK_H 240              /* four lines */
#define MAX_LINES 4
#define MAX_BREAKS 12

bool ad_draw_init(ad_draw_t *d, lv_obj_t *parent)
{
    memset(d, 0, sizeof *d);
    d->scr_buf = malloc((size_t)SW * SH * 2);
    d->lg_buf = malloc((size_t)SW * SH * 2);
    d->mk_buf = malloc((size_t)MK_W * MK_H * 2);
    d->a8 = malloc((size_t)MK_W * MK_H);
    if (!d->scr_buf || !d->lg_buf || !d->mk_buf || !d->a8) {
        ad_draw_free(d);
        return false;
    }
    memset(d->scr_buf, 0, (size_t)SW * SH * 2);

    d->scr = lv_canvas_create(parent);
    lv_canvas_set_buffer(d->scr, d->scr_buf, SW, SH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(d->scr, 0, 0);
    lv_obj_remove_flag(d->scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(d->scr, LV_OBJ_FLAG_HIDDEN);

    d->lg = lv_canvas_create(parent);
    lv_canvas_set_buffer(d->lg, d->lg_buf, SW, SH, LV_COLOR_FORMAT_RGB565);
    lv_obj_add_flag(d->lg, LV_OBJ_FLAG_HIDDEN);
    d->lw = SW;
    d->lh = SH;

    d->mk = lv_canvas_create(parent);
    lv_canvas_set_buffer(d->mk, d->mk_buf, MK_W, MK_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_add_flag(d->mk, LV_OBJ_FLAG_HIDDEN);
    d->ok = true;
    return true;
}

void ad_draw_free(ad_draw_t *d)
{
    /* the canvases go with their parent; only the buffers are ours */
    free(d->scr_buf);
    free(d->lg_buf);
    free(d->mk_buf);
    free(d->a8);
    memset(d, 0, sizeof *d);
}

void ad_draw_show(ad_draw_t *d, bool on)
{
    if (!d->ok) {
        return;
    }
    if (on) {
        lv_obj_remove_flag(d->scr, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(d->scr, LV_OBJ_FLAG_HIDDEN);
    }
}

void ad_draw_begin(ad_draw_t *d, int quarter, lv_color_t bg)
{
    d->quarter = quarter & 3;
    int lw = d->quarter & 1 ? SH : SW, lh = d->quarter & 1 ? SW : SH;
    if (lw != d->lw) {
        lv_canvas_set_buffer(d->lg, d->lg_buf, lw, lh, LV_COLOR_FORMAT_RGB565);
        d->lw = lw;
        d->lh = lh;
    }
    uint16_t c = lv_color_to_u16(bg);
    int n = lw * lh;
    for (int i = 0; i < n; i++) {
        d->lg_buf[i] = c;
    }
}

void ad_draw_end(ad_draw_t *d)
{
    const uint16_t *s = d->lg_buf;
    uint16_t *o = d->scr_buf;
    const int N = SW * SH;
    switch (d->quarter) {
    case 0:
        memcpy(o, s, (size_t)N * 2);
        break;
    case 2:
        for (int i = 0; i < N; i++) {
            o[i] = s[N - 1 - i];
        }
        break;
    case 1:
        /* the logical is 448 wide; screen x = 367 - v, y = u */
        for (int by = 0; by < SH; by += 32) {
            for (int bx = 0; bx < SW; bx += 32) {
                for (int y = by; y < by + 32 && y < SH; y++) {
                    for (int x = bx; x < bx + 32 && x < SW; x++) {
                        o[y * SW + x] = s[(SW - 1 - x) * SH + y];
                    }
                }
            }
        }
        break;
    default:
        /* screen x = v, y = 447 - u */
        for (int by = 0; by < SH; by += 32) {
            for (int bx = 0; bx < SW; bx += 32) {
                for (int y = by; y < by + 32 && y < SH; y++) {
                    for (int x = bx; x < bx + 32 && x < SW; x++) {
                        o[y * SW + x] = s[x * SH + (SH - 1 - y)];
                    }
                }
            }
        }
        break;
    }
    lv_obj_invalidate(d->scr);
}

void ad_draw_rect(ad_draw_t *d, int x, int y, int w, int h, int radius, lv_color_t c, lv_opa_t opa)
{
    lv_layer_t layer;
    lv_canvas_init_layer(d->lg, &layer);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = c;
    r.bg_opa = opa;
    r.radius = radius;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };
    lv_draw_rect(&layer, &r, &a);
    lv_canvas_finish_layer(d->lg, &layer);
}

void ad_draw_text(ad_draw_t *d, const char *s, const lv_font_t *f, lv_color_t c,
                  int x, int y, int w, lv_text_align_t align)
{
    lv_layer_t layer;
    lv_canvas_init_layer(d->lg, &layer);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.text = s;
    l.font = f;
    l.color = c;
    l.align = align;
    lv_area_t a = { x, y, x + w - 1, y + lv_font_get_line_height(f) * 3 };
    lv_draw_label(&layer, &l, &a);
    lv_canvas_finish_layer(d->lg, &layer);
}

/* --- the big word --------------------------------------------------------- */

typedef struct {
    int  pos;                 /* byte index of the ' ' or '~' */
    bool hyphen;              /* '~': a '-' at the end of the line */
} brk_t;

/* the text of s[a..b) without its '~', plus a '-' if asked */
static int piece(const char *s, int a, int b, bool hyphen, char *out, int cap)
{
    int n = 0;
    for (int i = a; i < b && n < cap - 2; i++) {
        if (s[i] != '~') {
            out[n++] = s[i];
        }
    }
    if (hyphen) {
        out[n++] = '-';
    }
    out[n] = '\0';
    return n;
}

/* Breaks the word into lines: tries every choice of up to three breaks and
 * keeps the one that lets it be drawn the largest. */
static int layout(const char *s, const lv_font_t *f, int bw, int bh, int pitch,
                  char lines[MAX_LINES][64], int *best_w)
{
    brk_t br[MAX_BREAKS];
    int nb = 0, len = (int)strlen(s);
    for (int i = 0; i < len && nb < MAX_BREAKS; i++) {
        if (s[i] == ' ' || s[i] == '~') {
            br[nb].pos = i;
            br[nb].hyphen = s[i] == '~';
            nb++;
        }
    }
    float best = -1.0f;
    int best_n = 1;
    char tmp[MAX_LINES][64];
    /* choose k breaks, k = 0..3, as increasing indexes i < j < l */
    for (int k = 0; k <= 3 && k <= nb; k++) {
        int idx[3] = { 0, 1, 2 };
        for (;;) {
            int start = 0, maxw = 0;
            for (int L = 0; L <= k; L++) {
                int end = L < k ? br[idx[L]].pos : len;
                bool hy = L < k && br[idx[L]].hyphen;
                piece(s, start, end, hy, tmp[L], 64);
                lv_point_t sz;
                lv_text_get_size(&sz, tmp[L], f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
                int wd = sz.x;
                if (wd > maxw) {
                    maxw = wd;
                }
                start = end + 1;
            }
            float sx = (float)bw / (float)(maxw + 8);
            float sy = (float)bh / (float)(pitch * (k + 1) + 8);
            float sc = sx < sy ? sx : sy;
            sc *= 1.0f - 0.06f * (float)k;      /* fewer lines read faster */
            if (sc > best) {
                best = sc;
                best_n = k + 1;
                *best_w = maxw;
                memcpy(lines, tmp, sizeof tmp);
            }
            /* the next combination of k out of nb */
            int p = k - 1;
            while (p >= 0 && idx[p] == nb - k + p) {
                p--;
            }
            if (p < 0) {
                break;
            }
            idx[p]++;
            for (int q = p + 1; q < k; q++) {
                idx[q] = idx[q - 1] + 1;
            }
        }
    }
    return best_n;
}

static inline uint16_t blend565(uint16_t bg, uint16_t fg, int a)
{
    int r = ((fg >> 11) * a + (bg >> 11) * (255 - a)) / 255;
    int g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * (255 - a)) / 255;
    int b = ((fg & 31) * a + (bg & 31) * (255 - a)) / 255;
    return (uint16_t)(r << 11 | g << 5 | b);
}

int ad_draw_word(ad_draw_t *d, const char *upper, const lv_font_t *f48,
                 int x, int y, int w, int h, lv_color_t c, float max_scale)
{
    int lh = lv_font_get_line_height(f48);
    int pitch = lh * 86 / 100;
    char lines[MAX_LINES][64];
    int maxw = 0;
    int n = layout(upper, f48, w, h, pitch, lines, &maxw);

    /* the lines at 48 px, white on black, into the mask */
    int mw = maxw + 16, mh = pitch * (n - 1) + lh + 8;
    if (mw > MK_W) mw = MK_W;
    if (mh > MK_H) mh = MK_H;
    memset(d->mk_buf, 0, (size_t)MK_W * (size_t)mh * 2);
    lv_layer_t layer;
    lv_canvas_init_layer(d->mk, &layer);
    for (int i = 0; i < n; i++) {
        lv_draw_label_dsc_t l;
        lv_draw_label_dsc_init(&l);
        l.text = lines[i];
        l.font = f48;
        l.color = lv_color_white();
        l.align = LV_TEXT_ALIGN_CENTER;
        lv_area_t a = { 4, 4 + i * pitch, mw - 5, 4 + i * pitch + lh };
        lv_draw_label(&layer, &l, &a);
    }
    lv_canvas_finish_layer(d->mk, &layer);

    /* to alpha, thickened: the max over 3 px across and 2 down, which is
     * about what Montserrat Bold adds to the Medium; and the box it covers */
    int x0 = mw, x1 = -1, y0 = mh, y1 = -1;
    for (int yy = 0; yy < mh; yy++) {
        const uint16_t *row = d->mk_buf + yy * MK_W;
        const uint16_t *up = yy > 0 ? row - MK_W : row;
        uint8_t *o = d->a8 + yy * MK_W;
        for (int xx = 0; xx < mw; xx++) {
            int m = 0;
            for (int k = 0; k < 3; k++) {
                int sx = xx - k;
                if (sx < 0) break;
                int g1 = (row[sx] >> 5) & 63, g2 = (up[sx] >> 5) & 63;
                if (g1 > m) m = g1;
                if (g2 > m) m = g2;
            }
            o[xx] = (uint8_t)(m * 255 / 63);
            if (m > 8) {
                if (xx < x0) x0 = xx;
                if (xx > x1) x1 = xx;
                if (yy < y0) y0 = yy;
                if (yy > y1) y1 = yy;
            }
        }
    }
    if (x1 < x0) {
        return 0;
    }
    int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
    float sc = (float)w / (float)cw;
    if ((float)h / (float)ch < sc) sc = (float)h / (float)ch;
    if (sc > max_scale) sc = max_scale;
    int tw = (int)((float)cw * sc), th = (int)((float)ch * sc);
    int tx = x + (w - tw) / 2, ty = y + (h - th) / 2;

    /* scaled with a bilinear filter, then the edge steepened so that big
     * letters do not come out soft: a ramp of 'sc' pixels becomes ~1.3 */
    int32_t step = (int32_t)(65536.0f / sc);
    int k_num = (int)(sc * 0.75f * 256.0f);
    if (k_num < 256) k_num = 256;
    uint16_t fg = lv_color_to_u16(c);
    for (int py = 0; py < th; py++) {
        int ly = ty + py;
        if (ly < 0 || ly >= d->lh) continue;
        int32_t fy = (int32_t)(((int64_t)py * step) + step / 2 - 32768);
        if (fy < 0) fy = 0;
        int iy = fy >> 16, wy = (fy >> 8) & 255;
        if (iy >= ch - 1) { iy = ch - 2 < 0 ? 0 : ch - 2; wy = 255; }
        const uint8_t *r0 = d->a8 + (y0 + iy) * MK_W + x0;
        const uint8_t *r1 = ch > 1 ? r0 + MK_W : r0;
        uint16_t *out = d->lg_buf + ly * d->lw;
        for (int px = 0; px < tw; px++) {
            int lx = tx + px;
            if (lx < 0 || lx >= d->lw) continue;
            int32_t fx = (int32_t)(((int64_t)px * step) + step / 2 - 32768);
            if (fx < 0) fx = 0;
            int ix = fx >> 16, wx = (fx >> 8) & 255;
            if (ix >= cw - 1) { ix = cw - 2 < 0 ? 0 : cw - 2; wx = 255; }
            int a = (r0[ix] * (256 - wx) + r0[ix + 1] * wx) * (256 - wy) +
                    (r1[ix] * (256 - wx) + r1[ix + 1] * wx) * wy;
            a >>= 16;
            a = ((a - 128) * k_num >> 8) + 128;
            if (a <= 0) continue;
            if (a > 255) a = 255;
            out[lx] = a == 255 ? fg : blend565(out[lx], fg, a);
        }
    }
    /* the height of a capital: about 0.7 of the font's size */
    return (int)(34.0f * sc);
}
