/*
 * SDR - from adverts, management frames and mDNS answers to a list of things
 * (classify.h).
 *
 * Where the rules come from: the public specifications (Bluetooth Assigned
 * Numbers and Mesh Protocol, IEEE 802.11, Matter's BLE advertisement, Google's
 * Find Hub Network accessory specification, Espressif's ESP-NOW frame format)
 * and, for the trackers' states, what AirGuard documents
 * (https://github.com/seemoo-lab/AirGuard, Apache-2.0; no code of it is here).
 * A stranger's packet can claim anything: a label is what it says it is.
 */
#include "classify.h"

#include <stdio.h>
#include <string.h>

#define EMA 0.35f

/* -------------------------------------------------------------------------- */
/* The table                                                                   */
/* -------------------------------------------------------------------------- */

void sc_init(sc_table_t *t, sc_dev_t *mem, int cap)
{
    memset(t, 0, sizeof *t);
    t->dev = mem;
    t->cap = cap;
}

void sc_clear(sc_table_t *t)
{
    t->n = 0;
    t->dropped = 0;
    t->gen++;
}

bool sc_is(const sc_dev_t *d, int src, int addr_type, const uint8_t addr[6])
{
    return d->src == src && d->addr_type == addr_type && !memcmp(d->addr, addr, 6);
}

static sc_dev_t *lookup(sc_table_t *t, int src, int addr_type, const uint8_t addr[6])
{
    for (int i = 0; i < t->n; i++) {
        if (sc_is(&t->dev[i], src, addr_type, addr)) return &t->dev[i];
    }
    return NULL;
}

/* The record of this address, a new one if needed: when the table is full the
 * one not heard for longest makes room. */
static sc_dev_t *record(sc_table_t *t, int src, int addr_type, const uint8_t addr[6], uint32_t now)
{
    sc_dev_t *d = lookup(t, src, addr_type, addr);
    if (d) return d;
    if (t->cap <= 0) return NULL;
    if (t->n < t->cap) {
        d = &t->dev[t->n++];
    } else {
        d = &t->dev[0];
        for (int i = 1; i < t->n; i++) {
            /* signed: a summary may be a little older than a record */
            if ((int32_t)(now - t->dev[i].last_ms) > (int32_t)(now - d->last_ms)) d = &t->dev[i];
        }
        t->dropped++;
    }
    memset(d, 0, sizeof *d);
    d->src = src;
    d->addr_type = addr_type;
    memcpy(d->addr, addr, 6);
    d->first_ms = now;
    d->type = N_("Desconocido");
    t->gen++;
    return d;
}

static void heard(sc_dev_t *d, int rssi, uint32_t now)
{
    if (d->hits && (int32_t)(now - d->last_ms) < 0) {   /* older than what is known */
        d->hits++;
        return;
    }
    d->rssi = rssi;
    d->rssi_avg = d->hits && d->src != SC_SRC_LAN ? d->rssi_avg + (rssi - d->rssi_avg) * EMA : rssi;
    d->last_ms = now;
    d->hits++;
}

/* Smaller is higher in the list. */
static int sort_key(const sc_dev_t *d, uint32_t now)
{
    int rank = d->src == SC_SRC_LAN ? 2 : (uint32_t)(now - d->last_ms) > SC_QUIET_MS ? 1 : 0;
    return rank * 1000 - d->level;
}

void sc_sort(sc_table_t *t, uint16_t *order, int *n, uint32_t now_ms)
{
    while (*n < t->n) {
        order[*n] = *n;
        (*n)++;
    }
    for (int i = 0; i < t->n; i++) {
        sc_dev_t *d = &t->dev[i];
        float moved = d->rssi_avg - d->level;
        if (!d->level || moved >= SC_SORT_STEP || moved <= -SC_SORT_STEP) {
            d->level = (int8_t)(d->rssi_avg - 0.5f);
        }
    }
    /* Insertion sort: stable, and the list is almost in order already. */
    for (int i = 1; i < *n; i++) {
        uint16_t x = order[i];
        int key = sort_key(&t->dev[x], now_ms), j = i;
        for (; j > 0 && sort_key(&t->dev[order[j - 1]], now_ms) > key; j--) order[j] = order[j - 1];
        order[j] = x;
    }
}

