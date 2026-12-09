/*
 * VUELOS - the aircraft: where they come from, how a reading becomes tracks,
 * and how they move between readings. The logic is P4OS's Vuelos
 * (apps/vuelos/main/vl_feed.c there), cut to the one source this watch can
 * reach and to the plane of the radar.
 *
 * The source: adsb.fi's open data,
 *
 *   https://opendata.adsb.fi/api/v3/lat/<lat>/lon/<lon>/dist/<NM>
 *
 * 250 NM at most, one request a second at most, for personal and
 * non-commercial use, citing adsb.fi with a link (README.md). It answers in
 * readsb's shape ("ac": [...]), the same as adsb.lol's v2. adsb.lol was the
 * plan, but it answers 426 Upgrade Required to HTTP/1.0, and the HAL's
 * client speaks HTTP/1.0 on purpose (aos_http.c); adsb.fi answers 1.0, and
 * its body is the same shape, so the day the client speaks 1.1 it is one
 * line (FEED_HOST and FEED_PATH).
 *
 * A reading every VL_INTERVAL_MS while the screen is on, none with it off:
 * the app is not a background one, so closed it asks nothing.
 *
 * Between readings an aircraft goes on by its ground speed and track from
 * the time of its fix. When the next reading comes, the difference between
 * where it was being drawn and where the new fix puts it is kept and faded
 * out over a second: it glides to the new track, it never jumps.
 *
 * Origin and destination come from adsbdb (api.adsbdb.com), by callsign,
 * one request when an aircraft is picked, kept in RAM while the app is open.
 *
 * VUELOS_FAKE=http://127.0.0.1:<port> (simulator) sends both to
 * tools/fake_adsb.py instead. On the board getenv() is always NULL.
 */
#include "vuelos.h"

#include "aos_hal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FEED_HOST   "https://opendata.adsb.fi"
#define FEED_PATH   "%s/api/v3/lat/%.4f/lon/%.4f/dist/%d"
#define ROUTE_HOST  "https://api.adsbdb.com"

#define PI_F        3.14159265f
#define KT_KMS      0.000514444f    /* a knot in km/s */
#define NM_KM       1.852f
#define MAX_RECS    400             /* read from a reading, before the nearest are kept */
#define CARRY_MS    40000u          /* how far past its fix an aircraft is carried */
#define KEEP_MS     50000u          /* gone from the readings this long: gone */
#define TIMEOUT_MS  30000u
#define LEAST_BYTES (48 * 1024)

static const char *host(const char *real)
{
    const char *f = getenv("VUELOS_FAKE");
    return f && f[0] ? f : real;
}

/* ---------------------------------------------------------------------------
 * A small JSON scanner: enough to walk an object's keys and an array's
 * values without building anything.
 * ------------------------------------------------------------------------- */

static const char *ws(const char *p)
{
    while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    return p;
}

/* past the string that starts at p (on its quote) */
static const char *str_skip(const char *p)
{
    p++;
    while (*p && *p != '"') p += p[0] == '\\' && p[1] ? 2 : 1;
    return *p ? p + 1 : p;
}

static const char *val_skip(const char *p)
{
    p = ws(p);
    if (*p == '"') return str_skip(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p = str_skip(p);
                continue;
            }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') {
                if (--depth == 0) return p + 1;
            }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

/* the string at p into out, escapes dropped (none of what is read here has
 * any that matter); false if p is not a string */
static bool str_get(const char *p, char *out, size_t n)
{
    p = ws(p);
    if (*p != '"') {
        if (n) out[0] = 0;
        return false;
    }
    p++;
    size_t o = 0;
    while (*p && *p != '"') {
        if (p[0] == '\\' && p[1]) p++;
        if (o + 1 < n) out[o++] = *p;
        p++;
    }
    out[o] = 0;
    return true;
}

static bool num_get(const char *p, float *out)
{
    p = ws(p);
    if (!((*p >= '0' && *p <= '9') || *p == '-' || *p == '.')) return false;
    char *e;
    float v = strtof(p, &e);
    if (e == p) return false;
    *out = v;
    return true;
}

typedef void (*member_fn)(const char *key, size_t klen, const char *val, void *user);

