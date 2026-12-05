/*
 * LUMBRE - the rules
 *
 * Turns: the hero acts, then every monster gains its speed in energy (10
 * is the hero's pace) and acts once per 10 it has: a rat (15) acts three
 * times every two turns, a slug (6) three times in five.
 *
 * The logic of a turn happens at once; what it did is handed to the
 * picture (lmb_vis_*, lmb_fx_*) with times, so moves play together and
 * blows one after another, and the input waits for them (anim_until).
 *
 * Monsters sleep until they notice the hero (in sight and lit, or close);
 * then each kind has its mind: rats run when hurt, bats flutter, wraiths
 * go through walls and shun strong light, the spitcap and the imp shoot,
 * the beetle charges down a line, the toad leaps and pulls, the eel never
 * leaves deep water, the slag splits, skeletons pull themselves together.
 * The four guardians have their own (boss_act).
 */
#include "lmb.h"

#include "aos_i18n.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int16_t D_walk[LMB_MH][LMB_MW], D_fly[LMB_MH][LMB_MW];
static uint32_t s_rs;          /* the combat dice: from the run's seed and the turn */

static int roll(int lo, int hi)
{
    return lmb_range(&s_rs, lo, hi);
}
static bool chance(int pct)
{
    return lmb_rnd(&s_rs, 100) < pct;
}

void lmb_msg(lmb_app_t *a, uint32_t rgb, const char *fmt, ...)
{
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    lmb_log_push(a, rgb, buf);
}

/* ---- the hero's numbers ------------------------------------------------------- */

static const lmb_item_t *eq(const lmb_game_t *g, int8_t slot)
{
    if (slot < 0 || slot >= LMB_INV || !g->inv[slot].kind) return NULL;
    return &g->inv[slot];
}

static int ring_plus(const lmb_game_t *g, int sub)
{
    const lmb_item_t *r = eq(g, g->eq_r);
    return r && r->sub == sub ? (r->plus < 1 ? 1 : r->plus) : 0;
}

int lmb_hero_light(const lmb_game_t *g)
{
    return g->light0 + ring_plus(g, RG_LIGHT) * 2 + (g->light_t ? 4 : 0);
}

int lmb_hero_hpmax(const lmb_game_t *g)
{
    return g->hpmax0 + ring_plus(g, RG_LIFE) * 6;
}

int lmb_hero_embermax(const lmb_game_t *g)
{
    int m = g->embermax0 + ring_plus(g, RG_EMBER) * 2;
    const lmb_item_t *w = eq(g, g->eq_w), *ar = eq(g, g->eq_a);
    if (w && w->sub == WP_STAFF) m += 2;
    if (ar && ar->sub == AR_ROBE) m += 2;
    return m;
}

void lmb_hero_dmg(const lmb_game_t *g, int *lo, int *hi)
{
    const lmb_item_t *w = eq(g, g->eq_w);
    if (w) lmb_weapon_dmg(w, lo, hi);
    else { *lo = 1; *hi = 3; }
    int m = g->might + ring_plus(g, RG_MIGHT) * 2;
    *lo += m / 2;
    *hi += m;
}

int lmb_hero_armor(const lmb_game_t *g)
{
    const lmb_item_t *ar = eq(g, g->eq_a);
    return ar ? lmb_armor_def(ar) : 0;
}

int lmb_xp_next(int level)
{
    return 10 + level * level * 6;
}

int lmb_score(const lmb_game_t *g)
{
    return g->depth * 100 + g->gold + g->kills * 5 + g->level * 20 + (g->state == 2 ? 2000 : 0);
}

static const char *mname(int type)
{
    return _(lmb_mons[type].name);
}

/* ---- distance maps -------------------------------------------------------------- */

static void dmap(lmb_game_t *g, int16_t D[LMB_MH][LMB_MW], bool fly)
{
    static int16_t qx[LMB_MW * LMB_MH], qy[LMB_MW * LMB_MH];
    for (int y = 0; y < LMB_MH; y++)
        for (int x = 0; x < LMB_MW; x++) D[y][x] = 9999;
    int h = 0, t = 0;
    int sx = g->e[0].x, sy = g->e[0].y;
    D[sy][sx] = 0;
    qx[t] = (int16_t)sx; qy[t++] = (int16_t)sy;
    while (h < t) {
        int cx = qx[h], cy = qy[h++];
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dy) continue;
                int nx = cx + dx, ny = cy + dy;
                if (nx < 0 || ny < 0 || nx >= g->w || ny >= g->h || D[ny][nx] != 9999) continue;
                const lmb_cell_t *c = &g->map[ny][nx];
                bool ok = lmb_walkable(g, nx, ny, true) || (fly && (c->t == C_DEEP || c->t == C_LAVA) && !(c->fl & F_SOLID));
                if (!ok) continue;
                if (dx && dy && (lmb_opaque(g, nx, cy) || lmb_opaque(g, cx, ny))) continue;
                D[ny][nx] = (int16_t)(D[cy][cx] + 1);
                qx[t] = (int16_t)nx; qy[t++] = (int16_t)ny;
            }
    }
}

/* ---- damage ----------------------------------------------------------------------- */

static void hero_die(lmb_app_t *a, int killer);
static void mon_die(lmb_app_t *a, int i, bool by_fire);

static void level_up(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    static const uint8_t HP_UP[CL_N] = { 6, 4, 3, 5 };
    while (g->xp >= lmb_xp_next(g->level)) {
        g->xp = (uint16_t)(g->xp - lmb_xp_next(g->level));
        g->level++;
        g->hpmax0 = (int16_t)(g->hpmax0 + HP_UP[g->cls]);
        if (g->level % 2) g->might++;
        if (g->level % 3 == 0) g->embermax0++;
        int mx = lmb_hero_hpmax(g);
        g->e[0].hp = (int16_t)lmb_mini(mx, g->e[0].hp + mx / 2);
        char big[32];
        snprintf(big, sizeof big, _("Nivel %d"), g->level);
        lmb_banner(a, big, _("Más vida y más fuerza"));
        lmb_snd_play(SND_LEVEL, 220);
        lmb_parts_burst(a, a->vis[0].vx + LMB_S(16), a->vis[0].vy + LMB_S(10), 24, 0xFFD070, 1);
    }
}

/* Deals dmg to entity i (already rolled). from: the attacker's index, -1
 * for fire, poison and the like. Returns true if it died. */
