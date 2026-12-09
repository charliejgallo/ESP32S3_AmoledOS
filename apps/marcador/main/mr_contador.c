/*
 * Marcador - the hand tally counter (cuentaganado).
 *
 * The chrome counter lying on a leather pad: the plunger on top, four
 * number wheels behind a window and the knurled knob at the side. A tap
 * anywhere on it, or the watch's side button, is one more: the plunger goes
 * down and the wheels roll, the units first and each carry a moment later,
 * as the springs of the real one kick the next wheel. The "-" under it takes
 * one back (the wheels roll the other way); back to nought is in the menu,
 * and undo brings the count back from there too.
 *
 * Each wheel is a clipping box with two digit images in it, the one that
 * leaves and the one that comes. The ten digits are drawn once, printed on
 * a little cylinder (light in the middle, shade at the top and bottom).
 */
#include "mr.h"

#include <math.h>
#include <string.h>

#define NW      4
#define DW      42
#define DH      70
#define GAPW    6
#define CX      (MR_W / 2)
#define CY      188
#define R       116
#define ROLL_MS 170
#define KICK_MS 60
#define PUSH_MS 110
#define PL_W    46
#define PL_H    44
#define PL_Y    (CY - R - 30)

typedef struct {
    lv_obj_t *box, *a, *b;      /* a: the digit leaving, b: the one coming */
    int       shown;            /* the digit the wheel rests on            */
    int       from, dir;
    uint32_t  t0;
    bool      rolling;
} wheel_t;

typedef struct {
    mr_img_t  dig[10];
    mr_img_t  plunger;
    lv_obj_t *pl;
    uint32_t  push_t0;
    bool      pushing;
    int       last;             /* the count the wheels were last told     */
    wheel_t   w[NW];
} cnt_t;

#define ST ((cnt_t *)s->st)

/* --- drawing -------------------------------------------------------------------- */

static void pad_draw(mr_cv_t *cv)
{
    int w = cv->w, h = cv->h;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float n = mr_vnoise(x / 7.0f, y / 7.0f, 21) * 0.5f + mr_vnoise(x / 2.5f, y / 2.5f, 23) * 0.5f;
            float dx = x - w * 0.5f, dy = y - CY;
            float v = 1.0f - 0.45f * mr_smooth(80.0f, 300.0f, sqrtf(dx * dx + dy * dy));
            cv->px[y * w + x] = mr_565(mr_rgb_scale(0x3A2516, (0.80f + 0.30f * n) * v));
        }
    }
    /* the stitching of the pad, all round */
    for (int i = 0; i < w; i++) {
        if ((i % 12) < 7) {
            mr_cv_mix(cv, i, MR_BAR + 10, 0xD8B98A, 0.45f);
            mr_cv_mix(cv, i, h - 12, 0xD8B98A, 0.45f);
        }
    }
}

/* chrome: a ring of bands that catch the light differently, as a polished
 * disc does */
static uint32_t chrome(float t, float ang)
{
    float k = 0.55f + 0.35f * sinf(ang * 2.0f + 0.6f) + 0.18f * sinf(t * 9.0f);
    return mr_rgb_scale(0xC8CDD2, mr_clampf(k, 0.25f, 1.25f));
}

static void body_draw(mr_cv_t *cv)
{
    /* its shadow on the leather */
    for (int y = CY - R; y < CY + R + 14; y++) {
        for (int x = CX - R; x < CX + R + 14; x++) {
            float dx = x - CX - 6, dy = y - CY - 9, d = sqrtf(dx * dx + dy * dy);
            float a = (1.0f - mr_smooth(R - 10, R + 12, d)) * 0.55f;
            if (a > 0) mr_cv_mix(cv, x, y, 0x000000, a);
        }
    }
    /* the knob at the right, knurled */
    int kx = CX + R - 6, ky = CY - 40;
    for (int y = ky - 26; y <= ky + 26; y++) {
        for (int x = kx; x <= kx + 26; x++) {
            float dx = x - kx, dy = y - ky;
            if (dx * dx / (26.0f * 26.0f) + dy * dy / (24.0f * 24.0f) > 1.0f) continue;
            float k = 0.6f + 0.35f * (1.0f - fabsf(dy) / 24.0f) + ((y / 3) & 1 ? 0.12f : -0.12f);
            mr_cv_mix(cv, x, y, mr_rgb_scale(0xB8BEC4, k), 1);
        }
    }
    /* the disc */
    for (int y = CY - R - 1; y <= CY + R + 1; y++) {
        for (int x = CX - R - 1; x <= CX + R + 1; x++) {
            float dx = x + 0.5f - CX, dy = y + 0.5f - CY, d = sqrtf(dx * dx + dy * dy);
            float cov = mr_clampf(R + 0.5f - d, 0, 1);
            if (cov <= 0) continue;
            float ang = atan2f(dy, dx);
            uint32_t c = chrome(d / R, ang);
            /* the rim: a bevel, lit at the top left */
            if (d > R - 9) {
                float lit = -(dx * 0.6f + dy * 0.8f) / d;
                c = mr_rgb_scale(0xD0D5DA, 0.75f + 0.45f * lit);
            }
            mr_cv_mix(cv, x, y, c, cov);
        }
    }
    /* the window: a dark recess with a lip */
    int ww = NW * DW + (NW - 1) * GAPW + 20, wh = DH + 18;
    mr_cv_rrect(cv, CX - ww / 2 - 3, CY - wh / 2 - 3, ww + 6, wh + 6, 10, 0xEEF2F5, 0.9f);
    mr_cv_rrect(cv, CX - ww / 2, CY - wh / 2, ww, wh, 8, 0x0D0F12, 1);
    /* the screws */
    for (int i = 0; i < 2; i++) {
        float sx = CX + (i ? 70 : -70), sy = CY + 78;
        mr_cv_rrect(cv, sx - 6, sy - 6, 12, 12, 6, 0x7D848B, 1);
        mr_cv_rrect(cv, sx - 5, sy - 1, 10, 2, 1, 0x3A3F44, 1);
    }
}

