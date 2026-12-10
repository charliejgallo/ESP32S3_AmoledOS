/*
 * AmoledOS - Ojos: two eyes over the time.
 *
 * They look where the watch tilts (the accelerometer) and blink when touched.
 * They squint at a loud noise (the microphone), get sleepy when the battery
 * is low and sleep at night, with Zs rising. Left alone they glance about,
 * now and then they yawn, and lifting the watch startles them. Five kinds:
 * human, cat, robot, cartoon and owl, in colours of your own.
 *
 * Drawing: the eyes are the whole face, so they are drawn at the screen's
 * resolution, not at half like the scenes of face_common.h. Each eye is a
 * few shapes worked out per pixel from tables made per column and per row
 * (the eye's outline, the lids, the iris, the pupil, the highlight), so a
 * pixel costs a few additions and compares; a square root only on an edge.
 * An eye is drawn again only when its pose changed (quantized), into the
 * canvas' own 368x448 buffer, and only its rows are shown: straight to the
 * panel when nothing is over the face (aos_hal_display_blit, whole rows, in
 * two PSRAM strips), through LVGL otherwise. Still eyes draw nothing.
 * The time and the date are masks (face_common.h's fc_mask_text) blended
 * into the rows under the eyes once a minute.
 *
 * The microphone: as Eco does it. Open only while the face is lit, live and
 * nothing covers it, and not while music plays (the speaker is the same
 * codec); deaf for 10 s after a toast. Closed dimmed, asleep, and when the
 * gesture is off. Under the launcher or the control centre the face gets
 * neither frames nor refreshes: a timer of its own, alive only while the
 * microphone is open, closes it there.
 *
 * Dimmed: the eyes closed, two grey lines, and the time in grey.
 *
 * Settings: face_ojos.cfg beside the face, key=value lines written by its
 * page in the portal (tipo, color1, color2, and one key per gesture). Read
 * when the face is made, when the screen lights and every 10 s while lit.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_notif_ui.h"
#include "../../common/face_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef AOS_SIM_BUILTIN
#include <time.h>
#endif

#define FACE_ID     "face.ojos"
#define CFG_FILE    "face_ojos.cfg"
#define STEP_MS     50              /* 20 frames a second while they move */
#define W           FC_W
#define H           FC_H
#define EYE_Y       172.0f          /* the eyes' centre line */
#define BAND_Y0     20              /* the rows the eyes may use */
#define BAND_Y1     312
#define TIME_Y      356
#define DATE_Y      412
#define TEXT_Y0     312             /* the rows of the time and the date */
#define MOUTH_Y     287.0f          /* the yawn's mouth, under the eyes */
#define MOUTH_X0    (W / 2 - 34)
#define MOUTH_X1    (W / 2 + 34)
#define MOUTH_Y0    262             /* the eyes stop above this row */
#define MOUTH_Y1    BAND_Y1
#define HOLD_MS     10000           /* deaf this long after a toast */
#define WARM_MS     300             /* the first samples: the tap that woke it */
#define NZ          3               /* Zs at once */
#define PAL         32

enum { HUMAN = 0, CAT, ROBOT, CARTOON, OWL, TYPES };
enum { SH_ELLIPSE = 0, SH_SQUIRCLE };

/* What each kind of eye is made of. Lengths in screen pixels; the rest are
 * fractions. The lids are curves in the eye's own units (u across, v down,
 * the outline is u^2 + v^2 = 1): open, the upper one is v = -ua + ub*u^2 and
 * the lower v = da - db*u^2; a curve that crosses the outline near the
 * corners cuts them, which is what makes the cat's and the human's almond. */
typedef struct {
    float    rx, ry, sep;       /* radii; distance of each eye from the middle */
    uint8_t  shape;
    bool     whole_iris;        /* the eye is all iris (cat, owl) */
    bool     glow;              /* the robot: a screen, scanlines and a halo */
    uint32_t sclera;
    float    iris;              /* iris radius / ry; 0 = none */
    float    pw, ph;            /* pupil radii / iris radius (or / ry when whole) */
    float    travel;            /* how far the iris goes, of the room it has */
    float    shift;             /* how far the whole eye goes with the gaze, / rx */
    float    rest_up;           /* the upper lid at rest: 1 open, 0 shut */
    float    tilt;              /* the lids' slant at rest, + = outer corner down */
    float    ua, ub, da, db;
    float    hl;                /* highlight radius / iris radius (or / ry) */
    bool     hl2;               /* a second, smaller one */
    float    line;              /* the lash line's width, px; 0 none */
    float    ring;              /* feather disc radius / ry; 0 none */
    uint32_t c1, c2;            /* default colours: iris, lid line / feathers */
} look_t;

static const look_t LOOK[TYPES] = {
    /* human: white, a coloured iris, an almond cut by the lids */
    { 66, 54, 86, SH_ELLIPSE, false, false, 0xF2EEE8, 0.76f, 0.42f, 0.42f, 0.80f, 0.04f,
      0.92f, 0.0f, 1.00f, 0.50f, 1.02f, 0.40f, 0.30f, true, 5.0f, 0, 0x3F86C8, 0xD9A67A },
    /* cat: all iris, a slit pupil, corners cut sharp and the outer ones up */
    { 62, 56, 88, SH_ELLIPSE, true, false, 0, 0, 0.13f, 0.86f, 0.50f, 0.04f,
      0.95f, -0.16f, 0.96f, 0.80f, 0.92f, 0.72f, 0.16f, true, 4.0f, 0, 0xC8D93A, 0x9A9A9A },
    /* robot: two lit screens that move whole */
    { 54, 66, 88, SH_SQUIRCLE, false, true, 0, 0, 0, 0, 0, 0.30f,
      1.00f, 0.0f, 1.25f, 0.0f, 1.25f, 0.0f, 0.18f, false, 0.0f, 0, 0x37E1FF, 0x37E1FF },
    /* cartoon: tall, close together, a big iris and two highlights */
    { 54, 72, 64, SH_ELLIPSE, false, false, 0xFFFFFF, 0.60f, 0.62f, 0.62f, 0.88f, 0.05f,
      1.00f, 0.0f, 1.20f, 0.0f, 1.20f, 0.0f, 0.34f, true, 6.0f, 0, 0x6B4A2E, 0xFFD166 },
    /* owl: round, all iris, in a disc of feathers; the eyes barely turn,
     * the head would */
    { 60, 60, 90, SH_ELLIPSE, true, false, 0, 0, 0.50f, 0.50f, 0.12f, 0.10f,
      0.96f, 0.0f, 1.20f, 0.0f, 1.20f, 0.0f, 0.16f, true, 5.0f, 1.30f, 0xFFB020, 0x8B5E3C },
};

static const char *const TYPE_KEY[TYPES] = { "humano", "gato", "robot", "dibujo", "buho" };

typedef struct {
    int      type;
    bool     c1_set, c2_set;
    uint32_t c1, c2;
    bool     tilt, tap, noise, battery, night, glance, yawn, surprise, date;
    int      from, to;          /* the night's hours */
    int      sens;              /* 0 low, 1 medium, 2 high */
} cfg_t;

/* Where an eye is and how it is, all that drawing it needs. */
typedef struct {
    float gx, gy;               /* gaze, -1..1 */
    float up;                   /* upper lid, 1 open (more: wide), 0 shut */
    float raise;                /* lower lid, 0 down, 1 shut */
    float smile;                /* lower lid arched up: happy */
    float tilt;                 /* + outer corner down (sleepy), - inner (cross) */
    float scale, squash;        /* size, and height on top of it */
    float pupil;                /* pupil size, 1 normal */
} pose_t;

typedef struct { int16_t x0, y0, x1, y1; } box_t;

typedef struct { float age, x, y; } zz_t;

