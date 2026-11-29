/*
 * GECKO - the HUD (see gk_hud.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "gk_hud.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool gk_hud_bake(gk_sprite_t *out, const gk_mask_t *m, uint32_t top, uint32_t bottom, int outline)
{
    memset(out, 0, sizeof(*out));
    if (!m->a || m->w <= 0 || m->h <= 0) return false;
    int o = outline;
    int w = m->w + o * 2, h = m->h + o * 2;
    out->px = (uint16_t *)gk_malloc((size_t)w * h * 2);
    out->a = (uint8_t *)gk_calloc((size_t)w * h, 1);
    uint8_t *ol = (uint8_t *)gk_calloc((size_t)w * h, 1);
    if (!out->px || !out->a || !ol) {
        free(out->px);
        free(out->a);
        free(ol);
        memset(out, 0, sizeof(*out));
        return false;
    }
    out->w = (int16_t)w;
    out->h = (int16_t)h;
    /* the outline: the mask dilated by a disc of radius o */
    for (int y = 0; y < m->h; y++) {
        for (int x = 0; x < m->w; x++) {
            int a = m->a[y * m->w + x];
            if (a < 40) continue;
            for (int dy = -o; dy <= o; dy++) {
                for (int dx = -o; dx <= o; dx++) {
                    if (dx * dx + dy * dy > o * o + o) continue;
                    uint8_t *p = &ol[(size_t)(y + o + dy) * w + x + o + dx];
                    if (*p < a) *p = (uint8_t)a;
                }
            }
        }
    }
    for (int y = 0; y < h; y++) {
        int t = h > 1 ? y * 256 / (h - 1) : 0;
        uint32_t c = gk_mix(top, bottom, t);
        int cr = (int)(c >> 16) & 255, cg = (int)(c >> 8) & 255, cb = (int)c & 255;
        for (int x = 0; x < w; x++) {
            int mx = x - o, my = y - o;
            int a = (mx >= 0 && my >= 0 && mx < m->w && my < m->h) ? m->a[my * m->w + mx] : 0;
            int oa = ol[(size_t)y * w + x];
            size_t i = (size_t)y * w + x;
            int r = (cr * a + 12 * (255 - a)) / 255, g = (cg * a + 20 * (255 - a)) / 255, b = (cb * a + 10 * (255 - a)) / 255;
            out->px[i] = gk_rgb(r, g, b);
            out->a[i] = (uint8_t)(a > oa ? a : oa);
        }
    }
    free(ol);
    gk_sprite_runs(out);
    return true;
}

void gk_hud_free(gk_hud_t *h)
{
    for (int i = 0; i < GK_GLYPHS; i++) {
        gk_sprite_free(&h->big[i]);
        gk_sprite_free(&h->sml[i]);
    }
    for (int i = 0; i < TX_N; i++) gk_sprite_free(&h->word[i]);
    h->ok = false;
}

void gk_hud_events(gk_hud_state_t *st, const gk_game_t *g, uint32_t ev, float dt)
{
    st->t += dt;
    if (st->banner_t > 0) {
        st->banner_t -= dt;
        if (st->banner_t <= 0) st->banner = -1;
    }
    if (ev & EV_RECORD) {
        st->banner = TX_RECORD;
        st->banner_t = 2.2f;
    }
    if (ev & EV_THEME) {
        st->banner = TX_JUNGLE + g->theme;
        st->banner_t = 2.0f;
    }
}

void gk_hud_prepare(gk_hud_state_t *st, const gk_game_t *g)
{
    snprintf(st->t_dist, sizeof st->t_dist, "%dm", (int)g->dist);
    snprintf(st->t_coins, sizeof st->t_coins, "%d", g->coins);
    st->turn = gk_game_corner(g);
    st->hint = st->turn && g->turns_done < 3;
}

static int glyph(char c) { return c >= '0' && c <= '9' ? c - '0' : c == 'm' ? 10 : -1; }

static int text_w(const gk_sprite_t *set, const char *s, int gap)
{
    int w = 0;
    for (; *s; s++) {
        int i = glyph(*s);
        if (i >= 0 && set[i].px) w += set[i].w + gap;
    }
    return w;
}

static void text(gk_img_t *im, const gk_sprite_t *set, const char *s, int x, int y, int gap)
{
    for (; *s; s++) {
        int i = glyph(*s);
        if (i < 0 || !set[i].px) continue;
        /* the 'm' sits on the digits' baseline */
        int dy = i == 10 ? set[0].h - set[10].h : 0;
        gk_sprite(im, &set[i], x, y + dy);
        x += set[i].w + gap;
    }
}

/* an arrow pointing to a side, for the first corners */
static void arrow(gk_img_t *im, int cx, int cy, int dir, float pulse)
{
    float s = 1.0f + 0.12f * pulse;
    float xy[14] = { 0, -10, 22, -10, 22, -24, 46, 0, 22, 24, 22, 10, 0, 10 };
    float pts[14];
    for (int k = 0; k < 7; k++) {
        pts[k * 2] = (float)cx + xy[k * 2] * s * (float)dir - 23.0f * s * (float)dir;
        pts[k * 2 + 1] = (float)cy + xy[k * 2 + 1] * s;
    }
    float sh[14];
    for (int k = 0; k < 14; k++) sh[k] = pts[k] + 3.0f;
    gk_poly(im, sh, 7, gk_hex(0x102010));
    gk_poly(im, pts, 7, gk_hex(0xFFE040));
}

void gk_hud_draw(const gk_hud_t *h, gk_img_t *im, const gk_hud_state_t *st)
{
    /* the pause button, top left */
    if (im->cy0 < 60) {
        gk_rrect(im, 14, 14, 40, 40, 10, gk_hex(0x0C140C), 150);
        gk_rect(im, 26, 24, 5, 20, gk_hex(0xFFFFFF));
        gk_rect(im, 37, 24, 5, 20, gk_hex(0xFFFFFF));
    }
    if (!h->ok) return;
    if (im->cy0 < 70) {
        int w = text_w(h->big, st->t_dist, -2);
        text(im, h->big, st->t_dist, GK_W / 2 - w / 2, 10, -2);
        /* the coins, top right: a coin and the count */
        int cw = text_w(h->sml, st->t_coins, -1);
        int x = GK_W - 18 - cw;
        text(im, h->sml, st->t_coins, x, 22, -1);
        gk_disc(im, (x - 16) * 16, 36 * 16, 10 * 16, gk_hex(0x9A6A10), 255);
        gk_disc(im, (x - 16) * 16, 36 * 16, 7 * 16, gk_hex(0xFFD040), 255);
    }
    if (st->banner >= 0 && h->word[st->banner].px) {
        const gk_sprite_t *s = &h->word[st->banner];
        gk_sprite(im, s, GK_W / 2 - s->w / 2, 86);
    }
    if (st->hint && st->turn) {
        float p = sinf(st->t * 10.0f);
        if (st->turn & 1) arrow(im, 70, 200, -1, p);
        if (st->turn & 2) arrow(im, GK_W - 70, 200, 1, p);
        const gk_sprite_t *s = &h->word[TX_TURN];
        if (s->px) gk_sprite(im, s, GK_W / 2 - s->w / 2, 150);
    }
}
