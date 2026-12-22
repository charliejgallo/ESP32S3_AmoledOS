/*
 * MAREJADA - the place (see mj_world.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_world.h"
#include "mj_pak.h"

#include <stdio.h>

#define SIDE  (WD_N + 1)
#define SQ    16                    /* cells a square                         */
#define SQM   64.0f
#define OVER  (-14)                 /* 1/16 m: what the troughs of the waves uncover */
#define WNEAR 0.9f                  /* the land is cut here, not dropped      */

static const char *const OBN[OB_N] = {
    "p_boyar", "p_boyaa", "p_mark", "p_arch", "p_ramp", "p_dock", "p_hut", "p_casa1", "p_casa2", "p_casa3", "p_cabin", "p_warehouse",
    "p_containers", "p_crane", "p_faro", "p_velero", "p_pesquero", "p_carguero", "p_rock1", "p_rock2", "p_ice1", "p_ice2", "p_umbrella",
    "p_gull", "p_pontoon", "p_tower", "lancha",
};
static const char *const SPN[WD_SPR] = { "palm1", "palm2", "palm3", "broad", "bush", "flor", "pine1", "pine2", "snowpine" };

static void *get(int id, const char *what, int *n)
{
    char s[24];
    snprintf(s, sizeof s, "w%d_%s", id, what);
    const mj_pak_entry_t *e = mj_pak_find(s);
    if (n) *n = e ? e->w : 0;
    return e ? mj_pak_load(e) : NULL;
}

static int sq_of(int16_t x, int16_t z)
{
    int cx = mj_iclamp((x + 512 * 16) >> 10, 0, 15), cz = mj_iclamp((z + 512 * 16) >> 10, 0, 15);
    return cz * 16 + cx;
}

/* the trees in the order of their squares, counted and put in place */
static bool sort_trees(world_t *w)
{
    wtree_t *o = (wtree_t *)mj_malloc(sizeof(wtree_t) * (size_t)(w->ntree + 1));
    if (!o) return false;
    memset(w->tfirst, 0, sizeof w->tfirst);
    for (int i = 0; i < w->ntree; i++) w->tfirst[sq_of(w->tree[i].x, w->tree[i].z) + 1]++;
    for (int i = 0; i < 256; i++) w->tfirst[i + 1] = (uint16_t)(w->tfirst[i + 1] + w->tfirst[i]);
    uint16_t at[256];
    memcpy(at, w->tfirst, sizeof at);
    for (int i = 0; i < w->ntree; i++) o[at[sq_of(w->tree[i].x, w->tree[i].z)]++] = w->tree[i];
    free(w->tree);
    w->tree = o;
    return true;
}

