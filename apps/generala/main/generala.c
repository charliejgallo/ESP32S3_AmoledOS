/*
 * AmoledOS - Generala
 *
 * The five-dice game as it is played in Argentina: up to three rolls a turn,
 * the dice you keep set aside in the tray, and the sheet with the six
 * numbers, the straight, the full house, the four of a kind, the generala and
 * the double. Alone against your record, against the watch, or two to four
 * people passing the watch from hand to hand.
 *
 * You roll by shaking the watch (Dados's gesture: the jump between two IMU
 * readings), with the side button or with the button on screen.
 *
 * How it is drawn:
 *
 *   - The cloth is one RGB565 canvas over the whole screen, painted once per
 *     screen by gn_felt_draw(); the tray is sunk into it.
 *   - Each die is its own 120x140 ARGB8888 canvas (APP-GUIDE 6.4) that LVGL
 *     blends over the cloth, so moving one is lv_obj_set_pos(). gn_die_draw()
 *     paints the cube in any orientation, but never while it flies: a die in
 *     the air is an lv_image switching between 18 tumbling frames drawn once,
 *     over a shadow drawn once; its landing picture is drawn while it flies,
 *     and once all are still each is drawn again with four samples a pixel.
 *   - Everything else is plain LVGL objects, built once and refilled.
 *
 * Files: gn_rules (scoring and the machine's player), gn_dice (the dice and
 * the cloth), this one (screens, the game's flow, saving).
 */
#include "gn_dice.h"
#include "gn_rules.h"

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

#define SW          AOS_SCREEN_W
#define SH          AOS_SCREEN_H

/* a die's canvas, and where the die's centre sits in it */
#define CW          120
#define CH          140
#define CAX         52
#define CAY         68
#define DIE_S       27.0f           /* half a die, in pixels */

#define TRAY_X      14
#define TRAY_Y      266
#define TRAY_W      (SW - 28)
#define TRAY_H      80
#define TRAY_CY     305
#define SLOT_DX     66

#define BTN_Y       354
#define BTN_H       54

#define SHAKE_G         0.90f       /* Dados's numbers */
#define SHAKE_COOLDOWN  900
#define IMU_PERIOD_MS   100

#define FRAME_MS        30
#define SLIDE_MS        220

/* The throw. A die in the air is one of NTUM frames of a die tumbling,
 * drawn once when the app opens, over a soft shadow drawn once too; it lands
 * at LAND_T of its flight showing the face it was given (that picture drawn
 * while the others fly, one a frame) and slides to a stop. */
#define NTUM            18
#define FLY_W           100             /* a tumbling frame: the die alone */
#define SHD_W           72
#define SHD_H           64
#define THROW_MS        640             /* plus up to 160, so they do not land as one */
#define LAND_T          0.58f

#define MAX_PLAYERS     4
#define SAVE_KEY        "gn_game"

enum { MODE_SOLO, MODE_AI, MODE_MULTI };
enum { SC_MENU, SC_PLAYERS, SC_RULES, SC_TABLE, SC_SHEET, SC_BOARD, SC_PASS };
enum { ANIM_NONE, ANIM_ROLL, ANIM_SLIDE };
enum { AI_IDLE, AI_ROLL, AI_WAIT_ROLL, AI_THINK, AI_WAIT_KEEP, AI_SCORE, AI_DONE };

/* where free dice lie on the cloth; jittered every roll */
static const int16_t SPOT[5][2] = {
    { 74, 112 }, { 184, 104 }, { 294, 114 }, { 128, 204 }, { 240, 208 },
};

static const uint32_t PLAYER_COLOR[MAX_PLAYERS] = { 0x0A84FF, 0xFF9F0A, 0x30D158, 0xFF375F };
#define AI_COLOR    0xBF5AF2
#define GOLD        0xFFD60A

static const char *const CAT_NAME[GN_NCAT] = {
    N_("Unos"), N_("Doses"), N_("Treses"), N_("Cuatros"), N_("Cincos"), N_("Seises"),
    N_("Escalera"), N_("Full"), N_("Póker"), N_("Generala"), N_("Doble"),
};

typedef struct {
    uint32_t at;
    uint16_t f, ms;
} note_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    bool        closing;

    /* ---- pictures ---- */
    uint16_t *bg_buf;
    lv_obj_t *bg;
    int       bg_kind;                  /* 0 not drawn, 1 plain, 2 with the tray */
    uint32_t *dbuf[GN_DICE];
    lv_obj_t *dcv[GN_DICE];
    gn_box_t  dbox[GN_DICE];
    uint32_t *mini_buf[6];
    uint32_t *tum_buf[NTUM];
    lv_image_dsc_t tum_dsc[NTUM];
    int       tum_ready;                /* how many tumbling frames are drawn */
    uint32_t *shd_buf;
    lv_image_dsc_t shd_dsc;
    lv_obj_t *fly[GN_DICE], *shd[GN_DICE];

    /* ---- the dice as things on the table ---- */
    float     x[GN_DICE], y[GN_DICE], lift[GN_DICE], yaw[GN_DICE], shade[GN_DICE];
    gn_mat3_t rot[GN_DICE];
    uint8_t   anim[GN_DICE];
    uint32_t  t0[GN_DICE], dur[GN_DICE];
    float     sx[GN_DICE], sy[GN_DICE], tx[GN_DICE], ty[GN_DICE];
    float     yaw0[GN_DICE], yaw1[GN_DICE];
    uint8_t   tum0[GN_DICE];            /* its first tumbling frame */
    int8_t    tdir[GN_DICE];            /* and which way it turns */
    uint8_t   tspin[GN_DICE];           /* frames it turns through in the air */
    int8_t    tshown[GN_DICE];          /* the frame on screen now */
    bool      final_ready[GN_DICE];     /* its landing picture is drawn */
    bool      landed[GN_DICE];
    int8_t    spot[GN_DICE], slot[GN_DICE];
    bool      need_hq[GN_DICE];
    bool      rolling;
    uint8_t   bounces;                  /* landings already heard, first die */

    /* ---- the game ---- */
    bool      active, over;
    uint8_t   mode, np, cur, rolls, keep;
    bool      served;
    uint8_t   dice[GN_DICE];
    int16_t   sheet[MAX_PLAYERS][GN_NCAT];
    int8_t    servida_by;
    bool      new_best;

    /* ---- screens ---- */
    int       screen;
    lv_obj_t *lay_table, *lay_menu, *lay_players, *lay_rules, *lay_sheet, *lay_board, *lay_pass;

    lv_obj_t *t_name, *t_info, *t_hint;
    lv_obj_t *b_sheet, *b_roll, *l_sheet, *l_roll, *dot[3];
    lv_obj_t *banner;
    uint32_t  banner_until;

    lv_obj_t *m_title, *m_btn[5], *m_rec;

    lv_obj_t *s_title, *s_sub, *s_cell[GN_NCAT + 1], *s_name[GN_NCAT + 1], *s_val[GN_NCAT + 1];
    lv_obj_t *s_left, *s_right, *s_left_l, *s_right_l;
    int       s_sel;
    bool      s_scoring;

    lv_obj_t *bd_title, *bd_row[GN_NCAT + 2], *bd_lbl[GN_NCAT + 2][MAX_PLAYERS + 1];
    lv_obj_t *bd_left, *bd_right, *bd_left_l, *bd_right_l;

    lv_obj_t *p_name, *p_msg, *p_total, *p_stand;

    /* ---- timing ---- */
    uint32_t  sheet_at, end_at;
    volatile bool pending_roll;

    /* ---- the machine ---- */
    void     *ai_mem;
    gn_ai_t   ai;
    int       ai_phase;
    uint32_t  ai_at;
    int       ai_cat;

    /* ---- shaking ---- */
    uint32_t  last_imu, last_shake, last_awake;
    float     gax, gay, gaz;
    bool      imu_primed;
    bool      no_shake;                 /* GENERALA_NOSHAKE: scripted runs */
    bool      auto_play;                /* GENERALA_AUTO: the machine plays for all */
    uint8_t   speed;                    /* GENERALA_AUTO: everything this much faster */
    uint8_t   rig;                      /* GENERALA_RIG: the first roll is all this face */
    uint32_t  freeze;                   /* GENERALA_FREEZE: a throw stops this far in */

    note_t    notes[16];
    int       nnotes;

    uint32_t  rng;
} gn_t;

static gn_t G;

/* GENERALA_PROF=1 (simulator only): what a frame of the throw costs the app -
 * microseconds of its own work, pixels it repaints itself and pixels it hands
 * LVGL to blend - printed when the dice come to rest. */
#ifndef ESP_PLATFORM
#include <time.h>
static struct {
    bool     on;
    uint32_t frames;
    uint64_t us, painted, blended;
} s_prof;

static uint64_t prof_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}
#define PROF_PAINT(n)   (s_prof.painted += (uint64_t)(n))
#define PROF_BLEND(n)   (s_prof.blended += (uint64_t)(n))
#else
#define PROF_PAINT(n)   ((void)0)
#define PROF_BLEND(n)   ((void)0)
#endif

/* -------------------------------------------------------------------------- */
/* Small things                                                                */

static uint32_t rnd(void)
{
    uint32_t x = G.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    G.rng = x;
    return x;
}

static float frand(void)
{
    return (float)(rnd() & 0xFFFF) / 65535.0f;
}

static int iround(float v)
{
    return (int)floorf(v + 0.5f);
}

static void play(uint32_t delay, uint16_t f, uint16_t ms)
{
    if (G.nnotes < (int)(sizeof(G.notes) / sizeof(G.notes[0]))) {
        G.notes[G.nnotes].at = lv_tick_get() + delay;
        G.notes[G.nnotes].f  = f;
        G.notes[G.nnotes].ms = ms;
        G.nnotes++;
    }
}

static void play_due(uint32_t now)
{
    for (int i = 0; i < G.nnotes; i++) {
        if ((int32_t)(now - G.notes[i].at) >= 0) {
            aos_hal_beep(G.notes[i].f, G.notes[i].ms);
            G.notes[i] = G.notes[--G.nnotes];
            return;                     /* one a frame: they would overlap */
        }
    }
}

