/*
 * FLIPPER - the rules (see fp_game.h)
 */
#include "fp_game.h"

#include <math.h>
#include <string.h>

#define BALLS       3
#define SAVE_SECS   8.0f
#define SAVE_MB     12.0f
#define MULT_MAX    5

static void snd(fp_game_t *g, int s)
{
    g->snd[g->snd_head % FP_SND_Q] = (uint8_t)s;
    g->snd_head++;
}

static void say(fp_game_t *g, int msg, uint32_t val, float secs)
{
    g->msg = msg;
    g->msg_val = val;
    g->msg_t = secs;
}

static void add(fp_game_t *g, uint32_t pts)
{
    if (g->tilted) return;
    g->score += pts;
}

static void add_bonus(fp_game_t *g, uint32_t pts)
{
    if (g->tilted) return;
    g->bonus += pts;
}

bool fp_game_init(fp_game_t *g, const fp_table_t *t)
{
    memset(g, 0, sizeof(*g));
    g->t = t;
    if (!fp_phys_init(&g->ph, t)) return false;
    g->state = GS_IDLE;
    g->skill_lane = -1;
    return true;
}

void fp_game_free(fp_game_t *g)
{
    fp_phys_free(&g->ph);
}

static void ball_start(fp_game_t *g)
{
    g->mult = 1;
    g->bonus = 0;
    g->tilted = false;
    g->ph.tilted = false;
    g->tilt_meter = 0;
    g->warned = false;
    g->save_t = 0;
    g->save_armed = true;
    g->combo_t = 0;
    g->skill_lane = -1;
    fp_phys_serve(&g->ph);
}

void fp_game_new(fp_game_t *g)
{
    uint32_t best = g->best;
    uint32_t seed = g->ph.rng;
    fp_phys_reset(&g->ph);
    g->ph.rng = seed ? seed : 0x2545F491u;
    g->best = best;
    g->score = 0;
    g->ball = 1;
    g->extra_balls = 0;
    g->extra_lit = false;
    g->locks = 0;
    g->lock_lit = false;
    g->multiball = false;
    g->mb_serve = 0;
    g->jackpot = 50000;
    g->ramps = 0;
    memset(g->top_lit, 0, sizeof g->top_lit);
    memset(g->lane_lit, 0, sizeof g->lane_lit);
    g->drops_t = 0;
    g->auto_t = 0;
    g->msg = MSG_NONE;
    g->msg_t = 0;
    g->new_best = false;
    g->ph.kickback = true;
    g->n_ramps = g->n_jackpots = g->n_multiballs = g->n_drains = g->n_saves = g->n_tilts = 0;
    g->n_locks = g->n_banks = g->n_saucers = g->n_extra = 0;
    g->state = GS_PLAY;
    ball_start(g);
    say(g, MSG_BALL, 1, 1.6f);
}

void fp_game_nudge(fp_game_t *g, float dx, float dy)
{
    if (g->state != GS_PLAY) return;
    float m = sqrtf(dx * dx + dy * dy);
    if (m < 1e-3f) return;
    if (m > 1.6f) {
        dx *= 1.6f / m;
        dy *= 1.6f / m;
        m = 1.6f;
    }
    g->shake = 0.14f;
    g->shake_x = dx / m;
    g->shake_y = dy / m;
    if (g->tilted) return;
    /* the table moves under the ball: the ball keeps going, so relative to
     * the table it gets the shove's opposite, which is what the sensor
     * reads (it measures the push against gravity, HARDWARE.md) */
    fp_phys_nudge(&g->ph, dx * 260.0f, dy * 260.0f);
    g->tilt_meter += 0.30f + 0.35f * m;
    if (g->tilt_meter > 1.0f) {
        g->tilted = true;
        g->ph.tilted = true;
        g->n_tilts++;
        fp_phys_flipper(&g->ph, 0, false);
        fp_phys_flipper(&g->ph, 1, false);
        say(g, MSG_TILT, 0, 3.0f);
        snd(g, SND_TILT);
    } else if (g->tilt_meter > 0.55f && !g->warned) {
        g->warned = true;
        say(g, MSG_WARNING, 0, 1.2f);
        snd(g, SND_WARN);
    }
}

static int in_play(const fp_game_t *g)
{
    return fp_phys_in_play(&g->ph);
}

