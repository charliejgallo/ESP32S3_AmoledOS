/*
 * AmoledOS - Football: a pitch seen from above, a ball, and the time on the
 * stadium's scoreboard.
 *
 * The pitch fills the screen under the stands: grass mown in stripes, the
 * white lines, a goal at the top and one at the bottom. The scoreboard over
 * the stands is the time, the hours as the home side's goals and the minutes
 * as the visitors' ("10 - 25" at 10:25), the teams' shirts beside it and the
 * date under it.
 *
 * The ball:
 *   - a tap kicks it away from the finger; the nearer the tap, the harder.
 *     The kick goes on the finger's RELEASE when the touch was short and
 *     still, not on the TAP the host sends 300 ms later (it waits for a
 *     second tap): a kick has to answer at once. A long press is still the
 *     picker's, the double tap too, and a swipe up or down still the
 *     launcher's and the control centre's: the face takes none of them;
 *   - tilting the watch rolls it, against the grass's rolling resistance;
 *     it bounces off the sides, the goal lines and the posts;
 *   - "level" is however the watch is held, not a fixed axis: the gravity of
 *     the moment the screen lit is the reference, and it follows the
 *     gravity slowly (6 s), so on the wrist, in the hand or flat on a table
 *     the ball rests until the watch is tipped from there. A tip under
 *     about 5 degrees does not start it (the grass holds it).
 *   - in a goal: "GOAL!" in the watch's language blinks on the scoreboard
 *     for three and a half seconds, the crowd roars on the speaker (noise
 *     made here, streamed through aos_hal_spk_*) and, with the commentator
 *     on, the watch shouts it with its voice (aos_hal_say, v0.25.0: false
 *     and silent without a voice on the card). Then the ball goes back to
 *     the centre spot.
 *   - with the keepers on, one in each goal walks from post to post while
 *     the ball is in play, and the ball bounces off him.
 *
 * The drawing, at the screen's resolution: the pitch, the stands and the
 * scoreboard are drawn once into 'bg' (PSRAM); the canvas 'big' (PSRAM) is
 * that plus what moves. A frame takes the rectangles that changed (the ball
 * and its shadow where they were and where they are, a keeper, the
 * scoreboard while it blinks), copies 'bg' into them, draws the ball, the
 * keepers and the nets over the copy, and sends only those rows: straight to
 * the panel when nothing is over the face (aos_watchface_can_blit), through
 * LVGL otherwise. With the ball still, the keepers standing and nothing
 * blinking, frame() reads the IMU five times a second and draws nothing.
 *
 * The ball is a sphere with its twelve pentagons: it keeps an orientation
 * that turns as it rolls (the axis across its motion, the angle the
 * distance over the radius), and each pixel looks up whether its point on
 * the sphere falls on a pentagon. Lit from the top left, with a highlight.
 * By day one shadow; at night the four floodlights give it four faint ones.
 *
 * Dimmed: black, the scoreboard alone in the middle, in grey.
 *
 * Settings: face_futbol.cfg beside the face, key=value lines written by its
 * page in the portal (/face_futbol):
 *   local=#rrggbb, local2=#rrggbb, local_d=liso|rayas|franja|banda|mitades
 *   visita=#rrggbb, visita2=#rrggbb, visita_d=...      the two shirts
 *   cancha=dia|noche          the pitch by day, or at night under floodlights
 *   arquero=0|1               the keepers
 *   sonido=0|1                the kicks, the posts and the crowd
 *   relator=0|1               the commentator's shout
 * Read when the face is made, when the screen lights and every 10 s.
 *
 * The NVS keeps where the ball was left ("futbol_pos"), written when the
 * face goes away or the screen dims, only if it moved.
 *
 * In the simulator: FUTBOL_BALL="x,y" puts the ball there, FUTBOL_GOL=1
 * shows the scoreboard's goal, FUTBOL_KEEPERS="x,x" places the keepers,
 * FUTBOL_BENCH=1 prints the rows a frame sends. getenv() is NULL on the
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

#define FACE_ID     "face.futbol"
#define CFG_FILE    "face_futbol.cfg"
#define PREF_POS    "futbol_pos"
#define W           FC_W
#define H           FC_H
#define STRIP       20              /* rows a blit takes at a time */
#define FRAME_MS    33

/* ---- the pitch ---------------------------------------------------------- */
#define STAND_H     100             /* the stands, behind the scoreboard */
#define LX0         36              /* the touchlines */
#define LX1         332
#define GT          124             /* the goal lines */
#define GB          424
#define MIDY        ((GT + GB) / 2)
#define CX          (W / 2)
#define PL          136             /* the posts */
#define PR          232
#define NET_D       22              /* how deep the net is */
#define POST_R      3.0f
#define BALL_R      10.0f
#define WX0         12              /* the boards the ball bounces off */
#define WX1         356
#define BOX_W       110             /* half the penalty area's width */
#define BOX_D       60
#define SIX_W       62              /* half the goal area's width */
#define SIX_D       20
#define SPOT_D      42
#define CIRCLE_R    38

/* ---- the scoreboard ----------------------------------------------------- */
#define SB_X0       50
#define SB_X1       318
#define SB_Y        8               /* lit */
#define SB_H        84
#define SB_Y_AOD    ((H - SB_H) / 2)

/* ---- the play ----------------------------------------------------------- */
#define TILT_G      1300.0f         /* px/s^2 for a tilt of 1 g */
#define TILT_DEAD   0.03f           /* g of tilt that is noise */
#define ROLL_DECEL  55.0f           /* the grass, px/s^2 */
#define DRAG        0.35f           /* and some more, /s */
#define REST_V      6.0f            /* slower than this it may stop */
#define REST_A      70.0f           /* if the tilt pushes less than this */
#define BASE_TAU    6.0f            /* s, the reference following gravity */
#define BOUNCE      0.62f
#define KICK_MAX    1150.0f
#define KICK_MIN    260.0f
#define KICK_REACH  210.0f          /* px from the ball's edge */
#define TAP_MS      350             /* a kick: shorter than this... */
#define TAP_PX      14              /* ...and moving less */
#define GOAL_MS     3600            /* the celebration */
#define BLINK_MS    300
#define KEEP_A      33.0f           /* a keeper's walk, each side of the centre */
#define KEEP_W      14.0f           /* half his reach, arms out */
#define KEEP_R      6.0f
#define KEEP_IDLE   2500            /* ms the keepers walk after the ball stops */
#define KEEP_DY     12

/* ---- the crowd ---------------------------------------------------------- */
#define SND_RATE    16000
#define SND_LEN     (SND_RATE * 27 / 10)    /* 2.7 s */
#define SND_AHEAD   (SND_RATE / 4)
#define SND_CHUNK   320

typedef enum { PAT_SOLID, PAT_STRIPES, PAT_BAND, PAT_SASH, PAT_HALVES } pat_t;

typedef struct {
    uint32_t c1, c2;
    pat_t    pat;
} kit_t;

typedef struct {
    kit_t home, away;
    bool  night, keepers, sound, voice;
} cfg_t;

typedef struct { int x0, y0, x1, y1; } rect_t;

