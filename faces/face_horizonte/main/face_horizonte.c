/*
 * AmoledOS - Horizonte: the attitude indicator of a cockpit, with the time.
 *
 * Sky and ground lean with the watch: the horizon stays level with the real
 * one, whatever way the watch is turned in its own plane (bank), and climbs
 * or sinks as its top tips away or towards you (pitch). The watch is the
 * aircraft: the nose points into the glass, the right wing to the right edge,
 * so tipping the face up to the sky is a dive, as it would be in a cockpit.
 * Since nobody reads a watch standing straight up, "level" is a reading
 * angle (35 degrees by default, the page sets it), and a tap levels the
 * instrument wherever it is held, like the knob that sets the little aircraft
 * of a real one.
 *
 * Two styles:
 *
 *   - analog: the round instrument. The disc inside pitches and banks, the
 *     ring round it only banks and carries the sky pointer, the bank scale
 *     and the orange index are on the case. Under it, a turn coordinator: a
 *     little aircraft that banks with the rate of turn the gyroscope reads,
 *     and the ball in its tube.
 *   - glass: a primary flight display. Sky and ground fill the screen, the
 *     pitch ladder has its numbers, the bank arc is at the top with the slip
 *     bar under the pointer, and at the bottom a heading tape that turns with
 *     the gyroscope, with the magenta bar of the rate of turn. The heading is
 *     relative: the watch has no compass, it counts from where it started.
 *
 * The rate of turn is the gyroscope along gravity: turning on the spot with
 * the watch in the hand, the way an aircraft turns, whatever way the watch is
 * held. A bias is learnt while it is still.
 *
 * Cheap by design: it is drawn at half resolution (face_common.h) and only
 * when something on it moved more than a fraction of a degree; a watch lying
 * still draws nothing. 12 frames a second (25 with "more fluid"). What does
 * not move is drawn once, when the face is made or the style changes: the
 * bezel, the screws and the coordinator's tube in 'base', the bank scale,
 * the aircraft symbol and the marks in 'ov' (premultiplied colour and alpha,
 * with the span of each row). A frame copies 'base', fills sky and ground
 * from a table of 2048 colours along the distance to the horizon (which is
 * also what draws the horizon line, smooth), draws the few things that move,
 * lays 'ov' over them and shows the rows that changed. Text is a mask at
 * full resolution: the time, the date, and for the tape its labels, made
 * each frame from letters rendered once.
 *
 * Settings: face_horizonte.cfg beside the face, key=value lines written by
 * its page in the portal (estilo, cielo, tierra, simbolo, hora, fecha, cero,
 * viraje, fluida). Read when the face is made, when the screen lights, and
 * every 10 s while it is lit. The level a tap sets is kept in the NVS
 * (hz_cero), until the page sets another reading angle.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "../../common/face_common.h"
#include "../../common/face_draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.horizonte"
#define CFG_FILE    "face_horizonte.cfg"
#define STEP_MS     80              /* 12.5 frames a second */
#define STEP_FLUID  40              /* 25, when the page asks for "more fluid" */
#define NPIX        (FC_SW * FC_SH)
#define DEG         (FC_PI / 180.0f)

#define LUT_N       2048            /* sky and ground: a quarter pixel a step */
#define LUT_MID     1024

/* Analog, in half-resolution pixels */
#define A_CX        92.0f
#define A_CY        94.0f
#define A_RI        64.0f           /* the disc that pitches */
#define A_RO        80.0f           /* the ring that only banks */
#define A_RB        88.0f           /* the bezel */
#define A_K         1.9f            /* pixels a degree of pitch */
#define T_CY        198.0f          /* the turn coordinator's aircraft */
#define T_BALL_Y    217.0f
#define T_WING      26.0f

/* Glass */
#define G_CX        92.0f
#define G_CY        100.0f
#define G_K         2.4f
#define G_RARC      72.0f
#define G_TAPE      192             /* first row of the heading tape */
#define G_TAPE_K    2.8f            /* pixels a degree of heading */
#define G_BOX       17              /* half the width of the heading box */

#define RATE_IDX    30.0f           /* deg/s at the marks: a person turning */

enum { ST_ANALOG = 0, ST_GLASS };

enum {
    GL_0 = 0, GL_N = 10, GL_E, GL_S, GL_W, GL_L, GL_R, GL_DEG, NGLYPH
};
static const char *const GLYPH_TXT[NGLYPH] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "N", "E", "S", "W", "L", "R", "\xC2\xB0",
};

typedef struct {
    uint8_t *a;
    int16_t  w, h;
} glyph_t;

typedef struct {
    int      style;
    uint32_t sky, ground, symbol, ctime;
    bool     date;
    bool     fluid;
    int      zero;              /* the reading angle, degrees */
    bool     turn_inv;
} cfg_t;

typedef struct {
    fc_t      fc;
    lv_obj_t *root;
    bool      aod;

    uint16_t *work;             /* the next frame */
    uint16_t *base;             /* what never moves, under everything */
    uint16_t *ovc;              /* what never moves, over everything:
                                 * premultiplied colour... */
    uint8_t  *ova;              /* ...and its alpha */
    int16_t   ov_x0[FC_SH], ov_x1[FC_SH];
    uint16_t *lut;              /* LUT_N colours along the distance to the horizon */
    glyph_t   gl[NGLYPH];
    uint8_t  *tape_prev;        /* the tape's mask last frame */
    int       built;            /* the style base and ov were made for, -1 none */

    cfg_t     cfg;
    uint32_t  cfg_ms;
    char      cfg_sig[256];

    /* the attitude, filtered */
    bool      primed;
    float     gx, gy, gz;       /* gravity, low-passed, the screen's axes */
    float     bank, bank_v;     /* degrees, a spring after the accelerometer */
    float     elev, elev_v;     /* the nose above the horizon, before the zero */
    float     zero;             /* the elevation shown as level */
    float     ball, ball_v;     /* -1..1 along the tube */
    float     bias, rate;       /* deg/s: the gyro's bias, the rate of turn */
    float     hdg;              /* relative heading, degrees */

    /* what is drawn */
    float     d_bank, d_pitch, d_turn, d_ball, d_hdg;
    bool      dirty;

    char      last_hhmm[8];
    char      last_date[24];
    uint32_t  note_until;       /* "level set" shows until then */
#ifdef AOS_SIM_BUILTIN
    bool      demo;
    float     demo_v[4];
#endif
} hz_t;

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
                return;
            }
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static void cfg_defaults(cfg_t *c)
{
    c->style = ST_ANALOG;
    c->sky = 0x2F86D9;
    c->ground = 0x8B5A2B;
    c->symbol = 0xFF9A1F;
    c->ctime = 0xFFFFFF;
    c->date = true;
    c->fluid = false;
    c->zero = 35;
    c->turn_inv = false;
}