bool world_load(world_t *w, int id)
{
    memset(w, 0, sizeof *w);
    w->id = id;
    w->h = (int16_t *)get(id, "h", NULL);
    w->ci = (uint16_t *)get(id, "ci", NULL);
    w->tex = (uint8_t *)get(id, "tex", NULL);
    w->pal = (uint8_t *)get(id, "pal", NULL);
    w->tree = (wtree_t *)get(id, "tree", &w->ntree);
    w->obj = (wobj_t *)get(id, "obj", &w->nobj);
    w->col = (wcol_t *)get(id, "col", &w->ncol);
    w->path = (int16_t *)get(id, "path", &w->npath);
    w->buoy = (wbuoy_t *)get(id, "buoy", &w->nbuoy);
    w->shade = (uint8_t *)mj_malloc(SIDE * SIDE);
    w->hm = (uint8_t *)mj_malloc(WD_N * WD_N);
    w->cmax = (int16_t *)mj_malloc(256 * 2);
    w->box = (uint8_t (*)[4])mj_malloc(256 * 4);
    w->lut = (uint16_t *)mj_malloc(WD_FOG * 16 * 256 * 2);
    w->sprlut = (uint16_t *)mj_malloc(WD_SFOG * 256 * 2);
    w->sprpal = (uint8_t *)mj_pak_load(mj_pak_find("spr_pal"));
    w->scr = (float *)mj_malloc((SQ + 1) * (SQ + 1) * 3 * sizeof(float));
    if (!w->h || !w->ci || !w->tex || !w->pal || !w->tree || !w->obj || !w->col || !w->path || !w->buoy || !w->shade || !w->hm || !w->cmax || !w->box ||
        !w->lut || !w->sprlut || !w->sprpal || !w->scr || !sort_trees(w)) return false;
    for (int z = 0; z < WD_N; z++) {
        for (int x = 0; x < WD_N; x++) w->hm[z * WD_N + x] = (uint8_t)mj_iclamp((w->h[z * SIDE + x] >> 1) + 160, 0, 255);
    }
    for (int c = 0; c < 256; c++) {
        int m = -32000, x0 = SQ, x1 = 0, z0 = SQ, z1 = 0;
        for (int z = 0; z <= SQ; z++) {
            const int16_t *p = w->h + ((c >> 4) * SQ + z) * SIDE + (c & 15) * SQ;
            for (int x = 0; x <= SQ; x++) {
                if (p[x] > m) m = p[x];
                if (p[x] <= OVER) continue;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (z < z0) z0 = z;
                if (z > z1) z1 = z;
            }
        }
        w->cmax[c] = (int16_t)m;
        uint8_t *b = w->box[c];
        b[0] = b[1] = b[2] = b[3] = 0;
        if (x1 < x0) continue;                      /* all under */
        b[0] = (uint8_t)((x0 > 0 ? x0 - 1 : 0) & ~7);
        b[1] = (uint8_t)((z0 > 0 ? z0 - 1 : 0) & ~7);
        b[2] = (uint8_t)mj_iclamp((x1 + 8) & ~7, 8, SQ);
        b[3] = (uint8_t)mj_iclamp((z1 + 8) & ~7, 8, SQ);
    }
    /* the meshes and the plants this place has */
    bool use[OB_N] = { [OB_BOYAR] = true, [OB_BOYAA] = true };
    for (int i = 0; i < w->nobj; i++) {
        if (w->obj[i].kind < OB_N) use[w->obj[i].kind] = true;
    }
    for (int k = 0; k < OB_N; k++) {
        for (int q = 0; q < 2 && use[k]; q++) {
            char s[24];
            snprintf(s, sizeof s, "m_%s_%d", OBN[k], k == OB_LANCHA ? q + 1 : q);
            if (!mesh_load(&w->mesh[k][q], s)) return false;
        }
    }
    bool us[WD_SPR] = { false };
    for (int i = 0; i < w->ntree; i++) {
        if (w->tree[i].kind < WD_SPR) us[w->tree[i].kind] = true;
    }
    for (int k = 0; k < WD_SPR; k++) {
        if (!us[k]) continue;
        char s[24];
        snprintf(s, sizeof s, "spr_%s", SPN[k]);
        const mj_pak_entry_t *e = mj_pak_find(s);
        if (!e) return false;
        wspr_t *p = &w->spr[k];
        p->tex = (const uint8_t *)mj_pak_load(e);
        if (!p->tex) return false;
        p->w = e->w;
        p->h = e->h;
        p->mw = (float)e->a / 64.0f;
        p->mh = (float)e->b / 64.0f;
    }
    return true;
}

void world_free(world_t *w)
{
    free(w->h);
    free(w->ci);
    free(w->tex);
    free(w->pal);
    free(w->tree);
    free(w->obj);
    free(w->col);
    free(w->path);
    free(w->buoy);
    free(w->shade);
    free(w->hm);
    free(w->cmax);
    free(w->box);
    free(w->lut);
    free(w->sprlut);
    free(w->sprpal);
    free(w->scr);
    for (int k = 0; k < OB_N; k++) {
        mesh_free(&w->mesh[k][0]);
        mesh_free(&w->mesh[k][1]);
    }
    for (int k = 0; k < WD_SPR; k++) free((void *)w->spr[k].tex);
    memset(w, 0, sizeof *w);
}

/* ---- the light ---- */

