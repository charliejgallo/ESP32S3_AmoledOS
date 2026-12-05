/*
 * AmoledOS - Eco: lines round the time that move with the sound of the room.
 *
 * The microphone is open only while the face is what the screen shows, lit
 * (aos_watchface_live), and nothing is over it. Dimmed, off, under an app,
 * the launcher or the control centre it is closed and nothing moves. It is not
 * opened either while the music player or the streaming speaker is playing:
 * the microphone and the speaker are the same codec, and opening it would
 * pause the music (aos_hal.h, "Raw microphone").
 *
 * What it hears: the samples of each frame (~800 at 16 kHz) give a level,
 * their RMS in dBFS mapped to 0..1 by the sensitivity; the last 256 go
 * through an FFT into 16 bands, from 125 Hz to 8 kHz. Three styles:
 *
 *   - rings: rounded rectangles round the time, the shape of the screen.
 *     The inner one hears now; each one further out hears 100 ms later, so
 *     a sound travels outwards like an echo. The bass bends them in big
 *     lobes, the treble in fine ripples.
 *   - waves: lines above and below the time, flat at the edges, rising in
 *     the middle like the peaks of a pulse; the same echo outwards.
 *   - rays: short bars all round the time, one per band (the bass at the
 *     bottom, the treble at the top, the same on both sides), a spectrum.
 *
 * Rings and waves are drawn per pixel from three tables made once (the
 * distance to the box round the time, where along it, and how much a step
 * of that distance is on the screen), so a line of any shape costs the same:
 * each pixel asks the few lines near it how far it is from them. Rays are
 * thick lines (face_draw.h). The scene is at half resolution and only the
 * rows that changed go to the panel (fk_show); the time and the date are
 * masks at full resolution over it (face_clock.h).
 *
 * Settings: face_eco.cfg beside the face, key=value lines written by its page
 * in the portal (estilo, color1, color2, hora, lineas, grosor, sensibilidad,
 * fecha, atenuada). Read when the face is made, when the screen lights, and
 * every 10 s while it is lit. A tap only wakes the watch: the face takes no
 * touch.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_notif_ui.h"
#include "../../common/face_clock.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.eco"
#define CFG_FILE    "face_eco.cfg"
#define STEP_MS     50              /* 20 frames a second */
#define NPIX        (FC_SW * FC_SH)

#define MAXL        8               /* lines, at most */
#define NPAR        512             /* steps along a line */
#define NBAND       16
#define FFT_N       256
#define HIST        32              /* levels kept, one a frame */
#define ECHO_STEP   2               /* frames between one ring and the next */
#define MAXRAYS     64

/* The box round the time, in the scene's half-resolution pixels. */
#define CX          92
#define CY          113
#define BOX_W       56              /* half width */
#define BOX_H       30              /* half height */
#define SY          0.55f           /* rings: the vertical squeezed, so the
                                     * rounded rectangles fill the tall screen */
#define RAD         14.0f           /* their corner, squeezed units */

#define TIME_Y      210             /* full resolution */
#define DATE_Y      268
#define TIME_SCALE  1.5f

#define GLOW_N      80              /* the glow's table, 1/16 px: 5 px */

#define HOLD_MS     10000           /* deaf this long after a toast or a
                                     * notification: an alarm rings with beeps,
                                     * which the codec drops while listening */
#define WARM_MS     300             /* the first samples: the tap that woke it */

enum { ST_RINGS = 0, ST_WAVES, ST_RAYS };
enum { TH_THIN = 0, TH_MID, TH_THICK };

typedef struct {
    int      style;
    uint32_t c1, c2, ctime;
    int      lines;                 /* 3..8 */
    int      thick;
    int      sens;                  /* 0 low, 1 medium, 2 high */
    bool     date;
    bool     aod_lines;             /* dimmed: faint still lines too */
} cfg_t;

