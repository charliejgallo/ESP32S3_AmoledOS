/*
 * MILA KART - a kart race in 3D with P4OS's characters: the app (see
 * kt_app.h for the map)
 */
#include "kt_app.h"
#include "kt_tex.h"

#include "aos_gesture.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define TICK_MS       2
#define WORKER_STACK  (12 * 1024)
#define FRAME_MIN_MS  16
#define RESULT_AFTER  3.0f          /* seconds the race goes on by itself after the end */
#define STRIP         KT_BAND       /* rows of the screen sent at a time: half a band */
#define LOG           "milakart"

#if !defined(__XTENSA__)
uint32_t kt_host_cycles(void);
uint32_t kt_host_cycles(void) { return (uint32_t)aos_hal_uptime_ms() * 240000u; }
#endif

typedef uint32_t __attribute__((may_alias)) w32;

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

/* --------------------------------------------------------------------------
 * Making a world, with what LVGL's core can spare
 * -------------------------------------------------------------------------- */
static void (*volatile s_fn)(void *, int);
static void *volatile s_arg;
static bool s_help, s_busy;
static uint32_t s_slept;

static bool split(void (*fn)(void *arg, int part), void *arg)
{
    s_fn = fn;
    s_arg = arg;
    __atomic_store_n(&s_help, true, __ATOMIC_SEQ_CST);
    fn(arg, 0);
    __atomic_store_n(&s_help, false, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&s_busy, __ATOMIC_SEQ_CST)) aos_hal_worker_sleep(1);
    return true;
}

/* LVGL's thread: some pieces, and back to its own */
static void help(void)
{
    uint32_t t0 = now_ms();
    __atomic_store_n(&s_busy, true, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&s_help, __ATOMIC_SEQ_CST) && now_ms() - t0 < 12) s_fn(s_arg, 1);
    __atomic_store_n(&s_busy, false, __ATOMIC_SEQ_CST);
}

/* the idle task has to run now and then: the watchdog waits 5 s */
bool kt_rest(void)
{
    if (now_ms() - s_slept > 200) {
        aos_hal_worker_sleep(1);
        s_slept = now_ms();
    }
    return !aos_hal_worker_should_stop();
}

/* --------------------------------------------------------------------------
 * The numbers
 * -------------------------------------------------------------------------- */
static void stats_reset(app_t *a)
{
    memset(a->pc, 0, sizeof a->pc);
    a->n_built = a->n_pushed = a->s_tris = a->s_verts = a->s_drop = 0;
    a->min_int = a->min_ps = 0xFFFFFFFFu;
    a->stat_ms = 0;
    a->stat_t0 = now_ms();
}

/* how long the race has been running: a pause does not count */
static uint32_t stats_ms(const app_t *a)
{
    return a->stat_ms + (a->live ? now_ms() - a->stat_t0 : 0);
}

static void stats_heap(app_t *a)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    if (hi < a->min_int) a->min_int = hi;
    if (hp < a->min_ps) a->min_ps = hp;
}

/* a line in the log, and on the card when it is being measured */
static void stats_line(app_t *a)
{
    static const char *const N[PF_N] = { "step", "scene", "geometry", "bands", "widen", "hud", "push", "wait" };
    uint32_t ms = stats_ms(a), n = a->n_pushed, nb = a->n_built;
    if (!ms || n < 10 || !nb) return;
    char b[480];
    unsigned f10 = (unsigned)(n * 10000u / ms);
    int k = snprintf(b, sizeof b, "circuit %d mode %d: %u frames, %u.%u fps, %u triangles %u corners (%u lost), internal %u psram %u;",
                     a->made, a->mode, (unsigned)n, f10 / 10, f10 % 10, (unsigned)(a->s_tris / nb), (unsigned)(a->s_verts / nb), (unsigned)a->s_drop, (unsigned)a->min_int, (unsigned)a->min_ps);
    for (int c = 0; c < 2; c++) {
        k += snprintf(b + k, sizeof b - (size_t)k, " core %d", c);
        for (int i = 0; i < PF_N && k < (int)sizeof b - 24; i++) {
            unsigned t10 = (unsigned)((uint32_t)(a->pc[c][i] >> 5) / nb / 750u);        /* cycles to tenths of ms a frame */
            if (t10) k += snprintf(b + k, sizeof b - (size_t)k, " %s %u.%u", N[i], t10 / 10, t10 % 10);
        }
        if (k > (int)sizeof b - 32) break;
    }
    aos_hal_log(LOG, "%s", b);
    if (a->bench < 0) return;
    char path[128];
    snprintf(path, sizeof path, "%s/milakart_stats.txt", aos_hal_path_apps());
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "%s\n", b);
        fclose(f);
    }
}

/* --------------------------------------------------------------------------
 * From the frame to the screen
 * -------------------------------------------------------------------------- */

/* the mean of two pairs of pixels, without the lowest bit of each colour */
static inline uint32_t mean2(uint32_t x, uint32_t y) { return (x & y) + (((x ^ y) & 0xF7DEF7DEu) >> 1); }

/* n rows of KT_W to 2n of KH_W: between two pixels, and between two rows,
 * goes their mean. above: the row before the first */
static void widen(const uint16_t *in, const uint16_t *above, uint16_t *out, int n)
{
    for (int r = 0; r < n; r++, above = in, in += KT_W, out += KH_W * 2) {
        const w32 *p = (const w32 *)(const void *)in, *q = (const w32 *)(const void *)above;
        w32 *o0 = (w32 *)(void *)out, *o1 = (w32 *)(void *)(out + KH_W);
        uint32_t w = p[0], v = mean2(w, q[0]);
        for (int x = 0; x < KT_W / 2; x++) {
            /* the last has no next: itself again */
            uint32_t wn = x < KT_W / 2 - 1 ? p[x + 1] : w >> 16, vn = x < KT_W / 2 - 1 ? mean2(wn, q[x + 1]) : v >> 16;
            uint32_t m = mean2(w, (w >> 16) | (wn << 16)), k = mean2(v, (v >> 16) | (vn << 16));
            o0[0] = (v & 0xFFFFu) | (k << 16);
            o0[1] = (v >> 16) | (k & 0xFFFF0000u);
            o1[0] = (w & 0xFFFFu) | (m << 16);
            o1[1] = (w >> 16) | (m & 0xFFFF0000u);
            o0 += 2;
            o1 += 2;
            w = wn;
            v = vn;
        }
    }
}