void world_light(world_t *w, const mj_light_t *l)
{
    /* the sun on each vertex, with the hills' own shadows: a walk towards it */
    float cel = cosf(l->sun_el), sel = sinf(l->sun_el);
    float dx = sinf(l->sun_az), dz = cosf(l->sun_az);
    float rise = sel / (cel + 1e-3f) * WD_CELL * 16.0f;            /* 1/16 m a cell */
    for (int z = 0; z < SIDE; z++) {
        for (int x = 0; x < SIDE; x++) {
            int i = z * SIDE + x;
            int h = w->h[i];
            if (h < -48) {
                w->shade[i] = 90;
                continue;
            }
            int x0 = x > 0 ? i - 1 : i, x1 = x < SIDE - 1 ? i + 1 : i, z0 = z > 0 ? i - SIDE : i, z1 = z < SIDE - 1 ? i + SIDE : i;
            float gx = (float)(w->h[x1] - w->h[x0]) * (1.0f / 128.0f), gz = (float)(w->h[z1] - w->h[z0]) * (1.0f / 128.0f);
            float in = mj_rsqrt(1.0f + gx * gx + gz * gz);
            float nl = (l->sun.y - gx * l->sun.x - gz * l->sun.z) * in;
            float lit = 1.0f;
            if (nl > 0) {
                float hh = (float)h + 10.0f, px = (float)x + 0.5f, pz = (float)z + 0.5f;
                for (int k = 1; k < 40; k++) {
                    px += dx;
                    pz += dz;
                    hh += rise;
                    if (hh > 2400.0f) break;
                    int ix = (int)px, iz = (int)pz;
                    if (px < 0 || pz < 0 || ix >= SIDE || iz >= SIDE) break;
                    float o = (float)w->h[iz * SIDE + ix] - hh;
                    if (o > 0) {
                        lit = mj_min(lit, 1.0f - o * (1.0f / 24.0f));
                        if (lit <= 0) {
                            lit = 0;
                            break;
                        }
                    }
                }
            } else {
                nl = 0;
            }
            /* hollows see less sky */
            float curv = ((float)(w->h[x0] + w->h[x1] + w->h[z0] + w->h[z1]) * 0.25f - (float)h) * (1.0f / 40.0f);
            float am = 0.20f + 0.15f * in - mj_clamp(curv, -0.05f, 0.10f);
            float s = am + 0.66f * nl * lit;
            w->shade[i] = (uint8_t)(int)(mj_clamp(s, 0, 1) * 254.0f);
        }
    }
    for (int fg = 0; fg < WD_FOG; fg++) {
        float ft = (float)fg / (float)WD_FOG;
        for (int r = 0; r < 16; r++) {
            float t = (float)r / 15.0f * 1.08f;
            rgbf li = rgb_add(rgb_scale(l->amb_c, mj_min(t * 2.1f + 0.10f, 1.0f) * 0.78f), rgb_scale(l->sun_c, mj_smooth(0.30f, 1.0f, t) * 0.82f));
            uint16_t *o = w->lut + (fg * 16 + r) * 256;
            for (int i = 0; i < 256; i++) {
                rgbf c = rgb_make((float)w->pal[i * 3] / 255.0f, (float)w->pal[i * 3 + 1] / 255.0f, (float)w->pal[i * 3 + 2] / 255.0f);
                o[i] = rgb_pack(rgb_mix(rgb_mul(c, li), l->fog_c, ft));
            }
        }
    }
    /* the plants came lit from their left by a white sun */
    float hi = mj_clamp(l->sun.y * 2.0f, 0.35f, 1.0f);
    rgbf tl = rgb_add(rgb_scale(l->amb_c, 0.50f), rgb_scale(l->sun_c, 0.62f * hi));
    for (int fg = 0; fg < WD_SFOG; fg++) {
        for (int i = 0; i < 256; i++) {
            rgbf c = rgb_make((float)w->sprpal[i * 3] / 255.0f, (float)w->sprpal[i * 3 + 1] / 255.0f, (float)w->sprpal[i * 3 + 2] / 255.0f);
            w->sprlut[fg * 256 + i] = rgb_pack(rgb_mix(rgb_mul(rgb_scale(c, 1.12f), tl), l->fog_c, (float)fg / (float)WD_SFOG));
        }
    }
}

void world_to_sea(const world_t *w, sea_t *s)
{
    s->hm = w->hm;
    s->hm_n = WD_N;
    s->hm_cell = WD_CELL;
    s->hm_org = WD_ORG;
}

