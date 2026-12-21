/*
 * Habitos - a log of habits, weight or mood, with streaks and a chart.
 *
 * The list marks today with one tap on a habit's circle; the rest of the row
 * opens the habit: two weeks as a chart, any of those days to change, and the
 * streak. The habits themselves are defined on the portal page
 * (web/habitos.html), which also shows the long history.
 *
 * The data are three text files in <card>/data; the format and the rule that
 * keeps the watch and the page from overwriting each other are in hb_core.h.
 */
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "hb_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* -------------------------------------------------------------------------- */
/* Geometry. The root is 368 x 418 (the status bar takes 30). The touch panel  */
/* reports nothing below root y=360: whatever is tapped ends above it.          */

#define SCR_W       AOS_SCREEN_W
#define SCR_H       418
#define TOUCH_MAX   360

#define LIST_Y      44
#define ROW_W       344
#define ROW_H       76
#define ROW_PITCH   84
#define BTN_D       60
#define SPARK_N     7

#define DAYS        14          /* the detail's chart */
#define CHART_X     14
#define CHART_Y     72
#define CHART_W     340
#define COL_W       24
#define COL_X0      ((CHART_W - DAYS * COL_W) / 2)
#define BAR_BASE    150         /* bars end here, inside a column */
#define BAR_MAX     132
#define COL_H       182

#define EDIT_Y      290
#define EDIT_H      62

#define TICK_MS     250
#define FLUSH_MS    800         /* a burst of taps is one write */
#define POLL_MS     3000        /* how often the page's files are looked at */
#define MAX_FILE    (512 * 1024)
#define MAX_PEND    48

static const uint32_t MOOD_COLOR[6] = { 0x3A3A3C, 0xFF453A, 0xFF9F0A, 0xFFD60A, 0x9BE15D, 0x30D158 };

/* -------------------------------------------------------------------------- */

typedef struct {
    lv_obj_t *row, *btn, *arc, *lbl, *face, *name, *sub;
    lv_obj_t *spark[SPARK_N];
} row_t;

typedef struct {
    lv_obj_t *box, *eye[2], *smile, *flat;
    int32_t   d;
} face_t;

typedef struct {
    int16_t h;
    int32_t day;
} pend_t;

typedef struct {
    hb_data_t data;
    char      p_defs[160], p_watch[160], p_web[160];
    time_t    mt_defs, mt_web;
    off_t     sz_defs, sz_web;
    uint32_t  polled_ms;

    int32_t   today;
    bool      time_ok;

    pend_t    pend[MAX_PEND];
    int       npend;
    uint32_t  pend_ms;
    int       own_lines;

    /* the list */
    lv_obj_t *page, *list, *list_title, *list_cont, *empty, *note;
    row_t     rows[HB_MAX_HABITS];
    face_t    row_face[HB_MAX_HABITS];
    int       nrows;

    /* the detail */
    lv_obj_t *det, *d_title, *d_sub, *chart, *goal_line, *vline, *d_day, *d_foot;
    lv_obj_t *col[DAYS], *bar[DAYS], *dnum[DAYS];
    lv_point_precise_t vpts[DAYS];
    lv_obj_t *ed[HB_TYPES];
    lv_obj_t *chk_btn, *chk_lbl;
    lv_obj_t *cnt_lbl;
    lv_obj_t *val_btn, *val_lbl;
    lv_obj_t *mood_btn[5];
    face_t    mood_face[5];
    int       cur;              /* habit open, -1 = the list */
    int32_t   sel;              /* the day being edited */

    lv_timer_t *timer;
    bool      closing;
} hb_t;

static hb_t *S;

/* -------------------------------------------------------------------------- */
/* Small helpers                                                               */

static void set_hidden(lv_obj_t *o, bool hidden)
{
    if (hidden) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color,
                      int32_t x, int32_t y, int32_t w, int32_t h, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                        uint32_t color, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 3, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    }
    return b;
}

static lv_obj_t *centered_label(lv_obj_t *parent, const char *s, const lv_font_t *font,
                                uint32_t color)
{
    lv_obj_t *l = aos_label(parent, s, font, lv_color_hex(color));
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(l);
    return l;
}

static uint32_t dim(uint32_t rgb, int keep)       /* keep: 0..256 */
{
    uint32_t r = ((rgb >> 16) & 0xFF) * (uint32_t)keep / 256;
    uint32_t g = ((rgb >> 8) & 0xFF) * (uint32_t)keep / 256;
    uint32_t b = (rgb & 0xFF) * (uint32_t)keep / 256;
    return (r << 16) | (g << 8) | b;
}

/* -------------------------------------------------------------------------- */
/* A mood face: a disc, two eyes, and a mouth that is an arc or a line.        */

