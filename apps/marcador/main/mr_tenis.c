/*
 * Marcador - tennis and padel: the court and its flip cards.
 *
 * The court seen from above with the net down the middle, a side for each:
 * a tap anywhere on your side is your point. On each side a flip card with
 * the points (0, 15, 30, 40, AD, or the tie-break's count), the games of the
 * set under it, a dot per set needed (lit when won) and a ball by the name
 * of whoever serves. The finished sets are written along the bottom.
 *
 * The rules are the model's (mr_point): sets to six by two or seven, a
 * tie-break at six all, advantage or golden point at forty all, best of one,
 * three or five. Tennis and padel only differ in the court and the names.
 *
 * A flip card is two halves. When the points change, the top half of the old
 * card folds down over the hinge (an lv_image squashed towards its bottom
 * edge) and the new bottom half unfolds from it, the way the cards of a real
 * flip scoreboard fall. The faces are painted with the stroke digits.
 */
#include "mr.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CW      132
#define CH      112
#define HALF    (CH / 2)
#define FLIP_MS 280
#define CARD_Y  80

typedef struct {
    mr_img_t  top[2], bot[2];   /* two faces, each in halves             */
    int       cur;              /* the face being shown                  */
    char      txt[8];
    lv_obj_t *o_top, *o_bot, *o_flap;
    uint32_t  t0;
    bool      flipping;
} card_t;

typedef struct {
    bool      padel;
    card_t    card[2];
    lv_obj_t *games[2], *ball[2], *dot[2][3], *sets;
    mr_img_t  ball_im;
} ten_t;

#define ST ((ten_t *)s->st)

/* --- drawing -------------------------------------------------------------------- */

static void court_draw(mr_cv_t *cv, bool padel)
{
    int w = cv->w, h = cv->h;
    uint32_t base = padel ? 0x1D4F94 : 0x2F7D54, out = padel ? 0x163B70 : 0x24603F;
    /* the court with the net vertical in the middle, a little in from the edges */
    int x0 = 14, x1 = w - 14, y0 = MR_BAR + 6, y1 = h - 8;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            bool in = x >= x0 && x < x1 && y >= y0 && y < y1;
            float n = 0.95f + 0.07f * mr_hashf(x, y, padel ? 5 : 6) + 0.05f * (mr_vnoise(x / 20.0f, y / 20.0f, 9) - 0.5f);
            cv->px[y * w + x] = mr_565(mr_rgb_scale(in ? base : out, n));
        }
    }
    const uint32_t L = 0xF2F2F2;
    const float a = 0.62f;
    /* outer lines */
    mr_cv_rrect(cv, x0, y0, x1 - x0, 3, 0, L, a);
    mr_cv_rrect(cv, x0, y1 - 3, x1 - x0, 3, 0, L, a);
    mr_cv_rrect(cv, x0, y0, 3, y1 - y0, 0, L, a);
    mr_cv_rrect(cv, x1 - 3, y0, 3, y1 - y0, 0, L, a);
    int cx = w / 2, cy = (y0 + y1) / 2;
    if (!padel) {
        /* singles sidelines, service lines and the centre service line */
        int in = 32;      /* the doubles alleys, under the names */
        mr_cv_rrect(cv, x0, y0 + in, x1 - x0, 2, 0, L, a * 0.9f);
        mr_cv_rrect(cv, x0, y1 - in - 2, x1 - x0, 2, 0, L, a * 0.9f);
        int sx0 = cx - 94, sx1 = cx + 94;
        mr_cv_rrect(cv, sx0, y0 + in, 2, y1 - y0 - 2 * in, 0, L, a * 0.9f);
        mr_cv_rrect(cv, sx1 - 2, y0 + in, 2, y1 - y0 - 2 * in, 0, L, a * 0.9f);
        mr_cv_rrect(cv, sx0, cy - 1, sx1 - sx0, 2, 0, L, a * 0.9f);
    } else {
        /* padel: service lines near the net, the centre line between them,
         * and the glass walls drawn as a pale band at the back */
        int sx0 = cx - 110, sx1 = cx + 110;
        mr_cv_rrect(cv, sx0, y0, 2, y1 - y0, 0, L, a * 0.9f);
        mr_cv_rrect(cv, sx1 - 2, y0, 2, y1 - y0, 0, L, a * 0.9f);
        mr_cv_rrect(cv, sx0, cy - 1, sx1 - sx0, 2, 0, L, a * 0.9f);
        mr_cv_rrect(cv, x0 + 3, y0 + 3, 8, y1 - y0 - 6, 0, 0xBFE3FF, 0.18f);
        mr_cv_rrect(cv, x1 - 11, y0 + 3, 8, y1 - y0 - 6, 0, 0xBFE3FF, 0.18f);
    }
    /* the net: its shadow, the mesh and the white tape */
    for (int y = y0 - 4; y < y1 + 4; y++) {
        mr_cv_mix(cv, cx + 3, y, 0x000000, 0.30f);
        mr_cv_mix(cv, cx + 4, y, 0x000000, 0.18f);
        for (int x = cx - 3; x <= cx + 2; x++)
            mr_cv_mix(cv, x, y, ((x + y) & 3) ? 0x10161A : 0x6A7278, 0.75f);
        mr_cv_mix(cv, cx - 1, y, 0xFFFFFF, 0.9f);
        mr_cv_mix(cv, cx, y, 0xFFFFFF, 0.9f);
    }
}