static int slot_of(app_t *a, uint32_t g)
{
    for (int i = 0; i < 2; i++)
        if (__atomic_load_n(&a->slot[i].built, __ATOMIC_ACQUIRE) && g - a->slot[i].base < KT_BANDS) return i;
    return -1;
}

/* draws the next band; false: there is none, or no cell for it */
static bool band_one(app_t *a, int core)
{
    ring_t *q = a->rq;
    uint32_t g;
    int si;
    do {
        g = __atomic_load_n(&q->next, __ATOMIC_ACQUIRE);
        if (g - __atomic_load_n(&q->out, __ATOMIC_ACQUIRE) >= RING_N) return false;
        si = slot_of(a, g);
        if (si < 0) return false;
    } while (!__sync_bool_compare_and_swap(&q->next, g, g + 1));
    uint32_t t0 = kt_cycles();
    ktr_band(a->slot[si].s, (int)(g - a->slot[si].base), a->work[core], a->cell[g % RING_N]);
    a->pc[core][PF_BANDS] += kt_cycles() - t0;
    __atomic_store_n(&q->ready[g % RING_N], g + 1, __ATOMIC_RELEASE);
    return true;
}

/* sends the next strip to the panel; false: it is not drawn yet */
static bool send_one(app_t *a)
{
    ring_t *q = a->rq;
    uint32_t g = q->out;
    if (__atomic_load_n(&q->ready[g % RING_N], __ATOMIC_ACQUIRE) != g + 1) return false;
    int si = slot_of(a, g);
    if (si < 0) return false;
    slot_t *s = &a->slot[si];
    int b = (int)(g - s->base), r = a->sent * (STRIP / 2), y = b * KT_BAND * 2 + a->sent * STRIP;
    const uint16_t *cell = a->cell[g % RING_N], *in = cell + r * KT_W;
    uint16_t *out = a->dma[a->flip];
    uint32_t t0 = kt_cycles();
    widen(in, r ? in - KT_W : b ? q->above : in, out, STRIP / 2);
    uint32_t t1 = kt_cycles();
    kth_draw(&a->lay, &s->hs, &a->text, out, y, y + STRIP);
    uint32_t t2 = kt_cycles();
#if defined(ESP_PLATFORM)
    /* the panel's order of bytes, written out: the compiler's own swap is a
     * call the firmware does not export */
    w32 *w = (w32 *)(void *)out;
    for (int i = 0; i < KH_W * STRIP / 2; i++) {
        uint32_t v = w[i];
        w[i] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    }
    uint32_t t3 = kt_cycles();
    a->pc[1][PF_WIDEN] += t3 - t2;
    /* waits for the one before, which was in the other buffer */
    aos_hal_display_blit(0, y, KH_W, STRIP, out);
    a->pc[1][PF_PUSH] += kt_cycles() - t3;
#else
    memcpy(a->cv + y * KH_W, out, KH_W * STRIP * 2);
    if (y + STRIP >= KT_H * 2) lv_obj_invalidate(a->canvas);
#endif
    a->pc[1][PF_WIDEN] += t1 - t0;
    a->pc[1][PF_HUD] += t2 - t1;
    a->flip ^= 1;
    a->sent ^= 1;
    if (a->sent) return true;
    memcpy(q->above, cell + (KT_BAND - 1) * KT_W, sizeof q->above);
    __atomic_store_n(&q->out, g + 1, __ATOMIC_RELEASE);
    if (b < KT_BANDS - 1) return true;
    a->n_pushed++;
    a->fps_n++;
    uint32_t now = now_ms();
    if (now - a->fps_t0 >= 1000) {
        a->fps = (int)((a->fps_n * 1000u + (now - a->fps_t0) / 2) / (now - a->fps_t0));
        a->fps_n = 0;
        a->fps_t0 = now;
        stats_heap(a);
    }
    __atomic_store_n(&s->built, false, __ATOMIC_RELEASE);
    return true;
}

static void pump(app_t *a)
{
    uint32_t t0 = now_ms();
    for (;;) {
        uint32_t ms = now_ms() - t0;
        if (ms > 60) break;                             /* touch and the rest wait */
        /* while the other core makes a frame, a band drawn after each strip
         * sent: the panel's bus works meanwhile. When it draws too, the cells
         * are for it: sending goes first */
        bool did = send_one(a);
        if (did && !a->building) continue;
        if (band_one(a, 1) || did) continue;
        if (ms > 16 || !a->slot[0].built == !a->slot[1].built) break;
        /* the other core is about to finish one: LVGL's round is longer */
        uint32_t c0 = kt_cycles();
        aos_hal_worker_sleep(1);
        a->pc[1][PF_WAIT] += kt_cycles() - c0;
    }
}

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */
static void making(void *arg, int percent) { ((app_t *)arg)->progress = percent; }

/* everything of one world, in the place of the one there was */
static bool make_world(app_t *a, int world)
{
    a->made = -1;
    kt_world_free();
    kt_track_free();
    kx_free();
    kt_theme_set(world);
    uint32_t t0 = now_ms();
    if (!kx_init(split)) return false;
    a->progress = 40;
    uint32_t t1 = now_ms();
    if (!kt_track_init(world)) return false;
    a->progress = 46;
    uint32_t t2 = now_ms();
    if (!kt_world_init(split, making, a)) return false;
    kth_map_make();
    a->made = world;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LOG, "circuit %d in %u ms: textures %u, road %u, land %u%s | %d pieces, %d triangles | internal %u, psram %u", world, (unsigned)(now_ms() - t0), (unsigned)(t1 - t0),
                (unsigned)(t2 - t1), (unsigned)(now_ms() - t2), kw_info.kept ? "" : " (the seen lists were NOT the ones kept)", kw_info.pieces, kw_info.tris, (unsigned)hi, (unsigned)hp);
    return true;
}

