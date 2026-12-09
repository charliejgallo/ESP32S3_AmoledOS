/*
 * MARCADOR - a scorekeeper for the wrist.
 *
 * Five ways of keeping a score, each drawn like the real object: the
 * matches of truco in squares of five on the felt, beans on straw mats, the
 * flip cards of a tennis or padel court, and a chrome hand tally counter.
 * Ported from P4OS/apps/marcador: the rules came along, the drawing and the
 * layout were made again for 368 x 448 and a finger on the glass.
 *
 * What makes it hard to get wrong on the wrist:
 *   - a whole column is the target for a point, so a tap can be anywhere
 *     on your side; the column lights while the finger is down;
 *   - taking one off is its own button at the foot of each column, never a
 *     hold or a gesture that a careless finger can make;
 *   - undo is always in the corner and goes back as far as 80 changes, the
 *     point that won a game included;
 *   - a dimmed screen's first touch only wakes it (the system's rule) and
 *     the side button does the same before it counts.
 *
 * Every score is in <data>/marcador.sav, written a second after the last
 * change and when the app closes; the scorekeeper that was open opens again.
 *
 * Screens (root coordinates, 368 x 418 under the status bar):
 *   the list   five rows with each score
 *   a scene    the bar (undo, title, menu) over the scene's object
 *   a sheet    the menu or the winner, on top of the scene
 */
#include "mr.h"

#include "aos_icon_ops.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MR_FRAME_MS 16
#define MR_SAVE_MS  1000


mr_app_t *mr_A;

static const char *const MODE_NAMES[MR_NMODES] = {
    N_("Truco"), N_("Porotos"), N_("Tenis"), N_("Pádel"), N_("Contador"),
};

static const char *const MODE_SUBS[MR_NMODES] = {
    N_("fósforos, de a cinco"), N_("en la esterilla"), N_("15, 30, 40"), N_("15, 30, 40"),
    N_("cuentaganado"),
};

const char *mr_mode_name(int mode)
{
    return (mode >= 0 && mode < MR_NMODES) ? _(MODE_NAMES[mode]) : "";
}

const char *mr_player_name(int mode, int np, int i)
{
    static char buf[MR_MAXP][24];
    switch (mode) {
    case MR_TRUCO:
    case MR_PADEL: return i == 0 ? _("Nosotros") : _("Ellos");
    case MR_TENIS: return i == 0 ? _("Yo") : _("Rival");
    case MR_POROTOS:
        if (np == 2) return i == 0 ? _("Nosotros") : _("Ellos");
        snprintf(buf[i & 3], sizeof buf[0], _("Jugador %d"), i + 1);
        return buf[i & 3];
    default: return "";
    }
}

uint32_t mr_player_color(int mode, int i)
{
    static const uint32_t C[MR_MAXP] = { 0xFFD27A, 0x9CC8FF, 0xA6E8A0, 0xF5A3CF };
    (void)mode;
    return C[i & 3];
}

uint32_t mr_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* The animations' clock: the uptime, or slower with MR_SLOW in the
 * simulator, to look at a flip or a roll half way. */
uint32_t mr_ams(void)
{
    int k = (mr_A && mr_A->slow > 1) ? mr_A->slow : 1;
    return mr_ms() / (uint32_t)k;
}

/* --- small LVGL things ---------------------------------------------------------- */

