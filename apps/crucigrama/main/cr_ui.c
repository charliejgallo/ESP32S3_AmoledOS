/*
 * CRUCIGRAMA - the three screens: the menu, the puzzle and the calendar.
 *
 * The puzzle screen is laid out by the digitiser (aos_hal.h, the touch
 * window): what is touched lives between y = 18 and 390, what is only read
 * goes below.
 *
 *      18..200   the grid, 5 squares of 36 px in the middle; on its left
 *                the menu, the clue's number (a tap turns the direction)
 *                and the previous clue; on its right the hints, the time
 *                and the next clue
 *     204..390   the keyboard: 4 rows of 7 keys of 48 x 43, A to Z in
 *                order (and Ñ in Spanish), the erase key last
 *     394..446   the clue of the chosen word, two lines that are only read
 *
 * A full QWERTY row is 10 keys of 34 px on this screen, under a finger
 * that covers 40: in alphabetical order the 27 letters make 4 rows of 7,
 * keys half as wide again, and the eye finds a letter by the alphabet
 * instead of by a layout it does not see at that size. German writes
 * Ä Ö Ü ß as AE OE UE SS, as its crosswords do, so it needs no more keys.
 *
 * The grid is one object painted by hand in its DRAW_MAIN (25 squares, a
 * redraw only when something changes); the keyboard is one buttonmatrix.
 * The whole app is about forty objects.
 */
#include "cr_ui.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"

#include <stdlib.h>
#include <string.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

/* ==========================================================================
 * Layout and colours
 * ========================================================================== */

#define SW 368
#define CELL 36
#define GSIZE (5 * CELL + 2)
#define GX ((SW - GSIZE) / 2)
#define GY 18
#define KB_Y 204
#define KB_H (390 - KB_Y)
#define CLUE_Y 394

#define C_PAPER   0xF2EFE6
#define C_LINE    0x48484A
#define C_WORD    0xA9CDF5
#define C_CUR     0xFFD60A
#define C_PRESS   0xFFE98A
#define C_SOLVED  0xCDEFD3
#define C_INK     0x111111
#define C_NUM     0x3A3A3A
#define C_WRONG   0xD70015
#define C_SHOWN   0xFF9F0A
#define C_KEY     0x2C2C2E
#define C_GOLD    0xE8B33A

#define PREF_LANG "cru_lang"     /* 0 the watch's, 1 es, 2 en, 3 de */
#define SAVE_EVERY 15            /* seconds between saves while playing */

enum { SC_MENU, SC_GAME, SC_CAL };

static const char *const CODES[CR_LANGS] = {"es", "en", "de"};
static const char *const LANG_NAME[CR_LANGS] = {N_("Español"), N_("Inglés"), N_("Alemán")};

typedef struct {
    lv_obj_t *root;
    lv_obj_t *menu, *game, *cal;
    /* menu */
    lv_obj_t *m_date, *m_today, *m_today_s, *m_arch, *m_lang, *m_lang_l, *m_stats, *m_note;
    /* game */
    lv_obj_t *grid, *kb, *tag, *tag_num, *tag_dir, *time, *clue;
    lv_obj_t *hints, *done, *done_t, *done_s, *done_r;
    /* calendar */
    lv_obj_t *c_title, *c_prev, *c_next, *c_days;
    lv_timer_t *timer;

    cr_pack_t pk;
    bool have_pack;
    cr_save_t sv;
    cr_play_t g;
    int screen;
    bool visible;
    int li, slot;               /* the pack's language, and its slot in the save */
    int kb_slot;                /* the keyboard on screen: -1 none yet */
    int puz;                    /* the puzzle in play */
    int32_t day;                /* its day */
    int32_t today;
    int day_shift;              /* CR_DAY */
    int preview;                /* the square under the finger, -1 none */
    bool dirty;
    int since_save;
    int toast;                  /* seconds the clue band keeps a message */
    int cal_y, cal_m;
    uint8_t flags[CR_PUZ_MAX];
    char text[200];
} cr_t;

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static lv_obj_t *box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *t, const lv_font_t *f, uint32_t color,
                      int32_t x, int32_t y, int32_t w, lv_text_align_t al)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, al, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t bg,
                        int32_t radius, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = box(parent, x, y, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, radius, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    return b;
}

/* a button with one centred line */
static lv_obj_t *button_t(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t bg,
                          const char *t, const lv_font_t *f, uint32_t fg, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = button(parent, x, y, w, h, bg, 14, cb, user);
    lv_obj_t *l = text(b, t, f, fg, 0, 0, w - 12, LV_TEXT_ALIGN_CENTER);
    lv_obj_center(l);
    return b;
}

static void fill(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t c, int32_t r)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.bg_opa = LV_OPA_COVER;
    d.radius = r;
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(layer, &d, &a);
}

static void ring(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t c, int32_t w)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_TRANSP;
    d.border_color = lv_color_hex(c);
    d.border_width = w;
    d.border_opa = LV_OPA_COVER;
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(layer, &d, &a);
}

static void draw_text(lv_layer_t *layer, const char *t, const lv_font_t *f, uint32_t c,
                      int32_t x, int32_t y, int32_t w, lv_text_align_t al)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = t;
    d.text_local = 1;
    d.font = f;
    d.color = lv_color_hex(c);
    d.align = al;
    lv_area_t a = {x, y, x + w - 1, y + lv_font_get_line_height(f)};
    lv_draw_label(layer, &d, &a);
}

