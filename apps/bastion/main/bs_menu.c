/*
 * BASTION - the menus, in LVGL: the title, the campaign (a page for each
 * world over its own picture, a swipe or an arrow to the next) and the
 * laboratory, where the cores won in battle buy what stays for good: new
 * towers, each tower's mastery, the fort's technology, the three powers.
 *
 * The worlds are whatever the pack has (its w_<id>_def entries), in the
 * order they say; nothing here knows a world by name but the list of words
 * for the catalogue.
 */
#include "bs_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TAB_TOWERS, TAB_TECH, TAB_POWERS, TAB_N };

/* the worlds' words come from the pack (tools/bsworlds.py), in Spanish, and
 * are looked up in the catalogue; here so tools/gen_lang.py finds them */
__attribute__((unused)) static const char *const WORDS[] = {
    N_("Cráter Selene"), N_("Una luna gris bajo un planeta azul. El primer puesto de avanzada."),
    N_("Selva de Neón"), N_("Plantas que brillan en la oscuridad y dos senderos que se juntan."),
    N_("Mar de Magma"), N_("Roca negra sobre ríos de lava. Acá llega el primer jefe."),
    N_("Glaciar de Metano"), N_("El fuerte en el centro y el camino que lo rodea en espiral."),
    N_("Estación Órbita"), N_("Cubiertas de metal en el vacío. Atacan por los dos pasillos."),
    N_("Dunas de Cristal"), N_("Arena rosa y agujas de amatista. El camino baja en zigzag."),
    N_("Ciénaga Tóxica"), N_("Charcos de ácido verde. Entran por arriba y por el costado."),
    N_("Anillos de Nébula"), N_("Plataformas flotando sobre una nebulosa. El camino más largo."),
    N_("Colmena Xil"), N_("El nido de ellos. Salen de tres túneles a la vez."),
    N_("Núcleo Oscuro"), N_("Obsidiana y energía roja bajo un agujero negro. El último bastión."),
};

static lv_color_t C(uint32_t rgb)
{
    return lv_color_hex(rgb);
}

