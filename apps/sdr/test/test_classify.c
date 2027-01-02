/*
 * SDR - the classifier against packets written by hand from each format's
 * specification, and against noise, under ASan and UBSan. run.sh builds and
 * runs it.
 */
#include "classify.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass, g_fail;

#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define STREQ(a, b) do { const char *_a = (a), *_b = (b); \
    if (_a && !strcmp(_a, _b)) g_pass++; \
    else { g_fail++; printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a ? _a : "(null)", _b); } } while (0)

#define BYTES(...) (const uint8_t[]){ __VA_ARGS__ }, (int)sizeof((const uint8_t[]){ __VA_ARGS__ })

static sc_dev_t mem[64];
static sc_table_t t;

static sc_dev_t *ble(int id, const uint8_t *d, int n)
{
    const uint8_t addr[6] = { 0xC0, 0, 0, 0, 0, (uint8_t)id };
    return sc_feed_ble(&t, addr, 1, d, n, -60, 1000);
}

static void test_trackers(void)
{
    sc_init(&t, mem, 64);
    /* Find My, separated: Apple 0x004C, type 0x12, length 0x19; status 0x10 = AirTag */
    uint8_t far[31] = { 30, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x10 };
    sc_dev_t *d = ble(1, far, 31);
    CHECK(d->cats == (SC_CAT_BT | SC_CAT_TRACKER));
    CHECK(d->tracker == SC_TRK_SEPARATED);
    STREQ(d->type, "AirTag");

    d = ble(2, BYTES(7, 0xFF, 0x4C, 0x00, 0x12, 0x02, 0x10, 0x00));
    CHECK(d->tracker == SC_TRK_NEAR_OWNER);

    /* AirPods speak Find My too (status bits 4-5 = 3): not a tracker */
    d = ble(3, BYTES(7, 0xFF, 0x4C, 0x00, 0x12, 0x02, 0x30, 0x00));
    CHECK(!(d->cats & SC_CAT_TRACKER));

    d = ble(4, BYTES(5, 0x16, 0x5A, 0xFD, 0x13, 0x00));
    CHECK(d->tracker == SC_TRK_UNKNOWN);
    STREQ(d->type, "SmartTag");

    d = ble(5, BYTES(3, 0x03, 0xED, 0xFE));
    STREQ(d->type, "Tile");
    d = ble(6, BYTES(3, 0x03, 0x33, 0xFE));
    STREQ(d->type, "Chipolo");

    /* Google Find My Device Network: frame 0x41 = separated */
    uint8_t eid[25] = { 24, 0x16, 0xAA, 0xFE, 0x41 };
    d = ble(7, eid, 25);
    CHECK(d->tracker == SC_TRK_SEPARATED);
    STREQ(d->type, "Google Find My");
    /* an Eddystone URL frame is not one */
    d = ble(8, BYTES(6, 0x16, 0xAA, 0xFE, 0x10, 0x00, 0x00));
    CHECK(!(d->cats & SC_CAT_TRACKER));

    /* headers with nothing behind them: no tracker, no state */
    d = ble(9, BYTES(5, 0x16, 0xAA, 0xFE, 0x41, 0x00));
    CHECK(!(d->cats & SC_CAT_TRACKER));
    d = ble(10, BYTES(6, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x10));
    CHECK(!(d->cats & SC_CAT_TRACKER));
    STREQ(d->type, "Dispositivo BLE");
    d = ble(11, BYTES(5, 0xFF, 0x4C, 0x00, 0x12, 0x00));
    CHECK(!(d->cats & SC_CAT_TRACKER));
}