static void ball_draw(mr_img_t *im, float cx, float cy, float r)
{
    mr_img_disc(im, cx + 1, cy + 1.5f, r, 0x000000, 0.35f);
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = sqrtf(dx * dx + dy * dy);
            float cov = mr_clampf(r + 0.5f - d, 0, 1);
            if (cov <= 0) continue;
            float nz = sqrtf(mr_clampf(1.0f - (d / r) * (d / r), 0, 1));
            float dif = mr_clampf((-0.5f * dx - 0.6f * dy) / r + 0.65f * nz, 0, 1);
            uint32_t c = mr_rgb_scale(0xD7F03A, 0.55f + 0.55f * dif);
            /* the seam: two curves facing away */
            float s1 = fabsf(sqrtf((dx + r * 1.15f) * (dx + r * 1.15f) + dy * dy) - r * 0.95f);
            float s2 = fabsf(sqrtf((dx - r * 1.15f) * (dx - r * 1.15f) + dy * dy) - r * 0.95f);
            float sw = mr_minf(s1, s2);
            if (sw < r * 0.10f + 0.4f) c = mr_rgb_mix(c, 0xFFFFFF, 0.85f);
            mr_img_over(im, x, y, c, cov);
        }
    }
}

void mr_thumb_tenis(mr_img_t *im, bool padel)
{
    if (!mr_img_new(im, 52, 52)) return;
    mr_img_disc(im, 26, 26, 25, padel ? 0x1D4F94 : 0x2F7D54, 1);
    if (!padel) {
        ball_draw(im, 26, 26, 15);
        return;
    }
    /* a padel racket: the solid face with its holes, and the grip */
    mr_img_capsule(im, 26, 31, 26, 47, 3.5f, 0x1A1A1A, 1);
    mr_img_disc(im, 26, 21, 14, 0x111827, 1);
    mr_img_disc(im, 26, 21, 12.5f, 0xE8EEF5, 1);
    for (int i = -2; i <= 2; i++)
        for (int j = -2; j <= 2; j++)
            if (i * i + j * j <= 5) mr_img_disc(im, 26 + i * 4.2f, 21 + j * 4.2f, 1.2f, 0x60708A, 1);
    ball_draw(im, 40, 39, 6);
}

/* one face of a card: the dark card, a hinge line, the points painted white */
static void face_paint(card_t *c, int f, const char *txt)
{
    mr_img_t full;
    if (!mr_img_new(&full, CW, CH)) return;
    mr_img_rrect(&full, 1, 1, CW - 2, CH - 2, 12, 0x24272C, 1);
    for (int y = 0; y < CH; y++) {
        /* a little light on the top half, the bottom one in the card's shade */
        float k = y < HALF ? 1.10f - 0.10f * y / HALF : 0.94f - 0.08f * (y - HALF) / HALF;
        for (int x = 0; x < CW; x++) {
            uint32_t p = full.px[y * CW + x];
            if (!(p >> 24)) continue;
            full.px[y * CW + x] = (p & 0xFF000000u) | mr_rgb_scale(p & 0xFFFFFF, k);
        }
    }
    float h = strlen(txt) > 1 ? 68.0f : 72.0f;
    mr_img_text(&full, txt, CW * 0.5f, (CH - h) * 0.5f, h, 8.5f, 0xF5F5F0);
    /* the hinge: a gap across the middle */
    for (int x = 0; x < CW; x++) {
        if (full.px[(HALF - 1) * CW + x] >> 24) full.px[(HALF - 1) * CW + x] = 0xFF0A0B0Cu;
        if (full.px[HALF * CW + x] >> 24) full.px[HALF * CW + x] = 0xFF15171Au;
    }
    mr_img_clear(&c->top[f]);
    mr_img_clear(&c->bot[f]);
    memcpy(c->top[f].px, full.px, (size_t)CW * HALF * 4);
    memcpy(c->bot[f].px, full.px + CW * HALF, (size_t)CW * HALF * 4);
    mr_img_free(&full);
}

