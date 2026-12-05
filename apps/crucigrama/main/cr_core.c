/*
 * CRUCIGRAMA - the puzzle without the screen. See cr_core.h, and
 * tools/mk_pack.py for the pack's format.
 */
#include "cr_core.h"

#include <string.h>

/* ==========================================================================
 * The pack
 * ========================================================================== */

#define HEAD 8
#define LANG_ENTRY 24

static uint32_t rd32(const uint8_t *b)
{
    return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
}

static uint16_t rd16(const uint8_t *b)
{
    return (uint16_t)(b[0] | b[1] << 8);
}

bool cr_pack_open(cr_pack_t *pk, const char *path)
{
    memset(pk, 0, sizeof *pk);
    pk->f = fopen(path, "rb");
    if (!pk->f) {
        return false;
    }
    uint8_t h[HEAD + LANG_ENTRY * CR_LANGS];
    if (fread(h, 1, HEAD, pk->f) != HEAD || memcmp(h, "CRPK", 4) != 0 || h[4] != 1) {
        goto bad;
    }
    pk->nlang = h[5] > CR_LANGS ? CR_LANGS : h[5];
    pk->rec = rd16(h + 6);
    if (pk->rec < 46 || pk->nlang < 1
        || fread(h + HEAD, 1, (size_t)LANG_ENTRY * pk->nlang, pk->f) != (size_t)LANG_ENTRY * pk->nlang) {
        goto bad;
    }
    for (int i = 0; i < pk->nlang; i++) {
        const uint8_t *e = h + HEAD + LANG_ENTRY * i;
        cr_lang_t *l = &pk->lang[i];
        l->code[0] = (char)e[0];
        l->code[1] = (char)e[1];
        l->code[2] = 0;
        l->count = rd16(e + 2);
        l->edition = rd32(e + 4);
        l->rec_off = rd32(e + 8);
        l->nclues = rd32(e + 12);
        l->cidx_off = rd32(e + 16);
        l->ctext_off = rd32(e + 20);
        if (l->count > CR_PUZ_MAX) {
            l->count = CR_PUZ_MAX;
        }
    }
    return true;
bad:
    fclose(pk->f);
    pk->f = NULL;
    return false;
}

void cr_pack_close(cr_pack_t *pk)
{
    if (pk->f) {
        fclose(pk->f);
    }
    pk->f = NULL;
}

int cr_pack_lang(const cr_pack_t *pk, const char *code)
{
    for (int i = 0; i < pk->nlang; i++) {
        if (pk->lang[i].count && code[0] == pk->lang[i].code[0] && code[1] == pk->lang[i].code[1]) {
            return i;
        }
    }
    return -1;
}

void cr_puzzle_derive(cr_puzzle_t *p)
{
    memset(p->num, 0, sizeof p->num);
    memset(p->wa, -1, sizeof p->wa);
    memset(p->wd, -1, sizeof p->wd);
    p->nwords = 0;
    /* across words, in reading order */
    for (int r = 0; r < CR_N; r++) {
        int c = 0;
        while (c < CR_N) {
            if (!p->sol[r * CR_N + c]) {
                c++;
                continue;
            }
            int s = c;
            while (c < CR_N && p->sol[r * CR_N + c]) {
                c++;
            }
            if (c - s >= 3 && p->nwords < CR_MAXW) {
                cr_word_t *w = &p->w[p->nwords];
                w->len = (uint8_t)(c - s);
                w->down = 0;
                for (int k = 0; k < w->len; k++) {
                    w->cells[k] = (uint8_t)(r * CR_N + s + k);
                    p->wa[r * CR_N + s + k] = (int8_t)p->nwords;
                }
                p->nwords++;
            }
        }
    }
    /* down words, in reading order of their first square */
    for (int start = 0; start < CR_CELLS; start++) {
        int r = start / CR_N, c = start % CR_N;
        if (!p->sol[start] || (r > 0 && p->sol[start - CR_N])) {
            continue;
        }
        int e = r;
        while (e < CR_N && p->sol[e * CR_N + c]) {
            e++;
        }
        if (e - r >= 3 && p->nwords < CR_MAXW) {
            cr_word_t *w = &p->w[p->nwords];
            w->len = (uint8_t)(e - r);
            w->down = 1;
            for (int k = 0; k < w->len; k++) {
                w->cells[k] = (uint8_t)((r + k) * CR_N + c);
                p->wd[(r + k) * CR_N + c] = (int8_t)p->nwords;
            }
            p->nwords++;
        }
    }
    /* the numbers: every square that starts a word, in reading order */
    int n = 0;
    for (int i = 0; i < CR_CELLS; i++) {
        bool st = false;
        for (int k = 0; k < p->nwords; k++) {
            if (p->w[k].cells[0] == i) {
                st = true;
            }
        }
        if (st) {
            p->num[i] = (uint8_t)++n;
        }
    }
    for (int k = 0; k < p->nwords; k++) {
        p->w[k].num = p->num[p->w[k].cells[0]];
    }
}