static bool parse_hex(const char *v, uint32_t *out)
{
    if (*v == '#') {
        v++;
    }
    char *end;
    unsigned long x = strtoul(v, &end, 16);
    if (end - v != 6) {
        return false;
    }
    *out = (uint32_t)x;
    return true;
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(hz_t *h)
{
    char path[128], txt[256];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (h->cfg_sig[0] && strcmp(txt, h->cfg_sig) == 0) {
        return false;
    }
    snprintf(h->cfg_sig, sizeof(h->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &h->cfg;
    cfg_defaults(c);
    char *line = txt;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') {
            line[--n] = '\0';
        }
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            if (strcmp(k, "estilo") == 0) {
                c->style = strcmp(v, "glass") == 0 ? ST_GLASS : ST_ANALOG;
            } else if (strcmp(k, "cielo") == 0) {
                parse_hex(v, &c->sky);
            } else if (strcmp(k, "tierra") == 0) {
                parse_hex(v, &c->ground);
            } else if (strcmp(k, "simbolo") == 0) {
                parse_hex(v, &c->symbol);
            } else if (strcmp(k, "hora") == 0) {
                parse_hex(v, &c->ctime);
            } else if (strcmp(k, "fecha") == 0) {
                c->date = atoi(v) != 0;
            } else if (strcmp(k, "fluida") == 0) {
                c->fluid = atoi(v) != 0;
            } else if (strcmp(k, "cero") == 0) {
                int z = atoi(v);
                c->zero = z < 0 ? 0 : z > 80 ? 80 : z;
            } else if (strcmp(k, "viraje") == 0) {
                c->turn_inv = strcmp(v, "invertido") == 0;
            }
        }
        line = next;
    }
    return true;
}

/* The level: a tap's, kept in the NVS with the reading angle the page had
 * then, or the page's when it has set another since. */
static void zero_load(hz_t *h)
{
    int32_t z, page;
    if (aos_hal_pref_get_i32("hz_cero", &z) && aos_hal_pref_get_i32("hz_pcero", &page)
        && page == h->cfg.zero) {
        h->zero = z / 10.0f;
    } else {
        h->zero = -(float)h->cfg.zero;
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing helpers                                                            */
/* -------------------------------------------------------------------------- */

static inline uint16_t add565(uint16_t a, uint16_t b)
{
    uint32_t r = (uint32_t)(a & 0xF800) + (b & 0xF800);
    uint32_t g = (uint32_t)(a & 0x07E0) + (b & 0x07E0);
    uint32_t bl = (uint32_t)(a & 0x001F) + (b & 0x001F);
    if (r > 0xF800) r = 0xF800;
    if (g > 0x07E0) g = 0x07E0;
    if (bl > 0x001F) bl = 0x001F;
    return (uint16_t)(r | g | bl);
}

/* the sky and the ground, along the distance to the horizon (a quarter of a
 * pixel a step, sky negative), with the horizon line in it */
static void build_lut(hz_t *h)
{
    uint16_t sky = fc_hex(h->cfg.sky), gnd = fc_hex(h->cfg.ground);
    uint16_t sky_hi = fd_light(sky, 0.22f), sky_lo = fd_dark(sky, 0.45f);
    uint16_t gnd_hi = fd_light(gnd, 0.10f), gnd_lo = fd_dark(gnd, 0.45f);
    uint16_t white = fc_hex(0xFFFFFF);
    for (int i = 0; i < LUT_N; i++) {
        float s = (i - LUT_MID) / 4.0f + 0.125f;
        uint16_t c = s < 0 ? fd_lerp(sky_hi, sky_lo, LV_MIN(1.0f, -s / 120.0f))
                           : fd_lerp(gnd_hi, gnd_lo, LV_MIN(1.0f, s / 120.0f));
        float a = (1.25f - fabsf(s)) / 0.7f;
        if (a > 0) {
            c = fc_mix(c, white, (uint32_t)(LV_MIN(1.0f, a) * 255));
        }
        h->lut[i] = c;
    }
}

/* Fills with sky and ground the pixels between radii r_lo and r_hi of
 * (cx, cy) (r_hi < 0: whole rows y0..y1), the horizon at 'off' pixels along
 * 'down' = (sb, cb). */
static void fill(hz_t *h, int y0, int y1, float cx, float cy, float r_lo, float r_hi,
                 float sb, float cb, float off)
{
    const uint16_t *lut = h->lut;
    int32_t ds = (int32_t)(sb * 4 * 65536);
    for (int y = LV_MAX(0, y0); y < LV_MIN(FC_SH, y1); y++) {
        float dy = y + 0.5f - cy;
        int spans[2][2];
        int ns = 0;
        if (r_hi < 0) {
            spans[0][0] = 0;
            spans[0][1] = FC_SW;
            ns = 1;
        } else {
            if (fabsf(dy) >= r_hi) {
                continue;
            }
            float ho = sqrtf(r_hi * r_hi - dy * dy);
            int a0 = LV_MAX(0, (int)floorf(cx - ho - 0.5f)), a1 = LV_MIN(FC_SW, (int)ceilf(cx + ho + 0.5f));
            if (r_lo > 0 && fabsf(dy) < r_lo) {
                float hi = sqrtf(r_lo * r_lo - dy * dy);
                int b0 = (int)ceilf(cx - hi + 0.5f), b1 = (int)floorf(cx + hi - 0.5f);
                spans[0][0] = a0; spans[0][1] = LV_MAX(a0, b0);
                spans[1][0] = LV_MIN(a1, b1); spans[1][1] = a1;
                ns = 2;
            } else {
                spans[0][0] = a0;
                spans[0][1] = a1;
                ns = 1;
            }
        }
        float srow = (0.5f - cx) * sb + dy * cb - off;
        int32_t s0 = (int32_t)(srow * 4 * 65536) + (LUT_MID << 16);
        uint16_t *row = h->work + y * FC_SW;
        for (int k = 0; k < ns; k++) {
            int32_t s = s0 + spans[k][0] * ds;
            for (int x = spans[k][0]; x < spans[k][1]; x++, s += ds) {
                int i = s >> 16;
                row[x] = lut[i < 0 ? 0 : i >= LUT_N ? LUT_N - 1 : i];
            }
        }
    }
}

/* A glyph rendered once at full resolution, drawn turned into the scene:
 * centred on (cx, cy), its baseline along (rx, ry). */
static void glyph_turned(uint16_t *b, const glyph_t *g, float cx, float cy,
                         float rx, float ry, uint16_t col)
{
    if (!g->a) {
        return;
    }
    float ext = sqrtf((float)(g->w * g->w + g->h * g->h)) * 0.25f + 1;
    int x0 = LV_MAX(0, (int)(cx - ext)), x1 = LV_MIN(FC_SW, (int)(cx + ext) + 1);
    int y0 = LV_MAX(0, (int)(cy - ext)), y1 = LV_MIN(FC_SH, (int)(cy + ext) + 1);
    float hw = g->w * 0.5f, hh = g->h * 0.5f;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f - cx, py = y + 0.5f - cy;
            float u = (px * rx + py * ry) * 2 + hw;
            float v = (-px * ry + py * rx) * 2 + hh;
            uint32_t acc = 0;
            for (int j = 0; j < 2; j++) {
                int sy = (int)(v - 0.5f + j);
                if (sy < 0 || sy >= g->h) continue;
                for (int i = 0; i < 2; i++) {
                    int sx = (int)(u - 0.5f + i);
                    if (sx < 0 || sx >= g->w) continue;
                    acc += g->a[sy * g->w + sx];
                }
            }
            if (acc) {
                fd_px(b, x, y, col, LV_MIN(255, acc / 3));
            }
        }
    }
}

