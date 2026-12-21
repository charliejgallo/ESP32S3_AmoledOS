/*
 * RITMO - from the written song to events and note maps (see rt_song.h)
 */
#include "rt_song.h"

#include <stdlib.h>
#include <string.h>

#define MAX_BARS   64
#define MAX_NOTES  1100                 /* lead or bass notes of one song */

static const uint8_t SCALES[4][7] = {
    { 0, 2, 4, 5, 7, 9, 11 },           /* major */
    { 0, 2, 3, 5, 7, 9, 10 },           /* dorian */
    { 0, 2, 3, 5, 7, 8, 10 },           /* natural minor */
    { 0, 1, 3, 5, 7, 8, 10 },           /* phrygian */
};

typedef struct {
    int8_t lead, bass, drum, chord, arp;
    bool   section;
} bar_t;

typedef struct {
    uint32_t step, len;
    int16_t  midi, degree;
} tone_t;

/* drum flags per step */
enum { DF_KICK = 1, DF_SNARE = 2, DF_HAT = 4, DF_OPEN = 8, DF_CRASH = 16, DF_BASS = 32 };

/* --------------------------------------------------------------------------
 * Small helpers
 * -------------------------------------------------------------------------- */

uint32_t rt_midi_inc(int midi);         /* rt_synth.c */

uint32_t rt_step_sample(const rt_song_def_t *d, uint32_t step)
{
    /* RATE * 60 / (bpm * 4) samples a step, exactly: no drift */
    return (uint32_t)((uint64_t)step * (RT_RATE * 15u) / d->bpm);
}

int32_t rt_step_ms(const rt_song_def_t *d, uint32_t step)
{
    return (int32_t)((uint64_t)step * 15000u / d->bpm);
}

static int pid(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    return -1;
}

static bool degree_of(char c, int *out)
{
    if (c >= '0' && c <= '9') *out = c - '0';
    else if (c >= 'A' && c <= 'F') *out = c - 'A' + 10;
    else if (c >= 'u' && c <= 'w') *out = c - 'x';
    else return false;
    return true;
}

static int pitch(int scale, int degree)
{
    int oct = degree >= 0 ? degree / 7 : -((6 - degree) / 7);
    int d = degree - oct * 7;
    return oct * 12 + SCALES[scale][d];
}

static int parse_arr(const char *a, bar_t *bars)
{
    int n = 0;
    bool sec = false;
    while (*a && n < MAX_BARS) {
        if (*a == ' ') {
            a++;
            continue;
        }
        if (*a == '|') {
            sec = true;
            a++;
            continue;
        }
        if (strlen(a) < 5) break;
        bar_t *b = &bars[n++];
        b->lead = (int8_t)pid(a[0]);
        b->bass = (int8_t)pid(a[1]);
        b->drum = (int8_t)pid(a[2]);
        b->chord = (int8_t)(a[3] - '0');
        b->arp = (int8_t)(a[4] - '0');
        b->section = sec;
        sec = false;
        a += 5;
    }
    return n;
}

/* the notes of a melodic line: a pattern per bar, '-' carries on across bars */
static int collect(const rt_song_def_t *d, const bar_t *bars, int nbars, bool bass, tone_t *out)
{
    int n = 0;
    tone_t *cur = NULL;
    for (int b = 0; b < nbars; b++) {
        int p = bass ? bars[b].bass : bars[b].lead;
        int np = bass ? d->nbass : d->nlead;
        const char *pat = (p >= 0 && p < np) ? (bass ? d->bass[p] : d->lead[p]) : NULL;
        for (int i = 0; i < 16; i++) {
            char c = pat ? pat[i] : '.';
            uint32_t step = (uint32_t)(b * 16 + i);
            int deg;
            if (c == '-') {
                if (cur) cur->len++;
            } else if (degree_of(c, &deg)) {
                if (n >= MAX_NOTES) return n;
                cur = &out[n++];
                if (bass) deg += bars[b].chord;
                cur->step = step;
                cur->len = 1;
                cur->degree = (int16_t)deg;
                cur->midi = (int16_t)(d->root - (bass ? 24 : 0) + pitch(d->scale, deg));
            } else {
                cur = NULL;
            }
        }
    }
    return n;
}

/* --------------------------------------------------------------------------
 * Events
 * -------------------------------------------------------------------------- */

