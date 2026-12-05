/*
 * LUMBRE - a floor
 *
 * Every floor comes from the run's seed and its depth alone, so the daily
 * run is the same floor for everyone.
 *
 *   crypt, flooded ruins, forge: rooms joined by corridors, doors where a
 *     corridor meets a room; the ruins get pools of water (some deep), the
 *     forge pools of lava
 *   caves: a cellular automaton, the largest cave kept
 *
 * Then the things: torches and the theme's decoration on the walls' faces,
 * furniture in the rooms (never where it could close a way), items, gold,
 * a chest or two, the monsters of the theme, and the stairs at the far end.
 * Every third floor has an arena with its guardian; its stairs appear when
 * it dies (on the last floor, the Ascua's altar).
 *
 * A hazard (deep water, lava) never cuts the way: anything left out is
 * reached by a bridge (lmb_connect).
 */
#include "lmb.h"

#include <string.h>

uint32_t lmb_rng(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x ? x : 0x9E3779B9u;
    return *s;
}

int lmb_rnd(uint32_t *s, int n)
{
    if (n <= 1) return 0;
    return (int)(lmb_rng(s) % (uint32_t)n);
}

int lmb_range(uint32_t *s, int lo, int hi)
{
    return lo + lmb_rnd(s, hi - lo + 1);
}

static inline bool inb(const lmb_game_t *g, int x, int y)
{
    return x >= 0 && y >= 0 && x < g->w && y < g->h;
}

bool lmb_opaque(const lmb_game_t *g, int x, int y)
{
    if (!inb(g, x, y)) return true;
    uint8_t t = g->map[y][x].t;
    return t == C_WALL || t == C_DOOR;
}

static bool passable_t(uint8_t t)
{
    return t == C_FLOOR || t == C_DOOR || t == C_DOOROPEN || t == C_STAIRS || t == C_WATER || t == C_ALTAR;
}

bool lmb_walkable(const lmb_game_t *g, int x, int y, bool for_monster)
{
    (void)for_monster;
    if (!inb(g, x, y)) return false;
    const lmb_cell_t *c = &g->map[y][x];
    if (!passable_t(c->t)) return false;
    if (c->fl & F_SOLID) return false;
    return true;
}

int lmb_ent_at(const lmb_game_t *g, int x, int y)
{
    for (int i = 0; i < g->ne; i++)
        if (g->e[i].alive && g->e[i].x == x && g->e[i].y == y) return i;
    return -1;
}

int lmb_fitem_at(const lmb_game_t *g, int x, int y)
{
    for (int i = g->nfi - 1; i >= 0; i--)
        if (g->fi[i].x == x && g->fi[i].y == y) return i;
    return -1;
}

bool lmb_drop_item(lmb_game_t *g, int x, int y, lmb_item_t it)
{
    if (g->nfi >= LMB_MAXFI || !it.kind) return false;
    g->fi[g->nfi].x = (int8_t)x;
    g->fi[g->nfi].y = (int8_t)y;
    g->fi[g->nfi].it = it;
    g->nfi++;
    return true;
}

bool lmb_spawn_mon(lmb_game_t *g, int type, int x, int y)
{
    if (g->ne >= LMB_MAXENT) {
        /* reuse the slot of one long dead */
        for (int i = 1; i < g->ne; i++) {
            if (!g->e[i].alive && !g->e[i].revive) {
                memmove(&g->e[i], &g->e[i + 1], sizeof g->e[0] * (size_t)(g->ne - i - 1));
                g->ne--;
                break;
            }
        }
        if (g->ne >= LMB_MAXENT) return false;
    }
    lmb_ent_t *e = &g->e[g->ne++];
    memset(e, 0, sizeof *e);
    const lmb_mondef_t *d = &lmb_mons[type];
    e->type = (uint8_t)type;
    e->alive = 1;
    e->x = (int8_t)x;
    e->y = (int8_t)y;
    int over = g->depth > d->depth && d->depth < 50 ? g->depth - d->depth : 0;
    e->hp = e->hpmax = (int16_t)(d->hp + d->hp * over * 8 / 100);
    e->energy = (int16_t)(g->ne * 7 % 100);
    e->tx = e->ty = -1;
    return true;
}