/* the menus' picture: some of them on the grid, looked at from ahead */
static void pose_menu(app_t *a)
{
    kg_t *g = &a->game;
    kg_setup_t u;
    static const uint8_t NOBODY[2] = { 0, 1 };
    kg_setup(&u, KG_ALONE, true, NOBODY, 0);
    u.karts = a->pose_n;
    memcpy(u.who, a->pose_who, sizeof u.who);
    kg_start(g, &u);
    bool one = u.karts == 1;
    static const float AT[KG_KARTS][2] = { { 0.2f, 0.3f }, { -1.7f, 1.9f }, { -2.5f, -1.0f }, { -4.4f, 0.8f } };
    for (int i = 0; i < u.karts; i++) {
        kg_kart_t *k = &g->k[i];
        kt_on_t o;
        kt_track_at(KG_START - 6 + AT[i][0], AT[i][1], &o, &k->x, &k->y);
        k->on = o;
        k->z = o.z;
        k->yaw = atan2f(o.ty, o.tx) - (one ? 0.55f : 0.30f);
        k->steer = -0.4f;
    }
    const kg_kart_t *k = &g->k[0];
    kt_cam_t *c = &g->cam.c;
    float yaw = atan2f(k->on.ty, k->on.tx), fx = ktr_cos(yaw), fy = ktr_sin(yaw), far = one ? 4.1f : 4.8f;
    c->x = k->x + fx * far + fy * 0.5f;
    c->y = k->y + fy * far - fx * 0.5f;
    c->z = k->z + (one ? 1.15f : 1.75f);
    c->yaw = yaw + 3.1415927f + (one ? -0.05f : 0.02f);
    /* the panels are below: the karts above */
    c->pitch = one ? -0.42f : -0.40f;
    c->tanfov = one ? 0.52f : 0.68f;
    g->cam.posed = true;
    g->cam.seg = k->on.seg;
}

/* the game as it is, without instruments, into the canvas */
static void still(app_t *a)
{
    if (!a->racing) pose_menu(a);
    ktr_time = a->game.clock + (a->game.state == KG_COUNT ? a->game.t : 3);
    kg_scene(&a->game, ktr_slot_scene(a->slot[0].s));
    ktr_build(a->slot[0].s, NULL);
    uint16_t *c = a->cell[0], above[KT_W];
    for (int b = 0; b < KT_BANDS; b++) {
        ktr_band(a->slot[0].s, b, a->work[0], c);
        widen(c, b ? above : c, a->cv + b * KT_BAND * 2 * KH_W, KT_BAND);
        memcpy(above, c + (KT_BAND - 1) * KT_W, sizeof above);
    }
}

static void begin(app_t *a)
{
    kg_start(&a->game, &a->setup);
    a->item_seen = a->in_item;
    a->left = 0;
    a->over = false;
    a->both_t = a->all_t = 0;
    a->racing = true;
}

static uint32_t s_built_ms;
static float    s_dt;

static void step(app_t *a, float dt)
{
    kg_t *g = &a->game;
    kg_input_t in;
    memset(&in, 0, sizeof in);
    if (g->link) ktl_before(a);
    if (!a->demo) {
        uint8_t h = a->held;
        in.steer = a->steer;
        in.brake = h & (1u << KH_BTN_BRAKE) ? 1 : 0;
        in.gas = in.brake > 0 ? 0 : 1;          /* it goes by itself: the hands are for the rest */
        in.slide = (h & (1u << KH_BTN_SLIDE)) != 0;
        in.back = in.brake > 0;
    }
#ifdef AOS_SIM_BUILTIN
    /* development: MK_PILOT=1 drives for who plays, MK_SPEED=n runs it n times faster */
    if (getenv("MK_PILOT")) g->k[0].human = false;
    if (getenv("MK_SPEED")) dt *= (float)atoi(getenv("MK_SPEED"));
#endif
    a->left += dt;
    uint32_t ev = 0;
    while (a->left >= KG_DT) {
        a->left -= KG_DT;
        uint32_t n = a->in_item;
        in.item = n != a->item_seen;
        a->item_seen = n;
        kg_step(g, &in);
        ev |= g->k[0].ev;
    }
    if (ev) {
        a->ev_ring[a->ev_w & 15] = ev;
        a->ev_w++;
    }
    if (g->link) ktl_after(a);
}

