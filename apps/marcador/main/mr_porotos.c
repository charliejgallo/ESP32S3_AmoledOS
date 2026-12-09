/*
 * Marcador - beans on straw mats.
 *
 * A wooden table with a woven mat for each player, two to four. A point is
 * a bean dropped on your mat, wherever there is room: they lie in a loose
 * grid, every one turned its own way, and when the mat is full the next ones
 * go on top of the first. Taking one off picks up the last that fell.
 *
 * The table and the mats are the canvas's backdrop; the beans are pieces
 * (mr_pieces.c). Twelve bean sprites (six turns, two tints) are drawn when
 * the scene opens.
 */
#include "mr.h"

#include <math.h>
#include <string.h>

#define MAXB    80          /* beans shown on a mat; the number says the rest */
#define TURNS   6
#define TINTS   2
#define BEAN_W  20
#define BEAN_H  13
#define BOX     30

typedef struct {
    mr_img_t  im[TURNS][TINTS];
    mr_pcs_t  pcs;
    int       np;
    lv_obj_t *score[MR_MAXP], *wins;
} por_t;

#define ST ((por_t *)s->st)

/* --- drawing -------------------------------------------------------------------- */

/* a white bean: an ellipse with a shallow dent on one long side, where its
 * eye is, lit from the top left */
static void bean_draw(mr_img_t *im, float ang, uint32_t base, uint32_t seed)
{
    float a = ang * 3.14159265f / 180.0f, ca = cosf(a), sa = sinf(a);
    float cx = im->w * 0.5f, cy = im->h * 0.5f;
    float rx = BEAN_W * 0.5f, ry = BEAN_H * 0.5f;
    for (int y = 0; y < im->h; y++) {
        for (int x = 0; x < im->w; x++) {
            float px = (float)x + 0.5f - cx, py = (float)y + 0.5f - cy;
            float u = px * ca + py * sa, v = -px * sa + py * ca;
            /* the kidney: the ellipse less a bite in the middle of one side */
            float e = sqrtf((u / rx) * (u / rx) + (v / ry) * (v / ry));
            float bu = u / (rx * 0.42f), bv = (v - ry * 1.25f) / (ry * 0.55f);
            float bite = sqrtf(bu * bu + bv * bv);
            float d = mr_maxf((e - 1.0f) * ry, (1.0f - bite) * ry * 0.6f);
            float cov = mr_clampf(0.5f - d, 0, 1);
            if (cov <= 0) continue;
            float nx = u / rx, ny = v / ry;
            float nz = sqrtf(mr_clampf(1.0f - nx * nx - ny * ny, 0.05f, 1));
            /* the normal back in screen space */
            float sx = nx * ca - ny * sa, sy = nx * sa + ny * ca;
            float dif = mr_clampf(-0.45f * sx - 0.6f * sy + 0.66f * nz, 0, 1);
            float sp = mr_clampf(-0.3f * sx - 0.45f * sy + 0.84f * nz, 0, 1);
            sp *= sp;
            sp *= sp;
            sp *= sp;
            uint32_t c = mr_rgb_scale(base, 0.74f + 0.36f * dif);
            c = mr_rgb_mix(c, 0xFFFFFF, sp * 0.55f);
            /* the eye: a small dark mark at the dent */
            float eu = u / (rx * 0.20f), ev = (v - ry * 0.55f) / (ry * 0.22f);
            if (eu * eu + ev * ev < 1.0f) c = mr_rgb_mix(c, 0x6B5A3A, 0.55f);
            c = mr_rgb_scale(c, 0.96f + 0.08f * mr_hashf(x, y, seed));
            mr_img_over(im, x, y, c, cov);
        }
    }
    mr_img_shadow(im, 1, 2, 2, 0.6f);
}

static void table_draw(mr_cv_t *cv)
{
    int w = cv->w, h = cv->h;
    for (int y = 0; y < h; y++) {
        int plank = y / 70;
        float pk = 0.92f + 0.16f * mr_hashf(plank, 0, 41);
        for (int x = 0; x < w; x++) {
            float g = mr_vnoise(x / 60.0f, (y + plank * 37) / 3.2f, 11 + plank);
            float ring = 0.5f + 0.5f * sinf((x / 40.0f + g * 5.0f) + plank);
            float k = pk * (0.78f + 0.16f * g + 0.08f * ring) * (0.97f + 0.05f * mr_hashf(x, y, 3));
            int yy = y % 70;
            if (yy == 0) k *= 0.45f;
            else if (yy == 1) k *= 0.75f;
            cv->px[y * w + x] = mr_565(mr_rgb_scale(0x7A4A26, k));
        }
    }
}

