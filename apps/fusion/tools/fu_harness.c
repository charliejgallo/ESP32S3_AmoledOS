/*
 * Fusión's bench: the rules and the compositor, with cc alone (no LVGL).
 *
 *   cc -O2 -I apps/fusion/main apps/fusion/tools/fu_harness.c \
 *      apps/fusion/main/fu_core.c apps/fusion/main/fu_draw.c -lm -o /tmp/fu_harness
 *   /tmp/fu_harness [frames]
 *
 * 1. Lines with known answers (merges once per move, stones cut the line).
 * 2. Thousands of random games: a move keeps the sum of the tiles, what it
 *    reports (slides, merges, points) matches the grids before and after.
 * 3. The compositor: random visuals that appear, slide, scale, change layer
 *    and vanish over a background that changes too; after every frame the
 *    screen must equal a full repaint, pixel for pixel. A rectangle that a
 *    change forgot to mark shows up on the first frame it happens.
 */
#include "fu_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- rules */

static void set_row(fu_grid_t *g, int n, int r, const uint8_t *v)
{
    for (int c = 0; c < n; c++) {
        g->v[r][c] = v[c];
        g->id[r][c] = v[c] ? fu_new_id() : 0;
    }
}

static void line_case(const char *name, const uint8_t in[4], int dir, const uint8_t want[4], uint32_t pts)
{
    fu_grid_t g;
    memset(&g, 0, sizeof g);
    set_row(&g, 4, 0, in);
    fu_move_t m;
    fu_core_move(&g, 4, dir, &m);
    for (int c = 0; c < 4; c++) CHECK(g.v[0][c] == want[c], "%s: cell %d is %d, not %d", name, c, g.v[0][c], want[c]);
    CHECK(m.points == pts, "%s: %u points, not %u", name, m.points, pts);
}

static void rules_known(void)
{
    const uint8_t B = FU_BLOCK;
    line_case("2 2 4 _ left", (uint8_t[]){ 1, 1, 2, 0 }, FU_LEFT, (uint8_t[]){ 2, 2, 0, 0 }, 4);
    line_case("2 2 2 2 left", (uint8_t[]){ 1, 1, 1, 1 }, FU_LEFT, (uint8_t[]){ 2, 2, 0, 0 }, 8);
    line_case("2 2 2 2 right", (uint8_t[]){ 1, 1, 1, 1 }, FU_RIGHT, (uint8_t[]){ 0, 0, 2, 2 }, 8);
    line_case("2 _ 2 4 right", (uint8_t[]){ 1, 0, 1, 2 }, FU_RIGHT, (uint8_t[]){ 0, 0, 2, 2 }, 4);
    line_case("4 2 2 _ left", (uint8_t[]){ 2, 1, 1, 0 }, FU_LEFT, (uint8_t[]){ 2, 2, 0, 0 }, 4);
    line_case("2 B 2 _ left", (uint8_t[]){ 1, B, 1, 0 }, FU_LEFT, (uint8_t[]){ 1, B, 1, 0 }, 0);
    line_case("_ 2 B _ 2 left", (uint8_t[]){ 0, 1, B, 1 }, FU_LEFT, (uint8_t[]){ 1, 0, B, 1 }, 0);
    line_case("2 2 B 2 right", (uint8_t[]){ 1, 1, B, 1 }, FU_RIGHT, (uint8_t[]){ 0, 2, B, 1 }, 4);

    fu_grid_t g;
    memset(&g, 0, sizeof g);
    uint8_t full[3][3] = { { 1, 2, 1 }, { 2, 1, 2 }, { 1, 2, 1 } };
    for (int r = 0; r < 3; r++) set_row(&g, 3, r, full[r]);
    CHECK(!fu_core_can_move(&g, 3), "a checkerboard 3x3 has no move");
    g.v[2][2] = 2;
    CHECK(fu_core_can_move(&g, 3), "two 4s side by side are a move");
}

static uint64_t sum_of(const fu_grid_t *g, int n)
{
    uint64_t s = 0;
    for (int r = 0; r < n; r++)
        for (int c = 0; c < n; c++)
            if (g->v[r][c] && g->v[r][c] != FU_BLOCK) s += 1ull << g->v[r][c];
    return s;
}