void mr_plain(lv_obj_t *o)
{
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t *mr_label(lv_obj_t *parent, const lv_font_t *font, uint32_t rgb, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    lv_label_set_text(l, txt ? txt : "");
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

lv_obj_t *mr_btn(lv_obj_t *parent, int x, int y, int w, int h, const char *txt, uint32_t bg, lv_event_cb_t cb,
                 void *ud)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 2 > 14 ? 14 : h / 2, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(mr_rgb_scale(bg, 1.6f) | 0x202020), LV_STATE_PRESSED);
    if (txt) {
        lv_obj_t *l = mr_label(b, aos_font_body, 0xFFFFFF, txt);
        lv_obj_center(l);
    }
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

/* --- the changes ------------------------------------------------------------------- */

static void bar_refresh(void);
static void sheet_close(void);
static void winner_show(void);
static void list_show(void);
static void mode_open(int mode);

void mr_kick(void)
{
    mr_app_t *A = mr_A;
    if (!A) return;
    A->anim = true;
    if (A->timer) lv_timer_resume(A->timer);
}

static void save_soon(void)
{
    mr_app_t *A = mr_A;
    A->save_due = mr_ms() + MR_SAVE_MS;
    if (!A->save_due) A->save_due = 1;
    if (A->timer) lv_timer_resume(A->timer);
}

static void save_now(void)
{
    mr_app_t *A = mr_A;
    if (!A || !A->save_due) return;
    A->save_due = 0;
    if (!mr_book_save(A->book)) aos_hal_log("marcador", "the scores could not be written");
}

void mr_snd(int kind)
{
    if (!mr_A || !mr_A->sound) return;
    switch (kind) {
    case MR_SND_UP: aos_hal_beep(1760, 12); break;
    case MR_SND_DOWN: aos_hal_beep(740, 22); break;
    case MR_SND_UNDO: aos_hal_beep(560, 24); break;
    default: aos_hal_beep(1320, 180); break;
    }
}

/* after the model changed: the scene, the bar, the file, and maybe the winner */
static void changed(int winner_before, int snd)
{
    mr_app_t *A = mr_A;
    if (A->scene_on && A->scene.ops->sync) A->scene.ops->sync(&A->scene, true);
    bar_refresh();
    save_soon();
    mr_mode_t *m = &A->book->m[A->mode];
    if (winner_before < 0 && m->s.winner >= 0) {
        mr_snd(MR_SND_WIN);
        winner_show();
    } else {
        mr_snd(snd);
    }
}

static void do_tap(int who)
{
    mr_app_t *A = mr_A;
    if (A->mode < 0 || A->sheet) return;
    mr_mode_t *m = &A->book->m[A->mode];
    int wb = m->s.winner;
    bool ok = mr_is_tennis(A->mode) ? mr_point(m, who) : mr_add(m, A->mode, who, +1);
    if (ok) changed(wb, MR_SND_UP);
}

static void do_minus(int who)
{
    mr_app_t *A = mr_A;
    if (A->mode < 0 || A->sheet) return;
    mr_mode_t *m = &A->book->m[A->mode];
    if (mr_add(m, A->mode, who, -1)) changed(m->s.winner, MR_SND_DOWN);
}

static void do_undo(void)
{
    mr_app_t *A = mr_A;
    if (A->mode < 0) return;
    mr_mode_t *m = &A->book->m[A->mode];
    if (mr_undo(m)) changed(m->s.winner, MR_SND_UNDO);
}

static void zone_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        lv_obj_set_style_bg_opa(o, 26, 0);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    } else if (c == LV_EVENT_CLICKED) {
        do_tap((int)(intptr_t)lv_event_get_user_data(e));
    }
}

