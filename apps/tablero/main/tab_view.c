/*
 * TABLERO - the board on the screen (see tab_view.h)
 */
#include "tab_view.h"

#include <math.h>
#include <string.h>

enum { A_NONE = 0, A_DROP, A_POP, A_FLIP, A_SLIDE, A_VANISH };

#define PI 3.14159265f

static const struct {
    uint8_t  look;
    uint32_t base, rim;
} LOOKS[TB_GAMES][5] = {
    { { 0, 0, 0 }, { TB_LOOK_C4, 0xE2322B, 0x8A1510 }, { TB_LOOK_C4, 0xF7C836, 0xA97B0B }, { 0, 0, 0 }, { 0, 0, 0 } },
    { { 0, 0, 0 }, { TB_LOOK_DISC, 0x2B2B2E, 0x070707 }, { TB_LOOK_DISC, 0xF4F2EC, 0xA3A19B }, { 0, 0, 0 }, { 0, 0, 0 } },
    { { 0, 0, 0 },
      { TB_LOOK_MAN, 0xF0E3C6, 0xA08660 },
      { TB_LOOK_MAN, 0x70361F, 0x2A120A },
      { TB_LOOK_KING, 0xF0E3C6, 0xA08660 },
      { TB_LOOK_KING, 0x70361F, 0x2A120A } },
};

static void geom(int game, int *cell, int *ox, int *oy, int *border, int *d)
{
    if (game == TB_C4) {
        *cell = 48;
        *ox = 8;
        *oy = 56;
        *border = 8;
        *d = 41;
    } else {
        *cell = 44;
        *ox = 0;
        *oy = 0;
        *border = 0;
        *d = game == TB_RV ? 37 : 36;
    }
}

bool tab_view_piece_sprite(tab_spr_t *s, int game, int piece, int d)
{
    if (game < 0 || game >= TB_GAMES || piece < 1 || piece > 4 || !LOOKS[game][piece].base) return false;
    return tab_paint_piece(s, d, LOOKS[game][piece].look, LOOKS[game][piece].base, LOOKS[game][piece].rim);
}

bool tab_view_init(tab_view_t *v)
{
    memset(v, 0, sizeof *v);
    v->game = -1;
    v->sel = -1;
    v->hover = -1;
    v->fb.w = TB_BW;
    v->fb.h = TB_BH;
    v->fb.px = tab_alloc((size_t)TB_BW * TB_BH * 2);
    v->bg = tab_alloc((size_t)TB_BW * TB_BH * 2);
    if (!v->fb.px || !v->bg) return false;
    memset(v->fb.px, 0, (size_t)TB_BW * TB_BH * 2);
    return true;
}

static void free_game(tab_view_t *v)
{
    for (int i = 0; i < 5; i++) tab_spr_free(&v->spr[i]);
    tab_spr_free(&v->frame);
    v->ready = false;
    v->game = -1;
}

void tab_view_free(tab_view_t *v)
{
    free_game(v);
    if (v->fb.px) tab_free(v->fb.px);
    if (v->bg) tab_free(v->bg);
    v->fb.px = NULL;
    v->bg = NULL;
}

bool tab_view_setup(tab_view_t *v, int game, bool flip)
{
    if (!v->fb.px) return false;
    if (v->game != game) {
        free_game(v);
        v->game = game;
        geom(game, &v->cell, &v->ox, &v->oy, &v->border, &v->d);
        v->cols = tab_cols(game);
        v->rows = tab_rows(game);
        v->m = tab_piece_margin(v->d);
        v->S = v->d + 2 * v->m;
        bool ok = true;
        for (int p = 1; p <= 4; p++) {
            if (LOOKS[game][p].base) ok &= tab_view_piece_sprite(&v->spr[p], game, p, v->d);
        }
        if (game == TB_C4) ok &= tab_paint_c4_frame(&v->frame, TB_BW, TB_BH, v->ox, v->oy, v->cell, v->border);
        v->ready = ok;
        v->flip = !flip;            /* forces the background below */
    }
    if (v->flip != flip) {
        v->flip = flip;
        switch (game) {
        case TB_C4: tab_paint_c4_back(v->bg, TB_BW, TB_BH); break;
        case TB_RV: tab_paint_felt(v->bg, TB_BW, TB_BH, v->ox, v->oy, v->cell); break;
        default:    tab_paint_wood(v->bg, TB_BW, TB_BH, v->ox, v->oy, v->cell, flip); break;
        }
    }
    memset(v->anim, 0, sizeof v->anim);
    memset(v->hidden, 0, sizeof v->hidden);
    v->nlast = 0;
    v->hints = v->targets = v->movable = v->path_done = 0;
    v->sel = v->hover = -1;
    v->win = false;
    v->dim_others = false;
    return v->ready;
}

