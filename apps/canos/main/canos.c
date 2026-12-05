/*
 * CAÑOS
 *
 * Join the plant's tank to its drain before the liquid runs. A port of
 * P4OS's Caños: the rules, the levels, the six plants and their liquids,
 * the scoring and the drawing of the pipes come from there as they were
 * (cn_game, cn_world, cn_draw, cn_snd); the screens and the controls were
 * made again here for 368 x 448 and one finger.
 *
 * Two ways to play, each in three difficulties:
 *
 *   Girar      every cell has a pipe turned any way; a tap turns it a
 *              quarter. Close the run from the tank to the drain.
 *   Completar  part of the run is bolted down; the tray under the board
 *              offers the missing pieces, as they come. Pick one, tap an
 *              empty cell to lay it, tap a laid one to take it back.
 *
 *   Fácil      no clock: the valve opens when you say (the button, or the
 *              tank's wheel).
 *   Normal     a countdown, and then the valve opens by itself.
 *   Difícil    less time and a faster liquid.
 *
 * The screen, top to bottom: a header (pause, the level, restart), the
 * board (an lv_canvas over cn_draw's RGB565 picture in PSRAM, 60, 51 or
 * 44 px a cell), a bar (the valve and, in Completar, the tray) that ends on
 * the touch's last landing row, and a footer that is only read.
 *
 * Progress, the last choices and the sound live in one file of the data
 * folder (canos.dat): no preferences in the NVS.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "cn_draw.h"
#include "cn_game.h"
#include "cn_snd.h"
#include "cn_world.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Measurements
 * -------------------------------------------------------------------------- */

#define SCR_W       AOS_SCREEN_W            /* 368 */
#define SCR_H       AOS_SCREEN_H            /* 448 */
#define HDR_H       48
#define BTN         40
#define BRD_X       4
#define BRD_Y       50
#define BRD_W       360
#define BRD_H       310
#define CELL_MAX    60
#define BAR_Y       364                     /* to 410, the last landing row */
#define BAR_H       46
#define FOOT_Y      412
#define TRAY_S      30                      /* a tray icon */
#define FRAME_MS    33
#define BUDGET_US   18000.0f                /* the board's drawing a frame */

#define STAR_S      14
#define STRIP_W     (3 * STAR_S + 4)
#define STAR_B      44

#define C_GOLD      0xFFD60A
#define C_PANEL     0x1C1C1E
#define C_BTN       0x2C2C2E
#define C_SEL       0x0A84FF

enum { PG_HOME = 0, PG_LEVELS, PG_PLAY };
enum { OV_NONE = 0, OV_PAUSE, OV_WIN, OV_LOSE };

/* --------------------------------------------------------------------------
 * Progress, in a file of the data folder
 * -------------------------------------------------------------------------- */

#define PROG_MAGIC   0x534F4E43u     /* "CNOS" */
#define PROG_VERSION 1

typedef struct {
    uint32_t magic;
    uint8_t  version, mode, diff, world, sound, spare[3];
    uint8_t  stars[CN_MODES][CN_DIFFS][CN_WORLDS][CN_LEVELS];
    uint32_t best[CN_MODES][CN_DIFFS][CN_WORLDS][CN_LEVELS];
} prog_t;

static prog_t s_prog;
static bool   s_unlock_all;
static bool   s_no_save;        /* a development switch is on */

static void prog_path(char *out, size_t n)
{
    snprintf(out, n, "%s/canos.dat", aos_hal_path_data());
}

static void prog_load(void)
{
    char path[160];
    prog_path(path, sizeof path);
    memset(&s_prog, 0, sizeof s_prog);
    FILE *f = fopen(path, "rb");
    if (f) {
        prog_t p;
        if (fread(&p, 1, sizeof p, f) == sizeof p && p.magic == PROG_MAGIC &&
            p.version == PROG_VERSION) {
            s_prog = p;
        }
        fclose(f);
    }
    s_prog.magic = PROG_MAGIC;
    s_prog.version = PROG_VERSION;
    if (s_prog.mode >= CN_MODES) s_prog.mode = 0;
    if (s_prog.diff >= CN_DIFFS) s_prog.diff = 0;
    if (s_prog.world >= CN_WORLDS) s_prog.world = 0;
    if (!f) s_prog.sound = 1;
}

static void prog_save(void)
{
    if (s_no_save) return;
    char path[160];
    prog_path(path, sizeof path);
    FILE *f = fopen(path, "wb");
    if (!f) {
        aos_hal_log("canos", "cannot save %s", path);
        return;
    }
    fwrite(&s_prog, 1, sizeof s_prog, f);
    fclose(f);
}

/* done in any difficulty of this mode */
static bool level_done(int mode, int world, int level)
{
    for (int d = 0; d < CN_DIFFS; d++) {
        if (s_prog.stars[mode][d][world][level]) return true;
    }
    return false;
}

static int world_done(int mode, int world)
{
    int n = 0;
    for (int l = 0; l < CN_LEVELS; l++) n += level_done(mode, world, l);
    return n;
}

static bool world_open(int mode, int world)
{
    return s_unlock_all || world == 0 || world_done(mode, world - 1) >= 5;
}

static bool level_open(int mode, int world, int level)
{
    return s_unlock_all || level == 0 || level_done(mode, world, level - 1);
}

static int world_stars(int mode, int diff, int world)
{
    int n = 0;
    for (int l = 0; l < CN_LEVELS; l++) n += s_prog.stars[mode][diff][world][l];
    return n;
}

/* --------------------------------------------------------------------------
 * The app
 * -------------------------------------------------------------------------- */

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    int         page;
    lv_timer_t *timer;
    uint32_t    last_ms;

    /* pictures */
    uint8_t        *strip_data[4];
    lv_image_dsc_t  strip[4];           /* 0..3 small stars in a row */
    uint8_t        *star_data[2];
    lv_image_dsc_t  star[2];            /* a big one, dim and lit */
    uint8_t        *mini_data;
    lv_image_dsc_t  mini;               /* one small lit star */

    /* the menu */
    lv_obj_t  *pg_home;
    lv_obj_t  *mode_btn[CN_MODES], *diff_btn[CN_DIFFS];
    lv_obj_t  *world_btn[CN_WORLDS], *world_img[CN_WORLDS], *world_name[CN_WORLDS];
    lv_obj_t  *world_star[CN_WORLDS], *world_info[CN_WORLDS];
    lv_obj_t  *home_help, *snd_lbl;
    bool       help_diff;           /* the help says the difficulty's, not the mode's */
    uint16_t  *prev_buf[CN_WORLDS];
    lv_image_dsc_t prev_dsc[CN_WORLDS];
    int        prev_done;

    /* a world's levels */
    lv_obj_t  *pg_levels, *lv_title, *lv_sub, *lv_total;
    lv_obj_t  *level_btn[CN_LEVELS], *level_num[CN_LEVELS], *level_strip[CN_LEVELS];
    lv_obj_t  *level_best[CN_LEVELS];
    int        sel_world;

    /* the game */
    lv_obj_t  *pg_play, *canvas, *loading;
    lv_obj_t  *hud_title, *hud_sub, *cbar, *foot_info, *foot_score;
    lv_obj_t  *rot_bar, *moves_lbl, *btn_valve, *btn_valve_lbl;
    lv_obj_t  *fill_bar, *btn_valve2, *btn_valve2_lbl;
    lv_obj_t  *tray_btn[CN_TYPES], *tray_img[CN_TYPES], *tray_cnt[CN_TYPES];
    uint8_t   *tray_buf[CN_TYPES];
    lv_image_dsc_t tray_dsc[CN_TYPES];
    int        tray_world;
    int        sel_type;

    /* panels */
    lv_obj_t  *ov, *ov_card, *ov_title, *ov_text, *ov_star[3], *ov_btn[3], *ov_btn_lbl[3];
    int        ov_kind;
    int        ov_act[3];

    /* the board on screen */
    cn_draw_t  draw;
    bool       draw_ok;
    int        setup_wait;          /* frames until the board is made */
    int        C;
    float      turn[CN_MAX_ROWS][CN_MAX_COLS];     /* degrees left to turn */
    float      drop[CN_MAX_ROWS][CN_MAX_COLS];     /* > 1 while a piece drops in */
    bool       dirty[CN_MAX_ROWS][CN_MAX_COLS];    /* base to draw again */
    bool       spill_on;
    bool       hidden;
    float      t, phase_px;
    int        last_score, last_secs, last_phase, last_filled, last_moves;

    /* measuring, and how the full cells take turns */
    uint32_t   log_ms, frames, draw_us, cells;
    float      cell_us;
    uint32_t   rr;
    int        stride;
} cn_app_t;

static cn_game_t s_game;

/* --------------------------------------------------------------------------
 * Small things
 * -------------------------------------------------------------------------- */

/* The HAL counts milliseconds; the drawing's cost is averaged over many
 * frames, so that is enough. */
static uint32_t now_us(void)
{
    return (uint32_t)aos_hal_uptime_ms() * 1000u;
}