/* makes a frame if there is where to; false: there is not, or it is early */
static bool build_one(app_t *a)
{
    int si = -1;
    for (int i = 0; i < 2; i++)
        if (!__atomic_load_n(&a->slot[i].built, __ATOMIC_ACQUIRE)) si = i;
    uint32_t now = now_ms();
    if (si < 0 || (s_built_ms && now - s_built_ms < FRAME_MIN_MS)) return false;
    a->building = true;
    /* evened out: a frame that came late must not make the race jump */
    float dt = s_built_ms ? (float)(now - s_built_ms) * 0.001f : 0.05f;
    s_built_ms = now;
    if (dt > 0.15f) dt = 0.15f;
    s_dt = s_dt > 0 ? s_dt + (dt - s_dt) * 0.25f : dt;
    slot_t *s = &a->slot[si];
    kg_t *g = &a->game;
    uint32_t t0 = kt_cycles();
    step(a, s_dt);
    uint32_t t1 = kt_cycles();
    ktr_time = g->clock + (g->state == KG_COUNT ? g->t : 3);
    kg_scene(g, ktr_slot_scene(s->s));
    uint32_t t2 = kt_cycles();
    ktr_info_t i;
    ktr_build(s->s, &i);
    kth_state_t *h = &s->hs;
    kth_state(h, g);
    h->v.board = a->demo;
    h->st_on = a->st_on;
    h->st_bx = a->st_bx;
    h->st_x = a->st_x;
    h->held = a->held;
    h->hint = g->state == KG_COUNT || (g->state == KG_RACE && g->t < 2.5f);
    h->fps = a->fps_on ? a->fps : 0;
    a->pc[0][PF_STEP] += t1 - t0;
    a->pc[0][PF_SCENE] += t2 - t1;
    a->pc[0][PF_GEO] += kt_cycles() - t2;
    a->n_built++;
    a->s_tris += (uint32_t)(i.tris + i.mtris);
    a->s_verts += (uint32_t)i.verts;
    a->s_drop += (uint32_t)i.dropped;
    if (g->state == KG_OVER && g->t > RESULT_AFTER) {
        if (!g->link) {
            a->over = true;
        } else {
            /* the other watch is waited for, and then the rivals a little, so
             * that both show the same table: whoever leaves stops telling */
            bool all = true;
            for (int k = 0; k < g->karts; k++) all = all && g->k[k].done;
            a->both_t = g->k[1].done ? a->both_t + s_dt : 0;
            a->all_t = all ? a->all_t + s_dt : 0;
            if (a->all_t > 1.0f || a->both_t > 10 || g->t > 45) a->over = true;
        }
    }
    s->base = a->tail;
    a->tail += KT_BANDS;
    __atomic_store_n(&s->built, true, __ATOMIC_RELEASE);
    a->building = false;
    return true;
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    s_slept = now_ms();
    if (!kt_models_init()) a->failed = true;
    while (!aos_hal_worker_should_stop()) {
        kt_rest();
        if (a->live) {
            if (build_one(a) || band_one(a, 0)) continue;
            uint32_t c0 = kt_cycles();
            aos_hal_worker_sleep(1);
            a->pc[0][PF_WAIT] += kt_cycles() - c0;
            s_slept = now_ms();
            continue;
        }
        if (band_one(a, 0)) continue;
        if (a->slot[0].built || a->slot[1].built) {
            aos_hal_worker_sleep(1);
            continue;
        }
        s_built_ms = 0;
        s_dt = 0;
        int w = a->todo;
        if (w) {
            bool ok = !a->failed;
            if (ok && (w & KW_MAKE) && a->want_world != a->made) ok = make_world(a, a->want_world);
            if (ok && (w & KW_BEGIN)) begin(a);
            if (ok && (w & KW_STILL)) still(a);
            a->ok = ok;
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            a->todo = 0;
            a->done = true;
            continue;
        }
        a->parked = true;
        aos_hal_worker_sleep(8);
    }
}

/* --------------------------------------------------------------------------
 * The races, for the screens
 * -------------------------------------------------------------------------- */
static void live(app_t *a, bool on)
{
    a->parked = false;
    a->stat_ms = stats_ms(a);
    a->stat_t0 = now_ms();
    a->live = on;
}

void kta_do(app_t *a, int what, int then)
{
    a->plan = what;
    a->then = then;
    if (a->live) live(a, false);
}

static void pose_all(app_t *a)
{
    kg_setup_t u;
    const uint8_t who[2] = { a->save.who, 0 };
    kg_setup(&u, KG_ALONE, true, who, a->out);
    memcpy(a->pose_who, u.who, sizeof a->pose_who);
    a->pose_n = KG_KARTS;
}

/* The game belongs to the worker until it is parked: only plan here */
void kta_pose(app_t *a, int then)
{
    a->racing = false;
    if (a->made < 0) a->want_world = a->world;
    kta_do(a, KW_STILL | (a->made < 0 ? KW_MAKE : 0), then);
}

void kta_to_menu(app_t *a)
{
    if (a->link_on) ktl_end(a);
    pose_all(a);
    kta_pose(a, KN_MAIN);
}

void kta_center(app_t *a)
{
    a->zeroed = false;
    a->tilt = 0;
}

void kta_mode(app_t *a, int mode)
{
    a->mode = mode;
    a->out++;
    a->cup_race = 0;
    memset(a->cup_pts, 0, sizeof a->cup_pts);
    memset(a->cup_won, 0, sizeof a->cup_won);
}

void kta_play(app_t *a)
{
    kg_setup_t *u = &a->setup;
    int w = a->mode == KM_CUP ? a->cup_race : a->world, link = KG_ALONE;
    uint8_t who[2] = { a->save.who, 0 };
    unsigned out = a->out;
    if (a->mode == KM_LINK) {
        w = kt_iclamp(a->net.race.world, 0, KW_WORLDS - 1);
        link = a->net.host ? KG_HOST : KG_GUEST;
        who[1] = a->net.peer_who % KC_COUNT;
        out = a->net.seed % 5;
    }
    a->demo = a->mode == KM_WATCH;
    a->want_world = w;
    kg_setup(u, link, a->demo, who, out);
    u->laps = kt_themes[w].laps;            /* kg_setup's are of the world in memory */
    u->diff = a->demo ? KD_NORMAL : a->save.diff;
    if (link) {
        u->seed = a->net.seed | 1u;
        u->diff = kt_iclamp(a->net.race.diff, 0, KD_COUNT - 1);
        a->ci_r = a->ci_w = a->co_r = a->co_w = 0;
        a->in_full = a->out_full = a->gone = false;
        a->nmine = 0;
    }
    if (a->mode == KM_TRIAL) {
        kts_ghost_load(w, a->play);
        u->karts = 1;
        u->trial = true;
        u->best = a->save.total[w];
        u->rec = a->rec;
        u->play = a->play;
    }
    a->new_lap = a->new_total = false;
    kta_do(a, (w != a->made ? KW_MAKE : 0) | KW_BEGIN, KN_RACE);
}

