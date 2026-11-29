/*
 * SOLITARIO - the bars, the menu and the panels
 *
 * Built once when the app opens and shown or hidden after that (rebuilding
 * LVGL objects costs on the board what the simulator never shows). Every
 * visible word is in _(), with the Spanish as its key.
 */
#include "sl_app.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

#define C_BTN       0x1C3A2A
#define C_BTN_HI    0x2E6B48
#define C_GOLD      0xF0CB62
#define C_TEXT      0xF2F5EE
#define C_DIM       0xA9B8AE
#define C_PANEL     0x061209

/* --- pieces ---------------------------------------------------------------------- */

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color,
                            int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void label_one_line(lv_obj_t *l, const lv_font_t *font)
{
    lv_obj_set_height(l, lv_font_get_line_height(font));
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, int x, int y, int w, int h, uint32_t fill,
                             const lv_font_t *font, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(fill), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x5E8A6E), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);

    /* one line always: a word that does not fit gets the small font before
     * it gets dots (German is the one that needs it) */
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x > w - 12) {
        font = &aos_montserrat_14;
    }
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    label_one_line(l, font);
    lv_obj_set_style_text_color(l, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0x000000), LV_STATE_PRESSED);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w - 6);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(l);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    return b;
}

/* A toggle: its name small on top, its value below. */
static lv_obj_t *make_option(lv_obj_t *parent, const char *name, int x, int y, int w, lv_event_cb_t cb,
                             void *data)
{
    lv_obj_t *b = make_button(parent, "", x, y, w, 46, 0x13261B, &aos_montserrat_16, cb, data);
    lv_obj_t *v = lv_obj_get_child(b, 0);
    lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_set_style_text_color(v, lv_color_hex(C_GOLD), 0);
    lv_obj_t *n = lv_label_create(b);
    lv_label_set_text(n, name);
    lv_obj_set_style_text_font(n, &aos_montserrat_14, 0);
    label_one_line(n, &aos_montserrat_14);
    lv_obj_set_style_text_color(n, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(n, w - 6);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 3);
    lv_obj_remove_flag(n, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(n, LV_OBJ_FLAG_EVENT_BUBBLE);
    return b;
}

static void option_value(lv_obj_t *b, const char *text)
{
    lv_label_set_text(lv_obj_get_child(b, 0), text);
}

static lv_obj_t *make_panel(lv_obj_t *root, int opa)
{
    lv_obj_t *p = lv_obj_create(root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, SL_SCREEN_W, SL_SCREEN_H);
    lv_obj_set_pos(p, 0, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_bg_opa(p, (lv_opa_t)opa, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);          /* touches do not pass */
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    return p;
}

/* a box in the middle of a panel, for the short ones */
static lv_obj_t *make_box(lv_obj_t *panel, int y, int h)
{
    lv_obj_t *b = lv_obj_create(panel);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 320, h);
    lv_obj_set_pos(b, 24, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x0B2015), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x8C6A2E), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    return b;
}

static sl_app_t *app_of(lv_event_t *e)
{
    sl_app_t *a = (sl_app_t *)lv_event_get_user_data(e);
    return a && !a->closing ? a : NULL;
}

/* --- callbacks ------------------------------------------------------------------------- */

static void menu_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_ui_panel(a, SL_PANEL_MENU);
}

static void undo_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_do_undo(a);
}

static void hint_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_do_hint(a);
}

static void new_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_new_hand(a, a->set.mode, false);
}

static void game_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (!a) return;
    lv_obj_t *b = lv_event_get_current_target(e);
    for (int m = 0; m < SL_NMODES; m++) {
        if (a->game_btn[m] == b) {
            sl_new_hand(a, m, false);
        }
    }
}

static void daily_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_new_hand(a, a->set.mode, true);
}

static void restart_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_restart_hand(a);
}

static void resume_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_ui_panel(a, SL_PANEL_NONE);
}

static void exit_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) a->want_exit = true;     /* deferred: aos_ui_back() destroys the app */
}