float world_height(const world_t *w, float x, float z)
{
    x = (x - WD_ORG) * (1.0f / WD_CELL);
    z = (z - WD_ORG) * (1.0f / WD_CELL);
    if (x < 0 || z < 0 || x >= (float)WD_N || z >= (float)WD_N) return -20.0f;
    int ix = (int)x, iz = (int)z;
    float fx = x - (float)ix, fz = z - (float)iz;
    const int16_t *p = w->h + iz * SIDE + ix;
    float a = (float)p[0] + (float)(p[1] - p[0]) * fx, b = (float)p[SIDE] + (float)(p[SIDE + 1] - p[SIDE]) * fx;
    return (a + (b - a) * fz) * (1.0f / 16.0f);
}

/* ---- the things ---- */

void world_obj_at(const world_t *w, const sea_t *s, const wobj_t *o, v3 *pos, m3 *rot)
{
    float x = (float)o->x * (1.0f / 16.0f), z = (float)o->z * (1.0f / 16.0f), y = (float)o->y * (1.0f / 16.0f);
    float yaw = (float)o->yaw * (1.0f / 8192.0f), pitch = 0, roll = 0;
    if (w->reverse && o->kind == OB_RAMP) yaw += MJ_PI;
    if (o->flags & OF_PATH) {
        float r = (float)o->rad * (1.0f / 16.0f), v = (float)o->speed * 0.01f;
        float a = w->t * v / r + yaw;
        /* wound back to one turn: sinf() of a large angle loses its feet */
        a -= (float)mj_floor(a * (1.0f / (2 * MJ_PI))) * (2 * MJ_PI);
        x += sinf(a) * r;
        z += cosf(a) * r;
        yaw = a + MJ_PI / 2;
        if (o->kind == OB_GULL) roll = 0.45f;
        else pitch = v > 7.0f ? 0.07f : 0.01f;
    }
    if (o->flags & OF_FLOAT) {
        float sx, sz;
        float k = o->kind == OB_CARGUERO ? 0.1f : (o->kind == OB_ICE1 || o->kind == OB_ICE2 ? 0.45f : (o->kind == OB_ARCH ? 0.3f : 0.85f));
        y += sea_height(s, x, z, &sx, &sz) * k;
        float sy = sinf(yaw), cy = cosf(yaw);
        pitch += (sx * sy + sz * cy) * k * 0.6f;
        roll -= (sx * cy - sz * sy) * k * 0.6f;
    }
    *pos = v3_make(x, y, z);
    *rot = m3_euler(yaw, pitch, roll);
}

/* ---- the land ---- */

typedef struct { float x, y, z; float s, u, v; } cv_t;

static void clip_tri(ras_frame_t *f, const mj_cam_t *cam, const float *scr, const rv_t *rv, int first, const int id[3], int st)
{
    cv_t in[3], out[4];
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const float *p = scr + id[i] * 3;
        const rv_t *q = &rv[first + id[i]];
        in[i] = (cv_t){ p[0], p[1], p[2], q->s, q->u, q->v };
    }
    for (int i = 0; i < 3; i++) {
        const cv_t *a = &in[i], *b = &in[(i + 1) % 3];
        if (a->z >= WNEAR) out[n++] = *a;
        if ((a->z >= WNEAR) != (b->z >= WNEAR)) {
            float t = (WNEAR - a->z) / (b->z - a->z);
            cv_t *o = &out[n++];
            o->x = a->x + (b->x - a->x) * t;
            o->y = a->y + (b->y - a->y) * t;
            o->z = WNEAR + 0.0005f;
            o->s = a->s + (b->s - a->s) * t;
            o->u = a->u + (b->u - a->u) * t;
            o->v = a->v + (b->v - a->v) * t;
        }
    }
    if (n < 3) return;
    int k = ras_vert(f, n);
    if (k < 0) return;
    for (int i = 0; i < n; i++) {
        rv_t *o = &f->v[k + i];
        cam_screen(cam, out[i].x, out[i].y, out[i].z, o);
        o->s = (uint16_t)(int)out[i].s;
        o->u = (int16_t)(int)out[i].u;
        o->v = (int16_t)(int)out[i].v;
    }
    ras_tri(f, RC_SOLID, k, k + 1, k + 2, st);
    if (n == 4) ras_tri(f, RC_SOLID, k, k + 2, k + 3, st);
}

