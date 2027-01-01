/*
 * SDR - the finder: what is around, on Bluetooth LE, on Wi-Fi and on the
 * local network, one record each (classify.h), and a hot or cold page to walk
 * towards one of them.
 *
 * One radio does it all, so the search takes turns: the local network (only
 * while the watch is still on it), Bluetooth, then the Wi-Fi channels (the
 * watch leaves its network for those seconds and rejoins after).
 */
#include "ui.h"

#define CAP             300             /* records, in PSRAM */
#define ROWS            100             /* of them shown */
#define ROW_H           56
#define BLE_MS          8000
#define WIFI_MS         7000            /* two passes over the 13 channels */
#define LAN_MS          6000
#define LAN_EVERY       4               /* cycles */
#define SORT_MS         1500
#define BLE_RX          48
#define WIFI_RX         24
#define LAN_RX          48
#define STA_RX          32
#define LOST_MS         60000           /* Find: a station with no data this long is looked for on every channel */
#define ROUNDS          4               /* reads a tick: a crowded air must not hold the screen */

enum { P_NONE, P_LAN, P_BLE, P_WIFI, P_COUNT };

typedef struct {
    lv_obj_t *box, *name, *sub, *rssi;
    uint8_t src, addr_type, addr[6];            /* what is drawn on it */
} row_t;

static struct {
    sc_table_t tab;
    sc_dev_t *mem;
    aos_ble_adv_t *ble_rx;
    aos_wifi_frame_t *frm;
    aos_lan_service_t *lan;
    aos_wifi_station_t *sta;

    bool running, hidden;
    int mask;
    int phase, cycle;
    uint32_t phase_ms, ui_ms;

    /* the list page */
    lv_obj_t *list, *status, *start, *bt_btn, *chip[4];
    row_t row[ROWS];
    int nrows;
    uint16_t order[CAP];                        /* sc_sort()'s */
    int norder;
    uint32_t sort_ms;

    /* the chosen one, by identity: indexes are reused */
    uint8_t sel_src, sel_type, sel_addr[6];

    /* detail and find */
    lv_obj_t *info, *big, *heat, *bar, *trend, *age, *sound_btn;
    float smooth, before;
    bool has, sound;
    uint32_t heard_ms, data_ms, trend_ms, beep_ms, retry_ms, listen_ms;
} S;

static const int CHIP_CAT[4] = { SC_CAT_BT, SC_CAT_TRACKER, SC_CAT_WIFI, SC_CAT_HOME };

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

/* -------------------------------------------------------------------------- */
/* The radios, one at a time                                                   */
/* -------------------------------------------------------------------------- */

static void phase_leave(void)
{
    if (S.phase == P_BLE) aos_hal_ble_scan_stop();
    if (S.phase == P_WIFI) aos_hal_wifi_sniff_stop();
    if (S.phase == P_LAN) aos_hal_lan_browse_cancel();
    S.phase = P_NONE;
}

static bool phase_enter(int p)
{
    bool ok = false;
    if (p == P_LAN) {
        ok = (S.mask & SC_CAT_HOME) && S.cycle % LAN_EVERY == 0 &&
             aos_hal_net_state() == AOS_NET_CONNECTED &&
             aos_hal_lan_browse_start(SC_LAN_SERVICES, SC_LAN_SERVICES_N);
    } else if (p == P_BLE) {
        ok = (S.mask & (SC_CAT_BT | SC_CAT_TRACKER | SC_CAT_HOME)) && aos_hal_bt_enabled() &&
             aos_hal_ble_scan_start(true, 100);
    } else if (p == P_WIFI) {
        /* Clients only when Wi-Fi is asked for: data frames are most of the air. */
        ok = (S.mask & SC_CAT_WIFI) ? aos_hal_wifi_sniff_start_clients()
             : (S.mask & SC_CAT_HOME) && aos_hal_wifi_sniff_start();
    }
    if (ok) {
        S.phase = p;
        S.phase_ms = now_ms();
    }
    return ok;
}

