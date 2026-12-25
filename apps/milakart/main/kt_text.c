/*
 * MILA KART - words in the frame (see kt_text.h)
 */
#include "kt_text.h"
#include "kt_mem.h"
#include "kt_render.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "lvgl.h"

#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

static const char *const WORD[KTT_WORDS] = {
    N_("VUELTA"), N_("¡YA!"), N_("¡ÚLTIMA VUELTA!"), N_("¡LLEGASTE!"), N_("¡ENREDADO!"), N_("¡AL AGUA!"),
    N_("¡AL POZO!"), N_("¡PUAJ!"), N_("¡ZAFASTE!"), N_("¡RÉCORD!"), N_("MANEJA EL RELOJ"), N_("MEJOR"), N_("DERRAPAR"), N_("USAR"), N_("FRENAR"), N_("DOBLAR"),
};

/* The sizes each word is drawn at, a bit each (S 1, M 2, L 4): only those
 * are made. All three for every word were 1.4 MB of
 * PSRAM in Explorador. */
static unsigned size_of(int w)
{
    if (w == KTT_W_LAP || w >= KTT_W_BOARD) return 1;
    return w == KTT_W_GO ? 4 : 2;                            /* the banners */
}

static bool make(ktt_mask_t *m, const char *txt, const lv_font_t *font)
{
    memset(m, 0, sizeof *m);
    lv_point_t sz;
    lv_text_get_size(&sz, txt, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = sz.x + 2, h = sz.y;
    if (w <= 2 || h <= 0) return false;
    lv_draw_buf_t *db = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_L8, 0);
    if (!db) return false;
    lv_obj_t *c = lv_canvas_create(lv_layer_top());
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_draw_buf(c, db);
    lv_canvas_fill_bg(c, lv_color_hex(0x000000), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(c, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(0xFFFFFF);
    d.font = font;
    d.text = txt;
    d.text_local = 1;
    lv_area_t area = { 1, 0, w - 1, h - 1 };
    lv_draw_label(&layer, &d, &area);
    lv_canvas_finish_layer(c, &layer);
    /* the cover and the edge made once here, not every frame: the edge was
     * nine blends a covered pixel, a good part of the instruments' 6 ms on
     * the board */
    int ew = w + 2, eh = h + 2;
    m->a = (uint8_t *)kt_malloc((size_t)w * h + (size_t)ew * eh);
    if (m->a) {
        m->e = m->a + (size_t)w * h;
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        memset(m->e, 0, (size_t)ew * eh);
        for (int y = 0; y < h; y++) {
            const uint8_t *src = db->data + (size_t)y * db->header.stride;
            for (int x = 0; x < w; x++) {
                int a = src[x];
                m->a[(size_t)y * w + x] = (uint8_t)(a < 24 ? 0 : (a + 4) >> 3);
                if (a < 24) continue;
                int k = (a * 22) >> 8;
                for (int dy = 0; dy < 3; dy++)
                    for (int dx = 0; dx < 3; dx++) {
                        uint8_t *e = &m->e[(size_t)(y + dy) * ew + x + dx];
                        int v = *e + k;
                        *e = (uint8_t)(v > 28 ? 28 : v);
                    }
            }
        }
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

/* a long translation gets smaller letters, not a cut word */
static const lv_font_t *fits(const char *txt, const lv_font_t *f)
{
    lv_point_t sz;
    lv_text_get_size(&sz, txt, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (sz.x <= AOS_SCREEN_W - 28) return f;
    return f == &aos_montserrat_48 ? &aos_montserrat_36 : &aos_montserrat_20;
}

bool ktt_build(ktt_set_t *t)
{
    ktt_free(t);
    static const lv_font_t *const f[KTT_SIZES] = { &aos_montserrat_16, &aos_montserrat_28, &aos_montserrat_48 };
    for (int s = 0; s < KTT_SIZES; s++) {
        for (int i = 0; i < KTT_WORDS; i++)
            if (size_of(i) & (1u << s)) make(&t->word[s][i], _(WORD[i]), fits(_(WORD[i]), f[s]));
        for (int i = 0; i < KTT_NDIG; i++) {
            char c[2] = { KTT_DIGITS[i], 0 };
            make(&t->dig[s][i], c, f[s]);
        }
    }
    t->ok = true;
    return true;
}

void ktt_free(ktt_set_t *t)
{
    for (int s = 0; s < KTT_SIZES; s++) {
        for (int i = 0; i < KTT_WORDS; i++) kt_free(t->word[s][i].a);
        for (int i = 0; i < KTT_NDIG; i++) kt_free(t->dig[s][i].a);
    }
    memset(t, 0, sizeof *t);
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */

static void blit(uint16_t *out, int W, int Y0, int Y1, const ktt_mask_t *m, int x0, int y0, uint16_t col)
{
    int ew = m->w + 2;
    int ya = y0 - 1 > Y0 ? y0 - 1 : Y0, yb = y0 + m->h + 1 < Y1 ? y0 + m->h + 1 : Y1;
    int xa = x0 - 1 > 0 ? x0 - 1 : 0, xb = x0 + m->w + 1 < W ? x0 + m->w + 1 : W;
    for (int oy = ya; oy < yb; oy++) {
        int y = oy - y0;
        uint16_t *o = out + (size_t)oy * (size_t)W;
        const uint8_t *er = m->e + (size_t)(y + 1) * (size_t)ew - (x0 - 1);
        const uint8_t *ar = (y >= 0 && y < m->h) ? m->a + (size_t)y * (size_t)m->w - x0 : NULL;
        for (int x = xa; x < xb; x++) {
            /* the edge is as wide as the letter and a pixel more: where it
             * has nothing there is nothing, and that is most of it */
            int ea = er[x];
            if (!ea) continue;
            int ta = ar && x >= x0 && x < x0 + m->w ? ar[x] : 0;
            o[x] = ta >= 32 ? col : ta ? ktr_blend(ktr_blend(o[x], 0x0841, ea), col, ta) : ktr_blend(o[x], 0x0841, ea);
        }
    }
}

int ktt_draw(uint16_t *out, int W, int Y0, int Y1, const ktt_mask_t *m, int x, int y, uint16_t col, int align)
{
    if (!m || !m->a) return 0;
    if (align == KTT_CENTER) x -= m->w / 2;
    else if (align == KTT_RIGHT) x -= m->w;
    blit(out, W, Y0, Y1, m, x, y, col);
    return m->w;
}

static const ktt_mask_t *dig(const ktt_set_t *t, int size, char c)
{
    const char *p = strchr(KTT_DIGITS, c);
    if (!p || !c) return NULL;
    return &t->dig[size][p - KTT_DIGITS];
}

int ktt_num_w(const ktt_set_t *t, int size, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        const ktt_mask_t *m = dig(t, size, *s);
        if (m && m->a) w += m->w - 1;
        else if (*s == ' ') w += t->dig[size][0].w / 2;
    }
    return w;
}

int ktt_num(uint16_t *out, int W, int Y0, int Y1, const ktt_set_t *t, int size, const char *s, int x, int y, uint16_t col,
           int align)
{
    if (!t->ok) return 0;
    int w = ktt_num_w(t, size, s);
    if (align == KTT_CENTER) x -= w / 2;
    else if (align == KTT_RIGHT) x -= w;
    for (; *s; s++) {
        const ktt_mask_t *m = dig(t, size, *s);
        if (m && m->a) {
            blit(out, W, Y0, Y1, m, x, y, col);
            x += m->w - 1;
        } else if (*s == ' ') {
            x += t->dig[size][0].w / 2;
        }
    }
    return w;
}
