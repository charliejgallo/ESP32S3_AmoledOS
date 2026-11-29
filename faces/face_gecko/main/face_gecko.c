/*
 * AmoledOS - Gecko: the gecko of the Gecko game lives on the watch's glass,
 * around the time.
 *
 * It walks about the screen, turned in real time to where it goes, with its
 * shadow offset on the dial under the glass. Tilt the watch and it walks or
 * slides to the low edge and clings there. A tap lets a fly go: it buzzes
 * about, lands, and the gecko goes for it, catches it with its tongue and is
 * happy. Still, it breathes, blinks and now and then licks its eye; at night
 * it sleeps curled up. Dimmed, it is a faint silhouette and the time.
 *
 * The frames are renders from Blender (apps/gecko/tools/blender, seen from
 * above, 128x128 with the pivot at 64,64): face_gecko.pak, which rides inside
 * this module as a constant array (main/gecko_pack.h, made by
 * tools/gen_pack.py) because a face installs only its .so and its page. It
 * is decompressed into PSRAM when the face is mounted and freed when it goes.
 * A pixel of the pack is a region id and a light, so a skin is a palette:
 * the four of the pack, chosen with a tap on the time or from the portal
 * (/face_gecko), kept in face_gecko.cfg beside the face.
 *
 * Drawing is at the screen's full resolution, not face_common.h's half: the
 * gecko is a 128 px sprite and halving it would blur it. The dial (the glass,
 * the time, the date) is made once into 'bg' when it changes; a frame copies
 * the rectangles the gecko and the fly were in and are going to from it into
 * the canvas' buffer, draws the shadow and the sprites there (turned and
 * sampled bilinearly) and pushes those rows straight to the panel, or lets
 * LVGL draw them when something is over the face. A frame where nothing
 * moved draws nothing; standing, the gecko is drawn when its breath changes.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "../../common/face_common.h"
#include "gecko_pack.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.gecko"
#define CFG_FILE    "face_gecko.cfg"
#define W           FC_W
#define H           FC_H

/* where the pivot may be: the whole gecko stays on the glass */
#define MX          54.0f
#define MY          56.0f
/* the time, and the part of the dial the gecko does not settle on */
#define TIME_Y      196
#define DATE_Y      272
#define AVOID_X0    56.0f
#define AVOID_X1    312.0f
#define AVOID_Y0    146.0f
#define AVOID_Y1    268.0f
#define BED_X       184.0f
#define BED_Y       370.0f

#define REACH       58.0f       /* the tongue's tip from the pivot, frame 3 of catch */
#define WALK_SPEED  48.0f       /* px/s: a stride of the walk's 0.72 s is ~35 px */
#define CHASE_SPEED 86.0f
#define TURN_RATE   3.2f        /* rad/s */
#define SHADOW_DX   7
#define SHADOW_DY   9

/* tilt: the share of gravity along the glass (0 flat, 1 standing) */
#define TILT_WALK   0.72f       /* ~46 degrees, for half a second: it walks down */
#define TILT_SLIDE  0.90f       /* ~64 degrees: it slides */
#define TILT_FREE   0.55f       /* ~33 degrees: it lets go */

enum { P_WALK = 0, P_IDLE, P_CATCH, P_HAPPY, P_SLEEP, P_CLING, P_LICK, POSES };
static const char *const POSE_NAME[POSES] = { "walk", "idle", "catch", "happy", "sleep", "cling", "lick" };

enum {
    S_IDLE = 0, S_WALK, S_LICK, S_CHASE, S_CATCH, S_HAPPY,
    S_TOBED, S_SLEEP, S_TOEDGE, S_SLIDE, S_CLING,
};

enum { FLY_OFF = 0, FLY_BUZZ, FLY_LANDED, FLY_LEAVE };

/* the skins in the pack's order; the names are shown for a moment when the
 * skin changes */
static const char *const SKIN_NAME[] = {
    N_("Gecko leopardo"), N_("Gecko diurno"), N_("Gecko crestado"), N_("Gecko tokay"),
};
#define SKINS_MAX   (int)(sizeof(SKIN_NAME) / sizeof(SKIN_NAME[0]))

typedef struct {
    uint8_t  first, count, loops;
    uint16_t ms;
} pose_t;

typedef struct {
    int16_t  x, y, w, h;        /* the crop in the 128 canvas */
    uint8_t *px;                /* (w+2) x (h+2) x 2 bytes, a transparent border */
} gframe_t;

typedef struct {
    int x0, y0, x1, y1;         /* x1, y1 exclusive; empty when x0 >= x1 */
} rect_t;

typedef struct {
    int   pose, idx;
    float t;                    /* ms into the frame */
    bool  done;                 /* a pose that does not loop reached its end */
} anim_t;

typedef struct {
    int   state;
    float x, y;                 /* the ground under it */
    float h;                    /* 0 landed .. 1 flying */
    float ax, ay;               /* where it buzzes about */
    float t, timer, life;
    float ph[4];
    float vx, vy;
} fly_t;

typedef struct {
    lv_obj_t *root, *canvas;
    uint16_t *big;              /* the canvas, W x H */
    uint16_t *bg;               /* the dial without the gecko, W x H */
    uint16_t *strip[2];         /* FC_STRIP rows each, byte-swapped, for the panel */
    uint8_t   flip;
    bool      no_blit;

    /* the pack */
    uint8_t  *pool;             /* every frame, decompressed */
    pose_t    pose[POSES];
    gframe_t  fr[32];
    int       nfr;
    uint8_t  *fly_px[4];        /* 24 x 24 x 3: RGB565 LE, alpha */
    int       fly_size;
    int       skins, light_one;
    uint32_t  pal[8][16];
    uint16_t *lut;              /* 16 x 256: region id and light to RGB565 */
    int       skin;

    /* the gecko */
    float     x, y, ang;
    int       state;
    float     st;               /* seconds in the state */
    float     tx, ty;
    float     idle_left, blink_in, blink, over_time;
    float     vx, vy;
    anim_t    an;
    fly_t     fly;
    float     gx, gy, gz;       /* gravity, low-passed, the screen's axes */
    bool      grav_ok;
    float     tilt, gdx, gdy;   /* the share along the glass, and downhill */
    float     steep_t, slide_t; /* how long it has been that steep */
    uint32_t  seed;
    bool      night, aod;

    /* what is on the screen */
    rect_t    g_old, f_old;
    int       last_frame;
    float     last_x, last_y, last_ang;
    int32_t   fly_key;          /* where the fly was drawn, and its wings */
    bool      dirty;

    /* the text */
    fc_mask_t mask[3];          /* the time, the date, the skin's name */
    char      last_hhmm[8], last_date[24];
    float     label_left;
    int       hour_override;
    int       demo_pose, demo_idx;  /* GECKO_DEMO=pose:frame holds a frame */
} gk_t;

/* -------------------------------------------------------------------------- */
/* Small things                                                                */
/* -------------------------------------------------------------------------- */