typedef struct {
    lv_obj_t  *root, *canvas;
    uint16_t  *big, *bg;            /* W x H, PSRAM */
    uint16_t  *strip[2];
    int        flip;
    cfg_t      cfg;
    char       cfg_sig[320];
    uint32_t   cfg_ms;
    bool       aod;

    /* the ball */
    float      x, y, vx, vy;
    float      m[3][3];             /* its orientation, body to world */
    int        ortho;
    float      dx, dy;              /* where it was drawn */
    bool       moving;
    bool       pos_dirty;

    /* the tilt */
    fc_grav_t  grav;
    float      bx, by, bz;          /* the reference */
    uint32_t   imu_acc;

    /* the keepers */
    float      kph;                 /* their walk's phase */
    float      kx[2], kdx[2];       /* now, and where drawn; [0] top */
    float      kv[2];
    uint32_t   idle_ms;             /* since the ball stopped */

    /* the touch */
    bool       down;
    int        px, py, pmax;
    uint32_t   down_ms, kick_ms;

    /* the goal */
    bool       goal;                /* celebrating */
    int        goal_side;           /* 0 top, 1 bottom */
    uint32_t   goal_ms;
    bool       gol_on;              /* "GOAL!" shown now */
    fc_mask_t  m_gol;

    /* the scoreboard's text */
    fc_mask_t  m_hh, m_mm, m_date;
    char       last_hhmm[8], last_date[24];

    /* the crowd */
    bool       snd_open;
    int        snd_pos;
    float      lp1, lp2, lp3, env_n;
    uint32_t   snd_seed;
    bool       say_pending;
    int        last_sound_ms;

    uint32_t   seed;
#ifdef AOS_SIM_BUILTIN
    bool       bench;
    uint32_t   b_t0, b_frames, b_rows;
#endif
} fut_t;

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

static pat_t parse_pat(const char *v)
{
    if (strcmp(v, "rayas") == 0) return PAT_STRIPES;
    if (strcmp(v, "franja") == 0) return PAT_BAND;
    if (strcmp(v, "banda") == 0) return PAT_SASH;
    if (strcmp(v, "mitades") == 0) return PAT_HALVES;
    return PAT_SOLID;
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
    /* sky blue and white stripes at home, red with white away */
    c->home = (kit_t){ 0x6CACE4, 0xFFFFFF, PAT_STRIPES };
    c->away = (kit_t){ 0xD62828, 0xFFFFFF, PAT_SOLID };
    c->night = false;
    c->keepers = false;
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
            if (strcmp(k, "local") == 0) parse_hex(v, &c->home.c1);
            else if (strcmp(k, "local2") == 0) parse_hex(v, &c->home.c2);
            else if (strcmp(k, "local_d") == 0) c->home.pat = parse_pat(v);
            else if (strcmp(k, "visita") == 0) parse_hex(v, &c->away.c1);
            else if (strcmp(k, "visita2") == 0) parse_hex(v, &c->away.c2);
            else if (strcmp(k, "visita_d") == 0) c->away.pat = parse_pat(v);
            else if (strcmp(k, "cancha") == 0) c->night = strcmp(v, "noche") == 0;
            else if (strcmp(k, "arquero") == 0) c->keepers = atoi(v) != 0;
            else if (strcmp(k, "sonido") == 0) c->sound = atoi(v) != 0;
            else if (strcmp(k, "relator") == 0) c->voice = atoi(v) != 0;
        }
        line = next;
    }
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(fut_t *f)
{
    char txt[320];
    cfg_read(txt, sizeof(txt));
    if (f->cfg_sig[0] && strcmp(txt[0] ? txt : "-", f->cfg_sig) == 0) {
        return false;
    }
    snprintf(f->cfg_sig, sizeof(f->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &f->cfg);
    return true;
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

static inline int luma(uint32_t hex)
{
    return (int)(((hex >> 16) & 255) * 3 + ((hex >> 8) & 255) * 6 + (hex & 255)) / 10;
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

static inline void blend_px(const dst_t *d, int x, int y, uint16_t col, uint32_t a)
{
    if (x < d->c.x0 || x >= d->c.x1 || y < d->c.y0 || y >= d->c.y1 || !a) return;
    uint16_t *p = d->buf + y * W + x;
    *p = fc_mix(*p, col, a);
}

/* A filled circle, its edge antialiased; 'soft' widens the edge (shadows). */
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

static void fill_ellipse(const dst_t *d, float cx, float cy, float rx, float ry, uint16_t col, uint32_t alpha)
{
    int x0 = LV_MAX(d->c.x0, (int)floorf(cx - rx - 1)), x1 = LV_MIN(d->c.x1, (int)ceilf(cx + rx + 1));
    int y0 = LV_MAX(d->c.y0, (int)floorf(cy - ry - 1)), y1 = LV_MIN(d->c.y1, (int)ceilf(cy + ry + 1));
    float rmin = LV_MIN(rx, ry);
    for (int y = y0; y < y1; y++) {
        float dy = (y + 0.5f - cy) / ry;
        for (int x = x0; x < x1; x++) {
            float dx = (x + 0.5f - cx) / rx;
            float q = sqrtf(dx * dx + dy * dy);
            float cov = clampf((1 - q) * rmin + 0.5f, 0, 1);
            if (cov <= 0) continue;
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, col, (uint32_t)(cov * alpha));
        }
    }
}

/* A horizontal capsule: the segment (xa..xb, y) widened by r. */
static void fill_hcapsule(const dst_t *d, float xa, float xb, float y0f, float r, float soft,
                          uint16_t col, uint32_t alpha)
{
    float e = r + soft + 1;
    int x0 = LV_MAX(d->c.x0, (int)floorf(xa - e)), x1 = LV_MIN(d->c.x1, (int)ceilf(xb + e));
    int y0 = LV_MAX(d->c.y0, (int)floorf(y0f - e)), y1 = LV_MIN(d->c.y1, (int)ceilf(y0f + e));
    float k = 1.0f / (soft + 1);
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - y0f;
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f;
            float dx = px < xa ? px - xa : px > xb ? px - xb : 0;
            float dist = sqrtf(dx * dx + dy * dy);
            float cov = clampf((r + 0.5f - dist) * k + (soft > 0 ? 0.5f : 0), 0, 1);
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

/* A ring of width 2 round (cx, cy), where keep(x, y) says. */
static void ring(const dst_t *d, float cx, float cy, float r, uint16_t col, uint32_t alpha,
                 bool (*keep)(float x, float y))
{
    float e = r + 2;
    int x0 = LV_MAX(d->c.x0, (int)floorf(cx - e)), x1 = LV_MIN(d->c.x1, (int)ceilf(cx + e));
    int y0 = LV_MAX(d->c.y0, (int)floorf(cy - e)), y1 = LV_MIN(d->c.y1, (int)ceilf(cy + e));
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx;
            float dist = sqrtf(dx * dx + dy * dy);
            float cov = clampf(1.5f - fabsf(dist - r), 0, 1);
            if (cov <= 0 || (keep && !keep(x + 0.5f, y + 0.5f))) continue;
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, col, (uint32_t)(cov * alpha));
        }
    }
}

/* A text mask (face_common.h) at (x, y): the glyph's alpha, through an LED
 * board's grid when 'led' (every third row and column dark). */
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
/* The pitch: drawn once into bg                                              */
/* -------------------------------------------------------------------------- */

