/*
 * AmoledOS - Preguntas
 *
 * Trivia in the watch's language: multiple choice, four big answers to tap,
 * seven categories and "a bit of everything". Three ways to play, each with
 * its record: Rápido (ten questions against a clock per question, points for
 * speed), Contrarreloj (as many as you can in 60 s; a miss costs 5 s) and
 * Racha (until the first miss). A miss shows the right answer. No question
 * comes twice in a game, and one already seen waits until the rest of its
 * category has come out (the history is kept per language in the prefs).
 *
 * The questions are in preguntas.pak, next to the .so on the card: a section
 * per language, built by tools/mk_pack.py from questions/<code>.txt. Only the
 * watch's language is read (Spanish when the pack has not got it).
 *
 * With the setting on, the watch reads each question aloud (aos_hal_say_lang,
 * the PicoTTS of v0.25); without a voice for the language on the card the
 * setting says so and stays off.
 *
 *   pq_bank.c   the pack, the choice of the next question, the history
 *   preguntas.c the screens: menu, categories, the game, the result
 *
 * Development switches (the simulator; getenv() is NULL on the watch):
 *   PQ_LANG=xx    the questions in this language, whatever the watch's is
 *   PQ_MODE=n     open straight on a game: 0 Rápido, 1 Contrarreloj, 2 Racha
 *   PQ_CAT=n      its category: 0..6, 7 a bit of everything (default 7)
 *   PQ_SCREEN=c   open on the categories screen (with PQ_MODE for its mode)
 *   PQ_AUTO=p     answer by itself 1.2 s into each question, right p % of
 *                 the time (PQ_AUTO=100 never misses)
 *   PQ_SEED=n     the same questions every run
 *   PQ_CLOCK=s    Contrarreloj lasts s seconds instead of 60
 *   PQ_HOLD=ms    an answer's feedback stops that far in, for a picture
 *   PQ_ENDHOLD=ms the result's animation (record, confetti) stops that far in
 */
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pq_bank.h"

/* ==========================================================================
 * Icon: a yellow speech bubble with a question mark, over four answer tiles
 * in four of the categories' colours.
 * ========================================================================== */

static const uint8_t PQ_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -12, 8, 14, 14, 3, AIC_C_LIT(0xFFC93C), 255),        /* tail */
    AIC_ROT(450),
    AIC_RECT(AIC_CENTER, 0, -10, 58, 44, 16, AIC_C_LIT(0xFFC93C), 255),       /* bubble */
    AIC_INTO,
    /* the question mark, in shapes so it grows with the icon: a hook from
     * nine o'clock over the top down to six, a stem and a dot */
    AIC_ARC(AIC_CENTER, 0, -7, 20, 0, 6, 0, 360, 180, 90, 0,
            AIC_C_LIT(0x3A1C7A), 0, AIC_C_LIT(0x3A1C7A), 255),
    AIC_RECT(AIC_CENTER, 0, 7, 6, 8, 2, AIC_C_LIT(0x3A1C7A), 255),
    AIC_RECT(AIC_CENTER, 0, 16, 7, 7, AIC_CIRCLE, AIC_C_LIT(0x3A1C7A), 255),
    AIC_OUT,
    AIC_RECT(AIC_CENTER, -21, 26, 12, 8, 2, AIC_C_LIT(0x3D7FF0), 255),
    AIC_RECT(AIC_CENTER, -7, 26, 12, 8, 2, AIC_C_LIT(0x2CC28A), 255),
    AIC_RECT(AIC_CENTER, 7, 26, 12, 8, 2, AIC_C_LIT(0xF0663A), 255),
    AIC_RECT(AIC_CENTER, 21, 26, 12, 8, 2, AIC_C_LIT(0xB46CF0), 255),
    AIC_END
};

/* ==========================================================================
 * What it plays
 * ========================================================================== */

enum { MODE_QUICK, MODE_CLOCK, MODE_STREAK, MODES };
enum { SCR_NONE, SCR_MENU, SCR_CATS, SCR_GAME, SCR_END };
enum { PH_ASK, PH_FEEDBACK };

#define QUICK_N        10
#define QUICK_LIMIT    15000      /* ms a question in Rápido */
#define STREAK_LIMIT   20000      /* and in Racha */
#define CLOCK_MS       60000
#define CLOCK_PENALTY  5000

/* category colours, and the mix's two */
static const uint32_t CAT_COLOR[PQ_CATS + 1] = {
    0x2D6FE0,   /* geografía   blue   */
    0x13A3A3,   /* ciencia     teal   */
    0xC98A12,   /* historia    amber  */
    0xE5631C,   /* deportes    orange */
    0x9B4FD6,   /* arte        purple */
    0x4E9A1F,   /* naturaleza  green  */
    0xD6336C,   /* tecnología  pink   */
    0x6F42C1,   /* de todo     purple, to orange */
};
#define MIX_COLOR2 0xE5631C

static const char *const CAT_NAME[PQ_CATS + 1] = {
    N_("Geografía"), N_("Ciencia"), N_("Historia"), N_("Deportes"),
    N_("Arte y cultura"), N_("Naturaleza"), N_("Tecnología"), N_("De todo un poco"),
};