static int glyph_of(char ch)
{
    if (ch >= '0' && ch <= '9') return GL_0 + (ch - '0');
    switch (ch) {
    case 'N': return GL_N;
    case 'E': return GL_E;
    case 'S': return GL_S;
    case 'W': return GL_W;
    case 'L': return GL_L;
    case 'R': return GL_R;
    case 'o': return GL_DEG;
    default:  return -1;
    }
}

/* full-resolution width of a string of glyphs ('o' is the degree sign) */
static int text_w(const hz_t *h, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        int g = glyph_of(*s);
        if (g >= 0 && h->gl[g].a) {
            w += h->gl[g].w - 3;
        }
    }
    return w;
}

static void text_turned(hz_t *h, const char *s, float cx, float cy, float rx, float ry,
                        uint16_t col)
{
    float x = -text_w(h, s) * 0.25f;        /* half-resolution, from the centre */
    for (; *s; s++) {
        int g = glyph_of(*s);
        if (g < 0 || !h->gl[g].a) continue;
        float adv = (h->gl[g].w - 3) * 0.5f;
        float c = x + adv * 0.5f;
        glyph_turned(h->work, &h->gl[g], cx + c * rx, cy + c * ry, rx, ry, col);
        x += adv;
    }
}

/* into a mask, at full resolution, the alpha kept at the brighter */
static void text_mask(hz_t *h, fc_mask_t *m, const char *s, int cx, int cy)
{
    int x = cx - text_w(h, s) / 2;
    for (; *s; s++) {
        int gi = glyph_of(*s);
        if (gi < 0 || !h->gl[gi].a) continue;
        const glyph_t *g = &h->gl[gi];
        int ox = x - m->x - 1, oy = cy - g->h / 2 - m->y;
        for (int y = 0; y < g->h; y++) {
            int my = oy + y;
            if (my < 0 || my >= m->h) continue;
            for (int i = 0; i < g->w; i++) {
                int mx = ox + i;
                if (mx < 0 || mx >= m->w) continue;
                uint8_t v = g->a[y * g->w + i];
                uint8_t *d = &m->a[my * m->w + mx];
                if (v > *d) *d = v;
            }
        }
        x += g->w - 3;
    }
}

/* -------------------------------------------------------------------------- */
/* What never moves                                                           */
/* -------------------------------------------------------------------------- */

/* The overlay is drawn twice with the same shapes: in colour over black into
 * ovc (which leaves it premultiplied) and in white over black into 'w', whose
 * green is the alpha. */
typedef struct {
    uint16_t *c, *w;
} ov_t;

static void ov_line(ov_t *o, float x0, float y0, float x1, float y1, float wd, uint16_t c)
{
    fd_line(o->c, x0, y0, x1, y1, wd, c, 255);
    fd_line(o->w, x0, y0, x1, y1, wd, 0xFFFF, 255);
}

static void ov_tri(ov_t *o, float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c)
{
    fd_tri(o->c, x0, y0, x1, y1, x2, y2, c, 255);
    fd_tri(o->w, x0, y0, x1, y1, x2, y2, 0xFFFF, 255);
}

static void ov_rect(ov_t *o, int x0, int y0, int x1, int y1, uint16_t c)
{
    fd_rect(o->c, x0, y0, x1, y1, c, 255);
    fd_rect(o->w, x0, y0, x1, y1, 0xFFFF, 255);
}

/* a ring of width 'wd' at radius r, soft both sides */
static void ov_ring(ov_t *o, float cx, float cy, float r, float wd, uint16_t c)
{
    int y0 = LV_MAX(0, (int)(cy - r - wd)), y1 = LV_MIN(FC_SH, (int)(cy + r + wd) + 1);
    int x0 = LV_MAX(0, (int)(cx - r - wd)), x1 = LV_MIN(FC_SW, (int)(cx + r + wd) + 1);
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float d = fabsf(hypotf(x + 0.5f - cx, y + 0.5f - cy) - r);
            float a = wd * 0.5f + 0.5f - d;
            if (a > 0) {
                uint32_t al = (uint32_t)(LV_MIN(1.0f, a) * 255);
                fd_px(o->c, x, y, c, al);
                fd_px(o->w, x, y, 0xFFFF, al);
            }
        }
    }
}

/* a mark of the bank scale: from r0 to r1 at 'deg' from the top, clockwise */
static void ov_tick(ov_t *o, float cx, float cy, float deg, float r0, float r1, float wd, uint16_t c)
{
    float s = sinf(deg * DEG), co = cosf(deg * DEG);
    ov_line(o, cx + s * r0, cy - co * r0, cx + s * r1, cy - co * r1, wd, c);
}

/* a triangle with its tip at radius r_tip and its base at r_base, 'deg' from
 * the top, 'half' wide each side of the base */
static void ov_pointer(ov_t *o, float cx, float cy, float deg, float r_tip, float r_base,
                       float half, uint16_t c)
{
    float s = sinf(deg * DEG), co = cosf(deg * DEG);
    float tx = cx + s * r_tip, ty = cy - co * r_tip;
    float bx = cx + s * r_base, by = cy - co * r_base;
    ov_tri(o, tx, ty, bx + co * half, by + s * half, bx - co * half, by - s * half, c);
}

