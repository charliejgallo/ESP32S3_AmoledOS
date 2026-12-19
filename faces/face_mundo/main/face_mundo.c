/*
 * AmoledOS - World: a map of the world with the day and the night on it, the
 * time here and in two other cities.
 *
 * The map is equirectangular, the screen's width (368 x 184, a pixel a
 * little under a degree), centred on your longitude or on Greenwich. Over it
 * the night: the Sun's position worked out from the clock (luna_astro.h, the
 * Moon face's, Paul Schlyter's theory), and for every pixel its height over
 * the horizon there, so the line between day and night is where it really
 * is today, curved by the season, with the twilight as a soft band from
 * 1 degree over the horizon to 10 under. On the night side the cities light
 * up. The point under the Sun is a small sun; your place, the Clima app's
 * (clima_lat, clima_lon), is a ring; the two cities are dots in their
 * colours. Without a place there is no ring and the map centres on
 * Greenwich.
 *
 * Under the map the two cities chosen on its page: the name in its colour,
 * the time there and how far it is from yours ("+4 h", "tomorrow"). The
 * watch has one time zone, the system's, and this face never touches it:
 * each city carries its own POSIX TZ string from the page and mundo_tz.h
 * works its offset out, summer time included.
 *
 * The coastlines, the land's colours and the lights are Natural Earth's
 * (public domain), rasterised on the Mac by tools/gen_map.py into
 * mundo_map.h: 45 KB of run-length coded layers in the .so. They are
 * decoded once, when the face is mounted, into a day picture and a night
 * picture in PSRAM, for the style and the colours of the page: realistic
 * (Natural Earth's colours, the lights warm), minimal (a grid of dots) or
 * neon (glowing coastlines). Every minute the two are blended along the
 * terminator into the canvas: a few milliseconds and one redraw of the map's
 * rows, nothing in between. There is no frame().
 *
 * Settings: face_mundo.cfg beside the face, key=value lines written by its
 * page (`estilo`, `mar`, `tierra`, `luces`, `marca`, `ver_luces`, `centro`,
 * `c1`, `c2`; web/face_mundo.html says what each is). Read when the face is
 * made, when the screen lights and every 10 s while it is lit.
 *
 * Dimmed: no map, the times in grey.
 *
 * In the simulator, MUNDO_FECHA="2026-06-21 12:00" (UTC) shows that moment
 * and MUNDO_POS="lat,lon" (or "no") stands for the Clima's place; getenv()
 * is NULL on the board.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "mundo_map.h"
#include "mundo_tz.h"
/* the Sun, the same code the Moon face uses */
#include "../../face_luna/main/luna_astro.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FACE_ID     "face.mundo"
#define CFG_FILE    "face_mundo.cfg"

#define W           AOS_SCREEN_W
#define MAP_Y       150                 /* the map's top row on the screen */

#define TIME_Y      30
#define DATE_CY     125
#define CITY_NAME_CY 354
#define CITY_TIME_CY 384
#define CITY_INFO_CY 412

/* the twilight, in the sine of the Sun's height: full day above +1 degree,
 * full night under -10 */
#define TW_DAY      0.01745f
#define TW_NIGHT    (-0.17365f)

enum { ST_REAL = 0, ST_MINI, ST_NEON, ST_N };

static const char *const STYLE_KEY[ST_N] = { "realista", "minimalista", "neon" };

/* each style's colours when the page has given none: sea, land, lights, mark */
static const uint32_t STYLE_DEF[ST_N][4] = {
    { 0x0B2D5B, 0x9BB07A, 0xFFC35A, 0xFF453A },
    { 0x1B2331, 0xE6E6E6, 0xFFB54A, 0xFF453A },
    { 0x000000, 0x00E5FF, 0xFF2BD6, 0x7CFF4F },
};

/* the two cities' colours, on the map and under it */
static const uint32_t CITY_COL[2] = { 0x5AC8FA, 0xFFB340 };

typedef struct {
    bool    set;
    char    name[32];
    float   lat, lon;
    char    tzs[64];
    tz_t    tz;
} city_t;

