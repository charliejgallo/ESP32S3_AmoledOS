/*
 * AmoledOS - Notification orbit: the time is a sun, and every notification
 * from the phone that is still on the watch's list is a planet going round
 * it.
 *
 * The planets: one per app, in the app's colour (WhatsApp green, Mail blue,
 * Gmail red...), bigger the more it has waiting, and each notification after
 * the first a moon of its own around it. They keep their place while they
 * last: a new app takes a free slot on the emptiest orbit, the inner one
 * first, so nothing jumps when another one arrives. The phone's battery is a
 * moon of its own on the outer track, lit as much as the battery is full.
 * With nothing waiting the system is the sun, the stars and that moon.
 *
 * A tap on a planet says what it is (the app, how many, the latest title)
 * for five seconds; on the moon, the phone's battery; on the sun, how many
 * there are. Reading or deleting them is the notification centre's: this
 * face only looks (aos_hal_notif_count / _at), it never takes one off the
 * list.
 *
 * Drawing: face_common.h's half resolution. The stars, the sun and the
 * orbits are drawn once into 'bg' (PSRAM) and kept; a frame works out where
 * each planet is, and only those that moved (half a scene pixel, or their
 * moons three degrees) are drawn again: their old and new boxes are copied
 * back from 'bg', everything over them redrawn clipped to the box, and those
 * rows presented. Twelve frames a second, or twenty-four with "smoother".
 * The time and the date are masks over the sun, made once a minute.
 *
 * Dimmed: black, the time in grey and a small dim dot where each planet is.
 *
 * Settings: face_avisos.cfg beside the face, key=value lines written by its
 * page in the portal (estilo, sol, orbitas, planetas, uno, fluida, fecha,
 * luna). Read when the face is made, when the screen lights and every 10 s
 * while lit.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_text_safe.h"
#include "../../common/face_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef AOS_SIM_BUILTIN
#include <time.h>
#endif

#define FACE_ID         "face.avisos"
#define CFG_FILE        "face_avisos.cfg"
#define STEP_MS         84          /* 12 frames a second */
#define STEP_FLUID_MS   42          /* 24, "smoother" */

/* The scene, in half-resolution pixels (184x224). */
#define CX              92.0f
#define CY              103.0f
#define SUN_R           36.0f
#define ORBITS          3
#define PER_ORBIT       4
#define MAX_PL          (ORBITS * PER_ORBIT)
#define MOON_IDX        MAX_PL      /* the phone's moon, after the planets */
#define BODIES          (MAX_PL + 1)
#define MOON_TRACK      85.0f
#define MOON_R          5.6f
#define SAT_R           1.7f
#define SAT_MAX         5
#define MOON_MS         420000u
#define SAT_MS          24000u

/* On the screen (full resolution). */
#define TIME_Y          ((int)(CY * 2) - 10)
#define DATE_Y          ((int)(CY * 2) + 36)
#define CAP1_Y          408
#define CAP2_Y          432
#define CAPTION_MS      5000u

#define TWO_PI          (2.0f * FC_PI)

static const float    ORBIT_R[ORBITS]  = { 50.0f, 63.0f, 76.0f };
static const uint32_t ORBIT_MS[ORBITS] = { 110000u, 170000u, 250000u };

enum { REAL = 0, NEON, MINI, STYLES };
static const char *const STYLE_KEY[STYLES] = { "realista", "neon", "minimal" };
static const uint32_t SUN_DEF[STYLES]   = { 0xFFB43A, 0xFF3FD2, 0xFFFFFF };
static const uint32_t ORBIT_DEF[STYLES] = { 0x7F8FB0, 0x27E0FF, 0xFFFFFF };

typedef struct {
    int      style;
    uint32_t sun, orbit, one;
    bool     sun_set, orbit_set;
    bool     one_color;         /* every planet in 'one' */
    bool     fluid;
    bool     date;
    bool     moon;              /* the phone's battery */
} cfg_t;

/* One app with something waiting. Kept by slot: slot s is orbit s / 4,
 * position s % 4 on it. */
typedef struct {
    char     key[40];           /* the app as the phone names it */
    char     name[28];          /* what is shown */
    bool     name_tr;           /* 'name' is a key of the catalogue */
    char     title[64];         /* the latest one's title, made safe */
    uint32_t rgb;
    int      n;                 /* 0: the slot is free */
    uint32_t newest;            /* index of its newest notification, for order */
} planet_t;

/* What is on the screen of a body, to know whether it moved. */
typedef struct {
    int16_t qx, qy, qa;         /* position (scene px * 2), its moons' angle */
    uint32_t qe;                /* what else changes its look */
    int16_t x0, y0, x1, y1;     /* the box it was drawn in */
    bool    drawn;
} drawn_t;

typedef struct {
    float x, y, r, ext, sat_a;
    int   sats;
} geo_t;

typedef struct {
    int x0, y0, x1, y1;         /* scene px, x1 and y1 exclusive */
} rect_t;

typedef struct {
    fc_t        fc;
    lv_obj_t   *root;
    uint16_t   *bg;             /* stars, sun and orbits: FC_SW x FC_SH */
    bool        aod;

    cfg_t       cfg;
    char        cfg_sig[512];
    uint32_t    cfg_ms;
    uint16_t    sun_col, orbit_col;

    planet_t    pl[MAX_PL];
    uint8_t     orbits_used;    /* bit per orbit, what 'bg' was drawn with */
    int         total;          /* notifications on the list */
    uint32_t    sig;
    uint32_t    scan_ms;
    aos_notif_t tmp;            /* one notification, read here, not on the stack */

    int         batt;           /* -1 not known */
    uint32_t    batt_ms;

    drawn_t     dr[BODIES];
    int         sel;            /* -1, a slot, MOON_IDX, or SUN_SEL */
    uint32_t    sel_until;
    uint32_t    acc_ms;

    char        last_hhmm[8];
    char        last_date[24];

#ifdef AOS_SIM_BUILTIN
    const char *demo;           /* AVISOS_TOCAR: what to select, for a screenshot */
    bool        bench;
    uint32_t    b_frames, b_rows, b_us, b_t0;
#endif
} av_t;

#define SUN_SEL     (BODIES + 1)

/* -------------------------------------------------------------------------- */
/* The apps' colours                                                          */
/* -------------------------------------------------------------------------- */

/* The phone sends the last part of the app's bundle id ("com.apple.
 * mobilemail" arrives as "mobilemail"; aos_ancs.c) and the simulator a
 * plain name ("Mail"): both are here. The names marked translatable are
 * Apple's own apps, which are called otherwise in each language. */
typedef struct {
    const char *key;            /* lower case */
    const char *name;
    bool        tr;
    uint32_t    rgb;
} app_t;