/* a letter of the grid as UTF-8 */
static const char *letter_str(uint8_t l, char out[3])
{
    if (l == CR_NYE) {
        out[0] = (char)0xC3;
        out[1] = (char)0x91;
        out[2] = 0;
    } else {
        out[0] = (char)l;
        out[1] = 0;
    }
    return out;
}

static void fmt_time(char *out, size_t n, int secs)
{
    if (secs >= 3600) {
        snprintf(out, n, "%d:%02d:%02d", secs / 3600, secs / 60 % 60, secs % 60);
    } else {
        snprintf(out, n, "%d:%02d", secs / 60, secs % 60);
    }
}

static int env_int(const char *name, int dflt)
{
    const char *v = getenv(name);
    return v && v[0] ? atoi(v) : dflt;
}

/* ==========================================================================
 * Language, day, saving
 * ========================================================================== */

static int lang_pref(void)
{
    int32_t v = 0;
    if (!aos_hal_pref_get_i32(PREF_LANG, &v) || v < 0 || v > CR_LANGS) {
        v = 0;
    }
    return (int)v;
}

/* the language of the puzzles: the app's choice, else the watch's */
static void pick_lang(cr_t *c)
{
    const char *want = NULL;
    const char *env = getenv("CR_LANG");
    int p = lang_pref();
    if (env && env[0]) {
        want = env;
    } else if (p > 0) {
        want = CODES[p - 1];
    } else {
        want = aos_i18n_current();
        if (!want || (strcmp(want, "es") && strcmp(want, "en") && strcmp(want, "de"))) {
            want = "en";
        }
    }
    c->li = c->have_pack ? cr_pack_lang(&c->pk, want) : -1;
    if (c->have_pack && c->li < 0) {
        c->li = 0;              /* the pack has not got that one: its first */
    }
    c->slot = 0;
    const char *code = c->li >= 0 ? c->pk.lang[c->li].code : want;
    for (int i = 0; i < CR_LANGS; i++) {
        if (!strcmp(code, CODES[i])) {
            c->slot = i;
        }
    }
}

static int32_t today_of(cr_t *c)
{
    struct tm t;
    aos_hal_time_now(&t);
    return cr_days(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) + c->day_shift;
}

static int count_of(cr_t *c)
{
    return c->li >= 0 ? c->pk.lang[c->li].count : 0;
}

static void save_now(cr_t *c)
{
    if (c->dirty && c->puz >= 0) {
        cr_save_put(&c->sv, c->slot, c->puz, &c->g.r);
    }
    c->dirty = false;
    c->since_save = 0;
}

static const char *const MONTHS[12] = {
    N_("Enero"), N_("Febrero"), N_("Marzo"), N_("Abril"), N_("Mayo"), N_("Junio"),
    N_("Julio"), N_("Agosto"), N_("Septiembre"), N_("Octubre"), N_("Noviembre"), N_("Diciembre"),
};

static const char *const WEEKDAYS[7] = {
    N_("Domingo"), N_("Lunes"), N_("Martes"), N_("Miércoles"), N_("Jueves"), N_("Viernes"), N_("Sábado"),
};

/* "Viernes 4 de diciembre" */
static void date_text(char *out, size_t n, int32_t day)
{
    int y, m, d;
    cr_civil(day, &y, &m, &d);
    int wd = (int)(((day % 7) + 7 + 4) % 7);     /* 1970-01-01 was a Thursday */
    char month[32];
    snprintf(month, sizeof month, "%s", _(MONTHS[m - 1]));
    /* the month in lower case, as a date writes it in Spanish; the
     * translations keep their own capital (December, Dezember) */
    if (!strcmp(aos_i18n_current(), "es") && month[0] >= 'A' && month[0] <= 'Z') {
        month[0] = (char)(month[0] - 'A' + 'a');
    }
    snprintf(out, n, _("%s %d de %s"), _(WEEKDAYS[wd]), d, month);
}

/* ==========================================================================
 * The puzzle screen
 * ========================================================================== */

static void show_screen(cr_t *c, int sc);
static void refresh_menu(cr_t *c);

