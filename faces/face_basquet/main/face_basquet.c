/*
 * AmoledOS - Basketball: a hoop seen from the front, a ball on the court's
 * floor, and the time on the arena's scoreboard.
 *
 * The scene is a camera standing on the court, a few metres behind the ball,
 * looking at the basket: the scoreboard hangs at the top, the backboard, the
 * rim and the net under it, the stands (or, on the street court, a dusk sky
 * over a chain-link fence) behind, and the floor in perspective: a wooden
 * parquet with the key painted in the home side's colour, or asphalt with
 * worn white lines. The scoreboard is the time: "HOME 10 - 25 AWAY", the
 * hours as the home side's points and the minutes as the visitors', the date
 * small under it.
 *
 * The ball lives in three dimensions (x to the right, y up, z away from the
 * camera, in metres) and is drawn through the camera's projection, so it
 * shrinks as it flies to the basket and its shadow slides up the floor.
 *
 *   - A swipe up that STARTS ON THE BALL throws it: the swipe's speed and
 *     length are the power (a long, fast swipe goes higher and further), its
 *     slant the aim. On the bare face a quick swipe up is the launcher's, and
 *     the face cannot have it: so the swipe is the face's only when the finger
 *     lands on the ball, and from that moment the system's swipes are held off
 *     (aos_ui_block_gestures) until the finger lifts. A swipe up anywhere else
 *     still opens the launcher; a swipe down, the control centre; a finger
 *     held still, the picker (also on the ball); the double tap too.
 *   - The difficulty forgives: a throw near the one that would drop through
 *     the middle of the rim is pulled towards it (much on easy, little on
 *     hard), and the rim is bigger or smaller, nearer or further.
 *   - It flies under gravity (7.5 m/s^2: a little slow, so the eye follows it
 *     on a watch), spins backwards, and bounces off the backboard, the rim
 *     (a torus: the nearest point of its circle) and the floor. Then it rolls
 *     back to where it was thrown from.
 *   - A tap on the ball bounces it once, a dribble.
 *   - Tilting the watch rolls it sideways along the floor before a throw; the
 *     reference is however the watch was held when the screen lit, followed
 *     slowly (6 s), so on the wrist, in the hand or on a table it rests until
 *     tipped from there. Under about 5 degrees it stays.
 *   - A basket: "BASKET!" in the watch's language blinks on the scoreboard,
 *     the net swings, the crowd cheers on the speaker (noise made here, through
 *     aos_hal_spk_*) and, with the commentator on, the watch says it with its
 *     voice (aos_hal_say, v0.25.0; silent without a voice on the card). Baskets
 *     in a row are counted, small on the scoreboard from the second one, and
 *     kept in the NVS ("basquet_racha"); a miss starts the count again.
 *
 * The drawing, at the screen's resolution: the court, the stands, the
 * backboard and the scoreboard are drawn once into 'bg' (PSRAM); the canvas
 * 'big' (PSRAM) is that plus what moves. A frame takes the rectangles that
 * changed (the ball and its shadow where they were and where they are, the
 * hoop while its net swings, the scoreboard while it blinks), copies 'bg'
 * into them, draws the ball, the rim and the net over the copy (the ball
 * between the back of the rim and the front when it is in the hoop), and
 * sends only those rows: straight to the panel when nothing is over the face
 * (aos_watchface_can_blit), through LVGL otherwise. With the ball resting,
 * frame() reads the IMU five times a second and draws nothing.
 *
 * Dimmed: black, the scoreboard alone in the middle, in grey.
 *
 * Settings: face_basquet.cfg beside the face, key=value lines written by its
 * page in the portal (/face_basquet):
 *   local=#rrggbb, visita=#rrggbb     the two teams' colours
 *   cancha=interior|calle             the arena's parquet, or a street court
 *   dificultad=facil|normal|dificil   the rim's size and distance, the help
 *   sonido=0|1                        the bounces, the rim and the crowd
 *   relator=0|1                       the commentator's call
 * Read when the face is made, when the screen lights and every 10 s.
 *
 * In the simulator: BASQUET_BALL="x,y,z" puts the ball there (metres),
 * BASQUET_CANASTA=1 shows the scoreboard's basket, BASQUET_RACHA=n the
 * streak, BASQUET_NET=<s> the net that long after a basket, BASQUET_BENCH=1
 * prints the rows a frame sends and every throw. getenv() is NULL on the
 * board.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.basquet"
#define CFG_FILE    "face_basquet.cfg"
#define PREF_STREAK "basquet_racha"
#define W           FC_W
#define H           FC_H
#define CX          (W / 2)
#define STRIP       20              /* rows a blit takes at a time */
#define FRAME_MS    33

/* ---- the camera: a pinhole Z_CAM behind the ball's spot, EYE m high ----- */
#define F_PROJ      1336.0f         /* px at 1 m */
#define Z_CAM       8.0f
#define EYE         0.9f
#define REST_SY     362.0f          /* the resting ball's centre on screen */
#define HZ          (REST_SY - (EYE - BALL_R) * F_PROJ / Z_CAM)

/* ---- the court, in metres ------------------------------------------------ */
#define BALL_R      0.12f
#define RIM_Y       1.35f           /* scaled to the camera, not to the NBA */
#define RIM_T       0.014f          /* the rim's tube */
#define BD_W        0.75f           /* half the backboard's width */
#define BD_Y0       (RIM_Y - 0.13f)
#define BD_Y1       (RIM_Y + 0.66f)
#define SQ_W        0.30f           /* the square over the rim */
#define SQ_Y0       (RIM_Y + 0.03f)
#define SQ_Y1       (RIM_Y + 0.42f)
#define NET_L       0.40f
#define Z_NEAR      (-0.45f)        /* the play stops here, towards us */
#define X_SIDE      1.45f
#define Z_STANDS    6.0f            /* where the floor ends */
#define AD_H        0.36f           /* the boards along the stands */
#define LANE_W      0.80f
#define LINE_HW     0.025f
#define ARC_R       2.45f

/* ---- the scoreboard ------------------------------------------------------ */
#define SB_X0       34
#define SB_X1       334
#define SB_Y        6               /* lit */
#define SB_H        84
#define SB_Y_AOD    ((H - SB_H) / 2)
#define COL_DX      66              /* the two scores' centres from CX */

/* ---- the play ------------------------------------------------------------ */
#define GRAV        7.5f
#define ANGLE       1.117f          /* the throw's elevation, 64 degrees */
#define V_MIN       2.6f            /* m/s, the weakest swipe */
#define V_SPAN      4.2f
#define K_AIM       0.5f
#define HELP_VX     0.40f           /* m/s: how far the help reaches sideways */
#define E_FLOOR     0.70f
#define E_BOARD     0.60f
#define E_RIM       0.50f
#define ROLL_DECEL  0.45f           /* m/s^2 */
#define DRAG        0.35f           /* /s */
#define REST_V      0.04f
#define TILT_G      6.0f            /* m/s^2 for a tilt of 1 g */
#define TILT_DEAD   0.03f
#define REST_A      0.30f           /* m/s^2 the tilt has to beat to start it */
#define BASE_TAU    6.0f            /* s, the reference following gravity */
#define HOME_X      0.85f
#define TOUCH_R     48              /* px each side of the ball that are the ball */
#define TOUCH_UP    90              /* and over its centre */
#define TAP_MS      350
#define TAP_PX      14
#define HIST        16
#define GOAL_MS     3200
#define BLINK_MS    300
#define FLIGHT_MAX  6000            /* ms in the air: then it is stuck */

/* ---- the crowd ----------------------------------------------------------- */
#define SND_RATE    16000
#define SND_LEN     (SND_RATE * 24 / 10)    /* 2.4 s */
#define SND_AHEAD   (SND_RATE / 4)
#define SND_CHUNK   320

#define NET_N       12

typedef struct {
    uint32_t home, away;
    bool     street;
    int      level;                 /* 0 easy, 1 normal, 2 hard */
    bool     sound, voice;
} cfg_t;

typedef struct { int x0, y0, x1, y1; } rect_t;

typedef enum { ST_REST, ST_FLIGHT, ST_RETURN } state_t;

/* the rim's radius and distance; what is left of a throw's error right at
 * the ideal one, and how far (a fraction of the speed) the help reaches */
static const struct { float r, z, k, w; } LEVEL[3] = {
    { 0.26f,  2.70f, 0.12f, 0.26f },
    { 0.23f,  2.95f, 0.25f, 0.20f },
    { 0.205f, 3.35f, 0.45f, 0.15f },
};

typedef struct {
    lv_obj_t  *root, *canvas;
    uint16_t  *big, *bg;            /* W x H, PSRAM */
    uint16_t  *strip[2];
    int        flip;
    cfg_t      cfg;
    char       cfg_sig[256];
    uint32_t   cfg_ms;
    bool       aod;

    /* the hoop, from the level */
    float      rim_r, rim_z, bd_z, pole_z;
    float      rcx, rcy, rrx, rry, net_px;      /* on screen */

    /* the ball */
    state_t    state;
    float      x, y, z, vx, vy, vz;
    float      wx, wy, wz;          /* its spin, in the screen's axes */
    float      m[3][3];             /* its orientation, body to screen */
    int        ortho;
    float      home_x;
    bool       moving;
    bool       scored, touched;     /* this throw */
    uint32_t   flight_ms;
    /* where it is on screen, and where it was drawn */
    float      sx, sy, sr, shx, shy, shrx, shry;
    uint32_t   sha;
    float      d_sx, d_sy, d_sr, d_shx, d_shy, d_shrx;

    /* the net */
    float      net_amp, net_t;

    /* the tilt */
    fc_grav_t  grav;
    float      bx, by;              /* the reference */
    uint32_t   imu_acc;

    /* the touch */
    bool       down, mine, blocked;
    int        px, py, pmax;
    uint32_t   down_ms, tap_ms, touch_ms;
    int        hn;
    int16_t    hx[HIST], hy[HIST];
    uint32_t   ht[HIST];

    /* the basket */
    bool       goal;
    uint32_t   goal_ms;
    bool       ban_on;              /* "BASKET!" shown now */
    int        streak;
    bool       streak_dirty;
    fc_mask_t  m_ban;

    /* the scoreboard's text */
    fc_mask_t  m_hh, m_mm, m_date, m_home, m_away, m_streak;
    char       last_hhmm[8], last_date[24];
    int        last_streak;

    /* the crowd */
    bool       snd_open;
    int        snd_pos;
    float      lp1, lp2, lp3, env_n;
    uint32_t   snd_seed;
    bool       say_pending;
    int        last_sound_ms;

#ifdef AOS_SIM_BUILTIN
    bool       bench, still;        /* still: a picture, nothing plays */
    uint32_t   b_t0, b_frames, b_rows;
#endif
} bas_t;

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

