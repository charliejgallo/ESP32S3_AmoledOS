/*
 * Marcador - the model: rules, undo, and the file on the card.
 *
 * Every change pushes a snapshot of the whole score first (mr_snap_t), so
 * undoing is putting the last one back whatever the rule was: a point of
 * padel that also closed a set and the match, a match taken off the felt, a
 * new game. The games won (wins[]) are in the snapshot too, so undoing the
 * point that won a game also takes the win back.
 *
 * The five scores live in one file, <data>/marcador.sav: a header, the size
 * of the book and the book itself, written to a .tmp and renamed, so a
 * card pulled out in the middle keeps the previous one. A file of another
 * size (an older build) is ignored and the scores start again.
 */
#include "mr.h"

#include <stdio.h>
#include <string.h>

#define MR_MAGIC   0x4D524331u     /* "MRC1" */
#define MR_VERSION 1

bool mr_is_tennis(int mode)
{
    return mode == MR_TENIS || mode == MR_PADEL;
}

void mr_mode_defaults(mr_mode_t *m, int mode)
{
    memset(m, 0, sizeof *m);
    m->s.winner = -1;
    switch (mode) {
    case MR_TRUCO:
        m->np = 2;
        m->target = 30;
        break;
    case MR_POROTOS:
        m->np = 2;
        m->target = 30;
        break;
    case MR_TENIS:
    case MR_PADEL:
        m->np = 2;
        m->best = 3;
        m->golden = 0;
        break;
    default:
        m->np = 1;
        break;
    }
}

void mr_book_defaults(mr_book_t *b)
{
    for (int i = 0; i < MR_NMODES; i++) mr_mode_defaults(&b->m[i], i);
}

int mr_cap(const mr_mode_t *m, int mode)
{
    switch (mode) {
    case MR_TRUCO: return m->target;     /* past the end there is nothing */
    case MR_CONTADOR: return 9999;       /* the four wheels               */
    default: return 999;
    }
}

int mr_need_sets(const mr_mode_t *m)
{
    int best = m->best < 1 ? 1 : m->best;
    return best / 2 + 1;
}

bool mr_tiebreak(const mr_snap_t *s)
{
    return s->games[0] == 6 && s->games[1] == 6;
}

int mr_serving(const mr_snap_t *s)
{
    if (!mr_tiebreak(s)) return s->server;
    /* the first point by one, then two each */
    int n = s->pts[0] + s->pts[1];
    int k = (n + 1) / 2;
    return (k & 1) ? 1 - s->server : s->server;
}

static void push(mr_mode_t *m)
{
    if (m->nundo >= MR_UNDO) {
        memmove(&m->undo[0], &m->undo[1], sizeof(mr_snap_t) * (MR_UNDO - 1));
        m->nundo = MR_UNDO - 1;
    }
    m->undo[m->nundo++] = m->s;
}

/* who has reached the target, if anybody: the one who just scored first */
static int reached(const mr_mode_t *m, int last)
{
    if (m->target <= 0) return -1;
    if (last >= 0 && last < m->np && m->s.pts[last] >= m->target) return last;
    for (int i = 0; i < m->np; i++)
        if (m->s.pts[i] >= m->target) return i;
    return -1;
}

static void set_winner(mr_mode_t *m, int w)
{
    mr_snap_t *s = &m->s;
    if (w == s->winner) return;
    if (s->winner >= 0 && s->wins[s->winner] > 0) s->wins[s->winner]--;
    if (w >= 0) s->wins[w]++;
    s->winner = (int8_t)w;
}

void mr_rejudge(mr_mode_t *m, int mode)
{
    if (m->np < 1) m->np = 1;
    if (m->np > MR_MAXP) m->np = MR_MAXP;
    if (mr_is_tennis(mode)) {
        int need = mr_need_sets(m), w = -1;
        for (int i = 0; i < 2; i++)
            if (m->s.sets[i] >= need) w = i;
        set_winner(m, w);
        return;
    }
    if (mode == MR_TRUCO) {
        for (int i = 0; i < 2; i++)
            if (m->s.pts[i] > m->target) m->s.pts[i] = m->target;
    }
    if (m->s.winner >= m->np) set_winner(m, -1);
    set_winner(m, mode == MR_CONTADOR ? -1 : reached(m, m->s.winner));
}

bool mr_add(mr_mode_t *m, int mode, int who, int delta)
{
    if (who < 0 || who >= m->np || !delta) return false;
    int v = m->s.pts[who] + delta, cap = mr_cap(m, mode);
    if (v < 0) v = 0;
    if (v > cap) v = cap;
    if (v == m->s.pts[who]) return false;
    push(m);
    m->s.pts[who] = (int16_t)v;
    if (mode != MR_CONTADOR) set_winner(m, reached(m, who));
    return true;
}

