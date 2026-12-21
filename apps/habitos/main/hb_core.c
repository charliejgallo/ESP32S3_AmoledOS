/*
 * Habitos - the data: files, merge, streaks. See hb_core.h.
 */
#include "hb_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

/* -------------------------------------------------------------------------- */
/* Memory                                                                      */

void *hb_alloc(size_t n)
{
#ifdef ESP_PLATFORM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n);
#endif
    if (p) {
        memset(p, 0, n);
    }
    return p;
}

void *hb_realloc(void *p, size_t n)
{
#ifdef ESP_PLATFORM
    return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(p, n);
#endif
}

void hb_free(void *p)
{
#ifdef ESP_PLATFORM
    heap_caps_free(p);
#else
    free(p);
#endif
}

/* -------------------------------------------------------------------------- */
/* Dates (Howard Hinnant's civil <-> days, in 32 bits)                         */

int32_t hb_day(int year, int month, int mday)
{
    int32_t y   = year - (month <= 2);
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t mp  = (month + 9) % 12;
    int32_t doy = (153 * mp + 2) / 5 + mday - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void hb_civil(int32_t z, int *year, int *month, int *mday)
{
    z += 719468;
    int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    int32_t doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int32_t y   = yoe + era * 400;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int32_t mp  = (5 * doy + 2) / 153;
    int32_t d   = doy - (153 * mp + 2) / 5 + 1;
    int32_t m   = mp < 10 ? mp + 3 : mp - 9;
    *year  = (int)(y + (m <= 2));
    *month = (int)m;
    *mday  = (int)d;
}

int hb_wday(int32_t day)
{
    int w = (int)((day + 4) % 7);      /* 1970-01-01 was a Thursday */
    return w < 0 ? w + 7 : w;
}

/* -------------------------------------------------------------------------- */
/* Values                                                                      */

int32_t hb_val_parse(const char *s, const char **end)
{
    const char *p = s;
    bool neg = false;
    if (*p == '-' || *p == '+') {
        neg = (*p == '-');
        p++;
    }
    if (*p < '0' || *p > '9') {
        if (*p != '.' && *p != ',') {
            if (end) {
                *end = s;
            }
            return HB_NONE;
        }
    }
    int32_t ip = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        if (ip < 10000000) {
            ip = ip * 10 + (*p - '0');
        }
        p++;
        digits++;
    }
    int32_t frac = 0;
    int fd = 0;
    if (*p == '.' || *p == ',') {
        p++;
        while (*p >= '0' && *p <= '9') {
            if (fd < 3) {
                frac = frac * 10 + (*p - '0');
                fd++;
            }
            digits++;
            p++;
        }
    }
    if (!digits) {
        if (end) {
            *end = s;
        }
        return HB_NONE;
    }
    /* to hundredths, rounding the third decimal */
    while (fd < 3) {
        frac *= 10;
        fd++;
    }
    int32_t v = ip * 100 + (frac + 5) / 10;
    if (end) {
        *end = p;
    }
    return neg ? -v : v;
}

void hb_val_fmt(int32_t v, int dec, char *out, size_t n)
{
    if (v == HB_NONE) {
        snprintf(out, n, "-");
        return;
    }
    bool neg = v < 0;
    int32_t a = neg ? -v : v;
    if (dec <= 0) {
        snprintf(out, n, "%s%d", neg ? "-" : "", (int)((a + 50) / 100));
    } else if (dec == 1) {
        int32_t t = (a + 5) / 10;
        snprintf(out, n, "%s%d.%d", neg ? "-" : "", (int)(t / 10), (int)(t % 10));
    } else {
        snprintf(out, n, "%s%d.%02d", neg ? "-" : "", (int)(a / 100), (int)(a % 100));
    }
}

/* As few decimals as the value needs: what goes into the files. */
static void val_exact(int32_t v, char *out, size_t n)
{
    int32_t a = v < 0 ? -v : v;
    hb_val_fmt(v, a % 100 == 0 ? 0 : (a % 10 == 0 ? 1 : 2), out, n);
}

/* -------------------------------------------------------------------------- */
/* The habits file                                                             */

static const char *const TYPE_WORD[HB_TYPES] = { "si", "cuenta", "valor", "animo" };