/* ---- rooms --------------------------------------------------------------- */

typedef struct { int x, y, w, h; } room_t;

static void carve(lmb_game_t *g, int x, int y)
{
    if (x <= 0 || y <= 0 || x >= g->w - 1 || y >= g->h - 1) return;
    if (g->map[y][x].t == C_WALL) g->map[y][x].t = C_FLOOR;
}

static void corridor(lmb_game_t *g, uint32_t *rs, int x0, int y0, int x1, int y1)
{
    bool hfirst = lmb_rnd(rs, 2);
    int x = x0, y = y0;
    if (hfirst) {
        while (x != x1) { carve(g, x, y); x += x1 > x ? 1 : -1; }
        while (y != y1) { carve(g, x, y); y += y1 > y ? 1 : -1; }
    } else {
        while (y != y1) { carve(g, x, y); y += y1 > y ? 1 : -1; }
        while (x != x1) { carve(g, x, y); x += x1 > x ? 1 : -1; }
    }
    carve(g, x, y);
}

static int place_rooms(lmb_game_t *g, uint32_t *rs, room_t *R, int maxr, bool arena)
{
    int n = 0;
    if (arena) {
        /* the guardian's hall first, big, toward a side */
        room_t a;
        a.w = 13;
        a.h = 9;
        a.x = lmb_rnd(rs, 2) ? 2 : g->w - a.w - 2;
        a.y = lmb_range(rs, 3, g->h - a.h - 3);
        R[n++] = a;
    }
    for (int tries = 0; tries < 300 && n < maxr; tries++) {
        room_t r;
        r.w = lmb_range(rs, 4, 9);
        r.h = lmb_range(rs, 3, 7);
        r.x = lmb_range(rs, 1, g->w - r.w - 2);
        r.y = lmb_range(rs, 2, g->h - r.h - 2);
        bool ok = true;
        for (int i = 0; i < n && ok; i++) {
            if (r.x <= R[i].x + R[i].w + 1 && R[i].x <= r.x + r.w + 1 &&
                r.y <= R[i].y + R[i].h + 2 && R[i].y <= r.y + r.h + 2) ok = false;
        }
        if (ok) R[n++] = r;
    }
    for (int i = 0; i < n; i++)
        for (int y = R[i].y; y < R[i].y + R[i].h; y++)
            for (int x = R[i].x; x < R[i].x + R[i].w; x++) {
                g->map[y][x].t = C_FLOOR;
                g->map[y][x].fl |= F_ROOM;
            }
    return n;
}

static void join_rooms(lmb_game_t *g, uint32_t *rs, room_t *R, int n)
{
    /* Prim's tree on the centres, plus a couple of loops */
    bool in[24] = { 0 };
    in[0] = true;
    for (int k = 1; k < n; k++) {
        int bi = -1, bj = -1, bd = 1 << 30;
        for (int i = 0; i < n; i++) {
            if (!in[i]) continue;
            for (int j = 0; j < n; j++) {
                if (in[j]) continue;
                int dx = (R[i].x + R[i].w / 2) - (R[j].x + R[j].w / 2);
                int dy = (R[i].y + R[i].h / 2) - (R[j].y + R[j].h / 2);
                int d = dx * dx + dy * dy;
                if (d < bd) { bd = d; bi = i; bj = j; }
            }
        }
        if (bj < 0) break;
        in[bj] = true;
        corridor(g, rs, R[bi].x + lmb_rnd(rs, R[bi].w), R[bi].y + lmb_rnd(rs, R[bi].h),
                 R[bj].x + lmb_rnd(rs, R[bj].w), R[bj].y + lmb_rnd(rs, R[bj].h));
    }
    for (int k = 0; k < 2 && n > 3; k++) {
        int i = lmb_rnd(rs, n), j = lmb_rnd(rs, n);
        if (i != j)
            corridor(g, rs, R[i].x + R[i].w / 2, R[i].y + R[i].h / 2, R[j].x + R[j].w / 2, R[j].y + R[j].h / 2);
    }
}