/* The race ended: the times that are better are kept, the cup adds up */
static void ended(app_t *a)
{
    const kg_t *g = &a->game;
    int w = a->made;
    bool keep = false;
    memset(a->res, 0, sizeof a->res);
    for (int i = 0; i < g->karts; i++) {
        const kg_kart_t *k = &g->k[i];
        a->res[i] = (ka_res_t){ k->who, k->place, k->done, i == 0 && !a->demo, k->t_end, k->t_best };
    }
    const ka_res_t *q = &a->res[0];
    if (!a->demo && q->t_best > 0 && (a->save.lap[w] <= 0 || q->t_best < a->save.lap[w])) {
        a->save.lap[w] = q->t_best;
        a->save.lap_who[w] = (uint8_t)q->who;
        a->new_lap = keep = true;
    }
    if (a->mode == KM_TRIAL && q->done && (a->save.total[w] <= 0 || q->t_end < a->save.total[w])) {
        a->save.total[w] = q->t_end;
        a->save.total_who[w] = (uint8_t)q->who;
        a->new_total = keep = true;
        kts_ghost_store(w, a->rec);         /* with nothing in it, if it did not fit: the old one is of another time */
    }
    if (a->mode == KM_CUP) {
        static const int PTS[KG_KARTS] = { 10, 6, 3, 1 };
        for (int i = 0; i < KG_KARTS; i++) {
            int p = kt_iclamp(a->res[i].place, 1, KG_KARTS) - 1;
            a->cup_pts[i] += PTS[p];
            a->cup_won[i] += p == 0;
        }
    }
    if (keep) kts_store(&a->save);
    if (a->mode == KM_TRIAL) kz_cue(a->new_total ? KZ_RECORD : KZ_LOST);
    else if (!a->demo) kz_cue(q->place == 1 ? KZ_WON : KZ_LOST);
}

/* the cup's order: by points, then by races won, then who is the person */
static int cup_place(const app_t *a, int i)
{
    int p = 1;
    for (int j = 0; j < KG_KARTS; j++) {
        if (j == i) continue;
        int d = a->cup_pts[j] - a->cup_pts[i];
        if (!d) d = a->cup_won[j] - a->cup_won[i];
        if (!d) d = i - j;
        if (d > 0) p++;
    }
    return p;
}

void kta_next(app_t *a)
{
    if (a->mode != KM_CUP || ++a->cup_race < KW_WORLDS) {
        kta_play(a);
        return;
    }
    /* the end: the three in their places, the winner in front */
    for (int i = 0; i < KG_KARTS; i++) {
        a->res[i].place = cup_place(a, i);
        a->pose_who[a->res[i].place - 1] = (uint8_t)a->res[i].who;
    }
    int medal = a->res[0].place <= 3 ? KS_GOLD + 1 - a->res[0].place : KS_NONE;
    if (medal > a->save.cup[a->save.diff]) {
        a->save.cup[a->save.diff] = (uint8_t)medal;
        kts_store(&a->save);
    }
    a->pose_n = 3;
    kta_pose(a, KN_PODIUM);
    kz_cue(medal ? KZ_WON : KZ_LOST);
}

static void pause(app_t *a)
{
    if (a->screen != KN_RACE || kta_busy(a) || a->bench >= 0) return;
    kta_do(a, KW_STILL, KN_PAUSE);
}

void kta_resume(app_t *a)
{
    if (kta_busy(a)) return;
    a->screen = KN_RACE;
    ktn_close(a);
    a->fps_n = 0;
    a->fps_t0 = now_ms();
    live(a, true);
}

void kta_prefs(app_t *a)
{
    aos_hal_pref_set_i32("mk_ctl", a->control);
    aos_hal_pref_set_i32("mk_sens", a->sens);
    aos_hal_pref_set_i32("mk_snd", a->snd_on);
    aos_hal_pref_set_i32("mk_fps", a->fps_on);
}

void kta_sound(app_t *a, bool on)
{
    a->snd_on = on;
    kz_enable(on);
    if (on) kz_open();
    else kz_close();
}

/* what was asked for is done: its screen */
static void arrived(app_t *a)
{
    int then = a->then;
    a->done = false;
    if (!a->ok) {
        if (a->closing) return;
        a->failed = true;
        if (a->link_on) ktl_end(a);
        ktn_show(a, KN_LOAD);
        return;
    }
    if (a->bench >= 0 && then != KN_RACE) return;
    if (then == KN_RACE) {
        if (a->mode == KM_LINK && a->link_on && a->net.state != NS_RACE) {
            ktl_loaded(a);                  /* the countdown waits for the other */
            if (a->screen != KN_LOAD) ktn_show(a, KN_LOAD);
            return;
        }
        kth_layout(&a->lay, a->control == CT_TOUCH);
        kta_center(a);
        a->steer = 0;
        a->held = 0;
        a->ev_r = a->ev_w;
        a->snd_count = 0;
        a->fps = 0;
        stats_reset(a);
        kta_resume(a);
        return;
    }
    if (then == KN_RESULT) {
        ended(a);
        stats_line(a);
        /* the other is still out there: its rivals pass to its own hands */
        if (a->mode == KM_LINK && a->link_on && !a->res[1].done) ktl_end(a);
    }
    if (then == KN_PAUSE) stats_line(a);        /* so far: the race may never be finished */
    a->pause_ms = now_ms();
    lv_obj_invalidate(a->canvas);
    ktn_show(a, then);
}

/* --------------------------------------------------------------------------
 * The sound: what the race says
 * -------------------------------------------------------------------------- */