/* --- the card ---------------------------------------------------------------------- */

static void card_show(card_t *c)
{
    lv_image_set_src(c->o_top, &c->top[c->cur].dsc);
    lv_image_set_src(c->o_bot, &c->bot[c->cur].dsc);
    lv_obj_invalidate(c->o_top);
    lv_obj_invalidate(c->o_bot);
    lv_obj_add_flag(c->o_flap, LV_OBJ_FLAG_HIDDEN);
    c->flipping = false;
}

static void card_set(card_t *c, const char *txt, bool anim)
{
    if (!strcmp(c->txt, txt) && c->top[c->cur].px) return;
    if (c->flipping) card_show(c);          /* a flip in progress lands at once */
    int nf = 1 - c->cur;
    face_paint(c, nf, txt);
    snprintf(c->txt, sizeof c->txt, "%s", txt);
    if (!anim) {
        c->cur = nf;
        card_show(c);
        return;
    }
    /* the new top is behind the old one, which folds down */
    int old = c->cur;
    c->cur = nf;
    lv_image_set_src(c->o_top, &c->top[nf].dsc);
    lv_image_set_src(c->o_bot, &c->bot[old].dsc);
    lv_image_set_src(c->o_flap, &c->top[old].dsc);
    lv_obj_set_y(c->o_flap, CARD_Y);
    lv_image_set_pivot(c->o_flap, CW / 2, HALF);
    lv_image_set_scale_y(c->o_flap, 256);
    lv_obj_remove_flag(c->o_flap, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(c->o_top);
    lv_obj_invalidate(c->o_bot);
    c->t0 = mr_ams();
    c->flipping = true;
}

static bool card_frame(card_t *c, uint32_t now)
{
    if (!c->flipping) return false;
    float t = (float)(now - c->t0) / FLIP_MS;
    if (t >= 1.0f) {
        card_show(c);
        return false;
    }
    if (t < 0.5f) {
        /* the old top folds towards the hinge */
        float k = cosf(t * 3.14159f);
        lv_image_set_scale_y(c->o_flap, (uint32_t)(256 * mr_clampf(k, 0.02f, 1)));
    } else {
        /* the new bottom falls open from the hinge */
        if (lv_image_get_src(c->o_flap) != &c->bot[c->cur].dsc) {
            lv_image_set_src(c->o_flap, &c->bot[c->cur].dsc);
            lv_obj_set_y(c->o_flap, CARD_Y + HALF);
            lv_image_set_pivot(c->o_flap, CW / 2, 0);
        }
        float k = -cosf(t * 3.14159f);
        lv_image_set_scale_y(c->o_flap, (uint32_t)(256 * mr_clampf(k, 0.02f, 1)));
    }
    return true;
}

/* --- the scene ----------------------------------------------------------------------- */

static void build(mr_scene_t *s)
{
    ten_t *T = (ten_t *)mr_alloc(sizeof(ten_t));
    s->st = T;
    if (!T) return;
    T->padel = s->mode == MR_PADEL;
    court_draw(s->cv, T->padel);
    mr_cv_keep(s->cv);
    if (mr_img_new(&T->ball_im, 20, 20)) ball_draw(&T->ball_im, 9.5f, 9.5f, 7.5f);

    for (int p = 0; p < 2; p++) {
        int x0 = p * (MR_W / 2), hw = MR_W / 2;
        card_t *c = &T->card[p];
        for (int f = 0; f < 2; f++) {
            mr_img_new(&c->top[f], CW, HALF);
            mr_img_new(&c->bot[f], CW, HALF);
        }
        int cx = x0 + (hw - CW) / 2;
        c->o_top = mr_img_obj(s->obj, &c->top[0]);
        lv_obj_set_pos(c->o_top, cx, CARD_Y);
        c->o_bot = mr_img_obj(s->obj, &c->bot[0]);
        lv_obj_set_pos(c->o_bot, cx, CARD_Y + HALF);
        c->o_flap = mr_img_obj(s->obj, &c->top[0]);
        lv_obj_set_pos(c->o_flap, cx, CARD_Y);
        lv_obj_add_flag(c->o_flap, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *n = mr_label(s->obj, aos_font_body, mr_player_color(s->mode, p), mr_player_name(s->mode, 2, p));
        lv_obj_set_width(n, hw - 48);
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(n, x0 + 24, 48);
        T->ball[p] = mr_img_obj(s->obj, &T->ball_im);
        lv_obj_set_pos(T->ball[p], p ? x0 + hw - 36 : x0 + 16, 51);

        lv_obj_t *gl = mr_label(s->obj, aos_font_small, 0xDDE6DD, _("juegos"));
        lv_obj_set_width(gl, hw);
        lv_obj_set_style_text_align(gl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(gl, x0, CARD_Y + CH + 8);
        T->games[p] = mr_label(s->obj, aos_font_huge, 0xFFFFFF, "0");
        lv_obj_set_width(T->games[p], hw);
        lv_obj_set_style_text_align(T->games[p], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(T->games[p], x0, CARD_Y + CH + 26);

        int need = mr_need_sets(s->m);
        for (int i = 0; i < 3; i++) {
            lv_obj_t *d = lv_obj_create(s->obj);
            mr_plain(d);
            lv_obj_set_size(d, 16, 16);
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_border_width(d, 2, 0);
            lv_obj_set_style_border_color(d, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(0xFFD60A), 0);
            lv_obj_set_pos(d, x0 + hw / 2 - (need * 24 - 8) / 2 + i * 24, CARD_Y + CH + 92);
            if (i >= need) lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
            T->dot[p][i] = d;
        }
    }
    /* the finished sets, on a dark pill so the net does not cross them */
    T->sets = mr_label(s->obj, aos_font_body, 0xFFFFFF, "");
    lv_obj_set_style_bg_color(T->sets, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(T->sets, 170, 0);
    lv_obj_set_style_radius(T->sets, 10, 0);
    lv_obj_set_style_pad_hor(T->sets, 12, 0);
    lv_obj_set_style_pad_ver(T->sets, 3, 0);
    lv_obj_align(T->sets, LV_ALIGN_TOP_MID, 0, MR_TOUCH_BOT + 10);

    for (int p = 0; p < 2; p++) mr_zone(s, p * (MR_W / 2) + 4, MR_BAR + 2, MR_W / 2 - 8, MR_TOUCH_BOT - MR_BAR - 2, p);
}

static void sfree(mr_scene_t *s)
{
    ten_t *T = ST;
    if (!T) return;
    for (int p = 0; p < 2; p++)
        for (int f = 0; f < 2; f++) {
            mr_img_free(&T->card[p].top[f]);
            mr_img_free(&T->card[p].bot[f]);
        }
    mr_img_free(&T->ball_im);
    mr_free(T);
    s->st = NULL;
}

static void sync(mr_scene_t *s, bool anim)
{
    ten_t *T = ST;
    if (!T) return;
    const mr_mode_t *m = s->m;
    int serve = mr_serving(&m->s);
    bool kick = false;
    for (int p = 0; p < 2; p++) {
        card_set(&T->card[p], mr_tennis_pts(m, p), anim);
        kick |= T->card[p].flipping;
        char b[8];
        lv_snprintf(b, sizeof b, "%d", m->s.games[p]);
        lv_label_set_text(T->games[p], b);
        if (serve == p && m->s.winner < 0) lv_obj_remove_flag(T->ball[p], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(T->ball[p], LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < 3; i++)
            lv_obj_set_style_bg_opa(T->dot[p][i], i < m->s.sets[p] ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    char b[64];
    int k = 0;
    b[0] = 0;
    for (int i = 0; i < m->s.ndone && k < (int)sizeof b - 10; i++)
        k += lv_snprintf(b + k, sizeof b - k, i ? "   %d-%d" : "%d-%d", m->s.done[i][0], m->s.done[i][1]);
    lv_label_set_text(T->sets, b);
    if (b[0]) lv_obj_remove_flag(T->sets, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(T->sets, LV_OBJ_FLAG_HIDDEN);
    if (kick) mr_kick();
}

static bool frame(mr_scene_t *s, uint32_t now)
{
    ten_t *T = ST;
    if (!T) return false;
    bool a = card_frame(&T->card[0], now);
    bool b = card_frame(&T->card[1], now);
    return a || b;
}

const mr_scene_ops_t mr_tenis_ops = { build, sfree, sync, frame };