bool mr_point(mr_mode_t *m, int a)
{
    if (a < 0 || a > 1) return false;
    mr_snap_t *s = &m->s;
    if (s->winner >= 0) return false;   /* the match is over: undo or a new one */
    push(m);
    int b = 1 - a;
    bool tb = mr_tiebreak(s), game = false;
    s->pts[a]++;
    if (tb) {
        game = s->pts[a] >= 7 && s->pts[a] - s->pts[b] >= 2;
    } else if (s->pts[a] >= 4 && (s->pts[a] - s->pts[b] >= 2 || m->golden)) {
        game = true;
    } else if (s->pts[a] == 4 && s->pts[b] == 4) {
        s->pts[a] = s->pts[b] = 3;      /* the advantage is lost: deuce again */
    }
    if (!game) return true;
    /* the serve goes across; after a tie-break, to the one who received its
     * first point, which is the same thing */
    s->server = (int8_t)(1 - s->server);
    s->pts[0] = s->pts[1] = 0;
    s->games[a]++;
    bool set = (s->games[a] >= 6 && s->games[a] - s->games[b] >= 2) || s->games[a] == 7;
    if (set) {
        if (s->ndone < MR_SETS) {
            s->done[s->ndone][0] = s->games[0];
            s->done[s->ndone][1] = s->games[1];
            s->ndone++;
        }
        s->sets[a]++;
        s->games[0] = s->games[1] = 0;
        if (s->sets[a] >= mr_need_sets(m)) set_winner(m, a);
    }
    return true;
}

bool mr_undo(mr_mode_t *m)
{
    if (!m->nundo) return false;
    m->s = m->undo[--m->nundo];
    return true;
}

bool mr_new_game(mr_mode_t *m, int mode, bool wins_too)
{
    mr_snap_t z;
    memset(&z, 0, sizeof z);
    z.winner = -1;
    if (!wins_too) memcpy(z.wins, m->s.wins, sizeof z.wins);
    /* tennis: whoever received first last match serves first now */
    if (mr_is_tennis(mode)) z.server = m->s.server;
    if (!memcmp(&z, &m->s, sizeof z)) return false;
    push(m);
    m->s = z;
    return true;
}

bool mr_swap_server(mr_mode_t *m)
{
    push(m);
    m->s.server = (int8_t)(1 - m->s.server);
    return true;
}

const char *mr_tennis_pts(const mr_mode_t *m, int who)
{
    static char buf[2][8];
    const mr_snap_t *s = &m->s;
    int a = s->pts[who], b = s->pts[1 - who];
    if (mr_tiebreak(s)) {
        snprintf(buf[who & 1], sizeof buf[0], "%d", a);
        return buf[who & 1];
    }
    if (a >= 3 && b >= 3) return a > b ? "AD" : "40";
    static const char *const P[] = { "0", "15", "30", "40" };
    return P[a < 0 ? 0 : a > 3 ? 3 : a];
}

/* --- the file ----------------------------------------------------------------- */

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t pad;
    uint32_t size;
} mr_head_t;

static void sav_path(char *out, size_t n, const char *ext)
{
    snprintf(out, n, "%s/marcador.%s", aos_hal_path_data(), ext);
}

bool mr_book_load(mr_book_t *b)
{
    char path[160];
    sav_path(path, sizeof path, "sav");
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    mr_head_t h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && h.magic == MR_MAGIC && h.version == MR_VERSION &&
              h.size == sizeof *b && fread(b, sizeof *b, 1, f) == 1;
    fclose(f);
    if (!ok) {
        mr_book_defaults(b);
        return false;
    }
    /* whatever the card says, nothing out of range reaches the scenes */
    for (int i = 0; i < MR_NMODES; i++) {
        mr_mode_t *m = &b->m[i];
        if (m->nundo > MR_UNDO) m->nundo = 0;
        if (m->np < 1 || m->np > MR_MAXP) m->np = i == MR_CONTADOR ? 1 : 2;
        if (i != MR_POROTOS && i != MR_CONTADOR) m->np = 2;
        if (i == MR_CONTADOR) m->np = 1;
        if (m->best != 1 && m->best != 3 && m->best != 5) m->best = 3;
        if (m->s.ndone > MR_SETS || m->s.ndone < 0) m->s.ndone = 0;
        if (m->s.winner < -1 || m->s.winner >= m->np) m->s.winner = -1;
        if (m->s.server < 0 || m->s.server > 1) m->s.server = 0;
    }
    return true;
}

bool mr_book_save(const mr_book_t *b)
{
    char tmp[160], fin[160];
    sav_path(tmp, sizeof tmp, "tmp");
    sav_path(fin, sizeof fin, "sav");
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    mr_head_t h = { MR_MAGIC, MR_VERSION, 0, sizeof *b };
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(b, sizeof *b, 1, f) == 1;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(tmp);
        return false;
    }
    remove(fin);
    return rename(tmp, fin) == 0;
}