static bool read_at(FILE *f, uint32_t off, void *buf, size_t n)
{
    return fseek(f, (long)off, SEEK_SET) == 0 && fread(buf, 1, n, f) == n;
}

bool cr_pack_get(cr_pack_t *pk, int li, int i, cr_puzzle_t *out)
{
    memset(out, 0, sizeof *out);
    if (!pk->f || li < 0 || li >= pk->nlang || i < 0 || i >= pk->lang[li].count) {
        return false;
    }
    const cr_lang_t *l = &pk->lang[li];
    uint8_t rec[64];
    if (!read_at(pk->f, l->rec_off + (uint32_t)i * pk->rec, rec, 46)) {
        return false;
    }
    memcpy(out->sol, rec, CR_CELLS);
    cr_puzzle_derive(out);
    int nw = rec[25];
    if (nw != out->nwords) {
        return false;            /* the pack and the derivation disagree */
    }
    for (int k = 0; k < nw; k++) {
        uint16_t id = rd16(rec + 26 + 2 * k);
        uint8_t ab[8];
        if (id >= l->nclues || !read_at(pk->f, l->cidx_off + 4u * id, ab, 8)) {
            return false;
        }
        uint32_t a = rd32(ab), b = rd32(ab + 4);
        uint32_t n = b > a ? b - a : 0;
        if (n > CR_CLUE_MAX - 1) {
            n = CR_CLUE_MAX - 1;
        }
        if (n && !read_at(pk->f, l->ctext_off + a, out->w[k].clue, n)) {
            return false;
        }
        out->w[k].clue[n] = 0;
    }
    return true;
}

/* ==========================================================================
 * Playing
 * ========================================================================== */

static int word_of(const cr_play_t *g, int cell, int down)
{
    return down ? g->p.wd[cell] : g->p.wa[cell];
}

int cr_play_word(const cr_play_t *g)
{
    int w = word_of(g, g->cur, g->down);
    return w >= 0 ? w : word_of(g, g->cur, !g->down);
}

static bool shown(const cr_play_t *g, int cell)
{
    return (g->r.shown >> cell) & 1;
}

static int first_empty(const cr_play_t *g, int w)
{
    const cr_word_t *wd = &g->p.w[w];
    for (int k = 0; k < wd->len; k++) {
        if (!g->r.put[wd->cells[k]]) {
            return wd->cells[k];
        }
    }
    return -1;
}

static void go_word(cr_play_t *g, int w)
{
    int e = first_empty(g, w);
    g->cur = e >= 0 ? e : g->p.w[w].cells[0];
    g->down = g->p.w[w].down;
}

void cr_play_start(cr_play_t *g)
{
    g->wrong = 0;
    g->down = 0;
    g->cur = 0;
    if (g->p.nwords) {
        /* the first word with a gap, or the first word */
        for (int w = 0; w < g->p.nwords; w++) {
            if (first_empty(g, w) >= 0) {
                go_word(g, w);
                return;
            }
        }
        go_word(g, 0);
    }
}

void cr_play_tap(cr_play_t *g, int cell)
{
    if (cell < 0 || cell >= CR_CELLS || !g->p.sol[cell]) {
        return;
    }
    if (cell == g->cur) {
        if (word_of(g, cell, !g->down) >= 0) {
            g->down = !g->down;
        }
        return;
    }
    g->cur = cell;
    if (word_of(g, cell, g->down) < 0) {
        g->down = !g->down;
    }
}