typedef struct { uint8_t c, step; int16_t d; } sqv_t;              /* a square in view */

static void draw_square(world_t *w, ras_frame_t *f, const mj_light_t *l, const mj_cam_t *cam, int c, const uint8_t *steps)
{
    int step = steps[c], cx = c & 15, cz = c >> 4, n = SQ / step;
    const uint8_t *bb = w->box[c];
    int i0 = bb[0] / step, j0 = bb[1] / step, i1 = bb[2] / step, j1 = bb[3] / step, wd = i1 - i0 + 1;
    if (i1 <= i0) return;
    int first = ras_vert(f, wd * (j1 - j0 + 1));
    if (first < 0) return;
    /* a coarser neighbour: the edge follows its line */
    int sl = cx > 0 && steps[c - 1] > step ? steps[c - 1] : 0, sr = cx < 15 && steps[c + 1] > step ? steps[c + 1] : 0;
    int sd = cz > 0 && steps[c - 16] > step ? steps[c - 16] : 0, su = cz < 15 && steps[c + 16] > step ? steps[c + 16] : 0;
    float ox = WD_ORG + (float)cx * SQM - cam->pos.x, oz = WD_ORG + (float)cz * SQM - cam->pos.z;
    const m3 *m = &cam->m;
    float bx = m->r.x * ox + m->r.z * oz - m->r.y * cam->pos.y, by = m->u.x * ox + m->u.z * oz - m->u.y * cam->pos.y,
          bz = m->f.x * ox + m->f.z * oz - m->f.y * cam->pos.y;
    const float k = 1.0f / 16.0f;
    float hx = m->r.y * k, hy = m->u.y * k, hz = m->f.y * k;
    /* the texture: by its size, and the size by the step */
    int e = w->ci[c], big = e >> 14, lv = step == 1 ? 0 : (step == 2 ? 1 : (step == 4 ? 2 : 3));
    if (lv < big) lv = big;
    const uint8_t *tex = w->tex + (size_t)(e & 0x3FFF) * 256;
    for (int q = big; q < lv; q++) tex += (size_t)(128 >> q) * (size_t)(128 >> q);
    int size = 128 >> lv, sh = 7 - lv;
    float du = (float)(size * 16 - 10) / (float)n;
    const int16_t *H = w->h + (cz * SQ) * SIDE + cx * SQ;
    const uint8_t *S = w->shade + (cz * SQ) * SIDE + cx * SQ;
    float *scr = w->scr;
    rv_t *o = &f->v[first];
    for (int j = j0; j <= j1; j++) {
        int zz = j * step;
        float zm = (float)zz * WD_CELL;
        for (int i = i0; i <= i1; i++, o++, scr += 3) {
            int xx = i * step;
            int h = H[zz * SIDE + xx];
            int st = i == 0 ? sl : (i == n ? sr : 0), su2 = j == 0 ? sd : (j == n ? su : 0);
            if (st && (zz & (st - 1))) {
                int a = zz & ~(st - 1), t = zz - a;
                int h0 = H[a * SIDE + xx], h1 = H[(a + st) * SIDE + xx];
                h = h0 + (h1 - h0) * t / st;
            } else if (su2 && (xx & (su2 - 1))) {
                int a = xx & ~(su2 - 1), t = xx - a;
                int h0 = H[zz * SIDE + a], h1 = H[zz * SIDE + a + su2];
                h = h0 + (h1 - h0) * t / su2;
            }
            float hh = (float)h, xm = (float)xx * WD_CELL;
            float vx = bx + m->r.x * xm + m->r.z * zm + hx * hh;
            float vy = by + m->u.x * xm + m->u.z * zm + hy * hh;
            float vz = bz + m->f.x * xm + m->f.z * zm + hz * hh;
            scr[0] = vx;
            scr[1] = vy;
            scr[2] = vz;
            cam_screen(cam, vx, vy, vz, o);
            if (vz < WNEAR) o->clip = CL_NEAR;
            o->s = (uint16_t)(S[zz * SIDE + xx] * 15);
            o->u = (int16_t)(int)(5.0f + (float)i * du);
            o->v = (int16_t)(int)(5.0f + (float)j * du);
            o->pad = h > OVER ? 1 : 0;
        }
    }
    int16_t sid[WD_FOG];
    memset(sid, 0xFF, sizeof sid);
    rs_t st;
    memset(&st, 0, sizeof st);
    st.kind = RK_TEX;
    st.ush = st.vsh = (uint8_t)sh;
    st.tex = tex;
    float ifog = 1.0f / l->fog_far;
    const rv_t *v = f->v;
    for (int j = j0; j < j1; j++) {
        for (int i = i0; i < i1; i++) {
            int a = (j - j0) * wd + i - i0, b = a + 1, d = a + wd, g = d + 1;
            const rv_t *A = &v[first + a], *B = &v[first + b], *D = &v[first + d], *G = &v[first + g];
            if (!(A->pad | B->pad | D->pad | G->pad)) continue;
            if (A->clip & B->clip & D->clip & G->clip) continue;
            float z = w->scr[a * 3 + 2];
            float q = z * ifog;
            q *= q;
            /* 1 - exp(-0.69 q^2), near enough and without the call */
            float fo = q * 0.69f / (1.0f + q * 0.69f * (0.62f + 0.14f * q));
            int fg = (int)((fo > 1.0f ? 1.0f : fo) * WD_FOG + (((i ^ j) & 1) ? 0.62f : 0.38f));
            if (fg > WD_FOG - 1) fg = WD_FOG - 1;
            if (fg < 0) fg = 0;
            if (sid[fg] < 0) {
                st.lut = w->lut + fg * 16 * 256;
                st.flags = step == 1 ? RF_SOFT : 0;
                sid[fg] = (int16_t)ras_state(f, &st);
            }
            int s = sid[fg];
            /* the diagonal along the smaller step of height */
            int t0[3], t1[3];
            if (((i + j) & 1) == 0) {
                t0[0] = a, t0[1] = b, t0[2] = g;
                t1[0] = a, t1[1] = g, t1[2] = d;
            } else {
                t0[0] = a, t0[1] = b, t0[2] = d;
                t1[0] = b, t1[1] = g, t1[2] = d;
            }
            for (int k2 = 0; k2 < 2; k2++) {
                const int *t = k2 ? t1 : t0;
                int cl = v[first + t[0]].clip | v[first + t[1]].clip | v[first + t[2]].clip;
                if (cl & CL_NEAR) clip_tri(f, cam, w->scr, v, first, t, s);
                else ras_tri(f, RC_SOLID, first + t[0], first + t[1], first + t[2], s);
            }
        }
    }
}

