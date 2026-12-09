/*
 * Marcador - truco with matches on the felt.
 *
 * Each side of the felt is a team. A point is a match: it drops onto its
 * place in a square of five (left, top, right, bottom, then the one across),
 * squares going down the column. At 30 the first fifteen are the malas, in
 * the left column, and the buenas go on the right; at 15 there is one column.
 *
 * The felt is drawn once into the canvas's backdrop; the matches come and
 * go through mr_pieces.c, which writes a landed one into the canvas and
 * flies the others as images.
 */
#include "mr.h"

#include <math.h>
#include <string.h>

#define VARS    2           /* two sticks a little different               */

typedef struct {
    int       S, L, T, spr;       /* square side, match length and thickness, sprite box */
    mr_img_t  im[5][VARS];        /* the five places of a square                */
    int       cap;                /* matches on a side: the target              */
    mr_pcs_t  pcs;
    lv_obj_t *score[2], *wins;
} fos_t;

#define ST ((fos_t *)s->st)

/* --- drawing -------------------------------------------------------------------- */

static void felt_draw(mr_cv_t *cv, int top)
{
    int w = cv->w, h = cv->h;
    const uint32_t base = 0x1C6A3A;
    float cx = w * 0.5f, cy = h * 0.45f, R = sqrtf(cx * cx + cy * cy);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float m = mr_vnoise(x / 26.0f, y / 26.0f, 3) * 0.6f + mr_vnoise(x / 9.0f, y / 9.0f, 5) * 0.4f;
            /* the nap: short fibres, mostly up and down */
            uint32_t hs = mr_hash((uint32_t)x * 2654435761u ^ (uint32_t)(y / 3) * 40503u);
            float fib = ((float)(hs & 255) / 255.0f - 0.5f) * 0.10f;
            float grain = ((float)((mr_hash((uint32_t)(x + y * w)) >> 4) & 255) / 255.0f - 0.5f) * 0.07f;
            float dx = x - cx, dy = y - cy;
            float v = 1.0f - 0.50f * mr_smooth(0.45f, 1.05f, sqrtf(dx * dx + dy * dy) / R);
            float k = (0.86f + (m - 0.5f) * 0.22f + fib + grain) * v;
            cv->px[y * w + x] = mr_565(mr_rgb_scale(base, k));
        }
    }
    /* the seam down the middle: a groove and its stitches */
    int sx = w / 2;
    for (int y = top + 6; y < h - 6; y++) {
        mr_cv_mix(cv, sx - 1, y, 0x000000, 0.30f);
        mr_cv_mix(cv, sx, y, 0x000000, 0.22f);
        mr_cv_mix(cv, sx + 1, y, 0x8FD0A0, 0.10f);
        if ((y % 14) < 8) {
            mr_cv_mix(cv, sx - 5, y, 0xC9E3B8, 0.35f);
            mr_cv_mix(cv, sx + 5, y, 0xC9E3B8, 0.35f);
        }
    }
}

/* A match lying at 'ang' degrees (0: head to the right, y down), lit from
 * the top left across its round section. From the P4OS app. */
