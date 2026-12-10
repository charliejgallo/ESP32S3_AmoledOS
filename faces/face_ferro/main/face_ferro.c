/*
 * AmoledOS - Ferrofluid: a drop of magnetic liquid behind the time.
 *
 * A black, glossy drop. It slides towards wherever "down" is and sags into a
 * teardrop there, lagging on a spring, so a turn of the wrist makes it wobble;
 * the light it reflects stays where the room's is, so the highlights slide
 * over it as the watch tilts. With sound it grows spikes, the way ferrofluid
 * does over a magnet: each one beats with the level and with its own band of
 * the sound (the bass at the bottom, the treble at the top). Silent and still,
 * it is a smooth drop and nothing is drawn.
 *
 * The microphone is open only while the face is what the screen shows, lit,
 * and nothing is over it, and never while the music player or the streaming
 * speaker is playing (the same codec): all of that is Eco's (face_eco.c), and
 * so is the hearing, an RMS level and 16 bands from a 256-sample FFT.
 * Dimmed it is only the time, grey: no drop, no microphone, no frames.
 *
 * How it draws cheaply: the drop is a shape in polar coordinates round its
 * centre, its radius at 512 angles worked out each frame (the sag, the spikes)
 * together with the light each angle's slope catches. A table made once gives
 * every pixel of a quarter of the scene its distance and angle from a centre
 * (the other three quarters are its mirror), so a pixel is a lookup, a compare
 * and a few multiplications: no sqrtf, no atan2f. Only the rows the drop is in
 * now or was in last frame are drawn and presented, and a frame whose shape,
 * place and light are the same as the last one's draws nothing at all.
 *
 * Settings: face_ferro.cfg beside the face, key=value lines written by its
 * page in the portal (brillo, forma, sensibilidad, fecha, fluida). Read when
 * the face is made, when the screen lights, and every 10 s while it is lit.
 * A tap only wakes the watch: the face takes no touch.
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

#define FACE_ID     "face.ferro"
#define CFG_FILE    "face_ferro.cfg"
#define STEP_MS     83              /* 12 frames a second: the battery's */
#define STEP_FLUID  50              /* 20, when the page asks for "more fluid" */

#define NA          512             /* angles round the drop */
#define QN          104             /* the quarter table, half-res px each way */
#define NBAND       16
#define FFT_N       256
#define MAXSPK      24
#define SPK_P       1.6f            /* a spike's profile, (1 - x)^SPK_P: a cone
                                     * a little hollow, like the real ones */

/* Where the drop rests, half-resolution px: under the time, a little below
 * the screen's middle so the date sits on it too. */
#define CX0         92
#define CY0         114
#define OFF_X       24.0f           /* how far it slides with the tilt */
#define OFF_Y       22.0f

#define TIME_Y      210             /* full resolution */
#define DATE_Y      268
#define TIME_SCALE  1.5f

#define HOLD_MS     10000           /* deaf this long after a toast or a
                                     * notification (face_eco.c says why) */
#define WARM_MS     300             /* the first samples: the tap that woke it */

enum { SH_HEDGEHOG = 0, SH_CROWN, SH_DROP };

/* The three shapes: how many spikes, how wide (of the space between two),
 * how tall at full sound (half-res px), and the drop's radius. The drop
 * has no spikes: the sound makes its edge ripple instead. */
static const struct {
    int   n;
    float w, h, r0;
} SHAPE[3] = {
    { 18, 0.50f, 26.0f, 48.0f },
    { 10, 0.50f, 34.0f, 44.0f },
    {  0, 0.00f, 10.0f, 54.0f },
};

typedef struct {
    uint32_t glow;                  /* the colour of the shine */
    int      shape;
    int      sens;                  /* 0 low, 1 medium, 2 high */
    bool     date;
    bool     fluid;                 /* 20 frames a second instead of 12 */
} cfg_t;

