/*
 * MAREJADA - the view (see mj_view.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_view.h"
#include "mj_pak.h"

#include <stdio.h>

static const char *const SKY_NAME[SKY_N] = { "day", "dusk", "grey", "night" };

bool view_sky(view_t *v, int id)
{
    char n[24];
    if (v->sky && v->sky_id == id) return true;
    free(v->sky);
    v->sky = NULL;
    snprintf(n, sizeof n, "sky_%s", SKY_NAME[id]);
    const mj_pak_entry_t *e = mj_pak_find(n);
    v->sky = (uint16_t *)mj_pak_load(e);
    snprintf(n, sizeof n, "light_%s", SKY_NAME[id]);
    float *f = (float *)mj_pak_load(mj_pak_find(n));
    if (!v->sky || !f) {
        free(f);
        return false;
    }
    v->sky_w = e->w;
    v->sky_h = e->h;
    v->sky_hor = e->a;
    v->sky_id = id;
    /* the order is tools/gen/sky.py's */
    mj_light_t *l = &v->light;
    const float *p = f;
    l->sun_az = p[0];
    l->sun_el = p[1];
    l->sun_c = rgb_make(p[2], p[3], p[4]);
    l->amb_c = rgb_make(p[5], p[6], p[7]);
    l->fog_c = rgb_make(p[8], p[9], p[10]);
    l->fog_far = p[11];
    l->deep_c = rgb_make(p[12], p[13], p[14]);
    l->shallow_c = rgb_make(p[15], p[16], p[17]);
    l->glint = p[18];
    for (int i = 0; i < 32; i++) l->sky_c[i] = rgb_make(p[19 + i * 3], p[20 + i * 3], p[21 + i * 3]);
    l->sun = v3_make(sinf(l->sun_az) * cosf(l->sun_el), sinf(l->sun_el), cosf(l->sun_az) * cosf(l->sun_el));
    free(f);
    return true;
}

void view_free(view_t *v)
{
    free(v->sky);
    memset(v, 0, sizeof *v);
}

void cam_set(mj_cam_t *c, v3 pos, float yaw, float pitch, float roll, float f)
{
    c->pos = pos;
    c->yaw = mj_wrap(yaw);
    c->pitch = pitch;
    c->roll = roll;
    c->m = m3_euler(yaw, pitch, roll);
    c->f = f;
    if (c->ky == 0) c->ky = 1;
    c->cx = MJ_W / 2;
    c->cy = MJ_H / 2 - 14;
}

void view_sky_frame(const view_t *v, ras_frame_t *f, const mj_cam_t *cam)
{
    /* the panorama laid flat behind the scene: exact at the horizon line,
     * a little wider towards the edges, which nobody can tell on clouds */
    float ppr = (float)v->sky_w / (2 * MJ_PI);
    float k = ppr / cam->f * 0.96f;
    float cr = cosf(cam->roll), sr = sinf(cam->roll);
    float hy = cam->f * tanf(cam->pitch);           /* the horizon under the centre, unrolled */
    /* unrolled screen axes: X to the right, Y down */
    float ox = 0.5f - cam->cx, oy = 0.5f - cam->cy;
    /* a camera that leans right sees the world leaning left */
    float X0 = ox * cr - oy * sr, Y0 = ox * sr + oy * cr;
    float yaw = cam->yaw < 0 ? cam->yaw + 2 * MJ_PI : cam->yaw;
    f->sky = v->sky;
    f->sky_w = v->sky_w;
    f->sky_h = v->sky_h;
    /* a row drawn may be two of the screen's: its middle, and the next one's */
    float dy = 1.0f / cam->ky, half = (dy - 1.0f) * 0.5f;
    X0 -= half * sr;
    Y0 += half * cr;
    f->sky_u = (int32_t)((yaw * ppr + X0 * k) * 65536.0f);
    f->sky_v = (int32_t)(((float)v->sky_hor + (Y0 - hy) * k) * 65536.0f);
    f->sky_ux = (int32_t)(cr * k * 65536.0f);
    f->sky_vx = (int32_t)(sr * k * 65536.0f);
    f->sky_uy = (int32_t)(-sr * k * dy * 65536.0f);
    f->sky_vy = (int32_t)(cr * k * dy * 65536.0f);
}