typedef struct {
    fk_t      k;
    cfg_t     cfg;
    uint32_t  cfg_ms;
    char      cfg_sig[256];         /* the file as last read */

    /* per pixel of the scene, PSRAM */
    int16_t  *rho;                  /* distance outwards, 1/16 px */
    uint16_t *par;                  /* where along the line, 0..NPAR-1 */
    uint8_t  *invg;                 /* screen px per unit of rho, Q6 */
    int       built;                /* the style the tables are for, -1 none */

    /* the lines of this frame */
    int16_t   off[MAXL][NPAR];      /* each line's displacement, 1/16 px */
    uint8_t   slope[MAXL][NPAR];    /* 1/sqrt(1 + its slope^2), Q8: a steep
                                     * stretch of a line is nearer than its
                                     * distance outwards says */
    int32_t   base[MAXL];           /* each line's distance, 1/16 px */
    uint8_t   lr[MAXL], lg[MAXL], lb[MAXL];
    uint8_t   glow[GLOW_N];
    int32_t   rmin, rmax;           /* where any line can reach, 1/16 px */
    float     sinT[NPAR];

    /* rays: where each starts and which way it points, screen half-px */
    int       nrays;
    float     rx[MAXRAYS], ry[MAXRAYS], rnx[MAXRAYS], rny[MAXRAYS], rlen[MAXRAYS];
    uint8_t   rband[MAXRAYS];
    float     ray[MAXRAYS];

    /* the microphone */
    bool      mic_on;
    uint32_t  mic_ms;               /* when it was opened */
    lv_timer_t *guard;              /* only while it is open: closes it when
                                     * the face stops being seen */
    uint32_t  hold_until;
    uint32_t  busy_ms;
    bool      busy;
    int16_t   pcm[1024];
    int16_t   tail[FFT_N];          /* the last FFT_N samples heard */
    int       tail_w;
    float     dc;
    float     level;                /* 0..1, smoothed */
    float     hist[HIST];
    int       hist_w;
    float     band[NBAND];          /* 0..1 by the sensitivity (up to 2: not
                                     * cut, so the shape survives a loud room) */
    float     fre[FFT_N], fim[FFT_N];
    float     win[FFT_N], tw_c[FFT_N / 2], tw_s[FFT_N / 2];
    uint8_t   brev[FFT_N];

    float     t;
    float     ph[3];
} eco_t;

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
    c->style = ST_RINGS;
    c->c1 = 0x22D3EE;
    c->c2 = 0xA855F7;
    c->ctime = 0xFFFFFF;
    c->lines = 6;
    c->thick = TH_MID;
    c->sens = 1;
    c->date = true;
    c->aod_lines = false;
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

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(eco_t *e)
{
    char path[128], txt[256];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (e->cfg_sig[0] && strcmp(txt, e->cfg_sig) == 0) {
        return false;
    }
    snprintf(e->cfg_sig, sizeof(e->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &e->cfg;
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
            if (strcmp(k, "estilo") == 0) {
                c->style = strcmp(v, "ondas") == 0 ? ST_WAVES
                         : strcmp(v, "rayos") == 0 ? ST_RAYS : ST_RINGS;
            } else if (strcmp(k, "color1") == 0) {
                parse_hex(v, &c->c1);
            } else if (strcmp(k, "color2") == 0) {
                parse_hex(v, &c->c2);
            } else if (strcmp(k, "hora") == 0) {
                parse_hex(v, &c->ctime);
            } else if (strcmp(k, "lineas") == 0) {
                int x = atoi(v);
                c->lines = x < 3 ? 3 : x > MAXL ? MAXL : x;
            } else if (strcmp(k, "grosor") == 0) {
                c->thick = strcmp(v, "fino") == 0 ? TH_THIN
                         : strcmp(v, "grueso") == 0 ? TH_THICK : TH_MID;
            } else if (strcmp(k, "sensibilidad") == 0) {
                c->sens = strcmp(v, "baja") == 0 ? 0 : strcmp(v, "alta") == 0 ? 2 : 1;
            } else if (strcmp(k, "fecha") == 0) {
                c->date = atoi(v) != 0;
            } else if (strcmp(k, "atenuada") == 0) {
                c->aod_lines = strcmp(v, "lineas") == 0;
            }
        }
        line = next;
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* The shape of the lines                                                     */
/* -------------------------------------------------------------------------- */

/* Rings: the distance to a rounded rectangle round the time, measured with
 * the vertical squeezed by SY; where along it, by its length, from the top
 * middle going clockwise; and how many screen pixels a unit of that distance
 * is there (the squeeze makes the steps taller above and below). */
static void build_rings(eco_t *e)
{
    const float cx = BOX_W - RAD, cy = BOX_H * SY - RAD;
    const float reff = RAD + 18.0f;             /* the middle line's corner */
    const float arc = FC_PI / 2 * reff;
    const float lq = cx + arc + (cy > 0 ? cy : 0);
    for (int y = 0; y < FC_SH; y++) {
        float Y = (y + 0.5f - CY) * SY;
        float ay = fabsf(Y);
        for (int x = 0; x < FC_SW; x++) {
            float X = x + 0.5f - CX;
            float ax = fabsf(X);
            float qx = ax - cx, qy = ay - cy;
            float d, nx, ny, s;
            if (qx > 0 && qy > 0) {
                float l = sqrtf(qx * qx + qy * qy);
                d = l - RAD;
                nx = qx / l;
                ny = qy / l;
                s = cx + (FC_PI / 2 - atan2f(qy, qx)) * reff;
            } else if (qx > qy) {
                d = qx - RAD;
                nx = 1;
                ny = 0;
                s = cx + arc + (cy - ay);
            } else {
                d = qy - RAD;
                nx = 0;
                ny = 1;
                s = ax;
            }
            float S;
            if (Y < 0) {
                S = X >= 0 ? s : 4 * lq - s;
            } else {
                S = X >= 0 ? 2 * lq - s : 2 * lq + s;
            }
            int p = (int)(S / (4 * lq) * NPAR);
            int i = y * FC_SW + x;
            e->par[i] = (uint16_t)(((p % NPAR) + NPAR) % NPAR);
            float g = sqrtf(nx * nx + ny * ny * SY * SY);   /* the gradient on the screen */
            float ig = 64.0f / g;
            e->invg[i] = (uint8_t)(ig > 255 ? 255 : ig);
            float r = d * 16;
            e->rho[i] = (int16_t)(r > 32000 ? 32000 : r < -32000 ? -32000 : r);
        }
    }
}

/* Waves: the distance above or below the band of the time, and where across. */
static void build_waves(eco_t *e)
{
    for (int y = 0; y < FC_SH; y++) {
        float d = fabsf(y + 0.5f - CY) - BOX_H;
        for (int x = 0; x < FC_SW; x++) {
            int i = y * FC_SW + x;
            e->rho[i] = (int16_t)(d * 16);
            e->par[i] = (uint16_t)(x * NPAR / FC_SW);
            e->invg[i] = 64;
        }
    }
}

/* Rays: evenly along a rounded rectangle just outside the box, each pointing
 * straight out of it, and the band it shows: the bass at the bottom, the
 * treble at the top, the same on both sides. */
static void build_rays(eco_t *e)
{
    const float R = RAD + 5.0f;
    const float cx = BOX_W - RAD, cy = BOX_H * SY - RAD;
    const float arc = FC_PI / 2 * R;
    /* the perimeter from the top middle, clockwise, in eight pieces */
    const float seg[8] = { cx, arc, 2 * cy, arc, 2 * cx, arc, 2 * cy, arc };
    float per = cx;                         /* the last piece back to the middle */
    for (int i = 0; i < 8; i++) {
        per += seg[i];
    }
    int n = e->cfg.lines * 8;
    if (n > MAXRAYS) {
        n = MAXRAYS;
    }
    e->nrays = n;
    for (int j = 0; j < n; j++) {
        float u = (j + 0.5f) / n * per, X, Y, nx, ny;
        float a;
        if (u < cx) {                                   /* top, right half */
            X = u; Y = -(cy + R); nx = 0; ny = -1;
        } else if ((u -= cx) < arc) {                   /* top right corner */
            a = FC_PI / 2 - u / R;
            X = cx + R * cosf(a); Y = -(cy + R * sinf(a)); nx = cosf(a); ny = -sinf(a);
        } else if ((u -= arc) < 2 * cy) {               /* right side */
            X = cx + R; Y = -cy + u; nx = 1; ny = 0;
        } else if ((u -= 2 * cy) < arc) {               /* bottom right */
            a = u / R;
            X = cx + R * cosf(a); Y = cy + R * sinf(a); nx = cosf(a); ny = sinf(a);
        } else if ((u -= arc) < 2 * cx) {               /* bottom */
            X = cx - u; Y = cy + R; nx = 0; ny = 1;
        } else if ((u -= 2 * cx) < arc) {               /* bottom left */
            a = FC_PI / 2 + u / R;
            X = -cx + R * cosf(a); Y = cy + R * sinf(a); nx = cosf(a); ny = sinf(a);
        } else if ((u -= arc) < 2 * cy) {               /* left side */
            X = -cx - R; Y = cy - u; nx = -1; ny = 0;
        } else if ((u -= 2 * cy) < arc) {               /* top left */
            a = FC_PI + u / R;
            X = -cx + R * cosf(a); Y = -cy + R * sinf(a); nx = cosf(a); ny = sinf(a);
        } else {                                        /* top, left half */
            u -= arc;
            X = -cx + u; Y = -(cy + R); nx = 0; ny = -1;
        }
        /* back to the screen: the squeeze undone, the normal with it */
        float px = CX + X, py = CY + Y / SY;
        float gx = nx, gy = ny * SY, gl = sqrtf(gx * gx + gy * gy);
        gx /= gl;
        gy /= gl;
        e->rx[j] = px;
        e->ry[j] = py;
        e->rnx[j] = gx;
        e->rny[j] = gy;
        /* as long as there is room that way: little at the sides, a lot
         * above and below */
        e->rlen[j] = 26.0f + 40.0f * fabsf(gy);
        /* along the way round: the bass at the bottom middle, the treble at
         * the top middle, the same on both sides */
        float v = fabsf((j + 0.5f) / n - 0.5f) * 2;
        int b = (int)(v * (NBAND - 1) + 0.5f);
        e->rband[j] = (uint8_t)b;
    }
}

static void build_tables(eco_t *e)
{
    if (e->cfg.style == ST_RINGS) {
        build_rings(e);
    } else if (e->cfg.style == ST_WAVES) {
        build_waves(e);
    } else {
        build_rays(e);
    }
    e->built = e->cfg.style;
}

/* The profile of a line across: a solid core 'w' screen px wide (half-res
 * px here), its edge antialiased, and a faint glow round it. */
static void build_glow(eco_t *e)
{
    static const float W[3] = { 0.6f, 0.95f, 1.4f };   /* half the core, half-px */
    float hw = W[e->cfg.thick];
    for (int i = 0; i < GLOW_N; i++) {
        float d = i / 16.0f;
        float core = hw + 0.5f - d;
        core = core > 1 ? 1 : core < 0 ? 0 : core;
        float halo = 0.28f * expf(-(d - hw) / 1.1f);
        if (d < hw) {
            halo = 0.28f;
        }
        float v = core > halo ? core : halo;
        e->glow[i] = (uint8_t)(v * 255);
    }
}

/* -------------------------------------------------------------------------- */
/* Hearing                                                                    */
/* -------------------------------------------------------------------------- */

static void fft_init(eco_t *e)
{
    for (int i = 0; i < FFT_N; i++) {
        e->win[i] = 0.5f - 0.5f * cosf(2 * FC_PI * i / (FFT_N - 1));
        int r = 0;
        for (int b = 0; b < 8; b++) {
            if (i & (1 << b)) {
                r |= 1 << (7 - b);
            }
        }
        e->brev[i] = (uint8_t)r;
    }
    for (int i = 0; i < FFT_N / 2; i++) {
        e->tw_c[i] = cosf(2 * FC_PI * i / FFT_N);
        e->tw_s[i] = -sinf(2 * FC_PI * i / FFT_N);
    }
}

static void fft(eco_t *e)
{
    float *re = e->fre, *im = e->fim;
    for (int i = 0; i < FFT_N; i++) {
        int j = e->brev[i];
        if (j > i) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        int half = len >> 1, step = FFT_N / len;
        for (int i = 0; i < FFT_N; i += len) {
            for (int j = 0; j < half; j++) {
                float c = e->tw_c[j * step], s = e->tw_s[j * step];
                int a = i + j, b = a + half;
                float xr = re[b] * c - im[b] * s;
                float xi = re[b] * s + im[b] * c;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
            }
        }
    }
}

/* The sensitivity: where 0 and 1 are, in dBFS of the RMS. */
static void sens_range(int sens, float *lo, float *span)
{
    static const float LO[3] = { -50.0f, -60.0f, -68.0f };
    *lo = LO[sens];
    *span = 40.0f;
}

static bool audio_busy(eco_t *e)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - e->busy_ms >= 500) {
        e->busy_ms = now;
        aos_player_status_t st;
        e->busy = (aos_hal_player_status(&st) && st.state == AOS_PLAYER_PLAYING) ||
                  aos_hal_spk_is_open();
    }
    return e->busy;
}

