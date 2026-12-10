/*
 * PYTHON - MicroPython on the watch: a console, and every .py of the card's
 * /python/apps an app of the launcher.
 *
 * This module declares one app per script, as Lua's does
 * (AOS_APP_ENTRY_MANY): index 0 is the console, "aos.python"; the others are
 * "py.<name>", one per /python/apps/<name>.py, whose view is py_script.c.
 * The interpreter (py_rt.c) is paid for once; every script after that is
 * data.
 *
 * The console, laid out for a finger on 368x448 (FULLSCREEN):
 *
 *     y   6..118   the text, JetBrains Mono 16 (35 columns); tap it to hide
 *                  the keyboard and read, tap it again to bring it back
 *     y 122..162   the line being typed (20 px), with the prompt; a tap on
 *                  it puts the cursor there. Beside it one button: the
 *                  keyboard (hide/show), ✕ (drop a half-typed block) or
 *                  ■ (stop what runs), whichever applies
 *     y 168..390   the keyboard (py_kbd.c), all of it above y 390, where the
 *                  touch stops reading
 *     y 396..440   the state, as text only: that strip can be seen and not
 *                  touched
 *
 * While a program runs the keyboard steps aside, so what it prints has the
 * screen, and comes back for input() and when it ends. With the keyboard
 * hidden the text runs down to y 338 and the line sits just above the strip.
 *
 * As on a computer: def, for, if... go on with "... " until an empty line
 * runs them, the indentation follows (four more after a colon, ⌫ in the
 * leading spaces takes four), ↑ ↓ on the 123 page bring back the lines typed
 * before, kept in data/python_hist.txt.
 */
#include "py_app.h"
#include "py_kbd.h"
#include "py_mem.h"
#include "py_rt.h"
#include "py_samples.h"
#include "py_term.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"
#include "lvgl.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

LV_FONT_DECLARE(py_mono_16);
LV_FONT_DECLARE(py_mono_20);

bool mp_repl_continue_with_input(const char *input);   /* py/repl.h: plain text, no interpreter */

#define HEAP_BYTES   (1024u * 1024)         /* to start: it grows (py_rt.c) */
#define INPUT_MAX    512
#define HIST_MAX     100
#define TICK_MS      30

#define PAD          6
#define TERM_Y       10
#define ROW_H        40
#define BTN_W        48
#define KBD_Y        168
#define STRIP_Y      396
#define TOUCH_MAX    390                    /* AOS_TOUCH_Y_MAX: nothing tappable below */

/* ">>>", the prompt, in Python's yellow on its blue, and a cursor. Each
 * chevron is five overlapping squares along its two strokes and not two
 * rotated bars: a rotated shape costs the launcher a layer of its own every
 * frame it scrolls (docs/APP-GUIDE.md). Python's logo is the PSF's trademark
 * and not used: the prompt says what this is. */
#define PY_SQ(x, y) AIC_RECT(AIC_CENTER, (x), (y), 8, 8, 1, AIC_C_LIT(0xFFD43B), 255)
#define PY_CHEVRON(x) PY_SQ((x) - 10, -14), PY_SQ((x) - 5, -7), PY_SQ((x), 0), \
                      PY_SQ((x) - 5, 7), PY_SQ((x) - 10, 14)

static const uint8_t PY_ICON[] = {
    AIC_HEADER,
    PY_CHEVRON(-12),
    PY_CHEVRON(5),
    PY_CHEVRON(22),
    AIC_RECT(AIC_CENTER, 29, 14, 11, 4, 1, AIC_C_TEXT, 255),
    AIC_END
};