static void doors(lmb_game_t *g, uint32_t *rs)
{
    for (int y = 1; y < g->h - 1; y++)
        for (int x = 1; x < g->w - 1; x++) {
            lmb_cell_t *c = &g->map[y][x];
            if (c->t != C_FLOOR || (c->fl & F_ROOM)) continue;
            bool room_n = g->map[y - 1][x].fl & F_ROOM, room_s = g->map[y + 1][x].fl & F_ROOM;
            bool room_w = g->map[y][x - 1].fl & F_ROOM, room_e = g->map[y][x + 1].fl & F_ROOM;
            bool vert = g->map[y][x - 1].t == C_WALL && g->map[y][x + 1].t == C_WALL && (room_n || room_s);
            bool horz = g->map[y - 1][x].t == C_WALL && g->map[y + 1][x].t == C_WALL && (room_w || room_e);
            if ((vert || horz) && lmb_rnd(rs, 100) < 45) c->t = C_DOOR;
        }
}

/* ---- caves ------------------------------------------------------------------ */

static void caves(lmb_game_t *g, uint32_t *rs)
{
    static uint8_t a[LMB_MH][LMB_MW], b[LMB_MH][LMB_MW];
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            a[y][x] = (x == 0 || y < 2 || x == g->w - 1 || y == g->h - 1) ? 1 : lmb_rnd(rs, 100) < 44;
    for (int it = 0; it < 5; it++) {
        for (int y = 0; y < g->h; y++)
            for (int x = 0; x < g->w; x++) {
                int n = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= g->w || yy >= g->h || a[yy][xx]) n++;
                    }
                b[y][x] = (x == 0 || y < 2 || x == g->w - 1 || y == g->h - 1) ? 1 : (n >= 5 || (it < 2 && n <= 1));
            }
        memcpy(a, b, sizeof a);
    }
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) {
            g->map[y][x].t = a[y][x] ? C_WALL : C_FLOOR;
            if (!a[y][x]) g->map[y][x].fl |= F_ROOM;
        }
}

/* the largest connected open area stays, the rest becomes wall */
static void keep_largest(lmb_game_t *g)
{
    static int16_t lab[LMB_MH][LMB_MW];
    static int16_t qx[LMB_MW * LMB_MH], qy[LMB_MW * LMB_MH];
    memset(lab, 0, sizeof lab);
    int best = 0, bestn = 0, cur = 0;
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) {
            if (lab[y][x] || g->map[y][x].t == C_WALL) continue;
            cur++;
            int h = 0, t = 0, n = 0;
            qx[t] = (int16_t)x; qy[t++] = (int16_t)y;
            lab[y][x] = (int16_t)cur;
            while (h < t) {
                int cx = qx[h], cy = qy[h++];
                n++;
                static const int D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                for (int k = 0; k < 4; k++) {
                    int nx = cx + D[k][0], ny = cy + D[k][1];
                    if (!inb(g, nx, ny) || lab[ny][nx] || g->map[ny][nx].t == C_WALL) continue;
                    lab[ny][nx] = (int16_t)cur;
                    qx[t] = (int16_t)nx; qy[t++] = (int16_t)ny;
                }
            }
            if (n > bestn) { bestn = n; best = cur; }
        }
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if (g->map[y][x].t != C_WALL && lab[y][x] != best) {
                g->map[y][x].t = C_WALL;
                g->map[y][x].fl &= (uint8_t)~F_ROOM;
            }
}

/* A wall cell standing alone between two open cells above and below makes
 * an ugly one-cell face: open it. And a face needs a wall above it for its
 * top: no open cell may sit with a single wall row between it and another
 * open cell straight below... that is fine. */
