/*
 * LUMBRE - LVGL over the canvas
 *
 * Words never go on the canvas (they have to translate): the HUD, the log,
 * the bag and every panel are LVGL objects on the root, styled like the
 * game (dark iron, brass edges). The screen, 368 x 448:
 *
 *      0 -  44   the top bar: life, ember, the floor; a tap on it pauses
 *     44 - 346   the map (the canvas's rows 22..172, drawn every frame)
 *    350 - 390   five buttons: two skills, the quick potion, the bag, and
 *                wait / pick up / go down (the touch ends at y 390)
 *    392 - 446   the last two lines of the log, to read, not to touch
 *
 * The bars are opaque and outside the map's band, so a frame of the map
 * invalidates the map and nothing else. The icons on the buttons and in the
 * bag are the pack's own pixel art, blown up whole (x2, x3) into RGB565A8.
 */
#include "lmb.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

#define INK   0xF2E8D8
#define GOLD  0xE6B85C
#define DIM   0xA89C8C
#define CARD  0x15111A
#define EDGE  0x7A5A32
#define RED   0xD8484C
#define EMBER 0xF0A040
#define IRON  0x0C090E

#define SCR_W    368
#define SCR_H    448
#define TOP_H    44
#define MAP_Y1   346             /* where the map ends on the screen */
#define BTN_Y    350
#define BTN_H    40
#define LOG_Y    393

/* ---- images out of the pack ----------------------------------------------------- */

static uint8_t *make_image(const lmb_set_t *s, int fi, int scale, lv_image_dsc_t *d)
{
    if (!s || fi >= s->n) return NULL;
    const lmb_frame_t *f = &s->f[fi];
    int w = s->fw * scale, h = s->fh * scale;
    uint8_t *buf = (uint8_t *)lmb_alloc((size_t)w * h * 3);
    if (!buf) return NULL;
    uint16_t *col = (uint16_t *)buf;
    uint8_t *al = buf + w * h * 2;
    const uint16_t *px = lmb_px(s, fi);
    const uint8_t *fl = lmb_fl(s, fi);
    for (int r = 0; r < f->h; r++)
        for (int c = 0; c < f->w; c++) {
            if (!fl[r * f->w + c]) continue;
            for (int yy = 0; yy < scale; yy++)
                for (int xx = 0; xx < scale; xx++) {
                    int X = (f->x + c) * scale + xx, Y = (f->y + r) * scale + yy;
                    if (X >= w || Y >= h) continue;
                    col[Y * w + X] = px[r * f->w + c];
                    al[Y * w + X] = 255;
                }
        }
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565A8;
    d->header.w = (uint32_t)w;
    d->header.h = (uint32_t)h;
    d->header.stride = (uint32_t)w * 2;
    d->data = buf;
    d->data_size = (uint32_t)(w * h * 3);
    return buf;
}

void lmb_ui_icons(lmb_app_t *a)
{
    const lmb_set_t *ic = lmb_set("icons"), *it = lmb_set("items");
    for (int i = 0; i < 16; i++)
        if (!a->icon_buf[i] && ic && i < ic->n) a->icon_buf[i] = make_image(ic, i, 2, &a->icon_dsc[i]);
    for (int i = 0; i < 25; i++)
        if (!a->item_buf[i] && it && i < it->n) a->item_buf[i] = make_image(it, i, 3, &a->item_dsc[i]);
}

void lmb_ui_icons_free(lmb_app_t *a)
{
    for (int i = 0; i < 16; i++) { lmb_free(a->icon_buf[i]); a->icon_buf[i] = NULL; }
    for (int i = 0; i < 25; i++) { lmb_free(a->item_buf[i]); a->item_buf[i] = NULL; }
}

/* ---- little builders ------------------------------------------------------------------ */

static void style_box(lv_obj_t *o, uint32_t bg, int opa, uint32_t edge, int radius)
{
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, (lv_opa_t)opa, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
    lv_obj_set_style_border_width(o, edge ? 2 : 0, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
}

static lv_obj_t *box(lv_obj_t *parent, uint32_t bg, int opa, uint32_t edge, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    style_box(o, bg, opa, edge, radius);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *t, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void style_btn(lv_obj_t *b, bool primary)
{
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? 0x3E2A12 : 0x231C26), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? 0x5E4220 : 0x3A3040), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, 255, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(primary ? GOLD : EDGE), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 2, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x141016), LV_STATE_DISABLED);
    lv_obj_set_style_border_color(b, lv_color_hex(0x3A3036), LV_STATE_DISABLED);
    /* the theme greys a disabled button out with a light filter: not here */
    lv_obj_set_style_color_filter_opa(b, 0, LV_STATE_DISABLED);
    lv_obj_set_style_text_opa(b, 110, LV_STATE_DISABLED);
    lv_obj_set_style_image_opa(b, 90, LV_STATE_DISABLED);
}

static lv_obj_t *button(lv_obj_t *parent, const char *t, lv_event_cb_t cb, intptr_t user, bool primary)
{
    lv_obj_t *b = lv_button_create(parent);
    style_btn(b, primary);
    lv_obj_set_width(b, lv_pct(100));
    lv_obj_set_height(b, 46);
    lv_obj_t *l = text(b, t, aos_font_body, primary ? 0xFFE6A6 : INK);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)user);
    return b;
}

static void click(void)
{
    lmb_snd_play(SND_CLICK, 150);
}

/* a label readable over any floor: a dark halo round the letters */
static void halo_text(lv_obj_t *l)
{
    lv_obj_set_style_text_outline_stroke_color(l, lv_color_hex(0x050306), 0);
    lv_obj_set_style_text_outline_stroke_width(l, 2, 0);
    lv_obj_set_style_text_outline_stroke_opa(l, 255, 0);
}