/* -------------------------------------------------------------------------- */
/* Geometry                                                                    */

static void cell_xy(const tab_view_t *v, int cell, int *x, int *y)
{
    int r = cell / v->cols, c = cell % v->cols;
    int sc = v->flip ? v->cols - 1 - c : c;
    int sr = v->flip ? r : v->rows - 1 - r;
    *x = v->ox + sc * v->cell;
    *y = v->oy + sr * v->cell;
}

void tab_view_center(const tab_view_t *v, int cell, int *x, int *y)
{
    cell_xy(v, cell, x, y);
    *x += v->cell / 2;
    *y += v->cell / 2;
}

int tab_view_hit(const tab_view_t *v, int x, int y)
{
    if (v->game < 0) return -1;
    int sc = (x - v->ox) / v->cell;
    if (x < v->ox || sc >= v->cols) return -1;
    if (v->game == TB_C4) return y >= 0 && y < TB_BH ? sc : -1;
    int sr = (y - v->oy) / v->cell;
    if (y < v->oy || sr >= v->rows) return -1;
    int c = v->flip ? v->cols - 1 - sc : sc;
    int r = v->flip ? sr : v->rows - 1 - sr;
    return r * v->cols + c;
}

static tab_rect_t piece_rect(const tab_view_t *v, float cx, float cy, float scale)
{
    float h = v->S * 0.5f * (scale > 1 ? scale : 1) + 1;
    tab_rect_t r = { (int16_t)floorf(cx - h), (int16_t)floorf(cy - h), (int16_t)ceilf(cx + h) + 1,
                    (int16_t)ceilf(cy + h) + 1 };
    return r;
}

static tab_rect_t cell_rect(const tab_view_t *v, int cell)
{
    int x, y;
    tab_view_center(v, cell, &x, &y);
    tab_rect_t r = piece_rect(v, (float)x, (float)y, 1.0f);
    int cx, cy;
    cell_xy(v, cell, &cx, &cy);
    tab_rect_t c = tab_rect(cx - 1, cy - 1, v->cell + 2, v->cell + 2);
    return tab_rect_union(&r, &c);
}

/* -------------------------------------------------------------------------- */
/* Dirt                                                                        */

static void dirty(tab_view_t *v, tab_rect_t r)
{
    tab_rect_t all = { 0, 0, TB_BW, TB_BH };
    if (!tab_rect_clip(&r, &all)) return;
    for (int i = 0; i < v->ndirty; i++) {
        tab_rect_t *d = &v->dirty[i];
        /* inside one already, or overlapping enough to merge */
        if (r.x0 >= d->x0 && r.y0 >= d->y0 && r.x1 <= d->x1 && r.y1 <= d->y1) return;
    }
    if (v->ndirty < TB_DIRTY) {
        v->dirty[v->ndirty++] = r;
        return;
    }
    /* full: merge with the one it grows least */
    int best = 0;
    long bestg = -1;
    for (int i = 0; i < v->ndirty; i++) {
        tab_rect_t u = tab_rect_union(&v->dirty[i], &r);
        long g = (long)(u.x1 - u.x0) * (u.y1 - u.y0) -
                 (long)(v->dirty[i].x1 - v->dirty[i].x0) * (v->dirty[i].y1 - v->dirty[i].y0);
        if (bestg < 0 || g < bestg) {
            bestg = g;
            best = i;
        }
    }
    v->dirty[best] = tab_rect_union(&v->dirty[best], &r);
}

