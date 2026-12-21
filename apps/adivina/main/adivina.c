/*
 * AmoledOS - Adiviná quién soy
 *
 * A party game with one watch. The player whose turn it is holds the watch
 * to the forehead with the glass facing the others, who make them guess the
 * word on it with mime and clues. Nodding down (the glass to the floor) is a
 * hit: the screen goes green. Tilting the head back (the glass to the
 * ceiling) passes: orange. Rounds of 30, 60 or 90 s after a three-second
 * countdown to put it on; then the list of words hit and passed. From one to
 * eight players take turns, each with a total, until somebody ends the game.
 *
 * Eight categories (animals, jobs, objects, food, sports, characters, actions
 * to mime and "a bit of everything"), 60 words each, written for the game in
 * six languages. They are in adivina.pak next to the .so on the card: one
 * section per language, built by tools/mk_pack.py from words/<code>.txt; only
 * the watch's language is read, Spanish when the pack has not got it. No word
 * comes back in a game until the category is used up, and one seen in earlier
 * games waits until the rest of its category has come out.
 *
 * Which way up: on the forehead the word must read right for the others,
 * however the watch is held (the pocket-watch case is held by hand, upright,
 * upside down or on its side). The countdown reads the turn of the glass from
 * gravity and the word is drawn turned by quarter turns to match; it stays so
 * for the round. Settings can fix it instead ("normal" or "upside down").
 * The nod is read the same in any of them (ad_tilt.h).
 *
 * With the voice on (v0.25, aos_hal_say_lang) the watch says "¡Bien!" on a
 * hit, "¡Tiempo!" at the end and the score.
 *
 *   ad_words.c  the pack, the choice of the next word, the history
 *   ad_tilt.c   the nod
 *   ad_draw.c   the screen of the round: the big word, turned
 *   adivina.c   the screens and the game
 *
 * Development switches (the simulator; getenv() is NULL on the watch):
 *   ADV_LANG=xx     the words in this language, whatever the watch's is
 *   ADV_SCREEN=s    open on: settings, turn, play, result, board, final
 *   ADV_CAT=n       the category of that game, 0..7
 *   ADV_PLAYERS=n   players, 1..8
 *   ADV_TIME=s      rounds of s seconds (any number)
 *   ADV_AUTO=p      nod by itself every 1.4 s, a hit p % of the time
 *   ADV_QUARTER=k   draw the word turned k quarter turns, whatever gravity says
 *   ADV_HOLD=ms     the round stops that far in (after the countdown), for a picture
 *   ADV_SEED=n      the same words every run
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

#include "ad_draw.h"
#include "ad_tilt.h"
#include "ad_words.h"

/* ==========================================================================
 * Icon: a head and shoulders with a yellow card on the forehead, and the
 * card's question mark.
 * ========================================================================== */

static const uint8_t AD_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 36, 64, 36, 18, AIC_C_TEXT, 255),                 /* shoulders */
    AIC_RECT(AIC_CENTER, 0, 2, 40, 44, AIC_CIRCLE, AIC_C_TEXT, 255),          /* head */
    AIC_RECT(AIC_CENTER, 0, -20, 44, 30, 6, AIC_C_LIT(0xFFD60A), 255),        /* the card */
    AIC_ROT(-80),
    AIC_INTO,
    AIC_ARC(AIC_CENTER, 0, -4, 14, 0, 4, 0, 360, 180, 90, 0,
            AIC_C_LIT(0x6B1239), 0, AIC_C_LIT(0x6B1239), 255),
    AIC_RECT(AIC_CENTER, 0, 5, 4, 5, 1, AIC_C_LIT(0x6B1239), 255),
    AIC_RECT(AIC_CENTER, 0, 11, 5, 5, AIC_CIRCLE, AIC_C_LIT(0x6B1239), 255),
    AIC_OUT,
    AIC_END
};

/* ==========================================================================
 * What it plays
 * ========================================================================== */

enum { SCR_NONE, SCR_MENU, SCR_SETTINGS, SCR_TURN, SCR_PLAY, SCR_RESULT, SCR_BOARD, SCR_FINAL };
enum { PH_COUNT, PH_WORD, PH_HIT, PH_PASS, PH_TIMEUP };
enum { ROT_AUTO, ROT_NORMAL, ROT_FLIP };

#define MAX_PLAYERS   8
#define MAX_ROUND_W   80          /* words in one round */
#define COUNT_MS      3000
#define COUNT_WAIT_MS 5000        /* longest wait for the watch to stand on the forehead */
#define FEEDBACK_MS   650         /* green or orange at least this long */
#define TIMEUP_MS     1800
#define AUTO_MS       1400

static const int TIMES[3] = { 30, 60, 90 };

static const uint32_t CAT_COLOR[AD_CATS] = {
    0x8B5A2B,   /* animales      brown (no green: green is a hit) */
    0x2D5BD6,   /* profesiones   blue         */
    0x8A3FD1,   /* objetos       purple       */
    0xD6336C,   /* comidas       pink         */
    0x0A84C9,   /* deportes      sky blue     */
    0x4B3BB8,   /* personajes    indigo       */
    0x0E8F8F,   /* acciones      teal         */
    0x9D174D,   /* de todo       wine         */
};
static const char *const CAT_NAME[AD_CATS] = {
    N_("Animales"), N_("Profesiones"), N_("Objetos"), N_("Comidas"),
    N_("Deportes"), N_("Personajes"), N_("Mímica"), N_("De todo un poco"),
};

static const uint32_t PLAYER_COLOR[MAX_PLAYERS] = {
    0xFF9F0A, 0x30D158, 0x0A84FF, 0xFF375F, 0xBF5AF2, 0x40C8E0, 0xFFD60A, 0xFF6B3D,
};

#define C_HIT     0x16A34A
#define C_PASS    0xEA8A00
#define C_TIMEUP  0xDC2626
#define C_CARD    0x1C1C1E
#define C_DIM     0x8E8E93

#define GLYPH_TROPHY "\xEF\x82\x91"
#define GLYPH_CLOCK  "\xEF\x80\x97"

#define PREF_BEST    "adv_best%d"
#define PREF_TIME    "adv_time"
#define PREF_NP      "adv_np"
#define PREF_VOICE   "adv_voice"
#define PREF_ROT     "adv_rot"
#define PREF_SEEN    "adv_seen_%s"