static bool parse_hex(const char *v, uint32_t *out)
{
    if (*v == '#') {
        v++;
    }
    char *end;
    unsigned long x = strtoul(v, &end, 16);
    if (end - v != 6) {
        return false;
    }
    *out = (uint32_t)x;
    return true;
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
    /* blue at home, red away */
    c->home = 0x1D4E9E;
    c->away = 0xC8102E;
    c->street = false;
    c->level = 1;
    c->sound = true;
    c->voice = true;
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
            if (strcmp(k, "local") == 0) parse_hex(v, &c->home);
            else if (strcmp(k, "visita") == 0) parse_hex(v, &c->away);
            else if (strcmp(k, "cancha") == 0) c->street = strcmp(v, "calle") == 0;
            else if (strcmp(k, "dificultad") == 0) {
                c->level = strcmp(v, "facil") == 0 ? 0 : strcmp(v, "dificil") == 0 ? 2 : 1;
            }
            else if (strcmp(k, "sonido") == 0) c->sound = atoi(v) != 0;
            else if (strcmp(k, "relator") == 0) c->voice = atoi(v) != 0;
        }
        line = next;
    }
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(bas_t *f)
{
    char txt[256];
    cfg_read(txt, sizeof(txt));
    if (f->cfg_sig[0] && strcmp(txt[0] ? txt : "-", f->cfg_sig) == 0) {
        return false;
    }
    snprintf(f->cfg_sig, sizeof(f->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &f->cfg);
    return true;
}

/* -------------------------------------------------------------------------- */
/* The camera                                                                 */
/* -------------------------------------------------------------------------- */

static inline float proj_s(float z) { return F_PROJ / (z + Z_CAM); }
static inline float proj_x(float x, float z) { return CX + x * proj_s(z); }
static inline float proj_y(float y, float z) { return HZ - (y - EYE) * proj_s(z); }

/* The hoop on screen, for the level. */
static void hoop_geometry(bas_t *f)
{
    int lv = LV_CLAMP(0, f->cfg.level, 2);
    f->rim_r = LEVEL[lv].r;
    f->rim_z = LEVEL[lv].z;
    f->bd_z = f->rim_z + f->rim_r + 0.12f;
    f->pole_z = f->bd_z + (f->cfg.street ? 0.45f : 0.9f);
    float s = proj_s(f->rim_z);
    f->rcx = CX;
    f->rcy = proj_y(RIM_Y, f->rim_z);
    f->rrx = f->rim_r * s;
    f->rry = f->rrx * 0.24f;       /* a little from above: drawn, not projected */
    f->net_px = NET_L * s;
}

/* -------------------------------------------------------------------------- */
/* Pixels                                                                     */
/* -------------------------------------------------------------------------- */

static inline float clampf(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}

static inline uint16_t rgb_scaled(uint32_t hex, float k)
{
    int r = (int)(((hex >> 16) & 255) * k), g = (int)(((hex >> 8) & 255) * k), b = (int)((hex & 255) * k);
    return fc_rgb((uint8_t)LV_CLAMP(0, r, 255), (uint8_t)LV_CLAMP(0, g, 255), (uint8_t)LV_CLAMP(0, b, 255));
}

static inline uint16_t rgbf(float r, float g, float b)
{
    return fc_rgb((uint8_t)clampf(r, 0, 255), (uint8_t)clampf(g, 0, 255), (uint8_t)clampf(b, 0, 255));
}

static inline int luma(uint32_t hex)
{
    return (int)(((hex >> 16) & 255) * 3 + ((hex >> 8) & 255) * 6 + (hex & 255)) / 10;
}

/* A team's colour, light enough to read on black. */
static uint32_t readable(uint32_t hex)
{
    int l = luma(hex);
    if (l >= 90) return hex;
    /* towards white, as much as it lacks */
    float k = (90 - l) / 140.0f;
    int r = (hex >> 16) & 255, g = (hex >> 8) & 255, b = hex & 255;
    r += (int)((255 - r) * k);
    g += (int)((255 - g) * k);
    b += (int)((255 - b) * k);
    return (uint32_t)(r << 16 | g << 8 | b);
}

static inline uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* The rectangle drawn into: a clip for everything below. */
typedef struct {
    uint16_t *buf;
    rect_t    c;
} dst_t;

static inline bool clip_meets(const dst_t *d, float x0, float y0, float x1, float y1)
{
    return x1 >= d->c.x0 && x0 < d->c.x1 && y1 >= d->c.y0 && y0 < d->c.y1;
}

static inline void blend_px(const dst_t *d, int x, int y, uint16_t col, uint32_t a)
{
    if (x < d->c.x0 || x >= d->c.x1 || y < d->c.y0 || y >= d->c.y1 || !a) return;
    uint16_t *p = d->buf + y * W + x;
    *p = fc_mix(*p, col, a);
}

static void fill_circle(const dst_t *d, float cx, float cy, float r, float soft, uint16_t col, uint32_t alpha)
{
    float e = r + soft + 1;
    int x0 = LV_MAX(d->c.x0, (int)floorf(cx - e)), x1 = LV_MIN(d->c.x1, (int)ceilf(cx + e));
    int y0 = LV_MAX(d->c.y0, (int)floorf(cy - e)), y1 = LV_MIN(d->c.y1, (int)ceilf(cy + e));
    float k = 1.0f / (soft + 1);
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx;
            float dist = sqrtf(dx * dx + dy * dy);
            float cov = clampf((r + 0.5f - dist) * k + (soft > 0 ? 0.5f : 0), 0, 1);
            if (cov <= 0) continue;
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, col, (uint32_t)(cov * alpha));
        }
    }
}

/* An ellipse with a soft edge 'soft' px wide (shadows). */
static void fill_ellipse(const dst_t *d, float cx, float cy, float rx, float ry, float soft,
                         uint16_t col, uint32_t alpha)
{
    int x0 = LV_MAX(d->c.x0, (int)floorf(cx - rx - soft - 1)), x1 = LV_MIN(d->c.x1, (int)ceilf(cx + rx + soft + 1));
    int y0 = LV_MAX(d->c.y0, (int)floorf(cy - ry - soft - 1)), y1 = LV_MIN(d->c.y1, (int)ceilf(cy + ry + soft + 1));
    float rmin = LV_MIN(rx, ry);
    float k = 1.0f / (soft + 1);
    for (int y = y0; y < y1; y++) {
        float dy = (y + 0.5f - cy) / ry;
        for (int x = x0; x < x1; x++) {
            float dx = (x + 0.5f - cx) / rx;
            float q = sqrtf(dx * dx + dy * dy);
            float cov = clampf((1 - q) * rmin * k + 0.5f, 0, 1);
            if (cov <= 0) continue;
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, col, (uint32_t)(cov * alpha));
        }
    }
}

static void fill_rect(const dst_t *d, int x0, int y0, int x1, int y1, uint16_t col, uint32_t alpha)
{
    x0 = LV_MAX(x0, d->c.x0); x1 = LV_MIN(x1, d->c.x1);
    y0 = LV_MAX(y0, d->c.y0); y1 = LV_MIN(y1, d->c.y1);
    for (int y = y0; y < y1; y++) {
        uint16_t *p = d->buf + y * W;
        for (int x = x0; x < x1; x++) {
            p[x] = fc_mix(p[x], col, alpha);
        }
    }
}

/* A rectangle with fractional edges, antialiased. */
static void fill_rectf(const dst_t *d, float x0, float y0, float x1, float y1, uint16_t col, uint32_t alpha)
{
    int ix0 = LV_MAX(d->c.x0, (int)floorf(x0)), ix1 = LV_MIN(d->c.x1, (int)ceilf(x1));
    int iy0 = LV_MAX(d->c.y0, (int)floorf(y0)), iy1 = LV_MIN(d->c.y1, (int)ceilf(y1));
    for (int y = iy0; y < iy1; y++) {
        float cy = clampf(LV_MIN(y + 1.0f, y1) - LV_MAX((float)y, y0), 0, 1);
        uint16_t *p = d->buf + y * W;
        for (int x = ix0; x < ix1; x++) {
            float cx = clampf(LV_MIN(x + 1.0f, x1) - LV_MAX((float)x, x0), 0, 1);
            uint32_t a = (uint32_t)(cx * cy * alpha);
            if (a) p[x] = fc_mix(p[x], col, a);
        }
    }
}

/* A line (a capsule) from (xa, ya) to (xb, yb), w px wide. */
static void seg(const dst_t *d, float xa, float ya, float xb, float yb, float w, uint16_t col, uint32_t alpha)
{
    float e = w / 2 + 1;
    float bx0 = LV_MIN(xa, xb) - e, bx1 = LV_MAX(xa, xb) + e, by0 = LV_MIN(ya, yb) - e, by1 = LV_MAX(ya, yb) + e;
    if (!clip_meets(d, bx0, by0, bx1, by1)) return;
    int x0 = LV_MAX(d->c.x0, (int)floorf(bx0)), x1 = LV_MIN(d->c.x1, (int)ceilf(bx1));
    int y0 = LV_MAX(d->c.y0, (int)floorf(by0)), y1 = LV_MIN(d->c.y1, (int)ceilf(by1));
    float ux = xb - xa, uy = yb - ya;
    float ll = ux * ux + uy * uy;
    float inv = ll > 1e-6f ? 1.0f / ll : 0;
    for (int y = y0; y < y1; y++) {
        float py = y + 0.5f - ya;
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f - xa;
            float t = clampf((px * ux + py * uy) * inv, 0, 1);
            float dx = px - ux * t, dy = py - uy * t;
            float cov = clampf(w / 2 + 0.5f - sqrtf(dx * dx + dy * dy), 0, 1);
            if (cov <= 0) continue;
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, col, (uint32_t)(cov * alpha));
        }
    }
}

/* A text mask (face_common.h) at (x, y), through an LED board's grid when
 * 'led' (every third row and column dark). */