static void digit_draw(mr_img_t *im, int d)
{
    for (int y = 0; y < im->h; y++) {
        /* the wheel's round face: bright in the middle, shade at both ends */
        float t = (float)y / (im->h - 1) * 2.0f - 1.0f;
        float k = 0.35f + 0.65f * sqrtf(mr_clampf(1.0f - t * t * 0.85f, 0, 1));
        uint32_t c = mr_rgb_scale(0xF4F1E8, k);
        for (int x = 0; x < im->w; x++) im->px[y * im->w + x] = 0xFF000000u | c;
    }
    char s[2] = { (char)('0' + d), 0 };
    mr_img_text(im, s, im->w * 0.5f, im->h * 0.5f - 22, 44, 6.0f, 0x16181A);
    /* the shade again over the digit, so it turns with the wheel */
    for (int y = 0; y < im->h; y++) {
        float t = (float)y / (im->h - 1) * 2.0f - 1.0f;
        float a = mr_smooth(0.55f, 1.0f, fabsf(t)) * 0.55f;
        for (int x = 0; x < im->w; x++) {
            uint32_t p = im->px[y * im->w + x];
            im->px[y * im->w + x] = 0xFF000000u | mr_rgb_mix(p & 0xFFFFFF, 0x000000, a);
        }
    }
}

static void plunger_draw(mr_img_t *im)
{
    int w = im->w, h = im->h;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float u = (x + 0.5f) / w * 2.0f - 1.0f;
            float k = 0.5f + 0.6f * sqrtf(mr_clampf(1.0f - u * u, 0, 1)) - 0.18f * u;
            bool cap = y < 14;
            float wcap = cap ? 1.0f : 0.72f;
            if (fabsf(u) > wcap) continue;
            uint32_t c = mr_rgb_scale(cap ? 0xD5DADF : 0xB5BBC1, k);
            if (cap && (y == 0 || y == 13)) c = mr_rgb_scale(c, 0.7f);
            float edge = mr_clampf((wcap - fabsf(u)) * w * 0.5f, 0, 1);
            mr_img_over(im, x, y, c, edge);
        }
    }
}

void mr_thumb_contador(mr_img_t *im)
{
    if (!mr_img_new(im, 52, 52)) return;
    mr_img_disc(im, 26, 26, 25, 0x3A2516, 1);
    mr_img_rrect(im, 21, 2, 10, 8, 2, 0xC8CDD2, 1);
    mr_img_disc(im, 26, 28, 20, 0xC8CDD2, 1);
    mr_img_disc(im, 24, 26, 17, 0xE2E6EA, 1);
    mr_img_rrect(im, 10, 21, 32, 14, 3, 0x0D0F12, 1);
    for (int i = 0; i < 4; i++) mr_img_rrect(im, 12 + i * 7.5f, 23, 6, 10, 1, 0xF4F1E8, 1);
    mr_img_text(im, "0042", 26, 24.5f, 7, 1.3f, 0x16181A);
}

/* --- the scene ----------------------------------------------------------------------- */

static int wheel_x(int i)
{
    int ww = NW * DW + (NW - 1) * GAPW;
    return CX - ww / 2 + i * (DW + GAPW);
}