/* ==========================================================================
 * State
 * ========================================================================== */

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root, *page;
    lv_timer_t *timer;
    bool       closing, hidden;
    int        scr, go;
    uint32_t   last_ms, act_ms, back_ms;

    ad_bank_t  bank;
    bool       have_bank;
    ad_pick_t  pick;
    char       lang[3];
    bool       voice, voice_ok;
    int        time_i, rot_mode;
    int        best[3];
    ad_draw_t  draw;

    /* the game: players and their totals */
    int        np, turn, cat;
    int        total[MAX_PLAYERS], rounds[MAX_PLAYERS];
    bool       game_on;

    /* the round */
    int        phase;
    int32_t    left_ms, round_ms, ph_ms, count_ms;
    int        word;                      /* bank index on screen */
    int        rw[MAX_ROUND_W];           /* words of the round, in order */
    uint8_t    rres[MAX_ROUND_W];         /* 1 hit, 2 pass */
    int        rn, hits;
    int        quarter, last_sec;
    bool       dirty, standing, new_record;
    int32_t    wait_ms;
    int        draw_max;              /* ms, the slowest frame of the round */
    ad_tilt_t  tilt;

    /* development */
    int        auto_pct, force_q, hold_ms, time_s;
    uint32_t   auto_ms;
} adv_t;

static adv_t S;

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

static int env_int(const char *name, int dflt)
{
    const char *v = getenv(name);
    return v && v[0] ? atoi(v) : dflt;
}

static lv_color_t dark(uint32_t c, int keep)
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

static lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int h, uint32_t color, lv_event_cb_t cb, intptr_t ud)
{
    lv_obj_t *b = box(p, x, y, w, h, color, 18);
    lv_obj_set_style_bg_color(b, dark(color, 150), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)ud);
    return b;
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

static void beep(int hz, int ms)
{
    aos_hal_beep(hz, ms);
}

static void say(const char *s)
{
    if (S.voice && S.voice_ok) {
        aos_hal_say_lang(s, S.lang);
    }
}

static void player_name(int i, char *out, int len)
{
    snprintf(out, (size_t)len, _("Jugador %d"), i + 1);
}

static int round_secs(void)
{
    return S.time_s > 0 ? S.time_s : TIMES[S.time_i];
}

/* ==========================================================================
 * Preferences
 * ========================================================================== */

static void load_prefs(void)
{
    int32_t v;
    for (int i = 0; i < 3; i++) {
        char key[24];
        snprintf(key, sizeof key, PREF_BEST, TIMES[i]);
        S.best[i] = aos_hal_pref_get_i32(key, &v) && v > 0 ? (int)v : 0;
    }
    S.time_i = aos_hal_pref_get_i32(PREF_TIME, &v) && v >= 0 && v < 3 ? (int)v : 1;
    S.np = aos_hal_pref_get_i32(PREF_NP, &v) && v >= 1 && v <= MAX_PLAYERS ? (int)v : 1;
    S.voice = aos_hal_pref_get_i32(PREF_VOICE, &v) && v == 1;
    S.rot_mode = aos_hal_pref_get_i32(PREF_ROT, &v) && v >= 0 && v <= ROT_FLIP ? (int)v : ROT_AUTO;
    if (S.have_bank) {
        char key[24], seen[AD_MAX_W / 4 + 16];
        snprintf(key, sizeof key, PREF_SEEN, S.lang);
        if (aos_hal_pref_get_str(key, seen, sizeof seen)) {
            ad_seen_load(&S.pick, &S.bank, seen);
        }
    }
}

static void save_seen(void)
{
    if (!S.have_bank) {
        return;
    }
    char key[24], seen[AD_MAX_W / 4 + 16];
    snprintf(key, sizeof key, PREF_SEEN, S.lang);
    ad_seen_save(&S.pick, &S.bank, seen, sizeof seen);
    aos_hal_pref_set_str(key, seen);
}

/* ==========================================================================
 * Pages
 * ========================================================================== */

static void on_gesture(lv_event_t *e);

static void new_page(void)
{
    ad_draw_show(&S.draw, false);
    if (S.page) {
        lv_obj_delete(S.page);
    }
    S.page = lv_obj_create(S.root);
    lv_obj_remove_style_all(S.page);
    lv_obj_set_size(S.page, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(S.page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(S.page, LV_OPA_COVER, 0);
    lv_obj_remove_flag(S.page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(S.page, on_gesture, LV_EVENT_GESTURE, NULL);
}

static void reset_game(void)
{
    memset(S.total, 0, sizeof S.total);
    memset(S.rounds, 0, sizeof S.rounds);
    S.turn = 0;
    S.game_on = false;
    ad_pick_new_game(&S.pick);
}

/* --- the menu: players, time, settings, and the categories ---------------- */

static void on_players(lv_event_t *e)
{
    (void)e;
    S.np = S.np % MAX_PLAYERS + 1;
    aos_hal_pref_set_i32(PREF_NP, S.np);
    reset_game();
    S.go = SCR_MENU;
}

static void on_time(lv_event_t *e)
{
    (void)e;
    S.time_i = (S.time_i + 1) % 3;
    aos_hal_pref_set_i32(PREF_TIME, S.time_i);
    S.go = SCR_MENU;
}

static void on_go_settings(lv_event_t *e)
{
    (void)e;
    S.go = SCR_SETTINGS;
}

static void on_cat(lv_event_t *e)
{
    if (S.closing || !S.have_bank) {
        return;
    }
    S.cat = (int)(intptr_t)lv_event_get_user_data(e);
    if (!S.game_on) {
        reset_game();
    }
    S.go = SCR_TURN;
}

static void chip(lv_obj_t *p, int x, int w, const char *glyph, const char *label, lv_event_cb_t cb)
{
    lv_obj_t *b = button(p, x, 62, w, 50, C_CARD, cb, 0);
    lv_obj_set_style_radius(b, 25, 0);
    char buf[48];
    snprintf(buf, sizeof buf, "%s%s%s", glyph, glyph[0] ? "  " : "", label);
    lv_obj_t *l = text(b, buf, &aos_montserrat_20, lv_color_white());
    lv_obj_center(l);
}

static void build_menu(void)
{
    new_page();
    lv_obj_t *p = S.page;

    lv_obj_t *t = text(p, _("Adiviná quién soy"), &aos_montserrat_28, lv_color_white());
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 18);

    char buf[48];
    snprintf(buf, sizeof buf, S.np == 1 ? _("1 jugador") : _("%d jugadores"), S.np);
    chip(p, 16, 150, "", buf, on_players);
    snprintf(buf, sizeof buf, "%d s", TIMES[S.time_i]);
    chip(p, 174, 112, GLYPH_CLOCK, buf, on_time);
    chip(p, 294, 58, LV_SYMBOL_SETTINGS, "", on_go_settings);

    int top = 124;
    if (S.game_on) {
        char who[32];
        player_name(S.turn, who, sizeof who);
        snprintf(buf, sizeof buf, _("Le toca a %s"), who);
        lv_obj_t *l = text(p, buf, &aos_montserrat_16, lv_color_hex(PLAYER_COLOR[S.turn]));
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, top);
        top += 24;
    }
    int rowh = S.game_on ? 66 : 72, gap = S.game_on ? 6 : 8;
    for (int i = 0; i < AD_CATS; i++) {
        int x = 16 + (i % 2) * 172, y = top + (i / 2) * (rowh + gap);
        lv_obj_t *b = button(p, x, y, 164, rowh, CAT_COLOR[i], on_cat, i);
        lv_obj_set_style_bg_grad_color(b, dark(CAT_COLOR[i], 120), 0);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
        if (!S.have_bank) {
            lv_obj_set_style_opa(b, LV_OPA_40, 0);
        }
        const char *name = _(CAT_NAME[i]);
        const lv_font_t *f = text_h(name, &aos_montserrat_20, 148) > 50 ? &aos_montserrat_16 : &aos_montserrat_20;
        lv_obj_t *l = text_w(b, name, f, lv_color_white(), 148);
        lv_obj_center(l);
    }
    if (!S.have_bank) {
        lv_obj_t *l = text_w(p, _("Falta adivina.pak en la tarjeta"), &aos_montserrat_16,
                             lv_color_hex(0xFF453A), 330);
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -6);
    }
    S.scr = SCR_MENU;
}

