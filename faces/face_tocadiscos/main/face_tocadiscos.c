/*
 * AmoledOS - Tocadiscos: a turntable seen from above, with a record that
 * turns.
 *
 * The screen is the turntable: a plinth (walnut, brushed aluminium or matte
 * black), an aluminium platter with its strobe dots, a record on it and the
 * tonearm in the top right corner, on its base, with its rest.
 *
 *   - The record turns slowly, clockwise: 10 rpm while the watch's music
 *     plays, and stops while it is paused (not 33 1/3: at the few frames a
 *     second it is drawn, faster only strobes). Without music it turns at
 *     4 rpm for 20 s after the screen lights or a touch, then the motor goes
 *     off and it coasts to a stop.
 *   - The label carries the time and the date; with music, the time and the
 *     song's title.
 *   - The tonearm is the minute hand: the stylus goes from the edge of the
 *     record (minute 0) to the run-out (minute 59) across the hour and glides
 *     back at the next, like a side that ends. With music, it follows the
 *     song instead (the page can keep it on the minutes).
 *   - A tap on the label pauses the music, plays it on, or plays the last
 *     song heard.
 *   - Scratch: a finger dragged on the record holds it and turns it, either
 *     way; let go and the motor takes it back up to speed. With the player
 *     stopped, the speaker plays what the groove has under the stylus at the
 *     finger's speed: a voice's "ahh", a kick and a snare, backwards too.
 *
 * Drawing, at full resolution, all in PSRAM:
 *
 *   - the plinth and everything on it that does not move are drawn once into
 *     'bg' (again when the settings change);
 *   - the record is NOT rotated as an image (LVGL's image rotation costs
 *     tens of milliseconds a frame on the S3). Every pixel of the platter
 *     has, worked out once, its radius and its angle ('pix'), and the record
 *     is a polar texture ('tex', radius x 512 angles): turning it is
 *     reading each pixel's texel at its angle minus the turn. The sheen is
 *     the light's, fixed on the screen, so the grooves' shimmer slides
 *     through its narrow core as the record turns, as on a real one;
 *   - most of the platter looks the same at any turn (the grooves outside
 *     the sheen's core, the label's paper, the rim, whose strobe dots stand
 *     still as under a strobe lamp): only the pixels that do change ('dyn':
 *     the label's printed ring, the etching, the grooves in the sheen's
 *     core; about 18 000 of the platter's 80 000, all of them on the picture
 *     disc) are drawn again as it turns, and only their windows, a strip of
 *     rows each, are pushed;
 *   - the middle of the label (the time) does not turn: it is a small
 *     picture of its own ('lab'), made when the minute or the song changes;
 *   - the tonearm and its shadow are a layer of their own ('ov*'), drawn
 *     again only when the arm moves (every few seconds as a minute hand);
 *   - what changes is pushed straight to the panel when nothing is over the
 *     face, through LVGL otherwise. The record is drawn 8 times a second
 *     (the picture disc 4, but 8 under the finger); stopped, nothing is.
 *
 * Dimmed: black, the record's and the label's edges as two faint rings, the
 * arm as a faint line, and the time and the date in grey. Nothing moves.
 *
 * Settings: face_tocadiscos.cfg beside the face in the flash, key=value lines
 * written by its page in the portal (/face_tocadiscos):
 *   vinilo=negro|rojo|picture      the record: black, red translucent, a
 *                                  picture disc
 *   plato=madera|aluminio|negro    the plinth
 *   brazo=cancion|minutos          with music the arm follows the song, or
 *                                  always marks the minutes
 *   sonido=1|0                     the scratch's sound
 * Read when the face is made, when the screen lights and every 10 s while
 * it is lit.
 *
 * Simulator switches (getenv() is always NULL on the board): TOCA_HORA=HH:MM
 * fixes the clock, TOCA_ROT=<0..511> freezes the record at that turn,
 * TOCA_VINILO, TOCA_PLATO, TOCA_BRAZO, TOCA_SONIDO override the settings,
 * TOCA_SCRATCH=1 scratches by itself after a second, TOCA_BENCH=1 prints
 * what the building and the frames cost.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_common.h"

#ifndef AOS_SIM_BUILTIN
#include "esp_heap_caps.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FACE_ID     "face.tocadiscos"
#define CFG_FILE    "face_tocadiscos.cfg"
#define CFG_EVERY   10000

#define W           368
#define H           448
#define STRIP       20                  /* rows the panel takes at a time */
#define PI_F        3.14159265f

#define FRAME_MS    125                 /* 8 fps at most */
#define PIC_MS      240                 /* the picture disc turns at 4 fps */
#define SPIN_MS     20000               /* without music it turns this long, then stops */

/* The platter. The centre is a pixel corner, so the four quadrants (and the
 * eight octants) are mirror images of each other. */
#define CX          168
#define CY          236
#define R_S         58                  /* the label's still middle          */
#define R_RING      74                  /* the printed ring round it         */
#define R_L         76                  /* the label's edge                  */
#define R_DW        88                  /* the dead wax ends, grooves begin  */
#define R_GO        146                 /* the grooves end, the lead-in      */
#define R_REC       152                 /* the record's edge                 */
#define R_RIM       153.5f              /* the platter's rim begins          */
#define R_P         160                 /* the platter's edge                */
#define NA          512                 /* angles round the texture          */
#define K_RIM       ((int)((R_RIM - R_S) * 2.0f))   /* the first texture row of the rim */
#define DSTRIPS     ((H + STRIP - 1) / STRIP)
#define NR          ((R_P - R_S) * 2)   /* texture rows: half pixels         */
#define BX0         (CX - R_P - 1)
#define BY0         (CY - R_P - 1)
#define BW          (2 * R_P + 2)
#define BH          (2 * R_P + 2)
#define LS          (2 * R_S + 2)       /* the still label's picture         */
#define LX0         (CX - R_S - 1)
#define LY0         (CY - R_S - 1)

/* Where the stylus runs, as the minute hand: minute 0 to the hour's end */
#define R_OUT       144.0f
#define R_IN        88.5f

/* The tonearm */
#define PX          338.0f              /* the pivot */
#define PY          62.0f
#define ARM_L       230.0f              /* pivot to stylus */
#define TH_REST     86.0f               /* degrees, on its rest */
#define ARM_DEG_S   14.0f               /* how fast it swings, at most */
#define SHX         7.0f                /* its shadow's offset */
#define SHY         10.0f

/* The tonearm's layer: the region it can ever cover, shadow included */
#define OX0         176
#define OY0         0
#define OW          (W - OX0)
#define OH          330

/* Turning speeds, in texture steps a second */
#define OM_PLAY     (NA * 10.0f / 60.0f)
#define OM_IDLE     (NA * 4.0f / 60.0f)

/* The scratch */
#define SR          16000
#define TRACK       (SR * 9 / 5)        /* a turn at 33 1/3 rpm: 1.8 s */
#define SND_LEAD    (SR / 5)            /* what is kept queued: 200 ms */
#define SND_CLOSE   1500                /* ms of quiet before letting go */
#define ARM_MS      120                 /* a stroke is the face's after this */
#define ARM_PX      10
#define ARM_SIDE_PX 6

/* The 33 button's lamp, and the plinth kept under it */
#define LAMP_X      100
#define LAMP_Y      414
#define LAMP_W      25
#define LAMP_H      27

/* Palette entries of the texture */
#define P_PAPER     128                 /* 128..159 paper to ink    */
#define P_ACCENT    160                 /* 160..191 paper to accent */
#define P_METAL     192                 /* 192..223 the rim         */
#define P_ETCH      224                 /* 224..239 the dead wax's etching */
#define P_GAP       240                 /* between the record and the rim */
#define P_DOT       241                 /* a strobe dot             */

enum { VIN_NEGRO, VIN_ROJO, VIN_PICTURE, N_VIN };
enum { PLATO_MADERA, PLATO_ALU, PLATO_NEGRO, N_PLATO };

static const char *const VIN_KEY[N_VIN] = { "negro", "rojo", "picture" };
static const char *const PLATO_KEY[N_PLATO] = { "madera", "aluminio", "negro" };

typedef struct {
    int16_t x0, y0, x1, y1;             /* x1, y1 exclusive */
} rect_t;

typedef struct {
    int  vin;
    int  plato;
    bool song;                          /* the arm follows the song */
    bool sound;
} cfg_t;

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *big;                     /* W x H: the canvas */
    uint16_t  *bg;                      /* W x H: the plinth */
    uint32_t  *pix;                     /* BW x BH: angle | row << 9 | sheen << 17 | cover << 25 */
    uint8_t   *tex;                     /* NR x NA */
    uint16_t  *lab;                     /* LS x LS: the still label */
    uint8_t   *ova;                     /* OW x OH: the arm's alpha */
    uint8_t   *ovs;                     /* OW x OH: its shadow's    */
    uint16_t  *ovc;                     /* OW x OH: its colour      */
    int16_t    ox0[OH], ox1[OH];        /* what the layer has, row by row */
    rect_t     ov_box;
    int16_t    sx0[BH], sx1[BH];        /* the platter, row by row */
    /* The pixels of the platter whose colour depends on the turn ("dyn"):
     * the label's printed ring, the etching, the grooves inside the narrow
     * sheen. Everything else on the platter looks the same at any turn and
     * is drawn only when something over it changes. */
    uint32_t  *dyn;                     /* by << 9 | bx, in the platter's box, row by row */
    int        ndyn;
    int16_t    dx0[DSTRIPS], dx1[DSTRIPS];  /* their columns, per strip of rows */
    uint8_t    broad_a[NA];             /* the broad sheen by angle */
    uint8_t    rfr[NR];                 /* the sheen's strength by texture row */
    uint8_t    growg[NR];               /* the row's mean gloss */
    uint16_t   palc[256];
    uint8_t    palg[256];
    uint16_t   hl;                      /* the sheen's colour */
    uint16_t   paper, ink, accent;
    uint16_t   lamp_patch[LAMP_W * LAMP_H];    /* the plinth under the 33's lamp */
    int16_t    sint[1024];              /* sine, 1024 to the turn, x 32767 */

    uint16_t  *strip[2];
    uint8_t    flip;
    bool       no_blit;

    cfg_t      cfg;
    char       cfg_sig[160];
    uint32_t   cfg_ms;
    bool       aod;

    /* the record */
    float      rot;                     /* texture steps, 0..NA */
    int        drawn_rot;
    float      omega;                   /* steps a second */
    uint32_t   spin_until;              /* without music, it stops after this */
    float      groove;                  /* where the stylus is: samples, 0..TRACK */
    bool       frozen;                  /* TOCA_ROT */

    /* the arm */
    float      th;                      /* degrees */
    float      th_drawn;
    bool       th_init;

    /* the music */
    aos_player_status_t ps;
    uint32_t   ps_ms;

    /* the label */
    char       lab_key[200];
    int        aod_min;

    /* the finger */
    bool       down, armed, blocked, on_label;
    int16_t    px0, py0;
    int        moved;
    uint32_t   down_ms;
    float      fa_prev;                 /* the finger's angle, steps, unwrapped */
    float      grab;
    float      hand_rot;
    bool       hand_new;

    /* the sound */
    bool       snd_open;
    bool       snd_on;                  /* this stroke makes sound */
    float      snd_pos;                 /* the groove written up to */
    float      snd_gate;
    float      snd_lp;
    uint32_t   snd_quiet_ms;
    uint32_t   noise;
    int16_t    wt[128];                 /* one period of the voice */

    /* drawing */
    rect_t     dirty;
    bool       any_dirty;
    uint32_t   last_draw_ms;

#ifdef AOS_SIM_BUILTIN
    int        sim_base;
    uint32_t   sim_t0;
    bool       bench;
    int        demo;                    /* TOCA_SCRATCH: the step it is at */
    uint32_t   demo_t0;
#endif
} toca_t;

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

#ifdef AOS_SIM_BUILTIN
#include <sys/time.h>
static uint64_t bench_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000u + (uint64_t)tv.tv_usec;
}
#endif

/* how long the record turns without music (TOCA_SPIN=<ms> in the simulator) */
static uint32_t spin_ms(void)
{
#ifdef AOS_SIM_BUILTIN
    const char *e = getenv("TOCA_SPIN");
    if (e) return (uint32_t)atoi(e);
#endif
    return SPIN_MS;
}