static void blend_mask(const dst_t *d, const fc_mask_t *m, int x, int y, uint16_t col, bool led)
{
    if (!m->a) return;
    for (int j = 0; j < m->h; j++) {
        int py = y + j;
        if (py < d->c.y0 || py >= d->c.y1) continue;
        const uint8_t *a = m->a + j * m->w;
        uint16_t *row = d->buf + py * W;
        for (int i = 0; i < m->w; i++) {
            int px = x + i;
            uint32_t v = a[i];
            if (!v || px < d->c.x0 || px >= d->c.x1) continue;
            if (led && (px % 3 == 2 || py % 3 == 2)) v = v / 5;
            row[px] = fc_mix(row[px], col, v);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The arena: drawn once into bg                                              */
/* -------------------------------------------------------------------------- */

static int floor_top(void)
{
    return (int)floorf(proj_y(0, Z_STANDS));
}

/* The stands: the crowd in rows, the home end on the left, dim under the
 * arena's dark roof, and two banks of lights. */
static void draw_stands(bas_t *f, const dst_t *d)
{
    int ad = (int)floorf(proj_y(AD_H, Z_STANDS));
    for (int y = d->c.y0; y < LV_MIN(ad + 1, d->c.y1); y++) {
        float t = (float)y / ad;
        uint16_t c = (y % 7 == 6) ? rgbf(10 + 12 * t, 11 + 12 * t, 15 + 14 * t)
                                  : rgbf(16 + 16 * t, 17 + 17 * t, 23 + 19 * t);
        uint16_t *row = d->buf + y * W;
        for (int x = d->c.x0; x < d->c.x1; x++) row[x] = c;
    }
    uint32_t pal[6] = { f->cfg.home, f->cfg.away, 0xE8E4DA, 0x2A2A30, 0xC89A78, 0x8A6248 };
    uint32_t seed = 0xBA5CE7u;
    for (int y = 5; y < ad - 4; y += 7) {
        float k = 0.12f + 0.40f * (float)y / ad;           /* darker up there */
        for (int x = 2; x < W - 2; x += 5) {
            uint32_t r = fc_rand(&seed);
            if ((r & 7) < 2) continue;              /* an empty seat */
            int pick = (int)((r >> 3) & 7);
            bool home_end = x < W / 2;
            uint32_t col = pick < 4 ? pal[home_end ? 0 : 1] : pal[2 + (pick & 3)];
            /* a little greyed: the stands are behind, the court is the thing */
            uint16_t c = fc_mix(rgb_scaled(col, k * (0.6f + 0.4f * ((r >> 8) & 255) / 255.0f)),
                                rgb_scaled(0x707078, k), 90);
            int ox = (int)((r >> 16) & 1);
            fill_rect(d, x + ox, y, x + ox + 4, y + 4, c, 255);
            fill_rect(d, x + ox + 1, y - 2, x + ox + 3, y, rgb_scaled(pal[4 + ((r >> 20) & 1)], k), 255);
            if (((r >> 24) & 127) == 0) {                   /* a phone's light */
                fill_rect(d, x + ox + 1, y, x + ox + 2, y + 1, fc_rgb(255, 255, 240), 255);
            }
        }
    }
    /* the lights' glow over the stands, from the roof */
    static const int LX[2] = { 40, W - 40 };
    for (int i = 0; i < 2; i++) {
        fill_circle(d, LX[i], -10, 70, 60, fc_rgb(150, 150, 130), 40);
    }
    /* the boards along the court: LED panels in the teams' colours */
    int y0 = ad, y1 = floor_top() + 2;
    for (int y = LV_MAX(y0, d->c.y0); y < LV_MIN(y1, d->c.y1); y++) {
        uint16_t *row = d->buf + y * W;
        float v = (float)(y - y0) / (y1 - y0);
        for (int x = d->c.x0; x < d->c.x1; x++) {
            uint32_t col = ((x / 46) & 1) ? f->cfg.home : f->cfg.away;
            float k = 0.28f + 0.30f * (1 - v);
            if (y == y0 || y == y0 + 1) k = 0.85f;
            row[x] = rgb_scaled(col, k);
        }
    }
}

/* The street court: a dusk sky, the city, a chain-link fence. */
static void draw_street(bas_t *f, const dst_t *d)
{
    (void)f;
    int ad = (int)floorf(proj_y(AD_H, Z_STANDS));
    int hor = ad - 20;
    for (int y = d->c.y0; y < LV_MIN(ad + 1, d->c.y1); y++) {
        float t = clampf((float)y / hor, 0, 1);
        float r, g, b;
        if (t < 0.55f) {
            float u = t / 0.55f;
            r = 14 + 60 * u; g = 18 + 30 * u; b = 44 + 56 * u;
        } else {
            float u = (t - 0.55f) / 0.45f;
            r = 74 + 170 * u; g = 48 + 92 * u; b = 100 - 30 * u;
        }
        uint16_t c = rgbf(r, g, b);
        uint16_t *row = d->buf + y * W;
        for (int x = d->c.x0; x < d->c.x1; x++) row[x] = c;
    }
    /* a few stars high up */
    uint32_t seed = 0x57A25u;
    for (int i = 0; i < 40; i++) {
        uint32_t r = fc_rand(&seed);
        int x = (int)(r % W), y = (int)((r >> 12) % 110);
        blend_px(d, x, y, fc_rgb(230, 230, 255), 60 + ((r >> 24) & 127));
    }
    /* the low sun's glow */
    fill_circle(d, W * 0.72f, hor + 6, 60, 70, fc_rgb(255, 170, 90), 60);
    /* the city: blocks with lit windows */
    seed = 0xC17Bu;
    for (int x = -10; x < W;) {
        uint32_t r = fc_rand(&seed);
        int bw = 22 + (int)(r % 34), bh = 40 + (int)((r >> 8) % 110);
        int top = hor + 8 - bh;
        uint16_t c = rgbf(26 + (r >> 20 & 7), 24 + (r >> 23 & 7), 38 + (r >> 26 & 7));
        fill_rect(d, x, top, x + bw, ad + 1, c, 255);
        for (int wy = top + 6; wy < ad - 8; wy += 9) {
            for (int wx = x + 4; wx < x + bw - 4; wx += 7) {
                uint32_t q = hash2(wx, wy);
                if ((q & 7) < 2) fill_rect(d, wx, wy, wx + 3, wy + 4, fc_rgb(250, 210, 120), 170 + (q >> 8 & 63));
            }
        }
        x += bw + (int)((r >> 4) % 6);
    }
    /* the fence: a diamond mesh, posts and a rail */
    int top = (int)floorf(proj_y(2.3f, Z_STANDS));
    uint16_t wire = fc_rgb(168, 172, 178);
    for (int y = LV_MAX(top, d->c.y0); y < LV_MIN(ad + 1, d->c.y1); y++) {
        uint16_t *row = d->buf + y * W;
        for (int x = d->c.x0; x < d->c.x1; x++) {
            int a = (x + y) % 9, b = (x - y + 900) % 9;
            uint32_t al = (a == 0 || b == 0) ? 90 : 0;
            if (al) row[x] = fc_mix(row[x], wire, al);
        }
    }
    fill_rect(d, 0, top - 2, W, top + 2, fc_rgb(120, 124, 130), 255);
    for (int x = 20; x < W; x += 110) {
        fill_rect(d, x - 2, top - 2, x + 2, ad + 1, fc_rgb(110, 114, 120), 255);
        fill_rect(d, x - 2, top - 2, x - 1, ad + 1, fc_rgb(160, 164, 170), 255);
    }
    /* the low wall the fence stands on */
    int y1 = floor_top() + 2;
    for (int y = LV_MAX(ad, d->c.y0); y < LV_MIN(y1, d->c.y1); y++) {
        uint16_t *row = d->buf + y * W;
        for (int x = d->c.x0; x < d->c.x1; x++) {
            uint32_t h = hash2(x, y);
            int v = 92 + (int)(h & 15) - 7 - (y == ad ? -30 : 0);
            row[x] = rgbf(v, v - 2, v - 6);
        }
    }
}

/* A line's coverage: 'dist' world units from its centre, 'foot' world units
 * a pixel. */
static inline float line_cov(float dist, float foot)
{
    return clampf((LINE_HW - dist) / foot + 0.5f, 0, 1);
}

/* The floor, every pixel from the camera back to the court: parquet or
 * asphalt, the key, the lines. */
static void draw_floor(bas_t *f, const dst_t *d)
{
    bool street = f->cfg.street;
    float z_base = f->bd_z + 0.05f, z_ft = z_base - 1.75f, rim_z = f->rim_z;
    uint16_t line = street ? fc_rgb(232, 232, 226) : fc_rgb(244, 242, 236);
    uint16_t key = rgb_scaled(f->cfg.home, street ? 0.55f : 0.92f);
    uint16_t apron = rgb_scaled(f->cfg.home, 0.42f);
    for (int y = LV_MAX(floor_top(), d->c.y0); y < d->c.y1; y++) {
        float den = y + 0.5f - HZ;
        float z = F_PROJ * EYE / den - Z_CAM;
        float s = F_PROJ / (z + Z_CAM);
        float fx = 1.0f / s, fz = F_PROJ * EYE / (den * den);
        uint16_t *row = d->buf + y * W;
        for (int x = d->c.x0; x < d->c.x1; x++) {
            float wx = (x + 0.5f - CX) * fx;
            uint32_t h = hash2(x, y);
            uint16_t c;
            if (street) {
                /* asphalt: grain, and patches a little lighter or darker */
                uint32_t p = hash2((int)floorf(wx * 2.5f), (int)floorf(z * 2.5f));
                float v = 60 + (float)((int)(h & 31) - 15) * 0.7f + (float)((int)(p & 15) - 7) * 0.8f;
                if (((h >> 9) & 63) == 0) v += 26;          /* a pebble */
                c = rgbf(v, v, v + 4);
            } else {
                /* planks along the court, each its own tone, their ends
                 * staggered */
                float u = wx / 0.12f;
                int pk = (int)floorf(u);
                uint32_t hp = hash2(pk, 7);
                float tone = 0.84f + 0.16f * (float)(hp & 255) / 255.0f;
                float zz = (z + (float)((hp >> 8) & 255) / 255.0f * 1.4f) / 1.4f;
                float jd = fabsf(zz - floorf(zz + 0.5f)) * 1.4f;
                float sd = fabsf(u - floorf(u + 0.5f)) * 0.12f;
                float dark = clampf((0.006f - jd) / fz + 0.5f, 0, 1) * 0.5f +
                             clampf((0.004f - sd) / fx + 0.5f, 0, 1) * 0.35f;
                /* the varnish's sheen under the lights */
                float g = 1.0f + 0.22f * expf(-(wx * wx * 0.6f + (z - 2.4f) * (z - 2.4f) * 0.35f));
                float n = (float)((int)(h & 15) - 7) * 0.8f;
                float k = tone * g * (1 - dark);
                c = rgbf(214 * k + n, 150 * k + n * 0.8f, 88 * k + n * 0.5f);
            }
            /* the key, and beyond the baseline the apron */
            bool in_key = fabsf(wx) < LANE_W && z > z_ft && z < z_base;
            if (in_key) c = fc_mix(c, key, street ? 120 : 190);
            else if (z > z_base && !street) c = fc_mix(c, apron, 200);
            /* the lines */
            float cov = 0;
            if (z > z_ft - 0.05f && z < z_base + 0.05f) {
                cov = LV_MAX(cov, line_cov(fabsf(fabsf(wx) - LANE_W), fx));
            }
            if (fabsf(wx) < LANE_W + 0.03f) cov = LV_MAX(cov, line_cov(fabsf(z - z_ft), fz));
            cov = LV_MAX(cov, line_cov(fabsf(z - z_base), fz));
            float dz = z - z_ft, rr = sqrtf(wx * wx + dz * dz);
            if (dz < 0 && rr > 0.01f) {
                float foot = sqrtf((wx * fx) * (wx * fx) + (dz * fz) * (dz * fz)) / rr;
                cov = LV_MAX(cov, line_cov(fabsf(rr - 0.6f), foot));
            }
            dz = z - rim_z;
            rr = sqrtf(wx * wx + dz * dz);
            if (dz < 0 && rr > 0.01f) {
                float foot = sqrtf((wx * fx) * (wx * fx) + (dz * fz) * (dz * fz)) / rr;
                cov = LV_MAX(cov, line_cov(fabsf(rr - ARC_R), foot));
            }
            if (cov > 0) {
                float a = cov * (street ? 200 : 235);
                if (street && ((h >> 5) & 7) == 0) a *= 0.35f;       /* worn */
                c = fc_mix(c, line, (uint32_t)a);
            }
            row[x] = c;
        }
    }
}

/* The stanchion behind the board (a padded column on its base), or the
 * street's steel pole. */
static void draw_pole(bas_t *f, const dst_t *d)
{
    float zp = f->pole_z, s = proj_s(zp);
    float top = proj_y(BD_Y0, f->bd_z), bot = proj_y(0, zp);
    if (f->cfg.street) {
        float hw = 0.06f * s;
        for (int i = 0; i < 6; i++) {
            float k = 0.55f + 0.45f * sinf((i + 0.5f) / 6 * FC_PI);
            float xa = CX - hw + 2 * hw * i / 6, xb = CX - hw + 2 * hw * (i + 1) / 6;
            fill_rectf(d, xa, top, xb, bot, rgbf(118 * k, 122 * k, 128 * k), 255);
        }
        fill_ellipse(d, CX, bot, hw * 2.2f, hw * 0.5f, 1, fc_rgb(70, 72, 76), 255);
        return;
    }
    float hw = 0.10f * s;
    fill_rectf(d, CX - hw, top, CX + hw, bot, fc_rgb(34, 36, 42), 255);
    fill_rectf(d, CX - hw, top, CX - hw * 0.5f, bot, fc_rgb(52, 54, 62), 255);
    fill_rectf(d, CX - hw, proj_y(0.9f, zp), CX + hw, proj_y(0.75f, zp), rgb_scaled(f->cfg.home, 0.8f), 255);
    /* the base: a padded box, its top seen from above */
    float zf = zp - 0.34f, zb = zp + 0.34f, bh = 0.28f, bw = 0.34f;
    float sf = proj_s(zf), sb = proj_s(zb);
    float y_tf = proj_y(bh, zf), y_tb = proj_y(bh, zb), y_bf = proj_y(0, zf);
    uint16_t pad = fc_rgb(30, 32, 38), pad_top = fc_rgb(48, 50, 58);
    for (int y = LV_MAX(d->c.y0, (int)floorf(y_tb)); y < LV_MIN(d->c.y1, (int)ceilf(y_tf)); y++) {
        float t = (y + 0.5f - y_tb) / (y_tf - y_tb);
        float hwx = bw * (sb + (sf - sb) * t);
        fill_rectf(d, CX - hwx, (float)y, CX + hwx, y + 1.0f, pad_top, 255);
    }
    fill_rectf(d, CX - bw * sf, y_tf, CX + bw * sf, y_bf, pad, 255);
    fill_rectf(d, CX - bw * sf, y_tf, CX + bw * sf, y_tf + 1.5f, rgb_scaled(f->cfg.home, 0.95f), 255);
}

/* The backboard: glass with a white frame in the arena, painted steel on the
 * street; the square over the rim; the rim's bracket. */
static void draw_backboard(bas_t *f, const dst_t *d)
{
    float s = proj_s(f->bd_z);
    float x0 = CX - BD_W * s, x1 = CX + BD_W * s;
    float y0 = proj_y(BD_Y1, f->bd_z), y1 = proj_y(BD_Y0, f->bd_z);
    float qx0 = CX - SQ_W * s, qx1 = CX + SQ_W * s, qy0 = proj_y(SQ_Y1, f->bd_z), qy1 = proj_y(SQ_Y0, f->bd_z);
    if (f->cfg.street) {
        for (int y = LV_MAX(d->c.y0, (int)y0); y < LV_MIN(d->c.y1, (int)ceilf(y1)); y++) {
            for (int x = LV_MAX(d->c.x0, (int)x0); x < LV_MIN(d->c.x1, (int)ceilf(x1)); x++) {
                uint32_t h = hash2(x, y);
                float v = 222 + (float)((int)(h & 7) - 3) - (y - y0) * 0.12f;
                uint16_t c = rgbf(v, v - 2, v - 8);
                if (((h >> 7) & 1023) < 2) c = fc_rgb(170, 110, 70);  /* rust */
                blend_px(d, x, y, c, 255);
            }
        }
        uint16_t edge = fc_rgb(60, 62, 66);
        fill_rectf(d, x0, y0, x1, y0 + 2, edge, 255);
        fill_rectf(d, x0, y1 - 2, x1, y1, edge, 255);
        fill_rectf(d, x0, y0, x0 + 2, y1, edge, 255);
        fill_rectf(d, x1 - 2, y0, x1, y1, edge, 255);
        uint16_t sq = fc_rgb(206, 72, 30);
        fill_rectf(d, qx0, qy0, qx1, qy0 + 3, sq, 255);
        fill_rectf(d, qx0, qy0, qx0 + 3, qy1, sq, 255);
        fill_rectf(d, qx1 - 3, qy0, qx1, qy1, sq, 255);
        fill_rectf(d, qx0, qy1 - 3, qx1, qy1, sq, 255);
    } else {
        /* glass: the stands show through it, a little brighter */
        fill_rectf(d, x0, y0, x1, y1, fc_rgb(200, 220, 236), 46);
        /* a reflection across it */
        for (int y = LV_MAX(d->c.y0, (int)y0); y < LV_MIN(d->c.y1, (int)ceilf(y1)); y++) {
            for (int x = LV_MAX(d->c.x0, (int)x0); x < LV_MIN(d->c.x1, (int)ceilf(x1)); x++) {
                float u = (x - x0) - (y - y0) * 0.8f;
                if (u > 24 && u < 44) blend_px(d, x, y, fc_rgb(255, 255, 255), 22);
            }
        }
        uint16_t wht = fc_rgb(238, 238, 236);
        fill_rectf(d, x0, y0, x1, y0 + 3.5f, wht, 245);
        fill_rectf(d, x0, y0, x0 + 3.5f, y1, wht, 245);
        fill_rectf(d, x1 - 3.5f, y0, x1, y1, wht, 245);
        fill_rectf(d, x0, y1 - 5, x1, y1, fc_rgb(22, 22, 26), 255);   /* the padding */
        fill_rectf(d, qx0, qy0, qx1, qy0 + 2.5f, wht, 245);
        fill_rectf(d, qx0, qy0, qx0 + 2.5f, qy1, wht, 245);
        fill_rectf(d, qx1 - 2.5f, qy0, qx1, qy1, wht, 245);
        fill_rectf(d, qx0, qy1 - 2.5f, qx1, qy1, wht, 245);
    }
    /* the bracket from the board to the back of the rim */
    float by = f->rcy - f->rry;
    fill_rectf(d, CX - 9, by - 3, CX + 9, by + 2, fc_rgb(60, 40, 30), 255);
    fill_rectf(d, CX - 9, by - 3, CX + 9, by - 2, fc_rgb(120, 80, 60), 255);
}

/* -------------------------------------------------------------------------- */
/* The scoreboard                                                             */
/* -------------------------------------------------------------------------- */

static void panel(const dst_t *d, int oy, uint16_t fill, uint16_t border, int bw)
{
    const float r = 12;
    float x0 = SB_X0, x1 = SB_X1, y0 = oy, y1 = oy + SB_H;
    int ix0 = LV_MAX(d->c.x0, SB_X0), ix1 = LV_MIN(d->c.x1, SB_X1);
    int iy0 = LV_MAX(d->c.y0, oy), iy1 = LV_MIN(d->c.y1, oy + SB_H);
    for (int y = iy0; y < iy1; y++) {
        float py = y + 0.5f;
        float qy = py < y0 + r ? y0 + r - py : py > y1 - r ? py - (y1 - r) : 0;
        uint16_t *row = d->buf + y * W;
        for (int x = ix0; x < ix1; x++) {
            float px = x + 0.5f;
            float qx = px < x0 + r ? x0 + r - px : px > x1 - r ? px - (x1 - r) : 0;
            float out = sqrtf(qx * qx + qy * qy) - r;      /* <0 inside */
            float inner = qx > 0 || qy > 0 ? out
                        : -LV_MIN(LV_MIN(px - x0, x1 - px), LV_MIN(py - y0, y1 - py));
            float cov = clampf(0.5f - out, 0, 1);
            if (cov <= 0) continue;
            float b = clampf(inner + bw + 0.5f, 0, 1);      /* 1 in the border */
            uint16_t c = fc_mix(fill, border, (uint32_t)(b * 255));
            row[x] = fc_mix(row[x], c, (uint32_t)(cov * 255));
        }
    }
}

/* the LED board's dark grid, in a box */
static void led_grid(const dst_t *d, int x0, int y0, int x1, int y1, uint16_t base, uint16_t cell)
{
    fill_rect(d, x0, y0, x1, y1, base, 255);
    for (int y = LV_MAX(y0, d->c.y0); y < LV_MIN(y1, d->c.y1); y++) {
        for (int x = LV_MAX(x0, d->c.x0); x < LV_MIN(x1, d->c.x1); x++) {
            if (x % 3 != 2 && y % 3 != 2) blend_px(d, x, y, cell, 255);
        }
    }
}

/* A small basketball: an orange disc and its seams. */
static void mini_ball(const dst_t *d, float cx, float cy, float r, float dim)
{
    fill_circle(d, cx, cy, r, 0, rgb_scaled(0xE0702A, dim), 255);
    uint16_t sm = rgb_scaled(0x2A1608, dim);
    seg(d, cx - r + 0.5f, cy, cx + r - 0.5f, cy, 1.0f, sm, 220);
    seg(d, cx, cy - r + 0.5f, cx, cy + r - 0.5f, 1.0f, sm, 220);
}

/* The scoreboard at oy: the time as the score under the two teams' names,
 * the date, the streak. */
static void draw_board(bas_t *f, const dst_t *d, int oy, bool dim)
{
    if (!dim) {
        /* the cables it hangs from */
        fill_rect(d, SB_X0 + 36, 0, SB_X0 + 37, oy + 2, fc_rgb(70, 72, 80), 255);
        fill_rect(d, SB_X1 - 37, 0, SB_X1 - 36, oy + 2, fc_rgb(70, 72, 80), 255);
    }
    panel(d, oy, dim ? fc_rgb(4, 4, 5) : fc_rgb(12, 12, 15),
          dim ? fc_rgb(48, 48, 52) : fc_rgb(78, 80, 90), 2);
    int cy = oy + 47;
    if (!dim) {
        for (int s = -1; s <= 1; s += 2) {
            int cx = CX + s * COL_DX;
            led_grid(d, cx - 46, oy + 25, cx + 46, oy + 68, fc_rgb(20, 20, 24), fc_rgb(30, 26, 24));
        }
    }
    uint16_t lc = dim ? fc_rgb(150, 150, 150) : fc_rgb(255, 92, 52);
    /* the names in the teams' colours; grey dimmed */
    uint16_t nh = dim ? fc_rgb(96, 96, 96) : fc_hex(readable(f->cfg.home));
    uint16_t na = dim ? fc_rgb(96, 96, 96) : fc_hex(readable(f->cfg.away));
    if (f->m_home.a) {
        blend_mask(d, &f->m_home, CX - COL_DX - f->m_home.w / 2, oy + 14 - f->m_home.h / 2, nh, false);
    }
    if (f->m_away.a) {
        blend_mask(d, &f->m_away, CX + COL_DX - f->m_away.w / 2, oy + 14 - f->m_away.h / 2, na, false);
    }
    if (f->m_hh.a) {
        blend_mask(d, &f->m_hh, CX - COL_DX - f->m_hh.w / 2, cy - f->m_hh.h / 2, lc, !dim);
    }
    if (f->m_mm.a) {
        blend_mask(d, &f->m_mm, CX + COL_DX - f->m_mm.w / 2, cy - f->m_mm.h / 2, lc, !dim);
    }
    /* the dash: an en dash is not in the fonts */
    for (int y = cy - 2; y < cy + 3; y++) {
        for (int x = CX - 8; x < CX + 8; x++) {
            blend_px(d, x, y, lc, (!dim && (x % 3 == 2 || y % 3 == 2)) ? 50 : 255);
        }
    }
    if (f->m_date.a) {
        blend_mask(d, &f->m_date, CX - f->m_date.w / 2, oy + 76 - f->m_date.h / 2,
                   dim ? fc_rgb(100, 100, 100) : fc_rgb(150, 150, 156), false);
    }
    if (f->streak >= 2 && f->m_streak.a && !dim) {
        int x = SB_X1 - 22 - f->m_streak.w;
        mini_ball(d, x - 7, oy + 76, 5.5f, 1.0f);
        blend_mask(d, &f->m_streak, x + 1, oy + 76 - f->m_streak.h / 2, fc_rgb(255, 170, 90), false);
    }
}

/* "BASKET!" over the scoreboard, in its place: big, on the LED grid, the
 * border in the home side's colour. */
static void draw_banner(bas_t *f, const dst_t *d)
{
    panel(d, SB_Y, fc_rgb(12, 12, 15), fc_hex(readable(f->cfg.home)), 3);
    for (int y = SB_Y + 4; y < SB_Y + SB_H - 4; y++) {
        for (int x = SB_X0 + 6; x < SB_X1 - 6; x++) {
            if (x % 3 != 2 && y % 3 != 2) blend_px(d, x, y, fc_rgb(30, 27, 22), 255);
        }
    }
    if (f->m_ban.a) {
        blend_mask(d, &f->m_ban, CX - f->m_ban.w / 2, SB_Y + SB_H / 2 - f->m_ban.h / 2 + 1,
                   fc_rgb(255, 196, 64), true);
    }
}

/* Makes the score, the names, the date and the streak's masks again if
 * something changed. Returns whether it did. */
static bool board_text(bas_t *f, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%d:%02d", now.tm_hour, now.tm_min);
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);
    if (!force && strcmp(hhmm, f->last_hhmm) == 0 && strcmp(date, f->last_date) == 0 &&
        f->streak == f->last_streak) {
        return false;
    }
    snprintf(f->last_hhmm, sizeof(f->last_hhmm), "%s", hhmm);
    snprintf(f->last_date, sizeof(f->last_date), "%s", date);
    f->last_streak = f->streak;
    char hh[4], mm[4], st[8];
    snprintf(hh, sizeof(hh), "%d", now.tm_hour);
    snprintf(mm, sizeof(mm), "%02d", now.tm_min);
    snprintf(st, sizeof(st), "%d", f->streak);
    fc_mask_text(&f->m_hh, f->root, hh, aos_font_huge, 1.0f, 0, 0, 0xFFFF, false);
    fc_mask_text(&f->m_mm, f->root, mm, aos_font_huge, 1.0f, 0, 0, 0xFFFF, false);
    fc_mask_text(&f->m_date, f->root, date, aos_font_small, 1.0f, 0, 0, 0xFFFF, false);
    fc_mask_text(&f->m_streak, f->root, st, aos_font_small, 1.0f, 0, 0, 0xFFFF, false);
    /* the names, smaller if a language makes them long */
    const char *nm[2] = { _("LOCAL"), _("VISITA") };
    fc_mask_t *mk[2] = { &f->m_home, &f->m_away };
    for (int i = 0; i < 2; i++) {
        lv_point_t size;
        lv_text_get_size(&size, nm[i], aos_font_small, 1, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        float s = size.x > 120 ? 120.0f / size.x : 1.0f;
        fc_mask_text(mk[i], f->root, nm[i], aos_font_small, s, 0, 0, 0xFFFF, false);
    }
    return true;
}

static void banner_text(bas_t *f)
{
    const char *t = _("¡CANASTA!");
    lv_point_t size;
    lv_text_get_size(&size, t, aos_font_huge, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    float s = 1.25f;
    if (size.x * s > SB_X1 - SB_X0 - 30) s = (SB_X1 - SB_X0 - 30) / (float)size.x;
    fc_mask_text(&f->m_ban, f->root, t, aos_font_huge, s, 0, 0, 0xFFFF, false);
}

/* -------------------------------------------------------------------------- */
/* What moves: the ball, its shadow, the rim and the net                      */
/* -------------------------------------------------------------------------- */

static void ball_screen(bas_t *f)
{
    float s = proj_s(f->z);
    f->sx = proj_x(f->x, f->z);
    f->sy = proj_y(f->y, f->z);
    f->sr = BALL_R * s;
    float h = LV_MAX(0.0f, f->y - BALL_R);
    f->shx = f->sx;
    f->shy = proj_y(0, f->z);
    f->shrx = BALL_R * s * (0.95f + h * 0.35f);
    f->shry = f->shrx * 0.30f;
    f->sha = (uint32_t)(150.0f / (1.0f + h * 2.4f));
}

static void draw_ball(bas_t *f, const dst_t *d)
{
    const float R = f->sr, cx = f->sx, cy = f->sy;
    if (!clip_meets(d, cx - R - 1, cy - R - 1, cx + R + 1, cy + R + 1)) return;
    int x0 = LV_MAX(d->c.x0, (int)floorf(cx - R - 1)), x1 = LV_MIN(d->c.x1, (int)ceilf(cx + R + 1));
    int y0 = LV_MAX(d->c.y0, (int)floorf(cy - R - 1)), y1 = LV_MIN(d->c.y1, (int)ceilf(cy + R + 1));
    /* the light, up and to the left, towards the viewer (z is into the
     * glass) */
    const float lx = -0.40f, ly = -0.62f, lz = -0.67f;
    const float (*m)[3] = f->m;
    const float sw = 0.055f;          /* the seams' half width, on the sphere */
    bool street = f->cfg.street;
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx;
            float dist = sqrtf(dx * dx + dy * dy);
            float cov = clampf(R + 0.5f - dist, 0, 1);
            if (cov <= 0) continue;
            float nx = dx / R, ny = dy / R;
            float q = nx * nx + ny * ny;
            if (q > 0.999f) {
                float s = 0.9995f / sqrtf(q);
                nx *= s;
                ny *= s;
                q = 0.999f;
            }
            float nz = -sqrtf(1 - q);
            float bx = m[0][0] * nx + m[1][0] * ny + m[2][0] * nz;
            float by = m[0][1] * nx + m[1][1] * ny + m[2][1] * nz;
            float bz = m[0][2] * nx + m[1][2] * ny + m[2][2] * nz;
            /* two great circles and the two curved seams round the x axis */
            float sd = LV_MIN(fabsf(by), fabsf(bz));
            sd = LV_MIN(sd, fabsf(fabsf(bx) - 0.70f));
            float seam = clampf((sw - sd) * R * 1.2f + 0.5f, 0, 1);
            float lam = nx * lx + ny * ly + nz * lz;
            if (lam < 0) lam = 0;
            float shade = 0.30f + 0.78f * lam;
            float sp = lam * lam;
            sp *= sp;
            sp *= sp;                   /* ^8 */
            sp *= street ? 18 : 40;
            float r = (street ? 196 : 222) * shade + sp, g = (street ? 96 : 108) * shade + sp * 0.8f,
                  b = (street ? 44 : 42) * shade + sp * 0.6f;
            r += (34 - r) * seam;
            g += (20 - g) * seam;
            b += (12 - b) * seam;
            uint16_t col = rgbf(r, g, b);
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, col, (uint32_t)(cov * 255));
        }
    }
}

static void draw_shadow(bas_t *f, const dst_t *d)
{
    fill_ellipse(d, f->shx, f->shy, f->shrx, f->shry, 2.0f, 0, f->sha);
}

/* The net's knots on screen: the rim's, a ring halfway down (a half step
 * round, so the strands make diamonds) and the bottom's. The swing after a
 * basket stretches it and sways its bottom. */
typedef struct { float x, y, a; } knot_t;

static void net_knots(const bas_t *f, knot_t top[NET_N], knot_t mid[NET_N], knot_t bot[NET_N])
{
    float t = f->net_t, amp = f->net_amp * expf(-4.0f * t);
    float stretch = 1.0f + 0.32f * amp * cosf(10.0f * t);
    float sway = 5.0f * amp * sinf(13.0f * t);
    float bulge = 1.0f + 0.16f * amp * expf(-8.0f * t);
    float L = f->net_px * stretch;
    for (int i = 0; i < NET_N; i++) {
        float a = (i + 0.5f) * 2 * FC_PI / NET_N, am = a + FC_PI / NET_N;
        top[i] = (knot_t){ f->rcx + f->rrx * cosf(a), f->rcy + f->rry * sinf(a), a };
        mid[i] = (knot_t){ f->rcx + sway * 0.45f + f->rrx * 0.80f * bulge * cosf(am),
                           f->rcy + L * 0.5f + f->rry * 0.8f * sinf(am), am };
        bot[i] = (knot_t){ f->rcx + sway + f->rrx * 0.56f * cosf(a),
                           f->rcy + L + f->rry * 0.56f * sinf(a), a };
    }
}

static rect_t hoop_box(const bas_t *f)
{
    return (rect_t){ (int)(f->rcx - f->rrx - 12), (int)(f->rcy - f->rry - 6),
                     (int)(f->rcx + f->rrx + 13), (int)(f->rcy + f->net_px * 1.4f + 8) };
}

/* The rim as an elliptical ring, its back half (front=false) or its front. */
static void draw_rim(bas_t *f, const dst_t *d, bool front)
{
    float rx = f->rrx, ry = f->rry, cx = f->rcx, cy = f->rcy;
    const float th = 3.4f;
    if (!clip_meets(d, cx - rx - 4, cy - ry - 4, cx + rx + 4, cy + ry + 4)) return;
    int x0 = LV_MAX(d->c.x0, (int)floorf(cx - rx - 4)), x1 = LV_MIN(d->c.x1, (int)ceilf(cx + rx + 4));
    int y0 = LV_MAX(d->c.y0, (int)floorf(front ? cy - 2 : cy - ry - 4));
    int y1 = LV_MIN(d->c.y1, (int)ceilf(front ? cy + ry + 4 : cy + 2));
    uint32_t base = f->cfg.street ? 0xC24A1E : 0xE8541C;
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy;
        if (front ? dy < -1.5f : dy > 1.5f) continue;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx;
            float u = dx / rx, v = dy / ry;
            float q = sqrtf(u * u + v * v);
            if (q < 1e-3f) continue;
            float gx = u / rx, gy = v / ry;
            float dist = (q - 1) * q / sqrtf(gx * gx + gy * gy);    /* px off the ellipse */
            float cov = clampf(th / 2 + 0.5f - fabsf(dist), 0, 1);
            if (cov <= 0) continue;
            /* the halves overlap a little at the sides: blend them */
            float side = clampf((front ? dy : -dy) / 1.5f * 0.5f + 0.5f, 0, 1);
            /* lit from above: the top of the tube lighter */
            float lit = clampf(0.75f - dist / th * 0.6f, 0.35f, 1.15f) * (front ? 1.0f : 0.78f);
            uint16_t c = rgb_scaled(base, lit);
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, c, (uint32_t)(cov * side * 255));
        }
    }
}