/* --- settings ------------------------------------------------------------- */

static void on_voice(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    S.voice = lv_obj_has_state(sw, LV_STATE_CHECKED);
    aos_hal_pref_set_i32(PREF_VOICE, S.voice ? 1 : 0);
    if (S.voice) {
        say(_("¡Bien!"));
    } else {
        aos_hal_say_stop();
    }
}

static void on_rot(lv_event_t *e)
{
    S.rot_mode = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_pref_set_i32(PREF_ROT, S.rot_mode);
    S.go = SCR_SETTINGS;
}

static void build_settings(void)
{
    new_page();
    lv_obj_t *p = S.page;
    lv_obj_t *t = text(p, _("Ajustes"), &aos_montserrat_28, lv_color_white());
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 18);

    /* how it is played, in two lines with their colours */
    lv_obj_t *h = box(p, 16, 60, 336, 92, C_CARD, 18);
    char buf[96];
    snprintf(buf, sizeof buf, LV_SYMBOL_DOWN "  %s", _("Hacia abajo: acierto"));
    lv_obj_t *l1 = text(h, buf, &aos_montserrat_20, lv_color_hex(0x4ADE80));
    lv_obj_align(l1, LV_ALIGN_TOP_LEFT, 16, 14);
    snprintf(buf, sizeof buf, LV_SYMBOL_UP "  %s", _("Hacia arriba: paso"));
    lv_obj_t *l2 = text(h, buf, &aos_montserrat_20, lv_color_hex(0xFFB340));
    lv_obj_align(l2, LV_ALIGN_TOP_LEFT, 16, 52);

    /* which way up the word goes */
    lv_obj_t *ol = text(p, _("La palabra en la frente"), &aos_montserrat_16, lv_color_hex(C_DIM));
    lv_obj_align(ol, LV_ALIGN_TOP_LEFT, 22, 164);
    static const char *const ROT_NAME[3] = { N_("Automática"), N_("Normal"), N_("Invertida") };
    for (int i = 0; i < 3; i++) {
        uint32_t c = i == S.rot_mode ? 0x0A84FF : C_CARD;
        lv_obj_t *b = button(p, 16 + i * 114, 188, 108, 50, c, on_rot, i);
        lv_obj_set_style_radius(b, 14, 0);
        const char *rn = _(ROT_NAME[i]);
        const lv_font_t *rf = text_h(rn, &aos_montserrat_16, 100) > 24 ? &aos_montserrat_14 : &aos_montserrat_16;
        lv_obj_t *l = text_w(b, rn, rf, lv_color_white(), 100);
        lv_obj_center(l);
    }

    /* the voice */
    lv_obj_t *row = box(p, 16, 252, 336, 60, C_CARD, 18);
    lv_obj_t *vl = text(row, _("Voz"), &aos_montserrat_20, lv_color_white());
    if (S.voice_ok) {
        lv_obj_align(vl, LV_ALIGN_LEFT_MID, 16, 0);
    } else {
        lv_obj_align(vl, LV_ALIGN_TOP_LEFT, 16, 8);
        lv_obj_t *nv = text(row, _("No hay voz en la tarjeta"), &aos_montserrat_14, lv_color_hex(C_DIM));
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

    /* the records, one per length of round */
    lv_obj_t *rl = text(p, _("Récords de una ronda"), &aos_montserrat_16, lv_color_hex(C_DIM));
    lv_obj_align(rl, LV_ALIGN_TOP_LEFT, 22, 326);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = box(p, 16 + i * 114, 350, 108, 56, C_CARD, 14);
        snprintf(buf, sizeof buf, "%d s", TIMES[i]);
        lv_obj_t *a = text(b, buf, &aos_montserrat_14, lv_color_hex(C_DIM));
        lv_obj_align(a, LV_ALIGN_TOP_MID, 0, 6);
        snprintf(buf, sizeof buf, GLYPH_TROPHY " %d", S.best[i]);
        lv_obj_t *v = text(b, S.best[i] ? buf : GLYPH_TROPHY " -", &aos_montserrat_20,
                           lv_color_hex(S.best[i] ? 0xFFD60A : C_DIM));
        lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -6);
    }
    if (S.have_bank) {
        snprintf(buf, sizeof buf, _("%d palabras"), S.bank.count);
        lv_obj_t *f = text(p, buf, &aos_montserrat_14, lv_color_hex(0x6E6E76));
        lv_obj_align(f, LV_ALIGN_TOP_MID, 0, 418);
    }
    S.scr = SCR_SETTINGS;
}

/* --- whose turn: put it on the forehead ------------------------------------ */

static void on_ready(lv_event_t *e)
{
    (void)e;
    S.go = SCR_PLAY;
}