static const app_t APPS[] = {
    { "whatsapp",       "WhatsApp",             false, 0x25D366 },
    { "mobilesms",      N_("Mensajes"),         true,  0x34C759 },
    { "messages",       N_("Mensajes"),         true,  0x34C759 },
    { "mobilemail",     "Mail",                 false, 0x1E8CFF },
    { "mail",           "Mail",                 false, 0x1E8CFF },
    { "gmail",          "Gmail",                false, 0xEA4335 },
    { "outlook",        "Outlook",              false, 0x1490DF },
    { "mobilephone",    N_("Teléfono"),         true,  0x30D158 },
    { "phone",          N_("Teléfono"),         true,  0x30D158 },
    { "facetime",       "FaceTime",             false, 0x30D158 },
    { "mobilecal",      N_("Calendario"),       true,  0xFF453A },
    { "calendar",       N_("Calendario"),       true,  0xFF453A },
    { "reminders",      N_("Recordatorios"),    true,  0xFF9F0A },
    { "telegraph",      "Telegram",             false, 0x2AABEE },
    { "telegram",       "Telegram",             false, 0x2AABEE },
    { "instagram",      "Instagram",            false, 0xE1306C },
    { "facebook",       "Facebook",             false, 0x1877F2 },
    { "messenger",      "Messenger",            false, 0x0084FF },
    { "signal",         "Signal",               false, 0x3A76F0 },
    { "discord",        "Discord",              false, 0x5865F2 },
    { "chatlyio",       "Slack",                false, 0xE01E5A },
    { "slack",          "Slack",                false, 0xE01E5A },
    { "tweetie2",       "X",                    false, 0xE7E9EA },
    { "twitter",        "X",                    false, 0xE7E9EA },
    { "youtube",        "YouTube",              false, 0xFF0033 },
    { "linkedin",       "LinkedIn",             false, 0x0A66C2 },
    { "teams",          "Teams",                false, 0x7B83EB },
    { "news",           N_("Noticias"),         true,  0xFF2D55 },
    { "health",         N_("Salud"),            true,  0xFF375F },
    { "findmy",         N_("Encontrar"),        true,  0x34C759 },
    { "netflix",        "Netflix",              false, 0xE50914 },
    { "uberclient",     "Uber",                 false, 0xDDDDDD },
    { "mercadolibre",   "Mercado Libre",        false, 0xFFE600 },
    { "system",         N_("Sistema"),          true,  0x8E8E93 },
};
#define APPS_COUNT  ((int)(sizeof(APPS) / sizeof(APPS[0])))

/* Another app: the colour of its category, as the notification centre draws
 * it; the "anything" ones a hue of their own from the name, so two unknown
 * apps are told apart. */
static uint32_t category_rgb(aos_notif_category_t c, const char *key)
{
    switch (c) {
    case AOS_NOTIF_CALL_INCOMING:   return 0x30D158;
    case AOS_NOTIF_CALL_MISSED:     return 0xFF453A;
    case AOS_NOTIF_VOICEMAIL:       return 0xBF5AF2;
    case AOS_NOTIF_EMAIL:           return 0x40C8E0;
    case AOS_NOTIF_SCHEDULE:        return 0xFF9F0A;
    case AOS_NOTIF_HEALTH:          return 0xFF375F;
    case AOS_NOTIF_FINANCE:         return 0xFFD60A;
    case AOS_NOTIF_ENTERTAINMENT:   return 0xBF5AF2;
    default:                        break;
    }
    static const uint32_t HUES[] = { 0x0A84FF, 0x64D2FF, 0xFF6482, 0xFFB340,
                                     0xA2845E, 0x5E5CE6, 0x66D4CF, 0xDA8FFF };
    uint32_t h = 5381;
    for (const char *p = key; *p; p++) {
        h = h * 33 + (uint8_t)*p;
    }
    return HUES[h % (sizeof(HUES) / sizeof(HUES[0]))];
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static void lower_copy(char *out, size_t cap, const char *in)
{
    size_t i = 0;
    for (; in[i] && i + 1 < cap; i++) {
        out[i] = lower(in[i]);
    }
    out[i] = '\0';
}

static const app_t *app_find(const char *key)
{
    for (int i = 0; i < APPS_COUNT; i++) {
        if (strcmp(APPS[i].key, key) == 0) {
            return &APPS[i];
        }
    }
    return NULL;
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && f->id && path && strcmp(f->id, FACE_ID) == 0) {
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
    c->style = REAL;
    c->one = 0x9FD8FF;
    c->date = true;
    c->moon = true;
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

/* Reads the file into 'c'. Returns whether it differs from 'sig' (and
 * updates it); with sig NULL it just reads. */
static bool cfg_read(cfg_t *c, char *sig, size_t sig_cap)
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
    if (sig) {
        if (sig[0] && strcmp(txt[0] ? txt : "-", sig) == 0) {
            return false;
        }
        snprintf(sig, sig_cap, "%s", txt[0] ? txt : "-");
    }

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
            if (strcmp(k, "estilo") == 0) {
                for (int i = 0; i < STYLES; i++) {
                    if (strcmp(v, STYLE_KEY[i]) == 0) {
                        c->style = i;
                    }
                }
            } else if (strcmp(k, "sol") == 0) {
                c->sun_set = parse_hex(v, &c->sun);
            } else if (strcmp(k, "orbitas") == 0) {
                c->orbit_set = parse_hex(v, &c->orbit);
            } else if (strcmp(k, "planetas") == 0) {
                c->one_color = strcmp(v, "uno") == 0;
            } else if (strcmp(k, "uno") == 0) {
                parse_hex(v, &c->one);
            } else if (strcmp(k, "fluida") == 0) {
                c->fluid = on;
            } else if (strcmp(k, "fecha") == 0) {
                c->date = on;
            } else if (strcmp(k, "luna") == 0) {
                c->moon = on;
            }
        }
        line = next;
    }
#ifdef AOS_SIM_BUILTIN
    /* AVISOS_ESTILO=neon in the simulator: a style without the page */
    const char *e = getenv("AVISOS_ESTILO");
    if (e) {
        for (int i = 0; i < STYLES; i++) {
            if (strcmp(e, STYLE_KEY[i]) == 0) {
                c->style = i;
            }
        }
    }
#endif
    return true;
}

static void apply_colors(av_t *a)
{
    const cfg_t *c = &a->cfg;
    a->sun_col = fc_hex(c->sun_set ? c->sun : SUN_DEF[c->style]);
    a->orbit_col = fc_hex(c->orbit_set ? c->orbit : ORBIT_DEF[c->style]);
}

/* -------------------------------------------------------------------------- */
/* The notifications                                                          */
/* -------------------------------------------------------------------------- */

/* A hash of what is on the list: the uids, newest first. The store keeps
 * sixteen at most, so reading them all is cheap. */
static uint32_t list_sig(av_t *a, int *count)
{
    int n = aos_hal_notif_count();
    uint32_t h = 2166136261u ^ (uint32_t)n;
    for (int i = 0; i < n; i++) {
        if (aos_hal_notif_at(i, &a->tmp)) {
            h = (h ^ a->tmp.uid) * 16777619u;
        }
    }
    *count = n;
    return h;
}

/* Which orbit a new app goes to: the one with fewest planets, the inner one
 * on a tie; and on it the free position farthest from the others. */