/* the next word, in clue order, that still has a gap: -1 if none */
static int next_gap_word(const cr_play_t *g, int from)
{
    for (int k = 1; k <= g->p.nwords; k++) {
        int w = (from + k) % g->p.nwords;
        if (first_empty(g, w) >= 0) {
            return w;
        }
    }
    return -1;
}

static void advance(cr_play_t *g, bool was_full)
{
    int w = cr_play_word(g);
    if (w < 0) {
        return;
    }
    const cr_word_t *wd = &g->p.w[w];
    int k = 0;
    while (k < wd->len && wd->cells[k] != g->cur) {
        k++;
    }
    if (was_full) {
        /* going over a word already written: one square on */
        if (k + 1 < wd->len) {
            g->cur = wd->cells[k + 1];
            return;
        }
    } else {
        for (int j = k + 1; j < wd->len; j++) {
            if (!g->r.put[wd->cells[j]]) {
                g->cur = wd->cells[j];
                return;
            }
        }
    }
    int nw = next_gap_word(g, w);
    if (nw >= 0) {
        go_word(g, nw);
    }
}

void cr_play_type(cr_play_t *g, uint8_t letter)
{
    if (cr_play_solved(g)) {
        return;
    }
    int w = cr_play_word(g);
    bool full = w >= 0 && first_empty(g, w) < 0;
    if (!shown(g, g->cur)) {
        g->r.put[g->cur] = letter;
        g->wrong &= ~(1u << g->cur);
        g->r.flags |= CR_F_STARTED;
    }
    advance(g, full);
}

void cr_play_erase(cr_play_t *g)
{
    if (cr_play_solved(g)) {
        return;
    }
    if (g->r.put[g->cur] && !shown(g, g->cur)) {
        g->r.put[g->cur] = 0;
        g->wrong &= ~(1u << g->cur);
        return;
    }
    int w = cr_play_word(g);
    if (w < 0) {
        return;
    }
    const cr_word_t *wd = &g->p.w[w];
    for (int k = 1; k < wd->len; k++) {
        if (wd->cells[k] == g->cur) {
            g->cur = wd->cells[k - 1];
            if (!shown(g, g->cur)) {
                g->r.put[g->cur] = 0;
                g->wrong &= ~(1u << g->cur);
            }
            return;
        }
    }
}

void cr_play_next_word(cr_play_t *g, int dir)
{
    if (!g->p.nwords) {
        return;
    }
    int w = cr_play_word(g);
    w = ((w < 0 ? 0 : w) + dir + g->p.nwords) % g->p.nwords;
    go_word(g, w);
}

static void reveal(cr_play_t *g, int cell)
{
    g->r.put[cell] = g->p.sol[cell];
    g->r.shown |= 1u << cell;
    g->wrong &= ~(1u << cell);
    g->r.flags |= CR_F_HELP | CR_F_STARTED;
}

bool cr_play_reveal_letter(cr_play_t *g)
{
    if (cr_play_solved(g)) {
        return false;
    }
    int target = -1;
    if (g->r.put[g->cur] != g->p.sol[g->cur]) {
        target = g->cur;
    } else {
        int w = cr_play_word(g);
        for (int k = 0; w >= 0 && k < g->p.w[w].len && target < 0; k++) {
            int c = g->p.w[w].cells[k];
            if (g->r.put[c] != g->p.sol[c]) {
                target = c;
            }
        }
        for (int c = 0; c < CR_CELLS && target < 0; c++) {
            if (g->p.sol[c] && g->r.put[c] != g->p.sol[c]) {
                target = c;
            }
        }
    }
    if (target < 0) {
        return false;
    }
    reveal(g, target);
    g->cur = target;
    if (word_of(g, target, g->down) < 0) {
        g->down = !g->down;
    }
    return true;
}

bool cr_play_reveal_word(cr_play_t *g)
{
    int w = cr_play_word(g);
    if (w < 0 || cr_play_solved(g)) {
        return false;
    }
    bool any = false;
    for (int k = 0; k < g->p.w[w].len; k++) {
        int c = g->p.w[w].cells[k];
        if (g->r.put[c] != g->p.sol[c]) {
            reveal(g, c);
            any = true;
        }
    }
    if (any && !cr_play_solved(g)) {
        int nw = next_gap_word(g, w);
        if (nw >= 0) {
            go_word(g, nw);
        }
    }
    return any;
}