static void tidy(lmb_game_t *g)
{
    for (int y = 1; y < g->h - 1; y++)
        for (int x = 1; x < g->w - 1; x++) {
            if (g->map[y][x].t != C_WALL) continue;
            int open = 0;
            static const int D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int k = 0; k < 4; k++)
                if (g->map[y + D[k][1]][x + D[k][0]].t != C_WALL) open++;
            if (open >= 3) {
                g->map[y][x].t = C_FLOOR;
                g->map[y][x].fl |= F_ROOM;
            }
        }
}

/* ---- distances ------------------------------------------------------------------ */

static int16_t s_dist[LMB_MH][LMB_MW];

/* BFS from (sx, sy); hazards (deep water, lava) count as open when 'bridge'. */
static void bfs(lmb_game_t *g, int sx, int sy, bool bridge)
{
    static int16_t qx[LMB_MW * LMB_MH], qy[LMB_MW * LMB_MH];
    for (int y = 0; y < LMB_MH; y++)
        for (int x = 0; x < LMB_MW; x++) s_dist[y][x] = -1;
    int h = 0, t = 0;
    s_dist[sy][sx] = 0;
    qx[t] = (int16_t)sx; qy[t++] = (int16_t)sy;
    while (h < t) {
        int cx = qx[h], cy = qy[h++];
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dy) continue;
                int nx = cx + dx, ny = cy + dy;
                if (!inb(g, nx, ny) || s_dist[ny][nx] >= 0) continue;
                uint8_t ty = g->map[ny][nx].t;
                bool ok = passable_t(ty) || (bridge && (ty == C_DEEP || ty == C_LAVA));
                if (!ok) continue;
                /* no cutting corners round walls */
                if (dx && dy && (g->map[cy][nx].t == C_WALL || g->map[ny][cx].t == C_WALL)) continue;
                s_dist[ny][nx] = (int16_t)(s_dist[cy][cx] + 1);
                qx[t] = (int16_t)nx; qy[t++] = (int16_t)ny;
            }
    }
}

/* every open cell reachable from (sx, sy): hazards in the way are bridged */
static void lmb_connect(lmb_game_t *g, int sx, int sy)
{
    for (int guard = 0; guard < 40; guard++) {
        bfs(g, sx, sy, false);
        int ux = -1, uy = -1;
        for (int y = 0; y < g->h && ux < 0; y++)
            for (int x = 0; x < g->w; x++)
                if (passable_t(g->map[y][x].t) && s_dist[y][x] < 0) { ux = x; uy = y; break; }
        if (ux < 0) return;
        /* walk back from the stranded cell over the bridged distances */
        bfs(g, sx, sy, true);
        int x = ux, y = uy;
        if (s_dist[y][x] < 0) {
            g->map[y][x].t = C_WALL;
            continue;
        }
        while (s_dist[y][x] > 0) {
            int bx = x, by = y, bd = s_dist[y][x];
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = x + dx, ny = y + dy;
                    if (inb(g, nx, ny) && s_dist[ny][nx] >= 0 && s_dist[ny][nx] < bd) {
                        bd = s_dist[ny][nx];
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx == x && by == y) break;
            x = bx;
            y = by;
            if (g->map[y][x].t == C_DEEP) g->map[y][x].t = C_WATER;
            if (g->map[y][x].t == C_LAVA) g->map[y][x].t = C_FLOOR;
        }
    }
}

/* ---- pools ------------------------------------------------------------------------ */

static float vnoise(uint32_t seed, float x, float y)
{
    int x0 = (int)x, y0 = (int)y;
    float tx = x - (float)x0, ty = y - (float)y0;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    uint32_t h[4];
    for (int k = 0; k < 4; k++) {
        uint32_t v = (uint32_t)(x0 + (k & 1)) * 374761393u + (uint32_t)(y0 + (k >> 1)) * 668265263u + seed * 2246822519u;
        v = (v ^ (v >> 13)) * 1274126177u;
        h[k] = (v ^ (v >> 16)) & 0xFFFF;
    }
    float a = (float)h[0] + ((float)h[1] - (float)h[0]) * tx;
    float b = (float)h[2] + ((float)h[3] - (float)h[2]) * tx;
    return (a + (b - a) * ty) / 65536.0f;
}

