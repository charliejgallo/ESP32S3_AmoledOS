/*
 * MILA KART - the screens: the title, who drives, which circuit, the cup, the
 * settings, the pause, the results and the podium. LVGL panels over a still
 * frame (the canvas, milakart.c), made anew each time.
 */
#include "kt_app.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <string.h>

#define ACCENT 0xF0703C
#define PANEL  0x0E3048
#define BTN    0x1E5474
#define BTN_ON 0x2A6E94
#define DARK   0x17405A
#define DIM    0xA6CBDC
#define GOLD   0xFFD23A
#define CYAN   0x9CF4FF
#define M      20                       /* the margin at the sides */
#define FULL   (AOS_SCREEN_W - 2 * M)
#define HALF   ((FULL - 8) / 2)

/* --------------------------------------------------------------------------
 * Pieces
 * -------------------------------------------------------------------------- */
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t rgb, int opa, int radius)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, x, y);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_bg_color(p, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(p, (lv_opa_t)opa, 0);
    lv_obj_set_style_radius(p, radius, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return p;
}

static lv_obj_t *label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t rgb, int x, int y, int w, lv_text_align_t al)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    lv_obj_set_style_text_align(l, al, 0);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    return l;
}
#define LEFT   LV_TEXT_ALIGN_LEFT
#define CENTER LV_TEXT_ALIGN_CENTER
#define RIGHT  LV_TEXT_ALIGN_RIGHT

/* one line, whatever its length */
static lv_obj_t *line(lv_obj_t *l)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, 0)));
    return l;
}

/* the largest of the letters that the text fits with */
static const lv_font_t *fit(const char *txt, int w, bool big)
{
    const lv_font_t *f[3] = { big ? aos_font_title : aos_font_body, aos_font_body, aos_font_small };
    for (int i = 0; i < 2; i++) {
        lv_point_t s;
        lv_text_get_size(&s, txt, f[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (s.x <= w) return f[i];
    }
    return f[2];
}

static lv_obj_t *button(lv_obj_t *parent, const char *txt, int x, int y, int w, int h, uint32_t rgb, lv_event_cb_t cb, app_t *a, int n)
{
    lv_obj_t *b = box(parent, x, y, w, h, rgb, LV_OPA_COVER, h / 2 < 18 ? h / 2 : 18);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_set_user_data(b, (void *)(intptr_t)n);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, a);
    if (txt[0]) {
        const lv_font_t *f = fit(txt, w - 16, h >= 56 && w > 200);
        line(label(b, txt, f, 0xFFFFFF, 6, (h - lv_font_get_line_height(f)) / 2, w - 12, CENTER));
    }
    return b;
}

static void chosen(lv_obj_t *b, bool on)
{
    lv_obj_set_style_outline_width(b, on ? 3 : 0, 0);
    lv_obj_set_style_outline_color(b, lv_color_hex(GOLD), 0);
}

static lv_obj_t *dot(lv_obj_t *parent, uint32_t rgb, int x, int y, int size) { return box(parent, x, y, size, size, rgb, LV_OPA_COVER, size / 2); }

static void clock_txt(char *b, size_t n, float t)
{
    unsigned c = (unsigned)(t * 100);
    if (t > 0) snprintf(b, n, "%u:%02u.%02u", (c / 6000) % 100, (c / 100) % 60, c % 100);
    else snprintf(b, n, "-:--.--");
}

static const char *diff_name(int d) { return d == KD_EASY ? _("Fácil") : d == KD_HARD ? _("Difícil") : _("Normal"); }

static const char *medal_name(int m)
{
    return m == KS_GOLD ? _("Copa de oro") : m == KS_SILVER ? _("Copa de plata") : m == KS_BRONZE ? _("Copa de bronce") : _("Sin copa todavía");
}
static uint32_t medal_rgb(int m) { return m == KS_GOLD ? GOLD : m == KS_SILVER ? 0xDCE6F0 : m == KS_BRONZE ? 0xE8955A : 0x4A6A7C; }

/* a circuit's outline */
static void map_of(app_t *a, lv_obj_t *parent, int world, int x, int y, int size, int thick)
{
    enum { N = sizeof a->map[0] / sizeof a->map[0][0] - 1 };
    float p[N][2];
    kt_track_shape(world, p, N);
    for (int i = 0; i <= N; i++) {
        a->map[world][i].x = (lv_value_precise_t)(p[i % N][0] * (float)size);
        a->map[world][i].y = (lv_value_precise_t)(p[i % N][1] * (float)size);
    }
    lv_obj_t *l = lv_line_create(parent);
    lv_line_set_points(l, a->map[world], N + 1);
    lv_obj_set_size(l, size + thick, size + thick);
    lv_obj_set_style_line_width(l, thick, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(l, x, y);
}

static void back_cb(lv_event_t *e);
static void title(app_t *a, const char *txt)
{
    lv_obj_t *b = button(a->ui, "", M, 24, 48, 44, DARK, back_cb, a, 0);
    label(b, LV_SYMBOL_LEFT, aos_font_body, 0xFFFFFF, 0, 10, 48, CENTER);
    const lv_font_t *f = fit(txt, 240, true);
    line(label(a->ui, txt, f, 0xFFFFFF, 80, 46 - lv_font_get_line_height(f) / 2, 250, LEFT));
}

/* --------------------------------------------------------------------------
 * What the buttons do
 * -------------------------------------------------------------------------- */
/* the app, if it is listening; NULL while something is being made */
static app_t *pressed(lv_event_t *e, int *n)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    if (kta_busy(a)) return NULL;
    kz_cue(KZ_CLICK);
    if (n) *n = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target_obj(e));
    return a;
}
#define PRESSED(a, n) int n = 0; app_t *a = pressed(e, &n); if (!a) return; (void)n

