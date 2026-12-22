/*
 * MAREJADA - racing the paired watch: mj_net.c's protocol on the HAL's link
 */
#include "mj_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"

#include <stdio.h>

#define LINK_APP "marejada"

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

static void out(void *ctx, bool reliable, const void *d, int len)
{
    (void)ctx;
    if (reliable) aos_hal_link_send_reliable(d, (size_t)len);
    else aos_hal_link_send_partner(d, (size_t)len);
}

/* is there a watch it is paired with? */
bool link_available(app_t *a)
{
    if (!aos_hal_link_running()) a->link_ours = aos_hal_link_start();
    aos_link_partner_t p;
    if (aos_hal_link_partner(&p) && p.valid) {
        snprintf(a->partner, sizeof a->partner, "%s", p.name[0] ? p.name : "?");
        return true;
    }
#ifdef AOS_SIM_BUILTIN
    if (getenv("AOS_SIM_LINK_PARTNER")) {
        snprintf(a->partner, sizeof a->partner, "sim");
        return true;
    }
#endif
    if (a->link_ours) {
        aos_hal_link_stop();
        a->link_ours = false;
    }
    return false;
}

static void lobby_text(app_t *a)
{
    char b[200];
    snprintf(b, sizeof b, "%s %s...\n\n%s", _("Esperando a"), a->partner, _("Entrá en Marejada y en Dos relojes también en el otro. El lugar, el cielo y el mar son los del reloj que larga la carrera."));
    lv_label_set_text(a->lobby_lbl, b);
}

void link_begin(app_t *a)
{
    if (!link_available(a) || (!aos_hal_link_running() && !aos_hal_link_start())) {
        aos_ui_toast(_("El enlace no arrancó"), 2500);
        return;
    }
    aos_hal_link_offer(LINK_APP);
    aos_hal_link_reliable_reset();
    aos_link_stats_t st;
    memset(&st, 0, sizeof st);
    aos_hal_link_stats(&st);
    const style_t *m = &a->o.me;
    net_look_t l = { (uint8_t)m->craft, (uint8_t)m->paint, (uint8_t)m->paint2, (uint8_t)m->suit, (uint8_t)m->helmet, (uint8_t)m->number };
    net_race_t r = { (uint8_t)a->o.place, (uint8_t)a->o.rev, (uint8_t)a->o.sky, (uint8_t)a->o.sea, (uint8_t)a->o.laps };
    a->net.send = out;
    a->net.ctx = a;
    uint32_t nonce = now_ms() * 2654435761u;
    for (int i = 0; i < 6; i++) nonce = nonce * 31u + st.own_mac[i];
    net_begin(&a->net, st.own_mac, nonce | 1u, &l, &r, now_ms());
    a->link_on = true;
    a->link_told = false;
    lobby_text(a);
    app_go(a, ST_LOBBY);
}

void link_end(app_t *a)
{
    if (a->link_on) {
        net_end(&a->net);
        aos_hal_link_offer("");
    }
    if (a->link_on || a->link_ours) aos_hal_link_stop();
    a->link_on = a->link_ours = false;
}

void link_loaded(app_t *a) { net_loaded(&a->net); }

void link_result(app_t *a)
{
    const racer_t *m = &a->game.r[a->game.me];
    net_send_result(&a->net, m->time, m->best_lap);
}

void link_tick(app_t *a)
{
    net_t *n = &a->net;
    aos_link_frame_t f;
    uint32_t now = now_ms();
    while (aos_hal_link_recv_reliable(&f) > 0) net_recv(n, f.data, f.len, true, now);
    while (aos_hal_link_recv(&f) > 0) net_recv(n, f.data, f.len, false, now);
    if (aos_hal_link_reliable_lost()) {
        aos_hal_link_reliable_reset();
        net_lost(n);
    }
    net_tick(n, now);
    uint32_t ev = n->ev;
    n->ev = 0;
    if ((ev & NE_VERSION) && !a->link_told) {
        a->link_told = true;
        lv_label_set_text(a->lobby_lbl, _("El otro reloj tiene otra versión de Marejada. Actualizá los dos."));
    }
    if (ev & NE_LOBBY) app_go(a, ST_LOBBY);
    if (ev & NE_LOAD) {
        a->r_mode = GM_LINK;
        a->r_place = mj_iclamp(n->race.place, 0, PL_N - 1);
        a->r_sky = mj_iclamp(n->race.sky, 0, SKY_N - 1);
        a->r_sea = mj_iclamp(n->race.sea, 0, SEA_N - 1);
        a->r_laps = mj_iclamp(n->race.laps, 1, 3);
        a->r_rev = n->race.reverse & 1;
        a->r_seed = n->seed | 1u;
        app_race(a);
    }
    if (ev & NE_GO) app_go(a, ST_RACE);
    game_t *g = &a->game;
    bool racing = (a->state == ST_RACE || a->state == ST_PAUSE) && a->r_mode == GM_LINK;
    if (racing && g->n > 1) {
        racer_t *o = &g->r[1];
        if (ev & NE_POS) {
            const net_pos_t *p = &n->pos;
            o->net_pos = v3_make(p->x, p->y, p->z);
            o->net_vel = v3_make(p->vx, p->vy, p->vz);
            o->net_yaw = p->yaw;
            o->net_age = 0;
            o->steer = p->steer;
            o->boosting = p->boost != 0;
        }
        if (ev & NE_RESULT) {
            o->time = n->peer_time;
            o->done = true;
        }
        const racer_t *m = &g->r[0];
        net_pos_t p = {
            .x = m->pos.x, .y = m->pos.y, .z = m->pos.z, .vx = m->vel.x, .vy = m->vel.y, .vz = m->vel.z, .yaw = m->yaw, .steer = m->steer,
            .lap = (uint8_t)mj_iclamp(m->lap, 0, 255), .boost = m->boosting, .prog = m->prog,
        };
        if (a->state == ST_PAUSE) p.vx = p.vy = p.vz = 0;
        net_send_pos(n, &p, now);
    }
    if ((ev & NE_RESULT) && a->state == ST_RESULT) ui_result(a);
    if (ev & NE_GONE) {
        char b[96];
        snprintf(b, sizeof b, "%s: %s", a->partner, _("se fue de la carrera"));
        aos_ui_toast(b, 3000);
        if (a->state == ST_RACE || a->state == ST_PAUSE) {
            if (g->n > 1) g->r[1].on = false;       /* the race goes on alone */
        } else if (a->state != ST_RESULT) {
            link_end(a);
            app_go(a, ST_MENU);
        }
    }
}