typedef struct {
    lv_obj_t   *root;
    lv_obj_t   *canvas;
    uint16_t   *big;            /* the canvas, 368x448, always current */
    uint16_t   *ring;           /* the owl's feathers, rows BAND_Y0..BAND_Y1, or NULL */
    uint16_t   *strip[2];
    uint8_t     flip;
    bool        no_blit;
    int         dirty0, dirty1; /* rows drawn this frame, to show */

    cfg_t       cfg;
    char        cfg_sig[512];
    uint32_t    cfg_ms, world_ms;
    const look_t *lk;
    uint16_t    c1, c2;
    uint16_t    pal_eye[PAL], pal_iris[PAL];

    bool        aod;
    float       t;
    uint32_t    seed;

    pose_t      pose[2];        /* now, eased */
    int32_t     key[2][10];     /* the pose last drawn, quantized */
    bool        drawn[2];
    box_t       box[2];         /* where each eye was drawn */

    /* the gaze */
    fc_grav_t   grav;
    float       ny;             /* the tilt the eyes take as straight ahead */
    float       still;          /* seconds without moving */
    float       glance_x, glance_y, glance_in;
    float       look_x, look_y, look_s;
    float       jerk_cool;

    /* moods, seconds left */
    float       blink, blink_len, blink_in, blink_b;
    int         blink_eye;      /* -1 both, 0 left, 1 right */
    float       surprise, squint, squint_k, happy;
    float       yawn, yawn_in;  /* yawn: seconds into it, < 0 none */
    float       wake;           /* awake at night for this long */
    bool        night, sleepy, charging;
    bool        charging_known;

    zz_t        z[NZ];
    float       z_in, z_since;
    box_t       zbox;
    int16_t     z_y0, z_y1;     /* the rows the Zs were drawn in */
    float       mouth_drawn;   /* how open the mouth drawn is */

    /* the microphone */
    bool        mic_on;
    uint32_t    mic_ms, hold_until, busy_ms;
    bool        busy;
    lv_timer_t *guard;
    float       dc;
    int16_t     pcm[1024];

    /* the time */
    fc_mask_t   mask[2];
    char        last_hhmm[8], last_date[24];

    /* per column, for the eye being drawn */
    float       col_u2[W], col_yu[W], col_yl[W], col_sl[W], col_lid[W];
    float       col_sll[W], col_lidl[W];
    float       col_ix[W], col_px[W], col_hx[W], col_h2x[W];

#ifdef AOS_SIM_BUILTIN
    const char *demo;
    bool        bench;
    uint32_t    b_t0, b_frames, b_draws, b_rows, b_us;
    float       b_db;
#endif
} ojos_t;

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

static void cfg_defaults(cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->type = HUMAN;
    c->tilt = c->tap = c->noise = c->battery = c->night = true;
    c->glance = c->yawn = c->surprise = c->date = true;
    c->from = 23;
    c->to = 7;
    c->sens = 1;
}

/* OJOS_BENCH=1 in the simulator: what set off each gesture, and every two
 * seconds what the frames cost. Nothing on the board. */
#ifdef AOS_SIM_BUILTIN
#define TRACE(o, ...) do { if ((o)->bench) { printf("[ojos] %6u ms: ", (unsigned)aos_hal_uptime_ms()); printf(__VA_ARGS__); printf("\n"); } } while (0)
#else
#define TRACE(o, ...) do { (void)(o); } while (0)
#endif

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

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(ojos_t *o)
{
    char path[128], txt[512];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (o->cfg_sig[0] && strcmp(txt, o->cfg_sig) == 0) {
        return false;
    }
    snprintf(o->cfg_sig, sizeof(o->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &o->cfg;
    cfg_defaults(c);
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
            bool on = atoi(v) != 0;
            if (strcmp(k, "tipo") == 0) {
                for (int i = 0; i < TYPES; i++) {
                    if (strcmp(v, TYPE_KEY[i]) == 0) {
                        c->type = i;
                    }
                }
            } else if (strcmp(k, "color1") == 0) {
                c->c1_set = parse_hex(v, &c->c1);
            } else if (strcmp(k, "color2") == 0) {
                c->c2_set = parse_hex(v, &c->c2);
            } else if (strcmp(k, "mirar") == 0) {
                c->tilt = on;
            } else if (strcmp(k, "tocar") == 0) {
                c->tap = on;
            } else if (strcmp(k, "ruido") == 0) {
                c->noise = on;
            } else if (strcmp(k, "bateria") == 0) {
                c->battery = on;
            } else if (strcmp(k, "noche") == 0) {
                c->night = on;
            } else if (strcmp(k, "azar") == 0) {
                c->glance = on;
            } else if (strcmp(k, "bostezo") == 0) {
                c->yawn = on;
            } else if (strcmp(k, "sorpresa") == 0) {
                c->surprise = on;
            } else if (strcmp(k, "fecha") == 0) {
                c->date = on;
            } else if (strcmp(k, "desde") == 0) {
                c->from = LV_CLAMP(0, atoi(v), 23);
            } else if (strcmp(k, "hasta") == 0) {
                c->to = LV_CLAMP(0, atoi(v), 23);
            } else if (strcmp(k, "sensibilidad") == 0) {
                c->sens = strcmp(v, "baja") == 0 ? 0 : strcmp(v, "alta") == 0 ? 2 : 1;
            }
        }
        line = next;
    }
#ifdef AOS_SIM_BUILTIN
    /* OJOS_TIPO=gato: a kind without writing the file */
    const char *t = getenv("OJOS_TIPO");
    for (int i = 0; t && i < TYPES; i++) {
        if (strcmp(t, TYPE_KEY[i]) == 0) {
            c->type = i;
        }
    }
#endif
    return true;
}

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

static float smooth(float a, float b, float x)
{
    float t = LV_CLAMP(0.0f, (x - a) / (b - a), 1.0f);
    return t * t * (3 - 2 * t);
}

static uint16_t lerp(uint16_t a, uint16_t b, float t)
{
    return fc_mix(a, b, (uint32_t)(LV_CLAMP(0.0f, t, 1.0f) * 255));
}

/* The palettes, by the square of the distance from the middle (so a pixel
 * needs no square root to find its colour): the eye's white (or the whole
 * iris, or the robot's light), and the iris. */
static void build_palettes(ojos_t *o)
{
    const look_t *lk = o->lk;
    uint16_t c1 = o->c1;
    uint16_t light = lerp(c1, 0xFFFF, 0.30f), dark = lerp(c1, 0, 0.60f);
    for (int i = 0; i < PAL; i++) {
        float k = sqrtf((i + 0.5f) / PAL);
        uint16_t iris = lerp(light, c1, smooth(0.0f, 0.55f, k));
        iris = lerp(iris, dark, smooth(0.72f, 1.0f, k));
        o->pal_iris[i] = iris;
        if (lk->glow) {
            o->pal_eye[i] = lerp(lerp(c1, 0xFFFF, 0.45f), c1, smooth(0.0f, 0.8f, k));
        } else if (lk->whole_iris) {
            o->pal_eye[i] = iris;
        } else {
            uint16_t s = fc_hex(lk->sclera);
            o->pal_eye[i] = lerp(s, lerp(s, 0, 0.30f), smooth(0.55f, 1.0f, k));
        }
    }
}

/* The owl's discs of feathers, drawn once per setting into rows of their own:
 * the background of its eyes, and of their lids. */
static void build_ring(ojos_t *o)
{
    free(o->ring);
    o->ring = NULL;
    const look_t *lk = o->lk;
    if (lk->ring <= 0) {
        return;
    }
    int rows = BAND_Y1 - BAND_Y0;
    o->ring = calloc((size_t)W * rows, sizeof(uint16_t));
    if (!o->ring) {
        return;
    }
    uint16_t c2 = o->c2, deep = lerp(o->c2, 0, 0.55f), pale = lerp(o->c2, 0xFFFF, 0.25f);
    float R = lk->ring * lk->ry;
    for (int y = 0; y < rows; y++) {
        float fy = BAND_Y0 + y + 0.5f - EYE_Y;
        for (int x = 0; x < W; x++) {
            int side = x < W / 2 ? -1 : 1;
            float fx = x + 0.5f - (W / 2.0f + side * lk->sep);
            float d = sqrtf(fx * fx + fy * fy) / R;
            if (d >= 1.05f) {
                continue;
            }
            /* feathers: streaks round the eye, paler outwards, dark at the rim */
            float ang = atan2f(fy, fx);
            float streak = 0.78f + 0.22f * sinf(ang * 26.0f + d * 3.0f);
            uint16_t c = lerp(deep, c2, smooth(0.55f, 0.95f, d) * streak);
            c = lerp(c, pale, smooth(0.80f, 0.98f, d) * 0.5f * streak);
            float a = LV_CLAMP(0.0f, (1.0f - d) * R / 3.0f, 1.0f);
            o->ring[y * W + x] = fc_mix(0, c, (uint32_t)(a * 255));
        }
    }
}

static void apply_look(ojos_t *o)
{
    o->lk = &LOOK[o->cfg.type];
    o->c1 = fc_hex(o->cfg.c1_set ? o->cfg.c1 : o->lk->c1);
    o->c2 = fc_hex(o->cfg.c2_set ? o->cfg.c2 : o->lk->c2);
    build_palettes(o);
    build_ring(o);
}

/* -------------------------------------------------------------------------- */
/* Showing rows                                                               */
/* -------------------------------------------------------------------------- */