void tab_view_dirty_all(tab_view_t *v)
{
    v->ndirty = 1;
    v->dirty[0] = tab_rect(0, 0, TB_BW, TB_BH);
}

void tab_view_marks_changed(tab_view_t *v)
{
    tab_view_dirty_all(v);
}

void tab_view_show(tab_view_t *v, const tab_state_t *st)
{
    v->st = *st;
    memset(v->anim, 0, sizeof v->anim);
    memset(v->hidden, 0, sizeof v->hidden);
    tab_view_dirty_all(v);
}

/* -------------------------------------------------------------------------- */
/* Animations                                                                  */

static tab_anim_t *anim_new(tab_view_t *v, int kind, int cell, uint32_t t0, int dur)
{
    for (int i = 0; i < TB_ANIMS; i++) {
        tab_anim_t *a = &v->anim[i];
        if (a->active) continue;
        memset(a, 0, sizeof *a);
        a->kind = (uint8_t)kind;
        a->cell = (uint8_t)cell;
        a->t0 = t0;
        a->dur = (uint16_t)dur;
        a->active = true;
        if (cell < TB_MAX_CELLS) v->hidden[cell]++;
        return a;
    }
    return NULL;
}

static int cheb(const tab_view_t *v, int a, int b)
{
    int dc = a % v->cols - b % v->cols, dr = a / v->cols - b / v->cols;
    if (dc < 0) dc = -dc;
    if (dr < 0) dr = -dr;
    return dc > dr ? dc : dr;
}

/* a slide's length in cells, and how far along it a cell lies */
#define SLIDE_CELL_MS 75
#define SLIDE_SEG_MS  70

static int slide_ms(const tab_view_t *v, const uint8_t *path, int n)
{
    int ms = 0;
    for (int i = 1; i < n; i++) ms += cheb(v, path[i - 1], path[i]) * SLIDE_CELL_MS + SLIDE_SEG_MS;
    return ms;
}

void tab_view_animate(tab_view_t *v, const tab_state_t *before, const tab_state_t *after, const tab_move_t *m,
                     uint32_t now)
{
    v->st = *after;
    int cells = v->cols * v->rows;
    if (m->n == 0) return;          /* a pass moves nothing */
    if (v->game == TB_C4) {
        int cell = m->step[0];
        int x, y;
        tab_view_center(v, cell, &x, &y);
        /* falls from the hanging place: g so that the whole column is ~0.38 s */
        float dist = (float)(y - v->cell / 2);
        int fall = (int)sqrtf(2.0f * dist / 0.004f);
        tab_anim_t *a = anim_new(v, A_DROP, cell, now, fall + 120);
        if (a) {
            a->to = (uint8_t)tab_piece(after, cell);
            a->path[0] = (uint8_t)(fall > 255 * 4 ? 255 : fall / 4);
        }
        return;
    }
    if (v->game == TB_RV) {
        int placed = m->step[0];
        tab_anim_t *a = anim_new(v, A_POP, placed, now, 190);
        if (a) a->to = (uint8_t)tab_piece(after, placed);
        for (int c = 0; c < cells; c++) {
            if (c == placed) continue;
            int p0 = tab_piece(before, c), p1 = tab_piece(after, c);
            if (p0 && p1 && p0 != p1) {
                tab_anim_t *f = anim_new(v, A_FLIP, c, now + 90 + (uint32_t)(cheb(v, c, placed) - 1) * 75, 320);
                if (f) {
                    f->from = (uint8_t)p0;
                    f->to = (uint8_t)p1;
                }
            }
        }
        return;
    }
    /* draughts: the piece slides along its landings; what it took vanishes as it passes */
    int last = m->step[m->n - 1];
    tab_anim_t *a = anim_new(v, A_SLIDE, last, now, slide_ms(v, m->step, m->n));
    if (!a) return;
    a->from = (uint8_t)tab_piece(before, m->step[0]);
    a->to = (uint8_t)tab_piece(after, last);
    a->npath = m->n;
    memcpy(a->path, m->step, m->n);
    int t = 0;
    for (int i = 1; i < m->n; i++) {
        int s0 = m->step[i - 1], s1 = m->step[i];
        int len = cheb(v, s0, s1);
        int dc = (s1 % v->cols > s0 % v->cols) ? 1 : -1, dr = (s1 / v->cols > s0 / v->cols) ? 1 : -1;
        for (int k = 1; k < len; k++) {
            int c = s0 + k * (dr * v->cols + dc);
            int p = tab_piece(before, c);
            if (p && !tab_piece(after, c)) {
                /* it goes when the slider is over it */
                float frac = (float)k / (float)len;
                uint32_t when = now + (uint32_t)(t + frac * (len * SLIDE_CELL_MS + SLIDE_SEG_MS));
                tab_anim_t *g = anim_new(v, A_VANISH, c, when, 220);
                if (g) g->from = (uint8_t)p;
            }
        }
        t += len * SLIDE_CELL_MS + SLIDE_SEG_MS;
    }
}