typedef struct {
    rt_ev_t *ev;
    int      n, cap;
} evlist_t;

static void ev_add(evlist_t *l, uint32_t start, uint32_t len, uint32_t inc, int kind, int vel)
{
    if (l->n >= l->cap) return;
    rt_ev_t *e = &l->ev[l->n++];
    e->start = start;
    e->len = len;
    e->inc = inc;
    e->kind = (uint8_t)kind;
    e->vel = (uint8_t)(vel > 255 ? 255 : vel);
}

static int ev_cmp(const void *a, const void *b)
{
    uint32_t x = ((const rt_ev_t *)a)->start, y = ((const rt_ev_t *)b)->start;
    return x < y ? -1 : x > y;
}

static bool lists_alloc(evlist_t *l, int nbars)
{
    int caps[RT_CH_N] = { nbars * 16, nbars * 16, nbars * 16, nbars * 16 * 3 };
    for (int c = 0; c < RT_CH_N; c++) {
        l[c].cap = caps[c];
        l[c].n = 0;
        l[c].ev = (rt_ev_t *)rt_alloc(sizeof(rt_ev_t) * (size_t)caps[c]);
        if (!l[c].ev) return false;
    }
    return true;
}

static uint8_t drum_flags(char c)
{
    switch (c) {
    case 'k': return DF_KICK;
    case 's': return DF_SNARE;
    case 'h': return DF_HAT;
    case 'o': return DF_OPEN;
    case 'K': return DF_KICK | DF_HAT;
    case 'S': return DF_SNARE | DF_HAT;
    case 'X': return DF_KICK | DF_SNARE;
    case 'c': return DF_CRASH | DF_KICK;
    default: return 0;
    }
}

/* --------------------------------------------------------------------------
 * The note maps
 * -------------------------------------------------------------------------- */

typedef struct {
    int grid;                           /* lead onsets on multiples of this step */
    int gap_ms;                         /* between one note (or a hold's end) and the next */
    int hold_steps, hold_ms;            /* a lead note this long becomes a hold */
    int drum_grid;                      /* where the lead rests, the kick and snare */
    int double_bars;                    /* a double every that many bars; 0: sections only */
} chart_rule_t;

static const chart_rule_t RULES[RT_DIFFS] = {
    { 4, 400, 8, 800, 8, 0 },
    { 2, 200, 6, 600, 4, 4 },
    { 1, 120, 6, 480, 2, 2 },
};

typedef struct {
    uint32_t step, len;
    int16_t  midi, degree;
    uint8_t  drum;                      /* 0: lead; else DF_KICK, DF_SNARE or DF_BASS */
} cand_t;

static int cand_cmp(const void *a, const void *b)
{
    const cand_t *x = a, *y = b;
    if (x->step != y->step) return x->step < y->step ? -1 : 1;
    return (int)x->drum - (int)y->drum;
}

static int reflect(int lane)
{
    if (lane > RT_LANES - 1) lane = 2 * (RT_LANES - 1) - lane;
    if (lane < 0) lane = -lane;
    if (lane > RT_LANES - 1) lane = RT_LANES - 1;
    return lane;
}