static bool damage(lmb_app_t *a, int i, int dmg, int from, uint32_t delay, bool by_fire)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    if (!e->alive || dmg <= 0) return false;
    if (i == 0 && g->guard_t) {
        dmg = (dmg + 1) / 2;
        if (from > 0 && g->e[from].alive && lmb_dist(e->x, e->y, g->e[from].x, g->e[from].y) <= 1) {
            /* the bulwark answers every blow */
            int lo, hi;
            lmb_hero_dmg(g, &lo, &hi);
            int back = roll(lo, hi) / 2 + 1;
            lmb_fx_num(a, g->e[from].x, g->e[from].y, back, 0xFFD070, delay + 120);
            damage(a, from, back, 0, delay + 120, false);
        }
    }
    e->hp = (int16_t)(e->hp - dmg);
    lmb_fx_num(a, e->x, e->y, dmg, i == 0 ? 0xFF5050 : 0xFFF0D0, delay);
    lmb_vis_hurt(a, i);
    if (i == 0) {
        lmb_snd_play(SND_HURT, 200);
        lmb_shake(a, dmg >= 6 ? 4 : 2);
        lmb_path_stop(a);
    }
    if (e->hp <= 0) {
        e->hp = 0;
        if (i == 0) hero_die(a, from > 0 ? g->e[from].type : g->killer);
        else mon_die(a, i, by_fire);
        return true;
    }
    if (i > 0) {
        e->sleep = 0;
        e->awake = 1;
        /* the slag breaks */
        const lmb_mondef_t *d = &lmb_mons[e->type];
        if ((d->flags & MF_SPLIT) && dmg >= 4 && e->splits < 2 && e->hp > 4) {
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = e->x + dx, ny = e->y + dy;
                    if ((dx || dy) && lmb_walkable(g, nx, ny, true) && lmb_ent_at(g, nx, ny) < 0) {
                        e->splits++;
                        if (lmb_spawn_mon(g, M_SLAGLING, nx, ny)) {
                            g->e[g->ne - 1].awake = 1;
                            lmb_vis_reset(a);
                            lmb_parts_burst(a, nx * LMB_T + LMB_S(16), ny * LMB_T + LMB_S(20), 10, 0xFF7030, 0);
                        }
                        return false;
                    }
                }
        }
    }
    return false;
}

static void drop_loot(lmb_app_t *a, int x, int y, int type)
{
    lmb_game_t *g = a->g;
    if (lmb_mons[type].flags & MF_BOSS) {
        lmb_item_t it = lmb_random_item(g, &s_rs);
        if (it.kind == IK_WEAPON || it.kind == IK_ARMOR) it.plus = (int8_t)(it.plus + 2);
        lmb_drop_item(g, x, y, it);
        lmb_item_t em = { IK_EMBER, 0, 0, 3 };
        lmb_drop_item(g, x, y, em);
        return;
    }
    int r = lmb_rnd(&s_rs, 100);
    if (r < 12) lmb_drop_item(g, x, y, lmb_random_item(g, &s_rs));
    else if (r < 34) {
        lmb_item_t it = { IK_GOLD, 0, 0, (uint8_t)roll(2 + g->depth, 5 + g->depth * 3) };
        lmb_drop_item(g, x, y, it);
    }
}

static void mon_die(lmb_app_t *a, int i, bool by_fire)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    const lmb_mondef_t *d = &lmb_mons[e->type];
    e->alive = 0;
    e->awake = 0;
    g->kills++;
    g->xp = (uint16_t)(g->xp + d->xp);
    lmb_vis_die(a, i);
    lmb_snd_play(SND_KILL, 180);
    if ((d->flags & MF_REVIVE) && !by_fire && chance(55)) {
        e->revive = 6;
        lmb_msg(a, 0xB8B0A0, _("%s se desarma... por ahora."), mname(e->type));
    } else {
        lmb_msg(a, 0xD8D0C0, _("Cae %s."), mname(e->type));
    }
    drop_loot(a, e->x, e->y, e->type);
    if (d->flags & MF_BOSS) {
        g->boss_alive = 0;
        g->shards = (uint16_t)(g->shards + 2);
        lmb_shake(a, 8);
        lmb_snd_play(SND_BOSS, 255);
        int x = e->x, y = e->y;
        if (g->depth >= LMB_FLOORS) {
            g->map[y][x].t = C_ALTAR;
            lmb_banner(a, _("La Ascua"), _("Llegá al altar"));
        } else {
            g->map[y][x].t = C_STAIRS;
            lmb_banner(a, mname(e->type), _("Se abre el camino"));
        }
        g->map[y][x].prop = 0;
        g->map[y][x].fl &= (uint8_t)~F_SOLID;
        a->alb_dirty = true;
    }
    level_up(a);
}

static void hero_die(lmb_app_t *a, int killer)
{
    lmb_game_t *g = a->g;
    if (g->state) return;
    g->state = 1;
    g->e[0].alive = 0;
    g->killer = (uint8_t)killer;
    lmb_vis_die(a, 0);
    lmb_snd_play(SND_DEATH, 255);
    a->death_t0 = a->now;
    lmb_path_stop(a);
}

/* to-hit and the blow, attacker i on defender j */
static void melee(lmb_app_t *a, int i, int j, int lo, int hi, int bonus_pct)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *at = &g->e[i], *df = &g->e[j];
    int acc = i == 0 ? 88 : lmb_mons[at->type].acc;
    if (j == 0 && g->invis_t) acc -= 25;
    if (j > 0 && (df->sleep || df->frozen || df->stun)) acc = 100;
    lmb_vis_lunge(a, i, df->x, df->y);
    uint32_t delay = a->seq_t > a->now ? a->seq_t - a->now : 0;
    if (!chance(acc)) {
        lmb_snd_play(SND_MISS, 120);
        lmb_fx_num(a, df->x, df->y, -1, 0xA0A0B0, delay);
        return;
    }
    int dmg = roll(lo, hi) * (100 + bonus_pct) / 100;
    int armor = j == 0 ? lmb_hero_armor(g) : lmb_mons[df->type].armor;
    if (armor) dmg -= roll(0, armor);
    if (dmg < 1) dmg = 1;
    lmb_snd_play(SND_HIT, 200);
    lmb_parts_burst(a, df->x * LMB_T + LMB_S(16), df->y * LMB_T + LMB_S(14), 6, j == 0 ? 0xC03030 : 0xE0D0C0, 0);
    if (j == 0) g->killer = at->type;
    damage(a, j, dmg, i, delay + 60, false);
}

/* ---- the hero's actions -------------------------------------------------------------- */

static void end_hero_turn(lmb_app_t *a);

static void pick_up(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    int x = g->e[0].x, y = g->e[0].y;
    int k;
    while ((k = lmb_fitem_at(g, x, y)) >= 0) {
        lmb_item_t it = g->fi[k].it;
        char nm[64];
        lmb_item_name(g, &it, nm, sizeof nm);
        bool took = false;
        if (it.kind == IK_GOLD) {
            g->gold = (uint16_t)(g->gold + it.qty);
            lmb_snd_play(SND_GOLD, 180);
            lmb_msg(a, 0xF0D060, _("Juntás %s."), nm);
            took = true;
        } else if (it.kind == IK_EMBER) {
            g->shards = (uint16_t)(g->shards + (it.qty ? it.qty : 1));
            lmb_snd_play(SND_PICK, 220);
            lmb_msg(a, 0xFFA040, _("Una ascua: se guarda aunque mueras."));
            took = true;
        } else {
            /* potions and scrolls of a kind stack */
            int slot = -1;
            if (it.kind == IK_POTION || it.kind == IK_SCROLL)
                for (int s = 0; s < LMB_INV; s++)
                    if (g->inv[s].kind == it.kind && g->inv[s].sub == it.sub && g->inv[s].qty < 9) slot = s;
            if (slot >= 0) {
                g->inv[slot].qty++;
                took = true;
            } else {
                for (int s = 0; s < LMB_INV && slot < 0; s++)
                    if (!g->inv[s].kind) slot = s;
                if (slot >= 0) {
                    g->inv[slot] = it;
                    took = true;
                }
            }
            if (took) {
                lmb_snd_play(SND_PICK, 180);
                lmb_msg(a, 0xE8E0D0, _("Agarrás: %s."), nm);
            } else {
                lmb_msg(a, 0xC0A080, _("La bolsa está llena."));
                return;
            }
        }
        if (took) {
            memmove(&g->fi[k], &g->fi[k + 1], sizeof g->fi[0] * (size_t)(g->nfi - k - 1));
            g->nfi--;
            a->hud_dirty = true;
        }
    }
}