static void rules_random(int games)
{
    long moves = 0;
    int best = 0;
    for (int k = 0; k < games; k++) {
        int n = FU_NMIN + k % (FU_NMAX - FU_NMIN + 1);
        int mode = (k / 3) % FU_MODES;
        fu_game_new(n, mode, (uint32_t)k * 7919u + 1);
        for (int step = 0; step < 5000 && fu_core_can_move(&fu_G.g, n); step++) {
            fu_grid_t before = fu_G.g;
            fu_move_t m;
            int dir = (int)(fu_rng() % 4);
            if (!fu_core_move(&fu_G.g, n, dir, &m)) {
                CHECK(memcmp(&before, &fu_G.g, sizeof before) == 0, "a move that did nothing changed the grid");
                continue;
            }
            moves++;
            CHECK(sum_of(&before, n) == sum_of(&fu_G.g, n), "the sum changed in a move");
            uint32_t pts = 0;
            for (int i = 0; i < m.nmerges; i++) {
                pts += 1u << m.merge[i].exp;
                CHECK(fu_G.g.v[m.merge[i].r][m.merge[i].c] == m.merge[i].exp, "a merge is not where it says");
                CHECK(fu_G.g.id[m.merge[i].r][m.merge[i].c] == m.merge[i].id, "a merge's id is not the cell's");
            }
            CHECK(pts == m.points, "points %u, merges say %u", m.points, pts);
            int gone = 0;
            for (int i = 0; i < m.nslides; i++) {
                const fu_slide_t *s = &m.slide[i];
                CHECK(before.id[s->r0][s->c0] == s->id, "a slide does not start at its tile");
                if (s->gone) gone++;
                else CHECK(fu_G.g.id[s->r1][s->c1] == s->id, "a slide does not end at its tile");
            }
            CHECK(gone == m.nmerges, "%d swallowed, %d merges", gone, m.nmerges);
            for (int r = 0; r < n; r++)
                for (int c = 0; c < n; c++)
                    if (before.v[r][c] == FU_BLOCK)
                        CHECK(fu_G.g.v[r][c] == FU_BLOCK && fu_G.g.id[r][c] == before.id[r][c], "a stone moved");
            int r, c;
            fu_core_spawn(&fu_G.g, n, &r, &c);
            int top = fu_core_top(&fu_G.g, n);
            if (top > best) best = top;
        }
    }
    printf("rules: %d random games, %ld moves, best tile %lu\n", games, moves, 1ul << best);
}

/* ------------------------------------------------------------ compositor */

static uint16_t *s_bg, *s_fb, *s_ref;
static fu_sprite_t s_spr[6];

static void make_sprites(void)
{
    for (int i = 0; i < 6; i++) {
        int side = 40 + i * 13;
        fu_sprite_t *s = &s_spr[i];
        s->w = s->h = side;
        s->px = malloc((size_t)side * side * 2);
        s->a = malloc((size_t)side * side);
        for (int y = 0; y < side; y++)
            for (int x = 0; x < side; x++) {
                s->px[y * side + x] = (uint16_t)(rand() & 0xFFFF);
                int edge = x < 4 || y < 4 || x >= side - 4 || y >= side - 4;
                s->a[y * side + x] = edge ? (uint8_t)(rand() % 256) : (rand() % 9 ? 255 : (uint8_t)(rand() % 256));
            }
    }
}

static void ref_paint(const fu_comp_t *c)
{
    memcpy(s_ref, s_bg, (size_t)FU_SCR_W * FU_SCR_H * 2);
    fu_rect_t all = { 0, 0, FU_SCR_W, FU_SCR_H };
    for (int layer = 0; layer < 3; layer++)
        for (int i = 0; i < FU_NVIEWS; i++) {
            const fu_vis_t *v = &c->now[i];
            if (!v->on || !v->spr || v->layer != layer) continue;
            /* the same placement as the compositor: the tile's top-left minus the margin */
            fu_blit(s_ref, v->spr, v->x - c->margin, v->y - c->margin, v->scale, all);
        }
}