static void match_draw(mr_img_t *im, float L, float T, float ang, uint32_t seed)
{
    float a = ang * 3.14159265f / 180.0f, ca = cosf(a), sa = sinf(a);
    float cx = im->w * 0.5f, cy = im->h * 0.5f;
    float r = T * 0.5f, hl = L * 0.16f, hr = T * 0.74f;
    float hu = L * 0.5f - hl * 0.5f;
    const float lx = -0.45f, ly = -0.62f, lz = 0.64f;
    float tint = 0.94f + 0.10f * mr_hashf((int)seed, 1, 7);
    float gph = mr_hashf((int)seed, 2, 9) * 30.0f;
    for (int y = 0; y < im->h; y++) {
        for (int x = 0; x < im->w; x++) {
            float px = (float)x + 0.5f - cx, py = (float)y + 0.5f - cy;
            float u = px * ca + py * sa, v = -px * sa + py * ca;
            /* the head: an egg at the +u end */
            float du = (u - hu) / (hl * 0.5f + 0.6f), dv = v / hr;
            float dh = du * du + dv * dv;
            if (dh <= 1.0f) {
                float edge = mr_clampf((1.0f - dh) * hr * 1.2f, 0, 1);
                float nz = sqrtf(1.0f - dh), nu = du * 0.7f, nv = dv;
                float nx = nu * ca - nv * sa, ny = nu * sa + nv * ca;
                float dif = mr_clampf(nx * lx + ny * ly + nz * lz, 0, 1);
                float sp = mr_clampf(nx * -0.3f + ny * -0.5f + nz * 0.81f, 0, 1);
                sp = sp * sp;
                sp = sp * sp;
                sp = sp * sp * sp * sp;    /* ~ 16th power */
                float tip = mr_smooth(0.15f, 0.9f, du) * 0.35f;
                uint32_t c = mr_rgb_scale(0xB0301F, (0.45f + 0.75f * dif) * (1.0f - tip));
                c = mr_rgb_mix(c, 0xFFE2D0, sp * 0.75f);
                mr_img_over(im, x, y, c, edge);
                continue;
            }
            /* the stick: square-cut at the back end, round across */
            float half = L * 0.5f;
            if (u < -half - 1 || u > hu || fabsf(v) > r + 1) continue;
            float cov = mr_clampf(r + 0.5f - fabsf(v), 0, 1) * mr_clampf(u + half + 0.5f, 0, 1);
            if (cov <= 0) continue;
            float nv = mr_clampf(v / r, -1, 1), nz = sqrtf(1.0f - nv * nv);
            float nx = -nv * sa, ny = nv * ca;
            float dif = mr_clampf(nx * lx + ny * ly + nz * lz, 0, 1);
            float grain = 0.93f + 0.07f * sinf(v * 2.4f + gph + 1.3f * sinf(u * 0.07f + gph));
            uint32_t c = mr_rgb_scale(0xE8C88E, (0.52f + 0.62f * dif) * grain * tint);
            if (u < -half + 1.5f) c = mr_rgb_scale(c, 0.78f);
            c = mr_rgb_mix(c, 0x7A2A18, mr_smooth(hu - hl * 0.9f, hu - hl * 0.4f, u) * 0.5f);
            mr_img_over(im, x, y, c, cov);
        }
    }
    mr_img_shadow(im, 2, 3, 2, 0.55f);
}

static const float KIND_ANG[5] = { -90, 0, 90, 180, -45 };

void mr_thumb_truco(mr_img_t *im)
{
    if (!mr_img_new(im, 52, 52)) return;
    mr_img_disc(im, 26, 26, 25, 0x1C6A3A, 1);
    float c = 26, h = 9;
    const float P[5][4] = {
        { c - h, c + h, c - h, c - h }, { c - h, c - h, c + h, c - h }, { c + h, c - h, c + h, c + h },
        { c + h, c + h, c - h, c + h }, { c - h + 1, c + h - 1, c + h - 1, c - h + 1 },
    };
    for (int i = 0; i < 5; i++) {
        mr_img_capsule(im, P[i][0], P[i][1], P[i][2], P[i][3], 1.5f, 0xF0D6A0, 1);
        mr_img_disc(im, P[i][2], P[i][3], 2.4f, 0xD8402A, 1);
    }
}

/* --- layout ------------------------------------------------------------------------- */

static void place(mr_scene_t *s)
{
    fos_t *F = ST;
    bool split = F->cap > 15;
    int S = F->S, gap = 16;
    int y0 = split ? 130 : 114;
    for (int p = 0; p < 2; p++) {
        int x0 = p * (MR_W / 2);
        for (int k = 0; k < F->cap; k++) {
            int q = k / 5, m = k % 5;
            int col = split ? q / 3 : 0, row = split ? q % 3 : q;
            float cx = split ? x0 + (col ? 134 : 50) : x0 + 92;
            float cy = y0 + row * (S + gap) + S * 0.5f;
            static const float DX[5] = { -0.5f, 0, 0.5f, 0, 0 }, DY[5] = { 0, -0.5f, 0, 0.5f, 0 };
            uint32_t hs = mr_hash((uint32_t)(p * 1000 + k) * 2654435761u);
            float x = cx + DX[m] * S + (float)((int)(hs & 3) - 1) * 0.7f;
            float y = cy + DY[m] * S + (float)((int)((hs >> 2) & 3) - 1) * 0.7f;
            mr_pcs_place(&F->pcs, p, k, x, y, &F->im[m][(hs >> 8) % VARS]);
        }
    }
}

