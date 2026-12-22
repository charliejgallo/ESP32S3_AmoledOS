/*
 * MAREJADA - spray (see mj_fx.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_fx.h"

bool fx_init(fx_t *f)
{
    memset(f, 0, sizeof *f);
    f->rng = 77;
    f->p = (fxp_t *)mj_malloc(sizeof(fxp_t) * FX_MAX);
    f->tex = (uint8_t *)mj_malloc(4 * FX_TEX * FX_TEX);
    float *a = (float *)mj_malloc(FX_TEX * FX_TEX * sizeof(float));
    if (!f->p || !f->tex || !a) {
        free(a);
        fx_free(f);
        return false;
    }
    /* each puff: a handful of soft drops gathered around the middle */
    for (int k = 0; k < 4; k++) {
        memset(a, 0, FX_TEX * FX_TEX * sizeof(float));
        for (int d = 0; d < 46; d++) {
            float q = mj_frnd(&f->rng) * 2 * MJ_PI, r = mj_frnd(&f->rng);
            r = r * r * 0.86f + 0.04f;
            float cx = 16.0f + cosf(q) * r * 14.5f, cy = 16.0f + sinf(q) * r * 14.5f;
            float s = d < 12 ? 3.0f + mj_frnd(&f->rng) * 3.6f : 0.6f + mj_frnd(&f->rng) * 1.1f;
            float w = d < 12 ? 0.30f : 0.95f;
            for (int y = 0; y < FX_TEX; y++) {
                for (int x = 0; x < FX_TEX; x++) {
                    float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy, e = 1.0f - (dx * dx + dy * dy) / (s * s);
                    if (e > 0) a[y * FX_TEX + x] += e * w;
                }
            }
        }
        for (int i = 0; i < FX_TEX * FX_TEX; i++) f->tex[k * FX_TEX * FX_TEX + i] = (uint8_t)(int)(mj_clamp(a[i], 0, 1) * 255.0f);
    }
    free(a);
    return true;
}

void fx_free(fx_t *f)
{
    free(f->p);
    free(f->tex);
    memset(f, 0, sizeof *f);
}

void fx_light(fx_t *f, const mj_light_t *l)
{
    f->col[0] = rgb_pack(rgb_add(rgb_scale(l->sun_c, 0.62f), rgb_scale(l->amb_c, 0.55f)));
    f->col[1] = rgb_pack(rgb_add(rgb_scale(l->sun_c, 0.32f), rgb_scale(l->amb_c, 0.60f)));
}

void fx_clear(fx_t *f)
{
    f->n = 0;
    f->lens = 0;
    memset(f->acc, 0, sizeof f->acc);
}

static void emit(fx_t *f, v3 p, v3 v, float jit, float life, float r0, float r1, int alpha, int kind)
{
    if (f->n >= FX_MAX) return;
    fxp_t *q = &f->p[f->n++];
    q->x = p.x;
    q->y = p.y;
    q->z = p.z;
    q->vx = v.x + (mj_frnd(&f->rng) - 0.5f) * jit;
    q->vy = v.y + (mj_frnd(&f->rng) - 0.5f) * jit * 0.8f;
    q->vz = v.z + (mj_frnd(&f->rng) - 0.5f) * jit;
    q->life = q->span = life * (0.7f + 0.6f * mj_frnd(&f->rng));
    q->r0 = r0;
    q->r1 = r1;
    q->alpha = (uint8_t)alpha;
    q->tex = (uint8_t)(mj_rnd(&f->rng) & 3);
    q->kind = (uint8_t)kind;
}

