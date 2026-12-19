/*
 * AmoledOS - Network radar: a sonar that sweeps the screen and shows the WiFi
 * networks and the Bluetooth devices around as blips, the time in the middle.
 *
 * What a blip means. Its distance from the centre is its signal: a strong one
 * (-35 dBm) near the time, a faint one (-90) at the rim. Its shape is what it
 * is: a WiFi network is a diamond, a phone a dot, a computer a square,
 * headphones a triangle, a watch or a band a ring, a tag or a beacon a small
 * dot, a sensor a small square, anything else a middling dot. Neither radio
 * says where a thing is, so the angle is the address's (or the network
 * name's) hash: a device keeps its place from one scan to the next. A blip
 * whose ring would put it under the time is turned round until it clears it,
 * at the same distance.
 *
 * The sweep. One turn every five seconds with a trail of 100 degrees that
 * fades behind it. A blip lights up as the line passes and dims over the
 * turn to a glow that stays; a new one appears only when the line first
 * reaches it, and one that the last scan no longer heard goes out as the line
 * passes it, as on a real screen.
 *
 * The scans, which are the expensive part and share the one 2.4 GHz radio
 * with the phone and the WiFi: never continuous, only while the screen is lit
 * and the face is in view. One on waking (if the last was over a minute ago),
 * then every 1, 2, 5 or 10 minutes while the screen stays lit (its page;
 * "only on waking" too), and a tap asks for one (15 s apart at least). First
 * the WiFi, aos_hal_net_scan(), which blocks for a couple of seconds and so
 * runs in the HAL's worker; then six seconds of Bluetooth, passive, at a
 * quarter of the radio's time (aos_hal_ble_scan_*). Never the two at once. The
 * WiFi only if the WiFi is on and the Bluetooth only if it is on: the face
 * never turns a radio on. Dimmed, under an app, the launcher or the control
 * centre, a scan under way is cut short (a timer of its own, alive only while
 * it scans, notices). Between scans the sweep animates the last results.
 *
 * The drawing, cheap: the grid (rings, spokes, ticks) is drawn once into a
 * buffer in PSRAM at half resolution, with each pixel's angle beside it. A
 * frame rebuilds only the rows the trail covered or covers now and the rows
 * of the blips whose brightness changed a step, and face_clock.h's fk_show
 * sends only the rows that differ. 12 frames a second, 25 with "smoother".
 *
 * Settings: face_radar.cfg beside the face, key=value lines written by its
 * page (barrido, wifi, bt, mostrar, intervalo, fluida). Read when the face is
 * made, when the screen lights and every 10 s while lit.
 *
 * In the simulator, which has no aos_hal_net_scan, the WiFi scan is a made-up
 * neighbourhood (sim_net_scan below); the Bluetooth is the simulator's own
 * (sim/ble_sim.c). RADAR_SWEEP=<deg> sets where the line starts (0 = up).
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_clock.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.radar"
#define CFG_FILE    "face_radar.cfg"
#define STEP_MS     84              /* 12 frames a second... */
#define SMOOTH_MS   40              /* ...25 with "smoother" */
#define TURN_MS     5000            /* one turn of the sweep */
#define TRAIL       18204           /* 100 degrees, in 1/65536 of a turn */

/* the radar, in half-resolution pixels */
#define CX          92
#define CY          115
#define RAD         87

/* where the text goes, in screen pixels */
#define TIME_Y      224
#define DATE_Y      270
#define TOP_Y       28
#define STAT_Y      426

/* the box round the time and the date that blips keep out of (half-res,
 * from the centre) */
#define BOX_W       47
#define BOX_T       (-18)
#define BOX_B       30

#define NBLIP       96
#define NWIFI       32
#define BLE_MS      6000            /* the Bluetooth window */
#define BLE_DUTY    25
#define WAKE_GAP_MS 60000           /* a wake rescans if the last scan is older */
#define TAP_GAP_MS  15000
#define POLL_MS     200
#define FLOOR       100             /* the glow a blip keeps between passes */

enum { SRC_WIFI = 1, SRC_BT = 2 };

enum {
    K_WIFI = 0, K_PHONE, K_COMPUTER, K_AUDIO, K_WEAR, K_TAG, K_SENSOR, K_OTHER,
};

enum { SC_IDLE = 0, SC_WIFI, SC_BLE };

typedef struct {
    uint32_t key;
    uint16_t bang;          /* its angle, 1/65536 of a turn, clockwise from +x */
    uint8_t  src, kind;
    bool     used, visible, dying;
    uint8_t  q;             /* the brightness step it is drawn at, 0..15 */
    uint8_t  gen;           /* the scan that last heard it */
    float    x, y;          /* half-res */
    int16_t  rssi;
    int32_t  rsum;          /* this scan's packets, for the average */
    uint16_t rcount;
} blip_t;

typedef struct {
    uint32_t sweep, wifi, bt;
    uint8_t  show;          /* SRC_* */
    int      interval_min;  /* 0: only on waking */
    bool     smooth;
} cfg_t;

typedef struct {
    char ssid[33];
    int  rssi;
    bool secure;
} wres_t;

