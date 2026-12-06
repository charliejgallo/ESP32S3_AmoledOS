/*
 * PALABRA - guess the five-letter word in six tries, in Spanish, English or
 * German: the word of the day (the same on every watch) and free games.
 *
 *   MENU    the day's word, a free game, the language, the keyboard, records
 *   GAME    the 6 x 5 grid on top, the keyboard under it, a line of text in
 *           the strip the touch does not reach; at the end a card over the
 *           keyboard
 *   STATS   played, won, streak, best and the spread of the tries
 *
 * THE KEYBOARD. 26 to 29 letters, enter and delete in 360 x 192 px, for one
 * finger. A key is chosen on RELEASE, not on press: while the finger is down
 * the key under it is lit and shown big above it (the "lupa"), and sliding
 * moves the choice to the neighbour; sliding up off the keyboard cancels.
 * Every touch maps to the nearest key, so the gaps catch nothing. Two layouts
 * share that engine: QWERTY (QWERTZ in German, the default) and ABC, eight
 * columns in alphabetical order with bigger keys. README.md says why.
 *
 * Every screen change is noted in an event and done from the timer: it
 * deletes the object whose event is being dispatched (APP-API).
 */
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"
#include "pal_game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "palabra"

/* ------------------------------------------------------------------ icon */

/* Two rows of three tiles, as a finished game looks: green, yellow, grey. */
static const uint8_t PALABRA_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -26, -14, 23, 23, 4, AIC_C_LIT(0x3E9B4F), 255),
    AIC_RECT(AIC_CENTER,   0, -14, 23, 23, 4, AIC_C_LIT(0xC9A227), 255),
    AIC_RECT(AIC_CENTER,  26, -14, 23, 23, 4, AIC_C_LIT(0x48484C), 255),
    AIC_RECT(AIC_CENTER, -26,  13, 23, 23, 4, AIC_C_LIT(0x3E9B4F), 255),
    AIC_RECT(AIC_CENTER,   0,  13, 23, 23, 4, AIC_C_LIT(0x3E9B4F), 255),
    AIC_RECT(AIC_CENTER,  26,  13, 23, 23, 4, AIC_C_LIT(0x3E9B4F), 255),
    AIC_END
};

/* --------------------------------------------------------------- colours */

#define C_BG        0x000000
#define C_TEXT      0xFFFFFF
#define C_DIM       0x8E8E93
#define C_EMPTY     0x3A3A3C    /* an empty tile's border */
#define C_TYPED     0x8E8E93    /* a typed tile's border  */
#define C_ABSENT    0x3A3A3C
#define C_PRESENT   0xC9A227
#define C_CORRECT   0x3E9B4F
#define C_KEY       0x5A5A5F    /* a key not tried yet */
#define C_KEY_OFF   0x1E1E20    /* a letter that is not in the word */
#define C_KEYTXT_OFF 0x6E6E73
#define C_BTN       0x2C2C2E
#define C_RED       0xFF453A

static const uint32_t STATE_COL[4] = { C_KEY, C_KEY_OFF, C_PRESENT, C_CORRECT };

/* ---------------------------------------------------------------- layout */

#define SCR_W       368
#define SCR_H       448
#define TILE        28
#define TGAP        4
#define GRID_W      (PAL_LEN * TILE + (PAL_LEN - 1) * TGAP)     /* 156 */
#define GRID_X      ((SCR_W - GRID_W) / 2)
#define GRID_Y      6
#define KB_X        4
#define KB_W        360
#define KB_Y        200
#define KB_H        190                                         /* to y = 390 */
#define MSG_Y       398

#define K_ENTER     100
#define K_DEL       101
#define K_UP        102
#define K_GROUP     200
#define MAX_KEYS    40

enum { SCR_NONE = -1, SCR_MENU = 0, SCR_GAME, SCR_STATS };

enum {
    B_NONE = 0, B_DAILY, B_FREE, B_LANG, B_KB, B_STATS, B_MENU, B_AGAIN, B_BACK
};

typedef struct {
    int16_t   x, y, w, h;
    uint8_t   code;
    lv_obj_t *box, *lbl;
} kb_key_t;

static const char *const LANG_NAME[PAL_LANGS] = { "Español", "English", "Deutsch" };
static const char *const LANG_CODE[PAL_LANGS] = { "ES", "EN", "DE" };

/* the rows of each layout, '1' enter and '2' delete */
static const char *const QWERTY[PAL_LANGS][4] = {
    { "QWERTYUIOP", "ASDFGHJKLÑ", "1ZXCVBNM2", NULL },
    { "QWERTYUIOP", "ASDFGHJKL", "1ZXCVBNM2", NULL },
    { "QWERTZUIOPÜ", "ASDFGHJKLÖÄ", "1YXCVBNM2", NULL },
};
static const char *const ABCKB[PAL_LANGS][4] = {
    { "ABCDEFGH", "IJKLMNÑO", "PQRSTUVW", "XYZ21" },
    { "ABCDEFGH", "IJKLMNOP", "QRSTUVWX", "YZ21" },
    { "ABCDEFGH", "IJKLMNOP", "QRSTUVWX", "YZÄÖÜ21" },
};

/* --------------------------------------------------------------- state */

static struct {
    aos_app_t  *self;
    lv_obj_t   *root, *page;
    lv_timer_t *timer;
    bool        closing;
    int         screen, want_screen;
    int         action;
    bool        want_back;
    bool        dev;            /* a development switch is on: nothing saved */

    pal_save_t  sv;
    char        save_path[128], pack_path[128];
    pal_dict_t  dict;
    bool        have_pack;
    int         lang;           /* the language being played */
    int32_t     today;          /* day number, 0 if the clock is not set */