/* ---- the HUD ---------------------------------------------------------------------------- */

static lv_obj_t *bar(lv_obj_t *parent, uint32_t col, uint32_t bg)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, 255, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 3, LV_PART_MAIN);
    lv_obj_set_style_border_color(b, lv_color_hex(0x000000), LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(b, 1, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, 2, LV_PART_INDICATOR);
    lv_bar_set_range(b, 0, 100);
    return b;
}

static void on_hud_btn(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (!a || a->closing || !a->g || a->panel || a->g->state) return;
    if (a->now < a->anim_until && k != 3) return;
    lmb_path_stop(a);
    switch (k) {
    case 0:
    case 1:
        if (a->aiming == k + 1) {
            lmb_aim_cancel(a);
            break;
        }
        lmb_aim_cancel(a);
        if (!lmb_skill_ready(a, k, true)) break;
        if (lmb_skill_needs_target(a, k)) lmb_aim_start(a, k);
        else lmb_skill_use(a, k, 0, 0);
        break;
    case 2: {
        lmb_aim_cancel(a);
        int s = lmb_quick_potion(a);
        if (s >= 0) lmb_item_use(a, s);
        else lmb_msg(a, DIM, _("No tenés pociones para tomar."));
        break;
    }
    case 3:
        lmb_aim_cancel(a);
        lmb_panel_bag(a);
        break;
    case 4:
        lmb_aim_cancel(a);
        lmb_act_context(a);
        break;
    }
    a->hud_dirty = true;
}

static void on_top_bar(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    if (!a || a->closing || a->panel || !a->g) return;
    click();
    lmb_aim_cancel(a);
    lmb_path_stop(a);
    if (a->g->state) return;
    lmb_panel_pause(a);
}

static void log_show(lmb_app_t *a);

static void clear_layout(lmb_app_t *a)
{
    if (a->hud_top) lv_obj_delete(a->hud_top);
    if (a->hud_bot) lv_obj_delete(a->hud_bot);
    if (a->title_box) lv_obj_delete(a->title_box);
    if (a->banner) lv_obj_delete(a->banner);
    a->hud_top = a->hud_bot = a->title_box = a->banner = NULL;
    a->hp_bar = a->hp_lbl = a->em_bar = a->em_lbl = a->depth_lbl = NULL;
    memset(a->btn, 0, sizeof a->btn);
    memset(a->btn_img, 0, sizeof a->btn_img);
    memset(a->log_lbl, 0, sizeof a->log_lbl);
}