/* The net's strands, the back ones (behind the ball) or the front ones. */
static void draw_net(bas_t *f, const dst_t *d, bool front)
{
    rect_t b = hoop_box(f);
    if (!clip_meets(d, b.x0, b.y0, b.x1, b.y1)) return;
    knot_t top[NET_N], mid[NET_N], bot[NET_N];
    net_knots(f, top, mid, bot);
    bool chain = f->cfg.street;
    uint16_t col = chain ? fc_rgb(196, 200, 206) : fc_rgb(246, 246, 244);
    uint32_t al = front ? (chain ? 230 : 215) : (chain ? 120 : 105);
    float w = chain ? 1.5f : 1.25f;
    for (int i = 0; i < NET_N; i++) {
        int j = (i + 1) % NET_N;
        /* the two strands from the rim to this middle knot, and from it down */
        const knot_t *ends[4][2] = {
            { &top[i], &mid[i] }, { &top[j], &mid[i] }, { &mid[i], &bot[i] }, { &mid[i], &bot[j] },
        };
        for (int k = 0; k < 4; k++) {
            const knot_t *a = ends[k][0], *c = ends[k][1];
            /* the strand's angle round the rim, across the wrap */
            float aa = a->a, ca = c->a;
            if (ca - aa > FC_PI) aa += 2 * FC_PI;
            else if (aa - ca > FC_PI) ca += 2 * FC_PI;
            bool is_front = sinf((aa + ca) * 0.5f) > 0;
            if (is_front != front) continue;
            seg(d, a->x, a->y, c->x, c->y, w, col, al);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Presenting                                                                 */
/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
static void bench(bas_t *f, int rows)
{
    if (!f->bench) return;
    f->b_frames++;
    f->b_rows += (uint32_t)rows;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - f->b_t0 >= 2000) {
        printf("[basquet] %u frames drawn in 2 s, %u rows a frame\n", f->b_frames,
               f->b_frames ? f->b_rows / f->b_frames : 0);
        f->b_frames = f->b_rows = 0;
        f->b_t0 = now;
    }
}
#endif

/* Sends rows y0..y1 of the canvas: to the panel when nothing is over the
 * face, through LVGL otherwise. */
static void present_rows(bas_t *f, int x0, int y0, int x1, int y1)
{
    y0 = LV_MAX(0, y0);
    y1 = LV_MIN(H, y1);
    x0 = LV_MAX(0, x0);
    x1 = LV_MIN(W, x1);
    if (y0 >= y1 || x0 >= x1) return;
#ifdef AOS_SIM_BUILTIN
    bench(f, y1 - y0);
#endif
    if (f->strip[0] && aos_watchface_can_blit()) {
        int y = y0;
        for (; y < y1; y += STRIP) {
            int rows = LV_MIN(STRIP, y1 - y);
            uint16_t *buf = f->strip[f->flip ^= 1];
            const uint16_t *src = f->big + y * W;
            for (int i = 0; i < rows * W; i++) {
                uint16_t v = src[i];
                buf[i] = (uint16_t)((v >> 8) | (v << 8));
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= y1) return;
        y0 = y;
    }
    lv_area_t a = { x0, y0, x1 - 1, y1 - 1 };
    lv_obj_invalidate_area(f->canvas, &a);
}

/* Whether the ball is in the hoop or behind its front edge, so the front of
 * the rim and the net go over it. */
static bool ball_in_hoop(const bas_t *f)
{
    return f->z > f->rim_z - f->rim_r - BALL_R * 0.5f && fabsf(f->x) < f->rim_r + BALL_R &&
           f->y < RIM_Y + BALL_R * 1.6f && f->y > RIM_Y - NET_L - BALL_R;
}

/* Rect r of the lit scene made again in 'big': the court, then what moves. */
static void compose(bas_t *f, rect_t r)
{
    r.x0 = LV_MAX(0, r.x0);
    r.y0 = LV_MAX(0, r.y0);
    r.x1 = LV_MIN(W, r.x1);
    r.y1 = LV_MIN(H, r.y1);
    if (r.x0 >= r.x1 || r.y0 >= r.y1) return;
    for (int y = r.y0; y < r.y1; y++) {
        memcpy(f->big + y * W + r.x0, f->bg + y * W + r.x0, (size_t)(r.x1 - r.x0) * 2);
    }
    dst_t d = { f->big, r };
    draw_shadow(f, &d);
    draw_rim(f, &d, false);
    draw_net(f, &d, false);
    if (ball_in_hoop(f)) {
        draw_ball(f, &d);
        draw_net(f, &d, true);
        draw_rim(f, &d, true);
    } else {
        draw_net(f, &d, true);
        draw_rim(f, &d, true);
        draw_ball(f, &d);
    }
    if (f->ban_on && r.y0 < SB_Y + SB_H) {
        draw_banner(f, &d);
    }
}

static rect_t ball_box(float sx, float sy, float sr)
{
    return (rect_t){ (int)(sx - sr) - 2, (int)(sy - sr) - 2, (int)(sx + sr) + 3, (int)(sy + sr) + 3 };
}

static rect_t shadow_box(float x, float y, float rx)
{
    int ry = (int)(rx * 0.30f);
    return (rect_t){ (int)(x - rx) - 4, (int)y - ry - 4, (int)(x + rx) + 5, (int)y + ry + 5 };
}

static rect_t runion(rect_t a, rect_t b)
{
    return (rect_t){ LV_MIN(a.x0, b.x0), LV_MIN(a.y0, b.y0), LV_MAX(a.x1, b.x1), LV_MAX(a.y1, b.y1) };
}

static bool roverlap(rect_t a, rect_t b)
{
    return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

/* Composes and sends what changed; rectangles that meet go as one. */
static void flush(bas_t *f, rect_t *rs, int n)
{
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (roverlap(rs[i], rs[j])) {
                rs[i] = runion(rs[i], rs[j]);
                rs[j] = rs[--n];
                j = i;
            }
        }
    }
    for (int i = 0; i < n; i++) {
        compose(f, rs[i]);
    }
    for (int i = 0; i < n; i++) {
        present_rows(f, rs[i].x0, rs[i].y0, rs[i].x1, rs[i].y1);
    }
}

static void build_bg(bas_t *f)
{
    hoop_geometry(f);
    dst_t d = { f->bg, { 0, 0, W, H } };
    if (f->cfg.street) {
        draw_street(f, &d);
    } else {
        draw_stands(f, &d);
    }
    draw_floor(f, &d);
    draw_pole(f, &d);
    draw_backboard(f, &d);
    draw_board(f, &d, SB_Y, false);
}

/* the scoreboard drawn again in bg, over what is behind it */
static void board_to_bg(bas_t *f)
{
    dst_t d = { f->bg, { 0, 0, W, SB_Y + SB_H + 1 } };
    if (f->cfg.street) {
        draw_street(f, &d);
    } else {
        draw_stands(f, &d);
    }
    draw_backboard(f, &d);
    draw_board(f, &d, SB_Y, false);
}

static void mark_drawn(bas_t *f)
{
    f->d_sx = f->sx;
    f->d_sy = f->sy;
    f->d_sr = f->sr;
    f->d_shx = f->shx;
    f->d_shy = f->shy;
    f->d_shrx = f->shrx;
}

static void render_all(bas_t *f)
{
    if (f->aod) {
        for (int i = 0; i < W * H; i++) f->big[i] = 0;
        dst_t d = { f->big, { 0, 0, W, H } };
        draw_board(f, &d, SB_Y_AOD, true);
    } else {
        ball_screen(f);
        compose(f, (rect_t){ 0, 0, W, H });
        mark_drawn(f);
    }
    present_rows(f, 0, 0, W, H);
}

/* -------------------------------------------------------------------------- */
/* Sound                                                                      */
/* -------------------------------------------------------------------------- */

static void snd_stop(bas_t *f)
{
    if (f->snd_open) {
        aos_hal_spk_close();
        f->snd_open = false;
    }
}

/* An arena's cheer: noise through two band-passes, a quick swell and a fade,
 * and a surge in it. */
static void snd_chunk(bas_t *f, int16_t *out, int n)
{
    for (int i = 0; i < n; i++) {
        float t = (f->snd_pos + i) / (float)SND_RATE;
        float env = t < 0.15f ? t / 0.15f : t < 1.1f ? 1.0f : clampf(1 - (t - 1.1f) / 1.3f, 0, 1);
        env *= env;
        float surge = 0.80f + 0.20f * sinf(t * 8.3f) * sinf(t * 2.9f + 0.6f);
        float w = fc_randf(&f->snd_seed) * 2 - 1;
        f->lp1 += (w - f->lp1) * 0.45f;
        f->lp2 += (f->lp1 - f->lp2) * 0.11f;
        float band = f->lp1 - f->lp2;
        f->lp3 += (w - f->lp3) * 0.18f;
        f->env_n += (fabsf(f->lp3) - f->env_n) * 0.002f;
        float v = band * 1.7f + f->lp3 * (0.6f + 0.8f * f->env_n);
        float s = v * env * surge * 15000.0f;
        out[i] = (int16_t)clampf(s, -30000, 30000);
    }
    f->snd_pos += n;
}

static void snd_pump(bas_t *f)
{
    if (f->snd_open) {
        int16_t buf[SND_CHUNK];
        int guard = 0;
        while (f->snd_pos < SND_LEN && aos_hal_spk_queued() < SND_AHEAD && guard++ < 24) {
            int n = LV_MIN(SND_CHUNK, SND_LEN - f->snd_pos);
            snd_chunk(f, buf, n);
            if (aos_hal_spk_write(buf, n) <= 0) break;
        }
        if (f->snd_pos >= SND_LEN && aos_hal_spk_queued() <= 0) {
            snd_stop(f);
        }
    }
    if (!f->snd_open && f->say_pending) {
        f->say_pending = false;
        aos_hal_say(_("¡Canasta!"));
    }
}

static void sound_basket(bas_t *f)
{
    f->say_pending = f->cfg.voice;
    if (f->cfg.sound && !f->snd_open && !aos_hal_spk_is_open()) {
        if (aos_hal_spk_open(SND_RATE)) {
            f->snd_open = true;
            f->snd_pos = 0;
            f->lp1 = f->lp2 = f->lp3 = f->env_n = 0;
        }
    }
    snd_pump(f);
}

static void thud(bas_t *f, int hz, int ms)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!f->cfg.sound || f->snd_open || (int)(now - (uint32_t)f->last_sound_ms) < 80) return;
    f->last_sound_ms = (int)now;
    aos_hal_beep(hz, ms);
}

