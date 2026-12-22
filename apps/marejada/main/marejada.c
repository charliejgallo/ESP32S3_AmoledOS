/*
 * MAREJADA - a race of jet skis in 3D: the app (see mj_app.h for the map)
 */
#include "mj_app.h"
#include "mj_pak.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>

#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#endif

#define TICK_MS       2
#define STRIP         20            /* rows a blit: what the panel's bus takes */
#define WORKER_STACK  (12 * 1024)
#define PS_SPARE      (220 * 1024)  /* PSRAM left for the rest of the watch   */
#define GHOST_MAGIC   0x32474A4Du

const float g_sigma[SEA_N] = { 0.10f, 0.20f, 0.32f, 0.46f };

#if !defined(__XTENSA__)
uint32_t mj_host_cycles(void);
uint32_t mj_host_cycles(void) { return (uint32_t)aos_hal_uptime_ms() * 240000u; }
#endif

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

void app_snd(const app_t *a, int id)
{
    if (a->o.sfx) mj_snd(id);
}

/* --------------------------------------------------------------------------
 * Preferences and records
 * -------------------------------------------------------------------------- */

static const struct { const char *key; uint16_t off; int16_t lo, hi, def; } PREF[] = {
#define P(k, f, lo, hi, d) { "mj_" k, offsetof(opts_t, f), lo, hi, d }
    P("mode", mode, 0, GM_FREE, GM_RACE),
    P("place", place, 0, PL_N - 1, PL_CORAL),
    P("sky", sky, 0, SKY_N - 1, SKY_DAY),
    P("sea", sea, 0, SEA_N - 1, 1),
    P("diff", diff, 0, DF_N - 1, DF_NORMAL),
    P("laps", laps, 1, 3, 2),
    P("rev", rev, 0, 1, 0),
    P("ctl", control, 0, 1, CT_TILT),
    P("auto", autogas, 0, 1, 1),
    P("sens", sens, 0, 2, 1),
    P("cam", cam, 0, CAM_N - 1, CAM_NEAR),
    P("sfx", sfx, 0, 1, 1),
    P("fps", fps, 0, 1, 0),
    P("craft", me.craft, 0, CR_N - 1, CR_CLASICA),
    P("p1", me.paint, 0, PAL_N - 1, 0),
    P("p2", me.paint2, 0, PAL_N - 1, 8),
    P("suit", me.suit, 0, PAL_N - 1, 1),
    P("helm", me.helmet, 0, PAL_N - 1, 8),
    P("num", me.number, 0, 99, 7),
#undef P
};
#define PREF_N (int)(sizeof PREF / sizeof PREF[0])

static void prefs_load(app_t *a)
{
    for (int i = 0; i < PREF_N; i++) {
        int32_t v;
        int *o = (int *)(void *)((char *)&a->o + PREF[i].off);
        *o = aos_hal_pref_get_i32(PREF[i].key, &v) && v >= PREF[i].lo && v <= PREF[i].hi ? (int)v : PREF[i].def;
    }
}

void app_prefs_save(app_t *a)
{
    for (int i = 0; i < PREF_N; i++) {
        int32_t v;
        int o = *(int *)(void *)((char *)&a->o + PREF[i].off);
        if (!aos_hal_pref_get_i32(PREF[i].key, &v) || v != o) aos_hal_pref_set_i32(PREF[i].key, o);
    }
}

/* kinds: "l" the best lap and "t" the best time trial (hundredths), "g" the
 * most buoys against the clock, "w" races won */
static void rec_key(char *b, size_t n, const char *kind, int place, int rev, int laps)
{
    snprintf(b, n, "mj_%s%d%d%d", kind, place, rev, laps);
}
int32_t rec_get(const char *kind, int place, int rev, int laps)
{
    char k[16];
    int32_t v;
    rec_key(k, sizeof k, kind, place, rev, laps);
    return aos_hal_pref_get_i32(k, &v) ? v : 0;
}
void rec_set(const char *kind, int place, int rev, int laps, int32_t v)
{
    char k[16];
    rec_key(k, sizeof k, kind, place, rev, laps);
    aos_hal_pref_set_i32(k, v);
}

/* --------------------------------------------------------------------------
 * Drawing, on both cores
 * -------------------------------------------------------------------------- */

static bool slots_empty(const app_t *a) { return !a->slot[0].built && !a->slot[1].built; }

/* one band of the oldest unfinished frame; false: there is none to take */
static bool raster_one(app_t *a, int core)
{
    int pick = -1;
    for (int i = 0; i < 2; i++) {
        if (!a->slot[i].built || __atomic_load_n(&a->bq[i].next, __ATOMIC_ACQUIRE) >= (uint32_t)a->slot[i].nband) continue;
        if (pick < 0 || (int32_t)(a->slot[i].seq - a->slot[pick].seq) < 0) pick = i;
    }
    if (pick < 0) return false;
    slot_t *s = &a->slot[pick];
    uint32_t b = __atomic_fetch_add(&a->bq[pick].next, 1, __ATOMIC_ACQ_REL);
    if (b >= (uint32_t)s->nband) return true;
    ras_core_t *co = &a->core[core];
    ras_band(co, &s->rf, (int)b);
    bool low = s->rf.rows < MJ_H;
    int high = low ? RAS_BAND * 2 : RAS_BAND, y0 = (int)b * high;
    uint16_t *out = a->fb[s->fb] + y0 * MJ_W;
    uint32_t t0 = mj_cycles();
    ras_out(co, out, low);
    uint32_t t1 = mj_cycles();
    hud_band(&s->hf, out, y0, y0 + high);
    co->pf.c[PF_COPY] += t1 - t0;
    co->pf.c[PF_HUD] += mj_cycles() - t1;
    if (__atomic_add_fetch(&a->bq[pick].done, 1, __ATOMIC_ACQ_REL) == (uint32_t)s->nband) {
        a->fb_seq[s->fb] = s->seq;
        __atomic_store_n(&a->fb_state[s->fb], FB_READY, __ATOMIC_RELEASE);
        __atomic_store_n(&s->built, false, __ATOMIC_RELEASE);
    }
    return true;
}

