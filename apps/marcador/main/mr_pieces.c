/*
 * Marcador - pieces that land on the canvas: the matches and the beans.
 *
 * Every player has a row of places (x, y and the sprite that goes there),
 * and the first n of them hold a piece, n being the score. A piece that is
 * down is written into the canvas; one in the air is an lv_image from a
 * small pool, moved by the frame and written in when it lands. A piece that
 * goes is rubbed out (the backdrop copied back over its box and whatever
 * else lies there put back) and leaves as an image that rises and fades.
 * Only those boxes are invalidated, never the whole canvas.
 */
#include "mr.h"

#include <string.h>

enum { P_OFF, P_IN, P_ON, P_OUT };

bool mr_pcs_init(mr_pcs_t *P, lv_obj_t *parent, int np, int cap)
{
    memset(P, 0, sizeof *P);
    P->pc = (mr_piece_t *)mr_alloc(sizeof(mr_piece_t) * (size_t)np * (size_t)cap);
    if (!P->pc) return false;
    P->np = np;
    P->cap = cap;
    P->in_ms = 260;
    P->out_ms = 220;
    P->drop_y = 70;
    for (int i = 0; i < MR_POOL; i++) {
        P->fly[i].img = lv_image_create(parent);
        lv_obj_remove_flag(P->fly[i].img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(P->fly[i].img, LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}

void mr_pcs_free(mr_pcs_t *P)
{
    mr_free(P->pc);
    P->pc = NULL;
}

static mr_piece_t *pc(mr_pcs_t *P, int p, int k)
{
    return &P->pc[p * P->cap + k];
}

static mr_rect_t box(const mr_piece_t *q)
{
    return mr_rect((int)q->x - q->im->w / 2, (int)q->y - q->im->h / 2, q->im->w, q->im->h);
}

static void put(mr_cv_t *cv, const mr_piece_t *q, mr_rect_t clip)
{
    mr_cv_put(cv, q->im, (int)q->x - q->im->w / 2, (int)q->y - q->im->h / 2, clip);
}

/* the backdrop in r again, with every piece that lies there */
static void paint(mr_pcs_t *P, mr_cv_t *cv, mr_rect_t r)
{
    mr_cv_restore(cv, r);
    for (int i = 0; i < P->np * P->cap; i++) {
        const mr_piece_t *q = &P->pc[i];
        if (q->st != P_ON || !q->im) continue;
        mr_rect_t b = box(q);
        if (b.x1 <= r.x0 || b.x0 >= r.x1 || b.y1 <= r.y0 || b.y0 >= r.y1) continue;
        put(cv, q, r);
    }
    mr_cv_dirty(cv, r);
}

void mr_pcs_paint_all(mr_pcs_t *P, mr_cv_t *cv)
{
    mr_rect_t all = mr_rect(0, 0, cv->w, cv->h);
    mr_cv_restore(cv, all);
    for (int i = 0; i < P->np * P->cap; i++)
        if (P->pc[i].st == P_ON && P->pc[i].im) put(cv, &P->pc[i], all);
    mr_cv_all(cv);
}

void mr_pcs_place(mr_pcs_t *P, int p, int k, float x, float y, const mr_img_t *im)
{
    mr_piece_t *q = pc(P, p, k);
    q->x = x;
    q->y = y;
    q->im = im;
}

static mr_fly_t *fly_find(mr_pcs_t *P, int p, int k)
{
    for (int i = 0; i < MR_POOL; i++)
        if (P->fly[i].on && P->fly[i].p == p && P->fly[i].k == k) return &P->fly[i];
    return NULL;
}

static void fly_stop(mr_fly_t *f)
{
    f->on = false;
    lv_obj_add_flag(f->img, LV_OBJ_FLAG_HIDDEN);
}

static bool launch(mr_pcs_t *P, int p, int k, bool out, uint32_t t0)
{
    mr_fly_t *f = fly_find(P, p, k);
    if (f) fly_stop(f);
    for (int i = 0; i < MR_POOL && !f; i++)
        if (!P->fly[i].on) f = &P->fly[i];
    if (!f) return false;
    const mr_piece_t *q = pc(P, p, k);
    f->on = true;
    f->p = p;
    f->k = k;
    f->out = out;
    f->t0 = t0;
    lv_image_set_src(f->img, &q->im->dsc);
    lv_obj_set_style_image_opa(f->img, out ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_pos(f->img, (int)q->x - q->im->w / 2, (int)q->y - q->im->h / 2);
    if (out) lv_obj_remove_flag(f->img, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(f->img, LV_OBJ_FLAG_HIDDEN);
    return true;
}

bool mr_pcs_sync(mr_pcs_t *P, mr_cv_t *cv, int p, int n, bool anim)
{
    if (n > P->cap) n = P->cap;
    if (n < 0) n = 0;
    uint32_t now = mr_ams();
    int staged = 0;
    bool kick = false;
    /* the ones that go first, the last ones first */
    for (int k = P->cap - 1; k >= n; k--) {
        mr_piece_t *q = pc(P, p, k);
        if (q->st == P_IN) {
            mr_fly_t *f = fly_find(P, p, k);
            if (f) fly_stop(f);
            q->st = P_OFF;
            continue;
        }
        if (q->st != P_ON) continue;
        q->st = P_OFF;
        if (!anim) continue;
        paint(P, cv, box(q));
        if (launch(P, p, k, true, now)) {
            q->st = P_OUT;
            kick = true;
        }
    }
    for (int k = 0; k < n; k++) {
        mr_piece_t *q = pc(P, p, k);
        if (q->st == P_ON || q->st == P_IN || !q->im) continue;
        if (q->st == P_OUT) {
            mr_fly_t *f = fly_find(P, p, k);
            if (f) fly_stop(f);
        }
        if (anim && launch(P, p, k, false, now + (uint32_t)(staged++ * 70))) {
            q->st = P_IN;
            kick = true;
        } else {
            q->st = P_ON;
            if (anim) paint(P, cv, box(q));
        }
    }
    return kick;
}

bool mr_pcs_frame(mr_pcs_t *P, mr_cv_t *cv, uint32_t now)
{
    bool any = false;
    for (int i = 0; i < MR_POOL; i++) {
        mr_fly_t *f = &P->fly[i];
        if (!f->on) continue;
        any = true;
        int32_t el = (int32_t)(now - f->t0);
        if (el < 0) continue;
        mr_piece_t *q = pc(P, f->p, f->k);
        float x = q->x, y = q->y;
        if (!f->out) {
            float t = (float)el / (float)P->in_ms;
            if (t >= 1.0f) {
                fly_stop(f);
                q->st = P_ON;
                paint(P, cv, box(q));
                continue;
            }
            /* it comes down from above, slowing as it lands */
            float e = mr_ease_out(t);
            float sx = (f->p & 1) ? -1.0f : 1.0f;
            x += (1.0f - e) * P->drop_x * sx;
            y -= (1.0f - e) * P->drop_y;
            lv_obj_remove_flag(f->img, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_image_opa(f->img, (lv_opa_t)(255 * mr_clampf(t * 3.0f, 0, 1)), 0);
        } else {
            float t = (float)el / (float)P->out_ms;
            if (t >= 1.0f) {
                fly_stop(f);
                q->st = P_OFF;
                continue;
            }
            /* picked up: it rises and fades */
            y -= t * 50.0f;
            lv_obj_set_style_image_opa(f->img, (lv_opa_t)(255 * (1.0f - t)), 0);
        }
        lv_obj_set_pos(f->img, (int)x - q->im->w / 2, (int)y - q->im->h / 2);
    }
    return any;
}