static bool want_mic(eco_t *e);

/* Under the launcher or the control centre the face gets neither frame()
 * nor refresh(): this is what notices, four times a second, and it exists
 * only while the microphone is open. */
static void mic_set(eco_t *e, bool on);

static void guard_cb(lv_timer_t *t)
{
    eco_t *e = lv_timer_get_user_data(t);
    if (!want_mic(e)) {
        mic_set(e, false);
    }
}

static void mic_set(eco_t *e, bool on)
{
    if (on == e->mic_on) {
        return;
    }
    if (on) {
        if (!aos_hal_mic_open(AOS_MIC_RATE_HZ)) {
            return;
        }
        e->mic_on = true;
        e->mic_ms = (uint32_t)aos_hal_uptime_ms();
        e->guard = lv_timer_create(guard_cb, 250, e);
    } else {
        aos_hal_mic_close();
        e->mic_on = false;
        if (e->guard) {
            lv_timer_delete(e->guard);
            e->guard = NULL;
        }
    }
#ifdef AOS_SIM_BUILTIN
    printf("[eco] microphone %s at %u ms\n", on ? "open" : "closed", (unsigned)aos_hal_uptime_ms());
#endif
}

/* Whether to listen now. On the watch: lit, the face on the screen and
 * nothing over it. A toast or a notification over it keeps it deaf a while
 * longer: the alarm rings with beeps under its toast, and the codec drops a
 * beep while the microphone holds it. The simulator always has its dimming
 * veil in the top layer, so there only the notification is asked. */