/* -------------------------------------------------------------------------- */
/* The play                                                                   */
/* -------------------------------------------------------------------------- */

static void ball_reset_turn(bas_t *f)
{
    memset(f->m, 0, sizeof(f->m));
    /* turned so the seams cross a little off the centre */
    float a = 0.45f, c = cosf(a), s = sinf(a), b = 0.3f, cb = cosf(b), sb = sinf(b);
    /* about y, then about x */
    float ry[3][3] = { { c, 0, s }, { 0, 1, 0 }, { -s, 0, c } };
    float rx[3][3] = { { 1, 0, 0 }, { 0, cb, -sb }, { 0, sb, cb } };
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            f->m[i][j] = rx[i][0] * ry[0][j] + rx[i][1] * ry[1][j] + rx[i][2] * ry[2][j];
        }
    }
}

/* The ball turns by its spin for dt. */
static void ball_turn(bas_t *f, float dt)
{
    float w = sqrtf(f->wx * f->wx + f->wy * f->wy + f->wz * f->wz);
    float ang = w * dt;
    if (ang < 1e-4f) return;
    float ax = f->wx / w, ay = f->wy / w, az = f->wz / w;
    float c = cosf(ang), s = sinf(ang), t = 1 - c;
    float q[3][3] = {
        { t * ax * ax + c,      t * ax * ay - s * az, t * ax * az + s * ay },
        { t * ax * ay + s * az, t * ay * ay + c,      t * ay * az - s * ax },
        { t * ax * az - s * ay, t * ay * az + s * ax, t * az * az + c },
    };
    float r[3][3];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i][j] = q[i][0] * f->m[0][j] + q[i][1] * f->m[1][j] + q[i][2] * f->m[2][j];
        }
    }
    memcpy(f->m, r, sizeof(r));
    if (++f->ortho >= 40) {
        f->ortho = 0;
        for (int j = 0; j < 3; j++) {
            for (int k = 0; k < j; k++) {
                float dd = 0;
                for (int i = 0; i < 3; i++) dd += f->m[i][j] * f->m[i][k];
                for (int i = 0; i < 3; i++) f->m[i][j] -= dd * f->m[i][k];
            }
            float n = 0;
            for (int i = 0; i < 3; i++) n += f->m[i][j] * f->m[i][j];
            n = 1.0f / sqrtf(n);
            for (int i = 0; i < 3; i++) f->m[i][j] *= n;
        }
    }
}

