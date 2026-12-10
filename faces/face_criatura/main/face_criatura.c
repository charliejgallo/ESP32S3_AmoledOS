/*
 * AmoledOS - Criatura: a small creature that lives on the watch's battery.
 *
 * Its energy is the battery's. Full, it is lively and playful: it bounds
 * about, hops, looks around. Half way it walks and sits. Under a quarter it
 * crawls, low and slow, with heavy lids, and yawns; under a tenth it sleeps.
 * On the charger it eats: lightning bolts drift down and it goes for them,
 * and the charge it eats lights it up; once the battery is full it sits
 * content. When the battery, the board or the chip run warm it sweats, and
 * hot it pants. Three creatures: Chispa (a spark with a flame for a crest),
 * Pila (a battery on legs whose fill is the charge) and Oruga (a caterpillar
 * whose segments light up with the charge); two colours of your own.
 *
 * A tap on it makes it happy (it wakes a sleeping one for a moment); a tap
 * beside it and it goes there. Tilting the watch sends it downhill.
 *
 * The world (battery, charger, temperatures) is read every three seconds,
 * not every frame. The creature is the soft shapes of face_draw.h at half
 * resolution, drawn over a copy of the still floor and shown row by row
 * (fd_show): only the rows it changed reach the panel. Frames are paced by
 * what is going on: 15 a second while something moves, 7.5 for breathing,
 * 5 tired, under 4 asleep.
 *
 * Dimmed: the creature asleep at a third of the light, the time in grey,
 * drawn once.
 *
 * Settings: face_criatura.cfg beside the face, key=value lines written by its
 * page in the portal (criatura, color1, color2, calor, fecha, bateria). Read
 * when the face is made, when the screen lights and every 10 s while lit.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "../../common/face_draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.criatura"
#define CFG_FILE    "face_criatura.cfg"
#define STEP_MS     66              /* 15 a second at most */
#define GROUND      190.0f          /* where its feet are, half-res pixels */
#define STAGE_Y0    72              /* the rows the creature may use */
#define STAGE_Y1    204
#define X_MIN       36.0f
#define X_MAX       148.0f
#define WORLD_MS    3000
#define CFG_MS      10000
#define BOLTS       3
#define SPARKS      20
#define DROPS       8
#define ORUGA_GAP   13.5f           /* between the caterpillar's segments */

enum { CHISPA = 0, PILA, ORUGA, KINDS };
static const char *const KIND_KEY[KINDS] = { "chispa", "pila", "oruga" };
/* colour 1: the body (Pila: the charge); colour 2: the glow (Pila: the shell) */
static const uint32_t DEF_C1[KINDS] = { 0xFFD447, 0x55E07A, 0x6CCB5F };
static const uint32_t DEF_C2[KINDS] = { 0x4FD1FF, 0x8A94A6, 0xFFE45C };

enum { SLEEP = 0, TIRED, CALM, PLAY, EAT, FULL };
enum { EYE_OPEN = 0, EYE_HAPPY, EYE_SHUT };
enum { M_SMILE = 0, M_FLAT, M_OPEN, M_PANT };

typedef struct { float x, y, ph; bool on; } bolt_t;
typedef struct { float x, y, vx, vy, life; uint16_t c; } spark_t;
typedef struct { float x, y, vy, life; } drop_t;

/* What a drawing of the creature needs: the pose, worked out by behave(). */
typedef struct {
    float x, hop, sq, face, breath, lid, look_x, look_y, mouth_k, energy, glow, heat, t, walk, gait;
    float wave;         /* > 0: an arm (or the crest) up, waving */
    int   dir, eyes, mouth;
    bool  dim;
} pose_t;

typedef struct {
    fc_t       fc;
    lv_obj_t  *root;
    uint16_t  *base, *work;
    bool       aod;

    /* settings */
    int        kind, heat_sens;
    uint32_t   c1, c2;
    bool       c1_set, c2_set, show_date, show_batt;
    char       cfg_sig[256];
    uint32_t   cfg_ms, world_ms;

    /* the world */
    int        pct;
    bool       charging, full, fast;
    float      heat, hot_c;         /* 0 cool, 0..1 sweating, >= 1 panting; the reading */
    int        mood;

    /* the creature */
    float      t, x, target, face, hop, hop_v, walk, gait, sq, lid, land;
    int        dir, hops;
    float      act_in, blink, blink_in, yawn, yawn_in, happy, chomp, glow, wake, wave;
    float      look_x, look_y, look_s, bolt_in, drop_in, burp_in;
    float      head_x, top_y, mouth_x, mouth_y, head_r;   /* from the last drawing */
    bolt_t     bolt[BOLTS];
    spark_t    spark[SPARKS];
    drop_t     drop[DROPS];
    fc_grav_t  grav;
    uint32_t   seed;
    int        tick;
    bool       was_blinking;

    char       last_hhmm[8], last_date[24], last_batt[32];
    bool       base_bolt;
#ifdef AOS_SIM_BUILTIN
    const char *demo;           /* CRIATURA_DEMO=pct,charge,temp */
    bool       cycle;           /* CRIATURA_CICLO=1: every state in turn */
    float      cycle_t;
    bool       bench;           /* CRIATURA_BENCH=1: what the frames change */
    uint32_t   b_ticks, b_draws, b_rows, b_t0;
#endif
} cr_t;

static float clampf(float lo, float v, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static float approach(float v, float target, float k)
{
    return v + (target - v) * clampf(0, k, 1);
}

/* -------------------------------------------------------------------------- */
/* Its file                                                                   */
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
static bool cfg_load(cr_t *c)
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
    if (c->cfg_sig[0] && strcmp(txt, c->cfg_sig) == 0) {
        return false;
    }
    snprintf(c->cfg_sig, sizeof(c->cfg_sig), "%s", txt[0] ? txt : "-");

    c->kind = CHISPA;
    c->c1_set = c->c2_set = false;
    c->heat_sens = 1;
    c->show_date = c->show_batt = true;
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
            if (strcmp(k, "criatura") == 0) {
                for (int i = 0; i < KINDS; i++) {
                    if (strcmp(v, KIND_KEY[i]) == 0) {
                        c->kind = i;
                    }
                }
            } else if (strcmp(k, "color1") == 0) {
                c->c1_set = parse_hex(v, &c->c1);
            } else if (strcmp(k, "color2") == 0) {
                c->c2_set = parse_hex(v, &c->c2);
            } else if (strcmp(k, "calor") == 0) {
                c->heat_sens = strcmp(v, "baja") == 0 ? 0 : strcmp(v, "alta") == 0 ? 2 : 1;
            } else if (strcmp(k, "fecha") == 0) {
                c->show_date = atoi(v) != 0;
            } else if (strcmp(k, "bateria") == 0) {
                c->show_batt = atoi(v) != 0;
            }
        }
        line = next;
    }
    if (!c->c1_set) {
        c->c1 = DEF_C1[c->kind];
    }
    if (!c->c2_set) {
        c->c2 = DEF_C2[c->kind];
    }
#ifdef AOS_SIM_BUILTIN
    /* CRIATURA_TIPO=pila: a creature without writing the file */
    const char *t = getenv("CRIATURA_TIPO");
    for (int i = 0; t && i < KINDS; i++) {
        if (strcmp(t, KIND_KEY[i]) == 0) {
            c->kind = i;
            c->c1 = DEF_C1[i];
            c->c2 = DEF_C2[i];
        }
    }
#endif
    return true;
}

/* -------------------------------------------------------------------------- */
/* The world: the battery, the charger, the temperatures                      */
/* -------------------------------------------------------------------------- */

/* 0 under 'warm', then up to 1 at 'hot' and on to 1.5 */
static float warmth(float t, float warm, float hot)
{
    if (isnan(t) || t < warm) {
        return 0;
    }
    return LV_MAX(0.15f, LV_MIN(1.5f, (t - warm) / (hot - warm)));
}