static void start_multiball(fp_game_t *g)
{
    g->multiball = true;
    g->n_multiballs++;
    g->mb_serve = 2;
    g->mb_wait = 1.2f;
    g->save_t = SAVE_MB;
    g->jackpot = 50000;
    say(g, MSG_MULTIBALL, 0, 2.2f);
    snd(g, SND_MULTI);
    /* the ball that started it waits in the saucer for the others */
    g->ph.saucer_keep = true;
}

static void lanes_complete(fp_game_t *g)
{
    memset(g->top_lit, 0, sizeof g->top_lit);
    add(g, 5000);
    if (g->mult < MULT_MAX) {
        g->mult++;
        say(g, MSG_MULT, (uint32_t)g->mult, 1.4f);
    } else {
        add(g, 20000);
        say(g, MSG_BONUS, 20000, 1.4f);
    }
    snd(g, SND_EXTRA);
}

static void on_event(fp_game_t *g, const fp_event_t *e)
{
    fp_phys_t *p = &g->ph;
    switch (e->kind) {
    case EV_HIT:
        if (e->obj <= OB_BUMP2) {
            add(g, 100);
            add_bonus(g, 20);
            snd(g, SND_BUMP);
        } else if (e->obj == OB_SLING_L || e->obj == OB_SLING_R) {
            add(g, 10);
            snd(g, SND_SLING);
        } else if (OB_IS_DROP(e->obj)) {
            add(g, 500);
            add_bonus(g, 200);
            if (p->down[OB_DROP0] && p->down[OB_DROP1] && p->down[OB_DROP2]) {
                add(g, 5000);
                g->drops_t = 1.0f;
                snd(g, SND_DROPS);
                if (g->multiball) {
                    add(g, 10000);
                    g->jackpot += 10000;
                    say(g, MSG_BONUS, 10000, 1.2f);
                } else if (!g->lock_lit) {
                    g->n_banks++;
                    g->lock_lit = true;
                    say(g, MSG_LOCK_LIT, 0, 1.6f);
                }
            } else {
                snd(g, SND_DROP);
            }
        }
        break;
    case EV_ROLL:
        if (e->obj >= TR_TOP0 && e->obj <= TR_TOP2) {
            if (e->speed <= 0) break;           /* only rolling down them */
            int i = e->obj - TR_TOP0;
            add(g, 300);
            add_bonus(g, 100);
            if (g->skill_lane == i && g->skill_t < 6.0f) {
                add(g, 25000);
                say(g, MSG_SKILL, 25000, 1.8f);
                snd(g, SND_JACKPOT);
            } else {
                snd(g, SND_LANE);
            }
            g->skill_lane = -1;
            g->top_lit[i] = 1;
            if (g->top_lit[0] && g->top_lit[1] && g->top_lit[2]) lanes_complete(g);
        } else if (e->obj >= TR_OUTL && e->obj <= TR_OUTR) {
            if (e->speed <= 0) break;
            int i = e->obj - TR_OUTL;
            bool out = e->obj == TR_OUTL || e->obj == TR_OUTR;
            add(g, out ? 2000 : 500);
            add_bonus(g, 100);
            g->lane_lit[i] = 1;
            snd(g, SND_LANE);
            if (g->lane_lit[0] && g->lane_lit[1] && g->lane_lit[2] && g->lane_lit[3]) {
                memset(g->lane_lit, 0, sizeof g->lane_lit);
                add(g, 10000);
                if (!p->kickback) {
                    p->kickback = true;
                    say(g, MSG_KICKBACK, 0, 1.4f);
                }
            }
        } else if (e->obj == TR_ORBIT_L || e->obj == TR_ORBIT_R) {
            if (e->speed >= 0) break;           /* going up the orbit */
            uint32_t v = 3000;
            if (g->combo_t > 0) {
                v *= 2;
                say(g, MSG_COMBO, v, 1.2f);
            }
            add(g, v);
            add_bonus(g, 500);
            snd(g, SND_ORBIT);
        }
        break;
    case EV_RAMP_IN:
        snd(g, SND_LAUNCH);
        break;
    case EV_RAMP_DONE:
        g->n_ramps++;
        add(g, 7500);
        add_bonus(g, 1000);
        g->combo_t = 4.0f;
        if (g->multiball) {
            add(g, g->jackpot);
            say(g, MSG_JACKPOT, g->jackpot, 2.0f);
            g->n_jackpots++;
            g->jackpot += 25000;
            snd(g, SND_JACKPOT);
        } else {
            snd(g, SND_RAMP);
            if (!g->extra_lit) {
                g->ramps++;
                if (g->ramps >= 3) {
                    g->ramps = 0;
                    g->extra_lit = true;
                    say(g, MSG_EXTRA_LIT, 0, 1.6f);
                }
            }
        }
        break;
    case EV_SAUCER:
        g->n_saucers++;
        add(g, 2500);
        snd(g, SND_SAUCER);
        if (g->tilted) break;
        if (g->extra_lit) {
            g->extra_lit = false;
            g->extra_balls++;
            g->n_extra++;
            say(g, MSG_EXTRA_BALL, 0, 2.0f);
            snd(g, SND_EXTRA);
        }
        if (g->lock_lit && !g->multiball) {
            g->lock_lit = false;
            g->locks++;
            g->n_locks++;
            add(g, 10000);
            if (g->locks >= 2) {
                g->locks = 0;
                start_multiball(g);
            } else {
                /* the ball is held, and a new one waits on the plunger */
                say(g, MSG_LOCKED, (uint32_t)g->locks, 1.8f);
                p->ball[e->ball].state = BS_OFF;
                fp_phys_serve(p);
                if (!fp_phys_drops_up(p)) g->drops_t = 0.15f;
            }
        }
        break;
    case EV_KICKBACK:
        add(g, 1000);
        snd(g, SND_KICK);
        break;
    case EV_LAUNCH:
        snd(g, SND_LAUNCH);
        if (g->save_armed) {
            g->save_armed = false;
            if (g->save_t < SAVE_SECS) g->save_t = SAVE_SECS;
            g->skill_lane = (int)(p->rng % 3u);
            g->skill_t = 0;
        }
        break;
    case EV_FLIP:
        snd(g, SND_FLIP);
        /* lane change: the lit top lanes move with the flipper */
        if (e->obj == 0) {
            uint8_t a = g->top_lit[0];
            g->top_lit[0] = g->top_lit[1];
            g->top_lit[1] = g->top_lit[2];
            g->top_lit[2] = a;
        } else {
            uint8_t a = g->top_lit[2];
            g->top_lit[2] = g->top_lit[1];
            g->top_lit[1] = g->top_lit[0];
            g->top_lit[0] = a;
        }
        break;
    case EV_WALL:
        snd(g, SND_WALL);
        break;
    case EV_DRAIN:
        g->n_drains++;
        if (g->save_t > 0 && !g->tilted) {
            g->n_saves++;
            fp_phys_serve(p);
            g->auto_t = 0.7f;
            say(g, MSG_SAVED, 0, 1.4f);
            snd(g, SND_EXTRA);
            break;
        }
        snd(g, SND_DRAIN);
        break;
    default:
        break;
    }
}