static bool keep_top_arc(float x, float y) { (void)x; return y > GT + BOX_D; }
static bool keep_bot_arc(float x, float y) { (void)x; return y < GB - BOX_D; }
static bool keep_c_tl(float x, float y) { return x >= LX0 && y >= GT; }
static bool keep_c_tr(float x, float y) { return x <= LX1 && y >= GT; }
static bool keep_c_bl(float x, float y) { return x >= LX0 && y <= GB; }
static bool keep_c_br(float x, float y) { return x <= LX1 && y <= GB; }

/* How bright the floodlights leave a point, at night: four towers beyond the
 * corners. */
static float flood(float x, float y)
{
    static const float TX[4] = { -40, W + 40, -40, W + 40 };
    static const float TY[4] = { 40, 40, H + 30, H + 30 };
    float l = 0.22f;
    for (int i = 0; i < 4; i++) {
        float dx = x - TX[i], dy = y - TY[i];
        l += 0.50f / (1.0f + (dx * dx + dy * dy) * (1.0f / (170.0f * 170.0f)));
    }
    return l * 0.9f;
}

static void draw_grass(fut_t *f, dst_t *d)
{
    bool night = f->cfg.night;
    /* two greens, the mower's stripes across the pitch */
    const float A[3] = { 78, 156, 62 }, B[3] = { 66, 138, 52 };
    for (int y = LV_MAX(STAND_H, d->c.y0); y < d->c.y1; y++) {
        int s = (int)floorf((y - GT) * 14.0f / (GB - GT));
        const float *g = (s & 1) ? B : A;
        uint16_t *row = d->buf + y * W;
        for (int x = d->c.x0; x < d->c.x1; x++) {
            float k = 1.0f;
            if (night) {
                k = flood((float)x, (float)y);
            }
            /* the run-off beyond the lines a little darker */
            if (x < LX0 - 3 || x > LX1 + 3 || y < GT - 3 || y > GB + 3) k *= 0.9f;
            uint32_t h = hash2(x, y);
            float n = (float)((int)(h & 15) - 7) * 0.9f;
            /* blades: a faint streak along the stripe */
            n += (float)((int)((h >> 8) & 3) - 1) * 1.2f;
            int r = (int)(g[0] * k + n * 0.5f), gg = (int)(g[1] * k + n), b = (int)(g[2] * k + n * 0.4f);
            row[x] = fc_rgb((uint8_t)LV_CLAMP(0, r, 255), (uint8_t)LV_CLAMP(0, gg, 255),
                            (uint8_t)LV_CLAMP(0, b, 255));
        }
    }
}

static void draw_lines(fut_t *f, dst_t *d)
{
    uint16_t c = f->cfg.night ? fc_rgb(236, 242, 250) : fc_rgb(246, 248, 240);
    uint32_t a = 220;
    /* the outline and the halfway line */
    fill_rect(d, LX0, GT - 1, LX1 + 1, GT + 1, c, a);
    fill_rect(d, LX0, GB - 1, LX1 + 1, GB + 1, c, a);
    fill_rect(d, LX0 - 1, GT - 1, LX0 + 1, GB + 1, c, a);
    fill_rect(d, LX1 - 1, GT - 1, LX1 + 1, GB + 1, c, a);
    fill_rect(d, LX0, MIDY - 1, LX1, MIDY + 1, c, a);
    ring(d, CX, MIDY, CIRCLE_R, c, a, NULL);
    fill_circle(d, CX, MIDY, 2.5f, 0, c, 240);
    for (int s = 0; s < 2; s++) {
        int gy = s ? GB : GT, dir = s ? -1 : 1;
        int by = gy + dir * BOX_D, sy = gy + dir * SIX_D;
        /* the penalty area */
        fill_rect(d, CX - BOX_W - 1, LV_MIN(gy, by) - 1, CX - BOX_W + 1, LV_MAX(gy, by) + 1, c, a);
        fill_rect(d, CX + BOX_W - 1, LV_MIN(gy, by) - 1, CX + BOX_W + 1, LV_MAX(gy, by) + 1, c, a);
        fill_rect(d, CX - BOX_W, by - 1, CX + BOX_W, by + 1, c, a);
        /* the goal area */
        fill_rect(d, CX - SIX_W - 1, LV_MIN(gy, sy) - 1, CX - SIX_W + 1, LV_MAX(gy, sy) + 1, c, a);
        fill_rect(d, CX + SIX_W - 1, LV_MIN(gy, sy) - 1, CX + SIX_W + 1, LV_MAX(gy, sy) + 1, c, a);
        fill_rect(d, CX - SIX_W, sy - 1, CX + SIX_W, sy + 1, c, a);
        /* the spot and the arc */
        float spy = gy + dir * SPOT_D;
        fill_circle(d, CX, spy, 2.0f, 0, c, 240);
        ring(d, CX, spy, 32, c, a, s ? keep_bot_arc : keep_top_arc);
    }
    /* the corners */
    ring(d, LX0, GT, 8, c, a, keep_c_tl);
    ring(d, LX1, GT, 8, c, a, keep_c_tr);
    ring(d, LX0, GB, 8, c, a, keep_c_bl);
    ring(d, LX1, GB, 8, c, a, keep_c_br);
}

/* The stands behind the scoreboard: rows of seats and the crowd in both
 * teams' colours, the home end on the left. */
