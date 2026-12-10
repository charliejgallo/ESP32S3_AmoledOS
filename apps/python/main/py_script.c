/*
 * PYTHON - running one script: the view shared by the list of aos.python
 * and by each py.<name> of the launcher.
 *
 * The watch only runs scripts; they are written in the portal's page. So
 * this view shows what a script does, in one of two ways:
 *
 *   - its output, while it only prints: JetBrains Mono 16, 35 columns, a
 *     traceback in red, and a bar of big buttons above y 390, where the
 *     touch stops reading: ■ stops it while it runs (KeyboardInterrupt),
 *     ↻ runs it again and ✕ leaves once it has ended. Signs and not words:
 *     a script's app is "py.<name>", and the runtime loads no catalogue for
 *     that id.
 *   - its canvas, from the moment it reaches for the aos module: Lua's
 *     184x224 at x2, filling the screen. The script draws on the
 *     interpreter's worker; when it calls aos.frame() (or its tick and draw
 *     come back) the canvas is handed over, and this view's 20 ms timer, in
 *     the LVGL task, scales the rows that changed x2 with the bytes swapped
 *     and pushes them to the panel with aos_hal_display_blit(), full-width
 *     bands straight out of the big buffer, as Lua's app does. In the
 *     simulator there is no panel, so the same buffer is an LVGL canvas. An
 *     error shows over the picture with its traceback (tap: again); the
 *     side button or the back swipe leave.
 *
 * Either way a mistake is a traceback, never a reboot, and sys.exit() ends
 * the script like leaving does. While it is open the view watches the
 * script's file and starts it again when it changes, so saving it from the
 * portal is the whole step, as with Lua. What it printed and its error go to
 * python/apps/_estado.txt, which the portal's page shows.
 */
#include "py_app.h"
#include "py_canvas.h"
#include "py_mem.h"
#include "py_rt.h"
#include "py_term.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_gesture.h"
#include "aos_hal.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

LV_FONT_DECLARE(py_mono_16);

#define PYS_FRAME_MS    20
#define PYS_HEAP        (1024u * 1024)      /* to start: it grows */
#define PYS_MAX_SOURCE  (128 * 1024)
#define PYS_TAIL        2048                /* what the script printed last */
#define PYS_STATE_MS    2000                /* _estado.txt, at most this often */
#define BIG_W           (PYX_W * PYX_SCALE)
#define BIG_H           (PYX_H * PYX_SCALE)

/* the output's layout: the bar ends above y 390, the strip below is text */
#define OUT_Y           10
#define BAR_Y           334
#define BAR_H           50
#define STRIP_Y         398

struct pys {
    aos_app_t  *self;
    lv_obj_t   *root, *box, *surface, *message;
    lv_obj_t   *term, *bar, *b_stop, *b_again, *b_exit, *strip;
    lv_timer_t *timer;
    char        file[48];               /* "gatitos.py"                   */
    pyc_t       c;                      /* shared with the script's worker */
    uint16_t   *big;                    /* 368x448, what goes to the panel */
    bool        canvas;                 /* the canvas is shown, not the output */

    bool        started;                /* the interpreter is up (or booting) */
    bool        posted;                 /* the script was handed to it     */
    bool        done;                   /* it ended                        */
    bool        want_reload, want_close;
    uint32_t    last_post, run_t0, run_ms;
    uint32_t    strip_at;

    /* the finger and the gestures, waiting for the next frame */
    pyc_ev_t    pend[PYC_MAX_EVENTS];
    int         n_pend;
    int16_t     t_x, t_y, last_x, last_y;
    bool        t_down;

    char        tail[PYS_TAIL + 1];
    size_t      tail_n;
    bool        state_dirty;
    uint32_t    state_at;