static void build(mr_scene_t *s)
{
    cnt_t *C = (cnt_t *)mr_alloc(sizeof(cnt_t));
    s->st = C;
    if (!C) return;
    for (int d = 0; d < 10; d++)
        if (mr_img_new(&C->dig[d], DW, DH)) digit_draw(&C->dig[d], d);
    if (mr_img_new(&C->plunger, PL_W, PL_H)) plunger_draw(&C->plunger);

    pad_draw(s->cv);
    body_draw(s->cv);
    mr_cv_keep(s->cv);

    /* the plunger: behind the body's top, so it sinks into it */
    C->pl = mr_img_obj(s->obj, &C->plunger);
    lv_obj_set_pos(C->pl, CX - PL_W / 2, PL_Y);
    lv_obj_move_to_index(C->pl, 0);

    for (int i = 0; i < NW; i++) {
        wheel_t *w = &C->w[i];
        w->box = lv_obj_create(s->obj);
        mr_plain(w->box);
        lv_obj_set_pos(w->box, wheel_x(i), CY - DH / 2);
        lv_obj_set_size(w->box, DW, DH);
        w->a = mr_img_obj(w->box, &C->dig[0]);
        w->b = mr_img_obj(w->box, &C->dig[0]);
        lv_obj_add_flag(w->b, LV_OBJ_FLAG_HIDDEN);
    }
    C->last = -1;

    lv_obj_t *hint = mr_label(s->obj, aos_font_small, 0xC9A27A, _("El botón del costado también suma"));
    lv_obj_set_width(hint, MR_W - 20);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint, 10, MR_TOUCH_BOT + 12);

    mr_zone(s, 8, MR_BAR + 2, MR_W - 16, 304 - MR_BAR - 2, 0);
    mr_minus(s, CX - 70, 308, 140, 48, 0);
}

static void sfree(mr_scene_t *s)
{
    cnt_t *C = ST;
    if (!C) return;
    for (int d = 0; d < 10; d++) mr_img_free(&C->dig[d]);
    mr_img_free(&C->plunger);
    mr_free(C);
    s->st = NULL;
}

static void wheel_rest(cnt_t *C, wheel_t *w, int d)
{
    w->shown = d;
    w->rolling = false;
    lv_image_set_src(w->a, &C->dig[d].dsc);
    lv_obj_set_y(w->a, 0);
    lv_obj_add_flag(w->b, LV_OBJ_FLAG_HIDDEN);
}

static void sync(mr_scene_t *s, bool anim)
{
    cnt_t *C = ST;
    if (!C) return;
    int v = s->m->s.pts[0];
    int dir = C->last < 0 ? 0 : v > C->last ? 1 : v < C->last ? -1 : 0;
    uint32_t now = mr_ams();
    bool kick = false;
    int step = 0;
    for (int i = NW - 1; i >= 0; i--) {
        int p10 = 1;
        for (int k = 0; k < NW - 1 - i; k++) p10 *= 10;
        int d = (v / p10) % 10;
        wheel_t *w = &C->w[i];
        if (!anim || dir == 0) {
            wheel_rest(C, w, d);
            continue;
        }
        if (w->rolling) wheel_rest(C, w, w->shown);   /* the last roll lands */
        if (d == w->shown) continue;
        w->from = w->shown;
        w->shown = d;
        w->dir = dir;
        w->t0 = now + (uint32_t)(step++ * KICK_MS);
        w->rolling = true;
        lv_image_set_src(w->a, &C->dig[w->from].dsc);
        lv_image_set_src(w->b, &C->dig[d].dsc);
        lv_obj_set_y(w->a, 0);
        lv_obj_set_y(w->b, dir > 0 ? DH : -DH);
        lv_obj_remove_flag(w->b, LV_OBJ_FLAG_HIDDEN);
        kick = true;
    }
    if (anim && dir > 0) {
        C->pushing = true;
        C->push_t0 = now;
        kick = true;
    }
    C->last = v;
    if (kick) mr_kick();
}

static bool frame(mr_scene_t *s, uint32_t now)
{
    cnt_t *C = ST;
    if (!C) return false;
    bool any = false;
    for (int i = 0; i < NW; i++) {
        wheel_t *w = &C->w[i];
        if (!w->rolling) continue;
        any = true;
        int32_t el = (int32_t)(now - w->t0);
        if (el < 0) continue;
        float t = (float)el / ROLL_MS;
        if (t >= 1.0f) {
            wheel_rest(C, w, w->shown);
            continue;
        }
        /* a spring: it overshoots a little and settles */
        float e = mr_ease_out(t);
        e += sinf(t * 3.14159f) * 0.08f;
        int off = (int)(e * DH);
        lv_obj_set_y(w->a, w->dir > 0 ? -off : off);
        lv_obj_set_y(w->b, w->dir > 0 ? DH - off : -DH + off);
    }
    if (C->pushing) {
        float t = (float)(now - C->push_t0) / PUSH_MS;
        if (t >= 1.0f) {
            C->pushing = false;
            lv_obj_set_y(C->pl, PL_Y);
        } else {
            any = true;
            lv_obj_set_y(C->pl, PL_Y + (int)(sinf(t * 3.14159f) * 12));
        }
    }
    return any;
}

const mr_scene_ops_t mr_contador_ops = { build, sfree, sync, frame };