typedef struct {
    fk_t       k;
    cfg_t      cfg;
    char       cfg_sig[256];
    uint32_t   cfg_ms;
    uint16_t  *bg;          /* the grid, FC_SW x FC_SH */
    uint16_t  *ang;         /* each pixel's angle */
    uint8_t    span0[FC_SH], span1[FC_SH];  /* the disc on each row */
    uint8_t    dirty[FC_SH];
    uint16_t   trail_a[256];
    uint32_t   sweep;       /* 16.16 of a turn */
    int16_t    wy0, wy1;    /* the trail's rows last drawn */
    uint32_t   acc;
    bool       full;
    uint16_t   c_sweep, c_wifi, c_bt;
    blip_t     blip[NBLIP];
    uint8_t    gen;
    /* the scans */
    int        state;
    bool       wake, aborted, started_worker, started_ble;
    uint32_t   last_scan, phase_t0;
    lv_timer_t *poll;
    aos_ble_adv_t rx[64];
    wres_t     wres[NWIFI];
    aos_wifi_ap_t aps[NWIFI];   /* the worker's, until it is done */
    bool       w_on, b_on;      /* the radios, looked at every few seconds */
    uint32_t   radio_ms;
    volatile int  wn;
    volatile bool wdone;
    /* the text */
    char       top_txt[48], stat_txt[64], hhmm[8], date[24];
} radar_t;

static void render(radar_t *f);
static void texts(radar_t *f, bool force);

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

#define DEF_SWEEP   0x2BFF6A
#define DEF_BLIP    0xA8FFC0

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

static void cfg_parse(char *txt, cfg_t *c)
{
    c->sweep = DEF_SWEEP;
    c->wifi = DEF_BLIP;
    c->bt = DEF_BLIP;
    c->show = SRC_WIFI | SRC_BT;
    c->interval_min = 2;
    c->smooth = false;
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
            if (strcmp(k, "barrido") == 0) {
                parse_hex(v, &c->sweep);
            } else if (strcmp(k, "wifi") == 0) {
                parse_hex(v, &c->wifi);
            } else if (strcmp(k, "bt") == 0) {
                parse_hex(v, &c->bt);
            } else if (strcmp(k, "mostrar") == 0) {
                c->show = strcmp(v, "wifi") == 0 ? SRC_WIFI
                        : strcmp(v, "bt") == 0   ? SRC_BT
                                                 : (SRC_WIFI | SRC_BT);
            } else if (strcmp(k, "intervalo") == 0) {
                int m = atoi(v);
                c->interval_min = (m == 0 || m == 1 || m == 2 || m == 5 || m == 10) ? m : 2;
            } else if (strcmp(k, "fluida") == 0) {
                c->smooth = atoi(v) != 0;
            }
        }
        line = next;
    }
}

/* Whether the file differs from the one read last time. */
static bool cfg_load(radar_t *f)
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
/* The grid, drawn once                                                       */
/* -------------------------------------------------------------------------- */

static float lin(float d, float w)
{
    /* a soft line of half-width w at distance d */
    float a = 1.0f - (fabsf(d) - w) * 1.4f;
    return a < 0 ? 0 : a > 1 ? 1 : a;
}

/* The angle of each pixel and the disc's span on each row: these do not
 * depend on the colours. */
static void build_geometry(radar_t *f)
{
    for (int y = 0; y < FC_SH; y++) {
        float dy = y + 0.5f - CY;
        float h2 = (float)RAD * RAD - dy * dy;
        if (h2 <= 0) {
            f->span0[y] = 1;
            f->span1[y] = 0;
        } else {
            float h = sqrtf(h2) + 1.0f;
            f->span0[y] = (uint8_t)LV_MAX(0, (int)(CX - h));
            f->span1[y] = (uint8_t)LV_MIN(FC_SW - 1, (int)(CX + h));
        }
        for (int x = 0; x < FC_SW; x++) {
            float dx = x + 0.5f - CX;
            float a = atan2f(dy, dx);
            if (a < 0) a += 2 * FC_PI;
            f->ang[y * FC_SW + x] = (uint16_t)(a * (65536.0f / (2 * FC_PI)));
        }
    }
}

static void build_bg(radar_t *f)
{
    uint16_t col = f->c_sweep;
    bool aod = f->k.aod;
    for (int y = 0; y < FC_SH; y++) {
        float dy = y + 0.5f - CY;
        for (int x = 0; x < FC_SW; x++) {
            float dx = x + 0.5f - CX;
            float d = sqrtf(dx * dx + dy * dy);
            uint16_t *p = &f->bg[y * FC_SW + x];
            if (d > RAD + 2) {
                *p = 0;
                continue;
            }
            float r = d / RAD;
            if (aod) {
                /* dimmed: only the rim, faint */
                *p = fc_scale(col, (uint32_t)(28 * lin(d - RAD, 0.5f)));
                continue;
            }
            /* the screen's glass: a faint glow of the phosphor, brighter in
             * the middle, cut at the rim */
            float base = d <= RAD ? 0.055f + 0.045f * (1 - r * r) : 0;
            float a = base;
            /* range rings at 40, 60, 80 % and the rim */
            for (int i = 0; i < 3; i++) {
                float rr = RAD * (0.40f + 0.20f * i);
                a = LV_MAX(a, 0.30f * lin(d - rr, 0.25f));
            }
            a = LV_MAX(a, 0.75f * lin(d - RAD, 0.6f));
            if (d > RAD * 0.36f && d < RAD) {
                /* spokes every 30 degrees, the cross brighter */
                float th = atan2f(dy, dx);
                for (int i = 0; i < 6; i++) {
                    float t = i * (FC_PI / 6);
                    float dl = fabsf(dx * sinf(t) - dy * cosf(t));
                    a = LV_MAX(a, (i % 3 == 0 ? 0.24f : 0.14f) * lin(dl, 0.15f));
                }
                /* ticks on the rim, every 10 degrees, longer every 30 */
                float deg = th * (180.0f / FC_PI);
                if (deg < 0) deg += 360;
                float n10 = roundf(deg / 10.0f);
                float arc = fabsf(deg - n10 * 10.0f) * (FC_PI / 180.0f) * d;
                bool big = ((int)n10 % 3) == 0;
                if (d > RAD - (big ? 6.0f : 3.0f)) {
                    a = LV_MAX(a, (big ? 0.7f : 0.45f) * lin(arc, 0.2f));
                }
            }
            *p = fc_scale(col, (uint32_t)(LV_MIN(1.0f, a) * 255));
        }
    }
    /* the trail's brightness by how far behind the line: the line itself,
     * then a glow that fades */
    for (int i = 0; i < 256; i++) {
        float t = i / 255.0f;
        float a = i < 3 ? 0.92f : 0.55f * powf(1.0f - t, 1.8f);
        f->trail_a[i] = (uint16_t)(a * 255);
    }
}

