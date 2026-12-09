/*
 * VUELOS - the airports around the place, from <apps>/vuelos.pak, made by
 * tools/gen_airports.py from OurAirports' data (public domain).
 *
 * Format (little-endian):
 *   0   "VLW1"
 *   4   u32 count
 *   8   count x 16 bytes, sorted by latitude:
 *         i32 lat, i32 lon     degrees x 1e5
 *         u8  kind             0 large, 1 medium, 2 small
 *         char icao[4]         NUL-padded
 *         char iata[3]         NUL-padded
 *
 * 19 575 airports are 306 KB, and the radar wants the few dozen around one
 * place: a binary search on the card finds the first record of the band of
 * latitude, and only the band is read (in Europe, two degrees of it are a
 * few thousand records, 40-60 KB). Without the pack there are no airports
 * and nothing else changes.
 */
#include "vuelos.h"

#include "aos_hal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REC     16
#define CHUNK   256
#define MAX_AP  400

static int32_t le32(const uint8_t *p)
{
    return (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

static bool lat_at(FILE *fp, int i, int32_t *lat)
{
    uint8_t b[4];
    if (fseek(fp, 8 + (long)i * REC, SEEK_SET) || fread(b, 1, 4, fp) != 4) return false;
    *lat = le32(b);
    return true;
}

void vl_air_load(vl_air_t *a, const char *path, float lat, float lon, float km)
{
    vl_air_free(a);
    a->missing = true;
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        aos_hal_log("vuelos", "no %s: no airports", path);
        return;
    }
    uint8_t hdr[8];
    int n = 0;
    if (fread(hdr, 1, 8, fp) == 8 && !memcmp(hdr, "VLW1", 4)) n = le32(hdr + 4);
    if (n <= 0 || n > 100000) {
        fclose(fp);
        return;
    }
    a->missing = false;

    const float c = cosf(lat * 3.14159265f / 180.0f);
    const int32_t lo_lat = (int32_t)((lat - km / 110.57f) * 1e5f);
    const int32_t hi_lat = (int32_t)((lat + km / 110.57f) * 1e5f);

    /* the first record at or above lo_lat */
    int l = 0, h = n;
    while (l < h) {
        int m = (l + h) / 2;
        int32_t v;
        if (!lat_at(fp, m, &v)) {
            h = l;
            break;
        }
        if (v < lo_lat) l = m + 1;
        else h = m;
    }

    a->ap = (vl_airport_t *)malloc(sizeof(vl_airport_t) * MAX_AP);
    uint8_t *buf = (uint8_t *)malloc(REC * CHUNK);
    if (!a->ap || !buf || fseek(fp, 8 + (long)l * REC, SEEK_SET)) {
        free(buf);
        fclose(fp);
        vl_air_free(a);
        return;
    }
    int read_n = 0;
    bool done = false;
    while (!done && l + read_n < n) {
        int want = n - l - read_n < CHUNK ? n - l - read_n : CHUNK;
        int r = (int)fread(buf, REC, (size_t)want, fp);
        if (r <= 0) break;
        for (int i = 0; i < r; i++) {
            const uint8_t *p = buf + i * REC;
            int32_t la = le32(p), lo = le32(p + 4);
            if (la > hi_lat) {
                done = true;
                break;
            }
            float dl = (float)lo / 1e5f - lon;
            if (dl > 180) dl -= 360;
            if (dl < -180) dl += 360;
            float x = dl * 111.32f * c, y = ((float)la / 1e5f - lat) * 110.57f;
            if (x * x + y * y > km * km || p[8] > AP_SMALL) continue;
            if (a->n >= MAX_AP) {
                /* a crowded band: a small field gives its place to a larger one */
                int worst = -1;
                for (int k = 0; k < a->n; k++)
                    if (a->ap[k].kind > p[8] && (worst < 0 || a->ap[k].kind > a->ap[worst].kind)) worst = k;
                if (worst < 0) continue;
                a->ap[worst] = a->ap[--a->n];
            }
            vl_airport_t *ap = &a->ap[a->n++];
            ap->x = x;
            ap->y = y;
            ap->kind = p[8];
            if (p[13]) {
                memcpy(ap->code, p + 13, 3);
                ap->code[3] = 0;
            } else {
                memcpy(ap->code, p + 9, 4);
                ap->code[4] = 0;
            }
        }
        read_n += r;
    }
    free(buf);
    fclose(fp);
    aos_hal_log("vuelos", "%d airports within %.0f km (%d records read)", a->n, (double)km, read_n);
}

void vl_air_free(vl_air_t *a)
{
    free(a->ap);
    a->ap = NULL;
    a->n = 0;
}
