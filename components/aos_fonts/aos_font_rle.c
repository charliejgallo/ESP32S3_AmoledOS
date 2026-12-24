/*
 * The bitmaps of the big sizes are stored run-length encoded (lv_font_conv's
 * own format, without its prefilter): 48 px goes from 213 KB to 90.
 *
 * LVGL can read them (LV_USE_FONT_COMPRESSED), but it does so through a state
 * machine called once per pixel, with a malloc per glyph. This decoder works
 * by runs instead, straight into the glyph's buffer: it costs about what
 * unpacking the plain bitmap does. tools/font_rle_harness.c checks both.
 *
 * The stream, 4 bits per pixel, most significant bit first:
 *   - a value; if it equals the one before, a repetition follows
 *   - repetition: one 1 bit per further equal pixel, a 0 ends it
 *   - the eleventh 1 is followed by a 6-bit count: that many equal pixels
 *     (none if it is 0)
 *   - after a repetition there is always a new value
 */
#include <string.h>

#include "aos_fonts.h"

typedef struct {
    const uint8_t *in;
    uint32_t       acc;      /* the next bits, at the top */
    int            n;        /* how many of them are valid */
} bits_t;

static inline void need(bits_t *b, int n)
{
    while (b->n < n) {
        b->acc |= (uint32_t)*b->in++ << (24 - b->n);
        b->n += 8;
    }
}

static inline uint32_t take(bits_t *b, int n)
{
    need(b, n);
    uint32_t v = b->acc >> (32 - n);
    b->acc <<= n;
    b->n -= n;
    return v;
}

typedef struct {
    uint8_t *out;
    int32_t  w, x, rows, gap;    /* gap: what the stride adds after each row */
} pen_t;

/* n pixels of the 4-bit value v. False when the glyph is complete. */
static inline bool put(pen_t *p, uint32_t v, int32_t n)
{
    uint8_t opa = (uint8_t)(v * 17);
    while (n >= p->w - p->x) {
        int32_t k = p->w - p->x;
        memset(p->out, opa, k);
        p->out += k + p->gap;
        p->x = 0;
        n -= k;
        if (--p->rows == 0) return false;
    }
    p->x += n;
    if (n < 12) while (n--) *p->out++ = opa;     /* most runs: not worth a call */
    else { memset(p->out, opa, n); p->out += n; }
    return true;
}

const void *aos_font_get_bitmap_rle(lv_font_glyph_dsc_t *g, lv_draw_buf_t *draw_buf)
{
    const lv_font_fmt_txt_dsc_t *fdsc = g->resolved_font->dsc;
    uint32_t gid = g->gid.index;
    if (!gid) return NULL;

    const lv_font_fmt_txt_glyph_dsc_t *gd = &fdsc->glyph_dsc[gid];
    const uint8_t *in = &fdsc->glyph_bitmap[gd->bitmap_index];
    if (g->req_raw_bitmap) return in;
    if (gd->box_w == 0 || gd->box_h == 0) return NULL;

    bits_t b = { .in = in };
    pen_t  p = { .out = draw_buf->data, .w = gd->box_w, .rows = gd->box_h };
    p.gap = (int32_t)lv_draw_buf_width_to_stride(gd->box_w, LV_COLOR_FORMAT_A8) - gd->box_w;

    uint32_t prev = take(&b, 4);
    bool     more = put(&p, prev, 1);
    while (more) {
        uint32_t v = take(&b, 4);
        if (v != prev) {
            prev = v;
            more = put(&p, v, 1);
            continue;
        }
        need(&b, 11);
        int32_t ones = __builtin_clz(~b.acc);        /* acc never is all ones: n < 32 */
        if (ones > 10) {
            take(&b, 11);
            ones = 10 + (int32_t)take(&b, 6);
        } else {
            take(&b, (int)ones + 1);
        }
        more = put(&p, v, ones + 1);
        if (!more) break;
        prev = take(&b, 4);
        more = put(&p, prev, 1);
    }

    lv_draw_buf_flush_cache(draw_buf, NULL);
    return draw_buf;
}