static void ball_over(fp_game_t *g)
{
    g->state = GS_BALL_END;
    g->multiball = false;
    g->mb_serve = 0;
    g->end_t = 0;
    g->bonus_left = g->tilted ? 0 : g->bonus * (uint32_t)g->mult;
    fp_phys_flipper(&g->ph, 0, false);
    fp_phys_flipper(&g->ph, 1, false);
    say(g, MSG_BONUS, g->bonus_left, 2.6f);
}

static void next_ball(fp_game_t *g)
{
    g->ph.saucer_keep = false;
    if (g->extra_balls > 0) {
        g->extra_balls--;
        g->state = GS_PLAY;
        ball_start(g);
        say(g, MSG_SHOOT_AGAIN, 0, 1.8f);
        return;
    }
    if (g->ball >= BALLS) {
        g->state = GS_OVER;
        if (g->score > g->best) {
            g->best = g->score;
            g->new_best = true;
        }
        say(g, MSG_GAME_OVER, 0, 99.0f);
        return;
    }
    g->ball++;
    g->state = GS_PLAY;
    ball_start(g);
    say(g, MSG_BALL, (uint32_t)g->ball, 1.6f);
}

void fp_game_step(fp_game_t *g, float dt, const fp_input_t *in)
{
    fp_phys_t *p = &g->ph;
    if (dt > 0.05f) dt = 0.05f;
    g->time += dt;
    if (g->msg_t > 0) {
        g->msg_t -= dt;
        if (g->msg_t <= 0) g->msg = MSG_NONE;
    }
    if (g->shake > 0) g->shake -= dt;
    if (g->cheat_t > 0 && g->time >= g->cheat_t) {
        int b = fp_phys_on_plunger(&g->ph);
        g->cheat_t = 0;
        if (b >= 0) {
            fp_ball_t *bl = &g->ph.ball[b];
            bl->state = BS_RAMP;
            bl->rs = g->t->ramp.total * 0.40f;
            bl->rv = 420.0f;
            g->save_armed = false;
        }
    }

    if (g->state == GS_BALL_END) {
        g->end_t += dt;
        if (g->end_t > 0.6f && g->bonus_left > 0) {
            uint32_t chunk = g->bonus_left > 2000 ? g->bonus_left / 6 + 1 : g->bonus_left;
            g->tick_t += dt;
            if (g->tick_t > 0.09f) {
                g->tick_t = 0;
                if (chunk > g->bonus_left) chunk = g->bonus_left;
                g->score += chunk;
                g->bonus_left -= chunk;
                snd(g, SND_TICK);
            }
        }
        if (g->end_t > 2.6f && g->bonus_left == 0) next_ball(g);
        fp_phys_step(p, dt);
        p->nev = 0;
        return;
    }
    if (g->state != GS_PLAY) {
        fp_phys_step(p, dt);
        p->nev = 0;
        return;
    }

    /* the player's hands */
    fp_phys_flipper(p, 0, in->flip[0] && !g->tilted);
    fp_phys_flipper(p, 1, in->flip[1] && !g->tilted);
    if (fp_phys_on_plunger(p) >= 0) {
        if (g->auto_t > 0) {
            g->auto_t -= dt;
            p->plunger_pull = 0.6f * (1.0f - g->auto_t / 0.7f);
            if (g->auto_t <= 0) fp_phys_launch(p, 0.82f + (float)(p->rng % 100u) * 0.0012f);
        } else {
            p->plunger_pull = in->pull;
            if (in->launch) fp_phys_launch(p, in->power);
        }
    }

    fp_phys_step(p, dt);
    for (int i = 0; i < p->nev; i++) on_event(g, &p->ev[i]);
    p->nev = 0;

    /* timers */
    if (g->save_t > 0 && !g->save_armed) g->save_t -= dt;
    if (g->combo_t > 0) g->combo_t -= dt;
    g->skill_t += dt;
    if (g->tilt_meter > 0) {
        g->tilt_meter -= 0.30f * dt;
        if (g->tilt_meter < 0) g->tilt_meter = 0;
    }
    if (g->drops_t > 0) {
        g->drops_t -= dt;
        if (g->drops_t <= 0 && !fp_phys_drops_up(p)) g->drops_t = 0.15f;
    }
    if (g->multiball && g->mb_serve > 0) {
        g->mb_wait -= dt;
        if (g->mb_wait <= 0 && fp_phys_on_plunger(p) < 0) {
            if (fp_phys_serve(p) >= 0) {
                g->auto_t = 0.5f;
                g->mb_serve--;
                g->mb_wait = 1.1f;
            }
        }
        if (g->mb_serve == 0) fp_phys_saucer_release(p);
    }

    int n = in_play(g);
    if (g->multiball && n <= 1 && g->mb_serve == 0) {
        g->multiball = false;
        fp_phys_saucer_release(p);
    }
    if (n == 0) ball_over(g);
}