/* cb(key, value, user) for each member of the object at p; past it */
static const char *obj_walk(const char *p, member_fn cb, void *user)
{
    p = ws(p);
    if (*p != '{') return val_skip(p);
    p++;
    for (;;) {
        p = ws(p);
        if (*p == '}') return p + 1;
        if (*p != '"') return val_skip(p);
        const char *k = p + 1;
        const char *ke = str_skip(p);
        size_t kl = (size_t)(ke - 1 - k);
        p = ws(ke);
        if (*p != ':') return p;
        p = ws(p + 1);
        cb(k, kl, p, user);
        p = ws(val_skip(p));
        if (*p == ',') p++;
        else if (*p == '}') return p + 1;
        else return p;
    }
}

/* the value of the member "key" of the object at p, NULL if none */
static const char *obj_find(const char *p, const char *key)
{
    p = ws(p);
    if (*p != '{') return NULL;
    p++;
    size_t kn = strlen(key);
    for (;;) {
        p = ws(p);
        if (*p != '"') return NULL;
        const char *k = p + 1;
        const char *ke = str_skip(p);
        p = ws(ke);
        if (*p != ':') return NULL;
        p = ws(p + 1);
        if ((size_t)(ke - 1 - k) == kn && !strncmp(k, key, kn)) return p;
        p = ws(val_skip(p));
        if (*p != ',') return NULL;
        p++;
    }
}

static bool key_is(const char *k, size_t kl, const char *name)
{
    return strlen(name) == kl && !strncmp(k, name, kl);
}

/* ---------------------------------------------------------------------------
 * One aircraft of a reading
 * ------------------------------------------------------------------------- */

typedef struct {
    uint32_t hex;
    char     flight[10], reg[12], type[6], desc[34], cat[3];
    bool     ground, mil;
    bool     has_alt, has_gs, has_vr, has_trk, has_sq, has_pos;
    int32_t  alt_ft, vr_fpm;
    float    gs_kt, trk, lat, lon;
    float    age_s;             /* of the position */
    uint16_t sq;
    float    x, y, d;           /* km from the place */
} rec_t;

static uint32_t hex_of(const char *s)
{
    uint32_t v = 0, flag = 0;
    if (*s == '~') {
        flag = 1u << 24;
        s++;
    }
    for (int i = 0; i < 6 && *s; i++, s++) {
        char c = *s;
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
              : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        v = v << 4 | (uint32_t)d;
    }
    return v | flag;
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '_')) s[--n] = 0;
    size_t i = 0;
    while (s[i] == ' ') i++;
    if (i) memmove(s, s + i, n - i + 1);
}

/* only what the fonts draw: printable ASCII (the source's text is ASCII) */
static void ascii(char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || (unsigned char)*s > 0x7E) *s = '?';
}