static void build_turn(void)
{
    new_page();
    lv_obj_t *p = S.page;
    uint32_t pc = S.np > 1 ? PLAYER_COLOR[S.turn] : CAT_COLOR[S.cat];
    char buf[96], who[32];

    lv_obj_t *c = text(p, _(CAT_NAME[S.cat]), &aos_montserrat_20, lv_color_hex(CAT_COLOR[S.cat]));
    lv_obj_set_style_text_color(c, lv_color_mix(lv_color_hex(CAT_COLOR[S.cat]), lv_color_white(), 160), 0);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 20);
    if (S.np > 1) {
        player_name(S.turn, who, sizeof who);
        lv_obj_t *n = text(p, who, &aos_montserrat_36, lv_color_hex(pc));
        lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 50);
    } else {
        snprintf(buf, sizeof buf, "%s %d s", GLYPH_CLOCK, round_secs());
        lv_obj_t *n = text(p, buf, &aos_montserrat_36, lv_color_white());
        lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 50);
    }
    lv_obj_t *hint = text_w(p, _("Ponete el reloj en la frente, con la pantalla hacia los demás."),
                            &aos_montserrat_20, lv_color_white(), 320);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 104);

    lv_obj_t *h = box(p, 16, 194, 336, 92, C_CARD, 18);
    snprintf(buf, sizeof buf, LV_SYMBOL_DOWN "  %s", _("Hacia abajo: acierto"));
    lv_obj_t *l1 = text(h, buf, &aos_montserrat_20, lv_color_hex(0x4ADE80));
    lv_obj_align(l1, LV_ALIGN_TOP_LEFT, 16, 14);
    snprintf(buf, sizeof buf, LV_SYMBOL_UP "  %s", _("Hacia arriba: paso"));
    lv_obj_t *l2 = text(h, buf, &aos_montserrat_20, lv_color_hex(0xFFB340));
    lv_obj_align(l2, LV_ALIGN_TOP_LEFT, 16, 52);

    lv_obj_t *b = button(p, 16, 314, 336, 96, pc, on_ready, 0);
    lv_obj_set_style_radius(b, 26, 0);
    lv_obj_set_style_bg_grad_color(b, dark(pc, 140), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_t *bl = text(b, _("¡Listo!"), &aos_montserrat_36, lv_color_white());
    lv_obj_center(bl);
    S.scr = SCR_TURN;
}

/* --- the round -------------------------------------------------------------- */

static void finish_round(void);

static int quarter_now(void)
{
    if (S.force_q >= 0) {
        return S.force_q & 3;
    }
    if (S.rot_mode == ROT_NORMAL) return 0;
    if (S.rot_mode == ROT_FLIP) return 2;
    return ad_tilt_quarter(&S.tilt, S.quarter);
}

static void next_word(void)
{
    S.word = ad_pick_next(&S.pick, &S.bank, S.cat);
    S.phase = PH_WORD;
    S.ph_ms = 0;
    S.dirty = true;
}

static void read_imu(void)
{
    aos_imu_t m;
    if (aos_hal_imu_read(&m)) {
        ad_tilt_feed(&S.tilt, m.ax, m.ay, m.az, now_ms());
    }
}

static void start_round(void)
{
    new_page();
    lv_obj_add_flag(S.page, LV_OBJ_FLAG_HIDDEN);
    ad_draw_show(&S.draw, true);
    ad_tilt_init(&S.tilt);
    read_imu();
    S.quarter = 0;
    S.quarter = quarter_now();
    S.round_ms = S.left_ms = round_secs() * 1000;
    S.phase = PH_COUNT;
    S.count_ms = 0;
    S.ph_ms = 0;
    S.rn = 0;
    S.hits = 0;
    S.word = -1;
    S.last_sec = -1;
    S.wait_ms = 0;
    S.draw_max = 0;
    S.standing = true;
    S.new_record = false;
    S.dirty = true;
    S.auto_ms = 0;
    if (S.voice && S.voice_ok) {
        aos_hal_say_prepare(S.lang);
    }
    ad_tilt_cal_begin(&S.tilt);
    S.scr = SCR_PLAY;
    aos_hal_log("adivina", "round: player %d, %s, %d s, %d words in the category (uptime %lu ms)",
                S.turn + 1, AD_CAT_CODE[S.cat], round_secs(),
                S.cat == AD_MIX ? S.bank.count : S.bank.per_cat[S.cat], (unsigned long)now_ms());
}

static void record(int res)
{
    if (S.word < 0) {
        return;
    }
    if (S.rn < MAX_ROUND_W) {
        S.rw[S.rn] = S.word;
        S.rres[S.rn] = (uint8_t)res;
        S.rn++;
    }
    if (res == 1) {
        S.hits++;
    }
}

static void on_nod(int ev)
{
    if (ev == AD_TILT_DOWN) {
        record(1);
        S.phase = PH_HIT;
        if (S.voice && S.voice_ok) {
            say(_("¡Bien!"));
        } else {
            beep(880, 60);
            beep(1320, 110);
        }
    } else {
        record(2);
        S.phase = PH_PASS;
        beep(330, 140);
    }
    S.ph_ms = 0;
    S.dirty = true;
    aos_hal_log("adivina", "%s at %d.%d s, %.0f deg from neutral (%.0f)",
                ev == AD_TILT_DOWN ? "hit" : "pass", (int)((S.round_ms - S.left_ms) / 1000),
                (int)((S.round_ms - S.left_ms) / 100 % 10), (double)ad_tilt_delta(&S.tilt),
                (double)S.tilt.neutral);
}