static bool want_mic(eco_t *e)
{
    if (e->k.aod || !aos_watchface_live() || aos_watchface_picker_visible()) {
        return false;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
#ifdef AOS_SIM_BUILTIN
    bool covered = aos_notif_ui_visible();
#else
    bool covered = !aos_watchface_can_blit();
#endif
    if (covered) {
        e->hold_until = now + HOLD_MS;
        return false;
    }
    if ((int32_t)(e->hold_until - now) > 0) {
        return false;
    }
    return !audio_busy(e);
}

/* Drains what the microphone has and turns it into the level and the bands. */
static void listen(eco_t *e)
{
    float lvl_t = 0;
    float band_t[NBAND];
    memset(band_t, 0, sizeof(band_t));
    bool heard = false;
    float lo, span;
    sens_range(e->cfg.sens, &lo, &span);

    if (e->mic_on) {
        float sum = 0;
        int total = 0;
        for (int guard = 0; guard < 8; guard++) {
            int n = aos_hal_mic_read(e->pcm, (int)(sizeof(e->pcm) / sizeof(e->pcm[0])));
            if (n <= 0) {
                break;
            }
            for (int i = 0; i < n; i++) {
                float x = e->pcm[i];
                e->dc += (x - e->dc) * 0.002f;
                float v = x - e->dc;
                sum += v * v;
                e->tail[e->tail_w] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
                e->tail_w = (e->tail_w + 1) % FFT_N;
            }
            total += n;
        }
        bool warm = (uint32_t)aos_hal_uptime_ms() - e->mic_ms >= WARM_MS;
        if (total == 0 && warm) {
            /* no block came this frame (they are 50 ms, as the frames are):
             * the lines keep what they heard, rather than flicker to zero */
            e->hist_w = (e->hist_w + 1) % HIST;
            e->hist[e->hist_w] = e->level;
            return;
        }
        if (total > 0 && warm) {
            heard = true;
            float rms = sqrtf(sum / total);
            float db = 20.0f * log10f(rms / 32768.0f + 1e-7f);
            lvl_t = (db - lo) / span;

            for (int i = 0; i < FFT_N; i++) {
                e->fre[i] = e->tail[(e->tail_w + i) % FFT_N] * e->win[i];
                e->fim[i] = 0;
            }
            fft(e);
            /* 16 bands, log spaced from bin 2 (125 Hz) to bin 128 (8 kHz);
             * a power per bin comparable with the RMS (white noise gives the
             * same dB in every band), tilted up by ~3 dB an octave, since
             * the treble of a room is always weaker than its bass */
            const float norm = 1.0f / (FFT_N * 0.375f * 32768.0f * 32768.0f);
            for (int b = 0; b < NBAND; b++) {
                int k0 = (int)(2.0f * powf(64.0f, (float)b / NBAND));
                int k1 = (int)(2.0f * powf(64.0f, (float)(b + 1) / NBAND));
                if (k1 <= k0) k1 = k0 + 1;
                if (k1 > FFT_N / 2) k1 = FFT_N / 2;
                float p = 0;
                for (int k = k0; k < k1; k++) {
                    p += e->fre[k] * e->fre[k] + e->fim[k] * e->fim[k];
                }
                p = p / (k1 - k0) * norm;
                float bdb = 10.0f * log10f(p + 1e-14f) + 1.1f * b;
                band_t[b] = (bdb - lo) / span;
            }
        }
    }

    lvl_t = lvl_t < 0 ? 0 : lvl_t > 1 ? 1 : lvl_t;
    /* quick to rise, slower to fall: a clap is seen, and lingers a little */
    e->level += (lvl_t - e->level) * (lvl_t > e->level ? 0.55f : (heard ? 0.16f : 0.08f));
    for (int b = 0; b < NBAND; b++) {
        float v = band_t[b] < 0 ? 0 : band_t[b] > 2 ? 2 : band_t[b];
        e->band[b] += (v - e->band[b]) * (v > e->band[b] ? 0.6f : (heard ? 0.2f : 0.08f));
    }
    e->hist_w = (e->hist_w + 1) % HIST;
    e->hist[e->hist_w] = e->level;
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static uint32_t mix_rgb(uint32_t a, uint32_t b, float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    uint32_t r = (uint32_t)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
    uint32_t g = (uint32_t)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
    uint32_t bl = (uint32_t)((a & 255) * (1 - t) + (b & 255) * t);
    return (r << 16) | (g << 8) | bl;
}

static float band_avg(const eco_t *e, int b0, int b1)
{
    float s = 0;
    for (int b = b0; b <= b1; b++) {
        s += e->band[b];
    }
    return s / (b1 - b0 + 1);
}

/* Each line's place, colour and shape for this frame. 'still': dimmed, the
 * lines as they are with no sound, faint. */
static void lines_prepare(eco_t *e, bool still)
{
    const cfg_t *c = &e->cfg;
    int n = c->lines;
    float d0, d1;
    if (c->style == ST_RINGS) {
        d0 = 5.0f;
        d1 = (CX - 4) - BOX_W;                  /* the outer one at the sides */
    } else {
        d0 = 6.0f;
        d1 = (CY - 24) - BOX_H;                 /* room for the outer one's peaks */
    }
    float gap = (d1 - d0) / (n - 1);
    float amax = gap * (c->style == ST_WAVES ? 2.0f : 1.0f);
    if (amax > 14) amax = 14;

    /* the bass bends them in big lobes, the middle in medium ones, the
     * treble in fine ripples */
    float wl = 0.35f + band_avg(e, 0, 4);
    float wm = 0.20f + band_avg(e, 5, 10);
    float wh = 0.08f + band_avg(e, 11, 15);
    float wsum = wl + wm + wh;
    wl /= wsum; wm /= wsum; wh /= wsum;
    static const int M_RING[3] = { 3, 7, 13 };
    static const int M_WAVE[3] = { 3, 5, 8 };
    const int *m = c->style == ST_RINGS ? M_RING : M_WAVE;

    e->rmin = 32767;
    e->rmax = -32768;
    for (int k = 0; k < n; k++) {
        float lk = e->hist[(e->hist_w - k * ECHO_STEP + HIST * 4) % HIST];
        float breath = 0.5f + 0.5f * sinf(e->t * 0.9f - k * 0.6f);
        float amp = still ? 0 : 0.5f + 0.5f * breath + lk * amax;
        float bright = still ? 0.16f : 0.38f + 0.62f * lk;
        uint32_t col = mix_rgb(c->c1, c->c2, n > 1 ? (float)k / (n - 1) : 0);
        e->lr[k] = (uint8_t)(((col >> 16) & 255) * bright);
        e->lg[k] = (uint8_t)(((col >> 8) & 255) * bright);
        e->lb[k] = (uint8_t)((col & 255) * bright);
        e->base[k] = (int32_t)((d0 + gap * k) * 16);
        float a16 = amp * 16;
        float p0 = e->ph[0] + k * 0.55f, p1 = e->ph[1] - k * 0.8f, p2 = e->ph[2] + k * 1.3f;
        for (int s = 0; s < NPAR; s++) {
            float th = s * (2 * FC_PI / NPAR);
            float v = wl * sinf(m[0] * th + p0) + wm * sinf(m[1] * th + p1) + wh * sinf(m[2] * th + p2);
            if (c->style == ST_WAVES) {
                float env = e->sinT[s];         /* 0 at the edges, 1 in the middle */
                v = fabsf(v) * env * env * 1.6f;    /* the peaks rise outwards */
            }
            e->off[k][s] = (int16_t)(v * a16);
        }
        /* the length of a step along the line, screen px, roughly */
        float ds = c->style == ST_RINGS
                 ? (4 * (BOX_W - RAD) + 4 * BOX_H + 2 * FC_PI * (RAD + d0 + gap * k)) / NPAR
                 : (float)FC_SW / NPAR;
        for (int s = 0; s < NPAR; s++) {
            int sa = s - 1, sb = s + 1;
            if (c->style == ST_RINGS) {             /* round: it wraps */
                sa = (sa + NPAR) % NPAR;
                sb %= NPAR;
            } else {                                /* across: it ends */
                sa = sa < 0 ? 0 : sa;
                sb = sb >= NPAR ? NPAR - 1 : sb;
            }
            float sl = (e->off[k][sb] - e->off[k][sa]) / 16.0f / (2 * ds);
            e->slope[k][s] = (uint8_t)(255.0f / sqrtf(1 + sl * sl));
        }
        int32_t reach = (int32_t)(a16 * 1.7f) + GLOW_N * 2;
        if (e->base[k] - reach < e->rmin) e->rmin = e->base[k] - reach;
        if (e->base[k] + reach > e->rmax) e->rmax = e->base[k] + reach;
    }
}

/* Rings and waves: every pixel asks the lines near it how far it is. */
static void draw_field(eco_t *e)
{
    uint16_t *out = e->k.work;
    const int n = e->cfg.lines;
    const int16_t *rho = e->rho;
    const uint16_t *par = e->par;
    const uint8_t *invg = e->invg;
    const int32_t rmin = e->rmin, rmax = e->rmax;
    for (int i = 0; i < NPIX; i++) {
        int32_t r = rho[i];
        if (r < rmin || r > rmax) {
            out[i] = 0;
            continue;
        }
        int s = par[i];
        uint32_t g = invg[i];
        uint32_t ar = 0, ag = 0, ab = 0;
        for (int k = 0; k < n; k++) {
            int32_t d = r - e->base[k] - e->off[k][s];
            if (d < 0) d = -d;
            d = (int32_t)(((uint32_t)d * g * e->slope[k][s]) >> 14);
            if (d < GLOW_N) {
                uint32_t v = e->glow[d];
                ar += e->lr[k] * v;
                ag += e->lg[k] * v;
                ab += e->lb[k] * v;
            }
        }
        ar >>= 8; ag >>= 8; ab >>= 8;
        out[i] = fc_rgb((uint8_t)(ar > 255 ? 255 : ar), (uint8_t)(ag > 255 ? 255 : ag),
                        (uint8_t)(ab > 255 ? 255 : ab));
    }
}

static void draw_rays(eco_t *e, bool still)
{
    uint16_t *out = e->k.work;
    memset(out, 0, NPIX * sizeof(uint16_t));
    const cfg_t *c = &e->cfg;
    static const float W[3] = { 1.3f, 2.0f, 3.0f };
    float w = W[c->thick];
    /* the spectrum's shape, under the level: the loudest band reaches as far
     * as the level says, one 25 dB under it does not move */
    float mx = 0;
    for (int b = 0; b < NBAND; b++) {
        mx = e->band[b] > mx ? e->band[b] : mx;
    }
    for (int j = 0; j < e->nrays; j++) {
        float rel = 1.0f + (e->band[e->rband[j]] - mx) * 1.6f;
        rel = rel < 0 ? 0 : rel;
        float target = still ? 0 : e->level * rel;
        /* each ray its own falloff, so they settle like a meter's needles */
        e->ray[j] += (target - e->ray[j]) * (target > e->ray[j] ? 0.65f : 0.14f);
        float v = e->ray[j];
        float breath = still ? 0 : 0.5f + 0.5f * sinf(e->t * 1.1f + j * 0.45f);
        float len = 1.5f + breath * 1.5f + v * e->rlen[j];
        float bright = still ? 0.18f : 0.45f + 0.55f * v;
        uint32_t col = mix_rgb(c->c1, c->c2, v * 1.2f);
        uint16_t c16 = fc_rgb((uint8_t)(((col >> 16) & 255) * bright),
                              (uint8_t)(((col >> 8) & 255) * bright),
                              (uint8_t)((col & 255) * bright));
        float x0 = e->rx[j], y0 = e->ry[j];
        float x1 = x0 + e->rnx[j] * len, y1 = y0 + e->rny[j] * len;
        if (!still) {
            fd_line(out, x0, y0, x1, y1, w + 2.6f, c16, 55);
        }
        fd_line(out, x0, y0, x1, y1, w, c16, 255);
    }
}

static void render(eco_t *e)
{
    fk_t *k = &e->k;
    fk_bench_begin(k);
    bool aod = k->aod;
    if (aod && !e->cfg.aod_lines) {
        memset(k->work, 0, NPIX * sizeof(uint16_t));
    } else if (e->cfg.style == ST_RAYS) {
        draw_rays(e, aod);
    } else {
        lines_prepare(e, aod);
        draw_field(e);
    }
    fk_show(k);
}

static void text(eco_t *e, bool force)
{
    fk_t *k = &e->k;
    struct tm now;
    aos_hal_time_now(&now);
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now.tm_hour, now.tm_min);
    if (e->cfg.date) {
        snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);
    } else {
        date[0] = '\0';
    }
    uint16_t tc, dc;
    if (k->aod) {
        tc = fk_dim_time(fc_hex(e->cfg.c1));
        dc = fk_dim_date();
    } else {
        tc = fc_hex(e->cfg.ctime);
        dc = fc_mix(fc_hex(0xB8B8B8), fc_hex(e->cfg.c1), 70);
    }
    if (force || strcmp(hhmm, k->last_hhmm) != 0) {
        fc_mask_t old = k->fc.mask[0];
        k->fc.mask[0].a = NULL;
        snprintf(k->last_hhmm, sizeof(k->last_hhmm), "%s", hhmm);
        int ty = e->cfg.date ? TIME_Y : (TIME_Y + DATE_Y) / 2 - 8;
        fc_mask_text(&k->fc.mask[0], k->root, hhmm, aos_font_huge, TIME_SCALE,
                     FC_W / 2, ty, tc, true);
        fc_present_mask(&k->fc, &old);
        free(old.a);
        fc_present_mask(&k->fc, &k->fc.mask[0]);
    }
    if (force || strcmp(date, k->last_date) != 0) {
        fc_mask_t old = k->fc.mask[1];
        k->fc.mask[1].a = NULL;
        snprintf(k->last_date, sizeof(k->last_date), "%s", date);
        fc_mask_text(&k->fc.mask[1], k->root, date, aos_font_body, 1.0f,
                     FC_W / 2, DATE_Y, dc, true);
        fc_present_mask(&k->fc, &old);
        free(old.a);
        fc_present_mask(&k->fc, &k->fc.mask[1]);
    }
}