static bool env_on(const char *name)
{
    const char *v = getenv(name);
    return v && v[0];
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, int32_t w, int32_t h, uint32_t bg, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, h / 2 < 16 ? h / 2 : 16, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static lv_obj_t *round_btn(lv_obj_t *parent, const char *sym, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = button(parent, BTN, BTN, C_BTN, cb, ud);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_t *l = label(b, aos_font_body, AOS_C_TEXT);
    lv_label_set_text(l, sym);
    lv_obj_center(l);
    return b;
}

static void set_hidden(lv_obj_t *o, bool hidden)
{
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void make_dsc(lv_image_dsc_t *d, const void *data, int w, int h, bool alpha)
{
    memset(d, 0, sizeof(*d));
    d->header.magic  = LV_IMAGE_HEADER_MAGIC;
    d->header.cf     = alpha ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565;
    d->header.w      = (uint32_t)w;
    d->header.h      = (uint32_t)h;
    d->header.stride = (uint32_t)(w * 2);
    d->data_size     = (uint32_t)(w * h * (alpha ? 3 : 2));
    d->data          = data;
}

static const char *mode_name(int m)
{
    return m == CN_MODE_FILL ? _("Completar") : _("Girar");
}

static const char *diff_name(int d)
{
    return d == CN_HARD ? _("Difícil") : d == CN_NORMAL ? _("Normal") : _("Fácil");
}

static const char *const MODE_HELP[CN_MODES] = {
    N_("Tocá los caños para girarlos hasta unir el tanque con el desagüe."),
    N_("Faltan caños: poné los que ofrece la bandeja, tal como vienen."),
};

static const char *const DIFF_HELP[CN_DIFFS] = {
    N_("Sin reloj: abrís la llave cuando el recorrido esté listo."),
    N_("Cuando se acaba el tiempo, la llave se abre sola."),
    N_("Menos tiempo, y el líquido corre más rápido."),
};

/* --------------------------------------------------------------------------
 * Stars, painted: a five-pointed star with a little bevel, RGB565A8
 * -------------------------------------------------------------------------- */

static uint16_t rgb565(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static bool in_star(float x, float y)
{
    /* the ten corners, point up, outer radius 1, inner 0.45 */
    static float px[10], py[10];
    static bool made;
    if (!made) {
        for (int i = 0; i < 10; i++) {
            float a = -1.5707963f + (float)i * 0.62831853f;
            float r = (i & 1) ? 0.45f : 1.0f;
            px[i] = cosf(a) * r;
            py[i] = sinf(a) * r;
        }
        made = true;
    }
    bool in = false;
    for (int i = 0, j = 9; i < 10; j = i++) {
        if (((py[i] > y) != (py[j] > y)) &&
            (x < (px[j] - px[i]) * (y - py[i]) / (py[j] - py[i]) + px[i])) {
            in = !in;
        }
    }
    return in;
}

static void star_paint(uint8_t *out, int s, bool lit)
{
    uint16_t *rgb = (uint16_t *)out;
    uint8_t *al = out + (size_t)s * s * 2;
    float c = (float)s * 0.5f, k = 1.0f / (c - 0.5f);
    for (int y = 0; y < s; y++) {
        for (int x = 0; x < s; x++) {
            int hit = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    float fx = ((float)x + 0.125f + 0.25f * (float)sx - c) * k;
                    float fy = ((float)y + 0.125f + 0.25f * (float)sy - c) * k * 1.04f + 0.06f;
                    hit += in_star(fx, fy);
                }
            }
            float fx = ((float)x + 0.5f - c) * k, fy = ((float)y + 0.5f - c) * k;
            uint32_t col;
            if (lit) col = (fx + fy < -0.15f) ? 0xFFE680 : (fx + fy > 0.35f ? 0xE8A800 : 0xFFD60A);
            else col = (fx + fy < -0.15f) ? 0x5A5A5E : 0x3A3A3C;
            rgb[y * s + x] = rgb565(col);
            al[y * s + x] = (uint8_t)(hit * 255 / 16);
        }
    }
}

static bool make_star_art(cn_app_t *a)
{
    uint8_t *lit = malloc(STAR_S * STAR_S * 3);
    uint8_t *dim = malloc(STAR_S * STAR_S * 3);
    if (!lit || !dim) {
        free(lit);
        free(dim);
        return false;
    }
    star_paint(lit, STAR_S, true);
    star_paint(dim, STAR_S, false);
    for (int n = 0; n < 4; n++) {
        uint8_t *buf = calloc((size_t)STRIP_W * STAR_S, 3);
        if (!buf) break;
        for (int k = 0; k < 3; k++) {
            const uint8_t *src = k < n ? lit : dim;
            int x0 = k * (STAR_S + 2);
            for (int y = 0; y < STAR_S; y++) {
                memcpy(buf + ((size_t)y * STRIP_W + x0) * 2, src + (size_t)y * STAR_S * 2, STAR_S * 2);
                memcpy(buf + (size_t)STRIP_W * STAR_S * 2 + (size_t)y * STRIP_W + x0,
                       src + STAR_S * STAR_S * 2 + (size_t)y * STAR_S, STAR_S);
            }
        }
        a->strip_data[n] = buf;
        make_dsc(&a->strip[n], buf, STRIP_W, STAR_S, true);
    }
    a->mini_data = lit;
    make_dsc(&a->mini, lit, STAR_S, STAR_S, true);
    free(dim);
    for (int k = 0; k < 2; k++) {
        a->star_data[k] = malloc(STAR_B * STAR_B * 3);
        if (!a->star_data[k]) return false;
        star_paint(a->star_data[k], STAR_B, k == 1);
        make_dsc(&a->star[k], a->star_data[k], STAR_B, STAR_B, true);
    }
    return a->strip_data[3] != NULL;
}

/* --------------------------------------------------------------------------
 * The menu: the mode, the difficulty and the six plants
 * -------------------------------------------------------------------------- */

static void show_page(cn_app_t *a, int page);
static void show_levels(cn_app_t *a, int world);
static void start_level(cn_app_t *a, int mode, int diff, int world, int level);

#define CARD_W  174
#define CARD_H  76
#define PREV_W  (CARD_W - 8)
#define PREV_H  30

static void refresh_home(cn_app_t *a)
{
    for (int m = 0; m < CN_MODES; m++) {
        bool sel = m == s_prog.mode;
        lv_obj_set_style_bg_color(a->mode_btn[m], lv_color_hex(sel ? C_SEL : C_BTN), 0);
    }
    for (int d = 0; d < CN_DIFFS; d++) {
        bool sel = d == s_prog.diff;
        lv_obj_set_style_bg_color(a->diff_btn[d], lv_color_hex(sel ? C_SEL : C_BTN), 0);
    }
    for (int w = 0; w < CN_WORLDS; w++) {
        bool open = world_open(s_prog.mode, w);
        lv_obj_set_style_opa(a->world_btn[w], open ? LV_OPA_COVER : LV_OPA_40, 0);
        bool sel = w == s_prog.world;
        lv_obj_set_style_border_width(a->world_btn[w], sel ? 2 : 0, 0);
        if (open) {
            lv_label_set_text_fmt(a->world_info[w], "%d/%d", world_stars(s_prog.mode, s_prog.diff, w),
                                  CN_LEVELS * 3);
            lv_obj_set_x(a->world_info[w], 10 + STAR_S + 5);
            set_hidden(a->world_star[w], false);
        } else {
            lv_label_set_text(a->world_info[w], _("Pasá 5 del anterior"));
            lv_obj_set_x(a->world_info[w], 10);
            set_hidden(a->world_star[w], true);
        }
    }
    /* what the last choice means: the mode's rule or the difficulty's */
    lv_label_set_text(a->home_help, a->help_diff ? _(DIFF_HELP[s_prog.diff]) : _(MODE_HELP[s_prog.mode]));
    lv_label_set_text(a->snd_lbl, s_prog.sound ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
}

static void cb_mode(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    int m = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    s_prog.mode = (uint8_t)m;
    a->help_diff = false;
    cn_snd(CN_SND_CLICK);
    prog_save();
    refresh_home(a);
}

static void cb_diff(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    int d = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    s_prog.diff = (uint8_t)d;
    a->help_diff = true;
    cn_snd(CN_SND_CLICK);
    prog_save();
    refresh_home(a);
}

static void cb_world(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    int w = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (!world_open(s_prog.mode, w)) {
        cn_snd(CN_SND_DENY);
        aos_ui_toast(_("Completá 5 niveles del mundo anterior"), 1600);
        return;
    }
    cn_snd(CN_SND_CLICK);
    s_prog.world = (uint8_t)w;
    prog_save();
    show_levels(a, w);
}

static void cb_sound(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    s_prog.sound = !s_prog.sound;
    cn_snd_enable(s_prog.sound);
    /* the speaker is the codec: held only while the sound is on */
    if (s_prog.sound) cn_snd_open();
    else cn_snd_close();
    cn_snd(CN_SND_CLICK);
    prog_save();
    refresh_home(a);
}

static void build_home(cn_app_t *a)
{
    lv_obj_t *pg = plain(a->root);
    a->pg_home = pg;
    lv_obj_set_size(pg, SCR_W, SCR_H);

    lv_obj_t *t = label(pg, aos_font_title, AOS_C_TEXT);
    lv_label_set_text(t, _("Caños"));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t *snd = round_btn(pg, LV_SYMBOL_VOLUME_MAX, cb_sound, a);
    lv_obj_set_pos(snd, SCR_W - BTN - 14, 4);
    a->snd_lbl = lv_obj_get_child(snd, 0);

    for (int m = 0; m < CN_MODES; m++) {
        lv_obj_t *b = button(pg, 172, 44, C_BTN, cb_mode, a);
        lv_obj_set_pos(b, 8 + m * 180, 46);
        lv_obj_set_user_data(b, (void *)(intptr_t)m);
        lv_obj_t *l = label(b, aos_font_body, AOS_C_TEXT);
        lv_label_set_text(l, mode_name(m));
        lv_obj_center(l);
        a->mode_btn[m] = b;
    }
    for (int d = 0; d < CN_DIFFS; d++) {
        lv_obj_t *b = button(pg, 114, 44, C_BTN, cb_diff, a);
        lv_obj_set_pos(b, 8 + d * 119, 98);
        lv_obj_set_user_data(b, (void *)(intptr_t)d);
        lv_obj_t *l = label(b, aos_font_body, AOS_C_TEXT);
        lv_label_set_text(l, diff_name(d));
        lv_obj_center(l);
        a->diff_btn[d] = b;
    }

    for (int w = 0; w < CN_WORLDS; w++) {
        const cn_world_t *wd = cn_world(w);
        lv_obj_t *b = button(pg, CARD_W, CARD_H, C_PANEL, cb_world, a);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(wd->c_light), 0);
        lv_obj_set_style_clip_corner(b, true, 0);
        lv_obj_set_pos(b, 8 + (w % 2) * (CARD_W + 4), 150 + (w / 2) * (CARD_H + 6));
        lv_obj_set_user_data(b, (void *)(intptr_t)w);
        a->world_btn[w] = b;

        /* the liquid's colours until its picture is made */
        lv_obj_t *img = plain(b);
        lv_obj_set_size(img, PREV_W, PREV_H);
        lv_obj_set_pos(img, 4, 4);
        lv_obj_set_style_bg_color(img, lv_color_hex(wd->c_mid), 0);
        lv_obj_set_style_bg_grad_color(img, lv_color_hex(wd->c_deep), 0);
        lv_obj_set_style_bg_grad_dir(img, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(img, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(img, 10, 0);
        a->world_img[w] = img;

        lv_obj_t *n = label(b, aos_font_small, AOS_C_TEXT);
        lv_label_set_text(n, _(wd->place));
        lv_obj_set_pos(n, 10, PREV_H + 7);
        a->world_name[w] = n;

        lv_obj_t *st = lv_image_create(b);
        lv_image_set_src(st, &a->mini);
        lv_obj_remove_flag(st, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(st, 10, CARD_H - STAR_S - 7);
        a->world_star[w] = st;

        lv_obj_t *i = label(b, aos_font_small, AOS_C_DIM);
        lv_obj_set_pos(i, 10 + STAR_S + 5, CARD_H - 24);
        lv_label_set_long_mode(i, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(i, CARD_W - 16);
        a->world_info[w] = i;
    }

    a->home_help = label(pg, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(a->home_help, SCR_W - 24);
    lv_label_set_long_mode(a->home_help, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(a->home_help, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(a->home_help, -2, 0);
    lv_obj_set_pos(a->home_help, 12, 150 + 3 * (CARD_H + 6) - 2);
}

/* One plant's picture a frame: a straight with its liquid running, on its
 * floor (on the watch each costs tens of milliseconds). */
static void home_previews(cn_app_t *a)
{
    if (a->prev_done >= CN_WORLDS) return;
    int w = a->prev_done++;
    uint16_t *buf = malloc((size_t)PREV_W * PREV_H * 2);
    if (!buf) return;
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    if (!cn_draw_preview(w, PREV_W, PREV_H, 2.0f, buf)) {
        free(buf);
        return;
    }
    a->prev_buf[w] = buf;
    make_dsc(&a->prev_dsc[w], buf, PREV_W, PREV_H, false);
    lv_obj_t *old = a->world_img[w];
    lv_obj_t *img = lv_image_create(a->world_btn[w]);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(img, &a->prev_dsc[w]);
    lv_obj_set_pos(img, 4, 4);
    lv_obj_set_style_radius(img, 10, 0);
    lv_obj_set_style_clip_corner(img, true, 0);
    lv_obj_move_to_index(img, 0);
    lv_obj_delete(old);
    a->world_img[w] = img;
    aos_hal_log("canos", "preview %d in %u ms", w, (unsigned)((uint32_t)aos_hal_uptime_ms() - t0));
}

/* --------------------------------------------------------------------------
 * A plant's ten levels
 * -------------------------------------------------------------------------- */

static void cb_level(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    int l = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (!level_open(s_prog.mode, a->sel_world, l)) {
        cn_snd(CN_SND_DENY);
        aos_ui_toast(_("Primero pasá el nivel anterior"), 1400);
        return;
    }
    cn_snd(CN_SND_CLICK);
    start_level(a, s_prog.mode, s_prog.diff, a->sel_world, l);
}

static void cb_levels_back(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    cn_snd(CN_SND_CLICK);
    show_page(a, PG_HOME);
}

#define TILE_W  172
#define TILE_H  60

static void build_levels(cn_app_t *a)
{
    lv_obj_t *pg = plain(a->root);
    a->pg_levels = pg;
    lv_obj_set_size(pg, SCR_W, SCR_H);

    lv_obj_t *back = round_btn(pg, LV_SYMBOL_LEFT, cb_levels_back, a);
    lv_obj_set_pos(back, 14, 4);

    a->lv_title = label(pg, aos_font_body, AOS_C_TEXT);
    lv_obj_align(a->lv_title, LV_ALIGN_TOP_MID, 0, 4);
    a->lv_sub = label(pg, aos_font_small, AOS_C_DIM);
    lv_obj_align(a->lv_sub, LV_ALIGN_TOP_MID, 0, 27);

    for (int l = 0; l < CN_LEVELS; l++) {
        lv_obj_t *b = button(pg, TILE_W, TILE_H, C_PANEL, cb_level, a);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_pos(b, 8 + (l % 2) * (TILE_W + 8), 54 + (l / 2) * (TILE_H + 8));
        lv_obj_set_user_data(b, (void *)(intptr_t)l);
        a->level_btn[l] = b;

        lv_obj_t *n = label(b, aos_font_title, AOS_C_TEXT);
        lv_label_set_text_fmt(n, "%d", l + 1);
        lv_obj_align(n, LV_ALIGN_LEFT_MID, 14, 0);
        a->level_num[l] = n;

        lv_obj_t *st = lv_image_create(b);
        lv_obj_remove_flag(st, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(st, LV_ALIGN_TOP_RIGHT, -12, 12);
        a->level_strip[l] = st;

        lv_obj_t *bs = label(b, aos_font_small, AOS_C_DIM);
        lv_obj_align(bs, LV_ALIGN_BOTTOM_RIGHT, -12, -8);
        a->level_best[l] = bs;
    }
    a->lv_total = label(pg, aos_font_small, lv_color_hex(C_GOLD));
    lv_obj_align(a->lv_total, LV_ALIGN_TOP_MID, 0, 54 + 5 * (TILE_H + 8) + 6);
}

static void refresh_levels(cn_app_t *a)
{
    int w = a->sel_world, m = s_prog.mode, d = s_prog.diff;
    const cn_world_t *wd = cn_world(w);
    lv_label_set_text(a->lv_title, _(wd->place));
    lv_label_set_text_fmt(a->lv_sub, "%s · %s · %s", _(wd->fluid), mode_name(m), diff_name(d));
    lv_obj_set_style_text_color(a->lv_sub, lv_color_hex(wd->c_light), 0);
    for (int l = 0; l < CN_LEVELS; l++) {
        bool open = level_open(m, w, l);
        int st = s_prog.stars[m][d][w][l];
        lv_obj_set_style_opa(a->level_btn[l], open ? LV_OPA_COVER : LV_OPA_40, 0);
        lv_image_set_src(a->level_strip[l], &a->strip[st > 3 ? 3 : st]);
        uint32_t best = s_prog.best[m][d][w][l];
        if (best) lv_label_set_text_fmt(a->level_best[l], "%u", (unsigned)best);
        else lv_label_set_text(a->level_best[l], "");
        lv_obj_set_style_border_width(a->level_btn[l], 0, 0);
    }
    lv_label_set_text_fmt(a->lv_total, _("Estrellas: %d de %d"), world_stars(m, d, w), CN_LEVELS * 3);
}

static void show_levels(cn_app_t *a, int world)
{
    a->sel_world = world;
    refresh_levels(a);
    show_page(a, PG_LEVELS);
}

/* --------------------------------------------------------------------------
 * The board on screen
 * -------------------------------------------------------------------------- */

static const uint8_t SHAPE_OF[CN_KINDS] = {
    [CN_EMPTY] = CN_SH_NONE, [CN_STRAIGHT] = CN_SH_STRAIGHT, [CN_BEND] = CN_SH_BEND,
    [CN_CROSS] = CN_SH_CROSS, [CN_SOURCE] = CN_SH_SOURCE, [CN_DRAIN] = CN_SH_DRAIN,
    [CN_BLOCK] = CN_SH_BLOCK,
};

static uint8_t screen_rot(uint8_t kind, uint8_t rot)
{
    switch (kind) {
    case CN_STRAIGHT: return (uint8_t)(rot & 1);
    case CN_BEND:
    case CN_SOURCE:
    case CN_DRAIN:    return (uint8_t)(rot & 3);
    default:          return 0;
    }
}

static void tile_of(const cn_app_t *a, int c, int r, cn_tile_t *t)
{
    const cn_game_t *g = &s_game;
    const cn_cell_t *cell = &g->lv.cell[r][c];
    memset(t, 0, sizeof *t);
    t->shape = SHAPE_OF[cell->kind < CN_KINDS ? cell->kind : 0];
    t->srot = screen_rot(cell->kind, cell->rot);
    t->fixed = (cell->flags & CN_F_FIXED) &&
               (cell->kind == CN_STRAIGHT || cell->kind == CN_BEND || cell->kind == CN_CROSS);
    t->turn = a->turn[r][c];
    t->scale = a->drop[r][c] > 1.0f ? a->drop[r][c] : 1.0f;
    for (int k = 0; k < 2; k++) {
        int si = g->segi[r][c][k];
        if (si < 0) continue;
        const cn_seg_t *s = &g->seg[si];
        int sk = cell->kind == CN_CROSS ? k : 0;
        t->ch[sk].on = 1;
        t->ch[sk].start_px = s->start * (float)a->C;
        if (cell->kind == CN_STRAIGHT || cell->kind == CN_BEND || cell->kind == CN_CROSS) {
            int entry = cell->kind == CN_CROSS ? sk : t->srot;   /* the channel's own entry side */
            t->ch[sk].rev = (uint8_t)(s->in != entry);
        }
    }
    if (cell->kind == CN_SOURCE) {
        float v = g->phase == CN_PH_EDIT ? 0 : g->phase == CN_PH_OPENING ? g->valve : 1.0f;
        t->valve = v * 1.5f;
        t->flowing = g->phase >= CN_PH_FLOW && g->phase <= CN_PH_SPILL;
    }
    if (cell->kind == CN_DRAIN) {
        t->drain = g->phase == CN_PH_DRAIN ? g->end_t / 1.2f : g->phase == CN_PH_WON ? 1.0f : 0;
    }
}

static void invalidate_cell(cn_app_t *a, int c, int r)
{
    lv_area_t cc;
    lv_obj_get_coords(a->canvas, &cc);
    lv_area_t ar = { cc.x1 + c * a->C, cc.y1 + r * a->C, cc.x1 + (c + 1) * a->C - 1,
                     cc.y1 + (r + 1) * a->C - 1 };
    lv_obj_invalidate_area(a->canvas, &ar);
}

static bool flowing(void)
{
    return s_game.phase >= CN_PH_FLOW && s_game.phase <= CN_PH_SPILL;
}

/* The liquid's front is in this cell, or has just left it. */
static bool at_front(const cn_game_t *g, int c, int r)
{
    for (int k = 0; k < 2; k++) {
        int si = g->segi[r][c][k];
        if (si >= 0 && g->seg[si].start + g->seg[si].len > g->front - 0.3f) return true;
    }
    return false;
}

/* Draws what moved this frame (or everything). The cells the front is in,
 * the ones turning and the spill are drawn every frame; the full ones,
 * whose streaks only drift, take turns when they cost more than the
 * frame's budget. */
static void render(cn_app_t *a, bool all)
{
    if (!a->draw_ok) return;
    const cn_game_t *g = &s_game;
    uint32_t t0 = now_us();
    a->rr++;
    int stride = a->stride < 1 ? 1 : a->stride;
    float C = (float)a->C;
    float front = g->front * C;
    if (g->phase >= CN_PH_DRAIN) front += cn_world(g->lv.world)->curv * a->draw.ri_px + C * 0.3f;
    cn_draw_begin(&a->draw, a->t, a->phase_px, front, g->speed * C);

    bool live = flowing() && a->ov_kind == OV_NONE;
    bool spill_live = a->spill_on && (a->ov_kind == OV_NONE || a->ov_kind == OV_LOSE);
    int sx0 = 0, sy0 = 0, sx1 = -1, sy1 = -1;
    if (spill_live && !cn_draw_spill_rect(&a->draw, &sx0, &sy0, &sx1, &sy1)) sx1 = -1;
    int n = 0;
    for (int r = 0; r < g->lv.rows; r++) {
        for (int c = 0; c < g->lv.cols; c++) {
            const cn_cell_t *cell = &g->lv.cell[r][c];
            bool need = all || a->dirty[r][c] || a->turn[r][c] != 0 || a->drop[r][c] > 1.0f;
            if (!need && live && cn_game_wet(g, c, r)) {
                need = at_front(g, c, r) || g->phase != CN_PH_FLOW ||
                       ((uint32_t)(r * 7 + c * 3) + a->rr) % (uint32_t)stride == 0;
            }
            if (!need && cell->kind == CN_SOURCE && a->ov_kind == OV_NONE &&
                (g->phase == CN_PH_OPENING || flowing())) {
                need = true;
            }
            if (!need && cell->kind == CN_DRAIN && g->phase == CN_PH_DRAIN) need = true;
            if (!need && sx1 >= sx0) {
                int x0 = c * a->C, y0 = r * a->C;
                need = x0 <= sx1 && x0 + a->C > sx0 && y0 <= sy1 && y0 + a->C > sy0;
            }
            if (!need) continue;
            cn_tile_t t;
            tile_of(a, c, r, &t);
            if (all || a->dirty[r][c]) {
                cn_tile_t still = t;
                still.turn = 0;
                still.scale = 1;
                cn_draw_base(&a->draw, c, r, &still);
                a->dirty[r][c] = false;
            }
            cn_draw_tile(&a->draw, c, r, &t);
            if (!all) invalidate_cell(a, c, r);
            n++;
        }
    }
    if (all) lv_obj_invalidate(a->canvas);
    uint32_t us = now_us() - t0;
    a->draw_us += us;
    a->cells += (uint32_t)n;
    if (n >= 3 && !all) {
        float per = (float)us / (float)n;
        a->cell_us = a->cell_us > 0 ? a->cell_us * 0.9f + per * 0.1f : per;
        int wet = 0;
        for (int r = 0; r < g->lv.rows; r++) {
            for (int c = 0; c < g->lv.cols; c++) wet += cn_game_wet(g, c, r);
        }
        float fit = BUDGET_US / a->cell_us;     /* cells a frame can afford */
        int st = fit >= (float)wet ? 1 : (int)((float)wet / (fit > 2.0f ? fit - 1.0f : 1.0f)) + 1;
        a->stride = st > 6 ? 6 : st;
    }
}

/* --------------------------------------------------------------------------
 * The game's screen
 * -------------------------------------------------------------------------- */

static void show_overlay(cn_app_t *a, int kind);
static void update_hud(cn_app_t *a, bool force);

static void cb_pause(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    if (s_game.phase >= CN_PH_WON || a->setup_wait) return;
    cn_snd(CN_SND_CLICK);
    show_overlay(a, OV_PAUSE);
}

static void restart(cn_app_t *a)
{
    start_level(a, s_game.lv.mode, s_game.lv.diff, s_game.lv.world, s_game.lv.level);
}

static void cb_restart(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    if (a->setup_wait) return;
    cn_snd(CN_SND_CLICK);
    restart(a);
}

static void open_valve(cn_app_t *a)
{
    if (cn_game_open(&s_game)) {
        cn_snd(CN_SND_VALVE);
        update_hud(a, true);
    }
}

static void cb_valve(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    if (a->setup_wait || a->ov_kind != OV_NONE) return;
    if (s_game.phase == CN_PH_EDIT) {
        open_valve(a);
    } else if (s_game.phase == CN_PH_FLOW) {
        cn_game_set_fast(&s_game, !s_game.fast);
        cn_snd(CN_SND_CLICK);
        update_hud(a, true);
    }
}

static void refresh_tray(cn_app_t *a)
{
    if (s_game.lv.mode != CN_MODE_FILL) return;
    for (int i = 0; i < CN_TYPES; i++) {
        int n = s_game.lv.tray[i];
        lv_label_set_text_fmt(a->tray_cnt[i], "%d", n);
        bool sel = i == a->sel_type;
        lv_obj_set_style_border_width(a->tray_btn[i], sel ? 2 : 0, 0);
        lv_obj_set_style_bg_color(a->tray_btn[i], lv_color_hex(sel ? 0x24405E : C_PANEL), 0);
        lv_obj_set_style_opa(a->tray_img[i], n ? LV_OPA_COVER : LV_OPA_30, 0);
        lv_obj_set_style_text_color(a->tray_cnt[i], n ? AOS_C_TEXT : AOS_C_DIM, 0);
    }
}

static void cb_tray(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (!s_game.lv.tray[i]) {
        cn_snd(CN_SND_DENY);
        return;
    }
    a->sel_type = i;
    cn_snd(CN_SND_CLICK);
    refresh_tray(a);
}

/* A tap on a cell of the grid. */
static void act_on(cn_app_t *a, int c, int r)
{
    cn_game_t *g = &s_game;
    if (c < 0 || r < 0 || c >= g->lv.cols || r >= g->lv.rows) return;
    if (g->phase >= CN_PH_DRAIN) return;
    const cn_cell_t *cell = &g->lv.cell[r][c];
    if (cell->kind == CN_SOURCE) {
        if (g->phase == CN_PH_EDIT) open_valve(a);
        else if (g->phase == CN_PH_FLOW) {
            cn_game_set_fast(g, !g->fast);
            cn_snd(CN_SND_CLICK);
        }
        update_hud(a, true);
        return;
    }
    if (g->lv.mode == CN_MODE_ROTATE) {
        if (cn_game_rotate(g, c, r)) {
            a->turn[r][c] = -90.0f;
            a->dirty[r][c] = true;
            cn_snd(CN_SND_TURN);
        } else if (cell->kind != CN_CROSS) {
            cn_snd(CN_SND_DENY);
        }
    } else {
        if (cell->flags & CN_F_PLACED) {
            int t = cn_game_take(g, c, r);
            if (t >= 0) {
                a->sel_type = t;
                a->dirty[r][c] = true;
                cn_snd(CN_SND_TAKE);
                refresh_tray(a);
            } else {
                cn_snd(CN_SND_DENY);
            }
        } else if (cell->kind == CN_EMPTY && cn_game_editable(g, c, r)) {
            if (a->sel_type < 0 || !g->lv.tray[a->sel_type]) {
                cn_snd(CN_SND_DENY);
                aos_ui_toast(_("Elegí un caño de la bandeja"), 1400);
                return;
            }
            if (cn_game_place(g, c, r, a->sel_type)) {
                a->drop[r][c] = 1.3f;
                a->dirty[r][c] = true;
                cn_snd(CN_SND_PLACE);
                /* the next piece: the same if some are left, else the next there is */
                if (!g->lv.tray[a->sel_type]) {
                    for (int i = 1; i <= CN_TYPES; i++) {
                        int k = (a->sel_type + i) % CN_TYPES;
                        if (g->lv.tray[k]) {
                            a->sel_type = k;
                            break;
                        }
                    }
                }
                refresh_tray(a);
            }
        } else {
            cn_snd(CN_SND_DENY);
        }
    }
    update_hud(a, true);
}

static void cb_board(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (a->ov_kind != OV_NONE || a->setup_wait || !a->draw_ok) return;
    lv_area_t cc;
    lv_obj_get_coords(a->canvas, &cc);
    if (p.x < cc.x1 || p.y < cc.y1) return;
    int c = (p.x - cc.x1) / a->C, r = (p.y - cc.y1) / a->C;
    if (c >= s_game.lv.cols || r >= s_game.lv.rows) return;
    act_on(a, c, r);
}

static void update_hud(cn_app_t *a, bool force)
{
    const cn_game_t *g = &s_game;
    if (force || g->score != a->last_score) {
        lv_label_set_text_fmt(a->foot_score, "%d", g->score);
        a->last_score = g->score;
    }
    if (force || g->moves != a->last_moves) {
        lv_label_set_text_fmt(a->moves_lbl, "%s\n%d", _("Giros"), g->moves);
        a->last_moves = g->moves;
    }
    int secs = (int)(g->countdown + 0.999f);
    int ph = g->phase | (g->fast << 8);
    if (!force && secs == a->last_secs && ph == a->last_phase && g->filled == a->last_filled) return;
    a->last_secs = secs;
    a->last_filled = g->filled;
    a->last_phase = ph;

    bool timed = g->lv.diff != CN_EASY;
    bool fill = g->lv.mode == CN_MODE_FILL;
    lv_obj_t *vb = fill ? a->btn_valve2 : a->btn_valve;
    lv_obj_t *vl = fill ? a->btn_valve2_lbl : a->btn_valve_lbl;
    if (g->phase == CN_PH_EDIT) {
        if (timed) {
            set_hidden(a->cbar, false);
            lv_bar_set_range(a->cbar, 0, (int32_t)(g->lv.countdown * 10.0f));
            lv_bar_set_value(a->cbar, (int32_t)(g->countdown * 10.0f), LV_ANIM_OFF);
            uint32_t col = secs <= 5 ? 0xFF453A : secs <= 12 ? 0xFF9F0A : 0x30D158;
            lv_obj_set_style_bg_color(a->cbar, lv_color_hex(col), LV_PART_INDICATOR);
            lv_label_set_text_fmt(a->foot_info, _("La llave se abre en %d:%02d"), secs / 60, secs % 60);
            lv_obj_set_style_text_color(a->foot_info, lv_color_hex(secs <= 5 ? 0xFF453A : 0xFFFFFF), 0);
        } else {
            set_hidden(a->cbar, true);
            lv_label_set_text(a->foot_info, fill ? _("Poné los caños y abrí la llave")
                                                 : _("Girá los caños y abrí la llave"));
            lv_obj_set_style_text_color(a->foot_info, AOS_C_DIM, 0);
        }
        lv_label_set_text(vl, fill ? LV_SYMBOL_PLAY : _("Abrir llave"));
        lv_obj_set_style_bg_color(vb, lv_color_hex(0x0A84FF), 0);
        lv_obj_set_style_opa(vb, LV_OPA_COVER, 0);
    } else {
        set_hidden(a->cbar, true);
        lv_obj_set_style_text_color(a->foot_info, AOS_C_TEXT, 0);
        if (g->phase == CN_PH_OPENING) {
            lv_label_set_text(a->foot_info, _("Abriendo la llave..."));
        } else if (g->phase == CN_PH_FLOW) {
            lv_label_set_text_fmt(a->foot_info, _("Corre el líquido: %d caños"), g->filled);
        } else if (g->phase == CN_PH_DRAIN || g->phase == CN_PH_WON) {
            lv_label_set_text(a->foot_info, _("¡Llegó al desagüe!"));
            lv_obj_set_style_text_color(a->foot_info, AOS_C_GREEN, 0);
        } else {
            lv_label_set_text(a->foot_info, _("¡Fuga!"));
            lv_obj_set_style_text_color(a->foot_info, AOS_C_RED, 0);
        }
        bool can_fast = g->phase == CN_PH_FLOW;
        bool fast = can_fast && g->fast;
        if (fill) lv_label_set_text(vl, fast ? LV_SYMBOL_PLAY : "»");
        else lv_label_set_text(vl, fast ? _("Más despacio") : _("Acelerar"));
        lv_obj_set_style_bg_color(vb, lv_color_hex(fast ? 0xFF9F0A : C_BTN), 0);
        lv_obj_set_style_opa(vb, can_fast ? LV_OPA_COVER : LV_OPA_40, 0);
    }
}

/* The cell size that fits, and the canvas for it. The board's pictures are
 * kept when the next level has the same plant and the same grid. */
static bool setup_board(cn_app_t *a)
{
    const cn_game_t *g = &s_game;
    int cols = g->lv.cols, rows = g->lv.rows;
    int C = BRD_W / cols, Ch = BRD_H / rows;
    if (Ch < C) C = Ch;
    if (C > CELL_MAX) C = CELL_MAX;
    C &= ~1;
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    bool same = a->draw_ok && a->draw.world == g->lv.world && a->draw.cols == cols &&
                a->draw.rows == rows && a->draw.C == C;
    if (same) {
        cn_draw_spill_clear(&a->draw);
    } else {
        if (a->draw_ok) {
            /* hidden, so nothing draws from the old picture until the new one
             * is set (lv_canvas_set_buffer refuses NULL: an assert, a hang) */
            set_hidden(a->canvas, true);
            cn_draw_free(&a->draw);
            a->draw_ok = false;
        }
        if (!cn_draw_init(&a->draw, g->lv.world, cols, rows, C)) {
            aos_hal_log("canos", "no memory for a %dx%d board of %d px", cols, rows, C);
            return false;
        }
        a->draw_ok = true;
    }
    a->C = C;
    lv_canvas_set_buffer(a->canvas, a->draw.fb, a->draw.W, a->draw.H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->canvas, a->draw.W, a->draw.H);
    lv_obj_set_pos(a->canvas, BRD_X + (BRD_W - a->draw.W) / 2, BRD_Y + (BRD_H - a->draw.H) / 2);
    lv_obj_update_layout(a->pg_play);
    aos_hal_log("canos", "board %dx%d at %d px %s in %u ms", cols, rows, C, same ? "kept" : "made",
                (unsigned)((uint32_t)aos_hal_uptime_ms() - t0));
    return true;
}

static void make_tray_icons(cn_app_t *a)
{
    if (a->tray_world == s_game.lv.world && a->tray_buf[0]) return;
    for (int i = 0; i < CN_TYPES; i++) {
        uint8_t kind, rot;
        cn_type_piece(i, &kind, &rot);
        /* a new buffer: one LVGL has drawn from is never written again */
        uint8_t *buf = malloc((size_t)TRAY_S * TRAY_S * 3);
        if (!buf) continue;
        cn_draw_icon_nz(a->draw.noise, s_game.lv.world, SHAPE_OF[kind], screen_rot(kind, rot), TRAY_S, buf);
        lv_image_set_src(a->tray_img[i], NULL);
        free(a->tray_buf[i]);
        a->tray_buf[i] = buf;
        make_dsc(&a->tray_dsc[i], buf, TRAY_S, TRAY_S, true);
        lv_image_set_src(a->tray_img[i], &a->tray_dsc[i]);
    }
    a->tray_world = s_game.lv.world;
}

static void build_play(cn_app_t *a)
{
    lv_obj_t *pg = plain(a->root);
    a->pg_play = pg;
    lv_obj_set_size(pg, SCR_W, SCR_H);

    /* the header */
    lv_obj_t *b = round_btn(pg, LV_SYMBOL_PAUSE, cb_pause, a);
    lv_obj_set_pos(b, 14, 4);
    b = round_btn(pg, LV_SYMBOL_REFRESH, cb_restart, a);
    lv_obj_set_pos(b, SCR_W - BTN - 14, 4);
    a->hud_title = label(pg, aos_font_body, AOS_C_TEXT);
    lv_obj_align(a->hud_title, LV_ALIGN_TOP_MID, 0, 1);
    a->hud_sub = label(pg, aos_font_small, AOS_C_DIM);
    lv_obj_align(a->hud_sub, LV_ALIGN_TOP_MID, 0, 23);

    a->cbar = lv_bar_create(pg);
    lv_obj_set_size(a->cbar, SCR_W - 120, 3);
    lv_obj_set_pos(a->cbar, 60, HDR_H - 2);
    lv_obj_set_style_bg_color(a->cbar, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_radius(a->cbar, 2, 0);
    lv_obj_set_style_radius(a->cbar, 2, LV_PART_INDICATOR);
    lv_obj_remove_flag(a->cbar, LV_OBJ_FLAG_CLICKABLE);

    /* the board */
    a->canvas = lv_canvas_create(pg);
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(a->canvas, cb_board, LV_EVENT_PRESSED, a);
    lv_obj_set_pos(a->canvas, BRD_X, BRD_Y);

    a->loading = label(pg, aos_font_body, AOS_C_DIM);
    lv_label_set_text(a->loading, _("Armando la planta..."));
    lv_obj_align(a->loading, LV_ALIGN_TOP_MID, 0, BRD_Y + BRD_H / 2 - 12);

    /* the bar, turning: how many turns, and the valve */
    a->rot_bar = plain(pg);
    lv_obj_set_size(a->rot_bar, SCR_W, BAR_H);
    lv_obj_set_pos(a->rot_bar, 0, BAR_Y);
    a->moves_lbl = label(a->rot_bar, aos_font_small, AOS_C_DIM);
    lv_obj_set_style_text_align(a->moves_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(a->moves_lbl, 92);
    lv_obj_align(a->moves_lbl, LV_ALIGN_LEFT_MID, 4, 0);
    a->btn_valve = button(a->rot_bar, 260, BAR_H, 0x0A84FF, cb_valve, a);
    lv_obj_set_style_radius(a->btn_valve, BAR_H / 2, 0);
    lv_obj_set_pos(a->btn_valve, 100, 0);
    a->btn_valve_lbl = label(a->btn_valve, aos_font_body, AOS_C_TEXT);
    lv_obj_center(a->btn_valve_lbl);

    /* the bar, filling: the valve and the tray */
    a->fill_bar = plain(pg);
    lv_obj_set_size(a->fill_bar, SCR_W, BAR_H);
    lv_obj_set_pos(a->fill_bar, 0, BAR_Y);
    a->btn_valve2 = button(a->fill_bar, 58, BAR_H, 0x0A84FF, cb_valve, a);
    lv_obj_set_style_radius(a->btn_valve2, BAR_H / 2, 0);
    lv_obj_set_pos(a->btn_valve2, 4, 0);
    a->btn_valve2_lbl = label(a->btn_valve2, aos_font_title, AOS_C_TEXT);
    lv_obj_center(a->btn_valve2_lbl);
    for (int i = 0; i < CN_TYPES; i++) {
        lv_obj_t *t = button(a->fill_bar, 40, BAR_H, C_PANEL, cb_tray, a);
        lv_obj_set_style_radius(t, 10, 0);
        lv_obj_set_style_border_color(t, lv_color_hex(C_SEL), 0);
        lv_obj_set_pos(t, 66 + i * 43, 0);
        lv_obj_set_user_data(t, (void *)(intptr_t)i);
        a->tray_btn[i] = t;
        lv_obj_t *img = lv_image_create(t);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(img, LV_ALIGN_TOP_MID, 0, 1);
        a->tray_img[i] = img;
        lv_obj_t *n = label(t, aos_font_small, AOS_C_TEXT);
        lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 0, 1);
        a->tray_cnt[i] = n;
    }
    a->tray_world = -1;

    /* the footer: read only (the touch does not reach it) */
    a->foot_info = label(pg, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(a->foot_info, 270);
    lv_label_set_long_mode(a->foot_info, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_line_space(a->foot_info, -2, 0);
    lv_obj_set_pos(a->foot_info, 18, FOOT_Y + 2);
    a->foot_score = label(pg, aos_font_body, lv_color_hex(C_GOLD));
    lv_obj_set_width(a->foot_score, 80);
    lv_obj_set_style_text_align(a->foot_score, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(a->foot_score, SCR_W - 18 - 80, FOOT_Y + 4);
}

/* --------------------------------------------------------------------------
 * Panels: pause, won, leaked
 * -------------------------------------------------------------------------- */

enum { ACT_RESUME = 1, ACT_RETRY, ACT_LEVELS, ACT_NEXT };

static void cb_ov(lv_event_t *e)
{
    cn_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    int act = 0;
    for (int i = 0; i < 3; i++) {
        if (t == a->ov_btn[i]) act = a->ov_act[i];
    }
    cn_snd(CN_SND_CLICK);
    const cn_level_t *lv = &s_game.lv;
    switch (act) {
    case ACT_RESUME:
        show_overlay(a, OV_NONE);
        break;
    case ACT_RETRY:
        restart(a);
        break;
    case ACT_LEVELS:
        show_overlay(a, OV_NONE);
        show_levels(a, lv->world);
        break;
    case ACT_NEXT:
        if (lv->level + 1 < CN_LEVELS) {
            start_level(a, lv->mode, lv->diff, lv->world, lv->level + 1);
        } else if (lv->world + 1 < CN_WORLDS && world_open(lv->mode, lv->world + 1)) {
            s_prog.world = (uint8_t)(lv->world + 1);
            prog_save();
            start_level(a, lv->mode, lv->diff, lv->world + 1, 0);
        } else {
            show_overlay(a, OV_NONE);
            show_page(a, PG_HOME);
        }
        break;
    default:
        break;
    }
}

#define OV_W    304
#define OV_H    318

static void build_overlay(cn_app_t *a)
{
    a->ov = plain(a->root);
    lv_obj_set_size(a->ov, SCR_W, SCR_H - HDR_H);
    lv_obj_set_pos(a->ov, 0, HDR_H);
    lv_obj_set_style_bg_color(a->ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->ov, LV_OPA_60, 0);
    lv_obj_add_flag(a->ov, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);

    a->ov_card = plain(a->ov);
    lv_obj_set_size(a->ov_card, OV_W, OV_H);
    lv_obj_set_pos(a->ov_card, (SCR_W - OV_W) / 2, 6);
    lv_obj_set_style_bg_color(a->ov_card, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_bg_opa(a->ov_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(a->ov_card, 24, 0);
    lv_obj_set_style_border_width(a->ov_card, 2, 0);
    lv_obj_add_flag(a->ov_card, LV_OBJ_FLAG_CLICKABLE);

    a->ov_title = label(a->ov_card, aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(a->ov_title, OV_W - 20);
    lv_obj_set_style_text_align(a->ov_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(a->ov_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(a->ov_title, 10, 12);

    for (int k = 0; k < 3; k++) {
        a->ov_star[k] = lv_image_create(a->ov_card);
        lv_obj_remove_flag(a->ov_star[k], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(a->ov_star[k], OV_W / 2 - STAR_B / 2 + (k - 1) * (STAR_B + 10), k == 1 ? 48 : 54);
    }

    a->ov_text = label(a->ov_card, aos_font_small, AOS_C_TEXT);
    lv_obj_set_width(a->ov_text, OV_W - 24);
    lv_obj_set_style_text_align(a->ov_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(a->ov_text, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(a->ov_text, 12, 104);

    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = button(a->ov_card, OV_W - 40, 44, C_BTN, cb_ov, a);
        lv_obj_set_style_radius(b, 22, 0);
        lv_obj_set_pos(b, 20, OV_H - 3 * 52 - 8 + i * 52);
        a->ov_btn[i] = b;
        a->ov_btn_lbl[i] = label(b, aos_font_body, AOS_C_TEXT);
        lv_obj_center(a->ov_btn_lbl[i]);
    }
}

static void ov_button(cn_app_t *a, int i, const char *txt, int act, uint32_t bg, bool dark_text)
{
    a->ov_act[i] = act;
    set_hidden(a->ov_btn[i], act == 0);
    if (!act) return;
    /* with two buttons they sit where the last two of three would */
    int shown = a->ov_kind == OV_LOSE ? 2 : 3;
    lv_obj_set_y(a->ov_btn[i], OV_H - 3 * 52 - 8 + (i + 3 - shown) * 52);
    lv_label_set_text(a->ov_btn_lbl[i], txt);
    lv_obj_set_style_bg_color(a->ov_btn[i], lv_color_hex(bg), 0);
    lv_obj_set_style_text_color(a->ov_btn_lbl[i], dark_text ? lv_color_hex(0x000000) : AOS_C_TEXT, 0);
}

static void set_keep_awake(cn_app_t *a, bool on)
{
    if (on) a->self->desc.flags |= AOS_APP_FLAG_KEEP_AWAKE;
    else a->self->desc.flags &= ~AOS_APP_FLAG_KEEP_AWAKE;
}

static void show_overlay(cn_app_t *a, int kind)
{
    a->ov_kind = kind;
    set_hidden(a->ov, kind == OV_NONE);
    set_keep_awake(a, a->page == PG_PLAY && kind == OV_NONE);
    a->last_ms = lv_tick_get();
    if (kind == OV_NONE) return;
    lv_obj_move_foreground(a->ov);
    const cn_game_t *g = &s_game;
    const cn_level_t *lv = &g->lv;
    const cn_world_t *wd = cn_world(lv->world);
    lv_obj_set_style_border_color(a->ov_card, lv_color_hex(wd->c_mid), 0);
    bool stars = kind == OV_WIN;
    for (int k = 0; k < 3; k++) {
        set_hidden(a->ov_star[k], !stars);
        if (stars) lv_image_set_src(a->ov_star[k], &a->star[k < g->stars ? 1 : 0]);
    }
    lv_obj_set_y(a->ov_text, stars ? 108 : 58);
    char buf[160];
    switch (kind) {
    case OV_PAUSE:
        lv_label_set_text(a->ov_title, _("Pausa"));
        lv_obj_set_style_text_color(a->ov_title, AOS_C_TEXT, 0);
        snprintf(buf, sizeof buf, "%s · %s %d\n%s · %s", _(wd->place), _("nivel"), lv->level + 1,
                 mode_name(lv->mode), diff_name(lv->diff));
        lv_label_set_text(a->ov_text, buf);
        ov_button(a, 0, _("Seguir"), ACT_RESUME, 0x30D158, true);
        ov_button(a, 1, _("Otra vez"), ACT_RETRY, C_BTN, false);
        ov_button(a, 2, _("Niveles"), ACT_LEVELS, C_BTN, false);
        break;
    case OV_WIN: {
        lv_label_set_text(a->ov_title, _("¡Llegó al desagüe!"));
        lv_obj_set_style_text_color(a->ov_title, lv_color_hex(C_GOLD), 0);
        uint32_t best = s_prog.best[lv->mode][lv->diff][lv->world][lv->level];
        snprintf(buf, sizeof buf, "%s: %d   ·   %s: %u\n%s: %d   ·   %s: %d", _("Puntos"), g->score,
                 _("Récord"), (unsigned)best, lv->mode == CN_MODE_ROTATE ? _("Giros") : _("Piezas"), g->moves,
                 _("Caños llenos"), g->filled);
        lv_label_set_text(a->ov_text, buf);
        bool last = lv->level + 1 >= CN_LEVELS &&
                    !(lv->world + 1 < CN_WORLDS && world_open(lv->mode, lv->world + 1));
        ov_button(a, 0, last ? _("Menú") : _("Siguiente"), ACT_NEXT, 0x30D158, true);
        ov_button(a, 1, _("Otra vez"), ACT_RETRY, C_BTN, false);
        ov_button(a, 2, _("Niveles"), ACT_LEVELS, C_BTN, false);
        break;
    }
    default:
        lv_label_set_text(a->ov_title, _("¡Fuga!"));
        lv_obj_set_style_text_color(a->ov_title, AOS_C_RED, 0);
        snprintf(buf, sizeof buf, "%s\n%s: %d", _(wd->leak), _("Caños llenos"), g->filled);
        lv_label_set_text(a->ov_text, buf);
        ov_button(a, 0, _("Otra vez"), ACT_RETRY, 0x0A84FF, false);
        ov_button(a, 1, _("Niveles"), ACT_LEVELS, C_BTN, false);
        ov_button(a, 2, NULL, 0, 0, false);
        break;
    }
}

/* --------------------------------------------------------------------------
 * Pages and levels
 * -------------------------------------------------------------------------- */

static void show_page(cn_app_t *a, int page)
{
    a->page = page;
    set_hidden(a->pg_home, page != PG_HOME);
    set_hidden(a->pg_levels, page != PG_LEVELS);
    set_hidden(a->pg_play, page != PG_PLAY);
    if (page != PG_PLAY) {
        set_hidden(a->ov, true);
        a->ov_kind = OV_NONE;
        cn_snd_flow(0, 0);
    }
    if (page == PG_HOME) refresh_home(a);
    if (page == PG_LEVELS) refresh_levels(a);
    set_keep_awake(a, page == PG_PLAY && a->ov_kind == OV_NONE);
}

static void start_level(cn_app_t *a, int mode, int diff, int world, int level)
{
    cn_game_start(&s_game, mode, diff, world, level);
    memset(a->turn, 0, sizeof a->turn);
    memset(a->drop, 0, sizeof a->drop);
    memset(a->dirty, 0, sizeof a->dirty);
    a->spill_on = false;
    a->phase_px = 0;
    a->t = 0;
    a->stride = 1;
    a->last_score = a->last_secs = a->last_phase = a->last_moves = -1;
    show_overlay(a, OV_NONE);
    show_page(a, PG_PLAY);

    const cn_level_t *lv = &s_game.lv;
    bool fill = lv->mode == CN_MODE_FILL;
    set_hidden(a->rot_bar, fill);
    set_hidden(a->fill_bar, !fill);
    a->sel_type = -1;
    if (fill) {
        for (int i = 0; i < CN_TYPES && a->sel_type < 0; i++) {
            if (lv->tray[i]) a->sel_type = i;
        }
    }
    const cn_world_t *wd = cn_world(lv->world);
    lv_label_set_text_fmt(a->hud_title, "%s · %d", _(wd->place), lv->level + 1);
    lv_label_set_text_fmt(a->hud_sub, "%s · %s · %s", _(wd->fluid), mode_name(lv->mode), diff_name(lv->diff));
    lv_obj_set_style_text_color(a->hud_sub, lv_color_hex(wd->c_light), 0);
    lv_obj_set_style_bg_color(a->pg_play, lv_color_hex(0x000000), 0);

    /* the board is made a couple of frames later, after "Armando la planta"
     * is on screen: on the watch a new plant takes a while */
    bool same = a->draw_ok && a->draw.world == lv->world && a->draw.cols == lv->cols &&
                a->draw.rows == lv->rows;
    a->setup_wait = same ? 1 : 3;
    set_hidden(a->loading, same);
    set_hidden(a->canvas, !same);
    update_hud(a, true);
}

/* the frame after setup_wait runs out */
static void finish_setup(cn_app_t *a)
{
    if (!setup_board(a)) {
        aos_ui_toast(_("No hay memoria para el tablero"), 2000);
        show_page(a, PG_LEVELS);
        return;
    }
    if (s_game.lv.mode == CN_MODE_FILL) make_tray_icons(a);
    refresh_tray(a);
    set_hidden(a->loading, true);
    set_hidden(a->canvas, false);
    if (env_on("CANOS_SOLVE")) {
        cn_game_solve(&s_game);
        refresh_tray(a);
        const char *v = getenv("CANOS_SOLVE");
        if (v[0] == '2') cn_game_open(&s_game);
    }
    if (env_on("CANOS_LEAK")) cn_game_open(&s_game);
    render(a, true);
    update_hud(a, true);
    a->last_ms = lv_tick_get();
    const cn_level_t *lv = &s_game.lv;
    aos_hal_log("canos", "level %d-%d mode %d diff %d: %dx%d, cell %d px, path %d, board %d KB",
                lv->world + 1, lv->level + 1, lv->mode, lv->diff, lv->cols, lv->rows, a->C, lv->path_len,
                (a->draw.W * a->draw.H * 7) / 1024);
}

static void level_won(cn_app_t *a)
{
    const cn_level_t *lv = &s_game.lv;
    uint8_t *st = &s_prog.stars[lv->mode][lv->diff][lv->world][lv->level];
    if (s_game.stars > *st) *st = (uint8_t)s_game.stars;
    uint32_t *best = &s_prog.best[lv->mode][lv->diff][lv->world][lv->level];
    if ((uint32_t)s_game.score > *best) *best = (uint32_t)s_game.score;
    prog_save();
    cn_snd(CN_SND_WIN);
    show_overlay(a, OV_WIN);
}

/* --------------------------------------------------------------------------
 * The frame
 * -------------------------------------------------------------------------- */

static void leak_start(cn_app_t *a)
{
    const cn_game_t *g = &s_game;
    int c = g->leak_c, r = g->leak_r, dir = g->leak_dir & 3;
    static const int DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };
    float x = ((float)c + 0.5f + 0.5f * (float)DX[dir]) * (float)a->C;
    float y = ((float)r + 0.5f + 0.5f * (float)DY[dir]) * (float)a->C;
    int nc = c + DX[dir], nr = r + DY[dir];
    bool edge = nc < 0 || nr < 0 || nc >= g->lv.cols || nr >= g->lv.rows;
    cn_draw_spill_clear(&a->draw);
    cn_draw_spill_start(&a->draw, x, y, dir, edge);
    a->spill_on = true;
}

static void frame_cb(lv_timer_t *timer)
{
    cn_app_t *a = lv_timer_get_user_data(timer);
    uint32_t now = lv_tick_get();
    float dt = (float)(now - a->last_ms) / 1000.0f;
    a->last_ms = now;
    if (dt > 0.1f) dt = 0.1f;

    if (a->page == PG_HOME) home_previews(a);
    if (a->page != PG_PLAY) {
        cn_snd_tick();
        return;
    }
    if (a->setup_wait > 0) {
        if (--a->setup_wait == 0) finish_setup(a);
        cn_snd_tick();
        return;
    }
    if (!a->draw_ok) return;
    bool running = a->ov_kind == OV_NONE && !a->hidden;
    cn_game_t *g = &s_game;
    const cn_world_t *wd = cn_world(g->lv.world);

    if (running) {
        a->t += dt;
        uint32_t ev = cn_game_step(g, dt);
        if (ev & CN_EV_OPEN) {
            cn_snd(CN_SND_VALVE);
            if (g->auto_opened) aos_ui_toast(_("¡Se abrió la llave!"), 1400);
        }
        if (ev & CN_EV_FLOW) cn_snd(CN_SND_GUSH);
        if ((ev & CN_EV_SECOND) && g->countdown <= 5.0f) cn_snd(CN_SND_TICK);
        if (ev & CN_EV_CROSS2) cn_snd(CN_SND_CROSS);
        if (ev & CN_EV_LEAK) {
            cn_snd(CN_SND_LEAK);
            leak_start(a);
        }
        if (ev & CN_EV_DRAIN) cn_snd(CN_SND_DRAIN);
        if (ev & CN_EV_WON) level_won(a);
        if (ev & CN_EV_LOST) {
            cn_snd(CN_SND_LOSE);
            show_overlay(a, OV_LOSE);
        }
        if (flowing()) {
            float sp = (g->phase == CN_PH_FLOW ? g->speed : cn_game_base_speed(g)) * (float)a->C;
            a->phase_px += sp * dt;
        }
        for (int r = 0; r < g->lv.rows; r++) {
            for (int c = 0; c < g->lv.cols; c++) {
                if (a->turn[r][c] < 0) {
                    a->turn[r][c] += dt * 900.0f;
                    if (a->turn[r][c] >= 0) {
                        a->turn[r][c] = 0;
                        a->dirty[r][c] = true;
                    }
                }
                if (a->drop[r][c] > 1.0f) {
                    a->drop[r][c] -= dt * 3.0f;
                    if (a->drop[r][c] <= 1.0f) {
                        a->drop[r][c] = 0;
                        a->dirty[r][c] = true;
                    }
                }
            }
        }
        float level = 0;
        if (g->phase == CN_PH_FLOW) level = g->fast ? 1.0f : 0.7f;
        else if (g->phase == CN_PH_DRAIN) level = 0.8f * (1.0f - g->end_t / 1.6f);
        else if (g->phase == CN_PH_SPILL) level = 1.0f - g->end_t / 3.2f;
        cn_snd_flow(g->lv.world, level);
    } else {
        cn_snd_flow(g->lv.world, 0);
    }
    bool lose_live = a->ov_kind == OV_LOSE && !a->hidden;
    if (a->spill_on && (running || lose_live)) {
        float flow = g->phase == CN_PH_SPILL ? 1.0f - g->end_t / 3.2f : 0;
        if (lose_live) {
            a->t += dt;
            a->phase_px += cn_game_base_speed(g) * (float)a->C * dt * 0.3f;
        }
        cn_draw_spill_step(&a->draw, dt, flow);
    }
    if (running || lose_live) render(a, false);
    if (running) update_hud(a, false);
    cn_snd_tick();

    a->frames++;
    if (now - a->log_ms >= 5000) {
        if (a->frames && running && flowing()) {
            aos_hal_log("canos", "%s: %u fps, draw %u ms a frame, %u cells a frame, %u us a cell, turns of %d",
                        wd->fluid, (unsigned)(a->frames * 1000 / (now - a->log_ms)),
                        (unsigned)(a->draw_us / 1000 / a->frames), (unsigned)(a->cells / a->frames),
                        (unsigned)a->cell_us, a->stride);
        }
        a->log_ms = now;
        a->frames = a->draw_us = a->cells = 0;
    }
}

/* --------------------------------------------------------------------------
 * Development switches (getenv is always NULL on the watch):
 *
 *   CANOS_PLAY=m,d,w,l   straight into a level: mode 0/1, difficulty 0-2,
 *                        world 0-5, level 0-9
 *   CANOS_SOLVE=1        with the solution on the board; =2 also opens the valve
 *   CANOS_LEAK=1         opens the valve at once (a scrambled board leaks)
 *   CANOS_UNLOCK=1       every plant and level open
 *   CANOS_LEVELS=w       the levels page of plant w
 *
 * With any of them on, nothing is saved.
 * -------------------------------------------------------------------------- */

static void dev_switches(cn_app_t *a)
{
    static const char *const ALL[] = { "CANOS_PLAY", "CANOS_SOLVE", "CANOS_LEAK", "CANOS_UNLOCK",
                                       "CANOS_LEVELS" };
    for (size_t i = 0; i < sizeof ALL / sizeof ALL[0]; i++) {
        if (env_on(ALL[i])) s_no_save = true;
    }
    s_unlock_all = env_on("CANOS_UNLOCK");
    if (s_unlock_all) refresh_home(a);
    const char *lvs = getenv("CANOS_LEVELS");
    if (lvs && lvs[0]) {
        int w = atoi(lvs);
        show_levels(a, w < 0 ? 0 : w >= CN_WORLDS ? CN_WORLDS - 1 : w);
    }
    const char *p = getenv("CANOS_PLAY");
    if (p && p[0]) {
        int m = 0, d = 0, w = 0, l = 0;
        sscanf(p, "%d,%d,%d,%d", &m, &d, &w, &l);
        m = m < 0 || m >= CN_MODES ? 0 : m;
        d = d < 0 || d >= CN_DIFFS ? 0 : d;
        w = w < 0 || w >= CN_WORLDS ? 0 : w;
        l = l < 0 || l >= CN_LEVELS ? 0 : l;
        start_level(a, m, d, w, l);
        a->setup_wait = 1;
    }
}

/* --------------------------------------------------------------------------
 * The app's life cycle
 * -------------------------------------------------------------------------- */

static bool cn_back(aos_app_t *self, void *inst)
{
    (void)self;
    cn_app_t *a = inst;
    if (a->page == PG_PLAY) {
        if (a->setup_wait) return true;
        if (a->ov_kind == OV_PAUSE) show_overlay(a, OV_NONE);
        else if (a->ov_kind == OV_NONE && s_game.phase < CN_PH_WON) show_overlay(a, OV_PAUSE);
        else show_levels(a, s_game.lv.world);
        return true;
    }
    if (a->page == PG_LEVELS) {
        show_page(a, PG_HOME);
        return true;
    }
    return false;
}

static void cn_show(aos_app_t *self, void *inst)
{
    (void)self;
    cn_app_t *a = inst;
    a->hidden = false;
    a->last_ms = lv_tick_get();
    if (s_prog.sound) cn_snd_open();
}

static void cn_hide(aos_app_t *self, void *inst)
{
    (void)self;
    cn_app_t *a = inst;
    a->hidden = true;
    if (a->page == PG_PLAY && a->ov_kind == OV_NONE && !a->setup_wait && s_game.phase < CN_PH_DRAIN) {
        show_overlay(a, OV_PAUSE);
    }
    cn_snd_flow(0, 0);
    cn_snd_close();
}

static void free_art(cn_app_t *a)
{
    for (int n = 0; n < 4; n++) free(a->strip_data[n]);
    for (int k = 0; k < 2; k++) free(a->star_data[k]);
    free(a->mini_data);
    for (int w = 0; w < CN_WORLDS; w++) free(a->prev_buf[w]);
    for (int i = 0; i < CN_TYPES; i++) free(a->tray_buf[i]);
    if (a->draw_ok) cn_draw_free(&a->draw);
    a->draw_ok = false;
}

static void *cn_create(aos_app_t *self, lv_obj_t *root)
{
    cn_app_t *a = lv_malloc_zeroed(sizeof(cn_app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    if (!make_star_art(a)) {
        free_art(a);
        lv_free(a);
        return NULL;
    }
    prog_load();
    cn_snd_enable(s_prog.sound);
    if (s_prog.sound) cn_snd_open();

    lv_obj_set_style_bg_color(root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    build_home(a);
    build_levels(a);
    build_play(a);
    build_overlay(a);

    a->last_ms = lv_tick_get();
    a->log_ms = a->last_ms;
    a->timer = lv_timer_create(frame_cb, FRAME_MS, a);
    show_page(a, PG_HOME);
    dev_switches(a);
    return a;
}

static void cn_destroy(aos_app_t *self, void *inst)
{
    cn_app_t *a = inst;
    if (a->timer) lv_timer_delete(a->timer);
    cn_snd_flow(0, 0);
    cn_snd_close();
    self->desc.flags &= ~AOS_APP_FLAG_KEEP_AWAKE;
    /* the objects go first: they point at the buffers freed below */
    lv_obj_clean(a->root);
    free_art(a);
    lv_free(a);
}

/* The icon: the tank's wheel, a pipe out of it bending down to the drain,
 * water inside, and a drop. */
static const uint8_t CANOS_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -6, -20, 44, 22, 4, AIC_C_LIT(0xC8D2DC), 255),          /* pipe        */
    AIC_RECT(AIC_CENTER, -6, -20, 44, 8, 2, AIC_C_LIT(0x3AA0FF), 255),           /* its water   */
    AIC_ARC(AIC_CENTER, 4, 0, 62, 22, 8, 270, 360, 270, 360, 0,
            AIC_C_LIT(0xC8D2DC), 255, AIC_C_LIT(0x3AA0FF), 255),                 /* the bend    */
    AIC_RECT(AIC_CENTER, 24, 12, 22, 26, 4, AIC_C_LIT(0xC8D2DC), 255),           /* down        */
    AIC_RECT(AIC_CENTER, 24, 12, 8, 26, 2, AIC_C_LIT(0x3AA0FF), 255),
    AIC_RECT(AIC_CENTER, 24, 2, 28, 6, 2, AIC_C_LIT(0x6E7C8A), 255),             /* coupling    */
    AIC_RECT(AIC_CENTER, 8, -20, 6, 28, 2, AIC_C_LIT(0x6E7C8A), 255),            /* coupling    */
    AIC_RECT(AIC_CENTER, -26, -20, 34, 34, AIC_CIRCLE, AIC_C_LIT(0x3A4652), 255),/* tank        */
    AIC_RECT(AIC_CENTER, -26, -20, 26, 26, AIC_CIRCLE, AIC_C_LIT(0x1A78D2), 255),
    AIC_RECT(AIC_CENTER, -26, -20, 20, 4, 2, AIC_C_LIT(0xE4ECF4), 255),          /* the wheel   */
    AIC_RECT(AIC_CENTER, -26, -20, 4, 20, 2, AIC_C_LIT(0xE4ECF4), 255),
    AIC_RECT(AIC_CENTER, 24, 36, 12, 14, AIC_CIRCLE, AIC_C_LIT(0x7CCBFF), 255),  /* a drop      */
    AIC_END
};

static bool cn_init(aos_app_t *app)
{
    app->desc.id       = "demo.canos";
    app->desc.name     = "Caños";
    app->desc.icon     = "C";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x2F7DE1;
    app->desc.color_b  = 0x0A2A4E;
    app->desc.order    = 150;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;
    aos_icon_set_ops(app, CANOS_ICON, sizeof CANOS_ICON);

    app->create  = cn_create;
    app->destroy = cn_destroy;
    app->back    = cn_back;
    app->show    = cn_show;
    app->hide    = cn_hide;
    return true;
}

AOS_APP_ENTRY(cn_init);
