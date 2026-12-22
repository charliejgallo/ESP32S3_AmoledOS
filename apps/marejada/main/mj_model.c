/*
 * MAREJADA - meshes (see mj_model.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_model.h"
#include "mj_pak.h"

bool mesh_load(mesh_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    const mj_pak_entry_t *e = mj_pak_find(name);
    if (!e) return false;
    m->blob = (uint8_t *)mj_pak_load(e);
    if (!m->blob) return false;
    m->nv = e->w;
    m->nt = e->h;
    m->npose = e->a;
    m->unit = 1.0f / (float)e->b;
    m->radius = (float)e->extra / 16.0f;
    m->v = (const mv_t *)(const void *)m->blob;
    m->t = (const mt_t *)(const void *)(m->blob + sizeof(mv_t) * (size_t)m->nv);
    m->pose = (const int8_t *)(m->blob + sizeof(mv_t) * (size_t)m->nv + sizeof(mt_t) * (size_t)m->nt);
    return true;
}

void mesh_free(mesh_t *m)
{
    free(m->blob);
    memset(m, 0, sizeof *m);
}

bool mats_load(mats_t *m)
{
    memset(m, 0, sizeof *m);
    const mj_pak_entry_t *e = mj_pak_find("mats");
    uint8_t *p = (uint8_t *)mj_pak_load(e);
    m->lut = (uint16_t *)mj_malloc(MAT_N * MAT_FOG * 32 * 2);
    if (!p || !m->lut) {
        free(p);
        mats_free(m);
        return false;
    }
    m->n = e->w < MAT_N ? e->w : MAT_N;
    for (int i = 0; i < m->n; i++) {
        m->col[i] = rgb_make((float)p[i * 4] / 255.0f, (float)p[i * 4 + 1] / 255.0f, (float)p[i * 4 + 2] / 255.0f);
        m->shine[i] = p[i * 4 + 3];
    }
    free(p);
    return true;
}

void mats_free(mats_t *m)
{
    free(m->lut);
    memset(m, 0, sizeof *m);
}

/* light 0..24 goes from the occluded shade to full sun; 24..31 is the
 * highlight, as white as the material shines */
static void ramp(uint16_t *out, rgbf c, int shine, const mj_light_t *l)
{
    for (int fg = 0; fg < MAT_FOG; fg++) {
        float ft = (float)fg / (float)MAT_FOG;
        for (int i = 0; i < 32; i++) {
            float t = (float)i / 24.0f;
            float am = mj_min(t * 2.1f + 0.10f, 1.0f), su = mj_smooth(0.36f, 1.0f, t);
            rgbf li = rgb_add(rgb_scale(l->amb_c, am * 0.78f), rgb_scale(l->sun_c, su * 0.72f));
            rgbf o = rgb_mul(c, li);
            if (i > 24) {
                float h = (float)(i - 24) / 7.0f * (float)shine / 255.0f;
                o = rgb_mix(o, l->sun_c, h * h * 0.4f + h * 0.55f);
            }
            out[fg * 32 + i] = rgb_pack(rgb_mix(o, l->fog_c, ft));
        }
    }
}

void mats_light(mats_t *m, const mj_light_t *l)
{
    for (int i = 0; i < m->n; i++) ramp(m->lut + i * MAT_FOG * 32, m->col[i], m->shine[i], l);
}

void mats_own(uint16_t *out, const rgbf col[MAT_OWN], const uint8_t shine[MAT_OWN], const mj_light_t *l)
{
    for (int i = 0; i < MAT_OWN; i++) ramp(out + i * MAT_FOG * 32, col[i], shine[i], l);
}

void stcache_reset(stcache_t *c)
{
    memset(c, 0xFF, sizeof *c);
}

int fog_level(const mj_light_t *l, float dist)
{
    float q = dist / l->fog_far;
    float f = 1.0f - expf(-0.69f * q * q);
    int k = (int)(f * MAT_FOG + 0.5f);
    return k > MAT_FOG - 1 ? MAT_FOG - 1 : k;
}

bool mesh_seen(const mesh_t *m, const mj_cam_t *cam, v3 pos, float scale)
{
    v3 rel = v3_sub(pos, cam->pos);
    float zc = v3_dot(cam->m.f, rel), rad = m->radius * scale;
    if (zc < -rad) return false;
    float lim = (zc + rad) * (MJ_W * 0.5f / cam->f) + rad * 1.2f;
    if (mj_abs(v3_dot(cam->m.r, rel)) > lim) return false;
    return mj_abs(v3_dot(cam->m.u, rel)) <= (zc + rad) * (MJ_H * 0.54f / cam->f) + rad * 1.2f;
}