static void net_swing(bas_t *f, float amp)
{
    float now = f->net_amp * expf(-4.0f * f->net_t);
    if (amp > now) {
        f->net_amp = amp;
        f->net_t = 0;
    }
}

static void basket(bas_t *f)
{
    f->scored = true;
    f->goal = true;
    f->goal_ms = 0;
    f->ban_on = false;
    f->streak++;
    f->streak_dirty = true;
    net_swing(f, 1.0f);
#ifdef AOS_SIM_BUILTIN
    printf("[basquet] basket%s, %d in a row\n", f->touched ? "" : " (clean)", f->streak);
#endif
    banner_text(f);
    sound_basket(f);
}

/* The rim: the nearest point of its circle, and the ball off it. */
static void hit_rim(bas_t *f)
{
    float dx = f->x, dz = f->z - f->rim_z;
    float hd = sqrtf(dx * dx + dz * dz);
    float ux = hd > 1e-4f ? dx / hd : 0, uz = hd > 1e-4f ? dz / hd : -1;
    float qx = ux * f->rim_r, qz = f->rim_z + uz * f->rim_r;
    float ex = f->x - qx, ey = f->y - RIM_Y, ez = f->z - qz;
    float dist = sqrtf(ex * ex + ey * ey + ez * ez), lim = BALL_R + RIM_T;
    if (dist >= lim || dist < 1e-5f) return;
    float nx = ex / dist, ny = ey / dist, nz = ez / dist;
    f->x = qx + nx * lim;
    f->y = RIM_Y + ny * lim;
    f->z = qz + nz * lim;
    float vn = f->vx * nx + f->vy * ny + f->vz * nz;
    if (vn < 0) {
        f->vx -= (1 + E_RIM) * vn * nx;
        f->vy -= (1 + E_RIM) * vn * ny;
        f->vz -= (1 + E_RIM) * vn * nz;
        /* and the rim takes some of what slides along it */
        f->vx *= 0.88f;
        f->vy *= 0.92f;
        f->vz *= 0.88f;
        if (vn < -0.5f) {
            thud(f, 1250, 30);
            net_swing(f, 0.3f);
        }
        if (!f->scored) f->touched = true;
    }
}

static void collide(bas_t *f, float py)
{
    const float R = BALL_R;
    /* the floor */
    if (f->y < R) {
        f->y = R;
        if (f->vy < 0) {
            if (f->vy < -0.45f) {
                if (f->vy < -1.2f) thud(f, 140, 30);
                f->vy = -f->vy * E_FLOOR;
            } else {
                f->vy = 0;
            }
        }
    }
    /* the sides, the near end */
    if (f->x < -X_SIDE + R) { f->x = -X_SIDE + R; if (f->vx < 0) f->vx = -f->vx * 0.5f; }
    if (f->x > X_SIDE - R) { f->x = X_SIDE - R; if (f->vx > 0) f->vx = -f->vx * 0.5f; }
    if (f->z < Z_NEAR + R) { f->z = Z_NEAR + R; if (f->vz < 0) f->vz = -f->vz * 0.5f; }
    /* the backboard, and the plane it is in: over it or beside it the ball
     * comes back as if off the stanchion's padding */
    if (f->z > f->bd_z - R) {
        bool on = fabsf(f->x) < BD_W + R * 0.5f && f->y > BD_Y0 - R * 0.5f && f->y < BD_Y1 + R * 0.5f;
        f->z = f->bd_z - R;
        if (f->vz > 0) {
            if (on && f->vz > 0.6f) thud(f, 300, 30);
            f->vz = -f->vz * (on ? E_BOARD : 0.4f);
            f->vx *= 0.92f;
            if (on && !f->scored) f->touched = true;
        }
    }
    hit_rim(f);
    /* through the hoop: from over the rim's plane to under it, inside */
    float dx = f->x, dz = f->z - f->rim_z;
    float hd = sqrtf(dx * dx + dz * dz);
    if (!f->scored && f->state == ST_FLIGHT && py >= RIM_Y && f->y < RIM_Y && hd < f->rim_r) {
        basket(f);
    }
    /* in the net: it slows the ball and keeps it in */
    if (f->scored && f->y < RIM_Y && f->y > RIM_Y - NET_L && hd < f->rim_r + 0.02f) {
        float u = (RIM_Y - f->y) / NET_L;
        float rn = LV_MAX(0.02f, f->rim_r * (1 - 0.40f * u) - R * 0.6f);
        if (hd > rn && hd > 1e-4f) {
            f->x = dx / hd * rn;
            f->z = f->rim_z + dz / hd * rn;
            float vr = (f->vx * dx + f->vz * dz) / hd;
            if (vr > 0) {
                f->vx -= vr * dx / hd;
                f->vz -= vr * dz / hd;
            }
        }
    }
}