static int chart(rt_song_t *s, int diff, const bar_t *bars, int nbars, const tone_t *lead, int nlead,
                 const tone_t *bass, int nbass, const uint8_t *drums, cand_t *cand, bool doubles)
{
    const rt_song_def_t *d = s->def;
    const chart_rule_t *r = &RULES[diff];
    int steps = nbars * 16;
    int nc = 0;

    /* where the lead sounds */
    uint8_t *busy = (uint8_t *)calloc((size_t)steps, 1);
    if (!busy) return 0;
    for (int i = 0; i < nlead; i++) {
        /* hard: the drums and the bass may fill a note after its first eighth */
        uint32_t len = diff == RT_HARD && lead[i].len > 2 ? 2 : lead[i].len;
        for (uint32_t k = 0; k < len && lead[i].step + k < (uint32_t)steps; k++) busy[lead[i].step + k] = 1;
    }

    for (int i = 0; i < nlead; i++) {
        if (lead[i].step % (uint32_t)r->grid) continue;
        cand_t *c = &cand[nc++];
        c->step = lead[i].step;
        c->len = lead[i].len;
        c->midi = lead[i].midi;
        c->degree = lead[i].degree;
        c->drum = 0;
    }
    for (int st = 0; st < steps; st++) {
        if (st % r->drum_grid || busy[st]) continue;
        uint8_t f = drums[st];
        if (!(f & (DF_KICK | DF_SNARE))) continue;
        cand_t *c = &cand[nc++];
        memset(c, 0, sizeof(*c));
        c->step = (uint32_t)st;
        c->drum = (f & DF_SNARE) ? DF_SNARE : DF_KICK;
    }
    /* hard: where the lead and the drums leave room, the bass line */
    for (int i = 0; diff == RT_HARD && i < nbass; i++) {
        uint32_t st = bass[i].step;
        if (st % 2 || busy[st] || (drums[st] & (DF_KICK | DF_SNARE))) continue;
        cand_t *c = &cand[nc++];
        memset(c, 0, sizeof(*c));
        c->step = st;
        c->midi = bass[i].midi;
        c->drum = DF_BASS;
    }
    free(busy);
    qsort(cand, (size_t)nc, sizeof(cand_t), cand_cmp);

    rt_note_t *out = s->notes[diff];
    int n = 0, holds = 0, dbl = 0;
    int32_t last_end = -100000, lead_t = -100000;
    int lead_lane = 1, lead_midi = -1;
    int32_t beat = rt_step_ms(d, 4);
    for (int i = 0; i < nc && n < MAX_NOTES - 2; i++) {
        cand_t *c = &cand[i];
        int32_t t = rt_step_ms(d, c->step);
        if (t - last_end < r->gap_ms) continue;
        rt_note_t *no = &out[n];
        no->t = no->end = t;
        no->flags = 0;
        no->pair = -1;
        if (!c->drum) {
            int32_t len_ms = rt_step_ms(d, c->step + c->len) - t;
            if ((int)c->len >= r->hold_steps && len_ms >= r->hold_ms) {
                int32_t end = t + len_ms - r->gap_ms;
                if (end - t >= r->hold_ms * 6 / 10) {
                    no->end = end;
                    no->flags |= RT_NF_HOLD;
                    holds++;
                }
            }
            /* low notes left, high notes right, against the melody's range
             * around it; a new pitch never stays in the same lane */
            int lo = 127, hi = 0;
            for (int j = 0; j < nlead; j++) {
                int dj = (int)lead[j].step - (int)c->step;
                if (dj < -32 || dj > 32) continue;
                if (lead[j].midi < lo) lo = lead[j].midi;
                if (lead[j].midi > hi) hi = lead[j].midi;
            }
            int lane = hi > lo ? (c->midi - lo) * RT_LANES / (hi - lo + 1) : 1;
            if (lead_midi >= 0 && t - lead_t <= 2 * beat && c->midi != lead_midi && lane == lead_lane)
                lane = reflect(lane + (c->midi > lead_midi ? 1 : -1));
            lead_lane = lane;
            lead_midi = c->midi;
            lead_t = t;
            no->lane = (uint8_t)lane;
        } else {
            int bar = (int)(c->step / 16);
            if (c->drum == DF_BASS) no->lane = (uint8_t)((lead_lane >= 2 ? 0 : 2) + (c->midi & 1));
            else no->lane = (uint8_t)(c->drum == DF_KICK ? (bar & 1) : 2 + (bar & 1));
        }
        last_end = no->end;
        n++;

        /* the double: on a downbeat, the far side too */
        int bar = (int)(c->step / 16);
        bool down = (c->step % 16) == 0;
        bool want = down && (bars[bar].section || (r->double_bars && bar % r->double_bars == 0));
        if (doubles && want && !(no->flags & RT_NF_HOLD)) {
            rt_note_t *p = &out[n];
            *p = *no;
            p->lane = (uint8_t)(no->lane < 2 ? no->lane + 2 : no->lane - 2);
            p->flags = RT_NF_DOUBLE;
            no->flags |= RT_NF_DOUBLE;
            no->pair = (int16_t)n;
            p->pair = (int16_t)(n - 1);
            n++;
            dbl++;
        }
    }
    s->nnotes[diff] = n;
    s->nholds[diff] = holds;
    s->ndoubles[diff] = dbl;
    return n;
}

/* --------------------------------------------------------------------------
 * Building
 * -------------------------------------------------------------------------- */