void mesh_draw(ras_frame_t *f, stcache_t *sc, const mats_t *mats, const mj_light_t *l, const mj_cam_t *cam, const draw_t *d)
{
    const mesh_t *m = d->mesh;
    if (!m || !m->blob) return;
    if (!mesh_seen(m, cam, d->pos, d->scale)) return;
    v3 rel = v3_sub(d->pos, cam->pos);
    float zc = v3_dot(cam->m.f, rel), xc = v3_dot(cam->m.r, rel), yc = v3_dot(cam->m.u, rel);
    int first = ras_vert(f, m->nv);
    if (first < 0) return;
    int fg = fog_level(l, zc > 0 ? zc : 0);

    /* body to view in one matrix */
    const m3 *R = &d->rot;
    float k = m->unit * d->scale;
    v3 a = v3_make(v3_dot(cam->m.r, R->r), v3_dot(cam->m.u, R->r), v3_dot(cam->m.f, R->r));
    v3 b = v3_make(v3_dot(cam->m.r, R->u), v3_dot(cam->m.u, R->u), v3_dot(cam->m.f, R->u));
    v3 c = v3_make(v3_dot(cam->m.r, R->f), v3_dot(cam->m.u, R->f), v3_dot(cam->m.f, R->f));
    /* the lights in the body's axes: a normal is then two products away */
    v3 sun = m3_inv(R, l->sun);
    v3 up = v3_make(R->r.y, R->u.y, R->f.y);
    v3 eye = m3_inv(R, v3_norm(v3_mul(rel, -1.0f)));
    v3 hv = v3_norm(v3_add(sun, eye));
    const float kn = 1.0f / 127.0f;
    float ks = 11.5f * d->dim * 256.0f * kn, ks0 = ks * 0.35f, ks1 = ks * (0.65f / 255.0f);
    up = v3_mul(up, 2.6f * kn);
    bool shine = zc < 16.0f;
    float cs = cosf(d->steer), ss = sinf(d->steer);
    int wl = (int)(mj_max(-d->lean, 0) * 256.0f), wr = (int)(mj_max(d->lean, 0) * 256.0f);
    int ws = (int)(d->stand * 256.0f), wt = (int)(d->tuck * 256.0f);
    bool posed = m->npose > 4 && (wl | wr | ws | wt);
    int posek = (int)(1.0f / m->unit + 0.5f);       /* units a metre: the deltas are 1/128 m, weights /256 */
    const int8_t *p1 = m->pose, *p2 = p1 + m->nv * 3, *p3 = p2 + m->nv * 3, *p4 = p3 + m->nv * 3;
    float pivot = 0.36f * mj_rcp(k);
    a = v3_mul(a, k);
    b = v3_mul(b, k);
    c = v3_mul(c, k);
    const mv_t *v = m->v;
    rv_t *o = &f->v[first];
    for (int i = 0; i < m->nv; i++, v++, o++) {
        float x = v->x, y = v->y, z = v->z;
        if (posed) {
            int j = i * 3;
            x += (float)((p1[j] * wl + p2[j] * wr + p3[j] * ws + p4[j] * wt) * posek) * (1.0f / 32768.0f);
            y += (float)((p1[j + 1] * wl + p2[j + 1] * wr + p3[j + 1] * ws + p4[j + 1] * wt) * posek) * (1.0f / 32768.0f);
            z += (float)((p1[j + 2] * wl + p2[j + 2] * wr + p3[j + 2] * ws + p4[j + 2] * wt) * posek) * (1.0f / 32768.0f);
        }
        /* the matrix has the scale in it; what turns is in metres / k */
        if (v->tag == 1) {
            float zz = z - pivot, xx = x;
            x = xx * cs + zz * ss;
            z = pivot - xx * ss + zz * cs;
        } else if (v->tag == 2) {
            y += d->flap * mj_abs(x);
        }
        cam_screen(cam, xc + a.x * x + b.x * y + c.x * z, yc + a.y * x + b.y * y + c.y * z, zc + a.z * x + b.z * y + c.z * z, o);
        float nx = v->nx, ny = v->ny, nz = v->nz;
        float nl = nx * sun.x + ny * sun.y + nz * sun.z;
        float nu = nx * up.x + ny * up.y + nz * up.z;
        float ao = v->ao, s = ao * (5.6f + nu) + 768.0f;
        if (nl > 0) {
            s += nl * (ks0 + ks1 * ao);
            float nh = shine ? (nx * hv.x + ny * hv.y + nz * hv.z) * kn : 0;
            if (nh > 0.8f) {
                nh *= nh;
                nh *= nh;
                nh *= nh;
                nh *= nh;
                s += nh * 1900.0f * d->dim;
            }
        }
        o->s = (uint16_t)(int)(s > 7936.0f ? 7936.0f : s);
    }
    const mt_t *t = m->t;
    rs_t st;
    memset(&st, 0, sizeof st);
    st.kind = RK_SHADE;
    for (int i = 0; i < m->nt; i++, t++) {
        int mt = t->mat;
        int16_t *slot = (mt < MAT_OWN && d->racer >= 0) ? &sc->own[d->racer][fg][mt] : &sc->std[fg][mt];
        if (*slot < 0) {
            st.lut = ((mt < MAT_OWN && d->racer >= 0) ? d->own : mats->lut) + (mt * MAT_FOG + fg) * 32;
            *slot = (int16_t)ras_state(f, &st);
        }
        ras_tri(f, RC_SOLID, first + t->a, first + t->b, first + t->c, *slot);
    }
}