bool tab_view_busy(const tab_view_t *v)
{
    for (int i = 0; i < TB_ANIMS; i++) {
        if (v->anim[i].active) return true;
    }
    return false;
}

static float ease_io(float t)
{
    return t < 0.5f ? 2 * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) / 2;
}

/* where an animation draws at 'now': centre, scales, sprite, opacity */
typedef struct {
    float cx, cy, sx, sy;
    int   piece, opa;
    bool  draw;
} pose_t;

static pose_t pose(const tab_view_t *v, const tab_anim_t *a, uint32_t now)
{
    pose_t p = { 0, 0, 1, 1, a->to, 255, true };
    int x, y;
    tab_view_center(v, a->cell, &x, &y);
    p.cx = (float)x;
    p.cy = (float)y;
    int32_t el = (int32_t)(now - a->t0);
    float u = a->dur ? (float)el / a->dur : 1;
    if (u < 0) u = 0;
    if (u > 1) u = 1;
    switch (a->kind) {
    case A_DROP: {
        float y0 = v->cell * 0.5f, y1 = (float)y;
        int fall = a->path[0] * 4;
        if (el < fall) {
            float t = (float)(el < 0 ? 0 : el);
            p.cy = y0 + 0.5f * 0.004f * t * t;
            if (p.cy > y1) p.cy = y1;
        } else {
            float b = (float)(el - fall) / 120.0f;
            if (b > 1) b = 1;
            p.cy = y1 - 5.0f * sinf(PI * b) * (1 - b * 0.3f);
        }
        break;
    }
    case A_POP: {
        float e = 1 - (1 - u) * (1 - u);
        p.sx = p.sy = 1.35f - 0.35f * e;
        p.opa = (int)(255 * (u < 0.5f ? u * 2 : 1));
        break;
    }
    case A_FLIP:
        if (el < 0) {
            p.piece = a->from;
            break;
        }
        p.sx = fabsf(cosf(PI * u));
        if (p.sx < 0.06f) p.sx = 0.06f;
        p.sy = 1.0f + 0.10f * sinf(PI * u);
        p.cy -= 3.0f * sinf(PI * u);
        p.piece = u < 0.5f ? a->from : a->to;
        break;
    case A_SLIDE: {
        /* the distance along the path, each segment eased on its own */
        int t = el < 0 ? 0 : el;
        int acc = 0;
        int i = 1;
        float fx = 0, fy = 0;
        int ax, ay, bx, by;
        tab_view_center(v, a->path[0], &ax, &ay);
        fx = (float)ax;
        fy = (float)ay;
        for (; i < a->npath; i++) {
            int seg = cheb(v, a->path[i - 1], a->path[i]) * SLIDE_CELL_MS + SLIDE_SEG_MS;
            tab_view_center(v, a->path[i - 1], &ax, &ay);
            tab_view_center(v, a->path[i], &bx, &by);
            if (t < acc + seg) {
                float s = ease_io((float)(t - acc) / seg);
                fx = ax + (bx - ax) * s;
                fy = ay + (by - ay) * s;
                /* lifted in the middle of each hop */
                float lift = sinf(PI * s);
                p.sx = p.sy = 1.0f + 0.10f * lift;
                fy -= 4.0f * lift;
                break;
            }
            acc += seg;
            fx = (float)bx;
            fy = (float)by;
        }
        p.cx = fx;
        p.cy = fy;
        p.piece = a->from;
        break;
    }
    case A_VANISH:
        p.piece = a->from;
        if (el > 0) {
            p.sx = p.sy = 1.0f - 0.45f * u;
            p.opa = (int)(255 * (1 - u));
        }
        break;
    }
    if (p.opa <= 0) p.draw = false;
    return p;
}

