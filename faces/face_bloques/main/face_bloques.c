/*
 * AmoledOS - Bloques: the time built of falling blocks.
 *
 * Each digit is a 3x5 font whose every dot is 2x2 cells: a 6x10 grid of
 * cells, tiled with pieces of four squares. The tilings are worked out
 * offline (tools/gen_tilings.py -> bloques_tilings.h), four of each digit,
 * each in an order the pieces can drop in straight down through empty
 * columns, bottom up.
 *
 * When the minute turns, the digits that change come apart: their blocks
 * break loose with a soft push outwards and fall away (down, or to the low
 * side when the watch is tilted a lot), fading as they go. Then the new
 * digit's pieces fall from above the screen one after another: each comes
 * in turned and to one side, turns and slides into line above the digit,
 * and drops into its place, where it glows a moment as it locks. Changes
 * ripple from the right: the minute's units first. A tap rebuilds the whole
 * time with another tiling of each digit.
 *
 * Drawn only while something moves: a minute's change is three to five
 * seconds at up to 25 frames a second (frame_ms 40); the rest of the minute
 * frame() returns at once and nothing is drawn. With the seconds shown, a
 * row of small blocks under the date changes once a second, and only its
 * rows go to the panel. The scene is face_common.h's half resolution
 * (a cell is 6x6 there, 12x12 on the screen), drawn whole into a buffer and
 * sent through face_draw.h's fd_show(), which sends only the rows that
 * differ.
 *
 * Dimmed: the time in blocks, still, at 45 % of their colour, the date in
 * grey, no seconds; an animation under way is finished at once.
 *
 * Settings: face_bloques.cfg beside the face, key=value lines written by its
 * page in the portal (paleta, velocidad, segundos). Read when the face is
 * made, when the screen lights and every 10 s while lit.
 *
 * In the simulator (getenv is NULL on the board): BLOQUES_STEP=<ms> runs a
 * clock of its own that moves on every <ms>, from BLOQUES_START=<HHMM>
 * (0959) by BLOQUES_INC=<minutes> (1); BLOQUES_INC=0 shows every digit at
 * once, 00:00, 11:11, ... 99:99, to look at all ten, from BLOQUES_K0=<d>;
 * BLOQUES_STEPS=<n> stops after n steps. BLOQUES_LOG=1 prints every frame.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_common.h"
#include "../../common/face_draw.h"
#include "bloques_tilings.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.bloques"
#define CFG_FILE    "face_bloques.cfg"
#define STEP_MS     40              /* up to 25 frames a second, animating */

/* the layout, in the scene's half-resolution pixels */
#define CELL        6               /* a cell; 5 drawn, 1 of gap */
#define DIG_W       (BT_W * CELL)   /* 36 */
#define DIG_H       (BT_H * CELL)   /* 60 */
#define TOP         86              /* the digits' top */
static const int SLOT_X[4] = { 6, 47, 102, 143 };
#define COLON_X     87              /* the colon's two squares, 2x2 cells each */
#define DATE_Y      (2 * (TOP + DIG_H) + 34)    /* on the screen */
#define SEC_CELL    3               /* the seconds' small cells */
#define SEC_Y       184
#define NSLOT       4
#define NCELL       (BT_W * BT_H)

/* the motion, in half pixels and seconds, at normal speed */
#define FALL_V      190.0f          /* a piece's speed falling */
#define LAND_L      8.0f            /* it slows over this much before it locks */
#define SPAWN_Y     (-2.0f * CELL)  /* its centre starts above the screen */
#define STAGE_GAP   2               /* cells above the digit where it is in line */
#define SPAWN_DT    0.18f           /* between two pieces of a digit */
#define BUILD_DELAY 0.35f           /* the old digit falls first */
#define SLOT_DELAY  0.25f           /* the change ripples from the right */
#define GLOW_S      0.35f           /* a piece's glow as it locks */
#define DEB_G       520.0f          /* the falling blocks' gravity */
#define DEB_LIFE    1.1f
#define MAX_FALL    32
#define MAX_DEB     (NSLOT * NCELL + 4 * MAX_FALL)

/* -------------------------------------------------------------------------- */
/* Palettes: a colour for each kind of piece, the colon and the seconds.      */
/* -------------------------------------------------------------------------- */

enum { PAL_NEON, PAL_PASTEL, PAL_MONO, PAL_RETRO, PAL_N };

typedef struct {
    uint32_t kind[7];       /* bar, square, tee, step right, step left, hooks */
    uint32_t ink;           /* the colon and the seconds */
} pal_t;