static void show(lv_obj_t *o, bool on)
{
    if (!o) {
        return;
    }
    if (on) {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static bool is_ai(int p)
{
    return G.mode == MODE_AI && p == 1;
}

/* Whose turn the machine plays: its own, or everyone's under GENERALA_AUTO. */
static bool bot(int p)
{
    return is_ai(p) || G.auto_play;
}

static uint32_t T(uint32_t ms)
{
    return G.speed > 1 ? ms / G.speed : ms;
}

static bool human_turn(void)
{
    return G.active && !G.over && !is_ai(G.cur);
}

static uint32_t player_color(int p)
{
    return is_ai(p) ? AI_COLOR : PLAYER_COLOR[p % MAX_PLAYERS];
}

static void player_name(int p, char *buf, size_t n)
{
    if (G.mode == MODE_SOLO || (G.mode == MODE_AI && p == 0)) {
        snprintf(buf, n, "%s", _("Vos"));
    } else if (G.mode == MODE_AI) {
        snprintf(buf, n, "%s", _("Reloj"));
    } else {
        snprintf(buf, n, _("Jugador %d"), p + 1);
    }
}

static void player_short(int p, char *buf, size_t n)
{
    if (G.mode == MODE_MULTI) {
        snprintf(buf, n, _("J%d"), p + 1);
    } else {
        player_name(p, buf, n);
    }
}

static int any_anim(void)
{
    for (int i = 0; i < GN_DICE; i++) {
        if (G.anim[i] != ANIM_NONE) {
            return 1;
        }
    }
    return 0;
}

/* -------------------------------------------------------------------------- */
/* Records and the game in progress                                            */

static int32_t rec_get(const char *key)
{
    int32_t v = 0;
    return aos_hal_pref_get_i32(key, &v) ? v : 0;
}

static void save_game(void)
{
    if (!G.active || G.over) {
        aos_hal_pref_set_str(SAVE_KEY, "");
        return;
    }
    char buf[320];
    int  n = snprintf(buf, sizeof(buf), "G1;%d;%d;%d;%d;%d;%d;%d%d%d%d%d",
                      G.mode, G.np, G.cur, G.rolls, G.served ? 1 : 0, G.keep,
                      G.dice[0], G.dice[1], G.dice[2], G.dice[3], G.dice[4]);
    for (int p = 0; p < G.np && n < (int)sizeof(buf) - 8; p++) {
        for (int c = 0; c < GN_NCAT && n < (int)sizeof(buf) - 8; c++) {
            n += snprintf(buf + n, sizeof(buf) - (size_t)n, ";%d", G.sheet[p][c]);
        }
    }
    aos_hal_pref_set_str(SAVE_KEY, buf);
}

static bool next_int(const char **pp, int *out)
{
    const char *p = *pp;
    while (*p == ';') {
        p++;
    }
    bool neg = false;
    if (*p == '-') {
        neg = true;
        p++;
    }
    if (*p < '0' || *p > '9') {
        return false;
    }
    int v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        p++;
    }
    *out = neg ? -v : v;
    *pp  = p;
    return true;
}

/* Reads the saved game into G, or false if there is none or it does not
 * hold together. */
static bool load_game(bool apply)
{
    char buf[320];
    if (!aos_hal_pref_get_str(SAVE_KEY, buf, sizeof(buf)) || strncmp(buf, "G1;", 3) != 0) {
        return false;
    }
    const char *p = buf + 3;
    int mode, np, cur, rolls, served, keep;
    if (!next_int(&p, &mode) || !next_int(&p, &np) || !next_int(&p, &cur) ||
        !next_int(&p, &rolls) || !next_int(&p, &served) || !next_int(&p, &keep)) {
        return false;
    }
    if (mode < MODE_SOLO || mode > MODE_MULTI || np < 1 || np > MAX_PLAYERS || cur < 0 ||
        cur >= np || rolls < 0 || rolls > 3 || keep < 0 || keep > 31) {
        return false;
    }
    /* the five dice are five digits in a row */
    while (*p == ';') {
        p++;
    }
    uint8_t d[GN_DICE];
    for (int i = 0; i < GN_DICE; i++) {
        if (p[i] < '1' || p[i] > '6') {
            return false;
        }
        d[i] = (uint8_t)(p[i] - '0');
    }
    p += GN_DICE;
    int16_t sheet[MAX_PLAYERS][GN_NCAT];
    for (int pl = 0; pl < np; pl++) {
        for (int c = 0; c < GN_NCAT; c++) {
            int v;
            if (!next_int(&p, &v) || v < GN_EMPTY || v > 100) {
                return false;
            }
            sheet[pl][c] = (int16_t)v;
        }
    }
    if (!apply) {
        return true;
    }
    G.mode   = (uint8_t)mode;
    G.np     = (uint8_t)np;
    G.cur    = (uint8_t)cur;
    G.rolls  = (uint8_t)rolls;
    G.served = served != 0;
    G.keep   = rolls > 0 && rolls < 3 ? (uint8_t)keep : 0;
    memcpy(G.dice, d, sizeof(d));
    memcpy(G.sheet, sheet, sizeof(sheet));
    G.active = true;
    G.over   = false;
    G.servida_by = -1;
    return true;
}

/* -------------------------------------------------------------------------- */
/* Drawing the dice                                                            */

static void die_matrix(int i)
{
    gn_mat_face_up(&G.rot[i], G.dice[i], G.yaw[i]);
}

static void die_draw(int i, int quality)
{
    gn_die_draw(G.dbuf[i], CW, CH, CAX, CAY, DIE_S, &G.rot[i], G.lift[i], quality,
                G.shade[i], 0, &G.dbox[i]);
    PROF_PAINT((G.dbox[i].x1 - G.dbox[i].x0) * (G.dbox[i].y1 - G.dbox[i].y0) * quality * quality);
    lv_obj_invalidate(G.dcv[i]);
}

static void die_place(int i)
{
    PROF_BLEND(2 * CW * CH);            /* the old place and the new */
    lv_obj_set_pos(G.dcv[i], iround(G.x[i]) - CAX, iround(G.y[i]) - CAY);
}

/* A die at rest where it is: drawn properly on a later frame. */
static void die_rest(int i)
{
    G.anim[i] = ANIM_NONE;
    G.lift[i] = 0.0f;
    die_matrix(i);
    die_place(i);
    G.need_hq[i] = true;
}

static void bg_draw(int kind)
{
    if (G.bg_kind == kind) {
        return;
    }
    G.bg_kind = kind;
    if (kind == 2) {
        gn_felt_draw(G.bg_buf, SW, SH, TRAY_X, TRAY_Y, TRAY_W, TRAY_H);
    } else {
        gn_felt_draw(G.bg_buf, SW, SH, 0, 0, 0, 0);
    }
    lv_obj_invalidate(G.bg);
}

static float slot_x(int s)
{
    return (float)(SW / 2 + (s - 2) * SLOT_DX);
}

/* -------------------------------------------------------------------------- */
/* Moving the dice                                                             */

static void slide_to(int i, float x, float y, float yaw, uint32_t delay)
{
    G.anim[i] = ANIM_SLIDE;
    G.t0[i]   = lv_tick_get() + T(delay);
    G.dur[i]  = T(SLIDE_MS);
    G.sx[i]   = G.x[i];
    G.sy[i]   = G.y[i];
    G.tx[i]   = x;
    G.ty[i]   = y;
    G.yaw0[i] = G.yaw[i];
    G.yaw1[i] = yaw;
}

static int free_spot(void)
{
    int used = 0;
    for (int i = 0; i < GN_DICE; i++) {
        if (G.spot[i] >= 0) {
            used |= 1 << G.spot[i];
        }
    }
    int start = (int)(rnd() % 5);
    for (int k = 0; k < 5; k++) {
        int s = (start + k) % 5;
        if (!(used & (1 << s))) {
            return s;
        }
    }
    return 0;
}

static int free_slot(void)
{
    int used = 0;
    for (int i = 0; i < GN_DICE; i++) {
        if (G.slot[i] >= 0) {
            used |= 1 << G.slot[i];
        }
    }
    for (int s = 0; s < 5; s++) {
        if (!(used & (1 << s))) {
            return s;
        }
    }
    return 0;
}

static void spot_pos(int s, float *x, float *y)
{
    *x = SPOT[s][0] + (frand() - 0.5f) * 20.0f;
    *y = SPOT[s][1] + (frand() - 0.5f) * 14.0f;
}

/* Into the tray or back on the cloth. */
static void set_kept(int i, bool kept, uint32_t delay)
{
    bool now = (G.keep >> i) & 1;
    if (now == kept) {
        return;
    }
    if (kept) {
        G.keep |= (uint8_t)(1 << i);
        G.spot[i] = -1;
        G.slot[i] = (int8_t)free_slot();
        slide_to(i, slot_x(G.slot[i]), TRAY_CY, 0.0f, delay);
    } else {
        G.keep &= (uint8_t)~(1 << i);
        G.slot[i] = -1;
        G.spot[i] = (int8_t)free_spot();
        float x, y;
        spot_pos(G.spot[i], &x, &y);
        slide_to(i, x, y, (frand() - 0.5f) * 1.1f, delay);
    }
    aos_hal_beep(kept ? 900 : 620, 12);
}

/* Lays the dice out as the state says, without moving them: kept ones in the
 * tray, the rest on the cloth. */
static void layout_dice(float shade)
{
    for (int i = 0; i < GN_DICE; i++) {
        G.spot[i] = -1;
        G.slot[i] = -1;
    }
    for (int i = 0; i < GN_DICE; i++) {
        if (G.keep & (1 << i)) {
            G.slot[i] = (int8_t)free_slot();
            G.x[i] = slot_x(G.slot[i]);
            G.y[i] = TRAY_CY;
            G.yaw[i] = 0.0f;
        } else {
            G.spot[i] = (int8_t)free_spot();
            spot_pos(G.spot[i], &G.x[i], &G.y[i]);
            G.yaw[i] = (frand() - 0.5f) * 1.1f;
        }
        G.shade[i] = shade;
        show(G.dcv[i], true);
        show(G.fly[i], false);
        show(G.shd[i], false);
        die_rest(i);
        die_draw(i, 1);                 /* at once, so no old picture shows */
    }
}

/* ---- the tumbling frames ---- */

/* One more of the NTUM frames of a die tumbling: the cube turned about a
 * slanted axis by 360/NTUM degrees a frame, so the last runs into the first.
 * They are drawn while the menu is up, one a frame; a throw before they are
 * all there draws the rest at once. */
static void tumble_prepare(void)
{
    if (G.tum_ready >= NTUM) {
        return;
    }
    int k = G.tum_ready++;
    gn_mat3_t base, m;
    gn_mat_face_up(&base, 1, 0.35f);
    gn_mat_turn(&m, &base, 0.62f, 0.48f, 0.62f, 6.2832f * (float)k / NTUM);
    gn_die_draw(G.tum_buf[k], FLY_W, FLY_W, FLY_W / 2.0f, FLY_W / 2.0f, DIE_S, &m, 0.0f, 2,
                1.0f, GN_DRAW_NO_SHADOW, NULL);
    PROF_PAINT(FLY_W * FLY_W * 4);
}

static void image_dsc(lv_image_dsc_t *d, uint32_t *buf, int w, int h)
{
    memset(d, 0, sizeof(*d));
    d->header.magic  = LV_IMAGE_HEADER_MAGIC;
    d->header.cf     = LV_COLOR_FORMAT_ARGB8888;
    d->header.w      = (uint32_t)w;
    d->header.h      = (uint32_t)h;
    d->header.stride = (uint32_t)w * 4;
    d->data          = (const uint8_t *)buf;
    d->data_size     = (uint32_t)(w * h * 4);
}

/* A die in the air: its tumbling frame and its shadow where they belong. */
static void fly_place(int i, int frame)
{
    if (frame != G.tshown[i]) {
        G.tshown[i] = (int8_t)frame;
        lv_image_set_src(G.fly[i], &G.tum_dsc[frame]);
    }
    float lift = G.lift[i];
    lv_obj_set_pos(G.fly[i], iround(G.x[i]) - FLY_W / 2,
                   iround(G.y[i] - lift * GN_TILT_SIN) - FLY_W / 2);
    float dx, dy;
    gn_shadow_offset(DIE_S, lift, &dx, &dy);
    lv_obj_set_pos(G.shd[i], iround(G.x[i] + dx) - SHD_W / 2, iround(G.y[i] + dy) - SHD_H / 2);
    int opa = 255 - (int)(lift * 3.5f);
    lv_obj_set_style_opa(G.shd[i], (lv_opa_t)(opa < 90 ? 90 : opa), 0);
    PROF_BLEND(2 * (FLY_W * FLY_W + SHD_W * SHD_H));
}

static void start_roll(void)
{
    while (G.tum_ready < NTUM) {
        tumble_prepare();
    }
    uint32_t now = lv_tick_get();
    int order[5] = { 0, 1, 2, 3, 4 };
    for (int k = 4; k > 0; k--) {
        int j = (int)(rnd() % (uint32_t)(k + 1));
        int t = order[k];
        order[k] = order[j];
        order[j] = t;
    }
    int n = 0;
    float throw_x = SW / 2 + (frand() - 0.5f) * 120.0f;
    for (int i = 0; i < GN_DICE; i++) {
        if (G.keep & (1 << i)) {
            continue;
        }
        G.dice[i]  = (uint8_t)(rnd() % 6 + 1);
        if (G.rig && G.rolls == 0) {
            G.dice[i] = G.rig;
        }
        G.spot[i]  = -1;
        G.shade[i] = 1.0f;
    }
    for (int i = 0; i < GN_DICE; i++) {
        if (G.keep & (1 << i)) {
            continue;
        }
        /* a spot of its own, in a shuffled order */
        int s = order[n++];
        G.spot[i] = (int8_t)s;
        float x, y;
        spot_pos(s, &x, &y);
        G.anim[i] = ANIM_ROLL;
        G.t0[i]   = now + T((uint32_t)(n * 30));
        G.dur[i]  = T(THROW_MS + (rnd() % 160));
        G.sx[i]   = throw_x + (frand() - 0.5f) * 70.0f;
        G.sy[i]   = SH + 20.0f;
        G.tx[i]   = x;
        G.ty[i]   = y;
        G.yaw[i]  = (frand() - 0.5f) * 1.2f;
        G.tum0[i]  = (uint8_t)(rnd() % NTUM);
        G.tdir[i]  = (rnd() & 1) ? 1 : -1;
        G.tspin[i] = (uint8_t)(NTUM / 2 + rnd() % NTUM);
        G.tshown[i] = -1;
        G.final_ready[i] = false;
        G.landed[i] = false;
        G.x[i] = G.sx[i];
        G.y[i] = G.sy[i];
        G.lift[i] = 40.0f;
        /* off the cloth until its turn to fly */
        show(G.dcv[i], false);
        show(G.fly[i], true);
        show(G.shd[i], true);
        fly_place(i, G.tum0[i]);
    }
    G.rolling = n > 0;
    G.bounces = 0;
    G.served  = G.rolls == 0;
    G.rolls++;
    aos_hal_beep(300, 20);
}

/* How high a thrown die is, from 0 to 1 of its flight: a fall from the hand
 * to the cloth, one bounce, and it lands at LAND_T. */
static float hop(float t, int *landing)
{
    *landing = t < 0.32f ? 0 : (t < LAND_T ? 1 : 2);
    if (t < 0.32f) {
        float u = t / 0.32f;
        return 40.0f * (1.0f - u * u);
    }
    if (t < LAND_T) {
        float u = (t - 0.32f) / (LAND_T - 0.32f);
        return 4.0f * 10.0f * u * (1.0f - u);
    }
    return 0.0f;
}

/* The picture a thrown die will land with: its face up, turned as it will
 * rest. Drawn while it flies (it is hidden then), with one sample a pixel;
 * the four-sample one comes when everything has stopped. */
static void die_final(int i)
{
    G.lift[i] = 0.0f;
    die_matrix(i);
    die_draw(i, 1);
    G.final_ready[i] = true;
}

static void step_die(int i, uint32_t now)
{
    if ((int32_t)(now - G.t0[i]) < 0) {
        return;
    }
    if (G.freeze && G.anim[i] == ANIM_ROLL && now - G.t0[i] > G.freeze) {
        now = G.t0[i] + G.freeze;
    }
    float t = (float)(now - G.t0[i]) / (float)G.dur[i];
    if (t > 1.0f) {
        t = 1.0f;
    }
    if (G.anim[i] == ANIM_SLIDE) {
        /* no redrawing on the way: the picture moves, with a little hop */
        float e = t * t * (3.0f - 2.0f * t);
        G.x[i] = G.sx[i] + (G.tx[i] - G.sx[i]) * e;
        G.y[i] = G.sy[i] + (G.ty[i] - G.sy[i]) * e;
        float hop_px = 10.0f * sinf(t * 3.1416f);
        lv_obj_set_pos(G.dcv[i], iround(G.x[i]) - CAX, iround(G.y[i] - hop_px) - CAY);
        PROF_BLEND(2 * CW * CH);
        if (t >= 1.0f) {
            G.yaw[i] = G.yaw1[i];       /* it settles straight in the tray, turned on the cloth */
            die_rest(i);
            die_draw(i, 1);
        }
        return;
    }

    /* the throw: fast out of the hand, braking at the end */
    float u = 1.0f - t;
    float e = 1.0f - u * u * u;
    G.x[i] = G.sx[i] + (G.tx[i] - G.sx[i]) * e;
    G.y[i] = G.sy[i] + (G.ty[i] - G.sy[i]) * e;
    int landing;
    G.lift[i] = hop(t, &landing);
    if (landing > G.bounces) {
        G.bounces = (uint8_t)landing;   /* the clack on the cloth, for the first die */
        aos_hal_beep(landing == 1 ? 160 : 140, landing == 1 ? 18 : 10);
    }
    if (!G.landed[i] && t < LAND_T) {
        /* tumbling: through its frames, slowing with the flight */
        float k = e / (1.0f - (1.0f - LAND_T) * (1.0f - LAND_T) * (1.0f - LAND_T));
        int frame = ((int)G.tum0[i] + G.tdir[i] * (int)(k * G.tspin[i]) + NTUM * 4) % NTUM;
        fly_place(i, frame);
        return;
    }
    if (!G.landed[i]) {
        G.landed[i] = true;
        if (!G.final_ready[i]) {
            die_final(i);
        }
        show(G.fly[i], false);
        show(G.shd[i], false);
        show(G.dcv[i], true);
    }
    if (t >= 1.0f) {
        G.x[i] = G.tx[i];
        G.y[i] = G.ty[i];
        G.anim[i]  = ANIM_NONE;
        G.lift[i]  = 0.0f;
        G.need_hq[i] = true;
    }
    die_place(i);
}

/* -------------------------------------------------------------------------- */
/* The table's labels                                                          */

static void banner_say(const char *text, uint32_t ms, uint32_t color)
{
    lv_label_set_text(G.banner, text);
    lv_obj_set_style_text_color(G.banner, lv_color_hex(color), 0);
    show(G.banner, true);
    G.banner_until = lv_tick_get() + ms;
}

static void refresh_table(void)
{
    char name[40], buf[96];
    player_name(G.cur, name, sizeof(name));
    lv_label_set_text(G.t_name, name);
    lv_obj_set_style_text_color(G.t_name, lv_color_hex(player_color(G.cur)), 0);

    int turn = gn_sheet_filled(G.sheet[G.cur]) + 1;
    snprintf(buf, sizeof(buf), _("turno %d de %d  ·  %d puntos"), turn, GN_NCAT,
             gn_sheet_total(G.sheet[G.cur]));
    lv_label_set_text(G.t_info, buf);

    /* three dots on the button: the rolls left */
    for (int i = 0; i < 3; i++) {
        lv_obj_set_style_bg_opa(G.dot[i], i < 3 - G.rolls ? LV_OPA_COVER : LV_OPA_20, 0);
    }

    bool human = human_turn();
    bool can_roll = human && G.rolls < 3 && G.keep != 0x1F;
    bool to_score = G.rolls >= 3 || G.keep == 0x1F;
    /* TIRAR shares the button with the dots; ANOTAR has it to itself */
    lv_label_set_text(G.l_roll, to_score ? _("ANOTAR") : _("TIRAR"));
    lv_obj_set_width(G.l_roll, to_score ? SW - 16 - 148 - 20 : 140);
    lv_obj_set_style_text_align(G.l_roll, to_score ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_align(G.l_roll, to_score ? LV_ALIGN_CENTER : LV_ALIGN_LEFT_MID, to_score ? 0 : 10, 0);
    for (int i = 0; i < 3; i++) {
        show(G.dot[i], !to_score);
    }
    lv_obj_set_style_bg_opa(G.b_roll, human ? LV_OPA_COVER : LV_OPA_30, 0);
    lv_obj_set_style_bg_opa(G.b_sheet, human ? LV_OPA_COVER : LV_OPA_30, 0);
    lv_label_set_text(G.l_sheet, G.rolls > 0 && human ? _("Anotar") : _("Planilla"));

    const char *hint;
    if (!human) {
        hint = _("juega el reloj...");
    } else if (G.rolls == 0) {
        hint = _("agitá el reloj o tocá TIRAR");
    } else if (can_roll) {
        hint = _("tocá un dado para guardarlo");
    } else {
        hint = _("elegí dónde anotar");
    }
    lv_label_set_text(G.t_hint, hint);
}

/* -------------------------------------------------------------------------- */
/* Screens                                                                     */

static void open_screen(int sc);
static void refresh_sheet(void);
static void refresh_board(void);
static void turn_begin(void);
static void refresh_menu(void);

static void place_menu_dice(void)
{
    static const int16_t DECO[5][2] = { { 62, 118 }, { 123, 110 }, { 184, 106 }, { 245, 110 }, { 306, 118 } };
    /* a generala of fives; G.dice is the game's and stays as it is */
    for (int i = 0; i < GN_DICE; i++) {
        G.anim[i]  = ANIM_NONE;
        G.x[i]     = DECO[i][0];
        G.y[i]     = DECO[i][1];
        G.yaw[i]   = (i - 2) * 0.16f;
        G.lift[i]  = 0.0f;
        G.shade[i] = 1.0f;
        gn_mat_face_up(&G.rot[i], 5, G.yaw[i]);
        die_place(i);
        G.need_hq[i] = true;
    }
}

static void open_screen(int sc)
{
    G.screen = sc;
    show(G.lay_menu, sc == SC_MENU);
    show(G.lay_players, sc == SC_PLAYERS);
    show(G.lay_rules, sc == SC_RULES);
    show(G.lay_table, sc == SC_TABLE);
    show(G.lay_sheet, sc == SC_SHEET);
    show(G.lay_board, sc == SC_BOARD);
    show(G.lay_pass, sc == SC_PASS);
    if (sc != SC_TABLE) {
        show(G.banner, false);
    }
    bool dice = sc == SC_MENU || sc == SC_TABLE;
    for (int i = 0; i < GN_DICE; i++) {
        bool flying = sc == SC_TABLE && G.anim[i] == ANIM_ROLL && !G.landed[i];
        show(G.dcv[i], dice && !flying);
        show(G.fly[i], flying);
        show(G.shd[i], flying);
    }
    if (sc == SC_MENU) {
        /* the game in progress is on the card; Continue reads it back */
        if (G.active && !G.over) {
            save_game();
        }
        G.active   = false;
        G.rolling  = false;
        G.ai_phase = AI_IDLE;
        G.end_at   = 0;
        G.sheet_at = 0;
        bg_draw(1);
        place_menu_dice();
        refresh_menu();
    } else if (sc == SC_TABLE) {
        bg_draw(2);
        refresh_table();
    } else if (sc == SC_SHEET) {
        refresh_sheet();
    } else if (sc == SC_BOARD) {
        refresh_board();
    }
}

/* ---- menu ---- */

static void refresh_menu(void)
{
    bool cont = load_game(false);
    show(G.m_btn[0], cont);
    int32_t y = cont ? 184 : 198;
    if (cont) {
        lv_obj_set_y(G.m_btn[0], y);
        y += 62;
    }
    lv_obj_set_y(G.m_btn[1], y);
    lv_obj_set_y(G.m_btn[2], y);
    lv_obj_set_y(G.m_btn[3], y + 62);
    lv_obj_set_y(G.m_btn[4], y + 62);
    lv_obj_set_y(G.m_rec, y + 132);

    char buf[160];
    int  n = 0;
    int32_t best = rec_get("gn_best"), w = rec_get("gn_aiw"), l = rec_get("gn_ail"),
            d = rec_get("gn_aid"), sv = rec_get("gn_serv");
    if (best > 0) {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, _("récord solo: %d"), (int)best);
    } else {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "%s", _("sin récord todavía"));
    }
    if (w + l + d > 0) {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "\n");
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, _("contra el reloj: %d ganadas, %d perdidas"),
                      (int)w, (int)l);
    }
    if (sv > 0 && n < (int)sizeof(buf) - 40) {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "\n");
        snprintf(buf + n, sizeof(buf) - (size_t)n, _("generalas servidas: %d"), (int)sv);
    }
    lv_label_set_text(G.m_rec, buf);
}