/* how high the land stands along the view, for the water's mirror */
static void silhouette(world_t *w, const mj_cam_t *cam, const sqv_t *v, int n)
{
    float sy = sinf(cam->yaw), cy = cosf(cam->yaw);
    for (int i = 0; i < SEA_SIL; i++) {
        w->sil.tan_h[i] = 0;
        w->sil.dist[i] = 1e6f;
    }
    for (int k = 0; k < n; k++) {
        int c = v[k].c;
        if (w->cmax[c] < 24) continue;
        int st = v[k].step <= 2 ? 4 : 8;
        const int16_t *H = w->h + (c >> 4) * SQ * SIDE + (c & 15) * SQ;
        float ox = WD_ORG + (float)(c & 15) * SQM - cam->pos.x, oz = WD_ORG + (float)(c >> 4) * SQM - cam->pos.z;
        for (int j = 0; j <= SQ; j += st) {
            for (int i = 0; i <= SQ; i += st) {
                int h = H[j * SIDE + i];
                if (h < 12) continue;
                float dx = ox + (float)i * WD_CELL, dz = oz + (float)j * WD_CELL;
                float fw = dx * sy + dz * cy, la = dx * cy - dz * sy;
                if (fw < 6.0f) continue;
                float iz = mj_rcp(fw);
                float col = (la * iz * (0.5f / 0.86f) + 0.5f) * (SEA_SIL - 1);
                float wide = (float)st * WD_CELL * iz * (0.55f * (SEA_SIL - 1) / 0.86f);
                int a = (int)(col - wide + 1.0f), b = (int)(col + wide);
                if (a < 0) a = 0;
                if (b > SEA_SIL - 1) b = SEA_SIL - 1;
                float th = (float)h * (1.0f / 16.0f) * iz;
                for (int q = a; q <= b; q++) {
                    if (th > w->sil.tan_h[q]) w->sil.tan_h[q] = th;
                    if (fw < w->sil.dist[q]) w->sil.dist[q] = fw;
                }
            }
        }
    }
}