static const pal_t PALS[PAL_N] = {
    /* neon. In every palette the bar, the hooks and the steps, which make
     * most of a digit's strokes, are far apart in hue, and no kind has the
     * colour the genre's games give that shape. */
    { { 0x4D7CFF, 0xFF4D4D, 0x2EE6A8, 0xC04DFF, 0xFF9F1C, 0xB4F000, 0xFF2E88 }, 0xE8E8F0 },
    /* pastel */
    { { 0xA8C4FF, 0xFFB3B3, 0xA8E6CF, 0xD7B8FF, 0xFFD3A5, 0xD8F0A0, 0xF7A8C8 }, 0xF0ECE6 },
    /* monochrome: greys a step apart */
    { { 0xF0F0F0, 0x9A9A9A, 0xC6C6C6, 0xB4B4B4, 0xE2E2E2, 0xA8A8A8, 0xD2D2D2 }, 0xFFFFFF },
    /* retro: the warm earth of old printed things */
    { { 0xE8B33C, 0xD9B48F, 0x8DA53F, 0xB5443B, 0x3E9A93, 0xD9643A, 0x8E5A8C }, 0xF2E6C9 },
};

typedef struct {
    int  pal;
    int  speed;             /* 0 slow, 1 normal, 2 fast */
    bool secs;
} cfg_t;

/* -------------------------------------------------------------------------- */

typedef struct {
    bool     on;
    uint8_t  slot, kind;
    uint8_t  cell[4];
    uint8_t  open[4];       /* each cell's sides joined to the piece */
    uint8_t  id;            /* its number in the digit, + 1 */
    float    ox[4], oy[4];  /* each cell's centre from the piece's, at rest */
    float    fx, fy;        /* the piece's centre in its place */
    float    t;             /* seconds since it set off */
    float    dist, stage;   /* how far it falls; where it is in line */
    float    ang0, dx0;     /* how it starts: turned, to one side */
} fall_t;

typedef struct {
    bool     on;
    uint8_t  kind;
    float    x, y, vx, vy, ang, av;
    float    age, delay;
} deb_t;

typedef struct {
    int      digit;         /* being built or standing; -1 none */
    int      var;           /* its tiling */
    int      next;          /* the next piece to drop */
    float    wait;          /* seconds to the next piece */
} slot_t;