/* the aircraft: two wings with their ends down, the time between them */
static void ov_symbol(ov_t *o, float cx, float cy, float in, float out, float drop, uint16_t c)
{
    uint16_t edge = fc_hex(0x000000);
    for (int side = -1; side <= 1; side += 2) {
        float xi = cx + side * in, xo = cx + side * out;
        ov_line(o, xo, cy, xi, cy, 5.0f, edge);
        ov_line(o, xi, cy, xi, cy + drop, 5.0f, edge);
        ov_line(o, xo, cy, xi, cy, 3.0f, c);
        ov_line(o, xi, cy, xi, cy + drop, 3.0f, c);
    }
}

static void build_analog(hz_t *h, ov_t *o)
{
    uint16_t *b = h->base;
    uint16_t white = fc_hex(0xF2F2F2), black = fc_hex(0x000000);
    uint16_t sym = fc_hex(h->cfg.symbol);

    /* the bezel: dark metal, lit from the top left */
    uint16_t lo = fc_hex(0x16171A), hi = fc_hex(0x5E6268);
    for (int y = 0; y < FC_SH; y++) {
        for (int x = 0; x < FC_SW; x++) {
            float dx = x + 0.5f - A_CX, dy = y + 0.5f - A_CY;
            float r = hypotf(dx, dy);
            if (r < A_RO - 1 || r > A_RB + 1) continue;
            float lit = 0.5f + 0.5f * (-(dx + dy) / (r * 1.4142f));
            float bevel = 1.0f - fabsf(r - (A_RO + A_RB) * 0.5f) / ((A_RB - A_RO) * 0.5f);
            uint16_t c = fd_lerp(lo, hi, lit * (0.35f + 0.65f * LV_MAX(0.0f, bevel)));
            float a = LV_MIN(1.0f, A_RB + 0.5f - r);
            fd_px(b, x, y, c, (uint32_t)(LV_MAX(0.0f, a) * 255));
        }
    }
    /* four screws in the corners of the panel */
    static const float SC[4][2] = { { 22, 24 }, { 162, 24 }, { 22, 166 }, { 162, 166 } };
    for (int i = 0; i < 4; i++) {
        float x = SC[i][0], y = SC[i][1];
        fd_circle(b, x, y, 5.2f, fc_hex(0x2A2C30), 255);
        fd_circle(b, x - 0.8f, y - 0.8f, 4.0f, fc_hex(0x484B51), 255);
        float a = 0.6f + i * 0.9f;
        fd_line(b, x - cosf(a) * 3.4f, y - sinf(a) * 3.4f, x + cosf(a) * 3.4f, y + sinf(a) * 3.4f,
                1.3f, fc_hex(0x141518), 255);
    }
    /* the coordinator's tube: glass, its liquid lit */
    fd_line(b, A_CX - 24, T_BALL_Y, A_CX + 24, T_BALL_Y, 10.0f, fc_hex(0x2C2F34), 255);
    fd_line(b, A_CX - 24, T_BALL_Y, A_CX + 24, T_BALL_Y, 8.0f, fc_hex(0xB8BEC6), 255);
    fd_line(b, A_CX - 22, T_BALL_Y - 2.2f, A_CX + 22, T_BALL_Y - 2.2f, 1.2f, fc_hex(0xE4E8EC), 180);

    /* over everything: the seams, the bank scale, the index, the aircraft */
    ov_ring(o, A_CX, A_CY, A_RI + 0.5f, 1.6f, fc_hex(0x0A0A0A));
    ov_ring(o, A_CX, A_CY, A_RO + 0.3f, 2.2f, black);
    static const float TK[] = { 10, 20, 30, 60, 90 };
    for (int i = 0; i < 5; i++) {
        bool big = TK[i] == 30 || TK[i] == 60 || TK[i] == 90;
        for (int side = -1; side <= 1; side += 2) {
            ov_tick(o, A_CX, A_CY, side * TK[i], A_RO - (big ? 13 : 8), A_RO - 1, big ? 2.4f : 1.6f, white);
        }
    }
    for (int side = -1; side <= 1; side += 2) {
        ov_pointer(o, A_CX, A_CY, side * 45.0f, A_RO - 7, A_RO - 1, 2.4f, white);
    }
    ov_pointer(o, A_CX, A_CY, 0, A_RO - 8, A_RO + 1, 4.6f, sym);
    ov_symbol(o, A_CX, A_CY, 37, A_RI - 5, 4, sym);

    /* the coordinator: level marks and the rate marks (a wing down) */
    for (int side = -1; side <= 1; side += 2) {
        ov_line(o, A_CX + side * 30, T_CY, A_CX + side * 38, T_CY, 2.0f, white);
        float c = cosf(20 * DEG), s = sinf(20 * DEG);
        ov_line(o, A_CX + side * c * 30, T_CY + s * 30, A_CX + side * c * 38, T_CY + s * 38, 2.0f, white);
    }
    for (int side = -1; side <= 1; side += 2) {
        ov_line(o, A_CX + side * 5.5f, T_BALL_Y - 4.5f, A_CX + side * 5.5f, T_BALL_Y + 4.5f, 1.0f,
                fc_hex(0x202226));
    }
}

static void build_glass(hz_t *h, ov_t *o)
{
    uint16_t *b = h->base;
    uint16_t white = fc_hex(0xF4F4F4), black = fc_hex(0x000000);
    uint16_t sym = fc_hex(h->cfg.symbol);

    /* the tape's band */
    fd_rect(b, 0, G_TAPE, FC_SW, FC_SH, fc_hex(0x0D1014), 255);
    fd_rect(b, 0, G_TAPE, FC_SW, G_TAPE + 1, fc_hex(0x3A4048), 255);

    /* the bank arc, its marks and the zero index */
    for (int d = -60; d < 60; d += 3) {
        float a0 = d * DEG, a1 = (d + 3) * DEG;
        ov_line(o, G_CX + sinf(a0) * G_RARC, G_CY - cosf(a0) * G_RARC,
                G_CX + sinf(a1) * G_RARC, G_CY - cosf(a1) * G_RARC, 1.4f, white);
    }
    static const float TK[] = { 10, 20, 30, 60 };
    for (int i = 0; i < 4; i++) {
        bool big = TK[i] == 30 || TK[i] == 60;
        for (int side = -1; side <= 1; side += 2) {
            ov_tick(o, G_CX, G_CY, side * TK[i], G_RARC, G_RARC + (big ? 9 : 5), 1.6f, white);
        }
    }
    for (int side = -1; side <= 1; side += 2) {
        ov_pointer(o, G_CX, G_CY, side * 45.0f, G_RARC + 0.5f, G_RARC + 5, 2.2f, white);
    }
    ov_pointer(o, G_CX, G_CY, 0, G_RARC + 1, G_RARC + 8, 4.2f, white);

    /* the aircraft */
    ov_symbol(o, G_CX, G_CY, 37, 68, 6, sym);

    /* the heading box, its pointer, the rate marks */
    ov_rect(o, (int)G_CX - G_BOX - 1, G_TAPE - 1, (int)G_CX + G_BOX + 1, G_TAPE + 13, white);
    ov_rect(o, (int)G_CX - G_BOX, G_TAPE, (int)G_CX + G_BOX, G_TAPE + 12, black);
    ov_tri(o, G_CX - 3, G_TAPE + 13, G_CX + 3, G_TAPE + 13, G_CX, G_TAPE + 17, white);
    for (int side = -1; side <= 1; side += 2) {
        float x = G_CX + side * (G_BOX + 30);
        ov_line(o, x, G_TAPE + 1, x, G_TAPE + 6, 1.4f, white);
    }
}