static void draw_stands(fut_t *f, dst_t *d)
{
    bool night = f->cfg.night;
    float k = night ? 0.42f : 1.0f;
    uint16_t base = rgb_scaled(0x3A3D45, k), seat = rgb_scaled(0x30333A, k);
    for (int y = d->c.y0; y < LV_MIN(STAND_H, d->c.y1); y++) {
        uint16_t *row = d->buf + y * W;
        uint16_t c = (y % 6 == 5) ? seat : base;
        for (int x = d->c.x0; x < d->c.x1; x++) row[x] = c;
    }
    uint32_t pal[8] = {
        f->cfg.home.c1, f->cfg.home.c2, f->cfg.away.c1, f->cfg.away.c2,
        0xE8E4DA, 0x2A2A30, 0xC89A78, 0x8A6248,
    };
    uint32_t seed = 0x5EED5u;
    for (int y = 3; y < STAND_H - 8; y += 6) {
        for (int x = 2; x < W - 2; x += 4) {
            uint32_t r = fc_rand(&seed);
            if ((r & 7) < 2) continue;              /* an empty seat */
            int pick = (int)((r >> 3) & 7);
            /* the home fans on the left, the visitors on the right */
            bool home_end = x < W / 2;
            if (pick < 4) pick = home_end ? (pick & 1) : 2 + (pick & 1);
            uint16_t col = rgb_scaled(pal[pick], k * (0.62f + 0.38f * ((r >> 8) & 255) / 255.0f));
            int ox = (int)((r >> 16) & 1);
            fill_rect(d, x + ox, y, x + ox + 3, y + 3, col, 255);
            /* a head */
            fill_rect(d, x + ox + 1, y - 1, x + ox + 2, y, rgb_scaled(pal[6 + ((r >> 20) & 1)], k), 255);
            if (night && ((r >> 24) & 63) == 0) {
                fill_rect(d, x + ox + 1, y, x + ox + 2, y + 1, fc_rgb(255, 255, 240), 255);
            }
        }
    }
    /* at night, the floodlights' banks in the stands' corners */
    if (night) {
        static const int BX[2] = { 26, W - 26 };
        for (int i = 0; i < 2; i++) {
            fill_circle(d, BX[i], 44, 30, 16, fc_rgb(120, 116, 96), 70);
            fill_circle(d, BX[i], 44, 16, 8, fc_rgb(255, 248, 220), 90);
            fill_rect(d, BX[i] - 12, 36, BX[i] + 12, 52, fc_rgb(40, 40, 44), 255);
            for (int y = 38; y < 51; y += 4) {
                for (int x = BX[i] - 10; x < BX[i] + 10; x += 4) {
                    fill_rect(d, x, y, x + 3, y + 3, fc_rgb(255, 252, 232), 255);
                }
            }
        }
    }
    /* the boards along the touch of the stands */
    for (int y = STAND_H - 6; y < STAND_H; y++) {
        if (y < d->c.y0 || y >= d->c.y1) continue;
        uint16_t *row = d->buf + y * W;
        for (int x = d->c.x0; x < d->c.x1; x++) {
            bool home_end = x < W / 2;
            uint32_t col = home_end ? f->cfg.home.c1 : f->cfg.away.c1;
            float kk = (y == STAND_H - 6) ? 0.9f : 0.45f;
            row[x] = rgb_scaled(col, kk * (night ? 0.8f : 1.0f));
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The scoreboard                                                             */
/* -------------------------------------------------------------------------- */

/* A shirt seen from the front, (u, v) in -0.5..0.5 of its box: inside? */
static bool shirt_in(float u, float v)
{
    float au = fabsf(u);
    if (v < -0.46f || v > 0.46f) return false;
    /* the neck */
    float nu = u, nv = v + 0.50f;
    if (nu * nu + nv * nv < 0.13f * 0.13f) return false;
    /* the body */
    if (au < 0.30f && v > -0.42f) return true;
    /* the sleeves: from the shoulder out and down */
    if (v < -0.42f + (au - 0.30f) * 0.5f) return false;
    if (au < 0.50f && v < -0.10f + (au - 0.30f) * 0.6f) return true;
    return false;
}

static bool shirt_second(const kit_t *k, float u, float v)
{
    float au = fabsf(u);
    bool sleeve = au >= 0.30f;
    switch (k->pat) {
    case PAT_STRIPES: return ((int)floorf((u + 0.5f) / 0.12f) & 1) != 0;
    case PAT_BAND:    return v > -0.08f && v < 0.12f && !sleeve;
    case PAT_SASH:    return fabsf(u + v * 0.95f) < 0.11f;
    case PAT_HALVES:  return u > 0;
    default:          return sleeve && v < -0.24f + (au - 0.30f) * 0.6f && au > 0.43f;
    }
}

static void draw_shirt(const dst_t *d, const kit_t *k, int cx, int cy, int size, float dim)
{
    uint16_t c1 = rgb_scaled(k->c1, dim), c2 = rgb_scaled(k->c2, dim);
    /* a line round it, so a black shirt on the black board shows */
    uint16_t edge = rgb_scaled(0x8A8A92, dim);
    int x0 = cx - size / 2, y0 = cy - size / 2;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int in = 0, sec = 0, near = 0;
            for (int sy = 0; sy < 3; sy++) {
                for (int sx = 0; sx < 3; sx++) {
                    float u = (x + (sx + 0.5f) / 3) / size - 0.5f, v = (y + (sy + 0.5f) / 3) / size - 0.5f;
                    if (shirt_in(u, v)) {
                        in++;
                        sec += shirt_second(k, u, v);
                    } else {
                        float e = 1.5f / size;
                        near += shirt_in(u + e, v) || shirt_in(u - e, v) || shirt_in(u, v + e) || shirt_in(u, v - e);
                    }
                }
            }
            if (near) blend_px(d, x0 + x, y0 + y, edge, (uint32_t)(near * 160 / 9));
            if (in) {
                uint16_t c = fc_mix(c1, c2, (uint32_t)(sec * 255 / in));
                blend_px(d, x0 + x, y0 + y, c, (uint32_t)(in * 255 / 9));
            }
        }
    }
}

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
            /* the inside, as far in from the edge as the rounding allows */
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

static uint16_t led_col(bool dim)
{
    return dim ? fc_rgb(150, 150, 150) : fc_rgb(255, 196, 64);
}

/* The scoreboard at oy: the time as the score, the shirts, the date. */
static void draw_board(fut_t *f, const dst_t *d, int oy, bool dim)
{
    panel(d, oy, dim ? fc_rgb(4, 4, 5) : fc_rgb(12, 12, 15),
          dim ? fc_rgb(48, 48, 52) : fc_rgb(78, 80, 90), 2);
    /* the LED board's dark grid */
    if (!dim) {
        fill_rect(d, SB_X0 + 46, oy + 6, SB_X1 - 46, oy + 62, fc_rgb(20, 20, 24), 255);
        for (int y = oy + 6; y < oy + 62; y++) {
            for (int x = SB_X0 + 46; x < SB_X1 - 46; x++) {
                if (x % 3 != 2 && y % 3 != 2) blend_px(d, x, y, fc_rgb(28, 26, 24), 255);
            }
        }
    }
    float k = dim ? 0.38f : 1.0f;
    draw_shirt(d, &f->cfg.home, SB_X0 + 28, oy + 36, 36, k);
    draw_shirt(d, &f->cfg.away, SB_X1 - 28, oy + 36, 36, k);
    uint16_t lc = led_col(dim);
    int cy = oy + 34;
    if (f->m_hh.a) {
        /* the glyphs sit 2 px in from the mask's sides */
        blend_mask(d, &f->m_hh, CX - 14 - (f->m_hh.w - 2), cy - f->m_hh.h / 2, lc, !dim);
    }
    if (f->m_mm.a) {
        blend_mask(d, &f->m_mm, CX + 14 - 2, cy - f->m_mm.h / 2, lc, !dim);
    }
    /* the dash: an en dash is not in the fonts */
    for (int y = cy - 2; y < cy + 3; y++) {
        for (int x = CX - 7; x < CX + 7; x++) {
            blend_px(d, x, y, lc, (!dim && (x % 3 == 2 || y % 3 == 2)) ? 50 : 255);
        }
    }
    if (f->m_date.a) {
        blend_mask(d, &f->m_date, CX - f->m_date.w / 2, oy + 72 - f->m_date.h / 2,
                   dim ? fc_rgb(100, 100, 100) : fc_rgb(150, 150, 156), false);
    }
}

/* The scoring side's colour, light enough to read on black. */
static uint16_t side_col(const fut_t *f)
{
    /* home attacks the top goal */
    const kit_t *k = f->goal_side == 0 ? &f->cfg.home : &f->cfg.away;
    uint32_t c = luma(k->c1) >= 70 ? k->c1 : luma(k->c2) >= 70 ? k->c2 : 0xFFFFFF;
    return fc_hex(c);
}

/* "GOAL!" over the scoreboard, in its place: big, on the LED grid, the
 * border in the scorers' colour. */
static void draw_gol(fut_t *f, const dst_t *d)
{
    panel(d, SB_Y, fc_rgb(12, 12, 15), side_col(f), 3);
    for (int y = SB_Y + 4; y < SB_Y + SB_H - 4; y++) {
        for (int x = SB_X0 + 6; x < SB_X1 - 6; x++) {
            if (x % 3 != 2 && y % 3 != 2) blend_px(d, x, y, fc_rgb(30, 27, 22), 255);
        }
    }
    if (f->m_gol.a) {
        blend_mask(d, &f->m_gol, CX - f->m_gol.w / 2, SB_Y + SB_H / 2 - f->m_gol.h / 2 + 1,
                   fc_rgb(255, 226, 80), true);
    }
}

/* Makes the score and the date's masks again if the minute or the day
 * changed. Returns whether they did. */
static bool board_text(fut_t *f, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%d:%02d", now.tm_hour, now.tm_min);
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);
    if (!force && strcmp(hhmm, f->last_hhmm) == 0 && strcmp(date, f->last_date) == 0) {
        return false;
    }
    snprintf(f->last_hhmm, sizeof(f->last_hhmm), "%s", hhmm);
    snprintf(f->last_date, sizeof(f->last_date), "%s", date);
    char hh[4], mm[4];
    snprintf(hh, sizeof(hh), "%d", now.tm_hour);
    snprintf(mm, sizeof(mm), "%02d", now.tm_min);
    fc_mask_text(&f->m_hh, f->root, hh, aos_font_huge, 1.05f, 0, 0, 0xFFFF, false);
    fc_mask_text(&f->m_mm, f->root, mm, aos_font_huge, 1.05f, 0, 0, 0xFFFF, false);
    fc_mask_text(&f->m_date, f->root, date, aos_font_small, 1.0f, 0, 0, 0xFFFF, false);
    return true;
}