    uint32_t    watch_at;
    time_t      watch_mtime;
    long        watch_size;
};

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static int ph_get(const int *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

static void ph_set(int *p, int v)
{
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}

/* ==========================================================================
 * What the script printed, and its error
 * ========================================================================== */

static void tail_add(pys_t *s, const char *b, size_t n)
{
    if (n >= PYS_TAIL) {
        b += n - PYS_TAIL;
        n = PYS_TAIL;
    }
    if (s->tail_n + n > PYS_TAIL) {
        size_t drop = s->tail_n + n - PYS_TAIL;
        memmove(s->tail, s->tail + drop, s->tail_n - drop);
        s->tail_n -= drop;
    }
    memcpy(s->tail + s->tail_n, b, n);
    s->tail_n += n;
    s->tail[s->tail_n] = 0;
    s->state_dirty = true;
}

static void output_drain(pys_t *s)
{
    char buf[1024];
    size_t n;
    int rounds = 0;
    /* a script that prints without a pause gets 16 KB a frame, and the
     * watch stays responsive */
    while (rounds++ < 16 && (n = py_take_output(buf, sizeof buf)) > 0) {
        tail_add(s, buf, n);
        if (s->term) term_write(s->term, buf, n, TERM_OUT);
    }
}

/* the traceback: the last stretch between the runtime's 0x01 and 0x02 */
static void last_error(const pys_t *s, char *out, size_t n)
{
    const char *a = strrchr(s->tail, '\x01');
    if (!a) {
        snprintf(out, n, "%s", s->tail_n ? s->tail : "?");
        return;
    }
    a++;
    const char *b = strchr(a, '\x02');
    size_t len = b ? (size_t)(b - a) : strlen(a);
    while (len > 0 && (a[len - 1] == '\n' || a[len - 1] == ' ')) len--;
    if (len >= n) {
        a += len - (n - 1);         /* the end of it says what went wrong */
        len = n - 1;
    }
    memcpy(out, a, len);
    out[len] = 0;
}

/* python/apps/_estado.txt, for the portal's page: the script on the first
 * line, then "running", "ended" or "error", then what it printed last, the
 * traceback included (its 0x01 and 0x02 kept: the page paints it red) */
static void write_state(pys_t *s)
{
    char path[160];
    s->state_dirty = false;
    s->state_at = now_ms();
    if (!py_apps_path("_estado.txt", path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const char *st = !s->done ? "running" : py_last_error() ? "error" : "ended";
    fprintf(f, "%s\n%s\n", s->file, st);
    fwrite(s->tail, 1, s->tail_n, f);
    fclose(f);
}

/* ==========================================================================
 * The output's bar and strip
 * ========================================================================== */

static void bar_refresh(pys_t *s)
{
    if (!s->bar) return;
    bool running = !s->done;
    if (running) {
        lv_obj_remove_flag(s->b_stop, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s->b_again, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s->b_exit, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s->b_stop, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s->b_again, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s->b_exit, LV_OBJ_FLAG_HIDDEN);
    }
}

/* the script, how long it has run (or ran), its heap: numbers, no words */
static void strip_refresh(pys_t *s)
{
    if (!s->strip) return;
    s->strip_at = now_ms();
    uint32_t ms = s->done ? s->run_ms : (s->posted ? now_ms() - s->run_t0 : 0);
    size_t used, free_, total;
    py_mem(&used, &free_, &total);
    char t[96];
    snprintf(t, sizeof t, "%s  \xc2\xb7  %u.%u s  \xc2\xb7  %u KB", s->file,
             (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 100), (unsigned)(used / 1024));
    lv_label_set_text(s->strip, t);
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    py_interrupt();
}

static void again_cb(lv_event_t *e)
{
    pys_t *s = lv_event_get_user_data(e);
    s->want_reload = true;
}

static void exit_cb(lv_event_t *e)
{
    pys_t *s = lv_event_get_user_data(e);
    s->want_close = true;
}

static lv_obj_t *bar_button(pys_t *s, const char *sym, uint32_t color, lv_event_cb_t cb, int x, int w)
{
    lv_obj_t *b = lv_obj_create(s->bar);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, BAR_H);
    lv_obj_set_pos(b, x, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x5A5A66), LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, s);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_font(l, &aos_montserrat_28, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xF2F2F7), 0);
    lv_obj_center(l);
    return b;
}