static const char *const MODE_NAME[MODES] = { N_("Rápido"), N_("Contrarreloj"), N_("Racha") };
static const char *const MODE_SUB[MODES] = { N_("10 preguntas"), N_("60 segundos"), N_("Hasta errar") };
static const uint32_t MODE_COLOR[MODES] = { 0x2D6FE0, 0xE5631C, 0xD6336C };
/* FontAwesome in the system fonts: bolt, clock, fire, trophy */
static const char *const MODE_GLYPH[MODES] = { "\xEF\x83\xA7", "\xEF\x80\x97", "\xEF\x81\xAD" };
#define GLYPH_TROPHY "\xEF\x82\x91"

#define PREF_BEST   "pq_best%d"
#define PREF_VOICE  "pq_voice"
#define PREF_CAT    "pq_cat"
#define PREF_SEEN   "pq_seen_%s"

#define C_BTN      0x15151F
#define C_RIGHT    0x1E9E46
#define C_WRONG    0xC62B22

/* ==========================================================================
 * State
 * ========================================================================== */

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root, *page;
    lv_timer_t *timer;
    bool       closing, hidden;
    int        scr, go;           /* the screen shown, and the one to switch to */
    uint32_t   last_ms, act_ms;

    pq_bank_t  bank;
    bool       have_bank;
    pq_pick_t  pick;
    char       lang[3];           /* of the questions */
    bool       voice, voice_ok;
    int        best[MODES];
    int        auto_pct;          /* PQ_AUTO */
    int        clock_ms;          /* PQ_CLOCK */
    int        hold_ms;           /* PQ_HOLD */
    int        endhold_ms;        /* PQ_ENDHOLD */

    /* the game */
    int        mode, cat;
    int        qi, order[4], right_slot, picked;
    int        nq, correct, points, streak, gained;
    int        phase;
    int32_t    q_ms, fb_ms, fb_len, clock_left;
    int        beeped_s;
    bool       exhausted, timeout, new_record, last_right;

    /* the game's objects */
    lv_obj_t  *chip, *chip_l, *status_l, *bar, *card, *q_l, *score_l, *float_l;
    lv_obj_t  *btn[4], *btn_l[4], *letter[4], *letter_l[4];
    int        last_bar_w, last_status;
    uint32_t   cur_color;

    /* the result's */
    lv_obj_t  *rec_l, *confetti[12];
    int16_t    cf_x[12], cf_y[12], cf_v[12];
    int32_t    end_ms;
} pq_t;

static pq_t S;

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

static int env_int(const char *name, int dflt)
{
    const char *v = getenv(name);
    return v && v[0] ? atoi(v) : dflt;
}

static lv_color_t dark(uint32_t c, int keep)     /* keep 0..255 of the colour */
{
    return lv_color_mix(lv_color_hex(c), lv_color_black(), (uint8_t)keep);
}

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t color, int radius)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

/* a label of fixed width, centred text, wrapping */
static lv_obj_t *text_w(lv_obj_t *p, const char *s, const lv_font_t *f, lv_color_t c, int w)
{
    lv_obj_t *l = text(p, s, f, c);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static int text_h(const char *s, const lv_font_t *f, int w)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, f, 0, 0, w, LV_TEXT_FLAG_NONE);
    return sz.y;
}

static int text_wd(const char *s, const lv_font_t *f)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x;
}

