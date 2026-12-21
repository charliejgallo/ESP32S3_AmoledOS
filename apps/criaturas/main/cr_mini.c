/*
 * Criaturas - the three games.
 *
 * Duel:   turns against a wild creature. Attacking, a needle sweeps a bar and
 *         a tap in the green hits, in the gold is a critical; defending, a
 *         ring closes on a circle and a tap when they meet blocks.
 * Flight: thirty seconds catching stardust as it falls, moved by tilting the
 *         watch (relative to how it was held at the start, so it works in
 *         the hand and on the wrist alike) or by holding a side of the
 *         screen. Shadows take stars away.
 * Runes:  the creature lights runes in order and they are repeated, one more
 *         each round.
 *
 * All of it is LVGL objects over a still background: a frame moves a few
 * small things and LVGL repaints only those. 30 frames a second at most.
 */
#include "cr_mini.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "cr_art.h"
#include "cr_text.h"

#define FRAME_MS 33
#define SCR_W    368
#define SCR_H    448

/* ---- shared ---------------------------------------------------------------- */

typedef struct {
    lv_obj_t *o;
    int32_t   x, y;        /* 1/16 px */
    int32_t   vy;
    uint8_t   kind;
    bool      on;
} item_t;

#define N_ITEMS 10
#define N_RUNES 4
#define SEQ_MAX 16

struct cr_mini {
    lv_obj_t   *page;
    lv_timer_t *timer;
    int         mode;
    cr_beast_t  me;
    int         arena;
    uint32_t    rng;
    uint32_t    t0;            /* uptime at start */
    uint32_t    t_phase;       /* uptime the phase began */
    int         phase;
    bool        done;
    bool        tap;           /* a press since the last frame */
    lv_point_t  press;
    bool        holding;
    cr_mini_result_t res;

    /* the creature(s) */
    cr_img_t    me_img[2];     /* idle, action */
    lv_obj_t   *me_o;
    int         me_w, me_h;
    cr_img_t    foe_img[2];
    lv_obj_t   *foe_o;
    cr_beast_t  foe;
    int         me_x, me_y, foe_x, foe_y;

    lv_obj_t   *hint;
    lv_obj_t   *pop;           /* "¡Crítico!" */
    uint32_t    pop_until;

    /* duel */
    int32_t     hp, hp_max, fhp, fhp_max;
    uint32_t    pw, fpw;
    lv_obj_t   *hp_bar, *fhp_bar, *hp_fill, *fhp_fill;
    lv_obj_t   *bar, *zone, *gold, *needle;
    int32_t     needle_x, needle_v, zone_x;
    lv_obj_t   *ring, *target;
    int32_t     ring_d;
    int         lunge;         /* frames of the attack's lunge left */
    bool        lunge_me;

    /* flight */
    cr_pic_t    star_img, big_img, dark_img;
    item_t      items[N_ITEMS];
    int32_t     cx;            /* creature x, 1/16 px */
    float       ay0;
    bool        imu_ok;
    uint32_t    next_spawn;
    lv_obj_t   *l_time, *l_score;
    int         last_secs;
    uint32_t    hurt_until;

    /* runes */
    lv_obj_t   *tile[N_RUNES];
    lv_obj_t   *glyph[N_RUNES];
    uint8_t     seq[SEQ_MAX];
    int         seq_n, seq_i;
    int         lit;
    uint32_t    lit_until;
    lv_obj_t   *l_round;
};

enum { PH_INTRO, PH_ATTACK, PH_ATK_ANIM, PH_DEFEND, PH_DEF_ANIM, PH_END,
       PH_PLAY, PH_SHOW, PH_INPUT, PH_GOOD };

static uint32_t rnd(cr_mini_t *m)
{
    m->rng ^= m->rng << 13;
    m->rng ^= m->rng >> 17;
    m->rng ^= m->rng << 5;
    return m->rng;
}

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, t);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t col, int radius)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void center_label(lv_obj_t *l, int y)
{
    lv_obj_set_width(l, SCR_W - 40);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, 20, y);
}

static void set_text(lv_obj_t *l, const char *t)
{
    const char *cur = lv_label_get_text(l);
    if (!cur || strcmp(cur, t) != 0) {
        lv_label_set_text(l, t);
    }
}

static void pop(cr_mini_t *m, const char *t, uint32_t col, uint32_t ms)
{
    lv_label_set_text(m->pop, t);
    lv_obj_set_style_text_color(m->pop, lv_color_hex(col), 0);
    lv_obj_remove_flag(m->pop, LV_OBJ_FLAG_HIDDEN);
    m->pop_until = now_ms() + ms;
}

static void beep(int hz, int ms)
{
    aos_hal_beep(hz, ms);
}