static void game_new(int mode, int np)
{
    memset(G.sheet, 0xFF, sizeof(G.sheet));         /* GN_EMPTY everywhere */
    G.mode   = (uint8_t)mode;
    G.np     = (uint8_t)np;
    G.cur    = 0;
    G.active = true;
    G.over   = false;
    G.servida_by = -1;
    G.new_best = false;
    for (int i = 0; i < GN_DICE; i++) {
        G.dice[i] = (uint8_t)(i + 1);
    }
    G.keep = 0;
    turn_begin();
}

/* ---- the turn ---- */

static void after_turn_shown(void)
{
    if (bot(G.cur)) {
        G.ai_phase = AI_ROLL;
        G.ai_at    = lv_tick_get() + T(900);
    } else if (G.mode == MODE_AI) {
        banner_say(_("Te toca"), 1000, player_color(G.cur));
    }
}

static void turn_begin(void)
{
    G.rolls  = 0;
    G.keep   = 0;
    G.served = false;
    G.ai_phase = AI_IDLE;
    G.sheet_at = 0;
    layout_dice(0.86f);
    save_game();
    if (G.mode == MODE_MULTI) {
        char name[40], buf[80];
        player_name(G.cur, name, sizeof(name));
        lv_label_set_text(G.p_name, name);
        lv_obj_set_style_text_color(G.p_name, lv_color_hex(player_color(G.cur)), 0);
        snprintf(buf, sizeof(buf), _("turno %d de %d  ·  %d puntos"),
                 gn_sheet_filled(G.sheet[G.cur]) + 1, GN_NCAT, gn_sheet_total(G.sheet[G.cur]));
        lv_label_set_text(G.p_total, buf);
        /* how everyone stands, for the one about to play */
        char stand[96];
        int  n = 0;
        for (int p = 0; p < G.np && n < (int)sizeof(stand) - 24; p++) {
            char sh[16];
            player_short(p, sh, sizeof(sh));
            n += snprintf(stand + n, sizeof(stand) - (size_t)n, "%s%s %d", p ? "   " : "", sh,
                          gn_sheet_total(G.sheet[p]));
        }
        lv_label_set_text(G.p_stand, stand);
        open_screen(SC_PASS);
    } else {
        open_screen(SC_TABLE);
        after_turn_shown();
    }
}