static void draw_trees(world_t *w, ras_frame_t *f, const mj_light_t *l, const mj_cam_t *cam, const sqv_t *v, int n, float cut)
{
    float t = tanf(cam->roll);
    int32_t shear = (int32_t)(t * mj_rcp(cam->ky) * 65536.0f);
    if (shear < 800 && shear > -800) shear = 0;
    rsp_t s;
    memset(&s, 0, sizeof s);
    s.shear = shear;
    for (int k = 0; k < n; k++) {
        int c = v[k].c;
        if (v[k].d > (int)(620.0f * cut)) continue;
        /* far away, half of them; the wood's own texture fills in */
        int skip = v[k].d > (int)(330.0f * cut) ? 1 : 0;
        for (int i = w->tfirst[c]; i < w->tfirst[c + 1]; i++) {
            if (skip && (i & 1)) continue;
            const wtree_t *q = &w->tree[i];
            v3 d = v3_make((float)q->x * (1.0f / 16.0f) - cam->pos.x, (float)q->y * (1.0f / 16.0f) - cam->pos.y, (float)q->z * (1.0f / 16.0f) - cam->pos.z);
            float z = v3_dot(cam->m.f, d);
            if (z < 1.5f) continue;
            float x = v3_dot(cam->m.r, d);
            if (x > z * 0.72f + 6.0f || x < -z * 0.72f - 6.0f) continue;
            float y = v3_dot(cam->m.u, d);
            const wspr_t *p = &w->spr[q->kind];
            float iz = mj_rcp(z), kk = cam->f * iz, sz = (float)q->size * (1.0f / 64.0f);
            float ph = p->mh * sz * kk, pw = p->mw * sz * kk;
            if (ph < 2.0f || ph > 1500.0f) continue;
            float sx = cam->cx + x * kk, sy = cam->cy - y * kk;
            if (sy < -20.0f || sy - ph > (float)MJ_H + 20.0f) continue;
            s.x0 = (int16_t)(int)(sx - pw * 0.5f);
            s.x1 = (int16_t)(s.x0 + (int)(pw + 0.7f));
            s.y1 = (int16_t)(int)(sy * cam->ky + 0.5f);
            s.y0 = (int16_t)(s.y1 - (int)(ph * cam->ky + 0.7f));
            if (s.x1 <= s.x0) s.x1 = (int16_t)(s.x0 + 1);
            s.z = (uint16_t)(int)(RAS_ZK * iz);
            int m = ph > (float)p->h * 0.62f ? 0 : (ph > (float)p->h * 0.31f ? 1 : 2);
            s.tex = p->tex;
            for (int g = 0; g < m; g++) s.tex += (p->w >> g) * (p->h >> g);
            s.tw = (uint16_t)(p->w >> m);
            s.th = (uint16_t)(p->h >> m);
            s.kind = (i & 2) ? SK_KEYFLIP : SK_KEY;
            s.lut = w->sprlut + fog_level(l, z) * 256;
            ras_sprite(f, RC_SPRITE, &s);
        }
    }
}

#define OBJ_SEEN 72