typedef struct {
    aos_app_t  *app;
    lv_obj_t   *root, *term, *inbox, *btn, *btn_label, *status, *kbd;
    lv_timer_t *timer;
    bool        want_kbd;           /* the user's: shown unless something runs */
    bool        kbd_shown;
    bool        want_stop;          /* the side button, acted on in the timer */
    int         shown_mode;         /* what the button and the layout show now */
    uint32_t    status_at, run_t0;
    int         last_state;         /* busy and asking, as last seen */
    bool        was_busy;
    /* PY_TYPE: lines to type, for the simulator (getenv is NULL on the
     * watch, so this costs nothing there, as Lua's LUA_RUN) */
    const char *typing;
    uint32_t    typed_at;
    /* the line being typed */
    char        line[INPUT_MAX];
    int         len, cur;           /* bytes; the cursor is a byte offset */
    int         hscroll;            /* the first character shown */
    /* a statement over several lines, until it is complete */
    char       *block;
    size_t      block_n;
    /* the lines typed before */
    char       *hist[HIST_MAX];
    int         nhist, hpos;        /* hpos == nhist: the line being typed */
    char        saved[INPUT_MAX];   /* it, while going through the history */
} con_t;

enum { MODE_IDLE, MODE_BLOCK, MODE_BUSY };

/* ==========================================================================
 * The history
 * ========================================================================== */

static bool hist_path(char *out, size_t n)
{
    const char *d = aos_hal_path_data();
    if (!d) return false;
    return snprintf(out, n, "%s/python_hist.txt", d) < (int)n;
}

static void hist_add(con_t *p, const char *s)
{
    if (!*s) return;
    if (p->nhist && !strcmp(p->hist[p->nhist - 1], s)) return;
    if (p->nhist == HIST_MAX) {
        ps_free(p->hist[0]);
        memmove(p->hist, p->hist + 1, sizeof(char *) * (HIST_MAX - 1));
        p->nhist--;
    }
    size_t n = strlen(s);
    char *c = ps_malloc(n + 1);
    if (!c) return;
    memcpy(c, s, n + 1);
    p->hist[p->nhist++] = c;
}

/* read whole and split: the firmware lends no fgets */
static void hist_load(con_t *p)
{
    char path[200];
    if (!hist_path(path, sizeof path)) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    char *buf = len > 0 && len < 256 * 1024 ? ps_malloc((size_t)len + 1) : NULL;
    if (buf) {
        size_t got = fread(buf, 1, (size_t)len, f);
        buf[got] = 0;
        for (char *s = buf; *s;) {
            char *e = s;
            while (*e && *e != '\n' && *e != '\r') e++;
            char end = *e;
            *e = 0;
            if (e - s < INPUT_MAX) hist_add(p, s);
            s = end ? e + 1 : e;
        }
        ps_free(buf);
    }
    fclose(f);
}

static void hist_save(con_t *p)
{
    char path[200];
    if (!hist_path(path, sizeof path) || !p->nhist) return;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    for (int i = 0; i < p->nhist; i++) {
        fwrite(p->hist[i], 1, strlen(p->hist[i]), f);
        fwrite("\n", 1, 1, f);
    }
    fclose(f);
}

/* ==========================================================================
 * The line being typed
 * ========================================================================== */

static const char *prompt(con_t *p)
{
    if (py_wants_input()) return "";            /* input() printed its own */
    return p->block_n ? "... " : ">>> ";
}

static int u8len(const char *s, int n)
{
    int c = 0;
    for (int i = 0; i < n; i++) c += ((unsigned char)s[i] & 0xC0) != 0x80;
    return c;
}