void fx_step(fx_t *f, const game_t *g, float dt, float amount)
{
    for (int i = 0; i < f->n;) {
        fxp_t *q = &f->p[i];
        q->life -= dt;
        if (q->life <= 0) {
            *q = f->p[--f->n];
            continue;
        }
        q->vy -= 8.5f * dt;
        float k = 1.0f - 1.1f * dt;
        q->vx *= k;
        q->vz *= k;
        q->x += q->vx * dt;
        q->y += q->vy * dt;
        q->z += q->vz * dt;
        i++;
    }
    f->lens = mj_max(f->lens - dt * 0.7f, 0);
    const racer_t *m = &g->r[g->me];
    for (int i = 0; i < g->n; i++) {
        const racer_t *r = &g->r[i];
        if (!r->on) continue;
        float dx = r->pos.x - m->pos.x, dz = r->pos.z - m->pos.z, d2 = dx * dx + dz * dz;
        if (d2 > 90.0f * 90.0f) continue;
        bool near = d2 < 25.0f * 25.0f;
        v3 fw = v3_make(sinf(r->yaw), 0, cosf(r->yaw)), rt = v3_make(fw.z, 0, -fw.x);
        const craft_t *c = &g_craft[r->craft];
        float big = c->half / 0.65f;
        if (r->splash > 2.0f) {
            int n = (int)(mj_min(r->splash * 2.2f, 20.0f) * amount * (near ? 1.0f : 0.4f));
            for (int k = 0; k < n; k++) {
                float a = (float)k * 2.399f, s = 1.8f + r->splash * 0.35f;
                v3 o = v3_add(v3_mul(fw, cosf(a) * c->bow * 0.7f), v3_mul(rt, sinf(a) * c->half));
                emit(f, v3_add(r->pos, o), v3_add(v3_mul(r->vel, 0.55f), v3_make((rt.x * sinf(a) + fw.x * cosf(a)) * s, 1.6f + r->splash * 0.36f, (rt.z * sinf(a) + fw.z * cosf(a)) * s)), 1.6f, 0.75f, 0.25f * big,
                     1.15f * big, 210, 0);
            }
            if (i == g->me && r->splash > 5.5f) f->lens = 1.0f;
        }
        float v = mj_abs(r->speed);
        if (r->wet <= 0 || v < 3.0f) continue;
        /* a puff every so many metres run, not every so many frames */
        f->acc[i] += v * dt * (near ? 1.75f : 0.6f) * amount;
        int n = (int)f->acc[i];
        f->acc[i] -= (float)n;
        if (n > 9) n = 9;
        float v01 = mj_min(v / 24.0f, 1.2f);
        for (int k = 0; k < n; k++) {
            float back = v * dt * mj_frnd(&f->rng);
            if (k % 3 != 0) {
                /* the sheets the hull opens to each side, by the bow */
                float s = (mj_rnd(&f->rng) & 1) ? 1.0f : -1.0f;
                float hard = 1.0f + mj_max(-r->steer * s, 0) * 0.3f + mj_max(r->steer * s, 0) * 1.1f + mj_abs(r->slip) * 0.10f;
                v3 p = v3_add(r->pos, v3_add(v3_mul(fw, c->bow * (0.15f - 0.5f * mj_frnd(&f->rng)) - back), v3_mul(rt, s * c->half * 0.95f)));
                p.y = r->wy + 0.05f;
                v3 q = v3_add(v3_mul(fw, v * 0.42f), v3_mul(rt, s * (1.5f + 2.2f * v01) * hard));
                q.y = (1.0f + 1.5f * v01) * hard;
                emit(f, p, q, 1.0f, 0.50f, 0.14f * big, 0.66f * big * mj_min(hard, 1.6f), (int)(165.0f + 70.0f * v01), 0);
            } else {
                /* the jet at the stern */
                v3 p = v3_sub(r->pos, v3_mul(fw, c->bow * 0.98f + back));
                p.y = r->wy + 0.08f;
                v3 q = v3_mul(fw, v * 0.30f);
                q.y = 1.4f + 2.9f * v01 * r->gas + (r->boosting ? 1.2f : 0);
                emit(f, p, q, 0.9f, 0.62f, 0.18f * big, (r->boosting ? 1.15f : 0.85f) * big, 235, 0);
            }
        }
    }
}

void fx_draw(const fx_t *f, ras_frame_t *fr, const mj_cam_t *cam)
{
    rsp_t s;
    memset(&s, 0, sizeof s);
    s.kind = SK_PUFF;
    s.tw = s.th = FX_TEX;
    for (int i = 0; i < f->n; i++) {
        const fxp_t *q = &f->p[i];
        v3 d = v3_make(q->x - cam->pos.x, q->y - cam->pos.y, q->z - cam->pos.z);
        float z = v3_dot(cam->m.f, d);
        if (z < 1.1f) continue;
        float t = 1.0f - q->life / q->span;
        float iz = mj_rcp(z), k = cam->f * iz;
        float r = (q->r0 + (q->r1 - q->r0) * t) * k;
        if (r < 0.8f) continue;
        if (r > 40.0f) r = 40.0f;                           /* by the lens: a texel would be a brick */
        float x = cam->cx + v3_dot(cam->m.r, d) * k, y = cam->cy - v3_dot(cam->m.u, d) * k;
        if (x < -90 || x > MJ_W + 90 || y < -90 || y > MJ_H + 90) continue;
        s.x0 = (int16_t)(int)(x - r);
        s.x1 = (int16_t)(int)(x + r + 1.0f);
        s.y0 = (int16_t)(int)((y - r) * cam->ky);
        s.y1 = (int16_t)(int)((y + r) * cam->ky + 1.0f);
        s.z = (uint16_t)(int)(RAS_ZK * mj_rcp(z > 1.6f ? z - 0.5f : z));
        float a = (float)q->alpha * (1.0f - t * t);
        if (z < 4.2f) a *= (z - 1.1f) * 0.32f;
        if (a < 9.0f) continue;
        s.alpha = (uint8_t)(int)a;
        s.tex = f->tex + (size_t)q->tex * FX_TEX * FX_TEX;
        s.lut = &f->col[t > 0.55f ? 1 : 0];
        ras_sprite(fr, RC_FX, &s);
    }
}