static void mark(ojos_t *o, int y0, int y1)
{
    if (y0 < o->dirty0) o->dirty0 = y0;
    if (y1 > o->dirty1) o->dirty1 = y1;
}

/* Rows [y0, y1) of 'big' to the screen: straight to the panel when nothing
 * is over the face, a strip of FC_STRIP rows at a time, made in one buffer
 * while the other is on its way; through LVGL otherwise. 'big' is always the
 * truth, so LVGL has it right whenever it draws the canvas. */
static void show_rows(ojos_t *o, int y0, int y1)
{
    y0 = LV_MAX(0, y0);
    y1 = LV_MIN(H, y1);
    if (y0 >= y1) {
        return;
    }
    if (!o->no_blit && aos_watchface_can_blit()) {
        int y = y0;
        for (; y < y1; y += FC_STRIP) {
            int rows = LV_MIN(FC_STRIP, y1 - y);
            uint16_t *buf = o->strip[o->flip ^= 1];
            const uint16_t *src = o->big + y * W;
            for (int i = 0; i < rows * W; i++) {
                buf[i] = fc_swap(src[i]);
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= y1) {
            return;
        }
        y0 = y;
    }
    lv_area_t area = { 0, y0, W - 1, y1 - 1 };
    lv_obj_invalidate_area(o->canvas, &area);
}

static void flush(ojos_t *o)
{
    if (o->dirty1 > o->dirty0) {
#ifdef AOS_SIM_BUILTIN
        o->b_rows += (uint32_t)(o->dirty1 - o->dirty0);
#endif
        show_rows(o, o->dirty0, o->dirty1);
    }
    o->dirty0 = H;
    o->dirty1 = 0;
}

/* -------------------------------------------------------------------------- */
/* An eye                                                                     */
/* -------------------------------------------------------------------------- */

static inline uint16_t bg_at(const ojos_t *o, int x, int y)
{
    if (o->ring && !o->aod && y >= BAND_Y0 && y < BAND_Y1) {
        return o->ring[(y - BAND_Y0) * W + x];
    }
    return 0;
}

/* lroundf is not lent to the modules */
static inline int32_t qround(float v)
{
    return v >= 0 ? (int32_t)(v + 0.5f) : -(int32_t)(0.5f - v);
}

/* The pose, quantized: what decides whether the eye is drawn again. */
static void pose_key(const pose_t *p, int32_t *k)
{
    k[0] = qround(p->gx * 48);
    k[1] = qround(p->gy * 48);
    k[2] = qround(p->up * 96);
    k[3] = qround(p->raise * 96);
    k[4] = qround(p->smile * 64);
    k[5] = qround(p->tilt * 64);
    k[6] = qround(p->scale * 128);
    k[7] = qround(p->squash * 128);
    k[8] = qround(p->pupil * 32);
    k[9] = 0;
}

static void draw_eye(ojos_t *o, int side, const pose_t *p)
{
    const look_t *lk = o->lk;
    float osign = side ? 1.0f : -1.0f;          /* towards the outer corner */
    float rx = lk->rx * p->scale, ry = lk->ry * p->scale * p->squash;
    float cx = W / 2.0f + osign * lk->sep + p->gx * lk->shift * rx;
    float cy = EYE_Y + p->gy * lk->shift * ry * 0.8f;
    float rmin = LV_MIN(rx, ry);
    float irx = 1.0f / rx, iry = 1.0f / ry;
    bool aod = o->aod;

    /* the box: the eye, its halo or its feathers, and where it was before */
    float ext = lk->ring > 0 ? lk->ring * lk->ry / rmin : lk->glow ? 1.0f + 16.0f / rmin : 1.0f;
    float reach = rmin * ext + lk->line + 3;
    box_t b = {
        (int16_t)LV_MAX(0, (int)(cx - LV_MAX(rx, reach) - 2)),
        (int16_t)LV_MAX(BAND_Y0, (int)(cy - LV_MAX(ry, reach) - 2)),
        (int16_t)LV_MIN(W, (int)(cx + LV_MAX(rx, reach) + 3)),
        (int16_t)LV_MIN(MOUTH_Y0, (int)(cy + LV_MAX(ry, reach) + 3)),
    };
    box_t a = b;
    if (o->drawn[side]) {
        const box_t *q = &o->box[side];
        a.x0 = LV_MIN(a.x0, q->x0); a.y0 = LV_MIN(a.y0, q->y0);
        a.x1 = LV_MAX(a.x1, q->x1); a.y1 = LV_MAX(a.y1, q->y1);
    }
    o->box[side] = b;

    /* the iris and the pupil */
    bool has_iris = !lk->glow && (lk->whole_iris || lk->iris > 0);
    float ri = lk->whole_iris ? ry : lk->iris * ry;         /* iris radius */
    float ix = cx + p->gx * lk->travel * LV_MAX(0.0f, rx - (lk->whole_iris ? 0 : ri * 0.75f));
    float iy = cy + p->gy * lk->travel * LV_MAX(0.0f, ry - (lk->whole_iris ? 0 : ri * 0.75f)) * 0.8f;
    if (lk->whole_iris) {
        /* the pupil moves; the iris is the eye */
        ix = cx + p->gx * lk->travel * rx * 1.6f;
        iy = cy + p->gy * lk->travel * ry * 1.4f;
    }
    float pr = lk->whole_iris ? ry : ri;
    float prx = pr * lk->pw * p->pupil, pry = pr * lk->ph * p->pupil;
    /* the cat's slit opens towards a circle when the pupil is wide */
    if (lk->whole_iris && lk->pw < 0.3f) {
        prx = pr * (lk->pw + (p->pupil - 1.0f) * 0.55f);
        prx = LV_CLAMP(pr * 0.06f, prx, pr * 0.62f);
        pry = pr * lk->ph;
    }
    float iprx = 1.0f / LV_MAX(0.5f, prx), ipry = 1.0f / LV_MAX(0.5f, pry);
    bool by_eye = lk->whole_iris || lk->glow;      /* highlights sized by the eye */
    float hr = (by_eye ? ry : ri) * lk->hl;
    float hx = ix - (by_eye ? ry * 0.30f : ri * 0.38f);
    float hy = iy - (by_eye ? ry * 0.32f : ri * 0.40f);
    float h2r = hr * 0.45f, h2x = ix + (by_eye ? ry * 0.22f : ri * 0.36f);
    float h2y = iy + (by_eye ? ry * 0.26f : ri * 0.34f);
    float ri2 = ri * ri, iri2 = 1.0f / ri2;

    /* the lids: open and shut curves, mixed by the pose */
    const float VC = 0.30f, CB = 0.22f;
    float up = p->up;
    float raise = LV_MAX(p->raise, smooth(0.45f, 1.0f, 1.0f - up));
    float tilt = p->tilt;
    float hw = (aod ? 2.5f : lk->line * 0.5f) * (p->scale > 0 ? p->scale : 1);
    if (aod && hw <= 0) hw = 2.5f;

    for (int x = a.x0; x < a.x1; x++) {
        float u = (x + 0.5f - cx) * irx;
        float u2 = u * u;
        o->col_u2[x] = lk->shape == SH_SQUIRCLE ? u2 * u2 : u2;
        float uo = u * osign;                   /* + towards the outer corner */
        float uopen = -lk->ua + lk->ub * u2, ushut = VC + CB * (1.0f - u2);
        float U = uopen + (ushut - uopen) * (1.0f - up);
        float slant = tilt * uo * 0.55f * LV_CLAMP(0.0f, 1.4f - up, 1.0f);
        U += slant;
        float dopen = lk->da - lk->db * u2, dshut = VC + CB * (1.0f - u2) + 0.002f;
        float D = dopen + (dshut - dopen) * raise - p->smile * (0.25f + 0.95f * (1.0f - u2));
        D += slant * raise;     /* shut, the two lids meet on one line */
        o->col_yu[x] = cy + U * ry;
        o->col_yl[x] = cy + D * ry;
        /* where the lid's edge is inside the eye: the lash line */
        float q = u2 + U * U;
        o->col_lid[x] = LV_CLAMP(0.0f, (1.0f - sqrtf(q)) * rmin * 0.6f + 0.6f, 1.0f);
        /* the lower lid's, where it is up in the eye and apart from the
         * upper one (shut, the upper line is the eye) */
        float ql = u2 + D * D;
        o->col_lidl[x] = LV_CLAMP(0.0f, (1.0f - sqrtf(ql)) * rmin * 0.6f + 0.2f, 1.0f) *
                         LV_CLAMP(0.0f, (D - U) * ry * 0.25f, 1.0f);
        float dix = x + 0.5f - ix;
        o->col_ix[x] = dix * dix;
        float dpx = dix * iprx;
        o->col_px[x] = dpx * dpx;
        float dhx = x + 0.5f - hx, dh2x = x + 0.5f - h2x;
        o->col_hx[x] = dhx * dhx;
        o->col_h2x[x] = dh2x * dh2x;
    }
    for (int x = a.x0; x < a.x1; x++) {
        float l = x > a.x0 ? o->col_yu[x - 1] : o->col_yu[x];
        float r = x + 1 < a.x1 ? o->col_yu[x + 1] : o->col_yu[x];
        float s = (r - l) * 0.5f;
        o->col_sl[x] = 1.0f / sqrtf(1.0f + s * s);
        float ll = x > a.x0 ? o->col_yl[x - 1] : o->col_yl[x];
        float lr = x + 1 < a.x1 ? o->col_yl[x + 1] : o->col_yl[x];
        float sd = (lr - ll) * 0.5f;
        o->col_sll[x] = 1.0f / sqrtf(1.0f + sd * sd);
    }

    float core = rmin > 1.5f ? (1.0f - 1.5f / rmin) : 0;
    core = lk->shape == SH_SQUIRCLE ? core * core * core * core : core * core;
    float outer = 1.0f + 2.0f / rmin;
    outer = lk->shape == SH_SQUIRCLE ? outer * outer * outer * outer : outer * outer;
    float halo_r = 16.0f;
    float halo = 1.0f + halo_r / rmin;
    halo = halo * halo * halo * halo;
    uint16_t lash = aod ? fc_hex(0x6A6A6A) : o->c2;
    uint16_t pupil_c = fc_hex(0x080808);
    uint16_t white = fc_hex(0xFFFFFF);

    for (int y = a.y0; y < a.y1; y++) {
        float fy = y + 0.5f;
        float v = (fy - cy) * iry;
        float v2 = v * v;
        float ve = lk->shape == SH_SQUIRCLE ? v2 * v2 : v2;
        float dyi = fy - iy, dyi2 = dyi * dyi;
        float dyp = dyi * ipry, dyp2 = dyp * dyp;
        float dyh = fy - hy, dyh2 = dyh * dyh;
        float dyh2b = fy - h2y;
        dyh2b *= dyh2b;
        bool scan = lk->glow && (y & 3) == 0;
        uint16_t *row = o->big + y * W;
        for (int x = a.x0; x < a.x1; x++) {
            uint16_t bg = bg_at(o, x, y);
            float dE = o->col_u2[x] + ve;
            float yu = o->col_yu[x], yl = o->col_yl[x];
            uint16_t c = bg;
            /* the robot's screen lights the glass round it, right up to its
             * edge (under the edge's soft pixels too) */
            if (!aod && lk->glow && dE > core && dE < halo) {
                float rho = sqrtf(sqrtf(dE));
                float k = LV_MIN(1.0f, 1.0f - (rho - 1.0f) * rmin / halo_r);
                float cu = LV_CLAMP(0.0f, fy - yu + 4.0f, 1.0f);
                float cl = LV_CLAMP(0.0f, yl - fy + 4.0f, 1.0f);
                c = bg = fc_mix(bg, o->c1, (uint32_t)(k * k * 70 * cu * cl));
            }

            if (!aod && dE < outer) {
                float cov = 1.0f;
                if (dE > core) {
                    float rho = lk->shape == SH_SQUIRCLE ? sqrtf(sqrtf(dE)) : sqrtf(dE);
                    cov = LV_CLAMP(0.0f, (1.0f - rho) * rmin + 0.5f, 1.0f);
                }
                float cu = LV_CLAMP(0.0f, fy - yu + 0.5f, 1.0f);
                float cl = LV_CLAMP(0.0f, yl - fy + 0.5f, 1.0f);
                float vis = cov * cu * cl;
                if (vis > 0.004f) {
                    int pi = (int)(LV_MIN(dE, 0.999f) * PAL);
                    uint16_t e = o->pal_eye[pi];
                    if (has_iris) {
                        if (!lk->whole_iris) {
                            float di = o->col_ix[x] + dyi2;
                            if (di < ri2 + 3 * ri) {
                                int k = (int)(LV_MIN(di * iri2, 0.999f) * PAL);
                                float ai = di < ri2 - 2 * ri ? 1.0f
                                         : LV_CLAMP(0.0f, ri - sqrtf(di) + 0.5f, 1.0f);
                                e = fc_mix(e, o->pal_iris[k], (uint32_t)(ai * 255));
                            }
                        }
                        float dp = o->col_px[x] + dyp2;
                        if (dp < 1.3f) {
                            float ap = LV_CLAMP(0.0f, (1.0f - sqrtf(dp)) * LV_MIN(prx, pry) + 0.5f, 1.0f);
                            e = fc_mix(e, pupil_c, (uint32_t)(ap * 255));
                        }
                        float dh = o->col_hx[x] + dyh2;
                        if (dh < (hr + 1) * (hr + 1)) {
                            float ah = LV_CLAMP(0.0f, hr - sqrtf(dh) + 0.5f, 1.0f);
                            e = fc_mix(e, white, (uint32_t)(ah * 235));
                        }
                        if (lk->hl2) {
                            float dh2 = o->col_h2x[x] + dyh2b;
                            if (dh2 < (h2r + 1) * (h2r + 1)) {
                                float ah = LV_CLAMP(0.0f, h2r - sqrtf(dh2) + 0.5f, 1.0f);
                                e = fc_mix(e, white, (uint32_t)(ah * 190));
                            }
                        }
                    } else if (lk->glow) {
                        float dh = o->col_hx[x] + dyh2;
                        if (dh < (hr + 1) * (hr + 1)) {
                            float ah = LV_CLAMP(0.0f, hr - sqrtf(dh) + 0.5f, 1.0f);
                            e = fc_mix(e, white, (uint32_t)(ah * 150));
                        }
                        if (scan) {
                            e = fc_scale(e, 150);
                        }
                    }
                    /* the shadow the upper lid throws */
                    float sh = fy - yu;
                    if (sh < 9.0f && !lk->glow) {
                        e = fc_mix(e, 0, (uint32_t)((9.0f - sh) * 9.0f));
                    }
                    c = fc_mix(bg, e, (uint32_t)(vis * 255));
                }
            }

            /* the lash line along the upper lid's edge, where it is in the eye */
            float lidl = o->col_lidl[x];
            if (hw > 0 && lidl > 0) {
                float d = fabsf(fy - yl) * o->col_sll[x];
                float hl = hw * 0.6f;
                if (d < hl + 1) {
                    float al = LV_CLAMP(0.0f, hl - d + 0.5f, 1.0f) * lidl * 0.8f;
                    c = fc_mix(c, lash, (uint32_t)(al * 255));
                }
            }
            float lid = o->col_lid[x];
            if (hw > 0 && lid > 0) {
                float d = fabsf(fy - yu) * o->col_sl[x];
                if (d < hw + 1) {
                    float al = LV_CLAMP(0.0f, hw - d + 0.5f, 1.0f) * lid;
                    c = fc_mix(c, lash, (uint32_t)(al * 255));
                }
            }
            row[x] = c;
        }
    }
    mark(o, a.y0, a.y1);
    o->drawn[side] = true;
}

/* -------------------------------------------------------------------------- */
/* Zs, asleep                                                                 */
/* -------------------------------------------------------------------------- */

static void line_big(ojos_t *o, float x0, float y0, float x1, float y1, float w,
                     uint16_t c, uint32_t alpha, const box_t *clip)
{
    float hw = w * 0.5f;
    int ax = LV_MAX(clip->x0, (int)(LV_MIN(x0, x1) - hw - 1));
    int bx = LV_MIN(clip->x1 - 1, (int)(LV_MAX(x0, x1) + hw + 1));
    int ay = LV_MAX(clip->y0, (int)(LV_MIN(y0, y1) - hw - 1));
    int by = LV_MIN(clip->y1 - 1, (int)(LV_MAX(y0, y1) + hw + 1));
    float vx = x1 - x0, vy = y1 - y0, len2 = vx * vx + vy * vy;
    for (int y = ay; y <= by; y++) {
        for (int x = ax; x <= bx; x++) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = len2 > 1e-4f ? (px * vx + py * vy) / len2 : 0;
            t = LV_CLAMP(0.0f, t, 1.0f);
            float dx = px - t * vx, dy = py - t * vy;
            float in = hw - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (in > 0) {
                uint16_t *p = &o->big[y * W + x];
                *p = fc_mix(*p, c, in >= 1 ? alpha : (uint32_t)(in * alpha));
            }
        }
    }
}