static int slot_free(const av_t *a)
{
    int best = -1, best_n = PER_ORBIT + 1;
    for (int o = 0; o < ORBITS; o++) {
        int used = 0;
        for (int j = 0; j < PER_ORBIT; j++) {
            used += a->pl[o * PER_ORBIT + j].n > 0;
        }
        if (used < best_n) {
            best_n = used;
            best = o;
        }
    }
    if (best < 0 || best_n >= PER_ORBIT) {
        return -1;
    }
    static const int ORDER[PER_ORBIT] = { 0, 2, 1, 3 };
    for (int k = 0; k < PER_ORBIT; k++) {
        int s = best * PER_ORBIT + ORDER[k];
        if (a->pl[s].n == 0) {
            return s;
        }
    }
    return -1;
}

/* Groups the list by app into the planets. An app that is still there keeps
 * its slot; one that is gone frees it. */
static void regroup(av_t *a)
{
    planet_t old[MAX_PL];
    memcpy(old, a->pl, sizeof(old));
    for (int s = 0; s < MAX_PL; s++) {
        a->pl[s].n = 0;
    }

    /* the apps, newest first, as the list has them */
    struct { char key[40]; int n; int first; } g[MAX_PL];
    int ng = 0;
    int count = aos_hal_notif_count();
    for (int i = 0; i < count; i++) {
        if (!aos_hal_notif_at(i, &a->tmp)) {
            continue;
        }
        char key[40];
        lower_copy(key, sizeof(key), a->tmp.app[0] ? a->tmp.app : "?");
        int k = 0;
        while (k < ng && strcmp(g[k].key, key) != 0) {
            k++;
        }
        if (k == ng) {
            if (ng == MAX_PL) {
                continue;               /* a thirteenth app: it does not fit */
            }
            snprintf(g[k].key, sizeof(g[k].key), "%s", key);
            g[k].n = 0;
            g[k].first = i;
            ng++;
        }
        g[k].n++;
    }

    /* the ones that were there stay where they were */
    bool placed[MAX_PL] = { false };
    for (int k = 0; k < ng; k++) {
        for (int s = 0; s < MAX_PL; s++) {
            if (old[s].n > 0 && strcmp(old[s].key, g[k].key) == 0) {
                a->pl[s] = old[s];
                a->pl[s].n = g[k].n;
                a->pl[s].newest = (uint32_t)g[k].first;
                placed[k] = true;
                break;
            }
        }
    }
    for (int k = 0; k < ng; k++) {
        if (placed[k]) {
            continue;
        }
        int s = slot_free(a);
        if (s < 0) {
            break;
        }
        planet_t *p = &a->pl[s];
        memset(p, 0, sizeof(*p));
        snprintf(p->key, sizeof(p->key), "%s", g[k].key);
        p->n = g[k].n;
        p->newest = (uint32_t)g[k].first;
    }

    /* the name, the colour and the latest title, from each one's newest */
    for (int s = 0; s < MAX_PL; s++) {
        planet_t *p = &a->pl[s];
        if (p->n == 0 || !aos_hal_notif_at((int)p->newest, &a->tmp)) {
            continue;
        }
        const app_t *ap = app_find(p->key);
        if (ap) {
            snprintf(p->name, sizeof(p->name), "%s", ap->name);
            p->name_tr = ap->tr;
            p->rgb = ap->rgb;
        } else {
            aos_text_safe(p->name, sizeof(p->name), a->tmp.app[0] ? a->tmp.app : "?");
            if (p->name[0] >= 'a' && p->name[0] <= 'z') {
                p->name[0] = (char)(p->name[0] - 'a' + 'A');
            }
            p->name_tr = false;
            p->rgb = category_rgb(a->tmp.category, p->key);
        }
        aos_text_safe(p->title, sizeof(p->title),
                      a->tmp.title[0] ? a->tmp.title : a->tmp.message);
    }
}

/* -------------------------------------------------------------------------- */
/* Geometry                                                                   */
/* -------------------------------------------------------------------------- */

static float frac_of(uint64_t t, uint32_t period)
{
    /* through 32 bits: a 64-bit integer to float is __floatundisf, which the
     * firmware does not lend */
    return (float)(uint32_t)(t % period) / (float)period;
}

static int sats_of(int n)
{
    return LV_MIN(n - 1, SAT_MAX);
}

static float planet_r(int n)
{
    return 5.0f + 0.8f * (float)LV_MIN(n - 1, 4);
}

static void geo_planet(const av_t *a, int s, uint64_t up, geo_t *g)
{
    int orb = s / PER_ORBIT, j = s % PER_ORBIT;
    /* counter-clockwise, as the planets go seen from the north */
    float ang = (float)orb * 0.9f + (float)j * (TWO_PI / PER_ORBIT) +
                TWO_PI * frac_of(up, ORBIT_MS[orb]);
    g->x = CX + ORBIT_R[orb] * cosf(ang);
    g->y = CY - ORBIT_R[orb] * sinf(ang);
    g->r = planet_r(a->pl[s].n);
    g->sats = sats_of(a->pl[s].n);
    g->sat_a = TWO_PI * frac_of(up + (uint64_t)s * 7919u, SAT_MS);
    /* the moons, and room for the neon halo (3.2) or the selection ring */
    g->ext = g->r + (g->sats ? 3.8f + 0.8f + SAT_R : 0.0f) + 4.6f;
}

static void geo_moon(uint64_t up, geo_t *g)
{
    float ang = 2.3f + TWO_PI * frac_of(up, MOON_MS);
    g->x = CX + MOON_TRACK * cosf(ang);
    g->y = CY - MOON_TRACK * sinf(ang);
    g->r = MOON_R;
    g->sats = 0;
    g->sat_a = 0;
    g->ext = MOON_R + 4.0f;
}

static void sat_pos(const geo_t *g, int k, float *x, float *y)
{
    float d = g->r + 3.8f + ((k & 1) ? 0.8f : 0.0f);
    float an = g->sat_a + (float)k * (TWO_PI / (float)g->sats);
    *x = g->x + d * cosf(an);
    *y = g->y - d * sinf(an);
}

static rect_t box_of(const geo_t *g)
{
    rect_t r = {
        (int)floorf(g->x - g->ext), (int)floorf(g->y - g->ext),
        (int)ceilf(g->x + g->ext) + 1, (int)ceilf(g->y + g->ext) + 1,
    };
    r.x0 = LV_MAX(r.x0, 0);
    r.y0 = LV_MAX(r.y0, 0);
    r.x1 = LV_MIN(r.x1, FC_SW);
    r.y1 = LV_MIN(r.y1, FC_SH);
    return r;
}

/* -------------------------------------------------------------------------- */
/* Drawing the bodies, clipped to a rectangle of the scene                    */
/* -------------------------------------------------------------------------- */

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* The pixels of a circle of radius 'reach' around (x, y), inside 'c'. */
#define FOR_AROUND(c, x, y, reach, px, py)                                     \
    for (int py = LV_MAX((c)->y0, (int)floorf((y) - (reach)));                  \
         py < LV_MIN((c)->y1, (int)ceilf((y) + (reach)) + 1); py++)             \
        for (int px = LV_MAX((c)->x0, (int)floorf((x) - (reach)));              \
             px < LV_MIN((c)->x1, (int)ceilf((x) + (reach)) + 1); px++)