static void comp_random(int frames)
{
    size_t px = (size_t)FU_SCR_W * FU_SCR_H;
    s_bg = malloc(px * 2);
    s_fb = malloc(px * 2);
    s_ref = malloc(px * 2);
    for (size_t i = 0; i < px; i++) s_bg[i] = (uint16_t)(i * 2654435761u >> 16);
    make_sprites();
    fu_comp_t c;
    fu_comp_init(&c, s_fb, s_bg);
    c.margin = 4;
    long painted = 0;
    int first_bad = -1;
    for (int f = 0; f < frames; f++) {
        /* some visuals change */
        int changes = rand() % 8;
        for (int k = 0; k < changes; k++) {
            fu_vis_t *v = &c.now[rand() % FU_NVIEWS];
            switch (rand() % 6) {
            case 0: v->on = !v->on; v->spr = &s_spr[rand() % 6]; break;
            case 1: v->x = (int16_t)(rand() % (FU_SCR_W + 80) - 40); v->y = (int16_t)(rand() % (FU_SCR_H + 80) - 40); break;
            case 2: v->x += (int16_t)(rand() % 21 - 10); v->y += (int16_t)(rand() % 21 - 10); break;
            case 3: v->scale = (uint16_t)(rand() % 320); break;
            case 4: v->layer = (uint8_t)(rand() % 3); break;
            default: v->spr = &s_spr[rand() % 6]; break;
            }
        }
        /* and sometimes the background, which the UI marks */
        if (rand() % 10 == 0) {
            int x = rand() % FU_SCR_W, y = rand() % FU_SCR_H, w = rand() % 80 + 1, h = rand() % 80 + 1;
            fu_fill(s_bg, x, y, w, h, (uint32_t)rand() & 0xFFFFFF);
            fu_comp_mark(&c, (fu_rect_t){ (int16_t)x, (int16_t)y, (int16_t)(x + w), (int16_t)(y + h) });
        }
        fu_rect_t r[FU_MAX_RECTS];
        int n = fu_comp_frame(&c, r, FU_MAX_RECTS);
        for (int i = 0; i < n; i++) painted += (long)(r[i].x1 - r[i].x0) * (r[i].y1 - r[i].y0);
        ref_paint(&c);
        if (memcmp(s_fb, s_ref, px * 2) != 0) {
            fails++;
            if (first_bad < 0) {
                first_bad = f;
                for (size_t i = 0; i < px; i++)
                    if (s_fb[i] != s_ref[i]) {
                        printf("FAIL compositor: frame %d differs first at (%zu,%zu)\n", f, i % FU_SCR_W, i / FU_SCR_W);
                        break;
                    }
            }
            memcpy(s_fb, s_ref, px * 2);        /* go on from a clean screen */
        }
    }
    printf("compositor: %d frames, %.1f%% of the screen repainted a frame\n", frames,
           100.0 * (double)painted / (double)frames / (double)px);
}

/* the 565 blend against the exact one */
static void blend_check(void)
{
    int worst = 0;
    for (int k = 0; k < 200000; k++) {
        uint16_t d = (uint16_t)rand(), s = (uint16_t)rand();
        uint8_t a = (uint8_t)rand();
        fu_sprite_t sp = { 1, 1, &s, &a };
        uint16_t out = d;
        fu_blit(&out - 0, &sp, 0, 0, 256, (fu_rect_t){ 0, 0, 1, 1 });
        int ch[3][3] = { { d >> 11, s >> 11, out >> 11 }, { (d >> 5) & 63, (s >> 5) & 63, (out >> 5) & 63 },
                         { d & 31, s & 31, out & 31 } };
        for (int i = 0; i < 3; i++) {
            if (a == 0) { CHECK(out == d, "alpha 0 changed the pixel"); break; }
            double want = ch[i][0] + (ch[i][1] - ch[i][0]) * (a / 255.0);
            int err = (int)(ch[i][2] - want + (ch[i][2] > want ? 0.5 : -0.5));
            if (err < 0) err = -err;
            if (err > worst) worst = err;
        }
    }
    CHECK(worst <= 2, "the 565 blend is %d steps off", worst);
    printf("blend: worst error %d step(s) of a channel\n", worst);
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 20000;
    srand(1);
    rules_known();
    rules_random(3000);
    blend_check();
    comp_random(frames);
    printf(fails ? "%d FAILURES\n" : "all good\n", fails);
    return fails ? 1 : 0;
}