typedef struct {
    int      style;
    uint32_t sea, land, lights, mark;
    bool     show_lights;
    bool     centre_home;
    city_t   city[2];
} cfg_t;

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    lv_obj_t  *time, *date;
    lv_obj_t  *cname[2], *ctime[2], *cinfo[2];

    uint16_t  *px;                      /* the canvas, MAP_W x MAP_H, PSRAM */
    uint16_t  *day, *night;             /* the two pictures, the same size */
    uint8_t   *land;                    /* how much of each pixel is land, 0..15 */
    float      sinlat[MAP_H], coslat[MAP_H];

    cfg_t      cfg;
    char       cfg_sig[512];
    uint32_t   cfg_ms;

    bool       aod;
    bool       have_home;
    float      lat, lon;
    char       place[40];
    int        shift;                   /* map columns: the centre's longitude */
    bool       built;                   /* day and night match cfg and shift */

    int32_t    tshift;                  /* MUNDO_FECHA: seconds added to the clock */
    int64_t    drawn_min;               /* the unix minute the map shows */
    char       txt[8][48];
} mundo_t;

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static int64_t now_t(const mundo_t *m)
{
    return (int64_t)time(NULL) + m->tshift;
}

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

typedef struct {
    float r, g, b;
} rgbf_t;

static rgbf_t hexf(uint32_t h)
{
    return (rgbf_t){ (float)((h >> 16) & 255), (float)((h >> 8) & 255), (float)(h & 255) };
}