/* The next radio that can be used after the current one. */
static void phase_next(void)
{
    int p = S.phase ? S.phase : P_COUNT - 1;
    phase_leave();
    for (int i = 0; i < P_COUNT - 1; i++) {
        p = p % (P_COUNT - 1) + 1;              /* LAN, BLE, Wi-Fi, LAN... */
        if (p == P_LAN) S.cycle++;
        if (phase_enter(p)) return;
    }
}

static void engine_restart(void)
{
    phase_leave();
    S.cycle = -1;                               /* the first turn asks the network */
    if (S.running && !S.hidden) phase_next();
}

static void feed_ble(void)
{
    for (int k = 0, n = BLE_RX; k < ROUNDS && n == BLE_RX; k++) {
        n = aos_hal_ble_scan_read(S.ble_rx, BLE_RX);
        for (int i = 0; i < n; i++) {
            const aos_ble_adv_t *a = &S.ble_rx[i];
            sc_feed_ble(&S.tab, a->addr, a->addr_type, a->data, a->len, a->rssi, a->t_ms);
        }
    }
}

static void feed_wifi(void)
{
    for (int k = 0, n = WIFI_RX; k < ROUNDS && n == WIFI_RX; k++) {
        n = aos_hal_wifi_sniff_read(S.frm, WIFI_RX);
        for (int i = 0; i < n; i++) {
            const aos_wifi_frame_t *f = &S.frm[i];
            sc_feed_wifi(&S.tab, f->subtype, f->sa, f->body, f->len, f->rssi, f->channel, f->t_ms);
        }
    }
}

static void feed_stations(void)
{
    for (int k = 0, n = STA_RX; k < ROUNDS && n == STA_RX; k++) {
        n = aos_hal_wifi_sniff_stations(S.sta, STA_RX);
        for (int i = 0; i < n; i++) {
            const aos_wifi_station_t *s = &S.sta[i];
            sc_feed_station(&S.tab, s->sta, s->bssid, s->rssi, s->channel, s->up_frames, s->up_bytes,
                            s->down_bytes, s->t_ms);
        }
    }
}