static void refresh_clue(cr_t *c)
{
    int w = cr_play_word(&c->g);
    if (w < 0) {
        lv_label_set_text(c->tag_num, "");
        lv_label_set_text(c->tag_dir, "");
        lv_label_set_text(c->clue, "");
        return;
    }
    const cr_word_t *wd = &c->g.p.w[w];
    lv_label_set_text_fmt(c->tag_num, "%d", wd->num);
    lv_label_set_text(c->tag_dir, wd->down ? _("Vertical") : _("Horizontal"));
    if (!c->toast) {
        lv_obj_set_style_text_color(c->clue, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(c->clue, wd->clue);
    }
}

static void refresh_time(cr_t *c)
{
    char t[16];
    fmt_time(t, sizeof t, c->g.r.secs);
    lv_label_set_text(c->time, t);
}

static void toast(cr_t *c, const char *msg, uint32_t color)
{
    c->toast = 3;
    lv_obj_set_style_text_color(c->clue, lv_color_hex(color), 0);
    lv_label_set_text(c->clue, msg);
}

static void show_done(cr_t *c)
{
    bool solved = cr_play_solved(&c->g);
    if (solved) {
        lv_obj_add_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(c->hints, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(c->done, LV_OBJ_FLAG_HIDDEN);
        char t[16];
        fmt_time(t, sizeof t, c->g.r.secs);
        if (c->g.r.flags & CR_F_HELP) {
            snprintf(c->text, sizeof c->text, _("En %s, con ayuda"), t);
        } else {
            snprintf(c->text, sizeof c->text, _("En %s, sin ayuda"), t);
        }
        lv_label_set_text(c->done_s, c->text);
        int s = cr_save_streak_now(&c->sv, c->today);
        if (c->day == c->today) {
            if (s == 1) {
                snprintf(c->text, sizeof c->text, "%s", _("Racha: 1 día"));
            } else {
                snprintf(c->text, sizeof c->text, _("Racha: %d días"), s);
            }
        } else {
            snprintf(c->text, sizeof c->text, "%s", _("Crucigrama de otro día: no cuenta para la racha"));
        }
        lv_label_set_text(c->done_r, c->text);
    } else {
        lv_obj_add_flag(c->done, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
    }
}

/* after anything that changes the grid */
static void changed(cr_t *c)
{
    c->dirty = true;
    if (cr_play_solved(&c->g) && !(c->g.r.flags & CR_F_SOLVED)) {
        c->g.r.flags |= CR_F_SOLVED;
        save_now(c);
        cr_save_solved(&c->sv, c->day, c->today, (c->g.r.flags & CR_F_HELP) != 0);
        aos_hal_beep(1320, 90);
        show_done(c);
    } else if (cr_play_full(&c->g) && !cr_play_solved(&c->g)) {
        toast(c, _("La grilla está llena, pero algo no cuadra"), C_SHOWN);
    }
    lv_obj_invalidate(c->grid);
    refresh_clue(c);
}

static void grid_draw(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    const cr_play_t *g = &c->g;
    bool solved = cr_play_solved(g);
    uint32_t inword = 0;
    int w = cr_play_word(g);
    if (w >= 0 && !solved) {
        for (int k = 0; k < g->p.w[w].len; k++) {
            inword |= 1u << g->p.w[w].cells[k];
        }
    }
    fill(layer, a.x1, a.y1, a.x2, a.y2, C_LINE, 3);
    char s[3], n[12];
    for (int i = 0; i < CR_CELLS; i++) {
        int32_t x = a.x1 + 2 + (i % CR_N) * CELL;
        int32_t y = a.y1 + 2 + (i / CR_N) * CELL;
        if (!g->p.sol[i]) {
            fill(layer, x, y, x + CELL - 3, y + CELL - 3, 0x000000, 0);
            continue;
        }
        uint32_t bg = C_PAPER;
        if (solved) {
            bg = C_SOLVED;
        } else if (i == c->preview) {
            bg = C_PRESS;
        } else if (i == g->cur) {
            bg = C_CUR;
        } else if (inword >> i & 1) {
            bg = C_WORD;
        }
        fill(layer, x, y, x + CELL - 3, y + CELL - 3, bg, 0);
        if (g->p.num[i]) {
            snprintf(n, sizeof n, "%d", g->p.num[i]);
            draw_text(layer, n, &aos_montserrat_14, C_NUM, x + 2, y, 16, LV_TEXT_ALIGN_LEFT);
        }
        if ((g->r.shown >> i) & 1) {
            lv_draw_triangle_dsc_t t;
            lv_draw_triangle_dsc_init(&t);
            t.color = lv_color_hex(C_SHOWN);
            t.opa = LV_OPA_COVER;
            t.p[0].x = x + CELL - 13;
            t.p[0].y = y;
            t.p[1].x = x + CELL - 3;
            t.p[1].y = y;
            t.p[2].x = x + CELL - 3;
            t.p[2].y = y + 10;
            lv_draw_triangle(layer, &t);
        }
        if (g->r.put[i]) {
            uint32_t ink = (g->wrong >> i & 1) ? C_WRONG : C_INK;
            draw_text(layer, letter_str(g->r.put[i], s), aos_font_title, ink, x + 5, y + 2, CELL - 6,
                      LV_TEXT_ALIGN_CENTER);
        }
    }
}

static int cell_at(lv_obj_t *o)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int col = (p.x - a.x1 - 2) / CELL, row = (p.y - a.y1 - 2) / CELL;
    col = col < 0 ? 0 : col > 4 ? 4 : col;
    row = row < 0 ? 0 : row > 4 ? 4 : row;
    return row * CR_N + col;
}

static void grid_ev(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *o = lv_event_get_target_obj(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        int cell = cell_at(o);
        if (!c->g.p.sol[cell]) {
            cell = -1;
        }
        if (cell != c->preview) {
            c->preview = cell;
            lv_obj_invalidate(o);
        }
    } else if (code == LV_EVENT_RELEASED) {
        if (c->preview >= 0) {
            cr_play_tap(&c->g, c->preview);
        }
        c->preview = -1;
        lv_obj_invalidate(o);
        refresh_clue(c);
    } else if (code == LV_EVENT_PRESS_LOST) {
        c->preview = -1;
        lv_obj_invalidate(o);
    }
}

/* The keyboards. In Spanish the 27 letters and the erase key fill 4 x 7;
 * in English and German the erase key takes two places. */
static const char *const KB_ES[] = {
    "A", "B", "C", "D", "E", "F", "G", "\n",
    "H", "I", "J", "K", "L", "M", "N", "\n",
    "\xC3\x91", "O", "P", "Q", "R", "S", "T", "\n",
    "U", "V", "W", "X", "Y", "Z", LV_SYMBOL_BACKSPACE, "",
};
static const char *const KB_EN[] = {
    "A", "B", "C", "D", "E", "F", "G", "\n",
    "H", "I", "J", "K", "L", "M", "N", "\n",
    "O", "P", "Q", "R", "S", "T", "U", "\n",
    "V", "W", "X", "Y", "Z", LV_SYMBOL_BACKSPACE, "",
};

static void set_keyboard(cr_t *c)
{
    if (c->kb_slot == c->slot) {
        return;
    }
    c->kb_slot = c->slot;
    bool es = c->slot == 0;
    lv_buttonmatrix_set_map(c->kb, (const char **)(es ? KB_ES : KB_EN));
    lv_buttonmatrix_set_button_ctrl_all(c->kb, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    int erase = es ? 27 : 26;
    lv_buttonmatrix_clear_button_ctrl(c->kb, erase, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    if (!es) {
        lv_buttonmatrix_set_button_width(c->kb, erase, 2);
    }
}

static void kb_ev(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    lv_obj_t *kb = lv_event_get_target_obj(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) {
        return;
    }
    const char *t = lv_buttonmatrix_get_button_text(kb, id);
    if (!t || !t[0]) {
        return;
    }
    if (!strcmp(t, LV_SYMBOL_BACKSPACE)) {
        cr_play_erase(&c->g);
        c->dirty = true;
        lv_obj_invalidate(c->grid);
        refresh_clue(c);
        return;
    }
    uint8_t l = (uint8_t)t[0] == 0xC3 ? CR_NYE : (uint8_t)t[0];
    cr_play_type(&c->g, l);
    changed(c);
}

static void on_tag(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    cr_play_tap(&c->g, c->g.cur);   /* the same as a second tap on the square */
    lv_obj_invalidate(c->grid);
    refresh_clue(c);
}

static void on_prev(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    cr_play_next_word(&c->g, -1);
    lv_obj_invalidate(c->grid);
    refresh_clue(c);
}

static void on_next(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    cr_play_next_word(&c->g, +1);
    lv_obj_invalidate(c->grid);
    refresh_clue(c);
}

static void on_back_menu(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    save_now(c);
    show_screen(c, SC_MENU);
}

static void hints_close(cr_t *c)
{
    lv_obj_add_flag(c->hints, LV_OBJ_FLAG_HIDDEN);
    if (!cr_play_solved(&c->g)) {
        lv_obj_remove_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_hints(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    if (cr_play_solved(&c->g)) {
        return;
    }
    if (!lv_obj_has_flag(c->hints, LV_OBJ_FLAG_HIDDEN)) {
        hints_close(c);
        return;
    }
    lv_obj_add_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(c->hints, LV_OBJ_FLAG_HIDDEN);
}

static void on_reveal_letter(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    hints_close(c);
    if (cr_play_reveal_letter(&c->g)) {
        changed(c);
    }
}

static void on_reveal_word(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    hints_close(c);
    if (cr_play_reveal_word(&c->g)) {
        changed(c);
    }
}

static void on_check(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    hints_close(c);
    int n = cr_play_check(&c->g);
    c->dirty = true;
    lv_obj_invalidate(c->grid);
    if (n == 0) {
        toast(c, _("Todo lo escrito está bien"), 0x30D158);
    } else if (n == 1) {
        toast(c, _("Una letra no va: está en rojo"), C_WRONG + 0x002828);
    } else {
        snprintf(c->text, sizeof c->text, _("%d letras no van: están en rojo"), n);
        toast(c, c->text, C_WRONG + 0x002828);
    }
}

static void on_hints_cancel(lv_event_t *e)
{
    hints_close(lv_event_get_user_data(e));
}

static void on_done_cal(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    save_now(c);
    show_screen(c, SC_CAL);
}

static void open_day(cr_t *c, int32_t day)
{
    int n = count_of(c);
    if (n <= 0) {
        return;
    }
    save_now(c);
    int i = cr_daily_index(day, n);
    const char *puz = getenv("CR_PUZ");
    if (puz && puz[0] && day == c->today) {
        i = atoi(puz) % n;
    }
    if (!cr_pack_get(&c->pk, c->li, i, &c->g.p)) {
        return;
    }
    cr_save_edition(&c->sv, c->slot, c->pk.lang[c->li].edition);
    cr_save_get(&c->sv, c->slot, i, &c->g.r);
    /* a save that does not fit this grid is from another pack */
    for (int k = 0; k < CR_CELLS; k++) {
        if (!c->g.p.sol[k] && c->g.r.put[k]) {
            memset(&c->g.r, 0, sizeof c->g.r);
            break;
        }
    }
    c->puz = i;
    c->day = day;
    c->preview = -1;
    c->toast = 0;
    cr_play_start(&c->g);
    int fillk = env_int("CR_FILL", -1);
    if (fillk >= 0 && !(c->g.r.flags & CR_F_SOLVED)) {
        int left = 0;
        for (int k = CR_CELLS - 1; k >= 0; k--) {
            if (!c->g.p.sol[k]) {
                continue;
            }
            if (left < fillk) {
                c->g.r.put[k] = 0;
                left++;
            } else {
                c->g.r.put[k] = c->g.p.sol[k];
            }
        }
        c->g.r.secs = 95;
        c->g.r.flags |= CR_F_STARTED;
        c->dirty = true;
        save_now(c);
        cr_play_start(&c->g);
    }
    set_keyboard(c);
    lv_obj_add_flag(c->hints, LV_OBJ_FLAG_HIDDEN);
    show_done(c);
    refresh_clue(c);
    refresh_time(c);
    lv_obj_invalidate(c->grid);
    show_screen(c, SC_GAME);
}

static void build_game(cr_t *c)
{
    lv_obj_t *s = c->game = box(c->root, 0, 0, SW, 448);

    c->grid = box(s, GX, GY, GSIZE, GSIZE);
    lv_obj_add_flag(c->grid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(c->grid, 6);
    lv_obj_add_event_cb(c->grid, grid_draw, LV_EVENT_DRAW_MAIN, c);
    lv_obj_add_event_cb(c->grid, grid_ev, LV_EVENT_PRESSED, c);
    lv_obj_add_event_cb(c->grid, grid_ev, LV_EVENT_PRESSING, c);
    lv_obj_add_event_cb(c->grid, grid_ev, LV_EVENT_RELEASED, c);
    lv_obj_add_event_cb(c->grid, grid_ev, LV_EVENT_PRESS_LOST, c);

    /* left: the menu, the clue's number and direction, the previous clue */
    button_t(s, 22, 30, 62, 52, C_KEY, LV_SYMBOL_LIST, aos_font_body, 0xFFFFFF, on_back_menu, c);
    c->tag = button(s, 2, 88, 90, 58, 0x000000, 12, on_tag, c);
    c->tag_num = text(c->tag, "", aos_font_title, C_GOLD, 0, 2, 90, LV_TEXT_ALIGN_CENTER);
    c->tag_dir = text(c->tag, "", &aos_montserrat_14, 0xC7C7CC, 0, 36, 90, LV_TEXT_ALIGN_CENTER);
    button_t(s, 22, 150, 62, 46, C_KEY, LV_SYMBOL_LEFT, aos_font_body, 0xFFFFFF, on_prev, c);

    /* right: the hints, the time, the next clue */
    button_t(s, 284, 30, 62, 52, C_KEY, "?", aos_font_title, C_GOLD, on_hints, c);
    c->time = text(s, "0:00", aos_font_body, 0xC7C7CC, 276, 104, 92, LV_TEXT_ALIGN_CENTER);
    button_t(s, 284, 150, 62, 46, C_KEY, LV_SYMBOL_RIGHT, aos_font_body, 0xFFFFFF, on_next, c);

    /* the keyboard */
    c->kb = lv_buttonmatrix_create(s);
    lv_obj_remove_style_all(c->kb);
    lv_obj_set_pos(c->kb, 2, KB_Y);
    lv_obj_set_size(c->kb, SW - 4, KB_H);
    lv_obj_set_style_pad_row(c->kb, 5, 0);
    lv_obj_set_style_pad_column(c->kb, 4, 0);
    lv_obj_set_style_bg_color(c->kb, lv_color_hex(C_KEY), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(c->kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(c->kb, lv_color_hex(0x5A5A5E), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_radius(c->kb, 9, LV_PART_ITEMS);
    lv_obj_set_style_text_font(c->kb, aos_font_title, LV_PART_ITEMS);
    lv_obj_set_style_text_color(c->kb, lv_color_hex(0xFFFFFF), LV_PART_ITEMS);
    lv_obj_set_style_border_width(c->kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(c->kb, 0, LV_PART_ITEMS);
    c->kb_slot = -1;
    lv_obj_add_event_cb(c->kb, kb_ev, LV_EVENT_VALUE_CHANGED, c);

    /* the clue: only read */
    c->clue = text(s, "", aos_font_body, 0xFFFFFF, 26, CLUE_Y, SW - 52, LV_TEXT_ALIGN_CENTER);

    /* the hints, over the keyboard */
    c->hints = box(s, 0, KB_Y, SW, KB_H);
    lv_obj_set_style_bg_color(c->hints, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(c->hints, LV_OPA_COVER, 0);
    button_t(c->hints, 8, 4, 172, 86, 0x3A2E12, _("Revelar la letra"), aos_font_body, C_GOLD, on_reveal_letter, c);
    button_t(c->hints, 188, 4, 172, 86, 0x3A2E12, _("Revelar la palabra"), aos_font_body, C_GOLD, on_reveal_word, c);
    button_t(c->hints, 8, 98, 172, 86, C_KEY, _("Revisar la grilla"), aos_font_body, 0xFFFFFF, on_check, c);
    button_t(c->hints, 188, 98, 172, 86, C_KEY, _("Seguir sin ayuda"), aos_font_body, 0xFFFFFF, on_hints_cancel, c);
    lv_obj_add_flag(c->hints, LV_OBJ_FLAG_HIDDEN);

    /* solved, over the keyboard */
    c->done = box(s, 0, KB_Y, SW, KB_H);
    c->done_t = text(c->done, _("¡Resuelto!"), aos_font_title, 0x30D158, 0, 6, SW, LV_TEXT_ALIGN_CENTER);
    c->done_s = text(c->done, "", aos_font_body, 0xFFFFFF, 10, 44, SW - 20, LV_TEXT_ALIGN_CENTER);
    c->done_r = text(c->done, "", aos_font_small, 0xC7C7CC, 20, 74, SW - 40, LV_TEXT_ALIGN_CENTER);
    button_t(c->done, 20, 118, 156, 60, C_KEY, _("Menú"), aos_font_body, 0xFFFFFF, on_back_menu, c);
    button_t(c->done, 192, 118, 156, 60, C_KEY, _("Anteriores"), aos_font_body, 0xFFFFFF, on_done_cal, c);
    lv_obj_add_flag(c->done, LV_OBJ_FLAG_HIDDEN);
}

/* ==========================================================================
 * The calendar
 * ========================================================================== */

#define CAL_X 4
#define CAL_Y 84
#define CAL_W (SW - 8)
#define CAL_HEAD 24
#define CAL_ROW 47

static int32_t month_first(int y, int m)
{
    return cr_days(y, m, 1);
}

static int days_in(int y, int m)
{
    int ny = m == 12 ? y + 1 : y, nm = m == 12 ? 1 : m + 1;
    return (int)(cr_days(ny, nm, 1) - cr_days(y, m, 1));
}

static int32_t oldest_day(cr_t *c)
{
    int n = count_of(c);
    return c->today - (n > 0 ? n - 1 : 0);
}

static void cal_title(cr_t *c)
{
    snprintf(c->text, sizeof c->text, "%s %d", _(MONTHS[c->cal_m - 1]), c->cal_y);
    lv_label_set_text(c->c_title, c->text);
    int ty, tm, td;
    cr_civil(c->today, &ty, &tm, &td);
    bool can_next = c->cal_y * 12 + c->cal_m < ty * 12 + tm;
    bool can_prev = month_first(c->cal_y, c->cal_m) > oldest_day(c);
    lv_obj_set_style_opa(c->c_next, can_next ? LV_OPA_COVER : LV_OPA_20, 0);
    lv_obj_set_style_opa(c->c_prev, can_prev ? LV_OPA_COVER : LV_OPA_20, 0);
}

static void cal_draw(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    int32_t cw = CAL_W / 7;
    /* the weekdays, Monday first */
    const char *ini[7] = {_("L"), _("M"), _("X"), _("J"), _("V"), _("S"), _("D")};
    for (int k = 0; k < 7; k++) {
        draw_text(layer, ini[k], aos_font_small, 0x8E8E93, a.x1 + k * cw, a.y1, cw, LV_TEXT_ALIGN_CENTER);
    }
    int32_t first = month_first(c->cal_y, c->cal_m);
    int col0 = (int)(((first % 7) + 7 + 3) % 7);       /* Monday = 0 */
    int nd = days_in(c->cal_y, c->cal_m);
    int n = count_of(c);
    int32_t oldest = oldest_day(c);
    char s[12];
    for (int d = 1; d <= nd; d++) {
        int pos = col0 + d - 1;
        int32_t x = a.x1 + (pos % 7) * cw, y = a.y1 + CAL_HEAD + (pos / 7) * CAL_ROW;
        int32_t day = first + d - 1;
        int32_t cx = x + cw / 2, cy = y + CAL_ROW / 2;
        bool ok = day <= c->today && day >= oldest && n > 0;
        uint8_t f = ok ? c->flags[cr_daily_index(day, n)] : 0;
        uint32_t ink = ok ? 0xFFFFFF : 0x48484A;
        if (f & CR_F_SOLVED) {
            fill(layer, cx - 20, cy - 20, cx + 20, cy + 20, (f & CR_F_HELP) ? 0xFFD60A : 0x30D158, LV_RADIUS_CIRCLE);
            ink = 0x000000;
        } else if (f & CR_F_STARTED) {
            ring(layer, cx - 20, cy - 20, cx + 20, cy + 20, C_SHOWN, 3);
        }
        if (day == c->today) {
            ring(layer, cx - 23, cy - 23, cx + 23, cy + 23, 0x0A84FF, 3);
        }
        snprintf(s, sizeof s, "%d", d);
        draw_text(layer, s, aos_font_body, ink, x, cy - 11, cw, LV_TEXT_ALIGN_CENTER);
    }
}

static void cal_ev(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    lv_obj_t *o = lv_event_get_target_obj(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int32_t cw = CAL_W / 7;
    int col = (p.x - a.x1) / cw, row = (p.y - a.y1 - CAL_HEAD) / CAL_ROW;
    if (p.y < a.y1 + CAL_HEAD || col < 0 || col > 6 || row < 0 || row > 5) {
        return;
    }
    int32_t first = month_first(c->cal_y, c->cal_m);
    int col0 = (int)(((first % 7) + 7 + 3) % 7);
    int d = row * 7 + col - col0 + 1;
    if (d < 1 || d > days_in(c->cal_y, c->cal_m)) {
        return;
    }
    int32_t day = first + d - 1;
    if (day > c->today || day < oldest_day(c)) {
        return;
    }
    open_day(c, day);
}

static void cal_shift(cr_t *c, int dir)
{
    int y = c->cal_y, m = c->cal_m + dir;
    if (m < 1) {
        m = 12;
        y--;
    } else if (m > 12) {
        m = 1;
        y++;
    }
    int ty, tm, td;
    cr_civil(c->today, &ty, &tm, &td);
    if (y * 12 + m > ty * 12 + tm) {
        return;
    }
    int32_t last = cr_days(y, m, days_in(y, m));
    if (last < oldest_day(c)) {
        return;
    }
    c->cal_y = y;
    c->cal_m = m;
    cal_title(c);
    lv_obj_invalidate(c->c_days);
}

static void on_cal_prev(lv_event_t *e)
{
    cal_shift(lv_event_get_user_data(e), -1);
}

static void on_cal_next(lv_event_t *e)
{
    cal_shift(lv_event_get_user_data(e), +1);
}

static void build_cal(cr_t *c)
{
    lv_obj_t *s = c->cal = box(c->root, 0, 0, SW, 448);
    c->c_prev = button_t(s, 28, 24, 60, 50, C_KEY, LV_SYMBOL_LEFT, aos_font_body, 0xFFFFFF, on_cal_prev, c);
    c->c_next = button_t(s, 280, 24, 60, 50, C_KEY, LV_SYMBOL_RIGHT, aos_font_body, 0xFFFFFF, on_cal_next, c);
    c->c_title = text(s, "", aos_font_body, 0xFFFFFF, 92, 37, 184, LV_TEXT_ALIGN_CENTER);
    c->c_days = box(s, CAL_X, CAL_Y, CAL_W, 390 - CAL_Y);
    lv_obj_add_flag(c->c_days, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(c->c_days, cal_draw, LV_EVENT_DRAW_MAIN, c);
    lv_obj_add_event_cb(c->c_days, cal_ev, LV_EVENT_CLICKED, c);
    text(s, _("Verde: resuelto. Amarillo: con ayuda.\nNaranja: empezado. Azul: hoy."), aos_font_small, 0x8E8E93,
         30, 396, SW - 60, LV_TEXT_ALIGN_CENTER);
}

/* ==========================================================================
 * The menu
 * ========================================================================== */

static void on_today(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    open_day(c, c->today);
}

static void on_arch(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    if (count_of(c) > 0) {
        show_screen(c, SC_CAL);
    }
}

static void on_lang(lv_event_t *e)
{
    cr_t *c = lv_event_get_user_data(e);
    int p = (lang_pref() + 1) % (CR_LANGS + 1);
    aos_hal_pref_set_i32(PREF_LANG, p);
    pick_lang(c);
    refresh_menu(c);
}

static void refresh_menu(cr_t *c)
{
    c->today = today_of(c);
    date_text(c->text, sizeof c->text, c->today);
    lv_label_set_text(c->m_date, c->text);

    int p = lang_pref();
    const char *name = _(LANG_NAME[c->slot]);
    if (p == 0) {
        snprintf(c->text, sizeof c->text, _("%s (el del reloj)"), name);
    } else {
        snprintf(c->text, sizeof c->text, "%s", name);
    }
    lv_label_set_text(c->m_lang_l, c->text);

    if (!c->have_pack || count_of(c) <= 0) {
        lv_label_set_text(c->m_today_s, _("Falta crucigrama.pak en la tarjeta"));
        lv_label_set_text(c->m_stats, "");
        lv_label_set_text(c->m_note, _("Se baja con la app desde la Tienda del portal"));
        return;
    }
    int n = count_of(c);
    int i = cr_daily_index(c->today, n);
    cr_save_edition(&c->sv, c->slot, c->pk.lang[c->li].edition);
    cr_rec_t r;
    cr_save_get(&c->sv, c->slot, i, &r);
    char t[16];
    fmt_time(t, sizeof t, r.secs);
    if (r.flags & CR_F_SOLVED) {
        snprintf(c->text, sizeof c->text, _("Resuelto en %s"), t);
    } else if (r.flags & CR_F_STARTED) {
        snprintf(c->text, sizeof c->text, _("Empezado, %s"), t);
    } else {
        snprintf(c->text, sizeof c->text, "%s", _("Sin empezar"));
    }
    lv_label_set_text(c->m_today_s, c->text);

    int s = cr_save_streak_now(&c->sv, c->today);
    snprintf(c->text, sizeof c->text, _("Racha: %d · mejor: %d\nResueltos: %d · sin ayuda: %d"), s,
             (int)c->sv.st.best, (int)c->sv.st.solved, (int)c->sv.st.clean);
    lv_label_set_text(c->m_stats, c->text);
    if (c->slot == 2) {
        lv_label_set_text(c->m_note, "Ä = AE · Ö = OE · Ü = UE · ß = SS");
    } else {
        snprintf(c->text, sizeof c->text, _("%d crucigramas, uno por día"), n);
        lv_label_set_text(c->m_note, c->text);
    }
}

static void build_menu(cr_t *c)
{
    lv_obj_t *s = c->menu = box(c->root, 0, 0, SW, 448);
    text(s, _("Crucigrama"), aos_font_title, C_GOLD, 0, 20, SW, LV_TEXT_ALIGN_CENTER);
    c->m_date = text(s, "", aos_font_small, 0xC7C7CC, 20, 54, SW - 40, LV_TEXT_ALIGN_CENTER);

    c->m_today = button(s, 34, 84, 300, 96, 0x3A2E12, 22, on_today, c);
    text(c->m_today, _("El crucigrama de hoy"), aos_font_body, 0xFFFFFF, 0, 18, 300, LV_TEXT_ALIGN_CENTER);
    c->m_today_s = text(c->m_today, "", aos_font_small, C_GOLD, 10, 52, 280, LV_TEXT_ALIGN_CENTER);

    c->m_arch = button_t(s, 34, 192, 300, 60, C_KEY, _("Días anteriores"), aos_font_body, 0xFFFFFF, on_arch, c);
    c->m_lang = button(s, 34, 264, 300, 62, C_KEY, 22, on_lang, c);
    text(c->m_lang, _("Idioma de los crucigramas"), aos_font_small, 0x8E8E93, 10, 6, 280, LV_TEXT_ALIGN_CENTER);
    c->m_lang_l = text(c->m_lang, "", aos_font_body, 0xFFFFFF, 10, 28, 280, LV_TEXT_ALIGN_CENTER);

    c->m_stats = text(s, "", aos_font_small, 0xC7C7CC, 20, 336, SW - 40, LV_TEXT_ALIGN_CENTER);
    c->m_note = text(s, "", aos_font_small, 0x8E8E93, 36, 400, SW - 72, LV_TEXT_ALIGN_CENTER);
}

/* ==========================================================================
 * Screens, the timer and the life cycle
 * ========================================================================== */

static void show_screen(cr_t *c, int sc)
{
    c->screen = sc;
    lv_obj_add_flag(c->menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(c->game, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(c->cal, LV_OBJ_FLAG_HIDDEN);
    if (sc == SC_MENU) {
        refresh_menu(c);
        lv_obj_remove_flag(c->menu, LV_OBJ_FLAG_HIDDEN);
    } else if (sc == SC_GAME) {
        lv_obj_remove_flag(c->game, LV_OBJ_FLAG_HIDDEN);
    } else {
        c->today = today_of(c);
        cr_save_edition(&c->sv, c->slot, c->pk.lang[c->li].edition);
        cr_save_flags(&c->sv, c->slot, c->flags, count_of(c));
        int y, m, d;
        cr_civil(c->puz >= 0 ? c->day : c->today, &y, &m, &d);
        c->cal_y = y;
        c->cal_m = m;
        cal_title(c);
        lv_obj_invalidate(c->c_days);
        lv_obj_remove_flag(c->cal, LV_OBJ_FLAG_HIDDEN);
    }
}

static void tick(lv_timer_t *t)
{
    cr_t *c = lv_timer_get_user_data(t);
    if (!c->visible) {
        return;
    }
    if (c->toast && --c->toast == 0) {
        refresh_clue(c);
    }
    if (c->screen != SC_GAME || cr_play_solved(&c->g) || c->puz < 0) {
        return;
    }
    if (c->g.r.secs < 65535) {
        c->g.r.secs++;
    }
    refresh_time(c);
    c->dirty = true;
    if (++c->since_save >= SAVE_EVERY) {
        save_now(c);
    }
}

void *cr_ui_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    /* the whole state, 2.5 KB with the calendar's flags, in PSRAM */
#ifndef AOS_SIM
    cr_t *c = heap_caps_malloc(sizeof *c, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    cr_t *c = malloc(sizeof *c);
#endif
    if (!c) {
        return NULL;
    }
    memset(c, 0, sizeof *c);
    c->root = root;
    c->puz = -1;
    c->preview = -1;
    c->visible = true;
    c->day_shift = env_int("CR_DAY", 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    char path[256];
    snprintf(path, sizeof path, "%s/crucigrama.pak", aos_hal_path_apps());
    c->have_pack = cr_pack_open(&c->pk, path);
    snprintf(path, sizeof path, "%s/crucigrama.dat", aos_hal_path_data());
    cr_save_open(&c->sv, path);
    pick_lang(c);
    c->today = today_of(c);

    build_menu(c);
    build_game(c);
    build_cal(c);
    c->timer = lv_timer_create(tick, 1000, c);

    show_screen(c, SC_MENU);
    int sc = env_int("CR_SCREEN", 0);
    if (sc >= 1 && count_of(c) > 0) {
        if (sc == 2) {
            show_screen(c, SC_CAL);
        } else {
            open_day(c, c->today);
            if (sc == 3) {
                lv_obj_add_flag(c->kb, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(c->hints, LV_OBJ_FLAG_HIDDEN);
            } else if (sc == 4) {
                for (int k = 0; k < CR_CELLS; k++) {
                    c->g.r.put[k] = c->g.p.sol[k];
                }
                if (env_int("CR_HELP", 0)) {
                    c->g.r.flags |= CR_F_HELP;
                    c->g.r.shown = 1u << c->g.cur;
                }
                changed(c);
            }
        }
    }
    return c;
}

void cr_ui_destroy(void *inst)
{
    cr_t *c = inst;
    if (!c) {
        return;
    }
    save_now(c);
    if (c->timer) {
        lv_timer_delete(c->timer);
    }
    lv_obj_clean(c->root);
    cr_pack_close(&c->pk);
    free(c);           /* heap_caps_malloc's blocks go back with free() */
}

void cr_ui_hide(void *inst)
{
    cr_t *c = inst;
    if (!c) {
        return;
    }
    c->visible = false;
    save_now(c);
}

void cr_ui_show(void *inst)
{
    cr_t *c = inst;
    if (!c) {
        return;
    }
    c->visible = true;
    c->today = today_of(c);
    if (c->screen == SC_MENU) {
        refresh_menu(c);
    }
}

bool cr_ui_back(void *inst)
{
    cr_t *c = inst;
    if (!c) {
        return false;
    }
    if (c->screen == SC_GAME) {
        if (!lv_obj_has_flag(c->hints, LV_OBJ_FLAG_HIDDEN)) {
            hints_close(c);
            return true;
        }
        save_now(c);
        show_screen(c, SC_MENU);
        return true;
    }
    if (c->screen == SC_CAL) {
        show_screen(c, SC_MENU);
        return true;
    }
    return false;
}
