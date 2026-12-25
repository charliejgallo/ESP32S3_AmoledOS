/*
 * MILA KART - racing the paired watch: kt_net.c's protocol on the HAL's link
 *
 * LVGL's thread talks to the radio and the worker moves the race: what goes
 * from one to the other is in the app's boxes (box_in, box_out, the casts),
 * each written by one and emptied by the other.
 */
#include "kt_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINK_APP "milakart"

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

/* a kart's number on the other watch: the two players change places */
static int turned(int i) { return i == 0 ? 1 : i == 1 ? 0 : i; }

static void out(void *ctx, bool reliable, const void *d, int len)
{
    (void)ctx;
    if (reliable) aos_hal_link_send_reliable(d, (size_t)len);
    else aos_hal_link_send_partner(d, (size_t)len);
}

/* is there a watch it is paired with? */
bool ktl_available(app_t *a)
{
    if (!aos_hal_link_running()) a->link_ours = aos_hal_link_start();
    aos_link_partner_t p;
    memset(&p, 0, sizeof p);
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

void ktl_begin(app_t *a)
{
    if (a->link_on) ktl_end(a);
    if (!ktl_available(a) || (!aos_hal_link_running() && !aos_hal_link_start())) {
        aos_ui_toast(_("El enlace no arrancó"), 2500);
        kta_to_menu(a);
        return;
    }
    aos_hal_link_offer(LINK_APP);
    aos_hal_link_reliable_reset();
    aos_link_stats_t st;
    memset(&st, 0, sizeof st);
    aos_hal_link_stats(&st);
    ktp_race_t r = { (uint8_t)a->world, a->save.diff };
    a->net.send = out;
    a->net.ctx = a;
    uint32_t nonce = now_ms() * 2654435761u;
    for (int i = 0; i < 6; i++) nonce = nonce * 31u + st.own_mac[i];
    ktp_begin(&a->net, st.own_mac, nonce | 1u, a->save.who, &r, now_ms());
    a->link_on = true;
    a->link_told = false;
    /* over a picture, which a race may have left without */
    kta_pose(a, KN_LOBBY);
}

void ktl_end(app_t *a)
{
    if (a->link_on) {
        ktp_end(&a->net);
        aos_hal_link_offer("");
    }
    if (a->link_on || a->link_ours) aos_hal_link_stop();
    a->link_on = a->link_ours = false;
}

void ktl_loaded(app_t *a) { ktp_loaded(&a->net); }

void ktl_tick(app_t *a)
{
    ktp_t *n = &a->net;
    aos_link_frame_t f;
    uint32_t now = now_ms();
    while (aos_hal_link_recv_reliable(&f) > 0) ktp_recv(n, f.data, f.len, true, now);
    while (aos_hal_link_recv(&f) > 0) ktp_recv(n, f.data, f.len, false, now);
    if (aos_hal_link_reliable_lost()) {
        aos_hal_link_reliable_reset();
        ktp_lost(n);
    }
    ktp_tick(n, now);
    /* the lobby's picture is on its way: what happens next waits for it */
    if (n->state <= NS_LOADING && kta_busy(a)) return;
    uint32_t ev = n->ev;
    n->ev = 0;
    if ((ev & NE_VERSION) && !a->link_told && a->screen == KN_LOBBY && a->lobby_lbl) {
        a->link_told = true;
        lv_label_set_text(a->lobby_lbl, _("El otro reloj tiene otra versión de Mila Kart. Actualizá los dos."));
    }
    if (ev & NE_LOBBY) kta_pose(a, KN_LOBBY);
    if (ev & NE_LOAD) kta_play(a);
    if (ev & NE_GO) {
        a->ok = a->done = true;
        a->then = KN_RACE;
    }
    bool racing = n->state == NS_RACE && (a->screen == KN_RACE || a->screen == KN_PAUSE);
    if (ev & NE_POS) a->nin = n->npos;
    if (racing) {
        if (a->nin && !a->in_full) {
            for (int i = 0; i < KG_KARTS; i++) a->in_has[i] = false;
            for (int i = 0; i < a->nin; i++) {
                int k = turned(n->pos[i].i);
                if (k >= KG_KARTS) continue;
                a->box_in[k] = n->pos[i].k;
                a->in_has[k] = true;
            }
            a->nin = 0;
            __atomic_store_n(&a->in_full, true, __ATOMIC_RELEASE);
        }
        for (int i = 0; i < n->ncast && a->ci_w - a->ci_r < 8; i++) {
            kg_cast_t c = n->cast[i];
            c.from = (uint8_t)turned(c.from);
            if (c.to >= 0) c.to = (int8_t)turned(c.to);
            a->cast_in[a->ci_w & 7] = c;
            __atomic_store_n(&a->ci_w, a->ci_w + 1, __ATOMIC_RELEASE);
        }
        n->ncast = 0;
        if (__atomic_load_n(&a->out_full, __ATOMIC_ACQUIRE)) {
            memcpy(a->mine, a->box_out, sizeof a->mine);
            a->nmine = n->host ? KG_KARTS - 1 : 1;
            __atomic_store_n(&a->out_full, false, __ATOMIC_RELEASE);
        }
        while (a->co_r != __atomic_load_n(&a->co_w, __ATOMIC_ACQUIRE)) {
            ktp_send_cast(n, &a->cast_out[a->co_r & 7]);
            __atomic_store_n(&a->co_r, a->co_r + 1, __ATOMIC_RELEASE);
        }
        if (a->screen == KN_PAUSE)
            for (int i = 0; i < a->nmine; i++) a->mine[i].vx = a->mine[i].vy = 0;       /* it stands there */
        static const uint8_t I[KG_KARTS - 1] = { 0, 2, 3 };
        ktp_send_pos(n, I, a->mine, a->nmine, now);
    }
    if (ev & NE_GONE) {
        char b[96];
        snprintf(b, sizeof b, "%s: %s", a->partner, _("se fue de la carrera"));
        bool in = a->screen == KN_RACE || a->screen == KN_PAUSE;
        if (a->screen != KN_RESULT) aos_ui_toast(b, 3000);
        ktl_end(a);
        if (in) a->gone = true;                         /* the race goes on: the watch drives them */
        else if (a->screen != KN_RESULT) kta_to_menu(a);
    }
}

void ktl_before(app_t *a)
{
    kg_t *g = &a->game;
    if (__atomic_load_n(&a->in_full, __ATOMIC_ACQUIRE)) {
        for (int i = 0; i < g->karts; i++)
            if (a->in_has[i]) kg_net_in(g, i, &a->box_in[i]);
        __atomic_store_n(&a->in_full, false, __ATOMIC_RELEASE);
    }
    while (a->ci_r != __atomic_load_n(&a->ci_w, __ATOMIC_ACQUIRE)) {
        kg_net_cast(g, &a->cast_in[a->ci_r & 7]);
        __atomic_store_n(&a->ci_r, a->ci_r + 1, __ATOMIC_RELEASE);
    }
    if (a->gone) {
        a->gone = false;
        kg_net_gone(g);
    }
}

void ktl_after(app_t *a)
{
    kg_t *g = &a->game;
    if (!g->link) return;
    for (int i = 0; i < g->ncast; i++) {
        if (a->co_w - __atomic_load_n(&a->co_r, __ATOMIC_ACQUIRE) >= 8) break;
        a->cast_out[a->co_w & 7] = g->cast[i];
        __atomic_store_n(&a->co_w, a->co_w + 1, __ATOMIC_RELEASE);
    }
    g->ncast = 0;
    if (__atomic_load_n(&a->out_full, __ATOMIC_ACQUIRE)) return;
    static const uint8_t I[KG_KARTS - 1] = { 0, 2, 3 };
    for (int i = 0; i < KG_KARTS - 1; i++) kg_net_out(g, I[i], &a->box_out[i]);
    __atomic_store_n(&a->out_full, true, __ATOMIC_RELEASE);
}