typedef struct {
    fk_t      k;
    cfg_t     cfg;
    uint32_t  cfg_ms;
    char      cfg_sig[192];         /* the file as last read */

    /* per pixel of a quarter of the scene, PSRAM: its distance from a
     * centre at a pixel corner, 1/16 px (low 16 bits), and its angle from
     * the horizontal, 0..NA/4 (high 16) */
    uint32_t *quad;
    float     cosA[NA], sinA[NA];

    /* the drop this frame, per angle. The body is the drop without its
     * spikes; a spike stands on it, out to the whole radius. */
    float     rbf[NA], rf[NA];      /* the body's radius and the whole, px */
    int32_t   rb[NA], rq[NA];       /* ... 1/16 px */
    uint32_t  invb[NA];             /* 2^24 / rb: a distance to 0..255 of it */
    uint32_t  invh[NA];             /* 2^24 / the spike's height on its axis */
    int16_t   xs[NA];               /* where across its spike, -255..255 */
    uint8_t   aa[NA];               /* the edge's steepness: 256 / sqrt(1 + slope^2) */
    uint8_t   rimw[NA];             /* the body's rim there: none under a spike */
    int16_t   a1[NA], a2[NA];       /* the two lights' in-plane part on the body, Q8 */
    int16_t   t1[NA], r1[NA];       /* ... along the edge and outwards, for spikes */
    int16_t   t2[NA], r2[NA];
    /* by how far out (0..255 of the radius): the surface's slope, sin and
     * cos of it, Q8; and the colours' rim */
    uint8_t   s_u[256], c_u[256], rim[256];
    /* a spike: by how far up it (0..255 of its height), how wide it still is
     * (1 - sqrt), and 1/that; and by how far across it, its normal's
     * part straight out, and its rim */
    uint8_t   sp_w[256];
    uint16_t  sp_iw[256];
    uint8_t   sp_z[256], sp_rim[256], sp_glint[256], sp_soft[256];
    /* by how much a normal faces a light (0..255): the highlights */
    uint8_t   sharp[256], soft[256];
    int16_t   l1z, l2z;             /* the lights' part straight out, Q8 */
    uint8_t   gr, gg, gb;           /* the shine's colour */
    uint8_t   hr, hg, hb;           /* the sharp highlight's: nearly white */

    int16_t   cx, cy;               /* the centre drawn, half-res px */
    int16_t   bx0, by0, bx1, by1;   /* the box drawn in last frame */
    uint32_t  sig;                  /* what last frame drew */
    bool      full;                 /* present every row next time */
    bool      force;                /* draw next frame even if it is the same */

    /* motion */
    fc_grav_t grav;
    float     gux, guy;             /* the gravity used: moved only past a
                                     * dead band, so a still watch is still */
    float     px, py, vx, vy;       /* the centre's offset, px, px/s */
    float     dx, dy, dvx, dvy;     /* the sag: a vector, its length the
                                     * stretch, on a spring of its own */
    float     shx, shy;             /* the centre as drawn, before rounding */
    float     lx, ly;               /* the light's tilt as drawn */
    float     last_mag;
    float     spin;                 /* the spikes' turn, of the space between two */
    uint32_t  seed;

    /* the spikes */
    float     sh[MAXSPK];           /* each one's height, 0..1 */
    float     lob[3], lph[3];       /* the drop's ripples: weights, phases */

    /* the microphone (face_eco.c) */
    bool      mic_on;
    uint32_t  mic_ms;
    lv_timer_t *guard;
    uint32_t  hold_until;
    uint32_t  busy_ms;
    bool      busy;
    int16_t   pcm[1024];
    int16_t   tail[FFT_N];
    int       tail_w;
    float     dc;
    float     level;                /* 0..1, smoothed */
    float     band[NBAND];          /* 0..2 by the sensitivity */
    float     k_up, k_down, kb_up, kb_down;
    float     fre[FFT_N], fim[FFT_N];
    float     win[FFT_N], tw_c[FFT_N / 2], tw_s[FFT_N / 2];
    uint8_t   brev[FFT_N];
} ferro_t;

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
    c->glow = 0x3AA8FF;
    c->shape = SH_HEDGEHOG;
    c->sens = 1;
    c->date = true;
    c->fluid = false;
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
static bool cfg_load(ferro_t *f)
{
    char path[128], txt[192];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *fp = fopen(path, "r");
    if (fp) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, fp);
        fclose(fp);
        txt[got] = '\0';
    }
    if (f->cfg_sig[0] && strcmp(txt[0] ? txt : "-", f->cfg_sig) == 0) {
        return false;
    }
    snprintf(f->cfg_sig, sizeof(f->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &f->cfg;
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
            if (strcmp(k, "brillo") == 0) {
                parse_hex(v, &c->glow);
            } else if (strcmp(k, "forma") == 0) {
                c->shape = strcmp(v, "corona") == 0 ? SH_CROWN
                         : strcmp(v, "gota") == 0 ? SH_DROP : SH_HEDGEHOG;
            } else if (strcmp(k, "sensibilidad") == 0) {
                c->sens = strcmp(v, "baja") == 0 ? 0 : strcmp(v, "alta") == 0 ? 2 : 1;
            } else if (strcmp(k, "fecha") == 0) {
                c->date = atoi(v) != 0;
            } else if (strcmp(k, "fluida") == 0) {
                c->fluid = atoi(v) != 0;
            }
        }
        line = next;
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* Tables                                                                     */
/* -------------------------------------------------------------------------- */

/* Each pixel of the bottom right quarter, from a centre at a pixel corner:
 * pixel (i, j) is at (i + 0.5, j + 0.5) from it. */
static void build_quad(ferro_t *f)
{
    for (int j = 0; j < QN; j++) {
        float y = j + 0.5f;
        for (int i = 0; i < QN; i++) {
            float x = i + 0.5f;
            float d = sqrtf(x * x + y * y) * 16.0f;
            int a = (int)(atan2f(y, x) / (FC_PI / 2) * (NA / 4) + 0.5f);
            a = a < 0 ? 0 : a > NA / 4 ? NA / 4 : a;
            uint32_t dq = (uint32_t)(d > 65535 ? 65535 : d);
            f->quad[j * QN + i] = dq | ((uint32_t)a << 16);
        }
    }
    for (int t = 0; t < NA; t++) {
        f->cosA[t] = cosf(t * 2 * FC_PI / NA);
        f->sinA[t] = sinf(t * 2 * FC_PI / NA);
    }
}

/* The surface across the drop, by how far out (0..1 of the radius): flat on
 * top like a puddle, falling away steeply at the edge. And the highlights:
 * the sharp one is the light's own reflection, the soft one the sheen round
 * it. */
static void build_luts(ferro_t *f)
{
    for (int i = 0; i < 256; i++) {
        float u = i / 255.0f;
        float s = powf(u, 2.4f);
        s = s > 0.995f ? 0.995f : s;
        f->s_u[i] = (uint8_t)(s * 255);
        f->c_u[i] = (uint8_t)(sqrtf(1 - s * s) * 255);
        /* the rim: only the glancing edge reflects */
        f->rim[i] = (uint8_t)(powf(u, 16.0f) * 150);
        float d = i / 255.0f;
        f->sharp[i] = (uint8_t)(powf(d, 40.0f) * 255);
        f->soft[i] = (uint8_t)(powf(d, 9.0f) * 255);
        /* a spike narrows like the profile it is made of, (1 - x)^SPK_P */
        float wd = 1.0f - powf(u, 1.0f / SPK_P);
        f->sp_w[i] = (uint8_t)(wd * 255);
        f->sp_iw[i] = (uint16_t)(wd > 1.0f / 64 ? 256.0f / wd : 256.0f * 64);
        f->sp_z[i] = (uint8_t)(sqrtf(1 - u * u) * 255);
        f->sp_rim[i] = (uint8_t)(powf(u, 5.0f) * 170);
        /* the streak of light along a spike's lit side */
        float gq = (u - 0.42f) / 0.13f;
        f->sp_glint[i] = (uint8_t)(expf(-gq * gq) * 255);
        f->sp_soft[i] = (uint8_t)(powf(d, 4.0f) * 255);
    }
}

static void build_colors(ferro_t *f)
{
    uint32_t c = f->cfg.glow;
    f->gr = (uint8_t)(c >> 16);
    f->gg = (uint8_t)(c >> 8);
    f->gb = (uint8_t)c;
    /* the sharp highlight: white with a touch of the colour */
    f->hr = (uint8_t)(255 - (255 - f->gr) / 5);
    f->hg = (uint8_t)(255 - (255 - f->gg) / 5);
    f->hb = (uint8_t)(255 - (255 - f->gb) / 5);
}

/* -------------------------------------------------------------------------- */
/* Hearing (face_eco.c)                                                       */
/* -------------------------------------------------------------------------- */

static void fft_init(ferro_t *f)
{
    for (int i = 0; i < FFT_N; i++) {
        f->win[i] = 0.5f - 0.5f * cosf(2 * FC_PI * i / (FFT_N - 1));
        int r = 0;
        for (int b = 0; b < 8; b++) {
            if (i & (1 << b)) {
                r |= 1 << (7 - b);
            }
        }
        f->brev[i] = (uint8_t)r;
    }
    for (int i = 0; i < FFT_N / 2; i++) {
        f->tw_c[i] = cosf(2 * FC_PI * i / FFT_N);
        f->tw_s[i] = -sinf(2 * FC_PI * i / FFT_N);
    }
}

static void fft(ferro_t *f)
{
    float *re = f->fre, *im = f->fim;
    for (int i = 0; i < FFT_N; i++) {
        int j = f->brev[i];
        if (j > i) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        int half = len >> 1, step = FFT_N / len;
        for (int i = 0; i < FFT_N; i += len) {
            for (int j = 0; j < half; j++) {
                float c = f->tw_c[j * step], s = f->tw_s[j * step];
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

/* The sensitivity: where 0 is, in dBFS of the RMS; 1 is 40 dB above. */
static float sens_floor(int sens)
{
    static const float LO[3] = { -50.0f, -60.0f, -68.0f };
    return LO[sens];
}

static bool audio_busy(ferro_t *f)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - f->busy_ms >= 500) {
        f->busy_ms = now;
        aos_player_status_t st;
        f->busy = (aos_hal_player_status(&st) && st.state == AOS_PLAYER_PLAYING) ||
                  aos_hal_spk_is_open();
    }
    return f->busy;
}

static bool want_mic(ferro_t *f);
static void mic_set(ferro_t *f, bool on);

/* Under the launcher or the control centre the face gets neither frame()
 * nor refresh(): this notices, four times a second, and exists only while
 * the microphone is open. */
static void guard_cb(lv_timer_t *t)
{
    ferro_t *f = lv_timer_get_user_data(t);
    if (!want_mic(f)) {
        mic_set(f, false);
    }
}

static void mic_set(ferro_t *f, bool on)
{
    if (on == f->mic_on) {
        return;
    }
    if (on) {
        if (!aos_hal_mic_open(AOS_MIC_RATE_HZ)) {
            return;
        }
        f->mic_on = true;
        f->mic_ms = (uint32_t)aos_hal_uptime_ms();
        f->guard = lv_timer_create(guard_cb, 250, f);
    } else {
        aos_hal_mic_close();
        f->mic_on = false;
        if (f->guard) {
            lv_timer_delete(f->guard);
            f->guard = NULL;
        }
    }
#ifdef AOS_SIM_BUILTIN
    printf("[ferro] microphone %s at %u ms\n", on ? "open" : "closed", (unsigned)aos_hal_uptime_ms());
#endif
}

/* Whether to listen now: lit, the face on the screen, nothing over it, and
 * nothing over it for HOLD_MS (an alarm rings with beeps under its toast,
 * and the codec drops a beep while the microphone holds it). The simulator
 * always has its dimming veil in the top layer, so there only the
 * notification is asked. */
static bool want_mic(ferro_t *f)
{
    if (f->k.aod || !aos_watchface_live() || aos_watchface_picker_visible()) {
        return false;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
#ifdef AOS_SIM_BUILTIN
    bool covered = aos_notif_ui_visible();
#else
    bool covered = !aos_watchface_can_blit();
#endif
    if (covered) {
        f->hold_until = now + HOLD_MS;
        return false;
    }
    if ((int32_t)(f->hold_until - now) > 0) {
        return false;
    }
    return !audio_busy(f);
}

/* How much of the way a smoothing that went 'c' of it in 50 ms goes in
 * 'dt' ms: it answers the sound as fast at 12 frames a second as at 20. */
static float ease(float c, uint32_t dt)
{
    return 1.0f - powf(1.0f - c, dt / 50.0f);
}

static void listen(ferro_t *f, uint32_t dt_ms)
{
    float lvl_t = 0;
    float band_t[NBAND];
    memset(band_t, 0, sizeof(band_t));
    bool heard = false;
    const float lo = sens_floor(f->cfg.sens), span = 40.0f;

    if (f->mic_on) {
        float sum = 0;
        int total = 0;
        for (int guard = 0; guard < 8; guard++) {
            int n = aos_hal_mic_read(f->pcm, (int)(sizeof(f->pcm) / sizeof(f->pcm[0])));
            if (n <= 0) {
                break;
            }
            for (int i = 0; i < n; i++) {
                float x = f->pcm[i];
                f->dc += (x - f->dc) * 0.002f;
                float v = x - f->dc;
                sum += v * v;
                f->tail[f->tail_w] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
                f->tail_w = (f->tail_w + 1) % FFT_N;
            }
            total += n;
        }
        bool warm = (uint32_t)aos_hal_uptime_ms() - f->mic_ms >= WARM_MS;
        if (total == 0 && warm) {
            /* no block this frame (they are 50 ms): keep what was heard */
            return;
        }
        if (total > 0 && warm) {
            heard = true;
            float rms = sqrtf(sum / total);
            float db = 20.0f * log10f(rms / 32768.0f + 1e-7f);
            lvl_t = (db - lo) / span;

            for (int i = 0; i < FFT_N; i++) {
                f->fre[i] = f->tail[(f->tail_w + i) % FFT_N] * f->win[i];
                f->fim[i] = 0;
            }
            fft(f);
            /* 16 bands, log spaced from 125 Hz to 8 kHz, tilted up ~3 dB an
             * octave (face_eco.c) */
            const float norm = 1.0f / (FFT_N * 0.375f * 32768.0f * 32768.0f);
            for (int b = 0; b < NBAND; b++) {
                int k0 = (int)(2.0f * powf(64.0f, (float)b / NBAND));
                int k1 = (int)(2.0f * powf(64.0f, (float)(b + 1) / NBAND));
                if (k1 <= k0) k1 = k0 + 1;
                if (k1 > FFT_N / 2) k1 = FFT_N / 2;
                float p = 0;
                for (int k = k0; k < k1; k++) {
                    p += f->fre[k] * f->fre[k] + f->fim[k] * f->fim[k];
                }
                p = p / (k1 - k0) * norm;
                float bdb = 10.0f * log10f(p + 1e-14f) + 1.1f * b;
                band_t[b] = (bdb - lo) / span;
            }
        }
    }

    lvl_t = lvl_t < 0 ? 0 : lvl_t > 1 ? 1 : lvl_t;
    float down = heard ? f->k_down : ease(0.08f, dt_ms);
    f->level += (lvl_t - f->level) * (lvl_t > f->level ? f->k_up : down);
    if (f->level < 0.004f) {
        f->level = 0;
    }
    for (int b = 0; b < NBAND; b++) {
        float v = band_t[b] < 0 ? 0 : band_t[b] > 2 ? 2 : band_t[b];
        f->band[b] += (v - f->band[b]) * (v > f->band[b] ? f->kb_up : (heard ? f->kb_down : down));
    }
}

/* -------------------------------------------------------------------------- */
/* Motion                                                                     */
/* -------------------------------------------------------------------------- */

/* The drop slides towards "down" on a spring and sags into a teardrop that
 * way, on a stiffer spring of its own, so it wobbles when the watch turns. A
 * shake kicks the wobble. Flat on a table it sits round in the middle. */
static void physics(ferro_t *f, float dt)
{
    float rx, ry, rz;
    if (!aos_watchface_gravity(&rx, &ry, &rz)) {
        rx = 0; ry = 1; rz = 0;
    }
    float mag = sqrtf(rx * rx + ry * ry + rz * rz);
    fc_grav_update(&f->grav, 0.35f);
    /* a dead band: the IMU's noise would keep a still drop trembling, and
     * a trembling drop is drawn every frame */
    if (fabsf(f->grav.x - f->gux) > 0.025f || fabsf(f->grav.y - f->guy) > 0.025f) {
        f->gux = f->grav.x;
        f->guy = f->grav.y;
    }
    float jolt = fabsf(mag - f->last_mag);
    f->last_mag = mag;
    if (jolt > 0.15f) {
        f->dvx += (fc_randf(&f->seed) - 0.5f) * jolt * 4.0f;
        f->dvy += (fc_randf(&f->seed) - 0.5f) * jolt * 4.0f;
    }

    float tx = f->gux * OFF_X, ty = f->guy * OFF_Y;
    float sx = f->gux * 0.20f, sy = f->guy * 0.20f;
    /* two half steps: the springs are stiff for 12 frames a second */
    float h = dt * 0.5f;
    for (int i = 0; i < 2; i++) {
        float ax = 26.0f * (tx - f->px) - 5.0f * f->vx;
        float ay = 26.0f * (ty - f->py) - 5.0f * f->vy;
        f->vx += ax * h;
        f->vy += ay * h;
        f->px += f->vx * h;
        f->py += f->vy * h;
        /* the sag lags: what pushes the centre stretches it the other way */
        float bx = 90.0f * (sx - ax * 0.0035f - f->dx) - 6.0f * f->dvx;
        float by = 90.0f * (sy - ay * 0.0035f - f->dy) - 6.0f * f->dvy;
        f->dvx += bx * h;
        f->dvy += by * h;
        f->dx += f->dvx * h;
        f->dy += f->dvy * h;
    }
    float m = sqrtf(f->dx * f->dx + f->dy * f->dy);
    if (m > 0.38f) {
        f->dx *= 0.38f / m;
        f->dy *= 0.38f / m;
    }
    /* settled: stop it exactly, so the next frames are the same */
    if (fabsf(tx - f->px) < 0.05f && fabsf(ty - f->py) < 0.05f &&
        fabsf(f->vx) < 0.05f && fabsf(f->vy) < 0.05f) {
        f->px = tx; f->py = ty; f->vx = f->vy = 0;
    }
    if (fabsf(sx - f->dx) < 0.002f && fabsf(sy - f->dy) < 0.002f &&
        fabsf(f->dvx) < 0.004f && fabsf(f->dvy) < 0.004f) {
        f->dx = sx; f->dy = sy; f->dvx = f->dvy = 0;
    }
    /* rolling sideways turns the spikes a little */
    f->spin += f->vx * dt * 0.012f;
}

/* Each spike's height: the level, shaped by its band (the bass at the bottom,
 * the treble at the top, the same on both sides), and a flicker of its own,
 * quick to rise and slower to fall. */
static void spikes(ferro_t *f, uint32_t dt_ms)
{
    int n = SHAPE[f->cfg.shape].n;
    float up = ease(0.6f, dt_ms), down = ease(0.13f, dt_ms);
    if (!n) {
        /* the drop: its edge ripples in lobes, the bass big ones, the
         * treble small ones */
        float w[3] = { 0, 0, 0 };
        for (int b = 0; b < NBAND; b++) {
            w[b < 5 ? 0 : b < 11 ? 1 : 2] += f->band[b];
        }
        float sum = 0.3f + w[0] + w[1] + w[2];
        for (int i = 0; i < 3; i++) {
            float t = f->level * (0.1f + w[i]) / sum * 1.6f;
            t = t > 1 ? 1 : t;
            f->lob[i] += (t - f->lob[i]) * (t > f->lob[i] ? up : down);
            if (f->lob[i] < 0.004f) {
                f->lob[i] = 0;
            }
        }
        float sp = dt_ms / 1000.0f * (0.6f + 3.0f * f->level);
        if (f->level > 0) {
            f->lph[0] += sp * 0.9f;
            f->lph[1] -= sp * 1.4f;
            f->lph[2] += sp * 2.3f;
        }
        return;
    }
    float mx = 0;
    for (int b = 0; b < NBAND; b++) {
        mx = f->band[b] > mx ? f->band[b] : mx;
    }
    for (int i = 0; i < n; i++) {
        /* its angle, 0 at the right, going down: the bottom is a quarter */
        float a = (i - f->spin) / n;
        a -= floorf(a);
        float fromb = fabsf(a - 0.25f);
        fromb = fromb > 0.5f ? 1.0f - fromb : fromb;     /* 0 bottom .. 0.5 top */
        int b = (int)(fromb * 2 * (NBAND - 1) + 0.5f);
        float rel = 1.0f + (f->band[b] - mx) * 1.4f;
        rel = rel < 0.15f ? 0.15f : rel;
        float t = f->level * rel;
        if (t > 0) {
            t *= 0.7f + 0.3f * fc_randf(&f->seed);
        }
        t = t > 1 ? 1 : t;
        f->sh[i] += (t - f->sh[i]) * (t > f->sh[i] ? up : down);
        if (f->sh[i] < 0.004f) {
            f->sh[i] = 0;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

/* The lights: the main one up and to the left of the room, so it moves over
 * the drop as the watch tilts; a second, coloured, from the other side.
 * Rounded so that the IMU's noise does not move them. */
static void lights(ferro_t *f, float *l1x, float *l1y, float *l2x, float *l2y)
{
    float tx = f->gux, ty = f->guy;
    if (fabsf(tx - f->lx) > 0.03f || fabsf(ty - f->ly) > 0.03f) {
        f->lx = tx;
        f->ly = ty;
    }
    float x = -0.42f - 0.35f * f->lx, y = -0.52f - 0.30f * f->ly, z = 0.74f;
    float l = sqrtf(x * x + y * y + z * z);
    *l1x = x / l;
    *l1y = y / l;
    f->l1z = (int16_t)(z / l * 256);
    x = 0.55f - 0.2f * f->lx;
    y = 0.62f - 0.2f * f->ly;
    z = 0.55f;
    l = sqrtf(x * x + y * y + z * z);
    *l2x = x / l;
    *l2y = y / l;
    f->l2z = (int16_t)(z / l * 256);
}

/* The drop's radius at each angle, its body's and its spikes', and what each
 * angle's slope does with the lights. Returns a signature of it all: the
 * same as last frame's means the same picture. */
static uint32_t shape(ferro_t *f)
{
    const cfg_t *c = &f->cfg;
    const int n = SHAPE[c->shape].n;
    const float w = SHAPE[c->shape].w, hmax = SHAPE[c->shape].h;
    float m = sqrtf(f->dx * f->dx + f->dy * f->dy);
    float ux = m > 1e-4f ? f->dx / m : 0, uy = m > 1e-4f ? f->dy / m : 1;
    /* the sag keeps the area: a stretched drop is a little narrower */
    float r0 = SHAPE[c->shape].r0 / sqrtf(1 + m * m * 0.25f);
    const bool lobes = !n && f->lob[0] + f->lob[1] + f->lob[2] > 0;

    float lx1, ly1, lx2, ly2;
    lights(f, &lx1, &ly1, &lx2, &ly2);

    const float rmax = QN - 2;
    for (int t = 0; t < NA; t++) {
        float cr = f->cosA[t] * ux + f->sinA[t] * uy;   /* cos of the angle to the sag */
        float r = r0 * (1 + m * (0.55f * (2 * cr * cr - 1) + 0.45f * cr));
        if (lobes) {
            float th = t * 2 * FC_PI / NA;
            r += hmax * (f->lob[0] * sinf(3 * th + f->lph[0]) +
                         f->lob[1] * sinf(5 * th + f->lph[1]) +
                         f->lob[2] * sinf(9 * th + f->lph[2]));
        }
        r = r > rmax - 4 ? rmax - 4 : r < 8 ? 8 : r;
        float sp = 0, hax = 0;
        int16_t xs = 0;
        if (n) {
            float pos = (float)t * n / NA + f->spin;
            float pi = floorf(pos + 0.5f);
            float x = (pos - pi) / w;
            float xn = fabsf(x);
            int i = ((int)pi % n + n) % n;
            if (xn < 1 && f->sh[i] > 0) {
                hax = f->sh[i] * hmax;
                sp = hax * powf(1 - xn, SPK_P);
                xs = (int16_t)(x * 255);
            }
        }
        if (r + sp > rmax) {
            sp = rmax - r;
        }
        f->rbf[t] = r;
        f->rf[t] = r + sp;
        /* the body's rim fades out under a spike's root */
        f->rimw[t] = (uint8_t)(sp >= 2.0f ? 0 : 255 - (int)(sp * 127));
        f->xs[t] = xs;
        int32_t h16 = (int32_t)(hax * 16);
        f->invh[t] = (1u << 24) / (uint32_t)(h16 < 1 ? 1 : h16);
    }

    uint32_t sig = 2166136261u;
    for (int t = 0; t < NA; t++) {
        int ta = (t - 1) & (NA - 1), tb = (t + 1) & (NA - 1);
        float c0 = f->cosA[t], s0 = f->sinA[t];
        /* the body's slope along its edge, dr/dtheta per radian over r: its
         * outward normal in the screen's plane is the radius turned by it */
        float k = (f->rbf[tb] - f->rbf[ta]) * (NA / (4 * FC_PI)) / f->rbf[t];
        float gx = c0 + k * s0, gy = s0 - k * c0;
        float gl = sqrtf(gx * gx + gy * gy);
        gx /= gl;
        gy /= gl;
        f->a1[t] = (int16_t)((lx1 * gx + ly1 * gy) * 256);
        f->a2[t] = (int16_t)((lx2 * gx + ly2 * gy) * 256);
        /* the whole edge's, spikes and all: how far a pixel is from it */
        float kw = (f->rf[tb] - f->rf[ta]) * (NA / (4 * FC_PI)) / f->rf[t];
        f->aa[t] = (uint8_t)(255.0f / sqrtf(1 + kw * kw));
        /* a spike's normal is the lights' along the edge and outwards */
        f->t1[t] = (int16_t)((-lx1 * s0 + ly1 * c0) * 256);
        f->r1[t] = (int16_t)((lx1 * c0 + ly1 * s0) * 256);
        f->t2[t] = (int16_t)((-lx2 * s0 + ly2 * c0) * 256);
        f->r2[t] = (int16_t)((lx2 * c0 + ly2 * s0) * 256);
        int32_t rb = (int32_t)(f->rbf[t] * 16), rq = (int32_t)(f->rf[t] * 16);
        f->rb[t] = rb;
        f->rq[t] = rq;
        f->invb[t] = (1u << 24) / (uint32_t)rb;
        sig = (sig ^ (uint32_t)rq) * 16777619u;
        sig = (sig ^ (uint32_t)rb) * 16777619u;
        sig = (sig ^ (uint16_t)f->a1[t]) * 16777619u;
    }
    return sig;
}

/* The colour: black, the near-white highlight 'hi' and the coloured sheen
 * 'sh' over it, and the edge's coverage. */
static inline uint16_t ferro_rgb(const ferro_t *f, uint32_t hi, uint32_t sh, int32_t cov)
{
    uint32_t r = 2 + ((hi * f->hr + sh * f->gr) >> 8);
    uint32_t g = 2 + ((hi * f->hg + sh * f->gg) >> 8);
    uint32_t b = 3 + ((hi * f->hb + sh * f->gb) >> 8);
    r = r > 255 ? 255 : r;
    g = g > 255 ? 255 : g;
    b = b > 255 ? 255 : b;
    if (cov < 16) {
        r = r * (uint32_t)cov >> 4;
        g = g * (uint32_t)cov >> 4;
        b = b * (uint32_t)cov >> 4;
    }
    return fc_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

/* One pixel 'dist' (1/16 px) from the centre at angle 't'. */
static inline uint16_t ferro_px(const ferro_t *f, int32_t dist, int t)
{
    /* the edge, antialiased across it, not along the radius: a spike's
     * flank is steep */
    int32_t cov = ((f->rq[t] - dist) * (int32_t)f->aa[t] >> 8) + 8;
    if (cov <= 0) {
        return 0;
    }
    cov = cov > 16 ? 16 : cov;
    int32_t d1, d2;
    int32_t rb = f->rb[t];
    if (dist <= rb) {
        /* the body: a flat dome, its normal leaning out towards the edge */
        uint32_t u = ((uint32_t)dist * f->invb[t]) >> 16;
        u = u > 255 ? 255 : u;
        int32_t s = f->s_u[u], c = f->c_u[u];
        d1 = (f->a1[t] * s + f->l1z * c) >> 8;
        d2 = (f->a2[t] * s + f->l2z * c) >> 8;
        d1 = d1 < 0 ? 0 : d1 > 255 ? 255 : d1;
        d2 = d2 < 0 ? 0 : d2 > 255 ? 255 : d2;
        uint32_t hi = f->sharp[d1];             /* the light itself */
        uint32_t sh = (f->soft[d1] >> 2) + (f->soft[d2] >> 1) + (f->rim[u] * f->rimw[t] >> 8);
        return ferro_rgb(f, hi, sh, cov);
    } else {
        /* a spike: a ridge, its normal leaning to the side it is on, out
         * near its root and up near its tip */
        uint32_t e = ((uint32_t)(dist - rb) * f->invh[t]) >> 16;
        e = e > 255 ? 255 : e;
        int32_t x = f->xs[t];
        uint32_t rho = ((uint32_t)(x < 0 ? -x : x) * f->sp_iw[e]) >> 8;
        rho = rho > 255 ? 255 : rho;
        int32_t nt = x < 0 ? -(int32_t)rho : (int32_t)rho;
        int32_t nr = 210 - (int32_t)(e * 170 >> 8);
        int32_t nz = (f->sp_z[rho] * (256 - nr)) >> 8;
        d1 = (nt * f->t1[t] + nr * f->r1[t] + nz * f->l1z) >> 8;
        d2 = (nt * f->t2[t] + nr * f->r2[t] + nz * f->l2z) >> 8;
        d1 = d1 < 0 ? 0 : d1 > 255 ? 255 : d1;
        d2 = d2 < 0 ? 0 : d2 > 255 ? 255 : d2;
        /* every spike gets a streak on the side the light comes from,
         * fading towards the tip, and a broad sheen */
        int32_t lt = f->t1[t];
        uint32_t glint = 0;
        if ((lt >= 0) == (x >= 0)) {
            lt = lt < 0 ? -lt : lt;
            glint = (uint32_t)f->sp_glint[rho] * (uint32_t)(lt + 90) >> 8;
            glint = glint * (300 - e) >> 8;
            glint = glint > 255 ? 255 : glint;
        }
        uint32_t hi = f->sharp[d1] + (glint * 3 >> 2);
        hi = hi > 255 ? 255 : hi;
        uint32_t sh = (f->sp_soft[d1] * 3 >> 3) + (f->soft[d2] >> 1) + f->sp_rim[rho];
        return ferro_rgb(f, hi, sh, cov);
    }
}

/* The drop into the scene, the box it is in now and the one it was in last
 * time (that may have gone black), and only those rows presented. */
static void draw_drop(ferro_t *f)
{
    fk_t *k = &f->k;
    uint16_t *out = k->fc.small;
    const int cx = f->cx, cy = f->cy;

    /* the box: the drop's extent, from its radius */
    float xa = 0, xb = 0, ya = 0, yb = 0;
    for (int t = 0; t < NA; t++) {
        float x = f->rf[t] * f->cosA[t], y = f->rf[t] * f->sinA[t];
        xa = x < xa ? x : xa;
        xb = x > xb ? x : xb;
        ya = y < ya ? y : ya;
        yb = y > yb ? y : yb;
    }
    int x0 = LV_MAX(0, cx + (int)floorf(xa) - 1), x1 = LV_MIN(FC_SW, cx + (int)ceilf(xb) + 1);
    int y0 = LV_MAX(0, cy + (int)floorf(ya) - 1), y1 = LV_MIN(FC_SH, cy + (int)ceilf(yb) + 1);
    int ux0 = x0, ux1 = x1, uy0 = y0, uy1 = y1;
    if (f->bx1 > f->bx0) {
        ux0 = LV_MIN(ux0, f->bx0);
        ux1 = LV_MAX(ux1, f->bx1);
        uy0 = LV_MIN(uy0, f->by0);
        uy1 = LV_MAX(uy1, f->by1);
    }

    for (int y = uy0; y < uy1; y++) {
        uint16_t *o = out + y * FC_SW;
        if (y < y0 || y >= y1) {
            memset(o + ux0, 0, (size_t)(ux1 - ux0) * sizeof(uint16_t));
            continue;
        }
        int dy = y - cy;
        bool down = dy >= 0;
        int j = down ? dy : -1 - dy;
        const uint32_t *q = f->quad + j * QN;
        /* the old box's columns outside the new one */
        for (int x = ux0; x < x0; x++) o[x] = 0;
        for (int x = x1; x < ux1; x++) o[x] = 0;
        for (int x = x0; x < x1; x++) {
            int dx = x - cx;
            bool right = dx >= 0;
            int i = right ? dx : -1 - dx;
            if (i >= QN || j >= QN) {
                o[x] = 0;
                continue;
            }
            uint32_t v = q[i];
            int a = (int)(v >> 16);
            int t = right ? (down ? a : NA - a) : (down ? NA / 2 - a : NA / 2 + a);
            o[x] = ferro_px(f, (int32_t)(v & 0xFFFF), t & (NA - 1));
        }
    }
    f->bx0 = (int16_t)x0;
    f->bx1 = (int16_t)x1;
    f->by0 = (int16_t)y0;
    f->by1 = (int16_t)y1;
    if (f->full) {
        ux0 = 0; uy0 = 0; ux1 = FC_SW; uy1 = FC_SH;
        f->full = false;
    }
    fc_present(&k->fc, ux0, uy0, ux1, uy1);
#ifdef AOS_SIM_BUILTIN
    fk_bench_end(k, uy1 - uy0);
#endif
}

static void render(ferro_t *f)
{
    fk_t *k = &f->k;
    fk_bench_begin(k);
    if (k->aod) {
        memset(k->fc.small, 0, FC_SW * FC_SH * sizeof(uint16_t));
        f->bx0 = f->bx1 = f->by0 = f->by1 = 0;
        fc_present_all(&k->fc);
        f->force = true;
        return;
    }
    /* the centre, rounded with a little stickiness: half a pixel of
     * tremble is not a reason to draw */
    float tx = CX0 + f->px, ty = CY0 + f->py;
    if (fabsf(tx - f->shx) > 0.6f || fabsf(ty - f->shy) > 0.6f) {
        f->shx = tx;
        f->shy = ty;
    }
    int16_t cx = (int16_t)floorf(f->shx + 0.5f), cy = (int16_t)floorf(f->shy + 0.5f);
    uint32_t sig = shape(f);
    sig = (sig ^ (uint32_t)(cx * 1000 + cy)) * 16777619u;
    if (!f->force && !f->full && sig == f->sig && cx == f->cx && cy == f->cy) {
        return;                         /* the same picture: nothing to draw */
    }
    f->sig = sig;
    f->cx = cx;
    f->cy = cy;
    f->force = false;
    draw_drop(f);
}

static void text(ferro_t *f, bool force)
{
    fk_t *k = &f->k;
    struct tm now;
    aos_hal_time_now(&now);
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now.tm_hour, now.tm_min);
    if (f->cfg.date) {
        snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);
    } else {
        date[0] = '\0';
    }
    uint16_t tc, dc;
    if (k->aod) {
        tc = fk_dim_time(fc_hex(f->cfg.glow));
        dc = fk_dim_date();
    } else {
        tc = fc_hex(0xFFFFFF);
        dc = fc_mix(fc_hex(0xC8C8C8), fc_hex(f->cfg.glow), 90);
    }
    if (force || strcmp(hhmm, k->last_hhmm) != 0) {
        fc_mask_t old = k->fc.mask[0];
        k->fc.mask[0].a = NULL;
        snprintf(k->last_hhmm, sizeof(k->last_hhmm), "%s", hhmm);
        int ty = f->cfg.date ? TIME_Y : (TIME_Y + DATE_Y) / 2 - 8;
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

/* A new configuration: the colours, the text, the whole scene again. */
static void apply_cfg(ferro_t *f)
{
    build_colors(f);
    memset(f->sh, 0, sizeof(f->sh));
    memset(f->lob, 0, sizeof(f->lob));
    f->full = true;
    text(f, true);
}

/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
/* FERRO_FIXED="level,gx,gy": the same sound and tilt every frame, for
 * screenshots of a state without waiting for it. */
static bool fixed_state(ferro_t *f)
{
    const char *env = getenv("FERRO_FIXED");
    if (!env) {
        return false;
    }
    float lv = 0.7f, gx = 0, gy = 0;
    sscanf(env, "%f,%f,%f", &lv, &gx, &gy);
    f->level = lv;
    for (int b = 0; b < NBAND; b++) {
        f->band[b] = lv * (0.9f * expf(-(b - 4) * (b - 4) / 18.0f) + 0.3f);
    }
    f->gux = f->grav.x = gx;
    f->guy = f->grav.y = gy;
    f->px = gx * OFF_X;
    f->py = gy * OFF_Y;
    f->vx = f->vy = 0;
    f->dx = gx * 0.20f;
    f->dy = gy * 0.20f;
    f->dvx = f->dvy = 0;
    int n = SHAPE[f->cfg.shape].n;
    uint32_t s = 12345;
    for (int i = 0; i < n; i++) {
        float a = (float)i / n;
        float fromb = fabsf(a - 0.25f);
        fromb = fromb > 0.5f ? 1.0f - fromb : fromb;
        f->sh[i] = lv * (0.55f + 0.45f * fc_randf(&s)) * (1.0f - fromb * 0.8f);
    }
    for (int i = 0; i < 3; i++) {
        f->lob[i] = lv * (0.5f - 0.12f * i);
        f->lph[i] = 1.3f * i;
    }
    return true;
}
#endif

static void frame(void *ctx, uint32_t dt_ms)
{
    ferro_t *f = ctx;
    if (!f || f->k.aod) {
        return;
    }
#ifdef AOS_SIM_BUILTIN
    if (fixed_state(f)) {
        render(f);
        return;
    }
#endif
    mic_set(f, want_mic(f));
    dt_ms = LV_MIN(dt_ms, 200);
    f->k_up = ease(0.55f, dt_ms);
    f->k_down = ease(0.16f, dt_ms);
    f->kb_up = ease(0.6f, dt_ms);
    f->kb_down = ease(0.2f, dt_ms);
    listen(f, dt_ms);
    physics(f, dt_ms / 1000.0f);
    spikes(f, dt_ms);
    render(f);
}

static void *create(lv_obj_t *root)
{
    ferro_t *f = lv_malloc_zeroed(sizeof(ferro_t));
    if (!f) {
        return NULL;
    }
    /* the quarter table, 43 KB, PSRAM (malloc of more than 1 KB goes there) */
    f->quad = malloc(QN * QN * sizeof(uint32_t));
    if (!f->quad || !fk_init(&f->k, root, "ferro")) {
        free(f->quad);
        lv_free(f);
        return NULL;
    }
    /* it draws straight into the scene: face_clock.h's next-frame buffer
     * and digit mask are not used */
    free(f->k.work);
    free(f->k.tmask);
    f->k.work = NULL;
    f->k.tmask = NULL;
    build_quad(f);
    build_luts(f);
    fft_init(f);
    f->seed = (uint32_t)aos_hal_uptime_ms() | 1;
    /* start where gravity says, already still */
    fc_grav_update(&f->grav, 1.0f);
    f->gux = f->grav.x;
    f->guy = f->grav.y;
    f->lx = f->gux;
    f->ly = f->guy;
    f->px = f->gux * OFF_X;
    f->py = f->guy * OFF_Y;
    f->dx = f->gux * 0.20f;
    f->dy = f->guy * 0.20f;
    f->shx = CX0 + f->px;
    f->shy = CY0 + f->py;
    f->last_mag = 1.0f;
    cfg_load(f);
    f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    apply_cfg(f);
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    ferro_t *f = ctx;
    if (!f) {
        return;
    }
    /* under the launcher or the control centre there are no frames: the
     * microphone is closed here */
    if (f->mic_on && !aos_watchface_live()) {
        mic_set(f, false);
    }
    if (!f->k.aod) {
        uint32_t up = (uint32_t)aos_hal_uptime_ms();
        if (up - f->cfg_ms > 10000) {
            f->cfg_ms = up;
            if (cfg_load(f)) {
                apply_cfg(f);
                render(f);
            }
        }
    }
    text(f, false);
}

static void set_aod(void *ctx, bool aod)
{
    ferro_t *f = ctx;
    if (!f || f->k.aod == aod) {
        return;
    }
    f->k.aod = aod;
    if (aod) {
        mic_set(f, false);
        f->level = 0;
        memset(f->band, 0, sizeof(f->band));
        memset(f->sh, 0, sizeof(f->sh));
        memset(f->lob, 0, sizeof(f->lob));
    } else {
        f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        if (cfg_load(f)) {
            apply_cfg(f);
        }
        f->full = true;
    }
    text(f, true);
    render(f);
}

static void destroy(void *ctx)
{
    ferro_t *f = ctx;
    if (!f) {
        return;
    }
    mic_set(f, false);
    fk_deinit(&f->k);
    free(f->quad);
    lv_free(f);
}

/* The frame rate is the face's description, read by the host when it mounts
 * the face: "more fluid" is read from the file here, and a change from the
 * page shows the next time the face is mounted (face_eco.c). */
static bool cfg_fluid(void)
{
    char path[128], txt[192];
    cfg_path(path, sizeof(path));
    FILE *fp = fopen(path, "r");
    if (!fp) {
        return false;
    }
    size_t got = fread(txt, 1, sizeof(txt) - 1, fp);
    fclose(fp);
    txt[got] = '\0';
    const char *p = strstr(txt, "fluida=");
    return p && (p == txt || p[-1] == '\n') && p[7] == '1';
}

static bool ferro_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Ferrofluido");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = cfg_fluid() ? STEP_FLUID : STEP_MS;
    return true;
}

AOS_FACE_ENTRY(ferro_get);