static inline uint16_t swap16(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

static inline float minf(float a, float b)
{
    return a < b ? a : b;
}

static inline float maxf(float a, float b)
{
    return a > b ? a : b;
}

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

/* the colour c with each channel scaled by k (0..2, saturating) */
static uint16_t shade(uint16_t c, float k)
{
    int r = (int)(((c >> 11) & 31) * k), gg = (int)(((c >> 5) & 63) * k), b = (int)((c & 31) * k);
    if (r > 31) r = 31;
    if (gg > 63) gg = 63;
    if (b > 31) b = 31;
    if (r < 0) r = 0;
    if (gg < 0) gg = 0;
    if (b < 0) b = 0;
    return (uint16_t)((r << 11) | (gg << 5) | b);
}

static uint16_t lerp565(uint16_t a, uint16_t b, float t)
{
    return fc_mix(a, b, (uint32_t)clampf(t * 255.0f, 0, 255));
}

static rect_t rect_union(rect_t a, rect_t b)
{
    if (a.x1 <= a.x0 || a.y1 <= a.y0) return b;
    if (b.x1 <= b.x0 || b.y1 <= b.y0) return a;
    rect_t r = { LV_MIN(a.x0, b.x0), LV_MIN(a.y0, b.y0), LV_MAX(a.x1, b.x1), LV_MAX(a.y1, b.y1) };
    return r;
}

static void mark(toca_t *g, rect_t r)
{
    g->dirty = g->any_dirty ? rect_union(g->dirty, r) : r;
    g->any_dirty = true;
}

static const rect_t LABEL = { LX0, LY0, LX0 + LS, LY0 + LS };
static const rect_t SCREEN = { 0, 0, W, H };

/* -------------------------------------------------------------------------- */
/* The time                                                                   */
/* -------------------------------------------------------------------------- */

static void now_tm(toca_t *g, struct tm *out)
{
    aos_hal_time_now(out);
#ifdef AOS_SIM_BUILTIN
    if (g->sim_base >= 0) {
        int s = g->sim_base + (int)((up_ms() - g->sim_t0) / 1000);
        out->tm_hour = (s / 3600) % 24;
        out->tm_min = (s / 60) % 60;
        out->tm_sec = s % 60;
    }
#else
    (void)g;
#endif
}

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

static int key_index(const char *v, const char *const *keys, int n, int def)
{
    for (int i = 0; i < n; i++) {
        if (strcmp(v, keys[i]) == 0) {
            return i;
        }
    }
    return def;
}

/* Returns whether the settings differ from the ones read last time. */
static bool cfg_load(toca_t *g)
{
    char path[128], txt[160];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (g->cfg_sig[0] && strcmp(txt[0] ? txt : "-", g->cfg_sig) == 0) {
        return false;
    }
    snprintf(g->cfg_sig, sizeof(g->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &g->cfg;
    c->vin = VIN_NEGRO;
    c->plato = PLATO_MADERA;
    c->song = true;
    c->sound = true;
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
            if (strcmp(k, "vinilo") == 0) {
                c->vin = key_index(v, VIN_KEY, N_VIN, VIN_NEGRO);
            } else if (strcmp(k, "plato") == 0) {
                c->plato = key_index(v, PLATO_KEY, N_PLATO, PLATO_MADERA);
            } else if (strcmp(k, "brazo") == 0) {
                c->song = strcmp(v, "minutos") != 0;
            } else if (strcmp(k, "sonido") == 0) {
                c->sound = atoi(v) != 0;
            }
        }
        line = next;
    }
#ifdef AOS_SIM_BUILTIN
    const char *e;
    if ((e = getenv("TOCA_VINILO"))) c->vin = key_index(e, VIN_KEY, N_VIN, VIN_NEGRO);
    if ((e = getenv("TOCA_PLATO"))) c->plato = key_index(e, PLATO_KEY, N_PLATO, PLATO_MADERA);
    if ((e = getenv("TOCA_BRAZO"))) c->song = strcmp(e, "minutos") != 0;
    if ((e = getenv("TOCA_SONIDO"))) c->sound = atoi(e) != 0;
#endif
    return true;
}

/* -------------------------------------------------------------------------- */
/* Text                                                                       */
/* -------------------------------------------------------------------------- */

/* Blends mask 'm' (its x, y in the target's coordinates) into 'dst'. */
static void blend_mask(uint16_t *dst, int stride, int dw, int dh, const fc_mask_t *m, uint16_t col)
{
    if (!m->a) {
        return;
    }
    for (int y = 0; y < m->h; y++) {
        int ty = m->y + y;
        if (ty < 0 || ty >= dh) continue;
        const uint8_t *a = m->a + y * m->w;
        uint16_t *t = dst + ty * stride;
        for (int x = 0; x < m->w; x++) {
            int tx = m->x + x;
            if (a[x] && tx >= 0 && tx < dw) {
                t[tx] = fc_mix(t[tx], col, a[x]);
            }
        }
    }
}

/* Draws 'text' into 'dst' centred on (cx, cy). */
static void put_text(toca_t *g, uint16_t *dst, int stride, int dw, int dh, const char *text,
                     const lv_font_t *font, float scale, int cx, int cy, uint16_t col)
{
    fc_mask_t m = { 0 };
    if (fc_mask_text(&m, g->root, text, font, scale, cx, cy, col, false)) {
        blend_mask(dst, stride, dw, dh, &m, col);
    }
    fc_mask_free(&m);
}

static int text_w(const char *s, const lv_font_t *font, float scale)
{
    lv_point_t size;
    lv_text_get_size(&size, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)(size.x * scale);
}

/* The longest start of 's' (cut between words if it can, else between
 * letters) no wider than 'maxw', into 'out'. Returns where the rest begins. */
static const char *fit(const char *s, const lv_font_t *font, float scale, int maxw, char *out, size_t n)
{
    while (*s == ' ') s++;
    size_t len = strlen(s);
    if (len >= n) len = n - 1;
    memcpy(out, s, len);
    out[len] = '\0';
    if (text_w(out, font, scale) <= maxw && len == strlen(s)) {
        return s + len;
    }
    /* by words */
    size_t best = 0;
    for (size_t i = 1; i <= len; i++) {
        if (i == len || s[i] == ' ') {
            char save = out[i];
            out[i] = '\0';
            bool ok = text_w(out, font, scale) <= maxw;
            out[i] = save;
            if (!ok) break;
            best = i;
        }
    }
    if (!best) {
        /* by letters, on UTF-8 boundaries */
        for (size_t i = 1; i <= len; i++) {
            if (i < len && ((unsigned char)s[i] & 0xC0) == 0x80) continue;
            char save = out[i];
            out[i] = '\0';
            bool ok = text_w(out, font, scale) <= maxw;
            out[i] = save;
            if (!ok) break;
            best = i;
        }
    }
    if (!best) best = 1;
    out[best] = '\0';
    return s + best;
}

/* -------------------------------------------------------------------------- */
/* The record's texture                                                       */
/* -------------------------------------------------------------------------- */

static inline float row_r(int k)
{
    return R_S + (k + 0.5f) * 0.5f;
}

static inline int isin(const toca_t *g, int phase)      /* phase: 1024 a turn */
{
    return g->sint[phase & 1023];
}

/* The picture disc's picture, at (x, y) from the centre: a sunset over a
 * neon sea. Returns a palette index 0..127. */
static int picture(float x, float y)
{
    const float hz = 18.0f;             /* the horizon */
    if (y < hz) {
        /* the sun, cut by bands towards its bottom */
        float sx = x, sy = y + 4.0f;
        float d = sqrtf(sx * sx + sy * sy);
        if (d < 118.0f) {
            float t = (y + 114.0f) / (hz + 114.0f);        /* 0 top .. 1 horizon */
            bool cut = false;
            if (t > 0.45f) {
                float band = (y + 114.0f) * 0.13f;
                float fr = band - floorf(band);
                cut = fr < (t - 0.45f) * 1.1f;
            }
            if (!cut) {
                return 32 + (int)clampf(t * 31.0f, 0, 31);
            }
        }
        /* the sky, and a few stars in it */
        float t = clampf((y + 152.0f) / (hz + 152.0f), 0, 1);
        uint32_t hsh = hash32((uint32_t)((int)(x + 200) * 977 + (int)(y + 200) * 131));
        if (t < 0.6f && (hsh & 1023) < 4) {
            return 96 + (int)(hsh >> 28) % 8;
        }
        return (int)(t * 31.0f);
    }
    /* the sea: a perspective grid running to the vanishing point. Its
     * lines are kept a pixel or two wide and only where they are far enough
     * apart, or the near-horizon would be all aliasing */
    float dy = y - hz;
    int depth = (int)clampf(dy / 140.0f * 15.0f, 0, 15);
    if (dy < 2.5f) {
        return 80;                                          /* the horizon glows */
    }
    float dzdy = 240.0f / (dy * dy);
    float z = 240.0f / dy;
    float dz = fabsf(z - floorf(z + 0.5f)) / dzdy;           /* pixels to a line */
    bool line = (1.0f / dzdy) > 3.5f && dz < 0.9f;
    float gx = x / dy * 1.4f;
    float dx = fabsf(gx - floorf(gx + 0.5f)) * dy / 1.4f;
    if (dx < 0.9f) line = true;
    return line ? 80 + depth : 64 + depth;
}

static void palette(toca_t *g)
{
    const cfg_t *c = &g->cfg;
    for (int l = 0; l < 128; l++) {
        float t = l / 127.0f;
        if (c->vin == VIN_NEGRO) {
            /* the colour barely moves with the level (a step at most): the
             * grooves' modulation shows only in the sheen, so a pixel outside
             * it looks the same at any turn and is not drawn again */
            g->palc[l] = lerp565(fc_hex(0x0E0E11), fc_hex(0x121216), t);
            g->palg[l] = (uint8_t)(30 + t * 215);
        } else if (c->vin == VIN_ROJO) {
            g->palc[l] = lerp565(fc_hex(0x6E0915), fc_hex(0x720A16), t);
            g->palg[l] = (uint8_t)(40 + t * 200);
        }
    }
    if (c->vin == VIN_PICTURE) {
        for (int i = 0; i < 32; i++) {
            float t = i / 31.0f;
            /* sky: deep violet to rose to orange at the horizon */
            g->palc[i] = t < 0.6f ? lerp565(fc_hex(0x1A0B3A), fc_hex(0x8E2A7A), t / 0.6f)
                                  : lerp565(fc_hex(0x8E2A7A), fc_hex(0xFF7A4A), (t - 0.6f) / 0.4f);
            /* sun: yellow to pink */
            g->palc[32 + i] = lerp565(fc_hex(0xFFE45A), fc_hex(0xFF3C82), t);
        }
        for (int i = 0; i < 16; i++) {
            float t = i / 15.0f;
            g->palc[64 + i] = lerp565(fc_hex(0x2A0A4A), fc_hex(0x0A0620), t);
            g->palc[80 + i] = lerp565(fc_hex(0xFF4FD8), fc_hex(0x2FE6FF), t);
        }
        for (int i = 96; i < 104; i++) {
            g->palc[i] = lerp565(fc_hex(0xFFFFFF), fc_hex(0xA8C8FF), (i - 96) / 7.0f);
        }
        g->palc[104] = fc_hex(0x1C1C24);   /* the clear vinyl's edge */
        g->palc[105] = fc_hex(0x5A5A66);
        for (int i = 0; i < 128; i++) {
            g->palg[i] = 120;
        }
        g->palg[104] = 60;
        g->palg[105] = 200;
    }
    g->hl = c->vin == VIN_ROJO ? fc_hex(0xFFB4BC) : c->vin == VIN_PICTURE ? fc_hex(0xFFFFFF)
                                                                         : fc_hex(0xC9CED8);

    /* the label */
    if (c->vin == VIN_NEGRO) {
        g->paper = fc_hex(0xE6D9BC);
        g->ink = fc_hex(0x231D18);
        g->accent = fc_hex(0xB3261E);
    } else if (c->vin == VIN_ROJO) {
        g->paper = fc_hex(0xF1EFEA);
        g->ink = fc_hex(0x1C1C1C);
        g->accent = fc_hex(0x9A1222);
    } else {
        g->paper = fc_hex(0x17133A);
        g->ink = fc_hex(0xF4EEFF);
        g->accent = fc_hex(0xFF5FB0);
    }
    for (int i = 0; i < 32; i++) {
        g->palc[P_PAPER + i] = lerp565(g->paper, g->ink, i / 31.0f);
        g->palc[P_ACCENT + i] = lerp565(g->paper, g->accent, i / 31.0f);
        g->palg[P_PAPER + i] = 0;
        g->palg[P_ACCENT + i] = 0;
        /* the platter's rim: brushed aluminium */
        g->palc[P_METAL + i] = lerp565(fc_hex(0x5C5F66), fc_hex(0xD9DCE1), i / 31.0f);
        g->palg[P_METAL + i] = 70;
    }
    for (int i = 0; i < 16; i++) {
        uint16_t base = c->vin == VIN_PICTURE ? fc_hex(0x1C1C24) : g->palc[20];
        g->palc[P_ETCH + i] = lerp565(base, fc_hex(0x6A6A72), i / 15.0f);
        g->palg[P_ETCH + i] = (uint8_t)(60 + i * 12);
    }
    g->palc[P_GAP] = fc_hex(0x060606);
    g->palg[P_GAP] = 0;
    g->palc[P_DOT] = fc_hex(0x2A2C30);
    g->palg[P_DOT] = 30;
}

/* 'text' along the circle, its top at radius 'top', from angle step 'a0',
 * into the texture as palette entries base + 0..31. Upright, read clockwise
 * from the outside. */
static void ring_text(toca_t *g, const char *text, float scale, float top, int copies, int base)
{
    fc_mask_t m = { 0 };
    if (!fc_mask_text(&m, g->root, text, aos_font_small, scale, 0, 0, 0, false) || !m.a) {
        fc_mask_free(&m);
        return;
    }
    float rmid = top - m.h * 0.5f;
    float px_per_step = 2.0f * PI_F * rmid / NA;
    int span = (int)(m.w / px_per_step) + 1;
    for (int c = 0; c < copies; c++) {
        int a0 = (int)((float)NA * c / copies) + NA * 3 / 4 - span / 2;
        for (int k = 0; k < NR; k++) {
            float r = row_r(k);
            int my = (int)(top - r);
            if (my < 0 || my >= m.h) continue;
            uint8_t *row = g->tex + k * NA;
            for (int i = 0; i < span; i++) {
                int mx = (int)(i * px_per_step);
                if (mx >= m.w) break;
                uint8_t a = m.a[my * m.w + mx];
                if (a > 24) {
                    int idx = (a0 + i) & (NA - 1);
                    int cur = row[idx];
                    int lv = a >> 3;
                    if (base == P_ETCH) lv = a >> 4;
                    if (cur >= base && cur < base + 32 && cur - base >= lv) continue;
                    row[idx] = (uint8_t)(base + lv);
                }
            }
        }
    }
    fc_mask_free(&m);
}

static void build_texture(toca_t *g)
{
    const bool pic = g->cfg.vin == VIN_PICTURE;
    /* the cosines and sines of the texture's angles, for the picture */
    static const int TB_N = 5;
    static const float TB[] = { 99.5f, 112.0f, 121.5f, 133.0f };
    static const int NB[] = { 3, 4, 5, 4, 2 };      /* beats a turn, per track */

    uint8_t nz[5][64];
    for (int t = 0; t < TB_N; t++) {
        for (int i = 0; i < 64; i++) {
            nz[t][i] = (uint8_t)(hash32((uint32_t)(t * 131 + i * 7919 + 17)) & 255);
        }
    }

    for (int k = 0; k < NR; k++) {
        float r = row_r(k);
        uint8_t *row = g->tex + k * NA;
        if (r < R_L) {
            /* the label: paper, with two printed rings */
            int v = P_PAPER;
            if (fabsf(r - R_RING) < 0.6f || fabsf(r - (R_S + 2.0f)) < 0.5f) v = P_ACCENT + 26;
            memset(row, v, NA);
            continue;
        }
        if (r >= R_REC && r < R_RIM) {
            memset(row, P_GAP, NA);
            continue;
        }
        if (r >= R_RIM) {
            /* the rim: brighter at its middle, with two rows of strobe dots,
             * 128 a turn, the second row offset by half a dot */
            float t = (r - R_RIM) / (R_P - R_RIM);
            int lv = (int)(10 + 21 * sinf(t * PI_F));
            bool row1 = r > 154.5f && r < 156.5f, row2 = r > 157.2f && r < 159.2f;
            for (int a = 0; a < NA; a++) {
                bool dot = (row1 && ((a >> 1) & 1)) || (row2 && !((a >> 1) & 1));
                row[a] = dot ? P_DOT : (uint8_t)(P_METAL + lv);
            }
            continue;
        }
        if (pic) {
            if (r >= R_REC - 2.0f) {
                memset(row, r >= R_REC - 1.0f ? 104 : 105, NA);
                continue;
            }
            for (int a = 0; a < NA; a++) {
                int ph = a * 2;                         /* 1024 a turn */
                float cs = isin(g, ph + 256) / 32767.0f, sn = isin(g, ph) / 32767.0f;
                row[a] = (uint8_t)picture(r * cs, r * sn);
            }
            continue;
        }
        if (r < R_DW) {
            /* the dead wax: smooth, a lock groove and the run-out's lines */
            int v = 18;
            if (fabsf(r - 78.8f) < 0.6f) v = 80;
            if (fabsf(r - 82.0f) < 0.3f || fabsf(r - 85.5f) < 0.3f) v = 40;
            memset(row, v, NA);
            continue;
        }
        if (r >= R_GO) {
            /* the lead-in, then the rounded edge */
            int v = 30;
            if (r >= R_REC - 2.0f) v = r < R_REC - 1.0f ? 115 : 55;
            else if ((k % 3) == 0) v = 52;
            memset(row, v, NA);
            continue;
        }
        /* the grooves, in five tracks with a smooth gap between them */
        int track = 0;
        bool gap = false;
        for (int i = 0; i < 4; i++) {
            if (r > TB[i]) track = i + 1;
            if (fabsf(r - TB[i]) < 0.75f) gap = true;
        }
        if (gap) {
            memset(row, 6, NA);
            continue;
        }
        /* loudness: the beat (spokes that twist slowly from groove to
         * groove) and some noise, the same in neighbouring grooves */
        int nb = NB[track];
        int drift = k * (3 + track);
        int fine = (k & 1) ? 7 : 0;
        int amp = 18 + (int)(nz[track][k & 63] >> 4);
        for (int a = 0; a < NA; a++) {
            int ph = (a * nb * 2 + drift) & 1023;
            int s = isin(g, ph);                        /* -32767..32767 */
            int beat = s > 0 ? (int)(((int64_t)s * s) >> 24) : 0;   /* 0..64 */
            int ni = (a * 64) / NA;
            int nfr = (a * 64) % NA;
            int n0 = nz[track][ni], n1 = nz[track][(ni + 1) & 63];
            int noise = n0 + (n1 - n0) * nfr / (NA / 1);
            int v = 44 + (beat * amp >> 6) + (noise >> 4) + fine;
            row[a] = (uint8_t)(v > 127 ? 127 : v);
        }
    }

    /* the printing: the label's ring, and the run-out's etching */
    ring_text(g, "AMOLEDOS RECORDS  \xC2\xB7  33 1/3 RPM  \xC2\xB7  STEREO  \xC2\xB7", 0.62f,
              R_RING - 1.6f, 1, P_ACCENT);
    if (!pic) {
        ring_text(g, "AOS-0025-A1   \xC2\xB7   CG", 0.48f, R_DW - 1.0f, 1, P_ETCH);
    }
}

/* -------------------------------------------------------------------------- */
/* The platter's pixels: radius, angle, sheen, coverage                       */
/* -------------------------------------------------------------------------- */

static float sheen_rf(float r)
{
    /* the sheen's strength across the radius: none on the label, strongest
     * over the grooves' middle */
    if (r < R_L) return 0;
    return 0.55f + 0.45f * sinf(clampf((r - R_L) / (R_REC - R_L), 0, 1) * PI_F);
}

static void build_pix(toca_t *g)
{
    /* The sheen is a bow tie towards the light (top left) and away from it.
     * Its narrow, bright core is per pixel and lights each texel by its own
     * gloss, so the grooves shimmer in it as they turn; its broad glow (and
     * a little light from the top left) uses the row's mean gloss, the same
     * at any turn. */
    uint8_t sh_a[256];
    for (int i = 0; i < 256; i++) {
        float a = i * 2.0f * PI_F / 256.0f;
        float c = fabsf(cosf(a - 1.25f * PI_F));
        sh_a[i] = (uint8_t)clampf(0.95f * powf(c, 30.0f) * 255.0f, 0, 255);
    }
    for (int i = 0; i < NA; i++) {
        float a = i * 2.0f * PI_F / NA;
        float c = cosf(a - 1.25f * PI_F);
        float broad = 0.30f * powf(fabsf(c), 3.0f) + 0.06f + 0.05f * c;
        g->broad_a[i] = (uint8_t)clampf(broad * 255.0f, 0, 255);
    }
    for (int k = 0; k < NR; k++) {
        g->rfr[k] = (uint8_t)(sheen_rf(row_r(k)) * 255.0f);
    }
    memset(g->pix, 0, BW * BH * sizeof(uint32_t));
    for (int j = 0; j <= R_P; j++) {
        for (int i = j; i <= R_P; i++) {
            float dx = i + 0.5f, dy = j + 0.5f;
            float r = sqrtf(dx * dx + dy * dy);
            if (r >= R_P + 0.5f) continue;
            float a0 = atan2f(dy, dx);                  /* 0..pi/4 */
            float cov = clampf(R_P + 0.5f - r, 0, 1);
            uint32_t pr;
            if (r < R_S) {
                pr = 1;
            } else {
                int k = (int)((r - R_S) * 2.0f);
                if (k >= NR) k = NR - 1;
                pr = (uint32_t)(k + 2);
            }
            float rf = sheen_rf(r);
            /* the eight pixels this one stands for */
            for (int o = 0; o < 8; o++) {
                float a;
                int x, y;
                int ii = (o & 4) ? j : i, jj = (o & 4) ? i : j;
                float base = (o & 4) ? (PI_F * 0.5f - a0) : a0;
                if (o & 4 && i == j) continue;          /* the diagonal, once */
                switch (o & 3) {
                case 0: x = CX + ii;     y = CY + jj;     a = base; break;
                case 1: x = CX - 1 - ii; y = CY + jj;     a = PI_F - base; break;
                case 2: x = CX - 1 - ii; y = CY - 1 - jj; a = PI_F + base; break;
                default: x = CX + ii;    y = CY - 1 - jj; a = 2.0f * PI_F - base; break;
                }
                int pa = (int)(a * NA / (2.0f * PI_F) + 0.5f) & (NA - 1);
                int si = (int)(a * 256.0f / (2.0f * PI_F)) & 255;
                uint32_t sh = (uint32_t)clampf(sh_a[si] * rf, 0, 255);
                uint32_t cv = (uint32_t)(cov * 127.0f + 0.5f);
                int bx = x - BX0, by = y - BY0;
                if (bx < 0 || by < 0 || bx >= BW || by >= BH) continue;
                g->pix[by * BW + bx] = (uint32_t)pa | (pr << 9) | (sh << 17) | (cv << 25);
            }
        }
    }
    for (int y = 0; y < BH; y++) {
        int x0 = BW, x1 = 0;
        const uint32_t *p = g->pix + y * BW;
        for (int x = 0; x < BW; x++) {
            if (p[x] >> 9 & 255) {
                if (x < x0) x0 = x;
                x1 = x + 1;
            }
        }
        g->sx0[y] = (int16_t)(x0 < x1 ? BX0 + x0 : 0);
        g->sx1[y] = (int16_t)(x0 < x1 ? BX0 + x1 : 0);
    }
}

/* Which pixels of the platter change as the record turns, after the
 * texture or the palette changed: a row that is the same all round never
 * does; one whose colours differ always does (the printing, the picture
 * disc); one that differs only in gloss does where the narrow sheen makes
 * that difference visible. The rim's strobe dots stand still, as they do
 * under a turntable's strobe lamp at the right speed (and at 8 frames a
 * second they would only alias). */
static void build_dyn(toca_t *g)
{
    uint8_t vary[NR], cvar[NR], gspread[NR];
    for (int k = 0; k < NR; k++) {
        const uint8_t *row = g->tex + k * NA;
        int r0 = 255, r1 = 0, g0 = 255, g1 = 0, b0 = 255, b1 = 0, l0 = 255, l1 = 0;
        uint32_t gsum = 0;
        bool v = false;
        for (int a = 0; a < NA; a++) {
            uint16_t c = g->palc[row[a]];
            int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31, gl = g->palg[row[a]];
            r0 = LV_MIN(r0, cr); r1 = LV_MAX(r1, cr);
            g0 = LV_MIN(g0, cg); g1 = LV_MAX(g1, cg);
            b0 = LV_MIN(b0, cb); b1 = LV_MAX(b1, cb);
            l0 = LV_MIN(l0, gl); l1 = LV_MAX(l1, gl);
            gsum += (uint32_t)gl;
            v |= row[a] != row[0];
        }
        vary[k] = v && k < K_RIM;
        cvar[k] = r1 - r0 > 1 || g1 - g0 > 2 || b1 - b0 > 1;
        gspread[k] = (uint8_t)(l1 - l0);
        g->growg[k] = (uint8_t)(gsum / NA);
    }
    int n = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < DSTRIPS; i++) {
            g->dx0[i] = W;
            g->dx1[i] = 0;
        }
        n = 0;
        for (int by = 0; by < BH; by++) {
            const uint32_t *p = g->pix + by * BW;
            for (int bx = 0; bx < BW; bx++) {
                uint32_t v = p[bx], pr = (v >> 9) & 255;
                if (pr < 2) continue;
                int k = (int)pr - 2;
                if (!vary[k]) continue;
                if (!cvar[k] && ((((v >> 17) & 255) * gspread[k]) >> 8) < 3) continue;
                if (pass) {
                    g->dyn[n] = (uint32_t)(by << 9 | bx);
                    int st = (BY0 + by) / STRIP, x = BX0 + bx;
                    if (x < g->dx0[st]) g->dx0[st] = (int16_t)x;
                    if (x + 1 > g->dx1[st]) g->dx1[st] = (int16_t)(x + 1);
                }
                n++;
            }
        }
        if (!pass) {
            free(g->dyn);
            g->dyn = malloc((size_t)(n ? n : 1) * sizeof(uint32_t));
            if (!g->dyn) {
                g->ndyn = 0;
                return;
            }
        }
    }
    g->ndyn = n;
}