/* a creature's two looks (idle: frame 0, action: frame 2), painted into two
 * images of one size with the anchor at the same pixel, so that swapping
 * them does not move it */
static lv_obj_t *beast_obj(cr_mini_t *m, cr_img_t img[2], const cr_beast_t *b, bool large,
                           int *w_out, int *h_out, bool mirror, int stage)
{
    int l = 0, r = 0, t = 0, d = 0;
    for (int k = 0; k < 2; k++) {
        int ax, ay, w, h;
        if (cr_beast_box(b->body, stage, k * 2, large, &ax, &ay, &w, &h)) {
            int lx = mirror ? w - ax : ax, rx = mirror ? ax : w - ax;
            if (lx > l) l = lx;
            if (rx > r) r = rx;
            if (ay > t) t = ay;
            if (h - ay > d) d = h - ay;
        }
    }
    int W = l + r, H = t + d;
    for (int k = 0; k < 2; k++) {
        if (cr_img_alloc(&img[k], W, H, true)) {
            cr_paint_beast(&img[k], l, t, b->body, b->elem, stage, k * 2, large,
                           CR_PAINT_NOSHADOW | (mirror ? CR_PAINT_MIRROR : 0u));
        }
    }
    lv_obj_t *o = lv_image_create(m->page);
    if (img[0].buf) {
        lv_image_set_src(o, &img[0].dsc);
    }
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    if (w_out) *w_out = W;
    if (h_out) *h_out = H;
    return o;
}

static void bar_set(lv_obj_t *fill, int full_w, int32_t v, int32_t max)
{
    if (max <= 0) {
        max = 1;
    }
    if (v < 0) {
        v = 0;
    }
    int w = (int)((int64_t)full_w * v / max);
    if (w < 2 && v > 0) {
        w = 2;
    }
    if (lv_obj_get_width(fill) != w) {
        lv_obj_set_width(fill, w);
    }
}

/* ---- duel ---------------------------------------------------------------------- */

#define BAR_X  34
#define BAR_Y  322
#define BAR_W  300
#define BAR_H  30
#define RING_CX 184
#define RING_CY 352
#define TARGET_D 70
#define HPW    150

static void duel_zone(cr_mini_t *m)
{
    int zw = 96 - (m->arena > 12 ? 36 : m->arena * 3);
    m->zone_x = 20 + (int32_t)(rnd(m) % (uint32_t)(BAR_W - 40 - zw));
    lv_obj_set_x(m->zone, m->zone_x);
    lv_obj_set_width(m->zone, zw);
    lv_obj_set_x(m->gold, m->zone_x + zw / 2 - 12);
}