/* the profile's 32-bit counters are folded by their own core */
static void fold(app_t *a, int core)
{
    for (int k = 0; k < PF_N; k++) {
        a->pc[core][k] += a->core[core].pf.c[k];
        a->core[core].pf.c[k] = 0;
    }
}

static void stats_reset(app_t *a)
{
    memset(a->pc, 0, sizeof a->pc);
    a->n_built = a->n_pushed = a->n_full = a->sv = a->st = 0;
    a->min_int = a->min_ps = 0xFFFFFFFFu;
    a->stat_t0 = now_ms();
}

static void stats_heap(app_t *a)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    if (hi < a->min_int) a->min_int = hi;
    if (hp < a->min_ps) a->min_ps = hp;
}

/* one line in the log, and on the card: the log's ring turns over */
static void stats_line(app_t *a)
{
    static const char *const N[PF_N] = { "step", "sea", "wake", "land", "trees", "things", "mesh", "skis", "bodyv", "seat", "sky", "solid", "water", "fx", "hud", "copy", "push", "wait" };
    uint32_t ms = now_ms() - a->stat_t0, n = a->n_pushed, nb = a->n_built;
    if (!ms || n < 10 || !nb) return;
    char b[560];
    unsigned f10 = (unsigned)(n * 10000u / ms);
    int k = snprintf(b, sizeof b, "place %d mode %d sky %d craft %d cam %d: %u frames (%u built), %u.%u fps, full %u, %u vertices %u triangles, internal %u psram %u, strips %s, %d buffers;",
                     a->r_place, a->r_mode, a->r_sky, a->o.me.craft, a->o.cam, (unsigned)n, (unsigned)nb, f10 / 10, f10 % 10, (unsigned)a->n_full, (unsigned)(a->sv / nb),
                     (unsigned)(a->st / nb), (unsigned)a->min_int, (unsigned)a->min_ps,
#if defined(ESP_PLATFORM)
                     esp_ptr_internal(a->core[0].c) && esp_ptr_internal(a->core[1].c) && esp_ptr_internal(a->core[0].z) && esp_ptr_internal(a->core[1].z) ? "internal" : "PSRAM",
#else
                     "-",
#endif
                     a->nfb);
    for (int c = 0; c < 2; c++) {
        k += snprintf(b + k, sizeof b - (size_t)k, " core %d", c);
        for (int i = 0; i < PF_N && k < (int)sizeof b - 24; i++) {
            unsigned t10 = (unsigned)((uint32_t)(a->pc[c][i] >> 5) / nb / 750u);        /* cycles to tenths of ms a frame */
            if (t10) k += snprintf(b + k, sizeof b - (size_t)k, " %s %u.%u", N[i], t10 / 10, t10 % 10);
        }
        if (k > (int)sizeof b - 40) break;
    }
    aos_hal_log("marejada", "%s", b);
    char path[96];
    snprintf(path, sizeof path, "%s/marejada_stats.txt", aos_hal_path_apps());
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "%s\n", b);
        fclose(f);
    }
}

/* --------------------------------------------------------------------------
 * The worker: loading, and the race
 * -------------------------------------------------------------------------- */

static float s_dt;
static uint32_t s_built_ms, s_slept_ms;

static void nap(app_t *a)
{
    uint32_t t0 = mj_cycles();
    aos_hal_worker_sleep(1);
    a->core[0].pf.c[PF_WAIT] += mj_cycles() - t0;
    s_slept_ms = now_ms();
}

static void my_look(app_t *a)
{
    look_t l;
    look_of(&l, &a->o.me);
    scene_look(&a->sc, 0, &l);
}

static bool place_ready(app_t *a, int place, int sky, float sigma)
{
    if (a->menu_place != place) a->menu_place = -1;
    if (!scene_place(&a->sc, place, sky, sigma)) {
        /* give the third frame back, and once more */
        if (a->nfb < 3) return false;
        a->nfb = 2;
        free(a->fb[2]);
        a->fb[2] = NULL;
        if (!scene_place(&a->sc, place, sky, sigma)) return false;
    }
    a->menu_place = place;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    if (a->nfb == 3 && hp < PS_SPARE) {
        a->nfb = 2;
        free(a->fb[2]);
        a->fb[2] = NULL;
    } else if (a->nfb == 2 && hp > PS_SPARE + MJ_W * MJ_H * 2 && (a->fb[2] = (uint16_t *)mj_malloc(MJ_W * MJ_H * 2)) != NULL) {
        a->fb_state[2] = FB_FREE;
        a->nfb = 3;
    }
    my_look(a);
    look_t l;
    for (int i = 1; i < GM_MAXR; i++) {
        look_rival(&l, i - 1, 0);
        scene_look(&a->sc, i, &l);
    }
    /* the ghost: white all over */
    style_t g = { 0, 8, 8, 8, 8, 0 };
    look_of(&l, &g);
    scene_look(&a->sc, GM_MAXR, &l);
    return true;
}

static int ghost_key(int place, int rev, int laps) { return place * 100 + rev * 10 + laps; }

static void ghost_path(char *b, size_t n, int key)
{
    snprintf(b, n, "%s/marejada_ghost%03d.bin", aos_hal_path_apps(), key);
}

typedef struct { uint32_t magic; int32_t n; float time; } ghost_head_t;

static void ghost_load(app_t *a, int key)
{
    game_t *g = &a->game;
    if (!g->ghost || a->ghost_have == key) return;
    a->ghost_have = key;
    g->nghost = 0;
    a->ghost_time = 0;
    char p[96];
    ghost_path(p, sizeof p, key);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    ghost_head_t h;
    if (fread(&h, sizeof h, 1, f) == 1 && h.magic == GHOST_MAGIC && h.n > 1 && h.n <= GHOST_MAX && fread(g->ghost, sizeof(ghost_s), (size_t)h.n, f) == (size_t)h.n) {
        g->nghost = (int)h.n;
        a->ghost_time = h.time;
    }
    fclose(f);
}