static rgbf_t mixf(rgbf_t a, rgbf_t b, float t)
{
    return (rgbf_t){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

static rgbf_t scalef(rgbf_t a, float k)
{
    return (rgbf_t){ a.r * k, a.g * k, a.b * k };
}

static rgbf_t addf(rgbf_t a, rgbf_t b, float k)
{
    return (rgbf_t){ a.r + b.r * k, a.g + b.g * k, a.b + b.b * k };
}

static uint16_t to565(rgbf_t c)
{
    int r = c.r < 0 ? 0 : c.r > 255 ? 255 : (int)(c.r + 0.5f);
    int g = c.g < 0 ? 0 : c.g > 255 ? 255 : (int)(c.g + 0.5f);
    int b = c.b < 0 ? 0 : c.b > 255 ? 255 : (int)(c.b + 0.5f);
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static uint16_t hex565(uint32_t h)
{
    return to565(hexf(h));
}

/* a over b, a in 0..255 */
static inline uint16_t mix565(uint16_t b, uint16_t a_col, uint32_t a)
{
    if (a == 0) {
        return b;
    }
    if (a >= 255) {
        return a_col;
    }
    uint32_t rb = b & 0xF81F, gb = b & 0x07E0;
    uint32_t ra = a_col & 0xF81F, ga = a_col & 0x07E0;
    uint32_t k = (a + 4) >> 3;
    uint32_t r = (rb + (((ra - rb) * k) >> 5)) & 0xF81F;
    uint32_t g = (gb + (((ga - gb) * k) >> 5)) & 0x07E0;
    return (uint16_t)(r | g);
}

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

/* "Name|lat|lon|POSIX TZ" */
static bool parse_city(char *v, city_t *c)
{
    char *f[4];
    int n = 0;
    f[n++] = v;
    for (char *p = v; *p && n < 4; p++) {
        if (*p == '|') {
            *p = '\0';
            f[n++] = p + 1;
        }
    }
    if (n != 4 || !f[0][0]) {
        return false;
    }
    city_t t = { 0 };
    snprintf(t.name, sizeof(t.name), "%s", f[0]);
    t.lat = strtof(f[1], NULL);
    t.lon = strtof(f[2], NULL);
    snprintf(t.tzs, sizeof(t.tzs), "%s", f[3]);
    t.tz = tz_parse(t.tzs);
    if (!t.tz.ok || t.lat < -90 || t.lat > 90 || t.lon < -180 || t.lon > 180) {
        return false;
    }
    t.set = true;
    *c = t;
    return true;
}

static void city_default(city_t *c, int i)
{
    /* Madrid and Tokyo until the page chooses */
    static const struct { const char *name; float lat, lon; const char *tz; } D[2] = {
        { N_("Madrid"), 40.42f, -3.70f, "CET-1CEST,M3.5.0,M10.5.0/3" },
        { N_("Tokio"), 35.68f, 139.69f, "JST-9" },
    };
    memset(c, 0, sizeof(*c));
    snprintf(c->name, sizeof(c->name), "%s", _(D[i].name));
    c->lat = D[i].lat;
    c->lon = D[i].lon;
    snprintf(c->tzs, sizeof(c->tzs), "%s", D[i].tz);
    c->tz = tz_parse(c->tzs);
    c->set = true;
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
    memset(c, 0, sizeof(*c));
    c->style = ST_REAL;
    c->show_lights = true;
    c->centre_home = true;
    bool have[4] = { false };
    uint32_t col[4] = { 0 };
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
            const char *k = line;
            char *v = eq + 1;
            if (strcmp(k, "estilo") == 0) {
                for (int s = 0; s < ST_N; s++) {
                    if (strcmp(v, STYLE_KEY[s]) == 0) c->style = s;
                }
            } else if (strcmp(k, "mar") == 0) {
                have[0] = parse_hex(v, &col[0]);
            } else if (strcmp(k, "tierra") == 0) {
                have[1] = parse_hex(v, &col[1]);
            } else if (strcmp(k, "luces") == 0) {
                have[2] = parse_hex(v, &col[2]);
            } else if (strcmp(k, "marca") == 0) {
                have[3] = parse_hex(v, &col[3]);
            } else if (strcmp(k, "ver_luces") == 0) {
                c->show_lights = atoi(v) != 0;
            } else if (strcmp(k, "centro") == 0) {
                c->centre_home = strcmp(v, "greenwich") != 0;
            } else if (strcmp(k, "c1") == 0) {
                parse_city(v, &c->city[0]);
            } else if (strcmp(k, "c2") == 0) {
                parse_city(v, &c->city[1]);
            }
        }
        line = next;
    }
    uint32_t *dst[4] = { &c->sea, &c->land, &c->lights, &c->mark };
    for (int i = 0; i < 4; i++) {
        *dst[i] = have[i] ? col[i] : STYLE_DEF[c->style][i];
    }
    for (int i = 0; i < 2; i++) {
        if (!c->city[i].set) city_default(&c->city[i], i);
    }
}

/* Whether the file differs from the one read last time. */
static bool cfg_load(mundo_t *m)
{
    char txt[512];
    cfg_read(txt, sizeof(txt));
    if (m->cfg_sig[0] && strcmp(txt[0] ? txt : "-", m->cfg_sig) == 0) {
        return false;
    }
    snprintf(m->cfg_sig, sizeof(m->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &m->cfg);
    return true;
}

/* The Clima app's place. Whether it changed. */
static bool place_load(mundo_t *m)
{
    bool had = m->have_home;
    float lat = m->lat, lon = m->lon;
    int32_t ilat = 0, ilon = 0;
    const char *pos = getenv("MUNDO_POS");
    float flat, flon;
    m->place[0] = '\0';
    if (pos && sscanf(pos, "%f,%f", &flat, &flon) == 2) {
        m->have_home = true;
        m->lat = flat;
        m->lon = flon;
    } else if (pos) {
        m->have_home = false;
    } else if (aos_hal_pref_get_i32("clima_lat", &ilat) && aos_hal_pref_get_i32("clima_lon", &ilon)) {
        m->have_home = true;
        m->lat = (float)ilat / 10000.0f;
        m->lon = (float)ilon / 10000.0f;
        aos_hal_pref_get_str("clima_city", m->place, sizeof(m->place));
    } else {
        m->have_home = false;
    }
    return had != m->have_home || lat != m->lat || lon != m->lon;
}

/* -------------------------------------------------------------------------- */
/* The map's layers                                                           */
/* -------------------------------------------------------------------------- */

/* PackBits, as gen_map.py writes it, one byte at a time */
typedef struct {
    const uint8_t *p;
    int            lit, rep;
    uint8_t        v;
} rle_t;

static inline uint8_t rle_next(rle_t *r)
{
    if (r->rep) {
        r->rep--;
        return r->v;
    }
    if (r->lit) {
        r->lit--;
        return *r->p++;
    }
    uint8_t c = *r->p++;
    if (c < 128) {
        r->lit = c;
        return *r->p++;
    }
    r->rep = c - 126;
    r->v = *r->p++;
    return r->v;
}

static void rle_all(const uint8_t *src, uint8_t *dst)
{
    rle_t r = { src, 0, 0, 0 };
    for (int i = 0; i < MAP_W * MAP_H; i++) {
        dst[i] = rle_next(&r);
    }
}

/* the source column of a screen column */
static inline int src_x(const mundo_t *m, int x)
{
    int s = x + m->shift;
    s %= MAP_W;
    return s < 0 ? s + MAP_W : s;
}

static float centre_lon(const mundo_t *m)
{
    return (m->cfg.centre_home && m->have_home) ? m->lon : 0.0f;
}

static void set_shift(mundo_t *m)
{
    float c = centre_lon(m);
    int s = (int)floorf((c + 180.0f) / 360.0f * MAP_W + 0.5f) - MAP_W / 2;
    if (s != m->shift) {
        m->shift = s;
        m->built = false;
    }
}

static void build_real(mundo_t *m, const uint8_t *tint, const uint8_t *li)
{
    rgbf_t sea = hexf(m->cfg.sea), lights = hexf(m->cfg.lights);
    rgbf_t sea_n = scalef(sea, 0.16f);
    rgbf_t night_tint = hexf(0x060B1C);
    for (int y = 0; y < MAP_H; y++) {
        /* the ocean a touch darker towards the poles, as the eye expects */
        float lat_k = 1.0f - 0.25f * fabsf((float)y - MAP_H / 2.0f) / (MAP_H / 2.0f);
        rgbf_t sea_d = scalef(sea, lat_k);
        for (int x = 0; x < MAP_W; x++) {
            int s = y * MAP_W + src_x(m, x), i = y * MAP_W + x;
            float a = m->land[s] / 15.0f;
            rgbf_t lc = tint[s] ? hexf(MAP_PAL[tint[s] - 1]) : hexf(0x8C9A70);
            rgbf_t land_d = scalef(lc, 0.80f);
            rgbf_t land_n = mixf(scalef(lc, 0.10f), night_tint, 0.5f);
            rgbf_t d = mixf(sea_d, land_d, a);
            rgbf_t n = mixf(sea_n, land_n, a);
            if (m->cfg.show_lights && li[s]) {
                float k = li[s] / 15.0f;
                n = addf(n, lights, k * (0.55f + 0.45f * k));
            }
            m->day[i] = to565(d);
            m->night[i] = to565(n);
        }
    }
}

/* A grid of dots every 4 pixels, a dot where its cell is mostly land. */
static void build_mini(mundo_t *m, const uint8_t *li)
{
    rgbf_t sea = hexf(m->cfg.sea), land = hexf(m->cfg.land), lights = hexf(m->cfg.lights);
    rgbf_t sea_n = scalef(sea, 0.25f);
    /* a dot's coverage at each of the cell's 16 pixels, radius 1.3 */
    float cov[16];
    for (int j = 0; j < 4; j++) {
        for (int i = 0; i < 4; i++) {
            float dx = i + 0.5f - 2.0f, dy = j + 0.5f - 2.0f;
            float c = 1.3f - sqrtf(dx * dx + dy * dy) + 0.5f;
            cov[j * 4 + i] = c < 0 ? 0 : c > 1 ? 1 : c;
        }
    }
    for (int cy = 0; cy < MAP_H / 4; cy++) {
        for (int cx = 0; cx < MAP_W / 4; cx++) {
            int sum = 0, lmax = 0;
            for (int j = 0; j < 4; j++) {
                for (int i = 0; i < 4; i++) {
                    int s = (cy * 4 + j) * MAP_W + src_x(m, cx * 4 + i);
                    sum += m->land[s];
                    if (li[s] > lmax) lmax = li[s];
                }
            }
            bool is_land = sum >= 16 * 15 / 2;
            rgbf_t dd = land;
            rgbf_t dn = scalef(land, 0.20f);
            /* a cell lights only for a town of some size: the faint ones
             * would turn every dot of Europe and India */
            if (m->cfg.show_lights && lmax >= 5) {
                float k = (lmax - 4) / 11.0f;
                dn = mixf(dn, lights, 0.2f + 0.8f * k);
            }
            for (int j = 0; j < 4; j++) {
                for (int i = 0; i < 4; i++) {
                    int p = (cy * 4 + j) * MAP_W + cx * 4 + i;
                    float a = is_land ? cov[j * 4 + i] : 0;
                    m->day[p] = to565(mixf(sea, dd, a));
                    m->night[p] = to565(mixf(sea_n, dn, a));
                }
            }
        }
    }
}

/* Glowing coastlines: the edge of the land's coverage, and a blur of it. */
static void build_neon(mundo_t *m, const uint8_t *li)
{
    rgbf_t sea = hexf(m->cfg.sea), land = hexf(m->cfg.land), lights = hexf(m->cfg.lights);
    uint8_t *edge = malloc(MAP_W * MAP_H);
    uint16_t *tmp = malloc(MAP_W * MAP_H * sizeof(uint16_t));
    if (!edge || !tmp) {
        free(edge);
        free(tmp);
        return;
    }
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            int c = m->land[y * MAP_W + src_x(m, x)];
            int e = 0;
            static const int8_t N4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int k = 0; k < 4; k++) {
                int yy = y + N4[k][1];
                if (yy < 0 || yy >= MAP_H) continue;
                int d = c - m->land[yy * MAP_W + src_x(m, x + N4[k][0])];
                if (d < 0) d = -d;
                if (d > e) e = d;
            }
            edge[y * MAP_W + x] = (uint8_t)(e * 17);
        }
    }
    /* a 5x5 box blur, in two passes (wrapping round the sides) */
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            int s = 0;
            for (int k = -2; k <= 2; k++) s += edge[y * MAP_W + (x + k + MAP_W) % MAP_W];
            tmp[y * MAP_W + x] = (uint16_t)s;
        }
    }
    for (int y = 0; y < MAP_H; y++) {
        for (int x = 0; x < MAP_W; x++) {
            int s = 0;
            for (int k = -2; k <= 2; k++) {
                int yy = y + k;
                if (yy >= 0 && yy < MAP_H) s += tmp[yy * MAP_W + x];
            }
            int i = y * MAP_W + x;
            float e = edge[i] / 255.0f;
            float g = s / (25.0f * 255.0f);
            float a = m->land[y * MAP_W + src_x(m, x)] / 15.0f;
            rgbf_t base_d = mixf(sea, land, 0.10f * a);
            rgbf_t base_n = mixf(scalef(sea, 0.5f), land, 0.035f * a);
            rgbf_t d = addf(addf(base_d, land, e * 0.95f), land, g * 0.9f);
            rgbf_t n = addf(addf(base_n, land, e * 0.32f), land, g * 0.25f);
            int sl = li[y * MAP_W + src_x(m, x)];
            if (m->cfg.show_lights && sl) {
                float k = sl / 15.0f;
                n = addf(n, lights, k * (0.5f + 0.5f * k));
            }
            m->day[i] = to565(d);
            m->night[i] = to565(n);
        }
    }
    free(edge);
    free(tmp);
}