/* the frame the others read */
static void draw_round(void)
{
    ad_draw_t *d = &S.draw;
    char buf[96], up[96];
    uint32_t bg;
    const char *big = NULL;
    const char *small = NULL;
    float maxs = 3.0f;

    switch (S.phase) {
    case PH_COUNT: bg = CAT_COLOR[S.cat]; break;
    case PH_HIT:   bg = C_HIT; break;
    case PH_PASS:  bg = C_PASS; break;
    case PH_TIMEUP: bg = C_TIMEUP; break;
    default:       bg = CAT_COLOR[S.cat]; break;
    }
    ad_draw_begin(d, S.quarter, lv_color_hex(bg));
    int W = d->lw, H = d->lh;

    /* the top: time left and hits */
    if (S.phase != PH_COUNT) {
        int s = (S.left_ms + 999) / 1000;
        bool hurry = s <= 10 && S.phase != PH_TIMEUP;
        ad_draw_rect(d, 14, 14, 116, 50, 25, hurry ? lv_color_hex(0xFFFFFF) : lv_color_black(),
                     hurry ? LV_OPA_COVER : LV_OPA_30);
        snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
        ad_draw_text(d, buf, &aos_montserrat_28, hurry ? lv_color_hex(C_TIMEUP) : lv_color_white(),
                     14, 24, 116, LV_TEXT_ALIGN_CENTER);
        ad_draw_rect(d, W - 110, 14, 96, 50, 25, lv_color_black(), LV_OPA_30);
        snprintf(buf, sizeof buf, LV_SYMBOL_OK " %d", S.hits);
        ad_draw_text(d, buf, &aos_montserrat_28, lv_color_white(), W - 110, 24, 96, LV_TEXT_ALIGN_CENTER);
    }

    int bx = 16, by = 74, bw = W - 32, bh = H - 74 - 66;
    switch (S.phase) {
    case PH_COUNT: {
        int s = (COUNT_MS - S.count_ms + 999) / 1000;
        if (s < 1) s = 1;
        snprintf(up, sizeof up, "%d", s);
        big = up;
        maxs = 4.0f;
        if (S.np > 1) {
            char who[32];
            player_name(S.turn, who, sizeof who);
            ad_draw_text(d, who, &aos_montserrat_28, lv_color_white(), 0, 22, W, LV_TEXT_ALIGN_CENTER);
        }
        small = S.tilt.vertical < 0.6f ? _("Ponelo de pie en la frente") : _("¡Preparados!");
        break;
    }
    case PH_HIT:
        ad_word_upper(_("¡Bien!"), up, sizeof up);
        big = up;
        maxs = 2.4f;
        break;
    case PH_PASS:
        ad_word_upper(_("Paso"), up, sizeof up);
        big = up;
        maxs = 2.4f;
        break;
    case PH_TIMEUP:
        ad_word_upper(_("¡Tiempo!"), up, sizeof up);
        big = up;
        maxs = 2.4f;
        break;
    default:
        if (S.word >= 0) {
            ad_word_upper(S.bank.item[S.word].w, up, sizeof up);
            big = up;
        }
        small = _(CAT_NAME[S.cat]);
        break;
    }
    if (big) {
        ad_draw_word(d, big, aos_font_huge, bx, by, bw, bh, lv_color_white(), maxs);
    }
    if ((S.phase == PH_HIT || S.phase == PH_PASS) && S.word >= 0) {
        ad_word_plain(S.bank.item[S.word].w, buf, sizeof buf);
        small = buf;
    }
    if (small) {
        ad_draw_text(d, small, &aos_montserrat_20, lv_color_mix(lv_color_white(), lv_color_hex(bg), 220),
                     16, H - 52, W - 32, LV_TEXT_ALIGN_CENTER);
    }
    /* the time as a bar along the bottom */
    if (S.phase != PH_COUNT && S.round_ms > 0) {
        int bw2 = (int)((int64_t)(W - 32) * S.left_ms / S.round_ms);
        ad_draw_rect(d, 16, H - 14, W - 32, 6, 3, lv_color_black(), LV_OPA_30);
        if (bw2 > 0) {
            ad_draw_rect(d, 16, H - 14, bw2, 6, 3, lv_color_white(), LV_OPA_COVER);
        }
    }
    ad_draw_end(d);
}

static void round_tick(int32_t dt)
{
    read_imu();
    uint32_t now = now_ms();

    if (S.phase == PH_COUNT) {
        S.count_ms += dt;
        int q = quarter_now();
        if (q != S.quarter) {
            S.quarter = q;
            S.dirty = true;
        }
        int s = (COUNT_MS - S.count_ms + 999) / 1000;
        if (s != S.last_sec) {
            S.last_sec = s;
            S.dirty = true;
            if (s >= 1) {
                beep(660, 70);
            }
        }
        if (S.count_ms >= COUNT_MS - 700 && S.tilt.cal_n < 0) {
            ad_tilt_cal_begin(&S.tilt);
        }
        if (S.count_ms < COUNT_MS - 700) {
            /* the calibration takes only the last 0.7 s, with it already on */
            S.tilt.cal_n = -1;
        }
        bool standing = S.tilt.vertical >= 0.6f;
        if (standing != S.standing) {
            S.standing = standing;
            S.dirty = true;         /* the hint changes */
        }
        if (S.count_ms >= COUNT_MS) {
            if (!standing && S.wait_ms < COUNT_WAIT_MS && S.force_q < 0 && S.auto_pct <= 0) {
                /* lying flat: "1" again, for a while, until it stands on the
                 * forehead; the calibration starts over with it */
                S.wait_ms += dt;
                S.count_ms = COUNT_MS - 700;
                S.tilt.cal_n = -1;
                goto draw;
            }
            ad_tilt_cal_end(&S.tilt, now);
            beep(1320, 200);
            aos_hal_log("adivina", "go: neutral %.0f deg, standing %.2f, quarter %d",
                        (double)S.tilt.neutral, (double)S.tilt.vertical, S.quarter);
            S.last_sec = -1;
            S.auto_ms = now;
            next_word();
        }
        goto draw;
    }

    /* the clock runs in every phase but the end */
    if (S.phase != PH_TIMEUP) {
        if (S.hold_ms > 0 && S.round_ms - S.left_ms >= S.hold_ms) {
            goto draw;               /* ADV_HOLD: frozen for a picture */
        }
        S.left_ms -= dt;
        int s = (S.left_ms + 999) / 1000;
        if (s != S.last_sec) {
            S.last_sec = s;
            S.dirty = true;
            if (s <= 5 && s > 0) {
                beep(1046, 30);
            }
        }
        if (S.left_ms <= 0) {
            S.left_ms = 0;
            S.phase = PH_TIMEUP;
            S.ph_ms = 0;
            S.dirty = true;
            beep(523, 120);
            beep(392, 120);
            beep(262, 320);
            say(_("¡Tiempo!"));
            goto draw;
        }
    }
    S.ph_ms += dt;

    int ev = ad_tilt_event(&S.tilt, now);
    if (S.auto_pct > 0 && S.phase == PH_WORD && now - S.auto_ms >= AUTO_MS) {
        S.auto_ms = now;
        ev = (int)(ad_rand(&S.pick) % 100) < S.auto_pct ? AD_TILT_DOWN : AD_TILT_UP;
        S.tilt.armed = false;
        S.tilt.fired_ms = now;
        S.tilt.back_ms = 0;
    }
    switch (S.phase) {
    case PH_WORD:
        if (ev != AD_TILT_NONE) {
            on_nod(ev);
        }
        break;
    case PH_HIT:
    case PH_PASS:
        /* next word once the colour has shown and the head is back */
        if (S.ph_ms >= FEEDBACK_MS && (ad_tilt_ready(&S.tilt) || S.auto_pct > 0 ||
                                       S.ph_ms >= 4000)) {
            if (S.auto_pct > 0) {
                S.tilt.armed = true;
            }
            next_word();
        }
        break;
    case PH_TIMEUP:
        if (S.ph_ms >= TIMEUP_MS) {
            finish_round();
            return;
        }
        break;
    }

draw:
    if (S.dirty) {
        S.dirty = false;
        uint32_t t0 = now_ms();
        draw_round();
        uint32_t took = now_ms() - t0;
        if ((int)took > S.draw_max) {
            S.draw_max = (int)took;
        }
    }
}