static void member(const char *k, size_t kl, const char *v, void *user)
{
    rec_t *r = (rec_t *)user;
    char s[16];
    float f;
    if (key_is(k, kl, "hex")) {
        if (str_get(v, s, sizeof s)) r->hex = hex_of(s);
    } else if (key_is(k, kl, "flight")) {
        str_get(v, r->flight, sizeof r->flight);
        trim(r->flight);
        ascii(r->flight);
    } else if (key_is(k, kl, "r")) {
        str_get(v, r->reg, sizeof r->reg);
        ascii(r->reg);
    } else if (key_is(k, kl, "t")) {
        str_get(v, r->type, sizeof r->type);
        ascii(r->type);
    } else if (key_is(k, kl, "desc")) {
        str_get(v, r->desc, sizeof r->desc);
        trim(r->desc);
        ascii(r->desc);
    } else if (key_is(k, kl, "category")) {
        str_get(v, r->cat, sizeof r->cat);
    } else if (key_is(k, kl, "alt_baro") || key_is(k, kl, "altitude")) {
        if (str_get(v, s, sizeof s)) {
            if (!strcmp(s, "ground")) r->ground = true;
        } else if (num_get(v, &f)) {
            r->alt_ft = (int32_t)f;
            r->has_alt = true;
        }
    } else if (key_is(k, kl, "alt_geom")) {
        if (!r->has_alt && num_get(v, &f)) {
            r->alt_ft = (int32_t)f;
            r->has_alt = true;
        }
    } else if (key_is(k, kl, "gs") || key_is(k, kl, "speed")) {
        if (num_get(v, &f)) {
            r->gs_kt = f;
            r->has_gs = true;
        }
    } else if (key_is(k, kl, "track")) {
        if (num_get(v, &f)) {
            r->trk = f;
            r->has_trk = true;
        }
    } else if (key_is(k, kl, "true_heading") || key_is(k, kl, "mag_heading")) {
        if (!r->has_trk && num_get(v, &f)) {
            r->trk = f;
            r->has_trk = true;
        }
    } else if (key_is(k, kl, "baro_rate") || key_is(k, kl, "vert_rate")) {
        if (num_get(v, &f)) {
            r->vr_fpm = (int32_t)f;
            r->has_vr = true;
        }
    } else if (key_is(k, kl, "geom_rate")) {
        if (!r->has_vr && num_get(v, &f)) {
            r->vr_fpm = (int32_t)f;
            r->has_vr = true;
        }
    } else if (key_is(k, kl, "squawk")) {
        if (str_get(v, s, sizeof s) && strlen(s) == 4) {
            r->sq = (uint16_t)atoi(s);
            r->has_sq = true;
        }
    } else if (key_is(k, kl, "lat")) {
        if (num_get(v, &f)) {
            r->lat = f;
            r->has_pos = true;
        }
    } else if (key_is(k, kl, "lon")) {
        if (num_get(v, &f)) r->lon = f;
    } else if (key_is(k, kl, "seen_pos")) {
        if (num_get(v, &f)) r->age_s = f;
    } else if (key_is(k, kl, "dbFlags")) {
        if (num_get(v, &f)) r->mil = ((int)f & 1) != 0;
    }
}

/* ---------------------------------------------------------------------------
 * What an aircraft is drawn as: its emitter category, else its type
 * ------------------------------------------------------------------------- */

static bool type_in(const char *t, const char *const *list)
{
    for (; *list; list++)
        if (!strcmp(t, *list)) return true;
    return false;
}

static uint8_t kind_of(const char *c, const char *type, const rec_t *r)
{
    static const char *const HELI[] = {
        "R22", "R44", "R66", "EC20", "EC30", "EC35", "EC45", "EC55", "EC75", "AS50", "AS55", "AS65", "AS32",
        "H125", "H130", "H135", "H145", "H155", "H160", "H175", "B06", "B407", "B412", "B429", "B505", "A109",
        "A119", "A139", "A169", "A189", "S76", "S92", "H60", "UH1", "B212", "MI8", "MI17", "NH90", "EH10",
        "CH47", "K32", "BK17", "GAZL", "ALO3", NULL };
    static const char *const HEAVY[] = {
        "A332", "A333", "A338", "A339", "A342", "A343", "A345", "A346", "A359", "A35K", "A388", "A3ST", "B744",
        "B748", "B752", "B753", "B762", "B763", "B764", "B772", "B773", "B77L", "B77W", "B778", "B779", "B788",
        "B789", "B78X", "MD11", "DC10", "IL96", "A124", "C5M", "C17", "A400", "KC2", "K35R", "B742", "A306",
        "A30B", "BLCF", "A337", NULL };
    static const char *const PROP[] = {
        "AT43", "AT45", "AT72", "AT75", "AT76", "DH8A", "DH8B", "DH8C", "DH8D", "SF34", "JS41", "D328", "F50",
        "SW4", "B190", "E120", "C130", "C30J", "AN26", "L410", "DHC6", "CRJ1", "CRJ2", "CRJ7", "CRJ9", "CRJX",
        "E135", "E145", "E170", "E75L", "E75S", "E190", "E195", "E290", "E295", "BCS1", "BCS3", "RJ85",
        "RJ1H", "B461", "B462", "B463", "F70", "F100", "AJ27", "C919", "SU95", "PC12", "PC24", "C208", "BE20",
        "B350", "C25A", "C25B", "C25C", "C510", "C525", "C550", "C560", "C56X", "C680", "C68A", "C750", "E50P",
        "E55P", "LJ35", "LJ45", "LJ60", "FA7X", "FA8X", "F2TH", "F900", "GLF4", "GLF5", "GLF6", "GLEX", "CL30",
        "CL35", "CL60", "H25B", "PRM1", "HDJT", "SF50", "TBM7", "TBM8", "TBM9", NULL };
    static const char *const BALLOON[] = { "BALL", "SHIP", NULL };
    static const char *const GLIDER[] = { "GLID", "ASK21", "DG1T", "DISC", "DUO", "LS8", "ASW2", NULL };
    if (!strcmp(c, "C1") || !strcmp(c, "C2") || !strcmp(c, "C3")) return K_GROUND;
    if (!strcmp(c, "A7") || type_in(type, HELI)) return K_HELI;
    if (!strcmp(c, "B2") || type_in(type, BALLOON)) return K_BALLOON;
    if (!strcmp(c, "B1") || type_in(type, GLIDER)) return K_GLIDER;
    if (!strcmp(c, "B6")) return K_DRONE;
    if (!strcmp(c, "A5") || type_in(type, HEAVY)) return K_HEAVY;
    if (type_in(type, PROP)) return K_PROP;
    if (!strcmp(c, "A1") || !strcmp(c, "B4")) return K_LIGHT;
    if (!strcmp(c, "A2")) return K_PROP;
    if (!c[0] && type[0] && (type[0] == 'C' || type[0] == 'P' || type[0] == 'S') && type[1] >= '0' &&
        type[1] <= '9')
        return K_LIGHT;             /* C172, P28A, SR22 and the like */
    if (!c[0] && !type[0] && r->has_alt && r->alt_ft < 5000 && r->has_gs && r->gs_kt < 140) return K_LIGHT;
    return K_JET;
}