/* -------------------------------------------------------------------------- */
/* Blips                                                                      */
/* -------------------------------------------------------------------------- */

static uint32_t fnv(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

/* Its size, half-res pixels: the shape's and the glow's reach. */
static float kind_size(int k)
{
    static const float S[] = { 3.6f, 3.3f, 2.9f, 3.9f, 3.3f, 1.8f, 2.0f, 2.4f };
    return S[k];
}

static float reach(const blip_t *b)
{
    return kind_size(b->kind) + 4.5f;
}

static void place(radar_t *f, blip_t *b)
{
    float t = (-35.0f - b->rssi) / 55.0f;
    t = LV_CLAMP(0.0f, t, 1.0f);
    float r = RAD * (0.37f + 0.58f * t);
    uint16_t a = (uint16_t)((b->key * 2654435761u) >> 16);
    /* keep out of the time's box: turn it, alternately either way, at the
     * same distance */
    for (int i = 0; i < 40; i++) {
        uint16_t aa = (uint16_t)(a + ((i & 1) ? -1 : 1) * ((i + 1) / 2) * 1100);
        float th = aa * (2 * FC_PI / 65536.0f);
        float dx = r * cosf(th), dy = r * sinf(th);
        float m = kind_size(b->kind) + 1.5f;
        if (fabsf(dx) > BOX_W + m || dy < BOX_T - m || dy > BOX_B + m || i == 39) {
            b->bang = aa;
            b->x = CX + dx;
            b->y = CY + dy;
            break;
        }
    }
    (void)f;
}

static void mark_rows(radar_t *f, float y, float r)
{
    int y0 = LV_MAX(0, (int)(y - r - 1)), y1 = LV_MIN(FC_SH - 1, (int)(y + r + 1));
    for (int i = y0; i <= y1; i++) f->dirty[i] = 1;
}

static blip_t *find(radar_t *f, uint32_t key)
{
    for (int i = 0; i < NBLIP; i++) {
        if (f->blip[i].used && f->blip[i].key == key) return &f->blip[i];
    }
    return NULL;
}

static blip_t *add(radar_t *f, uint32_t key, int src, int kind, int rssi)
{
    for (int i = 0; i < NBLIP; i++) {
        blip_t *b = &f->blip[i];
        if (b->used) continue;
        memset(b, 0, sizeof(*b));
        b->used = true;
        b->key = key;
        b->src = (uint8_t)src;
        b->kind = (uint8_t)kind;
        b->rssi = (int16_t)rssi;
        b->gen = f->gen;
        place(f, b);                /* appears when the line reaches it */
        return b;
    }
    return NULL;
}

/* A blip heard again: a new distance (and kind) moves it. */
static void update(radar_t *f, blip_t *b, int rssi, int kind)
{
    b->dying = false;
    b->gen = f->gen;
    if (rssi == b->rssi && kind == b->kind) return;
    if (b->visible) mark_rows(f, b->y, reach(b));
    b->rssi = (int16_t)rssi;
    b->kind = (uint8_t)kind;
    place(f, b);
    if (b->visible) mark_rows(f, b->y, reach(b));
}

/* The ones of 'src' that this scan did not hear go out as the line passes. */
static void sweep_out(radar_t *f, int src)
{
    for (int i = 0; i < NBLIP; i++) {
        blip_t *b = &f->blip[i];
        if (!b->used || b->src != src || b->gen == f->gen) continue;
        if (!b->visible) {
            b->used = false;
        } else {
            b->dying = true;
        }
    }
}

static void drop_src(radar_t *f, int src)
{
    for (int i = 0; i < NBLIP; i++) {
        blip_t *b = &f->blip[i];
        if (b->used && b->src == src) {
            if (b->visible) mark_rows(f, b->y, reach(b));
            b->used = false;
        }
    }
}

/* ---- what a Bluetooth advertisement says it is ---- */

static int kind_of_appearance(uint16_t ap)
{
    int cat = ap >> 6;
    switch (cat) {
    case 1:  return K_PHONE;
    case 2:  return K_COMPUTER;
    case 3:  return K_WEAR;         /* watch */
    case 12: return K_SENSOR;       /* thermometer */
    case 13: return K_WEAR;         /* heart rate */
    case 15: return K_COMPUTER;     /* keyboard, mouse */
    case 16: return K_WEAR;         /* glucose */
    case 17: case 18: case 49: return K_WEAR;
    case 21: return K_SENSOR;
    case 33: case 34: case 35: case 36: case 37: return K_AUDIO;
    default: return -1;
    }
}

static int kind_of_uuid(uint16_t u)
{
    switch (u) {
    case 0x180D: return K_WEAR;     /* heart rate */
    case 0xFE2C: return K_AUDIO;    /* Google Fast Pair */
    case 0xFEAA: return K_TAG;      /* Eddystone */
    case 0xFEED: case 0xFEEC: return K_TAG;   /* Tile */
    case 0xFD5A: return K_TAG;      /* SmartTag */
    case 0xFD6F: return K_PHONE;    /* exposure notification */
    case 0xFCD2: case 0xFE95: case 0x181A: case 0xFDCD: case 0xFD3D:
    case 0x181B: case 0xFE0F:
        return K_SENSOR;
    default: return -1;
    }
}

static int kind_of_company(uint16_t c, const uint8_t *d, int n)
{
    switch (c) {
    case 0x004C:                    /* Apple: the Continuity message's type */
        if (n < 1) return K_PHONE;
        switch (d[0]) {
        case 0x02: return K_TAG;    /* iBeacon */
        case 0x07: return K_AUDIO;  /* AirPods and the like */
        case 0x12: return K_TAG;    /* Find My */
        default:   return K_PHONE;
        }
    case 0x0006: return K_COMPUTER; /* Microsoft */
    case 0x0075: return K_PHONE;    /* Samsung */
    case 0x00E0: return K_PHONE;    /* Google */
    case 0x0087: case 0x0157: return K_WEAR;  /* Garmin, Huami */
    case 0x0499: case 0xEC88: case 0x0969: return K_SENSOR;   /* Ruuvi, Govee, SwitchBot */
    default: return -1;
    }
}

static int classify(const aos_ble_adv_t *a)
{
    int by_ap = -1, by_uuid = -1, by_mfg = -1;
    const uint8_t *p = a->data;
    int n = LV_MIN(a->len, 31);
    for (int i = 0; i + 1 < n;) {
        int l = p[i];
        if (l == 0 || i + 1 + l > n) break;
        uint8_t t = p[i + 1];
        const uint8_t *v = p + i + 2;
        int vl = l - 1;
        if (t == 0x19 && vl >= 2) {
            by_ap = kind_of_appearance((uint16_t)(v[0] | v[1] << 8));
        } else if ((t == 0x02 || t == 0x03 || t == 0x16) && vl >= 2) {
            for (int j = 0; j + 1 < vl; j += 2) {
                int k = kind_of_uuid((uint16_t)(v[j] | v[j + 1] << 8));
                if (k >= 0 && by_uuid < 0) by_uuid = k;
                if (t == 0x16) break;           /* service data: one UUID */
            }
        } else if (t == 0xFF && vl >= 2) {
            int k = kind_of_company((uint16_t)(v[0] | v[1] << 8), v + 2, vl - 2);
            if (k >= 0) by_mfg = k;
        }
        i += l + 1;
    }
    if (by_ap >= 0) return by_ap;
    if (by_uuid >= 0) return by_uuid;
    if (by_mfg >= 0) return by_mfg;
    if (a->kind == AOS_BLE_ADV_NONCONN_IND) return K_TAG;
    return -1;                      /* not known from this packet */
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static uint16_t blip_col(const radar_t *f, const blip_t *b)
{
    return b->src == SRC_WIFI ? f->c_wifi : f->c_bt;
}

/* The shape's signed distance at (dx, dy) from its centre: > 0 inside. */
static float sdf(int kind, float s, float dx, float dy)
{
    float ax = fabsf(dx), ay = fabsf(dy);
    switch (kind) {
    case K_WIFI:
        return (s - (ax + ay)) * 0.7071f;
    case K_COMPUTER:
    case K_SENSOR:
        return s - LV_MAX(ax, ay);
    case K_AUDIO: {
        /* a triangle pointing up, circumradius s */
        float m = dy;
        float m2 = 0.866f * dx - 0.5f * dy, m3 = -0.866f * dx - 0.5f * dy;
        float mx = LV_MAX(m, LV_MAX(m2, m3));
        return s * 0.5f - mx;
    }
    case K_WEAR: {
        float d = sqrtf(dx * dx + dy * dy);
        float ring = 0.75f - fabsf(d - (s - 0.75f));
        float dot = 1.0f - d;
        return LV_MAX(ring, dot);
    }
    default:
        return s - sqrtf(dx * dx + dy * dy);
    }
}

/* One row of a blip, over what is already in the row. */
static void blip_row(const radar_t *f, const blip_t *b, int y, uint16_t *row)
{
    float s = kind_size(b->kind);
    float halo = s + 4.0f;
    float dy = y + 0.5f - b->y;
    if (fabsf(dy) > halo + 1) return;
    uint32_t lvl = f->k.aod ? 70 : b->q * 17u;
    uint16_t c = blip_col(f, b);
    if (!f->k.aod && lvl > 190) {
        c = fc_mix(c, 0xFFFF, (lvl - 190) * 2);     /* just lit: nearly white */
    }
    if (f->k.aod) {
        c = fc_mix(fc_hex(0x8A8A8A), c, 60);
    }
    /* the glow round it, only bright just after the line passed */
    uint32_t glow = (!f->k.aod && lvl > 120) ? (lvl - 120) : 0;
    int x0 = LV_MAX(0, (int)(b->x - halo - 1)), x1 = LV_MIN(FC_SW - 1, (int)(b->x + halo + 1));
    for (int x = x0; x <= x1; x++) {
        float dx = x + 0.5f - b->x;
        if (glow) {
            float d = sqrtf(dx * dx + dy * dy);
            if (d < halo) {
                float g = 1.0f - d / halo;
                row[x] = fc_mix(row[x], c, (uint32_t)(g * g * glow * 0.55f));
            }
        }
        float cov = sdf(b->kind, s, dx, dy) + 0.5f;
        if (cov <= 0) continue;
        if (cov > 1) cov = 1;
        row[x] = fc_mix(row[x], c, (uint32_t)(cov * lvl));
    }
}

/* The rows of the trail's sector between angles a0 and a1 (16 bits each,
 * a1 after a0 clockwise), with the centre. */
static void sector_rows(uint16_t a0, uint16_t a1, int *y0, int *y1)
{
    float ymin = CY, ymax = CY;
    uint16_t span = (uint16_t)(a1 - a0);
    uint16_t pts[2] = { a0, a1 };
    for (int i = 0; i < 2; i++) {
        float y = CY + RAD * sinf(pts[i] * (2 * FC_PI / 65536.0f));
        ymin = LV_MIN(ymin, y);
        ymax = LV_MAX(ymax, y);
    }
    /* the straight down (16384) and straight up (49152) */
    if ((uint16_t)(16384 - a0) <= span) ymax = CY + RAD;
    if ((uint16_t)(49152 - a0) <= span) ymin = CY - RAD;
    *y0 = LV_MAX(0, (int)ymin - 2);
    *y1 = LV_MIN(FC_SH - 1, (int)ymax + 2);
}

static uint8_t level_q(const radar_t *f, const blip_t *b)
{
    uint16_t behind = (uint16_t)((f->sweep >> 16) - b->bang);
    float t = behind / 65536.0f;
    float l = FLOOR + (255 - FLOOR) * expf(-2.6f * t);
    return (uint8_t)LV_MIN(15, (int)(l / 17.0f + 0.5f));
}

/* Advances the line from 'from' to the sweep now: what it passed lights up,
 * appears or goes out. */
static void pass(radar_t *f, uint16_t from)
{
    uint16_t to = (uint16_t)(f->sweep >> 16);
    uint16_t step = (uint16_t)(to - from);
    for (int i = 0; i < NBLIP; i++) {
        blip_t *b = &f->blip[i];
        if (!b->used) continue;
        bool crossed = step && (uint16_t)(b->bang - from) <= step;
        if (crossed) {
            if (b->dying) {
                if (b->visible) mark_rows(f, b->y, reach(b));
                b->used = false;
                continue;
            }
            if (!b->visible) b->visible = true;
        }
        if (!b->visible) continue;
        uint8_t q = level_q(f, b);
        if (q != b->q || crossed) {
            b->q = q;
            mark_rows(f, b->y, reach(b));
        }
    }
}

static const uint8_t DITHER[4][4] = {
    { 0, 4, 1, 5 }, { 6, 2, 7, 3 }, { 1, 5, 0, 4 }, { 7, 3, 6, 2 },
};

static void render(radar_t *f)
{
    fk_t *k = &f->k;
    uint16_t s = (uint16_t)(f->sweep >> 16);
    if (k->aod) {
        memset(f->dirty, 1, sizeof(f->dirty));
    } else {
        int y0, y1;
        sector_rows((uint16_t)(s - TRAIL), s, &y0, &y1);
        if (f->full) {
            memset(f->dirty, 1, sizeof(f->dirty));
        } else {
            for (int y = LV_MIN(y0, f->wy0); y <= LV_MAX(y1, f->wy1); y++) {
                f->dirty[y] = 1;
            }
        }
        f->wy0 = (int16_t)y0;
        f->wy1 = (int16_t)y1;
    }
    f->full = false;
    bool any = false;
    for (int y = 0; y < FC_SH; y++) any |= f->dirty[y];
    if (!any) {
        return;
    }
    fk_bench_begin(k);
    const uint32_t kt = (256u << 16) / TRAIL;
    for (int y = 0; y < FC_SH; y++) {
        if (!f->dirty[y]) continue;
        f->dirty[y] = 0;
        uint16_t *row = k->work + y * FC_SW;
        memcpy(row, f->bg + y * FC_SW, FC_SW * sizeof(uint16_t));
        if (!k->aod && f->span0[y] <= f->span1[y]) {
            const uint16_t *ang = f->ang + y * FC_SW;
            /* a 4x4 ordered dither under the mix's 32 steps: the trail's
             * gradient would show as rays */
            const uint8_t *dith = DITHER[y & 3];
            for (int x = f->span0[y]; x <= f->span1[y]; x++) {
                uint32_t behind = (uint16_t)(s - ang[x]);
                if (behind < TRAIL) {
                    uint32_t a = f->trail_a[(behind * kt) >> 16];
                    if (a) a += dith[x & 3];
                    row[x] = fc_mix(row[x], f->c_sweep, a);
                }
            }
        }
        for (int i = 0; i < NBLIP; i++) {
            const blip_t *b = &f->blip[i];
            if (b->used && b->visible) {
                blip_row(f, b, y, row);
            }
        }
    }
    fk_show(k);
}

/* -------------------------------------------------------------------------- */
/* The text                                                                   */
/* -------------------------------------------------------------------------- */

static void set_mask(radar_t *f, int i, const char *txt, const lv_font_t *font, float scale,
                     int cy, uint16_t col, bool shadow)
{
    fc_t *fc = &f->k.fc;
    fc_mask_t old = fc->mask[i];
    fc->mask[i].a = NULL;
    fc_mask_text(&fc->mask[i], f->k.root, txt, font, scale, FC_W / 2, cy, col, shadow);
    fc_present_mask(fc, &old);
    free(old.a);
    fc_present_mask(fc, &fc->mask[i]);
}

static void count(const radar_t *f, int *nw, int *nb)
{
    *nw = *nb = 0;
    for (int i = 0; i < NBLIP; i++) {
        const blip_t *b = &f->blip[i];
        if (!b->used || !b->visible || b->dying) continue;
        if (b->src == SRC_WIFI) (*nw)++;
        else (*nb)++;
    }
}

static void texts(radar_t *f, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    bool aod = f->k.aod;
    uint16_t tcol = aod ? fk_dim_time(f->c_sweep) : fc_mix(0xFFFF, f->c_sweep, 50);
    uint16_t dcol = aod ? fk_dim_date() : fc_mix(fc_hex(0xB0B0B0), f->c_sweep, 90);
    uint16_t scol = fc_mix(fc_hex(0x909090), f->c_sweep, 110);

    char hhmm[8], date[24], top[48], stat[64];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now.tm_hour, now.tm_min);
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);

    top[0] = '\0';
    stat[0] = '\0';
    if (!aod) {
        int nw, nb;
        count(f, &nw, &nb);
        bool w = f->cfg.show & SRC_WIFI, b = f->cfg.show & SRC_BT;
        if (force || !f->radio_ms || now_ms() - f->radio_ms > 5000) {
            f->radio_ms = now_ms() | 1;
            f->w_on = aos_hal_net_enabled();
            f->b_on = aos_hal_bt_enabled();
        }
        bool w_on = f->w_on, b_on = f->b_on;
        char ws[16], bs[16];
        snprintf(ws, sizeof(ws), w_on ? "WiFi %d" : "WiFi -", nw);
        snprintf(bs, sizeof(bs), b_on ? "BT %d" : "BT -", nb);
        if (w && b) snprintf(top, sizeof(top), "%s    %s", ws, bs);
        else snprintf(top, sizeof(top), "%s", w ? ws : bs);

        if (f->state != SC_IDLE) {
            snprintf(stat, sizeof(stat), "%s", _("Buscando..."));
        } else if ((w && !w_on) && (b && !b_on)) {
            snprintf(stat, sizeof(stat), "%s", _("WiFi y Bluetooth apagados"));
        } else if (w && !w_on) {
            snprintf(stat, sizeof(stat), "%s", _("WiFi apagado"));
        } else if (b && !b_on) {
            snprintf(stat, sizeof(stat), "%s", _("Bluetooth apagado"));
        } else if (f->last_scan) {
            uint32_t min = (now_ms() - f->last_scan) / 60000;
            if (min == 0) snprintf(stat, sizeof(stat), "%s", _("Recién"));
            else snprintf(stat, sizeof(stat), _("Hace %d min"), (int)min);
        }
    }

    if (force || strcmp(hhmm, f->hhmm) != 0) {
        snprintf(f->hhmm, sizeof(f->hhmm), "%s", hhmm);
        set_mask(f, 0, hhmm, aos_font_huge, 1.3f, TIME_Y, tcol, true);
    }
    if (force || strcmp(date, f->date) != 0) {
        snprintf(f->date, sizeof(f->date), "%s", date);
        set_mask(f, 1, date, aos_font_body, 1.0f, DATE_Y, dcol, true);
    }
    if (force || strcmp(top, f->top_txt) != 0) {
        snprintf(f->top_txt, sizeof(f->top_txt), "%s", top);
        set_mask(f, 2, top, aos_font_body, 1.0f, TOP_Y, dcol, false);
    }
    if (force || strcmp(stat, f->stat_txt) != 0) {
        snprintf(f->stat_txt, sizeof(f->stat_txt), "%s", stat);
        set_mask(f, 3, stat, aos_font_small, 1.0f, STAT_Y, scol, false);
    }
}

