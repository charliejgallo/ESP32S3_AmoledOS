/*
 * RITMO - the picture while playing (see rt_draw.h)
 *
 * Everything is solid fills on black, which costs a write per pixel and no
 * read: a glow is a dim rectangle under a bright one. Only the text blends.
 * The lane edges are tables by row, made once.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "rt_draw.h"

#include <string.h>

#define Y_H      (-260)                 /* the vanishing row, above the screen */
#define SPAN     (RT_Y_HIT - Y_H)
#define CX       (RT_W / 2)
#define LANE_W   (RT_W / RT_LANES)
#define LEVELS   17                     /* 0..16 sixteenths of a colour */

static const uint32_t LANE_RGB[RT_LANES] = { 0xFF2BD6, 0x22E4FF, 0x8CFF3A, 0xFFB21F };

static int16_t  s_edge[RT_LANES + 1][RT_H];     /* x of each lane edge, per row */
static float    s_c;                            /* depth: s = 1 / (1 + c z) */
static uint16_t s_lane[RT_LANES][LEVELS];
static uint16_t s_white[LEVELS], s_grey[LEVELS];

static inline uint16_t be(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

static uint16_t rgb(uint32_t c, int k)
{
    uint32_t r = ((c >> 16) & 0xFF) * (uint32_t)k / 16, g = ((c >> 8) & 0xFF) * (uint32_t)k / 16,
             b = (c & 0xFF) * (uint32_t)k / 16;
    return be((uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)));
}

static inline int clampk(int k)
{
    return k < 0 ? 0 : (k > 16 ? 16 : k);
}

void rt_draw_init(void)
{
    for (int y = 0; y < RT_H; y++) {
        float s = (float)(y - Y_H) / SPAN;
        for (int k = 0; k <= RT_LANES; k++) s_edge[k][y] = (int16_t)((float)CX + (float)(k * LANE_W - CX) * s);
    }
    s_c = (float)SPAN / (float)(RT_Y_TOP - Y_H) - 1.0f;
    for (int k = 0; k < LEVELS; k++) {
        for (int l = 0; l < RT_LANES; l++) s_lane[l][k] = rgb(LANE_RGB[l], k);
        s_white[k] = rgb(0xFFFFFF, k);
        s_grey[k] = rgb(0x8090C0, k);
    }
}

/* --------------------------------------------------------------------------
 * Primitives
 * -------------------------------------------------------------------------- */

static void rect(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t c)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > RT_W) x1 = RT_W;
    if (y1 > RT_H) y1 = RT_H;
    if (x0 >= x1 || y0 >= y1) return;
    for (int y = y0; y < y1; y++) {
        uint16_t *p = fb + y * RT_W + x0;
        for (int x = x0; x < x1; x++) *p++ = c;
    }
}

static void outline(uint16_t *fb, int x0, int y0, int x1, int y1, int t, uint16_t c)
{
    rect(fb, x0, y0, x1, y0 + t, c);
    rect(fb, x0, y1 - t, x1, y1, c);
    rect(fb, x0, y0 + t, x0 + t, y1 - t, c);
    rect(fb, x1 - t, y0 + t, x1, y1 - t, c);
}

static inline uint16_t mix(uint16_t bg_be, uint16_t col, int a)
{
    uint16_t b = be(bg_be);
    int br = b >> 11, bgc = (b >> 5) & 63, bb = b & 31;
    int cr = col >> 11, cg = (col >> 5) & 63, cb = col & 31;
    br += (cr - br) * a >> 8;
    bgc += (cg - bgc) * a >> 8;
    bb += (cb - bb) * a >> 8;
    return be((uint16_t)((br << 11) | (bgc << 5) | bb));
}

/* a mask, its top-left at x,y, in 'col' (native RGB565), at 'alpha' of 256 */
static void mask(uint16_t *fb, const rt_mask_t *m, int x, int y, uint32_t rgb_col, int alpha)
{
    if (!m->a || alpha <= 0) return;
    uint16_t col = be(rgb(rgb_col, 16));
    for (int j = 0; j < m->h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= RT_H) continue;
        const uint8_t *a = m->a + j * m->w;
        uint16_t *p = fb + yy * RT_W;
        for (int i = 0; i < m->w; i++) {
            int xx = x + i;
            if (!a[i] || xx < 0 || xx >= RT_W) continue;
            p[xx] = mix(p[xx], col, a[i] * alpha >> 8);
        }
    }
}

static int number_w(const rt_mask_t *d, int v)
{
    char buf[12];
    int n = 0, w = 0;
    do {
        buf[n++] = (char)(v % 10);
        v /= 10;
    } while (v && n < 11);
    for (int i = 0; i < n; i++) w += d[(int)buf[i]].w;
    return w;
}