static void ghost_save(app_t *a)
{
    game_t *g = &a->game;
    if (!g->rec || !g->ghost || g->nrec < 2) return;
    /* what was just ridden is the ghost now */
    ghost_s *t = g->ghost;
    g->ghost = g->rec;
    g->rec = t;
    g->nghost = g->nrec;
    g->nrec = 0;
    a->ghost_time = g->r[g->me].time;
    a->ghost_have = ghost_key(a->r_place, a->r_rev, a->r_laps);
    char p[96];
    ghost_path(p, sizeof p, a->ghost_have);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    ghost_head_t h = { GHOST_MAGIC, g->nghost, a->ghost_time };
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(g->ghost, sizeof(ghost_s), (size_t)g->nghost, f) == (size_t)g->nghost;
    if (fclose(f) != 0) ok = false;
    if (!ok) {
        remove(p);
        aos_hal_log("marejada", "the ghost was not saved");
    }
}

static void menu_game(app_t *a)
{
    static const int team[GM_LEGS] = { 0, 1, 2 };
    a->sc.orbit = 0;
    a->sc.world.reverse = false;
    game_start(&a->game, &a->sc.world, &a->sc.sea, GM_RACE, DF_NORMAL, 99, false, a->o.me.craft, team, now_ms() | 1u);
    a->game.t = -0.4f;
    a->game.count = 0;
    a->sc.cam_mode = CAM_NEAR;
    scene_cam_reset(&a->sc);
    fx_clear(&a->sc.fx);
}

static bool job_boot(app_t *a)
{
    char path[96];
    snprintf(path, sizeof path, "%s/marejada.pak", aos_hal_path_apps());
    uint32_t t0 = now_ms();
    if (!mj_pak_open(path)) {
        aos_hal_log("marejada", "no %s", path);
        return false;
    }
    a->game.rec = (ghost_s *)mj_malloc(sizeof(ghost_s) * GHOST_MAX);
    a->game.ghost = (ghost_s *)mj_malloc(sizeof(ghost_s) * GHOST_MAX);
    if (!scene_init(&a->sc) || !place_ready(a, a->o.place, a->o.sky, g_sigma[a->o.sea])) return false;
    menu_game(a);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("marejada", "loaded in %u ms, %d buffers | internal %u, psram %u", (unsigned)(now_ms() - t0), a->nfb, (unsigned)hi, (unsigned)hp);
    return true;
}

static bool job_race(app_t *a)
{
    uint32_t t0 = now_ms();
    if (!place_ready(a, a->r_place, a->r_sky, g_sigma[a->r_sea])) return false;
    int team[GM_LEGS];
    for (int i = 0; i < GM_LEGS; i++) team[i] = (a->o.me.craft + i) % 3;
    if (a->o.me.craft == CR_LANCHA) team[0] = CR_LANCHA;
    a->sc.orbit = 0;
    a->sc.world.reverse = a->r_rev != 0;
    if (a->r_mode == GM_TRIAL) ghost_load(a, ghost_key(a->r_place, a->r_rev, a->r_laps));
    game_start(&a->game, &a->sc.world, &a->sc.sea, a->r_mode, a->o.diff, a->r_laps, a->r_rev != 0, a->o.me.craft, team, a->r_seed);
    a->game.ghost_on = a->r_mode == GM_TRIAL && a->game.nghost > 1;
    if (a->r_mode == GM_LINK) {
        /* on both watches the host is the one on the left */
        const net_look_t *p = &a->net.peer_look;
        style_t s = { p->craft % CR_N, p->paint % PAL_N, p->paint2 % PAL_N, p->suit % PAL_N, p->helmet % PAL_N, p->number % 100 };
        look_t l;
        look_of(&l, &s);
        scene_look(&a->sc, 1, &l);
        a->game.r[1].craft = s.craft;
        if (!a->net.host) {
            racer_t *m = &a->game.r[0], *o = &a->game.r[1];
            v3 q = m->pos;
            m->pos = o->pos;
            o->pos = o->net_pos = q;
        }
    }
    a->sc.cam_mode = a->o.cam;
    scene_cam_reset(&a->sc);
    fx_clear(&a->sc.fx);
    hud_course(&a->hud, &a->game);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("marejada", "place %d in %u ms, %d buffers | internal %u, psram %u", a->r_place, (unsigned)(now_ms() - t0), a->nfb, (unsigned)hi, (unsigned)hp);
    return true;
}

/* how long the race goes on by itself after the end, before the results */
static float over_for(const app_t *a) { return a->r_mode == GM_LINK && !a->net.peer_done ? 6.0f : 3.2f; }

/* the menus' picture: the name, or the way back */
static void menu_hud(app_t *a, hud_frame_t *h, int live)
{
    h->n = 0;
    if (live == LIVE_MENU) {
        const hmask_t *m = &a->hud.w[HW_TITLE];
        hitem_t *o = &h->it[h->n++];
        memset(o, 0, sizeof *o);
        o->kind = HI_MASK;
        o->alpha = 32;
        o->x = (int16_t)(MJ_W / 2 - m->w / 2);
        o->y = 24;
        o->w = m->w;
        o->h = m->h;
        o->col = 0xFFFF;
        o->a = m->a;
        if (!m->a) h->n = 0;
        return;
    }
    hitem_t *o = &h->it[h->n++];
    memset(o, 0, sizeof *o);
    o->kind = HI_RING;
    o->alpha = 14;
    o->x = 46;
    o->y = 52;
    o->w = 22;
    o->col = 0xFFFF;
    h->it[h->n] = *o;
    o = &h->it[h->n++];
    o->kind = HI_TRI;
    o->alpha = 28;
    o->w = 11;
    o->h = -1;
}