static void open_chest(lmb_app_t *a, int x, int y)
{
    lmb_game_t *g = a->g;
    g->map[y][x].prop = P_CHEST_OPEN;
    lmb_item_t it = lmb_random_item(g, &s_rs);
    if (it.kind == IK_WEAPON || it.kind == IK_ARMOR || it.kind == IK_RING) it.plus = (int8_t)(it.plus + 1);
    lmb_drop_item(g, g->e[0].x, g->e[0].y, it);
    lmb_item_t gold = { IK_GOLD, 0, 0, (uint8_t)roll(5 + g->depth * 2, 12 + g->depth * 5) };
    lmb_drop_item(g, g->e[0].x, g->e[0].y, gold);
    lmb_snd_play(SND_DOOR, 160);
    lmb_msg(a, 0xF0D060, _("Abrís el cofre."));
    lmb_parts_burst(a, x * LMB_T + LMB_S(16), y * LMB_T + LMB_S(12), 14, 0xFFD070, 1);
    a->alb_dirty = true;
    pick_up(a);
}

bool lmb_act_move(lmb_app_t *a, int dx, int dy)
{
    lmb_game_t *g = a->g;
    if (g->state) return false;
    lmb_ent_t *h = &g->e[0];
    int nx = h->x + dx, ny = h->y + dy;
    if (nx < 0 || ny < 0 || nx >= g->w || ny >= g->h) return false;
    if (dx) a->vis[0].facing = dx < 0;
    int m = lmb_ent_at(g, nx, ny);
    if (m > 0 && !(g->e[m].submerged)) {
        int lo, hi;
        lmb_hero_dmg(g, &lo, &hi);
        int bonus = 0;
        lmb_ent_t *t = &g->e[m];
        if (g->cls == CL_SHADE && (t->sleep || !t->awake)) bonus = 100;
        if (g->invis_t) {
            bonus = 200;
            g->invis_t = 0;
            lmb_msg(a, 0x80E0E0, _("¡Golpe desde las sombras!"));
        }
        a->seq_t = a->now;
        melee(a, 0, m, lo, hi, bonus);
        const lmb_item_t *w = eq(g, g->eq_w);
        if (w && w->sub == WP_MACE && t->alive && chance(15)) {
            t->stun = 2;
            lmb_msg(a, 0xE0D0A0, _("%s queda aturdido."), mname(t->type));
        }
        if (w && w->sub == WP_DAGGERS && t->alive && chance(30)) melee(a, 0, m, lo, hi, 0);
        end_hero_turn(a);
        return true;
    }
    lmb_cell_t *c = &g->map[ny][nx];
    if (c->prop == P_CHEST && lmb_dist(h->x, h->y, nx, ny) == 1) {
        open_chest(a, nx, ny);
        end_hero_turn(a);
        return true;
    }
    if (c->t == C_DOOR) {
        c->t = C_DOOROPEN;
        lmb_snd_play(SND_DOOR, 150);
        a->alb_dirty = true;
        lmb_lights_rebuild(a);
        end_hero_turn(a);
        return true;
    }
    if (!lmb_walkable(g, nx, ny, false) || m == 0) return false;
    if (m > 0) return false;   /* a submerged king: the water is taken */
    if (dx && dy && (lmb_opaque(g, nx, h->y) || lmb_opaque(g, h->x, ny))) return false;
    int fx = h->x, fy = h->y;
    h->x = (int8_t)nx;
    h->y = (int8_t)ny;
    lmb_vis_move(a, 0, fx, fy);
    lmb_snd_play(SND_STEP, c->t == C_WATER ? 120 : 70);
    pick_up(a);
    if (c->t == C_STAIRS) lmb_msg(a, 0xC8C0FF, _("Una escalera baja. Tocá a tu héroe (o A) para bajar."));
    if (c->t == C_ALTAR) {
        g->state = 2;
        lmb_snd_play(SND_WIN, 255);
        a->death_t0 = a->now;
        lmb_banner(a, _("¡La Ascua arde otra vez!"), _("Ganaste"));
    }
    end_hero_turn(a);
    return true;
}

void lmb_act_wait(lmb_app_t *a)
{
    if (a->g->state) return;
    /* resting a turn also searches: a little hp back */
    lmb_game_t *g = a->g;
    if (!lmb_monster_seen(a) && g->e[0].hp < lmb_hero_hpmax(g) && g->turns % 3 == 0) g->e[0].hp++;
    end_hero_turn(a);
}

bool lmb_act_context(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    if (g->state) return false;
    int x = g->e[0].x, y = g->e[0].y;
    if (g->map[y][x].t == C_STAIRS) {
        if (g->depth >= LMB_FLOORS) return false;
        g->depth++;
        lmb_snd_play(SND_STAIRS, 220);
        lmb_enter_floor(a);
        return true;
    }
    if (lmb_fitem_at(g, x, y) >= 0) {
        pick_up(a);
        end_hero_turn(a);
        return true;
    }
    lmb_act_wait(a);
    return true;
}

/* ---- skills ------------------------------------------------------------------------------- */

bool lmb_skill_ready(lmb_app_t *a, int k, bool say)
{
    lmb_game_t *g = a->g;
    int cost = lmb_classes[g->cls].cost[k];
    if (g->ember < cost) {
        if (say) lmb_msg(a, 0xC09060, _("Te falta brasa (%d)."), cost);
        return false;
    }
    if (g->cls == CL_LAMP && k == 1 && g->lanterns >= 3) {
        if (say) lmb_msg(a, 0xC09060, _("Ya dejaste tres faroles en este piso."));
        return false;
    }
    return true;
}

bool lmb_skill_needs_target(lmb_app_t *a, int k)
{
    int c = a->g->cls;
    return k == 0 && (c == CL_GUARD || c == CL_SHADE || c == CL_WITCH);
}

bool lmb_skill_target_ok(lmb_app_t *a, int k, int x, int y)
{
    lmb_game_t *g = a->g;
    if (x < 0 || y < 0 || x >= g->w || y >= g->h) return false;
    int hx = g->e[0].x, hy = g->e[0].y;
    int m = lmb_ent_at(g, x, y);
    if (k != 0) return true;
    switch (g->cls) {
    case CL_GUARD:
        return m > 0 && lmb_dist(hx, hy, x, y) == 1 && !g->e[m].submerged;
    case CL_SHADE:
        return (g->map[y][x].fl & F_VIS) && lmb_walkable(g, x, y, false) && m < 0 && lmb_dist(hx, hy, x, y) <= 5 &&
               lmb_dist(hx, hy, x, y) >= 1;
    case CL_WITCH:
        return m > 0 && (g->map[y][x].fl & F_VIS) && lmb_dist(hx, hy, x, y) <= 7 && lmb_los(g, hx, hy, x, y) &&
               !g->e[m].submerged;
    }
    return false;
}

