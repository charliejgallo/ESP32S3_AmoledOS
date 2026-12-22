/*
 * MAREJADA - a frame of the race (see mj_scene.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_scene.h"
#include "mj_pak.h"

#include <stdio.h>

const uint32_t g_paints[PAL_N] = {
    0xD8261C, 0xF07A14, 0xF6C81C, 0x35A84A, 0x1A9C96, 0x1C6FD0, 0x5B3FC0, 0xD8409A, 0xF2F2EE, 0x9AA4AE, 0x3A4048, 0x16181C,
};

void look_of(look_t *o, const style_t *s)
{
    uint32_t a = g_paints[s->paint % PAL_N], b = g_paints[s->paint2 % PAL_N];
    uint32_t w = g_paints[s->suit % PAL_N], h = g_paints[s->helmet % PAL_N];
    o->paint[0] = a;
    o->paint[1] = b;
    o->paint[2] = 0x202428;
    o->suit[0] = 0x1C2030;
    o->suit[1] = w;
    o->helmet = h;
    o->number = 0xFFFFFF;
    o->trim = h == b ? a : b;
}

void look_rival(look_t *o, int i, uint32_t seed)
{
    static const uint8_t P[8][4] = {
        { 5, 8, 5, 8 }, { 3, 8, 3, 2 }, { 2, 11, 2, 11 }, { 6, 8, 7, 6 }, { 8, 5, 1, 8 }, { 4, 2, 4, 4 }, { 11, 1, 1, 11 }, { 7, 8, 8, 7 },
    };
    const uint8_t *p = P[(uint32_t)i % 8];
    style_t s = { 0, p[0], p[1], p[2], p[3], 0 };
    (void)seed;
    look_of(o, &s);
}

bool scene_init(scene_t *s)
{
    static const char *const CN[CR_N] = { "ski_agil", "ski_clasica", "ski_potente", "lancha" };
    memset(s, 0, sizeof *s);
    s->place = -1;
    s->detail = 0.55f;                              /* measured: see the README */
    s->spray = 1;
    s->cam_of = -1;
    s->sc = (stcache_t *)mj_malloc(sizeof(stcache_t));
    s->own = (uint16_t *)mj_malloc((GM_MAXR + 1) * OWN_LUT * 2);
    bool ok = s->sc && s->own && sea_init(&s->sea) && mats_load(&s->mats) && fx_init(&s->fx);
    for (int k = 0; k < CR_N && ok; k++) {
        for (int q = 0; q < 3 && ok; q++) {
            char n[24];
            snprintf(n, sizeof n, "m_%s_%d", CN[k], q);
            ok = mesh_load(&s->craft[k][q], n);
        }
    }
    for (int q = 0; q < 3 && ok; q++) {
        char n[24];
        snprintf(n, sizeof n, "m_rider_%d", q);
        ok = mesh_load(&s->rider[q], n);
    }
    if (!ok) scene_free(s);
    return ok;
}

void scene_place_free(scene_t *s)
{
    s->sea.hm = NULL;
    world_free(&s->world);
    s->world_ok = false;
    s->place = -1;
}

void scene_free(scene_t *s)
{
    scene_place_free(s);
    sea_free(&s->sea);
    view_free(&s->view);
    mats_free(&s->mats);
    fx_free(&s->fx);
    for (int k = 0; k < CR_N; k++) {
        for (int q = 0; q < 3; q++) mesh_free(&s->craft[k][q]);
    }
    for (int q = 0; q < 3; q++) mesh_free(&s->rider[q]);
    free(s->sc);
    free(s->own);
    s->sc = NULL;
    s->own = NULL;
}