/* The tilt, against the reference, along the floor's x: m/s^2. */
static float tilt_acc(bas_t *f)
{
    float tx = f->grav.x - f->bx;
    float m = fabsf(tx);
    if (m <= TILT_DEAD) return 0;
    return (tx > 0 ? m - TILT_DEAD : -(m - TILT_DEAD)) * TILT_G;
}

static bool on_floor(const bas_t *f)
{
    return f->y <= BALL_R + 0.002f && fabsf(f->vy) < 0.3f;
}

static void physics(bas_t *f, float dt)
{
    float ax = 0;
    bool floor = on_floor(f);
    if (f->state == ST_REST) {
        ax = tilt_acc(f);
        /* against the end of its stretch the tilt pushes nothing */
        if ((f->x <= -HOME_X + 0.001f && ax < 0) || (f->x >= HOME_X - 0.001f && ax > 0)) ax = 0;
        float hs = sqrtf(f->vx * f->vx + f->vz * f->vz);
        if (floor && hs < REST_V && fabsf(ax) < REST_A) {
            f->vx = f->vy = f->vz = 0;
            f->y = BALL_R;
            f->wx = f->wy = f->wz = 0;
            f->moving = false;
            f->home_x = f->x;
            return;
        }
    }
    f->moving = true;
    if (f->state == ST_FLIGHT) {
        f->flight_ms += (uint32_t)(dt * 1000);
        if (!floor && f->flight_ms > FLIGHT_MAX) {
            /* stuck, wedged between the back of the rim and the board as
             * real balls get: a knock frees it */
            f->vz -= 0.6f;
            f->vy += 0.8f;
            f->flight_ms = FLIGHT_MAX - 1500;
        }
        /* the throw is over once it lies on the floor */
        if (floor && f->flight_ms > 500) {
            f->state = ST_RETURN;
            if (!f->scored && f->streak) {
                f->streak = 0;
                f->streak_dirty = true;
            }
#ifdef AOS_SIM_BUILTIN
            if (f->bench) printf("[basquet] %s, rolling back\n", f->scored ? "in" : "missed");
#endif
        }
    }
    if (f->state == ST_RETURN && floor) {
        /* rolling back to where it was thrown from */
        float ex = f->home_x - f->x, ez = -f->z;
        float dist = sqrtf(ex * ex + ez * ez);
        if (dist < 0.015f) {
            f->x = f->home_x;
            f->z = 0;
            f->vx = f->vz = 0;
            f->state = ST_REST;
        } else {
            float sp = LV_MIN(1.9f, dist * 2.4f + 0.15f);
            float k = LV_MIN(1.0f, dt * 5.0f);
            f->vx += (ex / dist * sp - f->vx) * k;
            f->vz += (ez / dist * sp - f->vz) * k;
        }
    }
    float sp = sqrtf(f->vx * f->vx + f->vy * f->vy + f->vz * f->vz);
    int n = (int)(sp * dt / 0.025f) + 1;
    if (n > 16) n = 16;
    float h = dt / n;
    for (int i = 0; i < n; i++) {
        float py = f->y;
        f->vy -= GRAV * h;
        if (f->state == ST_REST) f->vx += ax * h;
        if (on_floor(f) && f->state != ST_RETURN) {
            float hs = sqrtf(f->vx * f->vx + f->vz * f->vz);
            if (hs > 0) {
                float dec = ROLL_DECEL * h + DRAG * hs * h;
                float k = hs > dec ? (hs - dec) / hs : 0;
                f->vx *= k;
                f->vz *= k;
            }
        }
        if (f->scored && f->y < RIM_Y && f->y > RIM_Y - NET_L) {
            /* the net holds it back */
            float k = expf(-7.0f * h);
            f->vx *= k;
            f->vz *= k;
            f->vy *= expf(-2.2f * h);
        }
        f->x += f->vx * h;
        f->y += f->vy * h;
        f->z += f->vz * h;
        collide(f, py);
    }
    if (f->state == ST_REST) {
        /* tilted aside: as far as the lane lets it */
        if (f->x < -HOME_X) { f->x = -HOME_X; if (f->vx < 0) f->vx = 0; }
        if (f->x > HOME_X) { f->x = HOME_X; if (f->vx > 0) f->vx = 0; }
    }
    /* the spin: rolling on the floor, free in the air */
    if (on_floor(f)) {
        float k = LV_MIN(1.0f, dt * 12.0f);
        f->wx += (-f->vz / BALL_R - f->wx) * k;
        f->wy += (0 - f->wy) * k;
        f->wz += (f->vx / BALL_R - f->wz) * k;
    }
    ball_turn(f, dt);
}

/* The speed that drops a ball thrown from where it is, at ANGLE, through
 * the rim: a little past its middle, since a ball that comes down on the
 * middle at this angle still catches the front of the rim. */
#define AIM_PAST    0.03f

static float ideal_speed(const bas_t *f)
{
    float c = cosf(ANGLE), t = tanf(ANGLE);
    float dz = f->rim_z + AIM_PAST - f->z, dy = RIM_Y - f->y;
    float den = 2 * c * c * (dz * t - dy);
    return den > 0.01f ? sqrtf(GRAV * dz * dz / den) : 5.0f;
}

/* What the difficulty leaves of an error 'e' (a fraction, or m/s): k of it
 * near the ideal, more and more of it further off, all of it from 'w' on. */
static float help(float e, float w, float k)
{
    float u = LV_MIN(1.0f, fabsf(e) / w);
    return e * (k + (1 - k) * u * u);
}

/* A throw from the swipe: true if it was one. */
static bool shoot(bas_t *f, int x1, int y1, uint32_t t1)
{
    float dxp = (float)(x1 - f->px), up = (float)(f->py - y1);
    uint32_t dur = LV_MAX(1u, t1 - f->down_ms);
    if (up < 30 || up < fabsf(dxp) * 0.8f) return false;
    /* the finger's speed over its last 80 ms */
    float vrel = 0;
    for (int i = 0; i < f->hn; i++) {
        if (t1 - f->ht[i] <= 80 && t1 - f->ht[i] >= 12) {
            vrel = (float)(f->hy[i] - y1) * 1000.0f / (float)(t1 - f->ht[i]);
            break;
        }
    }
    float vavg = up * 1000.0f / (float)dur;
    float spd = LV_MAX(vrel, vavg);
    float q = 0.5f * clampf(spd / 1800.0f, 0, 1.4f) + 0.5f * clampf(up / 220.0f, 0, 1.4f);
    float v = V_MIN + V_SPAN * q;
    float aim = dxp / up;
    aim = fabsf(aim) < 0.05f ? 0 : aim > 0 ? aim - 0.05f : aim + 0.05f;
    aim = clampf(aim, -0.7f, 0.7f);
    /* the help: towards the throw that goes in */
    int lv = LV_CLAMP(0, f->cfg.level, 2);
    float vi = ideal_speed(f);
    float vh = vi * (1 + help((v - vi) / vi, LEVEL[lv].w, LEVEL[lv].k));
    float c = cosf(ANGLE), s = sinf(ANGLE);
    float vz = vh * c;
    float vx = vz * aim * K_AIM;
    float vxi = -f->x / ((f->rim_z + AIM_PAST - f->z) / (vi * c));
    float vxh = vxi + help(vx - vxi, HELP_VX, LEVEL[lv].k);
#ifdef AOS_SIM_BUILTIN
    printf("[basquet] throw: %.0f px up in %u ms (%.0f px/s), q %.2f, %.2f m/s -> %.2f (ideal %.2f), "
           "aim %.2f vx %.2f -> %.2f\n", up, dur, spd, q, v, vh, vi, aim, vx, vxh);
#endif
    f->vx = vxh;
    f->vy = vh * s;
    f->vz = vz;
    /* backspin: the top turning back towards us */
    f->wx = 2.2f * 2 * FC_PI;
    f->wy = 0;
    f->wz = vxh / BALL_R * 0.3f;
    f->state = ST_FLIGHT;
    f->flight_ms = 0;
    f->scored = f->touched = false;
    f->home_x = f->x;
    f->moving = true;
    thud(f, 220, 25);
    return true;
}

static void dribble(bas_t *f)
{
    if (f->state != ST_REST || !on_floor(f)) return;
    f->vy = 2.4f;
    f->moving = true;
#ifdef AOS_SIM_BUILTIN
    printf("[basquet] dribble\n");
#endif
    thud(f, 140, 25);
}

static void streak_save(bas_t *f)
{
    if (!f->streak_dirty) return;
    f->streak_dirty = false;
    aos_hal_pref_set_i32(PREF_STREAK, f->streak);
}

static void ball_home(bas_t *f)
{
    f->state = ST_REST;
    f->x = f->home_x;
    f->y = BALL_R;
    f->z = 0;
    f->vx = f->vy = f->vz = 0;
    f->wx = f->wy = f->wz = 0;
    f->moving = false;
}

/* -------------------------------------------------------------------------- */

static void gestures(bas_t *f, bool block)
{
    if (f->blocked != block) {
        f->blocked = block;
        aos_ui_block_gestures(block);
    }
}

static void frame(void *ctx, uint32_t dt_ms)
{
    bas_t *f = ctx;
    if (!f || f->aod) {
        return;
    }
    uint32_t ms = LV_MIN(dt_ms, 60u);
    float dt = ms / 1000.0f;
    rect_t rs[6];
    int n = 0;

    /* a stroke the face holds that never ended (the picker took the
     * release): let the system have its swipes back */
    if (f->blocked && (uint32_t)aos_hal_uptime_ms() - f->touch_ms > 4000) {
        gestures(f, false);
        f->down = f->mine = false;
    }

    bool busy = f->moving || f->goal;
    f->imu_acc += ms;
#ifdef AOS_SIM_BUILTIN
    if (f->still) return;
#endif
    if (busy || f->imu_acc >= 200) {
        float k = LV_MIN(1.0f, f->imu_acc / 90.0f);
        fc_grav_update(&f->grav, k);
        float kb = LV_MIN(1.0f, f->imu_acc / 1000.0f / BASE_TAU);
        f->bx += (f->grav.x - f->bx) * kb;
        f->by += (f->grav.y - f->by) * kb;
        f->imu_acc = 0;
        physics(f, busy ? dt : 0.033f);
#ifdef AOS_SIM_BUILTIN
        static int bn;
        if (f->bench && ++bn % 30 == 0) {
            printf("[basquet] g %.2f ref %.2f ball %.2f,%.2f,%.2f v %.2f,%.2f,%.2f st %d mv %d\n", f->grav.x, f->bx,
                   f->x, f->y, f->z, f->vx, f->vy, f->vz, f->state, f->moving);
        }
#endif
    }

    if (f->goal) {
        uint32_t was = f->goal_ms;
        f->goal_ms += ms;
        snd_pump(f);
        bool on = f->goal_ms < GOAL_MS && (f->goal_ms / BLINK_MS) % 2 == 0;
        if (on != f->ban_on || was == 0) {
            f->ban_on = on;
            rs[n++] = (rect_t){ SB_X0, 0, SB_X1, SB_Y + SB_H };
        }
        if (f->goal_ms >= GOAL_MS) {
            f->goal = false;
            f->ban_on = false;
        }
    } else if (f->snd_open || f->say_pending) {
        snd_pump(f);
    }
    if (f->streak != f->last_streak && !f->ban_on) {
        board_text(f, false);
        board_to_bg(f);
        rs[n++] = (rect_t){ 0, 0, W, SB_Y + SB_H + 1 };
    }

    if (f->net_amp > 0) {
        f->net_t += dt;
        if (f->net_amp * expf(-4.0f * f->net_t) < 0.02f) {
            f->net_amp = 0;
        }
        rs[n++] = hoop_box(f);
    }

    ball_screen(f);
    if (fabsf(f->sx - f->d_sx) >= 0.4f || fabsf(f->sy - f->d_sy) >= 0.4f || fabsf(f->sr - f->d_sr) >= 0.2f) {
        rs[n++] = runion(ball_box(f->d_sx, f->d_sy, f->d_sr), ball_box(f->sx, f->sy, f->sr));
        rs[n++] = runion(shadow_box(f->d_shx, f->d_shy, f->d_shrx), shadow_box(f->shx, f->shy, f->shrx));
        mark_drawn(f);
    }
    if (n) flush(f, rs, n);
}