/* builds a frame if there is where to; false: there is not */
static bool build_one(app_t *a, int live)
{
    int si = -1, fi = -1;
    for (int i = 0; i < 2; i++) {
        if (!a->slot[i].built) si = i;
    }
    for (int i = 0; i < a->nfb; i++) {
        if (a->fb_state[i] == FB_FREE) fi = i;
    }
    if (si < 0 || fi < 0) return false;
    slot_t *s = &a->slot[si];
    uint32_t now = now_ms();
    mj_prof_t *pf = &a->core[0].pf;
    float dt = s_built_ms ? (float)(now - s_built_ms) * 0.001f : 0.035f;
    s_built_ms = now;
    /* evened out: a frame that came late must not make the sea jump */
    if (dt > 0.12f) dt = 0.12f;
    s_dt = s_dt > 0 ? s_dt + (dt - s_dt) * 0.25f : dt;
    dt = s_dt;
    uint32_t c0;
    mj_lap_to = pf;
    mj_lap_t = mj_cycles();
    game_t *g = &a->game;
    racer_t *m = &g->r[g->me];
    if (a->look_dirty) {
        a->look_dirty = false;
        my_look(a);
    }
    float steer = a->steer;
    if (live == LIVE_RACE) {
        if (a->pilot) {
            m->skill = 0.93f;
            game_pilot(g, g->me, dt);
        } else {
            bool boost = a->turbo;
            m->in_steer = steer;
            m->in_brake = a->brake ? 1.0f : 0.0f;
            m->in_gas = a->brake ? 0.0f : ((a->o.autogas || a->o.control == CT_TOUCH || a->gas || boost) ? 1.0f : 0.0f);
            m->in_turbo = boost && !a->brake;
        }
    } else if (live == LIVE_MENU) {
        m->skill = 0.90f;
        game_pilot(g, g->me, dt);
    } else {
        m->craft = a->o.me.craft;
        m->in_gas = m->in_brake = m->in_steer = 0;
        m->in_turbo = false;
        if (a->sc.orbit <= 0) a->sc.orbit = 0.6f;
    }
    if (live == LIVE_GARAGE) {
        /* alone, bobbing */
        for (int i = 0; i < g->n; i++) g->r[i].on = i == g->me;
        m->lean = 0;
    }
    int me0 = g->me;
    game_step(g, dt);
    if (g->me != me0 && !a->pilot) g->r[g->me].in_gas = 1;
    uint32_t ev = g->ev;
    g->ev = 0;
    if (live == LIVE_RACE) a->sc.cam_mode = a->o.cam;
    scene_step(&a->sc, g, dt);
    if (live != LIVE_RACE) a->sc.cam.cy = live == LIVE_MENU ? 128 : 116;
    scene_build(&a->sc, g, &s->rf);
    c0 = mj_cycles();
    if (live == LIVE_RACE) {
        hud_events(&a->hud, g, ev);
        hud_in_t in = {
            .gas = a->gas, .brake = a->brake, .turbo = a->turbo,
            .show_gas = !a->o.autogas && a->o.control == CT_TILT, .show_stick = a->o.control == CT_TOUCH,
            .stick = steer, .fps = a->o.fps ? a->fps : 0,
        };
        hud_build(&a->hud, &s->hf, g, &a->sc, &in, dt);
        if (g->over && g->over_t > over_for(a) - 0.5f) s->hf.n = 0;     /* a clean picture under the results */
        if (ev) {
            a->ev_ring[a->ev_w & 15] = ev;
            a->ev_w++;
        }
    } else {
        menu_hud(a, &s->hf, live);
    }
    pf->c[PF_HUD] += mj_cycles() - c0;
    a->n_built++;
    a->n_full += s->rf.full != 0;
    a->sv += (uint32_t)s->rf.nv;
    a->st += (uint32_t)s->rf.nt;
    fold(a, 0);
    int high = s->rf.rows < MJ_H ? RAS_BAND * 2 : RAS_BAND;
    s->nband = live == LIVE_RACE ? MJ_H / high : (WIN_H + high - 1) / high;
    s->fb = fi;
    s->seq = ++a->seq;
    a->fb_state[fi] = FB_BUSY;
    __atomic_store_n(&a->bq[si].done, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&a->bq[si].next, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s->built, true, __ATOMIC_RELEASE);
    return true;
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    s_slept_ms = now_ms();
    while (!aos_hal_worker_should_stop()) {
        /* the idle task has to run now and then: the watchdog waits 5 s */
        if (now_ms() - s_slept_ms > 250) nap(a);
        int live = a->live;
        if (live != LIVE_OFF) {
            if (build_one(a, live) || raster_one(a, 0)) continue;
            nap(a);
            continue;
        }
        if (raster_one(a, 0)) continue;
        if (!slots_empty(a)) {
            nap(a);
            continue;
        }
        s_built_ms = 0;
        int j = a->job;
        if (j != JOB_NONE) {
            bool ok = true;
            switch (j) {
            case JOB_BOOT: ok = a->boot_ok = job_boot(a); break;
            case JOB_MENU: ok = a->menu_place >= 0 || place_ready(a, a->o.place, a->o.sky, g_sigma[a->o.sea]); if (ok) menu_game(a); break;
            case JOB_RACE: ok = job_race(a); break;
            case JOB_GHOST: ghost_save(a); break;
            default: break;
            }
            a->job_ok = ok;
            a->job = JOB_NONE;
            a->job_done = true;
            s_slept_ms = now_ms();
            continue;
        }
        a->parked = true;
        aos_hal_worker_sleep(10);
    }
}

void app_job(app_t *a, int j)
{
    a->job_done = false;
    a->parked = false;
    a->job = j;
}

void app_live(app_t *a, int live)
{
    a->parked = false;
    a->live = live;
}

/* --------------------------------------------------------------------------
 * To the panel, on LVGL's core
 * -------------------------------------------------------------------------- */

/* the canvas is LVGL's own picture, for the panels that do not move and for
 * the simulator. Byte by byte: written as a word swap the compiler calls
 * __bswapsi2, which the firmware does not export */
static void canvas_show(app_t *a, int i, int rows)
{
    if (i < 0 || !a->cv || !a->fb[i]) return;
    const uint8_t *s = (const uint8_t *)a->fb[i];
    uint8_t *d = (uint8_t *)a->cv;
    for (int k = 0; k < MJ_W * rows * 2; k += 2) {
        uint8_t hi = s[k];
        d[k] = s[k + 1];
        d[k + 1] = hi;
    }
    lv_obj_invalidate(a->canvas);
}