/* Resumes a saved game at its turn. */
static void game_resume(void)
{
    layout_dice(G.rolls > 0 ? 1.0f : 0.86f);
    G.ai_phase = AI_IDLE;
    G.sheet_at = 0;
    if (G.mode == MODE_MULTI && G.rolls == 0) {
        turn_begin();
        return;
    }
    open_screen(SC_TABLE);
    if (bot(G.cur)) {
        G.ai_phase = G.rolls > 0 && G.rolls < 3 ? AI_THINK : (G.rolls >= 3 ? AI_SCORE : AI_ROLL);
        G.ai_at    = lv_tick_get() + T(900);
    }
}

static void game_end(int servida)
{
    G.over = true;
    G.servida_by = (int8_t)servida;
    G.ai_phase = AI_IDLE;
    G.new_best = false;

    int best = -1;
    for (int p = 0; p < G.np; p++) {
        int t = gn_sheet_total(G.sheet[p]);
        best = t > best ? t : best;
    }
    if (servida >= 0 && !is_ai(servida)) {
        aos_hal_pref_set_i32("gn_serv", rec_get("gn_serv") + 1);
    }
    if (G.mode == MODE_SOLO && servida < 0) {
        int t = gn_sheet_total(G.sheet[0]);
        aos_hal_pref_set_i32("gn_solo", rec_get("gn_solo") + 1);
        if (t > rec_get("gn_best")) {
            aos_hal_pref_set_i32("gn_best", t);
            G.new_best = true;
        }
    } else if (G.mode == MODE_AI) {
        int me = gn_sheet_total(G.sheet[0]), it = gn_sheet_total(G.sheet[1]);
        const char *key;
        if (servida >= 0) {
            key = servida == 0 ? "gn_aiw" : "gn_ail";
        } else {
            key = me > it ? "gn_aiw" : (me < it ? "gn_ail" : "gn_aid");
        }
        aos_hal_pref_set_i32(key, rec_get(key) + 1);
    }
    aos_hal_pref_set_str(SAVE_KEY, "");
    /* a short tune: up for a win of yours, down if the watch won */
    bool lost = G.mode == MODE_AI &&
                (servida == 1 || (servida < 0 && gn_sheet_total(G.sheet[1]) > gn_sheet_total(G.sheet[0])));
    static const uint16_t UP[4] = { 523, 659, 784, 1047 }, DOWN[4] = { 523, 440, 392, 330 };
    for (int k = 0; k < 4; k++) {
        play((uint32_t)k * 140, lost ? DOWN[k] : UP[k], k == 3 ? 180 : 90);
    }
    open_screen(SC_BOARD);
}

static void do_score(int cat)
{
    if (!G.active || G.over || G.rolls == 0 || G.sheet[G.cur][cat] != GN_EMPTY) {
        return;
    }
    int pts = gn_score(cat, G.dice, G.served, G.sheet[G.cur]);
    G.sheet[G.cur][cat] = (int16_t)pts;
    aos_hal_beep(pts > 0 ? 1200 : 400, 40);

    bool full = true;
    for (int p = 0; p < G.np && full; p++) {
        full = gn_sheet_filled(G.sheet[p]) == GN_NCAT;
    }
    if (full) {
        game_end(-1);
        return;
    }
    G.cur = (uint8_t)((G.cur + 1) % G.np);
    turn_begin();
}

static void roll_done(void)
{
    G.rolling = false;
    uint32_t now = lv_tick_get();
    if (G.rolls == 1 && gn_is_generala(G.dice)) {
        banner_say(_("¡GENERALA SERVIDA!"), T(2600), GOLD);
        static const uint16_t FAN[6] = { 784, 988, 1175, 1568, 1175, 1568 };
        for (int k = 0; k < 6; k++) {
            play((uint32_t)k * 120, FAN[k], k >= 4 ? 160 : 80);
        }
        G.end_at = now + T(2600);
        G.ai_phase = AI_IDLE;
        refresh_table();
        return;
    }
    if (bot(G.cur)) {
        G.ai_phase = AI_THINK;
        G.ai_at    = now + T(800);
    } else if (G.rolls >= 3) {
        G.sheet_at = now + 700;
    }
    refresh_table();
    save_game();
}

static bool can_roll_now(void)
{
    return G.screen == SC_TABLE && human_turn() && !G.rolling && !any_anim() &&
           G.rolls < 3 && G.keep != 0x1F && G.end_at == 0;
}

static void human_roll(void)
{
    if (can_roll_now()) {
        start_roll();
        refresh_table();
    }
}

/* ---- the machine's turn ---- */