/* ---------------------------------------------------------------------------
 * Tracks
 * ------------------------------------------------------------------------- */

/* km east and north of the place; good to a few hundred metres at 250 NM */
static void to_plane(const vl_feed_t *f, float lat, float lon, float *x, float *y)
{
    float c = cosf((f->lat + lat) * 0.5f * PI_F / 180.0f);
    float dl = lon - f->lon;
    if (dl > 180) dl -= 360;
    if (dl < -180) dl += 360;
    *x = dl * 111.32f * c;
    *y = (lat - f->lat) * 110.57f;
}

void vl_ac_pos(const vl_ac_t *ac, uint32_t now, float *x, float *y)
{
    int32_t dt = (int32_t)(now - ac->fix_ms);
    if (dt < 0) dt = 0;
    if ((uint32_t)dt > CARRY_MS) dt = (int32_t)CARRY_MS;
    float t = (float)dt / 1000.0f;
    float px = ac->fx + ac->vx * t, py = ac->fy + ac->vy * t;
    int32_t de = (int32_t)(now - ac->e_ms);
    if (ac->e_ms && de >= 0 && de < 3000) {
        float k = expf(-(float)de / 450.0f);
        px += ac->ex * k;
        py += ac->ey * k;
    }
    *x = px;
    *y = py;
}

static int find(const vl_feed_t *f, uint32_t hex)
{
    for (int i = 0; i < f->nac; i++)
        if (f->ac[i].used && f->ac[i].hex == hex) return i;
    return -1;
}

static int rec_cmp(const void *x, const void *y)
{
    const rec_t *a = (const rec_t *)x, *b = (const rec_t *)y;
    return a->d < b->d ? -1 : a->d > b->d;
}