/* A name from the air: whole UTF-8 characters, no control bytes, and only
 * what the watch's font can draw (ASCII and Latin-1); typographic quotes and
 * dashes, which phones put in names, become plain ones. */
static void copy_name(char *out, size_t size, const uint8_t *s, int len)
{
    int n = 0;
    for (int i = 0; i < len && n + 4 < (int)size; ) {
        uint8_t c = s[i];
        int want = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        bool ok = want && i + want <= len && c >= 0x20 && c != 0x7F;
        for (int k = 1; ok && k < want; k++) ok = (s[i + k] & 0xC0) == 0x80;
        if (!ok) {
            if (c) out[n++] = '?';
            i++;
            continue;
        }
        if (want == 1 || c == 0xC3 || (c == 0xC2 && s[i + 1] >= 0xA0)) {
            memcpy(out + n, s + i, want);
            n += want;
        } else {
            uint32_t u = c & (0xFF >> (want + 1));
            for (int k = 1; k < want; k++) u = u << 6 | (s[i + k] & 0x3F);
            out[n++] = u == 0x2018 || u == 0x2019 ? '\'' : u == 0x201C || u == 0x201D ? '"'
                     : u == 0x2013 || u == 0x2014 ? '-' : '?';
        }
        i += want;
    }
    out[n] = 0;
}

/* -------------------------------------------------------------------------- */
/* Bluetooth LE                                                                */
/* -------------------------------------------------------------------------- */

static const bl_sd_t *service_data(const bl_ad_t *ad, uint16_t uuid)
{
    for (int i = 0; i < ad->nsd && i < BL_MAX_SD; i++) {
        if (ad->sd[i].uuid == uuid && ad->sd[i].uuid_len == 2) return &ad->sd[i];
    }
    return NULL;
}

static bool has_service(const bl_ad_t *ad, uint16_t uuid)
{
    for (int i = 0; i < ad->n16 && i < BL_MAX_U16; i++) {
        if (ad->u16[i] == uuid) return true;
    }
    return service_data(ad, uuid) != NULL;
}

/* A whole AD structure of one of the types Bluetooth Mesh uses: bl_ad_t does
 * not keep them, so the raw packet is walked. The least each one holds is from
 * the Mesh Protocol specification. */
static bool mesh_ad(const uint8_t *data, int len)
{
    for (int i = 0; i + 1 < len && data[i] && i + 1 + data[i] <= len; i += data[i] + 1) {
        int type = data[i + 1], n = data[i] - 1;
        if ((type == 0x29 && n >= 6) ||         /* PB-ADV: link, transaction, PDU */
            (type == 0x2A && n >= 14) ||        /* message: a network PDU */
            (type == 0x2B && n >= 19)) {        /* beacon: type, UUID, OOB */
            return true;
        }
    }
    return false;
}

/* What Apple's messages add to apps/ble's labels: the Find My state and
 * whether there is a HomeKit one. */
static void apple(const bl_ad_t *ad, int *tracker, const char **what, bool *homekit)
{
    for (int m = 0; m < ad->nmfg && m < BL_MAX_MFG; m++) {
        if (ad->mfg[m].company != 0x004C) continue;
        const uint8_t *p = ad->mfg[m].data;
        int len = ad->mfg[m].len;
        for (int i = 0; i + 2 <= len; ) {
            int type = p[i], n = p[i + 1];
            if (type == 0x06) n &= 0x1F;        /* HomeKit: 3 bits of it are a subtype */
            if (i + 2 + n > len) break;         /* cut, or made up */
            if (type == 0x06 && n >= 13) *homekit = true;
            /* Find My: 25 bytes with the key when away from its owner, 2 when
             * near. Status byte, bits 4-5: what it is (3 = AirPods). */
            int kind = n ? (p[i + 2] >> 4) & 3 : 0;
            if (type == 0x12 && (n == 0x19 || n == 0x02) && kind != 3) {
                *what = kind == 1 ? "AirTag" : "Find My";
                *tracker = n == 0x19 ? SC_TRK_SEPARATED : SC_TRK_NEAR_OWNER;
            }
            i += 2 + n;
        }
    }
}