lv_obj_t *mr_zone(mr_scene_t *s, int x, int y, int w, int h, int who)
{
    lv_obj_t *z = lv_obj_create(s->obj);
    lv_obj_remove_style_all(z);
    lv_obj_remove_flag(z, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(z, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(z, x, y);
    lv_obj_set_size(z, w, h);
    lv_obj_set_style_bg_color(z, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(z, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(z, 16, 0);
    void *ud = (void *)(intptr_t)who;
    lv_obj_add_event_cb(z, zone_cb, LV_EVENT_PRESSED, ud);
    lv_obj_add_event_cb(z, zone_cb, LV_EVENT_RELEASED, ud);
    lv_obj_add_event_cb(z, zone_cb, LV_EVENT_PRESS_LOST, ud);
    lv_obj_add_event_cb(z, zone_cb, LV_EVENT_CLICKED, ud);
    return z;
}

static void minus_cb(lv_event_t *e)
{
    do_minus((int)(intptr_t)lv_event_get_user_data(e));
}

lv_obj_t *mr_minus(mr_scene_t *s, int x, int y, int w, int h, int who)
{
    lv_obj_t *b = mr_btn(s->obj, x, y, w, h, NULL, 0x26262A, minus_cb, (void *)(intptr_t)who);
    lv_obj_set_style_bg_opa(b, 215, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x5A5A60), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    /* the sign is a bar, not a glyph: U+2212 is not in the fonts */
    lv_obj_t *bar = lv_obj_create(b);
    mr_plain(bar);
    lv_obj_set_size(bar, 22, 4);
    lv_obj_set_style_radius(bar, 2, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_center(bar);
    return b;
}

/* --- the bar -------------------------------------------------------------------------- */

static mr_img_t s_undo_img;     /* the curved arrow, drawn once */

static void undo_img_make(void)
{
    if (s_undo_img.px || !mr_img_new(&s_undo_img, 30, 26)) return;
    /* an arc from the right going over the top to the left, the head down */
    float cx = 16, cy = 15, r = 9;
    float px = 0, py = 0;
    for (int i = 0; i <= 14; i++) {
        float a = (-20.0f - 180.0f * (float)i / 14.0f) * 3.14159265f / 180.0f;
        float x = cx + r * cosf(a), y = cy + r * sinf(a);
        if (i) mr_img_capsule(&s_undo_img, px, py, x, y, 1.6f, 0xFFFFFF, 1);
        px = x;
        py = y;
    }
    float tx = cx - r, ty = cy + 1;
    mr_img_capsule(&s_undo_img, tx, ty + 2, tx - 5, ty - 4, 1.6f, 0xFFFFFF, 1);
    mr_img_capsule(&s_undo_img, tx, ty + 2, tx + 6, ty - 3, 1.6f, 0xFFFFFF, 1);
}

static void undo_cb(lv_event_t *e)
{
    (void)e;
    do_undo();
}

static void menu_show(void);
static void menu_cb(lv_event_t *e)
{
    (void)e;
    menu_show();
}

static void bar_make(void)
{
    mr_app_t *A = mr_A;
    A->bar = lv_obj_create(A->root);
    mr_plain(A->bar);
    lv_obj_set_pos(A->bar, 0, 0);
    lv_obj_set_size(A->bar, MR_W, MR_BAR);
    lv_obj_set_style_bg_color(A->bar, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(A->bar, 150, 0);

    undo_img_make();
    A->bar_undo = mr_btn(A->bar, 6, 0, 60, MR_BAR, NULL, 0x2C2C2E, undo_cb, NULL);
    lv_obj_t *im = mr_img_obj(A->bar_undo, &s_undo_img);
    lv_obj_center(im);

    lv_obj_t *menu = mr_btn(A->bar, MR_W - 66, 0, 60, MR_BAR, "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", 0x2C2C2E,
                            menu_cb, NULL);
    (void)menu;

    A->bar_title = mr_label(A->bar, aos_font_small, 0xD8D8DC, "");
    lv_obj_set_size(A->bar_title, MR_W - 150, 20);
    lv_obj_set_style_text_align(A->bar_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(A->bar_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(A->bar_title, LV_ALIGN_CENTER, 0, 0);
}

static void bar_refresh(void)
{
    mr_app_t *A = mr_A;
    if (A->mode < 0 || !A->bar) return;
    mr_mode_t *m = &A->book->m[A->mode];
    char t[64];
    const char *name = mr_mode_name(A->mode);
    switch (A->mode) {
    case MR_TRUCO:
        snprintf(t, sizeof t, _("%s · a %d"), name, (int)m->target);
        break;
    case MR_POROTOS:
        if (m->target > 0) snprintf(t, sizeof t, _("%s · a %d"), name, (int)m->target);
        else snprintf(t, sizeof t, "%s", name);
        break;
    case MR_TENIS:
    case MR_PADEL:
        if (m->s.winner >= 0) snprintf(t, sizeof t, "%s · %s", name, _("terminado"));
        else if (mr_tiebreak(&m->s)) snprintf(t, sizeof t, "%s · %s", name, _("tie-break"));
        else if (m->golden && m->s.pts[0] == 3 && m->s.pts[1] == 3)
            snprintf(t, sizeof t, "%s · %s", name, _("punto de oro"));
        else snprintf(t, sizeof t, _("%s · set %d"), name, m->s.ndone + 1);
        break;
    default: snprintf(t, sizeof t, "%s", name); break;
    }
    lv_label_set_text(A->bar_title, t);
    lv_obj_set_style_opa(A->bar_undo, m->nundo ? LV_OPA_COVER : 90, 0);
}

/* --- the sheets ------------------------------------------------------------------------ */

static lv_obj_t *sheet_new(lv_opa_t opa)
{
    mr_app_t *A = mr_A;
    sheet_close();
    lv_obj_t *s = lv_obj_create(A->root);
    lv_obj_remove_style_all(s);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);     /* nothing goes through to the scene */
    lv_obj_set_pos(s, 0, 0);
    lv_obj_set_size(s, MR_W, A->h);
    lv_obj_set_style_bg_color(s, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s, opa, 0);
    A->sheet = s;
    return s;
}

static void sheet_close(void)
{
    mr_app_t *A = mr_A;
    if (A->sheet) lv_obj_delete(A->sheet);
    A->sheet = NULL;
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    sheet_close();
}

/* the menu: the options of this scorekeeper, then what can be done */

enum { OPT_TARGET_TRUCO, OPT_NP, OPT_TARGET_POR, OPT_BEST, OPT_GOLDEN };
enum { ACT_NEW, ACT_WINS, ACT_SERVE, ACT_SOUND, ACT_LIST };

static void option_set(int opt, int v)
{
    mr_app_t *A = mr_A;
    mr_mode_t *m = &A->book->m[A->mode];
    switch (opt) {
    case OPT_TARGET_TRUCO:
    case OPT_TARGET_POR: m->target = (int16_t)v; break;
    case OPT_NP: m->np = (uint8_t)v; break;
    case OPT_BEST: m->best = (uint8_t)v; break;
    case OPT_GOLDEN: m->golden = (uint8_t)v; break;
    default: break;
    }
    mr_rejudge(m, A->mode);
    save_soon();
    /* the layout may have changed (players, squares): the scene again */
    int mode = A->mode;
    mode_open(mode);
    menu_show();
}

static void opt_cb(lv_event_t *e)
{
    intptr_t k = (intptr_t)lv_event_get_user_data(e);
    option_set((int)(k >> 16), (int)(int16_t)(k & 0xFFFF));
}

static void seg_row(lv_obj_t *p, int y, const char *label, int opt, const int *vals, const char *const *txt,
                    int n, int cur)
{
    lv_obj_t *l = mr_label(p, aos_font_small, 0xA8A8AE, label);
    lv_obj_set_width(l, 116);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(l, 14, y + 6);
    int x0 = 132, w = (MR_W - 14 - x0 - (n - 1) * 6) / n;
    for (int i = 0; i < n; i++) {
        bool on = vals[i] == cur;
        intptr_t k = ((intptr_t)opt << 16) | (uint16_t)vals[i];
        lv_obj_t *b = mr_btn(p, x0 + i * (w + 6), y, w, 46, NULL, on ? 0x0A84FF : 0x2C2C2E, on ? NULL : opt_cb,
                             (void *)k);
        bool small = strlen(txt[i]) > 5;
        lv_obj_t *t = mr_label(b, small ? aos_font_small : aos_font_body, 0xFFFFFF, txt[i]);
        lv_obj_set_width(t, w - 8);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_center(t);
    }
}

static void act_cb(lv_event_t *e)
{
    mr_app_t *A = mr_A;
    int act = (int)(intptr_t)lv_event_get_user_data(e);
    mr_mode_t *m = &A->book->m[A->mode];
    int wb = m->s.winner;
    switch (act) {
    case ACT_NEW:
    case ACT_WINS:
        sheet_close();
        if (mr_new_game(m, A->mode, act == ACT_WINS)) changed(wb, MR_SND_UNDO);
        break;
    case ACT_SERVE:
        sheet_close();
        if (mr_swap_server(m)) changed(wb, MR_SND_UP);
        break;
    case ACT_SOUND:
        A->sound = !A->sound;
        aos_hal_pref_set_i32("mr_sound", A->sound);
        mr_snd(MR_SND_UP);
        menu_show();
        break;
    case ACT_LIST:
        sheet_close();
        list_show();
        break;
    default: break;
    }
}

static void menu_show(void)
{
    mr_app_t *A = mr_A;
    if (A->mode < 0) return;
    mr_mode_t *m = &A->book->m[A->mode];
    lv_obj_t *s = sheet_new(LV_OPA_COVER);

    lv_obj_t *t = mr_label(s, aos_font_body, 0xFFFFFF, mr_mode_name(A->mode));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 9);
    lv_obj_t *x = mr_btn(s, MR_W - 66, 0, 60, MR_BAR, LV_SYMBOL_CLOSE, 0x2C2C2E, close_cb, NULL);
    (void)x;

    int y = 52;
    if (A->mode == MR_TRUCO) {
        static const int V[] = { 15, 30 };
        const char *T[] = { "15", "30" };
        seg_row(s, y, _("Partida a"), OPT_TARGET_TRUCO, V, T, 2, m->target);
        y += 56;
    } else if (A->mode == MR_POROTOS) {
        static const int V[] = { 2, 3, 4 };
        const char *T[] = { "2", "3", "4" };
        seg_row(s, y, _("Jugadores"), OPT_NP, V, T, 3, m->np);
        y += 56;
        static const int V2[] = { 15, 30, 40, 0 };
        const char *T2[] = { "15", "30", "40", _("sin") };
        seg_row(s, y, _("Partida a"), OPT_TARGET_POR, V2, T2, 4, m->target);
        y += 56;
    } else if (mr_is_tennis(A->mode)) {
        static const int V[] = { 1, 3, 5 };
        const char *T[] = { "1", "3", "5" };
        seg_row(s, y, _("Al mejor de (sets)"), OPT_BEST, V, T, 3, m->best);
        y += 56;
        static const int V2[] = { 0, 1 };
        const char *T2[] = { _("ventaja"), _("punto de oro") };
        seg_row(s, y, _("En 40 iguales"), OPT_GOLDEN, V2, T2, 2, m->golden);
        y += 56;
    }
    y += 8;

    int acts[5], na = 0;
    acts[na++] = ACT_NEW;
    if (mr_is_tennis(A->mode)) acts[na++] = ACT_SERVE;
    if (A->mode != MR_CONTADOR) acts[na++] = ACT_WINS;
    acts[na++] = ACT_SOUND;
    acts[na++] = ACT_LIST;
    for (int i = 0; i < na; i++) {
        const char *txt = "";
        switch (acts[i]) {
        case ACT_NEW: txt = A->mode == MR_CONTADOR ? _("Poner en cero") : _("Partida nueva"); break;
        case ACT_WINS: txt = _("Borrar todo"); break;
        case ACT_SERVE: txt = _("Cambiar saque"); break;
        case ACT_SOUND: txt = A->sound ? _("Sonido: sí") : _("Sonido: no"); break;
        default: txt = _("Marcadores"); break;
        }
        int col = i & 1, row = i / 2;
        bool wide = (na & 1) && i == na - 1;
        int w = wide ? MR_W - 28 : (MR_W - 28 - 8) / 2;
        lv_obj_t *b = mr_btn(s, 14 + col * ((MR_W - 28 - 8) / 2 + 8), y + row * 56, w, 48, NULL,
                             acts[i] == ACT_LIST ? 0x1C3A5E : 0x2C2C2E, act_cb, (void *)(intptr_t)acts[i]);
        lv_obj_t *l = mr_label(b, aos_font_small, 0xFFFFFF, txt);
        lv_obj_set_width(l, w - 10);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_center(l);
    }

    /* the games won so far, where they count */
    if (A->mode != MR_CONTADOR) {
        char buf[64];
        int n = 0;
        n += snprintf(buf + n, sizeof buf - n, "%s ", _("Ganadas:"));
        for (int i = 0; i < m->np && n < (int)sizeof buf - 8; i++)
            n += snprintf(buf + n, sizeof buf - n, i ? " - %d" : "%d", m->s.wins[i]);
        lv_obj_t *w = mr_label(s, aos_font_small, 0x8E8E93, buf);
        lv_obj_align(w, LV_ALIGN_TOP_MID, 0, MR_TOUCH_BOT + 10);
    }
}

/* the winner */

static void win_undo_cb(lv_event_t *e)
{
    (void)e;
    sheet_close();
    do_undo();
}

static void win_new_cb(lv_event_t *e)
{
    (void)e;
    mr_app_t *A = mr_A;
    sheet_close();
    mr_mode_t *m = &A->book->m[A->mode];
    if (mr_new_game(m, A->mode, false)) changed(m->s.winner, MR_SND_UNDO);
}

static void winner_show(void)
{
    mr_app_t *A = mr_A;
    mr_mode_t *m = &A->book->m[A->mode];
    int w = m->s.winner;
    if (w < 0) return;
    lv_obj_t *s = sheet_new(236);

    lv_obj_t *t = mr_label(s, aos_font_body, 0xA8A8AE, _("Ganó la partida"));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 70);
    lv_obj_t *n = mr_label(s, aos_font_title, mr_player_color(A->mode, w), mr_player_name(A->mode, m->np, w));
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 100);

    char buf[64];
    int k = 0;
    if (mr_is_tennis(A->mode)) {
        for (int i = 0; i < m->s.ndone && k < (int)sizeof buf - 8; i++)
            k += snprintf(buf + k, sizeof buf - k, i ? "   %d-%d" : "%d-%d", m->s.done[i][0], m->s.done[i][1]);
    } else {
        for (int i = 0; i < m->np && k < (int)sizeof buf - 8; i++)
            k += snprintf(buf + k, sizeof buf - k, i ? " - %d" : "%d", m->s.pts[i]);
    }
    lv_obj_t *sc = mr_label(s, aos_font_title, 0xFFFFFF, buf);
    lv_obj_align(sc, LV_ALIGN_TOP_MID, 0, 150);

    k = snprintf(buf, sizeof buf, "%s ", _("Ganadas:"));
    for (int i = 0; i < m->np && k < (int)sizeof buf - 8; i++)
        k += snprintf(buf + k, sizeof buf - k, i ? " - %d" : "%d", m->s.wins[i]);
    lv_obj_t *wl = mr_label(s, aos_font_small, 0x8E8E93, buf);
    lv_obj_align(wl, LV_ALIGN_TOP_MID, 0, 196);

    int bw = (MR_W - 28 - 10) / 2;
    lv_obj_t *u = mr_btn(s, 14, 286, bw, 56, NULL, 0x2C2C2E, win_undo_cb, NULL);
    lv_obj_t *ul = mr_label(u, aos_font_body, 0xFFFFFF, _("Deshacer"));
    lv_obj_center(ul);
    lv_obj_t *r = mr_btn(s, 14 + bw + 10, 286, bw, 56, NULL, 0x0A84FF, win_new_cb, NULL);
    lv_obj_t *rl = mr_label(r, aos_font_body, 0xFFFFFF, _("Revancha"));
    lv_obj_center(rl);
}

/* --- the scenes --------------------------------------------------------------------- */

static const mr_scene_ops_t *const OPS[MR_NMODES] = {
    &mr_fosforos_ops, &mr_porotos_ops, &mr_tenis_ops, &mr_tenis_ops, &mr_contador_ops,
};

static void scene_close(void)
{
    mr_app_t *A = mr_A;
    if (A->scene_on) {
        if (A->scene.ops->free) A->scene.ops->free(&A->scene);
        lv_obj_delete(A->scene.obj);
        memset(&A->scene, 0, sizeof A->scene);
        A->scene_on = false;
    }
    if (A->bar) lv_obj_delete(A->bar);
    A->bar = NULL;
    A->anim = false;
}

static void list_close(void)
{
    mr_app_t *A = mr_A;
    if (A->list) lv_obj_delete(A->list);
    A->list = NULL;
}

static void mode_open(int mode)
{
    mr_app_t *A = mr_A;
    sheet_close();
    list_close();
    scene_close();
    A->mode = mode;
    aos_hal_pref_set_i32("mr_open", mode);
    lv_obj_remove_flag(A->cv.obj, LV_OBJ_FLAG_HIDDEN);

    mr_scene_t *s = &A->scene;
    memset(s, 0, sizeof *s);
    s->ops = OPS[mode];
    s->mode = mode;
    s->m = &A->book->m[mode];
    s->cv = &A->cv;
    s->h = A->h;
    s->obj = lv_obj_create(A->root);
    mr_plain(s->obj);
    lv_obj_set_pos(s->obj, 0, 0);
    lv_obj_set_size(s->obj, MR_W, A->h);
    uint32_t t0 = mr_ms();
    s->ops->build(s);
    A->scene_on = true;
    s->ops->sync(s, false);
    mr_cv_all(&A->cv);
    aos_hal_log("marcador", "%s built in %u ms", MODE_NAMES[mode], (unsigned)(mr_ms() - t0));
    bar_make();
    bar_refresh();
}

/* --- the list ------------------------------------------------------------------------ */

static void row_cb(lv_event_t *e)
{
    mode_open((int)(intptr_t)lv_event_get_user_data(e));
}

static void summary(int mode, char *big, size_t nb, char *sub, size_t ns)
{
    const mr_mode_t *m = &mr_A->book->m[mode];
    big[0] = sub[0] = 0;
    switch (mode) {
    case MR_CONTADOR: snprintf(big, nb, "%04d", m->s.pts[0]); break;
    case MR_TENIS:
    case MR_PADEL:
        snprintf(big, nb, "%d-%d", m->s.games[0], m->s.games[1]);
        if (m->s.winner >= 0) snprintf(sub, ns, "%s %d-%d", _("sets"), m->s.sets[0], m->s.sets[1]);
        else
            snprintf(sub, ns, "%s-%s  %s %d-%d", mr_tennis_pts(m, 0), mr_tennis_pts(m, 1), _("sets"), m->s.sets[0],
                     m->s.sets[1]);
        break;
    default: {
        int k = 0;
        for (int i = 0; i < m->np && k < (int)nb - 6; i++)
            k += snprintf(big + k, nb - k, i ? "-%d" : "%d", m->s.pts[i]);
        break;
    }
    }
    if (!sub[0]) snprintf(sub, ns, "%s", _(MODE_SUBS[mode]));
}

static void list_show(void)
{
    mr_app_t *A = mr_A;
    sheet_close();
    scene_close();
    list_close();
    A->mode = -1;
    aos_hal_pref_set_i32("mr_open", -1);
    lv_obj_add_flag(A->cv.obj, LV_OBJ_FLAG_HIDDEN);

    A->list = lv_obj_create(A->root);
    mr_plain(A->list);
    lv_obj_set_pos(A->list, 0, 0);
    lv_obj_set_size(A->list, MR_W, A->h);
    lv_obj_set_style_bg_color(A->list, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(A->list, LV_OPA_COVER, 0);

    const int rh = 62, gap = 6, y0 = 10;
    for (int i = 0; i < MR_NMODES; i++) {
        int y = y0 + i * (rh + gap);
        lv_obj_t *r = mr_btn(A->list, 10, y, MR_W - 20, rh, NULL, 0x1C1C1E, row_cb, (void *)(intptr_t)i);
        lv_obj_set_style_radius(r, 16, 0);
        if (A->thumbs[i].px) {
            lv_obj_t *im = mr_img_obj(r, &A->thumbs[i]);
            lv_obj_align(im, LV_ALIGN_LEFT_MID, 6, 0);
        }
        char big[24], sub[48];
        summary(i, big, sizeof big, sub, sizeof sub);
        lv_obj_t *n = mr_label(r, aos_font_body, 0xFFFFFF, mr_mode_name(i));
        lv_obj_set_pos(n, 66, 7);
        lv_obj_t *sl = mr_label(r, aos_font_small, 0x8E8E93, sub);
        lv_obj_set_pos(sl, 66, 33);
        lv_obj_set_size(sl, 180, 20);
        lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_t *b = mr_label(r, aos_font_title, 0xFFFFFF, big);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, -12, 0);
    }
}

/* --- the clock ---------------------------------------------------------------------- */

static void timer_cb(lv_timer_t *t)
{
    mr_app_t *A = (mr_app_t *)lv_timer_get_user_data(t);
    uint32_t now = mr_ms();
    if (A->anim && A->scene_on && A->scene.ops->frame) A->anim = A->scene.ops->frame(&A->scene, mr_ams());
    else A->anim = false;
    if (A->save_due && (int32_t)(now - A->save_due) >= 0) save_now();
    if (!A->anim && !A->save_due) lv_timer_pause(t);
}

/* --- development switches (the simulator only: getenv is NULL on the board) ---- */

static const char *env(const char *k)
{
    const char *v = getenv(k);
    return (v && v[0]) ? v : NULL;
}

/* MR_PLAY="0*5,1,m0,u,n": taps for a player (times n), m<who> takes one off,
 * u undoes, n is a new game; played on the open scorekeeper before it shows */
static void dev_play(int mode, const char *p)
{
    mr_mode_t *m = &mr_A->book->m[mode];
    while (p && *p) {
        int times = 1, who = -1;
        char op = *p;
        if (op >= '0' && op <= '3') who = op - '0';
        else if (op == 'm' && p[1] >= '0' && p[1] <= '3') who = *++p - '0';
        const char *star = p + 1;
        if (*star == '*') times = atoi(star + 1);
        for (int k = 0; k < times; k++) {
            if (op == 'u') mr_undo(m);
            else if (op == 'n') mr_new_game(m, mode, false);
            else if (op == 'm') mr_add(m, mode, who, -1);
            else if (who >= 0) {
                if (mr_is_tennis(mode)) mr_point(m, who);
                else mr_add(m, mode, who, 1);
            }
        }
        p = strchr(p, ',');
        if (p) p++;
    }
}

/* --- life cycle --------------------------------------------------------------------- */

static void *mr_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    mr_app_t *A = (mr_app_t *)mr_alloc(sizeof *A);
    if (!A) return NULL;
    A->book = (mr_book_t *)mr_alloc(sizeof *A->book);
    if (!A->book) {
        mr_free(A);
        return NULL;
    }
    mr_A = A;
    A->root = root;
    A->mode = -1;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_update_layout(root);
    A->h = lv_obj_get_height(root);
    if (A->h < 300) A->h = 418;

    bool fresh = env("MR_FRESH") != NULL;
    if (env("MR_SLOW")) A->slow = atoi(env("MR_SLOW"));
    if (fresh || !mr_book_load(A->book)) mr_book_defaults(A->book);

    int32_t v = 1;
    aos_hal_pref_get_i32("mr_sound", &v);
    A->sound = v != 0;
    int32_t open = -1;
    aos_hal_pref_get_i32("mr_open", &open);

    if (!mr_cv_init(&A->cv, root, MR_W, A->h)) {
        mr_free(A->book);
        mr_free(A);
        mr_A = NULL;
        return NULL;
    }
    lv_obj_add_flag(A->cv.obj, LV_OBJ_FLAG_HIDDEN);

    mr_thumb_truco(&A->thumbs[MR_TRUCO]);
    mr_thumb_porotos(&A->thumbs[MR_POROTOS]);
    mr_thumb_tenis(&A->thumbs[MR_TENIS], false);
    mr_thumb_tenis(&A->thumbs[MR_PADEL], true);
    mr_thumb_contador(&A->thumbs[MR_CONTADOR]);

    A->timer = lv_timer_create(timer_cb, MR_FRAME_MS, A);
    lv_timer_pause(A->timer);

    const char *e = env("MR_MODE");
    if (e) open = atoi(e);
    if (open >= 0 && open < MR_NMODES) {
        mr_mode_t *m = &A->book->m[open];
        if ((e = env("MR_NP")) && open == MR_POROTOS) m->np = (uint8_t)atoi(e);
        if ((e = env("MR_TARGET"))) m->target = (int16_t)atoi(e);
        if ((e = env("MR_BEST"))) m->best = (uint8_t)atoi(e);
        if ((e = env("MR_GOLDEN"))) m->golden = (uint8_t)atoi(e);
        mr_rejudge(m, open);
        if ((e = env("MR_PLAY"))) {
            dev_play(open, e);
            A->save_due = 1;
            save_now();
        }
        mode_open(open);
        if (env("MR_MENU")) menu_show();
        else if (env("MR_WIN")) winner_show();
    } else {
        list_show();
    }
    return A;
}

static void mr_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    mr_app_t *A = (mr_app_t *)inst;
    if (!A) return;
    save_now();
    if (A->timer) lv_timer_delete(A->timer);
    A->timer = NULL;
    lv_obj_clean(A->root);
    if (A->scene_on && A->scene.ops->free) A->scene.ops->free(&A->scene);
    A->scene_on = false;
    for (int i = 0; i < MR_NMODES; i++) mr_img_free(&A->thumbs[i]);
    mr_img_free(&s_undo_img);
    mr_cv_done(&A->cv);
    mr_glyphs_free();
    mr_free(A->book);
    mr_free(A);
    mr_A = NULL;
}

static void mr_hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    save_now();
}

static bool mr_back(aos_app_t *self, void *inst)
{
    (void)self;
    mr_app_t *A = (mr_app_t *)inst;
    if (!A) return false;
    if (A->sheet) {
        sheet_close();
        return true;
    }
    if (A->mode >= 0) {
        list_show();
        return true;
    }
    return false;
}

/* The side button counts on the tally counter, as the real one's plunger;
 * a long press is left to the system (the watch face). Anywhere else it is
 * the usual back. */
static bool mr_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    mr_app_t *A = (mr_app_t *)inst;
    if (!A || A->mode != MR_CONTADOR || A->sheet) return false;
    if (action == AOS_BUTTON_PRESS) return true;
    if (action == AOS_BUTTON_CLICK) {
        if (aos_hal_display_state() != AOS_DISPLAY_ACTIVE) {
            aos_hal_activity();      /* a dark screen is woken, not counted */
            return true;
        }
        aos_hal_activity();
        do_tap(0);
        return true;
    }
    return false;
}