static void sound(app_t *a)
{
    const kg_t *g = &a->game;
    const kg_kart_t *k = &g->k[0];
    static const float PITCH[KC_COUNT] = { 1.12f, 1.0f, 1.22f, 0.80f, 1.05f };
    if (!a->live) {
        kz_set(0, 0, 0, 0, 1, false);
        return;
    }
    kz_set(k->v < 0 ? -k->v : k->v, k->slide && !k->air ? 0.55f + 0.15f * (float)kg_heat(k) : 0, k->boost > 0 ? 1 : 0, k->sand ? 1 : 0, PITCH[k->who % KC_COUNT], true);
    int c = g->state == KG_COUNT ? 3 - (int)g->t : 0;
    if (c != a->snd_count) {
        if (c > 0) kz_cue(KZ_COUNT);
        else if (a->snd_count > 0) kz_cue(KZ_GO);
        a->snd_count = c;
    }
    if (a->ev_w - a->ev_r > 16) a->ev_r = a->ev_w - 16;
    uint32_t ev = 0;
    while (a->ev_r != a->ev_w) ev |= a->ev_ring[a->ev_r++ & 15];
    if (!ev) return;
    static const struct { uint16_t ev; uint8_t cue; } EV[] = {
        { KG_EV_PICK, KZ_PICK }, { KG_EV_DRAWN, KZ_DRAWN }, { KG_EV_THROW, KZ_THROW }, { KG_EV_BOOST, KZ_PUSH }, { KG_EV_SPLASH, KZ_SPLASH },
        { KG_EV_LAND, KZ_LAND }, { KG_EV_SAVED, KZ_SAVED }, { KG_EV_BUMP, KZ_BUMP }, { KG_EV_HOTTER, KZ_HOT }, { KG_EV_HOP, KZ_HOP },
        { KG_EV_BOX, KZ_BOX }, { KG_EV_END, KZ_END },
    };
    for (unsigned i = 0; i < sizeof EV / sizeof EV[0]; i++)
        if (ev & EV[i].ev) kz_cue(EV[i].cue);
    if (ev & KG_EV_HIT) kz_cue(k->why == KI_HAIR && k->tangle > 0 ? KZ_YUCK : KZ_HIT);
    if ((ev & KG_EV_LAP) && !(ev & KG_EV_END)) kz_cue(k->lap == g->laps ? KZ_LAST : KZ_LAP);
}

/* --------------------------------------------------------------------------
 * The hands
 * -------------------------------------------------------------------------- */

/* fine near the middle; to the right is negative for the game */
static float curve(float s) { return -s * (0.55f + 0.45f * (s < 0 ? -s : s)); }

/* the watch tilted like a wheel: gravity along the screen's own right (-ay,
 * HARDWARE.md), upright or flat, from however it was held in the countdown */
static void read_tilt(app_t *a)
{
    uint32_t now = now_ms();
    if (now - a->imu_ms < 20) return;
    a->imu_ms = now;
    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) return;
    if (!a->zeroed) {
        a->zero_ay = imu.ay;
        a->zeroed = true;
    } else if (a->game.state == KG_COUNT) {
        a->zero_ay += (imu.ay - a->zero_ay) * 0.12f;    /* it settles while it counts */
    }
    if (a->control != CT_TILT) return;
    static const float PER[3] = { 1 / 0.58f, 1 / 0.42f, 1 / 0.30f };
    float s = -(imu.ay - a->zero_ay) * PER[a->sens], dz = 0.05f;
    s = s > dz ? (s - dz) * (1 / 0.95f) : s < -dz ? (s + dz) * (1 / 0.95f) : 0;
    a->tilt += (kt_clamp(s, -1, 1) - a->tilt) * 0.45f;
    a->steer = curve(a->tilt);
}

static void hands(app_t *a)
{
    aos_touch_point_t p[2];
    memset(p, 0, sizeof p);
    /* a touch that only LVGL knows of (the portal's, the simulator's) counts as well */
    if (!aos_touch_points(p) && a->lv_down) p[0] = (aos_touch_point_t){ .down = true, .id = a->lv_id, .x = (float)a->lv_at.x, .y = (float)a->lv_at.y };
    const kth_layout_t *L = &a->lay;
    uint8_t held = 0;
    bool st = false;
    float stx = 0;
    for (int i = 0; i < 2; i++) {
        if (!p[i].down) {
            a->fing[i].id = 0;
            continue;
        }
        float x = p[i].x, y = p[i].y, bd = 22 * 22;
        /* the button nearest to the finger, with some air round each */
        int b = -1;
        for (int k = 0; k < KH_BTNS; k++) {
            float dx = x - L->bx[k], dy = y - L->by[k], r = L->br[k] + 22, d = dx * dx + dy * dy;
            if (L->br[k] <= 0 || d > r * r) continue;
            float in = d * kt_rcp(r * r) * (22 * 22);
            if (in < bd) {
                bd = in;
                b = k;
            }
        }
        bool fresh = a->fing[i].id != p[i].id;
        if (fresh) {
            a->fing[i].id = p[i].id;
            a->fing[i].btn = (int8_t)b;
            a->fing[i].stick = b < 0 && L->stick && x < 170 && y > 170;
            if (a->fing[i].stick) a->st_bx = kt_clamp(x, L->sr, 150);
            if (b == KH_BTN_PAUSE || a->demo) {
                pause(a);
                return;
            }
        } else if (!a->fing[i].stick && b >= 0 && b != KH_BTN_PAUSE && a->fing[i].btn != b) {
            /* a thumb rolls from one to another without leaving the glass */
            a->fing[i].btn = (int8_t)b;
            fresh = true;
        }
        if (a->fing[i].stick) {
            st = true;
            stx = kt_clamp((x - a->st_bx) * (1 / 44.0f), -1, 1);
            if (y > L->sy + 40) held |= 1u << KH_BTN_BRAKE;
        } else if (a->fing[i].btn >= 0) {
            held |= (uint8_t)(1u << a->fing[i].btn);
            if (fresh && a->fing[i].btn == KH_BTN_THROW) a->in_item++;
        }
    }
    a->st_on = st;
    a->st_x = stx;
    if (L->stick) a->steer = curve(stx);
    a->held = held;
}