/* -------------------------------------------------------------------------- */
/* The plinth                                                                 */
/* -------------------------------------------------------------------------- */

/* bg_disc() leaves the platter's inside alone when drawing into this one */
static uint16_t *g_bg_hole;

/* A filled circle into 'b' (W wide), its edge soft over 'soft' pixels.
 * Each row walks only its own span, and the solid middle needs no root. */
static void bg_disc(uint16_t *b, float cx, float cy, float r, uint16_t col, float soft, uint32_t alpha)
{
    float sf = soft > 1 ? soft : 1;
    float ro = r + sf * 0.5f + 0.5f, ri = r - sf * 0.5f - 0.5f;
    int y0 = (int)floorf(cy - ro), y1 = (int)ceilf(cy + ro);
    for (int y = LV_MAX(0, y0); y < LV_MIN(H, y1); y++) {
        float dy = y + 0.5f - cy;
        float ho = ro * ro - dy * dy;
        if (ho <= 0) continue;
        float hw = sqrtf(ho);
        float hi = ri > 0 && ri * ri > dy * dy ? sqrtf(ri * ri - dy * dy) : -1;
        int x0 = LV_MAX(0, (int)floorf(cx - hw)), x1 = LV_MIN(W, (int)ceilf(cx + hw));
        int i0 = hi > 0 ? (int)ceilf(cx - hi) : x1, i1 = hi > 0 ? (int)floorf(cx + hi) : x1;
        /* under the platter nothing shows: the platter's shadow skips it */
        int p0 = W, p1 = W;
        float pdy = y + 0.5f - CY, pr = R_P - 2.0f;
        if (b == g_bg_hole && pdy * pdy < pr * pr) {
            float ph = sqrtf(pr * pr - pdy * pdy);
            p0 = (int)ceilf(CX - ph);
            p1 = (int)floorf(CX + ph);
        }
        uint16_t *row = b + y * W;
        for (int x = x0; x < x1; x++) {
            if (x == p0 && p1 > p0) {
                x = p1 - 1;
                continue;
            }
            if (x >= i0 && x < i1) {
                row[x] = fc_mix(row[x], col, alpha);
                continue;
            }
            float dx = x + 0.5f - cx;
            float d = sqrtf(dx * dx + dy * dy);
            float a = clampf((r + sf * 0.5f - d) / sf, 0, 1);
            if (a > 0) row[x] = fc_mix(row[x], col, (uint32_t)(a * alpha));
        }
    }
}