static void merge(vl_feed_t *f, const rec_t *r, uint32_t now)
{
    int i = find(f, r->hex);
    vl_ac_t *ac;
    bool fresh = i < 0;
    if (fresh) {
        for (i = 0; i < f->nac && f->ac[i].used; i++) {}
        if (i >= VL_MAX_AC) return;
        if (i == f->nac) f->nac++;
        ac = &f->ac[i];
        memset(ac, 0, sizeof *ac);
        ac->used = true;
        ac->hex = r->hex;
    } else {
        ac = &f->ac[i];
    }
    uint32_t fix_ms = now - (uint32_t)(r->age_s * 1000.0f);
    /* an older fix than the one held (a source that repeats itself) only
     * refreshes the rest */
    bool newer = fresh || (int32_t)(fix_ms - ac->fix_ms) > 200;

    float x_was = 0, y_was = 0;
    if (!fresh) vl_ac_pos(ac, now, &x_was, &y_was);

    if (r->flight[0]) snprintf(ac->flight, sizeof ac->flight, "%s", r->flight);
    if (r->reg[0]) snprintf(ac->reg, sizeof ac->reg, "%s", r->reg);
    if (r->type[0]) snprintf(ac->type, sizeof ac->type, "%s", r->type);
    if (r->desc[0]) snprintf(ac->desc, sizeof ac->desc, "%s", r->desc);
    if (r->cat[0]) snprintf(ac->cat, sizeof ac->cat, "%s", r->cat);
    ac->ground = r->ground;
    ac->mil = r->mil;
    ac->has_alt = r->has_alt && !r->ground;
    ac->alt_ft = r->alt_ft;
    ac->has_vr = r->has_vr;
    ac->vr_fpm = r->vr_fpm;
    ac->has_gs = r->has_gs;
    ac->gs_kt = r->gs_kt;
    if (r->has_trk) {
        ac->has_trk = true;
        ac->trk = r->trk;
    }
    ac->has_sq = r->has_sq;
    ac->sq = r->sq;
    ac->seen_ms = now;
    ac->kind = kind_of(ac->cat, ac->type, r);

    if (!newer) return;
    ac->fx = r->x;
    ac->fy = r->y;
    ac->fix_ms = fix_ms;
    float v = ac->has_gs && !(ac->ground && ac->gs_kt < 2) ? ac->gs_kt * KT_KMS : 0;
    float t = ac->trk * PI_F / 180.0f;
    ac->vx = v * sinf(t);
    ac->vy = v * cosf(t);
    ac->ex = ac->ey = 0;
    ac->e_ms = 0;
    if (!fresh) {
        float px, py;
        vl_ac_pos(ac, now, &px, &py);
        float ex = x_was - px, ey = y_was - py;
        /* farther than 3 km: a new track, not a correction */
        if (ex * ex + ey * ey < 9.0f) {
            ac->ex = ex;
            ac->ey = ey;
            ac->e_ms = now ? now : 1;
        }
    }
    /* the trail: one point a reading, where the fix was */
    ac->trail_x[ac->trail_i] = r->x;
    ac->trail_y[ac->trail_i] = r->y;
    ac->trail_i = (ac->trail_i + 1) % VL_TRAIL;
    if (ac->ntrail < VL_TRAIL) ac->ntrail++;
}

bool vl_feed_parse(vl_feed_t *f, const char *body, uint32_t now)
{
    const char *arr = obj_find(body, "ac");
    if (!arr) arr = obj_find(body, "aircraft");
    if (!arr) return false;
    rec_t *recs = (rec_t *)malloc(sizeof(rec_t) * MAX_RECS);
    if (!recs) return false;
    int n = 0;
    if (*arr == '[') {
        const char *p = arr + 1;
        while (n < MAX_RECS) {
            p = ws(p);
            if (*p != '{') break;
            rec_t *r = &recs[n];
            memset(r, 0, sizeof *r);
            p = obj_walk(p, member, r);
            p = ws(p);
            if (*p == ',') p++;
            if (!r->hex || !r->has_pos || r->age_s > 60) continue;
            if (r->lat < -85 || r->lat > 85 || r->lon < -180 || r->lon > 180) continue;
            to_plane(f, r->lat, r->lon, &r->x, &r->y);
            r->d = sqrtf(r->x * r->x + r->y * r->y);
            if (r->d > f->radius_km * 1.15f) continue;
            n++;
        }
    }
    qsort(recs, (size_t)n, sizeof(rec_t), rec_cmp);
    int m = n < VL_MAX_AC ? n : VL_MAX_AC;
    for (int i = 0; i < m; i++) merge(f, &recs[i], now);
    f->count = 0;
    for (int i = 0; i < n; i++)
        if (recs[i].d <= f->radius_km) f->count++;
    free(recs);
    f->ok_ms = now ? now : 1;
    f->readings++;
    return true;
}

/* the ones the last readings no longer have */
static void expire(vl_feed_t *f, uint32_t now)
{
    for (int i = 0; i < f->nac; i++) {
        vl_ac_t *ac = &f->ac[i];
        if (ac->used && now - ac->seen_ms > KEEP_MS) ac->used = false;
    }
    while (f->nac && !f->ac[f->nac - 1].used) f->nac--;
}