static void number(uint16_t *fb, const rt_mask_t *d, int v, int cx, int y, uint32_t col, int alpha)
{
    char buf[12];
    int n = 0;
    int x = cx - number_w(d, v) / 2;
    do {
        buf[n++] = (char)(v % 10);
        v /= 10;
    } while (v && n < 11);
    while (n--) {
        mask(fb, &d[(int)buf[n]], x, y, col, alpha);
        x += d[(int)buf[n]].w;
    }
}

/* --------------------------------------------------------------------------
 * The highway
 * -------------------------------------------------------------------------- */

static int y_of_z(float z, float *s_out)
{
    float s = 1.0f / (1.0f + s_c * z);
    if (s_out) *s_out = s;
    return Y_H + (int)((float)SPAN * s);
}

static void lanes(uint16_t *fb, const rt_view_t *v)
{
    uint16_t edge = rgb(v->color, 12), inner = s_grey[5];
    for (int y = RT_Y_TOP; y < RT_H; y++) {
        uint16_t *row = fb + y * RT_W;
        for (int k = 0; k <= RT_LANES; k++) {
            int x = s_edge[k][y];
            uint16_t c = (k == 0 || k == RT_LANES) ? edge : inner;
            if (x >= 0 && x < RT_W) row[x] = c;
            if (x + 1 >= 0 && x + 1 < RT_W && (k == 0 || k == RT_LANES)) row[x + (k == 0 ? -1 : 1)] = c;
        }
    }
    /* the horizon: a band of the song's colour */
    for (int j = 0; j < 4; j++) {
        int y = RT_Y_TOP - j;
        rect(fb, s_edge[0][RT_Y_TOP] - 6, y, s_edge[RT_LANES][RT_Y_TOP] + 7, y + 1, rgb(v->color, 14 - j * 4));
    }
}

static void beats(uint16_t *fb, const rt_view_t *v)
{
    if (v->beat_x1000 <= 0) return;
    int32_t b0 = v->now * 1000 / v->beat_x1000;
    for (int32_t b = b0 < 0 ? 0 : b0; ; b++) {
        int32_t t = b * (v->beat_x1000 / 10) / 100;
        float z = (float)(t - v->now) / (float)v->approach;
        if (z > 1.0f) break;
        if (z < -0.3f) continue;
        int y = y_of_z(z, NULL);
        if (y < RT_Y_TOP + 2 || y >= RT_H) continue;
        bool bar = (b % 4) == 0;
        int fade = z > 0.75f ? (int)((1.0f - z) * 4.0f * 16.0f) : 16;
        uint16_t c = bar ? rgb(v->color, clampk(6 * fade / 16)) : s_grey[clampk(3 * fade / 16)];
        rect(fb, s_edge[0][y] + 1, y, s_edge[RT_LANES][y], y + (bar ? 2 : 1), c);
    }
}

static void beam(uint16_t *fb, int lane)
{
    /* a pressed lane: light rising from the line */
    for (int j = 0; j < 150; j += 2) {
        int y = RT_Y_HIT - j;
        int k = 5 - j / 30;
        if (k <= 0) break;
        rect(fb, s_edge[lane][y] + 2, y - 1, s_edge[lane + 1][y] - 1, y + 1, s_lane[lane][k]);
    }
    for (int y = RT_Y_HIT; y < RT_H; y += 2) rect(fb, s_edge[lane][y] + 2, y, s_edge[lane + 1][y] - 1, y + 2, s_lane[lane][3]);
}

static void pads(uint16_t *fb, const rt_view_t *v)
{
    rect(fb, s_edge[0][RT_Y_HIT], RT_Y_HIT - 1, s_edge[RT_LANES][RT_Y_HIT], RT_Y_HIT + 1, s_white[9]);
    for (int l = 0; l < RT_LANES; l++) {
        int x0 = s_edge[l][RT_Y_HIT] + 8, x1 = s_edge[l + 1][RT_Y_HIT] - 7;
        if (v->down[l]) {
            rect(fb, x0, RT_Y_HIT - 13, x1, RT_Y_HIT + 13, s_lane[l][6]);
            outline(fb, x0 - 1, RT_Y_HIT - 14, x1 + 1, RT_Y_HIT + 14, 3, s_lane[l][16]);
        } else {
            outline(fb, x0, RT_Y_HIT - 13, x1, RT_Y_HIT + 13, 2, s_lane[l][8]);
        }
    }
}

/* --------------------------------------------------------------------------
 * Notes
 * -------------------------------------------------------------------------- */