static void apply_colours(radar_t *f)
{
    f->c_sweep = fc_hex(f->cfg.sweep);
    f->c_wifi = fc_hex(f->cfg.wifi);
    f->c_bt = fc_hex(f->cfg.bt);
    build_bg(f);
    f->full = true;
}

/* -------------------------------------------------------------------------- */
/* The scans                                                                  */
/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
/* The simulator has no aos_hal_net_scan: a made-up street of networks, each
 * a few dB different every time and the faint ones now and then missing.
 * The names are invented. */
static int sim_net_scan(aos_wifi_ap_t *out, int max)
{
    static const struct { const char *ssid; int rssi; bool secure; } NET[] = {
        { "Casa", -38, true }, { "Casa_5G", -46, true }, { "Fibra-2F81", -61, true },
        { "Depto 4B", -67, true }, { "Invitados", -55, false }, { "Telecentro-91a0", -72, true },
        { "Kiosco", -79, false }, { "DIRECT-7c-Impresora", -58, true }, { "Movistar_44E1", -83, true },
        { "Cafe del barrio", -86, false }, { "TP-Link_3A2C", -75, true }, { "Hotspot de Ana", -64, true },
        { "Oficina", -88, true }, { "Claro_FB12", -91, true },
    };
    static uint32_t seed = 0x1234567u;
    aos_hal_worker_sleep(1800);
    int n = 0;
    for (size_t i = 0; i < sizeof(NET) / sizeof(NET[0]) && n < max; i++) {
        int r = NET[i].rssi + (int)(fc_rand(&seed) % 7) - 3;
        if (r < -85 && fc_rand(&seed) % 3 == 0) continue;
        snprintf(out[n].ssid, sizeof(out[n].ssid), "%s", NET[i].ssid);
        out[n].rssi = r;
        out[n].secure = NET[i].secure;
        n++;
    }
    return n;
}
#define NET_SCAN sim_net_scan
#else
#define NET_SCAN aos_hal_net_scan
#endif