bool scene_place(scene_t *s, int place, int sky, float sigma)
{
    if (s->place != place) {
        scene_place_free(s);
        if (!world_load(&s->world, place)) {
            world_free(&s->world);
            return false;
        }
        s->place = place;
        s->world_ok = true;
    }
    if (!view_sky(&s->view, sky)) return false;
    world_light(&s->world, &s->view.light);
    world_to_sea(&s->world, &s->sea);
    sea_light(&s->sea, &s->view.light);
    sea_state(&s->sea, sigma);
    mats_light(&s->mats, &s->view.light);
    fx_light(&s->fx, &s->view.light);
    fx_clear(&s->fx);
    s->sea.wset = false;
    s->cam_set = false;
    return true;
}

void scene_look(scene_t *s, int slot, const look_t *l)
{
    static const uint8_t SH[MAT_OWN] = { 230, 230, 150, 60, 64, 230, 25, 128 };
    rgbf c[MAT_OWN] = { rgb_hex(l->paint[0]), rgb_hex(l->paint[1]), rgb_hex(l->paint[2]), rgb_hex(l->suit[0]), rgb_hex(l->suit[1]), rgb_hex(l->helmet), rgb_hex(l->number), rgb_hex(l->trim) };
    mats_own(s->own + (size_t)slot * OWN_LUT, c, SH, &s->view.light);
}

void scene_cam_reset(scene_t *s)
{
    s->cam_set = false;
}

void scene_step(scene_t *s, const game_t *g, float dt)
{
    const racer_t *r = &g->r[g->me];
    s->world.t += dt;
    fx_step(&s->fx, g, dt, s->spray);
    if (s->orbit > 0) {
        /* the menu: round the ski, slowly, low over the water */
        s->orbit += dt * 0.22f;
        if (s->orbit > 2 * MJ_PI) s->orbit -= 2 * MJ_PI;
        float a = s->orbit, d = 5.0f;
        v3 p = v3_make(r->pos.x + sinf(a) * d, 0, r->pos.z + cosf(a) * d);
        p.y = mj_max(sea_height(&s->sea, p.x, p.z, NULL, NULL) + 0.55f, 1.35f);
        cam_set(&s->cam, p, a + MJ_PI, -0.11f, 0, 330);
        return;
    }
    static const float DIST[CAM_N] = { 5.0f, 7.6f, 0 }, UP[CAM_N] = { 1.75f, 2.65f, 0 };
    float big = r->craft == CR_LANCHA ? 1.35f : 1.0f;
    float v01 = mj_clamp(r->speed / 28.0f, 0, 1.3f);
    float want = r->yaw + mj_clamp(r->yawv, -1.5f, 1.5f) * 0.10f;
    if (!s->cam_set) {
        s->cyaw = r->yaw;
        s->cy = r->pos.y;
        s->croll = 0;
        s->cf = 315;
        s->cdist = DIST[s->cam_mode];
        s->shake = 0;
        s->look = r->pos;
        s->cam_of = g->me;
        s->cam_set = true;
    }
    /* the relay: from one rider to the other without a jump */
    if (s->cam_of != g->me) {
        s->cam_of = g->me;
        s->cdist += 4.0f;
    }
    float k = mj_min(dt * 5.0f, 1.0f);
    s->cyaw = mj_wrap(s->cyaw + mj_wrap(want - s->cyaw) * k);
    s->cy += (r->pos.y - s->cy) * mj_min(dt * (r->air > 0 ? 6.0f : 4.0f), 1.0f);
    s->croll += (r->roll * 0.30f - s->croll) * mj_min(dt * 4.0f, 1.0f);
    s->cf += ((r->boosting ? 268.0f : 322.0f - 34.0f * v01) - s->cf) * mj_min(dt * 2.5f, 1.0f);
    s->cdist += (DIST[s->cam_mode] * big - s->cdist) * mj_min(dt * 3.0f, 1.0f);
    if (r->splash > 3.0f) s->shake = mj_min(r->splash * 0.012f, 0.09f);
    if (r->stun > 0.2f) s->shake = mj_max(s->shake, 0.05f);
    s->shake *= 1.0f - mj_min(dt * 6.0f, 1.0f);
    float jx = (mj_frnd(&s->fx.rng) - 0.5f) * s->shake, jy = (mj_frnd(&s->fx.rng) - 0.5f) * s->shake;
    if (s->cam_mode == CAM_FIRST) {
        m3 b = m3_euler(r->yaw, r->pitch * 0.8f, r->roll);
        v3 e = m3_apply(&b, v3_make(r->lean * 0.30f, (r->craft == CR_LANCHA ? 1.80f : 1.46f) + r->stand * 0.25f - r->tuck * 0.12f, -0.28f));
        cam_set(&s->cam, v3_add(r->pos, e), r->yaw + jx, r->pitch * 0.55f - 0.14f + jy, r->roll * 0.45f, s->cf * 0.92f);
        return;
    }
    float d = s->cdist, a = s->cyaw;
    v3 p = v3_make(r->pos.x - sinf(a) * d, 0, r->pos.z - cosf(a) * d);
    float floor = mj_max(sea_height(&s->sea, p.x, p.z, NULL, NULL), world_height(&s->world, p.x, p.z));
    p.y = mj_max(s->cy + UP[s->cam_mode] * big, floor + 0.75f);
    /* it looks at the ski's shoulder, wherever it had to go */
    float down = atan2f(s->cy + 1.0f * big - p.y, d) - 0.035f;
    cam_set(&s->cam, p, a + jx, down + jy, s->croll, s->cf);
}

