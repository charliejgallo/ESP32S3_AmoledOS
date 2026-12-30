/*
 * BASTION - the gallery: a card for every alien, tower and world, unlocked
 * as the player meets them. An alien's card opens the first time it comes
 * on screen in any battle (the save keeps the bits); a tower's when the
 * laboratory unlocks it; a world's when the campaign reaches it.
 *
 * A card is a page: the thing's portrait, rendered bigger than in the game
 * by tools/blender/gallery.py (an alien's is the four frames of its walk,
 * played as a loop), its numbers from bs_data.c and a line about it. What
 * is still locked shows as a dark shape with no name.
 */
#include "bs_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

enum { GT_ALIENS, GT_TOWERS, GT_WORLDS, GT_N };

#define N_CARDS 15          /* the aliens with a card: every one but the divider's children */

static const char *const ABOUT[N_CARDS] = {
    [AL_GRUB]     = N_("El más común. Lento y blando: llegan de a muchos."),
    [AL_RUNNER]   = N_("Rápido y frágil. Pasa de largo si nada dispara seguido."),
    [AL_SWARM]    = N_("Diminuto y por docenas. Las explosiones y los rayos en cadena lo barren."),
    [AL_SHELL]    = N_("Su coraza le resta 7 a cada golpe. Hacen falta golpes fuertes, o fuego."),
    [AL_WASP]     = N_("Vuela y corta las curvas del camino. Cañón, Lanzallamas, Riel y Mortero no le llegan."),
    [AL_SPLIT]    = N_("Al morir se parte en tres más chicos y más rápidos."),
    [AL_SHIELD]   = N_("Lleva un escudo que se recarga si lo dejan de golpear. El pulso EMP se lo apaga."),
    [AL_HEALER]   = N_("Cura a los que tiene alrededor. Conviene matarlo primero."),
    [AL_BRUTE]    = N_("Mucha vida, algo de coraza, y le saca tres vidas al fuerte."),
    [AL_PHASE]    = N_("Se vuelve invisible de a ratos: sólo un Amplificador o un pulso EMP lo delatan."),
    [AL_JAMMER]   = N_("Cada tanto apaga por dos segundos las torres que tiene cerca."),
    [AL_CARRIER]  = N_("Vuela, aguanta mucho y va soltando ácaros por el camino."),
    [AL_QUEEN]    = N_("La madre de la colmena: va poniendo larvas mientras avanza."),
    [AL_TITAN]    = N_("Coraza pesada, y sus pisotones apagan las torres cercanas."),
    [AL_OVERMIND] = N_("Un gran escudo, cura a los suyos y cada tanto salta hacia adelante."),
};

static lv_color_t C(uint32_t rgb)
{
    return lv_color_hex(rgb);
}

static bool alien_open(const bs_app_t *a, int i)
{
    return (a->save.seen >> i) & 1;
}

static bool card_open(const bs_app_t *a, int tab, int i)
{
    return tab == GT_ALIENS ? alien_open(a, i) : tab == GT_TOWERS ? a->save.owned[i] != 0 : bs_save_open(&a->save, i, 0);
}

static void frames_free(bs_app_t *a)
{
    for (int i = 0; i < 4; i++) {
        bs_free(a->gal_frame[i]);
        a->gal_frame[i] = NULL;
    }
    a->gal_n = 0;
    a->gal_img = NULL;
}

/* ---- a card ------------------------------------------------------------------------------------ */

static void ev_back(lv_event_t *e)
{
    bs_audio_play(SND_TAP, 230);
    bs_menu_back((bs_app_t *)lv_event_get_user_data(e));
}