static inline uint16_t *at(av_t *a, int x, int y)
{
    return &a->fc.small[y * FC_SW + x];
}

/* A flat disc with a soft edge. */
static void disc(av_t *a, const rect_t *c, float x, float y, float r, uint16_t col, uint32_t alpha)
{
    FOR_AROUND(c, x, y, r + 1, px, py) {
        float dx = px + 0.5f - x, dy = py + 0.5f - y;
        float cov = clampf(r - sqrtf(dx * dx + dy * dy) + 0.5f, 0, 1);
        if (cov > 0) {
            uint16_t *p = at(a, px, py);
            *p = fc_mix(*p, col, (uint32_t)(cov * alpha));
        }
    }
}

/* A ring of width 'w' at radius 'r'. */
static void ring(av_t *a, const rect_t *c, float x, float y, float r, float w, uint16_t col, uint32_t alpha)
{
    FOR_AROUND(c, x, y, r + w + 1, px, py) {
        float dx = px + 0.5f - x, dy = py + 0.5f - y;
        float v = clampf(1.0f - fabsf(sqrtf(dx * dx + dy * dy) - r) / w, 0, 1);
        if (v > 0) {
            uint16_t *p = at(a, px, py);
            *p = fc_mix(*p, col, (uint32_t)(v * alpha));
        }
    }
}

/* A glowing outline, the neon look: a halo outside, a dim fill inside. */
static void neon_disc(av_t *a, const rect_t *c, float x, float y, float r, uint16_t col, float halo)
{
    uint16_t hot = fc_mix(col, 0xFFFF, 90);
    FOR_AROUND(c, x, y, r + halo + 1, px, py) {
        float dx = px + 0.5f - x, dy = py + 0.5f - y;
        float d = sqrtf(dx * dx + dy * dy);
        float edge = clampf(1.0f - fabsf(d - (r - 0.6f)) / 0.95f, 0, 1);
        float out = d > r ? clampf(1.0f - (d - r) / halo, 0, 1) : 0;
        float v = LV_MAX(edge, out * out * 0.5f);
        if (d < r - 0.6f) {
            v = LV_MAX(v, 0.2f);
        }
        if (v <= 0) {
            continue;
        }
        uint16_t *p = at(a, px, py);
        *p = fc_mix(*p, edge > 0.75f ? hot : col, (uint32_t)(v * 255));
    }
}

/* A sphere lit from the sun. */
static void sphere(av_t *a, const rect_t *c, float x, float y, float r, uint16_t col)
{
    float lx = CX - x, ly = CY - y;
    float ll = sqrtf(lx * lx + ly * ly);
    if (ll < 0.01f) {
        ll = 1;
    }
    lx = lx / ll * 0.78f;
    ly = ly / ll * 0.78f;
    const float lz = 0.62f;
    uint16_t spec = fc_mix(col, 0xFFFF, 200);
    float ir = 1.0f / r;
    FOR_AROUND(c, x, y, r + 1.6f, px, py) {
        float dx = px + 0.5f - x, dy = py + 0.5f - y;
        float d = sqrtf(dx * dx + dy * dy);
        uint16_t *p = at(a, px, py);
        if (d > r + 0.5f) {
            /* a thin haze, brighter on the lit side */
            float h = clampf(1.0f - (d - r) / 1.6f, 0, 1);
            float side = clampf((dx * lx + dy * ly) * ir, 0, 1);
            *p = fc_mix(*p, col, (uint32_t)(h * h * (30 + 60 * side)));
            continue;
        }
        float nx = dx * ir, ny = dy * ir;
        float q = nx * nx + ny * ny;
        float nz = q < 1 ? sqrtf(1 - q) : 0;
        float lam = nx * lx + ny * ly + nz * lz;
        float sh = 0.10f + 0.90f * clampf(lam, 0, 1);
        uint16_t px_col = fc_scale(col, (uint32_t)(sh * 255));
        if (lam > 0.86f) {
            px_col = fc_mix(px_col, spec, (uint32_t)((lam - 0.86f) * 900));
        }
        float cov = clampf(r - d + 0.5f, 0, 1);
        *p = fc_mix(*p, px_col, (uint32_t)(cov * 255));
    }
}

static void draw_planet(av_t *a, int s, const geo_t *g, const rect_t *c)
{
    const planet_t *p = &a->pl[s];
    uint16_t col = fc_hex(a->cfg.one_color ? a->cfg.one : p->rgb);
    int st = a->cfg.style;

    for (int k = 0; k < g->sats; k++) {
        float sx, sy;
        sat_pos(g, k, &sx, &sy);
        if (st == NEON) {
            disc(a, c, sx, sy, SAT_R + 1.4f, col, 60);
            disc(a, c, sx, sy, SAT_R * 0.8f, fc_mix(col, 0xFFFF, 120), 255);
        } else if (st == REAL) {
            sphere(a, c, sx, sy, SAT_R, fc_mix(col, fc_hex(0xD8D8D8), 150));
        } else {
            disc(a, c, sx, sy, SAT_R, fc_mix(col, 0xFFFF, 90), 255);
        }
    }

    if (st == NEON) {
        neon_disc(a, c, g->x, g->y, g->r, col, 3.2f);
    } else if (st == REAL) {
        sphere(a, c, g->x, g->y, g->r, col);
    } else {
        disc(a, c, g->x, g->y, g->r, col, 255);
    }

    if (a->sel == s) {
        ring(a, c, g->x, g->y, g->r + 2.4f, 0.75f, st == NEON ? col : 0xFFFF, 200);
    }
}

/* The phone's moon: lit from the right as much as the battery is full (a
 * waxing moon), its terminator an ellipse as the real one. Under 20 % the
 * light turns red. Not known: a dark disc with a rim. */
static void draw_moon(av_t *a, const geo_t *g, const rect_t *c)
{
    int st = a->cfg.style;
    float r = g->r;
    uint16_t lit = st == NEON ? fc_hex(0xCFE8FF) : st == REAL ? fc_hex(0xE8E3D6) : 0xFFFF;
    uint16_t dark = st == MINI ? fc_hex(0x242424) : fc_hex(0x1C2026);
    if (a->batt >= 0 && a->batt < 20) {
        lit = fc_mix(lit, fc_hex(0xFF453A), 150);
    }
    float k = a->batt < 0 ? 0 : (float)a->batt / 100.0f;
    float cosphi = 1.0f - 2.0f * k;

    FOR_AROUND(c, g->x, g->y, r + 1, px, py) {
        float dx = px + 0.5f - g->x, dy = py + 0.5f - g->y;
        float d = sqrtf(dx * dx + dy * dy);
        float cov = clampf(r - d + 0.5f, 0, 1);
        if (cov <= 0) {
            continue;
        }
        float rx = r * r - dy * dy;
        rx = rx > 0 ? sqrtf(rx) : 0;
        float t = a->batt < 0 ? 0 : clampf(dx - rx * cosphi + 0.5f, 0, 1);
        uint16_t col = fc_mix(dark, lit, (uint32_t)(t * 255));
        if (st == REAL && t > 0) {
            /* a little limb darkening */
            float q = clampf(d / r, 0, 1);
            col = fc_scale(col, (uint32_t)(255 - 70 * q * q * q));
        }
        uint16_t *p = at(a, px, py);
        *p = fc_mix(*p, col, (uint32_t)(cov * 255));
    }
    if (a->batt < 0 || st == NEON) {
        ring(a, c, g->x, g->y, r - 0.3f, 0.7f, a->batt < 0 ? fc_hex(0x60646C) : lit,
             a->batt < 0 ? 150 : 110);
    }
    if (a->sel == MOON_IDX) {
        ring(a, c, g->x, g->y, r + 2.4f, 0.75f, 0xFFFF, 200);
    }
}