bool fp_game_lamp(const fp_game_t *g, int l)
{
    bool blink = fmodf(g->time, 0.5f) < 0.25f;
    bool fast = fmodf(g->time, 0.2f) < 0.1f;
    const fp_phys_t *p = &g->ph;
    switch (l) {
    case LA_TOP0:
    case LA_TOP1:
    case LA_TOP2: {
        int i = l - LA_TOP0;
        if (g->skill_lane == i && g->skill_t < 6.0f) return fast;
        return g->top_lit[i] != 0;
    }
    case LA_OUTL: return g->lane_lit[0] != 0;
    case LA_INL:  return g->lane_lit[1] != 0;
    case LA_INR:  return g->lane_lit[2] != 0;
    case LA_OUTR: return g->lane_lit[3] != 0;
    case LA_KICK: return p->kickback;
    case LA_DROP0:
    case LA_DROP1:
    case LA_DROP2: return p->down[OB_DROP0 + (l - LA_DROP0)] != 0;
    case LA_LOCK: return g->lock_lit ? blink : (g->locks > 0);
    case LA_EXTRA: return g->extra_lit ? blink : false;
    case LA_RAMP: return g->multiball ? fast : (g->ramps > 0 || blink);
    case LA_JACKPOT: return g->multiball && blink;
    case LA_ORBIT_L:
    case LA_ORBIT_R: return g->combo_t > 0 ? fast : false;
    case LA_X2: return g->mult >= 2;
    case LA_X3: return g->mult >= 3;
    case LA_X4: return g->mult >= 4;
    case LA_X5: return g->mult >= 5;
    case LA_SAVE: return g->extra_balls > 0 || (g->save_t > 0 && (g->save_t > 2.0f || fast));
    default: return false;
    }
}