/* In the HAL's worker: the WiFi scan blocks for a couple of seconds. It only
 * fills the face's own array and raises a flag; the LVGL side reads them. */
static void wifi_job(void *arg)
{
    radar_t *f = arg;
    aos_wifi_ap_t *aps = f->aps;
    int n = NET_SCAN(aps, NWIFI);
    for (int i = 0; i < n && i < NWIFI; i++) {
        memcpy(f->wres[i].ssid, aps[i].ssid, sizeof(f->wres[i].ssid));
        f->wres[i].rssi = aps[i].rssi;
        f->wres[i].secure = aps[i].secure;
    }
    f->wn = n;
    f->wdone = true;
}

static void wifi_apply(radar_t *f)
{
    int n = f->wn;
    for (int i = 0; i < n; i++) {
        /* a network with several access points is one blip: the strongest */
        bool dup = false;
        for (int j = 0; j < i; j++) {
            if (strcmp(f->wres[j].ssid, f->wres[i].ssid) == 0) {
                dup = true;
                if (f->wres[i].rssi > f->wres[j].rssi) f->wres[j].rssi = f->wres[i].rssi;
            }
        }
        f->wres[i].secure = f->wres[i].secure && !dup;
        if (dup) f->wres[i].ssid[0] = '\0';
    }
    for (int i = 0; i < n; i++) {
        if (!f->wres[i].ssid[0]) continue;
        uint32_t key = fnv((const uint8_t *)f->wres[i].ssid, (int)strlen(f->wres[i].ssid)) ^ 0x5A5A5A5Au;
        blip_t *b = find(f, key);
        if (b) update(f, b, f->wres[i].rssi, K_WIFI);
        else add(f, key, SRC_WIFI, K_WIFI, f->wres[i].rssi);
    }
    if (n >= 0) sweep_out(f, SRC_WIFI);
}