/* the page: its name on top, and a column that scrolls */
static lv_obj_t *page(bs_app_t *a, const char *name, uint32_t acc)
{
    lv_obj_t *s = bs_menu_screen(a, -1, 255);
    frames_free(a);
    lv_obj_set_style_bg_grad_color(s, lv_color_mix(C(acc), C(0x05070C), 50), 0);
    lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_VER, 0);
    bs_menu_header(a, s, name, ev_back, false);
    lv_obj_t *p = bs_plain(s);
    lv_obj_set_size(p, BS_W, BS_H - 58);
    lv_obj_set_pos(p, 0, 58);
    lv_obj_add_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(p, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(p, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(p, 8, 0);
    lv_obj_set_style_pad_bottom(p, 60, 0);
    return p;
}

static lv_obj_t *line(lv_obj_t *p, const char *text, uint32_t col)
{
    return bs_wrap(p, text, aos_font_small, col, 324);
}

static lv_obj_t *stats(lv_obj_t *p)
{
    lv_obj_t *g = bs_plain(p);
    lv_obj_set_size(g, 340, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(g, 6, 0);
    lv_obj_set_style_pad_row(g, 6, 0);
    return g;
}

/* a number with its name: two to a row (the name over it), or one to a
 * row, side by side */
static void stat(lv_obj_t *grid, const char *name, const char *value, uint32_t col, bool wide)
{
    lv_obj_t *c = bs_plain(grid);
    int w = wide ? 340 : 167;
    lv_obj_set_size(c, w, wide ? 38 : 52);
    lv_obj_set_style_radius(c, 12, 0);
    lv_obj_set_style_bg_color(c, C(0x1C2436), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_t *n = bs_label(c, name, aos_font_small, 0x9AA4B8);
    lv_obj_t *v = bs_label(c, value, wide ? aos_font_small : aos_font_body, col);
    if (wide) {
        lv_obj_align(n, LV_ALIGN_LEFT_MID, 12, 0);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, -12, 0);
    } else {
        lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 4);
        lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -3);
    }
}

static void picture(bs_app_t *a, lv_obj_t *p, int h)
{
    lv_obj_t *box = bs_plain(p);
    lv_obj_set_size(box, 260, h);
    if (!a->gal_n) return;
    a->gal_img = lv_image_create(box);
    lv_image_set_src(a->gal_img, &a->gal_dsc[0]);
    lv_obj_center(a->gal_img);
}

static void alien_card(bs_app_t *a, int i)
{
    const bs_alien_def_t *d = &BS_ALIEN[i];
    char s[96], name[BS_NAME_LEN];
    snprintf(s, sizeof s, "%.40s · %.30s", _(d->name), d->boss ? _("Jefe") : d->fly ? _("Vuela") : _("Camina"));
    lv_obj_t *p = page(a, s, d->color);
    /* its walk, as a loop */
    for (int f = 0; f < 4; f++) {
        snprintf(name, sizeof name, "ga_%s%d", d->id, f);
        a->gal_frame[f] = bs_pak_image(&a->art.pak, name, &a->gal_dsc[f]);
        if (!a->gal_frame[f]) break;
        a->gal_n = f + 1;
    }
    picture(a, p, 180);
    a->gal_f = 0;
    a->gal_t = lv_tick_get();
    line(p, _(ABOUT[i]), 0xE0E4EC);
    lv_obj_t *g = stats(p);
    snprintf(s, sizeof s, "%d", (int)d->hp);
    stat(g, _("Vida"), s, 0x60FF90, false);
    int v = (int)(d->speed * 10.0f + 0.5f);
    snprintf(s, sizeof s, "%d.%d m/s", v / 10, v % 10);
    stat(g, _("Velocidad"), s, 0xFFFFFF, false);
    snprintf(s, sizeof s, "%d", d->armor);
    stat(g, _("Blindaje"), s, d->armor ? 0x70A0FF : 0x8A93A6, false);
    snprintf(s, sizeof s, "%d", (int)d->shield);
    stat(g, _("Escudo"), s, d->shield > 0 ? 0x40E8FF : 0x8A93A6, false);
    /* a boss's: what it pays on the way down and when it falls, in all */
    snprintf(s, sizeof s, "%d", d->boss ? BS_BOSS_PARTS * BS_BOSS_PART + d->reward : d->reward);
    stat(g, _("Recompensa"), s, 0xFFD23C, false);
    snprintf(s, sizeof s, "%d", d->lives);
    stat(g, _("Daño al fuerte"), s, 0xFF6A58, false);
    line(p, _("La vida es la de base: cada sector la multiplica."), 0x8A93A6);
}