/* -------------------------------------------------------------------------- */
/* The background: stars, the sun, the orbits                                 */
/* -------------------------------------------------------------------------- */

static void bg_px(av_t *a, int x, int y, uint16_t col, uint32_t alpha)
{
    if (x >= 0 && y >= 0 && x < FC_SW && y < FC_SH) {
        uint16_t *p = &a->bg[y * FC_SW + x];
        *p = fc_mix(*p, col, alpha);
    }
}

static void bg_stars(av_t *a)
{
    uint32_t seed = 0x5EED1234u;
    int st = a->cfg.style;
    if (st == MINI) {
        return;
    }
    static const uint32_t TINT[] = { 0xFFFFFF, 0xCFDFFF, 0xFFE8C8, 0xFFFFFF };
    int n = st == REAL ? 240 : 80;
    for (int i = 0; i < n; i++) {
        int x = (int)(fc_randf(&seed) * FC_SW), y = (int)(fc_randf(&seed) * FC_SH);
        float b = fc_randf(&seed);
        b = b * b * b;
        uint16_t col = st == NEON ? fc_mix(0xFFFF, a->orbit_col, 140)
                                  : fc_hex(TINT[fc_rand(&seed) & 3]);
        uint32_t v = st == NEON ? (uint32_t)(25 + 110 * b) : (uint32_t)(35 + 220 * b);
        bg_px(a, x, y, col, v);
        if (v > 200) {
            bg_px(a, x + 1, y, col, v / 4);
            bg_px(a, x - 1, y, col, v / 4);
            bg_px(a, x, y + 1, col, v / 4);
            bg_px(a, x, y - 1, col, v / 4);
        }
    }
    if (st == REAL) {
        /* the Milky Way: a band of dust, faint */
        for (int i = 0; i < 700; i++) {
            float t = fc_randf(&seed);
            float off = (fc_randf(&seed) + fc_randf(&seed) + fc_randf(&seed) - 1.5f) * 26.0f;
            float x = -10 + t * (FC_SW + 20), y = 30 + 0.62f * x + off;
            bg_px(a, (int)x, (int)y, fc_hex(0xBFC8E8), (uint32_t)(10 + 40 * fc_randf(&seed)));
        }
    }
}

static void bg_sun(av_t *a)
{
    int st = a->cfg.style;
    uint16_t s = a->sun_col;
    uint16_t core = fc_mix(s, 0xFFFF, 180);
    float r = SUN_R;
    float reach = st == REAL ? r * 1.9f : st == NEON ? r + 12 : r + 2;
    for (int y = (int)(CY - reach); y <= (int)(CY + reach); y++) {
        for (int x = (int)(CX - reach); x <= (int)(CX + reach); x++) {
            if (x < 0 || y < 0 || x >= FC_SW || y >= FC_SH) {
                continue;
            }
            float dx = x + 0.5f - CX, dy = y + 0.5f - CY;
            float d = sqrtf(dx * dx + dy * dy);
            uint16_t *p = &a->bg[y * FC_SW + x];
            if (st == REAL) {
                /* the corona first, then the disc over it: its soft edge
                 * blends into the corona, not into the sky */
                if (d > r - 1.0f) {
                    float e = LV_MAX(d - r, 0.0f);
                    float g1 = clampf(1.0f - e / (r * 0.45f), 0, 1);
                    float g2 = clampf(1.0f - e / (r * 0.9f), 0, 1);
                    float v = 150 * g1 * g1 + 45 * g2 * g2;
                    *p = fc_mix(*p, s, (uint32_t)v);
                }
                if (d < r + 0.5f) {
                    float t = LV_MIN(d / r, 1.0f);
                    uint16_t c = fc_mix(core, s, (uint32_t)(t * t * 255));
                    c = fc_scale(c, (uint32_t)(255 - 40 * t * t * t * t));
                    *p = fc_mix(*p, c, (uint32_t)(clampf(r - d + 0.5f, 0, 1) * 255));
                }
            } else if (st == NEON) {
                float edge = clampf(1.0f - fabsf(d - r) / 1.2f, 0, 1);
                float out = d > r ? clampf(1.0f - (d - r) / 11.0f, 0, 1) : 0;
                float in = d < r ? clampf(1.0f - (r - d) / 8.0f, 0, 1) : 0;
                float v = LV_MAX(edge, LV_MAX(out * out * 0.55f, in * in * 0.3f));
                *p = fc_mix(*p, edge > 0.7f ? fc_mix(s, 0xFFFF, 110) : s, (uint32_t)(v * 255));
            } else {
                float edge = clampf(1.0f - fabsf(d - r) / 0.7f, 0, 1);
                *p = fc_mix(*p, s, (uint32_t)(edge * 110));
            }
        }
    }
}

/* A circle round the sun, dashed or not. */
static void bg_orbit(av_t *a, float R, uint32_t alpha, bool dashed)
{
    uint16_t col = a->orbit_col;
    float w = a->cfg.style == NEON ? 0.9f : 0.7f;
    for (int y = (int)(CY - R - 2); y <= (int)(CY + R + 2); y++) {
        for (int x = (int)(CX - R - 2); x <= (int)(CX + R + 2); x++) {
            if (x < 0 || y < 0 || x >= FC_SW || y >= FC_SH) {
                continue;
            }
            float dx = x + 0.5f - CX, dy = y + 0.5f - CY;
            float d = sqrtf(dx * dx + dy * dy);
            float v = clampf(1.0f - fabsf(d - R) / w, 0, 1);
            if (v <= 0) {
                continue;
            }
            if (dashed) {
                float an = atan2f(dy, dx) + FC_PI;
                if (((int)(an * 90.0f / TWO_PI)) & 1) {
                    continue;
                }
            }
            uint16_t *p = &a->bg[y * FC_SW + x];
            *p = fc_mix(*p, col, (uint32_t)(v * alpha));
        }
    }
}

static uint8_t orbits_in_use(const av_t *a)
{
    uint8_t m = 0;
    for (int s = 0; s < MAX_PL; s++) {
        if (a->pl[s].n > 0) {
            m |= (uint8_t)(1u << (s / PER_ORBIT));
        }
    }
    return m;
}