typedef struct {
    fc_t       fc;
    lv_obj_t  *root;
    uint16_t  *work;        /* the next frame */
    bool       aod;
    cfg_t      cfg;
    char       cfg_sig[128];
    uint32_t   cfg_ms;
    fc_grav_t  grav;
    uint32_t   seed;
    slot_t     slot[NSLOT];
    uint8_t    grid[NSLOT][NCELL];      /* kind + 1, 0 empty */
    uint8_t    pid[NSLOT][NCELL];       /* which piece of the digit, + 1 */
    float      glow[NSLOT][NCELL];
    fall_t     fall[MAX_FALL];
    deb_t      deb[MAX_DEB];
    bool       busy;        /* something moves: frame() draws */
    uint32_t   last_ms;     /* the last frame drawn */
    int        shown[NSLOT];            /* the digits of the time on screen */
    int        sec;                     /* the second drawn, -1 none */
    char       date[24];
#ifdef AOS_SIM_BUILTIN
    uint32_t   demo_step, demo_t0;
    int        demo_start, demo_inc, demo_k0, demo_steps;
#endif
} bloq_t;

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *w = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (w && path && strcmp(w->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
                return;
            }
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static void cfg_read(char *txt, size_t n)
{
    char path[128];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *fp = fopen(path, "r");
    if (fp) {
        size_t got = fread(txt, 1, n - 1, fp);
        fclose(fp);
        txt[got] = '\0';
    }
}

/* 'txt' is cut into lines in place */
static void cfg_parse(char *txt, cfg_t *c)
{
    c->pal = PAL_NEON;
    c->speed = 1;
    c->secs = false;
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
            if (strcmp(k, "paleta") == 0) {
                c->pal = strcmp(v, "pastel") == 0 ? PAL_PASTEL
                       : strcmp(v, "mono") == 0   ? PAL_MONO
                       : strcmp(v, "retro") == 0  ? PAL_RETRO : PAL_NEON;
            } else if (strcmp(k, "velocidad") == 0) {
                c->speed = strcmp(v, "lenta") == 0 ? 0 : strcmp(v, "rapida") == 0 ? 2 : 1;
            } else if (strcmp(k, "segundos") == 0) {
                c->secs = atoi(v) != 0;
            }
        }
        line = next;
    }
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(bloq_t *f)
{
    char txt[128];
    cfg_read(txt, sizeof(txt));
    if (f->cfg_sig[0] && strcmp(txt[0] ? txt : "-", f->cfg_sig) == 0) {
        return false;
    }
    snprintf(f->cfg_sig, sizeof(f->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &f->cfg);
    return true;
}

static float speed_k(const bloq_t *f)
{
    static const float K[3] = { 0.65f, 1.0f, 1.5f };
    return K[f->cfg.speed];
}

/* -------------------------------------------------------------------------- */
/* Drawing a block                                                            */
/* -------------------------------------------------------------------------- */

static uint16_t kind_col(const bloq_t *f, int kind)
{
    return fc_hex(PALS[f->cfg.pal].kind[kind]);
}

/* The sides of a cell joined to a cell of the same piece: a piece is one
 * shape, the gaps and the edges only go round it. */
enum { OPEN_T = 1, OPEN_R = 2, OPEN_B = 4, OPEN_L = 8 };

/* What pixel (i, j) of a cell is, 0..5 each way: 0 nothing (the gap),
 * 1 the body, 2 the lit top and left edge, 3 the shaded bottom, 4 the
 * shaded right, 5 the glint in a piece's top left corner. The cell is 5x5
 * with a gap of one on its right and bottom, filled where it is open. */
static int shade(int i, int j, int open)
{
    if ((i == 5 && !(open & OPEN_R)) || (j == 5 && !(open & OPEN_B))) {
        return 0;
    }
    if (i == 5 && j == 5) {
        return 1;               /* open both ways: only the square has it */
    }
    if (j == 0 && !(open & OPEN_T)) {
        return 2;
    }
    if (j == 4 && !(open & OPEN_B)) {
        return 3;
    }
    if (i == 0 && !(open & OPEN_L)) {
        return 2;
    }
    if (i == 4 && !(open & OPEN_R)) {
        return 4;
    }
    if (i == 1 && j == 1 && !(open & (OPEN_T | OPEN_L))) {
        return 5;
    }
    return 1;
}

/* A cell of colour 'c' whose 5x5 body has its centre at (cx, cy), turned by
 * 'ang' round it, joined to its piece on the sides in 'open'. 'alpha'
 * 0..255 fades it, 'glow' 0..1 whitens it (a piece locking). 'flat' is the
 * dimmed look: one colour, no edges. */
static void block(uint16_t *b, float cx, float cy, float ang, int open, uint16_t c,
                  uint32_t alpha, float glow, bool flat)
{
    if (glow > 0) {
        c = fc_mix(c, 0xFFFF, (uint32_t)(glow * 170));
    }
    uint16_t col[6];
    col[0] = 0;
    col[1] = c;
    col[2] = flat ? c : fc_mix(c, 0xFFFF, 95);
    col[3] = flat ? c : fc_scale(c, 150);
    col[4] = flat ? c : fc_scale(c, 205);
    col[5] = flat ? c : fc_mix(c, 0xFFFF, 175);
    if (fabsf(ang) < 0.02f) {
        /* in line: the pixels themselves */
        int x0 = (int)floorf(cx - 2.5f + 0.5f), y0 = (int)floorf(cy - 2.5f + 0.5f);
        for (int j = 0; j < 6; j++) {
            int y = y0 + j;
            if (y < 0 || y >= FC_SH) {
                continue;
            }
            for (int i = 0; i < 6; i++) {
                int x = x0 + i, k = shade(i, j, open);
                if (!k || x < 0 || x >= FC_SW) {
                    continue;
                }
                uint16_t *p = &b[y * FC_SW + x];
                *p = alpha >= 255 ? col[k] : fc_mix(*p, col[k], alpha);
            }
        }
        return;
    }
    /* turned: each pixel of the screen taken back into the cell, its closed
     * sides soft by half a pixel, its open ones hard (the next cell of the
     * piece goes on from there) */
    float cs = cosf(ang), sn = sinf(ang);
    float rx = open & OPEN_R ? 6.0f : 5.0f, by = open & OPEN_B ? 6.0f : 5.0f;
    int x0 = LV_MAX(0, (int)(cx - 5)), x1 = LV_MIN(FC_SW - 1, (int)(cx + 5));
    int y0 = LV_MAX(0, (int)(cy - 5)), y1 = LV_MIN(FC_SH - 1, (int)(cy + 5));
    for (int y = y0; y <= y1; y++) {
        float dy = y + 0.5f - cy;
        for (int x = x0; x <= x1; x++) {
            float dx = x + 0.5f - cx;
            float lx = dx * cs + dy * sn + 2.5f, ly = -dx * sn + dy * cs + 2.5f;
            float cov = 1.0f;
            if (open & OPEN_L) {
                if (lx < 0) continue;
            } else {
                cov = LV_MIN(cov, lx + 0.5f);
            }
            if (open & OPEN_T) {
                if (ly < 0) continue;
            } else {
                cov = LV_MIN(cov, ly + 0.5f);
            }
            if (open & OPEN_R) {
                if (lx >= rx) continue;
            } else {
                cov = LV_MIN(cov, rx - lx + 0.5f);
            }
            if (open & OPEN_B) {
                if (ly >= by) continue;
            } else {
                cov = LV_MIN(cov, by - ly + 0.5f);
            }
            if (cov <= 0) {
                continue;
            }
            int i = LV_CLAMP(0, (int)lx, 5), j = LV_CLAMP(0, (int)ly, 5);
            int k = shade(LV_MIN(i, (int)rx - 1), LV_MIN(j, (int)by - 1), open);
            if (!k) {
                continue;
            }
            uint32_t a = cov >= 1 ? alpha : (uint32_t)(cov * alpha);
            uint16_t *p = &b[y * FC_SW + x];
            *p = fc_mix(*p, col[k], a);
        }
    }
}

/* Which sides of 'cells[k]' (grid indices) touch another of the four. */
static int piece_open(const uint8_t cells[4], int k)
{
    int c = cells[k], open = 0;
    for (int n = 0; n < 4; n++) {
        int d = cells[n];
        if (d == c - BT_W) open |= OPEN_T;
        if (d == c + BT_W) open |= OPEN_B;
        if (d == c - 1 && c % BT_W) open |= OPEN_L;
        if (d == c + 1 && (c + 1) % BT_W) open |= OPEN_R;
    }
    return open;
}

/* the centre of cell 'i' of slot 's' */
static float cell_cx(int s, int i)
{
    return SLOT_X[s] + (i % BT_W) * CELL + 2.5f;
}

static float cell_cy(int i)
{
    return TOP + (i / BT_W) * CELL + 2.5f;
}

/* -------------------------------------------------------------------------- */
/* The motion                                                                 */
/* -------------------------------------------------------------------------- */

/* The low side for the loose blocks: gravity in the screen's plane when
 * the screen is turned more than 30 degrees from lying flat (standing in the
 * hand, or the wrist turned), straight down the screen otherwise. */
static void deb_down(const bloq_t *f, float *gx, float *gy)
{
    float x = f->grav.x, y = f->grav.y, z = f->grav.z;
    float m = sqrtf(x * x + y * y);
    if (m < 0.2f || m * m < 0.25f * (m * m + z * z)) {
        *gx = 0;
        *gy = 1;
        return;
    }
    *gx = x / m;
    *gy = y / m;
}

static void add_debris(bloq_t *f, float x, float y, int kind, float ang, float cx, float cy)
{
    for (int i = 0; i < MAX_DEB; i++) {
        deb_t *d = &f->deb[i];
        if (d->on) {
            continue;
        }
        float dx = x - cx, dy = y - cy;
        float m = sqrtf(dx * dx + dy * dy) + 1;
        float push = 18 + 26 * fc_randf(&f->seed);
        *d = (deb_t){
            .on = true, .kind = (uint8_t)kind, .x = x, .y = y,
            .vx = dx / m * push + (fc_randf(&f->seed) - 0.5f) * 20,
            .vy = dy / m * push * 0.5f - 40 - 30 * fc_randf(&f->seed),
            .ang = ang, .av = (fc_randf(&f->seed) - 0.5f) * 9,
            /* the bottom breaks loose first */
            .delay = (BT_H * CELL - (y - TOP)) / (BT_H * CELL) * 0.18f + 0.08f * fc_randf(&f->seed),
        };
        return;
    }
}

static void fall_pos(const bloq_t *f, const fall_t *p, float *cx, float *cy, float *ang);

/* Breaks slot 's' apart: what stands and what is still falling into it. */
static void break_slot(bloq_t *f, int s)
{
    float cx = SLOT_X[s] + DIG_W / 2.0f, cy = TOP + DIG_H / 2.0f;
    for (int i = 0; i < NCELL; i++) {
        if (f->grid[s][i]) {
            add_debris(f, cell_cx(s, i), cell_cy(i), f->grid[s][i] - 1, 0, cx, cy);
            f->grid[s][i] = 0;
            f->pid[s][i] = 0;
            f->glow[s][i] = 0;
        }
    }
    for (int n = 0; n < MAX_FALL; n++) {
        fall_t *p = &f->fall[n];
        if (!p->on || p->slot != s) {
            continue;
        }
        float px, py, ang;
        fall_pos(f, p, &px, &py, &ang);
        float cs = cosf(ang), sn = sinf(ang);
        for (int k = 0; k < 4; k++) {
            add_debris(f, px + p->ox[k] * cs - p->oy[k] * sn, py + p->ox[k] * sn + p->oy[k] * cs,
                       p->kind, ang, cx, cy);
        }
        p->on = false;
    }
}

/* Where piece 'p' is now: its centre and its turn. It falls at a steady
 * speed and slows over the last LAND_L into its place; until 'stage' it
 * turns and slides into line, from then on it only drops. */
static void fall_pos(const bloq_t *f, const fall_t *p, float *cx, float *cy, float *ang)
{
    (void)f;
    float v = FALL_V, d;
    float t1 = (p->dist - LAND_L) / v;
    if (p->t < t1) {
        d = v * p->t;
    } else {
        float tau = LV_MIN(p->t - t1, 2 * LAND_L / v);
        d = p->dist - LAND_L + v * tau - v * v / (4 * LAND_L) * tau * tau;
    }
    float a = LV_CLAMP(0.0f, d / p->stage, 1.0f);
    a = a * a * (3 - 2 * a);
    *cx = p->fx + p->dx0 * (1 - a);
    *cy = p->fy - p->dist + d;
    *ang = p->ang0 * (1 - a);
}

static bool fall_done(const fall_t *p)
{
    return p->t >= (p->dist - LAND_L) / FALL_V + 2 * LAND_L / FALL_V;
}

static void spawn(bloq_t *f, int s)
{
    slot_t *sl = &f->slot[s];
    const bt_piece_t *pc = &BT_PIECES[sl->digit][sl->var][sl->next++];
    fall_t *p = NULL;
    for (int n = 0; n < MAX_FALL; n++) {
        if (!f->fall[n].on) {
            p = &f->fall[n];
            break;
        }
    }
    if (!p) {
        /* no room in the air: it is simply there */
        for (int k = 0; k < 4; k++) {
            f->grid[s][pc->cell[k]] = pc->kind + 1;
            f->pid[s][pc->cell[k]] = (uint8_t)sl->next;
        }
        return;
    }
    memset(p, 0, sizeof(*p));
    p->on = true;
    p->slot = (uint8_t)s;
    p->kind = pc->kind;
    p->id = (uint8_t)sl->next;      /* already moved on: n + 1 */
    float sx = 0, sy = 0;
    int cmin = BT_W, cmax = 0, rmax = 0;
    for (int k = 0; k < 4; k++) {
        int c = pc->cell[k];
        p->cell[k] = (uint8_t)c;
        sx += cell_cx(s, c);
        sy += cell_cy(c);
        cmin = LV_MIN(cmin, c % BT_W);
        cmax = LV_MAX(cmax, c % BT_W);
        rmax = LV_MAX(rmax, c / BT_W);
    }
    p->fx = sx / 4;
    p->fy = sy / 4;
    for (int k = 0; k < 4; k++) {
        p->open[k] = (uint8_t)piece_open(p->cell, k);
        p->ox[k] = cell_cx(s, p->cell[k]) - p->fx;
        p->oy[k] = cell_cy(p->cell[k]) - p->fy;
    }
    p->dist = p->fy - SPAWN_Y;
    /* in line once its lowest cell is STAGE_GAP cells above the digit */
    p->stage = LV_MAX(1.0f, p->dist - (rmax + 1 + STAGE_GAP) * CELL);
    /* turned a quarter or a half, either way; to one side but over its own
     * digit, so it does not cross a neighbour's pieces */
    static const float TURN[4] = { -FC_PI, -FC_PI / 2, FC_PI / 2, FC_PI };
    p->ang0 = TURN[fc_rand(&f->seed) & 3];
    int lo = -1 - cmin, hi = BT_W - cmax;   /* may hang one cell over */
    int dx = lo + (int)(fc_randf(&f->seed) * (hi - lo + 1));
    p->dx0 = (float)(LV_CLAMP(lo, dx, hi) * CELL);
}

/* Slot 's' changes to 'digit': what stands falls, the new one is built.
 * 'delay' in seconds before its first piece. */
static void rebuild(bloq_t *f, int s, int digit, float delay, bool new_tiling)
{
    slot_t *sl = &f->slot[s];
    break_slot(f, s);
    if (new_tiling || sl->digit != digit) {
        sl->var = (sl->var + 1 + (int)(fc_rand(&f->seed) % (BT_VARIANTS - 1))) % BT_VARIANTS;
    }
    sl->digit = digit;
    sl->next = 0;
    sl->wait = delay;
    if (!f->busy) {
        f->last_ms = (uint32_t)aos_hal_uptime_ms();
        f->busy = true;
    }
}

/* Puts 'digit' in slot 's' at once, nothing moving. */
static void place(bloq_t *f, int s, int digit)
{
    slot_t *sl = &f->slot[s];
    memset(f->grid[s], 0, NCELL);
    memset(f->pid[s], 0, NCELL);
    memset(f->glow[s], 0, sizeof(f->glow[s]));
    sl->digit = digit;
    sl->next = BT_COUNT[digit];
    sl->wait = 0;
    for (int n = 0; n < BT_COUNT[digit]; n++) {
        const bt_piece_t *pc = &BT_PIECES[digit][sl->var][n];
        for (int k = 0; k < 4; k++) {
            f->grid[s][pc->cell[k]] = pc->kind + 1;
            f->pid[s][pc->cell[k]] = (uint8_t)(n + 1);
        }
    }
}

/* Everything in the air lands, everything falling away is gone. */
static void settle(bloq_t *f)
{
    for (int n = 0; n < MAX_FALL; n++) {
        f->fall[n].on = false;
    }
    for (int i = 0; i < MAX_DEB; i++) {
        f->deb[i].on = false;
    }
    for (int s = 0; s < NSLOT; s++) {
        if (f->slot[s].digit >= 0) {
            place(f, s, f->slot[s].digit);
        }
    }
    f->busy = false;
}

/* Advances everything by 'dt' seconds (already scaled by the speed).
 * Returns whether anything still moves. */
static bool step(bloq_t *f, float dt, float dt_glow)
{
    bool any = false;
    for (int s = 0; s < NSLOT; s++) {
        slot_t *sl = &f->slot[s];
        if (sl->digit < 0 || sl->next >= BT_COUNT[sl->digit]) {
            continue;
        }
        any = true;
        sl->wait -= dt;
        while (sl->wait <= 0 && sl->next < BT_COUNT[sl->digit]) {
            spawn(f, s);
            sl->wait += SPAWN_DT;
        }
    }
    for (int n = 0; n < MAX_FALL; n++) {
        fall_t *p = &f->fall[n];
        if (!p->on) {
            continue;
        }
        any = true;
        p->t += dt;
        if (fall_done(p)) {
            for (int k = 0; k < 4; k++) {
                f->grid[p->slot][p->cell[k]] = p->kind + 1;
                f->pid[p->slot][p->cell[k]] = p->id;
                f->glow[p->slot][p->cell[k]] = 1.0f;
            }
            p->on = false;
        }
    }
    float gx, gy;
    deb_down(f, &gx, &gy);
    for (int i = 0; i < MAX_DEB; i++) {
        deb_t *d = &f->deb[i];
        if (!d->on) {
            continue;
        }
        any = true;
        if (d->delay > 0) {
            d->delay -= dt;
            continue;
        }
        d->age += dt;
        d->vx += gx * DEB_G * dt;
        d->vy += gy * DEB_G * dt;
        d->x += d->vx * dt;
        d->y += d->vy * dt;
        d->ang += d->av * dt;
        if (d->age > DEB_LIFE || d->y > FC_SH + 6 || d->y < -40 || d->x < -6 || d->x > FC_SW + 6) {
            d->on = false;
        }
    }
    for (int s = 0; s < NSLOT; s++) {
        for (int i = 0; i < NCELL; i++) {
            if (f->glow[s][i] > 0) {
                f->glow[s][i] = LV_MAX(0.0f, f->glow[s][i] - dt_glow / GLOW_S);
                any = true;
            }
        }
    }
    return any;
}

/* -------------------------------------------------------------------------- */
/* The scene                                                                  */
/* -------------------------------------------------------------------------- */

/* the font of the seconds, the digits' own: 3x5, a bit a dot */
static const uint16_t SMALL[10] = {
    0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF,
};

static void small_digit(uint16_t *b, int x0, int y0, int d, uint16_t c)
{
    for (int r = 0; r < 5; r++) {
        for (int k = 0; k < 3; k++) {
            if (SMALL[d] & (1u << (14 - (r * 3 + k)))) {
                fd_rect(b, x0 + k * SEC_CELL, y0 + r * SEC_CELL,
                        x0 + k * SEC_CELL + SEC_CELL - 1, y0 + r * SEC_CELL + SEC_CELL - 1, c, 255);
            }
        }
    }
}

/* Which sides of cell 'i' of slot 's' touch a cell of the same piece. */
static int grid_open(const bloq_t *f, int s, int i)
{
    const uint8_t *id = f->pid[s];
    int me = id[i], x = i % BT_W, open = 0;
    if (i >= BT_W && id[i - BT_W] == me) open |= OPEN_T;
    if (i + BT_W < NCELL && id[i + BT_W] == me) open |= OPEN_B;
    if (x > 0 && id[i - 1] == me) open |= OPEN_L;
    if (x < BT_W - 1 && id[i + 1] == me) open |= OPEN_R;
    return open;
}

static void render(bloq_t *f)
{
    uint16_t *b = f->work;
    memset(b, 0, FC_SW * FC_SH * sizeof(uint16_t));
    const bool dim = f->aod;
    const uint32_t a = dim ? 115 : 255;  /* dimmed: under half the colour */
    uint16_t ink = fc_hex(PALS[f->cfg.pal].ink);
    /* the colon */
    for (int q = 0; q < 2; q++) {
        int y = TOP + (q ? 6 : 2) * CELL;
        for (int k = 0; k < 4; k++) {
            float x = COLON_X + (k & 1) * CELL + 2.5f, yy = y + (k >> 1) * CELL + 2.5f;
            static const uint8_t OPEN[4] = { OPEN_R | OPEN_B, OPEN_L | OPEN_B,
                                             OPEN_T | OPEN_R, OPEN_T | OPEN_L };
            block(b, x, yy, 0, OPEN[k], dim ? fc_scale(ink, a) : fc_scale(ink, 200), 255, 0, dim);
        }
    }
    /* what stands */
    for (int s = 0; s < NSLOT; s++) {
        for (int i = 0; i < NCELL; i++) {
            int g = f->grid[s][i];
            if (g) {
                uint16_t c = kind_col(f, g - 1);
                block(b, cell_cx(s, i), cell_cy(i), 0, grid_open(f, s, i), dim ? fc_scale(c, a) : c, 255,
                      f->glow[s][i] * f->glow[s][i], dim);
            }
        }
    }
    /* what falls away */
    for (int i = 0; i < MAX_DEB; i++) {
        const deb_t *d = &f->deb[i];
        if (!d->on) {
            continue;
        }
        float life = 1.0f - d->age / DEB_LIFE;
        uint32_t al = (uint32_t)(255 * LV_CLAMP(0.0f, life * 1.6f, 1.0f));
        block(b, d->x, d->y, d->ang, 0, kind_col(f, d->kind), al, 0, false);
    }
    /* what falls in */
    for (int n = 0; n < MAX_FALL; n++) {
        const fall_t *p = &f->fall[n];
        if (!p->on) {
            continue;
        }
        float cx, cy, ang;
        fall_pos(f, p, &cx, &cy, &ang);
        float cs = cosf(ang), sn = sinf(ang);
        uint16_t c = kind_col(f, p->kind);
        for (int k = 0; k < 4; k++) {
            float x = cx + p->ox[k] * cs - p->oy[k] * sn, y = cy + p->ox[k] * sn + p->oy[k] * cs;
            block(b, x, y, ang, p->open[k], c, 255, 0, false);
        }
    }
    /* the seconds */
    if (f->cfg.secs && !dim && f->sec >= 0) {
        int w = 3 * SEC_CELL - 1, gap = SEC_CELL;
        int x0 = FC_SW / 2 - w - gap / 2 - 1;
        uint16_t c = fc_scale(ink, 150);
        small_digit(b, x0, SEC_Y, f->sec / 10, c);
        small_digit(b, x0 + w + gap + 1, SEC_Y, f->sec % 10, c);
    }
    fd_show(&f->fc, b);
}

static void date_text(bloq_t *f, const struct tm *now, bool force)
{
    char date[24];
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now->tm_wday), now->tm_mday);
    if (!force && strcmp(date, f->date) == 0) {
        return;
    }
    snprintf(f->date, sizeof(f->date), "%s", date);
    fc_mask_t old = f->fc.mask[0];
    f->fc.mask[0].a = NULL;
    uint16_t c = f->aod ? fc_hex(0x5A5A5A) : fc_hex(0x9A9A9A);
    fc_mask_text(&f->fc.mask[0], f->root, date, aos_font_body, 1.0f, FC_W / 2, DATE_Y, c, false);
    fc_present_mask(&f->fc, &old);
    free(old.a);
    fc_present_mask(&f->fc, &f->fc.mask[0]);
}