static void gol_text(fut_t *f)
{
    const char *t = _("¡GOL!");
    lv_point_t size;
    lv_text_get_size(&size, t, aos_font_huge, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    float s = 1.4f;
    if (size.x * s > SB_X1 - SB_X0 - 30) s = (SB_X1 - SB_X0 - 30) / (float)size.x;
    fc_mask_text(&f->m_gol, f->root, t, aos_font_huge, s, 0, 0, 0xFFFF, false);
}

/* -------------------------------------------------------------------------- */
/* What moves                                                                 */
/* -------------------------------------------------------------------------- */

/* The twelve pentagons' centres: an icosahedron's vertices, three by three
 * as six axes (each with its opposite). */
static const float PENT[6][3] = {
    { 0.0f,  0.5257311f,  0.8506508f }, { 0.0f,  0.5257311f, -0.8506508f },
    { 0.5257311f,  0.8506508f, 0.0f },  { 0.5257311f, -0.8506508f, 0.0f },
    { 0.8506508f, 0.0f,  0.5257311f },  { -0.8506508f, 0.0f,  0.5257311f },
};

static void draw_ball(fut_t *f, const dst_t *d)
{
    const float R = BALL_R, cx = f->x, cy = f->y;
    int x0 = LV_MAX(d->c.x0, (int)floorf(cx - R - 1)), x1 = LV_MIN(d->c.x1, (int)ceilf(cx + R + 1));
    int y0 = LV_MAX(d->c.y0, (int)floorf(cy - R - 1)), y1 = LV_MIN(d->c.y1, (int)ceilf(cy + R + 1));
    /* the light, up and to the left, towards the viewer (z is into the
     * glass) */
    const float lx = -0.42f, ly = -0.52f, lz = -0.74f;
    const float (*m)[3] = f->m;
    bool night = f->cfg.night;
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
            /* into the ball's own frame: the transpose */
            float bx = m[0][0] * nx + m[1][0] * ny + m[2][0] * nz;
            float by = m[0][1] * nx + m[1][1] * ny + m[2][1] * nz;
            float bz = m[0][2] * nx + m[1][2] * ny + m[2][2] * nz;
            float best = 0;
            for (int i = 0; i < 6; i++) {
                float dt = fabsf(bx * PENT[i][0] + by * PENT[i][1] + bz * PENT[i][2]);
                if (dt > best) best = dt;
            }
            float patch = clampf((best - 0.922f) * 40.0f, 0, 1);
            float lam = nx * lx + ny * ly + nz * lz;
            if (lam < 0) lam = 0;
            float shade = 0.42f + 0.62f * lam;
            float sp = lam * lam;
            sp *= sp;
            sp *= sp;
            sp *= sp;                   /* ^16 */
            float base = 238 - 206 * patch;
            float r = base * shade + sp * 70, g = base * shade + sp * 70, b = (base - 4 * (1 - patch)) * shade + sp * 70;
            if (night) {
                r *= 0.94f;
                g *= 0.96f;
            }
            uint16_t col = fc_rgb((uint8_t)clampf(r, 0, 255), (uint8_t)clampf(g, 0, 255), (uint8_t)clampf(b, 0, 255));
            uint16_t *p = d->buf + y * W + x;
            *p = fc_mix(*p, col, (uint32_t)(cov * 255));
        }
    }
}

static void draw_shadows(fut_t *f, const dst_t *d)
{
    if (f->cfg.night) {
        static const float OX[4] = { 6, -6, 6, -6 }, OY[4] = { 5, 5, -5, -5 };
        for (int i = 0; i < 4; i++) {
            fill_circle(d, f->x + OX[i], f->y + OY[i], BALL_R - 1, 2.5f, 0, 70);
        }
    } else {
        fill_circle(d, f->x + 5, f->y + 6, BALL_R - 0.5f, 2.5f, 0, 120);
    }
    if (f->cfg.keepers) {
        for (int s = 0; s < 2; s++) {
            float ky = s ? GB - KEEP_DY : GT + KEEP_DY;
            fill_hcapsule(d, f->kx[s] - KEEP_W + 3, f->kx[s] + KEEP_W + 3, ky + 4, 5, 2, 0, 80);
        }
    }
}

/* A keeper from above: arms out, gloves, the shirt, the head. */
static void draw_keepers(fut_t *f, const dst_t *d)
{
    if (!f->cfg.keepers) return;
    static const uint32_t KIT[2] = { 0xF2D21B, 0xFF7A1A };
    for (int s = 0; s < 2; s++) {
        float kx = f->kx[s], ky = s ? GB - KEEP_DY : GT + KEEP_DY;
        uint16_t c = fc_hex(KIT[s]), dark = rgb_scaled(KIT[s], 0.7f);
        fill_hcapsule(d, kx - KEEP_W + 2, kx + KEEP_W - 2, ky, 2.6f, 0, dark, 255);
        fill_circle(d, kx - KEEP_W, ky, 3.4f, 0, fc_rgb(238, 240, 236), 255);
        fill_circle(d, kx + KEEP_W, ky, 3.4f, 0, fc_rgb(238, 240, 236), 255);
        fill_ellipse(d, kx, ky, 9.5f, 6.0f, c, 255);
        fill_circle(d, kx, ky + (s ? -0.5f : 0.5f), 4.4f, 0, fc_rgb(52, 34, 22), 255);
    }
}

/* The nets and the frames over everything: a ball in the goal is under the
 * net. */
static void draw_nets(const dst_t *d)
{
    uint16_t w = fc_rgb(246, 246, 246), net = fc_rgb(232, 232, 236);
    for (int s = 0; s < 2; s++) {
        int y0 = s ? GB : GT - NET_D, y1 = s ? GB + NET_D : GT;
        if (y1 <= d->c.y0 || y0 >= d->c.y1) continue;
        /* the mesh */
        for (int y = y0; y < y1; y++) {
            for (int x = PL; x < PR; x++) {
                if ((x - PL) % 5 == 0 || (y - y0) % 5 == 0) blend_px(d, x, y, net, 80);
            }
        }
        /* the stanchions at the sides and the back, the crossbar on the
         * line */
        int back = s ? y1 - 1 : y0;
        fill_rect(d, PL, back, PR + 1, back + 1, w, 150);
        fill_rect(d, PL - 1, y0, PL + 1, y1, w, 190);
        fill_rect(d, PR - 1, y0, PR + 1, y1, w, 190);
        int gy = s ? GB : GT;
        fill_rect(d, PL, gy - 1, PR, gy + 2, w, 255);
        fill_circle(d, PL, gy, POST_R + 0.4f, 0, w, 255);
        fill_circle(d, PR, gy, POST_R + 0.4f, 0, w, 255);
    }
}