/* --- the round's result ------------------------------------------------------ */

static void on_result_next(lv_event_t *e)
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    if (what == 0) {
        S.go = S.np > 1 ? SCR_BOARD : SCR_TURN;
    } else {
        S.go = SCR_MENU;
    }
}

static void finish_round(void)
{
    aos_hal_say_stop();
    S.total[S.turn] += S.hits;
    S.rounds[S.turn]++;
    S.game_on = S.np > 1;
    int ti = -1;
    for (int i = 0; i < 3; i++) {
        if (TIMES[i] == round_secs() && S.time_s <= 0) {
            ti = i;
        }
    }
    if (ti >= 0 && S.hits > S.best[ti]) {
        S.best[ti] = S.hits;
        S.new_record = S.hits > 0;
        char key[24];
        snprintf(key, sizeof key, PREF_BEST, TIMES[ti]);
        aos_hal_pref_set_i32(key, S.hits);
    }
    save_seen();
    aos_hal_log("adivina", "round over: %d hits, %d passed, record %d (uptime %lu ms)", S.hits,
                S.rn - S.hits, ti >= 0 ? S.best[ti] : -1, (unsigned long)now_ms());
    uint32_t fi = 0, fp = 0;
    aos_hal_heap_info(&fi, &fp);
    aos_hal_log("adivina", "slowest frame %d ms; heap internal %lu, psram %lu free", S.draw_max,
                (unsigned long)fi, (unsigned long)fp);
    S.go = SCR_RESULT;
}

static void build_result(void)
{
    new_page();
    lv_obj_t *p = S.page;
    char buf[96];
    uint32_t pc = S.np > 1 ? PLAYER_COLOR[S.turn] : CAT_COLOR[S.cat];

    if (S.np > 1) {
        player_name(S.turn, buf, sizeof buf);
    } else {
        snprintf(buf, sizeof buf, "%s", _(CAT_NAME[S.cat]));
    }
    lv_obj_t *t = text(p, buf, &aos_montserrat_20, lv_color_mix(lv_color_hex(pc), lv_color_white(), 200));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 14);

    snprintf(buf, sizeof buf, "%d", S.hits);
    lv_obj_t *n = text(p, buf, aos_font_huge, lv_color_white());
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 38);
    snprintf(buf, sizeof buf, "%s", S.hits == 1 ? _("acierto") : _("aciertos"));
    lv_obj_t *nl = text(p, buf, &aos_montserrat_16, lv_color_hex(C_DIM));
    lv_obj_align(nl, LV_ALIGN_TOP_MID, 0, 94);
    if (S.new_record) {
        snprintf(buf, sizeof buf, GLYPH_TROPHY "  %s", _("¡Récord!"));
        lv_obj_t *r = text(p, buf, &aos_montserrat_16, lv_color_hex(0xFFD60A));
        lv_obj_align(r, LV_ALIGN_TOP_RIGHT, -20, 52);
    }

    /* the words, in the order they came */
    lv_obj_t *list = lv_obj_create(p);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 16, 120);
    lv_obj_set_size(list, 336, 236);
    lv_obj_set_style_bg_color(list, lv_color_hex(0x111114), 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(list, 18, 0);
    lv_obj_set_style_pad_all(list, 10, 0);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    if (S.rn == 0) {
        lv_obj_t *l = text_w(list, _("Ninguna palabra"), &aos_montserrat_20, lv_color_hex(C_DIM), 316);
        (void)l;
    }
    for (int i = 0; i < S.rn; i++) {
        bool hit = S.rres[i] == 1;
        char w[64];
        ad_word_plain(S.bank.item[S.rw[i]].w, w, sizeof w);
        snprintf(buf, sizeof buf, "%s  %s", hit ? LV_SYMBOL_OK : LV_SYMBOL_NEXT, w);
        lv_obj_t *l = text(list, buf, &aos_montserrat_20, lv_color_hex(hit ? 0x4ADE80 : 0xFFB340));
        lv_obj_set_width(l, 316);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    }

    if (S.np > 1) {
        lv_obj_t *b = button(p, 16, 368, 336, 64, pc, on_result_next, 0);
        lv_obj_t *bl = text(b, _("Seguir"), &aos_montserrat_28, lv_color_white());
        lv_obj_center(bl);
    } else {
        lv_obj_t *b = button(p, 16, 368, 216, 64, pc, on_result_next, 0);
        snprintf(buf, sizeof buf, LV_SYMBOL_REFRESH "  %s", _("Otra"));
        lv_obj_t *bl = text(b, buf, &aos_montserrat_28, lv_color_white());
        lv_obj_center(bl);
        lv_obj_t *m = button(p, 240, 368, 112, 64, C_CARD, on_result_next, 1);
        lv_obj_t *ml = text(m, _("Menú"), &aos_montserrat_20, lv_color_white());
        lv_obj_center(ml);
    }
    if (S.voice && S.voice_ok) {
        snprintf(buf, sizeof buf, S.hits == 1 ? _("Un acierto") : _("%d aciertos"), S.hits);
        say(buf);
    }
    S.scr = SCR_RESULT;
}

/* --- the game's table ---------------------------------------------------------- */

static void on_board(lv_event_t *e)
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    S.go = what == 0 ? SCR_TURN : what == 1 ? SCR_MENU : SCR_FINAL;
}