static void ble_read(radar_t *f)
{
    for (int round = 0; round < 8; round++) {
        int n = aos_hal_ble_scan_read(f->rx, (int)(sizeof(f->rx) / sizeof(f->rx[0])));
        if (n <= 0) break;
        for (int i = 0; i < n; i++) {
            const aos_ble_adv_t *a = &f->rx[i];
            uint32_t key = fnv(a->addr, 6);
            int kind = classify(a);
            blip_t *b = find(f, key);
            if (!b) {
                b = add(f, key, SRC_BT, kind < 0 ? K_OTHER : kind, a->rssi);
                if (!b) continue;
                b->rsum = a->rssi;
                b->rcount = 1;
                continue;
            }
            if (b->gen != f->gen) {
                b->gen = f->gen;
                b->dying = false;
                b->rsum = 0;
                b->rcount = 0;
            }
            b->rsum += a->rssi;
            b->rcount++;
            if (kind >= 0 && kind != b->kind && (b->kind == K_OTHER || b->kind == K_TAG)) {
                update(f, b, b->rssi, kind);
            }
        }
    }
}

/* The window closed: each device at its average signal. */
static void ble_apply(radar_t *f, bool whole)
{
    for (int i = 0; i < NBLIP; i++) {
        blip_t *b = &f->blip[i];
        if (b->used && b->src == SRC_BT && b->gen == f->gen && b->rcount) {
            update(f, b, (int)(b->rsum / (int32_t)b->rcount), b->kind);
        }
    }
    if (whole) sweep_out(f, SRC_BT);
}