static void opt_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (!a) return;
    lv_obj_t *b = lv_event_get_current_target(e);
    if (b == a->opt_solv) {
        a->set.solvable = !a->set.solvable;
    } else if (b == a->opt_score) {
        a->set.scoring = (uint8_t)((a->set.scoring + 1) % SL_NSCORING);
    } else if (b == a->opt_limit) {
        a->set.limited = !a->set.limited;
    } else if (b == a->opt_sound) {
        a->set.sound = !a->set.sound;
    }
    sl_set_save(&a->set);
    sl_ui_refresh(a);
}

static void stats_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (!a) return;
    a->stats_mode = a->set.mode;
    sl_ui_panel(a, SL_PANEL_STATS);
}

static void stats_game_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (!a) return;
    lv_obj_t *b = lv_event_get_current_target(e);
    for (int m = 0; m < SL_NMODES; m++) {
        if (a->stats_btn[m] == b) {
            a->stats_mode = m;
        }
    }
    sl_ui_refresh(a);
}

static void rules_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_ui_panel(a, SL_PANEL_RULES);
}

static void back_menu_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_ui_panel(a, SL_PANEL_MENU);
}

static void again_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_new_hand(a, a->set.mode, false);
}

static void stuck_undo_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (!a) return;
    sl_ui_panel(a, SL_PANEL_NONE);
    sl_do_undo(a);
}

static void look_cb(lv_event_t *e)
{
    sl_app_t *a = app_of(e);
    if (a) sl_ui_panel(a, SL_PANEL_NONE);
}

/* --- texts ------------------------------------------------------------------------------ */

static const char *const RULES[SL_NMODES] = {
    N_("Pasá a la pila de abajo una carta destapada que sea uno más o uno menos que la de arriba; "
       "el as va con el rey y con el dos. Cuando no haya ninguna, tocá el mazo. Se gana limpiando "
       "los tres picos, y cuantas más cartas seguidas sin tocar el mazo, más puntos."),
    N_("Pasá a la pila de abajo la última carta de una columna si es uno más o uno menos que la de "
       "arriba; el as no sigue al rey. Cuando no haya ninguna, tocá el mazo. Se gana vaciando las "
       "siete columnas."),
    N_("Todas las cartas están a la vista. En las columnas se baja de a una alternando colores; las "
       "cuatro celdas de la izquierda guardan una carta cada una y las bases de la derecha se llenan "
       "por palo, del as al rey. Tocá una carta para mandarla a su mejor lugar, o dos veces para "
       "mandarla a la base; o arrastrala."),
    N_("Sacá parejas de cartas libres que sumen 13: la J vale 11, la Q 12, y el rey sale solo. Una "
       "carta está libre si no la tapa ninguna de la fila de abajo; la de arriba del descarte también "
       "juega. Tocá el mazo para dar vuelta otra. Se gana desarmando la pirámide."),
};

static void fmt_time(char *out, size_t n, uint32_t secs)
{
    if (secs >= 3600) {
        snprintf(out, n, "%u:%02u:%02u", (unsigned)(secs / 3600), (unsigned)(secs / 60 % 60),
                 (unsigned)(secs % 60));
    } else {
        snprintf(out, n, "%u:%02u", (unsigned)(secs / 60), (unsigned)(secs % 60));
    }
}

static void set_text_if(lv_obj_t *l, char *last, size_t n, const char *text)
{
    if (strcmp(last, text)) {
        snprintf(last, n, "%s", text);
        lv_label_set_text(l, text);
    }
}

/* --- refresh ----------------------------------------------------------------------------- */