static void test_home_ble(void)
{
    sc_init(&t, mem, 64);
    sc_dev_t *d = ble(1, BYTES(11, 0x16, 0xF6, 0xFF, 0x00, 0x00, 0x0F, 0xF1, 0xFF, 0x00, 0x80, 0x00));
    CHECK(d->cats & SC_CAT_HOME);
    STREQ(d->type, "Matter (modo de emparejamiento)");

    d = ble(7, BYTES(3, 0x2B, 0x00, 0x01));     /* too short for a beacon */
    CHECK(!(d->cats & SC_CAT_HOME));
    uint8_t mesh[21] = { 20, 0x2B, 0x00 };
    d = ble(2, mesh, 21);
    CHECK(d->cats & SC_CAT_HOME);
    STREQ(d->type, "Bluetooth Mesh");

    /* HomeKit: the low 5 bits of the second byte are the length, 17 */
    uint8_t hap[23] = { 22, 0xFF, 0x4C, 0x00, 0x06, 0x31 };
    d = ble(3, hap, 23);
    CHECK(d->cats & SC_CAT_HOME);

    /* BTHome v2: temperature 25.06 C */
    d = ble(4, BYTES(7, 0x16, 0xD2, 0xFC, 0x40, 0x02, 0xCA, 0x09));
    CHECK(d->cats & SC_CAT_HOME);
    CHECK(!(d->cats & SC_CAT_TRACKER));

    /* a name, merged from the scan response */
    d = ble(5, BYTES(2, 0x01, 0x06));
    d = ble(5, BYTES(5, 0x09, 'P', 'l', 'u', 'g'));
    STREQ(d->name, "Plug");
    CHECK(t.n == 6);

    /* the same six bytes as a public address are somebody else */
    const uint8_t same[6] = { 0xC0, 0, 0, 0, 0, 5 };
    CHECK(sc_feed_ble(&t, same, 0, BYTES(2, 0x01, 0x06), -60, 1000) != d);

    /* a phone's apostrophe becomes a plain one, Latin-1 stays, the rest is ? */
    d = ble(6, BYTES(10, 0x09, 'A', 0xE2, 0x80, 0x99, 0xC3, 0xA9, 0xD0, 0x96, 'z'));
    STREQ(d->name, "A'\xC3\xA9?z");
}

/* A beacon body: timestamp, interval, capability, then elements. */
static int beacon(uint8_t *b, const char *ssid, int channel, int akm)
{
    memset(b, 0, 12);
    b[10] = akm ? 0x11 : 0x01;
    int n = 12, l = (int)strlen(ssid);
    b[n++] = 0; b[n++] = l; memcpy(b + n, ssid, l); n += l;
    b[n++] = 3; b[n++] = 1; b[n++] = channel;
    if (akm) {
        const uint8_t rsn[] = { 48, 18, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 4,
                                1, 0, 0x00, 0x0F, 0xAC, (uint8_t)akm };
        memcpy(b + n, rsn, sizeof rsn);
        n += sizeof rsn;
    }
    return n;
}