void lmb_ui_build(lmb_app_t *a)
{
    lv_obj_t *root = a->root;
    lmb_panel_close(a);
    clear_layout(a);
    lmb_ui_icons(a);
    if (a->screen != SCR_GAME) {
        /* the camp: the whole canvas is the scene */
        a->band_y0 = 0;
        a->band_h = LMB_CH;
        a->px = a->fb;
        a->cw = LMB_CW;
        a->ch = LMB_CH;
        lmb_title_ui(a);
        return;
    }
    /* a run: the canvas draws the band of the map only */
    a->band_y0 = TOP_H / LMB_ZOOM;
    a->band_h = (MAP_Y1 - TOP_H) / LMB_ZOOM;
    a->px = a->fb + a->band_y0 * LMB_CW;
    a->cw = LMB_CW;
    a->ch = a->band_h;
    a->viewx = 0;
    a->viewy = 0;
    a->vieww = a->cw;
    a->viewh = a->ch;

    /* the top bar: a tap anywhere on it is the pause */
    a->hud_top = box(root, IRON, 255, 0, 0);
    lv_obj_set_size(a->hud_top, SCR_W, TOP_H);
    lv_obj_set_pos(a->hud_top, 0, 0);
    lv_obj_set_style_border_side(a->hud_top, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(a->hud_top, lv_color_hex(EDGE), 0);
    lv_obj_set_style_border_width(a->hud_top, 1, 0);
    lv_obj_add_flag(a->hud_top, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->hud_top, on_top_bar, LV_EVENT_CLICKED, NULL);
    a->hp_bar = bar(a->hud_top, RED, 0x30141A);
    lv_obj_set_size(a->hp_bar, 116, 9);
    lv_obj_set_pos(a->hp_bar, 36, 8);
    a->hp_lbl = text(a->hud_top, "", aos_font_small, INK);
    lv_obj_set_pos(a->hp_lbl, 36, 19);
    a->em_bar = bar(a->hud_top, EMBER, 0x2A1C14);
    lv_obj_set_size(a->em_bar, 80, 9);
    lv_obj_set_pos(a->em_bar, 160, 8);
    a->em_lbl = text(a->hud_top, "", aos_font_small, 0xFFC880);
    lv_obj_set_pos(a->em_lbl, 160, 19);
    a->depth_lbl = text(a->hud_top, "", aos_font_small, 0xE0D0B8);
    lv_obj_set_width(a->depth_lbl, 80);
    lv_obj_set_style_text_align(a->depth_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(a->depth_lbl, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_line_space(a->depth_lbl, -3, 0);
    lv_obj_set_pos(a->depth_lbl, 246, 3);
    lv_obj_t *pz = text(a->hud_top, LV_SYMBOL_PAUSE, aos_font_small, GOLD);
    lv_obj_set_pos(pz, 334, 13);

    /* the buttons and the log */
    a->hud_bot = box(root, IRON, 255, 0, 0);
    lv_obj_set_size(a->hud_bot, SCR_W, SCR_H - MAP_Y1);
    lv_obj_set_pos(a->hud_bot, 0, MAP_Y1);
    lv_obj_set_style_border_side(a->hud_bot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(a->hud_bot, lv_color_hex(EDGE), 0);
    lv_obj_set_style_border_width(a->hud_bot, 1, 0);
    const int bw = 62, gap = 7, x0 = (SCR_W - 5 * bw - 4 * gap) / 2;
    for (int k = 0; k < 5; k++) {
        lv_obj_t *b = lv_button_create(a->hud_bot);
        style_btn(b, false);
        lv_obj_set_size(b, bw, BTN_H);
        lv_obj_set_pos(b, x0 + k * (bw + gap), BTN_Y - MAP_Y1);
        lv_obj_set_style_pad_all(b, 0, 0);
        a->btn_img[k] = lv_image_create(b);
        lv_obj_center(a->btn_img[k]);
        lv_obj_remove_flag(a->btn_img[k], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_hud_btn, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        a->btn[k] = b;
    }
    for (int i = 0; i < LMB_LOG; i++) {
        a->log_lbl[i] = text(a->hud_bot, a->log[i], aos_font_small, a->log_col[i] ? a->log_col[i] : INK);
        lv_obj_set_size(a->log_lbl[i], SCR_W - 56, lv_font_get_line_height(aos_font_small));
        lv_label_set_long_mode(a->log_lbl[i], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(a->log_lbl[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(a->log_lbl[i], 28, LOG_Y - MAP_Y1 + i * 20);
        lv_obj_set_style_text_opa(a->log_lbl[i], 0, 0);
    }
    log_show(a);
    a->hud_dirty = true;
    lmb_ui_update(a);
}

void lmb_ui_update(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    if (!g || a->screen != SCR_GAME || !a->hp_bar) return;
    a->hud_dirty = false;
    char buf[96];
    int mx = lmb_hero_hpmax(g), em = lmb_hero_embermax(g);
    lv_bar_set_value(a->hp_bar, mx ? lmb_maxi(0, g->e[0].hp) * 100 / mx : 0, LV_ANIM_OFF);
    snprintf(buf, sizeof buf, "%d/%d%s", lmb_maxi(0, g->e[0].hp), mx, g->e[0].poison ? "  " LV_SYMBOL_WARNING : "");
    lv_label_set_text(a->hp_lbl, buf);
    lv_obj_set_style_text_color(a->hp_lbl, lv_color_hex(g->e[0].poison ? 0x90E070 : INK), 0);
    lv_bar_set_value(a->em_bar, em ? g->ember * 100 / em : 0, LV_ANIM_OFF);
    snprintf(buf, sizeof buf, "%d/%d", g->ember, em);
    lv_label_set_text(a->em_lbl, buf);
    snprintf(buf, sizeof buf, _("Piso %d\nNivel %d"), g->depth, g->level);
    lv_label_set_text(a->depth_lbl, buf);
    const lmb_classdef_t *cd = &lmb_classes[g->cls];
    for (int k = 0; k < 5; k++) {
        if (!a->btn[k]) continue;
        const lv_image_dsc_t *src = NULL;
        bool on = true;
        switch (k) {
        case 0:
        case 1:
            if (a->icon_buf[cd->icon[k]]) src = &a->icon_dsc[cd->icon[k]];
            on = g->ember >= cd->cost[k];
            break;
        case 2: {
            int s = lmb_quick_potion(a);
            on = s >= 0;
            int ic = s >= 0 ? lmb_item_icon(g, &g->inv[s]) : ICO_POTION;
            if (a->item_buf[ic]) src = &a->item_dsc[ic];
            break;
        }
        case 3:
            if (a->icon_buf[8]) src = &a->icon_dsc[8];
            break;
        case 4: {
            int x = g->e[0].x, y = g->e[0].y, ic = 9;
            if (g->map[y][x].t == C_STAIRS) ic = 10;
            else if (lmb_fitem_at(g, x, y) >= 0) ic = 11;
            if (a->icon_buf[ic]) src = &a->icon_dsc[ic];
            break;
        }
        }
        if (src && lv_image_get_src(a->btn_img[k]) != src) lv_image_set_src(a->btn_img[k], src);
        if (on) lv_obj_remove_state(a->btn[k], LV_STATE_DISABLED);
        else lv_obj_add_state(a->btn[k], LV_STATE_DISABLED);
        bool aimed = a->aiming == k + 1;
        lv_obj_set_style_border_color(a->btn[k], lv_color_hex(aimed ? 0xFFD070 : EDGE), 0);
        lv_obj_set_style_border_width(a->btn[k], aimed ? 3 : 2, 0);
    }
}

/* The newest line at the bottom, the one before above it, dimmer. A newest
 * line too long for one takes both. */
static void log_show(lmb_app_t *a)
{
    if (!a->log_lbl[0] || !a->log_lbl[1]) return;
    const int lh = lv_font_get_line_height(aos_font_small);
    lv_point_t sz;
    lv_text_get_size(&sz, a->log[1], aos_font_small, 0, 0, SCR_W - 56, LV_TEXT_FLAG_NONE);
    bool two = sz.y > lh + 2;
    lv_label_set_text(a->log_lbl[0], two ? "" : a->log[0]);
    lv_label_set_text(a->log_lbl[1], a->log[1]);
    lv_obj_set_height(a->log_lbl[1], two ? 2 * lh : lh);
    lv_obj_set_y(a->log_lbl[1], LOG_Y - MAP_Y1 + (two ? 0 : 20));
    for (int i = 0; i < LMB_LOG; i++)
        lv_obj_set_style_text_color(a->log_lbl[i], lv_color_hex(a->log_col[i] ? a->log_col[i] : INK), 0);
}

void lmb_log_push(lmb_app_t *a, uint32_t rgb, const char *txt)
{
    for (int i = 0; i < LMB_LOG - 1; i++) {
        memcpy(a->log[i], a->log[i + 1], sizeof a->log[i]);
        a->log_t[i] = a->log_t[i + 1];
        a->log_col[i] = a->log_col[i + 1];
    }
    snprintf(a->log[LMB_LOG - 1], sizeof a->log[0], "%s", txt);
    a->log_t[LMB_LOG - 1] = a->now;
    a->log_col[LMB_LOG - 1] = rgb;
    log_show(a);
}

void lmb_banner(lmb_app_t *a, const char *big, const char *small)
{
    if (a->banner) lv_obj_delete(a->banner);
    a->banner = box(a->root, 0x0A070C, 225, GOLD, 12);
    int bw = 300;
    lv_obj_set_size(a->banner, bw, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(a->banner, 10, 0);
    lv_obj_set_style_pad_row(a->banner, 2, 0);
    lv_obj_set_flex_flow(a->banner, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(a->banner, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *t = text(a->banner, big, aos_font_body, 0xFFD890);
    lv_obj_set_width(t, bw - 24);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    if (small && *small) {
        lv_obj_t *s = text(a->banner, small, aos_font_small, DIM);
        lv_obj_set_width(s, bw - 24);
        lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    }
    lv_obj_align(a->banner, LV_ALIGN_TOP_MID, 0, TOP_H + 12);
    a->banner_t0 = a->now;
}

void lmb_ui_frame(lmb_app_t *a)
{
    if (a->hud_dirty) lmb_ui_update(a);
    for (int i = 0; i < LMB_LOG; i++) {
        if (!a->log_lbl[i]) continue;
        uint32_t age = a->now - a->log_t[i];
        int opa = !a->log[i][0] ? 0 : age < 6000 ? 255 : age < 7500 ? (int)(255 - (age - 6000) * 255 / 1500) : 0;
        if (i < LMB_LOG - 1) opa = opa * 3 / 5;
        opa &= ~15;               /* in steps: a fade is a few redraws, not one per frame */
        if (lv_obj_get_style_text_opa(a->log_lbl[i], 0) != (lv_opa_t)opa)
            lv_obj_set_style_text_opa(a->log_lbl[i], (lv_opa_t)opa, 0);
    }
    if (a->banner) {
        uint32_t age = a->now - a->banner_t0;
        if (age > 2600) {
            lv_obj_delete(a->banner);
            a->banner = NULL;
        } else if (age > 2100) {
            lv_obj_set_style_opa(a->banner, (lv_opa_t)((255 - (age - 2100) * 255 / 500) & ~31), 0);
        }
    }
}

/* ---- panels ---------------------------------------------------------------------------------- */

static void on_veil(lv_event_t *e)
{
    (void)e;   /* swallows the taps round the card */
}

static lv_obj_t *panel_open(lmb_app_t *a, int kind)
{
    lmb_panel_close(a);
    lv_obj_t *veil = box(a->root, 0x000000, 170, 0, 0);
    lv_obj_set_size(veil, SCR_W, SCR_H);
    lv_obj_set_pos(veil, 0, 0);
    lv_obj_add_flag(veil, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(veil, on_veil, LV_EVENT_CLICKED, NULL);
    a->panel = veil;
    a->panel_kind = (uint8_t)kind;
    lv_obj_t *c = box(veil, CARD, 250, EDGE, 16);
    /* as tall as what it holds, never past the touch's end (then it scrolls) */
    lv_obj_set_size(c, 316, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(c, 372, 0);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 18);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_set_style_pad_row(c, 8, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_AUTO);
    return c;
}

void lmb_panel_close(lmb_app_t *a)
{
    if (a->panel) lv_obj_delete(a->panel);
    a->panel = NULL;
    a->panel_kind = PANEL_NONE;
}

static lv_obj_t *wrap_text(lv_obj_t *c, const char *t, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = text(c, t, f, col);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static lv_obj_t *row2(lv_obj_t *c)
{
    lv_obj_t *r = box(c, 0, 0, 0, 0);
    lv_obj_set_style_bg_opa(r, 0, 0);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 8, 0);
    return r;
}

static lv_obj_t *grow(lv_obj_t *b)
{
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_width(b, 10);
    return b;
}

/* -- the bag -- */

static void bag_refresh(lmb_app_t *a);

static void on_bag_slot(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    a->panel_sel = (int8_t)(intptr_t)lv_event_get_user_data(e);
    click();
    bag_refresh(a);
}

static void on_bag_use(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    int s = a->panel_sel;
    lmb_panel_close(a);
    lmb_item_use(a, s);
    a->hud_dirty = true;
}

static void on_bag_drop(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    lmb_item_drop(a, a->panel_sel);
    if (!a->g->inv[a->panel_sel].kind) a->panel_sel = -1;
    a->hud_dirty = true;
    bag_refresh(a);
}

static void on_close(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    click();
    lmb_panel_close(a);
}

static void bag_refresh(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    lv_obj_t *c = panel_open(a, PANEL_BAG);
    char buf[160];
    int lo, hi;
    lmb_hero_dmg(g, &lo, &hi);
    snprintf(buf, sizeof buf, _("Daño %d-%d · Defensa %d · Luz %d"), lo, hi, lmb_hero_armor(g), lmb_hero_light(g));
    /* the numbers, and the way out up here: the card scrolls */
    lv_obj_t *head = row2(c);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *st = text(head, buf, aos_font_small, DIM);
    lv_label_set_long_mode(st, LV_LABEL_LONG_MODE_WRAP);
    grow(st);
    lv_obj_t *x = lv_button_create(head);
    style_btn(x, false);
    lv_obj_set_size(x, 44, 40);
    lv_obj_center(text(x, LV_SYMBOL_CLOSE, aos_font_body, GOLD));
    lv_obj_add_event_cb(x, on_close, LV_EVENT_CLICKED, NULL);
    lv_obj_t *grid = box(c, 0, 0, 0, 0);
    lv_obj_set_style_bg_opa(grid, 0, 0);
    const int cols = 4, cell = 62, gap = 8;
    lv_obj_set_size(grid, cols * cell + (cols - 1) * gap, 3 * cell + 2 * gap);
    for (int s = 0; s < LMB_INV; s++) {
        lv_obj_t *b = lv_button_create(grid);
        style_btn(b, false);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_size(b, cell, cell);
        lv_obj_set_pos(b, (s % cols) * (cell + gap), (s / cols) * (cell + gap));
        bool equipped = s == g->eq_w || s == g->eq_a || s == g->eq_r;
        if (equipped) {
            lv_obj_set_style_bg_color(b, lv_color_hex(0x2E2414), 0);
            lv_obj_set_style_border_color(b, lv_color_hex(GOLD), 0);
        }
        if (s == a->panel_sel) {
            lv_obj_set_style_border_color(b, lv_color_hex(0xFFF0B0), 0);
            lv_obj_set_style_border_width(b, 3, 0);
        }
        if (g->inv[s].kind) {
            int ic = lmb_item_icon(g, &g->inv[s]);
            if (a->item_buf[ic]) {
                lv_obj_t *im = lv_image_create(b);
                lv_image_set_src(im, &a->item_dsc[ic]);
                lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_center(im);
            }
            if (g->inv[s].qty > 1) {
                char q[8];
                snprintf(q, sizeof q, "%d", g->inv[s].qty);
                lv_obj_t *ql = text(b, q, aos_font_small, INK);
                halo_text(ql);
                lv_obj_align(ql, LV_ALIGN_BOTTOM_RIGHT, -3, 0);
            }
            if (equipped) {
                lv_obj_t *el = text(b, LV_SYMBOL_OK, aos_font_small, GOLD);
                lv_obj_align(el, LV_ALIGN_TOP_LEFT, 3, 1);
            }
        }
        lv_obj_add_event_cb(b, on_bag_slot, LV_EVENT_CLICKED, (void *)(intptr_t)s);
    }
    if (a->panel_sel >= 0 && g->inv[a->panel_sel].kind) {
        lmb_item_t *it = &g->inv[a->panel_sel];
        char nm[64], ds[160];
        wrap_text(c, lmb_item_name(g, it, nm, sizeof nm), aos_font_body, INK);
        wrap_text(c, lmb_item_desc(g, it, ds, sizeof ds), aos_font_small, DIM);
        bool equip = it->kind == IK_WEAPON || it->kind == IK_ARMOR || it->kind == IK_RING;
        bool on = a->panel_sel == g->eq_w || a->panel_sel == g->eq_a || a->panel_sel == g->eq_r;
        const char *verb = !equip ? (it->kind == IK_POTION ? _("Tomar") : it->kind == IK_SCROLL ? _("Leer") : _("Usar"))
                                  : on ? _("Sacar") : _("Ponerse");
        lv_obj_t *r = row2(c);
        grow(button(r, verb, on_bag_use, 0, true));
        grow(button(r, _("Soltar"), on_bag_drop, 0, false));
    } else {
        wrap_text(c, _("Tocá algo para verlo."), aos_font_small, DIM);
    }
}

void lmb_panel_bag(lmb_app_t *a)
{
    a->panel_sel = -1;
    for (int s = 0; s < LMB_INV; s++)
        if (a->g->inv[s].kind) { a->panel_sel = (int8_t)s; break; }
    click();
    bag_refresh(a);
}

/* -- the pause -- */

static void on_pause_act(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    click();
    switch (k) {
    case 0: lmb_panel_close(a); break;
    case 1: lmb_panel_help(a); break;
    case 2:
        a->sound = !a->sound;
        lmb_snd_enable(a->sound);
        lmb_prefs_save(a);
        lmb_panel_pause(a);
        break;
    case 3: {
        /* giving up is dying: the embers are kept */
        lmb_panel_close(a);
        a->g->state = 1;
        a->g->killer = 254;
        a->death_t0 = a->now;
        a->vis[0].dying = 1;
        a->vis[0].dead_t0 = a->now;
        break;
    }
    case 4:
        lmb_panel_close(a);
        lmb_save_run(a);
        lmb_to_title(a);
        break;
    }
}

void lmb_panel_pause(lmb_app_t *a)
{
    lv_obj_t *c = panel_open(a, PANEL_PAUSE);
    wrap_text(c, _("Pausa"), aos_font_title, GOLD);
    char buf[120];
    snprintf(buf, sizeof buf, _("%s · piso %d"), _(lmb_theme_names[a->g->theme]), a->g->depth);
    wrap_text(c, buf, aos_font_small, DIM);
    button(c, _("Seguir"), on_pause_act, 0, true);
    button(c, _("Cómo se juega"), on_pause_act, 1, false);
    button(c, a->sound ? _("Sonido: sí") : _("Sonido: no"), on_pause_act, 2, false);
    button(c, _("Guardar y salir"), on_pause_act, 4, false);
    button(c, _("Rendirse"), on_pause_act, 3, false);
}

/* -- a long press: what is there -- */

void lmb_panel_info(lmb_app_t *a, int x, int y)
{
    lmb_game_t *g = a->g;
    if (x < 0 || y < 0 || x >= g->w || y >= g->h || !(g->map[y][x].fl & F_SEEN)) return;
    lv_obj_t *c = panel_open(a, PANEL_INFO);
    int m = lmb_ent_at(g, x, y);
    bool vis = g->map[y][x].fl & F_VIS;
    char buf[200];
    bool any = false;
    if (m == 0) {
        const lmb_classdef_t *cd = &lmb_classes[g->cls];
        snprintf(buf, sizeof buf, "%s, %s", _(cd->name), _(cd->title));
        wrap_text(c, buf, aos_font_body, GOLD);
        wrap_text(c, _(cd->desc), aos_font_small, INK);
        for (int k = 0; k < 2; k++) {
            snprintf(buf, sizeof buf, "%s (%d): %s", _(cd->skill[k]), cd->cost[k], _(cd->skill_desc[k]));
            wrap_text(c, buf, aos_font_small, DIM);
        }
        snprintf(buf, sizeof buf, _("Experiencia %d de %d"), g->xp, lmb_xp_next(g->level));
        wrap_text(c, buf, aos_font_small, DIM);
        any = true;
    } else if (m > 0 && vis && !g->e[m].submerged) {
        lmb_ent_t *e = &g->e[m];
        const lmb_mondef_t *d = &lmb_mons[e->type];
        wrap_text(c, _(d->name), aos_font_body, GOLD);
        wrap_text(c, _(d->desc), aos_font_small, INK);
        snprintf(buf, sizeof buf, _("Vida %d de %d · Daño %d-%d · Coraza %d"), e->hp, e->hpmax, d->dmin, d->dmax, d->armor);
        wrap_text(c, buf, aos_font_small, DIM);
        if (e->sleep) wrap_text(c, _("Duerme."), aos_font_small, 0xA0B0FF);
        if (e->frozen) wrap_text(c, _("Congelado."), aos_font_small, 0x90D8FF);
        if (e->stun) wrap_text(c, _("Aturdido."), aos_font_small, 0xFFF080);
        if (e->burn) wrap_text(c, _("Se quema."), aos_font_small, 0xFF9040);
        any = true;
    }
    int k = lmb_fitem_at(g, x, y);
    if (k >= 0) {
        char nm[64], ds[160];
        wrap_text(c, lmb_item_name(g, &g->fi[k].it, nm, sizeof nm), aos_font_body, INK);
        wrap_text(c, lmb_item_desc(g, &g->fi[k].it, ds, sizeof ds), aos_font_small, DIM);
        any = true;
    }
    if (!any) {
        const char *what = _("Piso");
        uint8_t t = g->map[y][x].t;
        if (t == C_WALL) what = _("Pared");
        else if (t == C_DOOR || t == C_DOOROPEN) what = _("Puerta");
        else if (t == C_STAIRS) what = _("Escalera hacia abajo");
        else if (t == C_WATER) what = _("Agua baja");
        else if (t == C_DEEP) what = _("Agua honda: no se puede cruzar");
        else if (t == C_LAVA) what = _("Lava: no se puede cruzar");
        else if (t == C_ALTAR) what = _("El altar de la Ascua");
        uint8_t p = g->map[y][x].prop;
        if (p == P_CHEST) what = _("Un cofre: chocalo para abrirlo");
        else if (p == P_TORCH) what = _("Una antorcha");
        else if (p == P_LANTERN) what = _("Tu farol");
        wrap_text(c, what, aos_font_body, INK);
    }
    button(c, _("Cerrar"), on_close, 0, false);
}

/* -- the end of a run -- */

static void on_end_act(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    click();
    lmb_panel_close(a);
    if (k == 0 && !a->g->daily) lmb_new_run(a, a->g->cls, false);
    else lmb_to_title(a);
}

void lmb_panel_end(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    lv_obj_t *c = panel_open(a, PANEL_END);
    bool won = g->state == 2;
    const lmb_classdef_t *cd = &lmb_classes[g->cls];
    char buf[200];
    wrap_text(c, won ? _("La Ascua arde otra vez") : _("Se apagó tu luz"), aos_font_title, won ? 0xFFD070 : 0xE07060);
    snprintf(buf, sizeof buf, "%s, %s", _(cd->name), _(cd->title));
    wrap_text(c, buf, aos_font_body, INK);
    if (!won) {
        if (g->killer == 254) snprintf(buf, sizeof buf, "%s", _("Te rendiste."));
        else if (g->killer < M_N) snprintf(buf, sizeof buf, _("Te mató: %s, en el piso %d."), _(lmb_mons[g->killer].name), g->depth);
        else snprintf(buf, sizeof buf, _("Caíste en el piso %d."), g->depth);
        wrap_text(c, buf, aos_font_small, DIM);
    }
    snprintf(buf, sizeof buf, _("Nivel %d · %d monedas · %d enemigos"), g->level, g->gold, g->kills);
    wrap_text(c, buf, aos_font_small, DIM);
    snprintf(buf, sizeof buf, _("Puntaje: %d"), lmb_score(g));
    wrap_text(c, buf, aos_font_body, GOLD);
    snprintf(buf, sizeof buf, _("Te llevás %d ascuas al campamento."), g->shards + g->depth / 2);
    wrap_text(c, buf, aos_font_small, 0xFFB060);
    if (g->daily) {
        snprintf(buf, sizeof buf, _("Partida del día: tu mejor puntaje hoy es %u."), (unsigned)a->daily_best);
        wrap_text(c, buf, aos_font_small, 0xC8C0FF);
    }
    button(c, g->daily ? _("Volver") : _("Otra vez"), on_end_act, 0, true);
    if (!g->daily) button(c, _("Al campamento"), on_end_act, 1, false);
}

/* -- the camp: what the embers buy -- */

static const uint16_t UNLOCK_COST[CL_N] = { 0, 8, 0, 14 };
static const uint16_t PERK_COST[3][3] = { { 5, 10, 18 }, { 6, 12, 20 }, { 6, 12, 20 } };

static void camp_refresh(lmb_app_t *a);

static void on_camp_buy(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 10) {
        int c = k;
        if (!(a->unlocked & (1 << c)) && a->shards >= UNLOCK_COST[c]) {
            a->shards = (uint16_t)(a->shards - UNLOCK_COST[c]);
            a->unlocked |= (uint8_t)(1 << c);
            lmb_snd_play(SND_LEVEL, 200);
        }
    } else {
        int p = k - 10;
        uint8_t *lv = p == 0 ? &a->perk_hp : p == 1 ? &a->perk_em : &a->perk_bag;
        if (*lv < 3 && a->shards >= PERK_COST[p][*lv]) {
            a->shards = (uint16_t)(a->shards - PERK_COST[p][*lv]);
            (*lv)++;
            lmb_snd_play(SND_LEVEL, 200);
        }
    }
    lmb_meta_save(a);
    camp_refresh(a);
}

static void on_back_title(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    click();
    lmb_panel_close(a);
    lmb_title_ui(a);
}

static lv_obj_t *small_button(lv_obj_t *c, const char *t, lv_event_cb_t cb, intptr_t user, bool primary)
{
    lv_obj_t *b = button(c, t, cb, user, primary);
    lv_obj_set_height(b, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(b, 46, 0);
    lv_obj_set_style_pad_ver(b, 6, 0);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    lv_obj_set_style_text_font(l, aos_font_small, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return b;
}

static void camp_refresh(lmb_app_t *a)
{
    lv_obj_t *c = panel_open(a, PANEL_CAMP);
    char buf[160];
    wrap_text(c, _("El campamento"), aos_font_title, GOLD);
    snprintf(buf, sizeof buf, _("Tenés %d ascuas. Las juntás en el pozo y no se pierden al morir."), a->shards);
    wrap_text(c, buf, aos_font_small, 0xFFB060);
    for (int cl = 0; cl < CL_N; cl++) {
        if (!UNLOCK_COST[cl]) continue;
        const lmb_classdef_t *cd = &lmb_classes[cl];
        if (a->unlocked & (1 << cl)) snprintf(buf, sizeof buf, _("%s, %s: ya viene con vos"), _(cd->name), _(cd->title));
        else snprintf(buf, sizeof buf, _("Sumar a %s, %s (%d)"), _(cd->name), _(cd->title), UNLOCK_COST[cl]);
        lv_obj_t *b = small_button(c, buf, on_camp_buy, cl, !(a->unlocked & (1 << cl)));
        if ((a->unlocked & (1 << cl)) || a->shards < UNLOCK_COST[cl]) lv_obj_add_state(b, LV_STATE_DISABLED);
    }
    static const char *const PERK[3] = { N_("Raíces: más vida al empezar"), N_("Brasero: más brasa al empezar"),
                                         N_("Alforja: algo más en la bolsa") };
    uint8_t lv[3] = { a->perk_hp, a->perk_em, a->perk_bag };
    for (int p = 0; p < 3; p++) {
        if (lv[p] >= 3) snprintf(buf, sizeof buf, "%s (3/3)", _(PERK[p]));
        else snprintf(buf, sizeof buf, "%s (%d/3) · %d", _(PERK[p]), lv[p], PERK_COST[p][lv[p]]);
        lv_obj_t *b = small_button(c, buf, on_camp_buy, 10 + p, false);
        if (lv[p] >= 3 || a->shards < PERK_COST[p][lv[p]]) lv_obj_add_state(b, LV_STATE_DISABLED);
    }
    snprintf(buf, sizeof buf, _("Partidas: %u · Piso más hondo: %d · Victorias: %d"), (unsigned)a->runs, a->best_depth, a->wins);
    wrap_text(c, buf, aos_font_small, DIM);
    button(c, _("Volver"), on_back_title, 0, true);
}

void lmb_panel_camp(lmb_app_t *a)
{
    camp_refresh(a);
}

/* -- how to play -- */

static void on_help_close(lv_event_t *e)
{
    (void)e;
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    click();
    lmb_panel_close(a);
    if (a->screen == SCR_GAME && a->g && !a->g->state) lmb_panel_pause(a);
    else lmb_title_ui(a);
}

void lmb_panel_help(lmb_app_t *a)
{
    lv_obj_t *c = panel_open(a, PANEL_HELP);
    wrap_text(c, _("Cómo se juega"), aos_font_title, GOLD);
    static const char *const H[] = {
        N_("Bajá doce pisos del pozo hasta la Ascua y volvé a encenderla. Cada tres pisos cambia el lugar y espera un guardián."),
        N_("Para moverte, tocá una casilla al lado de tu héroe o deslizá el dedo hacia donde querés ir. Si hay un enemigo ahí, le pegás."),
        N_("Tocá una casilla más lejos para caminar hasta ahí. Tocá a tu héroe para esperar, agarrar lo que hay o bajar la escalera."),
        N_("Mantené apretado sobre algo para ver qué es."),
        N_("Abajo están tus dos habilidades (gastan brasa, que vuelve sola), la poción rápida, la bolsa y esperar. La barra de arriba pausa."),
        N_("Ves lo que alumbra tu luz y lo que alumbran las antorchas. Las pociones y los pergaminos no dicen qué son hasta que los usás."),
        N_("Si morís, se pierde todo menos las ascuas: en el campamento compran héroes nuevos y mejoras. La partida del día es el mismo pozo para todos."),
    };
    for (unsigned i = 0; i < sizeof H / sizeof H[0]; i++) {
        lv_obj_t *l = wrap_text(c, _(H[i]), aos_font_small, INK);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    }
    button(c, _("Entendido"), on_help_close, 0, true);
}

/* ---- the title -------------------------------------------------------------------------------------- */

static void title_menu(lmb_app_t *a);

static void on_title(lv_event_t *e)
{
    lmb_app_t *a = lmb_A;
    if (!a || a->closing) return;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    click();
    switch (k) {
    case 0:
        if (a->unlocked & (1 << a->title_sel)) lmb_new_run(a, a->title_sel, false);
        break;
    case 1: lmb_new_run(a, -1, true); break;
    case 2:
        if (a->title_box) lv_obj_add_flag(a->title_box, LV_OBJ_FLAG_HIDDEN);
        lmb_panel_camp(a);
        break;
    case 3:
        if (a->title_box) lv_obj_add_flag(a->title_box, LV_OBJ_FLAG_HIDDEN);
        lmb_panel_help(a);
        break;
    case 4:
        if (lmb_load_run(a)) {
            a->screen = SCR_GAME;
            a->ended = false;
            lmb_show_floor(a);
        } else {
            lmb_title_ui(a);
        }
        break;
    case 5:
    case 6:
        a->title_sel = (a->title_sel + (k == 5 ? CL_N - 1 : 1)) % CL_N;
        lmb_title_ui(a);
        break;
    case 7:
        title_menu(a);
        break;
    }
}

/* the camp's other doors: a new run over the saved one, the daily run,
 * the upgrades, the help */
static void title_menu(lmb_app_t *a)
{
    if (a->title_box) lv_obj_add_flag(a->title_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *c = panel_open(a, PANEL_CONFIRM);
    wrap_text(c, "Lumbre", aos_font_title, GOLD);
    char buf[96];
    if (a->have_run) {
        const lmb_classdef_t *cd = &lmb_classes[a->title_sel];
        snprintf(buf, sizeof buf, _("Bajar de nuevo con %s"), _(cd->name));
        lv_obj_t *b = small_button(c, buf, on_title, 0, false);
        if (!(a->unlocked & (1 << a->title_sel))) lv_obj_add_state(b, LV_STATE_DISABLED);
        wrap_text(c, _("La partida guardada se pierde."), aos_font_small, DIM);
    }
    uint32_t today = lmb_today();
    if (today) {
        if (a->daily_date == today) snprintf(buf, sizeof buf, _("Partida del día (hoy: %u)"), (unsigned)a->daily_best);
        else snprintf(buf, sizeof buf, "%s", _("Partida del día"));
        small_button(c, buf, on_title, 1, false);
    }
    button(c, _("Campamento"), on_title, 2, false);
    button(c, _("Cómo se juega"), on_title, 3, false);
    button(c, _("Volver"), on_back_title, 0, true);
}

static lv_obj_t *arrow(lv_obj_t *parent, const char *sym, intptr_t k)
{
    lv_obj_t *b = lv_button_create(parent);
    style_btn(b, false);
    lv_obj_set_size(b, 48, 44);
    lv_obj_t *l = text(b, sym, aos_font_body, GOLD);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, on_title, LV_EVENT_CLICKED, (void *)k);
    return b;
}

void lmb_title_ui(lmb_app_t *a)
{
    lmb_panel_close(a);
    if (a->title_box) lv_obj_delete(a->title_box);
    /* a clear layer over the lower part of the scene, for the controls */
    lv_obj_t *c = box(a->root, 0, 0, 0, 0);
    lv_obj_set_style_bg_opa(c, 0, 0);
    a->title_box = c;
    lv_obj_set_size(c, SCR_W, SCR_H - 282);
    lv_obj_set_pos(c, 0, 282);
    const lmb_classdef_t *cd = &lmb_classes[a->title_sel];
    bool locked = !(a->unlocked & (1 << a->title_sel));
    char buf[160];
    /* the hero, between two arrows */
    lv_obj_t *l = arrow(c, LV_SYMBOL_LEFT, 5);
    lv_obj_set_pos(l, 22, 6);
    lv_obj_t *r = arrow(c, LV_SYMBOL_RIGHT, 6);
    lv_obj_set_pos(r, SCR_W - 22 - 48, 6);
    snprintf(buf, sizeof buf, "%s\n%s", _(cd->name), _(cd->title));
    lv_obj_t *nm = text(c, buf, aos_font_small, locked ? DIM : 0xFFE0A0);
    halo_text(nm);
    lv_obj_set_width(nm, SCR_W - 2 * 76);
    lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(nm, 76, 8);
    /* the way down, and the rest behind a menu */
    lv_obj_t *play;
    if (a->have_run) play = button(c, _("Seguir la partida"), on_title, 4, true);
    else play = button(c, _("Bajar al pozo"), on_title, 0, true);
    lv_obj_set_size(play, SCR_W - 2 * 22 - 56, 44);
    lv_obj_set_pos(play, 22, 346 - 282 + 0);
    if (!a->have_run && locked) lv_obj_add_state(play, LV_STATE_DISABLED);
    lv_obj_t *m = lv_button_create(c);
    style_btn(m, false);
    lv_obj_set_size(m, 48, 44);
    lv_obj_set_pos(m, SCR_W - 22 - 48, 346 - 282);
    lv_obj_center(text(m, LV_SYMBOL_LIST, aos_font_body, GOLD));
    lv_obj_add_event_cb(m, on_title, LV_EVENT_CLICKED, (void *)7);
    /* what the hero does, to read: below the touch's end */
    if (locked) snprintf(buf, sizeof buf, "%s", _("Se suma en el campamento."));
    else snprintf(buf, sizeof buf, "%s · %s", _(cd->skill[0]), _(cd->skill[1]));
    lv_obj_t *sk = text(c, buf, aos_font_small, locked ? DIM : 0xFFB060);
    halo_text(sk);
    lv_obj_set_width(sk, SCR_W - 80);
    lv_obj_set_style_text_align(sk, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(sk, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(sk, 40, 396 - 282);
}