static void build_board(void)
{
    /* the turn passes on */
    S.turn = (S.turn + 1) % S.np;
    new_page();
    lv_obj_t *p = S.page;
    char buf[64];
    lv_obj_t *t = text(p, _("Puntos"), &aos_montserrat_28, lv_color_white());
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 14);

    int best = 0;
    for (int i = 0; i < S.np; i++) {
        if (S.total[i] > best) best = S.total[i];
    }
    int rowh = S.np > 5 ? 30 : 40;
    for (int i = 0; i < S.np; i++) {
        int y = 56 + i * (rowh + 4);
        bool next = i == S.turn;
        lv_obj_t *r = box(p, 16, y, 336, rowh, next ? 0x2C2C2E : C_CARD, 12);
        lv_obj_t *dot = box(r, 12, rowh / 2 - 7, 14, 14, PLAYER_COLOR[i], LV_RADIUS_CIRCLE);
        (void)dot;
        player_name(i, buf, sizeof buf);
        lv_obj_t *nl = text(r, buf, &aos_montserrat_20, lv_color_white());
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 36, 0);
        if (best > 0 && S.total[i] == best) {
            lv_obj_t *tr = text(r, GLYPH_TROPHY, &aos_montserrat_16, lv_color_hex(0xFFD60A));
            lv_obj_align(tr, LV_ALIGN_RIGHT_MID, -64, 0);
        }
        snprintf(buf, sizeof buf, "%d", S.total[i]);
        lv_obj_t *sl = text(r, buf, &aos_montserrat_20, lv_color_hex(PLAYER_COLOR[i]));
        lv_obj_align(sl, LV_ALIGN_RIGHT_MID, -14, 0);
    }

    char who[32];
    player_name(S.turn, who, sizeof who);
    snprintf(buf, sizeof buf, _("Vuelta %d"), S.rounds[S.turn] + 1);
    lv_obj_t *vl = text(p, buf, &aos_montserrat_16, lv_color_hex(C_DIM));
    lv_obj_align(vl, LV_ALIGN_TOP_MID, 0, 270);
    snprintf(buf, sizeof buf, LV_SYMBOL_PLAY "  %s", who);
    lv_obj_t *b = button(p, 16, 296, 336, 64, PLAYER_COLOR[S.turn], on_board, 0);
    lv_obj_t *bl = text(b, buf, &aos_montserrat_28, lv_color_white());
    lv_obj_center(bl);
    lv_obj_t *c = button(p, 16, 368, 164, 60, C_CARD, on_board, 1);
    lv_obj_t *cl = text_w(c, _("Otra categoría"), &aos_montserrat_16, lv_color_white(), 150);
    lv_obj_center(cl);
    lv_obj_t *f = button(p, 188, 368, 164, 60, C_CARD, on_board, 2);
    lv_obj_t *fl = text_w(f, _("Terminar"), &aos_montserrat_20, lv_color_hex(0xFF6961), 150);
    lv_obj_center(fl);
    S.scr = SCR_BOARD;
}

/* --- the end of a game ----------------------------------------------------------- */

static void on_final(lv_event_t *e)
{
    (void)e;
    reset_game();
    S.go = SCR_MENU;
}

static void build_final(void)
{
    new_page();
    lv_obj_t *p = S.page;
    char buf[96];
    int order[MAX_PLAYERS];
    for (int i = 0; i < S.np; i++) order[i] = i;
    for (int i = 1; i < S.np; i++) {           /* by total, the earlier first on a tie */
        int v = order[i], j = i - 1;
        while (j >= 0 && S.total[order[j]] < S.total[v]) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = v;
    }
    int top = S.total[order[0]], winners = 0;
    for (int i = 0; i < S.np; i++) {
        if (S.total[i] == top) winners++;
    }

    lv_obj_t *g = text(p, GLYPH_TROPHY, aos_font_huge, lv_color_hex(0xFFD60A));
    lv_obj_align(g, LV_ALIGN_TOP_MID, 0, 16);
    if (winners == 1) {
        char who[32];
        player_name(order[0], who, sizeof who);
        snprintf(buf, sizeof buf, _("¡Ganó %s!"), who);
    } else {
        snprintf(buf, sizeof buf, "%s", _("¡Empate!"));
    }
    lv_obj_t *w = text_w(p, buf, &aos_montserrat_28,
                         lv_color_hex(winners == 1 ? PLAYER_COLOR[order[0]] : 0xFFFFFF), 336);
    lv_obj_align(w, LV_ALIGN_TOP_MID, 0, 76);

    int rowh = S.np > 5 ? 28 : 36;
    for (int k = 0; k < S.np; k++) {
        int i = order[k];
        int y = 124 + k * (rowh + 4);
        lv_obj_t *r = box(p, 16, y, 336, rowh, C_CARD, 10);
        snprintf(buf, sizeof buf, "%d.", k + 1);
        lv_obj_t *pl = text(r, buf, &aos_montserrat_16, lv_color_hex(C_DIM));
        lv_obj_align(pl, LV_ALIGN_LEFT_MID, 12, 0);
        player_name(i, buf, sizeof buf);
        lv_obj_t *nl = text(r, buf, &aos_montserrat_20, lv_color_hex(PLAYER_COLOR[i]));
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 44, 0);
        snprintf(buf, sizeof buf, S.rounds[i] == 1 ? _("%d en 1 ronda") : _("%d en %d rondas"),
                 S.total[i], S.rounds[i]);
        lv_obj_t *sl = text(r, buf, &aos_montserrat_16, lv_color_white());
        lv_obj_align(sl, LV_ALIGN_RIGHT_MID, -12, 0);
    }
    lv_obj_t *b = button(p, 16, 372, 336, 60, 0x0A84FF, on_final, 0);
    lv_obj_t *bl = text(b, _("Nueva partida"), &aos_montserrat_28, lv_color_white());
    lv_obj_center(bl);
    S.scr = SCR_FINAL;
}

/* ==========================================================================
 * Going back: a swipe to the right or the button
 * ========================================================================== */

static bool go_back(void)
{
    uint32_t now = now_ms();
    if (now - S.back_ms < 500) {
        return true;                /* the same swipe, seen twice (the chip and LVGL) */
    }
    if (S.scr == SCR_MENU) {
        return S.go != SCR_NONE;    /* out of the app, unless a page is coming */
    }
    S.back_ms = now;
    aos_hal_say_stop();
    switch (S.scr) {
    case SCR_PLAY:
        save_seen();
        S.go = SCR_TURN;            /* the round is dropped; the same player again */
        return true;
    case SCR_RESULT:
        S.go = S.np > 1 ? SCR_BOARD : SCR_MENU;
        return true;
    case SCR_FINAL:
        reset_game();
        S.go = SCR_MENU;
        return true;
    default:
        S.go = SCR_MENU;
        return true;
    }
}