    /* the game on screen */
    int         mode;
    pal_slot_t *g;
    uint8_t     sol[PAL_LEN];
    int         accent;
    uint8_t     marks[PAL_ROWS][PAL_LEN];
    uint8_t     keystate[32];
    lv_obj_t   *tile[PAL_ROWS][PAL_LEN], *tlbl[PAL_ROWS][PAL_LEN];
    kb_key_t       keys[MAX_KEYS];
    int         nkeys, nrows;
    int         row_h;
    lv_obj_t   *kb_layer, *lupa, *lupa_lbl, *msg, *card, *info;
    int         pressed;
    lv_obj_t   *kb_box;
    int         group;          /* the GROUPS prototype: the group open, -1 none */
    uint32_t    kb_touch_ms;

    /* animation */
    int         reveal_row, reveal_col;
    uint32_t    reveal_next;
    int         shake_row;
    uint32_t    shake_t0;
    uint32_t    msg_until;
    uint32_t    card_at;
    uint32_t    last_gesture;
    uint32_t    rnd;
} S;

/* ------------------------------------------------------------ helpers */

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

static uint32_t rnd(void)
{
    S.rnd = S.rnd * 1664525u + 1013904223u;
    return S.rnd >> 8;
}

static const char *env(const char *name)
{
    const char *v = getenv(name);
    return (v && v[0]) ? v : NULL;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

/* a label centred in a band of the screen, wrapping inside w */
static lv_obj_t *line(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t col,
                      int y, int w)
{
    lv_obj_t *l = label(parent, text, font, col);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, (SCR_W - w) / 2, y);
    return l;
}

static void on_button(lv_event_t *e)
{
    if (S.closing) return;
    S.action = (int)(intptr_t)lv_event_get_user_data(e);
}

static lv_obj_t *button(lv_obj_t *parent, int id, int x, int y, int w, int h, uint32_t col)
{
    lv_obj_t *b = box(parent, x, y, w, h, col, 14);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x48484C), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, on_button, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    return b;
}

static lv_obj_t *button_text(lv_obj_t *parent, int id, int x, int y, int w, int h, uint32_t col,
                             const char *text)
{
    lv_obj_t *b = button(parent, id, x, y, w, h, col);
    lv_obj_t *l = label(b, text, &aos_montserrat_20, C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_max_width(l, w - 16, 0);
    lv_obj_center(l);
    return b;
}

/* ----------------------------------------------------------- the day */

static void read_today(void)
{
    struct tm t;
    aos_hal_time_now(&t);
    S.today = (t.tm_year >= 124) ? pal_days(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) : 0;
    const char *d = env("PALABRA_DAY");
    if (d) S.today = pal_days(2026, 12, 1) + atoi(d) - 1;
}

/* the day's number for the player: #1 is 2026-12-01 */
static int day_number(void) { return (int)(S.today - pal_days(2026, 12, 1)) + 1; }

/* ------------------------------------------------------ the language */

static int effective_lang(void)
{
    if (S.sv.lang_pref >= 1 && S.sv.lang_pref <= PAL_LANGS) return S.sv.lang_pref - 1;
    const char *c = aos_i18n_current();
    if (c && strncmp(c, "en", 2) == 0) return PAL_EN;
    if (c && strncmp(c, "de", 2) == 0) return PAL_DE;
    return PAL_ES;
}

static void load_lang(void)
{
    int l = effective_lang();
    if (S.dict.lang == l && S.have_pack) return;
    S.have_pack = pal_dict_load(&S.dict, S.pack_path, l);
    S.lang = l;
    if (!S.have_pack) aos_hal_log(TAG, "no words for %s in %s", LANG_CODE[l], S.pack_path);
    else aos_hal_log(TAG, "%s: %d solutions, %d accepted", LANG_CODE[l], S.dict.nsol, S.dict.nacc);
}

static void save(void)
{
    if (S.dev) return;
    if (!pal_save_write(&S.sv, S.save_path)) aos_hal_log(TAG, "could not write %s", S.save_path);
}

/* =============================================================== MENU */

static void build_menu(void)
{
    lv_obj_t *p = S.page;
    load_lang();
    line(p, _("Palabra"), &aos_montserrat_28, C_TEXT, 12, 300);

    char buf[96];
    const pal_stats_t *st = &S.sv.st[S.lang];
    int streak = pal_stats_streak(st, S.today);
    if (streak > 0) snprintf(buf, sizeof buf, _("%s · racha %d"), LANG_NAME[S.lang], streak);
    else snprintf(buf, sizeof buf, "%s", LANG_NAME[S.lang]);
    line(p, buf, &aos_montserrat_16, C_DIM, 48, 300);

    int y = 80, x = 34, w = 300, h = 52, step = 60;
    if (!S.have_pack) {
        line(p, _("Faltan las palabras: palabra.pak no está en la tarjeta."), &aos_montserrat_20,
             C_RED, 96, 300);
        line(p, _("Se instala con la app desde la Tienda del portal."), &aos_montserrat_16, C_DIM,
             170, 300);
        y += 3 * step;
    } else {
        /* the day's word */
        const pal_slot_t *d = &S.sv.slot[S.lang][PAL_DAILY];
        bool done = d->used && d->day == S.today && d->state != PAL_PLAYING;
        lv_obj_t *b = button(p, B_DAILY, x, y, w, h, done ? C_BTN : C_CORRECT);
        if (S.today) snprintf(buf, sizeof buf, _("Palabra del día #%d"), day_number());
        else snprintf(buf, sizeof buf, "%s", _("Palabra del día"));
        lv_obj_t *l = label(b, buf, &aos_montserrat_20, C_TEXT);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 16, 0);
        if (done) {
            lv_obj_t *r = label(b, d->state == PAL_WON ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE,
                                &aos_montserrat_20, d->state == PAL_WON ? C_CORRECT : C_DIM);
            lv_obj_align(r, LV_ALIGN_RIGHT_MID, -16, 0);
        }
        if (!S.today) {
            lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(b, lv_color_hex(C_BTN), 0);
            lv_obj_set_style_text_color(l, lv_color_hex(C_DIM), 0);
        }
        y += step;
        const pal_slot_t *f = &S.sv.slot[S.lang][PAL_FREE];
        bool going = f->used && f->state == PAL_PLAYING && (f->nrows || f->ncur);
        button_text(p, B_FREE, x, y, w, h, C_BTN, going ? _("Seguir la partida libre") : _("Partida libre"));
        y += step;
    }

    lv_obj_t *b = button(p, B_LANG, x, y, w, h, C_BTN);
    lv_obj_t *l = label(b, _("Idioma"), &aos_montserrat_20, C_TEXT);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 16, 0);
    l = label(b, S.sv.lang_pref ? LANG_NAME[S.sv.lang_pref - 1] : _("Del reloj"), &aos_montserrat_20,
              0x5AB0FF);
    lv_obj_align(l, LV_ALIGN_RIGHT_MID, -16, 0);
    y += step;

    b = button(p, B_KB, x, y, w, h, C_BTN);
    l = label(b, _("Teclado"), &aos_montserrat_20, C_TEXT);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 16, 0);
    l = label(b, S.sv.layout ? "ABC" : (S.lang == PAL_DE ? "QWERTZ" : "QWERTY"), &aos_montserrat_20,
              0x5AB0FF);
    lv_obj_align(l, LV_ALIGN_RIGHT_MID, -16, 0);
    y += step;

    if (S.have_pack) button_text(p, B_STATS, x, y, w, h, C_BTN, _("Estadísticas"));

    if (!S.today && S.have_pack) {
        line(p, _("Sin la hora no hay palabra del día."), &aos_montserrat_14, C_DIM, 400, 320);
    } else {
        line(p, _("Palabras: LibreOffice y OpenSubtitles"), &aos_montserrat_14, C_DIM, 400, 320);
    }
}