static void ai_step(uint32_t now)
{
    if (G.ai_phase == AI_IDLE || G.screen != SC_TABLE || !bot(G.cur) || G.over ||
        G.end_at) {
        return;
    }
    if ((int32_t)(now - G.ai_at) < 0) {
        return;
    }
    switch (G.ai_phase) {
    case AI_ROLL:
        start_roll();
        refresh_table();
        G.ai_phase = AI_WAIT_ROLL;
        break;
    case AI_WAIT_ROLL:
        break;                          /* roll_done() moves it on */
    case AI_THINK: {
        if (G.rolls >= 3) {
            G.ai_phase = AI_SCORE;
            break;
        }
        uint8_t mask = gn_ai_keep(&G.ai, G.dice, 3 - G.rolls, G.served, G.sheet[G.cur]);
        if (mask == 0x1F) {
            G.ai_phase = AI_SCORE;
            G.ai_at    = now + T(300);
            break;
        }
        uint32_t delay = 0;
        for (int i = 0; i < GN_DICE; i++) {
            bool want = (mask >> i) & 1;
            if (want != (bool)((G.keep >> i) & 1)) {
                set_kept(i, want, delay);
                delay += 160;
            }
        }
        G.ai_phase = AI_WAIT_KEEP;
        break;
    }
    case AI_WAIT_KEEP:
        if (!any_anim()) {
            G.ai_phase = AI_ROLL;
            G.ai_at    = now + T(500);
        }
        break;
    case AI_SCORE: {
        G.ai_cat = gn_ai_box(G.dice, G.served, G.sheet[G.cur]);
        int  pts = gn_score(G.ai_cat, G.dice, G.served, G.sheet[G.cur]);
        char buf[80];
        if (pts > 0) {
            snprintf(buf, sizeof(buf), _("El reloj anota %s: %d"), _(CAT_NAME[G.ai_cat]), pts);
        } else {
            snprintf(buf, sizeof(buf), _("El reloj tacha %s"), _(CAT_NAME[G.ai_cat]));
        }
        banner_say(buf, T(1900), AI_COLOR);
        G.ai_phase = AI_DONE;
        G.ai_at    = now + T(2000);
        break;
    }
    case AI_DONE:
        G.ai_phase = AI_IDLE;
        do_score(G.ai_cat);
        break;
    }
}

/* ---- the sheet: where to write this turn ---- */

static void refresh_sheet(void)
{
    char name[40], buf[80];
    player_name(G.cur, name, sizeof(name));
    G.s_scoring = human_turn() && G.rolls > 0 && G.end_at == 0;
    if (G.s_scoring) {
        snprintf(buf, sizeof(buf), _("%s: ¿dónde anotás?"), name);
    } else {
        snprintf(buf, sizeof(buf), _("Planilla de %s"), name);
    }
    lv_label_set_text(G.s_title, buf);
    lv_obj_set_style_text_color(G.s_title, lv_color_hex(player_color(G.cur)), 0);
    if (G.rolls > 0) {
        snprintf(buf, sizeof(buf), _("dados: %d %d %d %d %d%s"), G.dice[0], G.dice[1], G.dice[2],
                 G.dice[3], G.dice[4], G.served ? _("  (servido)") : "");
    } else {
        snprintf(buf, sizeof(buf), "%s", _("todavía no tiraste"));
    }
    lv_label_set_text(G.s_sub, buf);

    const int16_t *sh = G.sheet[G.cur];
    for (int c = 0; c < GN_NCAT; c++) {
        uint32_t bgc, namec, valc;
        char     val[16];
        if (sh[c] != GN_EMPTY) {
            bgc   = 0x0E2117;
            namec = 0x6E8B7A;
            if (sh[c] > 0) {
                snprintf(val, sizeof(val), "%d", sh[c]);
                valc = 0xFFFFFF;
            } else {
                snprintf(val, sizeof(val), "%s", "X");
                valc = 0xC0504A;
            }
        } else if (G.s_scoring) {
            int pts = gn_score(c, G.dice, G.served, sh);
            bgc   = c == G.s_sel ? 0x0A84FF : 0x1F4632;
            namec = 0xFFFFFF;
            snprintf(val, sizeof(val), "%d", pts);
            valc  = c == G.s_sel ? 0xFFFFFF : (pts > 0 ? 0x5CE08A : 0x7F8F86);
        } else {
            bgc   = 0x1A3A29;
            namec = 0xD8E6DD;
            val[0] = 0;
            valc  = 0xFFFFFF;
        }
        lv_obj_set_style_bg_color(G.s_cell[c], lv_color_hex(bgc), 0);
        lv_obj_set_style_text_color(G.s_name[c], lv_color_hex(namec), 0);
        lv_obj_set_style_text_color(G.s_val[c], lv_color_hex(valc), 0);
        lv_label_set_text(G.s_val[c], val);
    }
    snprintf(buf, sizeof(buf), "%d", gn_sheet_total(sh));
    lv_label_set_text(G.s_val[GN_NCAT], buf);

    /* the buttons under it */
    if (G.s_scoring) {
        show(G.s_left, G.rolls < 3);         /* with rolls left, the dice are still yours */
        lv_label_set_text(G.s_left_l, _("Mesa"));
        show(G.s_right, true);
        if (G.s_sel >= 0) {
            int pts = gn_score(G.s_sel, G.dice, G.served, sh);
            if (pts > 0) {
                snprintf(buf, sizeof(buf), _("Anotar %d"), pts);
            } else {
                snprintf(buf, sizeof(buf), "%s", _("Tachar"));
            }
            lv_obj_set_style_bg_color(G.s_right, pts > 0 ? AOS_C_GREEN : AOS_C_RED, 0);
            lv_obj_set_style_bg_opa(G.s_right, LV_OPA_COVER, 0);
        } else {
            snprintf(buf, sizeof(buf), "%s", _("elegí casilla"));
            lv_obj_set_style_bg_color(G.s_right, AOS_C_CARD2, 0);
        }
        lv_label_set_text(G.s_right_l, buf);
    } else {
        show(G.s_left, true);
        lv_label_set_text(G.s_left_l, _("Volver"));
        show(G.s_right, G.np > 1);
        lv_label_set_text(G.s_right_l, _("Ver todos"));
        lv_obj_set_style_bg_color(G.s_right, AOS_C_CARD2, 0);
    }
}

static void open_sheet(void)
{
    G.s_sel = -1;
    G.sheet_at = 0;
    open_screen(SC_SHEET);
}

static void sheet_cell_cb(lv_event_t *e)
{
    int c = (int)(intptr_t)lv_event_get_user_data(e);
    if (G.closing || !G.s_scoring || c >= GN_NCAT || G.sheet[G.cur][c] != GN_EMPTY) {
        return;
    }
    if (G.s_sel == c) {
        do_score(c);                    /* a second tap on the same box writes it */
        return;
    }
    G.s_sel = c;
    aos_hal_beep(1000, 10);
    refresh_sheet();
}

static void sheet_left_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing) {
        return;
    }
    open_screen(SC_TABLE);
}

static void sheet_right_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing) {
        return;
    }
    if (G.s_scoring) {
        if (G.s_sel >= 0) {
            do_score(G.s_sel);
        }
    } else if (G.np > 1) {
        open_screen(SC_BOARD);
    }
}

/* ---- the whole sheet: every player, and the end of the game ---- */

static void refresh_board(void)
{
    char buf[96];
    int  totals[MAX_PLAYERS], best = -1, nbest = 0;
    for (int p = 0; p < G.np; p++) {
        totals[p] = gn_sheet_total(G.sheet[p]);
        if (totals[p] > best) {
            best = totals[p];
            nbest = 1;
        } else if (totals[p] == best) {
            nbest++;
        }
    }
    uint32_t title_c = 0xFFFFFF;
    if (!G.over) {
        snprintf(buf, sizeof(buf), "%s", _("Planilla"));
    } else if (G.servida_by >= 0) {
        char name[40];
        player_name(G.servida_by, name, sizeof(name));
        if (G.mode == MODE_SOLO) {
            snprintf(buf, sizeof(buf), "%s", _("¡Generala servida!"));
        } else if (is_ai(G.servida_by)) {
            snprintf(buf, sizeof(buf), "%s", _("Servida del reloj"));
        } else if (G.mode == MODE_AI) {
            snprintf(buf, sizeof(buf), "%s", _("¡Ganaste con servida!"));
        } else {
            snprintf(buf, sizeof(buf), _("¡Servida! Ganó %s"), name);
        }
        title_c = GOLD;
    } else if (G.mode == MODE_SOLO) {
        if (G.new_best) {
            snprintf(buf, sizeof(buf), _("¡Récord! %d puntos"), totals[0]);
            title_c = GOLD;
        } else {
            snprintf(buf, sizeof(buf), _("Terminaste: %d puntos"), totals[0]);
        }
    } else if (nbest > 1) {
        snprintf(buf, sizeof(buf), "%s", _("¡Empate!"));
    } else {
        int w = 0;
        for (int p = 0; p < G.np; p++) {
            if (totals[p] == best) {
                w = p;
            }
        }
        if (G.mode == MODE_AI) {
            snprintf(buf, sizeof(buf), "%s", w == 0 ? _("¡Ganaste!") : _("Ganó el reloj"));
        } else {
            char name[40];
            player_name(w, name, sizeof(name));
            snprintf(buf, sizeof(buf), _("Ganó %s"), name);
        }
        title_c = player_color(w);
    }
    lv_label_set_text(G.bd_title, buf);
    lv_obj_set_style_text_color(G.bd_title, lv_color_hex(title_c), 0);

    /* columns: the box names, then one per player */
    const int32_t x0 = 14, name_w = 112, cols_w = SW - 28 - name_w;
    int32_t col_w = cols_w / G.np;
    for (int r = 0; r < GN_NCAT + 2; r++) {
        for (int p = 0; p < MAX_PLAYERS; p++) {
            lv_obj_t *l = G.bd_lbl[r][p + 1];
            if (p >= G.np) {
                show(l, false);
                continue;
            }
            show(l, true);
            lv_obj_set_x(l, x0 + name_w + p * col_w);
            lv_obj_set_width(l, col_w);
            uint32_t c = 0xFFFFFF;
            if (r == 0) {
                player_short(p, buf, sizeof(buf));
                c = player_color(p);
            } else if (r <= GN_NCAT) {
                int v = G.sheet[p][r - 1];
                if (v == GN_EMPTY) {
                    snprintf(buf, sizeof(buf), "%s", "\xC2\xB7");     /* · */
                    c = 0x56705F;
                } else if (v == 0) {
                    snprintf(buf, sizeof(buf), "%s", "X");
                    c = 0xC0504A;
                } else {
                    snprintf(buf, sizeof(buf), "%d", v);
                }
            } else {
                snprintf(buf, sizeof(buf), "%d", totals[p]);
                c = (G.over && totals[p] == best && G.servida_by < 0) ||
                    (G.over && G.servida_by == p) ? GOLD : 0xFFFFFF;
            }
            lv_label_set_text(l, buf);
            lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
        }
    }
    if (G.over) {
        lv_label_set_text(G.bd_left_l, _("Menú"));
        lv_label_set_text(G.bd_right_l, _("Otra partida"));
        show(G.bd_right, true);
    } else {
        lv_label_set_text(G.bd_left_l, _("Volver"));
        show(G.bd_right, false);
    }
}