static void push_done(app_t *a)
{
    if (a->shown >= 0 && a->shown != a->push && a->fb_state[a->shown] == FB_SHOWN) a->fb_state[a->shown] = FB_FREE;
    a->shown = a->push;
    /* racing, what is on the panel is only wanted for the picture under a
     * pause, and by then there is a newer one: good to draw in already */
    a->fb_state[a->shown] = a->live == LIVE_RACE ? FB_FREE : FB_SHOWN;
    a->push = -1;
    a->n_pushed++;
    a->fps_n++;
    fold(a, 1);
    uint32_t now = now_ms();
    if (now - a->fps_t0 >= 1000) {
        a->fps = (int)((a->fps_n * 1000u + (now - a->fps_t0) / 2) / (now - a->fps_t0));
        a->fps_n = 0;
        a->fps_t0 = now;
        stats_heap(a);
    }
}

static void pump(app_t *a)
{
    static uint32_t out;                            /* when it was last here: LVGL's own time */
    uint32_t t0 = now_ms(), c1 = mj_cycles();
    if (c1 - out < 48000000u) a->core[1].pf.c[PF_WAIT] += c1 - out;
    int rows = a->live == LIVE_RACE || a->state == ST_RACE ? MJ_H : WIN_H;
    for (;;) {
        if (a->push < 0) {
            int best = -1;
            for (int i = 0; i < a->nfb; i++) {
                if (a->fb_state[i] != FB_READY) continue;
                /* the oldest: every frame that was drawn is shown. A newer one
                 * in its place threw away a third of the work */
                if (best < 0 || (int32_t)(a->fb_seq[i] - a->fb_seq[best]) < 0) best = i;
            }
            if (best >= 0) {
                a->push = best;
                a->push_y = 0;
            }
        }
        if (a->push >= 0) {
            uint32_t c0 = mj_cycles();
            int h = rows - a->push_y < STRIP ? rows - a->push_y : STRIP;
            bool ok = aos_hal_display_blit(0, a->push_y, MJ_W, h, a->fb[a->push] + a->push_y * MJ_W);
            a->core[1].pf.c[PF_PUSH] += mj_cycles() - c0;
            a->push_y += h;
            if (!ok) {
#if !defined(ESP_PLATFORM)
                canvas_show(a, a->push, rows);
#endif
                a->push_y = rows;
            }
            if (a->push_y >= rows) push_done(a);
        }
        bool did = raster_one(a, 1);
        if (a->push < 0 && (!did || now_ms() - t0 > 24)) break;
        if (now_ms() - t0 > 60) break;                  /* touch and the rest wait */
    }
    out = mj_cycles();
}

/* --------------------------------------------------------------------------
 * The states
 * -------------------------------------------------------------------------- */

void app_go(app_t *a, int st)
{
    a->next = st;
    if (a->live != LIVE_OFF) app_live(a, LIVE_OFF);
}

void app_race_opts(app_t *a)
{
    a->r_mode = a->o.mode;
    a->r_place = a->o.place;
    a->r_sky = a->o.sky;
    a->r_sea = a->o.sea;
    a->r_laps = a->o.laps;
    a->r_rev = a->o.rev;
    a->r_seed = (now_ms() * 2654435761u) | 1u;
}

void app_race(app_t *a) { app_go(a, ST_LOADING); }

void app_center(app_t *a)
{
    a->zeroed = false;
    a->steer = 0;
}

static void drop_ready(app_t *a)
{
    a->push = -1;
    for (int i = 0; i < a->nfb; i++) {
        if (i != a->shown) a->fb_state[i] = FB_FREE;
    }
}

static void input_clear(app_t *a)
{
    a->gas = a->brake = a->turbo = a->stick_on = false;
    a->steer = 0;
}

/* everything is still when this is called */
static void enter(app_t *a, int st)
{
    int was = a->state;
    /* what was on the way becomes the picture under a panel */
    if (was == ST_RACE) {
        int best = a->push;
        for (int i = 0; i < a->nfb; i++) {
            if (a->fb_state[i] == FB_READY && (best < 0 || (int32_t)(a->fb_seq[i] - a->fb_seq[best]) > 0)) best = i;
        }
        if (best >= 0) {
            if (a->shown >= 0 && a->fb_state[a->shown] == FB_SHOWN) a->fb_state[a->shown] = FB_FREE;
            a->shown = best;
            a->fb_state[best] = FB_SHOWN;
        }
        canvas_show(a, a->shown, MJ_H);
        mj_audio_engine(false, 0, 0, 0, 0);
        input_clear(a);
    }
    drop_ready(a);
    a->state = st;
    ui_show(a, st);
    switch (st) {
    case ST_MENU:
    case ST_GARAGE:
        app_job(a, JOB_MENU);
        a->touch_ms = now_ms();
        break;
    case ST_LOADING:
        app_job(a, JOB_RACE);
        break;
    case ST_RACE:
        input_clear(a);
        if (was == ST_LOADING) {
            app_center(a);
            stats_reset(a);
            a->ev_r = a->ev_w;
            a->fps = 0;
            a->fps_n = 0;
            a->fps_t0 = now_ms();
        }
        app_live(a, LIVE_RACE);
        break;
    case ST_PAUSE:
        a->pause_ms = now_ms();
        break;
    case ST_RESULT:
        stats_line(a);
        ui_result(a);
        if (a->ghost_new) {
            a->ghost_new = false;
            app_job(a, JOB_GHOST);
        }
        break;
    default:
        break;
    }
}

static void race_events(app_t *a)
{
    while (a->ev_r != a->ev_w) {
        if (a->ev_w - a->ev_r > 16) a->ev_r = a->ev_w - 16;
        uint32_t ev = a->ev_ring[a->ev_r & 15];
        a->ev_r++;
        if (ev & EV_COUNT) app_snd(a, SND_COUNT);
        if (ev & EV_GO) app_snd(a, SND_GO);
        if (ev & EV_MISS) app_snd(a, SND_MISS);
        else if (ev & EV_BUOY) app_snd(a, SND_BUOY);
        if (ev & EV_RELAY) app_snd(a, SND_RELAY);
        else if (ev & (EV_LAP | EV_LAST)) app_snd(a, SND_LAP);
        if (ev & EV_CRASH) app_snd(a, SND_CRASH);
        else if (ev & EV_BUMP) app_snd(a, SND_BUMP);
        if (ev & EV_SPLASH) app_snd(a, SND_SPLASH);
        else if (ev & EV_LAND) app_snd(a, SND_LAND);
        if (ev & EV_TURBO) app_snd(a, SND_TURBO);
        if (ev & EV_PASS) app_snd(a, SND_PASS);
        if (ev & EV_LOW) app_snd(a, SND_LOW);
        if (ev & EV_FINISH) {
            app_snd(a, SND_FINISH);
            if (a->link_on) link_result(a);
        }
        if (ev & EV_TIMEUP) app_snd(a, SND_TIMEUP);
    }
}