/* -------------------------------------------------------------------------- */
/* The time                                                                   */
/* -------------------------------------------------------------------------- */

static void now_digits(bloq_t *f, struct tm *now, int out[NSLOT])
{
    aos_hal_time_now(now);
    int h = now->tm_hour, m = now->tm_min;
#ifdef AOS_SIM_BUILTIN
    if (f->demo_step) {
        uint32_t k = ((uint32_t)aos_hal_uptime_ms() - f->demo_t0) / f->demo_step;
        if (f->demo_steps >= 0 && k > (uint32_t)f->demo_steps) {
            k = (uint32_t)f->demo_steps;
        }
        if (f->demo_inc == 0) {
            for (int s = 0; s < NSLOT; s++) {
                out[s] = (int)((k + (uint32_t)f->demo_k0) % 10);
            }
            return;
        }
        int t = (f->demo_start / 100) * 60 + f->demo_start % 100 + (int)k * f->demo_inc;
        t %= 24 * 60;
        h = t / 60;
        m = t % 60;
    }
#else
    (void)f;
#endif
    out[0] = h / 10;
    out[1] = h % 10;
    out[2] = m / 10;
    out[3] = m % 10;
}

/* The time moved on: lit, the digits that changed come apart and are built
 * again; dimmed, they are simply there. */