sc_dev_t *sc_feed_ble(sc_table_t *t, const uint8_t addr[6], uint8_t addr_type,
                      const uint8_t *data, int len, int rssi, uint32_t now_ms)
{
    sc_dev_t *d = record(t, SC_SRC_BLE, addr_type, addr, now_ms);
    if (!d) return NULL;
    heard(d, rssi, now_ms);
    bl_ad_merge(&d->ad, data, len);
    const bl_ad_t *ad = &d->ad;

    const char *label = NULL;
    bl_class_t cls = bl_classify(ad, &label);
    uint8_t cats = d->cats | SC_CAT_BT;
    int tracker = SC_TRK_NONE;
    bool homekit = false;
    const char *special = NULL;

    apple(ad, &tracker, &special, &homekit);
    const bl_sd_t *sd;
    if (tracker != SC_TRK_NONE) {
        cats |= SC_CAT_TRACKER;                 /* named by apple(), its state apart */
    } else if (has_service(ad, 0xFD5A)) {
        tracker = SC_TRK_UNKNOWN;
        special = "SmartTag";
    } else if (has_service(ad, 0xFEED) || has_service(ad, 0xFEEC)) {
        tracker = SC_TRK_UNKNOWN;
        special = "Tile";
    } else if (has_service(ad, 0xFE33)) {
        tracker = SC_TRK_UNKNOWN;
        special = "Chipolo";
    } else if ((sd = service_data(ad, 0xFEAA)) && sd->len >= 21 && (sd->data[0] == 0x40 || sd->data[0] == 0x41)) {
        /* frame type and an ephemeral identifier of 20 bytes or more */
        tracker = sd->data[0] == 0x41 ? SC_TRK_SEPARATED : SC_TRK_NEAR_OWNER;
        special = "Google Find My";
    }
    if (tracker != SC_TRK_NONE) {
        cats |= SC_CAT_TRACKER;
        d->tracker = tracker;
    } else if (cls == BL_CLS_TRACKER) {         /* on its header alone: not enough here */
        cls = BL_CLS_UNKNOWN;
        label = NULL;
    }

    bl_sensor_t sen;
    memset(&sen, 0, sizeof sen);
    if (has_service(ad, 0xFFF6)) {
        cats |= SC_CAT_HOME;
        special = N_("Matter (modo de emparejamiento)");
    } else if (has_service(ad, 0x1827) || has_service(ad, 0x1828) || mesh_ad(data, len)) {
        cats |= SC_CAT_HOME;
        special = "Bluetooth Mesh";
    } else if (homekit) {
        cats |= SC_CAT_HOME;
        if (!special) special = N_("Accesorio HomeKit");
    } else if (has_service(ad, 0xFD50) || has_service(ad, 0xA201)) {
        cats |= SC_CAT_HOME;
        if (!special) special = "Tuya";
    } else if (cls == BL_CLS_LIGHT || !strncmp(ad->name, "Shelly", 6)) {
        cats |= SC_CAT_HOME;
        if (!strncmp(ad->name, "Shelly", 6)) special = "Shelly";
    }
    if (bl_sensor_decode(ad, d->addr, &sen)) {
        cats |= SC_CAT_HOME;
    }
    d->cats = cats;

    if (special) d->type = special;
    else if (label) d->type = label;
    else if (cls != BL_CLS_UNKNOWN) d->type = bl_class_name(cls);
    else if (d->type == NULL || d->hits == 1) d->type = N_("Dispositivo BLE");

    if (ad->name[0]) copy_name(d->name, sizeof d->name, (const uint8_t *)ad->name, (int)strlen(ad->name));

    d->detail[0] = 0;
    if (ad->nmfg) {
        const char *co = bl_company_name(ad->mfg[0].company);
        if (co) snprintf(d->detail, sizeof d->detail, "%s", co);
    }
    return d;
}

/* -------------------------------------------------------------------------- */
/* Wi-Fi                                                                       */
/* -------------------------------------------------------------------------- */

enum { SUB_ASSOC_REQ = 0, SUB_REASSOC_REQ = 2, SUB_PROBE_REQ = 4, SUB_PROBE_RESP = 5, SUB_BEACON = 8,
       SUB_AUTH = 11, SUB_ACTION = 13 };

typedef struct {
    const uint8_t *ssid;
    int ssid_len, channel;
    bool cut;                                   /* the frame ends inside an element */
    bool rsn, psk, sae, eap, owe, wpa, ht, he, p2p;
    char wps_name[33];
} ies_t;