static void board_left_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing) {
        return;
    }
    if (G.over) {
        G.active = false;
        open_screen(SC_MENU);
    } else {
        open_screen(SC_SHEET);
    }
}

static void board_right_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing || !G.over) {
        return;
    }
    game_new(G.mode, G.np);
}

/* ---- passing the watch ---- */

static void pass_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing) {
        return;
    }
    open_screen(SC_TABLE);
    after_turn_shown();
}

/* ---- the table's controls ---- */

static void table_tap_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing || G.screen != SC_TABLE || !human_turn() || G.rolls == 0 ||
        G.rolls >= 3 || G.rolling || G.end_at) {
        return;
    }
    lv_point_t pt;
    lv_indev_get_point(lv_indev_active(), &pt);
    int   best = -1;
    float bd   = 44.0f * 44.0f;
    for (int i = 0; i < GN_DICE; i++) {
        float dx = pt.x - G.x[i], dy = pt.y - G.y[i];
        float d = dx * dx + dy * dy;
        if (d < bd && G.anim[i] == ANIM_NONE) {
            bd = d;
            best = i;
        }
    }
    if (best >= 0) {
        set_kept(best, !((G.keep >> best) & 1), 0);
        refresh_table();
        save_game();
    }
}

static void roll_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing || !human_turn()) {
        return;
    }
    if (G.rolls >= 3 || G.keep == 0x1F) {
        if (!G.rolling && !any_anim()) {
            open_sheet();
        }
        return;
    }
    human_roll();
}

static void sheet_btn_cb(lv_event_t *e)
{
    (void)e;
    if (G.closing || !human_turn() || G.rolling || G.end_at) {
        return;
    }
    open_sheet();
}

/* ---- menu buttons ---- */

static void menu_cb(lv_event_t *e)
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    if (G.closing) {
        return;
    }
    switch (what) {
    case 0:
        if (load_game(true)) {
            game_resume();
        }
        break;
    case 1: game_new(MODE_SOLO, 1); break;
    case 2: game_new(MODE_AI, 2); break;
    case 3: open_screen(SC_PLAYERS); break;
    case 4: open_screen(SC_RULES); break;
    }
}

static void players_cb(lv_event_t *e)
{
    int n = (int)(intptr_t)lv_event_get_user_data(e);
    if (G.closing) {
        return;
    }
    if (n == 0) {
        open_screen(SC_MENU);
    } else {
        game_new(MODE_MULTI, n);
    }
}

static void back_to_menu_cb(lv_event_t *e)
{
    (void)e;
    if (!G.closing) {
        open_screen(SC_MENU);
    }
}

/* -------------------------------------------------------------------------- */
/* Shaking                                                                     */

static void check_shake(uint32_t now)
{
    if ((uint32_t)(now - G.last_imu) < IMU_PERIOD_MS) {
        return;
    }
    G.last_imu = now;
    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) {
        return;
    }
    if (!G.imu_primed) {
        G.gax = imu.ax;
        G.gay = imu.ay;
        G.gaz = imu.az;
        G.imu_primed = true;
        return;
    }
    float dx = imu.ax - G.gax, dy = imu.ay - G.gay, dz = imu.az - G.gaz;
    G.gax = imu.ax;
    G.gay = imu.ay;
    G.gaz = imu.az;
    if (sqrtf(dx * dx + dy * dy + dz * dz) < SHAKE_G) {
        return;
    }
    if ((uint32_t)(now - G.last_shake) < SHAKE_COOLDOWN) {
        return;
    }
    G.last_shake = now;
    human_roll();
}

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (G.closing) {
        return;
    }
    uint32_t now = lv_tick_get();
    play_due(now);
#ifndef ESP_PLATFORM
    uint64_t prof_t0 = prof_us();
    bool     prof_roll = G.rolling;
#endif

    if (G.pending_roll) {
        G.pending_roll = false;
        if (G.screen == SC_TABLE) {
            if (G.rolls >= 3 || G.keep == 0x1F) {
                if (human_turn() && !G.rolling && !any_anim()) {
                    open_sheet();
                }
            } else {
                human_roll();
            }
        } else if (G.screen == SC_PASS) {
            pass_cb(NULL);
        }
    }

    if (G.auto_play && G.screen == SC_PASS) {
        pass_cb(NULL);
    }

    bool moving = false;
    for (int i = 0; i < GN_DICE; i++) {
        if (G.anim[i] != ANIM_NONE) {
            step_die(i, now);
            moving = true;
        }
    }
    if (G.rolling && !any_anim()) {
#ifndef ESP_PLATFORM
        if (s_prof.on && s_prof.frames) {
            printf("[generala] throw: %u frames, %llu us of app work a frame, %llu px painted, "
                   "%llu px blended by LVGL\n", (unsigned)s_prof.frames,
                   (unsigned long long)(s_prof.us / s_prof.frames),
                   (unsigned long long)(s_prof.painted / s_prof.frames),
                   (unsigned long long)(s_prof.blended / s_prof.frames));
        }
        s_prof.frames = 0;
        s_prof.us = s_prof.painted = s_prof.blended = 0;
#endif
        roll_done();
    }
    /* a die in the air gets its landing picture drawn, one die a frame */
    for (int i = 0; i < GN_DICE; i++) {
        if (G.anim[i] == ANIM_ROLL && !G.final_ready[i]) {
            die_final(i);
            break;
        }
    }
    if (!moving) {
        /* the dice at rest get their four samples a pixel, one a frame; with
         * none left, the next tumbling frame */
        bool drew = false;
        for (int i = 0; i < GN_DICE && !drew; i++) {
            if (G.need_hq[i]) {
                G.need_hq[i] = false;
                die_draw(i, 2);
                drew = true;
            }
        }
        if (!drew) {
            tumble_prepare();
        }
    }

    if (G.banner_until && (int32_t)(now - G.banner_until) >= 0) {
        G.banner_until = 0;
        show(G.banner, false);
    }
    if (G.end_at && (int32_t)(now - G.end_at) >= 0) {
        int who = G.cur;
        G.end_at = 0;
        game_end(who);
        return;
    }
    if (G.sheet_at && (int32_t)(now - G.sheet_at) >= 0) {
        G.sheet_at = 0;
        if (G.screen == SC_TABLE && human_turn()) {
            open_sheet();
        }
    }
    ai_step(now);
#ifndef ESP_PLATFORM
    if (prof_roll && G.rolling) {
        s_prof.frames++;
        s_prof.us += prof_us() - prof_t0;
    }
#endif
    /* While the machine plays nobody touches the screen: keep it on through
     * its turn, the dice in the air and the cheer of a served generala. */
    if ((G.screen == SC_TABLE && G.active && !G.over && bot(G.cur)) || moving || G.end_at ||
        G.auto_play) {
        if ((uint32_t)(now - G.last_awake) > 1000) {
            G.last_awake = now;
            aos_hal_activity();
        }
    }
    if (G.screen == SC_TABLE && human_turn() && !moving && !G.no_shake) {
        check_shake(now);
    } else {
        G.imu_primed = false;
    }
}

/* -------------------------------------------------------------------------- */
/* Construction                                                                */

static lv_obj_t *layer(lv_obj_t *parent, uint32_t color, bool opaque)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SW, SH);
    lv_obj_set_pos(o, 0, 0);
    if (opaque) {
        lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    }
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int32_t x, int32_t y,
                        int32_t w, int32_t h, lv_color_t color, const lv_font_t *font,
                        lv_event_cb_t cb, void *user, lv_obj_t **out_label)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, h / 3, 0);
    lv_obj_set_style_bg_color(b, color, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    lv_obj_t *l = aos_label_boxed(b, text, font, AOS_C_TEXT, w - 8, lv_font_get_line_height(font));
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(l);
    if (out_label) {
        *out_label = l;
    }
    return b;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color,
                      int32_t x, int32_t y, int32_t w)
{
    lv_obj_t *l = aos_label_boxed(parent, s, font, lv_color_hex(color), w,
                                  lv_font_get_line_height(font));
    lv_obj_set_pos(l, x, y);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void build_table(void)
{
    lv_obj_t *t = G.lay_table = layer(G.root, 0, false);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, table_tap_cb, LV_EVENT_CLICKED, NULL);

    G.t_name = text(t, "", aos_font_title, 0xFFFFFF, 40, 8, SW - 80);
    G.t_info = text(t, "", aos_font_small, 0xBFD8C8, 30, 40, SW - 60);

    G.b_sheet = button(t, _("Planilla"), 16, BTN_Y, 124, BTN_H, lv_color_hex(0x24493A),
                       aos_font_body, sheet_btn_cb, NULL, &G.l_sheet);
    G.b_roll = button(t, _("TIRAR"), 148, BTN_Y, SW - 16 - 148, BTN_H, lv_color_hex(0xB8862B),
                      aos_font_title, roll_cb, NULL, &G.l_roll);
    lv_obj_set_width(G.l_roll, 140);
    lv_obj_set_style_text_align(G.l_roll, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_align(G.l_roll, LV_ALIGN_LEFT_MID, 10, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *d = lv_obj_create(G.b_roll);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 10, 10);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(0xFFF2D0), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_align(d, LV_ALIGN_RIGHT_MID, -10 - (2 - i) * 15, 0);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
        G.dot[i] = d;
    }

    G.t_hint = text(t, "", aos_font_small, 0xA9C7B5, 30, 414, SW - 60);
}