/* -------------------------------------------------------------------------- */
/* Presenting                                                                 */
/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
static void bench(fut_t *f, int rows)
{
    if (!f->bench) return;
    f->b_frames++;
    f->b_rows += (uint32_t)rows;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - f->b_t0 >= 2000) {
        printf("[futbol] %u frames drawn in 2 s, %u rows a frame\n", f->b_frames,
               f->b_frames ? f->b_rows / f->b_frames : 0);
        f->b_frames = f->b_rows = 0;
        f->b_t0 = now;
    }
}
#endif

/* Sends rows y0..y1 of the canvas: to the panel when nothing is over the
 * face, through LVGL otherwise. */
static void present_rows(fut_t *f, int x0, int y0, int x1, int y1)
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

/* Rect r of the lit scene made again in 'big': the pitch, then what moves. */
static void compose(fut_t *f, rect_t r)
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
    draw_shadows(f, &d);
    draw_ball(f, &d);
    draw_keepers(f, &d);
    draw_nets(&d);
    if (f->gol_on && r.y0 < SB_Y + SB_H) {
        draw_gol(f, &d);
    }
}

static rect_t ball_box(float x, float y)
{
    int e = (int)BALL_R + 9;
    return (rect_t){ (int)x - e, (int)y - e, (int)x + e + 1, (int)y + e + 1 };
}

static rect_t keeper_box(int s, float kx)
{
    int ky = s ? GB - KEEP_DY : GT + KEEP_DY;
    return (rect_t){ (int)kx - (int)KEEP_W - 6, ky - 9, (int)kx + (int)KEEP_W + 10, ky + 12 };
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
static void flush(fut_t *f, rect_t *rs, int n)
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

/* The whole lit scene: bg made again, then everything over it. */
static void build_bg(fut_t *f)
{
    dst_t d = { f->bg, { 0, 0, W, H } };
    draw_stands(f, &d);
    draw_grass(f, &d);
    draw_lines(f, &d);
    draw_board(f, &d, SB_Y, false);
}

static void board_to_bg(fut_t *f)
{
    dst_t d = { f->bg, { 0, 0, W, SB_Y + SB_H + 1 } };
    draw_stands(f, &d);
    draw_board(f, &d, SB_Y, false);
}

static void render_all(fut_t *f)
{
    if (f->aod) {
        for (int i = 0; i < W * H; i++) f->big[i] = 0;
        dst_t d = { f->big, { 0, 0, W, H } };
        draw_board(f, &d, SB_Y_AOD, true);
    } else {
        compose(f, (rect_t){ 0, 0, W, H });
        f->dx = f->x;
        f->dy = f->y;
        f->kdx[0] = f->kx[0];
        f->kdx[1] = f->kx[1];
    }
    present_rows(f, 0, 0, W, H);
}

/* -------------------------------------------------------------------------- */
/* Sound                                                                      */
/* -------------------------------------------------------------------------- */

static void snd_stop(fut_t *f)
{
    if (f->snd_open) {
        aos_hal_spk_close();
        f->snd_open = false;
    }
}

/* A crowd's roar: noise through two band-passes, a swell and a fade, and a
 * slow surge in it. */
static void snd_chunk(fut_t *f, int16_t *out, int n)
{
    for (int i = 0; i < n; i++) {
        float t = (f->snd_pos + i) / (float)SND_RATE;
        float env = t < 0.22f ? t / 0.22f : t < 1.5f ? 1.0f : clampf(1 - (t - 1.5f) / 1.2f, 0, 1);
        env *= env;
        float surge = 0.78f + 0.22f * sinf(t * 7.1f) * sinf(t * 2.3f + 1.0f);
        float w = fc_randf(&f->snd_seed) * 2 - 1;
        f->lp1 += (w - f->lp1) * 0.42f;             /* ~2.3 kHz */
        f->lp2 += (f->lp1 - f->lp2) * 0.10f;        /* ~280 Hz */
        float band = f->lp1 - f->lp2;
        /* voices: a slower band, wobbling */
        f->lp3 += (w - f->lp3) * 0.16f;
        f->env_n += (fabsf(f->lp3) - f->env_n) * 0.002f;
        float v = band * 1.6f + f->lp3 * (0.6f + 0.8f * f->env_n);
        float s = v * env * surge * 15000.0f;
        out[i] = (int16_t)clampf(s, -30000, 30000);
    }
    f->snd_pos += n;
}

static void snd_pump(fut_t *f)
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
        aos_hal_say(_("¡Gooool!"));
    }
}

static void sound_goal(fut_t *f)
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

static void thud(fut_t *f, int hz, int ms)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!f->cfg.sound || f->snd_open || (int)(now - (uint32_t)f->last_sound_ms) < 90) return;
    f->last_sound_ms = (int)now;
    aos_hal_beep(hz, ms);
}

/* -------------------------------------------------------------------------- */
/* The play                                                                   */
/* -------------------------------------------------------------------------- */

static void ball_reset_turn(fut_t *f)
{
    memset(f->m, 0, sizeof(f->m));
    /* tipped so a pentagon is not dead centre */
    float a = 0.5f, c = cosf(a), s = sinf(a);
    f->m[0][0] = c; f->m[0][2] = s;
    f->m[1][1] = 1;
    f->m[2][0] = -s; f->m[2][2] = c;
}

/* The ball rolls 'dist' px along (ux, uy): it turns about the axis across
 * that, by dist / R. */