void lmb_skill_use(lmb_app_t *a, int k, int x, int y)
{
    lmb_game_t *g = a->g;
    if (g->state || !lmb_skill_ready(a, k, true)) return;
    if (lmb_skill_needs_target(a, k) && !lmb_skill_target_ok(a, k, x, y)) return;
    g->ember = (int16_t)(g->ember - lmb_classes[g->cls].cost[k]);
    lmb_ent_t *h = &g->e[0];
    int hx = h->x, hy = h->y;
    int lo, hi;
    lmb_hero_dmg(g, &lo, &hi);
    a->seq_t = a->now;
    switch (g->cls * 2 + k) {
    case CL_GUARD * 2 + 0: {          /* the shield's blow: push and stun */
        int m = lmb_ent_at(g, x, y);
        lmb_ent_t *t = &g->e[m];
        int dx = x - hx, dy = y - hy;
        lmb_snd_play(SND_BASH, 230);
        lmb_vis_anim(a, 0, AN_ATTACK);
        lmb_vis_lunge(a, 0, x, y);
        int dmg = roll(lo + 2, hi + 2);
        bool dead = damage(a, m, dmg, 0, 80, false);
        if (!dead) {
            int px = x + dx, py = y + dy;
            if (lmb_walkable(g, px, py, true) && lmb_ent_at(g, px, py) < 0) {
                t->x = (int8_t)px;
                t->y = (int8_t)py;
                lmb_vis_move(a, m, x, y);
            }
            t->stun = 2;
            t->awake = 1;
        }
        lmb_shake(a, 3);
        break;
    }
    case CL_GUARD * 2 + 1:
        g->guard_t = 5;
        lmb_snd_play(SND_BASH, 160);
        lmb_vis_anim(a, 0, AN_CAST);
        lmb_fx_burst(a, hx, hy, 1, 0xC0D0FF, 0);
        lmb_msg(a, 0xC0D0FF, _("Te plantás detrás del escudo."));
        break;
    case CL_SHADE * 2 + 0:
        lmb_parts_burst(a, hx * LMB_T + LMB_S(16), hy * LMB_T + LMB_S(16), 16, 0x305060, 4);
        h->x = (int8_t)x;
        h->y = (int8_t)y;
        lmb_vis_reset(a);
        lmb_cam_snap(a);
        lmb_parts_burst(a, x * LMB_T + LMB_S(16), y * LMB_T + LMB_S(16), 16, 0x305060, 4);
        lmb_snd_play(SND_BLINK, 200);
        pick_up(a);
        lmb_lights_dynamic(a);
        break;
    case CL_SHADE * 2 + 1:
        g->invis_t = 8;
        for (int i = 1; i < g->ne; i++) g->e[i].tx = g->e[i].ty = -1;
        lmb_snd_play(SND_BLINK, 160);
        lmb_parts_burst(a, hx * LMB_T + LMB_S(16), hy * LMB_T + LMB_S(16), 20, 0x284050, 4);
        lmb_msg(a, 0x80E0E0, _("Te desvanecés."));
        break;
    case CL_WITCH * 2 + 0: {
        int m = lmb_ent_at(g, x, y);
        lmb_vis_anim(a, 0, AN_CAST);
        lmb_snd_play(SND_FIRE, 220);
        int dist = lmb_dist(hx, hy, x, y);
        uint32_t fly = 60 + (uint32_t)dist * 45;
        lmb_fx_bolt(a, hx, hy, x, y, 0xFF8030, 80);
        int dmg = roll(4 + g->level, 8 + g->level);
        lmb_ent_t *t = &g->e[m];
        bool dead = damage(a, m, dmg, 0, 80 + fly, true);
        if (!dead && g->map[t->y][t->x].t != C_WATER && t->type != M_SLAG && t->type != M_SLAGLING) t->burn = 3;
        lmb_fx_burst(a, x, y, 0, 0xFF8030, 80 + fly);
        a->seq_t = a->now + 80 + fly + 100;
        break;
    }
    case CL_WITCH * 2 + 1: {
        lmb_vis_anim(a, 0, AN_CAST);
        lmb_snd_play(SND_FROST, 220);
        lmb_fx_burst(a, hx, hy, 2, 0x90D8FF, 60);
        for (int i = 1; i < g->ne; i++) {
            lmb_ent_t *t = &g->e[i];
            if (!t->alive || t->submerged || lmb_dist(hx, hy, t->x, t->y) > 2) continue;
            if (!damage(a, i, roll(3, 6) + g->level / 2, 0, 200, false)) {
                t->frozen = 3;
                t->awake = 1;
            }
        }
        break;
    }
    case CL_LAMP * 2 + 0: {
        lmb_vis_anim(a, 0, AN_CAST);
        lmb_snd_play(SND_FLASH, 240);
        lmb_fx_burst(a, hx, hy, 4, 0xFFF0C0, 40);
        lmb_shake(a, 2);
        for (int i = 1; i < g->ne; i++) {
            lmb_ent_t *t = &g->e[i];
            if (!t->alive || t->submerged || !(g->map[t->y][t->x].fl & F_VIS) || lmb_dist(hx, hy, t->x, t->y) > 4) continue;
            bool undead = lmb_mons[t->type].flags & MF_UNDEAD;
            int dmg = undead ? roll(6 + g->level, 10 + g->level) : roll(2, 4);
            if (!damage(a, i, dmg, 0, 160, undead)) {
                t->stun = 2;
                t->awake = 1;
            }
        }
        break;
    }
    case CL_LAMP * 2 + 1: {
        int px = hx, py = hy;
        if (g->map[py][px].prop || g->map[py][px].t != C_FLOOR) {
            bool found = false;
            for (int dy = -1; dy <= 1 && !found; dy++)
                for (int dx = -1; dx <= 1 && !found; dx++) {
                    int nx = hx + dx, ny = hy + dy;
                    if (lmb_walkable(g, nx, ny, false) && !g->map[ny][nx].prop && g->map[ny][nx].t == C_FLOOR) {
                        px = nx;
                        py = ny;
                        found = true;
                    }
                }
            if (!found) {
                g->ember = (int16_t)(g->ember + lmb_classes[g->cls].cost[k]);
                lmb_msg(a, 0xC09060, _("No hay lugar para el farol."));
                return;
            }
        }
        g->map[py][px].prop = P_LANTERN;
        g->lanterns++;
        lmb_snd_play(SND_PICK, 200);
        lmb_vis_anim(a, 0, AN_CAST);
        lmb_parts_burst(a, px * LMB_T + LMB_S(16), py * LMB_T + LMB_S(18), 14, 0xFFC070, 1);
        lmb_msg(a, 0xFFD080, _("Dejás un farol encendido."));
        lmb_lights_rebuild(a);
        break;
    }
    }
    a->hud_dirty = true;
    end_hero_turn(a);
}

/* ---- items ---------------------------------------------------------------------------------- */