static void pools(lmb_game_t *g, uint32_t *rs, uint8_t shallow, uint8_t deep, float thr, float thr_deep)
{
    uint32_t seed = lmb_rng(rs);
    for (int y = 1; y < g->h - 1; y++)
        for (int x = 1; x < g->w - 1; x++) {
            lmb_cell_t *c = &g->map[y][x];
            if (c->t != C_FLOOR || !(c->fl & F_ROOM)) continue;
            float n = vnoise(seed, (float)x / 4.5f, (float)y / 4.5f) * 0.75f + vnoise(seed + 7, (float)x / 2.0f, (float)y / 2.0f) * 0.25f;
            if (n > thr_deep) c->t = deep;
            else if (n > thr && shallow) c->t = shallow;
        }
}

/* ---- things ------------------------------------------------------------------------- */

static bool interior(const lmb_game_t *g, int x, int y)
{
    const lmb_cell_t *c = &g->map[y][x];
    if (c->t != C_FLOOR || c->prop || (c->fl & F_SOLID)) return false;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            const lmb_cell_t *n = &g->map[y + dy][x + dx];
            if ((n->t != C_FLOOR && n->t != C_WATER) || (n->fl & F_SOLID)) return false;
        }
    return true;
}

static const uint8_t SOLIDS[TH_N][4] = {
    { P_COFFIN, P_PILLAR, P_URN, P_COFFIN },
    { P_STALAG, P_CRYSTALS, P_STALAG, P_STALAG },
    { P_COLUMN, P_STATUE, P_URN, P_COLUMN },
    { P_ANVIL, P_BARREL, P_CRATE, P_BRAZIER },
};
static const uint8_t WALLDECO[TH_N][3] = {
    { P_ALCOVE, P_COBWEB, P_ALCOVE },
    { P_ROOTS, P_ROOTS, P_COBWEB },
    { P_WEED, P_WEED, P_ALCOVE },
    { P_CHAINS, P_CHAINS, P_CHAINS },
};

static void decorate(lmb_game_t *g, uint32_t *rs)
{
    int th = g->theme;
    /* faces: torches every few cells, other things between */
    int last_torch = -10;
    for (int y = 1; y < g->h - 1; y++)
        for (int x = 1; x < g->w - 1; x++) {
            lmb_cell_t *c = &g->map[y][x];
            if (c->t != C_WALL || !passable_t(g->map[y + 1][x].t)) continue;
            bool room = g->map[y + 1][x].fl & F_ROOM;
            int ty = y * LMB_MW + x;
            int r = lmb_rnd(rs, 100);
            int tchance = th == TH_CAVES ? 9 : th == TH_FORGE ? 16 : 22;
            if (room && ty - last_torch > 4 && r < tchance) {
                c->prop = P_TORCH;
                last_torch = ty;
            } else if (r < 38) {
                c->prop = WALLDECO[th][lmb_rnd(rs, 3)];
                c->var = (uint8_t)lmb_rnd(rs, 2);
            }
        }
    /* furniture, decals, little lights */
    for (int y = 2; y < g->h - 2; y++)
        for (int x = 2; x < g->w - 2; x++) {
            lmb_cell_t *c = &g->map[y][x];
            if (c->t != C_FLOOR || !(c->fl & F_ROOM) || c->prop) continue;
            int r = lmb_rnd(rs, 1000);
            if (r < 55 && interior(g, x, y)) {
                c->prop = SOLIDS[th][lmb_rnd(rs, 4)];
                c->fl |= F_SOLID;
                c->var = (uint8_t)lmb_rnd(rs, 2);
            } else if (r < 90) {
                c->prop = th == TH_CRYPT ? P_BONES : th == TH_FLOODED ? P_SHELLS : th == TH_CAVES ? P_BONES : 0;
                c->var = (uint8_t)lmb_rnd(rs, 4);
            } else if (r < 105) {
                if (th == TH_CRYPT) c->prop = P_CANDLES;
                else if (th == TH_CAVES && r < 102) c->prop = lmb_rnd(rs, 2) ? P_SHROOMS : P_SHROOMS2;
            }
        }
}