static void race_tick(app_t *a)
{
    game_t *g = &a->game;
    const racer_t *m = &g->r[g->me];
    race_events(a);
    if (a->o.sfx) mj_audio_engine(true, m->gas, mj_clamp(mj_abs(m->speed) / 30.0f, 0, 1), m->wet, mj_clamp(mj_abs(m->slip) / 8.0f, 0, 1));
    if (a->turbo && m->turbo < 0.02f) a->turbo = false;
    if (g->over && g->over_t > over_for(a)) app_go(a, ST_RESULT);
    if (a->bench >= 0 && now_ms() - a->stat_t0 > a->bench_ms) {
        stats_line(a);
        if (++a->bench >= a->bench_n) {
            a->bench = -1;
            a->pilot = false;
            app_go(a, ST_MENU);
        } else {
            a->r_place = a->bench % PL_N;
            a->r_mode = a->bench < PL_N ? GM_RACE : GM_TRIAL;
            app_go(a, ST_LOADING);
        }
    }
}

/* the watch tilted like a handlebar: gravity along the screen's own right
 * (-ay, HARDWARE.md), upright or flat, from wherever it was held at the start */
static void read_tilt(app_t *a)
{
    uint32_t now = now_ms();
    if (now - a->imu_ms < 20) return;
    a->imu_ms = now;
    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) return;
    const game_t *g = &a->game;
    if (!a->zeroed) {
        a->zero_ay = imu.ay;
        a->zeroed = true;
    } else if (g->t < -0.8f && g->mode != GM_FREE) {
        a->zero_ay += (imu.ay - a->zero_ay) * 0.12f;    /* it settles while it counts */
    }
    if (a->o.control != CT_TILT) return;
    static const float RANGE[3] = { 0.58f, 0.42f, 0.30f };
    float s = -(imu.ay - a->zero_ay) / RANGE[a->o.sens], dz = 0.05f;
    s = s > dz ? (s - dz) / (1 - dz) : (s < -dz ? (s + dz) / (1 - dz) : 0);
    s = mj_clamp(s, -1, 1);
    a->steer += (s - a->steer) * 0.45f;
}

static bool in_circle(lv_point_t p, int x, int y, int r)
{
    int dx = p.x - x, dy = p.y - y;
    return dx * dx + dy * dy <= r * r;
}

static void touch_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (a->closing || a->state != ST_RACE || a->next >= 0 || !in) return;
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        a->gas = a->brake = a->stick_on = false;
        if (a->o.control == CT_TOUCH) a->steer = 0;
        return;
    }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        if (p.y < 130 && p.x < 160) {
            app_go(a, ST_PAUSE);
            return;
        }
        if (p.y < 150 && p.x > 240) {
            a->o.cam = (a->o.cam + 1) % CAM_N;
            app_snd(a, SND_TICK);
            return;
        }
        if (in_circle(p, HUD_TRB_X, HUD_TRB_Y, HUD_TRB_R + 16)) {
            /* a tap opens it, another shuts it: there is only one finger */
            a->turbo = !a->turbo;
            return;
        }
        if (a->o.control == CT_TOUCH && p.x < 250 && p.y > 170) {
            a->stick_on = true;
            a->stick_x = (float)p.x;
        }
    }
    if (a->stick_on) {
        /* where the finger landed is the centre; dragged down it brakes */
        a->steer = mj_clamp(((float)p.x - a->stick_x) / 62.0f, -1, 1);
        a->brake = p.y > 424;
        return;
    }
    if (a->o.control == CT_TOUCH) return;
    a->brake = p.x < 150 && p.y > HUD_BRK_Y - 80;
    a->gas = p.x > 220 && p.y > HUD_GAS_Y - 56;
}

static void handle_back(app_t *a)
{
    switch (a->state) {
    case ST_MENU: a->want_exit = true; break;
    case ST_GARAGE:
    case ST_SETUP:
    case ST_SETTINGS:
        app_prefs_save(a);
        app_go(a, ST_MENU);
        break;
    default: break;
    }
}

static void gesture_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (a->closing || !in || a->state == ST_RACE || lv_indev_get_gesture_dir(in) != LV_DIR_RIGHT) return;
    uint32_t now = now_ms();
    if (now - a->gesture_ms < 400) return;
    a->gesture_ms = now;
    handle_back(a);
}

#ifdef AOS_SIM_BUILTIN
/* Development switches (the simulator's):
 *   MJ_GO="mode place sky sea laps reverse"   straight into a race
 *   MJ_AUTO=1    the pilot drives (2: and its records are kept)      MJ_CAM=0..2      MJ_CTL=0..1
 *   MJ_LOOK="craft ski trim suit helmet number"          MJ_MANUAL=1
 *   MJ_SCREEN=garage|setup|settings|lobby */