static void duel_phase(cr_mini_t *m, int ph)
{
    m->phase = ph;
    m->t_phase = now_ms();
    bool atk = ph == PH_ATTACK, def = ph == PH_DEFEND;
    if (atk) {
        duel_zone(m);
        m->needle_x = 0;
        int sp = 7 + (m->arena > 16 ? 16 : m->arena);
        m->needle_v = sp * 16;
        set_text(m->hint, _("¡Tocá en la zona para atacar!"));
    } else if (def) {
        m->ring_d = 150;
        set_text(m->hint, _("¡Tocá cuando el anillo toque el círculo!"));
    } else if (ph == PH_ATK_ANIM || ph == PH_DEF_ANIM) {
        set_text(m->hint, "");
    }
    if (atk) {
        lv_obj_remove_flag(m->bar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(m->bar, LV_OBJ_FLAG_HIDDEN);
    }
    if (def) {
        lv_obj_remove_flag(m->ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(m->target, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(m->ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(m->target, LV_OBJ_FLAG_HIDDEN);
    }
}

static void duel_build(cr_mini_t *m)
{
    /* the wild one: a species up to the arena's reach, rare now and then */
    int reach = 2 + m->arena / 2;
    if (reach > CR_N_SPECIES) {
        reach = CR_N_SPECIES;
    }
    memset(&m->foe, 0, sizeof m->foe);
    m->foe.used = 1;
    m->foe.body = (uint8_t)(rnd(m) % (uint32_t)reach);
    m->foe.elem = (rnd(m) % 5 == 0) ? (uint8_t)(rnd(m) % CR_N_SPECIES) : m->foe.body;
    m->foe.level = CR_ADULT_LVL;
    m->pw = cr_power(&m->me);
    m->fpw = cr_wild_power(m->arena);
    m->hp_max = m->hp = (int32_t)m->pw * 5;
    m->fhp_max = m->fhp = (int32_t)m->fpw * 5;

    lv_obj_set_style_bg_color(m->page, lv_color_hex(0x0E0A16), 0);
    lv_obj_set_style_bg_grad_color(m->page, lv_color_hex(cr_elem_tint(m->foe.elem, 1, 22)), 0);
    lv_obj_set_style_bg_grad_dir(m->page, LV_GRAD_DIR_VER, 0);

    int fw = 0, fh = 0;
    m->foe_o = beast_obj(m, m->foe_img, &m->foe, false, &fw, &fh, true,  /* facing ours */
                         m->arena >= 10 ? 3 : 2);
    m->foe_x = 280 - fw / 2;
    m->foe_y = 172 - fh;
    lv_obj_set_pos(m->foe_o, m->foe_x, m->foe_y);

    char name[48], line[80];
    cr_beast_name(m->foe.body, m->foe.elem, name, sizeof name);
    lv_obj_t *l = label(m->page, aos_font_body, 0xFFFFFF, name);
    lv_obj_set_pos(l, 30, 62);
    lv_obj_set_width(l, 172);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    snprintf(line, sizeof line, _("Salvaje · rango %d"), m->arena + 1);
    l = label(m->page, aos_font_small, 0xB0A8C0, line);
    lv_obj_set_pos(l, 30, 88);
    m->fhp_bar = box(m->page, 30, 114, HPW, 12, 0x2A2030, 6);
    m->fhp_fill = box(m->fhp_bar, 0, 0, HPW, 12, 0xFF5A4A, 6);

    m->me_o = beast_obj(m, m->me_img, &m->me, false, &m->me_w, &m->me_h, false, cr_stage(&m->me));
    m->me_x = 96 - m->me_w / 2;
    m->me_y = 262 - m->me_h;
    lv_obj_set_pos(m->me_o, m->me_x, m->me_y);
    cr_beast_name(m->me.body, m->me.elem, name, sizeof name);
    l = label(m->page, aos_font_body, 0xFFFFFF, name);
    lv_obj_set_pos(l, 186, 186);
    lv_obj_set_width(l, 160);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    m->hp_bar = box(m->page, 186, 216, HPW, 12, 0x20302A, 6);
    m->hp_fill = box(m->hp_bar, 0, 0, HPW, 12, 0x4ADE80, 6);

    m->bar = box(m->page, BAR_X, BAR_Y, BAR_W, BAR_H, 0x3A2030, 10);
    m->zone = box(m->bar, 0, 0, 90, BAR_H, 0x2FA864, 6);
    m->gold = box(m->bar, 0, 0, 24, BAR_H, 0xFFD24A, 6);
    m->needle = box(m->bar, 0, 0, 6, BAR_H, 0xFFFFFF, 3);

    m->target = box(m->page, RING_CX - TARGET_D / 2, RING_CY - TARGET_D / 2, TARGET_D, TARGET_D,
                    0x000000, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(m->target, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m->target, 6, 0);
    lv_obj_set_style_border_color(m->target, lv_color_hex(0x8AF0FF), 0);
    lv_obj_set_style_border_opa(m->target, LV_OPA_60, 0);
    m->ring = box(m->page, RING_CX - 100, RING_CY - 100, 200, 200, 0x000000, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(m->ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m->ring, 5, 0);
    lv_obj_set_style_border_color(m->ring, lv_color_hex(0xFF5A4A), 0);

    m->hint = label(m->page, aos_font_small, 0xE0D8F0, "");
    center_label(m->hint, 262);
    lv_label_set_long_mode(m->hint, LV_LABEL_LONG_MODE_WRAP);

    cr_beast_name(m->foe.body, m->foe.elem, name, sizeof name);
    snprintf(line, sizeof line, _("¡%s te desafía!"), name);
    set_text(m->hint, line);
    duel_phase(m, PH_INTRO);
    lv_obj_add_flag(m->bar, LV_OBJ_FLAG_HIDDEN);
}

static int32_t vary(cr_mini_t *m, uint32_t p)
{
    return (int32_t)(p * (85u + rnd(m) % 31u) / 100u);
}

static void duel_frame(cr_mini_t *m, uint32_t t)
{
    uint32_t dt = t - m->t_phase;

    /* the lunge of whoever attacks */
    if (m->lunge > 0) {
        m->lunge--;
        int off = (m->lunge > 3 ? 6 - m->lunge : m->lunge) * 8;
        if (m->lunge_me) {
            lv_obj_set_pos(m->me_o, m->me_x + off, m->me_y - off / 2);
            lv_image_set_src(m->me_o, &m->me_img[m->lunge ? 1 : 0].dsc);
        } else {
            lv_obj_set_pos(m->foe_o, m->foe_x - off, m->foe_y + off / 2);
            lv_image_set_src(m->foe_o, &m->foe_img[m->lunge ? 1 : 0].dsc);
        }
    }

    switch (m->phase) {
    case PH_INTRO:
        if (dt > 1300) {
            duel_phase(m, PH_ATTACK);
        }
        break;
    case PH_ATTACK: {
        m->needle_x += m->needle_v;
        int lim = (BAR_W - 6) * 16;
        if (m->needle_x < 0) {
            m->needle_x = -m->needle_x;
            m->needle_v = -m->needle_v;
        } else if (m->needle_x > lim) {
            m->needle_x = 2 * lim - m->needle_x;
            m->needle_v = -m->needle_v;
        }
        int nx = m->needle_x / 16;
        lv_obj_set_x(m->needle, nx);
        if (m->tap) {
            int c = nx + 3;
            int zw = lv_obj_get_width(m->zone);
            int32_t dmg = 0;
            if (c >= m->zone_x + zw / 2 - 12 && c <= m->zone_x + zw / 2 + 12) {
                dmg = vary(m, m->pw) * 2;
                pop(m, _("¡Crítico!"), 0xFFD24A, 900);
                beep(1320, 60);
            } else if (c >= m->zone_x && c <= m->zone_x + zw) {
                dmg = vary(m, m->pw);
                pop(m, _("¡Golpe!"), 0xFFFFFF, 800);
                beep(880, 50);
            } else {
                pop(m, _("Fallaste"), 0x9A90B0, 800);
                beep(220, 80);
            }
            if (dmg) {
                m->fhp -= dmg;
                m->lunge = 6;
                m->lunge_me = true;
            }
            bar_set(m->fhp_fill, HPW, m->fhp, m->fhp_max);
            duel_phase(m, PH_ATK_ANIM);
        }
        break;
    }
    case PH_ATK_ANIM:
        if (dt > 800) {
            if (m->fhp <= 0) {
                m->res.won = true;
                pop(m, _("¡Ganaste!"), 0x4ADE80, 2000);
                beep(988, 80);
                set_text(m->hint, "");
                duel_phase(m, PH_END);
            } else {
                duel_phase(m, PH_DEFEND);
            }
        }
        break;
    case PH_DEFEND: {
        /* the ring closes faster as the arena climbs */
        int sp = 3 + (m->arena > 18 ? 6 : m->arena / 3);
        m->ring_d -= sp;
        int d = m->ring_d < 20 ? 20 : m->ring_d;
        lv_obj_set_size(m->ring, d, d);
        lv_obj_set_pos(m->ring, RING_CX - d / 2, RING_CY - d / 2);
        bool late = m->ring_d < TARGET_D - 30;
        if (m->tap || late) {
            int err = m->ring_d - TARGET_D;
            if (err < 0) {
                err = -err;
            }
            int32_t dmg = vary(m, m->fpw);
            if (!late && err <= 14) {
                dmg /= 5;
                pop(m, _("¡Bloqueado!"), 0x8AF0FF, 800);
                beep(660, 50);
            } else {
                pop(m, late ? _("¡Te alcanzó!") : _("¡Muy pronto!"), 0xFF8A7A, 800);
                beep(180, 90);
            }
            m->hp -= dmg;
            m->lunge = 6;
            m->lunge_me = false;
            bar_set(m->hp_fill, HPW, m->hp, m->hp_max);
            duel_phase(m, PH_DEF_ANIM);
        }
        break;
    }
    case PH_DEF_ANIM:
        if (dt > 800) {
            if (m->hp <= 0) {
                m->res.won = false;
                pop(m, _("Perdiste"), 0xFF8A7A, 2000);
                set_text(m->hint, "");
                duel_phase(m, PH_END);
            } else {
                duel_phase(m, PH_ATTACK);
            }
        }
        break;
    case PH_END:
        if (dt > 1600) {
            int r = m->arena > 20 ? 20 : m->arena;
            m->res.tenths = m->res.won ? (uint32_t)(80 + 8 * r) : 10;
            m->res.score = m->res.won ? 1 : 0;
            m->done = true;
        }
        break;
    default:
        break;
    }
}

/* ---- flight ---------------------------------------------------------------------- */

#define FLY_SECS 30

static void fly_build(cr_mini_t *m)
{
    lv_obj_set_style_bg_color(m->page, lv_color_hex(0x070818), 0);
    lv_obj_set_style_bg_grad_color(m->page, lv_color_hex(0x24124A), 0);
    lv_obj_set_style_bg_grad_dir(m->page, LV_GRAD_DIR_VER, 0);
    /* a still sky */
    for (int i = 0; i < 26; i++) {
        int s = 2 + (int)(rnd(m) % 2);
        lv_obj_t *d = box(m->page, 20 + (int)(rnd(m) % 328), 30 + (int)(rnd(m) % 360), s, s,
                          0xB8C0FF, 1);
        lv_obj_set_style_bg_opa(d, (lv_opa_t)(60 + rnd(m) % 120), 0);
    }
    cr_pic_ess(&m->star_img, CR_SIZE_S);
    cr_pic_ess(&m->big_img, CR_SIZE_M);
    cr_pic_ess_ex(&m->dark_img, CR_SIZE_S, CR_PAINT_DARK, cr_rgb565(0x5A3A78));
    for (int i = 0; i < N_ITEMS; i++) {
        lv_obj_t *o = lv_image_create(m->page);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        m->items[i].o = o;
    }
    m->me_o = beast_obj(m, m->me_img, &m->me, false, &m->me_w, &m->me_h, false, cr_stage(&m->me));
    m->cx = (SCR_W / 2 - m->me_w / 2) * 16;
    m->me_y = 396 - m->me_h;
    lv_obj_set_pos(m->me_o, m->cx / 16, m->me_y);

    m->l_time = label(m->page, aos_font_title, 0xFFFFFF, "0:30");
    center_label(m->l_time, 22);
    m->l_score = label(m->page, aos_font_body, 0xFFE68A, "0");
    center_label(m->l_score, 58);
    m->hint = label(m->page, aos_font_small, 0xB8B0D8,
                    _("Inclinalo o tocá a un lado"));
    center_label(m->hint, 400);
    m->last_secs = -1;

    aos_imu_t imu;
    m->imu_ok = aos_hal_imu_read(&imu);
    m->ay0 = m->imu_ok ? imu.ay : 0.0f;
    m->next_spawn = now_ms() + 400;
    m->phase = PH_PLAY;
}

static void fly_spawn(cr_mini_t *m, uint32_t t)
{
    for (int i = 0; i < N_ITEMS; i++) {
        item_t *it = &m->items[i];
        if (it->on) {
            continue;
        }
        uint32_t el = t - m->t0;
        uint32_t r = rnd(m) % 100;
        int dark_pct = 12 + (int)(el / 1500);               /* more shadows later */
        it->kind = r < 8 ? 1 : (r < 8 + (uint32_t)dark_pct ? 2 : 0);
        const lv_image_dsc_t *src = it->kind == 1 ? &m->big_img.img.dsc :
                                    it->kind == 2 ? &m->dark_img.img.dsc : &m->star_img.img.dsc;
        int w = it->kind == 1 ? m->big_img.img.w : m->star_img.img.w;
        it->x = (20 + (int32_t)(rnd(m) % (uint32_t)(SCR_W - 40 - w))) * 16;
        it->y = -w * 16;
        it->vy = (36 + (int32_t)(rnd(m) % 28) + (int32_t)(el / 1000)) ;
        it->on = true;
        lv_image_set_src(it->o, src);
        lv_obj_set_pos(it->o, it->x / 16, it->y / 16);
        lv_obj_remove_flag(it->o, LV_OBJ_FLAG_HIDDEN);
        break;
    }
    uint32_t el = t - m->t0;
    uint32_t gap = 520 - (el / 100 > 260 ? 260 : el / 100);
    m->next_spawn = t + gap + rnd(m) % 200;
}

static void fly_frame(cr_mini_t *m, uint32_t t)
{
    uint32_t el = t - m->t0;
    int secs = FLY_SECS - (int)(el / 1000);
    if (secs < 0) {
        secs = 0;
    }
    if (secs != m->last_secs) {
        char b[16];
        snprintf(b, sizeof b, "0:%02d", secs);
        set_text(m->l_time, b);
        m->last_secs = secs;
        if (el > 3000) {
            lv_obj_add_flag(m->hint, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (m->phase == PH_END) {
        if (t - m->t_phase > 1500) {
            m->res.won = true;
            m->res.tenths = m->res.score * 5u / 2u;
            m->done = true;
        }
        return;
    }
    if (el >= FLY_SECS * 1000) {
        m->phase = PH_END;
        m->t_phase = t;
        char b[48];
        snprintf(b, sizeof b, _("¡%u estrellas!"), (unsigned)m->res.score);
        pop(m, b, 0xFFE68A, 2000);
        beep(988, 80);
        for (int i = 0; i < N_ITEMS; i++) {
            lv_obj_add_flag(m->items[i].o, LV_OBJ_FLAG_HIDDEN);
            m->items[i].on = false;
        }
        return;
    }

    /* steer: a held side wins over the tilt */
    int32_t v = 0;
    if (m->holding) {
        v = m->press.x < SCR_W / 2 ? -150 : 150;
    } else if (m->imu_ok) {
        aos_imu_t imu;
        if (aos_hal_imu_read(&imu)) {
            /* the right of the screen is -ay, in the hand and on the wrist */
            float tilt = -(imu.ay - m->ay0);
            v = (int32_t)(tilt * 600.0f);
            if (v > 170) v = 170;
            if (v < -170) v = -170;
            if (v > -12 && v < 12) v = 0;
        }
    }
    int32_t ox = m->cx;
    m->cx += v;
    int32_t maxx = (SCR_W - 8 - m->me_w) * 16;
    if (m->cx < 8 * 16) m->cx = 8 * 16;
    if (m->cx > maxx) m->cx = maxx;
    if (m->cx / 16 != ox / 16) {
        lv_obj_set_x(m->me_o, m->cx / 16);
    }
    /* flap every few frames */
    bool flap = ((el / 180) & 1) != 0;
    lv_image_set_src(m->me_o, &m->me_img[flap ? 1 : 0].dsc);

    if ((int32_t)(t - m->next_spawn) >= 0) {
        fly_spawn(m, t);
    }
    int mx0 = m->cx / 16 + m->me_w / 6, mx1 = m->cx / 16 + m->me_w * 5 / 6;
    int my0 = m->me_y + m->me_h / 6, my1 = m->me_y + m->me_h;
    for (int i = 0; i < N_ITEMS; i++) {
        item_t *it = &m->items[i];
        if (!it->on) {
            continue;
        }
        it->y += it->vy;
        int w = it->kind == 1 ? m->big_img.img.w : m->star_img.img.w;
        int x = it->x / 16, y = it->y / 16;
        if (y > SCR_H) {
            it->on = false;
            lv_obj_add_flag(it->o, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        if (x + w > mx0 && x < mx1 && y + w > my0 && y < my1) {
            it->on = false;
            lv_obj_add_flag(it->o, LV_OBJ_FLAG_HIDDEN);
            if (it->kind == 2) {
                m->res.score = m->res.score > 2 ? m->res.score - 2 : 0;
                pop(m, "-2", 0xC080FF, 500);
                beep(160, 70);
                m->hurt_until = t + 400;
            } else {
                m->res.score += it->kind == 1 ? 3 : 1;
                beep(it->kind == 1 ? 1568 : 1175, 25);
                if (it->kind == 1) {
                    pop(m, "+3", 0xFFE68A, 500);
                }
            }
            char b[16];
            snprintf(b, sizeof b, "%u", (unsigned)m->res.score);
            set_text(m->l_score, b);
            continue;
        }
        lv_obj_set_y(it->o, y);
    }
    lv_opa_t want = (int32_t)(m->hurt_until - t) > 0 && ((t / 80) & 1) ? LV_OPA_40 : LV_OPA_COVER;
    if (lv_obj_get_style_image_opa(m->me_o, 0) != want) {
        lv_obj_set_style_image_opa(m->me_o, want, 0);
    }
}

/* ---- runes ----------------------------------------------------------------------- */

static const uint32_t RUNE_COL[N_RUNES] = { 0xE0402A, 0x2AA69E, 0xA8B828, 0x8A48D0 };
static const int RUNE_HZ[N_RUNES] = { 392, 494, 587, 698 };
/* four glyphs, in a 60 x 60 box */
static const lv_point_precise_t G0[] = { {30, 4}, {30, 56}, {30, 30}, {52, 12} };
static const lv_point_precise_t G1[] = { {8, 52}, {30, 8}, {52, 52}, {8, 52} };
static const lv_point_precise_t G2[] = { {12, 8}, {48, 52}, {12, 52}, {48, 8} };
static const lv_point_precise_t G3[] = { {30, 4}, {54, 30}, {30, 56}, {6, 30}, {30, 4} };
static const lv_point_precise_t *const GLYPH[N_RUNES] = { G0, G1, G2, G3 };
static const int GLYPH_N[N_RUNES] = { 4, 4, 4, 5 };

#define TILE_W 156
#define TILE_H 108

static void tile_lit(cr_mini_t *m, int i, bool on)
{
    lv_obj_set_style_bg_color(m->tile[i],
                              lv_color_hex(on ? RUNE_COL[i] : (RUNE_COL[i] >> 2) & 0x3F3F3F), 0);
    lv_obj_set_style_line_opa(m->glyph[i], on ? LV_OPA_COVER : LV_OPA_50, 0);
}

static void tile_cb(lv_event_t *e)
{
    cr_mini_t *m = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    if (m->phase != PH_INPUT || m->done) {
        return;
    }
    int i = 0;
    while (i < N_RUNES && m->tile[i] != t) {
        i++;
    }
    if (i == N_RUNES) {
        return;
    }
    uint32_t now = now_ms();
    if (m->lit >= 0) {
        tile_lit(m, m->lit, false);
    }
    m->lit = i;
    m->lit_until = now + 220;
    tile_lit(m, i, true);
    if (m->seq[m->seq_i] != i) {
        beep(140, 220);
        pop(m, _("¡Uy! Era otra"), 0xFF8A7A, 1600);
        set_text(m->hint, "");
        m->phase = PH_END;
        m->t_phase = now;
        return;
    }
    beep(RUNE_HZ[i], 120);
    m->seq_i++;
    if (m->seq_i >= m->seq_n) {
        m->res.score++;
        m->phase = PH_GOOD;
        m->t_phase = now;
        pop(m, _("¡Bien!"), 0x4ADE80, 700);
        lv_image_set_src(m->me_o, &m->me_img[1].dsc);
    }
}

static void runes_round(cr_mini_t *m)
{
    char b[32];
    if (m->seq_n < SEQ_MAX) {
        m->seq[m->seq_n++] = (uint8_t)(rnd(m) % N_RUNES);
    }
    snprintf(b, sizeof b, _("Ronda %d"), m->seq_n - 2);
    set_text(m->l_round, b);
    set_text(m->hint, _("Mirá..."));
    m->seq_i = 0;
    m->phase = PH_SHOW;
    m->t_phase = now_ms();
    lv_image_set_src(m->me_o, &m->me_img[0].dsc);
}

static void runes_build(cr_mini_t *m)
{
    lv_obj_set_style_bg_color(m->page, lv_color_hex(0x0C0A14), 0);
    lv_obj_set_style_bg_grad_color(m->page, lv_color_hex(cr_elem_tint(m->me.elem, 1, 20)), 0);
    lv_obj_set_style_bg_grad_dir(m->page, LV_GRAD_DIR_VER, 0);
    m->me_o = beast_obj(m, m->me_img, &m->me, false, &m->me_w, &m->me_h, false, cr_stage(&m->me));
    lv_obj_set_pos(m->me_o, SCR_W / 2 - m->me_w / 2, 104 - m->me_h);
    m->l_round = label(m->page, aos_font_body, 0xFFFFFF, "");
    center_label(m->l_round, 110);
    m->hint = label(m->page, aos_font_small, 0xC8C0E0, "");
    center_label(m->hint, 136);
    for (int i = 0; i < N_RUNES; i++) {
        int x = i % 2 ? 190 : 22, y = i < 2 ? 168 : 168 + TILE_H + 10;
        lv_obj_t *t = box(m->page, x, y, TILE_W, TILE_H, 0, 22);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, tile_cb, LV_EVENT_PRESSED, m);
        m->tile[i] = t;
        lv_obj_t *g = lv_line_create(t);
        lv_line_set_points(g, GLYPH[i], (uint32_t)GLYPH_N[i]);
        lv_obj_set_style_line_width(g, 7, 0);
        lv_obj_set_style_line_rounded(g, true, 0);
        lv_obj_set_style_line_color(g, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_pos(g, (TILE_W - 60) / 2, (TILE_H - 60) / 2);
        lv_obj_set_size(g, 62, 62);
        lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE);
        m->glyph[i] = g;
        tile_lit(m, i, false);
    }
    m->lit = -1;
    m->seq_n = 2;
    m->phase = PH_INTRO;
    m->t_phase = now_ms();
    set_text(m->l_round, "");
    set_text(m->hint, _("Repetí las runas que enciende"));
}

static void runes_frame(cr_mini_t *m, uint32_t t)
{
    uint32_t dt = t - m->t_phase;
    if (m->lit >= 0 && m->phase != PH_SHOW && (int32_t)(t - m->lit_until) >= 0) {
        tile_lit(m, m->lit, false);
        m->lit = -1;
    }
    switch (m->phase) {
    case PH_INTRO:
        if (dt > 1500) {
            runes_round(m);
        }
        break;
    case PH_SHOW: {
        /* each rune: on, then a gap; faster as the rounds go */
        uint32_t on = 460 - (uint32_t)(m->seq_n > 10 ? 160 : m->seq_n * 16);
        uint32_t step = on + 170;
        if (dt < 500) {
            break;
        }
        uint32_t k = (dt - 500) / step;
        bool lit_now = (dt - 500) % step < on;
        if (k >= (uint32_t)m->seq_n) {
            if (m->lit >= 0) {
                tile_lit(m, m->lit, false);
                m->lit = -1;
            }
            m->phase = PH_INPUT;
            m->t_phase = t;
            set_text(m->hint, _("¡Tu turno!"));
            lv_image_set_src(m->me_o, &m->me_img[0].dsc);
            break;
        }
        int want = lit_now ? m->seq[k] : -1;
        if (want != m->lit) {
            if (m->lit >= 0) {
                tile_lit(m, m->lit, false);
            }
            if (want >= 0) {
                tile_lit(m, want, true);
                beep(RUNE_HZ[want], (int)on - 60);
            }
            m->lit = want;
            lv_image_set_src(m->me_o, &m->me_img[want >= 0 ? 1 : 0].dsc);
        }
        break;
    }
    case PH_GOOD:
        if (dt > 800) {
            if (m->seq_n >= SEQ_MAX) {
                m->phase = PH_END;
                m->t_phase = t;
            } else {
                runes_round(m);
            }
        }
        break;
    case PH_END:
        if (dt > 1700) {
            m->res.won = true;
            m->res.tenths = m->res.score * 10u;
            m->done = true;
        }
        break;
    default:
        break;
    }
}

/* ---- the frame and the touch ------------------------------------------------------- */

static void frame_cb(lv_timer_t *tm)
{
    cr_mini_t *m = lv_timer_get_user_data(tm);
    if (m->done) {
        return;
    }
    if (aos_hal_display_state() != AOS_DISPLAY_ACTIVE) {
        return;
    }
    uint32_t t = now_ms();
    switch (m->mode) {
    case CR_MINI_DUEL:   duel_frame(m, t);   break;
    case CR_MINI_FLIGHT: fly_frame(m, t);    break;
    default:             runes_frame(m, t);  break;
    }
    m->tap = false;
    if (!lv_obj_has_flag(m->pop, LV_OBJ_FLAG_HIDDEN) && (int32_t)(t - m->pop_until) >= 0) {
        lv_obj_add_flag(m->pop, LV_OBJ_FLAG_HIDDEN);
    }
}

static void press_cb(lv_event_t *e)
{
    cr_mini_t *m = lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (c == LV_EVENT_PRESSED) {
        m->tap = true;
        m->holding = true;
        if (in) {
            lv_indev_get_point(in, &m->press);
        }
    } else if (c == LV_EVENT_PRESSING) {
        if (in) {
            lv_indev_get_point(in, &m->press);
        }
    } else {
        m->holding = false;
    }
}

cr_mini_t *cr_mini_start(lv_obj_t *page, int mode, const cr_beast_t *b, int arena)
{
    cr_mini_t *m = calloc(1, sizeof *m);       /* > 1 KB: PSRAM */
    if (!m) {
        return NULL;
    }
    m->page = page;
    m->mode = mode;
    m->me = *b;
    m->arena = arena;
    m->rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u ^ 0x9E3779B9u;
    if (!m->rng) {
        m->rng = 1;
    }
    m->t0 = now_ms();
    m->res.won = false;

    lv_obj_clean(page);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_add_flag(page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(page, press_cb, LV_EVENT_PRESSED, m);
    lv_obj_add_event_cb(page, press_cb, LV_EVENT_PRESSING, m);
    lv_obj_add_event_cb(page, press_cb, LV_EVENT_RELEASED, m);
    lv_obj_add_event_cb(page, press_cb, LV_EVENT_PRESS_LOST, m);

    switch (mode) {
    case CR_MINI_DUEL:   duel_build(m);  break;
    case CR_MINI_FLIGHT: fly_build(m);   break;
    default:             runes_build(m); break;
    }
    m->pop = label(page, aos_font_title, 0xFFFFFF, "");
    center_label(m->pop, mode == CR_MINI_DUEL ? 146 : (mode == CR_MINI_FLIGHT ? 180 : 70));
    lv_obj_add_flag(m->pop, LV_OBJ_FLAG_HIDDEN);
    m->timer = lv_timer_create(frame_cb, FRAME_MS, m);
    return m;
}

bool cr_mini_done(cr_mini_t *m, cr_mini_result_t *out)
{
    if (!m || !m->done) {
        return false;
    }
    if (out) {
        *out = m->res;
    }
    return true;
}

void cr_mini_stop(cr_mini_t *m)
{
    if (!m) {
        return;
    }
    if (m->timer) {
        lv_timer_delete(m->timer);
    }
    /* the objects first: they point at the images */
    lv_obj_remove_event_cb_with_user_data(m->page, press_cb, m);
    lv_obj_clean(m->page);
    lv_obj_remove_flag(m->page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_grad_dir(m->page, LV_GRAD_DIR_NONE, 0);
    for (int k = 0; k < 2; k++) {
        cr_img_free(&m->me_img[k]);
        cr_img_free(&m->foe_img[k]);
    }
    cr_pic_free(&m->star_img);
    cr_pic_free(&m->big_img);
    cr_pic_free(&m->dark_img);
    free(m);
}