static tab_rect_t pose_rect(const tab_view_t *v, const pose_t *p)
{
    float s = p->sx > p->sy ? p->sx : p->sy;
    return piece_rect(v, p->cx, p->cy, s);
}

static void anim_end(tab_view_t *v, tab_anim_t *a)
{
    a->active = false;
    if (a->cell < TB_MAX_CELLS && v->hidden[a->cell]) v->hidden[a->cell]--;
    dirty(v, a->last);
    dirty(v, cell_rect(v, a->cell));
    if (a->kind == A_SLIDE && v->sound) v->sound(a->to != a->from ? TB_SND_CROWN : TB_SND_STEP);
}

/* -------------------------------------------------------------------------- */
/* The compositor                                                              */

static int rnd_i(float f)
{
    return (int)floorf(f + 0.5f);
}

static void draw_piece(tab_view_t *v, const tab_rect_t *clip, int piece, float cx, float cy, float sx, float sy,
                       int opa)
{
    if (piece < 1 || piece > 4 || !v->spr[piece].data) return;
    const tab_spr_t *s = &v->spr[piece];
    if (sx == 1.0f && sy == 1.0f) {
        tab_blit(&v->fb, clip, s, rnd_i(cx) - s->w / 2, rnd_i(cy) - s->h / 2, opa);
    } else {
        tab_blit_scaled(&v->fb, clip, s, rnd_i(cx), rnd_i(cy), sx, sy, opa);
    }
}

static bool is_last(const tab_view_t *v, int cell)
{
    for (int i = 0; i < v->nlast; i++) {
        if (v->last[i] == cell) return true;
    }
    return false;
}