const char *hb_type_word(int type)
{
    return (type >= 0 && type < HB_TYPES) ? TYPE_WORD[type] : "si";
}

bool hb_id_ok(const char *id)
{
    size_t n = strlen(id);
    if (n == 0 || n >= HB_ID_LEN) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

/* Copies at most cap-1 bytes, cut on a UTF-8 boundary, spaces trimmed. */
static void copy_field(char *dst, size_t cap, const char *src, size_t len)
{
    while (len && (*src == ' ' || *src == '\t')) {
        src++;
        len--;
    }
    while (len && (src[len - 1] == ' ' || src[len - 1] == '\t' || src[len - 1] == '\r')) {
        len--;
    }
    if (len > cap - 1) {
        len = cap - 1;
        while (len && ((unsigned char)src[len] & 0xC0) == 0x80) {
            len--;          /* do not split a character */
        }
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static int dec_of_step(int32_t step)
{
    return step % 100 == 0 ? 0 : (step % 10 == 0 ? 1 : 2);
}

int hb_defs_parse(const char *txt, size_t len, hb_def_t *defs, int max)
{
    int n = 0;
    size_t i = 0;
    if (len >= 3 && (unsigned char)txt[0] == 0xEF && (unsigned char)txt[1] == 0xBB &&
        (unsigned char)txt[2] == 0xBF) {
        i = 3;
    }
    while (i < len && n < max) {
        size_t s = i;
        while (i < len && txt[i] != '\n') {
            i++;
        }
        size_t e = i;
        i++;
        /* the fields of the line */
        const char *f[7] = { 0 };
        size_t fl[7] = { 0 };
        int nf = 0;
        size_t a = s;
        while (s < e && (txt[s] == ' ' || txt[s] == '\t')) {
            s++;
        }
        if (s >= e || txt[s] == '#' || txt[s] == '\r') {
            continue;
        }
        a = s;
        for (size_t k = s; k <= e && nf < 7; k++) {
            if (k == e || txt[k] == '|') {
                f[nf] = txt + a;
                fl[nf] = k - a;
                nf++;
                a = k + 1;
            }
        }
        if (nf < 3) {
            continue;
        }
        hb_def_t d;
        memset(&d, 0, sizeof d);
        copy_field(d.id, sizeof d.id, f[0], fl[0]);
        if (!hb_id_ok(d.id)) {
            continue;
        }
        bool dup = false;
        for (int k = 0; k < n; k++) {
            dup |= strcmp(defs[k].id, d.id) == 0;
        }
        if (dup) {
            continue;
        }
        char word[12];
        copy_field(word, sizeof word, f[1], fl[1]);
        d.type = HB_CHECK;
        for (int t = 0; t < HB_TYPES; t++) {
            if (strcmp(word, TYPE_WORD[t]) == 0) {
                d.type = (uint8_t)t;
            }
        }
        copy_field(d.name, sizeof d.name, f[2], fl[2]);
        if (!d.name[0]) {
            snprintf(d.name, sizeof d.name, "%s", d.id);
        }
        if (nf > 3) {
            copy_field(d.unit, sizeof d.unit, f[3], fl[3]);
        }
        char num[16];
        if (nf > 4) {
            copy_field(num, sizeof num, f[4], fl[4]);
            int32_t g = hb_val_parse(num, NULL);
            d.goal = (g == HB_NONE || g < 0) ? 0 : g;
        }
        d.step = d.type == HB_VALUE ? 10 : 100;
        if (nf > 5) {
            copy_field(num, sizeof num, f[5], fl[5]);
            int32_t st = hb_val_parse(num, NULL);
            if (st != HB_NONE && st > 0) {
                d.step = st;
            }
        }
        if (d.type == HB_MOOD || d.type == HB_CHECK) {
            d.step = 100;
        }
        if (d.type == HB_COUNT && d.step % 100) {
            d.step = 100;           /* a count goes by whole taps */
        }
        d.dec = (uint8_t)dec_of_step(d.step);
        d.color = (uint8_t)(n % HB_COLORS);
        if (nf > 6) {
            copy_field(num, sizeof num, f[6], fl[6]);
            if (num[0] >= '0' && num[0] < '0' + HB_COLORS && !num[1]) {
                d.color = (uint8_t)(num[0] - '0');
            }
        }
        defs[n++] = d;
    }
    return n;
}

/* The page writes the same two lines (web/habitos.html, escribirDefs). */
#define HB_DEFS_HEAD "# Habitos for AmoledOS, written by the portal page /habitos.\n" \
                     "# id|type|name|unit|goal|step|colour, type = si, cuenta, valor or animo\n"

size_t hb_defs_write(const hb_def_t *defs, int n, char *out, size_t cap)
{
    size_t p = 0;
    int w = snprintf(out, cap, "%s", HB_DEFS_HEAD);
    if (w < 0 || (size_t)w >= cap) {
        return 0;
    }
    p = (size_t)w;
    for (int i = 0; i < n; i++) {
        char goal[16] = "", step[16];
        if (defs[i].goal > 0) {
            val_exact(defs[i].goal, goal, sizeof goal);
        }
        val_exact(defs[i].step, step, sizeof step);
        w = snprintf(out + p, cap - p, "%s|%s|%s|%s|%s|%s|%d\n", defs[i].id,
                     hb_type_word(defs[i].type), defs[i].name, defs[i].unit, goal, step,
                     (int)defs[i].color);
        if (w < 0 || (size_t)w >= cap - p) {
            return 0;
        }
        p += (size_t)w;
    }
    return p;
}

/* -------------------------------------------------------------------------- */
/* Records                                                                     */

bool hb_vec_push(hb_vec_t *v, const hb_rec_t *r)
{
    if (v->n == v->cap) {
        int cap = v->cap ? v->cap * 2 : 256;
        hb_rec_t *nv = hb_realloc(v->v, (size_t)cap * sizeof *nv);
        if (!nv) {
            return false;
        }
        v->v = nv;
        v->cap = cap;
    }
    v->v[v->n++] = *r;
    return true;
}

void hb_vec_free(hb_vec_t *v)
{
    hb_free(v->v);
    v->v = NULL;
    v->n = v->cap = 0;
}

static int digits_at(const char *s, size_t len, int n)
{
    int32_t v = 0;
    for (int i = 0; i < n; i++) {
        if ((size_t)i >= len || s[i] < '0' || s[i] > '9') {
            return -1;
        }
        v = v * 10 + (s[i] - '0');
    }
    return (int)v;
}

int hb_recs_parse(const char *txt, size_t len, const hb_def_t *defs, int ndefs,
                  uint8_t src, hb_vec_t *out)
{
    int good = 0;
    size_t i = 0;
    while (i < len) {
        size_t s = i;
        while (i < len && txt[i] != '\n') {
            i++;
        }
        size_t e = i;
        i++;
        /* up to four tokens */
        const char *tk[4];
        size_t tl[4];
        int nt = 0;
        size_t k = s;
        while (k < e && nt < 4) {
            while (k < e && (txt[k] == ' ' || txt[k] == '\t' || txt[k] == '\r')) {
                k++;
            }
            if (k >= e) {
                break;
            }
            tk[nt] = txt + k;
            while (k < e && txt[k] != ' ' && txt[k] != '\t' && txt[k] != '\r') {
                k++;
            }
            tl[nt] = (size_t)(txt + k - tk[nt]);
            nt++;
        }
        if (nt < 4 || tk[0][0] == '#') {
            continue;
        }
        /* the day */
        if (tl[0] != 10 || tk[0][4] != '-' || tk[0][7] != '-') {
            continue;
        }
        int y = digits_at(tk[0], 4, 4), m = digits_at(tk[0] + 5, 2, 2),
            dd = digits_at(tk[0] + 8, 2, 2);
        if (y < 2000 || m < 1 || m > 12 || dd < 1 || dd > 31) {
            continue;
        }
        /* the stamp: exactly 14 digits, so a line cut short is dropped */
        if (tl[3] != 14) {
            continue;
        }
        int sd = digits_at(tk[3], 8, 8), st = digits_at(tk[3] + 8, 6, 6);
        if (sd < 0 || st < 0) {
            continue;
        }
        /* the value */
        int32_t val;
        if (tl[2] == 1 && tk[2][0] == '-') {
            val = HB_NONE;
        } else {
            const char *end;
            val = hb_val_parse(tk[2], &end);
            if (val == HB_NONE || end != tk[2] + tl[2]) {
                continue;
            }
        }
        /* the habit */
        int h = -1;
        for (int j = 0; j < ndefs; j++) {
            if (strlen(defs[j].id) == tl[1] && memcmp(defs[j].id, tk[1], tl[1]) == 0) {
                h = j;
                break;
            }
        }
        hb_rec_t r = {
            .day = hb_day(y, m, dd), .habit = (int16_t)h, .src = src, .val = val,
            .stamp = { sd, st },
        };
        if (!hb_vec_push(out, &r)) {
            break;
        }
        good++;
    }
    return good;
}

int hb_stamp_cmp(hb_stamp_t a, hb_stamp_t b)
{
    if (a.d != b.d) {
        return a.d < b.d ? -1 : 1;
    }
    if (a.t != b.t) {
        return a.t < b.t ? -1 : 1;
    }
    return 0;
}

hb_stamp_t hb_stamp_after(hb_stamp_t now, const hb_stamp_t *other)
{
    if (other && hb_stamp_cmp(now, *other) <= 0) {
        hb_stamp_t s = { other->d, other->t + 1 };
        return s;
    }
    return now;
}

static int rec_cmp(const void *pa, const void *pb)
{
    const hb_rec_t *a = pa, *b = pb;
    if (a->habit != b->habit) {
        return a->habit < b->habit ? -1 : 1;
    }
    if (a->day != b->day) {
        return a->day < b->day ? -1 : 1;
    }
    int c = hb_stamp_cmp(a->stamp, b->stamp);
    if (c) {
        return c;
    }
    return (int)a->src - (int)b->src;    /* the same second: the page wins */
}

void hb_recs_reduce(hb_vec_t *v, bool drop_erased)
{
    if (v->n > 1) {
        qsort(v->v, (size_t)v->n, sizeof *v->v, rec_cmp);
    }
    int w = 0;
    for (int i = 0; i < v->n; i++) {
        const hb_rec_t *r = &v->v[i];
        bool last = (i + 1 == v->n) || v->v[i + 1].habit != r->habit ||
                    v->v[i + 1].day != r->day;
        if (!last || r->habit < 0 || (drop_erased && r->val == HB_NONE)) {
            continue;
        }
        v->v[w++] = *r;
    }
    v->n = w;
}

size_t hb_rec_line(const hb_rec_t *r, const hb_def_t *defs, char *out, size_t cap)
{
    int y, m, d;
    hb_civil(r->day, &y, &m, &d);
    char val[16];
    if (r->val == HB_NONE) {
        snprintf(val, sizeof val, "-");
    } else {
        val_exact(r->val, val, sizeof val);
    }
    int w = snprintf(out, cap, "%04d-%02d-%02d %s %s %08d%06d\n", y, m, d,
                     defs[r->habit].id, val, (int)r->stamp.d, (int)r->stamp.t);
    return (w < 0 || (size_t)w >= cap) ? 0 : (size_t)w;
}

/* -------------------------------------------------------------------------- */
/* The merged state                                                            */

static void index_build(hb_data_t *d)
{
    int r = 0;
    for (int h = 0; h <= d->ndefs; h++) {
        while (r < d->recs.n && d->recs.v[r].habit < h) {
            r++;
        }
        d->first[h] = r;
    }
    d->first[d->ndefs] = d->recs.n;
}

void hb_data_build(hb_data_t *d, hb_vec_t *watch, hb_vec_t *web)
{
    hb_vec_free(&d->recs);
    for (int i = 0; watch && i < watch->n; i++) {
        hb_vec_push(&d->recs, &watch->v[i]);
    }
    for (int i = 0; web && i < web->n; i++) {
        hb_vec_push(&d->recs, &web->v[i]);
    }
    /* Erased days stay, with their stamps: a later change on the watch has to
     * beat the erase, also across a reload. */
    hb_recs_reduce(&d->recs, false);
    index_build(d);
}

void hb_data_free(hb_data_t *d)
{
    hb_vec_free(&d->recs);
}

/* The index of (h, day) in recs, or -(insertion point) - 1. */
static int find(const hb_data_t *d, int h, int32_t day)
{
    int lo = d->first[h], hi = d->first[h + 1];
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (d->recs.v[mid].day < day) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < d->first[h + 1] && d->recs.v[lo].day == day) {
        return lo;
    }
    return -lo - 1;
}

int32_t hb_get(const hb_data_t *d, int h, int32_t day)
{
    if (h < 0 || h >= d->ndefs) {
        return HB_NONE;
    }
    int i = find(d, h, day);
    return i >= 0 ? d->recs.v[i].val : HB_NONE;
}

bool hb_get_stamp(const hb_data_t *d, int h, int32_t day, hb_stamp_t *out)
{
    if (h < 0 || h >= d->ndefs) {
        return false;
    }
    int i = find(d, h, day);
    if (i < 0) {
        return false;
    }
    *out = d->recs.v[i].stamp;
    return true;
}

void hb_set(hb_data_t *d, int h, int32_t day, int32_t val, hb_stamp_t stamp)
{
    if (h < 0 || h >= d->ndefs) {
        return;
    }
    int i = find(d, h, day);
    if (i >= 0) {
        d->recs.v[i].val = val;
        d->recs.v[i].stamp = stamp;
        d->recs.v[i].src = HB_SRC_WATCH;
        return;
    }
    int at = -i - 1;
    hb_rec_t r = { .day = day, .habit = (int16_t)h, .src = HB_SRC_WATCH, .val = val,
                   .stamp = stamp };
    if (!hb_vec_push(&d->recs, &r)) {
        return;
    }
    memmove(&d->recs.v[at + 1], &d->recs.v[at],
            (size_t)(d->recs.n - 1 - at) * sizeof r);
    d->recs.v[at] = r;
    for (int k = h + 1; k <= d->ndefs; k++) {
        d->first[k]++;
    }
}

int32_t hb_last_before(const hb_data_t *d, int h, int32_t day, int32_t *at_day)
{
    if (h < 0 || h >= d->ndefs) {
        return HB_NONE;
    }
    int i = find(d, h, day);
    int k = i >= 0 ? i : -i - 2;
    for (; k >= d->first[h]; k--) {
        if (d->recs.v[k].val != HB_NONE) {
            if (at_day) {
                *at_day = d->recs.v[k].day;
            }
            return d->recs.v[k].val;
        }
    }
    return HB_NONE;
}

bool hb_counts(const hb_def_t *def, int32_t val)
{
    if (val == HB_NONE) {
        return false;
    }
    switch (def->type) {
    case HB_CHECK:
        return val > 0;
    case HB_COUNT:
        return val >= (def->goal > 0 ? def->goal : 100);
    default:
        return true;
    }
}

int hb_streak(const hb_data_t *d, int h, int32_t today)
{
    if (h < 0 || h >= d->ndefs) {
        return 0;
    }
    const hb_def_t *def = &d->defs[h];
    int32_t day = hb_counts(def, hb_get(d, h, today)) ? today : today - 1;
    int n = 0;
    while (hb_counts(def, hb_get(d, h, day))) {
        n++;
        day--;
    }
    return n;
}

int hb_best(const hb_data_t *d, int h)
{
    if (h < 0 || h >= d->ndefs) {
        return 0;
    }
    const hb_def_t *def = &d->defs[h];
    int best = 0, run = 0;
    int32_t prev = 0;
    for (int i = d->first[h]; i < d->first[h + 1]; i++) {
        const hb_rec_t *r = &d->recs.v[i];
        if (!hb_counts(def, r->val)) {
            run = 0;
            continue;
        }
        run = (run && r->day == prev + 1) ? run + 1 : 1;
        prev = r->day;
        if (run > best) {
            best = run;
        }
    }
    return best;
}

uint32_t hb_color(int i)
{
    static const uint32_t PAL[HB_COLORS] = {
        0x30D158, 0x40C8E0, 0x0A84FF, 0xBF5AF2, 0xFF375F, 0xFF9F0A, 0xFFD60A, 0xA2845E,
    };
    return PAL[(unsigned)i % HB_COLORS];
}