static void test_wifi(void)
{
    sc_init(&t, mem, 64);
    uint8_t b[128];
    const uint8_t router[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
    int n = beacon(b, "Home net", 6, 8);
    sc_dev_t *d = sc_feed_wifi(&t, 8, router, b, n, -50, 5, 10);
    CHECK(d && d->src == SC_SRC_AP);
    STREQ(d->name, "Home net");
    STREQ(d->detail, "WPA3");
    CHECK(d->channel == 6);
    CHECK(d->cats == SC_CAT_WIFI);

    /* a channel it cannot be on, a security this does not know, and a frame
     * cut before saying which */
    n = beacon(b, "odd", 13, 99);
    d = sc_feed_wifi(&t, 8, (const uint8_t[]){ 0x00, 0x11, 0x22, 0, 0, 8 }, b, n, -50, 2, 10);
    CHECK(d->channel == 2);
    STREQ(d->detail, "Protegida");
    d = sc_feed_wifi(&t, 8, (const uint8_t[]){ 0x00, 0x11, 0x22, 0, 0, 9 }, b, n - 4, -50, 13, 10);
    CHECK(d->channel == 13);
    STREQ(d->detail, "Protegida");

    n = beacon(b, "open", 1, 0);
    d = sc_feed_wifi(&t, 8, (const uint8_t[]){ 0x00, 0x11, 0x22, 0, 0, 1 }, b, n, -70, 1, 10);
    STREQ(d->detail, "Abierta");

    n = beacon(b, "shelly1-AABB", 1, 0);
    d = sc_feed_wifi(&t, 8, (const uint8_t[]){ 0x00, 0x11, 0x22, 0, 0, 2 }, b, n, -70, 1, 10);
    CHECK(d->cats & SC_CAT_HOME);
    CHECK(d->hint);

    /* a station asking around, with an address of its own and a random one */
    d = sc_feed_wifi(&t, 4, (const uint8_t[]){ 0x24, 0x0A, 0xC4, 1, 2, 3 }, NULL, 0, -60, 1, 10);
    CHECK(d && d->cats == SC_CAT_WIFI && !d->detail[0]);
    d = sc_feed_wifi(&t, 4, (const uint8_t[]){ 0x26, 0x0A, 0xC4, 1, 2, 3 }, NULL, 0, -60, 1, 10);
    CHECK(d && d->cats == SC_CAT_WIFI && d->detail[0]);

    d = sc_feed_wifi(&t, 13, (const uint8_t[]){ 0x24, 0x0A, 0xC4, 9, 9, 9 }, (const uint8_t[]){ 127, 0x18, 0xFE, 0x34 }, 4, -60, 1, 10);
    CHECK(!d);                                  /* Espressif's, but of which kind? */
    d = sc_feed_wifi(&t, 13, (const uint8_t[]){ 0x24, 0x0A, 0xC4, 9, 9, 9 },
                     BYTES(127, 0x18, 0xFE, 0x34, 1, 2, 3, 4, 221, 9, 0x18, 0xFE, 0x34, 4), -60, 1, 10);
    CHECK(d);
    STREQ(d->type, "ESP-NOW");

    /* a group address and an action frame of a stranger make no record */
    int before = t.n;
    CHECK(!sc_feed_wifi(&t, 4, (const uint8_t[]){ 0x01, 0, 0, 0, 0, 0 }, NULL, 0, -60, 1, 10));
    CHECK(!sc_feed_wifi(&t, 13, (const uint8_t[]){ 0x02, 1, 1, 1, 1, 1 }, (const uint8_t[]){ 4, 0, 0, 0 }, 4, -60, 1, 10));
    CHECK(t.n == before);
}

static void test_stations(void)
{
    sc_init(&t, mem, 64);
    const uint8_t sta[6] = { 0x3A, 1, 2, 3, 4, 5 }, ap[6] = { 0x00, 0x11, 0x22, 0, 0, 7 };
    const uint8_t other[6] = { 0x00, 0x11, 0x22, 0, 0, 8 };

    /* only spoken to: not listed */
    CHECK(!sc_feed_station(&t, sta, ap, 0, 6, 0, 0, 500, 10));
    sc_dev_t *d = sc_feed_station(&t, sta, ap, -55, 6, 3, 300, 500, 20);
    CHECK(d && d->linked && d->rssi == -55 && d->channel == 6 && d->up_bytes == 300 && d->down_bytes == 500);
    STREQ(d->type, "Cliente Wi-Fi");
    CHECK(d->cats == SC_CAT_WIFI);
    CHECK(!sc_network(&t, d));

    /* what is sent to it does not say it is still there */
    d = sc_feed_station(&t, sta, ap, -20, 1, 0, 0, 100, 5000);
    CHECK(d->rssi == -55 && d->channel == 6 && d->last_ms == 20 && d->down_bytes == 600);

    /* a probe afterwards does not make it a searcher again, nor change its channel */
    d = sc_feed_wifi(&t, 4, sta, NULL, 0, -60, 1, 6000);
    CHECK(d->channel == 6);
    STREQ(d->type, "Cliente Wi-Fi");

    uint8_t beacon[32] = { [10] = 0x11, [12] = 0, [13] = 4, 'H', 'o', 'm', 'e' };
    sc_dev_t *a = sc_feed_wifi(&t, 8, ap, beacon, 18, -40, 6, 7000);
    CHECK(a && sc_network(&t, d) == a);
    STREQ(sc_network(&t, d)->name, "Home");
    CHECK(!sc_feed_station(&t, ap, other, -40, 6, 1, 10, 0, 7000));

    /* a stray frame from another access point does not move it */
    CHECK(!sc_feed_station(&t, sta, other, 0, 11, 0, 0, 900, 7500));
    CHECK(!memcmp(d->bssid, ap, 6) && d->down_bytes == 600);
    /* a summary older than the last probe: its network counts, its signal does not */
    d = sc_feed_station(&t, sta, other, -90, 11, 1, 0, 0, 5500);
    CHECK(!memcmp(d->bssid, other, 6) && d->channel == 11 && d->rssi == -60 && d->last_ms == 6000);
    d = sc_feed_station(&t, sta, ap, -60, 6, 1, 0, 0, 7600);

    /* it moved: counted anew */
    d = sc_feed_station(&t, sta, other, -50, 11, 1, 40, 0, 8000);
    CHECK(d->up_bytes == 40 && d->down_bytes == 0 && d->channel == 11);
    d = sc_feed_station(&t, sta, other, -50, 11, 1, UINT32_MAX, 0, 8001);
    CHECK(d->up_bytes == UINT32_MAX);
    CHECK(!sc_feed_station(&t, (const uint8_t[]){ 0x01, 0, 0, 0, 0, 0 }, ap, -50, 1, 1, 1, 0, 1));
}

static void test_lan_and_full(void)
{
    sc_init(&t, mem, 4);
    sc_dev_t *d = sc_feed_lan(&t, "_hap._tcp", "Lamp", "lamp", "192.168.1.9", 100);
    CHECK(d && (d->cats & SC_CAT_HOME));
    STREQ(d->type, "HomeKit");
    CHECK(sc_feed_lan(&t, "_hap._tcp", "Lamp", "lamp", "192.168.1.9", 200) == d);
    CHECK(!sc_feed_lan(&t, "_printer._tcp", "x", "", "", 100));
    /* one Matter device on two fabrics is one record */
    d = sc_feed_lan(&t, "_matter._tcp", "AAAA-0001", "B0CE18112233", "", 100);
    CHECK(sc_feed_lan(&t, "_matter._tcp", "BBBB-0007", "B0CE18112233", "192.168.1.20", 100) == d);
    CHECK(d->name[0] == 0);
    STREQ(d->detail, "192.168.1.20");
    for (int i = 0; i < 10; i++) ble(i, BYTES(2, 0x01, 0x06));
    CHECK(t.n == 4);
    CHECK(t.dropped == 8);
}

static void test_sort(void)
{
    sc_init(&t, mem, 8);
    uint16_t order[8];
    int n = 0;
    const uint8_t a[6] = { 0xC0, 0, 0, 0, 0, 1 }, b[6] = { 0xC0, 0, 0, 0, 0, 2 }, c[6] = { 0xC0, 0, 0, 0, 0, 3 };
    const uint8_t d[] = { 2, 0x01, 0x06 };
    sc_feed_lan(&t, "_hap._tcp", "Lamp", "lamp", "", 1000);         /* index 0 */
    sc_feed_ble(&t, a, 1, d, 3, -80, 1000);                         /* 1 */
    sc_feed_ble(&t, b, 1, d, 3, -40, 1000);                         /* 2 */
    sc_feed_ble(&t, c, 1, d, 3, -60, 1000);                         /* 3 */
    sc_sort(&t, order, &n, 1000);
    CHECK(n == 4 && order[0] == 2 && order[1] == 3 && order[2] == 1 && order[3] == 0);

    /* a move under the step does not swap neighbours, a clear one does */
    t.dev[3].rssi_avg = -41;
    t.dev[2].rssi_avg = -42;
    sc_sort(&t, order, &n, 1000);
    CHECK(order[0] == 2 && order[1] == 3);
    t.dev[3].rssi_avg = -30;
    sc_sort(&t, order, &n, 1000);
    CHECK(order[0] == 3 && order[1] == 2);

    /* the clock wraps after 49 days */
    t.dev[1].last_ms = 0xFFFFF000u;             /* so that the next one is newer */
    sc_dev_t *w = sc_feed_ble(&t, a, 1, d, 3, -80, 0xFFFFFF00u);
    sc_sort(&t, order, &n, 0x00000100u);
    CHECK(order[0] == 1 && w == &t.dev[1]);

    /* gone quiet: below the live ones, above the network */
    sc_feed_ble(&t, a, 1, d, 3, -80, 40000);
    sc_sort(&t, order, &n, 40000);
    CHECK(order[0] == 1 && order[1] == 3 && order[2] == 2 && order[3] == 0);
}

static void test_noise(int rounds)
{
    sc_init(&t, mem, 64);
    srand(1);
    for (int r = 0; r < rounds; r++) {
        uint8_t buf[300];
        int n = rand() % (int)sizeof buf;
        for (int i = 0; i < n; i++) buf[i] = rand();
        uint8_t addr[6] = { (uint8_t)(rand() & 0xFE), 0, 0, 0, 0, (uint8_t)(rand() % 100) };
        uint8_t *exact = malloc(n ? n : 1);     /* so that ASan sees the end */
        memcpy(exact, buf, n);
        sc_feed_ble(&t, addr, 1, exact, n > 31 ? 31 : n, -60, r);
        sc_feed_wifi(&t, rand() % 16, addr, exact, n, -60, 1, r);
        free(exact);
    }
    CHECK(t.n <= 64);
}

int main(int argc, char **argv)
{
    test_trackers();
    test_home_ble();
    test_wifi();
    test_stations();
    test_lan_and_full();
    test_sort();
    test_noise(argc > 1 ? atoi(argv[1]) : 100000);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