/* A metal disc lit from the top left: a conical brushed look. */
static void bg_metal_disc(uint16_t *b, float cx, float cy, float r, uint16_t lo, uint16_t hi)
{
    int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 2);
    int y0 = (int)(cy - r - 1), y1 = (int)(cy + r + 2);
    for (int y = LV_MAX(0, y0); y < LV_MIN(H, y1); y++) {
        for (int x = LV_MAX(0, x0); x < LV_MIN(W, x1); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float a = clampf(r + 0.5f - d, 0, 1);
            if (a <= 0) continue;
            float ang = atan2f(dy, dx);
            float t = 0.5f + 0.5f * cosf(2.0f * (ang - 1.25f * PI_F));
            t = 0.25f + 0.75f * t * t;
            uint16_t c = lerp565(lo, hi, t);
            uint16_t *p = b + y * W + x;
            *p = fc_mix(*p, c, (uint32_t)(a * 255));
        }
    }
}

static void bg_ring(uint16_t *b, float cx, float cy, float r, float w, uint16_t col, uint32_t alpha)
{
    float ro = r + w * 0.5f + 1.0f, ri = r - w * 0.5f - 1.0f;
    int y0 = (int)floorf(cy - ro), y1 = (int)ceilf(cy + ro);
    for (int y = LV_MAX(0, y0); y < LV_MIN(H, y1); y++) {
        float dy = y + 0.5f - cy;
        float ho = ro * ro - dy * dy;
        if (ho <= 0) continue;
        float hw = sqrtf(ho);
        float hi = ri > 0 && ri * ri > dy * dy ? sqrtf(ri * ri - dy * dy) : -1;
        int x0 = LV_MAX(0, (int)floorf(cx - hw)), x1 = LV_MIN(W, (int)ceilf(cx + hw));
        /* the hole in the middle: skipped */
        int i0 = hi > 0 ? (int)ceilf(cx - hi) : x1, i1 = hi > 0 ? (int)floorf(cx + hi) : x1;
        uint16_t *row = b + y * W;
        for (int x = x0; x < x1; x++) {
            if (x == i0 && i1 > i0) {
                x = i1 - 1;
                continue;
            }
            float dx = x + 0.5f - cx;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
            float a = clampf(w * 0.5f + 0.5f - d, 0, 1);
            if (a > 0) row[x] = fc_mix(row[x], col, (uint32_t)(a * alpha));
        }
    }
}

static void bg_rect(uint16_t *b, int x0, int y0, int x1, int y1, float rad, uint16_t col, uint32_t alpha)
{
    for (int y = LV_MAX(0, y0); y < LV_MIN(H, y1); y++) {
        for (int x = LV_MAX(0, x0); x < LV_MIN(W, x1); x++) {
            /* rounded corners */
            float qx = 0, qy = 0;
            if (x < x0 + rad) qx = x0 + rad - (x + 0.5f);
            else if (x >= x1 - rad) qx = (x + 0.5f) - (x1 - rad);
            if (y < y0 + rad) qy = y0 + rad - (y + 0.5f);
            else if (y >= y1 - rad) qy = (y + 0.5f) - (y1 - rad);
            float a = 1;
            if (qx > 0 && qy > 0) {
                a = clampf(rad + 0.5f - sqrtf(qx * qx + qy * qy), 0, 1);
            }
            if (a > 0) {
                uint16_t *p = b + y * W + x;
                *p = fc_mix(*p, col, (uint32_t)(a * alpha));
            }
        }
    }
}

/* the surface: wood, brushed aluminium or matte black. Integer only, and
 * not where the platter will cover it: this runs at every mount. */
static void bg_material(toca_t *g)
{
    uint16_t *b = g->bg;
    const int plato = g->cfg.plato;
    uint16_t ramp[64];
    for (int i = 0; i < 64; i++) {
        float t = i / 63.0f;
        ramp[i] = plato == PLATO_MADERA ? lerp565(fc_hex(0x3A2112), fc_hex(0x7A4C2C), t)
                : plato == PLATO_ALU    ? lerp565(fc_hex(0x7E8188), fc_hex(0xC4C7CC), t)
                                        : lerp565(fc_hex(0x111113), fc_hex(0x1D1D20), t);
    }
    uint32_t rnd = 0x9E3779B9u;
    const float rin = R_P - 2.0f;
    for (int y = 0; y < H; y++) {
        int rowh = (int)(hash32((uint32_t)y * 2654435761u) & 255) - 128;
        /* the platter's inside on this row: nothing shows there */
        int s0 = W, s1 = W;
        float dy = y + 0.5f - CY;
        if (dy * dy < rin * rin) {
            float hw = sqrtf(rin * rin - dy * dy);
            s0 = (int)ceilf(CX - hw);
            s1 = (int)floorf(CX + hw);
        }
        uint16_t *row = b + y * W;
        for (int x = 0; x < W; x++) {
            if (x == s0) {
                x = s1 - 1;
                continue;
            }
            rnd ^= rnd << 13;
            rnd ^= rnd >> 17;
            rnd ^= rnd << 5;
            int n = (int)(rnd & 63) - 32;                       /* -32..31 */
            int t;                                              /* 0..63 */
            if (plato == PLATO_MADERA) {
                /* walnut: bands across, warped, with fine fibres */
                int warp = (isin(g, x * 3 + (y * 7 >> 2)) * 9 + isin(g, x * 11 + y * 5 + 300) * 3) >> 15;
                int v = (y + warp) * 4;
                int ring = isin(g, v * 5) + isin(g, v * 13 + 77) / 3;   /* -43k..43k */
                t = 32 + ring / 1360 + n / 14 + rowh / 38;
            } else if (plato == PLATO_ALU) {
                /* brushed: streaks along the rows */
                t = 35 + rowh / 14 + n / 11;
            } else {
                t = 32 + n / 4;
            }
            t = t < 0 ? 0 : t > 63 ? 63 : t;
            /* a little light from the top left, a little shade bottom right */
            uint32_t shd = (uint32_t)((x * 26) / W + (y * 26) / H);   /* 0..52 */
            row[x] = fc_mix(ramp[t], 0, shd);
        }
    }
}

static uint16_t plinth_text_col(const toca_t *g, bool lit)
{
    if (g->cfg.plato == PLATO_ALU) return lit ? fc_hex(0x2B2D31) : fc_hex(0x50535A);
    if (g->cfg.plato == PLATO_MADERA) return lit ? fc_hex(0xE8D2A8) : fc_hex(0x26160C);
    return lit ? fc_hex(0xB8B8BE) : fc_hex(0x050505);
}

/* the 33 button's lamp: lit while the music plays */
static void bg_lamp(toca_t *g, bool on)
{
    uint16_t *b = g->bg;
    for (int y = 0; y < LAMP_H; y++) {
        memcpy(b + (LAMP_Y + y) * W + LAMP_X, g->lamp_patch + y * LAMP_W, LAMP_W * sizeof(uint16_t));
    }
    bg_disc(b, 112.0f, 427.0f, 3.2f, fc_hex(0x150505), 1.5f, 255);
    if (on) {
        bg_disc(b, 112.0f, 427.0f, 6.0f, fc_hex(0xFF3A20), 6.0f, 90);
        bg_disc(b, 112.0f, 427.0f, 2.6f, fc_hex(0xFF6A40), 1.5f, 255);
    }
}