static void open_who(app_t *a)
{
    a->pose_n = 1;
    a->pose_who[0] = a->save.who;
    kta_pose(a, KN_WHO);
}

static void mode_cb(lv_event_t *e)
{
    PRESSED(a, m);
    if (m == KM_LINK && !ktl_available(a)) {
        aos_ui_toast(_("Primero emparejá los relojes en Ajustes, Enlace"), 3500);
        return;
    }
    kta_mode(a, m);
    if (m == KM_WATCH) kta_play(a);
    else open_who(a);
}
static void who_cb(lv_event_t *e)
{
    PRESSED(a, d);
    a->save.who = (uint8_t)((a->save.who + KC_COUNT + d) % KC_COUNT);
    open_who(a);
}
static void who_ok_cb(lv_event_t *e)
{
    PRESSED(a, n);
    ktn_show(a, a->mode == KM_CUP ? KN_CUP : KN_WORLD);
}
static void begin(app_t *a)
{
    a->save.world = (uint8_t)a->world;
    kts_store(&a->save);
    if (a->mode == KM_LINK) ktl_begin(a);
    else kta_play(a);
}
static void begin_cb(lv_event_t *e)
{
    PRESSED(a, n);
    begin(a);
}
static void world_cb(lv_event_t *e)
{
    PRESSED(a, w);
    a->world = w;
    ktn_show(a, KN_WORLD);
}
static void diff_cb(lv_event_t *e)
{
    PRESSED(a, d);
    a->save.diff = (uint8_t)d;
    ktn_show(a, a->screen);
}
static void again_cb(lv_event_t *e)
{
    PRESSED(a, n);
    if (a->mode == KM_LINK) ktl_begin(a);
    else kta_play(a);
}
static void next_cb(lv_event_t *e)
{
    PRESSED(a, n);
    kta_next(a);
}
static void resume_cb(lv_event_t *e)
{
    PRESSED(a, n);
    if (n) kta_center(a);
    kta_resume(a);
}
static void menu_cb(lv_event_t *e)
{
    PRESSED(a, n);
    kta_to_menu(a);
}
static void back_cb(lv_event_t *e)
{
    PRESSED(a, n);
    ktn_back(a);
}
static void circuit_cb(lv_event_t *e)
{
    PRESSED(a, n);
    kta_pose(a, KN_WORLD);
}
static void open_settings_cb(lv_event_t *e)
{
    PRESSED(a, n);
    ktn_show(a, KN_SETTINGS);
}
static void settings_cb(lv_event_t *e)
{
    PRESSED(a, n);
    switch (n) {
    case 0: a->control ^= 1; break;
    case 1: a->sens = (a->sens + 1) % 3; break;
    case 2: kta_sound(a, !a->snd_on); break;
    default: a->fps_on = !a->fps_on; break;
    }
    kta_prefs(a);
    ktn_show(a, KN_SETTINGS);
}