static uint32_t mixc(uint32_t a, uint32_t b, int k)
{
    int r = (int)(((a >> 16) & 255) * (256 - k) + ((b >> 16) & 255) * k) >> 8;
    int g = (int)(((a >> 8) & 255) * (256 - k) + ((b >> 8) & 255) * k) >> 8;
    int bl = (int)((a & 255) * (256 - k) + (b & 255) * k) >> 8;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

/* ---- pieces -------------------------------------------------------------------------------------- */

/* an image of the pack as LVGL wants it: RGB565 or RGB565 + alpha plane */
uint8_t *bs_pak_image(bs_pak_t *pak, const char *name, lv_image_dsc_t *d)
{
    const bs_entry_t *e = bs_pak_find(pak, name);
    if (!e || (e->type != PK_RGB565 && e->type != PK_SPRITE)) return NULL;
    uint8_t *raw = (uint8_t *)bs_pak_load(pak, e);
    if (!raw) return NULL;
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = e->type == PK_SPRITE ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565;
    d->header.w = e->w;
    d->header.h = e->h;
    d->header.stride = (uint32_t)e->w * 2;
    d->data = raw;
    d->data_size = e->rawlen;
    return raw;
}

lv_obj_t *bs_label(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, C(col), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

lv_obj_t *bs_wrap(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t col, int w)
{
    lv_obj_t *l = bs_label(parent, text, f, col);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

lv_obj_t *bs_plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

lv_obj_t *bs_row(lv_obj_t *parent, int w, int gap)
{
    lv_obj_t *r = bs_plain(parent);
    lv_obj_set_size(r, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, gap, 0);
    return r;
}

/* the font a button's word fits in, on one line */
static const lv_font_t *fit(const char *text, int w)
{
    lv_point_t sz;
    lv_text_get_size(&sz, text, aos_font_body, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x <= w ? aos_font_body : aos_font_small;
}

lv_obj_t *bs_button(lv_obj_t *parent, const char *text, uint32_t acc, bool primary, int w, int h, lv_event_cb_t cb,
                    void *ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h < 48 ? h / 2 : 16, 0);
    lv_obj_set_style_bg_color(b, C(primary ? acc : 0x263046), 0);
    lv_obj_set_style_bg_grad_color(b, C(primary ? mixc(acc, 0x000000, 100) : 0x141A28), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, C(primary ? mixc(acc, 0xFFFFFF, 110) : acc), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 2, 0);
    int lum = (int)(((acc >> 16) & 255) * 3 + ((acc >> 8) & 255) * 6 + (acc & 255)) / 10;
    lv_obj_set_style_text_color(b, C(primary && lum > 140 ? 0x101010 : 0xFFFFFF), 0);
    lv_obj_set_style_bg_color(b, C(mixc(primary ? acc : 0x263046, 0xFFFFFF, 60)), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_set_style_text_opa(b, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_set_style_border_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, fit(text, w - 16), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w - 12);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

lv_obj_t *bs_sheet_panel(lv_obj_t *root, int w, uint32_t acc)
{
    lv_obj_t *dim = lv_obj_create(root);
    lv_obj_remove_style_all(dim);
    lv_obj_set_size(dim, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(dim, C(0x000000), 0);
    lv_obj_set_style_bg_opa(dim, LV_OPA_50, 0);
    lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(dim, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *p = lv_obj_create(dim);
    lv_obj_set_size(p, w, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(p, 432, 0);
    lv_obj_center(p);
    lv_obj_set_style_radius(p, 28, 0);
    lv_obj_set_style_bg_color(p, C(0x141A28), 0);
    lv_obj_set_style_bg_grad_color(p, C(0x05070C), 0);
    lv_obj_set_style_bg_grad_dir(p, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 2, 0);
    lv_obj_set_style_border_color(p, C(acc), 0);
    lv_obj_set_style_pad_all(p, 12, 0);
    lv_obj_set_style_pad_row(p, 8, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(p, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(p, LV_SCROLLBAR_MODE_OFF);
    return p;
}

/* a picture of the pack that stays loaded while the menus are up */
static bool need(bs_app_t *a, int id)
{
    static const char *const NAMES[] = { "ic_core", "ic_star", "ic_star_off", "ic_lock" };
    char name[BS_NAME_LEN];
    if (a->img[id] || !a->art_ok) return a->img[id] != NULL;
    if (id < IMG_TOWER0) snprintf(name, sizeof name, "%s", NAMES[id]);
    else snprintf(name, sizeof name, "ti_%s", BS_TOWER[id - IMG_TOWER0].id);
    a->img[id] = bs_pak_image(&a->art.pak, name, &a->img_dsc[id]);
    return a->img[id] != NULL;
}

/* that picture in a box of its own, scaled to 'size' px */
static lv_obj_t *image(bs_app_t *a, lv_obj_t *parent, int id, int size)
{
    lv_obj_t *box = bs_plain(parent);
    lv_obj_set_size(box, size, size);
    if (!need(a, id)) return box;
    lv_obj_t *im = lv_image_create(box);
    lv_image_set_src(im, &a->img_dsc[id]);
    if (size != a->img_dsc[id].header.w) lv_image_set_scale(im, (uint32_t)(size * 256 / a->img_dsc[id].header.w));
    lv_obj_center(im);
    return box;
}

lv_obj_t *bs_star(bs_app_t *a, lv_obj_t *parent, bool on, int size)
{
    return image(a, parent, on ? IMG_STAR : IMG_STAR_OFF, size);
}

const char *bs_sfx_text(bs_app_t *a, bool flip)
{
    if (flip) {
        a->save.sfx = !a->save.sfx;
        bs_audio_set(a->save.sfx, a->save.music);
        bs_save_store(&a->save);
        bs_audio_play(SND_TAP, 230);
    }
    return a->save.sfx ? _("Efectos: sí") : _("Efectos: no");
}

const char *bs_music_text(bs_app_t *a, bool flip)
{
    if (flip) {
        a->save.music = !a->save.music;
        bs_audio_set(a->save.sfx, a->save.music);
        bs_save_store(&a->save);
        bs_audio_play(SND_TAP, 230);
    }
    return a->save.music ? _("Música: sí") : _("Música: no");
}

/* ---- the worlds of the pack ----------------------------------------------------------------- */

static int card_cmp(const void *x, const void *y)
{
    return ((const bs_card_t *)x)->head.order - ((const bs_card_t *)y)->head.order;
}

void bs_cards_load(bs_app_t *a)
{
    bs_pak_t *pak = &a->art.pak;
    a->ncard = 0;
    for (int i = 0; i < pak->n && a->ncard < BS_WORLDS_MAX; i++) {
        const bs_entry_t *e = &pak->e[i];
        size_t n = strlen(e->name);
        if (e->type != PK_TEXT || n < 7 || strncmp(e->name, "w_", 2) || strcmp(e->name + n - 4, "_def")) continue;
        bs_card_t *c = &a->card[a->ncard];
        memset(c, 0, sizeof *c);
        char *txt = (char *)bs_pak_load(pak, e);
        if (txt && bs_world_parse(&c->head, txt, true)) a->ncard++;
        else aos_hal_log("bastion", "%s is not a world", e->name);
        bs_free(txt);
    }
    if (a->ncard > 1) qsort(a->card, (size_t)a->ncard, sizeof(bs_card_t), card_cmp);
}

/* ---- the screens' frame ------------------------------------------------------------------------ */

static void sheet_close(bs_app_t *a)
{
    if (a->sheet) lv_obj_delete(a->sheet);
    a->sheet = NULL;
}

static void screen_drop(bs_app_t *a)
{
    sheet_close(a);
    if (a->screen) lv_obj_delete(a->screen);
    a->screen = NULL;
    a->gal_img = NULL;
}

void bs_menu_free(bs_app_t *a)
{
    screen_drop(a);
    bs_gallery_free(a);
    for (int i = 0; i < IMG_N; i++) {
        bs_free(a->img[i]);
        a->img[i] = NULL;
    }
    bs_free(a->page_img);
    a->page_img = NULL;
}

lv_obj_t *bs_menu_screen(bs_app_t *a, int page, int dim)
{
    screen_drop(a);
    if (a->page_img && a->page_id != page) {
        bs_free(a->page_img);
        a->page_img = NULL;
    }
    if (!a->page_img && a->art_ok) {
        char name[BS_NAME_LEN];
        if (page < 0) snprintf(name, sizeof name, "title");
        else snprintf(name, sizeof name, "w_%s_bg", a->card[page].head.id);
        a->page_img = bs_pak_image(&a->art.pak, name, &a->page_dsc);
        a->page_id = page;
    }
    lv_obj_t *s = bs_plain(a->root);
    lv_obj_set_size(s, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s, C(0x05070C), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    if (a->page_img && dim < 240) {
        lv_obj_t *bg = lv_image_create(s);
        lv_image_set_src(bg, &a->page_dsc);
        lv_obj_set_pos(bg, 0, 0);
        if (dim) {
            lv_obj_t *d = bs_plain(s);
            lv_obj_set_size(d, lv_pct(100), lv_pct(100));
            lv_obj_set_style_bg_color(d, C(0x000000), 0);
            lv_obj_set_style_bg_opa(d, (lv_opa_t)dim, 0);
        }
    }
    a->screen = s;
    return s;
}

static void ev_go(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    int to = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    if (to == ST_LAB) {
        a->lab_back = a->state;
        a->lab_scroll = 0;
    }
    if (to == ST_GALLERY) {
        a->gal_open = -1;
        a->gal_scroll = 0;
    }
    bs_audio_play(SND_TAP, 230);
    bs_menu_show(a, to);
}

/* the cores the player holds, with their icon */
static lv_obj_t *cores_chip(bs_app_t *a, lv_obj_t *parent)
{
    lv_obj_t *row = bs_row(parent, LV_SIZE_CONTENT, 2);
    image(a, row, IMG_CORE, 28);
    char s[24];
    snprintf(s, sizeof s, "%d", (int)a->save.cores);
    bs_label(row, s, aos_font_body, 0x7FE4FF);
    return row;
}

lv_obj_t *bs_menu_header(bs_app_t *a, lv_obj_t *s, const char *title, lv_event_cb_t back, bool cores)
{
    lv_obj_t *b = bs_button(s, LV_SYMBOL_LEFT, BS_ACCENT, false, 60, 44, back, a);
    lv_obj_set_pos(b, 14, 8);
    lv_obj_t *t = bs_wrap(s, title, aos_font_body, 0xFFFFFF, cores ? 178 : 272);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(t, lv_font_get_line_height(aos_font_body));
    lv_obj_set_pos(t, 82, 18);
    if (cores) {
        lv_obj_t *c = cores_chip(a, s);
        lv_obj_align(c, LV_ALIGN_TOP_RIGHT, -22, 16);
    }
    return b;
}

static void ev_back(lv_event_t *e)
{
    bs_audio_play(SND_TAP, 230);
    bs_menu_back((bs_app_t *)lv_event_get_user_data(e));
}

/* a shade from nothing to black, so words read over the picture */
static void shade(lv_obj_t *s, int y, int h, bool down)
{
    lv_obj_t *d = bs_plain(s);
    lv_obj_set_size(d, BS_W, h);
    lv_obj_set_pos(d, 0, y);
    lv_obj_set_style_bg_color(d, C(0x000000), 0);
    lv_obj_set_style_bg_grad_color(d, C(0x000000), 0);
    lv_obj_set_style_bg_grad_dir(d, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_opa(d, down ? LV_OPA_TRANSP : LV_OPA_80, 0);
    lv_obj_set_style_bg_grad_opa(d, down ? LV_OPA_70 : LV_OPA_TRANSP, 0);
}

static void shade_flat(lv_obj_t *s, int y, int h)
{
    lv_obj_t *d = bs_plain(s);
    lv_obj_set_size(d, BS_W, h);
    lv_obj_set_pos(d, 0, y);
    lv_obj_set_style_bg_color(d, C(0x000000), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_70, 0);
}

/* ---- the title --------------------------------------------------------------------------------- */

static const char *diff_text(const bs_app_t *a)
{
    switch (a->save.diff) {
    case BS_DIFF_EASY: return _("Dificultad: fácil");
    case BS_DIFF_HARD: return _("Dificultad: difícil");
    default:           return _("Dificultad: normal");
    }
}

static const char *diff_note(const bs_app_t *a)
{
    switch (a->save.diff) {
    case BS_DIFF_EASY: return _("Más créditos en batalla, menos núcleos al ganar.");
    case BS_DIFF_HARD: return _("Menos créditos en batalla, más núcleos al ganar.");
    default:           return _("Los créditos y los núcleos de siempre.");
    }
}

static void ev_diff(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    lv_obj_t *b = lv_event_get_target(e);
    /* easy, normal, hard, round */
    a->save.diff = a->save.diff == BS_DIFF_EASY ? BS_DIFF_NORMAL : a->save.diff == BS_DIFF_NORMAL ? BS_DIFF_HARD : BS_DIFF_EASY;
    bs_save_store(&a->save);
    bs_audio_play(SND_TAP, 230);
    lv_label_set_text(lv_obj_get_child(b, 0), diff_text(a));
    lv_label_set_text((lv_obj_t *)lv_obj_get_user_data(b), diff_note(a));
}

static void ev_sfx(lv_event_t *e)
{
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), bs_sfx_text((bs_app_t *)lv_event_get_user_data(e), true));
}

static void ev_music(lv_event_t *e)
{
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), bs_music_text((bs_app_t *)lv_event_get_user_data(e), true));
}

static void ev_settings(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    sheet_close(a);
    bs_audio_play(SND_TAP, 230);
    lv_obj_t *p = bs_sheet_panel(a->root, 336, BS_ACCENT);
    a->sheet = lv_obj_get_parent(p);
    bs_label(p, _("Ajustes"), aos_font_title, 0xFFFFFF);
    lv_obj_t *b = bs_button(p, diff_text(a), BS_ACCENT, false, 308, 54, ev_diff, a);
    lv_obj_t *n = bs_wrap(p, diff_note(a), aos_font_small, 0xB0B8C8, 300);
    lv_obj_set_user_data(b, n);
    bs_button(p, bs_sfx_text(a, false), BS_ACCENT, false, 308, 54, ev_sfx, a);
    bs_button(p, bs_music_text(a, false), BS_ACCENT, false, 308, 54, ev_music, a);
    bs_button(p, _("Listo"), BS_ACCENT, true, 308, 54, ev_back, a);
}

static void title_build(bs_app_t *a)
{
    lv_obj_t *s = bs_menu_screen(a, -1, 0);
    shade(s, 0, 170, false);
    lv_obj_t *t = bs_label(s, "BASTIÓN", aos_font_huge, 0xFFFFFF);
    lv_obj_set_style_text_letter_space(t, 4, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 2, 30);
    lv_obj_t *sub = bs_wrap(s, _("El último fuerte entre ellos y nosotros"), aos_font_small, 0xA8EEFF, 320);
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 88);
    if (!a->art_ok || !a->ncard) {
        lv_obj_t *l = bs_wrap(s, _("Falta bastion.pak en la carpeta apps de la tarjeta, o no hay memoria."), aos_font_body,
                              0xFFB0A0, 310);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 30);
        return;
    }
    char line[96];
    lv_obj_t *chip = bs_row(s, LV_SIZE_CONTENT, 5);
    lv_obj_set_style_bg_color(chip, C(0x000000), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_60, 0);
    lv_obj_set_style_radius(chip, 14, 0);
    lv_obj_set_style_pad_hor(chip, 12, 0);
    lv_obj_set_style_pad_ver(chip, 3, 0);
    snprintf(line, sizeof line, "%s %d", _("Rango"), bs_rank_of(a->save.xp));
    bs_label(chip, line, aos_font_small, 0xFFD23C);
    bs_star(a, chip, true, 20);
    snprintf(line, sizeof line, "%d/%d", bs_save_stars(&a->save), a->ncard * BS_SECTORS * 3);
    bs_label(chip, line, aos_font_small, 0xFFD23C);
    lv_obj_align(chip, LV_ALIGN_TOP_MID, 0, 218);

    lv_obj_t *b = bs_button(s, _("Jugar"), BS_ACCENT, true, 300, 58, ev_go, a);
    lv_obj_set_user_data(b, (void *)(intptr_t)ST_MAP);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 256);
    b = bs_button(s, _("Laboratorio"), BS_ACCENT, false, 146, 52, ev_go, a);
    lv_obj_set_user_data(b, (void *)(intptr_t)ST_LAB);
    lv_obj_align(b, LV_ALIGN_TOP_MID, -77, 322);
    b = bs_button(s, _("Galería"), BS_ACCENT, false, 146, 52, ev_go, a);
    lv_obj_set_user_data(b, (void *)(intptr_t)ST_GALLERY);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 77, 322);
    b = bs_button(s, _("Ajustes"), BS_ACCENT, false, 200, 46, ev_settings, a);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 382);
}

/* ---- the map: the campaign, the mode without end, the free mode ------------------------------------ */

static const char *const MODE[BS_MODE_N] = { N_("Campaña"), N_("Supervivencia"), N_("Libre") };

/* The campaign opens a sector when the one before is won; the mode without
 * end takes any world the campaign has reached; the free mode takes them
 * all. */
static bool mode_open(const bs_app_t *a, int world, int sector)
{
    if (a->mode == BS_MODE_FREE) return world >= 0 && world < a->ncard;
    if (a->mode == BS_MODE_ENDLESS) return bs_save_open(&a->save, world, 0);
    return bs_save_open(&a->save, world, sector);
}

static void ev_mode(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    a->mode = (a->mode + 1) % BS_MODE_N;
    a->save.mode = (uint8_t)a->mode;
    bs_save_store(&a->save);
    bs_audio_play(SND_TAP, 230);
    bs_menu_show(a, ST_MAP);
}

static void ev_sector(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    int k = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    if (!mode_open(a, a->sel_world, k)) {
        bs_audio_play(SND_DENY, 230);
        aos_ui_toast(a->mode == BS_MODE_ENDLESS ? _("Llegá a este mundo en la campaña")
                     : k ? _("Ganá el sector anterior") : _("Ganá el mundo anterior"), 2500);
        return;
    }
    bs_audio_play(SND_TAP, 230);
    bs_battle_start(a, a->sel_world, k);
}

static bool map_step(bs_app_t *a, int d)
{
    int to = a->sel_world + d;
    if (to < 0 || to >= a->ncard) return false;
    a->sel_world = to;
    bs_audio_play(SND_TAP, 230);
    bs_menu_show(a, ST_MAP);
    return true;
}

static void ev_step(lv_event_t *e)
{
    map_step((bs_app_t *)lv_event_get_user_data(e), (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e)));
}

static void sector_button(bs_app_t *a, lv_obj_t *s, const bs_world_t *w, int k, int x, int y, int bw)
{
    bool open = mode_open(a, a->sel_world, k);
    int stars = a->save.stars[a->sel_world][k];
    char line[96];
    lv_obj_t *b = bs_button(s, "", open ? w->accent : 0x404858, false, bw, 74, ev_sector, a);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_user_data(b, (void *)(intptr_t)k);
    if (open) lv_obj_set_style_bg_color(b, C(mixc(w->accent, 0x000000, 170)), 0);
    if (a->mode == BS_MODE_ENDLESS) snprintf(line, sizeof line, "%s", _("Jugar"));
    else snprintf(line, sizeof line, "%s %d", _("Sector"), k + 1);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    lv_label_set_text(l, line);
    lv_obj_set_style_text_color(l, C(open ? 0xFFFFFF : 0x808898), 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 9);
    lv_obj_t *r = bs_row(b, LV_SIZE_CONTENT, 2);
    if (!open) {
        image(a, r, IMG_LOCK, 28);
    } else if (a->mode == BS_MODE_ENDLESS) {
        int best = a->save.best[a->sel_world];
        if (best) snprintf(line, sizeof line, _("Récord: %d oleadas"), best);
        else snprintf(line, sizeof line, "%s", _("Sin récord todavía"));
        bs_label(r, line, aos_font_small, best ? 0xFFD23C : w->accent);
        /* and a star for each goal of twenty waves it passed, up to three */
        for (int q = 0; q < 3 && q < best / BS_MILE_STEP; q++) bs_star(a, r, true, 22);
    } else if (a->mode == BS_MODE_FREE) {
        bs_label(r, k == BS_SECTORS - 1 ? _("Jefe") : _("Libre"), aos_font_small, w->accent);
    } else {
        for (int q = 0; q < 3; q++) bs_star(a, r, q < stars, 24);
    }
    lv_obj_align(r, LV_ALIGN_BOTTOM_MID, 0, -8);
}

static void map_build(bs_app_t *a)
{
    if (a->mode < 0 || a->mode >= BS_MODE_N) a->mode = BS_MODE_CAMPAIGN;
    const bs_world_t *w = &a->card[a->sel_world].head;
    bool open = mode_open(a, a->sel_world, 0);
    lv_obj_t *s = bs_menu_screen(a, a->sel_world, open ? 0 : 150);
    char line[96];
    shade(s, 0, 80, false);
    shade(s, 150, 90, true);
    shade_flat(s, 240, 208);
    bs_menu_header(a, s, "", ev_back, true);
    snprintf(line, sizeof line, "%s", _(MODE[a->mode]));
    lv_obj_t *b = bs_button(s, line, BS_ACCENT, false, 184, 44, ev_mode, a);
    lv_obj_set_pos(b, 80, 8);
    if (!open) {
        lv_obj_t *lk = image(a, s, IMG_LOCK, 56);
        lv_obj_align(lk, LV_ALIGN_TOP_MID, 0, 120);
    }
    /* the arrows, on the sides */
    for (int d = -1; d <= 1; d += 2) {
        if (a->sel_world + d < 0 || a->sel_world + d >= a->ncard) continue;
        b = bs_button(s, d < 0 ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT, BS_ACCENT, false, 48, 72, ev_step, a);
        lv_obj_set_style_bg_opa(b, LV_OPA_60, 0);
        lv_obj_set_pos(b, d < 0 ? 10 : BS_W - 58, 132);
        lv_obj_set_user_data(b, (void *)(intptr_t)d);
    }
    snprintf(line, sizeof line, "%d · %.80s", a->sel_world + 1, _(w->name));
    lv_obj_t *col = bs_plain(s);
    lv_obj_set_size(col, 340, 104);
    lv_obj_set_pos(col, 14, 222);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(col, 2, 0);
    bs_wrap(col, line, aos_font_title, w->accent, 340);
    bs_wrap(col, a->mode == BS_MODE_ENDLESS ? _("El doble de vida y oleadas sin fin. Cada 20 hay premio.")
                 : a->mode == BS_MODE_FREE  ? _("Todas las torres y el triple de créditos, para probar. No da núcleos.")
                                            : _(w->desc), aos_font_small, 0xD0D6E4, 330);
    /* three sectors, or one button for the mode without end */
    if (a->mode == BS_MODE_ENDLESS) {
        sector_button(a, s, w, 0, 14, 334, 340);
    } else {
        for (int k = 0; k < BS_SECTORS; k++) sector_button(a, s, w, k, 14 + k * 115, 334, 110);
    }
    /* which world of how many */
    lv_obj_t *dots = bs_row(s, LV_SIZE_CONTENT, 7);
    for (int i = 0; i < a->ncard; i++) {
        lv_obj_t *d = bs_plain(dots);
        int z = i == a->sel_world ? 10 : 6;
        lv_obj_set_size(d, z, z);
        lv_obj_set_style_radius(d, z / 2, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, C(i == a->sel_world ? w->accent : mode_open(a, i, 0) ? 0xA0A8B8 : 0x485060), 0);
    }
    lv_obj_align(dots, LV_ALIGN_BOTTOM_MID, 0, -18);
}

/* where the player stands: the furthest world the campaign has reached */
static void map_place(bs_app_t *a)
{
    a->sel_world = 0;
    for (int i = 0; i < a->ncard; i++) {
        if (bs_save_open(&a->save, i, 0)) a->sel_world = i;
    }
}

/* ---- the laboratory ------------------------------------------------------------------------------ */

static int lab_cost(const bs_app_t *a, int tab, int i)
{
    const bs_save_t *sv = &a->save;
    switch (tab) {
    case TAB_TOWERS:
        if (!sv->owned[i]) return BS_TOWER[i].unlock;
        return sv->mastery[i] < BS_MASTERY_MAX ? BS_MASTERY_COST[sv->mastery[i]] : -1;
    case TAB_TECH:
        return sv->tech[i] < BS_TECH_MAX ? BS_TECH[i].cost[sv->tech[i]] : -1;
    default:
        return sv->power[i] < BS_POWER_MAX ? BS_POWER[i].cost[sv->power[i]] : -1;
    }
}

static void ev_buy(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    int cost = lab_cost(a, a->lab_tab, i);
    if (cost < 0) return;
    if (a->save.cores < cost) {
        bs_audio_play(SND_DENY, 230);
        aos_ui_toast(_("Te faltan núcleos: se ganan en las batallas"), 2200);
        return;
    }
    a->save.cores -= cost;
    switch (a->lab_tab) {
    case TAB_TOWERS:
        if (!a->save.owned[i]) a->save.owned[i] = 1;
        else a->save.mastery[i]++;
        break;
    case TAB_TECH: a->save.tech[i]++; break;
    default: a->save.power[i]++; break;
    }
    bs_save_store(&a->save);
    bs_audio_play(SND_UPGRADE, 230);
    bs_menu_show(a, ST_LAB);
}

static void ev_tab(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    a->lab_tab = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    a->lab_scroll = 0;
    bs_audio_play(SND_TAP, 230);
    bs_menu_show(a, ST_LAB);
}

static void ev_lab_scroll(lv_event_t *e)
{
    ((bs_app_t *)lv_event_get_user_data(e))->lab_scroll = lv_obj_get_scroll_y(lv_event_get_target(e));
}

/* one thing for sale: its picture (or its level in big), what it does, its
 * price. The row is as tall as its words. */
static void lab_row(bs_app_t *a, lv_obj_t *list, int i, const char *name, const char *desc, uint32_t acc, int level, int max,
                    const char *verb, int img, bool lit)
{
    lv_obj_t *row = bs_plain(list);
    lv_obj_set_size(row, 344, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(row, 100, 0);
    lv_obj_set_style_radius(row, 16, 0);
    lv_obj_set_style_bg_color(row, C(0x121826), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, C(mixc(acc, 0x000000, 110)), 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_set_style_pad_all(row, 6, 0);
    if (img >= 0) {
        lv_obj_t *im = image(a, row, img, 64);
        if (!lit) {
            if (lv_obj_get_child_count(im)) lv_obj_set_style_image_opa(lv_obj_get_child(im, 0), LV_OPA_40, 0);
            lv_obj_center(image(a, im, IMG_LOCK, 28));
        }
    } else {
        lv_obj_t *box = bs_plain(row);
        lv_obj_set_size(box, 40, 50);
        char n[8];
        snprintf(n, sizeof n, "%d", level);
        lv_obj_center(bs_label(box, n, aos_font_title, level ? acc : 0x606878));
    }
    lv_obj_t *col = bs_plain(row);
    lv_obj_set_size(col, img >= 0 ? 158 : 182, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 3, 0);
    lv_obj_t *l = bs_wrap(col, name, aos_font_small, acc, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    l = bs_wrap(col, desc, aos_font_small, 0xC8CEDC, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    /* the level, as pips */
    lv_obj_t *pips = bs_row(col, LV_SIZE_CONTENT, 4);
    for (int k = 0; k < max && lit; k++) {
        lv_obj_t *p = bs_plain(pips);
        lv_obj_set_size(p, 16, 6);
        lv_obj_set_style_radius(p, 3, 0);
        lv_obj_set_style_bg_color(p, C(k < level ? acc : 0x3A4356), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    }
    int cost = lab_cost(a, a->lab_tab, i);
    char t[64];
    if (cost < 0) snprintf(t, sizeof t, "%s", _("Al máximo"));
    else snprintf(t, sizeof t, "%.40s\n%d", verb, cost);
    lv_obj_t *b = bs_button(row, t, acc, cost >= 0 && a->save.cores >= cost, 96, 64, ev_buy, a);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), aos_font_small, 0);
    lv_obj_set_user_data(b, (void *)(intptr_t)i);
    if (cost < 0) lv_obj_add_state(b, LV_STATE_DISABLED);
}

static void lab_build(bs_app_t *a)
{
    lv_obj_t *s = bs_menu_screen(a, -1, 255);
    bs_menu_header(a, s, _("Laboratorio"), ev_back, true);
    static const char *const TABS[TAB_N] = { N_("Torres"), N_("Tecnología"), N_("Poderes") };
    for (int t = 0; t < TAB_N; t++) {
        lv_obj_t *b = bs_button(s, _(TABS[t]), BS_ACCENT, t == a->lab_tab, 110, 44, ev_tab, a);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), aos_font_small, 0);
        lv_obj_set_pos(b, 14 + t * 115, 60);
        lv_obj_set_user_data(b, (void *)(intptr_t)t);
    }
    lv_obj_t *list = bs_plain(s);
    lv_obj_set_size(list, BS_W, BS_H - 110);
    lv_obj_set_pos(list, 0, 110);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_style_pad_bottom(list, 60, 0);
    /* the rank and how far the next one is */
    int rank = bs_rank_of(a->save.xp);
    char line[128];
    if (rank < BS_RANK_MAX)
        snprintf(line, sizeof line, "%s %d · %d/%d", _("Rango"), rank, (int)a->save.xp, bs_rank_xp(rank + 1));
    else
        snprintf(line, sizeof line, "%s %d", _("Rango"), rank);
    bs_label(list, line, aos_font_small, 0xFFD23C);
    if (a->lab_tab == TAB_TOWERS) {
        for (int i = 0; i < TW_N; i++) {
            bool owned = a->save.owned[i] != 0;
            lab_row(a, list, i, _(BS_TOWER[i].name),
                    owned ? _("+8 % de daño\n-3 % de costo") : _(BS_TOWER[i].desc), BS_TOWER[i].accent,
                    a->save.mastery[i], BS_MASTERY_MAX, owned ? _("Maestría") : _("Abrir"), IMG_TOWER0 + i, owned);
        }
    } else if (a->lab_tab == TAB_TECH) {
        for (int i = 0; i < TECH_N; i++)
            lab_row(a, list, i, _(BS_TECH[i].name), _(BS_TECH[i].desc), BS_ACCENT, a->save.tech[i], BS_TECH_MAX,
                    _("Mejorar"), -1, true);
    } else {
        for (int i = 0; i < PW_N; i++)
            lab_row(a, list, i, _(BS_POWER[i].name), _(BS_POWER[i].desc), BS_POWER[i].color, a->save.power[i], BS_POWER_MAX,
                    a->save.power[i] ? _("Mejorar") : _("Abrir"), -1, true);
    }
    lv_obj_update_layout(list);
    lv_obj_scroll_to_y(list, a->lab_scroll, LV_ANIM_OFF);
    lv_obj_add_event_cb(list, ev_lab_scroll, LV_EVENT_SCROLL, a);
}

/* ---- which screen ---------------------------------------------------------------------------------- */

void bs_menu_show(bs_app_t *a, int state)
{
    int before = a->state;
    a->state = state;
    if (a->art_ok && bs_audio_track() != BS_MUSIC_MENU) {
        uint32_t n = 0;
        uint8_t *m = bs_audio_piece(&a->art.pak, BS_MUSIC_MENU, &n);
        bs_audio_music(BS_MUSIC_MENU, m, n);
    }
    if (state != ST_GALLERY) bs_gallery_free(a);
    switch (state) {
    case ST_MAP:
        if (before == ST_TITLE) map_place(a);
        if (a->sel_world < 0 || a->sel_world >= a->ncard) a->sel_world = 0;
        map_build(a);
        break;
    case ST_LAB: lab_build(a); break;
    case ST_GALLERY: bs_gallery_build(a); break;
    default:
        a->state = ST_TITLE;
        title_build(a);
        break;
    }
}

bool bs_menu_back(bs_app_t *a)
{
    if (a->sheet) {
        sheet_close(a);
        return true;
    }
    if (a->state == ST_GALLERY) {
        if (!bs_gallery_back(a)) bs_menu_show(a, ST_TITLE);
        return true;
    }
    if (a->state == ST_MAP) {
        bs_menu_show(a, ST_TITLE);
        return true;
    }
    if (a->state == ST_LAB) {
        bs_menu_show(a, a->lab_back == ST_MAP ? ST_MAP : ST_TITLE);
        return true;
    }
    return false;
}

bool bs_menu_swipe(bs_app_t *a, int dir)
{
    /* on the map a swipe is the next world, or the one before; before the
     * first one there is the title */
    return a->state == ST_MAP && map_step(a, -dir);
}

void bs_menu_tick(bs_app_t *a)
{
    if (a->state == ST_GALLERY) bs_gallery_tick(a);
}
