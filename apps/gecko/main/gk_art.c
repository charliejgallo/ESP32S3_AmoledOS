/*
 * GECKO - the gecko from gecko.pak (see gk_art.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "gk_art.h"
#include "gk_pak.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIGHT_ONE   196         /* the light that shows a colour as it is   */
#define NATIVE      75.0f       /* px a metre the renders were made at: F / 4 m */

static const char *const s_names[GA_N] = { "run_c", "run_l", "run_r", "jump", "slide", "fall", "crash", "cheer", "idle" };

bool gk_art_load(gk_art_t *a)
{
    memset(a, 0, sizeof *a);
    a->cur_a = -1;
    for (int k = 0; k < GA_N; k++) {
        for (int i = 0; i < GA_FRAMES; i++) {
            char nm[24];
            snprintf(nm, sizeof nm, "g_%s%d", s_names[k], i);
            const gk_pak_entry_t *e = gk_pak_find(nm);
            if (!e || e->type != PK_GECKO) break;
            gk_gframe_t *f = &a->f[k][i];
            f->lz = (uint8_t *)gk_pak_load_raw(e);
            if (!f->lz) {
                gk_art_free(a);
                return false;
            }
            f->clen = e->clen;
            f->w = (int16_t)e->w;
            f->h = (int16_t)e->h;
            f->ax = e->ax;
            f->ay = e->ay;
            if ((uint32_t)e->rawlen > a->cur_cap) a->cur_cap = e->rawlen;
            a->n[k] = (uint8_t)(i + 1);
        }
        if (!a->n[k]) {
            gk_art_free(a);
            return false;
        }
    }
    a->cur = (uint8_t *)gk_malloc(a->cur_cap);
    const gk_pak_entry_t *e = gk_pak_find("skins");
    uint8_t *sk = e ? (uint8_t *)gk_pak_load(e) : NULL;
    if (!a->cur || !sk) {
        free(sk);
        gk_art_free(a);
        return false;
    }
    a->nskin = e->extra > GA_SKINS ? GA_SKINS : e->extra;
    for (int s = 0; s < a->nskin; s++) {
        const uint8_t *p = sk + s * 56;
        memcpy(a->skin_name[s], p, 8);
        a->skin_name[s][8] = 0;
        memcpy(a->pal[s], p + 8, 48);
    }
    free(sk);
    a->ok = true;
    gk_art_skin(a, 0);
    return true;
}

void gk_art_free(gk_art_t *a)
{
    for (int k = 0; k < GA_N; k++)
        for (int i = 0; i < GA_FRAMES; i++) free(a->f[k][i].lz);
    free(a->cur);
    memset(a, 0, sizeof *a);
}

void gk_art_skin(gk_art_t *a, int skin)
{
    if (!a->ok) return;
    if (skin < 0 || skin >= a->nskin) skin = 0;
    a->skin = skin;
    for (int id = 0; id < 16; id++) {
        for (int l = 0; l < 32; l++) {
            int light = l * 8 + 4;
            int c[3];
            for (int ch = 0; ch < 3; ch++) {
                int v = a->pal[skin][id][ch] * light / LIGHT_ONE;
                c[ch] = v > 255 ? 255 : v;
            }
            a->lut[id][l] = gk_rgb(c[0], c[1], c[2]);
        }
    }
}

/* which cycle and frame shows now */
static void pick(const gk_game_t *g, int *ak, int *fi)
{
    switch (g->anim) {
    case AN_JUMP:
        *ak = GA_JUMP;
        *fi = g->vy > 3.0f ? 1 : g->vy > 0.8f ? 2 : g->vy > -1.5f ? 3 : 4;
        return;
    case AN_SLIDE:
        *ak = GA_SLIDE;
        *fi = (int)(g->anim_t * 12.0f) & 3;
        return;
    case AN_FALL:
        *ak = GA_FALL;
        *fi = (int)(g->anim_t * 9.0f);
        if (*fi > 5) *fi = 5;
        return;
    case AN_CRASH:
        *ak = GA_CRASH;
        *fi = (int)(g->anim_t * 10.0f);
        if (*fi > 3) *fi = 3;
        return;
    case AN_CHEER:
        *ak = GA_CHEER;
        *fi = (int)(g->anim_t * 8.0f) % 6;
        return;
    case AN_IDLE:
        *ak = GA_IDLE;
        *fi = (int)(g->anim_t * 3.0f) & 3;
        return;
    default: {
        /* a stride is 3.6 m: the legs keep pace with the ground */
        float rel = g->heading - g->cam_yaw;
        while (rel > 3.14159f) rel -= 6.28318f;
        while (rel < -3.14159f) rel += 6.28318f;
        rel += g->lean * 0.25f;
        *ak = rel > 0.14f ? GA_RUN_R : rel < -0.14f ? GA_RUN_L : GA_RUN_C;
        *fi = (int)(g->dist * (8.0f / 3.6f)) & 7;
        return;
    }
    }
}

void gk_art_draw_gecko(gk_img_t *im, const gk_game_t *g, float sx, float sy, float scale, void *ctx)
{
    gk_art_t *a = (gk_art_t *)ctx;
    if (!a || !a->ok) return;
    int ak, fi;
    pick(g, &ak, &fi);
    if (fi >= a->n[ak]) fi = a->n[ak] - 1;
    const gk_gframe_t *f = &a->f[ak][fi];
    if (ak != a->cur_a || fi != a->cur_i) {
        if (!gk_lz4_decode(f->lz, f->clen, a->cur, (size_t)f->w * f->h * 2)) return;
        a->cur_a = ak;
        a->cur_i = fi;
    }
    float s = scale / NATIVE;
    if (s < 0.05f) return;
    float x0f = sx - (float)f->ax * s, y0f = sy - (float)f->ay * s;
    int x0 = gk_ifloor(x0f), y0 = gk_ifloor(y0f);
    int x1 = gk_ifloor(x0f + (float)f->w * s) + 1, y1 = gk_ifloor(y0f + (float)f->h * s) + 1;
    if (x0 < im->cx0) x0 = im->cx0;
    if (y0 < im->cy0) y0 = im->cy0;
    if (x1 > im->cx1) x1 = im->cx1;
    if (y1 > im->cy1) y1 = im->cy1;
    if (x0 >= x1 || y0 >= y1) return;
    int32_t step = (int32_t)(65536.0f / s);
    int32_t ux0 = (int32_t)(((float)x0 + 0.5f - x0f) * 65536.0f / s);
    int32_t uy = (int32_t)(((float)y0 + 0.5f - y0f) * 65536.0f / s);
    for (int y = y0; y < y1; y++, uy += step) {
        int iy = uy >> 16;
        if (iy < 0 || iy >= f->h) continue;
        const uint8_t *row = a->cur + (size_t)iy * f->w * 2;
        uint16_t *d = im->px + (size_t)y * im->w;
        int32_t ux = ux0;
        for (int x = x0; x < x1; x++, ux += step) {
            int ix = ux >> 16;
            if (ix < 0 || ix >= f->w) continue;
            uint8_t b0 = row[ix * 2];
            int al = b0 >> 4;
            if (!al) continue;
            uint16_t c = a->lut[b0 & 15][row[ix * 2 + 1] >> 3];
            d[x] = al >= 15 ? c : gk_blend(d[x], c, al * 17);
        }
    }
}