/* a mat of woven straw: strips eight pixels wide, over and under */
static void mat_draw(mr_cv_t *cv, int x0, int y0, int mw, int mh)
{
    /* its shadow on the table */
    mr_cv_rrect(cv, x0 + 2, y0 + 4, mw, mh, 8, 0x000000, 0.35f);
    for (int y = y0; y < y0 + mh; y++) {
        for (int x = x0; x < x0 + mw; x++) {
            int lx = x - x0, ly = y - y0;
            int cxi = lx / 8, cyi = ly / 8;
            bool hor = ((cxi + cyi) & 1) == 0;
            float t = hor ? (float)(ly % 8) / 7.0f : (float)(lx % 8) / 7.0f;
            float round = 0.80f + 0.25f * sinf(t * 3.14159f);
            float fib = 0.94f + 0.1f * mr_hashf(hor ? x / 3 : x, hor ? y : y / 3, 17);
            uint32_t base = hor ? 0xD9B872 : 0xC9A55C;
            float k = round * fib;
            /* rounded corners and a darker hem */
            float dx = mr_minf(lx, mw - 1 - lx), dy = mr_minf(ly, mh - 1 - ly);
            if (dx < 8 && dy < 8 && (8 - dx) * (8 - dx) + (8 - dy) * (8 - dy) > 64) continue;
            if (dx < 3 || dy < 3) k *= 0.72f;
            cv->px[y * cv->w + x] = mr_565(mr_rgb_scale(base, k));
        }
    }
}

void mr_thumb_porotos(mr_img_t *im)
{
    if (!mr_img_new(im, 52, 52)) return;
    mr_img_disc(im, 26, 26, 25, 0x7A4A26, 1);
    mr_img_rrect(im, 9, 11, 34, 30, 5, 0xD2B068, 1);
    static const float P[3][2] = { { 19, 21 }, { 32, 24 }, { 24, 33 } };
    for (int i = 0; i < 3; i++) {
        mr_img_disc(im, P[i][0] + 1, P[i][1] + 1.5f, 5.2f, 0x3A2A10, 0.45f);
        mr_img_disc(im, P[i][0], P[i][1], 5.0f, 0xF2EAD8, 1);
        mr_img_disc(im, P[i][0] - 1.4f, P[i][1] - 1.6f, 1.6f, 0xFFFFFF, 0.8f);
    }
}

/* --- layout ------------------------------------------------------------------------- */

typedef struct {
    int x, w;                   /* the column                                   */
    int mx, my, mw, mh;         /* the mat                                      */
} col_t;

static col_t column(int np, int p)
{
    col_t c;
    c.x = MR_W * p / np;
    c.w = MR_W * (p + 1) / np - c.x;
    c.mx = c.x + 8;
    c.mw = c.w - 16;
    c.my = 104;
    c.mh = 196;
    return c;
}

static void place(mr_scene_t *s)
{
    por_t *P = ST;
    for (int p = 0; p < P->np; p++) {
        col_t c = column(P->np, p);
        int cols = (c.mw - 8) / 26, rows = (c.mh - 8) / 23;
        if (cols < 1) cols = 1;
        float cw = (float)(c.mw - 8) / cols, ch = (float)(c.mh - 8) / rows;
        int per = cols * rows;
        for (int k = 0; k < MAXB; k++) {
            int layer = k / per, i = k % per;
            /* fill from the top, every row a little shuffled */
            int r = i / cols, q = i % cols;
            uint32_t hs = mr_hash((uint32_t)(p * 7919 + k) * 2654435761u + 77u);
            float jx = ((float)(hs & 255) / 255.0f - 0.5f) * cw * 0.45f;
            float jy = ((float)((hs >> 8) & 255) / 255.0f - 0.5f) * ch * 0.40f;
            float x = c.mx + 4 + (q + 0.5f) * cw + jx + (layer ? cw * 0.5f * ((r & 1) ? -1 : 1) : 0);
            float y = c.my + 4 + (r + 0.5f) * ch + jy + (layer ? ch * 0.45f : 0);
            x = mr_clampf(x, c.mx + 12, c.mx + c.mw - 12);
            y = mr_clampf(y, c.my + 10, c.my + c.mh - 10);
            mr_pcs_place(&P->pcs, p, k, x, y, &P->im[(hs >> 16) % TURNS][(hs >> 20) % TINTS]);
        }
    }
}