/* ---------------------------------------------------------------------------
 * Routes: adsbdb, by callsign
 * ------------------------------------------------------------------------- */

static void url_enc(const char *in, char *out, size_t n)
{
    size_t o = 0;
    for (; *in && o + 4 < n; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            out[o++] = (char)c;
        else
            o += (size_t)snprintf(out + o, n - o, "%%%02X", c);
    }
    out[o] = 0;
}

static void route_airport(const char *obj, char *code, size_t cn, char *city, size_t ctn)
{
    const char *v;
    code[0] = city[0] = 0;
    if ((v = obj_find(obj, "iata_code"))) str_get(v, code, cn);
    if (!code[0] && (v = obj_find(obj, "icao_code"))) str_get(v, code, cn);
    if ((v = obj_find(obj, "municipality"))) str_get(v, city, ctn);
    ascii(code);
    /* adsbdb's municipalities are in English and in UTF-8: what is not
     * Latin-1 is dropped by the font, so the city goes as it comes and
     * only control bytes are cleaned */
    for (char *s = city; *s; s++)
        if ((unsigned char)*s < 0x20) *s = ' ';
}

static void route_pump(vl_feed_t *f)
{
    if (f->route_id <= 0) return;
    aos_http_state_t hs = aos_hal_http_state(f->route_id);
    if (hs == AOS_HTTP_BUSY) return;
    vl_route_t *r = &f->routes[f->route_slot];
    r->state = 2;
    if (hs == AOS_HTTP_DONE && aos_hal_http_status(f->route_id) == 200) {
        const char *b = aos_hal_http_body(f->route_id);
        const char *resp = b ? obj_find(b, "response") : NULL;
        const char *fr = resp ? obj_find(resp, "flightroute") : NULL;
        const char *o = fr ? obj_find(fr, "origin") : NULL;
        const char *d = fr ? obj_find(fr, "destination") : NULL;
        if (o && d) {
            route_airport(o, r->from, sizeof r->from, r->from_city, sizeof r->from_city);
            route_airport(d, r->to, sizeof r->to, r->to_city, sizeof r->to_city);
            r->state = r->from[0] && r->to[0] ? 1 : 2;
        }
    }
    aos_hal_log("vuelos", "route %s: %s", r->flight, r->state == 1 ? "known" : "unknown");
    aos_hal_http_release(f->route_id);
    f->route_id = 0;
}

/* An airline's callsign: three letters and a number. A registration
 * (EC-ABC sent as ECABC) or a military callsign has no route to ask for. */
static bool airline_callsign(const char *s)
{
    if (strlen(s) < 4) return false;
    for (int i = 0; i < 3; i++)
        if (s[i] < 'A' || s[i] > 'Z') return false;
    return s[3] >= '0' && s[3] <= '9';
}

const vl_route_t *vl_route_of(vl_feed_t *f, const vl_ac_t *ac, bool ask)
{
    if (!ac->flight[0]) return NULL;
    for (int i = 0; i < VL_ROUTES; i++)
        if (f->routes[i].flight[0] && !strcmp(f->routes[i].flight, ac->flight)) return &f->routes[i];
    if (!ask || f->route_id > 0 || ac->ground || !airline_callsign(ac->flight)) return NULL;
    if (aos_hal_net_state() != AOS_NET_CONNECTED) return NULL;
    char cs[32], url[160];
    url_enc(ac->flight, cs, sizeof cs);
    snprintf(url, sizeof url, "%s/v0/callsign/%s", host(ROUTE_HOST), cs);
    int id = aos_hal_http_get(url, 16 * 1024);
    if (id <= 0) return NULL;
    f->route_id = id;
    f->route_slot = f->route_i;
    f->route_i = (f->route_i + 1) % VL_ROUTES;
    vl_route_t *r = &f->routes[f->route_slot];
    memset(r, 0, sizeof *r);
    snprintf(r->flight, sizeof r->flight, "%s", ac->flight);
    return r;
}

/* ---------------------------------------------------------------------------
 * The pump, from the app's timer
 * ------------------------------------------------------------------------- */

bool vl_feed_init(vl_feed_t *f)
{
    f->ac = (vl_ac_t *)calloc(VL_MAX_AC, sizeof(vl_ac_t));
    f->next = 0;
    return f->ac != NULL;
}