static bool random_room_cell(lmb_game_t *g, uint32_t *rs, int *ox, int *oy, bool empty)
{
    for (int tries = 0; tries < 400; tries++) {
        int x = lmb_range(rs, 1, g->w - 2), y = lmb_range(rs, 1, g->h - 2);
        lmb_cell_t *c = &g->map[y][x];
        if (c->t != C_FLOOR || !(c->fl & F_ROOM) || (c->fl & (F_SOLID | F_NOSPAWN))) continue;
        if (empty && (c->prop == P_CANDLES || c->prop == P_SHROOMS || c->prop == P_SHROOMS2)) continue;
        if (empty && (lmb_ent_at(g, x, y) >= 0 || lmb_fitem_at(g, x, y) >= 0)) continue;
        *ox = x;
        *oy = y;
        return true;
    }
    return false;
}

lmb_item_t lmb_random_item(lmb_game_t *g, uint32_t *rs)
{
    lmb_item_t it = { 0 };
    int r = lmb_rnd(rs, 100);
    int pl = lmb_rnd(rs, 100) < 20 + g->depth * 4 ? 1 + lmb_rnd(rs, 1 + g->depth / 4) : 0;
    if (r < 38) {
        it.kind = IK_POTION;
        /* healing is the commonest kind */
        int k = lmb_rnd(rs, 100) < 35 ? PO_HEAL : lmb_rnd(rs, PO_N);
        for (int c = 0; c < PO_N; c++) if (g->po_map[c] == k) it.sub = (uint8_t)c;
        it.qty = 1;
    } else if (r < 58) {
        it.kind = IK_SCROLL;
        int k = lmb_rnd(rs, SC_N);
        for (int c = 0; c < SC_N; c++) if (g->sc_map[c] == k) it.sub = (uint8_t)c;
        it.qty = 1;
    } else if (r < 74) {
        it.kind = IK_WEAPON;
        it.sub = (uint8_t)lmb_rnd(rs, WP_N);
        it.plus = (int8_t)pl;
        it.qty = 1;
    } else if (r < 88) {
        it.kind = IK_ARMOR;
        it.sub = (uint8_t)lmb_rnd(rs, AR_N);
        it.plus = (int8_t)pl;
        it.qty = 1;
    } else {
        it.kind = IK_RING;
        it.sub = (uint8_t)lmb_rnd(rs, RG_N);
        it.plus = (int8_t)(1 + pl);
        it.qty = 1;
    }
    return it;
}

static const uint8_t BOSS_OF[TH_N] = { M_ABBESS, M_MYCEL, M_KING, M_SMITH };