static void output_build(pys_t *s)
{
    s->term = term_create(s->box, &py_mono_16);
    lv_obj_set_pos(s->term, 10, OUT_Y);
    lv_obj_set_size(s->term, 348, BAR_Y - 6 - OUT_Y);

    s->bar = lv_obj_create(s->box);
    lv_obj_remove_style_all(s->bar);
    lv_obj_set_size(s->bar, 348, BAR_H);
    lv_obj_set_pos(s->bar, 10, BAR_Y);
    lv_obj_remove_flag(s->bar, LV_OBJ_FLAG_SCROLLABLE);
    s->b_stop  = bar_button(s, LV_SYMBOL_STOP, 0xB3261E, stop_cb, 0, 348);
    s->b_again = bar_button(s, LV_SYMBOL_REFRESH, 0x2A2A30, again_cb, 0, 170);
    s->b_exit  = bar_button(s, LV_SYMBOL_CLOSE, 0x2A2A30, exit_cb, 178, 170);

    s->strip = lv_label_create(s->box);
    lv_obj_set_width(s->strip, 300);
    lv_obj_set_pos(s->strip, 34, STRIP_Y);
    lv_obj_set_style_text_align(s->strip, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s->strip, &aos_montserrat_14, 0);
    lv_obj_set_style_text_color(s->strip, lv_color_hex(0x8E8E93), 0);
    lv_label_set_long_mode(s->strip, LV_LABEL_LONG_DOT);
}

/* ==========================================================================
 * The canvas's error
 * ========================================================================== */

static void reload_cb(lv_event_t *e)
{
    pys_t *s = lv_event_get_user_data(e);
    s->want_reload = true;
}