static void sim_go(app_t *a)
{
    const char *e;
    if ((e = getenv("MJ_AUTO")) && e[0]) {
        a->pilot = true;
        a->pilot_rec = e[0] == '2';
    }
    if ((e = getenv("MJ_CAM")) && e[0]) a->o.cam = atoi(e) % CAM_N;
    if ((e = getenv("MJ_CTL")) && e[0]) a->o.control = atoi(e) & 1;
    if ((e = getenv("MJ_LOOK")) && e[0]) {
        int *o[6] = { &a->o.me.craft, &a->o.me.paint, &a->o.me.paint2, &a->o.me.suit, &a->o.me.helmet, &a->o.me.number };
        for (int i = 0; i < 6 && *e; i++) *o[i] = mj_iclamp((int)strtol(e, (char **)(uintptr_t)&e, 10), 0, i == 0 ? CR_N - 1 : (i < 5 ? PAL_N - 1 : 99));
        a->look_dirty = true;
    }
    if ((e = getenv("MJ_MANUAL")) && e[0]) a->o.autogas = 0;
    if ((e = getenv("MJ_SCREEN")) && e[0]) {
        if (e[0] == 'g') app_go(a, ST_GARAGE);
        else if (e[0] == 'l') link_begin(a);
        else app_go(a, e[2] == 't' && e[3] == 'u' ? ST_SETUP : ST_SETTINGS);
    }
    if ((e = getenv("MJ_GO")) && e[0]) {
        int v[6] = { 0, 0, 0, 1, 2, 0 };
        for (int i = 0; i < 6 && *e; i++) {
            v[i] = (int)strtol(e, (char **)(uintptr_t)&e, 10);
        }
        app_race_opts(a);
        a->r_mode = mj_iclamp(v[0], 0, GM_FREE);
        a->r_place = mj_iclamp(v[1], 0, PL_N - 1);
        a->r_sky = mj_iclamp(v[2], 0, SKY_N - 1);
        a->r_sea = mj_iclamp(v[3], 0, SEA_N - 1);
        a->r_laps = mj_iclamp(v[4], 1, 3);
        a->r_rev = v[5] & 1;
        app_race(a);
    }
}
#endif

/* on the board, apps/marejada_dev.txt: "bench [sSECONDS] [nSTAGES] [dDETAIL%]" rides 30 s of each place by
 * itself, first with rivals and then alone, and writes marejada_stats.txt */
static void dev_file(app_t *a)
{
    char path[96], b[32] = "";
    snprintf(path, sizeof path, "%s/marejada_dev.txt", aos_hal_path_apps());
    FILE *f = fopen(path, "r");
    if (!f) return;
    size_t n = fread(b, 1, sizeof b - 1, f);
    b[n] = 0;
    fclose(f);
    if (strstr(b, "bench")) {
        const char *q;
        a->bench_ms = (q = strstr(b, " s")) != NULL ? (uint32_t)strtol(q + 2, NULL, 10) * 1000u : 30000u;
        a->bench_n = (q = strstr(b, " n")) != NULL ? (int8_t)strtol(q + 2, NULL, 10) : PL_N * 2;
        a->sc.low = strstr(b, " low") != NULL;
        if ((q = strstr(b, " d")) != NULL) a->sc.detail = (float)strtol(q + 2, NULL, 10) * 0.01f;
        a->bench = 0;
        a->pilot = true;
        app_race_opts(a);
        a->r_place = 0;
        a->r_mode = GM_RACE;
        app_race(a);
    }
}

static void frame(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();
        return;
    }
    mj_audio_tick();
    if (a->link_on) link_tick(a);
    bool dark = !aos_hal_display_is_on();
    if (dark && a->state == ST_RACE && a->next < 0) app_go(a, ST_PAUSE);

    if (a->next >= 0 && a->live == LIVE_OFF) {
        /* the last bands: this core helps, then it is all still */
        while (raster_one(a, 1)) { }
        if (a->parked && a->job == JOB_NONE) {
            int st = a->next;
            a->next = -1;
            enter(a, st);
        }
        return;
    }
    switch (a->state) {
    case ST_BOOT:
        ui_loading(a);
        if (a->job_done) {
            a->job_done = false;
            if (!a->job_ok) {
                lv_label_set_text(a->load_lbl, mj_pak_ok() ? _("No hay memoria suficiente. Reiniciá el reloj y volvé a entrar.") : _("Falta el archivo marejada.pak en la tarjeta."));
                return;
            }
            app_go(a, ST_MENU);
#ifdef AOS_SIM_BUILTIN
            sim_go(a);
#endif
            dev_file(a);
        }
        break;
    case ST_LOADING:
        ui_loading(a);
        if (a->job_done) {
            a->job_done = false;
            if (!a->job_ok) {
                aos_ui_toast(_("No hay memoria para este lugar"), 2500);
                if (a->link_on) link_end(a);
                app_go(a, ST_MENU);
            } else if (a->r_mode == GM_LINK) {
                link_loaded(a);             /* the countdown waits for the other */
            } else {
                app_go(a, ST_RACE);
            }
        }
        break;
    case ST_MENU:
    case ST_GARAGE:
        if (a->job_done) {
            a->job_done = false;
            if (a->job_ok) app_live(a, a->state == ST_MENU ? LIVE_MENU : LIVE_GARAGE);
        }
        /* nobody there: it stops moving, and spares the battery */
        if (a->live != LIVE_OFF && (dark || lv_display_get_inactive_time(NULL) > 60000)) app_live(a, LIVE_OFF);
        else if (a->live == LIVE_OFF && a->parked && a->menu_place >= 0 && !dark && lv_display_get_inactive_time(NULL) < 1000) app_live(a, a->state == ST_MENU ? LIVE_MENU : LIVE_GARAGE);
        if (a->live != LIVE_OFF) pump(a);
        break;
    case ST_RACE:
        read_tilt(a);
        pump(a);
        race_tick(a);
        break;
    default:
        if (a->job_done) a->job_done = false;
        break;
    }
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    switch (a->state) {
    case ST_BOOT:
    case ST_MENU:
        return false;
    case ST_RACE:
        if (a->next < 0) app_go(a, ST_PAUSE);
        return true;
    case ST_PAUSE:
        app_go(a, ST_RACE);
        return true;
    case ST_LOADING:
        return true;
    case ST_RESULT:
    case ST_LOBBY:
        if (a->link_on) link_end(a);
        app_go(a, ST_MENU);
        return true;
    default:
        handle_back(a);
        return true;
    }
}

static void mj_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a && a->state == ST_RACE && a->next < 0) app_go(a, ST_PAUSE);
}