static int lod(const mj_cam_t *cam, v3 p, float detail)
{
    v3 d = v3_sub(p, cam->pos);
    float z = v3_dot(d, cam->m.f) * (cam->f > 1 ? 320.0f / cam->f : 1);
    return z < 7.0f * detail ? 0 : (z < 18.0f * detail ? 1 : 2);
}

static void draw_racer(scene_t *s, ras_frame_t *f, const racer_t *r, int slot, bool rider, int q)
{
    const mj_light_t *l = &s->view.light;
    draw_t d;
    memset(&d, 0, sizeof d);
    d.mesh = &s->craft[r->craft][q];
    d.pos = r->pos;
    d.pos.y += 0.06f;
    d.rot = m3_euler(r->yaw, r->pitch, r->roll);
    d.scale = 1;
    d.racer = slot;
    d.own = s->own + (size_t)slot * OWN_LUT;
    d.steer = r->steer * 0.42f;
    d.dim = 1;
    mesh_draw(f, s->sc, &s->mats, l, &s->cam, &d);
    if (!rider) return;
    d.mesh = &s->rider[q];
    d.lean = mj_clamp(r->lean, -1, 1);
    d.stand = r->stand;
    d.tuck = r->tuck;
    d.steer = 0;
    if (r->craft == CR_LANCHA) {
        /* at the boat's wheel, lower and further back */
        v3 o = m3_apply(&d.rot, v3_make(0, 0.06f, -0.12f));
        d.pos = v3_add(d.pos, o);
        d.lean *= 0.4f;
        d.stand = 0;
    }
    mesh_draw(f, s->sc, &s->mats, l, &s->cam, &d);
}

/* the buoys, the next one's sign over it */
static void draw_buoys(scene_t *s, ras_frame_t *f, const game_t *g)
{
    const world_t *w = &s->world;
    draw_t d;
    memset(&d, 0, sizeof d);
    d.racer = -1;
    d.dim = 1;
    d.scale = 1.0f;
    for (int k = 0; k < w->nbuoy; k++) {
        buoy_t b = game_buoy(g, k);
        float dx = b.x - s->cam.pos.x, dz = b.z - s->cam.pos.z;
        float z = dx * s->cam.m.f.x + dz * s->cam.m.f.z;
        if (z < -2 || z > 420.0f) continue;
        d.mesh = &w->mesh[b.side < 0 ? OB_BOYAR : OB_BOYAA][z < 24.0f * s->detail ? 0 : 1];
        d.scale = z < 60.0f ? 1.0f : 1.0f + (z - 60.0f) * 0.006f;      /* far ones a little larger: they are the way */
        float sx, sz;
        d.pos = v3_make(b.x, sea_height(&s->sea, b.x, b.z, &sx, &sz), b.z);
        d.rot = m3_euler(0, sz * 0.9f, -sx * 0.9f);
        mesh_draw(f, s->sc, &s->mats, &s->view.light, &s->cam, &d);
    }
}