void fp_game_cheat(fp_game_t *g, int what)
{
    fp_phys_t *p = &g->ph;
    if (what == 1) {
        /* the second lock made: the ball in the saucer starts multiball */
        int b = fp_phys_on_plunger(p);
        if (b < 0) return;
        p->ball[b].state = BS_SAUCER;
        p->ball[b].hold = p->saucer_hold;
        g->save_armed = false;
        g->locks = 1;
        g->lock_lit = true;
        if (p->nev < FP_MAX_EV) {
            fp_event_t *e = &p->ev[p->nev++];
            e->kind = EV_SAUCER;
            e->ball = (int8_t)b;
            e->obj = -1;
            e->speed = 0;
        }
    } else if (what == 3) {
        /* the last ball, gone: the end of a game */
        int b = fp_phys_on_plunger(p);
        if (b >= 0) p->ball[b].state = BS_OFF;
        g->ball = 3;
        g->score = 123450;
    } else if (what == 4) {
        /* in three seconds, a ball straight up the ramp (pictures of the top) */
        g->cheat_t = g->time + 3.0f;
        g->top_lit[1] = 1;
        g->mult = 2;
    } else if (what == 2) {
        g->top_lit[0] = g->top_lit[2] = 1;
        g->lane_lit[1] = g->lane_lit[2] = 1;
        g->mult = 3;
        g->extra_lit = true;
        g->lock_lit = true;
    }
}

/* ---- the bot ------------------------------------------------------------- */

void fp_game_bot(fp_game_t *g, fp_input_t *in, float dt)
{
    static float hold[2], wait[2];
    static float pull_t;
    fp_phys_t *p = &g->ph;
    const fp_table_t *t = g->t;
    in->launch = false;
    for (int s = 0; s < 2; s++) {
        const fp_flipdef_t *f = &t->flip[s];
        bool want = false;
        for (int i = 0; i < FP_MAX_BALLS; i++) {
            const fp_ball_t *b = &p->ball[i];
            if (b->state != BS_FREE) continue;
            float dx = b->x - f->x, dy = b->y - f->y;
            bool side = s == 0 ? b->x < 173 : b->x >= 173;
            /* where the ball will be in ~25 ms */
            float fx = dx + b->vx * 0.025f, fy = dy + b->vy * 0.025f;
            if (side && fy > -40 && fy < 26 && fx * (s == 0 ? 1 : -1) > -10 && fx * (s == 0 ? 1 : -1) < 60 && b->vy > -200)
                want = true;
        }
        /* a human's reaction: somewhere between 0 and 60 ms late */
        if (want && hold[s] <= 0 && wait[s] <= 0) {
            p->rng ^= p->rng << 13;
            p->rng ^= p->rng >> 17;
            p->rng ^= p->rng << 5;
            wait[s] = 0.001f + (float)(p->rng % 60u) * 0.001f;
        }
        if (wait[s] > 0) {
            wait[s] -= dt;
            if (wait[s] <= 0) hold[s] = 0.16f;
        }
        if (hold[s] > 0) hold[s] -= dt;
        in->flip[s] = hold[s] > 0;
    }
    if (fp_phys_on_plunger(p) >= 0 && g->auto_t <= 0) {
        pull_t += dt;
        if (pull_t < dt * 1.5f) {
            p->rng ^= p->rng << 13;
            p->rng ^= p->rng >> 17;
            p->rng ^= p->rng << 5;
        }
        in->pull = pull_t > 0.6f ? 0.55f + 0.45f * (float)(p->rng % 100u) / 100.0f : pull_t;
        if (pull_t > 0.9f) {
            in->launch = true;
            in->power = in->pull;
            pull_t = 0;
        }
    } else {
        pull_t = 0;
        in->pull = 0;
    }
}