int cr_play_check(cr_play_t *g)
{
    int n = 0;
    g->wrong = 0;
    for (int c = 0; c < CR_CELLS; c++) {
        if (g->p.sol[c] && g->r.put[c] && g->r.put[c] != g->p.sol[c]) {
            g->wrong |= 1u << c;
            n++;
        }
    }
    g->r.flags |= CR_F_CHECKED | CR_F_HELP;
    return n;
}

bool cr_play_full(const cr_play_t *g)
{
    for (int c = 0; c < CR_CELLS; c++) {
        if (g->p.sol[c] && !g->r.put[c]) {
            return false;
        }
    }
    return true;
}

bool cr_play_solved(const cr_play_t *g)
{
    for (int c = 0; c < CR_CELLS; c++) {
        if (g->p.sol[c] && g->r.put[c] != g->p.sol[c]) {
            return false;
        }
    }
    return g->p.nwords > 0;
}

/* ==========================================================================
 * Dates (proleptic Gregorian, H. Hinnant's days_from_civil)
 * ========================================================================== */

int32_t cr_days(int y, int m, int d)
{
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void cr_civil(int32_t z, int *y, int *m, int *d)
{
    z += 719468;
    int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    int32_t doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int32_t yy = yoe + era * 400;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int32_t mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yy + (*m <= 2);
}

int cr_daily_index(int32_t day, int count)
{
    if (count <= 0) {
        return 0;
    }
    int32_t k = (day - CR_EPOCH_DAY) % count;
    return k < 0 ? k + count : k;
}

/* ==========================================================================
 * The save: crucigrama.dat
 *
 *   0   "CRSV", u8 version 1, 3 bytes pad
 *   8   the stats: last_day, streak, best, solved, clean (i32 each)
 *   28  the pack edition of each language slot (u32 each)
 *   64  per language slot (es, en, de) CR_PUZ_MAX records of 32 bytes
 *
 * The file is made whole (38 KB) the first time something is saved, so a
 * record is then always written in its place: one fseek and 32 bytes.
 * ========================================================================== */

#define SV_HEAD 64
_Static_assert(sizeof(cr_rec_t) == 32, "the record is 32 bytes");

static long rec_at(int li, int i)
{
    return SV_HEAD + ((long)li * CR_PUZ_MAX + i) * (long)sizeof(cr_rec_t);
}

void cr_save_open(cr_save_t *s, const char *path)
{
    memset(&s->st, 0, sizeof s->st);
    snprintf(s->path, sizeof s->path, "%s", path);
    FILE *f = fopen(s->path, "rb");
    if (!f) {
        return;
    }
    uint8_t h[28];
    if (fread(h, 1, sizeof h, f) == sizeof h && memcmp(h, "CRSV", 4) == 0 && h[4] == 1) {
        s->st.last_day = (int32_t)rd32(h + 8);
        s->st.streak = (int32_t)rd32(h + 12);
        s->st.best = (int32_t)rd32(h + 16);
        s->st.solved = (int32_t)rd32(h + 20);
        s->st.clean = (int32_t)rd32(h + 24);
    }
    fclose(f);
}

static FILE *open_rw(cr_save_t *s)
{
    FILE *f = fopen(s->path, "r+b");
    if (f) {
        fseek(f, 0, SEEK_END);
        if (ftell(f) >= rec_at(CR_LANGS, 0)) {
            return f;
        }
        fclose(f);
    }
    /* new, or short: write it whole */
    f = fopen(s->path, "wb");
    if (!f) {
        return NULL;
    }
    uint8_t z[256];
    memset(z, 0, sizeof z);
    long left = rec_at(CR_LANGS, 0);
    while (left > 0) {
        size_t n = left > (long)sizeof z ? sizeof z : (size_t)left;
        if (fwrite(z, 1, n, f) != n) {
            fclose(f);
            return NULL;
        }
        left -= (long)n;
    }
    fclose(f);
    f = fopen(s->path, "r+b");
    if (f) {
        cr_stats_t keep = s->st;
        uint8_t h[28] = {'C', 'R', 'S', 'V', 1};
        int32_t v[5] = {keep.last_day, keep.streak, keep.best, keep.solved, keep.clean};
        memcpy(h + 8, v, sizeof v);        /* the board and the Mac are both little endian */
        fseek(f, 0, SEEK_SET);
        fwrite(h, 1, sizeof h, f);
    }
    return f;
}

bool cr_save_stats(cr_save_t *s)
{
    FILE *f = open_rw(s);
    if (!f) {
        return false;
    }
    uint8_t h[28] = {'C', 'R', 'S', 'V', 1};
    int32_t v[5] = {s->st.last_day, s->st.streak, s->st.best, s->st.solved, s->st.clean};
    memcpy(h + 8, v, sizeof v);
    bool ok = fseek(f, 0, SEEK_SET) == 0 && fwrite(h, 1, sizeof h, f) == sizeof h;
    fclose(f);
    return ok;
}

bool cr_save_get(cr_save_t *s, int li, int i, cr_rec_t *out)
{
    memset(out, 0, sizeof *out);
    if (li < 0 || li >= CR_LANGS || i < 0 || i >= CR_PUZ_MAX) {
        return false;
    }
    FILE *f = fopen(s->path, "rb");
    if (!f) {
        return false;
    }
    bool ok = fseek(f, rec_at(li, i), SEEK_SET) == 0 && fread(out, 1, sizeof *out, f) == sizeof *out;
    fclose(f);
    if (!ok) {
        memset(out, 0, sizeof *out);
    }
    return ok;
}

bool cr_save_put(cr_save_t *s, int li, int i, const cr_rec_t *r)
{
    if (li < 0 || li >= CR_LANGS || i < 0 || i >= CR_PUZ_MAX) {
        return false;
    }
    FILE *f = open_rw(s);
    if (!f) {
        return false;
    }
    bool ok = fseek(f, rec_at(li, i), SEEK_SET) == 0 && fwrite(r, 1, sizeof *r, f) == sizeof *r;
    fclose(f);
    return ok;
}

int cr_save_flags(cr_save_t *s, int li, uint8_t *out, int n)
{
    memset(out, 0, (size_t)n);
    if (li < 0 || li >= CR_LANGS) {
        return 0;
    }
    FILE *f = fopen(s->path, "rb");
    if (!f) {
        return 0;
    }
    if (n > CR_PUZ_MAX) {
        n = CR_PUZ_MAX;
    }
    int got = 0;
    if (fseek(f, rec_at(li, 0), SEEK_SET) == 0) {
        cr_rec_t r;
        for (; got < n && fread(&r, 1, sizeof r, f) == sizeof r; got++) {
            out[got] = r.flags;
        }
    }
    fclose(f);
    return got;
}

void cr_save_solved(cr_save_t *s, int32_t day, int32_t today, bool help)
{
    s->st.solved++;
    if (!help) {
        s->st.clean++;
    }
    if (day == today && s->st.last_day != today) {
        s->st.streak = s->st.last_day == today - 1 ? s->st.streak + 1 : 1;
        s->st.last_day = today;
        if (s->st.streak > s->st.best) {
            s->st.best = s->st.streak;
        }
    }
    cr_save_stats(s);
}

int cr_save_streak_now(const cr_save_t *s, int32_t today)
{
    return s->st.last_day >= today - 1 ? s->st.streak : 0;
}

void cr_save_edition(cr_save_t *s, int li, uint32_t edition)
{
    if (li < 0 || li >= CR_LANGS) {
        return;
    }
    uint8_t e[4] = {0};
    FILE *f = fopen(s->path, "rb");
    bool had = f != NULL;
    if (f) {
        if (fseek(f, 28 + 4 * li, SEEK_SET) != 0 || fread(e, 1, 4, f) != 4) {
            memset(e, 0, sizeof e);
        }
        fclose(f);
    }
    /* (no file yet: it is made now, with this edition) */
    if (had && rd32(e) == edition) {
        return;
    }
    f = open_rw(s);
    if (!f) {
        return;
    }
    cr_rec_t z;
    memset(&z, 0, sizeof z);
    if (fseek(f, rec_at(li, 0), SEEK_SET) == 0) {
        for (int i = 0; i < CR_PUZ_MAX; i++) {
            fwrite(&z, 1, sizeof z, f);
        }
    }
    memcpy(e, &edition, 4);
    if (fseek(f, 28 + 4 * li, SEEK_SET) == 0) {
        fwrite(e, 1, 4, f);
    }
    fclose(f);
}