static void parse_rsn(const uint8_t *p, int len, ies_t *o)
{
    o->rsn = true;
    int i = 2 + 4;                              /* version, group cipher */
    if (i + 2 > len) return;
    int pairs = p[i] | p[i + 1] << 8;
    i += 2 + 4 * pairs;
    if (i + 2 > len) return;
    int akms = p[i] | p[i + 1] << 8;
    i += 2;
    for (int k = 0; k < akms && i + 4 <= len; k++, i += 4) {
        if (p[i] != 0x00 || p[i + 1] != 0x0F || p[i + 2] != 0xAC) continue;
        int akm = p[i + 3];
        if (akm == 2 || akm == 4 || akm == 6) o->psk = true;
        else if (akm == 8 || akm == 9) o->sae = true;
        else if (akm == 18) o->owe = true;
        else if (akm == 1 || akm == 3 || akm == 5 || akm == 12) o->eap = true;
    }
}

static void parse_wps(const uint8_t *p, int len, ies_t *o)
{
    for (int i = 0; i + 4 <= len; ) {
        int id = p[i] << 8 | p[i + 1], n = p[i + 2] << 8 | p[i + 3];
        if (i + 4 + n > len) break;
        if (id == 0x1011) copy_name(o->wps_name, sizeof o->wps_name, p + i + 4, n);
        i += 4 + n;
    }
}

static void parse_ies(const uint8_t *p, int len, ies_t *o)
{
    memset(o, 0, sizeof *o);
    for (int i = 0; i + 2 <= len; ) {
        int id = p[i], n = p[i + 1];
        const uint8_t *v = p + i + 2;
        if (i + 2 + n > len) {                  /* the sniffer cuts long beacons */
            o->cut = true;
            break;
        }
        if (id == 0) { o->ssid = v; o->ssid_len = n; }
        else if (id == 3 && n >= 1) o->channel = v[0];
        else if (id == 45) o->ht = true;
        else if (id == 255 && n >= 1 && v[0] == 35) o->he = true;
        else if (id == 48) parse_rsn(v, n, o);
        else if (id == 221 && n >= 4) {
            if (!memcmp(v, "\x00\x50\xF2\x01", 4)) o->wpa = true;
            else if (!memcmp(v, "\x00\x50\xF2\x04", 4)) parse_wps(v + 4, n - 4, o);
            else if (!memcmp(v, "\x50\x6F\x9A\x09", 4)) o->p2p = true;
        }
        i += 2 + n;
    }
}

static const char *security(const ies_t *ie, bool privacy)
{
    if (ie->rsn) {
        if (ie->eap) return "WPA2-EAP";
        if (ie->sae) return ie->psk ? "WPA2/WPA3" : "WPA3";
        if (ie->owe) return "OWE";
        if (ie->psk) return "WPA2";
        return N_("Protegida");                 /* a kind this does not know */
    }
    if (ie->wpa) return "WPA";
    if (!privacy) return N_("Abierta");
    return ie->cut ? N_("Protegida") : "WEP";   /* what says how may be missing */
}

/* Network names that smart home devices give their setup access point. */
static const char *home_ssid(const char *ssid)
{
    static const struct { const char *prefix, *who; } P[] = {
        { "shelly", "Shelly" }, { "sonoff", "Sonoff" }, { "tasmota", "Tasmota" }, { "esphome", "ESPHome" },
        { "smartlife", "Tuya" }, { "tuya", "Tuya" }, { "wled", "WLED" }, { "yeelink", "Yeelight" },
        { "xiaomi.", "Xiaomi" }, { "zhimi", "Xiaomi" }, { "esp_", "Espressif" },
    };
    for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) {
        const char *a = P[i].prefix, *b = ssid;
        while (*a && *b && *a == (*b | (*b >= 'A' && *b <= 'Z' ? 0x20 : 0))) a++, b++;
        if (!*a) return P[i].who;
    }
    return NULL;
}

static void home_hint(sc_dev_t *d, const char *who)
{
    if (!who) return;
    d->cats |= SC_CAT_HOME;
    d->hint = true;
    snprintf(d->detail, sizeof d->detail, "%s?", who);
}

