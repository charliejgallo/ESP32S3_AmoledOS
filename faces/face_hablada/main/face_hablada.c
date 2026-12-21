/*
 * AmoledOS - Talking: the time, large, and said out loud at a tap.
 *
 * The first of the accessibility faces. The hours and the minutes stacked,
 * each pair of digits ~140 px tall (Rubik Medium, carried in the .so: the
 * firmware's largest font is 48 px and scaling it blurs it), white on black,
 * the day and the date below. **A tap anywhere** says the time in the
 * watch's language, as a person says it ("Son las diez y cuarto", "Es ist
 * halb elf": hablada_phrase.h); a second tap while it speaks cuts it short.
 * The long press is still the picker, and the swipes are the system's.
 *
 * With no voice for the language (Portuguese has none; or the card has no
 * /tts), it says the time with tones instead, as a minute repeater does:
 * low ones for the hours (1 to 12), high ones for the five minutes; and a
 * small line at the bottom says where the voice comes from.
 *
 * The voice is loaded ahead (aos_hal_say_prepare()) when the face is made
 * and every 20 s while it is lit on the screen, so a tap is answered at
 * once; dimmed, or under an app, it is let go (30 s after the last call the
 * firmware frees it, ~2 MB of PSRAM).
 *
 * From its page in the portal (face_hablada.cfg beside the face, key=value):
 *   h24=1|0      24 hours, or 12 with AM/PM: then the part of the day is
 *                said too ("de la tarde", "in the evening");
 *   hora=0|1     say the time by itself on the hour (not in do not disturb);
 *   fecha=0|1    the date after the time;
 *   color=normal|amarillo|blanco|invertido
 *                white and cyan; all yellow; all white; black on white.
 * Read when the face is made, when the screen lights and every 10 s lit.
 *
 * Still: LVGL labels changed once a minute, no frame(). Dimmed, only the
 * hours and the minutes, in grey.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"

#include "hablada_phrase.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FACE_ID     "face.hablada"
#define CFG_FILE    "face_hablada.cfg"

#define W           368
#define H           448
#define Y_HOURS     12
#define Y_MINUTES   164
#define Y_DAY       314
#define Y_DATE      350
#define Y_NOTE      398

#define PREPARE_MS  20000       /* the firmware lets the voice go after 30 s */
#define CFG_MS      10000
#define GRACE_MS    1200        /* after a say(), "speaking" even before busy() is */

LV_FONT_DECLARE(hab_big);
LV_FONT_DECLARE(hab_date);

typedef struct {
    uint32_t bg, hours, minutes, day, date, note;
} pal_t;

static const struct {
    const char *key;
    pal_t       p;
} PALS[] = {
    { "normal",    { 0x000000, 0xFFFFFF, 0x64D2FF, 0xFFFFFF, 0xE0E0E0, 0xFFB340 } },
    { "amarillo",  { 0x000000, 0xFFE600, 0xFFE600, 0xFFE600, 0xFFE600, 0xFFE600 } },
    { "blanco",    { 0x000000, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF } },
    { "invertido", { 0xFFFFFF, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 } },
};
#define N_PALS      (int)(sizeof(PALS) / sizeof(PALS[0]))
#define C_AOD       0x9A9A9A

typedef struct {
    bool h24, hourly, date;
    int  pal;
} cfg_t;

/* the tones of the repeater */
typedef struct {
    uint16_t hz, ms, step;      /* step: to the next tone */
} tone_t;
#define MAX_TONES   26

typedef struct {
    lv_obj_t   *bg, *hours, *minutes, *ampm, *day, *date, *note;
    cfg_t       cfg;
    char        cfg_sig[96];
    uint32_t    cfg_ms;
    bool        aod;
    int         drawn;          /* the minute of the day drawn, -1 none */
    int         drawn_day;
    char        code[AOS_LANG_CODE_MAX];
    int         lang;           /* HP_*, -1 for none */
    bool        voice;
    uint32_t    prep_ms;
    bool        prepared;
    int         said_hour;      /* the hour said on the hour */
    uint32_t    said_ms;        /* when a say() went out, 0 none */
    uint32_t    said_len;
    bool        talk_shown;
    lv_timer_t *timer;          /* the tones */
    tone_t      tones[MAX_TONES];
    int         ntones, itone;
#ifdef AOS_SIM_BUILTIN
    int         sim_base;       /* HABLADA_HORA, seconds of the day, -1 none */
    uint32_t    sim_t0;
#endif
} hab_t;

static uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static void now_tm(hab_t *s, struct tm *t)
{
    aos_hal_time_now(t);
#ifdef AOS_SIM_BUILTIN
    if (s->sim_base >= 0) {
        int sec = (s->sim_base + (int)((up_ms() - s->sim_t0) / 1000)) % 86400;
        t->tm_hour = sec / 3600;
        t->tm_min = sec / 60 % 60;
        t->tm_sec = sec % 60;
    }
#else
    (void)s;
#endif
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
                return;
            }
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static int pal_by_key(const char *v)
{
    for (int i = 0; i < N_PALS; i++) {
        if (strcmp(v, PALS[i].key) == 0) {
            return i;
        }
    }
    return 0;
}

/* Returns whether the settings differ from the ones read last time. */
static bool cfg_load(hab_t *s)
{
    char path[128], txt[96];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (s->cfg_sig[0] && strcmp(txt[0] ? txt : "-", s->cfg_sig) == 0) {
        return false;
    }
    snprintf(s->cfg_sig, sizeof(s->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &s->cfg;
    c->h24 = true;
    c->hourly = false;
    c->date = false;
    c->pal = 0;
    char *line = txt;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') {
            line[--n] = '\0';
        }
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            if (strcmp(k, "h24") == 0) {
                c->h24 = atoi(v) != 0;
            } else if (strcmp(k, "hora") == 0) {
                c->hourly = atoi(v) != 0;
            } else if (strcmp(k, "fecha") == 0) {
                c->date = atoi(v) != 0;
            } else if (strcmp(k, "color") == 0) {
                c->pal = pal_by_key(v);
            }
        }
        line = next;
    }
#ifdef AOS_SIM_BUILTIN
    /* development switches: getenv() is always NULL on the board */
    const char *e;
    if ((e = getenv("HABLADA_H24"))) c->h24 = atoi(e) != 0;
    if ((e = getenv("HABLADA_HORARIA"))) c->hourly = atoi(e) != 0;
    if ((e = getenv("HABLADA_FECHA"))) c->date = atoi(e) != 0;
    if ((e = getenv("HABLADA_COLOR"))) c->pal = pal_by_key(e);
#endif
    return true;
}

/* -------------------------------------------------------------------------- */
/* The voice                                                                  */
/* -------------------------------------------------------------------------- */

static bool has_voice(const char *code)
{
#ifdef AOS_SIM_BUILTIN
    /* The simulator pretends to es, en and de. HABLADA_VOCES="es,fr,it" says
     * which the card has instead ("" none: the tones). */
    const char *e = getenv("HABLADA_VOCES");
    if (e) {
        return code[0] && strstr(e, code) != NULL;
    }
#endif
    return aos_hal_say_has(code);
}

/* The language the watch is in, and whether there is a voice for it. */
static bool lang_update(hab_t *s)
{
    const char *cur = aos_i18n_current();
    if (!cur) {
        cur = "es";
    }
    if (strcmp(cur, s->code) == 0) {
        return false;
    }
    snprintf(s->code, sizeof(s->code), "%s", cur);
    s->lang = hp_lang(cur);
    s->voice = s->lang >= 0 && s->lang < HP_NVOICE && has_voice(hp_code(s->lang));
    s->prepared = false;
    return true;
}

static void prepare(hab_t *s)
{
    if (s->voice) {
        aos_hal_say_prepare(hp_code(s->lang));
        s->prepared = true;
    }
    s->prep_ms = up_ms();
}

static bool tones_on(hab_t *s)
{
    return s->timer != NULL;
}