static void finish(rt_song_t *s, evlist_t *l)
{
    for (int c = 0; c < RT_CH_N; c++) {
        qsort(l[c].ev, (size_t)l[c].n, sizeof(rt_ev_t), ev_cmp);
        s->ev[c] = l[c].ev;
        s->nev[c] = l[c].n;
    }
    rt_song_seek(s, 0);
}

bool rt_song_build(rt_song_t *s, int index, bool doubles)
{
    memset(s, 0, sizeof(*s));
    const rt_song_def_t *d = &RT_SONG_DEFS[index];
    s->def = d;
    s->index = index;
    bar_t bars[MAX_BARS];
    int nb = parse_arr(d->arr, bars);
    s->bars = nb;
    int steps = nb * 16;
    s->samples = rt_step_sample(d, (uint32_t)steps) + RT_RATE * RT_TAIL_MS / 1000;
    s->ms = (int32_t)((uint64_t)s->samples * 1000u / RT_RATE);
    s->beat_ms_x1000 = (int32_t)(60000000 / d->bpm);

    tone_t *lead = (tone_t *)rt_alloc(sizeof(tone_t) * MAX_NOTES);
    tone_t *bass = (tone_t *)rt_alloc(sizeof(tone_t) * MAX_NOTES);
    uint8_t *drums = (uint8_t *)calloc((size_t)steps, 1);
    cand_t *cand = (cand_t *)rt_alloc(sizeof(cand_t) * (size_t)(2 * MAX_NOTES + steps));
    evlist_t l[RT_CH_N];
    memset(l, 0, sizeof l);
    bool ok = lead && bass && drums && cand && lists_alloc(l, nb);
    for (int k = 0; ok && k < RT_DIFFS; k++) {
        s->notes[k] = (rt_note_t *)rt_alloc(sizeof(rt_note_t) * MAX_NOTES);
        if (!s->notes[k]) ok = false;
    }
    if (!ok) {
        rt_free(lead);
        rt_free(bass);
        free(drums);
        rt_free(cand);
        for (int c = 0; c < RT_CH_N; c++) rt_free(l[c].ev);
        rt_song_free(s);
        return false;
    }

    int nl = collect(d, bars, nb, false, lead);
    int nbs = collect(d, bars, nb, true, bass);
    for (int i = 0; i < nl; i++) {
        uint32_t a = rt_step_sample(d, lead[i].step), b = rt_step_sample(d, lead[i].step + lead[i].len);
        ev_add(&l[RT_CH_LEAD], a, b - a, rt_midi_inc(lead[i].midi), 0, 200);
    }
    for (int i = 0; i < nbs; i++) {
        uint32_t a = rt_step_sample(d, bass[i].step), b = rt_step_sample(d, bass[i].step + bass[i].len);
        uint32_t len = b - a;
        if (bass[i].len > 1) len -= (b - a) / (bass[i].len * 4);     /* a breath before the next */
        ev_add(&l[RT_CH_BASS], a, len, rt_midi_inc(bass[i].midi), 0, 210);
    }
    static const int8_t ARP[4] = { 0, 2, 4, 7 };
    for (int b = 0; b < nb; b++) {
        int chord = bars[b].chord;
        int base = d->root - 12;
        if (bars[b].arp == 1 || bars[b].arp == 2) {
            int every = bars[b].arp == 1 ? 1 : 2;
            for (int i = 0; i < 16; i += every) {
                uint32_t st = (uint32_t)(b * 16 + i);
                uint32_t a = rt_step_sample(d, st), e = rt_step_sample(d, st + (uint32_t)every);
                int m = base + pitch(d->scale, chord + ARP[(i / every) % 4]);
                ev_add(&l[RT_CH_ARP], a, (e - a) * 7 / 10, rt_midi_inc(m), ARP_PLUCK, 150 + ((i % 4) == 0) * 60);
            }
        } else if (bars[b].arp == 3) {
            uint32_t a = rt_step_sample(d, (uint32_t)(b * 16)), e = rt_step_sample(d, (uint32_t)(b * 16 + 16));
            for (int k = 0; k < 3; k++)
                ev_add(&l[RT_CH_ARP], a, e - a, rt_midi_inc(base + pitch(d->scale, chord + ARP[k])), ARP_PAD, 200);
        }
        int dp = bars[b].drum;
        const char *pat = dp >= 0 && dp < d->ndrum ? d->drum[dp] : NULL;
        for (int i = 0; pat && i < 16; i++) {
            uint8_t f = drum_flags(pat[i]);
            drums[b * 16 + i] = f;
            uint32_t a = rt_step_sample(d, (uint32_t)(b * 16 + i));
            int acc = (i % 4) == 0 ? 255 : 210;
            if (f & DF_KICK) ev_add(&l[RT_CH_DRUM], a, 0, 0, DR_KICK, acc);
            if (f & DF_SNARE) ev_add(&l[RT_CH_DRUM], a, 0, 0, DR_SNARE, acc);
            if (f & DF_HAT) ev_add(&l[RT_CH_DRUM], a, 0, 0, DR_HAT, (i % 2) ? 150 : 220);
            if (f & DF_OPEN) ev_add(&l[RT_CH_DRUM], a, 0, 0, DR_OPEN, 200);
            if (f & DF_CRASH) ev_add(&l[RT_CH_DRUM], a, 0, 0, DR_CRASH, 230);
        }
    }
    finish(s, l);

    for (int k = 0; k < RT_DIFFS; k++) chart(s, k, bars, nb, lead, nl, bass, nbs, drums, cand, doubles);

    rt_free(lead);
    rt_free(bass);
    free(drums);
    rt_free(cand);
    return true;
}