static void refresh_bars(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    char buf[96], t[16];
    if (a->daily) {
        snprintf(buf, sizeof buf, "%s · %s", _(sl_mode_name[g->mode]), _("del día"));
    } else {
        snprintf(buf, sizeof buf, "%s", _(sl_mode_name[g->mode]));
    }
    set_text_if(a->lbl_top, a->last_top, sizeof a->last_top, buf);

    fmt_time(t, sizeof t, a->elapsed_ms / 1000);
    if (g->scoring == SL_SC_NONE) {
        snprintf(buf, sizeof buf, "%s  ·  %u %s", t, (unsigned)g->moves, _("mov."));
    } else if (g->scoring == SL_SC_VEGAS) {
        snprintf(buf, sizeof buf, "$ %ld  ·  %s  ·  %u %s", (long)g->score, t, (unsigned)g->moves, _("mov."));
    } else {
        snprintf(buf, sizeof buf, "%ld %s  ·  %s  ·  %u %s", (long)g->score, _("pts"), t, (unsigned)g->moves,
                 _("mov."));
    }
    set_text_if(a->lbl_bot, a->last_bot, sizeof a->last_bot, buf);

    /* the stock: how many cards are left in it */
    int n = g->stock >= 0 ? g->pn[g->stock] : -1;
    if (n != a->last_stock) {
        a->last_stock = n;
        if (n < 0) {
            lv_obj_add_flag(a->lbl_stock, LV_OBJ_FLAG_HIDDEN);
        } else {
            const sl_pl_t *pl = &a->v.pl[g->stock];
            lv_label_set_text_fmt(a->lbl_stock, "%d", n);
            lv_obj_set_pos(a->lbl_stock, pl->x + a->v.z.w / 2 - 30, pl->y + a->v.z.h + 4);
            lv_obj_remove_flag(a->lbl_stock, LV_OBJ_FLAG_HIDDEN);
        }
    }

    bool idle = !a->dealing && !a->winning && !a->finished;
    if (sl_can_undo(g) && idle) {
        lv_obj_remove_state(a->btn_undo, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(a->btn_undo, LV_STATE_DISABLED);
    }
    if (idle && !a->hinting) {
        lv_obj_remove_state(a->btn_hint, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(a->btn_hint, LV_STATE_DISABLED);
    }
}

static void refresh_menu(sl_app_t *a)
{
    for (int m = 0; m < SL_NMODES; m++) {
        bool on = m == a->set.mode;
        lv_obj_set_style_border_color(a->game_btn[m], lv_color_hex(on ? C_GOLD : 0x5E8A6E), 0);
        lv_obj_set_style_border_width(a->game_btn[m], on ? 3 : 1, 0);
        lv_obj_set_style_bg_color(a->game_btn[m], lv_color_hex(on ? C_BTN_HI : C_BTN), 0);
    }
    static const char *const SC[SL_NSCORING] = { N_("Estándar"), N_("Vegas"), N_("Sin puntaje") };
    option_value(a->opt_solv, a->set.solvable ? _("Sí") : _("No"));
    option_value(a->opt_score, _(SC[a->set.scoring % SL_NSCORING]));
    option_value(a->opt_limit, a->set.limited ? _("3 vueltas") : _("Sin límite"));
    option_value(a->opt_sound, a->set.sound ? _("Sí") : _("No"));
}

static void refresh_stats(sl_app_t *a)
{
    int m = a->stats_mode;
    for (int i = 0; i < SL_NMODES; i++) {
        bool on = i == m;
        lv_obj_set_style_border_color(a->stats_btn[i], lv_color_hex(on ? C_GOLD : 0x5E8A6E), 0);
        lv_obj_set_style_border_width(a->stats_btn[i], on ? 2 : 1, 0);
    }
    const sl_stat_t *s = &a->data.st[m];
    char best[16], total[16], score[24], buf[400];
    if (s->best_time) {
        fmt_time(best, sizeof best, s->best_time);
    } else {
        snprintf(best, sizeof best, "-");
    }
    fmt_time(total, sizeof total, s->total_time);
    if (s->has_score) {
        snprintf(score, sizeof score, "%ld", (long)s->best_score);
    } else {
        snprintf(score, sizeof score, "-");
    }
    unsigned pct = s->played ? (unsigned)(s->won * 100 / s->played) : 0;
    snprintf(buf, sizeof buf,
             "%s: %u\n%s: %u  (%u %%)\n%s: %u\n%s: %u\n%s: %s\n%s: %s\n%s: %s",
             _("Jugadas"), (unsigned)s->played, _("Ganadas"), (unsigned)s->won, pct,
             _("Racha"), (unsigned)s->streak, _("Mejor racha"), (unsigned)s->best_streak,
             _("Mejor tiempo"), best, _("Mejor puntaje"), score, _("Tiempo jugado"), total);
    lv_label_set_text(a->lbl_stats, buf);
}

void sl_ui_refresh(sl_app_t *a)
{
    refresh_bars(a);
    if (a->panel == SL_PANEL_MENU) {
        refresh_menu(a);
    } else if (a->panel == SL_PANEL_STATS) {
        refresh_stats(a);
    }
}

void sl_ui_toast(sl_app_t *a, const char *text, int ms)
{
    if (!text || !*text || ms <= 0) {
        lv_obj_add_flag(a->lbl_toast, LV_OBJ_FLAG_HIDDEN);
        a->toast_ms = 0;
        return;
    }
    lv_label_set_text(a->lbl_toast, text);
    lv_obj_remove_flag(a->lbl_toast, LV_OBJ_FLAG_HIDDEN);
    a->toast_ms = (uint16_t)(ms > 60000 ? 60000 : ms);
}

void sl_ui_tick(sl_app_t *a, int dt)
{
    if (a->toast_ms) {
        if (a->toast_ms <= dt) {
            a->toast_ms = 0;
            lv_obj_add_flag(a->lbl_toast, LV_OBJ_FLAG_HIDDEN);
        } else {
            a->toast_ms = (uint16_t)(a->toast_ms - dt);
        }
    }
}

void sl_ui_panel(sl_app_t *a, int panel)
{
    for (int i = 1; i <= SL_PANEL_STUCK; i++) {
        if (a->pnl[i]) {
            if (i == panel) {
                lv_obj_remove_flag(a->pnl[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(a->pnl[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
    a->panel = panel;
    if (panel == SL_PANEL_RULES) {
        lv_label_set_text(a->lbl_rules_title, _(sl_mode_name[a->set.mode]));
        lv_label_set_text(a->lbl_rules, _(RULES[a->set.mode]));
    } else if (panel == SL_PANEL_WON) {
        const sl_game_t *g = &a->g;
        const sl_stat_t *s = &a->data.st[g->mode];
        char t[16], buf[200];
        fmt_time(t, sizeof t, a->elapsed_ms / 1000);
        if (g->scoring == SL_SC_NONE) {
            snprintf(buf, sizeof buf, "%s  ·  %u %s", t, (unsigned)g->moves, _("movidas"));
        } else {
            snprintf(buf, sizeof buf, "%ld %s  ·  %s  ·  %u %s", (long)g->score, _("puntos"), t,
                     (unsigned)g->moves, _("movidas"));
        }
        lv_label_set_text(a->lbl_won, buf);
        snprintf(buf, sizeof buf, "%s %u %s %u  ·  %s %u", _("Ganadas"), (unsigned)s->won, _("de"),
                 (unsigned)s->played, _("racha"), (unsigned)s->streak);
        lv_label_set_text(a->lbl_won_stats, buf);
    }
    sl_ui_refresh(a);
}

/* --- building ------------------------------------------------------------------------------ */

static void build_menu(sl_app_t *a, lv_obj_t *root)
{
    lv_obj_t *p = make_panel(root, 236);
    a->pnl[SL_PANEL_MENU] = p;
    make_label(p, _("Solitario"), &aos_montserrat_28, C_GOLD, 34, 24, 300);
    for (int m = 0; m < SL_NMODES; m++) {
        a->game_btn[m] = make_button(p, _(sl_mode_name[m]), 34 + (m & 1) * 156, 66 + (m >> 1) * 52, 144, 44,
                                     C_BTN, &aos_montserrat_20, game_cb, a);
    }
    make_button(p, _("Mano del día"), 34, 176, 144, 40, C_BTN, &aos_montserrat_16, daily_cb, a);
    make_button(p, _("Reiniciar"), 190, 176, 144, 40, C_BTN, &aos_montserrat_16, restart_cb, a);
    a->opt_solv  = make_option(p, _("Con solución"), 34, 224, 144, opt_cb, a);
    a->opt_score = make_option(p, _("Puntaje"), 190, 224, 144, opt_cb, a);
    a->opt_limit = make_option(p, _("Pirámide: mazo"), 34, 276, 144, opt_cb, a);
    a->opt_sound = make_option(p, _("Sonido"), 190, 276, 144, opt_cb, a);
    make_button(p, _("Estadísticas"), 34, 330, 96, 36, C_BTN, &aos_montserrat_14, stats_cb, a);
    make_button(p, _("Reglas"), 136, 330, 96, 36, C_BTN, &aos_montserrat_14, rules_cb, a);
    make_button(p, _("Salir"), 238, 330, 96, 36, 0x6A1A22, &aos_montserrat_14, exit_cb, a);
    make_button(p, _("Seguir"), 84, 372, 200, 36, 0x1F7A3A, &aos_montserrat_16, resume_cb, a);
}

static void build_stats(sl_app_t *a, lv_obj_t *root)
{
    lv_obj_t *p = make_panel(root, 240);
    a->pnl[SL_PANEL_STATS] = p;
    make_label(p, _("Estadísticas"), &aos_montserrat_28, C_GOLD, 34, 24, 300);
    for (int m = 0; m < SL_NMODES; m++) {
        a->stats_btn[m] = make_button(p, _(sl_mode_name[m]), 22 + m * 82, 70, 78, 36, C_BTN,
                                      &aos_montserrat_14, stats_game_cb, a);
    }
    a->lbl_stats = lv_label_create(p);
    lv_obj_set_style_text_font(a->lbl_stats, &aos_montserrat_16, 0);
    lv_obj_set_style_text_color(a->lbl_stats, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_line_space(a->lbl_stats, 6, 0);
    lv_obj_set_width(a->lbl_stats, 280);
    lv_obj_set_pos(a->lbl_stats, 44, 122);
    lv_label_set_long_mode(a->lbl_stats, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(a->lbl_stats, LV_OBJ_FLAG_CLICKABLE);
    make_button(p, _("Volver"), 84, 366, 200, 40, 0x1F7A3A, &aos_montserrat_16, back_menu_cb, a);
}

static void build_rules(sl_app_t *a, lv_obj_t *root)
{
    lv_obj_t *p = make_panel(root, 240);
    a->pnl[SL_PANEL_RULES] = p;
    a->lbl_rules_title = make_label(p, "", &aos_montserrat_28, C_GOLD, 34, 24, 300);
    a->lbl_rules = lv_label_create(p);
    lv_obj_set_style_text_font(a->lbl_rules, &aos_montserrat_16, 0);
    lv_obj_set_style_text_color(a->lbl_rules, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_line_space(a->lbl_rules, 3, 0);
    lv_obj_set_width(a->lbl_rules, 300);
    lv_obj_set_pos(a->lbl_rules, 34, 70);
    lv_label_set_long_mode(a->lbl_rules, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(a->lbl_rules, LV_OBJ_FLAG_CLICKABLE);
    make_button(p, _("Volver"), 84, 366, 200, 40, 0x1F7A3A, &aos_montserrat_16, back_menu_cb, a);
}

static void build_won(sl_app_t *a, lv_obj_t *root)
{
    lv_obj_t *p = make_panel(root, 0);
    a->pnl[SL_PANEL_WON] = p;
    lv_obj_t *b = make_box(p, 120, 210);
    make_label(b, _("¡Ganaste!"), &aos_montserrat_28, C_GOLD, 10, 16, 296);
    a->lbl_won = make_label(b, "", &aos_montserrat_16, C_TEXT, 10, 62, 296);
    a->lbl_won_stats = make_label(b, "", &aos_montserrat_14, C_DIM, 10, 92, 296);
    make_button(b, _("Otra mano"), 16, 136, 168, 52, 0x1F7A3A, &aos_montserrat_20, again_cb, a);
    make_button(b, _("Menú"), 192, 136, 108, 52, C_BTN, &aos_montserrat_16, menu_cb, a);
}

static void build_stuck(sl_app_t *a, lv_obj_t *root)
{
    lv_obj_t *p = make_panel(root, 90);
    a->pnl[SL_PANEL_STUCK] = p;
    lv_obj_t *b = make_box(p, 130, 196);
    a->lbl_stuck = make_label(b, _("No quedan jugadas"), &aos_montserrat_20, C_GOLD, 10, 18, 296);
    make_label(b, _("La mano está perdida."), &aos_montserrat_14, C_DIM, 10, 52, 296);
    make_button(b, _("Deshacer"), 16, 84, 140, 44, C_BTN, &aos_montserrat_16, stuck_undo_cb, a);
    make_button(b, _("Mirar"), 164, 84, 140, 44, C_BTN, &aos_montserrat_16, look_cb, a);
    make_button(b, _("Mano nueva"), 16, 136, 288, 44, 0x1F7A3A, &aos_montserrat_16, again_cb, a);
}

void sl_ui_build(sl_app_t *a)
{
    lv_obj_t *root = a->root;

    a->lbl_top = make_label(root, "", &aos_montserrat_16, C_TEXT, 74, 8, 220);
    label_one_line(a->lbl_top, &aos_montserrat_16);
    a->lbl_bot = make_label(root, "", &aos_montserrat_14, C_DIM, 44, 414, 280);
    label_one_line(a->lbl_bot, &aos_montserrat_14);
    a->lbl_stock = make_label(root, "", &aos_montserrat_14, C_DIM, 0, 0, 60);
    label_one_line(a->lbl_stock, &aos_montserrat_14);
    a->last_stock = -2;

    /* the buttons, under the thumb and inside the touch's reach (y < 410) */
    const int y = 368, h = 38;
    a->btn_menu = make_button(root, LV_SYMBOL_BARS, 22, y, 54, h, C_BTN, &aos_montserrat_20, menu_cb, a);
    a->btn_undo = make_button(root, _("Deshacer"), 82, y, 96, h, C_BTN, &aos_montserrat_16, undo_cb, a);
    a->btn_hint = make_button(root, _("Pista"), 184, y, 76, h, C_BTN, &aos_montserrat_16, hint_cb, a);
    a->btn_new  = make_button(root, _("Nueva"), 266, y, 80, h, C_BTN, &aos_montserrat_16, new_cb, a);

    a->lbl_toast = lv_label_create(root);
    lv_label_set_text(a->lbl_toast, "");
    lv_obj_set_style_text_font(a->lbl_toast, &aos_montserrat_16, 0);
    lv_obj_set_style_text_color(a->lbl_toast, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_bg_color(a->lbl_toast, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->lbl_toast, LV_OPA_80, 0);
    lv_obj_set_style_radius(a->lbl_toast, 14, 0);
    lv_obj_set_style_pad_hor(a->lbl_toast, 14, 0);
    lv_obj_set_style_pad_ver(a->lbl_toast, 6, 0);
    lv_obj_set_style_text_align(a->lbl_toast, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_max_width(a->lbl_toast, 300, 0);
    lv_label_set_long_mode(a->lbl_toast, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(a->lbl_toast, LV_ALIGN_TOP_MID, 0, 226);
    lv_obj_remove_flag(a->lbl_toast, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(a->lbl_toast, LV_OBJ_FLAG_HIDDEN);

    build_menu(a, root);
    build_stats(a, root);
    build_rules(a, root);
    build_won(a, root);
    build_stuck(a, root);
}