sc_dev_t *sc_feed_wifi(sc_table_t *t, int subtype, const uint8_t sa[6], const uint8_t *body, int len,
                       int rssi, int channel, uint32_t now_ms)
{
    if (sa[0] & 0x01) return NULL;              /* a group address is nobody */

    if (subtype == SUB_BEACON || subtype == SUB_PROBE_RESP) {
        if (len < 12) return NULL;
        sc_dev_t *d = record(t, SC_SRC_AP, 0, sa, now_ms);
        if (!d) return NULL;
        heard(d, rssi, now_ms);
        ies_t ie;
        parse_ies(body + 12, len - 12, &ie);
        bool privacy = body[10] & 0x10;
        d->cats |= SC_CAT_WIFI;
        /* Its own word is better than where it was heard (a beacon carries to
         * the neighbouring channels), as long as it is possible. */
        int off = ie.channel - channel;
        d->channel = ie.channel >= 1 && ie.channel <= 14 && off >= -4 && off <= 4 ? ie.channel : channel;
        d->type = ie.p2p ? "Wi-Fi Direct" : N_("Punto de acceso");
        if (ie.ssid_len && ie.ssid[0]) {
            copy_name(d->name, sizeof d->name, ie.ssid, ie.ssid_len);
        } else if (ie.wps_name[0] && !d->name[0]) {
            snprintf(d->name, sizeof d->name, "%s", ie.wps_name);
        }
        snprintf(d->detail, sizeof d->detail, "%s%s", security(&ie, privacy),
                 ie.he ? " \xC2\xB7 Wi-Fi 6" : ie.ht ? " \xC2\xB7 Wi-Fi 4" : "");
        const char *who = home_ssid(d->name);
        if (who) home_hint(d, who);
        return d;
    }

    /* Vendor action of Espressif, 4 random bytes, and its element of type 4. */
    if (subtype == SUB_ACTION && len >= 14 && body[0] == 127 && !memcmp(body + 1, "\x18\xFE\x34", 3) &&
        body[8] == 221 && !memcmp(body + 10, "\x18\xFE\x34\x04", 4)) {
        sc_dev_t *d = record(t, SC_SRC_STA, 0, sa, now_ms);
        if (!d) return NULL;
        heard(d, rssi, now_ms);
        d->cats |= SC_CAT_WIFI | SC_CAT_HOME;
        d->hint = true;
        d->channel = channel;
        d->type = "ESP-NOW";
        return d;
    }

    /* The rest only says that somebody is there. An access point's own
     * authentication and action frames belong to its record. */
    sc_dev_t *ap = lookup(t, SC_SRC_AP, 0, sa);
    if (ap) {
        heard(ap, rssi, now_ms);
        return ap;
    }
    if (subtype != SUB_PROBE_REQ && subtype != SUB_ASSOC_REQ && subtype != SUB_REASSOC_REQ &&
        subtype != SUB_AUTH) {
        return NULL;
    }
    sc_dev_t *d = record(t, SC_SRC_STA, 0, sa, now_ms);
    if (!d) return NULL;
    heard(d, rssi, now_ms);
    d->cats |= SC_CAT_WIFI;
    /* A linked one probes every channel; its network's is the one to keep. */
    if (!d->linked) d->channel = channel;
    if (strcmp(d->type, "ESP-NOW") && !d->linked) {
        d->type = subtype == SUB_PROBE_REQ ? N_("Buscando Wi-Fi") : N_("Conectándose a Wi-Fi");
    }
    if (sa[0] & 0x02) snprintf(d->detail, sizeof d->detail, "%s", N_("dirección aleatoria"));
    return d;
}

static uint32_t add_sat(uint32_t a, uint32_t b) { return a + b < a ? UINT32_MAX : a + b; }