static void build_layers(mundo_t *m)
{
    uint8_t *tint = m->cfg.style == ST_REAL ? malloc(MAP_W * MAP_H) : NULL;
    uint8_t *li = malloc(MAP_W * MAP_H);
    if (!li || (m->cfg.style == ST_REAL && !tint)) {
        free(tint);
        free(li);
        return;
    }
    rle_all(MAP_LIGHTS, li);
    if (tint) {
        rle_all(MAP_TINT, tint);
        build_real(m, tint, li);
    } else if (m->cfg.style == ST_MINI) {
        build_mini(m, li);
    } else {
        build_neon(m, li);
    }
    free(tint);
    free(li);
    m->built = true;
}

/* -------------------------------------------------------------------------- */
/* Every minute: day and night along the terminator, and the marks            */
/* -------------------------------------------------------------------------- */

static void blend_px(uint16_t *px, int x, int y, uint16_t col, float a)
{
    if (x < 0 || y < 0 || x >= MAP_W || y >= MAP_H || a <= 0) {
        return;
    }
    uint16_t *p = &px[y * MAP_W + x];
    *p = mix565(*p, col, (uint32_t)(a > 1 ? 255 : a * 255));
}

/* A disc with a soft edge; 'glow' adds a halo that fades to 'r' + glow. */
static void disc(uint16_t *px, float cx, float cy, float r, float glow, uint16_t col, float alpha)
{
    float R = r + glow + 1;
    for (int y = (int)floorf(cy - R); y <= (int)ceilf(cy + R); y++) {
        for (int x = (int)floorf(cx - R); x <= (int)ceilf(cx + R); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float a = r - d + 0.5f;
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            if (glow > 0 && d < r + glow) {
                float g = 1.0f - (d - r) / glow;
                if (g > 1) g = 1;
                g = g * g * 0.55f;
                if (g > a) a = g;
            }
            blend_px(px, x, y, col, a * alpha);
        }
    }
}