static void paint(tab_view_t *v, const tab_rect_t *r, uint32_t now)
{
    tab_copy(&v->fb, v->bg, r);
    int cells = v->cols * v->rows;
    int half = v->S / 2 + 1;

    /* marks under the pieces (draughts): the last move, the lifted piece, who must take */
    if (v->game == TB_DM) {
        for (int c = 0; c < cells; c++) {
            uint64_t bit = tab_bit(c);
            bool last = is_last(v, c), sel = c == v->sel, must = (v->movable & bit) != 0;
            bool done = (v->path_done & bit) != 0;
            if (!last && !sel && !must && !done) continue;
            int x, y;
            cell_xy(v, c, &x, &y);
            tab_rect_t cr = tab_rect(x, y, v->cell, v->cell);
            if (sel) tab_fill(&v->fb, r, &cr, 0x3DDC84, 110);
            else if (done) tab_fill(&v->fb, r, &cr, 0x3DDC84, 70);
            else if (must) tab_fill(&v->fb, r, &cr, 0xFF9F0A, 85);
            else if (last) tab_fill(&v->fb, r, &cr, 0xF5D76E, 75);
        }
    }

    /* the pieces that stand still */
    for (int c = 0; c < cells; c++) {
        int p = tab_piece(&v->st, c);
        if (!p || v->hidden[c]) continue;
        int x, y;
        tab_view_center(v, c, &x, &y);
        if (x + half < r->x0 || x - half >= r->x1 || y + half < r->y0 || y - half >= r->y1) continue;
        int opa = 255;
        if (v->dim_others) {
            bool w = false;
            for (int k = 0; k < 4; k++) w |= v->win_cells[k] == c;
            if (!w) opa = 120;
        }
        draw_piece(v, r, p, (float)x, (float)y, 1, 1, opa);
    }

    /* the ones that move: those that vanish under those that slide */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < TB_ANIMS; i++) {
            tab_anim_t *a = &v->anim[i];
            if (!a->active || (pass == 0) != (a->kind == A_VANISH)) continue;
            pose_t p = pose(v, a, now);
            if (!p.draw) continue;
            draw_piece(v, r, p.piece, p.cx, p.cy, p.sx, p.sy, p.opa);
        }
    }

    /* four in a row: the frame over the discs, a disc hanging above it */
    if (v->game == TB_C4) {
        tab_blit(&v->fb, r, &v->frame, 0, 0, 255);
        if (v->hover >= 0 && v->hover < v->cols) {
            int x = v->ox + v->hover * v->cell + v->cell / 2;
            draw_piece(v, r, v->hover_piece, (float)x, v->cell * 0.5f, 1, 1, 235);
        }
    }

    /* marks over the pieces */
    for (int c = 0; c < cells; c++) {
        uint64_t bit = tab_bit(c);
        int x, y;
        tab_view_center(v, c, &x, &y);
        if (x + half < r->x0 || x - half >= r->x1 || y + half < r->y0 || y - half >= r->y1) continue;
        if ((v->hints & bit) && !tab_piece(&v->st, c)) {
            tab_dot(&v->fb, r, (float)x, (float)y, v->cell * 0.13f, v->hint_rgb, 120);
            tab_ring(&v->fb, r, (float)x, (float)y, v->cell * 0.13f, 1.4f, 0x0A2A16, 90);
        }
        if (v->targets & bit) {
            tab_dot(&v->fb, r, (float)x, (float)y, v->cell * 0.17f, 0x3DDC84, 200);
            tab_ring(&v->fb, r, (float)x, (float)y, v->cell * 0.17f, 1.5f, 0x0B3A1E, 140);
        }
        if (c == v->sel) tab_ring(&v->fb, r, (float)x, (float)y, v->d * 0.5f + 1.5f, 3.0f, 0x3DDC84, 255);
        if (is_last(v, c) && !v->hidden[c] && v->game != TB_DM && tab_piece(&v->st, c)) {
            uint32_t col = v->game == TB_RV ? 0xFF5A36 : 0xFFFFFF;
            tab_dot(&v->fb, r, (float)x, (float)y, v->game == TB_RV ? 3.6f : 4.0f, col, 230);
        }
    }

    /* the four that won, pulsing for a while */
    if (v->win) {
        float ph = 0.5f + 0.5f * sinf((float)(now - v->win_t0) * 0.009f);
        if ((int32_t)(now - v->win_t0) > 2600) ph = 1.0f;
        for (int k = 0; k < 4; k++) {
            int x, y;
            tab_view_center(v, v->win_cells[k], &x, &y);
            tab_ring(&v->fb, r, (float)x, (float)y, v->d * 0.5f - 2.0f, 3.0f + 1.5f * ph, 0xFFFFFF,
                    (int)(150 + 105 * ph));
        }
    }
}

void tab_view_frame(tab_view_t *v, uint32_t now)
{
    if (!v->ready) return;
    for (int i = 0; i < TB_ANIMS; i++) {
        tab_anim_t *a = &v->anim[i];
        if (!a->active) continue;
        pose_t p = pose(v, a, now);
        tab_rect_t pr = pose_rect(v, &p);
        tab_rect_t u = tab_rect_union(&a->last, &pr);
        dirty(v, u);
        a->last = pr;
        int32_t el = (int32_t)(now - a->t0);
        if (!a->sounded && v->sound) {
            if (a->kind == A_FLIP && el > a->dur / 2) {
                a->sounded = true;
                v->sound(TB_SND_FLIP);
            } else if (a->kind == A_DROP && el > a->path[0] * 4) {
                a->sounded = true;
                v->sound(TB_SND_LAND);
            } else if (a->kind == A_VANISH && el > 0) {
                a->sounded = true;
                v->sound(TB_SND_TAKE);
            }
        }
        if (el >= a->dur) anim_end(v, a);
    }
    if (v->win && (int32_t)(now - v->win_t0) < 2800) {
        for (int k = 0; k < 4; k++) dirty(v, cell_rect(v, v->win_cells[k]));
    }
    if (!v->ndirty) return;
    lv_area_t co;
    if (v->canvas) lv_obj_get_coords(v->canvas, &co);
    for (int i = 0; i < v->ndirty; i++) {
        paint(v, &v->dirty[i], now);
        if (v->canvas) {
            lv_area_t a = { co.x1 + v->dirty[i].x0, co.y1 + v->dirty[i].y0, co.x1 + v->dirty[i].x1 - 1,
                            co.y1 + v->dirty[i].y1 - 1 };
            lv_obj_invalidate_area(v->canvas, &a);
        }
    }
    v->ndirty = 0;
}