static void remove_one(lmb_game_t *g, int slot)
{
    if (g->inv[slot].qty > 1) {
        g->inv[slot].qty--;
        return;
    }
    memset(&g->inv[slot], 0, sizeof g->inv[slot]);
    if (g->eq_w == slot) g->eq_w = -1;
    if (g->eq_a == slot) g->eq_a = -1;
    if (g->eq_r == slot) g->eq_r = -1;
}

static void teleport_far(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    for (int t = 0; t < 400; t++) {
        int x = lmb_range(&s_rs, 1, g->w - 2), y = lmb_range(&s_rs, 1, g->h - 2);
        if (g->map[y][x].t == C_FLOOR && lmb_walkable(g, x, y, false) && lmb_ent_at(g, x, y) < 0 &&
            lmb_dist(x, y, g->e[0].x, g->e[0].y) > 8) {
            g->e[0].x = (int8_t)x;
            g->e[0].y = (int8_t)y;
            lmb_vis_reset(a);
            lmb_cam_snap(a);
            lmb_lights_dynamic(a);
            return;
        }
    }
}

void lmb_item_use(lmb_app_t *a, int slot)
{
    lmb_game_t *g = a->g;
    if (g->state || slot < 0 || slot >= LMB_INV || !g->inv[slot].kind) return;
    lmb_item_t *it = &g->inv[slot];
    lmb_ent_t *h = &g->e[0];
    char nm[64];
    switch (it->kind) {
    case IK_POTION: {
        int k = g->po_map[it->sub % PO_N];
        bool knew = g->po_known[k];
        g->po_known[k] = 1;
        lmb_item_name(g, it, nm, sizeof nm);
        lmb_snd_play(SND_DRINK, 200);
        int mx = lmb_hero_hpmax(g);
        switch (k) {
        case PO_HEAL:
            h->hp = (int16_t)lmb_mini(mx, h->hp + mx * 6 / 10 + 4);
            h->poison = 0;
            lmb_parts_burst(a, a->vis[0].vx + LMB_S(16), a->vis[0].vy + LMB_S(16), 18, 0xFF6070, 1);
            break;
        case PO_EMBER:
            g->ember = (int16_t)lmb_hero_embermax(g);
            lmb_parts_burst(a, a->vis[0].vx + LMB_S(16), a->vis[0].vy + LMB_S(16), 18, 0xFFA040, 1);
            break;
        case PO_VIGOR:
            g->hpmax0 = (int16_t)(g->hpmax0 + 4);
            h->hp = (int16_t)(h->hp + 4);
            lmb_parts_burst(a, a->vis[0].vx + LMB_S(16), a->vis[0].vy + LMB_S(16), 18, 0x80F080, 1);
            break;
        case PO_LIGHT:
            g->light_t = 60;
            lmb_lights_dynamic(a);
            break;
        case PO_POISON:
            h->poison = 6;
            break;
        case PO_BLAST:
            lmb_fx_burst(a, h->x, h->y, 1, 0xFF7030, 0);
            lmb_snd_play(SND_FIRE, 240);
            for (int i = 1; i < g->ne; i++)
                if (g->e[i].alive && lmb_dist(h->x, h->y, g->e[i].x, g->e[i].y) <= 1)
                    damage(a, i, roll(6, 10), 0, 120, true);
            damage(a, 0, 2, -1, 120, true);
            break;
        }
        if (!knew) lmb_msg(a, 0xE0C8FF, _("Era: %s."), nm);
        else lmb_msg(a, 0xE0C8FF, _("Tomás: %s."), nm);
        remove_one(g, slot);
        break;
    }
    case IK_SCROLL: {
        int k = g->sc_map[it->sub % SC_N];
        bool knew = g->sc_known[k];
        g->sc_known[k] = 1;
        lmb_item_name(g, it, nm, sizeof nm);
        lmb_snd_play(SND_BLINK, 180);
        if (k == SC_MAP) {
            for (int y = 0; y < g->h; y++)
                for (int x = 0; x < g->w; x++) {
                    bool near_open = false;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++) {
                            int nx = x + dx, ny = y + dy;
                            if (nx >= 0 && ny >= 0 && nx < g->w && ny < g->h && g->map[ny][nx].t != C_WALL) near_open = true;
                        }
                    if (near_open) g->map[y][x].fl |= F_SEEN;
                }
        } else if (k == SC_JUMP) {
            lmb_parts_burst(a, a->vis[0].vx + LMB_S(16), a->vis[0].vy + LMB_S(16), 16, 0x8080FF, 4);
            teleport_far(a);
        } else {
            for (int i = 1; i < g->ne; i++) {
                lmb_ent_t *t = &g->e[i];
                if (t->alive && (g->map[t->y][t->x].fl & F_VIS) && !(lmb_mons[t->type].flags & MF_BOSS)) {
                    t->sleep = 1;
                    t->awake = 0;
                }
            }
        }
        if (!knew) lmb_msg(a, 0xE0C8FF, _("Era: %s."), nm);
        else lmb_msg(a, 0xE0C8FF, _("Leés: %s."), nm);
        remove_one(g, slot);
        break;
    }
    case IK_WEAPON:
    case IK_ARMOR:
    case IK_RING: {
        int8_t *e = it->kind == IK_WEAPON ? &g->eq_w : it->kind == IK_ARMOR ? &g->eq_a : &g->eq_r;
        lmb_item_name(g, it, nm, sizeof nm);
        if (*e == slot) {
            *e = -1;
            lmb_msg(a, 0xD0C8B8, _("Te sacás: %s."), nm);
        } else {
            *e = (int8_t)slot;
            lmb_msg(a, 0xD0C8B8, _("Te ponés: %s."), nm);
        }
        lmb_snd_play(SND_CLICK, 160);
        if (h->hp > lmb_hero_hpmax(g)) h->hp = (int16_t)lmb_hero_hpmax(g);
        if (g->ember > lmb_hero_embermax(g)) g->ember = (int16_t)lmb_hero_embermax(g);
        lmb_lights_dynamic(a);
        break;
    }
    default:
        return;
    }
    a->hud_dirty = true;
    end_hero_turn(a);
}

void lmb_item_drop(lmb_app_t *a, int slot)
{
    lmb_game_t *g = a->g;
    if (slot < 0 || slot >= LMB_INV || !g->inv[slot].kind) return;
    lmb_item_t it = g->inv[slot];
    it.qty = 1;
    if (!lmb_drop_item(g, g->e[0].x, g->e[0].y, it)) return;
    char nm[64];
    lmb_item_name(g, &it, nm, sizeof nm);
    remove_one(g, slot);
    lmb_msg(a, 0xB0A890, _("Dejás: %s."), nm);
    a->hud_dirty = true;
}

int lmb_quick_potion(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    for (int s = 0; s < LMB_INV; s++)
        if (g->inv[s].kind == IK_POTION && g->po_known[g->po_map[g->inv[s].sub % PO_N]] &&
            g->po_map[g->inv[s].sub % PO_N] == PO_HEAL) return s;
    for (int s = 0; s < LMB_INV; s++)
        if (g->inv[s].kind == IK_POTION && !g->po_known[g->po_map[g->inv[s].sub % PO_N]]) return s;
    return -1;
}

/* ---- the monsters' minds --------------------------------------------------------------------- */