/* --------------------------------------------------------------------------
 * The screens
 * -------------------------------------------------------------------------- */
static void shade(app_t *a, int opa)
{
    lv_obj_set_style_bg_color(a->ui, lv_color_hex(PANEL), 0);
    lv_obj_set_style_bg_opa(a->ui, (lv_opa_t)opa, 0);
}

/* what goes over the picture, where nothing darkens it: with its shadow */
static void over(app_t *a, const char *txt, const lv_font_t *f, int y)
{
    static const int8_t D[4][2] = { { 2, 0 }, { -1, 1 }, { 1, 3 }, { 0, 0 } };
    for (int i = 0; i < 4; i++) label(a->ui, txt, f, i < 3 ? 0x10263A : 0xFFFFFF, M + D[i][0], y + D[i][1], FULL, CENTER);
}

static void build_load(app_t *a)
{
    shade(a, LV_OPA_COVER);
    label(a->ui, "Mila Kart", &aos_montserrat_48, 0xFFFFFF, 0, 120, AOS_SCREEN_W, CENTER);
    a->load_lbl = label(a->ui, a->failed ? _("No alcanza la memoria para armar la pista. Reiniciá el reloj y probá de nuevo.") : _("Armando la pista"), aos_font_body, DIM, 34, 206, AOS_SCREEN_W - 68, CENTER);
    if (a->failed) return;
    a->load_bar = lv_bar_create(a->ui);
    lv_obj_set_size(a->load_bar, 240, 12);
    lv_obj_set_pos(a->load_bar, (AOS_SCREEN_W - 240) / 2, 256);
    lv_obj_set_style_bg_color(a->load_bar, lv_color_hex(0x1E4E6C), 0);
    lv_obj_set_style_bg_opa(a->load_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(a->load_bar, lv_color_hex(0xFFB03A), LV_PART_INDICATOR);
    lv_bar_set_range(a->load_bar, 0, 100);
    lv_bar_set_value(a->load_bar, a->progress, LV_ANIM_OFF);
}

static void build_main(app_t *a)
{
    over(a, "Mila Kart", &aos_montserrat_48, 22);
    const char *T[5] = { _("Copa"), _("Carrera"), _("Contrarreloj"), _("Dos relojes"), _("Mirar") };
    static const uint8_t MODE[5] = { KM_CUP, KM_RACE, KM_TRIAL, KM_LINK, KM_WATCH };
    for (int i = 0; i < 6; i++) {
        int x = M + (i & 1) * (HALF + 8), y = 238 + (i >> 1) * 58;
        if (i < 5) button(a->ui, T[i], x, y, HALF, 52, i ? i < 4 ? BTN : DARK : ACCENT, mode_cb, a, MODE[i]);
        else button(a->ui, _("Ajustes"), x, y, HALF, 52, DARK, open_settings_cb, a, 0);
    }
}

/* Who drives: the five, one at a time, and what each one's kart is good at */
static void build_who(app_t *a)
{
    int me = a->save.who;
    title(a, "");
    over(a, _("¿Quién maneja?"), fit(_("¿Quién maneja?"), 210, false), 34);
    for (int i = -1; i <= 1; i += 2) {
        lv_obj_t *b = button(a->ui, "", i < 0 ? M : AOS_SCREEN_W - M - 50, 118, 50, 62, DARK, who_cb, a, i);
        lv_obj_set_style_bg_opa(b, LV_OPA_70, 0);
        label(b, i < 0 ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT, aos_font_title, 0xFFFFFF, 0, 15, 50, CENTER);
    }
    lv_obj_t *p = box(a->ui, M, 214, FULL, 136, PANEL, LV_OPA_80, 18);
    dot(p, kc_color[me], 14, 12, 16);
    line(label(p, _(kc_name[me]), aos_font_body, 0xFFFFFF, 40, 8, FULL - 60, LEFT));
    /* what it is good at, from the figures it drives with */
    const kc_ride_t *q = &kc_ride[me];
    const char *N[5] = { _("Velocidad"), _("Arranque"), _("Doblar"), _("Fuera de pista"), _("Peso") };
    const float V[5] = { (q->top - 0.97f) / 0.06f, (q->acc - 0.80f) / 0.42f, (q->turn - 0.90f) / 0.19f, (q->grass - 0.90f) / 0.32f, (q->mass - 0.60f) / 0.95f };
    for (int i = 0; i < 5; i++) {
        line(label(p, N[i], aos_font_small, DIM, 14, 34 + i * 19, 150, LEFT));
        box(p, 170, 40 + i * 19, 142, 8, 0x1E4E6C, LV_OPA_COVER, 4);
        box(p, 170, 40 + i * 19, 142 * kt_iclamp((int)(V[i] * 100), 8, 100) / 100, 8, 0xFFB03A, LV_OPA_COVER, 4);
    }
    button(a->ui, _("Elegir"), M, 358, FULL, 52, ACCENT, who_ok_cb, a, 0);
}

static void diff_row(app_t *a, int y)
{
    int w = (FULL - 16) / 3;
    for (int i = 0; i < KD_COUNT; i++) chosen(button(a->ui, diff_name(i), M + i * (w + 8), y, w, 44, i == a->save.diff ? BTN_ON : BTN, diff_cb, a, i), i == a->save.diff);
}

static void build_world(app_t *a)
{
    bool trial = a->mode == KM_TRIAL;
    char b[120], t[16];
    shade(a, LV_OPA_80);
    title(a, _("¿En qué pista?"));
    for (int i = 0; i < KW_WORLDS; i++) {
        lv_obj_t *c = button(a->ui, "", M + (i & 1) * (HALF + 8), 78 + (i >> 1) * 106, HALF, 98, kt_themes[i].card, world_cb, a, i);
        chosen(c, i == a->world);
        map_of(a, c, i, 10, 8, 46, 4);
        line(label(c, _(kt_themes[i].title), aos_font_body, 0xFFFFFF, 10, 68, HALF - 16, LEFT));
        clock_txt(t, sizeof t, trial ? a->save.total[i] : a->save.lap[i]);
        label(c, t, aos_font_small, 0xFFFFFF, 64, 30, HALF - 74, RIGHT);
        label(c, trial ? _("Récord") : _("Vuelta"), &aos_montserrat_14, 0xFFFFFF, 60, 12, HALF - 70, RIGHT);
    }
    if (!trial) {
        diff_row(a, 296);
    } else {
        snprintf(b, sizeof b, _("%d vueltas, sin rivales ni cápsulas. Tu mejor carrera corre al lado."), kt_themes[a->world].laps);
        label(a->ui, b, aos_font_small, DIM, M, 294, FULL, CENTER);
    }
    button(a->ui, a->mode == KM_LINK ? _("Buscar al otro reloj") : _("Correr"), M, 352, FULL, 58, ACCENT, begin_cb, a, 0);
}

static void build_cup(app_t *a)
{
    shade(a, LV_OPA_80);
    title(a, _("La copa"));
    label(a->ui, _("Cuatro carreras, una en cada mundo"), aos_font_small, DIM, M, 78, FULL, CENTER);
    for (int i = 0; i < KW_WORLDS; i++) {
        lv_obj_t *c = box(a->ui, M + (i & 1) * (HALF + 8), 104 + (i >> 1) * 72, HALF, 64, kt_themes[i].card, LV_OPA_COVER, 16);
        map_of(a, c, i, 8, 9, 42, 4);
        line(label(c, _(kt_themes[i].title), aos_font_small, 0xFFFFFF, 62, 23, HALF - 68, LEFT));
    }
    diff_row(a, 256);
    int m = a->save.cup[a->save.diff];
    dot(a->ui, medal_rgb(m), 60, 317, 20);
    line(label(a->ui, medal_name(m), aos_font_body, m ? medal_rgb(m) : DIM, 92, 315, 250, LEFT));
    button(a->ui, _("Largar"), M, 352, FULL, 58, ACCENT, begin_cb, a, 0);
}

static void build_settings(app_t *a)
{
    static const char *const SENS[3] = { N_("Suave"), N_("Media"), N_("Rápida") };
    shade(a, LV_OPA_80);
    title(a, _("Ajustes"));
    const char *N[4] = { _("Manejo"), _("Respuesta"), _("Sonido"), _("Cuadros por segundo") };
    const char *V[4] = { a->control == CT_TILT ? _("Inclinar") : _("Tocar"), _(SENS[a->sens]), a->snd_on ? _("sí") : _("no"), a->fps_on ? _("sí") : _("no") };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = button(a->ui, "", M, 82 + i * 58, FULL, 50, BTN, settings_cb, a, i);
        const lv_font_t *f = fit(N[i], 190, false);
        line(label(b, N[i], f, DIM, 14, 25 - lv_font_get_line_height(f) / 2, 196, LEFT));
        f = fit(V[i], 100, false);
        line(label(b, V[i], f, 0xFFFFFF, 210, 25 - lv_font_get_line_height(f) / 2, FULL - 224, RIGHT));
    }
    label(a->ui, _("El kart acelera solo. Un derrape largo calienta las gomas: al soltar, empuja. Frenando, el ovillo sale para atrás."), aos_font_small, DIM, M + 4, 320, FULL - 8, CENTER);
}