static void ring(uint16_t *px, float cx, float cy, float r, float w, uint16_t col, float alpha)
{
    float R = r + w + 1;
    for (int y = (int)floorf(cy - R); y <= (int)ceilf(cy + R); y++) {
        for (int x = (int)floorf(cx - R); x <= (int)ceilf(cx + R); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
            float a = w / 2 - d + 0.5f;
            blend_px(px, x, y, col, (a < 0 ? 0 : a > 1 ? 1 : a) * alpha);
        }
    }
}

/* where a longitude and latitude fall on the canvas */
static void map_xy(const mundo_t *m, float lon, float lat, float *x, float *y)
{
    float sx = (lon + 180.0f) / 360.0f * MAP_W - (float)m->shift;
    sx = fmodf(sx, (float)MAP_W);
    if (sx < 0) sx += MAP_W;
    *x = sx;
    *y = (90.0f - lat) / 180.0f * MAP_H;
}

static void draw_map(mundo_t *m, int64_t t)
{
    if (!m->built) {
        build_layers(m);
        if (!m->built) return;
    }
    la_t d = la_at((time_t)t);
    la_pos_t sun;
    la_sun(d, &sun);
    float sslon = la_norm(sun.ra - la_gmst(d) + 180.0f) - 180.0f;
    float sd = la_sin(sun.dec), cd = la_cos(sun.dec);

    float cosh_x[MAP_W];
    for (int x = 0; x < MAP_W; x++) {
        float lon = -180.0f + (src_x(m, x) + 0.5f) * 360.0f / MAP_W;
        cosh_x[x] = la_cos(lon - sslon);
    }
    /* the light's weight, 0..255, smoothstepped over the twilight; and the
     * band where the dusk is coloured (realistic: warm; neon: the lights') */
    static uint8_t w_lut[256], band_lut[256];
    static bool luts;
    if (!luts) {
        for (int k = 0; k < 256; k++) {
            float u = k / 255.0f;
            w_lut[k] = (uint8_t)(u * u * (3 - 2 * u) * 255 + 0.5f);
            float sh = TW_NIGHT + u * (TW_DAY - TW_NIGHT);
            float b = 1.0f - fabsf(sh - (-0.035f)) / 0.07f;     /* around -2 degrees */
            band_lut[k] = (uint8_t)(b > 0 ? b * b * 255 : 0);
        }
        luts = true;
    }
    uint16_t band_col = 0;
    uint32_t band_max = 0;
    if (m->cfg.style == ST_REAL) {
        band_col = hex565(0xFF8A3D);
        band_max = 70;
    } else if (m->cfg.style == ST_NEON) {
        band_col = hex565(m->cfg.lights);
        band_max = 60;
    }
    const float inv = 255.0f / (TW_DAY - TW_NIGHT);
    for (int y = 0; y < MAP_H; y++) {
        float A = m->sinlat[y] * sd, B = m->coslat[y] * cd;
        /* the coloured dusk fades towards the poles, where the map
         * stretches it into a band along the edge (at an equinox both poles
         * are in twilight all day) */
        uint32_t bmax = (uint32_t)(band_max * m->coslat[y]);
        uint16_t *row = m->px + y * MAP_W;
        const uint16_t *dr = m->day + y * MAP_W, *nr = m->night + y * MAP_W;
        for (int x = 0; x < MAP_W; x++) {
            float sh = A + B * cosh_x[x];
            int k = (int)((sh - TW_NIGHT) * inv);
            uint16_t c;
            if (k <= 0) {
                c = nr[x];
            } else if (k >= 255) {
                c = dr[x];
            } else {
                c = mix565(nr[x], dr[x], w_lut[k]);
                if (bmax) c = mix565(c, band_col, band_lut[k] * bmax / 255);
            }
            row[x] = c;
        }
    }

    /* the point under the Sun */
    float x, y;
    map_xy(m, sslon, sun.dec, &x, &y);
    disc(m->px, x, y, 3.2f, 8.0f, hex565(0xFFE27A), 1.0f);
    disc(m->px, x, y, 2.2f, 0, hex565(0xFFFFFF), 0.8f);
    /* the two cities */
    for (int i = 0; i < 2; i++) {
        const city_t *c = &m->cfg.city[i];
        map_xy(m, c->lon, c->lat, &x, &y);
        disc(m->px, x, y, 3.6f, 0, 0x0000, 0.6f);
        disc(m->px, x, y, 2.4f, 0, hex565(CITY_COL[i]), 1.0f);
    }
    /* yours, last, on top */
    if (m->have_home) {
        map_xy(m, m->lon, m->lat, &x, &y);
        uint16_t mk = hex565(m->cfg.mark);
        ring(m->px, x, y, 6.0f, 3.4f, 0x0000, 0.55f);
        ring(m->px, x, y, 6.0f, 1.6f, mk, 1.0f);
        disc(m->px, x, y, 1.8f, 0, mk, 1.0f);
    }
    lv_obj_invalidate(m->canvas);
}