static bool mon_can_enter(lmb_game_t *g, int i, int x, int y)
{
    lmb_ent_t *e = &g->e[i];
    const lmb_mondef_t *d = &lmb_mons[e->type];
    if (x < 0 || y < 0 || x >= g->w || y >= g->h) return false;
    if (lmb_ent_at(g, x, y) >= 0) return false;
    const lmb_cell_t *c = &g->map[y][x];
    if (d->flags & MF_PHASE) return x > 0 && y > 0 && x < g->w - 1 && y < g->h - 1 && !(c->fl & F_SOLID) && c->t != C_LAVA;
    if (e->type == M_EEL) return c->t == C_DEEP;
    if (c->fl & F_SOLID) return false;
    if (c->t == C_DEEP) return (d->flags & (MF_FLY | MF_SWIM)) != 0;
    if (c->t == C_LAVA) return (d->flags & MF_FLY) || e->type == M_SLAG || e->type == M_SLAGLING;
    if (c->t == C_WALL) return false;
    return true;
}

static void mon_step_to(lmb_app_t *a, int i, int nx, int ny)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    int fx = e->x, fy = e->y;
    if (g->map[ny][nx].t == C_DOOR) {
        g->map[ny][nx].t = C_DOOROPEN;
        a->alb_dirty = true;
        lmb_lights_rebuild(a);
    }
    e->x = (int8_t)nx;
    e->y = (int8_t)ny;
    lmb_vis_move(a, i, fx, fy);
}

/* a step toward (dir > 0) or away from (dir < 0) the hero */
static bool mon_step(lmb_app_t *a, int i, int dir)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    const lmb_mondef_t *d = &lmb_mons[e->type];
    int hx = g->e[0].x, hy = g->e[0].y;
    int bx = -1, by = -1;
    int best = dir > 0 ? 1 << 30 : -1;
    int16_t (*D)[LMB_MW] = (d->flags & (MF_FLY | MF_SWIM)) ? D_fly : D_walk;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            if (!dx && !dy) continue;
            int nx = e->x + dx, ny = e->y + dy;
            if (!mon_can_enter(g, i, nx, ny)) continue;
            if (!(d->flags & MF_PHASE) && dx && dy && (lmb_opaque(g, nx, e->y) || lmb_opaque(g, e->x, ny))) continue;
            /* wraiths shun strong light, lanterns above all */
            if ((d->flags & MF_SHY) && (d->flags & MF_UNDEAD) && a->cellvis_light[ny][nx] > 150) continue;
            int v;
            if ((d->flags & MF_PHASE) || e->type == M_EEL || (D[ny][nx] >= 9999 && dir > 0)) {
                v = (nx - hx) * (nx - hx) + (ny - hy) * (ny - hy);
            } else {
                v = D[ny][nx] * 16 + ((nx - hx) * (nx - hx) + (ny - hy) * (ny - hy)) / 8;
            }
            if (dir > 0 ? v < best : v > best) {
                best = v;
                bx = nx;
                by = ny;
            }
        }
    if (bx < 0) return false;
    if (dir > 0) {
        int cur;
        if ((d->flags & MF_PHASE) || e->type == M_EEL || D[e->y][e->x] >= 9999)
            cur = (e->x - hx) * (e->x - hx) + (e->y - hy) * (e->y - hy);
        else
            cur = D[e->y][e->x] * 16 + ((e->x - hx) * (e->x - hx) + (e->y - hy) * (e->y - hy)) / 8;
        if (best >= cur) return false;
    }
    if (bx != e->x) a->vis[i].facing = bx < e->x;
    mon_step_to(a, i, bx, by);
    return true;
}

static void mon_wander(lmb_app_t *a, int i)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    for (int t = 0; t < 4; t++) {
        int dx = roll(-1, 1), dy = roll(-1, 1);
        if (!dx && !dy) continue;
        if (mon_can_enter(g, i, e->x + dx, e->y + dy)) {
            if (dx) a->vis[i].facing = dx < 0;
            mon_step_to(a, i, e->x + dx, e->y + dy);
            return;
        }
    }
}

static void shoot(lmb_app_t *a, int i, int lo, int hi, uint32_t rgb, int status, int snd)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    lmb_ent_t *h = &g->e[0];
    uint32_t start = a->seq_t > a->now ? a->seq_t - a->now : 0;
    lmb_vis_anim(a, i, lmb_mons[e->type].big ? AN_CAST : AN_ATTACK);
    a->vis[i].facing = h->x < e->x;
    lmb_snd_play(snd, 180);
    int dist = lmb_dist(e->x, e->y, h->x, h->y);
    uint32_t fly = 60 + (uint32_t)dist * 50;
    lmb_fx_bolt(a, e->x, e->y, h->x, h->y, rgb, start + 100);
    a->seq_t = a->now + start + 100 + fly + 60;
    g->killer = e->type;
    if (!chance(lmb_mons[e->type].acc - (g->invis_t ? 25 : 0))) {
        lmb_fx_num(a, h->x, h->y, -1, 0xA0A0B0, start + 100 + fly);
        return;
    }
    int dmg = roll(lo, hi) - roll(0, lmb_hero_armor(g) / 2);
    if (dmg < 1) dmg = 1;
    damage(a, 0, dmg, i, start + 100 + fly, status == 2);
    if (status == 1) h->poison = (uint8_t)lmb_maxi(h->poison, 4);
    if (status == 2 && g->map[h->y][h->x].t != C_WATER) h->burn = (uint8_t)lmb_maxi(h->burn, 2);
}

static int count_type(lmb_game_t *g, int type)
{
    int n = 0;
    for (int i = 1; i < g->ne; i++)
        if (g->e[i].alive && g->e[i].type == type) n++;
    return n;
}

static bool summon_near(lmb_app_t *a, int i, int type)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    for (int r = 1; r <= 2; r++)
        for (int t = 0; t < 12; t++) {
            int nx = e->x + roll(-r, r), ny = e->y + roll(-r, r);
            if (lmb_walkable(g, nx, ny, true) && lmb_ent_at(g, nx, ny) < 0 && g->map[ny][nx].t != C_DEEP) {
                if (!lmb_spawn_mon(g, type, nx, ny)) return false;
                g->e[g->ne - 1].awake = 1;
                lmb_vis_reset(a);
                lmb_parts_burst(a, nx * LMB_T + LMB_S(16), ny * LMB_T + LMB_S(20), 14, lmb_mons[type].glow ? lmb_mons[type].glow : 0xB0A090, 4);
                return true;
            }
        }
    return false;
}