static void poll_cb(lv_timer_t *t);

static void scan_end(radar_t *f)
{
    if (f->poll) {
        lv_timer_delete(f->poll);
        f->poll = NULL;
    }
    f->state = SC_IDLE;
    f->last_scan = now_ms();
    if (!f->last_scan) f->last_scan = 1;
    texts(f, false);
}

static bool ble_begin(radar_t *f)
{
    if (!(f->cfg.show & SRC_BT) || !aos_hal_bt_enabled() || f->aborted) {
        return false;
    }
    /* an older scan of someone else's: leave it alone */
    if (aos_hal_ble_scanning()) {
        return false;
    }
    if (!aos_hal_ble_scan_start(false, BLE_DUTY)) {
        return false;
    }
    /* what was in the ring before is not ours to show */
    while (aos_hal_ble_scan_read(f->rx, (int)(sizeof(f->rx) / sizeof(f->rx[0]))) > 0) {
    }
    f->started_ble = true;
    f->state = SC_BLE;
    f->phase_t0 = now_ms();
    return true;
}

static void scan_start(radar_t *f)
{
    if (f->state != SC_IDLE) return;
    f->gen++;
    f->aborted = false;
    f->wake = false;
    f->state = SC_IDLE;
    if ((f->cfg.show & SRC_WIFI) && aos_hal_net_enabled()) {
        f->wdone = false;
        f->wn = 0;
        if (aos_hal_worker_start("radar", wifi_job, f, 6144)) {
            f->started_worker = true;
            f->state = SC_WIFI;
            f->phase_t0 = now_ms();
        }
    }
    if (f->state == SC_IDLE) {
        ble_begin(f);
    }
    if (f->state == SC_IDLE) {
        /* nothing could start (both radios off, or the worker busy) */
        f->last_scan = now_ms() | 1;
        texts(f, false);
        return;
    }
    f->poll = lv_timer_create(poll_cb, POLL_MS, f);
    texts(f, false);
}

/* While a scan runs: collect, and cut it short when the face is not what
 * the screen shows (dimmed, an app, the launcher, the control centre). */