static void build_pause(app_t *a)
{
    shade(a, LV_OPA_50);
    over(a, _("Pausa"), aos_font_title, 60);
    int y = 114;
    button(a->ui, _("Seguir"), 44, y, AOS_SCREEN_W - 88, 62, ACCENT, resume_cb, a, 0);
    y += 72;
    if (a->control == CT_TILT && !a->demo) {
        button(a->ui, _("Centrar y seguir"), 44, y, AOS_SCREEN_W - 88, 54, BTN, resume_cb, a, 1);
        y += 64;
    }
    if (a->mode != KM_LINK) {
        button(a->ui, _("Empezar de nuevo"), 44, y, AOS_SCREEN_W - 88, 54, BTN, again_cb, a, 0);
        y += 64;
    }
    button(a->ui, _("Salir al menú"), 44, y, AOS_SCREEN_W - 88, 54, BTN, menu_cb, a, 0);
}

static void three(app_t *a, bool circuit)
{
    button(a->ui, _("Otra vez"), M, circuit ? 300 : 352, FULL, circuit ? 52 : 58, ACCENT, again_cb, a, 0);
    if (!circuit) return;
    button(a->ui, _("Otra pista"), M, 360, HALF, 50, BTN, circuit_cb, a, 0);
    button(a->ui, _("Menú"), M + HALF + 8, 360, HALF, 50, BTN, menu_cb, a, 0);
}