static void follow_time(bloq_t *f, const int d[NSLOT])
{
    int changed = 0;
    for (int s = NSLOT - 1; s >= 0; s--) {
        if (d[s] == f->shown[s]) {
            continue;
        }
        f->shown[s] = d[s];
        if (f->aod) {
            place(f, s, d[s]);
        } else {
            rebuild(f, s, d[s], BUILD_DELAY + changed * SLOT_DELAY, false);
            changed++;
        }
    }
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    bloq_t *f = ctx;
    if (!f || f->aod) {
        return;
    }
    (void)dt_ms;
    /* the animation keeps the clock's time, not the host's calls: those are
     * capped at 100 ms and come late when the system is busy */
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!f->busy) {
        f->last_ms = now;
        return;                         /* still: nothing is drawn */
    }
    uint32_t ms = now - f->last_ms;
    if (ms < STEP_MS - 8) {
        return;
    }
    f->last_ms = now;
    float dt = LV_MIN(ms, 200u) / 1000.0f;
    fc_grav_update(&f->grav, LV_MIN(1.0f, dt * 4));
    f->busy = step(f, dt * speed_k(f), dt);
    render(f);
#ifdef AOS_SIM_BUILTIN
    if (getenv("BLOQUES_LOG")) {
        int nf = 0, nd = 0;
        for (int n = 0; n < MAX_FALL; n++) nf += f->fall[n].on;
        for (int n = 0; n < MAX_DEB; n++) nd += f->deb[n].on;
        printf("[bloques] %u ms dt %.3f fall %d deb %d busy %d g %.2f %.2f %.2f\n",
               (unsigned)aos_hal_uptime_ms(), dt, nf, nd, f->busy, f->grav.x, f->grav.y, f->grav.z);
    }