void world_draw(world_t *w, ras_frame_t *f, stcache_t *sc, const mats_t *mats, const mj_light_t *l, const sea_t *s, const mj_cam_t *cam, float cut, int keep)
{
    /* the skis and the sea come after: their room is kept */
    f->vcap = RAS_MAXV - keep;
    /* which squares are in view, and how fine each one is */
    uint8_t steps[256];
    sqv_t v[256];
    int n = 0;
    float sy = sinf(cam->yaw), cy = cosf(cam->yaw);
    float ic = 1.0f / cut;
    for (int c = 0; c < 256; c++) {
        steps[c] = 0;
        if (w->ci[c] == 0xFFFF) continue;
        float dx = WD_ORG + ((float)(c & 15) + 0.5f) * SQM - cam->pos.x, dz = WD_ORG + ((float)(c >> 4) + 0.5f) * SQM - cam->pos.z;
        float d2 = dx * dx + dz * dz;
        float d = d2 * mj_rsqrt(d2 + 1.0f) - 40.0f;
        if (d < 0) d = 0;
        d *= ic;
        steps[c] = d < 38.0f ? 1 : (d < 120.0f ? 2 : (d < 330.0f ? 4 : 8));
        float fw = dx * sy + dz * cy, la = dx * cy - dz * sy;
        if (fw < -46.0f) continue;
        if (mj_abs(la) > (fw > 0 ? fw : 0) * 0.66f + 56.0f) continue;
        if (w->box[c][2] == 0) continue;
        /* a small far island behind the fog */
        if (d > l->fog_far * 3.2f) continue;
        /* insertion by distance, the farthest first */
        int di = (int)(d + 0.5f), i = n++;
        while (i > 0 && v[i - 1].d < di) {
            v[i] = v[i - 1];
            i--;
        }
        v[i] = (sqv_t){ (uint8_t)c, steps[c], (int16_t)di };
    }
    for (int i = 0; i < n; i++) draw_square(w, f, l, cam, v[i].c, steps);
    silhouette(w, cam, v, n);
    mj_lap(PF_LAND);
    draw_trees(w, f, l, cam, v, n, cut);
    mj_lap(PF_TREES);

    /* what is in view, the largest on the screen first: when there is no room
     * for all of it, what goes is the smallest */
    struct { uint8_t i; float px; } o[OBJ_SEEN];
    int no = 0, need = 0;
    for (int i = 0; i < w->nobj && i < 256; i++) {
        const wobj_t *q = &w->obj[i];
        float dx = (float)q->x * (1.0f / 16.0f) - cam->pos.x, dz = (float)q->z * (1.0f / 16.0f) - cam->pos.z;
        float fw = dx * sy + dz * cy, la = dx * cy - dz * sy;
        float r = (float)q->rad * (1.0f / 16.0f) + 40.0f;
        if (fw < -r || mj_abs(la) > (fw > 0 ? fw : 0) * 0.62f + r) continue;
        float px = cam->f * w->mesh[q->kind][0].radius * (float)q->size * (1.0f / 64.0f) * mj_rcp(fw > 1 ? fw : 1) * cut;
        if (px < 5.0f || (no == OBJ_SEEN && px <= o[no - 1].px)) continue;
        int k = no < OBJ_SEEN ? no++ : no - 1;
        while (k > 0 && o[k - 1].px < px) {
            o[k] = o[k - 1];
            k--;
        }
        o[k].i = (uint8_t)i;
        o[k].px = px;
    }
    for (int k = 0; k < no; k++) need += w->mesh[w->obj[o[k].i].kind][1].nv;
    int spare = f->vcap - f->nv - need;

    draw_t d;
    memset(&d, 0, sizeof d);
    d.racer = -1;
    d.dim = 1;
    for (int k = 0; k < no; k++) {
        int i = o[k].i;
        const wobj_t *q = &w->obj[i];
        const mesh_t *m = w->mesh[q->kind];
        d.scale = (float)q->size * (1.0f / 64.0f);
        world_obj_at(w, s, q, &d.pos, &d.rot);
        if (!mesh_seen(&m[0], cam, d.pos, d.scale)) {
            spare += m[1].nv;
            continue;
        }
        bool fine = o[k].px > 140.0f && m[0].nv - m[1].nv <= spare;
        if (fine) spare -= m[0].nv - m[1].nv;
        if (!fine && f->nv + m[1].nv > f->vcap) continue;       /* the small ones after it may fit */
        d.mesh = &m[fine ? 0 : 1];
        d.flap = 0;
        if (q->kind == OB_GULL) {
            float a = w->t * 7.0f + (float)i;
            a -= (float)mj_floor(a * (1.0f / (2 * MJ_PI))) * (2 * MJ_PI);
            d.flap = sinf(a) * 0.55f * mj_smooth(-0.2f, 0.5f, sinf(a * 0.143f + (float)i));
        }
        mesh_draw(f, sc, mats, l, cam, &d);
    }
    f->vcap = RAS_MAXV;
}