static void build_trial(app_t *a)
{
    int w = a->made;
    char b[120], t[16];
    label(a->ui, _(kt_themes[w].title), aos_font_title, 0xFFFFFF, M, 34, FULL, CENTER);
    clock_txt(t, sizeof t, a->res[0].t_end);
    label(a->ui, t, &aos_montserrat_48, a->new_total ? CYAN : 0xFFFFFF, 0, 92, AOS_SCREEN_W, CENTER);
    if (a->new_total) {
        snprintf(b, sizeof b, "%s", _("¡Récord! La próxima corrés contra esta carrera."));
    } else {
        clock_txt(t, sizeof t, a->save.total[w]);
        snprintf(b, sizeof b, _("El récord sigue en %s"), t);
    }
    label(a->ui, b, aos_font_body, a->new_total ? GOLD : 0xFFFFFF, M, 162, FULL, CENTER);
    clock_txt(t, sizeof t, a->res[0].t_best);
    snprintf(b, sizeof b, a->new_lap ? _("Tu mejor vuelta: %s, también récord") : _("Tu mejor vuelta: %s"), t);
    label(a->ui, b, aos_font_small, DIM, M, 234, FULL, CENTER);
    three(a, true);
}

static void places(app_t *a, int y0, int dy, bool times, bool pts)
{
    char b[24];
    for (int i = 0; i < KG_KARTS; i++) {
        const ka_res_t *k = &a->res[i];
        int y = y0 + (kt_iclamp(k->place, 1, KG_KARTS) - 1) * dy;
        uint32_t rgb = k->person ? GOLD : 0xFFFFFF;
        snprintf(b, sizeof b, "%d", k->place);
        label(a->ui, b, aos_font_title, k->place <= 3 ? medal_rgb(KS_GOLD + 1 - k->place) : 0xFFFFFF, M + 4, y, 26, LEFT);
        dot(a->ui, kc_color[k->who], M + 34, y + 7, 18);
        bool peer = i == 1 && a->mode == KM_LINK;
        const char *name = peer ? a->partner : _(kc_name[k->who]);
        const lv_font_t *f = fit(name, pts && times ? 88 : 140, false);
        line(label(a->ui, name, f, rgb, M + 58, y + 15 - lv_font_get_line_height(f) / 2, pts && times ? 88 : 140, LEFT));
        if (times) {
            int right = pts ? 262 : AOS_SCREEN_W - M - 4;
            if (k->done) {
                clock_txt(b, sizeof b, k->t_end);
                label(a->ui, b, aos_font_body, 0xFFFFFF, right - 100, y + 4, 100, RIGHT);
            } else {
                line(label(a->ui, _("en carrera"), aos_font_small, DIM, right - 100, y + 6, 100, RIGHT));
            }
        }
        if (pts) {
            snprintf(b, sizeof b, _("%d pts"), a->cup_pts[i]);
            label(a->ui, b, aos_font_body, rgb, AOS_SCREEN_W - M - 84, y + 4, 80, RIGHT);
        }
    }
}