static void show_error(pys_t *s, const char *what)
{
    if (!s->message) {
        s->message = lv_obj_create(s->box);
        lv_obj_remove_style_all(s->message);
        lv_obj_set_width(s->message, 340);
        lv_obj_set_height(s->message, LV_SIZE_CONTENT);
        lv_obj_set_style_max_height(s->message, 300, 0);
        lv_obj_set_style_bg_color(s->message, lv_color_hex(0x300000), 0);
        lv_obj_set_style_bg_opa(s->message, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(s->message, 12, 0);
        lv_obj_set_style_pad_row(s->message, 8, 0);
        lv_obj_set_style_radius(s->message, 10, 0);
        lv_obj_set_flex_flow(s->message, LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(s->message, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s->message, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s->message, reload_cb, LV_EVENT_CLICKED, s);
        /* its bottom above y 390, where the touch stops reading */
        lv_obj_align(s->message, LV_ALIGN_BOTTOM_MID, 0, -64);

        lv_obj_t *text = lv_label_create(s->message);
        lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(text, LV_PCT(100));
        lv_obj_set_style_text_color(text, lv_color_hex(0xFF9F9F), 0);
        lv_obj_set_style_text_font(text, &aos_montserrat_14, 0);

        /* "tap to run it again", as a sign */
        lv_obj_t *hint = lv_label_create(s->message);
        lv_obj_set_width(hint, LV_PCT(100));
        lv_label_set_text(hint, LV_SYMBOL_REFRESH);
        lv_obj_set_style_text_color(hint, lv_color_hex(0x8E8E93), 0);
        lv_obj_set_style_text_font(hint, &aos_montserrat_20, 0);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_label_set_text(lv_obj_get_child(s->message, 0), what);
    lv_obj_remove_flag(s->message, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s->message);
}

/* A message of the view's own, where the script's output would be: in the
 * output, or over the canvas. MicroPython's English, like the tracebacks. */
static void say(pys_t *s, const char *what)
{
    if (s->canvas) {
        show_error(s, what);
    } else if (s->term) {
        term_write(s->term, "\x01", 1, TERM_ERR);
        term_write(s->term, what, strlen(what), TERM_ERR);
        term_write(s->term, "\n\x02", 2, TERM_ERR);
    }
    aos_hal_beep(220, 120);
}

/* ==========================================================================
 * The frame: from the script's canvas to the panel
 * ========================================================================== */

#ifndef AOS_SIM
/* The upscale with the bytes swapped on the way (the panel reads RGB565
 * big-endian), one 32-bit store per source pixel: Lua's expand_be(). */
static void expand_be(const uint16_t *src, uint16_t *dst, int from, int to)
{
    for (int y = from; y < to; y++) {
        uint16_t       *row = dst + (size_t)y * PYX_SCALE * BIG_W;
        const uint16_t *sp  = src + (size_t)y * PYX_W;
        uint32_t *pair = (uint32_t *)row;
        for (int x = 0; x < PYX_W; x++) {
            uint32_t c = __builtin_bswap16(sp[x]);
            pair[x] = c | (c << 16);
        }
        for (int k = 1; k < PYX_SCALE; k++) memcpy(row + (size_t)k * BIG_W, row, (size_t)BIG_W * 2);
    }
}
#endif

/* The dirty rectangles as bands of rows, merged, all of it past three
 * quarters of the screen (Lua's bands_of()). */
static int bands_of(const pyx_dirty_t *d, int16_t *y0, int16_t *y1)
{
    if (d->all) {
        y0[0] = 0;
        y1[0] = PYX_H;
        return 1;
    }
    if (d->n == 0) return 0;
    int n = 0;
    for (int i = 0; i < d->n; i++) {
        y0[n] = d->r[i].y0;
        y1[n] = d->r[i].y1;
        n++;
    }
    for (int i = 1; i < n; i++) {
        int16_t a = y0[i], b = y1[i];
        int j = i - 1;
        while (j >= 0 && y0[j] > a) {
            y0[j + 1] = y0[j];
            y1[j + 1] = y1[j];
            j--;
        }
        y0[j + 1] = a;
        y1[j + 1] = b;
    }
    int out = 0;
    for (int i = 1; i < n; i++) {
        if (y0[i] <= y1[out]) {
            if (y1[i] > y1[out]) y1[out] = y1[i];
        } else {
            out++;
            y0[out] = y0[i];
            y1[out] = y1[i];
        }
    }
    out++;
    int rows = 0;
    for (int i = 0; i < out; i++) rows += y1[i] - y0[i];
    if (rows * 4 > PYX_H * 3) {
        y0[0] = 0;
        y1[0] = PYX_H;
        return 1;
    }
    return out;
}

/* What the script handed over goes to the panel, and its beeps play. */
static void harvest(pys_t *s, bool all)
{
    pyc_t *c = &s->c;
    uint32_t t0 = now_ms();
    if (all) pyx_dirty_all(&c->dirty);
    int16_t y0[PYX_MAX_DIRTY], y1[PYX_MAX_DIRTY];
    int bands = s->canvas ? bands_of(&c->dirty, y0, y1) : 0;
    int rows = 0;
    for (int b = 0; b < bands; b++) rows += y1[b] - y0[b];
    c->rows = (uint16_t)rows;
#ifdef AOS_SIM
    for (int b = 0; b < bands; b++) {
        pyx_rect_t r = { 0, y0[b], PYX_W, y1[b] };
        pyx_expand(c->work, s->big, &r);
    }
    if (bands) lv_obj_invalidate(s->surface);
#else
    lv_area_t a;
    lv_obj_get_coords(s->surface, &a);
    for (int b = 0; b < bands; b++) {
        expand_be(c->work, s->big, y0[b], y1[b]);
        const uint16_t *px = s->big + (size_t)y0[b] * PYX_SCALE * BIG_W;
        aos_hal_display_blit(a.x1, a.y1 + y0[b] * PYX_SCALE, BIG_W, (y1[b] - y0[b]) * PYX_SCALE, px);
    }
    /* what LVGL draws over the canvas (the error) has to win again */
    if (bands && s->message && !lv_obj_has_flag(s->message, LV_OBJ_FLAG_HIDDEN)) lv_obj_invalidate(s->message);
#endif
    c->ms_screen = (uint16_t)(now_ms() - t0);
    for (int i = 0; i < c->n_beeps; i++) aos_hal_beep(c->beeps[i].hz, c->beeps[i].ms);
    c->n_beeps = 0;
}

/* The script reached for aos: the output steps aside for the canvas. */
static void to_canvas(pys_t *s)
{
    s->canvas = true;
    lv_obj_add_flag(s->term, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s->bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s->strip, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s->surface, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_background(s->surface);
}

static void to_output(pys_t *s)
{
    s->canvas = false;
    lv_obj_remove_flag(s->term, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s->bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s->strip, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s->surface, LV_OBJ_FLAG_HIDDEN);
    if (s->message) lv_obj_add_flag(s->message, LV_OBJ_FLAG_HIDDEN);
}

static int16_t canvas_xy(int v, int origin)
{
    int d = v - origin;
    return (int16_t)(d >= 0 ? d / PYX_SCALE : -((-d + PYX_SCALE - 1) / PYX_SCALE));
}

/* The finger as it is now, and the events since the last frame. */
static void snapshot(pys_t *s)
{
    pyc_t *c = &s->c;
    uint32_t now = now_ms();
    uint32_t dt = now - s->last_post;
    s->last_post = now;
    c->ms_frame = (uint16_t)(dt > 0xFFFF ? 0xFFFF : dt);
    c->touch_x = s->t_x;
    c->touch_y = s->t_y;
    c->touch_down = s->t_down;
    c->fingers = 0;
    aos_touch_point_t pts[2];
    aos_touch_points(pts);
    lv_area_t a;
    lv_obj_get_coords(s->surface, &a);
    for (int i = 0; i < 2; i++) {
        if (!pts[i].down) continue;
        int n = c->fingers++;
        c->finger_id[n] = pts[i].id;
        c->finger_x[n] = canvas_xy((int)pts[i].x, a.x1);
        c->finger_y[n] = canvas_xy((int)pts[i].y, a.y1);
    }
    memcpy(c->ev, s->pend, sizeof(pyc_ev_t) * (size_t)s->n_pend);
    c->n_ev = s->n_pend;
    s->n_pend = 0;
}

/* the script, to the interpreter, once it has booted */
static void try_start(pys_t *s)
{
    if (!py_ready()) return;
    char path[160];
    if (!py_apps_path(s->file, path, sizeof path)) {
        s->posted = s->done = true;
        say(s, "OSError: no card");
        bar_refresh(s);
        return;
    }
    FILE *f = fopen(path, "rb");
    long len = -1;
    if (f) {
        fseek(f, 0, SEEK_END);
        len = ftell(f);
        rewind(f);
    }
    char *src = (len >= 0 && len <= PYS_MAX_SOURCE) ? ps_malloc((size_t)len + 1) : NULL;
    if (!src) {
        if (f) fclose(f);
        s->posted = s->done = true;
        say(s, len > PYS_MAX_SOURCE ? "OSError: the file is too big" : "OSError: cannot read it");
        bar_refresh(s);
        return;
    }
    size_t got = fread(src, 1, (size_t)len, f);
    fclose(f);
    src[got] = 0;

    pyc_t *c = &s->c;
    c->t0 = c->t_script = now_ms();
    c->n_ev = 0;
    c->n_beeps = 0;
    c->framed = c->wants_gestures = c->used = false;
    py_aos_reset();
    pyc_current = c;
    ph_set(&c->phase, PYC_SCRIPT);
    s->last_post = s->run_t0 = now_ms();
    s->posted = py_run(src, s->file, PY_APP);
    ps_free(src);
    if (s->posted) write_state(s);
}

/* The run ended: what it drew stays on screen, with its error if it had
 * one; in the output the traceback is already there, in red. */
static void finished(pys_t *s)
{
    s->done = true;
    s->run_ms = now_ms() - s->run_t0;
    output_drain(s);
    if (s->c.used && !s->canvas) to_canvas(s);
    /* a script that drew once and ended never handed a frame over */
    if (s->canvas) harvest(s, true);
    if (py_last_error()) {
        char err[600];
        last_error(s, err, sizeof err);
        if (s->canvas) show_error(s, err);
        aos_hal_beep(220, 120);
    } else if (py_exited()) {
        s->want_close = true;           /* the owner's tick closes it */
    }
    bar_refresh(s);
    strip_refresh(s);
    write_state(s);
}

/* A script that takes gestures takes every drag: no back swipe cutting its
 * pinch (the side button still leaves), as in Lua. */
static void gestures_flag(pys_t *s, bool on)
{
    uint32_t f = AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    if (on) s->self->desc.flags |= f;
    else s->self->desc.flags &= ~f;
}

static void frame_cb(lv_timer_t *t)
{
    pys_t *s = lv_timer_get_user_data(t);
    output_drain(s);
    if (s->posted && !s->done && now_ms() - s->strip_at >= 250) strip_refresh(s);
    if (s->state_dirty && now_ms() - s->state_at >= PYS_STATE_MS) write_state(s);
    if (!s->started || s->want_reload || s->want_close) return;     /* the tick's */
    if (!s->posted) {
        try_start(s);
        return;
    }
    if (s->done) return;
    if (!py_busy()) {
        finished(s);
        return;
    }
    if (ph_get(&s->c.phase) != PYC_SHOW) return;
    if (s->c.used && !s->canvas) to_canvas(s);
    harvest(s, false);
    gestures_flag(s, s->c.wants_gestures);
    snapshot(s);
    ph_set(&s->c.phase, PYC_SCRIPT);
}

/* ==========================================================================
 * The finger
 * ========================================================================== */

static void queue(pys_t *s, const pyc_ev_t *e)
{
    /* a move replaces the move before it: where the finger is, not every
     * sample on the way */
    if (e->kind == PYC_EV_MOVE && s->n_pend > 0 && s->pend[s->n_pend - 1].kind == PYC_EV_MOVE) {
        s->pend[s->n_pend - 1] = *e;
        return;
    }
    if (s->n_pend < PYC_MAX_EVENTS) s->pend[s->n_pend++] = *e;
}

static void touch_cb(lv_event_t *e)
{
    pys_t *s = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (!s->canvas || s->done) return;
    lv_point_t p = { 0, 0 };
    lv_indev_t *indev = lv_indev_active();
    if (indev) lv_indev_get_point(indev, &p);
    lv_area_t a;
    lv_obj_get_coords(s->surface, &a);
    s->t_x = canvas_xy(p.x, a.x1);
    s->t_y = canvas_xy(p.y, a.y1);
    s->t_down = code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING;
    pyc_ev_t ev = { 0 };
    ev.x = s->t_x;
    ev.y = s->t_y;
    if (code == LV_EVENT_PRESSED) {
        ev.kind = PYC_EV_DOWN;
    } else if (code == LV_EVENT_PRESSING) {
        if (ev.x == s->last_x && ev.y == s->last_y) return;
        ev.kind = PYC_EV_MOVE;
    } else {
        ev.kind = PYC_EV_UP;
    }
    s->last_x = ev.x;
    s->last_y = ev.y;
    queue(s, &ev);
}

static void gesture_cb(const aos_gesture_event_t *g, void *user)
{
    pys_t *s = user;
    if (s->done || !s->canvas) return;
    pyc_ev_t ev = { 0 };
    ev.kind = PYC_EV_GESTURE;
    switch (g->type) {
    case AOS_GESTURE_TAP:         ev.name = "tap";        break;
    case AOS_GESTURE_DOUBLE_TAP:  ev.name = "double";     break;
    case AOS_GESTURE_LONG_PRESS:  ev.name = "long";       break;
    case AOS_GESTURE_DRAG:        ev.name = "drag";       ev.nargs = 2; break;
    case AOS_GESTURE_DRAG_END:    ev.name = "release";    ev.nargs = 2; break;
    case AOS_GESTURE_PINCH_BEGIN: ev.name = "pinchstart"; break;
    case AOS_GESTURE_PINCH:       ev.name = "pinch";      ev.nargs = 3; break;
    case AOS_GESTURE_PINCH_END:   ev.name = "pinchend";   break;
    default: return;
    }
    lv_area_t a;
    lv_obj_get_coords(s->surface, &a);
    const float k = (float)PYX_SCALE;
    ev.x = canvas_xy((int)g->x, a.x1);
    ev.y = canvas_xy((int)g->y, a.y1);
    if (g->type == AOS_GESTURE_DRAG) {
        ev.a = g->dx / k;
        ev.b = g->dy / k;
    } else if (g->type == AOS_GESTURE_DRAG_END) {
        ev.a = g->vx / k;
        ev.b = g->vy / k;
    } else if (g->type == AOS_GESTURE_PINCH) {
        ev.a = g->scale;
        ev.b = g->dx / k;
        ev.c = g->dy / k;
    }
    /* drags and pinches within one frame add up into one */
    if (s->n_pend > 0) {
        pyc_ev_t *last = &s->pend[s->n_pend - 1];
        if (last->kind == PYC_EV_GESTURE && last->name == ev.name) {
            if (g->type == AOS_GESTURE_DRAG) {
                last->a += ev.a;
                last->b += ev.b;
                last->x = ev.x;
                last->y = ev.y;
                return;
            }
            if (g->type == AOS_GESTURE_PINCH) {
                last->a *= ev.a;
                last->b += ev.b;
                last->c += ev.c;
                last->x = ev.x;
                last->y = ev.y;
                return;
            }
        }
    }
    queue(s, &ev);
}

/* ==========================================================================
 * Starting, starting again, closing
 * ========================================================================== */

static void watch_mark(pys_t *s)
{
    char path[160];
    struct stat st;
    if (py_apps_path(s->file, path, sizeof path) && stat(path, &st) == 0) {
        s->watch_mtime = st.st_mtime;
        s->watch_size = (long)st.st_size;
    }
    s->watch_at = now_ms();
}

/* From the start: a new interpreter, a black canvas, an empty output. */
static void reload(pys_t *s)
{
    s->want_reload = false;
    if (s->started && !py_stop()) {
        say(s, "RuntimeError: the script did not stop");
        s->started = false;
        s->done = true;
        bar_refresh(s);
        return;
    }
    pyc_current = NULL;
    s->started = s->posted = s->done = false;
    s->tail_n = 0;
    s->tail[0] = 0;
    s->n_pend = 0;
    watch_mark(s);
    gestures_flag(s, false);
    to_output(s);
    term_clear(s->term);

    pyc_t *c = &s->c;
    memset(c->work, 0, (size_t)PYX_W * PYX_H * 2);
    c->back_on = false;
    c->fb_used = false;
    c->used = false;
    pyx_dirty_reset(&c->drawn);
    pyx_dirty_reset(&c->prev);
    pyx_dirty_reset(&c->dirty);
    s->started = py_start(PYS_HEAP);
    if (!s->started) {
        s->done = true;
        say(s, "MemoryError: no room for the interpreter");
    }
    bar_refresh(s);
    strip_refresh(s);
}

pys_t *pys_open(aos_app_t *self, lv_obj_t *root, const char *file)
{
    pys_t *s = ps_calloc(1, sizeof *s);
    if (!s) return NULL;
    s->self = self;
    s->root = root;
    snprintf(s->file, sizeof s->file, "%s", file);

    /* big means PSRAM, where a canvas belongs */
    pyc_t *c = &s->c;
    c->work = ps_calloc((size_t)PYX_W * PYX_H, 2);
    c->back = ps_calloc((size_t)PYX_W * PYX_H, 2);
    s->big = ps_calloc((size_t)BIG_W * BIG_H, 2);
    if (!c->work || !c->back || !s->big) {
        ps_free(c->work);
        ps_free(c->back);
        ps_free(s->big);
        ps_free(s);
        return NULL;
    }
    pyx_buf_init(&c->buf, c->work, PYX_W, PYX_H);

    /* everything of the view in one box on the root, so what was behind it
     * (the list) comes back by deleting the box */
    s->box = lv_obj_create(root);
    lv_obj_remove_style_all(s->box);
    lv_obj_set_size(s->box, BIG_W, BIG_H);
    lv_obj_set_pos(s->box, 0, 0);
    lv_obj_set_style_bg_color(s->box, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s->box, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s->box, LV_OBJ_FLAG_SCROLLABLE);

#ifdef AOS_SIM
    s->surface = lv_canvas_create(s->box);
    lv_canvas_set_buffer(s->surface, s->big, BIG_W, BIG_H, LV_COLOR_FORMAT_RGB565);
    lv_image_set_antialias(s->surface, false);
#else
    s->surface = lv_obj_create(s->box);
    lv_obj_remove_style_all(s->surface);
#endif
    lv_obj_set_size(s->surface, BIG_W, BIG_H);
    lv_obj_set_pos(s->surface, 0, 0);
    lv_obj_remove_flag(s->surface, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s->surface, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s->surface, touch_cb, LV_EVENT_PRESSED, s);
    lv_obj_add_event_cb(s->surface, touch_cb, LV_EVENT_PRESSING, s);
    lv_obj_add_event_cb(s->surface, touch_cb, LV_EVENT_RELEASED, s);
    aos_gesture_attach(s->surface, 0, gesture_cb, s);

    output_build(s);
    reload(s);
    s->timer = lv_timer_create(frame_cb, PYS_FRAME_MS, s);
    return s;
}

bool pys_close(pys_t *s)
{
    if (!s) return true;
    if (s->timer) lv_timer_delete(s->timer);
    s->timer = NULL;
    bool stopped = !s->started || py_stop();
    gestures_flag(s, false);
    if (s->box) lv_obj_delete(s->box);
    if (!stopped) {
        /* its worker may still write into the canvas: a leak beats that */
        aos_hal_log("python", "%s: the script did not stop, its memory is left", s->file);
        return false;
    }
    pyc_current = NULL;
    ps_free(s->c.work);
    ps_free(s->c.back);
    ps_free(s->big);
    ps_free(s);
    return true;
}

/* ~5 times a second: starting again after ↻ or a tap on the error, and the
 * file watched once a second. true when the view wants to be closed (✕,
 * sys.exit()): the owner closes it from its tick. */
bool pys_tick(pys_t *s)
{
    if (!s) return false;
    if (s->want_close) return true;
    if (s->want_reload) {
        reload(s);
        return false;
    }
    if (now_ms() - s->watch_at < 1000) return false;
    s->watch_at = now_ms();
    char path[160];
    struct stat st;
    if (!py_apps_path(s->file, path, sizeof path) || stat(path, &st) != 0) return false;
    if (st.st_mtime == s->watch_mtime && (long)st.st_size == s->watch_size) return false;
    reload(s);
    return false;
}

/* ==========================================================================
 * A script as an app of its own: py.<name>
 * ========================================================================== */

/* "py.gatitos" -> "gatitos.py" */
static void file_of(const char *id, char *out, size_t n)
{
    const char *base = id && !strncmp(id, "py.", 3) ? id + 3 : id;
    snprintf(out, n, "%s.py", base ? base : "");
}

static void *app_create(aos_app_t *self, lv_obj_t *root)
{
    char file[48];
    file_of(self->desc.id, file, sizeof file);
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    return pys_open(self, root, file);
}

static void app_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    pys_close(inst);
}

static void app_tick(aos_app_t *self, void *inst)
{
    (void)self;
    if (pys_tick(inst)) aos_ui_back();
}

void py_script_describe(aos_app_t *app)
{
    app->create  = app_create;
    app->destroy = app_destroy;
    app->tick    = app_tick;
}