/* Where a Z is at its age, and how big. */
static void z_at(const ojos_t *o, const zz_t *z, float *x, float *y, float *s)
{
    (void)o;
    float k = z->age / 2.6f;                    /* 0..1 through its life */
    *s = 7.0f + 10.0f * k;                      /* half its size */
    *x = z->x + 14.0f * k + 4.0f * sinf(k * 6.0f);
    *y = z->y - 70.0f * k;
}

/* The corner above the right eye where the Zs rise: the rows the Zs were
 * and are in, cleared to the background and drawn again. The shut eyes
 * never reach it. */
static void draw_zs(ojos_t *o)
{
    box_t zb = o->zbox;
    int y0 = zb.y1, y1 = zb.y0;
    for (int i = 0; i < NZ; i++) {
        if (o->z[i].age > 0) {
            float x, y, s;
            z_at(o, &o->z[i], &x, &y, &s);
            y0 = LV_MIN(y0, (int)(y - s - 6));
            y1 = LV_MAX(y1, (int)(y + s + 7));
        }
    }
    int ny0 = y0, ny1 = y1;
    if (o->z_y1 > o->z_y0) {                    /* and where they were */
        y0 = LV_MIN(y0, o->z_y0);
        y1 = LV_MAX(y1, o->z_y1);
    }
    o->z_y0 = (int16_t)LV_MAX(zb.y0, ny0);
    o->z_y1 = (int16_t)LV_MIN(zb.y1, ny1);
    zb.y0 = (int16_t)LV_MAX(zb.y0, y0);
    zb.y1 = (int16_t)LV_MIN(zb.y1, y1);
    if (zb.y0 >= zb.y1) {
        return;
    }
    for (int y = zb.y0; y < zb.y1; y++) {
        for (int x = zb.x0; x < zb.x1; x++) {
            o->big[y * W + x] = bg_at(o, x, y);
        }
    }
    uint16_t c = lerp(o->c1, 0xFFFF, 0.35f);
    for (int i = 0; i < NZ; i++) {
        zz_t *z = &o->z[i];
        if (z->age <= 0) {
            continue;
        }
        float k = z->age / 2.6f, x, y, s;
        z_at(o, z, &x, &y, &s);
        uint32_t a = (uint32_t)(255 * smooth(0.0f, 0.15f, k) * (1.0f - smooth(0.6f, 1.0f, k)));
        float w = 2.5f + 2.0f * k;
        line_big(o, x - s, y - s, x + s, y - s, w, c, a, &zb);
        line_big(o, x + s, y - s, x - s, y + s, w, c, a, &zb);
        line_big(o, x - s, y + s, x + s, y + s, w, c, a, &zb);
    }
    mark(o, zb.y0, zb.y1);
}