static bool talking(hab_t *s)
{
    if (tones_on(s)) {
        return true;
    }
    if (!s->said_ms) {
        return false;
    }
#ifdef AOS_SIM_BUILTIN
    /* the simulator's voice is a printf and is never busy: as long as the
     * board would take, about 13 letters a second */
    return up_ms() - s->said_ms < GRACE_MS + s->said_len * 75;
#else
    return aos_hal_say_busy() || up_ms() - s->said_ms < GRACE_MS;
#endif
}

static void tones_stop(hab_t *s)
{
    if (s->timer) {
        lv_timer_delete(s->timer);
        s->timer = NULL;
    }
}

static void tone_tick(lv_timer_t *t)
{
    hab_t *s = lv_timer_get_user_data(t);
    if (s->itone >= s->ntones) {
        tones_stop(s);
        return;
    }
    const tone_t *k = &s->tones[s->itone++];
    if (k->hz) {
        aos_hal_beep(k->hz, k->ms);
    }
    lv_timer_set_period(t, k->step);
}

static void tone_add(hab_t *s, uint16_t hz, uint16_t ms, uint16_t step)
{
    if (s->ntones < MAX_TONES) {
        s->tones[s->ntones++] = (tone_t){ hz, ms, step };
    }
}

/* A minute repeater: low tones for the hours, high ones for the five
 * minutes, a pause between. */
static void tones_say(hab_t *s, int h, int m)
{
    tones_stop(s);
    s->ntones = s->itone = 0;
    int hours = hp_h12(h), fives = m / 5;
    for (int i = 0; i < hours; i++) {
        tone_add(s, 660, 230, i + 1 < hours ? 480 : 1000);
    }
    for (int i = 0; i < fives; i++) {
        tone_add(s, 1760, 80, 260);
    }
#ifdef AOS_SIM_BUILTIN
    printf("[hablada] tones: %d low, %d high (%02d:%02d)\n", hours, fives, h, m);
    fflush(stdout);
#endif
    s->timer = lv_timer_create(tone_tick, 60, s);
}