/* The parts that never move, for the style in the settings. */
static void build(hz_t *h)
{
    memset(h->base, 0, NPIX * sizeof(uint16_t));
    memset(h->ovc, 0, NPIX * sizeof(uint16_t));
    uint16_t *w = calloc(NPIX, sizeof(uint16_t));
    if (!w) {
        memset(h->ova, 0, NPIX);
        h->built = h->cfg.style;
        return;
    }
    ov_t o = { h->ovc, w };
    if (h->cfg.style == ST_GLASS) {
        build_glass(h, &o);
    } else {
        build_analog(h, &o);
    }
    for (int y = 0; y < FC_SH; y++) {
        int x0 = FC_SW, x1 = 0;
        for (int x = 0; x < FC_SW; x++) {
            int i = y * FC_SW + x;
            uint32_t g = (w[i] >> 5) & 0x3F;
            h->ova[i] = (uint8_t)(g * 255 / 63);
            if (g) {
                if (x < x0) x0 = x;
                x1 = x + 1;
            }
        }
        h->ov_x0[y] = (int16_t)x0;
        h->ov_x1[y] = (int16_t)x1;
    }
    free(w);
    build_lut(h);
    h->built = h->cfg.style;
}

static void overlay(hz_t *h)
{
    for (int y = 0; y < FC_SH; y++) {
        int i = y * FC_SW + h->ov_x0[y], e = y * FC_SW + h->ov_x1[y];
        for (; i < e; i++) {
            uint32_t a = h->ova[i];
            if (!a) continue;
            h->work[i] = a > 250 ? h->ovc[i] : add565(h->ovc[i], fc_scale(h->work[i], 255 - a));
        }
    }
}

/* -------------------------------------------------------------------------- */
/* What moves                                                                 */
/* -------------------------------------------------------------------------- */

static float pitch_now(const hz_t *h)
{
    float p = h->elev - h->zero;
    return p < -85 ? -85 : p > 85 ? 85 : p;
}

static float turn_angle(const hz_t *h)
{
    float t = h->rate / RATE_IDX;
    t = t < -1.5f ? -1.5f : t > 1.5f ? 1.5f : t;
    return t * 20.0f;
}

/* the pitch ladder: every 'step' degrees, numbered every ten, within 'clip'
 * of the centre */
static void ladder(hz_t *h, float cx, float cy, float k, float off, float sb, float cb,
                   float step, int maxdeg, float clip, float wide, bool numbers)
{
    float rx = cb, ry = -sb;            /* along the horizon */
    uint16_t white = fc_hex(0xFFFFFF);
    int n = (int)(maxdeg / step + 0.5f);
    for (int i = -n; i <= n; i++) {
        if (i == 0) continue;
        float a = i * step;
        float v = off - a * k;          /* along 'down' from the centre */
        float mx = cx + sb * v, my = cy + cb * v;
        if (fabsf(v) > clip) continue;
        bool ten = fmodf(fabsf(a), 10.0f) < 0.01f;
        bool five = !ten && fmodf(fabsf(a), 5.0f) < 0.01f;
        float hw = ten ? wide : five ? wide * 0.5f : wide * 0.25f;
        fd_line(h->work, mx - rx * hw, my - ry * hw, mx + rx * hw, my + ry * hw,
                ten ? 1.6f : 1.3f, white, 255);
        if (ten && numbers) {
            char s[4];
            snprintf(s, sizeof(s), "%d", (int)fabsf(a));
            for (int side = -1; side <= 1; side += 2) {
                float u = side * (hw + 8.5f);
                float nx = mx + rx * u, ny = my + ry * u;
                if (fabsf(nx - cx) < 36 && fabsf(ny - cy) < 13) {
                    continue;       /* under the time: its halo would not save it */
                }
                text_turned(h, s, nx, ny, rx, ry, white);
            }
        }
    }
}

static void draw_analog(hz_t *h)
{
    float b = h->bank * DEG, sb = sinf(b), cb = cosf(b);
    float off = pitch_now(h) * A_K;
    uint16_t white = fc_hex(0xF4F4F4);

    fill(h, (int)(A_CY - A_RI - 1), (int)(A_CY + A_RI + 2), A_CX, A_CY, 0, A_RI + 1, sb, cb, off);
    ladder(h, A_CX, A_CY, A_K, off, sb, cb, 5, 30, A_RI - 8, 16, true);
    /* the ring banks without pitching; it also covers the ladder's ends */
    fill(h, (int)(A_CY - A_RO - 1), (int)(A_CY + A_RO + 2), A_CX, A_CY, A_RI + 1, A_RO + 1, sb, cb, 0);
    /* the sky pointer, on the ring, towards the sky */
    float ux = -sb, uy = -cb;
    float tx = A_CX + ux * (A_RI + 9), ty = A_CY + uy * (A_RI + 9);
    float bx = A_CX + ux * (A_RI + 1.5f), by = A_CY + uy * (A_RI + 1.5f);
    fd_tri(h->work, tx, ty, bx + cb * 4.5f, by - sb * 4.5f, bx - cb * 4.5f, by + sb * 4.5f, white, 255);

    /* the coordinator's aircraft, banked by the rate of turn */
    float t = turn_angle(h) * DEG, st = sinf(t), ct = cosf(t);
    fd_line(h->work, A_CX - ct * T_WING, T_CY - st * T_WING, A_CX + ct * T_WING, T_CY + st * T_WING,
            2.6f, white, 255);
    fd_circle(h->work, A_CX, T_CY, 4.2f, white, 255);
    fd_line(h->work, A_CX + st * 3, T_CY - ct * 3, A_CX + st * 8, T_CY - ct * 8, 2.0f, white, 255);
    /* the ball */
    float x = A_CX + h->ball * 19.0f;
    fd_circle(h->work, x, T_BALL_Y, 3.6f, fc_hex(0x0A0A0C), 255);
    fd_circle(h->work, x - 1.1f, T_BALL_Y - 1.1f, 1.0f, fc_hex(0x6A6E76), 200);
}