static void build_bg(toca_t *g)
{
    uint16_t *b = g->bg;
    bg_material(g);

    /* the platter's shadow on the plinth, and the well it sits in */
    g_bg_hole = b;
    bg_disc(b, CX + 5.0f, CY + 7.0f, R_P + 2.0f, 0, 14.0f, 170);
    g_bg_hole = NULL;
    bg_ring(b, CX, CY, R_P + 2.5f, 2.0f, 0, 120);

    /* the tonearm's base: shadow, plate, the ring and the bearing housing */
    bg_disc(b, PX + 5.0f, PY + 7.0f, 30.0f, 0, 10.0f, 150);
    bg_metal_disc(b, PX, PY, 29.0f, fc_hex(0x6E7279), fc_hex(0xD6D9DE));
    bg_ring(b, PX, PY, 29.0f, 1.2f, fc_hex(0x2A2C30), 200);
    bg_ring(b, PX, PY, 21.0f, 1.0f, fc_hex(0x3A3C40), 160);
    bg_disc(b, PX + 2.0f, PY + 3.0f, 15.0f, 0, 5.0f, 120);
    bg_metal_disc(b, PX, PY, 14.0f, fc_hex(0x1E1F22), fc_hex(0x6A6D73));

    /* the arm's rest: a post with a cradle */
    float rx = PX + 150.0f * cosf(TH_REST * PI_F / 180.0f), ry = PY + 150.0f * sinf(TH_REST * PI_F / 180.0f);
    bg_disc(b, rx + 4.0f, ry + 6.0f, 8.0f, 0, 6.0f, 140);
    bg_metal_disc(b, rx, ry, 7.5f, fc_hex(0x2A2B2E), fc_hex(0x8A8D93));
    bg_disc(b, rx, ry, 3.0f, fc_hex(0x101012), 1.5f, 255);

    /* the pitch fader on the right: a slot and its knob */
    bg_rect(b, 346, 326, 356, 432, 4.0f, fc_hex(0x000000), 150);
    bg_rect(b, 349, 329, 353, 429, 2.0f, fc_hex(0x050505), 230);
    for (int i = 0; i <= 8; i++) {
        int yy = 333 + i * 12;
        bg_rect(b, 334, yy, i == 4 ? 344 : 341, yy + 1, 0, plinth_text_col(g, true), 150);
    }
    bg_rect(b, 341, 376, 363, 392, 3.0f, 0, 110);
    bg_rect(b, 339, 373, 361, 389, 3.0f, fc_hex(0x2C2D31), 255);
    bg_rect(b, 339, 380, 361, 382, 0, fc_hex(0xD8DAE0), 255);

    /* START / STOP and the two speeds, bottom left */
    bg_rect(b, 22, 412, 90, 440, 5.0f, 0, 120);
    bg_rect(b, 20, 409, 88, 437, 5.0f, fc_hex(0x26272B), 255);
    bg_rect(b, 21, 410, 87, 413, 4.0f, fc_hex(0x50525A), 160);
    put_text(g, b, W, W, H, "START \xC2\xB7 STOP", aos_font_small, 0.56f, 54, 424, fc_hex(0xD0D2D8));
    for (int i = 0; i < 2; i++) {
        float bx = 112.0f + i * 34.0f;
        bg_disc(b, bx + 2.0f, 427.0f + 3.0f, 12.0f, 0, 5.0f, 120);
        bg_metal_disc(b, bx, 427.0f, 11.0f, fc_hex(0x2A2B2E), fc_hex(0x74777D));
    }
    put_text(g, b, W, W, H, "33", aos_font_small, 0.55f, 112, 413, plinth_text_col(g, true));
    put_text(g, b, W, W, H, "45", aos_font_small, 0.55f, 146, 413, plinth_text_col(g, true));
    for (int y = 0; y < LAMP_H; y++) {
        memcpy(g->lamp_patch + y * LAMP_W, b + (LAMP_Y + y) * W + LAMP_X, LAMP_W * sizeof(uint16_t));
    }
    bg_lamp(g, g->ps.state == AOS_PLAYER_PLAYING);

    /* the maker's name, top left, engraved */
    put_text(g, b, W, W, H, "AMOLEDOS", aos_font_title, 0.62f, 74, 29, plinth_text_col(g, false));
    put_text(g, b, W, W, H, "AMOLEDOS", aos_font_title, 0.62f, 73, 28, plinth_text_col(g, true));
    put_text(g, b, W, W, H, "DIRECT DRIVE  \xC2\xB7  QUARTZ", aos_font_small, 0.5f, 74, 50,
             plinth_text_col(g, true));
}

/* -------------------------------------------------------------------------- */
/* The label's still middle                                                   */
/* -------------------------------------------------------------------------- */

/* Only the first three letters of these are shown, in capitals (abbrev()):
 * a translation can be the abbreviation itself ("Di" for Tuesday in
 * German, where three letters are not the custom). */
static const char *const DAYS[7] = {
    N_("Domingo"), N_("Lunes"), N_("Martes"), N_("Miércoles"), N_("Jueves"),
    N_("Viernes"), N_("Sábado"),
};
static const char *const MONTHS[12] = {
    N_("Enero"), N_("Febrero"), N_("Marzo"), N_("Abril"), N_("Mayo"), N_("Junio"),
    N_("Julio"), N_("Agosto"), N_("Septiembre"), N_("Octubre"), N_("Noviembre"), N_("Diciembre"),
};

/* The first three letters of a name, in capitals: "Miércoles" is MIÉ,
 * "März" MÄR. UTF-8, Latin-1's letters only (what the fonts have). */
static void abbrev(const char *s, char *out, size_t n)
{
    size_t o = 0;
    int letters = 0;
    while (*s && letters < 3 && o + 3 < n) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x80) {
            out[o++] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
            s++;
        } else if (c == 0xC3 && s[1]) {
            unsigned char d = (unsigned char)s[1];
            if (d >= 0xA0 && d <= 0xBE && d != 0xB7) d = (unsigned char)(d - 0x20);
            out[o++] = (char)c;
            out[o++] = (char)d;
            s += 2;
        } else {
            out[o++] = (char)c;             /* any other byte as it is */
            s++;
            while ((((unsigned char)*s) & 0xC0) == 0x80 && o + 1 < n) out[o++] = *s++;
        }
        letters++;
    }
    out[o] = '\0';
}

static bool music_on(const toca_t *g)
{
    return g->ps.state != AOS_PLAYER_STOPPED;
}

static void label_lines(const toca_t *g, const struct tm *t, char *hhmm, char *l1, char *l2, size_t n)
{
    snprintf(hhmm, 8, "%02d:%02d", t->tm_hour, t->tm_min);
    l1[0] = l2[0] = '\0';
    if (music_on(g) && g->ps.title[0]) {
        const char *rest = fit(g->ps.title, aos_font_small, 0.78f, 92, l1, n);
        if (g->ps.state == AOS_PLAYER_PAUSED) {
            snprintf(l2, n, "%s", _("En pausa"));
        } else if (*rest) {
            const char *more = fit(rest, aos_font_small, 0.70f, 62, l2, n - 4);
            if (*more) {
                strcat(l2, "...");
                /* keep it inside its width with the dots */
                while (strlen(l2) > 4 && text_w(l2, aos_font_small, 0.70f) > 66) {
                    size_t k = strlen(l2) - 4;
                    while (k > 0 && ((unsigned char)l2[k] & 0xC0) == 0x80) k--;
                    memmove(l2 + k, l2 + strlen(l2) - 3, 4);
                }
            }
        }
    } else {
        char day[16], mon[16];
        abbrev(_(DAYS[t->tm_wday % 7]), day, sizeof(day));
        abbrev(_(MONTHS[t->tm_mon % 12]), mon, sizeof(mon));
        snprintf(l1, n, "%s %d %s", day, t->tm_mday, mon);
    }
}

/* the label's picture, lab: paper, the time, the date or the song, the
 * spindle */