/* Says the time now: the voice, or the tones without one. */
static void say_time(hab_t *s, bool with_date)
{
    struct tm t;
    now_tm(s, &t);
    lang_update(s);
    if (s->voice) {
        char text[240];
        hp_time(s->lang, t.tm_hour, t.tm_min, !s->cfg.h24, text, sizeof(text));
        if (with_date) {
            size_t n = strlen(text);
            if (n + 2 < sizeof(text)) {
                text[n++] = ' ';
                hp_date(s->lang, t.tm_wday, t.tm_mday, t.tm_mon, text + n, sizeof(text) - n);
            }
        }
        if (aos_hal_say_lang(text, hp_code(s->lang))) {
            s->said_ms = up_ms();
            if (!s->said_ms) {
                s->said_ms = 1;
            }
            s->said_len = (uint32_t)strlen(text);
            s->prep_ms = up_ms();
            return;
        }
        /* the voice went away (the card out): the tones */
        s->voice = false;
    }
    tones_say(s, t.tm_hour, t.tm_min);
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static void note_text(hab_t *s)
{
    if (s->aod) {
        lv_obj_add_flag(s->note, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const char *txt = NULL;
    if (talking(s)) {
        txt = LV_SYMBOL_VOLUME_MAX;
    } else if (!s->voice) {
        txt = s->lang >= 0 && s->lang < HP_NVOICE ? _("Sin voz: se baja de la Tienda del portal")
                                                  : _("Sin voz para este idioma: la hora en tonos");
    }
    s->talk_shown = talking(s);
    if (!txt) {
        lv_obj_add_flag(s->note, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_set_style_text_font(s->note, txt[0] == LV_SYMBOL_VOLUME_MAX[0] ? aos_font_title : aos_font_small, 0);
    lv_label_set_text(s->note, txt);
    lv_obj_remove_flag(s->note, LV_OBJ_FLAG_HIDDEN);
}

static void colours(hab_t *s)
{
    const pal_t *p = &PALS[s->cfg.pal].p;
    lv_obj_set_style_bg_color(s->bg, lv_color_hex(s->aod ? 0x000000 : p->bg), 0);
    lv_obj_set_style_text_color(s->hours, lv_color_hex(s->aod ? C_AOD : p->hours), 0);
    lv_obj_set_style_text_color(s->minutes, lv_color_hex(s->aod ? C_AOD : p->minutes), 0);
    lv_obj_set_style_text_color(s->ampm, lv_color_hex(s->aod ? C_AOD : p->hours), 0);
    lv_obj_set_style_text_color(s->day, lv_color_hex(p->day), 0);
    lv_obj_set_style_text_color(s->date, lv_color_hex(p->date), 0);
    lv_obj_set_style_text_color(s->note, lv_color_hex(p->note), 0);
    if (s->aod) {
        lv_obj_add_flag(s->day, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s->date, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s->day, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s->date, LV_OBJ_FLAG_HIDDEN);
    }
    note_text(s);
}

static void draw_time(hab_t *s, const struct tm *t, bool force)
{
    int minute = t->tm_hour * 60 + t->tm_min;
    if (!force && minute == s->drawn && t->tm_yday == s->drawn_day) {
        return;
    }
    s->drawn = minute;
    s->drawn_day = t->tm_yday;
    char buf[64];
    if (s->cfg.h24) {
        snprintf(buf, sizeof(buf), "%02d", t->tm_hour);
        lv_obj_add_flag(s->ampm, LV_OBJ_FLAG_HIDDEN);
    } else {
        snprintf(buf, sizeof(buf), "%d", hp_h12(t->tm_hour));
        lv_label_set_text(s->ampm, t->tm_hour < 12 ? "AM" : "PM");
        lv_obj_remove_flag(s->ampm, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(s->hours, buf);
    snprintf(buf, sizeof(buf), "%02d", t->tm_min);
    lv_label_set_text(s->minutes, buf);
    if (!s->cfg.h24) {
        /* AM/PM beside the hours' top right, inside the screen */
        int32_t hw = 0;
        for (const char *c = lv_label_get_text(s->hours); *c; c++) {
            hw += lv_font_get_glyph_width(&hab_big, (uint32_t)(uint8_t)*c, 0);
        }
        int32_t x = (W + hw) / 2 + 6;
        if (x > W - 52) {
            x = W - 52;
        }
        lv_obj_set_pos(s->ampm, x, Y_HOURS + 18);
    }

    char day[40], date[64];
    if (!hp_date_lines(s->lang, t->tm_wday, t->tm_mday, t->tm_mon, day, sizeof(day), date, sizeof(date))) {
        snprintf(day, sizeof(day), "%s", aos_day_name(t->tm_wday));
        snprintf(date, sizeof(date), "%d %s", t->tm_mday, aos_month_name(t->tm_mon));
    }
    lv_label_set_text(s->day, day);
    lv_label_set_text(s->date, date);
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, W);
    lv_obj_set_pos(l, 0, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_label_set_text(l, "");
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    hab_t *s = lv_malloc_zeroed(sizeof(hab_t));
    if (!s) {
        return NULL;
    }
    s->drawn = -1;
    s->drawn_day = -1;
    s->lang = -1;
#ifdef AOS_SIM_BUILTIN
    s->sim_base = -1;
    s->sim_t0 = up_ms();
    const char *hora = getenv("HABLADA_HORA");
    int hh, mm, ss = 0;
    if (hora && sscanf(hora, "%d:%d:%d", &hh, &mm, &ss) >= 2) {
        s->sim_base = (hh * 3600 + mm * 60 + ss) % 86400;
    }
#endif
    cfg_load(s);
    s->cfg_ms = up_ms();
    lang_update(s);

    s->bg = lv_obj_create(root);
    lv_obj_remove_style_all(s->bg);
    lv_obj_set_size(s->bg, W, H);
    lv_obj_set_style_bg_opa(s->bg, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s->bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s->bg, LV_OBJ_FLAG_SCROLLABLE);

    s->hours = label(s->bg, &hab_big, Y_HOURS);
    s->minutes = label(s->bg, &hab_big, Y_MINUTES);
    s->ampm = lv_label_create(s->bg);
    lv_obj_set_style_text_font(s->ampm, &hab_date, 0);
    lv_label_set_text(s->ampm, "");
    lv_obj_remove_flag(s->ampm, LV_OBJ_FLAG_CLICKABLE);
    s->day = label(s->bg, &hab_date, Y_DAY);
    s->date = label(s->bg, &hab_date, Y_DATE);
    s->note = label(s->bg, aos_font_small, Y_NOTE);
    lv_obj_set_width(s->note, W - 40);
    lv_obj_set_x(s->note, 20);
    lv_label_set_long_mode(s->note, LV_LABEL_LONG_MODE_WRAP);

    struct tm t;
    now_tm(s, &t);
    s->said_hour = t.tm_min == 0 ? t.tm_hour : -1;
    draw_time(s, &t, true);
    colours(s);
    prepare(s);
    return s;
}

static void refresh(void *ctx, const struct tm *tm_now)
{
    (void)tm_now;
    hab_t *s = ctx;
    if (!s) {
        return;
    }
    struct tm t;
    now_tm(s, &t);
    uint32_t now = up_ms();

    if (!s->aod && now - s->cfg_ms > CFG_MS) {
        s->cfg_ms = now;
        if (cfg_load(s)) {
            draw_time(s, &t, true);
            colours(s);
        }
    }
    if (lang_update(s)) {
        draw_time(s, &t, true);
        note_text(s);
    }
    draw_time(s, &t, false);

    /* on the hour, by itself: dimmed or under an app too, not in do not disturb */
    if (t.tm_min != 0) {
        s->said_hour = -1;
    } else if (s->said_hour != t.tm_hour) {
        s->said_hour = t.tm_hour;
        if (s->cfg.hourly && !aos_hal_notif_dnd_active() && !talking(s)) {
            say_time(s, false);
        }
    }

    /* the voice kept ready while the face is lit on the screen */
    if (!s->aod && aos_watchface_live() && (!s->prepared || now - s->prep_ms > PREPARE_MS)) {
        prepare(s);
    }
    if (!s->aod && talking(s) != s->talk_shown) {
        note_text(s);
    }
}

static void set_aod(void *ctx, bool aod)
{
    hab_t *s = ctx;
    if (!s || s->aod == aod) {
        return;
    }
    s->aod = aod;
    struct tm t;
    now_tm(s, &t);
    if (!aod) {
        s->cfg_ms = up_ms();
        cfg_load(s);
        lang_update(s);
        prepare(s);
    }
    draw_time(s, &t, true);
    colours(s);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    hab_t *s = ctx;
    if (!s || what != AOS_FACE_TOUCH_TAP || s->aod) {
        return false;                   /* the long press opens the picker */
    }
    if (talking(s)) {
        /* a second tap cuts it short */
        tones_stop(s);
        if (s->said_ms) {
            aos_hal_say_stop();
            s->said_ms = 0;
        }
#ifdef AOS_SIM_BUILTIN
        printf("[hablada] stop\n");
        fflush(stdout);
#endif
    } else {
        say_time(s, s->cfg.date);
    }
    note_text(s);
    return true;
}

static void destroy(void *ctx)
{
    hab_t *s = ctx;
    if (!s) {
        return;
    }
    /* what is being said is left to finish: the firmware owns it */
    tones_stop(s);
    lv_free(s);
}

static bool hablada_get(aos_watchface_t *face)
{
    face->id      = FACE_ID;
    face->name    = N_("Hablada");
    face->create  = create;
    face->refresh = refresh;
    face->set_aod = set_aod;
    face->destroy = destroy;
    face->flags   = AOS_FACE_FLAG_TOUCH;
    face->touch   = touch;
    return true;
}

AOS_FACE_ENTRY(hablada_get);