static void tower_card(bs_app_t *a, int t)
{
    const bs_tower_def_t *d = &BS_TOWER[t];
    char s[96], name[BS_NAME_LEN];
    lv_obj_t *p = page(a, _(d->name), d->accent);
    snprintf(name, sizeof name, "gt_%s", d->id);
    a->gal_frame[0] = bs_pak_image(&a->art.pak, name, &a->gal_dsc[0]);
    a->gal_n = a->gal_frame[0] ? 1 : 0;
    picture(a, p, 200);
    line(p, _(d->desc), 0xE0E4EC);
    /* the three tiers, side by side */
    lv_obj_t *g = stats(p);
    bool per_s = d->rate <= 0 && t != TW_RADAR && t != TW_BANK;
    if (t == TW_BANK) {
        snprintf(s, sizeof s, "%d · %d · %d", (int)bs_tier_dmg(t, 0), (int)bs_tier_dmg(t, 1), (int)bs_tier_dmg(t, 2));
        stat(g, _("Créditos por oleada"), s, 0xFFD23C, true);
    } else if (t == TW_RADAR) {
        stat(g, _("Daño de las vecinas"), "+20 · +30 · +40 %", 0xFF7060, true);
    } else {
        snprintf(s, sizeof s, "%d · %d · %d%s", (int)bs_tier_dmg(t, 0), (int)bs_tier_dmg(t, 1), (int)bs_tier_dmg(t, 2),
                 per_s ? "/s" : "");
        stat(g, _("Daño"), s, 0xFF7060, true);
    }
    if (d->range > 0) {
        int r0 = (int)(bs_tier_range(t, 0) * 10.0f + 0.5f), r2 = (int)(bs_tier_range(t, 2) * 10.0f + 0.5f);
        snprintf(s, sizeof s, "%d.%d - %d.%d m", r0 / 10, r0 % 10, r2 / 10, r2 % 10);
        stat(g, _("Alcance"), s, 0xFFFFFF, true);
    }
    if (d->rate > 0) {
        int c = (int)(d->rate * 100.0f + 0.5f);
        snprintf(s, sizeof s, "%d.%02d s", c / 100, c % 100);
        stat(g, _("Cadencia"), s, 0xFFFFFF, true);
    }
    snprintf(s, sizeof s, "%d · %d · %d", bs_tier_cost(t, 0), bs_tier_cost(t, 1), bs_tier_cost(t, 2));
    stat(g, _("Costo"), s, 0xFFD23C, true);
    stat(g, _("Ataca"), d->air && d->ground ? _("tierra y aire") : d->ground ? _("sólo tierra") : _("no ataca"),
         d->air ? 0x60FF90 : 0xB0B8C8, true);
    snprintf(s, sizeof s, "%d / %d", a->save.mastery[t], BS_MASTERY_MAX);
    stat(g, _("Maestría"), s, d->accent, true);
    line(p, _("Los tres números son los tres niveles de la torre."), 0x8A93A6);
}

static void thumb_load(bs_app_t *a, int i)
{
    char name[BS_NAME_LEN];
    bs_card_t *c = &a->card[i];
    if (c->thumb) return;
    snprintf(name, sizeof name, "w_%s_t", c->head.id);
    c->thumb = bs_pak_image(&a->art.pak, name, &c->thumb_dsc);
}