/* -------------------------------------------------------------------------- */
/* The time                                                                   */
/* -------------------------------------------------------------------------- */

static void draw_text_rows(ojos_t *o)
{
    for (int y = TEXT_Y0; y < H; y++) {
        uint16_t *row = o->big + y * W;
        memset(row, 0, W * sizeof(uint16_t));
        for (int i = 0; i < 2; i++) {
            const fc_mask_t *m = &o->mask[i];
            if (!m->a || y < m->y || y >= m->y + m->h) {
                continue;
            }
            int x0 = LV_MAX(0, m->x), x1 = LV_MIN(W, m->x + m->w);
            const uint8_t *al = m->a + (y - m->y) * m->w + (x0 - m->x);
            for (int x = x0; x < x1; x++, al++) {
                if (*al) {
                    row[x] = fc_mix(row[x], m->color, *al);
                }
            }
        }
    }
    mark(o, TEXT_Y0, H);
}

static void text_update(ojos_t *o, const struct tm *now, bool force)
{
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    if (o->cfg.date) {
        snprintf(date, sizeof(date), "%s %d", aos_day_name(now->tm_wday), now->tm_mday);
    } else {
        date[0] = '\0';
    }
    if (!force && strcmp(hhmm, o->last_hhmm) == 0 && strcmp(date, o->last_date) == 0) {
        return;
    }
    snprintf(o->last_hhmm, sizeof(o->last_hhmm), "%s", hhmm);
    snprintf(o->last_date, sizeof(o->last_date), "%s", date);
    uint16_t tc = o->aod ? fc_hex(0x8A8A8A) : fc_hex(0xF4F4F4);
    uint16_t dc = o->aod ? fc_hex(0x5A5A5A) : lerp(fc_hex(0x9A9A9A), o->c1, 0.25f);
    int ty = date[0] ? TIME_Y : (TIME_Y + DATE_Y) / 2 - 10;
    fc_mask_text(&o->mask[0], o->root, hhmm, aos_font_huge, 1.45f, W / 2, ty, tc, false);
    fc_mask_text(&o->mask[1], o->root, date, aos_font_body, 1.0f, W / 2, DATE_Y, dc, false);
    draw_text_rows(o);
}

/* -------------------------------------------------------------------------- */
/* The microphone (as Eco)                                                    */
/* -------------------------------------------------------------------------- */

static bool want_mic(ojos_t *o);
static void mic_set(ojos_t *o, bool on);

static void guard_cb(lv_timer_t *t)
{
    ojos_t *o = lv_timer_get_user_data(t);
    if (!want_mic(o)) {
        mic_set(o, false);
    }
}

static void mic_set(ojos_t *o, bool on)
{
    if (on == o->mic_on) {
        return;
    }
    if (on) {
        if (!aos_hal_mic_open(AOS_MIC_RATE_HZ)) {
            return;
        }
        o->mic_on = true;
        o->mic_ms = (uint32_t)aos_hal_uptime_ms();
        o->guard = lv_timer_create(guard_cb, 250, o);
    } else {
        aos_hal_mic_close();
        o->mic_on = false;
        if (o->guard) {
            lv_timer_delete(o->guard);
            o->guard = NULL;
        }
    }
#ifdef AOS_SIM_BUILTIN
    printf("[ojos] microphone %s at %u ms\n", on ? "open" : "closed", (unsigned)aos_hal_uptime_ms());
#endif
}

static bool audio_busy(ojos_t *o)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - o->busy_ms >= 500) {
        o->busy_ms = now;
        aos_player_status_t st;
        o->busy = (aos_hal_player_status(&st) && st.state == AOS_PLAYER_PLAYING) ||
                  aos_hal_spk_is_open();
    }
    return o->busy;
}

static bool asleep(const ojos_t *o)
{
    return o->night && o->wake <= 0;
}

/* Lit, the face on the screen, nothing over it, awake, and the gesture on.
 * A toast or a notification over it keeps it deaf a while longer (the alarm
 * rings with beeps under its toast). The simulator always has its dimming
 * veil in the top layer, so there only the notification is asked. */