static void head(uint16_t *fb, int lane, int y, float s, int bright, bool dim)
{
    int x0 = s_edge[lane][y < RT_H ? (y < 0 ? 0 : y) : RT_H - 1], x1 = s_edge[lane + 1][y < RT_H ? (y < 0 ? 0 : y) : RT_H - 1];
    int in = (int)(7.0f * s), hh = (int)(12.0f * s);
    if (hh < 3) hh = 3;
    x0 += in;
    x1 -= in;
    if (dim) {
        rect(fb, x0, y - hh, x1, y + hh, s_lane[lane][clampk(4 * bright / 16)]);
        return;
    }
    int g = s > 0.7f ? 3 : 2;
    rect(fb, x0 - g, y - hh - g, x1 + g, y + hh + g, s_lane[lane][clampk(5 * bright / 16)]);
    rect(fb, x0, y - hh, x1, y + hh, s_lane[lane][clampk(15 * bright / 16)]);
    int ch = hh / 3 < 1 ? 1 : hh / 3;
    rect(fb, x0 + 3, y - ch, x1 - 3, y + ch, s_white[clampk(15 * bright / 16)]);
}

static void tail(uint16_t *fb, int lane, int y_head, int y_end, int level, int core)
{
    if (y_end < RT_Y_TOP) y_end = RT_Y_TOP;
    if (y_head >= RT_H) y_head = RT_H - 1;
    for (int y = y_end; y <= y_head; y++) {
        int x0 = s_edge[lane][y], x1 = s_edge[lane + 1][y], w = x1 - x0;
        int a = x0 + w * 32 / 100, b = x1 - w * 32 / 100;
        rect(fb, a, y, b, y + 1, s_lane[lane][level]);
        if (core) rect(fb, (a + b) / 2 - 1, y, (a + b) / 2 + 2, y + 1, s_white[core]);
    }
    if (y_end > RT_Y_TOP && y_end < RT_H) {
        int x0 = s_edge[lane][y_end], x1 = s_edge[lane + 1][y_end], w = x1 - x0;
        rect(fb, x0 + w / 5, y_end - 2, x1 - w / 5, y_end + 2, s_lane[lane][level + 3 > 16 ? 16 : level + 3]);
    }
}