/* =============================================================== GAME */

static const kb_key_t *key_at(int x, int y)
{
    if (y < KB_Y - 34 || S.nkeys == 0) return NULL;     /* slid off upwards: none */
    int r = (y - KB_Y) / S.row_h;
    if (r < 0) r = 0;
    if (r >= S.nrows) r = S.nrows - 1;
    int ky = KB_Y + r * S.row_h;
    const kb_key_t *best = NULL;
    int bd = 1 << 30;
    for (int i = 0; i < S.nkeys; i++) {
        const kb_key_t *k = &S.keys[i];
        if (k->y != ky) continue;
        int cx = k->x + k->w / 2;
        int d = abs(x - cx) - k->w / 2;
        if (d < bd) {
            bd = d;
            best = k;
        }
    }
    return best;
}

static void paint_key(int i, bool pressed)
{
    kb_key_t *k = &S.keys[i];
    int st = (k->code < 32) ? S.keystate[k->code] : PAL_UNKNOWN;
    uint32_t bg = STATE_COL[st];
    uint32_t fg = (st == PAL_ABSENT) ? C_KEYTXT_OFF : C_TEXT;
    if (k->code == K_ENTER) bg = 0x2F6FD0;
    if (k->code >= K_GROUP || k->code == K_UP) st = PAL_UNKNOWN, bg = C_KEY, fg = C_TEXT;
    if (pressed) bg = (k->code < 32) ? 0x8E8E93 : 0x7AA8F0;
    lv_obj_set_style_bg_color(k->box, lv_color_hex(bg), 0);
    lv_obj_set_style_text_color(k->lbl, lv_color_hex(fg), 0);
}

static void paint_keys(void)
{
    for (int i = 0; i < S.nkeys; i++) paint_key(i, i == S.pressed);
}

static void paint_tile(int r, int c)
{
    lv_obj_t *t = S.tile[r][c];
    uint8_t code = (r < S.g->nrows) ? S.g->rows[r][c] : (r == S.g->nrows ? S.g->cur[c] : 0);
    if (r == S.g->nrows && c >= S.g->ncur) code = 0;
    bool shown = r < S.g->nrows && !(r == S.reveal_row && c >= S.reveal_col);
    lv_label_set_text(S.tlbl[r][c], pal_letter(code));
    if (shown) {
        static const uint32_t TC[4] = { C_BG, C_ABSENT, C_PRESENT, C_CORRECT };
        uint32_t col = TC[S.marks[r][c]];
        lv_obj_set_style_bg_color(t, lv_color_hex(col), 0);
        lv_obj_set_style_border_color(t, lv_color_hex(col), 0);
    } else {
        lv_obj_set_style_bg_color(t, lv_color_hex(C_BG), 0);
        lv_obj_set_style_border_color(t, lv_color_hex(code ? C_TYPED : C_EMPTY), 0);
    }
}

static void paint_row(int r)
{
    for (int c = 0; c < PAL_LEN; c++) paint_tile(r, c);
}

static void say(const char *text, uint32_t col, uint32_t ms)
{
    if (!S.msg) return;
    lv_label_set_text(S.msg, text);
    lv_obj_set_style_text_color(S.msg, lv_color_hex(col), 0);
    S.msg_until = ms ? now_ms() + ms : 0;
}

static void say_status(void)
{
    char buf[80];
    if (S.mode == PAL_DAILY) snprintf(buf, sizeof buf, _("Palabra del día #%d"), (int)(S.g->day - pal_days(2026, 12, 1)) + 1);
    else snprintf(buf, sizeof buf, "%s", _("Partida libre"));
    say(buf, C_DIM, 0);
}

/* the marks of every row played, and the keyboard's colours from them */
static void score_all(int upto)
{
    memset(S.keystate, 0, sizeof S.keystate);
    for (int r = 0; r < S.g->nrows; r++) {
        pal_score(S.sol, S.g->rows[r], S.marks[r]);
        if (r >= upto) continue;
        for (int c = 0; c < PAL_LEN; c++) {
            uint8_t code = S.g->rows[r][c] & 31;
            if (S.marks[r][c] > S.keystate[code]) S.keystate[code] = S.marks[r][c];
        }
    }
}