static void build_bg(av_t *a)
{
    memset(a->bg, 0, FC_SW * FC_SH * sizeof(uint16_t));
    bg_stars(a);
    int st = a->cfg.style;
    uint32_t alpha = st == REAL ? 60 : st == NEON ? 95 : 45;
    a->orbits_used = orbits_in_use(a);
    for (int o = 0; o < ORBITS; o++) {
        if (a->orbits_used & (1u << o)) {
            bg_orbit(a, ORBIT_R[o], alpha, false);
        }
    }
    if (a->cfg.moon) {
        bg_orbit(a, MOON_TRACK, alpha * 2 / 3, true);
    }
    bg_sun(a);
}

/* -------------------------------------------------------------------------- */
/* Frames                                                                     */
/* -------------------------------------------------------------------------- */

static bool body_live(const av_t *a, int b)
{
    return b == MOON_IDX ? a->cfg.moon : a->pl[b].n > 0;
}

static void body_geo(const av_t *a, int b, uint64_t up, geo_t *g)
{
    if (b == MOON_IDX) {
        geo_moon(up, g);
    } else {
        geo_planet(a, b, up, g);
    }
}

static void body_draw(av_t *a, int b, const geo_t *g, const rect_t *c)
{
    if (b == MOON_IDX) {
        draw_moon(a, g, c);
    } else {
        draw_planet(a, b, g, c);
    }
}

static bool overlap(const rect_t *p, const rect_t *q)
{
    return p->x0 < q->x1 && q->x0 < p->x1 && p->y0 < q->y1 && q->y0 < p->y1;
}

/* Puts the scene back from 'bg' inside 'c' and draws over it every body
 * that reaches into it, clipped to it, then shows it. */
static void redraw_rect(av_t *a, const rect_t *c, const geo_t *geo, const bool *live)
{
    for (int y = c->y0; y < c->y1; y++) {
        memcpy(a->fc.small + y * FC_SW + c->x0, a->bg + y * FC_SW + c->x0,
               (size_t)(c->x1 - c->x0) * sizeof(uint16_t));
    }
    if (live[MOON_IDX]) {                       /* the moon first, under all */
        rect_t bx = box_of(&geo[MOON_IDX]);
        if (overlap(&bx, c)) {
            body_draw(a, MOON_IDX, &geo[MOON_IDX], c);
        }
    }
    for (int b = MAX_PL - 1; b >= 0; b--) {     /* outer orbits first */
        if (!live[b]) {
            continue;
        }
        rect_t bx = box_of(&geo[b]);
        if (overlap(&bx, c)) {
            body_draw(a, b, &geo[b], c);
        }
    }
    fc_present(&a->fc, c->x0, c->y0, c->x1, c->y1);
#ifdef AOS_SIM_BUILTIN
    a->b_rows += (uint32_t)(c->y1 - c->y0);
#endif
}