static void build_menu(void)
{
    lv_obj_t *m = G.lay_menu = layer(G.root, 0, false);
    G.m_title = text(m, _("Generala"), aos_font_title, GOLD, 40, 22, SW - 80);

    const lv_color_t dark = lv_color_hex(0x163A28);
    G.m_btn[0] = button(m, _("Continuar partida"), 34, 150, SW - 68, 54, lv_color_hex(0xB8862B),
                        aos_font_body, menu_cb, (void *)0, NULL);
    G.m_btn[1] = button(m, _("Solo"), 16, 212, 164, 54, dark, aos_font_body, menu_cb,
                        (void *)1, NULL);
    G.m_btn[2] = button(m, _("Contra el reloj"), 188, 212, 164, 54, dark, aos_font_body,
                        menu_cb, (void *)2, NULL);
    G.m_btn[3] = button(m, _("2 a 4 jugadores"), 16, 274, 164, 54, dark, aos_font_body,
                        menu_cb, (void *)3, NULL);
    G.m_btn[4] = button(m, _("Reglas"), 188, 274, 164, 54, dark, aos_font_body, menu_cb,
                        (void *)4, NULL);
    for (int i = 0; i < 5; i++) {
        lv_obj_set_style_border_width(G.m_btn[i], 1, 0);
        lv_obj_set_style_border_color(G.m_btn[i], lv_color_hex(0x4E8A68), 0);
    }
    G.m_rec = aos_label_boxed(m, "", aos_font_small, lv_color_hex(0xCFE3D6), SW - 60, 66);
    lv_obj_set_pos(G.m_rec, 30, 340);
    lv_label_set_long_mode(G.m_rec, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(G.m_rec, LV_OBJ_FLAG_CLICKABLE);
}

static void build_players(void)
{
    lv_obj_t *p = G.lay_players = layer(G.root, 0x0B1F15, true);
    text(p, _("¿Cuántos juegan?"), aos_font_title, 0xFFFFFF, 20, 70, SW - 40);
    text(p, _("se pasan el reloj de mano en mano"), aos_font_small, 0xA9C7B5, 20, 112, SW - 40);
    for (int n = 2; n <= 4; n++) {
        char s[4];
        snprintf(s, sizeof(s), "%d", n);
        button(p, s, 30 + (n - 2) * 106, 160, 96, 96, lv_color_hex(PLAYER_COLOR[n - 1]),
               aos_font_huge, players_cb, (void *)(intptr_t)n, NULL);
    }
    button(p, _("Volver"), 104, 330, 160, 54, AOS_C_CARD2, aos_font_body, players_cb,
           (void *)0, NULL);
}

static void build_rules(void)
{
    lv_obj_t *r = G.lay_rules = layer(G.root, 0x0B1F15, true);
    text(r, _("Reglas"), aos_font_title, GOLD, 40, 12, SW - 80);

    /* One screen: a line on how a turn goes, the points as a table, and the
     * fine print. A column that scrolls only if a language makes it longer. */
    lv_obj_t *box = lv_obj_create(r);
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, 18, 48);
    lv_obj_set_size(box, SW - 36, 314);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 1, 0);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_AUTO);

    lv_obj_t *intro = lv_label_create(box);
    lv_obj_set_width(intro, SW - 36);
    lv_label_set_long_mode(intro, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(intro, aos_font_small, 0);
    lv_obj_set_style_text_color(intro, lv_color_hex(0xCFE3D6), 0);
    lv_obj_set_style_pad_bottom(intro, 3, 0);
    lv_label_set_text(intro, _("Hasta tres tiros por turno: guardá los dados que te sirven y "
                               "tirá el resto."));

    static const struct { int8_t cat; const char *pts; } ROWS[] = {
        { -1, "" }, { GN_ESCALERA, "20" }, { GN_FULL, "30" }, { GN_POKER, "40" },
        { GN_GENERALA, "50" }, { GN_DOBLE, "100" },
    };
    for (size_t i = 0; i < sizeof(ROWS) / sizeof(ROWS[0]); i++) {
        lv_obj_t *row = lv_obj_create(box);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, SW - 36, 25);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(i % 2 ? 0x112B21 : 0x16352A), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        const char *name = ROWS[i].cat < 0 ? _("1 al 6") : _(CAT_NAME[ROWS[i].cat]);
        const char *pts  = ROWS[i].cat < 0 ? _("la suma") : ROWS[i].pts;
        lv_obj_t *l = aos_label_boxed(row, name, aos_font_body, lv_color_hex(GOLD), 120,
                                      lv_font_get_line_height(aos_font_body));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_t *v = aos_label_boxed(row, pts, aos_font_body, AOS_C_TEXT, SW - 36 - 140,
                                      lv_font_get_line_height(aos_font_body));
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, -10, 0);
    }

    lv_obj_t *fine = lv_label_create(box);
    lv_obj_set_width(fine, SW - 36);
    lv_label_set_long_mode(fine, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(fine, aos_font_small, 0);
    lv_obj_set_style_text_color(fine, lv_color_hex(0xCFE3D6), 0);
    lv_obj_set_style_pad_top(fine, 4, 0);
    lv_label_set_text(fine, _("Escalera: 1-2-3-4-5, 2-3-4-5-6 o 3-4-5-6-1. Servido (en el primer "
                              "tiro): 5 más; la generala servida gana. La doble pide la generala "
                              "anotada. Tachar una casilla la deja en 0."));

    button(r, _("Volver"), 104, 364, 160, 44, AOS_C_CARD2, aos_font_body, back_to_menu_cb,
           NULL, NULL);
}

