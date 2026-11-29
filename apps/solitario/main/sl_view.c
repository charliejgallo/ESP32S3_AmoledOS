/*
 * SOLITARIO - the table. See sl_app.h for how it is drawn.
 *
 * Every card has a place on the screen (where it is drawn now) and a place
 * where the game has it. A sync compares the two and gives every card that
 * differs a flight: it waits its turn stamped where it was, then takes a
 * flyer from the pool (its rectangle is repainted without it), flies along
 * an eased path that arcs on longer trips, turns over halfway by squeezing
 * its width if its face changes, bumps if it lands home, and is stamped
 * again where it landed.
 */
#include "sl_app.h"

#include "aos_hal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* lvgl.h does not drag in the image cache's header, but the symbol is in the
 * firmware's table (Clima uses it the same way). */
extern void lv_image_cache_drop(const void *src);

#define POP_MS     150
#define SHAKE_MS   260
#define LIFT_UP    4            /* a held card rises this much             */

/* --- small things ------------------------------------------------------------ */

static inline int iround(float f)
{
    return (int)(f < 0 ? f - 0.5f : f + 0.5f);
}

static void area_set(lv_area_t *r, int x1, int y1, int x2, int y2)
{
    r->x1 = x1;
    r->y1 = y1;
    r->x2 = x2;
    r->y2 = y2;
}

static bool area_clip_screen(lv_area_t *r)
{
    if (r->x1 < 0) r->x1 = 0;
    if (r->y1 < 0) r->y1 = 0;
    if (r->x2 > SL_SCREEN_W - 1) r->x2 = SL_SCREEN_W - 1;
    if (r->y2 > SL_SCREEN_H - 1) r->y2 = SL_SCREEN_H - 1;
    return r->x1 <= r->x2 && r->y1 <= r->y2;
}

static bool areas_touch(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2;
}

static int area_size(const lv_area_t *r)
{
    return (r->x2 - r->x1 + 1) * (r->y2 - r->y1 + 1);
}

static void area_join(lv_area_t *d, const lv_area_t *s)
{
    if (s->x1 < d->x1) d->x1 = s->x1;
    if (s->y1 < d->y1) d->y1 = s->y1;
    if (s->x2 > d->x2) d->x2 = s->x2;
    if (s->y2 > d->y2) d->y2 = s->y2;
}

/* A rectangle of the table to paint again at the next flush. */
static void dirty(sl_view_t *v, int x1, int y1, int x2, int y2)
{
    lv_area_t r;
    area_set(&r, x1, y1, x2, y2);
    if (!area_clip_screen(&r)) {
        return;
    }
    for (int i = 0; i < v->ndirty; i++) {
        if (areas_touch(&v->dirty[i], &r)) {
            area_join(&v->dirty[i], &r);
            return;
        }
    }
    if (v->ndirty < SL_DIRTY) {
        v->dirty[v->ndirty++] = r;
        return;
    }
    /* full: into the one it grows least */
    int best = 0, grow = 1 << 30;
    for (int i = 0; i < v->ndirty; i++) {
        lv_area_t j = v->dirty[i];
        area_join(&j, &r);
        int g = area_size(&j) - area_size(&v->dirty[i]);
        if (g < grow) {
            grow = g;
            best = i;
        }
    }
    area_join(&v->dirty[best], &r);
}

/* the rectangle a card at (x, y) covers, its shadow and ring included */
static void dirty_card(sl_view_t *v, int x, int y)
{
    dirty(v, x - SL_PAD, y - SL_PAD, x + v->z.w + SL_PAD - 1, y + v->z.h + SL_PAD - 1);
}

/* --- stamping ------------------------------------------------------------------ */