static void draw_glass(hz_t *h)
{
    float b = h->bank * DEG, sb = sinf(b), cb = cosf(b);
    float off = pitch_now(h) * G_K;
    uint16_t white = fc_hex(0xF4F4F4);

    fill(h, 0, G_TAPE, G_CX, G_CY, 0, -1, sb, cb, off);
    ladder(h, G_CX, G_CY, G_K, off, sb, cb, 2.5f, 90, 58, 20, true);

    /* the roll pointer, and the slip bar under it */
    float ux = -sb, uy = -cb;
    float tx = G_CX + ux * (G_RARC - 1), ty = G_CY + uy * (G_RARC - 1);
    float bx = G_CX + ux * (G_RARC - 9), by = G_CY + uy * (G_RARC - 9);
    fd_tri(h->work, tx, ty, bx + cb * 5, by - sb * 5, bx - cb * 5, by + sb * 5, white, 255);
    float sl = h->ball * 7.0f;
    float cx = G_CX + ux * (G_RARC - 12) + cb * sl, cy = G_CY + uy * (G_RARC - 12) - sb * sl;
    fd_line(h->work, cx - cb * 5, cy + sb * 5, cx + cb * 5, cy - sb * 5, 2.6f, white, 255);

    /* the tape: a mark every 5 degrees, longer every 10 */
    uint16_t mark = fc_hex(0xD8DCE2);
    int first = (int)floorf((h->hdg - 36) / 5.0f) * 5;
    for (int d = first; d <= h->hdg + 36; d += 5) {
        float x = G_CX + (d - h->hdg) * G_TAPE_K;
        bool ten = ((d % 10) + 10) % 10 == 0;
        fd_line(h->work, x, G_TAPE + (ten ? 3 : 6), x, G_TAPE + 10, 1.2f, mark, 255);
    }
    /* the rate of turn, magenta, from the box outwards */
    float t = h->rate / RATE_IDX * 30.0f;
    t = t < -46 ? -46 : t > 46 ? 46 : t;
    if (fabsf(t) > 0.6f) {
        float x0 = G_CX + (t > 0 ? G_BOX + 1 : -G_BOX - 1);
        fd_line(h->work, x0, G_TAPE + 3, x0 + t, G_TAPE + 3, 2.4f, fc_hex(0xFF3CD2), 255);
    }
}

/* The tape's labels and the heading in its box: a mask at full resolution,
 * made from the letters each frame. Returns whether it changed. */
static bool tape_mask(hz_t *h)
{
    fc_mask_t *m = &h->fc.mask[2];
    if (!m->a) {
        return false;
    }
    memset(m->a, 0, (size_t)m->w * m->h);
    int y_lab = 2 * (G_TAPE + 18) + 2;
    int first = (int)floorf((h->hdg - 40) / 30.0f) * 30;
    for (int d = first; d <= h->hdg + 40; d += 30) {
        int x = (int)floorf(2 * (G_CX + (d - h->hdg) * G_TAPE_K) + 0.5f);
        if (x < 14 || x > FC_W - 14) continue;
        if (abs(x - FC_W / 2) < 2 * G_BOX + 10) continue;   /* under the box */
        int dd = ((d % 360) + 360) % 360;
        char s[4];
        if (dd % 90 == 0) {
            s[0] = "NESW"[dd / 90];
            s[1] = '\0';
        } else {
            snprintf(s, sizeof(s), "%d", dd / 10);
        }
        text_mask(h, m, s, x, y_lab);
    }
    int hd = ((int)floorf(h->hdg + 0.5f) % 360 + 360) % 360;
    char s[8];
    snprintf(s, sizeof(s), "%03do", hd == 0 ? 360 : hd);
    text_mask(h, m, s, FC_W / 2, 2 * G_TAPE + 13);
    size_t n = (size_t)m->w * m->h;
    bool changed = memcmp(h->tape_prev, m->a, n) != 0;
    memcpy(h->tape_prev, m->a, n);
    return changed;
}

static void render(hz_t *h)
{
    if (h->built != h->cfg.style) {
        build(h);
    }
    memcpy(h->work, h->base, NPIX * sizeof(uint16_t));
    bool tape = false;
    if (h->cfg.style == ST_GLASS) {
        draw_glass(h);
        tape = tape_mask(h);
    } else {
        draw_analog(h);
    }
    overlay(h);
    fd_show(&h->fc, h->work);
    if (tape) {
        fc_present(&h->fc, 0, G_TAPE, FC_SW, FC_SH);
    }
    h->d_bank = h->bank;
    h->d_pitch = pitch_now(h);
    h->d_turn = turn_angle(h);
    h->d_ball = h->ball;
    h->d_hdg = h->hdg;
    h->dirty = false;
}

/* dimmed: black, the time, the aircraft in grey */
static void render_aod(hz_t *h)
{
    memset(h->work, 0, NPIX * sizeof(uint16_t));
    bool glass = h->cfg.style == ST_GLASS;
    float cx = glass ? G_CX : A_CX, cy = glass ? G_CY : A_CY;
    float out = glass ? 68 : A_RI - 5, drop = glass ? 6 : 4;
    uint16_t c = fc_hex(0x4A4A4A);
    for (int side = -1; side <= 1; side += 2) {
        float xi = cx + side * 37, xo = cx + side * out;
        fd_line(h->work, xo, cy, xi, cy, 2.4f, c, 255);
        fd_line(h->work, xi, cy, xi, cy + drop, 2.4f, c, 255);
    }
    fd_show(&h->fc, h->work);
    h->dirty = true;
}

/* -------------------------------------------------------------------------- */
/* Text                                                                       */
/* -------------------------------------------------------------------------- */

static void mask_replace(hz_t *h, int i, const char *txt, const lv_font_t *font, float scale,
                         int cx, int cy, uint16_t col, bool shadow)
{
    fc_mask_t old = h->fc.mask[i];
    h->fc.mask[i].a = NULL;
    fc_mask_text(&h->fc.mask[i], h->root, txt, font, scale, cx, cy, col, shadow);
    fc_present_mask(&h->fc, &old);
    free(old.a);
    fc_present_mask(&h->fc, &h->fc.mask[i]);
}