static void world_card(bs_app_t *a, int i)
{
    bs_card_t *c = &a->card[i];
    const bs_world_t *h = &c->head;
    char s[400], name[BS_NAME_LEN];
    snprintf(s, sizeof s, "%d · %.80s", i + 1, _(h->name));
    lv_obj_t *p = page(a, s, h->accent);
    thumb_load(a, i);
    if (c->thumb) {
        lv_obj_t *box = bs_plain(p);
        lv_obj_set_size(box, 320, 184);
        lv_obj_t *im = lv_image_create(box);
        lv_image_set_src(im, &c->thumb_dsc);
        lv_image_set_scale(im, 512);
        lv_obj_center(im);
    }
    line(p, _(h->desc), 0xE0E4EC);
    lv_obj_t *g = stats(p);
    int stars = 0;
    for (int k = 0; k < BS_SECTORS; k++) stars += a->save.stars[i][k];
    snprintf(s, sizeof s, "%d / 9", stars);
    stat(g, _("Estrellas"), s, 0xFFD23C, false);
    snprintf(s, sizeof s, "%d", (int)a->save.best[i]);
    stat(g, _("Récord"), s, a->save.best[i] ? 0xFFD23C : 0x8A93A6, false);
    stat(g, _("Jefe"), alien_open(a, h->boss) ? _(BS_ALIEN[h->boss].name) : "???", BS_ALIEN[h->boss].color, true);
    /* who lives here: the ones already met by name */
    uint32_t mask = 0;
    snprintf(name, sizeof name, "w_%s_def", h->id);
    char *txt = (char *)bs_pak_get(&a->art.pak, name, NULL);
    bs_world_t *w = (bs_world_t *)bs_calloc(sizeof(bs_world_t));
    if (txt && w && bs_world_parse(w, txt, false)) {
        for (int k = 0; k < BS_SECTORS; k++) mask |= bs_world_aliens(w, k);
    }
    if (w) bs_world_free(w);
    bs_free(w);
    bs_free(txt);
    size_t n = 0;
    s[0] = 0;
    int hidden = 0;
    for (int k = 0; k < N_CARDS; k++) {
        if (!((mask >> k) & 1) || BS_ALIEN[k].boss) continue;
        if (!alien_open(a, k)) {
            hidden++;
            continue;
        }
        if (n < sizeof s - 40) n += (size_t)snprintf(s + n, sizeof s - n, "%s%.24s", n ? ", " : "", _(BS_ALIEN[k].name));
    }
    if (hidden && n < sizeof s - 40) snprintf(s + n, sizeof s - n, n ? ", ??? x%d" : "??? x%d", hidden);
    line(p, s, 0xB0B8C8);
}

/* ---- the grid --------------------------------------------------------------------------------- */

static void ev_tab(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    a->gal_tab = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    a->gal_scroll = 0;
    bs_audio_play(SND_TAP, 230);
    bs_gallery_build(a);
}

static void ev_scroll(lv_event_t *e)
{
    ((bs_app_t *)lv_event_get_user_data(e))->gal_scroll = lv_obj_get_scroll_y(lv_event_get_target(e));
}

static void ev_cell(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    if (!card_open(a, a->gal_tab, i)) {
        bs_audio_play(SND_DENY, 230);
        aos_ui_toast(a->gal_tab == GT_ALIENS ? _("Todavía no lo viste en batalla")
                     : a->gal_tab == GT_TOWERS ? _("Se abre en el laboratorio")
                     : _("Llegá a este mundo en la campaña"), 2200);
        return;
    }
    bs_audio_play(SND_TAP, 230);
    a->gal_open = i;
    bs_gallery_build(a);
}

/* a cell: its picture over its name; what is locked is a shape with no
 * colour */
static void cell(bs_app_t *a, lv_obj_t *grid, int i, const char *name, uint32_t acc, int w, int h, const lv_image_dsc_t *d,
                 int scale)
{
    bool open = card_open(a, a->gal_tab, i);
    lv_obj_t *b = lv_button_create(grid);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_bg_color(b, C(open ? 0x182033 : 0x0E121C), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, C(open ? acc : 0x2A3040), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_set_user_data(b, (void *)(intptr_t)i);
    lv_obj_add_event_cb(b, ev_cell, LV_EVENT_CLICKED, a);
    if (d) {
        lv_obj_t *im = lv_image_create(b);
        lv_image_set_src(im, d);
        lv_image_set_scale(im, (uint32_t)scale);
        lv_obj_align(im, LV_ALIGN_TOP_MID, 0, (h - 26 - d->header.h) / 2);
        if (!open) {
            lv_obj_set_style_image_recolor(im, C(0x30384A), 0);
            lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
        }
    }
    lv_obj_t *l = bs_label(b, open ? name : "???", aos_font_small, open ? acc : 0x707A90);
    lv_obj_set_width(l, w - 8);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(aos_font_small));
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -5);
}