static void notes(uint16_t *fb, const rt_view_t *v)
{
    /* tails first, then the doubles' bars, then the heads over them */
    for (int pass = 0; pass < 3; pass++) {
        for (int i = v->first; i < v->nnotes; i++) {
            const rt_note_t *n = &v->notes[i];
            float z = (float)(n->t - v->now) / (float)v->approach;
            if (z > 1.0f) break;
            uint8_t st = v->state[i];
            bool hold = n->flags & RT_NF_HOLD;
            float ze = (float)(n->end - v->now) / (float)v->approach;
            if (st == NS_HIT || st == NS_HELD) continue;
            if ((hold ? ze : z) < -0.35f) continue;
            int bright = z > 0.8f ? 4 + (int)((1.0f - z) / 0.2f * 12.0f) : 16;
            if (pass == 0 && hold) {
                float zc = st == NS_HOLDING ? 0.0f : z;
                int yh = y_of_z(zc < -0.35f ? -0.35f : zc, NULL);
                int ye = y_of_z(ze > 1.0f ? 1.0f : (ze < -0.35f ? -0.35f : ze), NULL);
                int lvl = st == NS_HOLDING ? 14 : (st == NS_WAIT ? 9 : 3);
                tail(fb, n->lane, yh, ye, clampk(lvl * bright / 16), st == NS_HOLDING ? 14 : (st == NS_WAIT ? 7 : 0));
            } else if (pass == 1 && (n->flags & RT_NF_DOUBLE) && n->pair > i && st == NS_WAIT) {
                const rt_note_t *p = &v->notes[n->pair];
                int y = y_of_z(z, NULL);
                if (y < RT_Y_TOP || y >= RT_H) continue;
                int a = n->lane < p->lane ? n->lane : p->lane, b = n->lane < p->lane ? p->lane : n->lane;
                rect(fb, s_edge[a + 1][y] - 8, y - 2, s_edge[b][y] + 8, y + 2, s_white[clampk(11 * bright / 16)]);
            } else if (pass == 2) {
                if (st == NS_HOLDING) {
                    head(fb, n->lane, RT_Y_HIT, 1.0f, 16, false);
                    continue;
                }
                float s;
                int y = y_of_z(z < -0.35f ? -0.35f : z, &s);
                if (y < RT_Y_TOP - 4 || y >= RT_H + 12) continue;
                head(fb, n->lane, y, s, bright, st == NS_MISS || st == NS_BROKEN);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Bursts and text
 * -------------------------------------------------------------------------- */

#define BURST_MS 260

static uint32_t judge_rgb(int j)
{
    switch (j) {
    case J_PERFECT: return 0x9FF8FF;
    case J_GOOD: return 0x7DFF6A;
    case J_EARLY:
    case J_LATE: return 0xFFC040;
    default: return 0xFF3060;
    }
}

static void bursts(uint16_t *fb, const rt_view_t *v)
{
    for (int l = 0; l < RT_LANES; l++) {
        int32_t dt = v->now - v->burst_t[l];
        if (dt < 0 || dt >= BURST_MS || v->burst_j[l] == J_NONE || v->burst_j[l] == J_MISS) continue;
        int k = 16 - (int)(dt * 16 / BURST_MS);
        int grow = 4 + (int)(dt * 26 / BURST_MS);
        int x0 = s_edge[l][RT_Y_HIT] + 8 - grow, x1 = s_edge[l + 1][RT_Y_HIT] - 7 + grow;
        uint16_t c = v->burst_j[l] == J_EARLY || v->burst_j[l] == J_LATE ? rgb(0xFFC040, k * 3 / 4) : s_lane[l][k];
        outline(fb, x0, RT_Y_HIT - 13 - grow, x1, RT_Y_HIT + 13 + grow, 3, c);
        if (v->burst_j[l] == J_PERFECT)
            outline(fb, x0 + 4, RT_Y_HIT - 9 - grow, x1 - 4, RT_Y_HIT + 9 + grow, 1, s_white[k]);
        /* sparks */
        int cx = (x0 + x1) / 2;
        for (int i = 0; i < 6; i++) {
            int sx = cx + (i - 3) * (8 + (int)dt / 14) + 4;
            int sy = RT_Y_HIT - 10 - (int)(dt * (60 + i * 17 % 50) / BURST_MS);
            rect(fb, sx - 1, sy - 1, sx + 2, sy + 2, s_lane[l][k]);
        }
    }
}

/* the combo goes behind the notes */
static void hud_back(uint16_t *fb, const rt_view_t *v, const rt_art_t *art)
{
    /* the combo, mid-highway */
    if (v->combo >= 5) {
        number(fb, art->big, v->combo, CX, 140, v->color, 170);
        const rt_mask_t *m = &art->word[MK_COMBO];
        int x = CX - m->w / 2;
        mask(fb, m, x, 196, 0xFFFFFF, 150);
        if (v->mult > 1) {
            int w = art->small[10].w + art->small[v->mult].w;
            mask(fb, &art->small[10], CX - w / 2, 222, v->color, 220);
            mask(fb, &art->small[v->mult], CX - w / 2 + art->small[10].w, 222, v->color, 220);
        }
    }
}

static void hud(uint16_t *fb, const rt_view_t *v, const rt_art_t *art)
{
    /* the score, top centre */
    number(fb, art->small, v->score, CX, 14, 0xFFFFFF, 230);
    /* progress */
    int pw = 120, px = CX - pw / 2;
    int done = v->song_ms > 0 ? pw * v->now / v->song_ms : 0;
    if (done < 0) done = 0;
    if (done > pw) done = pw;
    rect(fb, px, 50, px + pw, 52, s_grey[3]);
    rect(fb, px, 50, px + done, 52, rgb(v->color, 13));
    /* the pause sign, top right */
    rect(fb, 312, 22, 317, 42, s_grey[10]);
    rect(fb, 323, 22, 328, 42, s_grey[10]);

    /* the last judgement, rising and fading */
    int32_t dt = v->now - v->judge_t;
    if (v->judge != J_NONE && dt >= 0 && dt < 520) {
        static const int MK[J_N] = { 0, MK_PERFECT, MK_GOOD, MK_EARLY, MK_LATE, MK_MISS };
        const rt_mask_t *m = &art->word[MK[v->judge]];
        int a = dt < 300 ? 255 : (int)(255 * (520 - dt) / 220);
        mask(fb, m, CX - m->w / 2, 300 - (int)(dt / 40), judge_rgb(v->judge), a);
    }
}

void rt_draw_frame(uint16_t *fb, const rt_view_t *v, const rt_art_t *art)
{
    memset(fb, 0, (size_t)RT_W * RT_H * 2);
    lanes(fb, v);
    for (int l = 0; l < RT_LANES; l++)
        if (v->down[l]) beam(fb, l);
    beats(fb, v);
    hud_back(fb, v, art);
    pads(fb, v);
    notes(fb, v);
    bursts(fb, v);
    hud(fb, v, art);
}