static void free_all(app_t *a)
{
    scene_free(&a->sc);
    hud_free(&a->hud);
    for (int i = 0; i < 2; i++) {
        ras_frame_free(&a->slot[i].rf);
        ras_core_free(&a->core[i]);
    }
    for (int i = 0; i < 3; i++) free(a->fb[i]);
    free(a->cv);
    free(a->bq);
    free(a->game.rec);
    free(a->game.ghost);
    mj_pak_close();
    free(a);
}

static void *mj_create(aos_app_t *self, lv_obj_t *root)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("marejada", "opening | internal %u, psram %u", (unsigned)hi, (unsigned)hp);
    app_t *a = (app_t *)mj_calloc(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->next = a->push = a->shown = -1;
    a->menu_place = a->ghost_have = -1;
    a->bench = -1;
    a->nfb = 3;
#if defined(ESP_PLATFORM)
    a->bq = (bandq_t *)heap_caps_malloc(sizeof(bandq_t) * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
    a->bq = (bandq_t *)malloc(sizeof(bandq_t) * 2);
#endif
    bool ok = a->bq != NULL;
    for (int i = 0; i < 3; i++) ok = ok && (a->fb[i] = (uint16_t *)mj_calloc(MJ_W * MJ_H * 2)) != NULL;
    ok = ok && (a->cv = (uint16_t *)mj_calloc(MJ_W * MJ_H * 2)) != NULL;
    for (int i = 0; i < 2; i++) ok = ok && ras_frame_alloc(&a->slot[i].rf) && ras_core_alloc(&a->core[i]);
    if (!ok) {
        aos_hal_log("marejada", "out of memory");
        a->sc.place = -1;
        free_all(a);
        aos_ui_toast(_("No hay memoria suficiente"), 2500);
        return NULL;
    }
    memset(a->bq, 0, sizeof(bandq_t) * 2);
    prefs_load(a);
    stats_reset(a);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->cv, MJ_W, MJ_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);

    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESS_LOST, a);

    ui_masks(a);
    ui_build(a);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, a);

    if (a->o.sfx) mj_audio_open();
    a->state = ST_BOOT;
    ui_show(a, ST_BOOT);
    app_job(a, JOB_BOOT);
    s_dt = 0;
    s_built_ms = 0;
    /* core 0, under LVGL's priority: core 1 pushes the frames (aos_hal.h) */
    if (!aos_hal_worker_start_on("marejada", worker_fn, a, WORKER_STACK, 0, 3)) {
        aos_hal_log("marejada", "no worker");
        mj_audio_close();
        lv_obj_clean(root);
        free_all(a);
        aos_ui_toast(_("No hay memoria suficiente"), 2500);
        return NULL;
    }
    a->timer = lv_timer_create(frame, TICK_MS, a);
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("marejada", "ready | internal %u, psram %u", (unsigned)hi, (unsigned)hp);
    return a;
}

static void mj_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->timer) lv_timer_delete(a->timer);
    a->live = LIVE_OFF;
    aos_hal_worker_stop();
    if (a->link_on || a->link_ours) link_end(a);
    mj_audio_close();
    lv_obj_clean(a->root);
    app_prefs_save(a);
    free_all(a);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("marejada", "closed | internal %u, psram %u", (unsigned)hi, (unsigned)hp);
}

/* The launcher icon: a rider and a red ski, foam behind, the sun. */
static const uint8_t MJ_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,  20, -22,  28, 28, 14, AIC_C_LIT(0xFFD860), 255),
    AIC_RECT(AIC_CENTER,   0,  26,  86, 10,  5, AIC_C_LIT(0x0A4C7C), 255),
    AIC_RECT(AIC_CENTER,   0,  34,  74, 12,  6, AIC_C_LIT(0x0A4C7C), 255),
    AIC_RECT(AIC_CENTER,   0,  41,  56, 12,  6, AIC_C_LIT(0x0A4C7C), 255),
    AIC_RECT(AIC_CENTER,   4,  13,  58, 11,  5, AIC_C_LIT(0xE8402C), 255),
    AIC_RECT(AIC_CENTER,  -3,   5,  42,  9,  4, AIC_C_LIT(0xC02A1C), 255),
    AIC_RECT(AIC_CENTER,  24,   9,  22,  9,  4, AIC_C_LIT(0xE8402C), 255),
    AIC_RECT(AIC_CENTER,  -8,   0,  24,  6,  3, AIC_C_LIT(0x20242C), 255),
    AIC_RECT(AIC_CENTER,  14,  -5,   5, 12,  2, AIC_C_LIT(0x20242C), 255),
    AIC_RECT(AIC_CENTER,  10, -10,  12,  4,  2, AIC_C_LIT(0x20242C), 255),
    AIC_RECT(AIC_CENTER,  -8, -10,  11, 18,  5, AIC_C_LIT(0xFF9A2C), 255),
    AIC_RECT(AIC_CENTER,   1, -13,  18,  5,  2, AIC_C_LIT(0xFF9A2C), 255),
    AIC_RECT(AIC_CENTER,  -3,   2,  18,  6,  3, AIC_C_LIT(0x181C24), 255),
    AIC_RECT(AIC_CENTER,  -6, -25,  13, 13,  6, AIC_C_TEXT         , 255),
    AIC_RECT(AIC_CENTER, -34,  18,  20,  8,  4, AIC_C_TEXT         , 255),
    AIC_RECT(AIC_CENTER, -41,  11,   9,  9,  4, AIC_C_TEXT         , 255),
    AIC_RECT(AIC_CENTER, -30,  10,   6,  6,  3, AIC_C_TEXT         , 255),
    AIC_RECT(AIC_CENTER, -10,  21,  44,  5,  2, AIC_C_TEXT         , 255),
    AIC_END
};

static bool mj_init(aos_app_t *app)
{
    app->desc.id       = "demo.marejada";
    app->desc.name     = "Marejada";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, MJ_ICON, sizeof MJ_ICON);
    app->desc.color_a  = 0x58C8F0;
    app->desc.color_b  = 0x1878B0;
    app->desc.order    = 166;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    app->create  = mj_create;
    app->destroy = mj_destroy;
    app->hide    = mj_hide;
    app->back    = app_back;
    return true;
}

AOS_APP_ENTRY(mj_init);