static void beep(int hz, int ms)
{
    aos_hal_beep(hz, ms);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static void load_prefs(void)
{
    char key[24];
    for (int m = 0; m < MODES; m++) {
        int32_t v = 0;
        snprintf(key, sizeof key, PREF_BEST, m);
        S.best[m] = aos_hal_pref_get_i32(key, &v) && v > 0 ? (int)v : 0;
    }
    int32_t v = 0;
    S.voice = aos_hal_pref_get_i32(PREF_VOICE, &v) && v == 1;
    v = PQ_MIX;
    if (!aos_hal_pref_get_i32(PREF_CAT, &v) || v < 0 || v > PQ_MIX) {
        v = PQ_MIX;
    }
    S.cat = (int)v;
    if (S.have_bank) {
        static char seen[16 + PQ_MAX_Q / 4];
        snprintf(key, sizeof key, PREF_SEEN, S.bank.code);
        if (aos_hal_pref_get_str(key, seen, sizeof seen)) {
            pq_seen_load(&S.pick, &S.bank, seen);
        }
    }
}

static void save_seen(void)
{
    if (!S.have_bank) {
        return;
    }
    static char seen[16 + PQ_MAX_Q / 4];
    char key[24];
    snprintf(key, sizeof key, PREF_SEEN, S.bank.code);
    pq_seen_save(&S.pick, &S.bank, seen, sizeof seen);
    aos_hal_pref_set_str(key, seen);
}

/* ==========================================================================
 * Screens
 * ========================================================================== */

static void new_page(void)
{
    if (S.page) {
        lv_obj_delete(S.page);
    }
    S.page = aos_page(S.root);
    lv_obj_remove_flag(S.page, LV_OBJ_FLAG_SCROLLABLE);
    S.chip = S.status_l = S.bar = S.card = S.q_l = S.score_l = S.float_l = NULL;
    S.rec_l = NULL;
    memset(S.btn, 0, sizeof S.btn);
    memset(S.confetti, 0, sizeof S.confetti);
}

/* --- the menu ------------------------------------------------------------ */

static void on_mode(lv_event_t *e)
{
    if (S.closing || !S.have_bank) {
        return;
    }
    S.mode = (int)(intptr_t)lv_event_get_user_data(e);
    S.go = SCR_CATS;
}

static void on_voice(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target_obj(e);
    if (S.closing) {
        return;
    }
    S.voice = S.voice_ok && lv_obj_has_state(sw, LV_STATE_CHECKED);
    aos_hal_pref_set_i32(PREF_VOICE, S.voice ? 1 : 0);
    if (S.voice) {
        aos_hal_say_lang(_("Leer en voz alta"), S.lang);
    } else {
        aos_hal_say_stop();
    }
}

static void build_menu(void)
{
    new_page();
    lv_obj_t *p = S.page;

    lv_obj_t *t = text(p, _("Preguntas"), &aos_montserrat_28, lv_color_white());
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);
    /* the seven categories' colours under the title, like a show's lights */
    for (int i = 0; i < PQ_CATS; i++) {
        lv_obj_t *d = box(p, 184 - 3 * 18 - 5 + i * 18, 60, 10, 10, CAT_COLOR[i], LV_RADIUS_CIRCLE);
        (void)d;
    }

    for (int m = 0; m < MODES; m++) {
        int y = 84 + m * 80;
        lv_obj_t *b = box(p, 16, y, 336, 70, MODE_COLOR[m], 18);
        lv_obj_set_style_bg_grad_color(b, dark(MODE_COLOR[m], 70), 0);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_HOR, 0);
        lv_obj_set_style_bg_color(b, dark(MODE_COLOR[m], 190), LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_mode, LV_EVENT_CLICKED, (void *)(intptr_t)m);
        if (!S.have_bank) {
            lv_obj_set_style_opa(b, LV_OPA_40, 0);
        }

        lv_obj_t *g = text(b, MODE_GLYPH[m], &aos_montserrat_28, lv_color_white());
        lv_obj_align(g, LV_ALIGN_LEFT_MID, 16, 0);
        lv_obj_t *n = text(b, _(MODE_NAME[m]), &aos_montserrat_20, lv_color_white());
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 58, 12);
        lv_obj_t *s = text(b, _(MODE_SUB[m]), &aos_montserrat_16, lv_color_hex(0xD8D8E0));
        lv_obj_align(s, LV_ALIGN_TOP_LEFT, 58, 40);

        char buf[24];
        snprintf(buf, sizeof buf, "%s %d", GLYPH_TROPHY, S.best[m]);
        lv_obj_t *r = text(b, S.best[m] ? buf : GLYPH_TROPHY " -", &aos_montserrat_20,
                           lv_color_hex(S.best[m] ? 0xFFD60A : 0xB0B0B8));
        lv_obj_align(r, LV_ALIGN_RIGHT_MID, -16, 0);
    }

    /* read aloud */
    lv_obj_t *row = box(p, 16, 330, 336, 60, 0x1C1C1E, 18);
    lv_obj_t *vl = text(row, _("Leer en voz alta"), &aos_montserrat_20, lv_color_white());
    lv_obj_set_width(vl, 240);
    lv_label_set_long_mode(vl, LV_LABEL_LONG_MODE_WRAP);
    if (S.voice_ok) {
        lv_obj_align(vl, LV_ALIGN_LEFT_MID, 16, 0);
    } else {
        lv_obj_align(vl, LV_ALIGN_TOP_LEFT, 16, 8);
        lv_obj_t *nv = text(row, _("No hay voz en la tarjeta"), &aos_montserrat_14, lv_color_hex(0x8E8E93));
        lv_obj_align(nv, LV_ALIGN_TOP_LEFT, 16, 34);
    }
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, 64, 36);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -12, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x30D158), LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (S.voice && S.voice_ok) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    }
    if (!S.voice_ok) {
        lv_obj_add_state(sw, LV_STATE_DISABLED);
    }
    lv_obj_add_event_cb(sw, on_voice, LV_EVENT_VALUE_CHANGED, NULL);

    char buf[64];
    if (S.have_bank) {
        snprintf(buf, sizeof buf, _("%d preguntas"), S.bank.count);
    } else {
        snprintf(buf, sizeof buf, "%s", _("Falta preguntas.pak en la tarjeta"));
    }
    lv_obj_t *foot = text_w(p, buf, &aos_montserrat_16, lv_color_hex(S.have_bank ? 0x6E6E76 : 0xFF453A), 300);
    lv_obj_align(foot, LV_ALIGN_TOP_MID, 0, 404);
    S.scr = SCR_MENU;
}

/* --- the categories ------------------------------------------------------ */

static void on_cat(lv_event_t *e)
{
    if (S.closing) {
        return;
    }
    S.cat = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_pref_set_i32(PREF_CAT, S.cat);
    S.go = SCR_GAME;
}

static void build_cats(void)
{
    new_page();
    lv_obj_t *p = S.page;
    char buf[48];
    snprintf(buf, sizeof buf, "%s  %s", MODE_GLYPH[S.mode], _(MODE_NAME[S.mode]));
    lv_obj_t *t = text(p, buf, &aos_montserrat_28, lv_color_hex(MODE_COLOR[S.mode]));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_t *s = text(p, _("Elegí una categoría"), &aos_montserrat_16, lv_color_hex(0xA0A0A8));
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 56);

    for (int i = 0; i <= PQ_MIX; i++) {
        int x = 16 + (i % 2) * 172, y = 82 + (i / 2) * 78;
        uint32_t c = CAT_COLOR[i];
        lv_obj_t *b = box(p, x, y, 164, 70, c, 16);
        if (i == PQ_MIX) {
            lv_obj_set_style_bg_grad_color(b, lv_color_hex(MIX_COLOR2), 0);
            lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_HOR, 0);
        } else {
            lv_obj_set_style_bg_grad_color(b, dark(c, 120), 0);
            lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
        }
        lv_obj_set_style_bg_color(b, dark(c, 150), LV_STATE_PRESSED);
        if (i == S.cat) {
            lv_obj_set_style_border_color(b, lv_color_white(), 0);
            lv_obj_set_style_border_width(b, 3, 0);
        }
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_cat, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        const char *name = _(CAT_NAME[i]);
        const lv_font_t *f = text_h(name, &aos_montserrat_20, 148) > 50 ? &aos_montserrat_16 : &aos_montserrat_20;
        lv_obj_t *l = text_w(b, name, f, lv_color_white(), 148);
        lv_obj_center(l);
    }
    S.scr = SCR_CATS;
}