bool rt_song_build_clicks(rt_song_t *s, int bpm, int beats)
{
    static const rt_song_def_t CLICKS = { "clicks", 100, 60, 0, 0, NULL, 0, NULL, 0, NULL, 0, "" };
    static rt_song_def_t def;
    memset(s, 0, sizeof(*s));
    def = CLICKS;
    def.bpm = (uint8_t)bpm;
    s->def = &def;
    s->index = -1;
    int total = 4 + beats;
    s->bars = (total + 3) / 4;
    s->samples = rt_step_sample(&def, (uint32_t)(total * 4)) + RT_RATE / 2;
    s->ms = (int32_t)((uint64_t)s->samples * 1000u / RT_RATE);
    s->beat_ms_x1000 = (int32_t)(60000000 / bpm);
    evlist_t l[RT_CH_N];
    memset(l, 0, sizeof l);
    bool ok = true;
    for (int c = 0; c < RT_CH_N; c++) {
        l[c].cap = c == RT_CH_DRUM ? total : 1;
        l[c].ev = (rt_ev_t *)rt_alloc(sizeof(rt_ev_t) * (size_t)l[c].cap);
        if (!l[c].ev) ok = false;
    }
    s->notes[RT_EASY] = (rt_note_t *)rt_alloc(sizeof(rt_note_t) * (size_t)total);
    if (!ok || !s->notes[RT_EASY]) {
        for (int c = 0; c < RT_CH_N; c++) rt_free(l[c].ev);
        rt_song_free(s);
        return false;
    }
    for (int i = 0; i < total; i++) {
        uint32_t st = (uint32_t)(i * 4);
        ev_add(&l[RT_CH_DRUM], rt_step_sample(&def, st), 0, 0, i < 4 ? DR_CLICK_HI : DR_CLICK, 255);
        rt_note_t *n = &s->notes[RT_EASY][i];
        n->t = n->end = rt_step_ms(&def, st);
        n->lane = 0;
        n->flags = 0;
        n->pair = -1;
    }
    s->nnotes[RT_EASY] = total;
    finish(s, l);
    return true;
}

void rt_song_free(rt_song_t *s)
{
    for (int c = 0; c < RT_CH_N; c++) {
        rt_free(s->ev[c]);
        s->ev[c] = NULL;
        s->nev[c] = 0;
    }
    for (int k = 0; k < RT_DIFFS; k++) {
        rt_free(s->notes[k]);
        s->notes[k] = NULL;
        s->nnotes[k] = 0;
    }
}

int rt_song_peak_density(const rt_song_t *s, int diff)
{
    const rt_note_t *n = s->notes[diff];
    int cnt = s->nnotes[diff], best = 0, j = 0;
    for (int i = 0; i < cnt; i++) {
        while (n[i].t - n[j].t > 8000) j++;
        if (i - j + 1 > best) best = i - j + 1;
    }
    return best * 10 / 8;
}