/* -------------------------------------------------------------------------- */
/* The texts                                                                  */
/* -------------------------------------------------------------------------- */

static void set_text(mundo_t *m, int i, lv_obj_t *label, const char *s)
{
    if (strcmp(m->txt[i], s) != 0) {
        snprintf(m->txt[i], sizeof(m->txt[i]), "%s", s);
        lv_label_set_text(label, s);
    }
}

/* The offset of the system's zone at t, seconds east, from the C library's
 * local time: the watch's own zone, read and never set. */
static int32_t home_offset(int64_t t)
{
    time_t tt = (time_t)t;
    struct tm lt;
    localtime_r(&tt, &lt);
    int64_t local = (int64_t)tz_days(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400
                    + lt.tm_hour * 3600 + lt.tm_min * 60 + lt.tm_sec;
    return (int32_t)(local - t);
}

static void city_info(char *out, size_t n, int32_t diff, int dday)
{
    char hours[24];
    int32_t a = diff < 0 ? -diff : diff;
    int h = a / 3600, mi = a / 60 % 60;
    if (diff == 0) {
        snprintf(hours, sizeof(hours), "%s", _("misma hora"));
    } else if (mi) {
        snprintf(hours, sizeof(hours), "%c%d:%02d h", diff < 0 ? '-' : '+', h, mi);
    } else {
        snprintf(hours, sizeof(hours), "%c%d h", diff < 0 ? '-' : '+', h);
    }
    if (dday > 0) {
        snprintf(out, n, "%s · %s", hours, _("mañana"));
    } else if (dday < 0) {
        snprintf(out, n, "%s · %s", hours, _("ayer"));
    } else {
        snprintf(out, n, "%s", hours);
    }
}

static void texts(mundo_t *m, int64_t t)
{
    int32_t hoff = home_offset(t);
    int hh, mm;
    int32_t hday = tz_local(t, hoff, &hh, &mm);
    char buf[64];
    snprintf(buf, sizeof(buf), "%02d:%02d", hh, mm);
    set_text(m, 0, m->time, buf);

    int32_t y, mo, dd;
    tz_civil(hday, &y, &mo, &dd);
    int wday = (int)(((hday % 7) + 11) % 7);
    if (m->have_home && m->place[0] && !m->aod) {
        snprintf(buf, sizeof(buf), "%s %d · %s", aos_day_name(wday), (int)dd, m->place);
    } else {
        snprintf(buf, sizeof(buf), "%s %d", aos_day_name(wday), (int)dd);
    }
    set_text(m, 1, m->date, buf);

    for (int i = 0; i < 2; i++) {
        const city_t *c = &m->cfg.city[i];
        int32_t off = tz_offset(&c->tz, t);
        int ch, cm;
        int32_t cday = tz_local(t, off, &ch, &cm);
        set_text(m, 2 + i, m->cname[i], c->name);
        snprintf(buf, sizeof(buf), "%02d:%02d", ch, cm);
        set_text(m, 4 + i, m->ctime[i], buf);
        city_info(buf, sizeof(buf), off - hoff, (int)(cday - hday));
        set_text(m, 6 + i, m->cinfo[i], buf);
    }
}

static void colours(mundo_t *m)
{
    bool aod = m->aod;
    lv_obj_set_style_text_color(m->time, lv_color_hex(aod ? 0x9A9A9A : 0xFFFFFF), 0);
    lv_obj_set_style_text_color(m->date, lv_color_hex(aod ? 0x6A6A6A : 0x9AA3B2), 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_text_color(m->cname[i], lv_color_hex(aod ? 0x6A6A6A : CITY_COL[i]), 0);
        lv_obj_set_style_text_color(m->ctime[i], lv_color_hex(aod ? 0x8A8A8A : 0xF2F2F2), 0);
        if (aod) {
            lv_obj_add_flag(m->cinfo[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(m->cinfo[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (aod) {
        lv_obj_add_flag(m->canvas, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(m->canvas, LV_OBJ_FLAG_HIDDEN);
    }
}

/* Everything that may have changed: the place, the settings, the minute. */
static void update(mundo_t *m, bool force)
{
    int64_t t = now_t(m);
    int64_t minute = t / 60;
    if (force) {
        m->drawn_min = -1;
    }
    if (!m->aod && (force || minute != m->drawn_min)) {
        if (place_load(m)) {
            m->built = false;
        }
        set_shift(m);
        draw_map(m, t);
        m->drawn_min = minute;
    }
    texts(m, t);
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static lv_obj_t *label_at(lv_obj_t *root, const lv_font_t *f, int x, int cy, int width)
{
    lv_obj_t *t = aos_label(root, "", f, lv_color_hex(0xFFFFFF));
    if (width) {
        lv_obj_set_width(t, width);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_align(t, LV_ALIGN_TOP_MID, x, cy - (int)lv_font_get_line_height(f) / 2);
    return t;
}

static void *create(lv_obj_t *root)
{
    mundo_t *m = lv_malloc_zeroed(sizeof(mundo_t));
    if (!m) {
        return NULL;
    }
    size_t n = (size_t)MAP_W * MAP_H;
    m->px = malloc(n * sizeof(uint16_t));       /* PSRAM: 132 KB each */
    m->day = malloc(n * sizeof(uint16_t));
    m->night = malloc(n * sizeof(uint16_t));
    m->land = malloc(n);                        /* 66 KB */
    if (!m->px || !m->day || !m->night || !m->land) {
        free(m->px);
        free(m->day);
        free(m->night);
        free(m->land);
        lv_free(m);
        return NULL;
    }
    memset(m->px, 0, n * sizeof(uint16_t));
    rle_all(MAP_LAND, m->land);
    for (int y = 0; y < MAP_H; y++) {
        float lat = 90.0f - (y + 0.5f) * 180.0f / MAP_H;
        m->sinlat[y] = la_sin(lat);
        m->coslat[y] = la_cos(lat);
    }

    m->root = root;
    m->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(m->canvas, m->px, MAP_W, MAP_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(m->canvas, 0, MAP_Y);
    lv_obj_remove_flag(m->canvas, LV_OBJ_FLAG_CLICKABLE);

    m->time = aos_label_scaled(root, "--:--", aos_font_huge, lv_color_hex(0xFFFFFF), 420);
    lv_obj_align(m->time, LV_ALIGN_TOP_MID, 0, TIME_Y);
    m->date = label_at(root, aos_font_body, 0, DATE_CY, 330);
    for (int i = 0; i < 2; i++) {
        int x = i ? W / 4 : -W / 4;
        m->cname[i] = label_at(root, aos_font_small, x, CITY_NAME_CY, 172);
        m->ctime[i] = label_at(root, aos_font_title, x, CITY_TIME_CY, 172);
        m->cinfo[i] = label_at(root, aos_font_small, x, CITY_INFO_CY, 172);
        lv_obj_set_style_text_color(m->cinfo[i], lv_color_hex(0x8E8E93), 0);
    }

    /* MUNDO_FECHA="2026-06-21 12:00", UTC: a development switch for the
     * simulator (getenv() is NULL on the board) */
    const char *when = getenv("MUNDO_FECHA");
    int Y, Mo, D, h = 0, mi = 0;
    if (when && sscanf(when, "%d-%d-%d %d:%d", &Y, &Mo, &D, &h, &mi) >= 3) {
        int64_t at = (int64_t)tz_days(Y, Mo, D) * 86400 + h * 3600 + mi * 60;
        m->tshift = (int32_t)(at - (int64_t)time(NULL));
    }

    cfg_load(m);
    m->cfg_ms = now_ms();
    place_load(m);
    m->shift = -9999;
    colours(m);
    update(m, true);
    return m;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;                          /* our own clock: MUNDO_FECHA moves it */
    mundo_t *m = ctx;
    if (!m) {
        return;
    }
    uint32_t up = now_ms();
    if (!m->aod && up - m->cfg_ms > 10000) {
        m->cfg_ms = up;
        if (cfg_load(m)) {
            m->built = false;
            update(m, true);
            return;
        }
    }
    update(m, false);
}

static void set_aod(void *ctx, bool aod)
{
    mundo_t *m = ctx;
    if (!m || m->aod == aod) {
        return;
    }
    m->aod = aod;
    if (!aod) {
        m->cfg_ms = now_ms();
        if (cfg_load(m)) {
            m->built = false;
        }
    }
    colours(m);
    update(m, !aod);
}

static void destroy(void *ctx)
{
    mundo_t *m = ctx;
    if (!m) {
        return;
    }
    /* the canvas and the labels go with the root; the buffers are ours */
    free(m->px);
    free(m->day);
    free(m->night);
    free(m->land);
    lv_free(m);
}

static bool mundo_get(aos_watchface_t *face)
{
    face->id      = FACE_ID;
    face->name    = N_("Mundo");
    face->create  = create;
    face->refresh = refresh;
    face->set_aod = set_aod;
    face->destroy = destroy;
    return true;
}

AOS_FACE_ENTRY(mundo_get);