/* --- the game ------------------------------------------------------------ */

static void ask_next(void);
static void finish(void);

static int limit_ms(void)
{
    return S.mode == MODE_QUICK ? QUICK_LIMIT : S.mode == MODE_STREAK ? STREAK_LIMIT : 0;
}

static void set_status(void)
{
    char buf[32];
    int v;
    if (S.mode == MODE_QUICK) {
        v = S.nq;
        snprintf(buf, sizeof buf, "%d/%d", S.nq, QUICK_N);
    } else if (S.mode == MODE_CLOCK) {
        int s = (S.clock_left + 999) / 1000;
        v = s;
        snprintf(buf, sizeof buf, "0:%02d", s);
    } else {
        v = S.streak;
        snprintf(buf, sizeof buf, "%s %d", MODE_GLYPH[MODE_STREAK], S.streak);
    }
    if (v != S.last_status && S.status_l) {
        S.last_status = v;
        lv_label_set_text(S.status_l, buf);
    }
}

static void set_score(void)
{
    if (!S.score_l) {
        return;
    }
    char buf[48];
    if (S.mode == MODE_QUICK) {
        snprintf(buf, sizeof buf, _("%d puntos"), S.points);
    } else if (S.mode == MODE_CLOCK) {
        snprintf(buf, sizeof buf, _("%d aciertos"), S.correct);
    } else {
        snprintf(buf, sizeof buf, "%s %d", GLYPH_TROPHY, S.best[MODE_STREAK]);
    }
    lv_label_set_text(S.score_l, buf);
}

static void on_answer(lv_event_t *e);