static void touch_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST || !in) {
        a->lv_down = false;
        return;
    }
    lv_indev_get_point(in, &a->lv_at);
    if (c == LV_EVENT_PRESSED) {
        a->lv_down = true;
        if (++a->lv_id < 200) a->lv_id = 200;       /* far from those of the real ones */
    }
}

static void gesture_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (!in || a->screen == KN_RACE || kta_busy(a) || lv_indev_get_gesture_dir(in) != LV_DIR_RIGHT) return;
    uint32_t now = now_ms();
    if (now - a->gesture_ms < 400) return;
    a->gesture_ms = now;
    if (!ktn_back(a)) a->want_exit = true;
}

/* --------------------------------------------------------------------------
 * Development
 * -------------------------------------------------------------------------- */

/* milakart_dev.txt on the card, in apps, with "bench": the watch drives 30 s
 * of each circuit, and milakart_stats.txt says how it went */
static void bench_go(app_t *a)
{
    a->world = a->bench;
    kta_mode(a, KM_WATCH);
    kta_play(a);
}

static bool dev_file(app_t *a)
{
    char path[128], b[32] = "";
    snprintf(path, sizeof path, "%s/milakart_dev.txt", aos_hal_path_apps());
    FILE *f = fopen(path, "r");
    if (!f) return false;
    b[fread(b, 1, sizeof b - 1, f)] = 0;
    fclose(f);
    if (!strstr(b, "bench")) return false;
    a->bench = 0;
    bench_go(a);
    return true;
}

#ifdef AOS_SIM_BUILTIN
/* The simulator's: MK_GO="mode world" straight into a race, MK_WHO=0..4,
 * MK_CTL=0..1, MK_DIFF=0..2, MK_CUP=n the cup's race, MK_SCREEN=n a screen (KN_*) */
static bool sim_go(app_t *a)
{
    const char *e;
    if ((e = getenv("MK_WHO"))) a->save.who = (uint8_t)kt_iclamp(atoi(e), 0, KC_COUNT - 1);
    if ((e = getenv("MK_CTL"))) a->control = atoi(e) & 1;
    if ((e = getenv("MK_DIFF"))) a->save.diff = (uint8_t)kt_iclamp(atoi(e), 0, KD_COUNT - 1);
    if ((e = getenv("MK_FPS"))) a->fps_on = atoi(e) != 0;
    if ((e = getenv("MK_GO"))) {
        char *p;
        int m = (int)strtol(e, &p, 10), w = (int)strtol(p, NULL, 10);
        a->world = kt_iclamp(w, 0, KW_WORLDS - 1);
        kta_mode(a, kt_iclamp(m, 0, KM_WATCH));
        if (getenv("MK_CUP")) a->cup_race = kt_iclamp(atoi(getenv("MK_CUP")), 0, KW_WORLDS - 1);
        if (a->mode == KM_LINK) ktl_begin(a);
        else kta_play(a);
        return true;
    }
    if ((e = getenv("MK_SCREEN"))) {
        int s = atoi(e);
        kta_mode(a, getenv("MK_MODE") ? atoi(getenv("MK_MODE")) : KM_RACE);
        if (s == KN_WHO) {
            a->pose_n = 1;
            a->pose_who[0] = a->save.who;
        }
        kta_pose(a, s);
        return true;
    }
    return false;
}
#endif

/* --------------------------------------------------------------------------
 * LVGL's turn
 * -------------------------------------------------------------------------- */
static void frame(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();
        return;
    }
    kz_tick();
    if (a->link_on) ktl_tick(a);
    if (__atomic_load_n(&s_help, __ATOMIC_ACQUIRE)) help();
    if (!aos_hal_display_is_on()) pause(a);
    if (a->live) {
        if (a->control == CT_TILT || a->game.state == KG_COUNT) read_tilt(a);
        hands(a);
    }
    if (a->live) pump(a);
    else if (!a->parked) while (send_one(a) || band_one(a, 1)) { }      /* the last bands, and then it is all still */
    sound(a);
    if (a->done) {
        arrived(a);
        return;
    }
    if (a->plan && !a->live && !a->todo && a->parked) {
        int w = a->plan;
        a->plan = 0;
        if (w & KW_MAKE) {
            a->progress = 0;
            ktn_show(a, KN_LOAD);
        }
        a->parked = false;
        a->todo = w;
        return;
    }
    if (a->screen == KN_LOAD && a->load_bar) lv_bar_set_value(a->load_bar, a->progress, LV_ANIM_OFF);
    if (!a->live || a->plan) return;
    if (a->bench >= 0 && stats_ms(a) > 30000) {
        stats_line(a);
        if (++a->bench < KW_WORLDS) {
            bench_go(a);
        } else {
            a->bench = -1;
            kta_to_menu(a);
        }
    } else if (a->over) {
        if (a->bench >= 0) bench_go(a);
        else kta_do(a, KW_STILL, KN_RESULT);
    }
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */
static bool mk_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    if (a->bench >= 0) return false;
    if (a->screen == KN_RACE) {
        pause(a);
        return true;
    }
    if (kta_busy(a)) return a->made >= 0;       /* the first world is being made: it can be left */
    return ktn_back(a);
}

static void mk_hide(aos_app_t *self, void *inst)
{
    (void)self;
    if (inst) pause((app_t *)inst);
}

static void free_all(app_t *a)
{
    kt_world_free();
    kt_track_free();
    kx_free();
    kt_models_free();
    ktt_free(&a->text);
    for (int i = 0; i < 2; i++) {
        if (a->slot[i].s) ktr_slot_free(a->slot[i].s);
        if (a->work[i]) ktr_work_free(a->work[i]);
        kt_free(a->dma[i]);
    }
    ktr_free();
    for (int i = 0; i < RING_N; i++) kt_free(a->cell[i]);
    kt_free(a->cv);
    kt_free(a->rq);
    kt_free(a->rec);
    kt_free(a->play);
    kt_free(kt_next);
    kt_next = NULL;
    kt_free(a);
}