static int u8off(const char *s, int len, int c)
{
    int i = 0;
    while (i < len && c > 0) {
        i++;
        while (i < len && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
        c--;
    }
    return i;
}

static int inbox_cols(con_t *p, lv_area_t *c, int *cw)
{
    lv_obj_get_content_coords(p->inbox, c);
    *cw = lv_font_get_glyph_width(&py_mono_20, 'M', 0);
    return lv_area_get_width(c) / *cw;
}

static void inbox_draw(lv_event_t *e)
{
    con_t *p = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    int cw;
    int cols = inbox_cols(p, &c, &cw);
    const lv_font_t *f = &py_mono_20;
    int lh = lv_font_get_line_height(f);
    const char *pr = prompt(p);
    int plen = (int)strlen(pr);
    int avail = cols - plen - 1;
    if (avail < 4) avail = 4;
    int cc = u8len(p->line, p->cur);            /* the cursor's column in the text */
    if (cc < p->hscroll) p->hscroll = cc;
    if (cc > p->hscroll + avail) p->hscroll = cc - avail;
    int i = u8off(p->line, p->len, p->hscroll);
    int j = i + u8off(p->line + i, p->len - i, avail);
    char buf[INPUT_MAX + 8];
    snprintf(buf, sizeof buf, "%s%.*s", pr, j - i, p->line + i);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.text = buf;
    d.text_local = 1;
    d.color = lv_color_hex(0xF2F2F7);
    int y = c.y1 + (lv_area_get_height(&c) - lh) / 2;
    lv_area_t a = { c.x1, y, c.x2 + cw, y + lh };
    lv_draw_label(layer, &d, &a);
    /* the prompt in the console's blue, over the same place */
    if (plen) {
        d.text = pr;
        d.color = lv_color_hex(0x7FD4FF);
        lv_draw_label(layer, &d, &a);
    }
    /* the cursor: a bar before the character it stands on */
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(0xFFD43B);
    int x = c.x1 + (plen + cc - p->hscroll) * cw;
    lv_area_t ca = { x, y + 1, x + 1, y + lh - 1 };
    lv_draw_rect(layer, &r, &ca);
}

static void inbox_refresh(con_t *p)
{
    if (p->inbox) lv_obj_invalidate(p->inbox);
}

/* a tap on the line puts the cursor there */
static void inbox_click(lv_event_t *e)
{
    con_t *p = lv_event_get_user_data(e);
    lv_point_t pt;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_indev_get_point(indev, &pt);
    lv_area_t c;
    int cw;
    inbox_cols(p, &c, &cw);
    int col = (pt.x - c.x1 + cw / 2) / cw - (int)strlen(prompt(p)) + p->hscroll;
    if (col < 0) col = 0;
    p->cur = u8off(p->line, p->len, col);
    inbox_refresh(p);
}

static void line_set(con_t *p, const char *s)
{
    snprintf(p->line, sizeof p->line, "%s", s);
    p->len = p->cur = (int)strlen(p->line);
    p->hscroll = 0;
    inbox_refresh(p);
}

static void line_insert(con_t *p, const char *s)
{
    int n = (int)strlen(s);
    if (p->len + n >= INPUT_MAX) return;
    memmove(p->line + p->cur + n, p->line + p->cur, p->len - p->cur + 1);
    memcpy(p->line + p->cur, s, n);
    p->len += n;
    p->cur += n;
    inbox_refresh(p);
}

static void line_backspace(con_t *p)
{
    if (!p->cur) return;
    int i = p->cur - 1;
    while (i > 0 && ((unsigned char)p->line[i] & 0xC0) == 0x80) i--;
    /* a whole indent level at once, in the leading spaces */
    bool lead = true;
    for (int k = 0; k < p->cur; k++) lead &= p->line[k] == ' ';
    if (lead && p->cur >= 4 && p->cur % 4 == 0) i = p->cur - 4;
    memmove(p->line + i, p->line + p->cur, p->len - p->cur + 1);
    p->len -= p->cur - i;
    p->cur = i;
    inbox_refresh(p);
}

static void hist_move(con_t *p, int dir)
{
    if (!p->nhist) return;
    if (p->hpos == p->nhist) snprintf(p->saved, sizeof p->saved, "%s", p->line);
    int n = p->hpos + dir;
    if (n < 0) n = 0;
    if (n > p->nhist) n = p->nhist;
    p->hpos = n;
    line_set(p, n == p->nhist ? p->saved : p->hist[n]);
}

/* ==========================================================================
 * Layout and state
 * ========================================================================== */

static void layout(con_t *p)
{
    bool k = p->kbd_shown;
    int row_y = k ? KBD_Y - 6 - ROW_H : TOUCH_MAX - 6 - ROW_H;
    lv_obj_set_pos(p->term, PAD + 2, TERM_Y);
    lv_obj_set_size(p->term, 368 - 2 * PAD - 4, row_y - 4 - TERM_Y);
    lv_obj_set_pos(p->inbox, PAD, row_y);
    lv_obj_set_pos(p->btn, 368 - PAD - BTN_W, row_y);
    if (k) lv_obj_remove_flag(p->kbd, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(p->kbd, LV_OBJ_FLAG_HIDDEN);
    term_follow(p->term);
}

static void status_set(con_t *p)
{
    char s[96];
    if (!py_started()) {
        snprintf(s, sizeof s, "%s", _("Sin intérprete"));
    } else if (py_wants_input()) {
        snprintf(s, sizeof s, "%s", _("input(): escribí y Enter"));
    } else if (py_busy() && !py_boot_ms()) {
        snprintf(s, sizeof s, "%s", _("Arrancando MicroPython..."));
    } else if (py_busy()) {
        snprintf(s, sizeof s, _("Corriendo, %u s"), (unsigned)((aos_hal_uptime_ms() - p->run_t0) / 1000));
    } else {
        size_t used, free_, total;
        py_mem(&used, &free_, &total);
        snprintf(s, sizeof s, _("Listo · %u KB de %u KB"), (unsigned)(used / 1024),
                 (unsigned)(total / 1024));
    }
    lv_label_set_text(p->status, s);
}

/* the button beside the line, and whether the keyboard shows */
static void refresh(con_t *p)
{
    /* while input() waits the keyboard is there whatever the user chose,
     * and the button still stops the program */
    bool asking = py_wants_input();
    bool busy = py_busy();
    int mode = busy ? MODE_BUSY : p->block_n ? MODE_BLOCK : MODE_IDLE;
    bool kbd = asking || (p->want_kbd && !busy);
    if (mode != p->shown_mode) {
        p->shown_mode = mode;
        lv_label_set_text(p->btn_label, mode == MODE_BUSY ? LV_SYMBOL_STOP :
                                        mode == MODE_BLOCK ? LV_SYMBOL_CLOSE : LV_SYMBOL_KEYBOARD);
        lv_obj_set_style_bg_color(p->btn, lv_color_hex(mode == MODE_BUSY ? 0xB3261E : 0x2A2A30), 0);
    }
    if (kbd != p->kbd_shown) {
        p->kbd_shown = kbd;
        layout(p);
    }
    status_set(p);
}

/* ==========================================================================
 * Running
 * ========================================================================== */

static void echo(con_t *p, const char *pr, const char *s)
{
    term_write(p->term, pr, strlen(pr), TERM_IN);
    term_write(p->term, s, strlen(s), TERM_IN);
    term_write(p->term, "\n", 1, TERM_IN);
}

static void block_add(con_t *p, const char *s)
{
    size_t n = strlen(s);
    char *nb = ps_realloc(p->block, p->block_n + n + 2);
    if (!nb) return;
    p->block = nb;
    memcpy(p->block + p->block_n, s, n);
    p->block_n += n;
    p->block[p->block_n++] = '\n';
    p->block[p->block_n] = 0;
}

static void block_drop(con_t *p)
{
    ps_free(p->block);
    p->block = NULL;
    p->block_n = 0;
}

static void enter(con_t *p)
{
    char line[INPUT_MAX];
    snprintf(line, sizeof line, "%s", p->line);
    if (py_wants_input()) {
        echo(p, "", line);
        py_give_input(line);
        line_set(p, "");
        return;
    }
    if (py_busy()) return;                      /* the line waits in the box */
    echo(p, prompt(p), line);
    hist_add(p, line);
    p->hpos = p->nhist;
    block_add(p, line);
    if (!p->block) return;
    /* the block without its last newline is what the REPL looks at */
    p->block[p->block_n - 1] = 0;
    bool more = mp_repl_continue_with_input(p->block);
    p->block[p->block_n - 1] = '\n';
    if (more) {
        /* the same indent, and one more after a colon */
        int ind = 0;
        while (line[ind] == ' ') ind++;
        int e = (int)strlen(line);
        while (e > 0 && line[e - 1] == ' ') e--;
        if (e > 0 && line[e - 1] == ':') ind += 4;
        if (ind > 40) ind = 40;
        char sp[48];
        memset(sp, ' ', ind);
        sp[ind] = 0;
        line_set(p, sp);
        refresh(p);
        return;
    }
    p->block[--p->block_n] = 0;
    bool blank = true;
    for (size_t i = 0; i < p->block_n; i++) blank &= p->block[i] == ' ' || p->block[i] == '\n';
    if (!blank && py_run(p->block, "<stdin>", PY_SINGLE)) {
        p->run_t0 = (uint32_t)aos_hal_uptime_ms();
        p->was_busy = true;
    }
    block_drop(p);
    line_set(p, "");
    refresh(p);
}

static void stop(con_t *p)
{
    if (py_busy()) {
        py_interrupt();
    } else if (p->block_n) {
        /* a half-typed block dropped, as Ctrl-C does on a computer */
        block_drop(p);
        term_write(p->term, "KeyboardInterrupt\n", 18, TERM_ERR);
        line_set(p, "");
        refresh(p);
    }
}

static void key(void *user, const char *k)
{
    con_t *p = user;
    if (!strcmp(k, "/enter")) enter(p);
    else if (!strcmp(k, "/bs")) line_backspace(p);
    else if (!strcmp(k, "/tab")) line_insert(p, "    ");
    else if (!strcmp(k, "/up")) hist_move(p, -1);
    else if (!strcmp(k, "/down")) hist_move(p, 1);
    else line_insert(p, k);
}

static void btn_cb(lv_event_t *e)
{
    con_t *p = lv_event_get_user_data(e);
    if (p->shown_mode == MODE_IDLE) {
        p->want_kbd = !p->want_kbd;
        refresh(p);
    } else {
        stop(p);
    }
}

/* a tap on the text: the keyboard steps aside to read, or comes back */
static void term_click(lv_event_t *e)
{
    con_t *p = lv_event_get_user_data(e);
    p->want_kbd = !p->want_kbd;
    refresh(p);
}

static void tick_cb(lv_timer_t *t)
{
    con_t *p = lv_timer_get_user_data(t);
    char buf[1024];
    size_t n;
    int rounds = 0;
    /* a program that prints without a pause gets 16 KB a tick, and the
     * console stays responsive */
    while (rounds++ < 16 && (n = py_take_output(buf, sizeof buf)) > 0) term_write(p->term, buf, n, TERM_OUT);
    if (p->want_stop) {
        p->want_stop = false;
        stop(p);
    }
    bool busy = py_busy();
    if (p->was_busy && !busy) {
        p->was_busy = false;
        inbox_refresh(p);                       /* the prompt is back */
    }
    if (busy && py_wants_input()) inbox_refresh(p);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (p->typing && *p->typing && (py_ready() || py_wants_input()) && now - p->typed_at > 300) {
        p->typed_at = now;
        const char *e = strchr(p->typing, '\n');
        size_t n = e ? (size_t)(e - p->typing) : strlen(p->typing);
        char l[INPUT_MAX];
        snprintf(l, sizeof l, "%.*s", (int)n, p->typing);
        p->typing = e ? e + 1 : p->typing + n;
        /* what the console put there (an indent) stays: a typed line
         * comes with its own */
        line_set(p, l);
        enter(p);
    }
    int state = (busy ? 2 : 0) | (py_wants_input() ? 1 : 0);
    if (state != p->last_state || now - p->status_at >= 250) {
        p->last_state = state;
        p->status_at = now;
        refresh(p);
    }
}

/* ==========================================================================
 * The console as an app
 * ========================================================================== */

static lv_obj_t *box(lv_obj_t *parent, int w, int h, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 10, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void *con_create(aos_app_t *self, lv_obj_t *root)
{
    con_t *p = ps_calloc(1, sizeof *p);
    if (!p) return NULL;
    p->app = self;
    p->root = root;
    p->want_kbd = true;
    p->kbd_shown = true;
    p->shown_mode = -1;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    p->term = term_create(root, &py_mono_16);
    lv_obj_add_flag(p->term, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p->term, term_click, LV_EVENT_CLICKED, p);

    p->inbox = box(root, 368 - 2 * PAD - BTN_W - 6, ROW_H, 0x16161A);
    lv_obj_set_style_border_color(p->inbox, lv_color_hex(0x3A3A44), 0);
    lv_obj_set_style_border_width(p->inbox, 1, 0);
    lv_obj_set_style_pad_hor(p->inbox, 8, 0);
    lv_obj_add_flag(p->inbox, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p->inbox, inbox_draw, LV_EVENT_DRAW_MAIN_END, p);
    lv_obj_add_event_cb(p->inbox, inbox_click, LV_EVENT_CLICKED, p);

    p->btn = box(root, BTN_W, ROW_H, 0x2A2A30);
    lv_obj_add_flag(p->btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(p->btn, lv_color_hex(0x5A5A66), LV_STATE_PRESSED);
    lv_obj_add_event_cb(p->btn, btn_cb, LV_EVENT_CLICKED, p);
    p->btn_label = lv_label_create(p->btn);
    lv_obj_set_style_text_font(p->btn_label, &aos_montserrat_20, 0);
    lv_obj_set_style_text_color(p->btn_label, lv_color_hex(0xF2F2F7), 0);
    lv_obj_center(p->btn_label);

    p->kbd = kbd_create(root, key, p);
    lv_obj_set_pos(p->kbd, 0, KBD_Y);

    p->status = lv_label_create(root);
    lv_obj_set_width(p->status, 300);
    lv_obj_set_style_text_align(p->status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(p->status, &aos_montserrat_14, 0);
    lv_obj_set_style_text_color(p->status, lv_color_hex(0x8E8E93), 0);
    lv_label_set_long_mode(p->status, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(p->status, 34, STRIP_Y + 8);

    p->typing = getenv("PY_TYPE");
    if (getenv("PY_NO_KBD")) p->want_kbd = p->kbd_shown = false;
    layout(p);
    hist_load(p);
    p->hpos = p->nhist;

    const char *hello = "MicroPython 1.29.0 \xc2\xb7 ESP32-S3\n";
    term_write(p->term, hello, strlen(hello), TERM_INFO);
    const char *hint = _("help() para empezar. Tocá el texto para leer con todo el lugar.\n");
    term_write(p->term, hint, strlen(hint), TERM_INFO);

    if (!py_start(HEAP_BYTES)) {
        const char *no = _("No hay memoria para el intérprete");
        term_write(p->term, no, strlen(no), TERM_ERR);
        term_write(p->term, "\n", 1, TERM_ERR);
    }
    refresh(p);
    p->timer = lv_timer_create(tick_cb, TICK_MS, p);
    return p;
}

static void con_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    con_t *p = inst;
    if (!p) return;
    if (p->timer) lv_timer_delete(p->timer);
    py_stop();
    hist_save(p);
    for (int i = 0; i < p->nhist; i++) ps_free(p->hist[i]);
    ps_free(p->block);
    ps_free(p);
}

/* The side button stops what runs; otherwise it does what it always does. */
static bool con_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)action;
    con_t *p = inst;
    if (!p || !py_busy()) return false;
    p->want_stop = true;
    return true;
}

/* ==========================================================================
 * One app per script (as Lua's, apps/lua/main/lua_app.c)
 *
 * The index is not the identity: what an app is comes from its id,
 * "py.gatitos" is gatitos.py, which does not move when a script is added.
 * The scan is sorted so the same card gives the same answer twice.
 * ========================================================================== */

#define PY_MAX_APPS   128
#define AIC_SEEN_MAX  64

static char s_apps_names[PY_MAX_APPS][48];
static int  s_apps_count;
static char s_aic_names[AIC_SEEN_MAX][48];
static int  s_aic_count;
static bool s_aic_overflow;

bool py_apps_path(const char *name, char *out, size_t n)
{
    const char *sd = aos_hal_path_sd_root();
    if (!sd) return false;
    int k = snprintf(out, n, "%s/python/apps/%s", sd, name);
    return k > 0 && (size_t)k < n;
}

static int by_name(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

/* The samples (scripts/, carried as py_samples.c), the first time there is
 * no /python/apps at all: a folder that is there, even empty, is left
 * alone, so deleting a sample is for good. */
static void samples_write(const char *dir)
{
    char path[200];
    snprintf(path, sizeof path, "%s/python", aos_hal_path_sd_root());
    mkdir(path, 0777);
    if (mkdir(dir, 0777) != 0) return;
    for (const py_sample_t *x = py_samples; x->name; x++) {
        snprintf(path, sizeof path, "%s/%s", dir, x->name);
        FILE *f = fopen(path, "wb");
        if (!f) continue;
        fwrite(x->text, 1, x->len, f);
        fclose(f);
    }
    aos_hal_log("python", "%s: the samples written", dir);
}

static void app_scan(void)
{
    s_apps_count = 0;
    char dir[128];
    if (!py_apps_path("", dir, sizeof dir)) return;
    dir[strlen(dir) - 1] = 0;                   /* no slash at the end */
    struct stat st;
    if (stat(dir, &st) != 0) samples_write(dir);
    DIR *d = opendir(dir);
    if (!d) return;
    s_aic_count = 0;
    s_aic_overflow = false;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *dot = strrchr(e->d_name, '.');
        if (dot && strcasecmp(dot, ".aic") == 0) {
            size_t base = (size_t)(dot - e->d_name);
            if (s_aic_count < AIC_SEEN_MAX && base < sizeof(s_aic_names[0])) {
                memcpy(s_aic_names[s_aic_count], e->d_name, base);
                s_aic_names[s_aic_count][base] = '\0';
                s_aic_count++;
            } else {
                s_aic_overflow = true;
            }
            continue;
        }
        /* a name starting with '_' is a module for the others, not an app */
        if (!dot || strcasecmp(dot, ".py") != 0 || e->d_name[0] == '.' || e->d_name[0] == '_' ||
            s_apps_count >= PY_MAX_APPS) {
            continue;
        }
        /* "py." and the name must fit the loader's 40-byte id: a truncated
         * id would open onto a file that does not exist */
        size_t n = strlen(e->d_name);
        if (n >= sizeof(s_apps_names[0]) || n + 3 >= 40) continue;
        memcpy(s_apps_names[s_apps_count], e->d_name, n + 1);
        s_apps_count++;
    }
    closedir(d);
    qsort(s_apps_names, (size_t)s_apps_count, sizeof(s_apps_names[0]), by_name);
    aos_hal_log("python", "%s: %d script%s for the launcher", dir, s_apps_count, s_apps_count == 1 ? "" : "s");
}

/* "# @name Gatitos" in the first lines; else the file's name */
static void app_label(const char *file, char *out, size_t out_len)
{
    snprintf(out, out_len, "%s", file);
    char *dot = strrchr(out, '.');
    if (dot) *dot = '\0';
    char path[160];
    if (!py_apps_path(file, path, sizeof path)) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char head[256];
    size_t got = fread(head, 1, sizeof(head) - 1, f);
    fclose(f);
    head[got] = '\0';
    const char *tag = strstr(head, "@name");
    if (!tag) return;
    tag += 5;
    while (*tag == ' ' || *tag == '\t') tag++;
    size_t n = 0;
    while (tag[n] && tag[n] != '\n' && tag[n] != '\r' && n < out_len - 1) n++;
    while (n > 0 && (tag[n - 1] == ' ' || tag[n - 1] == '\t')) n--;
    if (n > 0) {
        memcpy(out, tag, n);
        out[n] = '\0';
    }
}

/* a colour per script, from its name: Python's blues and yellows */
static uint32_t app_hue(const char *name, bool second)
{
    static const uint32_t PAIRS[][2] = {
        { 0x306998, 0x1B3D5C }, { 0xFFD43B, 0xB38F12 }, { 0x4B8BBE, 0x255A85 },
        { 0x646464, 0x2E2E2E }, { 0x30D158, 0x1A7F36 }, { 0xFF9F0A, 0xB36A00 },
        { 0xBF5AF2, 0x7A2FA0 }, { 0xFF375F, 0xA61E3A },
    };
    uint32_t h = 2166136261u;
    for (const char *c = name; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
    return PAIRS[h % (sizeof(PAIRS) / sizeof(PAIRS[0]))][second ? 1 : 0];
}

static bool aic_listed(const char *file)
{
    if (s_aic_overflow) return true;
    const char *dot = strrchr(file, '.');
    size_t base = dot ? (size_t)(dot - file) : strlen(file);
    for (int i = 0; i < s_aic_count; i++) {
        if (strlen(s_aic_names[i]) == base && strncmp(s_aic_names[i], file, base) == 0) return true;
    }
    return false;
}

/* an .aic beside the script is its icon (docs/ICONS.md) */
static void app_icon(aos_app_t *app, const char *file)
{
    if (!aic_listed(file)) return;
    char path[176];
    if (!py_apps_path(file, path, sizeof path)) return;
    char *dot = strrchr(path, '.');
    if (!dot) return;
    snprintf(dot, sizeof(path) - (size_t)(dot - path), ".aic");
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    if (len > 0 && len <= 2048) {
        uint8_t *blob = ps_malloc((size_t)len);
        if (blob) {
            if (fread(blob, 1, (size_t)len, f) == (size_t)len) aos_icon_set_ops(app, blob, (size_t)len);
            ps_free(blob);
        }
    }
    fclose(f);
}

/* the strings of a descriptor outlive this call, one buffer per app (the
 * simulator keeps the pointers; Lua's app found that out) */
static char s_ids[PY_MAX_APPS][52];
static char s_names[PY_MAX_APPS][48];

static bool describe_console(aos_app_t *app)
{
    app->desc.id       = "aos.python";
    app->desc.name     = "Python";
    app->desc.icon     = ">>>";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x306998;
    app->desc.color_b  = 0x1B3D5C;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 905;
    aos_icon_set_ops(app, PY_ICON, sizeof PY_ICON);

    app->create  = con_create;
    app->destroy = con_destroy;
    app->button  = con_button;
    return true;
}

static uint32_t py_count(void)
{
    app_scan();
    return 1u + (uint32_t)s_apps_count;
}

static bool py_describe(aos_app_t *app, uint32_t index)
{
    if (index == 0) return describe_console(app);
    if (s_apps_count == 0) app_scan();          /* reopened on the board: scan again */
    uint32_t i = index - 1;
    if (i >= (uint32_t)s_apps_count) return false;
    const char *file = s_apps_names[i];
    char *id = s_ids[i];
    char *name = s_names[i];
    snprintf(id, sizeof(s_ids[0]), "py.%s", file);
    char *dot = strrchr(id, '.');
    if (dot && strcasecmp(dot, ".py") == 0) *dot = '\0';
    app_label(file, name, sizeof(s_names[0]));

    app->desc.id       = id;
    app->desc.name     = name;
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = app_hue(file, false);
    app->desc.color_b  = app_hue(file, true);
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 906 + (int32_t)i;
    py_script_describe(app);
    app_icon(app, file);
    return true;
}

AOS_APP_ENTRY_MANY(py_count, py_describe);