sc_dev_t *sc_feed_station(sc_table_t *t, const uint8_t sta[6], const uint8_t bssid[6], int rssi,
                          int channel, uint32_t up_frames, uint32_t up_bytes, uint32_t down_bytes,
                          uint32_t now_ms)
{
    if ((sta[0] | bssid[0]) & 0x01) return NULL;
    if (lookup(t, SC_SRC_AP, 0, sta)) return NULL;      /* a repeater is listed as what it is */

    sc_dev_t *d = lookup(t, SC_SRC_STA, 0, sta);
    if (!d) {
        if (!up_frames) return NULL;                    /* only spoken to: it may be gone */
        d = record(t, SC_SRC_STA, 0, sta, now_ms);
        if (!d) return NULL;
    }
    /* Only what it sends itself says which network it is on. */
    if (!up_frames && (!d->linked || memcmp(d->bssid, bssid, 6))) return NULL;
    if (up_frames) {
        d->channel = channel;       /* its network's, even if it has probed elsewhere since */
        heard(d, rssi, now_ms);
    }
    if (!d->linked || memcmp(d->bssid, bssid, 6)) {     /* new, or it moved */
        memcpy(d->bssid, bssid, 6);
        d->linked = true;
        d->up_bytes = d->down_bytes = 0;
    }
    d->up_bytes = add_sat(d->up_bytes, up_bytes);
    d->down_bytes = add_sat(d->down_bytes, down_bytes);
    d->cats |= SC_CAT_WIFI;
    if (strcmp(d->type, "ESP-NOW")) d->type = N_("Cliente Wi-Fi");
    if (sta[0] & 0x02) snprintf(d->detail, sizeof d->detail, "%s", N_("dirección aleatoria"));
    return d;
}

const sc_dev_t *sc_network(const sc_table_t *t, const sc_dev_t *d)
{
    if (d->src != SC_SRC_STA || !d->linked) return NULL;
    for (int i = 0; i < t->n; i++) {
        if (sc_is(&t->dev[i], SC_SRC_AP, 0, d->bssid)) return &t->dev[i];
    }
    return NULL;
}

/* -------------------------------------------------------------------------- */
/* The local network                                                           */
/* -------------------------------------------------------------------------- */

static const struct { const char *service, *type; } LAN[] = {
    { "_matter._tcp",         "Matter" },
    { "_matterc._udp",        N_("Matter (modo de emparejamiento)") },
    { "_hap._tcp",            "HomeKit" },
    { "_shelly._tcp",         "Shelly" },
    { "_esphomelib._tcp",     "ESPHome" },
    { "_hue._tcp",            "Philips Hue" },
    { "_wled._tcp",           "WLED" },
    { "_miio._udp",           "Xiaomi Mi Home" },
    { "_ewelink._tcp",        "eWeLink (Sonoff)" },
    { "_googlecast._tcp",     "Google Cast" },
    { "_airplay._tcp",        "AirPlay" },
    { "_home-assistant._tcp", "Home Assistant" },
};

const char *const SC_LAN_SERVICES[] = {
    "_matter._tcp", "_matterc._udp", "_hap._tcp", "_shelly._tcp", "_esphomelib._tcp", "_hue._tcp",
    "_wled._tcp", "_miio._udp", "_ewelink._tcp", "_googlecast._tcp", "_airplay._tcp",
    "_home-assistant._tcp",
};
const int SC_LAN_SERVICES_N = sizeof SC_LAN_SERVICES / sizeof SC_LAN_SERVICES[0];

sc_dev_t *sc_feed_lan(sc_table_t *t, const char *service, const char *instance, const char *host,
                      const char *ip, uint32_t now_ms)
{
    const char *type = NULL;
    for (size_t i = 0; i < sizeof LAN / sizeof LAN[0]; i++) {
        if (!strcmp(LAN[i].service, service)) type = LAN[i].type;
    }
    if (!type) return NULL;

    /* A Matter device announces itself once per controller it belongs to,
     * under names that are only numbers: the machine is what tells them
     * apart, and what is worth showing. */
    bool matter = !strcmp(service, "_matter._tcp") && host && host[0];
    const char *what = matter ? host : instance;

    /* No address to go by: the record is keyed by what was announced (FNV-1a). */
    uint32_t h = 2166136261u, g = 0;
    for (const char *s = service; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    for (const char *s = what; *s; s++) {
        h = (h ^ (uint8_t)*s) * 16777619u;
        g = g * 31 + (uint8_t)*s;
    }
    uint8_t key[6] = { h, h >> 8, h >> 16, h >> 24, g, g >> 8 };

    sc_dev_t *d = record(t, SC_SRC_LAN, 0, key, now_ms);
    if (!d) return NULL;
    heard(d, 0, now_ms);
    d->cats |= SC_CAT_HOME;
    d->type = type;
    if (!matter) copy_name(d->name, sizeof d->name, (const uint8_t *)instance, (int)strlen(instance));
    if (ip && ip[0]) snprintf(d->detail, sizeof d->detail, "%s", ip);
    else if (matter && !d->detail[0]) snprintf(d->detail, sizeof d->detail, "%.40s", host);
    return d;
}