void vl_feed_free(vl_feed_t *f)
{
    if (f->id > 0) aos_hal_http_release(f->id);
    if (f->route_id > 0) aos_hal_http_release(f->route_id);
    f->id = f->route_id = 0;
    free(f->ac);
    f->ac = NULL;
}

void vl_feed_soon(vl_feed_t *f, uint32_t now)
{
    /* at least two seconds after the last one left: the source allows one a
     * second, and a finger on + and - should not be a burst */
    uint32_t t = f->t0 ? f->t0 + 2000u : now;
    f->next = (int32_t)(t - now) > 0 ? t : now;
}

/* The body's ceiling: the HAL sets it aside whole, in PSRAM, before asking.
 * An aircraft is about a kilobyte of readsb's JSON. */
static int feed_max(const vl_feed_t *f)
{
    float nm = f->radius_km / NM_KM;
    return nm <= 15 ? 128 * 1024 : nm <= 30 ? 256 * 1024 : nm <= 60 ? 512 * 1024 : 1024 * 1024;
}

bool vl_feed_pump(vl_feed_t *f, uint32_t now, bool active)
{
    if (!f->ac) return false;
    route_pump(f);
    expire(f, now);

    if (f->id > 0) {
        aos_http_state_t hs = aos_hal_http_state(f->id);
        if (hs == AOS_HTTP_BUSY) {
            if (now - f->t0 < TIMEOUT_MS) return false;
            aos_hal_log("vuelos", "adsb.fi: no answer in 30 s");
            aos_hal_http_release(f->id);
            f->id = 0;
            f->err = AOS_HTTP_ERR_RECV;
            f->next = now + 5000;
            return true;
        }
        int code = aos_hal_http_status(f->id);
        int len = aos_hal_http_len(f->id);
        if (hs == AOS_HTTP_DONE && code == 200) {
            uint32_t t1 = (uint32_t)aos_hal_uptime_ms();
            bool ok = vl_feed_parse(f, aos_hal_http_body(f->id), now);
            f->err = ok ? 0 : -200;
            f->bytes = len;
            aos_hal_log("vuelos", "adsb.fi: %d KB in %u ms, %d aircraft in %.0f km, parsed in %u ms%s", len / 1024,
                        (unsigned)(now - f->t0), f->count, (double)f->radius_km,
                        (unsigned)((uint32_t)aos_hal_uptime_ms() - t1), ok ? "" : " (not the expected shape)");
            f->next = f->t0 + VL_INTERVAL_MS;
        } else {
            f->err = code;
            aos_hal_log("vuelos", "adsb.fi: failed, %d", code);
            /* adsb.fi counts refused requests towards a temporary block of the
             * address: after a 429 or a 4xx, a long while */
            f->next = now + (code == 429 ? 120000u : code >= 400 ? 60000u
                           : code == AOS_HTTP_ERR_SIN_HORA ? 3000u : VL_INTERVAL_MS);
        }
        aos_hal_http_release(f->id);
        f->id = 0;
        return true;
    }

    if (!active || !f->have_place || (int32_t)(now - f->next) < 0) return false;
    if (aos_hal_net_state() != AOS_NET_CONNECTED) {
        f->next = now + 1000;
        return false;
    }
    char url[200];
    int nm = (int)ceilf(f->radius_km * 1.1f / NM_KM);
    if (nm < 1) nm = 1;
    if (nm > 250) nm = 250;
    snprintf(url, sizeof url, FEED_PATH, host(FEED_HOST), (double)f->lat, (double)f->lon, nm);
    /* less when the whole ceiling is not there in one piece */
    int max = feed_max(f), id;
    while ((id = aos_hal_http_get(url, max)) == -3 && max / 2 >= LEAST_BYTES) max /= 2;
    if (id <= 0) {
        if (id == -3) {
            f->err = AOS_HTTP_ERR_MEM;
            aos_hal_log("vuelos", "adsb.fi: no memory for a %d KB body", max / 1024);
        }
        f->next = now + 3000;
        return id == -3;
    }
    f->id = id;
    f->t0 = now ? now : 1;
    f->max = max;
    return false;
}