static void on_gesture(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in || S.scr == SCR_PLAY) {
        return;
    }
    if (lv_indev_get_gesture_dir(in) == LV_DIR_RIGHT) {
        if (!go_back()) {
            aos_ui_back();
        }
    }
}

/* ==========================================================================
 * The timer
 * ========================================================================== */

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (S.closing || S.hidden) {
        return;
    }
    uint32_t now = now_ms();
    int32_t dt = (int32_t)(now - S.last_ms);
    S.last_ms = now;
    if (dt > 500 || dt < 0) {
        dt = 500;               /* a slow frame (a write to the card) still counts; a pause does not */
    }
    /* the touch chip's swipes (NO_SWIPE leaves them to the app) */
    int g = aos_ui_take_gesture();
    if (g == AOS_TOUCH_GESTURE_RIGHT && S.scr != SCR_PLAY) {
        if (!go_back()) {
            aos_ui_back();
            return;
        }
    }
    if (S.go != SCR_NONE) {
        int go = S.go;
        S.go = SCR_NONE;
        if (getenv("ADV_TRACE")) {
            aos_hal_log("adivina", "screen %d -> %d at %lu ms", S.scr, go, (unsigned long)now);
        }
        switch (go) {
        case SCR_MENU:     build_menu(); break;
        case SCR_SETTINGS: build_settings(); break;
        case SCR_TURN:     build_turn(); break;
        case SCR_PLAY:     start_round(); break;
        case SCR_RESULT:   build_result(); break;
        case SCR_BOARD:    build_board(); break;
        case SCR_FINAL:    build_final(); break;
        }
        return;
    }
    if (S.scr == SCR_PLAY) {
        round_tick(dt);
    }
    if (S.scr != SCR_MENU && S.scr != SCR_SETTINGS) {
        if (now - S.act_ms > 1000) {
            S.act_ms = now;
            aos_hal_activity();     /* a game keeps the screen on: nobody touches it */
        }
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
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    const char *want = getenv("ADV_LANG");
    if (!want || !want[0]) {
        want = aos_i18n_current();
    }
    if (!want || !want[0]) {
        want = "es";
    }
    char path[160];
    snprintf(path, sizeof path, "%.120s/adivina.pak", aos_hal_path_apps());
    S.have_bank = ad_bank_load(&S.bank, path, want);
    snprintf(S.lang, sizeof S.lang, "%s", S.have_bank ? S.bank.code : "es");
    S.voice_ok = aos_hal_say_has(S.lang);
    if (!ad_draw_init(&S.draw, root)) {
        aos_hal_log("adivina", "no memory for the screen buffers");
        S.have_bank = false;
    }

    uint32_t seed = (uint32_t)env_int("ADV_SEED", 0);
    if (!seed) {
        seed = now_ms() * 2654435761u ^ (uint32_t)lv_rand(0, 0x7FFFFFFF);
    }
    ad_pick_init(&S.pick, seed);
    load_prefs();
    S.auto_pct = env_int("ADV_AUTO", 0);
    S.force_q = env_int("ADV_QUARTER", -1);
    S.hold_ms = env_int("ADV_HOLD", 0);
    S.time_s = env_int("ADV_TIME", 0);
    int np = env_int("ADV_PLAYERS", 0);
    if (np >= 1 && np <= MAX_PLAYERS) {
        S.np = np;
    }
    S.cat = env_int("ADV_CAT", AD_MIX);
    if (S.cat < 0 || S.cat >= AD_CATS) {
        S.cat = AD_MIX;
    }
    aos_hal_log("adivina", "%d words in %s, voice %s", S.bank.count, S.lang, S.voice_ok ? "yes" : "no");

    S.last_ms = S.act_ms = now_ms();
    S.timer = lv_timer_create(timer_cb, 33, NULL);
    build_menu();

    const char *scr = getenv("ADV_SCREEN");
    if (scr && scr[0] && S.have_bank) {
        if (!strcmp(scr, "settings")) {
            S.go = SCR_SETTINGS;
        } else if (!strcmp(scr, "turn")) {
            S.go = SCR_TURN;
        } else if (!strcmp(scr, "play")) {
            S.go = SCR_PLAY;
        } else if (!strcmp(scr, "board") || !strcmp(scr, "final")) {
            /* a made-up game half way */
            for (int i = 0; i < S.np; i++) {
                S.total[i] = (int)(ad_rand(&S.pick) % 12);
                S.rounds[i] = 1;
            }
            S.game_on = true;
            S.turn = S.np - 1;
            S.go = !strcmp(scr, "board") ? SCR_BOARD : SCR_FINAL;
        } else if (!strcmp(scr, "result")) {
            for (int i = 0; i < 9; i++) {
                S.word = ad_pick_next(&S.pick, &S.bank, S.cat);
                record(i % 3 == 2 ? 2 : 1);
            }
            S.round_ms = round_secs() * 1000;
            S.go = SCR_RESULT;
        }
    }
    return &S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    S.closing = true;
    aos_hal_say_stop();
    if (S.scr == SCR_PLAY) {
        save_seen();
    }
    if (S.timer) {
        lv_timer_delete(S.timer);
        S.timer = NULL;
    }
    lv_obj_clean(S.root);
    S.page = NULL;
    ad_draw_free(&S.draw);
    ad_bank_free(&S.bank);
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
    S.last_ms = now_ms();
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return go_back();
}

/* the button: during a round a click does nothing (the hand holds the case
 * against the forehead and may press it); a long press drops the round */
static bool button_cb(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (S.scr != SCR_PLAY) {
        return false;
    }
    if (action == AOS_BUTTON_LONG) {
        go_back();
    }
    return true;
}

static bool adv_init(aos_app_t *app)
{
    app->desc.id       = "demo.adivina";
    app->desc.name     = "Adiviná";
    app->desc.icon     = "?";
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, AD_ICON, sizeof AD_ICON);
    app->desc.color_a  = 0xB8264F;
    app->desc.color_b  = 0x3A0A2A;
    app->desc.order    = 186;
    /* the swipe back is ours: on the forehead a finger on the glass must not
     * leave the game */
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE;
    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->show    = show;
    app->back    = back;
    app->button  = button_cb;
    return true;
}

AOS_APP_ENTRY(adv_init);