int tab_view_check(tab_view_t *v, uint32_t now, int *first_x, int *first_y)
{
    if (!v->ready) return 0;
    size_t bytes = (size_t)TB_BW * TB_BH * 2;
    uint16_t *mine = v->fb.px, *full = tab_alloc(bytes);
    if (!full) return 0;
    v->fb.px = full;
    tab_rect_t all = { 0, 0, TB_BW, TB_BH };
    paint(v, &all, now);
    v->fb.px = mine;
    int diff = 0, fx = -1, fy = -1;
    for (int i = 0; i < TB_BW * TB_BH; i++) {
        if (mine[i] != full[i]) {
            if (!diff) {
                fx = i % TB_BW;
                fy = i / TB_BW;
            }
            diff++;
        }
    }
    tab_free(full);
    *first_x = fx;
    *first_y = fy;
    return diff;
}

/* -------------------------------------------------------------------------- */
/* The menu's pictures                                                         */

void tab_view_thumb(int game, uint16_t *px, int w, int h)
{
    int cols = tab_cols(game), rows = tab_rows(game);
    int cell = (w - 4) / cols;
    if ((h - 4) / rows < cell) cell = (h - 4) / rows;
    int ox = (w - cell * cols) / 2, oy = (h - cell * rows) / 2;
    tab_fb_t fb = { px, w, h };
    tab_rect_t all = { 0, 0, (int16_t)w, (int16_t)h };
    static const uint8_t C4[] = { 3, 1, 4, 2, 10, 2, 2, 1, 11, 1, 17, 2, 9, 1, 16, 1, 5, 2, 24, 2 };
    static const uint8_t RV[] = { 27, 2, 28, 1, 35, 1, 36, 1, 37, 1, 44, 2, 19, 2, 20, 1 };
    static const uint8_t DM[] = { 0,  1, 2,  1, 4,  1, 9, 1, 13, 1, 11, 1, 18, 1, 20, 1, 22, 1, 27, 1, 29, 3,
                                  41, 2, 43, 2, 47, 2, 50, 2, 52, 2, 54, 2, 57, 2, 61, 2, 63, 2, 36, 4 };
    const uint8_t *pos = game == TB_C4 ? C4 : game == TB_RV ? RV : DM;
    int np = (int)(game == TB_C4 ? sizeof C4 : game == TB_RV ? sizeof RV : sizeof DM) / 2;
    tab_spr_t frame;
    memset(&frame, 0, sizeof frame);
    if (game == TB_C4) {
        tab_paint_c4_back(px, w, h);
        tab_paint_c4_frame(&frame, w, h, ox, oy, cell, 3);
    } else if (game == TB_RV) {
        tab_paint_felt(px, w, h, ox, oy, cell);
    } else {
        tab_paint_wood(px, w, h, ox, oy, cell, false);
    }
    int d = game == TB_C4 ? cell * 86 / 100 : cell * 82 / 100;
    tab_spr_t spr[5];
    memset(spr, 0, sizeof spr);
    for (int p = 1; p <= 4; p++) {
        if (LOOKS[game][p].base) tab_view_piece_sprite(&spr[p], game, p, d);
    }
    for (int i = 0; i < np; i++) {
        int cell_i = pos[i * 2], p = pos[i * 2 + 1];
        int r = cell_i / cols, c = cell_i % cols;
        int x = ox + c * cell + cell / 2, y = oy + (rows - 1 - r) * cell + cell / 2;
        if (spr[p].data) tab_blit(&fb, &all, &spr[p], x - spr[p].w / 2, y - spr[p].h / 2, 255);
    }
    if (game == TB_C4) tab_blit(&fb, &all, &frame, 0, 0, 255);
    tab_spr_free(&frame);
    for (int p = 1; p <= 4; p++) tab_spr_free(&spr[p]);
}