/* Draws what moved since the last time (or everything, with 'all'). */
static void update(av_t *a, bool all)
{
    uint64_t up = aos_hal_uptime_ms();
    geo_t geo[BODIES];
    bool live[BODIES];
    rect_t dirty[2 * BODIES];
    int nd = 0;

    for (int b = 0; b < BODIES; b++) {
        drawn_t *d = &a->dr[b];
        live[b] = body_live(a, b);
        if (!live[b]) {
            if (d->drawn) {
                dirty[nd++] = (rect_t){ d->x0, d->y0, d->x1, d->y1 };
                d->drawn = false;
            }
            continue;
        }
        body_geo(a, b, up, &geo[b]);
        const geo_t *g = &geo[b];
        int16_t qx = (int16_t)floorf(g->x * 2 + 0.5f);
        int16_t qy = (int16_t)floorf(g->y * 2 + 0.5f);
        int16_t qa = (int16_t)(g->sats ? (int)(g->sat_a * 120.0f / TWO_PI) : 0);
        /* a slot may change hands (one app gone, another in): the colour
         * is part of it */
        uint32_t qe = (b == MOON_IDX ? (uint32_t)(a->batt + 1)
                                     : (a->pl[b].rgb & 0xFFFFFF) ^ ((uint32_t)a->pl[b].n << 24)) ^
                      (a->sel == b ? 0x80000000u : 0);
        if (!all && d->drawn && d->qx == qx && d->qy == qy && d->qa == qa && d->qe == qe) {
            continue;
        }
        /* draw where it is quantized to, so a still one stays the same */
        geo[b].x = qx * 0.5f;
        geo[b].y = qy * 0.5f;
        if (g->sats) {
            geo[b].sat_a = (float)qa * TWO_PI / 120.0f;
        }
        rect_t nb = box_of(&geo[b]);
        if (d->drawn) {
            dirty[nd++] = (rect_t){ d->x0, d->y0, d->x1, d->y1 };
        }
        dirty[nd++] = nb;
        *d = (drawn_t){ qx, qy, qa, qe, (int16_t)nb.x0, (int16_t)nb.y0,
                        (int16_t)nb.x1, (int16_t)nb.y1, true };
    }
    /* the ones that did not move are drawn as they were, quantized */
    for (int b = 0; b < BODIES; b++) {
        if (live[b] && a->dr[b].drawn) {
            geo[b].x = a->dr[b].qx * 0.5f;
            geo[b].y = a->dr[b].qy * 0.5f;
            if (geo[b].sats) {
                geo[b].sat_a = (float)a->dr[b].qa * TWO_PI / 120.0f;
            }
        }
    }

    if (all) {
        rect_t whole = { 0, 0, FC_SW, FC_SH };
        redraw_rect(a, &whole, geo, live);
        return;
    }
    if (nd == 0) {
        return;
    }

    /* into bands of rows that do not overlap: the panel takes whole rows,
     * and a band redrawn twice would blend the soft edges twice */
    for (int i = 1; i < nd; i++) {
        rect_t r = dirty[i];
        int j = i - 1;
        while (j >= 0 && dirty[j].y0 > r.y0) {
            dirty[j + 1] = dirty[j];
            j--;
        }
        dirty[j + 1] = r;
    }
    rect_t band = dirty[0];
    for (int i = 1; i <= nd; i++) {
        if (i < nd && dirty[i].y0 <= band.y1 + 2) {
            band.x0 = LV_MIN(band.x0, dirty[i].x0);
            band.x1 = LV_MAX(band.x1, dirty[i].x1);
            band.y1 = LV_MAX(band.y1, dirty[i].y1);
            continue;
        }
        redraw_rect(a, &band, geo, live);
        if (i < nd) {
            band = dirty[i];
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Text                                                                       */
/* -------------------------------------------------------------------------- */

static uint16_t time_color(const av_t *a)
{
    if (a->aod) {
        return fc_hex(0x9A9A9A);
    }
    switch (a->cfg.style) {
    case REAL: return fc_mix(0, a->sun_col, 50);
    case NEON: return fc_mix(a->sun_col, 0xFFFF, 100);
    default:   return 0xFFFF;
    }
}

static uint16_t date_color(const av_t *a)
{
    if (a->aod) {
        return fc_hex(0x6A6A6A);
    }
    switch (a->cfg.style) {
    case REAL: return fc_mix(0, a->sun_col, 95);
    case NEON: return a->sun_col;
    default:   return fc_hex(0x8E8E93);
    }
}

static void set_mask(av_t *a, int i, const char *text, const lv_font_t *font, float scale,
                     int y, uint16_t col, bool shadow)
{
    fc_mask_t old = a->fc.mask[i];
    a->fc.mask[i].a = NULL;
    fc_mask_text(&a->fc.mask[i], a->root, text, font, scale, FC_W / 2, y, col, shadow);
    fc_present_mask(&a->fc, &old);
    free(old.a);
    fc_present_mask(&a->fc, &a->fc.mask[i]);
}

static void text_update(av_t *a, const struct tm *now, bool force)
{
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    if (a->cfg.date) {
        snprintf(date, sizeof(date), "%s %d", aos_day_name(now->tm_wday), now->tm_mday);
    } else {
        date[0] = '\0';
    }
    const bool sh = false;      /* nothing passes under them */
    if (force || strcmp(hhmm, a->last_hhmm) != 0) {
        snprintf(a->last_hhmm, sizeof(a->last_hhmm), "%s", hhmm);
        set_mask(a, 0, hhmm, aos_font_huge, 0.95f, TIME_Y, time_color(a), sh);
    }
    if (force || strcmp(date, a->last_date) != 0) {
        snprintf(a->last_date, sizeof(a->last_date), "%s", date);
        set_mask(a, 1, date, aos_font_body, 0.85f, DATE_Y, date_color(a), sh);
    }
}

/* Cuts 'text' (UTF-8) with "..." until it is no wider than 'max' px. */
static void fit(char *text, size_t cap, const lv_font_t *font, int max)
{
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x <= max) {
        return;
    }
    size_t n = strlen(text);
    while (n > 0) {
        n--;
        while (n > 0 && ((uint8_t)text[n] & 0xC0) == 0x80) {
            n--;                /* the start of the character */
        }
        while (n > 0 && text[n - 1] == ' ') {
            n--;
        }
        if (n + 4 > cap) {
            continue;
        }
        memcpy(text + n, "...", 4);
        lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x <= max) {
            return;
        }
    }
}

static void caption_set(av_t *a, const char *l1, uint16_t c1, const char *l2)
{
    char t1[80], t2[80];
    snprintf(t1, sizeof(t1), "%s", l1);
    snprintf(t2, sizeof(t2), "%s", l2);
    fit(t1, sizeof(t1), aos_font_body, 300);
    fit(t2, sizeof(t2), aos_font_small, 290);
    set_mask(a, 2, t1, aos_font_body, 1.0f, CAP1_Y, c1, false);
    set_mask(a, 3, t2, aos_font_small, 1.0f, CAP2_Y, fc_hex(0x9A9A9A), false);
}

static void caption_clear(av_t *a)
{
    caption_set(a, "", 0, "");
    a->sel = -1;
}

static void caption_for(av_t *a, int what)
{
    char l1[64], l2[80];
    uint16_t c1 = 0xFFFF;
    if (what == SUN_SEL) {
        if (a->total == 0) {
            snprintf(l1, sizeof(l1), "%s", _("Sin notificaciones"));
        } else if (a->total == 1) {
            snprintf(l1, sizeof(l1), "%s", _("1 notificación"));
        } else {
            snprintf(l1, sizeof(l1), _("%d notificaciones"), a->total);
        }
        snprintf(l2, sizeof(l2), "%s", a->total ? _("Se leen en Notificaciones") : "");
        c1 = a->cfg.style == MINI ? 0xFFFF : a->sun_col;
    } else if (what == MOON_IDX) {
        snprintf(l1, sizeof(l1), "%s", _("Batería del teléfono"));
        if (a->batt >= 0) {
            snprintf(l2, sizeof(l2), "%d %%", a->batt);
        } else {
            snprintf(l2, sizeof(l2), "%s", _("El teléfono no está conectado"));
        }
    } else {
        const planet_t *p = &a->pl[what];
        const char *name = p->name_tr ? _(p->name) : p->name;
        if (p->n > 1) {
            snprintf(l1, sizeof(l1), "%s  \xC2\xB7  %d", name, p->n);
        } else {
            snprintf(l1, sizeof(l1), "%s", name);
        }
        snprintf(l2, sizeof(l2), "%s", p->title);
        c1 = fc_mix(fc_hex(a->cfg.one_color ? a->cfg.one : p->rgb), 0xFFFF, 60);
    }
    caption_set(a, l1, c1, l2);
}

/* -------------------------------------------------------------------------- */
/* The world: the list and the battery                                        */
/* -------------------------------------------------------------------------- */

/* Returns whether the planets changed. */
static bool scan(av_t *a)
{
    int count;
    uint32_t sig = list_sig(a, &count);
    if (sig == a->sig) {
        return false;
    }
    a->sig = sig;
    a->total = count;
    regroup(a);
    return true;
}

static bool battery(av_t *a)
{
    int pct = -1;
    if (!aos_hal_bt_phone_battery(&pct)) {
        pct = -1;
    }
    pct = pct < 0 ? -1 : LV_MIN(pct, 100);
#ifdef AOS_SIM_BUILTIN
    /* AVISOS_PILA=<0..100, or -1>: the simulated phone's battery starts
     * full and drops one per cent a minute; this holds a phase to look at */
    const char *e = getenv("AVISOS_PILA");
    if (e) {
        pct = atoi(e);
    }
#endif
    if (pct == a->batt) {
        return false;
    }
    a->batt = pct;
    return true;
}

/* -------------------------------------------------------------------------- */
/* Dimmed                                                                     */
/* -------------------------------------------------------------------------- */

static void draw_aod(av_t *a)
{
    memset(a->fc.small, 0, FC_SW * FC_SH * sizeof(uint16_t));
    uint64_t up = aos_hal_uptime_ms();
    rect_t all = { 0, 0, FC_SW, FC_SH };
    for (int s = 0; s < MAX_PL; s++) {
        if (a->pl[s].n == 0) {
            continue;
        }
        geo_t g;
        geo_planet(a, s, up, &g);
        uint16_t col = fc_hex(a->cfg.one_color ? a->cfg.one : a->pl[s].rgb);
        disc(a, &all, g.x, g.y, 2.2f, fc_scale(col, 120), 255);
    }
    for (int b = 0; b < BODIES; b++) {
        a->dr[b].drawn = false;
    }
    fc_present_all(&a->fc);
}

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

static void redraw_all(av_t *a)
{
    if (a->aod) {
        draw_aod(a);
        return;
    }
    build_bg(a);
    update(a, true);
}

static void apply_cfg(av_t *a)
{
    apply_colors(a);
    struct tm now;
    aos_hal_time_now(&now);
    text_update(a, &now, true);
    if (a->sel >= 0) {
        caption_for(a, a->sel);
    }
    redraw_all(a);
}

#ifdef AOS_SIM_BUILTIN
static uint32_t us_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000);
}
#endif