static void build(mr_scene_t *s)
{
    fos_t *F = (fos_t *)mr_alloc(sizeof(fos_t));
    s->st = F;
    if (!F) return;
    F->cap = s->m->target > 15 ? 30 : 15;
    bool split = F->cap > 15;
    F->S = split ? 46 : 50;
    F->L = F->S;
    F->T = 6;
    F->spr = (int)(F->L * 1.22f) + 16;
    for (int kd = 0; kd < 5; kd++) {
        for (int v = 0; v < VARS; v++) {
            mr_img_t *im = &F->im[kd][v];
            if (!mr_img_new(im, F->spr, F->spr)) continue;
            float L = kd == 4 ? F->L * 1.22f : (float)F->L;
            match_draw(im, L, (float)F->T, KIND_ANG[kd], (uint32_t)(kd * 7 + v * 31 + 1));
        }
    }

    felt_draw(s->cv, MR_BAR);
    mr_cv_keep(s->cv);

    for (int p = 0; p < 2; p++) {
        int x0 = p * (MR_W / 2);
        lv_obj_t *n = mr_label(s->obj, aos_font_body, mr_player_color(s->mode, p),
                               mr_player_name(s->mode, 2, p));
        lv_obj_set_width(n, MR_W / 2 - 8);
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(n, x0 + 4, 46);
        F->score[p] = mr_label(s->obj, aos_font_title, 0xFFFFFF, "0");
        lv_obj_set_width(F->score[p], MR_W / 2 - 8);
        lv_obj_set_style_text_align(F->score[p], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(F->score[p], x0 + 4, 70);
        if (split) {
            lv_obj_t *a = mr_label(s->obj, aos_font_small, 0xBFD9C4, _("malas"));
            lv_obj_set_width(a, 84);
            lv_obj_set_style_text_align(a, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(a, x0 + 8, 104);
            lv_obj_t *b = mr_label(s->obj, aos_font_small, 0xBFD9C4, _("buenas"));
            lv_obj_set_width(b, 84);
            lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(b, x0 + 92, 104);
        }
    }
    if (!mr_pcs_init(&F->pcs, s->obj, 2, F->cap)) return;
    F->pcs.drop_x = 22;
    place(s);

    F->wins = mr_label(s->obj, aos_font_small, 0x9FC2A8, "");
    lv_obj_set_width(F->wins, MR_W);
    lv_obj_set_style_text_align(F->wins, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(F->wins, 0, MR_TOUCH_BOT + 10);

    for (int p = 0; p < 2; p++) {
        int x0 = p * (MR_W / 2);
        mr_zone(s, x0 + 4, MR_BAR + 2, MR_W / 2 - 8, 304 - MR_BAR - 2, p);
        mr_minus(s, x0 + 22, 308, MR_W / 2 - 44, 48, p);
    }
}

static void sfree(mr_scene_t *s)
{
    fos_t *F = ST;
    if (!F) return;
    mr_pcs_free(&F->pcs);
    for (int kd = 0; kd < 5; kd++)
        for (int v = 0; v < VARS; v++) mr_img_free(&F->im[kd][v]);
    mr_free(F);
    s->st = NULL;
}

static void sync(mr_scene_t *s, bool anim)
{
    fos_t *F = ST;
    if (!F || !F->pcs.pc) return;
    const mr_mode_t *m = s->m;
    bool kick = false;
    for (int p = 0; p < 2; p++) {
        char b[8];
        lv_snprintf(b, sizeof b, "%d", m->s.pts[p]);
        lv_label_set_text(F->score[p], b);
        kick |= mr_pcs_sync(&F->pcs, s->cv, p, m->s.pts[p], anim);
    }
    if (!anim) mr_pcs_paint_all(&F->pcs, s->cv);
    char w[48];
    lv_snprintf(w, sizeof w, "%s %d - %d", _("Ganadas:"), m->s.wins[0], m->s.wins[1]);
    lv_label_set_text(F->wins, w);
    if (kick) mr_kick();
}

static bool frame(mr_scene_t *s, uint32_t now)
{
    fos_t *F = ST;
    return F && F->pcs.pc && mr_pcs_frame(&F->pcs, s->cv, now);
}

const mr_scene_ops_t mr_fosforos_ops = { build, sfree, sync, frame };