static bool want_mic(ojos_t *o)
{
    if (!o->cfg.noise || o->aod || asleep(o) || !aos_watchface_live() ||
        aos_watchface_picker_visible()) {
        return false;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
#ifdef AOS_SIM_BUILTIN
    bool covered = aos_notif_ui_visible();
#else
    bool covered = !aos_watchface_can_blit();
#endif
    if (covered) {
        o->hold_until = now + HOLD_MS;
        return false;
    }
    if ((int32_t)(o->hold_until - now) > 0) {
        return false;
    }
    return !audio_busy(o);
}

/* Drains the microphone; a loud enough block makes them squint. */
static void listen(ojos_t *o)
{
    if (!o->mic_on) {
        return;
    }
    float sum = 0;
    int total = 0;
    for (int guard = 0; guard < 8; guard++) {
        int n = aos_hal_mic_read(o->pcm, (int)(sizeof(o->pcm) / sizeof(o->pcm[0])));
        if (n <= 0) {
            break;
        }
        for (int i = 0; i < n; i++) {
            float x = o->pcm[i];
            o->dc += (x - o->dc) * 0.002f;
            float v = x - o->dc;
            sum += v * v;
        }
        total += n;
    }
    if (total == 0 || (uint32_t)aos_hal_uptime_ms() - o->mic_ms < WARM_MS) {
        return;
    }
    float rms = sqrtf(sum / total);
    float db = 20.0f * log10f(rms / 32768.0f + 1e-7f);
    /* RMS in dBFS over a frame: a voice at arm's length is around -40, a
     * shout or a clap near the watch -20 and up */
    static const float THR[3] = { -12.0f, -20.0f, -28.0f };
    float over = db - THR[o->cfg.sens];
#ifdef AOS_SIM_BUILTIN
    if (o->bench && db > o->b_db) {
        o->b_db = db;
    }
#endif
    if (over > 0) {
        if (o->squint <= 0) {
            TRACE(o, "loud, %.0f dBFS: squint", db);
        }
        o->squint = 1.4f;
        o->squint_k = LV_MAX(o->squint_k, LV_CLAMP(0.0f, 0.65f + over / 12.0f, 1.0f));
    }
}

/* -------------------------------------------------------------------------- */
/* Behaviour                                                                  */
/* -------------------------------------------------------------------------- */

static float ease(float rate, float dt)
{
    return 1.0f - expf(-rate * dt);
}

static void approach(float *v, float target, float k)
{
    *v += (target - *v) * k;
    if (fabsf(target - *v) < 0.002f) {
        *v = target;
    }
}

static void start_blink(ojos_t *o, int eye, float len)
{
    if (o->blink > 0) {
        return;
    }
    o->blink = len;
    o->blink_len = len;
    o->blink_eye = eye;
}

/* How shut a blink has the lid, 0..1: quick down, a moment shut, up slower. */
static float blink_amount(const ojos_t *o)
{
    if (o->blink <= 0) {
        return 0;
    }
    float k = 1.0f - o->blink / o->blink_len;   /* 0..1 through it */
    if (k < 0.35f) return smooth(0.0f, 0.35f, k);
    if (k < 0.50f) return 1.0f;
    return 1.0f - smooth(0.50f, 1.0f, k);
}

static void world_update(ojos_t *o, const struct tm *now)
{
    const cfg_t *c = &o->cfg;
    bool night = false;
    if (c->night && c->from != c->to) {
        int h = now->tm_hour;
        night = c->from < c->to ? (h >= c->from && h < c->to) : (h >= c->from || h < c->to);
    }
    if (night && !o->night) {
        o->wake = 0;                            /* bedtime */
    }
    o->night = night;
    aos_battery_t batt;
    if (aos_hal_battery_read(&batt)) {
        if (o->charging_known && batt.charging && !o->charging) {
            o->happy = 3.0f;                    /* the charger: food */
            TRACE(o, "charging: happy");
        }
        o->charging = batt.charging;
        o->charging_known = true;
        o->sleepy = c->battery && batt.percent >= 0 && batt.percent < 20 && !batt.charging;
    }
#ifdef AOS_SIM_BUILTIN
    if (o->demo) {
        o->sleepy = strcmp(o->demo, "sueno") == 0 || strcmp(o->demo, "bostezo") == 0;
        o->night = strcmp(o->demo, "dormido") == 0;
    }
#endif
}

/* The gaze the tilt asks for: towards the low side. Straight ahead is the
 * tilt the watch has been held at lately, so a new way of holding it is
 * looked through after a few seconds. */
static void tilt_gaze(ojos_t *o, float dt, float *gx, float *gy)
{
    float x, y, z;
    if (!aos_watchface_gravity(&x, &y, &z)) {
        x = 0; y = 0.6f; z = 0.8f;
    }
    fc_grav_t *g = &o->grav;
    if (!g->primed) {
        g->x = x; g->y = y; g->z = z;
        g->primed = true;
        o->ny = y;
    }
    /* a jerk: the watch lifted or shaken (against the eased gravity) */
    float jx = x - g->x, jy = y - g->y, jz = z - g->z;
    float jerk = sqrtf(jx * jx + jy * jy + jz * jz);
    float k = ease(9.0f, dt);
    float moved = (fabsf(jx) + fabsf(jy) + fabsf(jz)) * k;
    g->x += jx * k;
    g->y += jy * k;
    g->z += jz * k;
    if (moved > 0.006f * (dt / 0.05f)) {
        o->still = 0;
    } else {
        o->still += dt;
    }
    if (jerk > 0.6f && o->jerk_cool <= 0 && o->cfg.surprise && !asleep(o)) {
        o->surprise = 1.1f;
        o->jerk_cool = 4.0f;
        TRACE(o, "jerk %.2f g: surprise", jerk);
    }
    o->ny += (g->y - o->ny) * ease(0.18f, dt);
    *gx = LV_CLAMP(-1.0f, g->x * 1.9f, 1.0f);
    *gy = LV_CLAMP(-1.0f, (g->y - o->ny) * 2.6f, 1.0f);
}

/* Where they look, the moods, and the pose of each eye, for this frame. */
static void behave(ojos_t *o, float dt)
{
    const cfg_t *c = &o->cfg;
    const look_t *lk = o->lk;
    o->t += dt;

    float tgx = 0, tgy = 0;
    float sgx, sgy;
    tilt_gaze(o, dt, &sgx, &sgy);
    if (c->tilt) {
        tgx = sgx;
        tgy = sgy;
    }
    /* left alone, they glance about */
    if (c->glance && o->still > 1.5f) {
        o->glance_in -= dt;
        if (o->glance_in <= 0) {
            float r = fc_randf(&o->seed);
            if (r < 0.35f) {
                o->glance_x = o->glance_y = 0;
            } else {
                o->glance_x = (fc_randf(&o->seed) * 2 - 1) * 0.95f;
                o->glance_y = (fc_randf(&o->seed) * 2 - 1) * 0.65f;
            }
            o->glance_in = 1.2f + fc_randf(&o->seed) * 3.6f;
            if (fc_randf(&o->seed) < 0.2f) {
                start_blink(o, -1, 0.17f);      /* a blink with the saccade */
            }
        }
    } else {
        o->glance_x *= 1.0f - ease(3.0f, dt);
        o->glance_y *= 1.0f - ease(3.0f, dt);
        o->glance_in = LV_MAX(o->glance_in, 0.6f);
    }
    tgx += o->glance_x;
    tgy += o->glance_y;
    if (o->look_s > 0) {
        o->look_s -= dt;
        tgx = o->look_x;
        tgy = o->look_y;
    }

    /* the clocks of the moods */
    if (o->jerk_cool > 0) o->jerk_cool -= dt;
    if (o->surprise > 0) o->surprise -= dt;
    if (o->happy > 0) o->happy -= dt;
    if (o->squint > 0) {
        o->squint -= dt;
    } else {
        o->squint_k *= 1.0f - ease(4.0f, dt);
    }
    if (o->wake > 0) {
        o->wake -= dt;
    }
    bool sleeping = asleep(o);
    bool sleepy = !sleeping && (o->sleepy || (o->night && o->wake > 0));

    /* yawns: now and then; often when sleepy */
    if (c->yawn && !sleeping && o->yawn < 0) {
        o->yawn_in -= dt;
        if (o->yawn_in <= 0) {
            o->yawn = 0;
            TRACE(o, "yawn");
            o->yawn_in = sleepy ? 35 + fc_randf(&o->seed) * 45 : 150 + fc_randf(&o->seed) * 200;
        }
    }
    if (o->yawn >= 0) {
        o->yawn += dt;
        if (o->yawn > 3.6f) {
            o->yawn = -1;
            start_blink(o, -1, 0.3f);
        }
    }

    /* blinks */
    if (!sleeping) {
        o->blink_in -= dt;
        if (o->blink_in <= 0 && o->yawn < 0) {
            start_blink(o, -1, sleepy ? 0.42f : 0.16f);
            o->blink_in = sleepy ? 1.5f + fc_randf(&o->seed) * 2.5f : 2.2f + fc_randf(&o->seed) * 4.0f;
            if (!sleepy && fc_randf(&o->seed) < 0.12f) {
                o->blink_in = 0.32f;            /* a double blink */
            }
        }
    }
    if (o->blink > 0) {
        o->blink -= dt;
    }

    /* the targets */
    pose_t t = { tgx, tgy, lk->rest_up, 0, 0, lk->tilt, 1, 1, 1 };
    float lid_rate = 12, size_rate = 10;
    if (sleeping) {
        t.up = 0;
        t.tilt = 0;
        t.gx = t.gy = 0;
        lid_rate = 3;
    } else {
        if (sleepy) {
            t.up = 0.42f;
            t.tilt = lk->tilt + 0.16f;
            t.raise = 0.08f;
            t.gy = LV_CLAMP(-1.0f, t.gy * 0.6f + 0.3f, 1.0f);
            t.pupil = 1.15f;
        }
        if (o->happy > 0) {
            t.smile = 1;
            t.up = LV_MAX(t.up, lk->rest_up);
            t.raise = 0;
        }
        if (o->squint_k > 0.01f) {
            float k = o->squint_k;
            t.up += (0.30f - t.up) * k;
            t.raise += (0.50f - t.raise) * k;
            t.tilt += (-0.35f - t.tilt) * k;
            t.smile *= 1.0f - k;
            t.scale = 1.0f - 0.04f * k;
        }
        if (o->surprise > 0) {
            t.up = 1.22f;
            t.raise = 0;
            t.smile = 0;
            t.tilt = 0;
            t.scale = 1.12f;
            t.pupil = 0.55f;
            lid_rate = size_rate = 28;
        }
        if (o->yawn >= 0) {
            float y = o->yawn;
            if (y < 0.7f) {                     /* the lids go heavy */
                t.up = 0.22f; t.tilt = 0.40f; t.raise = 0.2f; t.squash = 0.96f;
                lid_rate = 5;
            } else if (y < 2.5f) {              /* squeezed shut, stretched */
                t.up = 0; t.raise = 1; t.tilt = 0.45f; t.squash = 0.86f; t.scale = 1.03f;
                lid_rate = 8;
            } else {                            /* open again, watery */
                t.up = sleepy ? 0.42f : 0.62f; t.tilt = 0.2f; t.squash = 1.0f;
                t.pupil = 1.2f;
                lid_rate = 3;
            }
            t.gy = 0.15f;
            t.gx *= 0.3f;
        }
    }
    float kl = ease(lid_rate, dt), ks = ease(size_rate, dt);
    float kg = ease(o->look_s > 0 || o->still < 1.5f ? 14.0f : 20.0f, dt);
    float kp = ease(6.0f, dt);
    float b = blink_amount(o);
    for (int i = 0; i < 2; i++) {
        pose_t *p = &o->pose[i];
        approach(&p->gx, LV_CLAMP(-1.0f, t.gx, 1.0f), kg);
        approach(&p->gy, LV_CLAMP(-1.0f, t.gy, 1.0f), kg);
        approach(&p->up, t.up, kl);
        approach(&p->raise, t.raise, kl);
        approach(&p->smile, t.smile, ease(8.0f, dt));
        approach(&p->tilt, t.tilt, kl);
        approach(&p->scale, t.scale, ks);
        approach(&p->squash, t.squash, ks);
        approach(&p->pupil, t.pupil, kp);
    }
    o->blink_b = b;
}

/* The pose drawn: the eased one with the blink on top, and the gaze moving
 * the upper lid a little, as a real one does (it follows the eye down). */
static pose_t pose_drawn(const ojos_t *o, int side)
{
    pose_t p = o->pose[side];
    float b = (o->blink_eye < 0 || o->blink_eye == side) ? o->blink_b : 0;
    p.up = p.up * (1.0f - b) - 0.10f * LV_MAX(0.0f, p.gy) * (p.up < 1.0f ? 1.0f : 0.0f);
    p.up = LV_MAX(0.0f, p.up);
    return p;
}

/* Draws the eyes whose pose changed; 'force' is a mask of eyes to draw anyway. */
static void render(ojos_t *o, unsigned force)
{
    for (int i = 0; i < 2; i++) {
        pose_t p = pose_drawn(o, i);
        int32_t k[10];
        pose_key(&p, k);
        if ((force & (1u << i)) || !o->drawn[i] || memcmp(k, o->key[i], sizeof(k)) != 0) {
            memcpy(o->key[i], k, sizeof(k));
            draw_eye(o, i, &p);
#ifdef AOS_SIM_BUILTIN
            o->b_draws++;
#endif
        }
    }
}

/* The yawn's mouth, between the eyes and the time: a dark oval that opens
 * and closes. Its rows are its own (MOUTH_Y0..): no eye reaches them. */
static float mouth_open(const ojos_t *o)
{
    if (o->yawn < 0) {
        return 0;
    }
    return smooth(0.3f, 1.1f, o->yawn) * (1.0f - smooth(2.3f, 2.9f, o->yawn));
}

static void draw_mouth(ojos_t *o, float k)
{
    for (int y = MOUTH_Y0; y < MOUTH_Y1; y++) {
        for (int x = MOUTH_X0; x < MOUTH_X1; x++) {
            o->big[y * W + x] = bg_at(o, x, y);
        }
    }
    if (k > 0.02f) {
        float rx = 9.0f + 13.0f * k, ry = 4.0f + 20.0f * k;
        uint16_t inside = fc_hex(0x3A0C12), edge = o->lk->glow ? o->c1 : o->c2;
        uint16_t tongue = fc_hex(0xB04A5A);
        float lw = 3.0f;
        for (int y = MOUTH_Y0; y < MOUTH_Y1; y++) {
            float dy = y + 0.5f - MOUTH_Y;
            for (int x = MOUTH_X0; x < MOUTH_X1; x++) {
                float dx = x + 0.5f - W / 2.0f;
                float d = sqrtf((dx / rx) * (dx / rx) + (dy / ry) * (dy / ry));
                float dist = (d - 1.0f) * LV_MIN(rx, ry);      /* px from the edge */
                if (dist > lw + 1) {
                    continue;
                }
                uint16_t *p = &o->big[y * W + x];
                if (dist < 0) {
                    uint16_t c = inside;
                    /* the tongue, low in it */
                    float tx = dx / (rx * 0.62f), ty = (dy - ry * 0.62f) / (ry * 0.45f);
                    float tt = tx * tx + ty * ty;
                    if (tt < 1.0f) {
                        c = fc_mix(c, tongue, (uint32_t)(LV_MIN(1.0f, (1.0f - tt) * 6.0f) * 255));
                    }
                    *p = c;
                }
                float al = LV_CLAMP(0.0f, lw * 0.5f - fabsf(dist) + 0.5f, 1.0f);
                if (al > 0) {
                    *p = fc_mix(*p, edge, (uint32_t)(al * 255));
                }
            }
        }
    }
    o->mouth_drawn = k;
    mark(o, MOUTH_Y0, MOUTH_Y1);
}

static void mouth_step(ojos_t *o)
{
    float k = o->aod ? 0 : mouth_open(o);
    if (fabsf(k - o->mouth_drawn) > 0.015f || (k == 0 && o->mouth_drawn > 0)) {
        draw_mouth(o, k);
    }
}

/* Zs: one every 1.8 s while asleep and the eyes are shut, drawn eight times
 * a second. Their corner overlaps the right eye's box: an eye drawn wipes
 * them until the next draw, and when they go the right eye is drawn again. */
static void zs_step(ojos_t *o, float dt)
{
    bool shut = o->pose[0].up < 0.02f && o->pose[1].up < 0.02f;
    bool sleeping = asleep(o) && !o->aod && shut;
    bool any = false, gone = false;
    for (int i = 0; i < NZ; i++) {
        if (o->z[i].age > 0) {
            o->z[i].age += dt;
            if (o->z[i].age >= 2.6f || !sleeping) {
                o->z[i].age = 0;
                gone = true;
            }
            any = true;
        }
    }
    if (sleeping) {
        o->z_in -= dt;
        if (o->z_in <= 0) {
            o->z_in = 1.8f;
            for (int i = 0; i < NZ; i++) {
                if (o->z[i].age <= 0) {
                    o->z[i] = (zz_t){ 0.001f, (float)o->zbox.x0 + 22, (float)o->zbox.y1 - 22 };
                    any = true;
                    break;
                }
            }
        }
    } else {
        o->z_in = 0.6f;
    }
    o->z_since += dt;
    if (any && (o->z_since >= 0.12f || gone)) {
        o->z_since = 0;
        draw_zs(o);
        if (!sleeping) {
            render(o, 2);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The callbacks                                                              */
/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
static uint32_t us_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000);
}

/* OJOS_DEMO=<mood> holds a mood, for screenshots: sorpresa, ruido, sueno,
 * bostezo, contento, dormido, mirar */
static void demo_hold(ojos_t *o)
{
    const char *d = o->demo;
    if (!d) {
        return;
    }
    if (strcmp(d, "sorpresa") == 0) {
        o->surprise = 1;
    } else if (strcmp(d, "ruido") == 0) {
        o->squint = 1;
        o->squint_k = 1;
    } else if (strcmp(d, "contento") == 0) {
        o->happy = 1;
    } else if (strcmp(d, "bostezo") == 0 && o->yawn < 0) {
        o->yawn = 1.2f;
    } else if (strcmp(d, "mirar") == 0) {
        o->look_s = 1;
        o->look_x = 0.8f;
        o->look_y = -0.5f;
    }
    if (strcmp(d, "bostezo") == 0 && o->yawn > 1.6f) {
        o->yawn = 1.6f;
    }
    o->blink_in = 10;
}
#endif

static void frame(void *ctx, uint32_t dt_ms)
{
    ojos_t *o = ctx;
    if (!o || o->aod) {
        return;
    }
#ifdef AOS_SIM_BUILTIN
    uint32_t t0 = o->bench ? us_now() : 0;
    demo_hold(o);
#endif
    float dt = LV_MIN(dt_ms, 150) / 1000.0f;
    mic_set(o, want_mic(o));
    listen(o);
    behave(o, dt);
    render(o, 0);
    zs_step(o, dt);
    mouth_step(o);
    flush(o);
#ifdef AOS_SIM_BUILTIN
    if (o->bench) {
        o->b_us += us_now() - t0;
        o->b_frames++;
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        if (now - o->b_t0 >= 2000) {
            printf("[ojos] %u frames, %u eyes drawn, %u rows shown a frame, %u us a frame, loudest %.0f dBFS\n",
                   (unsigned)o->b_frames, (unsigned)o->b_draws,
                   (unsigned)(o->b_rows / o->b_frames), (unsigned)(o->b_us / o->b_frames), o->b_db);
            o->b_db = -120;
            o->b_frames = o->b_draws = o->b_rows = o->b_us = 0;
            o->b_t0 = now;
        }
    }
#endif
}

static void redraw_all(ojos_t *o)
{
    for (int y = BAND_Y0; y < TEXT_Y0; y++) {
        for (int x = 0; x < W; x++) {
            o->big[y * W + x] = bg_at(o, x, y);
        }
    }
    o->drawn[0] = o->drawn[1] = false;
    o->mouth_drawn = 0;
    o->z_y0 = o->z_y1 = 0;
    mark(o, BAND_Y0, TEXT_Y0);
    render(o, 3);
    if (asleep(o) && !o->aod) {
        draw_zs(o);
    }
}

/* A new configuration: the look, the whole screen. */
static void apply_cfg(ojos_t *o)
{
    apply_look(o);
    struct tm now;
    aos_hal_time_now(&now);
    world_update(o, &now);
    text_update(o, &now, true);
    redraw_all(o);
}

static void *create(lv_obj_t *root)
{
    ojos_t *o = lv_malloc_zeroed(sizeof(ojos_t));
    if (!o) {
        return NULL;
    }
    o->root = root;
    /* the canvas' buffer and the two strips, PSRAM (calloc of more than 1 KB
     * goes there; the strips are asked for it by name) */
    o->big = calloc((size_t)W * H, sizeof(uint16_t));
    if (!o->big) {
        lv_free(o);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        o->strip[i] = heap_caps_malloc(W * FC_STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!o->strip[0] || !o->strip[1]) {
        heap_caps_free(o->strip[0]);
        heap_caps_free(o->strip[1]);
        o->strip[0] = o->strip[1] = NULL;
        o->no_blit = true;
    }
#else
    o->no_blit = true;
    o->demo = getenv("OJOS_DEMO");
    o->bench = getenv("OJOS_BENCH") != NULL;
    o->b_t0 = (uint32_t)aos_hal_uptime_ms();
#endif
    o->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(o->canvas, o->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(o->canvas, W, H);
    lv_obj_set_pos(o->canvas, 0, 0);
    lv_obj_remove_flag(o->canvas, LV_OBJ_FLAG_CLICKABLE);

    o->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    o->dirty0 = H;
    o->blink_in = 1.5f;
    o->glance_in = 1.0f;
    o->yawn = -1;
    o->yawn_in = 90 + fc_randf(&o->seed) * 120;
    o->zbox = (box_t){ (int16_t)(W / 2 + 40), BAND_Y0, (int16_t)(W - 8), (int16_t)(EYE_Y - 8) };
    for (int i = 0; i < 2; i++) {
        o->pose[i] = (pose_t){ 0, 0, 1, 0, 0, 0, 1, 1, 1 };
    }
    cfg_load(o);
    o->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    apply_look(o);
    struct tm now;
    aos_hal_time_now(&now);
    world_update(o, &now);
    for (int i = 0; i < 2; i++) {
        o->pose[i].up = asleep(o) ? 0 : o->lk->rest_up;
        o->pose[i].tilt = o->lk->tilt;
    }
#ifdef AOS_SIM_BUILTIN
    if (o->demo && strcmp(o->demo, "dormido") == 0) {
        o->z[0] = (zz_t){ 1.1f, (float)o->zbox.x0 + 22, (float)o->zbox.y1 - 22 };
        o->z[1] = (zz_t){ 2.0f, (float)o->zbox.x0 + 22, (float)o->zbox.y1 - 22 };
    }
#endif
    text_update(o, &now, true);
    redraw_all(o);
    /* the new canvas is drawn whole by LVGL: nothing to push (in the picker
     * the face is a preview under it) */
    o->dirty0 = H;
    o->dirty1 = 0;
    return o;
}

static void refresh(void *ctx, const struct tm *now)
{
    ojos_t *o = ctx;
    if (!o) {
        return;
    }
    /* under the launcher or the control centre there are no frames: the
     * microphone is closed here */
    if (o->mic_on && !aos_watchface_live()) {
        mic_set(o, false);
    }
    /* the battery and the night: every two seconds is plenty */
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (up - o->world_ms >= 2000 || o->aod) {
        o->world_ms = up;
        world_update(o, now);
    }
    if (!o->aod) {
        if (up - o->cfg_ms > 10000) {
            o->cfg_ms = up;
            if (cfg_load(o)) {
                apply_cfg(o);
                flush(o);
                return;
            }
        }
    }
    text_update(o, now, false);
    flush(o);
}

static void set_aod(void *ctx, bool aod)
{
    ojos_t *o = ctx;
    if (!o || o->aod == aod) {
        return;
    }
    o->aod = aod;
    struct tm now;
    aos_hal_time_now(&now);
    if (aod) {
        mic_set(o, false);
        o->squint = o->surprise = o->happy = 0;
        o->squint_k = 0;
        o->yawn = -1;
        o->blink = 0;
        o->look_s = 0;
        memset(o->z, 0, sizeof(o->z));
        /* dimmed: shut */
        for (int i = 0; i < 2; i++) {
            o->pose[i] = (pose_t){ 0, 0, 0, 0, 0, 0, 1, 1, 1 };
        }
    } else {
        o->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        if (cfg_load(o)) {
            apply_look(o);
        }
        world_update(o, &now);
        o->grav.primed = false;
        o->still = 0;
        /* waking: the eyes open from shut, startled if lifting it is on */
        if (!asleep(o) && o->cfg.surprise) {
            o->surprise = 0.9f;
            o->jerk_cool = 3.0f;
        }
        TRACE(o, "lit: %s", asleep(o) ? "asleep" : o->cfg.surprise ? "surprise" : "awake");
    }
    text_update(o, &now, true);
    redraw_all(o);
    flush(o);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    ojos_t *o = ctx;
    if (!o || what != AOS_FACE_TOUCH_TAP || o->aod) {
        return false;
    }
    const look_t *lk = o->lk;
    bool on_eye = false;
    for (int i = 0; i < 2; i++) {
        float cx = W / 2.0f + (i ? 1 : -1) * lk->sep;
        float dx = (x - cx) / (lk->rx * 1.25f), dy = (y - EYE_Y) / (lk->ry * 1.25f);
        if (dx * dx + dy * dy < 1.0f) {
            on_eye = true;
        }
    }
    if (asleep(o)) {
        /* woken at night: drowsy a while, a yawn, then back to sleep */
        o->wake = 14.0f;
        o->yawn = -1;
        o->yawn_in = 1.0f;
        TRACE(o, "tap asleep: awake 14 s");
        return true;
    }
    if (on_eye && o->cfg.tap) {
        o->blink = 0;
        start_blink(o, -1, 0.22f);
        o->blink_in = 2.5f;
        TRACE(o, "tap on an eye: blink");
        return true;
    }
    /* beside them: they look at the finger */
    o->look_s = 1.8f;
    o->look_x = LV_CLAMP(-1.0f, (x - W / 2.0f) / 140.0f, 1.0f);
    o->look_y = LV_CLAMP(-1.0f, (y - EYE_Y) / 140.0f, 1.0f);
    TRACE(o, "tap at %d,%d: look %.2f, %.2f", x, y, o->look_x, o->look_y);
    return true;
}

static void destroy(void *ctx)
{
    ojos_t *o = ctx;
    if (!o) {
        return;
    }
    mic_set(o, false);
    for (int i = 0; i < 2; i++) {
        fc_mask_free(&o->mask[i]);
    }
    /* the canvas goes with the face's root; its buffer is ours */
#ifndef AOS_SIM_BUILTIN
    if (o->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        while ((uint32_t)aos_hal_uptime_ms() - t0 < 3) {
        }
        heap_caps_free(o->strip[0]);
        heap_caps_free(o->strip[1]);
    }
#endif
    free(o->ring);
    free(o->big);
    lv_free(o);
}

static bool ojos_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Ojos");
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

AOS_FACE_ENTRY(ojos_get);