void bs_gallery_build(bs_app_t *a)
{
    static const char *const TABS[GT_N] = { N_("Aliens"), N_("Torres"), N_("Mundos") };
    a->state = ST_GALLERY;
    if (a->gal_tab < 0 || a->gal_tab >= GT_N) a->gal_tab = GT_ALIENS;
    if (a->gal_open >= 0) {
        if (a->gal_tab == GT_ALIENS) alien_card(a, a->gal_open);
        else if (a->gal_tab == GT_TOWERS) tower_card(a, a->gal_open);
        else world_card(a, a->gal_open);
        return;
    }
    /* the old screen goes first, and any card with it; then its pictures */
    lv_obj_t *s = bs_menu_screen(a, -1, 255);
    frames_free(a);
    int of[GT_N] = { N_CARDS, TW_N, a->ncard }, have = 0;
    for (int i = 0; i < of[a->gal_tab]; i++) have += card_open(a, a->gal_tab, i);
    char t[64], name[BS_NAME_LEN];
    snprintf(t, sizeof t, "%.40s %d/%d", _("Galería"), have, of[a->gal_tab]);
    bs_menu_header(a, s, t, ev_back, false);
    for (int k = 0; k < GT_N; k++) {
        lv_obj_t *b = bs_button(s, _(TABS[k]), BS_ACCENT, k == a->gal_tab, 110, 44, ev_tab, a);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), aos_font_small, 0);
        lv_obj_set_pos(b, 14 + k * 115, 60);
        lv_obj_set_user_data(b, (void *)(intptr_t)k);
    }
    lv_obj_t *grid = bs_plain(s);
    lv_obj_set_size(grid, BS_W, BS_H - 110);
    lv_obj_set_pos(grid, 0, 110);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(grid, 6, 0);
    lv_obj_set_style_pad_row(grid, 6, 0);
    lv_obj_set_style_pad_top(grid, 4, 0);
    lv_obj_set_style_pad_bottom(grid, 60, 0);
    if (a->gal_tab == GT_ALIENS) {
        for (int i = 0; i < N_CARDS; i++) {
            if (!a->gal_thumb[i]) {
                snprintf(name, sizeof name, "ai_%s", BS_ALIEN[i].id);
                a->gal_thumb[i] = bs_pak_image(&a->art.pak, name, &a->gal_thumb_dsc[i]);
            }
            cell(a, grid, i, _(BS_ALIEN[i].name), BS_ALIEN[i].color, 110, 104, a->gal_thumb[i] ? &a->gal_thumb_dsc[i] : NULL, 256);
        }
    } else if (a->gal_tab == GT_TOWERS) {
        for (int i = 0; i < TW_N; i++) {
            if (!a->img[IMG_TOWER0 + i]) {
                snprintf(name, sizeof name, "ti_%s", BS_TOWER[i].id);
                a->img[IMG_TOWER0 + i] = bs_pak_image(&a->art.pak, name, &a->img_dsc[IMG_TOWER0 + i]);
            }
            cell(a, grid, i, _(BS_TOWER[i].name), BS_TOWER[i].accent, 110, 112, a->img[IMG_TOWER0 + i] ? &a->img_dsc[IMG_TOWER0 + i] : NULL, 240);
        }
    } else {
        for (int i = 0; i < a->ncard; i++) {
            bs_card_t *c = &a->card[i];
            thumb_load(a, i);
            cell(a, grid, i, _(c->head.name), c->head.accent, 168, 124, c->thumb ? &c->thumb_dsc : NULL, 250);
        }
    }
    lv_obj_update_layout(grid);
    lv_obj_scroll_to_y(grid, a->gal_scroll, LV_ANIM_OFF);
    lv_obj_add_event_cb(grid, ev_scroll, LV_EVENT_SCROLL, a);
}

void bs_gallery_free(bs_app_t *a)
{
    frames_free(a);
    a->gal_open = -1;
    for (int i = 0; i < AL_N; i++) {
        bs_free(a->gal_thumb[i]);
        a->gal_thumb[i] = NULL;
    }
    for (int i = 0; i < a->ncard; i++) {
        bs_free(a->card[i].thumb);
        a->card[i].thumb = NULL;
    }
}

bool bs_gallery_back(bs_app_t *a)
{
    if (a->gal_open < 0) return false;
    a->gal_open = -1;
    bs_gallery_build(a);
    return true;
}

void bs_gallery_tick(bs_app_t *a)
{
    /* the open card's alien walks: a frame every 150 ms */
    if (a->gal_img && a->gal_n > 1 && lv_tick_get() - a->gal_t >= 150) {
        a->gal_t = lv_tick_get();
        a->gal_f = (a->gal_f + 1) % a->gal_n;
        lv_image_set_src(a->gal_img, &a->gal_dsc[a->gal_f]);
    }
}