static int pref(const char *k, int lo, int hi, int def)
{
    int32_t v;
    return aos_hal_pref_get_i32(k, &v) && v >= lo && v <= hi ? (int)v : def;
}

static bool memory(app_t *a)
{
    a->rq = (ring_t *)kt_malloc_int(sizeof(ring_t), false);
    kt_next = (int *)kt_malloc_int(sizeof(int), false);
    if (!a->rq || !kt_next) return false;
    memset(a->rq, 0, sizeof *a->rq);
    *kt_next = 0;
    for (int i = 0; i < 2; i++)
        if (!(a->dma[i] = (uint16_t *)kt_malloc_int(KH_W * STRIP * 2, true))) return false;
    bool fast = true, all = true;
    for (int i = 0; i < 2; i++) {
        if (!(a->work[i] = ktr_work_new(&fast))) return false;
        all = all && fast;
    }
    for (int i = 0; i < RING_N; i++) {
        if (!(a->cell[i] = (uint16_t *)kt_malloc_fast(KT_W * KT_BAND * 2, &fast))) return false;
        all = all && fast;
    }
    if (!all) aos_hal_log(LOG, "little internal memory: some bands in PSRAM");
    if (!ktr_init() || !(a->cv = (uint16_t *)kt_calloc(KT_W * KT_H * 4 * 2))) return false;
    for (int i = 0; i < 2; i++)
        if (!(a->slot[i].s = ktr_slot_new())) return false;
    a->rec = (kg_ghost_t *)kt_calloc(sizeof(kg_ghost_t));
    a->play = (kg_ghost_t *)kt_calloc(sizeof(kg_ghost_t));
    return a->rec && a->play && ktt_build(&a->text);
}

static void *mk_create(aos_app_t *self, lv_obj_t *root)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LOG, "opening | internal %u, psram %u", (unsigned)hi, (unsigned)hp);
    app_t *a = (app_t *)kt_calloc(sizeof *a);
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->made = -1;
    a->bench = -1;
    a->screen = KN_LOAD;
    if (!memory(a)) {
        aos_hal_log(LOG, "out of memory");
        free_all(a);
        aos_ui_toast(_("No hay memoria suficiente"), 2500);
        return NULL;
    }
    kts_load(&a->save);
    a->world = a->save.world;
    a->control = pref("mk_ctl", 0, 1, CT_TILT);
    a->sens = pref("mk_sens", 0, 2, 1);
    a->snd_on = pref("mk_snd", 0, 1, 1);
    a->fps_on = pref("mk_fps", 0, 1, 0);
    a->out = now_ms();
    s_help = s_busy = false;
    s_built_ms = 0;
    s_dt = 0;

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->cv, KT_W * 2, KT_H * 2, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    static const lv_event_code_t EV[] = { LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST };
    for (int i = 0; i < 4; i++) lv_obj_add_event_cb(a->touch, touch_cb, EV[i], a);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, a);

    kta_sound(a, a->snd_on);
    pose_all(a);
    ktn_show(a, KN_LOAD);
    bool on = false;
#ifdef AOS_SIM_BUILTIN
    on = sim_go(a);
#endif
    if (!on && !dev_file(a)) kta_pose(a, KN_MAIN);
    /* core 0, under LVGL's priority: core 1 pushes the frames (aos_hal.h) */
    if (!aos_hal_worker_start_on(LOG, worker_fn, a, WORKER_STACK, 0, 3)) {
        aos_hal_log(LOG, "no worker");
        kz_close();
        lv_obj_clean(root);
        free_all(a);
        aos_ui_toast(_("No hay memoria suficiente"), 2500);
        return NULL;
    }
    a->timer = lv_timer_create(frame, TICK_MS, a);
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LOG, "ready | internal %u, psram %u", (unsigned)hi, (unsigned)hp);
    return a;
}

static void mk_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->timer) lv_timer_delete(a->timer);
    if (a->live) stats_line(a);
    a->live = false;
    aos_hal_worker_stop();
    if (a->link_on || a->link_ours) ktl_end(a);
    kz_close();
    lv_obj_clean(a->root);
    free_all(a);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LOG, "closed | internal %u, psram %u", (unsigned)hi, (unsigned)hp);
}

/* the launcher's icon: a pink kart seen from ahead, with Mila's ears and eyes */
static const uint8_t MK_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0, -14, 30, 28, 13, AIC_C_LIT(0x2A2830), 255),
    AIC_RECT(AIC_CENTER, -11, -28,  9, 14,  3, AIC_C_LIT(0x2A2830), 255),
    AIC_RECT(AIC_CENTER,  11, -28,  9, 14,  3, AIC_C_LIT(0x2A2830), 255),
    AIC_RECT(AIC_CENTER,  -7, -14,  9, 10, AIC_CIRCLE, AIC_C_LIT(0xFFB02A), 255),
    AIC_RECT(AIC_CENTER,   7, -14,  9, 10, AIC_CIRCLE, AIC_C_LIT(0xFFB02A), 255),
    AIC_RECT(AIC_CENTER,   0,  13, 54, 20,  9, AIC_C_LIT(0xFF7DB4), 255),
    AIC_RECT(AIC_CENTER, -29,  17, 15, 28,  6, AIC_C_LIT(0x1E1C24), 255),
    AIC_RECT(AIC_CENTER,  29,  17, 15, 28,  6, AIC_C_LIT(0x1E1C24), 255),
    AIC_END
};

static bool mk_init(aos_app_t *app)
{
    app->desc.id       = "demo.milakart";
    app->desc.name     = "Mila Kart";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, MK_ICON, sizeof MK_ICON);
    app->desc.color_a  = 0x1AA7C8;
    app->desc.color_b  = 0xFFC45A;
    app->desc.order    = 167;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    app->create  = mk_create;
    app->destroy = mk_destroy;
    app->hide    = mk_hide;
    app->back    = mk_back;
    return true;
}

AOS_APP_ENTRY(mk_init);