static void boss_act(lmb_app_t *a, int i)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    const lmb_mondef_t *d = &lmb_mons[e->type];
    lmb_ent_t *h = &g->e[0];
    int dist = lmb_dist(e->x, e->y, h->x, h->y);
    bool los = lmb_los(g, e->x, e->y, h->x, h->y);
    e->phase++;
    if (e->cd) e->cd--;
    switch (e->type) {
    case M_ABBESS:
        if (e->phase % 5 == 0 && count_type(g, M_SKELETON) < 4) {
            lmb_vis_anim(a, i, AN_CAST);
            lmb_snd_play(SND_BOSS, 160);
            lmb_msg(a, 0xA0FFD0, _("La Abadesa levanta a los muertos."));
            summon_near(a, i, M_SKELETON);
            summon_near(a, i, M_SKELETON);
            return;
        }
        if (dist > 1 && los && dist <= 7 && !e->cd) {
            shoot(a, i, 3, 6, 0x80FFD0, 0, SND_SPIT);
            e->cd = 1;
            return;
        }
        break;
    case M_MYCEL:
        if (e->phase % 4 == 0 && count_type(g, M_BEETLE) + count_type(g, M_SLUG) < 3) {
            lmb_vis_anim(a, i, AN_ATTACK);
            lmb_msg(a, 0x90FFC8, _("Madre Micelio pare un bicho."));
            summon_near(a, i, e->phase % 8 ? M_BEETLE : M_SLUG);
            return;
        }
        if (dist > 1 && los && dist <= 7) {
            shoot(a, i, 2, 4, 0x90FF90, 1, SND_SPIT);
            return;
        }
        if (dist <= 1) break;
        return;
    case M_KING:
        if (e->submerged) {
            /* comes up beside the hero */
            e->submerged = 0;
            for (int t = 0; t < 16; t++) {
                int nx = h->x + roll(-1, 1), ny = h->y + roll(-1, 1);
                if ((nx != h->x || ny != h->y) && lmb_walkable(g, nx, ny, true) && lmb_ent_at(g, nx, ny) < 0) {
                    int fx = e->x, fy = e->y;
                    e->x = (int8_t)nx;
                    e->y = (int8_t)ny;
                    lmb_vis_move(a, i, fx, fy);
                    break;
                }
            }
            lmb_parts_burst(a, e->x * LMB_T + LMB_S(16), e->y * LMB_T + LMB_S(24), 20, 0x80C0D0, 3);
            lmb_snd_play(SND_BOSS, 180);
            if (lmb_dist(e->x, e->y, h->x, h->y) <= 1) {
                a->seq_t = a->now + 200;
                melee(a, i, 0, d->dmin + 1, d->dmax + 2, 0);
            }
            return;
        }
        if (g->map[e->y][e->x].t == C_WATER && dist > 1 && !e->cd) {
            e->submerged = 1;
            e->cd = 4;
            lmb_msg(a, 0x80C0D0, _("El Rey Ahogado se hunde."));
            lmb_parts_burst(a, e->x * LMB_T + LMB_S(16), e->y * LMB_T + LMB_S(24), 16, 0x80C0D0, 3);
            return;
        }
        break;
    case M_SMITH:
        if (e->hp * 2 < e->hpmax && !e->splits) {
            e->splits = 1;
            lmb_msg(a, 0xFF9050, _("El Herrero llama a sus diablillos."));
            summon_near(a, i, M_IMP);
            summon_near(a, i, M_IMP);
            return;
        }
        if (dist <= 2 && e->phase % 4 == 0) {
            lmb_vis_anim(a, i, AN_ATTACK);
            lmb_snd_play(SND_BASH, 255);
            lmb_shake(a, 6);
            lmb_fx_burst(a, e->x, e->y, 2, 0xFF7030, 120);
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++) {
                    int nx = e->x + dx, ny = e->y + dy;
                    if (lmb_walkable(g, nx, ny, true) && g->map[ny][nx].t == C_FLOOR && (dx || dy)) g->hazard[ny][nx] = 4;
                }
            if (dist <= 1) damage(a, 0, roll(8, 12) - roll(0, lmb_hero_armor(g)), i, 200, true);
            g->killer = M_SMITH;
            return;
        }
        break;
    }
    if (dist <= 1 && !e->submerged) {
        a->vis[i].facing = h->x < e->x;
        melee(a, i, 0, d->dmin, d->dmax, 0);
        return;
    }
    if (!(d->flags & MF_STILL)) mon_step(a, i, 1);
}

static void mon_act(lmb_app_t *a, int i)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    const lmb_mondef_t *d = &lmb_mons[e->type];
    lmb_ent_t *h = &g->e[0];
    int dist = lmb_dist(e->x, e->y, h->x, h->y);
    bool vis = g->map[e->y][e->x].fl & F_VIS;
    bool hero_seen = vis && !g->invis_t && lmb_los(g, e->x, e->y, h->x, h->y);
    if (g->invis_t && dist <= 1 && chance(30)) hero_seen = true;

    if (e->sleep || !e->awake) {
        bool wake = false;
        if (d->flags & MF_BOSS) wake = hero_seen && dist <= 6;
        else if (hero_seen && dist <= 2) wake = true;
        else if (hero_seen && dist <= 8 && chance(e->sleep ? 12 : 35)) wake = true;
        if (wake) {
            e->sleep = 0;
            e->awake = 1;
            e->tx = h->x;
            e->ty = h->y;
            if (d->flags & MF_BOSS) {
                lmb_banner(a, mname(e->type), _(lmb_theme_names[g->theme]));
                lmb_snd_play(SND_BOSS, 255);
                lmb_shake(a, 5);
            } else if (vis) {
                lmb_msg(a, 0xE0B0A0, _("%s te vio."), mname(e->type));
            }
        }
        return;
    }
    if (hero_seen) {
        e->tx = h->x;
        e->ty = h->y;
    }
    if (d->flags & MF_BOSS) {
        boss_act(a, i);
        return;
    }
    if (e->cd) e->cd--;

    /* a wraith in strong light burns and runs */
    if ((d->flags & MF_SHY) && (d->flags & MF_UNDEAD) && a->cellvis_light[e->y][e->x] > 150) {
        damage(a, i, 2, -1, 0, true);
        if (e->alive) mon_step(a, i, -1);
        return;
    }
    if (e->tx < 0 || !hero_seen) {
        /* lost the hero: go where it was seen, or wander */
        if (e->tx >= 0 && (e->x != e->tx || e->y != e->ty) && !(d->flags & MF_STILL)) {
            if (!mon_step(a, i, 1) || chance(20)) e->tx = -1;
        } else if (!(d->flags & MF_STILL) && chance(40)) {
            mon_wander(a, i);
        }
        if (!hero_seen && dist > 1) return;
    }

    if ((d->flags & MF_ERRATIC) && chance(45)) {
        mon_wander(a, i);
        return;
    }
    if ((d->flags & MF_FLEE) && e->hp * 10 < e->hpmax * 4) {
        if (dist <= 1 && chance(30)) melee(a, i, 0, d->dmin, d->dmax, 0);
        else mon_step(a, i, -1);
        return;
    }
    switch (e->type) {
    case M_SPITCAP:
        if (dist <= 1) break;
        if (dist <= 5 && hero_seen && !e->cd) {
            shoot(a, i, 2, 3, 0x90FF70, 1, SND_SPIT);
            e->cd = 1;
        }
        return;
    case M_IMP:
        if (dist <= 2 && mon_step(a, i, -1)) return;
        if (dist <= 6 && hero_seen && !e->cd) {
            shoot(a, i, 3, 6, 0xFF8030, 2, SND_FIRE);
            e->cd = 2;
            return;
        }
        break;
    case M_BEETLE:
        if (!e->cd && dist >= 2 && dist <= 5 && hero_seen && (e->x == h->x || e->y == h->y || lmb_absi(e->x - h->x) == lmb_absi(e->y - h->y))) {
            int dx = (h->x > e->x) - (h->x < e->x), dy = (h->y > e->y) - (h->y < e->y);
            int steps = 0;
            while (lmb_dist(e->x, e->y, h->x, h->y) > 1 && mon_can_enter(g, i, e->x + dx, e->y + dy) && steps < 5) {
                mon_step_to(a, i, e->x + dx, e->y + dy);
                steps++;
            }
            e->cd = 4;
            if (lmb_dist(e->x, e->y, h->x, h->y) <= 1) {
                lmb_msg(a, 0xE0A080, _("¡El escarabajo embiste!"));
                a->seq_t = a->now + 120;
                melee(a, i, 0, d->dmin * 2, d->dmax * 2, 0);
            }
            return;
        }
        break;
    case M_TOAD:
        if (!e->cd && dist >= 3 && dist <= 4 && hero_seen && (e->x == h->x || e->y == h->y)) {
            /* the tongue pulls the hero to it */
            int dx = (e->x > h->x) - (e->x < h->x), dy = (e->y > h->y) - (e->y < h->y);
            int nx = e->x - dx, ny = e->y - dy;
            if (lmb_walkable(g, nx, ny, false) && lmb_ent_at(g, nx, ny) < 0) {
                lmb_vis_anim(a, i, AN_ATTACK);
                int fx = h->x, fy = h->y;
                h->x = (int8_t)nx;
                h->y = (int8_t)ny;
                lmb_vis_move(a, 0, fx, fy);
                lmb_msg(a, 0xE09090, _("¡La lengua del sapo te arrastra!"));
                lmb_path_stop(a);
                e->cd = 4;
                return;
            }
        }
        if (!e->cd && dist == 2) {
            for (int t = 0; t < 8; t++) {
                int nx = h->x + roll(-1, 1), ny = h->y + roll(-1, 1);
                if (lmb_dist(nx, ny, e->x, e->y) <= 2 && mon_can_enter(g, i, nx, ny) && lmb_dist(nx, ny, h->x, h->y) == 1) {
                    mon_step_to(a, i, nx, ny);
                    e->cd = 2;
                    return;
                }
            }
        }
        break;
    case M_DROWNED:
        if (g->map[e->y][e->x].t == C_WATER && e->hp < e->hpmax) e->hp = (int16_t)lmb_mini(e->hpmax, e->hp + 2);
        break;
    default:
        break;
    }
    if (dist <= 1) {
        if (dist == 1 && e->x != h->x && e->y != h->y && !(d->flags & MF_PHASE) &&
            (lmb_opaque(g, h->x, e->y) || lmb_opaque(g, e->x, h->y))) {
            mon_step(a, i, 1);
            return;
        }
        a->vis[i].facing = h->x < e->x;
        melee(a, i, 0, d->dmin, d->dmax, 0);
        if (e->type == M_WRAITH && g->ember > 0) {
            g->ember--;
            lmb_msg(a, 0x80E0FF, _("El ánima te roba brasa."));
        }
        if ((e->type == M_SLUG || e->type == M_SPITCAP) && chance(40)) h->poison = (uint8_t)lmb_maxi(h->poison, 3);
        return;
    }
    if (d->flags & MF_STILL) return;
    if (!mon_step(a, i, 1) && dist <= 3) mon_wander(a, i);
}