/* The icon: a square of five matches, the fifth across, heads red. */
static const uint8_t MR_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -20, 0, 7, 46, 3, AIC_C_LIT(0xF2D9A6), 255),     /* left   */
    AIC_RECT(AIC_CENTER, -20, -21, 10, 9, AIC_CIRCLE, AIC_C_LIT(0xE04A2F), 255),
    AIC_RECT(AIC_CENTER, 0, -20, 46, 7, 3, AIC_C_LIT(0xF2D9A6), 255),     /* top    */
    AIC_RECT(AIC_CENTER, 21, -20, 9, 10, AIC_CIRCLE, AIC_C_LIT(0xE04A2F), 255),
    AIC_RECT(AIC_CENTER, 20, 0, 7, 46, 3, AIC_C_LIT(0xF2D9A6), 255),      /* right  */
    AIC_RECT(AIC_CENTER, 20, 21, 10, 9, AIC_CIRCLE, AIC_C_LIT(0xE04A2F), 255),
    AIC_RECT(AIC_CENTER, 0, 20, 46, 7, 3, AIC_C_LIT(0xF2D9A6), 255),      /* bottom */
    AIC_RECT(AIC_CENTER, -21, 20, 9, 10, AIC_CIRCLE, AIC_C_LIT(0xE04A2F), 255),
    AIC_RECT(AIC_CENTER, -1, 0, 7, 54, 3, AIC_C_TEXT, 255),               /* across */
    AIC_ROT(450),
    AIC_END
};

static bool mr_init(aos_app_t *app)
{
    app->desc.id       = "aos.marcador";     /* before the icon: it is keyed by id */
    app->desc.name     = "Marcador";
    app->desc.icon     = "15";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x1F7A45;
    app->desc.color_b  = 0x0B3A1F;
    app->desc.order    = 82;
    app->desc.flags    = AOS_APP_FLAG_NONE;
    aos_icon_set_ops(app, MR_ICON, sizeof MR_ICON);

    app->create  = mr_create;
    app->destroy = mr_destroy;
    app->hide    = mr_hide;
    app->back    = mr_back;
    app->button  = mr_button;
    return true;
}

AOS_APP_ENTRY(mr_init);