static void mask_clear(hz_t *h, int i)
{
    fc_mask_t old = h->fc.mask[i];
    h->fc.mask[i].a = NULL;
    h->fc.mask[i].w = h->fc.mask[i].h = 0;
    fc_present_mask(&h->fc, &old);
    free(old.a);
}

/* the masks that belong to a style: the tape's, or the coordinator's L and R */
static void style_masks(hz_t *h)
{
    mask_clear(h, 2);
    if (h->aod) {
        return;
    }
    fc_mask_t *m = &h->fc.mask[2];
    m->color = fc_hex(0xF4F4F4);
    m->shadow = false;
    if (h->cfg.style == ST_GLASS) {
        m->x = 0;
        m->y = 2 * G_TAPE + 2;
        m->w = FC_W;
        m->h = FC_H - m->y;
    } else {
        m->x = 0;
        m->y = 2 * (int)T_CY + 4;
        m->w = FC_W;
        m->h = 30;
    }
    m->a = calloc((size_t)m->w * m->h, 1);
    free(h->tape_prev);
    h->tape_prev = calloc((size_t)m->w * m->h, 1);
    if (!m->a || !h->tape_prev) {
        free(m->a);
        m->a = NULL;
        m->w = m->h = 0;
        return;
    }
    if (h->cfg.style == ST_ANALOG) {
        int y = 2 * (int)T_CY + 18;
        text_mask(h, m, "L", 2 * (int)(A_CX - 45), y);
        text_mask(h, m, "R", 2 * (int)(A_CX + 45), y);
        fc_present_mask(&h->fc, m);
    }
}

static void text(hz_t *h, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now.tm_hour, now.tm_min);
    if (h->cfg.date) {
        snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);
    } else {
        date[0] = '\0';
    }
    bool glass = h->cfg.style == ST_GLASS;
    int cy = 2 * (int)(glass ? G_CY : A_CY);
    uint16_t tc = h->aod ? fc_hex(0x9A9A9A) : fc_hex(h->cfg.ctime);
    uint16_t dc = h->aod ? fc_hex(0x6A6A6A) : fc_hex(0xE8E8E8);
    if (force || strcmp(hhmm, h->last_hhmm) != 0) {
        snprintf(h->last_hhmm, sizeof(h->last_hhmm), "%s", hhmm);
        mask_replace(h, 0, hhmm, aos_font_huge, 0.86f, FC_W / 2, cy + 1, tc, !h->aod);
    }
    if (force || strcmp(date, h->last_date) != 0) {
        snprintf(h->last_date, sizeof(h->last_date), "%s", date);
        /* glass: above the bank arc; analog: engraved on the bezel */
        int dy = glass ? 26 : 2 * (int)(A_CY + (A_RO + A_RB) / 2) + 1;
        mask_replace(h, 1, date, aos_font_small, 1.0f, FC_W / 2, dy, dc, !h->aod);
    }
}

/* -------------------------------------------------------------------------- */
/* The sensors                                                                */
/* -------------------------------------------------------------------------- */

static float wrap180(float a)
{
    while (a > 180) a -= 360;
    while (a < -180) a += 360;
    return a;
}

/* a critically damped spring after 'target', the feel of a gyro instrument */
static void spring(float *x, float *v, float target, float dt, float w, bool wrap)
{
    int n = (int)(dt / 0.02f) + 1;
    float h = dt / n;
    for (int i = 0; i < n; i++) {
        float e = target - *x;
        if (wrap) e = wrap180(e);
        *v += (w * w * e - 2 * w * *v) * h;
        *x += *v * h;
    }
    if (wrap) *x = wrap180(*x);
}