static void frame(void *ctx, uint32_t dt_ms)
{
    av_t *a = ctx;
    if (!a || a->aod) {
        return;
    }
    /* "smoother" switched off with the face up: the host still calls at the
     * rate it was mounted with; this draws one of every two */
    a->acc_ms += dt_ms;
    if (!a->cfg.fluid && a->acc_ms < STEP_MS - 8) {
        return;
    }
    a->acc_ms = 0;
#ifdef AOS_SIM_BUILTIN
    uint32_t t0 = a->bench ? us_now() : 0;
#endif
    update(a, false);
#ifdef AOS_SIM_BUILTIN
    if (a->bench) {
        a->b_us += us_now() - t0;
        a->b_frames++;
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        if (now - a->b_t0 >= 2000) {
            printf("[avisos] %u frames, %u rows of %d a frame, %u us a frame\n",
                   (unsigned)a->b_frames, (unsigned)(a->b_rows / a->b_frames), FC_SH,
                   (unsigned)(a->b_us / a->b_frames));
            a->b_frames = a->b_rows = a->b_us = 0;
            a->b_t0 = now;
        }
    }
#endif
}

static void world(av_t *a, bool force_draw)
{
    bool planets = scan(a);
    bool moon = battery(a);
    if (planets && a->sel >= 0 && a->sel < MAX_PL) {
        if (a->pl[a->sel].n == 0) {
            caption_clear(a);
        } else {
            caption_for(a, a->sel);
        }
    }
    if ((moon && a->sel == MOON_IDX) || (planets && a->sel == SUN_SEL)) {
        caption_for(a, a->sel);
    }
    if (a->aod) {
        if (planets || force_draw) {
            draw_aod(a);
        }
        return;
    }
    if (planets && orbits_in_use(a) != a->orbits_used) {
        redraw_all(a);
    } else if (planets || moon || force_draw) {
        update(a, false);
    }
}

static void *create(lv_obj_t *root)
{
    av_t *a = lv_malloc_zeroed(sizeof(av_t));
    if (!a) {
        return NULL;
    }
    a->root = root;
    a->bg = calloc(FC_SW * FC_SH, sizeof(uint16_t));
    if (!a->bg || !fc_init(&a->fc, root)) {
        free(a->bg);
        lv_free(a);
        return NULL;
    }
    a->sel = -1;
    a->batt = -2;               /* so the first read counts as a change */
    a->sig = 0;
#ifdef AOS_SIM_BUILTIN
    a->bench = getenv("AVISOS_BENCH") != NULL;
    a->demo = getenv("AVISOS_TOCAR");
    a->b_t0 = (uint32_t)aos_hal_uptime_ms();
#endif
    cfg_read(&a->cfg, a->cfg_sig, sizeof(a->cfg_sig));
    a->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    apply_colors(a);
    scan(a);
    battery(a);
    a->scan_ms = a->batt_ms = (uint32_t)aos_hal_uptime_ms();
    struct tm now;
    aos_hal_time_now(&now);
    text_update(a, &now, true);
    build_bg(a);
    update(a, true);
    return a;
}

static void select_body(av_t *a, int what, uint32_t ms);

#ifdef AOS_SIM_BUILTIN
/* AVISOS_TOCAR=sol|luna|<slot 0..11>: as if that were tapped, as soon as it
 * is there, and held a minute. Nothing on the board. */
static void demo_select(av_t *a)
{
    if (!a->demo || a->aod) {
        return;
    }
    int what = strcmp(a->demo, "sol") == 0 ? SUN_SEL
             : strcmp(a->demo, "luna") == 0 ? MOON_IDX : atoi(a->demo);
    if (what == SUN_SEL || body_live(a, what)) {
        if (a->sel != what) {
            select_body(a, what, 60000);
        }
    }
}
#endif

static void refresh(void *ctx, const struct tm *now)
{
    av_t *a = ctx;
    if (!a) {
        return;
    }
#ifdef AOS_SIM_BUILTIN
    demo_select(a);
#endif
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!a->aod && up - a->cfg_ms > 10000) {
        a->cfg_ms = up;
        if (cfg_read(&a->cfg, a->cfg_sig, sizeof(a->cfg_sig))) {
            apply_cfg(a);
        }
    }
    if (a->sel >= 0 && (int32_t)(up - a->sel_until) >= 0) {
        int was = a->sel;
        caption_clear(a);
        if (was != SUN_SEL && !a->aod) {
            update(a, false);   /* the ring round it goes */
        }
    }
    /* the list once a second lit; dimmed, every refresh is a minute */
    if (a->aod || up - a->scan_ms >= 1000) {
        a->scan_ms = up;
        world(a, a->aod);
    }
    text_update(a, now, false);
}

static void set_aod(void *ctx, bool aod)
{
    av_t *a = ctx;
    if (!a || a->aod == aod) {
        return;
    }
    a->aod = aod;
    if (aod) {
        if (a->sel >= 0) {
            caption_clear(a);
        }
    } else {
        a->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        if (cfg_read(&a->cfg, a->cfg_sig, sizeof(a->cfg_sig))) {
            apply_colors(a);
        }
        scan(a);
        battery(a);
    }
    struct tm now;
    aos_hal_time_now(&now);
    text_update(a, &now, true);
    redraw_all(a);
}

static void select_body(av_t *a, int what, uint32_t ms)
{
    a->sel = what;
    a->sel_until = (uint32_t)aos_hal_uptime_ms() + ms;
    caption_for(a, what);
    update(a, false);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    av_t *a = ctx;
#ifdef AOS_SIM_BUILTIN
    if (a && a->bench && what == AOS_FACE_TOUCH_TAP) {
        printf("[avisos] tap at %d,%d (t=%u ms)\n", x, y, (unsigned)aos_hal_uptime_ms());
    }
#endif
    if (!a || what != AOS_FACE_TOUCH_TAP || a->aod) {
        return false;
    }
    float sx = x * 0.5f, sy = y * 0.5f;
    int best = -1;
    float best_d = 1e9f;
    uint64_t up = aos_hal_uptime_ms();
    for (int b = 0; b < BODIES; b++) {
        if (!body_live(a, b)) {
            continue;
        }
        geo_t g;
        body_geo(a, b, up, &g);
        float dx = sx - g.x, dy = sy - g.y;
        float d = sqrtf(dx * dx + dy * dy);
        /* a finger is wider than a planet: 22 px of the screen at least */
        float reach = LV_MAX(g.r + (g.sats ? 5.0f : 2.0f), 11.0f);
        if (d < reach && d < best_d) {
            best_d = d;
            best = b;
        }
    }
    if (best < 0) {
        float dx = sx - CX, dy = sy - CY;
        if (dx * dx + dy * dy < SUN_R * SUN_R) {
            best = SUN_SEL;
        }
    }
    if (best < 0) {
        return false;
    }
    select_body(a, best, CAPTION_MS);
    return true;
}

static void destroy(void *ctx)
{
    av_t *a = ctx;
    if (!a) {
        return;
    }
    fc_deinit(&a->fc);          /* the masks too; the canvas goes with root */
    free(a->bg);
    lv_free(a);
}

static bool avisos_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Órbita de notificaciones");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    /* "smoother" is read when the module is opened, that is when the face is
     * mounted: switched on with the face up, it counts from the next time */
    cfg_t c;
    cfg_read(&c, NULL, 0);
    face->frame_ms = c.fluid ? STEP_FLUID_MS : STEP_MS;
    return true;
}

AOS_FACE_ENTRY(avisos_get);