static void build_card(void);

/* the letters of a language in alphabetical order */
static int alphabet(int lang, uint8_t *out)
{
    int n = 0;
    for (int c = 1; c <= 26; c++) {
        out[n++] = (uint8_t)c;
        if (lang == PAL_ES && c == 14) out[n++] = 27;   /* Ñ after N */
    }
    if (lang == PAL_DE) out[n++] = 28, out[n++] = 29, out[n++] = 30;
    return n;
}

static void add_key(int code, int x, int y, int w, int h, const char *text)
{
    if (S.nkeys >= MAX_KEYS) return;
    kb_key_t *k = &S.keys[S.nkeys++];
    k->code = (uint8_t)code;
    k->x = (int16_t)x;
    k->y = (int16_t)y;
    k->w = (int16_t)w;
    k->h = (int16_t)h;
    k->box = box(S.kb_box, x + 2, y + 2, w - 4, h - 4, C_KEY, 6);
    k->lbl = label(k->box, text, &aos_montserrat_20, C_TEXT);
    lv_obj_center(k->lbl);
}

/* PROTOTYPE, PALABRA_KB=2 only: the letters in groups of three, a tap opens
 * the group as three big keys, a second tap types. Kept out of the menu;
 * README.md says why. */
static void build_groups(void)
{
    uint8_t abc[32];
    int n = alphabet(S.lang, abc);
    if (S.group < 0) {
        int ng = (n + 2) / 3;
        S.nrows = 3;
        S.row_h = KB_H / 3;
        int cell = 0;
        for (int gi = 0; gi < ng + 2; gi++, cell++) {
            int x = KB_X + (cell % 4) * (KB_W / 4), y = KB_Y + (cell / 4) * S.row_h;
            if (gi == ng) add_key(K_DEL, x, y, KB_W / 4, S.row_h, LV_SYMBOL_BACKSPACE);
            else if (gi == ng + 1) add_key(K_ENTER, x, y, KB_W / 4, S.row_h, LV_SYMBOL_OK);
            else {
                char t[16] = "";
                for (int j = gi * 3; j < gi * 3 + 3 && j < n; j++) strcat(t, pal_letter(abc[j]));
                add_key(K_GROUP + gi, x, y, KB_W / 4, S.row_h, t);
            }
        }
    } else {
        int first = S.group * 3, cnt = n - first < 3 ? n - first : 3;
        S.nrows = 1;
        S.row_h = KB_H;
        int w = KB_W / (cnt + 1);
        for (int j = 0; j < cnt; j++) add_key(abc[first + j], KB_X + j * w, KB_Y, w, KB_H, pal_letter(abc[first + j]));
        add_key(K_UP, KB_X + cnt * w, KB_Y, w, KB_H, LV_SYMBOL_LEFT);
        for (int j = 0; j < cnt; j++) lv_obj_set_style_text_font(S.keys[j].lbl, &aos_montserrat_48, 0);
    }
}

static void build_keys(void)
{
    lv_obj_clean(S.kb_box);
    S.nkeys = 0;
    if (S.sv.layout == 2) {
        build_groups();
        return;
    }
    const char *const *rows = S.sv.layout ? ABCKB[S.lang] : QWERTY[S.lang];
    S.nrows = rows[3] ? 4 : 3;
    S.row_h = KB_H / S.nrows;
    S.nkeys = 0;
    /* the widest row sets the unit; enter and delete share what a row leaves */
    int cols = 0;
    for (int r = 0; r < S.nrows; r++) {
        uint8_t codes[16];
        int n = pal_parse(rows[r], codes, 16);
        if (n > cols && !strchr(rows[r], '1')) cols = n;
    }
    int unit = KB_W / cols;
    int x0 = KB_X + (KB_W - unit * cols) / 2;
    for (int r = 0; r < S.nrows; r++) {
        uint8_t codes[16];
        int n = pal_parse(rows[r], codes, 16);
        int nspec = (strchr(rows[r], '1') ? 1 : 0) + (strchr(rows[r], '2') ? 1 : 0);
        int specw = nspec ? (cols * unit - n * unit) / nspec : 0;
        int roww = n * unit + nspec * specw;
        int x = x0 + (cols * unit - roww) / 2;
        int y = KB_Y + r * S.row_h;
        int li = 0;
        for (const char *s = rows[r]; *s && S.nkeys < MAX_KEYS;) {
            kb_key_t *k = &S.keys[S.nkeys];
            int w;
            if (*s == '1' || *s == '2') {
                k->code = (*s == '1') ? K_ENTER : K_DEL;
                w = specw;
                s++;
            } else {
                k->code = codes[li++];
                w = unit;
                s += ((unsigned char)*s >= 0xC0) ? 2 : 1;
            }
            k->x = (int16_t)x;
            k->y = (int16_t)y;
            k->w = (int16_t)w;
            k->h = (int16_t)S.row_h;
            k->box = box(S.kb_box, x + 2, y + 2, w - 4, S.row_h - 4, C_KEY, 6);
            const char *t = k->code == K_ENTER ? LV_SYMBOL_OK
                          : k->code == K_DEL   ? LV_SYMBOL_BACKSPACE
                                               : pal_letter(k->code);
            k->lbl = label(k->box, t, &aos_montserrat_20, C_TEXT);
            lv_obj_center(k->lbl);
            x += w;
            S.nkeys++;
        }
    }
}

static void build_keyboard(lv_obj_t *p)
{
    S.kb_box = lv_obj_create(p);
    lv_obj_remove_style_all(S.kb_box);
    lv_obj_set_size(S.kb_box, SCR_W, SCR_H);
    lv_obj_remove_flag(S.kb_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.kb_box, LV_OBJ_FLAG_SCROLLABLE);
    S.group = -1;
    build_keys();
}