static void build_label(toca_t *g, const struct tm *t)
{
    char hhmm[8], l1[64], l2[64];
    label_lines(g, t, hhmm, l1, l2, sizeof(l1));
    for (int i = 0; i < LS * LS; i++) {
        g->lab[i] = g->paper;
    }
    const float c = LS * 0.5f;
    /* a printed ring round the spindle */
    for (int y = 0; y < LS; y++) {
        for (int x = 0; x < LS; x++) {
            float dx = x + 0.5f - c, dy = y + 0.5f - c;
            float d = sqrtf(dx * dx + dy * dy);
            float a = clampf(0.9f - fabsf(d - 9.0f), 0, 1);
            if (a > 0) {
                uint16_t *p = g->lab + y * LS + x;
                *p = fc_mix(*p, g->accent, (uint32_t)(a * 200));
            }
        }
    }
    bool music = music_on(g) && g->ps.title[0];
    put_text(g, g->lab, LS, LS, LS, hhmm, aos_font_huge, music ? 0.60f : 0.66f, (int)c,
             (int)c - (music ? 22 : 22), g->ink);
    if (music) {
        put_text(g, g->lab, LS, LS, LS, l1, aos_font_small, 0.78f, (int)c, (int)c + 21, g->ink);
        if (l2[0]) {
            put_text(g, g->lab, LS, LS, LS, l2, aos_font_small, 0.70f, (int)c, (int)c + 36,
                     g->ps.state == AOS_PLAYER_PAUSED ? g->accent : g->ink);
        }
    } else {
        put_text(g, g->lab, LS, LS, LS, l1, aos_font_small, 0.80f, (int)c, (int)c + 24, g->accent);
    }
    /* the spindle: a little steel dome with its shadow */
    for (int y = 0; y < LS; y++) {
        for (int x = 0; x < LS; x++) {
            float dx = x + 0.5f - c, dy = y + 0.5f - c;
            float ds = sqrtf((dx - 1.5f) * (dx - 1.5f) + (dy - 2.0f) * (dy - 2.0f));
            float as = clampf((6.5f - ds) / 3.0f, 0, 1);
            uint16_t *p = g->lab + y * LS + x;
            if (as > 0) *p = fc_mix(*p, 0, (uint32_t)(as * 110));
            float d = sqrtf(dx * dx + dy * dy);
            float a = clampf(4.6f - d, 0, 1);
            if (a > 0) {
                float l = clampf(1.0f - ((dx + 1.6f) * (dx + 1.6f) + (dy + 1.6f) * (dy + 1.6f)) / 18.0f, 0, 1);
                uint16_t col = lerp565(fc_hex(0x50535A), fc_hex(0xF2F4F8), l);
                *p = fc_mix(*p, col, (uint32_t)(a * 255));
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The tonearm                                                                */
/* -------------------------------------------------------------------------- */

/* The arm's angle (degrees, from the pivot) that puts the stylus at radius r
 * of the record. */
static float theta_for(float r)
{
    float dx = CX - PX, dy = CY - PY;
    float d = sqrtf(dx * dx + dy * dy);
    float th_pc = atan2f(dy, dx);
    float cphi = clampf((ARM_L * ARM_L + d * d - r * r) / (2.0f * ARM_L * d), -1, 1);
    return (th_pc - acosf(cphi)) * 180.0f / PI_F;
}

typedef struct {
    float x0, y0, x1, y1, r;
} seg_t;

/* A capsule into the layer: shadow (soft, alpha into ovs), or the part
 * itself, shaded as a cylinder lit from the top left. */
static void ov_capsule(toca_t *g, seg_t s, uint16_t col, bool shadow, float gloss, rect_t *box)
{
    float soft = shadow ? 4.0f : 0.0f;
    if (shadow) {
        s.x0 += SHX; s.x1 += SHX; s.y0 += SHY; s.y1 += SHY;
    }
    float ext = s.r + soft + 1.5f;
    int x0 = (int)floorf(LV_MIN(s.x0, s.x1) - ext), x1 = (int)ceilf(LV_MAX(s.x0, s.x1) + ext);
    int y0 = (int)floorf(LV_MIN(s.y0, s.y1) - ext), y1 = (int)ceilf(LV_MAX(s.y0, s.y1) + ext);
    x0 = LV_MAX(x0, OX0); y0 = LV_MAX(y0, OY0);
    x1 = LV_MIN(x1, OX0 + OW); y1 = LV_MIN(y1, OY0 + OH);
    if (x0 >= x1 || y0 >= y1) return;
    float vx = s.x1 - s.x0, vy = s.y1 - s.y0;
    float l2 = vx * vx + vy * vy;
    float len = sqrtf(l2);
    float nx = len > 0 ? -vy / len : 0, ny = len > 0 ? vx / len : 1;
    /* the light, in the screen's plane and out of it */
    const float lx = -0.45f, ly = -0.55f, lz = 0.70f;
    float ln = nx * lx + ny * ly;
    for (int y = y0; y < y1; y++) {
        int oy = y - OY0;
        bool any = false;
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f - s.x0, py = y + 0.5f - s.y0;
            float t = l2 > 0 ? (px * vx + py * vy) / l2 : 0;
            t = clampf(t, 0, 1);
            float ex = px - t * vx, ey = py - t * vy;
            float d = sqrtf(ex * ex + ey * ey);
            int i = oy * OW + (x - OX0);
            if (shadow) {
                float a = clampf((s.r + soft - d) / (2.0f * soft), 0, 1);
                a = a * a * (3 - 2 * a);
                uint32_t v = (uint32_t)(a * 150);
                if (v > g->ovs[i]) {
                    g->ovs[i] = (uint8_t)v;
                    any = true;
                }
                continue;
            }
            float a = clampf(s.r + 0.5f - d, 0, 1);
            if (a <= 0) continue;
            /* the offset across the cylinder, -1..1 */
            float n = clampf((ex * nx + ey * ny) / s.r, -1, 1);
            float nz = sqrtf(1.0f - n * n);
            float dif = clampf(n * ln + nz * lz, 0, 1);
            float spec = powf(dif, 24.0f) * gloss;
            uint16_t c = shade(col, 0.35f + 0.85f * dif);
            c = fc_mix(c, 0xFFFF, (uint32_t)clampf(spec * 255.0f, 0, 255));
            uint32_t aa = (uint32_t)(a * 255);
            g->ovc[i] = g->ova[i] ? fc_mix(g->ovc[i], c, aa) : c;
            uint32_t na = aa + g->ova[i] * (255 - aa) / 255;
            g->ova[i] = (uint8_t)(na > 255 ? 255 : na);
            any = true;
        }
        if (any) {
            if (x0 < g->ox0[oy]) g->ox0[oy] = (int16_t)x0;
            if (x1 > g->ox1[oy]) g->ox1[oy] = (int16_t)x1;
        }
    }
    rect_t r = { (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1 };
    *box = rect_union(*box, r);
}

/* The arm at angle th: returns the box of what it covers now. */
static rect_t arm_render(toca_t *g, float th)
{
    /* clear what was there */
    const rect_t o = g->ov_box;
    for (int y = o.y0; y < o.y1; y++) {
        int oy = y - OY0;
        if (g->ox1[oy] > g->ox0[oy]) {
            int a = g->ox0[oy] - OX0, n = g->ox1[oy] - g->ox0[oy];
            memset(g->ova + oy * OW + a, 0, (size_t)n);
            memset(g->ovs + oy * OW + a, 0, (size_t)n);
        }
        g->ox0[oy] = W;
        g->ox1[oy] = 0;
    }
    rect_t box = { 0, 0, 0, 0 };
    float t = th * PI_F / 180.0f;
    float ux = cosf(t), uy = sinf(t);
    float sx = PX + ARM_L * ux, sy = PY + ARM_L * uy;     /* the stylus */
    /* the headshell lies along the groove (tangent at the stylus), pointing
     * away from the pivot's side */
    float rx = sx - CX, ry = sy - CY;
    float rl = sqrtf(rx * rx + ry * ry);
    float tx = -ry / rl, ty = rx / rl;
    if (tx * ux + ty * uy < 0) { tx = -tx; ty = -ty; }
    /* bend it a little towards the arm, like a real offset headshell */
    tx = tx * 0.75f + ux * 0.25f;
    ty = ty * 0.75f + uy * 0.25f;
    float tl = sqrtf(tx * tx + ty * ty);
    tx /= tl; ty /= tl;
    float hx = sx - 34.0f * tx, hy = sy - 34.0f * ty;     /* where the tube meets it */
    float side = (tx * (CY - sy) - ty * (CX - sx)) > 0 ? -1.0f : 1.0f;   /* away from the centre */
    float fx = -ty * side, fy = tx * side;

    seg_t weight = { PX - 16 * ux, PY - 16 * uy, PX - 46 * ux, PY - 46 * uy, 11.0f };
    seg_t tube = { PX, PY, hx, hy, 3.6f };
    seg_t shell = { hx, hy, sx + 10 * tx, sy + 10 * ty, 7.5f };
    seg_t cart = { sx - 16 * tx, sy - 16 * ty, sx + 3 * tx, sy + 3 * ty, 5.0f };
    seg_t lift = { sx - 2 * tx + 6 * fx, sy - 2 * ty + 6 * fy, sx - 2 * tx + 20 * fx, sy - 2 * ty + 20 * fy, 2.0f };
    seg_t cap = { PX, PY, PX, PY, 11.0f };

    /* shadows first */
    ov_capsule(g, weight, 0, true, 0, &box);
    ov_capsule(g, tube, 0, true, 0, &box);
    ov_capsule(g, shell, 0, true, 0, &box);
    ov_capsule(g, lift, 0, true, 0, &box);
    /* then the parts, back to front */
    ov_capsule(g, weight, fc_hex(0x4E5157), false, 0.6f, &box);
    seg_t band = { PX - 30 * ux, PY - 30 * uy, PX - 33 * ux, PY - 33 * uy, 11.4f };
    ov_capsule(g, band, fc_hex(0x1C1D20), false, 0.3f, &box);
    ov_capsule(g, tube, fc_hex(0xC3C7CE), false, 1.0f, &box);
    ov_capsule(g, shell, fc_hex(0x2A2B30), false, 0.7f, &box);
    ov_capsule(g, cart, fc_hex(0x2F4E86), false, 0.8f, &box);
    ov_capsule(g, lift, fc_hex(0xB8BCC4), false, 1.0f, &box);
    ov_capsule(g, cap, fc_hex(0x3A3C42), false, 0.9f, &box);
    seg_t screw = { PX, PY, PX, PY, 3.0f };
    ov_capsule(g, screw, fc_hex(0x9A9EA6), false, 1.0f, &box);
    g->ov_box = box;
    return rect_union(o, box);
}

/* -------------------------------------------------------------------------- */
/* Composing and showing                                                      */
/* -------------------------------------------------------------------------- */

/* A platter pixel at turn 'rot' (pr >= 2: on the texture). */
static inline uint16_t disc_px(const toca_t *g, uint32_t v, uint32_t pr, uint32_t rot)
{
    uint32_t k = pr - 2;
    if ((int)k >= K_RIM) rot = 0;               /* the strobe dots stand still */
    uint32_t t = g->tex[(k << 9) | ((v - rot) & (NA - 1))];
    uint16_t c = g->palc[t];
    uint32_t gl = (((v >> 17) & 255) * g->palg[t] +
                   ((g->broad_a[v & (NA - 1)] * g->rfr[k]) >> 8) * g->growg[k]) >> 8;
    if (gl) c = fc_mix(c, g->hl, gl > 255 ? 255 : gl);
    return c;
}

/* Draws the pixels that change with the turn into 'big'. */
static void draw_dyn(toca_t *g)
{
    const uint32_t rot = (uint32_t)g->drawn_rot & (NA - 1);
    const uint32_t *e = g->dyn, *end = g->dyn + g->ndyn;
    for (; e < end; e++) {
        int by = (int)(*e >> 9), bx = (int)(*e & 511);
        uint32_t v = g->pix[by * BW + bx];
        uint16_t c = disc_px(g, v, (v >> 9) & 255, rot);
        int x = BX0 + bx, y = BY0 + by;
        int oy = y - OY0;
        if (oy < OH && x >= g->ox0[oy] && x < g->ox1[oy]) {
            int i = oy * OW + (x - OX0);
            if (g->ovs[i]) c = fc_mix(c, 0, g->ovs[i]);
            if (g->ova[i]) c = fc_mix(c, g->ovc[i], g->ova[i]);
        }
        g->big[y * W + x] = c;
    }
}

static void compose(toca_t *g, rect_t r)
{
    int x0 = LV_MAX(0, r.x0), x1 = LV_MIN(W, r.x1);
    int y0 = LV_MAX(0, r.y0), y1 = LV_MIN(H, r.y1);
    if (x0 >= x1 || y0 >= y1) return;
    const uint32_t rot = (uint32_t)g->drawn_rot & (NA - 1);
    for (int y = y0; y < y1; y++) {
        uint16_t *d = g->big + y * W;
        const uint16_t *b = g->bg + y * W;
        int s0 = x0, s1 = x0;
        int dy = y - BY0;
        if (dy >= 0 && dy < BH && g->sx1[dy] > g->sx0[dy]) {
            s0 = LV_MAX(x0, g->sx0[dy]);
            s1 = LV_MIN(x1, g->sx1[dy]);
            if (s1 <= s0) s0 = s1 = x0;
        }
        memcpy(d + x0, b + x0, (size_t)(s0 - x0) * 2);
        if (s1 > s0) {
            const uint32_t *pp = g->pix + dy * BW + (s0 - BX0);
            /* the still label's row (every pixel inside R_S is on one) */
            bool lab_row = y >= LY0 && y < LY0 + LS;
            const uint16_t *lrow = lab_row ? g->lab + (y - LY0) * LS - LX0 : g->lab;
            for (int x = s0; x < s1; x++) {
                uint32_t v = *pp++;
                uint32_t pr = (v >> 9) & 255;
                if (!pr) {
                    d[x] = b[x];
                    continue;
                }
                uint16_t c;
                if (pr == 1 && lab_row) {
                    c = lrow[x];
                } else {
                    c = disc_px(g, v, pr, rot);
                }
                uint32_t cv = v >> 25;
                if (cv < 127) c = fc_mix(b[x], c, cv * 2 + 1);
                d[x] = c;
            }
        }
        memcpy(d + s1, b + s1, (size_t)(x1 - s1) * 2);
        int oy = y - OY0;
        if (oy >= 0 && oy < OH && g->ox1[oy] > g->ox0[oy]) {
            int a = LV_MAX(x0, g->ox0[oy]), e = LV_MIN(x1, g->ox1[oy]);
            const uint8_t *sa = g->ovs + oy * OW - OX0;
            const uint8_t *aa = g->ova + oy * OW - OX0;
            const uint16_t *ca = g->ovc + oy * OW - OX0;
            for (int x = a; x < e; x++) {
                if (sa[x]) d[x] = fc_mix(d[x], 0, sa[x]);
                if (aa[x]) d[x] = fc_mix(d[x], ca[x], aa[x]);
            }
        }
    }
}

/* Pushes the rows of 'r' to the panel when nothing is over the face, or has
 * LVGL draw them. 'big' is always what the screen should show. */
static void present(toca_t *g, rect_t r)
{
    int y0 = LV_MAX(0, r.y0), y1 = LV_MIN(H, r.y1);
    if (y0 >= y1) return;
    if (!g->no_blit && aos_watchface_can_blit()) {
        int y = y0;
        bool ok = true;
        while (y < y1 && ok) {
            int n = LV_MIN(STRIP, y1 - y);
            uint16_t *buf = g->strip[g->flip ^= 1];
            const uint16_t *s = g->big + y * W;
            for (int i = 0; i < n * W; i++) {
                buf[i] = swap16(s[i]);
            }
            ok = aos_hal_display_blit(0, y, W, n, buf);
            if (ok) y += n;
        }
        if (ok) return;
        y0 = y;
    }
    lv_area_t a = { LV_MAX(0, r.x0), y0, LV_MIN(W, r.x1) - 1, y1 - 1 };
    lv_obj_invalidate_area(g->canvas, &a);
}

/* Pushes the dynamic pixels' windows, a strip of rows each, from x even
 * to x even (the panel's columns go in pairs). */
static void present_dyn(toca_t *g)
{
    bool blit = !g->no_blit && aos_watchface_can_blit();
    for (int st = 0; st < DSTRIPS; st++) {
        if (g->dx1[st] <= g->dx0[st]) continue;
        int x0 = g->dx0[st] & ~1, x1 = LV_MIN(W, (g->dx1[st] + 1) & ~1);
        int y0 = st * STRIP, n = LV_MIN(STRIP, H - y0), w = x1 - x0;
        if (blit) {
            uint16_t *buf = g->strip[g->flip ^= 1];
            for (int r = 0; r < n; r++) {
                const uint16_t *s = g->big + (y0 + r) * W + x0;
                uint16_t *t = buf + r * w;
                for (int x = 0; x < w; x++) t[x] = swap16(s[x]);
            }
            if (aos_hal_display_blit(x0, y0, w, n, buf)) continue;
            blit = false;
        }
        lv_area_t a = { x0, y0, x1 - 1, y0 + n - 1 };
        lv_obj_invalidate_area(g->canvas, &a);
    }
}

static void flush(toca_t *g)
{
    if (!g->any_dirty) return;
    g->any_dirty = false;
#ifdef AOS_SIM_BUILTIN
    uint64_t t0 = g->bench ? bench_us() : 0;
#endif
    compose(g, g->dirty);
    present(g, g->dirty);
#ifdef AOS_SIM_BUILTIN
    if (g->bench) {
        static int n;
        if (++n % 30 == 0) {
            printf("[toca] frame: %d rows, %llu us\n", g->dirty.y1 - g->dirty.y0,
                   (unsigned long long)(bench_us() - t0));
        }
    }
#endif
}

/* -------------------------------------------------------------------------- */
/* Dimmed                                                                     */
/* -------------------------------------------------------------------------- */

static void paint_aod(toca_t *g)
{
    struct tm t;
    now_tm(g, &t);
    g->aod_min = t.tm_hour * 60 + t.tm_min;
    memset(g->big, 0, W * H * sizeof(uint16_t));
    uint16_t *b = g->big;
    bg_ring(b, CX, CY, R_REC - 0.5f, 1.2f, fc_hex(0x2A2A2A), 255);
    bg_ring(b, CX, CY, R_L - 0.5f, 1.0f, fc_hex(0x222222), 255);
    bg_disc(b, CX, CY, 2.5f, fc_hex(0x3A3A3A), 1.0f, 255);
    /* the arm, a faint line from the pivot to the stylus */
    float r = R_OUT - (R_OUT - R_IN) * (t.tm_min * 60 + t.tm_sec) / 3600.0f;
    float th = theta_for(r) * PI_F / 180.0f;
    float sx = PX + ARM_L * cosf(th), sy = PY + ARM_L * sinf(th);
    for (int i = 0; i <= 400; i++) {
        float f = i / 400.0f;
        float x = PX + (sx - PX) * f, y = PY + (sy - PY) * f;
        bg_disc(b, x, y, 1.0f, fc_hex(0x2C2C2C), 1.0f, 255);
    }
    bg_ring(b, PX, PY, 9.0f, 1.0f, fc_hex(0x2C2C2C), 255);
    char hhmm[8], l1[64], l2[64];
    label_lines(g, &t, hhmm, l1, l2, sizeof(l1));
    bool music = music_on(g) && g->ps.title[0];
    put_text(g, b, W, W, H, hhmm, aos_font_huge, music ? 0.60f : 0.66f, CX, CY - 22,
             fc_hex(0x9A9A9A));
    put_text(g, b, W, W, H, l1, aos_font_small, music ? 0.78f : 0.80f, CX, CY + (music ? 21 : 24),
             fc_hex(0x666666));
}

/* -------------------------------------------------------------------------- */
/* The music                                                                  */
/* -------------------------------------------------------------------------- */

static void poll_player(toca_t *g)
{
    aos_player_status_t ps;
    if (!aos_hal_player_status(&ps)) {
        memset(&ps, 0, sizeof(ps));
    }
    bool was_playing = g->ps.state == AOS_PLAYER_PLAYING;
    if (ps.state != g->ps.state) {
        g->spin_until = up_ms() + spin_ms();
    }
    g->ps = ps;
    g->ps_ms = up_ms();
    if (was_playing != (ps.state == AOS_PLAYER_PLAYING)) {
        bg_lamp(g, ps.state == AOS_PLAYER_PLAYING);
        rect_t lamp = { LAMP_X, LAMP_Y, LAMP_X + LAMP_W, LAMP_Y + LAMP_H };
        mark(g, lamp);
    }
}

/* where the stylus should be: the minutes, or the song */
static float arm_target(toca_t *g)
{
    if (g->cfg.song && music_on(g) && g->ps.duration_s > 0) {
        /* the position is in whole seconds: run it on between polls */
        float pos = (float)g->ps.position_s;
        if (g->ps.state == AOS_PLAYER_PLAYING) {
            pos += (up_ms() - g->ps_ms) / 1000.0f;
        }
        float f = clampf(pos / (float)g->ps.duration_s, 0, 1);
        return theta_for(R_OUT - (R_OUT - R_IN) * f);
    }
    struct tm t;
    now_tm(g, &t);
    float f = (t.tm_min * 60 + t.tm_sec) / 3600.0f;
    return theta_for(R_OUT - (R_OUT - R_IN) * f);
}

/* -------------------------------------------------------------------------- */
/* The scratch's sound                                                        */
/* -------------------------------------------------------------------------- */

static void build_voice(toca_t *g)
{
    /* one period at 125 Hz of an open "ah": harmonics under three formants */
    float buf[128];
    float mx = 0;
    for (int i = 0; i < 128; i++) buf[i] = 0;
    for (int k = 1; k <= 40; k++) {
        float f = 125.0f * k;
        float f1 = (f - 760.0f) / 170.0f, f2 = (f - 1250.0f) / 220.0f, f3 = (f - 2650.0f) / 320.0f;
        float a = (expf(-f1 * f1) + 0.55f * expf(-f2 * f2) + 0.25f * expf(-f3 * f3) + 0.04f) / sqrtf((float)k);
        for (int i = 0; i < 128; i++) {
            buf[i] += a * sinf(2.0f * PI_F * k * i / 128.0f + k * 0.4f);
        }
    }
    for (int i = 0; i < 128; i++) mx = maxf(mx, fabsf(buf[i]));
    for (int i = 0; i < 128; i++) g->wt[i] = (int16_t)(buf[i] / mx * 32000.0f);
}

/* What the groove holds at position p (samples into a turn of 1.8 s): the
 * same thing forwards and backwards, so the noises are hashed from the
 * position, not drawn. */
static float groove_at(const toca_t *g, float p)
{
    float q = fmodf(p, (float)TRACK);
    if (q < 0) q += TRACK;
    int i = (int)q;
    float fr = q - i;
    float t = q / SR;
    float out = 0;
    /* "ahh" */
    if (t > 0.12f && t < 0.72f) {
        float env = minf(1.0f, (t - 0.12f) / 0.015f) * minf(1.0f, (0.72f - t) / 0.09f) *
                    (1.0f - 0.3f * (t - 0.12f) / 0.6f);
        float w0 = g->wt[i & 127], w1 = g->wt[(i + 1) & 127];
        out += env * (w0 + (w1 - w0) * fr) / 32000.0f * 0.8f;
    }
    /* "sh" */
    if (t > 0.82f && t < 0.98f) {
        float env = minf(1.0f, (t - 0.82f) / 0.02f) * minf(1.0f, (0.98f - t) / 0.05f);
        int32_t n = (int32_t)hash32((uint32_t)i) >> 16;
        int32_t n2 = (int32_t)hash32((uint32_t)i + 1) >> 16;
        out += env * (n - n2) / 65536.0f * 0.55f;
    }
    /* a kick */
    if (t > 1.10f && t < 1.40f) {
        float u = t - 1.10f;
        float ph = 2.0f * PI_F * (48.0f * u + 70.0f * 0.035f * (1.0f - expf(-u / 0.035f)));
        out += sinf(ph) * expf(-u / 0.11f) * 0.95f;
    }
    /* a snare */
    if (t > 1.48f && t < 1.70f) {
        float u = t - 1.48f;
        int32_t n = (int32_t)hash32((uint32_t)i * 3u) >> 16;
        out += ((float)n / 32768.0f * 0.5f + sinf(2.0f * PI_F * 190.0f * u) * 0.35f) * expf(-u / 0.055f);
    }
    /* the surface */
    int32_t s = (int32_t)hash32((uint32_t)i ^ 0xABCDu) >> 16;
    out += s / 32768.0f * 0.012f;
    return out;
}

static void snd_close(toca_t *g)
{
    if (g->snd_open) {
        aos_hal_spk_close();
        g->snd_open = false;
    }
    g->snd_on = false;
}

/* A stroke begins: the sound, if it is on and the player is stopped (a song
 * playing or paused keeps the speaker: opening it would get in its way). */
static void snd_begin(toca_t *g)
{
    g->snd_on = false;
    if (!g->cfg.sound || g->ps.state != AOS_PLAYER_STOPPED || aos_hal_say_busy()) {
        return;
    }
    if (!g->snd_open) {
        if (aos_hal_spk_is_open() || !aos_hal_spk_open(SR)) {
            return;
        }
        g->snd_open = true;
        if (!g->wt[1]) build_voice(g);
    }
    g->snd_on = true;
    g->snd_pos = g->groove;
    g->snd_gate = 1.0f;
    g->snd_lp = 0;
}

/* Writes what the record did since the last call, keeping SND_LEAD queued. */
static void snd_feed(toca_t *g, uint32_t dt_ms)
{
    if (!g->snd_open) return;
    uint32_t now = up_ms();
    if (!g->snd_on && g->snd_gate <= 0) {
        if (now - g->snd_quiet_ms > SND_CLOSE) snd_close(g);
        g->snd_pos = g->groove;
        return;
    }
    int n = SND_LEAD - aos_hal_spk_queued();
    int most = (int)(SR * (dt_ms + 40) / 1000);
    if (n > most) n = most;
    if (n <= 0) return;
    int16_t buf[1024];
    /* both are wrapped into a turn: the way between them is the short one
     * (a frame is never half a turn of the finger) */
    float p0 = g->snd_pos, dp = g->groove - g->snd_pos;
    if (dp > TRACK / 2) dp -= TRACK;
    if (dp < -TRACK / 2) dp += TRACK;
    float step = dp / n;
    float rate = fabsf(step);
    float gate_step = g->snd_on ? 0 : 1.0f / (SR * 0.08f);
    int done = 0;
    while (done < n) {
        int m = LV_MIN(n - done, 1024);
        for (int i = 0; i < m; i++) {
            float p = p0 + step * (float)(done + i + 1);
            float v = groove_at(g, p);
            /* the stylus dragged across the vinyl hisses with the speed */
            int32_t h = (int32_t)hash32((uint32_t)(int32_t)(p * 3.0f)) >> 16;
            v += (h / 32768.0f) * 0.04f * minf(rate, 1.5f);
            /* slower than a crawl, the needle says nothing */
            float k = minf(1.0f, rate * 6.0f);
            g->snd_lp += (v * k - g->snd_lp) * 0.55f;
            float out = g->snd_lp * g->snd_gate;
            g->snd_gate = maxf(0, g->snd_gate - gate_step);
            buf[i] = (int16_t)clampf(out * 20000.0f, -32000, 32000);
        }
        aos_hal_spk_write(buf, m);
#ifdef AOS_SIM_BUILTIN
        /* TOCA_PCM=<file>: what went to the speaker, to listen to it later
         * without the Mac's speakers (tools/pcm2wav.py <file> x.wav 16000) */
        static FILE *pcm;
        const char *pf = getenv("TOCA_PCM");
        if (pf && !pcm) pcm = fopen(pf, "wb");
        if (pcm) {
            fwrite(buf, sizeof(int16_t), (size_t)m, pcm);
            fflush(pcm);
        }
#endif
        done += m;
    }
    g->snd_pos = g->groove;
    if (!g->snd_on && g->snd_gate <= 0) g->snd_quiet_ms = now;
}

/* -------------------------------------------------------------------------- */
/* The record's motion                                                        */
/* -------------------------------------------------------------------------- */

static float finger_steps(int x, int y)
{
    return atan2f(y + 0.5f - CY, x + 0.5f - CX) * NA / (2.0f * PI_F);
}

static void gestures(toca_t *g, bool block)
{
    if (g->blocked != block) {
        g->blocked = block;
        aos_ui_block_gestures(block);
    }
}

static void stroke_end(toca_t *g)
{
    g->down = g->armed = false;
    gestures(g, false);
    if (g->snd_on) {
        g->snd_on = false;          /* the gate fades it out */
    }
}

/* the record turns by 'd' steps: the turn and the stylus's place in the
 * groove (for the sound) both follow */
static void turn(toca_t *g, float d)
{
    g->rot = fmodf(g->rot + d, (float)NA);
    if (g->rot < 0) g->rot += NA;
    g->groove = fmodf(g->groove + d * ((float)TRACK / NA), (float)TRACK);
    if (g->groove < 0) g->groove += TRACK;
}

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

static void rebuild(toca_t *g)
{
    struct tm t;
    now_tm(g, &t);
#ifdef AOS_SIM_BUILTIN
    uint64_t t0 = bench_us();
#endif
    palette(g);
    build_texture(g);
    build_dyn(g);
#ifdef AOS_SIM_BUILTIN
    uint64_t t1 = bench_us();
#endif
    build_bg(g);
#ifdef AOS_SIM_BUILTIN
    uint64_t t2 = bench_us();
#endif
    build_label(g, &t);
    g->lab_key[0] = '\0';
#ifdef AOS_SIM_BUILTIN
    if (g->bench) {
        printf("[toca] texture+dyn %llu us (%d turning pixels), plinth %llu us, label %llu us\n",
               (unsigned long long)(t1 - t0), g->ndyn, (unsigned long long)(t2 - t1),
               (unsigned long long)(bench_us() - t2));
    }
#endif
}

static void *create(lv_obj_t *root)
{
    toca_t *g = lv_malloc_zeroed(sizeof(toca_t));
    if (!g) {
        return NULL;
    }
    g->root = root;
    /* everything in PSRAM: calloc of more than 1 KB goes there */
    g->big = malloc(W * H * sizeof(uint16_t));
    g->bg = malloc(W * H * sizeof(uint16_t));
    g->pix = malloc(BW * BH * sizeof(uint32_t));
    g->tex = malloc(NR * NA);
    g->lab = malloc(LS * LS * sizeof(uint16_t));
    g->ova = calloc(OW * OH, 1);
    g->ovs = calloc(OW * OH, 1);
    g->ovc = malloc(OW * OH * sizeof(uint16_t));
    if (!g->big || !g->bg || !g->pix || !g->tex || !g->lab || !g->ova || !g->ovs || !g->ovc) {
        free(g->big); free(g->bg); free(g->pix); free(g->tex); free(g->lab);
        free(g->ova); free(g->ovs); free(g->ovc);
        lv_free(g);
        return NULL;
    }
    for (int i = 0; i < OH; i++) {
        g->ox0[i] = W;
        g->ox1[i] = 0;
    }
    for (int i = 0; i < 1024; i++) {
        g->sint[i] = (int16_t)(sinf(i * 2.0f * PI_F / 1024.0f) * 32767.0f);
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        g->strip[i] = heap_caps_malloc(W * STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!g->strip[0] || !g->strip[1]) {
        heap_caps_free(g->strip[0]);
        heap_caps_free(g->strip[1]);
        g->strip[0] = g->strip[1] = NULL;
        g->no_blit = true;
    }
#else
    g->no_blit = true;          /* the simulator has no panel to push to */
    g->sim_base = -1;
    g->sim_t0 = up_ms();
    const char *e = getenv("TOCA_HORA");
    int hh, mm, ss = 0;
    if (e && sscanf(e, "%d:%d:%d", &hh, &mm, &ss) >= 2) {
        g->sim_base = hh * 3600 + mm * 60 + ss;
    }
    if ((e = getenv("TOCA_ROT"))) {
        g->rot = (float)(atoi(e) & (NA - 1));
        g->frozen = true;
    }
    g->bench = getenv("TOCA_BENCH") != NULL;
    g->demo = getenv("TOCA_SCRATCH") ? 1 : 0;
    g->demo_t0 = up_ms();
    uint64_t t0 = bench_us();
#endif
    g->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(g->canvas, g->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(g->canvas, W, H);
    lv_obj_set_pos(g->canvas, 0, 0);
    lv_image_set_antialias(g->canvas, false);
    lv_obj_remove_flag(g->canvas, LV_OBJ_FLAG_CLICKABLE);

    poll_player(g);
    cfg_load(g);
    g->cfg_ms = up_ms();
    build_pix(g);
#ifdef AOS_SIM_BUILTIN
    uint64_t t1 = bench_us();
#endif
    rebuild(g);
#ifdef AOS_SIM_BUILTIN
    uint64_t t2 = bench_us();
#endif
    g->th = arm_target(g);
    g->th_drawn = g->th;
    g->th_init = true;
    arm_render(g, g->th);
    g->omega = music_on(g) ? (g->ps.state == AOS_PLAYER_PLAYING ? OM_PLAY : 0) : OM_IDLE;
    g->spin_until = up_ms() + spin_ms();
    g->drawn_rot = (int)g->rot;
    compose(g, SCREEN);
    g->any_dirty = false;
    g->last_draw_ms = up_ms();
#ifdef AOS_SIM_BUILTIN
    if (g->bench) {
        printf("[toca] create: pix %llu us, texture+plinth+label %llu us, all %llu us\n",
               (unsigned long long)(t1 - t0), (unsigned long long)(t2 - t1),
               (unsigned long long)(bench_us() - t0));
    }
#endif
    return g;
}

/* the label's picture, again if the minute or the song changed */
static void label_update(toca_t *g)
{
    struct tm t;
    now_tm(g, &t);
    char key[200];
    snprintf(key, sizeof(key), "%d:%d:%d|%d|%s", t.tm_hour, t.tm_min, t.tm_mday,
             (int)g->ps.state, g->ps.title);
    if (strcmp(key, g->lab_key) == 0) {
        return;
    }
    snprintf(g->lab_key, sizeof(g->lab_key), "%s", key);
    build_label(g, &t);
    mark(g, LABEL);
}

static void reload_cfg(toca_t *g)
{
    g->cfg_ms = up_ms();
    if (cfg_load(g)) {
        rebuild(g);
        g->th_drawn = -999.0f;          /* drawn again with the new plinth */
        mark(g, SCREEN);
    }
}

static void refresh(void *ctx, const struct tm *tm_now)
{
    (void)tm_now;
    toca_t *g = ctx;
    if (!g) {
        return;
    }
    poll_player(g);
    if (g->aod) {
        struct tm t;
        now_tm(g, &t);
        if (t.tm_hour * 60 + t.tm_min != g->aod_min) {
            paint_aod(g);
            lv_obj_invalidate(g->canvas);
        }
        return;
    }
    label_update(g);
    if (up_ms() - g->cfg_ms > CFG_EVERY) {
        reload_cfg(g);
    }
    if (!aos_watchface_live() && (g->snd_open || g->down)) {
        /* the launcher or the control centre came over a scratch: let go of
         * the finger and the speaker, frame() will not run to do it */
        stroke_end(g);
        snd_close(g);
    }
    if (!aos_watchface_live() && g->any_dirty) {
        /* under an app or the launcher frame() is not called: keep the
         * canvas current all the same, for when LVGL draws it again */
        g->any_dirty = false;
        compose(g, g->dirty);
    }
}

#ifdef AOS_SIM_BUILTIN
/* TOCA_SCRATCH: a finger on the record at the right, a baby scratch back and
 * forth for two seconds, then let go */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y);

static void demo_step(toca_t *g)
{
    if (!g->demo) return;
    uint32_t t = up_ms() - g->demo_t0;
    if (g->bench && (g->demo == 2 || g->demo == 3)) {
        printf("[toca] t=%u rot=%.1f omega=%.0f armed=%d snd=%d\n", (unsigned)t, g->rot, g->omega,
               g->armed, g->snd_on);
    }
    const float rr = 118.0f, a0 = 0.15f;
    if (g->demo == 1 && t > 1000) {
        touch(g, AOS_FACE_TOUCH_PRESS, (int)(CX + rr * cosf(a0)), (int)(CY + rr * sinf(a0)));
        g->demo = 2;
    } else if (g->demo == 2) {
        float u = (t - 1000) / 1000.0f;
        if (u > 2.2f) {
            touch(g, AOS_FACE_TOUCH_RELEASE, (int)(CX + rr * cosf(a0)), (int)(CY + rr * sinf(a0)));
            g->demo = 3;
            return;
        }
        float a = a0 + 0.55f * sinf(u * 2.0f * PI_F * 1.6f) * minf(1.0f, u * 4.0f);
        touch(g, AOS_FACE_TOUCH_MOVE, (int)(CX + rr * cosf(a)), (int)(CY + rr * sinf(a)));
        if (g->bench) {
            printf("[toca] finger %d,%d\n", (int)(CX + rr * cosf(a)), (int)(CY + rr * sinf(a)));
        }
    }
}
#endif

static void frame(void *ctx, uint32_t dt_ms)
{
    toca_t *g = ctx;
    if (!g || g->aod) {
        return;
    }
#ifdef AOS_SIM_BUILTIN
    demo_step(g);
#endif
    uint32_t now = up_ms();
    float dt = dt_ms / 1000.0f;
    if (dt > 0.25f) dt = 0.25f;

    /* the record */
    if (g->armed) {
        if (g->hand_new) {
            float d = g->hand_rot - g->rot;
            while (d > NA / 2) d -= NA;
            while (d < -NA / 2) d += NA;
            turn(g, d);
            g->omega = g->omega * 0.4f + (d / (dt > 0.001f ? dt : 0.001f)) * 0.6f;
            g->hand_new = false;
        } else {
            g->omega *= 0.5f;           /* held still under the finger */
        }
    } else if (!g->frozen) {
        /* without music it turns a while after the screen lit or a touch,
         * then the motor goes off and it coasts to a stop: a turntable with
         * no record playing does not turn */
        bool idle_on = (int32_t)(g->spin_until - now) > 0;
        float target = g->ps.state == AOS_PLAYER_PLAYING ? OM_PLAY
                     : g->ps.state == AOS_PLAYER_PAUSED ? 0 : idle_on ? OM_IDLE : 0;
        float tau = target == 0 && !g->down ? 1.2f : 0.45f;
        if (g->down) {
            target = 0;                 /* a finger resting on it */
            tau = 0.12f;
        }
        g->omega += (target - g->omega) * minf(1.0f, dt / tau);
        /* below a step every few frames it is stopped: the tail of the
         * slowing down would keep drawing for seconds for nothing */
        if (fabsf(g->omega) < 1.5f && target == 0 && g->omega != 0) {
            g->omega = 0;
#ifdef AOS_SIM_BUILTIN
            if (g->bench) printf("[toca] stopped at %u ms\n", (unsigned)(now - g->sim_t0));
#endif
        }
        turn(g, g->omega * dt);
    }
    snd_feed(g, dt_ms);

    /* the arm */
    float tgt = arm_target(g);
    float step = ARM_DEG_S * dt;
    float dth = tgt - g->th;
    g->th += clampf(dth, -step, step);
    if (fabsf(g->th - g->th_drawn) >= 0.25f) {     /* a pixel at the stylus */
        mark(g, arm_render(g, g->th));
        g->th_drawn = g->th;
    }

    /* the turn: every frame (8 a second), the picture disc every other one
     * unless under the finger; only the pixels that change with it */
    uint32_t every = g->cfg.vin == VIN_PICTURE && !g->down ? PIC_MS - 20 : 0;
    if ((int)g->rot != g->drawn_rot && now - g->last_draw_ms >= every) {
        g->drawn_rot = (int)g->rot;
        g->last_draw_ms = now;
#ifdef AOS_SIM_BUILTIN
        uint64_t t0 = g->bench ? bench_us() : 0;
#endif
        draw_dyn(g);
        present_dyn(g);
#ifdef AOS_SIM_BUILTIN
        if (g->bench) {
            static int n;
            if (++n % 16 == 0) {
                printf("[toca] turn: %d pixels, %llu us\n", g->ndyn,
                       (unsigned long long)(bench_us() - t0));
            }
        }
#endif
    }
    flush(g);
}

static void set_aod(void *ctx, bool aod)
{
    toca_t *g = ctx;
    if (!g || g->aod == aod) {
        return;
    }
    g->aod = aod;
    stroke_end(g);
    snd_close(g);
    if (aod) {
        paint_aod(g);
    } else {
        g->cfg_ms = up_ms();
        if (cfg_load(g)) {
            rebuild(g);
        }
        poll_player(g);
        g->lab_key[0] = '\0';
        label_update(g);
        g->th = arm_target(g);
        arm_render(g, g->th);
        g->th_drawn = g->th;
        g->drawn_rot = (int)g->rot;
        g->spin_until = up_ms() + spin_ms();      /* the screen lit: it turns a while */
        compose(g, SCREEN);
    }
    g->any_dirty = false;
    lv_obj_invalidate(g->canvas);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    toca_t *g = ctx;
    if (!g || g->aod) {
        return false;
    }
    float dx = x + 0.5f - CX, dy = y + 0.5f - CY;
    float r = sqrtf(dx * dx + dy * dy);
    uint32_t now = up_ms();
    switch (what) {
    case AOS_FACE_TOUCH_PRESS:
        if (r > R_P + 6) {
            g->down = false;
            return false;
        }
        g->down = true;
        g->armed = false;
        g->on_label = r < R_L;
        g->spin_until = now + spin_ms();
        g->down_ms = now;
        g->px0 = (int16_t)x;
        g->py0 = (int16_t)y;
        g->moved = 0;
        return true;

    case AOS_FACE_TOUCH_MOVE: {
        if (!g->down) {
            return false;
        }
        int m = LV_MAX(abs(x - g->px0), abs(y - g->py0));
        if (m > g->moved) g->moved = m;
        if (!g->armed) {
            int adx = abs(x - g->px0), ady = abs(y - g->py0);
            bool sideways = g->moved >= ARM_SIDE_PX && adx > ady;
            if (sideways || (now - g->down_ms >= ARM_MS && g->moved >= ARM_PX)) {
                /* a scratch, not a flick: the face's from here */
                g->armed = true;
                gestures(g, true);
                g->fa_prev = finger_steps(x, y);
                g->grab = g->rot - g->fa_prev;
                g->hand_rot = g->rot;
                g->hand_new = false;
                snd_begin(g);
#ifdef AOS_SIM_BUILTIN
                if (g->bench) printf("[toca] scratch at %d,%d, sound %d\n", x, y, g->snd_on);
#endif
            }
            return true;
        }
        if (r < 22) {
            return true;                /* too near the spindle to tell an angle */
        }
        float fa = finger_steps(x, y);
        float d = fa - g->fa_prev;
        while (d > NA / 2) d -= NA;
        while (d < -NA / 2) d += NA;
        g->fa_prev += d;
        g->hand_rot = fmodf(g->fa_prev + g->grab, (float)NA);
        if (g->hand_rot < 0) g->hand_rot += NA;
        g->hand_new = true;
        return true;
    }

    case AOS_FACE_TOUCH_RELEASE: {
        if (!g->down) {
            return false;
        }
        bool was = g->armed;
        stroke_end(g);
        return was;
    }

    case AOS_FACE_TOUCH_LONG:
        /* scratching, the long press is the face's; a finger held still is
         * the picker's, as on every face */
        if (g->down && g->armed) {
            return true;
        }
        g->down = false;
        return false;

    case AOS_FACE_TOUCH_TAP:
        if (r < R_L) {
            /* the label: pause, play on, or the last song heard */
            if (g->ps.state == AOS_PLAYER_PLAYING) {
                aos_hal_player_pause();
            } else if (g->ps.state == AOS_PLAYER_PAUSED) {
                aos_hal_player_resume();
            } else {
                aos_hal_player_resume_last();
            }
            poll_player(g);
            label_update(g);
            return true;
        }
        return false;

    default:
        return false;
    }
}

static void destroy(void *ctx)
{
    toca_t *g = ctx;
    if (!g) {
        return;
    }
    gestures(g, false);
    snd_close(g);
    /* the canvas goes with the root; its buffer is ours */
#ifndef AOS_SIM_BUILTIN
    if (g->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = up_ms();
        while (up_ms() - t0 < 3) {
        }
        heap_caps_free(g->strip[0]);
        heap_caps_free(g->strip[1]);
    }
#endif
    free(g->big);
    free(g->bg);
    free(g->pix);
    free(g->tex);
    free(g->lab);
    free(g->ova);
    free(g->ovs);
    free(g->ovc);
    free(g->dyn);
    lv_free(g);
}

static bool toca_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Tocadiscos");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = FRAME_MS;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    return true;
}

AOS_FACE_ENTRY(toca_get);
