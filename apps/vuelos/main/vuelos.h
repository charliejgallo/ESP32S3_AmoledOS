/*
 * VUELOS - what the app's files share.
 *
 *   vuelos.c    life cycle, the radar's frame, the card, the list, the touch
 *   vl_feed.c   the aircraft: the request to adsb.fi, its JSON, the tracks,
 *               the movement between readings, the routes from adsbdb
 *   vl_air.c    the airports of the pack, the band around the place
 *   vl_draw.c   pixels: the aircraft's shapes as masks, lines, dots, blends
 *
 * vl_feed.c, vl_air.c and vl_draw.c do not touch LVGL: tools/vl_harness.c
 * builds them with cc to read a saved reading and draw it into a PPM.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---------------------------------------------------------------------------
 * The aircraft (vl_feed.c)
 * ------------------------------------------------------------------------- */

#define VL_MAX_AC   80      /* the nearest ones of a reading */
#define VL_TRAIL    10      /* past fixes kept, one a reading */
#define VL_ROUTES   16

/* What an aircraft is drawn as. */
enum {
    K_JET = 0,      /* an airliner */
    K_HEAVY,        /* a wide-body */
    K_PROP,         /* a regional turboprop, a small jet */
    K_LIGHT,        /* a light aircraft */
    K_HELI,
    K_GLIDER,
    K_BALLOON,
    K_DRONE,
    K_GROUND,       /* a vehicle on the apron */
    K_N
};

typedef struct {
    uint32_t hex;               /* ICAO 24-bit address; bit 24: not ICAO ("~") */
    char     flight[10];        /* callsign, trimmed */
    char     reg[12];
    char     type[6];           /* ICAO type designator */
    char     desc[34];          /* "BOEING 737 MAX 8", when the source says */
    char     cat[3];            /* emitter category, "A3"; "" unknown */
    uint8_t  kind;              /* K_* */
    bool     ground, mil;
    bool     has_alt, has_gs, has_vr, has_trk, has_sq;
    int32_t  alt_ft;            /* barometric */
    int32_t  vr_fpm;
    float    gs_kt;
    float    trk;               /* degrees, clockwise from north */
    uint16_t sq;                /* the squawk's four octal digits, as decimal: 7700 */
    float    fx, fy;            /* the last fix, km east and north of the place */
    float    vx, vy;            /* km/s, from the ground speed and the track */
    uint32_t fix_ms;            /* uptime when the fix was true */
    uint32_t seen_ms;           /* uptime of the last reading that had it */
    /* the error between where it was drawn and the new fix, fading away:
     * what keeps a new reading from making it jump */
    float    ex, ey;
    uint32_t e_ms;
    float    trail_x[VL_TRAIL], trail_y[VL_TRAIL];
    int      ntrail, trail_i;   /* a ring */
    uint8_t  alerted;           /* ALERT_* already given */
    bool     used;
} vl_ac_t;

enum { ALERT_OVER = 1, ALERT_EMERG = 2 };

/* A route, by callsign, from adsbdb. */
typedef struct {
    char    flight[10];
    char    from[5], to[5];         /* IATA, else ICAO */
    char    from_city[28], to_city[28];
    uint8_t state;                  /* 0 asking, 1 known, 2 unknown */
} vl_route_t;

typedef struct {
    /* the place: Clima's city */
    float    lat, lon;
    bool     have_place;
    float    radius_km;             /* what is kept around it */

    vl_ac_t *ac;                    /* VL_MAX_AC of them, PSRAM */
    int      nac;                   /* slots in use (some may be !used) */

    int      id;                    /* the request in flight, 0 none */
    uint32_t t0;                    /* ...when it left */
    uint32_t next;                  /* uptime of the next request */
    uint32_t ok_ms;                 /* the last good reading, 0 none */
    int      err;                   /* 0, an HTTP code or AOS_HTTP_ERR_* */
    int      count;                 /* aircraft in the last reading, inside the radius */
    int      bytes;
    int      max;                   /* the body's ceiling the last request had */
    int      readings;

    vl_route_t routes[VL_ROUTES];
    int      route_i, route_id, route_slot;
} vl_feed_t;

#define VL_INTERVAL_MS  15000u      /* a reading every 15 s while the screen is on */

bool vl_feed_init(vl_feed_t *f);
void vl_feed_free(vl_feed_t *f);
/* Answers, asks, expires. 'active' false (the screen off) asks nothing new.
 * True when a reading arrived (or failed): the frame and the bar change. */
bool vl_feed_pump(vl_feed_t *f, uint32_t now, bool active);
/* the radius changed, or the place: a reading as soon as possible */
void vl_feed_soon(vl_feed_t *f, uint32_t now);
/* where an aircraft is now, km east and north of the place */
void vl_ac_pos(const vl_ac_t *ac, uint32_t now, float *x, float *y);
/* the route of an aircraft's callsign; asks adsbdb for it when 'ask' */
const vl_route_t *vl_route_of(vl_feed_t *f, const vl_ac_t *ac, bool ask);

/* Parses a reading (readsb's shape: "ac" or "aircraft") into the tracks.
 * Returns false if the body is not that shape. For vl_feed_pump() and the
 * harness. */
bool vl_feed_parse(vl_feed_t *f, const char *body, uint32_t now);

/* ---------------------------------------------------------------------------
 * The airports (vl_air.c)
 * ------------------------------------------------------------------------- */

enum { AP_LARGE = 0, AP_MEDIUM, AP_SMALL };

typedef struct {
    float   x, y;                   /* km east and north of the place */
    uint8_t kind;                   /* AP_* */
    char    code[5];                /* IATA, else ICAO */
} vl_airport_t;

typedef struct {
    vl_airport_t *ap;               /* PSRAM */
    int           n;
    bool          missing;          /* no pack on the card */
} vl_air_t;

/* the airports within km of the place, from <apps>/vuelos.pak */
void vl_air_load(vl_air_t *a, const char *path, float lat, float lon, float km);
void vl_air_free(vl_air_t *a);

/* ---------------------------------------------------------------------------
 * Pixels (vl_draw.c): RGB565 frames, the shapes as rotated A8 masks
 * ------------------------------------------------------------------------- */

typedef struct {
    uint16_t *px;
    int       w, h;
    int       clip_y1;              /* rows from here down are not touched */
} vl_fb_t;

uint16_t vl_rgb565(uint32_t rgb);
void vl_blend_px(vl_fb_t *fb, int x, int y, uint16_t c, int a);
void vl_dot(vl_fb_t *fb, float x, float y, float r, uint32_t rgb, int alpha);
void vl_line(vl_fb_t *fb, float x0, float y0, float x1, float y1, uint32_t rgb, int alpha);
void vl_ring(vl_fb_t *fb, float cx, float cy, float r, float w, uint32_t rgb, int alpha);

/* An aircraft's shape: its size in pixels by kind, and the mask turned to
 * the track (in 15-degree steps), made the first time it is needed. */
int  vl_shape_size(int kind);
bool vl_shapes_init(void);
void vl_shapes_free(void);
void vl_shape_draw(vl_fb_t *fb, int kind, float trk, float cx, float cy, uint32_t rgb);

/* The colour of an altitude: warm low, cold high, grey on the ground. */
uint32_t vl_alt_rgb(const vl_ac_t *ac);