static void build_game(void)
{
    new_page();
    lv_obj_t *p = S.page;
    uint32_t c = CAT_COLOR[S.cat];
    S.cur_color = c;

    S.chip = box(p, 24, 26, LV_SIZE_CONTENT, 30, c, 15);
    lv_obj_set_style_pad_hor(S.chip, 14, 0);
    S.chip_l = text(S.chip, "", &aos_montserrat_16, lv_color_white());
    lv_obj_center(S.chip_l);

    S.status_l = text(p, "", &aos_montserrat_20, lv_color_white());
    lv_obj_set_width(S.status_l, 120);
    lv_obj_set_style_text_align(S.status_l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(S.status_l, 228, 29);

    lv_obj_t *track = box(p, 16, 64, 336, 6, 0x2C2C2E, 3);
    S.bar = box(track, 0, 0, 336, 6, c, 3);
    S.last_bar_w = 336;

    S.card = box(p, 16, 78, 336, 114, 0x000000, 18);
    lv_obj_set_style_border_width(S.card, 2, 0);
    S.q_l = text_w(S.card, "", &aos_montserrat_20, lv_color_white(), 312);
    lv_obj_center(S.q_l);

    for (int k = 0; k < 4; k++) {
        lv_obj_t *b = box(p, 16, 200 + k * 52, 336, 46, C_BTN, 14);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_answer, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        S.btn[k] = b;
        lv_obj_t *lt = box(b, 0, 0, 32, 32, c, LV_RADIUS_CIRCLE);
        lv_obj_align(lt, LV_ALIGN_LEFT_MID, 7, 0);
        S.letter[k] = lt;
        char ch[2] = { (char)('A' + k), 0 };
        S.letter_l[k] = text(lt, ch, &aos_montserrat_20, lv_color_white());
        lv_obj_center(S.letter_l[k]);
        S.btn_l[k] = text(b, "", &aos_montserrat_20, lv_color_white());
        lv_obj_set_width(S.btn_l[k], 276);
        lv_label_set_long_mode(S.btn_l[k], LV_LABEL_LONG_MODE_WRAP);
        lv_obj_align(S.btn_l[k], LV_ALIGN_LEFT_MID, 50, 0);
    }

    S.score_l = text_w(p, "", &aos_montserrat_16, lv_color_hex(0x9A9AA2), 260);
    lv_obj_align(S.score_l, LV_ALIGN_TOP_MID, 0, 410);

    S.float_l = text(p, "", &aos_montserrat_28, lv_color_white());
    lv_obj_add_flag(S.float_l, LV_OBJ_FLAG_HIDDEN);
    S.scr = SCR_GAME;
}

static void paint_colors(uint32_t c)
{
    S.cur_color = c;
    lv_obj_set_style_bg_color(S.chip, lv_color_hex(c), 0);
    lv_obj_set_style_bg_color(S.bar, lv_color_hex(c), 0);
    lv_obj_set_style_bg_color(S.card, dark(c, 60), 0);
    lv_obj_set_style_border_color(S.card, lv_color_hex(c), 0);
    for (int k = 0; k < 4; k++) {
        lv_obj_set_style_bg_color(S.btn[k], lv_color_hex(C_BTN), 0);
        lv_obj_set_style_bg_color(S.btn[k], dark(c, 110), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(S.btn[k], dark(c, 150), 0);
        lv_obj_set_style_bg_color(S.letter[k], lv_color_hex(c), 0);
    }
}

static void start_game(void)
{
    pq_pick_new_game(&S.pick);
    S.nq = S.correct = S.points = S.streak = 0;
    S.clock_left = S.clock_ms;
    S.exhausted = S.timeout = S.new_record = false;
    S.last_status = -1;
    build_game();
    ask_next();
}

static void ask_next(void)
{
    int qi = pq_pick_next(&S.pick, &S.bank, S.cat);
    if (qi < 0) {
        S.exhausted = true;
        finish();
        return;
    }
    S.qi = qi;
    S.nq++;
    const pq_item_t *it = &S.bank.item[qi];

    /* the four answers in a new order */
    for (int k = 0; k < 4; k++) {
        S.order[k] = k;
    }
    for (int k = 3; k > 0; k--) {
        int j = (int)(pq_rand(&S.pick) % (uint32_t)(k + 1));
        int t = S.order[k];
        S.order[k] = S.order[j];
        S.order[j] = t;
    }
    for (int k = 0; k < 4; k++) {
        if (S.order[k] == 0) {
            S.right_slot = k;
        }
    }

    paint_colors(CAT_COLOR[it->cat]);
    lv_label_set_text(S.chip_l, _(CAT_NAME[it->cat]));

    const lv_font_t *f = &aos_montserrat_20;
    if (text_h(it->q, f, 312) > 104) {
        f = &aos_montserrat_16;
    }
    lv_obj_set_style_text_font(S.q_l, f, 0);
    lv_label_set_text(S.q_l, it->q);
    lv_obj_center(S.q_l);

    for (int k = 0; k < 4; k++) {
        const char *a = it->a[S.order[k]];
        const lv_font_t *af = text_wd(a, &aos_montserrat_20) > 276 ? &aos_montserrat_16 : &aos_montserrat_20;
        lv_obj_set_style_text_font(S.btn_l[k], af, 0);
        lv_label_set_text(S.btn_l[k], a);
        char ch[2] = { (char)('A' + k), 0 };
        lv_label_set_text(S.letter_l[k], ch);
        lv_obj_set_style_translate_x(S.btn[k], 0, 0);
    }
    S.phase = PH_ASK;
    S.q_ms = 0;
    S.beeped_s = -1;
    S.timeout = false;
    set_status();
    set_score();
    if (S.voice && S.voice_ok) {
        aos_hal_say_lang(it->q, S.lang);
    }
}

static void float_text(const char *s, uint32_t color)
{
    lv_label_set_text(S.float_l, s);
    lv_obj_set_style_text_color(S.float_l, lv_color_hex(color), 0);
    lv_obj_set_style_text_opa(S.float_l, LV_OPA_COVER, 0);
    lv_obj_remove_flag(S.float_l, LV_OBJ_FLAG_HIDDEN);
}

static void answer(int slot)
{
    if (S.phase != PH_ASK) {
        return;
    }
    aos_hal_say_stop();
    S.phase = PH_FEEDBACK;
    S.fb_ms = 0;
    S.picked = slot;
    bool right = slot == S.right_slot;
    S.last_right = right;
    S.gained = 0;

    lv_obj_set_style_bg_color(S.btn[S.right_slot], lv_color_hex(C_RIGHT), 0);
    lv_obj_set_style_border_color(S.btn[S.right_slot], lv_color_hex(0x5BE584), 0);
    lv_obj_set_style_bg_color(S.letter[S.right_slot], lv_color_hex(0x0E5C26), 0);
    lv_label_set_text(S.letter_l[S.right_slot], LV_SYMBOL_OK);

    if (right) {
        S.correct++;
        S.streak++;
        if (S.mode == MODE_QUICK) {
            S.gained = 100 + (QUICK_LIMIT - S.q_ms) * 100 / QUICK_LIMIT;
            S.points += S.gained;
        }
        S.fb_len = S.mode == MODE_CLOCK ? 550 : 850;
        char buf[16];
        if (S.gained) {
            snprintf(buf, sizeof buf, "+%d", S.gained);
        } else {
            snprintf(buf, sizeof buf, "+1");
        }
        float_text(buf, 0x5BE584);
        beep(880, 60);
        beep(1320, 110);
    } else {
        if (slot >= 0) {
            lv_obj_set_style_bg_color(S.btn[slot], lv_color_hex(C_WRONG), 0);
            lv_obj_set_style_border_color(S.btn[slot], lv_color_hex(0xFF7A70), 0);
            lv_obj_set_style_bg_color(S.letter[slot], lv_color_hex(0x6E140F), 0);
            lv_label_set_text(S.letter_l[slot], LV_SYMBOL_CLOSE);
        }
        if (S.mode == MODE_CLOCK) {
            S.clock_left -= CLOCK_PENALTY;
            if (S.clock_left < 0) {
                S.clock_left = 0;
            }
            float_text("-5 s", 0xFF7A70);
        } else if (slot < 0) {
            float_text(_("¡Tiempo!"), 0xFF9F0A);
        } else {
            lv_obj_add_flag(S.float_l, LV_OBJ_FLAG_HIDDEN);
        }
        S.fb_len = S.mode == MODE_CLOCK ? 1300 : 2000;
        if (slot < 0) {
            beep(330, 120);
        }
        beep(196, 320);
    }
    set_status();
    set_score();
}

static void on_answer(lv_event_t *e)
{
    if (S.closing || S.scr != SCR_GAME) {
        return;
    }
    answer((int)(intptr_t)lv_event_get_user_data(e));
}

static void after_feedback(void)
{
    lv_obj_add_flag(S.float_l, LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < 4; k++) {
        lv_obj_set_pos(S.btn[k], 16, 200 + k * 52);
        lv_obj_set_size(S.btn[k], 336, 46);
        lv_obj_set_style_translate_x(S.btn[k], 0, 0);
    }
    bool over = (S.mode == MODE_QUICK && S.nq >= QUICK_N)
             || (S.mode == MODE_CLOCK && S.clock_left <= 0)
             || (S.mode == MODE_STREAK && !S.last_right);
    if (over) {
        finish();
    } else {
        ask_next();
    }
}

/* the small animations of an answer: the right one swells and its points
 * rise; a wrong one shakes while the right one blinks green */
static void animate_feedback(void)
{
    int32_t t = S.fb_ms;
    if (S.last_right) {
        int k = S.picked;
        int d = t < 300 ? (int)(7.0f * sinf(3.14159f * (float)t / 300.0f)) : 0;
        lv_obj_set_pos(S.btn[k], 16 - d, 200 + k * 52 - d);
        lv_obj_set_size(S.btn[k], 336 + 2 * d, 46 + 2 * d);
    } else {
        if (S.picked >= 0) {
            int dx = t < 420 ? (int)(10.0f * sinf((float)t * 0.075f) * (1.0f - (float)t / 420.0f)) : 0;
            lv_obj_set_style_translate_x(S.btn[S.picked], dx, 0);
        }
        bool on = t >= 900 || ((t / 150) % 2) == 0;
        lv_obj_set_style_bg_color(S.btn[S.right_slot], lv_color_hex(on ? C_RIGHT : 0x0E4A20), 0);
    }
    if (!lv_obj_has_flag(S.float_l, LV_OBJ_FLAG_HIDDEN)) {
        int k = S.picked >= 0 ? S.picked : S.right_slot;
        int y0 = 200 + k * 52 - 6;
        int rise = t * 50 / 700;
        if (rise > 50) {
            rise = 50;
        }
        lv_obj_set_pos(S.float_l, 268, y0 - rise);
        int opa = t < 400 ? 255 : t > 800 ? 0 : 255 - (t - 400) * 255 / 400;
        lv_obj_set_style_text_opa(S.float_l, (lv_opa_t)opa, 0);
    }
}

static void update_bar(void)
{
    int w;
    bool hurry;
    if (S.mode == MODE_CLOCK) {
        w = (int)((int64_t)336 * S.clock_left / S.clock_ms);
        hurry = S.clock_left < 10000;
    } else {
        int lim = limit_ms();
        int left = lim - S.q_ms;
        w = left <= 0 ? 0 : 336 * left / lim;
        hurry = left < 5000;
    }
    if (w < 0) {
        w = 0;
    }
    if (w != S.last_bar_w) {
        S.last_bar_w = w;
        if (w == 0) {
            lv_obj_add_flag(S.bar, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(S.bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_width(S.bar, w);
        }
        lv_obj_set_style_bg_color(S.bar, hurry ? lv_color_hex(0xFF453A) : lv_color_hex(S.cur_color), 0);
    }
}

static void game_tick(int32_t dt)
{
    if (S.phase == PH_ASK) {
        S.q_ms += dt;
        if (S.mode == MODE_CLOCK) {
            S.clock_left -= dt;
            if (S.clock_left <= 0) {
                S.clock_left = 0;
                set_status();
                update_bar();
                aos_hal_say_stop();
                beep(523, 120);
                beep(392, 120);
                beep(262, 300);
                finish();
                return;
            }
        }
        update_bar();
        set_status();
        int left = S.mode == MODE_CLOCK ? S.clock_left : limit_ms() - S.q_ms;
        int s = (left + 999) / 1000;
        if (s <= 3 && s != S.beeped_s) {
            S.beeped_s = s;
            beep(1046, 25);
        }
        if (S.mode != MODE_CLOCK && S.q_ms >= limit_ms()) {
            S.timeout = true;
            answer(-1);
            return;
        }
        if (S.auto_pct && S.q_ms >= 1200) {
            bool r = (int)(pq_rand(&S.pick) % 100) < S.auto_pct;
            answer(r ? S.right_slot : (S.right_slot + 1) % 4);
        }
    } else {
        S.fb_ms += dt;
        if (S.hold_ms && S.fb_ms > S.hold_ms) {
            S.fb_ms = S.hold_ms;
            return;
        }
        animate_feedback();
        if (S.fb_ms >= S.fb_len) {
            after_feedback();
        }
    }
}

/* --- the result ---------------------------------------------------------- */

static void on_again(lv_event_t *e)
{
    (void)e;
    if (!S.closing) {
        S.go = SCR_GAME;
    }
}

static void on_menu(lv_event_t *e)
{
    (void)e;
    if (!S.closing) {
        S.go = SCR_MENU;
    }
}

static void finish(void)
{
    save_seen();
    int score = S.mode == MODE_QUICK ? S.points : S.mode == MODE_CLOCK ? S.correct : S.streak;
    S.new_record = score > 0 && score > S.best[S.mode];
    if (S.new_record) {
        char key[24];
        snprintf(key, sizeof key, PREF_BEST, S.mode);
        S.best[S.mode] = score;
        aos_hal_pref_set_i32(key, score);
    }
    S.go = SCR_END;
}

static void build_end(void)
{
    new_page();
    lv_obj_t *p = S.page;
    uint32_t mc = MODE_COLOR[S.mode];
    char buf[64];

    snprintf(buf, sizeof buf, "%s  %s", MODE_GLYPH[S.mode], _(MODE_NAME[S.mode]));
    lv_obj_t *t = text(p, buf, &aos_montserrat_20, lv_color_hex(mc));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 26);
    lv_obj_t *cat = text(p, _(CAT_NAME[S.cat]), &aos_montserrat_16, lv_color_hex(0xA0A0A8));
    lv_obj_align(cat, LV_ALIGN_TOP_MID, 0, 54);

    /* the big number in a ring of the mode's colour */
    lv_obj_t *ring = box(p, 184 - 75, 84, 150, 150, 0x000000, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(ring, 6, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(mc), 0);
    lv_obj_set_style_bg_color(ring, dark(mc, 50), 0);
    if (S.mode == MODE_QUICK) {
        snprintf(buf, sizeof buf, "%d/%d", S.correct, S.nq);
    } else if (S.mode == MODE_CLOCK) {
        snprintf(buf, sizeof buf, "%d", S.correct);
    } else {
        snprintf(buf, sizeof buf, "%d", S.streak);
    }
    lv_obj_t *big = text(ring, buf, &aos_montserrat_48, lv_color_white());
    lv_obj_align(big, LV_ALIGN_CENTER, 0, -10);
    const char *what = S.mode == MODE_QUICK ? _("aciertos")
                     : S.mode == MODE_CLOCK ? _("aciertos en 60 s") : _("seguidas");
    lv_obj_t *w = text_w(ring, what, &aos_montserrat_14, lv_color_hex(0xD0D0D8), 120);
    lv_obj_align(w, LV_ALIGN_CENTER, 0, 30);

    int y = 246;
    if (S.mode == MODE_QUICK) {
        snprintf(buf, sizeof buf, _("%d puntos"), S.points);
        lv_obj_t *pts = text(p, buf, &aos_montserrat_28, lv_color_white());
        lv_obj_align(pts, LV_ALIGN_TOP_MID, 0, y);
        y += 38;
    }
    if (S.new_record) {
        S.rec_l = text(p, _("¡Récord nuevo!"), &aos_montserrat_20, lv_color_hex(0xFFD60A));
        lv_obj_align(S.rec_l, LV_ALIGN_TOP_MID, 0, y);
        lv_obj_set_style_transform_pivot_x(S.rec_l, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(S.rec_l, lv_pct(50), 0);
    } else {
        snprintf(buf, sizeof buf, "%s %s %d", GLYPH_TROPHY, _("Récord:"), S.best[S.mode]);
        lv_obj_t *r = text(p, buf, &aos_montserrat_20, lv_color_hex(0xA0A0A8));
        lv_obj_align(r, LV_ALIGN_TOP_MID, 0, y);
    }
    y += 30;
    if (S.exhausted) {
        lv_obj_t *ex = text_w(p, _("¡Respondiste todas las preguntas de la categoría!"),
                              &aos_montserrat_14, lv_color_hex(0x9A9AA2), 320);
        lv_obj_align(ex, LV_ALIGN_TOP_MID, 0, y);
    }

    lv_obj_t *again = box(p, 16, 334, 164, 58, mc, 18);
    lv_obj_set_style_bg_color(again, dark(mc, 160), LV_STATE_PRESSED);
    lv_obj_add_flag(again, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(again, on_again, LV_EVENT_CLICKED, NULL);
    lv_obj_t *al = text_w(again, _("Otra vez"), &aos_montserrat_20, lv_color_white(), 150);
    lv_obj_center(al);

    lv_obj_t *menu = box(p, 188, 334, 164, 58, 0x2C2C2E, 18);
    lv_obj_set_style_bg_color(menu, lv_color_hex(0x48484A), LV_STATE_PRESSED);
    lv_obj_add_flag(menu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(menu, on_menu, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ml = text_w(menu, _("Menú"), &aos_montserrat_20, lv_color_white(), 150);
    lv_obj_center(ml);

    if (S.new_record) {
        for (int i = 0; i < 12; i++) {
            uint32_t c = CAT_COLOR[i % (PQ_CATS + 1)];
            S.confetti[i] = box(p, 0, 0, 8, 12, c, 2);
            S.cf_x[i] = (int16_t)(30 + (int)(pq_rand(&S.pick) % 308));
            S.cf_y[i] = (int16_t)(-20 - (int)(pq_rand(&S.pick) % 160));
            S.cf_v[i] = (int16_t)(3 + (int)(pq_rand(&S.pick) % 4));
            lv_obj_set_pos(S.confetti[i], S.cf_x[i], S.cf_y[i]);
        }
        beep(523, 90);
        beep(659, 90);
        beep(784, 90);
        beep(1046, 220);
    }
    S.end_ms = 0;
    S.scr = SCR_END;
}

static void end_tick(int32_t dt)
{
    if (S.endhold_ms && S.end_ms >= S.endhold_ms) {
        return;
    }
    S.end_ms += dt;
    if (S.rec_l && S.end_ms < 2400) {
        int sc = 256 + (int)(24.0f * sinf((float)S.end_ms * 0.008f));
        lv_obj_set_style_transform_scale(S.rec_l, sc, 0);
    } else if (S.rec_l && S.end_ms - dt < 2400) {
        lv_obj_set_style_transform_scale(S.rec_l, 256, 0);
    }
    for (int i = 0; i < 12; i++) {
        if (!S.confetti[i]) {
            continue;
        }
        S.cf_y[i] = (int16_t)(S.cf_y[i] + S.cf_v[i]);
        if (S.cf_y[i] > 460) {
            lv_obj_delete(S.confetti[i]);
            S.confetti[i] = NULL;
            continue;
        }
        int sway = (int)(6.0f * sinf((float)(S.end_ms + i * 300) * 0.006f));
        lv_obj_set_pos(S.confetti[i], S.cf_x[i] + sway, S.cf_y[i]);
    }
}

/* ==========================================================================
 * The timer: screen changes (deferred out of the event callbacks), the
 * clock of the game, the animations.
 * ========================================================================== */

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (S.closing || S.hidden) {
        return;                 /* hidden, the game's clock stands still */
    }
    uint32_t now = now_ms();
    int32_t dt = (int32_t)(now - S.last_ms);
    S.last_ms = now;
    if (dt > 100 || dt < 0) {
        dt = 100;               /* a pause (hidden, a slow frame) does not jump */
    }
    if (S.go != SCR_NONE) {
        int go = S.go;
        S.go = SCR_NONE;
        switch (go) {
        case SCR_MENU:
            aos_hal_say_stop();
            build_menu();
            break;
        case SCR_CATS:
            build_cats();
            break;
        case SCR_GAME:
            start_game();
            break;
        case SCR_END:
            build_end();
            break;
        }
        return;
    }
    if (S.scr == SCR_GAME) {
        game_tick(dt);
        if (now - S.act_ms > 1000) {
            S.act_ms = now;
            aos_hal_activity();         /* a game keeps the screen on */
        }
    } else if (S.scr == SCR_END) {
        end_tick(dt);
    }
}

/* ==========================================================================
 * Life cycle
 * ========================================================================== */

static void *create(aos_app_t *self, lv_obj_t *root)
{
    memset(&S, 0, sizeof S);
    S.self = self;
    S.root = root;
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    const char *want = getenv("PQ_LANG");
    if (!want || !want[0]) {
        want = aos_i18n_current();
    }
    if (!want || !want[0]) {
        want = "es";
    }
    char path[160];
    snprintf(path, sizeof path, "%.120s/preguntas.pak", aos_hal_path_apps());
    S.have_bank = pq_bank_load(&S.bank, path, want);
    snprintf(S.lang, sizeof S.lang, "%s", S.have_bank ? S.bank.code : "es");
    S.voice_ok = aos_hal_say_has(S.lang);

    uint32_t seed = (uint32_t)env_int("PQ_SEED", 0);
    if (!seed) {
        seed = now_ms() * 2654435761u ^ (uint32_t)lv_rand(0, 0x7FFFFFFF);
    }
    pq_pick_init(&S.pick, seed);
    load_prefs();
    S.auto_pct = env_int("PQ_AUTO", 0);
    S.hold_ms = env_int("PQ_HOLD", 0);
    S.endhold_ms = env_int("PQ_ENDHOLD", 0);
    S.clock_ms = env_int("PQ_CLOCK", 0) > 0 ? env_int("PQ_CLOCK", 0) * 1000 : CLOCK_MS;

    S.last_ms = S.act_ms = now_ms();
    S.timer = lv_timer_create(timer_cb, 30, NULL);

    int mode = env_int("PQ_MODE", -1);
    const char *scr = getenv("PQ_SCREEN");
    if (mode >= 0 && mode < MODES && S.have_bank) {
        S.mode = mode;
        S.cat = env_int("PQ_CAT", S.cat);
        if (S.cat < 0 || S.cat > PQ_MIX) {
            S.cat = PQ_MIX;
        }
        S.go = scr && !strcmp(scr, "cats") ? SCR_CATS : SCR_GAME;
        build_menu();
    } else {
        build_menu();
    }
    return &S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    S.closing = true;
    aos_hal_say_stop();
    if (S.scr == SCR_GAME) {
        save_seen();
    }
    if (S.timer) {
        lv_timer_delete(S.timer);
        S.timer = NULL;
    }
    lv_obj_clean(S.root);
    S.page = NULL;
    pq_bank_free(&S.bank);
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    S.hidden = true;
    aos_hal_say_stop();
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    S.hidden = false;
    S.last_ms = now_ms();       /* the clock of the game stood still meanwhile */
}

/* back: from a game, the categories or the result to the menu; from the
 * menu, out */
static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S.scr == SCR_MENU && S.go == SCR_NONE) {
        return false;
    }
    if (S.scr == SCR_GAME) {
        save_seen();
    }
    aos_hal_say_stop();
    S.go = SCR_MENU;
    return true;
}

static bool pq_init(aos_app_t *app)
{
    app->desc.id       = "demo.preguntas";
    app->desc.name     = "Preguntas";
    app->desc.icon     = "?";               /* the fallback, if the blob were refused */
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, PQ_ICON, sizeof PQ_ICON);
    app->desc.color_a  = 0x5B2BB5;
    app->desc.color_b  = 0x1A0F4A;
    app->desc.order    = 172;
    /* nothing drags: the back swipe stays the system's */
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;
    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->show    = show;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(pq_init);