static void build_sheet(void)
{
    lv_obj_t *s = G.lay_sheet = layer(G.root, 0x0B1F15, true);
    G.s_title = text(s, "", aos_font_body, 0xFFFFFF, 24, 10, SW - 48);
    G.s_sub   = text(s, "", aos_font_small, 0xA9C7B5, 24, 34, SW - 48);

    for (int c = 0; c <= GN_NCAT; c++) {
        int col = c < 6 ? 0 : 1, row = c < 6 ? c : c - 6;
        int32_t x = 14 + col * 174, y = 58 + row * 50, w = 166, h = 46;
        lv_obj_t *cell = lv_obj_create(s);
        lv_obj_remove_style_all(cell);
        lv_obj_set_size(cell, w, h);
        lv_obj_set_pos(cell, x, y);
        lv_obj_set_style_radius(cell, 12, 0);
        lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(cell, lv_color_hex(0x1A3A29), 0);
        lv_obj_remove_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
        G.s_cell[c] = cell;

        int32_t nx = 10;
        if (c < 6) {
            /* a small die for the numbers, drawn by the same code */
            lv_obj_t *cv = lv_canvas_create(cell);
            lv_canvas_set_buffer(cv, G.mini_buf[c], 34, 40, LV_COLOR_FORMAT_ARGB8888);
            lv_obj_set_pos(cv, 2, 3);
            lv_obj_remove_flag(cv, LV_OBJ_FLAG_CLICKABLE);
            nx = 38;
        }
        const char *name = c < GN_NCAT ? _(CAT_NAME[c]) : _("Total");
        G.s_name[c] = aos_label_boxed(cell, name, aos_font_body, AOS_C_TEXT, 96,
                                      lv_font_get_line_height(aos_font_body));
        lv_obj_set_style_text_align(G.s_name[c], LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(G.s_name[c], LV_ALIGN_LEFT_MID, nx, 0);
        lv_obj_remove_flag(G.s_name[c], LV_OBJ_FLAG_CLICKABLE);
        G.s_val[c] = aos_label_boxed(cell, "", aos_font_title, AOS_C_TEXT, 54,
                                     lv_font_get_line_height(aos_font_title));
        lv_obj_set_style_text_align(G.s_val[c], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(G.s_val[c], LV_ALIGN_RIGHT_MID, -8, 0);
        lv_obj_remove_flag(G.s_val[c], LV_OBJ_FLAG_CLICKABLE);
        if (c < GN_NCAT) {
            lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(cell, sheet_cell_cb, LV_EVENT_CLICKED, (void *)(intptr_t)c);
        } else {
            lv_obj_set_style_bg_color(cell, lv_color_hex(0x05120B), 0);
            lv_obj_set_style_text_color(G.s_name[c], lv_color_hex(GOLD), 0);
        }
    }
    G.s_left = button(s, _("Mesa"), 16, BTN_Y, 124, BTN_H, AOS_C_CARD2, aos_font_body,
                      sheet_left_cb, NULL, &G.s_left_l);
    G.s_right = button(s, "", 148, BTN_Y, SW - 16 - 148, BTN_H, AOS_C_CARD2, aos_font_body,
                       sheet_right_cb, NULL, &G.s_right_l);
}

static void build_board(void)
{
    lv_obj_t *b = G.lay_board = layer(G.root, 0x0B1F15, true);
    G.bd_title = text(b, "", aos_font_title, 0xFFFFFF, 24, 8, SW - 48);
    const int32_t x0 = 14, y0 = 44, rh = 23;
    for (int r = 0; r < GN_NCAT + 2; r++) {
        int32_t y = y0 + r * rh + (r == GN_NCAT + 1 ? 4 : 0);
        lv_obj_t *row = lv_obj_create(b);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, SW - 28, rh);
        lv_obj_set_pos(row, x0, y);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 6, 0);
        uint32_t c = r == 0 ? 0x0B1F15 : (r == GN_NCAT + 1 ? 0x05120B : (r % 2 ? 0x16352A : 0x112B21));
        lv_obj_set_style_bg_color(row, lv_color_hex(c), 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
        G.bd_row[r] = row;

        const lv_font_t *f = r == GN_NCAT + 1 ? aos_font_body : aos_font_small;
        const char *name = r == 0 ? "" : (r <= GN_NCAT ? _(CAT_NAME[r - 1]) : _("Total"));
        lv_obj_t *l = aos_label_boxed(b, name, f, lv_color_hex(r == GN_NCAT + 1 ? GOLD : 0xCFE3D6),
                                      108, rh);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(l, x0 + 8, y + (rh - lv_font_get_line_height(f)) / 2);
        lv_obj_set_height(l, lv_font_get_line_height(f));
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
        G.bd_lbl[r][0] = l;
        for (int p = 0; p < MAX_PLAYERS; p++) {
            lv_obj_t *v = aos_label_boxed(b, "", f, AOS_C_TEXT, 50, lv_font_get_line_height(f));
            lv_obj_set_y(v, y + (rh - lv_font_get_line_height(f)) / 2);
            lv_obj_remove_flag(v, LV_OBJ_FLAG_CLICKABLE);
            G.bd_lbl[r][p + 1] = v;
        }
    }
    G.bd_left = button(b, _("Volver"), 16, BTN_Y, 124, BTN_H, AOS_C_CARD2, aos_font_body,
                       board_left_cb, NULL, &G.bd_left_l);
    G.bd_right = button(b, _("Otra partida"), 148, BTN_Y, SW - 16 - 148, BTN_H,
                        lv_color_hex(0xB8862B), aos_font_body, board_right_cb, NULL,
                        &G.bd_right_l);
}

static void build_pass(void)
{
    lv_obj_t *p = G.lay_pass = layer(G.root, 0x0B1F15, true);
    text(p, _("Le toca a"), aos_font_body, 0xA9C7B5, 20, 96, SW - 40);
    G.p_name  = text(p, "", aos_font_huge, 0xFFFFFF, 10, 128, SW - 20);
    G.p_total = text(p, "", aos_font_small, 0xCFE3D6, 20, 190, SW - 40);
    G.p_msg   = text(p, _("pasale el reloj y tocá Listo"), aos_font_body, 0xFFFFFF, 10, 228, SW - 20);
    button(p, _("Listo"), 84, 290, 200, 70, lv_color_hex(0xB8862B), aos_font_title, pass_cb,
           NULL, NULL);
    G.p_stand = text(p, "", aos_font_body, 0xCFE3D6, 20, 380, SW - 40);
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    memset(&G, 0, sizeof(G));
    G.self = self;
    G.root = root;
    G.rng  = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    /* GENERALA_SEED=n: the same dice every run, for screenshots and tests */
    const char *seed = getenv("GENERALA_SEED");
    if (seed && seed[0] >= '0' && seed[0] <= '9') {
        G.rng = (uint32_t)atoi(seed) * 2654435761u | 1u;
    }
    G.servida_by = -1;
    G.s_sel = -1;

    G.bg_buf = malloc((size_t)SW * SH * 2);
    G.ai_mem = malloc(GN_AI_MEM);
    for (int i = 0; i < GN_DICE; i++) {
        G.dbuf[i] = calloc((size_t)CW * CH, 4);
    }
    for (int i = 0; i < 6; i++) {
        G.mini_buf[i] = calloc(34 * 40, 4);
    }
    for (int i = 0; i < NTUM; i++) {
        G.tum_buf[i] = calloc((size_t)FLY_W * FLY_W, 4);
    }
    G.shd_buf = malloc((size_t)SHD_W * SHD_H * 4);
    bool ok = G.bg_buf && G.ai_mem && G.shd_buf;
    for (int i = 0; i < NTUM; i++) {
        ok = ok && G.tum_buf[i];
    }
    for (int i = 0; i < GN_DICE; i++) {
        ok = ok && G.dbuf[i];
    }
    for (int i = 0; i < 6; i++) {
        ok = ok && G.mini_buf[i];
    }
    if (!ok) {
        aos_label_boxed(root, _("Sin memoria"), aos_font_body, AOS_C_RED, SW, 40);
        return &G;
    }
    gn_ai_init(&G.ai, G.ai_mem);
    gn_shadow_draw(G.shd_buf, SHD_W, SHD_H, DIE_S);
    image_dsc(&G.shd_dsc, G.shd_buf, SHD_W, SHD_H);
    for (int i = 0; i < NTUM; i++) {
        image_dsc(&G.tum_dsc[i], G.tum_buf[i], FLY_W, FLY_W);
    }
    for (int i = 0; i < 6; i++) {
        gn_mat3_t m;
        gn_mat_face_up(&m, i + 1, 0.0f);
        gn_die_draw(G.mini_buf[i], 34, 40, 15.0f, 19.0f, 10.0f, &m, 0.0f, 2, 1.0f, 0, NULL);
    }

    lv_obj_set_style_bg_color(root, lv_color_hex(0x0B1F15), 0);
    G.bg = lv_canvas_create(root);
    lv_canvas_set_buffer(G.bg, G.bg_buf, SW, SH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(G.bg, 0, 0);
    lv_obj_remove_flag(G.bg, LV_OBJ_FLAG_CLICKABLE);

    build_table();
    /* shadows under every die, then the dice at rest, then the ones in the air */
    for (int i = 0; i < GN_DICE; i++) {
        G.shd[i] = lv_image_create(root);
        lv_image_set_src(G.shd[i], &G.shd_dsc);
        lv_obj_remove_flag(G.shd[i], LV_OBJ_FLAG_CLICKABLE);
        show(G.shd[i], false);
    }
    for (int i = 0; i < GN_DICE; i++) {
        G.dcv[i] = lv_canvas_create(root);
        lv_canvas_set_buffer(G.dcv[i], G.dbuf[i], CW, CH, LV_COLOR_FORMAT_ARGB8888);
        lv_obj_remove_flag(G.dcv[i], LV_OBJ_FLAG_CLICKABLE);
        G.spot[i] = -1;
        G.slot[i] = -1;
    }
    for (int i = 0; i < GN_DICE; i++) {
        G.fly[i] = lv_image_create(root);
        lv_obj_remove_flag(G.fly[i], LV_OBJ_FLAG_CLICKABLE);
        G.tshown[i] = -1;
        show(G.fly[i], false);
    }
    G.banner = aos_label_boxed(root, "", aos_font_body, AOS_C_TEXT, SW - 40, 44);
    lv_obj_set_pos(G.banner, 20, 150);
    lv_obj_set_style_bg_color(G.banner, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(G.banner, LV_OPA_80, 0);
    lv_obj_set_style_radius(G.banner, 14, 0);
    lv_obj_set_style_pad_top(G.banner, 10, 0);
    lv_obj_remove_flag(G.banner, LV_OBJ_FLAG_CLICKABLE);
    show(G.banner, false);

    build_menu();
    build_players();
    build_rules();
    build_sheet();
    build_board();
    build_pass();

    open_screen(SC_MENU);
    /* the menu's dice drawn at once, so the first frame is not a blank cloth */
    for (int i = 0; i < GN_DICE; i++) {
        G.need_hq[i] = false;
        die_draw(i, 2);
    }

    /* In the simulator the tilt follows the mouse, and a scripted tap makes it
     * jump: GENERALA_NOSHAKE=1 keeps those jumps from rolling the dice. */
    const char *ns = getenv("GENERALA_NOSHAKE");
    G.no_shake = ns && ns[0] == '1';
#ifndef ESP_PLATFORM
    const char *pf = getenv("GENERALA_PROF");
    s_prof.on = pf && pf[0] == '1';
#endif
    /* GENERALA_AUTO=n: the machine plays every seat, n times faster */
    const char *au = getenv("GENERALA_AUTO");
    G.speed = 1;
    if (au && au[0] >= '1' && au[0] <= '9') {
        G.auto_play = true;
        G.speed     = (uint8_t)(au[0] - '0');
    }

    /* GENERALA_RIG=n: every first roll comes out all n, to see a served
     * generala without waiting for one */
    const char *rig = getenv("GENERALA_RIG");
    if (rig && rig[0] >= '1' && rig[0] <= '6') {
        G.rig = (uint8_t)(rig[0] - '0');
    }

    /* GENERALA_FREEZE=ms: every throw stops that far into its flight, to look
     * at a die in the air */
    const char *fz = getenv("GENERALA_FREEZE");
    if (fz && fz[0] >= '1' && fz[0] <= '9') {
        G.freeze = (uint32_t)atoi(fz);
    }

    /* GENERALA_DEMO=1/2/3/4 opens straight on a solo game, one against the
     * watch, or one of three or four players, for screenshots and scripted
     * runs */
    const char *demo = getenv("GENERALA_DEMO");
    if (demo && demo[0] >= '1' && demo[0] <= '4') {
        game_new(demo[0] == '1' ? MODE_SOLO : (demo[0] == '2' ? MODE_AI : MODE_MULTI),
                 demo[0] == '1' ? 1 : (demo[0] == '2' ? 2 : demo[0] - '0'));
    }

    G.last_imu   = lv_tick_get();
    G.last_shake = lv_tick_get();
    G.timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    return &G;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (G.timer) {
        lv_timer_delete(G.timer);
        G.timer = NULL;
    }
    if (G.end_at) {
        G.end_at = 0;
        game_end(G.cur);
    }
    if (G.active && !G.over) {
        save_game();
    }
    G.closing = true;
    if (self && self->root) {
        lv_obj_clean(self->root);
    }
    free(G.bg_buf);
    free(G.ai_mem);
    for (int i = 0; i < GN_DICE; i++) {
        free(G.dbuf[i]);
    }
    for (int i = 0; i < 6; i++) {
        free(G.mini_buf[i]);
    }
    for (int i = 0; i < NTUM; i++) {
        free(G.tum_buf[i]);
    }
    free(G.shd_buf);
    memset(&G, 0, sizeof(G));
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    switch (G.screen) {
    case SC_MENU:
        return false;
    case SC_SHEET:
        open_screen(G.over ? SC_MENU : SC_TABLE);
        return true;
    case SC_BOARD:
        if (G.over) {
            G.active = false;
            open_screen(SC_MENU);
        } else {
            open_screen(SC_SHEET);
        }
        return true;
    case SC_TABLE:
    case SC_PASS:
        if (G.end_at) {
            G.end_at = 0;               /* a served generala being cheered: it won */
            game_end(G.cur);
            return true;
        }
        open_screen(SC_MENU);
        return true;
    default:
        open_screen(SC_MENU);
        return true;
    }
}

/* The side button rolls (and on the pass screen, says "ready"). It runs
 * from the HAL's task: it leaves a note for the next frame. */
static bool button_cb(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (action == AOS_BUTTON_CLICK && (G.screen == SC_TABLE || G.screen == SC_PASS)) {
        G.pending_roll = true;
        return true;
    }
    return false;
}

/* Five dice, one in front, its pips in the background's colour. */
static const uint8_t GENERALA_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -14, -12, 34, 34, 8, AIC_C_TEXT, 150),
    AIC_ROT(-150),
    AIC_RECT(AIC_CENTER, 6, 4, 44, 44, 10, AIC_C_TEXT, 255),
    AIC_ROT(80),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, -11, -11, 8, 8, AIC_CIRCLE, AIC_C_LIT(0x7A1010), 255),
    AIC_RECT(AIC_CENTER, 11, -11, 8, 8, AIC_CIRCLE, AIC_C_LIT(0x7A1010), 255),
    AIC_RECT(AIC_CENTER, 0, 0, 8, 8, AIC_CIRCLE, AIC_C_LIT(0x7A1010), 255),
    AIC_RECT(AIC_CENTER, -11, 11, 8, 8, AIC_CIRCLE, AIC_C_LIT(0x7A1010), 255),
    AIC_RECT(AIC_CENTER, 11, 11, 8, 8, AIC_CIRCLE, AIC_C_LIT(0x7A1010), 255),
    AIC_OUT,
    AIC_END
};

static bool generala_init(aos_app_t *app)
{
    app->desc.id       = "demo.generala";       /* before the icon: it is keyed by id */
    app->desc.name     = "Generala";
    app->desc.icon     = LV_SYMBOL_SHUFFLE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x1E7A45;
    app->desc.color_b  = 0x0A3A20;
    app->desc.order    = 178;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;      /* the sheet needs every row */
    aos_icon_set_ops(app, GENERALA_ICON, sizeof GENERALA_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->back    = back;
    app->button  = button_cb;
    return true;
}

AOS_APP_ENTRY(generala_init);