static void sense(hz_t *h, float dt)
{
    float x, y, z;
    if (!aos_watchface_gravity(&x, &y, &z)) {
        x = 0;
        y = 1;
        z = -sinf(h->cfg.zero * DEG);
    }
    if (!h->primed) {
        h->gx = x; h->gy = y; h->gz = z;
    }
    float k = 1.0f - expf(-dt / 0.10f);
    h->gx += (x - h->gx) * k;
    h->gy += (y - h->gy) * k;
    h->gz += (z - h->gz) * k;
    float n = sqrtf(h->gx * h->gx + h->gy * h->gy + h->gz * h->gz);
    if (n > 0.3f) {
        float s = -h->gz / n;
        float elev = asinf(s < -1 ? -1 : s > 1 ? 1 : s) / DEG;
        float horiz = hypotf(h->gx, h->gy) / n;
        /* lying flat, the bank means nothing: it stays where it was */
        float bank = horiz > 0.12f ? atan2f(h->gx, h->gy) / DEG : h->bank;
        if (!h->primed) {
            h->bank = bank;
            h->elev = elev;
        }
        spring(&h->bank, &h->bank_v, bank, dt, 7.0f, true);
        spring(&h->elev, &h->elev_v, elev, dt, 7.0f, false);
        /* the ball sits where the tube's curve holds it against the side
         * force, the raw one: a jolt of the hand sends it off */
        float side = x / LV_MAX(0.35f, fabsf(y) + fabsf(z) * 0.5f);
        float tgt = side * 1.4f;
        tgt = tgt < -1 ? -1 : tgt > 1 ? 1 : tgt;
        float w = 6.0f, a = (w * w * (tgt - h->ball) - 2 * 0.35f * w * h->ball_v);
        h->ball_v += a * dt;
        h->ball += h->ball_v * dt;
        if (h->ball < -1) { h->ball = -1; h->ball_v *= -0.3f; }
        if (h->ball > 1)  { h->ball = 1;  h->ball_v *= -0.3f; }
    }

    /* the rate of turn: the gyroscope along gravity (the dot product is the
     * same in the board's axes as in any other) */
    aos_imu_t imu;
    if (aos_hal_imu_read(&imu)) {
        float an = sqrtf(imu.ax * imu.ax + imu.ay * imu.ay + imu.az * imu.az);
        if (an > 0.3f) {
            float yaw = (imu.ax * imu.gx + imu.ay * imu.gy + imu.az * imu.gz) / an;
            if (h->cfg.turn_inv) yaw = -yaw;
            float r = yaw - h->bias;
            if (fabsf(r) < 2.5f) {
                h->bias += r * LV_MIN(1.0f, dt / 8.0f);     /* still: learn */
            }
            if (!h->primed) h->rate = 0;
            h->rate += (r - h->rate) * (1.0f - expf(-dt / 0.35f));
            if (fabsf(r) > 1.0f) {
                h->hdg = fmodf(h->hdg + r * dt + 360.0f, 360.0f);
            }
        }
    }
    h->primed = true;
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static void apply_cfg(hz_t *h)
{
    zero_load(h);
    h->built = -1;
    build(h);
    style_masks(h);
    text(h, true);
    h->dirty = true;
}

static bool moved(const hz_t *h)
{
    if (h->dirty) return true;
    if (fabsf(wrap180(h->bank - h->d_bank)) > 0.35f) return true;
    if (fabsf(pitch_now(h) - h->d_pitch) > 0.35f) return true;
    if (fabsf(turn_angle(h) - h->d_turn) > 0.5f) return true;
    if (fabsf(h->ball - h->d_ball) > 0.03f) return true;
    if (h->cfg.style == ST_GLASS && fabsf(wrap180(h->hdg - h->d_hdg)) > 0.3f) return true;
    return false;
}

static void frame(void *ctx, uint32_t dt_ms)
{
    hz_t *h = ctx;
    if (!h || h->aod) {
        return;
    }
    float dt = LV_MIN(dt_ms, 250) / 1000.0f;
#ifdef AOS_SIM_BUILTIN
    if (h->demo) {
        h->bank = h->demo_v[0];
        h->elev = h->demo_v[1] + h->zero;
        h->rate = h->demo_v[2];
        h->hdg = h->demo_v[3];
        h->ball = LV_MAX(-1.0f, LV_MIN(1.0f, sinf(h->bank * DEG) * 1.4f));
    } else
#endif
    sense(h, dt);
    if (h->note_until && (int32_t)((uint32_t)aos_hal_uptime_ms() - h->note_until) > 0) {
        h->note_until = 0;
        mask_clear(h, 3);
    }
    if (moved(h)) {
        render(h);
    }
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    hz_t *h = ctx;
    if (!h || h->aod || what != AOS_FACE_TOUCH_TAP) {
        return false;           /* the long press stays the picker's */
    }
    /* level the instrument where it is held, like the knob of a real one */
    h->zero = h->elev;
    aos_hal_pref_set_i32("hz_cero", (int32_t)floorf(h->zero * 10 + 0.5f));
    aos_hal_pref_set_i32("hz_pcero", h->cfg.zero);
    bool glass = h->cfg.style == ST_GLASS;
    mask_replace(h, 3, _("Nivelado"), aos_font_body, 1.0f, FC_W / 2,
                 2 * (int)(glass ? G_CY - 34 : A_CY - 34), fc_hex(0xFFFFFF), true);
    h->note_until = (uint32_t)aos_hal_uptime_ms() + 1500;
    h->dirty = true;
    return true;
}

static void *create(lv_obj_t *root)
{
    hz_t *h = lv_malloc_zeroed(sizeof(hz_t));
    if (!h) {
        return NULL;
    }
    h->root = root;
    h->built = -1;
    /* every buffer in PSRAM: calloc of more than 1 KB goes there */
    h->work = calloc(NPIX, sizeof(uint16_t));
    h->base = calloc(NPIX, sizeof(uint16_t));
    h->ovc = calloc(NPIX, sizeof(uint16_t));
    h->ova = calloc(NPIX, 1);
    h->lut = calloc(LUT_N, sizeof(uint16_t));
    if (!h->work || !h->base || !h->ovc || !h->ova || !h->lut || !fc_init(&h->fc, root)) {
        free(h->work);
        free(h->base);
        free(h->ovc);
        free(h->ova);
        free(h->lut);
        lv_free(h);
        return NULL;
    }
    for (int i = 0; i < NGLYPH; i++) {
        fc_mask_t m = { 0 };
        if (fc_mask_text(&m, root, GLYPH_TXT[i], aos_font_small, 1.0f, 0, 0, 0xFFFF, false)) {
            h->gl[i].a = m.a;
            h->gl[i].w = m.w;
            h->gl[i].h = m.h;
        }
    }
#ifdef AOS_SIM_BUILTIN
    /* HORIZONTE_DEMO="bank,pitch,rate,heading": a fixed attitude, for the
     * screenshots (getenv always answers NULL on the board) */
    const char *demo = getenv("HORIZONTE_DEMO");
    if (demo && sscanf(demo, "%f,%f,%f,%f", &h->demo_v[0], &h->demo_v[1], &h->demo_v[2],
                       &h->demo_v[3]) >= 2) {
        h->demo = true;
    }
#endif
    cfg_load(h);
    h->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    apply_cfg(h);
    h->elev = h->zero;
    frame(h, STEP_MS);
    if (h->dirty) {
        render(h);
    }
    return h;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    hz_t *h = ctx;
    if (!h) {
        return;
    }
    if (!h->aod) {
        uint32_t up = (uint32_t)aos_hal_uptime_ms();
        if (up - h->cfg_ms > 10000) {
            h->cfg_ms = up;
            if (cfg_load(h)) {
                apply_cfg(h);
            }
        }
    }
    text(h, false);
}

static void set_aod(void *ctx, bool aod)
{
    hz_t *h = ctx;
    if (!h || h->aod == aod) {
        return;
    }
    h->aod = aod;
    if (aod) {
        h->note_until = 0;
        mask_clear(h, 3);
        mask_clear(h, 2);
        text(h, true);
        render_aod(h);
        return;
    }
    h->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    if (cfg_load(h)) {
        apply_cfg(h);
    } else {
        style_masks(h);
        text(h, true);
    }
    h->primed = false;          /* the watch moved while it was dimmed */
    h->dirty = true;
    frame(h, STEP_MS);
}

static void destroy(void *ctx)
{
    hz_t *h = ctx;
    if (!h) {
        return;
    }
    fc_deinit(&h->fc);
    for (int i = 0; i < NGLYPH; i++) {
        free(h->gl[i].a);
    }
    free(h->work);
    free(h->base);
    free(h->ovc);
    free(h->ova);
    free(h->lut);
    free(h->tape_prev);
    lv_free(h);
}

/* The frame rate is the face's description, which the host reads when it
 * mounts the face: "more fluid" is read from the file here, and a change
 * from the page shows the next time the face is mounted (back from an app,
 * or chosen again). */
static bool cfg_fluid(void)
{
    char path[128], txt[256];
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) {
        return false;
    }
    size_t got = fread(txt, 1, sizeof(txt) - 1, f);
    fclose(f);
    txt[got] = '\0';
    const char *p = strstr(txt, "fluida=");
    return p && (p == txt || p[-1] == '\n') && p[7] == '1';
}

static bool horizonte_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Horizonte");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = cfg_fluid() ? STEP_FLUID : STEP_MS;
    return true;
}

AOS_FACE_ENTRY(horizonte_get);