/* A new configuration: the tables if the style changed, the glow, the text. */
static void apply_cfg(eco_t *e)
{
    if (e->built != e->cfg.style || e->cfg.style == ST_RAYS) {
        build_tables(e);
    }
    build_glow(e);
    text(e, true);
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    eco_t *e = ctx;
    if (!e || e->k.aod) {
        return;
    }
    mic_set(e, want_mic(e));
    listen(e);
    float dt = LV_MIN(dt_ms, 2 * STEP_MS) / 1000.0f;
    e->t += dt;
    /* the lines turn slowly by themselves, faster with sound */
    float sp = 0.35f + 2.2f * e->level;
    e->ph[0] += dt * 0.7f * sp;
    e->ph[1] -= dt * 1.1f * sp;
    e->ph[2] += dt * 1.9f * sp;
    render(e);
}

static void *create(lv_obj_t *root)
{
    eco_t *e = lv_malloc_zeroed(sizeof(eco_t));
    if (!e) {
        return NULL;
    }
    /* 206 KB of tables, PSRAM (malloc of more than 1 KB goes there) */
    e->rho = malloc(NPIX * sizeof(int16_t));
    e->par = malloc(NPIX * sizeof(uint16_t));
    e->invg = malloc(NPIX);
    if (!e->rho || !e->par || !e->invg || !fk_init(&e->k, root, "eco")) {
        free(e->rho);
        free(e->par);
        free(e->invg);
        lv_free(e);
        return NULL;
    }
    e->built = -1;
    for (int i = 0; i < NPAR; i++) {
        e->sinT[i] = sinf(i * FC_PI / NPAR);    /* half a sine: 0..1..0 */
    }
    fft_init(e);
    e->t = (float)(aos_hal_uptime_ms() % 100000) / 1000.0f;
    e->ph[0] = e->t * 0.3f;
    e->ph[1] = e->t * 0.5f;
    cfg_load(e);
    e->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    apply_cfg(e);
    render(e);
    return e;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    eco_t *e = ctx;
    if (!e) {
        return;
    }
    /* under the launcher or the control centre there are no frames: the
     * microphone is closed here */
    if (e->mic_on && !aos_watchface_live()) {
        mic_set(e, false);
    }
    if (!e->k.aod) {
        uint32_t up = (uint32_t)aos_hal_uptime_ms();
        if (up - e->cfg_ms > 10000) {
            e->cfg_ms = up;
            if (cfg_load(e)) {
                apply_cfg(e);
            }
        }
    }
    text(e, false);
}

static void set_aod(void *ctx, bool aod)
{
    eco_t *e = ctx;
    if (!e || e->k.aod == aod) {
        return;
    }
    e->k.aod = aod;
    if (aod) {
        mic_set(e, false);
        e->level = 0;
        memset(e->hist, 0, sizeof(e->hist));
        memset(e->band, 0, sizeof(e->band));
        memset(e->ray, 0, sizeof(e->ray));
    } else {
        e->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        if (cfg_load(e)) {
            apply_cfg(e);
            render(e);
            return;
        }
    }
    text(e, true);
    render(e);
}

static void destroy(void *ctx)
{
    eco_t *e = ctx;
    if (!e) {
        return;
    }
    mic_set(e, false);
    fk_deinit(&e->k);
    free(e->rho);
    free(e->par);
    free(e->invg);
    lv_free(e);
}

static bool eco_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Eco");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = STEP_MS;
    return true;
}

AOS_FACE_ENTRY(eco_get);