/* ---- a turn ---------------------------------------------------------------------------------- */

bool lmb_monster_seen(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    for (int i = 1; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        if (e->alive && !e->submerged && (g->map[e->y][e->x].fl & F_VIS) && e->awake) return true;
    }
    return false;
}

static void statuses(lmb_app_t *a, int i)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    if (!e->alive) return;
    if (g->hazard[e->y][e->x] && !(i > 0 && (lmb_mons[e->type].flags & MF_FLY)) &&
        !(i > 0 && (e->type == M_SLAG || e->type == M_SLAGLING || e->type == M_SMITH))) {
        e->burn = (uint8_t)lmb_maxi(e->burn, 2);
    }
    if (e->poison) {
        e->poison--;
        damage(a, i, 1, -1, 0, false);
        if (!e->alive) return;
    }
    if (e->burn) {
        e->burn--;
        if (g->map[e->y][e->x].t == C_WATER) e->burn = 0;
        else {
            lmb_parts_burst(a, e->x * LMB_T + LMB_S(16), e->y * LMB_T + LMB_S(14), 4, 0xFF8030, 1);
            damage(a, i, 2, -1, 0, true);
        }
    }
}

static void end_hero_turn(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *h = &g->e[0];
    g->turns++;
    s_rs = g->seed ^ (g->turns * 2654435761u) ^ ((uint32_t)g->depth << 24) ^ 0x5bd1e995u;
    lmb_rng(&s_rs);
    if (a->seq_t < a->now) a->seq_t = a->now;
    a->seq_t += 110;

    /* the hero's timers */
    if (g->guard_t) g->guard_t--;
    if (g->invis_t) g->invis_t--;
    if (g->light_t && !--g->light_t) lmb_msg(a, 0xC0B090, _("Tu luz vuelve a ser la de siempre."));
    int mx = lmb_hero_hpmax(g);
    int rate = lmb_maxi(4, 11 - g->level / 2);
    if (++g->regen_hp >= rate) {
        g->regen_hp = 0;
        if (h->hp < mx && !h->poison) h->hp++;
    }
    int erate = g->cls == CL_WITCH ? 6 : 9;
    if (ring_plus(g, RG_EMBER)) erate -= 2;
    if (++g->regen_em >= erate) {
        g->regen_em = 0;
        if (g->ember < lmb_hero_embermax(g)) g->ember++;
    }
    statuses(a, 0);
    if (g->state) return;

    dmap(g, D_walk, false);
    dmap(g, D_fly, true);
    for (int i = 1; i < g->ne && !g->state; i++) {
        lmb_ent_t *e = &g->e[i];
        if (!e->alive) {
            /* bones pulling themselves together */
            if (e->revive && --e->revive == 0) {
                if (lmb_ent_at(g, e->x, e->y) < 0) {
                    e->alive = 1;
                    e->hp = (int16_t)(e->hpmax / 2);
                    e->awake = 1;
                    lmb_vis_reset(a);
                    if (g->map[e->y][e->x].fl & F_VIS) lmb_msg(a, 0xB8B0A0, _("El esqueleto se vuelve a armar."));
                } else {
                    e->revive = 2;
                }
            }
            continue;
        }
        statuses(a, i);
        if (!e->alive) continue;
        if (e->frozen) { e->frozen--; continue; }
        if (e->stun) { e->stun--; continue; }
        e->energy = (int16_t)(e->energy + lmb_mons[e->type].speed);
        while (e->energy >= 10 && e->alive && !g->state) {
            e->energy = (int16_t)(e->energy - 10);
            mon_act(a, i);
        }
    }
    /* fire on the floor dies down */
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if (g->hazard[y][x]) g->hazard[y][x]--;
    if (h->hp > lmb_hero_hpmax(g)) h->hp = (int16_t)lmb_hero_hpmax(g);
    lmb_after_turn(a);
}

void lmb_after_turn(lmb_app_t *a)
{
    lmb_lights_dynamic(a);
    lmb_update_sight(a);
    a->hud_dirty = true;
    uint32_t until = a->seq_t + 60;
    if (until > a->anim_until) a->anim_until = until;
}