static void build_result(app_t *a)
{
    shade(a, LV_OPA_80);
    if (a->mode == KM_TRIAL) {
        build_trial(a);
        return;
    }
    bool cup = a->mode == KM_CUP;
    char b[80];
    if (cup) snprintf(b, sizeof b, _("%s: carrera %d de %d"), _(kt_themes[a->made].title), a->cup_race + 1, KW_WORLDS);
    else snprintf(b, sizeof b, "%s", _(kt_themes[a->made].title));
    const lv_font_t *f = fit(b, FULL - 40, true);
    label(a->ui, b, f, 0xFFFFFF, M, 48 - lv_font_get_line_height(f) / 2, FULL, CENTER);
    places(a, 76, 46, true, cup);
    if (a->new_lap) label(a->ui, _("¡Mejor vuelta de esta pista!"), aos_font_small, CYAN, M, 268, FULL, CENTER);
    if (cup) {
        if (a->cup_race + 1 < KW_WORLDS) snprintf(b, sizeof b, _("Siguiente: %s"), _(kt_themes[a->cup_race + 1].title));
        else snprintf(b, sizeof b, "%s", _("Al podio"));
        button(a->ui, b, M, 296, FULL, 58, ACCENT, next_cb, a, 0);
        button(a->ui, _("Dejar"), M, 362, FULL, 48, BTN, menu_cb, a, 0);
    } else {
        three(a, true);
    }
}