static void world_update(cr_t *c)
{
    aos_battery_t batt;
    aos_power_info_t pw;
    aos_sys_stats_t st;
    bool have_b = aos_hal_battery_read(&batt);
    bool have_p = aos_hal_power_info(&pw);
    bool have_s = aos_hal_sys_stats(&st);
    int pct = have_b ? batt.percent : -1;
    bool charging = have_b && batt.charging;
    bool full = false, fast = true;
    float tb = have_b ? batt.temperature : NAN;
    float tp = have_p ? pw.board_temperature : NAN;
    float tc = have_s ? st.chip_c : NAN;
    if (have_p) {
        if (pw.charge_state <= AOS_CHG_CV) {
            charging = true;
            fast = pw.charge_state == AOS_CHG_CC;
        } else if (pw.charge_state == AOS_CHG_DONE) {
            charging = false;
            full = true;
        }
        if (!pw.battery_present) {
            charging = false;
        }
    }
    if (have_b && batt.usb_present && !charging && pct >= 99) {
        full = true;
    }
    if (have_b && !batt.usb_present) {
        charging = full = false;
    }
#ifdef AOS_SIM_BUILTIN
    /* CRIATURA_DEMO=pct,charge,temp: charge 0 none, 1 charging, 2 full;
     * temp is the battery's, in degrees */
    if (c->demo) {
        int dp = 80, dc = 0;
        float dt = 28;
        sscanf(c->demo, "%d,%d,%f", &dp, &dc, &dt);
        pct = dp;
        charging = dc == 1;
        full = dc == 2;
        fast = true;
        tb = dt;
        tp = tc = NAN;
    }
#endif
    c->pct = pct;
    c->charging = charging;
    c->full = full;
    c->fast = fast;

    /* warm and hot, by where each is read: the cell, the NTC by the PMU, the
     * chip's own sensor (which runs hotter than the rest). 'calor' moves all
     * three by four degrees. Guesses until measured on the watch. */
    float off = c->heat_sens == 0 ? 4.0f : c->heat_sens == 2 ? -4.0f : 0.0f;
    float hb = warmth(tb, 38 + off, 44 + off);
    float hp = warmth(tp, 42 + off, 48 + off);
    float hc = warmth(tc, 62 + off, 72 + off);
    c->heat = LV_MAX(hb, LV_MAX(hp, hc));
    c->hot_c = hb >= hp && hb >= hc ? tb : hp >= hc ? tp : tc;

    int mood;
    if (charging) {
        mood = EAT;
    } else if (full) {
        mood = FULL;
    } else if (pct < 0) {
        mood = CALM;
    } else if (pct < 10) {
        mood = SLEEP;
    } else if (pct < 25) {
        mood = TIRED;
    } else if (pct < 60) {
        mood = CALM;
    } else {
        mood = PLAY;
    }
    if (mood != c->mood) {
        c->act_in = 0.3f;
        if (mood == EAT) {
            c->bolt_in = 0.4f;
            c->happy = 1.2f;            /* the charger: food */
        }
    }
    c->mood = mood;
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static const uint16_t INK = 0x18C3;     /* #1A1A1E */

static void eye(uint16_t *b, float x, float y, float r, const pose_t *p)
{
    const uint16_t white = 0xFFFF;
    if (p->eyes == EYE_HAPPY) {
        fd_line(b, x - r, y + r * 0.3f, x, y - r * 0.5f, 1.8f, INK, 255);
        fd_line(b, x, y - r * 0.5f, x + r, y + r * 0.3f, 1.8f, INK, 255);
        return;
    }
    float open = 1.0f - p->lid;
    if (p->eyes == EYE_SHUT || open < 0.14f) {
        fd_line(b, x - r, y + r * 0.2f, x, y + r * 0.6f, 1.6f, INK, 255);
        fd_line(b, x, y + r * 0.6f, x + r, y + r * 0.2f, 1.6f, INK, 255);
        return;
    }
    float ry = r * 1.12f * open, bottom = y + r * 1.12f, cy = bottom - ry;
    fd_ellipse(b, x, cy, r + 0.8f, ry + 0.8f, 0, INK, 255);
    fd_ellipse(b, x, cy, r, ry, 0, white, 255);
    float pr = LV_MIN(r * 0.58f, ry * 0.95f);
    float px = x + p->look_x * r * 0.38f, py = cy + p->look_y * ry * 0.3f + (1 - open) * ry * 0.2f;
    fd_circle(b, px, py, pr, INK, 255);
    fd_circle(b, px - pr * 0.35f, py - pr * 0.4f, pr * 0.34f, white, 255);
    if (p->lid > 0.08f) {
        fd_line(b, x - r - 0.5f, cy - ry, x + r + 0.5f, cy - ry, 1.6f, INK, 255);
    }
}

static void mouth(uint16_t *b, float x, float y, float w, const pose_t *p)
{
    const uint16_t dark = fc_hex(0x3A0C12), pink = fc_hex(0xF27C8E);
    switch (p->mouth) {
    case M_FLAT:
        fd_line(b, x - w * 0.7f, y + 0.5f, x + w * 0.7f, y + 0.5f, 1.5f, INK, 255);
        break;
    case M_OPEN: {
        float k = clampf(0, p->mouth_k, 1);
        float rx = w * (0.55f + 0.35f * k), ry = 1.2f + w * 1.05f * k;
        fd_ellipse(b, x, y + ry * 0.4f, rx, ry, 0, dark, 255);
        if (ry > 2.5f) {
            fd_ellipse(b, x, y + ry * 0.9f, rx * 0.6f, ry * 0.4f, 0, pink, 255);
        }
        break;
    }
    case M_PANT:
        fd_ellipse(b, x, y + 1.5f, w * 0.7f, w * 0.55f, 0, dark, 255);
        fd_ellipse(b, x, y + w * 0.75f + sinf(p->t * 14) * 0.6f, w * 0.42f, w * 0.6f, 0, pink, 255);
        fd_line(b, x, y + w * 0.5f, x, y + w * 1.0f, 0.8f, fd_dark(pink, 0.3f), 200);
        break;
    default:
        fd_line(b, x - w, y - 0.8f, x - w * 0.35f, y + 1.4f, 1.5f, INK, 255);
        fd_line(b, x - w * 0.35f, y + 1.4f, x + w * 0.35f, y + 1.4f, 1.5f, INK, 255);
        fd_line(b, x + w * 0.35f, y + 1.4f, x + w, y - 0.8f, 1.5f, INK, 255);
        break;
    }
}

static void cheeks(uint16_t *b, float x, float y, float sep, const pose_t *p)
{
    uint32_t a = (uint32_t)(60 + 120 * clampf(0, p->heat, 1));
    uint16_t red = fc_hex(0xFF6F7F);
    fd_ellipse(b, x - sep, y, 4.2f, 2.4f, 0, red, a);
    fd_ellipse(b, x + sep, y, 4.2f, 2.4f, 0, red, a);
}

/* a rectangle with round corners, opaque */
static void rrect(uint16_t *b, float x0, float y0, float x1, float y1, float r, uint16_t c)
{
    r = LV_MIN(r, LV_MIN((x1 - x0) * 0.5f, (y1 - y0) * 0.5f));
    if (r < 0.5f) {
        fd_rect(b, (int)x0, (int)y0, (int)x1, (int)y1, c, 255);
        return;
    }
    fd_rect(b, (int)(x0 + r), (int)y0, (int)(x1 - r + 0.5f), (int)y1, c, 255);
    fd_rect(b, (int)x0, (int)(y0 + r), (int)x1, (int)(y1 - r + 0.5f), c, 255);
    fd_circle(b, x0 + r, y0 + r, r, c, 255);
    fd_circle(b, x1 - r, y0 + r, r, c, 255);
    fd_circle(b, x0 + r, y1 - r, r, c, 255);
    fd_circle(b, x1 - r, y1 - r, r, c, 255);
}

/* the body's colour: greyer as the energy runs out, redder when hot,
 * lighter just after a meal */
static uint16_t body_colour(uint32_t rgb, const pose_t *p)
{
    uint16_t c = fc_hex(rgb);
    uint8_t r = (uint8_t)(rgb >> 16), g = (uint8_t)(rgb >> 8), bl = (uint8_t)rgb;
    uint8_t grey = (uint8_t)((r * 3 + g * 5 + bl * 2) / 10);
    float k = clampf(0, (0.35f - p->energy) / 0.30f, 1);
    c = fd_lerp(c, fd_dark(fc_rgb(grey, grey, grey), 0.15f), k * 0.65f);
    c = fd_lerp(c, fc_hex(0xFF5A48), clampf(0, p->heat - 0.6f, 0.9f) * 0.3f);
    return fd_light(c, p->glow * 0.35f);
}

static void shadow(uint16_t *b, float x, float rx, float hop)
{
    fd_ellipse(b, x, GROUND + 2, LV_MAX(6.0f, rx - hop * 0.3f), 4, 0, 0x0000, 150);
}

static void draw_chispa(cr_t *c, uint16_t *b, const pose_t *p)
{
    const float R = 25;
    uint16_t body = body_colour(c->c1, p);
    uint16_t glow = fc_hex(c->c2), glow_l = fd_light(glow, 0.45f);
    float sq = p->sq + p->breath * 0.02f;
    float ry = R * sq, rx = R * (1 + (1 - sq) * 0.8f);
    float cx = p->x, cy = GROUND - 4 - ry - p->hop;
    float e = p->energy;

    shadow(b, cx, rx * 0.9f, p->hop);
    /* the aura, as bright as the charge */
    float aura = (0.25f + 0.75f * e + p->glow * 0.8f) * (p->dim ? 0.4f : 1);
    for (int i = 2; i >= 0; i--) {
        float k = 1.22f + 0.22f * i;
        fd_ellipse(b, cx, cy - 2, rx * k, ry * k, 0, glow, (uint32_t)LV_MIN(255.0f, aura * (44 - i * 12)));
    }
    /* the crest: three tongues of flame, taller with more charge */
    if (!p->dim) {
        float lean = -p->face * 0.25f;
        for (int i = -1; i <= 1; i++) {
            float fl = (5 + 13 * e + 9 * p->glow) * (i ? 0.7f : 1.0f) *
                       (0.85f + 0.15f * sinf(p->t * 11 + i * 2.1f));
            if (p->wave > 0 && i == 0) {
                fl *= 1.25f;
            }
            float fx = cx + i * 7.5f + lean * 6 + sinf(p->t * 7 + i) * 1.2f;
            float fy = cy - ry * 0.86f - fl * 0.4f;
            float ang = lean + i * 0.32f;
            fd_ellipse(b, fx, fy, 4.6f - fabsf((float)i), fl * 0.62f, ang, glow, 230);
            fd_ellipse(b, fx, fy + fl * 0.15f, 2.4f - fabsf((float)i) * 0.5f, fl * 0.36f, ang, glow_l, 255);
        }
    }
    /* feet, stepping */
    float st = sinf(p->walk) * p->gait;
    for (int s = -1; s <= 1; s += 2) {
        float lift = LV_MAX(0.0f, st * s) * 3.5f;
        fd_ellipse(b, cx + s * 11 + st * s * 2.5f, GROUND - 4 - lift - p->hop, 7, 3.6f, 0, fd_dark(body, 0.3f), 255);
    }
    /* arms: little nubs, one waving when it is happy */
    for (int s = -1; s <= 1; s += 2) {
        float ax = cx + s * (rx - 1), ay = cy + ry * 0.15f, ang = s * 0.6f;
        if (p->wave > 0 && s == 1) {
            ay = cy - ry * 0.35f + sinf(p->t * 16) * 2.5f;
            ang = -0.6f;
            ax += 2;
        } else if (p->energy < 0.25f) {
            ay = cy + ry * 0.45f;
            ang = s * 0.15f;
        }
        fd_ellipse(b, ax, ay, 4, 7, ang, fd_dark(body, 0.12f), 255);
    }
    fd_ellipse(b, cx, cy, rx, ry, 0, body, 255);
    fd_ellipse(b, cx - rx * 0.38f, cy - ry * 0.45f, rx * 0.3f, ry * 0.2f, -0.55f, fd_light(body, 0.7f), 120);
    fd_ellipse(b, cx, cy + ry * 0.45f, rx * 0.55f, ry * 0.3f, 0, fd_light(body, 0.3f), 90);

    float hx = cx + p->face * rx * 0.3f, ey = cy - ry * 0.12f;
    eye(b, hx - R * 0.36f, ey, 5.6f, p);
    eye(b, hx + R * 0.36f, ey, 5.6f, p);
    cheeks(b, hx, cy + ry * 0.22f, R * 0.58f, p);
    float my = cy + ry * 0.38f;
    mouth(b, hx, my, 4.2f, p);

    c->head_x = hx;
    c->top_y = cy - ry;
    c->mouth_x = hx;
    c->mouth_y = my;
    c->head_r = rx;
}

static void draw_pila(cr_t *c, uint16_t *b, const pose_t *p)
{
    const float W2 = 21;
    float H = 54 * (p->sq + p->breath * 0.015f);
    float cx = p->x;
    float y1 = GROUND - 8 - p->hop, y0 = y1 - H, x0 = cx - W2, x1 = cx + W2;
    uint16_t shell = fc_hex(c->c2);
    shell = fd_lerp(shell, fc_hex(0xFF5A48), clampf(0, p->heat - 0.6f, 0.9f) * 0.25f);
    uint16_t shell_d = fd_dark(shell, 0.35f), shell_l = fd_light(shell, 0.4f);
    float e = p->energy;
    uint16_t fill = fc_hex(c->c1);
    if (e < 0.25f) {
        fill = fd_lerp(fc_hex(0xFF4D4D), fill, e / 0.25f);
    }
    fill = fd_light(fill, p->glow * 0.45f);

    shadow(b, cx, W2 + 4, p->hop);
    /* legs */
    float st = sinf(p->walk) * p->gait;
    for (int s = -1; s <= 1; s += 2) {
        float lift = LV_MAX(0.0f, st * s) * 3.5f;
        float fx = cx + s * 9 + st * s * 3, fy = GROUND - 2.5f - lift;
        fd_line(b, cx + s * 8, y1 - 2, fx, fy - 1, 4, shell_d, 255);
        fd_ellipse(b, fx + s * 1.5f, fy, 5.5f, 2.6f, 0, shell_d, 255);
    }
    /* arms */
    for (int s = -1; s <= 1; s += 2) {
        float sx = cx + s * (W2 - 1), sy = y0 + H * 0.55f;
        float hx = sx + s * 7, hy = y0 + H * 0.8f + sinf(p->walk + s) * p->gait * 1.5f;
        if (p->wave > 0 && s == 1) {
            hx = sx + s * 9;
            hy = y0 + H * 0.1f + sinf(p->t * 16) * 3;
        } else if (e < 0.25f) {
            hx = sx + s * 3;
            hy = y1 + 3;
        }
        fd_line(b, sx, sy, hx, hy, 3.2f, shell_d, 255);
        fd_circle(b, hx, hy, 2.8f, shell_d, 255);
    }
    /* the terminal on top, sparking after a meal */
    rrect(b, cx - 7, y0 - 5, cx + 7, y0 + 2, 2, shell_l);
    if (p->glow > 0.05f && !p->dim) {
        fd_circle(b, cx, y0 - 6, 3 + p->glow * 4, fc_hex(0xFFF2A0), (uint32_t)(200 * p->glow));
    }
    /* the shell, the face on its top, and under it a window with the charge */
    rrect(b, x0, y0, x1, y1, 9, shell);
    fd_line(b, x0 + 3, y0 + 9, x0 + 3, y1 - 9, 1.6f, shell_l, 170);
    float wx0 = x0 + 4, wy0 = y0 + H * 0.47f, wx1 = x1 - 4, wy1 = y1 - 4;
    rrect(b, wx0, wy0, wx1, wy1, 5, fc_hex(0x12161C));
    /* the marks of a gauge on the glass */
    for (int i = 1; i < 4; i++) {
        float my = wy1 - (wy1 - wy0) * i / 4.0f;
        fd_line(b, wx1 - 5, my, wx1 - 2, my, 1, shell_l, 120);
    }
    float level = wy1 - (wy1 - wy0) * clampf(0, e, 1);
    if (wy1 - level > 1) {
        rrect(b, wx0, level, wx1, wy1, LV_MIN(5.0f, (wy1 - level) * 0.5f), fill);
        if (wy1 - level > 4 && !p->dim) {
            float wob = sinf(p->t * 5) * (0.6f + p->gait * 1.2f);
            fd_ellipse(b, cx, level + 0.8f, W2 - 6, 1.4f, wob * 0.05f, fd_light(fill, 0.5f), 200);
            /* bubbles in the charge while it fills */
            if (c->mood == EAT) {
                for (int i = 0; i < 3; i++) {
                    float ph = fmodf(p->t * 0.6f + i * 0.37f, 1.0f);
                    float by = wy1 - 2 - ph * (wy1 - level - 3);
                    fd_circle(b, cx - 7 + i * 7 + sinf(p->t * 3 + i) * 1.5f, by, 1.3f, fd_light(fill, 0.6f), 200);
                }
            }
        }
    }
    /* the face */
    float hx = cx + p->face * 4, ey = y0 + H * 0.17f;
    eye(b, hx - 8, ey, 5, p);
    eye(b, hx + 8, ey, 5, p);
    cheeks(b, hx, ey + 8.5f, 13.5f, p);
    float my = y0 + H * 0.33f;
    mouth(b, hx, my, 3.8f, p);

    c->head_x = hx;
    c->top_y = y0 - 6;
    c->mouth_x = hx;
    c->mouth_y = my;
    c->head_r = W2;
}

static void draw_oruga(cr_t *c, uint16_t *b, const pose_t *p)
{
    enum { N = 5 };
    const float r = 10.5f, gap = ORUGA_GAP;
    uint16_t body = body_colour(c->c1, p);
    uint16_t body_d = fd_dark(body, 0.35f), light = fc_hex(c->c2);
    int d = p->dir ? p->dir : 1;
    float amp = (2 + 6 * p->gait) * (p->energy < 0.25f ? 0.4f : 1);
    float hx = p->x + d * 2 * gap;            /* x is its middle */
    float head_lift = LV_MAX(0.0f, sinf(p->walk + 0.8f)) * amp * 0.5f;

    shadow(b, hx - d * gap * 2.5f, gap * 3.4f, p->hop);
    /* the segments, tail first; the charge lights them from the tail */
    for (int i = N; i >= 1; i--) {
        float sx = hx - d * (i * gap - 1);
        float bump = LV_MAX(0.0f, sinf(p->walk - i * 0.85f)) * amp;
        float rr = r * (1 - (i - 1) * 0.035f);
        float sy = GROUND - 3 - rr * p->sq - bump - p->hop + p->breath * 0.4f * (i & 1);
        fd_ellipse(b, sx - 3, GROUND - 2 - LV_MAX(0.0f, bump - 1) - p->hop, 2.4f, 2, 0, body_d, 255);
        fd_ellipse(b, sx + 3, GROUND - 2 - LV_MAX(0.0f, bump - 1) - p->hop, 2.4f, 2, 0, body_d, 255);
        fd_ellipse(b, sx, sy, rr + 1, rr * p->sq + 1, 0, body_d, 255);
        fd_ellipse(b, sx, sy, rr, rr * p->sq, 0, body, 255);
        float lit = clampf(0, p->energy * N - (N - i), 1);
        if (lit > 0) {
            uint32_t a = (uint32_t)(255 * lit);
            if (!p->dim) {
                fd_circle(b, sx, sy - 1, rr * 1.25f, light, (uint32_t)(a * (0.18f + 0.3f * p->glow)));
            }
            fd_circle(b, sx, sy - 1, rr * 0.48f, light, a);
            fd_circle(b, sx - 1, sy - 2.5f, rr * 0.18f, fd_light(light, 0.7f), a);
        } else {
            fd_circle(b, sx, sy - 1, rr * 0.42f, body_d, 160);
        }
    }
    /* the head */
    float hr = 13.5f;
    float hy = GROUND - 4 - hr * (0.6f + 0.4f * p->sq) - head_lift - p->hop + p->breath * 0.6f;
    if (p->energy < 0.25f) {
        hy += 3;
    }
    /* antennae with lights on the tips: up when lively, drooping when tired */
    float droop = p->energy < 0.25f || p->eyes == EYE_SHUT ? 1.0f : 0.0f;
    for (int s = -1; s <= 1; s += 2) {
        float bx = hx + s * 5 - d * 2, by = hy - hr * 0.8f;
        float sway = sinf(p->t * (3 + 4 * p->energy) + s) * 2;
        float tx = bx + s * 4 - d * 3 + sway + d * droop * 6;
        float ty = by - 13 + droop * 9 + (p->wave > 0 ? -3 + sinf(p->t * 16 + s) * 2 : 0);
        fd_line(b, bx, by, tx, ty, 1.6f, body_d, 255);
        float lit = clampf(0, p->energy * 2, 1);
        if (!p->dim) {
            fd_circle(b, tx, ty, 5 + p->glow * 3, light, (uint32_t)(60 * lit + 80 * p->glow));
        }
        fd_circle(b, tx, ty, 2.6f, fd_lerp(body_d, light, lit), 255);
    }
    fd_ellipse(b, hx, hy, hr + 1, hr + 1, 0, body_d, 255);
    fd_ellipse(b, hx, hy, hr, hr, 0, body, 255);
    fd_ellipse(b, hx - d * 3, hy - hr * 0.5f, hr * 0.4f, hr * 0.22f, -0.4f * d, fd_light(body, 0.6f), 110);
    float fx = hx + d * 3.5f + p->face * 0;
    eye(b, fx - 5, hy - 2, 4.4f, p);
    eye(b, fx + 5, hy - 2, 4.4f, p);
    cheeks(b, fx, hy + 4.5f, 9, p);
    float my = hy + 6.5f;
    mouth(b, fx + d * 1.5f, my, 3.4f, p);

    c->head_x = hx;
    c->top_y = hy - hr - 6;
    c->mouth_x = fx + d * 1.5f;
    c->mouth_y = my;
    c->head_r = hr;
}

static void draw_bolt(uint16_t *b, float x, float y, float s, uint32_t a, bool halo)
{
    const uint16_t yel = fc_hex(0xFFE066), core = fc_hex(0xFFFBE0);
    if (halo) {
        fd_circle(b, x, y, s * 1.5f, yel, a * 14 / 255);
        fd_circle(b, x, y, s * 1.05f, yel, a * 22 / 255);
    }
    fd_tri(b, x + 2 * s / 9, y - s, x - 5 * s / 9, y + 1.2f * s / 9, x + 1.5f * s / 9, y + 1.2f * s / 9, yel, a);
    fd_tri(b, x - 1.5f * s / 9, y - 1.2f * s / 9, x + 5 * s / 9, y - 1.2f * s / 9, x - 2 * s / 9, y + s, yel, a);
    fd_line(b, x + 1.2f * s / 9, y - 0.6f * s, x - 1.0f * s / 9, y, 1, core, a * 200 / 255);
}

static void draw_drop(uint16_t *b, float x, float y, uint32_t a)
{
    const uint16_t blue = fc_hex(0x9ADFFF);
    fd_circle(b, x, y, 2.3f, blue, a);
    fd_tri(b, x - 2.1f, y - 0.6f, x + 2.1f, y - 0.6f, x, y - 5.5f, blue, a);
    fd_circle(b, x - 0.7f, y - 0.5f, 0.7f, 0xFFFF, a);
}

static void draw_zs(uint16_t *b, float x, float y, float t, bool still)
{
    const uint16_t white = fc_hex(0xD8E4FF);
    for (int i = 0; i < 3; i++) {
        float ph = still ? 0.15f + i * 0.3f : fmodf(t * 0.35f + i * 0.33f, 1.0f);
        float zx = x + 8 + ph * 14, zy = y - 4 - ph * 30, s = 2.5f + ph * 3.5f;
        uint32_t a = (uint32_t)(230 * (1 - ph) * LV_MIN(1.0f, ph * 6));
        fd_line(b, zx - s, zy - s, zx + s, zy - s, 1.5f, white, a);
        fd_line(b, zx + s, zy - s, zx - s, zy + s, 1.5f, white, a);
        fd_line(b, zx - s, zy + s, zx + s, zy + s, 1.5f, white, a);
    }
}

/* -------------------------------------------------------------------------- */
/* Behaviour                                                                  */
/* -------------------------------------------------------------------------- */

static bool asleep(const cr_t *c)
{
    return c->aod || (c->mood == SLEEP && c->wake <= 0);
}

static float energy_of(const cr_t *c)
{
    return c->pct < 0 ? 0.5f : c->pct / 100.0f;
}

static void spark_burst(cr_t *c, float x, float y, int n, uint16_t col, float speed)
{
    for (int i = 0; i < SPARKS && n > 0; i++) {
        spark_t *s = &c->spark[i];
        if (s->life > 0) {
            continue;
        }
        float a = fc_randf(&c->seed) * 2 * FC_PI, v = speed * (0.4f + fc_randf(&c->seed));
        *s = (spark_t){ x, y, cosf(a) * v, sinf(a) * v - speed * 0.5f, 0.5f + fc_randf(&c->seed) * 0.4f, col };
        n--;
    }
}

static void start_hop(cr_t *c, float v)
{
    if (c->hop <= 0) {
        c->hop_v = v;
        c->hop = 0.01f;
    }
}

/* where its middle may go: the caterpillar is long, the spark's glow wide */
static float x_lo(const cr_t *c)
{
    return c->kind == ORUGA ? 52.0f : c->kind == CHISPA ? X_MIN + 10 : X_MIN;
}

static float x_hi(const cr_t *c)
{
    return c->kind == ORUGA ? FC_SW - 52.0f : c->kind == CHISPA ? X_MAX - 10 : X_MAX;
}

static void pick_target(cr_t *c, float lo, float hi)
{
    float d = lo + fc_randf(&c->seed) * (hi - lo);
    float t = c->x + (fc_randf(&c->seed) < 0.5f ? -d : d);
    if (t < x_lo(c) || t > x_hi(c)) {
        t = c->x - (t - c->x);
    }
    c->target = clampf(x_lo(c), t, x_hi(c));
}

/* Moves the world on by dt. Returns whether anything moved that should be
 * drawn now, rather than at the resting pace. */
static bool behave(cr_t *c, float dt)
{
    bool lively = false;
    float e = energy_of(c);
    c->t += dt;
    int mood = c->mood;
    bool sleeping = asleep(c);
    float heat_slow = c->heat >= 1 ? 0.6f : 1.0f;

    /* how fast it goes, by its mood */
    float speed = 0;
    switch (mood) {
    case PLAY:  speed = 44; break;
    case CALM:  speed = 20; break;
    case TIRED: speed = 7; break;
    case EAT:   speed = 18 + 28 * e; break;
    default:    speed = 0; break;
    }
    if (c->wake > 0) {
        speed = 0;
    }
    speed *= heat_slow;

    /* tilt: it goes downhill (not asleep, not at the table) */
    fc_grav_update(&c->grav, 0.25f);
    if (!sleeping && mood != EAT && mood != FULL && fabsf(c->grav.x) > 0.4f) {
        c->target = c->grav.x > 0 ? x_hi(c) : x_lo(c);
        c->act_in = LV_MAX(c->act_in, 1.0f);
    }

    /* what to do next */
    c->act_in -= dt;
    bool arrived = fabsf(c->target - c->x) < 0.5f;
    int face_lock = 0;
    if (mood == EAT) {
        /* the nearest bolt; the caterpillar's mouth is at its front end, so
         * it turns to the bolt and puts its head under it, backing if need be */
        float best = 1e9f;
        for (int i = 0; i < BOLTS; i++) {
            float bx = c->bolt[i].x;
            if (c->bolt[i].on && fabsf(bx - c->x) < best) {
                best = fabsf(bx - c->x);
                if (c->kind == ORUGA) {
                    face_lock = bx >= c->x ? 1 : -1;
                    bx -= face_lock * 2 * ORUGA_GAP;
                }
                c->target = clampf(x_lo(c), bx, x_hi(c));
            }
        }
    } else if (c->act_in <= 0 && arrived && c->hop <= 0 && !sleeping) {
        float r = fc_randf(&c->seed);
        switch (mood) {
        case PLAY:
            if (r < 0.5f) {
                pick_target(c, 30, 90);
            } else if (r < 0.8f) {
                c->hops = 2 + (int)(fc_randf(&c->seed) * 2);
            } else {
                c->wave = 1.2f;
            }
            c->act_in = 0.6f + fc_randf(&c->seed) * 1.8f;
            break;
        case CALM:
            /* mostly it sits and looks about */
            if (r < 0.35f) {
                pick_target(c, 20, 50);
            } else if (r < 0.45f) {
                c->hops = 1;
            } else {
                c->look_s = 1.5f;
                c->look_x = fc_randf(&c->seed) * 2 - 1;
                c->look_y = fc_randf(&c->seed) - 0.6f;
            }
            c->act_in = 3.0f + fc_randf(&c->seed) * 4.0f;
            break;
        case TIRED:
            if (r < 0.45f) {
                pick_target(c, 8, 26);
            }
            c->act_in = 4 + fc_randf(&c->seed) * 5;
            break;
        default:
            c->act_in = 3;
            break;
        }
    }

    /* walking */
    float gait_want = 0;
    if (!sleeping && speed > 0 && fabsf(c->target - c->x) > 0.5f) {
        int d = c->target > c->x ? 1 : -1;
        c->dir = face_lock ? face_lock : d;
        float step = speed * dt;
        if (fabsf(c->target - c->x) < step) {
            c->x = c->target;
        } else {
            c->x += d * step;
        }
        gait_want = 1;
        c->walk += dt * (5 + speed * 0.18f);
        /* full of beans, it bounds along */
        if ((mood == PLAY || (mood == EAT && e > 0.5f)) && c->hop <= 0 && c->kind != ORUGA) {
            start_hop(c, 40);
        }
        lively = true;
    }
    c->gait = approach(c->gait, gait_want, dt * 8);
    if (c->gait > 0.02f) {
        lively = true;
        if (gait_want == 0) {
            c->walk += dt * 4;
        }
    }
    /* it faces the way it goes, and the front when it stops */
    float face_want = gait_want > 0 ? c->dir * 0.8f : (c->look_s > 0 ? c->look_x * 0.5f : 0);
    if (fabsf(face_want - c->face) > 0.01f) {
        c->face = approach(c->face, face_want, dt * 7);
        lively = true;
    }

    /* hops */
    if (c->hops > 0 && c->hop <= 0 && c->land <= 0) {
        start_hop(c, 70 + 20 * e);
        c->hops--;
    }
    if (c->hop > 0) {
        c->hop_v -= 420 * dt;
        c->hop += c->hop_v * dt;
        if (c->hop <= 0) {
            c->hop = 0;
            c->land = 0.16f;
        }
        lively = true;
    }
    if (c->land > 0) {
        c->land -= dt;
        lively = true;
    }

    /* squash: low when tired, flat asleep, a squish on landing, a stretch in the air */
    float sq_want = sleeping ? 0.74f : mood == TIRED ? 0.84f : 1.0f;
    if (c->land > 0) {
        sq_want *= 0.86f;
    } else if (c->hop > 0) {
        sq_want *= 1.06f;
    }
    if (fabsf(sq_want - c->sq) > 0.005f) {
        c->sq = approach(c->sq, sq_want, dt * 14);
        lively = true;
    }

    /* the lids */
    float lid_want = sleeping ? 1.0f : mood == TIRED ? 0.55f : mood == FULL ? 0.35f :
                     mood == CALM ? 0.1f : 0.0f;
    if (c->heat >= 1) {
        lid_want = LV_MAX(lid_want, 0.3f);
    }
    if (c->wake > 0) {
        lid_want = 0.5f;
    }
    if (fabsf(lid_want - c->lid) > 0.01f) {
        c->lid = approach(c->lid, lid_want, dt * 6);
        lively = true;
    }

    /* blinks */
    c->blink_in -= dt;
    if (c->blink_in <= 0 && !sleeping) {
        c->blink = 0.14f;
        c->blink_in = 2.2f + fc_randf(&c->seed) * 4;
    }
    if (c->blink > 0) {
        c->blink -= dt;
    }
    bool blinking = c->blink > 0;
    if (blinking != c->was_blinking) {
        lively = true;
    }
    c->was_blinking = blinking;

    /* yawns: tired, now and then; asleep, seldom */
    c->yawn_in -= dt;
    if (c->yawn_in <= 0) {
        if ((mood == TIRED || mood == SLEEP) && !c->aod) {
            c->yawn = 2.2f;
        }
        c->yawn_in = mood == SLEEP ? 14 + fc_randf(&c->seed) * 12 : 6 + fc_randf(&c->seed) * 7;
    }
    if (c->yawn > 0) {
        c->yawn -= dt;
        lively = true;
    }

    /* timers */
    if (c->happy > 0) { c->happy -= dt; lively = true; }
    if (c->wave > 0)  { c->wave -= dt; lively = true; }
    if (c->wake > 0)  { c->wake -= dt; lively = true; }
    if (c->look_s > 0) c->look_s -= dt;
    if (c->chomp > 0) { c->chomp -= dt; lively = true; }
    if (c->glow > 0)  { c->glow = LV_MAX(0.0f, c->glow - dt * 1.2f); lively = true; }

    /* at the table: bolts drift down to its mouth's height and wait there */
    if (mood == EAT) {
        c->bolt_in -= dt;
        int on = 0;
        for (int i = 0; i < BOLTS; i++) {
            on += c->bolt[i].on;
        }
        if (c->bolt_in <= 0 && on < 2) {
            for (int i = 0; i < BOLTS; i++) {
                if (!c->bolt[i].on) {
                    float bx = X_MIN + fc_randf(&c->seed) * (X_MAX - X_MIN);
                    c->bolt[i] = (bolt_t){ bx, STAGE_Y0 + 16, fc_randf(&c->seed) * 6, true };
                    break;
                }
            }
            c->bolt_in = c->fast ? 1.6f + fc_randf(&c->seed) * 1.4f : 3.5f + fc_randf(&c->seed) * 2.5f;
        }
    } else {
        for (int i = 0; i < BOLTS; i++) {
            c->bolt[i].on = false;
        }
    }
    for (int i = 0; i < BOLTS; i++) {
        bolt_t *bo = &c->bolt[i];
        if (!bo->on) {
            continue;
        }
        lively = true;
        bo->ph += dt;
        float stop = c->mouth_y - 4;
        if (bo->y < stop) {
            bo->y = LV_MIN(stop, bo->y + 26 * dt);
        } else {
            bo->y = stop + sinf(bo->ph * 4) * 1.2f;
        }
        bo->x += sinf(bo->ph * 5) * 6 * dt;
        if (fabsf(bo->x - c->mouth_x) < 7 && bo->y > c->mouth_y - 14) {
            /* a bite */
            bo->on = false;
            c->chomp = 0.7f;
            c->glow = 1.0f;
            spark_burst(c, bo->x, bo->y, 9, fc_hex(0xFFE066), 34);
        }
    }

    /* full: a contented burp of sparks now and then */
    if (mood == FULL) {
        c->burp_in -= dt;
        if (c->burp_in <= 0) {
            spark_burst(c, c->mouth_x, c->mouth_y - 2, 4, fc_hex(c->c2), 18);
            c->happy = 0.8f;
            c->burp_in = 5 + fc_randf(&c->seed) * 5;
        }
    }

    /* sweat */
    if (c->heat > 0 && !c->aod) {
        c->drop_in -= dt;
        if (c->drop_in <= 0) {
            for (int i = 0; i < DROPS; i++) {
                if (c->drop[i].life <= 0) {
                    float s = fc_randf(&c->seed) < 0.5f ? -1 : 1;
                    c->drop[i] = (drop_t){ c->head_x + s * c->head_r * (0.5f + fc_randf(&c->seed) * 0.35f),
                                           c->top_y + 8 + fc_randf(&c->seed) * 6, 0, 1.4f };
                    break;
                }
            }
            c->drop_in = (c->heat >= 1 ? 0.35f : 1.3f - 0.7f * c->heat) * (0.7f + fc_randf(&c->seed) * 0.6f);
        }
    }
    for (int i = 0; i < DROPS; i++) {
        drop_t *dr = &c->drop[i];
        if (dr->life > 0) {
            dr->life -= dt;
            dr->vy += 70 * dt;
            dr->y += dr->vy * dt;
            if (dr->y > GROUND) {
                dr->life = 0;
            }
            lively = true;
        }
    }
    for (int i = 0; i < SPARKS; i++) {
        spark_t *s = &c->spark[i];
        if (s->life > 0) {
            s->life -= dt;
            s->vy += 40 * dt;
            s->x += s->vx * dt;
            s->y += s->vy * dt;
            if (s->y < STAGE_Y0 + 2 || s->y > STAGE_Y1 - 2) {
                s->life = 0;
            }
            lively = true;
        }
    }
    return lively;
}

static void make_pose(const cr_t *c, pose_t *p)
{
    memset(p, 0, sizeof(*p));
    bool sleeping = asleep(c);
    p->x = c->x;
    p->hop = c->hop;
    p->sq = c->sq;
    p->face = c->face;
    p->dir = c->dir;
    p->t = c->t;
    p->walk = c->walk;
    p->gait = c->gait;
    p->energy = clampf(0, energy_of(c), 1);
    p->glow = c->glow;
    p->heat = c->aod ? 0 : c->heat;
    p->lid = c->lid;
    p->dim = c->aod;
    p->wave = c->happy > 0 && c->mood >= CALM && c->mood != FULL ? c->happy : c->wave;
    p->breath = sinf(c->t * (sleeping ? 1.3f : c->mood == TIRED ? 1.6f : 2.4f));

    /* the eyes */
    if (sleeping) {
        p->eyes = EYE_SHUT;
    } else if (c->chomp > 0 || c->happy > 0) {
        p->eyes = EYE_HAPPY;
    } else if (c->mood == FULL && fmodf(c->t, 6.0f) < 2.5f) {
        p->eyes = EYE_HAPPY;
    } else {
        p->eyes = EYE_OPEN;
    }
    if (c->blink > 0 && p->eyes == EYE_OPEN) {
        p->lid = 1;
    }
    /* where it looks: the nearest bolt, a glance, the way it goes */
    p->look_x = c->gait > 0.3f ? c->dir * 0.7f : 0;
    p->look_y = c->mood == TIRED ? 0.5f : 0;
    if (c->look_s > 0) {
        p->look_x = c->look_x;
        p->look_y = c->look_y;
    }
    for (int i = 0; i < BOLTS; i++) {
        if (c->bolt[i].on) {
            p->look_x = clampf(-1, (c->bolt[i].x - c->head_x) / 30.0f, 1);
            p->look_y = clampf(-1, (c->bolt[i].y - c->mouth_y + 10) / 25.0f, 1);
            break;
        }
    }

    /* the mouth */
    p->mouth = c->mood == TIRED || (c->mood == SLEEP && !c->aod) ? M_FLAT : M_SMILE;
    if (c->heat >= 1 && !c->aod) {
        p->mouth = M_PANT;
    }
    if (c->yawn > 0 && !c->aod) {
        float k = 2.2f - c->yawn;            /* 0..2.2 */
        p->mouth = M_OPEN;
        p->mouth_k = k < 0.5f ? k / 0.5f : k < 1.6f ? 1 : (2.2f - k) / 0.6f;
        p->mouth_k *= 0.9f;
        p->lid = LV_MAX(p->lid, 0.85f);
        if (p->eyes == EYE_OPEN && p->mouth_k > 0.5f) {
            p->eyes = EYE_SHUT;
        }
    } else if (c->chomp > 0) {
        p->mouth = M_OPEN;
        p->mouth_k = fabsf(sinf(c->chomp * FC_PI * 3.5f)) * 0.7f;
    } else {
        for (int i = 0; i < BOLTS; i++) {
            if (c->bolt[i].on && fabsf(c->bolt[i].x - c->mouth_x) < 22 && c->bolt[i].y > c->mouth_y - 30) {
                p->mouth = M_OPEN;
                p->mouth_k = 0.55f;
            }
        }
    }
    if (c->aod) {
        p->hop = 0;
        p->gait = 0;
        p->wave = 0;
        p->glow = 0;
        p->sq = 0.74f;
        p->lid = 1;
        p->eyes = EYE_SHUT;
        p->mouth = M_FLAT;
        p->breath = 0;
        p->face = 0;
    }
}

static void render(cr_t *c)
{
    size_t off = (size_t)STAGE_Y0 * FC_SW, n = (size_t)(STAGE_Y1 - STAGE_Y0) * FC_SW;
    memcpy(c->work + off, c->base + off, n * sizeof(uint16_t));
    uint16_t *b = c->work;
    pose_t p;
    make_pose(c, &p);
    switch (c->kind) {
    case PILA:  draw_pila(c, b, &p); break;
    case ORUGA: draw_oruga(c, b, &p); break;
    default:    draw_chispa(c, b, &p); break;
    }
    if (!c->aod) {
        for (int i = 0; i < BOLTS; i++) {
            if (c->bolt[i].on) {
                float in = LV_MIN(1.0f, c->bolt[i].ph * 3);
                draw_bolt(b, c->bolt[i].x, c->bolt[i].y, 9, (uint32_t)(255 * in), true);
            }
        }
        for (int i = 0; i < DROPS; i++) {
            if (c->drop[i].life > 0) {
                draw_drop(b, c->drop[i].x, c->drop[i].y, (uint32_t)(255 * LV_MIN(1.0f, c->drop[i].life * 2)));
            }
        }
        for (int i = 0; i < SPARKS; i++) {
            spark_t *s = &c->spark[i];
            if (s->life > 0) {
                uint32_t a = (uint32_t)(255 * LV_MIN(1.0f, s->life * 2.5f));
                fd_circle(b, s->x, s->y, 2.6f, s->c, a / 4);
                fd_circle(b, s->x, s->y, 1.2f, fd_light(s->c, 0.6f), a);
            }
        }
    }
    if (asleep(c)) {
        draw_zs(b, c->head_x + c->head_r * 0.5f, c->top_y + 4, c->t, c->aod);
    }
    /* whatever spilled out of the stage (a glow, a spark) goes back: those
     * rows are the date's and the battery's, and are not redrawn */
    memcpy(c->work, c->base, off * sizeof(uint16_t));
    memcpy(c->work + off + n, c->base + off + n, (FC_SW * FC_SH - off - n) * sizeof(uint16_t));
    if (c->aod) {
        /* dimmed: the same creature, asleep, at a third of the light */
        uint16_t *s = c->work + off;
        for (size_t i = 0; i < n; i++) {
            if (s[i]) {
                s[i] = fc_scale(s[i], 80);
            }
        }
    }
#ifdef AOS_SIM_BUILTIN
    if (c->bench && !c->aod) {
        for (int y = 0; y < FC_SH; y++) {
            c->b_rows += memcmp(c->fc.small + y * FC_SW, c->work + y * FC_SW, FC_SW * 2) != 0;
        }
        c->b_draws++;
    }
#endif
    fd_show(&c->fc, c->work);
}

/* -------------------------------------------------------------------------- */
/* The still part and the text                                                */
/* -------------------------------------------------------------------------- */

/* the floor, and the little bolt by the battery's line while it charges */
static void base_build(cr_t *c)
{
    memset(c->base, 0, FC_SW * FC_SH * sizeof(uint16_t));
    uint16_t floor = fd_lerp(fc_hex(0x15151A), fc_hex(c->c2), 0.10f);
    fd_ellipse(c->base, FC_SW / 2.0f, GROUND + 3, 82, 9, 0, floor, 255);
    c->base_bolt = c->charging && c->show_batt;
    const fc_mask_t *m = &c->fc.mask[2];
    if (c->base_bolt && m->a) {
        float bx = m->x / 2.0f - 4, by = (m->y + m->h / 2.0f) / 2.0f;
        draw_bolt(c->base, bx, by, 6, c->aod ? 120 : 255, false);
    }
    memcpy(c->work, c->base, FC_SW * FC_SH * sizeof(uint16_t));
}

static void text_update(cr_t *c, const struct tm *now, bool force)
{
    char hhmm[8], date[24], batt[32];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    snprintf(date, sizeof(date), "%s %d %s", aos_day_name(now->tm_wday), now->tm_mday,
             aos_month_name(now->tm_mon));
    if (!c->show_date) {
        date[0] = '\0';
    }
    batt[0] = '\0';
    if (c->show_batt && c->pct >= 0) {
        if (c->heat > 0 && !isnan(c->hot_c)) {
            snprintf(batt, sizeof(batt), "%d %%  \xC2\xB7  %d \xC2\xB0" "C", c->pct, (int)(c->hot_c + 0.5f));
        } else {
            snprintf(batt, sizeof(batt), "%d %%", c->pct);
        }
    }
    uint32_t date_col = 0x9A9AA0;
    uint32_t batt_col = c->charging ? 0xFFE066 : c->pct >= 0 && c->pct < 20 ? 0xFF6B6B :
                        c->heat >= 1 ? 0xFF9F5A : 0x8E8E93;
    struct { const char *txt; char *last; size_t n; const lv_font_t *font; float scale; int y; uint32_t col, dim; } L[3] = {
        { hhmm, c->last_hhmm, sizeof(c->last_hhmm), aos_font_huge, 1.7f, 64, 0xFFFFFF, 0x8A8A8A },
        { date, c->last_date, sizeof(c->last_date), aos_font_body, 1.0f, 124, date_col, 0x5A5A5A },
        { batt, c->last_batt, sizeof(c->last_batt), aos_font_small, 1.0f, 424, batt_col, 0x4A4A4A },
    };
    bool batt_changed = false;
    for (int i = 0; i < 3; i++) {
        if (!force && strcmp(L[i].txt, L[i].last) == 0) {
            continue;
        }
        fc_mask_t old = c->fc.mask[i];
        c->fc.mask[i].a = NULL;
        snprintf(L[i].last, L[i].n, "%s", L[i].txt);
        fc_mask_text(&c->fc.mask[i], c->root, L[i].txt, L[i].font, L[i].scale, FC_W / 2, L[i].y,
                     fc_hex(c->aod ? L[i].dim : L[i].col), false);
        fc_present_mask(&c->fc, &old);
        free(old.a);
        fc_present_mask(&c->fc, &c->fc.mask[i]);
        batt_changed |= i == 2;
    }
    /* the charging bolt sits by the battery's line: it moves with it */
    bool want_bolt = c->charging && c->show_batt;
    if (batt_changed || want_bolt != c->base_bolt) {
        base_build(c);
        render(c);
    }
}

/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
/* CRIATURA_CICLO=1: every state in turn, eight seconds each, for watching it */
static void cycle_step(cr_t *c, float dt)
{
    static const char *const STATES[] = { "90,0,28", "45,0,28", "18,0,28", "6,0,28", "40,1,30", "100,2,30",
                                          "70,0,41", "70,0,47" };
    c->cycle_t += dt;
    int i = (int)(c->cycle_t / 8.0f) % (int)(sizeof(STATES) / sizeof(STATES[0]));
    if (c->demo != STATES[i]) {
        c->demo = STATES[i];
        printf("[criatura] state %s\n", c->demo);
        world_update(c);
        struct tm now;
        aos_hal_time_now(&now);
        text_update(c, &now, false);
    }
}
#endif

static void frame(void *ctx, uint32_t dt_ms)
{
    cr_t *c = ctx;
    if (!c || c->aod) {
        return;
    }
    float dt = LV_MIN(dt_ms, 200) / 1000.0f;
#ifdef AOS_SIM_BUILTIN
    if (c->cycle) {
        cycle_step(c, dt);
    }
#endif
    bool lively = behave(c, dt);
    /* Breathing does not need 15 frames a second: at rest it is drawn every
     * second frame, tired every third, asleep every fourth. */
    int every = lively ? 1 : asleep(c) ? 4 : c->mood == TIRED ? 3 : 2;
    if (++c->tick >= every) {
        c->tick = 0;
        render(c);
    }
#ifdef AOS_SIM_BUILTIN
    if (c->bench) {
        c->b_ticks++;
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        if (now - c->b_t0 >= 4000) {
            float s = (now - c->b_t0) / 1000.0f;
            printf("[criatura] mood %d: %.1f frames/s drawn of %.1f, %u rows of %d a frame\n", c->mood,
                   c->b_draws / s, c->b_ticks / s, c->b_draws ? c->b_rows / c->b_draws : 0, FC_SH);
            c->b_ticks = c->b_draws = c->b_rows = 0;
            c->b_t0 = now;
        }
    }
#endif
}

static void redraw_all(cr_t *c)
{
    struct tm now;
    aos_hal_time_now(&now);
    text_update(c, &now, true);
    base_build(c);
    render(c);
}

static void *create(lv_obj_t *root)
{
    cr_t *c = lv_malloc_zeroed(sizeof(cr_t));
    if (!c) {
        return NULL;
    }
    /* the floor and the next frame, PSRAM (calloc and malloc of more than
     * 1 KB go there) */
    c->base = calloc(FC_SW * FC_SH, sizeof(uint16_t));
    c->work = calloc(FC_SW * FC_SH, sizeof(uint16_t));
    if (!c->base || !c->work || !fc_init(&c->fc, root)) {
        free(c->base);
        free(c->work);
        lv_free(c);
        return NULL;
    }
    c->root = root;
    c->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
#ifdef AOS_SIM_BUILTIN
    c->demo = getenv("CRIATURA_DEMO");
    c->cycle = getenv("CRIATURA_CICLO") != NULL;
    c->bench = getenv("CRIATURA_BENCH") != NULL;
    c->b_t0 = (uint32_t)aos_hal_uptime_ms();
#endif
    c->x = c->target = FC_SW / 2.0f;
    c->dir = 1;
    c->sq = 1;
    c->mood = -1;
    c->blink_in = 2;
    c->yawn_in = 3;
    c->burp_in = 4;
    c->bolt_in = 0.5f;
    cfg_load(c);
    c->cfg_ms = c->world_ms = (uint32_t)aos_hal_uptime_ms();
    world_update(c);
    c->happy = 0;
    if (c->mood == SLEEP) {
        c->sq = 0.74f;
        c->lid = 1;
    } else if (c->mood == TIRED) {
        c->sq = 0.84f;
        c->lid = 0.55f;
    }
    redraw_all(c);
    return c;
}

static void refresh(void *ctx, const struct tm *now)
{
    cr_t *c = ctx;
    if (!c) {
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (up - c->world_ms >= WORLD_MS || c->aod) {
        c->world_ms = up;
        world_update(c);
    }
    if (!c->aod && up - c->cfg_ms >= CFG_MS) {
        c->cfg_ms = up;
        if (cfg_load(c)) {
            redraw_all(c);
            return;
        }
    }
    text_update(c, now, false);
}

static void set_aod(void *ctx, bool aod)
{
    cr_t *c = ctx;
    if (!c || c->aod == aod) {
        return;
    }
    c->aod = aod;
    c->happy = c->wave = c->chomp = c->glow = c->yawn = c->wake = 0;
    c->hop = c->hops = 0;
    c->gait = 0;
    if (aod) {
        /* it lies down to sleep away from the edges, its Zs on the screen */
        c->x = c->target = clampf(x_lo(c) + 20, c->x, x_hi(c) - 20);
    }
    memset(c->bolt, 0, sizeof(c->bolt));
    memset(c->spark, 0, sizeof(c->spark));
    memset(c->drop, 0, sizeof(c->drop));
    if (!aod) {
        c->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        cfg_load(c);
        c->grav.primed = false;
    }
    world_update(c);
    c->happy = 0;
    redraw_all(c);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    cr_t *c = ctx;
    if (!c || what != AOS_FACE_TOUCH_TAP || c->aod) {
        return false;
    }
    float sx = x / 2.0f, sy = y / 2.0f;
    if (sy < STAGE_Y0) {
        return false;
    }
    float reach = c->kind == ORUGA ? 50 : 32;
    if (fabsf(sx - c->x) < reach && sy > c->top_y - 8 && sy < GROUND + 10) {
        if (asleep(c)) {
            /* woken: it opens an eye, yawns, and sleeps again */
            c->wake = 3.5f;
            c->yawn = 2.2f;
        } else {
            c->happy = 1.6f;
            c->hops = c->mood == TIRED ? 0 : 1;
            spark_burst(c, c->head_x, c->top_y + 4, 5, fc_hex(c->c2), 22);
        }
        return true;
    }
    if (asleep(c)) {
        return true;
    }
    /* beside it: it goes there, looking */
    c->target = clampf(x_lo(c), sx, x_hi(c));
    c->act_in = 2.5f;
    c->look_s = 1.2f;
    c->look_x = clampf(-1, (sx - c->head_x) / 40.0f, 1);
    c->look_y = clampf(-1, (sy - c->mouth_y) / 40.0f, 1);
    return true;
}

static void destroy(void *ctx)
{
    cr_t *c = ctx;
    if (!c) {
        return;
    }
    fc_deinit(&c->fc);
    free(c->base);
    free(c->work);
    lv_free(c);
}

static bool criatura_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Criatura");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = STEP_MS;
    return true;
}

AOS_FACE_ENTRY(criatura_get);