static void type_key(int code);

static void on_kb(lv_event_t *e)
{
    if (S.closing || S.screen != SCR_GAME) return;
    lv_event_code_t ev = lv_event_get_code(e);
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    S.kb_touch_ms = now_ms();
    if (ev == LV_EVENT_PRESSED || ev == LV_EVENT_PRESSING) {
        const kb_key_t *k = key_at(pt.x, pt.y);
        int i = k ? (int)(k - S.keys) : -1;
        if (i == S.pressed) return;
        if (S.pressed >= 0) paint_key(S.pressed, false);
        S.pressed = i;
        if (i < 0) {
            lv_obj_add_flag(S.lupa, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        paint_key(i, true);
        if (k->code < 32) {
            int st = S.keystate[k->code];
            lv_label_set_text(S.lupa_lbl, pal_letter(k->code));
            lv_obj_set_style_bg_color(S.lupa, lv_color_hex(st == PAL_UNKNOWN ? 0x8E8E93 : STATE_COL[st]), 0);
            int lw = 58, lh = 70;
            int lx = k->x + k->w / 2 - lw / 2;
            if (lx < 2) lx = 2;
            if (lx > SCR_W - lw - 2) lx = SCR_W - lw - 2;
            lv_obj_set_pos(S.lupa, lx, k->y - lh + 6);
            lv_obj_remove_flag(S.lupa, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(S.lupa, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (ev == LV_EVENT_RELEASED || ev == LV_EVENT_PRESS_LOST) {
        int i = S.pressed;
        if (i >= 0) paint_key(i, false);
        S.pressed = -1;
        lv_obj_add_flag(S.lupa, LV_OBJ_FLAG_HIDDEN);
        /* the key typed is the one lit, the one the finger saw: the last
         * point may land on the neighbour without a PRESSING before it.
         * Released off the keyboard, upwards: nothing. */
        if (ev == LV_EVENT_RELEASED && i >= 0 && key_at(pt.x, pt.y)) type_key(S.keys[i].code);
    }
}

static void finish(void)
{
    bool won = S.g->state == PAL_WON;
    pal_stats_t *st = &S.sv.st[S.lang];
    if (S.mode == PAL_DAILY) {
        pal_stats_daily(st, S.g->day, won, S.g->nrows);
    } else {
        st->free_played++;
        if (won) st->free_won++;
    }
    save();
    S.card_at = now_ms() + 500;
}

static void submit(void)
{
    pal_slot_t *g = S.g;
    if (g->ncur < PAL_LEN) {
        say(_("Faltan letras"), C_TEXT, 1400);
        S.shake_row = g->nrows;
        S.shake_t0 = now_ms();
        return;
    }
    if (!pal_dict_has(&S.dict, g->cur)) {
        say(_("No está en la lista"), C_TEXT, 1600);
        S.shake_row = g->nrows;
        S.shake_t0 = now_ms();
        return;
    }
    int r = g->nrows;
    memcpy(g->rows[r], g->cur, PAL_LEN);
    g->nrows++;
    g->ncur = 0;
    memset(g->cur, 0, PAL_LEN);
    if (memcmp(g->rows[r], S.sol, PAL_LEN) == 0) g->state = PAL_WON;
    else if (g->nrows >= PAL_ROWS) g->state = PAL_LOST;
    pal_score(S.sol, g->rows[r], S.marks[r]);
    S.reveal_row = r;
    S.reveal_col = 0;
    S.reveal_next = now_ms() + 120;
    if (g->state != PAL_PLAYING) finish();
    else save();
}

static void type_key(int code)
{
    pal_slot_t *g = S.g;
    if (!g || g->state != PAL_PLAYING || S.reveal_row >= 0) return;
    if (code == K_ENTER) {
        submit();
        return;
    }
    if (code >= K_GROUP || code == K_UP) {
        S.group = code == K_UP ? -1 : code - K_GROUP;
        S.pressed = -1;
        build_keys();
        paint_keys();
        return;
    }
    if (S.group >= 0) {
        S.group = -1;
        build_keys();
    }
    if (code == K_DEL) {
        if (g->ncur > 0) g->cur[--g->ncur] = 0;
    } else if (g->ncur < PAL_LEN) {
        g->cur[g->ncur++] = (uint8_t)code;
    }
    if (g->nrows < PAL_ROWS) paint_row(g->nrows);
}

/* a new game in the slot of the current mode */
static void new_game(int mode)
{
    pal_slot_t *g = &S.sv.slot[S.lang][mode];
    memset(g, 0, sizeof *g);
    g->used = 1;
    if (mode == PAL_DAILY) {
        g->day = S.today;
        g->sol = (uint16_t)((day_number() - 1 + S.dict.nsol * 64) % S.dict.nsol);
    } else {
        int daily = (day_number() - 1 + S.dict.nsol * 64) % S.dict.nsol;
        int i;
        do i = (int)(rnd() % (uint32_t)S.dict.nsol);
        while (i == daily && S.dict.nsol > 1);
        const char *e = env("PALABRA_IDX");
        if (e) i = atoi(e) % S.dict.nsol;
        g->sol = (uint16_t)i;
    }
}

static void build_game(void)
{
    lv_obj_t *p = S.page;
    load_lang();
    if (!S.have_pack) {
        S.want_screen = SCR_MENU;
        return;
    }
    pal_slot_t *g = &S.sv.slot[S.lang][S.mode];
    if (!g->used || (S.mode == PAL_DAILY && g->day != S.today) ||
        (S.mode == PAL_FREE && g->state != PAL_PLAYING) || g->sol >= S.dict.nsol) {
        new_game(S.mode);
    }
    S.g = g;
    pal_dict_solution(&S.dict, g->sol, S.sol, &S.accent);
    S.reveal_row = -1;
    S.pressed = -1;
    S.card = NULL;
    score_all(PAL_ROWS);

    for (int r = 0; r < PAL_ROWS; r++) {
        for (int c = 0; c < PAL_LEN; c++) {
            lv_obj_t *t = box(p, GRID_X + c * (TILE + TGAP), GRID_Y + r * (TILE + TGAP), TILE, TILE,
                              C_BG, 3);
            lv_obj_set_style_border_width(t, 2, 0);
            S.tile[r][c] = t;
            S.tlbl[r][c] = label(t, "", &aos_montserrat_20, C_TEXT);
            lv_obj_center(S.tlbl[r][c]);
        }
    }
    for (int r = 0; r < PAL_ROWS; r++) paint_row(r);

    /* the menu, left of the grid, inside the touch */
    lv_obj_t *m = button(p, B_MENU, 18, 60, 64, 64, C_BTN);
    lv_obj_t *ml = label(m, LV_SYMBOL_LIST, &aos_montserrat_20, C_TEXT);
    lv_obj_center(ml);
    /* right of the grid: the language and the game, only read */
    lv_obj_t *lc = label(p, LANG_CODE[S.lang], &aos_montserrat_20, C_TEXT);
    lv_obj_set_pos(lc, 286, 70);
    char buf[24];
    if (S.mode == PAL_DAILY) snprintf(buf, sizeof buf, "#%d", (int)(g->day - pal_days(2026, 12, 1)) + 1);
    else snprintf(buf, sizeof buf, "%s", _("libre"));
    S.info = label(p, buf, &aos_montserrat_16, C_DIM);
    lv_obj_set_pos(S.info, 286, 98);

    build_keyboard(p);

    /* the layer that takes every touch of the keyboard */
    S.kb_layer = lv_obj_create(p);
    lv_obj_remove_style_all(S.kb_layer);
    lv_obj_set_pos(S.kb_layer, 0, KB_Y - 4);
    lv_obj_set_size(S.kb_layer, SCR_W, KB_H + 8);
    lv_obj_add_flag(S.kb_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(S.kb_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(S.kb_layer, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(S.kb_layer, on_kb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(S.kb_layer, on_kb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(S.kb_layer, on_kb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(S.kb_layer, on_kb, LV_EVENT_PRESS_LOST, NULL);

    S.lupa = box(p, 0, 0, 58, 70, 0x8E8E93, 12);
    lv_obj_set_style_shadow_width(S.lupa, 16, 0);
    lv_obj_set_style_shadow_color(S.lupa, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(S.lupa, LV_OPA_80, 0);
    S.lupa_lbl = label(S.lupa, "", &aos_montserrat_36, C_TEXT);
    lv_obj_align(S.lupa_lbl, LV_ALIGN_CENTER, 0, -4);
    lv_obj_add_flag(S.lupa, LV_OBJ_FLAG_HIDDEN);

    S.msg = line(p, "", &aos_montserrat_16, C_DIM, MSG_Y, 300);
    lv_label_set_long_mode(S.msg, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(S.msg, 22);
    say_status();
    paint_keys();
    if (g->state != PAL_PLAYING) build_card();
}

static const char *win_text(int rows)
{
    switch (rows) {
    case 1: return _("¡Increíble!");
    case 2: return _("¡Magnífico!");
    case 3: return _("¡Muy bien!");
    case 4: return _("¡Bien!");
    case 5: return _("¡Justo!");
    default: return _("¡Por poco!");
    }
}

static void build_card(void)
{
    lv_obj_t *p = S.page;
    if (S.card) return;
    lv_obj_t *c = box(p, 0, KB_Y - 4, SCR_W, KB_H + 8, C_BG, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);      /* eats the keyboard's touches */
    S.card = c;
    if (S.kb_layer) lv_obj_add_flag(S.kb_layer, LV_OBJ_FLAG_HIDDEN);
    bool won = S.g->state == PAL_WON;
    lv_obj_t *t = line(c, won ? win_text(S.g->nrows) : _("Otra vez será"), &aos_montserrat_28,
                       won ? C_CORRECT : C_TEXT, 8, 340);
    (void)t;
    char word[24];
    pal_word_text(S.sol, S.accent, word, sizeof word);
    char buf[96];
    if (won) snprintf(buf, sizeof buf, _("%s en %d de 6"), word, S.g->nrows);
    else snprintf(buf, sizeof buf, _("Era %s"), word);
    line(c, buf, &aos_montserrat_20, C_TEXT, 48, 340);
    const pal_stats_t *st = &S.sv.st[S.lang];
    if (S.mode == PAL_DAILY) {
        snprintf(buf, sizeof buf, _("Racha %d · mejor %d"), pal_stats_streak(st, S.today), st->best);
    } else {
        snprintf(buf, sizeof buf, _("Libres ganadas: %d de %d"), st->free_won, st->free_played);
    }
    line(c, buf, &aos_montserrat_16, C_DIM, 80, 340);
    button_text(c, B_STATS, 18, 116, 160, 56, C_BTN, _("Estadísticas"));
    button_text(c, B_AGAIN, 190, 116, 160, 56, C_CORRECT, _("Otra libre"));
    if (S.mode == PAL_DAILY) say(_("Mañana hay otra"), C_DIM, 0);
    else say(_("Partida libre"), C_DIM, 0);
}

/* ============================================================== STATS */

static void build_stats(void)
{
    lv_obj_t *p = S.page;
    load_lang();
    const pal_stats_t *st = &S.sv.st[S.lang];
    char buf[64];
    snprintf(buf, sizeof buf, "%s · %s", _("Estadísticas"), LANG_CODE[S.lang]);
    line(p, buf, &aos_montserrat_20, C_TEXT, 18, 300);

    int vals[4] = { st->played, st->played ? (st->won * 100 + st->played / 2) / st->played : 0,
                    pal_stats_streak(st, S.today), st->best };
    const char *names[4] = { _("Jugadas"), _("% ganadas"), _("Racha"), _("Mejor") };
    for (int i = 0; i < 4; i++) {
        int x = 24 + i * 80;
        snprintf(buf, sizeof buf, "%d", vals[i]);
        lv_obj_t *n = label(p, buf, &aos_montserrat_28, C_TEXT);
        lv_obj_set_width(n, 80);
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(n, x, 52);
        lv_obj_t *l = label(p, names[i], &aos_montserrat_14, C_DIM);
        lv_obj_set_width(l, 80);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(l, x, 86);
    }

    int maxd = 1;
    for (int i = 0; i < PAL_ROWS; i++) if (st->dist[i] > maxd) maxd = st->dist[i];
    for (int i = 0; i < PAL_ROWS; i++) {
        int y = 118 + i * 30;
        snprintf(buf, sizeof buf, "%d", i + 1);
        lv_obj_t *k = label(p, buf, &aos_montserrat_16, C_TEXT);
        lv_obj_set_pos(k, 44, y + 3);
        int w = 28 + (240 - 28) * st->dist[i] / maxd;
        bool last = st->last_rows == i + 1 && st->last_win == st->last_day && st->last_day == S.today;
        lv_obj_t *b = box(p, 64, y, w, 24, last ? C_CORRECT : 0x3A3A3C, 3);
        snprintf(buf, sizeof buf, "%d", st->dist[i]);
        lv_obj_t *v = label(b, buf, &aos_montserrat_16, C_TEXT);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, -6, 0);
    }
    snprintf(buf, sizeof buf, _("Libres ganadas: %d de %d"), st->free_won, st->free_played);
    line(p, buf, &aos_montserrat_16, C_DIM, 300, 300);
    button_text(p, B_BACK, 84, 330, 200, 52, C_BTN, _("Volver"));
    line(p, _("Solo cuenta la palabra del día"), &aos_montserrat_14, C_DIM, 398, 280);
}

/* ============================================================ screens */

static void show_screen(int scr)
{
    if (S.page) lv_obj_delete(S.page);
    S.page = lv_obj_create(S.root);
    lv_obj_remove_style_all(S.page);
    lv_obj_set_size(S.page, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(S.page, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(S.page, LV_OPA_COVER, 0);
    lv_obj_remove_flag(S.page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(S.page, LV_OBJ_FLAG_CLICKABLE);
    S.kb_layer = S.lupa = S.msg = S.card = S.info = S.kb_box = NULL;
    S.nkeys = 0;
    S.g = NULL;
    S.screen = scr;
    read_today();
    if (scr == SCR_MENU) build_menu();
    else if (scr == SCR_GAME) build_game();
    else build_stats();
}

static void do_action(int a)
{
    switch (a) {
    case B_DAILY:
        if (!S.today) break;
        S.mode = PAL_DAILY;
        S.want_screen = SCR_GAME;
        break;
    case B_FREE:
        S.mode = PAL_FREE;
        S.want_screen = SCR_GAME;
        break;
    case B_AGAIN:
        S.mode = PAL_FREE;
        S.sv.slot[S.lang][PAL_FREE].used = 0;
        S.want_screen = SCR_GAME;
        break;
    case B_LANG:
        S.sv.lang_pref = (uint8_t)((S.sv.lang_pref + 1) % (PAL_LANGS + 1));
        save();
        S.want_screen = SCR_MENU;
        break;
    case B_KB:
        S.sv.layout ^= 1;
        save();
        S.want_screen = SCR_MENU;
        break;
    case B_STATS:
        S.want_screen = SCR_STATS;
        break;
    case B_MENU:
    case B_BACK:
        S.want_screen = SCR_MENU;
        break;
    default:
        break;
    }
}

static void animate(uint32_t t)
{
    if (S.screen != SCR_GAME || !S.g) return;
    if (S.reveal_row >= 0 && (int32_t)(t - S.reveal_next) >= 0) {
        S.reveal_col++;
        paint_tile(S.reveal_row, S.reveal_col - 1);
        S.reveal_next = t + 160;
        if (S.reveal_col >= PAL_LEN) {
            S.reveal_row = -1;
            score_all(PAL_ROWS);
            paint_keys();
            if (S.g->nrows < PAL_ROWS) paint_row(S.g->nrows);
        }
    }
    if (S.shake_t0) {
        uint32_t dt = t - S.shake_t0;
        int dx = 0;
        if (dt < 360) {
            static const int8_t OFF[] = { 6, -6, 5, -5, 3, -3, 0 };
            dx = OFF[(dt / 52) % 7];
        } else {
            S.shake_t0 = 0;
        }
        if (S.shake_row >= 0 && S.shake_row < PAL_ROWS) {
            for (int c = 0; c < PAL_LEN; c++) lv_obj_set_x(S.tile[S.shake_row][c], GRID_X + c * (TILE + TGAP) + dx);
        }
    }
    if (S.msg_until && (int32_t)(t - S.msg_until) >= 0) {
        S.msg_until = 0;
        say_status();
    }
    if (S.card_at && S.reveal_row < 0 && (int32_t)(t - S.card_at) >= 0) {
        S.card_at = 0;
        build_card();
    }
}

static void on_timer(lv_timer_t *tm)
{
    (void)tm;
    if (S.closing) return;
    uint32_t t = now_ms();
    int g = aos_ui_take_gesture();
    if (g == AOS_TOUCH_GESTURE_RIGHT && t - S.last_gesture > 400) {
        S.last_gesture = t;
        /* a slide on the keyboard is choosing a letter, not leaving */
        if (!(S.screen == SCR_GAME && t - S.kb_touch_ms < 600)) S.want_back = true;
    }
    if (S.want_back) {
        S.want_back = false;
        if (S.screen != SCR_MENU) {
            S.want_screen = SCR_MENU;
        } else {
            S.closing = true;
            aos_ui_back();
            return;                 /* destroyed: touch nothing more */
        }
    }
    if (S.action) {
        int a = S.action;
        S.action = B_NONE;
        do_action(a);
    }
    if (S.want_screen != SCR_NONE) {
        int s = S.want_screen;
        S.want_screen = SCR_NONE;
        show_screen(s);
    }
    animate(t);
}

static void on_gesture(lv_event_t *e)
{
    (void)e;
    if (S.closing) return;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    uint32_t t = now_ms();
    if (d == LV_DIR_RIGHT && t - S.last_gesture > 400) {
        S.last_gesture = t;
        S.want_back = true;
    }
}

/* ===================================================== development */

/* PALABRA_GUESS="ARBOL,PERRO" plays those rows; PALABRA_TYPE="CA" leaves
 * them typed. Only after the game is built, from create(). */
static void dev_play(void)
{
    const char *gs = env("PALABRA_GUESS");
    const char *ty = env("PALABRA_TYPE");
    if (!S.g) return;
    if (gs) {
        char buf[128];
        snprintf(buf, sizeof buf, "%s", gs);
        for (char *w = buf, *next; w && S.g->state == PAL_PLAYING; w = next) {
            next = strchr(w, ',');
            if (next) *next++ = 0;
            uint8_t c[PAL_LEN];
            if (strcmp(w, "*") == 0) memcpy(c, S.sol, PAL_LEN);
            else if (pal_parse(w, c, PAL_LEN) != PAL_LEN) continue;
            memcpy(S.g->cur, c, PAL_LEN);
            S.g->ncur = PAL_LEN;
            submit();
            S.reveal_row = -1;
        }
        score_all(PAL_ROWS);
        for (int r = 0; r < PAL_ROWS; r++) paint_row(r);
        paint_keys();
    }
    if (ty && S.g->state == PAL_PLAYING) {
        uint8_t c[PAL_LEN];
        int n = pal_parse(ty, c, PAL_LEN);
        memcpy(S.g->cur, c, (size_t)n);
        S.g->ncur = (uint8_t)n;
        paint_row(S.g->nrows);
    }
    if (S.g->state != PAL_PLAYING && S.card_at) {
        S.card_at = 0;
        build_card();
    }
}

/* =========================================================== the app */

static void *create(aos_app_t *self, lv_obj_t *root)
{
    memset(&S, 0, sizeof S);
    S.self = self;
    S.root = root;
    S.dict.lang = -1;
    S.screen = S.want_screen = SCR_NONE;
    S.rnd = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 12345u;
    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, on_gesture, LV_EVENT_GESTURE, NULL);

    snprintf(S.pack_path, sizeof S.pack_path, "%.100s/palabra.pak", aos_hal_path_apps());
    snprintf(S.save_path, sizeof S.save_path, "%.100s/palabra.dat", aos_hal_path_data());
    pal_save_read(&S.sv, S.save_path);

    /* development switches: they keep the records from being written */
    const char *l = env("PALABRA_LANG");
    const char *kb = env("PALABRA_KB");
    const char *scr = env("PALABRA_SCREEN");
    const char *md = env("PALABRA_MODE");
    S.dev = l || kb || scr || md || env("PALABRA_GUESS") || env("PALABRA_DAY") || env("PALABRA_FRESH") ||
            env("PALABRA_STATS");
    if (env("PALABRA_FRESH")) pal_save_init(&S.sv);
    if (l) S.sv.lang_pref = (uint8_t)(1 + (strcmp(l, "en") == 0 ? PAL_EN : strcmp(l, "de") == 0 ? PAL_DE : PAL_ES));
    if (kb) S.sv.layout = (uint8_t)(atoi(kb) % 3);
    if (env("PALABRA_STATS")) {
        pal_stats_t *st = &S.sv.st[effective_lang()];
        static const uint16_t D[PAL_ROWS] = { 1, 4, 11, 9, 5, 2 };
        memcpy(st->dist, D, sizeof D);
        st->played = 35, st->won = 32, st->streak = 6, st->best = 14;
        st->free_played = 12, st->free_won = 10;
        read_today();
        st->last_day = st->last_win = S.today, st->last_rows = 3;
    }

    int first = SCR_MENU;
    if (scr && strcmp(scr, "game") == 0) first = SCR_GAME;
    if (scr && strcmp(scr, "stats") == 0) first = SCR_STATS;
    S.mode = (md && strcmp(md, "free") == 0) ? PAL_FREE : PAL_DAILY;
    if (first == SCR_GAME && S.mode == PAL_FREE) S.sv.slot[effective_lang()][PAL_FREE].used = 0;
    if (first == SCR_GAME && S.mode == PAL_DAILY) S.sv.slot[effective_lang()][PAL_DAILY].used = 0;
    show_screen(first);
    if (first == SCR_GAME) dev_play();

    S.timer = lv_timer_create(on_timer, 30, NULL);
    return &S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    S.closing = true;
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    save();
    lv_obj_clean(S.root);
    S.page = NULL;
    pal_dict_free(&S.dict);
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    save();
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S.closing || S.screen == SCR_MENU) return false;
    S.want_screen = SCR_MENU;
    return true;
}

static bool palabra_init(aos_app_t *app)
{
    app->desc.id       = "demo.palabra";
    app->desc.name     = "Palabra";
    app->desc.icon     = "P";
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, PALABRA_ICON, sizeof PALABRA_ICON);
    app->desc.color_a  = 0x2A2A2E;
    app->desc.color_b  = 0x101012;
    app->desc.order    = 176;
    /* A key is chosen by sliding the finger: the back swipe would take the
     * slide (and cut it at 50 px). The app keeps it, and leaves on a swipe
     * that did not start on the keyboard, or with the button. */
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(palabra_init);