static void poll_cb(lv_timer_t *t)
{
    radar_t *f = lv_timer_get_user_data(t);
    if (!f) return;
    if (!aos_watchface_live() || f->k.aod) {
        f->aborted = true;
    }
    if (f->state == SC_WIFI) {
        if (!f->wdone) return;      /* the worker cannot be hurried */
        aos_hal_worker_stop();
        f->started_worker = false;
        if (f->wn >= 0) wifi_apply(f);
        if (!ble_begin(f)) {
            scan_end(f);
        }
        return;
    }
    if (f->state == SC_BLE) {
        ble_read(f);
        bool done = now_ms() - f->phase_t0 >= BLE_MS;
        if (done || f->aborted) {
            aos_hal_ble_scan_stop();
            f->started_ble = false;
            ble_apply(f, done);
            scan_end(f);
        }
    }
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    radar_t *f = ctx;
    if (!f || f->k.aod) {
        return;
    }
    f->acc += dt_ms;
    if (!f->cfg.smooth && f->acc < STEP_MS - 10) {
        return;
    }
    uint32_t ms = LV_MIN(f->acc, 250u);
    f->acc = 0;
    /* a scan is due: on waking (if the last is a minute old) or every
     * 'intervalo' minutes while lit */
    if (f->state == SC_IDLE) {
        uint32_t up = now_ms(), since = up - f->last_scan;
        bool due = !f->last_scan
                || (f->wake && since >= WAKE_GAP_MS)
                || (f->cfg.interval_min && since >= (uint32_t)f->cfg.interval_min * 60000u);
        f->wake = false;
        if (due) scan_start(f);
    }
    uint16_t from = (uint16_t)(f->sweep >> 16);
    f->sweep += (uint32_t)(((uint64_t)ms << 32) / TURN_MS);
    pass(f, from);
    render(f);
}

static void *create(lv_obj_t *root)
{
    radar_t *f = lv_malloc_zeroed(sizeof(radar_t));
    if (!f) {
        return NULL;
    }
    f->bg = malloc(FC_SW * FC_SH * sizeof(uint16_t));     /* PSRAM, 82 KB */
    f->ang = malloc(FC_SW * FC_SH * sizeof(uint16_t));    /* 82 KB */
    if (!f->bg || !f->ang || !fk_init(&f->k, root, "radar")) {
        free(f->bg);
        free(f->ang);
        lv_free(f);
        return NULL;
    }
    cfg_load(f);
    f->cfg_ms = now_ms();
    f->sweep = 49152u << 16;        /* straight up */
#ifdef AOS_SIM_BUILTIN
    const char *s = getenv("RADAR_SWEEP");
    if (s) f->sweep = (uint32_t)((49152 + (int)(atof(s) / 360.0 * 65536)) & 0xFFFF) << 16;
#endif
    build_geometry(f);
    apply_colours(f);
    f->wake = true;
    texts(f, true);
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    radar_t *f = ctx;
    if (!f) {
        return;
    }
    uint32_t up = now_ms();
    if (!f->k.aod && up - f->cfg_ms > 10000) {
        f->cfg_ms = up;
        uint8_t show = f->cfg.show;
        if (cfg_load(f)) {
            if (!(f->cfg.show & SRC_WIFI) && (show & SRC_WIFI)) drop_src(f, SRC_WIFI);
            if (!(f->cfg.show & SRC_BT) && (show & SRC_BT)) drop_src(f, SRC_BT);
            /* a source just turned on is looked for at once */
            if (f->cfg.show & ~show) f->last_scan = 0;
            apply_colours(f);
            texts(f, true);
            render(f);
            return;
        }
    }
    texts(f, false);
}

static void set_aod(void *ctx, bool aod)
{
    radar_t *f = ctx;
    if (!f || f->k.aod == aod) {
        return;
    }
    f->k.aod = aod;
    if (aod) {
        f->aborted = true;          /* the poll timer winds the scan down */
    } else {
        f->cfg_ms = now_ms();
        cfg_load(f);
        f->acc = 0;
        f->wake = true;
    }
    apply_colours(f);
    texts(f, true);
    render(f);
}

/* A tap asks for a scan now. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    radar_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP || f->k.aod) {
        return false;                    /* the long press opens the picker */
    }
    if (f->state == SC_IDLE && (!f->last_scan || now_ms() - f->last_scan >= TAP_GAP_MS)) {
        scan_start(f);
    }
    return true;
}

static void destroy(void *ctx)
{
    radar_t *f = ctx;
    if (!f) {
        return;
    }
    if (f->poll) {
        lv_timer_delete(f->poll);
        f->poll = NULL;
    }
    if (f->started_ble) {
        aos_hal_ble_scan_stop();
    }
    if (f->started_worker) {
        /* the module goes right after this: the worker must be out of its
         * code first. aos_hal_net_scan cannot be interrupted; it takes a
         * couple of seconds at most. */
        for (int waited = 0; !f->wdone && waited < 8000; waited += 10) {
            aos_hal_worker_sleep(10);
        }
        aos_hal_worker_stop();
    }
    fk_deinit(&f->k);
    free(f->bg);
    free(f->ang);
    lv_free(f);
}

static bool radar_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Radar de redes");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    /* "smoother" decides the host's rate: read when the face is mounted */
    char txt[256];
    cfg_t c;
    cfg_read(txt, sizeof(txt));
    cfg_parse(txt, &c);
    face->frame_ms = c.smooth ? SMOOTH_MS : STEP_MS;
    return true;
}

AOS_FACE_ENTRY(radar_get);