static void build(mr_scene_t *s)
{
    por_t *P = (por_t *)mr_alloc(sizeof(por_t));
    s->st = P;
    if (!P) return;
    P->np = s->m->np;
    static const uint32_t TINT[TINTS] = { 0xF3EBD9, 0xEAE0C8 };
    for (int t = 0; t < TURNS; t++) {
        for (int k = 0; k < TINTS; k++) {
            if (!mr_img_new(&P->im[t][k], BOX, BOX)) continue;
            bean_draw(&P->im[t][k], (float)t * 180.0f / TURNS + 7.0f * k, TINT[k], (uint32_t)(t * 13 + k));
        }
    }

    table_draw(s->cv);
    for (int p = 0; p < P->np; p++) {
        col_t c = column(P->np, p);
        mat_draw(s->cv, c.mx, c.my, c.mw, c.mh);
    }
    mr_cv_keep(s->cv);

    const lv_font_t *nf = P->np > 3 ? aos_font_small : aos_font_body;
    for (int p = 0; p < P->np; p++) {
        col_t c = column(P->np, p);
        lv_obj_t *n = mr_label(s->obj, nf, mr_player_color(s->mode, p), mr_player_name(s->mode, P->np, p));
        lv_obj_set_width(n, c.w - 6);
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(n, c.x + 3, P->np > 3 ? 50 : 46);
        P->score[p] = mr_label(s->obj, aos_font_title, 0xFFFFFF, "0");
        lv_obj_set_width(P->score[p], c.w - 6);
        lv_obj_set_style_text_align(P->score[p], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(P->score[p], c.x + 3, 70);
    }
    if (!mr_pcs_init(&P->pcs, s->obj, P->np, MAXB)) return;
    P->pcs.drop_y = 46;
    P->pcs.in_ms = 220;
    place(s);

    P->wins = mr_label(s->obj, aos_font_small, 0xE0C9A6, "");
    lv_obj_set_width(P->wins, MR_W);
    lv_obj_set_style_text_align(P->wins, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(P->wins, 0, MR_TOUCH_BOT + 10);

    for (int p = 0; p < P->np; p++) {
        col_t c = column(P->np, p);
        mr_zone(s, c.x + 3, MR_BAR + 2, c.w - 6, 304 - MR_BAR - 2, p);
        int bw = c.w - (P->np > 3 ? 12 : 24);
        mr_minus(s, c.x + (c.w - bw) / 2, 308, bw, 48, p);
    }
}

static void sfree(mr_scene_t *s)
{
    por_t *P = ST;
    if (!P) return;
    mr_pcs_free(&P->pcs);
    for (int t = 0; t < TURNS; t++)
        for (int k = 0; k < TINTS; k++) mr_img_free(&P->im[t][k]);
    mr_free(P);
    s->st = NULL;
}

static void sync(mr_scene_t *s, bool anim)
{
    por_t *P = ST;
    if (!P || !P->pcs.pc) return;
    const mr_mode_t *m = s->m;
    bool kick = false;
    for (int p = 0; p < P->np; p++) {
        char b[8];
        lv_snprintf(b, sizeof b, "%d", m->s.pts[p]);
        lv_label_set_text(P->score[p], b);
        lv_obj_set_style_text_color(P->score[p], lv_color_hex(m->s.winner == p ? 0xFFD60A : 0xFFFFFF), 0);
        kick |= mr_pcs_sync(&P->pcs, s->cv, p, m->s.pts[p], anim);
    }
    if (!anim) mr_pcs_paint_all(&P->pcs, s->cv);
    char w[64];
    int k = lv_snprintf(w, sizeof w, "%s ", _("Ganadas:"));
    for (int p = 0; p < P->np && k < (int)sizeof w - 8; p++)
        k += lv_snprintf(w + k, sizeof w - k, p ? " - %d" : "%d", m->s.wins[p]);
    lv_label_set_text(P->wins, w);
    if (kick) mr_kick();
}

static bool frame(mr_scene_t *s, uint32_t now)
{
    por_t *P = ST;
    return P && P->pcs.pc && mr_pcs_frame(&P->pcs, s->cv, now);
}

const mr_scene_ops_t mr_porotos_ops = { build, sfree, sync, frame };