static void engine_tick(void)
{
    if (!S.running) return;
    uint32_t dt = now_ms() - S.phase_ms;
    switch (S.phase) {
    case P_LAN: {
        int n = aos_hal_lan_browse_result(S.lan, LAN_RX);
        for (int i = 0; i < n; i++) {
            sc_feed_lan(&S.tab, S.lan[i].service, S.lan[i].instance, S.lan[i].host, S.lan[i].ip, now_ms());
        }
        if (n >= 0 || dt > LAN_MS) phase_next();
        break;
    }
    case P_BLE:
        feed_ble();
        if (dt > BLE_MS) {
            /* Alone, it keeps listening; else the next one has its turn. */
            if (S.mask & (SC_CAT_WIFI | SC_CAT_HOME)) phase_next();
            else S.phase_ms = now_ms();
        }
        break;
    case P_WIFI:
        feed_wifi();
        feed_stations();
        if (dt > WIFI_MS || !aos_hal_wifi_sniff_running()) {
            if (!(S.mask & (SC_CAT_BT | SC_CAT_TRACKER | SC_CAT_HOME)) && aos_hal_wifi_sniff_running()) {
                S.phase_ms = now_ms();
            } else {
                phase_next();
            }
        }
        break;
    default:
        /* Nothing could start (Bluetooth off, radio taken): try again later. */
        if (dt > 2000) {
            S.phase_ms = now_ms();
            phase_next();
        }
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* Texts                                                                       */
/* -------------------------------------------------------------------------- */

static const char *title_of(const sc_dev_t *d) { return d->name[0] ? d->name : _(d->type); }

/* The detail line translated: an access point's may start with a word of ours. */
static const char *detail_of(const sc_dev_t *d)
{
    static char t[64];
    static const char *const WORD[] = { N_("Abierta"), N_("Protegida") };
    for (int i = 0; d->src == SC_SRC_AP && i < 2; i++) {
        size_t n = strlen(WORD[i]);
        if (strncmp(d->detail, WORD[i], n)) continue;
        snprintf(t, sizeof t, "%s%s", _(WORD[i]), d->detail + n);
        return t;
    }
    return d->detail[0] ? _(d->detail) : "";
}

/* "name", or the end of its address when the name was not heard. */
static void network_text(char *out, size_t n, const sc_dev_t *d)
{
    const sc_dev_t *ap = sc_network(&S.tab, d);
    if (ap && ap->name[0]) snprintf(out, n, "%s", ap->name);
    else snprintf(out, n, "%02X:%02X:%02X", d->bssid[3], d->bssid[4], d->bssid[5]);
}

static void bytes_text(char *out, size_t n, uint32_t b)
{
    if (b < 1024) snprintf(out, n, "%u B", (unsigned)b);
    else if (b < 1024 * 1024) snprintf(out, n, "%u KB", (unsigned)(b / 1024));
    else snprintf(out, n, "%u.%u MB", (unsigned)(b >> 20), (unsigned)((b >> 10 & 1023) * 10 >> 10));
}

static void age_text(char *out, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s < 2) snprintf(out, n, "%s", _("ahora"));
    else if (s < 60) snprintf(out, n, "%u s", (unsigned)s);
    else snprintf(out, n, "%u min", (unsigned)(s / 60));
}

static lv_color_t rssi_color(int rssi)
{
    return rssi >= -60 ? AOS_C_GREEN : rssi >= -75 ? AOS_C_YELLOW : rssi >= -88 ? AOS_C_ORANGE : AOS_C_RED;
}

static const char *tracker_text(int t)
{
    if (t == SC_TRK_SEPARATED) return _("dice estar lejos de su dueño");
    if (t == SC_TRK_NEAR_OWNER) return _("dice estar cerca de su dueño");
    return _("no dice si está con su dueño");
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}

static sc_dev_t *selected(void)
{
    for (int i = 0; i < S.tab.n; i++) {
        if (sc_is(&S.tab.dev[i], S.sel_src, S.sel_type, S.sel_addr)) return &S.tab.dev[i];
    }
    return NULL;
}

/* -------------------------------------------------------------------------- */
/* The list page                                                               */
/* -------------------------------------------------------------------------- */

static void row_cb(lv_event_t *e)
{
    const row_t *r = &S.row[(intptr_t)lv_event_get_user_data(e)];
    /* By identity, not by table index: a full table reuses its slots. */
    S.sel_src = r->src;
    S.sel_type = r->addr_type;
    memcpy(S.sel_addr, r->addr, 6);
    if (selected()) ui_go(PAGE_DETAIL);
}

static void row_make(int k)
{
    row_t *r = &S.row[k];
    r->box = ui_box(S.list, 0, k * (ROW_H + 4), SCR_W - 2 * SIDE, ROW_H);
    lv_obj_add_flag(r->box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(r->box, 12, 0);
    lv_obj_set_style_bg_color(r->box, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(r->box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r->box, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_add_event_cb(r->box, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    r->name = ui_label(r->box, "", aos_font_body, AOS_C_TEXT);
    lv_obj_set_pos(r->name, 10, 5);
    lv_obj_set_size(r->name, SCR_W - 2 * SIDE - 70, lv_font_get_line_height(aos_font_body));
    lv_label_set_long_mode(r->name, LV_LABEL_LONG_MODE_DOTS);
    r->sub = ui_label(r->box, "", &aos_montserrat_14, AOS_C_DIM);
    lv_obj_set_pos(r->sub, 10, 33);
    lv_obj_set_size(r->sub, SCR_W - 2 * SIDE - 70, lv_font_get_line_height(&aos_montserrat_14));
    lv_label_set_long_mode(r->sub, LV_LABEL_LONG_MODE_DOTS);
    r->rssi = ui_label(r->box, "", aos_font_body, AOS_C_DIM);
    lv_obj_align(r->rssi, LV_ALIGN_RIGHT_MID, -10, 0);
}

/* Under a finger, or while they slide, the rows stay as they are: what is
 * opened is what was pressed. */
static bool list_touched(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
        if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return true;
    }
    return lv_obj_is_scrolling(S.list);
}

static void list_refresh(bool asked)
{
    if (!S.list || (!asked && list_touched())) return;
    int k = 0, matching = 0;
    uint32_t now = now_ms();
    if (now - S.sort_ms >= SORT_MS || !S.norder) {
        S.sort_ms = now;
        sc_sort(&S.tab, S.order, &S.norder, now);
    }
    for (int j = 0; j < S.norder; j++) {
        int i = S.order[j];
        const sc_dev_t *d = &S.tab.dev[i];
        if (!(d->cats & S.mask)) continue;
        matching++;
        if (k >= ROWS) continue;
        if (k >= S.nrows) {
            row_make(k);
            S.nrows = k + 1;
        }
        row_t *r = &S.row[k++];
        r->src = d->src;
        r->addr_type = d->addr_type;
        memcpy(r->addr, d->addr, 6);
        lv_obj_remove_flag(r->box, LV_OBJ_FLAG_HIDDEN);
        char name[64], sub[112];
        snprintf(name, sizeof name, "%s", title_of(d));
        if (d->linked) {
            char net[33], sent[16];
            network_text(net, sizeof net, d);
            bytes_text(sent, sizeof sent, d->up_bytes);
            /* The network goes last: a long name is what gets cut. */
            snprintf(name, sizeof name, "%s %02X:%02X", title_of(d), d->addr[4], d->addr[5]);
            snprintf(sub, sizeof sub, LV_SYMBOL_UP " %s \xC2\xB7 " LV_SYMBOL_WIFI " %s", sent, net);
        } else {
            snprintf(sub, sizeof sub, "%s%s%s%s", d->tracker == SC_TRK_SEPARATED ? LV_SYMBOL_WARNING " " : "",
                     d->name[0] ? _(d->type) : "", d->name[0] && d->detail[0] ? " \xC2\xB7 " : "", detail_of(d));
        }
        if (!sub[0] && d->src != SC_SRC_LAN) {          /* tell the nameless apart */
            snprintf(sub, sizeof sub, "%02X:%02X:%02X", d->addr[3], d->addr[4], d->addr[5]);
        }
        set_text(r->name, name);
        set_text(r->sub, sub);
        /* The number shown is the one the list is ranked by, so that it reads
         * in order; the card has the last packet's. */
        int level = d->level ? d->level : d->rssi;
        char v[8];
        if (d->src == SC_SRC_LAN) snprintf(v, sizeof v, "LAN");
        else snprintf(v, sizeof v, "%d", level);
        set_text(r->rssi, v);
        bool gone = d->src != SC_SRC_LAN && now - d->last_ms > SC_QUIET_MS;
        lv_obj_set_style_text_color(r->rssi, d->src == SC_SRC_LAN || gone ? AOS_C_DIM : rssi_color(level), 0);
        lv_obj_set_style_text_color(r->name, gone ? AOS_C_DIM : AOS_C_TEXT, 0);
    }
    for (int i = k; i < S.nrows; i++) lv_obj_add_flag(S.row[i].box, LV_OBJ_FLAG_HIDDEN);

    char t[96];
    const char *what = !S.running ? _("Detenido")
                     : S.phase == P_BLE ? _("Escuchando Bluetooth")
                     : S.phase == P_WIFI ? _("Escuchando Wi-Fi")
                     : S.phase == P_LAN ? _("Preguntando a la red")
                     : _("Esperando la radio");
    snprintf(t, sizeof t, "%s \xC2\xB7 %d", what, matching);
    set_text(S.status, t);

    bool want_bt = (S.mask & (SC_CAT_BT | SC_CAT_TRACKER)) && !aos_hal_bt_enabled();
    if (want_bt) lv_obj_remove_flag(S.bt_btn, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(S.bt_btn, LV_OBJ_FLAG_HIDDEN);
}

static void chips_paint(void)
{
    for (int i = 0; i < 4; i++) {
        ui_button_color(S.chip[i], S.mask & CHIP_CAT[i] ? lv_color_hex(0x1D4ED8) : AOS_C_CARD);
    }
    ui_button_text(S.start, S.running ? _("Parar") : _("Buscar"));
    ui_button_color(S.start, S.running ? lv_color_hex(0x9F1239) : lv_color_hex(0x0F766E));
}

static void chip_cb(lv_event_t *e)
{
    int cat = CHIP_CAT[(intptr_t)lv_event_get_user_data(e)];
    if (!(S.mask ^ cat)) return;                /* one always stays */
    S.mask ^= cat;
    ui_pref_set("mask", S.mask);
    engine_restart();
    chips_paint();
    list_refresh(true);
}

static void start_cb(lv_event_t *e)
{
    (void)e;
    S.running = !S.running;
    engine_restart();
    chips_paint();
    list_refresh(true);
}

static void bt_cb(lv_event_t *e)
{
    (void)e;
    aos_hal_bt_enable(true);                    /* the user's own switch */
    engine_restart();
    list_refresh(true);
}

static void forget_objects(void)
{
    S.list = S.status = S.start = S.bt_btn = NULL;
    S.info = S.big = S.heat = S.bar = S.trend = S.age = S.sound_btn = NULL;
    S.nrows = 0;
}

void scan_build(lv_obj_t *page)
{
    forget_objects();
    static const char *const CHIP[4] = { "BLE", N_("Rastreo"), "Wi-Fi", N_("Casa") };
    for (int i = 0; i < 4; i++) {
        S.chip[i] = ui_button(page, SIDE + i * 86, ROW_TOP + 4, 82, 46, _(CHIP[i]), AOS_C_CARD, chip_cb,
                              (void *)(intptr_t)i);
    }
    S.status = ui_label(page, "", &aos_montserrat_14, AOS_C_DIM);
    lv_obj_set_width(S.status, 204);
    lv_label_set_long_mode(S.status, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(S.status, SIDE + 8, 94);

    /* Down to the edge of the glass; the padding lets the last row be slid up
     * to where a finger reaches. */
    S.list = ui_box(page, SIDE, 134, SCR_W - 2 * SIDE, SCR_H - 134);
    lv_obj_set_style_pad_bottom(S.list, SCR_H - ROW_BOTTOM + 6, 0);
    lv_obj_add_flag(S.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(S.list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(S.list, LV_DIR_VER);

    S.start = ui_button(page, SCR_W - SIDE - 122, 80, 122, 46, "", AOS_C_CARD2, start_cb, NULL);
    S.bt_btn = ui_button(page, SIDE + 30, 348, SCR_W - 2 * SIDE - 60, 52, _("Encender Bluetooth"),
                         lv_color_hex(0x1D4ED8), bt_cb, NULL);
    chips_paint();
    list_refresh(true);
}

/* -------------------------------------------------------------------------- */
/* The detail page                                                             */
/* -------------------------------------------------------------------------- */

static void detail_refresh(void)
{
    if (!S.info) return;
    const sc_dev_t *d = selected();
    if (!d) return;
    char t[480], age[24];
    int n = 0;
#define LINE(...) do { if (n < (int)sizeof t) n += snprintf(t + n, sizeof t - n, __VA_ARGS__); } while (0)
    LINE("%s: %s\n", _("Tipo"), _(d->type));
    if (d->src != SC_SRC_LAN) {
        LINE("%02X:%02X:%02X:%02X:%02X:%02X\n", d->addr[0], d->addr[1], d->addr[2], d->addr[3],
             d->addr[4], d->addr[5]);
    }
    if (d->src == SC_SRC_BLE) {
        LINE("%s: %s\n", _("Dirección"), _(bl_addr_kind_name(bl_addr_kind(d->addr, d->addr_type))));
    }
    if (d->linked) {
        char net[33], up[16], down[16];
        network_text(net, sizeof net, d);
        bytes_text(up, sizeof up, d->up_bytes);
        bytes_text(down, sizeof down, d->down_bytes);
        LINE("%s: %s\n", _("Red"), net);
        LINE("%s: %s\n", _("Enviado (oído)"), up);
        LINE("%s: %s\n", _("Recibido (oído)"), down);
    }
    if (d->channel) LINE("%s: %d\n", _("Canal Wi-Fi"), d->channel);
    if (d->detail[0]) LINE("%s\n", detail_of(d));
    if (d->tracker) LINE("%s: %s\n", _("Rastreador"), tracker_text(d->tracker));
    if (d->hint) LINE("%s\n", _("Casa: solo una pista (nombre de red o ESP-NOW)"));
    if (d->src != SC_SRC_LAN) {
        LINE("%s: %d dBm\n", _("Señal"), d->rssi);
        age_text(age, sizeof age, now_ms() - d->last_ms);
        LINE("%s: %s \xC2\xB7 %u %s\n", _("Visto"), age, (unsigned)d->hits, _("veces"));
    }
#undef LINE
    set_text(S.info, t);
}

static void find_cb(lv_event_t *e) { (void)e; ui_go(PAGE_FIND); }
static void back_cb(lv_event_t *e) { (void)e; ui_go(scan_back(ui_page())); }

static void page_title(lv_obj_t *page, const char *text)
{
    ui_button(page, SIDE + 6, ROW_TOP + 4, 52, 44, LV_SYMBOL_LEFT, AOS_C_CARD2, back_cb, NULL);
    lv_obj_t *h = ui_label(page, text, aos_font_body, AOS_C_TEXT);
    lv_obj_set_pos(h, SIDE + 68, ROW_TOP + 15);
    lv_obj_set_size(h, SCR_W - SIDE * 2 - 68, lv_font_get_line_height(aos_font_body));
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_DOTS);
}

void scan_detail_build(lv_obj_t *page)
{
    forget_objects();
    const sc_dev_t *d = selected();
    page_title(page, d ? title_of(d) : "");
    if (!d) return;
    lv_obj_t *box = ui_box(page, SIDE, 86, SCR_W - 2 * SIDE, 268);
    lv_obj_add_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    S.info = ui_label(box, "", aos_font_small, AOS_C_TEXT);
    lv_obj_set_width(S.info, SCR_W - 2 * SIDE);
    lv_label_set_long_mode(S.info, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_line_space(S.info, 6, 0);
    if (d->src != SC_SRC_LAN) {
        ui_button(page, SIDE + 40, BOTTOM_BTN_Y, SCR_W - 2 * SIDE - 80, BOTTOM_BTN_H, _("Localizar"),
                  lv_color_hex(0x0F766E), find_cb, NULL);
    }
    detail_refresh();
}

/* -------------------------------------------------------------------------- */
/* Hot or cold                                                                 */
/* -------------------------------------------------------------------------- */

static void sound_cb(lv_event_t *e)
{
    (void)e;
    S.sound = !S.sound;
    ui_pref_set("sound", S.sound);
    ui_button_text(S.sound_btn, S.sound ? _("Sonido: sí") : _("Sonido: no"));
}

/* Listens to the chosen one only: the list's turns stop meanwhile. */
static void find_start(void)
{
    phase_leave();
    S.retry_ms = now_ms();
    const sc_dev_t *d = selected();
    if (!d) return;
    if (d->src == SC_SRC_BLE) {
        if (aos_hal_ble_scan_start(true, 100)) S.phase = P_BLE;
    } else if (d->src == SC_SRC_STA ? aos_hal_wifi_sniff_start_clients() : aos_hal_wifi_sniff_start()) {
        const sc_dev_t *ap = sc_network(&S.tab, d);
        aos_hal_wifi_sniff_channel(ap && ap->channel ? ap->channel : d->channel);
        S.phase = P_WIFI;
    }
}

static void find_sample(int rssi, uint32_t t_ms)
{
    if (S.has && (int32_t)(t_ms - S.heard_ms) < 0) return;      /* older than the last one */
    if (!S.has) S.smooth = S.before = rssi;
    S.smooth += (rssi - S.smooth) * 0.35f;
    S.has = true;
    S.heard_ms = t_ms;
}

static void find_tick(void)
{
    const sc_dev_t *d = selected();
    if (!d) return;
    /* The radio was taken, or Bluetooth is off: asked for again. */
    bool listening = S.phase == P_BLE ? aos_hal_ble_scanning()
                   : S.phase == P_WIFI && aos_hal_wifi_sniff_running();
    if (!listening && now_ms() - S.retry_ms > 2000) find_start();
    if (S.phase == P_BLE) {
        for (int k = 0, n = BLE_RX; k < ROUNDS && n == BLE_RX; k++) {
            n = aos_hal_ble_scan_read(S.ble_rx, BLE_RX);
            for (int i = 0; i < n; i++) {
                const aos_ble_adv_t *a = &S.ble_rx[i];
                if (sc_is(d, SC_SRC_BLE, a->addr_type, a->addr)) find_sample(a->rssi, a->t_ms);
            }
        }
    } else if (S.phase == P_WIFI) {
        for (int k = 0, n = WIFI_RX; k < ROUNDS && n == WIFI_RX; k++) {
            n = aos_hal_wifi_sniff_read(S.frm, WIFI_RX);
            for (int i = 0; i < n; i++) {
                if (!memcmp(S.frm[i].sa, S.sel_addr, 6)) find_sample(S.frm[i].rssi, S.frm[i].t_ms);
            }
        }
        for (int k = 0, n = STA_RX; k < ROUNDS && n == STA_RX; k++) {
            n = aos_hal_wifi_sniff_stations(S.sta, STA_RX);
            for (int i = 0; i < n; i++) {
                if (!S.sta[i].up_frames || memcmp(S.sta[i].sta, S.sel_addr, 6)) continue;
                find_sample(S.sta[i].rssi, S.sta[i].t_ms);
                S.data_ms = S.sta[i].t_ms;
                aos_hal_wifi_sniff_channel(S.sta[i].channel);
            }
        }
    }

    uint32_t now = now_ms(), quiet = now - S.heard_ms;
    /* It may have moved to another network: walk the channels until it sends
     * data again. A probe does not count, it makes them on every channel. */
    if (S.phase == P_WIFI && d->src == SC_SRC_STA && now - S.data_ms > LOST_MS) aos_hal_wifi_sniff_channel(0);
    float heat = (S.smooth + 95) / 60.0f;
    heat = heat < 0 ? 0 : heat > 1 ? 1 : heat;

    if (S.sound && S.has && quiet < 3000 && now - S.beep_ms >= (uint32_t)(900 - heat * 800)) {
        S.beep_ms = now;
        aos_hal_beep(400 + (int)(heat * 1500), 30);
    }
    if (now - S.ui_ms < 200) return;
    S.ui_ms = now;

    char t[48];
    bool live = S.has && quiet < 10000;
    if (live) snprintf(t, sizeof t, "%d", (int)(S.smooth - 0.5f));
    else snprintf(t, sizeof t, "--");
    set_text(S.big, t);
    lv_obj_set_style_text_color(S.big, live ? rssi_color((int)S.smooth) : AOS_C_DIM, 0);

    /* A start takes a moment: only what lasts is worth a word. */
    if (listening) S.listen_ms = now;
    const char *word = now - S.listen_ms > 2000 ? _("Esperando la radio") : !live ? _("Sin señal")
                     : heat < 0.15f ? _("Frío") : heat < 0.35f ? _("Fresco")
                     : heat < 0.55f ? _("Tibio") : heat < 0.75f ? _("Caliente") : _("Quema");
    set_text(S.heat, word);
    int w = live ? (int)(heat * (SCR_W - 80)) : 0;
    lv_obj_set_width(S.bar, w < 6 ? 6 : w);
    lv_obj_set_style_bg_color(S.bar, live ? rssi_color((int)S.smooth) : AOS_C_DIM, 0);

    if (now - S.trend_ms >= 1500) {
        float diff = S.smooth - S.before;
        if (!live) t[0] = 0;
        else if (diff > 2.5f) snprintf(t, sizeof t, "%s " LV_SYMBOL_UP, _("Más fuerte"));
        else if (diff < -2.5f) snprintf(t, sizeof t, "%s " LV_SYMBOL_DOWN, _("Más débil"));
        else snprintf(t, sizeof t, "%s", _("Igual"));
        set_text(S.trend, t);
        S.before = S.smooth;
        S.trend_ms = now;
    }
    if (S.has) {
        char age[24];
        age_text(age, sizeof age, quiet);
        snprintf(t, sizeof t, "%s: %s", _("Oído"), age);
        set_text(S.age, t);
    }
}

static lv_obj_t *centred(lv_obj_t *page, int y, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = ui_label(page, "", f, c);
    lv_obj_set_width(l, SCR_W);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, 0, y);
    return l;
}

void scan_find_build(lv_obj_t *page)
{
    forget_objects();
    const sc_dev_t *d = selected();
    page_title(page, d ? title_of(d) : "");
    S.big = centred(page, 112, aos_font_huge, AOS_C_TEXT);
    lv_label_set_text(centred(page, 170, &aos_montserrat_14, AOS_C_DIM), "dBm");
    S.heat = centred(page, 204, aos_font_title, AOS_C_TEXT);
    S.bar = ui_box(page, 40, 258, 6, 18);
    lv_obj_set_style_radius(S.bar, 9, 0);
    lv_obj_set_style_bg_opa(S.bar, LV_OPA_COVER, 0);
    S.trend = centred(page, 298, aos_font_body, AOS_C_TEXT);
    S.age = centred(page, 334, &aos_montserrat_14, AOS_C_DIM);
    S.sound_btn = ui_button(page, SIDE + 60, BOTTOM_BTN_Y, SCR_W - 2 * SIDE - 120, BOTTOM_BTN_H,
                            S.sound ? _("Sonido: sí") : _("Sonido: no"), AOS_C_CARD2, sound_cb, NULL);
    S.has = false;
    S.heard_ms = S.data_ms = S.trend_ms = S.listen_ms = now_ms();
    S.ui_ms = 0;
    find_start();
}

/* -------------------------------------------------------------------------- */
/* The tool                                                                    */
/* -------------------------------------------------------------------------- */

void scan_tick(page_t page)
{
    if (page == PAGE_FIND) {
        find_tick();
        return;
    }
    engine_tick();
    uint32_t now = now_ms();
    if (now - S.ui_ms >= 500) {
        S.ui_ms = now;
        if (page == PAGE_SCAN) list_refresh(false);
        if (page == PAGE_DETAIL) detail_refresh();
    }
}

page_t scan_back(page_t page)
{
    if (page == PAGE_FIND) {
        engine_restart();                       /* the list's turns again */
        return PAGE_DETAIL;
    }
    return page == PAGE_DETAIL ? PAGE_SCAN : PAGE_HOME;
}

void scan_leave(void)
{
    S.running = false;
    phase_leave();
    forget_objects();
}

void scan_hidden(bool hidden)
{
    S.hidden = hidden;
    if (hidden) {
        phase_leave();
    } else if (ui_page() == PAGE_FIND) {
        find_start();
    } else {
        engine_restart();
    }
}

bool scan_init(void)
{
    memset(&S, 0, sizeof S);
    S.mem = ui_psram(CAP * sizeof *S.mem);
    S.ble_rx = ui_psram(BLE_RX * sizeof *S.ble_rx);
    S.frm = ui_psram(WIFI_RX * sizeof *S.frm);
    S.lan = ui_psram(LAN_RX * sizeof *S.lan);
    S.sta = ui_psram(STA_RX * sizeof *S.sta);
    if (!S.mem || !S.ble_rx || !S.frm || !S.lan || !S.sta) {
        scan_free();
        return false;
    }
    sc_init(&S.tab, S.mem, CAP);
    S.mask = ui_pref("mask", SC_CAT_ALL) & SC_CAT_ALL;
    if (!S.mask) S.mask = SC_CAT_ALL;
    S.sound = ui_pref("sound", 0);
    return true;
}

void scan_free(void)
{
    free(S.mem);
    free(S.ble_rx);
    free(S.frm);
    free(S.lan);
    free(S.sta);
    S.mem = NULL;
    S.ble_rx = NULL;
    S.frm = NULL;
    S.lan = NULL;
    S.sta = NULL;
    S.tab.n = 0;
}