#endif
}

static void apply(bloq_t *f)
{
    struct tm now;
    aos_hal_time_now(&now);
    date_text(f, &now, true);
    render(f);
}

static void *create(lv_obj_t *root)
{
    bloq_t *f = lv_malloc_zeroed(sizeof(bloq_t));
    if (!f) {
        return NULL;
    }
    f->root = root;
    f->work = calloc(FC_SW * FC_SH, sizeof(uint16_t));
    if (!f->work || !fc_init(&f->fc, root)) {
        free(f->work);
        lv_free(f);
        return NULL;
    }
    f->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    cfg_load(f);
    f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    fc_grav_update(&f->grav, 1.0f);
#ifdef AOS_SIM_BUILTIN
    const char *e = getenv("BLOQUES_STEP");
    if (e) {
        f->demo_step = (uint32_t)atoi(e);
        f->demo_t0 = (uint32_t)aos_hal_uptime_ms();
        e = getenv("BLOQUES_START");
        f->demo_start = e ? atoi(e) : 959;
        e = getenv("BLOQUES_INC");
        f->demo_inc = e ? atoi(e) : 1;
        e = getenv("BLOQUES_K0");
        f->demo_k0 = e ? atoi(e) : 0;
        e = getenv("BLOQUES_STEPS");
        f->demo_steps = e ? atoi(e) : -1;
    }
#endif
    struct tm now;
    int d[NSLOT];
    now_digits(f, &now, d);
    for (int s = 0; s < NSLOT; s++) {
        f->slot[s].var = (int)(fc_rand(&f->seed) % BT_VARIANTS);
        f->shown[s] = d[s];
        place(f, s, d[s]);
    }
    f->sec = f->cfg.secs ? now.tm_sec : -1;
    apply(f);
    return f;
}