static void face_make(face_t *f, lv_obj_t *parent, int32_t d)
{
    f->d = d;
    f->box = plain(parent);
    lv_obj_set_size(f->box, d, d);
    lv_obj_center(f->box);
    lv_obj_set_style_radius(f->box, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(f->box, LV_OPA_COVER, 0);

    int32_t e = d / 9 < 3 ? 3 : d / 9;
    for (int i = 0; i < 2; i++) {
        f->eye[i] = plain(f->box);
        lv_obj_set_size(f->eye[i], e, e + e / 2);
        lv_obj_set_style_radius(f->eye[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(f->eye[i], lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(f->eye[i], LV_OPA_COVER, 0);
        lv_obj_align(f->eye[i], LV_ALIGN_CENTER, (i ? 1 : -1) * d / 6, -d / 7);
    }
    f->smile = lv_arc_create(f->box);
    lv_obj_remove_style_all(f->smile);
    lv_obj_remove_flag(f->smile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(f->smile, d / 2, d / 2);
    lv_obj_set_style_arc_width(f->smile, e < 3 ? 3 : e - 1, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(f->smile, lv_color_hex(0x000000), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(f->smile, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(f->smile, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_arc_set_bg_angles(f->smile, 0, 360);

    f->flat = plain(f->box);
    lv_obj_set_size(f->flat, d / 3, e < 3 ? 3 : e - 1);
    lv_obj_set_style_radius(f->flat, 2, 0);
    lv_obj_set_style_bg_color(f->flat, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(f->flat, LV_OPA_COVER, 0);
    lv_obj_align(f->flat, LV_ALIGN_CENTER, 0, d / 5);
}

static void face_set(face_t *f, int mood)
{
    if (mood < 1 || mood > 5) {
        mood = 3;
    }
    int32_t d = f->d;       /* not the width: before a layout pass it is 0 */
    lv_obj_set_style_bg_color(f->box, lv_color_hex(MOOD_COLOR[mood]), 0);
    set_hidden(f->flat, mood != 3);
    set_hidden(f->smile, mood == 3);
    /* LVGL's angles: 0 = three o'clock, clockwise. A smile is the bottom of a
     * circle under the eyes; a frown the top of one further down. */
    int span = (mood == 5 || mood == 1) ? 70 : 45;
    if (mood > 3) {
        lv_arc_set_angles(f->smile, (uint32_t)(90 - span), (uint32_t)(90 + span));
        lv_obj_align(f->smile, LV_ALIGN_CENTER, 0, -d / 30);
    } else if (mood < 3) {
        lv_arc_set_angles(f->smile, (uint32_t)(270 - span), (uint32_t)(270 + span));
        lv_obj_align(f->smile, LV_ALIGN_CENTER, 0, d / 3);
    }
}

/* -------------------------------------------------------------------------- */
/* Time                                                                        */

static void clock_read(int32_t *today, hb_stamp_t *stamp)
{
    struct tm tm;
    aos_hal_time_now(&tm);
    int y = tm.tm_year + 1900;
    S->time_ok = y >= 2024;
    if (today) {
        *today = hb_day(y, tm.tm_mon + 1, tm.tm_mday);
    }
    if (stamp) {
        stamp->d = y * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
        stamp->t = tm.tm_hour * 10000 + tm.tm_min * 100 + tm.tm_sec;
    }
}

static const char *const WDAY[7] = {
    N_("dom"), N_("lun"), N_("mar"), N_("mié"), N_("jue"), N_("vie"), N_("sáb"),
};

static void day_name(int32_t day, char *out, size_t n)
{
    if (day == S->today) {
        snprintf(out, n, "%s", _("Hoy"));
    } else if (day == S->today - 1) {
        snprintf(out, n, "%s", _("Ayer"));
    } else {
        int y, m, d;
        hb_civil(day, &y, &m, &d);
        snprintf(out, n, "%s %d/%d", _(WDAY[hb_wday(day)]), d, m);
    }
}

/* -------------------------------------------------------------------------- */
/* Files                                                                       */

static char *read_file(const char *path, size_t *len)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0 || st.st_size > MAX_FILE) {
        return NULL;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    char *buf = hb_alloc((size_t)st.st_size + 1);
    size_t n = buf ? fread(buf, 1, (size_t)st.st_size, f) : 0;
    fclose(f);
    if (buf) {
        buf[n] = '\0';
    }
    *len = n;
    return buf;
}

static bool write_file(const char *path, const char *data, size_t len)
{
    /* to a temporary and renamed: a card pulled mid-write leaves the old one */
    char tmp[176];
    snprintf(tmp, sizeof tmp, "%.160s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        return false;
    }
    bool ok = fwrite(data, 1, len, f) == len;
    ok &= fclose(f) == 0;
    if (!ok) {
        remove(tmp);
        return false;
    }
    remove(path);           /* FAT's rename does not overwrite */
    return rename(tmp, path) == 0;
}

static void file_sig(const char *path, time_t *mt, off_t *sz)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        *mt = st.st_mtime;
        *sz = st.st_size;
    } else {
        *mt = 0;
        *sz = -1;
    }
}

/* The four examples, when there is no habits file: one of each kind, named in
 * the watch's language. The page owns the file from then on. */
static void write_defaults(void)
{
    hb_def_t d[4];
    memset(d, 0, sizeof d);
    snprintf(d[0].id, HB_ID_LEN, "caminar");
    snprintf(d[0].name, HB_NAME_LEN, "%s", _("Caminar"));
    d[0].type = HB_CHECK;  d[0].step = 100; d[0].color = 0;
    snprintf(d[1].id, HB_ID_LEN, "agua");
    snprintf(d[1].name, HB_NAME_LEN, "%s", _("Agua"));
    snprintf(d[1].unit, HB_UNIT_LEN, "%s", _("vasos"));
    d[1].type = HB_COUNT;  d[1].step = 100; d[1].goal = 800; d[1].color = 1;
    snprintf(d[2].id, HB_ID_LEN, "peso");
    snprintf(d[2].name, HB_NAME_LEN, "%s", _("Peso"));
    snprintf(d[2].unit, HB_UNIT_LEN, "kg");
    d[2].type = HB_VALUE;  d[2].step = 10;  d[2].dec = 1; d[2].color = 2;
    snprintf(d[3].id, HB_ID_LEN, "animo");
    snprintf(d[3].name, HB_NAME_LEN, "%s", _("Ánimo"));
    d[3].type = HB_MOOD;   d[3].step = 100; d[3].color = 6;
    char buf[1024];
    size_t n = hb_defs_write(d, 4, buf, sizeof buf);
    if (n) {
        write_file(S->p_defs, buf, n);
    }
}

/* Writes what is pending to the watch's own file, one line per change. */
static void flush(void)
{
    if (!S->npend) {
        return;
    }
    char *buf = hb_alloc((size_t)S->npend * 96 + 1);
    size_t len = 0;
    for (int i = 0; buf && i < S->npend; i++) {
        const pend_t *p = &S->pend[i];
        if (p->h < 0 || p->h >= S->data.ndefs) {
            continue;
        }
        hb_rec_t r = { .day = p->day, .habit = p->h, .val = hb_get(&S->data, p->h, p->day) };
        if (!hb_get_stamp(&S->data, p->h, p->day, &r.stamp)) {
            continue;
        }
        len += hb_rec_line(&r, S->data.defs, buf + len, 96);
    }
    FILE *f = len ? fopen(S->p_watch, "ab") : NULL;
    if (f) {
        fwrite(buf, 1, len, f);
        fclose(f);
        S->own_lines += S->npend;
    } else if (len) {
        aos_hal_log("habitos", "cannot write %s", S->p_watch);
    }
    hb_free(buf);
    S->npend = 0;
}

static void load(void)
{
    hb_data_t *d = &S->data;
    size_t len = 0;
    char *txt = read_file(S->p_defs, &len);
    if (!txt) {
        struct stat st;
        if (stat(S->p_defs, &st) != 0) {
            write_defaults();
            txt = read_file(S->p_defs, &len);
        }
    }
    d->ndefs = txt ? hb_defs_parse(txt, len, d->defs, HB_MAX_HABITS) : 0;
    hb_free(txt);

    /* the watch's own file: read, and compacted when most of it is history */
    hb_vec_t w = { 0 }, p = { 0 };
    txt = read_file(S->p_watch, &len);
    int lines = txt ? hb_recs_parse(txt, len, d->defs, d->ndefs, HB_SRC_WATCH, &w) : 0;
    hb_free(txt);
    bool unknown = false;
    for (int i = 0; i < w.n; i++) {
        unknown |= w.v[i].habit < 0;
    }
    hb_recs_reduce(&w, false);
    S->own_lines = lines;
    /* Only when every line belongs to a habit that exists: a habits file cut
     * short must not cost the history of the habits it lost. */
    if (!unknown && d->ndefs > 0 && lines > 2 * w.n + 64) {
        char *out = hb_alloc((size_t)w.n * 96 + 1);
        size_t n = 0;
        for (int i = 0; out && i < w.n; i++) {
            n += hb_rec_line(&w.v[i], d->defs, out + n, 96);
        }
        if (out && write_file(S->p_watch, out, n)) {
            aos_hal_log("habitos", "compacted %d lines to %d", lines, w.n);
            S->own_lines = w.n;
        }
        hb_free(out);
    }

    txt = read_file(S->p_web, &len);
    if (txt) {
        hb_recs_parse(txt, len, d->defs, d->ndefs, HB_SRC_WEB, &p);
    }
    hb_free(txt);
    hb_recs_reduce(&p, false);

    hb_data_build(d, &w, &p);
    hb_vec_free(&w);
    hb_vec_free(&p);

    file_sig(S->p_defs, &S->mt_defs, &S->sz_defs);
    file_sig(S->p_web, &S->mt_web, &S->sz_web);
}

/* -------------------------------------------------------------------------- */
/* Changing a day                                                              */

static void refresh_row(int h);
static void det_refresh(void);

static void set_day(int h, int32_t day, int32_t val)
{
    if (!S->time_ok) {
        aos_ui_toast(_("Poné el reloj en hora para anotar"), 2000);
        return;
    }
    hb_stamp_t now, old;
    clock_read(NULL, &now);
    bool had = hb_get_stamp(&S->data, h, day, &old);
    hb_set(&S->data, h, day, val, hb_stamp_after(now, had ? &old : NULL));

    bool found = false;
    for (int i = 0; i < S->npend; i++) {
        found |= S->pend[i].h == h && S->pend[i].day == day;
    }
    if (!found) {
        if (S->npend == MAX_PEND) {
            flush();
        }
        S->pend[S->npend++] = (pend_t){ (int16_t)h, day };
    }
    S->pend_ms = lv_tick_get();
    refresh_row(h);
    if (S->cur == h) {
        det_refresh();
    }
}

/* -------------------------------------------------------------------------- */
/* Texts                                                                       */

static void streak_text(int h, char *out, size_t n)
{
    int s = hb_streak(&S->data, h, S->today);
    if (s == 1) {
        snprintf(out, n, "%s", _("Racha: 1 día"));
    } else if (s > 1) {
        snprintf(out, n, _("Racha: %d días"), s);
    } else {
        snprintf(out, n, "%s", _("Sin racha"));
    }
}

static void value_text(const hb_def_t *def, int32_t v, bool unit, char *out, size_t n)
{
    char num[16];
    hb_val_fmt(v, def->dec, num, sizeof num);
    if (unit && def->unit[0]) {
        snprintf(out, n, "%s %s", num, def->unit);
    } else {
        snprintf(out, n, "%s", num);
    }
}

/* -------------------------------------------------------------------------- */
/* The list                                                                    */

static void det_open(int h);

static void row_open_cb(lv_event_t *e)
{
    if (S && !S->closing) {
        det_open((int)(intptr_t)lv_event_get_user_data(e));
    }
}

/* The circle: one tap marks today. */
static void row_mark_cb(lv_event_t *e)
{
    if (!S || S->closing) {
        return;
    }
    int h = (int)(intptr_t)lv_event_get_user_data(e);
    const hb_def_t *def = &S->data.defs[h];
    int32_t v = hb_get(&S->data, h, S->today);
    switch (def->type) {
    case HB_CHECK:
        set_day(h, S->today, (v != HB_NONE && v > 0) ? HB_NONE : 100);
        break;
    case HB_COUNT:
        set_day(h, S->today, (v == HB_NONE ? 0 : v) + 100);
        break;
    default:            /* a number or a face is chosen in the detail */
        det_open(h);
        break;
    }
}

static void row_build(int i)
{
    row_t *r = &S->rows[i];
    r->row = button(S->list_cont, (SCR_W - ROW_W) / 2, i * ROW_PITCH, ROW_W, ROW_H, 0x1C1C1E,
                    row_open_cb, (void *)(intptr_t)i);
    lv_obj_set_style_radius(r->row, 22, 0);
    lv_obj_add_flag(r->row, LV_OBJ_FLAG_SCROLL_CHAIN_VER);

    r->btn = button(r->row, 8, (ROW_H - BTN_D) / 2, BTN_D, BTN_D, 0x000000, row_mark_cb,
                    (void *)(intptr_t)i);
    lv_obj_set_style_radius(r->btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(r->btn, 3, 0);
    lv_obj_add_flag(r->btn, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_ext_click_area(r->btn, 6);

    r->arc = lv_arc_create(r->btn);
    lv_obj_remove_style(r->arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(r->arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(r->arc, BTN_D, BTN_D);
    lv_obj_center(r->arc);
    lv_arc_set_bg_angles(r->arc, 0, 360);
    lv_arc_set_rotation(r->arc, 270);
    lv_obj_set_style_arc_width(r->arc, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_width(r->arc, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(r->arc, lv_color_hex(0x2C2C2E), LV_PART_MAIN);
    lv_obj_set_style_pad_all(r->arc, 0, 0);

    face_make(&S->row_face[i], r->btn, BTN_D - 6);
    r->face = S->row_face[i].box;
    r->lbl = centered_label(r->btn, "", aos_font_body, 0xFFFFFF);

    r->name = text(r->row, "", aos_font_body, 0xFFFFFF, 80, 12, 176, 26, LV_TEXT_ALIGN_LEFT);
    r->sub = text(r->row, "", aos_font_small, 0x8E8E93, 80, 42, 178, 22, LV_TEXT_ALIGN_LEFT);
    for (int k = 0; k < SPARK_N; k++) {
        r->spark[k] = plain(r->row);
        lv_obj_set_style_radius(r->spark[k], 3, 0);
        lv_obj_set_style_bg_opa(r->spark[k], LV_OPA_COVER, 0);
    }
}

static void refresh_row(int h)
{
    if (h < 0 || h >= S->nrows) {
        return;
    }
    row_t *r = &S->rows[h];
    const hb_def_t *def = &S->data.defs[h];
    uint32_t col = hb_color(def->color);
    int32_t v = hb_get(&S->data, h, S->today);
    bool done = hb_counts(def, v);
    char buf[64];

    lv_label_set_text(r->name, def->name);
    lv_obj_set_style_text_color(r->name, lv_color_hex(0xFFFFFF), 0);

    /* the circle */
    set_hidden(r->arc, def->type != HB_COUNT);
    set_hidden(r->face, !(def->type == HB_MOOD && v != HB_NONE));
    lv_obj_set_style_border_color(r->btn, lv_color_hex(col), 0);
    lv_obj_set_style_border_width(r->btn, 3, 0);
    lv_obj_set_style_bg_color(r->btn, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_font(r->lbl, aos_font_body, 0);
    lv_obj_set_style_text_color(r->lbl, lv_color_hex(0xFFFFFF), 0);
    switch (def->type) {
    case HB_CHECK:
        if (done) {
            lv_obj_set_style_bg_color(r->btn, lv_color_hex(col), 0);
            lv_obj_set_style_text_color(r->lbl, lv_color_hex(0x000000), 0);
            lv_obj_set_style_text_font(r->lbl, aos_font_title, 0);
        }
        lv_label_set_text(r->lbl, done ? LV_SYMBOL_OK : "");
        break;
    case HB_COUNT: {
        int32_t n = v == HB_NONE ? 0 : v / 100;
        int32_t goal = def->goal > 0 ? def->goal / 100 : 1;
        lv_obj_set_style_border_width(r->btn, 0, 0);
        lv_arc_set_range(r->arc, 0, (int32_t)goal);
        lv_arc_set_value(r->arc, n > goal ? goal : n);
        lv_obj_set_style_arc_color(r->arc, lv_color_hex(col), LV_PART_INDICATOR);
        if (done) {
            lv_obj_set_style_bg_color(r->btn, lv_color_hex(dim(col, 90)), 0);
        }
        snprintf(buf, sizeof buf, "%d", (int)n);
        lv_label_set_text(r->lbl, buf);
        break;
    }
    case HB_VALUE:
        if (v != HB_NONE) {
            value_text(def, v, false, buf, sizeof buf);
            lv_obj_set_style_text_font(r->lbl, strlen(buf) > 4 ? aos_font_small : aos_font_body, 0);
            lv_label_set_text(r->lbl, buf);
        } else {
            lv_label_set_text(r->lbl, LV_SYMBOL_PLUS);
            lv_obj_set_style_text_color(r->lbl, lv_color_hex(col), 0);
        }
        break;
    case HB_MOOD:
        if (v != HB_NONE) {
            face_set(&S->row_face[h], (int)(v / 100));
            lv_obj_set_style_border_width(r->btn, 0, 0);
            lv_label_set_text(r->lbl, "");
        } else {
            lv_label_set_text(r->lbl, LV_SYMBOL_PLUS);
            lv_obj_set_style_text_color(r->lbl, lv_color_hex(col), 0);
        }
        break;
    }

    /* the line below the name */
    if (def->type == HB_VALUE && v == HB_NONE) {
        int32_t last = hb_last_before(&S->data, h, S->today, NULL);
        if (last != HB_NONE) {
            char num[32];
            value_text(def, last, true, num, sizeof num);
            snprintf(buf, sizeof buf, _("Último: %s"), num);
        } else {
            snprintf(buf, sizeof buf, "%s", _("Tocá para anotar"));
        }
    } else if (def->type == HB_COUNT && !done && def->goal > 0) {
        snprintf(buf, sizeof buf, _("%d de %d %s"), (int)(v == HB_NONE ? 0 : v / 100),
                 (int)(def->goal / 100), def->unit);
    } else {
        streak_text(h, buf, sizeof buf);
    }
    lv_label_set_text(r->sub, buf);

    /* the last seven days, as small bars */
    int32_t lo = INT32_MAX, hi = INT32_MIN;
    if (def->type == HB_VALUE) {
        for (int k = 0; k < SPARK_N; k++) {
            int32_t x = hb_get(&S->data, h, S->today - (SPARK_N - 1) + k);
            if (x != HB_NONE) {
                lo = x < lo ? x : lo;
                hi = x > hi ? x : hi;
            }
        }
    }
    for (int k = 0; k < SPARK_N; k++) {
        int32_t x = hb_get(&S->data, h, S->today - (SPARK_N - 1) + k);
        int32_t ht = 4;
        uint32_t c = 0x3A3A3C;
        if (x != HB_NONE) {
            switch (def->type) {
            case HB_CHECK:
                ht = x > 0 ? 34 : 4;
                break;
            case HB_COUNT: {
                int32_t g = def->goal > 0 ? def->goal : 100;
                ht = 4 + 30 * (x > g ? g : x) / g;
                break;
            }
            case HB_VALUE:
                ht = hi > lo ? 10 + 24 * (x - lo) / (hi - lo) : 20;
                break;
            case HB_MOOD:
                ht = 6 + 7 * (x / 100);
                break;
            }
            c = def->type == HB_MOOD ? MOOD_COLOR[(x / 100) < 1 ? 0 : (x / 100) > 5 ? 5 : x / 100]
                                     : (hb_counts(def, x) ? col : dim(col, 110));
            if (def->type == HB_CHECK && x <= 0) {
                c = 0x3A3A3C;
            }
        }
        lv_obj_set_size(r->spark[k], 8, ht);
        lv_obj_set_pos(r->spark[k], 262 + k * 11, 58 - ht);
        lv_obj_set_style_bg_color(r->spark[k], lv_color_hex(c), 0);
    }
}

static void list_build(void)
{
    lv_obj_clean(S->list_cont);
    S->nrows = S->data.ndefs;
    for (int i = 0; i < S->nrows; i++) {
        row_build(i);
        refresh_row(i);
    }
    /* room to scroll the last row above the touch limit */
    lv_obj_t *pad = plain(S->list_cont);
    lv_obj_set_size(pad, 10, SCR_H - TOUCH_MAX + 8);
    lv_obj_set_pos(pad, 0, S->nrows * ROW_PITCH);
    set_hidden(pad, S->nrows <= 3);

    if (!S->nrows) {
        char buf[160];
        snprintf(buf, sizeof buf, _("No hay hábitos.\nAgregalos desde el portal:\n%s.local/habitos"),
                 aos_hal_device_name());
        lv_label_set_text(S->empty, buf);
    }
    set_hidden(S->empty, S->nrows > 0);
}

static void list_refresh(void)
{
    for (int i = 0; i < S->nrows; i++) {
        refresh_row(i);
    }
    set_hidden(S->note, S->time_ok);
}

/* -------------------------------------------------------------------------- */
/* The detail                                                                  */

static void col_cb(lv_event_t *e)
{
    if (!S || S->closing || S->cur < 0) {
        return;
    }
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    S->sel = S->today - (DAYS - 1) + k;
    det_refresh();
}

static void chk_cb(lv_event_t *e)
{
    (void)e;
    if (!S || S->closing || S->cur < 0) {
        return;
    }
    int32_t v = hb_get(&S->data, S->cur, S->sel);
    set_day(S->cur, S->sel, (v != HB_NONE && v > 0) ? HB_NONE : 100);
}

static void step_cb(lv_event_t *e)
{
    if (!S || S->closing || S->cur < 0) {
        return;
    }
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    const hb_def_t *def = &S->data.defs[S->cur];
    int32_t v = hb_get(&S->data, S->cur, S->sel);
    if (def->type == HB_COUNT) {
        int32_t n = (v == HB_NONE ? 0 : v) + dir * 100;
        set_day(S->cur, S->sel, n <= 0 ? HB_NONE : n);
        return;
    }
    /* a value starts from the last one known, so a weight is a few taps */
    if (v == HB_NONE) {
        v = hb_last_before(&S->data, S->cur, S->sel, NULL);
        if (v == HB_NONE) {
            v = def->goal > 0 ? def->goal : 0;
        }
        v -= dir * def->step;   /* the first tap only records it... */
    }
    v += dir * def->step;       /* ...then each tap is one step */
    v = (v / def->step) * def->step;
    set_day(S->cur, S->sel, v);
}

/* The value itself: a tap writes down what is shown, a long press erases. */
static void val_cb(lv_event_t *e)
{
    if (!S || S->closing || S->cur < 0) {
        return;
    }
    const hb_def_t *def = &S->data.defs[S->cur];
    int32_t v = hb_get(&S->data, S->cur, S->sel);
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
        if (v != HB_NONE) {
            set_day(S->cur, S->sel, HB_NONE);
            aos_ui_toast(_("Borrado"), 1000);
        }
        return;
    }
    if (v == HB_NONE) {
        v = hb_last_before(&S->data, S->cur, S->sel, NULL);
        set_day(S->cur, S->sel, v == HB_NONE ? (def->goal > 0 ? def->goal : 0) : v);
    }
}

static void mood_cb(lv_event_t *e)
{
    if (!S || S->closing || S->cur < 0) {
        return;
    }
    int m = (int)(intptr_t)lv_event_get_user_data(e);
    int32_t v = hb_get(&S->data, S->cur, S->sel);
    set_day(S->cur, S->sel, v == m * 100 ? HB_NONE : m * 100);   /* again: erase */
}

static void det_build(void)
{
    S->det = plain(S->page);
    lv_obj_set_size(S->det, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(S->det, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(S->det, LV_OPA_COVER, 0);
    lv_obj_add_flag(S->det, LV_OBJ_FLAG_CLICKABLE);     /* the list below gets nothing */

    S->d_title = text(S->det, "", aos_font_title, 0xFFFFFF, 34, 4, SCR_W - 68, 36,
                      LV_TEXT_ALIGN_CENTER);
    S->d_sub = text(S->det, "", aos_font_small, 0x8E8E93, 24, 42, SCR_W - 48, 22,
                    LV_TEXT_ALIGN_CENTER);

    S->chart = plain(S->det);
    lv_obj_set_pos(S->chart, CHART_X, CHART_Y);
    lv_obj_set_size(S->chart, CHART_W, COL_H);
    for (int k = 0; k < DAYS; k++) {
        S->col[k] = button(S->chart, COL_X0 + k * COL_W, 0, COL_W, COL_H, 0x2C2C2E, col_cb,
                           (void *)(intptr_t)k);
        lv_obj_set_style_radius(S->col[k], 8, 0);
        lv_obj_set_style_bg_opa(S->col[k], LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(S->col[k], LV_OPA_40, LV_STATE_PRESSED);
        S->bar[k] = plain(S->col[k]);
        lv_obj_set_style_bg_opa(S->bar[k], LV_OPA_COVER, 0);
        S->dnum[k] = text(S->col[k], "", aos_font_small, 0x8E8E93, 0, BAR_BASE + 8, COL_W, 22,
                          LV_TEXT_ALIGN_CENTER);
        lv_label_set_long_mode(S->dnum[k], LV_LABEL_LONG_MODE_CLIP);
    }
    S->goal_line = plain(S->chart);
    lv_obj_set_size(S->goal_line, CHART_W - 4, 2);
    lv_obj_set_style_bg_opa(S->goal_line, LV_OPA_70, 0);
    S->vline = lv_line_create(S->chart);
    lv_obj_remove_flag(S->vline, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(S->vline, 0, 0);
    lv_obj_set_style_line_width(S->vline, 3, 0);
    lv_obj_set_style_line_rounded(S->vline, true, 0);
    lv_obj_set_style_line_opa(S->vline, LV_OPA_60, 0);

    S->d_day = text(S->det, "", aos_font_body, 0xFFFFFF, 20, 260, SCR_W - 40, 26,
                    LV_TEXT_ALIGN_CENTER);

    for (int t = 0; t < HB_TYPES; t++) {
        S->ed[t] = plain(S->det);
        lv_obj_set_pos(S->ed[t], 0, EDIT_Y);
        lv_obj_set_size(S->ed[t], SCR_W, EDIT_H);
    }
    /* done or not */
    S->chk_btn = button(S->ed[HB_CHECK], 40, 0, SCR_W - 80, EDIT_H, 0x2C2C2E, chk_cb, NULL);
    S->chk_lbl = centered_label(S->chk_btn, "", aos_font_body, 0xFFFFFF);
    /* a count */
    lv_obj_t *b = button(S->ed[HB_COUNT], 16, 0, 84, EDIT_H, 0x2C2C2E, step_cb, (void *)(intptr_t)-1);
    lv_obj_add_event_cb(b, step_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)-1);
    centered_label(b, LV_SYMBOL_MINUS, aos_font_title, 0xFFFFFF);
    b = button(S->ed[HB_COUNT], SCR_W - 100, 0, 84, EDIT_H, 0x2C2C2E, step_cb, (void *)(intptr_t)1);
    lv_obj_add_event_cb(b, step_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)1);
    centered_label(b, LV_SYMBOL_PLUS, aos_font_title, 0xFFFFFF);
    S->cnt_lbl = text(S->ed[HB_COUNT], "", aos_font_title, 0xFFFFFF, 100, 14, SCR_W - 200, 36,
                      LV_TEXT_ALIGN_CENTER);
    /* a value */
    b = button(S->ed[HB_VALUE], 16, 0, 76, EDIT_H, 0x2C2C2E, step_cb, (void *)(intptr_t)-1);
    lv_obj_add_event_cb(b, step_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)-1);
    centered_label(b, LV_SYMBOL_MINUS, aos_font_title, 0xFFFFFF);
    b = button(S->ed[HB_VALUE], SCR_W - 92, 0, 76, EDIT_H, 0x2C2C2E, step_cb, (void *)(intptr_t)1);
    lv_obj_add_event_cb(b, step_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)1);
    centered_label(b, LV_SYMBOL_PLUS, aos_font_title, 0xFFFFFF);
    S->val_btn = button(S->ed[HB_VALUE], 100, 0, SCR_W - 200, EDIT_H, 0x000000, val_cb, NULL);
    lv_obj_add_event_cb(S->val_btn, val_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_set_style_border_width(S->val_btn, 2, 0);
    S->val_lbl = centered_label(S->val_btn, "", aos_font_title, 0xFFFFFF);
    /* a mood */
    for (int m = 0; m < 5; m++) {
        S->mood_btn[m] = button(S->ed[HB_MOOD], 23 + m * 66, 2, 58, 58, 0x000000, mood_cb,
                                (void *)(intptr_t)(m + 1));
        lv_obj_set_style_radius(S->mood_btn[m], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_color(S->mood_btn[m], lv_color_hex(0xFFFFFF), 0);
        face_make(&S->mood_face[m], S->mood_btn[m], 50);
        face_set(&S->mood_face[m], m + 1);
    }

    S->d_foot = text(S->det, "", aos_font_small, 0x8E8E93, 20, 372, SCR_W - 40, 22,
                     LV_TEXT_ALIGN_CENTER);
    set_hidden(S->det, true);
}

static void foot_text(const hb_def_t *def, char *out, size_t n)
{
    int h = S->cur;
    int32_t sum = 0;
    int cnt = 0, ok = 0;
    for (int k = 0; k < 7; k++) {
        int32_t v = hb_get(&S->data, h, S->today - k);
        ok += hb_counts(def, v);
        if (v != HB_NONE) {
            sum += v;
            cnt++;
        }
    }
    char num[24], all[64];
    switch (def->type) {
    case HB_CHECK:
        snprintf(out, n, _("Últimos 7 días: %d de 7"), ok);
        break;
    case HB_COUNT:
    case HB_MOOD:
        /* a missing day of a count is a zero; a mood is only what was noted */
        if (def->type == HB_COUNT) {
            cnt = 7;
        }
        if (!cnt) {
            out[0] = '\0';
            break;
        }
        hb_val_fmt(sum / cnt, 1, num, sizeof num);
        if (def->type == HB_COUNT && def->unit[0]) {
            snprintf(all, sizeof all, "%s %s", num, def->unit);
        } else {
            snprintf(all, sizeof all, "%s", num);
        }
        snprintf(out, n, _("Promedio de 7 días: %s"), all);
        break;
    case HB_VALUE: {
        int32_t first = HB_NONE, last = HB_NONE;
        int seen = 0;
        for (int k = DAYS - 1; k >= 0; k--) {
            int32_t v = hb_get(&S->data, h, S->today - k);
            if (v != HB_NONE) {
                if (first == HB_NONE) {
                    first = v;
                }
                last = v;
                seen++;
            }
        }
        if (seen < 2) {
            out[0] = '\0';
            break;
        }
        if (first == last) {
            snprintf(out, n, "%s", _("En dos semanas: sin cambios"));
            break;
        }
        int32_t diff = last - first;
        hb_val_fmt(diff, def->dec, num, sizeof num);
        snprintf(all, sizeof all, "%s%s%s%s", diff > 0 ? "+" : "", num, def->unit[0] ? " " : "",
                 def->unit);
        snprintf(out, n, _("En dos semanas: %s"), all);
        break;
    }
    }
}

static void det_refresh(void)
{
    int h = S->cur;
    if (h < 0) {
        return;
    }
    const hb_def_t *def = &S->data.defs[h];
    uint32_t col = hb_color(def->color);
    char buf[96], num[40];

    lv_label_set_text(S->d_title, def->name);
    lv_obj_set_style_text_color(S->d_title, lv_color_hex(col), 0);
    char st[48];
    streak_text(h, st, sizeof st);
    int best = hb_best(&S->data, h);
    if (best > 0) {
        snprintf(buf, sizeof buf, _("%s · mejor: %d"), st, best);
    } else {
        snprintf(buf, sizeof buf, "%s", st);
    }
    lv_label_set_text(S->d_sub, buf);

    /* the scale */
    int32_t vals[DAYS];
    int32_t lo = INT32_MAX, hi = INT32_MIN;
    for (int k = 0; k < DAYS; k++) {
        vals[k] = hb_get(&S->data, h, S->today - (DAYS - 1) + k);
        if (vals[k] != HB_NONE) {
            lo = vals[k] < lo ? vals[k] : lo;
            hi = vals[k] > hi ? vals[k] : hi;
        }
    }
    int32_t top = 100;                          /* what a full bar is */
    if (def->type == HB_COUNT) {
        top = def->goal > 0 ? def->goal : 100;
        if (hi != INT32_MIN && hi > top) {
            top = hi;
        }
    } else if (def->type == HB_MOOD) {
        top = 500;
    } else if (def->type == HB_VALUE) {
        if (def->goal > 0 && hi != INT32_MIN) {
            lo = def->goal < lo ? def->goal : lo;
            hi = def->goal > hi ? def->goal : hi;
        }
        int32_t pad = (hi - lo) / 6 + def->step;
        lo -= pad;
        hi += pad;
    }

    int np = 0;
    for (int k = 0; k < DAYS; k++) {
        int32_t day = S->today - (DAYS - 1) + k;
        int32_t v = vals[k];
        bool sel = day == S->sel;
        lv_obj_set_style_bg_opa(S->col[k], sel ? LV_OPA_70 : LV_OPA_TRANSP, 0);
        int y, m, d;
        hb_civil(day, &y, &m, &d);
        snprintf(num, sizeof num, "%d", d);
        lv_label_set_text(S->dnum[k], num);
        lv_obj_set_style_text_color(S->dnum[k],
                                    lv_color_hex(day == S->today ? 0xFFFFFF : 0x8E8E93), 0);

        lv_obj_t *bar = S->bar[k];
        int32_t bw = 16, bh = 4;
        uint32_t c = 0x3A3A3C;
        lv_obj_set_style_radius(bar, 4, 0);
        if (def->type == HB_VALUE) {
            if (v == HB_NONE) {
                set_hidden(bar, true);
                continue;
            }
            int32_t py = BAR_BASE - 4 - (int32_t)((float)(v - lo) * BAR_MAX / (float)(hi - lo));
            set_hidden(bar, false);
            lv_obj_set_size(bar, 12, 12);
            lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_pos(bar, (COL_W - 12) / 2, py - 6);
            lv_obj_set_style_bg_color(bar, lv_color_hex(sel ? 0xFFFFFF : col), 0);
            S->vpts[np].x = COL_X0 + k * COL_W + COL_W / 2;
            S->vpts[np].y = py;
            np++;
            continue;
        }
        set_hidden(bar, false);
        if (v != HB_NONE) {
            int32_t vv = v < 0 ? 0 : (v > top ? top : v);
            bh = 4 + (int32_t)((float)vv * (BAR_MAX - 4) / (float)top);
            if (def->type == HB_CHECK) {
                bh = v > 0 ? BAR_MAX : 4;
            }
            if (def->type == HB_MOOD) {
                int mi = (int)(v / 100);
                c = MOOD_COLOR[mi < 1 ? 1 : (mi > 5 ? 5 : mi)];
            } else if (hb_counts(def, v)) {
                c = col;
            } else if (v > 0) {
                c = dim(col, 120);
            }
        }
        lv_obj_set_size(bar, bw, bh);
        lv_obj_set_pos(bar, (COL_W - bw) / 2, BAR_BASE - bh);
        lv_obj_set_style_bg_color(bar, lv_color_hex(c), 0);
    }

    /* the line of a value, and the goal */
    set_hidden(S->vline, def->type != HB_VALUE || np < 2);
    lv_obj_set_style_line_color(S->vline, lv_color_hex(col), 0);
    lv_line_set_points(S->vline, S->vpts, (uint32_t)np);
    bool goal = def->goal > 0 && (def->type == HB_COUNT || (def->type == HB_VALUE && np > 0));
    set_hidden(S->goal_line, !goal);
    if (goal) {
        int32_t gy = def->type == HB_COUNT
                         ? BAR_BASE - 4 - (int32_t)((float)def->goal * (BAR_MAX - 4) / (float)top)
                         : BAR_BASE - 4 - (int32_t)((float)(def->goal - lo) * BAR_MAX / (float)(hi - lo));
        lv_obj_set_pos(S->goal_line, 2, gy - 1);
        lv_obj_set_style_bg_color(S->goal_line, lv_color_hex(dim(col, 160)), 0);
        lv_obj_move_to_index(S->goal_line, 0);
    }

    /* the day chosen, and its editor */
    int32_t v = hb_get(&S->data, h, S->sel);
    day_name(S->sel, buf, sizeof buf);
    lv_label_set_text(S->d_day, buf);
    for (int t = 0; t < HB_TYPES; t++) {
        set_hidden(S->ed[t], t != def->type);
    }
    switch (def->type) {
    case HB_CHECK: {
        bool done = v != HB_NONE && v > 0;
        lv_obj_set_style_bg_color(S->chk_btn, lv_color_hex(done ? col : 0x2C2C2E), 0);
        lv_obj_set_style_text_color(S->chk_lbl, lv_color_hex(done ? 0x000000 : 0xFFFFFF), 0);
        snprintf(buf, sizeof buf, done ? LV_SYMBOL_OK "  %s" : "%s",
                 done ? _("Hecho") : _("Marcar como hecho"));
        lv_label_set_text(S->chk_lbl, buf);
        break;
    }
    case HB_COUNT:
        if (def->goal > 0) {
            snprintf(buf, sizeof buf, "%d / %d", (int)(v == HB_NONE ? 0 : v / 100),
                     (int)(def->goal / 100));
        } else {
            snprintf(buf, sizeof buf, "%d", (int)(v == HB_NONE ? 0 : v / 100));
        }
        lv_label_set_text(S->cnt_lbl, buf);
        lv_obj_set_style_text_color(S->cnt_lbl, lv_color_hex(hb_counts(def, v) ? col : 0xFFFFFF), 0);
        break;
    case HB_VALUE: {
        int32_t show = v;
        if (show == HB_NONE) {
            show = hb_last_before(&S->data, h, S->sel, NULL);
        }
        if (show == HB_NONE) {
            show = def->goal > 0 ? def->goal : 0;
        }
        value_text(def, show, true, num, sizeof num);
        lv_label_set_text(S->val_lbl, num);
        lv_obj_set_style_text_color(S->val_lbl, lv_color_hex(v == HB_NONE ? 0x6E6E73 : 0xFFFFFF), 0);
        lv_obj_set_style_border_color(S->val_btn, lv_color_hex(v == HB_NONE ? 0x3A3A3C : col), 0);
        break;
    }
    case HB_MOOD:
        for (int m = 0; m < 5; m++) {
            bool on = v == (m + 1) * 100;
            lv_obj_set_style_border_width(S->mood_btn[m], on ? 3 : 0, 0);
            lv_obj_set_style_opa(S->mood_face[m].box, (v == HB_NONE || on) ? LV_OPA_COVER : LV_OPA_40, 0);
        }
        break;
    }

    if (def->type == HB_VALUE && v == HB_NONE) {
        snprintf(buf, sizeof buf, "%s", _("Tocá el número para anotarlo"));
    } else {
        foot_text(def, buf, sizeof buf);
    }
    lv_label_set_text(S->d_foot, buf);
}

static void det_open(int h)
{
    if (h < 0 || h >= S->data.ndefs) {
        return;
    }
    S->cur = h;
    S->sel = S->today;
    det_refresh();
    set_hidden(S->det, false);
}

static void det_close(void)
{
    S->cur = -1;
    set_hidden(S->det, true);
    list_refresh();
}

/* -------------------------------------------------------------------------- */
/* The timer: writes, the page's files, midnight                               */

static void reload(void)
{
    flush();
    hb_def_t old[HB_MAX_HABITS];
    int nold = S->data.ndefs;
    memcpy(old, S->data.defs, sizeof old);
    load();
    if (S->data.ndefs != nold || memcmp(old, S->data.defs, sizeof old) != 0) {
        list_build();
        if (S->cur >= S->data.ndefs) {
            det_close();
        }
    }
    list_refresh();
    if (S->cur >= 0) {
        det_refresh();
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (!S || S->closing) {
        return;
    }
    uint32_t now = lv_tick_get();
    if (S->npend && now - S->pend_ms >= FLUSH_MS) {
        flush();
    }
    if (now - S->polled_ms < POLL_MS) {
        return;
    }
    S->polled_ms = now;

    int32_t today;
    bool was_ok = S->time_ok;
    clock_read(&today, NULL);
    if (today != S->today || was_ok != S->time_ok) {
        if (S->sel == S->today) {
            S->sel = today;
        }
        S->today = today;
        list_refresh();
        if (S->cur >= 0) {
            det_refresh();
        }
    }

    time_t mt_d, mt_w;
    off_t sz_d, sz_w;
    file_sig(S->p_defs, &mt_d, &sz_d);
    file_sig(S->p_web, &mt_w, &sz_w);
    if (mt_d != S->mt_defs || sz_d != S->sz_defs || mt_w != S->mt_web || sz_w != S->sz_web) {
        aos_hal_log("habitos", "the page changed the files, reloading");
        reload();
    }
}

/* -------------------------------------------------------------------------- */
/* Life cycle                                                                  */

static void *create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    S = hb_alloc(sizeof *S);
    if (!S) {
        return NULL;
    }
    S->cur = -1;
    const char *data = aos_hal_path_data();
    snprintf(S->p_defs, sizeof S->p_defs, "%.140s/habitos.txt", data ? data : ".");
    snprintf(S->p_watch, sizeof S->p_watch, "%.140s/habitos-reloj.txt", data ? data : ".");
    snprintf(S->p_web, sizeof S->p_web, "%.140s/habitos-web.txt", data ? data : ".");
    clock_read(&S->today, NULL);
    S->sel = S->today;
    load();

    S->page = aos_page(root);
    S->list = plain(S->page);
    lv_obj_set_size(S->list, SCR_W, SCR_H);
    S->list_title = text(S->list, _("Hábitos"), aos_font_title, 0xFFFFFF, 40, 4, SCR_W - 80, 36,
                         LV_TEXT_ALIGN_CENTER);
    S->list_cont = lv_obj_create(S->list);
    lv_obj_remove_style_all(S->list_cont);
    lv_obj_set_pos(S->list_cont, 0, LIST_Y);
    lv_obj_set_size(S->list_cont, SCR_W, SCR_H - LIST_Y);
    lv_obj_set_scroll_dir(S->list_cont, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(S->list_cont, LV_SCROLLBAR_MODE_OFF);
    S->empty = text(S->list, "", aos_font_body, 0x8E8E93, 20, 120, SCR_W - 40, 140,
                    LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(S->empty, LV_LABEL_LONG_MODE_WRAP);
    S->note = text(S->list, _("Sin hora: poné el reloj en hora"), aos_font_small, 0xFF9F0A, 20,
                   372, SCR_W - 40, 22, LV_TEXT_ALIGN_CENTER);

    det_build();
    list_build();
    list_refresh();

    uint32_t now = lv_tick_get();
    S->polled_ms = now;
    S->pend_ms = now;
    S->timer = lv_timer_create(timer_cb, TICK_MS, NULL);

    const char *open = getenv("HABITOS_OPEN");      /* simulator only */
    if (open && open[0] >= '0' && open[0] <= '9') {
        det_open(atoi(open));
        const char *sel = getenv("HABITOS_SEL");
        if (sel && sel[0]) {
            S->sel = S->today - atoi(sel);
            det_refresh();
        }
    }
    return S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (!S) {
        return;
    }
    S->closing = true;
    flush();
    if (S->timer) {
        lv_timer_delete(S->timer);
    }
    if (self && self->root) {
        lv_obj_clean(self->root);
    }
    hb_data_free(&S->data);
    hb_free(S);
    S = NULL;
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S) {
        flush();
    }
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S && S->cur >= 0) {
        det_close();
        return true;
    }
    return false;
}

/* The icon: a week of bars, four done and today to come, under the flame of
 * the streak. */
static const uint8_t HABITOS_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -27, 10, 11, 38, 4, AIC_C_GREEN, 255),
    AIC_RECT(AIC_CENTER, -13, 14, 11, 30, 4, AIC_C_GREEN, 255),
    AIC_RECT(AIC_CENTER,   1,  6, 11, 46, 4, AIC_C_GREEN, 255),
    AIC_RECT(AIC_CENTER,  15, 12, 11, 34, 4, AIC_C_GREEN, 255),
    AIC_RECT(AIC_CENTER,  29, 26, 11,  6, 3, AIC_C_DIM, 255),
    AIC_RECT(AIC_CENTER, 1, -36, 17, 17, 3, AIC_C_ORANGE, 255),            /* the flame's tip */
    AIC_ROT(450),
    AIC_RECT(AIC_CENTER, 1, -29, 24, 24, AIC_CIRCLE, AIC_C_ORANGE, 255),
    AIC_RECT(AIC_CENTER, 1, -26, 11, 11, AIC_CIRCLE, AIC_C_YELLOW, 255),
    AIC_END
};

static bool habitos_init(aos_app_t *app)
{
    app->desc.id       = "demo.habitos";
    app->desc.name     = "Hábitos";
    app->desc.icon     = LV_SYMBOL_OK;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x1E3A2A;
    app->desc.color_b  = 0x0C1A12;
    app->desc.order    = 77;
    aos_icon_set_ops(app, HABITOS_ICON, sizeof HABITOS_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(habitos_init);