static void ball_roll(fut_t *f, float ux, float uy, float dist)
{
    float ang = dist / BALL_R;
    float ax = uy, ay = -ux;                        /* the axis, z = 0 */
    float c = cosf(ang), s = sinf(ang), t = 1 - c;
    float q[3][3] = {
        { t * ax * ax + c, t * ax * ay,     s * ay },
        { t * ax * ay,     t * ay * ay + c, -s * ax },
        { -s * ay,         s * ax,          c },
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
        /* Gram-Schmidt on the columns */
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

static void bounce_off(fut_t *f, float px, float py, float rad, float kvx, float rest, bool ping)
{
    float dx = f->x - px, dy = f->y - py;
    float d2 = dx * dx + dy * dy, lim = BALL_R + rad;
    if (d2 >= lim * lim) return;
    float d = sqrtf(d2);
    float nx, ny;
    if (d < 0.01f) {
        nx = 0;
        ny = py < MIDY ? 1 : -1;
    } else {
        nx = dx / d;
        ny = dy / d;
    }
    f->x = px + nx * lim;
    f->y = py + ny * lim;
    float rvx = f->vx - kvx, rvy = f->vy;
    float vn = rvx * nx + rvy * ny;
    if (vn < 0) {
        f->vx -= (1 + rest) * vn * nx;
        f->vy -= (1 + rest) * vn * ny;
        if (ping && vn < -140) thud(f, 1700, 35);
    }
}

static void goal_scored(fut_t *f, int side)
{
    f->goal = true;
    f->goal_side = side;
    f->goal_ms = 0;
    f->gol_on = false;
#ifdef AOS_SIM_BUILTIN
    printf("[futbol] goal in the %s goal\n", side ? "bottom" : "top");
#endif
    gol_text(f);
    sound_goal(f);
}

static void collide(fut_t *f)
{
    const float R = BALL_R;
    if (f->x < WX0 + R) { f->x = WX0 + R; if (f->vx < 0) f->vx = -f->vx * BOUNCE; }
    if (f->x > WX1 - R) { f->x = WX1 - R; if (f->vx > 0) f->vx = -f->vx * BOUNCE; }
    bool mouth = f->x > PL && f->x < PR;
    for (int s = 0; s < 2; s++) {
        float gy = s ? GB : GT;
        float dir = s ? 1 : -1;                     /* out of the pitch */
        float past = (f->y - gy) * dir;             /* how far over the line */
        if (past > 0) {
            /* in the goal: the side nets and the back, soft */
            if (f->x < PL + R) { f->x = PL + R; if (f->vx < 0) f->vx = -f->vx * 0.3f; }
            if (f->x > PR - R) { f->x = PR - R; if (f->vx > 0) f->vx = -f->vx * 0.3f; }
            if (past > NET_D - R) {
                f->y = gy + dir * (NET_D - R);
                if (f->vy * dir > 0) {
                    f->vy = -f->vy * 0.1f;      /* the net takes it */
                    f->vx *= 0.4f;
                }
            }
            /* a goal stays in: the net holds it until the kick-off */
            if (f->goal && f->goal_side == s && past < R) {
                f->y = gy + dir * R;
                if (f->vy * dir < 0) f->vy = 0;
            }
            if (!f->goal && past > R * 0.6f) {
                goal_scored(f, s);
            }
        } else if (!mouth && past > -R) {
            f->y = gy - dir * R;
            if (f->vy * dir > 0) f->vy = -f->vy * BOUNCE;
        }
        bounce_off(f, PL, gy, POST_R, 0, 0.6f, true);
        bounce_off(f, PR, gy, POST_R, 0, 0.6f, true);
        if (f->cfg.keepers) {
            float ky = s ? GB - KEEP_DY : GT + KEEP_DY;
            /* the keeper as a capsule: the nearest point of his reach */
            float cxk = clampf(f->x, f->kx[s] - KEEP_W, f->kx[s] + KEEP_W);
            bounce_off(f, cxk, ky, KEEP_R, f->kv[s], 0.55f, false);
        }
    }
}

/* The tilt, against the reference: px/s^2 in the screen. */
static void tilt_acc(fut_t *f, float *ax, float *ay)
{
    float tx = f->grav.x - f->bx, ty = f->grav.y - f->by;
    float m = sqrtf(tx * tx + ty * ty);
    if (m <= TILT_DEAD) {
        *ax = *ay = 0;
        return;
    }
    float k = (m - TILT_DEAD) / m * TILT_G;
    *ax = tx * k;
    *ay = ty * k;
}

static void physics(fut_t *f, float dt)
{
    float ax, ay;
    if (f->cfg.keepers && !f->moving) {
        collide(f);                     /* a walking keeper pushes a still ball */
    }
    tilt_acc(f, &ax, &ay);
    if (f->goal) {
        ax = ay = 0;                    /* the ball lies in the net */
        float k = expf(-5.0f * dt);
        f->vx *= k;
        f->vy *= k;
    }
    float v = sqrtf(f->vx * f->vx + f->vy * f->vy);
    float am = sqrtf(ax * ax + ay * ay);
    if (v < REST_V && am < REST_A) {
        f->vx = f->vy = 0;
        f->moving = false;
        return;
    }
    f->moving = true;
    /* in steps of at most 3 px */
    int n = (int)(v * dt / 3.0f) + 1;
    if (n > 12) n = 12;
    float h = dt / n;
    for (int i = 0; i < n; i++) {
        f->vx += ax * h;
        f->vy += ay * h;
        float sp = sqrtf(f->vx * f->vx + f->vy * f->vy);
        if (sp > 0) {
            float dec = ROLL_DECEL * h + DRAG * sp * h;
            float k = sp > dec ? (sp - dec) / sp : 0;
            f->vx *= k;
            f->vy *= k;
            sp *= k;
        }
        float ox = f->x, oy = f->y;
        f->x += f->vx * h;
        f->y += f->vy * h;
        collide(f);
        float mx = f->x - ox, my = f->y - oy;
        float dist = sqrtf(mx * mx + my * my);
        if (dist > 0.001f) ball_roll(f, mx / dist, my / dist, dist);
    }
    f->pos_dirty = true;
}

static void keepers_step(fut_t *f, float dt)
{
    if (!f->cfg.keepers) return;
    bool walk = f->moving || f->idle_ms < KEEP_IDLE || f->goal;
    if (!walk) {
        f->kv[0] = f->kv[1] = 0;
        return;
    }
    f->kph += dt * 2.6f;
    if (f->kph > 2 * FC_PI) f->kph -= 2 * FC_PI;
    for (int s = 0; s < 2; s++) {
        float ph = f->kph + (s ? 1.9f : 0);
        float nx = CX + KEEP_A * sinf(ph);
        f->kv[s] = dt > 0 ? (nx - f->kx[s]) / dt : 0;
        f->kx[s] = nx;
    }
}

static void kickoff(fut_t *f)
{
    f->x = CX;
    f->y = MIDY;
    f->vx = f->vy = 0;
    f->moving = false;
    f->pos_dirty = true;
}

static void pos_save(fut_t *f)
{
    if (!f->pos_dirty || f->goal) return;
    f->pos_dirty = false;
    aos_hal_pref_set_i32(PREF_POS, (int32_t)f->x * 1000 + (int32_t)f->y);
}

static void pos_load(fut_t *f)
{
    int32_t v;
    kickoff(f);
    if (aos_hal_pref_get_i32(PREF_POS, &v) && v > 0) {
        float x = (float)(v / 1000), y = (float)(v % 1000);
        if (x >= WX0 + BALL_R && x <= WX1 - BALL_R && y >= GT + BALL_R && y <= GB - BALL_R) {
            f->x = x;
            f->y = y;
        }
    }
    f->pos_dirty = false;
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    fut_t *f = ctx;
    if (!f || f->aod) {
        return;
    }
    uint32_t ms = LV_MIN(dt_ms, 100u);
    float dt = ms / 1000.0f;
    rect_t rs[5];
    int n = 0;

    /* the IMU: every frame while something moves, five times a second
     * while all is still */
    bool busy = f->moving || f->goal || (f->cfg.keepers && f->idle_ms < KEEP_IDLE);
    f->imu_acc += ms;
    if (busy || f->imu_acc >= 200) {
        float k = LV_MIN(1.0f, f->imu_acc / 90.0f);
        fc_grav_update(&f->grav, k);
        float kb = LV_MIN(1.0f, f->imu_acc / 1000.0f / BASE_TAU);
        f->bx += (f->grav.x - f->bx) * kb;
        f->by += (f->grav.y - f->by) * kb;
        f->bz += (f->grav.z - f->bz) * kb;
        f->imu_acc = 0;
        physics(f, busy ? dt : 0.2f);
#ifdef AOS_SIM_BUILTIN
        if (f->bench) {
            printf("[futbol] g %.2f %.2f ref %.2f %.2f ball %.0f,%.0f v %.0f,%.0f\n", f->grav.x, f->grav.y,
                   f->bx, f->by, f->x, f->y, f->vx, f->vy);
        }
#endif
    }
    if (f->moving) {
        f->idle_ms = 0;
    } else if (f->idle_ms < 60000) {
        f->idle_ms += ms;
    }
    keepers_step(f, dt);

    if (f->goal) {
        uint32_t was = f->goal_ms;
        f->goal_ms += ms;
        snd_pump(f);
        bool on = f->goal_ms < GOAL_MS && (f->goal_ms / BLINK_MS) % 2 == 0;
        if (on != f->gol_on || was == 0) {
            f->gol_on = on;
            rs[n++] = (rect_t){ SB_X0, SB_Y, SB_X1, SB_Y + SB_H };
        }
        if (f->goal_ms >= GOAL_MS) {
            f->goal = false;
            f->gol_on = false;
            rs[n++] = ball_box(f->dx, f->dy);
            kickoff(f);
            rs[n++] = ball_box(f->x, f->y);
            f->dx = f->x;
            f->dy = f->y;
            rs[n++] = (rect_t){ SB_X0, SB_Y, SB_X1, SB_Y + SB_H };
        }
    } else if (f->snd_open || f->say_pending) {
        snd_pump(f);
    }

    if (fabsf(f->x - f->dx) >= 0.4f || fabsf(f->y - f->dy) >= 0.4f) {
        rs[n++] = runion(ball_box(f->dx, f->dy), ball_box(f->x, f->y));
        f->dx = f->x;
        f->dy = f->y;
    }
    if (f->cfg.keepers) {
        for (int s = 0; s < 2 && n < 5; s++) {
            if (fabsf(f->kx[s] - f->kdx[s]) >= 0.4f) {
                rs[n++] = runion(keeper_box(s, f->kdx[s]), keeper_box(s, f->kx[s]));
                f->kdx[s] = f->kx[s];
            }
        }
    }
    if (n) flush(f, rs, n);
}

/* A kick: away from the finger, harder the nearer. */
static bool kick(fut_t *f, int tx, int ty)
{
    if (f->goal) return false;
    float dx = f->x - tx, dy = f->y - ty;
    float d = sqrtf(dx * dx + dy * dy);
    float edge = LV_MAX(0.0f, d - BALL_R);
    if (edge > KICK_REACH) return false;
    float s = 1 - edge / KICK_REACH;
    float v = KICK_MIN + (KICK_MAX - KICK_MIN) * s * s;
    float ux, uy;
    if (d < 2.5f) {
        /* right on it: towards the far goal */
        ux = 0;
        uy = f->y > MIDY ? -1 : 1;
    } else {
        ux = dx / d;
        uy = dy / d;
    }
    f->vx = ux * v;
    f->vy = uy * v;
    f->moving = true;
    f->idle_ms = 0;
#ifdef AOS_SIM_BUILTIN
    printf("[futbol] kick from %d,%d at %.0f px/s\n", tx, ty, v);
#endif
    thud(f, 200, 35);
    return true;
}

static void *create(lv_obj_t *root)
{
    fut_t *f = lv_malloc_zeroed(sizeof(fut_t));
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
    f->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    f->snd_seed = 0xC0FFEEu;
    cfg_load(f);
    f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    fc_grav_update(&f->grav, 1.0f);
    f->bx = f->grav.x;
    f->by = f->grav.y;
    f->bz = f->grav.z;
    ball_reset_turn(f);
    pos_load(f);
    f->kx[0] = f->kx[1] = CX;
    f->idle_ms = KEEP_IDLE;
#ifdef AOS_SIM_BUILTIN
    f->bench = getenv("FUTBOL_BENCH") != NULL;
    f->b_t0 = (uint32_t)aos_hal_uptime_ms();
    const char *e = getenv("FUTBOL_BALL");
    if (e) {
        float x, y;
        if (sscanf(e, "%f,%f", &x, &y) == 2) {
            f->x = x;
            f->y = y;
            /* a little turned, as if it had rolled there */
            ball_roll(f, 0.6f, 0.8f, 23.0f);
        }
    }
    e = getenv("FUTBOL_KEEPERS");
    if (e) {
        float a, b;
        if (sscanf(e, "%f,%f", &a, &b) == 2) {
            f->kx[0] = a;
            f->kx[1] = b;
        }
    }
#endif
    board_text(f, true);
    build_bg(f);
#ifdef AOS_SIM_BUILTIN
    if (getenv("FUTBOL_GOL")) {
        f->goal_side = atoi(getenv("FUTBOL_GOL")) == 2 ? 1 : 0;
        gol_text(f);
        f->gol_on = true;
    }
#endif
    render_all(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    fut_t *f = ctx;
    if (!f) {
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!f->aod && up - f->cfg_ms > 10000) {
        f->cfg_ms = up;
        if (cfg_load(f)) {
            build_bg(f);
            render_all(f);
            return;
        }
    }
    if (!board_text(f, false)) {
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
    fut_t *f = ctx;
    if (!f || f->aod == aod) {
        return;
    }
    f->aod = aod;
    if (aod) {
        snd_stop(f);
        f->say_pending = false;
        if (f->goal) {
            f->goal = false;
            f->gol_on = false;
            kickoff(f);
        }
        f->vx = f->vy = 0;
        f->moving = false;
        f->down = false;
        pos_save(f);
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
        f->bz = f->grav.z;
        f->idle_ms = KEEP_IDLE;
    }
    board_text(f, true);
    if (!aod) {
        board_to_bg(f);
    }
    render_all(f);
}

/* The kick goes on the release of a short, still touch. A long press, the
 * double tap and the swipes stay the system's. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    fut_t *f = ctx;
    if (!f || f->aod) {
        return false;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    switch (what) {
    case AOS_FACE_TOUCH_PRESS:
        f->down = true;
        f->px = x;
        f->py = y;
        f->pmax = 0;
        f->down_ms = now;
        return false;
    case AOS_FACE_TOUCH_MOVE:
        if (f->down) {
            int m = LV_MAX(abs(x - f->px), abs(y - f->py));
            if (m > f->pmax) f->pmax = m;
        }
        return false;
    case AOS_FACE_TOUCH_RELEASE:
        if (f->down && now - f->down_ms < TAP_MS && f->pmax < TAP_PX) {
            if (kick(f, f->px, f->py)) {
                f->kick_ms = now;
            }
        }
        f->down = false;
        return false;
    case AOS_FACE_TOUCH_TAP:
        /* the tap that kicked, arriving late */
        return f->kick_ms && now - f->kick_ms < 800;
    default:
        f->down = false;
        return false;                   /* the long press opens the picker */
    }
}

static void destroy(void *ctx)
{
    fut_t *f = ctx;
    if (!f) {
        return;
    }
    snd_stop(f);
    pos_save(f);
    fc_mask_free(&f->m_hh);
    fc_mask_free(&f->m_mm);
    fc_mask_free(&f->m_date);
    fc_mask_free(&f->m_gol);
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

static bool futbol_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Fútbol");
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

AOS_FACE_ENTRY(futbol_get);