void scene_build(scene_t *s, const game_t *g, ras_frame_t *f)
{
    mj_lap(PF_STEP);
    sea_ripples(&s->sea, s->cam.yaw);
    mj_lap(PF_SEA);
    ras_frame_reset(f);
    s->cam.ky = s->low ? 0.5f : 1.0f;
    f->rows = s->low ? MJ_H / 2 : MJ_H;
    stcache_reset(s->sc);
    view_sky_frame(&s->view, f, &s->cam);
    /* the sea and the buoys, every ski at its plainest, the player's in full */
    int keep = 1600 + (g->n + 1) * 500 + 1420;
    world_draw(&s->world, f, s->sc, &s->mats, &s->view.light, &s->sea, &s->cam, s->detail, keep);
    draw_buoys(s, f, g);
    mj_lap(PF_THINGS);
    /* far to near: what is near goes in last and is drawn first */
    int ord[GM_MAXR], n = 0;
    float dist[GM_MAXR];
    for (int i = 0; i < g->n; i++) {
        if (!g->r[i].on) continue;
        v3 d = v3_sub(g->r[i].pos, s->cam.pos);
        float z = v3_dot(d, d);
        int k = n++;
        while (k > 0 && dist[k - 1] < z) {
            dist[k] = dist[k - 1];
            ord[k] = ord[k - 1];
            k--;
        }
        dist[k] = z;
        ord[k] = i;
    }
    /* the sea first: it always has its room. What is left is shared out among
     * the skis from the nearest, the last level of detail promised to all */
    sea_mesh(&s->sea, f, &s->cam, &s->view.light, &s->world.sil);
    mj_lap(PF_MESH);
    int8_t q[GM_MAXR];
    int left = f->vcap - f->nv, least = 0;
    for (int k = 0; k < n; k++) {
        const racer_t *r = &g->r[ord[k]];
        q[k] = 2;
        if (dist[k] > 420.0f * 420.0f || !mesh_seen(&s->craft[r->craft][0], &s->cam, r->pos, 1.7f)) q[k] = -1;
        else least += s->craft[r->craft][2].nv + s->rider[2].nv;
    }
    left -= least;
    for (int k = n - 1; k >= 0; k--) {
        if (q[k] < 0) continue;
        const racer_t *r = &g->r[ord[k]];
        int cost2 = s->craft[r->craft][2].nv + s->rider[2].nv;
        for (int j = ord[k] == g->me ? 0 : lod(&s->cam, r->pos, s->detail); j < 2; j++) {
            int more = s->craft[r->craft][j].nv + s->rider[j].nv - cost2;
            if (more > left) continue;
            left -= more;
            q[k] = (int8_t)j;
            break;
        }
    }
    for (int k = 0; k < n; k++) {
        const racer_t *r = &g->r[ord[k]];
        if (q[k] < 0) continue;
        draw_racer(s, f, r, r->look, !(ord[k] == g->me && s->cam_mode == CAM_FIRST && s->orbit <= 0), q[k]);
    }
    racer_t gh;
    memset(&gh, 0, sizeof gh);
    if (game_ghost_at(g, &gh.pos, &gh.yaw, &gh.pitch, &gh.roll)) {
        v3 d = v3_sub(gh.pos, g->r[g->me].pos);
        gh.craft = CR_CLASICA;
        gh.lean = gh.roll * 1.6f;
        /* not over the player's own ski */
        if (v3_dot(d, d) > 9.0f) draw_racer(s, f, &gh, GM_MAXR, true, lod(&s->cam, gh.pos, s->detail) ? 2 : 1);
    }
    fx_draw(&s->fx, f, &s->cam);
    mj_lap(PF_SKIS);
}