static void refresh(void *ctx, const struct tm *tm_now)
{
    (void)tm_now;
    bloq_t *f = ctx;
    if (!f) {
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!f->aod && up - f->cfg_ms > 10000) {
        f->cfg_ms = up;
        if (cfg_load(f)) {
            f->sec = -1;
            apply(f);
        }
    }
    struct tm now;
    int d[NSLOT];
    now_digits(f, &now, d);
    follow_time(f, d);
    date_text(f, &now, false);
    bool redraw = f->aod;              /* dimmed: once a minute, at once */
    int sec = f->cfg.secs && !f->aod ? now.tm_sec : -1;
    if (sec != f->sec) {
        f->sec = sec;
        redraw = true;
    }
    if (redraw && !f->busy) {
        render(f);                      /* animating, frame() draws it */
    }
}

static void set_aod(void *ctx, bool aod)
{
    bloq_t *f = ctx;
    if (!f || f->aod == aod) {
        return;
    }
    f->aod = aod;
    settle(f);
    struct tm now;
    int d[NSLOT];
    now_digits(f, &now, d);
    for (int s = 0; s < NSLOT; s++) {
        f->shown[s] = d[s];
        place(f, s, d[s]);
    }
    if (!aod) {
        f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        cfg_load(f);
    }
    f->sec = f->cfg.secs && !aod ? now.tm_sec : -1;
    apply(f);
}

/* A tap builds the whole time again, of other pieces. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    bloq_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP || f->aod) {
        return false;                    /* the long press opens the picker */
    }
    for (int s = NSLOT - 1; s >= 0; s--) {
        rebuild(f, s, f->shown[s], BUILD_DELAY + (NSLOT - 1 - s) * SLOT_DELAY, true);
    }
    return true;
}

static void destroy(void *ctx)
{
    bloq_t *f = ctx;
    if (!f) {
        return;
    }
    fc_deinit(&f->fc);
    free(f->work);
    lv_free(f);
}

static bool bloques_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Bloques");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = STEP_MS;
    return true;
}

AOS_FACE_ENTRY(bloques_get);