static float wrapf(float a)
{
    while (a > FC_PI) a -= 2 * FC_PI;
    while (a < -FC_PI) a += 2 * FC_PI;
    return a;
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static float rnd(gk_t *g, float lo, float hi)
{
    return lo + (hi - lo) * fc_randf(&g->seed);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24)); }

static rect_t rect_union(rect_t a, rect_t b)
{
    if (a.x0 >= a.x1) return b;
    if (b.x0 >= b.x1) return a;
    return (rect_t){ LV_MIN(a.x0, b.x0), LV_MIN(a.y0, b.y0), LV_MAX(a.x1, b.x1), LV_MAX(a.y1, b.y1) };
}

static rect_t rect_clip(rect_t r)
{
    r.x0 = LV_MAX(0, r.x0); r.y0 = LV_MAX(0, r.y0);
    r.x1 = LV_MIN(W, r.x1); r.y1 = LV_MIN(H, r.y1);
    if (r.x0 >= r.x1 || r.y0 >= r.y1) {
        r.x0 = r.x1 = r.y0 = r.y1 = 0;
    }
    return r;
}

static bool rect_overlap(rect_t a, rect_t b)
{
    return a.x0 < a.x1 && b.x0 < b.x1 && a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

/* -------------------------------------------------------------------------- */
/* The pack                                                                    */
/* -------------------------------------------------------------------------- */

/* One LZ4 block (the standard format, no frame header). */
static bool lz4_block(const uint8_t *src, size_t n, uint8_t *dst, size_t cap)
{
    size_t i = 0, o = 0;
    while (i < n) {
        uint8_t tok = src[i++];
        size_t lit = tok >> 4;
        if (lit == 15) {
            uint8_t b;
            do {
                if (i >= n) return false;
                b = src[i++];
                lit += b;
            } while (b == 255);
        }
        if (i + lit > n || o + lit > cap) return false;
        memcpy(dst + o, src + i, lit);
        i += lit;
        o += lit;
        if (i >= n) break;
        if (i + 2 > n) return false;
        size_t off = src[i] | (src[i + 1] << 8);
        i += 2;
        size_t m = (tok & 15) + 4;
        if ((tok & 15) == 15) {
            uint8_t b;
            do {
                if (i >= n) return false;
                b = src[i++];
                m += b;
            } while (b == 255);
        }
        if (off == 0 || off > o || o + m > cap) return false;
        for (size_t k = 0; k < m; k++, o++) {
            dst[o] = dst[o - off];
        }
    }
    return o == cap;
}

static bool pack_load(gk_t *g)
{
    const uint8_t *d = GECKO_PAK;
    if (memcmp(d, "GKFC", 4) != 0 || rd16(d + 4) != 1 || rd16(d + 6) != 128) {
        return false;
    }
    int poses = d[8], skins = d[9], frames = d[10], flies = d[11];
    g->fly_size = rd16(d + 12);
    g->light_one = rd16(d + 14);
    if (poses != POSES || skins < 1 || skins > 8 || frames > 32 || flies != 4 || g->fly_size != 24) {
        return false;
    }
    const uint8_t *p = d + 16;
    for (int i = 0; i < poses; i++, p += 16) {
        if (strncmp((const char *)p, POSE_NAME[i], 8) != 0) {
            return false;
        }
        g->pose[i] = (pose_t){ p[8], p[9], p[12], rd16(p + 10) };
    }
    g->skins = LV_MIN(skins, SKINS_MAX);
    for (int s = 0; s < skins; s++, p += 56) {
        for (int c = 0; c < 16; c++) {
            const uint8_t *q = p + 8 + c * 3;
            if (s < 8) g->pal[s][c] = ((uint32_t)q[0] << 16) | (q[1] << 8) | q[2];
        }
    }
    const uint8_t *tab = p;
    size_t total = 0, tmp_max = 0;
    for (int i = 0; i < frames + flies; i++) {
        const uint8_t *e = tab + i * 16;
        int w = rd16(e + 4), h = rd16(e + 6);
        if (i < frames) {
            total += (size_t)(w + 2) * (h + 2) * 2;
            tmp_max = LV_MAX(tmp_max, (size_t)w * h * 2);
        } else {
            total += (size_t)w * h * 3;
        }
    }
    g->pool = malloc(total);
    uint8_t *tmp = malloc(tmp_max);
    if (!g->pool || !tmp) {
        free(tmp);
        return false;
    }
    uint8_t *at = g->pool;
    for (int i = 0; i < frames + flies; i++) {
        const uint8_t *e = tab + i * 16;
        int x = rd16(e), y = rd16(e + 2), w = rd16(e + 4), h = rd16(e + 6);
        uint32_t off = rd32(e + 8), len = rd32(e + 12);
        if (off + len > GECKO_PAK_SIZE) {
            free(tmp);
            return false;
        }
        if (i < frames) {
            if (!lz4_block(d + off, len, tmp, (size_t)w * h * 2)) {
                free(tmp);
                return false;
            }
            int pw = w + 2;
            memset(at, 0, (size_t)pw * (h + 2) * 2);
            for (int r = 0; r < h; r++) {
                memcpy(at + ((size_t)(r + 1) * pw + 1) * 2, tmp + (size_t)r * w * 2, (size_t)w * 2);
            }
            g->fr[i] = (gframe_t){ (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, at };
            at += (size_t)pw * (h + 2) * 2;
        } else {
            if (!lz4_block(d + off, len, at, (size_t)w * h * 3)) {
                free(tmp);
                return false;
            }
            g->fly_px[i - frames] = at;
            at += (size_t)w * h * 3;
        }
    }
    free(tmp);
    g->nfr = frames;
    return true;
}

/* The skin: what every (region, light) of the pack is in RGB565. */
static void skin_apply(gk_t *g)
{
    const uint32_t *pal = g->pal[g->skin];
    for (int id = 0; id < 16; id++) {
        uint32_t c = pal[id];
        int r = (c >> 16) & 255, gg = (c >> 8) & 255, b = c & 255;
        for (int l = 0; l < 256; l++) {
            int rr = r * l / g->light_one, g2 = gg * l / g->light_one, bb = b * l / g->light_one;
            g->lut[(id << 8) | l] = fc_rgb((uint8_t)LV_MIN(rr, 255), (uint8_t)LV_MIN(g2, 255),
                                           (uint8_t)LV_MIN(bb, 255));
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Its file                                                                    */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
            return;
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static int cfg_load(void)
{
    char path[96], txt[16] = "";
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        txt[got] = '\0';
        fclose(f);
    }
    return atoi(txt);
}

static void cfg_save(int skin)
{
    char path[96];
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%d\n", skin);
        fclose(f);
    }
}

/* -------------------------------------------------------------------------- */
/* The dial                                                                    */
/* -------------------------------------------------------------------------- */

/* The glass over a dark green dial, lighter in the middle, dithered so the
 * gradient does not band in RGB565: rows y0..y1 of it, with the text. A new
 * minute makes only the time's rows again (a whole dial is a square root a
 * pixel). */
static void build_bg_rows(gk_t *g, int y0, int y1)
{
    static const uint8_t BAYER[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    y0 = LV_MAX(0, y0);
    y1 = LV_MIN(H, y1);
    if (y0 >= y1) {
        return;
    }
    if (g->aod) {
        memset(g->bg + y0 * W, 0, (size_t)W * (y1 - y0) * 2);
    } else {
        /* centre #22322A to edge #050807 */
        for (int y = y0; y < y1; y++) {
            float dy = (y - 210) / 290.0f;
            for (int x = 0; x < W; x++) {
                float dx = (x - W / 2) / 250.0f;
                float t = dx * dx + dy * dy;
                t = t > 1 ? 1 : t;
                t = sqrtf(t);
                float r = 34 + (5 - 34) * t, gg = 50 + (8 - 50) * t, b = 42 + (7 - 42) * t;
                float th = BAYER[y & 3][x & 3] / 16.0f;
                int ri = (int)(r / 8 + th), gi = (int)(gg / 4 + th), bi = (int)(b / 8 + th);
                g->bg[y * W + x] = (uint16_t)((LV_MIN(ri, 31) << 11) | (LV_MIN(gi, 63) << 5) | LV_MIN(bi, 31));
            }
        }
        /* twelve marks round the dial, where the hours would be */
        for (int i = 0; i < 12; i++) {
            float a = i * FC_PI / 6;
            float cx = W / 2 + sinf(a) * 156, cy = 214 - cosf(a) * 196;
            float rr = (i % 3 == 0) ? 3.4f : 2.2f;
            for (int y = (int)(cy - rr - 2); y <= (int)(cy + rr + 2); y++) {
                for (int x = (int)(cx - rr - 2); x <= (int)(cx + rr + 2); x++) {
                    if (x < 0 || y < y0 || x >= W || y >= y1) continue;
                    float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
                    float in = rr - d + 0.5f;
                    if (in <= 0) continue;
                    uint16_t *p = &g->bg[y * W + x];
                    *p = fc_mix(*p, fc_hex(0x4A6458), in >= 1 ? 255 : (uint32_t)(in * 255));
                }
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        const fc_mask_t *m = &g->mask[i];
        if (!m->a) continue;
        for (int y = 0; y < m->h; y++) {
            int sy = m->y + y;
            if (sy < y0 || sy >= y1) continue;
            for (int x = 0; x < m->w; x++) {
                int sx = m->x + x;
                uint8_t a = m->a[y * m->w + x];
                if (a && sx >= 0 && sx < W) {
                    uint16_t *p = &g->bg[sy * W + sx];
                    *p = fc_mix(*p, m->color, a);
                }
            }
        }
    }
}

static void build_bg(gk_t *g)
{
    build_bg_rows(g, 0, H);
}

/* The rows the text covers, added to y0..y1. */
static void text_rows(const gk_t *g, int *y0, int *y1)
{
    for (int i = 0; i < 3; i++) {
        if (g->mask[i].a) {
            *y0 = LV_MIN(*y0, g->mask[i].y);
            *y1 = LV_MAX(*y1, g->mask[i].y + g->mask[i].h);
        }
    }
}

/* Re-makes the masks of the text that changed. Returns whether any did. */
static bool text_update(gk_t *g, const struct tm *now, bool force)
{
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    snprintf(date, sizeof(date), "%s %d %s", aos_day_name(now->tm_wday), now->tm_mday,
             aos_month_name(now->tm_mon));
    bool changed = false;
    if (force || strcmp(hhmm, g->last_hhmm) != 0) {
        snprintf(g->last_hhmm, sizeof(g->last_hhmm), "%s", hhmm);
        fc_mask_text(&g->mask[0], g->root, hhmm, aos_font_huge, 2.05f, W / 2, TIME_Y,
                     fc_hex(g->aod ? 0x8A8A8A : 0xF4EEDA), false);
        changed = true;
    }
    if (force || strcmp(date, g->last_date) != 0) {
        snprintf(g->last_date, sizeof(g->last_date), "%s", date);
        fc_mask_text(&g->mask[1], g->root, date, aos_font_body, 1.0f, W / 2, DATE_Y,
                     fc_hex(g->aod ? 0x505050 : 0x9CCB6A), false);
        changed = true;
    }
    return changed;
}

static void label_show(gk_t *g, const char *text)
{
    fc_mask_free(&g->mask[2]);
    if (text) {
        fc_mask_text(&g->mask[2], g->root, text, aos_font_body, 1.0f, W / 2, 112,
                     fc_hex(0xF4EEDA), false);
        g->label_left = 2.5f;
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing the sprites                                                         */
/* -------------------------------------------------------------------------- */

enum { DRAW_COLOUR = 0, DRAW_SHADOW, DRAW_GHOST };

/* Where frame 'f' turned by 'ang' about (px, py) lands on the screen. */
static rect_t sprite_rect(const gframe_t *f, float px, float py, float ang)
{
    float c = cosf(ang), s = sinf(ang);
    float xs[2] = { f->x - 64.0f - 1, f->x + f->w - 64.0f + 1 };
    float ys[2] = { f->y - 64.0f - 1, f->y + f->h - 64.0f + 1 };
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < 2; i++) {
        for (int j = 0; j < 2; j++) {
            float X = px + xs[i] * c - ys[j] * s, Y = py + xs[i] * s + ys[j] * c;
            x0 = LV_MIN(x0, X); x1 = LV_MAX(x1, X);
            y0 = LV_MIN(y0, Y); y1 = LV_MAX(y1, Y);
        }
    }
    return (rect_t){ (int)floorf(x0) - 1, (int)floorf(y0) - 1, (int)ceilf(x1) + 2, (int)ceilf(y1) + 2 };
}

/* Draws frame 'f' into 'big', turned by 'ang' about (px, py), inside 'clip'.
 * Every pixel of the screen asks the frame where it falls (the inverse turn)
 * and mixes the four texels round it by their alpha (premultiplied), so the
 * edges stay soft at any angle. A shadow only darkens by the alpha; a ghost
 * (dimmed) is a faint fill with a brighter edge where the alpha is half. */
static void draw_sprite(gk_t *g, const gframe_t *f, float px, float py, float ang, rect_t clip, int mode)
{
    rect_t r = sprite_rect(f, px, py, ang);
    r.x0 = LV_MAX(r.x0, clip.x0); r.y0 = LV_MAX(r.y0, clip.y0);
    r.x1 = LV_MIN(r.x1, clip.x1); r.y1 = LV_MIN(r.y1, clip.y1);
    if (r.x0 >= r.x1 || r.y0 >= r.y1) {
        return;
    }
    const float c = cosf(ang), s = sinf(ang);
    const int pw = f->w + 2;
    const int32_t du = (int32_t)(c * 65536), dv = (int32_t)(-s * 65536);
    const uint16_t *lut = g->lut;
    const uint16_t ghost_fill = fc_hex(0x2A2E2C), ghost_edge = fc_hex(0x8C9690);
    for (int Y = r.y0; Y < r.y1; Y++) {
        float dx = r.x0 + 0.5f - px, dy = Y + 0.5f - py;
        /* the frame's padded coordinates of this pixel's centre, less half a
         * texel: floor() is then the left/top of the four */
        float u = dx * c + dy * s + 64.0f - f->x + 0.5f;
        float v = -dx * s + dy * c + 64.0f - f->y + 0.5f;
        int32_t U = (int32_t)(u * 65536), V = (int32_t)(v * 65536);
        uint16_t *out = g->big + Y * W + r.x0;
        for (int X = r.x0; X < r.x1; X++, out++, U += du, V += dv) {
            int iu = U >> 16, iv = V >> 16;
            if ((unsigned)iu > (unsigned)f->w || (unsigned)iv > (unsigned)f->h) {
                continue;
            }
            const uint8_t *t0 = f->px + ((size_t)iv * pw + iu) * 2;
            const uint8_t *t1 = t0 + pw * 2;
            uint32_t a00 = t0[0] >> 4, a01 = t0[2] >> 4, a10 = t1[0] >> 4, a11 = t1[2] >> 4;
            if (!(a00 | a01 | a10 | a11)) {
                continue;
            }
            uint32_t fx = (U >> 12) & 15, fy = (V >> 12) & 15;
            uint32_t k00 = (16 - fx) * (16 - fy) * a00, k01 = fx * (16 - fy) * a01;
            uint32_t k10 = (16 - fx) * fy * a10, k11 = fx * fy * a11;
            uint32_t K = k00 + k01 + k10 + k11;           /* 0..3840 */
            uint16_t d = *out;
            uint32_t dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
            if (mode == DRAW_SHADOW) {
                uint32_t m = 4096 - (K * 160 >> 8);       /* at most ~59 % darker */
                dr = dr * m >> 12; dg = dg * m >> 12; db = db * m >> 12;
                *out = (uint16_t)((dr << 11) | (dg << 5) | db);
                continue;
            }
            if (mode == DRAW_GHOST) {
                uint32_t a = K * 255 / 3840;
                uint32_t edge = a * (255 - a) / 64;         /* peaks at the half */
                uint16_t col = fc_mix(d, ghost_fill, a);
                *out = fc_mix(col, ghost_edge, edge > 255 ? 255 : edge);
                continue;
            }
            uint16_t c00 = a00 ? lut[((t0[0] & 15) << 8) | t0[1]] : 0;
            uint16_t c01 = a01 ? lut[((t0[2] & 15) << 8) | t0[3]] : 0;
            uint16_t c10 = a10 ? lut[((t1[0] & 15) << 8) | t1[1]] : 0;
            uint16_t c11 = a11 ? lut[((t1[2] & 15) << 8) | t1[3]] : 0;
            uint32_t inv = 3840 - K;
            uint32_t rr = dr * inv + k00 * (c00 >> 11) + k01 * (c01 >> 11) + k10 * (c10 >> 11) + k11 * (c11 >> 11);
            uint32_t gg = dg * inv + k00 * ((c00 >> 5) & 63) + k01 * ((c01 >> 5) & 63) +
                          k10 * ((c10 >> 5) & 63) + k11 * ((c11 >> 5) & 63);
            uint32_t bb = db * inv + k00 * (c00 & 31) + k01 * (c01 & 31) + k10 * (c10 & 31) + k11 * (c11 & 31);
            /* / 3840, as a multiply */
            rr = (rr * 4369 + (1u << 23)) >> 24;
            gg = (gg * 4369 + (1u << 23)) >> 24;
            bb = (bb * 4369 + (1u << 23)) >> 24;
            *out = (uint16_t)((rr << 11) | (gg << 5) | bb);
        }
    }
}

/* The fly is small and seen from above: drawn straight, not turned. */
static rect_t fly_rect(const gk_t *g)
{
    const fly_t *f = &g->fly;
    if (f->state == FLY_OFF) {
        return (rect_t){ 0, 0, 0, 0 };
    }
    int n = g->fly_size / 2;
    int sx = (int)(3 + 14 * f->h), sy = (int)(4 + 20 * f->h);
    return (rect_t){ (int)f->x - n - 1, (int)f->y - n - 1, (int)f->x + n + sx + 2, (int)f->y + n + sy + 2 };
}

static int32_t fly_key_of(const gk_t *g)
{
    const fly_t *f = &g->fly;
    if (f->state == FLY_OFF) {
        return -1;
    }
    int wing = f->h > 0.05f ? ((int)(f->t * 25)) & 3 : 0;
    return ((int32_t)floorf(f->x + 0.5f) & 1023) | (((int32_t)floorf(f->y + 0.5f) & 1023) << 10) |
           (wing << 20) | ((int32_t)(f->h * 20) << 22);
}

static void draw_fly(gk_t *g, rect_t clip, bool shadow)
{
    const fly_t *f = &g->fly;
    if (f->state == FLY_OFF) {
        return;
    }
    int n = g->fly_size;
    int wing = f->h > 0.05f ? ((int)(f->t * 25)) & 3 : 0;
    const uint8_t *px = g->fly_px[wing];
    int ox = (int)floorf(f->x + 0.5f) - n / 2, oy = (int)floorf(f->y + 0.5f) - n / 2;
    uint32_t sh = 0;
    if (shadow) {
        ox += (int)(3 + 14 * f->h);
        oy += (int)(4 + 20 * f->h);
        sh = (uint32_t)(150 - 70 * f->h);
    }
    for (int y = 0; y < n; y++) {
        int Y = oy + y;
        if (Y < clip.y0 || Y >= clip.y1) continue;
        for (int x = 0; x < n; x++) {
            int X = ox + x;
            if (X < clip.x0 || X >= clip.x1) continue;
            const uint8_t *p = px + (y * n + x) * 3;
            if (!p[2]) continue;
            uint16_t *o = &g->big[Y * W + X];
            if (shadow) {
                *o = fc_mix(*o, 0, p[2] * sh >> 8);
            } else {
                *o = fc_mix(*o, (uint16_t)(p[0] | (p[1] << 8)), p[2]);
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Putting it on the screen                                                    */
/* -------------------------------------------------------------------------- */

static int cur_frame(const gk_t *g)
{
    const pose_t *p = &g->pose[g->an.pose];
    int idx = g->an.idx;
    if (g->an.pose == P_IDLE) {
        /* the idle's third frame is its blink: shown only for a blink */
        static const uint8_t SEQ[4] = { 0, 1, 3, 1 };
        idx = g->blink > 0 || g->demo_pose == P_IDLE ? (g->demo_pose == P_IDLE ? idx : 2) : SEQ[idx & 3];
    }
    return p->first + LV_MIN(idx, p->count - 1);
}

static rect_t gecko_rect(const gk_t *g, int frame)
{
    rect_t r = sprite_rect(&g->fr[frame], g->x, g->y, g->ang);
    if (!g->aod) {
        r.x1 += SHADOW_DX;
        r.y1 += SHADOW_DY;
    }
    return r;
}

/* The gecko's frame in the dimmed look: still, and not a pose that only
 * makes sense moving. */
static int aod_frame(const gk_t *g)
{
    switch (g->an.pose) {
    case P_SLEEP:
    case P_CLING:
        return g->pose[g->an.pose].first;
    default:
        return g->pose[P_IDLE].first;
    }
}

/* Makes 'r' again in 'big': the dial, the shadows, the gecko, the fly. */
static void compose(gk_t *g, rect_t r, int frame)
{
    r = rect_clip(r);
    if (r.x0 >= r.x1) {
        return;
    }
    for (int y = r.y0; y < r.y1; y++) {
        memcpy(g->big + y * W + r.x0, g->bg + y * W + r.x0, (size_t)(r.x1 - r.x0) * 2);
    }
    const gframe_t *f = &g->fr[frame];
    if (g->aod) {
        draw_sprite(g, f, g->x, g->y, g->ang, r, DRAW_GHOST);
        return;
    }
    draw_sprite(g, f, g->x + SHADOW_DX, g->y + SHADOW_DY, g->ang, r, DRAW_SHADOW);
    draw_fly(g, r, true);
    draw_sprite(g, f, g->x, g->y, g->ang, r, DRAW_COLOUR);
    draw_fly(g, r, false);
}

/* Shows rows y0..y1 of 'big': to the panel when nothing is over the face (a
 * strip of FC_STRIP whole rows at a time, made while the other is on its way),
 * through LVGL otherwise. 'big' is always current, so LVGL can draw it at any
 * time. */
static void present(gk_t *g, rect_t r)
{
    r = rect_clip(r);
    if (r.x0 >= r.x1) {
        return;
    }
    int y = r.y0;
    if (!g->no_blit && aos_watchface_can_blit()) {
        for (; y < r.y1; y += FC_STRIP) {
            int rows = LV_MIN(FC_STRIP, r.y1 - y);
            uint16_t *buf = g->strip[g->flip ^= 1];
            const uint32_t *src = (const uint32_t *)(const void *)(g->big + y * W);
            uint32_t *dst = (uint32_t *)(void *)buf;
            for (int i = 0; i < rows * W / 2; i++) {
                uint32_t v = src[i];
                dst[i] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= r.y1) {
            return;
        }
    }
    lv_area_t a = { r.x0, y, r.x1 - 1, r.y1 - 1 };
    lv_obj_invalidate_area(g->canvas, &a);
}

static void render_all(gk_t *g)
{
    int frame = g->aod ? aod_frame(g) : cur_frame(g);
    rect_t all = { 0, 0, W, H };
    compose(g, all, frame);
    present(g, all);
    g->g_old = rect_clip(gecko_rect(g, frame));
    g->f_old = rect_clip(fly_rect(g));
    g->fly_key = fly_key_of(g);
    g->last_frame = frame;
    g->last_x = g->x;
    g->last_y = g->y;
    g->last_ang = g->ang;
    g->dirty = false;
}

/* The dial's rows y0..y1 made again (the text changed) and shown, with the
 * gecko and the fly where they were last drawn. */
static void redraw_rows(gk_t *g, int y0, int y1)
{
    build_bg_rows(g, y0, y1);
    rect_t r = { 0, y0, W, y1 };
    compose(g, r, g->last_frame);
    present(g, r);
}

/* Draws what moved: the gecko's old and new places, the fly's, as one or two
 * rectangles. */
static void render(gk_t *g)
{
    int frame = cur_frame(g);
    bool moved = frame != g->last_frame || fabsf(g->x - g->last_x) > 0.05f ||
                 fabsf(g->y - g->last_y) > 0.05f || fabsf(g->ang - g->last_ang) > 0.002f;
    rect_t gn = rect_clip(gecko_rect(g, frame));
    rect_t fn = rect_clip(fly_rect(g));
    int32_t fk = fly_key_of(g);
    bool fly_moved = fk != g->fly_key;
    if (!moved && !fly_moved && !g->dirty) {
        return;
    }
    rect_t a = moved || g->dirty ? rect_union(g->g_old, gn) : (rect_t){ 0, 0, 0, 0 };
    rect_t b = fly_moved || g->dirty ? rect_union(g->f_old, fn) : (rect_t){ 0, 0, 0, 0 };
    if (rect_overlap(a, b)) {
        a = rect_union(a, b);
        b = (rect_t){ 0, 0, 0, 0 };
    }
    /* drawing the gecko's box also covers the fly where they meet, and the
     * other way round: each box is composed whole */
    compose(g, a, frame);
    compose(g, b, frame);
    if (b.x0 < b.x1 && a.x0 < a.x1 && !(b.y0 >= a.y1 || a.y0 >= b.y1)) {
        present(g, rect_union(a, b));       /* rows shared: one band */
    } else {
        present(g, a);
        present(g, b);
    }
    g->g_old = gn;
    g->f_old = fn;
    g->fly_key = fk;
    g->last_frame = frame;
    g->last_x = g->x;
    g->last_y = g->y;
    g->last_ang = g->ang;
    g->dirty = false;
}

/* -------------------------------------------------------------------------- */
/* What it does                                                                */
/* -------------------------------------------------------------------------- */

static void anim_set(gk_t *g, int pose)
{
    if (g->an.pose != pose || g->an.done) {
        g->an = (anim_t){ pose, 0, 0, false };
    }
}

static void anim_step(gk_t *g, float dt, float speed)
{
    const pose_t *p = &g->pose[g->an.pose];
    if (g->an.done) {
        return;
    }
    g->an.t += dt * 1000.0f * speed;
    while (g->an.t >= p->ms) {
        g->an.t -= p->ms;
        if (++g->an.idx >= p->count) {
            if (p->loops) {
                g->an.idx = 0;
            } else {
                g->an.idx = p->count - 1;
                g->an.done = true;
                break;
            }
        }
    }
}

static bool in_avoid(float x, float y)
{
    return x > AVOID_X0 && x < AVOID_X1 && y > AVOID_Y0 && y < AVOID_Y1;
}

static void set_state(gk_t *g, int s)
{
#ifdef AOS_SIM_BUILTIN
    /* the simulator says what it does, to check a behaviour without
     * catching it in a screenshot */
    static const char *const NAME[] = { "idle", "walk", "lick", "chase", "catch", "happy",
                                        "tobed", "sleep", "toedge", "slide", "cling" };
    if (s != g->state && getenv("GECKO_LOG")) {
        printf("[gecko] %.1f s: %s -> %s at %.0f,%.0f tilt %.2f\n", aos_hal_uptime_ms() / 1000.0,
               NAME[g->state], NAME[s], g->x, g->y, g->tilt);
    }
#endif
    g->state = s;
    g->st = 0;
}

static void go_idle(gk_t *g, float lo, float hi)
{
    set_state(g, S_IDLE);
    g->idle_left = rnd(g, lo, hi);
}

static void go_wander(gk_t *g)
{
    for (int i = 0; i < 12; i++) {
        g->tx = rnd(g, MX, W - MX);
        g->ty = rnd(g, MY, H - MY);
        float d = hypotf(g->tx - g->x, g->ty - g->y);
        if (!in_avoid(g->tx, g->ty) && d > 70) {
            break;
        }
    }
    set_state(g, S_WALK);
}

/* Turns towards (tx, ty) and steps forward, slower while the turn is large.
 * Returns true once it is within 'stop' of it. */
static bool walk_to(gk_t *g, float tx, float ty, float speed, float stop, float dt)
{
    float dx = tx - g->x, dy = ty - g->y;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist <= stop) {
        return true;
    }
    float want = atan2f(dx, -dy);
    float d = wrapf(want - g->ang);
    float turn = clampf(d, -TURN_RATE * dt, TURN_RATE * dt);
    g->ang = wrapf(g->ang + turn);
    float k = fabsf(d) > 1.0f ? 0.2f : 1.0f - fabsf(d) * 0.8f;
    float step = LV_MIN(speed * k * dt, dist - stop);
    g->x = clampf(g->x + sinf(g->ang) * step, MX, W - MX);
    g->y = clampf(g->y - cosf(g->ang) * step, MY, H - MY);
    anim_set(g, P_WALK);
    anim_step(g, dt, LV_MAX(0.45f, speed * k / WALK_SPEED));
    return false;
}

/* Turns on the spot to 'want'; true once there. */
static bool turn_to(gk_t *g, float want, float dt)
{
    float d = wrapf(want - g->ang);
    if (fabsf(d) < 0.06f) {
        return true;
    }
    g->ang = wrapf(g->ang + clampf(d, -TURN_RATE * dt, TURN_RATE * dt));
    anim_set(g, P_WALK);
    anim_step(g, dt, 0.6f);
    return false;
}

/* Where a walk from (x, y) down the slope meets the edge. */
static void edge_point(const gk_t *g, float *ex, float *ey)
{
    float t = 1e9f;
    if (g->gdx > 0.01f)  t = LV_MIN(t, (W - MX - g->x) / g->gdx);
    if (g->gdx < -0.01f) t = LV_MIN(t, (MX - g->x) / g->gdx);
    if (g->gdy > 0.01f)  t = LV_MIN(t, (H - MY - g->y) / g->gdy);
    if (g->gdy < -0.01f) t = LV_MIN(t, (MY - g->y) / g->gdy);
    if (t > 1e8f || t < 0) t = 0;
    *ex = clampf(g->x + g->gdx * t, MX, W - MX);
    *ey = clampf(g->y + g->gdy * t, MY, H - MY);
}

static float uphill(const gk_t *g)
{
    return atan2f(-g->gdx, g->gdy);      /* the head against the slope */
}

static void fly_release(gk_t *g, float x, float y)
{
    fly_t *f = &g->fly;
    f->state = FLY_BUZZ;
    f->ax = clampf(x, 40, W - 40);
    f->ay = clampf(y, 44, H - 70);
    f->t = 0;
    f->timer = rnd(g, 1.3f, 2.3f);
    f->life = 0;
    f->h = 1;
    for (int i = 0; i < 4; i++) {
        f->ph[i] = rnd(g, 0, 2 * FC_PI);
    }
    f->x = f->ax;
    f->y = f->ay;
}

static void fly_step(gk_t *g, float dt)
{
    fly_t *f = &g->fly;
    if (f->state == FLY_OFF) {
        return;
    }
    f->t += dt;
    switch (f->state) {
    case FLY_BUZZ: {
        /* a few sines out of step: the zig-zag of a fly that cannot decide */
        float bt = f->t;
        f->x = clampf(f->ax + 30 * sinf(bt * 3.3f + f->ph[0]) + 11 * sinf(bt * 9.1f + f->ph[1]), 16, W - 16);
        f->y = clampf(f->ay + 22 * sinf(bt * 2.6f + f->ph[2]) + 9 * sinf(bt * 10.7f + f->ph[3]), 16, H - 40);
        f->timer -= dt;
        if (f->timer <= 0) {
            f->state = FLY_LANDED;
            f->life = 0;
        }
        break;
    }
    case FLY_LANDED:
        f->h = LV_MAX(0.0f, f->h - dt * 4);
        f->life += dt;
        if (f->life > 15 && g->state != S_CATCH) {
            /* nobody came: off it goes */
            f->state = FLY_LEAVE;
            float a = rnd(g, 0, 2 * FC_PI);
            f->vx = sinf(a) * 220;
            f->vy = -cosf(a) * 220;
        }
        break;
    case FLY_LEAVE:
        f->h = LV_MIN(1.0f, f->h + dt * 4);
        f->x += f->vx * dt + 3 * sinf(f->t * 11);
        f->y += f->vy * dt + 3 * cosf(f->t * 13);
        if (f->x < -30 || f->x > W + 30 || f->y < -30 || f->y > H + 30) {
            f->state = FLY_OFF;
        }
        break;
    }
}

static bool fly_wanted(const gk_t *g)
{
    return g->fly.state == FLY_BUZZ || g->fly.state == FLY_LANDED;
}

static void think(gk_t *g, float dt)
{
    if (g->demo_pose >= 0) {
        g->an = (anim_t){ g->demo_pose, g->demo_idx, 0, false };
        return;
    }
    g->st += dt;
    if (g->blink > 0) g->blink -= dt;

    /* the slope comes first: nothing else holds on a steep glass */
    g->steep_t = g->tilt > TILT_WALK ? g->steep_t + dt : 0;
    g->slide_t = g->tilt > TILT_SLIDE ? g->slide_t + dt : 0;
    if (g->slide_t > 0.3f && g->state != S_SLIDE && g->state != S_CLING) {
        set_state(g, S_SLIDE);
        g->vx = g->vy = 0;
    } else if (g->steep_t > 0.5f && g->state != S_SLIDE && g->state != S_CLING &&
               g->state != S_TOEDGE) {
        set_state(g, S_TOEDGE);
    }

    switch (g->state) {
    case S_IDLE:
        anim_set(g, P_IDLE);
        anim_step(g, dt, 1);
        g->blink_in -= dt;
        if (g->blink_in <= 0) {
            g->blink = 0.17f;
            g->blink_in = rnd(g, 2.5f, 6.0f);
        }
        if (fly_wanted(g)) {
            set_state(g, S_CHASE);
            break;
        }
        /* it does not sit on the time for long */
        g->over_time = in_avoid(g->x, g->y) ? g->over_time + dt : 0;
        if (g->over_time > 3.0f) {
            g->over_time = 0;
            go_wander(g);
            break;
        }
        g->idle_left -= dt;
        if (g->idle_left <= 0) {
            if (g->night) {
                set_state(g, S_TOBED);
            } else if (fc_randf(&g->seed) < 0.3f) {
                set_state(g, S_LICK);
                anim_set(g, P_LICK);
            } else {
                go_wander(g);
            }
        }
        break;

    case S_LICK:
        anim_set(g, P_LICK);
        anim_step(g, dt, 1);
        if (g->an.done) {
            go_idle(g, 2, 5);
        }
        break;

    case S_WALK:
        if (fly_wanted(g)) {
            set_state(g, S_CHASE);
        } else if (walk_to(g, g->tx, g->ty, WALK_SPEED, 2, dt)) {
            go_idle(g, 4, 10);
        }
        break;

    case S_CHASE: {
        fly_t *f = &g->fly;
        if (!fly_wanted(g)) {
            go_idle(g, 1, 3);
            break;
        }
        float dx = f->x - g->x, dy = f->y - g->y;
        float dist = sqrtf(dx * dx + dy * dy);
        float want = atan2f(dx, -dy);
        if (f->state == FLY_LANDED && dist <= REACH + 5) {
            /* in reach: face it, then the tongue */
            if (turn_to(g, want, dt)) {
                set_state(g, S_CATCH);
                anim_set(g, P_CATCH);
            }
        } else if (f->state == FLY_BUZZ && dist < REACH + 34) {
            /* it is still in the air: wait for it, watching */
            if (turn_to(g, want, dt)) {
                anim_set(g, P_IDLE);
                anim_step(g, dt, 1);
            }
        } else {
            walk_to(g, f->x, f->y, CHASE_SPEED, REACH, dt);
        }
        break;
    }

    case S_CATCH:
        anim_set(g, P_CATCH);
        anim_step(g, dt, 1);
        if (g->an.idx >= 3 && g->fly.state == FLY_LANDED) {
            g->fly.state = FLY_OFF;     /* the tongue's out: gone */
        }
        if (g->an.done) {
            set_state(g, S_HAPPY);
            anim_set(g, P_HAPPY);
        }
        break;

    case S_HAPPY:
        anim_set(g, P_HAPPY);
        anim_step(g, dt, 1);
        if (g->st > 2.6f) {
            if (fly_wanted(g)) {
                set_state(g, S_CHASE);
            } else {
                go_idle(g, 1, 3);
            }
        }
        break;

    case S_TOBED:
        if (fly_wanted(g)) {
            set_state(g, S_CHASE);
        } else if (!g->night) {
            go_idle(g, 1, 3);
        } else if (walk_to(g, BED_X, BED_Y, WALK_SPEED * 0.8f, 2, dt)) {
            set_state(g, S_SLEEP);
            anim_set(g, P_SLEEP);
        }
        break;

    case S_SLEEP:
        anim_set(g, P_SLEEP);
        anim_step(g, dt, 1);
        if (fly_wanted(g)) {
            set_state(g, S_CHASE);
        } else if (!g->night) {
            go_idle(g, 2, 4);
        }
        break;

    case S_TOEDGE: {
        if (g->tilt < TILT_FREE) {
            go_idle(g, 1, 2);
            break;
        }
        float ex, ey;
        edge_point(g, &ex, &ey);
        if (walk_to(g, ex, ey, WALK_SPEED * 1.4f, 3, dt)) {
            set_state(g, S_CLING);
        }
        break;
    }

    case S_SLIDE: {
        if (g->tilt < TILT_FREE) {
            go_idle(g, 1, 2);
            break;
        }
        /* down it goes, faster the steeper, turning its head up the glass */
        float acc = 900 * g->tilt;
        g->vx += g->gdx * acc * dt;
        g->vy += g->gdy * acc * dt;
        float sp = hypotf(g->vx, g->vy);
        if (sp > 420) {
            g->vx *= 420 / sp;
            g->vy *= 420 / sp;
        }
        float nx = g->x + g->vx * dt, ny = g->y + g->vy * dt;
        g->x = clampf(nx, MX, W - MX);
        g->y = clampf(ny, MY, H - MY);
        g->ang = wrapf(g->ang + clampf(wrapf(uphill(g) - g->ang), -6 * dt, 6 * dt));
        anim_set(g, P_CLING);
        anim_step(g, dt, 1.5f);
        if (g->x != nx || g->y != ny) {
            /* the edge: it holds on there */
            g->vx = g->vy = 0;
            set_state(g, S_CLING);
        }
        break;
    }

    case S_CLING: {
        if (g->tilt < TILT_FREE) {
            go_idle(g, 1.5f, 3);
            break;
        }
        float ex, ey;
        edge_point(g, &ex, &ey);
        if (hypotf(ex - g->x, ey - g->y) > 8) {
            /* the slope turned: another edge is the low one now */
            set_state(g, g->tilt > TILT_SLIDE ? S_SLIDE : S_TOEDGE);
            g->vx = g->vy = 0;
            break;
        }
        if (turn_to(g, uphill(g), dt * 0.8f)) {
            anim_set(g, P_CLING);
            anim_step(g, dt, 1);
        }
        break;
    }
    }
}

/* -------------------------------------------------------------------------- */
/* The host's calls                                                            */
/* -------------------------------------------------------------------------- */

static bool is_night(const gk_t *g, const struct tm *now)
{
    int h = g->hour_override >= 0 ? g->hour_override : now->tm_hour;
    return h >= 23 || h < 7;
}

static void frame(void *ctx, uint32_t dt_ms)
{
    gk_t *g = ctx;
    if (!g || g->aod) {
        return;
    }
    float dt = dt_ms / 1000.0f;

    /* gravity, smoothed; a failed read keeps the last one (face_common's
     * fallback is "standing", which would send the gecko to the edge) */
    float rx, ry, rz;
    if (aos_watchface_gravity(&rx, &ry, &rz)) {
        if (!g->grav_ok) {
            g->gx = rx; g->gy = ry; g->gz = rz;
            g->grav_ok = true;
        }
        g->gx += (rx - g->gx) * 0.25f;
        g->gy += (ry - g->gy) * 0.25f;
        g->gz += (rz - g->gz) * 0.25f;
    }
    float gx = g->gx, gy = g->gy, gz = g->gz;
    float along = sqrtf(gx * gx + gy * gy);
    float all = sqrtf(gx * gx + gy * gy + gz * gz);
    g->tilt = all > 0.2f ? along / all : 0;
    if (along > 0.02f) {
        g->gdx = gx / along;
        g->gdy = gy / along;
    }

    fly_step(g, dt);
    think(g, dt);

    if (g->label_left > 0) {
        g->label_left -= dt;
        if (g->label_left <= 0) {
            int y0 = H, y1 = 0;
            text_rows(g, &y0, &y1);
            label_show(g, NULL);
            redraw_rows(g, y0, y1);
        }
    }
    render(g);
}

static void *create(lv_obj_t *root)
{
    gk_t *g = lv_malloc_zeroed(sizeof(gk_t));
    if (!g) {
        return NULL;
    }
    g->root = root;
    g->big = malloc((size_t)W * H * 2);
    g->bg = malloc((size_t)W * H * 2);
    g->lut = malloc(16 * 256 * 2);
    if (!g->big || !g->bg || !g->lut || !pack_load(g)) {
        free(g->big);
        free(g->bg);
        free(g->lut);
        free(g->pool);
        lv_free(g);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        g->strip[i] = heap_caps_malloc(W * FC_STRIP * 2, MALLOC_CAP_SPIRAM);
    }
    if (!g->strip[0] || !g->strip[1]) {
        heap_caps_free(g->strip[0]);
        heap_caps_free(g->strip[1]);
        g->strip[0] = g->strip[1] = NULL;
        g->no_blit = true;
    }
#else
    g->no_blit = true;          /* the simulator has no panel to push to */
#endif
    g->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(g->canvas, g->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(g->canvas, W, H);
    lv_obj_set_pos(g->canvas, 0, 0);
    lv_image_set_antialias(g->canvas, false);
    lv_obj_remove_flag(g->canvas, LV_OBJ_FLAG_CLICKABLE);

    g->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    g->skin = cfg_load();
    if (g->skin < 0 || g->skin >= g->skins) g->skin = 0;
    skin_apply(g);
    g->hour_override = -1;
    g->demo_pose = -1;

    struct tm now;
    aos_hal_time_now(&now);

    /* development switches: getenv() is always NULL on the watch.
     * GECKO_HORA=3 is three in the morning; GECKO_DEMO=lick|happy|catch|
     * sleep|walk starts it doing that. */
    const char *hora = getenv("GECKO_HORA");
    if (hora && *hora) {
        g->hour_override = atoi(hora);
    }
    g->night = is_night(g, &now);

    g->x = 120;
    g->y = 340;
    g->ang = 0.5f;
    g->blink_in = 2.0f;
    g->gdx = 0;
    g->gdy = 1;
    /* GECKO_AT=x,y,degrees puts it there, for the screenshots */
    const char *at = getenv("GECKO_AT");
    float ax, ay, adeg;
    if (at && sscanf(at, "%f,%f,%f", &ax, &ay, &adeg) == 3) {
        g->x = ax;
        g->y = ay;
        g->ang = adeg * FC_PI / 180.0f;
    }
    if (g->night) {
        if (!at) {
            g->x = BED_X;
            g->y = BED_Y;
        }
        set_state(g, S_SLEEP);
        anim_set(g, P_SLEEP);
    } else {
        go_idle(g, 2, 4);
        anim_set(g, P_IDLE);
    }
    const char *demo = getenv("GECKO_DEMO");
    if (demo) {
        if (strcmp(demo, "lick") == 0) {
            set_state(g, S_LICK);
            anim_set(g, P_LICK);
        } else if (strcmp(demo, "happy") == 0) {
            set_state(g, S_HAPPY);
            anim_set(g, P_HAPPY);
        } else if (strcmp(demo, "catch") == 0) {
            fly_release(g, g->x + sinf(g->ang) * REACH, g->y - cosf(g->ang) * REACH);
            g->fly.state = FLY_LANDED;
            g->fly.h = 0;
            set_state(g, S_CATCH);
            anim_set(g, P_CATCH);
        } else if (strcmp(demo, "sleep") == 0) {
            set_state(g, S_SLEEP);
            anim_set(g, P_SLEEP);
        } else if (strcmp(demo, "walk") == 0) {
            go_wander(g);
        } else if (strchr(demo, ':')) {
            for (int i = 0; i < POSES; i++) {
                size_t n = strlen(POSE_NAME[i]);
                if (strncmp(demo, POSE_NAME[i], n) == 0 && demo[n] == ':') {
                    g->demo_pose = i;
                    g->demo_idx = LV_MIN(atoi(demo + n + 1), g->pose[i].count - 1);
                    g->an = (anim_t){ i, g->demo_idx, 0, false };
                    g->blink = 0;
                    if (i == P_CATCH) {
                        /* the fly where the tongue reaches */
                        fly_release(g, g->x + sinf(g->ang) * REACH, g->y - cosf(g->ang) * REACH);
                        g->fly.state = FLY_LANDED;
                        g->fly.h = 0;
                    }
                }
            }
        }
    }

    text_update(g, &now, true);
    build_bg(g);
    render_all(g);
    return g;
}

static void refresh(void *ctx, const struct tm *now)
{
    gk_t *g = ctx;
    if (!g) {
        return;
    }
    g->night = is_night(g, now);
    int y0 = H, y1 = 0;
    text_rows(g, &y0, &y1);
    if (text_update(g, now, false)) {
        text_rows(g, &y0, &y1);
        redraw_rows(g, y0, y1);
    }
}

static void set_aod(void *ctx, bool aod)
{
    gk_t *g = ctx;
    if (!g || g->aod == aod) {
        return;
    }
    g->aod = aod;
    struct tm now;
    aos_hal_time_now(&now);
    g->night = is_night(g, &now);
    if (aod) {
        /* the fly and the skin's name go; a gecko on the time moves off it
         * (dimmed it would sit there for good) */
        g->fly.state = FLY_OFF;
        label_show(g, NULL);
        if (g->night && g->demo_pose < 0) {
            /* at night, dimmed, it is asleep in its corner */
            g->x = BED_X;
            g->y = BED_Y;
            set_state(g, S_SLEEP);
            anim_set(g, P_SLEEP);
        } else if (in_avoid(g->x, g->y)) {
            g->x = BED_X;
            g->y = BED_Y;
        }
    } else {
        int skin = cfg_load();      /* its page may have changed it meanwhile */
        if (skin >= 0 && skin < g->skins && skin != g->skin) {
            g->skin = skin;
            skin_apply(g);
        }
        if (g->state == S_CATCH || g->state == S_CHASE) {
            go_idle(g, 1, 3);
        }
    }
    text_update(g, &now, true);
    build_bg(g);
    render_all(g);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    gk_t *g = ctx;
    if (!g || what != AOS_FACE_TOUCH_TAP || g->aod) {
        return false;
    }
    if (y > AVOID_Y0 - 6 && y < DATE_Y - 16 && x > AVOID_X0 && x < AVOID_X1) {
        /* on the time: the next skin */
        g->skin = (g->skin + 1) % g->skins;
        skin_apply(g);
        cfg_save(g->skin);
        label_show(g, _(SKIN_NAME[g->skin]));
        build_bg(g);
        render_all(g);
        return true;
    }
    if (g->fly.state != FLY_OFF && g->fly.state != FLY_LEAVE) {
        return true;                /* one fly at a time */
    }
    fly_release(g, (float)x, (float)y);
    return true;
}

static void destroy(void *ctx)
{
    gk_t *g = ctx;
    if (!g) {
        return;
    }
    for (int i = 0; i < 3; i++) {
        fc_mask_free(&g->mask[i]);
    }
#ifndef AOS_SIM_BUILTIN
    if (g->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        while ((uint32_t)aos_hal_uptime_ms() - t0 < 3) {
        }
        heap_caps_free(g->strip[0]);
        heap_caps_free(g->strip[1]);
    }
#endif
    /* the canvas goes with the face's root; its buffer is ours */
    free(g->big);
    free(g->bg);
    free(g->lut);
    free(g->pool);
    lv_free(g);
}

static bool gecko_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Gecko");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = 50;
    return true;
}

AOS_FACE_ENTRY(gecko_get);