static void build_podium(app_t *a)
{
    int pl = a->res[0].place, m = pl <= 3 ? KS_GOLD + 1 - pl : KS_NONE;
    const char *t = m == KS_GOLD ? _("¡Ganaste la copa!") : m ? _("¡Al podio!") : _("Casi…");
    over(a, t, fit(t, FULL - 40, true), 26);
    box(a->ui, 0, 196, AOS_SCREEN_W, AOS_SCREEN_H - 196, PANEL, LV_OPA_80, 0);
    char b[80];
    snprintf(b, sizeof b, "%s (%s)", m ? medal_name(m) : _("Cuarto puesto"), diff_name(a->save.diff));
    line(label(a->ui, b, aos_font_small, m ? medal_rgb(m) : DIM, M, 204, FULL, CENTER));
    places(a, 226, 32, false, true);
    button(a->ui, _("Menú"), M, 360, FULL, 50, ACCENT, menu_cb, a, 0);
}

static void build_lobby(app_t *a)
{
    char b[260];
    shade(a, LV_OPA_80);
    label(a->ui, _("Dos relojes"), aos_font_title, 0xFFFFFF, M, 40, FULL, CENTER);
    snprintf(b, sizeof b, "%s %s...\n\n%s", _("Esperando a"), a->partner, _("Entrá en Mila Kart y en Dos relojes también en el otro. La pista y los rivales son los del reloj que larga la carrera."));
    a->lobby_lbl = label(a->ui, b, aos_font_body, DIM, M + 6, 106, FULL - 12, CENTER);
    button(a->ui, _("Dejar"), M, 352, FULL, 58, BTN, menu_cb, a, 0);
}

/* --------------------------------------------------------------------------
 * From one to another
 * -------------------------------------------------------------------------- */
bool ktn_back(app_t *a)
{
    switch (a->screen) {
    case KN_WORLD:
    case KN_CUP: open_who(a); return true;
    case KN_PAUSE: kta_resume(a); return true;
    case KN_LOAD: return a->made >= 0 && !a->failed;
    case KN_MAIN: return false;
    default: kta_to_menu(a); return true;
    }
}

void ktn_close(app_t *a)
{
    if (a->ui) lv_obj_delete_async(a->ui);          /* it is one of its buttons that calls */
    a->ui = a->load_bar = a->load_lbl = a->lobby_lbl = NULL;
}

void ktn_show(app_t *a, int screen)
{
    ktn_close(a);
    lv_obj_t *u = a->ui = lv_obj_create(a->root);
    lv_obj_remove_style_all(u);
    lv_obj_set_size(u, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_remove_flag(u, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(u, LV_OBJ_FLAG_CLICKABLE);
    a->screen = screen;
    switch (screen) {
    case KN_LOAD: build_load(a); break;
    case KN_PAUSE: build_pause(a); break;
    case KN_RESULT: build_result(a); break;
    case KN_SETTINGS: build_settings(a); break;
    case KN_WHO: build_who(a); break;
    case KN_WORLD: build_world(a); break;
    case KN_CUP: build_cup(a); break;
    case KN_PODIUM: build_podium(a); break;
    case KN_LOBBY: build_lobby(a); break;
    default: build_main(a); break;
    }
}