static inline uint16_t blend565(uint16_t s, uint16_t d, int a)
{
    uint32_t sr = s >> 11, sg = (s >> 5) & 63, sb = s & 31;
    uint32_t dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
    uint32_t ia = 255 - (uint32_t)a;
    uint32_t r = (sr * (uint32_t)a + dr * ia + 127) / 255;
    uint32_t g = (sg * (uint32_t)a + dg * ia + 127) / 255;
    uint32_t b = (sb * (uint32_t)a + db * ia + 127) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* face 'f' with the card's corner at (x, y), inside 'clip' */
static void stamp(sl_view_t *v, int f, int x, int y, const lv_area_t *clip)
{
    const uint8_t *img = v->img[f];
    if (!img) {
        return;
    }
    int ix = x - SL_PAD, iy = y - SL_PAD;
    int x1 = ix > clip->x1 ? ix : clip->x1;
    int y1 = iy > clip->y1 ? iy : clip->y1;
    int x2 = ix + v->iw - 1 < clip->x2 ? ix + v->iw - 1 : clip->x2;
    int y2 = iy + v->ih - 1 < clip->y2 ? iy + v->ih - 1 : clip->y2;
    if (x1 > x2 || y1 > y2) {
        return;
    }
    const uint16_t *col = (const uint16_t *)img;
    const uint8_t  *alp = img + (size_t)v->iw * v->ih * 2;
    for (int yy = y1; yy <= y2; yy++) {
        int             so = (yy - iy) * v->iw + (x1 - ix);
        const uint16_t *sc = col + so;
        const uint8_t  *sa = alp + so;
        uint16_t       *d  = v->bg + yy * SL_SCREEN_W + x1;
        for (int xx = x1; xx <= x2; xx++, sc++, sa++, d++) {
            int al = *sa;
            if (al == 255) {
                *d = *sc;
            } else if (al) {
                *d = blend565(*sc, *d, al);
            }
        }
    }
}

/* --- where things go ------------------------------------------------------------ */

static int top_y(void)
{
    return 34;
}

static void layout(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    sl_view_t *v = &a->v;
    int W = v->z.w, H = v->z.h;
    for (int p = 0; p < SL_MAXPILES; p++) {
        v->pl[p] = (sl_pl_t){ 0, 0, 0, 0, 0, -1, true };
    }
    v->ox = (int16_t)(SL_SCREEN_W / 2 - W / 2);
    v->oy = (int16_t)(-H - 20);

    switch (g->mode) {
    case SL_M_TRIPEAKS: {
        /* ten across the bottom row, each overlapping the next by 7 px */
        const int step = 35, x0 = (SL_SCREEN_W - (9 * step + W)) / 2;
        const int ry = 34, y0 = 42;
        for (int j = 0; j < 10; j++) {              /* the bottom row */
            sl_pl_t *p = &v->pl[g->slot0 + 18 + j];
            p->x = (int16_t)(x0 + j * step);
            p->y = (int16_t)(y0 + 3 * ry);
        }
        for (int j = 0; j < 9; j++) {
            sl_pl_t *p = &v->pl[g->slot0 + 9 + j];
            p->x = (int16_t)(x0 + step / 2 + j * step);
            p->y = (int16_t)(y0 + 2 * ry);
        }
        for (int q = 0; q < 6; q++) {
            int pk = q / 2, j = 3 * pk + (q & 1);
            sl_pl_t *p = &v->pl[g->slot0 + 3 + q];
            p->x = (int16_t)(x0 + step + j * step);
            p->y = (int16_t)(y0 + ry);
        }
        for (int pk = 0; pk < 3; pk++) {
            sl_pl_t *p = &v->pl[g->slot0 + pk];
            p->x = (int16_t)(x0 + step + step / 2 + 3 * pk * step);
            p->y = (int16_t)y0;
        }
        v->pl[g->waste] = (sl_pl_t){ (int16_t)(SL_SCREEN_W / 2 + 6), 276, 0, 0, 0, SL_MARK_PLAIN, true };
        v->pl[g->stock] = (sl_pl_t){ (int16_t)(SL_SCREEN_W / 2 - 6 - W - 28), 276, 0, 0, 0, SL_MARK_PLAIN,
                                     true };
        v->ox = v->pl[g->stock].x;
        v->oy = v->pl[g->stock].y;
        break;
    }
    case SL_M_GOLF: {
        const int gap = 3, x0 = (SL_SCREEN_W - (7 * W + 6 * gap)) / 2;
        for (int c = 0; c < 7; c++) {
            v->pl[g->tab0 + c] = (sl_pl_t){ (int16_t)(x0 + c * (W + gap)), 40, 0, 24, 268,
                                            SL_MARK_PLAIN, false };
        }
        v->pl[g->waste] = (sl_pl_t){ (int16_t)(SL_SCREEN_W / 2 + 6), 274, 0, 0, 0, SL_MARK_PLAIN, true };
        v->pl[g->stock] = (sl_pl_t){ (int16_t)(SL_SCREEN_W / 2 - 6 - W - 28), 274, 0, 0, 0, SL_MARK_PLAIN,
                                     true };
        v->ox = v->pl[g->stock].x;
        v->oy = v->pl[g->stock].y;
        break;
    }
    case SL_M_FREECELL: {
        const int gap = 2, x0 = (SL_SCREEN_W - (8 * W + 7 * gap)) / 2;
        const int y0 = top_y(), yc = y0 + H + 9;
        for (int i = 0; i < 4; i++) {
            v->pl[g->cell0 + i] = (sl_pl_t){ (int16_t)(x0 + i * (W + gap)), (int16_t)y0, 0, 0, 0,
                                             SL_MARK_CELL, true };
            v->pl[g->found0 + i] = (sl_pl_t){ (int16_t)(x0 + (4 + i) * (W + gap)), (int16_t)y0, 0, 0, 0,
                                              SL_MARK_FOUND, true };
        }
        for (int c = 0; c < 8; c++) {
            v->pl[g->tab0 + c] = (sl_pl_t){ (int16_t)(x0 + c * (W + gap)), (int16_t)yc, 0, 18, 366,
                                            SL_MARK_PLAIN, false };
        }
        break;
    }
    case SL_M_PYRAMID: {
        const int step = W + 3, ry = 28, y0 = top_y();
        for (int r = 0; r < 7; r++) {
            int rw = W + r * step;
            for (int c = 0; c <= r; c++) {
                sl_pl_t *p = &v->pl[g->slot0 + r * (r + 1) / 2 + c];
                p->x = (int16_t)((SL_SCREEN_W - rw) / 2 + c * step);
                p->y = (int16_t)(y0 + r * ry);
            }
        }
        int yb = y0 + 6 * ry + H + 14;
        v->pl[g->stock] = (sl_pl_t){ (int16_t)(SL_SCREEN_W / 2 - W - W / 2 - 14), (int16_t)yb, 0, 0, 0,
                                     SL_MARK_STOCK, true };
        v->pl[g->waste] = (sl_pl_t){ (int16_t)(SL_SCREEN_W / 2 - W / 2), (int16_t)yb, 0, 0, 0,
                                     SL_MARK_PLAIN, true };
        v->pl[g->discard] = (sl_pl_t){ (int16_t)(SL_SCREEN_W / 2 + W / 2 + 30), (int16_t)yb, 0, 0, 0,
                                       SL_MARK_PLAIN, true };
        v->ox = v->pl[g->stock].x;
        v->oy = v->pl[g->stock].y;
        break;
    }
    }
}

void sl_view_pile_pos(const sl_app_t *a, int p, int idx, int *x, int *y)
{
    const sl_pl_t *pl = &a->v.pl[p];
    if (pl->stacked) {
        *x = pl->x;
        *y = pl->y;
        return;
    }
    int n  = a->g.pn[p] > idx + 1 ? a->g.pn[p] : idx + 1;
    int dy = pl->dy;
    if (pl->bottom && n > 1 && pl->y + (n - 1) * dy + a->v.z.h > pl->bottom) {
        dy = (pl->bottom - a->v.z.h - pl->y) / (n - 1);
    }
    *x = pl->x + idx * pl->dx;
    *y = pl->y + idx * dy;
}

/* --- the deck -------------------------------------------------------------------- */

static void deck_free(sl_view_t *v)
{
    for (int f = 0; f < SL_NFACES; f++) {
        if (v->img[f]) {
            lv_image_cache_drop(&v->dsc[f]);
            free(v->img[f]);
            v->img[f] = NULL;
        }
    }
}

static bool deck_draw(sl_view_t *v, sl_size_t z)
{
    deck_free(v);
    v->z  = z;
    v->iw = z.w + 2 * SL_PAD;
    v->ih = z.h + 2 * SL_PAD;
    sl_img_t tmp = { (uint32_t *)malloc((size_t)v->iw * v->ih * 4), v->iw, v->ih };
    if (!tmp.px) {
        return false;
    }
    bool ok = true;
    for (int f = 0; f < SL_NFACES && ok; f++) {
        size_t bytes = (size_t)v->iw * v->ih * 3;
        v->img[f] = (uint8_t *)malloc(bytes);             /* PSRAM: > 1 KB */
        if (!v->img[f]) {
            ok = false;
            break;
        }
        sl_card_draw(&tmp, z, f);
        sl_to_rgb565a8(&tmp, v->img[f]);
        lv_image_dsc_t *d = &v->dsc[f];
        memset(d, 0, sizeof *d);
        d->header.magic  = LV_IMAGE_HEADER_MAGIC;
        d->header.cf     = LV_COLOR_FORMAT_RGB565A8;
        d->header.w      = (uint32_t)v->iw;
        d->header.h      = (uint32_t)v->ih;
        d->header.stride = (uint32_t)(v->iw * 2);
        d->data_size     = (uint32_t)bytes;
        d->data          = v->img[f];
    }
    free(tmp.px);
    sl_art_free();
    return ok;
}

static void felt_draw(sl_app_t *a)
{
    sl_view_t *v = &a->v;
    sl_img_t tmp = { (uint32_t *)malloc((size_t)SL_SCREEN_W * SL_SCREEN_H * 4), SL_SCREEN_W, SL_SCREEN_H };
    if (!tmp.px) {
        memset(v->felt, 0x20, (size_t)SL_SCREEN_W * SL_SCREEN_H * 2);
        return;
    }
    sl_felt_draw(&tmp);
    for (int p = 0; p < a->g.npiles; p++) {
        const sl_pl_t *pl = &v->pl[p];
        if (pl->mark >= 0) {
            sl_mark_draw(&tmp, pl->x, pl->y, v->z, pl->mark);
        }
    }
    sl_to_rgb565(&tmp, v->felt);
    free(tmp.px);
    sl_art_free();
}

/* --- flyers ------------------------------------------------------------------------ */

static void fly_put(sl_view_t *v, int i)
{
    if (i < 0) {
        return;
    }
    lv_obj_add_flag(v->fly[i], LV_OBJ_FLAG_HIDDEN);
    v->fly_card[i] = -1;
}

static int fly_get(sl_view_t *v, int card)
{
    for (int i = 0; i < SL_FLYERS; i++) {
        if (v->fly_card[i] < 0) {
            v->fly_card[i] = (int8_t)card;
            v->fly_face[i] = -1;
            lv_obj_move_to_index(v->fly[i], -1);
            lv_obj_remove_flag(v->fly[i], LV_OBJ_FLAG_HIDDEN);
            return i;
        }
    }
    return -1;
}

static int face_of(int card, bool up)
{
    return up ? card : SL_FACE_BACK;
}

/* the flyer of card c to where the card is now */
static void fly_show(sl_view_t *v, int c, int sx, int sy)
{
    sl_cv_t *cv = &v->c[c];
    int i = cv->fl;
    if (i < 0) {
        return;
    }
    int f = face_of(c, cv->up);
    if (v->fly_face[i] != f) {
        lv_image_set_src(v->fly[i], &v->dsc[f]);
        v->fly_face[i] = (int16_t)f;
    }
    if (sx != lv_image_get_scale_x(v->fly[i])) {
        lv_image_set_scale_x(v->fly[i], (uint32_t)sx);
    }
    if (sy != lv_image_get_scale_y(v->fly[i])) {
        lv_image_set_scale_y(v->fly[i], (uint32_t)sy);
    }
    lv_obj_set_pos(v->fly[i], iround(cv->x) - SL_PAD, iround(cv->y) - SL_PAD);
}

/* card c leaves the table for a flyer; false if the pool is empty */
static bool take_off(sl_view_t *v, int c)
{
    sl_cv_t *cv = &v->c[c];
    if (cv->fl >= 0) {
        return true;
    }
    int i = fly_get(v, c);
    if (i < 0) {
        return false;
    }
    cv->fl = (int8_t)i;
    dirty_card(v, iround(cv->x), iround(cv->y));
    fly_show(v, c, LV_SCALE_NONE, LV_SCALE_NONE);
    return true;
}

/* card c back on the table where it is */
static void land(sl_view_t *v, int c)
{
    sl_cv_t *cv = &v->c[c];
    if (cv->fl >= 0) {
        lv_image_set_scale_x(v->fly[cv->fl], LV_SCALE_NONE);
        lv_image_set_scale_y(v->fly[cv->fl], LV_SCALE_NONE);
        fly_put(v, cv->fl);
        cv->fl = -1;
    }
    dirty_card(v, iround(cv->x), iround(cv->y));
}

/* --- painting ------------------------------------------------------------------------- */

/* the cards as they are stacked, bottom first */
static int draw_order(const sl_app_t *a, int8_t *out)
{
    const sl_game_t *g = &a->g;
    int n = 0;
    for (int p = 0; p < g->npiles; p++) {
        for (int i = 0; i < g->pn[p]; i++) {
            out[n++] = (int8_t)g->pc[p][i];
        }
    }
    return n;
}

static void ring_at(sl_app_t *a, int face, int p, int idx, const lv_area_t *clip)
{
    int x, y;
    if (idx < 0) {
        idx = a->g.pn[p] ? a->g.pn[p] - 1 : 0;
    }
    sl_view_pile_pos(a, p, idx, &x, &y);
    stamp(&a->v, face, x, y, clip);
}

static void repaint(sl_app_t *a, const lv_area_t *r)
{
    sl_view_t *v = &a->v;
    for (int y = r->y1; y <= r->y2; y++) {
        memcpy(v->bg + y * SL_SCREEN_W + r->x1, v->felt + y * SL_SCREEN_W + r->x1,
               (size_t)(r->x2 - r->x1 + 1) * 2);
    }
    int8_t ord[SL_MAXCARDS];
    int    n = draw_order(a, ord);
    for (int k = 0; k < n; k++) {
        int c = ord[k];
        const sl_cv_t *cv = &v->c[c];
        if (cv->fl >= 0 || cv->gone) {
            continue;
        }
        int x = iround(cv->x), y = iround(cv->y);
        if (x - SL_PAD > r->x2 || x + v->z.w + SL_PAD <= r->x1 || y - SL_PAD > r->y2 ||
            y + v->z.h + SL_PAD <= r->y1) {
            continue;
        }
        /* a card lying exactly on this one hides it: a pile, the deck */
        bool hidden = false;
        for (int j = k + 1; j < n && !hidden; j++) {
            const sl_cv_t *o = &v->c[ord[j]];
            hidden = o->fl < 0 && !o->gone && iround(o->x) == x && iround(o->y) == y;
        }
        if (!hidden) {
            stamp(v, face_of(c, cv->up), x, y, r);
        }
    }
    for (int p = 0; p < a->g.npiles; p++) {
        if ((v->targets >> p) & 1) {
            ring_at(a, SL_FACE_TARGET, p, -1, r);
        }
    }
    if (v->hint_from >= 0) {
        ring_at(a, SL_FACE_HINT, v->hint_from, v->hint_idx, r);
    }
    if (v->hint_to >= 0) {
        ring_at(a, SL_FACE_HINT, v->hint_to, -1, r);
    }
    if (v->hint_to2 >= 0) {
        ring_at(a, SL_FACE_HINT, v->hint_to2, -1, r);
    }
}

void sl_view_flush(sl_app_t *a)
{
    sl_view_t *v = &a->v;
    if (!v->ndirty || !v->cv) {
        return;
    }
    lv_area_t co;
    lv_obj_get_coords(v->cv, &co);
    for (int i = 0; i < v->ndirty; i++) {
        repaint(a, &v->dirty[i]);
        lv_area_t inv = v->dirty[i];
        inv.x1 += co.x1;
        inv.x2 += co.x1;
        inv.y1 += co.y1;
        inv.y2 += co.y1;
        lv_obj_invalidate_area(v->cv, &inv);
    }
    v->ndirty = 0;
}

void sl_view_repaint_all(sl_app_t *a)
{
    a->v.ndirty = 0;
    dirty(&a->v, 0, 0, SL_SCREEN_W - 1, SL_SCREEN_H - 1);
}

/* --- life -------------------------------------------------------------------------------- */

bool sl_view_init(sl_app_t *a)
{
    sl_view_t *v = &a->v;
    v->mode = -1;
    v->hint_from = v->hint_to = v->hint_to2 = -1;
    v->felt = (uint16_t *)malloc((size_t)SL_SCREEN_W * SL_SCREEN_H * 2);
    v->bg   = (uint16_t *)malloc((size_t)SL_SCREEN_W * SL_SCREEN_H * 2);
    if (!v->felt || !v->bg) {
        return false;
    }
    memset(v->felt, 0, (size_t)SL_SCREEN_W * SL_SCREEN_H * 2);
    memset(v->bg, 0, (size_t)SL_SCREEN_W * SL_SCREEN_H * 2);
    v->cv = lv_canvas_create(a->root);
    lv_canvas_set_buffer(v->cv, v->bg, SL_SCREEN_W, SL_SCREEN_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(v->cv, SL_SCREEN_W, SL_SCREEN_H);
    lv_obj_set_pos(v->cv, 0, 0);
    lv_obj_set_style_radius(v->cv, 0, 0);
    lv_image_set_antialias(v->cv, false);
    lv_obj_remove_flag(v->cv, LV_OBJ_FLAG_CLICKABLE);
    /* the flyers' layer: above the table, below every word and button */
    v->layer = lv_obj_create(a->root);
    lv_obj_remove_style_all(v->layer);
    lv_obj_set_size(v->layer, SL_SCREEN_W, SL_SCREEN_H);
    lv_obj_set_pos(v->layer, 0, 0);
    lv_obj_remove_flag(v->layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v->layer, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < SL_FLYERS; i++) {
        lv_obj_t *f = lv_image_create(v->layer);
        lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(f, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(f, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_antialias(f, true);
        v->fly[i] = f;
        v->fly_card[i] = -1;
        v->fly_face[i] = -1;
    }
    for (int c = 0; c < SL_MAXCARDS; c++) {
        v->c[c].fl = -1;
    }
    return true;
}

void sl_view_free(sl_app_t *a)
{
    sl_view_t *v = &a->v;
    deck_free(v);
    free(v->felt);
    free(v->bg);
    v->felt = v->bg = NULL;
}

bool sl_view_set_mode(sl_app_t *a)
{
    sl_view_t *v = &a->v;
    for (int c = 0; c < SL_MAXCARDS; c++) {
        if (v->c[c].fl >= 0) {
            fly_put(v, v->c[c].fl);
        }
        memset(&v->c[c], 0, sizeof v->c[c]);
        v->c[c].fl = -1;
    }
    v->targets = 0;
    v->hint_from = v->hint_to = v->hint_to2 = -1;
    sl_size_t z = sl_card_size(a->g.mode);
    bool ok = true;
    if (v->mode != a->g.mode || !v->img[0]) {
        uint64_t t0 = aos_hal_uptime_ms();
        ok = deck_draw(v, z);
        for (int i = 0; i < SL_FLYERS; i++) {
            lv_image_set_pivot(v->fly[i], v->iw / 2, v->ih / 2);
            v->fly_face[i] = -1;
        }
        v->mode = a->g.mode;
        layout(a);
        felt_draw(a);
        aos_hal_log(SL_TAG, "deck and felt for %s in %u ms", sl_mode_name[a->g.mode],
                    (unsigned)(aos_hal_uptime_ms() - t0));
    } else {
        layout(a);
    }
    for (int c = 0; c < SL_MAXCARDS; c++) {
        v->c[c].x = v->ox;
        v->c[c].y = v->oy;
    }
    sl_view_repaint_all(a);
    return ok;
}

/* --- motion ---------------------------------------------------------------------------- */

static bool home_pile(const sl_game_t *g, int p)
{
    int t = g->ptype[p];
    return t == SL_P_FOUND || t == SL_P_DISCARD ||
           (t == SL_P_WASTE && (g->mode == SL_M_TRIPEAKS || g->mode == SL_M_GOLF));
}

static void fly_to(sl_app_t *a, int c, int tx, int ty, bool up, int dur, int delay, bool pop)
{
    sl_cv_t *cv = &a->v.c[c];
    if (cv->moving && cv->tx == tx && cv->ty == ty && cv->to_up == up) {
        return;                         /* already on its way there */
    }
    cv->fx = cv->x;
    cv->fy = cv->y;
    cv->tx = (int16_t)tx;
    cv->ty = (int16_t)ty;
    cv->to_up = up;
    cv->t = 0;
    cv->dur = (int16_t)(dur > 0 ? dur : 1);
    cv->delay = (int16_t)(cv->fl >= 0 ? 0 : delay);
    float dx = (float)tx - cv->x, dy = (float)ty - cv->y;
    float d  = sqrtf(dx * dx + dy * dy);
    cv->hop = (int16_t)(d > 110.f ? (d * 0.12f > 34.f ? 34.f : d * 0.12f) : 0);
    cv->pop = (int16_t)(pop ? POP_MS : 0);
    cv->moving = true;
}

/* Every card whose place or face differs from the game's, on its way. */
void sl_view_sync(sl_app_t *a, int dur, int stagger)
{
    sl_game_t *g = &a->g;
    sl_view_t *v = &a->v;
    int k = 0;
    for (int p = 0; p < g->npiles; p++) {
        for (int i = 0; i < g->pn[p]; i++) {
            int c = g->pc[p][i];
            sl_cv_t *cv = &v->c[c];
            int x, y;
            sl_view_pile_pos(a, p, i, &x, &y);
            bool was_home = cv->pile == p;
            cv->pile = (uint8_t)p;
            cv->idx = (uint8_t)i;
            bool held = cv->drag || cv->lift;
            cv->drag = cv->lift = false;
            if (!held && !cv->moving && cv->fl < 0 && iround(cv->x) == x && iround(cv->y) == y &&
                cv->up == g->up[c]) {
                continue;
            }
            fly_to(a, c, x, y, g->up[c], held ? dur * 2 / 3 : dur, k * stagger,
                   !was_home && home_pile(g, p));
            k++;
        }
    }
    v->busy = true;
}

/* A fresh deal: every card from the deck, in the order it is dealt. */
void sl_view_deal(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    sl_view_t *v = &a->v;
    for (int c = 0; c < g->ncards; c++) {
        sl_cv_t *cv = &v->c[c];
        if (cv->fl >= 0) {
            fly_put(v, cv->fl);
        }
        memset(cv, 0, sizeof *cv);
        cv->fl = -1;
        cv->x = v->ox;
        cv->y = v->oy;
    }
    /* the order: positions of the layout first, then columns row by row */
    int8_t ord[SL_MAXCARDS];
    int    key[SL_MAXCARDS];
    int    n = 0;
    for (int p = 0; p < g->npiles; p++) {
        int t = g->ptype[p];
        for (int i = 0; i < g->pn[p]; i++) {
            int kk;
            if (t == SL_P_SLOT) kk = p;
            else if (t == SL_P_TABLEAU) kk = 100 + i * 16 + p;
            else if (t == SL_P_WASTE) kk = 2000;
            else kk = 1000 + i;
            ord[n] = (int8_t)g->pc[p][i];
            key[n] = kk;
            n++;
        }
    }
    for (int i = 1; i < n; i++) {
        int8_t o = ord[i];
        int    kk = key[i];
        int    j = i - 1;
        while (j >= 0 && key[j] > kk) {
            ord[j + 1] = ord[j];
            key[j + 1] = key[j];
            j--;
        }
        ord[j + 1] = o;
        key[j + 1] = kk;
    }
    int d = 0;
    for (int k = 0; k < n; k++) {
        int c = ord[k];
        sl_cv_t *cv = &v->c[c];
        int p = 0, i = 0;
        for (p = 0; p < g->npiles; p++) {
            for (i = 0; i < g->pn[p] && g->pc[p][i] != c; i++) {
            }
            if (i < g->pn[p]) break;
        }
        int x, y;
        sl_view_pile_pos(a, p, i, &x, &y);
        cv->pile = (uint8_t)p;
        cv->idx = (uint8_t)i;
        if (x == iround(cv->x) && y == iround(cv->y) && !g->up[c]) {
            continue;                   /* the stock stays where it is */
        }
        fly_to(a, c, x, y, g->up[c], 300, d, false);
        d += g->mode == SL_M_FREECELL ? 22 : 34;
    }
    sl_view_repaint_all(a);
    v->busy = true;
}

/* Every card back to the deck, face down: while a new deal is looked for. */
void sl_view_gather(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    sl_view_t *v = &a->v;
    v->targets = 0;
    v->hint_from = v->hint_to = v->hint_to2 = -1;
    int8_t ord[SL_MAXCARDS];
    int    n = draw_order(a, ord);
    for (int k = n - 1, d = 0; k >= 0; k--) {
        int c = ord[k];
        sl_cv_t *cv = &v->c[c];
        cv->drag = cv->lift = false;
        if (cv->gone) {
            cv->gone = false;
            cv->x = (float)v->ox;
            cv->y = (float)SL_SCREEN_H + 10;
        }
        fly_to(a, c, v->ox, v->oy, false, 260, d, false);
        d += 7;
    }
    (void)g;
    sl_view_repaint_all(a);
    v->busy = true;
}

static float ease(float p)
{
    /* out-cubic: quick off, settling where it lands */
    float q = 1.f - p;
    return 1.f - q * q * q;
}

void sl_view_tick(sl_app_t *a, int dt)
{
    sl_view_t *v = &a->v;
    bool busy = false;
    v->landed_home = false;
    for (int c = 0; c < a->g.ncards; c++) {
        sl_cv_t *cv = &v->c[c];
        if (cv->gone) {
            continue;
        }
        if (cv->drag) {
            busy = true;
            continue;
        }
        if (cv->moving) {
            busy = true;
            if (cv->delay > 0) {
                cv->delay = (int16_t)(cv->delay - dt);
                continue;
            }
            if (!take_off(v, c)) {
                continue;               /* no flyer free yet: wait */
            }
            cv->t = (int16_t)(cv->t + dt);
            float p = cv->t >= cv->dur ? 1.f : (float)cv->t / (float)cv->dur;
            float e = ease(p);
            cv->x = cv->fx + ((float)cv->tx - cv->fx) * e;
            cv->y = cv->fy + ((float)cv->ty - cv->fy) * e - (float)cv->hop * sinf(3.14159f * p);
            int sx = LV_SCALE_NONE;
            if (cv->up != cv->to_up) {
                /* turning over: squeezed to an edge at the middle */
                float s = fabsf(1.f - 2.f * p);
                sx = (int)(s * 256.f);
                if (sx < 10) sx = 10;
                if (p >= 0.5f) {
                    cv->up = cv->to_up;
                }
            }
            if (p >= 1.f) {
                cv->up = cv->to_up;
                cv->moving = false;
                cv->x = cv->tx;
                cv->y = cv->ty;
                sx = LV_SCALE_NONE;
                if (cv->pop > 0) {
                    v->landed_home = true;
                } else {
                    fly_show(v, c, sx, sx);
                    land(v, c);
                    continue;
                }
            }
            fly_show(v, c, sx, LV_SCALE_NONE);
            continue;
        }
        if (cv->pop > 0) {
            busy = true;
            cv->pop = (int16_t)(cv->pop - dt);
            if (cv->pop <= 0) {
                cv->pop = 0;
                land(v, c);
            } else {
                int s = 256 + 36 * cv->pop / POP_MS;
                fly_show(v, c, s, s);
            }
            continue;
        }
        if (cv->shake > 0) {
            busy = true;
            cv->shake = (int16_t)(cv->shake - dt);
            if (cv->shake <= 0) {
                cv->shake = 0;
                cv->x = cv->tx;
                land(v, c);
            } else {
                float k = (float)cv->shake / SHAKE_MS;
                cv->x = (float)cv->tx + 4.f * k * sinf((float)cv->shake * 0.08f);
                fly_show(v, c, LV_SCALE_NONE, LV_SCALE_NONE);
            }
        }
    }
    v->busy = busy;
    sl_view_flush(a);
}

/* --- touch ------------------------------------------------------------------------------ */

bool sl_view_hit(const sl_app_t *a, int x, int y, int *pile, int *idx)
{
    const sl_game_t *g = &a->g;
    const sl_view_t *v = &a->v;
    int8_t ord[SL_MAXCARDS];
    int    n = draw_order(a, ord);
    for (int k = n - 1; k >= 0; k--) {
        const sl_cv_t *cv = &v->c[(int)ord[k]];
        if (cv->gone || cv->moving) {
            continue;
        }
        int cx = iround(cv->x), cy = iround(cv->y);
        if (x >= cx && x < cx + v->z.w && y >= cy && y < cy + v->z.h) {
            *pile = cv->pile;
            *idx = cv->idx;
            return true;
        }
    }
    /* an empty place */
    for (int p = 0; p < g->npiles; p++) {
        const sl_pl_t *pl = &v->pl[p];
        if (pl->mark < 0 || g->pn[p]) {
            continue;
        }
        if (x >= pl->x && x < pl->x + v->z.w && y >= pl->y && y < pl->y + v->z.h) {
            *pile = p;
            *idx = -1;
            return true;
        }
    }
    return false;
}

/* where a pile can be dropped on: its top card, or a whole column */
static void drop_rect(const sl_app_t *a, int p, lv_area_t *r)
{
    int x, y;
    int top = a->g.pn[p] ? a->g.pn[p] - 1 : 0;
    sl_view_pile_pos(a, p, top, &x, &y);
    const sl_pl_t *pl = &a->v.pl[p];
    int y0 = pl->stacked ? y : pl->y;
    area_set(r, x, y0, x + a->v.z.w - 1, y + a->v.z.h - 1);
}

/* The legal target the dragged card is most over, or -1. */
int sl_view_drop_pile(const sl_app_t *a, int fx, int fy)
{
    const sl_view_t *v = &a->v;
    int lead = -1;
    for (int c = 0; c < a->g.ncards; c++) {
        if (v->c[c].drag && (lead < 0 || v->c[c].idx < v->c[lead].idx)) {
            lead = c;
        }
    }
    if (lead < 0) {
        return -1;
    }
    lv_area_t card;
    area_set(&card, iround(v->c[lead].x), iround(v->c[lead].y), iround(v->c[lead].x) + v->z.w - 1,
             iround(v->c[lead].y) + v->z.h - 1);
    int best = -1, bestv = 0;
    for (int p = 0; p < a->g.npiles; p++) {
        if (!((v->targets >> p) & 1)) {
            continue;
        }
        lv_area_t r;
        drop_rect(a, p, &r);
        int v2 = 0;
        if (fx >= r.x1 && fx <= r.x2 && fy >= r.y1 && fy <= r.y2) {
            v2 = 1 << 24;               /* the finger is on it */
        } else if (areas_touch(&r, &card)) {
            int w = (r.x2 < card.x2 ? r.x2 : card.x2) - (r.x1 > card.x1 ? r.x1 : card.x1) + 1;
            int h = (r.y2 < card.y2 ? r.y2 : card.y2) - (r.y1 > card.y1 ? r.y1 : card.y1) + 1;
            v2 = w * h;
        }
        if (v2 > bestv) {
            bestv = v2;
            best = p;
        }
    }
    return best;
}

/* Pick up pile[idx..]: they leave the table and rise a little; one to three
 * cards also grow. */
void sl_view_lift(sl_app_t *a, int p, int idx, bool on)
{
    sl_game_t *g = &a->g;
    sl_view_t *v = &a->v;
    if (p < 0 || idx < 0) {
        return;
    }
    int n = g->pn[p] - idx;
    int lead = g->pc[p][idx];
    for (int i = idx; i < g->pn[p]; i++) {
        int c = g->pc[p][i];
        sl_cv_t *cv = &v->c[c];
        if (!on) {
            cv->lift = false;
            continue;
        }
        if (cv->moving && cv->fl < 0) {
            continue;                   /* still waiting for its flight */
        }
        if (!take_off(v, c)) {
            continue;
        }
        /* held where it lies, a little higher, even if it was on its way */
        int x, y;
        sl_view_pile_pos(a, p, i, &x, &y);
        cv->moving = false;
        cv->delay = 0;
        cv->lift = true;
        cv->x = (float)x;
        cv->y = (float)(y - LIFT_UP);
        cv->tx = (int16_t)x;
        cv->ty = (int16_t)y;
        int s = n <= 3 ? 276 : LV_SCALE_NONE;
        fly_show(v, c, s, s);
    }
    /* while held: where each sits in the run, from the first */
    for (int i = idx; on && i < g->pn[p]; i++) {
        sl_cv_t *cv = &v->c[g->pc[p][i]];
        cv->fx = cv->x - v->c[lead].x;
        cv->fy = cv->y - v->c[lead].y;
    }
    v->busy = true;
}

void sl_view_drag(sl_app_t *a, int x, int y)
{
    sl_view_t *v = &a->v;
    for (int c = 0; c < a->g.ncards; c++) {
        sl_cv_t *cv = &v->c[c];
        if (!cv->lift && !cv->drag) {
            continue;
        }
        cv->drag = true;
        cv->x = (float)x + cv->fx;
        cv->y = (float)y + cv->fy;
        int s = lv_image_get_scale_x(v->fly[cv->fl >= 0 ? cv->fl : 0]);
        fly_show(v, c, s, s);
    }
}

void sl_view_shake(sl_app_t *a, int p, int idx)
{
    sl_view_t *v = &a->v;
    if (p < 0 || idx < 0 || idx != a->g.pn[p] - 1) {
        return;                         /* only a card nothing lies on */
    }
    int c = a->g.pc[p][idx];
    sl_cv_t *cv = &v->c[c];
    if (cv->moving || !take_off(v, c)) {
        return;
    }
    cv->tx = (int16_t)iround(cv->x);
    cv->ty = (int16_t)iround(cv->y);
    cv->shake = SHAKE_MS;
    v->busy = true;
}

static void ring_dirty(sl_app_t *a, int p, int idx)
{
    if (p < 0) {
        return;
    }
    int x, y;
    if (idx < 0) {
        idx = a->g.pn[p] ? a->g.pn[p] - 1 : 0;
    }
    sl_view_pile_pos(a, p, idx, &x, &y);
    dirty_card(&a->v, x, y);
}

void sl_view_rings(sl_app_t *a, int from, int idx, int to, int to2, uint32_t targets)
{
    sl_view_t *v = &a->v;
    /* the old ones away, the new ones on */
    for (int pass = 0; pass < 2; pass++) {
        ring_dirty(a, v->hint_from, v->hint_idx);
        ring_dirty(a, v->hint_to, -1);
        ring_dirty(a, v->hint_to2, -1);
        for (int p = 0; p < a->g.npiles; p++) {
            if ((v->targets >> p) & 1) {
                ring_dirty(a, p, -1);
            }
        }
        if (pass == 0) {
            v->hint_from = (int8_t)from;
            v->hint_idx = (int8_t)idx;
            v->hint_to = (int8_t)to;
            v->hint_to2 = (int8_t)to2;
            v->targets = targets;
        }
    }
}

/* The ending stamps a card wherever it bounces, and never cleans up: that
 * trail is the point. */
void sl_view_bounce_stamp(sl_app_t *a, int card, int x, int y)
{
    sl_view_t *v = &a->v;
    lv_area_t r;
    area_set(&r, x - SL_PAD, y - SL_PAD, x + v->z.w + SL_PAD - 1, y + v->z.h + SL_PAD - 1);
    if (!area_clip_screen(&r)) {
        return;
    }
    stamp(v, card, x, y, &r);
    lv_area_t co;
    lv_obj_get_coords(v->cv, &co);
    r.x1 += co.x1;
    r.x2 += co.x1;
    r.y1 += co.y1;
    r.y2 += co.y1;
    lv_obj_invalidate_area(v->cv, &r);
}

/* Every card straight to where the game has it: a hand brought back. */
void sl_view_snap(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    sl_view_t *v = &a->v;
    for (int p = 0; p < g->npiles; p++) {
        for (int i = 0; i < g->pn[p]; i++) {
            int c = g->pc[p][i];
            sl_cv_t *cv = &v->c[c];
            if (cv->fl >= 0) {
                fly_put(v, cv->fl);
            }
            memset(cv, 0, sizeof *cv);
            cv->fl = -1;
            int x, y;
            sl_view_pile_pos(a, p, i, &x, &y);
            cv->x = (float)x;
            cv->y = (float)y;
            cv->tx = (int16_t)x;
            cv->ty = (int16_t)y;
            cv->up = cv->to_up = g->up[c];
            cv->pile = (uint8_t)p;
            cv->idx = (uint8_t)i;
        }
    }
    sl_view_repaint_all(a);
}