void lmb_gen_floor(lmb_game_t *g)
{
    uint32_t rs = g->seed * 2654435761u + (uint32_t)g->depth * 97531u + 13u;
    lmb_rng(&rs);
    g->theme = (uint8_t)((g->depth - 1) / 3);
    if (g->theme >= TH_N) g->theme = TH_N - 1;
    g->w = LMB_MW;
    g->h = LMB_MH;
    memset(g->map, 0, sizeof g->map);
    memset(g->hazard, 0, sizeof g->hazard);
    g->nfi = 0;
    g->ne = 1;
    g->lanterns = 0;
    bool boss = g->depth % 3 == 0;
    room_t R[24];
    int nr = 0;
    if (g->theme == TH_CAVES) {
        caves(g, &rs);
        keep_largest(g);
        if (boss) {
            /* the mother's hollow: carved into the cave */
            R[0].w = 13; R[0].h = 9;
            R[0].x = lmb_rnd(&rs, 2) ? 2 : g->w - 15;
            R[0].y = lmb_range(&rs, 4, g->h - 13);
            for (int y = R[0].y; y < R[0].y + R[0].h; y++)
                for (int x = R[0].x; x < R[0].x + R[0].w; x++) {
                    g->map[y][x].t = C_FLOOR;
                    g->map[y][x].fl |= F_ROOM;
                }
            nr = 1;
        }
        tidy(g);
    } else {
        nr = place_rooms(g, &rs, R, boss ? 9 : 12, boss);
        join_rooms(g, &rs, R, nr);
        doors(g, &rs);
    }
    if (g->theme == TH_FLOODED) pools(g, &rs, C_WATER, C_DEEP, 0.52f, 0.70f);
    if (g->theme == TH_FORGE) pools(g, &rs, 0, C_LAVA, 0.0f, 0.70f);
    if (g->theme == TH_CAVES && g->depth >= 5) pools(g, &rs, C_WATER, C_WATER, 0.70f, 0.99f);

    /* the start: a cell far from the arena */
    int sx = -1, sy = -1;
    for (int tries = 0; tries < 200; tries++) {
        int x, y;
        if (!random_room_cell(g, &rs, &x, &y, true)) break;
        if (boss && x >= R[0].x - 3 && x < R[0].x + R[0].w + 3 && y >= R[0].y - 3 && y < R[0].y + R[0].h + 3) continue;
        if (g->map[y][x].t != C_FLOOR) continue;
        sx = x; sy = y;
        break;
    }
    if (sx < 0) { sx = g->w / 2; sy = g->h / 2; g->map[sy][sx].t = C_FLOOR; }
    lmb_connect(g, sx, sy);
    g->e[0].x = (int8_t)sx;
    g->e[0].y = (int8_t)sy;
    for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++)
            if (inb(g, sx + dx, sy + dy)) g->map[sy + dy][sx + dx].fl |= F_NOSPAWN;

    decorate(g, &rs);

    /* the stairs: the farthest reachable floor cell (not on a boss floor) */
    bfs(g, sx, sy, false);
    if (!boss) {
        int bx = sx, by = sy, bd = -1;
        for (int y = 0; y < g->h; y++)
            for (int x = 0; x < g->w; x++)
                if (g->map[y][x].t == C_FLOOR && !g->map[y][x].prop && !(g->map[y][x].fl & F_SOLID) &&
                    s_dist[y][x] > bd) {
                    bd = s_dist[y][x];
                    bx = x;
                    by = y;
                }
        g->map[by][bx].t = C_STAIRS;
        g->map[by][bx].prop = 0;
    }

    /* the guardian */
    g->boss_alive = 0;
    if (boss) {
        int bx = R[0].x + R[0].w / 2, by = R[0].y + R[0].h / 2;
        for (int y = R[0].y; y < R[0].y + R[0].h; y++)
            for (int x = R[0].x; x < R[0].x + R[0].w; x++) {
                lmb_cell_t *c = &g->map[y][x];
                if (c->t == C_LAVA && lmb_dist(x, y, bx, by) <= 2) c->t = C_FLOOR;
                if (lmb_dist(x, y, bx, by) <= 1) { c->prop = 0; c->fl &= (uint8_t)~F_SOLID; c->t = C_FLOOR; }
            }
        /* the drowned king's hall is half flooded, the smith's has braziers */
        if (g->theme == TH_FLOODED) {
            for (int y = R[0].y; y < R[0].y + R[0].h; y++)
                for (int x = R[0].x; x < R[0].x + R[0].w; x++)
                    if (lmb_dist(x, y, bx, by) >= 2 && (x + y) % 5 < 3 && g->map[y][x].t == C_FLOOR) g->map[y][x].t = C_WATER;
        }
        int corners[4][2] = { { R[0].x + 1, R[0].y + 1 }, { R[0].x + R[0].w - 2, R[0].y + 1 },
                              { R[0].x + 1, R[0].y + R[0].h - 2 }, { R[0].x + R[0].w - 2, R[0].y + R[0].h - 2 } };
        static const uint8_t LIGHTP[TH_N] = { P_CANDLES, P_SHROOMS, P_CANDLES, P_BRAZIER };
        for (int k = 0; k < 4; k++) {
            lmb_cell_t *c = &g->map[corners[k][1]][corners[k][0]];
            c->t = C_FLOOR;
            c->prop = LIGHTP[g->theme];
            if (lmb_props[c->prop].kind == PK_SOLID) c->fl |= F_SOLID;
        }
        lmb_spawn_mon(g, BOSS_OF[g->theme], bx, by);
        g->e[g->ne - 1].awake = 0;
        g->boss_alive = 1;
        lmb_connect(g, sx, sy);
    }

    /* items, gold, a chest or two, maybe an ember of the Ascua */
    int nitems = 4 + g->depth / 3 + lmb_rnd(&rs, 2);
    for (int i = 0; i < nitems; i++) {
        int x, y;
        if (random_room_cell(g, &rs, &x, &y, true)) lmb_drop_item(g, x, y, lmb_random_item(g, &rs));
    }
    for (int i = 0; i < 3 + lmb_rnd(&rs, 2); i++) {
        int x, y;
        if (!random_room_cell(g, &rs, &x, &y, true)) continue;
        lmb_item_t it = { IK_GOLD, 0, 0, (uint8_t)lmb_range(&rs, 3 + g->depth * 2, 8 + g->depth * 4) };
        lmb_drop_item(g, x, y, it);
    }
    if (lmb_rnd(&rs, 100) < 55) {
        int x, y;
        if (random_room_cell(g, &rs, &x, &y, true)) {
            lmb_item_t it = { IK_EMBER, 0, 0, 1 };
            lmb_drop_item(g, x, y, it);
        }
    }
    for (int i = 0; i < 1 + lmb_rnd(&rs, 2); i++) {
        int x, y;
        if (random_room_cell(g, &rs, &x, &y, true) && interior(g, x, y)) {
            g->map[y][x].prop = P_CHEST;
            g->map[y][x].fl |= F_SOLID;
        }
    }

    /* monsters of the theme */
    int nmon = (boss ? 3 : 4) + g->depth + lmb_rnd(&rs, 3);
    uint8_t pool[M_N];
    int np = 0;
    for (int m = 0; m < M_SLAGLING; m++)
        if ((lmb_mons[m].themes & (1 << g->theme)) && lmb_mons[m].depth <= g->depth) pool[np++] = (uint8_t)m;
    bool has_deep = false;
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if (g->map[y][x].t == C_DEEP) has_deep = true;
    for (int i = 0; i < nmon && np; i++) {
        int m = pool[lmb_rnd(&rs, np)];
        int x, y;
        if (m == M_EEL) {
            if (!has_deep) continue;
            int t2 = 0;
            do {
                x = lmb_range(&rs, 1, g->w - 2);
                y = lmb_range(&rs, 1, g->h - 2);
            } while (g->map[y][x].t != C_DEEP && ++t2 < 400);
            if (g->map[y][x].t != C_DEEP || lmb_ent_at(g, x, y) >= 0) continue;
        } else if (!random_room_cell(g, &rs, &x, &y, true)) {
            continue;
        }
        if (lmb_dist(x, y, sx, sy) < 6) continue;
        int pack = m == M_RAT ? (g->depth <= 2 ? 2 : lmb_range(&rs, 2, 3)) : 1;
        for (int k = 0; k < pack; k++) {
            int xx = x, yy = y;
            if (k) {
                xx += lmb_range(&rs, -1, 1);
                yy += lmb_range(&rs, -1, 1);
                if (!lmb_walkable(g, xx, yy, true) || lmb_ent_at(g, xx, yy) >= 0) continue;
            }
            if (lmb_spawn_mon(g, m, xx, yy)) g->e[g->ne - 1].sleep = (uint8_t)(lmb_rnd(&rs, 100) < (g->depth <= 3 ? 75 : 60) ? 1 : 0);
        }
    }
    g->map[sy][sx].fl &= (uint8_t)~F_NOSPAWN;
}