#ifdef AOS_SIM_BUILTIN
/* BASQUET_SWEEP=1: throws at speeds round the ideal, without the help, and
 * prints which go in (the help's windows are tuned on this). */
static void sweep(bas_t *f)
{
    bool snd = f->cfg.sound;
    f->cfg.sound = false;
    for (int lv = 0; lv < 3; lv++) {
        f->cfg.level = lv;
        hoop_geometry(f);
        for (int side = 0; side < 2; side++) {
            char line[160];
            int n = 0;
            for (int i = -15; i <= 15; i++) {
                ball_home(f);
                f->home_x = f->x = 0;
                float vi = ideal_speed(f), c = cosf(ANGLE);
                float v = side ? vi : vi * (1 + i * 0.01f);
                float vxi = 0.0f + (side ? i * 0.01f : 0);
                f->vx = vxi;
                f->vy = v * sinf(ANGLE);
                f->vz = v * c;
                f->state = ST_FLIGHT;
                f->flight_ms = 0;
                f->scored = f->touched = false;
                for (int k = 0; k < 600 && f->state == ST_FLIGHT; k++) physics(f, 1 / 60.0f);
                line[n++] = f->scored ? (f->touched ? 'o' : 'O') : '.';
            }
            line[n] = '\0';
            printf("[basquet] sweep level %d, %s -15..+15: %s\n", lv, side ? "vx cm/s" : "speed %", line);
        }
    }
    f->cfg.sound = snd;
    f->streak = 0;
    ball_home(f);
}
#endif

static void *create(lv_obj_t *root)
{
    bas_t *f = lv_malloc_zeroed(sizeof(bas_t));
    if (!f) {
        return NULL;
    }
    f->root = root;
    f->big = malloc(W * H * sizeof(uint16_t));          /* PSRAM, 330 KB */
    f->bg = malloc(W * H * sizeof(uint16_t));           /* 330 KB */
    if (!f->big || !f->bg) {
        free(f->big);
        free(f->bg);
        lv_free(f);
        return NULL;
    }
    /* the two strips the panel takes, 15 KB each, in PSRAM like the rest
     * (face_common.h). Without them the face goes through LVGL. */
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        f->strip[i] = heap_caps_malloc(W * STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!f->strip[0] || !f->strip[1]) {
        heap_caps_free(f->strip[0]);
        heap_caps_free(f->strip[1]);
        f->strip[0] = f->strip[1] = NULL;
    }
#endif
    f->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(f->canvas, f->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(f->canvas, 0, 0);
    lv_image_set_antialias(f->canvas, false);
    lv_obj_remove_flag(f->canvas, LV_OBJ_FLAG_CLICKABLE);
    f->snd_seed = 0xBA5CE7u;
    cfg_load(f);
    f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    fc_grav_update(&f->grav, 1.0f);
    f->bx = f->grav.x;
    f->by = f->grav.y;
    ball_reset_turn(f);
    ball_home(f);
    int32_t v;
    if (aos_hal_pref_get_i32(PREF_STREAK, &v) && v > 0 && v < 10000) {
        f->streak = (int)v;
    }
    f->last_streak = -1;
#ifdef AOS_SIM_BUILTIN
    f->bench = getenv("BASQUET_BENCH") != NULL;
    f->b_t0 = (uint32_t)aos_hal_uptime_ms();
    const char *e = getenv("BASQUET_BALL");
    if (e) {
        float x, y, z;
        if (sscanf(e, "%f,%f,%f", &x, &y, &z) == 3) {
            f->x = x;
            f->y = y;
            f->z = z;
            f->state = ST_FLIGHT;
            f->still = true;
            f->moving = false;
        }
    }
    if (getenv("BASQUET_RACHA")) {
        f->streak = atoi(getenv("BASQUET_RACHA"));
    }
#endif
#ifdef AOS_SIM_BUILTIN
    if (getenv("BASQUET_SWEEP")) {
        int lv = f->cfg.level;
        sweep(f);
        f->cfg.level = lv;
    }
#endif
    board_text(f, true);
    build_bg(f);
#ifdef AOS_SIM_BUILTIN
    if (getenv("BASQUET_CANASTA")) {
        banner_text(f);
        f->ban_on = true;
    }
    if (getenv("BASQUET_NET")) {
        f->net_amp = 1.0f;
        f->net_t = (float)atof(getenv("BASQUET_NET"));
    }
    e = getenv("BASQUET_THROW");
    if (e) {
        /* a throw at 'k' times the ideal speed, sideways at vx, seen 'ms'
         * after it left: a picture of its flight */
        float k, vx;
        int at;
        if (sscanf(e, "%f,%f,%d", &k, &vx, &at) == 3) {
            bool snd = f->cfg.sound, voice = f->cfg.voice;
            f->cfg.sound = f->cfg.voice = false;
            float vi = ideal_speed(f);
            f->vx = vx;
            f->vy = vi * k * sinf(ANGLE);
            f->vz = vi * k * cosf(ANGLE);
            f->wx = 2.2f * 2 * FC_PI;
            f->state = ST_FLIGHT;
            for (int t = 0; t < at; t += 10) {
                physics(f, 0.010f);
                if (f->net_amp > 0) f->net_t += 0.010f;
                if (f->goal) f->goal_ms += 10;
            }
            f->cfg.sound = snd;
            f->cfg.voice = voice;
            f->say_pending = false;
            f->ban_on = f->goal && f->goal_ms < GOAL_MS && (f->goal_ms / BLINK_MS) % 2 == 0;
            f->still = true;
            f->moving = false;
            printf("[basquet] the throw after %d ms: %.2f %.2f %.2f\n", at, f->x, f->y, f->z);
        }
    }
#endif
    render_all(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    bas_t *f = ctx;
    if (!f) {
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!f->aod && up - f->cfg_ms > 10000) {
        f->cfg_ms = up;
        if (cfg_load(f)) {
            board_text(f, true);
            build_bg(f);
            render_all(f);
            return;
        }
    }
    if (f->ban_on || !board_text(f, false)) {
        return;
    }
    if (f->aod) {
        dst_t d = { f->big, { 0, SB_Y_AOD, W, SB_Y_AOD + SB_H } };
        fill_rect(&d, 0, SB_Y_AOD, W, SB_Y_AOD + SB_H, 0, 255);
        draw_board(f, &d, SB_Y_AOD, true);
        present_rows(f, SB_X0, SB_Y_AOD, SB_X1, SB_Y_AOD + SB_H);
        return;
    }
    board_to_bg(f);
    rect_t r = { 0, 0, W, SB_Y + SB_H + 1 };
    flush(f, &r, 1);
}

static void set_aod(void *ctx, bool aod)
{
    bas_t *f = ctx;
    if (!f || f->aod == aod) {
        return;
    }
    f->aod = aod;
    if (aod) {
        snd_stop(f);
        f->say_pending = false;
        f->goal = false;
        f->ban_on = false;
        f->net_amp = 0;
        if (f->state != ST_REST && !f->scored && f->streak) {
            f->streak = 0;              /* a throw left in the air is a miss */
            f->streak_dirty = true;
        }
        ball_home(f);
        f->down = f->mine = false;
        gestures(f, false);
        streak_save(f);
    } else {
        f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        if (cfg_load(f)) {
            build_bg(f);
        }
        /* the posture it is held in now is level */
        f->grav.primed = false;
        fc_grav_update(&f->grav, 1.0f);
        f->bx = f->grav.x;
        f->by = f->grav.y;
    }
    board_text(f, true);
    if (!aod) {
        board_to_bg(f);
    }
    render_all(f);
}

static void hist_push(bas_t *f, int x, int y, uint32_t t)
{
    if (f->hn == HIST) {
        memmove(f->hx, f->hx + 1, (HIST - 1) * sizeof(f->hx[0]));
        memmove(f->hy, f->hy + 1, (HIST - 1) * sizeof(f->hy[0]));
        memmove(f->ht, f->ht + 1, (HIST - 1) * sizeof(f->ht[0]));
        f->hn--;
    }
    f->hx[f->hn] = (int16_t)x;
    f->hy[f->hn] = (int16_t)y;
    f->ht[f->hn] = t;
    f->hn++;
}

/* A stroke is the face's only if it lands on the resting ball: then the
 * swipes are held off until it lifts, and a swipe up throws. A short still
 * touch on the ball dribbles. Anything else, and the long press with the
 * finger still, stay the system's. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    bas_t *f = ctx;
    if (!f || f->aod) {
        return false;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    switch (what) {
    case AOS_FACE_TOUCH_PRESS: {
        f->down = true;
        f->px = x;
        f->py = y;
        f->pmax = 0;
        f->down_ms = f->touch_ms = now;
        f->hn = 0;
        hist_push(f, x, y, now);
        /* the ball and a column over it (a quick flick is first seen
         * already on its way up), but not under it: a swipe up from the
         * bottom edge is still the launcher's */
        f->mine = f->state == ST_REST && abs(x - (int)f->sx) < TOUCH_R &&
                  y > f->sy - TOUCH_UP && y <= f->sy + f->sr;
        if (f->mine) gestures(f, true);
#ifdef AOS_SIM_BUILTIN
        if (f->bench) printf("[basquet] press %d,%d: %s\n", x, y, f->mine ? "the ball" : "not the ball");
#endif
        return false;
    }
    case AOS_FACE_TOUCH_MOVE:
        if (f->down) {
            int m = LV_MAX(abs(x - f->px), abs(y - f->py));
            if (m > f->pmax) f->pmax = m;
            hist_push(f, x, y, now);
            f->touch_ms = now;
        }
        return false;
    case AOS_FACE_TOUCH_RELEASE:
        if (f->down && f->mine) {
            if (now - f->down_ms < TAP_MS && f->pmax < TAP_PX) {
                dribble(f);
                f->tap_ms = now;
            } else if (f->state == ST_REST) {
                shoot(f, x, y, now);
            }
        }
        f->down = f->mine = false;
        gestures(f, false);
        return false;
    case AOS_FACE_TOUCH_TAP:
        /* the tap that dribbled, arriving late */
        return f->tap_ms && now - f->tap_ms < 800;
    case AOS_FACE_TOUCH_LONG:
        /* a slow swipe on the ball is still a throw; a finger held still is
         * the picker's */
        if (f->down && f->mine && f->pmax >= TAP_PX) {
            return true;
        }
        f->down = f->mine = false;
        gestures(f, false);
        return false;
    default:
        return false;
    }
}

static void destroy(void *ctx)
{
    bas_t *f = ctx;
    if (!f) {
        return;
    }
    gestures(f, false);
    snd_stop(f);
    streak_save(f);
    fc_mask_free(&f->m_hh);
    fc_mask_free(&f->m_mm);
    fc_mask_free(&f->m_date);
    fc_mask_free(&f->m_home);
    fc_mask_free(&f->m_away);
    fc_mask_free(&f->m_streak);
    fc_mask_free(&f->m_ban);
#ifndef AOS_SIM_BUILTIN
    if (f->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        while ((uint32_t)aos_hal_uptime_ms() - t0 < 3) {
        }
        heap_caps_free(f->strip[0]);
        heap_caps_free(f->strip[1]);
    }
#endif
    /* the canvas goes with the root; its buffer is ours */
    free(f->big);
    free(f->bg);
    lv_free(f);
}

static bool basquet_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Básquet");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = FRAME_MS;
    return true;
}

AOS_FACE_ENTRY(basquet_get);
